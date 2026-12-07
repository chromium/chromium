// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stddef.h>

#include <array>

#include "base/format_macros.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/strings/to_string.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/threading/thread_restrictions.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sharing_hub/sharing_hub_features.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/chrome_pages.h"
#include "chrome/browser/ui/frame/window_frame_util.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_view.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/view_ids.h"
#include "chrome/browser/ui/views/find_bar_view.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/contents_web_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_closer.h"
#include "chrome/browser/ui/views/toolbar/webui_test_utils.h"
#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view.h"
#include "chrome/browser/ui/waap/initial_web_ui_manager.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/url_constants.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/base/web_view_focus_helper.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "components/omnibox/browser/autocomplete_match_type.h"
#include "components/omnibox/browser/omnibox_client.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "third_party/blink/public/common/switches.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/test/ui_controls.h"
#include "ui/base/ui_base_features.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/interaction/view_focus_observer.h"
#include "ui/views/test/widget_activation_waiter.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "ui/base/ime/win/tsf_input_scope.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "base/mac/mac_util.h"
#endif

namespace {

using content::RenderViewHost;
using content::WebContents;

const char kSimplePage[] = "/focus/page_with_focus.html";
const char kStealFocusPage[] = "/focus/page_steals_focus.html";
const char kTypicalPage[] = "/focus/typical_page.html";

DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                    kOmniboxFocused);

class BrowserFocusBasicTest : public InProcessBrowserTest {
 public:
  BrowserFocusBasicTest() {
    // interactive_ui_tests set `ui_test_utils::BringBrowserWindowToFront()` for
    // the setup function, which interferes with what the test wants to test so
    // unset it.
    set_global_browser_set_up_function(nullptr);
#if BUILDFLAG(IS_WIN)
    // For CHROME_HEADLESS, which is currently used for browser tests, native
    // window occlusion is turned off. Turn it on to match the production
    // environment.
    base::FieldTrialParams field_trial_params{
        { features::kApplyNativeOcclusionToCompositorType.name,
          features::kApplyNativeOcclusionToCompositorTypeRelease }};
    scoped_feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {{features::kApplyNativeOcclusionToCompositor, field_trial_params},
         { features::kAlwaysTrackNativeWindowOcclusionForTest,
           {} }},
        /*disabled_features=*/{});
#endif
  }

  views::Widget* GetWidgetForBrowser(BrowserWindowInterface* browser) {
    BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser);
    CHECK(browser_view);
    views::Widget* widget = browser_view->GetWidget();
    CHECK(widget);
    return widget;
  }

  bool IsBrowserActive(BrowserWindowInterface* browser) {
    return GetWidgetForBrowser(browser)->IsActive();
  }

  void WaitForToolbarReady(
      BrowserWindowInterface* browser_interface = nullptr) {
    if (!browser_interface) {
      browser_interface = browser();
    }
    WaitForInitialWebUIToolbar(browser_interface);
  }

 private:
#if BUILDFLAG(IS_WIN)
  base::test::ScopedFeatureList scoped_feature_list_;
#endif
};

// A basic test to check that a newly opened browser window has focus and the
// focus is on the omnibox.
IN_PROC_BROWSER_TEST_F(BrowserFocusBasicTest, BrowserFocusedOnCreation) {
  WaitForToolbarReady();
  // Ensure that the initialization of the browser window is completed.
  ui_test_utils::CreateAsyncWidgetRequestWaiter(*browser()).Wait();
  // Widget activation happens asynchronously after window creation on some
  // platforms like Linux so absorb the difference by waiting for the
  // activation.
  views::test::WaitForWidgetActive(GetWidgetForBrowser(browser()), true);
  // Check that when a browser is created, it's active.
  EXPECT_TRUE(IsBrowserActive(browser()));
  ui_test_utils::WaitForViewFocus(browser(), VIEW_ID_OMNIBOX, true);
  EXPECT_TRUE(ui_test_utils::IsViewFocused(browser(), VIEW_ID_OMNIBOX));

  // Use `chrome::OpenEmptyWindow()` instead of directly creating a `Browser`
  // instance with `Browser::Create()` and calling `BrowserView::Show()` like
  // some tests do because this is what the production code does when opening a
  // new window. The difference is that it makes sure that there is at least one
  // tab on the window before calling `BrowserView::Show()`.
  BrowserWindowInterface* browser2 =
      chrome::OpenEmptyWindow(browser()->GetProfile());
  WaitForToolbarReady(browser2);
  ui_test_utils::CreateAsyncWidgetRequestWaiter(*browser2).Wait();
  views::test::WaitForWidgetActive(GetWidgetForBrowser(browser2), true);
  EXPECT_TRUE(IsBrowserActive(browser2));
  ui_test_utils::WaitForViewFocus(browser2, VIEW_ID_OMNIBOX, true);
  EXPECT_TRUE(ui_test_utils::IsViewFocused(browser2, VIEW_ID_OMNIBOX));
}

DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kWebContentsId);

class BrowserFocusTest : public InteractiveBrowserTest {
 public:
  // InteractiveBrowserTest overrides:
  void SetUpOnMainThread() override {
    ASSERT_TRUE(embedded_test_server()->Start());
    InteractiveBrowserTest::SetUpOnMainThread();
    WaitForToolbarReady();
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    // Slow bots are flaky due to slower loading interacting with
    // deferred commits.
    command_line->AppendSwitch(blink::switches::kAllowPreCommitInput);
  }

  bool IsViewFocused(ViewID vid) {
    return ui_test_utils::IsViewFocused(browser(), vid);
  }

  void ClickOnView(ViewID vid) { ui_test_utils::ClickOnView(browser(), vid); }

  // Returns true if `browser()` uses the WebUI location bar rather than the
  // Views omnibox.
  bool UsesWebUILocationBar() {
    return GetWebUIToolbarWebView(browser()) != nullptr;
  }

  // Verifies that the omnibox text is not shown selected after focus has moved
  // away from the omnibox. How to check this depends on the omnibox
  // implementation, so callers must use this instead of asserting on
  // OmniboxView::IsSelectAll() directly.
  //
  // With the Views omnibox, OmniboxViewViews::OnBlur() collapses the displayed
  // selection when focus leaves (it saves the selection in
  // saved_selection_for_focus_change_ so it can be restored on refocus). So if
  // focus moved away correctly, IsSelectAll() returns false.
  //
  // With the WebUI location bar, IsSelectAll() reports the selection that the
  // renderer's <input> remembers across blur. That remembered selection is the
  // equivalent of what OmniboxViewViews saves, not of what it displays, so
  // IsSelectAll() can stay true even though nothing is shown selected. The
  // <input> only paints a selection while it is focused, so there the right
  // check is simply that the omnibox is no longer focused.
  void ExpectOmniboxTextNotShownSelected() {
    if (UsesWebUILocationBar()) {
      ui_test_utils::WaitForViewFocus(browser(), VIEW_ID_OMNIBOX, false);
      EXPECT_FALSE(IsViewFocused(VIEW_ID_OMNIBOX));
    } else {
      OmniboxView* view = BrowserWindow::FromBrowser(browser())
                              ->GetLocationBar()
                              ->GetOmniboxView();
      EXPECT_FALSE(view->IsSelectAll());
    }
  }

