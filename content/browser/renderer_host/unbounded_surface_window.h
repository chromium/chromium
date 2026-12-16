// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_RENDERER_HOST_UNBOUNDED_SURFACE_WINDOW_H_
#define CONTENT_BROWSER_RENDERER_HOST_UNBOUNDED_SURFACE_WINDOW_H_

#include <optional>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "components/viz/common/surfaces/frame_sink_id.h"
#include "components/viz/common/surfaces/local_surface_id.h"
#include "content/common/content_export.h"
#include "content/public/browser/render_widget_host_view.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "services/viz/public/mojom/compositing/compositor_frame_sink.mojom.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/native_ui_types.h"

namespace blink {
class WebMouseEvent;
class WebMouseWheelEvent;
}

namespace gfx {
class Insets;
}

namespace ui {
class Cursor;
}

namespace viz {
class ParentLocalSurfaceIdAllocator;
}

namespace content {

class RenderWidgetHostViewBase;

// The native window displaying an unbounded element. This is a platform object
// owned by the root RenderWidgetHostView. The Mojo endpoints and the policy
// (bounds constraints, dismissal handshake) live in UnboundedSurfaceHostImpl,
// which is tied to the requesting document.
class CONTENT_EXPORT UnboundedSurfaceWindow {
 public:
  class Delegate {
   public:
    // Called when the user asks to dismiss the window (e.g. Esc, outside
    // click).
    virtual void OnDismissRequested() = 0;

    // Called when the window is destroyed for a reason other than the
    // delegate asking for it (e.g. another document opened a surface in the
    // same tab, or the root view went away). The window must not be used
    // anymore.
    virtual void OnWindowDestroyed() = 0;

    // Called when the target view may have moved relative to the root view
    // without the renderer sending new bounds, e.g. when the embedder of an
    // OOPIF re-lays out after a zoom change. The window's screen bounds are
    // derived from the target view's position, so they may be stale.
    virtual void OnTargetViewMoved() = 0;

    // Called when the window allocates a new `LocalSurfaceId` on its own,
    // outside `SetBounds()` (e.g. when it starts a new allocation group), so
    // that the renderer can be told about it.
    virtual void OnLocalSurfaceIdChanged() = 0;

   protected:
    virtual ~Delegate() = default;
  };

  // How a surface that activated in the window's frame sink changed the
  // window's `LocalSurfaceId`. See `MergeActivatedSurfaceId()`.
  enum class ActivatedSurfaceId {
    // Nothing changed: the surface isn't newer than what the window embeds, or
    // it is from another allocation group.
    kNone,
    // The frame sink allocated a newer child `LocalSurfaceId` (e.g. for a new
    // size), which the window's id now includes.
    kNewChildId,
    // The frame sink restarted from an id that predates child ids the window
    // embeds, so the window allocated an id in a new allocation group for it.
    kNewAllocationGroup,
  };

  // Merges `activated_id`, the id of a surface that activated in the window's
  // frame sink, into `allocator`, which holds the id that the window embeds.
  // The caller embeds the allocator's id if the result isn't `kNone`, and
  // tells the delegate about it for `kNewAllocationGroup`.
  static ActivatedSurfaceId MergeActivatedSurfaceId(
      viz::ParentLocalSurfaceIdAllocator& allocator,
      const viz::LocalSurfaceId& activated_id);

  UnboundedSurfaceWindow(base::WeakPtr<RenderWidgetHostViewBase> parent_view,
                         base::WeakPtr<RenderWidgetHostViewBase> subframe_view);
  virtual ~UnboundedSurfaceWindow();

  void set_delegate(Delegate* delegate) { delegate_ = delegate; }

  virtual bool IsValid() const = 0;
  virtual gfx::NativeWindow GetNativeWindow() const = 0;
  RenderWidgetHostViewBase* GetTargetView() const;

  // Initiates the dismissal of this window. The delegate runs the dismissal
  // handshake with the renderer. Without a delegate, the window is destroyed.
  void Dismiss();

  // Called by the target view when its transform to the root view may have
  // changed, so that the delegate can reposition the window.
  void NotifyTargetViewMoved();

  // Moves/resizes the window. Allocates a new parent LocalSurfaceId only when
  // the scale factor changed: the renderer allocates child LocalSurfaceIds for
  // the sizes it draws, which are embedded in OnFirstSurfaceActivation(), and
  // browser constraints only clip the surface.
  virtual void SetBounds(const gfx::Rect& bounds_in_screen) = 0;
  // Re-applies parent view content offsets (e.g. browser controls offsets on
  // Android) to the platform window's position without resizing the surface or
  // allocating a new LocalSurfaceId.
  virtual void UpdateContentOffsets() {}

