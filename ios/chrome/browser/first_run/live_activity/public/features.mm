// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/first_run/live_activity/public/features.h"

#import <algorithm>

#import "base/check.h"
#import "base/metrics/field_trial_params.h"
#import "ios/chrome/browser/live_activity/public/features.h"

BASE_FEATURE(kFreLiveActivity, base::FEATURE_DISABLED_BY_DEFAULT);

namespace {

constexpr base::FeatureParam<FreLiveActivityTimeoutBehavior>::Option
    kFreLiveActivityTimeoutBehaviorOptions[] = {
        {FreLiveActivityTimeoutBehavior::kDismiss,
         kFreLiveActivityTimeoutBehaviorDismiss},
        {FreLiveActivityTimeoutBehavior::kDim,
         kFreLiveActivityTimeoutBehaviorDim},
};

BASE_FEATURE_ENUM_PARAM(FreLiveActivityTimeoutBehavior,
                        kFreLiveActivityTimeoutBehavior,
                        &kFreLiveActivity,
                        kFreLiveActivityTimeoutBehaviorParam,
                        FreLiveActivityTimeoutBehavior::kDismiss,
                        &kFreLiveActivityTimeoutBehaviorOptions);

BASE_FEATURE_PARAM(
    int,
    kFreLiveActivityDynamicIslandDurationSeconds,
    &kFreLiveActivity,
    kFreLiveActivityDynamicIslandDurationSecondsParam,
    static_cast<int>(kDefaultFreLiveActivityDynamicIslandDuration.InSeconds()));

BASE_FEATURE_PARAM(
    int,
    kFreLiveActivityLockScreenDurationSeconds,
    &kFreLiveActivity,
    kFreLiveActivityLockScreenDurationSecondsParam,
    static_cast<int>(kDefaultFreLiveActivityLockScreenDuration.InSeconds()));

}  // namespace

bool IsFreLiveActivityEnabled() {
  return IsIOSLiveActivityManagerEnabled() &&
         base::FeatureList::IsEnabled(kFreLiveActivity);
}

FreLiveActivityTimeoutBehavior GetFreLiveActivityTimeoutBehavior() {
  CHECK(IsFreLiveActivityEnabled());
  return kFreLiveActivityTimeoutBehavior.Get();
}

base::TimeDelta GetFreLiveActivityDynamicIslandDuration() {
  CHECK(IsFreLiveActivityEnabled());
  return std::clamp(
      base::Seconds(kFreLiveActivityDynamicIslandDurationSeconds.Get()),
      base::Seconds(0), kMaxFreLiveActivityDynamicIslandDuration);
}

base::TimeDelta GetFreLiveActivityLockScreenDuration() {
  CHECK(IsFreLiveActivityEnabled());
  base::TimeDelta max_duration;
  switch (GetFreLiveActivityTimeoutBehavior()) {
    case FreLiveActivityTimeoutBehavior::kDismiss:
      max_duration = kMaxDismissedFreLiveActivityLockScreenDuration;
      break;
    case FreLiveActivityTimeoutBehavior::kDim:
      max_duration = kMaxDimmedFreLiveActivityLockScreenDuration;
      break;
  }
  return std::clamp(
      base::Seconds(kFreLiveActivityLockScreenDurationSeconds.Get()),
      kMinFreLiveActivityLockScreenDuration, max_duration);
}
