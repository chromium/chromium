// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_TIMING_COARSENED_INTERVAL_HELPERS_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_TIMING_COARSENED_INTERVAL_HELPERS_H_

#include "third_party/blink/renderer/core/dom/dom_high_res_time_stamp.h"
#include "third_party/blink/renderer/core/timing/animation_frame_timing_info.h"
#include "third_party/blink/renderer/core/timing/performance.h"

namespace blink {

// Compute the coarsened total duration of a set of timed intervals by
// clamping each interval's absolute start/end timestamps individually
// and summing the differences. This mirrors the approach used in
// MonotonicTimeToDOMHighResTimeStamp where coarsening is applied to
// absolute timestamps rather than to duration values directly.
inline DOMHighResTimeStamp CoarsenedIntervalsDuration(
    const Vector<TimingInterval>& intervals,
    bool cross_origin_isolated_capability) {
  DOMHighResTimeStamp total = 0;
  for (const auto& [start, end] : intervals) {
    if (start.is_null() || end.is_null()) {
      continue;
    }
    DOMHighResTimeStamp coarsened_start = Performance::ClampTimeResolution(
        start.since_origin(), cross_origin_isolated_capability);
    DOMHighResTimeStamp coarsened_end = Performance::ClampTimeResolution(
        end.since_origin(), cross_origin_isolated_capability);
    total += coarsened_end - coarsened_start;
  }
  return total;
}

// Compute the blocking duration from task and render intervals.
// The algorithm combines the longest task with the render phase, subtracts
// the blocking threshold from that combo, and adds the blocking portions
// (duration - threshold) of all other tasks.
//
// The DurationFn parameter computes a duration (in ms) from a TimingInterval,
// allowing this algorithm to be shared between coarsened (web-exposed) and
// raw (UKM/tracing) callers.
template <typename DurationFn>
inline double ComputeBlockingDuration(
    const Vector<TimingInterval>& task_intervals,
    double render_duration_ms,
    double threshold_ms,
    DurationFn&& interval_to_duration_ms) {
  // Find the longest task.
  double longest_duration = 0;
  wtf_size_t longest_index = 0;
  for (wtf_size_t i = 0; i < task_intervals.size(); ++i) {
    double duration = interval_to_duration_ms(task_intervals[i]);
    if (duration > longest_duration) {
      longest_duration = duration;
      longest_index = i;
    }
  }

  double blocking_duration = 0;

  // The longest task is combined with the render phase.
  double render_blocking_duration = longest_duration + render_duration_ms;
  if (render_blocking_duration > threshold_ms) {
    blocking_duration += render_blocking_duration - threshold_ms;
  }

  // All other tasks contribute individually.
  for (wtf_size_t i = 0; i < task_intervals.size(); ++i) {
    if (i == longest_index) {
      continue;
    }
    double duration = interval_to_duration_ms(task_intervals[i]);
    if (duration > threshold_ms) {
      blocking_duration += duration - threshold_ms;
    }
  }

  return blocking_duration;
}

// Coarsened (web-exposed) blocking duration.
inline DOMHighResTimeStamp CoarsenedBlockingDuration(
    const Vector<TimingInterval>& task_intervals,
    base::TimeTicks render_start,
    base::TimeTicks render_end,
    base::TimeDelta blocking_duration_threshold,
    bool cross_origin_isolated_capability) {
  double coarsened_render_duration = 0;
  if (!render_start.is_null() && !render_end.is_null()) {
    coarsened_render_duration =
        Performance::ClampTimeResolution(render_end.since_origin(),
                                         cross_origin_isolated_capability) -
        Performance::ClampTimeResolution(render_start.since_origin(),
                                         cross_origin_isolated_capability);
  }

  return ComputeBlockingDuration(
      task_intervals, coarsened_render_duration,
      blocking_duration_threshold.InMillisecondsF(),
      [cross_origin_isolated_capability](const TimingInterval& interval) {
        return Performance::ClampTimeResolution(
                   interval.second.since_origin(),
                   cross_origin_isolated_capability) -
               Performance::ClampTimeResolution(
                   interval.first.since_origin(),
                   cross_origin_isolated_capability);
      });
}

// Raw (uncoarsened) blocking duration for UKM/tracing.
inline double UnsafeBlockingDuration(
    const Vector<TimingInterval>& task_intervals,
    base::TimeTicks render_start,
    base::TimeTicks render_end,
    base::TimeDelta blocking_duration_threshold) {
  double render_duration_ms = 0;
  if (!render_start.is_null() && !render_end.is_null()) {
    render_duration_ms = (render_end - render_start).InMillisecondsF();
  }

  return ComputeBlockingDuration(
      task_intervals, render_duration_ms,
      blocking_duration_threshold.InMillisecondsF(),
      [](const TimingInterval& interval) {
        return (interval.second - interval.first).InMillisecondsF();
      });
}

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_TIMING_COARSENED_INTERVAL_HELPERS_H_
