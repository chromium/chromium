// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/settings_private/prefs_util.h"

#include <memory>
#include <string_view>

#include "ash/constants/ash_pref_names.h"
#include "ash/constants/ash_switches.h"
#include "base/no_destructor.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "build/chromeos_buildflags.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/autofill/generated_find_and_fill_with_gemini_pref.h"
#include "chrome/browser/autofill/generated_offers_and_loyalty_cards_pref.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/browser_process_platform_part.h"
#include "chrome/browser/content_settings/generated_cookie_prefs.h"
#include "chrome/browser/content_settings/generated_javascript_optimizer_pref.h"
#include "chrome/browser/content_settings/generated_permission_prompting_behavior_pref.h"
#include "chrome/browser/extensions/api/settings_private/generated_prefs.h"
#include "chrome/browser/extensions/api/settings_private/generated_prefs_factory.h"
#include "chrome/browser/extensions/settings_api_helpers.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/metrics/profile_pref_names.h"
#include "chrome/browser/nearby_sharing/common/nearby_share_prefs.h"
#include "chrome/browser/new_tab_page/prefs/ntp_pref_names.h"
#include "chrome/browser/password_manager/generated_password_leak_detection_pref.h"
#include "chrome/browser/prefs/session_startup_pref.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/safe_browsing/generated_security_settings_bundle_pref.h"
#include "chrome/browser/safe_browsing/settings/generated_safe_browsing_pref.h"
#include "chrome/browser/ssl/generated_https_first_mode_pref.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_prefs.h"
#include "chrome/browser/ui/safety_hub/safety_hub_prefs.h"
#include "chrome/browser/ui/tabs/tab_strip_prefs.h"
#include "chrome/browser/ui/toolbar/toolbar_pref_names.h"
#include "chrome/common/extensions/api/settings_private.h"
#include "chrome/common/pref_names.h"
#include "components/autofill/core/common/autofill_prefs.h"
#include "components/bookmarks/common/bookmark_pref_names.h"
#include "components/browsing_data/core/pref_names.h"
#include "components/commerce/core/pref_names.h"
#include "components/component_updater/pref_names.h"
#include "components/compose/buildflags.h"
#include "components/content_settings/core/common/pref_names.h"
#include "components/contextual_search/pref_names.h"
#include "components/contextual_tasks/public/prefs.h"
#include "components/drive/drive_pref_names.h"
#include "components/embedder_support/pref_names.h"
#include "components/language/core/browser/pref_names.h"
#include "components/live_caption/pref_names.h"
#include "components/media_router/common/pref_names.h"
#include "components/omnibox/browser/omnibox_prefs.h"
#include "components/optimization_guide/core/feature_registry/feature_keys.h"
#include "components/optimization_guide/core/feature_registry/feature_registration.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/payments/core/payment_prefs.h"
#include "components/performance_manager/public/user_tuning/prefs.h"
#include "components/permissions/pref_names.h"
#include "components/personal_context/core/personal_context_prefs.h"
#include "components/prefs/pref_service.h"
#include "components/privacy_sandbox/privacy_sandbox_prefs.h"
#include "components/proxy_config/proxy_config_pref_names.h"
#include "components/safe_browsing/core/common/safe_browsing_prefs.h"
#include "components/saved_tab_groups/public/pref_names.h"
#include "components/search_engines/default_search_manager.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/skills/public/skills_prefs.h"
#include "components/spellcheck/browser/pref_names.h"
#include "components/supervised_user/core/common/pref_names.h"
#include "components/themes/pref_names.h"
#include "components/translate/core/browser/translate_pref_names.h"
#include "components/translate/core/browser/translate_prefs.h"
#include "components/unified_consent/pref_names.h"
#include "components/universal_optout/prefs.h"
#include "components/url_formatter/url_fixer.h"
#include "components/web_distiller/core/pref_names.h"
#include "extensions/browser/extension_pref_value_map.h"
#include "extensions/browser/extension_pref_value_map_factory.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_system.h"
#include "extensions/browser/management_policy.h"
#include "extensions/common/extension.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_features.h"
#include "ash/constants/ash_login_pref_names.h"
#include "ash/constants/ash_pref_names.h"
#include "ash/constants/ash_switches.h"
#include "ash/public/cpp/ambient/ambient_prefs.h"
#include "base/check_deref.h"
#include "base/feature_list.h"
#include "chrome/browser/ash/app_restore/full_restore_prefs.h"
#include "chrome/browser/ash/bruschetta/bruschetta_pref_names.h"
#include "chrome/browser/ash/crostini/crostini_pref_names.h"
#include "chrome/browser/ash/guest_os/guest_os_pref_names.h"
#include "chrome/browser/ash/ownership/owner_settings_service_ash.h"
#include "chrome/browser/ash/ownership/owner_settings_service_ash_factory.h"
#include "chrome/browser/ash/policy/core/browser_policy_connector_ash.h"
#include "chrome/browser/ash/profiles/profile_helper.h"
#include "chrome/browser/ash/settings/supervised_user_cros_settings_provider.h"
#include "chrome/browser/extensions/api/settings_private/chromeos_resolve_time_zone_by_geolocation_method_short.h"
#include "chrome/browser/extensions/api/settings_private/chromeos_resolve_time_zone_by_geolocation_on_off.h"
#include "chrome/browser/extensions/api/settings_private/generated_time_zone_pref_base.h"
#include "chrome/browser/policy/profile_policy_connector.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_helper.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_types.h"
#include "chromeos/ash/components/install_attributes/install_attributes.h"
#include "chromeos/ash/components/settings/cros_settings.h"
#include "chromeos/ash/components/settings/cros_settings_names.h"
#include "chromeos/ash/components/tether/pref_names.h"
#include "chromeos/ash/components/timezone/timezone_util.h"
#include "chromeos/ash/experiences/arc/arc_prefs.h"
#include "chromeos/components/quick_answers/public/cpp/quick_answers_prefs.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/session_manager/core/session.h"
#include "components/session_manager/core/session_manager.h"
#include "components/user_manager/user.h"
#include "components/user_manager/user_manager.h"
#include "ui/events/ash/pref_names.h"
#endif

#if !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/toasts/toast_features.h"  // nogncheck
#endif

namespace {

#if BUILDFLAG(IS_CHROMEOS)
bool IsPrivilegedCrosSetting(std::string_view pref_name) {
  // Cros settings are considered privileged and are either policy
  // controlled or owner controlled.
  return ash::CrosSettings::IsCrosSettings(pref_name);
}

bool IsRestrictedCrosSettingForChildUser(Profile* profile,
                                         std::string_view pref_name) {
  if (!profile->IsChild()) {
    return false;
  }

  return ash::CrosSettings::Get()
      ->supervised_user_cros_settings_provider()
      ->HandlesSetting(pref_name);
}

const base::Value* GetRestrictedCrosSettingValueForChildUser(
    Profile* profile,
    std::string_view pref_name) {
  // Make sure that profile belongs to a child and the preference is
  // pre-set.
  CHECK(IsRestrictedCrosSettingForChildUser(profile, pref_name),
        base::NotFatalUntil::M161);

  return ash::CrosSettings::Get()
      ->supervised_user_cros_settings_provider()
      ->Get(pref_name);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

bool IsSettingReadOnly(const std::string& pref_name) {
  // download.default_directory is used to display the directory location and
  // for policy indicators, but should not be changed directly.
  if (pref_name == prefs::kDownloadDefaultDirectory) {
    return true;
  }

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID) || \
    BUILDFLAG(IS_CHROMEOS)
  // Changing this pref value is protected by reauthentication.
  if (pref_name ==
      autofill::prefs::kAutofillAiReauthBeforeViewingSensitiveData) {
    return true;
  }
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID) ||
        // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_CHROMEOS)
  // System timezone is never directly changeable by the user.
  if (pref_name == ash::kSystemTimezone) {
    return ash::switches::IsPerUserTimezoneEnabled();
  }
  // enable_screen_lock and pin_unlock_autosubmit_enabled
  // must be changed through the quickUnlockPrivate API.
  if (pref_name == ash::prefs::kEnableAutoScreenLock ||
      pref_name == ash::prefs::kPinUnlockAutosubmitEnabled) {
    return true;
  }

  // `kAllowedLocalAuthfactors` is never directly changeable by the user.
  if (pref_name == ash::prefs::kAllowedLocalAuthFactors) {
    return true;
  }

  // `kLocalUserFilesAllowed` mirrors the LocalUserFilesAllowed policy in the
  // device-global Local State and is read by every user's VolumeManager. The
  // Settings UI only displays it; it is never directly changeable by a user.
  if (pref_name == ash::prefs::kLocalUserFilesAllowed) {
    return true;
  }

#endif
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
  // Can be changed only from C++ after successful re-auth.
  if (pref_name ==
      password_manager::prefs::kBiometricAuthenticationBeforeFilling) {
    return true;
  }
#endif
  return false;
}

#if BUILDFLAG(IS_CHROMEOS)
// Whether `profile` may write the device-global Local State pref
// `kLocalStateDevicePeripheralDataAccessEnabled`. The Local State pref is
// only authoritative on enterprise-enrolled devices (consumer devices use the
// owner-signed CrosSetting), and only the primary regular user's non-OTR
// profile may change it — rejecting Guest, Managed Guest, Kiosk, Child,
// secondary, off-the-record, and non-user profiles (sign-in, lock screen).
bool CanProfileWriteDevicePeripheralDataAccessPref(Profile* profile) {
  if (!ash::InstallAttributes::IsInitialized() ||
      !ash::InstallAttributes::Get()->IsEnterpriseManaged()) {
    return false;
  }
  if (!profile->IsRegularProfile() || !ash::IsUserBrowserContext(profile)) {
    return false;
  }
  const user_manager::User* user =
      ash::BrowserContextHelper::Get()->GetUserByBrowserContext(profile);
  return user && user->GetType() == user_manager::UserType::kRegular &&
         user_manager::UserManager::Get()->IsPrimaryUser(user);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

}  // namespace

