// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/signin/signin_ui_util.h"

#include <vector>

#include "base/auto_reset.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/user_metrics.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/sys_string_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/supports_user_data.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/feature_engagement/tracker_factory.h"
#include "chrome/browser/metrics/profile_metrics_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/signin/account_consistency_mode_manager.h"
#include "chrome/browser/signin/account_preview_data_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/signin_ui_delegate.h"
#include "chrome/browser/signin/signin_util.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/chrome_pages.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/signin/promos/signin_promo_tab_helper.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/common/pref_names.h"
#include "components/feature_engagement/public/tracker.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/browser/account_list_utils.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/accounts_in_cookie_jar_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_utils.h"
#include "components/signin/public/identity_manager/primary_account_mutator.h"
#include "components/sync/service/sync_service.h"
#include "third_party/re2/src/re2/re2.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/text_elider.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/profiles/profile_helper.h"
#include "chrome/browser/signin/signin_ui_chromeos_util.h"
#include "chrome/browser/ui/ash/account_manager/account_manager_dialog_coordinator.h"
#include "chrome/browser/ui/ash/account_manager/account_manager_dialog_coordinator_factory.h"
#include "components/user_manager/user.h"
#else
#include "chrome/browser/ui/webui/signin/history_sync_optin_helper.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "chrome/browser/signin/cross_device_signin_promo_manager.h"
#include "chrome/browser/signin/dice_tab_helper.h"
#include "chrome/browser/signin/signin_ui_delegate_impl_dice.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/signin/dice_migration_service.h"
#include "chrome/browser/ui/signin/dice_migration_service_factory.h"
#include "chrome/browser/ui/signin/signin_view_controller.h"
#include "chrome/browser/ui/toasts/toast_controller.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/profiles/profile_menu_coordinator.h"
#include "chrome/browser/ui/views/toolbar/avatar_toolbar_button_interface.h"
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

namespace signin_ui_util {
namespace {

// Key for storing animated identity per-profile data.
const char kAnimatedIdentityKeyName[] = "animated_identity_user_data";

constexpr base::TimeDelta kDelayForCrossWindowAnimationReplay =
    base::Seconds(5);
std::optional<base::TimeDelta>
    g_delay_for_cross_window_animation_replay_for_testing;

// UserData attached to the user profile, keeping track of the last time the
// animation was shown to the user.
class AvatarButtonUserData : public base::SupportsUserData::Data {
 public:
  ~AvatarButtonUserData() override = default;

  // Returns the  last time the animated identity was shown. Returns the null
  // time if it was never shown.
  static base::TimeTicks GetAnimatedIdentityLastShown(Profile* profile) {
    CHECK(profile, base::NotFatalUntil::M162);
    AvatarButtonUserData* data = GetForProfile(profile);
    if (!data) {
      return base::TimeTicks();
    }
    return data->animated_identity_last_shown_;
  }

  // Sets the time when the animated identity was shown.
  static void SetAnimatedIdentityLastShown(Profile* profile,
                                           base::TimeTicks time) {
    CHECK(!time.is_null(), base::NotFatalUntil::M162);
    GetOrCreateForProfile(profile)->animated_identity_last_shown_ = time;
  }

 private:
  // Returns nullptr if there is no AvatarButtonUserData attached to the
  // profile.
  static AvatarButtonUserData* GetForProfile(Profile* profile) {
    return static_cast<AvatarButtonUserData*>(
        profile->GetUserData(kAnimatedIdentityKeyName));
  }

  // Never returns nullptr.
  static AvatarButtonUserData* GetOrCreateForProfile(Profile* profile) {
    CHECK(profile, base::NotFatalUntil::M162);
    AvatarButtonUserData* existing_data = GetForProfile(profile);
    if (existing_data) {
      return existing_data;
    }

    auto new_data = std::make_unique<AvatarButtonUserData>();
    auto* new_data_ptr = new_data.get();
    profile->SetUserData(kAnimatedIdentityKeyName, std::move(new_data));
    return new_data_ptr;
  }