  void WaitForToolbarReady(
      BrowserWindowInterface* browser_interface = nullptr) {
    if (!browser_interface) {
      browser_interface = browser();
    }
    WaitForInitialWebUIToolbar(browser_interface);
  }

  // Waits for the WebUI toolbar page's focus state and Mojo pipes to settle
  // with Views focus. No-op when the WebUI toolbar is not enabled.
  void WaitForWebUIToolbarFocusToSettle() {
    WebUIToolbarWebView* webui_toolbar = GetWebUIToolbarWebView(browser());
    if (!webui_toolbar) {
      return;
    }
    // Flushing the pipes is only sufficient once the toolbar page has sent
    // its omnibox focus notification. The page sends it from the omnibox
    // input's `focus`/`blur` handler, and Blink only dispatches those events
    // on the active element once the page itself is focused. That page-level
    // focus state (RenderWidgetHostImpl::SetPageFocus()) travels over the
    // widget input pipe, which is not ordered with respect to the frame
    // interface used by SetInitialFocus() and by the flush below. So when
    // tab traversal moves Views focus onto the toolbar WebView, the omnibox
    // element may already be document.activeElement while the page is not
    // yet focused, and a flush at that point would complete without the
    // focus notification. Wait for the page's focus state to agree with the
    // Views focused view first.
    views::WebView* toolbar_web_view = webui_toolbar->GetWebViewForTesting();
    const bool toolbar_page_focused =
        toolbar_web_view->Contains(GetFocusManager()->GetFocusedView());
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return content::EvalJs(toolbar_web_view->web_contents(),
                             "document.hasFocus()")
                 .ExtractBool() == toolbar_page_focused;
    })) << "Toolbar page focus did not settle to "
        << toolbar_page_focused;
    ASSERT_TRUE(FlushWebUIToolbarPipes(browser()));
  }

  void FocusNextElement(bool reverse) {
    std::vector<content::WebContents*> web_contents = {
        browser()->tab_strip_model()->GetActiveWebContents()};

    WebUIToolbarWebView* webui_toolbar = GetWebUIToolbarWebView(browser());
    if (webui_toolbar) {
      web_contents.push_back(
          webui_toolbar->GetWebViewForTesting()->web_contents());
    }

    ui_test_utils::FocusChangeObserver obs{GetFocusManager(), web_contents};
    ASSERT_TRUE(ui_test_utils::SendKeyPressSync(browser(), ui::VKEY_TAB, false,
                                                reverse, false, false));
    obs.WaitForFocusChange();

    // `obs` may have been woken by the toolbar renderer's frame-level
    // focused-element notification, whereas the omnibox focus state reported
    // by IsViewFocused(VIEW_ID_OMNIBOX) travels over the separate
    // ToolbarUIService pipe. Settle the toolbar pipes so callers observe the
    // state that corresponds to the focus change they just waited for.
    ASSERT_NO_FATAL_FAILURE(WaitForWebUIToolbarFocusToSettle());
  }

  void TestFocusTraversal(bool reverse) {
    SCOPED_TRACE(base::StrCat(
        {"Started focus traversal, reverse=", base::ToString(reverse)}));

    // Move focus one element away from the omnibox.
    ASSERT_TRUE(IsViewFocused(VIEW_ID_OMNIBOX));
    FocusNextElement(reverse);
    EXPECT_FALSE(IsViewFocused(VIEW_ID_OMNIBOX));

    // Traverse the whole focus chain until the omnibox is focused again.
    size_t c = 0;
    while (!IsViewFocused(VIEW_ID_OMNIBOX) && c < kMaxIterations) {
      FocusNextElement(reverse);
      ++c;
    }
    EXPECT_TRUE(c <= kMaxIterations);
    EXPECT_TRUE(IsViewFocused(VIEW_ID_OMNIBOX));
  }

  views::FocusManager* GetFocusManager() {
    BrowserWindow* browser_window = BrowserWindow::FromBrowser(browser());
    CHECK(browser_window, base::NotFatalUntil::M162);
    gfx::NativeWindow window = browser_window->GetNativeWindow();
    CHECK(window, base::NotFatalUntil::M162);
    views::Widget* widget = views::Widget::GetWidgetForNativeWindow(window);
    CHECK(widget, base::NotFatalUntil::M162);
    views::FocusManager* focus_manager = widget->GetFocusManager();
    CHECK(focus_manager, base::NotFatalUntil::M162);
    return focus_manager;
  }

  views::Widget* GetWidgetForBrowser(BrowserWindowInterface* browser) {
    BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser);
    CHECK(browser_view);
    views::Widget* widget = browser_view->GetWidget();
    CHECK(widget);
    return widget;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  constexpr static size_t kMaxIterations = 20;
};

