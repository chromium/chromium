// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_PLATFORM_MEDIASTREAM_VOICE_ISOLATION_EFFORT_STATS_ACCUMULATOR_H_
#define THIRD_PARTY_BLINK_RENDERER_PLATFORM_MEDIASTREAM_VOICE_ISOLATION_EFFORT_STATS_ACCUMULATOR_H_

#include <stddef.h>
#include <stdint.h>

#include <optional>

#include "base/numerics/clamped_math.h"
#include "third_party/blink/renderer/platform/platform_export.h"

namespace blink {

// Accumulates per-buffer voice isolation effort readings normalized to
// [0.0, 1.0], tracking the latest reading alongside frame-weighted interval
// average, minimum, and maximum statistics.
class PLATFORM_EXPORT VoiceIsolationEffortStatsAccumulator final {
 public:
  VoiceIsolationEffortStatsAccumulator() = default;
  VoiceIsolationEffortStatsAccumulator(
      const VoiceIsolationEffortStatsAccumulator&) = delete;
  VoiceIsolationEffortStatsAccumulator& operator=(
      const VoiceIsolationEffortStatsAccumulator&) = delete;
  ~VoiceIsolationEffortStatsAccumulator() = default;

  // Updates the accumulator with a buffer of `frame_count` audio frames and
  // an optional normalized voice isolation effort in [0.0, 1.0]. Buffers with
  // `frame_count == 0` are ignored. Buffers carrying `std::nullopt` clear
  // `latest()` so all getters return `std::nullopt`, while preserving earlier
  // interval statistics until `Reset()` so subsequent active buffers continue
  // the same interval.
  void Update(size_t frame_count, std::optional<double> voice_isolation_effort);

  // Updates only `latest()` for a buffer arriving while no audio is flowing
  // (such as when a track is muted or disabled), leaving the accumulated
  // interval statistics untouched. Sets `latest()` to 0.0 when
  // `has_voice_isolation_effort` is true and to `std::nullopt` when false.
  void UpdateWithoutAudioFlow(bool has_voice_isolation_effort);

  // Merges interval statistics from `from` into this object, copies `from`'s
  // latest effort reading, and resets `from`'s interval statistics. `from` must
  // represent a newer interval starting where this object's interval ends.
  void Absorb(VoiceIsolationEffortStatsAccumulator& from);

  // Resets the accumulated interval statistics so that, until new active
  // buffers arrive, the interval getters report the value of `latest()` at the
  // time of the reset (or 0.0 if `latest()` was `std::nullopt`, once readings
  // become present again).
  void Reset();

  // Returns the latest buffer's voice isolation effort, or `std::nullopt` when
  // absent or before any buffer is recorded.
  std::optional<double> latest() const;

  // Returns `std::nullopt` whenever `latest()` is `std::nullopt`. Otherwise,
  // returns the frame-weighted average, minimum, or maximum over buffers with a
  // present effort reading since the last `Reset()` (or `Absorb()` when
  // absorbed from). When no active buffer has been recorded in the current
  // interval, returns the value captured at the last `Reset()` (or 0.0 before
  // any reset).
  std::optional<double> average() const;
  std::optional<double> minimum() const;
  std::optional<double> maximum() const;

 private:
  void MergeEffortExtremes(double new_minimum, double new_maximum);

  std::optional<double> last_effort_;
  base::ClampedNumeric<uint64_t> interval_frames_ = 0u;
  double interval_weighted_sum_ = 0.0;
  double interval_minimum_effort_ = 0.0;
  double interval_maximum_effort_ = 0.0;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_PLATFORM_MEDIASTREAM_VOICE_ISOLATION_EFFORT_STATS_ACCUMULATOR_H_
