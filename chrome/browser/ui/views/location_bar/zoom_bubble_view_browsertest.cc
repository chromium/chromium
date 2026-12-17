// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/location_bar/zoom_bubble_view.h"

#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_web_contents_delegate/browser_web_contents_delegate.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/exclusive_access/fullscreen_controller.h"
#include "chrome/browser/ui/immersive/immersive_mode_controller.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/test/test_browser_dialog.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/location_bar/zoom_bubble_coordinator.h"
#include "chrome/browser/ui/views/page_action/page_action_view_interface.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/zoom/zoom_controller.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "extensions/browser/extension_zoom_request_client.h"
#include "extensions/common/extension_builder.h"
#include "third_party/blink/public/mojom/frame/fullscreen.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/views/test/test_widget_observer.h"
#include "ui/views/test/widget_test.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ui/views/frame/immersive_mode_controller_chromeos.h"
#include "chromeos/ui/frame/immersive/immersive_fullscreen_controller_test_api.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/ui/browser_commands_mac.h"
#include "ui/base/test/scoped_fake_nswindow_fullscreen.h"
#include "ui/views/test/button_test_api.h"
#endif

namespace {

class ZoomBubbleBrowserTest : public InProcessBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    zoom_bubble_coordinator_ = ZoomBubbleCoordinator::From(browser());
  }

  void TearDownOnMainThread() override { zoom_bubble_coordinator_ = nullptr; }

  void ShowInActiveTab(BrowserWindowInterface* browser) {
    content::WebContents* web_contents =
        browser->GetTabStripModel()->GetActiveWebContents();
    zoom_bubble_coordinator_->Show(web_contents, ZoomBubbleView::USER_GESTURE);
    EXPECT_TRUE(zoom_bubble_coordinator_->bubble());
  }

  raw_ptr<ZoomBubbleCoordinator> zoom_bubble_coordinator_;
};

// Test whether the zoom bubble is anchored and whether it is visible when in
// content fullscreen.
IN_PROC_BROWSER_TEST_F(ZoomBubbleBrowserTest, ContentFullscreen) {
#if BUILDFLAG(IS_MAC)
  ui::test::ScopedFakeNSWindowFullscreen fake_fullscreen;
#endif

  BrowserView* const browser_view =
      BrowserView::GetBrowserViewForBrowser(browser());
  content::WebContents* web_contents = browser_view->GetActiveWebContents();

  // The zoom bubble should be anchored when not in fullscreen.
  zoom_bubble_coordinator_->Show(web_contents, ZoomBubbleView::AUTOMATIC);
  ASSERT_TRUE(zoom_bubble_coordinator_->bubble());
  const ZoomBubbleView* zoom_bubble = zoom_bubble_coordinator_->bubble();
  EXPECT_TRUE(zoom_bubble->GetAnchor());

  views::test::WidgetDestroyedWaiter waiter(
      const_cast<views::Widget*>(zoom_bubble->GetWidget()));

  // Entering fullscreen should close the bubble. (We enter into tab fullscreen
  // here because tab fullscreen is non-immersive even on Chrome OS.)
  {
    // The fullscreen change notification is sent asynchronously. Wait for the
    // notification before testing the zoom bubble visibility.
    ui_test_utils::FullscreenWaiter waiter_f(browser(),
                                             {.tab_fullscreen = true});
    BrowserWebContentsDelegate::From(browser())->EnterFullscreenModeForTab(
        web_contents->GetPrimaryMainFrame(), {});
    waiter_f.Wait();
  }
#if !BUILDFLAG(IS_MAC)
  // The immersive mode controller is enabled in content fullscreen on Mac.
  ASSERT_FALSE(ImmersiveModeController::From(browser())->IsEnabled());
#endif
  waiter.Wait();
  EXPECT_FALSE(zoom_bubble_coordinator_->bubble());

  // The bubble should not be anchored when it is shown in non-immersive
  // fullscreen.
  zoom_bubble_coordinator_->Show(web_contents, ZoomBubbleView::AUTOMATIC);
  ASSERT_TRUE(zoom_bubble_coordinator_->bubble());
  zoom_bubble = zoom_bubble_coordinator_->bubble();
  EXPECT_FALSE(zoom_bubble->GetAnchor());

  // Exit fullscreen before ending the test for the sake of sanity.
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
}

