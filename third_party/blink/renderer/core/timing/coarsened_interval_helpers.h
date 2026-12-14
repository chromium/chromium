// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_TIMING_COARSENED_INTERVAL_HELPERS_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_TIMING_COARSENED_INTERVAL_HELPERS_H_

#include "base/containers/span.h"
#include "base/time/time.h"
#include "third_party/blink/renderer/core/timing/animation_frame_timing_info.h"
#include "third_party/blink/renderer/core/timing/performance.h"

namespace blink {

// Compute the coarsened duration of a single timed interval by clamping its
// absolute start and end timestamps individually before subtracting in exact
// microseconds. This mirrors MonotonicTimeToDOMHighResTimeStamp, where
// coarsening is applied to absolute timestamps rather than durations directly.
inline base::TimeDelta CoarsenedIntervalDuration(
    base::TimeTicks start,
    base::TimeTicks end,
    bool cross_origin_isolated_capability) {
  if (start.is_null() || end.is_null()) {
    return base::TimeDelta();
  }
  return Performance::ClampTimeResolutionToTimeDelta(
             end.since_origin(), cross_origin_isolated_capability) -
         Performance::ClampTimeResolutionToTimeDelta(
             start.since_origin(), cross_origin_isolated_capability);
}

// Compute the coarsened total duration of a set of timed intervals by clamping
// each interval's absolute start/end timestamps individually and summing the
// differences in exact microseconds.
inline base::TimeDelta CoarsenedIntervalsDuration(
    base::span<const TimingInterval> intervals,
    bool cross_origin_isolated_capability) {
  base::TimeDelta total;
  for (const auto& [start, end] : intervals) {
    total +=
        CoarsenedIntervalDuration(start, end, cross_origin_isolated_capability);
  }
  return total;
}

// Compute the blocking duration from task and render intervals.
// The algorithm combines the longest task with the render phase, subtracts
// the blocking threshold from that combo, and adds the blocking portions
// (duration - threshold) of all other tasks.
//
// The DurationFn parameter computes a base::TimeDelta from a TimingInterval,
// allowing this algorithm to be shared between coarsened (web-exposed) and
// raw (UKM/tracing) callers.
template <typename DurationFn>
inline base::TimeDelta ComputeBlockingDuration(
    base::span<const TimingInterval> task_intervals,
    base::TimeDelta render_duration,
    base::TimeDelta threshold,
    DurationFn&& interval_to_duration) {
  // Find the longest task.
  base::TimeDelta longest_duration;
  size_t longest_index = 0;
  for (size_t i = 0; i < task_intervals.size(); ++i) {
    base::TimeDelta duration = interval_to_duration(task_intervals[i]);
    if (duration > longest_duration) {
      longest_duration = duration;
      longest_index = i;
    }
  }

  base::TimeDelta blocking_duration;

  // The longest task is combined with the render phase.
  base::TimeDelta render_blocking_duration = longest_duration + render_duration;
  if (render_blocking_duration > threshold) {
    blocking_duration += render_blocking_duration - threshold;
  }

  // All other tasks contribute individually.
  for (size_t i = 0; i < task_intervals.size(); ++i) {
    if (i == longest_index) {
      continue;
    }
    base::TimeDelta duration = interval_to_duration(task_intervals[i]);
    if (duration > threshold) {
      blocking_duration += duration - threshold;
    }
  }

  return blocking_duration;
}

// Coarsened (web-exposed) blocking duration.
inline base::TimeDelta CoarsenedBlockingDuration(
    base::span<const TimingInterval> task_intervals,
    base::TimeTicks render_start,
    base::TimeTicks render_end,
    base::TimeDelta blocking_duration_threshold,
    bool cross_origin_isolated_capability) {
  base::TimeDelta coarsened_render_duration = CoarsenedIntervalDuration(
      render_start, render_end, cross_origin_isolated_capability);

  return ComputeBlockingDuration(
      task_intervals, coarsened_render_duration, blocking_duration_threshold,
      [cross_origin_isolated_capability](const TimingInterval& interval) {
        return CoarsenedIntervalDuration(interval.first, interval.second,
                                         cross_origin_isolated_capability);
      });
}

// Raw (uncoarsened) blocking duration for UKM/tracing.
inline base::TimeDelta UnsafeBlockingDuration(
    base::span<const TimingInterval> task_intervals,
    base::TimeTicks render_start,
    base::TimeTicks render_end,
    base::TimeDelta blocking_duration_threshold) {
  base::TimeDelta render_duration;
  if (!render_start.is_null() && !render_end.is_null()) {
    render_duration = render_end - render_start;
  }

  return ComputeBlockingDuration(task_intervals, render_duration,
                                 blocking_duration_threshold,
                                 [](const TimingInterval& interval) {
                                   return interval.second - interval.first;
                                 });
}

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_TIMING_COARSENED_INTERVAL_HELPERS_H_
