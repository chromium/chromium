// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/exclusive_access/exclusive_access_bubble_views.h"

#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "base/test/test_mock_time_task_runner.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/ui/exclusive_access/browser_view_exclusive_access_context.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_context.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_test.h"
#include "chrome/browser/ui/exclusive_access/pointer_lock_controller.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"
#include "ui/base/ozone_buildflags.h"
#include "ui/base/test/ui_controls.h"
#include "ui/compositor/compositor.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/animation/slide_animation.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/views/controls/menu/menu_controller.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/menu/menu_types.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

namespace {

// The menu's contents are irrelevant to these tests; all that matters is that
// a menu is open and therefore capable of covering the bubble.
class TestMenuDelegate : public ui::SimpleMenuModel::Delegate {
 public:
  void ExecuteCommand(int command_id, int event_flags) override {}
  bool GetAcceleratorForCommandId(int command_id,
                                  ui::Accelerator* accelerator) const override {
    return false;
  }
};

}  // namespace

class ExclusiveAccessBubbleViewsTest : public ExclusiveAccessTest,
                                       public views::WidgetObserver {
 public:
  ExclusiveAccessBubbleViewsTest() = default;

  ExclusiveAccessBubbleViewsTest(const ExclusiveAccessBubbleViewsTest&) =
      delete;
  ExclusiveAccessBubbleViewsTest& operator=(
      const ExclusiveAccessBubbleViewsTest&) = delete;

  void TearDownOnMainThread() override {
    CloseMenu();
    ExclusiveAccessTest::TearDownOnMainThread();
  }

  ExclusiveAccessBubbleViewsContext* GetContext() {
    return BrowserViewExclusiveAccessContext::From(browser());
  }

  void ClearSnooze() {
    GetExclusiveAccessBubbleView()->snooze_until_ = base::TimeTicks::Min();
  }

  void ClearMustShowOnNextInteraction() {
    GetExclusiveAccessBubbleView()->must_show_next_interaction_ = false;
  }

  bool MustShowOnNextInteraction() {
    return GetExclusiveAccessBubbleView()->must_show_next_interaction_;
  }

  bool IsHideTimerRunning() {
    ExclusiveAccessBubbleViews* bubble = GetExclusiveAccessBubbleView();
    return bubble && bubble->hide_timeout_.IsRunning();
  }

  // Opens a menu owned by the browser window. Views menus are asynchronous, so
  // this returns while the menu is still open.
  void OpenMenu() {
    menu_model_ = std::make_unique<ui::SimpleMenuModel>(&menu_delegate_);
    menu_model_->AddItem(/*command_id=*/1, u"Item");
    menu_runner_ = std::make_unique<views::MenuRunner>(
        menu_model_.get(), views::MenuRunner::CONTEXT_MENU);
    views::Widget* const widget =
        BrowserView::GetBrowserViewForBrowser(browser())->GetWidget();
    menu_runner_->RunMenuAt(
        widget, /*button_controller=*/nullptr,
        gfx::Rect(widget->GetWindowBoundsInScreen().CenterPoint(), gfx::Size()),
        views::MenuAnchorPosition::kTopLeft, ui::mojom::MenuSourceType::kMouse);
  }

  void CloseMenu() {
    if (menu_runner_) {
      menu_runner_->Cancel();
      menu_runner_.reset();
      menu_model_.reset();
    }
  }

  // WidgetObserver:
  void OnWidgetDestroying(views::Widget* widget) override {
    was_observing_in_destroying_ =
        widget->HasObserver(GetExclusiveAccessBubbleView());
    was_destroying_ = true;
    widget->RemoveObserver(this);
  }

 protected:
  bool was_destroying_ = false;
  bool was_observing_in_destroying_ = false;

 private:
  TestMenuDelegate menu_delegate_;
  std::unique_ptr<ui::SimpleMenuModel> menu_model_;
  std::unique_ptr<views::MenuRunner> menu_runner_;
};

