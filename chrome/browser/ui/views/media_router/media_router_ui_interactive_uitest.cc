// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/renderer_context_menu/render_view_context_menu_test_util.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toolbar/cast/cast_toolbar_button_controller.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/media_router/cast_dialog_coordinator.h"
#include "chrome/browser/ui/views/media_router/cast_dialog_view.h"
#include "chrome/browser/ui/views/media_router/media_router_dialog_controller_views.h"
#include "chrome/browser/ui/views/toolbar/pinned_action_test_accessor.h"
#include "chrome/browser/ui/views/toolbar/test_support/app_menu_test_accessor.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/views/toolbar/webui_test_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/media_router/browser/media_router_dialog_controller.h"
#include "components/media_router/browser/media_router_metrics.h"
#include "content/public/browser/context_menu_params.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/test_navigation_observer.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/views/controls/button/menu_button_controller.h"
#include "ui/views/interaction/interaction_test_util_views.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/widget/widget.h"

namespace media_router {

class MediaRouterUIInteractiveUITest : public InProcessBrowserTest {
 public:
  MediaRouterUIInteractiveUITest() = default;
  ~MediaRouterUIInteractiveUITest() override = default;

  // Returns the dialog controller for the active WebContents.
  MediaRouterDialogController* GetDialogController() {
    return MediaRouterDialogController::GetOrCreateForWebContents(
        browser()->GetTabStripModel()->GetActiveWebContents());
  }

  views::Widget* GetDialogWidget() {
    // interactive_ui_tests are not run on android, so
    // MediaRouterDialogControllerViews is the only implementation of
    // MediaRouterDialogController.
    auto* controller =
        static_cast<MediaRouterDialogControllerViews*>(GetDialogController());
    if (auto* widget = controller->GetCastDialogCoordinatorForTesting()
                           .GetCastDialogWidget()) {
      return widget;
    }
    base::RunLoop run_loop;
    controller->SetDialogCreationCallbackForTesting(run_loop.QuitClosure());
    run_loop.Run();
    return controller->GetCastDialogCoordinatorForTesting()
        .GetCastDialogWidget();
  }

  void WaitForAnimations() {
    PinnedActionTestAccessor::WaitForAnimation(browser());
  }

  void PressToolbarIcon() {
    WaitForAnimations();
    PinnedActionTestAccessor(browser(), kActionRouteMedia).Click();
  }

  bool ToolbarIconExists() {
    base::RunLoop().RunUntilIdle();
    return PinnedActionTestAccessor(browser(), kActionRouteMedia).GetVisible();
  }

