// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/policy/core/browser/cloud/user_cloud_management_status_fetcher.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/check_is_test.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/sequence_checker.h"
#include "base/strings/strcat.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/account_id/account_id.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/policy/core/common/cloud/cloud_policy_validator.h"
#include "components/policy/core/common/cloud/dmserver_job_configurations.h"
#include "components/policy/core/common/features.h"
#include "components/policy/core/common/policy_logger.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_proto_decoders.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"
#include "components/policy/proto/cloud_policy.pb.h"
#include "components/policy/proto/device_management_backend.pb.h"
#include "components/signin/public/base/oauth_consumer_id.h"
#include "components/signin/public/identity_manager/access_token_fetcher.h"
#include "components/signin/public/identity_manager/access_token_info.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "google_apis/gaia/core_account_id.h"
#include "google_apis/gaia/gaia_auth_util.h"
#include "google_apis/gaia/gaia_id.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"

namespace policy {

namespace {

// Histogram metric names, see
// `UserCloudManagementStatusFetcher::GetHistogramName()`.
constexpr char kResultMetric[] = "Result";
constexpr char kDmServerStatusMetric[] = "DmServerStatus";
constexpr char kLatencyMetric[] = "Latency";
constexpr char kPolicyParseResultMetric[] = "PolicyParseResult";

std::string_view CallerToHistogramInfix(
    UserCloudManagementStatusFetcher::Caller caller) {
  switch (caller) {
    case UserCloudManagementStatusFetcher::Caller::kSigninInterceptor:
      return "SigninInterceptor";
    case UserCloudManagementStatusFetcher::Caller::kProfileManagementDisclaimer:
      return "ProfileManagementDisclaimer";
  }
}

const base::Value* GetMandatoryPolicyValue(const PolicyMap& policy_map,
                                           const char* policy_name,
                                           base::Value::Type value_type) {
  const PolicyMap::Entry* entry = policy_map.Get(policy_name);
  if (!entry || entry->level != POLICY_LEVEL_MANDATORY) {
    return nullptr;
  }
  return entry->value(value_type);
}

std::string ExtractOwningDomain(std::string_view email) {
  if (email.empty()) {
    return std::string();
  }
  const std::string canonical = gaia::CanonicalizeEmail(email);
  const size_t at_pos = canonical.find('@');
  if (at_pos == std::string::npos || at_pos == 0 ||
      at_pos + 1 >= canonical.size() ||
      canonical.find('@', at_pos + 1) != std::string::npos) {
    return std::string();
  }
  return canonical.substr(at_pos + 1);
}

bool HasValidPublicKeyVerificationData(
    const enterprise_management::PolicyFetchResponse& policy) {
  if (!policy.has_new_public_key_verification_data() ||
      !policy.has_new_public_key_verification_data_signature()) {
    return false;
  }
  enterprise_management::PublicKeyVerificationData verification_data;
  if (!verification_data.ParseFromString(
          policy.new_public_key_verification_data())) {
    return false;
  }
  // DMServer initializes unrotated customer signing keys at 0-based version 0,
  // and proto2 explicitly serializes field tag 3 for 0, keeping modern blobs
  // cryptographically distinct from versionless 2-field
  // `DEPRECATEDPolicyPublicKeyAndDomain` blobs.
  return verification_data.has_new_public_key_version() &&
         verification_data.new_public_key_version() >= 0;
}

ProfileSeparationPolicies ExtractProfileSeparationPolicies(
    const enterprise_management::CloudPolicySettings& cloud_policy_settings) {
  PolicyMap policy_map;
  DecodeProtoFields(cloud_policy_settings, /*external_data_manager=*/nullptr,
                    POLICY_SOURCE_CLOUD, POLICY_SCOPE_USER, &policy_map,
                    PolicyPerProfileFilter::kAny);

  std::optional<int> profile_separation_settings;
#if !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_IOS)
  if (const base::Value* value =
          GetMandatoryPolicyValue(policy_map, key::kProfileSeparationSettings,
                                  base::Value::Type::INTEGER)) {
    profile_separation_settings = value->GetInt();
  }
#endif

  std::optional<int> profile_separation_data_migration_settings;
#if !BUILDFLAG(IS_CHROMEOS)
  if (const base::Value* value = GetMandatoryPolicyValue(
          policy_map, key::kProfileSeparationDataMigrationSettings,
          base::Value::Type::INTEGER)) {
    profile_separation_data_migration_settings = value->GetInt();
  }
#endif

  std::optional<std::string> managed_accounts_signin_restrictions;
#if !BUILDFLAG(IS_IOS)
  if (const base::Value* value = GetMandatoryPolicyValue(
          policy_map, key::kManagedAccountsSigninRestriction,
          base::Value::Type::STRING)) {
    managed_accounts_signin_restrictions = value->GetString();
  }
#endif

  return ProfileSeparationPolicies(
      profile_separation_settings, profile_separation_data_migration_settings,
      std::move(managed_accounts_signin_restrictions));
}

UserCloudPolicyParseResult ValidationStatusToPolicyParseResult(
    CloudPolicyValidatorBase* validator) {
  switch (validator->status()) {
    case CloudPolicyValidatorBase::VALIDATION_OK:
    case CloudPolicyValidatorBase::VALIDATION_STATUS_SIZE:
      NOTREACHED();
    case CloudPolicyValidatorBase::VALIDATION_ERROR_CODE_PRESENT:
      return UserCloudPolicyParseResult::kResponseError;
    case CloudPolicyValidatorBase::VALIDATION_PAYLOAD_PARSE_ERROR:
      return UserCloudPolicyParseResult::kPolicyDataParseError;
    case CloudPolicyValidatorBase::VALIDATION_POLICY_PARSE_ERROR:
      if (!validator->policy_data() ||
          !validator->policy_data()->has_policy_value()) {
        return UserCloudPolicyParseResult::kMissingPolicyValue;
      }
      return UserCloudPolicyParseResult::kCloudPolicySettingsParseError;
    case CloudPolicyValidatorBase::VALIDATION_BAD_INITIAL_SIGNATURE:
      return UserCloudPolicyParseResult::kValidationBadInitialSignature;
    case CloudPolicyValidatorBase::VALIDATION_BAD_KEY_VERIFICATION_SIGNATURE:
      return UserCloudPolicyParseResult::kValidationBadKeyVerificationSignature;
    case CloudPolicyValidatorBase::VALIDATION_WRONG_POLICY_TYPE:
      return UserCloudPolicyParseResult::kValidationWrongPolicyType;
    case CloudPolicyValidatorBase::VALIDATION_BAD_USER:
      return UserCloudPolicyParseResult::kValidationBadUser;
    case CloudPolicyValidatorBase::VALIDATION_BAD_TIMESTAMP:
      return UserCloudPolicyParseResult::kValidationBadTimestamp;
    case CloudPolicyValidatorBase::VALIDATION_BAD_SIGNATURE:
    case CloudPolicyValidatorBase::VALIDATION_WRONG_SETTINGS_ENTITY_ID:
    case CloudPolicyValidatorBase::VALIDATION_BAD_DM_TOKEN:
    case CloudPolicyValidatorBase::VALIDATION_BAD_DEVICE_ID:
    case CloudPolicyValidatorBase::VALIDATION_VALUE_WARNING:
    case CloudPolicyValidatorBase::VALIDATION_VALUE_ERROR:
      return UserCloudPolicyParseResult::kValidationOtherError;
  }
  NOTREACHED();
}

}  // namespace

// static
void UserCloudManagementStatusFetcher::FetchStatusAndPolicies(
    Caller caller,
    DeviceManagementService* service,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    signin::IdentityManager* identity_manager,
    const CoreAccountId& account_id,
    bool should_fetch_policies,
    FetchStatusAndPoliciesCallback callback) {
  CHECK(callback);
  // Create a new fetcher instance and pass its ownership (`unique_ptr`) into
  // the completion callback closure. The fetcher remains alive for the duration
  // of the asynchronous request (or until timeout) and is automatically
  // deleted when the completion lambda finishes executing.
  auto fetcher = std::make_unique<UserCloudManagementStatusFetcher>(
      caller, service, std::move(url_loader_factory), should_fetch_policies);
  auto* raw_fetcher = fetcher.get();
  auto on_status_received = base::BindOnce(
      [](std::unique_ptr<UserCloudManagementStatusFetcher> fetcher,
         FetchStatusAndPoliciesCallback callback,
         std::optional<UserManagementStatus> status,
         ProfileSeparationPolicies profile_separation_policies) {
        std::move(callback).Run(std::move(status),
                                std::move(profile_separation_policies));
      },
      std::move(fetcher), std::move(callback));
  raw_fetcher->Start(identity_manager, account_id,
                     std::move(on_status_received));
}

UserCloudManagementStatusFetcher::UserCloudManagementStatusFetcher(
    Caller caller,
    DeviceManagementService* service,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    bool should_fetch_policies)
    : caller_(caller),
      service_(CHECK_DEREF(service)),
      url_loader_factory_(std::move(url_loader_factory)),
      should_fetch_policies_(should_fetch_policies) {
  CHECK(features::IsMigrateSecureConnectApiToDmServerEnabled());
  CHECK(url_loader_factory_);
}

UserCloudManagementStatusFetcher::~UserCloudManagementStatusFetcher() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // `callback_` is only set between `Start()` and `Finish()`.
  if (callback_) {
    base::UmaHistogramEnumeration(
        GetHistogramName(kResultMetric),
        UserCloudManagementStatusFetchResult::kCancelled);
  }
}

