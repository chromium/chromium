// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/dino/dino_metrics.h"

#include "base/test/metrics/histogram_tester.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/page_transition_types.h"

namespace dino {

TEST(DinoMetricsTest, RecordDinoBookmarkPromptEligible) {
  base::HistogramTester histogram_tester;

  RecordDinoBookmarkPromptEligible();

  histogram_tester.ExpectUniqueSample(kDinoBookmarkPromptEligibleHistogram,
                                      true, 1);
}

TEST(DinoMetricsTest, RecordDinoHasBookmark) {
  base::HistogramTester histogram_tester;

  RecordDinoHasBookmark(true);
  RecordDinoHasBookmark(false);

  histogram_tester.ExpectBucketCount(kDinoHasBookmarkHistogram, true, 1);
  histogram_tester.ExpectBucketCount(kDinoHasBookmarkHistogram, false, 1);
  histogram_tester.ExpectTotalCount(kDinoHasBookmarkHistogram, 2);
}

TEST(DinoMetricsTest, RecordDinoImpressionSource) {
  base::HistogramTester histogram_tester;

  RecordDinoImpressionSource(DinoImpressionSource::kTyped);
  RecordDinoImpressionSource(DinoImpressionSource::kNetworkErrorPage);
  RecordDinoImpressionSource(DinoImpressionSource::kBookmark);
  RecordDinoImpressionSource(DinoImpressionSource::kBookmarkSavedViaPromo);

  histogram_tester.ExpectBucketCount(kDinoImpressionSourceHistogram,
                                     DinoImpressionSource::kTyped, 1);
  histogram_tester.ExpectBucketCount(kDinoImpressionSourceHistogram,
                                     DinoImpressionSource::kNetworkErrorPage,
                                     1);
  histogram_tester.ExpectBucketCount(kDinoImpressionSourceHistogram,
                                     DinoImpressionSource::kBookmark, 1);
  histogram_tester.ExpectBucketCount(
      kDinoImpressionSourceHistogram,
      DinoImpressionSource::kBookmarkSavedViaPromo, 1);
  histogram_tester.ExpectTotalCount(kDinoImpressionSourceHistogram, 4);
}

TEST(DinoMetricsTest, GetDinoImpressionSourceFromTransition) {
  EXPECT_EQ(
      DinoImpressionSource::kBookmark,
      GetDinoImpressionSourceFromTransition(ui::PAGE_TRANSITION_AUTO_BOOKMARK));
  EXPECT_EQ(DinoImpressionSource::kTyped,
            GetDinoImpressionSourceFromTransition(ui::PAGE_TRANSITION_TYPED));
  EXPECT_EQ(
      DinoImpressionSource::kTyped,
      GetDinoImpressionSourceFromTransition(ui::PageTransitionFromInt(
          ui::PAGE_TRANSITION_TYPED | ui::PAGE_TRANSITION_FROM_ADDRESS_BAR)));
  EXPECT_EQ(
      DinoImpressionSource::kOmniboxGenerated,
      GetDinoImpressionSourceFromTransition(ui::PAGE_TRANSITION_GENERATED));
  EXPECT_EQ(DinoImpressionSource::kLink,
            GetDinoImpressionSourceFromTransition(ui::PAGE_TRANSITION_LINK));
  EXPECT_EQ(DinoImpressionSource::kOther,
            GetDinoImpressionSourceFromTransition(ui::PAGE_TRANSITION_RELOAD));
  EXPECT_EQ(
      DinoImpressionSource::kOther,
      GetDinoImpressionSourceFromTransition(ui::PAGE_TRANSITION_AUTO_TOPLEVEL));
}

TEST(DinoMetricsTest, GetDinoImpressionSourceFromTransitionForIphSaver) {
  EXPECT_EQ(DinoImpressionSource::kBookmarkSavedViaPromo,
            GetDinoImpressionSourceFromTransition(
                ui::PAGE_TRANSITION_AUTO_BOOKMARK, /*is_iph_saver=*/true));
  EXPECT_EQ(DinoImpressionSource::kBookmarkSavedViaPromo,
            GetDinoImpressionSourceFromTransition(
                ui::PageTransitionFromInt(ui::PAGE_TRANSITION_AUTO_BOOKMARK |
                                          ui::PAGE_TRANSITION_FROM_ADDRESS_BAR),
                /*is_iph_saver=*/true));
  EXPECT_EQ(DinoImpressionSource::kTyped,
            GetDinoImpressionSourceFromTransition(ui::PAGE_TRANSITION_TYPED,
                                                  /*is_iph_saver=*/true));
}

TEST(DinoMetricsTest, RecordDinoGameStartEntryPoint) {
  base::HistogramTester histogram_tester;

  RecordDinoGameStartEntryPoint(DinoImpressionSource::kBookmarkSavedViaPromo);
  RecordDinoGameStartEntryPoint(DinoImpressionSource::kNetworkErrorPage);

  histogram_tester.ExpectBucketCount(
      kDinoGameStartEntryPointHistogram,
      DinoImpressionSource::kBookmarkSavedViaPromo, 1);
  histogram_tester.ExpectBucketCount(kDinoGameStartEntryPointHistogram,
                                     DinoImpressionSource::kNetworkErrorPage,
                                     1);
  histogram_tester.ExpectTotalCount(kDinoGameStartEntryPointHistogram, 2);
}

TEST(DinoMetricsTest, RecordDinoVisitIphState) {
  base::HistogramTester histogram_tester;

  RecordDinoVisitIphState(DinoVisitIphState::kNotShown);
  RecordDinoVisitIphState(DinoVisitIphState::kShownNoAction);
  RecordDinoVisitIphState(DinoVisitIphState::kDismissed);
  RecordDinoVisitIphState(DinoVisitIphState::kSaved);

  histogram_tester.ExpectBucketCount(kDinoVisitIphStateHistogram,
                                     DinoVisitIphState::kNotShown, 1);
  histogram_tester.ExpectBucketCount(kDinoVisitIphStateHistogram,
                                     DinoVisitIphState::kShownNoAction, 1);
  histogram_tester.ExpectBucketCount(kDinoVisitIphStateHistogram,
                                     DinoVisitIphState::kDismissed, 1);
  histogram_tester.ExpectBucketCount(kDinoVisitIphStateHistogram,
                                     DinoVisitIphState::kSaved, 1);
  histogram_tester.ExpectTotalCount(kDinoVisitIphStateHistogram, 4);
}

TEST(DinoMetricsTest, RecordDinoSaverDaysSinceSave) {
  base::HistogramTester histogram_tester;

  RecordDinoSaverDaysSinceSave(base::Days(7), DinoImpressionSource::kTyped);
  RecordDinoSaverDaysSinceSave(base::Days(14),
                               DinoImpressionSource::kBookmarkSavedViaPromo);
  RecordDinoSaverDaysSinceSave(-base::Days(2),
                               DinoImpressionSource::kBookmarkSavedViaPromo);
  RecordDinoSaverDaysSinceSave(base::Days(90),
                               DinoImpressionSource::kBookmarkSavedViaPromo);
  RecordDinoSaverDaysSinceSave(base::Days(91),
                               DinoImpressionSource::kBookmarkSavedViaPromo);
  RecordDinoSaverDaysSinceSave(base::Days(365),
                               DinoImpressionSource::kBookmarkSavedViaPromo);

  histogram_tester.ExpectBucketCount(kDinoSaverDaysSinceSaveAnyRouteHistogram,
                                     0, 1);
  histogram_tester.ExpectBucketCount(kDinoSaverDaysSinceSaveAnyRouteHistogram,
                                     7, 1);
  histogram_tester.ExpectBucketCount(kDinoSaverDaysSinceSaveAnyRouteHistogram,
                                     14, 1);
  histogram_tester.ExpectBucketCount(kDinoSaverDaysSinceSaveAnyRouteHistogram,
                                     90, 1);
  histogram_tester.ExpectBucketCount(kDinoSaverDaysSinceSaveAnyRouteHistogram,
                                     91, 2);
  histogram_tester.ExpectTotalCount(kDinoSaverDaysSinceSaveAnyRouteHistogram,
                                    6);

  histogram_tester.ExpectBucketCount(kDinoSaverDaysSinceSaveBookmarkHistogram,
                                     0, 1);
  histogram_tester.ExpectBucketCount(kDinoSaverDaysSinceSaveBookmarkHistogram,
                                     14, 1);
  histogram_tester.ExpectBucketCount(kDinoSaverDaysSinceSaveBookmarkHistogram,
                                     90, 1);
  histogram_tester.ExpectBucketCount(kDinoSaverDaysSinceSaveBookmarkHistogram,
                                     91, 2);
  histogram_tester.ExpectTotalCount(kDinoSaverDaysSinceSaveBookmarkHistogram,
                                    5);
}

TEST(DinoMetricsTest, RecordDinoSaverBookmarkRetained28d) {
  base::HistogramTester histogram_tester;

  RecordDinoSaverBookmarkRetained28d(true);
  RecordDinoSaverBookmarkRetained28d(false);

  histogram_tester.ExpectBucketCount(kDinoSaverBookmarkRetained28dHistogram,
                                     true, 1);
  histogram_tester.ExpectBucketCount(kDinoSaverBookmarkRetained28dHistogram,
                                     false, 1);
  histogram_tester.ExpectTotalCount(kDinoSaverBookmarkRetained28dHistogram, 2);
}

}  // namespace dino