// Simulate obscure codepaths resulting in the bubble Widget being closed before
// the ExclusiveAccessBubbleViews destructor asks for it. If a close bypasses
// the destructor, animations could still be running that attempt to manipulate
// a destroyed Widget and crash.
IN_PROC_BROWSER_TEST_F(ExclusiveAccessBubbleViewsTest, NativeClose) {
  EXPECT_FALSE(GetExclusiveAccessBubbleView());
  EnterActiveTabFullscreen();
  EXPECT_TRUE(GetExclusiveAccessBubbleView());

  GetExclusiveAccessBubbleView()->GetView()->GetWidget()->AddObserver(this);

  // Simulate the bubble being closed out from under its controller, which seems
  // to happen in some odd corner cases, like system log-off while the bubble is
  // showing.
  GetExclusiveAccessBubbleView()->GetView()->GetWidget()->CloseNow();
  EXPECT_FALSE(GetExclusiveAccessBubbleView());

  // Verify that teardown is really happening via OnWidgetDestroyed() rather
  // than the usual path via the ExclusiveAccessBubbleViews destructor. Since
  // the destructor always first removes ExclusiveAccessBubbleViews as an
  // observer before starting the close, checking in OnWidgetDestroyed that it's
  // still observing achieves this.
  EXPECT_TRUE(was_observing_in_destroying_);
  EXPECT_TRUE(was_destroying_);
}

// Tests that creating an exclusive access bubble for a download does not crash,
// despite the type being EXCLUSIVE_ACCESS_BUBBLE_TYPE_NONE. See
// crbug.com/40278531.
IN_PROC_BROWSER_TEST_F(ExclusiveAccessBubbleViewsTest, CreateForDownload) {
  ExclusiveAccessBubbleViews bubble(GetContext(), {.has_download = true},
                                    base::NullCallback());
  EXPECT_TRUE(IsBubbleDownloadNotification(&bubble));
}

// Ensure the bubble reshows on mouse move events after a suppression period.
// TODO(crbug.com/336399260): Enable on macOS
// TODO(crbug.com/372814576): Enable on Wayland
#if BUILDFLAG(IS_MAC)
#define MAYBE_ReshowOnMove DISABLED_ReshowOnMove
#else
#define MAYBE_ReshowOnMove ReshowOnMove
#endif
IN_PROC_BROWSER_TEST_F(ExclusiveAccessBubbleViewsTest, MAYBE_ReshowOnMove) {
#if BUILDFLAG(IS_OZONE)
  if (::ui::OzonePlatform::RunningOnWaylandForTest()) {
    GTEST_SKIP() << "Skipping for Wayland";
  }
#endif
  // Click on the tab now, so test events are sent to that target later.
  ui_test_utils::ClickOnView(browser(), VIEW_ID_TAB_CONTAINER);

  // Show the bubble, wait for it to hide, and clear the 15min snooze signal.
  {
    auto task_runner = base::MakeRefCounted<base::TestMockTimeTaskRunner>();
    base::TestMockTimeTaskRunner::ScopedContext scoped_context(
        task_runner.get());

    ExclusiveAccessBubbleHideCallback callback =
        base::BindLambdaForTesting([&](ExclusiveAccessBubbleHideReason reason) {
          EXPECT_EQ(reason, ExclusiveAccessBubbleHideReason::kTimeout);
        });
    GetExclusiveAccessManager()->context()->UpdateExclusiveAccessBubble(
        {.origin = url::Origin::Create(GURL("http://example.com")),
         .type = EXCLUSIVE_ACCESS_BUBBLE_TYPE_FULLSCREEN_EXIT_INSTRUCTION},
        std::move(callback));
    EXPECT_TRUE(IsExclusiveAccessBubbleDisplayed());

    task_runner->FastForwardBy(ExclusiveAccessBubble::kShowTime * 2);
  }

  FinishExclusiveAccessBubbleAnimation();
  EXPECT_FALSE(IsExclusiveAccessBubbleDisplayed());
  ClearSnooze();

  // The bubble reshows on a mouse move event.
  const auto point = BrowserView::GetBrowserViewForBrowser(browser())
                         ->GetBoundsInScreen()
                         .CenterPoint();
  base::RunLoop move_run_loop;
  ui_controls::SendMouseMoveNotifyWhenDone(point.x(), point.y(),
                                           move_run_loop.QuitClosure());
  move_run_loop.Run();
  EXPECT_TRUE(IsExclusiveAccessBubbleDisplayed());
}