std::string UserCloudManagementStatusFetcher::GetHistogramName(
    std::string_view metric) const {
  return base::StrCat({"Enterprise.UserCloudManagementStatusFetcher.",
                       CallerToHistogramInfix(caller_), ".", metric});
}

void UserCloudManagementStatusFetcher::SetValidationTaskRunnerForTesting(
    scoped_refptr<base::SequencedTaskRunner> task_runner) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK_IS_TEST();
  CHECK(start_time_.is_null());
  CHECK(task_runner);
  validation_task_runner_for_testing_ = std::move(task_runner);
}

void UserCloudManagementStatusFetcher::Start(
    signin::IdentityManager* identity_manager,
    const CoreAccountId& account_id,
    FetchStatusAndPoliciesCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(start_time_.is_null());
  CHECK(!callback_);
  CHECK(callback);
  CHECK(!token_fetcher_);
  CHECK(identity_manager);
  CHECK(!account_id.empty());
  callback_ = std::move(callback);
  start_time_ = base::TimeTicks::Now();
  account_id_ = account_id;

  // Start the fetch timeout timer.
  timeout_timer_.Start(
      FROM_HERE, features::kMigrateSecureConnectApiToDmServerFetchTimeout.Get(),
      base::BindOnce(&UserCloudManagementStatusFetcher::OnTimeout,
                     weak_factory_.GetWeakPtr()));

  identity_manager_observation_.Observe(identity_manager);
  token_fetcher_ = identity_manager->CreateAccessTokenFetcherForAccount(
      account_id, signin::OAuthConsumerId::kUserCloudManagementStatusFetcher,
      base::BindOnce(
          &UserCloudManagementStatusFetcher::OnAccessTokenFetchComplete,
          weak_factory_.GetWeakPtr()),
      signin::AccessTokenFetcher::Mode::kWaitUntilRefreshTokenAvailable);
}

