// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/frame/browser_view.h"

#include <memory>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/string_util.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_context.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "chrome/browser/ui/exclusive_access/fullscreen_controller.h"
#include "chrome/browser/ui/focus/browser_focus_controller.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/omnibox_view.h"
#include "chrome/browser/ui/tab_modal_confirm_dialog.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/base_tab_strip_region_view.h"
#include "chrome/browser/ui/views/frame/contents_web_view.h"
#include "chrome/browser/ui/views/frame/multi_contents_view.h"
#include "chrome/browser/ui/views/frame/tab_strip_region_view.h"
#include "chrome/browser/ui/views/frame/top_container_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/ui/views/tab_modal_confirm_dialog_views.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_collection_controller.h"
#include "chrome/browser/ui/views/tabs/common/tab_view.h"
#include "chrome/browser/ui/views/tabs/tab.h"
#include "chrome/browser/ui/views/tabs/tab/tab_close_button.h"
#include "chrome/browser/ui/views/tabs/tab_strip.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/views/toolbar/webui_test_utils.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/test/base/chrome_test_path_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/history/core/test/history_service_test_util.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/clipboard_buffer.h"
#include "ui/base/clipboard/test/clipboard_test_util.h"
#include "ui/base/clipboard/test/test_clipboard.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/ozone_buildflags.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/ui_base_features.h"
#include "ui/ozone/public/ozone_platform.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/bubble/bubble_dialog_model_host.h"
#include "ui/views/buildflags.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/test/ax_event_counter.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/test/widget_activation_waiter.h"
#include "ui/views/widget/native_widget_delegate.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "url/url_constants.h"

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/ui/browser_commands_mac.h"
#include "chrome/browser/ui/view_ids.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/test/scoped_fake_nswindow_fullscreen.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_features.h"
#include "ash/wm/window_pin_util.h"
#include "chrome/browser/ash/boca/on_task/on_task_locked_controller.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/animation/browser_animation_controller.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_command_controller.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/chromeos/locked_state/locked_state_controller.h"
#include "chrome/browser/ui/tabs/organizer/organizer_panel_controller.h"
#include "chrome/browser/ui/tabs/organizer/organizer_panel_utils.h"
#include "chrome/browser/ui/views/animations/organizer_panel_animations.h"
#include "chrome/browser/ui/views/bubble/webui_bubble_dialog_view.h"
#include "chrome/browser/ui/views/bubble/webui_bubble_manager.h"
#include "chrome/browser/ui/views/frame/multi_contents_background_view.h"
#include "chrome/browser/ui/views/frame/multi_contents_drop_target_view.h"
#include "chrome/browser/ui/views/frame/multi_contents_view_drop_target_controller.h"
#include "chrome/browser/ui/views/interaction/browser_elements_views.h"
#include "chrome/browser/ui/views/tab_search_bubble_host.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_wrapper.h"
#include "chrome/common/chrome_features.h"
#include "content/public/common/drop_data.h"
#include "ui/actions/actions.h"
#include "ui/base/clipboard/clipboard_url_info.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/animation_test_api.h"
#endif

using views::FocusManager;

namespace {

class BrowserViewTest : public InProcessBrowserTest {
 public:
  BrowserViewTest() : ax_observer_(views::AXUpdateNotifier::Get()) {}
  ~BrowserViewTest() override = default;
  BrowserViewTest(const BrowserViewTest&) = delete;
  BrowserViewTest& operator=(const BrowserViewTest&) = delete;

  BrowserView* browser_view() {
    return BrowserView::GetBrowserViewForBrowser(browser());
  }

  void SetUpOnMainThread() override {
#if BUILDFLAG(IS_MAC)
    chrome::SetAlwaysShowToolbarInFullscreenForTesting(browser(), true);
    // Ensure that the browser window is activated. BrowserView::Show calls
    // into BridgedNativeWidgetImpl::SetVisibilityState and makeKeyAndOrderFront
    // there somehow does not change the window's key status on bot.
    ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
#endif
  }

  void TearDownOnMainThread() override {
#if BUILDFLAG(IS_MAC)
    chrome::SetAlwaysShowToolbarInFullscreenForTesting(browser(), true);
#endif
  }

 protected:
  views::test::AXEventCounter ax_observer_;
};

}  // namespace

IN_PROC_BROWSER_TEST_F(BrowserViewTest, FullscreenClearsFocus) {
  if (features::IsWebUILocationBarEnabled()) {
    GTEST_SKIP() << "Not applicable when WebUILocationBar is enabled.";
  }
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  LocationBar* location_bar = browser_view->GetLocationBar();
  ASSERT_TRUE(location_bar);

  // Focus starts in the location bar or one of its children.
  EXPECT_TRUE(location_bar->IsFocusWithin());

  // Enter into fullscreen mode.
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  EXPECT_TRUE(browser_view->IsFullscreen());

  // Focus is released from the location bar.
  EXPECT_FALSE(location_bar->IsFocusWithin());
}

// Test that the view tree order is preserved after entering and exiting
// immersive fullscreen. Immersive fullscreen is only supported on ChromeOS and
// MacOS at this point in time.
#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_F(BrowserViewTest, ImmersiveFullscreenViewTreeOrder) {
#if BUILDFLAG(IS_MAC)
  ui::test::ScopedFakeNSWindowFullscreen fake_fullscreen;
#endif
  auto* const immersive_mode_controller =
      ImmersiveModeController::From(browser());
  ASSERT_TRUE(immersive_mode_controller);

  BrowserView* view = browser_view();
  std::vector<views::View*> children_before;
  for (const auto& child : view->children()) {
    children_before.push_back(child);
  }

  // Enter immersive fullscreen.
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  EXPECT_TRUE(immersive_mode_controller->IsEnabled());

  // Exit immersive fullscreen.
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  EXPECT_FALSE(immersive_mode_controller->IsEnabled());

  std::vector<views::View*> children_after;
  for (const auto& child : view->children()) {
    children_after.push_back(child);
  }

  EXPECT_EQ(children_before, children_after);
}
#endif

#if BUILDFLAG(IS_MAC)
// Test that holding Esc correctly exits fullscreen when focus is on the native
// browser UI.
IN_PROC_BROWSER_TEST_F(BrowserViewTest,
                       PressAndHoldEscExitsFullscreenWithNativeFocus) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("about:blank")));
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  ASSERT_TRUE(browser_view()->IsFullscreen());
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  // When fullscreening a window that is displaying the NTP, focus can remain on
  // the native window container (the RootView) rather than the
  // RenderWidgetHostView. This prevents the 'Esc' keypress from being handled
  // by the WebContents delegate and instead causes it to be routed through the
  // FocusManager's accelerator system (as IDC_CLOSE_FIND_OR_STOP). We use
  // ProcessAccelerator here to specifically verify that our fix in the native
  // accelerator path correctly catches this event and triggers the
  // ExclusiveAccessManager.
  ui::Accelerator escape_accelerator(ui::VKEY_ESCAPE, ui::EF_NONE);
  browser_view()->GetFocusManager()->ProcessAccelerator(escape_accelerator);

  // Hold for kHoldEscapeTime plus a buffer to ensure the timer fires, and then
  // release.
  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, run_loop.QuitClosure(), base::Milliseconds(2000));
  run_loop.Run();
  ui::Accelerator escape_released(ui::VKEY_ESCAPE, ui::EF_NONE);
  escape_released.set_key_state(ui::Accelerator::KeyState::RELEASED);
  browser_view()->GetFocusManager()->ProcessAccelerator(escape_released);

  ui_test_utils::FullscreenWaiter(
      browser(), ui_test_utils::FullscreenWaiter::kNoFullscreen)
      .Wait();

  EXPECT_FALSE(browser_view()->IsFullscreen());
}

// Test that a quick tap of Esc does NOT exit fullscreen when focus is on the
// native browser UI. This verifies that the release accelerator correctly
// stops the fullscreen exit timer.
IN_PROC_BROWSER_TEST_F(BrowserViewTest,
                       QuickTapEscDoesNotExitFullscreenWithNativeFocus) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("about:blank")));
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  ASSERT_TRUE(browser_view()->IsFullscreen());
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  // Simulate a quick press and release of 'Esc'.
  ui::Accelerator escape_accelerator(ui::VKEY_ESCAPE, ui::EF_NONE);
  browser_view()->GetFocusManager()->ProcessAccelerator(escape_accelerator);

  ui::Accelerator escape_released(ui::VKEY_ESCAPE, ui::EF_NONE);
  escape_released.set_key_state(ui::Accelerator::KeyState::RELEASED);
  browser_view()->GetFocusManager()->ProcessAccelerator(escape_released);

  // Wait for longer than kHoldEscapeTime (1500ms) to ensure it doesn't exit.
  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, run_loop.QuitClosure(), base::Milliseconds(2000));
  run_loop.Run();

  EXPECT_TRUE(browser_view()->IsFullscreen());
}

