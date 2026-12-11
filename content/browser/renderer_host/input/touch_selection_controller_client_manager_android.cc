// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/input/touch_selection_controller_client_manager_android.h"

#include "content/browser/renderer_host/render_widget_host_view_android.h"

namespace content {

TouchSelectionControllerClientManagerAndroid::
    TouchSelectionControllerClientManagerAndroid(
        RenderWidgetHostViewAndroid* rwhv)
    : rwhv_(rwhv), active_client_(rwhv) {
  CHECK(rwhv_, base::NotFatalUntil::M152);
}

TouchSelectionControllerClientManagerAndroid::
    ~TouchSelectionControllerClientManagerAndroid() {
  for (auto& observer : observers_)
    observer.OnManagerWillDestroy(this);
}

void TouchSelectionControllerClientManagerAndroid::Detach() {
  rwhv_ = nullptr;
  active_client_ = nullptr;
}

void TouchSelectionControllerClientManagerAndroid::OnFocusedWidgetChanged() {
  if (!rwhv_) {
    return;
  }
  if (active_client_ && active_client_->IsClientFocused()) {
    return;
  }
  const bool has_active_selection =
      manager_selection_start_.HasHandle() ||
      manager_selection_end_.HasHandle() ||
      (GetTouchSelectionController() &&
       GetTouchSelectionController()->active_status() !=
           ui::TouchSelectionController::ActiveStatus::kInactive);
  ui::TouchSelectionControllerClient* previous_client = active_client_;
  active_client_ = rwhv_;
  manager_selection_start_ = gfx::SelectionBound();
  manager_selection_end_ = gfx::SelectionBound();
  if (previous_client && previous_client != rwhv_) {
    previous_client->OnClientDeactivated();
  }
  if (!has_active_selection) {
    return;
  }
  if (ui::TouchSelectionController* controller =
          GetTouchSelectionController()) {
    controller->OnSelectionBoundsChanged(gfx::SelectionBound(),
                                         gfx::SelectionBound());
  }
}

// TouchSelectionControllerClientManager implementation.
void TouchSelectionControllerClientManagerAndroid::DidStopFlinging() {
  // TODO(wjmaclean): determine what, if anything, needs to happen here.
}

void TouchSelectionControllerClientManagerAndroid::OnSwipeToMoveCursorBegin() {}

void TouchSelectionControllerClientManagerAndroid::OnSwipeToMoveCursorEnd() {}

void TouchSelectionControllerClientManagerAndroid::OnClientHitTestRegionUpdated(
    ui::TouchSelectionControllerClient* client) {
  if (client != active_client_ || !GetTouchSelectionController() ||
      GetTouchSelectionController()->active_status() ==
          ui::TouchSelectionController::ActiveStatus::kInactive) {
    return;
  }

  active_client_->DidScroll();
}

void TouchSelectionControllerClientManagerAndroid::UpdateClientSelectionBounds(
    const gfx::SelectionBound& start,
    const gfx::SelectionBound& end,
    ui::TouchSelectionControllerClient* client,
    ui::TouchSelectionMenuClient* menu_client) {
  if (!rwhv_) {
    return;
  }
  if (!client || !client->IsClientFocused()) {
    if (client && client == active_client_) {
      active_client_ = rwhv_;
      manager_selection_start_ = gfx::SelectionBound();
      manager_selection_end_ = gfx::SelectionBound();
      client->OnClientDeactivated();
      if (ui::TouchSelectionController* controller =
              GetTouchSelectionController()) {
        controller->OnSelectionBoundsChanged(gfx::SelectionBound(),
                                             gfx::SelectionBound());
      }
    }
    return;
  }
  if (client != active_client_ && (!start.HasHandle() || !start.visible()) &&
      (!end.HasHandle() || !end.visible())) {
    return;
  }

  ui::TouchSelectionControllerClient* previous_client = active_client_;
  active_client_ = client;
  manager_selection_start_ = start;
  manager_selection_end_ = end;
  if (previous_client && previous_client != client) {
    previous_client->OnClientDeactivated();
  }

  // Notify TouchSelectionController if anything should change here. Only
  // update if the client is different and not making a change to empty, or
  // is the same client.
  if (GetTouchSelectionController()) {
    GetTouchSelectionController()->OnSelectionBoundsChanged(
        manager_selection_start_, manager_selection_end_);
  }
}

void TouchSelectionControllerClientManagerAndroid::InvalidateClient(
    ui::TouchSelectionControllerClient* client) {
  if (active_client_ == client) {
    active_client_ = rwhv_;
    manager_selection_start_ = gfx::SelectionBound();
    manager_selection_end_ = gfx::SelectionBound();
  }
}

ui::TouchSelectionController*
TouchSelectionControllerClientManagerAndroid::GetTouchSelectionController() {
  return rwhv_ ? rwhv_->touch_selection_controller() : nullptr;
}

void TouchSelectionControllerClientManagerAndroid::AddObserver(
    Observer* observer) {
  observers_.AddObserver(observer);
}

void TouchSelectionControllerClientManagerAndroid::RemoveObserver(
    Observer* observer) {
  observers_.RemoveObserver(observer);
}

void TouchSelectionControllerClientManagerAndroid::ShowContextMenu(
    const gfx::Point& location) {
  if (active_client_) {
    active_client_->ShowTouchSelectionContextMenu(location);
  }
}

// TouchSelectionControllerClient implementation.
bool TouchSelectionControllerClientManagerAndroid::SupportsAnimation() const {
  return rwhv_ && rwhv_->SupportsAnimation();
}

void TouchSelectionControllerClientManagerAndroid::SetNeedsAnimate() {
  if (rwhv_) {
    rwhv_->SetNeedsAnimate();
  }
}

void TouchSelectionControllerClientManagerAndroid::MoveCaret(
    const gfx::PointF& position) {
  if (active_client_) {
    active_client_->MoveCaret(position);
  }
}

void TouchSelectionControllerClientManagerAndroid::MoveRangeSelectionExtent(
    const gfx::PointF& extent) {
  if (active_client_) {
    active_client_->MoveRangeSelectionExtent(extent);
  }
}

void TouchSelectionControllerClientManagerAndroid::SelectBetweenCoordinates(
    const gfx::PointF& base,
    const gfx::PointF& extent) {
  if (active_client_) {
    active_client_->SelectBetweenCoordinates(base, extent);
  }
}

void TouchSelectionControllerClientManagerAndroid::OnSelectionEvent(
    ui::SelectionEventType event) {
  if (!rwhv_) {
    return;
  }
  // Always defer to the top-level RWHV TSC for this.
  rwhv_->OnSelectionEvent(event);
}

void TouchSelectionControllerClientManagerAndroid::OnDragUpdate(
    const ui::TouchSelectionDraggable::Type type,
    const gfx::PointF& position) {
  if (!rwhv_) {
    return;
  }
  rwhv_->OnDragUpdate(type, position);
}

std::unique_ptr<ui::TouchHandleDrawable>
TouchSelectionControllerClientManagerAndroid::CreateDrawable() {
  return rwhv_ ? rwhv_->CreateDrawable() : nullptr;
}

void TouchSelectionControllerClientManagerAndroid::DidScroll() {
  // Nothing needs to be done here.
}

void TouchSelectionControllerClientManagerAndroid::
    ShowTouchSelectionContextMenu(const gfx::Point& location) {
  if (active_client_) {
    active_client_->ShowTouchSelectionContextMenu(location);
  }
}

bool TouchSelectionControllerClientManagerAndroid::IsClientFocused() {
  return active_client_ && active_client_->IsClientFocused();
}

}  // namespace content