// Immersive fullscreen is either/or on Mac. Base class for tests that only
// apply to non-immersive.
using ZoomBubbleImmersiveDisabledBrowserTest = ZoomBubbleBrowserTest;

// Test whether the zoom bubble is anchored to the same location if the toolbar
// shows in fullscreen. And when the toolbar hides in fullscreen, the zoom
// bubble should close and re-show in a new un-anchored position.
#if !BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_F(ZoomBubbleImmersiveDisabledBrowserTest,
                       AnchorPositionsInFullscreen) {
#if BUILDFLAG(IS_MAC)
  ui::test::ScopedFakeNSWindowFullscreen fake_fullscreen;
#endif
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  content::WebContents* web_contents = browser_view->GetActiveWebContents();

  zoom_bubble_coordinator_->Show(web_contents, ZoomBubbleView::AUTOMATIC);
  ASSERT_TRUE(zoom_bubble_coordinator_->bubble());
  ZoomBubbleView* zoom_bubble = zoom_bubble_coordinator_->bubble();
  ASSERT_TRUE(zoom_bubble);
  // Record the anchor view when not in fullscreen.
  const views::View* org_anchor_view = zoom_bubble->GetAnchorView();

  // Set up a waiter to wait for the bubble to be destroyed when we enter
  // fullscreen.
  views::test::WidgetDestroyedWaiter close_waiter(zoom_bubble->GetWidget());

  // Enter into a browser fullscreen mode. This would close the zoom bubble.
  ui_test_utils::ToggleFullscreenModeAndWait(browser());

  // Wait for the asynchronous widget destruction to complete.
  close_waiter.Wait();

  EXPECT_FALSE(zoom_bubble_coordinator_->bubble());

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_CHROMEOS)
  const bool should_show_toolbar = true;
#else
  const bool should_show_toolbar = false;
