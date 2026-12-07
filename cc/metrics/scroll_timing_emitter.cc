// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "cc/metrics/scroll_timing_emitter.h"

#include <algorithm>
#include <memory>
#include <utility>
#include <variant>

#include "base/check.h"
#include "base/notreached.h"
#include "base/types/optional_util.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"

namespace cc {

namespace {

ui::ScrollInputType ToScrollInputType(
    ScrollEventMetrics::ScrollType scroll_type) {
  switch (scroll_type) {
    case ScrollEventMetrics::ScrollType::kTouchscreen:
      return ui::ScrollInputType::kTouchscreen;
    case ScrollEventMetrics::ScrollType::kWheel:
      return ui::ScrollInputType::kWheel;
    case ScrollEventMetrics::ScrollType::kAutoscroll:
      return ui::ScrollInputType::kAutoscroll;
    case ScrollEventMetrics::ScrollType::kScrollbar:
      return ui::ScrollInputType::kScrollbar;
  }
  NOTREACHED();
}

}  // namespace

ScrollTimingEmitter::ScrollTimingEmitter() = default;

ScrollTimingEmitter::~ScrollTimingEmitter() = default;

void ScrollTimingEmitter::ProcessTimeline(
    const ScrollJankV4Frame::Timeline& timeline,
    const EventMetrics::List& events_metrics) {
  for (const ScrollJankV4Frame& frame : timeline) {
    ProcessFrame(frame, events_metrics);
  }
}

void ScrollTimingEmitter::ProcessAnimatedScrollMovement(
    base::span<const ElementId> animated_scroll_element_ids,
    base::TimeTicks presentation_ts) {
  if (CanAnimatedMovementExtendActiveSegment(animated_scroll_element_ids)) {
    active_segment_->AddMovementPresentation(presentation_ts);
  }
}

bool ScrollTimingEmitter::CanExtendActiveSegment(
    const EventMetricsSet& events_metrics) const {
  if (!active_segment_.has_value()) {
    return false;
  }

  const auto can_extend = [&](const EventMetrics::List& events) {
    for (const auto& event : events) {
      const ScrollUpdateEventMetrics* update = event->AsScrollUpdate();
      if (update &&
          update->scroll_begin_arrival_timestamp() ==
              active_segment_->scroll_id &&
          !update->applied_scroll_observations().empty()) {
        return true;
      }
    }
    return false;
  };
  return can_extend(events_metrics.main_event_metrics) ||
         can_extend(events_metrics.impl_event_metrics) ||
         can_extend(events_metrics.raster_event_metrics);
}

bool ScrollTimingEmitter::CanAnimatedMovementExtendActiveSegment(
    base::span<const ElementId> animated_scroll_element_ids) const {
  return active_segment_.has_value() &&
         std::ranges::contains(animated_scroll_element_ids,
                               active_segment_->element_id);
}

void ScrollTimingEmitter::FlushActiveSegment() {
  if (!active_segment_.has_value()) {
    return;
  }
  // Nothing orders `start_time` against presentation timestamps, and
  // `ScrollSequenceTracker` does no gesture matching, so it can even belong to
  // a different gesture. Presentation timestamps are not checked to be
  // monotonic either. A segment whose timestamps are out of order is therefore
  // a record to drop, not a broken invariant.
  const std::optional<MovementPresentations>& presentations =
      active_segment_->movement_presentations;
  if (!presentations.has_value() ||
      active_segment_->start_time >= presentations->first ||
      presentations->first > presentations->last) {
    // The segment stays open. Outside a gesture boundary the flush cannot tell
    // whether the gesture is over, and re-opening the segment on later movement
    // would take its target and first frame time from a later frame rather
    // than from the gesture's first movement.
    return;
  }
  completed_scroll_timing_infos_.push_back(ScrollTimingInfo{
      .start_time = active_segment_->start_time,
      .first_frame_time = presentations->first,
      .end_time = presentations->last,
      .input_type = active_segment_->input_type,
      .element_id = active_segment_->element_id,
  });
  // A gesture reports at most one record. A mid-gesture flush would otherwise
  // let later movement re-open a segment with the same propagated
  // GestureScrollBegin timestamp, nesting a second record inside this one. A
  // real segment boundary needs a `start_time` that is not the scroll begin.
  last_recorded_scroll_id_ = active_segment_->scroll_id;
  active_segment_.reset();
}

void ScrollTimingEmitter::Reset(base::TimeTicks scroll_id_cutoff) {
  suppressed_scroll_id_cutoff_ =
      std::max(suppressed_scroll_id_cutoff_, scroll_id_cutoff);
  active_segment_.reset();
  completed_scroll_timing_infos_.clear();
}

std::vector<ScrollTimingInfo>
ScrollTimingEmitter::TakeCompletedScrollTimingInfos() {
  return std::exchange(completed_scroll_timing_infos_, {});
}

void ScrollTimingEmitter::ActiveSegment::AddMovementPresentation(
    base::TimeTicks presentation_ts) {
  if (movement_presentations.has_value()) {
    // Can be earlier than `first`; see `MovementPresentations`.
    movement_presentations->last = presentation_ts;
  } else {
    movement_presentations = MovementPresentations{
        .first = presentation_ts,
        .last = presentation_ts,
    };
  }
}

void ScrollTimingEmitter::ProcessFrame(
    const ScrollJankV4Frame& frame,
    const EventMetrics::List& events_metrics) {
  for (const ScrollJankV4Frame::Stage& stage : frame.stages) {
    std::visit(
        absl::Overload{
            [&](const ScrollJankV4Frame::Stage::ScrollStart&) { EndGesture(); },
            [&](const ScrollUpdates& updates) {
              ActiveSegment* segment =
                  ProcessUpdates(updates, events_metrics, frame.args.result_id);
              if (!segment) {
                return;
              }
              if (const auto* damaging_frame =
                      std::get_if<ScrollJankV4Frame::DamagingFrame>(
                          &frame.damage)) {
                segment->AddMovementPresentation(
                    damaging_frame->presentation_ts);
              }
            },
            [&](const ScrollJankV4Frame::Stage::ScrollEnd&) { EndGesture(); },
        },
        stage.stage);
  }
}

void ScrollTimingEmitter::EndGesture() {
  FlushActiveSegment();
  active_segment_.reset();
}

ScrollTimingEmitter::ActiveSegment* ScrollTimingEmitter::ProcessUpdates(
    const ScrollUpdates& updates,
    const EventMetrics::List& events_metrics,
    uint64_t result_id) {
  // The stage's scroll ID identifies the gesture the calculator attributed the
  // frame's updates to.
  const base::TimeTicks scroll_id = [&] {
    const std::optional<base::TimeTicks>& optional_scroll_id =
        updates.scroll_begin_arrival_timestamp();
    CHECK(optional_scroll_id.has_value());
    return *optional_scroll_id;
  }();
  if (scroll_id <= suppressed_scroll_id_cutoff_) {
    return nullptr;
  }
  // Guaranteed by `ScrollJankV4FrameStageCalculator`, which never lowers its
  // current scroll ID.
  DCHECK(!last_recorded_scroll_id_ || *last_recorded_scroll_id_ <= scroll_id);
  if (last_recorded_scroll_id_ == scroll_id) {
    return nullptr;
  }

  // The segment's target is the earliest movement in the frame, ordered by
  // `AppliedScrollObservation::update_input_timestamp` with ties broken by
  // event list order.
  const ScrollUpdateEventMetrics* first_moved_update = nullptr;
  const ScrollUpdateEventMetrics::AppliedScrollObservation* first_observation =
      nullptr;
  for (const auto& event : events_metrics) {
    // The event list spans the whole timeline, and
    // `ScrollJankV4FrameStageCalculator` stamps every scroll event it is given
    // with its frame's result ID before any eligibility filtering. A frame can
    // also carry updates from several gestures, in which case the calculator
    // builds the stage for the lowest scroll ID only. Both filters are
    // therefore needed to select the updates this stage was built from.
    const ScrollUpdateEventMetrics* update = event->AsScrollUpdate();
    if (!update || update->scroll_jank_v4_result_id() != result_id ||
        update->scroll_begin_arrival_timestamp() != scroll_id) {
      continue;
    }
    for (const auto& observation : update->applied_scroll_observations()) {
      if (!first_observation || observation.update_input_timestamp <
                                    first_observation->update_input_timestamp) {
        first_moved_update = update;
        first_observation = &observation;
      }
    }
  }

  if (!first_moved_update) {
    return nullptr;
  }
  // `ScrollJankV4FrameStageCalculator` emits a `ScrollStart` before the first
  // `ScrollUpdates` of a new scroll ID, and that flushes the previous segment,
  // so an open segment here always belongs to this stage's gesture.
  if (active_segment_.has_value()) {
    DCHECK_EQ(active_segment_->scroll_id, scroll_id);
  } else {
    MaybeOpenActiveSegment(scroll_id, *first_moved_update,
                           first_observation->element_id);
  }
  return base::OptionalToPtr(active_segment_);
}

void ScrollTimingEmitter::MaybeOpenActiveSegment(
    base::TimeTicks scroll_id,
    const ScrollUpdateEventMetrics& update,
    ElementId element_id) {
  CHECK(!active_segment_.has_value());
  const base::TimeTicks start_time = update.scroll_begin_generated_timestamp();
  if (start_time.is_null()) {
    return;
  }
  active_segment_ = ActiveSegment{
      .scroll_id = scroll_id,
      .start_time = start_time,
      .input_type = ToScrollInputType(update.scroll_type()),
      .element_id = element_id,
  };
}

}  // namespace cc
