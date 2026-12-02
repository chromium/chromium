// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/wayland/test/test_xdg_session_manager.h"

#include <xdg-session-management-v1-server-protocol.h>

#include "ui/ozone/platform/wayland/test/server_object.h"

namespace wl {

namespace {

constexpr uint32_t kTestXdgSessionManagerVersion = 1;

void Record(wl_resource* resource, const std::string& request) {
  GetUserDataAs<TestXdgSessionManager>(resource)->requests().push_back(request);
}

void RenameToplevel(wl_client* client,
                    wl_resource* resource,
                    const char* name) {
  Record(resource, std::string("rename ") + name);
}

constexpr struct xdg_toplevel_session_v1_interface kToplevelSessionImpl = {
    .destroy = DestroyResource,
    .rename = RenameToplevel,
};

void CreateToplevelSession(wl_client* client,
                           wl_resource* resource,
                           uint32_t id,
                           const std::string& request) {
  Record(resource, request);
  wl_resource* toplevel_session =
      wl_resource_create(client, &xdg_toplevel_session_v1_interface,
                         wl_resource_get_version(resource), id);
  if (!toplevel_session) {
    wl_client_post_no_memory(client);
    return;
  }
  wl_resource_set_implementation(toplevel_session, &kToplevelSessionImpl,
                                 wl_resource_get_user_data(resource), nullptr);
}

void AddToplevel(wl_client* client,
                 wl_resource* resource,
                 uint32_t id,
                 wl_resource* toplevel,
                 const char* name) {
  CreateToplevelSession(client, resource, id,
                        std::string("add_toplevel ") + name);
}

void RestoreToplevel(wl_client* client,
                     wl_resource* resource,
                     uint32_t id,
                     wl_resource* toplevel,
                     const char* name) {
  CreateToplevelSession(client, resource, id,
                        std::string("restore_toplevel ") + name);
}

void RemoveToplevel(wl_client* client,
                    wl_resource* resource,
                    const char* name) {
  Record(resource, std::string("remove_toplevel ") + name);
}

constexpr struct xdg_session_v1_interface kSessionImpl = {
    .destroy = DestroyResource,
    .remove = DestroyResource,
    .add_toplevel = AddToplevel,
    .restore_toplevel = RestoreToplevel,
    .remove_toplevel = RemoveToplevel,
};

void GetSession(wl_client* client,
                wl_resource* resource,
                uint32_t id,
                uint32_t reason,
                const char* session_id) {
  wl_resource* session = wl_resource_create(
      client, &xdg_session_v1_interface, wl_resource_get_version(resource), id);
  if (!session) {
    wl_client_post_no_memory(client);
    return;
  }
  wl_resource_set_implementation(session, &kSessionImpl,
                                 wl_resource_get_user_data(resource), nullptr);
  if (session_id) {
    xdg_session_v1_send_restored(session);
  } else {
    xdg_session_v1_send_created(session, TestXdgSessionManager::kTestSessionId);
  }
}

constexpr struct xdg_session_manager_v1_interface kSessionManagerImpl = {
    .destroy = DestroyResource,
    .get_session = GetSession,
};

}  // namespace

TestXdgSessionManager::TestXdgSessionManager()
    : GlobalObject(&xdg_session_manager_v1_interface,
                   &kSessionManagerImpl,
                   kTestXdgSessionManagerVersion) {}

TestXdgSessionManager::~TestXdgSessionManager() = default;

}  // namespace wl
