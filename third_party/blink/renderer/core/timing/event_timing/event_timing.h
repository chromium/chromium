// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_TIMING_EVENT_TIMING_EVENT_TIMING_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_TIMING_EVENT_TIMING_EVENT_TIMING_H_

#include <optional>

#include "base/feature_list.h"
#include "base/time/time.h"
#include "base/types/pass_key.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/timing/event_counts.h"
#include "third_party/blink/renderer/core/timing/event_timing/interaction_id_tracker.h"
#include "third_party/blink/renderer/core/timing/event_timing/responsiveness_metrics.h"
#include "third_party/blink/renderer/core/timing/performance_event_timing.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/scheduler/public/task_attribution_tracker.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"

namespace viz {
class FrameTimingDetails;
}

namespace blink {

CORE_EXPORT BASE_DECLARE_FEATURE(kEventTimingUseTargetFrame);

class Event;
class EventTiming;
class InteractiveDetector;
class LocalDOMWindow;
class LocalFrame;
class WindowPerformance;

class UIEventTiming;
class NavigationEventTiming;

// Event timing collects and records the event start time, processing start time
// and processing end time of long-latency events, providing a tool to evaluate
// input latency.
// See also: https://github.io/event-timing
class CORE_EXPORT EventTimingScope final {
  STACK_ALLOCATED();

 public:
  EventTimingScope(base::PassKey<UIEventTiming>,
                   LocalFrame* frame,
                   const Event& event);
  EventTimingScope(base::PassKey<NavigationEventTiming>,
                   LocalFrame* frame,
                   const Event& event);
  ~EventTimingScope();

  EventTimingScope(const EventTimingScope&) = delete;
  EventTimingScope& operator=(const EventTimingScope&) = delete;

  std::optional<PerformanceTimelineEntryIdInfo> GetInteractionIdInfo() const {
    return entry_ ? entry_->GetInteractionIdInfo() : std::nullopt;
  }

  PerformanceEventTiming* GetEntry() const { return entry_; }

 private:
  EventTimingScope(LocalFrame* frame, const Event& event);

  EventTiming* event_timing_ = nullptr;
  const Event* event_ = nullptr;
  PerformanceEventTiming* entry_ = nullptr;
  std::optional<scheduler::TaskAttributionTracker::TaskScope> task_scope_;
};

class CORE_EXPORT UIEventTiming final {
  STACK_ALLOCATED();

 public:
  UIEventTiming(LocalFrame* frame, const Event& event);
  UIEventTiming(LocalFrame* handling_frame,
                LocalFrame* target_frame,
                const Event& event);

  std::optional<PerformanceTimelineEntryIdInfo> GetInteractionIdInfo() const {
    return timing_ ? timing_->GetInteractionIdInfo() : std::nullopt;
  }

  PerformanceEventTiming* GetEntry() const {
    return timing_ ? timing_->GetEntry() : nullptr;
  }

 private:
  std::optional<EventTimingScope> timing_;
};

class CORE_EXPORT NavigationEventTiming final {
  STACK_ALLOCATED();

 public:
  NavigationEventTiming(LocalFrame* frame, const Event& event);

  std::optional<PerformanceTimelineEntryIdInfo> GetInteractionIdInfo() const {
    return timing_ ? timing_->GetInteractionIdInfo() : std::nullopt;
  }

  PerformanceEventTiming* GetEntry() const {
    return timing_ ? timing_->GetEntry() : nullptr;
  }

 private:
  std::optional<EventTimingScope> timing_;
};

// Scoper to track the queued-to-main-thread timestamp of the WebInputEvent
// currently being dispatched by WidgetEventHandler. This is used by
// EventTiming to record accurate input delays even for events targeted at
// child frames.
class CORE_EXPORT EventQueuedTimestampScope {
  STACK_ALLOCATED();

 public:
  explicit EventQueuedTimestampScope(base::TimeTicks queued_time);
  ~EventQueuedTimestampScope();
  EventQueuedTimestampScope(const EventQueuedTimestampScope&) = delete;
  EventQueuedTimestampScope& operator=(const EventQueuedTimestampScope&) =
      delete;

  static base::TimeTicks CurrentQueuedTimestamp();

 private:
  base::TimeTicks previous_queued_time_;
  static base::TimeTicks g_current_queued_time_;
};

// EventTiming implements the per-window Event Timing processing lifecycle,
// pending animation-frame queue, presentation and fallback resolution,
// first-input gating, and EventCounts / interactionId coordination.
class CORE_EXPORT EventTiming final : public GarbageCollected<EventTiming> {
  friend class WindowPerformanceTest;
  friend class WindowPerformanceEventTimingSimTest;

 public:
  static EventTiming& From(LocalDOMWindow& window);

  explicit EventTiming(WindowPerformance*);
  ~EventTiming();

  EventTiming(const EventTiming&) = delete;
  EventTiming& operator=(const EventTiming&) = delete;

  EventCounts* eventCounts();
  uint64_t interactionCount() const;

  void WillShowModalDialog();

