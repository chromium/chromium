// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/renderer/actor/drag_and_release_tool.h"

#include "base/functional/callback_helpers.h"
#include "base/notimplemented.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/renderer/actor/tool_utils.h"
#include "components/actor/core/actor_logging.h"
#include "components/actor/core/journal_details_builder.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "content/public/renderer/render_frame.h"
#include "third_party/abseil-cpp/absl/strings/str_format.h"
#include "third_party/blink/public/common/input/web_coalesced_input_event.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "third_party/blink/public/platform/web_input_event_result.h"
#include "third_party/blink/public/web/web_frame_widget.h"
#include "third_party/blink/public/web/web_local_frame.h"
#include "third_party/blink/public/web/web_node.h"
#include "ui/events/base_event_utils.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/vector2d_f.h"

namespace actor {

namespace {

// These values were determined to work experimentally, but may need to be
// adjusted as we test on more sites.
constexpr base::TimeDelta kInitialMoveDelay = base::Milliseconds(2);
constexpr base::TimeDelta kMoveDelay = base::Milliseconds(1);
// A smaller drag interval gives a more realistic behavior, but generates more
// events and takes longer to run. This value seems to provide an acceptable
// trade-off.
constexpr float kDragIntervalPixels = 20;

gfx::PointF ToScreenDIPs(blink::WebFrameWidget& frame_widget,
                         const gfx::PointF& point_in_widget) {
  return frame_widget.BlinkSpaceToDIPs(gfx::RectF(point_in_widget, {}))
             .origin() +
         gfx::Vector2dF(frame_widget.ViewRect().OffsetFromOrigin());
}

}  // namespace

using ::blink::WebCoalescedInputEvent;
using ::blink::WebInputEvent;
using ::blink::WebInputEventResult;
using ::blink::WebLocalFrame;
using ::blink::WebMouseEvent;
using ::blink::WebWidget;
using ::blink::mojom::EventType;

DragAndReleaseTool::DragAndReleaseTool(
    content::RenderFrame& frame,
    TaskId task_id,
    Journal& journal,
    mojom::DragAndReleaseActionPtr action,
    mojom::ToolTargetPtr target,
    mojom::ObservedToolTargetPtr observed_target)
    : ToolBase(frame,
               task_id,
               journal,
               std::move(target),
               std::move(observed_target)),
      action_(std::move(action)) {}

DragAndReleaseTool::~DragAndReleaseTool() {
  blink::WebFrameWidget* frame_widget = GetFrameWidget();
  if (frame_widget) {
    frame_widget->SetDragStartInterceptor(base::NullCallback());
  }
  if (html5_drag_state_) {
    html5_drag_state_.reset();
    if (frame_widget) {
      frame_widget->DragSourceSystemDragEnded();
    }
  }
}

blink::WebFrameWidget* DragAndReleaseTool::GetFrameWidget() const {
  return frame_->GetWebFrame() ? frame_->GetWebFrame()->FrameWidget() : nullptr;
}

void DragAndReleaseTool::OnDragStarted(
    const blink::WebDragData& drag_data,
    blink::DragOperationsMask operations_allowed) {
  html5_drag_state_.emplace(Html5DragState{
      .drag_data = drag_data,
      .operations_allowed = operations_allowed,
  });
}

void DragAndReleaseTool::OnDragOperationUpdated(
    ui::mojom::DragOperation operation,
    bool document_is_handling_drag) {
  if (html5_drag_state_) {
    html5_drag_state_->last_operation = operation;
  }
}

void DragAndReleaseTool::Cancel() {
  blink::WebFrameWidget* frame_widget = GetFrameWidget();
  if (frame_widget) {
    frame_widget->SetDragStartInterceptor(base::NullCallback());
  }
  if (!html5_drag_state_) {
    return;
  }
  html5_drag_state_.reset();
  if (!frame_widget) {
    return;
  }
  base::WeakPtr<DragAndReleaseTool> weak_this = weak_ptr_factory_.GetWeakPtr();
  frame_widget->DragTargetDragLeave(gfx::PointF(), gfx::PointF());
  if (!weak_this) {
    return;
  }
  frame_widget->DragSourceEndedAt(std::nullopt, std::nullopt,
                                  ui::mojom::DragOperation::kNone,
                                  base::DoNothing());
}

void DragAndReleaseTool::Execute(ToolFinishedCallback callback) {
  CHECK(validated_drag_params_.has_value())
      << "Execute tool was called before validation";
  ResolvedTarget from_target = validated_drag_params_->from;
  ResolvedTarget to_target = validated_drag_params_->to;

  journal_->Log(task_id_, "DragAndReleaseTool::Execute",
                JournalDetailsBuilder()
                    .Add("from", from_target.widget_point)
                    .Add("to", to_target.widget_point)
                    .Build());

  WebWidget* widget = from_target.GetWidget(*this);
  CHECK(widget);

  // TODO(crbug.com/409333494): How should partial success be returned.
  // Move and press down the mouse on the from_point.
  base::WeakPtr<DragAndReleaseTool> weak_this = weak_ptr_factory_.GetWeakPtr();
  if (!InjectMouseEvent(*widget, from_target.widget_point,
                        EventType::kMouseMove,
                        WebMouseEvent::Button::kNoButton)) {
    if (!weak_this) {
      return;
    }
    std::move(callback).Run(
        MakeResult(mojom::ActionResultCode::kDragAndReleaseFromMoveSuppressed));
    return;
  }

  if (!weak_this) {
    return;
  }

  // Re-check widget after each input since it could be destroyed as part of
  // input handling.
  widget = from_target.GetWidget(*this);
  if (!widget) {
    std::move(callback).Run(
        MakeResult(mojom::ActionResultCode::kFrameWentAway));
    return;
  }

  if (!InjectMouseEvent(*widget, from_target.widget_point,
                        EventType::kMouseDown, WebMouseEvent::Button::kLeft)) {
    if (!weak_this) {
      return;
    }
    std::move(callback).Run(
        MakeResult(mojom::ActionResultCode::kDragAndReleaseDownSuppressed,
                   /*requires_page_stabilization=*/true));
    return;
  }

  if (!weak_this) {
    return;
  }

  if (!from_target.popup_handle.has_value()) {
    if (blink::WebFrameWidget* frame_widget = GetFrameWidget()) {
      frame_widget->SetDragStartInterceptor(base::BindRepeating(
          &DragAndReleaseTool::OnDragStarted, weak_ptr_factory_.GetWeakPtr()));
    }
  }

  // We need a time delay between the click and first move for some pages.
  task_runner_ = base::SequencedTaskRunner::GetCurrentDefault();
  task_runner_->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&DragAndReleaseTool::ProcessDrag,
                     weak_ptr_factory_.GetWeakPtr(), from_target, to_target,
                     std::move(callback)),
      kInitialMoveDelay);
}