// Test that adding a new foreground tab to a background (inactive) window
// activates that window, while adding a background tab does not.
IN_PROC_BROWSER_TEST_F(BrowserFocusTest,
                       BackgroundWindowActivatedOnNewForegroundTab) {
#if BUILDFLAG(IS_OZONE)
  // TODO(crbug.com/430097333): Wayland doesn't support programmatic window
  // activation. Re-enable when activation is supported.
  if (::ui::OzonePlatform::RunningOnWaylandForTest()) {
    GTEST_SKIP() << "Wayland doesn't support programmatic window activation";
  }
#endif

  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  EXPECT_TRUE(browser()->GetWindow()->IsActive());

  // Create a second browser window and activate it.
  BrowserWindowInterface* browser2 =
      chrome::OpenEmptyWindow(browser()->GetProfile());
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser2));
  EXPECT_TRUE(browser2->GetWindow()->IsActive());
  EXPECT_FALSE(browser()->GetWindow()->IsActive());

  // Adding a background tab to the inactive window should not activate it.
  chrome::AddTabAt(browser(), GURL(chrome::kChromeUINewTabURL), -1,
                   /*foreground=*/false);
  EXPECT_FALSE(browser()->GetWindow()->IsActive());
  EXPECT_TRUE(browser2->GetWindow()->IsActive());

  // Adding a foreground tab to the inactive window should activate it.
  {
    ui_test_utils::BrowserActivationWaiter activation_waiter(browser());
    chrome::AddTabAt(browser(), GURL(chrome::kChromeUINewTabURL), -1,
                     /*foreground=*/true, std::nullopt, /*pinned=*/false,
                     NavigateParams::WindowAction::kShowWindow);
    activation_waiter.WaitForActivation();
    EXPECT_TRUE(browser()->GetWindow()->IsActive());
  }

  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser2));
  EXPECT_TRUE(browser2->GetWindow()->IsActive());
  EXPECT_FALSE(browser()->GetWindow()->IsActive());

  // Opening a new tab to the right in the inactive window should activate it.
  {
    ui_test_utils::BrowserActivationWaiter activation_waiter(browser());
    chrome::NewTabToRight(browser());
    activation_waiter.WaitForActivation();
    EXPECT_TRUE(browser()->GetWindow()->IsActive());
  }

  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser2));
  EXPECT_TRUE(browser2->GetWindow()->IsActive());
  EXPECT_FALSE(browser()->GetWindow()->IsActive());

  // Pinning a tab via the tab context menu in the inactive window should
  // activate it.
  {
    ui_test_utils::BrowserActivationWaiter activation_waiter(browser());
    browser()->GetTabStripModel()->ExecuteContextMenuCommand(
        0, TabStripModel::CommandTogglePinned);
    activation_waiter.WaitForActivation();
    EXPECT_TRUE(browser()->GetWindow()->IsActive());
  }

  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser2));
  EXPECT_TRUE(browser2->GetWindow()->IsActive());
  EXPECT_FALSE(browser()->GetWindow()->IsActive());

  // Adding a tab to a split view via the tab context menu in the inactive
  // window should activate it.
  {
    ui_test_utils::BrowserActivationWaiter activation_waiter(browser());
    browser()->GetTabStripModel()->ExecuteContextMenuCommand(
        browser()->GetTabStripModel()->active_index(),
        TabStripModel::CommandAddToSplit);
    activation_waiter.WaitForActivation();
    EXPECT_TRUE(browser()->GetWindow()->IsActive());
  }

  // Unpin tab 0 and create a group on tab 0 so we can test adding tab 1 to an
  // existing group and adding a tab to a new split from the submenu
  // entrypoints.
  browser()->GetTabStripModel()->SetTabPinned(0, false);
  const tab_groups::TabGroupId group_id =
      browser()->GetTabStripModel()->AddToNewGroup({0});
  browser()->GetTabStripModel()->ActivateTabAt(1);

  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser2));
  EXPECT_TRUE(browser2->GetWindow()->IsActive());
  EXPECT_FALSE(browser()->GetWindow()->IsActive());

  // Adding a tab to an existing group via the tab context menu submenu in the
  // inactive window should activate it.
  {
    ui_test_utils::BrowserActivationWaiter activation_waiter(browser());
    browser()->GetTabStripModel()->ExecuteAddToExistingGroupCommand(
        browser()->GetTabStripModel()->GetTabAtIndex(1)->GetHandle(), group_id);
    activation_waiter.WaitForActivation();
    EXPECT_TRUE(browser()->GetWindow()->IsActive());
  }

  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser2));
  EXPECT_TRUE(browser2->GetWindow()->IsActive());
  EXPECT_FALSE(browser()->GetWindow()->IsActive());

  // Adding a tab to a new split via the tab context menu submenu in the
  // inactive window should activate it.
  {
    ui_test_utils::BrowserActivationWaiter activation_waiter(browser());
    browser()->GetTabStripModel()->ExecuteContextMenuCommand(
        browser()->GetTabStripModel()->GetTabAtIndex(1)->GetHandle(),
        TabStripModel::CommandAddToSplit);
    activation_waiter.WaitForActivation();
    EXPECT_TRUE(browser()->GetWindow()->IsActive());
  }

  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser2));
  EXPECT_TRUE(browser2->GetWindow()->IsActive());
  EXPECT_FALSE(browser()->GetWindow()->IsActive());

  // Closing a tab via the tab context menu in the inactive window should not
  // activate it.
  const int initial_tab_count = browser()->GetTabStripModel()->count();
  browser()->GetTabStripModel()->ExecuteContextMenuCommand(
      0, TabStripModel::CommandCloseTab);
  EXPECT_EQ(initial_tab_count - 1, browser()->GetTabStripModel()->count());
  EXPECT_FALSE(browser()->GetWindow()->IsActive());
  EXPECT_TRUE(browser2->GetWindow()->IsActive());
}

IN_PROC_BROWSER_TEST_F(BrowserFocusTest, ClickingMovesFocus) {
  RunTestSequence(
      InstrumentTab(kWebContentsId),
      PollState(kOmniboxFocused,
                [this]() { return IsViewFocused(VIEW_ID_OMNIBOX); }),
      WaitForState(kOmniboxFocused, true),
      // Click on the tab container and check that it has focus.
      MoveMouseTo(ContentsWebView::kContentsWebViewElementId), ClickMouse(),
      WaitForState(kOmniboxFocused, false),
      // Click on the omnibox and check that it has focus.
      MoveMouseTo(kOmniboxElementId), ClickMouse(),
      WaitForState(kOmniboxFocused, true));
}

IN_PROC_BROWSER_TEST_F(BrowserFocusTest, BrowsersRememberFocus) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  const GURL url = embedded_test_server()->GetURL(kSimplePage);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  gfx::NativeWindow window = browser()->GetWindow()->GetNativeWindow();

  // The focus should be on the Tab contents.
  ui_test_utils::WaitForViewFocus(browser(), VIEW_ID_TAB_CONTAINER, true);
  ASSERT_TRUE(IsViewFocused(VIEW_ID_TAB_CONTAINER));
  // Now hide the window, show it again, the focus should not have changed.
  ui_test_utils::HideNativeWindow(window);
  ASSERT_TRUE(ui_test_utils::ShowAndFocusNativeWindow(window));
  ui_test_utils::WaitForViewFocus(browser(), VIEW_ID_TAB_CONTAINER, true);
  ASSERT_TRUE(IsViewFocused(VIEW_ID_TAB_CONTAINER));

  chrome::FocusLocationBar(browser());
  ui_test_utils::WaitForViewFocus(browser(), VIEW_ID_OMNIBOX, true);
  ASSERT_TRUE(IsViewFocused(VIEW_ID_OMNIBOX));
  // Hide the window, show it again, the focus should not have changed.
  ui_test_utils::HideNativeWindow(window);
  ASSERT_TRUE(ui_test_utils::ShowAndFocusNativeWindow(window));
  ui_test_utils::WaitForViewFocus(browser(), VIEW_ID_OMNIBOX, true);
  ASSERT_TRUE(IsViewFocused(VIEW_ID_OMNIBOX));
}