namespace extensions {

namespace settings_api = api::settings_private;

PrefsUtil::PrefsUtil(Profile* profile) : profile_(profile) {}

PrefsUtil::~PrefsUtil() = default;

const PrefsUtil::TypedPrefMap& PrefsUtil::GetAllowlistedKeys() {
  static const base::NoDestructor<TypedPrefMap> s_allowlist({
      // Miscellaneous
      {::embedder_support::kAlternateErrorPagesEnabled,
       settings_api::PrefType::kBoolean},
      {autofill::prefs::kAutofillProfileEnabled,
       settings_api::PrefType::kBoolean},
      {autofill::prefs::kAutofillTypesBlocked, settings_api::PrefType::kList},
      {autofill::prefs::kAutofillCreditCardEnabled,
       settings_api::PrefType::kBoolean},
      {autofill::prefs::kAutofillEmailVerificationEnabled,
       settings_api::PrefType::kBoolean},
      {autofill::prefs::kAutofillEmailVerificationState,
       settings_api::PrefType::kDictionary},
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
      {autofill::prefs::kAutofillPaymentMethodsMandatoryReauth,
       settings_api::PrefType::kBoolean},
      {autofill::prefs::kAutofillAiReauthBeforeViewingSensitiveData,
       settings_api::PrefType::kBoolean},
#endif
      {autofill::prefs::kAutofillPaymentCvcStorage,
       settings_api::PrefType::kBoolean},
      {autofill::prefs::kAutofillPaymentCardBenefits,
       settings_api::PrefType::kBoolean},
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
      {autofill::prefs::kAutofillBnplEnabled, settings_api::PrefType::kBoolean},
      {autofill::prefs::kAutofillAiIdentityEntitiesEnabled,
       settings_api::PrefType::kBoolean},
      {autofill::prefs::kAutofillAiShoppingEntitiesEnabled,
       settings_api::PrefType::kBoolean},
      {autofill::prefs::kAutofillAiOptInStatus,
       settings_api::PrefType::kBoolean},
      {autofill::prefs::kAutofillAiTravelEntitiesEnabled,
       settings_api::PrefType::kBoolean},
      {personal_context::prefs::kPersonalContextInAutofillSettingsToggleStatus,
       settings_api::PrefType::kBoolean},
      {autofill::kGeneratedFindAndFillWithGeminiPref,
       settings_api::PrefType::kBoolean},
      {autofill::kGeneratedOffersAndLoyaltyCardsPref,
       settings_api::PrefType::kBoolean},
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)
      {payments::kCanMakePaymentEnabled, settings_api::PrefType::kBoolean},
      {autofill::prefs::kAutofillGmailOtpFillingEnabled,
       settings_api::PrefType::kBoolean},
      {bookmarks::prefs::kShowBookmarkBar, settings_api::PrefType::kBoolean},
      {bookmarks::prefs::kBookmarkBarVisibilityState,
       settings_api::PrefType::kNumber},
      {bookmarks::prefs::kShowTabGroupsInBookmarkBar,
       settings_api::PrefType::kBoolean},
      {::prefs::kSidePanelHorizontalAlignment,
       settings_api::PrefType::kBoolean},
      {::prefs::kSidePanelAlignmentOverrides,
       settings_api::PrefType::kDictionary},
      {::prefs::kVerticalTabsEnabled, settings_api::PrefType::kBoolean},
      {::prefs::kVerticalTabsExpandOnHoverEnabled,
       settings_api::PrefType::kBoolean},
      {::prefs::kTabSearchPinnedToTabstrip, settings_api::PrefType::kBoolean},
      {::prefs::kTabScrollButtonsPinnedToTabstrip,
       settings_api::PrefType::kBoolean},
      {::prefs::kOrganizerPanelPinnedToTabstrip,
       settings_api::PrefType::kBoolean},
      {::prefs::kEverythingMenuPinnedToTabstrip,
       settings_api::PrefType::kBoolean},
      {tab_groups::prefs::kAutoPinNewTabGroups,
       settings_api::PrefType::kBoolean},

#if BUILDFLAG(IS_LINUX)
      {::prefs::kUseCustomChromeFrame, settings_api::PrefType::kBoolean},
#endif
      {::prefs::kShowHomeButton, settings_api::PrefType::kBoolean},
      {contextual_search::kDriveConsentState, settings_api::PrefType::kNumber},
      {::prefs::kShowForwardButton, settings_api::PrefType::kBoolean},
      {::prefs::kPinContextualTaskButton, settings_api::PrefType::kBoolean},
      {::prefs::kPinSplitTabButton, settings_api::PrefType::kBoolean},
      {::prefs::kSplitViewDragAndDropEnabled, settings_api::PrefType::kBoolean},

      // Appearance settings.
      {::prefs::kCtrlTabMru, settings_api::PrefType::kBoolean},
      {::prefs::kCurrentThemeID, settings_api::PrefType::kString},
      {::prefs::kPinnedActions, settings_api::PrefType::kList},
      {themes::kPolicyThemeColor, settings_api::PrefType::kNumber},
#if BUILDFLAG(IS_LINUX)
      {::prefs::kSystemTheme, settings_api::PrefType::kNumber},
#endif
      {::prefs::kHomePage, settings_api::PrefType::kUrl},
      {::prefs::kHomePageIsNewTabPage, settings_api::PrefType::kBoolean},
      {::prefs::kWebKitDefaultFixedFontSize, settings_api::PrefType::kNumber},
      {::prefs::kWebKitDefaultFontSize, settings_api::PrefType::kNumber},
      {::prefs::kWebKitMinimumFontSize, settings_api::PrefType::kNumber},
      {::prefs::kWebKitFixedFontFamily, settings_api::PrefType::kString},
      {::prefs::kWebKitSansSerifFontFamily, settings_api::PrefType::kString},
      {::prefs::kWebKitMathFontFamily, settings_api::PrefType::kString},
      {::prefs::kWebKitSerifFontFamily, settings_api::PrefType::kString},
      {::prefs::kWebKitStandardFontFamily, settings_api::PrefType::kString},
      {::prefs::kDefaultCharset, settings_api::PrefType::kString},
#if BUILDFLAG(IS_MAC)
      {::prefs::kWebkitTabsToLinks, settings_api::PrefType::kBoolean},
      {::prefs::kConfirmToQuitEnabled, settings_api::PrefType::kBoolean},
      {::prefs::kGlassFrameEnabled, settings_api::PrefType::kBoolean},
#endif
      {prefs::kHoverCardImagesEnabled, settings_api::PrefType::kBoolean},
      {prefs::kHoverCardMemoryUsageEnabled, settings_api::PrefType::kBoolean},

      // On startup.
      {::prefs::kRestoreOnStartup, settings_api::PrefType::kNumber},
      {::prefs::kURLsToRestoreOnStartup, settings_api::PrefType::kList},

      // Downloads settings.
      {::prefs::kDownloadDefaultDirectory, settings_api::PrefType::kString},
      {::prefs::kPromptForDownload, settings_api::PrefType::kBoolean},
      {drive::prefs::kDisableDrive, settings_api::PrefType::kBoolean},
#if BUILDFLAG(IS_CHROMEOS)
      {ash::prefs::kNetworkFileSharesAllowed, settings_api::PrefType::kBoolean},
      {ash::prefs::kMostRecentlyUsedNetworkFileShareURL,
       settings_api::PrefType::kString},
      {drive::prefs::kDriveFsBulkPinningEnabled,
       settings_api::PrefType::kBoolean},
      {drive::prefs::kDriveFsBulkPinningVisible,
       settings_api::PrefType::kBoolean},
      {drive::prefs::kDisableDriveOverCellular,
       settings_api::PrefType::kBoolean},
#endif
      {::prefs::kDownloadBubblePartialViewEnabled,
       settings_api::PrefType::kBoolean},

      // Password Manager settings.
      {password_manager::prefs::kCredentialsEnableService,
       settings_api::PrefType::kBoolean},
      {password_manager::prefs::kCredentialsEnableAutosignin,
       settings_api::PrefType::kBoolean},
      {password_manager::prefs::kAutomaticPasskeyUpgrades,
       settings_api::PrefType::kBoolean},
      {password_manager::prefs::kAutomatedPasswordChangeEnabled,
       settings_api::PrefType::kBoolean},
      {password_manager::prefs::kPasswordSharingEnabled,
       settings_api::PrefType::kBoolean},
      {password_manager::prefs::kPasswordLeakDetectionEnabled,
       settings_api::PrefType::kBoolean},
      {password_manager::prefs::kPasswordDismissCompromisedAlertEnabled,
       settings_api::PrefType::kBoolean},
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
      {password_manager::prefs::kBiometricAuthenticationBeforeFilling,
       settings_api::PrefType::kBoolean},
#endif

#if BUILDFLAG(IS_CHROMEOS)
      {password_manager::prefs::kBiometricAuthBeforeFillingPromoShownCounter,
       settings_api::PrefType::kNumber},
      {password_manager::prefs::kHasUserInteractedWithBiometricAuthPromo,
       settings_api::PrefType::kNumber},
      {password_manager::prefs::kHadBiometricsAvailable,
       settings_api::PrefType::kBoolean},
#endif

#if BUILDFLAG(IS_MAC)
      {::prefs::kCreatePasskeysInICloudKeychain,
       settings_api::PrefType::kBoolean},
#endif

      // Miscellaneous. TODO(stevenjb): categorize.
      {::prefs::kEnableEncryptedMedia, settings_api::PrefType::kBoolean},
      {::language::prefs::kApplicationLocale, settings_api::PrefType::kString},
      {::prefs::kNetworkPredictionOptions, settings_api::PrefType::kNumber},

      // Privacy page
      {::prefs::kSigninAllowedOnNextStartup, settings_api::PrefType::kBoolean},
      {::prefs::kDnsOverHttpsMode, settings_api::PrefType::kString},
      {::prefs::kDnsOverHttpsTemplates, settings_api::PrefType::kString},

      // Privacy Guide
      {::prefs::kPrivacyGuideViewed, settings_api::PrefType::kBoolean},

      // Privacy Sandbox page
      {::prefs::kPrivacySandboxM1TopicsEnabled,
       settings_api::PrefType::kBoolean},
      {::prefs::kPrivacySandboxM1FledgeEnabled,
       settings_api::PrefType::kBoolean},
      {::prefs::kPrivacySandboxM1AdMeasurementEnabled,
       settings_api::PrefType::kBoolean},

      // Security page
      {::kGeneratedPasswordLeakDetectionPref, settings_api::PrefType::kBoolean},
      {::prefs::kSafeBrowsingEnabled, settings_api::PrefType::kBoolean},
      {::prefs::kSafeBrowsingEnhanced, settings_api::PrefType::kBoolean},
      {::prefs::kSafeBrowsingScoutReportingEnabled,
       settings_api::PrefType::kBoolean},
      {::prefs::kSafeBrowsingNoProtectionDisabledPermanently,
       settings_api::PrefType::kBoolean},
      {::safe_browsing::kGeneratedSafeBrowsingPref,
       settings_api::PrefType::kNumber},
      {::prefs::kHttpsOnlyModeEnabled, settings_api::PrefType::kBoolean},
      {::kGeneratedHttpsFirstModePref, settings_api::PrefType::kNumber},
      {::prefs::kHttpsFirstModeBundleToastQueued,
       settings_api::PrefType::kBoolean},
      {::prefs::kSecuritySettingsBundle, settings_api::PrefType::kNumber},
      {::safe_browsing::kGeneratedSecuritySettingsBundlePref,
       settings_api::PrefType::kNumber},

      // Third-party cookie settings page
      {::prefs::kCookieControlsMode, settings_api::PrefType::kNumber},
      {::content_settings::kCookieDefaultContentSetting,
       settings_api::PrefType::kString},
      {::content_settings::kThirdPartyCookieBlockingSetting,
       settings_api::PrefType::kNumber},
      {::prefs::kEnableDoNotTrack, settings_api::PrefType::kBoolean},
      {universal_optout::prefs::kUniversalOptOutEnabled,
       settings_api::PrefType::kBoolean},

      // Sync and personalization page.
      {::prefs::kSearchSuggestEnabled, settings_api::PrefType::kBoolean},
      {::unified_consent::prefs::kUrlKeyedAnonymizedDataCollectionEnabled,
       settings_api::PrefType::kBoolean},
      {::commerce::kPriceEmailNotificationsEnabled,
       settings_api::PrefType::kBoolean},

      // Languages page
      {spellcheck::prefs::kSpellCheckEnable, settings_api::PrefType::kBoolean},
      {spellcheck::prefs::kSpellCheckDictionaries,
       settings_api::PrefType::kList},
      {spellcheck::prefs::kSpellCheckForcedDictionaries,
       settings_api::PrefType::kList},
      {spellcheck::prefs::kSpellCheckBlocklistedDictionaries,
       settings_api::PrefType::kList},
      {spellcheck::prefs::kSpellCheckUseSpellingService,
       settings_api::PrefType::kBoolean},
      {translate::prefs::kOfferTranslateEnabled,
       settings_api::PrefType::kBoolean},
      {translate::prefs::kBlockedLanguages, settings_api::PrefType::kList},
      {translate::prefs::kPrefNeverPromptSitesWithTime,
       settings_api::PrefType::kList},
      {language::prefs::kSelectedLanguages, settings_api::PrefType::kString},
      {language::prefs::kForcedLanguages, settings_api::PrefType::kList},
      {::language::prefs::kAcceptLanguages, settings_api::PrefType::kString},
      {translate::prefs::kPrefTranslateRecentTarget,
       settings_api::PrefType::kString},
      {translate::prefs::kPrefAlwaysTranslateList,
       settings_api::PrefType::kList},
#if BUILDFLAG(IS_CHROMEOS)
      {ash::prefs::kLanguageImeMenuActivated, settings_api::PrefType::kBoolean},
      {ash::prefs::kAssistPersonalInfoEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAssistPredictiveWritingEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kOrcaEnabled, settings_api::PrefType::kBoolean},
      {ash::prefs::kEmojiSuggestionEnabled, settings_api::PrefType::kBoolean},
      {ash::prefs::kLanguageInputMethodSpecificSettings,
       settings_api::PrefType::kDictionary},
      {ash::prefs::kLastUsedImeShortcutReminderDismissed,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kNextImeShortcutReminderDismissed,
       settings_api::PrefType::kBoolean},

      // Files page.
      {ash::prefs::kOfficeFilesAlwaysMoveToDrive,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kOfficeFilesAlwaysMoveToOneDrive,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kLocalUserFilesAllowed, settings_api::PrefType::kBoolean},

      // Nearby Share.
      {::prefs::kNearbySharingEnabledPrefName,
       settings_api::PrefType::kBoolean},
      {::prefs::kNearbySharingFastInitiationNotificationStatePrefName,
       settings_api::PrefType::kNumber},
      {::prefs::kNearbySharingOnboardingCompletePrefName,
       settings_api::PrefType::kBoolean},
      {::prefs::kNearbySharingActiveProfilePrefName,
       settings_api::PrefType::kBoolean},
      {::prefs::kNearbySharingDeviceNamePrefName,
       settings_api::PrefType::kString},
      {::prefs::kNearbySharingDataUsageName, settings_api::PrefType::kNumber},

      // Instant Hotspot
      {::ash::tether::prefs::kNotificationsEnabled,
       settings_api::PrefType::kBoolean},
#endif  // BUILDFLAG(IS_CHROMEOS)

      // Search page.
      {DefaultSearchManager::kDefaultSearchProviderDataPrefName,
       settings_api::PrefType::kDictionary},
      {::omnibox::kKeywordSpaceTriggeringEnabled,
       settings_api::PrefType::kBoolean},
      {omnibox_everywhere::prefs::kOmniboxEverywhereEnabled,
       settings_api::PrefType::kBoolean},
      {omnibox_everywhere::prefs::kOmniboxEverywhereHotkey,
       settings_api::PrefType::kString},
      {omnibox_everywhere::prefs::kOmniboxEverywhereShowShortcuts,
       settings_api::PrefType::kNumber},
      {omnibox_everywhere::prefs::kOmniboxEverywhereBackgroundMode,
       settings_api::PrefType::kBoolean},
      {omnibox_everywhere::prefs::kOmniboxEverywhereLaunchOnStartup,
       settings_api::PrefType::kBoolean},
      {ntp_prefs::kNtpShortcutsVisible, settings_api::PrefType::kBoolean},

      // Site Settings prefs.
      {::content_settings::kGeneratedNotificationPref,
       settings_api::PrefType::kNumber},
      {::content_settings::kGeneratedGeolocationPref,
       settings_api::PrefType::kNumber},
      {::content_settings::kGeneratedJavascriptOptimizerPref,
       settings_api::PrefType::kNumber},
      {::prefs::kPluginsAlwaysOpenPdfExternally,
       settings_api::PrefType::kBoolean},
      {::prefs::kProtectedContentDefault, settings_api::PrefType::kNumber},
      {::prefs::kEnableQuietNotificationPermissionUi,
       settings_api::PrefType::kBoolean},
      {safety_hub_prefs::kUnusedSitePermissionsRevocationEnabled,
       settings_api::PrefType::kBoolean},

#if BUILDFLAG(ENABLE_COMPOSE)
      {prefs::kEnableProactiveNudge, settings_api::PrefType::kBoolean},
      {prefs::kProactiveNudgeDisabledSitesWithTime,
       settings_api::PrefType::kDictionary},
#endif  // BUILDFLAG(ENABLE_COMPOSE)

      // Clear browsing data settings.
      {browsing_data::prefs::kDeleteBrowsingHistory,
       settings_api::PrefType::kBoolean},
      {browsing_data::prefs::kDeleteDownloadHistory,
       settings_api::PrefType::kBoolean},
      {browsing_data::prefs::kDeleteCache, settings_api::PrefType::kBoolean},
      {browsing_data::prefs::kDeleteCookies, settings_api::PrefType::kBoolean},
      {browsing_data::prefs::kDeletePasswords,
       settings_api::PrefType::kBoolean},
      {browsing_data::prefs::kDeleteFormData, settings_api::PrefType::kBoolean},
      {browsing_data::prefs::kDeleteSiteSettings,
       settings_api::PrefType::kBoolean},
      {browsing_data::prefs::kDeleteHostedAppsData,
       settings_api::PrefType::kBoolean},
      {browsing_data::prefs::kDeleteSkills, settings_api::PrefType::kBoolean},
      {browsing_data::prefs::kDeleteTimePeriod,
       settings_api::PrefType::kNumber},

      // Accessibility.
      {::prefs::kAccessibilityImageLabelsEnabled,
       settings_api::PrefType::kBoolean},
      {::prefs::kAccessibilityCaptionsTextSize,
       settings_api::PrefType::kString},
      {::prefs::kAccessibilityCaptionsTextFont,
       settings_api::PrefType::kString},
      {::prefs::kAccessibilityCaptionsTextColor,
       settings_api::PrefType::kString},
      {::prefs::kAccessibilityCaptionsTextOpacity,
       settings_api::PrefType::kNumber},
      {::prefs::kAccessibilityCaptionsBackgroundColor,
       settings_api::PrefType::kString},
      {::prefs::kAccessibilityCaptionsTextShadow,
       settings_api::PrefType::kString},
      {::prefs::kAccessibilityCaptionsBackgroundOpacity,
       settings_api::PrefType::kNumber},
#if !BUILDFLAG(IS_ANDROID)
      {::prefs::kLiveCaptionEnabled, settings_api::PrefType::kBoolean},
      {::prefs::kLiveCaptionLanguageCode, settings_api::PrefType::kString},
      {::prefs::kLiveCaptionMaskOffensiveWords,
       settings_api::PrefType::kBoolean},
      {::prefs::kLiveTranslateEnabled, settings_api::PrefType::kBoolean},
      {::prefs::kLiveTranslateTargetLanguageCode,
       settings_api::PrefType::kString},
#endif
#if defined(USE_AURA)
      {::prefs::kOverscrollHistoryNavigationEnabled,
       settings_api::PrefType::kBoolean},
#endif
#if !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID)
      {::prefs::kToastAlertLevel, settings_api::PrefType::kNumber},
      {::prefs::kRequestedPageColors, settings_api::PrefType::kNumber},
      {::prefs::kApplyPageColorsOnlyOnIncreasedContrast,
       settings_api::PrefType::kBoolean},
#endif

      {::prefs::kCaretBrowsingEnabled, settings_api::PrefType::kBoolean},

#if BUILDFLAG(IS_CHROMEOS)
      // Accounts / Users / People.
      {ash::kAccountsPrefAllowGuest, settings_api::PrefType::kBoolean},
      {ash::kAccountsPrefShowUserNamesOnSignIn,
       settings_api::PrefType::kBoolean},
      {ash::kAccountsPrefAllowNewUser, settings_api::PrefType::kBoolean},
      {ash::kAccountsPrefUsers, settings_api::PrefType::kList},
      {policy::policy_prefs::kSecondaryGoogleAccountSigninAllowed,
       settings_api::PrefType::kBoolean},
      // kEnableAutoScreenLock is read-only.
      {ash::prefs::kEnableAutoScreenLock, settings_api::PrefType::kBoolean},
      // kPinUnlockAutosubmitEnabled is read-only.
      {ash::prefs::kPinUnlockAutosubmitEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kMessageCenterLockScreenMode,
       settings_api::PrefType::kString},
      {ash::prefs::kAllowedLocalAuthFactors, settings_api::PrefType::kList},

      // Accessibility.
      {ash::prefs::kAccessibilityAutoclickDelayMs,
       settings_api::PrefType::kNumber},
      {ash::prefs::kAccessibilityAutoclickEventType,
       settings_api::PrefType::kNumber},
      {ash::prefs::kAccessibilityAutoclickRevertToLeftClick,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityAutoclickStabilizePosition,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityAutoclickMovementThreshold,
       settings_api::PrefType::kNumber},
      {ash::prefs::kAccessibilityBounceKeysDelayMs,
       settings_api::PrefType::kNumber},
      {ash::prefs::kAccessibilityBounceKeysEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityColorCorrectionEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityColorVisionCorrectionAmount,
       settings_api::PrefType::kNumber},
      {ash::prefs::kAccessibilityColorVisionCorrectionType,
       settings_api::PrefType::kNumber},
      {ash::prefs::kShouldAlwaysShowAccessibilityMenu,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityCursorColor, settings_api::PrefType::kNumber},
      {ash::prefs::kAccessibilityDictationLocale,
       settings_api::PrefType::kString},
      {ash::prefs::kAccessibilityLargeCursorDipSize,
       settings_api::PrefType::kNumber},
      {ash::prefs::kAccessibilityScreenMagnifierFocusFollowingEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityMagnifierFollowsChromeVox,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityMagnifierFollowsSts,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityScreenMagnifierMouseFollowingMode,
       settings_api::PrefType::kNumber},
      {ash::prefs::kAccessibilityScreenMagnifierScale,
       settings_api::PrefType::kNumber},
      {ash::prefs::kAccessibilitySlowKeysDelayMs,
       settings_api::PrefType::kNumber},
      {ash::prefs::kAccessibilitySlowKeysEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityChromeVoxAutoRead,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityChromeVoxAnnounceDownloadNotifications,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityChromeVoxAnnounceRichTextAttributes,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityChromeVoxAudioStrategy,
       settings_api::PrefType::kString},
      {ash::prefs::kAccessibilityChromeVoxBrailleSideBySide,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityChromeVoxBrailleTable,
       settings_api::PrefType::kString},
      {ash::prefs::kAccessibilityChromeVoxBrailleTable6,
       settings_api::PrefType::kString},
      {ash::prefs::kAccessibilityChromeVoxBrailleTable8,
       settings_api::PrefType::kString},
      {ash::prefs::kAccessibilityChromeVoxBrailleTableType,
       settings_api::PrefType::kString},
      {ash::prefs::kAccessibilityChromeVoxBrailleWordWrap,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityChromeVoxCapitalStrategy,
       settings_api::PrefType::kString},
      {ash::prefs::kAccessibilityChromeVoxCapitalStrategyBackup,
       settings_api::PrefType::kString},
      {ash::prefs::kAccessibilityChromeVoxEnableBrailleLogging,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityChromeVoxEnableEarconLogging,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityChromeVoxEnableEventStreamLogging,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityChromeVoxEnableSpeechLogging,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityChromeVoxEventStreamFilters,
       settings_api::PrefType::kDictionary},
      {ash::prefs::kAccessibilityChromeVoxLanguageSwitching,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityChromeVoxMenuBrailleCommands,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityChromeVoxNumberReadingStyle,
       settings_api::PrefType::kString},
      {ash::prefs::kAccessibilityChromeVoxPreferredBrailleDisplayAddress,
       settings_api::PrefType::kString},
      {ash::prefs::kAccessibilityChromeVoxPunctuationEcho,
       settings_api::PrefType::kNumber},
      {ash::prefs::kAccessibilityChromeVoxSmartStickyMode,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityChromeVoxSpeakTextUnderMouse,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityChromeVoxUsePitchChanges,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityChromeVoxUseVerboseMode,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityChromeVoxVirtualBrailleColumns,
       settings_api::PrefType::kNumber},
      {ash::prefs::kAccessibilityChromeVoxVirtualBrailleRows,
       settings_api::PrefType::kNumber},
      {ash::prefs::kAccessibilityChromeVoxVoiceName,
       settings_api::PrefType::kString},
      {ash::prefs::kAccessibilitySwitchAccessSelectDeviceKeyCodes,
       settings_api::PrefType::kDictionary},
      {ash::prefs::kAccessibilitySwitchAccessNextDeviceKeyCodes,
       settings_api::PrefType::kDictionary},
      {ash::prefs::kAccessibilitySwitchAccessPreviousDeviceKeyCodes,
       settings_api::PrefType::kDictionary},
      {ash::prefs::kAccessibilitySwitchAccessAutoScanEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilitySwitchAccessAutoScanSpeedMs,
       settings_api::PrefType::kNumber},
      {ash::prefs::kAccessibilityTabletModeShelfNavigationButtonsEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilitySwitchAccessAutoScanKeyboardSpeedMs,
       settings_api::PrefType::kNumber},
      {ash::prefs::kAccessibilitySwitchAccessPointScanSpeedDipsPerSecond,
       settings_api::PrefType::kNumber},
      {ash::prefs::kAccessibilityMonoAudioEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityMouseKeysEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityMouseKeysAcceleration,
       settings_api::PrefType::kNumber},
      {ash::prefs::kAccessibilityMouseKeysMaxSpeed,
       settings_api::PrefType::kNumber},
      {ash::prefs::kAccessibilityMouseKeysUsePrimaryKeys,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityMouseKeysDominantHand,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityEnhancedNetworkVoicesInSelectToSpeakAllowed,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilitySelectToSpeakBackgroundShading,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilitySelectToSpeakEnhancedNetworkVoices,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilitySelectToSpeakEnhancedVoiceName,
       settings_api::PrefType::kString},
      {ash::prefs::kAccessibilitySelectToSpeakEnhancedVoicesDialogShown,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilitySelectToSpeakHighlightColor,
       settings_api::PrefType::kString},
      {ash::prefs::kAccessibilitySelectToSpeakNavigationControls,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilitySelectToSpeakVoiceName,
       settings_api::PrefType::kString},
      {ash::prefs::kAccessibilitySelectToSpeakVoiceSwitching,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilitySelectToSpeakWordHighlight,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityReducedAnimationsEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityAlwaysShowScrollbarsEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityFaceGazeAcceleratorDialogHasBeenAccepted,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityFaceGazeEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityFaceGazeCursorSpeedUp,
       settings_api::PrefType::kNumber},
      {ash::prefs::kAccessibilityFaceGazeCursorSpeedDown,
       settings_api::PrefType::kNumber},
      {ash::prefs::kAccessibilityFaceGazeCursorSpeedLeft,
       settings_api::PrefType::kNumber},
      {ash::prefs::kAccessibilityFaceGazeCursorSpeedRight,
       settings_api::PrefType::kNumber},
      {ash::prefs::kAccessibilityFaceGazeCursorUseAcceleration,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityFaceGazeGesturesToKeyCombos,
       settings_api::PrefType::kDictionary},
      {ash::prefs::kAccessibilityFaceGazeGesturesToMacros,
       settings_api::PrefType::kDictionary},
      {ash::prefs::kAccessibilityFaceGazeGesturesToConfidence,
       settings_api::PrefType::kDictionary},
      {ash::prefs::kAccessibilityFaceGazeCursorControlEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityFaceGazeAdjustSpeedSeparately,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityFaceGazeActionsEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityFaceGazeVelocityThreshold,
       settings_api::PrefType::kNumber},
      {ash::prefs::kAccessibilityFaceGazePrecisionClick,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityFaceGazePrecisionClickSpeedFactor,
       settings_api::PrefType::kNumber},
      {ash::prefs::kAccessibilityFaceGazeEnabledSentinel,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityFaceGazeEnabledSentinelShowDialog,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityFaceGazeCursorControlEnabledSentinel,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityFaceGazeActionsEnabledSentinel,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityCaretBlinkInterval,
       settings_api::PrefType::kNumber},
      {ash::prefs::kAccessibilityDisableTrackpadEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityDisableTrackpadMode,
       settings_api::PrefType::kNumber},
      {ash::prefs::kAccessibilityFlashNotificationsEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityFlashNotificationsColor,
       settings_api::PrefType::kNumber},

      // Text to Speech.
      {::ash::prefs::kTextToSpeechLangToVoiceName,
       settings_api::PrefType::kDictionary},
      {::ash::prefs::kTextToSpeechRate, settings_api::PrefType::kNumber},
      {::ash::prefs::kTextToSpeechPitch, settings_api::PrefType::kNumber},
      {::ash::prefs::kTextToSpeechVolume, settings_api::PrefType::kNumber},

      // Guest OS
      {bruschetta::prefs::kBruschettaInstalled,
       settings_api::PrefType::kBoolean},
      {bruschetta::prefs::kBruschettaMicAllowed,
       settings_api::PrefType::kBoolean},
      {crostini::prefs::kCrostiniEnabled, settings_api::PrefType::kBoolean},
      {crostini::prefs::kCrostiniMicAllowed, settings_api::PrefType::kBoolean},
      {crostini::prefs::kCrostiniSharedUsbDevices,
       settings_api::PrefType::kList},
      {guest_os::prefs::kGuestOsContainers, settings_api::PrefType::kList},
      {guest_os::prefs::kGuestOsUSBNotificationEnabled,
       settings_api::PrefType::kBoolean},
      {guest_os::prefs::kGuestOsUSBPersistentPassthroughEnabled,
       settings_api::PrefType::kBoolean},
      {guest_os::prefs::kGuestOsUSBPersistentPassthroughDevices,
       settings_api::PrefType::kDictionary},
      {crostini::prefs::kCrostiniPortForwarding, settings_api::PrefType::kList},
      {guest_os::prefs::kGuestOSPathsSharedToVms,
       settings_api::PrefType::kDictionary},

      // Android Apps.
      {arc::prefs::kArcEnabled, settings_api::PrefType::kBoolean},
      {arc::prefs::kArcLastSetAppLocale, settings_api::PrefType::kString},
      {arc::prefs::kArcPackagesIsUpToDate, settings_api::PrefType::kBoolean},

      // App Notifications
      {::ash::prefs::kAppNotificationBadgingEnabled,
       settings_api::PrefType::kBoolean},

      // App - Enable Isolated Web Apps
      {::ash::prefs::kIsolatedWebAppsEnabled, settings_api::PrefType::kBoolean},
      {::prefs::kIsolatedWebAppUserInstallationEnabled,
       settings_api::PrefType::kBoolean},

      // App - On-Device Parental Controls
      {::ash::prefs::kOnDeviceAppControlsPin, settings_api::PrefType::kString},
      {::ash::prefs::kOnDeviceAppControlsSetupCompleted,
       settings_api::PrefType::kBoolean},

      // Ambient Mode.
      {ash::prefs::kDarkModeScheduleType, settings_api::PrefType::kNumber},
      {ash::ambient::prefs::kAmbientModeEnabled,
       settings_api::PrefType::kBoolean},
      // The following prefs are not displayed to the user but are configurable
      // to
      // speed up automated testing of Ambient mode.
      {ash::ambient::prefs::kAmbientModeLockScreenInactivityTimeoutSeconds,
       settings_api::PrefType::kNumber},
      {ash::ambient::prefs::kAmbientModeLockScreenBackgroundTimeoutSeconds,
       settings_api::PrefType::kNumber},
      {ash::ambient::prefs::kAmbientModePhotoRefreshIntervalSeconds,
       settings_api::PrefType::kNumber},
      {ash::ambient::prefs::kAmbientModeAnimationPlaybackSpeed,
       settings_api::PrefType::kNumber},
      {ash::ambient::prefs::kAmbientModeRunningDurationMinutes,
       settings_api::PrefType::kNumber},

      // Quick Answers.
      {quick_answers::prefs::kQuickAnswersEnabled,
       settings_api::PrefType::kBoolean},
      {quick_answers::prefs::kQuickAnswersDefinitionEnabled,
       settings_api::PrefType::kBoolean},
      {quick_answers::prefs::kQuickAnswersTranslationEnabled,
       settings_api::PrefType::kBoolean},
      {quick_answers::prefs::kQuickAnswersUnitConversionEnabled,
       settings_api::PrefType::kBoolean},

      // Misc.
      {ash::prefs::kUse24HourClock, settings_api::PrefType::kBoolean},
      {::language::prefs::kPreferredLanguages, settings_api::PrefType::kString},
      {ash::prefs::kTapDraggingEnabled, settings_api::PrefType::kBoolean},
      {ash::kStatsReportingPref, settings_api::PrefType::kBoolean},
      {::metrics::prefs::kMetricsUserConsent, settings_api::PrefType::kBoolean},
      {ash::kAttestationForContentProtectionEnabled,
       settings_api::PrefType::kBoolean},
      {ash::kDevicePeripheralDataAccessEnabled,
       settings_api::PrefType::kBoolean},
      {::ash::prefs::kLocalStateDevicePeripheralDataAccessEnabled,
       settings_api::PrefType::kBoolean},
      {ash::kRevenEnableDeviceHWDataUsage, settings_api::PrefType::kBoolean},
      {ash::prefs::kHmrEnabled, settings_api::PrefType::kBoolean},
      {ash::prefs::kHmrManagedSettings, settings_api::PrefType::kNumber},
      {ash::prefs::kHmwManagedSettings, settings_api::PrefType::kNumber},
      {ash::prefs::kMagicBoostEnabled, settings_api::PrefType::kBoolean},
      {ash::prefs::kLobsterEnabled, settings_api::PrefType::kBoolean},
      {ash::prefs::kLobsterEnterprisePolicySettings,
       settings_api::PrefType::kNumber},
      {ash::prefs::kScannerEnabled, settings_api::PrefType::kBoolean},
      {ash::prefs::kScannerEnterprisePolicyAllowed,
       settings_api::PrefType::kNumber},

      // Bluetooth & Internet settings.
      {ash::kAllowBluetooth, settings_api::PrefType::kBoolean},
      {proxy_config::prefs::kUseSharedProxies,
       settings_api::PrefType::kBoolean},
      {::ash::kSignedDataRoamingEnabled, settings_api::PrefType::kBoolean},
      {::ash::prefs::kUserBluetoothAdapterEnabled,
       settings_api::PrefType::kBoolean},
      {::ash::prefs::kSystemBluetoothAdapterEnabled,
       settings_api::PrefType::kBoolean},
      {::ash::prefs::kFastPairEnabled, settings_api::PrefType::kBoolean},
      {::ash::prefs::kVpnConfigAllowed, settings_api::PrefType::kBoolean},
      {arc::prefs::kAlwaysOnVpnPackage, settings_api::PrefType::kString},
      {arc::prefs::kAlwaysOnVpnLockdown, settings_api::PrefType::kBoolean},
      {::ash::prefs::kSoftwareScanningEnabled, settings_api::PrefType::kNumber},

      // Restore apps and pages on startup
      {ash::prefs::kRestoreAppsAndPagesPrefName,
       settings_api::PrefType::kNumber},

      // Timezone settings.
      {ash::kSystemTimezone, settings_api::PrefType::kString},
      {ash::prefs::kUserTimezone, settings_api::PrefType::kString},
      {settings_private::kResolveTimezoneByGeolocationOnOff,
       settings_api::PrefType::kBoolean},
      {ash::kPerUserTimezoneEnabled, settings_api::PrefType::kBoolean},
      {settings_private::kResolveTimezoneByGeolocationMethodShort,
       settings_api::PrefType::kNumber},
      {ash::kFineGrainedTimeZoneResolveEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kSystemTimezoneAutomaticDetectionPolicy,
       settings_api::PrefType::kNumber},

      // Ash settings.
      {ash::prefs::kAmbientColorEnabled, settings_api::PrefType::kBoolean},
      {ash::prefs::kEnableStylusTools, settings_api::PrefType::kBoolean},
      {ash::prefs::kLaunchPaletteOnEjectEvent,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kNightLightEnabled, settings_api::PrefType::kBoolean},
      {ash::prefs::kNightLightTemperature, settings_api::PrefType::kNumber},
      {ash::prefs::kNightLightScheduleType, settings_api::PrefType::kNumber},
      {ash::prefs::kNightLightCustomStartTime, settings_api::PrefType::kNumber},
      {ash::prefs::kNightLightCustomEndTime, settings_api::PrefType::kNumber},
      {ash::prefs::kDockedMagnifierScale, settings_api::PrefType::kNumber},
      {ash::prefs::kDockedMagnifierScreenHeightDivisor,
       settings_api::PrefType::kNumber},
      {ash::prefs::kSnapWindowSuggestions, settings_api::PrefType::kBoolean},

      // Input method settings.
      {ash::prefs::kLanguagePreloadEngines, settings_api::PrefType::kString},
      {ash::prefs::kLanguageEnabledImes, settings_api::PrefType::kString},
      {ash::prefs::kLanguageAllowedInputMethods, settings_api::PrefType::kList},
      {ash::prefs::kLanguageAllowedInputMethodsForceEnabled,
       settings_api::PrefType::kBoolean},

      // Device settings.
      {ash::prefs::kTapToClickEnabled, settings_api::PrefType::kBoolean},
      {ash::prefs::kNaturalScroll, settings_api::PrefType::kBoolean},
      {ash::prefs::kTouchpadSensitivity, settings_api::PrefType::kNumber},
      {ash::prefs::kTouchpadScrollSensitivity, settings_api::PrefType::kNumber},
      {ash::prefs::kTouchpadHapticFeedback, settings_api::PrefType::kBoolean},
      {ash::prefs::kTouchpadHapticClickSensitivity,
       settings_api::PrefType::kNumber},
      {ash::prefs::kPrimaryMouseButtonRight, settings_api::PrefType::kBoolean},
      {ash::prefs::kPrimaryPointingStickButtonRight,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kMouseReverseScroll, settings_api::PrefType::kBoolean},
      {ash::prefs::kMouseAcceleration, settings_api::PrefType::kBoolean},
      {ash::prefs::kMouseScrollAcceleration, settings_api::PrefType::kBoolean},
      {ash::prefs::kPointingStickAcceleration,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kTouchpadAcceleration, settings_api::PrefType::kBoolean},
      {ash::prefs::kTouchpadScrollAcceleration,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kMouseSensitivity, settings_api::PrefType::kNumber},
      {ash::prefs::kMouseScrollSensitivity, settings_api::PrefType::kNumber},
      {ash::prefs::kPointingStickSensitivity, settings_api::PrefType::kNumber},
      {::prefs::kLanguageRemapSearchKeyTo, settings_api::PrefType::kNumber},
      {::prefs::kLanguageRemapControlKeyTo, settings_api::PrefType::kNumber},
      {::prefs::kLanguageRemapAltKeyTo, settings_api::PrefType::kNumber},
      {::prefs::kLanguageRemapCapsLockKeyTo, settings_api::PrefType::kNumber},
      {::prefs::kLanguageRemapBackspaceKeyTo, settings_api::PrefType::kNumber},
      {::prefs::kLanguageRemapAssistantKeyTo, settings_api::PrefType::kNumber},
      {::prefs::kLanguageRemapEscapeKeyTo, settings_api::PrefType::kNumber},
      {::prefs::kLanguageRemapExternalCommandKeyTo,
       settings_api::PrefType::kNumber},
      {::prefs::kLanguageRemapExternalMetaKeyTo,
       settings_api::PrefType::kNumber},
      {::ash::prefs::kSendFunctionKeys, settings_api::PrefType::kBoolean},
      {::ash::prefs::kLongPressDiacriticsEnabled,
       settings_api::PrefType::kBoolean},
      {::ash::prefs::kXkbAutoRepeatEnabled, settings_api::PrefType::kBoolean},
      {::ash::prefs::kXkbAutoRepeatDelay, settings_api::PrefType::kNumber},
      {::ash::prefs::kXkbAutoRepeatInterval, settings_api::PrefType::kNumber},
      {ash::kDeviceDisplayResolution, settings_api::PrefType::kDictionary},
      {ash::kDisplayRotationDefault, settings_api::PrefType::kDictionary},
      {ash::prefs::kAllowExcludeDisplayInMirrorMode,
       settings_api::PrefType::kBoolean},
      {arc::prefs::kArcVisibleExternalStorages, settings_api::PrefType::kList},
      {ash::prefs::kPowerOptimizedChargingStrategy,
       settings_api::PrefType::kNumber},
      {ash::prefs::kPowerAdaptiveChargingEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kPowerChargeLimitEnabled, settings_api::PrefType::kBoolean},
      {ash::prefs::kPowerBatterySaver, settings_api::PrefType::kBoolean},
      {ash::prefs::kConsumerAutoUpdateToggle, settings_api::PrefType::kBoolean},
      {::ash::prefs::kChargingSoundsEnabled, settings_api::PrefType::kBoolean},
      {::ash::prefs::kLowBatterySoundEnabled, settings_api::PrefType::kBoolean},
      {::ash::prefs::kInputVoiceIsolationEnabled,
       settings_api::PrefType::kBoolean},
      {::ash::prefs::kAudioFocusEnforcementEnabled,
       settings_api::PrefType::kBoolean},
      {::ash::prefs::kInputVoiceIsolationPreferredEffect,
       settings_api::PrefType::kNumber},

      // Native Printing settings.
      {ash::prefs::kUserPrintersAllowed, settings_api::PrefType::kBoolean},

      // Privacy settings.
      {::ash::prefs::kSnoopingProtectionEnabled,
       settings_api::PrefType::kBoolean},
      {::ash::prefs::kSnoopingProtectionNotificationSuppressionEnabled,
       settings_api::PrefType::kBoolean},
      {::ash::prefs::kPowerQuickDimEnabled, settings_api::PrefType::kBoolean},
      {::ash::prefs::kPowerQuickLockDelay, settings_api::PrefType::kNumber},
      {ash::prefs::kUserCameraAllowed, settings_api::PrefType::kBoolean},
      {ash::prefs::kUserMicrophoneAllowed, settings_api::PrefType::kBoolean},
      {ash::prefs::kUserSpeakOnMuteDetectionEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kUserGeolocationAccessLevel,
       settings_api::PrefType::kNumber},
      {ash::prefs::kUserGeolocationAccuracyEnabled,
       settings_api::PrefType::kBoolean},
#else
      // System settings.
      {::prefs::kBackgroundModeEnabled, settings_api::PrefType::kBoolean},
      {::prefs::kHardwareAccelerationModeEnabled,
       settings_api::PrefType::kBoolean},
#if BUILDFLAG(IS_WIN)
      {::prefs::kForegroundLaunchOnLogin, settings_api::PrefType::kBoolean},
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
      {::prefs::kFeatureNotificationsEnabled, settings_api::PrefType::kBoolean},
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)
      {::prefs::kProcessIsolationEnabled, settings_api::PrefType::kBoolean},
#endif  // BUILDFLAG(IS_WIN)

      // Import data
      {::prefs::kImportDialogAutofillFormData,
       settings_api::PrefType::kBoolean},
      {::prefs::kImportDialogBookmarks, settings_api::PrefType::kBoolean},
      {::prefs::kImportDialogHistory, settings_api::PrefType::kBoolean},
      {::prefs::kImportDialogSavedPasswords, settings_api::PrefType::kBoolean},
      {::prefs::kImportDialogSearchEngine, settings_api::PrefType::kBoolean},
#endif  // BUILDFLAG(IS_CHROMEOS)

      // Supervised Users.  This setting is queried in our Tast tests
      // (b/241943380).
      {::prefs::kSupervisedUserExtensionsMayRequestPermissions,
       settings_api::PrefType::kBoolean},

#if BUILDFLAG(IS_CHROMEOS)
      {::ash::prefs::kDocumentScanAPITrustedExtensions,
       settings_api::PrefType::kList},
      {::ash::prefs::kPrintingAPIExtensionsAllowlist,
       settings_api::PrefType::kList},

      {ash::prefs::kAccessibilityFocusHighlightEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kDockedMagnifierEnabled, settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityAutoclickEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityCaretHighlightEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityCursorColorEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityCursorHighlightEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityDictationEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityHighContrastEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityLargeCursorEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityScreenMagnifierEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilitySelectToSpeakEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityShakeToLocateEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilitySpokenFeedbackEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityStickyKeysEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilitySwitchAccessEnabled,
       settings_api::PrefType::kBoolean},
      {ash::prefs::kAccessibilityVirtualKeyboardEnabled,
       settings_api::PrefType::kBoolean},
#endif  // BUILDFLAG(IS_CHROMEOS)

#if !BUILDFLAG(IS_CHROMEOS)
      // This feature exists in all platforms but is enabled in ash above.
      {prefs::kAccessibilityFocusHighlightEnabled,
       settings_api::PrefType::kBoolean},
#endif  // !BUILDFLAG(IS_CHROMEOS)

      // Proxy settings.
      {proxy_config::prefs::kProxy, settings_api::PrefType::kDictionary},
      // Proxy override rules.
      {proxy_config::prefs::kProxyOverrideRules, settings_api::PrefType::kList},

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
      {::prefs::kUserFeedbackAllowed, settings_api::PrefType::kBoolean},
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)

