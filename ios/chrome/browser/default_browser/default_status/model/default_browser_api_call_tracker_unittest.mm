// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/default_browser/default_status/model/default_browser_api_call_tracker.h"

#import <Foundation/Foundation.h>

#import <memory>

#import "base/strings/stringprintf.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/time/time.h"
#import "base/time/time_override.h"
#import "base/types/expected.h"
#import "build/build_config.h"
#import "components/prefs/testing_pref_service.h"
#import "ios/chrome/browser/default_browser/default_status/model/default_status_types.h"
#import "ios/chrome/browser/default_browser/default_status/model/fake_default_browser_system_call.h"
#import "ios/chrome/browser/default_browser/model/utils.h"
#import "ios/chrome/browser/default_browser/model/utils_test_support.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

#if !BUILDFLAG(IS_IOS_MACCATALYST)
#import <UIKit/UIKit.h>

#import "ios/chrome/browser/default_browser/default_status/model/default_browser_api_call_tracker_testing.h"
#endif  // !BUILDFLAG(IS_IOS_MACCATALYST)

namespace {

// The Local State prefs in which `DefaultBrowserAPICallTracker` stores the last
// successful answer and the time of that call.
constexpr char kDefaultStatusAPIResultPref[] = "DefaultStatusAPIResult";
constexpr char kDefaultStatusAPILastSuccessfulCallPref[] =
    "DefaultStatusAPILastSuccessfulCall";

// The lookback windows, in days, of the heuristic assessment histograms.
constexpr int kHeuristicLookbackWindowsInDays[] = {1, 3, 7, 14, 21, 28, 35, 42};

// Verifies that none of the histograms that are only recorded on success
// (`DaysSinceLastSuccessfulCall` and the heuristic assessments) were recorded
// in `histogram_tester`.
void ExpectNoSuccessHistograms(const base::HistogramTester& histogram_tester) {
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.DaysSinceLastSuccessfulCall", 0);
  for (int days : kHeuristicLookbackWindowsInDays) {
    histogram_tester.ExpectTotalCount(
        base::StringPrintf("IOS.DefaultStatusAPI.HeuristicAssessment%d", days),
        0);
  }
}

// Test fixture for `DefaultBrowserAPICallTracker`.
class DefaultBrowserAPICallTrackerTest : public PlatformTest {
 public:
  DefaultBrowserAPICallTrackerTest() {
    now_override_ = base::Time();
    ClearDefaultBrowserPromoData();
    DefaultBrowserAPICallTracker::RegisterLocalStatePrefs(
        pref_service_.registry());
    RecreateTracker();
  }

  ~DefaultBrowserAPICallTrackerTest() override {
    ClearDefaultBrowserPromoData();
    now_override_ = base::Time();
  }

  static base::Time NowOverride() { return now_override_; }

  static void SetNowFromUTCString(const char* utc_string) {
    base::Time parsed_time;
    ASSERT_TRUE(base::Time::FromUTCString(utc_string, &parsed_time));
    now_override_ = parsed_time;
  }

 protected:
  DefaultBrowserAPICallTracker& tracker() { return *tracker_; }
  FakeDefaultBrowserSystemCall& fake_system_call() { return fake_system_call_; }

  // Replaces `tracker_` with a new call tracker on the same prefs, so that a
  // test only passes if state round-trips through `pref_service_` rather than
  // the memory of a tracker.
  void RecreateTracker() {
    tracker_ = DefaultBrowserAPICallTracker::CreateForTesting(
        pref_service_, fake_system_call_.AsCallback());
  }

  // Makes a successful call answering `is_default`, so that a previous answer
  // and its timestamp are stored. Error tests call it first, so that
  // `ExpectNoSuccessHistograms()` would catch a `DaysSinceLastSuccessfulCall`
  // sample recorded on failure. Call sites wrap it in
  // `ASSERT_NO_FATAL_FAILURE()` to stop the test if the setup call fails.
  void StoreSuccessfulAnswer(bool is_default) {
    fake_system_call().SetNextResult(base::ok(is_default));
    ASSERT_TRUE(tracker().MakeAPICall().has_value());
  }

