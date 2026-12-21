// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/model/prefs/local_state_prefs.h"

#import <array>
#import <string>

#import "base/time/time.h"
#import "components/autofill/core/common/autofill_prefs.h"
#import "components/breadcrumbs/core/breadcrumbs_status.h"
#import "components/component_updater/component_updater_service.h"
#import "components/enterprise/browser/groups/groups_prefs.h"
#import "components/enterprise/browser/reporting/prefs.h"
#import "components/enterprise/client_certificates/core/prefs.h"
#import "components/enterprise/idle/idle_pref_names.h"
#import "components/feature_engagement/public/pref_names.h"
#import "components/language/core/browser/pref_names.h"
#import "components/metrics/metrics_pref_names.h"
#import "components/network_time/network_time_tracker.h"
#import "components/omnibox/browser/omnibox_prefs.h"
#import "components/optimization_guide/core/delivery/prefs.h"
#import "components/optimization_guide/core/model_execution/on_device_prefs.h"
#import "components/optimization_guide/core/model_quality/model_quality_prefs.h"
#import "components/password_manager/core/browser/password_manager.h"
#import "components/policy/core/browser/browser_policy_connector.h"
#import "components/policy/core/common/local_test_policy_provider.h"
#import "components/policy/core/common/policy_statistics_collector.h"
#import "components/prefs/pref_registry_simple.h"
#import "components/proxy_config/pref_proxy_config_tracker_impl.h"
#import "components/segmentation_platform/embedder/home_modules/home_modules_card_registry.h"
#import "components/segmentation_platform/embedder/home_modules/tips_manager/tips_manager.h"
#import "components/sessions/core/session_id_generator.h"
#import "components/signin/core/browser/active_primary_accounts_metrics_recorder.h"
#import "components/signin/public/base/signin_pref_names.h"
#import "components/signin/public/browser/account_switching_promo_prefs.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/update_client/update_client.h"
#import "components/variations/service/variations_service.h"
#import "components/web_resource/web_resource_pref_names.h"
#import "components/webui/chrome_urls/pref_names.h"
#import "components/webui/flags/pref_service_flags_storage.h"
#import "ios/chrome/app/variations_app_state_agent.h"
#import "ios/chrome/browser/default_browser/default_status/model/default_browser_api_manager.h"
#import "ios/chrome/browser/download/model/auto_deletion/auto_deletion_service.h"
#import "ios/chrome/browser/incognito_reauth/ui_bundled/incognito_reauth_scene_agent.h"
#import "ios/chrome/browser/memory/model/memory_debugger_manager.h"
#import "ios/chrome/browser/metrics/model/ios_chrome_metrics_service_client.h"
#import "ios/chrome/browser/ntp/model/set_up_list_prefs.h"
#import "ios/chrome/browser/policy/model/policy_util.h"
#import "ios/chrome/browser/push_notification/model/push_notification_service.h"
#import "ios/chrome/browser/safety_check/model/ios_chrome_safety_check_manager.h"
#import "ios/chrome/browser/safety_check/model/ios_chrome_safety_check_manager_constants.h"
#import "ios/chrome/browser/shared/model/prefs/deprecated_preference.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/profile_attributes_storage_ios.h"
#import "ios/chrome/browser/tips_notifications/model/tips_notification_client.h"
#import "ios/chrome/browser/upgrade/model/upgrade_constants.h"
#import "ios/chrome/common/app_group/app_group_constants.h"