// Ensure the bubble reshows on mouse click events after a suppression period.
// TODO(crbug.com/336399260): Enable on macOS
// TODO(crbug.com/372814576): Enable on Wayland
#if BUILDFLAG(IS_MAC)
#define MAYBE_ReshowOnClick DISABLED_ReshowOnClick
#else
#define MAYBE_ReshowOnClick ReshowOnClick
#endif
IN_PROC_BROWSER_TEST_F(ExclusiveAccessBubbleViewsTest, MAYBE_ReshowOnClick) {
#if BUILDFLAG(IS_OZONE)
  if (::ui::OzonePlatform::RunningOnWaylandForTest()) {
    GTEST_SKIP() << "Skipping for Wayland";
  }
#endif
  // Click on the tab now, so test events are sent to that target later.
  ui_test_utils::ClickOnView(browser(), VIEW_ID_TAB_CONTAINER);

  // Show the bubble, wait for it to hide, and clear the 15min snooze signal.
  {
    auto task_runner = base::MakeRefCounted<base::TestMockTimeTaskRunner>();
    base::TestMockTimeTaskRunner::ScopedContext scoped_context(
        task_runner.get());

    ExclusiveAccessBubbleHideCallback callback =
        base::BindLambdaForTesting([&](ExclusiveAccessBubbleHideReason reason) {
          EXPECT_EQ(reason, ExclusiveAccessBubbleHideReason::kTimeout);
        });

    GetExclusiveAccessManager()->context()->UpdateExclusiveAccessBubble(
        {.origin = url::Origin::Create(GURL("http://example.com")),
         .type = EXCLUSIVE_ACCESS_BUBBLE_TYPE_FULLSCREEN_EXIT_INSTRUCTION},
        std::move(callback));
    EXPECT_TRUE(IsExclusiveAccessBubbleDisplayed());

    task_runner->FastForwardBy(ExclusiveAccessBubble::kShowTime * 2);
  }

  FinishExclusiveAccessBubbleAnimation();
  EXPECT_FALSE(IsExclusiveAccessBubbleDisplayed());
  ClearSnooze();

  // The bubble reshows on a mouse click event; avoid sending a move event.
  base::RunLoop click_run_loop;
  ui_controls::SendMouseEventsNotifyWhenDone(
      ui_controls::LEFT, ui_controls::DOWN, click_run_loop.QuitClosure());
  click_run_loop.Run();
  EXPECT_TRUE(IsExclusiveAccessBubbleDisplayed());
}

// TODO(crbug.com/528276492): Reenable on Mac.
#if BUILDFLAG(IS_MAC)
#define MAYBE_PresentationWatchdog DISABLED_PresentationWatchdog
#else
#define MAYBE_PresentationWatchdog PresentationWatchdog
#endif
IN_PROC_BROWSER_TEST_F(ExclusiveAccessBubbleViewsTest,
                       MAYBE_PresentationWatchdog) {
  ExclusiveAccessBubbleViews::set_simulate_gpu_hang_for_testing(true);

  // Enter fullscreen. This should trigger bubble creation.
  EnterActiveTabFullscreen();
  EXPECT_TRUE(GetExclusiveAccessBubbleView());
  EXPECT_TRUE(IsFullscreenForBrowser() || IsWindowFullscreenForTabOrPending());

  // Wait for the watchdog to fire (timeout is 1.5s after the browser window is
  // presented).
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !IsFullscreenForBrowser() && !IsWindowFullscreenForTabOrPending();
  }));

  // The watchdog should have fired, and we should have exited fullscreen.
  EXPECT_FALSE(IsFullscreenForBrowser() || IsWindowFullscreenForTabOrPending());
  EXPECT_FALSE(GetExclusiveAccessBubbleView());

  // Clean up.
  ExclusiveAccessBubbleViews::set_simulate_gpu_hang_for_testing(false);
}

// TODO(crbug.com/528276492): Reenable on Mac.
#if BUILDFLAG(IS_MAC)
#define MAYBE_PresentationWatchdogWaitsForBrowserWindow \
  DISABLED_PresentationWatchdogWaitsForBrowserWindow
#else
#define MAYBE_PresentationWatchdogWaitsForBrowserWindow \
  PresentationWatchdogWaitsForBrowserWindow
