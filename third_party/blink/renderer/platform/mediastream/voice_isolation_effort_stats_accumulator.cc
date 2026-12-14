// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/mediastream/voice_isolation_effort_stats_accumulator.h"

#include <algorithm>

#include "base/check_op.h"

namespace blink {

void VoiceIsolationEffortStatsAccumulator::Update(
    size_t frame_count,
    std::optional<double> voice_isolation_effort) {
  if (frame_count == 0u) {
    return;
  }
  last_effort_ = voice_isolation_effort;
  if (!voice_isolation_effort.has_value()) {
    return;
  }
  const double effort = *voice_isolation_effort;
  CHECK_GE(effort, 0.0);
  CHECK_LE(effort, 1.0);
  MergeEffortExtremes(effort, effort);
  interval_frames_ += frame_count;
  interval_weighted_sum_ += effort * static_cast<double>(frame_count);
}

void VoiceIsolationEffortStatsAccumulator::UpdateWithoutAudioFlow(
    bool has_voice_isolation_effort) {
  last_effort_ =
      has_voice_isolation_effort ? std::optional<double>(0.0) : std::nullopt;
}

void VoiceIsolationEffortStatsAccumulator::Absorb(
    VoiceIsolationEffortStatsAccumulator& from) {
  last_effort_ = from.last_effort_;
  if (from.interval_frames_ > 0u) {
    MergeEffortExtremes(from.interval_minimum_effort_,
                        from.interval_maximum_effort_);
    interval_frames_ += from.interval_frames_;
    interval_weighted_sum_ += from.interval_weighted_sum_;
    from.Reset();
  }
}

void VoiceIsolationEffortStatsAccumulator::Reset() {
  // Capture the reset-time effort in `interval_minimum_effort_` and
  // `interval_maximum_effort_` so subsequent UpdateWithoutAudioFlow() calls do
  // not overwrite the post-reset aggregates while no audio is flowing.
  const double reset_effort = last_effort_.value_or(0.0);
  interval_frames_ = 0u;
  interval_weighted_sum_ = 0.0;
  interval_minimum_effort_ = reset_effort;
  interval_maximum_effort_ = reset_effort;
}

std::optional<double> VoiceIsolationEffortStatsAccumulator::latest() const {
  return last_effort_;
}

// Per W3C MediaStreamTrackAudioStats
// (https://w3c.github.io/mediacapture-extensions/#the-mediastreamtrackaudiostats-interface),
// the interval aggregates must be null whenever the current voice isolation
// effort is null, yet they summarize all non-null active readings at or since
// the last reset and are not updated while no audio is flowing. Returning
// std::nullopt here while keeping `interval_frames_` and the interval bounds
// intact (with `Reset()` storing the reset-time fallback in
// `interval_minimum_effort_` and `interval_maximum_effort_`) satisfies all
// three: getters report null during unmeasured gaps, keep the reset-time value
// if audio stops flowing right after Reset(), and resume with prior interval
// history when readings return.
std::optional<double> VoiceIsolationEffortStatsAccumulator::average() const {
  if (!last_effort_.has_value()) {
    return std::nullopt;
  }
  if (interval_frames_ == 0u) {
    return interval_minimum_effort_;
  }
  return std::clamp(
      interval_weighted_sum_ /
          static_cast<double>(static_cast<uint64_t>(interval_frames_)),
      interval_minimum_effort_, interval_maximum_effort_);
}

std::optional<double> VoiceIsolationEffortStatsAccumulator::minimum() const {
  if (!last_effort_.has_value()) {
    return std::nullopt;
  }
  return interval_minimum_effort_;
}

std::optional<double> VoiceIsolationEffortStatsAccumulator::maximum() const {
  if (!last_effort_.has_value()) {
    return std::nullopt;
  }
  return interval_maximum_effort_;
}

void VoiceIsolationEffortStatsAccumulator::MergeEffortExtremes(
    double new_minimum,
    double new_maximum) {
  if (interval_frames_ > 0u) {
    interval_minimum_effort_ = std::min(interval_minimum_effort_, new_minimum);
    interval_maximum_effort_ = std::max(interval_maximum_effort_, new_maximum);
  } else {
    interval_minimum_effort_ = new_minimum;
    interval_maximum_effort_ = new_maximum;
  }
}

}  // namespace blink
