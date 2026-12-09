// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/policy/core/common/cloud/cloud_policy_core.h"

#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/functional/callback_helpers.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "build/buildflag.h"
#include "components/policy/core/common/cloud/cloud_policy_client.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/policy/core/common/cloud/cloud_policy_refresh_scheduler.h"
#include "components/policy/core/common/cloud/mock_cloud_policy_client.h"
#include "components/policy/core/common/cloud/mock_cloud_policy_store.h"
#include "components/policy/core/common/cloud/policy_invalidation_scope.h"
#include "components/policy/core/common/cloud/test/policy_builder.h"
#include "components/policy/core/common/features.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/core/common/remote_commands/remote_commands_factory.h"
#include "components/policy/core/common/remote_commands/remote_commands_service.h"
#include "components/policy/core/common/remote_commands/test_support/remote_command_builders.h"
#include "components/policy/proto/device_management_backend.pb.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "extensions/buildflags/buildflags.h"
#include "services/network/test/test_network_connection_tracker.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace policy {

namespace {
MockCloudPolicyClient* AddMockClient(CloudPolicyCore* core) {
  auto client = std::make_unique<MockCloudPolicyClient>();
  auto* client_ptr = client.get();
  core->Connect(std::move(client));
  return client_ptr;
}

// Builds no jobs. Commands that fail signature verification never get here.
class NoJobsRemoteCommandsFactory : public RemoteCommandsFactory {
 public:
  std::unique_ptr<RemoteCommandJob> BuildJobForType(
      enterprise_management::RemoteCommand_Type type,
      RemoteCommandsService* service) override {
    return nullptr;
  }
};
}  // namespace

class CloudPolicyCoreTest : public testing::Test,
                            public CloudPolicyCore::Observer {
 public:
  CloudPolicyCoreTest(const CloudPolicyCoreTest&) = delete;
  CloudPolicyCoreTest& operator=(const CloudPolicyCoreTest&) = delete;

 protected:
  CloudPolicyCoreTest() {
    core_ = std::make_unique<CloudPolicyCore>(
        dm_protocol::GetChromeUserPolicyType(), std::string(), &store_,
        base::SingleThreadTaskRunner::GetCurrentDefault(),
        network::TestNetworkConnectionTracker::CreateGetter());
    prefs_.registry()->RegisterIntegerPref(
        policy_prefs::kUserPolicyRefreshRate,
        CloudPolicyRefreshScheduler::kDefaultRefreshDelayMs);
    core_->AddObserver(this);
  }

  ~CloudPolicyCoreTest() override {
    if (core_)
      core_->RemoveObserver(this);
  }

  void OnCoreConnected(CloudPolicyCore* core) override {
    // Make sure core is connected at callback time.
    if (core_->client())
      core_connected_callback_count_++;
    else
      bad_callback_count_++;
  }

  void OnRefreshSchedulerStarted(CloudPolicyCore* core) override {
    // Make sure refresh scheduler is started at callback time.
    if (core_->refresh_scheduler())
      refresh_scheduler_started_callback_count_++;
    else
      bad_callback_count_++;
  }

  void OnCoreDisconnecting(CloudPolicyCore* core) override {
    // Make sure core is still connected at callback time.
    if (core_->client())
      core_disconnecting_callback_count_++;
    else
      bad_callback_count_++;
  }

  void OnCoreDestruction(policy::CloudPolicyCore* core) override {
    core_destruction_callback_count_++;
    core->RemoveObserver(this);
    CloudPolicyCore::Observer::OnCoreDestruction(core);
  }

  // Starts the remote commands service with a store whose policy key did not
  // sign the test commands. Returns the callback of the initial fetch.
  CloudPolicyClient::RemoteCommandCallback StartRemoteCommandsServiceWithBadKey(
      MockCloudPolicyClient* client) {
    const std::vector<uint8_t> other_key =
        PolicyBuilder::GetPublicTestOtherKey();
    store_.policy_signature_public_key_.assign(other_key.begin(),
                                               other_key.end());
    CloudPolicyClient::RemoteCommandCallback fetch_callback;
    EXPECT_CALL(*client, FetchRemoteCommands)
        .WillOnce([&](auto, auto, auto, auto, auto,
                      CloudPolicyClient::RemoteCommandCallback callback) {
          fetch_callback = std::move(callback);
        });
    core_->StartRemoteCommandsService(
        std::make_unique<NoJobsRemoteCommandsFactory>(),
        PolicyInvalidationScope::kDevice);
    EXPECT_TRUE(fetch_callback);
    return fetch_callback;
  }

  // Responds to a remote commands fetch with one command.
  void RespondWithCommand(CloudPolicyClient::RemoteCommandCallback callback) {
    std::move(callback).Run(
        DM_STATUS_SUCCESS,
        {SignedDataBuilder()
             .SetCommandId(1)
             .SetCommandType(
                 enterprise_management::RemoteCommand_Type_COMMAND_ECHO_TEST)
             .Build()});
  }

  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};

  TestingPrefServiceSimple prefs_;
  MockCloudPolicyStore store_{dm_protocol::GetChromeUserPolicyType()};
  std::unique_ptr<CloudPolicyCore> core_;

  int core_connected_callback_count_ = 0;
  int refresh_scheduler_started_callback_count_ = 0;
  int core_disconnecting_callback_count_ = 0;
  int core_destruction_callback_count_ = 0;
  int bad_callback_count_ = 0;
};

