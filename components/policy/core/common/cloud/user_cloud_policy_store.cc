// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/policy/core/common/cloud/user_cloud_policy_store.h"

#include <stddef.h>

#include <algorithm>
#include <cstdint>
#include <utility>

#include "base/feature_list.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/metrics/histogram_functions.h"
#include "base/numerics/safe_conversions.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/policy/core/common/cloud/cloud_policy_util.h"
#include "components/policy/core/common/features.h"
#include "components/policy/core/common/policy_logger.h"
#include "components/policy/core/common/policy_switches.h"
#include "components/policy/proto/cloud_policy.pb.h"
#include "components/policy/proto/device_management_backend.pb.h"
#include "components/policy/proto/policy_signing_key.pb.h"
#include "google_apis/gaia/gaia_auth_util.h"

namespace em = enterprise_management;

namespace policy {

namespace {

enum class DiskWriteStatus {
  kSuccess = 0,
  kDirectoryCreateFailed = 1,
  kFileWriteFailed = 2,
  kMaxValue = kFileWriteFailed
};

// Subdirectory in the user's profile for storing user policies.
const base::FilePath::CharType kPolicyDir[] = FILE_PATH_LITERAL("Policy");
// File in the above directory for storing user policy data.
const base::FilePath::CharType kPolicyCacheFile[] =
    FILE_PATH_LITERAL("User Policy");
// File in the above directory for storing policy signing key data.
const base::FilePath::CharType kKeyCacheFile[] =
    FILE_PATH_LITERAL("Signing Key");

// File in the above directory for storing extension install policy data.
const base::FilePath::CharType kExtensionInstallPolicyCacheFile[] =
    FILE_PATH_LITERAL("User Extension Install Policy");
// File in the above directory for storing extension install policy signing key
// data.
const base::FilePath::CharType kExtensionInstallKeyCacheFile[] =
    FILE_PATH_LITERAL("User Extension Install Signing Key");
// Maximum policy signing key size that will be loaded, in bytes.
const size_t kKeySizeLimit = 16 * 1024;

// Returns the maximum number of bytes to read from a policy cache file of
// `policy_scope`. Policy is downloaded and validated without a size limit, so
// this only guards against reading a pathologically large file during startup.
// Machine level caches are loaded before the FeatureList is initialized, so
// features::kUserPolicyCacheSizeLimit only applies to user caches.
size_t GetPolicySizeLimit(std::optional<PolicyScope> policy_scope) {
  static constexpr size_t kPolicySizeLimit = 20 * 1024 * 1024;
  // Limit for user caches when features::kUserPolicyCacheSizeLimit is
  // disabled. It is also the lowest limit the feature parameter can set.
  static constexpr int kUserPolicyFallbackSizeLimitMb = 2;

  if (policy_scope != POLICY_SCOPE_USER || !base::FeatureList::GetInstance()) {
    return kPolicySizeLimit;
  }
  const int limit_mb =
      base::FeatureList::IsEnabled(features::kUserPolicyCacheSizeLimit)
          ? std::max(features::kUserPolicyCacheSizeLimitMb.Get(),
                     kUserPolicyFallbackSizeLimitMb)
          : kUserPolicyFallbackSizeLimitMb;
  return base::saturated_cast<size_t>(int64_t{limit_mb} * 1024 * 1024);
}

bool WriteStringToFile(const base::FilePath path, const std::string& data) {
  if (!base::CreateDirectory(path.DirName())) {
    DLOG_POLICY(WARNING, POLICY_FETCHING)
        << "Failed to create directory " << path.DirName().value();
    base::UmaHistogramEnumeration(
        "Enterprise.CloudPolicy.LocalCacheWriteStatus",
        DiskWriteStatus::kDirectoryCreateFailed);
    return false;
  }

  if (!base::WriteFile(path, data)) {
    DLOG_POLICY(WARNING, POLICY_FETCHING) << "Failed to write " << path.value();
    base::UmaHistogramEnumeration(
        "Enterprise.CloudPolicy.LocalCacheWriteStatus",
        DiskWriteStatus::kFileWriteFailed);
    return false;
  }

  base::UmaHistogramEnumeration("Enterprise.CloudPolicy.LocalCacheWriteStatus",
                                DiskWriteStatus::kSuccess);
  return true;
}

// Stores policy to the backing file (must be called via a task on
// the background thread).
void StorePolicyToDiskOnBackgroundThread(
    const base::FilePath& policy_path,
    const base::FilePath& key_path,
    const em::PolicyFetchResponse& policy) {
  DVLOG_POLICY(1, POLICY_PROCESSING)
      << "Storing policy to " << policy_path.value();
  std::string data;
  if (!policy.SerializeToString(&data)) {
    DLOG_POLICY(WARNING, POLICY_PROCESSING)
        << "Failed to serialize policy data";
    return;
  }

  if (!WriteStringToFile(policy_path, data)) {
    return;
  }

  if (policy.has_new_public_key()) {
    // Write the new public key and its verification signature/key to a file.
    em::PolicySigningKey key_info;
    key_info.set_signing_key(policy.new_public_key());
    key_info.set_signing_key_signature(
        policy.new_public_key_verification_signature_deprecated());
    key_info.set_new_public_key_verification_data(
        policy.new_public_key_verification_data());
    key_info.set_new_public_key_verification_data_signature(
        policy.new_public_key_verification_data_signature());
    key_info.set_verification_key(GetPolicyVerificationKey());
    std::string key_data;
    if (!key_info.SerializeToString(&key_data)) {
      DLOG_POLICY(WARNING, POLICY_PROCESSING)
          << "Failed to serialize policy signing key";
      return;
    }

    WriteStringToFile(key_path, key_data);
  }
}

}  // namespace

PolicyLoadResult::PolicyLoadResult() = default;

PolicyLoadResult::PolicyLoadResult(const PolicyLoadResult& other)
    : status(other.status),
      policy(other.policy),
      key(other.key),
      doing_key_rotation(other.doing_key_rotation),
      fallback(other.fallback
                   ? std::make_unique<PolicyLoadResult>(*other.fallback)
                   : nullptr) {}

PolicyLoadResult& PolicyLoadResult::operator=(const PolicyLoadResult& other) {
  if (this != &other) {
    status = other.status;
    policy = other.policy;
    key = other.key;
    doing_key_rotation = other.doing_key_rotation;
    fallback = other.fallback
                   ? std::make_unique<PolicyLoadResult>(*other.fallback)
                   : nullptr;
  }
  return *this;
}

PolicyLoadResult::PolicyLoadResult(PolicyLoadResult&&) = default;
PolicyLoadResult& PolicyLoadResult::operator=(PolicyLoadResult&&) = default;
PolicyLoadResult::~PolicyLoadResult() = default;

DesktopCloudPolicyStore::DesktopCloudPolicyStore(
    const base::FilePath& policy_path,
    const base::FilePath& key_path,
    const std::string& policy_type,
    PolicyLoadFilter policy_load_filter,
    scoped_refptr<base::SequencedTaskRunner> background_task_runner,
    PolicyScope policy_scope)
    : UserCloudPolicyStoreBase(background_task_runner,
                               policy_scope,
                               policy_type),
      policy_path_(policy_path),
      key_path_(key_path),
      policy_load_filter_(std::move(policy_load_filter)) {
  DCHECK(IsChromePolicyType(policy_type) ||
         IsExtensionInstallPolicyType(policy_type));
}

DesktopCloudPolicyStore::~DesktopCloudPolicyStore() = default;

void DesktopCloudPolicyStore::LoadImmediately() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  VLOG_POLICY(1, POLICY_PROCESSING)
      << PolicyTypeLogPrefix(policy_type(), std::string())
      << "Initiating immediate policy load from disk";
  // Cancel any pending Load/Store/Validate operations.
  weak_factory_.InvalidateWeakPtrs();
  // Load the policy from disk...
  PolicyLoadResult result = LoadAndFilterPolicyFromDisk(
      policy_path_, key_path_, policy_load_filter_, policy_scope());
  // ...and install it, reporting success/failure to any observers.
  PolicyLoaded(false, std::move(result));
}

