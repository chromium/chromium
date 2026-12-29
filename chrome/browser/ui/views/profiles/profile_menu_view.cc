// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/profiles/profile_menu_view.h"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>

#include "ash/constants/web_app_id_constants.h"
#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/enterprise/browser_management/browser_management_service.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/enterprise/util/managed_browser_utils.h"
#include "chrome/browser/profiles/batch_upload/batch_upload_service.h"
#include "chrome/browser/profiles/batch_upload/batch_upload_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_avatar_icon_util.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_metrics.h"
#include "chrome/browser/profiles/profile_window.h"
#include "chrome/browser/profiles/profiles_state.h"
#include "chrome/browser/signin/account_consistency_mode_manager.h"
#include "chrome/browser/signin/account_preview_data_service_factory.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/signin_hats_util.h"
#include "chrome/browser/signin/signin_promo_util.h"
#include "chrome/browser/signin/signin_ui_util.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/sync/sync_ui_util.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/dialogs/browser_dialogs.h"
#include "chrome/browser/ui/hats/survey_config.h"
#include "chrome/browser/ui/managed_ui.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/passwords/ui_utils.h"
#include "chrome/browser/ui/profiles/profile_colors_util.h"
#include "chrome/browser/ui/profiles/profile_picker.h"
#include "chrome/browser/ui/profiles/profile_view_utils.h"
#include "chrome/browser/ui/signin/account_preview_utils.h"
#include "chrome/browser/ui/signin/signin_view_controller.h"
#include "chrome/browser/ui/sync/sync_passphrase_dialog.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/views/color_provider_browser_helper.h"
#include "chrome/browser/ui/views/controls/hover_button.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/browser/ui/webui/signin/signin_ui_error.h"
#include "chrome/browser/user_education/user_education_service.h"
#include "chrome/browser/user_education/user_education_service_factory.h"
#include "chrome/browser/webauthn/passkey_unlock_error_strings.h"
#include "chrome/browser/webauthn/passkey_unlock_manager.h"
#include "chrome/browser/webauthn/passkey_unlock_manager_factory.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "components/autofill/core/browser/metrics/autofill_settings_metrics.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/browser/account_list_utils.h"
#include "components/signin/public/browser/account_preview_data_service.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_utils.h"
#include "components/signin/public/identity_manager/primary_account_mutator.h"
#include "components/subscription_eligibility/ai_subscription_tier_names.h"
#include "components/sync/service/sync_service.h"
#include "components/trusted_vault/trusted_vault_client.h"
#include "components/user_education/common/new_badge/new_badge_controller.h"
#include "components/vector_icons/vector_icons.h"
#include "device/fido/public/features.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/paint_vector_icon.h"
#include "ui/strings/grit/ui_strings.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "base/memory/weak_ptr.h"
#include "chrome/browser/signin/account_switching_manager.h"
#include "chrome/browser/signin/account_switching_manager_factory.h"
#include "chrome/browser/signin/account_switching_metrics.h"
#include "chrome/browser/signin/cross_device_signin_promo_manager.h"
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)
#include "chrome/browser/enterprise/signin/enterprise_signin_prefs.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/apps/app_shim/app_shim_manager_mac.h"
#include "chrome/browser/web_applications/os_integration/mac/app_shim_registry.h"
#endif

namespace {

std::u16string GetSyncErrorButtonText(
    Profile* profile,
    syncer::SyncService::UserActionableError error) {
  if (error == syncer::SyncService::UserActionableError::kUnrecoverableError &&
      !ChromeSigninClientFactory::GetForProfile(profile)
           ->IsClearPrimaryAccountAllowed()) {
    // Only shown for "Sync-the-feature".
    return l10n_util::GetStringUTF16(
        IDS_SYNC_ERROR_USER_MENU_SIGNOUT_BUTTON_MAYBE_TITLE_CASE);
  }

  if (error == syncer::SyncService::UserActionableError::kSignInNeedsUpdate &&
      IdentityManagerFactory::GetForProfile(profile)->HasPrimaryAccount(
          signin::ConsentLevel::kSync)) {
    // Only shown for "Sync-the-feature".
    return l10n_util::GetStringUTF16(IDS_SYNC_RELOGIN_BUTTON_MAYBE_TITLE_CASE);
  }

  if (error == syncer::SyncService::UserActionableError::kPasskeysLocked) {
    CHECK(base::FeatureList::IsEnabled(device::kPasskeyUnlockIdentityErrorUi));
    return webauthn::GetPasskeyErrorProfileMenuButtonLabel();
  }

  return l10n_util::GetStringUTF16(
      GetSyncErrorButtonStringId(error, /*support_title_case=*/true));
}

}  // namespace

// static
bool ProfileMenuView::close_on_deactivate_for_testing_ = true;

ProfileMenuView::ProfileMenuView(
    views::BubbleAnchor anchor_element,
    BrowserWindowInterface* browser,
    signin::ProfileMenuAvatarButtonPromoInfo promo_info,
    bool from_avatar_promo)
    : ProfileMenuViewBase(anchor_element, browser),
      browser_(raw_ref<BrowserWindowInterface>::from_ptr(browser)),
      promo_info_(promo_info),
      from_avatar_promo_(from_avatar_promo) {
  set_close_on_deactivate(close_on_deactivate_for_testing_);

  // Set the callback to launch a HaTS survey upon menu dismissal.
  // We use `SetCloseCallback` instead of `SetCancelCallback` because the close
  // callback is also executed when users dismiss the menu by clicking outside,
  // unlike the cancel callback.
  SetCloseCallback(
      base::BindOnce(&ProfileMenuView::OnClose, base::Unretained(this)));
}

ProfileMenuView::~ProfileMenuView() = default;

void ProfileMenuView::OnClose() {
  bool is_browser_window_active =
      skip_window_active_check_for_testing_ ||
      (browser().GetWindow() && browser().GetWindow()->IsActive());
  if (!actionable_item_clicked() && is_browser_window_active) {
    // Launch a HaTS survey only if the user dismissed the menu without
    // selecting an item (e.g., by clicking outside or pressing ESC), and the
    // browser window remains active.
    signin::LaunchHatsSurveyForProfile(
        kHatsSurveyTriggerIdentityProfileMenuDismissed, &profile());
  }
}

void ProfileMenuView::BuildMenu() {
  if (profile().IsGuestSession()) {
    BuildGuestIdentity();
    MaybeBuildCloseBrowsersButton();
    AddBottomMargin();
    return;
  }

  CHECK(!profile().IsOffTheRecord());
  SetMenuTitleForAccessibility();
  BuildIdentityWithCallToAction();

  const bool is_web_app = web_app::AppBrowserController::IsWebApp(&browser());
  if (is_web_app) {
    BrowserUserEducationInterface::From(&browser())
        ->NotifyFeaturePromoFeatureUsed(
            feature_engagement::kIPHPasswordsWebAppProfileSwitchFeature,
            FeaturePromoFeatureUsedAction::kClosePromoIfPresent);
  }

  // Users should not be able to use features from WebApps.
  if (!is_web_app) {
    BuildFeatureButtons();
  }

  std::vector<ProfileAttributesEntry*> available_profiles;
  GetProfilesForOtherProfilesSection(available_profiles);

  if (!available_profiles.empty()) {
    SetProfileManagementHeading(
        l10n_util::GetStringUTF16(IDS_PROFILE_MENU_PROFILES_LIST_TITLE));
  }
  BuildOtherProfilesSection(available_profiles);

  // Users should not be able to manage profiles from WebApps.
  if (!is_web_app) {
    BuildProfileManagementFeatureButtons();
  }
}