      // Media Remoting settings.
      {media_router::prefs::kMediaRouterMediaRemotingEnabled,
       settings_api::PrefType::kBoolean},

      // Performance settings.
      {performance_manager::user_tuning::prefs::kMemorySaverModeState,
       settings_api::PrefType::kNumber},
      {performance_manager::user_tuning::prefs::kMemorySaverModeAggressiveness,
       settings_api::PrefType::kNumber},
      {performance_manager::user_tuning::prefs::
           kMemorySaverModeTimeBeforeDiscardInMinutes,
       settings_api::PrefType::kNumber},
      {performance_manager::user_tuning::prefs::kBatterySaverModeState,
       settings_api::PrefType::kNumber},
      {performance_manager::user_tuning::prefs::
           kTabDiscardingExceptionsWithTime,
       settings_api::PrefType::kDictionary},
      {performance_manager::user_tuning::prefs::kManagedTabDiscardingExceptions,
       settings_api::PrefType::kList},
      {performance_manager::user_tuning::prefs::kDiscardRingTreatmentEnabled,
       settings_api::PrefType::kBoolean},
      {performance_manager::user_tuning::prefs::
           kPerformanceInterventionNotificationEnabled,
       settings_api::PrefType::kBoolean},
      {prefs::kCpuPerformanceTierOverride, settings_api::PrefType::kNumber},

