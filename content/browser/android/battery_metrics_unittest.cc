// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/android/battery_metrics.h"

#include "base/run_loop.h"
#include "base/test/metrics/histogram_tester.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace content {

using Delta = AndroidBatteryMetrics::EnergyConsumedTracker::Delta;

bool operator==(const Delta& lhs, const Delta& rhs) {
  return lhs.subsystem == rhs.subsystem &&
         lhs.energy_consumed_mwh == rhs.energy_consumed_mwh;
}

namespace {

using LoadingScenario = performance_scenarios::LoadingScenario;
using InputScenario = performance_scenarios::InputScenario;
using Subsystem = AndroidBatteryMetrics::EnergyConsumedTracker::Subsystem;
using ::testing::IsEmpty;
using ::testing::UnorderedElementsAre;

TEST(PerformanceScenarioTracker, UnknownScenarioByDefault) {
  AndroidBatteryMetrics::PerformanceScenarioTracker tracker;
  EXPECT_EQ(tracker.GetMetricSuffix(),
            "UnknownLoadingScenario_UnknownInputScenario");
}

TEST(PerformanceScenarioTracker, UpdateSetsNewScenario) {
  AndroidBatteryMetrics::PerformanceScenarioTracker tracker;
  tracker.UpdateLoadingScenario(LoadingScenario::kNoPageLoading);
  tracker.UpdateInputScenario(InputScenario::kNoInput);
  EXPECT_EQ(tracker.GetMetricSuffix(), "NoPageLoading_NoInput");
}

TEST(PerformanceScenarioTracker, InputTypingTakesPrecedenceOverNoInput) {
  AndroidBatteryMetrics::PerformanceScenarioTracker tracker;
  tracker.UpdateInputScenario(InputScenario::kNoInput);
  tracker.UpdateInputScenario(InputScenario::kTyping);
  tracker.UpdateInputScenario(InputScenario::kNoInput);
  EXPECT_EQ(tracker.GetMetricSuffix(), "UnknownLoadingScenario_Typing");
}

TEST(PerformanceScenarioTracker, InputTapTakesPrecedenceOverTyping) {
  AndroidBatteryMetrics::PerformanceScenarioTracker tracker;
  tracker.UpdateInputScenario(InputScenario::kNoInput);
  tracker.UpdateInputScenario(InputScenario::kTyping);
  tracker.UpdateInputScenario(InputScenario::kTap);
  tracker.UpdateInputScenario(InputScenario::kTyping);
  tracker.UpdateInputScenario(InputScenario::kNoInput);
  EXPECT_EQ(tracker.GetMetricSuffix(), "UnknownLoadingScenario_Tap");
}

TEST(PerformanceScenarioTracker, InputScrollTakesPrecedence) {
  AndroidBatteryMetrics::PerformanceScenarioTracker tracker;
  tracker.UpdateInputScenario(InputScenario::kNoInput);
  tracker.UpdateInputScenario(InputScenario::kTyping);
  tracker.UpdateInputScenario(InputScenario::kTap);
  tracker.UpdateInputScenario(InputScenario::kScroll);
  tracker.UpdateInputScenario(InputScenario::kTap);
  tracker.UpdateInputScenario(InputScenario::kTyping);
  tracker.UpdateInputScenario(InputScenario::kNoInput);
  EXPECT_EQ(tracker.GetMetricSuffix(), "UnknownLoadingScenario_Scroll");
}

TEST(PerformanceScenarioTracker, FocusedLoadingTakesPrecedence) {
  AndroidBatteryMetrics::PerformanceScenarioTracker tracker;
  tracker.UpdateLoadingScenario(LoadingScenario::kNoPageLoading);
  tracker.UpdateLoadingScenario(LoadingScenario::kBackgroundPageLoading);
  tracker.UpdateLoadingScenario(LoadingScenario::kVisiblePageLoading);
  tracker.UpdateLoadingScenario(LoadingScenario::kFocusedPageLoading);
  tracker.UpdateLoadingScenario(LoadingScenario::kVisiblePageLoading);
  tracker.UpdateLoadingScenario(LoadingScenario::kBackgroundPageLoading);
  tracker.UpdateLoadingScenario(LoadingScenario::kNoPageLoading);
  // No loading -> background loading -> visible loading -> focused loading ->
  // visible loading -> background loading -> no loading. The overall scenario
  // is "FocusedPageLoading".
  EXPECT_EQ(tracker.GetMetricSuffix(),
            "FocusedPageLoading_UnknownInputScenario");
}

TEST(PerformanceScenarioTracker,
     VisibleLoadingTakesPrecedenceOverBackgroundLoading) {
  AndroidBatteryMetrics::PerformanceScenarioTracker tracker;
  tracker.UpdateLoadingScenario(LoadingScenario::kNoPageLoading);
  tracker.UpdateLoadingScenario(LoadingScenario::kBackgroundPageLoading);
  tracker.UpdateLoadingScenario(LoadingScenario::kVisiblePageLoading);
  tracker.UpdateLoadingScenario(LoadingScenario::kBackgroundPageLoading);
  tracker.UpdateLoadingScenario(LoadingScenario::kNoPageLoading);
  // No loading -> background loading -> visible loading ->
  // background loading -> no loading. The overall scenario is
  // "VisiblePageLoading".
  EXPECT_EQ(tracker.GetMetricSuffix(),
            "VisiblePageLoading_UnknownInputScenario");
}

TEST(PerformanceScenarioTracker,
     BackgroundLoadingTakesPrecedenceOverNoLoading) {
  AndroidBatteryMetrics::PerformanceScenarioTracker tracker;
  tracker.UpdateLoadingScenario(LoadingScenario::kNoPageLoading);
  tracker.UpdateLoadingScenario(LoadingScenario::kBackgroundPageLoading);
  tracker.UpdateLoadingScenario(LoadingScenario::kNoPageLoading);
  // No loading -> background loading -> no loading. The overall scenario is
  // "BackgroundPageLoading".
  EXPECT_EQ(tracker.GetMetricSuffix(),
            "BackgroundPageLoading_UnknownInputScenario");
}

TEST(PerformanceScenarioTracker, ResetSetsLatestScenario) {
  AndroidBatteryMetrics::PerformanceScenarioTracker tracker;
  // Visible loading + typing first.
  tracker.UpdateLoadingScenario(LoadingScenario::kVisiblePageLoading);
  tracker.UpdateInputScenario(InputScenario::kTyping);
  // No loading and no input after it.
  tracker.UpdateLoadingScenario(LoadingScenario::kNoPageLoading);
  tracker.UpdateInputScenario(InputScenario::kNoInput);
  // Visible loading and typing take precedence (see Precedence tests above).
  ASSERT_EQ(tracker.GetMetricSuffix(), "VisiblePageLoading_Typing");

  tracker.UseLatestScenarios();
  // Visible loading + typing is no longer in the tracked window.
  EXPECT_EQ(tracker.GetMetricSuffix(), "NoPageLoading_NoInput");
}

TEST(EnergyConsumedTracker, InitiallyEmptyDeltas) {
  AndroidBatteryMetrics::EnergyConsumedTracker tracker;
  // No previous values in the tracker, so no deltas to report.
  EXPECT_THAT(tracker.GetDeltas({{"CPU", 10000}}), IsEmpty());
}

TEST(EnergyConsumedTracker, AllKnownSubsystems) {
  AndroidBatteryMetrics::EnergyConsumedTracker tracker;
  tracker.UpdatePowerMonitorReadings(
      {{"CPU", 3600}, {"GPU", 10 * 3600}, {"DISPLAY", 100 * 3600}});
  EXPECT_THAT(
      tracker.GetDeltas(
          {{"CPU", 2 * 3600}, {"GPU", 20 * 3600}, {"DISPLAY", 200 * 3600}}),
      UnorderedElementsAre(Delta{Subsystem::kCpu, 1},
                           Delta{Subsystem::kGpu, 10},
                           Delta{Subsystem::kDisplay, 100}));
}

TEST(EnergyConsumedTracker, UnknownSubsystemsReportedAsOther) {
  AndroidBatteryMetrics::EnergyConsumedTracker tracker;
  tracker.UpdatePowerMonitorReadings(
      {{"Unknown1", 3600}, {"Unknown2", 10 * 3600}});
  // All deltas from unknown subsystems reported together as "Other".
  EXPECT_THAT(
      tracker.GetDeltas({{"Unknown1", 2 * 3600}, {"Unknown2", 20 * 3600}}),
      UnorderedElementsAre(Delta{Subsystem::kOther, 11}));
}

TEST(EnergyConsumedTracker, SumsUpDifferentCpus) {
  AndroidBatteryMetrics::EnergyConsumedTracker tracker;
  tracker.UpdatePowerMonitorReadings(
      {{"CPU/0", 3600}, {"CPU/1", 10 * 3600}, {"CPU/2", 100 * 3600}});
  EXPECT_THAT(
      tracker.GetDeltas(
          {{"CPU/0", 2 * 3600}, {"CPU/1", 20 * 3600}, {"CPU/2", 200 * 3600}}),
      UnorderedElementsAre(Delta{Subsystem::kCpu, 111}));
}

TEST(EnergyConsumedTracker, DoesNotReportNegativeValues) {
  AndroidBatteryMetrics::EnergyConsumedTracker tracker;
  tracker.UpdatePowerMonitorReadings({{"CPU", 10 * 3600}});
  // The new value is lower than the previous one. The tracker should report 0,
  // not a negative value.
  EXPECT_THAT(tracker.GetDeltas({{"CPU", 3600}}),
              UnorderedElementsAre(Delta{Subsystem::kCpu, 0}));
}

TEST(EnergyConsumedTracker, TreatsZerosAsErrors) {
  AndroidBatteryMetrics::EnergyConsumedTracker tracker;
  tracker.UpdatePowerMonitorReadings({{"CPU", 3600}});
  // 0 value for total energy is an error. The tracker should not report any
  // deltas.
  EXPECT_THAT(tracker.GetDeltas({{"CPU", 0}}), IsEmpty());
}

}  // namespace

