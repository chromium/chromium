// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ENTERPRISE_SIGNIN_PROFILE_MANAGEMENT_DISCLAIMER_SERVICE_H_
#define CHROME_BROWSER_ENTERPRISE_SIGNIN_PROFILE_MANAGEMENT_DISCLAIMER_SERVICE_H_

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/cancelable_callback.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list_types.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/enterprise/signin/managed_profile_creation_controller.h"
#include "chrome/browser/enterprise/signin/managed_profile_creator.h"
#include "chrome/browser/ui/browser_window/public/browser_collection_observer.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/webui/signin/signin_utils.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/policy/core/browser/signin/profile_separation_policies.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/identity_manager/identity_manager.h"

class Profile;
class ProfileAttributesEntry;
class ProfileBrowserCollection;
class SigninPolicyFetchTracker;

namespace base {
class TickClock;
}  // namespace base

namespace signin {
class IdentityManager;
}

namespace policy {
class UserCloudSigninRestrictionPolicyFetcher;
struct UserManagementStatus;
}  // namespace policy

// Service responsible to show enterprise management disclaimers at startup on
// the focused browser to profiles where the signed in account is a managed
// account and the user has yet to accept profile management.
class ProfileManagementDisclaimerService
    : public KeyedService,
      public signin::IdentityManager::Observer,
      public BrowserCollectionObserver {
 public:
  // The delay between policy registration retry.
  static constexpr base::TimeDelta kPolicyRegistrationRetryDelay =
      base::Hours(8);

  // After a management status fetch fails, automatic attempts for the same
  // account wait this long before asking the server again. Explicit requests
  // through `EnsureManagedProfileForAccount()` are not delayed.
  static constexpr base::TimeDelta kManagementStatusFetchRetryDelay =
      base::Minutes(5);

  // `tick_clock` is used for `kManagementStatusFetchRetryDelay`. If null,
  // `base::DefaultTickClock::GetInstance()` is used. Otherwise, `tick_clock`
  // must outlive this service.
  explicit ProfileManagementDisclaimerService(
      Profile* profile,
      const base::TickClock* tick_clock = nullptr);
  ~ProfileManagementDisclaimerService() override;

  ProfileManagementDisclaimerService(
      const ProfileManagementDisclaimerService&) = delete;
  ProfileManagementDisclaimerService& operator=(
      const ProfileManagementDisclaimerService&) = delete;

  // The callback will be called with the profile that was chosen to be managed,
  // it may be null if the user denied management.
  // See `ManagedProfileCreationController::CreateManagedProfile()` for a
  // detailed description of the `callback` parameter.
  // The caller must ensure that we are not already creating a managed profile
  // for another account using `GetAccountBeingConsideredForManagementIfAny()`.
  // Virtual for testing purposes.
  virtual void EnsureManagedProfileForAccount(
      const CoreAccountId& account_id,
      signin_metrics::AccessPoint access_point,
      base::OnceCallback<void(Profile*, bool)> callback);

  // Returns an empty `CoreAccountId` if no profile creation is in progress.
  const CoreAccountId& GetAccountBeingConsideredForManagementIfAny() const;

  // Stop the current process if possible. Returns true if the process was
  // stopped. The process can be stopped if there is no dialog shown and if
  // the current process was not started by `EnsureManagedProfileForAccount`.
  bool StopCurrentProcessIfPossible();

  void SetProfileSeparationPoliciesForTesting(
      std::optional<policy::ProfileSeparationPolicies> value) {
    profile_separation_policies_for_testing_ = std::move(value);
  }

  void SetUserChoiceForTesting(signin::SigninChoice choice) {
    user_choice_for_testing_ = std::move(choice);
  }

  // Registers a callback for testing without triggering a disclaimer flow.
  void AddCallbackForTesting(base::OnceCallback<void(Profile*, bool)> callback);

  base::ScopedClosureRunner DisableManagementDisclaimerUntilReset();
  [[nodiscard]] base::ScopedClosureRunner
  AutoAcceptManagementDisclaimerUntilReset();

  // Returns whether the device signals disclaimer is required for this profile.
  bool IsDeviceSignalsDisclaimerRequired(
      BrowserWindowInterface* browser = nullptr) const;

  // Marks the consent as granted in the profile preferences.
  void OnDeviceSignalsCollectionConsentGranted();

  void OpenPrivacyPolicyArticlePopUp(bool is_modal_dialog);

  // The device signals disclaimer is gated behind --no-first-run, however for
  // accurate browser tests it can be bypassed using this function.
  inline void SetBypassNoFirstRunForTesting(bool new_value) {
    bypass_no_first_run_ = new_value;
  }

 private:
  struct ResetableState {
    ResetableState();
    ~ResetableState();
    ResetableState(const ResetableState& other) = delete;
    ResetableState& operator=(const ResetableState& other) = delete;

    // Timeout for waiting for full information to be available.
    base::OneShotTimer extended_account_info_wait_timeout;
    base::OneShotTimer refresh_token_wait_timeout;

    std::unique_ptr<ManagedProfileCreationController>
        profile_creation_controller;
    std::unique_ptr<policy::UserCloudSigninRestrictionPolicyFetcher>
        user_cloud_signin_restriction_policy_fetcher;

    base::WeakPtr<Profile> profile_to_continue_in;
    CoreAccountId account_id;
    bool profile_creation_required_by_policy = false;
    bool cancelable = true;
    bool is_fetching_management_status = false;

    // The access point always has a value if the account_id is set.
    std::optional<signin_metrics::AccessPoint> access_point;

    // Callbacks to be executed the user chooses which profile to be managed and
    // whether management is required by policy. The first parameter is the
    // profile that was chosen, it may be null if the user denied management.
    // The second parameter is whether management is required by policy.
    base::OnceCallbackList<void(Profile*, bool)> callbacks;

    base::WeakPtrFactory<ResetableState> weak_ptr_factory{this};
  };

  signin::IdentityManager* GetIdentityManager();
  AccountInfo GetPrimaryAccountInfo();
  AccountInfo GetExtendedAccountInfo(const CoreAccountId& account_id);

  // Attempts to show the enterprise management disclaimer. The disclaimer will
  // be shown if the following conditions are met:
  // - There is a browser opened with focus for this profile.
  // - There is a primary account with all the info available and it is managed.
  // - The user has not yet accepted the management disclaimer.
  // - No disclaimer is currently shown.
  // - There is no Signin interception happening.
  // - The profile separation policies for the primary account are known.
  // If either information is unknown, we will attempt to fetch it and retry to
  // show the disclaimer once we receive it.
  void MaybeShowEnterpriseManagementDisclaimer(
      const CoreAccountId& account_id,
      signin_metrics::AccessPoint access_point);

  void OnManagedProfileCreationResult(
      base::expected<Profile*, ManagedProfileCreationFailureReason> result,
      bool profile_creation_required_by_policy);

  // Resets the state of this service after a management disclaimer has been
  // handled.
  void Reset();

  void SetEnableManagementDisclaimerOnPrimaryAccountChange(bool enabled) {
    enable_management_disclaimer_ = enabled;
  }

  void MaybeResetAcceptManagementDisclaimer(bool auto_accept_management);

  // Updates the last policy registration failure time preference for rate
  // limiting / backoff between failed registration attempts, or clears it if
  // the account is managed.
  void UpdatePolicyRegistrationFailureTime(
      const GaiaId& gaia_id,
      bool is_managed_account,
      bool update_failure_time_on_unmanaged);

  // Returns true if the account is eligible to show the management disclaimer.
  bool IsEligibleForManagementDisclaimer(bool is_managed_account);

  // Handles auto-accepting account management if configured. Returns true if
  // management was auto-accepted, false otherwise.
  bool MaybeAutoAcceptManagement();

  void OnRegisteredForPolicy(const CoreAccountId& account_id,
                             bool is_from_cached_registration_result,
                             bool is_managed_account);

  // Called when the profile separation policies are fetched.
  void OnProfileSeparationPoliciesFetched(
      policy::ProfileSeparationPolicies profile_separation_policies);

  // Returns whether an automatic attempt for `account_id` must wait because a
  // management status fetch for it failed less than
  // `kManagementStatusFetchRetryDelay` ago.
  bool ShouldDelayManagementStatusFetch(const CoreAccountId& account_id) const;

  // Called when the user cloud management status and profile separation
  // policies are fetched from the Device Management server. `state_weak_ptr`
  // and `account_id` are bound into the callback to guarantee concurrency
  // safety and avoid stale callbacks if `Reset()` or an account switch occurs
  // while the network fetch is in flight.
  void OnManagementStatusFetched(
      base::WeakPtr<ResetableState> state_weak_ptr,
      const CoreAccountId& account_id,
      std::optional<policy::UserManagementStatus> status,
      policy::ProfileSeparationPolicies profile_separation_policies);

  // Opens the device signals disclaimer dialog if the following conditions
  // apply for the current profile:
  // - The user has accepted profile management notice.
  // - The user has NOT granted permanent device signals collection permission
  //    (device_signals::prefs::kDeviceSignalsPermanentConsentReceived)
  // BrowserWindowInterface weak pointers for all open dialogs are kept in
  // `opened_device_signals_disclaimers_`.
  void MaybeShowDeviceSignalsDisclaimerDialog(BrowserWindowInterface* browser);

  void HandleDeviceSignalsDisclaimerChoice(
      base::WeakPtr<BrowserWindowInterface> source_browser,
      signin::DeviceSignalsDisclaimerResult result);

  // signin::IdentityManager::Observer:
  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event_details) override;
  void OnExtendedAccountInfoUpdated(const AccountInfo& info) override;
  void OnRefreshTokenUpdatedForAccount(
      const CoreAccountInfo& account_info) override;

  // BrowserCollectionObserver:
  void OnBrowserActivated(BrowserWindowInterface* browser) override;

  const raw_ref<Profile> profile_;
  std::unique_ptr<ResetableState> state_;
  std::optional<policy::ProfileSeparationPolicies>
      profile_separation_policies_for_testing_;
  std::optional<signin::SigninChoice> user_choice_for_testing_;

  int active_auto_accept_count_ = 0;
  bool auto_accept_management_ = false;
  bool enable_management_disclaimer_ = true;
  SigninPrefs signin_prefs_;

  std::vector<base::WeakPtr<BrowserWindowInterface>>
      opened_device_signals_disclaimers_;
  base::WeakPtr<BrowserWindowInterface> privacy_article_browser_;
  bool bypass_no_first_run_ = false;

  std::map<CoreAccountId, std::unique_ptr<SigninPolicyFetchTracker>>
      policy_fetch_tracker_by_account_id_;

  const raw_ref<const base::TickClock> tick_clock_;

  // When the last management status fetch failed, for each account whose last
  // fetch failed. Kept in memory only, so a restart asks the server again.
  std::map<CoreAccountId, base::TimeTicks> last_failed_management_status_fetch_;

  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      scoped_identity_manager_observation_{this};

  base::ScopedObservation<ProfileBrowserCollection, BrowserCollectionObserver>
      scoped_browser_collection_observation_{this};

  base::WeakPtrFactory<ProfileManagementDisclaimerService> weak_ptr_factory_{
      this};
};

#endif  // CHROME_BROWSER_ENTERPRISE_SIGNIN_PROFILE_MANAGEMENT_DISCLAIMER_SERVICE_H_
