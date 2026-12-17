// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/timing/event_timing/event_timing.h"

#include <algorithm>
#include <cmath>
#include <optional>

#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/not_fatal_until.h"
#include "base/numerics/safe_conversions.h"
#include "base/time/tick_clock.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "cc/base/features.h"
#include "components/viz/common/frame_sinks/begin_frame_args.h"
#include "components/viz/common/frame_timing_details.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/dom_high_res_time_stamp.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/events/hash_change_event.h"
#include "third_party/blink/renderer/core/events/keyboard_event.h"
#include "third_party/blink/renderer/core/events/pointer_event.h"
#include "third_party/blink/renderer/core/events/pop_state_event.h"
#include "third_party/blink/renderer/core/events/touch_event.h"
#include "third_party/blink/renderer/core/events/wheel_event.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/loader/interactive_detector.h"
#include "third_party/blink/renderer/core/navigation_api/navigate_event.h"
#include "third_party/blink/renderer/core/page/autoscroll_controller.h"
#include "third_party/blink/renderer/core/page/chrome_client.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/timing/dom_window_performance.h"
#include "third_party/blink/renderer/core/timing/performance_event_timing.h"
#include "third_party/blink/renderer/core/timing/soft_navigation_heuristics.h"
#include "third_party/blink/renderer/core/timing/timing_utils.h"
#include "third_party/blink/renderer/core/timing/window_performance.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_map.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/widget/frame_widget.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/hash_traits.h"
#include "third_party/blink/renderer/platform/wtf/wtf_size_t.h"

