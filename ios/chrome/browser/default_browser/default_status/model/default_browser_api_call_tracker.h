// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_DEFAULT_BROWSER_DEFAULT_STATUS_MODEL_DEFAULT_BROWSER_API_CALL_TRACKER_H_
#define IOS_CHROME_BROWSER_DEFAULT_BROWSER_DEFAULT_STATUS_MODEL_DEFAULT_BROWSER_API_CALL_TRACKER_H_

#import <memory>

#import "base/functional/callback.h"
#import "base/sequence_checker.h"
#import "base/time/time.h"
#import "base/types/expected.h"

// The reasons a call to the default browser system API can fail.
enum class DefaultBrowserAPISystemError {
  // The system API cannot be called on this OS version or in this build.
  kUnavailable,
  // The system refused to answer because it was queried too recently.
  kRateLimited,
  // The system returned any other error or an indeterminate response.
  kOther,
};

// Describes a failed call to the default browser system API.
struct DefaultBrowserAPISystemFailure {
  // Why the call did not return an answer.
  DefaultBrowserAPISystemError error = DefaultBrowserAPISystemError::kOther;
  // The time from which the system accepts a new call. Only populated when
  // `error` is `kRateLimited` and the system provided a valid retry date.
  base::Time retry_time;
};

// The outcome of querying the default browser system API: whether Chrome is
// the default browser, or the failure details when there is no answer.
using DefaultBrowserAPISystemResult =
    base::expected<bool, DefaultBrowserAPISystemFailure>;

// Callback used to override the default browser system API query in tests.
using DefaultBrowserAPISystemCall =
    base::RepeatingCallback<DefaultBrowserAPISystemResult()>;

// Executes calls to the default browser system API and records call-level
// metrics on every call. It is the only component in Chrome that invokes the
// OS default status API, and it knows nothing about schedules or callers.
//
// Must be created, used and destroyed on the main thread, as `UIApplication`
// may only be queried there.
class DefaultBrowserAPICallTracker {
 public:
  // Returns a call tracker that queries `UIApplication`, or null when
  // `IsSystemAPIAvailable()` is false. Callers must return early on null, so
  // that no default status logic runs where the system API cannot be called.
  static std::unique_ptr<DefaultBrowserAPICallTracker> CreateIfAvailable();

  // Creates a call tracker that invokes `system_call` instead of querying
  // `UIApplication`. Unlike `CreateIfAvailable()`, this does not check
  // `IsSystemAPIAvailable()`, so tests run on every OS version. `system_call`
  // must be non-null.
  static std::unique_ptr<DefaultBrowserAPICallTracker> CreateForTesting(
      DefaultBrowserAPISystemCall system_call);

  DefaultBrowserAPICallTracker(const DefaultBrowserAPICallTracker&) = delete;
  DefaultBrowserAPICallTracker& operator=(const DefaultBrowserAPICallTracker&) =
      delete;
  ~DefaultBrowserAPICallTracker();

  // Returns whether the default browser system API can be called on this OS
  // version.
  static bool IsSystemAPIAvailable();

  // Queries the default browser system API, records call-level metrics, and
  // returns the result.
  DefaultBrowserAPISystemResult MakeAPICall();

 private:
  // Constructs a call tracker that runs `system_call` to query the default
  // browser system API. `system_call` must be non-null.
  explicit DefaultBrowserAPICallTracker(
      DefaultBrowserAPISystemCall system_call);

  SEQUENCE_CHECKER(sequence_checker_);

  // Queries the default browser system API.
  DefaultBrowserAPISystemCall system_call_;
};

#endif  // IOS_CHROME_BROWSER_DEFAULT_BROWSER_DEFAULT_STATUS_MODEL_DEFAULT_BROWSER_API_CALL_TRACKER_H_
