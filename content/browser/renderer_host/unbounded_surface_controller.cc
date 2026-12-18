// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/unbounded_surface_controller.h"

#include <algorithm>
#include <array>
#include <utility>

#include "base/check.h"
#include "base/feature_list.h"
#include "content/browser/renderer_host/render_widget_host_view_base.h"
#include "content/browser/renderer_host/unbounded_surface_window.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/input/web_touch_event.h"
#include "ui/gfx/geometry/vector2d_f.h"

namespace content {

UnboundedSurfaceController::UnboundedSurfaceController(
    RenderWidgetHostViewBase& view)
    : view_(view) {}

UnboundedSurfaceController::~UnboundedSurfaceController() = default;

UnboundedSurfaceWindow* UnboundedSurfaceController::Create(
    const gfx::Rect& bounds_in_screen,
    base::WeakPtr<RenderWidgetHostViewBase> subframe_view) {
  // Destroy any existing window before creating a new one so teardown side
  // effects (e.g. restoring CursorManager overrides on macOS) complete before
  // the new window initializes.
  window_.reset();
  window_ = view_->CreateUnboundedSurfaceWindow(bounds_in_screen,
                                                std::move(subframe_view));
  return GetWindow();
}

void UnboundedSurfaceController::Destroy(
    base::WeakPtr<UnboundedSurfaceWindow> window) {
  // Only destroy the window if it matches the active window to prevent
  // asynchronous destruction tasks from destroying a newly created window.
  // If the weak pointer is null, it means the window was already destroyed,
  // so we do nothing.
  if (window && window_.get() == window.get()) {
    window_.reset();
  }
}

void UnboundedSurfaceController::DestroyForThisView() {
  if (window_) {
    Destroy(window_->GetWeakPtr());
  } else if (RenderWidgetHostViewBase* root_view = view_->GetRootView()) {
    if (UnboundedSurfaceWindow* window =
            root_view->unbounded_surface_controller().GetWindow();
        window && window->GetTargetView() == &*view_) {
      root_view->unbounded_surface_controller().Destroy(window->GetWeakPtr());
    }
  }
}

bool UnboundedSurfaceController::HasActiveSurface() const {
  return !!window_ || has_active_surface_for_testing_;
}

UnboundedSurfaceWindow* UnboundedSurfaceController::GetWindow() const {
  CHECK(!window_ ||
            base::FeatureList::IsEnabled(blink::features::kUnboundedElement),
        base::NotFatalUntil::M158);
  return window_.get();
}

void UnboundedSurfaceController::Dismiss() {
  dismiss_called_for_testing_ = true;
  if (window_) {
    window_->Dismiss();
  } else if (RenderWidgetHostViewBase* root_view = view_->GetRootView();
             root_view && root_view != &*view_) {
    root_view->unbounded_surface_controller().Dismiss();
  }
}

void UnboundedSurfaceController::MaybeDismissForTouchEvent(
    const blink::WebTouchEvent& event) {
  if (!event.IsTouchSequenceStart()) {
    return;
  }
  std::array<gfx::PointF, blink::WebTouchEvent::kTouchesLengthCap> points;
  const size_t count = std::min<size_t>(event.touches_length, points.size());
  for (size_t i = 0; i < count; ++i) {
    points[i] = event.touches[i].PositionInWidget();
  }
  MaybeDismissForPoints(base::span(points).first(count), /*is_touch=*/true);
}

void UnboundedSurfaceController::MaybeDismissForPoints(
    base::span<const gfx::PointF> points_in_view,
    bool is_touch) {
  if (points_in_view.empty()) {
    return;
  }
  RenderWidgetHostViewBase* root_view = view_->GetRootView();
  UnboundedSurfaceWindow* unbounded_window =
      root_view ? root_view->unbounded_surface_controller().GetWindow()
                : nullptr;
  if (!unbounded_window || !unbounded_window->IsValid()) {
    return;
  }
  if (is_touch && unbounded_window->HasActiveTouch()) {
    return;
  }
  const bool is_subframe = &*view_ != root_view;
  // Allow a small float tolerance to absorb precision loss from round-tripping
  // coordinates root -> child -> root under non-unit DSF or CSS transforms.
  constexpr float kRoundTripTolerance = 1e-2f;
  const float tolerance = is_subframe ? kRoundTripTolerance : 0.0f;
  for (const gfx::PointF& point_in_view : points_in_view) {
    gfx::PointF point_in_root = point_in_view;
    if (is_subframe && !view_->TransformPointToCoordSpaceForView(
                           point_in_view, root_view, &point_in_root)) {
      point_in_root =
          point_in_view +
          gfx::Vector2dF(view_->GetViewBounds().OffsetFromOrigin() -
                         root_view->GetViewBounds().OffsetFromOrigin());
    }
    if (unbounded_window->ContainsRootPoint(point_in_root, tolerance)) {
      return;
    }
  }
  root_view->unbounded_surface_controller().Dismiss();
}

input::RenderWidgetHostViewInput* UnboundedSurfaceController::GetTargetAtPoint(
    const gfx::PointF& point_in_root,
    gfx::PointF* transformed_point) {
  if (!window_ || !window_->ContainsRootPoint(point_in_root)) {
    return nullptr;
  }
  RenderWidgetHostViewBase* target_view = window_->GetTargetView();
  if (!target_view) {
    return nullptr;
  }
  if (!view_->TransformPointToCoordSpaceForView(point_in_root, target_view,
                                                transformed_point)) {
    return nullptr;
  }
  return target_view;
}

void UnboundedSurfaceController::SetHasActiveSurfaceForTesting(
    bool has_active) {
  has_active_surface_for_testing_ = has_active;
}

bool UnboundedSurfaceController::TakeDismissCalledForTesting() {
  return std::exchange(dismiss_called_for_testing_, false);
}

}  // namespace content
