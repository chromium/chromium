// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/exclusive_access/exclusive_access_manager_android.h"

#include <android/input.h>

#include <memory>
#include <utility>

#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "chrome/browser/ui/android/exclusive_access/exclusive_access_context_android.h"
#include "chrome/browser/ui/exclusive_access/fullscreen_controller.h"
#include "chrome/browser/ui/exclusive_access/fullscreen_tab_params.h"
#include "chrome/browser/ui/exclusive_access/fullscreen_within_tab_helper.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/input/native_web_keyboard_event.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "ui/events/keycodes/keyboard_codes.h"

namespace {

// Fake ExclusiveAccessContextAndroid that avoids JNI calls while tracking
// fullscreen and bubble transitions driven by ExclusiveAccessManager.
class FakeExclusiveAccessContextAndroid : public ExclusiveAccessContextAndroid {
 public:
  FakeExclusiveAccessContextAndroid(Profile* profile,
                                    content::WebContents* web_contents)
      : profile_(profile), web_contents_(web_contents) {}
  ~FakeExclusiveAccessContextAndroid() override = default;

  Profile* GetProfile() override { return profile_; }

  bool IsFullscreen() const override { return is_fullscreen_; }

  void EnterFullscreen(const url::Origin& origin,
                       ExclusiveAccessBubbleType bubble_type,
                       FullscreenTabParams fullscreen_tab_params) override {
    if (!ignore_enter_fullscreen_) {
      is_fullscreen_ = true;
    }
  }

  void ExitFullscreen() override {
    is_fullscreen_ = false;
    ++exit_fullscreen_count_;
  }

  void UpdateExclusiveAccessBubble(
      const ExclusiveAccessBubbleParams& params,
      ExclusiveAccessBubbleHideCallback first_hide_callback) override {
    if (params.force_update) {
      ++force_bubble_update_count_;
    }
  }

  bool IsExclusiveAccessBubbleDisplayed() const override { return false; }

  void OnExclusiveAccessUserInput() override {}

  content::WebContents* GetWebContentsForExclusiveAccess() override {
    return web_contents_;
  }

  void set_ignore_enter_fullscreen(bool ignore) {
    ignore_enter_fullscreen_ = ignore;
  }

  int exit_fullscreen_count() const { return exit_fullscreen_count_; }
  int force_bubble_update_count() const { return force_bubble_update_count_; }

