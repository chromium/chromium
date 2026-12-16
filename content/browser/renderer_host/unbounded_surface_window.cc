// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/unbounded_surface_window.h"

#include <optional>
#include <type_traits>
#include <utility>

#include "base/feature_list.h"
#include "base/task/single_thread_task_runner.h"
#include "cc/base/features.h"
#include "components/input/cursor_manager.h"
#include "components/viz/common/surfaces/frame_sink_id.h"
#include "components/viz/common/surfaces/local_surface_id.h"
#include "components/viz/common/surfaces/parent_local_surface_id_allocator.h"
#include "content/browser/renderer_host/render_widget_host_impl.h"
#include "content/browser/renderer_host/render_widget_host_view_base.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "third_party/blink/public/common/input/web_mouse_wheel_event.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/latency/latency_info.h"

namespace content {

// static
UnboundedSurfaceWindow::ActivatedSurfaceId
UnboundedSurfaceWindow::MergeActivatedSurfaceId(
    viz::ParentLocalSurfaceIdAllocator& allocator,
    const viz::LocalSurfaceId& activated_id) {
  const viz::LocalSurfaceId current_id = allocator.GetCurrentLocalSurfaceId();
  if (!activated_id.is_valid() || !current_id.is_valid() ||
      activated_id.embed_token() != current_id.embed_token()) {
    return ActivatedSurfaceId::kNone;
  }
  if (allocator.UpdateFromChild(activated_id)) {
    return ActivatedSurfaceId::kNewChildId;
  }
  // The frame sink only ever increases its child sequence number, and its
  // surfaces activate in the order in which they are created, because the
  // frames of an unbounded element don't wait on other surfaces. So a surface
  // under the current parent sequence number with an older child sequence
  // number than the one that is embedded means that the frame sink started
  // over from an id that predates it. Under TreesInViz this happens after a
  // GPU process crash: Viz starts fresh and the renderer's re-created
  // `LayerContext` starts the frame sink from the last id that the renderer
  // was given, which doesn't have the child ids allocated in Viz since. None
  // of its surfaces would be embedded until its child sequence number caught
  // up, so move both sides to a new allocation group: only a new embed token
  // makes `ChildLocalSurfaceIdAllocator::UpdateFromParent()` adopt the
  // parent's child sequence number and resync the two sides. (If the
  // `LayerContext` is re-created while Viz stays alive, `LayerContextImpl`
  // starts the new frame sink past the surfaces of the previous one instead.)
  // Without TreesInViz the renderer's allocator lives as long as its frame
  // sink, so ids don't go back.
  if (!base::FeatureList::IsEnabled(::features::kTreesInViz) ||
      activated_id.parent_sequence_number() !=
          current_id.parent_sequence_number() ||
      activated_id.child_sequence_number() >=
          current_id.child_sequence_number()) {
    return ActivatedSurfaceId::kNone;
  }
  allocator.Invalidate(/*also_invalidate_allocation_group=*/true);
  allocator.GenerateId();
  return ActivatedSurfaceId::kNewAllocationGroup;
}

// static
std::optional<gfx::PointF>
UnboundedSurfaceWindow::TransformScreenPointToViewCoordSpace(
    RenderWidgetHostViewBase* target_view,
    const gfx::PointF& screen_point) {
  if (!target_view) {
    return std::nullopt;
  }
  auto* root_view =
      static_cast<RenderWidgetHostViewBase*>(target_view->GetRootView());
  if (!root_view) {
    return std::nullopt;
  }
  gfx::Point root_origin = root_view->GetViewBounds().origin();
  gfx::PointF root_point =
      screen_point - gfx::Vector2dF(root_origin.x(), root_origin.y());
  gfx::PointF local_point;
  if (!root_view->TransformPointToCoordSpaceForView(root_point, target_view,
                                                    &local_point)) {
    return std::nullopt;
  }
  return local_point;
}

// static
bool UnboundedSurfaceWindow::TransformEventCoordinatesToView(
    RenderWidgetHostViewBase* target_view,
    blink::WebMouseEvent& web_event) {
  std::optional<gfx::PointF> local_point = TransformScreenPointToViewCoordSpace(
      target_view, web_event.PositionInScreen());
  if (!local_point) {
    return false;
  }
  web_event.SetPositionInWidget(local_point->x(), local_point->y());
  return true;
}

UnboundedSurfaceWindow::UnboundedSurfaceWindow(
    base::WeakPtr<RenderWidgetHostViewBase> parent_view,
    base::WeakPtr<RenderWidgetHostViewBase> subframe_view)
    : parent_view_(std::move(parent_view)),
      subframe_view_(std::move(subframe_view)) {}

UnboundedSurfaceWindow::~UnboundedSurfaceWindow() {
  ClearViewUnderCursorOverride();
  NotifyWindowDestroyed();
}

void UnboundedSurfaceWindow::SetViewUnderCursorOverride(
    RenderWidgetHostViewBase* target_view) {
  if (!parent_view_ || parent_view_->IsPointerLocked()) {
    return;
  }
  if (input::CursorManager* cursor_manager = parent_view_->GetCursorManager()) {
    cursor_manager->SetViewUnderCursorOverride(target_view);
  }
}

void UnboundedSurfaceWindow::ClearViewUnderCursorOverride() {
  // Skip this while `parent_view_` is itself inside DestroyOrDefer(): its weak
  // pointer is still valid at that point, but its platform widget may already
  // be gone (e.g. `ns_view_` on macOS), and the CursorManager dies with it.
  if (!parent_view_ || parent_view_->destroy_pending()) {
    return;
  }
  if (input::CursorManager* cursor_manager = parent_view_->GetCursorManager()) {
    cursor_manager->SetViewUnderCursorOverride(nullptr);
  }
}

void UnboundedSurfaceWindow::NotifyWindowDestroyed() {
  if (Delegate* delegate = std::exchange(delegate_, nullptr)) {
    delegate->OnWindowDestroyed();
  }
}

void UnboundedSurfaceWindow::NotifyLocalSurfaceIdChanged() {
  if (delegate_) {
    delegate_->OnLocalSurfaceIdChanged();
  }
}

RenderWidgetHostViewBase* UnboundedSurfaceWindow::GetTargetView() const {
  return subframe_view_ ? subframe_view_.get() : parent_view_.get();
}

bool UnboundedSurfaceWindow::HasActiveTouch() const {
  return false;
}

bool UnboundedSurfaceWindow::ContainsRootPoint(const gfx::PointF& root_point,
                                               float tolerance) const {
  if (!IsValid() || !parent_view_) {
    return false;
  }
  gfx::RectF bounds(GetHitTestBounds());
  // The tolerance must not make an empty area take input.
  if (bounds.IsEmpty()) {
    return false;
  }
  if (tolerance > 0.0f) {
    bounds.Outset(tolerance);
  }
  gfx::PointF bounds_point =
      root_point +
      gfx::Vector2dF(parent_view_->GetViewBounds().OffsetFromOrigin());
  return bounds.Contains(bounds_point);
}

std::optional<viz::FrameSinkId>
UnboundedSurfaceWindow::GetTargetViewFrameSinkId() const {
  RenderWidgetHostViewBase* target_view = GetTargetView();
  if (!target_view || !target_view->host()) {
    return std::nullopt;
  }
  return target_view->host()->GetFrameSinkId();
}

void UnboundedSurfaceWindow::SetHitTestInsets(const gfx::Insets& insets) {}

gfx::Rect UnboundedSurfaceWindow::GetHitTestBounds() const {
  return GetBounds();
}

template <typename EventType>
RenderWidgetHostViewBase* UnboundedSurfaceWindow::PrepareEventForTargetView(
    EventType& web_event) {
  RenderWidgetHostViewBase* target_view = GetTargetView();
  if (!target_view || !target_view->host()) {
    return nullptr;
  }
  if (!TransformEventCoordinatesToView(target_view, web_event)) {
    return nullptr;
  }
  return target_view;
}

void UnboundedSurfaceWindow::UpdateCursorPositionOverrideFromScreenPoint(
    const gfx::PointF& screen_point) {
  if (!parent_view_ || parent_view_->destroy_pending() ||
      parent_view_->IsPointerLocked()) {
    return;
  }
  auto* root_view =
      static_cast<RenderWidgetHostViewBase*>(parent_view_->GetRootView());
  if (!root_view || root_view->destroy_pending()) {
    return;
  }
  if (input::CursorManager* cursor_manager = root_view->GetCursorManager()) {
    cursor_manager->UpdateCursorPositionOverride(
        screen_point - root_view->GetViewBounds().OffsetFromOrigin());
  }
}

void UnboundedSurfaceWindow::RouteMouseEvent(
    const blink::WebMouseEvent& event) {
  if (event.GetType() == blink::WebInputEvent::Type::kMouseLeave) {
    ClearViewUnderCursorOverride();
  } else {
    UpdateCursorPositionOverrideFromScreenPoint(event.PositionInScreen());
    if (event.GetType() == blink::WebInputEvent::Type::kMouseMove) {
      if (RenderWidgetHostViewBase* target_view = GetTargetView()) {
        SetViewUnderCursorOverride(target_view);
      }
    }
  }
  blink::WebMouseEvent web_event = event;
  if (RenderWidgetHostViewBase* target_view =
          PrepareEventForTargetView(web_event)) {
    target_view->ProcessMouseEvent(web_event, ui::LatencyInfo());
  }
}

void UnboundedSurfaceWindow::RouteMouseWheelEvent(
    const blink::WebMouseWheelEvent& event) {
  UpdateCursorPositionOverrideFromScreenPoint(event.PositionInScreen());
  blink::WebMouseWheelEvent web_event = event;
  if (RenderWidgetHostViewBase* target_view =
          PrepareEventForTargetView(web_event)) {
    target_view->ProcessMouseWheelEvent(web_event, ui::LatencyInfo());
  }
}

void UnboundedSurfaceWindow::Dismiss() {
  if (!IsValid()) {
    return;
  }
  if (delegate_) {
    delegate_->OnDismissRequested();
    return;
  }
  ScheduleDeferredDestroy();
}

void UnboundedSurfaceWindow::NotifyTargetViewMoved() {
  if (IsValid() && delegate_) {
    delegate_->OnTargetViewMoved();
  }
}

void UnboundedSurfaceWindow::ScheduleDeferredDestroy() {
  // Destruction is deferred to a posted task so that callers in active call
  // stacks (e.g. Mojo message dispatchers or timer callbacks) can return safely
  // before the window and its associated platform objects are destroyed.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&UnboundedSurfaceWindow::DestroyInternal, GetWeakPtr()));
}

void UnboundedSurfaceWindow::DestroyInternal() {
  TeardownAndDestroy();
}

}  // namespace content