void UserCloudManagementStatusFetcher::OnIdentityManagerShutdown(
    signin::IdentityManager* identity_manager) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Reset observation before `Finish()` runs `callback_` (which may destroy
  // `this` inside `IdentityManager::Shutdown()`'s observer loop); `Finish()`
  // also destroys `token_fetcher_` before `IdentityManager::Shutdown()`
  // destroys `token_service_`.
  identity_manager_observation_.Reset();
  Finish(UserCloudManagementStatusFetchResult::kAccessTokenError, std::nullopt,
         ProfileSeparationPolicies());
}

void UserCloudManagementStatusFetcher::OnAccessTokenFetchComplete(
    GoogleServiceAuthError error,
    signin::AccessTokenInfo access_token_info) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  signin::IdentityManager* identity_manager =
      identity_manager_observation_.GetSource();
  identity_manager_observation_.Reset();
  token_fetcher_.reset();

  if (error.state() != GoogleServiceAuthError::NONE) {
    LOG_POLICY(WARNING, POLICY_FETCHING)
        << "Failed to fetch access token for management status check: "
        << error.ToString();
    Finish(UserCloudManagementStatusFetchResult::kAccessTokenError,
           std::nullopt, ProfileSeparationPolicies());
    return;
  }

  if (should_fetch_policies_ && identity_manager) {
    const AccountInfo account_info =
        identity_manager->FindExtendedAccountInfoByAccountId(account_id_);
    account_email_ = account_info.GetEmail();
    account_gaia_id_ = account_info.GetGaiaId();
  }

  SendDeviceManagementRequest(std::move(access_token_info.token));
}

