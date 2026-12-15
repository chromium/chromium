// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/selection/wiggle_detector_impl.h"

#include <cmath>

#include "base/notreached.h"
#include "base/numerics/angle_conversions.h"

namespace glic {

namespace {

// A longer gap between waypoints starts a new stroke instead of turning.
constexpr base::TimeDelta kStaleWaypointGap = base::Milliseconds(100);

// The math in this file stays in float, as in the Android detector, so the
// results match it exactly (see wiggle_detector_impl_golden_unittest.cc).

// Unsigned angle in degrees between `u` and `v`.
float AngleBetween(const gfx::Vector2dF& u, const gfx::Vector2dF& v) {
  float cross = u.x() * v.y() - u.y() * v.x();
  float dot = u.x() * v.x() + u.y() * v.y();
  return base::RadToDeg(
      std::abs(static_cast<float>(std::atan2(double{cross}, double{dot}))));
}

}  // namespace

WiggleDetectorImpl::WiggleDetectorImpl(Sensitivity sensitivity)
    : params_(GetParams(sensitivity)) {}

WiggleDetectorImpl::~WiggleDetectorImpl() = default;

// static
WiggleDetectorImpl::Params WiggleDetectorImpl::GetParams(
    Sensitivity sensitivity) {
  // TODO(b:583899691): For now, only the mouse params are ported.
  switch (sensitivity) {
    case Sensitivity::kLevel0:
      return {.threshold_degrees = 996.0f,
              .min_waypoint_distance = 57.0f,
              .decay_timescale_ms = 500.0f};
    case Sensitivity::kLevel1:
      return {.threshold_degrees = 900.0f,
              .min_waypoint_distance = 39.0f,
              .decay_timescale_ms = 660.0f};
    case Sensitivity::kLevel2:
      return {.threshold_degrees = 730.0f,
              .min_waypoint_distance = 22.0f,
              .decay_timescale_ms = 770.0f};
    case Sensitivity::kLevel3:
      return {.threshold_degrees = 650.0f,
              .min_waypoint_distance = 15.0f,
              .decay_timescale_ms = 850.0f};
  }
  NOTREACHED();
}

// Android's `inCooldownState` is handled by
// `ShakeTrigger::Detector::cooldown_end` instead.
bool WiggleDetectorImpl::AddSample(const gfx::PointF& position_in_dips,
                                   base::TimeTicks timestamp) {
  // Not in the Android detector. A NaN or Inf would otherwise stick around
  // until the next Reset().
  if (!std::isfinite(position_in_dips.x()) ||
      !std::isfinite(position_in_dips.y())) {
    Reset();
    return false;
  }

  // Continuous Exponential Decay of existing accumulated angle
  if (last_sample_time_) {
    base::TimeDelta elapsed = timestamp - *last_sample_time_;
    if (elapsed.is_positive() && accumulated_degrees_ > 0.0f) {
      float exponent = -static_cast<float>(elapsed.InMillisecondsF()) /
                       params_.decay_timescale_ms;
      accumulated_degrees_ *= static_cast<float>(std::exp(double{exponent}));
    }
  }

  last_sample_time_ = timestamp;

  // Waypoint Spatial Striding & Turning Angle Calculation
  if (!previous_waypoint_) {
    previous_waypoint_ = Waypoint{position_in_dips, timestamp};
  } else {
    gfx::Vector2dF displacement =
        position_in_dips - previous_waypoint_->position;
    float distance_squared = displacement.x() * displacement.x() +
                             displacement.y() * displacement.y();
    if (!std::isfinite(distance_squared)) {
      Reset();
      return false;
    }
    if (distance_squared >=
        params_.min_waypoint_distance * params_.min_waypoint_distance) {
      bool is_stale = timestamp - previous_waypoint_->time > kStaleWaypointGap;

      // Update PCA window with coarse displacement (between waypoints)
      if (!is_stale) {
        displacements_[displacement_index_] = displacement;
        displacement_index_ = (displacement_index_ + 1) % kLinearityWindowSize;
        if (displacement_count_ < kLinearityWindowSize) {
          ++displacement_count_;
        }
      } else {
        // Stale waypoint chain; clear PCA history
        displacement_index_ = 0;
        displacement_count_ = 0;
      }

      float linearity = ComputeLinearity();

      if (!is_stale && second_previous_waypoint_) {
        gfx::Vector2dF previous_displacement =
            previous_waypoint_->position - *second_previous_waypoint_;
        accumulated_degrees_ +=
            AngleBetween(previous_displacement, displacement) * linearity;
      }
      if (is_stale) {
        second_previous_waypoint_.reset();
      } else {
        second_previous_waypoint_ = previous_waypoint_->position;
      }
      previous_waypoint_ = Waypoint{position_in_dips, timestamp};
    }
  }
  // Trigger check
  if (accumulated_degrees_ >= params_.threshold_degrees) {
    Reset();
    return true;
  }
  return false;
}

void WiggleDetectorImpl::Reset() {
  previous_waypoint_.reset();
  second_previous_waypoint_.reset();
  accumulated_degrees_ = 0.0f;
  last_sample_time_.reset();
  displacement_index_ = 0;
  displacement_count_ = 0;
}

// Looks at the last few (kLinearityWindowSize) hops from waypoint to waypoint
// and checks whether they all go back and forth along the same line. Returns 1
// if they do (a wiggle) and close to 0 if they go every which way (like
// circles). Returns 1 until there are enough hops.
float WiggleDetectorImpl::ComputeLinearity() const {
  if (displacement_count_ < kLinearityWindowSize) {
    return 1.0f;
  }

  double sum_x = 0.0;
  double sum_y = 0.0;
  double sum_xx = 0.0;
  double sum_yy = 0.0;
  double sum_xy = 0.0;
  for (const gfx::Vector2dF& d : displacements_) {
    double x = d.x();
    double y = d.y();
    sum_x += x;
    sum_y += y;
    sum_xx += x * x;
    sum_yy += y * y;
    sum_xy += x * y;
  }

  constexpr double kCount = kLinearityWindowSize;
  double mean_x = sum_x / kCount;
  double mean_y = sum_y / kCount;
  double cov_xx_d = sum_xx / kCount - mean_x * mean_x;
  double cov_yy_d = sum_yy / kCount - mean_y * mean_y;
  double cov_xy_d = sum_xy / kCount - mean_x * mean_y;

  // Not in the Android detector: huge hops would overflow float below.
  constexpr double kMaxFloatCov = 1e18;
  if (std::abs(cov_xx_d) > kMaxFloatCov || std::abs(cov_yy_d) > kMaxFloatCov ||
      std::abs(cov_xy_d) > kMaxFloatCov) {
    double diff = cov_xx_d - cov_yy_d;
    double eigen_diff = std::hypot(diff, 2.0 * cov_xy_d);
    double trace = cov_xx_d + cov_yy_d;
    return trace > 1e-6 ? static_cast<float>(eigen_diff / trace) : 0.0f;
  }

  auto cov_xx = static_cast<float>(cov_xx_d);
  auto cov_yy = static_cast<float>(cov_yy_d);
  auto cov_xy = static_cast<float>(cov_xy_d);

  float diff = cov_xx - cov_yy;
  float eigen_diff = std::sqrt(diff * diff + 4.0f * cov_xy * cov_xy);
  float trace = cov_xx + cov_yy;
  return trace > 1e-6f ? eigen_diff / trace : 0.0f;
}

}  // namespace glic
