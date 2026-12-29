// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/default_browser/default_status/model/default_browser_api_monitor.h"

#import <memory>
#import <optional>

#import "base/functional/bind.h"
#import "base/strings/stringprintf.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/time/time.h"
#import "base/time/time_override.h"
#import "base/types/expected.h"
#import "components/prefs/testing_pref_service.h"
#import "ios/chrome/browser/default_browser/default_status/model/default_browser_api_call_tracker.h"
#import "ios/chrome/browser/default_browser/default_status/model/default_status_types.h"
#import "ios/chrome/browser/default_browser/default_status/model/fake_default_browser_system_call.h"
#import "ios/chrome/browser/default_browser/model/utils_test_support.h"
#import "ios/chrome/browser/shared/model/utils/first_run_test_util.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {

// Verifies that no success-only histograms were recorded in `histogram_tester`.
void ExpectSuccessHistogramsToHaveNoSamples(
    const base::HistogramTester& histogram_tester) {
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.DaysSinceLastSuccessfulCall", 0);
  histogram_tester.ExpectTotalCount("IOS.DefaultStatusAPI.IsDefaultBrowser", 0);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.IsDefaultBrowser.Cohort1", 0);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.IsDefaultBrowser.Cohort2", 0);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.IsDefaultBrowser.Cohort3", 0);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.IsDefaultBrowser.Cohort4", 0);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.IsDefaultBrowser.StrictCohorts", 0);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.DefaultStatusRetention", 0);
  histogram_tester.ExpectTotalCount("IOS.DefaultStatusAPI.HeuristicAssessment1",
                                    0);
  histogram_tester.ExpectTotalCount("IOS.DefaultStatusAPI.HeuristicAssessment3",
                                    0);
  histogram_tester.ExpectTotalCount("IOS.DefaultStatusAPI.HeuristicAssessment7",
                                    0);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.HeuristicAssessment14", 0);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.HeuristicAssessment21", 0);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.HeuristicAssessment28", 0);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.HeuristicAssessment35", 0);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.HeuristicAssessment42", 0);
}

// The Local State pref in which `DefaultBrowserAPICallTracker` stores the last
// successful answer.
constexpr char kDefaultStatusAPIResultPref[] = "DefaultStatusAPIResult";

// An integer that the call tracker does not recognize as a stored answer.
constexpr int kUnrecognizedStoredResult = 42;

// Returns a `DefaultBrowserAPISystemCall` that always succeeds with
// `is_default`.
DefaultBrowserAPISystemCall AlwaysSucceedingSystemCall(bool is_default) {
  return base::BindRepeating(
      [](bool answer) -> DefaultBrowserAPISystemResult {
        return base::ok(answer);
      },
      is_default);
}

// Registers the Local State prefs required by the call tracker and monitor.
void RegisterPrefs(TestingPrefServiceSimple& prefs) {
  DefaultBrowserAPICallTracker::RegisterLocalStatePrefs(prefs.registry());
  DefaultBrowserAPIMonitor::RegisterLocalStatePrefs(prefs.registry());
}

}  // namespace

// Test fixture for `DefaultBrowserAPIMonitor`.
class DefaultBrowserAPIMonitorTest : public PlatformTest {
 public:
  DefaultBrowserAPIMonitorTest() {
    now_override_ = base::Time();
    ClearDefaultBrowserPromoData();
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{kRunDefaultStatusCheck},
        /*disabled_features=*/{});
    RegisterPrefs(pref_service_);
    call_tracker_ = DefaultBrowserAPICallTracker::CreateForTesting(
        pref_service_, fake_system_call_.AsCallback());
    monitor_.emplace(pref_service_, *call_tracker_);
    first_run_recency_.emplace(100);
  }

  ~DefaultBrowserAPIMonitorTest() override {
    ClearDefaultBrowserPromoData();
    now_override_ = base::Time();
  }

  static base::Time NowOverride() { return now_override_; }

  static void SetNowOverride(base::Time now_override) {
    now_override_ = now_override;
  }

  static void SetNowFromUTCString(const char* utc_string) {
    base::Time parsed_time;
    ASSERT_TRUE(base::Time::FromUTCString(utc_string, &parsed_time));
    now_override_ = parsed_time;
  }

 protected:
  DefaultBrowserAPIMonitor& monitor() { return *monitor_; }
  FakeDefaultBrowserSystemCall& fake_system_call() { return fake_system_call_; }

  std::optional<ScopedForceFirstRunRecency> first_run_recency_;
  base::test::ScopedFeatureList scoped_feature_list_;
  TestingPrefServiceSimple pref_service_;
  FakeDefaultBrowserSystemCall fake_system_call_;
  std::unique_ptr<DefaultBrowserAPICallTracker> call_tracker_;
  std::optional<DefaultBrowserAPIMonitor> monitor_;
  static base::Time now_override_;
};