// Test that a paste command executed for a browser window that is not active is
// not delivered to another, active browser window.
IN_PROC_BROWSER_TEST_F(BrowserViewTest, PasteInInactiveWindowIsDropped) {
  if (features::IsWebUILocationBarEnabled()) {
    GTEST_SKIP() << "Not applicable when WebUILocationBar is enabled.";
  }
  BrowserWindowInterface* inactive_browser = browser();
  BrowserWindowInterface* active_browser =
      CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(active_browser));
  ASSERT_FALSE(
      BrowserView::GetBrowserViewForBrowser(inactive_browser)->IsActive());

  chrome::FocusLocationBar(active_browser);
  ASSERT_TRUE(ui_test_utils::IsViewFocused(active_browser, VIEW_ID_OMNIBOX));
  OmniboxView* omnibox = BrowserView::GetBrowserViewForBrowser(active_browser)
                             ->GetLocationBar()
                             ->GetOmniboxView();
  const std::u16string original_text = omnibox->GetText();

  constexpr char16_t kClipboardText[] = u"pasted";
  {
    ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kCopyPaste);
    writer.WriteText(kClipboardText);
  }

  // Paste for the inactive window first. This must be dropped rather than
  // forwarded to the omnibox of the active window.
  chrome::ExecuteCommand(inactive_browser, IDC_PASTE);
  // Paste for the active window, which should be delivered to its omnibox.
  EXPECT_TRUE(chrome::ExecuteCommand(active_browser, IDC_PASTE));

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return omnibox->GetText() != original_text; }));

  // If the first paste had been forwarded, the text would have been pasted
  // twice.
  EXPECT_EQ(kClipboardText, omnibox->GetText());
}
#endif  // BUILDFLAG(IS_MAC)

// Test whether the top view including toolbar and tab strip shows up or hides
// correctly in browser fullscreen mode.
#if BUILDFLAG(IS_MAC)
// TODO(crbug.com/523216992): Re-enable this test.
#define MAYBE_BrowserFullscreenShowTopView DISABLED_BrowserFullscreenShowTopView
#else
#define MAYBE_BrowserFullscreenShowTopView BrowserFullscreenShowTopView
#endif
IN_PROC_BROWSER_TEST_F(BrowserViewTest, MAYBE_BrowserFullscreenShowTopView) {
  BrowserView* const browser_view =
      BrowserView::GetBrowserViewForBrowser(browser());

  // The top view should always show up in regular mode.
  EXPECT_FALSE(browser_view->IsFullscreen());
  EXPECT_TRUE(browser_view->GetTabStripVisible());

  // Enter into fullscreen mode.
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  EXPECT_TRUE(browser_view->IsFullscreen());

  bool top_view_in_browser_fullscreen = false;
#if BUILDFLAG(IS_MAC)
  // The top view should show up by default.
  EXPECT_TRUE(browser_view->GetTabStripVisible());
  // The 'Always Show Bookmarks Bar' should be enabled.
  EXPECT_TRUE(chrome::IsCommandEnabled(browser(), IDC_SHOW_BOOKMARK_BAR));

  // Return back to normal mode and toggle to not show the top view in full
  // screen mode.
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  EXPECT_FALSE(browser_view->IsFullscreen());
  // Disable 'Always Show Toolbar in Full Screen'.
  chrome::SetAlwaysShowToolbarInFullscreenForTesting(browser(), false);

  // While back to fullscreen mode, the top view no longer shows up.
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  EXPECT_TRUE(browser_view->IsFullscreen());
  EXPECT_FALSE(browser_view->GetTabStripVisible());
  // In non-immersive mode, the bookmark visibility cannot be changed because
  // the toolbar is invisible. In immersive mode, the bookmark visibility should
  // be able to change because the toolbar cannot be permanently hidden.
  EXPECT_TRUE(chrome::IsCommandEnabled(browser(), IDC_SHOW_BOOKMARK_BAR));

  if (ImmersiveModeController::From(browser())->IsEnabled()) {
    // Move mouse to the upper border of the browser window and the toolbar
    // should become visible.
    ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(
        browser_view->GetBoundsInScreen().top_center()));
    views::test::PropertyWaiter(
        base::BindRepeating(&BrowserView::GetTabStripVisible,
                            base::Unretained(browser_view)),
        true)
        .Wait();
    EXPECT_TRUE(browser_view->GetTabStripVisible());
  }

  // Test toggling toolbar while being in fullscreen mode.
  chrome::SetAlwaysShowToolbarInFullscreenForTesting(browser(), true);
  EXPECT_TRUE(browser_view->IsFullscreen());
  top_view_in_browser_fullscreen = true;
#else
  // In immersive fullscreen mode, the top view should show up; otherwise, it
  // always hides.
  if (ImmersiveModeController::From(browser())->IsEnabled()) {
    top_view_in_browser_fullscreen = true;
  }
#endif
  EXPECT_EQ(top_view_in_browser_fullscreen, browser_view->GetTabStripVisible());
  // The 'Always Show Bookmarks Bar' should be enabled if top view is shown.
  EXPECT_EQ(top_view_in_browser_fullscreen,
            chrome::IsCommandEnabled(browser(), IDC_SHOW_BOOKMARK_BAR));

  // Enter into tab fullscreen mode from browser fullscreen mode.
  FullscreenController* controller =
      ExclusiveAccessManager::From(browser())->fullscreen_controller();
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  controller->EnterFullscreenModeForTab(web_contents->GetPrimaryMainFrame());
  EXPECT_TRUE(browser_view->IsFullscreen());
  bool top_view_in_tab_fullscreen =
      ImmersiveModeController::From(browser())->IsEnabled();
  EXPECT_EQ(top_view_in_tab_fullscreen, browser_view->GetTabStripVisible());
  // The 'Always Show Bookmarks Bar' should be disabled in tab fullscreen mode.
  EXPECT_EQ(top_view_in_tab_fullscreen,
            chrome::IsCommandEnabled(browser(), IDC_SHOW_BOOKMARK_BAR));

  // Return back to browser fullscreen mode.
  input::NativeWebKeyboardEvent event(
      blink::WebInputEvent::Type::kKeyDown, blink::WebInputEvent::kNoModifiers,
      blink::WebInputEvent::GetStaticTimeStampForTests());
  event.windows_key_code = ui::VKEY_ESCAPE;
  ExclusiveAccessManager::From(browser())->HandleUserKeyEvent(event);
  EXPECT_TRUE(browser_view->IsFullscreen());
  EXPECT_EQ(top_view_in_browser_fullscreen, browser_view->GetTabStripVisible());
  // This makes sure that the layout was updated accordingly.
  EXPECT_EQ(top_view_in_browser_fullscreen,
            browser_view->tab_strip_view()->GetVisible());
  EXPECT_EQ(top_view_in_browser_fullscreen,
            chrome::IsCommandEnabled(browser(), IDC_SHOW_BOOKMARK_BAR));

  // Return to regular mode.
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  EXPECT_FALSE(browser_view->IsFullscreen());
  EXPECT_TRUE(browser_view->GetTabStripVisible());
}

// Test whether the top view including toolbar and tab strip appears or hides
// correctly in tab fullscreen mode.
IN_PROC_BROWSER_TEST_F(BrowserViewTest, TabFullscreenShowTopView) {
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());

  // The top view should always show up in regular mode.
  EXPECT_FALSE(browser_view->IsFullscreen());
  EXPECT_TRUE(browser_view->GetTabStripVisible());

  // Enter into tab fullscreen mode.
  FullscreenController* controller =
      ExclusiveAccessManager::From(browser())->fullscreen_controller();
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  controller->EnterFullscreenModeForTab(web_contents->GetPrimaryMainFrame());
  EXPECT_TRUE(browser_view->IsFullscreen());

  // The top view should not show up.
  EXPECT_TRUE(views::test::PropertyWaiter(
                  base::BindRepeating(&BrowserView::GetTabStripVisible,
                                      base::Unretained(browser_view)),
                  false)
                  .Wait());

  // After exiting the fullscreen mode, the top view should show up again.
  controller->ExitFullscreenModeForTab(web_contents);
  EXPECT_FALSE(browser_view->IsFullscreen());
  EXPECT_TRUE(browser_view->GetTabStripVisible());
}

// Test whether the split view is hidden when a tab is fullscreened.
IN_PROC_BROWSER_TEST_F(BrowserViewTest, TabFullscreenHideSplitView) {
  // Add a second tab and create a split
  chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL), -1, true);
  ASSERT_TRUE(content::WaitForLoadStop(
      browser()->GetTabStripModel()->GetWebContentsAt(1)));
  browser()->GetTabStripModel()->ActivateTabAt(0);
  browser()->GetTabStripModel()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  views::test::RunScheduledLayout(browser_view);
  // Ensure initial window creation and split-view layout configures settle on
  // asynchronous platforms (e.g., Wayland) before toggling fullscreen.
  ui_test_utils::CreateAsyncWidgetRequestWaiter(*browser()).Wait();

  // Split view should be open
  EXPECT_FALSE(browser_view->IsFullscreen());
  EXPECT_TRUE(browser_view->IsInSplitView());

  FullscreenController* controller =
      ExclusiveAccessManager::From(browser())->fullscreen_controller();

  // Verify entering and exiting tab fullscreen hides and restores split view
  // from either split pane.
  for (int tab_index : {0, 1}) {
    browser()->GetTabStripModel()->ActivateTabAt(tab_index);
    content::WebContents* web_contents =
        browser()->GetTabStripModel()->GetActiveWebContents();
    views::test::RunScheduledLayout(browser_view);
    // Wait for a compositor frame so any pending visual properties ACKs settle
    // before entering fullscreen.
    ASSERT_TRUE(content::ExecJs(
        web_contents,
        "new Promise(resolve => "
        "requestAnimationFrame(() => requestAnimationFrame(resolve)))"));

    // Enter into tab fullscreen mode. Wait for both the fullscreen transition
    // and async widget requests so macOS and Wayland finish cleaning up before
    // subsequent assertions or fullscreen transitions.
    {
      auto widget_waiter =
          ui_test_utils::CreateAsyncWidgetRequestWaiter(*browser());
      ui_test_utils::FullscreenWaiter waiter(browser(),
                                             {.tab_fullscreen = true});
      controller->EnterFullscreenModeForTab(
          web_contents->GetPrimaryMainFrame());
      waiter.Wait();
      widget_waiter.Wait();
    }
    views::test::RunScheduledLayout(browser_view);
    EXPECT_TRUE(browser_view->IsFullscreen());

    // The split view should be closed.
    EXPECT_FALSE(browser_view->IsInSplitView());
    EXPECT_TRUE(views::test::PropertyWaiter(
                    base::BindRepeating(&BrowserView::GetTabStripVisible,
                                        base::Unretained(browser_view)),
                    false)
                    .Wait());

    // After exiting the fullscreen mode, the top view should show up again.
    {
      auto widget_waiter =
          ui_test_utils::CreateAsyncWidgetRequestWaiter(*browser());
      ui_test_utils::FullscreenWaiter waiter(
          browser(), ui_test_utils::FullscreenWaiter::kNoFullscreen);
      controller->ExitFullscreenModeForTab(web_contents);
      waiter.Wait();
      widget_waiter.Wait();
    }
    views::test::RunScheduledLayout(browser_view);
    EXPECT_FALSE(browser_view->IsFullscreen());
    EXPECT_TRUE(browser_view->IsInSplitView());
    EXPECT_EQ(web_contents, browser_view->multi_contents_view()
                                ->GetActiveContentsView()
                                ->web_contents());
  }
}