  TestingPrefServiceSimple pref_service_;
  FakeDefaultBrowserSystemCall fake_system_call_;
  std::unique_ptr<DefaultBrowserAPICallTracker> tracker_;
  static base::Time now_override_;
};

base::Time DefaultBrowserAPICallTrackerTest::now_override_;

// Tests that a first `true` system answer returns `is_default = true` with no
// previous answer, and records `OutcomeType` and heuristic assessments without
// recording `DaysSinceLastSuccessfulCall`.
TEST_F(DefaultBrowserAPICallTrackerTest,
       MakeAPICallFirstSuccessIsDefaultHasNoPreviousAnswer) {
  base::subtle::ScopedTimeClockOverrides time_override(
      &DefaultBrowserAPICallTrackerTest::NowOverride, nullptr, nullptr);
  SetNowFromUTCString("2026-01-15");

  base::HistogramTester histogram_tester;
  fake_system_call().SetNextResult(base::ok(true));

  DefaultBrowserAPICallResult result = tracker().MakeAPICall();

  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(result->is_default);
  EXPECT_FALSE(result->previous_is_default.has_value());
  histogram_tester.ExpectUniqueSample("IOS.DefaultStatusAPI.OutcomeType",
                                      DefaultStatusAPIOutcomeType::kSuccess, 1);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.CooldownError.DaysLeft", 0);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.DaysSinceLastSuccessfulCall", 0);
  histogram_tester.ExpectUniqueSample(
      "IOS.DefaultStatusAPI.HeuristicAssessment7",
      DefaultStatusHeuristicAssessment::kFalseNegative, 1);
}

// Tests that a first `false` system answer returns `is_default = false` with no
// previous answer, and records `OutcomeType` and heuristic assessments without
// recording `DaysSinceLastSuccessfulCall`.
TEST_F(DefaultBrowserAPICallTrackerTest,
       MakeAPICallFirstSuccessNotDefaultHasNoPreviousAnswer) {
  base::subtle::ScopedTimeClockOverrides time_override(
      &DefaultBrowserAPICallTrackerTest::NowOverride, nullptr, nullptr);
  SetNowFromUTCString("2026-01-15");

  base::HistogramTester histogram_tester;
  fake_system_call().SetNextResult(base::ok(false));

  DefaultBrowserAPICallResult result = tracker().MakeAPICall();

  ASSERT_TRUE(result.has_value());
  EXPECT_FALSE(result->is_default);
  EXPECT_FALSE(result->previous_is_default.has_value());
  histogram_tester.ExpectUniqueSample("IOS.DefaultStatusAPI.OutcomeType",
                                      DefaultStatusAPIOutcomeType::kSuccess, 1);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.CooldownError.DaysLeft", 0);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.DaysSinceLastSuccessfulCall", 0);
  histogram_tester.ExpectUniqueSample(
      "IOS.DefaultStatusAPI.HeuristicAssessment7",
      DefaultStatusHeuristicAssessment::kTrueNegative, 1);
}

// Tests that subsequent successful calls, each made by a new tracker, return
// the previous stored answer and record
// `IOS.DefaultStatusAPI.DaysSinceLastSuccessfulCall` from the timestamp stored
// by the previous call.
TEST_F(DefaultBrowserAPICallTrackerTest,
       MakeAPICallReturnsPreviousAnswerAndRecordsDaysSinceLastCall) {
  base::subtle::ScopedTimeClockOverrides time_override(
      &DefaultBrowserAPICallTrackerTest::NowOverride, nullptr, nullptr);

  SetNowFromUTCString("2026-01-10");
  ASSERT_NO_FATAL_FAILURE(StoreSuccessfulAnswer(/*is_default=*/true));

  // 120 days after the first call.
  RecreateTracker();
  SetNowFromUTCString("2026-05-10");
  base::HistogramTester second_call_histograms;
  fake_system_call().SetNextResult(base::ok(false));
  DefaultBrowserAPICallResult second_result = tracker().MakeAPICall();

  ASSERT_TRUE(second_result.has_value());
  EXPECT_FALSE(second_result->is_default);
  ASSERT_TRUE(second_result->previous_is_default.has_value());
  EXPECT_TRUE(*second_result->previous_is_default);
  second_call_histograms.ExpectUniqueSample(
      "IOS.DefaultStatusAPI.DaysSinceLastSuccessfulCall", 120, 1);

  // 90 days after the second call. The interval differs from the previous one
  // so that a stale timestamp from the first call (210 days) fails the test.
  RecreateTracker();
  SetNowFromUTCString("2026-08-08");
  base::HistogramTester third_call_histograms;
  fake_system_call().SetNextResult(base::ok(true));
  DefaultBrowserAPICallResult third_result = tracker().MakeAPICall();

  ASSERT_TRUE(third_result.has_value());
  EXPECT_TRUE(third_result->is_default);
  ASSERT_TRUE(third_result->previous_is_default.has_value());
  EXPECT_FALSE(*third_result->previous_is_default);
  third_call_histograms.ExpectUniqueSample(
      "IOS.DefaultStatusAPI.DaysSinceLastSuccessfulCall", 90, 1);
}

