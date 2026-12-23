// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_PREFERENCES_PREF_NAMES_H_
#define CHROME_BROWSER_ANDROID_PREFERENCES_PREF_NAMES_H_

// Android-only profile prefs, typically migrated from SharedPreferences, that
// don't belong in a feature-specific prefs header. Available in Java as
// org.chromium.chrome.browser.preferences.Pref. Keep sorted by name, so that
// CLs adding prefs rarely conflict.
namespace prefs {

// Boolean indicating whether the user has enabled the adaptive toolbar button
// (the toolbar shortcut) in settings. Migrated from the Android
// SharedPreferences key "Chrome.AdaptiveToolbarCustomization.Enabled".
inline constexpr char kAdaptiveToolbarCustomizationEnabled[] =
    "adaptive_toolbar.customization_enabled";

// Integer containing the AdaptiveToolbarButtonVariant that the user chose for
// the adaptive toolbar button (the toolbar shortcut), or kAuto to let Chrome
// choose. Migrated from the Android SharedPreferences key
// "Chrome.AdaptiveToolbarCustomization.Settings".
inline constexpr char kAdaptiveToolbarCustomizationSetting[] =
    "adaptive_toolbar.customization_setting";

// Boolean that is true once the Clear browsing data dialog about other forms
// of browsing history has been shown. Migrated from the Android
// SharedPreferences key
// "org.chromium.chrome.browser.settings.privacy.PREF_OTHER_FORMS_OF_HISTORY_DIALOG_SHOWN".
inline constexpr char kClearBrowsingDataOtherFormsOfHistoryDialogShown[] =
    "browser.clear_data.other_forms_of_history_dialog_shown";

// Boolean that is true once the user has clicked the "Search tab with Google
// Lens" context menu item, so it no longer shows a "New" badge. Migrated from
// the Android SharedPreferences key
// "Chrome.ContextMenu.SearchTabWithGoogleLensClicked".
inline constexpr char kContextMenuSearchTabWithGoogleLensClicked[] =
    "lens.context_menu_search_tab_with_google_lens_clicked";

// Integer counter of taps that triggered the Contextual Search opt-out promo. A
// negative value means the counter is disabled (the panel was opened) and
// encodes the count from before it was disabled. Migrated from the Android
// SharedPreferences key "contextual_search_tap_triggered_promo_count".
inline constexpr char kContextualSearchTapTriggeredPromoCount[] =
    "search.contextual_search_tap_triggered_promo_count";

// Boolean that is false while the Synced Set Up cross-device setting import
// (for all settings, including NTP settings) is still pending after the First
// Run Experience, and true once it has finished. Migrated from the Android
// SharedPreferences key "Chrome.CrossDeviceImport.FinishedAllSettings".
inline constexpr char kCrossDeviceImportFinishedAllSettings[] =
    "cross_device_import.finished_all_settings";

// Boolean that is true once the Synced Set Up cross-device setting import for
// settings that affect non-NTP pages has finished. Migrated from the Android
// SharedPreferences key "Chrome.CrossDeviceImport.FinishedNonNtpSettings" (or,
// if that is unset, the older
// "Chrome.CrossDeviceImport.FinishedBottomOmnibox").
inline constexpr char kCrossDeviceImportFinishedNonNtpSettings[] =
    "cross_device_import.finished_non_ntp_settings";

// String containing the package name of the client app of the last launched
// Custom Tab, or empty if unknown. Used for Custom Tabs retainable session
// metrics. Migrated from the Android SharedPreferences key
// "Chrome.CustomTabs.LastClientPackage".
inline constexpr char kCustomTabsLastClientPackage[] =
    "custom_tabs.last_client_package";

// Boolean that is true if the user interacted with the last closed Custom Tab.
// Used for Custom Tabs retainable session metrics. Migrated from the Android
// SharedPreferences key "Chrome.CustomTabs.LastCloseTabInteraction".
inline constexpr char kCustomTabsLastCloseTabInteraction[] =
    "custom_tabs.last_close_tab_interaction";

// Int64 containing the SystemClock.uptimeMillis() when the last Custom Tab was
// closed, or 0 if unset. Used for Custom Tabs retainable session metrics.
// Migrated from the Android SharedPreferences key
// "Chrome.CustomTabs.LastCloseTimestamp".
inline constexpr char kCustomTabsLastCloseTimestamp[] =
    "custom_tabs.last_close_timestamp";

// String containing the referrer of the last launched Custom Tab, if it had no
// client package name. Used for Custom Tabs retainable session metrics.
// Migrated from the Android SharedPreferences key
// "Chrome.CustomTabs.LastReferrer".
inline constexpr char kCustomTabsLastReferrer[] = "custom_tabs.last_referrer";

// Integer containing the Android task ID of the last launched Custom Tab. Used
// for Custom Tabs retainable session metrics. Migrated from the Android
// SharedPreferences key "Chrome.CustomTabs.LastTaskId".
inline constexpr char kCustomTabsLastTaskId[] = "custom_tabs.last_task_id";

// String containing the URL of the last launched Custom Tab. Used for Custom
// Tabs metrics. Migrated from the Android SharedPreferences key
// "pref_last_custom_tab_url".
inline constexpr char kCustomTabsLastUrl[] = "custom_tabs.last_url";

// String token identifying the OS-level search engine choice that was last
// successfully applied as this profile's default search engine. The token is
// opaque and only compared for equality. Empty if no OS choice has been
// applied to this profile. Only used for regular (non-incognito) profiles.
inline constexpr char kDefaultSearchProviderOsChoiceAppliedToken[] =
    "default_search_provider.os_choice_applied_token";

// Boolean that is true once the request desktop site global setting has been
// enabled by default for this profile (on large screen devices), so that it is
// only default-enabled once. Migrated from the Android SharedPreferences key
// "Chrome.RequestDesktopSiteGlobalSetting.DefaultEnabled".
inline constexpr char kDesktopSiteGlobalSettingDefaultEnabled[] =
    "desktop_site.global_setting_default_enabled";

// Boolean that is true once the app-specific History page has shown its info
// header for the first time. Migrated from the Android SharedPreferences key
// "Chrome.History.AppSpecificInfoSeen".
inline constexpr char kHistoryAppSpecificInfoSeen[] =
    "history.app_specific_info_seen";

// Boolean that is true if the History page shows its info header (privacy
// disclaimers). Toggled from the History page's info button. Migrated from the
// Android SharedPreferences key "history_home_show_info".
inline constexpr char kHistoryHomeShowInfo[] = "history.home_show_info";

// Boolean that is true if the user chose "Don't ask again" in the image
// descriptions dialog. Migrated from the Android SharedPreferences key
// "Chrome.ImageDescriptions.DontAskAgain".
inline constexpr char kImageDescriptionsDontAskAgain[] =
    "image_descriptions.dont_ask_again";

// Integer counting how many times the user chose "Just once" in the image
// descriptions dialog. Migrated from the Android SharedPreferences key
// "Chrome.ImageDescriptions.JustOnceCount".
inline constexpr char kImageDescriptionsJustOnceCount[] =
    "image_descriptions.just_once_count";

// Boolean that is true while the Incognito reauth promo card may be shown in
// the Incognito tab switcher. Set to false once the promo is accepted,
// dismissed or has been shown too many times. Migrated from the Android
// SharedPreferences key "Chrome.IncognitoReauth.PromoCardEnabled".
inline constexpr char kIncognitoReauthPromoCardEnabled[] =
    "incognito.reauth_promo_card_enabled";

// Integer number of times the Incognito reauth promo card has been shown in
// the Incognito tab switcher. Migrated from the Android SharedPreferences key
// "Chrome.IncognitoReauth.PromoShowCount".
inline constexpr char kIncognitoReauthPromoShowCount[] =
    "incognito.reauth_promo_show_count";

// String containing the comma separated list of Android system locales that
// was last used to reset this profile's Accept-Languages. Used to detect system
// locale changes. Empty if never set. Migrated from the Android
// SharedPreferences key "locale".
inline constexpr char kLastSystemLocale[] = "intl.last_system_locale";

// Boolean caching the state of the Android-OS-provided Advanced Protection
// setting when it was last observed, used to decide whether to show a startup
// message informing the user that it was turned on. Migrated from the Android
// SharedPreferences key "Chrome.OsAdvancedProtection.DefaultEnabled".
inline constexpr char kOsAdvancedProtectionSettingEnabled[] =
    "safebrowsing.os_advanced_protection_setting_enabled";

// Int64 time in milliseconds since the Unix epoch when a change of the
// Android-OS-provided Advanced Protection setting was last observed, or 0 if
// unset. Migrated from the Android SharedPreferences key
// "Chrome.OsAdvancedProtection.UpdatedTime".
inline constexpr char kOsAdvancedProtectionSettingUpdatedTime[] =
    "safebrowsing.os_advanced_protection_setting_updated_time";

// Int64 time in milliseconds since the Unix epoch when the reader mode
// contextual page action was first shown in the current tracking window, or -1
// if unset. Migrated from the Android SharedPreferences key
// "Chrome.ReaderMode.ActionFirstShownTimestamp".
inline constexpr char kReaderModeActionFirstShownTimestamp[] =
    "reader_mode.action_first_shown_timestamp";

// Integer number of times the reader mode contextual page action has been shown
// in the current tracking window. Migrated from the Android SharedPreferences
// key "Chrome.ReaderMode.ActionShowCount".
inline constexpr char kReaderModeActionShowCount[] =
    "reader_mode.action_show_count";

// Integer number of times the reader mode contextual page action has been
// temporarily suppressed. Migrated from the Android SharedPreferences key
// "Chrome.ReaderMode.ActionSuppressionCount".
inline constexpr char kReaderModeActionSuppressionCount[] =
    "reader_mode.action_suppression_count";

// Int64 time in milliseconds since the Unix epoch until which the reader mode
// contextual page action is suppressed, or -1 if unset. Migrated from the
// Android SharedPreferences key
// "Chrome.ReaderMode.ActionSuppressionEndTimestamp".
inline constexpr char kReaderModeActionSuppressionEndTimestamp[] =
    "reader_mode.action_suppression_end_timestamp";

// String containing a JSON array of the most recent settings search results
// the user opened. Empty if there are none. Migrated from the Android
// SharedPreferences key "Chrome.Settings.RecentSearchEntries".
inline constexpr char kSettingsSearchRecentEntries[] =
    "settings_search.recent_entries";

// String containing the flattened ComponentName of the app that was last used
// to share from Chrome. Empty if no app has been used yet. Migrated from the
// Android SharedPreferences key "Chrome.Sharing.LastSharedComponentName".
inline constexpr char kSharingLastSharedComponentName[] =
    "last_shared_component_name";

// Int64 timestamp (milliseconds since the Unix epoch) of when the sync error
// message was last shown. 0 if it has not been shown since the last reset.
// Migrated from the Android SharedPreferences key
// "sync_error_infobar_shown_shown_at_time".
inline constexpr char kSyncErrorMessageShownAtTime[] =
    "sync.error_message_shown_at_time";

// Int64 timestamp (milliseconds since the Unix epoch) of when vertical tabs
// were enabled. 0 when vertical tabs are disabled or unset. Migrated from the
// Android SharedPreferences key "Chrome.VerticalTabs.EnabledTimestamp".
inline constexpr char kVerticalTabsEnabledTimestamp[] =
    "vertical_tabs.enabled_timestamp";

}  // namespace prefs

#endif  // CHROME_BROWSER_ANDROID_PREFERENCES_PREF_NAMES_H_
