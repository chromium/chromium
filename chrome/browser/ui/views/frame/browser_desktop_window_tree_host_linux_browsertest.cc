// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/frame/browser_desktop_window_tree_host_linux.h"

#include "base/command_line.h"
#include "base/test/run_until.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "chrome/browser/ui/exclusive_access/fullscreen_controller.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_frame_view.h"
#include "chrome/browser/ui/views/frame/browser_frame_view_linux.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/browser_widget.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "third_party/skia/include/core/SkRRect.h"
#include "ui/aura/window.h"
#include "ui/aura/window_tree_host_platform.h"
#include "ui/base/models/menu_model.h"
#include "ui/base/ui_base_types.h"
#include "ui/display/display.h"
#include "ui/display/headless/headless_screen_manager.h"
#include "ui/display/screen.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/switches.h"
#include "ui/ozone/public/ozone_switches.h"
#include "ui/platform_window/platform_window.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

namespace {

class BrowserDesktopWindowTreeHostLinuxTest : public InProcessBrowserTest {
 public:
  BrowserDesktopWindowTreeHostLinuxTest() = default;
  BrowserDesktopWindowTreeHostLinuxTest(
      const BrowserDesktopWindowTreeHostLinuxTest&) = delete;
  BrowserDesktopWindowTreeHostLinuxTest& operator=(
      const BrowserDesktopWindowTreeHostLinuxTest&) = delete;
  ~BrowserDesktopWindowTreeHostLinuxTest() override = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    InProcessBrowserTest::SetUpCommandLine(command_line);
    // TODO(crbug.com/574355652) This cannot be reliably tested on X11 because
    // of the browser not being notified about window minimization.
    command_line->AppendSwitchNative(::switches::kOzonePlatform,
                                     ::switches::kHeadless);
    command_line->AppendSwitch(::switches::kHeadless);
  }

  BrowserView* browser_view() {
    return BrowserView::GetBrowserViewForBrowser(browser());
  }

  ui::PlatformWindow* platform_window() {
    auto* host = static_cast<aura::WindowTreeHostPlatform*>(
        browser_view()->GetWidget()->GetNativeWindow()->GetHost());
    return host->platform_window();
  }

  ui::PlatformWindowDelegate* GetPlatformWindowDelegate() {
    return views::DesktopWindowTreeHostPlatform::GetHostForWidget(
        browser_view()
            ->GetWidget()
            ->GetNativeWindow()
            ->GetHost()
            ->GetAcceleratedWidget());
  }
};

}  // namespace

IN_PROC_BROWSER_TEST_F(BrowserDesktopWindowTreeHostLinuxTest,
                       TabFullscreenMinimizeAndRestore) {
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  FullscreenController* fullscreen_controller =
      ExclusiveAccessManager::From(browser())->fullscreen_controller();

  ui_test_utils::FullscreenWaiter waiter(
      browser(), {.browser_fullscreen = false, .tab_fullscreen = true});
  fullscreen_controller->EnterFullscreenModeForTab(
      web_contents->GetPrimaryMainFrame());
  waiter.Wait();

  EXPECT_TRUE(browser_view()->GetWidget()->IsFullscreen());
  EXPECT_TRUE(fullscreen_controller->IsTabFullscreen());
  EXPECT_FALSE(fullscreen_controller->IsFullscreenForBrowser());

  browser_view()->GetWidget()->Minimize();
  EXPECT_TRUE(browser_view()->GetWidget()->IsMinimized());
  EXPECT_TRUE(fullscreen_controller->IsTabFullscreen());
  EXPECT_FALSE(fullscreen_controller->IsFullscreenForBrowser());

  // Restore the window to fullscreen.
  platform_window()->SetFullscreen(true, display::kInvalidDisplayId);
  EXPECT_TRUE(browser_view()->GetWidget()->IsFullscreen());
  EXPECT_TRUE(fullscreen_controller->IsTabFullscreen());
  EXPECT_FALSE(fullscreen_controller->IsFullscreenForBrowser());

  ui_test_utils::FullscreenWaiter exit_waiter(
      browser(), {.browser_fullscreen = false, .tab_fullscreen = false});
  fullscreen_controller->ExitFullscreenModeForTab(web_contents);
  exit_waiter.Wait();
}