base::Time DefaultBrowserAPIMonitorTest::now_override_;

// Tests that `RunCohortCheckIfDueForTesting` does not query the system API or
// record metrics when `kRunDefaultStatusCheck` is disabled.
TEST_F(DefaultBrowserAPIMonitorTest, DisabledFeatureDoesNotQuerySystem) {
  base::test::ScopedFeatureList disabled_feature_list;
  disabled_feature_list.InitAndDisableFeature(kRunDefaultStatusCheck);

  base::subtle::ScopedTimeClockOverrides time_override(
      &DefaultBrowserAPIMonitorTest::NowOverride, nullptr, nullptr);
  SetNowFromUTCString("2025-01-15");

  base::HistogramTester histogram_tester;
  monitor().RunCohortCheckIfDueForTesting(/*cohort_override=*/1);

  histogram_tester.ExpectTotalCount("IOS.DefaultStatusAPI.OutcomeType", 0);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.CooldownError.DaysLeft", 0);
  ExpectSuccessHistogramsToHaveNoSamples(histogram_tester);
}

// Tests that `RunCohortCheckIfDueForTesting` does not assign a cohort or query
// the system API when the client completed First Run less than 28 days ago, and
// proceeds once the client is at least 28 days old.
TEST_F(DefaultBrowserAPIMonitorTest,
       NewClientDoesNotAssignCohortOrQuerySystem) {
  base::subtle::ScopedTimeClockOverrides time_override(
      &DefaultBrowserAPIMonitorTest::NowOverride, nullptr, nullptr);
  SetNowFromUTCString("2025-01-15");

  base::HistogramTester histogram_tester;

  // Missing First Run sentinel is treated as a new client.
  first_run_recency_.reset();
  monitor().RunCohortCheckIfDueForTesting(/*cohort_override=*/1);
  histogram_tester.ExpectTotalCount("IOS.DefaultStatusAPI.OutcomeType", 0);

  // 27 days since First Run is still below the 28-day threshold.
  first_run_recency_.emplace(27);
  monitor().RunCohortCheckIfDueForTesting(/*cohort_override=*/1);
  histogram_tester.ExpectTotalCount("IOS.DefaultStatusAPI.OutcomeType", 0);

  // Advance to February and mark First Run as 29 days old. Because no cohort
  // was persisted during the earlier January calls, `cohort_override = 2` takes
  // effect and queries immediately in February.
  SetNowFromUTCString("2025-02-15");
  first_run_recency_.emplace(29);
  fake_system_call().SetNextResult(base::ok(true));
  monitor().RunCohortCheckIfDueForTesting(/*cohort_override=*/2);

  histogram_tester.ExpectBucketCount("IOS.DefaultStatusAPI.OutcomeType",
                                     DefaultStatusAPIOutcomeType::kSuccess, 1);
  histogram_tester.ExpectBucketCount(
      "IOS.DefaultStatusAPI.IsDefaultBrowser.Cohort2", true, 1);
}

// Tests that once a cohort is assigned, subsequent calls to
// `RunCohortCheckIfDueForTesting` keep the existing cohort assignment.
TEST_F(DefaultBrowserAPIMonitorTest, CohortAssignmentPersistsAcrossCalls) {
  base::subtle::ScopedTimeClockOverrides time_override(
      &DefaultBrowserAPIMonitorTest::NowOverride, nullptr, nullptr);
  base::HistogramTester histogram_tester;

  // Assign Cohort 2 in January (before Cohort 2's February window).
  SetNowFromUTCString("2025-01-15");
  monitor().RunCohortCheckIfDueForTesting(/*cohort_override=*/2);

  // Calling again in January with `cohort_override = 1` must not overwrite the
  // existing Cohort 2 assignment or trigger a January query.
  monitor().RunCohortCheckIfDueForTesting(/*cohort_override=*/1);
  histogram_tester.ExpectTotalCount("IOS.DefaultStatusAPI.OutcomeType", 0);

  // In February, the persisted Cohort 2 assignment triggers as expected.
  SetNowFromUTCString("2025-02-15");
  fake_system_call().SetNextResult(base::ok(true));
  monitor().RunCohortCheckIfDueForTesting(/*cohort_override=*/1);
  histogram_tester.ExpectBucketCount(
      "IOS.DefaultStatusAPI.IsDefaultBrowser.Cohort2", true, 1);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.IsDefaultBrowser.Cohort1", 0);
}

