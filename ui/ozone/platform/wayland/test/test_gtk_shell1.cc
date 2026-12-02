// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/wayland/test/test_gtk_shell1.h"

#include <gtk-shell-server-protocol.h>

#include "ui/ozone/platform/wayland/test/server_object.h"

namespace wl {

namespace {

constexpr uint32_t kTestGtkShell1Version = 4;

void SetDbusProperties(wl_client* client,
                       wl_resource* resource,
                       const char* application_id,
                       const char* app_menu_path,
                       const char* menubar_path,
                       const char* window_object_path,
                       const char* application_object_path,
                       const char* unique_bus_name) {
  GetUserDataAs<TestGtkShell1>(resource)->OnSetDbusProperties(
      application_object_path, unique_bus_name);
}

void SetModal(wl_client* client, wl_resource* resource) {}

void UnsetModal(wl_client* client, wl_resource* resource) {}

void Present(wl_client* client, wl_resource* resource, uint32_t time) {}

void RequestFocus(wl_client* client,
                  wl_resource* resource,
                  const char* startup_id) {}

void TitlebarGesture(wl_client* client,
                     wl_resource* resource,
                     uint32_t serial,
                     wl_resource* seat,
                     uint32_t gesture) {}

void SetA11yProperties(wl_client* client,
                       wl_resource* resource,
                       const char* a11y_name,
                       const char* a11y_object_path) {}

constexpr struct gtk_surface1_interface kGtkSurface1Impl = {
    .set_dbus_properties = SetDbusProperties,
    .set_modal = SetModal,
    .unset_modal = UnsetModal,
    .present = Present,
    .request_focus = RequestFocus,
    .release = DestroyResource,
    .titlebar_gesture = TitlebarGesture,
    .set_a11y_properties = SetA11yProperties,
};

void GetGtkSurface(wl_client* client,
                   wl_resource* resource,
                   uint32_t id,
                   wl_resource* surface) {
  auto* shell = GetUserDataAs<TestGtkShell1>(resource);
  wl_resource* gtk_surface = wl_resource_create(
      client, &gtk_surface1_interface, wl_resource_get_version(resource), id);
  if (!gtk_surface) {
    wl_client_post_no_memory(client);
    return;
  }
  wl_resource_set_implementation(gtk_surface, &kGtkSurface1Impl, shell,
                                 nullptr);
  shell->OnGetGtkSurface();
}

void SetStartupId(wl_client* client,
                  wl_resource* resource,
                  const char* startup_id) {}

void SystemBell(wl_client* client,
                wl_resource* resource,
                wl_resource* surface) {}

void NotifyLaunch(wl_client* client,
                  wl_resource* resource,
                  const char* startup_id) {}

constexpr struct gtk_shell1_interface kGtkShell1Impl = {
    .get_gtk_surface = GetGtkSurface,
    .set_startup_id = SetStartupId,
    .system_bell = SystemBell,
    .notify_launch = NotifyLaunch,
};

}  // namespace

TestGtkShell1::TestGtkShell1()
    : GlobalObject(&gtk_shell1_interface,
                   &kGtkShell1Impl,
                   kTestGtkShell1Version) {}

TestGtkShell1::~TestGtkShell1() = default;

void TestGtkShell1::OnSetDbusProperties(const char* application_object_path,
                                        const char* unique_bus_name) {
  ++set_dbus_properties_count_;
  application_object_path_ =
      application_object_path ? application_object_path : "";
  unique_bus_name_ = unique_bus_name ? unique_bus_name : "";
}

}  // namespace wl
