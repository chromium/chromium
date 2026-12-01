// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/default_browser/default_status/model/default_browser_api_call_tracker.h"

#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>

#import <memory>
#import <utility>

#import "base/functional/bind.h"
#import "base/strings/stringprintf.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/time/time.h"
#import "base/time/time_override.h"
#import "base/types/expected.h"
#import "ios/chrome/browser/default_browser/default_status/model/default_browser_api_call_tracker_testing.h"
#import "ios/chrome/browser/default_browser/default_status/model/default_status_types.h"
#import "ios/chrome/browser/default_browser/model/utils.h"
#import "ios/chrome/browser/default_browser/model/utils_test_support.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {

// The lookback windows, in days, of the heuristic assessment histograms.
constexpr int kHeuristicLookbackWindowsInDays[] = {1, 3, 7, 14, 21, 28, 35, 42};

// Returns a call tracker whose system API query always returns `result`.
std::unique_ptr<DefaultBrowserAPICallTracker> CreateTrackerReturning(
    DefaultBrowserAPISystemResult result) {
  return DefaultBrowserAPICallTracker::CreateForTesting(base::BindRepeating(
      [](DefaultBrowserAPISystemResult value) { return value; },
      std::move(result)));
}

// Verifies that no heuristic assessment was recorded in `histogram_tester`.
void ExpectNoHeuristicAssessments(
    const base::HistogramTester& histogram_tester) {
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

 private:
  static base::Time now_override_;
};

base::Time DefaultBrowserAPICallTrackerTest::now_override_;

// Tests that a `true` system answer returns `true` and records `kSuccess`.
TEST_F(DefaultBrowserAPICallTrackerTest,
       MakeAPICallSuccessIsDefaultRecordsSuccessOutcome) {
  base::HistogramTester histogram_tester;
  std::unique_ptr<DefaultBrowserAPICallTracker> tracker =
      CreateTrackerReturning(base::ok(true));

  DefaultBrowserAPISystemResult result = tracker->MakeAPICall();

  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(result.value());
  histogram_tester.ExpectUniqueSample("IOS.DefaultStatusAPI.OutcomeType",
                                      DefaultStatusAPIOutcomeType::kSuccess, 1);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.CooldownError.DaysLeft", 0);
}

