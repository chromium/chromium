// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <wayland-server-protocol-core.h>

#include <string>
#include <string_view>
#include <vector>

#include "ash/shell.h"
#include "ash/wm/desks/desk.h"
#include "ash/wm/desks/desks_controller.h"
#include "ash/wm/desks/desks_histogram_enums.h"
#include "ash/wm/desks/desks_test_util.h"
#include "ash/wm/desks/desks_util.h"
#include "ash/wm/overview/overview_controller.h"
#include "ash/wm/overview/overview_test_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/strings/string_split.h"
#include "chromeos/ui/base/app_types.h"
#include "chromeos/ui/base/window_properties.h"
#include "components/exo/display.h"
#include "components/exo/test/test_security_delegate.h"
#include "components/exo/wayland/test/client_util.h"
#include "components/exo/wayland/test/server_util.h"
#include "components/exo/wayland/test/wayland_server_test.h"
#include "components/exo/wayland/xdg_shell.h"
#include "components/exo/xdg_shell_surface.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/aura/client/aura_constants.h"
#include "ui/display/screen.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/views/test/test_widget_builder.h"

namespace exo::wayland {
namespace {

class ClientData : public test::TestClient::CustomData {
 public:
  struct TestShellSurface {
    std::unique_ptr<wl_surface> surface;
    std::unique_ptr<wl_shell_surface> shell_surface;
    std::unique_ptr<xdg_toplevel> xdg_toplevel;
    std::unique_ptr<xdg_surface> xdg_surface;
  };
  std::vector<TestShellSurface> test_surfaces_list;
};

class WaylandAuraShellServerTest : public test::WaylandServerTest {
 public:
  struct TestSurfaceKey {
    test::ResourceKey surface_key;
    test::ResourceKey shell_surface_key;
  };

  WaylandAuraShellServerTest() = default;

  WaylandAuraShellServerTest(const WaylandAuraShellServerTest&) = delete;
  WaylandAuraShellServerTest& operator=(const WaylandAuraShellServerTest&) =
      delete;

  ~WaylandAuraShellServerTest() override = default;

  // test::WaylandServerTest:
  void SetUp() override {
    WaylandServerTest::SetUp();
    display_ = server_->GetDisplay();
  }

  void TearDown() override { WaylandServerTest::TearDown(); }

  std::vector<TestSurfaceKey> SetupClientSurfaces(
      int num_test_surfaces_list = 1) {
    std::vector<TestSurfaceKey> keys;

    PostToClientAndWait([&](test::TestClient* client) {
      auto data = std::make_unique<ClientData>();
      for (int i = 0; i < num_test_surfaces_list; ++i) {
        ClientData::TestShellSurface test_surface;
        test_surface.surface.reset(
            wl_compositor_create_surface(client->compositor()));

        test_surface.xdg_surface.reset(xdg_wm_base_get_xdg_surface(
            client->globals().xdg_wm_base.get(), test_surface.surface.get()));
        test_surface.xdg_toplevel.reset(
            xdg_surface_get_toplevel(test_surface.xdg_surface.get()));

        keys.push_back(TestSurfaceKey{
            .surface_key =
                test::client_util::GetResourceKey(test_surface.surface.get()),
            .shell_surface_key = test::client_util::GetResourceKey(
                test_surface.xdg_surface.get()),
        });
        data->test_surfaces_list.push_back(std::move(test_surface));
      }
      client->set_data(std::move(data));
    });

    return keys;
  }

  void AttachBufferToSurfaces() {
    PostToClientAndWait([&](test::TestClient* client) {
      ASSERT_TRUE(client->InitShmBufferFactory(256 * 256 * 4));

      auto* data = client->GetDataAs<ClientData>();
      for (auto& test_surface : data->test_surfaces_list) {
        auto buffer = client->shm_buffer_factory()->CreateBuffer(0, 64, 64);
        wl_surface_attach(test_surface.surface.get(), buffer->resource(), 0, 0);
        wl_surface_commit(test_surface.surface.get());
      }
    });
  }

  struct ShellObserver {
    // For focus.
    raw_ptr<wl_surface> gained_active;
    raw_ptr<wl_surface> lost_active;
    int32_t activated_call_count = 0;

    // For desks.
    std::vector<std::string> desk_names;
    int32_t desks_changed_call_count = 0;
    int32_t active_desk_index = -1;
    int32_t desk_activation_changed_call_count = 0;

    // For overview.
    int32_t overview_entered_call_count = 0;
    int32_t overview_exited_call_count = 0;
  };

  const zaura_shell_listener kAuraShellListener = {
      [](void* data, struct zaura_shell* zaura_shell, uint32_t layout_mode) {},
      [](void* data, struct zaura_shell* zaura_shell, uint32_t id) {},
      [](void* data,
         struct zaura_shell* zaura_shell,
         struct wl_array* desk_names) {
        auto* observer = static_cast<ShellObserver*>(data);
        observer->desk_names = base::SplitString(
            std::string_view(static_cast<const char*>(desk_names->data),
                             desk_names->size),
            std::string_view("\0", 1), base::KEEP_WHITESPACE,
            base::SPLIT_WANT_NONEMPTY);
        observer->desks_changed_call_count++;
      },
      [](void* data,
         struct zaura_shell* zaura_shell,
         int32_t active_desk_index) {
        auto* observer = static_cast<ShellObserver*>(data);
        observer->active_desk_index = active_desk_index;
        observer->desk_activation_changed_call_count++;
      },
      [](void* data,
         struct zaura_shell* zaura_shell,
         struct wl_surface* gained_active,
         struct wl_surface* lost_active) {
        auto* observer = static_cast<ShellObserver*>(data);
        observer->gained_active = gained_active;
        observer->lost_active = lost_active;
        observer->activated_call_count++;
      },
      [](void* data, struct zaura_shell* zaura_shell) {
        auto* observer = static_cast<ShellObserver*>(data);
        observer->overview_entered_call_count++;
      },
      [](void* data, struct zaura_shell* zaura_shell) {
        auto* observer = static_cast<ShellObserver*>(data);
        observer->overview_exited_call_count++;
      },
      [](void* data,
         struct zaura_shell* zaura_shell,
         const char* compositor_version) {},
      [](void* data, struct zaura_shell* zaura_shell) {},
      [](void* data,
         struct zaura_shell* zaura_shell,
         uint32_t upper_left_radius,
         uint32_t upper_right_radius,
         uint32_t lower_right_radius,
         uint32_t lower_left_radius) {}};