#endif
  EXPECT_EQ(should_show_toolbar,
            BrowserWindow::FromBrowser(browser())->IsToolbarVisible());

  // The zoom bubble should be anchored to the same anchor view if the toolbar
  // shows.
  zoom_bubble_coordinator_->Show(web_contents, ZoomBubbleView::AUTOMATIC);
  zoom_bubble = zoom_bubble_coordinator_->bubble();
  ASSERT_TRUE(zoom_bubble);
  if (should_show_toolbar) {
    EXPECT_EQ(org_anchor_view, zoom_bubble->GetAnchorView());
#if BUILDFLAG(IS_MAC)
    const ZoomBubbleView* org_zoom_bubble = zoom_bubble;
    // Hide toolbar.
    chrome::ToggleAlwaysShowToolbarInFullscreen(browser());

    zoom_bubble = zoom_bubble_coordinator_->bubble();
    EXPECT_EQ(org_zoom_bubble, zoom_bubble);
    EXPECT_EQ(org_anchor_view, zoom_bubble->GetAnchorView());

    views::test::WidgetDestroyedWaiter waiter(zoom_bubble->GetWidget());
    // Press the zoom-in button. This will open a new bubble in an un-anchored
    // position.
    views::test::ButtonTestApi(zoom_bubble->GetZoomInButtonForTesting())
        .NotifyDefaultMouseClick();
    zoom_bubble = zoom_bubble_coordinator_->bubble();
    EXPECT_NE(org_zoom_bubble, zoom_bubble);
    EXPECT_FALSE(zoom_bubble->GetAnchorView());

    // Closing the original zoom bubble is asynchronous.
    waiter.Wait();
    EXPECT_TRUE(zoom_bubble->GetWidget());
#endif
  } else {
    EXPECT_FALSE(zoom_bubble->GetAnchorView());
  }

  // Don't leave the browser in fullscreen for subsequent tests.
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
}
#endif  // !BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_CHROMEOS)
// Test whether the zoom bubble is anchored and whether it is visible when in
// immersive fullscreen.
IN_PROC_BROWSER_TEST_F(ZoomBubbleBrowserTest, ImmersiveFullscreen) {
  BrowserView* const browser_view =
      BrowserView::GetBrowserViewForBrowser(browser());
  content::WebContents* web_contents = browser_view->GetActiveWebContents();

  auto* const immersive_controller = ImmersiveModeController::From(browser());
  chromeos::ImmersiveFullscreenControllerTestApi(
      static_cast<ImmersiveModeControllerChromeos*>(immersive_controller)
          ->controller())
      .SetupForTest();

  // Enter immersive fullscreen.
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  ASSERT_TRUE(immersive_controller->IsEnabled());
  ASSERT_FALSE(immersive_controller->IsRevealed());

  // The zoom bubble should not be anchored when it is shown in immersive
  // fullscreen and the top-of-window views are not revealed.
  zoom_bubble_coordinator_->Show(web_contents, ZoomBubbleView::AUTOMATIC);
  ASSERT_TRUE(zoom_bubble_coordinator_->bubble());
  const ZoomBubbleView* zoom_bubble = zoom_bubble_coordinator_->bubble();
  EXPECT_FALSE(zoom_bubble->GetAnchorView());

  // An immersive reveal should hide the zoom bubble.
  views::test::WidgetDestroyedWaiter waiter(
      zoom_bubble_coordinator_->bubble()->GetWidget());
  std::unique_ptr<ImmersiveRevealedLock> immersive_reveal_lock =
      immersive_controller->GetRevealedLock(
          ImmersiveModeController::ANIMATE_REVEAL_NO);
  ASSERT_TRUE(immersive_controller->IsRevealed());
  waiter.Wait();
  EXPECT_EQ(nullptr, zoom_bubble_coordinator_->bubble());

  // The zoom bubble should be anchored when it is shown in immersive fullscreen
  // and the top-of-window views are revealed.
  zoom_bubble_coordinator_->Show(web_contents, ZoomBubbleView::AUTOMATIC);
  zoom_bubble = zoom_bubble_coordinator_->bubble();
  ASSERT_TRUE(zoom_bubble);
  EXPECT_TRUE(zoom_bubble->GetAnchorView());

  // The top-of-window views should not hide till the zoom bubble hides. (It
  // would be weird if the view to which the zoom bubble is anchored hid while
  // the zoom bubble was still visible.)
  immersive_reveal_lock.reset();
  EXPECT_TRUE(immersive_controller->IsRevealed());
  zoom_bubble_coordinator_->Hide();
  // The zoom bubble is deleted on a task.
  content::RunAllPendingInMessageLoop();
  EXPECT_FALSE(immersive_controller->IsRevealed());

  // Exit fullscreen before ending the test for the sake of sanity.
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
}
#endif  // BUILDFLAG(IS_CHROMEOS)

// Tests that trying to open zoom bubble with stale WebContents is safe.
IN_PROC_BROWSER_TEST_F(ZoomBubbleBrowserTest, NoWebContentsIsSafe) {
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  zoom_bubble_coordinator_->Show(web_contents, ZoomBubbleView::AUTOMATIC);
  // Close the current tab and try opening the zoom bubble with stale
  // |web_contents|.
  chrome::CloseTab(browser());
  zoom_bubble_coordinator_->Show(web_contents, ZoomBubbleView::AUTOMATIC);
}

// Ensure a tab switch closes the bubble.
IN_PROC_BROWSER_TEST_F(ZoomBubbleBrowserTest, TabSwitchCloses) {
  ASSERT_TRUE(
      AddTabAtIndex(0, GURL(url::kAboutBlankURL), ui::PAGE_TRANSITION_LINK));
  ShowInActiveTab(browser());
  views::test::WidgetDestroyedWaiter close_waiter(
      zoom_bubble_coordinator_->bubble()->GetWidget());
  chrome::SelectNextTab(browser());
  close_waiter.Wait();
  EXPECT_FALSE(zoom_bubble_coordinator_->bubble());
}

