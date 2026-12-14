// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/updater/policy/policy_fetcher.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/enterprise_companion/constants.h"
#include "chrome/enterprise_companion/mojom/enterprise_companion.mojom.h"
#include "chrome/updater/constants.h"
#include "chrome/updater/ipc/ipc_support.h"
#include "chrome/updater/persisted_data.h"
#include "chrome/updater/policy/manager.h"
#include "chrome/updater/test/test_scope.h"
#include "components/policy/core/common/policy_types.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "components/update_client/activity_data_service.h"
#include "components/update_client/update_client.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/isolated_connection.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace updater {
namespace {

class FakeEnterpriseCompanion
    : public enterprise_companion::mojom::EnterpriseCompanion {
 public:
  void Shutdown(ShutdownCallback callback) override {
    std::move(callback).Run(enterprise_companion::mojom::Status::New(
        enterprise_companion::kStatusOk, 0, "Success"));
  }

  void FetchPolicies(policy::PolicyFetchReason reason,
                     FetchPoliciesCallback callback) override {
    last_reason_ = reason;
    pending_fetch_callback_ = std::move(callback);
    if (on_fetch_policies_) {
      std::move(on_fetch_policies_).Run();
    }
  }

  mojo::Remote<enterprise_companion::mojom::EnterpriseCompanion>
  BindNewRemote() {
    mojo::Remote<enterprise_companion::mojom::EnterpriseCompanion> remote;
    receiver_.Bind(remote.BindNewPipeAndPassReceiver());
    if (on_disconnect_) {
      receiver_.set_disconnect_handler(std::move(on_disconnect_));
    }
    return remote;
  }

  void ResetReceiver() { receiver_.reset(); }

  void SetOnFetchPolicies(base::OnceClosure callback) {
    on_fetch_policies_ = std::move(callback);
  }

  void SetOnDisconnect(base::OnceClosure callback) {
    if (receiver_.is_bound()) {
      receiver_.set_disconnect_handler(std::move(callback));
    } else {
      on_disconnect_ = std::move(callback);
    }
  }

  void CompleteFetchPolicies(enterprise_companion::mojom::StatusPtr status) {
    ASSERT_TRUE(pending_fetch_callback_);
    std::move(pending_fetch_callback_).Run(std::move(status));
  }

  std::optional<policy::PolicyFetchReason> last_reason() const {
    return last_reason_;
  }

 private:
  std::optional<policy::PolicyFetchReason> last_reason_;
  FetchPoliciesCallback pending_fetch_callback_;
  base::OnceClosure on_fetch_policies_;
  base::OnceClosure on_disconnect_;
  mojo::Receiver<enterprise_companion::mojom::EnterpriseCompanion> receiver_{
      this};
};

class OutOfProcessPolicyFetcherTest : public testing::Test {
 protected:
  void SetUp() override {
    update_client::RegisterPrefs(pref_service_.registry());
    RegisterPersistedDataPrefs(pref_service_.registry());
    persisted_data_ = base::MakeRefCounted<PersistedData>(
        GetUpdaterScopeForTesting(), &pref_service_, nullptr);
  }