 private:
  raw_ptr<Profile> profile_;
  raw_ptr<content::WebContents> web_contents_;
  bool is_fullscreen_ = false;
  bool ignore_enter_fullscreen_ = false;
  int exit_fullscreen_count_ = 0;
  int force_bubble_update_count_ = 0;
};

class ExclusiveAccessManagerAndroidTest
    : public ChromeRenderViewHostTestHarness {
 public:
  ExclusiveAccessManagerAndroidTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
  ~ExclusiveAccessManagerAndroidTest() override = default;

  void SetUp() override {
    feature_list_.InitAndEnableFeature(
        features::kPressAndHoldEscToExitBrowserFullscreen);
    ChromeRenderViewHostTestHarness::SetUp();
  }

  std::unique_ptr<ExclusiveAccessManagerAndroid> CreateManager() {
    return std::make_unique<ExclusiveAccessManagerAndroid>(
        std::make_unique<FakeExclusiveAccessContextAndroid>(profile(),
                                                            web_contents()));
  }

  bool SendEscape(ExclusiveAccessManagerAndroid& manager,
                  bool is_key_down,
                  int meta_state = AMETA_NONE) {
    return manager.PreHandleEscapeKeyEvent(/*env=*/nullptr, is_key_down,
                                           meta_state);
  }

  bool SendNativeEscapeDown(
      ExclusiveAccessManagerAndroid& manager,
      int modifiers = blink::WebInputEvent::kNoModifiers) {
    input::NativeWebKeyboardEvent event(blink::WebInputEvent::Type::kKeyDown,
                                        modifiers, base::TimeTicks::Now());
    event.windows_key_code = ui::VKEY_ESCAPE;
    return manager.PreHandleKeyboardEvent(/*env=*/nullptr,
                                          reinterpret_cast<int64_t>(&event));
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(ExclusiveAccessManagerAndroidTest,
       PreHandleEscapeKeyEvent_HoldUnmodifiedEscapeExitsBrowserFullscreen) {
  auto fake_context = std::make_unique<FakeExclusiveAccessContextAndroid>(
      profile(), web_contents());
  FakeExclusiveAccessContextAndroid* context_ptr = fake_context.get();
  ExclusiveAccessManagerAndroid manager(std::move(fake_context));

  // 1. Enter browser immersive mode.
  manager.ToggleBrowserFullscreenMode(/*env=*/nullptr,
                                      /*user_initiated=*/true);
  ASSERT_TRUE(context_ptr->IsFullscreen());

  // 2. Press unmodified Esc down. This should start the hold-to-exit timers
  // rather than exiting or consuming the key immediately.
  EXPECT_FALSE(manager.PreHandleEscapeKeyEvent(
      /*env=*/nullptr, /*is_key_down=*/true, /*meta_state=*/AMETA_NONE));
  EXPECT_TRUE(context_ptr->IsFullscreen());

  // 3. After 0.5s of holding Esc, the "Hold Esc to exit" bubble should be
  // force-updated, while fullscreen remains active.
  task_environment()->FastForwardBy(base::Milliseconds(500));
  EXPECT_EQ(context_ptr->force_bubble_update_count(), 1);
  EXPECT_TRUE(context_ptr->IsFullscreen());

  // 4. After 1.5s total (another 1.0s), the hold timer fires and exits browser
  // immersive mode.
  task_environment()->FastForwardBy(base::Milliseconds(1000));
  EXPECT_FALSE(context_ptr->IsFullscreen());
  EXPECT_EQ(context_ptr->exit_fullscreen_count(), 1);
}

TEST_F(ExclusiveAccessManagerAndroidTest,
       PreHandleEscapeKeyEvent_EarlyReleaseCancelsHoldTimer) {
  auto fake_context = std::make_unique<FakeExclusiveAccessContextAndroid>(
      profile(), web_contents());
  FakeExclusiveAccessContextAndroid* context_ptr = fake_context.get();
  ExclusiveAccessManagerAndroid manager(std::move(fake_context));

  // 1. Enter browser immersive mode.
  manager.ToggleBrowserFullscreenMode(/*env=*/nullptr,
                                      /*user_initiated=*/true);
  ASSERT_TRUE(context_ptr->IsFullscreen());

  // 2. Press Esc down and hold for only 0.4s (short of the 0.5s bubble timer
  // and 1.5s exit timer).
  EXPECT_FALSE(manager.PreHandleEscapeKeyEvent(
      /*env=*/nullptr, /*is_key_down=*/true, /*meta_state=*/AMETA_NONE));
  task_environment()->FastForwardBy(base::Milliseconds(400));

  // 3. Release Esc (is_key_down=false -> kKeyUp), which must cancel the
  // in-flight timers.
  EXPECT_FALSE(manager.PreHandleEscapeKeyEvent(
      /*env=*/nullptr, /*is_key_down=*/false, /*meta_state=*/AMETA_NONE));

  // 4. Advance past both timer thresholds and verify fullscreen stayed active
  // and no bubble/exit occurred.
  task_environment()->FastForwardBy(base::Milliseconds(2000));
  EXPECT_TRUE(context_ptr->IsFullscreen());
  EXPECT_EQ(context_ptr->exit_fullscreen_count(), 0);
  EXPECT_EQ(context_ptr->force_bubble_update_count(), 0);
}

TEST_F(ExclusiveAccessManagerAndroidTest,
       PreHandleEscapeKeyEvent_ModifiedEscapeDoesNotStartHoldTimer) {
  auto fake_context = std::make_unique<FakeExclusiveAccessContextAndroid>(
      profile(), web_contents());
  FakeExclusiveAccessContextAndroid* context_ptr = fake_context.get();
  ExclusiveAccessManagerAndroid manager(std::move(fake_context));

  // 1. Enter browser immersive mode.
  manager.ToggleBrowserFullscreenMode(/*env=*/nullptr,
                                      /*user_initiated=*/true);
  ASSERT_TRUE(context_ptr->IsFullscreen());

  // 2. Press Ctrl+Esc (AMETA_CTRL_ON). Android modifier bits must translate
  // into non-zero WebInputEvent modifiers so native ignores it for the
  // unmodified hold-to-exit shortcut.
  EXPECT_FALSE(manager.PreHandleEscapeKeyEvent(
      /*env=*/nullptr, /*is_key_down=*/true, /*meta_state=*/AMETA_CTRL_ON));

  // 3. Advance past 1.5s and verify fullscreen stayed active with no bubble or
  // exit triggered.
  task_environment()->FastForwardBy(base::Milliseconds(2000));
  EXPECT_TRUE(context_ptr->IsFullscreen());
  EXPECT_EQ(context_ptr->exit_fullscreen_count(), 0);
  EXPECT_EQ(context_ptr->force_bubble_update_count(), 0);
}

TEST_F(ExclusiveAccessManagerAndroidTest,
       HasExclusiveAccess_FalseWhenTabFullscreenNotEnteredInContext) {
  auto fake_context = std::make_unique<FakeExclusiveAccessContextAndroid>(
      profile(), web_contents());
  FakeExclusiveAccessContextAndroid* context_ptr = fake_context.get();
  // Simulate a cross-display requestFullscreen() refused by Android: Java skips
  // enterPersistentFullscreenMode(), so context->IsFullscreen() stays false
  // while native FullscreenController commits tab_fullscreen_ = true.
  context_ptr->set_ignore_enter_fullscreen(true);
  ExclusiveAccessManagerAndroid manager(std::move(fake_context));

  FullscreenController* fullscreen_controller =
      manager.exclusive_access_manager_for_testing().fullscreen_controller();

  // sets tab_fullscreen_ = true.
  fullscreen_controller->EnterFullscreenModeForTab(main_rfh(),
                                                   FullscreenTabParams{});
  ASSERT_TRUE(fullscreen_controller->IsTabFullscreen());
  ASSERT_FALSE(context_ptr->IsFullscreen());

  EXPECT_FALSE(manager.HasExclusiveAccess(/*env=*/nullptr));

  // Because context->IsFullscreen() is false, PreHandleEscapeKeyEvent() must
  // not forward the press, swallow Escape, or start the hold timer, and
  // HasExclusiveAccess() must remain false so Java does not enable the
  // back-press handler and swallow back gestures.
  EXPECT_FALSE(manager.PreHandleEscapeKeyEvent(
      /*env=*/nullptr, /*is_key_down=*/true, /*meta_state=*/AMETA_NONE));
  EXPECT_FALSE(manager.exclusive_access_manager_for_testing()
                   .esc_key_hold_timer_for_test()
                   .IsRunning());
  EXPECT_TRUE(fullscreen_controller->IsTabFullscreen());
  EXPECT_FALSE(context_ptr->IsFullscreen());
  EXPECT_FALSE(manager.HasExclusiveAccess(/*env=*/nullptr));
}

TEST_F(ExclusiveAccessManagerAndroidTest,
       HasExclusiveAccess_TrueWhenTabFullscreenActiveInContext) {
  auto fake_context = std::make_unique<FakeExclusiveAccessContextAndroid>(
      profile(), web_contents());
  FakeExclusiveAccessContextAndroid* context_ptr = fake_context.get();
  ExclusiveAccessManagerAndroid manager(std::move(fake_context));

  FullscreenController* fullscreen_controller =
      manager.exclusive_access_manager_for_testing().fullscreen_controller();
  fullscreen_controller->EnterFullscreenModeForTab(main_rfh(),
                                                   FullscreenTabParams{});
  ASSERT_TRUE(fullscreen_controller->IsTabFullscreen());
  ASSERT_TRUE(context_ptr->IsFullscreen());
  EXPECT_TRUE(manager.HasExclusiveAccess(/*env=*/nullptr));

  manager.ExitExclusiveAccess(/*env=*/nullptr);
  EXPECT_FALSE(fullscreen_controller->IsTabFullscreen());
  EXPECT_FALSE(context_ptr->IsFullscreen());
  EXPECT_FALSE(manager.HasExclusiveAccess(/*env=*/nullptr));
}

TEST_F(ExclusiveAccessManagerAndroidTest,
       HasExclusiveAccess_TrueAfterExitingNestedTabFullscreen) {
  auto fake_context = std::make_unique<FakeExclusiveAccessContextAndroid>(
      profile(), web_contents());
  FakeExclusiveAccessContextAndroid* context_ptr = fake_context.get();
  ExclusiveAccessManagerAndroid manager(std::move(fake_context));

  FullscreenController* fullscreen_controller =
      manager.exclusive_access_manager_for_testing().fullscreen_controller();

  // 1. Enter browser immersive mode, then nested tab fullscreen.
  manager.ToggleBrowserFullscreenMode(/*env=*/nullptr,
                                      /*user_initiated=*/true);
  fullscreen_controller->EnterFullscreenModeForTab(main_rfh(),
                                                   FullscreenTabParams{});
  ASSERT_TRUE(context_ptr->IsFullscreen());
  ASSERT_TRUE(fullscreen_controller->IsTabFullscreen());
  ASSERT_TRUE(fullscreen_controller->IsFullscreenForBrowser());
  EXPECT_TRUE(manager.HasExclusiveAccess(/*env=*/nullptr));

  // 2. First exit pops tab fullscreen only; browser immersive mode stays on.
  manager.ExitExclusiveAccess(/*env=*/nullptr);
  EXPECT_FALSE(fullscreen_controller->IsTabFullscreen());
  EXPECT_TRUE(fullscreen_controller->IsFullscreenForBrowser());
  EXPECT_TRUE(manager.HasExclusiveAccess(/*env=*/nullptr));

  // 3. Second exit leaves browser immersive mode.
  manager.ExitExclusiveAccess(/*env=*/nullptr);
  EXPECT_FALSE(fullscreen_controller->IsFullscreenForBrowser());
  EXPECT_FALSE(context_ptr->IsFullscreen());
  EXPECT_FALSE(manager.HasExclusiveAccess(/*env=*/nullptr));
}

TEST_F(ExclusiveAccessManagerAndroidTest,
       PreHandleEscapeKeyEvent_IdleSkippedAndFullscreenWithinTabConsumed) {
  std::unique_ptr<ExclusiveAccessManagerAndroid> manager = CreateManager();

  EXPECT_FALSE(SendEscape(*manager, /*is_key_down=*/true));
  EXPECT_FALSE(manager->exclusive_access_manager_for_testing()
                   .esc_key_hold_timer_for_test()
                   .IsRunning());

  FullscreenWithinTabHelper::CreateForWebContents(web_contents());
  FullscreenWithinTabHelper::FromWebContents(web_contents())
      ->SetIsFullscreenWithinTab(true);
  ASSERT_FALSE(manager->HasExclusiveAccess(/*env=*/nullptr));
  EXPECT_TRUE(SendEscape(*manager, /*is_key_down=*/true));
}

TEST_F(ExclusiveAccessManagerAndroidTest,
       PreHandleEscapeKeyEvent_PairedKeyUpCancelsHoldTimer) {
  std::unique_ptr<ExclusiveAccessManagerAndroid> manager = CreateManager();
  ExclusiveAccessManager& eam = manager->exclusive_access_manager_for_testing();

  // Key-up still cancels the hold timer if fullscreen exited mid-hold.
  manager->ToggleBrowserFullscreenMode(/*env=*/nullptr,
                                       /*user_initiated=*/true);
  EXPECT_FALSE(SendEscape(*manager, /*is_key_down=*/true));
  ASSERT_TRUE(eam.esc_key_hold_timer_for_test().IsRunning());
  manager->ExitExclusiveAccess(/*env=*/nullptr);
  ASSERT_FALSE(manager->HasExclusiveAccess(/*env=*/nullptr));
  EXPECT_FALSE(SendEscape(*manager, /*is_key_down=*/false));
  EXPECT_FALSE(eam.esc_key_hold_timer_for_test().IsRunning());

  // Key-up also cancels a hold timer started via PreHandleKeyboardEvent.
  manager->ToggleBrowserFullscreenMode(/*env=*/nullptr,
                                       /*user_initiated=*/true);
  EXPECT_FALSE(SendNativeEscapeDown(*manager));
  ASSERT_TRUE(eam.esc_key_hold_timer_for_test().IsRunning());
  EXPECT_FALSE(SendEscape(*manager, /*is_key_down=*/false));
  EXPECT_FALSE(eam.esc_key_hold_timer_for_test().IsRunning());
}

TEST_F(ExclusiveAccessManagerAndroidTest,
       PreHandleEscapeKeyEvent_TabFullscreenIgnoresUnpairedKeyUpAndExits) {
  std::unique_ptr<ExclusiveAccessManagerAndroid> manager = CreateManager();
  ExclusiveAccessManager& eam = manager->exclusive_access_manager_for_testing();
  auto* fc = eam.fullscreen_controller();

  fc->EnterFullscreenModeForTab(main_rfh());
  ASSERT_TRUE(manager->HasExclusiveAccess(/*env=*/nullptr));

  // Unpaired key-up (e.g. after a Dialog consumes ACTION_DOWN) must not exit.
  EXPECT_FALSE(SendEscape(*manager, /*is_key_down=*/false));
  EXPECT_TRUE(fc->IsTabFullscreen());

  // Paired key-down exits tab fullscreen and key-up stops the hold timer.
  EXPECT_TRUE(SendEscape(*manager, /*is_key_down=*/true));
  EXPECT_FALSE(fc->IsTabFullscreen());
  EXPECT_FALSE(manager->HasExclusiveAccess(/*env=*/nullptr));
  ASSERT_TRUE(eam.esc_key_hold_timer_for_test().IsRunning());
  EXPECT_FALSE(SendEscape(*manager, /*is_key_down=*/false));
  EXPECT_FALSE(eam.esc_key_hold_timer_for_test().IsRunning());
}

TEST_F(ExclusiveAccessManagerAndroidTest,
       PreHandleEscapeKeyEvent_ModifiedKeyDownDoesNotArmUnpairedKeyUp) {
  std::unique_ptr<ExclusiveAccessManagerAndroid> manager = CreateManager();
  auto* fc =
      manager->exclusive_access_manager_for_testing().fullscreen_controller();

  // Modified Esc (e.g. Shift+Esc opening Task Manager) via either entry point
  // must not arm key-up handling when ACTION_UP goes to another window.
  manager->ToggleBrowserFullscreenMode(/*env=*/nullptr,
                                       /*user_initiated=*/true);
  EXPECT_FALSE(SendEscape(*manager, /*is_key_down=*/true, AMETA_SHIFT_ON));
  EXPECT_FALSE(SendNativeEscapeDown(*manager, blink::WebInputEvent::kShiftKey));

  fc->EnterFullscreenModeForTab(main_rfh());
  ASSERT_TRUE(fc->IsTabFullscreen());
  EXPECT_FALSE(SendEscape(*manager, /*is_key_down=*/false));
  EXPECT_TRUE(fc->IsTabFullscreen());
}

}  // namespace
