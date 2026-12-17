// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/wayland/host/wayland_pip_window.h"

#include <xdg-shell-server-protocol.h>
#include <xx-pip-v1-server-protocol.h>

#include <memory>

#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/ui_base_types.h"
#include "ui/events/event.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/ozone/platform/wayland/host/wayland_bubble.h"
#include "ui/ozone/platform/wayland/host/wayland_window.h"
#include "ui/ozone/platform/wayland/test/mock_surface.h"
#include "ui/ozone/platform/wayland/test/mock_wayland_platform_window_delegate.h"
#include "ui/ozone/platform/wayland/test/mock_xdg_surface.h"
#include "ui/ozone/platform/wayland/test/test_wayland_server_thread.h"
#include "ui/ozone/platform/wayland/test/test_xx_pip_shell.h"
#include "ui/ozone/platform/wayland/test/wayland_test.h"
#include "ui/platform_window/platform_window_init_properties.h"

namespace ui {

namespace {

constexpr char kAppId[] = "test.app";

class WaylandPipWindowTest : public WaylandTestSimple {
 public:
  WaylandPipWindowTest() : WaylandTestSimple({.supports_xx_pip = true}) {}

 protected:
  // Creates and shows a floating window visible on all workspaces, as used
  // for picture-in-picture.
  std::unique_ptr<WaylandWindow> CreatePipWindow(
      MockWaylandPlatformWindowDelegate* delegate) {
    PlatformWindowInitProperties properties;
    properties.bounds = gfx::Rect(320, 180);
    properties.type = PlatformWindowType::kWindow;
    properties.z_order = ZOrderLevel::kFloatingWindow;
    properties.visible_on_all_workspaces = true;
    properties.wayland_app_id = kAppId;
    auto window =
        delegate->CreateWaylandWindow(connection_.get(), std::move(properties));
    if (window) {
      window->Show(/*inactive=*/false);
    }
    return window;
  }
};

}  // namespace

// Picture-in-picture windows get the xx_pip_v1 role instead of xdg_toplevel
// when the compositor supports it, and lose it when hidden.
TEST_F(WaylandPipWindowTest, UsesPipRole) {
  MockWaylandPlatformWindowDelegate delegate(connection_.get());
  auto window = CreatePipWindow(&delegate);
  ASSERT_TRUE(window);
  EXPECT_FALSE(window->AsWaylandToplevelWindow());
  const uint32_t surface_id = window->root_surface()->get_surface_id();

  PostToServerAndWait([surface_id](wl::TestWaylandServerThread* server) {
    auto* xdg_surface =
        server->GetObject<wl::MockSurface>(surface_id)->xdg_surface();
    ASSERT_TRUE(xdg_surface);
    EXPECT_FALSE(xdg_surface->xdg_toplevel());
    ASSERT_TRUE(xdg_surface->xx_pip());
    EXPECT_EQ(xdg_surface->xx_pip()->app_id(), kAppId);
  });

  window->Hide();
  PostToServerAndWait([surface_id](wl::TestWaylandServerThread* server) {
    auto* xdg_surface =
        server->GetObject<wl::MockSurface>(surface_id)->xdg_surface();
    EXPECT_FALSE(xdg_surface && xdg_surface->xx_pip());
  });
}

// The size from xx_pip_v1.configure_size is applied as the window geometry.
TEST_F(WaylandPipWindowTest, AppliesConfiguredSize) {
  MockWaylandPlatformWindowDelegate delegate(connection_.get());
  auto window = CreatePipWindow(&delegate);
  ASSERT_TRUE(window);
  const uint32_t surface_id = window->root_surface()->get_surface_id();
  constexpr gfx::Size kSize(400, 225);
  constexpr uint32_t kSerial = 10;

  PostToServerAndWait([surface_id, kSize](wl::TestWaylandServerThread* server) {
    auto* xdg_surface =
        server->GetObject<wl::MockSurface>(surface_id)->xdg_surface();
    ASSERT_TRUE(xdg_surface && xdg_surface->xx_pip());
    EXPECT_CALL(*xdg_surface, SetWindowGeometry(gfx::Rect(kSize)));
    EXPECT_CALL(*xdg_surface, AckConfigure(kSerial));
    xx_pip_v1_send_configure_size(xdg_surface->xx_pip()->resource(),
                                  kSize.width(), kSize.height());
    xdg_surface_send_configure(xdg_surface->resource(), kSerial);
  });
  SyncDisplay();
  EXPECT_EQ(window->GetBoundsInDIP().size(), kSize);

  window->OnSequencePoint(delegate.viz_seq());
  window->root_surface()->ApplyPendingState();
  window->OnFrameCommitted(delegate.viz_seq());
  SyncDisplay();
  PostToServerAndWait([surface_id](wl::TestWaylandServerThread* server) {
    auto* xdg_surface =
        server->GetObject<wl::MockSurface>(surface_id)->xdg_surface();
    testing::Mock::VerifyAndClearExpectations(xdg_surface);
  });
}

// The window is clamped to the maximum size from xx_pip_v1.configure_bounds.
TEST_F(WaylandPipWindowTest, ClampsToConfiguredBounds) {
  MockWaylandPlatformWindowDelegate delegate(connection_.get());
  auto window = CreatePipWindow(&delegate);
  ASSERT_TRUE(window);
  const uint32_t surface_id = window->root_surface()->get_surface_id();
  constexpr gfx::Size kBounds(300, 400);
  constexpr gfx::Size kSize(400, 225);

  PostToServerAndWait(
      [surface_id, kBounds, kSize](wl::TestWaylandServerThread* server) {
        auto* xdg_surface =
            server->GetObject<wl::MockSurface>(surface_id)->xdg_surface();
        ASSERT_TRUE(xdg_surface && xdg_surface->xx_pip());
        xx_pip_v1_send_configure_bounds(xdg_surface->xx_pip()->resource(),
                                        kBounds.width(), kBounds.height());
        xx_pip_v1_send_configure_size(xdg_surface->xx_pip()->resource(),
                                      kSize.width(), kSize.height());
        xdg_surface_send_configure(xdg_surface->resource(), 10);
      });
  SyncDisplay();
  EXPECT_EQ(window->GetBoundsInDIP().size(), gfx::Size(300, 225));

  // Client-requested bounds are clamped too.
  window->SetBoundsInDIP(gfx::Rect(500, 500));
  EXPECT_EQ(window->GetBoundsInDIP().size(), gfx::Size(300, 400));
}

// Bubbles parented to a PiP window (e.g. permission prompts in Document PiP)
// can be activated and receive key events.
TEST_F(WaylandPipWindowTest, ActivatesChildBubble) {
  testing::NiceMock<MockWaylandPlatformWindowDelegate> delegate(
      connection_.get());
  auto window = CreatePipWindow(&delegate);
  ASSERT_TRUE(window);
  testing::NiceMock<MockWaylandPlatformWindowDelegate> bubble_delegate(
      connection_.get());
  auto bubble = CreateWaylandWindowWithParams(
      PlatformWindowType::kBubble, gfx::Rect(10, 10, 50, 50), &bubble_delegate,
      window->GetWidget());
  ASSERT_TRUE(bubble);

  EXPECT_CALL(bubble_delegate, OnActivationChanged(true));
  bubble->Activate();
  EXPECT_EQ(window->active_bubble(), bubble->AsWaylandBubble());

  KeyEvent key_event(EventType::kKeyPressed, VKEY_A, 0);
  Event::DispatcherApi(&key_event).set_target(window.get());
  EXPECT_CALL(bubble_delegate, DispatchEvent(testing::_));
  EXPECT_CALL(delegate, DispatchEvent(testing::_)).Times(0);
  window->DispatchEvent(&key_event);
}

// Hiding a PiP window must not activate bubbles or the window while its child
// bubbles are hidden.
TEST_F(WaylandPipWindowTest, HidingRejectsBubbleActivation) {
  testing::NiceMock<MockWaylandPlatformWindowDelegate> delegate(
      connection_.get());
  auto window = CreatePipWindow(&delegate);
  ASSERT_TRUE(window);
  testing::NiceMock<MockWaylandPlatformWindowDelegate> bubble_delegate(
      connection_.get());
  auto bubble = CreateWaylandWindowWithParams(
      PlatformWindowType::kBubble, gfx::Rect(10, 10, 50, 50), &bubble_delegate,
      window->GetWidget());
  ASSERT_TRUE(bubble);
  testing::NiceMock<MockWaylandPlatformWindowDelegate> other_delegate(
      connection_.get());
  auto other_bubble = CreateWaylandWindowWithParams(
      PlatformWindowType::kBubble, gfx::Rect(30, 30, 50, 50), &other_delegate,
      window->GetWidget());
  ASSERT_TRUE(other_bubble);
  bubble->Activate();
  ASSERT_EQ(window->active_bubble(), bubble->AsWaylandBubble());

  EXPECT_CALL(bubble_delegate, OnActivationChanged(false)).WillOnce([&]() {
    other_bubble->Activate();
  });
  EXPECT_CALL(other_delegate, OnActivationChanged(testing::_)).Times(0);
  EXPECT_CALL(delegate, OnActivationChanged(true)).Times(0);

  window->Hide();
  EXPECT_FALSE(window->active_bubble());
  EXPECT_FALSE(other_bubble->IsVisible());
}

}  // namespace ui