std::u16string ProfileMenuView::GetAccessibleWindowTitle() const {
  std::u16string title =
      l10n_util::GetStringUTF16(IDS_PROFILES_PROFILE_BUBBLE_ACCESSIBLE_TITLE);

  if (!menu_title_.empty()) {
    title = l10n_util::GetStringFUTF16(IDS_CONCAT_TWO_STRINGS_WITH_COMMA, title,
                                       menu_title_);
  }
  if (!menu_subtitle_.empty()) {
    title = l10n_util::GetStringFUTF16(IDS_CONCAT_TWO_STRINGS_WITH_COMMA, title,
                                       menu_subtitle_);
  }
  return title;
}

void ProfileMenuView::OnProfileManagementButtonClicked() {
  OnActionableItemClicked(ActionableItem::kProfileManagementLabel);
  if (!perform_menu_actions()) {
    return;
  }
  chrome::ExecuteCommand(&browser(), IDC_SHOW_MANAGEMENT_PAGE);
}

void ProfileMenuView::OnManageGoogleAccountButtonClicked() {
  OnActionableItemClicked(ActionableItem::kManageGoogleAccountButton);
  if (!perform_menu_actions()) {
    return;
  }

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(&profile());
  // TODO(crbug.com/591403451): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK(identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  NavigateToGoogleAccountPage(
      &profile(),
      identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin)
          .email);
}

void ProfileMenuView::OnGuestProfileButtonClicked(const ui::Event& event) {
  OnActionableItemClicked(ActionableItem::kGuestProfileButton);
  if (!perform_menu_actions()) {
    return;
  }
  // TODO(crbug.com/590230957): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK(profiles::IsGuestModeEnabled(profile()));
  const base::TimeTicks trigger_time = event.type() == ui::EventType::kUnknown
                                           ? base::TimeTicks()
                                           : event.time_stamp();
  profiles::SwitchToGuestProfile(
      base::OnceCallback<void(BrowserWindowInterface*)>(), trigger_time);
}

void ProfileMenuView::OnExitProfileButtonClicked() {
  OnActionableItemClicked(ActionableItem::kExitProfileButton);
  if (!perform_menu_actions()) {
    return;
  }
  profiles::CloseProfileWindows(&profile());
}

void ProfileMenuView::OnSyncSettingsButtonClicked() {
  OnActionableItemClicked(ActionableItem::kSyncSettingsButton);
  if (!perform_menu_actions()) {
    return;
  }
  chrome::ShowSettingsSubPage(&browser(), chrome::kSyncSetupSubPage);
}

void ProfileMenuView::OnGoogleServicesSettingsButtonClicked() {
  OnActionableItemClicked(ActionableItem::kGoogleServicesSettingsButton);
  if (!perform_menu_actions()) {
    return;
  }
  chrome::ShowSettingsSubPage(&browser(), chrome::kGoogleServicesSubpage);
}

void ProfileMenuView::OnAccountSettingsButtonClicked() {
  OnActionableItemClicked(ActionableItem::kAccountSettingsButton);
  if (!perform_menu_actions()) {
    return;
  }
  chrome::ShowSettingsSubPage(&browser(), chrome::kPeopleSubPage);
}

void ProfileMenuView::OnPasskeyUnlockButtonClicked() {
  OnActionableItemClicked(ActionableItem::kPasskeyUnlockButton);
  if (!perform_menu_actions()) {
    return;
  }
  webauthn::PasskeyUnlockManager::OpenTabWithPasskeyUnlockChallenge(
      &browser(), trusted_vault::TrustedVaultUserActionTriggerForUMA::
                      kPasskeyUnlockProfileMenu);
}

void ProfileMenuView::OnSyncErrorButtonClicked(
    syncer::SyncService::UserActionableError error) {
  OnActionableItemClicked(ActionableItem::kSyncErrorButton);
  if (!perform_menu_actions()) {
    return;
  }

  // The logic below must be consistent with GetSyncInfoForAvatarErrorType().
  switch (error) {
    case syncer::SyncService::UserActionableError::kUnrecoverableError: {
      signin::IdentityManager* identity_manager =
          IdentityManagerFactory::GetForProfile(&profile());
      // Managed users get directed to the sign-out confirmation dialog in
      // settings.
      if (!ChromeSigninClientFactory::GetForProfile(&profile())
               ->IsClearPrimaryAccountAllowed()) {
        chrome::ShowSettingsSubPage(&browser(), chrome::kSignOutSubPage);
        break;
      }
      // This error means that the Sync engine failed to initialize. Shutdown
      // Sync engine by revoking sync consent.
      identity_manager->GetPrimaryAccountMutator()->RevokeSyncConsent(
          signin_metrics::ProfileSignout::kUserClickedSignoutSettings);
      GetWidget()->CloseWithReason(views::Widget::ClosedReason::kUnspecified);
      // Re-enable sync with the same primary account.
      signin_ui_util::EnableHistorySyncFromSingleAccountPromo(
          &profile(),
          identity_manager->GetPrimaryAccountInfo(
              signin::ConsentLevel::kSignin),
          signin_metrics::AccessPoint::kProfileMenuPrimaryButton);
      break;
    }
    case syncer::SyncService::UserActionableError::kSignInNeedsUpdate:
      GetWidget()->CloseWithReason(views::Widget::ClosedReason::kUnspecified);
      signin_ui_util::ShowReauthForPrimaryAccountWithAuthError(
          &profile(), signin_metrics::AccessPoint::kProfileMenuPrimaryButton);
      break;
    case syncer::SyncService::UserActionableError::kNeedsClientUpgrade:
      chrome::MaybeUpdateChrome(&browser());
      break;
    case syncer::SyncService::UserActionableError::
        kNeedsTrustedVaultKeyForEverything:
    case syncer::SyncService::UserActionableError::
        kNeedsTrustedVaultKeyForPasswords:
      OpenTabForSyncKeyRetrieval(
          &browser(),
          trusted_vault::TrustedVaultUserActionTriggerForUMA::kProfileMenu);
      break;
    case syncer::SyncService::UserActionableError::
        kTrustedVaultRecoverabilityDegradedForEverything:
    case syncer::SyncService::UserActionableError::
        kTrustedVaultRecoverabilityDegradedForPasswords:
      OpenTabForSyncKeyRecoverabilityDegraded(
          &browser(),
          trusted_vault::TrustedVaultUserActionTriggerForUMA::kProfileMenu);
      break;
    case syncer::SyncService::UserActionableError::kNeedsPassphrase: {
      GetWidget()->CloseWithReason(views::Widget::ClosedReason::kUnspecified);
      ShowSyncPassphraseDialogAndDecryptData(browser());
      break;
    }
    case syncer::SyncService::UserActionableError::kNeedsSettingsConfirmation:
      chrome::ShowSettingsSubPage(&browser(), chrome::kSyncSetupSubPage);
      break;
    case syncer::SyncService::UserActionableError::kBookmarksLimitExceeded:
      ShowBookmarksLimitExceededHelp(
          &browser(), SyncServiceFactory::GetForProfile(&profile()),
          syncer::SyncService::BookmarksLimitExceededHelpClickedSource::
              kProfileMenu);
      break;
    case syncer::SyncService::UserActionableError::kPasskeysLocked:
      CHECK(
          base::FeatureList::IsEnabled(device::kPasskeyUnlockIdentityErrorUi));
      webauthn::PasskeyUnlockManager::OpenTabWithPasskeyUnlockChallenge(
          &browser(), trusted_vault::TrustedVaultUserActionTriggerForUMA::
                          kPasskeyUnlockProfileMenu);
      break;
    case syncer::SyncService::UserActionableError::kNone:
      NOTREACHED();
  }
}

