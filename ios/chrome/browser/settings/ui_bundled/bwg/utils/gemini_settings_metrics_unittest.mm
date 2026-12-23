// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/ui_bundled/bwg/utils/gemini_settings_metrics.h"

#import "base/test/metrics/histogram_tester.h"
#import "base/test/metrics/user_action_tester.h"
#import "testing/platform_test.h"

namespace {
const char kCameraSettingsToggledOn[] =
    "MobileGeminiCameraSettingsGeminiCameraPermissionToggledOn";
const char kCameraSettingsToggledOff[] =
    "MobileGeminiCameraSettingsGeminiCameraPermissionToggledOff";
const char kCameraSettingsToggleHistogram[] =
    "IOS.Gemini.Camera.Settings.GeminiCameraPermissionToggled";
const char kSuggestionsSettingsClose[] = "MobileGeminiSuggestionsSettingsClose";
const char kSuggestionsSettingsBack[] = "MobileGeminiSuggestionsSettingsBack";
const char kSuggestionsSettingsToggledOn[] =
    "MobileGeminiSuggestionsSettingsSuggestionsToggledOn";
const char kSuggestionsSettingsToggledOff[] =
    "MobileGeminiSuggestionsSettingsSuggestionsToggledOff";
const char kSuggestionsSettingsToggleHistogram[] =
    "IOS.Gemini.Suggestions.Settings.SuggestionsToggled";
const char kSuggestionsSettingsOpened[] =
    "MobileGeminiSuggestionsSettingsOpened";
const char kSuggestionsSettingsLearnMoreTapped[] =
    "MobileGeminiSuggestionsSettingsLearnMoreTapped";
const char kSuggestionsSettingsSyncSettingsTapped[] =
    "MobileGeminiSuggestionsSettingsSyncSettingsTapped";
const char kAutoBrowseSettingsClose[] = "MobileGeminiAutoBrowseSettingsClose";
const char kAutoBrowseSettingsBack[] = "MobileGeminiAutoBrowseSettingsBack";
const char kAutoBrowseSettingsToggledOn[] =
    "MobileGeminiAutoBrowseSettingsToggledOn";
const char kAutoBrowseSettingsToggledOff[] =
    "MobileGeminiAutoBrowseSettingsToggledOff";
const char kAutoBrowseSettingsToggleHistogram[] =
    "IOS.Gemini.AutoBrowse.Settings.Toggled";
const char kAutoBrowseSettingsOpened[] = "MobileGeminiAutoBrowseSettingsOpened";
const char kAutoBrowseSettingsLearnMoreTapped[] =
    "MobileGeminiAutoBrowseSettingsLearnMoreTapped";
const char kAutoBrowseSettingsSafelyLinkTapped[] =
    "MobileGeminiAutoBrowseSettingsSafelyLinkTapped";
const char kAutoBrowseSettingsUnexpectedResultsLinkTapped[] =
    "MobileGeminiAutoBrowseSettingsUnexpectedResultsLinkTapped";
const char kUsageLimitsAction[] = "Settings.GeminiSettings.GeminiUsageLimits";
const char kManagePlanAction[] = "Settings.GeminiSettings.GeminiManagePlan";
const char kItemShownHistogram[] = "IOS.Gemini.DynamicSettings.ItemShown";
const char kItemUsedHistogram[] = "IOS.Gemini.DynamicSettings.ItemUsed";
}  // namespace

class GeminiSettingsMetricsTest : public PlatformTest {
 protected:
  base::HistogramTester histogram_tester_;
  base::UserActionTester user_action_tester_;
};

TEST_F(GeminiSettingsMetricsTest, RecordGeminiSettingsUsageLimits) {
  RecordGeminiSettingsUsageLimits();
  EXPECT_EQ(1, user_action_tester_.GetActionCount(kUsageLimitsAction));
}

TEST_F(GeminiSettingsMetricsTest, RecordGeminiSettingsManagePlan) {
  RecordGeminiSettingsManagePlan();
  EXPECT_EQ(1, user_action_tester_.GetActionCount(kManagePlanAction));
}

