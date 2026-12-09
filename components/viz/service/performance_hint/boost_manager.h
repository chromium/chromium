// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_VIZ_SERVICE_PERFORMANCE_HINT_BOOST_MANAGER_H_
#define COMPONENTS_VIZ_SERVICE_PERFORMANCE_HINT_BOOST_MANAGER_H_

#include <optional>

#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "components/viz/service/performance_hint/hint_session.h"

namespace base {
class TickClock;
}  // namespace base

namespace viz {

class VIZ_SERVICE_EXPORT BoostManager {
 public:
  BoostManager();
  ~BoostManager();

  // Duration of uninterrupted passive video required before entering
  // power-efficiency mode, and before re-entering after a boost.
  static constexpr base::TimeDelta kPassiveVideoDebounce = base::Seconds(2);
  // Relax ADPF target duration only for video slower than 50 fps (interval >
  // 20 ms) so 60+ fps video preserves full GPU headroom before latch.
  static constexpr base::TimeDelta kMinRelaxedVideoInterval = base::Hertz(50);
  // Cap the relaxed ADPF target duration at 75% of a 24 fps frame (~31.25 ms,
  // matching the lowest common video frame rate of 23.976/24 fps).
  static constexpr base::TimeDelta kMaxRelaxedTargetDuration =
      base::Hertz(24) * 3 / 4;

  // Recalculate an actual frame duration based on the current boost type.
  // If the boost type = kDefault, it returns the |actual_duration|
  // without any changes.
  // If the boost type = kWakeUpBoost, it returns a fictitious duration that
  // is greater than |target_duration|, to emulate the behavior where a frame
  // was missed.
  base::TimeDelta GetFrameDuration(
      base::TimeDelta target_duration,
      base::TimeDelta actual_duration,
      base::TimeTicks draw_start,
      HintSession::BoostType preferable_boost_type);

  // Updates the power-efficiency state machine with the current frame's
  // passive video interval (populated only while playing a single passive
  // video in page-fullscreen mode; std::nullopt resets the state machine).
  // Reads `tick_clock_->NowTicks()` lazily only while entering or awaiting
  // debounce.
  void UpdatePassiveVideo(std::optional<base::TimeDelta> video_interval);

  // Immediately exits power-efficiency mode and resets the debounce window in
  // response to an ADPF WakeUp() or NotifyWorkloadIncrease() boost.
  void OnBoost();

  // Records the normal (interactive) ADPF target duration and returns the
  // effective target duration for the current power-efficiency state.
  base::TimeDelta SetBaseTargetDuration(base::TimeDelta base_target);

  // Returns the effective target duration for the current state: relaxed for
  // low-fps passive video when active, or `base_target_duration_` otherwise.
  base::TimeDelta GetTargetDuration() const;

  void SetTickClockForTesting(const base::TickClock* tick_clock);

 private:
  enum class PowerEfficiencyState {
    kNormal,
    kPendingPowerEfficiency,
    kPowerEfficient,
  };

  void ResetPowerEfficiencyState();

  raw_ptr<const base::TickClock> tick_clock_;
  base::TimeTicks pending_since_;
  base::TimeDelta base_target_duration_;
  std::optional<base::TimeDelta> passive_video_interval_;
  PowerEfficiencyState state_ = PowerEfficiencyState::kNormal;
};

}  // namespace viz

#endif  // COMPONENTS_VIZ_SERVICE_PERFORMANCE_HINT_BOOST_MANAGER_H_