IN_PROC_BROWSER_TEST_F(BrowserDesktopWindowTreeHostLinuxTest,
                       TabFullscreenMinimizeAndUnminimizeToNormal) {
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  FullscreenController* fullscreen_controller =
      ExclusiveAccessManager::From(browser())->fullscreen_controller();

  ui_test_utils::FullscreenWaiter waiter(
      browser(), {.browser_fullscreen = false, .tab_fullscreen = true});
  fullscreen_controller->EnterFullscreenModeForTab(
      web_contents->GetPrimaryMainFrame());
  waiter.Wait();

  EXPECT_TRUE(browser_view()->GetWidget()->IsFullscreen());
  EXPECT_TRUE(fullscreen_controller->IsTabFullscreen());

  browser_view()->GetWidget()->Minimize();
  EXPECT_TRUE(browser_view()->GetWidget()->IsMinimized());
  EXPECT_TRUE(fullscreen_controller->IsTabFullscreen());

  // Unminimize to normal show state instead of fullscreen.
  browser_view()->GetWidget()->Restore();
  EXPECT_FALSE(browser_view()->GetWidget()->IsFullscreen());
  EXPECT_FALSE(fullscreen_controller->IsTabFullscreen());
  EXPECT_FALSE(fullscreen_controller->IsFullscreenForBrowser());
}

// Maximized and fullscreen Picture-in-Picture windows have no frame border
// (https://crbug.com/573760545). Some compositors (e.g. Hyprland) maximize
// every window when it maps.
IN_PROC_BROWSER_TEST_F(BrowserDesktopWindowTreeHostLinuxTest,
                       PictureInPictureMaximizedHasNoFrameBorder) {
  BrowserWindowInterface* pip_browser =
      CreateBrowserWindow(BrowserWindowCreateParams::CreateForPictureInPicture(
          "", /*trusted_source=*/false, browser()->GetProfile(),
          /*user_gesture=*/true));
  pip_browser->GetWindow()->Show();
  BrowserView* pip_browser_view =
      BrowserView::GetBrowserViewForBrowser(pip_browser);
  views::Widget* widget = pip_browser_view->GetWidget();
  BrowserFrameView* frame_view =
      pip_browser_view->browser_widget()->GetFrameView();

  auto frame_border_width = [&] {
    return frame_view->width() - frame_view->GetBoundsForClientView().width();
  };
  ASSERT_GT(frame_border_width(), 0);

  // Picture-in-Picture windows can't be maximized by Chrome, but the
  // compositor may still maximize them.
  pip_browser_view->SetCanMaximize(true);
  widget->Maximize();
  ASSERT_TRUE(widget->IsMaximized());
  EXPECT_EQ(frame_border_width(), 0);
  EXPECT_EQ(frame_view->GetBoundsForClientView().x(), 0);

  widget->Restore();
  ASSERT_FALSE(widget->IsMaximized());
  EXPECT_GT(frame_border_width(), 0);

  CloseBrowserSynchronously(pip_browser);
}

// Without client-drawn frame shadows (e.g. on X11 window managers that don't
// support _GTK_FRAME_EXTENTS), classic frames draw a solid border and keep
// their bottom corners square so that rounding the client view doesn't leave
// transparent holes inside the border.
IN_PROC_BROWSER_TEST_F(BrowserDesktopWindowTreeHostLinuxTest,
                       ClassicFrameBottomCornersSquareWithoutFrameShadow) {
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kUseCustomChromeFrame,
                                                  true);
  ASSERT_TRUE(views::Widget::IsWindowCompositingSupported());
  ASSERT_FALSE(platform_window()->CanSetDecorationInsets());

  auto check_frame = [](BrowserFrameView* frame_view) {
    const gfx::RoundedCornersF radii = frame_view->GetWindowRoundedCorners();
    EXPECT_EQ(0, radii.lower_right());
    EXPECT_EQ(0, radii.lower_left());
    const SkRRect clip = frame_view->GetRestoredClipRegion();
    EXPECT_EQ(SkVector::Make(0, 0), clip.radii(SkRRect::kLowerLeft_Corner));
    EXPECT_EQ(SkVector::Make(0, 0), clip.radii(SkRRect::kLowerRight_Corner));
  };

  auto* frame_view = views::AsViewClass<BrowserFrameViewLinux>(
      browser_view()->browser_widget()->GetFrameView());
  ASSERT_TRUE(frame_view);
  EXPECT_GT(frame_view->GetWindowRoundedCorners().upper_left(), 0);
  check_frame(frame_view);

  BrowserWindowInterface* pip_browser =
      CreateBrowserWindow(BrowserWindowCreateParams::CreateForPictureInPicture(
          "", /*trusted_source=*/false, browser()->GetProfile(),
          /*user_gesture=*/true));
  pip_browser->GetWindow()->Show();
  check_frame(BrowserView::GetBrowserViewForBrowser(pip_browser)
                  ->browser_widget()
                  ->GetFrameView());
  CloseBrowserSynchronously(pip_browser);
}

