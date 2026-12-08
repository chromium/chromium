// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/policy/core/common/cloud/cloud_policy_service.h"

#include <stddef.h>

#include "base/functional/callback.h"
#include "base/logging.h"
#include "base/metrics/histogram_macros.h"
#include "base/observer_list.h"
#include "base/time/time.h"
#include "components/policy/core/common/cloud/cloud_policy_client_proto_types.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/policy/core/common/cloud/cloud_policy_util.h"
#include "components/policy/core/common/cloud/dmserver_job_configurations.h"
#include "components/policy/core/common/policy_logger.h"
#include "components/policy/core/common/policy_proto_decoders.h"
#include "components/policy/proto/device_management_backend.pb.h"

namespace em = enterprise_management;

namespace policy {

CloudPolicyService::CloudPolicyService(const std::string& policy_type,
                                       const std::string& settings_entity_id,
                                       CloudPolicyClient* client,
                                       CloudPolicyStore* store)
    : policy_type_(policy_type),
      settings_entity_id_(settings_entity_id),
      client_(client),
      store_(store),
      refresh_state_(REFRESH_NONE),
      initialization_complete_(false) {
  if (!IsExtensionInstallPolicyType(policy_type_)) {
    client_->AddPolicyTypeToFetch(policy_type_, settings_entity_id_);
  }
  client_->AddObserver(this);
  store_->AddObserver(this);

  if (client_->is_registered()) {
    store_->SetRegistration(client_->dm_token(), client_->client_id());
  }

  // Make sure we initialize |client_| from the policy data that might be
  // already present in |store_|.
  if (store_->status() == CloudPolicyStore::STATUS_OK) {
    OnStoreLoaded(store_);
  } else {
    OnStoreError(store_);
  }
}

CloudPolicyService::~CloudPolicyService() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  client_->RemovePolicyTypeToFetch(policy_type_, settings_entity_id_);
  client_->RemoveObserver(this);
  store_->RemoveObserver(this);
  store_->ClearRegistration();
}

void CloudPolicyService::RefreshPolicy(RefreshPolicyCallback callback,
                                       PolicyFetchReason reason) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // If the client is not registered bail out.
  if (!client_->is_registered()) {
    std::move(callback).Run(false);
    return;
  }
  // The client has not yet been setup to etch policies or is not supposed to
  // fetch any policies, bail out.
  if (!client_->HasPolicyTypeToFetch()) {
    std::move(callback).Run(false);
    return;
  }
  VLOG_POLICY(1, CBCM_ENROLLMENT)
      << PolicyTypeLogPrefix(policy_type_, settings_entity_id_)
      << "Triggering policy refresh";

  // Else, trigger a refresh.
  refresh_callbacks_.push_back(std::move(callback));
  refresh_state_ = REFRESH_POLICY_FETCH;
  client_->FetchPolicy(reason);
}

void CloudPolicyService::FetchExtensionInstallPolicy(
    const std::string& policy_type,
    const ExtensionIdAndVersion& extension_id_and_version,
    PolicyFetchReason reason,
    base::OnceCallback<void(ExtensionInstallDecision)> callback) {
  // If the client is not registered bail out.
  if (!client_->is_registered()) {
    std::move(callback).Run(ExtensionInstallDecision());
    return;
  }
  VLOG_POLICY(1, CBCM_ENROLLMENT)
      << PolicyTypeLogPrefix(policy_type, settings_entity_id_)
      << "Triggering extension install policy fetch for "
      << extension_id_and_version.ToString();

  client_->FetchExtensionInstallPolicy(
      policy_type, reason, extension_id_and_version,
      base::BindOnce(
          &CloudPolicyService::HandleExtensionInstallPolicyFetchResult,
          weak_ptr_factory_.GetWeakPtr(), extension_id_and_version,
          std::move(callback)));
}

void CloudPolicyService::HandleExtensionInstallPolicyFetchResult(
    ExtensionIdAndVersion extension_id_and_version,
    base::OnceCallback<void(ExtensionInstallDecision)> callback,
    DMServerJobResult result) {
  if (result.dm_status != DM_STATUS_SUCCESS) {
    VLOG_POLICY(1, CBCM_ENROLLMENT)
        << PolicyTypeLogPrefix(policy_type_, settings_entity_id_)
        << "Failed to fetch extension install policy: " << result.dm_status;
    std::move(callback).Run(ExtensionInstallDecision());
    return;
  }
  if (!result.response.has_policy_response() ||
      result.response.policy_response().responses_size() == 0) {
    LOG_POLICY(ERROR, CBCM_ENROLLMENT)
        << PolicyTypeLogPrefix(policy_type_, settings_entity_id_)
        << "Empty policy response.";
    std::move(callback).Run(ExtensionInstallDecision());
    return;
  }

  const em::DevicePolicyResponse& policy_response =
      result.response.policy_response();

  for (const auto& fetch_response : policy_response.responses()) {
    em::PolicyData policy_data;
    if (!policy_data.ParseFromString(fetch_response.policy_data()) ||
        !policy_data.IsInitialized() || !policy_data.has_policy_type()) {
      LOG_POLICY(ERROR, CBCM_ENROLLMENT)
          << PolicyTypeLogPrefix(policy_type_, settings_entity_id_)
          << "Invalid PolicyData received, ignoring";
      continue;
    }

    // If the policy type and settings entity id match, run the callback and
    // return.
    em::ExtensionInstallPolicies extension_install_policies;
    if (!extension_install_policies.ParseFromString(
            policy_data.policy_value())) {
      LOG_POLICY(ERROR, CBCM_ENROLLMENT)
          << PolicyTypeLogPrefix(policy_type_, settings_entity_id_)
          << "Failed to parse extension install policies";
      continue;
    }

    std::move(callback).Run(policy::ConvertToExtensionInstallDecision(
        extension_install_policies, extension_id_and_version));
    return;
  }
  std::move(callback).Run(ExtensionInstallDecision());
}

