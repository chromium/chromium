// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/renderer_context_menu/render_view_context_menu.h"
#include "chrome/browser/ui/accelerator_utils.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "chrome/browser/ui/exclusive_access/fullscreen_controller.h"
#include "chrome/browser/ui/toolbar/app_menu_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/base_window.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/test/ui_controls.h"
#include "ui/display/screen.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/gfx/geometry/point.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/view.h"
#include "ui/views/view_observer.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chromeos/constants/chromeos_features.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "ui/base/test/scoped_fake_nswindow_fullscreen.h"
#endif

namespace {
class ViewBoundsChangeWaiter : public views::ViewObserver {
 public:
  explicit ViewBoundsChangeWaiter(views::View* view) {
    observation_.Observe(view);
  }
  ViewBoundsChangeWaiter(const ViewBoundsChangeWaiter&) = delete;
  ViewBoundsChangeWaiter& operator=(const ViewBoundsChangeWaiter&) = delete;

  void Wait() { run_loop_.Run(); }

 private:
  void OnViewBoundsChanged(views::View* view) override { run_loop_.Quit(); }
  base::RunLoop run_loop_;
  base::ScopedObservation<views::View, views::ViewObserver> observation_{this};
};

views::Button* FindButtonByTooltip(views::View* root,
                                   std::u16string_view tooltip) {
  if (auto* button = views::AsViewClass<views::Button>(root);
      button && button->GetTooltipText() == tooltip) {
    return button;
  }
  for (views::View* child : root->children()) {
    if (views::Button* found = FindButtonByTooltip(child, tooltip)) {
      return found;
    }
  }
  return nullptr;
}
}  // namespace

// Tests for Chrome Menu - Fullscreen manual test cases.
class AppMenuFullscreenInteractiveTest : public InteractiveBrowserTest {
 public:
  AppMenuFullscreenInteractiveTest() = default;
  ~AppMenuFullscreenInteractiveTest() override = default;
  AppMenuFullscreenInteractiveTest(const AppMenuFullscreenInteractiveTest&) =
      delete;
  void operator=(const AppMenuFullscreenInteractiveTest&) = delete;

  void SetUp() override {
    set_open_about_blank_on_browser_launch(true);
    InteractiveBrowserTest::SetUp();
  }

  void SetUpOnMainThread() override {
    InteractiveBrowserTest::SetUpOnMainThread();
#if BUILDFLAG(IS_MAC)
    // SendAccelerator or ui_controls::SendKeyPress doesn't support fn key on
    // Mac, that the default fullscreen hotkey wouldn't work.
    // TODO: When SendAccelerator fixed on mac, remove this hard coded key.
    fullscreen_accelerator_ =
        ui::Accelerator(ui::VKEY_F, ui::EF_COMMAND_DOWN | ui::EF_CONTROL_DOWN);
#else
    AcceleratorProviderForBrowser(browser())
        ->GetAcceleratorForCommandId(IDC_FULLSCREEN, &fullscreen_accelerator_);
#endif
    AcceleratorProviderForBrowser(browser())
        ->GetAcceleratorForCommandId(IDC_CLOSE_TAB, &close_tab_accelerator_);
  }

 protected:
  ui::Accelerator fullscreen_accelerator_;
  ui::Accelerator close_tab_accelerator_;

  auto CreateFullscreenWaiter(
      std::unique_ptr<ui_test_utils::FullscreenWaiter>& out,
      bool is_fullscreen) {
    return Do(base::BindOnce(
        [](std::unique_ptr<ui_test_utils::FullscreenWaiter>& out,
           bool is_fullscreen, BrowserWindowInterface* browser) {
          out = std::make_unique<ui_test_utils::FullscreenWaiter>(
              browser, ui_test_utils::FullscreenWaiter::Expectation{
                           .browser_fullscreen = is_fullscreen});
        },
        std::ref(out), is_fullscreen, browser()));
  }