void DragAndReleaseTool::ProcessDrag(ResolvedTarget from,
                                     ResolvedTarget to,
                                     ToolFinishedCallback callback) {
  base::WeakPtr<DragAndReleaseTool> weak_this = weak_ptr_factory_.GetWeakPtr();
  WebWidget* widget = from.GetWidget(*this);
  if (!widget) {
    std::move(callback).Run(
        MakeResult(mojom::ActionResultCode::kFrameWentAway));
    return;
  }

  bool done = false;
  // Start the drag. Some sites require an initial move that is not too big and
  // not too small to register as a drag. Note that blink requires < 3 pixels to
  // create an actual drag event, so we're not doing that here.
  gfx::Vector2dF drag_vector = to.widget_point - from.widget_point;
  gfx::Vector2dF drag_direction = drag_vector;
  drag_direction.Normalize();
  drag_direction.Scale(kDragIntervalPixels);

  gfx::PointF drag_point = from.widget_point;
  drag_point.Offset(drag_direction.x(), drag_direction.y());

  // Don't overshoot the target point.
  if (drag_direction.Length() >= drag_vector.Length()) {
    done = true;
    drag_point = to.widget_point;
  }

  if (!html5_drag_state_) {
    if (!InjectMouseEvent(*widget, drag_point, EventType::kMouseMove,
                          WebMouseEvent::Button::kLeft)) {
      if (!weak_this) {
        return;
      }
      std::move(callback).Run(
          MakeResult(mojom::ActionResultCode::kDragAndReleaseToMoveSuppressed,
                     /*requires_page_stabilization=*/true));
      return;
    }
    if (!weak_this) {
      return;
    }

    // If the mouse move initiated an HTML5 drag, `OnDragStarted` intercepted it
    // instead of launching an OS drag session. Enter the drop target in Blink.
    if (html5_drag_state_) {
      blink::WebFrameWidget* frame_widget = GetFrameWidget();
      if (!frame_widget) {
        std::move(callback).Run(
            MakeResult(mojom::ActionResultCode::kFrameWentAway));
        return;
      }
      frame_widget->DragTargetDragEnter(
          html5_drag_state_->drag_data, drag_point,
          ToScreenDIPs(*frame_widget, drag_point),
          html5_drag_state_->operations_allowed,
          WebInputEvent::Modifiers::kLeftButtonDown,
          base::BindOnce(&DragAndReleaseTool::OnDragOperationUpdated,
                         weak_ptr_factory_.GetWeakPtr()));
      if (!weak_this) {
        return;
      }
    }
  } else {
    blink::WebFrameWidget* frame_widget = GetFrameWidget();
    if (!frame_widget) {
      std::move(callback).Run(
          MakeResult(mojom::ActionResultCode::kFrameWentAway));
      return;
    }
    frame_widget->DragTargetDragOver(
        drag_point, ToScreenDIPs(*frame_widget, drag_point),
        html5_drag_state_->operations_allowed,
        WebInputEvent::Modifiers::kLeftButtonDown,
        base::BindOnce(&DragAndReleaseTool::OnDragOperationUpdated,
                       weak_ptr_factory_.GetWeakPtr()));
    if (!weak_this) {
      return;
    }
  }

  if (!done) {
    task_runner_->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(&DragAndReleaseTool::ProcessDrag,
                       weak_ptr_factory_.GetWeakPtr(),
                       /*from=*/
                       ResolvedTarget{
                           .node = from.node,
                           .widget_point = drag_point,
                           .popup_handle = from.popup_handle,
                       },
                       to, std::move(callback)),
        kMoveDelay);
  } else {
    task_runner_->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(&DragAndReleaseTool::ProcessRelease,
                       weak_ptr_factory_.GetWeakPtr(), to, std::move(callback)),
        kMoveDelay);
  }
}