  base::TimeTicks animated_identity_last_shown_;
};

#if BUILDFLAG(ENABLE_DICE_SUPPORT)

SigninUiDelegate* g_signin_ui_delegate_for_testing = nullptr;

SigninUiDelegate* GetSigninUiDelegate() {
  if (g_signin_ui_delegate_for_testing) {
    return g_signin_ui_delegate_for_testing;
  }

  static SigninUiDelegateImplDice delegate;
  return &delegate;
}

// Returns the promo action to record when the user signs in with a new
// account.
signin_metrics::PromoAction GetPromoActionForNewAccount(
    const signin::IdentityManager& identity_manager) {
  return identity_manager.GetAccountsWithRefreshTokens().empty()
             ? signin_metrics::PromoAction::
                   PROMO_ACTION_NEW_ACCOUNT_NO_EXISTING_ACCOUNT
             : signin_metrics::PromoAction::
                   PROMO_ACTION_NEW_ACCOUNT_EXISTING_ACCOUNT;
}

#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

}  // namespace

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
void ShowCrossDeviceSigninQrBubble(
    BrowserWindowInterface* browser,
    GURL qr_code_url,
    base::OnceClosure closing_callback,
    CrossDeviceSigninPromoEntryPoint entry_point,
    base::OnceClosure explicit_dismissal_callback) {
  GetSigninUiDelegate()->ShowCrossDeviceSigninQrBubble(
      browser, std::move(qr_code_url), std::move(closing_callback), entry_point,
      std::move(explicit_dismissal_callback));
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

std::u16string GetAuthenticatedUsername(Profile* profile) {
  CHECK(profile, base::NotFatalUntil::M162);
  std::string user_display_name;
  auto* identity_manager = IdentityManagerFactory::GetForProfile(profile);
  if (identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
    user_display_name =
        identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin)
            .email;
#if BUILDFLAG(IS_CHROMEOS)
    // See https://crbug.com/40640779 for details.
    user_manager::User* user =
        ash::ProfileHelper::Get()->GetUserByProfile(profile);
    // |user| may be null in tests.
    if (user) {
      user_display_name = user->GetDisplayEmail();
    }
#endif  // BUILDFLAG(IS_CHROMEOS)
  }

  return base::UTF8ToUTF16(user_display_name);
}

void ShowSigninErrorLearnMorePage(Profile* profile) {
  static const char kSigninErrorLearnMoreUrl[] =
      "https://support.google.com/chrome/answer/1181420?";
  NavigateParams params(profile, GURL(kSigninErrorLearnMoreUrl),
                        ui::PAGE_TRANSITION_LINK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  Navigate(&params);
}

void ShowReauthForPrimaryAccountWithAuthError(
    Profile* profile,
    signin_metrics::AccessPoint access_point) {
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  CoreAccountInfo primary_account_info =
      identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  if (!identity_manager->HasAccountWithRefreshTokenInPersistentErrorState(
          primary_account_info.account_id)) {
    return;
  }
  ShowReauthForAccount(profile, primary_account_info.email, access_point);
}

void ShowReauthForAccount(Profile* profile,
                          const std::string& email,
                          signin_metrics::AccessPoint access_point) {
#if BUILDFLAG(IS_CHROMEOS)
  ash::AccountManagerDialogCoordinatorFactory::GetForProfile(profile)
      ->ShowReauthAccountDialog(
          GetAccountReauthSourceFromAccessPoint(access_point), email,
          base::DoNothing());
#elif BUILDFLAG(ENABLE_DICE_SUPPORT)
  // Pass `false` for `enable_history_sync`, as this function is not expected to
  // start a history sync opt-in flow after the reauth.
  GetSigninUiDelegate()->ShowReauthUI(
      profile, email,
      /*enable_history_sync=*/false, access_point,
      signin_metrics::PromoAction::PROMO_ACTION_NO_SIGNIN_PROMO);
#endif
}

SignInFromSingleAccountPromoResult SignInFromSingleAccountPromo(
    Profile* profile,
    const CoreAccountInfo& account,
    signin_metrics::AccessPoint access_point) {
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  CHECK(!profile->IsOffTheRecord(), base::NotFatalUntil::M162);

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);

  // The user is already signed in as a different account (including when
  // `account` is empty from a stale signed-out promo).
  if (identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin) &&
      identity_manager->GetPrimaryAccountId(signin::ConsentLevel::kSignin) !=
          account.account_id) {
    return SignInFromSingleAccountPromoResult::
        kAlreadySignedInAsDifferentAccount;
  }