#endif
// The watchdog must not exit fullscreen while the browser window itself isn't
// being presented, e.g. because the system compositor considers it hidden. In
// that case the fullscreen contents aren't visible either. See
// crbug.com/541504510.
IN_PROC_BROWSER_TEST_F(ExclusiveAccessBubbleViewsTest,
                       MAYBE_PresentationWatchdogWaitsForBrowserWindow) {
  ExclusiveAccessBubbleViews::set_simulate_gpu_hang_for_testing(true);
  ExclusiveAccessBubbleViews::
      set_simulate_unpresented_browser_window_for_testing(true);
  absl::Cleanup reset_test_hooks = [] {
    ExclusiveAccessBubbleViews::
        set_simulate_unpresented_browser_window_for_testing(false);
    ExclusiveAccessBubbleViews::set_simulate_gpu_hang_for_testing(false);
  };

  EnterActiveTabFullscreen();
  ASSERT_TRUE(GetExclusiveAccessBubbleView());
  EXPECT_TRUE(IsFullscreenForBrowser() || IsWindowFullscreenForTabOrPending());

  // Wait longer than the watchdog timeout. Fullscreen should be retained since
  // the browser window was never presented.
  Wait(base::Milliseconds(2000));
  EXPECT_TRUE(IsFullscreenForBrowser() || IsWindowFullscreenForTabOrPending());
  ASSERT_TRUE(GetExclusiveAccessBubbleView());

  // Once the browser window is presented without the bubble, the watchdog
  // should exit fullscreen.
  GetExclusiveAccessBubbleView()->SimulateBrowserWindowPresentedForTesting();
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !IsFullscreenForBrowser() && !IsWindowFullscreenForTabOrPending();
  }));
  EXPECT_FALSE(GetExclusiveAccessBubbleView());
}

// This test is Windows-only because it tests Win32-specific pointer-lock
// behavior (unadjusted movement drifting the cursor to the fullscreen window's
// top boundary, where resize-border hit testing can intercept clicks).
#if BUILDFLAG(IS_WIN)
IN_PROC_BROWSER_TEST_F(ExclusiveAccessBubbleViewsTest,
                       PointerLockUnadjustedMovementFullscreenClickAtTop) {
  // Navigate to a blank page.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("about:blank")));

  // Focus the tab content.
  ui_test_utils::FocusView(browser(), VIEW_ID_TAB_CONTAINER);
  ui_test_utils::WaitForViewFocus(browser(), VIEW_ID_TAB_CONTAINER,
                                  /*focused=*/true);

  // Enter tab fullscreen.
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::ExecJs(web_contents,
                              "document.documentElement.requestFullscreen()"));
  ASSERT_EQ(true,
            content::EvalJs(web_contents, "!!document.fullscreenElement"));

  // Set up listeners for lock and mouse events.
  ASSERT_TRUE(content::ExecJs(web_contents, R"(
    window.lockStatus = '';
    window.mousedownCount = 0;
    window.mouseupCount = 0;
    window.addEventListener('mousedown', () => { window.mousedownCount++; });
    window.addEventListener('mouseup', () => { window.mouseupCount++; });
    document.addEventListener('click', () => {
      document.body.requestPointerLock({unadjustedMovement: true})
        .then(() => { window.lockStatus = 'success'; })
        .catch((e) => { window.lockStatus = 'error: ' + e.name; });
    }, {once: true});
  )"));

  // Send a click in the center of the window to trigger pointer lock.
  views::Widget* widget =
      BrowserView::GetBrowserViewForBrowser(browser())->GetWidget();
  const gfx::Point center = widget->GetWindowBoundsInScreen().CenterPoint();
  ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(center));
  ASSERT_TRUE(ui_test_utils::SendMouseEventsSync(
      ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP));

  // Wait for pointer lock to be acquired.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !content::EvalJs(web_contents, "window.lockStatus")
                .ExtractString()
                .empty();
  }));
  ASSERT_EQ(content::EvalJs(web_contents, "window.lockStatus").ExtractString(),
            "success");
  ASSERT_EQ(
      1, content::EvalJs(web_contents, "window.mousedownCount").ExtractInt());
  ASSERT_EQ(1,
            content::EvalJs(web_contents, "window.mouseupCount").ExtractInt());

  // Verify capture is not held. Otherwise, the click could be delivered to the
  // page regardless of the hit-test result.
  ASSERT_EQ(nullptr, ::GetCapture());

  // Move the mouse to the top of the pointer-lock clipping region.
  RECT clip;
  ASSERT_TRUE(::GetClipCursor(&clip));
  INPUT move = {};
  move.type = INPUT_MOUSE;
  move.mi.dy = -10000;
  move.mi.dwFlags = MOUSEEVENTF_MOVE;
  ASSERT_EQ(1u, ::SendInput(1, &move, sizeof(move)));
  ASSERT_TRUE(base::test::RunUntil([&] {
    POINT position;
    return ::GetCursorPos(&position) && position.y == clip.top;
  }));

  // Click at the top edge.
  ASSERT_TRUE(ui_controls::SendMouseEvents(
      ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP));

  // Wait for the top-edge mouse down and up events to reach the page.
  EXPECT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(
               web_contents,
               "window.mousedownCount >= 2 && window.mouseupCount >= 2")
        .ExtractBool();
  }));

  // Check if mouse down and up events were registered on the page.
  EXPECT_EQ(
      2, content::EvalJs(web_contents, "window.mousedownCount").ExtractInt());
  EXPECT_EQ(2,
            content::EvalJs(web_contents, "window.mouseupCount").ExtractInt());
}
#endif  // BUILDFLAG(IS_WIN)

