// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/exclusive_access/browser_view_exclusive_access_context.h"

#include <memory>

#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/task/bind_post_task.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "chrome/browser/ui/views/exclusive_access/exclusive_access_bubble_views.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/base_window.h"
#include "ui/views/view_tracker.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/wm/window_pin_util.h"
#include "base/time/time.h"
#include "chrome/browser/ash/boca/on_task/on_task_locked_controller.h"
#include "chrome/browser/ui/chromeos/locked_state/locked_state_controller.h"
#include "chrome/browser/ui/views/fullscreen_control/fullscreen_control_host.h"
#include "chromeos/ui/base/window_properties.h"
#include "ui/aura/window.h"
#include "ui/events/event.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/geometry/point_f.h"
#endif

class BrowserViewExclusiveAccessContextTest : public InProcessBrowserTest {
 public:
  void SetUp() override {
    scoped_feature_list_.InitAndDisableFeature(features::kWebium);
    InProcessBrowserTest::SetUp();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(BrowserViewExclusiveAccessContextTest,
                       ManagerUsesBrowserViewContext) {
  ASSERT_TRUE(BrowserView::GetBrowserViewForBrowser(browser()));

  auto* context = BrowserViewExclusiveAccessContext::From(browser());
  ASSERT_TRUE(context);
  auto* manager = ExclusiveAccessManager::From(browser());
  ASSERT_TRUE(manager);
  EXPECT_EQ(context, manager->context());
}

IN_PROC_BROWSER_TEST_F(BrowserViewExclusiveAccessContextTest,
                       ReusesBubbleBeforeDeferredDestruction) {
  auto* context = BrowserViewExclusiveAccessContext::From(browser());
  ASSERT_TRUE(context);
  ExclusiveAccessBubbleParams params{
      .type = EXCLUSIVE_ACCESS_BUBBLE_TYPE_FULLSCREEN_EXIT_INSTRUCTION};
  context->UpdateExclusiveAccessBubble(params, base::NullCallback());
  auto* bubble = context->exclusive_access_bubble();
  ASSERT_TRUE(bubble);

  // Closing is deferred so that callers on the bubble's stack remain valid.
  context->UpdateExclusiveAccessBubble(
      {.type = EXCLUSIVE_ACCESS_BUBBLE_TYPE_NONE}, base::NullCallback());
  ASSERT_EQ(bubble, context->exclusive_access_bubble());

  // A new notification before that task runs must cancel the pending deletion.
  params.has_download = true;
  context->UpdateExclusiveAccessBubble(params, base::NullCallback());

  // The destruction task was posted to this same runner. Wait for a task
  // queued after it before checking that cancellation preserved the bubble.
  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
  ASSERT_EQ(bubble, context->exclusive_access_bubble());
  EXPECT_TRUE(context->exclusive_access_bubble()->params().has_download);
}

class BrowserViewExclusiveAccessContextShutdownTest
    : public InProcessBrowserTest,
      public testing::WithParamInterface<bool> {};

IN_PROC_BROWSER_TEST_P(BrowserViewExclusiveAccessContextShutdownTest,
                       CloseWindowWithBubble) {
  BrowserWindowInterface* window = CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(GetProfile(), /*from_user_gesture=*/true));
  chrome::AddTabAt(window, GURL("about:blank"), -1, true);
  window->GetWindow()->Show();

  auto* context = BrowserViewExclusiveAccessContext::From(window);
  ASSERT_TRUE(context);
  auto hide_count = std::make_shared<int>(0);
  context->UpdateExclusiveAccessBubble(
      {.type = EXCLUSIVE_ACCESS_BUBBLE_TYPE_FULLSCREEN_EXIT_INSTRUCTION},
      base::BindLambdaForTesting(
          [hide_count](ExclusiveAccessBubbleHideReason reason) {
            EXPECT_EQ(ExclusiveAccessBubbleHideReason::kInterrupted, reason);
            ++*hide_count;
          }));
  ASSERT_TRUE(context->exclusive_access_bubble());
  base::RunLoop bubble_deleted;
  views::ViewTracker bubble_view(context->exclusive_access_bubble()->GetView());
  // Post the quit task so any previously queued destruction task is processed
  // even if closing the window deletes the view synchronously.
  bubble_view.SetIsDeletingCallback(
      base::BindPostTask(base::SingleThreadTaskRunner::GetCurrentDefault(),
                         bubble_deleted.QuitClosure()));

  if (GetParam()) {
    context->UpdateExclusiveAccessBubble(
        {.type = EXCLUSIVE_ACCESS_BUBBLE_TYPE_NONE}, base::NullCallback());
    ASSERT_TRUE(context->exclusive_access_bubble());
  }

  // Destroy the widget synchronously, including its window features, then wait
  // for the bubble view to be deleted and its deletion callback to run.
  ui_test_utils::BrowserDestroyedObserver destroyed(window);
  BrowserView::GetBrowserViewForBrowser(window)->GetWidget()->CloseNow();
  destroyed.Wait();
  bubble_deleted.Run();
  EXPECT_FALSE(bubble_view.view());
  EXPECT_EQ(1, *hide_count);
}

INSTANTIATE_TEST_SUITE_P(All,
                         BrowserViewExclusiveAccessContextShutdownTest,
                         testing::Bool());

#if BUILDFLAG(IS_CHROMEOS)
namespace {

class BrowserViewExclusiveAccessContextLockedStateTest
    : public InProcessBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  BrowserViewExclusiveAccessContextLockedStateTest() {
    scoped_feature_list_.InitWithFeatureStates(
        {{features::kWebium, false},
         {features::kUseUnifiedLockedStateController, GetParam()}});
  }
  BrowserViewExclusiveAccessContextLockedStateTest(
      const BrowserViewExclusiveAccessContextLockedStateTest&) = delete;
  BrowserViewExclusiveAccessContextLockedStateTest& operator=(
      const BrowserViewExclusiveAccessContextLockedStateTest&) = delete;
  ~BrowserViewExclusiveAccessContextLockedStateTest() override = default;