  // No account with refresh tokens is present.
  if (account.IsEmpty()) {
    GetSigninUiDelegate()->ShowSigninUI(
        profile, /*enable_history_sync=*/false, access_point,
        GetPromoActionForNewAccount(*identity_manager),
        /*extension_name=*/"");
    return SignInFromSingleAccountPromoResult::kSignInUiShown;
  }

  CHECK(!account.account_id.empty());
  CHECK(!account.email.empty());
  CHECK(AccountConsistencyModeManager::IsDiceEnabledForProfile(profile) ||
        AccountConsistencyModeManager::IsMirrorEnabledForProfile(profile));

  // There is an account, but it needs re-authentication.
  bool needs_reauth_before_signin =
      !identity_manager->HasAccountWithRefreshToken(account.account_id) ||
      identity_manager->HasAccountWithRefreshTokenInPersistentErrorState(
          account.account_id);

  // The user is already signed in as `account`. Only allow re-authentication.
  if (identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin) &&
      !needs_reauth_before_signin) {
    return SignInFromSingleAccountPromoResult::kAlreadySignedIn;
  }

  if (needs_reauth_before_signin) {
    GetSigninUiDelegate()->ShowReauthUI(
        profile, account.email,
        /*enable_history_sync=*/false, access_point,
        signin_metrics::PromoAction::PROMO_ACTION_WITH_DEFAULT);
    return SignInFromSingleAccountPromoResult::kReauthUiShown;
  }

  // If the account's refresh token are fine, sign in directly.
  signin_metrics::RecordSigninUserActionForAccessPoint(access_point);
  signin_metrics::LogSignInStarted(
      access_point, *ProfileMetricsServiceFactory::GetForProfile(profile));
  IdentityManagerFactory::GetForProfile(profile)
      ->GetPrimaryAccountMutator()
      ->SetPrimaryAccount(account.account_id, signin::ConsentLevel::kSignin,
                          access_point);
  return SignInFromSingleAccountPromoResult::kSignedIn;
#else
  NOTREACHED();
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
}

void EnableHistorySyncFromSingleAccountPromo(
    Profile* profile,
    const CoreAccountInfo& account,
    signin_metrics::AccessPoint access_point) {
  EnableHistorySyncFromMultiAccountPromo(profile, account, access_point,
                                         /*is_default_promo_account=*/true);
}

void EnableHistorySyncFromMultiAccountPromo(
    Profile* profile,
    const CoreAccountInfo& account,
    signin_metrics::AccessPoint access_point,
    bool is_default_promo_account) {
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  CHECK(!profile->IsOffTheRecord(), base::NotFatalUntil::M162);

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  if (identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSync)) {
    DVLOG(1) << "There is already a primary account.";
    return;
  }

  if (account.IsEmpty()) {
    GetSigninUiDelegate()->ShowSigninUI(
        profile, /*enable_history_sync=*/true, access_point,
        GetPromoActionForNewAccount(*identity_manager),
        /*extension_name=*/"");
    return;
  }

  CHECK(!account.account_id.empty(), base::NotFatalUntil::M162);
  // TODO(crbug.com/577861241): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK(!account.email.empty());
  CHECK(AccountConsistencyModeManager::IsDiceEnabledForProfile(profile) ||
            AccountConsistencyModeManager::IsMirrorEnabledForProfile(profile),
        base::NotFatalUntil::M162);

  signin_metrics::PromoAction existing_account_promo_action =
      is_default_promo_account
          ? signin_metrics::PromoAction::PROMO_ACTION_WITH_DEFAULT
          : signin_metrics::PromoAction::PROMO_ACTION_NOT_DEFAULT;

  bool needs_reauth_before_enable_history_sync =
      !identity_manager->HasAccountWithRefreshToken(account.account_id) ||
      identity_manager->HasAccountWithRefreshTokenInPersistentErrorState(
          account.account_id);
  if (needs_reauth_before_enable_history_sync) {
    GetSigninUiDelegate()->ShowReauthUI(profile, account.email,
                                        /*enable_history_sync=*/true,
                                        access_point,
                                        existing_account_promo_action);
    return;
  }

  signin_metrics::RecordSigninUserActionForAccessPoint(access_point);

  if (!identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
    signin_metrics::LogSignInStarted(
        access_point, *ProfileMetricsServiceFactory::GetForProfile(profile));
    identity_manager->GetPrimaryAccountMutator()->SetPrimaryAccount(
        account.account_id, signin::ConsentLevel::kSignin, access_point);
  }

  GetSigninUiDelegate()->ShowHistorySyncOptinUI(profile, account.account_id,
                                                access_point);