// Tests that `RunCohortCheckIfDue` randomly assigns a valid cohort in `1..4`
// that queries the system API exactly once during a 4-month cycle.
TEST_F(DefaultBrowserAPIMonitorTest, RandomCohortAssignmentQueriesWithinCycle) {
  base::subtle::ScopedTimeClockOverrides time_override(
      &DefaultBrowserAPIMonitorTest::NowOverride, nullptr, nullptr);

  static constexpr const char* kCycleDates[] = {"2025-01-15", "2025-02-15",
                                                "2025-03-15", "2025-04-15"};

  for (int i = 0; i < 50; ++i) {
    SCOPED_TRACE(base::StringPrintf("Iteration %d", i));
    TestingPrefServiceSimple iteration_prefs;
    RegisterPrefs(iteration_prefs);
    std::unique_ptr<DefaultBrowserAPICallTracker> iteration_call_tracker =
        DefaultBrowserAPICallTracker::CreateForTesting(
            iteration_prefs, AlwaysSucceedingSystemCall(/*is_default=*/true));
    DefaultBrowserAPIMonitor iteration_monitor(iteration_prefs,
                                               *iteration_call_tracker);
    base::HistogramTester histogram_tester;

    for (const char* date_str : kCycleDates) {
      SetNowFromUTCString(date_str);
      iteration_monitor.RunCohortCheckIfDue();
    }

    // Across the 4 months of a cycle, the assigned cohort must query exactly
    // once and log to `StrictCohorts`.
    histogram_tester.ExpectUniqueSample("IOS.DefaultStatusAPI.OutcomeType",
                                        DefaultStatusAPIOutcomeType::kSuccess,
                                        1);
    histogram_tester.ExpectUniqueSample(
        "IOS.DefaultStatusAPI.IsDefaultBrowser.StrictCohorts", true, 1);
  }
}

// Tests that for all 12 calendar months, a client assigned to the current
// month's cohort immediately queries the system API and schedules its next
// retry for the 1st of the cohort's month in the next cycle (including year
// rollover).
TEST_F(DefaultBrowserAPIMonitorTest, CohortSchedulingWhenAssignedInOwnMonth) {
  base::subtle::ScopedTimeClockOverrides time_override(
      &DefaultBrowserAPIMonitorTest::NowOverride, nullptr, nullptr);

  struct ScheduleCase {
    const char* assign_date;
    int cohort;
    const char* next_window_start;
  };

  static constexpr ScheduleCase kCases[] = {
      {"2025-01-15", 1, "2025-05-01"}, {"2025-02-15", 2, "2025-06-01"},
      {"2025-03-15", 3, "2025-07-01"}, {"2025-04-15", 4, "2025-08-01"},
      {"2025-05-15", 1, "2025-09-01"}, {"2025-06-15", 2, "2025-10-01"},
      {"2025-07-15", 3, "2025-11-01"}, {"2025-08-15", 4, "2025-12-01"},
      {"2025-09-15", 1, "2026-01-01"}, {"2025-10-15", 2, "2026-02-01"},
      {"2025-11-15", 3, "2026-03-01"}, {"2025-12-15", 4, "2026-04-01"},
  };

  for (const ScheduleCase& test_case : kCases) {
    SCOPED_TRACE(base::StringPrintf("Assign %s cohort %d -> next %s",
                                    test_case.assign_date, test_case.cohort,
                                    test_case.next_window_start));
    TestingPrefServiceSimple case_prefs;
    RegisterPrefs(case_prefs);
    FakeDefaultBrowserSystemCall case_system_call;
    std::unique_ptr<DefaultBrowserAPICallTracker> case_call_tracker =
        DefaultBrowserAPICallTracker::CreateForTesting(
            case_prefs, case_system_call.AsCallback());
    DefaultBrowserAPIMonitor case_monitor(case_prefs, *case_call_tracker);
    base::HistogramTester histogram_tester;

    // Initial check in the cohort's own month executes immediately.
    SetNowFromUTCString(test_case.assign_date);
    case_system_call.SetNextResult(base::ok(true));
    case_monitor.RunCohortCheckIfDueForTesting(test_case.cohort);
    histogram_tester.ExpectTotalCount("IOS.DefaultStatusAPI.OutcomeType", 1);

    base::Time next_window;
    ASSERT_TRUE(
        base::Time::FromUTCString(test_case.next_window_start, &next_window));

    // One day before the next cycle's window, the client is still on cooldown.
    SetNowOverride(next_window - base::Days(1));
    case_monitor.RunCohortCheckIfDueForTesting(test_case.cohort);
    histogram_tester.ExpectTotalCount("IOS.DefaultStatusAPI.OutcomeType", 1);

    // On the exact first day of the next cycle's window, the query executes.
    SetNowOverride(next_window);
    case_system_call.SetNextResult(base::ok(true));
    case_monitor.RunCohortCheckIfDueForTesting(test_case.cohort);
    histogram_tester.ExpectTotalCount("IOS.DefaultStatusAPI.OutcomeType", 2);
  }
}

