// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/media_router/media_router_dialog_controller_views.h"

#include "base/feature_list.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "build/build_config.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "chrome/browser/ui/exclusive_access/fullscreen_controller.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/top_container_view.h"
#include "chrome/browser/ui/views/global_media_controls/media_dialog_view.h"
#include "chrome/browser/ui/views/global_media_controls/media_toolbar_button.h"
#include "chrome/browser/ui/views/media_router/cast_dialog_coordinator.h"
#include "chrome/browser/ui/views/media_router/cast_dialog_view.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/media_router/browser/media_router_metrics.h"
#include "components/media_router/browser/presentation/start_presentation_context.h"
#include "components/media_router/common/mojom/media_router.mojom.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/widget/native_widget_private.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
#include "chrome/browser/ui/views/global_media_controls/media_dialog_view.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "ui/base/test/scoped_fake_nswindow_fullscreen.h"
#endif

using content::WebContents;

namespace media_router {

std::unique_ptr<StartPresentationContext> CreateStartPresentationContext(
    content::WebContents* content) {
  return std::make_unique<StartPresentationContext>(
      content::PresentationRequest(
          content->GetPrimaryMainFrame()->GetGlobalId(), {GURL(), GURL()},
          url::Origin()),
      base::DoNothing(), base::DoNothing());
}

class MediaRouterDialogControllerViewsTest : public InProcessBrowserTest {
 public:
  MediaRouterDialogControllerViewsTest() = default;

  MediaRouterDialogControllerViewsTest(
      const MediaRouterDialogControllerViewsTest&) = delete;
  MediaRouterDialogControllerViewsTest& operator=(
      const MediaRouterDialogControllerViewsTest&) = delete;

  ~MediaRouterDialogControllerViewsTest() override = default;

  void OpenMediaRouterDialog();
  void CreateDialogController();
  void CloseWebContents();

 protected:
  void ShowDialogForPresentation() {
    base::RunLoop run_loop;
    dialog_controller_->SetDialogCreationCallbackForTesting(
        run_loop.QuitClosure());
    dialog_controller_->ShowMediaRouterDialogForPresentation(
        CreateStartPresentationContext(initiator_));
    run_loop.Run();
  }

  raw_ptr<WebContents, AcrossTasksDanglingUntriaged> initiator_;
  raw_ptr<MediaRouterDialogControllerViews, AcrossTasksDanglingUntriaged>
      dialog_controller_;
};

void MediaRouterDialogControllerViewsTest::CreateDialogController() {
  // Start with one window with one tab.
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());

  // Create a reference to initiator contents.
  initiator_ = browser()->GetTabStripModel()->GetActiveWebContents();

  dialog_controller_ = static_cast<MediaRouterDialogControllerViews*>(
      MediaRouterDialogController::GetOrCreateForWebContents(initiator_));
  ASSERT_TRUE(dialog_controller_);
}

void MediaRouterDialogControllerViewsTest::OpenMediaRouterDialog() {
  CreateDialogController();
  // Show the media router dialog for the initiator.
  dialog_controller_->ShowMediaRouterDialog(
      MediaRouterDialogActivationLocation::PAGE);
  // Dialog creation is asynchronous when anchored to the WebUI toolbar.
  if (!dialog_controller_->IsShowingMediaRouterDialog()) {
    base::RunLoop run_loop;
    dialog_controller_->SetDialogCreationCallbackForTesting(
        run_loop.QuitClosure());
    run_loop.Run();
  }
  ASSERT_TRUE(dialog_controller_->IsShowingMediaRouterDialog());
}

void MediaRouterDialogControllerViewsTest::CloseWebContents() {
  initiator_->Close();
}

// Create/Get a media router dialog for initiator.
IN_PROC_BROWSER_TEST_F(MediaRouterDialogControllerViewsTest,
                       OpenCloseMediaRouterDialog) {
  OpenMediaRouterDialog();
  views::Widget* widget =
      dialog_controller_->GetCastDialogCoordinatorForTesting()
          .GetCastDialogWidget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->HasObserver(dialog_controller_));
  FullscreenController* fullscreen_controller =
      ExclusiveAccessManager::From(browser())->fullscreen_controller();
  // While the dialog is showing, tab fullscreen cannot be entered.
  EXPECT_FALSE(content::ExecJs(initiator_,
                               "document.documentElement.requestFullscreen()"));
  EXPECT_FALSE(fullscreen_controller->IsTabFullscreen());
  dialog_controller_->CloseMediaRouterDialog();
  EXPECT_FALSE(dialog_controller_->IsShowingMediaRouterDialog());
  EXPECT_EQ(dialog_controller_->GetCastDialogCoordinatorForTesting()
                .GetCastDialogWidget(),
            nullptr);
}