  auto CheckFullscreenForBrowser(
      std::unique_ptr<ui_test_utils::FullscreenWaiter>& waiter,
      bool is_fullscreen) {
    return CheckView(
        kBrowserViewElementId,
        base::BindOnce(
            [](std::unique_ptr<ui_test_utils::FullscreenWaiter>& waiter,
               bool is_fullscreen, BrowserWindowInterface* browser,
               views::View* browser_view) {
              auto* fullscreen_controller =
                  ExclusiveAccessManager::From(browser)
                      ->fullscreen_controller();

              // Wait for fullscreen transition complete.
              // Fullscreen transition is an async process on Mac, which
              // browser_window->IsFullscreen() might changed before transition
              // completed.
              // TODO(hidehiko): investigate a way to simplify the async
              // fullscreen handling.
              if (fullscreen_controller->IsControllerInitiatedFullscreen() !=
                  is_fullscreen) {
                waiter->Wait();
              }
              if (fullscreen_controller->IsControllerInitiatedFullscreen() !=
                  is_fullscreen) {
                return false;
              }

      // In immersive fullscreen on macOS, some of the UI lives in a
      // separate OS-managed window, so the browser window is not the
      // exact size of the screen.
#if !BUILDFLAG(IS_MAC)
              if (is_fullscreen) {
                do {
                  auto display =
                      display::Screen::Get()->GetDisplayNearestWindow(
                          browser->GetWindow()->GetNativeWindow());
                  auto display_size = display.bounds().size();
                  auto workarea_size = display.work_area().size();
                  auto window_size = browser->GetWindow()->GetBounds().size();
                  DLOG(INFO) << "display_size = " << display_size.ToString()
                             << " workspace_size = " << workarea_size.ToString()
                             << " window_size = " << window_size.ToString();
                  if (display_size == window_size ||
                      workarea_size == window_size) {
                    return true;
                  }

                  ViewBoundsChangeWaiter(browser_view).Wait();
                } while (true);
              }
#endif  // !BUILDFLAG(IS_MAC)

              return true;
            },
            std::ref(waiter), is_fullscreen, browser()));
  }

 private:
#if BUILDFLAG(IS_MAC)
  // Fake the macOS fullscreen transition, as real AppKit Space transitions can
  // hang or fail on bots.
  ui::test::ScopedFakeNSWindowFullscreen fake_fullscreen_;
#endif
};

// Check Toggle Fullscreen
IN_PROC_BROWSER_TEST_F(AppMenuFullscreenInteractiveTest, ToggleFullscreen) {
  std::unique_ptr<ui_test_utils::FullscreenWaiter> waiter1, waiter2;

  RunTestSequence(
      // P1. Launch Chrome
      // P2. Hit F11/⌘-Ctrl-F/Full screen button
      CreateFullscreenWaiter(waiter1, true),
      SendAccelerator(kBrowserViewElementId, fullscreen_accelerator_),
      // V2. Make sure chrome is in full screen mode
      CheckFullscreenForBrowser(waiter1, true),
      // P3. Hit F11/⌘-Ctrl-F/Full screen button again
      CreateFullscreenWaiter(waiter2, false),
      SendAccelerator(kBrowserViewElementId, fullscreen_accelerator_),
      // V3. Chrome should exit the full screen upon hitting F11 again when in
      // the full screen mode.
      CheckFullscreenForBrowser(waiter2, false));
}

// Check Full screen Notification
// The original manual test doesn't work on ChromeOS. Mac doesn't show the
// notification for browser fullscreen (crbug.com/550580148).
#if !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_F(AppMenuFullscreenInteractiveTest, Notification) {
  std::unique_ptr<ui_test_utils::FullscreenWaiter> waiter1;

  RunTestSequence(
      // 1. Launch Chrome
      // 2. Hit F11/⌘-Ctrl-F/Full screen button
      CreateFullscreenWaiter(waiter1, true),
      SendAccelerator(kBrowserViewElementId, fullscreen_accelerator_),
      // 3. Verify the notification shown on the top in the full screen mode.
      CheckFullscreenForBrowser(waiter1, true),
      InAnyContext(WaitForShow(kExclusiveAccessBubbleViewElementId)));
}
#endif

// Check Context menu in full screen mode
IN_PROC_BROWSER_TEST_F(AppMenuFullscreenInteractiveTest, ContextMenu) {
  std::unique_ptr<ui_test_utils::FullscreenWaiter> waiter1, waiter2;
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kPrimaryTabId);
  RunTestSequence(
      // 1. Wait for the default page to load.
      InstrumentTab(kPrimaryTabId),
      // 2. Hit F11/⌘-Ctrl-F/Full screen button
      CreateFullscreenWaiter(waiter1, true),
      SendAccelerator(kBrowserViewElementId, fullscreen_accelerator_),
      // 3. Make sure the chrome window is in full screen mode
      CheckFullscreenForBrowser(waiter1, true),
      // 4. Right click anywhere on the page to open the context menu. This
      // chooses the center of the browser window, which is fine.
      CreateFullscreenWaiter(waiter2, false),
      MoveMouseTo(kBrowserViewElementId),
      // 5. Make sure context menu is displayed correctly at the expected
      // location when chrome is in full screen mode.
      ClickMouse(ui_controls::RIGHT),
      InAnyContext(
          SelectMenuItem(RenderViewContextMenu::kExitFullscreenMenuItem)),
      CheckFullscreenForBrowser(waiter2, false));
}