void UserCloudManagementStatusFetcher::SendDeviceManagementRequest(
    std::string access_token) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DMServerJobConfiguration::CreateParams params =
      DMServerJobConfiguration::CreateParams::WithoutClient(
          DeviceManagementService::JobConfiguration::
              TYPE_USER_MANAGEMENT_STATUS_AND_POLICIES,
          &service_.get(), /*client_id=*/"", url_loader_factory_);
  params.oauth_token = std::move(access_token);
  params.callback = base::BindOnce(&UserCloudManagementStatusFetcher::OnJobDone,
                                   weak_factory_.GetWeakPtr());

  auto config = std::make_unique<DMServerJobConfiguration>(std::move(params));

  auto* status_request =
      config->request()->mutable_user_management_status_and_policies_request();
  status_request->set_should_fetch_policies(should_fetch_policies_);

  fetch_job_ = service_->CreateJob(std::move(config));
}

void UserCloudManagementStatusFetcher::OnJobDone(DMServerJobResult result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  fetch_job_.reset();

  if (result.dm_status != DM_STATUS_SUCCESS) {
    LOG_POLICY(WARNING, POLICY_FETCHING)
        << "UserManagementStatusAndPolicies failed with status: "
        << result.dm_status;
    base::UmaHistogramSparse(GetHistogramName(kDmServerStatusMetric),
                             result.dm_status);
    // Fail open on error.
    Finish(UserCloudManagementStatusFetchResult::kDmServerError, std::nullopt,
           ProfileSeparationPolicies());
    return;
  }

  if (!result.response.has_user_management_status_and_policies_response()) {
    LOG_POLICY(WARNING, POLICY_FETCHING)
        << "UserManagementStatusAndPolicies response is missing.";
    // Fail open on error.
    Finish(UserCloudManagementStatusFetchResult::kMissingResponse, std::nullopt,
           ProfileSeparationPolicies());
    return;
  }

  const auto& status_response =
      result.response.user_management_status_and_policies_response();

  UserManagementStatus status;
  status.is_account_managed = status_response.is_account_managed();
  status.is_chrome_profile_management_enabled =
      status_response.is_chrome_profile_management_enabled();

  if (!should_fetch_policies_) {
    Finish(UserCloudManagementStatusFetchResult::kSuccess, status,
           ProfileSeparationPolicies());
    return;
  }

  StartPolicyValidation(status, std::move(result));
}

void UserCloudManagementStatusFetcher::StartPolicyValidation(
    UserManagementStatus status,
    DMServerJobResult result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const auto& status_response =
      result.response.user_management_status_and_policies_response();

  if (!status_response.has_policy_fetch_response()) {
    base::UmaHistogramEnumeration(
        GetHistogramName(kPolicyParseResultMetric),
        UserCloudPolicyParseResult::kNoPolicyFetchResponse);
    Finish(UserCloudManagementStatusFetchResult::kSuccess, status,
           ProfileSeparationPolicies());
    return;
  }

  const std::string owning_domain = ExtractOwningDomain(account_email_);
  if (account_gaia_id_.empty() || owning_domain.empty()) {
    LOG_POLICY(WARNING, POLICY_FETCHING)
        << "Missing valid account info to validate user policy response.";
    base::UmaHistogramEnumeration(
        GetHistogramName(kPolicyParseResultMetric),
        UserCloudPolicyParseResult::kMissingAccountInfo);
    Finish(UserCloudManagementStatusFetchResult::kSuccess, status,
           ProfileSeparationPolicies());
    return;
  }

  auto policy_fetch_response = base::WrapUnique(
      result.response.mutable_user_management_status_and_policies_response()
          ->release_policy_fetch_response());
  CHECK(policy_fetch_response);
  // Reject deprecated unversioned verification signatures cleanly without
  // letting `CloudPolicyValidatorBase` fall back to them.
  policy_fetch_response
      ->clear_new_public_key_verification_signature_deprecated();

  scoped_refptr<base::SequencedTaskRunner> background_task_runner =
      validation_task_runner_for_testing_
          ? validation_task_runner_for_testing_
          : base::ThreadPool::CreateSequencedTaskRunner(
                {base::TaskPriority::USER_VISIBLE,
                 base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN});

  auto validator = std::make_unique<UserCloudPolicyValidator>(
      std::move(policy_fetch_response), std::move(background_task_runner));
  validator->ValidatePolicyType(dm_protocol::GetChromeUserPolicyType());
  validator->ValidateUser(AccountId::FromNonCanonicalEmail(
      account_email_, account_gaia_id_, AccountType::GOOGLE));
  validator->ValidateTimestamp(base::Time(),
                               CloudPolicyValidatorBase::TIMESTAMP_VALIDATED);
  validator->ValidatePayload();
  validator->ValidateInitialKey(owning_domain);
  CloudPolicyValidatorBase::StartValidation(
      std::move(validator),
      base::BindOnce(&UserCloudManagementStatusFetcher::OnPolicyValidated,
                     weak_factory_.GetWeakPtr(), status));
}

