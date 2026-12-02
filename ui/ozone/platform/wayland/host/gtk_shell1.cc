// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/wayland/host/gtk_shell1.h"

#include <gtk-shell-client-protocol.h>

#include <algorithm>

#include "base/logging.h"
#include "ui/ozone/platform/wayland/host/wayland_connection.h"

namespace ui {

namespace {
// gtk_surface1.set_dbus_properties is available since version 1, and
// gtk_surface1.release since version 4. No events are handled, so binding a
// newer version gains nothing.
constexpr uint32_t kMinVersion = 1;
constexpr uint32_t kMaxVersion = 4;
}  // namespace

GtkSurface1::GtkSurface1(gtk_surface1* surface1) : surface1_(surface1) {}

GtkSurface1::~GtkSurface1() = default;

void GtkSurface1::SetDbusProperties(
    const std::string& unique_bus_name,
    const std::string& application_object_path) {
  gtk_surface1_set_dbus_properties(
      surface1_.get(), /*application_id=*/nullptr, /*app_menu_path=*/nullptr,
      /*menubar_path=*/nullptr, /*window_object_path=*/nullptr,
      application_object_path.empty() ? nullptr
                                      : application_object_path.c_str(),
      unique_bus_name.empty() ? nullptr : unique_bus_name.c_str());
}

// static
void GtkShell1::Instantiate(WaylandConnection* connection,
                            wl_registry* registry,
                            uint32_t name,
                            const std::string& interface,
                            uint32_t version) {
  CHECK_EQ(interface, kInterfaceName) << "Expected \"" << kInterfaceName
                                      << "\" but got \"" << interface << "\"";

  if (connection->gtk_shell1_ ||
      !wl::CanBind(interface, version, kMinVersion, kMaxVersion)) {
    return;
  }

  auto shell1 =
      wl::Bind<gtk_shell1>(registry, name, std::min(version, kMaxVersion));
  if (!shell1) {
    LOG(ERROR) << "Failed to bind gtk_shell1";
    return;
  }
  connection->gtk_shell1_ = std::make_unique<GtkShell1>(shell1.release());
}

GtkShell1::GtkShell1(gtk_shell1* shell1) : shell1_(shell1) {}

GtkShell1::~GtkShell1() = default;

std::unique_ptr<GtkSurface1> GtkShell1::GetGtkSurface1(wl_surface* surface) {
  return std::make_unique<GtkSurface1>(
      gtk_shell1_get_gtk_surface(shell1_.get(), surface));
}

}  // namespace ui
