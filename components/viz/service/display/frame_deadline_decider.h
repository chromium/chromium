// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_VIZ_SERVICE_DISPLAY_FRAME_DEADLINE_DECIDER_H_
#define COMPONENTS_VIZ_SERVICE_DISPLAY_FRAME_DEADLINE_DECIDER_H_

#include <optional>

#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "components/viz/common/features.h"
#include "components/viz/common/frame_sinks/begin_frame_args.h"
#include "components/viz/service/viz_service_export.h"

namespace base {
class TickClock;
}  // namespace base

namespace viz {

class VIZ_SERVICE_EXPORT FrameDeadlineDecider {
 public:
  // Input latency beyond this threshold is perceptible to the user.
  static constexpr base::TimeDelta kPerceptibleLatencyThreshold =
      base::Milliseconds(100);

  // Generates a process-scoped Perfetto flow ID for frame deadline selection
  // tracking. Uses the top 8 bits for a constant tag (0xFD for Frame Deadline)
  // and the lower 56 bits for the microsecond timestamp.
  static constexpr uint64_t GetTraceFlowId(base::TimeDelta frame_time) {
    constexpr uint64_t kFrameDeadlineTag = 0xFDULL << 56;
    constexpr uint64_t kFrameTimeBitMask = 0x00FFFFFFFFFFFFFFULL;
    static_assert((kFrameDeadlineTag & kFrameTimeBitMask) == 0ULL);
    return kFrameDeadlineTag |
           (static_cast<uint64_t>(frame_time.InMicroseconds()) &
            kFrameTimeBitMask);
  }

  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  // LINT.IfChange(SelectionReason)
  enum class SelectionReason {
    kPlatformPreferred = 0,
    kOngoingSequence = 1,
    // Chrome preferred deadline was found in possible deadlines and we didn't
    // have to fall back to OS preferred due to various reasons when starting a
    // new sequence.
    kChromePreferredNewSequence = 2,
    // Fallback to OS preferred because no deadline exists with present delta <=
    // target present delta.
    kOsPreferredNoDeadlineWithinTarget = 3,
    // Fallback to OS preferred because Chrome preferred is sooner than OS
    // preferred.
    kOsPreferredChromePreferredSooner = 4,
    // Earliest achievable deadline selected for a low-latency frame.
    kLowLatency = 5,
    kMaxValue = kLowLatency,
  };
  // LINT.ThenChange(
  // //base/tracing/protos/chrome_track_event.proto:SelectionReason,
  // //tools/metrics/histograms/metadata/gpu/enums.xml:FrameDeadlineDeciderSelectionReason)

  struct QueryResult {
    size_t deadline_index;
    // Pre-adjustment deadline index before `kSelectFutureFrameDeadline` shifts
    // `deadline_index` past an already-submitted latch slot. Preserved so
    // `CommitDeadline()` anchors ongoing custom-deadline sequences on the
    // policy slot while recording `latch_delta` from `deadline_index`.
    std::optional<size_t> unadjusted_deadline_index;
    SelectionReason reason;
    // Absent for normal buffered selections. Present for low-latency
    // selections: 0 on a direct low-latency draw, or incremented on each
    // consecutive non-low-latency hysteresis hold draw.
    std::optional<int> low_latency_hold_draws;

    bool is_low_latency_selection() const {
      return low_latency_hold_draws.has_value();
    }
  };

  explicit FrameDeadlineDecider(bool use_platform_preferred_deadlines);
  ~FrameDeadlineDecider();

  void NotifyMinSupportedVsyncInterval(base::TimeDelta min_vsync_interval);

  FrameDeadlineDecider(const FrameDeadlineDecider&) = delete;
  FrameDeadlineDecider& operator=(const FrameDeadlineDecider&) = delete;

  // Returns the platform-preferred deadline index, shifted by
  // `vsync_subsampling_factor - 1` when VSync subsampling is active
  // (`vsync_subsampling_factor > 1`) and the OS-preferred latch deadline is
  // shorter than `vsync_interval`.
  static size_t GetPlatformPreferredDeadlineIndex(
      const PossibleDeadlines& possible_deadlines,
      base::TimeDelta vsync_interval,
      int vsync_subsampling_factor);

  // Queries the best deadline index without modifying internal state. This is
  // safe to call multiple times or from const methods. `prefers_low_latency`
  // is true when a root or low-latency child surface damaged the frame, and
  // `has_active_low_latency_surface` is true when any visible direct child
  // surface still prefers low latency.
  QueryResult QueryDeadline(const PossibleDeadlines& possible_deadlines,
                            base::TimeDelta vsync_interval,
                            int max_allowed_buffers,
                            base::TimeTicks frame_time,
                            std::optional<base::TimeTicks> earliest_input_time,
                            bool is_handling_interaction,
                            bool prefers_low_latency,
                            bool has_active_low_latency_surface,
                            int vsync_subsampling_factor = 1) const;