void UserCloudManagementStatusFetcher::OnPolicyValidated(
    UserManagementStatus status,
    CloudPolicyValidatorBase* validator) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(validator);

  ProfileSeparationPolicies profile_separation_policies;
  UserCloudPolicyParseResult parse_result =
      UserCloudPolicyParseResult::kValidationOtherError;
  // Enforce `SHA256_RSA`, versioned `PublicKeyVerificationData`, and
  // well-formed `PolicyData.username` here (after `validator->success()`) so
  // `RunChecks()` error precedence (`kResponseError`, `kPolicyDataParseError`)
  // is preserved without modifying shared `CloudPolicyValidatorBase`.
  if (!validator->success()) {
    LOG_POLICY(WARNING, POLICY_FETCHING)
        << "UserManagementStatusAndPolicies policy validation failed: "
        << CloudPolicyValidatorBase::StatusToString(validator->status());
    parse_result = ValidationStatusToPolicyParseResult(validator);
  } else if (!validator->policy() ||
             !validator->policy()->has_policy_data_signature_type() ||
             validator->policy()->policy_data_signature_type() !=
                 enterprise_management::PolicyFetchRequest::SHA256_RSA) {
    LOG_POLICY(WARNING, POLICY_FETCHING)
        << "UserManagementStatusAndPolicies policy signature must use "
           "SHA256_RSA.";
    parse_result = UserCloudPolicyParseResult::kValidationBadInitialSignature;
  } else if (!HasValidPublicKeyVerificationData(*validator->policy())) {
    LOG_POLICY(WARNING, POLICY_FETCHING)
        << "UserManagementStatusAndPolicies policy key verification data is "
           "missing or lacks a valid key version.";
    parse_result =
        UserCloudPolicyParseResult::kValidationBadKeyVerificationSignature;
  } else if (!validator->policy_data() ||
             !validator->policy_data()->has_username() ||
             ExtractOwningDomain(validator->policy_data()->username())
                 .empty()) {
    LOG_POLICY(WARNING, POLICY_FETCHING)
        << "UserManagementStatusAndPolicies PolicyData username is missing or "
           "malformed.";
    parse_result = UserCloudPolicyParseResult::kValidationBadUser;
  } else {
    auto* user_validator = static_cast<UserCloudPolicyValidator*>(validator);
    CHECK(user_validator->payload());
    profile_separation_policies =
        ExtractProfileSeparationPolicies(*user_validator->payload());
    parse_result = UserCloudPolicyParseResult::kSuccess;
  }

  base::UmaHistogramEnumeration(GetHistogramName(kPolicyParseResultMetric),
                                parse_result);
  Finish(UserCloudManagementStatusFetchResult::kSuccess, status,
         std::move(profile_separation_policies));
}

void UserCloudManagementStatusFetcher::OnTimeout() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  LOG_POLICY(WARNING, POLICY_FETCHING)
      << "UserCloudManagementStatusFetcher timed out.";
  // Fail open on timeout.
  Finish(UserCloudManagementStatusFetchResult::kTimeout, std::nullopt,
         ProfileSeparationPolicies());
}

void UserCloudManagementStatusFetcher::Finish(
    UserCloudManagementStatusFetchResult result,
    std::optional<UserManagementStatus> status,
    ProfileSeparationPolicies profile_separation_policies) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  weak_factory_.InvalidateWeakPtrs();
  timeout_timer_.Stop();
  fetch_job_.reset();
  token_fetcher_.reset();
  identity_manager_observation_.Reset();

  // Guard against re-entrancy: `callback_` is consumed when `Finish()` runs.
  // If it is already empty, `Finish()` has already executed and recorded
  // metrics for this fetch.
  if (!callback_) {
    return;
  }

  base::UmaHistogramEnumeration(GetHistogramName(kResultMetric), result);
  if (result == UserCloudManagementStatusFetchResult::kSuccess) {
    base::UmaHistogramTimes(GetHistogramName(kLatencyMetric),
                            base::TimeTicks::Now() - start_time_);
  }

  // `callback_` may destroy `this`.
  std::move(callback_).Run(std::move(status),
                           std::move(profile_separation_policies));
}

}  // namespace policy
