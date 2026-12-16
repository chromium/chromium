// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_POINTER_TRACKER_H_
#define CHROME_BROWSER_TTC_CORE_POINTER_TRACKER_H_

#include <stddef.h>

#include <optional>
#include <vector>

#include "base/containers/circular_deque.h"
#include "base/time/time.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect_f.h"

namespace ttc {

// Keeps a short history of where the pointer has been, so that when the user
// says "this" or "here" the spot they meant can be recovered after the fact:
// when asked, it resolves the places where the pointer rested ("dwells")
// during the user's current turn. Samples are positions in the root widget's
// DIP space; the tracker does not care which device produced them. It holds at
// most `Config::max_samples` samples spanning at most `Config::history`, so it
// is cheap to keep running for a whole session.
class PointerTracker {
 public:
  struct Config {
    // How far back samples are kept.
    base::TimeDelta history = base::Seconds(20);
    // Hard cap on the number of samples kept.
    size_t max_samples = 256;
    // A move closer than this in time to the last kept sample is dropped, so
    // that a 120 Hz pointer does not fill the history in two seconds. Presses
    // are always kept.
    base::TimeDelta min_sample_interval = base::Milliseconds(16);
    // Samples within this distance of a run's centroid belong to the run.
    float dwell_radius_dip = 12.0f;
    // A run must last at least this long to count as a dwell.
    base::TimeDelta min_dwell_duration = base::Milliseconds(300);
    // People often point just before they start speaking, so the turn's
    // window starts this much before the turn.
    base::TimeDelta pre_turn_lookback = base::Seconds(1);
    // A pointer that had not moved in this long when the turn's window opened
    // is parked, not pointing.
    base::TimeDelta idle_limit = base::Seconds(15);
    // The most locations ResolveLocations() returns.
    size_t max_results = 1;
    // Time window around a spoken deictic word when ResolveAt() resolves a
    // target.
    base::TimeDelta word_window_before = base::Milliseconds(500);
    base::TimeDelta word_window_after = base::Milliseconds(150);
    // Area-gesture detection thresholds within the spoken-word window.
    float area_gesture_min_radius_dip = 25.0f;
    float area_gesture_max_radius_dip = 300.0f;
    float area_gesture_min_tortuosity = 1.8f;
    float incoming_min_speed_dip_per_sec = 800.0f;
  };

  // A recorded pointer position.
  struct Sample {
    // Position in root-widget DIPs.
    gfx::PointF point;
    // When the pointer was there.
    base::TimeTicks time;
    // Whether the sample comes from a press (e.g. a mouse-down).
    bool is_press = false;
  };

  // A place the user pointed at, as resolved by ResolveLocations().
  struct Location {
    // Root-widget DIPs: for a dwell, the point of its last press if it has one,
    // otherwise the centroid of its samples.
    gfx::PointF point;
    // When the pointer arrived there.
    base::TimeTicks time;
    // Whether it includes a press made during the turn's window.
    bool is_press = false;
    // False only for the fallback, the most recent sample.
    bool is_dwell = false;
  };

  // A pointer target resolved around a spoken deictic word by ResolveAt().
  struct ResolvedTarget {
    // Root-widget DIPs: the press point if pressed in the window, otherwise
    // the spatial centroid or interpolated position at `word_time`.
    gfx::PointF point;
    // Non-empty in root-widget DIPs when the user rapidly motioned (circled,
    // waved, or scrubbed) around an area (`is_area == true`).
    gfx::RectF area_bounds;
    bool is_press = false;
    bool is_area = false;
  };

  // Uses the default `Config`.
  PointerTracker();
  explicit PointerTracker(const Config& config);
  PointerTracker(const PointerTracker&) = delete;
  PointerTracker& operator=(const PointerTracker&) = delete;
  ~PointerTracker();

  // Records that the pointer was at `point` at `time`. `is_press` marks a
  // sample from a press (e.g. a mouse-down) rather than a move; a press is the
  // strongest pointing gesture and always counts as a dwell (see
  // ResolveLocations()). A move to the same point as the last sample is
  // ignored, since it is not movement: Aura synthesizes such moves when content
  // changes under a still pointer. So is a move within `min_sample_interval`
  // of the last kept sample. Samples are expected in roughly increasing time
  // order; a sample earlier than the last is treated as if it had the last
  // sample's time.
  void RecordSample(base::TimeTicks time,
                    const gfx::PointF& point,
                    bool is_press = false);

  // Resolves where the user pointed during the turn that started at
  // `turn_start`, as of `now`. Returns up to `Config::max_results` locations,
  // most recent first:
  //
  // - Each run of samples that stayed within `dwell_radius_dip` of its centroid
  //   for at least `min_dwell_duration` is a dwell. A run lasts from its first
  //   sample until the first sample of the next run (or `now`), so a pointer
  //   that stops moving is dwelling even though no samples arrive.
  // - A press marks its run as a dwell regardless of duration. A press within
  //   `dwell_radius_dip` of the current run joins it; one farther away starts
  //   a run of its own.
  // - Only the turn's window, which opens at `turn_start - pre_turn_lookback`,
  //   counts. If the pointer had arrived at its position within `idle_limit`
  //   when the window opened, that position starts the first run, but its
  //   duration is measured from the window's start, and a press before the
  //   window does not count.
  // - If there is no dwell, the pointer is still moving, and the most recent
  //   sample is returned as a single non-dwell location.
  // - If the pointer was parked for longer than `idle_limit` when the window
  //   opened and has not moved since, nothing is returned.
  //
  // Also drops samples older than `history` as of `now`, as RecordSample()
  // would.
  std::vector<Location> ResolveLocations(base::TimeTicks turn_start,
                                         base::TimeTicks now);

  // Returns the pointer's interpolated position at `time` in root-widget DIPs,
  // or nullopt if there is no sample at or before `time` or the pointer had not
  // moved for longer than `idle_limit`. Unlike ResolveAt(), this does not
  // enforce `Config::history` and does not inspect a surrounding window for
  // presses or area gestures. Does not prune samples.
  std::optional<gfx::PointF> PositionAt(base::TimeTicks time) const;

  // Resolves where the user was pointing or gesturing within the spoken-word
  // window around `word_time`, preferring presses, then area gestures
  // (circles/waves/scrubs), then localized dwell centroids, and finally
  // falling back to interpolation at `word_time`. Ignores samples older than
  // `Config::history` as of `now` without mutating state. Returns nullopt if
  // all recorded samples are ignored, none exist at or before
  // `word_time + Config::word_window_after`, or the pointer has been parked
  // longer than `Config::idle_limit` as of `word_time`.
  std::optional<ResolvedTarget> ResolveAt(base::TimeTicks word_time,
                                          base::TimeTicks now) const;

  // Forgets all samples.
  void Clear();

  // Makes ResolveLocations() answer with a press at `point` and PositionAt()
  // and ResolveAt() answer with `point`, whatever is recorded and whenever the
  // turn started, until this is called with nullopt. For evals, which simulate
  // where the user points: the machine's own pointer would otherwise compete
  // with theirs.
  void SetLocationOverride(std::optional<gfx::PointF> point);

  size_t sample_count_for_testing() const { return samples_.size(); }

 private:
  // Drops samples older than `history` as of `now`, and over `max_samples`.
  void Prune(base::TimeTicks now);

  const Config config_;
  base::circular_deque<Sample> samples_;
  std::optional<gfx::PointF> location_override_;
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_POINTER_TRACKER_H_