void CloudPolicyService::OnPolicyFetched(CloudPolicyClient* client) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (client_->last_dm_status() != DM_STATUS_SUCCESS) {
    LOG_POLICY(ERROR, CBCM_ENROLLMENT)
        << PolicyTypeLogPrefix(policy_type_, settings_entity_id_)
        << "Failed to fetch policy: " << client_->last_dm_status();
    RefreshCompleted(false);
    return;
  }

  const em::PolicyFetchResponse* policy =
      client_->GetPolicyFor(policy_type_, settings_entity_id_);
  if (policy) {
    if (refresh_state_ != REFRESH_NONE) {
      refresh_state_ = REFRESH_POLICY_STORE;
    }
    policy_pending_validation_signature_ = policy->policy_data_signature();
    VLOG_POLICY(1, CBCM_ENROLLMENT)
        << PolicyTypeLogPrefix(policy_type_, settings_entity_id_)
        << "Policy fetched successfully. Storing policy.";
    store_->Store(*policy, client->fetched_invalidation_version());
  } else {
    LOG_POLICY(WARNING, CBCM_ENROLLMENT)
        << PolicyTypeLogPrefix(policy_type_, settings_entity_id_)
        << "Policy not found in response.";
    RefreshCompleted(false);
  }
}

void CloudPolicyService::OnRegistrationStateChanged(CloudPolicyClient* client) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (client_->is_registered()) {
    store_->SetRegistration(client_->dm_token(), client_->client_id());
  } else {
    store_->ClearRegistration();
  }
}

void CloudPolicyService::OnClientError(CloudPolicyClient* client) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  LOG_POLICY(ERROR, CBCM_ENROLLMENT)
      << PolicyTypeLogPrefix(policy_type_, settings_entity_id_)
      << "Failed to fetch policy: Client error: " << client_->last_dm_status();

  if (refresh_state_ == REFRESH_POLICY_FETCH) {
    RefreshCompleted(false);
  }
}

void CloudPolicyService::OnStoreLoaded(CloudPolicyStore* store) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Update the client with state from the store.
  const em::PolicyData* policy(store_->policy());

  // Timestamp.
  base::Time policy_timestamp;
  if (policy && policy->has_timestamp()) {
    policy_timestamp =
        base::Time::FromMillisecondsSinceUnixEpoch(policy->timestamp());
  }

  const base::Time& old_timestamp = client_->last_policy_timestamp();
  if (!policy_timestamp.is_null() && !old_timestamp.is_null() &&
      policy_timestamp != old_timestamp) {
    const base::TimeDelta age = policy_timestamp - old_timestamp;
    if (policy_type_ == dm_protocol::GetChromeUserPolicyType()) {
      UMA_HISTOGRAM_CUSTOM_COUNTS("Enterprise.PolicyUpdatePeriod.User",
                                  age.InDays(), 1, 1000, 100);
    } else if (policy_type_ == dm_protocol::kChromeDevicePolicyType) {
      UMA_HISTOGRAM_CUSTOM_COUNTS("Enterprise.PolicyUpdatePeriod.Device",
                                  age.InDays(), 1, 1000, 100);
    } else if (IsMachineLevelUserCloudPolicyType(policy_type_)) {
      UMA_HISTOGRAM_CUSTOM_COUNTS(
          "Enterprise.PolicyUpdatePeriod.MachineLevelUser", age.InDays(), 1,
          1000, 100);
    }
  }
  client_->set_last_policy_timestamp(policy_timestamp);

  // Public key version.
  if (policy && policy->has_public_key_version()) {
    VLOG_POLICY(1, CBCM_ENROLLMENT)
        << PolicyTypeLogPrefix(policy_type_, settings_entity_id_)
        << "Policy from store has public key version, setting it in the "
           "client."
        << policy->public_key_version();
    client_->set_public_key_version(policy->public_key_version());
  } else {
    VLOG_POLICY(1, CBCM_ENROLLMENT)
        << PolicyTypeLogPrefix(policy_type_, settings_entity_id_)
        << "Policy from store does not have public key version, clearing it in "
           "the client.";
    client_->clear_public_key_version();
  }

  // Finally, set up registration if necessary.
  if (policy && policy->has_request_token() && policy->has_device_id() &&
      !client_->is_registered()) {
    DVLOG_POLICY(1, CBCM_ENROLLMENT)
        << "Setting up registration for device id: " << policy->device_id();
    std::vector<std::string> user_affiliation_ids(
        policy->user_affiliation_ids().begin(),
        policy->user_affiliation_ids().end());
    client_->SetupRegistration(policy->request_token(), policy->device_id(),
                               user_affiliation_ids);
  }

  ValidationAction action = kLoad;
  if (refresh_state_ == REFRESH_POLICY_STORE) {
    action = kStore;
    RefreshCompleted(true);
  }

  CheckInitializationCompleted();
  ReportValidationResult(store, action);
}

