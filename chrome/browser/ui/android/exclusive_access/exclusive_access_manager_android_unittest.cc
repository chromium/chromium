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
#include "chrome/browser/ui/ui_features.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "testing/gtest/include/gtest/gtest.h"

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

  // Pressing Esc hits ExitFullscreenModeForTab(), which returns early because
  // context->IsFullscreen() is false, leaving tab_fullscreen_ = true while
  // still reporting the key as handled. HasExclusiveAccess() must remain false
  // so Java does not enable the back-press handler and swallow back gestures.
  EXPECT_TRUE(manager.PreHandleEscapeKeyEvent(
      /*env=*/nullptr, /*is_key_down=*/true, /*meta_state=*/AMETA_NONE));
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

}  // namespace