// Tests that for all 12 calendar months and all cohorts whose window is not the
// current month, `RunCohortCheckIfDueForTesting` defers querying until the 1st
// of the cohort's next reporting month (including year rollover).
TEST_F(DefaultBrowserAPIMonitorTest,
       CohortSchedulingWhenAssignedOutsideOwnMonth) {
  base::subtle::ScopedTimeClockOverrides time_override(
      &DefaultBrowserAPIMonitorTest::NowOverride, nullptr, nullptr);

  struct DeferredScheduleCase {
    const char* assign_date;
    int cohort;
    const char* first_window_start;
  };

  static constexpr DeferredScheduleCase kCases[] = {
      // January (Cohort 1 active; Cohorts 2, 3, 4 deferred).
      {"2025-01-15", 2, "2025-02-01"},
      {"2025-01-15", 3, "2025-03-01"},
      {"2025-01-15", 4, "2025-04-01"},
      // February (Cohort 2 active; Cohorts 1, 3, 4 deferred).
      {"2025-02-15", 1, "2025-05-01"},
      {"2025-02-15", 3, "2025-03-01"},
      {"2025-02-15", 4, "2025-04-01"},
      // March (Cohort 3 active; Cohorts 1, 2, 4 deferred).
      {"2025-03-15", 1, "2025-05-01"},
      {"2025-03-15", 2, "2025-06-01"},
      {"2025-03-15", 4, "2025-04-01"},
      // April (Cohort 4 active; Cohorts 1, 2, 3 deferred).
      {"2025-04-15", 1, "2025-05-01"},
      {"2025-04-15", 2, "2025-06-01"},
      {"2025-04-15", 3, "2025-07-01"},
      // May (Cohort 1 active; Cohorts 2, 3, 4 deferred).
      {"2025-05-15", 2, "2025-06-01"},
      {"2025-05-15", 3, "2025-07-01"},
      {"2025-05-15", 4, "2025-08-01"},
      // June (Cohort 2 active; Cohorts 1, 3, 4 deferred).
      {"2025-06-15", 1, "2025-09-01"},
      {"2025-06-15", 3, "2025-07-01"},
      {"2025-06-15", 4, "2025-08-01"},
      // July (Cohort 3 active; Cohorts 1, 2, 4 deferred).
      {"2025-07-15", 1, "2025-09-01"},
      {"2025-07-15", 2, "2025-10-01"},
      {"2025-07-15", 4, "2025-08-01"},
      // August (Cohort 4 active; Cohorts 1, 2, 3 deferred).
      {"2025-08-15", 1, "2025-09-01"},
      {"2025-08-15", 2, "2025-10-01"},
      {"2025-08-15", 3, "2025-11-01"},
      // September (Cohort 1 active; Cohorts 2, 3, 4 deferred).
      {"2025-09-15", 2, "2025-10-01"},
      {"2025-09-15", 3, "2025-11-01"},
      {"2025-09-15", 4, "2025-12-01"},
      // October (Cohort 2 active; Cohorts 1, 3, 4 deferred).
      {"2025-10-15", 1, "2026-01-01"},
      {"2025-10-15", 3, "2025-11-01"},
      {"2025-10-15", 4, "2025-12-01"},
      // November (Cohort 3 active; Cohorts 1, 2, 4 deferred).
      {"2025-11-15", 1, "2026-01-01"},
      {"2025-11-15", 2, "2026-02-01"},
      {"2025-11-15", 4, "2025-12-01"},
      // December (Cohort 4 active; Cohorts 1, 2, 3 deferred).
      {"2025-12-15", 1, "2026-01-01"},
      {"2025-12-15", 2, "2026-02-01"},
      {"2025-12-15", 3, "2026-03-01"},
  };

  for (const DeferredScheduleCase& test_case : kCases) {
    SCOPED_TRACE(base::StringPrintf("Assign %s cohort %d -> first %s",
                                    test_case.assign_date, test_case.cohort,
                                    test_case.first_window_start));
    TestingPrefServiceSimple case_prefs;
    RegisterPrefs(case_prefs);
    FakeDefaultBrowserSystemCall case_system_call;
    std::unique_ptr<DefaultBrowserAPICallTracker> case_call_tracker =
        DefaultBrowserAPICallTracker::CreateForTesting(
            case_prefs, case_system_call.AsCallback());
    DefaultBrowserAPIMonitor case_monitor(case_prefs, *case_call_tracker);
    base::HistogramTester histogram_tester;

    // Initial check outside the cohort's month assigns the cohort without
    // querying the system API.
    SetNowFromUTCString(test_case.assign_date);
    case_monitor.RunCohortCheckIfDueForTesting(test_case.cohort);
    histogram_tester.ExpectTotalCount("IOS.DefaultStatusAPI.OutcomeType", 0);

    base::Time first_window;
    ASSERT_TRUE(
        base::Time::FromUTCString(test_case.first_window_start, &first_window));

    // One day before the cohort's first window, the client is still waiting.
    SetNowOverride(first_window - base::Days(1));
    case_monitor.RunCohortCheckIfDueForTesting(test_case.cohort);
    histogram_tester.ExpectTotalCount("IOS.DefaultStatusAPI.OutcomeType", 0);

    // On the exact first day of the cohort's window, the query executes.
    SetNowOverride(first_window);
    case_system_call.SetNextResult(base::ok(true));
    case_monitor.RunCohortCheckIfDueForTesting(test_case.cohort);
    histogram_tester.ExpectTotalCount("IOS.DefaultStatusAPI.OutcomeType", 1);
  }
}