void DesktopCloudPolicyStore::Clear() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  background_task_runner()->PostTask(FROM_HERE,
                                     base::GetDeleteFileCallback(policy_path_));
  background_task_runner()->PostTask(FROM_HERE,
                                     base::GetDeleteFileCallback(key_path_));
  ResetPolicy();
  policy_map_.Clear();
  policy_signature_public_key_.clear();
  persisted_policy_key_.clear();
  NotifyStoreLoaded();
}

void DesktopCloudPolicyStore::Load() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  VLOG_POLICY(1, POLICY_PROCESSING)
      << PolicyTypeLogPrefix(policy_type(), std::string())
      << "Initiating policy load from disk";
  // Cancel any pending Load/Store/Validate operations.
  weak_factory_.InvalidateWeakPtrs();

  // Start a new Load operation and have us get called back when it is
  // complete.
  background_task_runner()->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(&DesktopCloudPolicyStore::LoadAndFilterPolicyFromDisk,
                     policy_path_, key_path_, policy_load_filter_,
                     policy_scope()),
      base::BindOnce(&DesktopCloudPolicyStore::PolicyLoaded,
                     weak_factory_.GetWeakPtr(), true));
}

// static
PolicyLoadResult DesktopCloudPolicyStore::LoadAndFilterPolicyFromDisk(
    const base::FilePath& policy_path,
    const base::FilePath& key_path,
    const PolicyLoadFilter& policy_load_filter,
    PolicyScope policy_scope) {
  policy::PolicyLoadResult result = DesktopCloudPolicyStore::LoadPolicyFromDisk(
      policy_path, key_path, policy_scope);
  return policy_load_filter ? policy_load_filter.Run(std::move(result))
                            : result;
}

