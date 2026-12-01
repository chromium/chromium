// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/default_browser/default_status/model/default_browser_api_call_tracker.h"

#import <UIKit/UIKit.h>

#import <algorithm>
#import <utility>

#import "base/apple/foundation_util.h"
#import "base/check.h"
#import "base/check_is_test.h"
#import "base/functional/bind.h"
#import "base/memory/ptr_util.h"
#import "base/metrics/histogram_functions.h"
#import "base/strings/stringprintf.h"
#import "base/time/time.h"
#import "ios/chrome/browser/default_browser/default_status/model/default_browser_api_call_tracker_testing.h"
#import "ios/chrome/browser/default_browser/default_status/model/default_status_types.h"
#import "ios/chrome/browser/default_browser/model/utils.h"

namespace {

// Converts UIKit's `(status, error)` response into a
// `DefaultBrowserAPISystemResult`.
DefaultBrowserAPISystemResult ConvertSystemAPIOutcome(
    UIApplicationCategoryDefaultStatus status,
    NSError* error) API_AVAILABLE(ios(18.2)) {
  switch (status) {
    case UIApplicationCategoryDefaultStatusIsDefault:
      return base::ok(true);
    case UIApplicationCategoryDefaultStatusNotDefault:
      return base::ok(false);
    case UIApplicationCategoryDefaultStatusUnavailable:
      break;
  }

  if (!error) {
    return base::unexpected(DefaultBrowserAPISystemFailure{
        .error = DefaultBrowserAPISystemError::kOther});
  }

  const bool is_rate_limited =
      [error.domain isEqualToString:UIApplicationCategoryDefaultErrorDomain] &&
      error.code == UIApplicationCategoryDefaultErrorRateLimited;
  if (!is_rate_limited) {
    return base::unexpected(DefaultBrowserAPISystemFailure{
        .error = DefaultBrowserAPISystemError::kOther});
  }

  DefaultBrowserAPISystemFailure failure{
      .error = DefaultBrowserAPISystemError::kRateLimited};
  NSDate* retry_date = base::apple::ObjCCast<NSDate>(
      error
          .userInfo[UIApplicationCategoryDefaultRetryAvailabilityDateErrorKey]);
  if (retry_date) {
    failure.retry_time = base::Time::FromNSDate(retry_date);
  }
  return base::unexpected(failure);
}

// Queries `UIApplication` for whether Chrome is the default browser, returning
// `kUnavailable` where `DefaultBrowserAPICallTracker::IsSystemAPIAvailable()`
// is false.
DefaultBrowserAPISystemResult QueryDefaultBrowserSystemAPI() {
  // Matches the iOS 18.4 availability gate in `IsSystemAPIAvailable()`.
  if (@available(iOS 18.4, *)) {
    NSError* error = nil;
    UIApplicationCategoryDefaultStatus status =
        [[UIApplication sharedApplication]
            defaultStatusForCategory:UIApplicationCategoryWebBrowser
                               error:&error];
    return ConvertSystemAPIOutcome(status, error);
  }
  return base::unexpected(DefaultBrowserAPISystemFailure{
      .error = DefaultBrowserAPISystemError::kUnavailable});
}

// Compares the system default status and the heuristic default status.
DefaultStatusHeuristicAssessment AssessHeuristic(bool system_is_default,
                                                 bool heuristic_is_default) {
  if (heuristic_is_default) {
    return system_is_default ? DefaultStatusHeuristicAssessment::kTruePositive
                             : DefaultStatusHeuristicAssessment::kFalsePositive;
  }
  return system_is_default ? DefaultStatusHeuristicAssessment::kFalseNegative
                           : DefaultStatusHeuristicAssessment::kTrueNegative;
}

// Records the number of days left in the system call cooldown period.
void RecordCooldownErrorDaysLeft(int days_left) {
  base::UmaHistogramCounts1000("IOS.DefaultStatusAPI.CooldownError.DaysLeft",
                               days_left);
}

// Records the outcome type (error or success) of the default status API call.
void RecordDefaultStatusAPIOutcomeType(
    DefaultStatusAPIOutcomeType outcome_type) {
  base::UmaHistogramEnumeration("IOS.DefaultStatusAPI.OutcomeType",
                                outcome_type);
}

// Records the difference between `is_default_in_system_api` and Chrome's
// heuristics across lookback windows.
void RecordHeuristicAssessments(bool is_default_in_system_api) {
  static constexpr int kLookbackWindowsInDays[] = {1, 3, 7, 14, 21, 28, 35, 42};
  for (int days : kLookbackWindowsInDays) {
    DefaultStatusHeuristicAssessment assessment = AssessHeuristic(
        is_default_in_system_api, IsChromeLikelyDefaultBrowserXDays(days));
    base::UmaHistogramEnumeration(
        base::StringPrintf("IOS.DefaultStatusAPI.HeuristicAssessment%d", days),
        assessment);
  }
}

}  // namespace