  // Commits a deadline previously evaluated by QueryDeadline after the frame
  // swaps, updating sequence state, UMA, and trace events.
  // `prefers_low_latency` and `has_active_low_latency_surface` must match the
  // values passed to `QueryDeadline()` for the same frame.
  void CommitDeadline(const PossibleDeadlines& possible_deadlines,
                      base::TimeDelta vsync_interval,
                      int max_allowed_buffers,
                      base::TimeTicks frame_time,
                      bool is_handling_interaction,
                      const QueryResult& result,
                      bool prefers_low_latency,
                      bool has_active_low_latency_surface);

  // Called when the display becomes invisible.
  void OnDisplayInvisible();

  // Returns true when low-latency selection is active for a frame at
  // `frame_time`, either directly via `prefers_low_latency` or via exit
  // hysteresis.
  bool ShouldPreferLowLatency(base::TimeTicks frame_time,
                              bool is_handling_interaction,
                              bool prefers_low_latency,
                              bool has_active_low_latency_surface) const;

  void SetStrategyForTesting(
      features::FrameDeadlineDeciderSequenceStrategy strategy) {
    strategy_ = strategy;
  }
  void SetTickClockForTesting(const base::TickClock* tick_clock);

 private:
  QueryResult QueryDeadlineInternal(
      const PossibleDeadlines& possible_deadlines,
      base::TimeDelta vsync_interval,
      int max_allowed_buffers,
      base::TimeTicks frame_time,
      std::optional<base::TimeTicks> earliest_input_time,
      bool is_handling_interaction,
      bool prefers_low_latency,
      bool has_active_low_latency_surface,
      int vsync_subsampling_factor) const;
  size_t SelectEarliestAchievableDeadline(
      const PossibleDeadlines& possible_deadlines,
      base::TimeDelta vsync_interval,
      base::TimeTicks frame_time) const;
  size_t ApplySelectFutureFrameDeadline(
      const PossibleDeadlines& possible_deadlines,
      size_t selected_index,
      base::TimeDelta vsync_interval,
      base::TimeTicks frame_time) const;
  base::TimeTicks GetLastTargetedLatchTime() const;
  bool IsLowLatencyCapExceeded(base::TimeTicks frame_time) const;
  bool ShouldResetLowLatencyCap(base::TimeTicks frame_time,
                                bool has_active_low_latency_surface) const;
  std::optional<int> ComputeLowLatencyHoldDraws(
      base::TimeTicks frame_time,
      bool is_handling_interaction,
      bool prefers_low_latency,
      bool has_active_low_latency_surface) const;
  bool IsPartOfOngoingFrameSequence(base::TimeTicks frame_time,
                                    bool is_handling_interaction,
                                    bool is_low_latency_sequence) const;

  size_t FindClosestDeadlineByPresentation(
      const PossibleDeadlines& possible_deadlines,
      base::TimeDelta vsync_interval,
      int max_allowed_buffers) const;
  // Selects the closest sustainable deadline candidate tracking the OS
  // preferred presentation delta plus the initial sequence offset
  // (os_preferred_delta + offset). This avoids progressive deadline drift
  // caused by VSync jitter or OS latch phase shifts while bounding candidate
  // selection by buffer sustainability (max_allowed_buffers *
  // min_vsync_interval + 1ms).
  size_t SelectDeadlineOsPreferredLocking(
      const PossibleDeadlines& possible_deadlines,
      base::TimeDelta vsync_interval,
      int max_allowed_buffers) const;

  // Selects the deadline candidate minimizing difference against the previous
  // frame's absolute presentation delta without sustainability bounds.
  size_t SelectDeadlinePresentationDeltaLocking(
      const PossibleDeadlines& possible_deadlines) const;
  void RecordSelectedSustainableDeadlineHistogram(
      base::TimeDelta selected_present_delta,
      base::TimeDelta vsync_interval,
      int max_allowed_buffers) const;

  struct FrameSequenceState {
    base::TimeDelta present_delta;
    base::TimeDelta latch_delta;
    base::TimeDelta os_preferred_offset;
    size_t deadline_index = 0;
    base::TimeTicks last_frame_time;
    // Absent for normal buffered sequences. Present for low-latency sequences:
    // 0 on a direct low-latency draw, or incremented on each consecutive
    // non-low-latency hysteresis hold draw.
    std::optional<int> low_latency_hold_draws;
    bool is_interaction_active = false;
  };

  std::optional<FrameSequenceState> frame_sequence_state_;
  // Start of the current continuous low-latency request window and whether it
  // belongs to an active low-latency child surface (false for root-only draws).
  base::TimeTicks low_latency_cap_start_time_;
  bool low_latency_cap_has_active_surface_ = false;
  std::optional<base::TimeDelta> min_supported_vsync_interval_;
  const base::TimeDelta max_non_interactive_idle_duration_;
  const base::TimeDelta max_interactive_idle_duration_;
  features::FrameDeadlineDeciderSequenceStrategy strategy_ =
      features::FrameDeadlineDeciderSequenceStrategy::kOsPreferredDeltaLocking;
  const bool enable_low_latency_ = false;
  const bool use_platform_preferred_deadlines_;
  raw_ptr<const base::TickClock> tick_clock_;
};

}  // namespace viz

#endif  // COMPONENTS_VIZ_SERVICE_DISPLAY_FRAME_DEADLINE_DECIDER_H_