// static
PolicyLoadResult DesktopCloudPolicyStore::LoadPolicyFromDisk(
    const base::FilePath& policy_path,
    const base::FilePath& key_path,
    std::optional<PolicyScope> policy_scope) {
  policy::PolicyLoadResult result;
  // If the backing file does not exist, just return. We don't verify the key
  // path here, because the key is optional (the validation code will fail if
  // the key does not exist but the loaded policy is unsigned).
  if (!base::PathExists(policy_path)) {
    result.status = policy::LOAD_RESULT_NO_POLICY_FILE;
    return result;
  }

  if (policy_scope.has_value()) {
    std::optional<int64_t> file_size = base::GetFileSize(policy_path);
    if (file_size.has_value()) {
      base::UmaHistogramCounts10000(
          policy_scope.value() == POLICY_SCOPE_MACHINE
              ? "Enterprise.CloudPolicy.LocalCacheSize.Machine"
              : "Enterprise.CloudPolicy.LocalCacheSize.User",
          base::saturated_cast<int>(file_size.value() / 1024));
    }
  }

  std::string data;

  if (!base::ReadFileToStringWithMaxSize(policy_path, &data,
                                         GetPolicySizeLimit(policy_scope)) ||
      !result.policy.ParseFromString(data)) {
    LOG_POLICY(WARNING, POLICY_FETCHING)
        << "Failed to read or parse policy data from " << policy_path.value();
    result.status = policy::LOAD_RESULT_LOAD_ERROR;
    return result;
  }

  result.status = policy::LOAD_RESULT_SUCCESS;

  if (key_path.empty()) {
    return result;
  }

  if (!base::ReadFileToStringWithMaxSize(key_path, &data, kKeySizeLimit) ||
      !result.key.ParseFromString(data)) {
    LOG_POLICY(ERROR, POLICY_FETCHING)
        << "Failed to read or parse key data from " << key_path.value();
    result.key.clear_signing_key();
  }

  return result;
}