#else
  DUMP_WILL_BE_NOTREACHED();
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)

content::WebContents* GetSignInTabWithAccessPoint(
    BrowserWindowInterface* browser_window_interface,
    signin_metrics::AccessPoint access_point) {
  TabStripModel* tab_strip = browser_window_interface->GetTabStripModel();
  int tab_count = tab_strip->count();
  for (int tab_index = 0; tab_index < tab_count; ++tab_index) {
    content::WebContents* web_contents = tab_strip->GetWebContentsAt(tab_index);
    DiceTabHelper* tab_helper = DiceTabHelper::FromWebContents(web_contents);
    if (tab_helper && tab_helper->signin_access_point() == access_point &&
        tab_helper->IsChromeSigninPage()) {
      return web_contents;
    }
  }
  return nullptr;
}

#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

std::u16string GetShortProfileIdentityToDisplay(
    const ProfileAttributesEntry& profile_attributes_entry,
    Profile* profile) {
  CHECK(profile, base::NotFatalUntil::M162);
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  CoreAccountInfo core_info =
      identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  // If there's no unconsented primary account, simply return the name of the
  // profile according to profile attributes.
  if (core_info.IsEmpty()) {
    return profile_attributes_entry.GetName();
  }

  AccountInfo extended_info =
      identity_manager->FindExtendedAccountInfoByAccountId(
          core_info.account_id);
  // If there's no given name available, return the user email.
  std::optional<std::string_view> given_name = extended_info.GetGivenName();
  if (!given_name.has_value()) {
    return base::UTF8ToUTF16(core_info.email);
  }

  return base::UTF8ToUTF16(*given_name);
}

bool ShouldShowAnimatedIdentityOnOpeningWindow(Profile& profile) {
  const base::TimeTicks animation_last_shown =
      AvatarButtonUserData::GetAnimatedIdentityLastShown(&profile);
  // When a new window is created, only show the animation if it was never shown
  // for this profile, or if it was shown in another window in the last few
  // seconds (because the user may have missed it).
  if (!animation_last_shown.is_null() &&
      base::TimeTicks::Now() - animation_last_shown >
          g_delay_for_cross_window_animation_replay_for_testing.value_or(
              kDelayForCrossWindowAnimationReplay)) {
    return false;
  }
  return true;
}

base::AutoReset<std::optional<base::TimeDelta>>
CreateZeroOverrideDelayForCrossWindowAnimationReplayForTesting() {
  return base::AutoReset<std::optional<base::TimeDelta>>(
      &g_delay_for_cross_window_animation_replay_for_testing,
      base::TimeDelta());
}

