// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/wayland/host/xdg_session.h"

#include <xdg-session-management-v1-server-protocol.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/run_loop.h"
#include "base/test/bind.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/ozone/platform/wayland/host/wayland_connection.h"
#include "ui/ozone/platform/wayland/host/wayland_window.h"
#include "ui/ozone/platform/wayland/host/xdg_session_manager.h"
#include "ui/ozone/platform/wayland/test/mock_surface.h"
#include "ui/ozone/platform/wayland/test/mock_wayland_platform_window_delegate.h"
#include "ui/ozone/platform/wayland/test/mock_xdg_surface.h"
#include "ui/ozone/platform/wayland/test/scoped_wl_array.h"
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

// Tests that further xdg_toplevel.configure events before the first
// ack_configure don't remove or add the toplevel again.
TEST_F(XdgSessionTest, UpdatesSessionOncePerToplevel) {
  auto session_id = connection_->session_manager()->RestoreSession(
      wl::TestXdgSessionManager::kTestSessionId,
      PlatformSessionManager::RestoreReason::kLaunch);
  ASSERT_TRUE(session_id.has_value());

  PlatformWindowInitProperties properties;
  properties.bounds = gfx::Rect(0, 0, 800, 600);
  properties.type = PlatformWindowType::kWindow;
  properties.session_id = session_id.value();
  properties.session_window_new_id = 2;
  properties.session_window_restore_id = 1;
  MockWaylandPlatformWindowDelegate delegate(connection_.get());
  auto window =
      delegate.CreateWaylandWindow(connection_.get(), std::move(properties));
  window->Show(/*inactive=*/false);
  const uint32_t surface_id = window->root_surface()->get_surface_id();
  PostToServerAndWait([surface_id](wl::TestWaylandServerThread* server) {
    auto* toplevel = server->GetObject<wl::MockSurface>(surface_id)
                         ->xdg_surface()
                         ->xdg_toplevel();
    wl::ScopedWlArray states({});
    xdg_toplevel_send_configure(toplevel->resource(), 0, 0, states.get());
  });
  ActivateSurface(surface_id);
  SyncDisplay();

  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    EXPECT_THAT(server->xdg_session_manager()->requests(),
                ElementsAre("restore_toplevel 1", "remove_toplevel 1",
                            "add_toplevel 2"));
  });
}

// Tests that a hidden window shown again doesn't restore, remove or add its
// toplevel again while its name is still in use in the session.
TEST_F(XdgSessionTest, DoesNotReuseNameInUse) {
  auto session_id = connection_->session_manager()->RestoreSession(
      wl::TestXdgSessionManager::kTestSessionId,
      PlatformSessionManager::RestoreReason::kLaunch);
  ASSERT_TRUE(session_id.has_value());

  PlatformWindowInitProperties properties;
  properties.bounds = gfx::Rect(0, 0, 800, 600);
  properties.type = PlatformWindowType::kWindow;
  properties.session_id = session_id.value();
  properties.session_window_new_id = 2;
  properties.session_window_restore_id = 1;
  MockWaylandPlatformWindowDelegate delegate(connection_.get());
  auto window =
      delegate.CreateWaylandWindow(connection_.get(), std::move(properties));
  window->Show(/*inactive=*/false);
  ActivateSurface(window->root_surface()->get_surface_id());
  SyncDisplay();
  window->Hide();
  SyncDisplay();

  window->Show(/*inactive=*/false);
  ActivateSurface(window->root_surface()->get_surface_id());
  SyncDisplay();

  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    EXPECT_THAT(server->xdg_session_manager()->requests(),
                ElementsAre("restore_toplevel 1", "remove_toplevel 1",
                            "add_toplevel 2"));
  });
}

