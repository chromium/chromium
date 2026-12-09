// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/input/render_widget_targeter.h"

#include <memory>
#include <utility>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/weak_auto_reset.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/rand_util.h"
#include "base/time/time.h"
#include "base/trace_event/trace_event.h"
#include "components/input/features.h"
#include "components/input/render_widget_host_view_input.h"
#include "components/viz/common/surfaces/frame_sink_id.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_mouse_wheel_event.h"
#include "third_party/perfetto/include/perfetto/tracing/track_event_args.h"
#include "ui/events/blink/blink_event_util.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/latency/latency_info.h"

namespace input {

namespace {

gfx::PointF ComputeEventLocation(const blink::WebInputEvent& event) {
  if (blink::WebInputEvent::IsMouseEventType(event.GetType()) ||
      event.GetType() == blink::WebInputEvent::Type::kMouseWheel) {
    return static_cast<const blink::WebMouseEvent&>(event).PositionInWidget();
  }
  if (blink::WebInputEvent::IsTouchEventType(event.GetType())) {
    return static_cast<const blink::WebTouchEvent&>(event)
        .touches[0]
        .PositionInWidget();
  }
  if (blink::WebInputEvent::IsGestureEventType(event.GetType()))
    return static_cast<const blink::WebGestureEvent&>(event).PositionInWidget();

  return gfx::PointF();
}

bool IsMouseMiddleClick(const blink::WebInputEvent& event) {
  return (event.GetType() == blink::WebInputEvent::Type::kMouseDown &&
          static_cast<const blink::WebMouseEvent&>(event).button ==
              blink::WebPointerProperties::Button::kMiddle);
}

constexpr base::TimeDelta kAsyncHitTestTimeout = base::Seconds(5);

}  // namespace

// static
bool RenderWidgetTargeter::IsWheelScrollEndEvent(
    const blink::WebInputEvent& event) {
  if (event.GetType() != blink::WebInputEvent::Type::kMouseWheel) {
    return false;
  }
  const auto& wheel = static_cast<const blink::WebMouseWheelEvent&>(event);
  const bool is_end =
      wheel.phase == blink::WebMouseWheelEvent::kPhaseEnded ||
      wheel.momentum_phase == blink::WebMouseWheelEvent::kPhaseEnded;
  return is_end && wheel.delta_x == 0 && wheel.delta_y == 0;
}

RenderWidgetTargetResult::RenderWidgetTargetResult() = default;

RenderWidgetTargetResult::RenderWidgetTargetResult(
    const RenderWidgetTargetResult&) = default;

RenderWidgetTargetResult::RenderWidgetTargetResult(
    RenderWidgetHostViewInput* in_view,
    bool in_should_query_view,
    std::optional<gfx::PointF> in_location)
    : view(in_view),
      should_query_view(in_should_query_view),
      target_location(in_location) {}

RenderWidgetTargetResult::~RenderWidgetTargetResult() = default;

RenderWidgetTargeter::TargetingRequest::TargetingRequest(
    base::WeakPtr<RenderWidgetHostViewInput> root_view,
    const blink::WebInputEvent& event,
    const ui::LatencyInfo& latency) {
  this->root_view = std::move(root_view);
  this->location = ComputeEventLocation(event);
  this->event = event.Clone();
  this->latency = latency;
}

RenderWidgetTargeter::TargetingRequest::TargetingRequest(
    base::WeakPtr<RenderWidgetHostViewInput> root_view,
    const gfx::PointF& location,
    RenderWidgetHostAtPointCallback callback) {
  this->root_view = std::move(root_view);
  this->location = location;
  this->callback = std::move(callback);
}

RenderWidgetTargeter::TargetingRequest::TargetingRequest(
    TargetingRequest&& request) = default;

RenderWidgetTargeter::TargetingRequest& RenderWidgetTargeter::TargetingRequest::
operator=(TargetingRequest&&) = default;

RenderWidgetTargeter::TargetingRequest::~TargetingRequest() = default;

void RenderWidgetTargeter::TargetingRequest::RunCallback(
    RenderWidgetHostViewInput* target,
    std::optional<gfx::PointF> point) {
  if (!callback.is_null()) {
    std::move(callback).Run(target ? target->GetInputWeakPtr() : nullptr,
                            point);
  }
}

bool RenderWidgetTargeter::TargetingRequest::MergeEventIfPossible(
    const blink::WebInputEvent& new_event) {
  if (event && !blink::WebInputEvent::IsTouchEventType(new_event.GetType()) &&
      !blink::WebInputEvent::IsGestureEventType(new_event.GetType()) &&
      event->CanCoalesce(new_event)) {
    event->Coalesce(new_event);
    location = ComputeEventLocation(*event);
    return true;
  }
  return false;
}

bool RenderWidgetTargeter::TargetingRequest::IsWebInputEventRequest() const {
  return !!event;
}

blink::WebInputEvent* RenderWidgetTargeter::TargetingRequest::GetEvent() {
  return event.get();
}

RenderWidgetHostViewInput*
RenderWidgetTargeter::TargetingRequest::GetRootView() const {
  return root_view.get();
}

void RenderWidgetTargeter::TargetingRequest::ResetRootView() {
  root_view.reset();
}

gfx::PointF RenderWidgetTargeter::TargetingRequest::GetLocation() const {
  return location;
}

const ui::LatencyInfo& RenderWidgetTargeter::TargetingRequest::GetLatency()
    const {
  return latency;
}

RenderWidgetTargeter::RenderWidgetTargeter(Delegate* delegate)
    : flush_queue_on_dropped_request_(base::FeatureList::IsEnabled(
          features::kFlushTargeterQueueOnDroppedRequest)),
      async_hit_test_timeout_delay_(kAsyncHitTestTimeout),
      trace_id_(base::RandUint64()),
      delegate_(delegate) {
  DCHECK(delegate_);
}

RenderWidgetTargeter::~RenderWidgetTargeter() = default;

void RenderWidgetTargeter::FindTargetAndDispatch(
    RenderWidgetHostViewInput* root_view,
    const blink::WebInputEvent& event,
    const ui::LatencyInfo& latency) {
  CHECK(root_view);
  DCHECK(blink::WebInputEvent::IsMouseEventType(event.GetType()) ||
         event.GetType() == blink::WebInputEvent::Type::kMouseWheel ||
         blink::WebInputEvent::IsTouchEventType(event.GetType()) ||
         (blink::WebInputEvent::IsGestureEventType(event.GetType()) &&
          (static_cast<const blink::WebGestureEvent&>(event).SourceDevice() ==
               blink::WebGestureDevice::kTouchscreen ||
           static_cast<const blink::WebGestureEvent&>(event).SourceDevice() ==
               blink::WebGestureDevice::kTouchpad)));

  if (!requests_.empty() &&
      (!flush_queue_on_dropped_request_ ||
       (request_in_flight_ && requests_.back().GetRootView() == root_view))) {
    auto& request = requests_.back();
    if (request.MergeEventIfPossible(event))
      return;
  }

  TargetingRequest request(root_view->GetInputWeakPtr(), event, latency);

  ResolveTargetingRequest(std::move(request));
}

void RenderWidgetTargeter::FindTargetAndCallback(
    RenderWidgetHostViewInput* root_view,
    const gfx::PointF& point,
    RenderWidgetHostAtPointCallback callback) {
  TargetingRequest request(root_view ? root_view->GetInputWeakPtr() : nullptr,
                           point, std::move(callback));

  ResolveTargetingRequest(std::move(request));
}

bool RenderWidgetTargeter::IsRegisteredTargetView(
    RenderWidgetHostViewInput* view) const {
  return view && view->GetViewRenderInputRouter() &&
         delegate_->FindViewFromFrameSinkId(view->GetFrameSinkId()) == view;
}

base::WeakAutoReset<RenderWidgetTargeter, bool>
RenderWidgetTargeter::MaybePreventNestedFlush() {
  if (!is_flushing_ && !requests_.empty() && flush_queue_on_dropped_request_) {
    return base::WeakAutoReset(weak_ptr_factory_.GetWeakPtr(),
                               &RenderWidgetTargeter::is_flushing_, true);
  }
  return {};
}

bool RenderWidgetTargeter::ResolvePendingAutoscroll(
    RenderWidgetHostViewInput* resolved_view) {
  if (!pending_autoscroll_view_) {
    return true;
  }
  base::WeakPtr<RenderWidgetHostViewInput> pending_view =
      std::exchange(pending_autoscroll_view_, nullptr)->GetInputWeakPtr();
  if (!pending_view || !pending_view->GetViewRenderInputRouter()) {
    return true;
  }
  const bool success = resolved_view &&
                       middle_click_result_.view == resolved_view &&
                       IsRegisteredTargetView(resolved_view) &&
                       pending_view.get() == resolved_view;
  base::WeakPtr<RenderWidgetTargeter> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  base::WeakAutoReset<RenderWidgetTargeter, bool> prevent_nested_flush =
      MaybePreventNestedFlush();
  pending_view->OnAutoscrollTargetResolved(success);
  if (!weak_this) {
    return false;
  }
  if (!success && pending_view) {
    delegate_->CancelAutoscroll(pending_view.get());
    if (!weak_this) {
      return false;
    }
  }
  return true;
}

void RenderWidgetTargeter::FoundRegisteredTarget(
    RenderWidgetHostViewInput* candidate,
    const gfx::PointF& location,
    TargetingRequest* request) {
  RenderWidgetHostViewInput* target =
      IsRegisteredTargetView(candidate) ? candidate : nullptr;
  FoundTarget(target,
              target ? std::optional<gfx::PointF>(location) : std::nullopt,
              request);
}

void RenderWidgetTargeter::ResolveTargetingRequest(TargetingRequest request) {
  if (request_in_flight_) {
    requests_.push_back(std::move(request));
    return;
  }

  RenderWidgetTargetResult result;
  // The view whose autoscroll is ended by this request. Its widget is told
  // once this request has been dispatched.
  base::WeakPtr<RenderWidgetHostViewInput> ended_autoscroll_view;
  auto* request_target = request.GetRootView();
  auto request_target_location = request.GetLocation();
  if (!request_target || !request_target->GetViewRenderInputRouter()) {
    FoundTarget(nullptr, std::nullopt, &request);
    return;
  }

  if (request.IsWebInputEventRequest()) {
    const blink::WebInputEvent::Type event_type = request.GetEvent()->GetType();
    const bool is_wheel_scroll_end = IsWheelScrollEndEvent(*request.GetEvent());
    if (!blink::WebInputEvent::IsMouseEventType(event_type) &&
        !is_wheel_scroll_end &&
        (is_autoscroll_in_progress_ || middle_click_result_.view)) {
      // Non-mouse input (touch, wheel, gesture) ends any active autoscroll and
      // clears the cached middle click so the incoming event is hit-tested
      // normally instead of bypassing hit-testing to the autoscrolling view.
      base::WeakPtr<RenderWidgetTargeter> weak_this =
          weak_ptr_factory_.GetWeakPtr();
      StopAutoscroll();
      if (!weak_this) {
        return;
      }
      request_target = request.GetRootView();
      if (!request_target || !request_target->GetViewRenderInputRouter()) {
        FoundTarget(nullptr, std::nullopt, &request);
        return;
      }
      if (request_in_flight_) {
        if (is_flushing_) {
          requests_.push_front(std::move(request));
        } else {
          requests_.push_back(std::move(request));
        }
        return;
      }
    }
    const bool is_mouse_down =
        event_type == blink::WebInputEvent::Type::kMouseDown;
    const bool is_touch_start =
        event_type == blink::WebInputEvent::Type::kTouchStart;
    const bool route_to_autoscroll =
        is_autoscroll_in_progress_ && !is_wheel_scroll_end;
    result = route_to_autoscroll ? middle_click_result_
                                 : delegate_->FindTargetSynchronously(
                                       request_target, *request.GetEvent());
    // `result.target_location` is utilized to update the position in widget for
    // an event. If we are in autoscroll mode, we used cached data. So we need
    // to update the target location of `result`.
    if (route_to_autoscroll) {
      gfx::PointF transformed_point;
      bool success =
          request_target && result.view &&
          request_target->TransformPointToCoordSpaceForView(
              request_target_location, result.view, &transformed_point);
      if (success) {
        result.target_location = transformed_point;
      } else {
        // The root to target transform failed (e.g. the embedding renderer's
        // HitTestRegionList no longer contains the cached target's
        // FrameSinkId). Drop the event rather than dispatching root-space
        // coordinates to a (potentially cross-origin) child target — this
        // matches every sibling call site (e.g.
        // RenderWidgetHostInputEventRouter::FindMouseEventTarget).
        result = RenderWidgetTargetResult();
      }

      if (is_mouse_down) {
        // The renderer leaves middle click autoscroll at the next mouse press.
        // Do not wait for it to report that: until autoscroll ends, every
        // event in the tab is sent to this one view. End the autoscroll now.
        // This press still goes to the autoscrolling view, so that its
        // renderer leaves autoscroll too, and later events are hit tested.
        //
        // The widget of that view is told that its autoscroll ended once this
        // press has been dispatched. Its renderer has to get the press first,
        // or it would treat the press as an ordinary click. The view is passed
        // to FoundTarget() rather than stored, so that a request that
        // re-enters during the dispatch cannot tell the widget early.
        if (middle_click_result_.view) {
          ended_autoscroll_view = middle_click_result_.view->GetInputWeakPtr();
        }
        is_autoscroll_in_progress_ = false;
        middle_click_result_ = RenderWidgetTargetResult();
      }
    } else if (is_mouse_down || is_touch_start) {
      // A middle click lets its target start autoscroll, but only until the
      // next pointer press.
      middle_click_result_ = RenderWidgetTargetResult();
      if (IsMouseMiddleClick(*request.GetEvent()) &&
          !result.should_query_view &&
          (!result.view || IsRegisteredTargetView(result.view))) {
        middle_click_result_ = result;
      }
    }
  } else {
    result = delegate_->FindTargetSynchronouslyAtPoint(request_target,
                                                       request_target_location);
  }
  RenderWidgetHostViewInput* target = result.view;
  const bool should_query_view = result.should_query_view;
  const std::optional<gfx::PointF> target_location = result.target_location;
  // Clear `result.view` before dispatching so the stack-local `raw_ptr` cannot
  // dangle if synchronous event dispatch destroys `target`.
  result.view = nullptr;
  if (should_query_view) {
    // A request that ends autoscroll uses the cached `middle_click_result_`,
    // which never needs a query.
    DCHECK(!ended_autoscroll_view);
    if (request.IsWebInputEventRequest() &&
        IsMouseMiddleClick(*request.GetEvent())) {
      middle_click_targeting_pending_ = true;
    }
    TRACE_EVENT("viz,benchmark", "Event.Pipeline",
                perfetto::Flow::Global(trace_id_), "step", "QueryClient(Start)",
                "event_location", request.GetLocation().ToString());

    // TODO(kenrb, sadrul): When all event types support asynchronous hit
    // testing, we should be able to have FindTargetSynchronously return the
    // view and location to use for the renderer hit test query.
    // Currently it has to return the surface hit test target, for event types
    // that ignore |result.should_query_view|, and therefore we have to use
    // root_view and the original event location for the initial query.
    // Do not compare hit test results if we are forced to do async hit testing
    // by HitTestQuery.
    QueryClient(request_target, request_target_location, nullptr, gfx::PointF(),
                std::move(request));
  } else {
    FoundTarget(target, target_location, &request,
                std::move(ended_autoscroll_view));
  }
}

void RenderWidgetTargeter::ViewWillBeDestroyed(
    RenderWidgetHostViewInput* view) {
  unresponsive_views_.erase(view);

  if (pending_autoscroll_view_ == view) {
    pending_autoscroll_view_ = nullptr;
  }

  if (middle_click_result_.view == view) {
    middle_click_result_ = RenderWidgetTargetResult();
    is_autoscroll_in_progress_ = false;
  }

  if (request_in_flight_ && request_in_flight_->GetRootView() == view) {
    request_in_flight_->ResetRootView();
  }
  for (auto& request : requests_) {
    if (request.GetRootView() == view) {
      request.ResetRootView();
    }
  }
}

bool RenderWidgetTargeter::HasEventsPendingDispatch() const {
  return request_in_flight_ || !requests_.empty();
}

RenderWidgetTargeter::AutoscrollStatus
RenderWidgetTargeter::SetIsAutoScrollInProgress(RenderWidgetHostViewInput* view,
                                                bool autoscroll_in_progress) {
  if (autoscroll_in_progress && (!view || view != middle_click_result_.view)) {
    if (!view) {
      return AutoscrollStatus::kFailed;
    }
    if (!middle_click_result_.view) {
      if (middle_click_targeting_pending_) {
        if (!IsRegisteredTargetView(view) ||
            (flush_queue_on_dropped_request_ && pending_autoscroll_view_ &&
             pending_autoscroll_view_ != view)) {
          return AutoscrollStatus::kFailed;
        }
        pending_autoscroll_view_ = view;
        return AutoscrollStatus::kDeferred;
      }
      // During testing it is possible for us to have never done any input
      // targeting. This is because WebDriver tests inject input events via
      // JavaScript, and are processed immediately by the test page. Thus
      // bypassing all input targeting in the Browser process.
      //
      // However Autoscroll and Flings are still driven by the Browser process.
      // In order to support these tests we enable autoscroll if we do not
      // have either a found target in `middle_click_result_.view` not a
      // pending targeting in `middle_click_targeting_pending_`.
      //
      // This is only allowed for a registered root view. Speculative and
      // prerendered main-frame views share the router and are not registered
      // targets; child frames (attached or detached) have `GetRootView() !=
      // view` and can only autoscroll after the browser targeted a middle click
      // to them, because their scrolls can bubble to an embedder.
      if (!IsRegisteredTargetView(view) || view->GetRootView() != view) {
        return AutoscrollStatus::kFailed;
      }
      // There is no middle click target to send every event to, so events
      // keep being hit tested during this autoscroll.
      return AutoscrollStatus::kProcessed;
    }
    return AutoscrollStatus::kFailed;
  }

  if (autoscroll_in_progress) {
    is_autoscroll_in_progress_ = true;
    return AutoscrollStatus::kProcessed;
  }

  if (pending_autoscroll_view_ == view) {
    pending_autoscroll_view_ = nullptr;
  }
  // Only the view that an autoscroll belongs to can end it. A renderer also
  // reports the end of an autoscroll that the browser rejected or has already
  // ended. That must not clear a more recent middle click, or the autoscroll
  // of another view.
  if (!is_autoscroll_in_progress_ || !view ||
      view != middle_click_result_.view) {
    return AutoscrollStatus::kProcessed;
  }
  is_autoscroll_in_progress_ = false;
  middle_click_result_ = RenderWidgetTargetResult();
  return AutoscrollStatus::kProcessed;
}

std::optional<gfx::PointF> RenderWidgetTargeter::GetMiddleClickTargetLocation(
    RenderWidgetHostViewInput* view) const {
  if (!view || view != middle_click_result_.view) {
    return std::nullopt;
  }
  return middle_click_result_.target_location;
}

void RenderWidgetTargeter::StopAutoscroll() {
  StopAutoscrollImpl(/*scoped_view=*/nullptr);
}

void RenderWidgetTargeter::StopAutoscrollForView(
    RenderWidgetHostViewInput* view) {
  if (!view) {
    return;
  }
  StopAutoscrollImpl(view);
}

void RenderWidgetTargeter::StopAutoscrollImpl(
    RenderWidgetHostViewInput* scoped_view) {
  if (!scoped_view) {
    middle_click_targeting_pending_ = false;
  }
  if (pending_autoscroll_view_ &&
      (!scoped_view || pending_autoscroll_view_ == scoped_view)) {
    if (!ResolvePendingAutoscroll(/*resolved_view=*/nullptr)) {
      return;
    }
  }
  if (!middle_click_result_.view ||
      (scoped_view && middle_click_result_.view != scoped_view)) {
    return;
  }
  base::WeakPtr<RenderWidgetHostViewInput> autoscroll_view;
  if (is_autoscroll_in_progress_) {
    autoscroll_view = middle_click_result_.view->GetInputWeakPtr();
  }
  is_autoscroll_in_progress_ = false;
  middle_click_result_ = RenderWidgetTargetResult();
  if (autoscroll_view) {
    delegate_->CancelAutoscroll(autoscroll_view.get());
  }
}

void RenderWidgetTargeter::CancelEndedAutoscroll(
    base::WeakPtr<RenderWidgetHostViewInput> ended_autoscroll_view) {
  if (ended_autoscroll_view) {
    delegate_->CancelAutoscroll(ended_autoscroll_view.get());
  }
}

void RenderWidgetTargeter::QueryClient(
    RenderWidgetHostViewInput* target,
    const gfx::PointF& target_location,
    RenderWidgetHostViewInput* last_request_target,
    const gfx::PointF& last_target_location,
    TargetingRequest request) {
  auto* rir = target ? target->GetViewRenderInputRouter() : nullptr;
  // |target_client| may not be set yet for this |target| on Mac, need to
  // understand why this happens. https://crbug.com/859492.
  // We do not verify hit testing result under this circumstance.
  if (!rir || !rir->input_target_client().is_bound() ||
      !rir->input_target_client().is_connected()) {
    FoundTarget(target, target_location, &request);
    return;
  }
  auto& target_client = rir->input_target_client();

  const gfx::PointF location = request.GetLocation();
  const uint32_t request_id = ++last_request_id_;
  base::WeakPtr<RenderWidgetHostViewInput> weak_last_target =
      last_request_target ? last_request_target->GetInputWeakPtr() : nullptr;

  request_in_flight_ = std::move(request);

  async_hit_test_timeout_.Start(
      FROM_HERE, async_hit_test_timeout_delay_,
      base::BindOnce(&RenderWidgetTargeter::AsyncHitTestTimedOut,
                     weak_ptr_factory_.GetWeakPtr(), target->GetInputWeakPtr(),
                     target_location, weak_last_target, last_target_location));

  // Recover gracefully by falling back to the current or parent target and
  // draining queued events if the remote renderer process crashes or closes the
  // InputTargetClient pipe while the async hit-test query is in flight.
  target_client.set_disconnect_handler(base::BindOnce(
      &RenderWidgetTargeter::OnInputTargetDisconnect,
      weak_ptr_factory_.GetWeakPtr(), target->GetInputWeakPtr(), request_id,
      target_location, weak_last_target, last_target_location));

  TRACE_EVENT("viz,benchmark", "Event.Pipeline",
              perfetto::Flow::Global(trace_id_), "step", "QueryClient",
              "event_location", location.ToString());

  target_client->FrameSinkIdAt(
      target_location, trace_id_,
      base::BindOnce(&RenderWidgetTargeter::FoundFrameSinkId,
                     weak_ptr_factory_.GetWeakPtr(), target->GetInputWeakPtr(),
                     request_id, target_location, weak_last_target,
                     last_target_location));
}

void RenderWidgetTargeter::FlushEventQueue() {
  if (is_flushing_) {
    return;
  }
  if (request_in_flight_ || requests_.empty()) {
    delegate_->SetEventsBeingFlushed(false);
    return;
  }

  base::WeakPtr<RenderWidgetTargeter> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  base::WeakAutoReset<RenderWidgetTargeter, bool> reset_flushing =
      MaybePreventNestedFlush();

  bool events_being_flushed = false;
  while (!request_in_flight_ && !requests_.empty()) {
    auto request = std::move(requests_.front());
    requests_.pop_front();
    // The root-view has gone away. Ignore web input events, run any point
    // targeting callback with nullptr so callers do not hang, and process the
    // next queued entry.
    if (!request.GetRootView() ||
        (!request.GetRootView()->GetViewRenderInputRouter() &&
         flush_queue_on_dropped_request_)) {
      if (!request.IsWebInputEventRequest() &&
          flush_queue_on_dropped_request_) {
        request.RunCallback(nullptr, std::nullopt);
        if (!weak_this) {
          return;
        }
      }
      continue;
    }

    // Only notify the delegate once that the current event queue is being
    // flushed. Once all the events are flushed, notify the delegate again.
    if (!events_being_flushed) {
      delegate_->SetEventsBeingFlushed(true);
      events_being_flushed = true;
    }
    ResolveTargetingRequest(std::move(request));
    if (!weak_this) {
      return;
    }
  }
  delegate_->SetEventsBeingFlushed(false);
}

void RenderWidgetTargeter::FoundFrameSinkId(
    base::WeakPtr<RenderWidgetHostViewInput> target,
    uint32_t request_id,
    const gfx::PointF& target_location,
    base::WeakPtr<RenderWidgetHostViewInput> last_request_target,
    const gfx::PointF& last_target_location,
    const viz::FrameSinkId& frame_sink_id,
    const gfx::PointF& transformed_location) {
  if (request_id != last_request_id_ || !request_in_flight_) {
    // This is a response to a request that already timed out, so the event
    // should have already been dispatched. Mark the renderer as responsive
    // and otherwise ignore this response.
    if (target) {
      unresponsive_views_.erase(target.get());
    }
    return;
  }

  if (!target && !flush_queue_on_dropped_request_) {
    return;
  }

  TargetingRequest request = std::move(request_in_flight_.value());
  request_in_flight_.reset();
  async_hit_test_timeout_.Stop();
  if (target) {
    if (auto* rir = target->GetViewRenderInputRouter()) {
      rir->input_target_client().set_disconnect_handler(base::OnceClosure());
    }
  }

  if (!IsRegisteredTargetView(target.get())) {
    FoundRegisteredTarget(last_request_target.get(), last_target_location,
                          &request);
    return;
  }

  if ((!request.GetRootView() ||
       !request.GetRootView()->GetViewRenderInputRouter()) &&
      flush_queue_on_dropped_request_) {
    FoundTarget(nullptr, std::nullopt, &request);
    return;
  }

  // Ensure the returned view is a valid descendant of the frame we queried
  // (|target.get()|) to prevent a compromised renderer from redirecting input.
  RenderWidgetHostViewInput* resolved_view =
      delegate_->FindViewFromFrameSinkId(frame_sink_id, target.get());
  if (resolved_view && !IsRegisteredTargetView(resolved_view)) {
    resolved_view = nullptr;
  }

  if (resolved_view && resolved_view != target.get()) {
    // Validate that the renderer-supplied transformed_location is geometrically
    // consistent with the original target_location. A compromised parent
    // renderer could lie about the local coordinates to redirect input to
    // arbitrary areas of a child frame. We verify this by transforming the
    // coordinate from the resolved sub-frame view's space (`resolved_view`)
    // back to the queried target view's space (`target`) and comparing it with
    // `target_location`.
    gfx::PointF computed_point;
    if (resolved_view->TransformPointToCoordSpaceForView(
            transformed_location, target.get(), &computed_point)) {
      constexpr float kEpsilon = 2.0f;
      if (!computed_point.IsWithinDistance(target_location, kEpsilon)) {
        resolved_view = nullptr;
      }
    } else {
      resolved_view = nullptr;
    }
  }

  // Compute final target and location.
  RenderWidgetHostViewInput* final_view =
      resolved_view ? resolved_view : target.get();
  gfx::PointF final_location =
      resolved_view ? transformed_location : target_location;

  // If a client returned an embedded target, then it might be necessary to
  // continue asking the clients until a client claims an event for itself.
  if (final_view == target.get() ||
      unresponsive_views_.find(final_view) != unresponsive_views_.end() ||
      !delegate_->ShouldContinueHitTesting(final_view)) {
    // Reduced scope is required since FoundTarget can trigger another query
    // which would end up linked to the current query.
    {
      TRACE_EVENT("viz,benchmark", "Event.Pipeline",
                  perfetto::TerminatingFlow::Global(trace_id_), "step",
                  "FoundTarget");
    }

    base::WeakPtr<RenderWidgetHostViewInput> weak_final_view =
        final_view ? final_view->GetInputWeakPtr() : nullptr;
    if (middle_click_targeting_pending_ && request.IsWebInputEventRequest() &&
        IsMouseMiddleClick(*request.GetEvent())) {
      middle_click_targeting_pending_ = false;
      if (IsRegisteredTargetView(request.GetRootView())) {
        middle_click_result_ = {final_view, /*should_query_view=*/false,
                                final_location};
      } else {
        middle_click_result_ = RenderWidgetTargetResult();
      }
      if (!ResolvePendingAutoscroll(final_view)) {
        return;
      }
      const bool root_registered =
          IsRegisteredTargetView(request.GetRootView());
      if (!root_registered || !IsRegisteredTargetView(weak_final_view.get())) {
        middle_click_result_ = RenderWidgetTargetResult();
        is_autoscroll_in_progress_ = false;
      }
      if (!root_registered) {
        request.ResetRootView();
      }
    }

    FoundRegisteredTarget(weak_final_view.get(), final_location, &request);
  } else {
    QueryClient(final_view, final_location, target.get(), target_location,
                std::move(request));
  }
}

void RenderWidgetTargeter::FoundTarget(
    RenderWidgetHostViewInput* target,
    const std::optional<gfx::PointF>& target_location,
    TargetingRequest* request,
    base::WeakPtr<RenderWidgetHostViewInput> ended_autoscroll_view) {
  DCHECK(request);
  base::WeakPtr<RenderWidgetTargeter> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  base::WeakPtr<RenderWidgetHostViewInput> weak_target =
      target ? target->GetInputWeakPtr() : nullptr;
  const bool is_middle_click = request->IsWebInputEventRequest() &&
                               IsMouseMiddleClick(*request->GetEvent());
  const bool was_middle_click_pending =
      is_middle_click && middle_click_targeting_pending_;
  if (is_middle_click) {
    middle_click_targeting_pending_ = false;
    if (pending_autoscroll_view_) {
      if (!ResolvePendingAutoscroll(/*resolved_view=*/nullptr)) {
        return;
      }
      if (!IsRegisteredTargetView(request->GetRootView())) {
        request->ResetRootView();
      }
      if (!IsRegisteredTargetView(weak_target.get())) {
        weak_target.reset();
      }
    }
  }

  target = weak_target.get();
  std::optional<gfx::PointF> resolved_location = target_location;
  if (!target || !target->GetViewRenderInputRouter()) {
    target = nullptr;
    resolved_location = std::nullopt;
  }

  // RenderWidgetHostViewMac can be deleted asynchronously, in which case the
  // View will be valid but there will no longer be a RenderWidgetHostImpl.
  if (!request->GetRootView() ||
      !request->GetRootView()->GetViewRenderInputRouter()) {
    {
      base::WeakAutoReset<RenderWidgetTargeter, bool> prevent_nested_flush =
          MaybePreventNestedFlush();
      CancelEndedAutoscroll(std::move(ended_autoscroll_view));
      if (!weak_this) {
        return;
      }
    }
    if (!flush_queue_on_dropped_request_) {
      return;
    }
    if (!request->IsWebInputEventRequest()) {
      base::WeakAutoReset<RenderWidgetTargeter, bool> prevent_nested_flush =
          MaybePreventNestedFlush();
      request->RunCallback(nullptr, std::nullopt);
      if (!weak_this) {
        return;
      }
    }
    FlushEventQueue();
    return;
  }

  if (was_middle_click_pending && !is_autoscroll_in_progress_ &&
      !middle_click_result_.view &&
      IsRegisteredTargetView(request->GetRootView()) &&
      IsRegisteredTargetView(target)) {
    middle_click_result_ = {target, /*should_query_view=*/false,
                            resolved_location};
  }

  {
    base::WeakAutoReset<RenderWidgetTargeter, bool> prevent_nested_flush =
        MaybePreventNestedFlush();
    if (request->IsWebInputEventRequest()) {
      delegate_->DispatchEventToTarget(
          request->GetRootView(), target, request->GetEvent(),
          request->GetLatency(), resolved_location);
    } else {
      request->RunCallback(target, resolved_location);
    }
    if (!weak_this) {
      return;
    }
    CancelEndedAutoscroll(std::move(ended_autoscroll_view));
    if (!weak_this) {
      return;
    }
  }

  FlushEventQueue();
}

void RenderWidgetTargeter::AsyncHitTestTimedOut(
    base::WeakPtr<RenderWidgetHostViewInput> current_request_target,
    const gfx::PointF& current_target_location,
    base::WeakPtr<RenderWidgetHostViewInput> last_request_target,
    const gfx::PointF& last_target_location) {
  DCHECK(request_in_flight_);

  TargetingRequest request = std::move(request_in_flight_.value());
  request_in_flight_.reset();

  if (current_request_target) {
    // Reset disconnect handler for view.
    if (auto* rir = current_request_target->GetViewRenderInputRouter()) {
      rir->input_target_client().set_disconnect_handler(base::OnceClosure());
    }
  }

  if (request.IsWebInputEventRequest() &&
      IsMouseMiddleClick(*request.GetEvent())) {
    middle_click_targeting_pending_ = false;
  }

  if (!request.GetRootView() ||
      !request.GetRootView()->GetViewRenderInputRouter()) {
    if (flush_queue_on_dropped_request_) {
      FoundTarget(nullptr, std::nullopt, &request);
    } else if (request.IsWebInputEventRequest() &&
               IsMouseMiddleClick(*request.GetEvent())) {
      ResolvePendingAutoscroll(/*resolved_view=*/nullptr);
    }
    return;
  }

  if (IsRegisteredTargetView(current_request_target.get())) {
    // Mark view as unresponsive so further events will not be sent to it.
    unresponsive_views_.insert(current_request_target.get());
  }

  if (request.GetRootView() == current_request_target.get()) {
    // When a request to the top-level frame times out then the event gets
    // sent there anyway. It will trigger the hung renderer dialog if the
    // renderer fails to process it.
    FoundRegisteredTarget(current_request_target.get(), current_target_location,
                          &request);
  } else {
    FoundRegisteredTarget(last_request_target.get(), last_target_location,
                          &request);
  }
}

void RenderWidgetTargeter::OnInputTargetDisconnect(
    base::WeakPtr<RenderWidgetHostViewInput> target,
    uint32_t request_id,
    const gfx::PointF& location,
    base::WeakPtr<RenderWidgetHostViewInput> last_request_target,
    const gfx::PointF& last_target_location) {
  if (request_id != last_request_id_ || !request_in_flight_ ||
      !async_hit_test_timeout_.IsRunning()) {
    return;
  }

  async_hit_test_timeout_.Stop();
  TargetingRequest request = std::move(request_in_flight_.value());
  request_in_flight_.reset();

  if (request.IsWebInputEventRequest() &&
      IsMouseMiddleClick(*request.GetEvent())) {
    middle_click_targeting_pending_ = false;
  }

  // Since we couldn't find the target frame among the child-frames
  // we process the event in the current frame (or its parent if the current
  // frame was already detached).
  if (IsRegisteredTargetView(target.get())) {
    FoundTarget(target.get(), location, &request);
    return;
  }
  FoundRegisteredTarget(last_request_target.get(), last_target_location,
                        &request);
}

}  // namespace input