  scoped_refptr<PolicyFetcher> CreateImmediateConnectFetcher(
      base::TimeDelta timeout) {
    return CreateOutOfProcessPolicyFetcherForTesting(
        persisted_data_, /*override_is_managed_device=*/true, timeout,
        base::BindLambdaForTesting(
            [this](base::TimeDelta /*connection_timeout*/,
                   bool /*enable_usage_stats*/,
                   const std::string& /*cohort_id*/,
                   EnterpriseCompanionConnectedCallback callback) {
              std::move(callback).Run(
                  std::make_unique<mojo::IsolatedConnection>(),
                  fake_companion_.BindNewRemote());
            }));
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  ScopedIPCSupportWrapper ipc_support_;
  TestingPrefServiceSimple pref_service_;
  scoped_refptr<PersistedData> persisted_data_;
  FakeEnterpriseCompanion fake_companion_;
};

TEST_F(OutOfProcessPolicyFetcherTest, SlowConnectFollowedByRpcSucceeds) {
  constexpr base::TimeDelta kTimeout = base::Seconds(10);
  base::RunLoop connect_called_loop;
  EnterpriseCompanionConnectedCallback pending_connect_reply;
  base::TimeDelta observed_connect_timeout;

  scoped_refptr<PolicyFetcher> fetcher =
      CreateOutOfProcessPolicyFetcherForTesting(
          persisted_data_, /*override_is_managed_device=*/true, kTimeout,
          base::BindLambdaForTesting(
              [&](base::TimeDelta connection_timeout,
                  bool /*enable_usage_stats*/, const std::string& /*cohort_id*/,
                  EnterpriseCompanionConnectedCallback callback) {
                observed_connect_timeout = connection_timeout;
                pending_connect_reply = std::move(callback);
                connect_called_loop.Quit();
              }));

  base::test::TestFuture<int, scoped_refptr<PolicyManagerInterface>> future;
  fetcher->FetchPolicies(policy::PolicyFetchReason::kScheduled,
                         future.GetCallback());
  connect_called_loop.Run();
  EXPECT_EQ(observed_connect_timeout, kTimeout);

  // Cold-launching CECA consumes most of the connection timeout budget.
  task_environment_.FastForwardBy(base::Seconds(9));
  EXPECT_FALSE(future.IsReady());

  base::RunLoop rpc_received_loop;
  base::RunLoop disconnect_loop;
  fake_companion_.SetOnFetchPolicies(rpc_received_loop.QuitClosure());
  fake_companion_.SetOnDisconnect(disconnect_loop.QuitClosure());
  std::move(pending_connect_reply)
      .Run(std::make_unique<mojo::IsolatedConnection>(),
           fake_companion_.BindNewRemote());
  rpc_received_loop.Run();
  EXPECT_EQ(fake_companion_.last_reason(),
            policy::PolicyFetchReason::kScheduled);

  // Elapsed time now exceeds a single `kTimeout` (9s connect + 5s RPC = 14s),
  // but the RPC phase has its own fresh `kTimeout` budget.
  task_environment_.FastForwardBy(base::Seconds(5));
  EXPECT_FALSE(future.IsReady());

  const base::TimeTicks completion_time = base::TimeTicks::Now();
  fake_companion_.CompleteFetchPolicies(
      enterprise_companion::mojom::Status::New(enterprise_companion::kStatusOk,
                                               0, "Success"));
  EXPECT_EQ(future.Get<0>(), kErrorOk);
  disconnect_loop.Run();
  task_environment_.FastForwardUntilNoTasksRemain();
  EXPECT_EQ(base::TimeTicks::Now(), completion_time);
}

TEST_F(OutOfProcessPolicyFetcherTest,
       ConnectionFailureReturnsMojoConnectionFailure) {
  constexpr base::TimeDelta kTimeout = base::Seconds(10);
  base::RunLoop connect_called_loop;
  EnterpriseCompanionConnectedCallback pending_connect_reply;

  scoped_refptr<PolicyFetcher> fetcher =
      CreateOutOfProcessPolicyFetcherForTesting(
          persisted_data_, /*override_is_managed_device=*/true, kTimeout,
          base::BindLambdaForTesting(
              [&](base::TimeDelta /*connection_timeout*/,
                  bool /*enable_usage_stats*/, const std::string& /*cohort_id*/,
                  EnterpriseCompanionConnectedCallback callback) {
                pending_connect_reply = std::move(callback);
                connect_called_loop.Quit();
              }));

  base::test::TestFuture<int, scoped_refptr<PolicyManagerInterface>> future;
  fetcher->FetchPolicies(policy::PolicyFetchReason::kScheduled,
                         future.GetCallback());
  connect_called_loop.Run();

  // Even if `ConnectAndLaunchServer`'s retry loop finishes slightly past
  // `kTimeout`, the fetcher should wait for its reply and surface
  // `kErrorMojoConnectionFailure` rather than preempting with
  // `kErrorIpcDisconnect`.
  task_environment_.FastForwardBy(base::Seconds(12));
  EXPECT_FALSE(future.IsReady());

  std::move(pending_connect_reply).Run(nullptr, {});
  EXPECT_EQ(future.Get<0>(), kErrorMojoConnectionFailure);
  EXPECT_EQ(future.Get<1>(), nullptr);
}

TEST_F(OutOfProcessPolicyFetcherTest, RpcTimeoutReturnsIpcDisconnect) {
  constexpr base::TimeDelta kTimeout = base::Seconds(10);
  base::RunLoop rpc_received_loop;
  base::RunLoop disconnect_loop;
  fake_companion_.SetOnFetchPolicies(rpc_received_loop.QuitClosure());
  fake_companion_.SetOnDisconnect(disconnect_loop.QuitClosure());

  scoped_refptr<PolicyFetcher> fetcher =
      CreateImmediateConnectFetcher(kTimeout);

  base::test::TestFuture<int, scoped_refptr<PolicyManagerInterface>> future;
  fetcher->FetchPolicies(policy::PolicyFetchReason::kScheduled,
                         future.GetCallback());
  rpc_received_loop.Run();

  // Drop the caller's reference before the timeout fires to verify that
  // `OnRpcTimeout()` safely outlives `remote_.reset()`.
  fetcher.reset();

  task_environment_.FastForwardBy(base::Seconds(9));
  EXPECT_FALSE(future.IsReady());

  task_environment_.FastForwardBy(base::Seconds(1));
  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get<0>(), kErrorIpcDisconnect);
  EXPECT_EQ(future.Get<1>(), nullptr);