// An integer that the call tracker does not recognize as a stored answer.
constexpr int kUnrecognizedStoredResult = 42;

// Tests that an unrecognized stored answer is treated as no previous answer,
// without recording `DaysSinceLastSuccessfulCall`, and that the new answer
// replaces it.
TEST_F(DefaultBrowserAPICallTrackerTest,
       MakeAPICallIgnoresUnrecognizedStoredAnswer) {
  base::subtle::ScopedTimeClockOverrides time_override(
      &DefaultBrowserAPICallTrackerTest::NowOverride, nullptr, nullptr);
  SetNowFromUTCString("2026-01-10");
  ASSERT_NO_FATAL_FAILURE(StoreSuccessfulAnswer(/*is_default=*/true));
  pref_service_.SetInteger(kDefaultStatusAPIResultPref,
                           kUnrecognizedStoredResult);

  RecreateTracker();
  SetNowFromUTCString("2026-02-10");
  base::HistogramTester histogram_tester;
  fake_system_call().SetNextResult(base::ok(false));
  DefaultBrowserAPICallResult result = tracker().MakeAPICall();

  ASSERT_TRUE(result.has_value());
  EXPECT_FALSE(result->is_default);
  EXPECT_FALSE(result->previous_is_default.has_value());
  histogram_tester.ExpectUniqueSample("IOS.DefaultStatusAPI.OutcomeType",
                                      DefaultStatusAPIOutcomeType::kSuccess, 1);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.DaysSinceLastSuccessfulCall", 0);

  // The next call sees the `false` answer that replaced the unrecognized value,
  // and measures elapsed days from the February call.
  RecreateTracker();
  SetNowFromUTCString("2026-03-10");
  base::HistogramTester next_call_histograms;
  fake_system_call().SetNextResult(base::ok(true));
  DefaultBrowserAPICallResult next_result = tracker().MakeAPICall();

  ASSERT_TRUE(next_result.has_value());
  ASSERT_TRUE(next_result->previous_is_default.has_value());
  EXPECT_FALSE(*next_result->previous_is_default);
  next_call_histograms.ExpectUniqueSample(
      "IOS.DefaultStatusAPI.DaysSinceLastSuccessfulCall", 28, 1);
}

