// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/viz/service/performance_hint/boost_manager.h"

#include <algorithm>

#include "base/check.h"
#include "base/check_is_test.h"
#include "base/feature_list.h"
#include "base/notreached.h"
#include "base/time/default_tick_clock.h"
#include "base/time/tick_clock.h"
#include "components/viz/common/features.h"

namespace viz {
namespace {
using BoostType = HintSession::BoostType;
}

BoostManager::BoostManager()
    : tick_clock_(base::DefaultTickClock::GetInstance()) {}

BoostManager::~BoostManager() = default;

base::TimeDelta BoostManager::GetFrameDuration(
    base::TimeDelta target_duration,
    base::TimeDelta actual_duration,
    base::TimeTicks draw_start,
    BoostType preferable_boost_type) {
  switch (preferable_boost_type) {
    case BoostType::kDefault:
      return actual_duration;
    case BoostType::kWakeUpBoost:
      return target_duration * 1.5;
  }
  NOTREACHED();
}

// Called on each swapped frame; `video_interval` is populated only while
// playing a single passive video in page-fullscreen mode (see
// Display::DrawAndSwap) and is std::nullopt otherwise.
void BoostManager::UpdatePassiveVideo(
    std::optional<base::TimeDelta> video_interval) {
  if (!video_interval.has_value() ||
      !base::FeatureList::IsEnabled(
          features::kAdpfRelaxFrameDeadlineOnFullscreenVideo)) {
    ResetPowerEfficiencyState();
    return;
  }

  DCHECK(video_interval->is_positive() && !video_interval->is_max());

  passive_video_interval_ = video_interval;
  switch (state_) {
    case PowerEfficiencyState::kNormal:
      state_ = PowerEfficiencyState::kPendingPowerEfficiency;
      pending_since_ = tick_clock_->NowTicks();
      break;
    case PowerEfficiencyState::kPendingPowerEfficiency:
      if (tick_clock_->NowTicks() - pending_since_ >= kPassiveVideoDebounce) {
        state_ = PowerEfficiencyState::kPowerEfficient;
      }
      break;
    case PowerEfficiencyState::kPowerEfficient:
      break;
  }
}

void BoostManager::OnBoost() {
  ResetPowerEfficiencyState();
}

base::TimeDelta BoostManager::SetBaseTargetDuration(
    base::TimeDelta base_target) {
  base_target_duration_ = base_target;
  return GetTargetDuration();
}

base::TimeDelta BoostManager::GetTargetDuration() const {
  if (state_ != PowerEfficiencyState::kPowerEfficient) {
    return base_target_duration_;
  }
  DCHECK(passive_video_interval_.has_value());
  if (*passive_video_interval_ <= kMinRelaxedVideoInterval) {
    return base_target_duration_;
  }
  const base::TimeDelta relaxed_target =
      std::min(*passive_video_interval_ * 3 / 4, kMaxRelaxedTargetDuration);
  return std::max(base_target_duration_, relaxed_target);
}

void BoostManager::SetTickClockForTesting(const base::TickClock* tick_clock) {
  CHECK_IS_TEST();
  DCHECK(tick_clock);
  tick_clock_ = tick_clock;
}

void BoostManager::ResetPowerEfficiencyState() {
  state_ = PowerEfficiencyState::kNormal;
  pending_since_ = base::TimeTicks();
  passive_video_interval_ = std::nullopt;
}

}  // namespace viz