// Check Closing the tab in full screen mode
IN_PROC_BROWSER_TEST_F(AppMenuFullscreenInteractiveTest, ClosingTab) {
  std::unique_ptr<ui_test_utils::FullscreenWaiter> waiter1, waiter2;
  RunTestSequence(
      // 1. Launch Chrome and navigate to few web pages.
      PressButton(kNewTabButtonElementId),
      // 2. Hit F11/⌘-Ctrl-F/Full screen button
      CreateFullscreenWaiter(waiter1, true),
      SendAccelerator(kBrowserViewElementId, fullscreen_accelerator_),
      CheckFullscreenForBrowser(waiter1, true),
      // 3. Hit Ctrl+W / Ctrl+F4 [Windows & Linux], ⌘-W [Mac], Ctrl+W [CrOS]
      // when chrome is in the full screen mode. Current tab should be closed
      CreateFullscreenWaiter(waiter2, true),
      SendAccelerator(kBrowserViewElementId, close_tab_accelerator_),
      // Chrome should not exit full screen mode when you close a tab in full
      // screen mode.
      CheckFullscreenForBrowser(waiter2, true));
}

class AppMenuFullscreenButtonInteractiveTest
    : public AppMenuFullscreenInteractiveTest,
      public testing::WithParamInterface<bool> {
 public:
  AppMenuFullscreenButtonInteractiveTest() {
    std::vector<base::test::FeatureRef> enabled_features;
    std::vector<base::test::FeatureRef> disabled_features;
    if (GetParam()) {
      enabled_features.push_back(features::kAppMenuGlowUp);
    } else {
      disabled_features.push_back(features::kAppMenuGlowUp);
    }
#if BUILDFLAG(IS_CHROMEOS)
    // Rounded windows change the frame's minimum height when entering
    // fullscreen, triggering synchronous Widget::OnSizeConstraintsChanged().
    enabled_features.push_back(
        chromeos::features::kFeatureManagementRoundedWindows);
#endif
    scoped_feature_list_.InitWithFeatures(enabled_features, disabled_features);
  }
  ~AppMenuFullscreenButtonInteractiveTest() override = default;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(,
                         AppMenuFullscreenButtonInteractiveTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& param) {
                           return param.param ? "GlowUpEnabled"
                                              : "GlowUpDisabled";
                         });

// Regression test for b/576555601: clicking the full screen button in the app
// menu enters fullscreen and closes the menu while MenuController defers
// MenuRunnerImpl destruction on the stack.
IN_PROC_BROWSER_TEST_P(AppMenuFullscreenButtonInteractiveTest,
                       ToggleFullscreenFromMenuButton) {
  static constexpr char kFullscreenButtonName[] = "FullscreenButton";
  const std::u16string fullscreen_tooltip =
      l10n_util::GetStringUTF16(IDS_ACCNAME_FULLSCREEN);
  std::unique_ptr<ui_test_utils::FullscreenWaiter> waiter1, waiter2;

  RunTestSequence(
      CreateFullscreenWaiter(waiter1, true),
      PressButton(kToolbarAppMenuButtonElementId),
      NameViewRelative(AppMenuModel::kIncognitoMenuItem, kFullscreenButtonName,
                       [fullscreen_tooltip](views::View* menu_item) {
                         return FindButtonByTooltip(
                             menu_item->GetWidget()->GetRootView(),
                             fullscreen_tooltip);
                       }),
      ScrollIntoView(kFullscreenButtonName),
      WithView(kFullscreenButtonName,
               [](views::Button* button) {
                 views::Widget* menu_widget = button->GetWidget();
                 menu_widget->LayoutRootViewIfNecessary();
                 const gfx::Point point_in_screen =
                     button->GetBoundsInScreen().CenterPoint();
                 gfx::Point point_in_menu = point_in_screen;
                 views::View::ConvertPointFromScreen(menu_widget->GetRootView(),
                                                     &point_in_menu);
                 ui::MouseEvent press_event(
                     ui::EventType::kMousePressed, point_in_menu,
                     point_in_screen, base::TimeTicks(),
                     ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
                 menu_widget->OnMouseEvent(&press_event);
                 ui::MouseEvent release_event(
                     ui::EventType::kMouseReleased, point_in_menu,
                     point_in_screen, base::TimeTicks(),
                     ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
                 menu_widget->OnMouseEvent(&release_event);
               })
          .SetMustRemainVisible(false),
      CheckFullscreenForBrowser(waiter1, true),
      CreateFullscreenWaiter(waiter2, false),
      Do([this]() { chrome::ExecuteCommand(browser(), IDC_FULLSCREEN); }),
      CheckFullscreenForBrowser(waiter2, false));
}