  std::unique_ptr<ShellObserver> SetupShellObservation() {
    auto observer = std::make_unique<ShellObserver>();
    PostToClientAndWait([&](test::TestClient* client) {
      zaura_shell_add_listener(client->aura_shell(), &kAuraShellListener,
                               observer.get());
    });
    return observer;
  }

  // Binds a fresh `zaura_shell` global and attaches `kAuraShellListener`
  // immediately so initial bind events are captured.
  struct BoundAuraShell {
    std::unique_ptr<zaura_shell> aura_shell;
    std::unique_ptr<ShellObserver> observer;
  };

  BoundAuraShell BindFreshAuraShellAndObserve() {
    BoundAuraShell bound{.observer = std::make_unique<ShellObserver>()};
    PostToClientAndWait([&](test::TestClient* client) {
      struct RegistryState {
        const raw_ref<const zaura_shell_listener> listener;
        const raw_ref<ShellObserver> observer;
        std::unique_ptr<zaura_shell> aura_shell;
      };
      RegistryState state{raw_ref(kAuraShellListener), raw_ref(*bound.observer),
                          nullptr};
      static constexpr wl_registry_listener kRegistryListener = {
          [](void* data, wl_registry* registry, uint32_t id,
             const char* interface, uint32_t version) {
            if (std::string_view(interface) != zaura_shell_interface.name) {
              return;
            }
            auto* state = static_cast<RegistryState*>(data);
            state->aura_shell.reset(static_cast<zaura_shell*>(wl_registry_bind(
                registry, id, &zaura_shell_interface, version)));
            zaura_shell_add_listener(state->aura_shell.get(),
                                     &state->listener.get(),
                                     &state->observer.get());
          },
          [](void* /*data*/, wl_registry* /*registry*/, uint32_t /*id*/) {},
      };
      std::unique_ptr<wl_registry> registry(
          wl_display_get_registry(client->display()));
      wl_registry_add_listener(registry.get(), &kRegistryListener, &state);
      wl_display_roundtrip(client->display());
      wl_display_roundtrip(client->display());
      EXPECT_EQ(0, wl_display_get_error(client->display()));
      bound.aura_shell = std::move(state.aura_shell);
    });
    return bound;
  }

  struct SurfaceDeskObserver {
    int desk_changed_call_count = 0;
    int32_t last_desk_state = -2;
  };

  static constexpr zaura_surface_listener kAuraSurfaceListener = {
      [](void* data,
         struct zaura_surface* zaura_surface,
         wl_fixed_t occlusion_fraction,
         uint32_t occlusion_reason) {},
      [](void* data, struct zaura_surface* zaura_surface) {},
      [](void* data, struct zaura_surface* zaura_surface) {},
      [](void* data, struct zaura_surface* zaura_surface, uint32_t mode) {},
      [](void* data, struct zaura_surface* zaura_surface, int32_t state) {
        auto* observer = static_cast<SurfaceDeskObserver*>(data);
        observer->desk_changed_call_count++;
        observer->last_desk_state = state;
      },
      [](void* data, struct zaura_surface* zaura_surface) {},
      [](void* data, struct zaura_surface* zaura_surface) {},
      [](void* data,
         struct zaura_surface* zaura_surface,
         const char* text,
         int32_t x,
         int32_t y,
         int32_t width,
         int32_t height) {},
      [](void* data, struct zaura_surface* zaura_surface) {}};

  Surface* GetClientSurface(test::ResourceKey surface_key) {
    return test::server_util::GetUserDataForResource<Surface>(server_.get(),
                                                              surface_key);
  }