      // AI settings.
      {optimization_guide::prefs::GetSettingEnabledPrefName(
           optimization_guide::UserVisibleFeatureKey::kCompose),
       settings_api::PrefType::kNumber},
      {optimization_guide::prefs::GetSettingEnabledPrefName(
           optimization_guide::UserVisibleFeatureKey::kWallpaperSearch),
       settings_api::PrefType::kNumber},
      {optimization_guide::prefs::GetSettingEnabledPrefName(
           optimization_guide::UserVisibleFeatureKey::
               kPasswordChangeSubmission),
       settings_api::PrefType::kNumber},
      {contextual_tasks::kContextualTasksShareOpenTabsEveryThread,
       settings_api::PrefType::kBoolean},
      {contextual_tasks::kContextualTasksSiteExclusions,
       settings_api::PrefType::kDictionary},
      {optimization_guide::prefs::GetSettingEnabledPrefName(
           optimization_guide::UserVisibleFeatureKey::kContextualCueing),
       settings_api::PrefType::kNumber},

      {agents::prefs::kAgentsAutoApprovePermissions,
       settings_api::PrefType::kBoolean},
      {skills::prefs::kChromeSkillsEnabled, settings_api::PrefType::kBoolean},

      // AI enterprise prefs
      {optimization_guide::prefs::kComposeEnterprisePolicyAllowed,
       settings_api::PrefType::kNumber},
      {optimization_guide::prefs::kWallpaperSearchEnterprisePolicyAllowed,
       settings_api::PrefType::kNumber},
      {optimization_guide::prefs::kHistorySearchEnterprisePolicyAllowed,
       settings_api::PrefType::kNumber},
      {optimization_guide::prefs::kProductSpecificationsEnterprisePolicyAllowed,
       settings_api::PrefType::kNumber},
      {optimization_guide::prefs::
           kAutofillPredictionImprovementsEnterprisePolicyAllowed,
       settings_api::PrefType::kNumber},
      {optimization_guide::prefs::kChromeSuggestionsSettings,
       settings_api::PrefType::kNumber},
      {contextual_tasks::kContextualTasksSmartTabSharingSettings,
       settings_api::PrefType::kNumber},