// Tabs remember focus.
// TODO(crbug.com/594173243): Flakes/times out on Linux MSan Tests.
#if defined(MEMORY_SANITIZER)
#define MAYBE_TabsRememberFocus DISABLED_TabsRememberFocus
#else
#define MAYBE_TabsRememberFocus TabsRememberFocus
#endif
IN_PROC_BROWSER_TEST_F(BrowserFocusTest, MAYBE_TabsRememberFocus) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  const GURL url = embedded_test_server()->GetURL(kSimplePage);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  // Create several tabs.
  for (int i = 0; i < 4; ++i) {
    chrome::AddSelectedTabWithURL(browser(), url, ui::PAGE_TRANSITION_TYPED);
  }

  // Alternate focus for the tab.
  const std::array<std::array<const bool, 5>, 3> kFocusPage = {{
      {true, true, true, true, false},
      {false, false, false, false, false},
      {false, true, false, true, false},
  }};

  for (int i = 0; i < 3; i++) {
    for (int j = 0; j < 5; j++) {
      // Activate the tab.
      browser()->tab_strip_model()->ActivateTabAt(
          j, TabStripUserGestureDetails(
                 TabStripUserGestureDetails::GestureType::kOther));

      // Activate the location bar or the page.
      if (kFocusPage[i][j]) {
        browser()->tab_strip_model()->GetWebContentsAt(j)->Focus();
        ui_test_utils::WaitForViewFocus(browser(), VIEW_ID_TAB_CONTAINER, true);
      } else {
        chrome::FocusLocationBar(browser());
        ui_test_utils::WaitForViewFocus(browser(), VIEW_ID_OMNIBOX, true);
      }
    }

    // Now come back to the tab and check the right view is focused.
    for (int j = 0; j < 5; j++) {
      // Activate the tab.
      browser()->tab_strip_model()->ActivateTabAt(
          j, TabStripUserGestureDetails(
                 TabStripUserGestureDetails::GestureType::kOther));

      ViewID vid = kFocusPage[i][j] ? VIEW_ID_TAB_CONTAINER : VIEW_ID_OMNIBOX;
      ui_test_utils::WaitForViewFocus(browser(), vid, true);
    }

    browser()->tab_strip_model()->ActivateTabAt(
        0, TabStripUserGestureDetails(
               TabStripUserGestureDetails::GestureType::kOther));
    // Try the above, but with ctrl+tab. Since tab normally changes focus,
    // this has regressed in the past. Loop through several times to be sure.
    for (int j = 0; j < 15; j++) {
      ViewID vid =
          kFocusPage[i][j % 5] ? VIEW_ID_TAB_CONTAINER : VIEW_ID_OMNIBOX;
      ui_test_utils::WaitForViewFocus(browser(), vid, true);
      ASSERT_TRUE(ui_test_utils::SendKeyPressSync(browser(), ui::VKEY_TAB, true,
                                                  false, false, false));
      // Wait for tab switch to complete.
      int expected_next_tab = (j + 1) % 5;
      ASSERT_TRUE(base::test::RunUntil([&]() {
        return browser()->tab_strip_model()->active_index() ==
               expected_next_tab;
      }));
    }

    // As above, but with ctrl+shift+tab.
    browser()->tab_strip_model()->ActivateTabAt(
        4, TabStripUserGestureDetails(
               TabStripUserGestureDetails::GestureType::kOther));
    for (int j = 14; j >= 0; --j) {
      ViewID vid =
          kFocusPage[i][j % 5] ? VIEW_ID_TAB_CONTAINER : VIEW_ID_OMNIBOX;
      ui_test_utils::WaitForViewFocus(browser(), vid, true);
      ASSERT_TRUE(ui_test_utils::SendKeyPressSync(browser(), ui::VKEY_TAB, true,
                                                  true, false, false));
      // Wait for tab switch to complete.
      int expected_next_tab = (j + 4) % 5;
      ASSERT_TRUE(base::test::RunUntil([&]() {
        return browser()->tab_strip_model()->active_index() ==
               expected_next_tab;
      }));
    }
  }
}

#if BUILDFLAG(IS_WIN)
// Leaves `browser` with two tabs of `url`. The second one is active and has a
// focused, selected contenteditable in an about:blank iframe, like the editing
// iframe Google Slides uses.
void OpenTabWithFocusedEditable(BrowserWindowInterface* browser,
                                const GURL& url,
                                content::WebContents** tab) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser, url));
  chrome::AddSelectedTabWithURL(browser, url, ui::PAGE_TRANSITION_TYPED);
  *tab = browser->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::WaitForLoadStop(*tab));
  ASSERT_TRUE(content::ExecJs(*tab, R"(
    const frame = document.createElement('iframe');
    document.body.appendChild(frame);
    const doc = frame.contentDocument;
    doc.body.contentEditable = 'true';
    doc.body.textContent = 'hello';
    frame.contentWindow.focus();
    doc.body.focus();
    frame.contentWindow.getSelection().setBaseAndExtent(
        doc.body.firstChild, 1, doc.body.firstChild, 3);
  )"));
  ASSERT_EQ(true, content::EvalJs(*tab, R"(
    (() => {
      const doc = document.querySelector('iframe').contentDocument;
      return doc.hasFocus() && doc.activeElement === doc.body;
    })()
  )"));
}

// The param is whether the test runs in an incognito window.
class BrowserFocusInputScopeTest : public BrowserFocusTest,
                                   public testing::WithParamInterface<bool> {};

// Regression test for crbug.com/344961539. Slides keeps its editing state in
// an about:blank iframe. SetInputScope() makes TSF request a lock on the
// focused text store. With Slides' braille support on, calling it every time a
// tab was shown changed the page's selection and made Slides flip between
// slides. A TSF client that reacts like that can't be attached in a test, so
// check the cause instead: showing a tab with a focused editable must not call
// SetInputScope().
IN_PROC_BROWSER_TEST_P(BrowserFocusInputScopeTest,
                       ShowingTabDoesNotCallSetInputScopeWithFocusedEditable) {
  BrowserWindowInterface* browser_window = browser();
  if (GetParam()) {
    browser_window = CreateIncognitoBrowser();
    ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser_window));
  }
  content::WebContents* tab = nullptr;
  ASSERT_NO_FATAL_FAILURE(OpenTabWithFocusedEditable(
      browser_window, embedded_test_server()->GetURL(kSimplePage), &tab));

  int set_input_scope_calls = 0;
  ui::tsf_inputscope::ScopedSetInputScopeCallbackForTesting scoped_callback(
      base::BindLambdaForTesting(
          [&](HWND, InputScope) { ++set_input_scope_calls; }));

  // Switch away from and back to the tab several times.
  TabStripModel* tab_strip = browser_window->GetTabStripModel();
  for (int i = 0; i < 5; ++i) {
    for (int index : {0, 1}) {
      tab_strip->ActivateTabAt(
          index, TabStripUserGestureDetails(
                     TabStripUserGestureDetails::GestureType::kOther));
    }
  }

  // Guard against passing vacuously: the tab must be showing again, with the
  // editable focused.
  ASSERT_EQ(tab, tab_strip->GetActiveWebContents());
  ASSERT_EQ("visible", content::EvalJs(tab, "document.visibilityState"));
  ASSERT_TRUE(tab->GetRenderWidgetHostView()->HasFocus());
  ASSERT_EQ(true, content::EvalJs(tab, R"(
    (() => {
      const doc = document.querySelector('iframe').contentDocument;
      return doc.activeElement === doc.body;
    })()
  )"));
  EXPECT_EQ(0, set_input_scope_calls);
}

INSTANTIATE_TEST_SUITE_P(All,
                         BrowserFocusInputScopeTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "Incognito" : "Regular";
                         });
#endif  // BUILDFLAG(IS_WIN)