// Bounds exposed through BrowserWindow exclude the parts of the widget that the
// window manager does not treat as part of the window (e.g. client-drawn
// shadows advertised in _GTK_FRAME_EXTENTS on X11).
IN_PROC_BROWSER_TEST_F(BrowserDesktopWindowTreeHostLinuxTest,
                       BoundsExcludeInvisibleFrameInsets) {
  views::Widget* widget = browser_view()->GetWidget();
  ASSERT_FALSE(widget->IsMaximized());
  ASSERT_FALSE(widget->IsFullscreen());

  const auto insets = gfx::Insets::TLBR(19, 22, 25, 22);
  browser_view()->browser_widget()->SetInvisibleFrameInsetsForTesting(insets);

  const gfx::Rect bounds(0, 0, 800, 600);
  browser_view()->SetBounds(bounds);
  EXPECT_EQ(gfx::Rect(-22, -19, 844, 644), widget->GetWindowBoundsInScreen());
  EXPECT_EQ(bounds, browser_view()->GetBounds());
  EXPECT_EQ(bounds, browser_view()->GetRestoredBounds());

  // Moving the widget directly (e.g. by the window manager) is reflected in
  // the window bounds.
  widget->SetBounds(gfx::Rect(100, 50, 644, 544));
  EXPECT_EQ(gfx::Rect(122, 69, 600, 500), browser_view()->GetBounds());
  EXPECT_EQ(gfx::Rect(122, 69, 600, 500), browser_view()->GetRestoredBounds());

  browser_view()->browser_widget()->SetInvisibleFrameInsetsForTesting(
      std::nullopt);
}

// Maximized windows have no invisible frame insets, but their restored bounds
// are converted with the insets of the normal state they were maximized from.
IN_PROC_BROWSER_TEST_F(BrowserDesktopWindowTreeHostLinuxTest,
                       MaximizedBoundsUseRestoredInvisibleFrameInsets) {
  views::Widget* widget = browser_view()->GetWidget();
  const auto insets = gfx::Insets::TLBR(19, 22, 25, 22);
  browser_view()->browser_widget()->SetInvisibleFrameInsetsForTesting(insets);

  const gfx::Rect bounds(100, 50, 800, 600);
  browser_view()->SetBounds(bounds);
  widget->Maximize();
  ASSERT_TRUE(widget->IsMaximized());
  EXPECT_EQ(widget->GetWindowBoundsInScreen(), browser_view()->GetBounds());
  EXPECT_EQ(bounds, browser_view()->GetRestoredBounds());

  // The insets for the normal state may change while the window is maximized,
  // e.g. because X11 window managers mark maximized windows as tiled. The
  // restored bounds still use the insets from before the window was maximized.
  browser_view()->browser_widget()->SetInvisibleFrameInsetsForTesting(
      gfx::Insets(10));
  EXPECT_EQ(widget->GetWindowBoundsInScreen(), browser_view()->GetBounds());
  EXPECT_EQ(bounds, browser_view()->GetRestoredBounds());
  browser_view()->browser_widget()->SetInvisibleFrameInsetsForTesting(insets);

  widget->Restore();
  ASSERT_FALSE(widget->IsMaximized());
  EXPECT_EQ(bounds, browser_view()->GetBounds());
  EXPECT_EQ(bounds, browser_view()->GetRestoredBounds());

  browser_view()->browser_widget()->SetInvisibleFrameInsetsForTesting(
      std::nullopt);
}

// Web-exposed window bounds (window.screenX, window.outerWidth etc.) exclude
// the invisible frame insets too.
IN_PROC_BROWSER_TEST_F(BrowserDesktopWindowTreeHostLinuxTest,
                       WebWindowBoundsExcludeInvisibleFrameInsets) {
  browser_view()->browser_widget()->SetInvisibleFrameInsetsForTesting(
      gfx::Insets::TLBR(19, 22, 25, 22));
  browser_view()->SetBounds(gfx::Rect(100, 50, 800, 600));

  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  constexpr char kScript[] =
      "[screenX, screenY, outerWidth, outerHeight].join(',')";
  EXPECT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(web_contents, kScript) == "100,50,800,600";
  })) << content::EvalJs(web_contents, kScript).ExtractString();

  browser_view()->browser_widget()->SetInvisibleFrameInsetsForTesting(
      std::nullopt);
}