      // Glic prefs
      {glic::prefs::kGlicPinnedToTabstrip, settings_api::PrefType::kBoolean},
      {glic::prefs::kGlicLauncherEnabled, settings_api::PrefType::kBoolean},
      {glic::prefs::kGlicClosedCaptioningEnabled,
       settings_api::PrefType::kBoolean},
      {glic::prefs::kGlicMediaUnderstandingEnabled,
       settings_api::PrefType::kBoolean},
      {glic::prefs::kGlicGeolocationEnabled, settings_api::PrefType::kBoolean},
      {glic::prefs::kGlicMicrophoneEnabled, settings_api::PrefType::kBoolean},
      {glic::prefs::kGlicTabContextEnabled, settings_api::PrefType::kBoolean},
      {glic::prefs::kGlicDefaultTabContextEnabled,
       settings_api::PrefType::kBoolean},
      {glic::prefs::kGlicUserStatus, settings_api::PrefType::kDictionary},
      {optimization_guide::prefs::kGeminiSettings,
       settings_api::PrefType::kNumber},
      {glic::prefs::kGlicKeepSidepanelOpenOnNewTabsEnabled,
       settings_api::PrefType::kBoolean},
      {glic::prefs::kGlicShakeTriggerEnabled, settings_api::PrefType::kBoolean},
      {glic::prefs::kGlicHotkeyGlobalScopeEnabled,
       settings_api::PrefType::kBoolean},
      {glic::prefs::kGlicQuickAnswersFreAccepted,
       settings_api::PrefType::kBoolean},