// static
std::unique_ptr<DefaultBrowserAPICallTracker>
DefaultBrowserAPICallTracker::CreateIfAvailable() {
  if (!IsSystemAPIAvailable()) {
    return nullptr;
  }
  // `base::WrapUnique` is needed because the constructor is private.
  return base::WrapUnique(new DefaultBrowserAPICallTracker(
      base::BindRepeating(&QueryDefaultBrowserSystemAPI)));
}

// static
std::unique_ptr<DefaultBrowserAPICallTracker>
DefaultBrowserAPICallTracker::CreateForTesting(
    DefaultBrowserAPISystemCall system_call) {
  CHECK_IS_TEST();
  // `base::WrapUnique` is needed because the constructor is private.
  return base::WrapUnique(
      new DefaultBrowserAPICallTracker(std::move(system_call)));
}

DefaultBrowserAPICallTracker::DefaultBrowserAPICallTracker(
    DefaultBrowserAPISystemCall system_call)
    : system_call_(std::move(system_call)) {
  CHECK(system_call_);
}

DefaultBrowserAPICallTracker::~DefaultBrowserAPICallTracker() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

// static
bool DefaultBrowserAPICallTracker::IsSystemAPIAvailable() {
  // Although UIKit introduced `-[UIApplication
  // defaultStatusForCategory:error:]` in iOS 18.2, Chrome intentionally
  // restricts queries to iOS 18.4 and later (excluding iOS 18.2 and iOS 18.3)
  // to match established telemetry.
  if (@available(iOS 18.4, *)) {
    return true;
  }
  return false;
}

DefaultBrowserAPISystemResult DefaultBrowserAPICallTracker::MakeAPICall() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DefaultBrowserAPISystemResult result = system_call_.Run();
  if (!result.has_value()) {
    const DefaultBrowserAPISystemFailure& failure = result.error();
    switch (failure.error) {
      case DefaultBrowserAPISystemError::kUnavailable:
        // No call was made to the system API, so no call-level metric is
        // recorded.
        break;
      case DefaultBrowserAPISystemError::kRateLimited:
        RecordDefaultStatusAPIOutcomeType(
            DefaultStatusAPIOutcomeType::kCooldownError);
        if (!failure.retry_time.is_null()) {
          // Clamped in case the system reports a retry date in the past (e.g.
          // after a device clock change).
          RecordCooldownErrorDaysLeft(
              std::max(0, (failure.retry_time - base::Time::Now()).InDays()));
        }
        break;
      case DefaultBrowserAPISystemError::kOther:
        RecordDefaultStatusAPIOutcomeType(
            DefaultStatusAPIOutcomeType::kOtherError);
        break;
    }
    return result;
  }

  RecordDefaultStatusAPIOutcomeType(DefaultStatusAPIOutcomeType::kSuccess);
  RecordHeuristicAssessments(result.value());
  return result;
}

DefaultBrowserAPISystemResult ConvertSystemAPIOutcomeForTesting(
    UIApplicationCategoryDefaultStatus status,
    NSError* error) {
  CHECK_IS_TEST();
  return ConvertSystemAPIOutcome(status, error);
}