void DragAndReleaseTool::ProcessRelease(ResolvedTarget to_target,
                                        ToolFinishedCallback callback) {
  base::WeakPtr<DragAndReleaseTool> weak_this = weak_ptr_factory_.GetWeakPtr();
  WebWidget* widget = to_target.GetWidget(*this);
  if (!widget) {
    std::move(callback).Run(
        MakeResult(mojom::ActionResultCode::kFrameWentAway));
    return;
  }

  if (html5_drag_state_) {
    blink::WebFrameWidget* frame_widget = GetFrameWidget();
    if (!frame_widget) {
      std::move(callback).Run(
          MakeResult(mojom::ActionResultCode::kFrameWentAway));
      return;
    }

    // Ensure `dragover` has been dispatched at the exact release point before
    // dropping (important when the drag distance is <= `kDragIntervalPixels` so
    // only `DragTargetDragEnter` ran during `ProcessDrag`).
    frame_widget->DragTargetDragOver(
        to_target.widget_point,
        ToScreenDIPs(*frame_widget, to_target.widget_point),
        html5_drag_state_->operations_allowed,
        WebInputEvent::Modifiers::kLeftButtonDown,
        base::BindOnce(&DragAndReleaseTool::OnDragOperationUpdated,
                       weak_ptr_factory_.GetWeakPtr()));
    if (!weak_this) {
      return;
    }

    Html5DragState drag_state = std::move(*html5_drag_state_);
    html5_drag_state_.reset();
    frame_widget->SetDragStartInterceptor(base::NullCallback());

    // Match EventSender::FinishDragAndDrop(): only drop when the target
    // accepted the drag; otherwise leave the drag target.
    if (drag_state.last_operation != ui::mojom::DragOperation::kNone) {
      frame_widget->DragTargetDrop(
          drag_state.drag_data, to_target.widget_point,
          ToScreenDIPs(*frame_widget, to_target.widget_point),
          WebInputEvent::kNoModifiers, base::DoNothing());
    } else {
      frame_widget->DragTargetDragLeave(gfx::PointF(), gfx::PointF());
    }
    if (!weak_this) {
      return;
    }

    frame_widget->DragSourceEndedAt(
        to_target.widget_point,
        ToScreenDIPs(*frame_widget, to_target.widget_point),
        drag_state.last_operation, base::DoNothing());
    if (!weak_this) {
      return;
    }

    std::move(callback).Run(MakeOkResult());
    return;
  }

  if (!InjectMouseEvent(*widget, to_target.widget_point, EventType::kMouseUp,
                        WebMouseEvent::Button::kLeft)) {
    if (!weak_this) {
      return;
    }
    std::move(callback).Run(
        MakeResult(mojom::ActionResultCode::kDragAndReleaseUpSuppressed,
                   /*requires_page_stabilization=*/true));
    return;
  }

  if (!weak_this) {
    return;
  }

  std::move(callback).Run(MakeOkResult());
}