      // Dictation / Voice typing prefs
      {prefs::kVoiceTypingHotkey, settings_api::PrefType::kString},
      {prefs::kVoiceTypingPressAndHoldHotkey, settings_api::PrefType::kString},
      {prefs::kVoiceTypingOnDeviceEnabled, settings_api::PrefType::kBoolean},
  });
  return *s_allowlist;
}

settings_api::PrefType PrefsUtil::GetAllowlistedPrefType(
    std::string_view pref_name) {
  const TypedPrefMap& keys = GetAllowlistedKeys();
  const auto& iter = keys.find(pref_name);
  return iter != keys.end() ? iter->second : settings_api::PrefType::kNone;
}

settings_api::PrefType PrefsUtil::GetType(std::string_view name,
                                          base::Value::Type type) {
  switch (type) {
    case base::Value::Type::BOOLEAN:
      return settings_api::PrefType::kBoolean;
    case base::Value::Type::INTEGER:
    case base::Value::Type::DOUBLE:
      return settings_api::PrefType::kNumber;
    case base::Value::Type::STRING:
      return IsPrefTypeURL(name) ? settings_api::PrefType::kUrl
                                 : settings_api::PrefType::kString;
    case base::Value::Type::LIST:
      return settings_api::PrefType::kList;
    case base::Value::Type::DICT:
      return settings_api::PrefType::kDictionary;
    default:
      return settings_api::PrefType::kNone;
  }
}