// Tests that `DaysSinceLastSuccessfulCall` is not recorded when no last-call
// timestamp is stored, and is recorded in the 0 bucket when that timestamp is
// in the future (e.g. after a device clock change). `base::Histogram` also
// clamps negative samples, so the latter pins the bucket rather than the
// explicit clamp.
TEST_F(DefaultBrowserAPICallTrackerTest,
       MakeAPICallGuardsDaysSinceLastCallAgainstInvalidTimestamps) {
  base::subtle::ScopedTimeClockOverrides time_override(
      &DefaultBrowserAPICallTrackerTest::NowOverride, nullptr, nullptr);
  SetNowFromUTCString("2026-03-10");
  ASSERT_NO_FATAL_FAILURE(StoreSuccessfulAnswer(/*is_default=*/true));

  pref_service_.ClearPref(kDefaultStatusAPILastSuccessfulCallPref);
  base::HistogramTester missing_timestamp_histograms;
  fake_system_call().SetNextResult(base::ok(true));
  DefaultBrowserAPICallResult missing_timestamp_result =
      tracker().MakeAPICall();

  ASSERT_TRUE(missing_timestamp_result.has_value());
  ASSERT_TRUE(missing_timestamp_result->previous_is_default.has_value());
  EXPECT_TRUE(*missing_timestamp_result->previous_is_default);
  missing_timestamp_histograms.ExpectTotalCount(
      "IOS.DefaultStatusAPI.DaysSinceLastSuccessfulCall", 0);

  base::Time future_time;
  ASSERT_TRUE(base::Time::FromUTCString("2026-04-10", &future_time));
  pref_service_.SetTime(kDefaultStatusAPILastSuccessfulCallPref, future_time);
  base::HistogramTester future_timestamp_histograms;
  fake_system_call().SetNextResult(base::ok(true));
  ASSERT_TRUE(tracker().MakeAPICall().has_value());

  future_timestamp_histograms.ExpectUniqueSample(
      "IOS.DefaultStatusAPI.DaysSinceLastSuccessfulCall", 0, 1);
}

// Tests that every successful call records the expected
// `DefaultStatusHeuristicAssessment` across all lookback windows (`1, 3, 7, 14,
// 21, 28, 35, 42` days) as `lastHTTPURLOpenTime` ages.
TEST_F(DefaultBrowserAPICallTrackerTest,
       MakeAPICallSuccessRecordsHeuristicAssessments) {
  base::subtle::ScopedTimeClockOverrides time_override(
      &DefaultBrowserAPICallTrackerTest::NowOverride, nullptr, nullptr);
  SetNowFromUTCString("2026-05-15");

  static constexpr base::TimeDelta kTimesSinceOpen[] = {
      base::Days(1) - base::Minutes(10),
      base::Days(3) - base::Minutes(10),
      base::Days(7) - base::Minutes(10),
      base::Days(14) - base::Minutes(10),
      base::Days(21) - base::Minutes(10),
      base::Days(28) - base::Minutes(10),
      base::Days(35) - base::Minutes(10),
      base::Days(42) - base::Minutes(10),
      base::Days(45),
  };

  for (base::TimeDelta time_since_open : kTimesSinceOpen) {
    SCOPED_TRACE(base::StringPrintf("minutes_since_open=%d",
                                    time_since_open.InMinutes()));
    SetObjectIntoStorageForKey(
        kLastHTTPURLOpenTime, (base::Time::Now() - time_since_open).ToNSDate());

    // System reports Chrome IS default: expired windows are `kFalseNegative`,
    // active windows are `kTruePositive`.
    {
      base::HistogramTester histogram_tester;
      fake_system_call().SetNextResult(base::ok(true));
      ASSERT_TRUE(tracker().MakeAPICall().has_value());
      for (int window : kHeuristicLookbackWindowsInDays) {
        const bool expired = base::Days(window) <= time_since_open;
        histogram_tester.ExpectUniqueSample(
            base::StringPrintf("IOS.DefaultStatusAPI.HeuristicAssessment%d",
                               window),
            expired ? DefaultStatusHeuristicAssessment::kFalseNegative
                    : DefaultStatusHeuristicAssessment::kTruePositive,
            1);
      }
    }

    // System reports Chrome is NOT default: expired windows are
    // `kTrueNegative`, active windows are `kFalsePositive`.
    {
      base::HistogramTester histogram_tester;
      fake_system_call().SetNextResult(base::ok(false));
      ASSERT_TRUE(tracker().MakeAPICall().has_value());
      for (int window : kHeuristicLookbackWindowsInDays) {
        const bool expired = base::Days(window) <= time_since_open;
        histogram_tester.ExpectUniqueSample(
            base::StringPrintf("IOS.DefaultStatusAPI.HeuristicAssessment%d",
                               window),
            expired ? DefaultStatusHeuristicAssessment::kTrueNegative
                    : DefaultStatusHeuristicAssessment::kFalsePositive,
            1);
      }
    }
  }
}

