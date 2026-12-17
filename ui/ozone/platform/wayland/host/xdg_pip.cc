// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/wayland/host/xdg_pip.h"

#include <xdg-shell-client-protocol.h>
#include <xx-pip-v1-client-protocol.h>

#include <algorithm>
#include <memory>
#include <optional>

#include "base/check.h"
#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/logging.h"
#include "ui/ozone/common/features.h"
#include "ui/ozone/platform/wayland/common/wayland_object.h"
#include "ui/ozone/platform/wayland/common/wayland_util.h"
#include "ui/ozone/platform/wayland/host/wayland_connection.h"
#include "ui/ozone/platform/wayland/host/wayland_seat.h"
#include "ui/ozone/platform/wayland/host/wayland_serial_tracker.h"
#include "ui/ozone/platform/wayland/host/wayland_window.h"
#include "ui/ozone/platform/wayland/host/xdg_surface.h"

namespace ui {

namespace {

constexpr uint32_t kMaxVersion = 1;

// wl::IdentifyDirection() returns xdg_toplevel resize edges.
static_assert(static_cast<int>(XX_PIP_V1_RESIZE_EDGE_NONE) ==
              static_cast<int>(XDG_TOPLEVEL_RESIZE_EDGE_NONE));
static_assert(static_cast<int>(XX_PIP_V1_RESIZE_EDGE_TOP) ==
              static_cast<int>(XDG_TOPLEVEL_RESIZE_EDGE_TOP));
static_assert(static_cast<int>(XX_PIP_V1_RESIZE_EDGE_BOTTOM) ==
              static_cast<int>(XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM));
static_assert(static_cast<int>(XX_PIP_V1_RESIZE_EDGE_LEFT) ==
              static_cast<int>(XDG_TOPLEVEL_RESIZE_EDGE_LEFT));
static_assert(static_cast<int>(XX_PIP_V1_RESIZE_EDGE_TOP_LEFT) ==
              static_cast<int>(XDG_TOPLEVEL_RESIZE_EDGE_TOP_LEFT));
static_assert(static_cast<int>(XX_PIP_V1_RESIZE_EDGE_BOTTOM_LEFT) ==
              static_cast<int>(XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_LEFT));
static_assert(static_cast<int>(XX_PIP_V1_RESIZE_EDGE_RIGHT) ==
              static_cast<int>(XDG_TOPLEVEL_RESIZE_EDGE_RIGHT));
static_assert(static_cast<int>(XX_PIP_V1_RESIZE_EDGE_TOP_RIGHT) ==
              static_cast<int>(XDG_TOPLEVEL_RESIZE_EDGE_TOP_RIGHT));
static_assert(static_cast<int>(XX_PIP_V1_RESIZE_EDGE_BOTTOM_RIGHT) ==
              static_cast<int>(XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_RIGHT));

std::optional<wl::Serial> GetSerialForMoveResize(
    WaylandConnection* connection) {
  if (!connection->seat()) {
    return std::nullopt;
  }
  return connection->serial_tracker().GetSerial({wl::SerialType::kTouchPress,
                                                 wl::SerialType::kMousePress,
                                                 wl::SerialType::kKeyPress});
}

}  // namespace

XdgPip::XdgPip(std::unique_ptr<XdgSurface> xdg_surface, Delegate* delegate)
    : xdg_surface_(std::move(xdg_surface)), delegate_(delegate) {
  CHECK(xdg_surface_);
  CHECK(delegate_);
}

XdgPip::~XdgPip() = default;

bool XdgPip::Initialize() {
  if (!connection()->pip_shell()) {
    return false;
  }

  pip_.reset(xx_pip_shell_v1_get_pip(connection()->pip_shell(), xdg_surface()));
  if (!pip_) {
    LOG(ERROR) << "Failed to create xx_pip_v1";
    return false;
  }
  connection()->window_manager()->NotifyWindowRoleAssigned(window());

  static constexpr xx_pip_v1_listener kXdgPipListener = {
      .closed = &OnPipClose,
      .configure_bounds = &OnPipConfigureBounds,
      .configure_size = &OnPipConfigureSize,
  };
  xx_pip_v1_add_listener(pip_.get(), &kXdgPipListener, this);

  return true;
}

void XdgPip::SetAppId(const std::string& app_id) {
  DCHECK(pip_);
  xx_pip_v1_set_app_id(pip_.get(), app_id.c_str());
}

void XdgPip::SetWindowGeometry(const gfx::Rect& bounds) {
  xdg_surface_->SetWindowGeometry(bounds);
}

void XdgPip::AckConfigure(uint32_t serial) {
  xdg_surface_->AckConfigure(serial);
}

bool XdgPip::IsConfigured() {
  return xdg_surface_->IsConfigured();
}

void XdgPip::Move() {
  DCHECK(pip_);
  auto serial = GetSerialForMoveResize(connection());
  if (!serial) {
    DLOG(WARNING) << "Failed to trigger pip surface move. No serial found.";
    return;
  }
  xx_pip_v1_move(pip_.get(), connection()->seat()->wl_object(), serial->value);
}

void XdgPip::Resize(uint32_t hittest) {
  DCHECK(pip_);
  auto serial = GetSerialForMoveResize(connection());
  if (!serial) {
    DLOG(WARNING) << "Failed to trigger pip surface resize. No serial found.";
    return;
  }
  xx_pip_v1_resize(pip_.get(), connection()->seat()->wl_object(), serial->value,
                   wl::IdentifyDirection(hittest));
}

// static
void XdgPip::OnPipConfigureSize(void* data,
                                xx_pip_v1* pip,
                                int32_t width,
                                int32_t height) {
  auto* self = static_cast<XdgPip*>(data);
  DCHECK(self);
  self->delegate_->OnPipConfigureSize(gfx::Size(width, height));
}

// static
void XdgPip::OnPipClose(void* data, xx_pip_v1* pip) {
  auto* self = static_cast<XdgPip*>(data);
  DCHECK(self);
  self->window()->OnCloseRequest();
}

// static
void XdgPip::OnPipConfigureBounds(void* data,
                                  xx_pip_v1* pip,
                                  int32_t width,
                                  int32_t height) {
  auto* self = static_cast<XdgPip*>(data);
  DCHECK(self);
  self->delegate_->OnPipConfigureBounds(gfx::Size(width, height));
}

// static
void XdgPipShell::Instantiate(WaylandConnection* connection,
                              wl_registry* registry,
                              uint32_t name,
                              const std::string& interface,
                              uint32_t version) {
  if (!base::FeatureList::IsEnabled(kWaylandXxPip)) {
    return;
  }

  CHECK_EQ(interface, kInterfaceName) << "Expected \"" << kInterfaceName
                                      << "\" but got \"" << interface << "\"";

  if (connection->pip_shell_) {
    return;
  }

  auto instance = wl::Bind<::xx_pip_shell_v1>(registry, name,
                                              std::min(version, kMaxVersion));
  if (!instance) {
    LOG(ERROR) << "Failed to bind " << kInterfaceName;
    return;
  }

  connection->pip_shell_ = std::move(instance);
}

}  // namespace ui