std::optional<settings_api::PrefObject> PrefsUtil::GetCrosSettingsPref(
    std::string_view name) {
  std::optional<settings_api::PrefObject> pref_object(std::in_place);

#if BUILDFLAG(IS_CHROMEOS)
  const base::Value* value = ash::CrosSettings::Get()->GetPref(name);
  if (!value) {
    LOG(WARNING) << "Cros settings pref not found: " << name;
    return std::nullopt;
  }
  pref_object->key = std::string(name);
  pref_object->type = GetType(name, value->type());
  pref_object->value = value->Clone();
#endif

  return pref_object;
}

std::optional<settings_api::PrefObject> PrefsUtil::GetPref(
    std::string_view name) {
  if (GetAllowlistedPrefType(name) == settings_api::PrefType::kNone) {
    return std::nullopt;
  }

  settings_private::GeneratedPrefs* generated_prefs =
      settings_private::GeneratedPrefsFactory::GetForBrowserContext(profile_);

  const PrefService::Preference* pref = nullptr;
  std::optional<settings_api::PrefObject> pref_object;
  if (IsCrosSetting(name)) {
    pref_object = GetCrosSettingsPref(name);
    if (!pref_object) {
      return std::nullopt;
    }
  } else if (generated_prefs && generated_prefs->HasPref(name)) {
    return generated_prefs->GetPref(name);
  } else {
    PrefService* pref_service = FindServiceForPref(name);
    pref = pref_service->FindPreference(name);
    if (!pref) {
      return std::nullopt;
    }
    pref_object.emplace();
    pref_object->key = pref->name();
    pref_object->type = GetType(name, pref->GetType());
    pref_object->value = pref->GetValue()->Clone();
  }

#if BUILDFLAG(IS_CHROMEOS)
  // We first check for enterprise-managed, then for primary-user managed.
  // Otherwise in multiprofile mode enterprise preference for the secondary
  // user will appear primary-user-controlled, which looks strange, because
  // primary user preference will be disabled with "enterprise controlled"
  // status.
  if (IsPrefEnterpriseManaged(name)) {
    // Enterprise managed prefs are treated the same as device policy restricted
    // prefs in the UI.
    pref_object->controlled_by = settings_api::ControlledBy::kDevicePolicy;
    pref_object->enforcement = settings_api::Enforcement::kEnforced;
    return pref_object;
  }

  if (IsPrefPrimaryUserControlled(name)) {
    pref_object->controlled_by = settings_api::ControlledBy::kPrimaryUser;
    pref_object->enforcement = settings_api::Enforcement::kEnforced;
    pref_object->controlled_by_name =
        CHECK_DEREF(session_manager::SessionManager::Get()->GetPrimarySession())
            .account_id()
            .GetUserEmail();
    return pref_object;
  }
#endif
  if (pref && pref->IsManaged()) {
    pref_object->controlled_by = settings_api::ControlledBy::kUserPolicy;
  }

  if (pref && pref->IsManagedByCustodian()) {
    pref_object->controlled_by = settings_api::ControlledBy::kChildRestriction;
  }

  if (pref_object->controlled_by != settings_api::ControlledBy::kNone) {
    pref_object->enforcement = settings_api::Enforcement::kEnforced;
    return pref_object;
  }

  // A pref is recommended if it has a recommended value, regardless of whether
  // the current value is set by policy. The UI will test to see whether the
  // current value matches the recommended value and inform the user.
  const base::Value* recommended = pref ? pref->GetRecommendedValue() : nullptr;
  if (recommended) {
    pref_object->controlled_by = settings_api::ControlledBy::kUserPolicy;
    pref_object->enforcement = settings_api::Enforcement::kRecommended;
    pref_object->recommended_value = recommended->Clone();
    return pref_object;
  }

#if BUILDFLAG(IS_CHROMEOS)
  if (IsPrefOwnerControlled(name)) {
    // Check for owner controlled after managed checks because if there is a
    // device policy there is no "owner". (In the unlikely case that both
    // situations apply, either badge is potentially relevant, so the order
    // is somewhat arbitrary).
    pref_object->controlled_by = settings_api::ControlledBy::kOwner;
    pref_object->enforcement = settings_api::Enforcement::kEnforced;
    pref_object->controlled_by_name =
        user_manager::UserManager::Get()->GetOwnerAccountId().GetUserEmail();
    return pref_object;
  }

  if (IsRestrictedCrosSettingForChildUser(profile_, name)) {
    pref_object->controlled_by = settings_api::ControlledBy::kChildRestriction;
    pref_object->enforcement = settings_api::Enforcement::kEnforced;
    pref_object->value = base::Value(
        GetRestrictedCrosSettingValueForChildUser(profile_, name)->Clone());
    return pref_object;
  }

#endif

  const Extension* extension = GetExtensionControllingPref(*pref_object);

  if (extension) {
    pref_object->controlled_by = settings_api::ControlledBy::kExtension;
    pref_object->enforcement = settings_api::Enforcement::kEnforced;
    pref_object->extension_id = extension->id();
    pref_object->controlled_by_name = extension->name();
    bool can_be_disabled =
        !ExtensionSystem::Get(profile_)->management_policy()->MustRemainEnabled(
            extension, nullptr);
    pref_object->extension_can_be_disabled = can_be_disabled;
    return pref_object;
  }

  // TODO(dbeam): surface !IsUserModifiable or IsPrefSupervisorControlled?

  return pref_object;
}

settings_private::SetPrefResult PrefsUtil::SetPref(const std::string& pref_name,
                                                   const base::Value* value) {
  if (GetAllowlistedPrefType(pref_name) == settings_api::PrefType::kNone) {
    return settings_private::SetPrefResult::PREF_NOT_FOUND;
  }

  if (IsCrosSetting(pref_name)) {
    return SetCrosSettingsPref(pref_name, value);
  }

  settings_private::GeneratedPrefs* generated_prefs =
      settings_private::GeneratedPrefsFactory::GetForBrowserContext(profile_);
  if (generated_prefs && generated_prefs->HasPref(pref_name)) {
    return generated_prefs->SetPref(pref_name, value);
  }

  PrefService* pref_service = FindServiceForPref(pref_name);

  if (!IsPrefUserModifiable(pref_name)) {
    return settings_private::SetPrefResult::PREF_NOT_MODIFIABLE;
  }

  const PrefService::Preference* pref = pref_service->FindPreference(pref_name);
  if (!pref) {
    return settings_private::SetPrefResult::PREF_NOT_FOUND;
  }

  switch (pref->GetType()) {
    case base::Value::Type::BOOLEAN:
    case base::Value::Type::LIST:
    case base::Value::Type::DICT:
      if (value->type() != pref->GetType()) {
        return settings_private::SetPrefResult::PREF_TYPE_MISMATCH;
      }
      pref_service->Set(pref_name, *value);
      break;
    case base::Value::Type::DOUBLE:
    case base::Value::Type::INTEGER:
      // Explicitly set the double value or the integer value.
      // Otherwise if the number is a whole number like 2.0, it will
      // automatically be of type INTEGER causing type mismatches in
      // PrefService::SetUserPrefValue for doubles, and vice versa.
      if (!value->is_double() && !value->is_int()) {
        return settings_private::SetPrefResult::PREF_TYPE_MISMATCH;
      }
      double double_value;
      double_value = value->GetDouble();

      if (pref->GetType() == base::Value::Type::DOUBLE) {
        pref_service->SetDouble(pref_name, double_value);
      } else {
        pref_service->SetInteger(pref_name, static_cast<int>(double_value));
      }
      break;
    case base::Value::Type::STRING: {
      if (!value->is_string()) {
        return settings_private::SetPrefResult::PREF_TYPE_MISMATCH;
      }

      std::string string_value = value->GetString();
      if (IsPrefTypeURL(pref_name)) {
        GURL fixed = url_formatter::FixupURL(string_value);
        if (fixed.is_valid()) {
          string_value = fixed.spec();
        } else {
          string_value = std::string();
        }
      }

      pref_service->SetString(pref_name, string_value);
      break;
    }
    default:
      return settings_private::SetPrefResult::PREF_TYPE_UNSUPPORTED;
  }

  // TODO(orenb): Process setting metrics here and in the CrOS setting method
  // too (like "ProcessUserMetric" in CoreOptionsHandler).
  return settings_private::SetPrefResult::SUCCESS;
}

