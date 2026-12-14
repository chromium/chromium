// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/updater/policy/policy_fetcher.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/sequence_checker.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/enterprise_companion/constants.h"
#include "chrome/enterprise_companion/device_management_storage/dm_storage.h"
#include "chrome/enterprise_companion/enterprise_companion_client.h"
#include "chrome/enterprise_companion/global_constants.h"
#include "chrome/enterprise_companion/mojom/enterprise_companion.mojom.h"
#include "chrome/updater/constants.h"
#include "chrome/updater/get_updater_scope.h"
#include "chrome/updater/persisted_data.h"
#include "chrome/updater/policy/dm_policy_manager.h"
#include "chrome/updater/policy/manager.h"
#include "chrome/updater/usage_stats_permissions.h"
#include "components/policy/core/common/policy_types.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/isolated_connection.h"

namespace updater {

using PolicyFetchCompleteCallback =
    base::OnceCallback<void(int, scoped_refptr<PolicyManagerInterface>)>;

// `OutOfProcessPolicyFetcher` launches the enterprise companion app and
// delegates the policy fetch tasks to it through Mojom.
class OutOfProcessPolicyFetcher : public PolicyFetcher {
 public:
  OutOfProcessPolicyFetcher(
      scoped_refptr<PersistedData> persisted_data,
      std::optional<bool> override_is_managed_device,
      base::TimeDelta connection_timeout,
      EnterpriseCompanionConnectCallback connect_callback);

  // Overrides for `PolicyFetcher`.
  void FetchPolicies(policy::PolicyFetchReason reason,
                     PolicyFetchCompleteCallback callback) override;

 private:
  ~OutOfProcessPolicyFetcher() override;

  void OnConnected(
      policy::PolicyFetchReason reason,
      std::unique_ptr<mojo::IsolatedConnection> connection,
      mojo::Remote<enterprise_companion::mojom::EnterpriseCompanion> remote);
  void OnRpcTimeout();
  void OnPoliciesFetched(enterprise_companion::mojom::StatusPtr status);

  SEQUENCE_CHECKER(sequence_checker_);
  std::unique_ptr<mojo::IsolatedConnection> connection_;
  mojo::Remote<enterprise_companion::mojom::EnterpriseCompanion> remote_;
  base::OneShotTimer rpc_timeout_timer_;
  PolicyFetchCompleteCallback fetch_complete_callback_;
  scoped_refptr<PersistedData> persisted_data_;
  const std::optional<bool> override_is_managed_device_;
  const base::TimeDelta connection_timeout_;
  EnterpriseCompanionConnectCallback connect_callback_;
};

OutOfProcessPolicyFetcher::OutOfProcessPolicyFetcher(
    scoped_refptr<PersistedData> persisted_data,
    std::optional<bool> override_is_managed_device,
    base::TimeDelta connection_timeout,
    EnterpriseCompanionConnectCallback connect_callback)
    : persisted_data_(std::move(persisted_data)),
      override_is_managed_device_(override_is_managed_device),
      connection_timeout_(connection_timeout),
      connect_callback_(std::move(connect_callback)) {}

OutOfProcessPolicyFetcher::~OutOfProcessPolicyFetcher() = default;

void OutOfProcessPolicyFetcher::FetchPolicies(
    policy::PolicyFetchReason reason,
    PolicyFetchCompleteCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  VLOG(1) << __func__;
  CHECK(callback);
  CHECK(!fetch_complete_callback_);
  CHECK(connect_callback_);
  // Connection establishment has its own `connection_timeout_` enforced by
  // `ConnectAndLaunchServer`. The RPC timeout is armed in `OnConnected` so cold
  // companion app launches do not consume the policy fetch RPC budget.
  fetch_complete_callback_ = std::move(callback);
  const std::string cohort_id =
      persisted_data_->GetCohort(enterprise_companion::kCompanionAppId);
  persisted_data_.reset();

  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock()},
      base::BindOnce([] { return AnyAppEnablesUsageStats(GetUpdaterScope()); }),
      base::BindOnce(
          [](EnterpriseCompanionConnectCallback connect_callback,
             base::TimeDelta connection_timeout, const std::string& cohort_id,
             EnterpriseCompanionConnectedCallback callback,
             bool enable_usage_stats) {
            std::move(connect_callback)
                .Run(connection_timeout, enable_usage_stats, cohort_id,
                     std::move(callback));
          },
          std::move(connect_callback_), connection_timeout_, cohort_id,
          base::BindOnce(&OutOfProcessPolicyFetcher::OnConnected,
                         base::WrapRefCounted(this), reason)));
}