// Test whether bookmark bar shows up or hides correctly for fullscreen modes.
IN_PROC_BROWSER_TEST_F(BrowserViewTest, FullscreenShowBookmarkBar) {
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());

  // If the bookmark bar is not showing, enable showing it so that we can check
  // its state.
  if (!browser_view->IsBookmarkBarVisible()) {
    chrome::ToggleBookmarkBar(browser());
  }
#if BUILDFLAG(IS_MAC)
  // Disable showing toolbar in fullscreen mode to make its behavior similar to
  // other platforms.
  chrome::SetAlwaysShowToolbarInFullscreenForTesting(browser(), false);
#endif
  ASSERT_TRUE(AddTabAtIndex(0, GURL("about:blank"), ui::PAGE_TRANSITION_TYPED));

  // Now the bookmark bar should show up in regular mode.
  EXPECT_FALSE(browser_view->IsFullscreen());
  EXPECT_TRUE(browser_view->IsBookmarkBarVisible());

  // Enter into fullscreen mode.
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  EXPECT_TRUE(browser_view->IsFullscreen());

  // Move to the center of the window so that the toolbar becomes hidden in
  // immersive mode.
  ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(
      browser_view->GetBoundsInScreen().CenterPoint()));
  views::test::PropertyWaiter(
      base::BindRepeating(&BrowserView::IsBookmarkBarVisible,
                          base::Unretained(browser_view)),
      false)
      .Wait();
  EXPECT_FALSE(browser_view->GetTabStripVisible());

#if BUILDFLAG(IS_CHROMEOS)
  // Bookmark bar in immersive fullscreen mode on ChromeOS is accessible and
  // should be considered visible.
  EXPECT_TRUE(browser_view->IsBookmarkBarVisible());
#else
  EXPECT_FALSE(browser_view->IsBookmarkBarVisible());
#endif

#if BUILDFLAG(IS_MAC)
  // Test toggling toolbar state in fullscreen mode would also affect bookmark
  // bar state.
  chrome::SetAlwaysShowToolbarInFullscreenForTesting(browser(), true);
  EXPECT_TRUE(browser_view->GetTabStripVisible());
  EXPECT_TRUE(browser_view->IsBookmarkBarVisible());

  chrome::SetAlwaysShowToolbarInFullscreenForTesting(browser(), false);
  EXPECT_FALSE(browser_view->GetTabStripVisible());
  EXPECT_FALSE(browser_view->IsBookmarkBarVisible());
#endif

  // Exit from fullscreen mode.
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  EXPECT_FALSE(browser_view->IsFullscreen());
  EXPECT_TRUE(browser_view->GetTabStripVisible());
  EXPECT_TRUE(browser_view->IsBookmarkBarVisible());
}

// TODO(crbug.com/40598906): Only Aura platforms use the WindowActivated
// accessibility event. We need to harmonize the firing of accessibility events
// between platforms.
#if BUILDFLAG(ENABLE_DESKTOP_AURA)
IN_PROC_BROWSER_TEST_F(BrowserViewTest, WindowActivatedAccessibleEvent) {
  // Wait for window activated event from the first browser window.
  // This event is asynchronous, it is emitted as a response to a system window
  // event. It is possible that we haven't received it yet when we run this test
  // and we need to explicitly wait for it.
  if (ax_observer_.GetCount(ax::mojom::Event::kWindowActivated) == 0) {
    ax_observer_.WaitForEvent(ax::mojom::Event::kWindowActivated);
  }
  ASSERT_EQ(1, ax_observer_.GetCount(ax::mojom::Event::kWindowActivated));

  // Create a new browser window and wait for event again.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(url::kAboutBlankURL),
      ui::mojom::WindowOpenDisposition::kNewWindow,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_BROWSER);
  if (ax_observer_.GetCount(ax::mojom::Event::kWindowActivated) == 1) {
    ax_observer_.WaitForEvent(ax::mojom::Event::kWindowActivated);
  }
  ASSERT_EQ(2, ax_observer_.GetCount(ax::mojom::Event::kWindowActivated));
}
#endif

#if BUILDFLAG(IS_MAC)
// TODO(crbug.com/40568702) NativeWidgetMac::Deactivate is not implemented on
// Mac.
#define MAYBE_FocusInactivePopupForAccessibility \
  DISABLED_FocusInactivePopupForAccessibility
#else
#define MAYBE_FocusInactivePopupForAccessibility \
  FocusInactivePopupForAccessibility
#endif
IN_PROC_BROWSER_TEST_F(BrowserViewTest,
                       MAYBE_FocusInactivePopupForAccessibility) {
  if (features::IsWebUILocationBarEnabled()) {
    GTEST_SKIP() << "Not applicable when WebUILocationBar is enabled.";
  }
  std::unique_ptr<ui::DialogModel> dialog_model =
      ui::DialogModel::Builder()
          .SetTitle(u"test")
          .SetIsAlertDialog()
          .AddOkButton(base::DoNothing())
          .Build();
  views::View* anchor = browser_view()->GetLocationBarView();
  auto bubble = std::make_unique<views::BubbleDialogModelHost>(
      std::move(dialog_model), anchor, views::BubbleBorder::TOP_RIGHT);
  bubble->set_close_on_deactivate(false);
  views::Widget* widget = views::BubbleDialogDelegate::CreateBubbleDeprecated(
      std::move(bubble), views::Widget::InitParams::NATIVE_WIDGET_OWNS_WIDGET);

  widget->Show();
  views::test::WaitForWidgetActive(widget, true);

  widget->Deactivate();
  widget->ShowInactive();
  EXPECT_TRUE(widget->IsVisible());
  EXPECT_FALSE(widget->IsActive());

  BrowserFocusController::From(browser_view()->browser())
      ->FocusInactivePopupForAccessibility();
  views::test::WaitForWidgetActive(widget, true);

  // Ensure the bubble's widget refreshed appropriately.
  EXPECT_TRUE(widget->IsVisible());
  EXPECT_TRUE(widget->IsActive());
}

class BrowserViewFullscreenTest : public BrowserViewTest {
 public:
  BrowserViewFullscreenTest() {
    feature_list_.InitAndEnableFeature(features::kAsyncFullscreenWindowState);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Disabled on platforms where async fullscreen state transition is not
// yet supported.
// TODO(b/40276379): Apply this to all remaining desktop platforms.
#if BUILDFLAG(IS_LINUX)
#define MAYBE_Fullscreen Fullscreen
#else
#define MAYBE_Fullscreen DISABLED_Fullscreen
#endif
IN_PROC_BROWSER_TEST_F(BrowserViewFullscreenTest, MAYBE_Fullscreen) {
#if BUILDFLAG(IS_LINUX)
  // Skip non wayland cases, now, such as X11, where the fullscreen
  // call async support is not yet completed.
  if (ui::OzonePlatform::GetPlatformNameForTest() != "wayland") {
    GTEST_SKIP();
  }
#endif

  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());

  // The top view should always show up in regular mode.
  EXPECT_FALSE(browser_view->IsFullscreen());

  // Enter into fullscreen mode.
  {
    ui_test_utils::FullscreenWaiter waiter(browser(),
                                           {.browser_fullscreen = true});
    chrome::ToggleFullscreenMode(browser());
    // The state won't change immediately.
    EXPECT_FALSE(browser_view->IsFullscreen());
    waiter.Wait();
    EXPECT_TRUE(browser_view->IsFullscreen());
  }

  // Exit from fullscreen mode.
  {
    ui_test_utils::FullscreenWaiter waiter(browser(),
                                           {.browser_fullscreen = false});
    chrome::ToggleFullscreenMode(browser());
    // The state won't change immediately.
    EXPECT_TRUE(browser_view->IsFullscreen());
    waiter.Wait();
    EXPECT_FALSE(browser_view->IsFullscreen());
  }
}

// TODO(b/342017720): Re-enable on Mac
#if BUILDFLAG(IS_MAC)
#define MAYBE_LoadingAnimationChangeOnMinimizeAndRestore \
  DISABLED_LoadingAnimationChangeOnMinimizeAndRestore
#else
#define MAYBE_LoadingAnimationChangeOnMinimizeAndRestore \
  LoadingAnimationChangeOnMinimizeAndRestore
#endif  // BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_F(BrowserViewTest,
                       MAYBE_LoadingAnimationChangeOnMinimizeAndRestore) {
  auto* contents = browser()->GetTabStripModel()->GetActiveWebContents();
  content::TestNavigationObserver navigation_watcher(
      contents, 1, content::MessageLoopRunner::QuitMode::DEFERRED);

  // Navigate without blocking.
  const GURL test_url = chrome_test_utils::GetTestUrl(
      base::FilePath(base::FilePath::kCurrentDirectory),
      base::FilePath(FILE_PATH_LITERAL("title2.html")));
  contents->GetController().LoadURL(test_url, content::Referrer(),
                                    ui::PAGE_TRANSITION_LINK, std::string());
  {
    base::RunLoop run_loop;
    browser_view()->SetLoadingAnimationStateChangeClosureForTesting(
        run_loop.QuitClosure());

    // Loading animation is not rendered when browser view is hidden.
    browser_view()->Minimize();
    run_loop.Run();
  }

  EXPECT_TRUE(browser()->GetTabStripModel()->TabsNeedLoadingUI());
  EXPECT_FALSE(browser_view()->IsLoadingAnimationRunning());

  {
    base::RunLoop run_loop;
    browser_view()->SetLoadingAnimationStateChangeClosureForTesting(
        run_loop.QuitClosure());

    // Loading animation is rendered when browser view is shown.
    browser_view()->Restore();
    run_loop.Run();
  }

  EXPECT_TRUE(browser()->GetTabStripModel()->TabsNeedLoadingUI());
  EXPECT_TRUE(browser_view()->IsLoadingAnimationRunning());

  // Now block for the navigation to complete.
  navigation_watcher.Wait();
  EXPECT_FALSE(browser()->GetTabStripModel()->TabsNeedLoadingUI());
}

