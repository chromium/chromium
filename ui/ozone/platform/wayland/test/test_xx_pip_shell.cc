// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/wayland/test/test_xx_pip_shell.h"

#include <xx-pip-v1-server-protocol.h>

#include "base/functional/bind.h"
#include "ui/ozone/platform/wayland/test/mock_xdg_surface.h"

namespace wl {

namespace {

constexpr uint32_t kTestXxPipShellVersion = 1;

void SetAppId(wl_client* client, wl_resource* resource, const char* app_id) {
  GetUserDataAs<TestXxPip>(resource)->set_app_id(app_id);
}

void SetOrigin(wl_client* client, wl_resource* resource, wl_resource* origin) {}

void SetOriginRect(wl_client* client,
                   wl_resource* resource,
                   int32_t x,
                   int32_t y,
                   uint32_t width,
                   uint32_t height) {}

void Move(wl_client* client,
          wl_resource* resource,
          wl_resource* seat,
          uint32_t serial) {}

void Resize(wl_client* client,
            wl_resource* resource,
            wl_resource* seat,
            uint32_t serial,
            uint32_t edges) {}

constexpr struct xx_pip_v1_interface kTestXxPipImpl = {
    .destroy = DestroyResource,
    .set_app_id = SetAppId,
    .set_origin = SetOrigin,
    .set_origin_rect = SetOriginRect,
    .move = Move,
    .resize = Resize,
};

void GetPip(wl_client* client,
            wl_resource* resource,
            uint32_t id,
            wl_resource* xdg_surface) {
  auto* mock_xdg_surface = GetUserDataAs<MockXdgSurface>(xdg_surface);
  wl_resource* pip = CreateResourceWithImpl<TestXxPip>(
      client, &xx_pip_v1_interface, wl_resource_get_version(resource),
      &kTestXxPipImpl, id,
      base::BindOnce(&MockXdgSurface::set_xx_pip,
                     mock_xdg_surface->GetWeakPtr(), nullptr));
  if (!pip) {
    return;
  }
  mock_xdg_surface->set_xx_pip(GetUserDataAs<TestXxPip>(pip));
}

constexpr struct xx_pip_shell_v1_interface kTestXxPipShellImpl = {
    .destroy = DestroyResource,
    .get_pip = GetPip,
};

}  // namespace

TestXxPipShell::TestXxPipShell()
    : GlobalObject(&xx_pip_shell_v1_interface,
                   &kTestXxPipShellImpl,
                   kTestXxPipShellVersion) {}

TestXxPipShell::~TestXxPipShell() = default;

TestXxPip::TestXxPip(wl_resource* resource) : ServerObject(resource) {}

TestXxPip::~TestXxPip() = default;

}  // namespace wl