// Tests that a rate-limit error carrying a retry date records `kCooldownError`
// and `CooldownError.DaysLeft` without overwriting a previously stored answer.
TEST_F(DefaultBrowserAPICallTrackerTest,
       MakeAPICallRateLimitedWithDatePreservesPreviousAnswer) {
  base::subtle::ScopedTimeClockOverrides time_override(
      &DefaultBrowserAPICallTrackerTest::NowOverride, nullptr, nullptr);
  SetNowFromUTCString("2026-01-10");
  ASSERT_NO_FATAL_FAILURE(StoreSuccessfulAnswer(/*is_default=*/true));

  SetNowFromUTCString("2026-02-10");
  const base::Time retry_time = base::Time::Now() + base::Days(45);
  base::HistogramTester error_histograms;
  fake_system_call().SetNextResult(
      base::unexpected(DefaultBrowserAPISystemFailure{
          .error = DefaultBrowserAPISystemError::kRateLimited,
          .retry_time = retry_time}));

  DefaultBrowserAPICallResult error_result = tracker().MakeAPICall();

  ASSERT_FALSE(error_result.has_value());
  EXPECT_EQ(DefaultBrowserAPISystemError::kRateLimited,
            error_result.error().error);
  EXPECT_EQ(retry_time, error_result.error().retry_time);
  error_histograms.ExpectUniqueSample(
      "IOS.DefaultStatusAPI.OutcomeType",
      DefaultStatusAPIOutcomeType::kCooldownError, 1);
  error_histograms.ExpectUniqueSample(
      "IOS.DefaultStatusAPI.CooldownError.DaysLeft", 45, 1);
  ExpectNoSuccessHistograms(error_histograms);

  // A later success by a new tracker still measures elapsed days from the
  // January call (90 days) and sees the January `true` answer.
  RecreateTracker();
  SetNowFromUTCString("2026-04-10");
  base::HistogramTester recovery_histograms;
  fake_system_call().SetNextResult(base::ok(false));
  DefaultBrowserAPICallResult recovery_result = tracker().MakeAPICall();

  ASSERT_TRUE(recovery_result.has_value());
  ASSERT_TRUE(recovery_result->previous_is_default.has_value());
  EXPECT_TRUE(*recovery_result->previous_is_default);
  recovery_histograms.ExpectUniqueSample(
      "IOS.DefaultStatusAPI.DaysSinceLastSuccessfulCall", 90, 1);
}

// Tests that a rate-limit error carrying a retry date in the past still records
// `IOS.DefaultStatusAPI.CooldownError.DaysLeft`, as `0` days.
TEST_F(DefaultBrowserAPICallTrackerTest,
       MakeAPICallRateLimitedWithPastDateRecordsZeroDaysLeft) {
  base::subtle::ScopedTimeClockOverrides time_override(
      &DefaultBrowserAPICallTrackerTest::NowOverride, nullptr, nullptr);
  SetNowFromUTCString("2026-01-15");
  ASSERT_NO_FATAL_FAILURE(StoreSuccessfulAnswer(/*is_default=*/true));
  const base::Time retry_time = base::Time::Now() - base::Days(3);

  base::HistogramTester histogram_tester;
  fake_system_call().SetNextResult(
      base::unexpected(DefaultBrowserAPISystemFailure{
          .error = DefaultBrowserAPISystemError::kRateLimited,
          .retry_time = retry_time}));

  DefaultBrowserAPICallResult result = tracker().MakeAPICall();

  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(retry_time, result.error().retry_time);
  histogram_tester.ExpectUniqueSample(
      "IOS.DefaultStatusAPI.OutcomeType",
      DefaultStatusAPIOutcomeType::kCooldownError, 1);
  histogram_tester.ExpectUniqueSample(
      "IOS.DefaultStatusAPI.CooldownError.DaysLeft", 0, 1);
  ExpectNoSuccessHistograms(histogram_tester);
}

