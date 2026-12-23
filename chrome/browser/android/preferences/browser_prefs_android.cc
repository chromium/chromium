// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/preferences/browser_prefs_android.h"

#include <string>

#include "build/android_buildflags.h"
#include "chrome/browser/android/preferences/clipboard_android.h"
#include "chrome/browser/android/preferences/pref_names.h"
#include "chrome/browser/android/preferences/shared_preferences_migrator_android.h"
#include "chrome/browser/android/search_permissions/search_permissions_service.h"
#include "chrome/browser/android/usage_stats/usage_stats_bridge.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/new_tab_page/prefs/ntp_pref_names.h"
#include "chrome/browser/notifications/notification_platform_bridge_android.h"
#include "chrome/browser/readaloud/android/prefs.h"
#include "chrome/browser/webauthn/android/cable_module_android.h"
#include "chrome/common/pref_names.h"
#include "components/bookmarks/common/bookmark_bar_visibility_state.h"
#include "components/bookmarks/common/bookmark_pref_names.h"
#include "components/commerce/core/pref_names.h"
#include "components/content_settings/core/common/pref_names.h"
#include "components/feed/core/common/pref_names.h"
#include "components/ntp_tiles/pref_names.h"
#include "components/payments/core/payment_prefs.h"
#include "components/pref_registry/pref_registry_syncable.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/safety_check/safety_check_pref_names.h"
#include "components/signin/public/base/signin_pref_names.h"

