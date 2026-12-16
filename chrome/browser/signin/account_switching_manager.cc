// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/signin/account_switching_manager.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/check_is_test.h"
#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/json/values_util.h"
#include "base/notreached.h"
#include "base/numerics/clamped_math.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/account_switching_metrics.h"
#include "chrome/browser/signin/chrome_signin_pref_names.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/signin_ui_util.h"
#include "chrome/browser/signin/signin_util.h"
#include "chrome/browser/ui/browser_window/public/browser_collection.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/signin/account_switching_bubble.h"
#include "chrome/browser/ui/signin/signin_view_controller.h"
#include "chrome/common/pref_names.h"
#include "components/metrics/profile_metrics_service.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/signin/core/browser/account_preview_data.h"
#include "components/signin/core/browser/account_preview_data_service.h"
#include "components/signin/core/browser/account_reconcilor.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_client.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/account_managed_status_finder.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_utils.h"
#include "components/signin/public/identity_manager/primary_account_change_event.h"
#include "components/signin/public/identity_manager/tribool.h"
#include "components/sync/service/sync_service.h"
#include "google_apis/gaia/core_account_id.h"
#include "google_apis/gaia/gaia_id.h"

namespace signin {

namespace {

using ShouldShowResult = AccountSwitchingPromoShouldShowResult;

AccountSwitchingManager::ShowBubbleCallback*
    g_show_bubble_callback_for_testing = nullptr;
AccountSwitchingManager::ShowConfirmationBubbleCallback*
    g_show_confirmation_bubble_callback_for_testing = nullptr;
std::optional<base::TimeDelta> g_startup_evaluation_delay_for_testing;

base::TimeDelta GetStartupEvaluationDelay() {
  return std::max(
      base::TimeDelta(),
      g_startup_evaluation_delay_for_testing.value_or(
          switches::kAccountPreviewSwitchingAccountStartupDelay.Get()));
}

std::optional<int> GetMaxSwitchBackCount() {
  const int max_count =
      switches::kAccountPreviewSwitchingAccountMaxSwitchBackCount.Get();
  if (max_count < 0) {
    return std::nullopt;
  }
  return max_count;
}

// Schema of the profile dictionary preference
// `prefs::kAccountSwitchingPromoState`:
//
// {
//   // Total number of times the promo bubble was shown in this profile.
//   "shown_count": 3,
//   // Total number of times the promo was ignored without explicit action.
//   "ignore_count": 2,
//   // Timestamp of the last ignore.
//   "last_ignored_time": "<base::Time>",
//   // Timestamp of the last explicit dismissal ("Not now").
//   "last_explicit_dismissal_time": "<base::Time>",
//   // Timestamp of the last completed switch.
//   "last_switch_time": "<base::Time>"
// }
constexpr char kGlobalShownCountKey[] = "shown_count";
constexpr char kGlobalIgnoreCountKey[] = "ignore_count";
constexpr char kLastIgnoredTimeKey[] = "last_ignored_time";
constexpr char kLastExplicitDismissalTimeKey[] = "last_explicit_dismissal_time";
constexpr char kLastSwitchTimeKey[] = "last_switch_time";

bool IsTimeWithinDuration(std::optional<base::Time> start_time,
                          base::Time now,
                          base::TimeDelta duration) {
  // Ignore null timestamps and timestamps in the future (e.g. after backward
  // wall-clock adjustment) so cooldowns and windows do not wedge indefinitely.
  return start_time.has_value() && !start_time->is_null() &&
         *start_time <= now && now - *start_time < duration;
}

bool IsCooldownActive(const base::DictValue& state_dict,
                      std::string_view timestamp_key,
                      base::Time now,
                      base::TimeDelta cooldown) {
  return IsTimeWithinDuration(base::ValueToTime(state_dict.Find(timestamp_key)),
                              now, cooldown);
}

bool IsUsableNormalBrowserWindow(BrowserWindowInterface* browser) {
  return browser &&
         browser->GetType() == BrowserWindowInterface::Type::TYPE_NORMAL &&
         !browser->IsDeleteScheduled();
}

enum class BrowserWindowEligibility {
  kEligible,
  kNoBrowserWindow,
  kCompetingUi,
};

struct BrowserWindowLookupResult {
  raw_ptr<BrowserWindowInterface> browser = nullptr;
  bool blocked_by_competing_ui = false;
};

BrowserWindowEligibility GetBrowserWindowEligibility(
    BrowserWindowInterface* browser) {
  if (!IsUsableNormalBrowserWindow(browser) ||
      (!g_show_bubble_callback_for_testing &&
       !SigninViewController::From(browser))) {
    return BrowserWindowEligibility::kNoBrowserWindow;
  }
  if (signin_ui_util::IsShowingSigninAvatarUi(browser)) {
    return BrowserWindowEligibility::kCompetingUi;
  }
  return BrowserWindowEligibility::kEligible;
}

bool IsEligibleConfirmationBrowserWindow(BrowserWindowInterface* browser) {
  return IsUsableNormalBrowserWindow(browser) &&
         (g_show_confirmation_bubble_callback_for_testing ||
          SigninViewController::From(browser));
}

BrowserWindowLookupResult FindEligibleBrowserWindow(
    ProfileBrowserCollection* browser_collection) {
  BrowserWindowLookupResult result;
  if (!browser_collection) {
    return result;
  }

  browser_collection->ForEach(
      [&result](BrowserWindowInterface* browser) {
        switch (GetBrowserWindowEligibility(browser)) {
          case BrowserWindowEligibility::kEligible:
            result.browser = browser;
            return false;
          case BrowserWindowEligibility::kCompetingUi:
            result.blocked_by_competing_ui = true;
            return true;
          case BrowserWindowEligibility::kNoBrowserWindow:
            return true;
        }
      },
      BrowserCollection::Order::kActivation);
  return result;
}

BrowserWindowInterface* FindEligibleConfirmationBrowserWindow(
    ProfileBrowserCollection* browser_collection) {
  if (!browser_collection) {
    return nullptr;
  }

  BrowserWindowInterface* eligible_browser = nullptr;
  browser_collection->ForEach(
      [&eligible_browser](BrowserWindowInterface* browser) {
        if (IsEligibleConfirmationBrowserWindow(browser)) {
          eligible_browser = browser;
          return false;
        }
        return true;
      },
      BrowserCollection::Order::kActivation);
  return eligible_browser;
}

ShouldShowResult ToShouldShowResult(
    signin_util::SwitchPrimaryAccountWithinProfileResult result) {
  using SwitchResult = signin_util::SwitchPrimaryAccountWithinProfileResult;
  switch (result) {
    case SwitchResult::kSuccess:
      return ShouldShowResult::kEligible;
    case SwitchResult::kSigninNotAllowed:
      return ShouldShowResult::kSigninDisallowed;
    case SwitchResult::kSigninCookiesDisallowed:
      return ShouldShowResult::kSigninCookiesDisallowed;
    case SwitchResult::kSignoutDisallowed:
      return ShouldShowResult::kSignoutDisallowed;
    case SwitchResult::kForceSigninEnabled:
      return ShouldShowResult::kForceSigninEnabled;
    case SwitchResult::kPrimaryAccountHasSyncConsent:
      return ShouldShowResult::kPrimaryAccountHasSyncConsent;
    case SwitchResult::kNoPrimaryAccount:
      return ShouldShowResult::kNoPrimaryAccount;
    case SwitchResult::kEmptyTargetAccountId:
    case SwitchResult::kAlreadyPrimaryAccount:
      return ShouldShowResult::kNoSwitchingCandidate;
    case SwitchResult::kTargetAccountRefreshTokenInError:
      return ShouldShowResult::kCandidateAccountAuthError;
    case SwitchResult::kTargetAccountMissingRefreshToken:
    case SwitchResult::kTargetAccountInfoIncomplete:
    case SwitchResult::kUsernameNotAllowedByPattern:
    case SwitchResult::kTargetAccountManaged:
    case SwitchResult::kTargetAccountManagementStatusUnknown:
      return ShouldShowResult::kCandidateAccountIneligible;
    case SwitchResult::kProfileSeparationRequired:
      return ShouldShowResult::kProfileSeparationRequired;
    case SwitchResult::kAccountSignedInOnOtherProfile:
      return ShouldShowResult::kCandidateSignedInOnOtherProfile;
    case SwitchResult::kRefreshTokensNotLoaded:
    case SwitchResult::kSignoutFailed:
    case SwitchResult::kSigninFailed:
      NOTREACHED();
  }
}

}  // namespace

// static
bool AccountSwitchingManager::IsFeatureEnabled() {
  return base::FeatureList::IsEnabled(switches::kEnableAccountPreviewData) &&
         base::FeatureList::IsEnabled(
             switches::kEnableAccountPreviewSwitchingAccount);
}

// static
base::AutoReset<AccountSwitchingManager::ShowBubbleCallback*>
AccountSwitchingManager::SetShowBubbleCallbackForTesting(
    ShowBubbleCallback* callback) {
  return base::AutoReset<ShowBubbleCallback*>(
      &g_show_bubble_callback_for_testing, callback);
}

// static
base::AutoReset<AccountSwitchingManager::ShowConfirmationBubbleCallback*>
AccountSwitchingManager::SetShowConfirmationBubbleCallbackForTesting(
    ShowConfirmationBubbleCallback* callback) {
  return base::AutoReset<ShowConfirmationBubbleCallback*>(
      &g_show_confirmation_bubble_callback_for_testing, callback);
}

// static
base::AutoReset<std::optional<base::TimeDelta>>
AccountSwitchingManager::SetStartupEvaluationDelayForTesting(
    base::TimeDelta delay) {
  CHECK_IS_TEST();
  return base::AutoReset<std::optional<base::TimeDelta>>(
      &g_startup_evaluation_delay_for_testing, delay);
}

// static
void AccountSwitchingManager::RegisterProfilePrefs(
    PrefRegistrySimple* registry) {
  registry->RegisterDictionaryPref(prefs::kAccountSwitchingPromoState);
}

// static
void AccountSwitchingManager::RecordPromoShown(PrefService& prefs) {
  ScopedDictPrefUpdate update(prefs, prefs::kAccountSwitchingPromoState);
  const int new_shown_count = base::ClampAdd(
      std::max(0, update->FindInt(kGlobalShownCountKey).value_or(0)), 1);
  update->Set(kGlobalShownCountKey, new_shown_count);
  RecordAccountSwitchingPromoShownCount(new_shown_count);
}

AccountSwitchingManager::AccountSwitchingManager(
    PrefService* prefs,
    const PrefService* local_state,
    SigninClient* signin_client,
    IdentityManager* identity_manager,
    AccountPreviewDataService* account_preview_data_service,
    syncer::SyncService* sync_service,
    AccountReconcilor* account_reconcilor,
    metrics::ProfileMetricsService* profile_metrics_service,
    ProfileBrowserCollection* browser_collection,
    Profile* profile)
    : prefs_(CHECK_DEREF(prefs)),
      local_state_(local_state),
      signin_client_(CHECK_DEREF(signin_client)),
      identity_manager_(CHECK_DEREF(identity_manager)),
      account_preview_data_service_(account_preview_data_service),
      sync_service_(sync_service),
      account_reconcilor_(CHECK_DEREF(account_reconcilor)),
      profile_metrics_service_(CHECK_DEREF(profile_metrics_service)),
      browser_collection_(browser_collection),
      profile_(profile) {
  CHECK(IsFeatureEnabled());
  if (!browser_collection_) {
    return;
  }
  identity_manager_observation_.Observe(&identity_manager_.get());
  ValidateOrClearSwitchBackWindow();
  MaybeEvaluateStartupEligibility();
}

AccountSwitchingManager::~AccountSwitchingManager() = default;

void AccountSwitchingManager::Shutdown() {
  // Record the terminal promo result without writing throttling prefs, since
  // `weak_ptr_factory_.InvalidateWeakPtrs()` below suppresses `OnPromoResult()`
  // when `close_promo_bubble_` closes an open bubble.
  if (startup_delay_timer_.IsRunning() ||
      preview_data_fetch_timeout_timer_.IsRunning()) {
    RecordAccountSwitchingPromoResult(
        AccountSwitchingPromoResult::kNotDisplayedShutdown);
  } else if (active_promo_.has_value()) {
    RecordAccountSwitchingPromoResult(AccountSwitchingPromoResult::kIgnored);
  }
  if (std::exchange(has_pending_in_profile_confirmation_bubble_, false)) {
    RecordAccountSwitchingConfirmationBubbleEvent(
        AccountSwitchingConfirmationBubbleEvent::kNotDisplayed);
  }
  // Intentionally do not record `SwitchSucceeded(false)` for an in-flight
  // `active_switch_` here: in-profile switches complete synchronously, and in
  // the new-profile arm `AccountSwitchingProfileCreationFlow` stops observing
  // the source profile once the new profile is created (while still waiting for
  // its FRE), so `Shutdown()` cannot tell whether profile creation already
  // succeeded.
  weak_ptr_factory_.InvalidateWeakPtrs();
  identity_manager_observation_.Reset();
  is_waiting_for_startup_candidate_ = false;
  CancelPendingPromoFetch();
  startup_delay_timer_.Stop();
  sync_service_ = nullptr;
  browser_collection_ = nullptr;
  profile_ = nullptr;
  active_promo_.reset();
  active_switch_.reset();
  close_promo_bubble_.RunAndReset();
}

std::optional<AccountInfo>
AccountSwitchingManager::GetSwitchBackTargetAccount() {
  if (switches::IsAccountPreviewSwitchingAccountNewProfileArm() ||
      active_switch_.has_value() || is_switching_back_ ||
      !identity_manager_->AreRefreshTokensLoaded()) {
    return std::nullopt;
  }

  ValidateOrClearSwitchBackWindow();
  std::optional<SwitchBackWindow> window = FindSwitchBackWindow();
  if (!window.has_value() ||
      signin_util::IsSigninPending(&identity_manager_.get()) ||
      (sync_service_ && sync_service_->GetUserActionableError() !=
                            syncer::SyncService::UserActionableError::kNone)) {
    return std::nullopt;
  }

  AccountInfo target_account =
      identity_manager_->FindExtendedAccountInfoByGaiaId(
          window->pair.target_gaia_id);
  if (target_account.IsChildAccount() == Tribool::kTrue ||
      signin_util::CanSwitchPrimaryAccountWithinProfile(
          &prefs_.get(), local_state_, &signin_client_.get(),
          &identity_manager_.get(), target_account.GetAccountId()) !=
          signin_util::SwitchPrimaryAccountWithinProfileResult::kSuccess) {
    return std::nullopt;
  }

  return target_account;
}

bool AccountSwitchingManager::SwitchBackAccount() {
  std::optional<AccountInfo> target_account = GetSwitchBackTargetAccount();
  if (!target_account.has_value()) {
    RecordAccountSwitchingSwitchBackEvent(
        AccountSwitchingSwitchBackEvent::kSwitchFailed);
    return false;
  }

  const GaiaId current_primary_gaia_id =
      identity_manager_->GetPrimaryAccountInfo(ConsentLevel::kSignin).gaia;
  const GaiaId target_gaia_id = target_account->GetGaiaId();

  bool success = false;
  {
    base::AutoReset<bool> switching_back(&is_switching_back_, true);
    success =
        signin_util::SwitchPrimaryAccountWithinProfile(
            &prefs_.get(), local_state_, &signin_client_.get(),
            &identity_manager_.get(), &account_reconcilor_.get(),
            &profile_metrics_service_.get(), target_account->GetAccountId(),
            signin_metrics::AccessPoint::kProfileMenuSwitchAccount) ==
        signin_util::SwitchPrimaryAccountWithinProfileResult::kSuccess;
  }

  if (success) {
    const int switch_back_count =
        SigninPrefs(*prefs_).IncrementAccountSwitchingSwitchBackCount(
            current_primary_gaia_id, target_gaia_id);
    RecordAccountSwitchingSwitchBackEvent(
        AccountSwitchingSwitchBackEvent::kSwitchSucceeded);
    RecordAccountSwitchingSwitchBackCount(switch_back_count);
  } else {
    RecordAccountSwitchingSwitchBackEvent(
        AccountSwitchingSwitchBackEvent::kSwitchFailed);
  }

  // Re-validate immediately after toggling (e.g. if `SetPrimaryAccount` failed
  // after clearing the previous primary account, or if the switch-back limit
  // has now been reached).
  ValidateOrClearSwitchBackWindow();
  return success;
}

void AccountSwitchingManager::OnPrimaryAccountChanged(
    const PrimaryAccountChangeEvent& event) {
  if (event.GetEventTypeFor(ConsentLevel::kSync) ==
      PrimaryAccountChangeEvent::Type::kSet) {
    ClearSwitchBackWindow();
  }
  switch (event.GetEventTypeFor(ConsentLevel::kSignin)) {
    case PrimaryAccountChangeEvent::Type::kNone:
      return;
    case PrimaryAccountChangeEvent::Type::kCleared:
      if (!is_switching_back_) {
        ClearSwitchBackWindow();
      }
      return;
    case PrimaryAccountChangeEvent::Type::kSet:
      OnAccountSwitchingPrimaryAccountSet(
          *prefs_, event.GetCurrentState().primary_account.gaia,
          event.GetSetPrimaryAccountAccessPoint());
      if (!is_switching_back_) {
        ValidateOrClearSwitchBackWindow();
      }
      return;
  }
}

void AccountSwitchingManager::OnRefreshTokensLoaded() {
  if (is_switching_back_) {
    return;
  }
  ValidateOrClearSwitchBackWindow();
  MaybeEvaluateStartupEligibility();
}

void AccountSwitchingManager::OnRefreshTokenRemovedForAccount(
    const CoreAccountId& account_id) {
  if (is_switching_back_) {
    return;
  }
  ValidateOrClearSwitchBackWindow();
}

void AccountSwitchingManager::OnExtendedAccountInfoRemoved(
    const AccountInfo& info) {
  if (is_switching_back_) {
    return;
  }
  ValidateOrClearSwitchBackWindow();
}

bool AccountSwitchingManager::CanShowPromoForTesting() const {
  return GetEligiblePromoPair().has_value();
}

void AccountSwitchingManager::TriggerStartupEvaluationForTesting() {
  has_evaluated_startup_ = true;
  is_waiting_for_startup_candidate_ = false;
  startup_delay_timer_.Stop();
  if (!GetEligiblePromoPair().has_value()) {
    return;
  }
  TryShowStartupPromo();
}

void AccountSwitchingManager::OnPromoResult(
    base::WeakPtr<BrowserWindowInterface> promo_browser,
    AccountSwitchingPromoResult result) {
  CHECK(active_promo_.has_value());
  AccountPair promo = std::move(*active_promo_);
  active_promo_.reset();
  close_promo_bubble_.ReplaceClosure(base::NullCallback());

  RecordAccountSwitchingPromoResult(result);
  const int shown_count = prefs_->GetDict(prefs::kAccountSwitchingPromoState)
                              .FindInt(kGlobalShownCountKey)
                              .value_or(0);
  switch (result) {
    case AccountSwitchingPromoResult::kAccepted:
      RecordAccountSwitchingPromoActionAtShownCount(result, shown_count);
      StartSwitching(std::move(promo), std::move(promo_browser));
      break;
    case AccountSwitchingPromoResult::kDeclined:
      RecordAccountSwitchingPromoActionAtShownCount(result, shown_count);
      RecordPromoExplicitlyDismissed(promo);
      break;
    case AccountSwitchingPromoResult::kDismissed:
      RecordAccountSwitchingPromoActionAtShownCount(result, shown_count);
      RecordPromoIgnored();
      break;
    case AccountSwitchingPromoResult::kIgnored:
      RecordPromoIgnored();
      break;
    case AccountSwitchingPromoResult::kNotDisplayedOther:
    case AccountSwitchingPromoResult::kNotDisplayedNoAvatarButton:
      break;
    case AccountSwitchingPromoResult::kNotDisplayedNoBrowserWindow:
    case AccountSwitchingPromoResult::kNotDisplayedCompetingUi:
    case AccountSwitchingPromoResult::kNotDisplayedPreviewDataFetchFailed:
    case AccountSwitchingPromoResult::kNotDisplayedPreviewDataFetchTimeout:
    case AccountSwitchingPromoResult::kNotDisplayedEligibilityChanged:
    case AccountSwitchingPromoResult::kNotDisplayedShutdown:
      // Recorded before showing the bubble; never returned by the UI.
      NOTREACHED();
  }
}

void AccountSwitchingManager::SetNewProfileCreationCallbackForTesting(
    NewProfileCreationCallback callback) {
  new_profile_creation_callback_for_testing_ = std::move(callback);
}

void AccountSwitchingManager::CompleteSwitchForTesting(bool success) {
  OnSwitchFinished(success);
}

bool AccountSwitchingManager::IsPromoFetchInProgressForTesting() const {
  return preview_data_fetch_timeout_timer_.IsRunning();
}

bool AccountSwitchingManager::IsPromoActiveForTesting() const {
  return active_promo_.has_value();
}

bool AccountSwitchingManager::IsSwitchInProgressForTesting() const {
  return active_switch_.has_value();
}

bool AccountSwitchingManager::IsSwitchBackWindowActiveForTesting() const {
  return IsSwitchBackWindowActive();
}

bool AccountSwitchingManager::HasCompletedStartupEvaluationForTesting() const {
  return (!identity_manager_observation_.IsObserving() ||
          has_evaluated_startup_) &&
         !is_waiting_for_startup_candidate_ &&
         !startup_delay_timer_.IsRunning() &&
         !preview_data_fetch_timeout_timer_.IsRunning();
}

std::optional<AccountSwitchingManager::AccountPair>
AccountSwitchingManager::GetEligiblePromoPair(
    bool check_promo_eligibility) const {
  if (EvaluatePromoPair(check_promo_eligibility) !=
      ShouldShowResult::kEligible) {
    return std::nullopt;
  }
  CHECK(account_preview_data_service_);
  const CoreAccountInfo primary_account =
      identity_manager_->GetPrimaryAccountInfo(ConsentLevel::kSignin);
  const std::optional<AccountPreviewDataService::AccountPreviewPreference>
      candidate =
          account_preview_data_service_->GetPreferredAccountForSwitching();
  CHECK(!primary_account.gaia.empty());
  CHECK(candidate.has_value());
  return AccountPair{primary_account.gaia, candidate->gaia_id};
}

AccountSwitchingPromoShouldShowResult
AccountSwitchingManager::EvaluatePromoPair(bool check_promo_eligibility) const {
  CHECK(identity_manager_->AreRefreshTokensLoaded());
  if (check_promo_eligibility) {
    if (const ShouldShowResult result = EvaluatePreliminaryPromoChecks();
        result != ShouldShowResult::kEligible) {
      return result;
    }
  } else {
    if (const ShouldShowResult result =
            EvaluateProfileEligibilityForSwitching();
        result != ShouldShowResult::kEligible) {
      return result;
    }
    if (const ShouldShowResult result = EvaluatePrimaryAccount();
        result != ShouldShowResult::kEligible) {
      return result;
    }
  }

  if (!account_preview_data_service_) {
    return ShouldShowResult::kNoSwitchingCandidate;
  }
  const std::optional<AccountPreviewDataService::AccountPreviewPreference>
      candidate =
          account_preview_data_service_->GetPreferredAccountForSwitching();
  if (!candidate.has_value()) {
    return ShouldShowResult::kNoSwitchingCandidate;
  }
  const CoreAccountInfo primary_account =
      identity_manager_->GetPrimaryAccountInfo(ConsentLevel::kSignin);
  if (candidate->gaia_id == primary_account.gaia) {
    return ShouldShowResult::kNoSwitchingCandidate;
  }

  if (const ShouldShowResult result =
          EvaluateAccountForSwitching(candidate->gaia_id);
      result != ShouldShowResult::kEligible) {
    return result;
  }

  if (switches::kAccountPreviewSwitchingAccountDesktopArm.Get() ==
      switches::AccountPreviewSwitchingAccountDesktopArm::kInProfileSwitch) {
    const AccountInfo target_account =
        identity_manager_->FindExtendedAccountInfoByGaiaId(candidate->gaia_id);
    const signin_util::SwitchPrimaryAccountWithinProfileResult switch_result =
        signin_util::CanSwitchPrimaryAccountWithinProfile(
            &prefs_.get(), local_state_, &signin_client_.get(),
            &identity_manager_.get(), target_account.GetAccountId());
    if (switch_result !=
        signin_util::SwitchPrimaryAccountWithinProfileResult::kSuccess) {
      return ToShouldShowResult(switch_result);
    }
  }

  if (check_promo_eligibility) {
    return EvaluatePromoForPair({primary_account.gaia, candidate->gaia_id});
  }
  return ShouldShowResult::kEligible;
}

AccountSwitchingPromoShouldShowResult
AccountSwitchingManager::EvaluatePrimaryAccount() const {
  const CoreAccountInfo primary_account =
      identity_manager_->GetPrimaryAccountInfo(ConsentLevel::kSignin);
  if (primary_account.IsEmpty() || primary_account.gaia.empty()) {
    return ShouldShowResult::kNoPrimaryAccount;
  }
  if (identity_manager_->HasPrimaryAccount(ConsentLevel::kSync)) {
    return ShouldShowResult::kPrimaryAccountHasSyncConsent;
  }

  switch (EvaluateAccountEligibility(
      identity_manager_->FindExtendedAccountInfo(primary_account))) {
    case AccountEligibility::kEligible:
      break;
    case AccountEligibility::kAuthError:
      return ShouldShowResult::kPrimaryAccountAuthError;
    case AccountEligibility::kIneligible:
      return ShouldShowResult::kPrimaryAccountIneligible;
  }

  // Check `SyncService` after `EvaluateAccountEligibility()` so persistent
  // refresh-token auth errors (which `SyncService` also surfaces as
  // `kSignInNeedsUpdate`) and ineligible accounts are not masked as
  // `kPrimaryAccountSyncError`.
  if (sync_service_ && sync_service_->GetUserActionableError() !=
                           syncer::SyncService::UserActionableError::kNone) {
    return ShouldShowResult::kPrimaryAccountSyncError;
  }

  return ShouldShowResult::kEligible;
}

AccountSwitchingPromoShouldShowResult
AccountSwitchingManager::EvaluateAccountForSwitching(
    const GaiaId& candidate_gaia_id) const {
  if (candidate_gaia_id.empty()) {
    return ShouldShowResult::kNoSwitchingCandidate;
  }

  switch (EvaluateAccountEligibility(
      identity_manager_->FindExtendedAccountInfoByGaiaId(candidate_gaia_id))) {
    case AccountEligibility::kEligible:
      break;
    case AccountEligibility::kAuthError:
      return ShouldShowResult::kCandidateAccountAuthError;
    case AccountEligibility::kIneligible:
      return ShouldShowResult::kCandidateAccountIneligible;
  }

  if (signin_client_->IsAccountSignedInOnOtherProfile(candidate_gaia_id)) {
    return ShouldShowResult::kCandidateSignedInOnOtherProfile;
  }

  return ShouldShowResult::kEligible;
}

AccountSwitchingManager::AccountEligibility
AccountSwitchingManager::EvaluateAccountEligibility(
    const AccountInfo& account_info) const {
  if (account_info.IsEmpty() || account_info.GetEmail().empty() ||
      !signin::IsUsernameAllowedByPatternFromPrefs(local_state_,
                                                   account_info.GetEmail()) ||
      !identity_manager_->HasAccountWithRefreshToken(
          account_info.GetAccountId()) ||
      account_info.IsManaged() == Tribool::kTrue ||
      account_info.IsMemberOfFlexOrg() ||
      account_info.IsChildAccount() == Tribool::kTrue) {
    return AccountEligibility::kIneligible;
  }
  if (identity_manager_->HasAccountWithRefreshTokenInPersistentErrorState(
          account_info.GetAccountId())) {
    return AccountEligibility::kAuthError;
  }
  // Keep the unverified-domain heuristic after the persistent auth error check
  // so accounts whose management status is still unknown during an auth error
  // are reported as `kAuthError` rather than definitively ineligible.
  if (account_info.IsManaged() == Tribool::kUnknown &&
      AccountManagedStatusFinder::MayBeEnterpriseUserBasedOnEmail(
          account_info.GetEmail())) {
    return AccountEligibility::kIneligible;
  }
  return AccountEligibility::kEligible;
}

AccountSwitchingPromoShouldShowResult
AccountSwitchingManager::EvaluatePreliminaryPromoChecks() const {
  CHECK(identity_manager_->AreRefreshTokensLoaded());
  if (active_promo_.has_value() ||
      preview_data_fetch_timeout_timer_.IsRunning()) {
    return ShouldShowResult::kPromoOrSwitchInProgress;
  }

  if (const ShouldShowResult result = EvaluateProfileEligibilityForSwitching();
      result != ShouldShowResult::kEligible) {
    return result;
  }

  if (const ShouldShowResult result = EvaluatePrimaryAccount();
      result != ShouldShowResult::kEligible) {
    return result;
  }

  if (switches::kEnableAccountPreviewSwitchingAccountSkipCooldown.Get()) {
    return ShouldShowResult::kEligible;
  }

  const base::Time now = base::Time::Now();
  const SigninPrefs signin_prefs(*prefs_);

  // 28-day primary-account sign-in/switch grace period.
  const GaiaId primary_gaia =
      identity_manager_->GetPrimaryAccountInfo(ConsentLevel::kSignin).gaia;
  std::optional<base::Time> last_signin_time =
      signin_prefs.GetChromeLastSigninTime(primary_gaia);
  if (!last_signin_time.has_value() || last_signin_time->is_null() ||
      now - *last_signin_time < kPrimaryAccountSigninGracePeriod) {
    return ShouldShowResult::kPrimaryAccountSigninGracePeriod;
  }

  const base::DictValue& state_dict =
      prefs_->GetDict(prefs::kAccountSwitchingPromoState);

  // Global ignore cap (5) and 7-day ignore cooldown.
  if (state_dict.FindInt(kGlobalIgnoreCountKey).value_or(0) >=
      kMaxGlobalIgnores) {
    return ShouldShowResult::kGlobalIgnoreCapReached;
  }
  if (IsCooldownActive(state_dict, kLastIgnoredTimeKey, now,
                       kGlobalIgnoreCooldown)) {
    return ShouldShowResult::kGlobalIgnoreCooldown;
  }

  // Global 28-day cooldown after an explicit dismissal ("Not now").
  if (IsCooldownActive(state_dict, kLastExplicitDismissalTimeKey, now,
                       kGlobalExplicitDismissalCooldown)) {
    return ShouldShowResult::kGlobalExplicitDismissalCooldown;
  }

  // Global 7-day cooldown after completing a switch.
  if (IsCooldownActive(state_dict, kLastSwitchTimeKey, now,
                       kPostSwitchCooldown)) {
    return ShouldShowResult::kPostSwitchCooldown;
  }

  return ShouldShowResult::kEligible;
}

AccountSwitchingPromoShouldShowResult
AccountSwitchingManager::EvaluatePromoForPair(const AccountPair& pair) const {
  if (switches::kEnableAccountPreviewSwitchingAccountSkipCooldown.Get()) {
    return ShouldShowResult::kEligible;
  }

  // Bi-directional per-pair suppression rules in `SigninPrefs`.
  const SigninPrefs signin_prefs(*prefs_);
  if (signin_prefs.IsAccountSwitchingPromoSuppressedBySwitch(
          pair.primary_gaia_id, pair.target_gaia_id)) {
    return ShouldShowResult::kPairSuppressedBySwitch;
  }
  if (signin_prefs.GetAccountSwitchingPromoExplicitDismissalCount(
          pair.primary_gaia_id, pair.target_gaia_id) >=
      kMaxPairExplicitDismissals) {
    return ShouldShowResult::kPairExplicitDismissalCapReached;
  }

  return ShouldShowResult::kEligible;
}

void AccountSwitchingManager::RecordPromoIgnored() {
  ScopedDictPrefUpdate update(*prefs_, prefs::kAccountSwitchingPromoState);
  int new_ignore_count =
      base::ClampAdd(update->FindInt(kGlobalIgnoreCountKey).value_or(0), 1);
  update->Set(kGlobalIgnoreCountKey, new_ignore_count);
  update->Set(kLastIgnoredTimeKey, base::TimeToValue(base::Time::Now()));
}

void AccountSwitchingManager::RecordPromoExplicitlyDismissed(
    const AccountPair& pair) {
  ScopedDictPrefUpdate update(*prefs_, prefs::kAccountSwitchingPromoState);
  update->Set(kLastExplicitDismissalTimeKey,
              base::TimeToValue(base::Time::Now()));

  SigninPrefs(*prefs_).IncrementAccountSwitchingPromoExplicitDismissalCount(
      pair.primary_gaia_id, pair.target_gaia_id);
}

AccountSwitchingPromoShouldShowResult
AccountSwitchingManager::EvaluateProfileEligibilityForSwitching() const {
  if (!prefs_->GetBoolean(prefs::kSigninAllowed)) {
    return ShouldShowResult::kSigninDisallowed;
  }
  if (!signin_client_->AreSigninCookiesAllowed()) {
    return ShouldShowResult::kSigninCookiesDisallowed;
  }
  switch (switches::kAccountPreviewSwitchingAccountDesktopArm.Get()) {
    case switches::AccountPreviewSwitchingAccountDesktopArm::kInProfileSwitch:
      if (!signin_client_->IsClearPrimaryAccountAllowed()) {
        return ShouldShowResult::kSignoutDisallowed;
      }
      if (signin_util::IsForceSigninEnabled()) {
        return ShouldShowResult::kForceSigninEnabled;
      }
      break;
    case switches::AccountPreviewSwitchingAccountDesktopArm::kNewProfile:
      if (!local_state_ ||
          !local_state_->GetBoolean(prefs::kBrowserAddPersonEnabled)) {
        return ShouldShowResult::kProfileCreationDisallowed;
      }
      break;
  }
  if (active_switch_.has_value()) {
    return ShouldShowResult::kPromoOrSwitchInProgress;
  }
  if (IsSwitchBackWindowActive()) {
    return ShouldShowResult::kSwitchBackWindowActive;
  }
  return ShouldShowResult::kEligible;
}

std::optional<AccountSwitchingManager::SwitchBackWindow>
AccountSwitchingManager::FindSwitchBackWindow() const {
  if (!identity_manager_->AreRefreshTokensLoaded() ||
      identity_manager_->HasPrimaryAccount(ConsentLevel::kSync)) {
    return std::nullopt;
  }
  const CoreAccountInfo primary_account =
      identity_manager_->GetPrimaryAccountInfo(ConsentLevel::kSignin);
  if (primary_account.IsEmpty() || primary_account.gaia.empty()) {
    return std::nullopt;
  }

  const SigninPrefs signin_prefs(*prefs_);
  std::optional<SwitchBackWindow> match;
  for (const CoreAccountInfo& account :
       identity_manager_->GetAccountsWithRefreshTokens()) {
    if (account.gaia.empty() || account.gaia == primary_account.gaia) {
      continue;
    }
    std::optional<base::Time> start_time =
        signin_prefs.GetAccountSwitchingSwitchBackWindowStartTime(
            primary_account.gaia, account.gaia);
    if (!start_time.has_value()) {
      continue;
    }
    if (match.has_value()) {
      // At most one switch-back window should exist per profile; fail closed
      // on duplicate entries.
      return std::nullopt;
    }
    match = SwitchBackWindow{
        .pair = {.primary_gaia_id = primary_account.gaia,
                 .target_gaia_id = account.gaia},
        .start_time = *start_time,
        .switch_back_count = signin_prefs.GetAccountSwitchingSwitchBackCount(
            primary_account.gaia, account.gaia),
    };
  }
  return match;
}

bool AccountSwitchingManager::IsSwitchBackWindowActive() const {
  const std::optional<int> max_switch_backs = GetMaxSwitchBackCount();
  if (max_switch_backs.has_value() && *max_switch_backs <= 0) {
    return false;
  }
  std::optional<SwitchBackWindow> window = FindSwitchBackWindow();
  return window.has_value() && window->switch_back_count >= 0 &&
         (!max_switch_backs.has_value() ||
          window->switch_back_count < *max_switch_backs) &&
         IsTimeWithinDuration(window->start_time, base::Time::Now(),
                              kSwitchBackWindowDuration) &&
         !signin_client_->IsAccountSignedInOnOtherProfile(
             window->pair.primary_gaia_id) &&
         !signin_client_->IsAccountSignedInOnOtherProfile(
             window->pair.target_gaia_id);
}

void AccountSwitchingManager::ActivateSwitchBackWindow(const AccountPair& pair,
                                                       base::Time start_time) {
  CHECK(!pair.primary_gaia_id.empty());
  CHECK(!pair.target_gaia_id.empty());
  CHECK_NE(pair.primary_gaia_id, pair.target_gaia_id);

  SigninPrefs signin_prefs(*prefs_);
  signin_prefs.ClearAllAccountSwitchingSwitchBackWindows();
  const std::optional<int> max_switch_backs = GetMaxSwitchBackCount();
  if (max_switch_backs.has_value() && *max_switch_backs <= 0) {
    return;
  }
  signin_prefs.SetAccountSwitchingSwitchBackWindowStartTime(
      pair.primary_gaia_id, pair.target_gaia_id, start_time);
}

void AccountSwitchingManager::ValidateOrClearSwitchBackWindow() {
  // Expiration and other-profile sign-in are intentionally checked only on
  // startup / `OnRefreshTokensLoaded()` and on demand (no background session
  // timer or `ProfileAttributesStorage` observer), so a window that expires or
  // is invalidated by another profile mid-session may remain stored until the
  // next validation or session restart.
  if (identity_manager_->HasPrimaryAccount(ConsentLevel::kSync)) {
    ClearSwitchBackWindow();
    return;
  }
  const CoreAccountInfo primary_account =
      identity_manager_->GetPrimaryAccountInfo(ConsentLevel::kSignin);
  if (primary_account.IsEmpty() || primary_account.gaia.empty()) {
    ClearSwitchBackWindow();
    return;
  }
  if (!identity_manager_->AreRefreshTokensLoaded()) {
    return;
  }
  if (!IsSwitchBackWindowActive()) {
    ClearSwitchBackWindow();
  }
}

void AccountSwitchingManager::ClearSwitchBackWindow() {
  SigninPrefs(*prefs_).ClearAllAccountSwitchingSwitchBackWindows();
}

bool AccountSwitchingManager::StartSwitching(
    AccountPair pair,
    base::WeakPtr<BrowserWindowInterface> promo_browser) {
  std::optional<AccountPair> eligible_pair =
      GetEligiblePromoPair(/*check_promo_eligibility=*/false);
  if (!eligible_pair.has_value() || *eligible_pair != pair) {
    RecordAccountSwitchingPromoSwitchSucceeded(false);
    return false;
  }

  active_switch_ = std::move(pair);

  const CoreAccountId target_account_id =
      identity_manager_
          ->FindExtendedAccountInfoByGaiaId(active_switch_->target_gaia_id)
          .GetAccountId();

  switch (switches::kAccountPreviewSwitchingAccountDesktopArm.Get()) {
    case switches::AccountPreviewSwitchingAccountDesktopArm::kInProfileSwitch: {
      const bool success =
          signin_util::SwitchPrimaryAccountWithinProfile(
              &prefs_.get(), local_state_, &signin_client_.get(),
              &identity_manager_.get(), &account_reconcilor_.get(),
              &profile_metrics_service_.get(), target_account_id,
              signin_metrics::AccessPoint::kAccountSwitchingPromo) ==
          signin_util::SwitchPrimaryAccountWithinProfileResult::kSuccess;
      const GaiaId source_gaia_id = active_switch_->primary_gaia_id;
      const GaiaId target_gaia_id = active_switch_->target_gaia_id;
      if (success) {
        const base::Time now = base::Time::Now();
        MarkInProfileAccountSwitch(*prefs_, source_gaia_id, target_gaia_id,
                                   now);
        ActivateSwitchBackWindow(*active_switch_, now);
      }
      OnSwitchFinished(success);
      if (success) {
        // Post so the accepting prompt bubble finishes its synchronous close
        // before the confirmation bubble replaces it in `SigninViewController`.
        has_pending_in_profile_confirmation_bubble_ = true;
        base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE,
            base::BindOnce(
                &AccountSwitchingManager::ShowInProfileConfirmationBubble,
                weak_ptr_factory_.GetWeakPtr(), std::move(promo_browser),
                source_gaia_id, target_gaia_id));
      }
      return success;
    }
    case switches::AccountPreviewSwitchingAccountDesktopArm::kNewProfile: {
      if (!new_profile_creation_callback_for_testing_ && !profile_) {
        OnSwitchFinished(/*success=*/false);
        return false;
      }
      CHECK(!target_account_id.empty());
      AccountSwitchingProfileCreationCallback completion_callback =
          base::BindOnce(&AccountSwitchingManager::OnNewProfileCreated,
                         weak_ptr_factory_.GetWeakPtr());
      if (new_profile_creation_callback_for_testing_) {
        new_profile_creation_callback_for_testing_.Run(
            target_account_id, std::move(completion_callback));
      } else {
        StartAccountSwitchingProfileCreation(profile_, target_account_id,
                                             std::move(completion_callback));
      }
      return true;
    }
  }
}