  raw_ptr<Display, DanglingUntriaged> display_;
};

class RestrictedAuraShellServerTest : public WaylandAuraShellServerTest {
 public:
  std::unique_ptr<Server> CreateServer() override {
    auto security_delegate =
        std::make_unique<::exo::test::TestSecurityDelegate>();
    security_delegate->SetCanSetSystemModal(false);
    return WaylandServerTest::CreateServer(std::move(security_delegate));
  }
};

class DeskAccessAuraShellServerTest : public WaylandAuraShellServerTest,
                                      public testing::WithParamInterface<bool> {
 public:
  bool can_access_desks() const { return GetParam(); }

  std::unique_ptr<Server> CreateServer() override {
    auto security_delegate =
        std::make_unique<::exo::test::TestSecurityDelegate>();
    security_delegate->SetCanAccessDesks(can_access_desks());
    return WaylandServerTest::CreateServer(std::move(security_delegate));
  }
};

// Home screen -> any window
TEST_F(WaylandAuraShellServerTest, HasFocusedClientChangedSendActivated) {
  auto keys = SetupClientSurfaces();
  auto observer = SetupShellObservation();

  Surface* surface = GetClientSurface(keys[0].surface_key);
  ASSERT_TRUE(surface);

  display_->seat()->OnWindowFocused(surface->window(), nullptr);
  // Wait until all wayland events are sent.
  PostToClientAndWait([]() {});
  EXPECT_TRUE(observer->gained_active != nullptr);
  EXPECT_TRUE(observer->lost_active == nullptr);
  EXPECT_EQ(1, observer->activated_call_count);
}

// Exo client window -> Same exo client another window
TEST_F(WaylandAuraShellServerTest, FocusedClientChangedSendActivated) {
  auto keys = SetupClientSurfaces(2);
  auto observer = SetupShellObservation();

  Surface* surface = GetClientSurface(keys[0].surface_key);
  ASSERT_TRUE(surface);

  display_->seat()->OnWindowFocused(surface->window(), nullptr);
  // Reset previous gained and lost active info.
  observer->gained_active = nullptr;
  observer->lost_active = nullptr;

  Surface* surface2 = GetClientSurface(keys[1].surface_key);
  ASSERT_TRUE(surface2);
  display_->seat()->OnWindowFocused(surface2->window(), surface->window());
  // Wait until all wayland events are sent.
  PostToClientAndWait([]() {});

  EXPECT_TRUE(observer->gained_active != nullptr);
  EXPECT_TRUE(observer->lost_active != nullptr);
  EXPECT_EQ(2, observer->activated_call_count);
}

// Exo client window -> Chrome window
TEST_F(WaylandAuraShellServerTest, FocusedClientChangedToNonExoSendActivated) {
  auto keys = SetupClientSurfaces(2);
  auto observer = SetupShellObservation();

  Surface* surface = GetClientSurface(keys[0].surface_key);
  ASSERT_TRUE(surface);
  display_->seat()->OnWindowFocused(surface->window(), nullptr);

  // Reset previous gained and lost active info.
  observer->gained_active = nullptr;
  observer->lost_active = nullptr;

  Surface* surface2 = GetClientSurface(keys[1].surface_key);
  ASSERT_TRUE(surface2);
  // Chrome surface doesn't have wayland resource.
  SetSurfaceResource(surface2, nullptr);
  display_->seat()->OnWindowFocused(surface2->window(), surface->window());
  // Wait until all wayland events are sent.
  PostToClientAndWait([]() {});

  EXPECT_TRUE(observer->gained_active == nullptr);
  EXPECT_TRUE(observer->lost_active != nullptr);
  EXPECT_EQ(2, observer->activated_call_count);
}

// Chrome window -> Chrome window
TEST_F(WaylandAuraShellServerTest,
       NonExoFocusedClientChangedNotSendingActivated) {
  auto keys = SetupClientSurfaces(2);
  auto observer = SetupShellObservation();

  Surface* surface = GetClientSurface(keys[0].surface_key);
  ASSERT_TRUE(surface);

  // Chrome surface doesn't have wayland resource.
  SetSurfaceResource(surface, nullptr);
  display_->seat()->OnWindowFocused(surface->window(), nullptr);

  // Reset previous gained and lost active info.
  observer->gained_active = nullptr;
  observer->lost_active = nullptr;

  Surface* surface2 = GetClientSurface(keys[1].surface_key);
  ASSERT_TRUE(surface2);
  // Chrome surface doesn't have wayland resource.
  SetSurfaceResource(surface2, nullptr);
  display_->seat()->OnWindowFocused(surface2->window(), surface->window());
  // Wait until all wayland events are sent.
  PostToClientAndWait([]() {});

  EXPECT_EQ(nullptr, observer->gained_active.get());
  EXPECT_EQ(nullptr, observer->lost_active.get());
  EXPECT_EQ(1, observer->activated_call_count);
}

TEST_F(WaylandAuraShellServerTest, RotateFocus) {
  auto keys = SetupClientSurfaces();
  AttachBufferToSurfaces();

  struct RotateFocusListener {
    uint32_t last_received_serial;
    uint32_t last_received_direction;
    uint32_t last_received_restart;
  };
  RotateFocusListener listener;

  zaura_toplevel_listener listeners = {
      [](void*, zaura_toplevel*, int32_t, int32_t, int32_t, int32_t,
         wl_array*) {},
      [](void*, zaura_toplevel*, int32_t, int32_t) {},
      [](void*, zaura_toplevel*, uint32_t) {},
      [](void* data, zaura_toplevel*, uint32_t serial, uint32_t direction,
         uint32_t restart) {
        auto* listener = static_cast<RotateFocusListener*>(data);
        listener->last_received_serial = serial;
        listener->last_received_direction = direction;
        listener->last_received_restart = restart;
      },
  };

  std::unique_ptr<zaura_toplevel> zaura_toplevel;

  PostToClientAndWait([&](test::TestClient* client) {
    auto* data = client->GetDataAs<ClientData>();

    zaura_toplevel.reset(zaura_shell_get_aura_toplevel_for_xdg_toplevel(
        client->globals().aura_shell.get(),
        data->test_surfaces_list[0].xdg_toplevel.get()));
    zaura_toplevel_add_listener(zaura_toplevel.get(), &listeners, &listener);
    zaura_toplevel_set_supports_screen_coordinates(zaura_toplevel.get());
  });

  auto* xdg_surface =
      test::server_util::GetUserDataForResource<WaylandXdgSurface>(
          server_.get(), keys[0].shell_surface_key);
  ASSERT_TRUE(xdg_surface);
  XdgShellSurface* shell_surface = xdg_surface->shell_surface.get();
  ASSERT_TRUE(shell_surface);

  PostToClientAndWait([]() {});

  // Serial should be increasing.
  uint32_t received_serial = 0;

  shell_surface->RotatePaneFocusFromView(nullptr, true, true);
  PostToClientAndWait([]() {});
  EXPECT_EQ(ZAURA_TOPLEVEL_ROTATE_DIRECTION_FORWARD,
            listener.last_received_direction);
  EXPECT_EQ(ZAURA_TOPLEVEL_ROTATE_RESTART_STATE_RESTART,
            listener.last_received_restart);
  // No assertion for serial on the first run. We just need to ensure that it
  // increases next time.
  received_serial = listener.last_received_serial;

  shell_surface->RotatePaneFocusFromView(nullptr, false, true);
  PostToClientAndWait([]() {});
  EXPECT_GT(listener.last_received_serial, received_serial);
  EXPECT_EQ(ZAURA_TOPLEVEL_ROTATE_DIRECTION_BACKWARD,
            listener.last_received_direction);
  EXPECT_EQ(ZAURA_TOPLEVEL_ROTATE_RESTART_STATE_RESTART,
            listener.last_received_restart);
  received_serial = listener.last_received_serial;

  shell_surface->RotatePaneFocusFromView(nullptr, true, false);
  PostToClientAndWait([]() {});
  EXPECT_GT(listener.last_received_serial, received_serial);
  EXPECT_EQ(ZAURA_TOPLEVEL_ROTATE_DIRECTION_FORWARD,
            listener.last_received_direction);
  EXPECT_EQ(ZAURA_TOPLEVEL_ROTATE_RESTART_STATE_NO_RESTART,
            listener.last_received_restart);
  received_serial = listener.last_received_serial;
}

TEST_F(WaylandAuraShellServerTest, AckRotateFocus) {
  auto keys = SetupClientSurfaces();
  AttachBufferToSurfaces();

  auto native_widget1 =
      views::test::TestWidgetBuilder().BuildOwnsNativeWidget();
  auto native_widget2 =
      views::test::TestWidgetBuilder().BuildOwnsNativeWidget();

  std::unique_ptr<zaura_toplevel> zaura_toplevel;

  PostToClientAndWait([&](test::TestClient* client) {
    auto* data = client->GetDataAs<ClientData>();
    zaura_toplevel.reset(zaura_shell_get_aura_toplevel_for_xdg_toplevel(
        client->globals().aura_shell.get(),
        data->test_surfaces_list[0].xdg_toplevel.get()));
    zaura_toplevel_set_supports_screen_coordinates(zaura_toplevel.get());
  });

  uint32_t serial = 0;

  WaylandXdgSurface* xdg_surface =
      test::server_util::GetUserDataForResource<WaylandXdgSurface>(
          server_.get(), keys[0].shell_surface_key);
  ASSERT_TRUE(xdg_surface);
  xdg_surface->shell_surface->set_rotate_focus_callback(
      base::BindLambdaForTesting(
          [&serial](ash::FocusCycler::Direction, bool) { return serial; }));

  auto* focus_cycler = ash::Shell::Get()->focus_cycler();
  focus_cycler->AddWidget(native_widget1.get());
  focus_cycler->AddWidget(xdg_surface->shell_surface->GetWidget());
  focus_cycler->AddWidget(native_widget2.get());

  focus_cycler->FocusWidget(xdg_surface->shell_surface->GetWidget());
  ASSERT_TRUE(xdg_surface->shell_surface->GetWidget()->IsActive());

  // Handled should result in no change.
  xdg_surface->shell_surface->RotatePaneFocusFromView(nullptr, true, true);
  PostToClientAndWait([&](test::TestClient* client) {
    zaura_toplevel_ack_rotate_focus(
        zaura_toplevel.get(), serial++,
        ZAURA_TOPLEVEL_ROTATE_HANDLED_STATE_HANDLED);
  });
  EXPECT_TRUE(xdg_surface->shell_surface->GetWidget()->IsActive());

  // Unhandled should result in a rotation forward.
  xdg_surface->shell_surface->RotatePaneFocusFromView(nullptr, true, true);
  PostToClientAndWait([&](test::TestClient* client) {
    zaura_toplevel_ack_rotate_focus(
        zaura_toplevel.get(), serial++,
        ZAURA_TOPLEVEL_ROTATE_HANDLED_STATE_NOT_HANDLED);
  });
  EXPECT_TRUE(native_widget2->IsActive());

  // Reset
  focus_cycler->FocusWidget(xdg_surface->shell_surface->GetWidget());
  ASSERT_TRUE(xdg_surface->shell_surface->GetWidget()->IsActive());

  // Unhandled should result in a rotation backward.
  xdg_surface->shell_surface->RotatePaneFocusFromView(nullptr, false, true);
  PostToClientAndWait([&](test::TestClient* client) {
    zaura_toplevel_ack_rotate_focus(
        zaura_toplevel.get(), serial++,
        ZAURA_TOPLEVEL_ROTATE_HANDLED_STATE_NOT_HANDLED);
  });
  EXPECT_TRUE(native_widget1->IsActive());
}

TEST_F(WaylandAuraShellServerTest, OverviewMode) {
  auto* overview_controller = ash::Shell::Get()->overview_controller();
  const auto start_action = ash::OverviewStartAction::kTests;
  const auto end_action = ash::OverviewEndAction::kTests;

  auto observer = SetupShellObservation();

  // Need at least one window for overview animation.
  auto native_widget = views::test::TestWidgetBuilder().BuildOwnsNativeWidget();

  gfx::ScopedAnimationDurationScaleMode non_zero(
      gfx::ScopedAnimationDurationScaleMode::NON_ZERO_DURATION);

  // Test starting overview and letting the animation complete.
  overview_controller->StartOverview(start_action);
  ash::WaitForOverviewEnterAnimation();

  // Wait until all wayland events are sent.
  PostToClientAndWait([]() {});
  EXPECT_EQ(1, observer->overview_entered_call_count);
  EXPECT_EQ(0, observer->overview_exited_call_count);

  // Test ending overview and letting the animation complete.
  overview_controller->EndOverview(end_action);
  ash::WaitForOverviewExitAnimation();
  PostToClientAndWait([]() {});
  EXPECT_EQ(1, observer->overview_entered_call_count);
  EXPECT_EQ(1, observer->overview_exited_call_count);

  // Test starting overview but ending overview before the animation completes.
  // We don't send a start signal.
  overview_controller->StartOverview(start_action);
  overview_controller->EndOverview(end_action);
  ash::WaitForOverviewExitAnimation();
  PostToClientAndWait([]() {});
  EXPECT_EQ(1, observer->overview_entered_call_count);
  EXPECT_EQ(2, observer->overview_exited_call_count);

  // Enter overview to prepare for the next test.
  overview_controller->StartOverview(start_action);
  ash::WaitForOverviewEnterAnimation();
  PostToClientAndWait([]() {});
  EXPECT_EQ(2, observer->overview_entered_call_count);
  EXPECT_EQ(2, observer->overview_exited_call_count);

  // Test ending overview but ending overview before the animation completes.
  // We don't send an end signal.
  overview_controller->EndOverview(end_action);
  overview_controller->StartOverview(start_action);
  ash::WaitForOverviewEnterAnimation();
  PostToClientAndWait([]() {});
  EXPECT_EQ(3, observer->overview_entered_call_count);
  EXPECT_EQ(2, observer->overview_exited_call_count);
}

TEST_F(WaylandAuraShellServerTest, SetCanMaximizeAndFullscreen) {
  auto keys = SetupClientSurfaces();
  AttachBufferToSurfaces();

  std::unique_ptr<zaura_toplevel> zaura_toplevel;
  PostToClientAndWait([&](test::TestClient* client) {
    auto* data = client->GetDataAs<ClientData>();
    zaura_toplevel.reset(zaura_shell_get_aura_toplevel_for_xdg_toplevel(
        client->globals().aura_shell.get(),
        data->test_surfaces_list[0].xdg_toplevel.get()));
  });

  WaylandXdgSurface* xdg_surface =
      test::server_util::GetUserDataForResource<WaylandXdgSurface>(
          server_.get(), keys[0].shell_surface_key);
  ASSERT_TRUE(xdg_surface);

  auto* widget = xdg_surface->shell_surface->GetWidget();

  PostToClientAndWait([&](test::TestClient* client) {
    zaura_toplevel_set_can_maximize(zaura_toplevel.get());
  });
  EXPECT_TRUE(widget->widget_delegate()->CanMaximize());

  PostToClientAndWait([&](test::TestClient* client) {
    zaura_toplevel_unset_can_maximize(zaura_toplevel.get());
  });
  EXPECT_FALSE(widget->widget_delegate()->CanMaximize());

  PostToClientAndWait([&](test::TestClient* client) {
    zaura_toplevel_set_can_fullscreen(zaura_toplevel.get());
  });
  EXPECT_TRUE(widget->widget_delegate()->CanFullscreen());

  PostToClientAndWait([&](test::TestClient* client) {
    zaura_toplevel_unset_can_fullscreen(zaura_toplevel.get());
  });
  EXPECT_FALSE(widget->widget_delegate()->CanFullscreen());
}

// TODO(crbug.com/40284737): Re-enable this when flakiness is resolved.
TEST_F(WaylandAuraShellServerTest, SetUnSetFloat) {
  UpdateDisplay("800x600");

  auto keys = SetupClientSurfaces();
  AttachBufferToSurfaces();

  std::unique_ptr<zaura_toplevel> zaura_toplevel;
  PostToClientAndWait([&](test::TestClient* client) {
    auto* data = client->GetDataAs<ClientData>();
    zaura_toplevel.reset(zaura_shell_get_aura_toplevel_for_xdg_toplevel(
        client->globals().aura_shell.get(),
        data->test_surfaces_list[0].xdg_toplevel.get()));
  });

  WaylandXdgSurface* xdg_surface =
      test::server_util::GetUserDataForResource<WaylandXdgSurface>(
          server_.get(), keys[0].shell_surface_key);
  ASSERT_TRUE(xdg_surface);

  views::Widget* widget = xdg_surface->shell_surface->GetWidget();
  auto* window_state = ash::WindowState::Get(widget->GetNativeWindow());
  window_state->window()->SetProperty(chromeos::kAppTypeKey,
                                      chromeos::AppType::BROWSER);
  ASSERT_FALSE(window_state->IsFloated());

  // Location 0 is bottom right. Test that the window is floated and in the
  // bottom right quadrant of the display.
  PostToClientAndWait([&](test::TestClient* client) {
    zaura_toplevel_set_float_to_location(zaura_toplevel.get(), /*location=*/0u);
  });
  EXPECT_TRUE(window_state->IsFloated());
  EXPECT_TRUE(gfx::Rect(400, 300, 400, 300)
                  .Contains(widget->GetWindowBoundsInScreen()));

  // Unfloat the window.
  PostToClientAndWait([&](test::TestClient* client) {
    zaura_toplevel_unset_float(zaura_toplevel.get());
  });
  EXPECT_FALSE(window_state->IsFloated());

  // Location 1 is bottom left. Test that the window is floated and in the
  // bottom left quadrant of the display.
  PostToClientAndWait([&](test::TestClient* client) {
    zaura_toplevel_set_float_to_location(zaura_toplevel.get(), /*location=*/1u);
  });
  EXPECT_TRUE(window_state->IsFloated());
  EXPECT_TRUE(
      gfx::Rect(0, 300, 400, 300).Contains(widget->GetWindowBoundsInScreen()));
}

TEST_F(WaylandAuraShellServerTest, SetSystemModalAllowed) {
  auto keys = SetupClientSurfaces();

  std::unique_ptr<zaura_toplevel> zaura_toplevel;
  PostToClientAndWait([&](test::TestClient* client) {
    auto* data = client->GetDataAs<ClientData>();
    zaura_toplevel.reset(zaura_shell_get_aura_toplevel_for_xdg_toplevel(
        client->globals().aura_shell.get(),
        data->test_surfaces_list[0].xdg_toplevel.get()));
    zaura_toplevel_set_system_modal(zaura_toplevel.get());
    wl_display_flush(client->display());
    wl_display_roundtrip(client->display());
    EXPECT_EQ(0, wl_display_get_error(client->display()));
  });

  AttachBufferToSurfaces();

  WaylandXdgSurface* xdg_surface =
      test::server_util::GetUserDataForResource<WaylandXdgSurface>(
          server_.get(), keys[0].shell_surface_key);
  ASSERT_TRUE(xdg_surface);
  EXPECT_TRUE(xdg_surface->shell_surface->GetWidget()->IsModal());
}

TEST_F(RestrictedAuraShellServerTest, SetSystemModalDenied) {
  auto keys = SetupClientSurfaces();

  std::unique_ptr<zaura_toplevel> zaura_toplevel;
  PostToClientAndWait([&](test::TestClient* client) {
    auto* data = client->GetDataAs<ClientData>();
    zaura_toplevel.reset(zaura_shell_get_aura_toplevel_for_xdg_toplevel(
        client->globals().aura_shell.get(),
        data->test_surfaces_list[0].xdg_toplevel.get()));
    zaura_toplevel_set_system_modal(zaura_toplevel.get());
    wl_display_flush(client->display());
    wl_display_roundtrip(client->display());
    EXPECT_EQ(0, wl_display_get_error(client->display()));
  });

  AttachBufferToSurfaces();

  WaylandXdgSurface* xdg_surface =
      test::server_util::GetUserDataForResource<WaylandXdgSurface>(
          server_.get(), keys[0].shell_surface_key);
  ASSERT_TRUE(xdg_surface);
  EXPECT_FALSE(xdg_surface->shell_surface->GetWidget()->IsModal());
}

// Verifies `zaura_shell` desk list and activation broadcasts (both initial bind
// and subsequent updates) are delivered only when `CanAccessDesks()` is true.
TEST_P(DeskAccessAuraShellServerTest, DesksEvents) {
  auto* desks_controller = ash::DesksController::Get();
  desks_controller->NewDesk(ash::DesksCreationRemovalSource::kButton,
                            u"Custom Desk");
  ASSERT_EQ(2u, desks_controller->desks().size());

  BoundAuraShell bound = BindFreshAuraShellAndObserve();
  ASSERT_TRUE(bound.aura_shell);
  if (can_access_desks()) {
    EXPECT_EQ(1, bound.observer->desks_changed_call_count);
    EXPECT_THAT(bound.observer->desk_names, testing::Contains("Custom Desk"));
    EXPECT_EQ(1, bound.observer->desk_activation_changed_call_count);
    EXPECT_EQ(0, bound.observer->active_desk_index);
  } else {
    EXPECT_EQ(0, bound.observer->desks_changed_call_count);
    EXPECT_TRUE(bound.observer->desk_names.empty());
    EXPECT_EQ(0, bound.observer->desk_activation_changed_call_count);
    EXPECT_EQ(-1, bound.observer->active_desk_index);
  }

  desks_controller->desks()[1]->SetName(u"Renamed Desk", /*set_by_user=*/true);
  ash::ActivateDesk(desks_controller->desks()[1].get());
  PostToClientAndWait([]() {});

  if (can_access_desks()) {
    EXPECT_GE(bound.observer->desks_changed_call_count, 2);
    EXPECT_THAT(bound.observer->desk_names, testing::Contains("Renamed Desk"));
    EXPECT_EQ(2, bound.observer->desk_activation_changed_call_count);
    EXPECT_EQ(1, bound.observer->active_desk_index);
  } else {
    EXPECT_EQ(0, bound.observer->desks_changed_call_count);
    EXPECT_TRUE(bound.observer->desk_names.empty());
    EXPECT_EQ(0, bound.observer->desk_activation_changed_call_count);
    EXPECT_EQ(-1, bound.observer->active_desk_index);
  }

  PostToClientAndWait([&](test::TestClient*) { bound.aura_shell.reset(); });
}

// Verifies `zaura_surface` desk placement requests (`set_initial_workspace`,
// `move_to_desk`, visible-on-all-workspaces) and `desk_changed` notifications
// are gated on `SecurityDelegate::CanAccessDesks()`.
TEST_P(DeskAccessAuraShellServerTest, SurfaceDeskApis) {
  auto* desks_controller = ash::DesksController::Get();
  desks_controller->NewDesk(ash::DesksCreationRemovalSource::kButton,
                            u"Desk 2");
  ASSERT_EQ(2u, desks_controller->desks().size());

  // 1. Request initial placement on desk 1 before mapping the surface.
  auto keys = SetupClientSurfaces();
  SurfaceDeskObserver observer;
  std::unique_ptr<zaura_surface> aura_surface;
  PostToClientAndWait([&](test::TestClient* client) {
    auto* data = client->GetDataAs<ClientData>();
    aura_surface.reset(zaura_shell_get_aura_surface(
        client->globals().aura_shell.get(),
        data->test_surfaces_list[0].surface.get()));
    zaura_surface_add_listener(aura_surface.get(), &kAuraSurfaceListener,
                               &observer);
    zaura_surface_set_initial_workspace(aura_surface.get(), "1");
    wl_display_roundtrip(client->display());
    EXPECT_EQ(0, wl_display_get_error(client->display()));
  });

  AttachBufferToSurfaces();
  PostToClientAndWait([]() {});

  WaylandXdgSurface* xdg_surface =
      test::server_util::GetUserDataForResource<WaylandXdgSurface>(
          server_.get(), keys[0].shell_surface_key);
  ASSERT_TRUE(xdg_surface);
  aura::Window* window =
      xdg_surface->shell_surface->GetWidget()->GetNativeWindow();
  // Assign a desk-assignable app type so `SendToDeskAtIndex()` and
  // visible-on-all-workspaces requests are accepted by `DesksController`.
  window->SetProperty(chromeos::kAppTypeKey, chromeos::AppType::BROWSER);

  if (can_access_desks()) {
    EXPECT_THAT(desks_controller->GetDeskAtIndex(1)->windows(),
                testing::Contains(window));
    EXPECT_GE(observer.desk_changed_call_count, 1);
    EXPECT_EQ(1, observer.last_desk_state);
    // Activate desk 1 so the client `move_to_desk(0)` request moves from the
    // active desk.
    ash::ActivateDesk(desks_controller->GetDeskAtIndex(1));
  } else {
    EXPECT_THAT(desks_controller->GetDeskAtIndex(0)->windows(),
                testing::Contains(window));
    EXPECT_THAT(desks_controller->GetDeskAtIndex(1)->windows(),
                testing::Not(testing::Contains(window)));
    EXPECT_EQ(0, observer.desk_changed_call_count);
  }

  // 2. Client-initiated move to the other desk (0 when on desk 1, else 1).
  const int32_t target_desk = can_access_desks() ? 0 : 1;
  PostToClientAndWait([&](test::TestClient* client) {
    zaura_surface_move_to_desk(aura_surface.get(), target_desk);
    wl_display_roundtrip(client->display());
    EXPECT_EQ(0, wl_display_get_error(client->display()));
  });
  EXPECT_THAT(desks_controller->GetDeskAtIndex(0)->windows(),
              testing::Contains(window));
  if (can_access_desks()) {
    EXPECT_EQ(0, observer.last_desk_state);
    // Return to desk 0 so `SendToDeskAtIndex()` below moves from active desk 0.
    ash::ActivateDesk(desks_controller->GetDeskAtIndex(0));
  } else {
    EXPECT_EQ(0, observer.desk_changed_call_count);
  }

  // 3. Host-initiated desk moves notify allowed clients and stay hidden from
  // denied clients.
  desks_controller->SendToDeskAtIndex(window, 1);
  PostToClientAndWait([]() {});
  EXPECT_THAT(desks_controller->GetDeskAtIndex(1)->windows(),
              testing::Contains(window));
  if (can_access_desks()) {
    EXPECT_EQ(1, observer.last_desk_state);
    ash::ActivateDesk(desks_controller->GetDeskAtIndex(1));
  } else {
    EXPECT_EQ(0, observer.desk_changed_call_count);
  }

  // 4. Client-initiated visible-on-all-workspaces request (`-1` sentinel).
  PostToClientAndWait([&](test::TestClient* client) {
    zaura_surface_move_to_desk(aura_surface.get(), -1);
    wl_display_roundtrip(client->display());
    EXPECT_EQ(0, wl_display_get_error(client->display()));
  });
  EXPECT_EQ(can_access_desks(),
            ash::desks_util::IsWindowVisibleOnAllWorkspaces(window));
  if (can_access_desks()) {
    EXPECT_EQ(-1, observer.last_desk_state);
  } else {
    EXPECT_EQ(0, observer.desk_changed_call_count);
  }

  PostToClientAndWait([&](test::TestClient*) { aura_surface.reset(); });
}

INSTANTIATE_TEST_SUITE_P(All,
                         DeskAccessAuraShellServerTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "Allowed" : "Denied";
                         });

struct MenuPopupObjects {
  std::unique_ptr<wl_surface> wl_surface_obj;
  std::unique_ptr<xdg_surface> xdg_surface_obj;
  std::unique_ptr<xdg_positioner, decltype(&xdg_positioner_destroy)> positioner{
      nullptr, xdg_positioner_destroy};
  std::unique_ptr<xdg_popup, decltype(&xdg_popup_destroy)> popup{
      nullptr, xdg_popup_destroy};
  std::unique_ptr<zaura_popup, decltype(&zaura_popup_destroy)> aura_popup{
      nullptr, zaura_popup_destroy};
  std::unique_ptr<test::TestBuffer> buffer;
};

MenuPopupObjects CreateMappedMenuPopup(test::TestClient* client,
                                       xdg_surface* parent_xdg_surface) {
  MenuPopupObjects objects;
  objects.wl_surface_obj.reset(
      wl_compositor_create_surface(client->globals().compositor.get()));
  objects.xdg_surface_obj.reset(xdg_wm_base_get_xdg_surface(
      client->globals().xdg_wm_base.get(), objects.wl_surface_obj.get()));
  objects.positioner.reset(
      xdg_wm_base_create_positioner(client->globals().xdg_wm_base.get()));
  xdg_positioner_set_size(objects.positioner.get(), 100, 100);
  xdg_positioner_set_anchor_rect(objects.positioner.get(), 0, 0, 10, 10);
  objects.popup.reset(xdg_surface_get_popup(objects.xdg_surface_obj.get(),
                                            parent_xdg_surface,
                                            objects.positioner.get()));
  objects.aura_popup.reset(zaura_shell_get_aura_popup_for_xdg_popup(
      client->globals().aura_shell.get(), objects.popup.get()));
  zaura_popup_set_menu(objects.aura_popup.get());
  wl_surface_commit(objects.wl_surface_obj.get());
  wl_display_roundtrip(client->display());
  EXPECT_EQ(0, wl_display_get_error(client->display()));

  objects.buffer = client->shm_buffer_factory()->CreateBuffer(0, 100, 100);
  wl_surface_attach(objects.wl_surface_obj.get(), objects.buffer->resource(), 0,
                    0);
  wl_surface_commit(objects.wl_surface_obj.get());
  wl_display_roundtrip(client->display());
  EXPECT_EQ(0, wl_display_get_error(client->display()));
  return objects;
}

TEST_F(WaylandAuraShellServerTest, SetMenuParentOnToplevelPostsError) {
  auto keys = SetupClientSurfaces();
  AttachBufferToSurfaces();

  PostToClientAndWait([&](test::TestClient* client) {
    auto* data = client->GetDataAs<ClientData>();
    auto& parent_toplevel = data->test_surfaces_list[0];
    auto menu_popup =
        CreateMappedMenuPopup(client, parent_toplevel.xdg_surface.get());

    std::unique_ptr<wl_surface> toplevel_wl_surface(
        wl_compositor_create_surface(client->globals().compositor.get()));
    std::unique_ptr<xdg_surface> toplevel_xdg_surface(
        xdg_wm_base_get_xdg_surface(client->globals().xdg_wm_base.get(),
                                    toplevel_wl_surface.get()));
    std::unique_ptr<xdg_toplevel> toplevel(
        xdg_surface_get_toplevel(toplevel_xdg_surface.get()));
    std::unique_ptr<zaura_surface> toplevel_aura_surface(
        zaura_shell_get_aura_surface(client->globals().aura_shell.get(),
                                     toplevel_wl_surface.get()));

    // A toplevel can have another toplevel as its parent.
    std::unique_ptr<zaura_surface> parent_aura_surface(
        zaura_shell_get_aura_surface(client->globals().aura_shell.get(),
                                     parent_toplevel.surface.get()));
    zaura_surface_set_parent(toplevel_aura_surface.get(),
                             parent_aura_surface.get(), 0, 0);
    wl_display_roundtrip(client->display());
    EXPECT_EQ(0, wl_display_get_error(client->display()));

    std::unique_ptr<zaura_surface> menu_aura_surface(
        zaura_shell_get_aura_surface(client->globals().aura_shell.get(),
                                     menu_popup.wl_surface_obj.get()));

    // A surface without an application id, such as an X11 tooltip, can have a
    // menu as its parent.
    std::unique_ptr<wl_surface> tooltip_wl_surface(
        wl_compositor_create_surface(client->globals().compositor.get()));
    std::unique_ptr<xdg_surface> tooltip_xdg_surface(
        xdg_wm_base_get_xdg_surface(client->globals().xdg_wm_base.get(),
                                    tooltip_wl_surface.get()));
    std::unique_ptr<xdg_toplevel> tooltip(
        xdg_surface_get_toplevel(tooltip_xdg_surface.get()));
    std::unique_ptr<zaura_surface> tooltip_aura_surface(
        zaura_shell_get_aura_surface(client->globals().aura_shell.get(),
                                     tooltip_wl_surface.get()));
    zaura_surface_set_parent(tooltip_aura_surface.get(),
                             menu_aura_surface.get(), 0, 0);
    wl_display_roundtrip(client->display());
    EXPECT_EQ(0, wl_display_get_error(client->display()));

    // A toplevel with an application id cannot have a menu as its parent.
    xdg_toplevel_set_app_id(toplevel.get(), "toplevel");
    zaura_surface_set_parent(toplevel_aura_surface.get(),
                             menu_aura_surface.get(), 0, 0);
    wl_display_roundtrip(client->display());
    EXPECT_NE(0, wl_display_get_error(client->display()));
    const wl_interface* error_interface = nullptr;
    uint32_t error_id = 0;
    EXPECT_EQ(static_cast<uint32_t>(WL_DISPLAY_ERROR_INVALID_METHOD),
              wl_display_get_protocol_error(client->display(), &error_interface,
                                            &error_id));
  });
}

class WaylandAuraOutputServerTest : public test::WaylandServerTest {
 public:
  struct AuraOutputObserver {
    void Reset() { is_active = false; }
    bool is_active = false;
  };