void ProfileMenuView::OnSigninButtonClicked(
    CoreAccountInfo account,
    ActionableItem button_type,
    signin_metrics::AccessPoint access_point) {
  OnActionableItemClicked(button_type);

  if (!perform_menu_actions()) {
    return;
  }
  GetWidget()->CloseWithReason(views::Widget::ClosedReason::kUnspecified);

  // Pending while the HistorySyncPillExperiment is in progress.
  if (button_type == ActionableItem::kSigninReauthButton) {
    // The reauth button does not trigger a sync opt in.
    signin_ui_util::ShowReauthForAccount(&profile(), account.email,
                                         access_point);
    return;
  }
  signin_ui_util::EnableHistorySyncFromSingleAccountPromo(&profile(), account,
                                                          access_point);
}

void ProfileMenuView::OnSignoutButtonClicked() {
  DCHECK(ChromeSigninClientFactory::GetForProfile(&profile())
             ->IsClearPrimaryAccountAllowed())
      << "Clear primary account is not allowed. Signout should not be offered "
         "in the UI.";

  OnActionableItemClicked(ActionableItem::kSignoutButton);
  if (!perform_menu_actions()) {
    return;
  }
  GetWidget()->CloseWithReason(views::Widget::ClosedReason::kUnspecified);
  SigninViewController::From(&browser())
      ->SignoutOrReauthWithPrompt(
          signin_metrics::AccessPoint::kProfileMenuSignoutConfirmationPrompt,
          signin_metrics::ProfileSignout::kUserClickedSignoutProfileMenu,
          signin_metrics::SourceForRefreshTokenOperation::
              kUserMenu_SignOutAllAccounts);
}

void ProfileMenuView::OnOtherProfileSelected(const base::FilePath& profile_path,
                                             const ui::Event& event) {
  OnActionableItemClicked(ActionableItem::kOtherProfileButton);
  if (!perform_menu_actions()) {
    return;
  }

  if (!web_app::AppBrowserController::IsWebApp(&browser())) {
    GetWidget()->CloseWithReason(views::Widget::ClosedReason::kUnspecified);
    // Switch to the selected profile and launch a HaTS survey for the
    // associated non-webapp browser.
    const base::TimeTicks trigger_time = event.type() == ui::EventType::kUnknown
                                             ? base::TimeTicks()
                                             : event.time_stamp();
    profiles::SwitchToProfile(
        profile_path, /*always_create=*/false,
        base::BindOnce([](BrowserWindowInterface* browser) {
          if (!browser) {
            return;
          }
          signin::LaunchHatsSurveyForProfile(
              kHatsSurveyTriggerIdentitySwitchProfileFromProfileMenu,
              browser->GetProfile());
        }),
        /*open_command_line_urls=*/false, trigger_time);
  } else {
    // Open the same web app for another profile.
    // On non-macOS the only allowlisted case is PasswordManager WebApp, which
    // uses a different code path from other PWAs as it needs to not only
    // support switching profiles, but also possibly installing the app into a
    // different profile. Regular PWAs can only switch to profiles where the app
    // is already installed.
    const webapps::AppId& app_id =
        web_app::AppBrowserController::From(&browser())->app_id();
#if BUILDFLAG(IS_MAC)
    if (app_id != ash::kPasswordManagerAppId) {
      apps::AppShimManager::Get()->LaunchAppInProfile(app_id, profile_path);
      return;
    }
#endif
    CHECK_EQ(app_id, ash::kPasswordManagerAppId);

    app_profile_switcher_.emplace(
        app_id, profile(),
        base::BindOnce(
            [](views::Widget* widget) {
              widget->CloseWithReason(
                  views::Widget::ClosedReason::kUnspecified);
            },
            // It's safe to use base::Unretained, because the profile
            // switcher is owned by ProfileMenuView and is destroyed
            // before the widget is destroyed.
            base::Unretained(GetWidget())));
    app_profile_switcher_->SwitchToProfile(profile_path);
  }
}

void ProfileMenuView::OnAddNewProfileButtonClicked() {
  OnActionableItemClicked(ActionableItem::kAddNewProfileButton);
  if (!perform_menu_actions()) {
    return;
  }
  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuAddNewProfile));
}

void ProfileMenuView::OnManageProfilesButtonClicked() {
  OnActionableItemClicked(ActionableItem::kManageProfilesButton);
  if (!perform_menu_actions()) {
    return;
  }
  ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
      ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
}

void ProfileMenuView::OnEditProfileButtonClicked() {
  OnActionableItemClicked(ActionableItem::kEditProfileButton);
  if (!perform_menu_actions()) {
    return;
  }
  // Closing the menu may delete `this`.
  BrowserWindowInterface* browser_ptr = &browser();
  GetWidget()->CloseWithReason(views::Widget::ClosedReason::kUnspecified);
  chrome::ShowEditProfile(browser_ptr);
}

void ProfileMenuView::OnYourSavedInfoSettingsButtonClicked() {
  OnActionableItemClicked(ActionableItem::kAutofillSettingsButton);
  if (!perform_menu_actions()) {
    return;
  }
  base::UmaHistogramEnumeration(
      "Autofill.YourSavedInfoSettingsPage.VisitReferrer",
      autofill::autofill_metrics::AutofillSettingsReferrer::kProfileMenu);
  chrome::ShowSettingsSubPage(&browser(), chrome::kAutofillSubPage);
}

void ProfileMenuView::OnBatchUploadButtonClicked(ActionableItem button_type) {
  OnActionableItemClicked(button_type);
  if (!perform_menu_actions()) {
    return;
  }

  BatchUploadService::EntryPoint batch_upload_entry_point;
  switch (button_type) {
    case ActionableItem::kBatchUploadButton:
      batch_upload_entry_point =
          BatchUploadService::EntryPoint::kProfileMenuRowButtonAction;
      break;
    case ActionableItem::kBatchUploadAsPrimaryButton:
      batch_upload_entry_point =
          from_avatar_promo_
              ? BatchUploadService::EntryPoint::
                    kProfileMenuPrimaryButtonActionFromAvatarPromo
              : BatchUploadService::EntryPoint::kProfileMenuPrimaryButtonAction;
      break;
    case ActionableItem::kBatchUploadWithBookmarksAsPrimaryButton:
      batch_upload_entry_point =
          from_avatar_promo_
              ? BatchUploadService::EntryPoint::
                    kProfileMenuPrimaryButtonWithBookmarksActionFromAvatarPromo
              : BatchUploadService::EntryPoint::
                    kProfileMenuPrimaryButtonWithBookmarksAction;
      break;
    case ActionableItem::kBatchUploadWindows10DepreciationAsPrimaryButton:
      batch_upload_entry_point =
          from_avatar_promo_
              ? BatchUploadService::EntryPoint::
                    kProfileMenuPrimaryButtonWithWindows10DepreciationActionFromAvatarPromo
              : BatchUploadService::EntryPoint::
                    kProfileMenuPrimaryButtonWithWindows10DepreciationAction;
      break;
    default:
      NOTREACHED() << "This actionable item should not trigger Batch Upload.";
  }

  BatchUploadServiceFactory::GetForProfile(&profile())
      ->OpenBatchUpload(&browser(), batch_upload_entry_point);
}

