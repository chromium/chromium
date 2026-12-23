// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SETTINGS_UI_BUNDLED_BWG_UTILS_GEMINI_SETTINGS_METRICS_H_
#define IOS_CHROME_BROWSER_SETTINGS_UI_BUNDLED_BWG_UTILS_GEMINI_SETTINGS_METRICS_H_

// UMA histogram key for IOS.Gemini.Suggestions.Settings.Opened.
extern const char kGeminiSuggestionsSettingsOpenedHistogram[];

// UMA histogram key for IOS.Gemini.AutoBrowse.Settings.Opened.
extern const char kGeminiAutoBrowseSettingsOpenedHistogram[];

// Enum for the IOS.Gemini.Settings histogram.
// LINT.IfChange(IOSGeminiSettingsItem)
enum class IOSGeminiSettingsItem {
  kGeminiAppsActivity = 0,
  kPersonalization = 1,
  kExtensions = 2,
  // kUnknown = 3, // deprecated, moved to 50
  kUsageLimits = 4,
  kManagePlan = 5,
  kUnknown = 50,
  kMaxValue = kUnknown,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/ios/enums.xml:IOSGeminiSettingsItem)

// Records that the user opened the Gemini settings page.
void RecordGeminiSettingsOpened();

// Records that the user tapped the close button on the Gemini settings page.
void RecordGeminiSettingsClose();

// Records that the user tapped the back button on the Gemini settings page.
void RecordGeminiSettingsBack();

// Records that the user tapped on the Gemini Apps Activity settings item.
void RecordGeminiSettingsAppsActivity();

// Records that the user tapped on the Gemini Extensions settings item.
void RecordGeminiSettingsExtensions();

// Records that the user tapped on the Gemini Personalization settings item.
void RecordGeminiSettingsPersonalization();

// Records that the user tapped on the Gemini Usage Limits settings item.
void RecordGeminiSettingsUsageLimits();

// Records that the user tapped on the Manage your Google AI plan settings item.
void RecordGeminiSettingsManagePlan();

// Records that an item is shown in the Gemini settings page.
void RecordGeminiSettingsItemShown(IOSGeminiSettingsItem item);

// Records that the user tapped an item in the Gemini settings page.
void RecordGeminiSettingsItemUsed(IOSGeminiSettingsItem item);

// Records that the user toggled the Gemini camera setting on/off on the Gemini
// settings page.
void RecordGeminiCameraSettingsToggled(bool enabled);

// Records that the user tapped the close button on the Gemini suggestions
// settings page.
void RecordGeminiSuggestionsSettingsClose();

// Records that the user tapped the back button on the Gemini suggestions
// settings page.
void RecordGeminiSuggestionsSettingsBack();

// Records that the user toggled the Gemini suggestions setting on/off on the
// Gemini suggestions settings page.
void RecordGeminiSuggestionsSettingsToggled(bool enabled);

// Entry points from which the Gemini suggestions settings page can be opened.
// Used for the `IOS.Gemini.Suggestions.Settings.Opened` histogram.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(IOSGeminiSuggestionsSettingsEntryPoint)
enum class IOSGeminiSuggestionsSettingsEntryPoint {
  kGeminiSettings = 0,
  kContextualCueSheet = 1,
  kMaxValue = kContextualCueSheet,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/ios/enums.xml:IOSGeminiSuggestionsSettingsEntryPoint)

// Records that the user opened the Gemini suggestions settings page from
// `entry_point`.
void RecordGeminiSuggestionsSettingsOpened(
    IOSGeminiSuggestionsSettingsEntryPoint entry_point);

// Records that the user tapped the "Learn more" link in the Gemini suggestions
// settings footer.
void RecordGeminiSuggestionsSettingsLearnMoreTapped();

// Records that the user tapped the Sync/History settings row in the Gemini
// suggestions settings page.
void RecordGeminiSuggestionsSettingsSyncSettingsTapped();

// Entry points from which the Gemini Auto Browse settings page can be opened.
// Used for the `IOS.Gemini.AutoBrowse.Settings.Opened` histogram.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(IOSGeminiAutoBrowseSettingsEntryPoint)
enum class IOSGeminiAutoBrowseSettingsEntryPoint {
  kGeminiSettings = 0,
  kMaxValue = kGeminiSettings,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/ios/enums.xml:IOSGeminiAutoBrowseSettingsEntryPoint)

// Records that the user opened the Gemini Auto Browse settings page from
// `entry_point`.
void RecordGeminiAutoBrowseSettingsOpened(
    IOSGeminiAutoBrowseSettingsEntryPoint entry_point);

// Records that the user tapped the close button on the Gemini Auto Browse
// settings page.
void RecordGeminiAutoBrowseSettingsClose();

// Records that the user tapped the back button on the Gemini Auto Browse
// settings page.
void RecordGeminiAutoBrowseSettingsBack();

// Records that the user toggled the Gemini Auto Browse setting on/off on the
// Gemini Auto Browse settings page.
void RecordGeminiAutoBrowseSettingsToggled(bool enabled);

// Records that the user tapped the "Learn more" link in the Gemini Auto Browse
// settings footer.
void RecordGeminiAutoBrowseSettingsLearnMoreTapped();

// Records that the user tapped the "safely" link in the Gemini Auto Browse
// settings page.
void RecordGeminiAutoBrowseSettingsSafelyLinkTapped();

// Records that the user tapped the "unexpected results" link in the Gemini Auto
// Browse settings page.
void RecordGeminiAutoBrowseSettingsUnexpectedResultsLinkTapped();

#endif  // IOS_CHROME_BROWSER_SETTINGS_UI_BUNDLED_BWG_UTILS_GEMINI_SETTINGS_METRICS_H_