// On Mac, voiceover treats tab modal dialogs as native windows, so setting an
// accessible title for tab-modal dialogs is not necessary.
#if !BUILDFLAG(IS_MAC)
namespace {

class TestTabModalConfirmDialogDelegate : public TabModalConfirmDialogDelegate {
 public:
  explicit TestTabModalConfirmDialogDelegate(content::WebContents* contents)
      : TabModalConfirmDialogDelegate(contents) {}

  TestTabModalConfirmDialogDelegate(const TestTabModalConfirmDialogDelegate&) =
      delete;
  TestTabModalConfirmDialogDelegate& operator=(
      const TestTabModalConfirmDialogDelegate&) = delete;

  std::u16string GetTitle() override { return std::u16string(u"Dialog Title"); }
  std::u16string GetDialogMessage() override { return std::u16string(); }
};

class BrowserViewDesktopWidgetDisabledTest : public BrowserViewTest {
 public:
  BrowserViewDesktopWidgetDisabledTest() {
    feature_list_.InitAndDisableFeature(features::kTabModalUsesDesktopWidget);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

class BrowserViewDesktopWidgetEnabledTest : public BrowserViewTest {
 public:
  BrowserViewDesktopWidgetEnabledTest() {
    feature_list_.InitAndEnableFeature(features::kTabModalUsesDesktopWidget);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

}  // namespace

// Open a tab-modal dialog and check that the accessible window title is the
// title of the dialog. The accessible window title is based on the focused
// dialog and this dependency on focus is why this is an interactive ui test.
IN_PROC_BROWSER_TEST_F(BrowserViewDesktopWidgetDisabledTest,
                       GetAccessibleTabModalDialogTitle) {
  std::u16string window_title =
      u"about:blank - " + l10n_util::GetStringUTF16(IDS_PRODUCT_NAME);
  EXPECT_TRUE(base::StartsWith(browser_view()->GetAccessibleWindowTitle(),
                               window_title, base::CompareCase::SENSITIVE));

  content::WebContents* contents = browser_view()->GetActiveWebContents();
  auto delegate = std::make_unique<TestTabModalConfirmDialogDelegate>(contents);
  TestTabModalConfirmDialogDelegate* delegate_observer = delegate.get();
  TabModalConfirmDialog::Create(std::move(delegate), contents);
  EXPECT_EQ(browser_view()->GetAccessibleWindowTitle(),
            delegate_observer->GetTitle());

  delegate_observer->Close();

  EXPECT_TRUE(base::StartsWith(browser_view()->GetAccessibleWindowTitle(),
                               window_title, base::CompareCase::SENSITIVE));
}

IN_PROC_BROWSER_TEST_F(BrowserViewDesktopWidgetEnabledTest,
                       GetAccessibleTabModalDialogTitle) {
  std::u16string window_title =
      u"about:blank - " + l10n_util::GetStringUTF16(IDS_PRODUCT_NAME);
  EXPECT_TRUE(base::StartsWith(browser_view()->GetAccessibleWindowTitle(),
                               window_title, base::CompareCase::SENSITIVE));

  content::WebContents* contents = browser_view()->GetActiveWebContents();
  auto delegate = std::make_unique<TestTabModalConfirmDialogDelegate>(contents);
  TestTabModalConfirmDialogDelegate* delegate_observer = delegate.get();

// When using desktop widgets, the dialog has its own window title. The
// browser accessible window title should not be updated with the dialog
// title.
#if !BUILDFLAG(IS_CHROMEOS)
  auto* dialog = static_cast<TabModalConfirmDialogViews*>(
      TabModalConfirmDialog::Create(std::move(delegate), contents));
  EXPECT_TRUE(base::StartsWith(browser_view()->GetAccessibleWindowTitle(),
                               window_title, base::CompareCase::SENSITIVE));
  EXPECT_EQ(dialog->GetWidget()->widget_delegate()->GetAccessibleWindowTitle(),
            delegate_observer->GetTitle());
#else
  TabModalConfirmDialog::Create(std::move(delegate), contents);
  // The desktop widget override is a no-op on ChromeOS. The browser
  // accessibility title should be updated to the dialog title.
  EXPECT_EQ(browser_view()->GetAccessibleWindowTitle(),
            delegate_observer->GetTitle());
#endif

  delegate_observer->Close();

  EXPECT_TRUE(base::StartsWith(browser_view()->GetAccessibleWindowTitle(),
                               window_title, base::CompareCase::SENSITIVE));
}
#endif  // !BUILDFLAG(IS_MAC)

// These tests depend on the browser window keeping activation, and with it
// focus, which is why they are interactive ui tests.
#if !BUILDFLAG(IS_MAC)
namespace {

// Returns the text currently on the copy/paste clipboard.
std::u16string ReadClipboardText() {
  return ui::clipboard_test_util::ReadText(ui::Clipboard::GetForCurrentThread(),
                                           ui::ClipboardBuffer::kCopyPaste,
                                           /*data_dst=*/nullptr);
}

class TestAcceleratorWebView : public views::WebView {
  METADATA_HEADER(TestAcceleratorWebView, views::WebView)

 public:
  explicit TestAcceleratorWebView(content::BrowserContext* browser_context)
      : views::WebView(browser_context) {
    SetFocusBehavior(FocusBehavior::ALWAYS);
  }
  bool AcceleratorPressed(const ui::Accelerator& accelerator) override {
    accelerator_pressed_ = true;
    return true;
  }
  bool accelerator_pressed() const { return accelerator_pressed_; }

 private:
  bool accelerator_pressed_ = false;
};

BEGIN_METADATA(TestAcceleratorWebView)
END_METADATA

}  // namespace

IN_PROC_BROWSER_TEST_F(BrowserViewTest, CutCopyPasteFocusedNativeViews) {
  ui::TestClipboard::CreateForCurrentThread();
  base::ScopedClosureRunner destroy_clipboard(
      base::BindOnce(&ui::Clipboard::DestroyClipboardForCurrentThread));

  // 1. Focusing a tab's close button and invoking Cut/Copy/Paste must not click
  // the button or close the tab (regression test for crbug.com/582411426).
  chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL), -1, true);
  ASSERT_EQ(2, browser()->GetTabStripModel()->count());
  if (auto* const tabstrip =
          browser_view()->horizontal_tab_strip_for_testing()) {
    tabstrip->StopAnimating();
  } else if (auto* const base_region =
                 views::AsViewClass<BaseTabStripRegionView>(
                     browser_view()->tab_strip_view())) {
    if (auto* controller = base_region->GetTabStripCollectionController()) {
      controller->animation_coordinator().StopAllAnimationsForTesting();
    }
  }
  views::test::RunScheduledLayout(browser_view());

  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  views::FocusManager* focus_manager = browser_view()->GetFocusManager();

  views::View* active_tab_view =
      browser_view()->tab_strip_view()->GetTabAnchorView(
          browser()
              ->GetTabStripModel()
              ->GetTabAtIndex(browser()->GetTabStripModel()->active_index())
              ->GetHandle());
  views::Button* close_button = nullptr;
  if (auto* const tab = views::AsViewClass<Tab>(active_tab_view)) {
    close_button = tab->close_button();
  } else if (auto* const tab_view =
                 views::AsViewClass<TabView>(active_tab_view)) {
    close_button = tab_view->close_button_for_testing();
  }
  ASSERT_TRUE(close_button);
  focus_manager->SetFocusedView(close_button);
  ASSERT_EQ(close_button, focus_manager->GetFocusedView());
  ASSERT_TRUE(close_button->CanHandleAccelerators());

  browser_view()->Cut();
  browser_view()->Copy();
  browser_view()->Paste();
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());

  // 2. Focusing a Button (even a default button that registers VKEY_RETURN) and
  // invoking Cut/Copy/Paste must not trigger its click callback.
  int button_clicks = 0;
  auto* test_button =
      browser_view()->AddChildView(std::make_unique<views::MdTextButton>(
          base::BindRepeating([](int* clicks) { ++(*clicks); }, &button_clicks),
          u"Test Button"));
  test_button->SetIsDefault(true);
  test_button->SizeToPreferredSize();
  test_button->RequestFocus();
  ASSERT_EQ(test_button, focus_manager->GetFocusedView());
  ASSERT_TRUE(test_button->CanHandleAccelerators());