TEST_F(GeminiSettingsMetricsTest, RecordGeminiSettingsItemShown) {
  RecordGeminiSettingsItemShown(IOSGeminiSettingsItem::kUsageLimits);
  histogram_tester_.ExpectBucketCount(
      kItemShownHistogram,
      static_cast<int>(IOSGeminiSettingsItem::kUsageLimits), 1);

  RecordGeminiSettingsItemShown(IOSGeminiSettingsItem::kManagePlan);
  histogram_tester_.ExpectBucketCount(
      kItemShownHistogram, static_cast<int>(IOSGeminiSettingsItem::kManagePlan),
      1);
  histogram_tester_.ExpectTotalCount(kItemShownHistogram, 2);
}

TEST_F(GeminiSettingsMetricsTest, RecordGeminiSettingsItemUsed) {
  RecordGeminiSettingsItemUsed(IOSGeminiSettingsItem::kUsageLimits);
  histogram_tester_.ExpectBucketCount(
      kItemUsedHistogram, static_cast<int>(IOSGeminiSettingsItem::kUsageLimits),
      1);

  RecordGeminiSettingsItemUsed(IOSGeminiSettingsItem::kManagePlan);
  histogram_tester_.ExpectBucketCount(
      kItemUsedHistogram, static_cast<int>(IOSGeminiSettingsItem::kManagePlan),
      1);
  histogram_tester_.ExpectTotalCount(kItemUsedHistogram, 2);
}

TEST_F(GeminiSettingsMetricsTest, RecordGeminiCameraSettingsToggled) {
  RecordGeminiCameraSettingsToggled(YES);
  histogram_tester_.ExpectUniqueSample(kCameraSettingsToggleHistogram, true, 1);
  EXPECT_EQ(1, user_action_tester_.GetActionCount(kCameraSettingsToggledOn));
  EXPECT_EQ(0, user_action_tester_.GetActionCount(kCameraSettingsToggledOff));

  RecordGeminiCameraSettingsToggled(NO);
  histogram_tester_.ExpectBucketCount(kCameraSettingsToggleHistogram, false, 1);
  EXPECT_EQ(1, user_action_tester_.GetActionCount(kCameraSettingsToggledOn));
  EXPECT_EQ(1, user_action_tester_.GetActionCount(kCameraSettingsToggledOff));
}

TEST_F(GeminiSettingsMetricsTest, RecordGeminiSuggestionsSettingsClose) {
  RecordGeminiSuggestionsSettingsClose();
  EXPECT_EQ(1, user_action_tester_.GetActionCount(kSuggestionsSettingsClose));
}

TEST_F(GeminiSettingsMetricsTest, RecordGeminiSuggestionsSettingsBack) {
  RecordGeminiSuggestionsSettingsBack();
  EXPECT_EQ(1, user_action_tester_.GetActionCount(kSuggestionsSettingsBack));
}

TEST_F(GeminiSettingsMetricsTest, RecordGeminiSuggestionsSettingsToggled) {
  RecordGeminiSuggestionsSettingsToggled(YES);
  histogram_tester_.ExpectUniqueSample(kSuggestionsSettingsToggleHistogram,
                                       true, 1);
  EXPECT_EQ(1,
            user_action_tester_.GetActionCount(kSuggestionsSettingsToggledOn));
  EXPECT_EQ(0,
            user_action_tester_.GetActionCount(kSuggestionsSettingsToggledOff));

  RecordGeminiSuggestionsSettingsToggled(NO);
  histogram_tester_.ExpectBucketCount(kSuggestionsSettingsToggleHistogram,
                                      false, 1);
  EXPECT_EQ(1,
            user_action_tester_.GetActionCount(kSuggestionsSettingsToggledOn));
  EXPECT_EQ(1,
            user_action_tester_.GetActionCount(kSuggestionsSettingsToggledOff));
}

// Tests that `RecordGeminiSuggestionsSettingsOpened` records the user action
// and entry point histogram for each entry point.
TEST_F(GeminiSettingsMetricsTest, RecordGeminiSuggestionsSettingsOpened) {
  RecordGeminiSuggestionsSettingsOpened(
      IOSGeminiSuggestionsSettingsEntryPoint::kGeminiSettings);
  histogram_tester_.ExpectBucketCount(
      kGeminiSuggestionsSettingsOpenedHistogram,
      IOSGeminiSuggestionsSettingsEntryPoint::kGeminiSettings, 1);
  EXPECT_EQ(1, user_action_tester_.GetActionCount(kSuggestionsSettingsOpened));

  RecordGeminiSuggestionsSettingsOpened(
      IOSGeminiSuggestionsSettingsEntryPoint::kContextualCueSheet);
  histogram_tester_.ExpectBucketCount(
      kGeminiSuggestionsSettingsOpenedHistogram,
      IOSGeminiSuggestionsSettingsEntryPoint::kContextualCueSheet, 1);
  histogram_tester_.ExpectTotalCount(kGeminiSuggestionsSettingsOpenedHistogram,
                                     2);
  EXPECT_EQ(2, user_action_tester_.GetActionCount(kSuggestionsSettingsOpened));
}

