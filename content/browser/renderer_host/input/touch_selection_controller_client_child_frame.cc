// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/input/touch_selection_controller_client_child_frame.h"

#include <algorithm>

#include "base/check.h"
#include "base/notreached.h"
#include "content/browser/renderer_host/render_widget_host_delegate.h"
#include "content/browser/renderer_host/render_widget_host_impl.h"
#include "content/browser/renderer_host/render_widget_host_view_child_frame.h"
#include "content/browser/renderer_host/text_input_manager.h"
#include "content/public/browser/touch_selection_controller_client_manager.h"
#include "third_party/blink/public/mojom/input/input_handler.mojom.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/data_transfer_policy/data_transfer_endpoint.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/base/ui_base_features.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/size_f.h"
#include "ui/strings/grit/ui_strings.h"
#include "ui/touch_selection/touch_editing_controller.h"

namespace content {

namespace {

gfx::PointF ClampPointToRect(const gfx::PointF& point, const gfx::RectF& rect) {
  return gfx::PointF(std::clamp(point.x(), rect.x(), rect.right()),
                     std::clamp(point.y(), rect.y(), rect.bottom()));
}

gfx::SelectionBound ClampSelectionBoundToRect(const gfx::SelectionBound& bound,
                                              const gfx::RectF& rect) {
  gfx::SelectionBound clamped_bound(bound);
  clamped_bound.SetEdge(ClampPointToRect(bound.edge_start(), rect),
                        ClampPointToRect(bound.edge_end(), rect));
  clamped_bound.SetVisibleEdge(
      ClampPointToRect(bound.visible_edge_start(), rect),
      ClampPointToRect(bound.visible_edge_end(), rect));
  return clamped_bound;
}

}  // namespace

TouchSelectionControllerClientChildFrame::
    TouchSelectionControllerClientChildFrame(
        RenderWidgetHostViewChildFrame* rwhv,
        TouchSelectionControllerClientManager* manager)
    : rwhv_(rwhv), manager_(manager) {
  CHECK(rwhv, base::NotFatalUntil::M152);
  CHECK(manager_, base::NotFatalUntil::M152);
}

TouchSelectionControllerClientChildFrame::
    ~TouchSelectionControllerClientChildFrame() {
  // If the manager doesn't outlive us, our owning view sill detach us.
  manager_->InvalidateClient(this);
}

void TouchSelectionControllerClientChildFrame::DidStopFlinging() {
  manager_->DidStopFlinging();
}

void TouchSelectionControllerClientChildFrame::OnSwipeToMoveCursorBegin() {
  manager_->OnSwipeToMoveCursorBegin();
}

void TouchSelectionControllerClientChildFrame::OnSwipeToMoveCursorEnd() {
  manager_->OnSwipeToMoveCursorEnd();
}

void TouchSelectionControllerClientChildFrame::OnHitTestRegionUpdated() {
  manager_->OnClientHitTestRegionUpdated(this);
}

bool TouchSelectionControllerClientChildFrame::IsClientFocused() {
  return TextInputManager::IsViewFocused(rwhv_);
}

void TouchSelectionControllerClientChildFrame::OnClientDeactivated() {
  selection_start_ = gfx::SelectionBound();
  selection_end_ = gfx::SelectionBound();
}

void TouchSelectionControllerClientChildFrame::InvalidateAndHide() {
  selection_start_ = gfx::SelectionBound();
  selection_end_ = gfx::SelectionBound();
  base::WeakPtr<ui::TouchSelectionMenuClient> weak_this = GetWeakPtr();
  manager_->InvalidateClient(this);
  if (!weak_this) {
    return;
  }
  if (ui::TouchSelectionController* controller =
          manager_->GetTouchSelectionController()) {
    controller->HideAndDisallowShowingAutomatically();
  }
}

void TouchSelectionControllerClientChildFrame::
    TransformSelectionBoundsAndUpdate() {
  if (!IsClientFocused()) {
    if (selection_start_ != gfx::SelectionBound() ||
        selection_end_ != gfx::SelectionBound()) {
      selection_start_ = gfx::SelectionBound();
      selection_end_ = gfx::SelectionBound();
      manager_->UpdateClientSelectionBounds(selection_start_, selection_end_,
                                            this, this);
    }
    return;
  }

  gfx::RectF local_bounds(gfx::SizeF(rwhv_->GetViewBounds().size()));
  gfx::SelectionBound clamped_selection_start =
      ClampSelectionBoundToRect(selection_start_, local_bounds);
  gfx::SelectionBound clamped_selection_end =
      ClampSelectionBoundToRect(selection_end_, local_bounds);
  gfx::SelectionBound transformed_selection_start(clamped_selection_start);
  gfx::SelectionBound transformed_selection_end(clamped_selection_end);

  // TODO(wjmaclean): Get the transform between the views to lower the
  // overhead here, instead of calling the transform functions four times.
  transformed_selection_start.SetEdge(rwhv_->TransformPointToRootCoordSpaceF(
                                          clamped_selection_start.edge_start()),
                                      rwhv_->TransformPointToRootCoordSpaceF(
                                          clamped_selection_start.edge_end()));
  transformed_selection_start.SetVisibleEdge(
      rwhv_->TransformPointToRootCoordSpaceF(
          clamped_selection_start.visible_edge_start()),
      rwhv_->TransformPointToRootCoordSpaceF(
          clamped_selection_start.visible_edge_end()));
  transformed_selection_end.SetEdge(
      rwhv_->TransformPointToRootCoordSpaceF(
          clamped_selection_end.edge_start()),
      rwhv_->TransformPointToRootCoordSpaceF(clamped_selection_end.edge_end()));
  transformed_selection_end.SetVisibleEdge(
      rwhv_->TransformPointToRootCoordSpaceF(
          clamped_selection_end.visible_edge_start()),
      rwhv_->TransformPointToRootCoordSpaceF(
          clamped_selection_end.visible_edge_end()));

  manager_->UpdateClientSelectionBounds(transformed_selection_start,
                                        transformed_selection_end, this, this);
}

void TouchSelectionControllerClientChildFrame::UpdateSelectionBoundsIfNeeded(
    const viz::Selection<gfx::SelectionBound>& selection,
    float device_scale_factor) {
  if (!IsClientFocused()) {
    TransformSelectionBoundsAndUpdate();
    return;
  }
  if (selection.start != selection_start_ || selection.end != selection_end_) {
    selection_start_ = selection.start;
    selection_end_ = selection.end;

    TransformSelectionBoundsAndUpdate();
  }
}

void TouchSelectionControllerClientChildFrame::ShowTouchSelectionContextMenu(
    const gfx::Point& location) {
  if (!IsClientFocused()) {
    InvalidateAndHide();
    return;
  }
  // |location| should be in root-view coordinates, and RenderWidgetHostImpl
  // will do the conversion to renderer coordinates.
  rwhv_->host()->ShowContextMenuAtPoint(
      location, ui::mojom::MenuSourceType::kTouchHandle);
}

// Since an active touch selection in a child frame can have its screen position
// changed by a scroll in a containing frame (and thus without the child frame
// sending a new compositor frame), we must manually recompute the screen
// position if requested to do so and it has changed.
void TouchSelectionControllerClientChildFrame::DidScroll() {
  TransformSelectionBoundsAndUpdate();
}

std::optional<gfx::Point>
TouchSelectionControllerClientChildFrame::ConvertFromRoot(
    const gfx::PointF& point_f) const {
  RenderWidgetHostViewBase* root_view = rwhv_->GetRootRenderWidgetHostView();
  if (!root_view) {
    return std::nullopt;
  }

  gfx::PointF transformed_point(point_f);
  // The root->child transform walks the renderer-supplied aggregated
  // HitTestRegionList. If the (potentially compromised) embedding renderer
  // omitted this child's FrameSinkId, the transform fails and the out-param
  // is left holding the *root* coordinate. Drop the request in that case
  // rather than dispatching root coordinates to the child renderer.
  // See https://crbug.com/522399466
  if (!root_view->TransformPointToCoordSpaceForView(point_f, rwhv_,
                                                    &transformed_point)) {
    return std::nullopt;
  }

  return gfx::ToRoundedPoint(transformed_point);
}

bool TouchSelectionControllerClientChildFrame::SupportsAnimation() const {
  NOTREACHED();
}

void TouchSelectionControllerClientChildFrame::SetNeedsAnimate() {
  NOTREACHED();
}

void TouchSelectionControllerClientChildFrame::MoveCaret(
    const gfx::PointF& position) {
  if (!IsClientFocused()) {
    InvalidateAndHide();
    return;
  }
  std::optional<gfx::Point> child_position = ConvertFromRoot(position);
  if (!child_position) {
    if (ui::TouchSelectionController* controller =
            manager_->GetTouchSelectionController()) {
      controller->HideAndDisallowShowingAutomatically();
    }
    return;
  }
  if (auto* input_handler = rwhv_->host()->GetFrameWidgetInputHandler()) {
    input_handler->MoveCaret(*child_position);
  }
}

void TouchSelectionControllerClientChildFrame::MoveRangeSelectionExtent(
    const gfx::PointF& extent) {
  if (!IsClientFocused()) {
    InvalidateAndHide();
    return;
  }
  std::optional<gfx::Point> child_extent = ConvertFromRoot(extent);
  if (!child_extent) {
    if (ui::TouchSelectionController* controller =
            manager_->GetTouchSelectionController()) {
      controller->HideAndDisallowShowingAutomatically();
    }
    return;
  }
  if (auto* input_handler = rwhv_->host()->GetFrameWidgetInputHandler()) {
    input_handler->MoveRangeSelectionExtent(*child_extent);
  }
}

void TouchSelectionControllerClientChildFrame::SelectBetweenCoordinates(
    const gfx::PointF& base,
    const gfx::PointF& extent) {
  if (!IsClientFocused()) {
    InvalidateAndHide();
    return;
  }
  std::optional<gfx::Point> child_base = ConvertFromRoot(base);
  std::optional<gfx::Point> child_extent = ConvertFromRoot(extent);
  if (!child_base || !child_extent) {
    if (ui::TouchSelectionController* controller =
            manager_->GetTouchSelectionController()) {
      controller->HideAndDisallowShowingAutomatically();
    }
    return;
  }
  if (auto* input_handler = rwhv_->host()->GetFrameWidgetInputHandler()) {
    input_handler->SelectRange(*child_base, *child_extent);
  }
}

void TouchSelectionControllerClientChildFrame::OnSelectionEvent(
    ui::SelectionEventType event) {
  NOTREACHED();
}

void TouchSelectionControllerClientChildFrame::OnDragUpdate(
    const ui::TouchSelectionDraggable::Type type,
    const gfx::PointF& position) {
  NOTREACHED();
}

std::unique_ptr<ui::TouchHandleDrawable>
TouchSelectionControllerClientChildFrame::CreateDrawable() {
  NOTREACHED();
}

bool TouchSelectionControllerClientChildFrame::IsCommandIdEnabled(
    int command_id,
    bool can_paste) const {
  if (!TextInputManager::IsViewFocused(rwhv_)) {
    return false;
  }
  const ui::TextInputType text_input_type = rwhv_->GetTextInputType();
  bool editable = text_input_type != ui::TEXT_INPUT_TYPE_NONE;
  bool readable = text_input_type != ui::TEXT_INPUT_TYPE_PASSWORD;
  // Use the length, which also counts a masked password selection.
  bool has_selection = rwhv_->GetSelectedTextLength() > 0;
  switch (command_id) {
    case std::to_underlying(ui::TouchEditable::MenuCommands::kCut):
      return editable && readable && has_selection;
    case std::to_underlying(ui::TouchEditable::MenuCommands::kCopy):
      return readable && has_selection;
    case std::to_underlying(ui::TouchEditable::MenuCommands::kPaste): {
      return editable && can_paste;
    }
    case std::to_underlying(ui::TouchEditable::MenuCommands::kSelectAll): {
      gfx::Range text_range;
      if (rwhv_->GetTextRange(&text_range)) {
        return text_range.length() > rwhv_->GetSelectedTextLength();
      }
      return true;
    }
    case std::to_underlying(ui::TouchEditable::MenuCommands::kSelectWord): {
      gfx::Range text_range;
      if (rwhv_->GetTextRange(&text_range)) {
        return readable && !has_selection && !text_range.is_empty();
      }
      return readable && !has_selection;
    }
    default:
      return false;
  }
}

void TouchSelectionControllerClientChildFrame::ExecuteCommand(int command_id,
                                                              int event_flags) {
  if (!IsClientFocused()) {
    InvalidateAndHide();
    return;
  }
  if (command_id !=
          std::to_underlying(ui::TouchEditable::MenuCommands::kSelectAll) &&
      command_id !=
          std::to_underlying(ui::TouchEditable::MenuCommands::kSelectWord)) {
    if (ui::TouchSelectionController* controller =
            manager_->GetTouchSelectionController()) {
      // Hiding the handles can close the quick menu, which can synchronously
      // destroy `this` or shift focus to another frame.
      base::WeakPtr<ui::TouchSelectionMenuClient> weak_this = GetWeakPtr();
      controller->HideAndDisallowShowingAutomatically();
      if (!weak_this || !IsClientFocused()) {
        return;
      }
    }
  }
  RenderWidgetHostImpl* host = rwhv_->host();
  RenderWidgetHostDelegate* host_delegate = host ? host->delegate() : nullptr;
  if (!host_delegate) {
    return;
  }

  switch (command_id) {
    case std::to_underlying(ui::TouchEditable::MenuCommands::kCut):
      host_delegate->CutForWidget(host);
      break;
    case std::to_underlying(ui::TouchEditable::MenuCommands::kCopy):
      host_delegate->CopyForWidget(host);
      break;
    case std::to_underlying(ui::TouchEditable::MenuCommands::kPaste):
      host_delegate->PasteForWidget(host);
      break;
    case std::to_underlying(ui::TouchEditable::MenuCommands::kSelectAll):
      host_delegate->SelectAllForWidget(host);
      break;
    case std::to_underlying(ui::TouchEditable::MenuCommands::kSelectWord):
      host_delegate->SelectAroundCaretForWidget(
          host, blink::mojom::SelectionGranularity::kWord,
          /*should_show_handle=*/true,
          /*should_show_context_menu=*/false);
      break;
    default:
      NOTREACHED();
  }
}

void TouchSelectionControllerClientChildFrame::RunContextMenu() {
  if (!IsClientFocused()) {
    InvalidateAndHide();
    return;
  }
  ui::TouchSelectionController* controller =
      manager_->GetTouchSelectionController();
  if (!controller) {
    return;
  }
  gfx::RectF anchor_rect = controller->GetVisibleRectBetweenBounds();
  gfx::PointF anchor_point =
      gfx::PointF(anchor_rect.CenterPoint().x(), anchor_rect.y());
  gfx::PointF origin = rwhv_->TransformPointToRootCoordSpaceF(gfx::PointF());
  anchor_point.Offset(-origin.x(), -origin.y());
  RenderWidgetHostImpl* host = rwhv_->host();
  host->GetRenderInputRouter()->ShowContextMenuAtPoint(
      gfx::ToRoundedPoint(anchor_point),
      ui::mojom::MenuSourceType::kTouchEditMenu);

  // Hide selection handles after getting rect-between-bounds from touch
  // selection controller; otherwise, rect would be empty and the above
  // calculations would be invalid.
  controller->HideAndDisallowShowingAutomatically();
}

bool TouchSelectionControllerClientChildFrame::ShouldShowQuickMenu(
    bool can_paste) {
  // Re-checked asynchronously after ARC text-selection action queries in
  // TouchSelectionMenuRunnerChromeOS::OpenMenuWithTextSelectionAction().
  return IsClientFocused();
}

std::u16string TouchSelectionControllerClientChildFrame::GetSelectedText() {
  if (!IsClientFocused()) {
    return std::u16string();
  }
  return rwhv_->GetSelectedText();
}

}  // namespace content