  browser_view()->Cut();
  browser_view()->Copy();
  browser_view()->Paste();
  EXPECT_EQ(0, button_clicks);

  // 3. Focusing a selectable Label and invoking Copy must still copy its
  // selected text even though Labels do not register Ctrl+C with FocusManager.
  auto* selectable_label = browser_view()->AddChildView(
      std::make_unique<views::Label>(u"selectable_label_text"));
  ASSERT_TRUE(selectable_label->SetSelectable(true));
  selectable_label->SizeToPreferredSize();
  selectable_label->SetFocusBehavior(views::View::FocusBehavior::ALWAYS);
  selectable_label->RequestFocus();
  selectable_label->SelectAll();
  ASSERT_EQ(selectable_label, focus_manager->GetFocusedView());
  ASSERT_TRUE(focus_manager->GetFocusedView()->CanHandleAccelerators());

  browser_view()->Copy();
  EXPECT_EQ(u"selectable_label_text", ReadClipboardText());

  // 4. Focusing the Omnibox must still execute Cut/Copy/Paste, whether it is a
  // native Textfield or hosted in the WebUI toolbar's WebView.
  ASSERT_TRUE(FocusOmniboxAndSelectText(browser(), u"omnibox_edit_text"));
  OmniboxView* omnibox_view =
      browser_view()->GetLocationBar()->GetOmniboxView();

  browser_view()->Copy();
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return ReadClipboardText() == u"omnibox_edit_text"; }));

  browser_view()->Cut();
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return omnibox_view->GetText().empty(); }));

  browser_view()->Paste();
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return omnibox_view->GetText() == u"omnibox_edit_text"; }));

  // Pasting into the Omnibox starts autocomplete, including an asynchronous
  // HistoryURLProvider query on the history backend. Flush the backend so the
  // query's reply (HistoryURLProvider::QueryComplete) runs before the test
  // ends; otherwise it can be dropped at shutdown, leaking its params with a
  // dangling pointer to the provider (crbug.com/586636894).
  history::BlockUntilHistoryProcessesPendingRequests(
      HistoryServiceFactory::GetForProfile(browser()->GetProfile(),
                                           ServiceAccessType::EXPLICIT_ACCESS));

  browser_view()->RemoveChildViewT(selectable_label);
  browser_view()->RemoveChildViewT(test_button);
}

IN_PROC_BROWSER_TEST_F(BrowserViewTest, CutCopyPasteFocusedViewRouting) {
  ui::TestClipboard::CreateForCurrentThread();
  base::ScopedClosureRunner destroy_clipboard(
      base::BindOnce(&ui::Clipboard::DestroyClipboardForCurrentThread));

  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  // 1. When a views::WebView is focused, CutCopyPaste should not forward
  // raw accelerators to the WebView's AcceleratorPressed().
  auto* test_web_view = browser_view()->AddChildView(
      std::make_unique<TestAcceleratorWebView>(browser()->GetProfile()));
  test_web_view->RequestFocus();
  ASSERT_EQ(test_web_view, browser_view()->GetFocusManager()->GetFocusedView());

  browser_view()->Copy();
  EXPECT_FALSE(test_web_view->accelerator_pressed());

  // 2. When the Omnibox is focused, CutCopyPaste should execute the edit
  // command on it, whether it is a native Textfield or hosted in the WebUI
  // toolbar's WebView.
  ASSERT_TRUE(FocusOmniboxAndSelectText(browser(), u"copy_test_text"));

  browser_view()->Copy();
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return ReadClipboardText() == u"copy_test_text"; }));

  // 3. When an active child widget has focus, CutCopyPaste should use the
  // child widget's FocusManager and execute the command on its focused view.
  auto child_widget_delegate = std::make_unique<views::WidgetDelegate>();
  auto* child_textfield = child_widget_delegate->SetContentsView(
      std::make_unique<views::Textfield>());
  child_textfield->SetAccessibleName(u"Child Textfield");
  auto child_widget = std::make_unique<views::Widget>();
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW);
  params.delegate = child_widget_delegate.get();
  params.parent = browser_view()->GetWidget()->GetNativeView();
  child_widget->Init(std::move(params));

  child_widget->Show();
  child_widget->Activate();
  views::test::WaitForWidgetActive(child_widget.get(), true);

  child_textfield->RequestFocus();
  ASSERT_EQ(child_textfield, child_widget->GetFocusManager()->GetFocusedView());
  child_textfield->SetText(u"child_widget_text");
  child_textfield->SelectAll(false);

  browser_view()->Copy();

  EXPECT_EQ(u"child_widget_text", ReadClipboardText());

  child_widget.reset();
  browser_view()->RemoveChildViewT(test_web_view);
}
#endif  // !BUILDFLAG(IS_MAC)

// Regression test for crbug.com/360625341: compositors such as Niri keep
// xdg_toplevel::activated (the paint-as-active hint) set on unfocused
// workspaces while moving keyboard activation across windows. That paint hint
// must not keep BrowserActiveStateManager active or prevent
// GetLastActiveBrowserWindowInterfaceWithAnyProfile() from updating when
// switching back to a window whose paint-as-active hint stayed set.
IN_PROC_BROWSER_TEST_F(BrowserViewTest,
                       PaintAsActiveHintDoesNotKeepBrowserActive) {
  BrowserWindowInterface* browser1 = browser();
  BrowserWindowInterface* browser2 = CreateBrowser(browser()->GetProfile());

  views::Widget* widget1 =
      BrowserView::GetBrowserViewForBrowser(browser1)->GetWidget();
  views::Widget* widget2 =
      BrowserView::GetBrowserViewForBrowser(browser2)->GetWidget();
  views::internal::NativeWidgetDelegate* delegate1 = widget1;
  views::internal::NativeWidgetDelegate* delegate2 = widget2;

  // Prime native activation so browser1 starts deterministically active and
  // browser2 starts inactive regardless of async window-manager activation.
  delegate2->OnNativeWidgetActivationChanged(/*active=*/true);
  delegate2->OnNativeWidgetActivationChanged(/*active=*/false);
  delegate1->OnNativeWidgetActivationChanged(/*active=*/true);

  // Both windows keep the compositor paint-as-active hint set across
  // workspaces. DesktopWindowTreeHostPlatform holds a paint-as-active lock
  // while the hint is set.
  auto paint_lock1 = widget1->LockPaintAsActive();
  auto paint_lock2 = widget2->LockPaintAsActive();

  // Focus moves to browser2 on workspace 2 while browser1 remains painted as
  // active on workspace 1.
  delegate1->OnNativeWidgetActivationChanged(/*active=*/false);
  delegate2->OnNativeWidgetActivationChanged(/*active=*/true);
  EXPECT_TRUE(widget1->ShouldPaintAsActive());
  EXPECT_FALSE(browser1->IsActive());
  EXPECT_TRUE(browser2->IsActive());
  EXPECT_EQ(browser2, GetLastActiveBrowserWindowInterfaceWithAnyProfile());

  // Focus moves back to browser1 on workspace 1 while both keep the paint hint.
  delegate2->OnNativeWidgetActivationChanged(/*active=*/false);
  delegate1->OnNativeWidgetActivationChanged(/*active=*/true);
  EXPECT_TRUE(widget2->ShouldPaintAsActive());
  EXPECT_TRUE(browser1->IsActive());
  EXPECT_FALSE(browser2->IsActive());
  EXPECT_EQ(browser1, GetLastActiveBrowserWindowInterfaceWithAnyProfile());

  // Focus leaves all Chrome windows (for example, switching to an empty
  // workspace or overlay launcher): browser1 becomes inactive while staying the
  // last active browser.
  delegate1->OnNativeWidgetActivationChanged(/*active=*/false);
  EXPECT_TRUE(widget1->ShouldPaintAsActive());
  EXPECT_FALSE(browser1->IsActive());
  EXPECT_EQ(browser1, GetLastActiveBrowserWindowInterfaceWithAnyProfile());

  // Child widget activation (such as a bubble or dialog) still keeps the
  // parent browser logically active.
  auto child_delegate = std::make_unique<views::WidgetDelegate>();
  auto child_widget = std::make_unique<views::Widget>();
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_POPUP);
  params.delegate = child_delegate.get();
  params.parent = widget1->GetNativeView();
  child_widget->Init(std::move(params));
  child_widget->ShowInactive();

  views::internal::NativeWidgetDelegate* child_native_delegate =
      child_widget.get();
  child_native_delegate->OnNativeWidgetActivationChanged(/*active=*/true);
  EXPECT_TRUE(browser1->IsActive());

  child_native_delegate->OnNativeWidgetActivationChanged(/*active=*/false);
  EXPECT_FALSE(browser1->IsActive());
  child_widget.reset();
}