  WaylandAuraOutputServerTest() = default;
  WaylandAuraOutputServerTest(const WaylandAuraOutputServerTest&) = delete;
  WaylandAuraOutputServerTest& operator=(const WaylandAuraOutputServerTest&) =
      delete;
  ~WaylandAuraOutputServerTest() override = default;

  std::unique_ptr<AuraOutputObserver> SetupAuraOutput(wl_output* output) {
    static constexpr zaura_output_listener kAuraOutputListener = {
        [](void*, struct zaura_output*, uint32_t, uint32_t) {},
        [](void*, struct zaura_output*, uint32_t) {},
        [](void*, struct zaura_output*, uint32_t) {},
        [](void*, struct zaura_output*, int32_t, int32_t, int32_t, int32_t) {},
        [](void*, struct zaura_output*, int32_t) {},
        [](void*, struct zaura_output*, uint32_t, uint32_t) {},
        [](void* data, struct zaura_output* zaura_output) {
          auto* observer = static_cast<AuraOutputObserver*>(data);
          observer->is_active = true;
        }};
    auto observer = std::make_unique<AuraOutputObserver>();
    PostToClientAndWait([&](test::TestClient* client) {
      std::unique_ptr<zaura_output> aura_output(
          zaura_shell_get_aura_output(client->aura_shell(), output));
      zaura_output_add_listener(aura_output.get(), &kAuraOutputListener,
                                observer.get());
      client->globals().aura_outputs.emplace_back(std::move(aura_output));
    });
    return observer;
  }
};

TEST_F(WaylandAuraOutputServerTest, ActiveDisplay) {
  UpdateDisplay("800x600,800x600");
  const auto* screen = display::Screen::Get();
  ASSERT_EQ(2u, screen->GetAllDisplays().size());
  const int64_t primary_id = screen->GetAllDisplays()[0].id();
  const int64_t secondary_id = screen->GetAllDisplays()[1].id();

  wl_output* primary_output = nullptr;
  wl_output* secondary_output = nullptr;
  PostToClientAndWait([&](test::TestClient* client) {
    primary_output = client->globals().outputs[0].get();
    secondary_output = client->globals().outputs[1].get();
  });

  // Create two widgets, one on the primary and the other on the secondary
  // display.
  auto* primary_widget = views::test::TestWidgetBuilder()
                             .SetBounds({{100, 100}, {200, 200}})
                             .BuildOwnedByNativeWidget();
  auto* secondary_widget = views::test::TestWidgetBuilder()
                               .SetBounds({{900, 100}, {200, 200}})
                               .BuildOwnedByNativeWidget();
  ASSERT_EQ(
      screen->GetDisplayNearestWindow(primary_widget->GetNativeWindow()).id(),
      primary_id);
  ASSERT_EQ(
      screen->GetDisplayNearestWindow(secondary_widget->GetNativeWindow()).id(),
      secondary_id);

  // Initialize the aura output extensions and register observers.
  auto primary_observer = SetupAuraOutput(primary_output);
  auto secondary_observer = SetupAuraOutput(secondary_output);
  EXPECT_FALSE(primary_observer->is_active);
  EXPECT_FALSE(secondary_observer->is_active);

  // Activate the widget on the primary display.
  primary_widget->Activate();
  PostToClientAndWait([]() {});
  EXPECT_TRUE(primary_observer->is_active);
  EXPECT_FALSE(secondary_observer->is_active);

  primary_observer->Reset();
  secondary_observer->Reset();

  // Activate the widget on the secondary display.
  secondary_widget->Activate();
  PostToClientAndWait([]() {});
  EXPECT_FALSE(primary_observer->is_active);
  EXPECT_TRUE(secondary_observer->is_active);

  primary_observer->Reset();
  secondary_observer->Reset();

  // Ensure activating the widget on the primary display again correctly
  // re-emits the activate event for the primary output.
  primary_widget->Activate();
  PostToClientAndWait([]() {});
  EXPECT_TRUE(primary_observer->is_active);
  EXPECT_FALSE(secondary_observer->is_active);
}

}  // namespace
}  // namespace exo::wayland