class BrowserDesktopWindowTreeHostLinuxScreenTest
    : public BrowserDesktopWindowTreeHostLinuxTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    BrowserDesktopWindowTreeHostLinuxTest::SetUpCommandLine(command_line);
    // The default headless screen is 1x1, which window.moveTo() and
    // window.resizeTo() clamp to.
    command_line->AppendSwitchASCII(::switches::kOzoneOverrideScreenSize,
                                    "1280,800");
  }
};

// window.moveTo() and window.resizeTo() round-trip through the web-exposed
// window bounds, so they keep the size or origin of the visible window.
IN_PROC_BROWSER_TEST_F(BrowserDesktopWindowTreeHostLinuxScreenTest,
                       MoveToAndResizeToExcludeInvisibleFrameInsets) {
  content::WebContents* opener =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  ASSERT_TRUE(content::ExecJs(
      opener, "window.open('about:blank', '', 'popup,width=300,height=200')"));
  BrowserWindowInterface* popup = browser_created_observer.Wait();
  ASSERT_TRUE(popup);
  BrowserView* popup_view = BrowserView::GetBrowserViewForBrowser(popup);
  content::WebContents* popup_contents =
      popup->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::WaitForLoadStop(popup_contents));

  popup_view->browser_widget()->SetInvisibleFrameInsetsForTesting(
      gfx::Insets::TLBR(19, 22, 25, 22));
  popup_view->SetBounds(gfx::Rect(50, 40, 300, 200));
  ASSERT_EQ(gfx::Rect(50, 40, 300, 200), popup_view->GetBounds());

  ASSERT_TRUE(content::ExecJs(popup_contents, "window.moveTo(60, 70)"));
  EXPECT_TRUE(base::test::RunUntil([&] {
    return popup_view->GetBounds().origin() == gfx::Point(60, 70);
  })) << popup_view->GetBounds().ToString();
  EXPECT_EQ(gfx::Rect(60, 70, 300, 200), popup_view->GetBounds());

  ASSERT_TRUE(content::ExecJs(popup_contents, "window.resizeTo(320, 240)"));
  EXPECT_TRUE(base::test::RunUntil([&] {
    return popup_view->GetBounds().size() == gfx::Size(320, 240);
  })) << popup_view->GetBounds().ToString();
  EXPECT_EQ(gfx::Rect(60, 70, 320, 240), popup_view->GetBounds());

  popup_view->browser_widget()->SetInvisibleFrameInsetsForTesting(std::nullopt);
}

