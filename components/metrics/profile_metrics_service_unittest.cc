// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/metrics/profile_metrics_service.h"

#include "base/test/metrics/histogram_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace metrics {

namespace {

enum class TestEnum {
  kValue1 = 0,
  kMaxValue = kValue1,
};

}  // namespace

class ProfileMetricsServiceTest : public testing::Test {
 public:
  ProfileMetricsServiceTest() = default;
  ~ProfileMetricsServiceTest() override = default;

 protected:
  base::HistogramTester histogram_tester_;
};

TEST_F(ProfileMetricsServiceTest, LogsHistogramsWithSuffix) {
  ProfileMetricsContext context(1);
  ProfileMetricsService service(context);

  service.UmaHistogramEnumeration("Test.Histogram", TestEnum::kValue1);

  histogram_tester_.ExpectUniqueSample("Test.Histogram", TestEnum::kValue1, 1);
  histogram_tester_.ExpectUniqueSample("Test.Histogram.Profile1",
                                       TestEnum::kValue1, 1);
}

TEST_F(ProfileMetricsServiceTest,
       LogsCombinedSuffixedHistogramsIfIndexIsTooHigh) {
  // 20 is higher than kMaxProfileIndexToLog (19).
  ProfileMetricsContext context(20);
  ProfileMetricsService service(context);

  service.UmaHistogramEnumeration("Test.Histogram", TestEnum::kValue1);

  histogram_tester_.ExpectUniqueSample("Test.Histogram", TestEnum::kValue1, 1);
  histogram_tester_.ExpectUniqueSample("Test.Histogram.Profile20Plus",
                                       TestEnum::kValue1, 1);

  // 21 is also higher than kMaxProfileIndexToLog (19).
  ProfileMetricsContext context2(21);
  ProfileMetricsService service2(context2);

  service.UmaHistogramEnumeration("Test.Histogram", TestEnum::kValue1);

  histogram_tester_.ExpectUniqueSample("Test.Histogram", TestEnum::kValue1, 2);
  // Ensures that the logging is combined for all contexts above
  // kMaxProfileIndexToLog.
  histogram_tester_.ExpectUniqueSample("Test.Histogram.Profile20Plus",
                                       TestEnum::kValue1, 2);
}

TEST_F(ProfileMetricsServiceTest, DoesNotLogSuffixedHistogramsForEmptyContext) {
  // This creates an empty context.
  ProfileMetricsContext context;
  ProfileMetricsService service(context);

  service.UmaHistogramEnumeration("Test.Histogram", TestEnum::kValue1);

  histogram_tester_.ExpectUniqueSample("Test.Histogram", TestEnum::kValue1, 1);
  // No other histograms with the same prefix should be logged.
  EXPECT_EQ(histogram_tester_.GetTotalCountsForPrefix("Test.Histogram").size(),
            1u);
}

TEST_F(ProfileMetricsServiceTest,
       UmaHistogramExactLinearLogsToBaseAndSuffixedHistograms) {
  ProfileMetricsContext context(1);
  ProfileMetricsService service(context);

  constexpr int kExclusiveMax = 29;
  service.UmaHistogramExactLinear("Test.ExactLinear", 0, kExclusiveMax);
  service.UmaHistogramExactLinear("Test.ExactLinear", 14, kExclusiveMax);
  service.UmaHistogramExactLinear("Test.ExactLinear", 28, kExclusiveMax);
  service.UmaHistogramExactLinear("Test.ExactLinear", 29, kExclusiveMax);
  service.UmaHistogramExactLinear("Test.ExactLinear", 35, kExclusiveMax);

  EXPECT_THAT(histogram_tester_.GetAllSamples("Test.ExactLinear"),
              base::BucketsAre(base::Bucket(0, 1), base::Bucket(14, 1),
                               base::Bucket(28, 1), base::Bucket(29, 2)));
  EXPECT_THAT(histogram_tester_.GetAllSamples("Test.ExactLinear.Profile1"),
              base::BucketsAre(base::Bucket(0, 1), base::Bucket(14, 1),
                               base::Bucket(28, 1), base::Bucket(29, 2)));
}

TEST_F(ProfileMetricsServiceTest,
       UmaHistogramExactLinearDoesNotLogSuffixedHistogramForEmptyContext) {
  ProfileMetricsContext context(std::nullopt);
  ProfileMetricsService service(context);

  service.UmaHistogramExactLinear("Test.ExactLinear", 14, /*exclusive_max=*/29);

  histogram_tester_.ExpectUniqueSample("Test.ExactLinear", 14, 1);
  EXPECT_EQ(
      histogram_tester_.GetTotalCountsForPrefix("Test.ExactLinear").size(), 1u);
}

}  // namespace metrics
