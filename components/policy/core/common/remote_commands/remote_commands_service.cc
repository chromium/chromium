// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/policy/core/common/remote_commands/remote_commands_service.h"

#include <algorithm>
#include <memory>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/check_is_test.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/metrics/histogram_functions.h"
#include "base/rand_util.h"
#include "base/strings/stringprintf.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/policy/core/common/cloud/cloud_policy_client.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/policy/core/common/cloud/cloud_policy_store.h"
#include "components/policy/core/common/cloud/cloud_policy_validator.h"
#include "components/policy/core/common/cloud/enterprise_metrics.h"
#include "components/policy/core/common/features.h"
#include "components/policy/core/common/policy_logger.h"
#include "components/policy/core/common/remote_commands/remote_commands_factory.h"
#include "components/policy/core/common/remote_commands/remote_commands_fetch_reason.h"
#include "components/policy/proto/device_management_backend.pb.h"

namespace policy {

namespace em = enterprise_management;

namespace {

// After a secure remote command failed signature verification, a policy
// refresh is requested after a random delay in this range, like
// `PolicyInvalidator` does for invalidation-driven policy fetches, so that the
// devices of a customer do not all fetch policy at the same time. Only used if
// `features::kRemoteCommandsRetryOnPolicyKeyChange` is enabled.
constexpr base::TimeDelta kMinPolicyRefreshDelay = base::Milliseconds(20);
constexpr base::TimeDelta kMaxPolicyRefreshDelay = base::Seconds(10);

RemoteCommandsService::MetricReceivedRemoteCommand RemoteCommandMetricFromType(
    em::RemoteCommand_Type type) {
  using Metric = RemoteCommandsService::MetricReceivedRemoteCommand;

  switch (type) {
    case em::RemoteCommand_Type_COMMAND_ECHO_TEST:
      return Metric::kCommandEchoTest;
    case em::RemoteCommand_Type_DEVICE_REBOOT:
      return Metric::kDeviceReboot;
    case em::RemoteCommand_Type_DEVICE_SCREENSHOT:
      return Metric::kDeviceScreenshot;
    case em::RemoteCommand_Type_DEVICE_SET_VOLUME:
      return Metric::kDeviceSetVolume;
    case em::RemoteCommand_Type_DEVICE_START_CRD_SESSION:
      return Metric::kDeviceStartCrdSession;
    case em::RemoteCommand_Type_DEVICE_FETCH_STATUS:
      return Metric::kDeviceFetchStatus;
    case em::RemoteCommand_Type_USER_ARC_COMMAND:
      return Metric::kUserArcCommand;
    case em::RemoteCommand_Type_DEVICE_WIPE_USERS:
      return Metric::kDeviceWipeUsers;
    case em::RemoteCommand_Type_DEVICE_REFRESH_ENTERPRISE_MACHINE_CERTIFICATE:
      return Metric::kDeviceRefreshEnterpriseMachineCertificate;
    case em::RemoteCommand_Type_DEVICE_REMOTE_POWERWASH:
      return Metric::kDeviceRemotePowerwash;
    case em::RemoteCommand_Type_DEVICE_GET_AVAILABLE_DIAGNOSTIC_ROUTINES:
      return Metric::kDeviceGetAvailableDiagnosticRoutines;
    case em::RemoteCommand_Type_DEVICE_RUN_DIAGNOSTIC_ROUTINE:
      return Metric::kDeviceRunDiagnosticRoutine;
    case em::RemoteCommand_Type_DEVICE_GET_DIAGNOSTIC_ROUTINE_UPDATE:
      return Metric::kDeviceGetDiagnosticRoutineUpdate;
    case em::RemoteCommand_Type_BROWSER_CLEAR_BROWSING_DATA:
      return Metric::kBrowserClearBrowsingData;
    case em::RemoteCommand_Type_DEVICE_RESET_EUICC:
      return Metric::kDeviceResetEuicc;
    case em::RemoteCommand_Type_BROWSER_ROTATE_ATTESTATION_CREDENTIAL:
      return Metric::kBrowserRotateAttestationCredential;
    case em::RemoteCommand_Type_FETCH_CRD_AVAILABILITY_INFO:
      return Metric::kFetchCrdAvailabilityInfo;
    case em::RemoteCommand_Type_FETCH_SUPPORT_PACKET:
      return Metric::kFetchSupportPacket;
    case em::RemoteCommand_Type_QUERY_GEOLOCATION:
      return Metric::kQueryGeolocation;
    case em::RemoteCommand_Type_BROWSER_EXTENSION_UPDATE_CHECK:
      return Metric::kBrowserExtensionUpdateCheck;
  }

  // None of possible types matched. May indicate that there is new unhandled
  // command type.
  NOTREACHED() << "Unknown command type to record: " << type;
}

const char* RemoteCommandTypeToString(em::RemoteCommand_Type type) {
  switch (type) {
    case em::RemoteCommand_Type_COMMAND_ECHO_TEST:
      return "CommandEchoTest";
    case em::RemoteCommand_Type_DEVICE_REBOOT:
      return "DeviceReboot";
    case em::RemoteCommand_Type_DEVICE_SCREENSHOT:
      return "DeviceScreenshot";
    case em::RemoteCommand_Type_DEVICE_SET_VOLUME:
      return "DeviceSetVolume";
    case em::RemoteCommand_Type_DEVICE_START_CRD_SESSION:
      return "DeviceStartCrdSession";
    case em::RemoteCommand_Type_DEVICE_FETCH_STATUS:
      return "DeviceFetchStatus";
    case em::RemoteCommand_Type_USER_ARC_COMMAND:
      return "UserArcCommand";
    case em::RemoteCommand_Type_DEVICE_WIPE_USERS:
      return "DeviceWipeUsers";
    case em::RemoteCommand_Type_DEVICE_REFRESH_ENTERPRISE_MACHINE_CERTIFICATE:
      return "DeviceRefreshEnterpriseMachineCertificate";
    case em::RemoteCommand_Type_DEVICE_REMOTE_POWERWASH:
      return "DeviceRemotePowerwash";
    case em::RemoteCommand_Type_DEVICE_GET_AVAILABLE_DIAGNOSTIC_ROUTINES:
      return "DeviceGetAvailableDiagnosticRoutines";
    case em::RemoteCommand_Type_DEVICE_RUN_DIAGNOSTIC_ROUTINE:
      return "DeviceRunDiagnosticRoutine";
    case em::RemoteCommand_Type_DEVICE_GET_DIAGNOSTIC_ROUTINE_UPDATE:
      return "DeviceGetDiagnosticRoutineUpdate";
    case em::RemoteCommand_Type_BROWSER_CLEAR_BROWSING_DATA:
      return "BrowserClearBrowsingData";
    case em::RemoteCommand_Type_DEVICE_RESET_EUICC:
      return "DeviceResetEuicc";
    case em::RemoteCommand_Type_BROWSER_ROTATE_ATTESTATION_CREDENTIAL:
      return "BrowserRotateAttestationCredential";
    case em::RemoteCommand_Type_FETCH_CRD_AVAILABILITY_INFO:
      return "FetchCrdAvailabilityInfo";
    case em::RemoteCommand_Type_FETCH_SUPPORT_PACKET:
      return "FetchSupportPacket";
    case em::RemoteCommand_Type_QUERY_GEOLOCATION:
      return "QueryGeolocation";
    case em::RemoteCommand_Type_BROWSER_EXTENSION_UPDATE_CHECK:
      return "BrowserExtensionUpdateCheck";
  }

  NOTREACHED() << "Unknown command type: " << type;
}

std::string ToString(
    enterprise_management::RemoteCommandResult::ResultType type) {
#define CASE(_name)                                       \
  case enterprise_management::RemoteCommandResult::_name: \
    return #_name;

  switch (type) {
    CASE(RESULT_IGNORED);
    CASE(RESULT_FAILURE);
    CASE(RESULT_SUCCESS);
  }
  return base::StringPrintf("Unknown type %i", type);
#undef CASE
}

}  // namespace

// static
const char* RemoteCommandsService::GetMetricNameReceivedRemoteCommand(
    PolicyInvalidationScope scope) {
  switch (scope) {
    case PolicyInvalidationScope::kUser:
      return kMetricUserRemoteCommandReceived;
    case PolicyInvalidationScope::kDevice:
      return kMetricDeviceRemoteCommandReceived;
    case PolicyInvalidationScope::kCBCM:
      return kMetricCBCMRemoteCommandReceived;
    case PolicyInvalidationScope::kDeviceLocalAccount:
      NOTREACHED() << "Unexpected instance of remote commands service with "
                      "device local account scope.";
  }
}

// static
std::string RemoteCommandsService::GetMetricNameExecutedRemoteCommand(
    PolicyInvalidationScope scope,
    em::RemoteCommand_Type command_type) {
  const char* const command = RemoteCommandTypeToString(command_type);
  switch (scope) {
    case PolicyInvalidationScope::kUser:
      return base::StringPrintf(kMetricUserRemoteCommandExecutedTemplate,
                                command);
    case PolicyInvalidationScope::kDevice:
      return base::StringPrintf(kMetricDeviceRemoteCommandExecutedTemplate,
                                command);
    case PolicyInvalidationScope::kCBCM:
      return base::StringPrintf(kMetricCBCMRemoteCommandExecutedTemplate,
                                command);
    case PolicyInvalidationScope::kDeviceLocalAccount:
      NOTREACHED() << "Unexpected instance of remote commands service with "
                      "device local account scope.";
  }
}

// static
std::string RemoteCommandsService::GetRequestType(
    PolicyInvalidationScope scope) {
  switch (scope) {
    case PolicyInvalidationScope::kDevice:
    case PolicyInvalidationScope::kDeviceLocalAccount:
      return dm_protocol::kChromeDeviceRemoteCommandType;
    case PolicyInvalidationScope::kCBCM:
      return dm_protocol::kChromeBrowserRemoteCommandType;
    case PolicyInvalidationScope::kUser:
#if BUILDFLAG(IS_CHROMEOS)
      return dm_protocol::kChromeAshUserRemoteCommandType;
#else
      return dm_protocol::kChromeUserRemoteCommandType;
#endif
  }
}

RemoteCommandsService::RemoteCommandsService(
    std::unique_ptr<RemoteCommandsFactory> factory,
    CloudPolicyClient* client,
    CloudPolicyStore* store,
    PolicyInvalidationScope scope)
    : factory_(std::move(factory)),
      client_(client),
      store_(store),
      scope_(scope) {
  DCHECK(client_);
  remote_commands_queue_observation.Observe(&queue_);
  if (!factory_) {
    CHECK_IS_TEST();
  }
  if (store_) {
    store_observation_.Observe(store_);
  }
}

RemoteCommandsService::~RemoteCommandsService() = default;

bool RemoteCommandsService::FetchRemoteCommands(
    RemoteCommandsFetchReason reason) {
  if (!CanFetchRemoteCommands()) {
    return false;
  }

  command_fetch_in_progress_ = true;
  has_enqueued_fetch_request_ = false;

  std::vector<em::RemoteCommandResult> previous_results;
  unsent_results_.swap(previous_results);

  std::unique_ptr<RemoteCommandJob::UniqueIDType> id_to_acknowledge;

  if (has_finished_command_) {
    // Acknowledges |lastest_finished_command_id_|, and removes it and every
    // command before it from |fetched_command_ids_|.
    id_to_acknowledge = std::make_unique<RemoteCommandJob::UniqueIDType>(
        lastest_finished_command_id_);
    // It's safe to remove these IDs from |fetched_command_ids_| here, since
    // it is guaranteed that there is no earlier fetch request in progress
    // anymore that could have returned these IDs.
    while (!fetched_command_ids_.empty() &&
           fetched_command_ids_.front() != lastest_finished_command_id_) {
      fetched_command_ids_.pop_front();
    }
  }

  client_->FetchRemoteCommands(
      std::move(id_to_acknowledge), previous_results, GetSignatureType(),
      GetRequestType(scope_), reason,
      base::BindOnce(&RemoteCommandsService::OnRemoteCommandsFetched,
                     weak_factory_.GetWeakPtr()));

  return true;
}

void RemoteCommandsService::SetClocksForTesting(
    const base::Clock* clock,
    const base::TickClock* tick_clock) {
  queue_.SetClocksForTesting(clock, tick_clock);
}

void RemoteCommandsService::SetOnCommandAckedCallback(
    base::OnceClosure callback) {
  on_command_acked_callback_ = std::move(callback);
}

void RemoteCommandsService::SetRequestPolicyRefreshCallback(
    base::RepeatingClosure callback) {
  request_policy_refresh_callback_ = std::move(callback);
}

void RemoteCommandsService::OnStoreLoaded(CloudPolicyStore* store) {
  if (!rejected_policy_key_.has_value()) {
    return;
  }
  const std::string& policy_key = store_->policy_signature_public_key();
  if (policy_key.empty() || policy_key == *rejected_policy_key_) {
    return;
  }

  LOG_POLICY(INFO, REMOTE_COMMANDS)
      << "Policy key changed, fetching remote commands again";
  // If a command still fails verification against the new key,
  // `OnCommandWithBadSignature()` starts waiting for that key to change.
  rejected_policy_key_.reset();
  policy_refresh_timer_.Stop();
  FetchRemoteCommands(RemoteCommandsFetchReason::kPolicyKeyChanged);
}

void RemoteCommandsService::OnStoreError(CloudPolicyStore* store) {}

void RemoteCommandsService::OnStoreDestruction(CloudPolicyStore* store) {
  has_enqueued_fetch_request_ = false;
  rejected_policy_key_.reset();
  policy_refresh_timer_.Stop();
  store_observation_.Reset();
  store_ = nullptr;
}

void RemoteCommandsService::OnCommandWithBadSignature(
    const std::string& policy_key) {
  LOG_POLICY(ERROR, REMOTE_COMMANDS)
      << "Secure remote command signature verification failed, waiting for a "
         "policy key change";
  RecordReceivedRemoteCommand(MetricReceivedRemoteCommand::kInvalidSignature);
  // No result is sent for the command: its command id cannot be trusted, so
  // the server keeps it pending and sends it again after the key changed.

  if (rejected_policy_key_ == policy_key ||
      (rejected_policy_key_.has_value() && policy_key.empty())) {
    // A policy refresh was already requested for this key. An empty key is
    // not a new key: keep waiting for a change of the rejected one.
    return;
  }
  rejected_policy_key_ = policy_key;
  if (request_policy_refresh_callback_) {
    policy_refresh_timer_.Start(
        FROM_HERE,
        base::RandTimeDelta(kMinPolicyRefreshDelay, kMaxPolicyRefreshDelay),
        request_policy_refresh_callback_);
  }
}

bool RemoteCommandsService::VerifySignatureAndMaybeEnqueueCommand(
    const em::SignedData& signed_command) {
  if (!store_) {
    LOG_POLICY(WARNING, REMOTE_COMMANDS)
        << "Policy store destroyed, ignoring fetched remote command";
    return true;
  }
  const std::string& policy_key = store_->policy_signature_public_key();
  const bool valid_signature = CloudPolicyValidatorBase::VerifySignature(
      signed_command.data(), policy_key, signed_command.signature(),
      GetSignatureType());

  auto ignore_result = base::BindOnce(
      [](RemoteCommandsService* self, const char* error_msg,
         MetricReceivedRemoteCommand metric) {
        LOG_POLICY(ERROR, REMOTE_COMMANDS) << error_msg;
        em::RemoteCommandResult result;
        result.set_result(em::RemoteCommandResult_ResultType_RESULT_IGNORED);
        result.set_command_id(-1);
        self->unsent_results_.push_back(result);
        self->RecordReceivedRemoteCommand(metric);
        // Trigger another fetch so the results are uploaded.
        self->FetchRemoteCommands(
            RemoteCommandsFetchReason::kUploadExecutionResults);
      },
      base::Unretained(this));

  if (!valid_signature) {
    if (base::FeatureList::IsEnabled(
            features::kRemoteCommandsRetryOnPolicyKeyChange)) {
      OnCommandWithBadSignature(policy_key);
      return false;
    }
    std::move(ignore_result)
        .Run("Secure remote command signature verification failed",
             MetricReceivedRemoteCommand::kInvalidSignature);
    return false;
  }

  em::PolicyData policy_data;
  if (!policy_data.ParseFromString(signed_command.data()) ||
      !policy_data.has_policy_type() ||
      policy_data.policy_type() !=
          dm_protocol::kChromeRemoteCommandPolicyType) {
    std::move(ignore_result)
        .Run("Secure remote command with wrong PolicyData type",
             MetricReceivedRemoteCommand::kInvalid);
    return true;
  }

  em::RemoteCommand command;
  if (!policy_data.has_policy_value() ||
      !command.ParseFromString(policy_data.policy_value())) {
    std::move(ignore_result)
        .Run("Secure remote command invalid RemoteCommand data",
             MetricReceivedRemoteCommand::kInvalid);
    return true;
  }

  const em::PolicyData* const policy = store_->policy();
  if (!policy || policy->device_id() != command.target_device_id()) {
    std::move(ignore_result)
        .Run("Secure remote command wrong target device id",
             MetricReceivedRemoteCommand::kInvalid);
    return true;
  }

  // Signature verification passed.
  EnqueueCommand(command, signed_command);
  return true;
}

void RemoteCommandsService::EnqueueCommand(
    const em::RemoteCommand& command,
    const em::SignedData& signed_command) {
  if (!command.has_type() || !em::RemoteCommand::Type_IsValid(command.type()) ||
      !command.has_command_id()) {
    LOG_POLICY(ERROR, REMOTE_COMMANDS) << "Invalid remote command from server.";
    const auto metric = !command.has_command_id()
                            ? MetricReceivedRemoteCommand::kInvalid
                            : MetricReceivedRemoteCommand::kUnknownType;
    RecordReceivedRemoteCommand(metric);
    return;
  }

  // If the command is already fetched, ignore it.
  if (std::ranges::contains(fetched_command_ids_, command.command_id())) {
    RecordReceivedRemoteCommand(MetricReceivedRemoteCommand::kDuplicated);
    return;
  }

  fetched_command_ids_.push_back(command.command_id());

  std::unique_ptr<RemoteCommandJob> job =
      factory_->BuildJobForType(command.type(), this);

  if (!job || !job->Init(queue_.GetNowTicks(), command, signed_command)) {
    LOG_POLICY(ERROR, REMOTE_COMMANDS)
        << "Initialization of remote command type " << command.type()
        << " with id " << command.command_id() << " failed.";
    const auto metric = job == nullptr
                            ? MetricReceivedRemoteCommand::kInvalidScope
                            : MetricReceivedRemoteCommand::kInvalid;
    RecordReceivedRemoteCommand(metric);
    em::RemoteCommandResult ignored_result;
    ignored_result.set_result(
        em::RemoteCommandResult_ResultType_RESULT_IGNORED);
    ignored_result.set_command_id(command.command_id());
    unsent_results_.push_back(ignored_result);
    return;
  }

  RecordReceivedRemoteCommand(RemoteCommandMetricFromType(command.type()));

  queue_.AddJob(std::move(job));
}

bool RemoteCommandsService::CanFetchRemoteCommands() {
  if (!store_) {
    LOG_POLICY(WARNING, REMOTE_COMMANDS) << "Policy store is not available.";
    return false;
  }

  if (!client_->is_registered()) {
    LOG_POLICY(WARNING, REMOTE_COMMANDS) << "Client is not registered.";
    return false;
  }

#if !BUILDFLAG(IS_CHROMEOS)
  // We need to check if CEC is enabled.
  if (scope_ == PolicyInvalidationScope::kUser) {
    const em::PolicyData* policy = store_->policy();
    if (!policy) {
      LOG_POLICY(WARNING, REMOTE_COMMANDS) << "Policy is not available.";
      return false;
    }

    if (base::FeatureList::IsEnabled(features::kUseCECFlagInPolicyData)) {
      if (!policy->cec_enabled()) {
        LOG_POLICY(WARNING, REMOTE_COMMANDS) << "CEC is not enabled.";
        return false;
      }
    } else {
      if (!policy->has_command_invalidation_topic() ||
          policy->command_invalidation_topic().empty()) {
        return false;
      }
    }
  }
#endif  // !BUILDFLAG(IS_CHROMEOS)

  if (command_fetch_in_progress_) {
    has_enqueued_fetch_request_ = true;
    return false;
  }
  return true;
}

void RemoteCommandsService::OnJobStarted(RemoteCommandJob* command) {}

void RemoteCommandsService::OnJobFinished(RemoteCommandJob* command) {
  has_finished_command_ = true;
  lastest_finished_command_id_ = command->unique_id();
  // TODO(binjin): Attempt to sync |lastest_finished_command_id_| to some
  // persistent source, so that we can reload it later without relying solely on
  // the server to keep our last acknowledged command ID.
  // See http://crbug.com/466572.

  if (command->GetResult()) {
    em::RemoteCommandResult result;
    result.set_command_id(command->unique_id());
    result.set_timestamp(
        command->execution_started_time().InMillisecondsSinceUnixEpoch());
    result.set_result(command->GetResult().value());

    std::unique_ptr<std::string> result_payload = command->GetResultPayload();
    if (result_payload) {
      result.set_payload(std::move(*result_payload));
    }

    LOG_POLICY(INFO, REMOTE_COMMANDS)
        << "Remote command " << command->unique_id() << " finished with result "
        << ToString(result.result()) << " (" << result.result() << ")";

    unsent_results_.push_back(result);
  }

  RecordExecutedRemoteCommand(*command);

  FetchRemoteCommands(RemoteCommandsFetchReason::kUploadExecutionResults);
}

void RemoteCommandsService::OnRemoteCommandsFetched(
    DeviceManagementStatus status,
    const std::vector<enterprise_management::SignedData>& commands) {
  DCHECK(command_fetch_in_progress_);
  command_fetch_in_progress_ = false;

  if (!on_command_acked_callback_.is_null()) {
    std::move(on_command_acked_callback_).Run();
  }

  // No retry is implemented for errors. If you want to change that, please
  // consider using exponential backoff.
  if (status == DM_STATUS_SUCCESS) {
    bool had_bad_signature = false;
    for (const auto& command : commands) {
      if (!VerifySignatureAndMaybeEnqueueCommand(command)) {
        had_bad_signature = true;
      }
    }
    // No command failed signature verification, e.g. because the server
    // dropped the command. End the wait and cancel any pending policy refresh,
    // so a later failure is treated as a new incident.
    if (!had_bad_signature) {
      rejected_policy_key_.reset();
      policy_refresh_timer_.Stop();
    }
  }

  // Start another fetch request job immediately if there are unsent command
  // results or an enqueued fetch request.
  if (!unsent_results_.empty() || has_enqueued_fetch_request_) {
    FetchRemoteCommands(RemoteCommandsFetchReason::kUploadExecutionResults);
  }
}

void RemoteCommandsService::RecordReceivedRemoteCommand(
    RemoteCommandsService::MetricReceivedRemoteCommand metric) const {
  const char* metric_name = GetMetricNameReceivedRemoteCommand(scope_);
  base::UmaHistogramEnumeration(metric_name, metric);
}

void RemoteCommandsService::RecordExecutedRemoteCommand(
    const RemoteCommandJob& command) const {
  const std::string metric_name =
      GetMetricNameExecutedRemoteCommand(scope_, command.GetType());
  base::UmaHistogramEnumeration(metric_name, command.status(),
                                RemoteCommandJob::STATUS_TYPE_SIZE);
}

}  // namespace policy