void OutOfProcessPolicyFetcher::OnConnected(
    policy::PolicyFetchReason reason,
    std::unique_ptr<mojo::IsolatedConnection> connection,
    mojo::Remote<enterprise_companion::mojom::EnterpriseCompanion> remote) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  VLOG(1) << __func__;
  if (!connection || !remote) {
    VLOG(1) << "Failed to establish IPC connection with the companion app for "
               "policy fetch.";
    std::move(fetch_complete_callback_)
        .Run(kErrorMojoConnectionFailure, nullptr);
    return;
  }

  connection_ = std::move(connection);
  remote_ = std::move(remote);
  rpc_timeout_timer_.Start(
      FROM_HERE, std::min(connection_timeout_, kCecaRpcTimeout),
      base::BindOnce(&OutOfProcessPolicyFetcher::OnRpcTimeout,
                     base::Unretained(this)));
  // Fail fast with null status if the companion disconnects mid-RPC.
  remote_->FetchPolicies(
      reason, mojo::WrapCallbackWithDefaultInvokeIfNotRun(
                  base::BindOnce(&OutOfProcessPolicyFetcher::OnPoliciesFetched,
                                 base::WrapRefCounted(this)),
                  nullptr));
}

void OutOfProcessPolicyFetcher::OnRpcTimeout() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  VLOG(1) << "Timed out waiting for FetchPolicies RPC response.";
  scoped_refptr<OutOfProcessPolicyFetcher> self(this);
  PolicyFetchCompleteCallback callback = std::move(fetch_complete_callback_);
  // Resetting `remote_` breaks the reply-callback ref cycle (kept alive by
  // `self`); its synchronous `OnPoliciesFetched(nullptr)` no-ops since
  // `fetch_complete_callback_` was already moved out.
  remote_.reset();
  connection_.reset();
  std::move(callback).Run(kErrorIpcDisconnect, nullptr);
}

void OutOfProcessPolicyFetcher::OnPoliciesFetched(
    enterprise_companion::mojom::StatusPtr mojom_status) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  rpc_timeout_timer_.Stop();
  if (!fetch_complete_callback_) {
    return;
  }
  PolicyFetchCompleteCallback callback = std::move(fetch_complete_callback_);
  remote_.reset();
  connection_.reset();
  if (!mojom_status) {
    VLOG(1) << "Received null status from out-of-process fetcher.";
    std::move(callback).Run(kErrorIpcDisconnect, nullptr);
    return;
  }
  VLOG(1) << "Policy fetch status: " << mojom_status->code
          << ", space: " << mojom_status->space
          << ", description: " << mojom_status->description;
  if (mojom_status->space == enterprise_companion::kStatusOk) {
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock(), base::WithBaseSyncPrimitives()},
        base::BindOnce(
            [](std::optional<bool> override_is_managed_device) {
              return CreateDMPolicyManager(override_is_managed_device);
            },
            override_is_managed_device_),
        base::BindOnce(
            [](PolicyFetchCompleteCallback callback,
               scoped_refptr<PolicyManagerInterface> dm_policy_manager) {
              std::move(callback).Run(kErrorOk, dm_policy_manager);
            },
            std::move(callback)));
  } else {
    int result = kErrorPolicyFetchFailed;
    if (mojom_status->space == enterprise_companion::kStatusApplicationError &&
        (mojom_status->code ==
             std::to_underlying(enterprise_companion::ApplicationError::
                                    kRegistrationPreconditionFailed) ||
         mojom_status->code ==
             std::to_underlying(
                 enterprise_companion::ApplicationError::kEnrollmentBlocked))) {
      scoped_refptr<device_management_storage::DMStorage> dm_storage =
          device_management_storage::GetDefaultDMStorage();
      result = (dm_storage && dm_storage->IsEnrollmentMandatory())
                   ? kErrorDMRegistrationFailed
                   : kErrorOk;
    }
    std::move(callback).Run(result, nullptr);
  }
}

scoped_refptr<PolicyFetcher> CreateOutOfProcessPolicyFetcher(
    scoped_refptr<PersistedData> persisted_data,
    std::optional<bool> override_is_managed_device,
    base::TimeDelta override_ceca_connection_timeout) {
  return base::MakeRefCounted<OutOfProcessPolicyFetcher>(
      std::move(persisted_data), std::move(override_is_managed_device),
      override_ceca_connection_timeout,
      base::BindOnce([](base::TimeDelta connection_timeout,
                        bool enable_usage_stats, const std::string& cohort_id,
                        EnterpriseCompanionConnectedCallback callback) {
        enterprise_companion::ConnectAndLaunchServer(
            connection_timeout, enable_usage_stats, cohort_id,
            std::move(callback));
      }));
}

scoped_refptr<PolicyFetcher> CreateOutOfProcessPolicyFetcherForTesting(
    scoped_refptr<PersistedData> persisted_data,
    std::optional<bool> override_is_managed_device,
    base::TimeDelta override_ceca_connection_timeout,
    EnterpriseCompanionConnectCallback connect_callback) {
  return base::MakeRefCounted<OutOfProcessPolicyFetcher>(
      std::move(persisted_data), std::move(override_is_managed_device),
      override_ceca_connection_timeout, std::move(connect_callback));
}

}  // namespace updater
