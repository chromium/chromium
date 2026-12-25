// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/policy/core/device_local_account_policy_store.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/sequence_checker.h"
#include "base/syslog_logging.h"
#include "base/task/sequenced_task_runner.h"
#include "chromeos/ash/components/dbus/session_manager/policy_descriptor.h"
#include "chromeos/ash/components/policy/value_validation/onc_user_policy_value_validator.h"
#include "chromeos/dbus/common/blocking_method_caller.h"
#include "components/ownership/owner_key_util.h"
#include "components/policy/core/common/cloud/cloud_policy_util.h"
#include "components/policy/core/common/cloud/device_management_service.h"
#include "components/policy/core/common/external_data_fetcher.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/proto/cloud_policy.pb.h"
#include "components/policy/proto/device_management_backend.pb.h"

using RetrievePolicyResponseType =
    ash::SessionManagerClient::RetrievePolicyResponseType;

namespace em = enterprise_management;

namespace policy {

BASE_FEATURE(kDeviceLocalAccountPolicyRetryOnOwnerKeyRotation,
             base::FEATURE_ENABLED_BY_DEFAULT);

DeviceLocalAccountPolicyStore::DeviceLocalAccountPolicyStore(
    const std::string& account_id,
    ash::SessionManagerClient* session_manager_client,
    ash::DeviceSettingsService* device_settings_service,
    scoped_refptr<base::SequencedTaskRunner> background_task_runner,
    scoped_refptr<base::SequencedTaskRunner> first_load_task_runner)
    : UserCloudPolicyStoreBase(background_task_runner,
                               PolicyScope::POLICY_SCOPE_USER,
                               dm_protocol::kChromePublicAccountPolicyType),
      first_load_task_runner_(first_load_task_runner),
      account_id_(account_id),
      session_manager_client_(session_manager_client),
      device_settings_service_(device_settings_service) {}

DeviceLocalAccountPolicyStore::~DeviceLocalAccountPolicyStore() = default;

void DeviceLocalAccountPolicyStore::Load() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Cancel all pending requests.
  weak_factory_.InvalidateWeakPtrs();

  login_manager::PolicyDescriptor descriptor = ash::MakePolicyDescriptor(
      login_manager::ACCOUNT_TYPE_DEVICE_LOCAL_ACCOUNT,
      login_manager::POLICY_DOMAIN_CHROME, account_id_);
  session_manager_client_->RetrievePolicy(
      descriptor,
      base::BindOnce(&DeviceLocalAccountPolicyStore::ValidateLoadedPolicyBlob,
                     weak_factory_.GetWeakPtr(),
                     true /*validate_in_background*/));
}

std::unique_ptr<CloudPolicyValidatorBase>
DeviceLocalAccountPolicyStore::CreateValidator(
    std::unique_ptr<em::PolicyFetchResponse> policy,
    CloudPolicyValidatorBase::ValidateTimestampOption option) {
  NOTREACHED() << "DeviceLocalAccountPolicyStore::Validate already creates a "
                  "validator";
}

void DeviceLocalAccountPolicyStore::LoadImmediately() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // This blocking D-Bus call is in the startup path and will block the UI
  // thread. This only happens when the Profile is created synchronously, which
  // on Chrome OS happens whenever the browser is restarted into the same
  // session, that is when the browser crashes, or right after signin if
  // the user has flags configured in about:flags.
  // However, on those paths we must load policy synchronously so that the
  // Profile initialization never sees unmanaged prefs, which would lead to
  // data loss. http://crbug.com/40326003

  // Cancel all running async loads.
  weak_factory_.InvalidateWeakPtrs();

  std::string policy_blob;
  login_manager::PolicyDescriptor descriptor = ash::MakePolicyDescriptor(
      login_manager::ACCOUNT_TYPE_DEVICE_LOCAL_ACCOUNT,
      login_manager::POLICY_DOMAIN_CHROME, account_id_);
  RetrievePolicyResponseType response =
      session_manager_client_->BlockingRetrievePolicy(descriptor, &policy_blob);
  if (chromeos::BlockingMethodCaller::IsAbortedForShutdown()) {
    // Do not call `NotifyStoreError()` while shutting down.
    return;
  }
  ValidateLoadedPolicyBlob(false /*validate_in_background*/, response,
                           policy_blob);
}

