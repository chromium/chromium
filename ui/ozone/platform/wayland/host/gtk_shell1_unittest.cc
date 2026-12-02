// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/wayland/host/gtk_shell1.h"

#include "ui/ozone/platform/wayland/host/wayland_connection.h"
#include "ui/ozone/platform/wayland/test/test_gtk_shell1.h"
#include "ui/ozone/platform/wayland/test/test_wayland_server_thread.h"
#include "ui/ozone/platform/wayland/test/wayland_test.h"

namespace ui {

namespace {

constexpr char kBusName[] = ":1.42";
constexpr char kObjectPath[] = "/org/chromium/Application";

class GtkShell1Test : public WaylandTestSimple {
 public:
  GtkShell1Test() : WaylandTestSimple({.supports_gtk_shell = true}) {}
};

TEST_F(GtkShell1Test, SetsDbusPropertiesOnEachShow) {
  ASSERT_TRUE(connection_->gtk_shell1());
  window_->SetGtkApplicationDBusProperties(kBusName, kObjectPath);
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    auto* shell = server->gtk_shell1();
    EXPECT_EQ(1, shell->get_gtk_surface_count());
    EXPECT_EQ(1, shell->set_dbus_properties_count());
    EXPECT_EQ(kBusName, shell->unique_bus_name());
    EXPECT_EQ(kObjectPath, shell->application_object_path());
  });

  // A new xdg_toplevel is a new window for the compositor, so the properties
  // are sent again, on the same gtk_surface1.
  window_->Hide();
  window_->Show(false);
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    auto* shell = server->gtk_shell1();
    EXPECT_EQ(1, shell->get_gtk_surface_count());
    EXPECT_EQ(2, shell->set_dbus_properties_count());
    EXPECT_EQ(kBusName, shell->unique_bus_name());
    EXPECT_EQ(kObjectPath, shell->application_object_path());
  });
}

TEST_F(GtkShell1Test, ClearsDbusProperties) {
  ASSERT_TRUE(connection_->gtk_shell1());
  window_->SetGtkApplicationDBusProperties(kBusName, kObjectPath);
  window_->SetGtkApplicationDBusProperties(std::string(), std::string());
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    auto* shell = server->gtk_shell1();
    EXPECT_EQ(1, shell->get_gtk_surface_count());
    EXPECT_EQ(2, shell->set_dbus_properties_count());
    EXPECT_EQ("", shell->unique_bus_name());
    EXPECT_EQ("", shell->application_object_path());
  });
}

TEST_F(GtkShell1Test, NoGtkSurfaceWithoutProperties) {
  ASSERT_TRUE(connection_->gtk_shell1());
  window_->Hide();
  window_->Show(false);
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    EXPECT_EQ(0, server->gtk_shell1()->get_gtk_surface_count());
  });
}

using GtkShell1UnsupportedTest = WaylandTestSimple;

TEST_F(GtkShell1UnsupportedTest, IgnoresPropertiesWithoutGtkShell) {
  EXPECT_FALSE(connection_->gtk_shell1());
  window_->SetGtkApplicationDBusProperties(kBusName, kObjectPath);
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    EXPECT_EQ(0, server->gtk_shell1()->get_gtk_surface_count());
  });
}

}  // namespace

}  // namespace ui