// Exiting cross-screen fullscreen restores the window onto its original
// display even when disconnecting and reconnecting a display on the left
// shifted the original display's origin during fullscreen (crbug.com/40855258).
IN_PROC_BROWSER_TEST_F(BrowserDesktopWindowTreeHostLinuxScreenTest,
                       CrossScreenFullscreenExitAfterDisplayReconnect) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url = embedded_test_server()->GetURL("/simple.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetContentSettingDefaultScope(url, GURL(),
                                      ContentSettingsType::WINDOW_MANAGEMENT,
                                      CONTENT_SETTING_ALLOW);

  display::Screen* screen = display::Screen::Get();
  auto* screen_manager = display::HeadlessScreenManager::Get();

  // Configure Display B at (0, 0) and Display A at (1280, 0), and place the
  // browser window on Display A.
  display::Display display_a = screen->GetPrimaryDisplay();
  display_a.set_bounds(gfx::Rect(1280, 0, 1280, 800));
  display_a.set_work_area(display_a.bounds());
  screen_manager->UpdateDisplay(display_a);
  const display::Display display_b_spec(0, gfx::Rect(0, 0, 1280, 800));
  int64_t display_b_id = screen_manager->AddDisplay(display_b_spec);

  const auto insets = gfx::Insets::TLBR(19, 22, 25, 22);
  browser_view()->browser_widget()->SetInvisibleFrameInsetsForTesting(insets);
  browser_view()->SetBounds(gfx::Rect(1380, 80, 800, 600));
  ASSERT_EQ(display_a.id(),
            screen->GetDisplayMatching(browser_view()->GetBounds()).id());

  // Disconnect Display B: Display A shifts to (0, 0) with a top panel work area
  // inset, and the window manager shifts the window on Display A to match.
  screen_manager->RemoveDisplay(display_b_id);
  display_a.set_bounds(gfx::Rect(0, 0, 1280, 800));
  display_a.set_work_area(gfx::Rect(0, 32, 1280, 768));
  screen_manager->UpdateDisplay(display_a);
  browser_view()->SetBounds(gfx::Rect(100, 80, 800, 600));

  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  FullscreenController* fullscreen_controller =
      ExclusiveAccessManager::From(browser())->fullscreen_controller();

  // Enter fullscreen on Display A while Display B is disconnected.
  {
    ui_test_utils::FullscreenWaiter waiter(
        browser(), {.tab_fullscreen = true, .display_id = display_a.id()});
    fullscreen_controller->EnterFullscreenModeForTab(
        web_contents->GetPrimaryMainFrame(), {display_a.id()});
    waiter.Wait();
  }

  // Reconnect Display B at (0, 0): Display A shifts back to (1280, 0) and the
  // fullscreen window remains on Display A.
  display_b_id = screen_manager->AddDisplay(display_b_spec);
  display_a.set_bounds(gfx::Rect(1280, 0, 1280, 800));
  display_a.set_work_area(display_a.bounds());
  screen_manager->UpdateDisplay(display_a);
  browser_view()->GetWidget()->SetBounds(display_a.bounds());

  // Move fullscreen to Display B, back to Display A, and exit fullscreen.
  {
    ui_test_utils::FullscreenWaiter waiter(
        browser(), {.tab_fullscreen = true, .display_id = display_b_id});
    fullscreen_controller->EnterFullscreenModeForTab(
        web_contents->GetPrimaryMainFrame(), {display_b_id});
    waiter.Wait();
  }
  {
    ui_test_utils::FullscreenWaiter waiter(
        browser(), {.tab_fullscreen = true, .display_id = display_a.id()});
    fullscreen_controller->EnterFullscreenModeForTab(
        web_contents->GetPrimaryMainFrame(), {display_a.id()});
    waiter.Wait();
  }
  {
    ui_test_utils::FullscreenWaiter waiter(browser(),
                                           {.tab_fullscreen = false});
    fullscreen_controller->ExitFullscreenModeForTab(web_contents);
    waiter.Wait();
  }

  EXPECT_EQ(display_a.id(),
            screen->GetDisplayMatching(browser_view()->GetBounds()).id());
  EXPECT_EQ(gfx::Rect(1380, 80, 800, 600), browser_view()->GetBounds());

  browser_view()->browser_widget()->SetInvisibleFrameInsetsForTesting(
      std::nullopt);
}

IN_PROC_BROWSER_TEST_F(BrowserDesktopWindowTreeHostLinuxTest,
                       WmCapabilitiesUpdateFrameAndSystemMenu) {
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kUseCustomChromeFrame,
                                                  true);
  auto* frame_view = views::AsViewClass<BrowserFrameViewLinux>(
      browser_view()->browser_widget()->GetFrameView());
  ASSERT_TRUE(frame_view);

  ui::MenuModel* menu = browser_view()->browser_widget()->GetSystemMenuModel();
  ASSERT_TRUE(menu);
  auto is_menu_item_visible = [menu](int command_id) {
    for (size_t i = 0; i < menu->GetItemCount(); ++i) {
      if (menu->GetCommandIdAt(i) == command_id) {
        return menu->IsVisibleAt(i);
      }
    }
    ADD_FAILURE() << "Command not found in system menu: " << command_id;
    return false;
  };

  EXPECT_TRUE(frame_view->CanMinimize());
  EXPECT_TRUE(frame_view->CanMaximize());
  EXPECT_TRUE(is_menu_item_visible(IDC_MINIMIZE_WINDOW));
  EXPECT_TRUE(is_menu_item_visible(IDC_MAXIMIZE_WINDOW));

  GetPlatformWindowDelegate()->OnWindowManagerCapabilitiesChanged(
      {.window_menu = false,
       .maximize = false,
       .fullscreen = true,
       .minimize = false});

  EXPECT_FALSE(frame_view->CanMinimize());
  EXPECT_FALSE(frame_view->CanMaximize());
  EXPECT_FALSE(is_menu_item_visible(IDC_MINIMIZE_WINDOW));
  EXPECT_FALSE(is_menu_item_visible(IDC_MAXIMIZE_WINDOW));

  GetPlatformWindowDelegate()->OnWindowManagerCapabilitiesChanged(
      ui::WindowManagerCapabilities{});

  EXPECT_TRUE(frame_view->CanMinimize());
  EXPECT_TRUE(frame_view->CanMaximize());
  EXPECT_TRUE(is_menu_item_visible(IDC_MINIMIZE_WINDOW));
  EXPECT_TRUE(is_menu_item_visible(IDC_MAXIMIZE_WINDOW));
}