// Tests that a rate-limit error without a retry date records `kCooldownError`
// without emitting `IOS.DefaultStatusAPI.CooldownError.DaysLeft` or success
// histograms.
TEST_F(DefaultBrowserAPICallTrackerTest,
       MakeAPICallRateLimitedWithoutDateRecordsCooldownOnly) {
  ASSERT_NO_FATAL_FAILURE(StoreSuccessfulAnswer(/*is_default=*/true));

  base::HistogramTester histogram_tester;
  fake_system_call().SetNextResult(
      base::unexpected(DefaultBrowserAPISystemFailure{
          .error = DefaultBrowserAPISystemError::kRateLimited}));

  DefaultBrowserAPICallResult result = tracker().MakeAPICall();

  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(DefaultBrowserAPISystemError::kRateLimited, result.error().error);
  EXPECT_TRUE(result.error().retry_time.is_null());
  histogram_tester.ExpectUniqueSample(
      "IOS.DefaultStatusAPI.OutcomeType",
      DefaultStatusAPIOutcomeType::kCooldownError, 1);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.CooldownError.DaysLeft", 0);
  ExpectNoSuccessHistograms(histogram_tester);
}

// Tests that an error other than the rate limit records `kOtherError` without
// emitting `CooldownError.DaysLeft` or success histograms.
TEST_F(DefaultBrowserAPICallTrackerTest,
       MakeAPICallOtherErrorRecordsOtherOutcome) {
  ASSERT_NO_FATAL_FAILURE(StoreSuccessfulAnswer(/*is_default=*/true));

  base::HistogramTester histogram_tester;
  fake_system_call().SetNextResult(
      base::unexpected(DefaultBrowserAPISystemFailure{
          .error = DefaultBrowserAPISystemError::kOther}));

  DefaultBrowserAPICallResult result = tracker().MakeAPICall();

  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(DefaultBrowserAPISystemError::kOther, result.error().error);
  histogram_tester.ExpectUniqueSample("IOS.DefaultStatusAPI.OutcomeType",
                                      DefaultStatusAPIOutcomeType::kOtherError,
                                      1);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.CooldownError.DaysLeft", 0);
  ExpectNoSuccessHistograms(histogram_tester);
}

// Tests that an unavailable system API is forwarded as `kUnavailable` without
// recording any call-level metric, since no call was actually made.
TEST_F(DefaultBrowserAPICallTrackerTest, MakeAPICallUnavailableRecordsNothing) {
  ASSERT_NO_FATAL_FAILURE(StoreSuccessfulAnswer(/*is_default=*/true));

  base::HistogramTester histogram_tester;
  fake_system_call().SetNextResult(
      base::unexpected(DefaultBrowserAPISystemFailure{
          .error = DefaultBrowserAPISystemError::kUnavailable}));

  DefaultBrowserAPICallResult result = tracker().MakeAPICall();

  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(DefaultBrowserAPISystemError::kUnavailable, result.error().error);
  histogram_tester.ExpectTotalCount("IOS.DefaultStatusAPI.OutcomeType", 0);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.CooldownError.DaysLeft", 0);
  ExpectNoSuccessHistograms(histogram_tester);
}

#if !BUILDFLAG(IS_IOS_MACCATALYST)

// An arbitrary error code that is not the rate-limit code.
constexpr NSInteger kOtherErrorCode = 123456;

// A status value that the system API does not define.
constexpr NSInteger kUnknownStatusValue = 9999;

// A value of the wrong type for the retry date of the rate-limit error.
NSString* const kInvalidRetryDate = @"not_a_date";

// Returns the error the system reports when it is queried too recently,
// carrying `user_info`.
NSError* RateLimitError(NSDictionary<NSErrorUserInfoKey, id>* user_info)
    API_AVAILABLE(ios(18.2)) {
  return [NSError errorWithDomain:UIApplicationCategoryDefaultErrorDomain
                             code:UIApplicationCategoryDefaultErrorRateLimited
                         userInfo:user_info];
}