// Tests that `RecordGeminiSuggestionsSettingsLearnMoreTapped` records the
// expected user action.
TEST_F(GeminiSettingsMetricsTest,
       RecordGeminiSuggestionsSettingsLearnMoreTapped) {
  RecordGeminiSuggestionsSettingsLearnMoreTapped();
  EXPECT_EQ(1, user_action_tester_.GetActionCount(
                   kSuggestionsSettingsLearnMoreTapped));
}

// Tests that `RecordGeminiSuggestionsSettingsSyncSettingsTapped` records the
// expected user action.
TEST_F(GeminiSettingsMetricsTest,
       RecordGeminiSuggestionsSettingsSyncSettingsTapped) {
  RecordGeminiSuggestionsSettingsSyncSettingsTapped();
  EXPECT_EQ(1, user_action_tester_.GetActionCount(
                   kSuggestionsSettingsSyncSettingsTapped));
}

TEST_F(GeminiSettingsMetricsTest, RecordGeminiAutoBrowseSettingsClose) {
  RecordGeminiAutoBrowseSettingsClose();
  EXPECT_EQ(1, user_action_tester_.GetActionCount(kAutoBrowseSettingsClose));
}

TEST_F(GeminiSettingsMetricsTest, RecordGeminiAutoBrowseSettingsBack) {
  RecordGeminiAutoBrowseSettingsBack();
  EXPECT_EQ(1, user_action_tester_.GetActionCount(kAutoBrowseSettingsBack));
}

TEST_F(GeminiSettingsMetricsTest, RecordGeminiAutoBrowseSettingsToggled) {
  RecordGeminiAutoBrowseSettingsToggled(YES);
  histogram_tester_.ExpectUniqueSample(kAutoBrowseSettingsToggleHistogram, true,
                                       1);
  EXPECT_EQ(1,
            user_action_tester_.GetActionCount(kAutoBrowseSettingsToggledOn));
  EXPECT_EQ(0,
            user_action_tester_.GetActionCount(kAutoBrowseSettingsToggledOff));

  RecordGeminiAutoBrowseSettingsToggled(NO);
  histogram_tester_.ExpectBucketCount(kAutoBrowseSettingsToggleHistogram, false,
                                      1);
  EXPECT_EQ(1,
            user_action_tester_.GetActionCount(kAutoBrowseSettingsToggledOn));
  EXPECT_EQ(1,
            user_action_tester_.GetActionCount(kAutoBrowseSettingsToggledOff));
}

TEST_F(GeminiSettingsMetricsTest, RecordGeminiAutoBrowseSettingsOpened) {
  RecordGeminiAutoBrowseSettingsOpened(
      IOSGeminiAutoBrowseSettingsEntryPoint::kGeminiSettings);
  histogram_tester_.ExpectUniqueSample(
      kGeminiAutoBrowseSettingsOpenedHistogram,
      IOSGeminiAutoBrowseSettingsEntryPoint::kGeminiSettings, 1);
  EXPECT_EQ(1, user_action_tester_.GetActionCount(kAutoBrowseSettingsOpened));
}

TEST_F(GeminiSettingsMetricsTest,
       RecordGeminiAutoBrowseSettingsLinkTappedActions) {
  RecordGeminiAutoBrowseSettingsLearnMoreTapped();
  EXPECT_EQ(1, user_action_tester_.GetActionCount(
                   kAutoBrowseSettingsLearnMoreTapped));

  RecordGeminiAutoBrowseSettingsSafelyLinkTapped();
  EXPECT_EQ(1, user_action_tester_.GetActionCount(
                   kAutoBrowseSettingsSafelyLinkTapped));

  RecordGeminiAutoBrowseSettingsUnexpectedResultsLinkTapped();
  EXPECT_EQ(1, user_action_tester_.GetActionCount(
                   kAutoBrowseSettingsUnexpectedResultsLinkTapped));
}