void DeviceLocalAccountPolicyStore::Store(
    const em::PolicyFetchResponse& policy) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Cancel all pending requests.
  weak_factory_.InvalidateWeakPtrs();
  // A new policy supersedes the pending retry.
  CancelOwnerKeyRotationRetry();

  CheckKeyAndValidate(
      true, std::make_unique<em::PolicyFetchResponse>(policy),
      true /*validate_in_background*/,
      base::BindOnce(&DeviceLocalAccountPolicyStore::OnPolicyToStoreValidated,
                     weak_factory_.GetWeakPtr(),
                     /*allow_key_rotation_retry=*/true));
}

void DeviceLocalAccountPolicyStore::ValidateLoadedPolicyBlob(
    bool validate_in_background,
    RetrievePolicyResponseType response_type,
    const std::string& policy_blob) {
  if (response_type != RetrievePolicyResponseType::SUCCESS ||
      policy_blob.empty()) {
    status_ = CloudPolicyStore::STATUS_LOAD_ERROR;
    NotifyStoreError();
  } else {
    std::unique_ptr<em::PolicyFetchResponse> policy(
        new em::PolicyFetchResponse());
    if (policy->ParseFromString(policy_blob)) {
      SYSLOG(INFO) << "Loaded policy parsed, account_id: " << account_id_;
      CheckKeyAndValidate(
          false, std::move(policy), validate_in_background,
          base::BindOnce(&DeviceLocalAccountPolicyStore::UpdatePolicy,
                         weak_factory_.GetWeakPtr()));
    } else {
      status_ = CloudPolicyStore::STATUS_PARSE_ERROR;
      NotifyStoreError();
    }
  }
}

void DeviceLocalAccountPolicyStore::UpdatePolicy(
    const std::string& signature_validation_public_key,
    CloudPolicyValidatorBase* validator) {
  SYSLOG(INFO) << "Update policy for account: " << account_id_;
  // Validator is not created when device ownership is not set up yet. Do not
  // propagate the error in such case since it is recoverable.
  if (!validator) {
    LOG(ERROR) << "Validator is not created";
    status_ = CloudPolicyStore::STATUS_BAD_STATE;
    NotifyStoreLoaded();
    return;
  }

  CHECK(!signature_validation_public_key.empty(), base::NotFatalUntil::M160);
  validation_result_ = validator->GetValidationResult();

  if (!validator->success()) {
    status_ = STATUS_VALIDATION_ERROR;
    NotifyStoreError();
    return;
  }

  InstallPolicy(std::move(validator->policy_data()),
                validator,
                signature_validation_public_key);
  status_ = STATUS_OK;
  NotifyStoreLoaded();
}

void DeviceLocalAccountPolicyStore::OnPolicyToStoreValidated(
    bool allow_key_rotation_retry,
    const std::string& signature_validation_public_key,
    CloudPolicyValidatorBase* validator) {
  // Validator is not created when device ownership is not set up yet. Do not
  // propagate the error in such case since it is recoverable.
  if (!validator) {
    status_ = CloudPolicyStore::STATUS_BAD_STATE;
    NotifyStoreLoaded();
    return;
  }

  validation_result_ = validator->GetValidationResult();
  if (!validator->success()) {
    // The owner key may have rotated but not loaded yet.
    if (allow_key_rotation_retry &&
        validator->status() ==
            CloudPolicyValidatorBase::VALIDATION_BAD_SIGNATURE &&
        validator->policy() &&
        base::FeatureList::IsEnabled(
            kDeviceLocalAccountPolicyRetryOnOwnerKeyRotation) &&
        ScheduleOwnerKeyRotationRetry(std::move(validator->policy()),
                                      signature_validation_public_key)) {
      // The retry reports the result.
      return;
    }
    status_ = STATUS_VALIDATION_ERROR;
    NotifyStoreError();
    return;
  }

  std::string policy_blob;
  if (!validator->policy()->SerializeToString(&policy_blob)) {
    status_ = CloudPolicyStore::STATUS_SERIALIZE_ERROR;
    NotifyStoreError();
    return;
  }

  session_manager_client_->StoreDeviceLocalAccountPolicy(
      account_id_, policy_blob,
      base::BindOnce(&DeviceLocalAccountPolicyStore::HandleStoreResult,
                     weak_factory_.GetWeakPtr()));
}

