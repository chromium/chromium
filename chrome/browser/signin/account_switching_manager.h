// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SIGNIN_ACCOUNT_SWITCHING_MANAGER_H_
#define CHROME_BROWSER_SIGNIN_ACCOUNT_SWITCHING_MANAGER_H_

#include <memory>
#include <optional>

#include "base/auto_reset.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/signin/account_switching_profile_creator.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/browser/account_preview_data.h"
#include "components/signin/public/browser/account_preview_data_service.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/primary_account_change_event.h"
#include "google_apis/gaia/core_account_id.h"
#include "google_apis/gaia/gaia_id.h"

static_assert(BUILDFLAG(ENABLE_DICE_SUPPORT));

class AccountReconcilor;
class BrowserWindowInterface;
class PrefRegistrySimple;
class PrefService;
class Profile;
class ProfileBrowserCollection;
class SigninClient;
struct AccountSwitchingBubbleData;

namespace metrics {
class ProfileMetricsService;
}

namespace syncer {
class SyncService;
}

namespace signin {

enum class AccountSwitchingPromoShouldShowResult;

// Outcome of attempting to present the Desktop Smart Account Switching prompt
// bubble.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(AccountSwitchingPromoResult)
enum class AccountSwitchingPromoResult {
  // The user clicked the accept button to proceed with account switching.
  kAccepted = 0,
  // The user explicitly declined the promo ("Not now").
  kDeclined = 1,
  // The user closed the promo without an explicit accept/decline choice (e.g.
  // close button, Escape key, or clicking the avatar pill).
  kDismissed = 2,
  // The promo was closed or destroyed without any user interaction (e.g.
  // browser window close, preemption by another bubble, account invalidation
  // while visible, or manager shutdown while active).
  kIgnored = 3,
  // The promo bubble was never displayed for another reason (e.g. aborted
  // before display while waiting for the avatar anchor).
  kNotDisplayedOther = 4,
  // The promo bubble was not displayed because the browser window has no
  // visible profile avatar button to anchor to.
  kNotDisplayedNoAvatarButton = 5,
  // The promo bubble was not displayed because no usable normal browser window
  // (with a `SigninViewController`) was available, or the chosen window closed
  // while fetching preview data.
  kNotDisplayedNoBrowserWindow = 6,
  // The promo bubble was not displayed because competing sign-in/avatar UI or
  // another promo/toast was active on every otherwise usable browser window (or
  // appeared on the chosen window while fetching preview data).
  kNotDisplayedCompetingUi = 7,
  // The promo bubble was not displayed because fetching the target account's
  // preview data failed or returned no data.
  kNotDisplayedPreviewDataFetchFailed = 8,
  // The promo bubble was not displayed because fetching the target account's
  // preview data timed out.
  kNotDisplayedPreviewDataFetchTimeout = 9,
  // The promo bubble was not displayed because promo eligibility or the
  // preferred account pair changed during the startup delay or preview-data
  // fetch.
  kNotDisplayedEligibilityChanged = 10,
  // The promo bubble was not displayed because `AccountSwitchingManager` shut
  // down during the startup delay or preview-data fetch.
  kNotDisplayedShutdown = 11,
  kMaxValue = kNotDisplayedShutdown,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/signin/enums.xml:AccountSwitchingPromoResult)

// Manages Desktop Smart Account Switching promo eligibility, cold-startup
// triggering, presentation, throttling, and account-switching execution for a
// single regular profile (controlled by
// `switches::kEnableAccountPreviewSwitchingAccount`, which covers both
// in-profile switching and creating a new profile).
class AccountSwitchingManager : public KeyedService,
                                public IdentityManager::Observer {
 public:
  using ShowBubbleCallback = base::RepeatingCallback<base::ScopedClosureRunner(
      BrowserWindowInterface*,
      const AccountSwitchingBubbleData&,
      base::OnceCallback<void(AccountSwitchingPromoResult)>)>;
  using ShowConfirmationBubbleCallback =
      base::RepeatingCallback<void(BrowserWindowInterface*)>;
  using NewProfileCreationCallback =
      base::RepeatingCallback<void(const CoreAccountId&,
                                   AccountSwitchingProfileCreationCallback)>;

  static constexpr base::TimeDelta kPrimaryAccountSigninGracePeriod =
      base::Days(28);
  static constexpr base::TimeDelta kGlobalIgnoreCooldown = base::Days(7);
  static constexpr base::TimeDelta kGlobalExplicitDismissalCooldown =
      base::Days(28);
  static constexpr base::TimeDelta kPostSwitchCooldown = base::Days(7);
  static constexpr base::TimeDelta kSwitchBackWindowDuration = base::Days(7);
  static constexpr int kMaxPairIgnores = 5;
  static constexpr int kMaxPairExplicitDismissals = 2;
  // Maximum time to wait on cold startup for an already in-flight
  // `AccountPreviewDataService` batch refresh (e.g. a periodic refresh) to
  // compute a fresh switching candidate before giving up for the session.
  static constexpr base::TimeDelta kStartupSwitchingCandidateTimeout =
      base::Seconds(5);
  static constexpr base::TimeDelta kPreviewDataFetchTimeout = base::Seconds(5);

  static bool IsFeatureEnabled();
  static void RegisterProfilePrefs(PrefRegistrySimple* registry);
  // Increments the persisted promo shown count for the unordered pair
  // `{primary_gaia_id, target_gaia_id}` and records
  // `Signin.AccountSwitchingPromo.ShownCount` when the promo bubble is shown.
  // Both IDs must be non-empty and distinct.
  static void RecordPromoShown(PrefService& prefs,
                               const GaiaId& primary_gaia_id,
                               const GaiaId& target_gaia_id);
  static base::AutoReset<ShowBubbleCallback*> SetShowBubbleCallbackForTesting(
      ShowBubbleCallback* callback);
  static base::AutoReset<ShowConfirmationBubbleCallback*>
  SetShowConfirmationBubbleCallbackForTesting(
      ShowConfirmationBubbleCallback* callback);
  static base::AutoReset<std::optional<base::TimeDelta>>
  SetStartupEvaluationDelayForTesting(base::TimeDelta delay);

  // `prefs`, `signin_client`, `identity_manager`, `account_reconcilor`, and
  // `profile_metrics_service` must be non-null and outlive `this`.
  // `local_state`, `account_preview_data_service`, `sync_service`, and
  // `browser_collection` may be null (e.g. when Sync is disabled via
  // `--disable-sync` or in tests) and must outlive `this` until `Shutdown()` if
  // non-null. Requires `IsFeatureEnabled()`. When `browser_collection` is null,
  // the constructor is a no-op. Otherwise, it observes `identity_manager`,
  // validates any switch-back window, and evaluates cold-startup eligibility
  // once refresh tokens finish loading (or immediately if already loaded),
  // waiting up to `kStartupSwitchingCandidateTimeout` if
  // `account_preview_data_service` has a batch refresh in progress. Only if
  // eligible is the remaining
  // `switches::kAccountPreviewSwitchingAccountStartupDelay` waited (or promo
  // presentation attempted immediately if that delay already elapsed while
  // waiting).
  // TODO(crbug.com/591135993): Temporarily accepts `profile` as an exception
  // for new-profile switching (`StartAccountSwitchingProfileCreation()`, Arm
  // 2). Decouple `DiceSignedInProfileCreator` / profile creation helpers from
  // `Profile*` (passing `IdentityManager*` / sub-elements instead) and remove
  // this parameter. If null (e.g. in standalone tests without a testing
  // callback override), new-profile switches fail closed.
  AccountSwitchingManager(
      PrefService* prefs,
      const PrefService* local_state,
      SigninClient* signin_client,
      IdentityManager* identity_manager,
      AccountPreviewDataService* account_preview_data_service,
      syncer::SyncService* sync_service,
      AccountReconcilor* account_reconcilor,
      metrics::ProfileMetricsService* profile_metrics_service,
      ProfileBrowserCollection* browser_collection,
      Profile* profile = nullptr);

  AccountSwitchingManager(const AccountSwitchingManager&) = delete;
  AccountSwitchingManager& operator=(const AccountSwitchingManager&) = delete;

  ~AccountSwitchingManager() override;

  // KeyedService:
  void Shutdown() override;

  // Returns the target account for the active 7-day Arm 1 Profile Menu
  // switch-back row, or `std::nullopt` if no valid window is active (including
  // when switch-back is disabled or the switch-back limit has been reached) or
  // the target account cannot currently be switched to. Permanently clears
  // expired or invalidated switch-back state from `SigninPrefs`.
  std::optional<AccountInfo> GetSwitchBackTargetAccount();
  // Executes an in-profile primary-account switch to the other account in the
  // active 7-day Arm 1 switch-back pair using
  // `signin_metrics::AccessPoint::kProfileMenuSwitchAccount`, keeping the
  // original 7-day window start timestamp so the user can toggle `A <-> B`
  // until expiration or (when
  // `switches::kAccountPreviewSwitchingAccountMaxSwitchBackCount` is
  // non-negative) until that many switch-backs have completed, at which point
  // the window is permanently cleared. Always records the completed
  // switch-back count in `SigninPrefs` even when switch-backs are unlimited.
  // Returns true if the switch succeeded.
  bool SwitchBackAccount();

  bool CanShowPromoForTesting() const;
  void TriggerStartupEvaluationForTesting();
  void SetNewProfileCreationCallbackForTesting(
      NewProfileCreationCallback callback);
  void CompleteSwitchForTesting(bool success);
  bool IsPromoFetchInProgressForTesting() const;
  bool IsPromoActiveForTesting() const;
  bool IsSwitchInProgressForTesting() const;
  bool IsSwitchBackWindowActiveForTesting() const;
  bool HasCompletedStartupEvaluationForTesting() const;

 private:
  struct AccountPair {
    GaiaId primary_gaia_id;
    GaiaId target_gaia_id;

    bool operator==(const AccountPair&) const = default;
  };

  struct SwitchBackWindow {
    AccountPair pair;
    base::Time start_time;
    int switch_back_count = 0;
  };

  enum class AccountEligibility {
    kEligible,
    kAuthError,
    kIneligible,
  };

  // IdentityManager::Observer:
  void OnPrimaryAccountChanged(const PrimaryAccountChangeEvent& event) override;
  void OnRefreshTokensLoaded() override;
  void OnRefreshTokenRemovedForAccount(
      const CoreAccountId& account_id) override;
  void OnExtendedAccountInfoRemoved(const AccountInfo& info) override;

  // Promo eligibility checks. Require loaded refresh tokens (checked once in
  // `MaybeEvaluateStartupEligibility()`).
  std::optional<AccountPair> GetEligiblePromoPair(
      bool check_promo_eligibility = true) const;
  AccountSwitchingPromoShouldShowResult EvaluatePromoPair(
      bool check_promo_eligibility) const;
  AccountSwitchingPromoShouldShowResult EvaluatePrimaryAccount() const;
  AccountSwitchingPromoShouldShowResult EvaluateAccountForSwitching(
      const GaiaId& candidate_gaia_id) const;
  AccountEligibility EvaluateAccountEligibility(
      const AccountInfo& account_info) const;
  // Evaluates target-independent promo prerequisites (profile/switching
  // eligibility, eligible primary account and its sign-in grace period, and
  // global promo cooldowns). Called early on startup to short-circuit
  // before waiting on `AccountPreviewDataService` for a switching candidate,
  // avoiding unnecessary waiting and checks for ineligible profiles.
  AccountSwitchingPromoShouldShowResult EvaluatePreliminaryPromoChecks() const;
  AccountSwitchingPromoShouldShowResult EvaluatePromoForPair(
      const AccountPair& pair) const;

  // Promo result handling and throttling state updates.
  void OnPromoResult(base::WeakPtr<BrowserWindowInterface> promo_browser,
                     AccountSwitchingPromoResult result);
  void RecordPromoIgnored(const AccountPair& pair);
  void RecordPromoExplicitlyDismissed(const AccountPair& pair);

  // Account switching checks and execution.
  AccountSwitchingPromoShouldShowResult EvaluateProfileEligibilityForSwitching()
      const;
  std::optional<SwitchBackWindow> FindSwitchBackWindow() const;
  bool IsSwitchBackWindowActive() const;
  void ActivateSwitchBackWindow(const AccountPair& pair, base::Time start_time);
  void ValidateOrClearSwitchBackWindow();
  void ClearSwitchBackWindow();
  bool StartSwitching(AccountPair pair,
                      base::WeakPtr<BrowserWindowInterface> promo_browser);
  void OnNewProfileCreated(AccountSwitchingProfileCreationResult result);
  void OnSwitchFinished(bool success);
  void ShowInProfileConfirmationBubble(
      base::WeakPtr<BrowserWindowInterface> preferred_browser,
      const GaiaId& source_gaia_id,
      const GaiaId& expected_gaia_id);
  void ShowConfirmationBubble(BrowserWindowInterface* browser_window,
                              const GaiaId& source_gaia_id);

  // Cold-startup promo trigger, preview-data fetch, and presentation.
  void MaybeEvaluateStartupEligibility();
  void OnStartupSwitchingCandidateReady(
      base::TimeTicks evaluation_start_time,
      std::optional<AccountPreviewDataService::AccountPreviewPreference>
          candidate);
  void TryShowStartupPromo();
  void FetchPreviewDataForPromo(BrowserWindowInterface* browser_window,
                                const AccountPair& promo_pair);
  void OnTargetPreviewDataFetched(
      base::WeakPtr<BrowserWindowInterface> browser_window,
      std::optional<AccountPreviewData> data);
  void OnPreviewDataFetchTimeout();
  void CancelPendingPromoFetch();

  const raw_ref<PrefService> prefs_;
  const raw_ptr<const PrefService> local_state_;
  const raw_ref<SigninClient> signin_client_;
  const raw_ref<IdentityManager> identity_manager_;
  const raw_ptr<AccountPreviewDataService> account_preview_data_service_;
  raw_ptr<syncer::SyncService> sync_service_;
  const raw_ref<AccountReconcilor> account_reconcilor_;
  const raw_ref<metrics::ProfileMetricsService> profile_metrics_service_;
  raw_ptr<ProfileBrowserCollection> browser_collection_;
  // TODO(crbug.com/591135993): Remove `profile_` once
  // `StartAccountSwitchingProfileCreation()` and `DiceSignedInProfileCreator`
  // no longer depend on `Profile*`.
  raw_ptr<Profile> profile_;
  NewProfileCreationCallback new_profile_creation_callback_for_testing_;

  base::ScopedObservation<IdentityManager, IdentityManager::Observer>
      identity_manager_observation_{this};

  bool has_evaluated_startup_ = false;
  bool is_waiting_for_startup_candidate_ = false;
  base::OneShotTimer startup_delay_timer_;
  base::OneShotTimer preview_data_fetch_timeout_timer_;
  std::unique_ptr<AccountSwitchingBubbleData> pending_promo_bubble_data_;

  std::optional<AccountPair> active_promo_;
  std::optional<AccountPair> active_switch_;
  // True while a posted `ShowInProfileConfirmationBubble()` task is pending
  // after a successful in-profile switch, so `Shutdown()` can record
  // `kNotDisplayed` if the task is dropped before running.
  bool has_pending_in_profile_confirmation_bubble_ = false;
  // True while `SwitchBackAccount()` is executing
  // `SwitchPrimaryAccountWithinProfile()`. Prevents re-entrancy and stops our
  // `IdentityManager::Observer` callbacks from clearing the switch-back window
  // during the transient signed-out step (`RemovePrimaryAccountButKeepTokens`
  // before `SetPrimaryAccount`). `OnAccountSwitchingPrimaryAccountSet()` still
  // runs on `kSet` so `kSwitchedBack` tagging and switch-back metrics record.
  bool is_switching_back_ = false;
  base::ScopedClosureRunner close_promo_bubble_;

  // Invalidated when a pending preview-data fetch completes, times out, or is
  // cancelled on `Shutdown()` so late callbacks are dropped.
  base::WeakPtrFactory<AccountSwitchingManager> pending_fetch_weak_factory_{
      this};

  // Declared last so pending promo callbacks are invalidated before
  // `close_promo_bubble_` closes any open bubble on destruction.
  base::WeakPtrFactory<AccountSwitchingManager> weak_ptr_factory_{this};
};

}  // namespace signin

#endif  // CHROME_BROWSER_SIGNIN_ACCOUNT_SWITCHING_MANAGER_H_