void AccountSwitchingManager::OnNewProfileCreated(
    AccountSwitchingProfileCreationResult result) {
  CHECK(active_switch_.has_value());
  const GaiaId source_gaia_id = active_switch_->primary_gaia_id;
  const GaiaId target_gaia_id = active_switch_->target_gaia_id;
  // Count the switch as completed once the new profile was created (even if
  // `result.new_browser` is null, e.g. window closed mid-FRE) so cooldown and
  // pair suppression still apply.
  if (result.new_profile && result.new_profile->GetPrefs()) {
    MarkNewProfileAccountSwitch(*prefs_, *result.new_profile->GetPrefs(),
                                source_gaia_id, target_gaia_id,
                                base::Time::Now());
  }
  OnSwitchFinished(static_cast<bool>(result.new_profile));

  if (!result.new_profile) {
    // `OnSwitchFinished(false)` above already recorded the failure in
    // `Signin.AccountSwitchingPromo.SwitchSucceeded`; confirmation bubble
    // `kNotDisplayed` is only recorded for completed switches.
    return;
  }
  if (!result.new_browser ||
      !IsEligibleConfirmationBrowserWindow(result.new_browser.get())) {
    RecordAccountSwitchingConfirmationBubbleEvent(
        AccountSwitchingConfirmationBubbleEvent::kNotDisplayed);
    return;
  }
  IdentityManager* new_identity_manager =
      IdentityManagerFactory::GetForProfile(result.new_profile.get());
  if (!new_identity_manager ||
      new_identity_manager->GetPrimaryAccountInfo(ConsentLevel::kSignin).gaia !=
          target_gaia_id) {
    RecordAccountSwitchingConfirmationBubbleEvent(
        AccountSwitchingConfirmationBubbleEvent::kNotDisplayed);
    return;
  }
  ShowConfirmationBubble(result.new_browser.get(), source_gaia_id);
}