// Menus are excluded on Mac because `MenuRunner` runs a blocking native menu
// there, and because the fullscreen transition only cancels menus once the
// AppKit animation completes. See crbug.com/40060516.
#if !BUILDFLAG(IS_MAC)

// The exit instruction must not be covered by a menu when a page takes the
// screen. `MenuController` cancels menus when the browser widget's show state
// changes, which covers this case today, but that is incidental; this test
// pins the behavior down.
IN_PROC_BROWSER_TEST_F(ExclusiveAccessBubbleViewsTest,
                       MenuDismissedEnteringTabFullscreen) {
  OpenMenu();
  ASSERT_TRUE(views::MenuController::GetActiveInstance());

  EnterActiveTabFullscreen();
  ASSERT_TRUE(GetExclusiveAccessBubbleView());

  EXPECT_FALSE(views::MenuController::GetActiveInstance());
}

// As above, but the window is already fullscreen when the page requests
// fullscreen. No show state change occurs in that case, so the bubble itself is
// responsible for dismissing the menu.
IN_PROC_BROWSER_TEST_F(ExclusiveAccessBubbleViewsTest,
                       MenuDismissedEnteringTabFullscreenWhileFullscreen) {
  GetFullscreenController()->ToggleBrowserFullscreenMode(
      /*user_initiated=*/true);
  WaitAndVerifyFullscreenState(/*browser_fullscreen=*/true,
                               /*tab_fullscreen=*/false);

  OpenMenu();
  ASSERT_TRUE(views::MenuController::GetActiveInstance());

  EnterActiveTabFullscreen();
  ASSERT_TRUE(GetExclusiveAccessBubbleView());

  EXPECT_FALSE(views::MenuController::GetActiveInstance());
}

// A menu that opens after the bubble is already showing can cover it for the
// bubble's entire lifetime. Such a show must not consume `kSnoozeTime`, which
// would otherwise suppress the exit instruction for the next 15 minutes.
IN_PROC_BROWSER_TEST_F(ExclusiveAccessBubbleViewsTest,
                       ObscuredBubbleReshowsOnNextInteraction) {
  EnterActiveTabFullscreen();
  ASSERT_TRUE(GetExclusiveAccessBubbleView());

  // `EnterActiveTabFullscreen()` does not deliver a real user gesture, so the
  // bubble already arms a re-show. Clear it to observe the menu's effect alone.
  ClearMustShowOnNextInteraction();
  ASSERT_FALSE(MustShowOnNextInteraction());

  OpenMenu();
  ASSERT_TRUE(views::MenuController::GetActiveInstance());

  // Let the show time elapse, so the bubble hides while the menu is still open.
  Wait(ExclusiveAccessBubble::kShowTime * 2);
  ASSERT_TRUE(GetExclusiveAccessBubbleView());

  EXPECT_TRUE(MustShowOnNextInteraction());
}

// Counterpart to the above: an unobscured show is allowed to consume the snooze
// period as usual.
IN_PROC_BROWSER_TEST_F(ExclusiveAccessBubbleViewsTest,
                       UnobscuredBubbleDoesNotReshowOnNextInteraction) {
  EnterActiveTabFullscreen();
  ASSERT_TRUE(GetExclusiveAccessBubbleView());

  ClearMustShowOnNextInteraction();
  ASSERT_FALSE(MustShowOnNextInteraction());

  Wait(ExclusiveAccessBubble::kShowTime * 2);
  ASSERT_TRUE(GetExclusiveAccessBubbleView());
  ASSERT_FALSE(views::MenuController::GetActiveInstance());

  EXPECT_FALSE(MustShowOnNextInteraction());
}