  // Limits input to the window's bounds inset by `insets`, so that events over
  // the rest (e.g. a box-shadow) reach what is beneath the window. No-op by
  // default. TODO(crbug.com/508672616): Implement on macOS and Android.
  virtual void SetHitTestInsets(const gfx::Insets& insets);

  // Returns the part of GetBounds() that takes input, in screen coordinates.
  virtual gfx::Rect GetHitTestBounds() const;

  virtual viz::FrameSinkId GetFrameSinkId() const = 0;
  virtual viz::LocalSurfaceId GetLocalSurfaceId() const = 0;

  // Transforms a point in screen coordinates into the coordinate space of
  // `target_view`. Returns std::nullopt if the root view cannot be determined.
  static std::optional<gfx::PointF> TransformScreenPointToViewCoordSpace(
      RenderWidgetHostViewBase* target_view,
      const gfx::PointF& screen_point);

  // Transforms `web_event`'s screen position into `target_view`'s coordinate
  // space and updates its widget position. Returns true on success.
  static bool TransformEventCoordinatesToView(
      RenderWidgetHostViewBase* target_view,
      blink::WebMouseEvent& web_event);

  virtual void RouteMouseEvent(const blink::WebMouseEvent& event);
  virtual void RouteMouseWheelEvent(const blink::WebMouseWheelEvent& event);
  // Updates the cursor shown while the pointer is over the surface window, on
  // platforms where the surface window pushes cursor updates directly.
  virtual void DisplayCursor(const ui::Cursor& cursor) {}
  virtual gfx::Rect GetBounds() const = 0;

  // Returns true if this window currently has an active touch point.
  virtual bool HasActiveTouch() const;

  // Returns true if this window is valid and its hit-test bounds (optionally
  // outset by `tolerance` DIPs to absorb float round-trip error) contain
  // `root_point` (given in the root view's DIP coordinate space).
  bool ContainsRootPoint(const gfx::PointF& root_point,
                         float tolerance = 0.0f) const;
  virtual void CopyFromSurface(
      const gfx::Rect& src_subrect,
      const gfx::Size& dst_size,
      base::TimeDelta timeout,
      base::OnceCallback<void(const content::CopyFromSurfaceResult&)>
          callback) = 0;
  virtual base::WeakPtr<UnboundedSurfaceWindow> GetWeakPtr() = 0;
  virtual void EnsureSurfaceSynchronizedForWebTest() = 0;

  virtual void GetCompositorFrameSink(
      mojo::PendingReceiver<viz::mojom::CompositorFrameSink> sink,
      mojo::PendingRemote<viz::mojom::CompositorFrameSinkClient> client) = 0;

 protected:
  // Helper to schedule DestroyInternal() on the current thread.
  void ScheduleDeferredDestroy();

  // Returns the FrameSinkId of the target view's widget, if any. Its renderer
  // draws the element, through the LayerContext of the widget's
  // CompositorFrameSink when TreesInViz is enabled, so it owns the frame sink
  // that the element is drawn into.
  std::optional<viz::FrameSinkId> GetTargetViewFrameSinkId() const;

  // Tells the delegate, at most once, that the window is gone. Called on
  // destruction, and by subclasses when the platform window is destroyed
  // under them.
  void NotifyWindowDestroyed();

  // Tells the delegate that the window allocated a new `LocalSurfaceId`
  // outside `SetBounds()`.
  void NotifyLocalSurfaceIdChanged();

  // Platform-specific teardown step that destroys platform surfaces and
  // triggers deletion of this object via the parent view.
  virtual void TeardownAndDestroy() = 0;

  base::WeakPtr<RenderWidgetHostViewBase> parent_view_;
  base::WeakPtr<RenderWidgetHostViewBase> subframe_view_;

 private:
  // Destroys the surface, ending the window's lifetime.
  void DestroyInternal();

  template <typename EventType>
  RenderWidgetHostViewBase* PrepareEventForTargetView(EventType& web_event);

  // Mouse events over this window bypass RenderWidgetHostInputEventRouter, so
  // the root view's CursorManager has its view-under-cursor overridden with
  // `target_view` while the pointer is over the surface and cleared on mouse
  // leave or window destruction. No-op while the pointer is locked.
  void SetViewUnderCursorOverride(RenderWidgetHostViewBase* target_view);
  void ClearViewUnderCursorOverride();
  void UpdateCursorPositionOverrideFromScreenPoint(
      const gfx::PointF& screen_point);

  raw_ptr<Delegate> delegate_ = nullptr;
};

}  // namespace content

#endif  // CONTENT_BROWSER_RENDERER_HOST_UNBOUNDED_SURFACE_WINDOW_H_