base::AutoReset<std::optional<base::TimeDelta>>
CreateInfiniteOverrideDelayForCrossWindowAnimationReplayForTesting() {
  return base::AutoReset<std::optional<base::TimeDelta>>(
      &g_delay_for_cross_window_animation_replay_for_testing,
      base::TimeDelta::Max());
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
base::AutoReset<SigninUiDelegate*> SetSigninUiDelegateForTesting(  // IN-TEST
    SigninUiDelegate* delegate) {
  return base::AutoReset<SigninUiDelegate*>(&g_signin_ui_delegate_for_testing,
                                            delegate);
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

void RecordAnimatedIdentityTriggered(Profile* profile) {
  AvatarButtonUserData::SetAnimatedIdentityLastShown(profile,
                                                     base::TimeTicks::Now());
}

void RecordProfileMenuViewShown(Profile* profile) {
  base::RecordAction(base::UserMetricsAction("ProfileMenu_Opened"));
  if (profile->IsRegularProfile()) {
    base::RecordAction(base::UserMetricsAction("ProfileMenu_Opened_Regular"));
    // Record usage for profile switch promo.
    feature_engagement::TrackerFactory::GetForBrowserContext(profile)
        ->NotifyEvent("profile_menu_shown");
  } else if (profile->IsGuestSession()) {
    base::RecordAction(base::UserMetricsAction("ProfileMenu_Opened_Guest"));
  } else if (profile->IsIncognitoProfile()) {
    base::RecordAction(base::UserMetricsAction("ProfileMenu_Opened_Incognito"));
  } else if (profile->IsEnterpriseIsolatedModeProfile()) {
    base::RecordAction(base::UserMetricsAction("ProfileMenu_Opened_Isolated"));
  }
}

void RecordProfileMenuClick(const Profile& profile) {
  base::RecordAction(
      base::UserMetricsAction("ProfileMenu_ActionableItemClicked"));
  if (profile.IsRegularProfile()) {
    base::RecordAction(
        base::UserMetricsAction("ProfileMenu_ActionableItemClicked_Regular"));
  } else if (profile.IsGuestSession()) {
    base::RecordAction(
        base::UserMetricsAction("ProfileMenu_ActionableItemClicked_Guest"));
  } else if (profile.IsIncognitoProfile()) {
    base::RecordAction(
        base::UserMetricsAction("ProfileMenu_ActionableItemClicked_Incognito"));
  } else if (profile.IsEnterpriseIsolatedModeProfile()) {
    base::RecordAction(
        base::UserMetricsAction("ProfileMenu_ActionableItemClicked_Isolated"));
  }
}

void SignInAndEnableHistorySync(BrowserWindowInterface* browser,
                                Profile* profile,
                                signin_metrics::AccessPoint access_point) {
#if !BUILDFLAG(IS_CHROMEOS)
  syncer::SyncService* sync_service =
      SyncServiceFactory::GetForProfile(profile);
  if (!sync_service) {
    return;
  }

  // Try to sign in or open a sign in tab if user input is needed. If the user
  // is already signed in, this is a no-op. If the user is in auth error state,
  // this opens a reauth tab.
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  const AccountInfo account_for_promos = signin::GetSingleAccountForPromos(
      identity_manager,
      AccountPreviewDataServiceFactory::GetForProfile(profile),
      g_browser_process->local_state());
  if (account_for_promos.IsEmpty()) {
    // Open a Chrome sign-in tab rather than an "add account" tab, so that the
    // sign-in is handled as a Chrome sign-in and is not intercepted as a web
    // sign-in. This does not turn on sync, as sync promos are replaced with
    // sign-in promos.
    GetSigninUiDelegate()->ShowSigninUI(
        profile, /*enable_history_sync=*/true, access_point,
        GetPromoActionForNewAccount(*identity_manager),
        /*extension_name=*/"");
  } else {
    SignInFromSingleAccountPromo(
        profile, account_for_promos.GetCoreAccountInfo(), access_point);
  }

  // It is safe to pass pointers to the profile and sync service here because
  // the callback is then owned by a tab helper, which is guaranteed to be
  // destroyed before the profile and sync service.
  auto enable_history_sync = base::BindOnce(
      [](Profile* profile, syncer::SyncService* sync_service,
         signin_metrics::AccessPoint access_point) {
        signin_util::EnableHistorySync(sync_service);
        HistorySyncOptinHelper::RecordMetricsForHistorySyncUserChoice(
            HistorySyncOptinHelper::ScreenChoiceResult::kAccepted, profile,
            access_point);
      },
      base::Unretained(profile), base::Unretained(sync_service), access_point);

  switch (signin::GetSignedInState(identity_manager)) {
    case signin::SignedInState::kSignInPending:
    case signin::SignedInState::kSignedIn:
      // If the sign in was already successful, enable history sync directly. In
      // case of kSignInPending, the datatype is enabled immediately before the
      // reauth completes.
      HistorySyncOptinHelper::RecordMetricsForHistorySyncStarted(access_point);
      std::move(enable_history_sync).Run();
      return;
    // These states require a sign in tab to be displayed. A tab helper attached
    // to the tab will take care of turning on history sync once signed in.
    case signin::SignedInState::kSignedOut:
    case signin::SignedInState::kSyncPaused:
      break;
    case signin::SignedInState::kSyncing:
    case signin::SignedInState::kWebOnlySignedIn:
      return;
  }

  content::WebContents* sign_in_tab_contents =
      GetSignInTabWithAccessPoint(browser, access_point);

  // Opening the sign in tab may fail. Do not wait for a sign in event in that
  // case.
  if (!sign_in_tab_contents) {
    return;
  }

  HistorySyncOptinHelper::RecordMetricsForHistorySyncStarted(access_point);
  SigninPromoTabHelper::GetForWebContents(*sign_in_tab_contents)
      ->InitializeCallbackAfterSignIn(std::move(enable_history_sync),
                                      access_point);
#else
  // This is not expected to be called on ChromeOS as the screen that uses this
  // function is never shown for ChromeOS.
  NOTREACHED();
#endif
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
namespace {

bool IsShowingSigninAvatarUiInBrowser(BrowserWindowInterface* browser) {
  if (!browser || browser->IsDeleteScheduled()) {
    return false;
  }

  if (SigninViewController* signin_view_controller =
          SigninViewController::From(browser);
      signin_view_controller &&
      signin_view_controller->HasActiveOrPendingSigninUi()) {
    return true;
  }

  if (ToastController* toast_controller = ToastController::From(browser);
      toast_controller && toast_controller->IsShowingToast()) {
    return true;
  }

  if (BrowserUserEducationInterface* user_education =
          BrowserUserEducationInterface::From(browser);
      user_education && user_education->IsAnyFeaturePromoActive()) {
    return true;
  }

  if (ProfileMenuCoordinator* profile_menu_coordinator =
          ProfileMenuCoordinator::From(browser);
      profile_menu_coordinator && profile_menu_coordinator->IsShowing()) {
    return true;
  }

  if (ToolbarButtonProvider* toolbar_button_provider =
          ToolbarButtonProvider::From(browser)) {
    if (AvatarToolbarButtonInterface* avatar_button =
            toolbar_button_provider->GetAvatarToolbarButtonInterface()) {
      if (avatar_button->HasExplicitButtonState() ||
          avatar_button->HasActivePromo() ||
          avatar_button->GetDialogDelegate() != nullptr) {
        return true;
      }
    }
  }

  return false;
}

}  // namespace

bool IsShowingSigninAvatarUi(BrowserWindowInterface* browser_window) {
  if (!browser_window) {
    return false;
  }

  if (IsShowingSigninAvatarUiInBrowser(browser_window)) {
    return true;
  }

  Profile* profile = browser_window->GetProfile();
  if (!profile) {
    return false;
  }

  if (DiceMigrationService* dice_migration_service =
          DiceMigrationServiceFactory::GetForProfileIfExists(profile);
      dice_migration_service && dice_migration_service->IsToastPending()) {
    return true;
  }

  if (IsCrossDeviceSigninPromoBubbleOpen(profile)) {
    return true;
  }

  if (ProfileBrowserCollection* browser_collection =
          ProfileBrowserCollection::GetForProfile(profile)) {
    bool is_showing_ui = false;
    browser_collection->ForEach(
        [browser_window, &is_showing_ui](BrowserWindowInterface* browser) {
          if (browser == browser_window) {
            return true;
          }
          if (IsShowingSigninAvatarUiInBrowser(browser)) {
            is_showing_ui = true;
            return false;
          }
          return true;
        });
    if (is_showing_ui) {
      return true;
    }
  }

  return false;
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

}  // namespace signin_ui_util
