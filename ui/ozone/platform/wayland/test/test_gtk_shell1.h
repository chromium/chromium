// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_OZONE_PLATFORM_WAYLAND_TEST_TEST_GTK_SHELL1_H_
#define UI_OZONE_PLATFORM_WAYLAND_TEST_TEST_GTK_SHELL1_H_

#include <string>

#include "ui/ozone/platform/wayland/test/global_object.h"

namespace wl {

// Manages the gtk_shell1 global, which is exported by Mutter.
class TestGtkShell1 : public GlobalObject {
 public:
  TestGtkShell1();
  TestGtkShell1(const TestGtkShell1&) = delete;
  TestGtkShell1& operator=(const TestGtkShell1&) = delete;
  ~TestGtkShell1() override;

  // The number of gtk_shell1.get_gtk_surface requests.
  int get_gtk_surface_count() const { return get_gtk_surface_count_; }
  // The number of gtk_surface1.set_dbus_properties requests, and the
  // arguments of the last one.
  int set_dbus_properties_count() const { return set_dbus_properties_count_; }
  const std::string& unique_bus_name() const { return unique_bus_name_; }
  const std::string& application_object_path() const {
    return application_object_path_;
  }

  void OnGetGtkSurface() { ++get_gtk_surface_count_; }
  void OnSetDbusProperties(const char* application_object_path,
                           const char* unique_bus_name);

 private:
  int get_gtk_surface_count_ = 0;
  int set_dbus_properties_count_ = 0;
  std::string unique_bus_name_;
  std::string application_object_path_;
};

}  // namespace wl

#endif  // UI_OZONE_PLATFORM_WAYLAND_TEST_TEST_GTK_SHELL1_H_
