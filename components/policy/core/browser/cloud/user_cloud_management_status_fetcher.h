// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_POLICY_CORE_BROWSER_CLOUD_USER_CLOUD_MANAGEMENT_STATUS_FETCHER_H_
#define COMPONENTS_POLICY_CORE_BROWSER_CLOUD_USER_CLOUD_MANAGEMENT_STATUS_FETCHER_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/sequence_checker.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "components/policy/core/browser/signin/profile_separation_policies.h"
#include "components/policy/core/common/cloud/device_management_service.h"
#include "components/policy/policy_export.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "google_apis/gaia/core_account_id.h"
#include "google_apis/gaia/gaia_id.h"
#include "google_apis/gaia/google_service_auth_error.h"

namespace base {
class SequencedTaskRunner;
}  // namespace base

namespace network {
class SharedURLLoaderFactory;
}  // namespace network

namespace signin {
struct AccessTokenInfo;
class AccessTokenFetcher;
}  // namespace signin

namespace policy {

class CloudPolicyValidatorBase;
struct DMServerJobResult;

// Holds the account management state returned by Device Management Server.
struct POLICY_EXPORT UserManagementStatus {
  bool operator==(const UserManagementStatus& other) const = default;

  // Returns true if the account is managed and Chrome profile cloud management
  // is enabled for the user.
  bool CanBeSubjectedToEnterprisePolicies() const {
    return is_account_managed && is_chrome_profile_management_enabled;
  }

  // Whether the account is managed by an enterprise/organization.
  bool is_account_managed = false;