void AccountSwitchingManager::ShowInProfileConfirmationBubble(
    base::WeakPtr<BrowserWindowInterface> preferred_browser,
    const GaiaId& source_gaia_id,
    const GaiaId& expected_gaia_id) {
  has_pending_in_profile_confirmation_bubble_ = false;
  if (identity_manager_->GetPrimaryAccountInfo(ConsentLevel::kSignin).gaia !=
      expected_gaia_id) {
    RecordAccountSwitchingConfirmationBubbleEvent(
        AccountSwitchingConfirmationBubbleEvent::kNotDisplayed);
    return;
  }
  BrowserWindowInterface* target_browser =
      IsEligibleConfirmationBrowserWindow(preferred_browser.get())
          ? preferred_browser.get()
          : FindEligibleConfirmationBrowserWindow(browser_collection_);
  if (!target_browser) {
    RecordAccountSwitchingConfirmationBubbleEvent(
        AccountSwitchingConfirmationBubbleEvent::kNotDisplayed);
    return;
  }
  ShowConfirmationBubble(target_browser, source_gaia_id);
}

void AccountSwitchingManager::ShowConfirmationBubble(
    BrowserWindowInterface* browser_window,
    const GaiaId& source_gaia_id) {
  CHECK(browser_window);
  if (g_show_confirmation_bubble_callback_for_testing) {
    g_show_confirmation_bubble_callback_for_testing->Run(browser_window);
    return;
  }
  if (SigninViewController* controller =
          SigninViewController::From(browser_window)) {
    controller->ShowAccountSwitchingConfirmationBubble(
        identity_manager_->FindExtendedAccountInfoByGaiaId(source_gaia_id));
  }
}