// Browser-initiated fullscreen is user-initiated, and the user commonly opens
// the app menu while the bubble is still showing. That must not arm a re-show,
// or the exit instruction unexpectedly reappears on the next interaction. See
// crbug.com/574452272.
//
// Excluded on ChromeOS because browser fullscreen uses immersive mode there and
// suppresses the exit instruction bubble (see
// `ShouldUseImmersiveFullscreen()` in
// `browser_view_exclusive_access_context.cc`).
#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(ExclusiveAccessBubbleViewsTest,
                       MenuDuringBrowserFullscreenDoesNotReshowBubble) {
  GetFullscreenController()->ToggleBrowserFullscreenMode(
      /*user_initiated=*/true);
  WaitAndVerifyFullscreenState(/*browser_fullscreen=*/true,
                               /*tab_fullscreen=*/false);
  ASSERT_TRUE(GetExclusiveAccessBubbleView());

  ClearMustShowOnNextInteraction();
  ASSERT_FALSE(MustShowOnNextInteraction());

  OpenMenu();
  ASSERT_TRUE(views::MenuController::GetActiveInstance());

  // Let the show time elapse, so the bubble hides while the menu is still open.
  Wait(ExclusiveAccessBubble::kShowTime * 2);
  ASSERT_TRUE(GetExclusiveAccessBubbleView());
  ASSERT_TRUE(views::MenuController::GetActiveInstance());

  EXPECT_FALSE(MustShowOnNextInteraction());
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

// When a menu is open while the pointer lock exit instruction bubble times out,
// the show may have been covered by the menu. That timeout must be reported as
// `kInterrupted` rather than `kTimeout`, so that `PointerLockController` does
// not grant silent pointer lock permission and suppress the exit instruction on
// a subsequent target-initiated relock. See crbug.com/583171525.
IN_PROC_BROWSER_TEST_F(ExclusiveAccessBubbleViewsTest,
                       ObscuredPointerLockBubbleDoesNotGrantSilentLock) {
  pointer_lock_bubble_hide_reason_recorder_.clear();
  RequestToLockPointer(/*user_gesture=*/true,
                       /*last_unlocked_by_target=*/false);
  ASSERT_TRUE(GetExclusiveAccessManager()
                  ->pointer_lock_controller()
                  ->IsPointerLocked());
  ASSERT_TRUE(GetExclusiveAccessBubbleView());
  EXPECT_EQ(EXCLUSIVE_ACCESS_BUBBLE_TYPE_POINTERLOCK_EXIT_INSTRUCTION,
            GetExclusiveAccessBubbleType());

  OpenMenu();
  ASSERT_TRUE(views::MenuController::GetActiveInstance());

  // Let the show time elapse while the menu is still open.
  Wait(ExclusiveAccessBubble::kShowTime * 2);
  ASSERT_TRUE(views::MenuController::GetActiveInstance());

  ASSERT_EQ(1ul, pointer_lock_bubble_hide_reason_recorder_.size());
  EXPECT_EQ(ExclusiveAccessBubbleHideReason::kInterrupted,
            pointer_lock_bubble_hide_reason_recorder_[0]);

  // A subsequent target-initiated unlock + relock must not be silent and must
  // display the exit instruction bubble.
  LostPointerLock();
  RequestToLockPointer(/*user_gesture=*/false,
                       /*last_unlocked_by_target=*/true);

  EXPECT_TRUE(GetExclusiveAccessManager()
                  ->pointer_lock_controller()
                  ->IsPointerLocked());
  EXPECT_FALSE(GetExclusiveAccessManager()
                   ->pointer_lock_controller()
                   ->IsPointerLockedSilently());
  EXPECT_EQ(EXCLUSIVE_ACCESS_BUBBLE_TYPE_POINTERLOCK_EXIT_INSTRUCTION,
            GetExclusiveAccessBubbleType());
  EXPECT_TRUE(IsExclusiveAccessBubbleDisplayed());
}

#endif  // !BUILDFLAG(IS_MAC)

// Updating a bubble with identical params while it is mid-fade-out after
// HideImmediately() must re-show the bubble and preserve its hide callback
// rather than early-returning (crbug.com/583171677).
IN_PROC_BROWSER_TEST_F(ExclusiveAccessBubbleViewsTest,
                       UpdateDuringHideFadeOutReshowsBubble) {
  auto task_runner = base::MakeRefCounted<base::TestMockTimeTaskRunner>();
  base::TestMockTimeTaskRunner::ScopedContext scoped_context(task_runner.get());

  const ExclusiveAccessBubbleParams params{
      .origin = url::Origin::Create(GURL("http://example.com")),
      .type = EXCLUSIVE_ACCESS_BUBBLE_TYPE_POINTERLOCK_EXIT_INSTRUCTION};
  GetExclusiveAccessManager()->context()->UpdateExclusiveAccessBubble(
      params, base::NullCallback());
  ExclusiveAccessBubbleViews* bubble = GetExclusiveAccessBubbleView();
  ASSERT_TRUE(bubble);
  FinishExclusiveAccessBubbleAnimation();
  ASSERT_TRUE(bubble->IsVisible());

  // Start the 150 ms HideImmediately() fade-out; popup_ stays visible while
  // animation_->IsClosing() is true.
  bubble->HideImmediately();
  ASSERT_TRUE(bubble->IsVisible());
  ASSERT_TRUE(bubble->animation_for_test()->IsClosing());

  // A notice-required re-request arriving during the fade-out must reverse the
  // hide animation and run the new hide callback on timeout.
  base::test::TestFuture<ExclusiveAccessBubbleHideReason> hide_reason;
  bubble->Update(params, hide_reason.GetCallback());
  EXPECT_TRUE(bubble->animation_for_test()->IsShowing());

  FinishExclusiveAccessBubbleAnimation();
  EXPECT_TRUE(bubble->IsVisible());
  task_runner->FastForwardBy(ExclusiveAccessBubble::kShowTime * 2);
  ASSERT_TRUE(hide_reason.IsReady());
  EXPECT_EQ(ExclusiveAccessBubbleHideReason::kTimeout, hide_reason.Get());
}

// Updating an already-visible bubble to a new exclusive-access mode must
// restart hide_timeout_ so the previous mode's timer does not dismiss the new
// notice prematurely (crbug.com/566305734, crbug.com/540031294).
IN_PROC_BROWSER_TEST_F(ExclusiveAccessBubbleViewsTest,
                       UpdateWhileVisibleRestartsHideTimer) {
  auto task_runner = base::MakeRefCounted<base::TestMockTimeTaskRunner>();
  base::TestMockTimeTaskRunner::ScopedContext scoped_context(task_runner.get());

  const url::Origin origin = url::Origin::Create(GURL("http://example.com"));
  GetExclusiveAccessManager()->context()->UpdateExclusiveAccessBubble(
      {.origin = origin,
       .type = EXCLUSIVE_ACCESS_BUBBLE_TYPE_POINTERLOCK_EXIT_INSTRUCTION},
      base::NullCallback());
  ExclusiveAccessBubbleViews* bubble = GetExclusiveAccessBubbleView();
  ASSERT_TRUE(bubble);
  // Complete the fade-in so animation_->IsShowing() is true while
  // animation_->is_animating() is false.
  FinishExclusiveAccessBubbleAnimation();
  ASSERT_TRUE(bubble->animation_for_test()->IsShowing());
  ASSERT_FALSE(bubble->animation_for_test()->is_animating());

  // Advance close to the first notice's hide deadline, then transition to
  // fullscreen + pointer lock (crbug.com/540031294).
  task_runner->FastForwardBy(ExclusiveAccessBubble::kShowTime -
                             base::Milliseconds(200));
  bubble->Update(
      {.origin = origin,
       .type =
           EXCLUSIVE_ACCESS_BUBBLE_TYPE_FULLSCREEN_POINTERLOCK_EXIT_INSTRUCTION},
      base::NullCallback());

  // Crossing the first notice's deadline must not hide the updated notice.
  task_runner->FastForwardBy(base::Milliseconds(500));
  EXPECT_TRUE(bubble->animation_for_test()->IsShowing());
  EXPECT_TRUE(bubble->IsVisible());

  // Likewise when transitioning from tab fullscreen back to browser fullscreen
  // just before the hide deadline (crbug.com/566305734).
  task_runner->FastForwardBy(ExclusiveAccessBubble::kShowTime -
                             base::Milliseconds(700));
  bubble->Update(
      {.type =
           EXCLUSIVE_ACCESS_BUBBLE_TYPE_BROWSER_FULLSCREEN_EXIT_INSTRUCTION},
      base::NullCallback());
  task_runner->FastForwardBy(base::Milliseconds(500));
  EXPECT_TRUE(bubble->animation_for_test()->IsShowing());
  EXPECT_TRUE(bubble->IsVisible());
}

#if !BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_F(ExclusiveAccessBubbleViewsTest,
                       UpdateWhileVisibleArmsWatchdogWithRealPresentation) {
  ExclusiveAccessBubbleViews::set_skip_presentation_delay_for_testing(false);
  absl::Cleanup reset_hooks = [] {
    ExclusiveAccessBubbleViews::set_simulate_gpu_hang_for_testing(false);
    ExclusiveAccessBubbleViews::set_skip_presentation_delay_for_testing(true);
  };

  EnterActiveTabFullscreen();
  ExclusiveAccessBubbleViews* bubble = GetExclusiveAccessBubbleView();
  ASSERT_TRUE(bubble);
  FinishExclusiveAccessBubbleAnimation();
  ASSERT_TRUE(bubble->animation_for_test()->IsShowing());
  ASSERT_FALSE(bubble->animation_for_test()->is_animating());
  // Wait for the first presentation to stop the initial watchdog, so that only
  // the watchdog armed by the update below can exit fullscreen.
  ASSERT_TRUE(base::test::RunUntil([&]() { return IsHideTimerRunning(); }));

  // Simulate a hung compositor on an update to an already-visible bubble;
  // Show() must still arm the watchdog and exit fullscreen.
  ExclusiveAccessBubbleViews::set_simulate_gpu_hang_for_testing(true);
  bubble->Update(
      {.origin = url::Origin::Create(GURL("http://example.com")),
       .type =
           EXCLUSIVE_ACCESS_BUBBLE_TYPE_FULLSCREEN_POINTERLOCK_EXIT_INSTRUCTION},
      base::NullCallback());
  // The text is unchanged, so nothing else damages the browser window. It must
  // still draw a frame to start the watchdog.
  EXPECT_TRUE(BrowserView::GetBrowserViewForBrowser(browser())
                  ->GetWidget()
                  ->GetCompositor()
                  ->next_commit_forces_minimal_damage_for_testing());
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !IsFullscreenForBrowser() && !IsWindowFullscreenForTabOrPending();
  }));
}