void ProfileMenuView::SetMenuTitleForAccessibility() {
  const signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(&profile());
  CoreAccountInfo core_account_info =
      identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  AccountInfo account_info =
      identity_manager->FindExtendedAccountInfo(core_account_info);

  switch (signin::GetSignedInState(identity_manager)) {
    case signin::SignedInState::kSignedOut:
    case signin::SignedInState::kWebOnlySignedIn: {
      std::string profile_user_display_name, profile_user_email;
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)
      profile_user_display_name = profile().GetPrefs()->GetString(
          enterprise_signin::prefs::kProfileUserDisplayName);
      profile_user_email = profile().GetPrefs()->GetString(
          enterprise_signin::prefs::kProfileUserEmail);
#endif
      menu_title_ =
          profile_user_display_name.empty()
              ? l10n_util::GetStringUTF16(IDS_PROFILES_LOCAL_PROFILE_STATE)
              : base::UTF8ToUTF16(profile_user_display_name);
      menu_subtitle_ = base::UTF8ToUTF16(profile_user_email);  // Often empty.
    } break;
    case signin::SignedInState::kSyncPaused:
    case signin::SignedInState::kSignInPending:
      menu_title_ = base::UTF8ToUTF16(account_info.GetFullName().value_or(""));
      menu_subtitle_ =
          l10n_util::GetStringUTF16(IDS_PROFILES_LOCAL_PROFILE_STATE);
      break;
    case signin::SignedInState::kSyncing:
    case signin::SignedInState::kSignedIn:
      menu_title_ = base::UTF8ToUTF16(account_info.GetFullName().value_or(""));
      menu_subtitle_ = base::UTF8ToUTF16(account_info.GetEmail());
      break;
  }

  const subscription_eligibility::AiSubscriptionTierDisplayInfo tier_info =
      GetAvatarAiDecoration(&profile());
  if (tier_info.show_decoration) {
    menu_title_ =
        tier_info.full_membership_label.empty()
            ? l10n_util::GetStringFUTF16(
                  IDS_PROFILE_AVATAR_NAME_WITH_AI_MEMBERSHIP, menu_title_)
            : l10n_util::GetStringFUTF16(
                  IDS_PROFILE_MENU_PROFILE_IDENTIFIER_WITH_TIER, menu_title_,
                  tier_info.full_membership_label);
  }

  if (GetWidget()) {
    GetWidget()->UpdateAccessibleNameForRootView();
  }
}

void ProfileMenuView::BuildGuestIdentity() {
  menu_title_ = l10n_util::GetStringUTF16(IDS_GUEST_PROFILE_NAME);
  menu_subtitle_ = std::u16string();

  IdentitySectionParams params;
  params.title = menu_title_;
  params.profile_image_padding = std::nearbyint(kIdentityInfoImageSize * 0.25f);
  params.profile_image = profiles::GetGuestAvatar();
  SetProfileIdentityWithCallToAction(std::move(params));

  if (GetWidget()) {
    GetWidget()->UpdateAccessibleNameForRootView();
  }
}