TEST_F(CloudPolicyCoreTest, ConnectAndDisconnectAndDestroy) {
  EXPECT_TRUE(core_->store());
  EXPECT_FALSE(core_->client());
  EXPECT_FALSE(core_->service());
  EXPECT_FALSE(core_->refresh_scheduler());

  // Connect() brings up client and service.
  core_->Connect(
      std::unique_ptr<CloudPolicyClient>(new MockCloudPolicyClient()));
  EXPECT_TRUE(core_->client());
  EXPECT_TRUE(core_->service());
  EXPECT_FALSE(core_->refresh_scheduler());
  EXPECT_EQ(1, core_connected_callback_count_);
  EXPECT_EQ(0, refresh_scheduler_started_callback_count_);
  EXPECT_EQ(0, core_disconnecting_callback_count_);

  // Disconnect() goes back to no client and service.
  core_->Disconnect();
  EXPECT_FALSE(core_->client());
  EXPECT_FALSE(core_->service());
  EXPECT_FALSE(core_->refresh_scheduler());
  EXPECT_EQ(1, core_connected_callback_count_);
  EXPECT_EQ(0, refresh_scheduler_started_callback_count_);
  EXPECT_EQ(1, core_disconnecting_callback_count_);

  // Calling Disconnect() twice doesn't do bad things.
  core_->Disconnect();
  EXPECT_FALSE(core_->client());
  EXPECT_FALSE(core_->service());
  EXPECT_FALSE(core_->refresh_scheduler());
  EXPECT_EQ(1, core_connected_callback_count_);
  EXPECT_EQ(0, refresh_scheduler_started_callback_count_);
  EXPECT_EQ(1, core_disconnecting_callback_count_);
  EXPECT_EQ(0, core_destruction_callback_count_);
  EXPECT_EQ(0, bad_callback_count_);

  // Destruction callback is called.
  core_.reset();
  EXPECT_EQ(1, core_connected_callback_count_);
  EXPECT_EQ(0, refresh_scheduler_started_callback_count_);
  EXPECT_EQ(1, core_disconnecting_callback_count_);
  EXPECT_EQ(1, core_destruction_callback_count_);
  EXPECT_EQ(0, bad_callback_count_);
}

TEST_F(CloudPolicyCoreTest, RefreshScheduler) {
  EXPECT_FALSE(core_->refresh_scheduler());
  core_->Connect(
      std::unique_ptr<CloudPolicyClient>(new MockCloudPolicyClient()));
  core_->StartRefreshScheduler();
  ASSERT_TRUE(core_->refresh_scheduler());

  int default_refresh_delay =
      core_->refresh_scheduler()->GetActualRefreshDelay();

  const int kRefreshRate = 1000 * 60 * 60;
  prefs_.SetInteger(policy_prefs::kUserPolicyRefreshRate, kRefreshRate);
  core_->TrackRefreshDelayPref(&prefs_, policy_prefs::kUserPolicyRefreshRate);
  EXPECT_EQ(kRefreshRate, core_->refresh_scheduler()->GetActualRefreshDelay());

  prefs_.ClearPref(policy_prefs::kUserPolicyRefreshRate);
  EXPECT_EQ(default_refresh_delay,
            core_->refresh_scheduler()->GetActualRefreshDelay());

  EXPECT_EQ(1, core_connected_callback_count_);
  EXPECT_EQ(1, refresh_scheduler_started_callback_count_);
  EXPECT_EQ(0, core_disconnecting_callback_count_);
  EXPECT_EQ(0, bad_callback_count_);
}