// Ensure the bubble is dismissed on tab closure and doesn't reference a
// destroyed WebContents.
IN_PROC_BROWSER_TEST_F(ZoomBubbleBrowserTest, DestroyedWebContents) {
  ASSERT_TRUE(
      AddTabAtIndex(0, GURL(url::kAboutBlankURL), ui::PAGE_TRANSITION_LINK));
  ShowInActiveTab(browser());

  ZoomBubbleView* bubble = zoom_bubble_coordinator_->bubble();
  EXPECT_TRUE(bubble);

  views::test::TestWidgetObserver observer(bubble->GetWidget());
  EXPECT_FALSE(bubble->GetWidget()->IsClosed());

  views::test::WidgetDestroyedWaiter waiter(bubble->GetWidget());

  chrome::CloseTab(browser());
  // Wait for the widget destruction to complete.
  waiter.Wait();

  EXPECT_FALSE(zoom_bubble_coordinator_->bubble());
  EXPECT_TRUE(observer.widget_closed());
}

// Ensure that a bubble whose widget was hidden without being closed (for
// example when the OS hides the parent window during a sleep/wake cycle) is
// closed and replaced by Show() instead of tripping a CHECK in
// ZoomBubbleCoordinator::Show(). Regression test for
// https://crbug.com/555518369.
IN_PROC_BROWSER_TEST_F(ZoomBubbleBrowserTest, ShowAfterWidgetHiddenIsSafe) {
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  zoom_bubble_coordinator_->Show(web_contents, ZoomBubbleView::AUTOMATIC);
  ZoomBubbleView* bubble = zoom_bubble_coordinator_->bubble();
  ASSERT_TRUE(bubble);
  views::Widget* old_widget = bubble->GetWidget();
  ASSERT_TRUE(old_widget);

  // Hide the widget without closing it. The coordinator still observes it, but
  // no longer reports it as showing.
  old_widget->Hide();
  EXPECT_FALSE(old_widget->IsClosed());
  EXPECT_FALSE(zoom_bubble_coordinator_->IsShowing());
  EXPECT_FALSE(zoom_bubble_coordinator_->bubble());

  views::test::WidgetDestroyedWaiter waiter(old_widget);

  // Showing again (as an extension-initiated zoom change would) must close the
  // hidden widget and create a fresh bubble rather than crash.
  zoom_bubble_coordinator_->Show(web_contents, ZoomBubbleView::AUTOMATIC);
  ZoomBubbleView* new_bubble = zoom_bubble_coordinator_->bubble();
  ASSERT_TRUE(new_bubble);
  EXPECT_NE(bubble, new_bubble);
  EXPECT_NE(old_widget, new_bubble->GetWidget());

  // The old widget is closed asynchronously.
  waiter.Wait();
  EXPECT_TRUE(zoom_bubble_coordinator_->IsShowing());
  EXPECT_EQ(new_bubble, zoom_bubble_coordinator_->bubble());
}

// Regression test for https://crbug.com/555518369.
IN_PROC_BROWSER_TEST_F(ZoomBubbleBrowserTest, HideClosesHiddenWidget) {
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  zoom_bubble_coordinator_->Show(web_contents, ZoomBubbleView::AUTOMATIC);
  ZoomBubbleView* bubble = zoom_bubble_coordinator_->bubble();
  ASSERT_TRUE(bubble);
  views::Widget* widget = bubble->GetWidget();
  ASSERT_TRUE(widget);

  widget->Hide();
  EXPECT_FALSE(zoom_bubble_coordinator_->IsShowing());

  views::test::WidgetDestroyedWaiter waiter(widget);
  zoom_bubble_coordinator_->Hide();
  EXPECT_TRUE(widget->IsClosed());
  waiter.Wait();
  EXPECT_FALSE(zoom_bubble_coordinator_->bubble());
}