// TODO(crbug.com/40940401): Disabled flaky test.
// Regression test for crbug.com/1308341.
IN_PROC_BROWSER_TEST_F(MediaRouterDialogControllerViewsTest,
                       DISABLED_MediaBubbleClosedByPlatform) {
  OpenMediaRouterDialog();
  base::RunLoop().RunUntilIdle();
  CastDialogCoordinator& cast_dialog_coordinator =
      dialog_controller_->GetCastDialogCoordinatorForTesting();
  views::Widget* widget = cast_dialog_coordinator.GetCastDialogWidget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->HasObserver(dialog_controller_));
  // The media bubble usually will close itself on deactivation, but
  // crbug.com/1308341 shows a state where the browser is not responsive
  // to activation change. Simulate that.
  cast_dialog_coordinator.GetCastDialogView()->set_close_on_deactivate(false);
  views::test::WidgetDestroyedWaiter waiter(widget);
  widget->native_widget_private()->Close();
  waiter.Wait();
  CloseWebContents();
}

// Global Media Controls are supported on Mac, Linux and Windows only.
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
class GlobalMediaControlsDialogTest
    : public MediaRouterDialogControllerViewsTest {
 public:
  GlobalMediaControlsDialogTest() = default;
  ~GlobalMediaControlsDialogTest() override = default;

  void SetUpOnMainThread() override {
    ASSERT_TRUE(embedded_test_server()->Start());
  }
};

IN_PROC_BROWSER_TEST_F(GlobalMediaControlsDialogTest, OpenGMCDialog) {
  EXPECT_FALSE(MediaDialogView::IsShowing());
  // Navigate to a page with origin so that the PresentationRequest notification
  // created on this page has an origin to be displayed.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/simple_page.html")));
  CreateDialogController();
  ShowDialogForPresentation();
  ASSERT_TRUE(MediaDialogView::IsShowing());
  auto* view = MediaDialogView::GetDialogViewForTesting();
  MediaToolbarButton* const media_button =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->toolbar()
          ->media_button();
  ASSERT_TRUE(media_button);
  EXPECT_TRUE(view->IsSameAnchor(media_button->GetBubbleAnchor()));
  EXPECT_EQ(views::BubbleBorder::TOP_RIGHT, view->arrow());
}

IN_PROC_BROWSER_TEST_F(GlobalMediaControlsDialogTest, OpenGMCDialogInWebApp) {
  EXPECT_FALSE(MediaDialogView::IsShowing());
  // Navigate to a page with origin so that the PresentationRequest notification
  // created on this page has an origin to be displayed.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/simple_page.html")));
  CreateDialogController();
  dialog_controller_->SetHideMediaButtonForTesting(true);
  ShowDialogForPresentation();

  ASSERT_TRUE(MediaDialogView::IsShowing());
  auto* view = MediaDialogView::GetDialogViewForTesting();
  // If there does not exist a media button, the dialog should not have an
  // anchor view.
  views::View* anchor_view =
      BrowserView::GetBrowserViewForBrowser(browser())->top_container();
  EXPECT_EQ(anchor_view, view->GetAnchorView());
}

IN_PROC_BROWSER_TEST_F(GlobalMediaControlsDialogTest,
                       ActivateInitiatorBeforeDialogOpen) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/simple_page.html")));
  CreateDialogController();

  // Create a new foreground tab that covers |web_contents|.
  GURL url = embedded_test_server()->GetURL("localhost", "/simple_page.html");
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  ASSERT_NE(initiator_, browser()->GetTabStripModel()->GetActiveWebContents());

  ShowDialogForPresentation();
  // |initiator_| should become active after the GMC dialog is open.
  ASSERT_EQ(initiator_, browser()->GetTabStripModel()->GetActiveWebContents());
}