namespace {

// Deprecated local state prefs. Year+ old items should be pruned periodically.
constexpr auto kDeprecatedPreferences = std::to_array<DeprecatedPreference>({
    // Deprecated 01/2026.
    {
        .kind = PreferenceKind::kList,
        .name = "ios.home_customization.magic_stack"
                ".safety_check.notifications_shown",
    },
    {
        .kind = PreferenceKind::kList,
        .name = "ios.bottom_omnibox_by_default",
    },

    // Deprecated 02/2026.
    {
        .kind = PreferenceKind::kBoolean,
        .name = "ios.parcel_tracking.policy_enabled",
    },

    // Deprecated 05/2026.
    {
        .kind = PreferenceKind::kTime,
        .name = "ios.next_sso_recall_time",
    },

    // Deprecated 07/2026.
    {
        .kind = PreferenceKind::kInteger,
        .name = "user_experience_metrics.reporting_level",
    },
    {
        .kind = PreferenceKind::kBoolean,
        .name = "user_experience_metrics.consent_migration_done",
    },
    {
        .kind = PreferenceKind::kBoolean,
        .name = "user_experience_metrics.consent_restructure_feature_state",
    },
    {
        .kind = PreferenceKind::kTime,
        .name = "management.platform.last_log_time",
    },

    // Deprecated 08/2026.
    {
        .kind = PreferenceKind::kTime,
        .name = "ios.waiting_for_multi_profile_forced_migration_timestamp",
    },

    // Deprecated 10/2026.
    {
        .kind = PreferenceKind::kList,
        .name = "ios.welcomeback.eligible_items",
    },

    // Deprecated 11/2026.
    {
        .kind = PreferenceKind::kUint64,
        .name = "private_metrics.puma.client_id.rc",
    },

    // Deprecated 12/2026.
    {
        .kind = PreferenceKind::kTime,
        .name = "ios.sendtab.last_opened_timestamp",
    },
    {
        .kind = PreferenceKind::kList,
        .name = "overflow_menu.new_destinations",
    },
    {
        .kind = PreferenceKind::kInteger,
        .name = "set_up_list.safari_import_item.state",
    },
    {
        .kind = PreferenceKind::kInteger,
        .name = "set_up_list.background_customization_item.state",
    },
});

}  // namespace