namespace {

class TestZoomRequestClient : public extensions::ExtensionZoomRequestClient {
 public:
  TestZoomRequestClient(scoped_refptr<const extensions::Extension> extension,
                        bool should_suppress_bubble)
      : extensions::ExtensionZoomRequestClient(extension),
        should_suppress_bubble_(should_suppress_bubble) {}

  bool ShouldSuppressBubble() const override { return should_suppress_bubble_; }

 protected:
  ~TestZoomRequestClient() override = default;

 private:
  const bool should_suppress_bubble_;
};

}  // namespace

// Extensions may be allowlisted to not show a bubble when they perform a zoom
// change. However, if a zoom bubble is already showing, zoom changes performed
// by the extension should update the bubble.
IN_PROC_BROWSER_TEST_F(ZoomBubbleBrowserTest,
                       BubbleSuppressingExtensionRefreshesExistingBubble) {
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  zoom::ZoomController* zoom_controller =
      zoom::ZoomController::FromWebContents(web_contents);
  ASSERT_TRUE(zoom_controller);

  // Extension zoom bubble suppression only happens in manual mode.
  zoom_controller->SetZoomMode(zoom::ZoomController::ZOOM_MODE_MANUAL);

  ShowInActiveTab(browser());
  const ZoomBubbleView* bubble = zoom_bubble_coordinator_->bubble();
  ASSERT_TRUE(bubble);

  const double old_zoom_level = zoom_controller->GetZoomLevel();
  const std::u16string old_label(bubble->GetLabelForTesting());

  scoped_refptr<const extensions::Extension> extension =
      extensions::ExtensionBuilder("Test").Build();
  scoped_refptr<const TestZoomRequestClient> client =
      base::MakeRefCounted<const TestZoomRequestClient>(extension, true);
  const double new_zoom_level = old_zoom_level + 0.5;
  zoom_controller->SetZoomLevelByClient(new_zoom_level, client);

  ASSERT_EQ(zoom_bubble_coordinator_->bubble(), bubble);
  EXPECT_NE(bubble->GetLabelForTesting(), old_label);
}

class ZoomBubbleReuseTest : public ZoomBubbleBrowserTest {
 protected:
  // Performs two zoom changes by these respective clients (where nullptr
  // represents a user initiated zoom). Returns true if the zoom change by
  // |client2| reused the bubble from the zoom change by |client1|.
  bool IsBubbleReused(scoped_refptr<const TestZoomRequestClient> client1,
                      scoped_refptr<const TestZoomRequestClient> client2) {
    // This test would be inconclusive for clients that do not create bubbles.
    // See BubbleSuppressingExtensionRefreshesExistingBubble instead.
    DCHECK(!client1 || !client1->ShouldSuppressBubble());
    DCHECK(!client2 || !client2->ShouldSuppressBubble());
    content::WebContents* web_contents =
        browser()->GetTabStripModel()->GetActiveWebContents();
    zoom::ZoomController* zoom_controller =
        zoom::ZoomController::FromWebContents(web_contents);
    EXPECT_TRUE(zoom_controller);

    const double starting_zoom_level = zoom_controller->GetZoomLevel();
    const double zoom_level1 = starting_zoom_level + 0.5;
    const double zoom_level2 = zoom_level1 + 0.5;

    zoom_controller->SetZoomLevelByClient(zoom_level1, client1);
    const ZoomBubbleView* bubble1 = zoom_bubble_coordinator_->bubble();
    EXPECT_TRUE(bubble1);
    zoom_controller->SetZoomLevelByClient(zoom_level2, client2);
    const ZoomBubbleView* bubble2 = zoom_bubble_coordinator_->bubble();
    EXPECT_TRUE(bubble2);

    return bubble1 == bubble2;
  }

  void SetUpOnMainThread() override {
    extension1_ = extensions::ExtensionBuilder("Test1").Build();
    client1_ =
        base::MakeRefCounted<const TestZoomRequestClient>(extension1_, false);
    extension2_ = extensions::ExtensionBuilder("Test2").Build();
    client2_ =
        base::MakeRefCounted<const TestZoomRequestClient>(extension2_, false);

    zoom_bubble_coordinator_ = ZoomBubbleCoordinator::From(browser());
  }