  void SetAlwaysShowActionPref(bool always_show) {
    CastToolbarButtonController::SetAlwaysShowActionPref(
        browser()->GetProfile(), always_show);
  }
};

IN_PROC_BROWSER_TEST_F(MediaRouterUIInteractiveUITest,
                       OpenDialogFromContextMenu) {
  // Start with one tab showing about:blank.
  ASSERT_EQ(1, browser()->GetTabStripModel()->count());

  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  MediaRouterDialogController* dialog_controller = GetDialogController();
  content::ContextMenuParams params;
  params.page_url =
      web_contents->GetController().GetLastCommittedEntry()->GetURL();
  TestRenderViewContextMenu menu(*web_contents->GetPrimaryMainFrame(), params);
  menu.Init();

  ASSERT_TRUE(menu.IsItemPresent(IDC_ROUTE_MEDIA));
  ASSERT_FALSE(dialog_controller->IsShowingMediaRouterDialog());
  menu.ExecuteCommand(IDC_ROUTE_MEDIA, 0);
  views::test::WidgetVisibleWaiter(GetDialogWidget()).Wait();
  EXPECT_TRUE(dialog_controller->IsShowingMediaRouterDialog());

  views::test::WidgetDestroyedWaiter waiter(GetDialogWidget());
  dialog_controller->HideMediaRouterDialog();
  waiter.Wait();
  EXPECT_FALSE(dialog_controller->IsShowingMediaRouterDialog());
}

IN_PROC_BROWSER_TEST_F(MediaRouterUIInteractiveUITest, OpenDialogFromAppMenu) {
  // Start with one tab showing about:blank.
  ASSERT_EQ(1, browser()->GetTabStripModel()->count());

  AppMenuTestAccessor app_menu(browser());
  app_menu.ShowMenu();

  MediaRouterDialogController* dialog_controller = GetDialogController();
  ASSERT_FALSE(dialog_controller->IsShowingMediaRouterDialog());
  app_menu.ExecuteCommand(IDC_ROUTE_MEDIA);
  views::test::WidgetVisibleWaiter(GetDialogWidget()).Wait();
  EXPECT_TRUE(dialog_controller->IsShowingMediaRouterDialog());

  views::test::WidgetDestroyedWaiter waiter(GetDialogWidget());
  dialog_controller->HideMediaRouterDialog();
  waiter.Wait();
  EXPECT_FALSE(dialog_controller->IsShowingMediaRouterDialog());
}

IN_PROC_BROWSER_TEST_F(MediaRouterUIInteractiveUITest,
                       EphemeralToolbarIconForDialog) {
  MediaRouterDialogController* dialog_controller = GetDialogController();

  {
    EXPECT_FALSE(ToolbarIconExists());
    dialog_controller->ShowMediaRouterDialog(
        MediaRouterDialogActivationLocation::PAGE);
    views::test::WidgetVisibleWaiter(GetDialogWidget()).Wait();
    EXPECT_TRUE(ToolbarIconExists());
  }

  {
    views::test::WidgetDestroyedWaiter waiter(GetDialogWidget());
    dialog_controller->HideMediaRouterDialog();
    waiter.Wait();
    EXPECT_FALSE(ToolbarIconExists());
  }

  {
    dialog_controller->ShowMediaRouterDialog(
        MediaRouterDialogActivationLocation::PAGE);
    WaitForAnimations();
    views::test::WidgetVisibleWaiter(GetDialogWidget()).Wait();
    EXPECT_TRUE(ToolbarIconExists());
  }

  {
    views::test::WidgetDestroyedWaiter waiter(GetDialogWidget());
    // Clicking on the toolbar icon should hide both the dialog and the icon.
    ASSERT_TRUE(ToolbarIconExists());
    PressToolbarIcon();
    waiter.Wait();
    EXPECT_FALSE(dialog_controller->IsShowingMediaRouterDialog());
    EXPECT_FALSE(ToolbarIconExists());
  }

  {
    dialog_controller->ShowMediaRouterDialog(
        MediaRouterDialogActivationLocation::PAGE);
    WaitForAnimations();
    views::test::WidgetDestroyedWaiter waiter(GetDialogWidget());
    SetAlwaysShowActionPref(true);
    // When the pref is set to true, hiding the dialog shouldn't hide the icon.
    dialog_controller->HideMediaRouterDialog();
    waiter.Wait();
    EXPECT_TRUE(ToolbarIconExists());
  }

  {
    dialog_controller->ShowMediaRouterDialog(
        MediaRouterDialogActivationLocation::PAGE);
    // While the dialog is showing, setting the pref to false shouldn't hide the
    // icon.
    WaitForAnimations();
    SetAlwaysShowActionPref(false);
    views::test::WidgetVisibleWaiter(GetDialogWidget()).Wait();
    EXPECT_TRUE(ToolbarIconExists());
  }

  {
    views::test::WidgetDestroyedWaiter waiter(GetDialogWidget());
    dialog_controller->HideMediaRouterDialog();
    waiter.Wait();
    EXPECT_FALSE(ToolbarIconExists());
  }
}

IN_PROC_BROWSER_TEST_F(MediaRouterUIInteractiveUITest,
                       OpenDialogWithMediaRouterAction) {
  MediaRouterDialogController* dialog_controller = GetDialogController();
  // We start off at about:blank page.
  // Make sure there is 1 tab and media router is enabled.
  ASSERT_EQ(1, browser()->GetTabStripModel()->count());

  SetAlwaysShowActionPref(true);
  EXPECT_TRUE(ToolbarIconExists());

  PressToolbarIcon();
  views::test::WidgetVisibleWaiter(GetDialogWidget()).Wait();
  EXPECT_TRUE(dialog_controller->IsShowingMediaRouterDialog());

  // Reload the browser and wait.
  {
    views::test::WidgetDestroyedWaiter waiter(GetDialogWidget());
    content::TestNavigationObserver reload_observer(
        browser()->GetTabStripModel()->GetActiveWebContents());
    chrome::Reload(browser(), ui::mojom::WindowOpenDisposition::kCurrentTab);
    reload_observer.Wait();

    waiter.Wait();
    // The reload should have closed the dialog.
    EXPECT_FALSE(dialog_controller->IsShowingMediaRouterDialog());

    // Flush WebUI toolbar pipes so the renderer has processed the
    // `is_showing_bubble = false` update before waiting out the
    // click-suppression window.
    if (features::IsWebUIPinnedToolbarActionsEnabled()) {
      ASSERT_TRUE(FlushWebUIToolbarPipes(browser()));
    }

    // Wait longer than `views::kMinimumTimeBetweenButtonClicks` after the
    // bubble closes and unhighlights the toolbar button so the subsequent click
    // is not suppressed.
    base::RunLoop click_suppression_wait;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, click_suppression_wait.QuitClosure(),
        views::kMinimumTimeBetweenButtonClicks * 1.1);
    click_suppression_wait.Run();
  }

  PressToolbarIcon();
  views::test::WidgetVisibleWaiter(GetDialogWidget()).Wait();
  EXPECT_TRUE(dialog_controller->IsShowingMediaRouterDialog());

  {
    views::test::WidgetDestroyedWaiter waiter(GetDialogWidget());
    // Navigate away.
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("about:blank")));

    waiter.Wait();
    // The navigation should have closed the dialog.
    EXPECT_FALSE(dialog_controller->IsShowingMediaRouterDialog());
  }
  SetAlwaysShowActionPref(false);
}

}  // namespace media_router