// Fullscreen and fullscreen + pointer lock share the same text, so switching
// between them or forcing a re-show while the bubble is visible damages
// nothing. The bubble must still receive presentation feedback to restart
// hide_timeout_; otherwise the watchdog exits fullscreen.
IN_PROC_BROWSER_TEST_F(ExclusiveAccessBubbleViewsTest,
                       UpdateWithUnchangedTextRestartsHideTimer) {
  ExclusiveAccessBubbleViews::set_skip_presentation_delay_for_testing(false);
  absl::Cleanup reset_hooks = [] {
    ExclusiveAccessBubbleViews::set_skip_presentation_delay_for_testing(true);
  };

  EnterActiveTabFullscreen();
  ExclusiveAccessBubbleViews* bubble = GetExclusiveAccessBubbleView();
  ASSERT_TRUE(bubble);
  FinishExclusiveAccessBubbleAnimation();
  ASSERT_TRUE(base::test::RunUntil([&]() { return IsHideTimerRunning(); }));

  ExclusiveAccessBubbleParams params = bubble->params();
  params.type =
      EXCLUSIVE_ACCESS_BUBBLE_TYPE_FULLSCREEN_POINTERLOCK_EXIT_INSTRUCTION;
  bubble->Update(params, base::NullCallback());
  EXPECT_FALSE(IsHideTimerRunning());
  ASSERT_TRUE(base::test::RunUntil([&]() { return IsHideTimerRunning(); }));

  params.force_update = true;
  bubble->Update(params, base::NullCallback());
  EXPECT_FALSE(IsHideTimerRunning());
  EXPECT_TRUE(base::test::RunUntil([&]() { return IsHideTimerRunning(); }));
  EXPECT_TRUE(IsWindowFullscreenForTabOrPending());
}
#endif