// Tests that a `false` system answer returns `false` and records `kSuccess`.
TEST_F(DefaultBrowserAPICallTrackerTest,
       MakeAPICallSuccessNotDefaultRecordsSuccessOutcome) {
  base::HistogramTester histogram_tester;
  std::unique_ptr<DefaultBrowserAPICallTracker> tracker =
      CreateTrackerReturning(base::ok(false));

  DefaultBrowserAPISystemResult result = tracker->MakeAPICall();

  ASSERT_TRUE(result.has_value());
  EXPECT_FALSE(result.value());
  histogram_tester.ExpectUniqueSample("IOS.DefaultStatusAPI.OutcomeType",
                                      DefaultStatusAPIOutcomeType::kSuccess, 1);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.CooldownError.DaysLeft", 0);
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
      ASSERT_TRUE(
          CreateTrackerReturning(base::ok(true))->MakeAPICall().has_value());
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
      ASSERT_TRUE(
          CreateTrackerReturning(base::ok(false))->MakeAPICall().has_value());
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
// and `IOS.DefaultStatusAPI.CooldownError.DaysLeft`, and forwards `retry_time`.
TEST_F(DefaultBrowserAPICallTrackerTest,
       MakeAPICallRateLimitedWithDateRecordsCooldownAndDaysLeft) {
  base::subtle::ScopedTimeClockOverrides time_override(
      &DefaultBrowserAPICallTrackerTest::NowOverride, nullptr, nullptr);
  SetNowFromUTCString("2026-01-15");
  const base::Time retry_time = base::Time::Now() + base::Days(45);

  base::HistogramTester histogram_tester;
  std::unique_ptr<DefaultBrowserAPICallTracker> tracker =
      CreateTrackerReturning(base::unexpected(DefaultBrowserAPISystemFailure{
          .error = DefaultBrowserAPISystemError::kRateLimited,
          .retry_time = retry_time}));

  DefaultBrowserAPISystemResult result = tracker->MakeAPICall();

  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(DefaultBrowserAPISystemError::kRateLimited, result.error().error);
  EXPECT_EQ(retry_time, result.error().retry_time);
  histogram_tester.ExpectUniqueSample(
      "IOS.DefaultStatusAPI.OutcomeType",
      DefaultStatusAPIOutcomeType::kCooldownError, 1);
  histogram_tester.ExpectUniqueSample(
      "IOS.DefaultStatusAPI.CooldownError.DaysLeft", 45, 1);
  ExpectNoHeuristicAssessments(histogram_tester);
}

// Tests that a rate-limit error carrying a retry date in the past still records
// `IOS.DefaultStatusAPI.CooldownError.DaysLeft`, as `0` days.
TEST_F(DefaultBrowserAPICallTrackerTest,
       MakeAPICallRateLimitedWithPastDateRecordsZeroDaysLeft) {
  base::subtle::ScopedTimeClockOverrides time_override(
      &DefaultBrowserAPICallTrackerTest::NowOverride, nullptr, nullptr);
  SetNowFromUTCString("2026-01-15");
  const base::Time retry_time = base::Time::Now() - base::Days(3);

  base::HistogramTester histogram_tester;
  std::unique_ptr<DefaultBrowserAPICallTracker> tracker =
      CreateTrackerReturning(base::unexpected(DefaultBrowserAPISystemFailure{
          .error = DefaultBrowserAPISystemError::kRateLimited,
          .retry_time = retry_time}));

  DefaultBrowserAPISystemResult result = tracker->MakeAPICall();

  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(retry_time, result.error().retry_time);
  histogram_tester.ExpectUniqueSample(
      "IOS.DefaultStatusAPI.OutcomeType",
      DefaultStatusAPIOutcomeType::kCooldownError, 1);
  histogram_tester.ExpectUniqueSample(
      "IOS.DefaultStatusAPI.CooldownError.DaysLeft", 0, 1);
  ExpectNoHeuristicAssessments(histogram_tester);
}

// Tests that a rate-limit error without a retry date records `kCooldownError`
// without emitting `IOS.DefaultStatusAPI.CooldownError.DaysLeft`.
TEST_F(DefaultBrowserAPICallTrackerTest,
       MakeAPICallRateLimitedWithoutDateRecordsCooldownOnly) {
  base::HistogramTester histogram_tester;
  std::unique_ptr<DefaultBrowserAPICallTracker> tracker =
      CreateTrackerReturning(base::unexpected(DefaultBrowserAPISystemFailure{
          .error = DefaultBrowserAPISystemError::kRateLimited}));

  DefaultBrowserAPISystemResult result = tracker->MakeAPICall();

  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(DefaultBrowserAPISystemError::kRateLimited, result.error().error);
  EXPECT_TRUE(result.error().retry_time.is_null());
  histogram_tester.ExpectUniqueSample(
      "IOS.DefaultStatusAPI.OutcomeType",
      DefaultStatusAPIOutcomeType::kCooldownError, 1);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.CooldownError.DaysLeft", 0);
  ExpectNoHeuristicAssessments(histogram_tester);
}

// Tests that an error other than the rate limit records `kOtherError` without
// emitting `IOS.DefaultStatusAPI.CooldownError.DaysLeft`.
TEST_F(DefaultBrowserAPICallTrackerTest,
       MakeAPICallOtherErrorRecordsOtherOutcome) {
  base::HistogramTester histogram_tester;
  std::unique_ptr<DefaultBrowserAPICallTracker> tracker =
      CreateTrackerReturning(base::unexpected(DefaultBrowserAPISystemFailure{
          .error = DefaultBrowserAPISystemError::kOther}));

  DefaultBrowserAPISystemResult result = tracker->MakeAPICall();

  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(DefaultBrowserAPISystemError::kOther, result.error().error);
  histogram_tester.ExpectUniqueSample("IOS.DefaultStatusAPI.OutcomeType",
                                      DefaultStatusAPIOutcomeType::kOtherError,
                                      1);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.CooldownError.DaysLeft", 0);
  ExpectNoHeuristicAssessments(histogram_tester);
}

// Tests that an unavailable system API is forwarded as `kUnavailable` without
// recording any call-level metric, since no call was actually made.
TEST_F(DefaultBrowserAPICallTrackerTest, MakeAPICallUnavailableRecordsNothing) {
  base::HistogramTester histogram_tester;
  std::unique_ptr<DefaultBrowserAPICallTracker> tracker =
      CreateTrackerReturning(base::unexpected(DefaultBrowserAPISystemFailure{
          .error = DefaultBrowserAPISystemError::kUnavailable}));

  DefaultBrowserAPISystemResult result = tracker->MakeAPICall();

  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(DefaultBrowserAPISystemError::kUnavailable, result.error().error);
  histogram_tester.ExpectTotalCount("IOS.DefaultStatusAPI.OutcomeType", 0);
  histogram_tester.ExpectTotalCount(
      "IOS.DefaultStatusAPI.CooldownError.DaysLeft", 0);
  ExpectNoHeuristicAssessments(histogram_tester);
}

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

// Tests that `IsSystemAPIAvailable()` matches the OS version requirement
// (iOS 18.4+), and that `CreateIfAvailable()` returns a tracker only when the
// system API is available.
TEST_F(DefaultBrowserAPICallTrackerTest, AvailabilityMatchesOSVersion) {
  NSOperatingSystemVersion version =
      NSProcessInfo.processInfo.operatingSystemVersion;
  const bool expected_available =
      version.majorVersion > 18 ||
      (version.majorVersion == 18 && version.minorVersion >= 4);
  EXPECT_EQ(expected_available,
            DefaultBrowserAPICallTracker::IsSystemAPIAvailable());
  EXPECT_EQ(expected_available,
            DefaultBrowserAPICallTracker::CreateIfAvailable() != nullptr);
}

}  // namespace