// Tests that `UIApplicationCategoryDefaultStatusIsDefault` converts to `true`.
TEST_F(DefaultBrowserAPICallTrackerTest, IsDefaultStatusConvertsToTrue)
API_AVAILABLE(ios(18.2)) {
  if (!@available(iOS 18.2, *)) {
    return;
  }

  DefaultBrowserAPISystemResult result = ConvertSystemAPIOutcomeForTesting(
      UIApplicationCategoryDefaultStatusIsDefault, /*error=*/nil);

  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(result.value());
}

// Tests that `UIApplicationCategoryDefaultStatusNotDefault` converts to
// `false`.
TEST_F(DefaultBrowserAPICallTrackerTest, NotDefaultStatusConvertsToFalse)
API_AVAILABLE(ios(18.2)) {
  if (!@available(iOS 18.2, *)) {
    return;
  }

  DefaultBrowserAPISystemResult result = ConvertSystemAPIOutcomeForTesting(
      UIApplicationCategoryDefaultStatusNotDefault, /*error=*/nil);

  ASSERT_TRUE(result.has_value());
  EXPECT_FALSE(result.value());
}

// Tests that a rate-limit error converts to `kRateLimited` and preserves the
// retry date provided by the system.
TEST_F(DefaultBrowserAPICallTrackerTest, RateLimitErrorConvertsToRetryTime)
API_AVAILABLE(ios(18.2)) {
  if (!@available(iOS 18.2, *)) {
    return;
  }

  base::Time retry_time;
  ASSERT_TRUE(base::Time::FromUTCString("2026-05-01 12:00:00", &retry_time));
  NSError* error = RateLimitError(@{
    UIApplicationCategoryDefaultRetryAvailabilityDateErrorKey :
        retry_time.ToNSDate()
  });

  DefaultBrowserAPISystemResult result = ConvertSystemAPIOutcomeForTesting(
      UIApplicationCategoryDefaultStatusUnavailable, error);

  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(DefaultBrowserAPISystemError::kRateLimited, result.error().error);
  EXPECT_EQ(retry_time, result.error().retry_time);
}

// Tests that a rate-limit error without a retry date converts to `kRateLimited`
// with a null `retry_time`.
TEST_F(DefaultBrowserAPICallTrackerTest,
       RateLimitErrorWithoutDateHasNullRetryTime)
API_AVAILABLE(ios(18.2)) {
  if (!@available(iOS 18.2, *)) {
    return;
  }

  DefaultBrowserAPISystemResult result = ConvertSystemAPIOutcomeForTesting(
      UIApplicationCategoryDefaultStatusUnavailable, RateLimitError(nil));

  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(DefaultBrowserAPISystemError::kRateLimited, result.error().error);
  EXPECT_TRUE(result.error().retry_time.is_null());
}

// Tests that a rate-limit error carrying a non-`NSDate` retry value converts to
// `kRateLimited` with a null `retry_time`.
TEST_F(DefaultBrowserAPICallTrackerTest,
       RateLimitErrorWithInvalidDateHasNullRetryTime)
API_AVAILABLE(ios(18.2)) {
  if (!@available(iOS 18.2, *)) {
    return;
  }

  NSError* error = RateLimitError(@{
    UIApplicationCategoryDefaultRetryAvailabilityDateErrorKey :
        kInvalidRetryDate
  });

  DefaultBrowserAPISystemResult result = ConvertSystemAPIOutcomeForTesting(
      UIApplicationCategoryDefaultStatusUnavailable, error);

  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(DefaultBrowserAPISystemError::kRateLimited, result.error().error);
  EXPECT_TRUE(result.error().retry_time.is_null());
}

// Tests that an error other than the rate limit converts to `kOther`.
TEST_F(DefaultBrowserAPICallTrackerTest, OtherErrorConvertsToOtherError)
API_AVAILABLE(ios(18.2)) {
  if (!@available(iOS 18.2, *)) {
    return;
  }

  NSError* error =
      [NSError errorWithDomain:UIApplicationCategoryDefaultErrorDomain
                          code:kOtherErrorCode
                      userInfo:nil];

  DefaultBrowserAPISystemResult result = ConvertSystemAPIOutcomeForTesting(
      UIApplicationCategoryDefaultStatusUnavailable, error);

  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(DefaultBrowserAPISystemError::kOther, result.error().error);
  EXPECT_TRUE(result.error().retry_time.is_null());
}