ProfileMenuViewBase::IdentitySectionParams
ProfileMenuView::GetIdentitySectionParams(const ProfileAttributesEntry& entry) {
  const signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(&profile());
  const CoreAccountInfo primary_account_info =
      identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  const AccountInfo primary_extended_account_info =
      identity_manager->FindExtendedAccountInfo(primary_account_info);
  CoreAccountInfo account_info_for_signin_action = primary_account_info;

  IdentitySectionParams params;
  params.title = GetProfileIdentifier(entry);

  profiles::PlaceholderAvatarIconParams icon_params = {.has_padding = true,
                                                       .has_background = false};
  params.profile_image = ui::ImageModel::FromImage(
      primary_extended_account_info.GetAvatarImage().value_or(
          entry.GetAvatarIcon(kIdentityInfoImageSize,
                              /*use_high_res_file=*/true, icon_params)));
  const subscription_eligibility::AiSubscriptionTierDisplayInfo tier_info =
      GetAvatarAiDecoration(&profile());
  if (tier_info.show_decoration) {
    params.avatar_ring = AvatarRingType::kGradient;
    params.badge_label = tier_info.badge_label;
  }

  ui::ImageModel* custom_management_image = nullptr;
  if (enterprise_util::CanShowEnterpriseBadgingForMenu(&profile())) {
    if (profile().IsChild()) {
      params.header_string = l10n_util::GetStringUTF16(IDS_MANAGED_BY_PARENT);
    } else {
      params.header_string =
          l10n_util::GetStringUTF16(IDS_PROFILE_MENU_PROFILE_MANAGED_HEADER);
      custom_management_image =
          policy::ManagementServiceFactory::GetForProfile(&profile())
              ->GetManagementIconForProfile();
    }

    params.header_action =
        base::BindRepeating(&ProfileMenuView::OnProfileManagementButtonClicked,
                            base::Unretained(this));
    if (custom_management_image) {
      params.header_image = *custom_management_image;
    } else {
      params.header_image = ui::ImageModel::FromVectorIcon(
          GetManagedUiIcon(&profile()), ui::kColorIcon);
    }
  }

  // Clarify Dasherless profile with subtitle while not adding the button.
  if (entry.IsDasherlessManagement()) {
    params.subtitle =
        l10n_util::GetStringUTF16(IDS_PROFILES_DASHER_FEATURE_DISABLED_TITLE);
    return params;
  }

  if (web_app::AppBrowserController::IsWebApp(&browser())) {
    if (!primary_account_info.email.empty()) {
      params.subtitle = base::UTF8ToUTF16(primary_account_info.email);
    }
    return params;
  }

  syncer::SyncService* service = SyncServiceFactory::GetForProfile(&profile());
  syncer::SyncService::UserActionableError error =
      syncer::SyncService::UserActionableError::kNone;
  if (service) {
    error = service->GetUserActionableError();
    // Avoid reacting to
    // syncer::SyncService::UserActionableError::kSignInNeedsUpdate in case of
    // no sync consent, as kSignInPending is handled differently below.
    if (error != syncer::SyncService::UserActionableError::kNone &&
        (error !=
             syncer::SyncService::UserActionableError::kSignInNeedsUpdate ||
         identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSync))) {
      params.subtitle =
          GetAvatarSyncErrorDescription(error, primary_account_info.email);
      params.button_text = GetSyncErrorButtonText(&profile(), error);
      params.button_action =
          base::BindRepeating(&ProfileMenuView::OnSyncErrorButtonClicked,
                              base::Unretained(this), error);
      params.avatar_ring = AvatarRingType::kDotted;
      return params;
    }
  }

  // If there are no sync user actionable errors, we can display passkey unlock
  // card if needed:
  if (error == syncer::SyncService::UserActionableError::kNone &&
      webauthn::PasskeyUnlockManager::IsPasskeyUnlockErrorUiEnabled()) {
    webauthn::PasskeyUnlockManager* passkey_unlock_manager =
        webauthn::PasskeyUnlockManagerFactory::GetForProfile(&profile());
    if (passkey_unlock_manager->ShouldDisplayErrorUi()) {
      params.subtitle = webauthn::GetPasskeyErrorProfileMenuDetails();
      params.button_text = webauthn::GetPasskeyErrorProfileMenuButtonLabel();
      params.button_action =
          base::BindRepeating(&ProfileMenuView::OnPasskeyUnlockButtonClicked,
                              base::Unretained(this));
      params.avatar_ring = AvatarRingType::kDotted;
      return params;
    }
  }

  ActionableItem button_type = ActionableItem::kSigninAccountButton;
  signin_metrics::AccessPoint access_point =
      signin_metrics::AccessPoint::kProfileMenuPrimaryButton;
  switch (signin::GetSignedInState(identity_manager)) {
    case signin::SignedInState::kSignedOut:
    case signin::SignedInState::kWebOnlySignedIn: {
      if (!signin::CanOfferSignInForPromos(profile())) {
        break;
      }
      if (from_avatar_promo_) {
        CHECK(promo_info_.type.has_value());
        CHECK_EQ(promo_info_.type.value(),
                 signin::ProfileMenuAvatarButtonPromoInfo::Type::kSigninPromo);
        access_point = signin_metrics::AccessPoint::kAvatarPillExpandPromo;
      }
      signin::AccountPreviewDataService* account_preview_data_service =
          AccountPreviewDataServiceFactory::GetForProfile(&profile());
      AccountInfo account_info_for_promos = signin::GetSingleAccountForPromos(
          identity_manager, account_preview_data_service,
          g_browser_process->local_state());
      signin_metrics::LogSignInOffered(
          access_point,
          account_info_for_promos.IsEmpty()
              ? signin_metrics::PromoAction::
                    PROMO_ACTION_NEW_ACCOUNT_NO_EXISTING_ACCOUNT
              : signin_metrics::PromoAction::PROMO_ACTION_WITH_DEFAULT);

      if (account_info_for_promos.IsEmpty()) {
        // Non-personalized signin button.
        button_type = ActionableItem::kSigninButton;
        params.subtitle = l10n_util::GetStringUTF16(
            IDS_PROFILE_MENU_SIGNIN_PROMO_DESCRIPTION_WITH_BOOKMARKS);
        params.button_text =
            l10n_util::GetStringUTF16(IDS_PROFILE_MENU_SIGNIN_PROMO_BUTTON);
        break;
      }
      // "Continue as" signin button.
      account_info_for_signin_action =
          account_info_for_promos.GetCoreAccountInfo();
      if (account_preview_data_service) {
        if (std::optional<signin::AccountPreviewDataService::
                              AccountPreviewPreference> preferred_account =
                account_preview_data_service->GetPreferredAccountForSignin();
            preferred_account.has_value() &&
            preferred_account->gaia_id == account_info_for_promos.GetGaiaId()) {
          if (std::optional<std::string> custom_subtitle =
                  signin::GetAccountPreviewProfileMenuSubtitle(
                      account_info_for_promos.GetEmail(), *preferred_account);
              custom_subtitle.has_value() && !custom_subtitle->empty()) {
            params.subtitle = base::UTF8ToUTF16(*custom_subtitle);
          }
        }
      }
      if (params.subtitle.empty()) {
        params.subtitle = l10n_util::GetStringFUTF16(
            IDS_SETTINGS_PEOPLE_ACCOUNT_AWARE_SIGNIN_ACCOUNT_ROW_SUBTITLE_WITH_EMAIL_WITH_BOOKMARKS,
            base::UTF8ToUTF16(account_info_for_promos.GetEmail()));
      }
      params.button_text = l10n_util::GetStringFUTF16(
          IDS_PROFILES_DICE_WEB_ONLY_SIGNIN_BUTTON,
          base::UTF8ToUTF16(account_info_for_promos.GetGivenName().value_or(
              account_info_for_promos.GetEmail())));
      gfx::Image account_image;
      if (std::optional<gfx::Image> maybe_avatar_image =
              account_info_for_promos.GetAvatarImage();
          !maybe_avatar_image.has_value()) {
        // No account image, use a placeholder.
        ProfileAttributesEntry* profile_attributes =
            g_browser_process->profile_manager()
                ->GetProfileAttributesStorage()
                .GetProfileAttributesWithPath(profile().GetPath());
        account_image = profile_attributes->GetAvatarIcon(
            /*size_for_placeholder_avatar=*/kIdentityImageSizeForButton,
            /*use_high_res_file=*/true,
            GetPlaceholderAvatarIconParamsVisibleAgainstColor(
                ColorProviderBrowserHelper::From(&browser())
                    ->color_provider_source()
                    ->GetColorProvider()
                    ->GetColor(ui::kColorButtonBackgroundProminent)));
      } else {
        account_image = *maybe_avatar_image;
      }
      params.button_image =
          ui::ImageModel::FromImage(profiles::GetSizedAvatarIcon(
              account_image,
              /*width=*/kIdentityImageSizeForButton,
              /*height=*/kIdentityImageSizeForButton, profiles::SHAPE_CIRCLE));
      break;
    }
    case signin::SignedInState::kSignedIn:
      if (promo_info_.type.has_value()) {
        switch (promo_info_.type.value()) {
          case signin::ProfileMenuAvatarButtonPromoInfo::Type::
              kHistorySyncPromo:
            if (from_avatar_promo_) {
              access_point = signin::kHistoryOptinAvatarPromoAccessPoint;
            }
            params.subtitle = l10n_util::GetStringFUTF16(
                IDS_PROFILE_MENU_SYNC_PROMO_SYNC_HISTORY_DESCRIPTION,
                base::UTF8ToUTF16(primary_account_info.email));
            params.button_text = l10n_util::GetStringUTF16(
                IDS_PROFILE_MENU_SYNC_PROMO_BUTTON_LABEL);
            button_type = ActionableItem::kHistorySyncButton;
            signin_metrics::LogHistorySyncOptInOffered(access_point);
            break;
          case signin::ProfileMenuAvatarButtonPromoInfo::Type::
              kBatchUploadPromo:
            params.email_subtitle =
                base::UTF8ToUTF16(primary_account_info.email);
            params.subtitle = l10n_util::GetStringUTF16(
                IDS_PROFILE_MENU_PROMO_DESCRIPTION_WITH_BATCH_UPLOAD);
            params.button_text = l10n_util::GetStringUTF16(
                IDS_PROFILE_MENU_PROMO_BUTTON_WITH_BATCH_UPLOAD);
            params.button_action = base::BindRepeating(
                &ProfileMenuView::OnBatchUploadButtonClicked,
                base::Unretained(this),
                ActionableItem::kBatchUploadAsPrimaryButton);
            break;
          case signin::ProfileMenuAvatarButtonPromoInfo::Type::
              kBatchUploadBookmarksPromo:
            params.email_subtitle =
                base::UTF8ToUTF16(primary_account_info.email);
            params.subtitle = l10n_util::GetStringUTF16(
                IDS_PROFILE_MENU_PROMO_DESCRIPTION_WITH_BATCH_UPLOAD_BOOKMARK_CLEANUP);
            params.button_text = l10n_util::GetStringUTF16(
                IDS_PROFILE_MENU_PROMO_BUTTON_WITH_BATCH_UPLOAD);
            params.button_action = base::BindRepeating(
                &ProfileMenuView::OnBatchUploadButtonClicked,
                base::Unretained(this),
                ActionableItem::kBatchUploadWithBookmarksAsPrimaryButton);
            break;
          case signin::ProfileMenuAvatarButtonPromoInfo::Type::
              kBatchUploadWindows10DepreciationPromo:
            params.email_subtitle =
                base::UTF8ToUTF16(primary_account_info.email);
            // Note: Sync promo does not explicitly mention "sync" but invites
            // the user to back-up their data. It is fine to be used here.
            params.subtitle = l10n_util::GetStringUTF16(
                IDS_PROFILE_MENU_DESCRIPTION_WITH_SYNC_PROMO);
            params.button_text = l10n_util::GetStringUTF16(
                IDS_PROFILE_MENU_BUTTON_LABEL_WITH_SYNC_PROMO);
            params.button_action = base::BindRepeating(
                &ProfileMenuView::OnBatchUploadButtonClicked,
                base::Unretained(this),
                ActionableItem::
                    kBatchUploadWindows10DepreciationAsPrimaryButton);
            break;
          case signin::ProfileMenuAvatarButtonPromoInfo::Type::kSigninPromo:
            NOTREACHED() << "This promo type is not possible when signed in.";
        }
      } else {
        // No button.
        params.email_subtitle = base::UTF8ToUTF16(primary_account_info.email);
      }
      break;
    case signin::SignedInState::kSyncing:
      // No button.
      params.email_subtitle = base::UTF8ToUTF16(primary_account_info.email);
      break;
    case signin::SignedInState::kSignInPending:
    // Only reachable when the sync service is not available, so it is treated
    // as `kSignInPending`.
    case signin::SignedInState::kSyncPaused:
      button_type = ActionableItem::kSigninReauthButton;
      params.subtitle = l10n_util::GetStringFUTF16(
          IDS_SETTINGS_PENDING_STATE_DESCRIPTION,
          base::UTF8ToUTF16(primary_account_info.email));
      params.button_text = l10n_util::GetStringUTF16(GetSyncErrorButtonStringId(
          syncer::SyncService::UserActionableError::kSignInNeedsUpdate,
          /*support_title_case=*/true));
      params.avatar_ring = AvatarRingType::kDotted;
      signin_metrics::LogSigninPendingOffered(access_point);
      break;
  }

  // Sets the default action if needed - if a button text was explicitly set and
  // no prior action was set.
  if (!params.button_text.empty() && params.button_action.is_null()) {
    params.button_action = base::BindRepeating(
        &ProfileMenuView::OnSigninButtonClicked, base::Unretained(this),
        account_info_for_signin_action, button_type, access_point);
  }

  return params;
}

