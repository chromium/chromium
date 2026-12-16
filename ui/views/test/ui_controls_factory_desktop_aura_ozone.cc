// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <memory>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "build/build_config.h"
#include "ui/aura/client/screen_position_client.h"
#include "ui/aura/env.h"
#include "ui/aura/test/aura_test_utils.h"
#include "ui/aura/window_event_dispatcher.h"
#include "ui/aura/window_targeter.h"
#include "ui/base/test/ui_controls.h"
#include "ui/display/screen.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/ozone/public/ozone_platform.h"
#include "ui/ozone/public/ozone_ui_controls_test_helper.h"
#include "ui/views/test/test_desktop_screen_ozone.h"
#include "ui/views/widget/desktop_aura/desktop_window_tree_host_platform.h"

namespace {

ui::OzoneUIControlsTestHelper* g_ozone_ui_controls_test_helper = nullptr;

using ui_controls::DOWN;
using ui_controls::LEFT;
using ui_controls::MIDDLE;
using ui_controls::MouseButton;
using ui_controls::RIGHT;
using ui_controls::UP;

aura::Window* RootWindowForPoint(const gfx::Point& point,
                                 aura::Window* window_hint = nullptr) {
  // Most interactive_ui_tests run inside of the aura_test_helper
  // environment. This means that we can't rely on display::Screen and several
  // other things to work properly. Therefore we hack around this by
  // iterating across the windows owned DesktopWindowTreeHostLinux since this
  // doesn't rely on having a DesktopScreenX11.
  aura::Window::Windows windows =
      views::DesktopWindowTreeHostPlatform::GetAllOpenWindows();
  const auto i = std::ranges::find_if(windows, [point](auto& window) {
    if (window->HasCapture()) {
      return true;
    }
    if (!window->GetBoundsInScreen().Contains(point)) {
      return false;
    }
    if (auto* targeter = window->targeter()) {
      gfx::Point point_in_parent =
          point - window->GetBoundsInScreen().OffsetFromOrigin() +
          window->bounds().OffsetFromOrigin();
      gfx::Rect mouse_rect;
      gfx::Rect touch_rect;
      if (!targeter->GetHitTestRects(window, &mouse_rect, &touch_rect) ||
          !mouse_rect.Contains(point_in_parent)) {
        return false;
      }
    }
    return true;
  });

  // Compare the window we found (if any) and the window hint (again, if any).
  // If there is a hint and a window with capture they had better be the same
  // or the test is trying to do something that can't actually happen.
  aura::Window* const found =
      i != windows.cend() ? (*i)->GetRootWindow() : nullptr;
  aura::Window* const hint =
      window_hint ? window_hint->GetRootWindow() : nullptr;
  if (found && hint && found->HasCapture()) {
    CHECK_EQ(found, hint);
  }
  return hint ? hint : found;
}

}  // namespace

