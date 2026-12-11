// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/viz/service/display/frame_deadline_decider.h"

#include <algorithm>

#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/metrics/histogram_macros.h"
#include "base/rand_util.h"
#include "base/time/default_tick_clock.h"
#include "base/time/tick_clock.h"
#include "base/trace_event/typed_macros.h"
#include "base/tracing/protos/chrome_track_event.pbzero.h"
#include "build/build_config.h"
#include "components/viz/common/constants.h"
#include "components/viz/common/features.h"
#include "third_party/perfetto/include/perfetto/tracing/track_event_args.h"

namespace viz {
namespace {

// Minimum CPU-to-latch headroom required to target a pre-OS-preferred VSync
// slot. Filters out near-zero slot-0 latch deltas (e.g. 10us) while bounded by
// `os_preferred_index` and monitored via `ReadyAfterTargetLatch` and scroll
// jank guardrails when GPU composition runs longer during heavy raster.
constexpr base::TimeDelta kMinLatchHeadroom = base::Microseconds(1500);

// Holds low-latency mode across up to 2 consecutive non-low-latency draws
// within the non-interactive idle window so brief updates from other surfaces
// do not ping-pong.
constexpr int kMaxLowLatencyHysteresisHoldDraws = 2;

// Display-idle gap that resets an untripped low-latency safety-cap window
// between consecutive page loads.
constexpr base::TimeDelta kLowLatencyCapIdleResetDuration = base::Seconds(3);

base::TimeDelta ComputeLatchSlotTolerance(
    base::TimeDelta vsync_interval,
    std::optional<base::TimeDelta> min_supported_vsync_interval) {
  return std::min(vsync_interval,
                  min_supported_vsync_interval.value_or(vsync_interval)) /
         2;
}

bool IsLatchSlotAvailable(base::TimeTicks latch_time,
                          base::TimeTicks min_latch_time,
                          base::TimeTicks last_targeted_latch_time,
                          base::TimeDelta slot_tolerance) {
  return latch_time >= min_latch_time &&
         (last_targeted_latch_time.is_null() ||
          latch_time > last_targeted_latch_time + slot_tolerance);
}

// Each VSync's `possible_deadlines` map to overlapping SurfaceFlinger latch
// times; targeting an already-submitted latch time enqueues for a later slot.
// Scans `[start_index, max_index_inclusive]` for the first slot that satisfies
// `min_latch_time` and clears `last_targeted_latch_time` by `slot_tolerance`.
std::optional<size_t> FindFirstAvailableDeadline(
    const PossibleDeadlines& possible_deadlines,
    size_t start_index,
    size_t max_index_inclusive,
    base::TimeTicks frame_time,
    base::TimeTicks min_latch_time,
    base::TimeTicks last_targeted_latch_time,
    base::TimeDelta slot_tolerance) {
  for (size_t i = start_index; i <= max_index_inclusive; ++i) {
    const base::TimeTicks latch_time =
        frame_time + possible_deadlines.GetDeadlineByIndex(i).latch_delta;
    if (IsLatchSlotAvailable(latch_time, min_latch_time,
                             last_targeted_latch_time, slot_tolerance)) {
      return i;
    }
  }
  return std::nullopt;
}

}  // namespace

FrameDeadlineDecider::FrameDeadlineDecider(
    bool use_platform_preferred_deadlines)
    : max_non_interactive_idle_duration_(
#if BUILDFLAG(IS_ANDROID)
          features::kAndroidCustomFrameDeadlineMaxNonInteractiveIdleDuration
              .Get()
#else
          base::Milliseconds(50)
#endif
              ),
      max_interactive_idle_duration_(
#if BUILDFLAG(IS_ANDROID)
          features::kAndroidCustomFrameDeadlineMaxInteractionIdleDuration.Get()
#else
          base::Seconds(3)
#endif
              ),
#if BUILDFLAG(IS_ANDROID)
      strategy_(features::kAndroidCustomFrameDeadlineSequenceStrategy.Get()),
      enable_low_latency_(
          !use_platform_preferred_deadlines &&
          features::kAndroidCustomFrameDeadlineEnableNavigationLowLatency
              .Get()),
#endif
      use_platform_preferred_deadlines_(use_platform_preferred_deadlines),
      tick_clock_(base::DefaultTickClock::GetInstance()) {
}

FrameDeadlineDecider::~FrameDeadlineDecider() = default;

void FrameDeadlineDecider::NotifyMinSupportedVsyncInterval(
    base::TimeDelta min_vsync_interval) {
  min_supported_vsync_interval_ = min_vsync_interval;
}

// static
size_t FrameDeadlineDecider::GetPlatformPreferredDeadlineIndex(
    const PossibleDeadlines& possible_deadlines,
    base::TimeDelta vsync_interval,
    int vsync_subsampling_factor) {
  CHECK(!possible_deadlines.empty());
  if (vsync_subsampling_factor > 1) {
    // Frame timelines are spaced by the pacesetter VSync period P, while
    // `vsync_interval` is the subsampled interval N * P. If the OS-preferred
    // timeline latches sooner than `vsync_interval` (e.g. 6.5ms or 8.33ms for
    // a 120Hz pacesetter), shift by N - 1 entries so the app gets the extra
    // (N - 1) * P of work budget without overshooting when SF's app work
    // duration is < 1 * P. If the OS-preferred timeline already covers
    // `vsync_interval` (e.g. devices with 16.6ms app work duration at 120Hz),
    // keep it to avoid adding unnecessary latency.
    constexpr base::TimeDelta kLatchTolerance = base::Microseconds(500);
    if (possible_deadlines.GetOSPreferredDeadline().latch_delta +
            kLatchTolerance <
        vsync_interval) {
      const size_t target_index = possible_deadlines.os_preferred_index() +
                                  vsync_subsampling_factor - 1;
      return std::min(target_index, possible_deadlines.size() - 1);
    }
  }
  return possible_deadlines.os_preferred_index();
}

FrameDeadlineDecider::QueryResult FrameDeadlineDecider::QueryDeadline(
    const PossibleDeadlines& possible_deadlines,
    base::TimeDelta vsync_interval,
    int max_allowed_buffers,
    base::TimeTicks frame_time,
    std::optional<base::TimeTicks> earliest_input_time,
    bool is_handling_interaction,
    bool prefers_low_latency,
    bool has_active_low_latency_surface,
    int vsync_subsampling_factor) const {
  CHECK(!possible_deadlines.empty());

  QueryResult result = QueryDeadlineInternal(
      possible_deadlines, vsync_interval, max_allowed_buffers, frame_time,
      earliest_input_time, is_handling_interaction, prefers_low_latency,
      has_active_low_latency_surface, vsync_subsampling_factor);

  // Checked dynamically rather than cached because tests enable this feature
  // after constructing DisplayScheduler.
  if (!result.is_low_latency_selection() &&
      base::FeatureList::IsEnabled(features::kSelectFutureFrameDeadline)) {
    const size_t adjusted_index = ApplySelectFutureFrameDeadline(
        possible_deadlines, result.deadline_index, vsync_interval, frame_time);
    if (adjusted_index != result.deadline_index) {
      result.unadjusted_deadline_index = result.deadline_index;
      result.deadline_index = adjusted_index;
    }
  }
  return result;
}

void FrameDeadlineDecider::CommitDeadline(
    const PossibleDeadlines& possible_deadlines,
    base::TimeDelta vsync_interval,
    int max_allowed_buffers,
    base::TimeTicks frame_time,
    bool is_handling_interaction,
    const QueryResult& result,
    bool prefers_low_latency,
    bool has_active_low_latency_surface) {
  CHECK_LT(result.deadline_index, possible_deadlines.size());
  const size_t sequence_index =
      result.unadjusted_deadline_index.value_or(result.deadline_index);
  CHECK_LT(sequence_index, possible_deadlines.size());
  TRACE_EVENT_BEGIN("toplevel,graphics.pipeline,viz", "SelectedDeadline",
                    perfetto::TerminatingFlow::ProcessScoped(
                        GetTraceFlowId(frame_time.since_origin())));

  const auto& selected_deadline =
      possible_deadlines.GetDeadlineByIndex(result.deadline_index);
  const auto& sequence_deadline =
      possible_deadlines.GetDeadlineByIndex(sequence_index);
  const auto& os_preferred_deadline =
      possible_deadlines.GetOSPreferredDeadline();
  if (enable_low_latency_) {
    if (ShouldResetLowLatencyCap(frame_time, has_active_low_latency_surface)) {
      low_latency_cap_start_time_ = base::TimeTicks();
      low_latency_cap_has_active_surface_ = false;
    }
    if (prefers_low_latency) {
      if (low_latency_cap_start_time_.is_null() &&
          result.is_low_latency_selection()) {
        low_latency_cap_start_time_ = frame_time;
        low_latency_cap_has_active_surface_ = has_active_low_latency_surface;
      }
    } else if (!result.is_low_latency_selection() &&
               !has_active_low_latency_surface) {
      low_latency_cap_start_time_ = base::TimeTicks();
      low_latency_cap_has_active_surface_ = false;
    }
  }
  frame_sequence_state_ = FrameSequenceState{
      .present_delta = sequence_deadline.present_delta,
      .latch_delta = selected_deadline.latch_delta,
      .os_preferred_offset =
          sequence_deadline.present_delta - os_preferred_deadline.present_delta,
      .deadline_index = sequence_index,
      .last_frame_time = frame_time,
      .low_latency_hold_draws = result.low_latency_hold_draws,
      .is_interaction_active = is_handling_interaction,
  };
  if (base::ShouldRecordSubsampledMetric(0.01)) {
    UMA_HISTOGRAM_ENUMERATION("Viz.FrameDeadlineDecider.SelectionReason3",
                              result.reason);
    RecordSelectedSustainableDeadlineHistogram(
        sequence_deadline.present_delta, vsync_interval, max_allowed_buffers);
  }
  TRACE_EVENT_END(
      "toplevel,graphics.pipeline,viz", [&](perfetto::EventContext ctx) {
        auto* data = ctx.event<perfetto::protos::pbzero::ChromeTrackEvent>()
                         ->set_frame_deadline_decider();
        // Increment the C++ SelectionReason enum value by 1 to map to the proto
        // enum, because the proto enum reserves 0 for
        // SELECTION_REASON_UNSPECIFIED.
        data->set_selection_reason(
            static_cast<
                perfetto::protos::pbzero::FrameDeadlineDecider_SelectionReason>(
                static_cast<int>(result.reason) + 1));
        if (result.is_low_latency_selection() ||
            (enable_low_latency_ && prefers_low_latency)) {
          data->set_client_requested_low_latency(enable_low_latency_ &&
                                                 prefers_low_latency);
        }
        auto* timeline = data->set_chrome_preferred_frame_timeline();
        sequence_deadline.SetTraceTimelineData(*timeline);
      });
}

void FrameDeadlineDecider::OnDisplayInvisible() {
  frame_sequence_state_.reset();
  low_latency_cap_start_time_ = base::TimeTicks();
  low_latency_cap_has_active_surface_ = false;
}

bool FrameDeadlineDecider::ShouldPreferLowLatency(
    base::TimeTicks frame_time,
    bool is_handling_interaction,
    bool prefers_low_latency,
    bool has_active_low_latency_surface) const {
  return ComputeLowLatencyHoldDraws(frame_time, is_handling_interaction,
                                    prefers_low_latency,
                                    has_active_low_latency_surface)
      .has_value();
}

void FrameDeadlineDecider::SetTickClockForTesting(
    const base::TickClock* tick_clock) {
  tick_clock_ = tick_clock ? tick_clock : base::DefaultTickClock::GetInstance();
}

FrameDeadlineDecider::QueryResult FrameDeadlineDecider::QueryDeadlineInternal(
    const PossibleDeadlines& possible_deadlines,
    base::TimeDelta vsync_interval,
    int max_allowed_buffers,
    base::TimeTicks frame_time,
    std::optional<base::TimeTicks> earliest_input_time,
    bool is_handling_interaction,
    bool prefers_low_latency,
    bool has_active_low_latency_surface,
    int vsync_subsampling_factor) const {
  if (vsync_subsampling_factor > 1) {
    return {.deadline_index = GetPlatformPreferredDeadlineIndex(
                possible_deadlines, vsync_interval, vsync_subsampling_factor),
            .reason = SelectionReason::kPlatformPreferred};
  }
  if (use_platform_preferred_deadlines_) {
    return {.deadline_index = possible_deadlines.os_preferred_index(),
            .reason = SelectionReason::kPlatformPreferred};
  }

  const std::optional<int> low_latency_hold_draws = ComputeLowLatencyHoldDraws(
      frame_time, is_handling_interaction, prefers_low_latency,
      has_active_low_latency_surface);
  if (low_latency_hold_draws.has_value()) {
    // Re-evaluate earliest achievable slot on every low-latency frame so a
    // colliding entry after a buffered draw drops back to slot 0 as soon as
    // the queued latch clears.
    return {
        .deadline_index = SelectEarliestAchievableDeadline(
            possible_deadlines, vsync_interval, frame_time),
        .reason = SelectionReason::kLowLatency,
        .low_latency_hold_draws = low_latency_hold_draws,
    };
  }

  if (IsPartOfOngoingFrameSequence(frame_time, is_handling_interaction,
                                   /*is_low_latency_sequence=*/false)) {
    return {.deadline_index = FindClosestDeadlineByPresentation(
                possible_deadlines, vsync_interval, max_allowed_buffers),
            .reason = SelectionReason::kOngoingSequence};
  }

  int presentation_offset = 0;
#if BUILDFLAG(IS_ANDROID)
  presentation_offset =
      features::kAndroidCustomFrameDeadlinePresentationOffset.Get();
#endif  // BUILDFLAG(IS_ANDROID)

  // num_buffers * vsync_interval is the maximum presentation interval we would
  // want to target. Since going beyond this threshold means frames would now
  // start stalling for long time, waiting for buffers to be freed. Thus,
  // `presentation_offset` is expected to be non-positive (<= 0).
  int target_present_multiplier = max_allowed_buffers + presentation_offset;
  CHECK_GT(target_present_multiplier, 0);
  base::TimeDelta target_present_delta =
      target_present_multiplier * vsync_interval;

  // Always cap custom presentation deltas so that an imminent switch to
  // higher refresh rates never exceeds the display's maximum sustainable
  // presentation delta.
  base::TimeDelta min_interval_presentation_cap =
      min_supported_vsync_interval_.has_value()
          ? max_allowed_buffers * (*min_supported_vsync_interval_)
          : base::TimeDelta::Max();
  target_present_delta =
      std::min(target_present_delta, min_interval_presentation_cap);

  if (earliest_input_time.has_value()) {
    // The earliest input time can be in the future relative to frame_time
    // in cases like WaitForLateScroll where we wait for input events to
    // arrive after the begin frame is sent. Clamp to 0 in such cases.
    const base::TimeDelta input_delta =
        std::max(base::TimeDelta(), frame_time - *earliest_input_time);
    // We subtract 1.25 * vsync_interval from the perceptible latency threshold
    // to allow a safety buffer for potential OS side frame jank.
    const base::TimeDelta latency_cap =
        kPerceptibleLatencyThreshold - vsync_interval - (vsync_interval / 4);
    const base::TimeDelta max_present_delta = latency_cap - input_delta;
    if (max_present_delta < target_present_delta) {
      // Reduce target presentation delta to pull the deadline earlier and
      // satisfy the perceptible input-latency threshold constraints.
      target_present_delta = max_present_delta;
    }
  }

  auto it = std::upper_bound(
      possible_deadlines.deadlines().begin(),
      possible_deadlines.deadlines().end(), target_present_delta,
      [](base::TimeDelta target, const PossibleDeadline& deadline) {
        return target < deadline.present_delta;
      });

  if (it != possible_deadlines.deadlines().begin()) {
    --it;
  }

  const size_t chrome_preferred_index =
      std::distance(possible_deadlines.deadlines().begin(), it);
  const PossibleDeadline& chrome_preferred_deadline = *it;

  QueryResult result{.deadline_index = chrome_preferred_index,
                     .reason = SelectionReason::kChromePreferredNewSequence};
  if (chrome_preferred_deadline.present_delta > target_present_delta) {
    result.deadline_index = possible_deadlines.os_preferred_index();
    result.reason = SelectionReason::kOsPreferredNoDeadlineWithinTarget;
  } else if (chrome_preferred_deadline.present_delta <
             possible_deadlines.GetOSPreferredDeadline().present_delta) {
    // Fallback to os preferred deadline instead of reducing the preferred
    // deadline. We are not sure if this would actually happen in field.
    result.deadline_index = possible_deadlines.os_preferred_index();
    result.reason = SelectionReason::kOsPreferredChromePreferredSooner;
  }

  return result;
}

size_t FrameDeadlineDecider::SelectEarliestAchievableDeadline(
    const PossibleDeadlines& possible_deadlines,
    base::TimeDelta vsync_interval,
    base::TimeTicks frame_time) const {
  const size_t max_index = possible_deadlines.os_preferred_index();
  const base::TimeTicks min_latch_time =
      tick_clock_->NowTicks() + kMinLatchHeadroom;
  const base::TimeTicks last_targeted_latch_time = GetLastTargetedLatchTime();
  const base::TimeDelta slot_tolerance =
      ComputeLatchSlotTolerance(vsync_interval, min_supported_vsync_interval_);

  if (std::optional<size_t> earliest = FindFirstAvailableDeadline(
          possible_deadlines, /*start_index=*/0, max_index, frame_time,
          min_latch_time, last_targeted_latch_time, slot_tolerance)) {
    return *earliest;
  }

  // If `max_index` only missed `kMinLatchHeadroom` on a late CPU draw, clamp to
  // `max_index` (or the first monotonic slot clearing
  // `last_targeted_latch_time` when `max_index` collides) instead of scanning
  // into multi-VSync slots.
  return FindFirstAvailableDeadline(possible_deadlines, max_index,
                                    possible_deadlines.size() - 1, frame_time,
                                    /*min_latch_time=*/base::TimeTicks::Min(),
                                    last_targeted_latch_time, slot_tolerance)
      .value_or(possible_deadlines.size() - 1);
}

// Keeps `selected_index` when its latch slot is already available (instead of
// rescanning from index 0 whenever `last_targeted_latch_time > now`), so a
// valid buffered deadline is not pulled earlier after a low-latency draw.
size_t FrameDeadlineDecider::ApplySelectFutureFrameDeadline(
    const PossibleDeadlines& possible_deadlines,
    size_t selected_index,
    base::TimeDelta vsync_interval,
    base::TimeTicks frame_time) const {
  const base::TimeTicks min_latch_time =
      tick_clock_->NowTicks() + kMinLatchHeadroom;
  const base::TimeTicks last_targeted_latch_time = GetLastTargetedLatchTime();
  const base::TimeDelta slot_tolerance =
      ComputeLatchSlotTolerance(vsync_interval, min_supported_vsync_interval_);
  const base::TimeTicks preferred_latch_time =
      frame_time +
      possible_deadlines.GetDeadlineByIndex(selected_index).latch_delta;
  if (IsLatchSlotAvailable(preferred_latch_time, min_latch_time,
                           last_targeted_latch_time, slot_tolerance)) {
    return selected_index;
  }
  return FindFirstAvailableDeadline(possible_deadlines, /*start_index=*/0,
                                    possible_deadlines.size() - 1, frame_time,
                                    min_latch_time, last_targeted_latch_time,
                                    slot_tolerance)
      .value_or(selected_index);
}

base::TimeTicks FrameDeadlineDecider::GetLastTargetedLatchTime() const {
  if (!frame_sequence_state_.has_value() ||
      frame_sequence_state_->last_frame_time.is_null()) {
    return base::TimeTicks();
  }
  return frame_sequence_state_->last_frame_time +
         frame_sequence_state_->latch_delta;
}

bool FrameDeadlineDecider::IsLowLatencyCapExceeded(
    base::TimeTicks frame_time) const {
#if BUILDFLAG(IS_ANDROID)
  return !low_latency_cap_start_time_.is_null() && !frame_time.is_null() &&
         (frame_time - low_latency_cap_start_time_) >=
             kAndroidCustomFrameDeadlineNavigationMaxHoldDuration;
#else
  return false;
#endif
}

bool FrameDeadlineDecider::ShouldResetLowLatencyCap(
    base::TimeTicks frame_time,
    bool has_active_low_latency_surface) const {
  if (low_latency_cap_start_time_.is_null() || frame_time.is_null()) {
    return false;
  }
  // Reset when transitioning between root-only and child-surface low-latency
  // windows so neither starves, extends, or pins the other's 10s cap.
  if (low_latency_cap_has_active_surface_ != has_active_low_latency_surface) {
    return true;
  }
  if (!frame_sequence_state_.has_value() ||
      frame_sequence_state_->last_frame_time.is_null()) {
    return false;
  }
  // Keep a tripped cap across idle gaps only while a low-latency child surface
  // remains active; otherwise a >3s display-idle gap resets it.
  return (!has_active_low_latency_surface ||
          !IsLowLatencyCapExceeded(frame_sequence_state_->last_frame_time)) &&
         (frame_time - frame_sequence_state_->last_frame_time) >
             kLowLatencyCapIdleResetDuration;
}

std::optional<int> FrameDeadlineDecider::ComputeLowLatencyHoldDraws(
    base::TimeTicks frame_time,
    bool is_handling_interaction,
    bool prefers_low_latency,
    bool has_active_low_latency_surface) const {
  if (!enable_low_latency_ || is_handling_interaction ||
      (!ShouldResetLowLatencyCap(frame_time, has_active_low_latency_surface) &&
       IsLowLatencyCapExceeded(frame_time))) {
    return std::nullopt;
  }
  // Keep an active scroll buffered if a lone browser-UI draw lands within the
  // non-interactive grace period while no child surface holds low latency.
  if (!has_active_low_latency_surface && frame_sequence_state_.has_value() &&
      frame_sequence_state_->is_interaction_active &&
      IsPartOfOngoingFrameSequence(frame_time,
                                   /*is_handling_interaction=*/false,
                                   /*is_low_latency_sequence=*/false)) {
    return std::nullopt;
  }
  if (prefers_low_latency) {
    return 0;
  }
  if (IsPartOfOngoingFrameSequence(frame_time,
                                   /*is_handling_interaction=*/false,
                                   /*is_low_latency_sequence=*/true) &&
      *frame_sequence_state_->low_latency_hold_draws <
          kMaxLowLatencyHysteresisHoldDraws) {
    return *frame_sequence_state_->low_latency_hold_draws + 1;
  }
  return std::nullopt;
}

bool FrameDeadlineDecider::IsPartOfOngoingFrameSequence(
    base::TimeTicks frame_time,
    bool is_handling_interaction,
    bool is_low_latency_sequence) const {
  if (!frame_sequence_state_.has_value() ||
      frame_sequence_state_->low_latency_hold_draws.has_value() !=
          is_low_latency_sequence) {
    return false;
  }
  // The first frame in an interaction sequence uses non-interactive idle time
  // to ensure any preceding idle gap resets the sequence state.
  const bool is_ongoing_interaction =
      is_handling_interaction && frame_sequence_state_->is_interaction_active;
  const base::TimeDelta timeout = is_ongoing_interaction
                                      ? max_interactive_idle_duration_
                                      : max_non_interactive_idle_duration_;
  const base::TimeDelta time_since_last_frame =
      frame_time - frame_sequence_state_->last_frame_time;
  return time_since_last_frame <= timeout;
}

size_t FrameDeadlineDecider::FindClosestDeadlineByPresentation(
    const PossibleDeadlines& possible_deadlines,
    base::TimeDelta vsync_interval,
    int max_allowed_buffers) const {
  switch (strategy_) {
    case features::FrameDeadlineDeciderSequenceStrategy::
        kOsPreferredDeltaLocking:
      return SelectDeadlineOsPreferredLocking(
          possible_deadlines, vsync_interval, max_allowed_buffers);
    case features::FrameDeadlineDeciderSequenceStrategy::
        kPresentationDeltaLocking:
      return SelectDeadlinePresentationDeltaLocking(possible_deadlines);
  }
}

size_t FrameDeadlineDecider::SelectDeadlineOsPreferredLocking(
    const PossibleDeadlines& possible_deadlines,
    base::TimeDelta vsync_interval,
    int max_allowed_buffers) const {
  // A deadline is sustainable if it does not exceed the maximum buffer depth
  // spanned by the display's peak refresh rate (min_supported_vsync_interval_).
  const base::TimeDelta max_sustainable_delta =
      (max_allowed_buffers *
       min_supported_vsync_interval_.value_or(vsync_interval)) +
      base::Milliseconds(1);

  // Subsequent frames in an ongoing sequence track the OS preferred deadline
  // plus the sequence offset established on the first frame. This avoids
  // progressive deadline drift during VSync jitter while seamlessly adapting
  // across refresh rate changes.
  const auto& os_preferred = possible_deadlines.GetOSPreferredDeadline();
  const base::TimeDelta target_delta =
      os_preferred.present_delta + frame_sequence_state_->os_preferred_offset;

  // Fast path: if the cached deadline index from the previous frame is still
  // valid, sustainable, and within 1ms tolerance of target_delta, reuse it.
  const size_t cached_idx = frame_sequence_state_->deadline_index;
  if (cached_idx < possible_deadlines.size()) {
    const base::TimeDelta cached_present_delta =
        possible_deadlines.GetDeadlineByIndex(cached_idx).present_delta;
    if (cached_present_delta <= max_sustainable_delta &&
        (cached_present_delta - target_delta).magnitude() <=
            base::Milliseconds(1)) {
      return cached_idx;
    }
  }

  std::optional<size_t> best_idx;
  base::TimeDelta best_diff = base::TimeDelta::Max();

  // Deadlines from Android are guaranteed to be in strictly increasing
  // chronological order.
  size_t current_idx = 0;
  for (const auto& deadline : possible_deadlines.deadlines()) {
    const size_t idx = current_idx++;
    // Since deadlines are in strictly increasing order, all subsequent
    // candidates will also exceed max_sustainable_delta.
    if (deadline.present_delta > max_sustainable_delta) {
      break;
    }
    const base::TimeDelta diff =
        (deadline.present_delta - target_delta).magnitude();
    // Since deadlines are strictly increasing, once diff stops decreasing
    // and starts growing, no subsequent deadline can be closer to target_delta.
    if (diff >= best_diff) {
      break;
    }
    best_diff = diff;
    best_idx = idx;
  }

  return best_idx.value_or(possible_deadlines.os_preferred_index());
}

size_t FrameDeadlineDecider::SelectDeadlinePresentationDeltaLocking(
    const PossibleDeadlines& possible_deadlines) const {
  // Check if the cached index is valid and within 1ms of target.
  if (frame_sequence_state_->deadline_index < possible_deadlines.size()) {
    const auto& cached_deadline = possible_deadlines.GetDeadlineByIndex(
        frame_sequence_state_->deadline_index);
    if ((cached_deadline.present_delta - frame_sequence_state_->present_delta)
            .magnitude() <= base::Milliseconds(1)) {
      return frame_sequence_state_->deadline_index;
    }
  }

  // We are trying to uphold the presentation deadline being used by the
  // previous frame in the sequence. Initializing the search with the 0th index
  // is perfectly fine for the baseline comparison.
  size_t best_index = 0;
  base::TimeDelta min_diff =
      (possible_deadlines.GetDeadlineByIndex(0).present_delta -
       frame_sequence_state_->present_delta)
          .magnitude();

  // Possible deadlines are guaranteed to be in chronological order from
  // Android.
  for (size_t i = 1; i < possible_deadlines.size(); ++i) {
    const auto& deadline = possible_deadlines.GetDeadlineByIndex(i);
    base::TimeDelta diff =
        (deadline.present_delta - frame_sequence_state_->present_delta)
            .magnitude();
    if (diff < min_diff) {
      min_diff = diff;
      best_index = i;
    }
  }
  return best_index;
}

void FrameDeadlineDecider::RecordSelectedSustainableDeadlineHistogram(
    base::TimeDelta selected_present_delta,
    base::TimeDelta vsync_interval,
    int max_allowed_buffers) const {
  // A presentation deadline is sustainable if its present delta does not exceed
  // the total time spanned by the allowed buffer queue (`max_allowed_buffers *
  // vsync_interval`). Selecting a target beyond this threshold requires
  // queueing more buffers in flight than allowed, causing multiple-vsync swap
  // throttling (`swaps throttled`) and pipeline stalls.
  const base::TimeDelta max_sustainable_delta =
      (max_allowed_buffers * vsync_interval) + base::Milliseconds(1);
  const bool is_sustainable = selected_present_delta <= max_sustainable_delta;
  UMA_HISTOGRAM_BOOLEAN("Viz.FrameDeadlineDecider.SelectedSustainableDeadline2",
                        is_sustainable);
}

}  // namespace viz