  // OnProcessingStart and OnProcessingEnd are together used to measure the
  // processing duration of a new Event Timing.
  // There might be nested events being dispatched (e.g. `input` event nested
  // inside a raw pointer event), but the RAII class `EventTimingScope` uses
  // the stack to manage calling these functions (from constructor/destructor).
  // This means that calls to End will be in LIFO order w.r.t. Start.
  //
  // Will create a `PerformanceEventTiming`, and if needed, requests the next
  // presentation time to calculate the full |duration| to next paint.
  //
  // This method requires a DomWindow, a Frame, and an execution context; the
  // caller must check for that.
  // It will always return an instance of PerformanceEventTiming.
  PerformanceEventTiming* OnProcessingStart(const Event& event);
  void OnProcessingEnd(PerformanceEventTiming* entry, const Event& event);

  void OnPaintFinished(base::TimeTicks render_start_time,
                       base::TimeTicks paint_time);

  void OnPageHidden(base::TimeTicks visibility_change_timestamp);

  void OnPageScroll();
  bool IsAutoscrollActive() const { return autoscroll_active_; }
  void ResetAutoscroll() { autoscroll_active_ = false; }

  const Event* GetCurrentEvent() const { return current_event_.Get(); }

  PerformanceEventTiming* GetTopMostEntry() const {
    if (active_event_timing_entries_.empty()) {
      return nullptr;
    }
    return active_event_timing_entries_.front();
  }

  InteractionIdTracker& GetInteractionIdTracker() {
    return *interaction_id_tracker_;
  }

  ResponsivenessMetrics& GetResponsivenessMetrics() {
    return *responsiveness_metrics_;
  }

  void Trace(Visitor*) const;

 private:
  void OnPresentationPromiseResolved(
      uint64_t presentation_index,
      uint64_t expected_frame_source_id,
      const viz::FrameTimingDetails& presentation_details);

  void ReportEventTimingsWithoutNextPaint(base::TimeTicks fallback_time);
  void ReportAllPendingEventTimingsOnPageHidden();

  // Report buffered events with presentation time following their registered
  // order; stop as soon as seeing an event with pending presentation promise.
  void TryFlushEventTimingQueue();
  void FlushEventTiming(InteractiveDetector* interactive_detector,
                        Member<PerformanceEventTiming> event_timing_entry,
                        PerformanceEventTiming* primary_entry);

  void TryReportAsFirstInputTiming(PerformanceEventTiming* event_timing_entry);

  template <typename Callback>
  void IterateEventTimingsByAnimationFrame(uint64_t frame_index,
                                           Callback callback);

  void ApplyContextMenuFallbackToPendingEvents(base::TimeTicks fallback_time);

  Member<WindowPerformance> window_performance_;

  // Tracks logical user interactions and assigns interactionIds.
  Member<InteractionIdTracker> interaction_id_tracker_;

  // Calculate responsiveness metrics and record UKM/UMA/tracing for them.
  Member<ResponsivenessMetrics> responsiveness_metrics_;

  // The last time the page visibility was changed to hidden.
  base::TimeTicks last_hidden_timestamp_;

  // The timestamp recorded right before the most recent modal dialog (e.g.
  // alert() or window.print()) was shown. Used to stamp events that were
  // already queued before the dialog opened when they begin processing
  // afterward.
  base::TimeTicks last_modal_dialog_timestamp_;

  // Event Timing entries are grouped together by animation frame (or by task
  // for cases where there is no next paint).
  uint64_t current_frame_index_ = 1;

  // This value tracks the last time we requested presentation time, in order to
  // make sure we request at most once per animation frame, and only if at least
  // one event in that group actually requires visual feedback
  // (NeedsNextPaintMeasurement).
  // TODO(crbug.com/40821329): Integration with PaintTimingMixin should remove
  // the need to manually track this.
  uint64_t last_presentation_requested_for_frame_index_ = 0;

  // Store all event timing and latency related data, including
  // PerformanceEventTiming, frame_index, keycode and pointerId.
  // We use the data to calculate events latencies.
  HeapVector<Member<PerformanceEventTiming>> event_timing_entries_;

  HeapVector<Member<PerformanceEventTiming>> active_event_timing_entries_;

  Member<EventCounts> event_counts_;

  base::TimeTicks pending_pointer_down_start_time_;
  std::optional<base::TimeDelta> pending_pointer_down_processing_time_;
  std::optional<base::TimeDelta> pending_pointer_down_time_to_next_paint_;

  // Set to true when text selection causes scrolling in the page. Reset when
  // the mouse button is released and autoscroll stops. Used to ignore
  // recording interaction metrics for all the events during the text
  // selection autoscroll.
  // We do this because the interactions following a scroll can cause a lot of
  // work to be done (intersection observers, etc.) but this doesn't
  // necessarily result in a degraded user experience.
  // When users are actively scrolling a page, it is much harder to visualize
  // the latency for any one specific animation frame, not in the same way as a
  // typical discrete interaction, which are measured in INP only.
  // The interactions causing text selection autoscroll are generally rare and
  // not typically "designed by the site UI". It's more of user agent or
  // accessibility use case. We don't want any pages to fail INP because of
  // these interactions.
  bool autoscroll_active_ = false;

  // The event we are currently processing.
  WeakMember<const Event> current_event_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_TIMING_EVENT_TIMING_EVENT_TIMING_H_
