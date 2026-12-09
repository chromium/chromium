// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/input/input_transfer_handler_android.h"

#include "base/android/jni_android.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/trace_event/typed_macros.h"
#include "components/input/features.h"
#include "components/input/utils.h"
#include "components/viz/host/host_frame_sink_manager.h"
#include "content/browser/compositor/surface_utils.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "content/public/android/content_jni_headers/InputTransferHandler_jni.h"

namespace content {

namespace {

// Histogram min, max and no. of buckets.
constexpr int kTouchMoveCountsMin = 1;
constexpr int kTouchMoveCountsMax = 50;
constexpr int kTouchMoveCountsBuckets = 25;

class JniDelegateImpl : public InputTransferHandlerAndroid::JniDelegate {
 public:
  ~JniDelegateImpl() override = default;

  int MaybeTransferInputToViz(int surface_id,
                              bool has_active_unbounded_surface) override {
    return Java_InputTransferHandler_maybeTransferInputToViz(
        base::android::AttachCurrentThread(), surface_id,
        has_active_unbounded_surface);
  }

  int TransferInputToViz(int surface_id) override {
    return Java_InputTransferHandler_transferInputToViz(
        base::android::AttachCurrentThread(), surface_id);
  }
};

}  // namespace

InputTransferHandlerAndroid::InputTransferHandlerAndroid(
    InputTransferHandlerAndroidClient* client)
    : client_(client),
      jni_delegate_(std::make_unique<JniDelegateImpl>()),
      input_observer_(*this) {
  CHECK(client_);
  CHECK(input::InputUtils::IsTransferInputToVizSupported());
}

InputTransferHandlerAndroid::InputTransferHandlerAndroid()
    : input_observer_(*this) {}

InputTransferHandlerAndroid::~InputTransferHandlerAndroid() = default;

void InputTransferHandlerAndroid::EmitTransferResultHistogramAndTraceEvent(
    TransferInputToVizResult result) {
  base::UmaHistogramEnumeration(kTransferInputToVizResultHistogram, result);
  TRACE_EVENT_INSTANT(
      "input", "InputTransferHandlerAndroid", [&](perfetto::EventContext ctx) {
        auto* event = ctx.event<perfetto::protos::pbzero::ChromeTrackEvent>();
        auto* transfer_handler = event->set_input_transfer_handler();
        int result_int = static_cast<int>(result);
        // Increment by 1 to convert from histogram to proto enum. The perfetto
        // TransferInputToVizResult proto enum values are incremented by 1 to
        // leave 0 value for unknown/unset field.
        transfer_handler->set_transfer_result(
            static_cast<perfetto::protos::pbzero::InputTransferHandler::
                            TransferInputToVizResult>(result_int + 1));
      });
}

bool InputTransferHandlerAndroid::OnTouchEvent(
    const ui::MotionEventAndroid& event,
    bool is_ignoring_input_events) {
  if (handler_state_ == HandlerState::kDroppingCurrentSequence) {
    DropCurrentSequence(event);
    return true;
  }

  if (handler_state_ == HandlerState::kConsumeEventsUntilCancel &&
      ConsumeEventsUntilCancel(event)) {
    return true;
  }

  if (handler_state_ == HandlerState::kConsumeSequence) {
    ConsumeSequence(event);
    return true;
  }

  if (event.GetRawDownTime() <= cached_transferred_sequence_down_time_ms_ &&
      requested_input_back_reason_ ==
          RequestInputBackReason::kStartDragAndDropGesture) {
    requested_input_back_reason_ = std::nullopt;
    handler_state_ = HandlerState::kConsumeSequence;
    ConsumeSequence(event);
    return true;
  }

  requested_input_back_reason_ = std::nullopt;

  if (event.GetAction() != ui::MotionEvent::Action::DOWN) {
    return false;
  }

  if (event.ui::MotionEvent::GetToolType() !=
      ui::MotionEvent::ToolType::FINGER) {
    EmitTransferResultHistogramAndTraceEvent(
        TransferInputToVizResult::kNonFingerToolType);
    return false;
  }

  // GetRawDownTime is in milliseconds precision, convert delta to milliseconds
  // precision as well for accurate comparison.
  const int64_t delta =
      (event.GetEventTime() - event.GetRawDownTime()).InMilliseconds();
  if (delta < 0) {
    // TODO(crbug.com/406485568): Investigate this negative delta and
    // potentially file an Android platform bug.
    TRACE_EVENT_INSTANT("input,input.scrolling", "DownTimeAfterEventTime");
    if (!input::features::kTransferSequencesWithAbnormalDownTime.Get()) {
      EmitTransferResultHistogramAndTraceEvent(
          TransferInputToVizResult::kDownTimeAfterEventTime);
      if (IsTouchSequencePotentiallyActiveOnViz()) {
        OnStartDroppingSequence(
            event,
            InputOnVizSequenceDroppedReason::kActiveSeqOnVizAbnormalDownTime);
        return true;
      }
      // Let browser handle this sequence.
      return false;
    }
  }

  const viz::VizTouchState* touch_state = GetVizTouchState();

  if (!touch_state) {
    EmitTransferResultHistogramAndTraceEvent(
        TransferInputToVizResult::kSharedMemoryUnavailable);
    return false;  // Fallback to Browser handling
  }

  // Check if this sequence was just transferred back from Viz.
  int64_t last_transferred_back =
      touch_state->last_transferred_back_down_time_ms.load(
          std::memory_order_acquire);
  if (last_transferred_back != 0 &&
      event.GetRawDownTime().ToUptimeMillis() == last_transferred_back) {
    EmitTransferResultHistogramAndTraceEvent(
        TransferInputToVizResult::kSequenceTransferredBackFromViz);
    // We don't want to retransfer this sequence which was transferred back from
    // Viz.
    return false;
  }

  if (delta > 0) {
    EmitTransferResultHistogramAndTraceEvent(
        TransferInputToVizResult::kPositiveEventAndDownTimeDelta);
    return false;
  }

  if (is_ignoring_input_events) {
    EmitTransferResultHistogramAndTraceEvent(
        TransferInputToVizResult::kWebContentsIgnoringInputEvents);
    // Let browser handle this sequence since it might potentially be filtered
    // out at WebContents level.
    return false;
  }

  if (!client_->IsMojoRIRDelegateConnectionSetup()) {
    EmitTransferResultHistogramAndTraceEvent(
        TransferInputToVizResult::kRIRDelegateConnectionNotSetup);
    // Let browser handle this sequence since the input handling interfaces on
    // VizCompositorThread have not been yet setup for this
    // RenderWidgetHostViewAndroid.
    return false;
  }

  const bool has_active_unbounded_surface =
      client_->HasActiveUnboundedSurface();

  // Speculatively send state to Viz before calling into system to transfer
  // input (skipped if an unbounded surface will prevent immediate transfer).
  if (!has_active_unbounded_surface &&
      base::FeatureList::IsEnabled(
          input::features::kInputVizardSpeculativeTransfer)) {
    client_->SendStateOnTouchTransfer(event,
                                      /*browser_would_have_handled=*/false);
  }

  auto transfer_result = static_cast<TransferInputToVizResult>(
      jni_delegate_->MaybeTransferInputToViz(client_->GetRootSurfaceHandle(),
                                             has_active_unbounded_surface));

  EmitTransferResultHistogramAndTraceEvent(transfer_result);

  if (transfer_result == TransferInputToVizResult::kSuccessfullyTransferred) {
    OnTouchTransferredSuccessfully(event,
                                   /*browser_would_have_handled=*/false);
    return true;
  }

  if (transfer_result ==
      TransferInputToVizResult::kHasActiveTouchInterceptors) {
    // Do not forcefully transfer this sequence (in code below), since all the
    // input events on these tabs are expected to be handled by Browser.
    return false;
  }

  if (transfer_result ==
      TransferInputToVizResult::kMultipleBrowserWindowsOpen) {
    // `kMultipleBrowserWindowsOpen` implies Viz token is null, don't attempt
    // to retransfer touch sequence.
    return false;
  }

  if (!IsTouchSequencePotentiallyActiveOnViz()) {
    return false;
  }

  const bool browser_would_have_handled =
      (transfer_result == TransferInputToVizResult::kSelectionHandlesActive) ||
      (transfer_result == TransferInputToVizResult::kImeIsActive) ||
      (transfer_result == TransferInputToVizResult::kUnboundedSurfaceActive);
  if (browser_would_have_handled) {
    // Forcefully transfer the touch sequence to Viz it could be pointer down,
    // in which case Viz should continue to handle the sequence.
    // And if it was start of a new sequence, pass |browser_would_have_handled|
    // so that it can return the sequence to Browser.

    // Speculatively send state to Viz with browser_would_have_handled set to
    // true before retrying transfer.
    if (base::FeatureList::IsEnabled(
            input::features::kInputVizardSpeculativeTransfer)) {
      client_->SendStateOnTouchTransfer(event,
                                        /*browser_would_have_handled=*/true);
    }
    auto retransfer_result = static_cast<TransferInputToVizResult>(
        jni_delegate_->TransferInputToViz(client_->GetRootSurfaceHandle()));
    if (retransfer_result ==
        TransferInputToVizResult::kSuccessfullyTransferred) {
      OnTouchTransferredSuccessfully(event,
                                     /*browser_would_have_handled=*/true);
      return true;
    }
  }

  OnStartDroppingSequence(
      event,
      InputOnVizSequenceDroppedReason::kFailedToTransferPotentialPointer);

  // Consume events for a potential pointer sequence that failed to transfer, to
  // not have Browser and Viz both sending touch sequences to Renderer at the
  // same time.
  return true;
}

bool InputTransferHandlerAndroid::FilterRedundantDownEvent(
    const ui::MotionEvent& event) {
  if (!requested_input_back_) {
    return false;
  }
  // In case pointer down also hits Browser
  // `cached_transferred_sequence_down_time_ms_` would have a more recent time
  // than the down time of the whole sequence.
  requested_input_back_ = false;
  return event.GetRawDownTime() <= cached_transferred_sequence_down_time_ms_;
}

void InputTransferHandlerAndroid::OnDetachedFromWindow() {
  Reset();
}

void InputTransferHandlerAndroid::RequestInputBack(
    RequestInputBackReason reason) {
  if (requested_input_back_ || !IsTouchSequencePotentiallyActiveOnViz()) {
    return;
  }
  requested_input_back_ = true;
  requested_input_back_reason_ = reason;
  GetHostFrameSinkManager()->RequestInputBack();
}

bool InputTransferHandlerAndroid::IsTouchSequencePotentiallyActiveOnViz()
    const {
  const viz::VizTouchState* touch_state = GetVizTouchState();
  return touch_state &&
         touch_state->is_sequence_active.load(std::memory_order_acquire);
}

const viz::VizTouchState* InputTransferHandlerAndroid::GetVizTouchState()
    const {
  viz::HostFrameSinkManager* frame_sink_manager =
      content::GetHostFrameSinkManager();
  return frame_sink_manager ? frame_sink_manager->GetVizTouchStatePtr()
                            : nullptr;
}

void InputTransferHandlerAndroid::EmitSequenceDroppedReasonTraceEvent(
    InputOnVizSequenceDroppedReason reason) {
  TRACE_EVENT_INSTANT(
      "input,input.scrolling", "SequenceDropped",
      [&](perfetto::EventContext ctx) {
        auto* event = ctx.event<perfetto::protos::pbzero::ChromeTrackEvent>();
        auto* transfer_handler = event->set_input_transfer_handler();
        int dropped_reason_int = static_cast<int>(reason);
        // Increment by 1 to convert from histogram to proto enum. The
        // perfetto's InputOnVizSequenceDroppedReason proto enum values are
        // incremented by 1 to leave 0 value for unknown/unset field.
        transfer_handler->set_browser_sequence_dropped_reason(
            static_cast<perfetto::protos::pbzero::InputTransferHandler::
                            InputOnVizSequenceDroppedReason>(
                dropped_reason_int + 1));
      });
}

void InputTransferHandlerAndroid::OnStartDroppingSequence(
    const ui::MotionEventAndroid& event,
    InputOnVizSequenceDroppedReason reason) {
  CHECK_EQ(handler_state_, HandlerState::kIdle);
  EmitSequenceDroppedReasonTraceEvent(reason);
  base::UmaHistogramEnumeration(kTouchSequenceDroppedReasonHistogram, reason);
  handler_state_ = HandlerState::kDroppingCurrentSequence;
  DropCurrentSequence(event);
}

void InputTransferHandlerAndroid::DropCurrentSequence(
    const ui::MotionEventAndroid& event) {
  CHECK_EQ(handler_state_, HandlerState::kDroppingCurrentSequence);
  // TODO(crbug.com/398208297): Forward the sequence to Viz that failed to
  // transfer.
  // Consume the potential pointer sequence that failed to transfer while there
  // was already an active sequence on Viz. This is to prevent Browser from
  // starting a new gesture for this touch sequence independently.
  num_events_in_dropped_sequence_++;
  base::UmaHistogramEnumeration(kEventTypesInDroppedSequenceHistogram,
                                event.GetAction());

  if (event.GetAction() == ui::MotionEvent::Action::CANCEL ||
      event.GetAction() == ui::MotionEvent::Action::UP) {
    Reset();
  }
}

bool InputTransferHandlerAndroid::ConsumeEventsUntilCancel(
    const ui::MotionEventAndroid& event) {
  CHECK_EQ(handler_state_, HandlerState::kConsumeEventsUntilCancel);
  num_events_in_dropped_sequence_++;
  // TODO(crbug.com/383307455): Forward events seen on Browser post transfer
  // over to Viz.
  if (event.GetAction() == ui::MotionEvent::Action::CANCEL) {
    if (event.GetRawDownTime() != cached_transferred_sequence_down_time_ms_) {
      // The `transferTouchGesture` API doesn't tell us about the sequence that
      // was successfully transferred. In a scenario like this: TouchDown1,
      // TouchUp1, TouchDown2.
      // Chrome sees TouchDown1 and requests for transfer, but by the time
      // OS processed the request a new sequence with downtime of TouchDown2 had
      // started. In such scenarios the cancel is generated with downtime of
      // TouchDown2.
      TRACE_EVENT_INSTANT("input,input.scrolling",
                          "CancelWithDifferentDownTime");
    }
    Reset();
    return true;
  }
  if (event.GetAction() == ui::MotionEvent::Action::UP) {
    if (!IsTouchSequencePotentiallyActiveOnViz()) {
      base::UmaHistogramEnumeration(kNewSequenceTransferredByOSHistogram,
                                    TransferredSequenceType::kActionDown);
      // The touch sequence transferred by system was probably a different one
      // than the one Chrome requested for since there was no active sequence on
      // Viz.
      constexpr InputOnVizSequenceDroppedReason reason =
          InputOnVizSequenceDroppedReason::kAndroidOSTransferredANewSequence;
      EmitSequenceDroppedReasonTraceEvent(reason);
      base::UmaHistogramEnumeration(kTouchSequenceDroppedReasonHistogram,
                                    reason);
      base::UmaHistogramCustomCounts(
          kEventsInDroppedSequenceHistogram, num_events_in_dropped_sequence_,
          kTouchMoveCountsMin, kTouchMoveCountsMax, kTouchMoveCountsBuckets);
      num_events_in_dropped_sequence_ = 0;
    } else {
      base::UmaHistogramEnumeration(kNewSequenceTransferredByOSHistogram,
                                    TransferredSequenceType::kPointerDown);
    }
  }
  if (event.GetAction() == ui::MotionEvent::Action::DOWN) {
    if ((event.GetEventTime() - last_successful_transfer_time_).is_positive()) {
      // Probably the cancel was missed, and we should give up on cancel coming
      // after this.
      handler_state_ = HandlerState::kIdle;
      if (num_events_in_dropped_sequence_) {
        base::UmaHistogramCustomCounts(
            kEventsInDroppedSequenceHistogram, num_events_in_dropped_sequence_,
            kTouchMoveCountsMin, kTouchMoveCountsMax, kTouchMoveCountsBuckets);
      }
      if (touch_moves_seen_after_transfer_) {
        base::UmaHistogramCustomCounts(
            kTouchMovesSeenHistogram, touch_moves_seen_after_transfer_,
            kTouchMoveCountsMin, kTouchMoveCountsMax, kTouchMoveCountsBuckets);
      }
      touch_moves_seen_after_transfer_ = 0;
      num_events_in_dropped_sequence_ = 0;
      return false;
    }
    // The touch sequence transferred by system probably corresponds to this
    // down. Resend state and updated transferred sequence timestamps.
    cached_transferred_sequence_down_time_ms_ = event.GetRawDownTime();
    client_->SendStateOnTouchTransfer(event,
                                      last_sent_browser_would_have_handled_);
  }
  if (event.GetAction() == ui::MotionEvent::Action::MOVE) {
    touch_moves_seen_after_transfer_++;
  }
  base::UmaHistogramEnumeration(kEventsAfterTransferHistogram,
                                event.GetAction());
  return true;
}

void InputTransferHandlerAndroid::ConsumeSequence(
    const ui::MotionEventAndroid& event) {
  CHECK_EQ(handler_state_, HandlerState::kConsumeSequence);
  if (event.GetAction() == ui::MotionEvent::Action::CANCEL ||
      event.GetAction() == ui::MotionEvent::Action::UP) {
    Reset();
  }
}

void InputTransferHandlerAndroid::Reset() {
  switch (handler_state_) {
    case HandlerState::kIdle:
      break;
    case HandlerState::kDroppingCurrentSequence:
      base::UmaHistogramCustomCounts(
          kEventsInDroppedSequenceHistogram, num_events_in_dropped_sequence_,
          kTouchMoveCountsMin, kTouchMoveCountsMax, kTouchMoveCountsBuckets);
      num_events_in_dropped_sequence_ = 0;
      break;
    case HandlerState::kConsumeEventsUntilCancel:
      base::UmaHistogramCustomCounts(
          kTouchMovesSeenHistogram, touch_moves_seen_after_transfer_,
          kTouchMoveCountsMin, kTouchMoveCountsMax, kTouchMoveCountsBuckets);
      touch_moves_seen_after_transfer_ = 0;
      num_events_in_dropped_sequence_ = 0;
      break;
    case HandlerState::kConsumeSequence:
      break;
    default:
      break;
  }
  handler_state_ = HandlerState::kIdle;
}

void InputTransferHandlerAndroid::OnTouchTransferredSuccessfully(
    const ui::MotionEventAndroid& event,
    bool browser_would_have_handled) {
  CHECK_EQ(handler_state_, HandlerState::kIdle);
  handler_state_ = HandlerState::kConsumeEventsUntilCancel;
  cached_transferred_sequence_down_time_ms_ = event.GetRawDownTime();
  last_successful_transfer_time_ = base::TimeTicks::Now();
  last_sent_browser_would_have_handled_ = browser_would_have_handled;
  if (!base::FeatureList::IsEnabled(
          input::features::kInputVizardSpeculativeTransfer)) {
    client_->SendStateOnTouchTransfer(event, browser_would_have_handled);
  }
  // Corresponding to the `ACTION_DOWN` event which initiated the touch
  // transfer.
  num_events_in_dropped_sequence_ = 1;
}

InputTransferHandlerAndroid::InputObserver::InputObserver(
    InputTransferHandlerAndroid& transfer_handler)
    : transfer_handler_(transfer_handler) {}

InputTransferHandlerAndroid::InputObserver::~InputObserver() = default;

void InputTransferHandlerAndroid::InputObserver::OnInputEvent(
    const RenderWidgetHost& host,
    const blink::WebInputEvent& event,
    InputEventSource source) {
  if (event.GetType() != blink::WebInputEvent::Type::kTouchCancel) {
    return;
  }

  // We only care about cancels explicitly generated by the browser (e.g. due to
  // timeouts or emulation).
  if (source != InputEventSource::kBrowser) {
    return;
  }

  // Ignore stale cancels corresponding to a previous sequence.
  if (event.TimeStamp() <
      transfer_handler_->cached_transferred_sequence_down_time_ms_) {
    return;
  }

  transfer_handler_->Reset();
}

}  // namespace content

DEFINE_JNI(InputTransferHandler)