// Tabs remember focus with find-in-page box.
#if BUILDFLAG(IS_MAC)
// TODO(https://crbug.com/40268465): Re-enable when child widget focus manager
// relationship is fixed.
#define MAYBE_TabsRememberFocusFindInPage DISABLED_TabsRememberFocusFindInPage
#else
#define MAYBE_TabsRememberFocusFindInPage TabsRememberFocusFindInPage
#endif
IN_PROC_BROWSER_TEST_F(BrowserFocusTest, MAYBE_TabsRememberFocusFindInPage) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  const GURL url = embedded_test_server()->GetURL(kSimplePage);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  chrome::Find(browser());
  ui_test_utils::FindInPage(
      browser()->tab_strip_model()->GetActiveWebContents(), u"a", true, false,
      nullptr, nullptr);
  ui_test_utils::WaitForViewFocus(browser(), VIEW_ID_FIND_IN_PAGE_TEXT_FIELD,
                                  true);
  ASSERT_TRUE(IsViewFocused(VIEW_ID_FIND_IN_PAGE_TEXT_FIELD));

  // Focus the location bar.
  chrome::FocusLocationBar(browser());
  ui_test_utils::WaitForViewFocus(browser(), VIEW_ID_OMNIBOX, true);

  // Create a 2nd tab.
  chrome::AddSelectedTabWithURL(browser(), url, ui::PAGE_TRANSITION_TYPED);

  // Focus should be on the recently opened tab page.
  ui_test_utils::WaitForViewFocus(browser(), VIEW_ID_TAB_CONTAINER, true);
  ASSERT_TRUE(IsViewFocused(VIEW_ID_TAB_CONTAINER));

  // Select 1st tab, focus should still be on the location-bar.
  // (bug http://crbug.com/41007822)
  browser()->tab_strip_model()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  ui_test_utils::WaitForViewFocus(browser(), VIEW_ID_OMNIBOX, true);
  ASSERT_TRUE(IsViewFocused(VIEW_ID_OMNIBOX));

  // Now open the find box again, switch to another tab and come back, the focus
  // should return to the find box.
  chrome::Find(browser());
  ui_test_utils::WaitForViewFocus(browser(), VIEW_ID_FIND_IN_PAGE_TEXT_FIELD,
                                  true);
  ASSERT_TRUE(IsViewFocused(VIEW_ID_FIND_IN_PAGE_TEXT_FIELD));
  browser()->tab_strip_model()->ActivateTabAt(
      1, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  ui_test_utils::WaitForViewFocus(browser(), VIEW_ID_TAB_CONTAINER, true);
  ASSERT_TRUE(IsViewFocused(VIEW_ID_TAB_CONTAINER));
  browser()->tab_strip_model()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  ui_test_utils::WaitForViewFocus(browser(), VIEW_ID_FIND_IN_PAGE_TEXT_FIELD,
                                  true);
  ASSERT_TRUE(IsViewFocused(VIEW_ID_FIND_IN_PAGE_TEXT_FIELD));
}

// Background window does not steal focus.
IN_PROC_BROWSER_TEST_F(BrowserFocusTest, BackgroundBrowserDontStealFocus) {
  // Ensure the browser process state is in sync with the WindowServer process.
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  // Open a new browser window.
  BrowserWindowInterface* background_browser = CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(browser()->GetProfile(),
                                /*from_user_gesture=*/true));
  chrome::AddTabAt(background_browser, GURL(), -1, true);
  background_browser->GetWindow()->Show();

  const GURL steal_focus_url = embedded_test_server()->GetURL(kStealFocusPage);
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(background_browser, steal_focus_url));

  // The navigation will activate |background_browser|. Except, on some
  // platforms, that may be asynchronous. Ensure the activation is properly
  // reflected in the browser process by activating again.
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(background_browser));
  EXPECT_TRUE(background_browser->GetWindow()->IsActive());

  // Activate the first browser (again). Note BringBrowserWindowToFront() does
  // Show() and Focus(), but not Activate(), which is needed for Desktop Linux.
  browser()->GetWindow()->Activate();
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  EXPECT_TRUE(browser()->GetWindow()->IsActive());
  ASSERT_TRUE(content::ExecJs(
      background_browser->GetTabStripModel()->GetActiveWebContents(),
      "stealFocus();"));

  // Try flushing tasks. Note that on Mac and Desktop Linux, window activation
  // is asynchronous. There's no way to guarantee that the WindowServer process
  // has actually activated a window without waiting for the activation event.
  // But this test is checking that _no_ activation event occurs. So there is
  // nothing to wait for. So, assuming the test fails and |unfocused_browser|
  // _did_ activate, the expectation below still isn't guaranteed to fail after
  // flushing run loops.
  content::RunAllTasksUntilIdle();

  // Make sure the first browser is still active.
  EXPECT_TRUE(browser()->GetWindow()->IsActive());
}

// Page cannot steal focus when focus is on location bar.
IN_PROC_BROWSER_TEST_F(BrowserFocusTest, LocationBarLockFocus) {
  // Open the page that steals focus.
  const GURL url = embedded_test_server()->GetURL(kStealFocusPage);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  chrome::FocusLocationBar(browser());
  ui_test_utils::WaitForViewFocus(browser(), VIEW_ID_OMNIBOX, true);

  ASSERT_TRUE(content::ExecJs(
      browser()->tab_strip_model()->GetActiveWebContents(), "stealFocus();"));

  // Make sure the location bar is still focused.
  ASSERT_TRUE(IsViewFocused(VIEW_ID_OMNIBOX));
}

// Test forward and reverse focus traversal on a typical page.
IN_PROC_BROWSER_TEST_F(BrowserFocusTest, FocusTraversal) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  const GURL url = embedded_test_server()->GetURL(kTypicalPage);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  std::vector<content::WebContents*> web_contents = {
      browser()->tab_strip_model()->GetActiveWebContents()};
  WebUIToolbarWebView* webui_toolbar = GetWebUIToolbarWebView(browser());
  if (webui_toolbar) {
    web_contents.push_back(
        webui_toolbar->GetWebViewForTesting()->web_contents());
  }

  ui_test_utils::FocusChangeObserver obs{GetFocusManager(), web_contents};
  chrome::FocusLocationBar(browser());
  obs.WaitForFocusChange();
  ui_test_utils::WaitForViewFocus(browser(), VIEW_ID_OMNIBOX, true);
  ASSERT_TRUE(IsViewFocused(VIEW_ID_OMNIBOX));

  // With the WebUI location bar, the focus request above is acknowledged by
  // the renderer asynchronously, and it is that acknowledgement which starts
  // zero-suggest. Make sure it has been processed before waiting for
  // autocomplete to finish, so that the popup state is final when we close
  // the popup below.
  if (webui_toolbar) {
    ASSERT_TRUE(FlushWebUIToolbarPipes(browser()));
  }
  ui_test_utils::WaitForAutocompleteDone(browser());

  // Simulate ESC being pressed to close the omnibox suggestions popup.
  omnibox::OmniboxPopupCloser::From(browser())->CloseWithReason(
      omnibox::PopupCloseReason::kEscapeKeyPressed);

  // The WebUI omnibox decides whether Tab is focus traversal or a popup key
  // from the popup-open flag the browser pushes to it. Make sure it has seen
  // the popup close before the first Tab is sent; otherwise it swallows the
  // key and forwards it to the (now closed) popup instead.
  if (webui_toolbar) {
    ASSERT_TRUE(FlushWebUIToolbarPipes(browser()));
  }

  // Loop through the focus chain twice in each direction for good measure.
  TestFocusTraversal(false);
  TestFocusTraversal(false);
  TestFocusTraversal(true);
  TestFocusTraversal(true);
}