void ProfileMenuView::BuildIdentityWithCallToAction() {
  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile().GetPath());
  if (!entry) {
    // May happen if the profile is being deleted. https://crbug.com/40667165
    return;
  }

  SetProfileIdentityWithCallToAction(GetIdentitySectionParams(*entry));
}

void ProfileMenuView::MaybeBuildBatchUploadButton() {
  if (promo_info_.local_data_count == 0) {
    return;
  }

  AddFeatureButton(
      l10n_util::GetPluralStringFUTF16(IDS_PROFILE_MENU_BATCH_UPLOAD_BUTTON,
                                       promo_info_.local_data_count),
      base::BindRepeating(&ProfileMenuView::OnBatchUploadButtonClicked,
                          base::Unretained(this),
                          ActionableItem::kBatchUploadButton),
      features::IsRoundedIconsEnabled() ? vector_icons::kCloudUploadIcon
                                        : vector_icons::kSaveCloudOldIcon);
}

void ProfileMenuView::BuildAutofillSettingsButton() {
  CHECK(!profile().IsGuestSession());

  int message_id = IDS_PROFILE_MENU_AUTOFILL_SETTINGS_BUTTON;
  const gfx::VectorIcon& icon = features::IsRoundedIconsEnabled()
                                    ? vector_icons::kPasswordManagerIcon
                                    : vector_icons::kPasswordManagerOldIcon;

  AddFeatureButton(l10n_util::GetStringUTF16(message_id),
                   base::BindRepeating(
                       &ProfileMenuView::OnYourSavedInfoSettingsButtonClicked,
                       base::Unretained(this)),
                   icon);
}

void ProfileMenuView::BuildCustomizeProfileButton() {
  CHECK(!profile().IsGuestSession());
  AddFeatureButton(
      l10n_util::GetStringUTF16(IDS_PROFILE_MENU_CUSTOMIZE_PROFILE_BUTTON),
      base::BindRepeating(&ProfileMenuView::OnEditProfileButtonClicked,
                          base::Unretained(this)),
      features::IsRoundedIconsEnabled()
          ? kEditIcon
          : vector_icons::kEditChromeRefreshOldIcon);
}

void ProfileMenuView::MaybeBuildChromeAccountSettingsButton() {
  CHECK(!profile().IsGuestSession());

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(&profile());

  if (!identity_manager) {
    return;
  }

  // Show the settings button only when signed in to Chrome or pending sign in.
  switch (signin::GetSignedInState(identity_manager)) {
    case signin::SignedInState::kSignInPending:
    case signin::SignedInState::kSignedIn:
      break;
    case signin::SignedInState::kSyncPaused:
    case signin::SignedInState::kSignedOut:
    case signin::SignedInState::kWebOnlySignedIn:
    case signin::SignedInState::kSyncing:
      return;
  }

  AddFeatureButton(
      l10n_util::GetStringUTF16(IDS_PROFILE_MENU_ACCOUNT_SETTINGS_BUTTON),
      base::BindRepeating(&ProfileMenuView::OnAccountSettingsButtonClicked,
                          base::Unretained(this)),
      features::IsRoundedIconsEnabled()
          ? vector_icons::kSettingsIcon
          : vector_icons::kSettingsChromeRefreshOldIcon);
}

void ProfileMenuView::MaybeBuildChromeAccountSettingsButtonWithSync() {
  CHECK(!profile().IsGuestSession());

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(&profile());

  if (!identity_manager) {
    return;
  }

  // Show the settings button when signed in to Chrome or to the web, or if
  // signin is disallowed.
  const bool should_show_settings_button =
      !identity_manager->GetExtendedAccountInfoForAccountsWithRefreshToken()
           .empty() ||
      !profile().GetPrefs()->GetBoolean(prefs::kSigninAllowed);
  if (!should_show_settings_button) {
    return;
  }

  int message_id = IDS_PROFILE_MENU_OPEN_ACCOUNT_SETTINGS;
  const gfx::VectorIcon* icon =
      &(features::IsRoundedIconsEnabled()
            ? vector_icons::kSettingsIcon
            : vector_icons::kSettingsChromeRefreshOldIcon);
  if (signin::GetSignedInState(identity_manager) ==
      signin::SignedInState::kSyncing) {
    // Indicates clearly that Sync is ON.
    message_id = IDS_PROFILES_OPEN_SYNC_SETTINGS_BUTTON;
    icon = &(features::IsRoundedIconsEnabled() ? vector_icons::kSyncIcon
                                               : kSyncChromeRefreshOldIcon);
  }

  AddFeatureButton(
      l10n_util::GetStringUTF16(message_id),
      base::BindRepeating(&ProfileMenuView::OnSyncSettingsButtonClicked,
                          base::Unretained(this)),
      *icon);
}