// Tests that RestoreSession keeps the restored session for restore_toplevel,
// adds new windows to a fresh session, ignores RemoveWindow for IDs not added
// to the fresh session, and removes the old session on shutdown.
TEST_F(XdgSessionTest, RestoresFromOldSessionAddsToFreshSession) {
  auto* session_manager = connection_->session_manager();
  auto session_id = session_manager->RestoreSession(
      "old-session", PlatformSessionManager::RestoreReason::kLaunch);
  ASSERT_TRUE(session_id.has_value());
  EXPECT_EQ(session_id.value(), wl::TestXdgSessionManager::kTestSessionId);

  // Calling RestoreSession with the old ID again returns the fresh session ID.
  EXPECT_EQ(session_manager->RestoreSession(
                "old-session", PlatformSessionManager::RestoreReason::kLaunch),
            session_id);

  // Discarded window IDs from the old session are not in the fresh session.
  session_manager->RemoveWindow(session_id.value(), 99);

  PlatformWindowInitProperties properties;
  properties.bounds = gfx::Rect(0, 0, 800, 600);
  properties.type = PlatformWindowType::kWindow;
  properties.session_id = session_id.value();
  properties.session_window_new_id = 2;
  properties.session_window_restore_id = 1;
  MockWaylandPlatformWindowDelegate delegate(connection_.get());
  auto window =
      delegate.CreateWaylandWindow(connection_.get(), std::move(properties));
  window->Show(/*inactive=*/false);
  ActivateSurface(window->root_surface()->get_surface_id());
  SyncDisplay();

  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    EXPECT_THAT(server->xdg_session_manager()->session_requests(),
                ElementsAre("old-session: restore_toplevel 1",
                            "old-session: remove_toplevel 1",
                            "test-session: add_toplevel 2"));
  });

  // Destroying the fresh session removes the old session from compositor
  // storage.
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    xdg_session_v1_send_replaced(
        server->xdg_session_manager()->last_created_session());
  });
  SyncDisplay();
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    EXPECT_THAT(
        server->xdg_session_manager()->session_requests(),
        ElementsAre("old-session: restore_toplevel 1",
                    "old-session: remove_toplevel 1",
                    "test-session: add_toplevel 2", "old-session: remove"));
  });
}

// Tests that waiting for the compositor to create a session doesn't dispatch
// unrelated events, e.g. a close request for another window, re-entrantly.
TEST_F(XdgSessionTest, DoesNotDispatchOtherEventsWhileWaitingForSession) {
  const uint32_t surface_id = window_->root_surface()->get_surface_id();
  PostToServerAndWait([surface_id](wl::TestWaylandServerThread* server) {
    server->xdg_session_manager()->set_on_get_session(
        base::BindLambdaForTesting([server, surface_id]() {
          auto* toplevel = server->GetObject<wl::MockSurface>(surface_id)
                               ->xdg_surface()
                               ->xdg_toplevel();
          xdg_toplevel_send_close(toplevel->resource());
        }));
  });

  EXPECT_CALL(delegate_, OnCloseRequest()).Times(0);
  auto session_id = connection_->session_manager()->CreateSession();
  ASSERT_TRUE(session_id.has_value());
  EXPECT_EQ(session_id.value(), wl::TestXdgSessionManager::kTestSessionId);
  ::testing::Mock::VerifyAndClearExpectations(&delegate_);

  // The close request is dispatched later from the event loop.
  base::RunLoop run_loop;
  EXPECT_CALL(delegate_, OnCloseRequest()).WillOnce([&run_loop]() {
    run_loop.Quit();
  });
  run_loop.Run();
  ::testing::Mock::VerifyAndClearExpectations(&delegate_);

  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    server->xdg_session_manager()->set_on_get_session({});
  });
}

// Tests that a display error while waiting for a session ends the wait.
TEST_F(XdgSessionTest, CreateSessionFailsOnDisplayError) {
  // The connection can't be synced after the error.
  DisableSyncOnTearDown();

  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    server->xdg_session_manager()->set_on_get_session(
        base::BindLambdaForTesting([server]() {
          wl_client_post_implementation_error(server->client(), "stub error");
        }));
  });

  EXPECT_EQ(connection_->session_manager()->CreateSession(), std::nullopt);
}

}  // namespace ui