// Tests that `RunCohortCheckIfDueForTesting` records `kCooldownError` and
// `IOS.DefaultStatusAPI.CooldownError.DaysLeft` when the system API returns a
// rate-limited error, suppresses calls during the cooldown period, and retries
// once the retry date is reached.
TEST_F(DefaultBrowserAPIMonitorTest,
       SystemCooldownErrorSchedulesRetryAndRecordsDaysLeft) {
  base::subtle::ScopedTimeClockOverrides time_override(
      &DefaultBrowserAPIMonitorTest::NowOverride, nullptr, nullptr);
  SetNowFromUTCString("2025-01-15");

  base::HistogramTester histogram_tester;
  base::Time retry_date = base::Time::Now() + base::Days(100);

  fake_system_call().SetNextResult(
      base::unexpected(DefaultBrowserAPISystemFailure{
          .error = DefaultBrowserAPISystemError::kRateLimited,
          .retry_time = retry_date}));
  monitor().RunCohortCheckIfDueForTesting(/*cohort_override=*/1);

  histogram_tester.ExpectUniqueSample(
      "IOS.DefaultStatusAPI.OutcomeType",
      DefaultStatusAPIOutcomeType::kCooldownError, 1);
  histogram_tester.ExpectUniqueSample(
      "IOS.DefaultStatusAPI.CooldownError.DaysLeft", 100, 1);
  ExpectSuccessHistogramsToHaveNoSamples(histogram_tester);

  // Calling before `retry_date` does not invoke the system callback.
  SetNowOverride(retry_date - base::Days(1));
  monitor().RunCohortCheckIfDueForTesting(/*cohort_override=*/1);
  histogram_tester.ExpectTotalCount("IOS.DefaultStatusAPI.OutcomeType", 1);

  // Calling at `retry_date` invokes the system callback.
  SetNowOverride(retry_date);
  fake_system_call().SetNextResult(base::ok(true));
  monitor().RunCohortCheckIfDueForTesting(/*cohort_override=*/1);
  histogram_tester.ExpectTotalCount("IOS.DefaultStatusAPI.OutcomeType", 2);
  histogram_tester.ExpectBucketCount("IOS.DefaultStatusAPI.OutcomeType",
                                     DefaultStatusAPIOutcomeType::kSuccess, 1);
}

// Tests that a rate-limited error without a retry date records `kCooldownError`
// without recording `CooldownError.DaysLeft` or advancing the retry timestamp.
TEST_F(DefaultBrowserAPIMonitorTest,
       SystemCooldownErrorWithoutRetryDateAllowsImmediateRetry) {
  base::subtle::ScopedTimeClockOverrides time_override(
      &DefaultBrowserAPIMonitorTest::NowOverride, nullptr, nullptr);
  SetNowFromUTCString("2025-01-15");

  base::HistogramTester histogram_tester;
  fake_system_call().SetNextResult(
      base::unexpected(DefaultBrowserAPISystemFailure{
          .error = DefaultBrowserAPISystemError::kRateLimited}));
  monitor().RunCohortCheckIfDueForTesting(/*cohort_override=*/1);

  histogram_tester.ExpectUniqueSample(
      "IOS.DefaultStatusAPI.OutcomeType",
      DefaultStatusAPIOutcomeType::kCooldownError, 1);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.CooldownError.DaysLeft", 0);
  ExpectSuccessHistogramsToHaveNoSamples(histogram_tester);

  // Because no retry date was provided, the next check retries immediately.
  fake_system_call().SetNextResult(base::ok(true));
  monitor().RunCohortCheckIfDueForTesting(/*cohort_override=*/1);
  histogram_tester.ExpectTotalCount("IOS.DefaultStatusAPI.OutcomeType", 2);
  histogram_tester.ExpectBucketCount("IOS.DefaultStatusAPI.OutcomeType",
                                     DefaultStatusAPIOutcomeType::kSuccess, 1);
}