settings_private::SetPrefResult PrefsUtil::SetCrosSettingsPref(
    const std::string& pref_name,
    const base::Value* value) {
#if BUILDFLAG(IS_CHROMEOS)
  if (pref_name == ash::kSystemTimezone) {
    const std::string* string_value = value->GetIfString();
    if (!string_value) {
      return settings_private::SetPrefResult::PREF_TYPE_MISMATCH;
    }
    if (!settings_private::IsTimezoneChangeAllowed(profile_)) {
      return settings_private::SetPrefResult::PREF_NOT_MODIFIABLE;
    }
    const user_manager::User* user =
        ash::ProfileHelper::Get()->GetUserByProfile(profile_);
    if (user && ash::system::SetSystemTimezone(
                    CHECK_DEREF(g_browser_process->local_state()), user,
                    *string_value)) {
      return settings_private::SetPrefResult::SUCCESS;
    }
    return settings_private::SetPrefResult::PREF_NOT_MODIFIABLE;
  }

  ash::OwnerSettingsServiceAsh* service =
      ash::OwnerSettingsServiceAshFactory::GetForBrowserContext(profile_);

  if (service && service->HandlesSetting(pref_name) &&
      service->Set(pref_name, *value)) {
    return settings_private::SetPrefResult::SUCCESS;
  }
  return settings_private::SetPrefResult::PREF_NOT_MODIFIABLE;

#else
  return settings_private::SetPrefResult::PREF_NOT_FOUND;
#endif
}

bool PrefsUtil::AppendToListCrosSetting(const std::string& pref_name,
                                        const base::Value& value) {
#if BUILDFLAG(IS_CHROMEOS)
  ash::OwnerSettingsServiceAsh* service =
      ash::OwnerSettingsServiceAshFactory::GetForBrowserContext(profile_);

  return service && service->HandlesSetting(pref_name) &&
         service->AppendToList(pref_name, value);

#else
  return false;
#endif
}

bool PrefsUtil::RemoveFromListCrosSetting(const std::string& pref_name,
                                          const base::Value& value) {
#if BUILDFLAG(IS_CHROMEOS)
  ash::OwnerSettingsServiceAsh* service =
      ash::OwnerSettingsServiceAshFactory::GetForBrowserContext(profile_);

  return service && service->HandlesSetting(pref_name) &&
         service->RemoveFromList(pref_name, value);

#else
  return false;
#endif
}

bool PrefsUtil::IsPrefTypeURL(std::string_view pref_name) {
  return GetAllowlistedPrefType(pref_name) == settings_api::PrefType::kUrl;
}

#if BUILDFLAG(IS_CHROMEOS)
bool PrefsUtil::IsPrefEnterpriseManaged(std::string_view pref_name) {
  policy::BrowserPolicyConnectorAsh* connector =
      g_browser_process->platform_part()->browser_policy_connector_ash();
  if (!connector->IsDeviceEnterpriseManaged()) {
    return false;
  }

  // The enterprise management of ash::kSystemTimezone and
  // ash::prefs::kUserTimezone is determined by the system timezone policies
  // (kSystemTimezonePolicy and kSystemTimezoneAutomaticDetectionPolicy).
  if (pref_name == ash::kSystemTimezone ||
      pref_name == ash::prefs::kUserTimezone) {
    return ash::system::IsTimezonePrefsManaged(
        CHECK_DEREF(g_browser_process->local_state()), std::string(pref_name));
  }

  return IsPrivilegedCrosSetting(pref_name);
}

bool PrefsUtil::IsPrefOwnerControlled(std::string_view pref_name) {
  // ash::kSystemTimezone is global display-only preference and
  // it should appear as disabled, but not owned.
  if (pref_name == ash::kSystemTimezone) {
    return false;
  }

  if (IsPrivilegedCrosSetting(pref_name)) {
    if (!ash::ProfileHelper::IsOwnerProfile(profile_)) {
      return true;
    }
  }
  return false;
}

bool PrefsUtil::IsPrefPrimaryUserControlled(std::string_view pref_name) {
  // ash::kSystemTimezone is read-only, but for the non-primary users
  // it should have "primary user controlled" attribute.
  if (pref_name == ash::prefs::kUserTimezone ||
      pref_name == ash::kSystemTimezone) {
    const user_manager::User* user =
        ash::ProfileHelper::Get()->GetUserByProfile(profile_);
    if (user &&
        user->GetAccountId() !=
            CHECK_DEREF(
                session_manager::SessionManager::Get()->GetPrimarySession())
                .account_id()) {
      return true;
    }
  }
  return false;
}

#endif

bool PrefsUtil::IsPrefSupervisorControlled(const std::string& pref_name) {
  if (pref_name != prefs::kBrowserGuestModeEnabled &&
      pref_name != prefs::kBrowserAddPersonEnabled) {
    return false;
  }
  return profile_->IsChild();
}

bool PrefsUtil::IsPrefUserModifiable(const std::string& pref_name) {
  if (IsSettingReadOnly(pref_name)) {
    return false;
  }

#if BUILDFLAG(IS_CHROMEOS)
  if (pref_name == ash::prefs::kUserTimezone &&
      !settings_private::IsTimezoneChangeAllowed(profile_)) {
    return false;
  }

  // `local_state` is shared by all users, so user-set secure DNS settings must
  // not be stored there.
  if ((pref_name == prefs::kDnsOverHttpsMode ||
       pref_name == prefs::kDnsOverHttpsTemplates) &&
      FindServiceForPref(pref_name) == g_browser_process->local_state() &&
      base::FeatureList::IsEnabled(
          ash::features::kKeepUserSecureDnsOutOfLocalState)) {
    return false;
  }

  // `kLocalStateDevicePeripheralDataAccessEnabled` lives in the device-global
  // Local State and is pushed to pciguard/typecd for the whole device. On
  // consumer devices the authoritative setting is the owner-signed CrosSetting
  // `kDevicePeripheralDataAccessEnabled`, and on enrolled devices only the
  // primary regular user's non-OTR profile may change it.
  if (pref_name == ash::prefs::kLocalStateDevicePeripheralDataAccessEnabled &&
      !CanProfileWriteDevicePeripheralDataAccessPref(profile_)) {
    return false;
  }
#endif

  const PrefService::Preference* profile_pref =
      profile_->GetPrefs()->FindPreference(pref_name);
  if (profile_pref) {
    return profile_pref->IsUserModifiable();
  }

  const PrefService::Preference* local_state_pref =
      g_browser_process->local_state()->FindPreference(pref_name);
  if (local_state_pref) {
    return local_state_pref->IsUserModifiable();
  }

  return false;
}

PrefService* PrefsUtil::FindServiceForPref(std::string_view pref_name) {
  PrefService* user_prefs = profile_->GetPrefs();

#if BUILDFLAG(IS_CHROMEOS)
  // Secure DNS configurations should apply to the current user session. The
  // secure DNS preferences are mapped to local_state, which is applied to the
  // current user session on all platforms except Chrome OS. On Chrome OS,
  // local_state is a global pref service so the user preference has to be
  // explicitly mapped to profile prefs when changed in chrome://settings.
  if (pref_name == prefs::kDnsOverHttpsMode ||
      pref_name == prefs::kDnsOverHttpsTemplates) {
    // Only look at user profiles (e.g., doing this for the Sign-in Profile
    // would lead to problems because it can change its "managed" state during
    // enrollment).
    if (ash::IsUserBrowserContext(profile_) &&
        profile_->GetProfilePolicyConnector()->IsManaged()) {
      return g_browser_process->local_state();
    }
    return user_prefs;
  }
#endif

  // Find which PrefService contains the given pref. Pref names should not
  // be duplicated across services, however if they are, prefer the user's
  // prefs.
  if (user_prefs->FindPreference(pref_name)) {
    return user_prefs;
  }

  if (g_browser_process->local_state()->FindPreference(pref_name)) {
    return g_browser_process->local_state();
  }

  return user_prefs;
}

bool PrefsUtil::IsCrosSetting(std::string_view pref_name) {
#if BUILDFLAG(IS_CHROMEOS)
  return ash::CrosSettings::Get()->IsCrosSettings(pref_name);
#else
  return false;
#endif
}

const Extension* PrefsUtil::GetExtensionControllingPref(
    const settings_api::PrefObject& pref_object) {
  // Look for specific prefs that might be extension controlled. This generally
  // corresponds with some indiciator that should be shown in the settings UI.
  if (pref_object.key == ::prefs::kHomePage) {
    return GetExtensionOverridingHomepage(profile_);
  }

  if (pref_object.key == ::prefs::kRestoreOnStartup) {
    if (pref_object.value->GetInt() == SessionStartupPref::kPrefValueURLs) {
      return GetExtensionOverridingStartupPages(profile_);
    }
  }

  if (pref_object.key == ::prefs::kURLsToRestoreOnStartup) {
    return GetExtensionOverridingStartupPages(profile_);
  }

  if (pref_object.key ==
      DefaultSearchManager::kDefaultSearchProviderDataPrefName) {
    return GetExtensionOverridingSearchEngine(profile_);
  }

  if (pref_object.key == proxy_config::prefs::kProxy) {
    return GetExtensionOverridingProxy(profile_);
  }

  // If it's none of the above, attempt a more general strategy.
  std::string extension_id =
      ExtensionPrefValueMapFactory::GetForBrowserContext(profile_)
          ->GetExtensionControllingPref(pref_object.key);
  if (extension_id.empty()) {
    return nullptr;
  }

  return ExtensionRegistry::Get(profile_)->enabled_extensions().GetByID(
      extension_id);
}

}  // namespace extensions