void RegisterLocalStatePrefs(PrefRegistrySimple* registry) {
  autofill::prefs::RegisterLocalStatePrefs(registry);
  breadcrumbs::RegisterPrefs(registry);
  ProfileAttributesStorageIOS::RegisterPrefs(registry);
  chrome_urls::RegisterPrefs(registry);
  client_certificates::RegisterLocalStatePrefs(registry);
  enterprise_groups::RegisterLocalStatePrefs(registry);
  enterprise_reporting::RegisterLocalStatePrefs(registry);
  flags_ui::PrefServiceFlagsStorage::RegisterPrefs(registry);
  signin::IdentityManager::RegisterLocalStatePrefs(registry);
  IOSChromeMetricsServiceClient::RegisterPrefs(registry);
  network_time::NetworkTimeTracker::RegisterPrefs(registry);
  omnibox::RegisterLocalStatePrefs(registry);
  policy::BrowserPolicyConnector::RegisterPrefs(registry);
  policy::LocalTestPolicyProvider::RegisterLocalStatePrefs(registry);
  policy::PolicyStatisticsCollector::RegisterPrefs(registry);
  PrefProxyConfigTrackerImpl::RegisterPrefs(registry);
  segmentation_platform::TipsManager::RegisterLocalPrefs(registry);
  segmentation_platform::home_modules::HomeModulesCardRegistry::
      RegisterLocalStatePrefs(registry);
  sessions::SessionIdGenerator::RegisterPrefs(registry);
  set_up_list_prefs::RegisterPrefs(registry);
  signin::ActivePrimaryAccountsMetricsRecorder::RegisterLocalStatePrefs(
      registry);
  signin::RegisterAccountSwitchingPromoLocalStatePrefs(registry);
  update_client::RegisterPrefs(registry);
  variations::VariationsService::RegisterPrefs(registry);
  component_updater::RegisterComponentUpdateServicePrefs(registry);
  segmentation_platform::SegmentationPlatformService::RegisterLocalStatePrefs(
      registry);
  optimization_guide::prefs::RegisterLocalStatePrefs(registry);
  optimization_guide::model_execution::prefs::RegisterLocalStatePrefs(registry);
  optimization_guide::RegisterModelQualityLocalStatePrefs(registry);
  PushNotificationService::RegisterLocalStatePrefs(registry);
  TipsNotificationClient::RegisterLocalStatePrefs(registry);
  auto_deletion::AutoDeletionService::RegisterLocalStatePrefs(registry);
  feature_engagement::RegisterLocalStatePrefs(registry);
  DefaultBrowserAPIManager::RegisterLocalStatePrefs(registry);

  // Preferences related to the profile manager.
  registry->RegisterStringPref(prefs::kLastUsedProfile, std::string());
  registry->RegisterBooleanPref(prefs::kLegacyProfileHidden, false);
  registry->RegisterDictionaryPref(prefs::kLegacyProfileMap);
  registry->RegisterDictionaryPref(prefs::kSceneSessionIdentifierMap);
  registry->RegisterStringPref(prefs::kLastConnectedSceneIdentifier, "");

  [MemoryDebuggerManager registerLocalState:registry];
  [IncognitoReauthSceneAgent registerLocalState:registry];
  [VariationsAppStateAgent registerLocalState:registry];

  // Preferences related to the application context.
  registry->RegisterStringPref(language::prefs::kApplicationLocale,
                               std::string());
  registry->RegisterBooleanPref(prefs::kEulaAccepted, false);
  registry->RegisterBooleanPref(metrics::prefs::kMetricsReportingEnabled,
                                false);
  registry->RegisterTimePref(prefs::kAgeMismatchSignoutTimestamp, base::Time());

  registry->RegisterDictionaryPref(prefs::kOverflowMenuDestinationUsageHistory,
                                   PrefRegistry::LOSSY_PREF);
  registry->RegisterTimePref(enterprise_idle::prefs::kLastActiveTimestamp,
                             base::Time(), PrefRegistry::LOSSY_PREF);
  registry->RegisterListPref(prefs::kOverflowMenuDestinationsOrder);
  registry->RegisterListPref(prefs::kOverflowMenuHiddenDestinations);
  registry->RegisterDictionaryPref(prefs::kOverflowMenuDestinationBadgeData);
  registry->RegisterDictionaryPref(prefs::kOverflowMenuActionsOrder);
  registry->RegisterBooleanPref(
      prefs::kOverflowMenuDestinationUsageHistoryEnabled, true);

  // Preferences related to Enterprise policies.
  registry->RegisterListPref(prefs::kRestrictAccountsToPatterns);
  registry->RegisterIntegerPref(prefs::kBrowserSigninPolicy,
                                static_cast<int>(BrowserSigninMode::kEnabled));
  registry->RegisterBooleanPref(prefs::kSigninAllowedOnDevice, true);
  registry->RegisterBooleanPref(prefs::kAppStoreRatingPolicyEnabled, true);

  registry->RegisterBooleanPref(prefs::kLensCameraAssistedSearchPolicyAllowed,
                                true);

  // Registers prefs to count the remaining number of times autofill branding
  // animation should perform. Defaults to 2, which is the maximum number of
  // times a user should see autofill branding animation after installation.
  registry->RegisterIntegerPref(
      prefs::kAutofillBrandingIconAnimationRemainingCount, 2);
  // Register other autofill branding prefs.
  registry->RegisterIntegerPref(prefs::kAutofillBrandingIconDisplayCount, 0);

  registry->RegisterIntegerPref(
      prefs::kIosCredentialProviderPromoLastActionTaken, -1);
  registry->RegisterTimePref(prefs::kIosCredentialProviderPromoDisplayTime,
                             base::Time());

  registry->RegisterBooleanPref(prefs::kIosCredentialProviderPromoStopPromo,
                                false);

  registry->RegisterIntegerPref(prefs::kIosCredentialProviderPromoSource, 0);

  registry->RegisterBooleanPref(prefs::kIosCredentialProviderPromoPolicyEnabled,
                                true);

  registry->RegisterTimePref(prefs::kIosSuccessfulLoginWithExistingPassword,
                             base::Time());

  registry->RegisterTimePref(prefs::kIosDefaultBrowserBlueDotPromoFirstDisplay,
                             base::Time());

  registry->RegisterTimePref(prefs::kIosDefaultBrowserFREPromoShownTime,
                             base::Time());

  registry->RegisterIntegerPref(prefs::kIosDefaultBrowserPromoLastAction, -1);
  registry->RegisterIntegerPref(prefs::kIosDefaultBrowserPromoLastActionSurface,
                                0);

  registry->RegisterIntegerPref(
      prefs::kIosDefaultBrowserPromoOpportunityFirstTimeCohort, 0);

  // Preferences related to the new Safety Check Manager.
  registry->RegisterStringPref(
      prefs::kIosSafetyCheckManagerUpdateCheckResult,
      NameForSafetyCheckState(UpdateChromeSafetyCheckState::kDefault),
      PrefRegistry::LOSSY_PREF);
  registry->RegisterStringPref(
      prefs::kIosSafetyCheckManagerSafeBrowsingCheckResult,
      NameForSafetyCheckState(SafeBrowsingSafetyCheckState::kDefault),
      PrefRegistry::LOSSY_PREF);
  registry->RegisterTimePref(prefs::kIosSafetyCheckManagerLastRunTime,
                             base::Time(), PrefRegistry::LOSSY_PREF);
  // TODO(crbug.com/40930653): Remove this Pref when Settings Safety Check is
  // refactored to use the new Safety Check Manager.
  registry->RegisterTimePref(prefs::kIosSettingsSafetyCheckLastRunTime,
                             base::Time());

  registry->RegisterStringPref(kIOSChromeNextVersionKey, std::string());
  registry->RegisterStringPref(kIOSChromeUpgradeURLKey, std::string());
  registry->RegisterTimePref(kLastInfobarDisplayTimeKey, base::Time());

  // Preferences related to the Docking Promo feature (used only if
  // `kIOSDockingPromoForEligibleUsersOnly` is enabled).
  registry->RegisterBooleanPref(prefs::kIosDockingPromoEligibilityMet, false);

  registry->RegisterTimePref(prefs::kLensLastOpened, base::Time());

  // Register pref used to determine if OS Lockdown Mode is enabled.
  registry->RegisterBooleanPref(prefs::kOSLockdownModeEnabled, false);

  // Register pref used to determine if Browser Lockdown Mode is enabled.
  registry->RegisterBooleanPref(prefs::kBrowserLockdownModeEnabled, false);

  registry->RegisterTimePref(
      prefs::kIosSafetyCheckNotificationFirstPresentTimestamp, base::Time());

  // Preferences related to the Safety Check Notifications feature.
  registry->RegisterIntegerPref(prefs::kIosSafetyCheckNotificationsLastSent,
                                -1);
  registry->RegisterIntegerPref(
      prefs::kIosSafetyCheckNotificationsLastTriggered, -1);

  password_manager::PasswordManager::RegisterLocalPrefs(registry);

  // Prefs used to skip too frequent identity confirmation snackbar prompt.
  registry->RegisterTimePref(prefs::kIdentityConfirmationSnackbarLastPromptTime,
                             base::Time());

  registry->RegisterIntegerPref(
      prefs::kIdentityConfirmationSnackbarDisplayCount, 0);

  // Register pref storing whether the Incognito interstitial for third-party
  // intents is enabled.
  registry->RegisterBooleanPref(prefs::kIncognitoInterstitialEnabled, false);

  registry->RegisterIntegerPref(prefs::kAddressBarSettingsNewBadgeShownCount,
                                0);

  registry->RegisterIntegerPref(prefs::kBWGSettingsNewBadgeShownCount, 0);

  registry->RegisterIntegerPref(
      prefs::kProminenceNotificationAlertImpressionCount, 0);

  registry->RegisterIntegerPref(prefs::kChromeDataRegionSetting, 0);

  registry->RegisterBooleanPref(prefs::kYoutubeIncognitoHasBeenShown, false);

  registry->RegisterBooleanPref(prefs::kHasSwitchedAccountsViaWebFlow, false);

  // Pref used to force multi-profile migration.
  registry->RegisterBooleanPref(prefs::kMultiProfileForcedMigrationDone, false);

  registry->RegisterTimePref(
      prefs::kSigninStartupPromoLastShownTimeWithRandomOffset, base::Time());

  // Prefs for managing the logging of install attribution.
  registry->RegisterIntegerPref(prefs::kIOSGMOSKOLastAttributionPlacementID, 0);
  registry->RegisterTimePref(prefs::kIOSGMOSKOPlacementIDNextLogDate,
                             base::Time());
  registry->RegisterIntegerPref(prefs::kIOSGMOSKOLastAttributionWindowType, 0);
  registry->RegisterIntegerPref(prefs::kIOSAppPreviewLastAttributionPlacementID,
                                0);
  registry->RegisterTimePref(prefs::kIOSAppPreviewPlacementIDNextLogDate,
                             base::Time());
  registry->RegisterIntegerPref(prefs::kIOSAppPreviewLastAttributionWindowType,
                                0);

  registry->RegisterTimePref(prefs::kLastRecordedActiveDay, base::Time());
  registry->RegisterIntegerPref(prefs::kLastRecordedActiveDaysInPast28Days, -1);

  registry->RegisterBooleanPref(prefs::kMigrateWidgetsPrefs, false);

  registry->RegisterTimePref(prefs::kLensOverlayLastPresented, base::Time());

  registry->RegisterBooleanPref(prefs::kWidgetsForMultiProfile, false);

  registry->RegisterTimePref(prefs::kIosGeolocationSystemPromptLastShownTime,
                             base::Time());

  registry->RegisterListPref(prefs::kFirstRunDeferredScreens);

  // Register deprecated prefs.
  RegisterDeprecatedPreferences(registry, kDeprecatedPreferences);
}