void DesktopCloudPolicyStore::PolicyLoaded(bool validate_in_background,
                                           PolicyLoadResult result) {
  switch (result.status) {
    case LOAD_RESULT_LOAD_ERROR:
      status_ = STATUS_LOAD_ERROR;
      NotifyStoreError();
      break;

    case LOAD_RESULT_NO_POLICY_FILE:
      VLOG_POLICY(1, POLICY_PROCESSING)
          << PolicyTypeLogPrefix(policy_type(), std::string())
          << "No policy found on disk";
      NotifyStoreLoaded();
      break;

    case LOAD_RESULT_SUCCESS: {
      // Found policy on disk - need to validate it before it can be used.
      std::unique_ptr<em::PolicyFetchResponse> cloud_policy(
          new em::PolicyFetchResponse(result.policy));
      std::unique_ptr<em::PolicySigningKey> key =
          std::make_unique<em::PolicySigningKey>(result.key);

      bool doing_key_rotation = result.doing_key_rotation;
      if (key && (!key->has_verification_key() ||
                  key->verification_key() != GetPolicyVerificationKey())) {
        // The cached key didn't match our current key, so we're doing a key
        // rotation - make sure we request a new key from the server on our
        // next fetch.
        doing_key_rotation = true;
        LOG_POLICY(WARNING, POLICY_PROCESSING)
            << PolicyTypeLogPrefix(policy_type(), std::string())
            << "Verification key rotation detected";
      }
      VLOG_POLICY(1, POLICY_PROCESSING)
          << PolicyTypeLogPrefix(policy_type(), std::string())
          << "Loading policy from disk, doing_key_rotation: "
          << doing_key_rotation;
      Validate(std::move(cloud_policy), std::move(key), validate_in_background,
               base::BindOnce(
                   &DesktopCloudPolicyStore::InstallLoadedPolicyAfterValidation,
                   weak_factory_.GetWeakPtr(), doing_key_rotation,
                   result.key.has_signing_key() ? result.key.signing_key()
                                                : std::string(),
                   std::move(result.fallback), validate_in_background));
      break;
    }
    default:
      NOTREACHED();
  }
}

void DesktopCloudPolicyStore::ValidateKeyAndSignature(
    CloudPolicyValidatorBase* validator,
    const em::PolicySigningKey* cached_key,
    const std::string& owning_domain) {
  VLOG_POLICY(1, POLICY_PROCESSING)
      << PolicyTypeLogPrefix(policy_type(), std::string())
      << "Has cached key: " << cached_key;
  // There are 4 cases:
  //
  // 1) Validation after loading from cache with no cached key.
  // Action: Just validate signature with an empty key - this will result in
  // a failed validation and the cached policy will be rejected.
  //
  // 2) Validation after loading from cache with a cached key
  // Action: Validate signature on policy blob but don't allow key rotation.
  //
  // 3) Validation after loading new policy from the server with no cached key
  // Action: Validate as initial key provisioning (case where we are migrating
  // from unsigned policy)
  //
  // 4) Validation after loading new policy from the server with a cached key
  // Action: Validate as normal, and allow key rotation.
  if (cached_key) {
    // Case #1/#2 - loading from cache. Validate the cached key (if no key,
    // then the validation will fail), then do normal policy data signature
    // validation using the cached key.

    // Loading from cache should not change the cached keys.
    DCHECK(persisted_policy_key_.empty() ||
           persisted_policy_key_ == cached_key->signing_key());
    if (!cached_key->has_signing_key()) {
      DLOG_POLICY(WARNING, POLICY_PROCESSING)
          << PolicyTypeLogPrefix(policy_type(), std::string())
          << "Unsigned policy blob detected";
    }

    validator->ValidateCachedKey(
        cached_key->signing_key(), cached_key->signing_key_signature(),
        owning_domain, cached_key->new_public_key_verification_data(),
        cached_key->new_public_key_verification_data_signature());
    // Loading from cache, so don't allow key rotation.
    validator->ValidateSignature(cached_key->signing_key());
  } else {
    // No passed cached_key - this is not validating the initial policy load
    // from cache, but rather an update from the server.
    if (persisted_policy_key_.empty()) {
      // Case #3 - no valid existing policy key (either this is the initial
      // policy fetch, or we're doing a key rotation), so this new policy fetch
      // should include an initial key provision.
      validator->ValidateInitialKey(owning_domain);
    } else {
      // Case #4 - verify new policy with existing key. We always allow key
      // rotation - the verification key will prevent invalid policy from being
      // injected. |persisted_policy_key_| is already known to be valid, so no
      // need to verify via ValidateCachedKey().
      validator->ValidateSignatureAllowingRotation(persisted_policy_key_,
                                                   owning_domain);
    }
  }
}