 protected:
  void EnterLockedState(chromeos::LockedState state) {
    if (features::IsUseUnifiedLockedStateControllerEnabled()) {
      auto* controller = chromeos::LockedStateController::From(browser());
      ASSERT_TRUE(controller);
      if (state == chromeos::LockedState::kUnlocked) {
        ASSERT_TRUE(controller->Unlock(controller->GetState()));
      } else {
        ASSERT_TRUE(controller->Lock(state));
        if (state == chromeos::LockedState::kOnTaskLockedPaused) {
          BrowserView::GetBrowserViewForBrowser(browser())
              ->FullscreenStateChanged();
        }
      }
      return;
    }

    aura::Window* window = browser()->GetWindow()->GetNativeWindow();
    auto* on_task_controller =
        ash::boca::OnTaskLockedController::From(browser());
    switch (state) {
      case chromeos::LockedState::kUnlocked:
        ash::UnpinWindow(window);
        if (on_task_controller->is_locked_for_on_task()) {
          window->SetProperty(chromeos::kUseImmersiveInTrustedPinned, true);
          on_task_controller->set_locked_for_on_task(false);
        }
        break;
      case chromeos::LockedState::kExtensionLocked:
        ash::PinWindow(window, /*trusted=*/true);
        break;
      case chromeos::LockedState::kOnTaskPrepared:
        ash::UnpinWindow(window);
        on_task_controller->set_locked_for_on_task(true);
        break;
      case chromeos::LockedState::kOnTaskLocked:
        on_task_controller->set_locked_for_on_task(true);
        ash::PinWindow(window, /*trusted=*/true);
        break;
      case chromeos::LockedState::kOnTaskLockedPaused:
        on_task_controller->set_locked_for_on_task(true);
        window->SetProperty(chromeos::kUseImmersiveInTrustedPinned, false);
        ash::PinWindow(window, /*trusted=*/true);
        BrowserView::GetBrowserViewForBrowser(browser())
            ->FullscreenStateChanged();
        break;
    }
  }

  void VerifyUserCannotExitFullscreen() {
    auto* context = BrowserViewExclusiveAccessContext::From(browser());
    ASSERT_TRUE(context);
    EXPECT_FALSE(context->CanUserExitFullscreen());

    // Hovering at the top edge must not show the fullscreen exit (X) popup.
    auto* host = FullscreenControlHost::From(browser());
    ASSERT_TRUE(host);
    ui::MouseEvent move_to_top(ui::EventType::kMouseMoved, gfx::PointF{100, 0},
                               gfx::PointF{100, 0}, base::TimeTicks::Now(), 0,
                               0);
    host->OnMouseEvent(move_to_top);
    EXPECT_FALSE(host->IsVisible());

    // Exclusive access bubble must be suppressed when locked.
    context->UpdateExclusiveAccessBubble(
        {.type = EXCLUSIVE_ACCESS_BUBBLE_TYPE_FULLSCREEN_EXIT_INSTRUCTION},
        base::NullCallback());
    EXPECT_FALSE(context->exclusive_access_bubble());
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_P(BrowserViewExclusiveAccessContextLockedStateTest,
                       CanUserExitFullscreenAcrossLockedStates) {
  auto* context = BrowserViewExclusiveAccessContext::From(browser());
  ASSERT_TRUE(context);
  EXPECT_TRUE(context->CanUserExitFullscreen());

  // Extension locked fullscreen (Locked Quizzes).
  EnterLockedState(chromeos::LockedState::kExtensionLocked);
  VerifyUserCannotExitFullscreen();

  EnterLockedState(chromeos::LockedState::kUnlocked);
  EXPECT_TRUE(context->CanUserExitFullscreen());

  // OnTask prepared (unpinned).
  EnterLockedState(chromeos::LockedState::kOnTaskPrepared);
  EXPECT_TRUE(context->CanUserExitFullscreen());

  // OnTask locked (Focus mode).
  EnterLockedState(chromeos::LockedState::kOnTaskLocked);
  VerifyUserCannotExitFullscreen();

  // OnTask locked paused (Lock mode).
  EnterLockedState(chromeos::LockedState::kOnTaskLockedPaused);
  VerifyUserCannotExitFullscreen();

  EnterLockedState(chromeos::LockedState::kUnlocked);
  EXPECT_TRUE(context->CanUserExitFullscreen());
}

INSTANTIATE_TEST_SUITE_P(All,
                         BrowserViewExclusiveAccessContextLockedStateTest,
                         testing::Bool());

}  // namespace
#endif  // BUILDFLAG(IS_CHROMEOS)
