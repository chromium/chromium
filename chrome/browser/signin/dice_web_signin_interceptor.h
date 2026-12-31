// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SIGNIN_DICE_WEB_SIGNIN_INTERCEPTOR_H_
#define CHROME_BROWSER_SIGNIN_DICE_WEB_SIGNIN_INTERCEPTOR_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback_forward.h"
#include "base/gtest_prod_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/profiles/profile_observer.h"
#include "chrome/browser/signin/web_signin_interceptor.h"
#include "chrome/browser/ui/webui/signin/signin_utils.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/policy/core/browser/cloud/user_cloud_management_status_fetcher.h"
#include "components/policy/core/browser/signin/profile_separation_policies.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/browser/account_preview/account_preview_service.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/tribool.h"
#include "google_apis/gaia/core_account_id.h"
#include "third_party/skia/include/core/SkColor.h"

namespace base {
class FilePath;
}

namespace content {
class WebContents;
}

namespace policy {
class UserCloudSigninRestrictionPolicyFetcher;
}  // namespace policy

namespace metrics {
class ProfileMetricsService;
}  // namespace metrics

namespace user_prefs {
class PrefRegistrySyncable;
}

class AccountInfo;
class BrowserWindowInterface;
class DiceInterceptedSessionStartupHelper;
class DiceSignedInProfileCreator;
class Profile;
class ProfileAttributesEntry;
class ProfileAttributesStorage;

// Supervision state of the user who is shown the sign-in intercept bubble.
// These values are logged to UMA. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(SinginInterceptSupervisionState)
enum class SinginInterceptSupervisionState {
  kRegularUser = 0,
  kSupervisedUser = 1,
  kUnknownSupervision = 2,
  kMaxValue = kUnknownSupervision,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/signin/enums.xml:SinginInterceptSupervisionState)

// With `kMigrateSecureConnectApiToDmServer`, how the interceptor decided
// whether enterprise policies apply to the intercepted account, once no more
// asynchronous information is awaited. Recorded in
// "Signin.Intercept.EnterprisePolicyDecisionSource".
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(SigninInterceptEnterprisePolicyDecisionSource)
enum class SigninInterceptEnterprisePolicyDecisionSource {
  // The DM Server management status was available and used.
  kDmServerStatus = 0,
  // The account is not subject to enterprise features: no DM Server status is
  // needed, the account is unmanaged.
  kNotSubjectToEnterpriseFeatures = 1,
  // The account is subject to enterprise features, but the DM Server status is
  // unavailable (fetch failed, timed out or could not be started): fail open.
  kFailOpenNoManagementStatus = 2,
  // The enterprise capability of the account is unknown, so the DM Server
  // status was not fetched: fail open.
  kFailOpenCapabilityUnknown = 3,
  kMaxValue = kFailOpenCapabilityUnknown,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/signin/enums.xml:SigninInterceptEnterprisePolicyDecisionSource)