// Test that find-in-page UI can request focus, even when it is already open.
IN_PROC_BROWSER_TEST_F(BrowserFocusTest, FindFocusTest) {
  RunTestSequence(
      InstrumentTab(kWebContentsId),
      PollState(kOmniboxFocused,
                [this]() { return IsViewFocused(VIEW_ID_OMNIBOX); }),
      ObserveState(views::test::kCurrentFocusedViewId,
                   GetWidgetForBrowser(browser())),
      Do([this]() { chrome::Find(browser()); }),
      WaitForState(views::test::kCurrentFocusedViewId, FindBarView::kTextField),
      MoveMouseTo(kOmniboxElementId), ClickMouse(),
      WaitForState(kOmniboxFocused, true),
      Do([this]() { chrome::Find(browser()); }),
      WaitForState(views::test::kCurrentFocusedViewId,
                   FindBarView::kTextField));
}

// Makes sure the focus is in the right location when opening the different
// types of tabs.
IN_PROC_BROWSER_TEST_F(BrowserFocusTest, TabInitialFocus) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  // Open the history tab, focus should be on the tab contents.
  chrome::ShowHistory(browser());
  ASSERT_NO_FATAL_FAILURE(EXPECT_TRUE(content::WaitForLoadStop(
      browser()->tab_strip_model()->GetActiveWebContents())));
  ui_test_utils::WaitForViewFocus(browser(), VIEW_ID_TAB_CONTAINER, true);
  EXPECT_TRUE(IsViewFocused(VIEW_ID_TAB_CONTAINER));

  // Open the new tab, focus should be on the location bar.
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  ASSERT_NO_FATAL_FAILURE(EXPECT_TRUE(content::WaitForLoadStop(
      browser()->tab_strip_model()->GetActiveWebContents())));
  ui_test_utils::WaitForViewFocus(browser(), VIEW_ID_OMNIBOX, true);
  EXPECT_TRUE(IsViewFocused(VIEW_ID_OMNIBOX));

  // Open the download tab, focus should be on the tab contents.
  chrome::ShowDownloads(browser());
  ASSERT_NO_FATAL_FAILURE(EXPECT_TRUE(content::WaitForLoadStop(
      browser()->tab_strip_model()->GetActiveWebContents())));
  ui_test_utils::WaitForViewFocus(browser(), VIEW_ID_TAB_CONTAINER, true);
  EXPECT_TRUE(IsViewFocused(VIEW_ID_TAB_CONTAINER));

  // Open about:blank, focus should be on the location bar.
  chrome::AddSelectedTabWithURL(browser(), GURL(url::kAboutBlankURL),
                                ui::PAGE_TRANSITION_LINK);
  ASSERT_NO_FATAL_FAILURE(EXPECT_TRUE(content::WaitForLoadStop(
      browser()->tab_strip_model()->GetActiveWebContents())));
  ui_test_utils::WaitForViewFocus(browser(), VIEW_ID_OMNIBOX, true);
  EXPECT_TRUE(IsViewFocused(VIEW_ID_OMNIBOX));
}

// Tests that focus goes where expected when using reload.
IN_PROC_BROWSER_TEST_F(BrowserFocusTest, FocusOnReload) {
  // Open the new tab, reload.
  {
    auto& contents = chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
    content::WaitForLoadStop(&contents);
  }
  content::RunAllPendingInMessageLoop();

  {
    content::LoadStopObserver observer(
        browser()->tab_strip_model()->GetActiveWebContents());
    chrome::Reload(browser(), ui::mojom::WindowOpenDisposition::kCurrentTab);
    observer.Wait();
  }
  // Focus should stay on the location bar.
  ui_test_utils::WaitForViewFocus(browser(), VIEW_ID_OMNIBOX, true);
  ASSERT_TRUE(IsViewFocused(VIEW_ID_OMNIBOX));

  // Open a regular page, focus the location bar, reload.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL(kSimplePage)));
  chrome::FocusLocationBar(browser());
  ui_test_utils::WaitForViewFocus(browser(), VIEW_ID_OMNIBOX, true);
  ASSERT_TRUE(IsViewFocused(VIEW_ID_OMNIBOX));
  {
    content::LoadStopObserver observer(
        browser()->tab_strip_model()->GetActiveWebContents());
    chrome::Reload(browser(), ui::mojom::WindowOpenDisposition::kCurrentTab);
    observer.Wait();
  }

  // Focus should now be on the tab contents.
  chrome::ShowDownloads(browser());
  ui_test_utils::WaitForViewFocus(browser(), VIEW_ID_TAB_CONTAINER, true);
  ASSERT_TRUE(IsViewFocused(VIEW_ID_TAB_CONTAINER));
}

// Tests that focus goes where expected when using reload on a crashed tab.
#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_LINUX)
// Hangy, http://crbug.com/41182734.
#define MAYBE_FocusOnReloadCrashedTab DISABLED_FocusOnReloadCrashedTab
#else
#define MAYBE_FocusOnReloadCrashedTab FocusOnReloadCrashedTab
#endif
IN_PROC_BROWSER_TEST_F(BrowserFocusTest, MAYBE_FocusOnReloadCrashedTab) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  // Open a regular page, crash, reload.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL(kSimplePage)));
  content::CrashTab(browser()->tab_strip_model()->GetActiveWebContents());
  {
    content::LoadStopObserver observer(
        browser()->tab_strip_model()->GetActiveWebContents());
    chrome::Reload(browser(), ui::mojom::WindowOpenDisposition::kCurrentTab);
    observer.Wait();
  }

  // Focus should now be on the tab contents.
  chrome::ShowDownloads(browser());
  ASSERT_TRUE(IsViewFocused(VIEW_ID_TAB_CONTAINER));
}

// Tests that focus goes to frame after crashed tab.
// TODO(shrikant): Find out where the focus should be deterministically.
// Currently focused_view after crash seem to be non null in debug mode
// (invalidated pointer 0xcccccc).
IN_PROC_BROWSER_TEST_F(BrowserFocusTest, DISABLED_FocusAfterCrashedTab) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));

  content::CrashTab(browser()->tab_strip_model()->GetActiveWebContents());

  ASSERT_TRUE(IsViewFocused(VIEW_ID_TAB_CONTAINER));
}