IN_PROC_BROWSER_TEST_F(GlobalMediaControlsDialogTest,
                       FullscreenExitedOnGMCDialogOpen) {
#if BUILDFLAG(IS_MAC)
  // Real AppKit fullscreen transitions are asynchronous, so re-entering tab
  // fullscreen below can race with the exit animation started by the dialog.
  ui::test::ScopedFakeNSWindowFullscreen fake_fullscreen;
#endif
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/simple_page.html")));
  CreateDialogController();

  FullscreenController* fullscreen_controller =
      ExclusiveAccessManager::From(browser())->fullscreen_controller();

  // Enter tab fullscreen.
  ui_test_utils::FullscreenWaiter enter_waiter(browser(),
                                               {.tab_fullscreen = true});
  EXPECT_TRUE(content::ExecJs(initiator_,
                              "document.documentElement.requestFullscreen()"));
  enter_waiter.Wait();
  EXPECT_TRUE(fullscreen_controller->IsTabFullscreen());

  // Show GMC dialog for presentation.
  ShowDialogForPresentation();

  // Dialog should be showing and tab fullscreen should be exited.
  EXPECT_TRUE(MediaDialogView::IsShowing());
  EXPECT_FALSE(fullscreen_controller->IsTabFullscreen());

  // The renderer learns about the fullscreen exit asynchronously (e.g. after
  // the Wayland compositor acks the window state change). Until then, it
  // resolves requestFullscreen() without asking the browser, so wait for the
  // exit to reach the renderer. The initial enter `fullscreenchange` event may
  // still be queued for the next animation frame here, so ignore events until
  // `document.fullscreenElement` becomes null.
  EXPECT_EQ(true, content::EvalJs(initiator_, R"(
      new Promise(resolve => {
        if (!document.fullscreenElement) {
          resolve(true);
          return;
        }
        const onFullscreenChange = () => {
          if (!document.fullscreenElement) {
            document.removeEventListener(
                'fullscreenchange', onFullscreenChange);
            resolve(true);
          }
        };
        document.addEventListener('fullscreenchange', onFullscreenChange);
      }))"));

  // While the dialog is showing, tab fullscreen cannot be entered.
  EXPECT_FALSE(content::ExecJs(initiator_,
                               "document.documentElement.requestFullscreen()"));
  EXPECT_FALSE(fullscreen_controller->IsTabFullscreen());

  // Close the dialog.
  views::Widget* widget =
      MediaDialogView::GetDialogViewForTesting()->GetWidget();
  views::test::WidgetDestroyedWaiter waiter(widget);
  MediaDialogView::HideDialog();
  waiter.Wait();
  EXPECT_FALSE(MediaDialogView::IsShowing());

  // Now we should be able to enter tab fullscreen again.
  browser()->GetWindow()->Activate();
  ui_test_utils::WaitUntilBrowserBecomeActive(browser());
  initiator_->Focus();
  ui_test_utils::FullscreenWaiter reenter_waiter(browser(),
                                                 {.tab_fullscreen = true});
  EXPECT_TRUE(content::ExecJs(initiator_,
                              "document.documentElement.requestFullscreen()"));
  reenter_waiter.Wait();
  EXPECT_TRUE(fullscreen_controller->IsTabFullscreen());
}

// Verifies that the presentation GMC dialog opens anchored to the top container
// when browser fullscreen hides the toolbar (crbug.com/597444942).
IN_PROC_BROWSER_TEST_F(GlobalMediaControlsDialogTest,
                       OpenGMCDialogInBrowserFullscreen) {
#if BUILDFLAG(IS_MAC)
  ui::test::ScopedFakeNSWindowFullscreen fake_fullscreen;
#endif
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/simple_page.html")));
  CreateDialogController();

  ui_test_utils::ToggleFullscreenModeAndWait(browser());
  FullscreenController* fullscreen_controller =
      ExclusiveAccessManager::From(browser())->fullscreen_controller();
  ASSERT_TRUE(fullscreen_controller->IsFullscreenForBrowser());

  BrowserView* const browser_view =
      BrowserView::GetBrowserViewForBrowser(browser());
#if !BUILDFLAG(IS_MAC)
  ASSERT_FALSE(browser_view->IsToolbarVisible());
#endif
  const bool toolbar_showing =
      browser_view->IsToolbarVisible() && browser_view->IsToolbarShowing();

  ShowDialogForPresentation();

  ASSERT_TRUE(MediaDialogView::IsShowing());
  EXPECT_TRUE(fullscreen_controller->IsFullscreenForBrowser());
  auto* view = MediaDialogView::GetDialogViewForTesting();
  if (toolbar_showing) {
    MediaToolbarButton* const media_button =
        browser_view->toolbar()->media_button();
    ASSERT_TRUE(media_button);
    EXPECT_TRUE(view->IsSameAnchor(media_button->GetBubbleAnchor()));
    EXPECT_EQ(views::BubbleBorder::TOP_RIGHT, view->arrow());
  } else {
    EXPECT_EQ(browser_view->top_container(), view->GetAnchorView());
    EXPECT_EQ(views::BubbleBorder::TOP_CENTER, view->arrow());
  }
}

#endif

}  // namespace media_router
