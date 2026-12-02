// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_OZONE_PLATFORM_WAYLAND_HOST_GTK_SHELL1_H_
#define UI_OZONE_PLATFORM_WAYLAND_HOST_GTK_SHELL1_H_

#include <memory>
#include <string>

#include "ui/ozone/platform/wayland/common/wayland_object.h"

namespace ui {

// Wraps gtk_surface1, which associates GNOME-specific properties with a
// toplevel surface.
class GtkSurface1 {
 public:
  explicit GtkSurface1(gtk_surface1* surface1);
  GtkSurface1(const GtkSurface1&) = delete;
  GtkSurface1& operator=(const GtkSurface1&) = delete;
  ~GtkSurface1();

  // Advertises the D-Bus connection and the object path at which the
  // application exports org.gtk.Actions. GNOME Shell uses them to find the
  // application's actions, e.g. "quit". Empty strings clear them.
  void SetDbusProperties(const std::string& unique_bus_name,
                         const std::string& application_object_path);

 private:
  wl::Object<gtk_surface1> surface1_;
};

// Wraps the gtk_shell1 global, which is exposed by Mutter (GNOME).
class GtkShell1 : public wl::GlobalObjectRegistrar<GtkShell1> {
 public:
  static constexpr char kInterfaceName[] = "gtk_shell1";

  static void Instantiate(WaylandConnection* connection,
                          wl_registry* registry,
                          uint32_t name,
                          const std::string& interface,
                          uint32_t version);

  explicit GtkShell1(gtk_shell1* shell1);
  GtkShell1(const GtkShell1&) = delete;
  GtkShell1& operator=(const GtkShell1&) = delete;
  ~GtkShell1();

  // Only one gtk_surface1 may be requested per wl_surface.
  std::unique_ptr<GtkSurface1> GetGtkSurface1(wl_surface* surface);

 private:
  wl::Object<gtk_shell1> shell1_;
};

}  // namespace ui

#endif  // UI_OZONE_PLATFORM_WAYLAND_HOST_GTK_SHELL1_H_