// Tests that when omnibox triggers a navigation, then the focus is moved into
// the current tab.
IN_PROC_BROWSER_TEST_F(BrowserFocusTest, NavigateFromOmnibox) {
  const GURL url = embedded_test_server()->GetURL("/title1.html");

  // Focus the Omnibox.
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  chrome::FocusLocationBar(browser());
  ui_test_utils::WaitForViewFocus(browser(), VIEW_ID_OMNIBOX, true);
  // With the WebUI location bar, `FocusLocationBar()` marks the browser-side
  // edit model focused synchronously while sending the DOM focus request to the
  // toolbar renderer asynchronously over Mojo. Settle toolbar focus and pipes
  // before setting text and sending Enter so the key press lands on the focused
  // `<input>`.
  ASSERT_NO_FATAL_FAILURE(WaitForWebUIToolbarFocusToSettle());
  OmniboxView* view =
      BrowserWindow::FromBrowser(browser())->GetLocationBar()->GetOmniboxView();

  // Simulate typing a URL into the omnibox.
  view->SetUserText(base::UTF8ToUTF16(url.spec()));
  EXPECT_TRUE(IsViewFocused(VIEW_ID_OMNIBOX));
  EXPECT_FALSE(view->IsSelectAll());

  // Verifies that the omnibox text is not shown selected. This is a regression
  // test for https://crbug.com/40672172: Update() selects all of the text while
  // the omnibox is still focused, and the navigation must move focus away
  // before that selection can be painted. See
  // ExpectOmniboxTextNotShownSelected() for why this is not a plain
  // IsSelectAll() check.

  // Simulate pressing Enter and wait until the navigation starts.
  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  content::TestNavigationManager nav_manager(web_contents, url);
  ASSERT_TRUE(
      ui_controls::SendKeyPress(browser()->GetWindow()->GetNativeWindow(),
                                ui::VKEY_RETURN, false, false, false, false));
  ASSERT_TRUE(nav_manager.WaitForRequestStart());

  // Verify that a navigation has started.
  EXPECT_TRUE(web_contents->GetController().GetPendingEntry());
  ExpectOmniboxTextNotShownSelected();
  // Intentionally not asserting anything else about IsViewFocused in this
  // _intermediate_ state.

  // Wait for the navigation to finish and verify final, steady state.
  ASSERT_TRUE(nav_manager.WaitForNavigationFinished());
  EXPECT_TRUE(nav_manager.was_successful());
  EXPECT_EQ(url, web_contents->GetLastCommittedURL());
  ui_test_utils::WaitForViewFocus(browser(), VIEW_ID_TAB_CONTAINER, true);
  EXPECT_TRUE(IsViewFocused(VIEW_ID_TAB_CONTAINER));
  ExpectOmniboxTextNotShownSelected();
}

// Tests that when a new tab is opened from the omnibox, the focus is moved from
// the omnibox for the current tab.
IN_PROC_BROWSER_TEST_F(BrowserFocusTest, NavigateFromOmniboxIntoNewTab) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  const GURL url = embedded_test_server()->GetURL("/title1.html");
  const GURL url2 = embedded_test_server()->GetURL("/title2.html");

  // Navigate to url.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  // Focus the omnibox.
  chrome::FocusLocationBar(browser());
  ui_test_utils::WaitForViewFocus(browser(), VIEW_ID_OMNIBOX, true);

  OmniboxClient* omnibox_client = BrowserWindow::FromBrowser(browser())
                                      ->GetLocationBar()
                                      ->GetOmniboxController()
                                      ->client();

  // Simulate an alt-enter.
  omnibox_client->OnAutocompleteAccept(
      url2, nullptr, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui::PAGE_TRANSITION_TYPED,
      omnibox::AutocompleteMatchType::kUrlWhatYouTyped, base::TimeTicks(),
      false, false, std::u16string(), AutocompleteMatch(), AutocompleteMatch());

  // Make sure the second tab is selected.
  EXPECT_EQ(1, browser()->tab_strip_model()->active_index());

  // The tab contents should have the focus in the second tab.
  ui_test_utils::WaitForViewFocus(browser(), VIEW_ID_TAB_CONTAINER, true);
  EXPECT_TRUE(IsViewFocused(VIEW_ID_TAB_CONTAINER));

  // Go back to the first tab. The focus should not be in the omnibox.
  chrome::SelectPreviousTab(browser());
  EXPECT_EQ(0, browser()->tab_strip_model()->active_index());
  ui_test_utils::WaitForViewFocus(browser(), VIEW_ID_OMNIBOX, false);
  EXPECT_FALSE(IsViewFocused(VIEW_ID_OMNIBOX));
}

IN_PROC_BROWSER_TEST_F(BrowserFocusTest, OmniboxFocusesOnNewTab) {
  RunTestSequence(
      InstrumentTab(kWebContentsId),
      PollState(kOmniboxFocused,
                [this]() { return IsViewFocused(VIEW_ID_OMNIBOX); }),
      WaitForState(kOmniboxFocused, true));
}

// TODO(crbug.com/370117091): This currently tests the incorrect behavior that
// causes the omnibox to *not* get focus when going back to a new tab page via
// the history. Update this test when the bug is fixed.
IN_PROC_BROWSER_TEST_F(BrowserFocusTest, OmniboxFocusStateAcrossHistory) {
  const GURL title1_url = embedded_test_server()->GetURL("/title1.html");
  const GURL ntp_url = chrome::ChromeUINewTabURLAsGURL();
  RunTestSequence(
      InstrumentTab(kWebContentsId),
      PollState(kOmniboxFocused,
                [this]() { return IsViewFocused(VIEW_ID_OMNIBOX); }),
      ObserveState(views::test::kCurrentFocusedViewId,
                   GetWidgetForBrowser(browser())),
      NavigateWebContents(kWebContentsId, ntp_url),
      NavigateWebContents(kWebContentsId, title1_url),
      MoveMouseTo(ContentsWebView::kContentsWebViewElementId), ClickMouse(),
      // Navigate back. Check that the location bar is not focused. This should
      // focus the location bar, but that is not the current behavior.
      PressButton(kToolbarBackButtonElementId),
      WaitForWebContentsNavigation(kWebContentsId, ntp_url),
      WaitForState(kOmniboxFocused, false),
      // Navigate forward. Should focus the body.
      PressButton(kToolbarForwardButtonElementId),
      WaitForWebContentsNavigation(kWebContentsId, title1_url),
      WaitForState(views::test::kCurrentFocusedViewId,
                   ContentsWebView::kContentsWebViewElementId));
}

// Ensure that crbug.com/40083350 does not regress. This test checks that the
// Omnibox does not get focused when loading about:blank in a case where it's
// not the startup URL, e.g. when a page opens a popup to about:blank, with a
// null opener, and then navigates it. This is a potential security issue; see
// comments in |WebContentsImpl::FocusLocationBarByDefault|.
IN_PROC_BROWSER_TEST_F(BrowserFocusTest, AboutBlankNavigationLocationTest) {
  const GURL url1 = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url1));

  TabStripModel* tab_strip = browser()->tab_strip_model();
  WebContents* web_contents = tab_strip->GetActiveWebContents();

  const GURL url2 = embedded_test_server()->GetURL("/title2.html");
  const std::string spoof =
      "var w = window.open('about:blank'); w.opener = null;"
      "w.document.location = '" +
      url2.spec() + "';";

  ASSERT_TRUE(content::ExecJs(web_contents, spoof));
  EXPECT_EQ(url1, web_contents->GetVisibleURL());
  // After running the spoof code, |GetActiveWebContents| returns the new tab,
  // not the same as |web_contents|.
  ASSERT_NO_FATAL_FAILURE(EXPECT_TRUE(content::WaitForLoadStop(
      browser()->tab_strip_model()->GetActiveWebContents())));
  EXPECT_FALSE(IsViewFocused(VIEW_ID_OMNIBOX));
}

