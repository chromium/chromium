// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/widget/input/input_handler_proxy.h"

#include <stddef.h>

#include <algorithm>

#include "base/check_op.h"
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/metrics/field_trial_params.h"
#include "base/metrics/histogram_macros.h"
#include "base/notreached.h"
#include "base/profiler/sample_metadata.h"
#include "base/task/common/task_annotator.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/default_tick_clock.h"
#include "base/time/time.h"
#include "base/trace_event/trace_event.h"
#include "base/tracing/protos/chrome_track_event.pbzero.h"
#include "base/types/optional_ref.h"
#include "build/build_config.h"
#include "cc/base/features.h"
#include "cc/input/browser_controls_offset_tag_modifications.h"
#include "cc/input/input_handler.h"
#include "cc/input/main_thread_scrolling_reason.h"
#include "cc/metrics/event_metrics.h"
#include "cc/trees/latency_info_swap_promise_monitor.h"
#include "components/input/features.h"
#include "services/tracing/public/cpp/perfetto/macros.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_input_event_attribution.h"
#include "third_party/blink/public/common/input/web_mouse_wheel_event.h"
#include "third_party/blink/public/common/input/web_pointer_event.h"
#include "third_party/blink/public/common/input/web_touch_event.h"
#include "third_party/blink/renderer/platform/widget/input/compositor_thread_event_queue.h"
#include "third_party/blink/renderer/platform/widget/input/cursor_control_handler.h"
#include "third_party/blink/renderer/platform/widget/input/elastic_overscroll_controller.h"
#include "third_party/blink/renderer/platform/widget/input/event_with_callback.h"
#include "third_party/blink/renderer/platform/widget/input/input_handler_proxy_client.h"
#include "third_party/blink/renderer/platform/widget/input/input_metrics.h"
#include "third_party/blink/renderer/platform/widget/input/scroll_predictor.h"
#include "ui/base/ui_base_features.h"
#include "ui/events/types/scroll_input_type.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "ui/latency/latency_info.h"

using ScrollThread = cc::InputHandler::ScrollThread;

