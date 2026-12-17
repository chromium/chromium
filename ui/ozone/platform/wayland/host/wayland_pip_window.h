// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_OZONE_PLATFORM_WAYLAND_HOST_WAYLAND_PIP_WINDOW_H_
#define UI_OZONE_PLATFORM_WAYLAND_HOST_WAYLAND_PIP_WINDOW_H_

#include <cstdint>
#include <memory>
#include <string>

#include "base/memory/weak_ptr.h"
#include "ui/base/ui_base_types.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/ozone/platform/wayland/host/wayland_window.h"
#include "ui/ozone/platform/wayland/host/xdg_pip.h"
#include "ui/platform_window/wm/wm_move_resize_handler.h"

namespace ui {

class WaylandPipWindow : public WaylandWindow,
                         public XdgPip::Delegate,
                         public WmMoveResizeHandler {
 public:
  WaylandPipWindow(PlatformWindowDelegate* delegate,
                   WaylandConnection* connection);
  WaylandPipWindow(const WaylandPipWindow&) = delete;
  WaylandPipWindow& operator=(const WaylandPipWindow&) = delete;
  ~WaylandPipWindow() override;

  // WaylandWindow:
  bool OnInitialize(PlatformWindowInitProperties properties,
                    PlatformWindowDelegate::State* state) override;
  bool CanBeXdgPopupParent() const override;
  struct xdg_surface* GetXdgSurface() const override;
  void HandleSurfaceConfigure(uint32_t serial) override;
  bool IsSurfaceConfigured() override;
  void AckConfigure(uint32_t serial) override;
  void SetWindowGeometry(const PlatformWindowDelegate::State& state) override;
  gfx::Rect AdjustBoundsToConstraintsDIP(const gfx::Rect& bounds_dip,
                                         float ui_scale) override;
  base::WeakPtr<WaylandWindow> AsWeakPtr() override;
  bool SupportsBubbleActivation() const override;

  // XdgPip::Delegate:
  void OnPipConfigureBounds(const gfx::Size& bounds) override;
  void OnPipConfigureSize(const gfx::Size& suggested_size) override;

  // PlatformWindow:
  void Show(bool inactive) override;
  void Hide() override;
  bool IsVisible() const override;
  void SetWindowClass(const std::string& wm_class_name,
                      const std::string& wm_class_class,
                      const std::string& wayland_app_id) override;
  void SetZOrderLevel(ZOrderLevel order) override;
  ZOrderLevel GetZOrderLevel() const override;
  bool ShouldUpdateWindowShape() const override;
  bool CanSetDecorationInsets() const override;

  // WmMoveResizeHandler:
  void DispatchHostWindowDragMovement(
      int hittest,
      const gfx::Point& pointer_location_in_px) override;

 private:
  bool CreateXdgPip();

  std::unique_ptr<XdgPip> xdg_pip_;
  std::string app_id_;
  ZOrderLevel z_order_ = ZOrderLevel::kFloatingWindow;
  gfx::Size configure_bounds_;

  base::WeakPtrFactory<WaylandPipWindow> weak_ptr_factory_{this};
};

}  // namespace ui

#endif  // UI_OZONE_PLATFORM_WAYLAND_HOST_WAYLAND_PIP_WINDOW_H_