void DesktopCloudPolicyStore::InstallLoadedPolicyAfterValidation(
    bool doing_key_rotation,
    const std::string& signing_key,
    std::unique_ptr<PolicyLoadResult> fallback,
    bool fallback_validate_in_background,
    CloudPolicyValidatorBase* validator) {
  validation_result_ = validator->GetValidationResult();
  if (!validator->success()) {
    VLOG_POLICY(1, POLICY_PROCESSING)
        << PolicyTypeLogPrefix(policy_type(), std::string())
        << "Validation failed: status=" << validator->status();
    if (fallback) {
      VLOG_POLICY(1, POLICY_PROCESSING)
          << PolicyTypeLogPrefix(policy_type(), std::string())
          << "Attempting to load fallback policy cache";
      PolicyLoaded(fallback_validate_in_background, std::move(*fallback));
      return;
    }
    status_ = STATUS_VALIDATION_ERROR;
    NotifyStoreError();
    return;
  }

  VLOG_POLICY(1, POLICY_PROCESSING)
      << PolicyTypeLogPrefix(policy_type(), std::string())
      << "Validation succeeded - installing policy";
  VLOG_POLICY(1, POLICY_PROCESSING)
      << PolicyTypeLogPrefix(policy_type(), std::string())
      << "Device ID: " << validator->policy_data()->device_id();

  // If we're doing a key rotation, clear the public key version so a future
  // policy fetch will force regeneration of the keys.
  if (doing_key_rotation) {
    validator->policy_data()->clear_public_key_version();
    persisted_policy_key_.clear();
  } else {
    // Policy validation succeeded, so we know the signing key is good.
    persisted_policy_key_ = signing_key;
  }

  InstallPolicy(std::move(validator->policy_data()), validator,
                persisted_policy_key_);
  status_ = STATUS_OK;
  NotifyStoreLoaded();
}

void DesktopCloudPolicyStore::Store(const em::PolicyFetchResponse& policy) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Cancel all pending requests.
  weak_factory_.InvalidateWeakPtrs();

  std::unique_ptr<em::PolicyFetchResponse> policy_copy(
      new em::PolicyFetchResponse(policy));
  // TODO(crbug.com/449178423): Remove this and pass the policy type to the
  // CloudPolicyStore::Store method.
  em::PolicyData policy_data;
  policy_data.ParseFromString(policy.policy_data());
  Validate(std::move(policy_copy), std::unique_ptr<em::PolicySigningKey>(),
           true,
           base::BindOnce(&DesktopCloudPolicyStore::OnPolicyToStoreValidated,
                          weak_factory_.GetWeakPtr()));
}

void DesktopCloudPolicyStore::ResetPolicyKey() {
  persisted_policy_key_.clear();
}

void DesktopCloudPolicyStore::OnPolicyToStoreValidated(
    CloudPolicyValidatorBase* validator) {
  validation_result_ = validator->GetValidationResult();
  VLOG_POLICY(1, POLICY_PROCESSING)
      << PolicyTypeLogPrefix(policy_type(), std::string())
      << "Policy validation complete: status = " << validator->status();
  if (!validator->success()) {
    status_ = STATUS_VALIDATION_ERROR;
    NotifyStoreError();
    return;
  }

  // Persist the validated policy (just fire a task - don't bother getting a
  // reply because we can't do anything if it fails).
  background_task_runner()->PostTask(
      FROM_HERE,
      base::BindRepeating(&StorePolicyToDiskOnBackgroundThread, policy_path_,
                          key_path_, *validator->policy()));

  // If the key was rotated, update our local cache of the key.
  if (validator->policy()->has_new_public_key()) {
    persisted_policy_key_ = validator->policy()->new_public_key();
  }

  InstallPolicy(std::move(validator->policy_data()), validator,
                persisted_policy_key_);
  status_ = STATUS_OK;
  NotifyStoreLoaded();
}

UserCloudPolicyStore::UserCloudPolicyStore(
    const base::FilePath& policy_path,
    const base::FilePath& key_path,
    const std::string& policy_type,
    scoped_refptr<base::SequencedTaskRunner> background_task_runner)
    : DesktopCloudPolicyStore(policy_path,
                              key_path,
                              policy_type,
                              PolicyLoadFilter(),
                              background_task_runner,
                              PolicyScope::POLICY_SCOPE_USER) {
  CHECK(IsUserLevelPolicyType(policy_type));
}