  scoped_refptr<const extensions::Extension> extension1_;
  scoped_refptr<const TestZoomRequestClient> client1_;
  scoped_refptr<const extensions::Extension> extension2_;
  scoped_refptr<const TestZoomRequestClient> client2_;
};

IN_PROC_BROWSER_TEST_F(ZoomBubbleReuseTest, BothUserInitiated) {
  EXPECT_TRUE(IsBubbleReused(nullptr, nullptr));
}

IN_PROC_BROWSER_TEST_F(ZoomBubbleReuseTest, SameExtension) {
  EXPECT_TRUE(IsBubbleReused(client1_, client1_));
}

IN_PROC_BROWSER_TEST_F(ZoomBubbleReuseTest, DifferentExtension) {
  EXPECT_FALSE(IsBubbleReused(client1_, client2_));
}

IN_PROC_BROWSER_TEST_F(ZoomBubbleReuseTest, ExtensionThenUser) {
  EXPECT_FALSE(IsBubbleReused(client1_, nullptr));
}

IN_PROC_BROWSER_TEST_F(ZoomBubbleReuseTest, UserThenExtension) {
  EXPECT_FALSE(IsBubbleReused(nullptr, client1_));
}

class ZoomBubbleDialogTest : public DialogBrowserTest {
 public:
  ZoomBubbleDialogTest() = default;

  ZoomBubbleDialogTest(const ZoomBubbleDialogTest&) = delete;
  ZoomBubbleDialogTest& operator=(const ZoomBubbleDialogTest&) = delete;

  void SetUpOnMainThread() override {
    DialogBrowserTest::SetUpOnMainThread();
    zoom_bubble_coordinator_ = ZoomBubbleCoordinator::From(browser());
  }

  void TearDownOnMainThread() override {
    zoom_bubble_coordinator_ = nullptr;
    DialogBrowserTest::TearDownOnMainThread();
  }

  void ShowInActiveTab(BrowserWindowInterface* browser) {
    content::WebContents* web_contents =
        browser->GetTabStripModel()->GetActiveWebContents();
    zoom_bubble_coordinator_->Show(web_contents, ZoomBubbleView::USER_GESTURE);
    EXPECT_TRUE(zoom_bubble_coordinator_->bubble());
  }

  // DialogBrowserTest:
  void ShowUi(const std::string& name) override { ShowInActiveTab(browser()); }

  raw_ptr<ZoomBubbleCoordinator> zoom_bubble_coordinator_;
};

// Test that calls ShowUi("default").
IN_PROC_BROWSER_TEST_F(ZoomBubbleDialogTest, InvokeUi_default) {
  ShowAndVerifyUi();
}

// If a key event causes the zoom bubble to gain focus, it shouldn't close
// automatically. This allows keyboard-only users to interact with the bubble.
IN_PROC_BROWSER_TEST_F(ZoomBubbleBrowserTest, FocusPreventsClose) {
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  zoom_bubble_coordinator_->Show(web_contents, ZoomBubbleView::AUTOMATIC);
  ZoomBubbleView* bubble = zoom_bubble_coordinator_->bubble();
  ASSERT_TRUE(bubble);
  // |auto_close_timer_| is running so that the bubble is closed at the end.
  EXPECT_TRUE(bubble->GetAutoCloseTimerForTesting()->IsRunning());

  views::FocusManager* focus_manager = bubble->GetFocusManager();
  // The bubble must have an associated Widget from which to get a FocusManager.
  ASSERT_TRUE(focus_manager);

  // Focus is usually gained via a key combination like alt+shift+a. The test
  // simulates this by focusing the bubble and then sending an empty KeyEvent.
  // Focus the Zoom In button instead of the Reset button because the Reset
  // button is disabled at the default zoom level.
  focus_manager->SetFocusedView(bubble->GetZoomInButtonForTesting());
  bubble->OnKeyEventForTesting(nullptr);
  // |auto_close_timer_| should not be running since focus should prevent the
  // bubble from closing.
  EXPECT_FALSE(bubble->GetAutoCloseTimerForTesting()->IsRunning());
}

