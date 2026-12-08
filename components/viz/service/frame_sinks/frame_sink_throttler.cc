// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/viz/service/frame_sinks/frame_sink_throttler.h"

#include <algorithm>
#include <cstdint>

#include "base/feature_list.h"
#include "base/numerics/safe_conversions.h"
#include "components/viz/common/constants.h"
#include "components/viz/common/features.h"
#include "media/filters/video_cadence_estimator.h"

namespace viz {

void FrameSinkThrottler::SetThrottleInterval(base::TimeDelta interval) {
  if (throttle_interval_ == interval) {
    return;
  }
  throttle_interval_ = interval;
  UpdateBeginFrameInterval();
}

void FrameSinkThrottler::SetAllowThrottling(bool allowed) {
  if (throttling_allowed_ == allowed) {
    return;
  }
  throttling_allowed_ = allowed;
  UpdateBeginFrameInterval();
}

void FrameSinkThrottler::SetCadenceThrottleInterval(base::TimeDelta interval) {
  if (cadence_throttle_interval_ == interval) {
    return;
  }
  cadence_throttle_interval_ = interval;
  UpdateBeginFrameInterval();
}

void FrameSinkThrottler::SetLastKnownVsync(base::TimeDelta interval) {
  if (last_known_vsync_interval_ == interval) {
    return;
  }
  last_known_vsync_interval_ = interval;
  UpdateBeginFrameInterval();
}

void FrameSinkThrottler::UpdateBeginFrameInterval() {
  if (!throttling_allowed_) {
    begin_frame_interval_ = base::TimeDelta();
    return;
  }

  // Fall back to explicitly-requested throttle interval if simple cadence
  // throttling is not possible.
  base::TimeDelta interval =
      base::FeatureList::IsEnabled(features::kSnapThrottledBeginFrameInterval)
          ? SnapToVsync(throttle_interval_)
          : throttle_interval_;

  if (IsThrottledBySimpleCadence() &&
      (!base::FeatureList::IsEnabled(
           features::kExplicitThrottleOverridesSimpleCadence) ||
       !ThrottleKeepsCadence(interval))) {
    // Simple cadence wins over a throttle that would make the video stutter.
    //
    // TODO(crbug.com/477624461): Re-evaluate if background/battery throttling
    // should win in this case too.
    interval = cadence_throttle_interval_;
  }

  begin_frame_interval_ = interval;
}

bool FrameSinkThrottler::ThrottleKeepsCadence(base::TimeDelta interval) const {
  return interval > cadence_throttle_interval_ &&
         media::VideoCadenceEstimator::HasSimpleCadence(
             cadence_throttle_interval_, interval, kMaxTimeUntilNextGlitch);
}

base::TimeDelta FrameSinkThrottler::SnapToVsync(
    base::TimeDelta interval) const {
  if (!interval.is_positive() || !last_known_vsync_interval_.is_positive()) {
    return interval;
  }

  // Already a whole number of vsyncs.
  if (interval >= last_known_vsync_interval_ &&
      media::VideoCadenceEstimator::HasSimpleCadence(
          last_known_vsync_interval_, interval, kMaxTimeUntilNextGlitch)) {
    return interval;
  }

  // CompositorFrameSinkSupport sends a BeginFrame on the first vsync that is
  // within half a vsync of |interval| after the previous one.
  const int64_t vsyncs = std::max<int64_t>(
      1,
      base::ClampFloor<int64_t>(interval / last_known_vsync_interval_ + 0.5));
  return last_known_vsync_interval_ * vsyncs;
}

bool FrameSinkThrottler::IsThrottledBySimpleCadence() const {
  if (!cadence_throttle_interval_.is_positive()) {
    return false;
  }

  // If we don't know the vsync interval we cannot check for simple cadence,
  // so we just assume it is safe to throttle.
  if (!last_known_vsync_interval_.is_positive()) {
    return true;
  }

  return media::VideoCadenceEstimator::HasSimpleCadence(
      last_known_vsync_interval_, cadence_throttle_interval_,
      kMaxTimeUntilNextGlitch);
}

}  // namespace viz
