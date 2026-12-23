// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/ui_bundled/bwg/utils/gemini_settings_metrics.h"

#import "base/metrics/histogram_functions.h"
#import "base/metrics/user_metrics.h"
#import "base/metrics/user_metrics_action.h"

const char kGeminiSuggestionsSettingsOpenedHistogram[] =
    "IOS.Gemini.Suggestions.Settings.Opened";

const char kGeminiAutoBrowseSettingsOpenedHistogram[] =
    "IOS.Gemini.AutoBrowse.Settings.Opened";

void RecordGeminiSettingsOpened() {
  base::RecordAction(base::UserMetricsAction("MobileGeminiSettingsOpened"));
}

void RecordGeminiSettingsClose() {
  base::RecordAction(base::UserMetricsAction("MobileGeminiSettingsClose"));
}

void RecordGeminiSettingsBack() {
  base::RecordAction(base::UserMetricsAction("MobileGeminiSettingsBack"));
}

void RecordGeminiSettingsAppsActivity() {
  base::RecordAction(
      base::UserMetricsAction("Settings.GeminiSettings.GeminiAppsActivity"));
}

void RecordGeminiSettingsExtensions() {
  base::RecordAction(
      base::UserMetricsAction("Settings.GeminiSettings.GeminiExtensions"));
}

void RecordGeminiSettingsPersonalization() {
  base::RecordAction(
      base::UserMetricsAction("Settings.GeminiSettings.GeminiPersonalization"));
}

void RecordGeminiSettingsUsageLimits() {
  base::RecordAction(
      base::UserMetricsAction("Settings.GeminiSettings.GeminiUsageLimits"));
}

void RecordGeminiSettingsManagePlan() {
  base::RecordAction(
      base::UserMetricsAction("Settings.GeminiSettings.GeminiManagePlan"));
}

void RecordGeminiSettingsItemShown(IOSGeminiSettingsItem item) {
  base::UmaHistogramEnumeration("IOS.Gemini.DynamicSettings.ItemShown", item);
}

void RecordGeminiSettingsItemUsed(IOSGeminiSettingsItem item) {
  base::UmaHistogramEnumeration("IOS.Gemini.DynamicSettings.ItemUsed", item);
}

void RecordGeminiCameraSettingsToggled(bool enabled) {
  base::UmaHistogramBoolean(
      "IOS.Gemini.Camera.Settings.GeminiCameraPermissionToggled", enabled);
  if (enabled) {
    base::RecordAction(base::UserMetricsAction(
        "MobileGeminiCameraSettingsGeminiCameraPermissionToggledOn"));
  } else {
    base::RecordAction(base::UserMetricsAction(
        "MobileGeminiCameraSettingsGeminiCameraPermissionToggledOff"));
  }
}

void RecordGeminiSuggestionsSettingsClose() {
  base::RecordAction(
      base::UserMetricsAction("MobileGeminiSuggestionsSettingsClose"));
}

void RecordGeminiSuggestionsSettingsBack() {
  base::RecordAction(
      base::UserMetricsAction("MobileGeminiSuggestionsSettingsBack"));
}

void RecordGeminiSuggestionsSettingsToggled(bool enabled) {
  base::UmaHistogramBoolean(
      "IOS.Gemini.Suggestions.Settings.SuggestionsToggled", enabled);
  if (enabled) {
    base::RecordAction(base::UserMetricsAction(
        "MobileGeminiSuggestionsSettingsSuggestionsToggledOn"));
  } else {
    base::RecordAction(base::UserMetricsAction(
        "MobileGeminiSuggestionsSettingsSuggestionsToggledOff"));
  }
}

void RecordGeminiSuggestionsSettingsOpened(
    IOSGeminiSuggestionsSettingsEntryPoint entry_point) {
  base::RecordAction(
      base::UserMetricsAction("MobileGeminiSuggestionsSettingsOpened"));
  base::UmaHistogramEnumeration(kGeminiSuggestionsSettingsOpenedHistogram,
                                entry_point);
}

void RecordGeminiSuggestionsSettingsLearnMoreTapped() {
  base::RecordAction(base::UserMetricsAction(
      "MobileGeminiSuggestionsSettingsLearnMoreTapped"));
}

void RecordGeminiSuggestionsSettingsSyncSettingsTapped() {
  base::RecordAction(base::UserMetricsAction(
      "MobileGeminiSuggestionsSettingsSyncSettingsTapped"));
}

void RecordGeminiAutoBrowseSettingsOpened(
    IOSGeminiAutoBrowseSettingsEntryPoint entry_point) {
  base::RecordAction(
      base::UserMetricsAction("MobileGeminiAutoBrowseSettingsOpened"));
  base::UmaHistogramEnumeration(kGeminiAutoBrowseSettingsOpenedHistogram,
                                entry_point);
}

void RecordGeminiAutoBrowseSettingsClose() {
  base::RecordAction(
      base::UserMetricsAction("MobileGeminiAutoBrowseSettingsClose"));
}

void RecordGeminiAutoBrowseSettingsBack() {
  base::RecordAction(
      base::UserMetricsAction("MobileGeminiAutoBrowseSettingsBack"));
}

void RecordGeminiAutoBrowseSettingsToggled(bool enabled) {
  base::UmaHistogramBoolean("IOS.Gemini.AutoBrowse.Settings.Toggled", enabled);
  if (enabled) {
    base::RecordAction(
        base::UserMetricsAction("MobileGeminiAutoBrowseSettingsToggledOn"));
  } else {
    base::RecordAction(
        base::UserMetricsAction("MobileGeminiAutoBrowseSettingsToggledOff"));
  }
}

void RecordGeminiAutoBrowseSettingsLearnMoreTapped() {
  base::RecordAction(
      base::UserMetricsAction("MobileGeminiAutoBrowseSettingsLearnMoreTapped"));
}

void RecordGeminiAutoBrowseSettingsSafelyLinkTapped() {
  base::RecordAction(base::UserMetricsAction(
      "MobileGeminiAutoBrowseSettingsSafelyLinkTapped"));
}

void RecordGeminiAutoBrowseSettingsUnexpectedResultsLinkTapped() {
  base::RecordAction(base::UserMetricsAction(
      "MobileGeminiAutoBrowseSettingsUnexpectedResultsLinkTapped"));
}