class AndroidBatteryMetricsTest : public testing::Test {
 protected:
  void ResetMetrics(int initial_remaining_capacity_uah) {
    metrics_.ResetMetrics(initial_remaining_capacity_uah, {});
  }

  void UpdateAndReportMetrics(int remaining_capacity_uah, bool disabling) {
    metrics_.UpdateAndReportMetrics(remaining_capacity_uah, {}, disabling);
    base::RunLoop run_loop;
    GetUIThreadTaskRunner({base::TaskPriority::BEST_EFFORT})
        ->PostTask(FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  BrowserTaskEnvironment task_environment_;
  AndroidBatteryMetrics metrics_{AndroidBatteryMetrics::ForTesting{}};
};

TEST_F(AndroidBatteryMetricsTest, NormalCapacityDrops) {
  base::HistogramTester histogram_tester;
  ResetMetrics(4'000'000);

  // First drop: reported to non-exclusive histograms only.
  UpdateAndReportMetrics(3'990'000, /*disabling=*/false);
  histogram_tester.ExpectUniqueSample("Power.ForegroundBatteryDrain.30Seconds",
                                      10'000, 1);
  histogram_tester.ExpectUniqueSample(
      "Power.ForegroundBatteryDrain.30SecondsAvg2", 10'000, 1);
  histogram_tester.ExpectBucketCount("Power.ForegroundBatteryDrain", 1, 100);
  histogram_tester.ExpectTotalCount(
      "Power.ForegroundBatteryDrain.30Seconds.Exclusive", 0);
  histogram_tester.ExpectTotalCount(
      "Power.ForegroundBatteryDrain.30SecondsAvg2.Exclusive", 0);
  histogram_tester.ExpectTotalCount("Power.ForegroundBatteryDrain.Exclusive",
                                    0);

  // Second drop: also reported to exclusive histograms.
  UpdateAndReportMetrics(3'970'000, /*disabling=*/false);
  histogram_tester.ExpectBucketCount("Power.ForegroundBatteryDrain.30Seconds",
                                     20'000, 1);
  histogram_tester.ExpectUniqueSample(
      "Power.ForegroundBatteryDrain.30Seconds.Exclusive", 20'000, 1);
  histogram_tester.ExpectBucketCount(
      "Power.ForegroundBatteryDrain.30SecondsAvg2", 20'000, 1);
  histogram_tester.ExpectUniqueSample(
      "Power.ForegroundBatteryDrain.30SecondsAvg2.Exclusive", 20'000, 1);
  histogram_tester.ExpectBucketCount("Power.ForegroundBatteryDrain", 1, 300);
  histogram_tester.ExpectBucketCount("Power.ForegroundBatteryDrain.Exclusive",
                                     1, 200);
}

TEST_F(AndroidBatteryMetricsTest, IgnoresZeroReadingMidSession) {
  base::HistogramTester histogram_tester;
  ResetMetrics(4'000'000);

  // An unavailable (0) reading must neither report a bogus full-battery drain
  // nor clobber the previous valid baseline.
  UpdateAndReportMetrics(0, /*disabling=*/false);
  histogram_tester.ExpectUniqueSample("Power.ForegroundBatteryDrain.30Seconds",
                                      0, 1);
  histogram_tester.ExpectTotalCount(
      "Power.ForegroundBatteryDrain.30SecondsAvg2", 0);
  histogram_tester.ExpectTotalCount("Power.ForegroundBatteryDrain", 0);

  // Subsequent valid reading computes the drop against the preserved baseline
  // and averages it across the two 30-second intervals.
  UpdateAndReportMetrics(3'980'000, /*disabling=*/false);
  histogram_tester.ExpectBucketCount("Power.ForegroundBatteryDrain.30Seconds",
                                     20'000, 1);
  histogram_tester.ExpectUniqueSample(
      "Power.ForegroundBatteryDrain.30SecondsAvg2", 10'000, 2);
  histogram_tester.ExpectBucketCount("Power.ForegroundBatteryDrain", 1, 200);
}

TEST_F(AndroidBatteryMetricsTest, RecoversFromUnavailableInitialReading) {
  base::HistogramTester histogram_tester;
  ResetMetrics(0);

  // First valid reading establishes the baseline without emitting a bogus drop.
  UpdateAndReportMetrics(4'000'000, /*disabling=*/false);
  histogram_tester.ExpectUniqueSample("Power.ForegroundBatteryDrain.30Seconds",
                                      0, 1);
  histogram_tester.ExpectTotalCount(
      "Power.ForegroundBatteryDrain.30SecondsAvg2", 0);
  histogram_tester.ExpectTotalCount("Power.ForegroundBatteryDrain", 0);

  // Next drop is reported over 1 interval (not diluted by the failed startup).
  UpdateAndReportMetrics(3'990'000, /*disabling=*/false);
  histogram_tester.ExpectBucketCount("Power.ForegroundBatteryDrain.30Seconds",
                                     10'000, 1);
  histogram_tester.ExpectUniqueSample(
      "Power.ForegroundBatteryDrain.30SecondsAvg2", 10'000, 1);
  histogram_tester.ExpectBucketCount("Power.ForegroundBatteryDrain", 1, 100);
}

TEST_F(AndroidBatteryMetricsTest, DisablingWithUnavailableReadings) {
  {
    base::HistogramTester histogram_tester;
    ResetMetrics(0);
    UpdateAndReportMetrics(0, /*disabling=*/false);
    UpdateAndReportMetrics(0, /*disabling=*/true);
    histogram_tester.ExpectUniqueSample(
        "Power.ForegroundBatteryDrain.30Seconds", 0, 2);
    histogram_tester.ExpectUniqueSample(
        "Power.ForegroundBatteryDrain.30SecondsAvg2", 0, 2);
    histogram_tester.ExpectTotalCount("Power.ForegroundBatteryDrain", 0);
    histogram_tester.ExpectTotalCount("Power.ForegroundBatteryDrain.Exclusive",
                                      0);
  }
  {
    base::HistogramTester histogram_tester;
    ResetMetrics(0);
    // Disabling on the first valid reading after an unavailable initial reading
    // must not divide by zero.
    UpdateAndReportMetrics(4'000'000, /*disabling=*/true);
    histogram_tester.ExpectUniqueSample(
        "Power.ForegroundBatteryDrain.30Seconds", 0, 1);
    histogram_tester.ExpectUniqueSample(
        "Power.ForegroundBatteryDrain.30SecondsAvg2", 0, 1);
    histogram_tester.ExpectTotalCount("Power.ForegroundBatteryDrain", 0);
  }
}

}  // namespace content