namespace ui_controls {

void EnableUIControls() {
  // TODO(crbug.com/40249511): This gets called twice in some tests.
  // Add DCHECK once these tests are fixed.
  if (!g_ozone_ui_controls_test_helper) {
    g_ozone_ui_controls_test_helper =
        ui::CreateOzoneUIControlsTestHelper().release();
  }
}

bool IsUIControlsEnabled() {
  return g_ozone_ui_controls_test_helper != nullptr;
}

void ResetUIControlsIfEnabled() {
  if (g_ozone_ui_controls_test_helper) {
    g_ozone_ui_controls_test_helper->Reset();
  }
}

// An interface to provide Aura implementation of UI control.
// static
bool SendKeyPress(gfx::NativeWindow window,
                  ui::KeyboardCode key,
                  bool control,
                  bool shift,
                  bool alt,
                  bool command) {
  CHECK(!command, base::NotFatalUntil::M163);  // No command key on Aura
  return SendKeyPressNotifyWhenDone(window, key, control, shift, alt, command,
                                    base::OnceClosure());
}

// static
bool SendKeyPressNotifyWhenDone(gfx::NativeWindow window,
                                ui::KeyboardCode key,
                                bool control,
                                bool shift,
                                bool alt,
                                bool command,
                                base::OnceClosure closure,
                                KeyEventType wait_for) {
  // This doesn't time out if `window` is deleted before the key release events
  // are dispatched, so it's fine to ignore `wait_for` and always wait for key
  // release events.
  CHECK(!command, base::NotFatalUntil::M163);  // No command key on Aura
  return SendKeyEventsNotifyWhenDone(
      window, key, kKeyPress | kKeyRelease, std::move(closure),
      GenerateAcceleratorState(control, shift, alt, command));
}

// static
bool SendKeyEvents(gfx::NativeWindow window,
                   ui::KeyboardCode key,
                   int key_event_types,
                   int accelerator_state) {
  CHECK(!(accelerator_state & kCommand),
        base::NotFatalUntil::M163);  // No command key on Aura
  return SendKeyEventsNotifyWhenDone(window, key, key_event_types,
                                     base::OnceClosure(), accelerator_state);
}

// static
bool SendKeyEventsNotifyWhenDone(gfx::NativeWindow window,
                                 ui::KeyboardCode key,
                                 int key_event_types,
                                 base::OnceClosure closure,
                                 int accelerator_state) {
  CHECK(g_ozone_ui_controls_test_helper, base::NotFatalUntil::M163);
  CHECK(!(accelerator_state & kCommand),
        base::NotFatalUntil::M163);  // No command key on Aura
  aura::WindowTreeHost* host = window->GetHost();
  g_ozone_ui_controls_test_helper->SendKeyEvents(
      host->GetAcceleratedWidget(), key, key_event_types, accelerator_state,
      std::move(closure));
  return true;
}

// static
bool SendMouseMove(int screen_x, int screen_y, gfx::NativeWindow window_hint) {
  return SendMouseMoveNotifyWhenDone(screen_x, screen_y, base::OnceClosure(),
                                     window_hint);
}

// static
bool SendMouseMoveNotifyWhenDone(int screen_x,
                                 int screen_y,
                                 base::OnceClosure task,
                                 gfx::NativeWindow window_hint) {
  if (g_ozone_ui_controls_test_helper->SupportsScreenCoordinates()) {
    window_hint = nullptr;
  }

  gfx::Point screen_location(screen_x, screen_y);
  gfx::Point root_location = screen_location;
  aura::Window* root_window = RootWindowForPoint(screen_location, window_hint);
  if (root_window == nullptr) {
    return true;
  }

  aura::client::ScreenPositionClient* screen_position_client =
      aura::client::GetScreenPositionClient(root_window);
  if (screen_position_client) {
    screen_position_client->ConvertPointFromScreen(root_window, &root_location);
  }

  aura::WindowTreeHost* host = root_window->GetHost();
  gfx::Point root_current_location =
      aura::test::QueryLatestMousePositionRequestInHost(host);
  host->ConvertPixelsToDIP(&root_current_location);

  auto* screen = views::test::TestDesktopScreenOzone::GetInstance();
  CHECK_EQ(screen, display::Screen::Get(), base::NotFatalUntil::M163);
  screen->set_cursor_screen_point(gfx::Point(screen_x, screen_y));

  if (root_location != root_current_location &&
      !g_ozone_ui_controls_test_helper->MustUseUiControlsForMoveCursorTo() &&
      g_ozone_ui_controls_test_helper->ButtonDownMask() == 0) {
    // Move the cursor because EnterNotify/LeaveNotify are generated with the
    // current mouse position as a result of XGrabPointer()
    root_window->MoveCursorTo(root_location);
    g_ozone_ui_controls_test_helper->RunClosureAfterAllPendingUIEvents(
        std::move(task));
    return true;
  }

  g_ozone_ui_controls_test_helper->SendMouseMotionNotifyEvent(
      host->GetAcceleratedWidget(), root_location, screen_location,
      std::move(task));
  return true;
}

// static
bool SendMouseEvents(MouseButton type,
                     int button_state,
                     int accelerator_state,
                     gfx::NativeWindow window_hint) {
  return SendMouseEventsNotifyWhenDone(type, button_state, base::OnceClosure(),
                                       accelerator_state, window_hint);
}

// static
bool SendMouseEventsNotifyWhenDone(MouseButton type,
                                   int button_state,
                                   base::OnceClosure task,
                                   int accelerator_state,
                                   gfx::NativeWindow window_hint) {
  if (g_ozone_ui_controls_test_helper->SupportsScreenCoordinates()) {
    window_hint = nullptr;
  }

  gfx::Point mouse_loc_in_screen =
      aura::Env::GetInstance()->last_mouse_location();
  aura::Window* root_window =
      RootWindowForPoint(mouse_loc_in_screen, window_hint);
  if (root_window == nullptr) {
    // aura's last mouse location can be stale, e.g. when a window is resized
    // under a pointer that doesn't move, which doesn't always generate a motion
    // event on Wayland. Fall back to where the pointer was last moved to.
    mouse_loc_in_screen = display::Screen::Get()->GetCursorScreenPoint();
    root_window = RootWindowForPoint(mouse_loc_in_screen, window_hint);
  }
  if (root_window == nullptr) {
    return true;
  }

  gfx::Point mouse_loc = mouse_loc_in_screen;
  aura::client::ScreenPositionClient* screen_position_client =
      aura::client::GetScreenPositionClient(root_window);
  if (screen_position_client) {
    screen_position_client->ConvertPointFromScreen(root_window, &mouse_loc);
  }

  g_ozone_ui_controls_test_helper->SendMouseEvent(
      root_window->GetHost()->GetAcceleratedWidget(), type, button_state,
      accelerator_state, mouse_loc, mouse_loc_in_screen, std::move(task));
  return true;
}

// static
bool SendMouseClick(MouseButton type, gfx::NativeWindow window_hint) {
  return SendMouseEvents(type, UP | DOWN, ui_controls::kNoAccelerator,
                         window_hint);
}

#if BUILDFLAG(IS_LINUX)
// static
void ForceUseScreenCoordinatesOnce() {
  g_ozone_ui_controls_test_helper->ForceUseScreenCoordinatesOnce();
}
#endif

}  // namespace ui_controls