#if BUILDFLAG(IS_CHROMEOS)
// TODO(crbug.com/438540029): Rename this test suite to "TrustedPinned" to
// disambiguate between LockedFullscreen (which is for extension API) and OnTask
// locked (which is for class tools).
class BrowserViewLockedFullscreenTestChromeOS
    : public BrowserViewTest,
      public testing::WithParamInterface<bool> {
 public:
  BrowserViewLockedFullscreenTestChromeOS() {
    scoped_feature_list_.InitWithFeatureState(
        features::kUseUnifiedLockedStateController,
        is_unified_locked_state_controller_enabled_);
  }

 protected:
  void PinWindow(bool trusted, bool locked_for_on_task = false) {
    if (trusted && is_unified_locked_state_controller_enabled_) {
      auto* controller = chromeos::LockedStateController::From(browser());
      ASSERT_TRUE(controller);
      if (locked_for_on_task) {
        ASSERT_TRUE(controller->Lock(chromeos::LockedState::kOnTaskLocked));
      } else {
        ASSERT_TRUE(controller->Lock(chromeos::LockedState::kExtensionLocked));
      }
    } else {
      if (!is_unified_locked_state_controller_enabled_) {
        ash::boca::OnTaskLockedController::From(browser())
            ->set_locked_for_on_task(locked_for_on_task);
      }
      ash::PinWindow(browser()->GetWindow()->GetNativeWindow(), trusted);
      if (trusted) {
        chrome::BrowserCommandController::From(browser())
            ->LockedFullscreenStateChanged();
      }
    }
  }

  void UnpinWindow(bool trusted, bool locked_for_on_task = false) {
    if (trusted && is_unified_locked_state_controller_enabled_) {
      auto* controller = chromeos::LockedStateController::From(browser());
      ASSERT_TRUE(controller);
      ASSERT_TRUE(controller->Unlock(
          locked_for_on_task ? chromeos::LockedState::kOnTaskLocked
                             : chromeos::LockedState::kExtensionLocked));
    } else {
      ash::UnpinWindow(browser()->GetWindow()->GetNativeWindow());
      if (trusted) {
        chrome::BrowserCommandController::From(browser())
            ->LockedFullscreenStateChanged();
      }
      if (!is_unified_locked_state_controller_enabled_) {
        ash::boca::OnTaskLockedController::From(browser())
            ->set_locked_for_on_task(false);
      }
    }
  }

  void CreateSplitView() {
    chrome::AddTabAt(browser(), GURL(), -1, /*foreground=*/true);
    browser()->GetTabStripModel()->ActivateTabAt(0);
    browser()->GetTabStripModel()->AddToNewSplit(
        {1}, split_tabs::SplitTabVisualData(),
        split_tabs::SplitTabCreatedSource::kToolbarButton);
  }

 private:
  const bool is_unified_locked_state_controller_enabled_ = GetParam();
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_P(BrowserViewLockedFullscreenTestChromeOS,
                       ShowExclusiveAccessBubbleWhenNotLocked) {
  PinWindow(/*trusted=*/false);
  ExclusiveAccessManager::From(browser())
      ->context()
      ->UpdateExclusiveAccessBubble(
          {
              .origin = url::Origin::Create(
                  GURL("http://www.example.com")),  // Should be non-empty to
                                                    // show bubble
              .type = ExclusiveAccessBubbleType::
                  EXCLUSIVE_ACCESS_BUBBLE_TYPE_FULLSCREEN_EXIT_INSTRUCTION,
              .force_update = true,
          },
          base::NullCallback());
  EXPECT_TRUE(ExclusiveAccessManager::From(browser())
                  ->context()
                  ->IsExclusiveAccessBubbleDisplayed());
}

IN_PROC_BROWSER_TEST_P(BrowserViewLockedFullscreenTestChromeOS,
                       HideExclusiveAccessBubbleWhenLocked) {
  PinWindow(/*trusted=*/true);
  ExclusiveAccessManager::From(browser())
      ->context()
      ->UpdateExclusiveAccessBubble(
          {.origin = url::Origin::Create(
               GURL("http://www.example.com")),  // Should be non-empty to show
                                                 // bubble
           .type = ExclusiveAccessBubbleType::
               EXCLUSIVE_ACCESS_BUBBLE_TYPE_FULLSCREEN_EXIT_INSTRUCTION,
           .force_update = true},
          base::NullCallback());
  EXPECT_FALSE(ExclusiveAccessManager::From(browser())
                   ->context()
                   ->IsExclusiveAccessBubbleDisplayed());
}

IN_PROC_BROWSER_TEST_P(BrowserViewLockedFullscreenTestChromeOS,
                       EnableImmersiveModeWhenNotTrustedPinned) {
  PinWindow(/*trusted=*/false);
  EXPECT_TRUE(ImmersiveModeController::From(browser())->IsEnabled());
}

IN_PROC_BROWSER_TEST_P(BrowserViewLockedFullscreenTestChromeOS,
                       DisableImmersiveModeWhenNotLockedForOnTask) {
  PinWindow(/*trusted=*/true, /*locked_for_on_task=*/false);
  EXPECT_FALSE(ImmersiveModeController::From(browser())->IsEnabled());
}

IN_PROC_BROWSER_TEST_P(BrowserViewLockedFullscreenTestChromeOS,
                       EnableImmersiveModeWhenLockedForOnTask) {
  PinWindow(/*trusted=*/true, /*locked_for_on_task=*/true);
  EXPECT_TRUE(ImmersiveModeController::From(browser())->IsEnabled());
}

IN_PROC_BROWSER_TEST_P(BrowserViewLockedFullscreenTestChromeOS,
                       ExtensionLockedFullscreenHidesSplitView) {
  CreateSplitView();
  browser()->GetTabStripModel()->ActivateTabAt(1);
  content::WebContents* first_contents =
      browser()->GetTabStripModel()->GetWebContentsAt(0);
  content::WebContents* second_contents =
      browser()->GetTabStripModel()->GetWebContentsAt(1);

  ASSERT_TRUE(browser_view()->IsInSplitView());
  ASSERT_EQ(2u, browser_view()->GetAllVisibleContentsWebViews().size());

  PinWindow(/*trusted=*/true, /*locked_for_on_task=*/false);
  EXPECT_TRUE(browser_view()->IsFullscreen());
  EXPECT_FALSE(browser_view()->IsInSplitView());
  EXPECT_EQ(1u, browser_view()->GetAllVisibleContentsWebViews().size());
  EXPECT_EQ(second_contents, browser_view()
                                 ->multi_contents_view()
                                 ->GetActiveContentsView()
                                 ->web_contents());
  EXPECT_EQ(nullptr, browser_view()
                         ->multi_contents_view()
                         ->GetInactiveContentsView()
                         ->web_contents());

  // Switching to the other tab in the split while locked keeps split view
  // hidden and updates the single visible pane.
  browser()->GetTabStripModel()->ActivateTabAt(0);
  EXPECT_FALSE(browser_view()->IsInSplitView());
  EXPECT_EQ(1u, browser_view()->GetAllVisibleContentsWebViews().size());
  EXPECT_EQ(first_contents, browser_view()
                                ->multi_contents_view()
                                ->GetActiveContentsView()
                                ->web_contents());

  // Reordering the split while locked triggers
  // `OnSplitTabChanged(kContentsChanged)` without flipping the single visible
  // pane to the hidden container.
  browser()->GetTabStripModel()->MoveWebContentsAt(0, 1,
                                                   /*select_after_move=*/false);
  EXPECT_FALSE(browser_view()->IsInSplitView());
  EXPECT_EQ(1u, browser_view()->GetAllVisibleContentsWebViews().size());
  EXPECT_EQ(first_contents, browser_view()
                                ->multi_contents_view()
                                ->GetActiveContentsView()
                                ->web_contents());

  UnpinWindow(/*trusted=*/true, /*locked_for_on_task=*/false);
  EXPECT_FALSE(browser_view()->IsFullscreen());
  EXPECT_TRUE(browser_view()->IsInSplitView());
  EXPECT_EQ(2u, browser_view()->GetAllVisibleContentsWebViews().size());
  EXPECT_EQ(second_contents, browser_view()
                                 ->multi_contents_view()
                                 ->start_contents_view_for_testing()
                                 ->web_contents());
  EXPECT_EQ(first_contents, browser_view()
                                ->multi_contents_view()
                                ->end_contents_view_for_testing()
                                ->web_contents());
  EXPECT_EQ(first_contents, browser_view()
                                ->multi_contents_view()
                                ->GetActiveContentsView()
                                ->web_contents());
  EXPECT_EQ(second_contents, browser_view()
                                 ->multi_contents_view()
                                 ->GetInactiveContentsView()
                                 ->web_contents());
}

IN_PROC_BROWSER_TEST_P(BrowserViewLockedFullscreenTestChromeOS,
                       SplitCreatedWhileExtensionLockedStaysHidden) {
  chrome::AddTabAt(browser(), GURL(), -1, /*foreground=*/true);
  browser()->GetTabStripModel()->ActivateTabAt(0);

  PinWindow(/*trusted=*/true, /*locked_for_on_task=*/false);
  browser()->GetTabStripModel()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);

  EXPECT_FALSE(browser_view()->IsInSplitView());
  EXPECT_EQ(1u, browser_view()->GetAllVisibleContentsWebViews().size());

  UnpinWindow(/*trusted=*/true, /*locked_for_on_task=*/false);
  EXPECT_TRUE(browser_view()->IsInSplitView());
  EXPECT_EQ(2u, browser_view()->GetAllVisibleContentsWebViews().size());
}

