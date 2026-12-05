// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/shell.h"
#include "ash/wm/window_state.h"
#include "ash/wm/wm_event.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/views/frame/browser_native_widget_ash.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "content/public/test/browser_test.h"
#include "ui/base/mojom/window_show_state.mojom.h"
#include "ui/decoration/highlight_border.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"
#include "ui/wm/core/decoration_controller.h"

namespace {

class BrowserTestParam : public InProcessBrowserTest,
                         public testing::WithParamInterface<bool> {
 public:
  BrowserTestParam() { set_exit_when_last_browser_closes(false); }

  BrowserTestParam(const BrowserTestParam&) = delete;
  BrowserTestParam& operator=(const BrowserTestParam&) = delete;

  ~BrowserTestParam() override = default;

  bool CreateV1App() { return GetParam(); }
};

}  // namespace

// Test that in Chrome OS, for app browser (v1app) windows, the auto management
// logic is disabled while for tabbed browser windows, it is enabled.
IN_PROC_BROWSER_TEST_P(BrowserTestParam,
                       TabbedOrAppBrowserWindowAutoManagementTest) {
  Profile* profile = browser()->GetProfile();
  // Default |browser()| is not used by this test.
  CloseBrowserSynchronously(browser());

  // Open a new browser window (app or tabbed depending on a parameter).
  bool is_test_app = CreateV1App();
  auto create_params = [profile, is_test_app]() {
    return is_test_app ? BrowserWindowCreateParams::CreateForApp(
                             "test_browser_app", /*trusted_source=*/true,
                             gfx::Rect(), profile,
                             /*user_gesture=*/true)
                       : BrowserWindowCreateParams(profile,
                                                   /*from_user_gesture=*/true);
  };
  gfx::Rect original_bounds(gfx::Rect(150, 250, 510, 150));
  BrowserWindowCreateParams params = create_params();
  params.initial_show_state = ui::mojom::WindowShowState::kNormal;
  params.initial_bounds = original_bounds;
  BrowserWindowInterface* browser =
      CreateBrowserWindowForTesting(std::move(params));
  browser->GetWindow()->Show();

  // The bounds passed via |initial_bounds| should be respected regardless of
  // the window type.
  EXPECT_EQ(original_bounds, browser->GetWindow()->GetBounds());

  // Close the browser and re-create the browser window with the same app name.
  // Don't provide initial bounds. The bounds should have been saved, but for
  // tabbed windows, the position should be auto-managed.
  CloseBrowserSynchronously(browser);
  BrowserWindowCreateParams params2 = create_params();
  params2.initial_show_state = ui::mojom::WindowShowState::kNormal;
  params2.initial_bounds = gfx::Rect();
  browser = CreateBrowserWindowForTesting(std::move(params2));
  browser->GetWindow()->Show();

  // For tabbed browser window, it will be centered to work area by auto window
  // management logic; for app browser window, it will remain the given bounds.
  gfx::Rect expectation = original_bounds;
  if (!is_test_app) {
    expectation =
        display::Screen::Get()
            ->GetDisplayNearestPoint(browser->GetWindow()->GetBounds().origin())
            .work_area();
    expectation.ClampToCenteredSize(original_bounds.size());
    expectation.set_y(original_bounds.y());
  }

  EXPECT_EQ(expectation, browser->GetWindow()->GetBounds())
      << (is_test_app ? "for app window" : "for tabbed browser window");
}

using BrowserFrameAshTest = InProcessBrowserTest;

// Tests that the correct bounds are being saved when a snapped window is
// closed.
IN_PROC_BROWSER_TEST_F(BrowserFrameAshTest, SnappedWindowSaveBounds) {
  auto* profile = browser()->GetProfile();

  // Get the params using the same profile.
  BrowserWindowInterface* browser = CreateBrowser(profile);
  aura::Window* window = browser->GetWindow()->GetNativeWindow();
  const gfx::Rect restored_bounds(600, 600);
  window->SetBounds(restored_bounds);

  // Snap the window to the left.
  const ash::WindowSnapWMEvent left_snap_event(ash::WM_EVENT_SNAP_PRIMARY);
  ash::WindowState::Get(window)->OnWMEvent(&left_snap_event);
  const gfx::Size snapped_size = window->GetBoundsInScreen().size();

  ui_test_utils::BrowserDestroyedObserver observer(browser);
  browser->GetWindow()->Close();
  observer.Wait();

  // Recreate the browser window. Test that the bounds are the same as the
  // snapped size (position has been shifted by the ash auto window positioner).
  BrowserWindowInterface* new_browser = CreateBrowser(profile);
  new_browser->GetWindow()->Show();
  aura::Window* new_window = new_browser->GetWindow()->GetNativeWindow();
  EXPECT_EQ(snapped_size, new_window->GetBoundsInScreen().size());
}

// Tests that a browser window displays a highlight border with `kHalfInsets`
// when restored, and hides it when maximized or fullscreen.
IN_PROC_BROWSER_TEST_F(BrowserFrameAshTest, HighlightBorder) {
  aura::Window* window = browser()->GetWindow()->GetNativeWindow();
  views::Widget* widget = views::Widget::GetWidgetForNativeWindow(window);
  ASSERT_FALSE(widget->IsMaximized());

  wm::DecorationController* decoration_controller =
      ash::Shell::Get()->decoration_controller();
  EXPECT_TRUE(decoration_controller->IsHighlightBorderVisibleForWindow(window));
  const ui::decoration::HighlightBorder* highlight_border =
      wm::DecorationController::GetHighlightBorderForWindow(window);
  ASSERT_TRUE(highlight_border);
  EXPECT_EQ(ui::decoration::HighlightBorder::InsetsType::kHalfInsets,
            highlight_border->insets_type());

  widget->Maximize();
  EXPECT_FALSE(
      decoration_controller->IsHighlightBorderVisibleForWindow(window));

  widget->Restore();
  EXPECT_TRUE(decoration_controller->IsHighlightBorderVisibleForWindow(window));

  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  EXPECT_FALSE(
      decoration_controller->IsHighlightBorderVisibleForWindow(window));

  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  EXPECT_TRUE(decoration_controller->IsHighlightBorderVisibleForWindow(window));
}

INSTANTIATE_TEST_SUITE_P(BrowserTestTabbedOrApp,
                         BrowserTestParam,
                         testing::Bool());