std::string DragAndReleaseTool::DebugString() const {
  return absl::StrFormat("DragAndReleaseTool[from-%s -> to-%s]",
                         ToDebugString(target_),
                         ToDebugString(action_->to_target));
}

ValidationResult DragAndReleaseTool::Validate() {
  CHECK(frame_->GetWebFrame());
  CHECK(frame_->GetWebFrame()->FrameWidget());

  const mojom::ToolTargetPtr& to_target = action_->to_target;

  CHECK(target_);
  CHECK(to_target);

  // Only the "from" target is checked for time-of-use validity since it's the
  // target the browser matched against the last observation. For the "to"
  // target, coordinates often have no meaningful node under them (e.g. a point
  // along a slider track), and element drop targets may only appear or become
  // uncovered after dragging starts, so both skip pre-drag checks.
  ResolveResult resolved_from = ValidateAndResolveTarget();
  if (!resolved_from.has_value()) {
    return ValidationResult(std::move(resolved_from.error()));
  }

  ResolveResult resolved_to = ResolveTarget(*to_target);
  if (!resolved_to.has_value()) {
    return ValidationResult(std::move(resolved_to.error()));
  }

  if (resolved_from->GetWidget(*this) != resolved_to->GetWidget(*this)) {
    // Drag across widgets (i.e. between frame and popup) isn't currently
    // supported.
    static constexpr std::string_view kErrorMessage =
        "Drag across widgets is not supported.";
    NOTIMPLEMENTED() << kErrorMessage;
    return ValidationResult(MakeResult(mojom::ActionResultCode::kNotImplemented,
                                       /*requires_page_stabilization=*/false,
                                       kErrorMessage));
  }

  validated_drag_params_ =
      DragParams{resolved_from.value(), resolved_to.value()};
  return ValidationResult(MakeOkResult());
}

bool DragAndReleaseTool::InjectMouseEvent(WebWidget& widget,
                                          gfx::PointF& position_in_widget,
                                          WebInputEvent::Type type,
                                          WebMouseEvent::Button button) {
  WebMouseEvent mouse_event(type, WebInputEvent::kNoModifiers,
                            ui::EventTimeForNow());
  mouse_event.SetPositionInWidget(position_in_widget);
  gfx::PointF position_in_screen = position_in_widget;
  if (blink::WebFrameWidget* frame_widget = GetFrameWidget()) {
    position_in_screen = ToScreenDIPs(*frame_widget, position_in_widget);
  }
  mouse_event.SetPositionInScreen(position_in_screen);
  mouse_event.button = button;

  if (type == WebInputEvent::Type::kMouseDown ||
      type == WebInputEvent::Type::kMouseUp) {
    mouse_event.click_count = 1;
  }

  mouse_event.UpdateEventModifiersToMatchButton();
  if (type == WebInputEvent::Type::kMouseMove) {
    switch (button) {
      case blink::WebMouseEvent::Button::kNoButton:
        break;
      case blink::WebMouseEvent::Button::kLeft:
        mouse_event.SetModifiers(WebInputEvent::Modifiers::kLeftButtonDown);
        break;
      default:
        NOTREACHED();
    }
  }

  WebInputEventResult result = widget.HandleInputEvent(
      WebCoalescedInputEvent(mouse_event, ui::LatencyInfo()));
  return result != WebInputEventResult::kHandledSuppressed;
}

}  // namespace actor