void AccountSwitchingManager::OnSwitchFinished(bool success) {
  CHECK(active_switch_.has_value());
  AccountPair completed_switch = std::move(*active_switch_);
  active_switch_.reset();
  RecordAccountSwitchingPromoSwitchSucceeded(success);

  if (!success) {
    return;
  }

  {
    ScopedDictPrefUpdate update(*prefs_, prefs::kAccountSwitchingPromoState);
    update->Set(kLastSwitchTimeKey, base::TimeToValue(base::Time::Now()));
  }

  // Record switch-based pair suppression bi-directionally in `SigninPrefs`
  // so accepting a switch for `A -> B` prevents promoting either direction
  // while both accounts remain in the profile.
  SigninPrefs(*prefs_).SetAccountSwitchingPromoSuppressedBySwitch(
      completed_switch.primary_gaia_id, completed_switch.target_gaia_id);
}

void AccountSwitchingManager::MaybeEvaluateStartupEligibility() {
  if (has_evaluated_startup_ || !identity_manager_->AreRefreshTokensLoaded()) {
    return;
  }
  has_evaluated_startup_ = true;
  if (!account_preview_data_service_) {
    return;
  }
  const ShouldShowResult preliminary_result = EvaluatePreliminaryPromoChecks();
  if (preliminary_result != ShouldShowResult::kEligible) {
    RecordAccountSwitchingPromoShouldShowResult(preliminary_result);
    return;
  }

  // Wait for any in-flight `AccountPreviewDataService` batch refresh (such as
  // a cold-startup periodic refresh that clears the stored switching candidate
  // while fetching) before evaluating the switching candidate and starting the
  // remaining startup delay.
  is_waiting_for_startup_candidate_ = true;
  account_preview_data_service_->GetPreferredAccountForSwitchingWhenReady(
      base::BindOnce(&AccountSwitchingManager::OnStartupSwitchingCandidateReady,
                     weak_ptr_factory_.GetWeakPtr(), base::TimeTicks::Now()),
      kStartupSwitchingCandidateTimeout);
}

