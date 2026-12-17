// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/wayland/host/wayland_pip_window.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "base/logging.h"
#include "base/numerics/safe_conversions.h"
#include "ui/base/hit_test.h"
#include "ui/events/base_event_utils.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/ozone/platform/wayland/host/wayland_connection.h"
#include "ui/ozone/platform/wayland/host/wayland_event_source.h"
#include "ui/ozone/platform/wayland/host/xdg_pip.h"
#include "ui/ozone/platform/wayland/host/xdg_surface.h"
#include "ui/platform_window/platform_window_delegate.h"

namespace ui {

WaylandPipWindow::WaylandPipWindow(PlatformWindowDelegate* delegate,
                                   WaylandConnection* connection)
    : WaylandWindow(delegate, connection) {
  SetWmMoveResizeHandler(this, static_cast<WmMoveResizeHandler*>(this));
}

WaylandPipWindow::~WaylandPipWindow() {
  set_shutting_down();
  // Child popups must be unmapped before `xdg_pip_` is destroyed.
  HideChildPopups();
}

bool WaylandPipWindow::OnInitialize(PlatformWindowInitProperties properties,
                                    PlatformWindowDelegate::State* state) {
  state->window_state = PlatformWindowState::kNormal;
  app_id_ = properties.wayland_app_id;
  z_order_ = properties.z_order;
  return true;
}

bool WaylandPipWindow::CanBeXdgPopupParent() const {
  return true;
}

struct xdg_surface* WaylandPipWindow::GetXdgSurface() const {
  return xdg_pip_ ? xdg_pip_->xdg_surface() : nullptr;
}

bool WaylandPipWindow::SupportsBubbleActivation() const {
  return true;
}

void WaylandPipWindow::HandleSurfaceConfigure(uint32_t serial) {
  ProcessPendingConfigureState(serial);
}

bool WaylandPipWindow::IsSurfaceConfigured() {
  return xdg_pip_ ? xdg_pip_->IsConfigured() : false;
}

void WaylandPipWindow::AckConfigure(uint32_t serial) {
  if (xdg_pip_) {
    xdg_pip_->AckConfigure(serial);
  }
}

void WaylandPipWindow::SetWindowGeometry(
    const PlatformWindowDelegate::State& state) {
  if (!xdg_pip_) {
    return;
  }
  xdg_pip_->SetWindowGeometry(gfx::Rect(
      GetWindowGeometryOriginInWaylandDIP(state), state.geometry_size_dip));
}

gfx::Rect WaylandPipWindow::AdjustBoundsToConstraintsDIP(
    const gfx::Rect& bounds_dip,
    float ui_scale) {
  gfx::Rect adjusted_bounds_dip =
      WaylandWindow::AdjustBoundsToConstraintsDIP(bounds_dip, ui_scale);
  if (configure_bounds_.width() > 0) {
    const int max_width =
        base::ClampFloor<int>(configure_bounds_.width() / ui_scale);
    if (max_width > 0 && adjusted_bounds_dip.width() > max_width) {
      adjusted_bounds_dip.set_width(max_width);
    }
  }
  if (configure_bounds_.height() > 0) {
    const int max_height =
        base::ClampFloor<int>(configure_bounds_.height() / ui_scale);
    if (max_height > 0 && adjusted_bounds_dip.height() > max_height) {
      adjusted_bounds_dip.set_height(max_height);
    }
  }
  return adjusted_bounds_dip;
}

base::WeakPtr<WaylandWindow> WaylandPipWindow::AsWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

void WaylandPipWindow::OnPipConfigureBounds(const gfx::Size& bounds) {
  configure_bounds_ = bounds;
}

void WaylandPipWindow::OnPipConfigureSize(const gfx::Size& size) {
  // 0x0 means the client picks the size, so keep the latest requested one.
  if (size.width() > 0 && size.height() > 0) {
    // The configured size is the exact window geometry size in Wayland DIP.
    pending_configure_state_.geometry_size_dip = size;
    pending_configure_state_.bounds_dip = gfx::Rect(GeometrySizeToBoundsSizeDIP(
        size, PlatformWindowState::kNormal, applied_state().ui_scale));
  }
  // RequestState() clamps the bounds to AdjustBoundsToConstraintsDIP() and
  // computes the pixel size.
}

void WaylandPipWindow::DispatchHostWindowDragMovement(
    int hittest,
    const gfx::Point& pointer_location_in_px) {
  DCHECK(xdg_pip_);
  if (!xdg_pip_) {
    return;
  }
  VLOG(1) << __func__ << " location=" << pointer_location_in_px.ToString()
          << " hittest=" << hittest;
  if (hittest == HTCAPTION) {
    xdg_pip_->Move();
  } else {
    xdg_pip_->Resize(hittest);
  }
  connection()->Flush();

  // `event_source` is owned by the connection, so it outlives this window even
  // if dispatching the events below destroys it.
  auto* event_source = connection()->event_source();
  event_source->ReleasePressedPointerButtons(this, EventTimeForNow());
  event_source->CancelActiveTouches(EventTimeForNow());
}

bool WaylandPipWindow::CreateXdgPip() {
  if (auto xdg_surface = std::make_unique<XdgSurface>(this, connection())) {
    if (xdg_surface->Initialize()) {
      auto xdg_pip = std::make_unique<XdgPip>(std::move(xdg_surface), this);
      if (xdg_pip && xdg_pip->Initialize()) {
        xdg_pip_ = std::move(xdg_pip);
      }
    }
  }
  if (!xdg_pip_) {
    LOG(ERROR) << "Failed to create an XdgPip.";
    return false;
  }

  xdg_pip_->SetAppId(app_id_);
  UpdateWindowMask();
  root_surface()->Commit(/*flush=*/true);
  return true;
}

void WaylandPipWindow::Show(bool inactive) {
  if (xdg_pip_) {
    return;
  }

  if (!CreateXdgPip()) {
    Close();
    return;
  }

  UpdateWindowScale(false);
  WaylandWindow::Show(inactive);
}

void WaylandPipWindow::Hide() {
  if (!xdg_pip_ || hiding_children()) {
    return;
  }

  auto weak_this = AsWeakPtr();
  if (!HideChildWindows()) {
    return;
  }

  xdg_pip_.reset();
  configure_bounds_ = gfx::Size();

  WaylandWindow::Hide();
  if (!weak_this) {
    return;
  }
  ClearInFlightRequestsSerial();
  connection()->Flush();
}

bool WaylandPipWindow::IsVisible() const {
  return xdg_pip_ && !hiding_children();
}

void WaylandPipWindow::SetWindowClass(const std::string& wm_class_name,
                                      const std::string& wm_class_class,
                                      const std::string& wayland_app_id) {
  if (app_id_ == wayland_app_id) {
    return;
  }

  app_id_ = wayland_app_id;
  if (xdg_pip_) {
    xdg_pip_->SetAppId(app_id_);
    connection()->Flush();
  }
}

void WaylandPipWindow::SetZOrderLevel(ZOrderLevel order) {
  z_order_ = order;
}

ZOrderLevel WaylandPipWindow::GetZOrderLevel() const {
  return z_order_;
}

bool WaylandPipWindow::ShouldUpdateWindowShape() const {
  return true;
}

bool WaylandPipWindow::CanSetDecorationInsets() const {
  return connection()->SupportsSetWindowGeometry();
}

}  // namespace ui