void ProfileMenuView::MaybeBuildGoogleServicesSettingsButton() {
  CHECK(!profile().IsGuestSession());

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(&profile());

  if (!identity_manager) {
    return;
  }

  // Show the services settings button  if signin is disallowed.
  if (profile().GetPrefs()->GetBoolean(prefs::kSigninAllowed)) {
    return;
  }
  AddFeatureButton(
      l10n_util::GetStringUTF16(IDS_PROFILE_MENU_OPEN_ACCOUNT_SETTINGS),
      base::BindRepeating(
          &ProfileMenuView::OnGoogleServicesSettingsButtonClicked,
          base::Unretained(this)),
      features::IsRoundedIconsEnabled()
          ? vector_icons::kSettingsIcon
          : vector_icons::kSettingsChromeRefreshOldIcon);
}

void ProfileMenuView::MaybeBuildManageGoogleAccountButton() {
  CHECK(!profile().IsGuestSession());
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(&profile());
  if (!identity_manager) {
    return;
  }

  switch (signin::GetSignedInState(identity_manager)) {
    case signin::SignedInState::kSignInPending:
    case signin::SignedInState::kSyncPaused:
    case signin::SignedInState::kSignedOut:
    case signin::SignedInState::kWebOnlySignedIn:
      // Do not show the button.
      return;
    case signin::SignedInState::kSignedIn:
    case signin::SignedInState::kSyncing:
      // Show the button.
      break;
  }

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  // The Google G icon needs to be shrunk, so it won't look too big compared
  // to the other icons.
  AddFeatureButton(
      l10n_util::GetStringUTF16(IDS_SETTINGS_MANAGE_GOOGLE_ACCOUNT),
      base::BindRepeating(&ProfileMenuView::OnManageGoogleAccountButtonClicked,
                          base::Unretained(this)),
      vector_icons::kGoogleGLogoIcon,
      /*icon_to_image_ratio=*/0.75f);
#else
  AddFeatureButton(
      l10n_util::GetStringUTF16(IDS_SETTINGS_MANAGE_GOOGLE_ACCOUNT),
      base::BindRepeating(&ProfileMenuView::OnManageGoogleAccountButtonClicked,
                          base::Unretained(this)),
      features::IsRoundedIconsEnabled() ? vector_icons::kTuneIcon
                                        : vector_icons::kFilterOldIcon);
#endif
}

void ProfileMenuView::MaybeBuildCloseBrowsersButton() {
  const int window_count = CountBrowsersFor(&profile());
  base::RepeatingClosure callback = base::BindRepeating(
      &ProfileMenuView::OnExitProfileButtonClicked, base::Unretained(this));
  int button_title_id = IDS_PROFILE_MENU_CLOSE_PROFILE_X_WINDOWS_BUTTON;

  if (profile().IsGuestSession()) {
    button_title_id = IDS_GUEST_PROFILE_MENU_CLOSE_X_WINDOWS_BUTTON;
  } else {
    // Show the button only if the current profile has multiple windows open.
    if (window_count <= 1) {
      return;
    }

    // And there are multiple profiles open.
    std::vector<Profile*> loaded_profiles =
        g_browser_process->profile_manager()->GetLoadedProfiles();
    Profile* profile_ptr = &profile();
    bool other_profile_open =
        std::any_of(loaded_profiles.begin(), loaded_profiles.end(),
                    [profile_ptr](Profile* loaded_profile) {
                      if (loaded_profile == profile_ptr) {
                        return false;
                      }
                      return CountBrowsersFor(loaded_profile) > 0;
                    });
    if (!other_profile_open) {
      return;
    }
  }

  AddFeatureButton(
      l10n_util::GetPluralStringFUTF16(button_title_id, window_count),
      std::move(callback),
      features::IsRoundedIconsEnabled()
          ? vector_icons::kCloseIcon
          : vector_icons::kCloseChromeRefreshOldIcon);
}

void ProfileMenuView::MaybeBuildSignoutButton() {
  CHECK(!profile().IsGuestSession());
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(&profile());
  if (!identity_manager) {
    return;
  }

  const bool hide_signout_button_for_managed_profiles =
      enterprise_util::UserAcceptedAccountManagement(&profile());

  const bool add_sign_out_button =
      HasUnconstentedProfile(&profile()) &&
      !identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSync) &&
      !hide_signout_button_for_managed_profiles;
  if (!add_sign_out_button) {
    return;
  }

  std::u16string signout_button_text;
  // Note: Sign out button is only added if there is a signed profile with no
  // sync consent, so there is no need to check these conditions for the sign in
  // pending state.
  const bool signin_pending =
      identity_manager->HasAccountWithRefreshTokenInPersistentErrorState(
          identity_manager->GetPrimaryAccountId(signin::ConsentLevel::kSignin));
  signout_button_text = l10n_util::GetStringUTF16(
      signin_pending ? IDS_PROFILE_MENU_SIGN_OUT_WHEN_SIGNIN_PENDING
                     : IDS_PROFILE_MENU_SIGN_OUT);
  AddFeatureButton(
      signout_button_text,
      base::BindRepeating(&ProfileMenuView::OnSignoutButtonClicked,
                          base::Unretained(this)),
      features::IsRoundedIconsEnabled() ? kLogoutIcon : kLogoutOldIcon);
}

void ProfileMenuView::BuildFeatureButtons() {
  CHECK(!profile().IsGuestSession());
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  MaybeBuildCrossDeviceSigninButton();
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(&profile());
  // May add the button asynchronously, order is not be guaranteed.
  MaybeBuildBatchUploadButton();
  BuildAutofillSettingsButton();
  MaybeBuildManageGoogleAccountButton();
  BuildCustomizeProfileButton();
  (!identity_manager ||
   !identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSync))
      ? MaybeBuildChromeAccountSettingsButton()
      : MaybeBuildChromeAccountSettingsButtonWithSync();
  MaybeBuildGoogleServicesSettingsButton();
  MaybeBuildCloseBrowsersButton();
  MaybeBuildSignoutButton();
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
void ProfileMenuView::MaybeBuildCrossDeviceSigninButton() {
  if (ShouldStartShowingCrossDeviceSigninPromo(
          CrossDeviceSigninPromoEntryPoint::kProfileMenu, &profile())) {
    user_education::DisplayNewBadge display_new_badge;
    if (switches::kCrossDeviceSigninFromDesktopNewBadge.Get()) {
      display_new_badge = UserEducationService::MaybeShowNewBadge(
          &profile(), switches::kCrossDeviceSigninFromDesktop);
    }

    AddFeatureButton(
        l10n_util::GetStringUTF16(
            IDS_PROFILE_MENU_SIGNIN_ON_PHONE_BUTTON_LABEL),
        base::BindRepeating(&ProfileMenuView::OnCrossDeviceSigninButtonClicked,
                            base::Unretained(this)),
        kMobileIcon,
        /*icon_to_image_ratio=*/1.0f, display_new_badge);
  }
}

void ProfileMenuView::OnCrossDeviceSigninButtonClicked() {
  UserEducationService::MaybeNotifyNewBadgeFeatureUsed(
      &profile(), switches::kCrossDeviceSigninFromDesktop);

  OnActionableItemClicked(ActionableItem::kSigninOnPhoneButton);
  if (!perform_menu_actions()) {
    return;
  }
  BrowserWindowInterface* browser_ptr = &browser();
  GetWidget()->CloseWithReason(views::Widget::ClosedReason::kUnspecified);
  OpenSigninToPhoneQrCodeBubble(browser_ptr,
                                CrossDeviceSigninPromoEntryPoint::kProfileMenu,
                                base::DoNothing());
}