void AccountSwitchingManager::OnStartupSwitchingCandidateReady(
    base::TimeTicks evaluation_start_time,
    std::optional<AccountPreviewDataService::AccountPreviewPreference>
        candidate) {
  if (!is_waiting_for_startup_candidate_) {
    return;
  }
  is_waiting_for_startup_candidate_ = false;

  if (!candidate.has_value()) {
    // Re-check preliminary prerequisites (matching `EvaluatePromoPair()` below)
    // so eligibility lost while waiting on `AccountPreviewDataService` is not
    // attributed to `kNoSwitchingCandidate`.
    const ShouldShowResult preliminary_result =
        EvaluatePreliminaryPromoChecks();
    RecordAccountSwitchingPromoShouldShowResult(
        preliminary_result == ShouldShowResult::kEligible
            ? ShouldShowResult::kNoSwitchingCandidate
            : preliminary_result);
    return;
  }

  const ShouldShowResult result =
      EvaluatePromoPair(/*check_promo_eligibility=*/true);
  RecordAccountSwitchingPromoShouldShowResult(result);
  if (result != ShouldShowResult::kEligible) {
    return;
  }

  // Wait only the remaining portion of the startup delay (used to avoid
  // overlapping the startup avatar greeting), or attempt to show immediately if
  // the delay already elapsed while waiting for the candidate.
  const base::TimeDelta elapsed =
      base::TimeTicks::Now() - evaluation_start_time;
  const base::TimeDelta remaining_delay = GetStartupEvaluationDelay() - elapsed;
  if (!remaining_delay.is_positive()) {
    TryShowStartupPromo();
    return;
  }

  // Warm `AccountPreviewDataService`'s in-memory cache for the target account
  // while waiting for the remaining startup avatar greeting delay so
  // `FetchPreviewDataForPromo()` can read it without extra latency once the
  // delay elapses.
  CHECK(account_preview_data_service_);
  const std::optional<AccountPreviewDataService::AccountPreviewPreference>
      target_preference =
          account_preview_data_service_->GetPreferredAccountForSwitching();
  CHECK(target_preference.has_value());
  account_preview_data_service_->GetPreviewDataForAccount(
      target_preference->gaia_id, base::DoNothing());

  // Wait for the remaining startup avatar greeting delay to finish before
  // checking for an eligible browser window and competing UI.
  startup_delay_timer_.Start(
      FROM_HERE, remaining_delay,
      base::BindOnce(&AccountSwitchingManager::TryShowStartupPromo,
                     base::Unretained(this)));
}

