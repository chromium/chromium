// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/discover_feed/model/discover_feed_visibility_metrics.h"

#import "base/test/metrics/histogram_tester.h"
#import "ios/chrome/browser/discover_feed/model/feed_constants.h"
#import "testing/platform_test.h"

using DiscoverFeedVisibilityMetricsTest = PlatformTest;

// Tests that eligible and enabled records the eligible-and-enabled bucket.
TEST_F(DiscoverFeedVisibilityMetricsTest, EligibleAndEnabled) {
  base::HistogramTester histogram_tester;
  RecordDiscoverVisibilityOnNTPOpen(DiscoverFeedEligibility::kEligible,
                                    /*is_enabled=*/true);
  histogram_tester.ExpectUniqueSample(
      kDiscoverVisibilityOnNTPOpenHistogram,
      IOSDiscoverVisibilityOnNTPOpen::kEligibleAndEnabled, 1);
}

// Tests that eligible and disabled records the user-disabled bucket.
TEST_F(DiscoverFeedVisibilityMetricsTest, EligibleAndDisabledByUser) {
  base::HistogramTester histogram_tester;
  RecordDiscoverVisibilityOnNTPOpen(DiscoverFeedEligibility::kEligible,
                                    /*is_enabled=*/false);
  histogram_tester.ExpectUniqueSample(
      kDiscoverVisibilityOnNTPOpenHistogram,
      IOSDiscoverVisibilityOnNTPOpen::kEligibleAndDisabledByUser, 1);
}

// Tests that enterprise policy ineligibility takes precedence over the enabled
// flag regardless of whether `is_enabled` is true or false.
TEST_F(DiscoverFeedVisibilityMetricsTest, DisabledByEnterprisePolicy) {
  base::HistogramTester histogram_tester;
  RecordDiscoverVisibilityOnNTPOpen(
      DiscoverFeedEligibility::kDisabledByEnterprisePolicy,
      /*is_enabled=*/true);
  RecordDiscoverVisibilityOnNTPOpen(
      DiscoverFeedEligibility::kDisabledByEnterprisePolicy,
      /*is_enabled=*/false);
  histogram_tester.ExpectUniqueSample(
      kDiscoverVisibilityOnNTPOpenHistogram,
      IOSDiscoverVisibilityOnNTPOpen::kDisabledByEnterprisePolicy, 2);
}

// Tests that unknown ineligibility (such as ablation) takes precedence over
// `is_enabled` so it records other-ineligible rather than user-disabled.
TEST_F(DiscoverFeedVisibilityMetricsTest, OtherIneligibleBeforeEnabled) {
  base::HistogramTester histogram_tester;
  RecordDiscoverVisibilityOnNTPOpen(
      DiscoverFeedEligibility::kIneligibleReasonUnknown, /*is_enabled=*/false);
  RecordDiscoverVisibilityOnNTPOpen(
      DiscoverFeedEligibility::kIneligibleReasonUnknown, /*is_enabled=*/true);
  histogram_tester.ExpectUniqueSample(
      kDiscoverVisibilityOnNTPOpenHistogram,
      IOSDiscoverVisibilityOnNTPOpen::kOtherIneligible, 2);
}

// Tests that all four toggle action buckets are recorded accurately.
TEST_F(DiscoverFeedVisibilityMetricsTest, ToggleActions) {
  base::HistogramTester histogram_tester;
  RecordDiscoverToggleAction(IOSDiscoverToggleAction::kSettingsEnabled);
  RecordDiscoverToggleAction(IOSDiscoverToggleAction::kSettingsDisabled);
  RecordDiscoverToggleAction(
      IOSDiscoverToggleAction::kHomeCustomizationEnabled);
  RecordDiscoverToggleAction(
      IOSDiscoverToggleAction::kHomeCustomizationDisabled);

  histogram_tester.ExpectBucketCount(kDiscoverToggleActionHistogram,
                                     IOSDiscoverToggleAction::kSettingsEnabled,
                                     1);
  histogram_tester.ExpectBucketCount(kDiscoverToggleActionHistogram,
                                     IOSDiscoverToggleAction::kSettingsDisabled,
                                     1);
  histogram_tester.ExpectBucketCount(
      kDiscoverToggleActionHistogram,
      IOSDiscoverToggleAction::kHomeCustomizationEnabled, 1);
  histogram_tester.ExpectBucketCount(
      kDiscoverToggleActionHistogram,
      IOSDiscoverToggleAction::kHomeCustomizationDisabled, 1);
  histogram_tester.ExpectTotalCount(kDiscoverToggleActionHistogram, 4);
}