void DeviceLocalAccountPolicyStore::HandleStoreResult(bool success) {
  if (!success) {
    status_ = CloudPolicyStore::STATUS_STORE_ERROR;
    NotifyStoreError();
  } else {
    Load();
  }
}

void DeviceLocalAccountPolicyStore::DeviceSettingsUpdated() {
  MaybeStartOwnerKeyRotationRetry();
}

void DeviceLocalAccountPolicyStore::OnDeviceSettingsServiceShutdown() {
  CancelOwnerKeyRotationRetry();
}

bool DeviceLocalAccountPolicyStore::ScheduleOwnerKeyRotationRetry(
    std::unique_ptr<em::PolicyFetchResponse> policy,
    const std::string& failed_public_key) {
  pending_retry_policy_ = std::move(policy);
  pending_retry_failed_public_key_ = failed_public_key;

  // The key may have changed during validation.
  if (MaybeStartOwnerKeyRotationRetry()) {
    return true;
  }

  SYSLOG(WARNING) << "Policy signature validation failed for " << account_id_
                  << ", waiting for the owner key to change to retry.";
  if (!device_settings_observation_.IsObserving()) {
    device_settings_observation_.Observe(device_settings_service_.get());
  }
  return false;
}

bool DeviceLocalAccountPolicyStore::MaybeStartOwnerKeyRotationRetry() {
  if (!pending_retry_policy_) {
    return false;
  }

  scoped_refptr<ownership::PublicKey> key =
      device_settings_service_->GetPublicKey();
  if (!key || key->is_empty() ||
      key->as_string() == pending_retry_failed_public_key_) {
    return false;
  }

  std::unique_ptr<em::PolicyFetchResponse> policy =
      std::move(pending_retry_policy_);
  CancelOwnerKeyRotationRetry();

  SYSLOG(INFO) << "Owner key changed, retrying policy validation for "
               << account_id_;
  // Cancel pending requests.
  weak_factory_.InvalidateWeakPtrs();
  CheckKeyAndValidate(
      true, std::move(policy), true /*validate_in_background*/,
      base::BindOnce(&DeviceLocalAccountPolicyStore::OnPolicyToStoreValidated,
                     weak_factory_.GetWeakPtr(),
                     /*allow_key_rotation_retry=*/false));
  return true;
}

void DeviceLocalAccountPolicyStore::CancelOwnerKeyRotationRetry() {
  pending_retry_policy_.reset();
  pending_retry_failed_public_key_.clear();
  device_settings_observation_.Reset();
}

void DeviceLocalAccountPolicyStore::CheckKeyAndValidate(
    bool valid_timestamp_required,
    std::unique_ptr<em::PolicyFetchResponse> policy,
    bool validate_in_background,
    ValidateCompletionCallback callback) {
  if (validate_in_background) {
    SYSLOG(INFO) << "Device ownership status: "
                 << device_settings_service_->GetOwnershipStatus();
    device_settings_service_->GetOwnershipStatusAsync(base::BindOnce(
        &DeviceLocalAccountPolicyStore::Validate, weak_factory_.GetWeakPtr(),
        valid_timestamp_required, std::move(policy), std::move(callback),
        validate_in_background));
  } else {
    ash::DeviceSettingsService::OwnershipStatus ownership_status =
        device_settings_service_->GetOwnershipStatus();
    Validate(valid_timestamp_required, std::move(policy), std::move(callback),
             validate_in_background, ownership_status);
  }
}