namespace android {

namespace {

// Defaults of BookmarkUiPrefs.java: BookmarkRowSortOrder.MANUAL, and
// BookmarkRowDisplayPref.COMPACT on desktop Android or VISUAL otherwise.
// LINT.IfChange(BookmarkUiPrefsDefaults)
constexpr int kDefaultBookmarkRowSortOrder = 5;
#if BUILDFLAG(IS_DESKTOP_ANDROID)
constexpr int kDefaultBookmarkRowDisplay = 0;
#else
constexpr int kDefaultBookmarkRowDisplay = 1;
#endif
// LINT.ThenChange(
//     //chrome/browser/bookmarks/android/java/src/org/chromium/chrome/browser/bookmarks/BookmarkUiPrefs.java:BookmarkRowDisplayPref,
//     //chrome/browser/bookmarks/android/java/src/org/chromium/chrome/browser/bookmarks/BookmarkUiPrefs.java:BookmarkRowSortOrder,
// )

// AdaptiveToolbarButtonVariant::kAuto from
// chrome/browser/ui/android/toolbar/adaptive_toolbar_enums.h, which is not a
// dependency of this target. The enum values are persisted and never change.
constexpr int kAdaptiveToolbarButtonVariantAuto = 5;

}  // namespace

void RegisterPrefs(PrefRegistrySimple* registry) {
  RegisterClipboardAndroidPrefs(registry);
  readaloud::RegisterLocalPrefs(registry);
  webauthn::authenticator::RegisterLocalState(registry);
}

void RegisterUserProfilePrefs(user_prefs::PrefRegistrySyncable* registry) {
  NotificationPlatformBridgeAndroid::RegisterProfilePrefs(registry);
  usage_stats::UsageStatsBridge::RegisterProfilePrefs(registry);
  // Keep sorted by pref name, so that CLs adding prefs rarely conflict.
  registry->RegisterBooleanPref(prefs::kAdaptiveToolbarCustomizationEnabled,
                                true);
  registry->RegisterIntegerPref(prefs::kAdaptiveToolbarCustomizationSetting,
                                kAdaptiveToolbarButtonVariantAuto);
  // Device (tablet) bookmark bar prefs, deliberately not synced. Defaults match
  // BookmarkBarUtils.java.
  registry->RegisterBooleanPref(
      bookmarks::prefs::kBookmarkBarDeviceShowBookmarkBar, false);
  registry->RegisterIntegerPref(
      bookmarks::prefs::kBookmarkBarDeviceVisibilityState,
      static_cast<int>(bookmarks::BookmarkBarVisibilityState::kAlwaysHide));
  registry->RegisterStringPref(bookmarks::prefs::kBookmarksLastUsedParentFolder,
                               std::string());
  registry->RegisterStringPref(bookmarks::prefs::kBookmarksLastUsedUrl,
                               std::string());
  registry->RegisterIntegerPref(bookmarks::prefs::kBookmarksRowDisplay,
                                kDefaultBookmarkRowDisplay);
  registry->RegisterIntegerPref(bookmarks::prefs::kBookmarksRowSortOrder,
                                kDefaultBookmarkRowSortOrder);
  registry->RegisterBooleanPref(glic::prefs::kBottomBarGlicButtonEnabled, true);
  registry->RegisterBooleanPref(
      prefs::kClearBrowsingDataOtherFormsOfHistoryDialogShown, false);
  registry->RegisterInt64Pref(
      commerce::kCommerceSubscriptionsChromeManagedTimestamp, -1);
  registry->RegisterBooleanPref(ntp_prefs::kContentSuggestionsShown, false);
  registry->RegisterBooleanPref(
      prefs::kContextMenuSearchTabWithGoogleLensClicked, false);
  registry->RegisterIntegerPref(prefs::kContextualSearchTapTriggeredPromoCount,
                                0);
  registry->RegisterBooleanPref(prefs::kCrossDeviceImportFinishedAllSettings,
                                true);
  registry->RegisterBooleanPref(prefs::kCrossDeviceImportFinishedNonNtpSettings,
                                false);
  registry->RegisterStringPref(prefs::kCustomTabsLastClientPackage,
                               std::string());
  registry->RegisterBooleanPref(prefs::kCustomTabsLastCloseTabInteraction,
                                false);
  registry->RegisterInt64Pref(prefs::kCustomTabsLastCloseTimestamp, 0);
  registry->RegisterStringPref(prefs::kCustomTabsLastReferrer, std::string());
  registry->RegisterIntegerPref(prefs::kCustomTabsLastTaskId, 0);
  registry->RegisterStringPref(prefs::kCustomTabsLastUrl, std::string());
  registry->RegisterStringPref(
      prefs::kDefaultSearchProviderOsChoiceAppliedToken, std::string());
  registry->RegisterBooleanPref(prefs::kDesktopSiteGlobalSettingDefaultEnabled,
                                false);
  registry->RegisterBooleanPref(prefs::kDesktopSiteWindowSettingEnabled, false);
  registry->RegisterBooleanPref(feed::prefs::kFeedPreviousWidescreenState,
                                false);
  registry->RegisterBooleanPref(glic::prefs::kGlicPromoAccepted, false);
  registry->RegisterBooleanPref(prefs::kHistoryAppSpecificInfoSeen, false);
  registry->RegisterBooleanPref(prefs::kHistoryHomeShowInfo, true);
  registry->RegisterBooleanPref(prefs::kImageDescriptionsDontAskAgain, false);
  registry->RegisterIntegerPref(prefs::kImageDescriptionsJustOnceCount, 0);
  registry->RegisterBooleanPref(prefs::kIncognitoReauthPromoCardEnabled, true);
  registry->RegisterIntegerPref(prefs::kIncognitoReauthPromoShowCount, 0);
  registry->RegisterStringPref(prefs::kLastSystemLocale, std::string());
  registry->RegisterBooleanPref(ntp_prefs::kNtpCustomizationThemeSnackbarShown,
                                false);
  registry->RegisterInt64Pref(
      ntp_prefs::kNtpCustomizationThemeTipBottomSheetShownTimestamp, 0);
  registry->RegisterIntegerPref(ntp_prefs::kNtpMvtAiModeTileIndex, 0);
  registry->RegisterBooleanPref(prefs::kOsAdvancedProtectionSettingEnabled,
                                false);
  registry->RegisterInt64Pref(prefs::kOsAdvancedProtectionSettingUpdatedTime,
                              0);
  registry->RegisterInt64Pref(
      commerce::kPriceTrackingAnnotationsEnabledMetricsTimestamp, 0);
  registry->RegisterStringPref(
      commerce::kPriceTrackingChromeManagedNotificationsTimestamps,
      std::string());
  registry->RegisterBooleanPref(
      commerce::kPriceTrackingPriceWelcomeMessageCardEnabled, true);
  registry->RegisterIntegerPref(
      commerce::kPriceTrackingPriceWelcomeMessageCardShowCount, 0);
  registry->RegisterStringPref(commerce::kPriceTrackingTabIdsWithPriceDrop,
                               std::string());
  registry->RegisterBooleanPref(commerce::kPriceTrackingTrackPricesOnTabs,
                                true);
  registry->RegisterStringPref(
      commerce::kPriceTrackingUserManagedNotificationsTimestamps,
      std::string());
  registry->RegisterInt64Pref(prefs::kReaderModeActionFirstShownTimestamp, -1);
  registry->RegisterIntegerPref(prefs::kReaderModeActionShowCount, 0);
  registry->RegisterIntegerPref(prefs::kReaderModeActionSuppressionCount, 0);
  registry->RegisterInt64Pref(prefs::kReaderModeActionSuppressionEndTimestamp,
                              -1);
  registry->RegisterInt64Pref(safety_check::prefs::kSafetyCheckLastRunTimestamp,
                              0);
  registry->RegisterStringPref(prefs::kSettingsSearchRecentEntries,
                               std::string());
  registry->RegisterStringPref(prefs::kSharingLastSharedComponentName,
                               std::string());
  registry->RegisterInt64Pref(prefs::kSyncErrorMessageShownAtTime, 0);
  // Registered for other platforms in tabs::RegisterProfilePrefs().
  registry->RegisterBooleanPref(prefs::kVerticalTabsCollapsedState, false);
  registry->RegisterInt64Pref(prefs::kVerticalTabsEnabledTimestamp, 0);
  // Registered for other platforms in tabs::RegisterProfilePrefs().
  registry->RegisterBooleanPref(prefs::kVerticalTabsExpandOnHoverEnabled, true);
  // Registered for other platforms in tabs::RegisterProfilePrefs().
  registry->RegisterIntegerPref(prefs::kVerticalTabsUncollapsedWidth, 0);
  registry->RegisterIntegerPref(
      prefs::kWebSigninAccountPickerActiveDismissalCount, 0);
}

base::span<const MigratedPref> GetMigratedPrefs() {
  using enum shared_preferences::SharedPreferenceType;
  // Keep sorted by SharedPreferences key, so that CLs adding keys rarely
  // conflict. Mark each entry with the date it was added, and remove it after
  // about a year.
  static constexpr MigratedPref kMigratedPrefs[] = {
      // Added 12/2026. Also copy values equal to the default: an explicit
      // choice of the default takes precedence over a recommended policy and
      // stops the bookmark bar IPH, and readers use HasPrefPath() to detect it.
      {"Chrome.BookmarkBar.BookmarkBarVisibilityState",
       bookmarks::prefs::kBookmarkBarDeviceVisibilityState, kInt,
       /*copy_default_value=*/true},
      // Added 12/2026. Copies default values, see above.
      {"Chrome.BookmarkBar.ShowBookmarkBar",
       bookmarks::prefs::kBookmarkBarDeviceShowBookmarkBar, kBoolean,
       /*copy_default_value=*/true},
      // Added 12/2026.
      {"Chrome.AccountPickerBottomSheet.ConsecutiveActiveDismissalCount",
       prefs::kWebSigninAccountPickerActiveDismissalCount, kInt},
      // Added 12/2026.
      {"Chrome.AdaptiveToolbarCustomization.Enabled",
       prefs::kAdaptiveToolbarCustomizationEnabled, kBoolean},
      // Added 12/2026.
      {"Chrome.AdaptiveToolbarCustomization.Settings",
       prefs::kAdaptiveToolbarCustomizationSetting, kInt},
      // Added 12/2026.
      {"Chrome.Bookmarks.BookmarkRowDisplay",
       bookmarks::prefs::kBookmarksRowDisplay, kInt},
      // Added 12/2026.
      {"Chrome.Bookmarks.BookmarkRowSortOrder",
       bookmarks::prefs::kBookmarksRowSortOrder, kInt},
      // Added 12/2026.
      {"Chrome.BottomBar.GlicButtonEnabled",
       glic::prefs::kBottomBarGlicButtonEnabled, kBoolean},
      // Added 12/2026.
      {"Chrome.CommerceSubscriptions.ChromeManagedTimestamp",
       commerce::kCommerceSubscriptionsChromeManagedTimestamp, kLong},
      // Added 12/2026.
      {"Chrome.ContextMenu.SearchTabWithGoogleLensClicked",
       prefs::kContextMenuSearchTabWithGoogleLensClicked, kBoolean},
      // Added 12/2026.
      {"Chrome.CrossDeviceImport.FinishedAllSettings",
       prefs::kCrossDeviceImportFinishedAllSettings, kBoolean},
      // Added 12/2026. Only copied if "FinishedNonNtpSettings" is unset, see
      // MigrateSharedPreferencesToProfilePrefs().
      {"Chrome.CrossDeviceImport.FinishedBottomOmnibox",
       prefs::kCrossDeviceImportFinishedNonNtpSettings, kBoolean},
      // Added 12/2026.
      {"Chrome.CrossDeviceImport.FinishedNonNtpSettings",
       prefs::kCrossDeviceImportFinishedNonNtpSettings, kBoolean},
      // Added 12/2026.
      {"Chrome.CustomTabs.LastClientPackage",
       prefs::kCustomTabsLastClientPackage, kString},
      // Added 12/2026.
      {"Chrome.CustomTabs.LastCloseTabInteraction",
       prefs::kCustomTabsLastCloseTabInteraction, kBoolean},
      // Added 12/2026.
      {"Chrome.CustomTabs.LastCloseTimestamp",
       prefs::kCustomTabsLastCloseTimestamp, kLong},
      // Added 12/2026.
      {"Chrome.CustomTabs.LastReferrer", prefs::kCustomTabsLastReferrer,
       kString},
      // Added 12/2026.
      {"Chrome.CustomTabs.LastTaskId", prefs::kCustomTabsLastTaskId, kInt},
      // Added 12/2026.
      {"Chrome.Feed.PreviousWidescreenState",
       feed::prefs::kFeedPreviousWidescreenState, kBoolean},
      // Added 12/2026.
      {"Chrome.Glic.PromoAccepted", glic::prefs::kGlicPromoAccepted, kBoolean,
       /*copy_default_value=*/true},
      // Added 12/2026.
      {"Chrome.History.AppSpecificInfoSeen", prefs::kHistoryAppSpecificInfoSeen,
       kBoolean},
      // Added 12/2026.
      {"Chrome.HomeModules.Enabled",
       ntp_tiles::prefs::kMagicStackHomeModuleEnabled, kBoolean,
       /*copy_default_value=*/false, /*overwrite_existing=*/true},
      // Added 12/2026. The native prefs used to mirror these keys, so they may
      // hold stale values.
      {"Chrome.HomeModules.ModuleType.0",
       ntp_tiles::prefs::kTabResumptionHomeModuleEnabled, kBoolean,
       /*copy_default_value=*/false, /*overwrite_existing=*/true},
      // Added 12/2026.
      {"Chrome.HomeModules.ModuleType.1",
       commerce::kPriceTrackingHomeModuleEnabled, kBoolean,
       /*copy_default_value=*/false, /*overwrite_existing=*/true},
      // Added 12/2026.
      {"Chrome.HomeModules.ModuleType.3",
       safety_check::prefs::kSafetyCheckHomeModuleEnabled, kBoolean,
       /*copy_default_value=*/false, /*overwrite_existing=*/true},
      // Added 12/2026.
      {"Chrome.HomeModules.ModuleType.5",
       ntp_tiles::prefs::kAuxiliarySearchHomeModuleEnabled, kBoolean},
      // Added 12/2026.
      {"Chrome.HomeModules.ModuleType.6",
       ntp_tiles::prefs::kTipsHomeModuleEnabled, kBoolean,
       /*copy_default_value=*/false, /*overwrite_existing=*/true},
      // Added 12/2026.
      {"Chrome.ImageDescriptions.DontAskAgain",
       prefs::kImageDescriptionsDontAskAgain, kBoolean},
      // Added 12/2026.
      {"Chrome.ImageDescriptions.JustOnceCount",
       prefs::kImageDescriptionsJustOnceCount, kInt},
      // Added 12/2026.
      {"Chrome.IncognitoReauth.PromoCardEnabled",
       prefs::kIncognitoReauthPromoCardEnabled, kBoolean},
      // Added 12/2026.
      {"Chrome.IncognitoReauth.PromoShowCount",
       prefs::kIncognitoReauthPromoShowCount, kInt},
      // Added 12/2026.
      {"Chrome.NtpAurora.AiModeTileIndex", ntp_prefs::kNtpMvtAiModeTileIndex,
       kInt},
      // Added 12/2026.
      {"Chrome.NtpCustomization.ThemeIsSnackbarShown",
       ntp_prefs::kNtpCustomizationThemeSnackbarShown, kBoolean},
      // Added 12/2026.
      {"Chrome.NtpCustomization.ThemeTipBottomSheetShownTimestampMs",
       ntp_prefs::kNtpCustomizationThemeTipBottomSheetShownTimestamp, kLong},
      // Added 12/2026.
      {"Chrome.OsAdvancedProtection.DefaultEnabled",
       prefs::kOsAdvancedProtectionSettingEnabled, kBoolean},
      // Added 12/2026.
      {"Chrome.OsAdvancedProtection.UpdatedTime",
       prefs::kOsAdvancedProtectionSettingUpdatedTime, kLong},
      // Added 12/2026.
      {"Chrome.PriceTracking.AnnotationsEnabledMetricsTimestamp",
       commerce::kPriceTrackingAnnotationsEnabledMetricsTimestamp, kLong},
      // Added 12/2026.
      {"Chrome.PriceTracking.ChromeManagedNotificationsTimestamps",
       commerce::kPriceTrackingChromeManagedNotificationsTimestamps, kString},
      // Added 12/2026.
      {"Chrome.PriceTracking.PriceWelcome",
       commerce::kPriceTrackingPriceWelcomeMessageCardEnabled, kBoolean},
      // Added 12/2026.
      {"Chrome.PriceTracking.PriceWelcomeShowCount",
       commerce::kPriceTrackingPriceWelcomeMessageCardShowCount, kInt},
      // Added 12/2026.
      {"Chrome.PriceTracking.TrackPricesOnTabs",
       commerce::kPriceTrackingTrackPricesOnTabs, kBoolean},
      // Added 12/2026.
      {"Chrome.PriceTracking.UserManagedNotificationsTimestamps",
       commerce::kPriceTrackingUserManagedNotificationsTimestamps, kString},
      // Added 12/2026.
      {"Chrome.ReaderMode.ActionFirstShownTimestamp",
       prefs::kReaderModeActionFirstShownTimestamp, kLong},
      // Added 12/2026.
      {"Chrome.ReaderMode.ActionShowCount", prefs::kReaderModeActionShowCount,
       kInt},
      // Added 12/2026.
      {"Chrome.ReaderMode.ActionSuppressionCount",
       prefs::kReaderModeActionSuppressionCount, kInt},
      // Added 12/2026.
      {"Chrome.ReaderMode.ActionSuppressionEndTimestamp",
       prefs::kReaderModeActionSuppressionEndTimestamp, kLong},
      // Added 12/2026.
      {"Chrome.RequestDesktopSiteGlobalSetting.DefaultEnabled",
       prefs::kDesktopSiteGlobalSettingDefaultEnabled, kBoolean},
      // Added 12/2026.
      {"Chrome.SafetyCheck.LastRunTimestamp",
       safety_check::prefs::kSafetyCheckLastRunTimestamp, kLong},
      // Added 12/2026.
      {"Chrome.Settings.RecentSearchEntries",
       prefs::kSettingsSearchRecentEntries, kString},
      // Added 12/2026.
      {"Chrome.Sharing.LastSharedComponentName",
       prefs::kSharingLastSharedComponentName, kString},
      // Added 12/2026.
      {"Chrome.VerticalTabs.Collapsed", prefs::kVerticalTabsCollapsedState,
       kBoolean},
      // Added 12/2026.
      {"Chrome.VerticalTabs.EnabledTimestamp",
       prefs::kVerticalTabsEnabledTimestamp, kLong},
      // Added 12/2026.
      {"Chrome.VerticalTabs.ExpandOnHover",
       prefs::kVerticalTabsExpandOnHoverEnabled, kBoolean},
      // Added 12/2026.
      {"Chrome.VerticalTabs.UserResizedWidthDp",
       prefs::kVerticalTabsUncollapsedWidth, kInt},
      // Added 12/2026.
      {"content_suggestions_shown", ntp_prefs::kContentSuggestionsShown,
       kBoolean},
      // Added 12/2026.
      {"contextual_search_tap_triggered_promo_count",
       prefs::kContextualSearchTapTriggeredPromoCount, kInt},
      // Added 12/2026.
      {"enhanced_bookmark_last_used_parent_folder",
       bookmarks::prefs::kBookmarksLastUsedParentFolder, kString},
      // Added 12/2026.
      {"enhanced_bookmark_last_used_url",
       bookmarks::prefs::kBookmarksLastUsedUrl, kString},
      // Added 12/2026.
      {"history_home_show_info", prefs::kHistoryHomeShowInfo, kBoolean},
      // Added 12/2026.
      {"locale", prefs::kLastSystemLocale, kString},
      // Added 12/2026.
      {"org.chromium.chrome.browser.settings.privacy."
       "PREF_OTHER_FORMS_OF_HISTORY_DIALOG_SHOWN",
       prefs::kClearBrowsingDataOtherFormsOfHistoryDialogShown, kBoolean},
      // Added 12/2026.
      {"payment_complete_once", payments::kPaymentsFirstTransactionCompleted,
       kBoolean},
      // Added 12/2026.
      {"pref_last_custom_tab_url", prefs::kCustomTabsLastUrl, kString},
      // Added 12/2026.
      {"sync_error_infobar_shown_shown_at_time",
       prefs::kSyncErrorMessageShownAtTime, kLong},
  };
  return kMigratedPrefs;
}

base::span<const MigratedPrefixPref> GetMigratedPrefixPrefs() {
  using enum shared_preferences::SharedPreferenceType;
  // Keep sorted by SharedPreferences prefix. Mark each entry with the date it
  // was added, and remove it after about a year.
  static constexpr MigratedPrefixPref kMigratedPrefixPrefs[] = {
      // Added 12/2026.
      {"payment_instrument_use_count_", payments::kPaymentsAppUseCounts, kInt},
      // Added 12/2026.
      {"payment_instrument_use_date_", payments::kPaymentsAppUseDates, kLong},
  };
  return kMigratedPrefixPrefs;
}

void MigrateSharedPreferencesToProfilePrefs(
    PrefService* profile_prefs,
    const base::FilePath& profile_path) {
  // Added 12/2026. The deprecated "FinishedBottomOmnibox" key was only read as
  // the fallback for an unset "FinishedNonNtpSettings" key, so it is dropped if
  // that key is set. This checks the key rather than the pref, since the
  // migration doesn't copy a value equal to the pref's default. Dropping the
  // key from any profile is fine since its value is unused.
  if (shared_preferences::ContainsKey(
          "Chrome.CrossDeviceImport.FinishedNonNtpSettings")) {
    shared_preferences::ClearKey(
        "Chrome.CrossDeviceImport.FinishedBottomOmnibox");
  }

  shared_preferences::SharedPreferencesMigrator migrator(profile_prefs,
                                                         profile_path);
  for (const MigratedPref& pref : GetMigratedPrefs()) {
    migrator.Migrate(pref.shared_preference_key, pref.pref_name, pref.type,
                     pref.copy_default_value, pref.overwrite_existing);
  }
  for (const MigratedPrefixPref& pref : GetMigratedPrefixPrefs()) {
    migrator.MigratePrefixToDict(pref.shared_preference_prefix, pref.pref_name,
                                 pref.type);
  }
}

}  // namespace android