  // Timeout must close the Mojo remote (breaking any reference cycle) without
  // the peer having to disconnect first, and a late server reply must be a
  // harmless no-op.
  disconnect_loop.Run();
  fake_companion_.CompleteFetchPolicies(
      enterprise_companion::mojom::Status::New(enterprise_companion::kStatusOk,
                                               0, "Late success"));
  task_environment_.FastForwardBy(base::Seconds(1));
}

TEST_F(OutOfProcessPolicyFetcherTest,
       RpcTimeoutIsCappedForLargeConnectionTimeout) {
  constexpr base::TimeDelta kConnectionTimeout =
      kCecaRpcTimeout + base::Seconds(50);
  base::RunLoop rpc_received_loop;
  base::RunLoop disconnect_loop;
  base::TimeDelta observed_connect_timeout;
  fake_companion_.SetOnFetchPolicies(rpc_received_loop.QuitClosure());
  fake_companion_.SetOnDisconnect(disconnect_loop.QuitClosure());

  scoped_refptr<PolicyFetcher> fetcher =
      CreateOutOfProcessPolicyFetcherForTesting(
          persisted_data_, /*override_is_managed_device=*/true,
          kConnectionTimeout,
          base::BindLambdaForTesting(
              [&](base::TimeDelta connection_timeout,
                  bool /*enable_usage_stats*/, const std::string& /*cohort_id*/,
                  EnterpriseCompanionConnectedCallback callback) {
                observed_connect_timeout = connection_timeout;
                std::move(callback).Run(
                    std::make_unique<mojo::IsolatedConnection>(),
                    fake_companion_.BindNewRemote());
              }));

  base::test::TestFuture<int, scoped_refptr<PolicyManagerInterface>> future;
  fetcher->FetchPolicies(policy::PolicyFetchReason::kScheduled,
                         future.GetCallback());
  rpc_received_loop.Run();
  EXPECT_EQ(observed_connect_timeout, kConnectionTimeout);

  task_environment_.FastForwardBy(kCecaRpcTimeout - base::Seconds(1));
  EXPECT_FALSE(future.IsReady());

  task_environment_.FastForwardBy(base::Seconds(1));
  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get<0>(), kErrorIpcDisconnect);
  EXPECT_EQ(future.Get<1>(), nullptr);
  disconnect_loop.Run();
}

TEST_F(OutOfProcessPolicyFetcherTest,
       RpcDisconnectReturnsIpcDisconnectImmediately) {
  constexpr base::TimeDelta kTimeout = base::Seconds(10);
  base::RunLoop rpc_received_loop;
  fake_companion_.SetOnFetchPolicies(rpc_received_loop.QuitClosure());

  scoped_refptr<PolicyFetcher> fetcher =
      CreateImmediateConnectFetcher(kTimeout);

  base::test::TestFuture<int, scoped_refptr<PolicyManagerInterface>> future;
  fetcher->FetchPolicies(policy::PolicyFetchReason::kScheduled,
                         future.GetCallback());
  rpc_received_loop.Run();

  // Simulating a companion crash mid-RPC should fail fast with zero elapsed
  // mock time rather than waiting for `kTimeout`.
  const base::TimeTicks disconnect_time = base::TimeTicks::Now();
  fake_companion_.ResetReceiver();
  EXPECT_EQ(future.Get<0>(), kErrorIpcDisconnect);
  EXPECT_EQ(future.Get<1>(), nullptr);
  task_environment_.FastForwardUntilNoTasksRemain();
  EXPECT_EQ(base::TimeTicks::Now(), disconnect_time);
}

}  // namespace
}  // namespace updater
