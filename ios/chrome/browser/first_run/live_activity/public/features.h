// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_FIRST_RUN_LIVE_ACTIVITY_PUBLIC_FEATURES_H_
#define IOS_CHROME_BROWSER_FIRST_RUN_LIVE_ACTIVITY_PUBLIC_FEATURES_H_

#import "base/feature_list.h"
#import "base/time/time.h"

// Feature flag controlling the First Run Experience (FRE) Onboarding Live
// Activity.
BASE_DECLARE_FEATURE(kFreLiveActivity);

// Behavior when a First Run Experience Live Activity reaches its timeout.
enum class FreLiveActivityTimeoutBehavior {
  // Ends the Dynamic Island after the Dynamic Island duration and dismisses
  // the Lock Screen banner after the Lock Screen duration.
  kDismiss,
  // Keeps the Dynamic Island and Lock Screen visible, dimming after the Lock
  // Screen duration.
  kDim,
};

// Finch parameter controlling the timeout behavior (`"dismiss"` or `"dim"`).
inline constexpr char kFreLiveActivityTimeoutBehaviorParam[] =
    "timeout_behavior";
inline constexpr char kFreLiveActivityTimeoutBehaviorDismiss[] = "dismiss";
inline constexpr char kFreLiveActivityTimeoutBehaviorDim[] = "dim";

// Finch parameter controlling how long the activity stays on the Dynamic Island
// after background entry in seconds. Clamped to `[0s, 25s]`, where `0` skips
// the Dynamic Island. Ignored when `timeout_behavior` is `"dim"`.
inline constexpr char kFreLiveActivityDynamicIslandDurationSecondsParam[] =
    "dynamic_island_duration_seconds";

// Finch parameter controlling how long the activity stays on the Lock Screen
// in seconds before dismissing or dimming.
inline constexpr char kFreLiveActivityLockScreenDurationSecondsParam[] =
    "lock_screen_duration_seconds";

// Default and clamping bounds for Dynamic Island and Lock Screen durations.
inline constexpr base::TimeDelta kDefaultFreLiveActivityDynamicIslandDuration =
    base::Seconds(20);
inline constexpr base::TimeDelta kMaxFreLiveActivityDynamicIslandDuration =
    base::Seconds(25);
inline constexpr base::TimeDelta kDefaultFreLiveActivityLockScreenDuration =
    base::Hours(1);
inline constexpr base::TimeDelta kMinFreLiveActivityLockScreenDuration =
    base::Seconds(10);
inline constexpr base::TimeDelta
    kMaxDismissedFreLiveActivityLockScreenDuration = base::Hours(4);
inline constexpr base::TimeDelta kMaxDimmedFreLiveActivityLockScreenDuration =
    base::Hours(8);

// Returns true when both `kIOSLiveActivityManager` and `kFreLiveActivity` are
// enabled.
bool IsFreLiveActivityEnabled();

// Returns the timeout behavior configured for the FRE Live Activity. Must only
// be called when `IsFreLiveActivityEnabled()` is true.
FreLiveActivityTimeoutBehavior GetFreLiveActivityTimeoutBehavior();

// Returns the clamped Dynamic Island duration in `[0s, 25s]`, where
// `base::Seconds(0)` skips the Dynamic Island. Ignored when timeout behavior is
// `kDim`. Must only be called when `IsFreLiveActivityEnabled()` is true.
base::TimeDelta GetFreLiveActivityDynamicIslandDuration();

// Returns the clamped Lock Screen duration, capped at
// `kMaxDismissedFreLiveActivityLockScreenDuration` when dismissing and
// `kMaxDimmedFreLiveActivityLockScreenDuration` when dimming. Must only be
// called when `IsFreLiveActivityEnabled()` is true.
base::TimeDelta GetFreLiveActivityLockScreenDuration();

#endif  // IOS_CHROME_BROWSER_FIRST_RUN_LIVE_ACTIVITY_PUBLIC_FEATURES_H_
