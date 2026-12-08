// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/browser/reporting/browser_histogram/browser_histogram_event_controller.h"

#include <cstdint>
#include <memory>
#include <string_view>

#include "base/metrics/histogram_base.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_samples.h"
#include "base/metrics/statistics_recorder.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace enterprise_reporting {

namespace {

enum class TestSampleEnum {
  kZero = 0,
  kOne = 1,
  kTwo = 2,
  kMaxValue = kTwo,
};

void ExpectSamplesEqual(const base::HistogramSamples& actual,
                        const base::HistogramSamples& expected) {
  EXPECT_EQ(actual.TotalCount(), expected.TotalCount());
  EXPECT_EQ(actual.sum(), expected.sum());

  std::unique_ptr<base::SampleCountIterator> actual_it = actual.Iterator();
  std::unique_ptr<base::SampleCountIterator> expected_it = expected.Iterator();
  while (!actual_it->Done() && !expected_it->Done()) {
    base::HistogramBase::Sample32 actual_min = 0;
    int64_t actual_max = 0;
    base::HistogramBase::Count32 actual_count = 0;
    actual_it->Get(&actual_min, &actual_max, &actual_count);

    base::HistogramBase::Sample32 expected_min = 0;
    int64_t expected_max = 0;
    base::HistogramBase::Count32 expected_count = 0;
    expected_it->Get(&expected_min, &expected_max, &expected_count);

    EXPECT_EQ(actual_min, expected_min);
    EXPECT_EQ(actual_max, expected_max);
    EXPECT_EQ(actual_count, expected_count);

    actual_it->Next();
    expected_it->Next();
  }
  EXPECT_TRUE(actual_it->Done());
  EXPECT_TRUE(expected_it->Done());
}

}  // namespace

class BrowserHistogramEventControllerTest : public testing::Test {
 protected:
  std::unique_ptr<base::StatisticsRecorder> statistics_recorder_ =
      base::StatisticsRecorder::CreateTemporaryForTesting();
  base::test::TaskEnvironment task_environment_;
};

TEST_F(BrowserHistogramEventControllerTest,
       InactiveControllerIgnoresSamplesAndDeactivatingClearsState) {
  static constexpr std::string_view kAllowlist[] = {
      "Enterprise.Test.BrowserHistogram.ActiveToggle",
  };

  BrowserHistogramEventController controller(kAllowlist);
  EXPECT_FALSE(controller.IsActive());

  base::UmaHistogramBoolean(kAllowlist[0], true);
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(controller.HasPendingHistograms());
  EXPECT_EQ(controller.PendingHistogramCountForTesting(), 0u);

  controller.SetActive(true);
  EXPECT_TRUE(controller.IsActive());

  base::UmaHistogramBoolean(kAllowlist[0], true);
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(controller.HasPendingHistograms());
  EXPECT_EQ(controller.PendingHistogramCountForTesting(), 1u);

  controller.SetActive(false);
  EXPECT_FALSE(controller.IsActive());
  EXPECT_FALSE(controller.HasPendingHistograms());
  EXPECT_EQ(controller.PendingHistogramCountForTesting(), 0u);
}

TEST_F(BrowserHistogramEventControllerTest,
       AccumulatesExponentialLinearSparseAndIgnoresNonAllowlisted) {
  static constexpr std::string_view kAllowlist[] = {
      "Enterprise.Test.BrowserHistogram.Boolean",
      "Enterprise.Test.BrowserHistogram.Enum",
      "Enterprise.Test.BrowserHistogram.Sparse",
      "Enterprise.Test.BrowserHistogram.Times",
  };
  constexpr char kNotAllowlisted[] =
      "Enterprise.Test.BrowserHistogram.NotAllowlisted";

  BrowserHistogramEventController controller(kAllowlist);
  controller.SetActive(true);

  base::UmaHistogramBoolean(kAllowlist[0], false);
  base::UmaHistogramBoolean(kAllowlist[0], true);
  base::UmaHistogramEnumeration(kAllowlist[1], TestSampleEnum::kTwo);
  base::UmaHistogramSparse(kAllowlist[2], 42);
  base::UmaHistogramSparse(kAllowlist[2], 42);
  base::UmaHistogramTimes(kAllowlist[3], base::Milliseconds(25));
  base::UmaHistogramBoolean(kNotAllowlisted, true);

  task_environment_.RunUntilIdle();

  EXPECT_EQ(controller.PendingHistogramCountForTesting(), 4u);
  EXPECT_EQ(controller.GetPendingSamplesForTesting(kNotAllowlisted), nullptr);

  for (std::string_view name : kAllowlist) {
    SCOPED_TRACE(name);
    const base::HistogramSamples* actual =
        controller.GetPendingSamplesForTesting(name);
    ASSERT_NE(actual, nullptr);

    base::HistogramBase* histogram =
        base::StatisticsRecorder::FindHistogram(name);
    ASSERT_NE(histogram, nullptr);
    std::unique_ptr<base::HistogramSamples> expected =
        histogram->SnapshotSamples();
    ASSERT_NE(expected, nullptr);
    ExpectSamplesEqual(*actual, *expected);
  }
}

}  // namespace enterprise_reporting