// Tests that `RunCohortCheckIfDueForTesting` records `kOtherError` when the
// system API returns an unknown error and allows retrying on the next check
// without advancing the cooldown timestamp.
TEST_F(DefaultBrowserAPIMonitorTest, SystemUnknownErrorDoesNotAdvanceCooldown) {
  base::subtle::ScopedTimeClockOverrides time_override(
      &DefaultBrowserAPIMonitorTest::NowOverride, nullptr, nullptr);
  SetNowFromUTCString("2025-01-15");

  base::HistogramTester histogram_tester;
  fake_system_call().SetNextResult(
      base::unexpected(DefaultBrowserAPISystemFailure{
          .error = DefaultBrowserAPISystemError::kOther}));
  monitor().RunCohortCheckIfDueForTesting(/*cohort_override=*/1);

  histogram_tester.ExpectUniqueSample("IOS.DefaultStatusAPI.OutcomeType",
                                      DefaultStatusAPIOutcomeType::kOtherError,
                                      1);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.CooldownError.DaysLeft", 0);
  ExpectSuccessHistogramsToHaveNoSamples(histogram_tester);

  // Because the unknown error did not advance the retry timestamp, a subsequent
  // check at the same timestamp immediately retries the system call.
  fake_system_call().SetNextResult(base::ok(true));
  monitor().RunCohortCheckIfDueForTesting(/*cohort_override=*/1);
  histogram_tester.ExpectTotalCount("IOS.DefaultStatusAPI.OutcomeType", 2);
  histogram_tester.ExpectBucketCount("IOS.DefaultStatusAPI.OutcomeType",
                                     DefaultStatusAPIOutcomeType::kSuccess, 1);
}

// Tests that `RunCohortCheckIfDueForTesting` records no metrics and does not
// advance the schedule when the call tracker reports the system API as
// unavailable, so the check queries again on the next opportunity.
TEST_F(DefaultBrowserAPIMonitorTest,
       SystemUnavailableDoesNotRecordOrAdvanceSchedule) {
  base::subtle::ScopedTimeClockOverrides time_override(
      &DefaultBrowserAPIMonitorTest::NowOverride, nullptr, nullptr);
  SetNowFromUTCString("2025-01-15");

  base::HistogramTester histogram_tester;
  fake_system_call().SetNextResult(
      base::unexpected(DefaultBrowserAPISystemFailure{
          .error = DefaultBrowserAPISystemError::kUnavailable}));
  monitor().RunCohortCheckIfDueForTesting(/*cohort_override=*/1);

  histogram_tester.ExpectTotalCount("IOS.DefaultStatusAPI.OutcomeType", 0);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.CooldownError.DaysLeft", 0);
  ExpectSuccessHistogramsToHaveNoSamples(histogram_tester);

  // Because the schedule was not advanced, the next check queries again.
  fake_system_call().SetNextResult(base::ok(true));
  monitor().RunCohortCheckIfDueForTesting(/*cohort_override=*/1);
  histogram_tester.ExpectUniqueSample("IOS.DefaultStatusAPI.OutcomeType",
                                      DefaultStatusAPIOutcomeType::kSuccess, 1);
}

// Tests that a first-time successful query for Cohort 1 inside its reporting
// window records `kSuccess`, `IsDefaultBrowser`, `IsDefaultBrowser.Cohort1`,
// `IsDefaultBrowser.StrictCohorts`, and heuristic assessments, without
// recording `DaysSinceLastSuccessfulCall` or `DefaultStatusRetention`.
TEST_F(DefaultBrowserAPIMonitorTest, StrictCohort1IsDefaultFirstTime) {
  base::subtle::ScopedTimeClockOverrides time_override(
      &DefaultBrowserAPIMonitorTest::NowOverride, nullptr, nullptr);
  SetNowFromUTCString("2025-01-15");

  base::HistogramTester histogram_tester;
  fake_system_call().SetNextResult(base::ok(true));
  monitor().RunCohortCheckIfDueForTesting(/*cohort_override=*/1);

  histogram_tester.ExpectUniqueSample("IOS.DefaultStatusAPI.OutcomeType",
                                      DefaultStatusAPIOutcomeType::kSuccess, 1);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.CooldownError.DaysLeft", 0);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.DaysSinceLastSuccessfulCall", 0);
  histogram_tester.ExpectUniqueSample("IOS.DefaultStatusAPI.IsDefaultBrowser",
                                      true, 1);
  histogram_tester.ExpectUniqueSample(
      "IOS.DefaultStatusAPI.IsDefaultBrowser.Cohort1", true, 1);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.IsDefaultBrowser.Cohort2", 0);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.IsDefaultBrowser.Cohort3", 0);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.IsDefaultBrowser.Cohort4", 0);
  histogram_tester.ExpectUniqueSample(
      "IOS.DefaultStatusAPI.IsDefaultBrowser.StrictCohorts", true, 1);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.DefaultStatusRetention", 0);
  histogram_tester.ExpectTotalCount("IOS.DefaultStatusAPI.HeuristicAssessment1",
                                    1);
  histogram_tester.ExpectTotalCount("IOS.DefaultStatusAPI.HeuristicAssessment3",
                                    1);
  histogram_tester.ExpectTotalCount("IOS.DefaultStatusAPI.HeuristicAssessment7",
                                    1);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.HeuristicAssessment14", 1);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.HeuristicAssessment21", 1);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.HeuristicAssessment28", 1);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.HeuristicAssessment35", 1);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.HeuristicAssessment42", 1);
}