// Called after web signed in, after a successful token exchange through Dice.
// The DiceWebSigninInterceptor may offer the user to create a new profile or
// switch to another existing profile.
//
// Implementation notes: here is how an entire interception flow work for the
// enterprise or multi-user case:
// * MaybeInterceptWebSignin() is called when the new signin happens.
// * Wait until the account info is downloaded.
// * Interception UI is shown by the delegate. Keep a handle on the bubble.
// * If the user approved, a new profile is created and the token is moved from
//   this profile to the new profile, using DiceSignedInProfileCreator.
// * At this point, the flow ends in this profile, and continues in the new
//   profile using DiceInterceptedSessionStartupHelper to add the account.
// * When the account is available on the web in the new profile:
//   - A new browser window is created for the new profile,
//   - The tab is moved to the new profile,
//   - The interception bubble is closed by deleting the handle,
//   - The profile customization bubble is shown.
class DiceWebSigninInterceptor : public KeyedService,
                                 public ProfileObserver,
                                 public signin::IdentityManager::Observer {
 public:
  DiceWebSigninInterceptor(
      Profile* profile,
      std::unique_ptr<WebSigninInterceptor::Delegate> delegate,
      metrics::ProfileMetricsService* profile_metrics_service);
  ~DiceWebSigninInterceptor() override;

  DiceWebSigninInterceptor(const DiceWebSigninInterceptor&) = delete;
  DiceWebSigninInterceptor& operator=(const DiceWebSigninInterceptor&) = delete;

  static void RegisterProfilePrefs(user_prefs::PrefRegistrySyncable* registry);

  // Called when an account has been added in Chrome from the web (using the
  // DICE protocol).
  // `web_contents` is the tab where the signin event happened. It must belong
  // to the profile associated with this service. It may be nullptr if the tab
  // was closed.
  // `is_new_account` is true if the account was not already in Chrome (i.e.
  // this is not a reauth).
  // `is_chrome_signin` is true if the user is signing in to Chrome (rather than
  // performing a web-only sign-in).
  // `primary_is_connected` is relevant during a multi-account sign-in event.
  // It indicates whether the account is connected to the primary account
  // (`kTrue` if connected, `kFalse` if not connected—including when the profile
  // is not signed in, and `kUnknown` otherwise).
  // Virtual for testing.
  virtual void MaybeInterceptWebSignin(content::WebContents* web_contents,
                                       CoreAccountId account_id,
                                       signin_metrics::AccessPoint access_point,
                                       bool is_new_account,
                                       bool is_chrome_signin,
                                       signin::Tribool primary_is_connected);

  // Virtual for testing.
  virtual void OnDiceSigninSessionComplete(
      const CoreAccountId& initiator_account_id,
      std::vector<CoreAccountId> secondary_accounts);

  // Called after the new profile was created or loaded during a signin
  // interception. The token has been moved to this profile, but the account is
  // not yet in the cookies.
  // `intercepted_contents` may be null if the tab was already closed.
  // The intercepted web contents belong to the source profile (which is not the
  // profile attached to this service).
  // May be called while a session startup is already in progress on this
  // profile (e.g. when a second profile switch arrives before cookies finish
  // updating), in which case `bubble_handle` is retained until the pending
  // startup completes and the duplicate startup request is coalesced.
  void CreateBrowserAfterSigninInterception(
      CoreAccountId account_id,
      content::WebContents* intercepted_contents,
      std::unique_ptr<ScopedWebSigninInterceptionBubbleHandle> bubble_handle,
      bool is_new_profile,
      WebSigninInterceptor::SigninInterceptionType interception_type);

  // Returns the outcome of the interception heuristic.
  // If the outcome is kInterceptProfileSwitch, the target profile is returned
  // in |entry|.
  // In some cases the outcome cannot be fully computed synchronously, when this
  // happens, the signin interception is highly likely (but not guaranteed).
  // `gaia_id` is optional as some usages may not have the information yet. It
  // is currently only mandatory for the checks of the Chrome Signin bubble.
  // `primary_is_connected` is relevant during a multi-account sign-in event.
  // It indicates whether the account is connected to the primary account
  // (`kTrue` if connected, `kFalse` if not connected—including when the profile
  // is not signed in, and `kUnknown` otherwise).
  std::optional<SigninInterceptionHeuristicOutcome> GetHeuristicOutcome(
      bool is_new_account,
      bool is_chrome_signin,
      std::string_view email,
      const GaiaId& gaia_id = GaiaId(),
      const ProfileAttributesEntry** entry = nullptr,
      signin::Tribool primary_is_connected = signin::Tribool::kUnknown) const;

  // Returns true if the interception is in progress (running the heuristic or
  // showing on screen).
  bool is_interception_in_progress() const {
    return state_->is_interception_in_progress_;
  }

  bool has_interception_bubble_handle_for_testing() const {
    return state_->interception_bubble_handle_.get();
  }

  bool has_dice_signed_in_profile_creator_for_testing() const {
    return state_->dice_signed_in_profile_creator_.get() != nullptr;
  }

  std::vector<CoreAccountId>
  dice_signed_in_profile_creator_accounts_for_testing() const;

  content::WebContents* web_contents() const {
    return state_->web_contents_.get();
  }

  const std::optional<policy::ProfileSeparationPolicies>
  intercepted_account_profile_separation_policies() const {
    return state_->intercepted_account_profile_separation_policies_;
  }

  bool managed_profile_creation_required_by_policy() const;

  AccountInfo intercepted_account_info() const;

  void SetInterceptedAccountProfileSeparationPoliciesForTesting(
      std::optional<policy::ProfileSeparationPolicies> value) {
    intercepted_account_profile_separation_policies_response_for_testing_ =
        std::move(value);
  }

  void SetInterceptedAccountManagementStatusForTesting(
      std::optional<policy::UserManagementStatus> value) {
    intercepted_account_management_status_response_for_testing_ =
        std::move(value);
  }

  static base::TimeDelta GetTimeSinceLastChromeSigninDeclineForTesting(
      const SigninPrefs& signin_prefs,
      const GaiaId& gaia_id);

  // KeyedService:
  void Shutdown() override;

 private:
  friend class DiceWebSigninInterceptorWithChromeSigninHelpersBrowserTest;
  friend class DiceWebSigninInterceptorLatePolicyCallbackUAFTest;

  FRIEND_TEST_ALL_PREFIXES(DiceWebSigninInterceptorTest,
                           ShouldShowProfileSwitchBubble);
  FRIEND_TEST_ALL_PREFIXES(DiceWebSigninInterceptorTest,
                           NoBubbleWithSingleAccount);
  FRIEND_TEST_ALL_PREFIXES(DiceWebSigninInterceptorTest,
                           ShouldShowEnterpriseBubble);
  FRIEND_TEST_ALL_PREFIXES(DiceWebSigninInterceptorTest,
                           ShouldShowEnterpriseBubbleWithoutUPA);
  FRIEND_TEST_ALL_PREFIXES(DiceWebSigninInterceptorTest,
                           ShouldShowMultiUserBubble);
  FRIEND_TEST_ALL_PREFIXES(DiceWebSigninInterceptorTest,
                           ShouldShowMultiUserBubbleNoPrimaryAccount);
  FRIEND_TEST_ALL_PREFIXES(DiceWebSigninInterceptorTest, PersistentHash);
  FRIEND_TEST_ALL_PREFIXES(DiceWebSigninInterceptorTest,
                           ShouldEnforceEnterpriseProfileSeparation);
  FRIEND_TEST_ALL_PREFIXES(DiceWebSigninInterceptorTest,
                           ShouldEnforceEnterpriseProfileSeparationWithoutUPA);
  FRIEND_TEST_ALL_PREFIXES(DiceWebSigninInterceptorTest,
                           ShouldEnforceEnterpriseProfileSeparationReauth);
  FRIEND_TEST_ALL_PREFIXES(DiceWebSigninInterceptorTest,
                           EnforceManagedAccountAsPrimary);
  FRIEND_TEST_ALL_PREFIXES(DiceWebSigninInterceptorTestWithUnoEnabled,
                           EnforceManagedAccountAsPrimaryReauth);
  FRIEND_TEST_ALL_PREFIXES(DiceWebSigninInterceptorTest,
                           ForcedEnterpriseInterceptionTestAccountLevelPolicy);
  FRIEND_TEST_ALL_PREFIXES(
      DiceWebSigninInterceptorTest,
      ForcedEnterpriseInterceptionTestNoForcedInterception);
  FRIEND_TEST_ALL_PREFIXES(DiceWebSigninInterceptorTest,
                           ShouldShowEnterpriseDialog_AlwaysAsk);
  FRIEND_TEST_ALL_PREFIXES(DiceWebSigninInterceptorTest, StateResetTest);
  FRIEND_TEST_ALL_PREFIXES(
      DiceWebSigninInterceptorTest,
      ForcedEnterpriseInterceptionResetRemovesAccountViaPostTask);
  FRIEND_TEST_ALL_PREFIXES(
      DiceWebSigninInterceptorTestWithAccountPreview,
      InterceptBubbleWithAccountPreviewDataDelayedCallbackAfterReset);
  FRIEND_TEST_ALL_PREFIXES(DiceWebSigninInterceptorTest,
                           MultiUserInterceptionPrimaryNotConnectedSameName);
  FRIEND_TEST_ALL_PREFIXES(ManagedProfileRequiredNavigationThrottleTest,
                           CancelsWithInterstitialWhenForcedInterception);

  // Cancels any current outgoing signin interception and resets `state_` to its
  // initial state. Any pending incoming session startup in
  // `session_startup_helper_` / `session_startup_bubble_handles_` is
  // intentionally preserved. When `synchronous_account_cleanup` is true, any
  // pending forced enterprise account cleanup runs synchronously; otherwise it
  // is deferred via `PostTask()`.
  void Reset(bool synchronous_account_cleanup = false);

  // Records an abort `outcome` metric and resets the interceptor. Must not be
  // called with success outcomes or `kAbortInterceptInProgress` (which
  // preserves the ongoing interception).
  void AbortInterception(SigninInterceptionHeuristicOutcome outcome);

  // Helper functions to determine which interception UI should be shown.
  const ProfileAttributesEntry* ShouldShowProfileSwitchBubble(
      const GaiaId& intercepted_gaia_id,
      std::string_view intercepted_email_fallback,
      ProfileAttributesStorage* profile_attribute_storage) const;
  bool ShouldEnforceEnterpriseProfileSeparation(
      const AccountInfo& intercepted_account_info) const;
  bool ShouldShowEnterpriseDialog(
      const AccountInfo& intercepted_account_info) const;
  bool ShouldShowEnterpriseBubble(
      const AccountInfo& intercepted_account_info) const;
  bool ShouldShowMultiUserBubble(
      const AccountInfo& intercepted_account_info) const;
  bool ShouldShowChromeSigninBubble(const GaiaId& gaia_id,
                                    std::string_view email) const;

  // Helper function to call `delegate_->ShowSigninInterceptionBubble()`.
  // Does not show the bubble and resets the interception if it is
  // no longer eligible.
  void MaybeShowSigninInterceptionBubble(
      const WebSigninInterceptor::Delegate::BubbleParameters& bubble_parameters,
      base::OnceCallback<void(SigninInterceptionResult)> callback);

  // Ensure that we are observing changes in extended account info. Idempotent.
  void EnsureObservingExtendedAccountInfo();

  // Can be called at any time, and will either process the interception or
  // register the required observers and wait for async operations to complete.
  void ProcessInterceptionOrWait(const AccountInfo& info);

  void OnInterceptionReadyToBeProcessed(const AccountInfo& info);

  // ProfileObserver:
  void OnProfileWillBeDestroyed(Profile* profile) override;

  // signin::IdentityManager::Observer:
  void OnExtendedAccountInfoUpdated(const AccountInfo& info) override;
  void OnExtendedAccountInfoRemoved(const AccountInfo& info) override;
  void OnRefreshTokenRemovedForAccount(
      const CoreAccountId& account_id) override;

  // Called when one or more of the async info fetches times out.
  void OnInterceptionInfoFetchTimeout();

  // Called after the user chose whether a new profile would be created.
  void OnProfileCreationChoice(const AccountInfo& account_info,
                               SkColor profile_color,
                               SigninInterceptionResult create);
  // Called after the user chose whether the session should continue in a new
  // profile.
  void OnProfileSwitchChoice(const base::FilePath& profile_path,
                             SigninInterceptionResult switch_profile);
  // Called after the user chose whether they want to sign in to chrome or not
  // via the Chrome Signin Bubble.
  void OnChromeSigninChoice(const AccountInfo& account_info,
                            SigninInterceptionResult result);

  // Processes the intercept result:
  // - counting dismissals, after 5 dismissals the result is transformed to a
  // decline.
  // - saving the accept/decline result in a pref.
  // - returns the processed result.
  SigninInterceptionResult ProcessChromeSigninUserChoice(
      SigninInterceptionResult result,
      const GaiaId& gaia_id);

  // A non `std::nullopt` `profile_color` will be applied to the `new_profile`
  // when the function is called.
  void OnNewSignedInProfileCreated(std::optional<SkColor> profile_color,
                                   Profile* new_profile);

  void ProceedWithProfileCreation(const AccountInfo& account_info,
                                  SkColor profile_color);
  void ProceedWithProfileSwitch(const base::FilePath& profile_path);

  // Called after the user choses whether the session should continue in a new
  // work profile or not. If the user choses not to continue in a work profile,
  // the account is signed out.
  void OnEnterpriseProfileCreationResult(const AccountInfo& account_info,
                                         SkColor profile_color,
                                         SigninInterceptionResult create);

  // Called when the new browser is created after interception. Passed as
  // callback to `DiceInterceptedSessionStartupHelper::Startup()`. `browser`
  // may be nullptr if creating a browser window for the profile failed.
  void OnNewBrowserCreated(
      CoreAccountId account_id,
      bool is_new_profile,
      WebSigninInterceptor::SigninInterceptionType interception_type,
      BrowserWindowInterface* browser);

  // Returns a 8-bit hash of the email that can be persisted.
  static std::string GetPersistentEmailHash(std::string_view email);

  // Increments the current entry count corresponding to the `email` of the
  // given pref. The given `pref_name` is expected to be a DictionaryPref with a
  // key as a hash string computed from an email string. These prefs are used to
  // remember the user choices/number of times the bubble is shown to them per
  // account/email.
  // Only a hash of the email is saved, as Chrome does not need to store the
  // actual email, but only need to compare emails. The hash has low entropy to
  // ensure it cannot be reversed.
  // Returns the incremented value of the pref.
  size_t IncrementEmailToCountDictionaryPref(const char* pref_name,
                                             std::string_view email);

  // Records the number of times the user previously dismissed the Chrome Signin
  // bubble when accepting/declining it. Result is expected to be either
  // `SigninInterceptionResult::kAccepted` or
  // `SigninInterceptionResult::kDeclined`.
  void RecordChromeSigninNumberOfDismissesForAccount(
      const GaiaId& gaia_id,
      SigninInterceptionResult result);

  // Checks if the user previously declined 2 times creating a new profile for
  // this account.
  bool HasUserDeclinedProfileCreation(std::string_view email) const;

  // Fetches the user management status and the cloud user level value of the
  // profile separation policies for `account_info` and runs `callback` with the
  // result. The fetch is attempted at most once per interception. When
  // `kMigrateSecureConnectApiToDmServer` is enabled, this starts as soon as
  // `is_subject_to_enterprise_features` is `kTrue` (without waiting for
  // `is_subject_to_parental_controls`) and relies on
  // `UserCloudManagementStatusFetcher`'s own timeout; otherwise it shares the
  // 5s interception info timeout.
  void EnsureAccountLevelSigninRestrictionFetchInProgress(
      const AccountInfo& account_info,
      base::OnceCallback<void(std::optional<policy::UserManagementStatus>,
                              policy::ProfileSeparationPolicies)> callback);

  // Fetches account-level management status and profile separation policies via
  // the Device Management (DM) Server.
  void FetchAccountLevelSigninRestrictionWithDmServer(
      const AccountInfo& account_info,
      base::OnceCallback<void(std::optional<policy::UserManagementStatus>,
                              policy::ProfileSeparationPolicies)> callback);

  // Fetches account-level profile separation policies via the legacy
  // SecureConnect API.
  void FetchAccountLevelSigninRestrictionWithSecureConnect(
      const AccountInfo& account_info,
      base::OnceCallback<void(std::optional<policy::UserManagementStatus>,
                              policy::ProfileSeparationPolicies)> callback);

  // Returns whether enterprise policies can be applied to the intercepted
  // account. With `kMigrateSecureConnectApiToDmServer`, only the DM Server
  // management status is used, and this fails open (returns false) if it is
  // unavailable. Must only be called once the required extended account info
  // is available.
  bool CanApplyEnterprisePoliciesToInterceptedAccount(
      const AccountInfo& intercepted_account_info) const;

  // Called when the user management status and the value of the cloud user
  // level value of the ManagedAccountsSigninRestriction are received.
  void OnAccountLevelManagedAccountsSigninRestrictionReceived(
      const CoreAccountId& account_id,
      std::optional<policy::UserManagementStatus> management_status,
      policy::ProfileSeparationPolicies profile_separation_policies);

  // Records the heuristic outcome and latency metrics.
  void RecordSigninInterceptionHeuristicOutcome(
      SigninInterceptionHeuristicOutcome outcome) const;

  // Shows HaTS survey to eligible users.
  void LaunchHatsSurvey(const std::string& trigger);

  // Returns true if we have all the extended account information which might
  // factor in to the intercept heuristic. If we don't have 'Full' information,
  // but do have the 'Required' information above, we will make a best-effort
  // decision based on sensible defaults.
  // Returns false otherwise.
  bool IsFullExtendedAccountInfoAvailable(
      const AccountInfo& account_info) const;

  // Struct to ease the resetting of the `DiceWebSigninInterceptor` class
  // through the `DiceWebSigninInterceptor::Reset()` method.
  // It should hold the data that are variable between different intereceptions.
  struct ResetableState {
    ResetableState();
    ~ResetableState();

    // Members below are related to the interception in progress.
    base::WeakPtr<content::WebContents> web_contents_;
    bool is_interception_in_progress_ = false;
    CoreAccountId account_id_;
    bool new_account_interception_ = false;
    bool intercepted_account_management_accepted_ = false;
    std::optional<WebSigninInterceptor::SigninInterceptionType>
        interception_type_;
    std::optional<signin_metrics::AccessPoint> access_point_;

    // Timeout for waiting for extended account info and capabilities (see
    // `ProcessInterceptionOrWait()`). Stopped once full capabilities arrive (on
    // the DM Server path) or when the timeout fires; `!IsRunning()` indicates
    // that the capability wait has finished.
    base::OneShotTimer interception_info_available_timeout_;

    std::unique_ptr<DiceSignedInProfileCreator> dice_signed_in_profile_creator_;
    // Used to retain the interception UI bubble until profile creation
    // completes.
    std::unique_ptr<ScopedWebSigninInterceptionBubbleHandle>
        interception_bubble_handle_;

    // Used for metrics.
    bool was_interception_ui_displayed_ = false;

    // Used to fetch the cloud user level policy value of the profile separation
    // policies. This can only fetch one policy value for one account at the
    // time.
    std::unique_ptr<policy::UserCloudSigninRestrictionPolicyFetcher>
        account_level_signin_restriction_policy_fetcher_;
    std::unique_ptr<policy::UserCloudManagementStatusFetcher>
        account_level_management_status_fetcher_;
    // Value of the management status for the intercepted account, set only if
    // the `kMigrateSecureConnectApiToDmServer` feature is enabled and the DM
    // Server fetch succeeded.
    std::optional<policy::UserManagementStatus>
        intercepted_account_management_status_;
    // Value of  the profile separation policies for the intercepted account. If
    // no value is set, then we have not yet received the policy value.
    std::optional<policy::ProfileSeparationPolicies>
        intercepted_account_profile_separation_policies_;
    // Whether the account level fetch was started for this interception.
    bool account_level_signin_restriction_fetch_attempted_ = false;
    // Whether the account level fetch completed (successfully or not), or the
    // interception info fetch timed out on the legacy SecureConnect path. Once
    // true, no more asynchronous information is awaited.
    bool account_level_signin_restriction_fetch_completed_ = false;

    base::ScopedClosureRunner disable_management_disclaimer_until_reset_;

    std::vector<CoreAccountId> secondary_accounts_;
    bool dice_signin_session_complete_ = false;
    bool waiting_for_dice_signin_session_completion_ = false;
    std::optional<base::TimeTicks> session_completion_wait_start_time_;
    base::OnceClosure deferred_action_callback_;

    // Stores `primary_is_connected` from the initial token exchange during a
    // multi-account sign-in so downstream heuristics can evaluate it after
    // asynchronous fetches complete.
    signin::Tribool primary_is_connected_ = signin::Tribool::kUnknown;

    bool account_preview_fetch_started_ = false;
    base::OneShotTimer account_preview_timeout_timer_;
    // Callback to be invoked after the user makes a choice in the interception
    // bubble. Stored here while awaiting asynchronous fetches (e.g. account
    // preview data) before showing the bubble.
    base::OnceCallback<void(SigninInterceptionResult)>
        interception_bubble_callback_;

    // Armed when a `kEnterpriseForced` dialog is shown and disarmed only once
    // interception succeeds (management accepted in this profile or the account
    // moved to a new profile). While true, `Reset()` clears/removes the
    // intercepted account (deferred via `PostTask()`, or synchronously from
    // `OnProfileWillBeDestroyed()`).
    bool should_clear_enterprise_account_on_reset_ = false;
  };

  void OnAccountPreviewPreferenceReceived(
      WebSigninInterceptor::Delegate::BubbleParameters bubble_parameters,
      bool is_timeout,
      std::optional<signin::AccountPreviewService::AccountPreviewPreference>
          preference);

  const raw_ptr<Profile> profile_;
  const raw_ptr<signin::IdentityManager> identity_manager_;
  std::unique_ptr<WebSigninInterceptor::Delegate> delegate_;
  const raw_ref<metrics::ProfileMetricsService> profile_metrics_service_;
  base::ScopedObservation<Profile, ProfileObserver> profile_observation_{this};
  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      account_info_update_observation_{this};

  std::unique_ptr<ResetableState> state_;
  // Pending incoming session startup handed off to this profile via
  // `CreateBrowserAfterSigninInterception()`. Held outside `state_` so
  // `Reset()` does not cancel it and incoming startups do not interfere with
  // outgoing interceptions. `session_startup_bubble_handles_` is declared after
  // `session_startup_helper_` so bubble handles are destroyed (closing the
  // source bubble UI) before the helper is destroyed; multiple handles may be
  // attached if another profile switch arrives while startup is in progress.
  std::unique_ptr<DiceInterceptedSessionStartupHelper> session_startup_helper_;
  std::vector<std::unique_ptr<ScopedWebSigninInterceptionBubbleHandle>>
      session_startup_bubble_handles_;

  // Value that should be return when trying to the value of the profile
  // separation policies for the intercepted account. This should never be
  // used in place of `intercepted_account_profile_separation_policies_`.
  // This field is excluded from `ResetableState` as tests do not expect to
  // reset this value, it is expected to be sticky across tests.
  std::optional<policy::ProfileSeparationPolicies>
      intercepted_account_profile_separation_policies_response_for_testing_;
  std::optional<policy::UserManagementStatus>
      intercepted_account_management_status_response_for_testing_;

  base::WeakPtrFactory<DiceWebSigninInterceptor> weak_factory_{this};
};

#endif  // CHROME_BROWSER_SIGNIN_DICE_WEB_SIGNIN_INTERCEPTOR_H_