void AccountSwitchingManager::TryShowStartupPromo() {
  std::optional<AccountPair> promo_pair = GetEligiblePromoPair();
  if (!promo_pair.has_value()) {
    RecordAccountSwitchingPromoResult(
        AccountSwitchingPromoResult::kNotDisplayedEligibilityChanged);
    return;
  }

  const BrowserWindowLookupResult lookup =
      FindEligibleBrowserWindow(browser_collection_);
  if (!lookup.browser) {
    RecordAccountSwitchingPromoResult(
        lookup.blocked_by_competing_ui
            ? AccountSwitchingPromoResult::kNotDisplayedCompetingUi
            : AccountSwitchingPromoResult::kNotDisplayedNoBrowserWindow);
    return;
  }

  FetchPreviewDataForPromo(lookup.browser, *promo_pair);
}

void AccountSwitchingManager::FetchPreviewDataForPromo(
    BrowserWindowInterface* browser_window,
    const AccountPair& promo_pair) {
  CHECK(browser_window);
  CHECK(account_preview_data_service_);
  CHECK(!preview_data_fetch_timeout_timer_.IsRunning());
  CHECK(!pending_promo_bubble_data_);

  std::optional<AccountPreviewDataService::AccountPreviewPreference>
      target_preference =
          account_preview_data_service_->GetPreferredAccountForSwitching();
  CHECK(target_preference.has_value());
  CHECK_EQ(target_preference->gaia_id, promo_pair.target_gaia_id);
  CHECK_EQ(EvaluateAccountForSwitching(target_preference->gaia_id),
           ShouldShowResult::kEligible);

  const AccountInfo primary_account =
      identity_manager_->FindExtendedAccountInfoByGaiaId(
          promo_pair.primary_gaia_id);
  const AccountInfo target_account =
      identity_manager_->FindExtendedAccountInfoByGaiaId(
          promo_pair.target_gaia_id);
  CHECK(!primary_account.IsEmpty());
  CHECK(!target_account.IsEmpty());
  CHECK(!primary_account.GetEmail().empty());
  CHECK(!target_account.GetEmail().empty());

  pending_promo_bubble_data_ = std::make_unique<AccountSwitchingBubbleData>();
  pending_promo_bubble_data_->primary_account = primary_account;
  pending_promo_bubble_data_->target_account = target_account;
  pending_promo_bubble_data_->target_preference = std::move(*target_preference);

  preview_data_fetch_timeout_timer_.Start(
      FROM_HERE, kPreviewDataFetchTimeout,
      base::BindOnce(&AccountSwitchingManager::OnPreviewDataFetchTimeout,
                     base::Unretained(this)));

  account_preview_data_service_->GetPreviewDataForAccount(
      promo_pair.target_gaia_id,
      base::BindOnce(&AccountSwitchingManager::OnTargetPreviewDataFetched,
                     pending_fetch_weak_factory_.GetWeakPtr(),
                     browser_window->GetWeakPtr()));
}