// Tests that a client in Cohort 2 that queries outside its reporting window
// logs `IsDefaultBrowser` and `IsDefaultBrowser.Cohort2` without logging
// `IsDefaultBrowser.StrictCohorts`, and schedules its next retry for Cohort 2's
// next reporting window.
TEST_F(DefaultBrowserAPIMonitorTest, NonStrictCohort2IsNotDefaultRecurring) {
  base::subtle::ScopedTimeClockOverrides time_override(
      &DefaultBrowserAPIMonitorTest::NowOverride, nullptr, nullptr);

  // First successful query in February (Cohort 2's strict window) with
  // `IsDefault`. Next retry is scheduled for `2025-06-01`.
  SetNowFromUTCString("2025-02-03");
  fake_system_call().SetNextResult(base::ok(true));
  monitor().RunCohortCheckIfDueForTesting(/*cohort_override=*/2);

  // Client does not launch in June; next launch is 150 days later in July
  // (`2025-07-03`), which is outside Cohort 2's reporting window.
  SetNowFromUTCString("2025-07-03");
  base::HistogramTester histogram_tester;
  fake_system_call().SetNextResult(base::ok(false));
  monitor().RunCohortCheckIfDueForTesting(/*cohort_override=*/2);

  histogram_tester.ExpectUniqueSample("IOS.DefaultStatusAPI.OutcomeType",
                                      DefaultStatusAPIOutcomeType::kSuccess, 1);
  histogram_tester.ExpectUniqueSample(
      "IOS.DefaultStatusAPI.DaysSinceLastSuccessfulCall", 150, 1);
  histogram_tester.ExpectUniqueSample("IOS.DefaultStatusAPI.IsDefaultBrowser",
                                      false, 1);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.IsDefaultBrowser.Cohort1", 0);
  histogram_tester.ExpectUniqueSample(
      "IOS.DefaultStatusAPI.IsDefaultBrowser.Cohort2", false, 1);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.IsDefaultBrowser.Cohort3", 0);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.IsDefaultBrowser.Cohort4", 0);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.IsDefaultBrowser.StrictCohorts", 0);
  histogram_tester.ExpectUniqueSample(
      "IOS.DefaultStatusAPI.DefaultStatusRetention",
      DefaultStatusRetention::kBecameNonDefault, 1);

  // Next retry is scheduled for Cohort 2's October window (`2025-10-01`).
  SetNowFromUTCString("2025-09-30");
  monitor().RunCohortCheckIfDueForTesting(/*cohort_override=*/2);
  SetNowFromUTCString("2025-10-01");
  fake_system_call().SetNextResult(base::ok(false));
  monitor().RunCohortCheckIfDueForTesting(/*cohort_override=*/2);
  histogram_tester.ExpectTotalCount("IOS.DefaultStatusAPI.OutcomeType", 2);
}