TEST_F(CloudPolicyCoreTest, RefreshSoonWithoutScheduler) {
  // `RefreshSoon` requires a started `RefreshScheduler` with a connected
  // `CloudPolicyClient` to do anything useful.
  // This test verifies that the client is not called if there is no
  // RefreshScheduler yet.
  auto* client = AddMockClient(core_.get());
  EXPECT_CALL(*client, FetchPolicy(testing::_)).Times(0);
  EXPECT_FALSE(core_->refresh_scheduler());
  core_->RefreshSoon(PolicyFetchReason::kTest);
  base::RunLoop().RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(client);
}

TEST_F(CloudPolicyCoreTest, RefreshSoonWithoutConnectedClient) {
  // `RefreshSoon` requires a started `RefreshScheduler` with a connected
  // `CloudPolicyClient` to do anything useful.
  // This test verifies that the client is not called if there is a
  // RefreshScheduler, but the client is not connected yet.
  auto* client = AddMockClient(core_.get());
  EXPECT_CALL(*client, FetchPolicy(testing::_)).Times(0);
  core_->StartRefreshScheduler();
  EXPECT_TRUE(core_->refresh_scheduler());
  core_->RefreshSoon(PolicyFetchReason::kTest);
  base::RunLoop().RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(client);
}

TEST_F(CloudPolicyCoreTest, RefreshSoon) {
  // In order to cleanly observe `RefreshSoon` triggering a `FetchPolicy` call
  // in the client, we need to
  //   a) start the scheduler and connect the client (`RefreshSoon` is a no-op
  //      otherwise),
  //   b) wait for the resulting initial fetch to be done.
  auto* client = AddMockClient(core_.get());
  EXPECT_CALL(*client, FetchPolicy(testing::_)).Times(1);
  client->SetDMToken("new_token");
  core_->StartRefreshScheduler();
  base::RunLoop().RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(client);

  // Now that the initialization phase is over, we can observe that
  // `RefreshSoon` triggers the `FetchPolicy` call in the client.
  EXPECT_CALL(*client, FetchPolicy(PolicyFetchReason::kTest)).Times(1);
  core_->RefreshSoon(PolicyFetchReason::kTest);
  base::RunLoop().RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(client);
}

// A remote command that fails signature verification makes the remote
// commands service request a policy refresh through `CloudPolicyCore`, after a
// random delay.
TEST_F(CloudPolicyCoreTest, RemoteCommandBadSignatureRequestsPolicyRefresh) {
  base::test::ScopedFeatureList feature_list(
      features::kRemoteCommandsRetryOnPolicyKeyChange);
  auto* client = AddMockClient(core_.get());
  client->SetDMToken("token");
  // The scheduler's initial policy fetch.
  EXPECT_CALL(*client, FetchPolicy(testing::_));
  core_->StartRefreshScheduler();
  task_environment_.FastForwardBy(base::TimeDelta());
  testing::Mock::VerifyAndClearExpectations(client);

  CloudPolicyClient::RemoteCommandCallback fetch_callback =
      StartRemoteCommandsServiceWithBadKey(client);

  // No policy fetch while the response is processed, nor right after it...
  EXPECT_CALL(*client, FetchPolicy(testing::_)).Times(0);
  RespondWithCommand(std::move(fetch_callback));
  task_environment_.FastForwardBy(base::TimeDelta());
  testing::Mock::VerifyAndClearExpectations(client);

  // ...but after a random delay of at most 10 seconds.
  EXPECT_CALL(*client,
              FetchPolicy(PolicyFetchReason::kRemoteCommandBadSignature));
  task_environment_.FastForwardBy(base::Seconds(10));
  testing::Mock::VerifyAndClearExpectations(client);
}