void CloudPolicyService::OnStoreError(CloudPolicyStore* store) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  ValidationAction action = kLoad;
  if (refresh_state_ == REFRESH_POLICY_STORE) {
    action = kStore;
    LOG_POLICY(ERROR, CBCM_ENROLLMENT)
        << PolicyTypeLogPrefix(policy_type_, settings_entity_id_)
        << "Policy store error, completing refresh with failure.";
    RefreshCompleted(false);
  }
  CheckInitializationCompleted();
  ReportValidationResult(store, action);
}

void CloudPolicyService::ReportValidationResult(CloudPolicyStore* store,
                                                ValidationAction action) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  const CloudPolicyValidatorBase::ValidationResult* validation_result =
      store->validation_result();
  if (!validation_result) {
    return;
  }

  if (policy_pending_validation_signature_.empty() ||
      policy_pending_validation_signature_ !=
          validation_result->policy_data_signature) {
    return;
  }
  policy_pending_validation_signature_.clear();

  if (validation_result->policy_token.empty()) {
    return;
  }

  if (validation_result->status ==
          CloudPolicyValidatorBase::Status::VALIDATION_OK &&
      validation_result->value_validation_issues.empty()) {
    return;
  }

  // TODO(hendrich): https://crbug.com/794848
  // Update the status to reflect value validation errors/warnings. For now we
  // don't want to reject policies on value validation errors, therefore the
  // validation result will be |VALIDATION_OK| even though we might have value
  // validation errors/warnings.
  // Also update UploadPolicyValidationReport to only receive |policy_type_| and
  // |validation_result|.
  CloudPolicyValidatorBase::Status status = validation_result->status;
  if (status == CloudPolicyValidatorBase::Status::VALIDATION_OK) {
    status = CloudPolicyValidatorBase::Status::VALIDATION_VALUE_WARNING;
    for (const ValueValidationIssue& issue :
         validation_result->value_validation_issues) {
      if (issue.severity == ValueValidationIssue::Severity::kError) {
        status = CloudPolicyValidatorBase::Status::VALIDATION_VALUE_ERROR;
        break;
      }
    }
  }

  VLOG_POLICY(2, CBCM_ENROLLMENT) << "Uploading Policy Validation Report.";
  client_->UploadPolicyValidationReport(
      status, validation_result->value_validation_issues, action, policy_type_,
      validation_result->policy_token);
}

void CloudPolicyService::CheckInitializationCompleted() {
  if (!IsInitializationComplete() && store_->is_initialized()) {
    initialization_complete_ = true;
    for (auto& observer : observers_) {
      observer.OnCloudPolicyServiceInitializationCompleted();
    }
  }
}

void CloudPolicyService::RefreshCompleted(bool success) {
  if (!initial_policy_refresh_result_.has_value()) {
    initial_policy_refresh_result_ = success;
  }

  // If there was an error while fetching the policies the first time, assume
  // that there are no policies until the next retry.
  if (!success) {
    DVLOG_POLICY(2, POLICY_FETCHING)
        << PolicyTypeLogPrefix(policy_type_, settings_entity_id_)
        << "Error while fetching policy. No policies until the next retry.";
    store_->SetFirstPoliciesLoaded(true);
  }
  VLOG_POLICY(1, CBCM_ENROLLMENT)
      << PolicyTypeLogPrefix(policy_type_, settings_entity_id_)
      << "Policy fetch succeeded.";
  // Clear state and |refresh_callbacks_| before actually invoking them, s.t.
  // triggering new policy fetches behaves as expected.
  std::vector<RefreshPolicyCallback> callbacks;
  callbacks.swap(refresh_callbacks_);
  refresh_state_ = REFRESH_NONE;

  for (auto& callback : callbacks) {
    std::move(callback).Run(success);
  }

  for (auto& observer : observers_) {
    observer.OnPolicyRefreshed(success);
  }
}

void CloudPolicyService::AddObserver(Observer* observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  observers_.AddObserver(observer);
}

void CloudPolicyService::RemoveObserver(Observer* observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  observers_.RemoveObserver(observer);
}

}  // namespace policy
