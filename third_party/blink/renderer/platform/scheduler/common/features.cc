// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/scheduler/common/features.h"

#include "base/command_line.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/switches.h"

namespace blink {
namespace scheduler {

namespace {

enum class PolicyOverride { kNoOverride, kForceDisable, kForceEnable };

bool g_intensive_wake_up_throttling_policy_override_cached_ = false;

// Returns the IntensiveWakeUpThrottling policy settings. This is checked once
// on first access and cached. Note that that this is *not* thread-safe!
PolicyOverride GetIntensiveWakeUpThrottlingPolicyOverride() {
  static PolicyOverride policy = PolicyOverride::kNoOverride;
  if (g_intensive_wake_up_throttling_policy_override_cached_)
    return policy;

  // Otherwise, check the command-line. Only values of "0" and "1" are valid,
  // anything else is ignored (and allows the base::Feature to control the
  // feature). This slow path will only be hit once per renderer process.
  g_intensive_wake_up_throttling_policy_override_cached_ = true;
  std::string value =
      base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII(
          switches::kIntensiveWakeUpThrottlingPolicy);
  if (value == switches::kIntensiveWakeUpThrottlingPolicy_ForceEnable) {
    policy = PolicyOverride::kForceEnable;
  } else if (value == switches::kIntensiveWakeUpThrottlingPolicy_ForceDisable) {
    policy = PolicyOverride::kForceDisable;
  } else {
    // Necessary in testing configurations, as the policy can be parsed
    // repeatedly.
    policy = PolicyOverride::kNoOverride;
  }

  return policy;
}

}  // namespace

void ClearIntensiveWakeUpThrottlingPolicyOverrideCacheForTesting() {
  g_intensive_wake_up_throttling_policy_override_cached_ = false;
}

bool IsIntensiveWakeUpThrottlingEnabled() {
  // If policy is present then respect it.
  auto policy = GetIntensiveWakeUpThrottlingPolicyOverride();
  if (policy != PolicyOverride::kNoOverride)
    return policy == PolicyOverride::kForceEnable;
  // Otherwise respect the base::Feature.
  return base::FeatureList::IsEnabled(features::kIntensiveWakeUpThrottling);
}

// If a policy override is specified then stick to the published defaults so
// that admins get consistent behaviour that clients can't override. Otherwise
// use the base::FeatureParams.

base::TimeDelta GetIntensiveWakeUpThrottlingGracePeriod(bool loading) {
  // Controls the time that elapses after a page is backgrounded before the
  // throttling policy takes effect.
  static const base::FeatureParam<int>
      kIntensiveWakeUpThrottling_GracePeriodSeconds{
          &features::kIntensiveWakeUpThrottling,
          features::kIntensiveWakeUpThrottling_GracePeriodSeconds_Name,
          kIntensiveWakeUpThrottling_GracePeriodSeconds_Default};

  int seconds = kIntensiveWakeUpThrottling_GracePeriodSeconds_Default;
  if (GetIntensiveWakeUpThrottlingPolicyOverride() ==
      PolicyOverride::kNoOverride) {
    if (loading) {
      seconds = kIntensiveWakeUpThrottling_GracePeriodSeconds.Get();
    } else {
      seconds = kIntensiveWakeUpThrottling_GracePeriodSecondsLoaded_Default;
    }
  }
  return base::Seconds(seconds);
}

// When enabled, renderer main will busy loop in user space when no further work
// is scheduled before waiting in the kernel.
BASE_FEATURE(kBusyLoopOnRendererMain,
             "BusyLoopOnMainThread",
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_ENABLED_BY_DEFAULT
#else   // BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT
#endif  // BUILDFLAG(IS_ANDROID)
);

// The maximum amount of time to busy loop when BusyLoopOnMainThread is enabled.
BASE_FEATURE_PARAM(base::TimeDelta,
                   kBusyLoopTime,
                   &kBusyLoopOnRendererMain,
                   "busy_loop_for",
                   base::Milliseconds(2));

// Prevent scaling BusyLoopOnMainThread to its maximum value during compositor
// driven gestures.
BASE_FEATURE(kBusyLoopLessWhenCompositorGesture,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

BASE_FEATURE(kMemoryPurgeResetPressureOnForeground,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kFreezePageOnDefaultTaskQueue, base::FEATURE_ENABLED_BY_DEFAULT);

// Throttles throttleable task queues (JS timers) on cross-origin subframes
// while a scroll is in progress.
BASE_FEATURE(kThrottleCrossOriginFrameTasksOnScroll,
             base::FEATURE_DISABLED_BY_DEFAULT);
// Wake-up alignment interval for throttleable queues (JS timers) on
// cross-origin subframes during scroll. Setting <= 0 disables wake-up
// throttling.
BASE_FEATURE_PARAM(int,
                   kCrossOriginFrameScrollThrottledWakeUpIntervalMillis,
                   &kThrottleCrossOriginFrameTasksOnScroll,
                   "wake_up_interval_millis",
                   100);
// When true, skips scroll throttling on cross-origin subframes that have
// received user activation.
BASE_FEATURE_PARAM(bool,
                   kThrottleCrossOriginFrameTasksOnScrollSkipUserActivated,
                   &kThrottleCrossOriginFrameTasksOnScroll,
                   "skip_user_activated",
                   true);
// When true, skips scroll throttling on cross-origin subframes whose visible
// area is considered large (e.g. primary embedded widgets/maps).
BASE_FEATURE_PARAM(bool,
                   kThrottleCrossOriginFrameTasksOnScrollSkipLargeFrames,
                   &kThrottleCrossOriginFrameTasksOnScroll,
                   "skip_large_frames",
                   false);

BASE_FEATURE(kPrioritizeCompositorDuringEarlyLoading,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kHighPriorityInternalMediaTaskType,
             base::FEATURE_DISABLED_BY_DEFAULT);

}  // namespace scheduler
}  // namespace blink
