// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_SELECTION_WIGGLE_DETECTOR_IMPL_H_
#define CHROME_BROWSER_GLIC_SELECTION_WIGGLE_DETECTOR_IMPL_H_

#include <array>
#include <cstddef>
#include <optional>

#include "base/time/time.h"
#include "chrome/browser/glic/selection/wiggle_detector.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/vector2d_f.h"

namespace glic {

// Port of Android's wiggle detection.
// TODO(b:583899691): Link the AOSP source once it lands.
//
// Detects a wiggle by summing how sharply the cursor turns between waypoints
// (see `previous_waypoint_` example) a minimum distance apart. Back-and-forth
// motion counts more than curvy motion, and the sum fades over time.
//
// Unless specified otherwise, all units are in DIP.
class WiggleDetectorImpl : public WiggleDetector {
 public:
  // Higher levels fire on smaller, slower wiggles.
  enum class Sensitivity {
    kLevel0,
    kLevel1,
    kLevel2,
    kLevel3,
  };

  explicit WiggleDetectorImpl(Sensitivity sensitivity);
  WiggleDetectorImpl(const WiggleDetectorImpl&) = delete;
  WiggleDetectorImpl& operator=(const WiggleDetectorImpl&) = delete;
  ~WiggleDetectorImpl() override;

  // `WiggleDetector`:
  bool AddSample(const gfx::PointF& position_in_dips,
                 base::TimeTicks timestamp) override;
  void Reset() override;

  float accumulated_degrees_for_testing() const { return accumulated_degrees_; }

 private:
  struct Params {
    float threshold_degrees;
    float min_waypoint_distance;
    float decay_timescale_ms;
  };

  static Params GetParams(Sensitivity sensitivity);

  // Number of recent waypoint displacements checked for straightness.
  static constexpr size_t kLinearityWindowSize = 6;

  float ComputeLinearity() const;

  const Params params_;

  // A waypoint is a spot the cursor reached that is far enough from the last
  // waypoint (the level's minimum distance). Small moves in between are
  // ignored. We keep the last two waypoints and when the newest one was made.
  //
  // Example, with a minimum distance of 22: the cursor moves along x through
  // 0, 5, 12, 20, 25. 0 is the first position seen, so it's always a
  // waypoint. 5, 12 and 20 are less than 22 away from it, so they're ignored.
  // 25 is 25 away, so it's the next waypoint. Now `previous_waypoint_` is 25
  // and `second_previous_waypoint_` is 0.
  struct Waypoint {
    gfx::PointF position;
    base::TimeTicks time;
  };
  std::optional<Waypoint> previous_waypoint_;
  std::optional<gfx::PointF> second_previous_waypoint_;

  // Decayed sum of turning angles, in degrees.
  float accumulated_degrees_ = 0.0f;
  std::optional<base::TimeTicks> last_sample_time_;

  // Ring buffer of the latest displacements between waypoints.
  std::array<gfx::Vector2dF, kLinearityWindowSize> displacements_;
  size_t displacement_index_ = 0;
  size_t displacement_count_ = 0;
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_SELECTION_WIGGLE_DETECTOR_IMPL_H_