void ProfileMenuView::MaybeBuildSwitchAccountButton() {
  CHECK(!profile().IsGuestSession());
  signin::AccountSwitchingManager* account_switching_manager =
      AccountSwitchingManagerFactory::GetForProfile(&profile());
  if (!account_switching_manager) {
    return;
  }

  std::optional<AccountInfo> target_account =
      account_switching_manager->GetSwitchBackTargetAccount();
  if (!target_account.has_value()) {
    return;
  }

  AddProfileManagementFeatureButton(
      features::IsRoundedIconsEnabled() ? vector_icons::kUndoIcon
                                        : vector_icons::kUndoOldIcon,
      signin::GetAccountSwitchingProfileMenuButtonLabel(
          target_account->GetEmail()),
      base::BindRepeating(&ProfileMenuView::OnSwitchAccountButtonClicked,
                          base::Unretained(this)));
  signin::RecordAccountSwitchingSwitchBackEvent(
      signin::AccountSwitchingSwitchBackEvent::kRowShown);
}

void ProfileMenuView::OnSwitchAccountButtonClicked() {
  OnActionableItemClicked(ActionableItem::kSwitchAccountButton);
  if (!perform_menu_actions()) {
    return;
  }
  // Closing the menu may delete `this`.
  BrowserWindowInterface* browser_ptr = &browser();
  Profile* profile_ptr = &profile();
  GetWidget()->CloseWithReason(views::Widget::ClosedReason::kUnspecified);
  signin::AccountSwitchingManager* account_switching_manager =
      AccountSwitchingManagerFactory::GetForProfile(profile_ptr);
  SigninViewController* signin_view_controller =
      SigninViewController::From(browser_ptr);
  if (!account_switching_manager || !signin_view_controller) {
    signin::RecordAccountSwitchingSwitchBackConfirmationDialogEvent(
        signin::AccountSwitchingSwitchBackConfirmationDialogEvent::
            kNotDisplayed);
    return;
  }

  std::optional<AccountInfo> target_account =
      account_switching_manager->GetSwitchBackTargetAccount();
  if (!target_account.has_value()) {
    signin::RecordAccountSwitchingSwitchBackConfirmationDialogEvent(
        signin::AccountSwitchingSwitchBackConfirmationDialogEvent::
            kNotDisplayed);
    return;
  }

  signin_view_controller->ShowAccountSwitchingSwitchBackConfirmationDialog(
      target_account->GetCoreAccountInfo(),
      base::BindOnce(
          [](base::WeakPtr<Profile> profile) {
            if (!profile) {
              return;
            }
            if (signin::AccountSwitchingManager* manager =
                    AccountSwitchingManagerFactory::GetForProfile(
                        profile.get())) {
              manager->SwitchBackAccount();
            }
          },
          profile_ptr->GetWeakPtr()));
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

void ProfileMenuView::GetProfilesForOtherProfilesSection(
    std::vector<ProfileAttributesEntry*>& available_profiles) const {
  CHECK(!profile().IsGuestSession());
#if BUILDFLAG(IS_MAC)
  const bool is_regular_web_app =
      web_app::AppBrowserController::IsWebApp(&browser()) &&
      web_app::AppBrowserController::From(&browser())->app_id() !=
          ash::kPasswordManagerAppId;
  std::set<base::FilePath> available_profile_paths;
  if (is_regular_web_app) {
    available_profile_paths =
        AppShimRegistry::Get()->GetInstalledProfilesForApp(
            web_app::AppBrowserController::From(&browser())->app_id());
  }
#endif

  auto profile_entries = g_browser_process->profile_manager()
                             ->GetProfileAttributesStorage()
                             .GetAllProfilesAttributesSortedByNameWithCheck();
  for (ProfileAttributesEntry* profile_entry : profile_entries) {
    // The current profile is excluded.
    if (profile_entry->GetPath() == profile().GetPath()) {
      continue;
    }
    if (profile_entry->IsOmitted()) {
      continue;
    }

#if BUILDFLAG(IS_MAC)
    if (is_regular_web_app &&
        !available_profile_paths.contains(profile_entry->GetPath())) {
      continue;
    }
#endif

    available_profiles.push_back(profile_entry);
  }
}

void ProfileMenuView::BuildOtherProfilesSection(
    const std::vector<ProfileAttributesEntry*>& available_profiles) {
  for (ProfileAttributesEntry* profile_entry : available_profiles) {
    ui::ImageModel avatar_image =
        ui::ImageModel::FromImage(profile_entry->GetAvatarIcon(
            kOtherProfileImageSize,
            /*use_high_res_file=*/true,
            GetPlaceholderAvatarIconParamsVisibleAgainstColor(
                ColorProviderBrowserHelper::From(&browser())
                    ->color_provider_source()
                    ->GetColorProvider()
                    ->GetColor(ui::kColorMenuBackground))));
    std::u16string name = profile_entry->GetName();
    std::u16string extra_accessible_text;
    if (GetAvatarAiDecorationForTier(profile_entry->GetAiSubscriptionTier())
            .show_decoration) {
      avatar_image =
          ui::ImageModel::FromImageSkia(AddLinearGradientRingToAvatar(
              avatar_image,
              *ColorProviderBrowserHelper::From(&browser())
                   ->color_provider_source()
                   ->GetColorProvider(),
              kOtherProfileImageSize));
      if (!name.empty()) {
        extra_accessible_text =
            l10n_util::GetStringUTF16(IDS_PROFILE_AVATAR_AI_MEMBERSHIP);
      }
    } else {
      avatar_image = ProfileMenuViewBase::GetCircularSizedImage(
          avatar_image, kOtherProfileImageSize);
    }
    AddAvailableProfile(
        avatar_image, name,
        /*is_guest=*/false,
        base::BindRepeating(&ProfileMenuView::OnOtherProfileSelected,
                            base::Unretained(this), profile_entry->GetPath()),
        extra_accessible_text);
  }
}

void ProfileMenuView::BuildProfileManagementFeatureButtons() {
  CHECK(!profile().IsGuestSession());

  AddProfileManagementFeaturesSeparator();

  if (profiles::IsProfileCreationAllowed()) {
    AddProfileManagementFeatureButton(
        features::IsRoundedIconsEnabled() ? kPersonAddIcon
                                          : kAccountAddChromeRefreshOldIcon,
        l10n_util::GetStringUTF16(IDS_PROFILE_MENU_ADD_PROFILE),
        base::BindRepeating(&ProfileMenuView::OnAddNewProfileButtonClicked,
                            base::Unretained(this)));
  }

  if (profiles::IsGuestModeEnabled(profile()) &&
      !web_app::AppBrowserController::IsWebApp(&browser())) {
    AddProfileManagementFeatureButton(
        features::IsRoundedIconsEnabled() ? kAccountBoxIcon
                                          : kAccountBoxOldIcon,
        l10n_util::GetStringUTF16(IDS_PROFILE_MENU_OPEN_GUEST_PROFILE),
        base::BindRepeating(&ProfileMenuView::OnGuestProfileButtonClicked,
                            base::Unretained(this)));
  }

  AddProfileManagementFeatureButton(
      features::IsRoundedIconsEnabled() ? kManageAccountsIcon
                                        : kAccountManageChromeRefreshOldIcon,
      l10n_util::GetStringUTF16(IDS_PROFILE_MENU_MANAGE_PROFILES),
      base::BindRepeating(&ProfileMenuView::OnManageProfilesButtonClicked,
                          base::Unretained(this)));

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  MaybeBuildSwitchAccountButton();
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
}