IN_PROC_BROWSER_TEST_F(ZoomBubbleBrowserTest,
                       ResetButtonDisabledAtDefaultZoom) {
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  zoom::ZoomController* zoom_controller =
      zoom::ZoomController::FromWebContents(web_contents);
  ASSERT_TRUE(zoom_controller);

  // Ensure we are at default zoom.
  zoom_controller->SetZoomLevel(zoom_controller->GetDefaultZoomLevel());

  zoom_bubble_coordinator_->Show(web_contents, ZoomBubbleView::USER_GESTURE);
  ZoomBubbleView* bubble = zoom_bubble_coordinator_->bubble();
  ASSERT_TRUE(bubble);

  views::Button* reset_button = bubble->GetResetButtonForTesting();
  ASSERT_TRUE(reset_button);

  // At default zoom, reset button should be disabled.
  EXPECT_FALSE(reset_button->GetEnabled());

  // Change zoom level.
  zoom_controller->SetZoomLevel(zoom_controller->GetDefaultZoomLevel() + 1.0);
  EXPECT_TRUE(reset_button->GetEnabled());

  // Reset zoom level.
  zoom_controller->SetZoomLevel(zoom_controller->GetDefaultZoomLevel());
  EXPECT_FALSE(reset_button->GetEnabled());
}

class ZoomBubbleWebUILocationBarBrowserTest : public ZoomBubbleBrowserTest {
 public:
  ZoomBubbleWebUILocationBarBrowserTest() {
    feature_list_.InitWithFeatures(
        {features::kInitialWebUI, features::kWebUILocationBar},
        {features::kAgents});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Verifies that popup windows (`DisplayMode::kLocation`) with WebUI location
// bar enabled still fall through to their native page action view and expose
// the zoom accessible title when showing the zoom bubble.
IN_PROC_BROWSER_TEST_F(ZoomBubbleWebUILocationBarBrowserTest,
                       PopupUsesNativePageActionView) {
  ASSERT_TRUE(features::IsWebUILocationBarEnabled());

  BrowserWindowInterface* popup_browser =
      CreateBrowserForPopup(browser()->GetProfile());
  chrome::AddTabAt(popup_browser, GURL(url::kAboutBlankURL), -1, true);
  BrowserView* const browser_view =
      BrowserView::GetBrowserViewForBrowser(popup_browser);
  ASSERT_TRUE(browser_view);

  ToolbarButtonProvider* provider = browser_view->toolbar_button_provider();
  ASSERT_TRUE(provider);
  page_actions::PageActionViewInterface* page_action =
      provider->GetPageActionViewInterface(kActionShowZoomBubble);
  ASSERT_NE(page_action, nullptr);

  content::WebContents* web_contents = browser_view->GetActiveWebContents();
  ASSERT_TRUE(web_contents);
  zoom::ZoomController* zoom_controller =
      zoom::ZoomController::FromWebContents(web_contents);
  ASSERT_TRUE(zoom_controller);
  zoom_controller->SetZoomLevel(zoom_controller->GetDefaultZoomLevel() + 1.0);

  auto* coordinator = ZoomBubbleCoordinator::From(popup_browser);
  ASSERT_TRUE(coordinator);
  coordinator->Show(web_contents, ZoomBubbleView::USER_GESTURE);
  ASSERT_TRUE(coordinator->bubble());
  EXPECT_TRUE(coordinator->IsShowing());
  const std::u16string accessible_title =
      static_cast<views::WidgetDelegate*>(coordinator->bubble())
          ->GetAccessibleWindowTitle();
  EXPECT_FALSE(accessible_title.empty());
  EXPECT_EQ(accessible_title, page_action->GetAccessibleName());
}

}  // namespace
