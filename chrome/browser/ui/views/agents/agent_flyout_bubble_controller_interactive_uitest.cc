// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_flyout_bubble_controller.h"

#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/ui/view_ids.h"
#include "chrome/browser/ui/views/bubble/webui_bubble_manager.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/test/ui_controls.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

namespace agents {
namespace {

constexpr char kExtensionId[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";

// Tests the hover flyout with real pointer input and window activation, which
// browser_tests can't control.
class AgentFlyoutBubbleControllerInteractiveTest : public InProcessBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  }

  BrowserView* browser_view() {
    return BrowserView::GetBrowserViewForBrowser(browser());
  }

  views::View* anchor() { return browser_view()->GetViewByID(VIEW_ID_TOOLBAR); }

  views::Widget* GetBubbleWidget(AgentFlyoutBubbleController& controller) {
    return controller.bubble_manager_for_testing()->GetBubbleWidget();
  }

  // Rests the pointer on the anchor and shows the flyout for a hover, as the
  // agent toolbar buttons do, then waits for the page to render.
  [[nodiscard]] bool ShowForHover(AgentFlyoutBubbleController& controller) {
    if (!ui_test_utils::SendMouseMoveSync(
            anchor()->GetBoundsInScreen().CenterPoint())) {
      return false;
    }
    controller.ShowForHover(anchor(), kExtensionId);
    return base::test::RunUntil([&] {
      views::Widget* widget = GetBubbleWidget(controller);
      return widget && widget->IsVisible();
    });
  }

  // Returns a point in the browser window, outside the anchor and the flyout.
  gfx::Point GetPointOutside(AgentFlyoutBubbleController& controller) {
    const gfx::Rect window = browser_view()->GetBoundsInScreen();
    const gfx::Point point(window.right() - 20, window.bottom() - 20);
    EXPECT_FALSE(anchor()->GetBoundsInScreen().Contains(point));
    EXPECT_FALSE(
        GetBubbleWidget(controller)->GetWindowBoundsInScreen().Contains(point));
    return point;
  }

  void Wait(base::TimeDelta delay) {
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, run_loop.QuitClosure(), delay);
    run_loop.Run();
  }

 private:
  base::test::ScopedFeatureList feature_list_{features::kAgents};
};

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       HoverShowDoesNotActivate) {
  AgentFlyoutBubbleController controller(browser());
  ASSERT_TRUE(ShowForHover(controller));
  EXPECT_FALSE(GetBubbleWidget(controller)->CanActivate());
  EXPECT_FALSE(GetBubbleWidget(controller)->IsActive());
#if !BUILDFLAG(IS_WIN)
  // TODO(erikchen): On Windows, WebUIBubbleDialogView::ShowUI() focuses the
  // bubble's WebContents, which deactivates the browser window even though the
  // bubble can't activate.
  EXPECT_TRUE(browser_view()->GetWidget()->IsActive());
#endif  // !BUILDFLAG(IS_WIN)

  // Reshowing cached contents shows the bubble synchronously, which must not
  // activate it either.
  controller.Close();
  ASSERT_TRUE(
      base::test::RunUntil([&] { return !GetBubbleWidget(controller); }));
  ASSERT_TRUE(ShowForHover(controller));
  EXPECT_TRUE(controller.bubble_manager_for_testing()
                  ->bubble_using_cached_web_contents());
  EXPECT_FALSE(GetBubbleWidget(controller)->CanActivate());
  EXPECT_FALSE(GetBubbleWidget(controller)->IsActive());
#if !BUILDFLAG(IS_WIN)
  // TODO(erikchen): On Windows, WebUIBubbleDialogView::ShowUI() focuses the
  // bubble's WebContents, which deactivates the browser window even though the
  // bubble can't activate.
  EXPECT_TRUE(browser_view()->GetWidget()->IsActive());
#endif  // !BUILDFLAG(IS_WIN)
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       StaysOpenWhilePointerIsOverFlyout) {
  AgentFlyoutBubbleController controller(browser());
  ASSERT_TRUE(ShowForHover(controller));

  // Crossing from the anchor into the flyout keeps it open.
  ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(
      GetBubbleWidget(controller)->GetWindowBoundsInScreen().CenterPoint()));
  Wait(base::Seconds(1));
  EXPECT_TRUE(controller.IsShowing());
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       ClosesAfterPointerLeaves) {
  AgentFlyoutBubbleController controller(browser());
  ASSERT_TRUE(ShowForHover(controller));

  ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(GetPointOutside(controller)));
  // The flyout closes after a delay, not right away.
  EXPECT_TRUE(controller.IsShowing());
  EXPECT_TRUE(base::test::RunUntil([&] { return !controller.IsShowing(); }));
}

IN_PROC_BROWSER_TEST_F(AgentFlyoutBubbleControllerInteractiveTest,
                       ClosesRightAwayOnPressOutside) {
  AgentFlyoutBubbleController controller(browser());
  ASSERT_TRUE(ShowForHover(controller));

  ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(GetPointOutside(controller)));
  ASSERT_TRUE(
      ui_test_utils::SendMouseEventsSync(ui_controls::LEFT, ui_controls::DOWN));
  EXPECT_FALSE(controller.IsShowing());
  ASSERT_TRUE(
      ui_test_utils::SendMouseEventsSync(ui_controls::LEFT, ui_controls::UP));
}

}  // namespace
}  // namespace agents