  // Whether Chrome profile cloud management is enabled for this user account.
  bool is_chrome_profile_management_enabled = false;
};

// Result of a `UserCloudManagementStatusFetcher` fetch. Recorded in
// "Enterprise.UserCloudManagementStatusFetcher.{Caller}.Result".
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(UserCloudManagementStatusFetchResult)
enum class UserCloudManagementStatusFetchResult {
  kSuccess = 0,
  // The OAuth access token could not be fetched.
  kAccessTokenError = 1,
  // The DMServer request failed.
  kDmServerError = 2,
  // The DMServer request succeeded but the response has no
  // `user_management_status_and_policies_response`.
  kMissingResponse = 3,
  // The fetcher's own timeout expired.
  kTimeout = 4,
  // The fetcher was destroyed before completion (e.g. the caller timed out,
  // was reset or shut down).
  kCancelled = 5,
  kMaxValue = kCancelled,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/enterprise/enums.xml:UserCloudManagementStatusFetchResult)

// Result of parsing the profile separation policies returned by DMServer.
// Recorded in
// "Enterprise.UserCloudManagementStatusFetcher.{Caller}.PolicyParseResult".
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(UserCloudPolicyParseResult)
enum class UserCloudPolicyParseResult {
  kSuccess = 0,
  // Policies were requested but the response has no `policy_fetch_response`.
  kNoPolicyFetchResponse = 1,
  // The `policy_fetch_response` has an error code or an error message.
  kResponseError = 2,
  // The `PolicyData` could not be parsed.
  kPolicyDataParseError = 3,
  // The `PolicyData` has no `policy_value`.
  kMissingPolicyValue = 4,
  // The `CloudPolicySettings` could not be parsed.
  kCloudPolicySettingsParseError = 5,
  // The initial policy signature verification failed or did not use
  // `SHA256_RSA`.
  kValidationBadInitialSignature = 6,
  // The policy signing key verification signature or version data is invalid.
  kValidationBadKeyVerificationSignature = 7,
  // The `PolicyData` `policy_type` did not match Chrome user policy.
  kValidationWrongPolicyType = 8,
  // The `PolicyData` user identity did not match or `username` was malformed.
  kValidationBadUser = 9,
  // The `PolicyData` timestamp was missing or invalid.
  kValidationBadTimestamp = 10,
  // Account email or Gaia ID could not be resolved before validation.
  kMissingAccountInfo = 11,
  // Policy validation failed with another status.
  kValidationOtherError = 12,
  kMaxValue = kValidationOtherError,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/enterprise/enums.xml:UserCloudPolicyParseResult)

// Asynchronously fetches user cloud management status and profile separation
// policies from DMServer.
//
// The result is passed to a `FetchStatusAndPoliciesCallback`:
// - The `UserManagementStatus` is `std::nullopt` if the fetch failed (access
//   token error, DMServer error or timeout).
// - The `ProfileSeparationPolicies` are empty if the fetch failed, if policies
//   were not requested, or if the server did not return any valid policies.
//
// Each instance executes at most one fetch. The fetcher supports two ownership
// modes:
// - Caller-owned: the caller creates an instance, calls `Start()` and keeps
//   the instance alive until the callback runs. Destroying the instance
//   cancels the fetch and the callback never runs.
// - Self-managed: `FetchStatusAndPolicies()` creates an internal instance that
//   lives until the callback runs.
class POLICY_EXPORT UserCloudManagementStatusFetcher
    : public signin::IdentityManager::Observer {
 public:
  using FetchStatusAndPoliciesCallback =
      base::OnceCallback<void(std::optional<UserManagementStatus>,
                              ProfileSeparationPolicies)>;

  // The feature using the fetcher. The fetcher histograms are split by caller,
  // since callers have different timeout and cancellation behaviors.
  //
  // LINT.IfChange(UserCloudManagementStatusFetcherCaller)
  enum class Caller {
    // `DiceWebSigninInterceptor`.
    kSigninInterceptor,
    // `ProfileManagementDisclaimerService`.
    kProfileManagementDisclaimer,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/enterprise/histograms.xml:UserCloudManagementStatusFetcherCaller)

  // Constructs a fetcher instance. `service` and `url_loader_factory` must not
  // be null. `should_fetch_policies` specifies whether to request profile
  // separation policies in addition to the management status.
  UserCloudManagementStatusFetcher(
      Caller caller,
      DeviceManagementService* service,
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      bool should_fetch_policies);

  UserCloudManagementStatusFetcher(const UserCloudManagementStatusFetcher&) =
      delete;
  UserCloudManagementStatusFetcher& operator=(
      const UserCloudManagementStatusFetcher&) = delete;
  ~UserCloudManagementStatusFetcher() override;

  // Initiates the fetch workflow for `account_id`. Must be called at most once
  // per instance on a thread with a
  // `SingleThreadTaskRunner::GetCurrentDefault()` (e.g., the browser UI
  // thread). `identity_manager` and `callback` must not be null;
  // `identity_manager` is observed via `IdentityManager::Observer` until the
  // access token fetch completes or shuts down.
  //
  // RAII Cancellation: Destroying this fetcher instance immediately cancels
  // any in-flight OAuth token fetch, DMServer network request, asynchronous
  // policy validation completion callback, and timeout timer, and `callback` is
  // never run.
  //
  // `callback` may destroy this fetcher instance: no member is accessed after
  // `callback` runs.
  void Start(signin::IdentityManager* identity_manager,
             const CoreAccountId& account_id,
             FetchStatusAndPoliciesCallback callback);

  // Overrides the background task runner used for asynchronous policy
  // validation. Must be called before `Start()` with a non-null `task_runner`.
  void SetValidationTaskRunnerForTesting(
      scoped_refptr<base::SequencedTaskRunner> task_runner);

  // Asynchronously fetches user management status and optional profile
  // separation policies for `account_id`. `callback` must not be null.
  //
  // Self-Managed Lifecycle: Creates a one-shot internal
  // `UserCloudManagementStatusFetcher` instance whose ownership (`unique_ptr`)
  // is transferred directly into the completion callback closure. This binds
  // the fetcher's lifetime to the completion of the asynchronous network and
  // authentication pipeline, destroying it automatically when the fetch
  // succeeds, encounters an error, or times out. Callers do not need to retain
  // an instance.
  static void FetchStatusAndPolicies(
      Caller caller,
      DeviceManagementService* service,
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      signin::IdentityManager* identity_manager,
      const CoreAccountId& account_id,
      bool should_fetch_policies,
      FetchStatusAndPoliciesCallback callback);

 private:
  // signin::IdentityManager::Observer:
  void OnIdentityManagerShutdown(
      signin::IdentityManager* identity_manager) override;

  // Called when the OAuth access token request completes. If successful,
  // proceeds to send the DMServer request; otherwise calls Finish() with
  // null parameters.
  void OnAccessTokenFetchComplete(GoogleServiceAuthError error,
                                  signin::AccessTokenInfo access_token_info);

  // Constructs and dispatches the DMServer request for user management status
  // and policies using the provided `access_token`.
  void SendDeviceManagementRequest(std::string access_token);

  // Called when the DMServer job finishes. Starts asynchronous policy
  // validation when policies were requested, or invokes `Finish()` directly
  // otherwise.
  void OnJobDone(DMServerJobResult result);

  // Validates the policy response asynchronously using account info captured
  // before the DMServer request and invokes `Finish()` on completion.
  void StartPolicyValidation(UserManagementStatus status,
                             DMServerJobResult result);

  // Called on the calling thread when asynchronous policy validation finishes.
  // `validator` must be non-null and is not retained beyond this call.
  void OnPolicyValidated(UserManagementStatus status,
                         CloudPolicyValidatorBase* validator);

  // Called when the overall fetch operation times out before completion.
  void OnTimeout();

  // Cleans up internal state, stops timers, records metrics for `result` and
  // passes the final results to `callback_`.
  void Finish(UserCloudManagementStatusFetchResult result,
              std::optional<UserManagementStatus> status,
              ProfileSeparationPolicies profile_separation_policies);

  // Returns the name of the `metric` histogram for `caller_`, i.e.
  // "Enterprise.UserCloudManagementStatusFetcher.<Caller>.<metric>".
  std::string GetHistogramName(std::string_view metric) const;

  const Caller caller_;
  raw_ref<DeviceManagementService> service_;
  scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory_;
  const bool should_fetch_policies_;
  FetchStatusAndPoliciesCallback callback_;
  base::TimeTicks start_time_;
  CoreAccountId account_id_;
  std::string account_email_;
  GaiaId account_gaia_id_;

  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      identity_manager_observation_{this};
  std::unique_ptr<signin::AccessTokenFetcher> token_fetcher_;
  std::unique_ptr<DeviceManagementService::Job> fetch_job_;
  base::OneShotTimer timeout_timer_;
  scoped_refptr<base::SequencedTaskRunner> validation_task_runner_for_testing_;

  SEQUENCE_CHECKER(sequence_checker_);
  base::WeakPtrFactory<UserCloudManagementStatusFetcher> weak_factory_{this};
};

}  // namespace policy

#endif  // COMPONENTS_POLICY_CORE_BROWSER_CLOUD_USER_CLOUD_MANAGEMENT_STATUS_FETCHER_H_
