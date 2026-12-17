// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_OZONE_PLATFORM_WAYLAND_HOST_XDG_PIP_H_
#define UI_OZONE_PLATFORM_WAYLAND_HOST_XDG_PIP_H_

#include <xdg-shell-client-protocol.h>

#include <cstdint>
#include <memory>
#include <string>

#include "base/memory/raw_ptr.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/ozone/platform/wayland/common/wayland_object.h"
#include "ui/ozone/platform/wayland/host/xdg_surface.h"

namespace ui {

class WaylandConnection;
class WaylandWindow;

class XdgPip {
 public:
  class Delegate {
   public:
    virtual void OnPipConfigureBounds(const gfx::Size& bounds) = 0;
    virtual void OnPipConfigureSize(const gfx::Size& size) = 0;

   protected:
    virtual ~Delegate() = default;
  };

  XdgPip(std::unique_ptr<XdgSurface> xdg_surface, Delegate* delegate);
  XdgPip(const XdgPip&) = delete;
  XdgPip& operator=(const XdgPip&) = delete;
  ~XdgPip();

  bool Initialize();
  void AckConfigure(uint32_t serial);
  bool IsConfigured();
  void SetWindowGeometry(const gfx::Rect& bounds);
  void SetAppId(const std::string& app_id);
  void Move();
  void Resize(uint32_t hittest);

  struct xdg_surface* xdg_surface() const { return xdg_surface_->wl_object(); }
  struct xx_pip_v1* wl_object() const { return pip_.get(); }

 private:
  // xx_pip_v1_listener callbacks:
  static void OnPipClose(void* data, xx_pip_v1* pip);
  static void OnPipConfigureBounds(void* data,
                                   xx_pip_v1* pip,
                                   int32_t width,
                                   int32_t height);
  static void OnPipConfigureSize(void* data,
                                 xx_pip_v1* pip,
                                 int32_t width,
                                 int32_t height);

  WaylandConnection* connection() const { return xdg_surface_->connection_; }
  WaylandWindow* window() const { return xdg_surface_->wayland_window_; }

  // Ground surface for this pip wrapper.
  const std::unique_ptr<XdgSurface> xdg_surface_;

  wl::Object<xx_pip_v1> pip_;
  const raw_ptr<Delegate> delegate_;
};

class XdgPipShell : public wl::GlobalObjectRegistrar<XdgPipShell> {
 public:
  static constexpr const char kInterfaceName[] = "xx_pip_shell_v1";

  static void Instantiate(WaylandConnection* connection,
                          wl_registry* registry,
                          uint32_t name,
                          const std::string& interface,
                          uint32_t version);

  XdgPipShell() = delete;
};

}  // namespace ui

#endif  // UI_OZONE_PLATFORM_WAYLAND_HOST_XDG_PIP_H_