IN_PROC_BROWSER_TEST_P(BrowserViewLockedFullscreenTestChromeOS,
                       ExtensionLockedFullscreenFromBrowserFullscreen) {
  CreateSplitView();
  content::WebContents* first_contents =
      browser()->GetTabStripModel()->GetWebContentsAt(0);
  content::WebContents* second_contents =
      browser()->GetTabStripModel()->GetWebContentsAt(1);

  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  ASSERT_TRUE(browser_view()->IsFullscreen());
  ASSERT_TRUE(browser_view()->IsInSplitView());

  PinWindow(/*trusted=*/true, /*locked_for_on_task=*/false);
  EXPECT_TRUE(browser_view()->IsFullscreen());
  EXPECT_FALSE(browser_view()->IsInSplitView());
  EXPECT_EQ(1u, browser_view()->GetAllVisibleContentsWebViews().size());

  // Unpinning restores to normal window state rather than browser fullscreen.
  UnpinWindow(/*trusted=*/true, /*locked_for_on_task=*/false);
  EXPECT_FALSE(browser_view()->IsFullscreen());
  EXPECT_TRUE(browser_view()->IsInSplitView());
  EXPECT_EQ(2u, browser_view()->GetAllVisibleContentsWebViews().size());
  EXPECT_EQ(first_contents, browser_view()
                                ->multi_contents_view()
                                ->GetActiveContentsView()
                                ->web_contents());
  EXPECT_EQ(second_contents, browser_view()
                                 ->multi_contents_view()
                                 ->GetInactiveContentsView()
                                 ->web_contents());
}

IN_PROC_BROWSER_TEST_P(BrowserViewLockedFullscreenTestChromeOS,
                       SplitTabClosedWhileExtensionLocked) {
  CreateSplitView();
  content::WebContents* first_contents =
      browser()->GetTabStripModel()->GetWebContentsAt(0);
  content::WebContents* second_contents =
      browser()->GetTabStripModel()->GetWebContentsAt(1);

  PinWindow(/*trusted=*/true, /*locked_for_on_task=*/false);
  ASSERT_FALSE(browser_view()->IsInSplitView());

  browser()->GetTabStripModel()->CloseWebContents(second_contents,
                                                  TabCloseTypes::CLOSE_NONE);
  EXPECT_FALSE(browser_view()->IsInSplitView());
  EXPECT_EQ(1u, browser_view()->GetAllVisibleContentsWebViews().size());
  EXPECT_EQ(first_contents, browser_view()
                                ->multi_contents_view()
                                ->GetActiveContentsView()
                                ->web_contents());

  UnpinWindow(/*trusted=*/true, /*locked_for_on_task=*/false);
  EXPECT_FALSE(browser_view()->IsInSplitView());
  EXPECT_EQ(1u, browser_view()->GetAllVisibleContentsWebViews().size());
  EXPECT_EQ(first_contents, browser_view()
                                ->multi_contents_view()
                                ->GetActiveContentsView()
                                ->web_contents());
}

IN_PROC_BROWSER_TEST_P(BrowserViewLockedFullscreenTestChromeOS,
                       OnTaskLockedKeepsSplitViewVisible) {
  CreateSplitView();
  ASSERT_TRUE(browser_view()->IsInSplitView());

  PinWindow(/*trusted=*/true, /*locked_for_on_task=*/true);
  EXPECT_TRUE(browser_view()->IsFullscreen());
  EXPECT_TRUE(browser_view()->IsInSplitView());
  EXPECT_EQ(2u, browser_view()->GetAllVisibleContentsWebViews().size());

  UnpinWindow(/*trusted=*/true, /*locked_for_on_task=*/true);
  EXPECT_FALSE(browser_view()->IsFullscreen());
  EXPECT_TRUE(browser_view()->IsInSplitView());
  EXPECT_EQ(2u, browser_view()->GetAllVisibleContentsWebViews().size());
}

IN_PROC_BROWSER_TEST_P(BrowserViewLockedFullscreenTestChromeOS,
                       HidesAndBlocksSplitViewDropTargetInLockedFullscreen) {
  auto disable_reduced_motion =
      gfx::AnimationTestApi::SetPrefersReducedMotionForTesting(false);
  auto enable_rich_animation =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);

  MultiContentsView* const multi_contents_view =
      browser_view()->multi_contents_view();
  ASSERT_TRUE(multi_contents_view);
  MultiContentsDropTargetView* const drop_target_view =
      BrowserElementsViews::From(browser())
          ->GetViewAs<MultiContentsDropTargetView>(
              MultiContentsDropTargetView::kMultiContentsDropTargetElementId);
  ASSERT_TRUE(drop_target_view);

  views::test::RunScheduledLayout(browser_view());

  content::DropData drop_data;
  drop_data.url_infos = {
      ui::ClipboardUrlInfo(GURL("https://mail.google.com"), u"")};
  const gfx::PointF drag_point(
      10, browser_view()->GetActiveContentsContainerView()->height() / 2);
  const gfx::Point screen_point =
      multi_contents_view->GetBoundsInScreen().CenterPoint();

  // Non-trusted pinned windows still allow split view drop targets.
  PinWindow(/*trusted=*/false);
  EXPECT_EQ(&multi_contents_view->drop_target_controller(),
            browser_view()->GetTabDragTarget(screen_point));
  UnpinWindow(/*trusted=*/false);

  // Entering locked fullscreen immediately hides an active drop target.
  browser_view()->PreHandleDragUpdate(drop_data, drag_point);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return drop_target_view->GetVisible(); }));
  views::test::RunScheduledLayout(browser_view());
  EXPECT_TRUE(multi_contents_view->background_view_for_testing()->GetVisible());

  PinWindow(/*trusted=*/true);
  EXPECT_FALSE(drop_target_view->GetVisible());
  EXPECT_FALSE(drop_target_view->animation_for_testing().is_animating());
  views::test::RunScheduledLayout(browser_view());
  EXPECT_FALSE(
      multi_contents_view->background_view_for_testing()->GetVisible());
  EXPECT_EQ(nullptr, browser_view()->GetTabDragTarget(screen_point));

  // Drag updates while in locked fullscreen do not show drop targets or start
  // drop target timers. Use FORCE_DISABLED so HandleDragUpdate() would start
  // show_drop_target_timer_ if PreHandleDragUpdate() were not guarded.
  enable_rich_animation.reset();
  auto disable_rich_animation =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
  browser_view()->PreHandleDragUpdate(drop_data, drag_point);
  EXPECT_FALSE(drop_target_view->GetVisible());

  UnpinWindow(/*trusted=*/true);
  EXPECT_FALSE(multi_contents_view->drop_target_controller()
                   .IsDropTimerRunningForTesting());
  EXPECT_EQ(&multi_contents_view->drop_target_controller(),
            browser_view()->GetTabDragTarget(screen_point));

  // Entering locked fullscreen cancels a pending drop target timer.
  browser_view()->PreHandleDragUpdate(drop_data, drag_point);
  ASSERT_TRUE(multi_contents_view->drop_target_controller()
                  .IsDropTimerRunningForTesting());
  PinWindow(/*trusted=*/true);
  UnpinWindow(/*trusted=*/true);
  EXPECT_FALSE(multi_contents_view->drop_target_controller()
                   .IsDropTimerRunningForTesting());

  // OnTask trusted-pinned states also block split view drop targets.
  PinWindow(/*trusted=*/true, /*locked_for_on_task=*/true);
  EXPECT_EQ(nullptr, browser_view()->GetTabDragTarget(screen_point));
  UnpinWindow(/*trusted=*/true, /*locked_for_on_task=*/true);
}

INSTANTIATE_TEST_SUITE_P(All,
                         BrowserViewLockedFullscreenTestChromeOS,
                         testing::Bool());

class BrowserViewLockedFullscreenOrganizerPanelTestChromeOS
    : public BrowserViewLockedFullscreenTestChromeOS {
 public:
  BrowserViewLockedFullscreenOrganizerPanelTestChromeOS() {
    organizer_feature_list_.InitAndEnableFeature(
        organizer_panel::kOrganizerPanel);
  }

 private:
  base::test::ScopedFeatureList organizer_feature_list_;
};