// Tests Cohort 3 and Cohort 4 reporting along with all four
// `DefaultStatusRetention` transitions (`kRemainedDefault`,
// `kBecameNonDefault`, `kRemainedNonDefault`, `kBecameDefault`).
TEST_F(DefaultBrowserAPIMonitorTest,
       StrictCohorts3And4AndAllRetentionTransitions) {
  base::subtle::ScopedTimeClockOverrides time_override(
      &DefaultBrowserAPIMonitorTest::NowOverride, nullptr, nullptr);
  base::HistogramTester histogram_tester;

  // 1. Cohort 3 initial call in March (`kIsDefault`).
  SetNowFromUTCString("2025-03-15");
  fake_system_call().SetNextResult(base::ok(true));
  monitor().RunCohortCheckIfDueForTesting(/*cohort_override=*/3);
  histogram_tester.ExpectBucketCount(
      "IOS.DefaultStatusAPI.IsDefaultBrowser.Cohort3", true, 1);
  histogram_tester.ExpectBucketCount(
      "IOS.DefaultStatusAPI.IsDefaultBrowser.StrictCohorts", true, 1);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.DefaultStatusRetention", 0);

  // 2. Cohort 3 second call in July (`kIsDefault` -> `kIsDefault`:
  // `kRemainedDefault`).
  SetNowFromUTCString("2025-07-15");
  fake_system_call().SetNextResult(base::ok(true));
  monitor().RunCohortCheckIfDueForTesting(/*cohort_override=*/3);
  histogram_tester.ExpectBucketCount(
      "IOS.DefaultStatusAPI.DefaultStatusRetention",
      DefaultStatusRetention::kRemainedDefault, 1);

  // 3. Cohort 3 third call in November (`kIsDefault` -> `kIsNotDefault`:
  // `kBecameNonDefault`).
  SetNowFromUTCString("2025-11-15");
  fake_system_call().SetNextResult(base::ok(false));
  monitor().RunCohortCheckIfDueForTesting(/*cohort_override=*/3);
  histogram_tester.ExpectBucketCount(
      "IOS.DefaultStatusAPI.DefaultStatusRetention",
      DefaultStatusRetention::kBecameNonDefault, 1);

  // 4. Cohort 3 fourth call in March 2026 (`kIsNotDefault` -> `kIsNotDefault`:
  // `kRemainedNonDefault`).
  SetNowFromUTCString("2026-03-15");
  fake_system_call().SetNextResult(base::ok(false));
  monitor().RunCohortCheckIfDueForTesting(/*cohort_override=*/3);
  histogram_tester.ExpectBucketCount(
      "IOS.DefaultStatusAPI.DefaultStatusRetention",
      DefaultStatusRetention::kRemainedNonDefault, 1);

  // 5. Cohort 3 fifth call in July 2026 (`kIsNotDefault` -> `kIsDefault`:
  // `kBecameDefault`).
  SetNowFromUTCString("2026-07-15");
  fake_system_call().SetNextResult(base::ok(true));
  monitor().RunCohortCheckIfDueForTesting(/*cohort_override=*/3);
  histogram_tester.ExpectBucketCount(
      "IOS.DefaultStatusAPI.DefaultStatusRetention",
      DefaultStatusRetention::kBecameDefault, 1);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.DefaultStatusRetention", 4);

  // Verify Cohort 4 strict reporting on a separate preference store.
  TestingPrefServiceSimple cohort4_prefs;
  RegisterPrefs(cohort4_prefs);
  std::unique_ptr<DefaultBrowserAPICallTracker> cohort4_call_tracker =
      DefaultBrowserAPICallTracker::CreateForTesting(
          cohort4_prefs, AlwaysSucceedingSystemCall(/*is_default=*/false));
  DefaultBrowserAPIMonitor cohort4_monitor(cohort4_prefs,
                                           *cohort4_call_tracker);
  SetNowFromUTCString("2026-08-15");
  cohort4_monitor.RunCohortCheckIfDueForTesting(/*cohort_override=*/4);
  histogram_tester.ExpectUniqueSample(
      "IOS.DefaultStatusAPI.IsDefaultBrowser.Cohort4", false, 1);
}

// Tests that a successful query with an unrecognized stored answer records the
// default status metrics, but neither `DaysSinceLastSuccessfulCall` nor
// `DefaultStatusRetention`, as there is no valid previous answer to compare to.
TEST_F(DefaultBrowserAPIMonitorTest, UnrecognizedStoredAnswerSkipsRetention) {
  base::subtle::ScopedTimeClockOverrides time_override(
      &DefaultBrowserAPIMonitorTest::NowOverride, nullptr, nullptr);

  // First successful query in February (Cohort 2's strict window). Next retry
  // is scheduled for `2025-06-01`.
  SetNowFromUTCString("2025-02-03");
  fake_system_call().SetNextResult(base::ok(true));
  monitor().RunCohortCheckIfDueForTesting(/*cohort_override=*/2);
  pref_service_.SetInteger(kDefaultStatusAPIResultPref,
                           kUnrecognizedStoredResult);

  SetNowFromUTCString("2025-06-03");
  base::HistogramTester histogram_tester;
  fake_system_call().SetNextResult(base::ok(false));
  monitor().RunCohortCheckIfDueForTesting(/*cohort_override=*/2);

  histogram_tester.ExpectUniqueSample("IOS.DefaultStatusAPI.OutcomeType",
                                      DefaultStatusAPIOutcomeType::kSuccess, 1);
  histogram_tester.ExpectUniqueSample("IOS.DefaultStatusAPI.IsDefaultBrowser",
                                      false, 1);
  histogram_tester.ExpectUniqueSample(
      "IOS.DefaultStatusAPI.IsDefaultBrowser.Cohort2", false, 1);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.DaysSinceLastSuccessfulCall", 0);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.DefaultStatusRetention", 0);
}
