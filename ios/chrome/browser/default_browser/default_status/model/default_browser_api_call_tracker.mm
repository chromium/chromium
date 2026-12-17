// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/default_browser/default_status/model/default_browser_api_call_tracker.h"

#import <algorithm>
#import <optional>
#import <utility>

#import "base/check.h"
#import "base/check_is_test.h"
#import "base/functional/bind.h"
#import "base/memory/ptr_util.h"
#import "base/metrics/histogram_functions.h"
#import "base/strings/stringprintf.h"
#import "base/time/time.h"
#import "build/build_config.h"
#import "components/prefs/pref_registry_simple.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/default_browser/default_status/model/default_status_types.h"
#import "ios/chrome/browser/default_browser/model/utils.h"

#if !BUILDFLAG(IS_IOS_MACCATALYST)
#import <UIKit/UIKit.h>

#import "base/apple/foundation_util.h"
#import "ios/chrome/browser/default_browser/default_status/model/default_browser_api_call_tracker_testing.h"
#endif  // !BUILDFLAG(IS_IOS_MACCATALYST)

namespace {

// Stored integer values for `kDefaultStatusAPIResult`, with `kUnknown`
// indicating that no successful call has been recorded yet. Persisted in Local
// State; entries must not be renumbered or reused.
enum class DefaultStatusAPIResult {
  kUnknown = 0,
  kIsDefault = 1,
  kIsNotDefault = 2,
};

// The timestamp of the last successful call to the default status API. A
// successful call is one that does not yield an error, regardless of the
// default status result.
constexpr char kDefaultStatusAPILastSuccessfulCall[] =
    "DefaultStatusAPILastSuccessfulCall";

// The result of the last successful default status API call. The value is of
// type `DefaultStatusAPIResult` and defaults to
// `DefaultStatusAPIResult::kUnknown`.
constexpr char kDefaultStatusAPIResult[] = "DefaultStatusAPIResult";

#if !BUILDFLAG(IS_IOS_MACCATALYST)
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
#endif  // !BUILDFLAG(IS_IOS_MACCATALYST)

// Queries `UIApplication` for whether Chrome is the default browser, returning
// `kUnavailable` where `DefaultBrowserAPICallTracker::IsSystemAPIAvailable()`
// is false.
DefaultBrowserAPISystemResult QueryDefaultBrowserSystemAPI() {
#if !BUILDFLAG(IS_IOS_MACCATALYST)
  // Matches the iOS 18.4 availability gate in `IsSystemAPIAvailable()`.
  if (@available(iOS 18.4, *)) {
    NSError* error = nil;
    UIApplicationCategoryDefaultStatus status =
        [[UIApplication sharedApplication]
            defaultStatusForCategory:UIApplicationCategoryWebBrowser
                               error:&error];
    return ConvertSystemAPIOutcome(status, error);
  }
#endif  // !BUILDFLAG(IS_IOS_MACCATALYST)
  return base::unexpected(DefaultBrowserAPISystemFailure{
      .error = DefaultBrowserAPISystemError::kUnavailable});
}

// Converts the integer stored in `kDefaultStatusAPIResult` into a boolean
// answer, or `std::nullopt` if no valid answer has been stored.
std::optional<bool> StoredIsDefaultFromPrefValue(int raw_value) {
  if (raw_value == static_cast<int>(DefaultStatusAPIResult::kIsDefault)) {
    return true;
  }
  if (raw_value == static_cast<int>(DefaultStatusAPIResult::kIsNotDefault)) {
    return false;
  }
  return std::nullopt;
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

// Records how many days have passed since the last successful default status
// API call.
void RecordDaysSinceLastSuccessfulCall(int days) {
  base::UmaHistogramCounts1000(
      "IOS.DefaultStatusAPI.DaysSinceLastSuccessfulCall", days);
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
DefaultBrowserAPICallTracker::CreateIfAvailable(PrefService& local_state) {
  if (!IsSystemAPIAvailable()) {
    return nullptr;
  }
  // `base::WrapUnique` is needed because the constructor is private.
  return base::WrapUnique(new DefaultBrowserAPICallTracker(
      local_state, base::BindRepeating(&QueryDefaultBrowserSystemAPI)));
}

// static
std::unique_ptr<DefaultBrowserAPICallTracker>
DefaultBrowserAPICallTracker::CreateForTesting(
    PrefService& local_state,
    DefaultBrowserAPISystemCall system_call) {
  CHECK_IS_TEST();
  // `base::WrapUnique` is needed because the constructor is private.
  return base::WrapUnique(
      new DefaultBrowserAPICallTracker(local_state, std::move(system_call)));
}

DefaultBrowserAPICallTracker::DefaultBrowserAPICallTracker(
    PrefService& local_state,
    DefaultBrowserAPISystemCall system_call)
    : local_state_(local_state), system_call_(std::move(system_call)) {
  CHECK(system_call_);
}

DefaultBrowserAPICallTracker::~DefaultBrowserAPICallTracker() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

// static
bool DefaultBrowserAPICallTracker::IsSystemAPIAvailable() {
#if BUILDFLAG(IS_IOS_MACCATALYST)
  // `UIApplicationCategoryDefaultStatus` is unavailable on Mac Catalyst.
  return false;
#else
  // Although UIKit introduced `-[UIApplication
  // defaultStatusForCategory:error:]` in iOS 18.2, Chrome intentionally
  // restricts queries to iOS 18.4 and later (excluding iOS 18.2 and iOS 18.3)
  // to match established telemetry.
  if (@available(iOS 18.4, *)) {
    return true;
  }
  return false;
#endif  // BUILDFLAG(IS_IOS_MACCATALYST)
}

// static
void DefaultBrowserAPICallTracker::RegisterLocalStatePrefs(
    PrefRegistrySimple* registry) {
  registry->RegisterTimePref(kDefaultStatusAPILastSuccessfulCall, base::Time());
  registry->RegisterIntegerPref(
      kDefaultStatusAPIResult,
      static_cast<int>(DefaultStatusAPIResult::kUnknown));
}

DefaultBrowserAPICallResult DefaultBrowserAPICallTracker::MakeAPICall() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const base::Time now = base::Time::Now();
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
              std::max(0, (failure.retry_time - now).InDays()));
        }
        break;
      case DefaultBrowserAPISystemError::kOther:
        RecordDefaultStatusAPIOutcomeType(
            DefaultStatusAPIOutcomeType::kOtherError);
        break;
    }
    return base::unexpected(failure);
  }

  RecordDefaultStatusAPIOutcomeType(DefaultStatusAPIOutcomeType::kSuccess);

  const bool is_default = result.value();
  RecordHeuristicAssessments(is_default);

  std::optional<bool> previous_is_default = StoredIsDefaultFromPrefValue(
      local_state_->GetInteger(kDefaultStatusAPIResult));
  const base::Time last_successful_call =
      local_state_->GetTime(kDefaultStatusAPILastSuccessfulCall);
  // Only recorded when both a previous answer and its timestamp are stored, as
  // the elapsed time is otherwise unknown.
  if (previous_is_default.has_value() && !last_successful_call.is_null()) {
    // Clamped in case the stored timestamp is in the future (e.g. after a
    // device clock change).
    RecordDaysSinceLastSuccessfulCall(
        std::max(0, (now - last_successful_call).InDays()));
  }

  DefaultStatusAPIResult current_result =
      is_default ? DefaultStatusAPIResult::kIsDefault
                 : DefaultStatusAPIResult::kIsNotDefault;
  local_state_->SetTime(kDefaultStatusAPILastSuccessfulCall, now);
  local_state_->SetInteger(kDefaultStatusAPIResult,
                           static_cast<int>(current_result));

  return base::ok(DefaultBrowserAPICallOutcome{
      .is_default = is_default, .previous_is_default = previous_is_default});
}

#if !BUILDFLAG(IS_IOS_MACCATALYST)
DefaultBrowserAPISystemResult ConvertSystemAPIOutcomeForTesting(
    UIApplicationCategoryDefaultStatus status,
    NSError* error) {
  CHECK_IS_TEST();
  return ConvertSystemAPIOutcome(status, error);
}
#endif  // !BUILDFLAG(IS_IOS_MACCATALYST)