UserCloudPolicyStore::~UserCloudPolicyStore() = default;

// static
std::unique_ptr<UserCloudPolicyStore> UserCloudPolicyStore::Create(
    const base::FilePath& profile_path,
    scoped_refptr<base::SequencedTaskRunner> background_task_runner) {
  base::FilePath policy_path =
      profile_path.Append(kPolicyDir).Append(kPolicyCacheFile);
  base::FilePath key_path =
      profile_path.Append(kPolicyDir).Append(kKeyCacheFile);
  return base::WrapUnique(new UserCloudPolicyStore(
      policy_path, key_path, dm_protocol::GetChromeUserPolicyType(),
      background_task_runner));
}

void UserCloudPolicyStore::SetSigninAccountId(const AccountId& account_id) {
  account_id_ = account_id;
}

// static
std::unique_ptr<UserCloudPolicyStore>
UserCloudPolicyStore::CreateForExtensionInstall(
    const base::FilePath& profile_path,
    scoped_refptr<base::SequencedTaskRunner> background_task_runner) {
  base::FilePath policy_path =
      profile_path.Append(kPolicyDir).Append(kExtensionInstallPolicyCacheFile);
  base::FilePath key_path =
      profile_path.Append(kPolicyDir).Append(kExtensionInstallKeyCacheFile);
  return base::WrapUnique(new UserCloudPolicyStore(
      policy_path, key_path,
      dm_protocol::kChromeExtensionInstallUserCloudPolicyType,
      background_task_runner));
}

// static
void UserCloudPolicyStore::PreReadPolicyFiles(
    const base::FilePath& profile_path) {
  base::FilePath policy_dir = profile_path.Append(kPolicyDir);
  // Pass sequential=false so POSIX issues POSIX_FADV_WILLNEED (which populates
  // the page cache across close()) instead of POSIX_FADV_SEQUENTIAL.
  base::PreReadFile(policy_dir.Append(kPolicyCacheFile),
                    /*is_executable=*/false, /*sequential=*/false);
  base::PreReadFile(policy_dir.Append(kKeyCacheFile), /*is_executable=*/false,
                    /*sequential=*/false);
}

void UserCloudPolicyStore::Validate(
    std::unique_ptr<em::PolicyFetchResponse> policy,
    std::unique_ptr<em::PolicySigningKey> cached_key,
    bool validate_in_background,
    CloudPolicyValidatorBase::CompletionCallback callback) {
  std::unique_ptr<CloudPolicyValidatorBase> validator = CreateValidator(
      std::move(policy), CloudPolicyValidatorBase::TIMESTAMP_VALIDATED);

  // Extract the owning domain from the signed-in user (if any is set yet).
  // If there's no owning domain, then the code just ensures that the policy
  // is self-consistent (that the keys are signed with the same domain that the
  // username field in the policy contains). UserPolicySigninServerBase will
  // verify that the username matches the signed in user once profile
  // initialization is complete (http://crbug.com/342327).
  std::string owning_domain;

  // Validate the account id if the user is signed in. The account_id_ can
  // be empty during initial policy load because this happens before the
  // Prefs subsystem is initialized.
  if (account_id_.is_valid() && !IsFakeDmserverEnabled()) {
    VLOG_POLICY(1, POLICY_PROCESSING)
        << PolicyTypeLogPrefix(policy_type(), std::string())
        << "Validating account: " << account_id_;
    validator->ValidateUser(account_id_);
    owning_domain = gaia::ExtractDomainName(gaia::CanonicalizeEmail(
        gaia::SanitizeEmail(account_id_.GetUserEmail())));
  }

  ValidateKeyAndSignature(validator.get(), cached_key.get(), owning_domain);

  if (validate_in_background) {
    // Start validation in the background.
    CloudPolicyValidatorBase::StartValidation(std::move(validator),
                                              std::move(callback));
  } else {
    // Run validation immediately and invoke the callback with the results.
    validator->RunValidation();
    std::move(callback).Run(validator.get());
  }
}

}  // namespace policy