void AccountSwitchingManager::OnTargetPreviewDataFetched(
    base::WeakPtr<BrowserWindowInterface> browser_window,
    std::optional<AccountPreviewData> data) {
  if (!data.has_value()) {
    CancelPendingPromoFetch();
    RecordAccountSwitchingPromoResult(
        AccountSwitchingPromoResult::kNotDisplayedPreviewDataFetchFailed);
    return;
  }

  CHECK(preview_data_fetch_timeout_timer_.IsRunning());
  CHECK(pending_promo_bubble_data_);
  std::unique_ptr<AccountSwitchingBubbleData> bubble_data =
      std::move(pending_promo_bubble_data_);
  CancelPendingPromoFetch();

  switch (GetBrowserWindowEligibility(browser_window.get())) {
    case BrowserWindowEligibility::kEligible:
      break;
    case BrowserWindowEligibility::kNoBrowserWindow:
      RecordAccountSwitchingPromoResult(
          AccountSwitchingPromoResult::kNotDisplayedNoBrowserWindow);
      return;
    case BrowserWindowEligibility::kCompetingUi:
      RecordAccountSwitchingPromoResult(
          AccountSwitchingPromoResult::kNotDisplayedCompetingUi);
      return;
  }

  const AccountPair expected_pair{bubble_data->primary_account.GetGaiaId(),
                                  bubble_data->target_account.GetGaiaId()};
  std::optional<AccountPair> current_pair = GetEligiblePromoPair();
  if (!current_pair.has_value() || *current_pair != expected_pair) {
    RecordAccountSwitchingPromoResult(
        AccountSwitchingPromoResult::kNotDisplayedEligibilityChanged);
    return;
  }

  bubble_data->target_counts = std::move(data->counts);

  active_promo_ = expected_pair;
  base::OnceCallback<void(AccountSwitchingPromoResult)> result_callback =
      base::BindOnce(&AccountSwitchingManager::OnPromoResult,
                     weak_ptr_factory_.GetWeakPtr(), browser_window);
  base::ScopedClosureRunner close_bubble =
      g_show_bubble_callback_for_testing
          ? g_show_bubble_callback_for_testing->Run(
                browser_window.get(), *bubble_data, std::move(result_callback))
          : SigninViewController::From(browser_window.get())
                ->ShowAccountSwitchingBubble(*bubble_data,
                                             std::move(result_callback));
  if (!active_promo_.has_value()) {
    // The promo resolved synchronously before returning (e.g.
    // `kNotDisplayedOther`).
    return;
  }
  close_promo_bubble_ = std::move(close_bubble);
}

void AccountSwitchingManager::OnPreviewDataFetchTimeout() {
  CancelPendingPromoFetch();
  RecordAccountSwitchingPromoResult(
      AccountSwitchingPromoResult::kNotDisplayedPreviewDataFetchTimeout);
}

void AccountSwitchingManager::CancelPendingPromoFetch() {
  preview_data_fetch_timeout_timer_.Stop();
  pending_fetch_weak_factory_.InvalidateWeakPtrs();
  pending_promo_bubble_data_.reset();
}

}  // namespace signin