// Regression test for https://crbug.com/40086361.  This ensures that the
// omnibox does not get focused if another tab in the same window navigates to
// the New Tab Page, since that can scroll the origin of the selected tab out of
// view.
IN_PROC_BROWSER_TEST_F(BrowserFocusTest, NoFocusForBackgroundNTP) {
  // Start at the NTP and navigate to a test page.  We will later go back to the
  // NTP, which gives the omnibox focus in some cases.
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));

  TabStripModel* tab_strip = browser()->tab_strip_model();
  WebContents* opener_web_contents = tab_strip->GetActiveWebContents();

  // Open a second tab from the test page.
  const GURL new_url = embedded_test_server()->GetURL("/title2.html");
  const std::string open_script = "window.open('" + new_url.spec() + "');";
  content::WebContentsAddedObserver open_observer;
  ASSERT_TRUE(content::ExecJs(opener_web_contents, open_script));
  WebContents* new_web_contents = open_observer.GetWebContents();

  // Tell the first (non-selected) tab to go back.  This should not give the
  // omnibox focus, since the navigation occurred in a different tab.  Otherwise
  // the focus may scroll the origin out of view, making a spoof possible.
  const std::string go_back_script = "window.opener.history.back();";
  content::TestNavigationObserver back_observer(opener_web_contents);
  ASSERT_TRUE(content::ExecJs(new_web_contents, go_back_script));
  back_observer.Wait();
  EXPECT_FALSE(IsViewFocused(VIEW_ID_OMNIBOX));
}

// Tests that the location bar is focusable when showing, which is the case in
// popup windows.
// TODO(crbug.com/40794922): Flaky on Linux.
// TODO(crbug.com/41493632): Broken since CR2023.
IN_PROC_BROWSER_TEST_F(BrowserFocusTest, DISABLED_PopupLocationBar) {
  BrowserWindowInterface* popup_browser =
      CreateBrowserForPopup(browser()->GetProfile());

  // Make sure the popup is in the front. Otherwise the test is flaky.
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(popup_browser));

  ui_test_utils::FocusView(popup_browser, VIEW_ID_TAB_CONTAINER);
  EXPECT_TRUE(
      ui_test_utils::IsViewFocused(popup_browser, VIEW_ID_TAB_CONTAINER));

  ASSERT_TRUE(ui_test_utils::SendKeyPressSync(popup_browser, ui::VKEY_TAB,
                                              false, false, false, false));
  ui_test_utils::WaitForViewFocus(popup_browser, VIEW_ID_LOCATION_ICON, true);

  ASSERT_TRUE(ui_test_utils::SendKeyPressSync(popup_browser, ui::VKEY_TAB,
                                              false, false, false, false));
  ui_test_utils::WaitForViewFocus(popup_browser, VIEW_ID_OMNIBOX, true);

  ASSERT_TRUE(ui_test_utils::SendKeyPressSync(popup_browser, ui::VKEY_TAB,
                                              false, false, false, false));
  if (sharing_hub::HasPageAction(browser()->GetProfile(), true)) {
    ui_test_utils::WaitForViewFocus(popup_browser, VIEW_ID_SHARING_HUB_BUTTON,
                                    true);
    ASSERT_TRUE(ui_test_utils::SendKeyPressSync(popup_browser, ui::VKEY_TAB,
                                                false, false, false, false));
  }

  ui_test_utils::WaitForViewFocus(popup_browser, VIEW_ID_TAB_CONTAINER, true);
}

// Tests that the location bar is not focusable when hidden, which is the case
// in app windows.
IN_PROC_BROWSER_TEST_F(BrowserFocusTest, AppLocationBar) {
  BrowserWindowInterface* app_browser =
      CreateBrowserForApp("foo", browser()->GetProfile());

  // Make sure the app window is in the front. Otherwise the test is flaky.
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(app_browser));

  ui_test_utils::FocusView(app_browser, VIEW_ID_TAB_CONTAINER);
  EXPECT_TRUE(ui_test_utils::IsViewFocused(app_browser, VIEW_ID_TAB_CONTAINER));

  ASSERT_TRUE(ui_test_utils::SendKeyPressSync(app_browser, ui::VKEY_TAB, false,
                                              false, false, false));
  base::RunLoop().RunUntilIdle();
  ui_test_utils::WaitForViewFocus(app_browser, VIEW_ID_TAB_CONTAINER, true);
}

// Regression test for crbug.com/40624231.
IN_PROC_BROWSER_TEST_F(
    BrowserFocusTest,
    ClosingBackgroundSameProcessTabRestoresFocusToActiveWebContents) {
  GURL url(embedded_test_server()->GetURL("/empty.html"));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  TabStripModel* tab_strip_model = browser()->tab_strip_model();
  content::WebContents* active_contents =
      tab_strip_model->GetActiveWebContents();
  ASSERT_TRUE(active_contents);
  ASSERT_TRUE(content::ExecJs(
      active_contents,
      "document.body.innerHTML = '<input id=\"q\" autofocus>';"));
  content::ExecuteScriptAsync(active_contents,
                              R"JS(
        let popupWin = window.open('', '_blank');
        popupWin.document.open();
        popupWin.document.write(
            '<html><body onload="window.print()">HTML</body></html>');
        popupWin.document.close();
      )JS");
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return tab_strip_model->count() == 2; }));

  content::WebContents* closing_contents = tab_strip_model->GetWebContentsAt(1);
  ASSERT_TRUE(closing_contents);
  ASSERT_TRUE(content::WaitForLoadStop(closing_contents));
  auto* dialog_manager =
      web_modal::WebContentsModalDialogManager::FromWebContents(
          closing_contents);
  ASSERT_TRUE(dialog_manager);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return dialog_manager->IsDialogActive(); }));

  // Put focus back on the opener and close the popup tab in the background.
  tab_strip_model->ActivateTabAt(0);
  ASSERT_EQ(active_contents, tab_strip_model->GetActiveWebContents());
  ASSERT_EQ(active_contents->GetPrimaryMainFrame()->GetProcess(),
            closing_contents->GetPrimaryMainFrame()->GetProcess())
      << "Test relies on active and closing tabs sharing a renderer process.";

  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  ASSERT_TRUE(browser_view);
  views::View* active_webview = browser_view->GetActiveContentsWebView();
  ASSERT_TRUE(active_webview);
  views::FocusManager* focus_manager = browser_view->GetFocusManager();
  ASSERT_TRUE(focus_manager);

  tab_strip_model->CloseWebContentsAt(1, CLOSE_USER_GESTURE);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return tab_strip_model->count() == 1; }));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    content::RenderWidgetHostView* rwhv =
        active_contents->GetRenderWidgetHostView();
    return rwhv && rwhv->HasFocus() &&
           focus_manager->GetFocusedView() == active_webview;
  }));

  content::SimulateMouseClickOrTapElementWithId(active_contents, "q");
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(active_contents, "document.activeElement.id") == "q";
  }));
}

}  // namespace