void MigrateObsoleteLocalStatePrefs(PrefService* prefs) {
  MigrateAndClearDeprecatedPreferences(prefs, kDeprecatedPreferences);
}

void MigrateObsoleteUserDefault() {
  NSUserDefaults* defaults = [NSUserDefaults standardUserDefaults];

  // Added 03/2026
  [defaults removeObjectForKey:@"fre_timestamp_migration_done"];
  [defaults removeObjectForKey:@"promo_interest_event_migration_done"];
  [defaults removeObjectForKey:@"promo_impressions_migration_done"];
  [defaults removeObjectForKey:@"lastSignificantUserEvent"];
  [defaults removeObjectForKey:@"lastSignificantUserEventMadeForIOS"];
  [defaults removeObjectForKey:@"lastSignificantUserEventAllTabs"];
  [defaults removeObjectForKey:@"lastSignificantUserEventStaySafe"];

  // Added 04/2026
  [defaults removeObjectForKey:@"displayedPromoCount"];
  [defaults removeObjectForKey:@"genericPromoInteractionCount"];
  [defaults removeObjectForKey:@"tailoredPromoInteractionCount"];
  [defaults removeObjectForKey:@"userHasInteractedWithFullscreenPromo"];
  [defaults removeObjectForKey:@"userHasInteractedWithTailoredFullscreenPromo"];
  [defaults removeObjectForKey:@"userHasInteractedWithFirstRunPromo"];
  [defaults removeObjectForKey:@"lastTimeUserInteractedWithFullscreenPromo"];

  // Added 06/2026.
  NSUserDefaults* app_group_defaults = app_group::GetGroupUserDefaults();
  [app_group_defaults removeObjectForKey:@"SuggestedItems"];
  [app_group_defaults removeObjectForKey:@"SuggestedItemsLastModificationDate"];

  // Added 12/2026.
  [defaults removeObjectForKey:@"FullscreenSigninPromoManagerMigrationDone"];
  NSUserDefaults* common_defaults = app_group::GetCommonGroupUserDefaults();
  NSMutableDictionary* capabilities = [[common_defaults
      dictionaryForKey:app_group::kChromeCapabilitiesPreference] mutableCopy];
  NSString* const kObsoleteShareDefaultBrowserStatusKey =
      @"SupportShareDefaultBrowserStatus";
  if (capabilities[kObsoleteShareDefaultBrowserStatusKey]) {
    [capabilities removeObjectForKey:kObsoleteShareDefaultBrowserStatusKey];
    [common_defaults setObject:capabilities
                        forKey:app_group::kChromeCapabilitiesPreference];
  }
}