namespace blink {

BASE_FEATURE(kEventTimingUseTargetFrame, base::FEATURE_ENABLED_BY_DEFAULT);

namespace {

// Returns true when the type of the event is one of the standard input events
// measured by Event Timing (e.g. keyboard, mouse, touch, etc.).
bool IsStandardEventType(const Event& event) {
  const AtomicString& type = event.type();

  // 1. Compositionend is measured even if untrusted (per spec).
  if (type == event_type_names::kCompositionend) {
    return true;
  }

  // 2. Reject all other untrusted events for standard types.
  // Note: FullyTrusted instead of Trusted, because some untrusted events
  // synthetically generate trusted events.
  if (!event.IsFullyTrusted()) {
    return false;
  }

  // 3. Fail-fast for high-frequency continuous events.
  if (type == event_type_names::kMousemove ||
      type == event_type_names::kPointermove ||
      type == event_type_names::kTouchmove ||
      type == event_type_names::kPointerrawupdate ||
      type == event_type_names::kWheel || type == event_type_names::kDrag) {
    return false;
  }

  // 4. Fallback for other types using virtual class-id checks (IsA).
  return IsA<MouseEvent>(event) || IsA<PointerEvent>(event) ||
         IsA<TouchEvent>(event) || IsA<KeyboardEvent>(event) ||
         IsA<WheelEvent>(event) || event.IsInputEvent() ||
         event.IsCompositionEvent() || event.IsDragEvent();
}

// Returns true for navigation-related events if they meet the user-initiation
// requirements.
bool IsNavigationEventType(const Event& event) {
  // TODO(crbug.com/418007230): The following events become trusted as part of
  // EventDispatch, but EventTiming is created right before dispatch.
  // These events are always unconditionally trusted, and we use userInitiated
  // value (below), anyway, so we don't need to check this.  But we should
  // re-architect to observe a little later in event dispatch flow.
  // if (!event.isTrusted()) {
  //   return false;
  // }

  if (const auto* navigate_event = DynamicTo<NavigateEvent>(event)) {
    return navigate_event->userInitiated();
  }

  if (const auto* popstate_event = DynamicTo<PopStateEvent>(event)) {
    return popstate_event->IsUserInitiated();
  }

  if (const auto* hashchange_event = DynamicTo<HashChangeEvent>(event)) {
    return hashchange_event->IsUserInitiated();
  }

  return false;
}

}  // namespace

UIEventTiming::UIEventTiming(LocalFrame* frame, const Event& event) {
  if (IsStandardEventType(event)) {
    timing_.emplace(base::PassKey<UIEventTiming>(), frame, event);
  }
}

UIEventTiming::UIEventTiming(LocalFrame* handling_frame,
                             LocalFrame* target_frame,
                             const Event& event)
    : UIEventTiming(base::FeatureList::IsEnabled(kEventTimingUseTargetFrame)
                        ? target_frame
                        : handling_frame,
                    event) {
  if (PerformanceEventTiming* entry = GetEntry()) {
    entry->GetEventTimingReportingInfo()->is_cross_frame_target =
        handling_frame != target_frame;
  }
}

NavigationEventTiming::NavigationEventTiming(LocalFrame* frame,
                                             const Event& event) {
  if (IsNavigationEventType(event)) {
    timing_.emplace(base::PassKey<NavigationEventTiming>(), frame, event);
  }
}

EventTimingScope::EventTimingScope(base::PassKey<UIEventTiming>,
                                   LocalFrame* frame,
                                   const Event& event)
    : EventTimingScope(frame, event) {}

EventTimingScope::EventTimingScope(base::PassKey<NavigationEventTiming>,
                                   LocalFrame* frame,
                                   const Event& event)
    : EventTimingScope(frame, event) {}

EventTimingScope::EventTimingScope(LocalFrame* frame, const Event& event) {
  if (!frame) {
    return;
  }
  LocalDOMWindow* window = frame->DomWindow();
  // The context is needed for EventTiming::OnProcessingStart.
  //
  // Note: It's possible that we try to dispatch an input event while the
  // context is paused, e.g. if a pending input is queued during a task that
  // calls window.print(), the input task still runs since input tasks aren't
  // paused during nested event loops. We end up dropping the event later on, so
  // ignore such events here. See also crbug.com/500983020.
  if (!window || window->IsContextDestroyed() || window->IsContextPaused()) {
    return;
  }

  EventTiming& event_timing = EventTiming::From(*window);

  // Most events track their performance in EventDispatcher::Dispatch but
  // some event types which can be filtered are tracked at the point
  // where they may be filtered. This condition check ensures we don't create
  // two EventTimingScope objects for the same Event.
  if (event_timing.GetCurrentEvent() == &event) {
    return;
  }
  event_timing_ = &event_timing;
  event_ = &event;
  entry_ = event_timing.OnProcessingStart(event);
  CHECK(entry_);

  if (auto* heuristics = window->GetSoftNavigationHeuristics()) {
    task_scope_ = heuristics->MaybeCreateTaskScopeForEvent(entry_);
  }
}

EventTimingScope::~EventTimingScope() {
  if (entry_) {
    CHECK(event_);
    CHECK(event_timing_);
    event_timing_->OnProcessingEnd(entry_, *event_);
  }
}

base::TimeTicks EventQueuedTimestampScope::g_current_queued_time_;

EventQueuedTimestampScope::EventQueuedTimestampScope(
    base::TimeTicks queued_time)
    : previous_queued_time_(g_current_queued_time_) {
  g_current_queued_time_ = queued_time;
}

EventQueuedTimestampScope::~EventQueuedTimestampScope() {
  g_current_queued_time_ = previous_queued_time_;
}

// static
base::TimeTicks EventQueuedTimestampScope::CurrentQueuedTimestamp() {
  return g_current_queued_time_;
}

namespace {

bool ShouldLogEvent(const Event& event) {
  return event.type() == event_type_names::kPointerdown ||
         event.type() == event_type_names::kPointerup ||
         event.type() == event_type_names::kClick ||
         event.type() == event_type_names::kKeydown ||
         event.type() == event_type_names::kMousedown ||
         event.type() == event_type_names::kMouseup;
}

void HandleInputDelay(LocalDOMWindow* window,
                      const Event& event,
                      base::TimeTicks processing_start) {
  auto* pointer_event = DynamicTo<PointerEvent>(&event);
  base::TimeTicks event_timestamp =
      pointer_event ? pointer_event->OldestPlatformTimeStamp()
                    : event.PlatformTimeStamp();

  if (ShouldLogEvent(event) && event.isTrusted()) {
    InteractiveDetector* interactive_detector =
        InteractiveDetector::From(*window->document());
    if (interactive_detector) {
      interactive_detector->HandleForInputDelay(event, event_timestamp,
                                                processing_start);
    }
  }
}

}  // namespace

// static
EventTiming& EventTiming::From(LocalDOMWindow& window) {
  return DOMWindowPerformance::performance(window)->GetEventTiming();
}

EventTiming::EventTiming(WindowPerformance* window_performance)
    : window_performance_(window_performance),
      interaction_id_tracker_(MakeGarbageCollected<InteractionIdTracker>()),
      responsiveness_metrics_(MakeGarbageCollected<ResponsivenessMetrics>()) {}

EventTiming::~EventTiming() = default;

void EventTiming::Trace(Visitor* visitor) const {
  visitor->Trace(window_performance_);
  visitor->Trace(interaction_id_tracker_);
  visitor->Trace(responsiveness_metrics_);
  visitor->Trace(event_timing_entries_);
  visitor->Trace(active_event_timing_entries_);
  visitor->Trace(event_counts_);
  visitor->Trace(current_event_);
}

EventCounts* EventTiming::eventCounts() {
  if (!event_counts_) {
    event_counts_ = MakeGarbageCollected<EventCounts>();
  }
  return event_counts_.Get();
}

uint64_t EventTiming::interactionCount() const {
  return interaction_id_tracker_->GetInteractionCount();
}

void EventTiming::WillShowModalDialog() {
  base::TimeTicks now = base::TimeTicks::Now();
  last_modal_dialog_timestamp_ = now;
  // Eagerly resolve all entries in the current frame group (including active
  // entries whose processing_end_time is still null, such as the handler
  // opening this dialog). Already-painted frames (frame_index <
  // current_frame_index_) are already on their way to presentation and do not
  // need a modal fallback.
  IterateEventTimingsByAnimationFrame(
      current_frame_index_, [now](auto& pending_entry) {
        if (pending_entry->GetEventTimingReportingInfo()->creation_time <=
            now) {
          pending_entry->UpdateFallbackTime(now, FallbackReason::kModalDialog);
        }
      });
}

PerformanceEventTiming* EventTiming::OnProcessingStart(const Event& event) {
  LocalDOMWindow* window = window_performance_->DomWindow();
  CHECK(window);
  CHECK(window->GetFrame());
  base::TimeTicks processing_start = base::TimeTicks::Now();

  HandleInputDelay(window, event, processing_start);

  const AtomicString& event_type = event.type();

  // Event Counts API.
  eventCounts()->Add(event_type);

  // Some events are neither pointer nor keyboard (i.e. mouse events)
  // But we only use pointer and keyboard event data for interactions.
  const PointerEvent* pointer_event = DynamicTo<PointerEvent>(event);
  const KeyboardEvent* key_event = DynamicTo<KeyboardEvent>(event);

  PerformanceEventTiming::EventTimingReportingInfo reporting_info{
      .frame_index = current_frame_index_,
      .enqueued_to_main_thread_time =
          EventQueuedTimestampScope::CurrentQueuedTimestamp(),
      .processing_start_time = processing_start,
      .is_processing_fully_nested_in_another_event =
          !active_event_timing_entries_.empty(),
      .is_main_frame = window->GetFrame()->IsMainFrame(),
  };

  if (pointer_event) {
    reporting_info.creation_time = pointer_event->OldestPlatformTimeStamp();
    reporting_info.pointer_id = pointer_event->pointerId();

    if (event_type == "pointerdown") {
      pending_pointer_down_start_time_ = reporting_info.creation_time;
    }

    reporting_info.prevent_counting_as_interaction =
        pointer_event->GetPreventCountingAsInteraction();
  } else {
    reporting_info.creation_time = event.PlatformTimeStamp();

    if (key_event) {
      reporting_info.key_code = key_event->keyCode();
    }
  }

  if (reporting_info.creation_time > processing_start) {
    // TODO(crbug.com/503294875): Creation time can be in the future relative to
    // processing start due to clock skew, faulty hardware timestamps, or bad
    // test mocks. We cannot adjust creation_time to fake the expected invariant
    // because it must match event.timeStamp exactly.
    UseCounter::Count(window_performance_->GetExecutionContext(),
                      WebFeature::kEventTimingCreationTimeInFuture);
  }

  if (reporting_info.enqueued_to_main_thread_time.is_null() ||
      reporting_info.enqueued_to_main_thread_time <
          reporting_info.creation_time ||
      reporting_info.enqueued_to_main_thread_time > processing_start) {
    // TODO(crbug.com/503340988): Enqueued time can be missing, earlier than
    // creation time, or in the future relative to processing start due to
    // synthetic events that skip normal input dispatch, clock skew, or bad
    // test mocks. We can fallback to processing_start since this is only used
    // for tracing/histograms.
    reporting_info.enqueued_to_main_thread_time = processing_start;
  }

  // Set prevent_counting_as_interaction to true for all the event entries when
  // the selection autoscroll happens at the current event presentation frame
  // or the previous frame.
  reporting_info.prevent_counting_as_interaction |= IsAutoscrollActive();

  // We always have a Hit test target before starting event dispatch.  During
  // event dispatch we might change target via event retargetting or
  // pointer-capture (or any number of other features).
  // The "final" target is attached to the blink::Event as target().  However,
  // its possible that we optimize out the event dispatch steps (i.e. we don't
  // have listeners).  When that happens, Event Timing still measures and
  // reports entries, but Chromium leaves the blink::Event target() value as
  // nullptr.  So, we cannot rely on always having a target().  We use the
  // following strategy:
  // 1. Start with `hit_test_target`, from ProcessingStart, before dispatch.
  // 2. Update to `event.target()`, from ProcessingEnd, if we can.
  // `hit_test_target` can still be null in tests.
  // `target` can be non-null but detached from DOM and GC-ed before observer
  // fires.
  PerformanceEventTiming* entry = PerformanceEventTiming::Create(
      event_type, reporting_info, event.cancelable(), window,
      window_performance_->NavigationId().web_exposed_id);
  // If a modal dialog (e.g. alert() or window.print()) opened while this event
  // was waiting in the input queue, resolve its end time eagerly to that dialog
  // timestamp rather than waiting for post-dialog presentation.
  if (!last_modal_dialog_timestamp_.is_null() &&
      !reporting_info.creation_time.is_null() &&
      reporting_info.creation_time <= last_modal_dialog_timestamp_) {
    entry->UpdateFallbackTime(last_modal_dialog_timestamp_,
                              FallbackReason::kModalDialog);
  }
  active_event_timing_entries_.push_back(entry);
  event_timing_entries_.push_back(entry);
  current_event_ = &event;

  interaction_id_tracker_->TryAssignInteractionId(entry, GetTopMostEntry());

  return entry;
}

void EventTiming::OnProcessingEnd(PerformanceEventTiming* entry,
                                  const Event& event) {
  // DomWindow()->GetFrame() may no longer be available, do not CHECK for it.
  current_event_ = nullptr;
  base::TimeTicks processing_end = base::TimeTicks::Now();

  CHECK(entry);
  CHECK(!active_event_timing_entries_.empty());
  active_event_timing_entries_.pop_back();

  const AtomicString& event_type = entry->name();

  PerformanceEventTiming::EventTimingReportingInfo* reporting_info =
      entry->GetEventTimingReportingInfo();
  CHECK(reporting_info);
  reporting_info->processing_end_time = processing_end;

  // Windows (like iframes or open tabs) can become detached in the middle of
  // the event, when the event itself does the detaching.
  // TryFlushEventTimingQueue() requires a window, so we likely won't ever
  // report this event anywhere, but let's still return the bookkeeping to a
  // clean state.
  LocalDOMWindow* window = window_performance_->DomWindow();
  if (!window || !window->GetFrame()) {
    entry->UpdateFallbackTime(processing_end, FallbackReason::kWindowDestroyed);
    return;
  }

  // "Artificial" pointerup events will re-use the same timestamp as the
  // pointerdown, leading to large delays. crbug.com/1321819.
  if ((event_type == event_type_names::kPointerup ||
       event_type == event_type_names::kClick) &&
      reporting_info->creation_time == pending_pointer_down_start_time_) {
    UseCounter::Count(window_performance_->GetExecutionContext(),
                      WebFeature::kEventTimingArtificialPointerupOrClick);
#if BUILDFLAG(IS_MAC)
    // MacOS in particular seems to have an issue measuring these, because
    // it leads to arbitrarily long presentation delays. crbug.com/1321819.
    entry->UpdateFallbackTime(processing_end,
                              FallbackReason::kMacOSArtificialEvent);
#endif  // BUILDFLAG(IS_MAC)
  }

  if (event.target()) {
    // `event->target()` is assigned as part of EventDispatch, and will be unset
    // whenever we skip dispatch. (See: crbug.com/1367329).
    // Note: target may be dom detached, and even GC-ed, before Observer fires.
    entry->SetTarget(event.target());
  }

  if (RuntimeEnabledFeatures::EventTimingTargetSelectorEnabled()) {
    if (event.IsUIEvent() && event.HasEventPath()) {
      entry->SetTargetSelector(EventPathToSelector(event.GetEventPath()));
    } else {
      entry->SetTargetSelector(EventTargetToString(event.target()));
    }
  }

  // A context menu can prevent next paint.
  if (event.type() == event_type_names::kContextmenu) {
    ApplyContextMenuFallbackToPendingEvents(processing_end);
  }

  // Check if we need to request presentation time feedback for this frame.
  // Ideally, we would only request if `entry->NeedsNextPaintMeasurement()`,
  // However, we currently rely on the presentation promise to mark the task
  // end time for cases when ALL events in this animation frame do not need
  // next paint (e.g. when the last event triggers a fallback to apply to all
  // events, like contextmenu or js prompt).
  // TODO(crbug.com/40821329): PaintTimingMixin and TaskTimeObserver will
  // obviate the need for this.
  if (last_presentation_requested_for_frame_index_ < current_frame_index_) {
    LocalFrame* frame = window->GetFrame();
    FrameWidget* widget = frame->GetWidgetForLocalRoot();
    frame->GetChromeClient().NotifyPresentationTime(
        *frame,
        BindOnce(&EventTiming::OnPresentationPromiseResolved,
                 WrapWeakPersistent(this), current_frame_index_,
                 // TODO(crbug.com/378647854): Current implementation uses
                 // source id from previous BeginMainFrame as an
                 // approximate. And this can be further improved to the
                 // current BeginMainFrame if we could defer presentation
                 // promise registering to align with each BeginMainFrame.
                 widget ? widget->LastBeginMainFrameSourceId() : 0));
    last_presentation_requested_for_frame_index_ = current_frame_index_;
  }
}

void EventTiming::OnPaintFinished(base::TimeTicks render_start_time,
                                  base::TimeTicks paint_time) {
  // TODO(crbug.com/567919259): Remove the early return once this CHECK passes
  // in M162.
  CHECK(active_event_timing_entries_.empty(), base::NotFatalUntil::M162);
  if (!active_event_timing_entries_.empty()) {
    return;
  }

  // Assign the frame's render_start_time (matching LoAF renderStart) and
  // paint_time (rendering_update_end_time from PaintTiming::MarkPaintTiming,
  // matching PaintTimingMixin::paintTime and LoAF renderEnd) to all entries in
  // this current frame_index before incrementing current_frame_index_.
  // TODO(crbug.com/591045131): Consider reporting per-animation-frame
  // responsiveness subpart histograms using LoAF's frame timings directly
  // instead of stamping frame-level timestamps on every event timing entry.
  IterateEventTimingsByAnimationFrame(
      current_frame_index_, [&](auto& pending_entry) {
        if (!pending_entry->NeedsNextPaintMeasurement()) {
          return;
        }
        auto* reporting_info = pending_entry->GetEventTimingReportingInfo();
        CHECK(reporting_info->paint_time.is_null(), base::NotFatalUntil::M162);
        reporting_info->render_start_time = render_start_time;
        reporting_info->paint_time = paint_time;
      });

  // A paint just finished, so any subsequent events should be grouped into the
  // next frame. Incrementing the frame index also signals that the previous
  // frame group is now eligible for reporting (even if it didn't request a
  // presentation time).
  current_frame_index_++;
}

void EventTiming::OnPageScroll() {
  autoscroll_active_ = window_performance_->GetPage()
                           ->GetAutoscrollController()
                           .SelectionAutoscrollInProgress();
}

void EventTiming::OnPageHidden(base::TimeTicks visibility_change_timestamp) {
  last_hidden_timestamp_ = visibility_change_timestamp;

  // 1. Assign Interaction IDs to all pending interactions (e.g. pointerdown).
  interaction_id_tracker_->FlushAllEvents();
  responsiveness_metrics_->Reset();

  // 2. Resolve any events waiting for a paint with a fallback time and report.
  ReportAllPendingEventTimingsOnPageHidden();
}

// Important details:
// 1. frame_index and expected_frame_source_id are "captured" at the
// time the presentation is requested, and might have changed by the time
// presentation time arrives.
// 2. presentation time might be "fake" when broken swap promise.
void EventTiming::OnPresentationPromiseResolved(
    uint64_t frame_index,
    uint64_t expected_frame_source_id,
    const viz::FrameTimingDetails& presentation_details) {
  // DomWindow()->GetFrame() may no longer be available, do not CHECK for it.
  // We still try to assign the presentation / fallback times to events, and
  // then flush the event queue.

  // If the resolved presentation promise is for an animation frame that didn't
  // observe OnPaintFinished, then the most recent events actually did not need
  // next paint.  We need to mark these with a fallback time instead of a real
  // presentation time.
  // TODO(crbug.com/378647854): Move this to happen before we request
  // presentation time, when we dont need next paint, rather than after.
  if (frame_index == current_frame_index_) {
    if (!active_event_timing_entries_.empty()) {
      // An event is currently being dispatched in this frame group (e.g. inside
      // a nested event loop such as alert() or window.print()). Ignore this
      // feedback and undo the presentation-requested marker so
      // OnProcessingEnd re-requests once dispatch completes, rather than
      // finalizing this frame group and advancing current_frame_index_
      // mid-dispatch. Note: WillShowModalDialog() eagerly stamps kModalDialog
      // on entries in current_frame_index_ (and records
      // last_modal_dialog_timestamp_ for already-queued events dispatched
      // afterward), so both painted and non-painting frames preserve the
      // pre-dialog fallback timestamp instead of the delayed post-dialog
      // presentation time (cross-frame modal fallback is tracked in
      // crbug.com/324585920).
      CHECK_EQ(last_presentation_requested_for_frame_index_,
               current_frame_index_);
      last_presentation_requested_for_frame_index_--;
      return;
    }
    ReportEventTimingsWithoutNextPaint(
        presentation_details.presentation_feedback.timestamp);
    return;
  }

  // We assume the presentation is for the expected source unless it's proven to
  // be wrong.
  uint64_t actual_frame_source_id = presentation_details.frame_id.source_id;
  bool is_presentation_for_expected_source =
      !expected_frame_source_id || !actual_frame_source_id ||
      expected_frame_source_id == actual_frame_source_id;
  if (base::FeatureList::IsEnabled(::features::kManualBeginFrame)) {
    // Switch to cc BeginFrameSource will generate kNotRestartable(0) begin
    // frame and submit compositor frame with kManualSourceId.
    if ((expected_frame_source_id >> 32) == 0 ||
        actual_frame_source_id == viz::BeginFrameArgs::kManualSourceId) {
      is_presentation_for_expected_source = true;
    }
  }

  IterateEventTimingsByAnimationFrame(frame_index, [&](auto& entry) {
    if (!entry->NeedsNextPaintMeasurement()) {
      return;
    }
    auto* timing = entry->GetEventTimingReportingInfo();
    timing->presentation_time =
        presentation_details.presentation_feedback.timestamp;

    if (!is_presentation_for_expected_source) {
      if (base::FeatureList::IsEnabled(
              features::
                  kEventTimingIgnorePresentationTimeFromUnexpectedFrameSource)) {
        // TODO(crbug.com/443940695): Remove the null fallback once this CHECK
        // passes in M162; paint_time should always be populated here when
        // frame_index < current_frame_index_ and NeedsNextPaintMeasurement().
        CHECK(!timing->paint_time.is_null(), base::NotFatalUntil::M162);
        entry->UpdateFallbackTime(!timing->paint_time.is_null()
                                      ? timing->paint_time
                                      : timing->processing_end_time,
                                  FallbackReason::kUnexpectedFrameSource);
      }
    }

    // If page visibility was changed, add a fallback_time to the entry's
    // processingEnd. Because we already flush events in
    // `ReportAllPendingEventTimingsOnPageHidden`, this should only happen if
    // a new event is processed after visibility is changed.  Users cannot
    // interact with a hidden page, but, there might have been events in
    // queue when the page was hidden (and they couldn't be flushed because
    // they weren't even dispatched yet).
    // TODO(crbug.com/378647854): We might want to just check for this at
    // event timing registration time.  If the page is currently hidden (or
    // was made hidden after the event was created/enqueued), then just skip
    // asking for presentation time.
    if (last_hidden_timestamp_ > timing->creation_time &&
        last_hidden_timestamp_ < timing->presentation_time) {
      if (!timing->paint_time.is_null() &&
          last_hidden_timestamp_ > timing->paint_time) {
        entry->UpdateFallbackTime(timing->paint_time,
                                  FallbackReason::kVisibilityChange);
      } else {
        entry->UpdateFallbackTime(timing->processing_end_time,
                                  FallbackReason::kVisibilityChange);
      }
    }
  });

  TryFlushEventTimingQueue();
}

void EventTiming::ReportEventTimingsWithoutNextPaint(
    base::TimeTicks fallback_time) {
  IterateEventTimingsByAnimationFrame(
      current_frame_index_, [&](auto& event_timing_entry) {
        event_timing_entry->UpdateFallbackTime(
            fallback_time, FallbackReason::kDoesNotNeedNextPaint);
      });

  // When a group of events is "finished" without next paint, we create a new
  // frame group by incrementing |current_frame_index_|.
  current_frame_index_++;

  // These events are done and potentially ready for reporting, so check.
  TryFlushEventTimingQueue();
}

// At visibility change, we report event timings of current pending events. The
// registered presentation callback, when invoked, would be ignored.
void EventTiming::ReportAllPendingEventTimingsOnPageHidden() {
  // For events which don't have an end_time yet, set a fallback time to the
  // processingEnd timestamp.
  // Note: some events won't have a processingEnd time yet.  This can happen
  // with nested event loops running in the middle of an event dispatch.
  // Skip assigning a fallback when that happens.
  // Ideally the fallback time could be the last_hidden_timestamp_, but we don't
  // actually have an accurate value for that (it would need to come from
  // browser IPC).
  for (const auto& event_timing_entry : event_timing_entries_) {
    auto* entryInfo = event_timing_entry->GetEventTimingReportingInfo();
    bool has_no_known_end_time = !event_timing_entry->HasKnownEndTime();
    bool has_processing_end_time = !entryInfo->processing_end_time.is_null();

    if (has_no_known_end_time && has_processing_end_time) {
      event_timing_entry->UpdateFallbackTime(entryInfo->processing_end_time,
                                             FallbackReason::kVisibilityChange);
    }
  }
  TryFlushEventTimingQueue();
}

void EventTiming::TryFlushEventTimingQueue() {
  LocalDOMWindow* window = window_performance_->DomWindow();
  if (!window || !window->GetFrame()) {
    event_timing_entries_.clear();
    return;
  }
  CHECK(window->document());
  InteractiveDetector* interactive_detector =
      InteractiveDetector::From(*(window->document()));

  while (!event_timing_entries_.empty()) {
    auto all_entries = base::span(event_timing_entries_);
    uint64_t frame_index =
        all_entries[0]->GetEventTimingReportingInfo()->frame_index;

    const auto end_of_frame_it =
        std::ranges::find_if_not(all_entries, [frame_index](const auto& entry) {
          return entry->GetEventTimingReportingInfo()->frame_index ==
                 frame_index;
        });
    auto frame_entries = all_entries.first(base::checked_cast<size_t>(
        std::distance(all_entries.begin(), end_of_frame_it)));

    // Unless ALL events in this range are ready to be reported, break out.
    if (!std::ranges::all_of(frame_entries, [](const auto& entry) {
          return entry->IsReadyForReporting();
        })) {
      break;
    }

    responsiveness_metrics_->BeginAnimationFrameTracing(frame_index,
                                                        *frame_entries.front());

    // Report all the events in this frame
    // Map to keep track of the primary event for each unique creation time.
    HeapHashMap<int64_t, Member<PerformanceEventTiming>,
                IntWithZeroKeyHashTraits<int64_t>>
        primary_entries;
    for (const auto& entry : frame_entries) {
      int64_t creation_time_us = entry->GetEventTimingReportingInfo()
                                     ->creation_time.since_origin()
                                     .InMicroseconds();
      // insert() keeps the existing entry when the key is present, so the
      // first entry for a given creation time stays the primary one.
      auto add_result = primary_entries.insert(creation_time_us, entry);
      PerformanceEventTiming* primary_entry =
          add_result.stored_value->value.Get();

      FlushEventTiming(interactive_detector, entry, primary_entry);
    }

    responsiveness_metrics_->EndAnimationFrameTracing(frame_index,
                                                      frame_entries);
    responsiveness_metrics_->ReportAnimationFrameHistograms(frame_entries);

    // Remove reported EventData objects.
    event_timing_entries_.EraseAt(
        0, base::checked_cast<wtf_size_t>(frame_entries.size()));
  }
}

void EventTiming::FlushEventTiming(InteractiveDetector* interactive_detector,
                                   Member<PerformanceEventTiming> entry,
                                   PerformanceEventTiming* primary_entry) {
  CHECK(entry);

  // Some events (like `navigate` or `popstate`) are gated on a feature flag.
  // We always measure them, but don't always report them to metrics/tracing/
  // perf timeline. `eventCounts()` has a map of supported event types.
  if (!eventCounts()->IsSupportedEventType(entry->name())) {
    return;
  }

  CHECK(entry->IsReadyForReporting());

  auto* timings = entry->GetEventTimingReportingInfo();
  base::TimeTicks processing_start = timings->processing_start_time;
  base::TimeTicks processing_end = timings->processing_end_time;
  base::TimeDelta processing_duration = processing_end - processing_start;
  base::TimeTicks event_end_time = entry->GetEndTime();
  base::TimeDelta time_to_next_paint = event_end_time - processing_end;

  CHECK(!processing_start.is_null());
  CHECK(!processing_end.is_null());
  CHECK(!event_end_time.is_null());
  CHECK(timings->fallback_time.is_null() ||
        timings->fallback_time == event_end_time);

  // Subtract coarsened timestamps before rounding to 8ms so duration inherits
  // the Performance Timeline time resolution.
  const DOMHighResTimeStamp start_time = entry->startTime();
  const DOMHighResTimeStamp end_time =
      window_performance_->MonotonicTimeToDOMHighResTimeStamp(event_end_time);
  const DOMHighResTimeStamp clamped_duration =
      std::max(0.0, end_time - start_time);
  const DOMHighResTimeStamp rounded_duration =
      std::round(clamped_duration / 8.0) * 8.0;

  entry->SetDuration(rounded_duration);

  if (entry->name() == "pointerdown") {
    pending_pointer_down_processing_time_ = processing_duration;
    pending_pointer_down_time_to_next_paint_ = time_to_next_paint;
  } else if (entry->name() == "pointerup") {
    if (pending_pointer_down_time_to_next_paint_.has_value() &&
        interactive_detector) {
      interactive_detector->RecordInputEventTimingUMA(
          pending_pointer_down_processing_time_.value(),
          pending_pointer_down_time_to_next_paint_.value());
    }
  } else if ((entry->name() == "click" || entry->name() == "keydown" ||
              entry->name() == "mousedown") &&
             interactive_detector) {
    interactive_detector->RecordInputEventTimingUMA(processing_duration,
                                                    time_to_next_paint);
  }

  TryReportAsFirstInputTiming(entry);

  LocalDOMWindow* window = window_performance_->DomWindow();
  responsiveness_metrics_->ReportToMetrics(
      window, window_performance_->NavigationId(), *entry);

  // TODO(crbug.com/328902994): Delay creating the PerformanceEventTiming entry
  // until this point, rather than creating it at processingstart, by using some
  // sort of EventTimingRecord similar to Paint Timing Detectors.
  window_performance_->AddEventTiming(entry);
  responsiveness_metrics_->ReportEventTimingTracing(
      window, window_performance_->GetTimeOriginInternal(), *entry,
      primary_entry);
}

void EventTiming::TryReportAsFirstInputTiming(
    PerformanceEventTiming* event_timing_entry) {
  CHECK(event_timing_entry);
  CHECK(event_timing_entry->HasInteractionId());

  // If we have already emitted, bail out.
  if (window_performance_->HasFirstInputTiming()) {
    return;
  }
  if (!event_timing_entry->IsInteraction()) {
    return;
  }

  PerformanceEventTiming* new_first_input_entry =
      PerformanceEventTiming::CreateFirstInputTiming(event_timing_entry);
  CHECK_EQ("first-input", new_first_input_entry->entryType());

  window_performance_->AddFirstInputTiming(new_first_input_entry);
}

void EventTiming::ApplyContextMenuFallbackToPendingEvents(
    base::TimeTicks fallback_time) {
  // A context menu interruption can prevent the subsequent "Next Paint" from
  // occurring (or being reported), especially on platforms like Mac.
  // We use this fallback as an alternative to the presentation time because:
  // 1. The context menu itself is a form of visual feedback to the user.
  // 2. Pending interactions should not have an artificially large end time
  //    just because a modal context menu is shown.
  // Note: Interaction ID assignment for the contextmenu event itself is
  // handled separately in InteractionIdTracker. This logic is strictly about
  // resolving the performance end time for preceding events.

  IterateEventTimingsByAnimationFrame(
      current_frame_index_, [&](auto& pending_entry) {
        if (!pending_entry->HasKnownEndTime()) {
          pending_entry->UpdateFallbackTime(
              fallback_time,
              FallbackReason::kInteractionInterruptedByContextMenu);
        }
      });
}

template <typename Callback>
void EventTiming::IterateEventTimingsByAnimationFrame(uint64_t frame_index,
                                                      Callback callback) {
  for (auto& entry : event_timing_entries_) {
    if (entry->GetEventTimingReportingInfo()->frame_index == frame_index) {
      callback(entry);
    }
  }
}

}  // namespace blink
