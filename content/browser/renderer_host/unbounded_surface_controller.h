// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_RENDERER_HOST_UNBOUNDED_SURFACE_CONTROLLER_H_
#define CONTENT_BROWSER_RENDERER_HOST_UNBOUNDED_SURFACE_CONTROLLER_H_

#include <memory>

#include "base/containers/span.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "content/common/content_export.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"

namespace blink {
class WebTouchEvent;
}

namespace input {
class RenderWidgetHostViewInput;
}

namespace content {

class RenderWidgetHostViewBase;
class UnboundedSurfaceWindow;

// Owns and manages the unbounded-surface window, hit-test targeting, and
// light-dismiss logic for a RenderWidgetHostViewBase.
class CONTENT_EXPORT UnboundedSurfaceController {
 public:
  explicit UnboundedSurfaceController(RenderWidgetHostViewBase& view);
  UnboundedSurfaceController(const UnboundedSurfaceController&) = delete;
  UnboundedSurfaceController& operator=(const UnboundedSurfaceController&) =
      delete;
  ~UnboundedSurfaceController();

  // Creates the native window of an unbounded element hosted by `view_`,
  // destroying any existing window first, and returns the created window (or
  // nullptr on failure). Called by UnboundedSurfaceHostImpl, which owns the
  // policy and Mojo endpoints.
  UnboundedSurfaceWindow* Create(
      const gfx::Rect& bounds_in_screen,
      base::WeakPtr<RenderWidgetHostViewBase> subframe_view);

  // Destroys the active window if it matches `window`. No-op if `window` is
  // null or does not match the current window.
  void Destroy(base::WeakPtr<UnboundedSurfaceWindow> window);

  // Destroys the active unbounded surface if `view_` is either the root view
  // hosting it or the subframe view (`GetTargetView()`) that owns it.
  void DestroyForThisView();

  bool HasActiveSurface() const;
  UnboundedSurfaceWindow* GetWindow() const;

  // Dismisses any active unbounded surface associated with `view_` or its root
  // view.
  void Dismiss();

  // Dismisses any active unbounded surface on the root view if `event` begins a
  // new touch sequence completely outside the surface's bounds.
  void MaybeDismissForTouchEvent(const blink::WebTouchEvent& event);

  // Dismisses any active unbounded surface on the root view if none of
  // `points_in_view` (in `view_`'s DIP coordinates) fall inside the surface's
  // bounds. When `is_touch` is true, also skips dismissal if the surface window
  // already has an active touch point (e.g. a secondary finger landing on the
  // parent view while finger 0 is active on the surface window).
  void MaybeDismissForPoints(base::span<const gfx::PointF> points_in_view,
                             bool is_touch);

  // If `view_` hosts an active unbounded surface containing `point_in_root`
  // (in root-view DIP coordinates), returns the view that owns that surface
  // and populates `transformed_point` in that view's coordinate space.
  input::RenderWidgetHostViewInput* GetTargetAtPoint(
      const gfx::PointF& point_in_root,
      gfx::PointF* transformed_point);

  void SetHasActiveSurfaceForTesting(bool has_active);
  bool TakeDismissCalledForTesting();

 private:
  const raw_ref<RenderWidgetHostViewBase> view_;
  std::unique_ptr<UnboundedSurfaceWindow> window_;
  bool has_active_surface_for_testing_ = false;
  bool dismiss_called_for_testing_ = false;
};

}  // namespace content

#endif  // CONTENT_BROWSER_RENDERER_HOST_UNBOUNDED_SURFACE_CONTROLLER_H_