TEST_F(CloudPolicyCoreTest,
       DisconnectCancelsPendingRemoteCommandsRefreshTimer) {
  base::test::ScopedFeatureList feature_list(
      features::kRemoteCommandsRetryOnPolicyKeyChange);
  auto* client = AddMockClient(core_.get());
  client->SetDMToken("token");
  EXPECT_CALL(*client, FetchPolicy(testing::_));
  core_->StartRefreshScheduler();
  task_environment_.FastForwardBy(base::TimeDelta());
  testing::Mock::VerifyAndClearExpectations(client);

  CloudPolicyClient::RemoteCommandCallback fetch_callback =
      StartRemoteCommandsServiceWithBadKey(client);
  RespondWithCommand(std::move(fetch_callback));
  task_environment_.FastForwardBy(base::TimeDelta());

  // Disconnecting destroys `remote_commands_service_` and stops
  // `policy_refresh_timer_`. Reconnecting and starting the refresh scheduler
  // must not trigger a `kRemoteCommandBadSignature` policy refresh.
  core_->Disconnect();
  auto* new_client = AddMockClient(core_.get());
  new_client->SetDMToken("token");
  EXPECT_CALL(*new_client,
              FetchPolicy(PolicyFetchReason::kRemoteCommandBadSignature))
      .Times(0);
  EXPECT_CALL(
      *new_client,
      FetchPolicy(testing::Ne(PolicyFetchReason::kRemoteCommandBadSignature)))
      .Times(testing::AnyNumber());
  core_->StartRefreshScheduler();
  task_environment_.FastForwardBy(base::Seconds(10));
  testing::Mock::VerifyAndClearExpectations(new_client);

  // Destroying `core_` while the timer is armed must also cancel it so the
  // `base::Unretained(this)` callback is never invoked after destruction.
  CloudPolicyClient::RemoteCommandCallback second_fetch_callback =
      StartRemoteCommandsServiceWithBadKey(new_client);
  RespondWithCommand(std::move(second_fetch_callback));
  task_environment_.FastForwardBy(base::TimeDelta());
  // OnCoreDisconnecting() dereferences core_, which reset() nulls first.
  core_->RemoveObserver(this);
  core_.reset();
  task_environment_.FastForwardBy(base::Seconds(10));
}

// Based64 string is used on desktop when reading policy cache from Google
// Update.
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

TEST_F(CloudPolicyCoreTest, DmProtocolBase64Constants) {
  std::string encoded =
      base::Base64Encode(dm_protocol::kChromeMachineLevelUserCloudPolicyType);
  EXPECT_EQ(encoded, dm_protocol::kChromeMachineLevelUserCloudPolicyTypeBase64);
}

#endif

TEST_F(CloudPolicyCoreTest, DestroyWithoutConnecting) {
  core_.reset();
  EXPECT_EQ(0, core_connected_callback_count_);
  EXPECT_EQ(0, refresh_scheduler_started_callback_count_);
  EXPECT_EQ(0, core_disconnecting_callback_count_);
  EXPECT_EQ(1, core_destruction_callback_count_);
  EXPECT_EQ(0, bad_callback_count_);
}

TEST(CloudPolicyCoreRefreshPolicyTest,
     RefreshPolicyRoutesThroughRefreshScheduler) {
  base::test::ScopedFeatureList feature_list(
      features::kCentralizeCloudPolicyRefreshes);
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  MockCloudPolicyStore store(dm_protocol::GetChromeUserPolicyType());
  CloudPolicyCore core(dm_protocol::GetChromeUserPolicyType(), std::string(),
                       &store,
                       base::SingleThreadTaskRunner::GetCurrentDefault(),
                       network::TestNetworkConnectionTracker::CreateGetter());

  // Disconnected core immediately invokes callback with false.
  base::test::TestFuture<bool> disconnected_result;
  core.RefreshPolicy(disconnected_result.GetCallback(),
                     PolicyFetchReason::kTest);
  EXPECT_FALSE(disconnected_result.Get());

  // Starting the refresh scheduler queues an immediate startup fetch. Calling
  // `RefreshPolicy()` routes through the scheduler, canceling that queued task
  // and issuing one fetch with the caller's reason.
  MockCloudPolicyClient* client = AddMockClient(&core);
  client->SetDMToken("new_token");
  core.StartRefreshScheduler();

  base::test::TestFuture<bool> refresh_result;
  EXPECT_CALL(*client, FetchPolicy(PolicyFetchReason::kSignin)).Times(1);
  core.RefreshPolicy(refresh_result.GetCallback(), PolicyFetchReason::kSignin);
  EXPECT_FALSE(refresh_result.IsReady());
  testing::Mock::VerifyAndClearExpectations(client);

  // Pumping posted tasks must not trigger a duplicate scheduled fetch.
  EXPECT_CALL(*client, FetchPolicy(testing::_)).Times(0);
  task_environment.FastForwardBy(base::TimeDelta());
  testing::Mock::VerifyAndClearExpectations(client);

  enterprise_management::PolicyFetchResponse policy;
  policy.set_policy_data("fake policy");
  client->SetPolicy(dm_protocol::GetChromeUserPolicyType(), std::string(),
                    policy);
  EXPECT_CALL(store, Store(testing::_)).Times(1);
  client->NotifyPolicyFetched();
  store.NotifyStoreLoaded();
  EXPECT_TRUE(refresh_result.Get());
}