IN_PROC_BROWSER_TEST_P(BrowserViewLockedFullscreenOrganizerPanelTestChromeOS,
                       ClosesOrganizerPanelInLockedFullscreen) {
  auto enable_rich_animation =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  ASSERT_TRUE(organizer_panel::IsOrganizerPanelFeatureEnabled());
  auto* controller = OrganizerPanelController::From(browser());
  ASSERT_TRUE(controller);
  auto* const browser_actions = BrowserActions::From(browser());
  ASSERT_TRUE(browser_actions);
  actions::ActionItem* const tab_search_action =
      actions::ActionManager::Get().FindAction(
          kActionTabSearch, browser_actions->root_action_item());
  ASSERT_TRUE(tab_search_action);
  EXPECT_TRUE(tab_search_action->GetEnabled());
  EXPECT_TRUE(chrome::IsCommandEnabled(browser(), IDC_TAB_SEARCH));

  chrome::ShowTabSearch(browser());
  ASSERT_TRUE(controller->IsOrganizerPanelVisible());
  auto* animation_controller = BrowserAnimationController::From(browser());
  ASSERT_TRUE(animation_controller);
  animation_controller->Reset(OrganizerPanelAnimations::kOrganizerPanel);
  views::test::RunScheduledLayout(browser_view());
  views::View* const panel_view =
      BrowserElementsViews::From(browser())->GetView(kOrganizerPanelElementId);
  ASSERT_TRUE(panel_view);
  EXPECT_TRUE(panel_view->IsDrawn());

  // Non-trusted pinning keeps the organizer panel available.
  PinWindow(/*trusted=*/false);
  EXPECT_TRUE(controller->IsOrganizerPanelVisible());
  EXPECT_TRUE(tab_search_action->GetEnabled());
  EXPECT_TRUE(chrome::IsCommandEnabled(browser(), IDC_TAB_SEARCH));
  UnpinWindow(/*trusted=*/false);
  ASSERT_TRUE(controller->IsOrganizerPanelVisible());

  // Start an animated hide, then enter locked fullscreen and verify the
  // in-progress animation snaps to completion immediately and reopening is
  // blocked while locked.
  controller->SetOrganizerVisible(false, /*immediate=*/false);
  EXPECT_FALSE(controller->IsOrganizerPanelVisible());
  EXPECT_TRUE(animation_controller->IsAnimating(
      OrganizerPanelAnimations::kOrganizerPanel));

  PinWindow(/*trusted=*/true);
  EXPECT_FALSE(controller->IsOrganizerPanelVisible());
  EXPECT_FALSE(animation_controller->IsAnimating(
      OrganizerPanelAnimations::kOrganizerPanel));
  EXPECT_EQ(std::optional<double>(0.0),
            animation_controller->GetCurrentValue(
                OrganizerPanelAnimations::kOrganizerPanel,
                OrganizerPanelAnimations::kVisibleWidth));
  views::test::RunScheduledLayout(browser_view());
  EXPECT_FALSE(panel_view->IsDrawn());
  EXPECT_FALSE(tab_search_action->GetEnabled());
  EXPECT_FALSE(chrome::IsCommandEnabled(browser(), IDC_TAB_SEARCH));

  chrome::ExecuteCommand(browser(), IDC_TAB_SEARCH);
  EXPECT_FALSE(controller->IsOrganizerPanelVisible());
  chrome::ShowTabSearch(browser());
  EXPECT_FALSE(controller->IsOrganizerPanelVisible());
  tab_search_action->InvokeAction();
  EXPECT_FALSE(controller->IsOrganizerPanelVisible());
  controller->SetOrganizerVisible(true);
  EXPECT_FALSE(controller->IsOrganizerPanelVisible());

  // Exiting locked fullscreen restores opening the organizer panel, and
  // re-entering locked fullscreen dismisses a visible panel.
  UnpinWindow(/*trusted=*/true);
  EXPECT_TRUE(tab_search_action->GetEnabled());
  EXPECT_TRUE(chrome::IsCommandEnabled(browser(), IDC_TAB_SEARCH));
  chrome::ShowTabSearch(browser());
  EXPECT_TRUE(controller->IsOrganizerPanelVisible());
  animation_controller->Reset(OrganizerPanelAnimations::kOrganizerPanel);
  views::test::RunScheduledLayout(browser_view());
  EXPECT_TRUE(panel_view->IsDrawn());

  PinWindow(/*trusted=*/true);
  EXPECT_FALSE(controller->IsOrganizerPanelVisible());
  EXPECT_EQ(std::optional<double>(0.0),
            animation_controller->GetCurrentValue(
                OrganizerPanelAnimations::kOrganizerPanel,
                OrganizerPanelAnimations::kVisibleWidth));
  views::test::RunScheduledLayout(browser_view());
  EXPECT_FALSE(panel_view->IsDrawn());
  EXPECT_FALSE(tab_search_action->GetEnabled());
  EXPECT_FALSE(chrome::IsCommandEnabled(browser(), IDC_TAB_SEARCH));
  UnpinWindow(/*trusted=*/true);
  EXPECT_TRUE(tab_search_action->GetEnabled());
  EXPECT_TRUE(chrome::IsCommandEnabled(browser(), IDC_TAB_SEARCH));
}

INSTANTIATE_TEST_SUITE_P(All,
                         BrowserViewLockedFullscreenOrganizerPanelTestChromeOS,
                         testing::Bool());

namespace {

class BrowserViewLockedFullscreenTabSearchBubbleTestChromeOS
    : public BrowserViewLockedFullscreenTestChromeOS {
 public:
  BrowserViewLockedFullscreenTabSearchBubbleTestChromeOS() {
    // Without preloading, the bubble stays hidden until its WebUI loads,
    // which the pending-bubble test relies on.
    tab_search_feature_list_.InitWithFeatures(
        /*enabled_features=*/{},
        /*disabled_features=*/{organizer_panel::kOrganizerPanel,
                               features::kPreloadTopChromeWebUI});
  }

 protected:
  TabSearchBubbleHost* tab_search_host() {
    return browser_view()->GetTabSearchBubbleHost();
  }

  WebUIBubbleManager* bubble_manager() {
    TabSearchBubbleHost* host = tab_search_host();
    return host ? host->webui_bubble_manager_for_testing() : nullptr;
  }

  void ShowTabSearchBubble() {
    ASSERT_TRUE(tab_search_host()->ShowTabSearchBubble());
    ASSERT_TRUE(bubble_manager()->GetBubbleWidget());
    bubble_manager()->bubble_view_for_testing()->ShowUI();
    ASSERT_TRUE(bubble_manager()->GetBubbleWidget()->IsVisible());
  }

  void WaitForTabSearchBubbleClosed() {
    ASSERT_TRUE(base::test::RunUntil(
        [this]() { return bubble_manager()->GetBubbleWidget() == nullptr; }));
  }

  void CloseTabSearchBubbleAndWait() {
    tab_search_host()->CloseTabSearchBubble();
    WaitForTabSearchBubbleClosed();
  }

 private:
  base::test::ScopedFeatureList tab_search_feature_list_;
};

}  // namespace

IN_PROC_BROWSER_TEST_P(BrowserViewLockedFullscreenTabSearchBubbleTestChromeOS,
                       ClosesTabSearchBubbleInLockedFullscreen) {
  ASSERT_FALSE(organizer_panel::IsOrganizerPanelFeatureEnabled());
  ASSERT_TRUE(tab_search_host());
  ASSERT_TRUE(bubble_manager());

  auto* const browser_actions = BrowserActions::From(browser());
  ASSERT_TRUE(browser_actions);
  actions::ActionItem* const tab_search_action =
      actions::ActionManager::Get().FindAction(
          kActionTabSearch, browser_actions->root_action_item());
  ASSERT_TRUE(tab_search_action);
  EXPECT_TRUE(tab_search_action->GetEnabled());
  EXPECT_TRUE(chrome::IsCommandEnabled(browser(), IDC_TAB_SEARCH));

  // Non-trusted pinning keeps Tab Search available.
  PinWindow(/*trusted=*/false);
  EXPECT_TRUE(tab_search_action->GetEnabled());
  EXPECT_TRUE(chrome::IsCommandEnabled(browser(), IDC_TAB_SEARCH));
  ShowTabSearchBubble();
  CloseTabSearchBubbleAndWait();
  UnpinWindow(/*trusted=*/false);

  // Entering locked fullscreen closes a visible Tab Search bubble and blocks
  // reopening through commands, actions, or direct host calls.
  ShowTabSearchBubble();

  PinWindow(/*trusted=*/true);
  if (views::Widget* widget = bubble_manager()->GetBubbleWidget()) {
    EXPECT_TRUE(widget->IsClosed());
  }
  WaitForTabSearchBubbleClosed();
  EXPECT_FALSE(tab_search_action->GetEnabled());
  EXPECT_FALSE(chrome::IsCommandEnabled(browser(), IDC_TAB_SEARCH));

  chrome::ExecuteCommand(browser(), IDC_TAB_SEARCH);
  EXPECT_EQ(nullptr, bubble_manager()->GetBubbleWidget());
  chrome::ShowTabSearch(browser());
  EXPECT_EQ(nullptr, bubble_manager()->GetBubbleWidget());
  tab_search_action->InvokeAction();
  EXPECT_EQ(nullptr, bubble_manager()->GetBubbleWidget());
  EXPECT_FALSE(tab_search_host()->ShowTabSearchBubble());
  EXPECT_EQ(nullptr, bubble_manager()->GetBubbleWidget());

  // Exiting locked fullscreen restores opening the Tab Search bubble.
  UnpinWindow(/*trusted=*/true);
  EXPECT_TRUE(tab_search_action->GetEnabled());
  EXPECT_TRUE(chrome::IsCommandEnabled(browser(), IDC_TAB_SEARCH));
  ShowTabSearchBubble();
  CloseTabSearchBubbleAndWait();
}

IN_PROC_BROWSER_TEST_P(BrowserViewLockedFullscreenTabSearchBubbleTestChromeOS,
                       ClosesPendingHiddenTabSearchBubbleInLockedFullscreen) {
  ASSERT_FALSE(organizer_panel::IsOrganizerPanelFeatureEnabled());
  ASSERT_TRUE(tab_search_host());
  ASSERT_TRUE(bubble_manager());

  // Create a hidden Tab Search bubble (as while the WebUI is still loading).
  ASSERT_TRUE(tab_search_host()->ShowTabSearchBubble());
  ASSERT_TRUE(bubble_manager()->GetBubbleWidget());
  ASSERT_FALSE(bubble_manager()->GetBubbleWidget()->IsVisible());
  base::WeakPtr<WebUIBubbleDialogView> bubble_view =
      bubble_manager()->bubble_view_for_testing();
  WebUIContentsWrapper* const contents_wrapper =
      bubble_manager()->GetContentsWrapper();
  ASSERT_TRUE(bubble_view);
  ASSERT_TRUE(contents_wrapper);

  PinWindow(/*trusted=*/true);
  if (views::Widget* widget = bubble_manager()->GetBubbleWidget()) {
    EXPECT_TRUE(widget->IsClosed());
  }
  EXPECT_EQ(nullptr, contents_wrapper->GetHost().get());

  // Late ShowUI() arriving after lock entry must not show the bubble.
  contents_wrapper->ShowUI();
  if (bubble_view) {
    bubble_view->ShowUI();
  }
  if (views::Widget* widget = bubble_manager()->GetBubbleWidget()) {
    EXPECT_FALSE(widget->IsVisible());
  }
  WaitForTabSearchBubbleClosed();

  UnpinWindow(/*trusted=*/true);
}

INSTANTIATE_TEST_SUITE_P(All,
                         BrowserViewLockedFullscreenTabSearchBubbleTestChromeOS,
                         testing::Bool());
#endif  // BUILDFLAG(IS_CHROMEOS)
