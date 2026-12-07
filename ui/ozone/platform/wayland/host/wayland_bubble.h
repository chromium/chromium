// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_OZONE_PLATFORM_WAYLAND_HOST_WAYLAND_BUBBLE_H_
#define UI_OZONE_PLATFORM_WAYLAND_HOST_WAYLAND_BUBBLE_H_

#include <optional>

#include "base/memory/weak_ptr.h"
#include "ui/gfx/geometry/point.h"
#include "ui/ozone/platform/wayland/host/wayland_window.h"
#include "ui/platform_window/platform_window_init_properties.h"

namespace ui {

// A WaylandWindow implementation to show kBubble and kPopup widgets.
// Implemented using a wl_subsurface object.
class WaylandBubble final : public WaylandWindow {
 public:
  WaylandBubble(PlatformWindowDelegate* delegate,
                WaylandConnection* connection,
                WaylandWindow* parent);
  WaylandBubble(const WaylandBubble&) = delete;
  WaylandBubble& operator=(const WaylandBubble&) = delete;
  ~WaylandBubble() override;

  bool activatable() const { return activatable_; }
  bool is_security_surface() const { return is_security_surface_; }
  wl_subsurface* subsurface() { return subsurface_.get(); }

  // PlatformWindow overrides:
  void Show(bool inactive) override;
  void Hide() override;
  bool IsVisible() const override;
  void SetBoundsInDIP(const gfx::Rect& bounds) override;
  void SetInputRegion(std::optional<std::vector<gfx::Rect>> region_px) override;
  void Activate() override;
  void Deactivate() override;

  // WaylandWindow overrides:
  void UpdateWindowScale(bool update_bounds) override;
  void OnSequencePoint(int64_t seq) override;
  void OnFrameCommitted(int64_t seq) override;
  void AckConfigure(uint32_t serial) override {}
  base::WeakPtr<WaylandWindow> AsWeakPtr() override;
  bool IsActive() const override;
  WaylandBubble* AsWaylandBubble() override;

 private:
  // WaylandWindow overrides:
  bool OnInitialize(PlatformWindowInitProperties properties,
                    PlatformWindowDelegate::State* state) override;
  bool IsSurfaceConfigured() override;
  void UpdateWindowMask() override;

  // Creates (if necessary) and shows a subsurface window in the parent.
  void AddToParentAsSubsurface();

  // If this is a visible security surface, closes the popups of the root
  // parent window that cover it, since they can't be stacked below it.
  void CloseObscuringPopups();

  // Sends the position of `latched_state()` relative to the parent if it
  // differs from the last position sent. If `sync_with_frame` is true, the
  // frame being played back is about to be committed: the subsurface is
  // switched to synchronized mode so that the new position and that frame are
  // applied together by the parent commit in OnFrameCommitted(). Otherwise,
  // the parent is committed right away.
  void UpdateSubsurfacePosition(bool sync_with_frame);

  // Commits the parent to apply a position sent by
  // UpdateSubsurfacePosition(/*sync_with_frame=*/true), and switches the
  // subsurface back to desynchronized mode.
  void CommitPendingSubsurfacePosition();

  wl::Object<wl_subsurface> subsurface_;

  // The last position sent with wl_subsurface.set_position, in the parent's
  // Wayland DIP coordinates.
  std::optional<gfx::Point> subsurface_position_;

  // Whether `subsurface_` is in synchronized mode until the parent commits
  // a position sent along with a frame.
  bool position_pending_parent_commit_ = false;

  // Copied from Widget::InitParams::activatable, indicates whether this bubble
  // take activation from the parent window.
  bool activatable_ = false;
  // Copied from Widget::InitParams::accept_events, indicates whether this
  // bubble traps inputs.
  bool accept_events_ = true;
  // Copied from PlatformWindowInitProperties::is_security_surface, indicates
  // whether this bubble must remain stacked above non-security sibling bubbles.
  bool is_security_surface_ = false;

  base::WeakPtrFactory<WaylandBubble> weak_ptr_factory_{this};
};

}  // namespace ui

#endif  // UI_OZONE_PLATFORM_WAYLAND_HOST_WAYLAND_BUBBLE_H_
