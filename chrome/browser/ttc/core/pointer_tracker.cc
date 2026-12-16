// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/pointer_tracker.h"

#include <stddef.h>

#include <algorithm>
#include <iterator>
#include <optional>
#include <vector>

#include "base/containers/adapters.h"
#include "base/containers/circular_deque.h"
#include "base/containers/span.h"
#include "base/time/time.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/vector2d_f.h"

namespace ttc {

namespace {

// Minimum number of samples required to classify an area gesture.
constexpr size_t kMinAreaGestureSamples = 4;
// At least one leading transit sample must precede an area gesture suffix.
constexpr size_t kMinSamplesWithIncomingPrefix = kMinAreaGestureSamples + 1;
// Maximum path/displacement ratio for a prefix to count as a straight approach.
constexpr float kIncomingMaxTortuosity = 1.35f;
// Minimum cosine (~60 deg) between a step and the initial approach vector
// before stopping prefix trimming at a sharp turn into the gesture.
constexpr float kIncomingMinDirectionCos = 0.5f;
// Ignore tiny steps below this length when checking incoming direction changes.
constexpr float kIncomingMinStepLengthDip = 4.0f;
// Require this much accumulated approach displacement before enforcing turns.
constexpr float kIncomingMinApproachLengthDip = 10.0f;
// Maximum step size treated as leading tremor/jitter before an incoming flick.
constexpr float kIncomingJitterStepMaxDip = 3.0f;
// Require the split point to stay outside this fraction of the suffix radius so
// parallel-axis scrubs do not lose their first forward pass.
constexpr float kIncomingMinSplitCentroidFraction = 0.7f;
// Require trimmed suffixes to travel several radii so a plain flick with a
// single overshoot correction does not look like an area gesture.
constexpr float kIncomingMinSuffixPathRadiusRatio = 4.0f;

// A maximal sequence of samples that stayed near the same spot.
struct Run {
  // When the pointer arrived, i.e. the time of the first sample.
  base::TimeTicks start;
  // The running mean of the run's samples.
  gfx::PointF centroid;
  size_t sample_count = 0;
  bool is_press = false;
  // The point of the run's last press, if `is_press`.
  gfx::PointF press_point;
};

struct WindowStats {
  gfx::PointF centroid;
  gfx::RectF bounds;
  float max_radius = 0.0f;
  float path_length = 0.0f;
  float net_displacement = 0.0f;
  float tortuosity = 0.0f;
};

// Linearly interpolates between `a` and `b` at `target_time`, returning
// `a.point` instead when `b.time - a.time >= min_dwell_duration` because a gap
// that long means the pointer rested at `a` before jumping to `b`.
gfx::PointF InterpolateAt(const PointerTracker::Sample& a,
                          const PointerTracker::Sample& b,
                          base::TimeTicks target_time,
                          base::TimeDelta min_dwell_duration) {
  if (target_time >= b.time) {
    return b.point;
  }
  if (target_time <= a.time || b.time <= a.time ||
      b.time - a.time >= min_dwell_duration) {
    return a.point;
  }
  const float fraction =
      static_cast<float>((target_time - a.time) / (b.time - a.time));
  return a.point + gfx::ScaleVector2d(b.point - a.point, fraction);
}

using SampleIter = base::circular_deque<PointerTracker::Sample>::const_iterator;

// Resolves a single point at `word_time` from `[begin, end)` (guaranteed
// non-empty with at least one sample at or before `word_time +
// word_window_after`). Snaps forward to `after->point` if `before` is older
// than `word_time - idle_limit` so a stale parked sample does not override
// fresh post-word samples.
gfx::PointF InterpolateAtWordTime(SampleIter begin,
                                  SampleIter end,
                                  base::TimeTicks word_time,
                                  base::TimeDelta idle_limit,
                                  base::TimeDelta min_dwell_duration) {
  const auto after = std::ranges::upper_bound(begin, end, word_time, {},
                                              &PointerTracker::Sample::time);
  if (after == begin) {
    return begin->point;
  }
  const PointerTracker::Sample& before = *std::prev(after);
  if (after == end) {
    return before.point;
  }
  if (before.time < word_time - idle_limit) {
    return after->point;
  }
  return InterpolateAt(before, *after, word_time, min_dwell_duration);
}

bool HasConsecutiveGapAtLeast(base::span<const PointerTracker::Sample> samples,
                              base::TimeDelta min_dwell_duration) {
  for (size_t i = 1; i < samples.size(); ++i) {
    if (samples[i].time - samples[i - 1].time >= min_dwell_duration) {
      return true;
    }
  }
  return false;
}

WindowStats ComputeWindowStats(
    base::span<const PointerTracker::Sample> samples) {
  WindowStats stats;
  gfx::PointF sum;
  gfx::PointF min_pt = samples.front().point;
  gfx::PointF max_pt = samples.front().point;
  for (size_t i = 0; i < samples.size(); ++i) {
    const gfx::PointF& pt = samples[i].point;
    sum.Offset(pt.x(), pt.y());
    min_pt.SetToMin(pt);
    max_pt.SetToMax(pt);
    if (i > 0) {
      stats.path_length += (pt - samples[i - 1].point).Length();
    }
  }
  const float count = static_cast<float>(samples.size());
  stats.centroid = gfx::PointF(sum.x() / count, sum.y() / count);
  stats.bounds = gfx::BoundingRect(min_pt, max_pt);
  for (const PointerTracker::Sample& sample : samples) {
    stats.max_radius =
        std::max(stats.max_radius, (sample.point - stats.centroid).Length());
  }
  stats.net_displacement =
      (samples.back().point - samples.front().point).Length();
  stats.tortuosity = stats.path_length / std::max(stats.net_displacement, 1.0f);
  return stats;
}

// Drops a leading straight, high-speed incoming transit prefix when followed by
// a local high-tortuosity gesture so the gesture's centroid stays centered on
// the circled/scrubbed target.
size_t MaybeTrimIncomingTransit(base::span<const PointerTracker::Sample> window,
                                const PointerTracker::Config& config) {
  if (window.size() < kMinSamplesWithIncomingPrefix) {
    return 0;
  }
  // Skip leading rest gaps and micro-jitter before measuring incoming speed and
  // direction so a brief pause or tremor before a fast flick does not mask it.
  size_t transit_start = 0;
  while (transit_start + kMinSamplesWithIncomingPrefix <= window.size()) {
    const base::TimeDelta step_dt =
        window[transit_start + 1].time - window[transit_start].time;
    const float step_len =
        (window[transit_start + 1].point - window[transit_start].point)
            .Length();
    if (step_dt < config.min_dwell_duration &&
        step_len >= kIncomingJitterStepMaxDip) {
      break;
    }
    ++transit_start;
  }

  size_t best_split = 0;
  float prefix_path_len = 0.0f;
  for (size_t split = transit_start + 1;
       split + kMinAreaGestureSamples <= window.size(); ++split) {
    const gfx::Vector2dF step = window[split].point - window[split - 1].point;
    const float step_len = step.Length();
    prefix_path_len += step_len;

    // Stop extending the incoming prefix once the pointer turns away from the
    // initial approach direction into the target gesture.
    if (split >= transit_start + 2 && step_len >= kIncomingMinStepLengthDip) {
      const gfx::Vector2dF approach =
          window[split - 1].point - window[transit_start].point;
      const float approach_len = approach.Length();
      if (approach_len >= kIncomingMinApproachLengthDip) {
        const float cos_angle =
            gfx::DotProduct(step, approach) / (step_len * approach_len);
        if (cos_angle < kIncomingMinDirectionCos) {
          break;
        }
      }
    }

    // Require the prefix `[transit_start, split]` to be a fast, roughly
    // straight incoming flick rather than part of a slow or curved gesture.
    const float prefix_dt = static_cast<float>(
        (window[split].time - window[transit_start].time).InSecondsF());
    if (prefix_dt <= 0.0f || (prefix_path_len / prefix_dt) <=
                                 config.incoming_min_speed_dip_per_sec) {
      continue;
    }
    const gfx::Vector2dF prefix_vec =
        window[split].point - window[transit_start].point;
    const float prefix_disp = prefix_vec.Length();
    const float prefix_tortuosity =
        prefix_path_len / std::max(prefix_disp, 1.0f);
    if (prefix_tortuosity >= kIncomingMaxTortuosity) {
      continue;
    }

    // Confirm the remaining suffix `[split, end)` forms a localized area
    // gesture (including enough path travel to exclude simple flick+overshoot)
    // and that `split` still approaches monotonically from outside its core.
    const WindowStats suffix_stats = ComputeWindowStats(window.subspan(split));
    const float dist_from_start_to_target =
        (window[transit_start].point - suffix_stats.centroid).Length();
    const gfx::Vector2dF split_to_centroid =
        suffix_stats.centroid - window[split].point;
    const float dist_from_split_to_target = split_to_centroid.Length();
    if (suffix_stats.tortuosity >= config.area_gesture_min_tortuosity &&
        suffix_stats.max_radius >= config.area_gesture_min_radius_dip &&
        suffix_stats.max_radius <= config.area_gesture_max_radius_dip &&
        suffix_stats.path_length >=
            kIncomingMinSuffixPathRadiusRatio * suffix_stats.max_radius &&
        prefix_disp >= 2.0f * suffix_stats.max_radius &&
        dist_from_start_to_target >= 2.0f * suffix_stats.max_radius &&
        gfx::DotProduct(prefix_vec, split_to_centroid) > 0.0f &&
        dist_from_split_to_target >=
            kIncomingMinSplitCentroidFraction * suffix_stats.max_radius) {
      best_split = split;
    }
  }
  return best_split;
}

}  // namespace

PointerTracker::PointerTracker() : PointerTracker(Config()) {}

PointerTracker::PointerTracker(const Config& config) : config_(config) {}

PointerTracker::~PointerTracker() = default;

void PointerTracker::RecordSample(base::TimeTicks time,
                                  const gfx::PointF& point,
                                  bool is_press) {
  if (!samples_.empty()) {
    time = std::max(time, samples_.back().time);
    if (!is_press &&
        (point == samples_.back().point ||
         time - samples_.back().time < config_.min_sample_interval)) {
      return;
    }
  }
  samples_.emplace_back(point, time, is_press);
  Prune(time);
}

std::vector<PointerTracker::Location> PointerTracker::ResolveLocations(
    base::TimeTicks turn_start,
    base::TimeTicks now) {
  // Samples older than `history` as of now are only still here because nothing
  // has been recorded since.
  Prune(now);

  if (location_override_) {
    return {Location{.point = *location_override_,
                     .time = now,
                     .is_press = true,
                     .is_dwell = true}};
  }

  std::vector<Location> results;
  const base::TimeTicks window_start = turn_start - config_.pre_turn_lookback;

  // The first sample in the window, or the one before it if that is where the
  // pointer was when the window opened and it had arrived there within the
  // idle limit, so it was pointing rather than parked.
  auto first =
      std::ranges::lower_bound(samples_, window_start, {}, &Sample::time);
  if (first != samples_.begin() &&
      std::prev(first)->time >= window_start - config_.idle_limit) {
    --first;
  }
  if (first == samples_.end()) {
    return results;
  }

  // Group the samples into runs. A sample joins the current run if it is
  // within the dwell radius of the run's centroid; a press also marks the run
  // as a press. Anything else starts a new run. A press before the window
  // (e.g. from an earlier turn) does not count.
  std::vector<Run> runs;
  for (auto it = first; it != samples_.end(); ++it) {
    const bool is_press = it->is_press && it->time >= window_start;
    if (runs.empty() || (it->point - runs.back().centroid).Length() >
                            config_.dwell_radius_dip) {
      runs.push_back({.start = it->time, .centroid = it->point});
    }
    Run& run = runs.back();
    ++run.sample_count;
    run.centroid += gfx::ScaleVector2d(
        it->point - run.centroid, 1.0f / static_cast<float>(run.sample_count));
    if (is_press) {
      run.is_press = true;
      run.press_point = it->point;
    }
  }

  // A run lasts until the next run starts, or until now for the last one, so a
  // pointer that stopped moving is dwelling even though no samples arrive.
  // Only the part of a run inside the window counts towards its duration.
  // Collect the dwells most recent first. A press is the user's own choice of
  // point, so it stands in for the centroid.
  for (size_t i = runs.size(); i > 0; --i) {
    const Run& run = runs[i - 1];
    const base::TimeTicks end = i < runs.size() ? runs[i].start : now;
    const base::TimeDelta duration = end - std::max(run.start, window_start);
    if (!run.is_press && duration < config_.min_dwell_duration) {
      continue;
    }
    results.push_back({.point = run.is_press ? run.press_point : run.centroid,
                       .time = run.start,
                       .is_press = run.is_press,
                       .is_dwell = true});
    if (results.size() >= config_.max_results) {
      break;
    }
  }

  // No dwell means not even the last run lasted the minimum duration, so the
  // pointer is still moving and the user is most likely pointing at wherever
  // it is now. (A press would have made its run a dwell, so this is not one.)
  if (results.empty()) {
    const Sample& latest = samples_.back();
    results.push_back({.point = latest.point, .time = latest.time});
  }
  return results;
}

std::optional<gfx::PointF> PointerTracker::PositionAt(
    base::TimeTicks time) const {
  if (location_override_) {
    return *location_override_;
  }
  auto after = std::ranges::upper_bound(samples_, time, {}, &Sample::time);
  if (after == samples_.begin()) {
    return std::nullopt;
  }
  const Sample& before = *std::prev(after);
  if (time - before.time > config_.idle_limit) {
    return std::nullopt;
  }
  if (after == samples_.end() ||
      after->time - before.time >= config_.min_dwell_duration) {
    return before.point;
  }
  const float fraction =
      static_cast<float>((time - before.time) / (after->time - before.time));
  return before.point +
         gfx::ScaleVector2d(after->point - before.point, fraction);
}

std::optional<PointerTracker::ResolvedTarget> PointerTracker::ResolveAt(
    base::TimeTicks word_time,
    base::TimeTicks now) const {
  if (location_override_) {
    return ResolvedTarget{.point = *location_override_, .is_press = true};
  }

  const base::TimeTicks oldest_kept = now - config_.history;
  const auto active_begin =
      std::ranges::lower_bound(samples_, oldest_kept, {}, &Sample::time);

  const base::TimeTicks window_start = word_time - config_.word_window_before;
  const base::TimeTicks window_end = word_time + config_.word_window_after;

  const auto upper_end = std::ranges::upper_bound(
      active_begin, samples_.end(), window_end, {}, &Sample::time);
  if (upper_end == active_begin) {
    return std::nullopt;
  }
  const auto latest_before_end = std::prev(upper_end);
  if (latest_before_end->time < word_time - config_.idle_limit) {
    return std::nullopt;
  }

  const auto lower_start = std::ranges::lower_bound(
      active_begin, upper_end, window_start, {}, &Sample::time);
  std::vector<Sample> window(lower_start, upper_end);

  for (const Sample& sample : base::Reversed(window)) {
    if (sample.is_press) {
      return ResolvedTarget{.point = sample.point, .is_press = true};
    }
  }

  if (window.size() >= 2) {
    const size_t start_index = MaybeTrimIncomingTransit(window, config_);
    const base::span<const Sample> kept =
        base::span(window).subspan(start_index);
    const WindowStats stats = ComputeWindowStats(kept);
    if (kept.size() >= kMinAreaGestureSamples &&
        stats.tortuosity >= config_.area_gesture_min_tortuosity &&
        stats.max_radius >= config_.area_gesture_min_radius_dip &&
        stats.max_radius <= config_.area_gesture_max_radius_dip) {
      gfx::RectF area_bounds = stats.bounds;
      area_bounds.set_width(std::max(area_bounds.width(), 1.0f));
      area_bounds.set_height(std::max(area_bounds.height(), 1.0f));
      return ResolvedTarget{
          .point = stats.centroid, .area_bounds = area_bounds, .is_area = true};
    }
    if (kept.size() >= 2 && kept.front().time <= word_time &&
        word_time <= kept.back().time &&
        !HasConsecutiveGapAtLeast(kept, config_.min_dwell_duration) &&
        stats.max_radius <= config_.dwell_radius_dip) {
      return ResolvedTarget{.point = stats.centroid};
    }
  }

  return ResolvedTarget{.point = InterpolateAtWordTime(
                            active_begin, samples_.end(), word_time,
                            config_.idle_limit, config_.min_dwell_duration)};
}

void PointerTracker::Clear() {
  samples_.clear();
}

void PointerTracker::SetLocationOverride(std::optional<gfx::PointF> point) {
  location_override_ = point;
}

void PointerTracker::Prune(base::TimeTicks now) {
  const base::TimeTicks oldest_allowed = now - config_.history;
  while (!samples_.empty() && samples_.front().time < oldest_allowed) {
    samples_.pop_front();
  }
  while (samples_.size() > config_.max_samples) {
    samples_.pop_front();
  }
}

}  // namespace ttc
