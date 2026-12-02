// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/wayland/host/xdg_session.h"

#include <memory>
#include <string>
#include <vector>

#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/ozone/platform/wayland/host/wayland_connection.h"
#include "ui/ozone/platform/wayland/host/wayland_window.h"
#include "ui/ozone/platform/wayland/host/xdg_session_manager.h"
#include "ui/ozone/platform/wayland/test/mock_wayland_platform_window_delegate.h"
#include "ui/ozone/platform/wayland/test/test_wayland_server_thread.h"
#include "ui/ozone/platform/wayland/test/test_xdg_session_manager.h"
#include "ui/ozone/platform/wayland/test/wayland_test.h"
#include "ui/ozone/public/platform_session_manager.h"
#include "ui/platform_window/platform_window_init_properties.h"

using ::testing::ElementsAre;

namespace ui {

class XdgSessionTest : public WaylandTestSimple {
 public:
  XdgSessionTest()
      : WaylandTestSimple({.supports_xdg_session_management = true}) {}

 protected:
  // Maps a toplevel restored from `restore_id` that is saved as `window_id`,
  // and returns the toplevel session requests the server received.
  std::vector<std::string> RestoreToplevel(int32_t restore_id,
                                           int32_t window_id) {
    auto session_id = connection_->session_manager()->RestoreSession(
        wl::TestXdgSessionManager::kTestSessionId,
        PlatformSessionManager::RestoreReason::kLaunch);
    CHECK(session_id.has_value());

    PlatformWindowInitProperties properties;
    properties.bounds = gfx::Rect(0, 0, 800, 600);
    properties.type = PlatformWindowType::kWindow;
    properties.session_id = session_id.value();
    properties.session_window_new_id = window_id;
    properties.session_window_restore_id = restore_id;
    MockWaylandPlatformWindowDelegate delegate(connection_.get());
    auto window =
        delegate.CreateWaylandWindow(connection_.get(), std::move(properties));
    window->Show(/*inactive=*/false);
    ActivateSurface(window->root_surface()->get_surface_id());
    SyncDisplay();

    std::vector<std::string> requests;
    PostToServerAndWait([&requests](wl::TestWaylandServerThread* server) {
      requests = server->xdg_session_manager()->requests();
    });
    return requests;
  }
};

// Tests that a restored toplevel is removed and added again with its new id.
TEST_F(XdgSessionTest, ReaddsRestoredToplevel) {
  EXPECT_THAT(
      RestoreToplevel(/*restore_id=*/1, /*window_id=*/2),
      ElementsAre("restore_toplevel 1", "remove_toplevel 1", "add_toplevel 2"));
}

// Tests that removing a hidden toplevel still removes it from the session.
TEST_F(XdgSessionTest, RemovesHiddenToplevel) {
  auto* session_manager = connection_->session_manager();
  auto session_id = session_manager->CreateSession();
  ASSERT_TRUE(session_id.has_value());

  PlatformWindowInitProperties properties;
  properties.bounds = gfx::Rect(0, 0, 800, 600);
  properties.type = PlatformWindowType::kWindow;
  properties.session_id = session_id.value();
  properties.session_window_new_id = 1;
  MockWaylandPlatformWindowDelegate delegate(connection_.get());
  auto window =
      delegate.CreateWaylandWindow(connection_.get(), std::move(properties));
  window->Show(/*inactive=*/false);
  ActivateSurface(window->root_surface()->get_surface_id());
  SyncDisplay();
  window->Hide();
  session_manager->RemoveWindow(session_id.value(), 1);
  SyncDisplay();

  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    EXPECT_THAT(server->xdg_session_manager()->requests(),
                ElementsAre("add_toplevel 1", "remove_toplevel 1"));
  });
}

}  // namespace ui