// Tests that the rate-limit code in a different error domain is treated as
// `kOther` rather than `kRateLimited`.
TEST_F(DefaultBrowserAPICallTrackerTest, RateLimitCodeInOtherDomainIsOtherError)
API_AVAILABLE(ios(18.2)) {
  if (!@available(iOS 18.2, *)) {
    return;
  }

  NSError* error =
      [NSError errorWithDomain:NSCocoaErrorDomain
                          code:UIApplicationCategoryDefaultErrorRateLimited
                      userInfo:nil];

  DefaultBrowserAPISystemResult result = ConvertSystemAPIOutcomeForTesting(
      UIApplicationCategoryDefaultStatusUnavailable, error);

  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(DefaultBrowserAPISystemError::kOther, result.error().error);
}

// Tests that a definite status converts to an answer even if an `NSError`
// accompanies it.
TEST_F(DefaultBrowserAPICallTrackerTest, DefiniteStatusTakesPrecedenceOverError)
API_AVAILABLE(ios(18.2)) {
  if (!@available(iOS 18.2, *)) {
    return;
  }

  DefaultBrowserAPISystemResult is_default_result =
      ConvertSystemAPIOutcomeForTesting(
          UIApplicationCategoryDefaultStatusIsDefault, RateLimitError(nil));

  ASSERT_TRUE(is_default_result.has_value());
  EXPECT_TRUE(is_default_result.value());

  DefaultBrowserAPISystemResult not_default_result =
      ConvertSystemAPIOutcomeForTesting(
          UIApplicationCategoryDefaultStatusNotDefault, RateLimitError(nil));

  ASSERT_TRUE(not_default_result.has_value());
  EXPECT_FALSE(not_default_result.value());
}

// Tests that `UIApplicationCategoryDefaultStatusUnavailable` without an error
// converts to `kOther`.
TEST_F(DefaultBrowserAPICallTrackerTest,
       UnavailableStatusWithoutErrorIsOtherError)
API_AVAILABLE(ios(18.2)) {
  if (!@available(iOS 18.2, *)) {
    return;
  }

  DefaultBrowserAPISystemResult result = ConvertSystemAPIOutcomeForTesting(
      UIApplicationCategoryDefaultStatusUnavailable, /*error=*/nil);

  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(DefaultBrowserAPISystemError::kOther, result.error().error);
}

// Tests that an unrecognized status value without an error converts to
// `kOther`.
TEST_F(DefaultBrowserAPICallTrackerTest, UnknownStatusWithoutErrorIsOtherError)
API_AVAILABLE(ios(18.2)) {
  if (!@available(iOS 18.2, *)) {
    return;
  }

  DefaultBrowserAPISystemResult result = ConvertSystemAPIOutcomeForTesting(
      static_cast<UIApplicationCategoryDefaultStatus>(kUnknownStatusValue),
      /*error=*/nil);

  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(DefaultBrowserAPISystemError::kOther, result.error().error);
}

#endif  // !BUILDFLAG(IS_IOS_MACCATALYST)

// Tests that `IsSystemAPIAvailable()` matches the platform and OS version
// requirement (iOS 18.4+, never Mac Catalyst), and that `CreateIfAvailable()`
// returns a tracker only when the system API is available.
TEST_F(DefaultBrowserAPICallTrackerTest, AvailabilityMatchesOSVersion) {
#if BUILDFLAG(IS_IOS_MACCATALYST)
  const bool expected_available = false;
#else
  NSOperatingSystemVersion version =
      NSProcessInfo.processInfo.operatingSystemVersion;
  const bool expected_available =
      version.majorVersion > 18 ||
      (version.majorVersion == 18 && version.minorVersion >= 4);
#endif  // BUILDFLAG(IS_IOS_MACCATALYST)
  EXPECT_EQ(expected_available,
            DefaultBrowserAPICallTracker::IsSystemAPIAvailable());
  EXPECT_EQ(expected_available, DefaultBrowserAPICallTracker::CreateIfAvailable(
                                    pref_service_) != nullptr);
}

}  // namespace