namespace blink {
namespace {
using ::perfetto::protos::pbzero::ChromeLatencyInfo2;
using ::perfetto::protos::pbzero::TrackEvent;

cc::ScrollStateData CreateScrollStateDataForGesture(
    const WebGestureEvent& event,
    bool prevent_scroll_update_axis_locking = false) {
  cc::ScrollStateData scroll_state_data;
  if (event.SourceDevice() == WebGestureDevice::kScrollbar) {
    scroll_state_data.is_scrollbar_interaction = true;
  }
  switch (event.GetType()) {
    case WebInputEvent::Type::kGestureScrollBegin:
      scroll_state_data.position_x = event.PositionInWidget().x();
      scroll_state_data.position_y = event.PositionInWidget().y();

      // For GestureScrollBegin, we always honor rails_mode on delta hints.
      // InputHandler determines the scroller to latch to during
      // GestureScrollBegin. Using unlocked values can make it difficult for the
      // user to latch onto a parent scroller if we don't ignore tiny deltas in
      // the axis perpendicular to the user's movement.
      scroll_state_data.delta_x_hint =
          event.data.scroll_begin.rails_mode ==
                  ui::GestureScrollRailsMode::kVertical
              ? 0
              : -event.data.scroll_begin.delta_x_hint;
      scroll_state_data.delta_y_hint =
          event.data.scroll_begin.rails_mode ==
                  ui::GestureScrollRailsMode::kHorizontal
              ? 0
              : -event.data.scroll_begin.delta_y_hint;

      scroll_state_data.is_beginning = true;
      // On Mac, a GestureScrollBegin in the inertial phase indicates a fling
      // start.
      scroll_state_data.is_in_inertial_phase =
          (event.data.scroll_begin.inertial_phase ==
           WebGestureEvent::InertialPhaseState::kMomentum);
      scroll_state_data.delta_granularity =
          event.data.scroll_begin.delta_hint_units;

      if (cc::ElementId::IsValidInternalValue(
              event.data.scroll_begin.scrollable_area_element_id)) {
        cc::ElementId target_scroller(
            event.data.scroll_begin.scrollable_area_element_id);
        scroll_state_data.set_current_native_scrolling_element(target_scroller);

        scroll_state_data.main_thread_hit_tested_reasons =
            cc::MainThreadHitTestReasons::FromEnumBitmask(
                event.data.scroll_begin.main_thread_hit_tested_reasons);
      } else {
        // If a main thread hit test didn't yield a target we should have
        // discarded this event before this point.
        DCHECK_EQ(event.data.scroll_begin.main_thread_hit_tested_reasons, 0u);
      }

      break;
    case WebInputEvent::Type::kGestureScrollUpdate: {
      // For GestureScrollUpdate, locking is only applied if the latched
      // scroll node does not prevent axis locking (e.g. scroll-axis-lock !=
      // none).
      scroll_state_data.delta_x = (!prevent_scroll_update_axis_locking &&
                                   event.data.scroll_update.rails_mode ==
                                       ui::GestureScrollRailsMode::kVertical)
                                      ? 0
                                      : -event.data.scroll_update.delta_x;
      scroll_state_data.delta_y = (!prevent_scroll_update_axis_locking &&
                                   event.data.scroll_update.rails_mode ==
                                       ui::GestureScrollRailsMode::kHorizontal)
                                      ? 0
                                      : -event.data.scroll_update.delta_y;

      scroll_state_data.delta_x_unconstrained =
          -event.data.scroll_update.delta_x_unconstrained;
      scroll_state_data.delta_y_unconstrained =
          -event.data.scroll_update.delta_y_unconstrained;
      scroll_state_data.is_in_inertial_phase =
          event.data.scroll_update.inertial_phase ==
          WebGestureEvent::InertialPhaseState::kMomentum;
      scroll_state_data.delta_granularity =
          event.data.scroll_update.delta_units;
      break;
    }
    case WebInputEvent::Type::kGestureScrollEnd:
      scroll_state_data.is_ending = true;
      break;
    default:
      NOTREACHED();
  }
  scroll_state_data.is_direct_manipulation =
      event.SourceDevice() == WebGestureDevice::kTouchscreen;
  return scroll_state_data;
}

cc::ScrollState CreateScrollStateForInertialUpdate(
    const gfx::Vector2dF& delta) {
  cc::ScrollStateData scroll_state_data;
  scroll_state_data.delta_x = delta.x();
  scroll_state_data.delta_y = delta.y();
  scroll_state_data.delta_x_unconstrained = delta.x();
  scroll_state_data.delta_y_unconstrained = delta.y();
  scroll_state_data.is_in_inertial_phase = true;
  return cc::ScrollState(scroll_state_data);
}

ui::ScrollInputType GestureScrollInputType(WebGestureDevice device) {
  switch (device) {
    case WebGestureDevice::kTouchpad:
      return ui::ScrollInputType::kWheel;
    case WebGestureDevice::kTouchscreen:
      return ui::ScrollInputType::kTouchscreen;
    case WebGestureDevice::kSyntheticAutoscroll:
      return ui::ScrollInputType::kAutoscroll;
    case WebGestureDevice::kScrollbar:
      return ui::ScrollInputType::kScrollbar;
    case WebGestureDevice::kUninitialized:
      NOTREACHED();
  }
}

cc::SnapFlingController::GestureScrollType GestureScrollEventType(
    WebInputEvent::Type web_event_type) {
  switch (web_event_type) {
    case WebInputEvent::Type::kGestureScrollBegin:
      return cc::SnapFlingController::GestureScrollType::kBegin;
    case WebInputEvent::Type::kGestureScrollUpdate:
      return cc::SnapFlingController::GestureScrollType::kUpdate;
    case WebInputEvent::Type::kGestureScrollEnd:
      return cc::SnapFlingController::GestureScrollType::kEnd;
    default:
      NOTREACHED();
  }
}

cc::SnapFlingController::GestureScrollUpdateInfo GetGestureScrollUpdateInfo(
    const WebGestureEvent& event,
    bool is_overscroll) {
  cc::SnapFlingController::GestureScrollUpdateInfo info;
  info.delta = gfx::Vector2dF(-event.data.scroll_update.delta_x,
                              -event.data.scroll_update.delta_y);
  info.is_in_inertial_phase = event.data.scroll_update.inertial_phase ==
                              WebGestureEvent::InertialPhaseState::kMomentum;
  info.is_overscroll = is_overscroll;
  info.event_time = event.TimeStamp();
  return info;
}

cc::ScrollBeginThreadState RecordScrollingThread(
    bool scrolling_on_compositor_thread,
    bool blocked_on_main_at_begin,
    WebGestureDevice device,
    bool raster_inducing) {
  const char* kWheelHistogramName = "Renderer4.ScrollingThread.Wheel";
  const char* kTouchHistogramName = "Renderer4.ScrollingThread.Touch";

  auto status = cc::ScrollBeginThreadState::kScrollingOnMain;
  if (raster_inducing) {
    DCHECK(scrolling_on_compositor_thread);
    status =
        blocked_on_main_at_begin
            ? cc::ScrollBeginThreadState::kRasterInducingScrollBlockedOnMain
            : cc::ScrollBeginThreadState::kRasterInducingScroll;
  } else if (scrolling_on_compositor_thread) {
    status =
        blocked_on_main_at_begin
            ? cc::ScrollBeginThreadState::kScrollingOnCompositorBlockedOnMain
            : cc::ScrollBeginThreadState::kScrollingOnCompositor;
  }

  if (device == WebGestureDevice::kTouchscreen) {
    UMA_HISTOGRAM_ENUMERATION(kTouchHistogramName, status);
  } else if (device == WebGestureDevice::kTouchpad) {
    UMA_HISTOGRAM_ENUMERATION(kWheelHistogramName, status);
  } else if (device == WebGestureDevice::kScrollbar) {
    // TODO(crbug.com/1101502): Add support for
    // Renderer4.ScrollingThread.Scrollbar
  } else {
    NOTREACHED();
  }
  return status;
}

bool IsGestureScrollOrPinch(WebInputEvent::Type type) {
  switch (type) {
    case WebGestureEvent::Type::kGestureScrollBegin:
    case WebGestureEvent::Type::kGestureScrollUpdate:
    case WebGestureEvent::Type::kGestureScrollEnd:
    case WebGestureEvent::Type::kGesturePinchBegin:
    case WebGestureEvent::Type::kGesturePinchUpdate:
    case WebGestureEvent::Type::kGesturePinchEnd:
      return true;
    default:
      return false;
  }
}

bool ImmediatelyDispatchFirstScrollEventBeforeDeadline(
    cc::InputHandlerClient::ScrollEventDispatchMode mode) {
  return mode == cc::InputHandlerClient::ScrollEventDispatchMode::
                     kDispatchScrollEventsImmediately ||
         mode == cc::InputHandlerClient::ScrollEventDispatchMode::
                     kUseScrollPredictorForDeadline ||
         mode == cc::InputHandlerClient::ScrollEventDispatchMode::
                     kDispatchScrollEventsUntilDeadline;
}

// Determines if we have exceeded our internal deadline for dispatching input,
// when compared to `args`. Returns true when we are in the mode that supports
// this, and the deadline has been exceeded. With the exception of `args` being
// more than one VSync in the past. Otherwise returns false.
bool ShouldNotDispatchLateInputEvent(
    cc::InputHandlerClient::ScrollEventDispatchMode mode,
    double scroll_deadline_ratio,
    const viz::BeginFrameArgs& args,
    const base::TickClock* tick_clock) {
  // This will cause us to dispatch immediately. This is okay, as it is the
  // existing default behaviour. Input will still be processed and displayed.
  // There is just potentially increased latency for the remainder of the
  // scroll.
  if (mode != cc::InputHandlerClient::ScrollEventDispatchMode::
                  kDispatchScrollEventsUntilDeadline &&
      mode != cc::InputHandlerClient::ScrollEventDispatchMode::
                  kUseScrollPredictorForDeadline) {
    return false;
  }
  auto frame_time_delta = tick_clock->NowTicks() - args.frame_time;
  // If the `frame_time` is more than one VSync in the past, everything is
  // backed up. We should not throttle input delivery.
  if (frame_time_delta > args.interval) {
    return false;
  }
  auto deadline_delta = args.interval * scroll_deadline_ratio;
  // If `frame_time_delta` is beyond the `deadline_delta` then we should not
  // dispatch input. A late submission can lead to back pressure, causing future
  // frames to be skipped.
  //
  // This can occur when:
  //   1) Frame production was not properly stopped. Which would lead to us
  //      submitting an input that was intended for the next VSync
  //   2) We began subscribing to `OnBeginFrame`, however we receive an initial
  //      `BeginFrameArgs::MISSED` that is too far in the past.
  return frame_time_delta > deadline_delta;
}

}  // namespace

InputHandlerProxy::InputHandlerProxy(cc::InputHandler& input_handler,
                                     InputHandlerProxyClient* client)
    : client_(client),
      input_handler_(&input_handler),
      synchronous_input_handler_(nullptr),
      handling_gesture_on_impl_thread_(false),
      scroll_sequence_ignored_(false),
      current_overscroll_params_(nullptr),
      has_seen_first_gesture_scroll_update_after_begin_(false),
      tick_clock_(base::DefaultTickClock::GetInstance()),
      snap_fling_controller_(std::make_unique<cc::SnapFlingController>(this)),
      cursor_control_handler_(std::make_unique<CursorControlHandler>()),
      update_scroll_predictor_(base::FeatureList::IsEnabled(
          input::features::kUpdateScrollPredictorInputMapping)) {
  DCHECK(client);
  input_handler_->BindToClient(this);

  UpdateElasticOverscroll();
  compositor_event_queue_ = std::make_unique<CompositorThreadEventQueue>();
  scroll_predictor_ =
      (base::FeatureList::IsEnabled(blink::features::kResamplingScrollEvents) &&
       client->AllowsScrollResampling())
          ? std::make_unique<ScrollPredictor>()
          : nullptr;

  if (base::FeatureList::IsEnabled(blink::features::kSkipTouchEventFilter) &&
      GetFieldTrialParamValueByFeature(
          blink::features::kSkipTouchEventFilter,
          blink::features::kSkipTouchEventFilterFilteringProcessParamName) ==
          blink::features::
              kSkipTouchEventFilterFilteringProcessParamValueBrowserAndRenderer) {
    // Skipping filtering for touch events on renderer process is enabled.
    // Always skip filtering discrete events.
    skip_touch_filter_discrete_ = true;
    if (GetFieldTrialParamValueByFeature(
            blink::features::kSkipTouchEventFilter,
            blink::features::kSkipTouchEventFilterTypeParamName) ==
        blink::features::kSkipTouchEventFilterTypeParamValueAll) {
      // The experiment config also specifies to skip touchmove events.
      skip_touch_filter_all_ = true;
    }
  }
}

InputHandlerProxy::~InputHandlerProxy() {}

void InputHandlerProxy::WillShutdown() {
  elastic_overscroll_controller_.reset();
  input_handler_ = nullptr;
  SetPointerLockedOnInputThread(false);
  client_->WillShutdown();
}

void InputHandlerProxy::HandleInputEventWithLatencyInfo(
    std::unique_ptr<blink::WebCoalescedInputEvent> event,
    std::unique_ptr<cc::EventMetrics> metrics,
    EventDispositionCallback callback) {
  int64_t trace_id = event->latency_info().trace_id();
  TRACE_EVENT("input,benchmark,latencyInfo", "LatencyInfo.Flow",
              [&](perfetto::EventContext ctx) {
                base::TaskAnnotator::EmitTaskTimingDetails(ctx);
                ui::LatencyInfo::FillTraceEvent(
                    ctx, trace_id,
                    ChromeLatencyInfo2::Step::STEP_HANDLE_INPUT_EVENT_IMPL);
              });

  bool is_fling =
      (WebInputEvent::Type::kGestureScrollUpdate == event->Event().GetType() &&
       static_cast<const WebGestureEvent&>(event->Event())
               .data.scroll_update.inertial_phase ==
           WebGestureEvent::InertialPhaseState::kMomentum) ||
      (WebInputEvent::Type::kGestureScrollEnd == event->Event().GetType() &&
       static_cast<const WebGestureEvent&>(event->Event())
               .data.scroll_end.inertial_phase ==
           WebGestureEvent::InertialPhaseState::kMomentum);
  DCHECK(input_handler_);
  input_handler_->NotifyInputEvent(is_fling);

  // Prevent the events to be counted into INP metrics if there is an active
  // scroll.
  if (handling_gesture_on_impl_thread_) {
    event->EventPointer()->SetPreventCountingAsInteractionTrue();
  }

  auto event_with_callback = std::make_unique<EventWithCallback>(
      std::move(event), std::move(callback), std::move(metrics));

  enum {
    NO_SCROLL_PINCH = 0,
    ONGOING_SCROLL_PINCH = 1,
    SCROLL_PINCH = 2,
  };
  // Note: Other input can race ahead of gesture input as they don't have to go
  // through the queue, but we believe it's OK to do so.
  //
  // TODO(b/329346768): this allows Fling events to be dispatched immediately
  // rather than during the start of the VSync. Confirm if this is another
  // source of input events missing submitted frames.
  if (!IsGestureScrollOrPinch(event_with_callback->event().GetType())) {
    base::ScopedSampleMetadata metadata("Input.GestureScrollOrPinch",
                                        NO_SCROLL_PINCH,
                                        base::SampleMetadataScope::kProcess);
    DispatchSingleInputEvent(std::move(event_with_callback));
    return;
  } else if (event_with_callback->event().IsGestureScroll() &&
             event_with_callback->metrics()) {
    event_with_callback->metrics()->AsScroll()->set_begin_frame_args(
        current_begin_frame_args_);
  }

  base::ScopedSampleMetadata metadata(
      "Input.GestureScrollOrPinch",
      currently_active_gesture_device_.has_value() ? ONGOING_SCROLL_PINCH
                                                   : SCROLL_PINCH,
      base::SampleMetadataScope::kProcess);
  const auto& gesture_event =
      static_cast<const WebGestureEvent&>(event_with_callback->event());

  if (gesture_event.GetType() == WebGestureEvent::Type::kGestureScrollUpdate) {
    // To estimate the impact of empty GestureScrollUpdates on predictor
    // output quality, some experiment arms will skip them.
    const bool should_filter_out_event =
        (::features::kSendEmptyGestureScrollUpdateFilterOutEmptyUpdates.Get() &&
         gesture_event.data.scroll_update.delta_x == 0 &&
         gesture_event.data.scroll_update.delta_y == 0);
    if (should_filter_out_event) {
      event_with_callback->RunCallbacks(
          InputHandlerProxy::DID_HANDLE, event_with_callback->latency_info(),
          /*did_overscroll_params=*/nullptr,
          /*attribution=*/WebInputEventAttribution());
      return;
    }
  }

  const bool is_first_gesture_scroll_update =
      !has_seen_first_gesture_scroll_update_after_begin_ &&
      gesture_event.GetType() == WebGestureEvent::Type::kGestureScrollUpdate;

  if (gesture_event.GetType() == WebGestureEvent::Type::kGestureScrollBegin) {
    has_seen_first_gesture_scroll_update_after_begin_ = false;
  } else if (gesture_event.GetType() ==
             WebGestureEvent::Type::kGestureScrollUpdate) {
    has_seen_first_gesture_scroll_update_after_begin_ = true;
  }

  // Gesture scroll and pinch events must not bypass a non-empty
  // `compositor_event_queue_`, even when no scroll is active. Events can remain
  // queued after a scroll ends, e.g. when a main-thread hit test fails after
  // the frame deadline, or when DeliverInputForBeginFrame() leaves a future
  // GestureScrollBegin queued. An event from a new scroll sequence that jumped
  // ahead of them could be dispatched out of order, or a GestureScrollUpdate
  // could be coalesced with one from the previous sequence.
  if (!currently_active_gesture_device_.has_value() &&
      compositor_event_queue_->empty()) {
    // We have to dispatch the event to know whether the gesture sequence will
    // be handled by the compositor or not.
    DispatchSingleInputEvent(std::move(event_with_callback));
    return;
  }

  // While scrolling, if there were no enqueued events during
  // DeliverInputForBeginFrame we want to dispatch the first event immediately.
  // We will return to `enqueue_scroll_events_` once frame production has begun.
  if (compositor_event_queue_->empty() && gesture_event.IsScrollEvent() &&
      ImmediatelyDispatchFirstScrollEventBeforeDeadline(
          GetEffectiveScrollEventDispatchMode(gesture_event.SourceDevice())) &&
      !enqueue_scroll_events_) {
    DCHECK(currently_active_gesture_device_.has_value());
    // TODO(jonross): this will update to a prediction that is -5ms before
    // `current_begin_frame_args_.frame_time`. We should consider not
    // dispatching if `event_with_callback` is too old, and if we expect a
    // newer input event to still arrive in time.
    enqueue_scroll_events_ = true;

    // Only resample an event that is dispatched right away. An event that
    // cannot be dispatched yet is queued as is, so that it is resampled at most
    // once: by ProcessQueuedEventsUpToSampleTime() if a BeginFrame dispatches
    // it.
    if (IsEventDispatchBlocked(gesture_event.GetType(),
                               /*frame_aligned=*/false) ||
        ShouldNotDispatchLateInputEvent(
            GetEffectiveScrollEventDispatchMode(gesture_event.SourceDevice()),
            scroll_deadline_ratio_, current_begin_frame_args_, tick_clock_)) {
      compositor_event_queue_->Queue(std::move(event_with_callback));
      input_handler_->SetNeedsAnimateInput();
      return;
    }

    // Dispatch directly rather than pushing onto `compositor_event_queue_`, so
    // the queue only ever holds raw, un-resampled events.
    if (scroll_predictor_) {
      event_with_callback = scroll_predictor_->ResampleScrollEvents(
          std::move(event_with_callback), current_begin_frame_args_.frame_time,
          current_begin_frame_args_.interval, /*next_event=*/nullptr,
          /*next_event_metrics=*/nullptr);
    }
    DispatchSingleInputEvent(std::move(event_with_callback));
    return;
  }

  // TODO(bokan): This was added in https://crrev.com/c/557463 before async
  // wheel events. It's not clear to me why flushing on a scroll end would help
  // or why this is specific to wheel events but I suspect it's no longer needed
  // now that wheel scrolling uses non-blocking events.
  bool is_scroll_end_from_wheel =
      gesture_event.SourceDevice() == WebGestureDevice::kTouchpad &&
      gesture_event.GetType() == WebGestureEvent::Type::kGestureScrollEnd;

  // Wheel events have the same issue as the blocking touch issue above.
  // However, all wheel events are initially sent blocking and become
  // non-blocking on the first unconsumed event. We can therefore simply look
  // for the first scroll update in a wheel gesture.
  bool is_first_wheel_scroll_update =
      gesture_event.SourceDevice() == WebGestureDevice::kTouchpad &&
      is_first_gesture_scroll_update;

  bool queue_was_empty = compositor_event_queue_->empty();
  compositor_event_queue_->Queue(std::move(event_with_callback));

  // |synchronous_input_handler_| is WebView only. WebView has different
  // mechanisms and we want to forward all events immediately. While we normally
  // end up here when `enqueue_scroll_events_` is true, these edge cases will
  // cause input to be forwarded immediately, rather than enqueued.
  if (is_scroll_end_from_wheel || is_first_wheel_scroll_update ||
      synchronous_input_handler_) {
    DispatchQueuedInputEvents(false /* frame_aligned */);
  }
  if (queue_was_empty && !compositor_event_queue_->empty()) {
    input_handler_->SetNeedsAnimateInput();
  }
}

void InputHandlerProxy::ContinueScrollBeginAfterMainThreadHitTest(
    std::unique_ptr<blink::WebCoalescedInputEvent> event,
    std::unique_ptr<cc::EventMetrics> metrics,
    EventDispositionCallback callback,
    cc::ElementId hit_test_result) {
  DCHECK_EQ(event->Event().GetType(),
            WebGestureEvent::Type::kGestureScrollBegin);
  DCHECK(!scroll_begin_main_thread_hit_test_reasons_.empty());
  DCHECK(currently_active_gesture_device_);
  DCHECK(input_handler_);

  auto main_thread_hit_test_reasons =
      scroll_begin_main_thread_hit_test_reasons_;
  scroll_begin_main_thread_hit_test_reasons_ = {};

  // HandleGestureScrollBegin has logic to end an existing scroll when an
  // unexpected scroll begin arrives. We currently think we're in a scroll
  // because of the first ScrollBegin so clear this so we don't spurriously
  // call ScrollEnd. It will be set again in HandleGestureScrollBegin.
  currently_active_gesture_device_ = std::nullopt;
  currently_active_gesture_scroll_modifiers_ = std::nullopt;

  auto* gesture_event =
      static_cast<blink::WebGestureEvent*>(event->EventPointer());
  if (hit_test_result) {
    gesture_event->data.scroll_begin.scrollable_area_element_id =
        hit_test_result.GetInternalValue();
    gesture_event->data.scroll_begin.main_thread_hit_tested_reasons =
        main_thread_hit_test_reasons.ToEnumBitmask();

    if (metrics) {
      // The event is going to be re-processed on the compositor thread; so,
      // reset timstamps of following dispatch stages.
      metrics->ResetToDispatchStage(
          cc::EventMetrics::DispatchStage::kArrivedInRendererCompositor);
    }
    auto event_with_callback = std::make_unique<EventWithCallback>(
        std::move(event), std::move(callback), std::move(metrics));

    DispatchSingleInputEvent(std::move(event_with_callback));
  } else {
    // If the main thread failed to return a scroller for whatever reason,
    // consider the ScrollBegin to be dropped.
    scroll_sequence_ignored_ = true;
    WebInputEventAttribution attribution =
        PerformEventAttribution(event->Event());
    std::move(callback).Run(DROP_EVENT, std::move(event),
                            /*overscroll_params=*/nullptr, attribution,
                            std::move(metrics));
  }

  // We blocked the compositor gesture event queue while the hit test was
  // pending so scroll updates may be waiting in the queue. Now that the hit
  // test has resolved the scroll begin, flush the queue unless it is past the
  // frame deadline.
  if (!ShouldNotDispatchLateInputEvent(
          GetEffectiveScrollEventDispatchMode(currently_active_gesture_device_),
          scroll_deadline_ratio_, current_begin_frame_args_, tick_clock_)) {
    DispatchQueuedInputEvents(false /* frame_aligned */);
  }
  if (!compositor_event_queue_->empty()) {
    // Events remain queued if it is too late to dispatch them in this frame or
    // they cannot be dispatched yet. A BeginFrame that ran while the hit test
    // was pending may have consumed the earlier AnimateInput request, so
    // request another one.
    input_handler_->SetNeedsAnimateInput();
  }
}

void InputHandlerProxy::DispatchSingleInputEvent(
    std::unique_ptr<EventWithCallback> event_with_callback) {
  ui::LatencyInfo monitored_latency_info = event_with_callback->latency_info();
  std::unique_ptr<cc::LatencyInfoSwapPromiseMonitor>
      latency_info_swap_promise_monitor =
          input_handler_->CreateLatencyInfoSwapPromiseMonitor(
              &monitored_latency_info);

  current_overscroll_params_.reset();

  InputHandlerProxy::EventDisposition disposition =
      RouteToTypeSpecificHandler(event_with_callback.get());

  const WebInputEvent& event = event_with_callback->event();
  WebInputEventAttribution attribution;
  switch (disposition) {
    case DID_NOT_HANDLE:
    case DID_NOT_HANDLE_NON_BLOCKING:
    case DID_NOT_HANDLE_NON_BLOCKING_DUE_TO_FLING:
      attribution = PerformEventAttribution(event);
      break;
    default:
      if (!::features::IsCCSlimmingEnabled()) {
        // With CC Slimming enabled, we skip attribution since they are not
        // sent to the main thread.
        attribution = PerformEventAttribution(event);
      }
      break;
  }

  const WebGestureEvent::Type type = event.GetType();
  switch (type) {
    case WebGestureEvent::Type::kGestureScrollBegin:
    case WebGestureEvent::Type::kGesturePinchBegin:
      if (disposition == DID_HANDLE ||
          disposition == REQUIRES_MAIN_THREAD_HIT_TEST ||
          (disposition == DROP_EVENT && handling_gesture_on_impl_thread_)) {
        // REQUIRES_MAIN_THREAD_HIT_TEST means the scroll will be handled by
        // the compositor but needs to block until a hit test is performed by
        // Blink. We need to set this to indicate we're in a scroll so that
        // gestures are queued rather than dispatched immediately.
        // TODO(bokan): It's a bit of an open question if we need to also set
        // |handling_gesture_on_impl_thread_|. Ideally these two bits would be
        // merged. The queueing behavior is currently determined by having an
        // active gesture device or a non-empty `compositor_event_queue_`.
        //
        // DROP_EVENT and handling_gesture_on_impl_thread_ means that the
        // gesture was handled but the scroll was not consumed.
        currently_active_gesture_device_ =
            static_cast<const WebGestureEvent&>(event).SourceDevice();
        currently_active_gesture_scroll_modifiers_ = event.GetModifiers();
      }
      break;

    case WebGestureEvent::Type::kGestureScrollEnd:
    case WebGestureEvent::Type::kGesturePinchEnd:
      if (!handling_gesture_on_impl_thread_) {
        currently_active_gesture_device_ = std::nullopt;
        currently_active_gesture_scroll_modifiers_ = std::nullopt;
      }
      break;
    case WebInputEvent::Type::kTouchStart:
      if (static_cast<const WebTouchEvent&>(event).IsTouchSequenceStart()) {
        input_handler_->SetIsHandlingTouchSequence(true);
      }
      break;
    case WebInputEvent::Type::kTouchCancel:
    case WebInputEvent::Type::kTouchEnd:
      if (static_cast<const WebTouchEvent&>(event).IsTouchSequenceEnd()) {
        input_handler_->SetIsHandlingTouchSequence(false);
      }
      break;
    default:
      break;
  }

  // Will run callback for every original events.
  event_with_callback->RunCallbacks(disposition, monitored_latency_info,
                                    std::move(current_overscroll_params_),
                                    attribution);
}

bool InputHandlerProxy::IsEventDispatchBlocked(WebInputEvent::Type type,
                                               bool frame_aligned) const {
  // Block flushing the compositor gesture event queue while there's an async
  // scroll begin hit test outstanding. We'll flush the queue when the hit test
  // responds.
  if (!scroll_begin_main_thread_hit_test_reasons_.empty()) {
    return true;
  }

  // Defer scroll updates if they need to be frame-aligned.
  return type == WebGestureEvent::Type::kGestureScrollUpdate &&
         input_handler_->CurrentScrollNeedsFrameAlignment() && !frame_aligned;
}

bool InputHandlerProxy::HasQueuedEventsReadyForDispatch(
    bool frame_aligned,
    base::TimeTicks sample_time) const {
  if (compositor_event_queue_->empty()) {
    return false;
  }

  if (IsEventDispatchBlocked(compositor_event_queue_->PeekType(),
                             frame_aligned)) {
    return false;
  }

  // We delegate the check to the queue, which knows if the next event is
  // forced (backlog) or valid based on time.
  if (!compositor_event_queue_->IsNextEventReady(sample_time)) {
    return false;
  }

  return true;
}

void InputHandlerProxy::DispatchQueuedInputEvents(bool frame_aligned) {
  //  Coalesce all events in the queue before dispatching.
  auto sample_time = base::TimeTicks::Max();

  // Skip coalescing when no events can be dispatched, as coalescing resets
  // the backlog and updates held event timestamps.
  if (!HasQueuedEventsReadyForDispatch(frame_aligned, sample_time)) {
    return;
  }

  compositor_event_queue_->CoalesceEvents(sample_time);
  while (HasQueuedEventsReadyForDispatch(frame_aligned, sample_time)) {
    DispatchSingleInputEvent(compositor_event_queue_->Pop());
  }
}

bool InputHandlerProxy::GenerateAndDispatchSyntheticScrollPrediction(
    const viz::BeginFrameArgs& args) {
  // It is possible that a user can move their finger very slowly, or hold it in
  // place. When this occurs we can stop receiving input events, or they can be
  // so far apart that we cannot reliably create predictions. When that occurs
  // we do not create any synthetic events.
  if (!currently_active_gesture_device_.has_value() || !scroll_predictor_ ||
      !scroll_predictor_->HasPrediction(args.frame_time, args.interval) ||
      !scroll_begin_main_thread_hit_test_reasons_.empty()) {
    return false;
  }
  std::unique_ptr<EventWithCallback> event_with_callback =
      scroll_predictor_->GenerateSyntheticScrollUpdate(
          args.frame_time, args.interval,
          currently_active_gesture_device_.value(),
          currently_active_gesture_scroll_modifiers_.value_or(0));

  if (!event_with_callback) {
    return false;
  }

  int64_t trace_id = event_with_callback->latency_info().trace_id();
  TRACE_EVENT("input,benchmark,latencyInfo", "LatencyInfo.Flow",
              [&](perfetto::EventContext ctx) {
                base::TaskAnnotator::EmitTaskTimingDetails(ctx);
                ui::LatencyInfo::FillTraceEvent(
                    ctx, trace_id,
                    ChromeLatencyInfo2::Step::STEP_HANDLE_INPUT_EVENT_IMPL);
              });

  DispatchSingleInputEvent(std::move(event_with_callback));
  return true;
}

void InputHandlerProxy::UpdateElasticOverscroll() {
  bool can_use_elastic_overscroll = true;
#if !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_IOS)
  // On android, elastic overscroll introduces quite a bit of motion which can
  // effect those sensitive to it. Disable when prefers_reduced_motion_ is
  // disabled.
  can_use_elastic_overscroll = !prefers_reduced_motion_;
#endif
  if (!can_use_elastic_overscroll && elastic_overscroll_controller_) {
    elastic_overscroll_controller_.reset();
    input_handler_->DestroyScrollElasticityHelper();
  } else if (can_use_elastic_overscroll && !elastic_overscroll_controller_) {
    cc::ScrollElasticityHelper* scroll_elasticity_helper =
        input_handler_->CreateScrollElasticityHelper();
    if (scroll_elasticity_helper) {
      elastic_overscroll_controller_ =
          ElasticOverscrollController::Create(scroll_elasticity_helper);
    }
  }
}

void InputHandlerProxy::InjectScrollbarGestureScroll(
    const WebInputEvent::Type type,
    const gfx::PointF& position_in_widget,
    const cc::InputHandlerPointerResult& pointer_result,
    const ui::LatencyInfo& latency_info,
    const base::TimeTicks original_timestamp,
    const cc::EventMetrics* original_metrics) {
  gfx::Vector2dF scroll_delta = pointer_result.scroll_delta;

  std::unique_ptr<WebGestureEvent> synthetic_gesture_event =
      WebGestureEvent::GenerateInjectedScrollbarGestureScroll(
          type, original_timestamp, position_in_widget, scroll_delta,
          pointer_result.scroll_units);

  if (type == WebInputEvent::Type::kGestureScrollBegin) {
    // Gesture events for scrollbars are considered synthetic because they're
    // created in response to mouse events. Additionally, synthetic GSB(s) are
    // ignored by the blink::ElasticOverscrollController.
    synthetic_gesture_event->data.scroll_begin.synthetic = true;

    // This will avoid hit testing and directly scroll the scroller with the
    // provided element_id.
    synthetic_gesture_event->data.scroll_begin.scrollable_area_element_id =
        pointer_result.target_scroller.GetInternalValue();
  }

  // Send in a LatencyInfo with SCROLLBAR type so that the end to end latency
  // is calculated specifically for scrollbars.
  ui::LatencyInfo scrollbar_latency_info(latency_info);

  // This latency_info should not have already been scheduled for rendering -
  // i.e. it should be the original latency_info that was associated with the
  // input event that caused this scroll injection. If it has already been
  // scheduled it won't get queued to be shipped off with the CompositorFrame
  // when the gesture is handled.
  DCHECK(!scrollbar_latency_info.FindLatency(
      ui::INPUT_EVENT_LATENCY_RENDERING_SCHEDULED_IMPL_COMPONENT, nullptr));

  std::unique_ptr<cc::EventMetrics> metrics;
  if (type == WebInputEvent::Type::kGestureScrollUpdate) {
    // For injected GSUs, add a scroll update component to the latency info
    // so that it is properly classified as a scroll. If the last injected
    // gesture was a GSB, then this GSU is the first scroll update - mark
    // the LatencyInfo as such.
    scrollbar_latency_info.AddLatencyNumberWithTimestamp(
        !injected_scroll_tracker_.has_seen_scroll_update_after_begin()
            ? ui::INPUT_EVENT_LATENCY_FIRST_SCROLL_UPDATE_ORIGINAL_COMPONENT
            : ui::INPUT_EVENT_LATENCY_SCROLL_UPDATE_ORIGINAL_COMPONENT,
        original_timestamp);
    metrics = cc::ScrollUpdateEventMetrics::CreateFromExisting(
        synthetic_gesture_event->GetTypeAsUiEventType(),
        synthetic_gesture_event->GetScrollInputType(),
        /*is_inertial=*/false,
        !injected_scroll_tracker_.has_seen_scroll_update_after_begin()
            ? cc::ScrollUpdateEventMetrics::ScrollUpdateType::kStarted
            : cc::ScrollUpdateEventMetrics::ScrollUpdateType::kContinued,
        synthetic_gesture_event->data.scroll_update.delta_y,
        cc::EventMetrics::DispatchStage::kArrivedInRendererCompositor,
        original_metrics,
        injected_scroll_tracker_.scroll_begin_generated_timestamp(),
        injected_scroll_tracker_.scroll_begin_arrival_timestamp());
    injected_scroll_tracker_.OnScrollUpdate();
  } else {
    metrics = cc::ScrollEventMetrics::CreateFromExisting(
        synthetic_gesture_event->GetTypeAsUiEventType(),
        synthetic_gesture_event->GetScrollInputType(),
        /*is_inertial=*/false,
        cc::EventMetrics::DispatchStage::kArrivedInRendererCompositor,
        original_metrics,
        injected_scroll_tracker_.scroll_begin_generated_timestamp(),
        injected_scroll_tracker_.scroll_begin_arrival_timestamp());
    if (type == WebInputEvent::Type::kGestureScrollBegin) {
      injected_scroll_tracker_.OnScrollBegin(metrics.get());
    }
  }

  auto gesture_event_with_callback_update = std::make_unique<EventWithCallback>(
      std::make_unique<WebCoalescedInputEvent>(
          std::move(synthetic_gesture_event), scrollbar_latency_info),
      base::DoNothing(), std::move(metrics));

  bool needs_animate_input = compositor_event_queue_->empty();
  compositor_event_queue_->Queue(std::move(gesture_event_with_callback_update));

  if (needs_animate_input)
    input_handler_->SetNeedsAnimateInput();
}

bool HasScrollbarJumpKeyModifier(const WebInputEvent& event) {
#if BUILDFLAG(IS_MAC)
  // Mac uses the "Option" key (which is mapped to the enum "kAltKey").
  return event.GetModifiers() & WebInputEvent::kAltKey;
#else
  return event.GetModifiers() & WebInputEvent::kShiftKey;
#endif
}

InputHandlerProxy::EventDisposition
InputHandlerProxy::RouteToTypeSpecificHandler(
    EventWithCallback* event_with_callback) {
  DCHECK(input_handler_);

  cc::EventsMetricsManager::ScopedMonitor::DoneCallback done_callback;
  if (event_with_callback->metrics()) {
    event_with_callback->WillStartProcessingForMetrics();
    if (cc::ScrollEventMetrics* scroll =
            event_with_callback->metrics()->AsScroll()) {
      scroll->set_dispatch_args(
          cc::ScrollUpdateEventMetrics::DispatchBeginFrameArgs::From(
              current_begin_frame_args_));
    }
    done_callback = base::BindOnce(
        [](EventWithCallback* event, bool handled) {
          event->DidCompleteProcessingForMetrics();
          bool keep_metrics =
              handled ||
              cc::EventMetrics::ShouldKeepEvenWithoutCausingFrameUpdate(
                  event->metrics()->type());
          std::unique_ptr<cc::EventMetrics> result =
              keep_metrics ? event->TakeMetrics() : nullptr;
          return result;
        },
        event_with_callback);
  }
  auto scoped_event_monitor =
      input_handler_->GetScopedEventMetricsMonitor(std::move(done_callback));

  const WebInputEvent& event = event_with_callback->event();
  if (event.IsGestureScroll() &&
      (snap_fling_controller_->FilterEventForSnap(
          GestureScrollEventType(event.GetType())))) {
    return DROP_EVENT;
  }

  if (std::optional<InputHandlerProxy::EventDisposition> handled =
          cursor_control_handler_->ObserveInputEvent(event)) {
    return *handled;
  }

  switch (event.GetType()) {
    case WebInputEvent::Type::kMouseWheel:
      return HandleMouseWheel(static_cast<const WebMouseWheelEvent&>(event));

    case WebInputEvent::Type::kGestureScrollBegin:
      return HandleGestureScrollBegin(
          static_cast<const WebGestureEvent&>(event),
          event_with_callback->metrics());

    case WebInputEvent::Type::kGestureScrollUpdate:
      return HandleGestureScrollUpdate(
          static_cast<const WebGestureEvent&>(event),
          event_with_callback->metrics(),
          event_with_callback->latency_info().trace_id());

    case WebInputEvent::Type::kGestureScrollEnd:
      return HandleGestureScrollEnd(static_cast<const WebGestureEvent&>(event),
                                    event_with_callback->metrics());

    case WebInputEvent::Type::kGesturePinchBegin: {
      DCHECK(!gesture_pinch_in_progress_);
      const WebGestureEvent& gesture_event =
          static_cast<const WebGestureEvent&>(event);
      input_handler_->PinchGestureBegin(
          gfx::ToFlooredPoint(gesture_event.PositionInWidget()),
          GestureScrollInputType(gesture_event.SourceDevice()));
      gesture_pinch_in_progress_ = true;
      return DID_HANDLE;
    }

    case WebInputEvent::Type::kGesturePinchEnd: {
      DCHECK(gesture_pinch_in_progress_);
      gesture_pinch_in_progress_ = false;
      const WebGestureEvent& gesture_event =
          static_cast<const WebGestureEvent&>(event);
      input_handler_->PinchGestureEnd(
          gfx::ToFlooredPoint(gesture_event.PositionInWidget()));
      return DID_HANDLE;
    }

    case WebInputEvent::Type::kGesturePinchUpdate: {
      DCHECK(gesture_pinch_in_progress_);
      const WebGestureEvent& gesture_event =
          static_cast<const WebGestureEvent&>(event);
      input_handler_->PinchGestureUpdate(
          gesture_event.data.pinch_update.scale,
          gfx::ToFlooredPoint(gesture_event.PositionInWidget()));
      return DID_HANDLE;
    }

    case WebInputEvent::Type::kTouchStart:
      return HandleTouchStart(event_with_callback);

    case WebInputEvent::Type::kTouchMove:
      return HandleTouchMove(event_with_callback);

    case WebInputEvent::Type::kTouchEnd:
      return HandleTouchEnd(event_with_callback);

    case WebInputEvent::Type::kMouseDown: {
      // Only for check scrollbar captured
      const WebMouseEvent& mouse_event =
          static_cast<const WebMouseEvent&>(event);

      if (mouse_event.button == WebMouseEvent::Button::kLeft) {
        CHECK(input_handler_);
        // TODO(crbug.com/40106459): Pass in the modifier instead of a bool
        // once the refactor is done. For details, see
        // crbug.com/1016955.
        HandlePointerDown(event_with_callback, mouse_event.PositionInWidget());
      }

      return DID_NOT_HANDLE;
    }
    case WebInputEvent::Type::kMouseUp: {
      // Only for release scrollbar captured
      const WebMouseEvent& mouse_event =
          static_cast<const WebMouseEvent&>(event);
      CHECK(input_handler_);
      if (mouse_event.button == WebMouseEvent::Button::kLeft)
        HandlePointerUp(event_with_callback, mouse_event.PositionInWidget());
      return DID_NOT_HANDLE;
    }
    case WebInputEvent::Type::kMouseMove: {
      const WebMouseEvent& mouse_event =
          static_cast<const WebMouseEvent&>(event);
      // TODO(davemoore): This should never happen, but bug #326635 showed some
      // surprising crashes.
      CHECK(input_handler_);
      // This should stay in sync with EventHandler::HandleMouseMoveOrLeaveEvent
      // for main-thread scrollbar interactions.
      bool should_cancel_scrollbar_drag =
          (mouse_event.button == WebPointerProperties::Button::kNoButton &&
           !(mouse_event.GetModifiers() &
             WebInputEvent::Modifiers::kRelativeMotionEvent));
      HandlePointerMove(event_with_callback, mouse_event.PositionInWidget(),
                        should_cancel_scrollbar_drag);
      return DID_NOT_HANDLE;
    }
    case WebInputEvent::Type::kMouseLeave: {
      CHECK(input_handler_);
      input_handler_->MouseLeave();
      return DID_NOT_HANDLE;
    }
    // Fling gestures are handled only in the browser process and not sent to
    // the renderer.
    case WebInputEvent::Type::kGestureFlingStart:
    case WebInputEvent::Type::kGestureFlingCancel:
      NOTREACHED();

    default:
      break;
  }

  return DID_NOT_HANDLE;
}

WebInputEventAttribution InputHandlerProxy::PerformEventAttribution(
    const WebInputEvent& event) {
  if (!event_attribution_enabled_) {
    return WebInputEventAttribution(WebInputEventAttribution::kUnknown);
  }

  if (WebInputEvent::IsKeyboardEventType(event.GetType())) {
    // Keyboard events should be dispatched to the focused frame.
    return WebInputEventAttribution(WebInputEventAttribution::kFocusedFrame);
  } else if (WebInputEvent::IsMouseEventType(event.GetType()) ||
             event.GetType() == WebInputEvent::Type::kMouseWheel) {
    // Mouse events are dispatched based on their location in the DOM tree.
    // Perform frame attribution via cc.
    // TODO(acomminos): handle pointer locks, or provide a hint to the renderer
    //                  to check pointer lock state
    gfx::PointF point =
        static_cast<const WebMouseEvent&>(event).PositionInWidget();
    return WebInputEventAttribution(
        WebInputEventAttribution::kTargetedFrame,
        input_handler_->FindFrameElementIdAtPoint(point));
  } else if (WebInputEvent::IsGestureEventType(event.GetType())) {
    gfx::PointF point =
        static_cast<const WebGestureEvent&>(event).PositionInWidget();
    return WebInputEventAttribution(
        WebInputEventAttribution::kTargetedFrame,
        input_handler_->FindFrameElementIdAtPoint(point));
  } else if (WebInputEvent::IsTouchEventType(event.GetType())) {
    const auto& touch_event = static_cast<const WebTouchEvent&>(event);
    if (touch_event.touches_length == 0) {
      return WebInputEventAttribution(WebInputEventAttribution::kTargetedFrame,
                                      cc::ElementId());
    }

    // Use the first touch location to perform frame attribution, similar to
    // how the renderer host performs touch event dispatch.
    // https://cs.chromium.org/chromium/src/content/browser/renderer_host/render_widget_host_input_event_router.cc?l=808&rcl=10fe9d0a725d4ed7b69266a5936c525f0a5b26d3
    gfx::PointF point = touch_event.touches[0].PositionInWidget();
    const cc::ElementId targeted_element =
        input_handler_->FindFrameElementIdAtPoint(point);

    return WebInputEventAttribution(WebInputEventAttribution::kTargetedFrame,
                                    targeted_element);
  } else {
    return WebInputEventAttribution(WebInputEventAttribution::kUnknown);
  }
}

void InputHandlerProxy::RecordScrollBegin(
    WebGestureDevice device,
    cc::MainThreadHitTestReasons main_thread_hit_tested_reasons,
    cc::MainThreadRepaintReasons main_thread_repaint_reasons,
    bool raster_inducing) {
  if (device != WebGestureDevice::kTouchpad &&
      device != WebGestureDevice::kScrollbar &&
      device != WebGestureDevice::kTouchscreen) {
    return;
  }

  // This records whether a scroll is handled on the main or compositor
  // threads. Note: scrolls handled on the compositor but blocked on main due
  // to event handlers are still considered compositor scrolls.
  const bool is_compositor_scroll = main_thread_repaint_reasons.empty();

  std::optional<EventDisposition> disposition =
      (device == WebGestureDevice::kTouchpad ? mouse_wheel_result_
                                             : touch_result_);

  // Scrolling can be handled on the compositor thread but it might be blocked
  // on the main thread waiting for non-passive event handlers to process the
  // wheel/touch events (i.e. were they preventDefaulted?).
  bool blocked_on_main_thread_handler =
      disposition.has_value() && disposition == DID_NOT_HANDLE;

  bool blocked_on_main_at_begin =
      blocked_on_main_thread_handler || !main_thread_hit_tested_reasons.empty();

  auto scroll_start_state = RecordScrollingThread(
      is_compositor_scroll, blocked_on_main_at_begin, device, raster_inducing);
  input_handler_->RecordScrollBegin(GestureScrollInputType(device),
                                    scroll_start_state);

  // We never scroll "on main" from the perspective of cc::InputHandler, but we
  // still want to log reasons if the user will not see new pixels until the
  // next BeginMainFrame. These reasons are passed as
  // main_thread_repaint_reasons.
  cc::MainThreadScrollingOtherReasons other_reasons;
  if (blocked_on_main_thread_handler) {
    // We should also collect main thread scrolling reasons if a scroll event
    // scrolls on impl thread but is blocked by main thread event handlers.
    other_reasons.Put(
        device == WebGestureDevice::kTouchpad
            ? cc::MainThreadScrollingOtherReason::kWheelEventHandlerRegion
            : cc::MainThreadScrollingOtherReason::kTouchEventHandlerRegion);
  }

  RecordScrollReasonsMetric(device, main_thread_repaint_reasons,
                            main_thread_hit_tested_reasons, other_reasons);
}

InputHandlerProxy::EventDisposition InputHandlerProxy::HandleMouseWheel(
    const WebMouseWheelEvent& wheel_event) {
  const bool is_scrollbar_fade_in_at_may_begin_phase_enabled =
      base::FeatureList::IsEnabled(
          blink::features::kFadeInScrollbarWhenMouseWheelMayBegin);

  if (is_scrollbar_fade_in_at_may_begin_phase_enabled &&
      wheel_event.phase == WebMouseWheelEvent::kPhaseMayBegin) {
    mouse_wheel_result_ = DID_NOT_HANDLE_NON_BLOCKING;
    return *mouse_wheel_result_;
  }

  InputHandlerProxy::EventDisposition result = DROP_EVENT;

  if (wheel_event.dispatch_type ==
      WebInputEvent::DispatchType::kEventNonBlocking) {
    // The first wheel event in the sequence should be cancellable.
    DCHECK(wheel_event.phase != WebMouseWheelEvent::kPhaseBegan);
    // Noncancellable wheel events should have phase info.
    DCHECK(wheel_event.phase != WebMouseWheelEvent::kPhaseNone ||
           wheel_event.momentum_phase != WebMouseWheelEvent::kPhaseNone);

    // TODO(bokan): This should never happen but after changing
    // mouse_event_result_ to a std::optional, crashes indicate that it does
    // so |if| maintains prior behavior. https://crbug.com/1069760.
    if (mouse_wheel_result_.has_value()) {
      result = mouse_wheel_result_.value();
      if (wheel_event.phase == WebMouseWheelEvent::kPhaseEnded ||
          wheel_event.phase == WebMouseWheelEvent::kPhaseCancelled ||
          wheel_event.momentum_phase == WebMouseWheelEvent::kPhaseEnded ||
          wheel_event.momentum_phase == WebMouseWheelEvent::kPhaseCancelled) {
        mouse_wheel_result_.reset();
      } else {
        return result;
      }
    }
  }

  gfx::PointF position_in_widget = wheel_event.PositionInWidget();
  const bool use_locked_listener_properties =
      is_pointer_locked_ &&
      base::FeatureList::IsEnabled(features::kPointerLockWheelScrollTarget);
  const bool has_blocking_locked_listener =
      use_locked_listener_properties &&
      (pointer_lock_wheel_listener_properties_ ==
           cc::EventListenerProperties::kBlocking ||
       pointer_lock_wheel_listener_properties_ ==
           cc::EventListenerProperties::kBlockingAndPassive);
  if ((is_pointer_locked_ && !use_locked_listener_properties) ||
      has_blocking_locked_listener ||
      (!is_pointer_locked_ &&
       input_handler_->HasBlockingWheelEventHandlerAt(
           gfx::Point(position_in_widget.x(), position_in_widget.y())))) {
    result = DID_NOT_HANDLE;
  } else {
    cc::EventListenerProperties properties =
        use_locked_listener_properties
            ? pointer_lock_wheel_listener_properties_
            : input_handler_->GetEventListenerProperties(
                  cc::EventListenerClass::kMouseWheel);
    switch (properties) {
      case cc::EventListenerProperties::kBlockingAndPassive:
      case cc::EventListenerProperties::kPassive:
        result = DID_NOT_HANDLE_NON_BLOCKING;
        break;
      case cc::EventListenerProperties::kNone:
        result = DROP_EVENT;
        break;
      default:
        // If properties is kBlocking, and the event falls outside wheel event
        // handler region, we should handle it the same as kNone.
        result = DROP_EVENT;
    }
  }

  if (is_scrollbar_fade_in_at_may_begin_phase_enabled &&
      blink::features::kDeferFadeOutScrollbarUntilMouseWheelEnded.Get() &&
      result == DROP_EVENT) {
    // Do not drop began and cancelled events to ensure that the events are
    // forwarded to the main thread to start fading out scrollbars after a
    // MayBegin event.
    if (wheel_event.phase == WebMouseWheelEvent::kPhaseBegan ||
        wheel_event.momentum_phase == WebMouseWheelEvent::kPhaseBegan ||
        wheel_event.phase == WebMouseWheelEvent::kPhaseCancelled) {
      result = DID_NOT_HANDLE_NON_BLOCKING;
    }
  }

  mouse_wheel_result_ = result;
  return result;
}

InputHandlerProxy::EventDisposition InputHandlerProxy::HandleGestureScrollBegin(
    const WebGestureEvent& gesture_event,
    cc::EventMetrics* metrics) {
  TRACE_EVENT0("input", "InputHandlerProxy::HandleGestureScrollBegin");

  if (scroll_predictor_)
    scroll_predictor_->ResetOnGestureScrollBegin(gesture_event);

  // When a GSB is being handled, end any pre-existing gesture scrolls that are
  // in progress.
  if (currently_active_gesture_device_.has_value() &&
      handling_gesture_on_impl_thread_) {
    // TODO(crbug.com/40127913): Once crbug.com/40127913 is fixed, delete calls
    // to RecordScrollEnd.
    input_handler_->RecordScrollEnd(
        GestureScrollInputType(*currently_active_gesture_device_));
    InputHandlerScrollEnd(std::nullopt);
  }

  cc::ScrollState scroll_state(CreateScrollStateDataForGesture(gesture_event));
  cc::InputHandler::ScrollStatus scroll_status;
  const bool use_cached_scroll_target =
      is_pointer_locked_ &&
      base::FeatureList::IsEnabled(features::kPointerLockWheelScrollTarget) &&
      gesture_event.SourceDevice() == WebGestureDevice::kTouchpad &&
      !gesture_event.data.scroll_begin.target_viewport &&
      !scroll_state.target_element_id();
  if (use_cached_scroll_target && !pointer_lock_scroll_target_) {
    // Do not fall back to hit testing the hidden cursor when there is no
    // scrollable ancestor for the locked element.
    scroll_status.thread = ScrollThread::kScrollIgnored;
  } else if (gesture_event.data.scroll_begin.target_viewport) {
    scroll_status = input_handler_->RootScrollBegin(
        &scroll_state, GestureScrollInputType(gesture_event.SourceDevice()));
  } else {
    if (use_cached_scroll_target) {
      scroll_state.data()->set_current_native_scrolling_element(
          pointer_lock_scroll_target_);
      scroll_state.data()->target_element_id_is_starting_node = true;
    }
    scroll_status = input_handler_->ScrollBegin(
        &scroll_state, GestureScrollInputType(gesture_event.SourceDevice()));
  }
  // If we need a hit test from the main thread, we'll reinject this scroll
  // begin event once the hit test is complete so avoid everything below for
  // now, it'll be run on the second iteration.
  if (!scroll_status.main_thread_hit_test_reasons.empty()) {
    scroll_begin_main_thread_hit_test_reasons_ =
        scroll_status.main_thread_hit_test_reasons;
    return REQUIRES_MAIN_THREAD_HIT_TEST;
  }

  if (scroll_status.thread != ScrollThread::kScrollIgnored) {
    RecordScrollBegin(gesture_event.SourceDevice(),
                      scroll_state.main_thread_hit_tested_reasons(),
                      scroll_status.main_thread_repaint_reasons,
                      scroll_status.raster_inducing);
  }

  InputHandlerProxy::EventDisposition result = DID_NOT_HANDLE;
  scroll_sequence_ignored_ = false;
  in_inertial_scrolling_ = false;
  switch (scroll_status.thread) {
    case ScrollThread::kScrollOnImplThread:
      TRACE_EVENT_INSTANT("input", "Handle On Impl");
      handling_gesture_on_impl_thread_ = true;
      if (input_handler_->IsCurrentlyScrollingViewport())
        client_->DidStartScrollingViewport();
      // if the viewport cannot scroll, the scroll cannot be consumed so we
      // drop the event
      if (scroll_status.viewport_cannot_scroll)
        result = DROP_EVENT;
      else
        result = DID_HANDLE;
      break;
    case ScrollThread::kScrollIgnored:
      TRACE_EVENT_INSTANT("input", "Ignore Scroll");
      scroll_sequence_ignored_ = true;
      result = DROP_EVENT;
      break;
    default:
      NOTREACHED();
  }

  // TODO(bokan): Should we really be calling this in cases like DROP_EVENT and
  // DID_NOT_HANDLE_NON_BLOCKING_DUE_TO_FLING? I think probably not.
  if (elastic_overscroll_controller_ && result != DID_NOT_HANDLE) {
    HandleScrollElasticityOverscroll(
        gesture_event, cc::InputHandlerScrollResult(),
        input_handler_->LatchedScrollerElementId());
  }

  return result;
}

InputHandlerProxy::EventDisposition
InputHandlerProxy::HandleGestureScrollUpdate(
    const WebGestureEvent& gesture_event,
    cc::EventMetrics* metrics,
    int64_t trace_id) {
  TRACE_EVENT("input", "InputHandlerProxy::HandleGestureScrollUpdate",
              "trace_id", trace_id, "dx",
              -gesture_event.data.scroll_update.delta_x, "dy",
              -gesture_event.data.scroll_update.delta_y);
  const float provided_delta_x = gesture_event.data.scroll_update.delta_x;
  const float provided_delta_y = gesture_event.data.scroll_update.delta_y;

  if (scroll_sequence_ignored_) {
    TRACE_EVENT_INSTANT("input", "Scroll Sequence Ignored");
    return DROP_EVENT;
  }

  if (!handling_gesture_on_impl_thread_ && !gesture_pinch_in_progress_) {
    return DROP_EVENT;
  }

  const auto scroll_state_data = CreateScrollStateDataForGesture(
      gesture_event, input_handler_->prevent_scroll_axis_locking());
  in_inertial_scrolling_ = scroll_state_data.is_in_inertial_phase;

  TRACE_EVENT_INSTANT(
      "input", "DeltaUnits", "unit",
      static_cast<int>(gesture_event.data.scroll_update.delta_units));

  const cc::ElementId latched_element_id =
      input_handler_->LatchedScrollerElementId();
  bool is_overscroll =
      (elastic_overscroll_controller_ &&
       elastic_overscroll_controller_->CanOverscroll(latched_element_id) &&
       !elastic_overscroll_controller_->StretchAmount(latched_element_id)
            .IsZero());
  if (snap_fling_controller_->HandleGestureScrollUpdate(
          GetGestureScrollUpdateInfo(gesture_event, is_overscroll))) {
    handling_gesture_on_impl_thread_ = false;
    return DROP_EVENT;
  }

  base::TimeTicks event_time = gesture_event.TimeStamp();
  base::TimeDelta delay = base::TimeTicks::Now() - event_time;

  cc::InputHandlerScrollResult scroll_result =
      input_handler_->ScrollUpdate(cc::ScrollState(scroll_state_data), delay);

  if (scroll_result.hit_snap_constraint) {
    snap_fling_controller_->Finish();
    input_handler_->ScrollEnd(/*should_snap=*/true, std::nullopt);
  }

  if (is_only_empty_gsu_in_queue_) {
    UMA_HISTOGRAM_BOOLEAN("Event.ScrollJank.EmptyGestureScrollUpdateFrame",
                          scroll_result.did_scroll);
  }
  is_only_empty_gsu_in_queue_ = false;

  TRACE_EVENT(
      "input,input.scrolling",
      "InputHandlerProxy::HandleGestureScrollUpdate_Result",
      [&](perfetto::EventContext& ctx) {
        auto* event = ctx.event<perfetto::protos::pbzero::ChromeTrackEvent>();
        auto* scroll_data = event->set_scroll_deltas();
        scroll_data->set_trace_id(trace_id);
        scroll_data->set_provided_to_compositor_delta_x(provided_delta_x);
        scroll_data->set_provided_to_compositor_delta_y(provided_delta_y);
        scroll_data->set_visual_offset_x(
            scroll_result.current_visual_offset.x());
        scroll_data->set_visual_offset_y(
            scroll_result.current_visual_offset.y());
        scroll_data->set_did_overscroll_root(scroll_result.did_overscroll_root);
        scroll_data->set_unused_delta_x(scroll_result.unused_scroll_delta.x());
        scroll_data->set_unused_delta_y(scroll_result.unused_scroll_delta.y());
      });

  HandleOverscroll(gesture_event.PositionInWidget(), scroll_result,
                   gesture_event.SourceDevice());

  if (elastic_overscroll_controller_) {
    HandleScrollElasticityOverscroll(
        gesture_event, scroll_result,
        input_handler_->LatchedScrollerElementId());
  }

  if (metrics && scroll_result.needs_main_thread_repaint)
    metrics->set_requires_main_thread_update();

  return scroll_result.did_scroll ? DID_HANDLE : DROP_EVENT;
}

// TODO(gastonr): Ensure that redundant GSE(s) in the CompositorThreadEventQueue
// are handled gracefully. (i.e currently, when an ongoing scroll needs to end,
// we call RecordScrollEnd and InputHandlerScrollEnd synchronously. Ideally, we
// should end the scroll when the GSB is being handled).
InputHandlerProxy::EventDisposition InputHandlerProxy::HandleGestureScrollEnd(
    const WebGestureEvent& gesture_event,
    cc::EventMetrics* metrics) {
  TRACE_EVENT0("input", "InputHandlerProxy::HandleGestureScrollEnd");

  const cc::ElementId latched_element_id =
      input_handler_->LatchedScrollerElementId();

  if (scroll_sequence_ignored_) {
    DCHECK(!currently_active_gesture_device_.has_value());
    return DROP_EVENT;
  }

  input_handler_->RecordScrollEnd(
      GestureScrollInputType(gesture_event.SourceDevice()));

  if (!handling_gesture_on_impl_thread_) {
    DCHECK(!currently_active_gesture_device_.has_value());
    return DROP_EVENT;
  }

  if (!currently_active_gesture_device_.has_value() ||
      (currently_active_gesture_device_.value() !=
       gesture_event.SourceDevice()))
    return DROP_EVENT;

  cc::InputHandler::ScrollVector scroll_delta_vector{
      .scroll_delta =
          gfx::Vector2dF(-gesture_event.data.scroll_end.delta_x_compensated,
                         -gesture_event.data.scroll_end.delta_y_compensated),
      .granularity = gesture_event.data.scroll_end.delta_units,
  };
  cc::InputHandlerScrollEndResult result =
      InputHandlerScrollEnd(scroll_delta_vector);

  if (elastic_overscroll_controller_) {
    HandleScrollElasticityOverscroll(
        gesture_event, cc::InputHandlerScrollResult(), latched_element_id);
  }

  if (metrics && result.updates_need_main_thread_repaint) {
    metrics->set_requires_main_thread_update();
  }

  return DID_HANDLE;
}

cc::InputHandlerScrollEndResult InputHandlerProxy::InputHandlerScrollEnd(
    std::optional<cc::InputHandler::ScrollVector> scroll_state) {
  cc::InputHandlerScrollEndResult result =
      input_handler_->ScrollEnd(/*should_snap=*/true, scroll_state);
  handling_gesture_on_impl_thread_ = false;

  DCHECK(!gesture_pinch_in_progress_);
  currently_active_gesture_device_ = std::nullopt;
  currently_active_gesture_scroll_modifiers_ = std::nullopt;

  return result;
}

InputHandlerProxy::HitTestTouchEventResult InputHandlerProxy::HitTestTouchEvent(
    const WebTouchEvent& touch_event,
    bool* is_touching_scrolling_layer) {
  TRACE_EVENT1("input", "InputHandlerProxy::HitTestTouchEvent",
               "Needs allowed TouchAction",
               touch_event.touch_start_or_first_touch_move);
  *is_touching_scrolling_layer = false;
  EventDisposition result = DROP_EVENT;
  std::optional<cc::TouchAction> allowed_touch_action;
  if (touch_event.touch_start_or_first_touch_move) {
    allowed_touch_action = cc::TouchAction::kAuto;
  }

  // Note that the radius is mostly relevant in stylus handwriting scenarios.
  // For actions like swipe, we use the center point of the touch and ignore
  // nearby scrollers.
  const unsigned int hit_test_radius =
      (touch_event.touches_length == 1 &&
       (touch_event.touches[0].pointer_type ==
        WebPointerProperties::PointerType::kPen))
          ? handwriting_radius_
          : 0;
  for (size_t i = 0; i < touch_event.touches_length; ++i) {
    if (touch_event.GetType() == WebInputEvent::Type::kTouchStart &&
        touch_event.touches[i].state != WebTouchPoint::State::kStatePressed) {
      continue;
    }

    cc::TouchAction touch_action = cc::TouchAction::kAuto;
    const gfx::Point point(touch_event.touches[i].PositionInWidget().x(),
                           touch_event.touches[i].PositionInWidget().y());
    // TODO(crbug.com/355578906): This is just some rough math for now. The main
    // thread counterpart is AdjustPointerEvent. The buffer math on the main and
    // cc thread(s) need to match.
    const gfx::Rect viewport_touch_rect(
        point.x() - hit_test_radius, point.y() - hit_test_radius,
        std::max(unsigned(1), hit_test_radius * 2),
        std::max(unsigned(1), hit_test_radius * 2));
    cc::InputHandler::TouchStartOrMoveEventListenerType event_listener_type =
        input_handler_->EventListenerTypeForTouchStartOrMoveAt(
            viewport_touch_rect, &touch_action);
    if (touch_event.touch_start_or_first_touch_move &&
        touch_action != cc::TouchAction::kAuto) {
      TRACE_EVENT_INSTANT("input", "Adding TouchAction", "TouchAction",
                          cc::TouchActionToString(touch_action));
      *allowed_touch_action &= touch_action;
    }

    if (event_listener_type !=
        cc::InputHandler::TouchStartOrMoveEventListenerType::kNoHandler) {
      TRACE_EVENT_INSTANT("input", "HaveHandler", "Type", event_listener_type);

      *is_touching_scrolling_layer =
          event_listener_type ==
          cc::InputHandler::TouchStartOrMoveEventListenerType::
              kHandlerOnScrollingLayer;

      // A non-passive touch start / move will always set the allowed touch
      // action to TouchAction::kNone, and in that case we do not ack the event
      // from the compositor.
      if (touch_event.touch_start_or_first_touch_move &&
          *allowed_touch_action != cc::TouchAction::kNone) {
        TRACE_EVENT_INSTANT("input", "NonBlocking due to allowed touchaction");
        result = DID_NOT_HANDLE_NON_BLOCKING;
      } else {
        TRACE_EVENT_INSTANT("input", "DidNotHandle due to no touchaction");
        result = DID_NOT_HANDLE;
      }
      break;
    }
  }

  // If |result| is DROP_EVENT it wasn't processed above.
  if (result == DROP_EVENT) {
    auto event_listener_class = input_handler_->GetEventListenerProperties(
        cc::EventListenerClass::kTouchStartOrMove);
    TRACE_EVENT_INSTANT("input", "DropEvent", "listener", event_listener_class);
    switch (event_listener_class) {
      case cc::EventListenerProperties::kPassive:
        result = DID_NOT_HANDLE_NON_BLOCKING;
        break;
      case cc::EventListenerProperties::kBlocking:
        // The touch area rects above already have checked whether it hits
        // a blocking region. Since it does not the event can be dropped.
        result = DROP_EVENT;
        break;
      case cc::EventListenerProperties::kBlockingAndPassive:
        // There is at least one passive listener that needs to possibly
        // be notified so it can't be dropped.
        result = DID_NOT_HANDLE_NON_BLOCKING;
        break;
      case cc::EventListenerProperties::kNone:
        result = DROP_EVENT;
        break;
      default:
        NOTREACHED();
    }
  }

  // Depending on which arm of the SkipTouchEventFilter experiment we're on, we
  // may need to simulate a passive listener instead of dropping touch events.
  if (result == DROP_EVENT &&
      (skip_touch_filter_all_ ||
       (skip_touch_filter_discrete_ &&
        touch_event.GetType() == WebInputEvent::Type::kTouchStart))) {
    TRACE_EVENT_INSTANT("input", "Non blocking due to skip filter");
    result = DID_NOT_HANDLE_NON_BLOCKING;
  }

  // Merge |touch_result_| and |result| so the result has the highest
  // priority value according to the sequence; (DROP_EVENT,
  // DID_NOT_HANDLE_NON_BLOCKING, DID_NOT_HANDLE).
  if (!touch_result_.has_value() || touch_result_ == DROP_EVENT ||
      result == DID_NOT_HANDLE) {
    TRACE_EVENT_INSTANT("input", "Update touch_result_", "old",
                        (touch_result_ ? touch_result_.value() : -1), "new",
                        result);
    touch_result_ = result;
  }

  return {result, allowed_touch_action};
}

InputHandlerProxy::EventDisposition InputHandlerProxy::HandleTouchStart(
    EventWithCallback* event_with_callback) {
  TRACE_EVENT0("input", "InputHandlerProxy::HandleTouchStart");
  const auto& touch_event =
      static_cast<const WebTouchEvent&>(event_with_callback->event());

  bool is_touching_scrolling_layer;
  HitTestTouchEventResult hit_test_result =
      HitTestTouchEvent(touch_event, &is_touching_scrolling_layer);
  EventDisposition result = hit_test_result.disposition;
  DCHECK(hit_test_result.allowed_touch_action.has_value());
  cc::TouchAction allowed_touch_action = *hit_test_result.allowed_touch_action;
  TRACE_EVENT_INSTANT("input", "HitTest", "disposition", result);

  if (allowed_touch_action != cc::TouchAction::kNone &&
      touch_event.touches_length == 1) {
    DCHECK(touch_event.touches[0].state == WebTouchPoint::State::kStatePressed);
    cc::InputHandlerPointerResult pointer_result = HandlePointerDown(
        event_with_callback, touch_event.touches[0].PositionInWidget());
    if (pointer_result.type == cc::PointerResultType::kScrollbarScroll) {
      client_->SetAllowedTouchAction(allowed_touch_action);
      return DID_HANDLE;
    }
  }

  // main_thread_touch_sequence_start_disposition_ will indicate that touchmoves
  // in the sequence should be sent to the main thread if the touchstart event
  // was blocking. We may change |result| from DROP_EVENT if there is a touchend
  // listener so we need to update main_thread_touch_sequence_start_disposition_
  // here (before the check for a touchend listener) so that we send touchmoves
  // only IF we send the (blocking) touchstart.
  if (!(result == DID_HANDLE || result == DROP_EVENT))
    main_thread_touch_sequence_start_disposition_ = result;

  // If |result| is still DROP_EVENT look at the touch end handler as we may
  // not want to discard the entire touch sequence. Note this code is
  // explicitly after the assignment of the |touch_result_| in
  // HitTestTouchEvent so the touch moves are not sent to the main thread
  // un-necessarily.
  if (result == DROP_EVENT && input_handler_->GetEventListenerProperties(
                                  cc::EventListenerClass::kTouchEndOrCancel) !=
                                  cc::EventListenerProperties::kNone) {
    TRACE_EVENT_INSTANT("input", "NonBlocking due to TouchEnd handler");
    result = DID_NOT_HANDLE_NON_BLOCKING;
  }

  bool is_in_inertial_scrolling_on_impl =
      in_inertial_scrolling_ && handling_gesture_on_impl_thread_;
  if (is_in_inertial_scrolling_on_impl && is_touching_scrolling_layer) {
    // If the touchstart occurs during a fling, it will be ACK'd immediately
    // and it and its following touch moves will be dispatched as non-blocking.
    // Due to tap suppression on the browser side, this will reset the
    // browser-side touch action (see comment in
    // TouchActionFilter::FilterGestureEvent for GestureScrollBegin). Ensure we
    // send back an allowed_touch_action that matches this non-blocking behavior
    // rather than treating it as if it'll block.
    TRACE_EVENT_INSTANT("input", "NonBlocking due to fling");
    allowed_touch_action = cc::TouchAction::kAuto;
    result = DID_NOT_HANDLE_NON_BLOCKING_DUE_TO_FLING;
  }

  TRACE_EVENT_INSTANT("input", "Allowed TouchAction", "TouchAction",
                      cc::TouchActionToString(allowed_touch_action),
                      "disposition", result);
  client_->SetAllowedTouchAction(allowed_touch_action);

  return result;
}

InputHandlerProxy::EventDisposition InputHandlerProxy::HandleTouchMove(
    EventWithCallback* event_with_callback) {
  const auto& touch_event =
      static_cast<const WebTouchEvent&>(event_with_callback->event());
  TRACE_EVENT2("input", "InputHandlerProxy::HandleTouchMove", "touch_result",
               touch_result_.has_value() ? touch_result_.value() : -1,
               "is_start_or_first",
               touch_event.touch_start_or_first_touch_move);
  if (touch_event.touches_length == 1) {
    cc::InputHandlerPointerResult pointer_result = HandlePointerMove(
        event_with_callback, touch_event.touches[0].PositionInWidget(),
        false /* should_cancel_scrollbar_drag */);
    if (pointer_result.type == cc::PointerResultType::kScrollbarScroll) {
      return DID_HANDLE;
    }
  }
  // Hit test if this is the first touch move or we don't have any results
  // from a previous hit test.
  if (!touch_result_.has_value() ||
      touch_event.touch_start_or_first_touch_move) {
    bool is_touching_scrolling_layer;
    HitTestTouchEventResult hit_test_result;
    bool is_main_thread_touch_sequence_with_blocking_start =
        main_thread_touch_sequence_start_disposition_.has_value() &&
        main_thread_touch_sequence_start_disposition_.value() == DID_NOT_HANDLE;
    // If the touchmove occurs in a touch sequence that's being forwarded to
    // the main thread, we can avoid the hit test since we want to also forward
    // touchmoves in the sequence to the main thread.
    if (is_main_thread_touch_sequence_with_blocking_start) {
      touch_result_ = main_thread_touch_sequence_start_disposition_.value();
      hit_test_result.disposition = touch_result_.value();
      if (touch_event.touch_start_or_first_touch_move) {
        hit_test_result.allowed_touch_action = cc::TouchAction::kAuto;
      }
    } else {
      hit_test_result =
          HitTestTouchEvent(touch_event, &is_touching_scrolling_layer);
    }
    if (touch_event.touch_start_or_first_touch_move) {
      DCHECK(hit_test_result.allowed_touch_action.has_value());
      TRACE_EVENT_INSTANT(
          "input", "Allowed TouchAction", "TouchAction",
          cc::TouchActionToString(*hit_test_result.allowed_touch_action),
          "disposition", hit_test_result.disposition);
      client_->SetAllowedTouchAction(*hit_test_result.allowed_touch_action);
    }
    return hit_test_result.disposition;
  }
  return touch_result_.value();
}

InputHandlerProxy::EventDisposition InputHandlerProxy::HandleTouchEnd(
    EventWithCallback* event_with_callback) {
  const auto& touch_event =
      static_cast<const WebTouchEvent&>(event_with_callback->event());
  TRACE_EVENT1("input", "InputHandlerProxy::HandleTouchEnd", "num_touches",
               touch_event.touches_length);
  if (touch_event.touches_length == 1) {
    cc::InputHandlerPointerResult pointer_result = HandlePointerUp(
        event_with_callback, touch_event.touches[0].PositionInWidget());
    if (pointer_result.type == cc::PointerResultType::kScrollbarScroll) {
      return DID_HANDLE;
    }
  }

  if (touch_event.touches_length == 1)
    touch_result_.reset();

  if (main_thread_touch_sequence_start_disposition_.has_value())
    main_thread_touch_sequence_start_disposition_.reset();

  return DID_NOT_HANDLE;
}

void InputHandlerProxy::Animate(base::TimeTicks time) {
  if (elastic_overscroll_controller_)
    elastic_overscroll_controller_->Animate(time);

  snap_fling_controller_->Animate(time);

  // These animations can change the root scroll offset, so inform the
  // synchronous input handler.
  if (synchronous_input_handler_)
    input_handler_->RequestUpdateForSynchronousInputHandler();
}

void InputHandlerProxy::ReconcileElasticOverscrollAndRootScroll() {
  if (elastic_overscroll_controller_)
    elastic_overscroll_controller_->ReconcileStretchAndScroll();
  // This is called as a result of the starting of draw. We should return to
  // queueing events.
  enqueue_scroll_events_ = true;
}

void InputHandlerProxy::SetPrefersReducedMotion(bool prefers_reduced_motion) {
  if (prefers_reduced_motion_ == prefers_reduced_motion)
    return;
  prefers_reduced_motion_ = prefers_reduced_motion;

  UpdateElasticOverscroll();
}

void InputHandlerProxy::UpdateRootLayerStateForSynchronousInputHandler(
    const gfx::PointF& total_scroll_offset,
    const gfx::PointF& max_scroll_offset,
    const gfx::SizeF& scrollable_size,
    float page_scale_factor,
    float min_page_scale_factor,
    float max_page_scale_factor) {
  if (synchronous_input_handler_) {
    synchronous_input_handler_->UpdateRootLayerState(
        total_scroll_offset, max_scroll_offset, scrollable_size,
        page_scale_factor, min_page_scale_factor, max_page_scale_factor);
  }
}

void InputHandlerProxy::DeliverInputForBeginFrame(
    const viz::BeginFrameArgs& args) {
  if (GetEffectiveScrollEventDispatchMode(currently_active_gesture_device_) ==
      cc::InputHandlerClient::ScrollEventDispatchMode::
          kUseScrollPredictorForDeadline) {
    deadline_timer_.Stop();

    // Assume that the scheduler might delay the task execution by ~25%.
    const float slack_coefficient = 0.25;
    auto deadline = args.frame_time + args.interval * scroll_deadline_ratio_ *
                                          (1 - slack_coefficient);

    deadline_timer_.Start(
        FROM_HERE, deadline,
        base::BindOnce(&InputHandlerProxy::DeliverInputForDeadline,
                       base::Unretained(this)),
        base::subtle::DelayPolicy::kPrecise);
  }
  current_begin_frame_args_ = args;
  enqueue_scroll_events_ = !compositor_event_queue_->empty();
  // TODO(jonross): This occurs for more than just `BeginFrameArgs::MISSED`.
  // We likely need to cap the number of consecutive times duing which this
  // occurs. As we could have a slow device that just consistently starts
  // frame production after the deadline.
  if (enqueue_scroll_events_ &&
      args.type == viz::BeginFrameArgs::BeginFrameArgsType::MISSED &&
      ShouldNotDispatchLateInputEvent(
          GetEffectiveScrollEventDispatchMode(currently_active_gesture_device_),
          scroll_deadline_ratio_, current_begin_frame_args_, tick_clock_)) {
    input_handler_->SetNeedsAnimateInput();
    return;
  }

  if (!scroll_predictor_) {
    DispatchQueuedInputEvents(true /* frame_aligned */);
  }

  base::TimeTicks sample_time = base::TimeTicks::Max();
  if (update_scroll_predictor_ && scroll_predictor_ &&
      scroll_predictor_->ShouldResampleScrollEvents()) {
    base::TimeDelta latency = scroll_predictor_->ResampleLatency(args.interval);
    sample_time = args.frame_time + latency;
  }

  // Determine if we should attempt to generate a synthetic scroll event. This
  // is done in two main scenarios:
  // 1. The queue is empty and kUseScrollPredictorForEmptyQueue mode is enabled.
  // 2. The kUpdateScrollPredictorInputMapping feature and its
  // kGenerateSyntheticScrollPrediction param are both enabled.
  bool should_attempt_synthetic =
      scroll_predictor_ && scroll_predictor_->ShouldResampleScrollEvents() &&
      (GetEffectiveScrollEventDispatchMode(currently_active_gesture_device_) ==
           cc::InputHandlerClient::ScrollEventDispatchMode::
               kUseScrollPredictorForEmptyQueue ||
       (update_scroll_predictor_ &&
        input::features::kGenerateSyntheticScrollPrediction.Get()));

  if (should_attempt_synthetic) {
    if (!enqueue_scroll_events_) {
      // |compositor_event_queue_| is empty, try to generate a Synthetic
      // GestureScroll event.
      GenerateAndDispatchSyntheticScrollPrediction(args);
      enqueue_scroll_events_ = true;
    } else if (compositor_event_queue_->PeekType() ==
                   WebGestureEvent::Type::kGestureScrollUpdate &&
               compositor_event_queue_->PeekTimestamp() > sample_time) {
      // Queue has events, but the first event is for a future frame, attempt to
      // generate a synthetic event using the future event.
      GenerateSyntheticScrollPredictionFromFutureEvent(args);
    }
  }

  if (compositor_event_queue_->size() == 1) {
    const WebInputEvent* event = compositor_event_queue_->FirstOriginalEvent();
    is_only_empty_gsu_in_queue_ = static_cast<const WebGestureEvent*>(event)
                                          ->data.scroll_update.delta_x == 0 &&
                                  static_cast<const WebGestureEvent*>(event)
                                          ->data.scroll_update.delta_y == 0;
  }
  ProcessQueuedEventsUpToSampleTime(args, sample_time);

  compositor_event_queue_->DidFinishDispatch();

  // If the queue is not empty (e.g. events are in the future), we need to
  // ensure the scheduler requests another frame to process them. This is
  // applied when kUpdateScrollPredictorInputMapping is enabled, as it causes
  // events to be deferred.
  if (update_scroll_predictor_ && !compositor_event_queue_->empty()) {
    input_handler_->SetNeedsAnimateInput();
  }

  if (!queue_flushed_callback_.is_null()) {
    std::move(queue_flushed_callback_).Run();
  }
}

void InputHandlerProxy::GenerateSyntheticScrollPredictionFromFutureEvent(
    const viz::BeginFrameArgs& args) {
  DCHECK(compositor_event_queue_->PeekType() ==
         WebGestureEvent::Type::kGestureScrollUpdate);
  // Don't dispatch any input event while there's an async scroll begin hit test
  // outstanding.
  if (!scroll_begin_main_thread_hit_test_reasons_.empty()) {
    return;
  }

  if (compositor_event_queue_->FirstOriginalEvent()) {
    scroll_predictor_->UpdatePredictionForEventAfterSampleTime(
        *compositor_event_queue_->FirstOriginalEvent(),
        compositor_event_queue_->FirstMetrics());
  }

  bool synthetic_event_dispatched =
      GenerateAndDispatchSyntheticScrollPrediction(args);
  if (!synthetic_event_dispatched &&
      base::FeatureList::IsEnabled(
          input::features::kDispatchSingleEventIfNoPrediction)) {
    // Dispatch the first input event from the queue without coalescing with
    // other GSU/GPUs.
    DispatchSingleInputEvent(compositor_event_queue_->Pop());
  }
}

void InputHandlerProxy::ProcessQueuedEventsUpToSampleTime(
    const viz::BeginFrameArgs& args,
    base::TimeTicks sample_time) {
  // Coalesce scroll and pinch events in the |compositor_event_queue_| till
  // sample_time. It automatically includes the backlog.
  compositor_event_queue_->CoalesceEvents(sample_time);

  while (HasQueuedEventsReadyForDispatch(/*frame_aligned=*/true, sample_time)) {
    auto event_with_callback = compositor_event_queue_->Pop();
    const WebInputEvent* next_event = nullptr;
    const cc::EventMetrics* next_event_metrics = nullptr;
    // Provide the next event to the predictor ONLY if it's a GSU.
    if (compositor_event_queue_->PeekType() ==
        WebGestureEvent::Type::kGestureScrollUpdate) {
      next_event = compositor_event_queue_->FirstOriginalEvent();
      next_event_metrics = compositor_event_queue_->FirstMetrics();
    }

    auto event_to_dispatch = scroll_predictor_->ResampleScrollEvents(
        std::move(event_with_callback), args.frame_time, args.interval,
        next_event, next_event_metrics);
    DispatchSingleInputEvent(std::move(event_to_dispatch));
  }
}

void InputHandlerProxy::DeliverInputForHighLatencyMode() {
  // When prediction enabled, do not handle input after commit complete.
  if (!scroll_predictor_)
    DispatchQueuedInputEvents(false /* frame_aligned */);
}

void InputHandlerProxy::DeliverInputForDeadline() {
  if (last_deadline_call_for_frame_id_ == current_begin_frame_args_.frame_id) {
    return;
  }
  last_deadline_call_for_frame_id_ = current_begin_frame_args_.frame_id;

  auto effective_mode =
      GetEffectiveScrollEventDispatchMode(currently_active_gesture_device_);
  if (ShouldNotDispatchLateInputEvent(effective_mode, scroll_deadline_ratio_,
                                      current_begin_frame_args_, tick_clock_) ||
      effective_mode != cc::InputHandlerClient::ScrollEventDispatchMode::
                            kUseScrollPredictorForDeadline ||
      enqueue_scroll_events_) {
    return;
  }
  GenerateAndDispatchSyntheticScrollPrediction(current_begin_frame_args_);
}

void InputHandlerProxy::DidFinishImplFrame() {
  // While ReconcileElasticOverscrollAndRootScroll is called for the start of
  // draw. It is possible that there was no non-scrolling updates, which can
  // result in no draws. Once the frame production as ended we should return to
  // enqueuing scroll events.
  enqueue_scroll_events_ = true;
}

bool InputHandlerProxy::HasQueuedInput() const {
  return HasQueuedEventsReadyForDispatch(/*frame_aligned=*/true,
                                         base::TimeTicks::Max());
}

void InputHandlerProxy::SetScrollEventDispatchMode(
    ScrollEventDispatchMode mode,
    double scroll_deadline_ratio) {
  scroll_event_dispatch_mode_ = mode;
  scroll_deadline_ratio_ = scroll_deadline_ratio;
}

cc::InputHandlerClient::ScrollEventDispatchMode
InputHandlerProxy::GetEffectiveScrollEventDispatchMode(
    std::optional<blink::WebGestureDevice> device) const {
  // Non-touchscreen gestures (e.g., touchpad and wheel scrolls) do not support
  // resampling (which is touchscreen-only). Gating the VSync-aligned,
  // empty-queue scroll prediction mode (`kUseScrollPredictorForEmptyQueue`)
  // strictly to touchscreen inputs prevents introducing unnecessary
  // VSync-alignment delay on non-resampled inputs.
  if (scroll_event_dispatch_mode_ ==
          cc::InputHandlerClient::ScrollEventDispatchMode::
              kUseScrollPredictorForEmptyQueue &&
      device != WebGestureDevice::kTouchscreen) {
    return cc::InputHandlerClient::ScrollEventDispatchMode::
        kDispatchScrollEventsImmediately;
  }
  return scroll_event_dispatch_mode_;
}

void InputHandlerProxy::SetSynchronousInputHandler(
    SynchronousInputHandler* synchronous_input_handler) {
  synchronous_input_handler_ = synchronous_input_handler;
  if (synchronous_input_handler_)
    input_handler_->RequestUpdateForSynchronousInputHandler();
}

void InputHandlerProxy::SynchronouslySetRootScrollOffset(
    const gfx::PointF& root_offset) {
  DCHECK(synchronous_input_handler_);
  input_handler_->SetSynchronousInputHandlerRootScrollOffset(root_offset);
}

void InputHandlerProxy::SynchronouslyZoomBy(float magnify_delta,
                                            const gfx::Point& anchor) {
  DCHECK(synchronous_input_handler_);
  input_handler_->PinchGestureBegin(anchor, ui::ScrollInputType::kTouchscreen);
  input_handler_->PinchGestureUpdate(magnify_delta, anchor);
  input_handler_->PinchGestureEnd(anchor);
}

bool InputHandlerProxy::GetSnapFlingInfoAndSetAnimatingSnapTarget(
    const gfx::Vector2dF& current_delta,
    const gfx::Vector2dF& natural_displacement,
    gfx::PointF* initial_offset,
    gfx::PointF* target_offset) const {
  return input_handler_->GetSnapFlingInfoAndSetAnimatingSnapTarget(
      current_delta, natural_displacement, initial_offset, target_offset);
}

gfx::PointF InputHandlerProxy::ScrollByForSnapFling(
    const gfx::Vector2dF& delta) {
  cc::InputHandlerScrollResult scroll_result = input_handler_->ScrollUpdate(
      CreateScrollStateForInertialUpdate(delta), base::TimeDelta());
  if (scroll_result.hit_snap_constraint) {
    snap_fling_controller_->Finish();
    input_handler_->ScrollEnd(/*should_snap=*/true, std::nullopt);
  }
  return scroll_result.current_visual_offset;
}

void InputHandlerProxy::ScrollEndForSnapFling(bool did_finish) {
  input_handler_->ScrollEndForSnapFling(did_finish);
}

void InputHandlerProxy::RequestAnimationForSnapFling() {
  RequestAnimation();
}

void InputHandlerProxy::UpdateBrowserControlsState(
    cc::BrowserControlsState constraints,
    cc::BrowserControlsState current,
    bool animate,
    base::optional_ref<const cc::BrowserControlsOffsetTagModifications>
        offset_tag_modifications) {
  DCHECK(input_handler_);
  input_handler_->UpdateBrowserControlsState(constraints, current, animate,
                                             offset_tag_modifications);
}

void InputHandlerProxy::StartBrowserControlsAnimation(
    const cc::BrowserControlsAnimationParams& params) {
  DCHECK(input_handler_);
  input_handler_->StartBrowserControlsAnimation(params);
}

void InputHandlerProxy::FlushQueuedEventsForTesting() {
  // The queue is blocked while there's a ScrollBegin hit test in progress.
  CHECK(scroll_begin_main_thread_hit_test_reasons_.empty());

  DispatchQueuedInputEvents(/*frame_aligned=*/true);
  CHECK(compositor_event_queue_->empty());
}

cc::ElementId InputHandlerProxy::LatchedScrollerElementId() const {
  return input_handler_->LatchedScrollerElementId();
}
void InputHandlerProxy::HandleOverscroll(
    const gfx::PointF& causal_event_viewport_point,
    const cc::InputHandlerScrollResult& scroll_result,
    const blink::WebGestureDevice source_device) {
  DCHECK(client_);
  if (!scroll_result.did_overscroll_root)
    return;

  TRACE_EVENT("input", "InputHandlerProxy::DidOverscroll");

  // Bundle overscroll message with triggering event response, saving an IPC.
  current_overscroll_params_ = std::make_unique<DidOverscrollParams>();
  current_overscroll_params_->accumulated_overscroll =
      scroll_result.accumulated_root_overscroll;
  current_overscroll_params_->latest_overscroll_delta =
      scroll_result.unused_scroll_delta;
  current_overscroll_params_->causal_event_viewport_point =
      causal_event_viewport_point;
  current_overscroll_params_->overscroll_behavior =
      scroll_result.overscroll_behavior;
  current_overscroll_params_->source_device = source_device;
  return;
}

void InputHandlerProxy::RequestAnimation() {
  input_handler_->SetNeedsAnimateInput();
}

void InputHandlerProxy::HandleScrollElasticityOverscroll(
    const WebGestureEvent& gesture_event,
    const cc::InputHandlerScrollResult& scroll_result,
    cc::ElementId latched_element_id) {
  DCHECK(elastic_overscroll_controller_);
  if (!elastic_overscroll_controller_->CanOverscroll(latched_element_id)) {
    return;
  }

  elastic_overscroll_controller_->ObserveGestureEventAndResult(
      latched_element_id, gesture_event, scroll_result);
}

void InputHandlerProxy::SetTickClockForTesting(
    const base::TickClock* tick_clock) {
  tick_clock_ = tick_clock;
}

const cc::InputHandlerPointerResult InputHandlerProxy::HandlePointerDown(
    EventWithCallback* event_with_callback,
    const gfx::PointF& position) {
  CHECK(input_handler_);
  if (input_handler_->HitTest(position) !=
      cc::PointerResultType::kScrollbarScroll)
    return cc::InputHandlerPointerResult();

  // Since a kScrollbarScroll is about to commence, ensure that any existing
  // ongoing scroll is ended.
  if (currently_active_gesture_device_.has_value()) {
    DCHECK_NE(*currently_active_gesture_device_,
              WebGestureDevice::kUninitialized);
    if (gesture_pinch_in_progress_) {
      input_handler_->PinchGestureEnd(gfx::ToFlooredPoint(position));
    }
    if (handling_gesture_on_impl_thread_) {
      input_handler_->RecordScrollEnd(
          GestureScrollInputType(*currently_active_gesture_device_));
      InputHandlerScrollEnd(std::nullopt);
    }
  }

  // Generate GSB and GSU events and add them to the CompositorThreadEventQueue.
  // Note that the latency info passed in to InjectScrollbarGestureScroll is the
  // original LatencyInfo, not the one that may be currently monitored. The
  // currently monitored one may be modified by the call to
  // InjectScrollbarGestureScroll, as it will SetNeedsAnimateInput if the
  // CompositorThreadEventQueue is currently empty.
  // TODO(arakeri): Pass in the modifier instead of a bool once the refactor
  // (crbug.com/1022097) is done. For details, see crbug.com/1016955.
  const cc::InputHandlerPointerResult pointer_result =
      input_handler_->MouseDown(
          position, HasScrollbarJumpKeyModifier(event_with_callback->event()));
  InjectScrollbarGestureScroll(
      WebInputEvent::Type::kGestureScrollBegin, position, pointer_result,
      event_with_callback->latency_info(),
      event_with_callback->event().TimeStamp(), event_with_callback->metrics());

  // Don't need to inject GSU if the scroll offset is zero (this can be the case
  // where mouse down occurs on the thumb).
  if (!pointer_result.scroll_delta.IsZero()) {
    InjectScrollbarGestureScroll(WebInputEvent::Type::kGestureScrollUpdate,
                                 position, pointer_result,
                                 event_with_callback->latency_info(),
                                 event_with_callback->event().TimeStamp(),
                                 event_with_callback->metrics());
  }

  if (event_with_callback) {
    event_with_callback->SetScrollbarManipulationHandledOnCompositorThread();
  }

  return pointer_result;
}

const cc::InputHandlerPointerResult InputHandlerProxy::HandlePointerMove(
    EventWithCallback* event_with_callback,
    const gfx::PointF& position,
    bool should_cancel_scrollbar_drag) {
  if (should_cancel_scrollbar_drag &&
      input_handler_->ScrollbarScrollIsActive()) {
    // If we're in a scrollbar drag and we see a mousemove with no buttons
    // pressed, send a fake mouseup to cancel the drag. This can happen if the
    // window loses focus during the drag (e.g. from Alt-Tab or opening a
    // right-click context menu).
    auto mouseup_result = input_handler_->MouseUp(position);
    if (mouseup_result.type == cc::PointerResultType::kScrollbarScroll) {
      InjectScrollbarGestureScroll(WebInputEvent::Type::kGestureScrollEnd,
                                   position, mouseup_result,
                                   event_with_callback->latency_info(),
                                   event_with_callback->event().TimeStamp(),
                                   event_with_callback->metrics());
    }
  }

  cc::InputHandlerPointerResult pointer_result =
      input_handler_->MouseMoveAt(gfx::Point(position.x(), position.y()));
  if (pointer_result.type == cc::PointerResultType::kScrollbarScroll) {
    // Generate a GSU event and add it to the CompositorThreadEventQueue if
    // delta is non zero.
    if (!pointer_result.scroll_delta.IsZero()) {
      InjectScrollbarGestureScroll(WebInputEvent::Type::kGestureScrollUpdate,
                                   position, pointer_result,
                                   event_with_callback->latency_info(),
                                   event_with_callback->event().TimeStamp(),
                                   event_with_callback->metrics());
    }
    if (event_with_callback) {
      event_with_callback->SetScrollbarManipulationHandledOnCompositorThread();
    }
  }
  return pointer_result;
}

const cc::InputHandlerPointerResult InputHandlerProxy::HandlePointerUp(
    EventWithCallback* event_with_callback,
    const gfx::PointF& position) {
  cc::InputHandlerPointerResult pointer_result =
      input_handler_->MouseUp(position);
  if (pointer_result.type == cc::PointerResultType::kScrollbarScroll) {
    // Generate a GSE and add it to the CompositorThreadEventQueue.
    InjectScrollbarGestureScroll(WebInputEvent::Type::kGestureScrollEnd,
                                 position, pointer_result,
                                 event_with_callback->latency_info(),
                                 event_with_callback->event().TimeStamp(),
                                 event_with_callback->metrics());
    if (event_with_callback) {
      event_with_callback->SetScrollbarManipulationHandledOnCompositorThread();
    }
  }
  return pointer_result;
}

void InputHandlerProxy::SetHandwritingRadiusOnInputThread(
    int handwriting_radius) {
  if (handwriting_radius_ != handwriting_radius) {
    handwriting_radius_ = handwriting_radius;
  }
}

void InputHandlerProxy::SetPointerLockedOnInputThread(bool is_locked) {
  is_pointer_locked_ = is_locked;
}

void InputHandlerProxy::SetPointerLockedOnInputThread(
    bool is_locked,
    cc::ElementId scroll_target,
    cc::EventListenerProperties wheel_listener_properties) {
  is_pointer_locked_ = is_locked;
  if (is_locked) {
    pointer_lock_scroll_target_ = scroll_target;
    pointer_lock_wheel_listener_properties_ = wheel_listener_properties;
  } else {
    pointer_lock_scroll_target_ = cc::ElementId();
    pointer_lock_wheel_listener_properties_ =
        cc::EventListenerProperties::kNone;
  }
}

void InputHandlerProxy::SetPointerLockWheelListenerProperties(
    cc::EventListenerProperties properties) {
  if (is_pointer_locked_) {
    pointer_lock_wheel_listener_properties_ = properties;
  }
}

void InputHandlerProxy::SetDeferBeginMainFrame(
    bool defer_begin_main_frame) const {
  input_handler_->SetDeferBeginMainFrame(defer_begin_main_frame);
}

void InputHandlerProxy::RequestCallbackAfterEventQueueFlushed(
    base::OnceClosure callback) {
  CHECK(queue_flushed_callback_.is_null());
  if (HasQueuedEventsReadyForDispatch(
          /*frame_aligned*/ true, /* sample_time */ base::TimeTicks::Max())) {
    queue_flushed_callback_ = std::move(callback);
  } else {
    std::move(callback).Run();
  }
}

}  // namespace blink