TEST(CloudPolicyCoreRefreshPolicyTest,
     RefreshPolicyFallsBackToServiceWhenCentralizationDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kCentralizeCloudPolicyRefreshes);
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  MockCloudPolicyStore store(dm_protocol::GetChromeUserPolicyType());
  CloudPolicyCore core(dm_protocol::GetChromeUserPolicyType(), std::string(),
                       &store,
                       base::SingleThreadTaskRunner::GetCurrentDefault(),
                       network::TestNetworkConnectionTracker::CreateGetter());

  MockCloudPolicyClient* client = AddMockClient(&core);
  client->SetDMToken("new_token");
  core.StartRefreshScheduler();

  // With the kill switch disabled, `RefreshPolicy()` falls back directly to
  // `CloudPolicyService::RefreshPolicy()` without canceling the scheduler's
  // queued refresh task.
  base::test::TestFuture<bool> refresh_result;
  EXPECT_CALL(*client, FetchPolicy(PolicyFetchReason::kSignin)).Times(1);
  core.RefreshPolicy(refresh_result.GetCallback(), PolicyFetchReason::kSignin);
  testing::Mock::VerifyAndClearExpectations(client);

  // Pumping posted tasks still triggers the scheduler's queued refresh.
  EXPECT_CALL(*client, FetchPolicy(PolicyFetchReason::kScheduled)).Times(1);
  task_environment.FastForwardBy(base::TimeDelta());
  testing::Mock::VerifyAndClearExpectations(client);

  enterprise_management::PolicyFetchResponse policy;
  policy.set_policy_data("fake policy");
  client->SetPolicy(dm_protocol::GetChromeUserPolicyType(), std::string(),
                    policy);
  EXPECT_CALL(store, Store(testing::_)).Times(1);
  client->NotifyPolicyFetched();
  store.NotifyStoreLoaded();
  EXPECT_TRUE(refresh_result.Get());
}

TEST(CloudPolicyCoreRefreshPolicyTest,
     RefreshPolicyFallsBackToServiceWithoutScheduler) {
  base::test::ScopedFeatureList feature_list(
      features::kCentralizeCloudPolicyRefreshes);
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  MockCloudPolicyStore store(dm_protocol::GetChromeUserPolicyType());
  CloudPolicyCore core(dm_protocol::GetChromeUserPolicyType(), std::string(),
                       &store,
                       base::SingleThreadTaskRunner::GetCurrentDefault(),
                       network::TestNetworkConnectionTracker::CreateGetter());

  // Disconnected core handles a null callback safely without crashing.
  core.RefreshPolicy(base::NullCallback(), PolicyFetchReason::kTest);

  // Connected core without a started refresh scheduler falls back to
  // `CloudPolicyService::RefreshPolicy()` even when centralization is enabled.
  MockCloudPolicyClient* client = AddMockClient(&core);
  client->SetDMToken("new_token");
  ASSERT_TRUE(core.service());
  ASSERT_FALSE(core.refresh_scheduler());

  base::test::TestFuture<bool> refresh_result;
  EXPECT_CALL(*client, FetchPolicy(PolicyFetchReason::kSignin)).Times(1);
  core.RefreshPolicy(refresh_result.GetCallback(), PolicyFetchReason::kSignin);
  EXPECT_FALSE(refresh_result.IsReady());
  testing::Mock::VerifyAndClearExpectations(client);

  enterprise_management::PolicyFetchResponse policy;
  policy.set_policy_data("fake policy");
  client->SetPolicy(dm_protocol::GetChromeUserPolicyType(), std::string(),
                    policy);
  EXPECT_CALL(store, Store(testing::_)).Times(1);
  client->NotifyPolicyFetched();
  store.NotifyStoreLoaded();
  EXPECT_TRUE(refresh_result.Get());
  testing::Mock::VerifyAndClearExpectations(&store);

  // A null callback on the service fallback path is converted to
  // `base::DoNothing()` so `CloudPolicyService::RefreshPolicy()` completes
  // safely.
  EXPECT_CALL(*client, FetchPolicy(PolicyFetchReason::kTest)).Times(1);
  core.RefreshPolicy(base::NullCallback(), PolicyFetchReason::kTest);
  testing::Mock::VerifyAndClearExpectations(client);

  EXPECT_CALL(store, Store(testing::_)).Times(1);
  client->NotifyPolicyFetched();
  store.NotifyStoreLoaded();
  testing::Mock::VerifyAndClearExpectations(&store);
}

}  // namespace policy