void DeviceLocalAccountPolicyStore::Validate(
    bool valid_timestamp_required,
    std::unique_ptr<em::PolicyFetchResponse> policy_response,
    ValidateCompletionCallback callback,
    bool validate_in_background,
    ash::DeviceSettingsService::OwnershipStatus ownership_status) {
  CHECK_NE(ash::DeviceSettingsService::OwnershipStatus::kOwnershipUnknown,
           ownership_status, base::NotFatalUntil::M160);
  const em::PolicyData* device_policy_data =
      device_settings_service_->policy_data();
  // Note that the key is obtained through the device settings service instead
  // of using |policy_signature_public_key_| member, as the latter one is
  // updated only after the successful installation of the policy.
  scoped_refptr<ownership::PublicKey> key =
      device_settings_service_->GetPublicKey();
  if (!key.get() || key->is_empty() || !device_policy_data) {
    LOG(ERROR) << "Failed policy validation, key: " << (key.get() != nullptr)
               << ", is_loaded: " << (key.get() ? !key->is_empty() : false)
               << ", device_policy_data: " << (device_policy_data != nullptr);
    std::move(callback).Run(/*signature_validation_public_key=*/std::string(),
                            /*validator=*/nullptr);
    return;
  }

  auto validator = std::make_unique<UserCloudPolicyValidator>(
      std::move(policy_response), GetValidationTaskRunner());
  validator->ValidateUsername(account_id_);
  validator->ValidatePolicyType(dm_protocol::kChromePublicAccountPolicyType);
  // The timestamp is verified when storing a new policy downloaded from the
  // server but not when loading a cached policy from disk.
  // See SessionManagerOperation::ValidateDeviceSettings for the rationale.
  validator->ValidateAgainstCurrentPolicy(
      policy(),
      valid_timestamp_required
          ? CloudPolicyValidatorBase::TIMESTAMP_VALIDATED
          : CloudPolicyValidatorBase::TIMESTAMP_NOT_VALIDATED,
      CloudPolicyValidatorBase::DM_TOKEN_NOT_REQUIRED,
      CloudPolicyValidatorBase::DEVICE_ID_NOT_REQUIRED);

  // Validate the DMToken to match what device policy has.
  validator->ValidateDMToken(device_policy_data->request_token(),
                             CloudPolicyValidatorBase::DM_TOKEN_REQUIRED);

  // Validate the device id to match what device policy has.
  validator->ValidateDeviceId(device_policy_data->device_id(),
                              CloudPolicyValidatorBase::DEVICE_ID_REQUIRED);

  validator->ValidatePayload();
  validator->ValidateSignature(key->as_string());

  if (validate_in_background) {
    // TODO(b/336629900): Remove the log when the root cause is identified.
    SYSLOG(INFO) << "Start validation for account: " << account_id_;
    UserCloudPolicyValidator::StartValidation(
        std::move(validator),
        base::BindOnce(std::move(callback), key->as_string()));
  } else {
    validator->RunValidation();
    std::move(callback).Run(
        /*signature_validation_public_key=*/key->as_string(),
        /*validator=*/validator.get());
  }
}

scoped_refptr<base::SequencedTaskRunner>
DeviceLocalAccountPolicyStore::GetValidationTaskRunner() const {
  // Before the store has policies, this returns the high priority
  // `first_load_task_runner_`. Once the store gets policies, this returns the
  // low priority `background_task_runner()`.
  //
  // This is necessary because MGS launch blocks on device local account policy
  // load, so policy tasks should run in a high USER_VISIBLE priority runner.
  // See crbug.com/263949579.
  return has_policy() ? background_task_runner() : first_load_task_runner_;
}

}  // namespace policy
