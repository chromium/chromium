// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/screen_orientation/screen_orientation_provider.h"

#include <optional>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "content/public/browser/screen_orientation_delegate.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/test/test_render_view_host.h"
#include "content/test/test_web_contents.h"
#include "third_party/blink/public/mojom/frame/fullscreen.mojom.h"

namespace content {

using device::mojom::ScreenOrientationLockResult;

namespace {

class FakeScreenOrientationDelegate : public ScreenOrientationDelegate {
 public:
  FakeScreenOrientationDelegate(bool supported, bool full_screen_required)
      : supported_(supported), full_screen_required_(full_screen_required) {
    ScreenOrientationProvider::SetDelegate(this);
  }

  FakeScreenOrientationDelegate(const FakeScreenOrientationDelegate&) = delete;
  FakeScreenOrientationDelegate& operator=(
      const FakeScreenOrientationDelegate&) = delete;

  ~FakeScreenOrientationDelegate() override {
    ScreenOrientationProvider::SetDelegate(nullptr);
  }

  bool FullScreenRequired(WebContents* web_contents) override {
    return full_screen_required_;
  }

  bool ScreenOrientationProviderSupported(WebContents* web_contents) override {
    return supported_;
  }

  bool Lock(
      WebContents* web_contents,
      device::mojom::ScreenOrientationLockType lock_orientation) override {
    lock_count_++;
    return lock_succeeds_;
  }

  void Unlock(WebContents* web_contents) override { unlock_count_++; }

  void set_lock_succeeds(bool lock_succeeds) { lock_succeeds_ = lock_succeeds; }

  int lock_count() const { return lock_count_; }
  int unlock_count() const { return unlock_count_; }

 private:
  bool supported_ = true;
  bool full_screen_required_ = false;
  bool lock_succeeds_ = true;

  int lock_count_ = 0;
  int unlock_count_ = 0;
};

class FakeWebContentsDelegate : public WebContentsDelegate {
 public:
  FakeWebContentsDelegate() = default;

  FakeWebContentsDelegate(const FakeWebContentsDelegate&) = delete;
  FakeWebContentsDelegate& operator=(const FakeWebContentsDelegate&) = delete;

  ~FakeWebContentsDelegate() override = default;

  void EnterFullscreenModeForTab(
      RenderFrameHost* requesting_frame,
      const blink::mojom::FullscreenOptions& options) override {
    fullscreened_contents_ = WebContents::FromRenderFrameHost(requesting_frame);
  }

  void ExitFullscreenModeForTab(WebContents* web_contents) override {
    fullscreened_contents_ = nullptr;
  }

  bool IsFullscreenForTabOrPending(const WebContents* web_contents) override {
    return fullscreened_contents_ && web_contents == fullscreened_contents_;
  }

  // Used for forcing a specific |blink::mojom::DisplayMode| during a test.
  blink::mojom::DisplayMode GetDisplayMode(
      const WebContents* web_contents) override {
    return display_mode_;
  }

  void SetDisplayMode(blink::mojom::DisplayMode display_mode) {
    display_mode_ = display_mode;
  }

 private:
  raw_ptr<WebContents, DanglingUntriaged> fullscreened_contents_ = nullptr;

 private:
  blink::mojom::DisplayMode display_mode_ = blink::mojom::DisplayMode::kBrowser;
};

void LockResultCallback(std::optional<ScreenOrientationLockResult>* out_result,
                        ScreenOrientationLockResult result) {
  *out_result = result;
}

}  // namespace

class ScreenOrientationProviderTest : public RenderViewHostImplTestHarness {
 public:
  ScreenOrientationProviderTest() = default;

  void SetUp() override {
    content::RenderViewHostImplTestHarness::SetUp();

    contents()->SetDelegate(&wc_delegate_);
  }

  // Helpers for testing ScreenOrientationProvider methods.
  void CallLockAndGetResult(
      device::mojom::ScreenOrientationLockType orientation,
      std::optional<ScreenOrientationLockResult>* out_result) {
    contents()
        ->GetScreenOrientationProviderForTesting()
        ->SetCurrentTargetFrameForTesting(main_test_rfh());
    contents()->GetScreenOrientationProviderForTesting()->LockOrientation(
        orientation, base::BindOnce(&LockResultCallback, out_result));

    base::RunLoop().RunUntilIdle();
  }

  void CallUnlock() {
    contents()->GetScreenOrientationProviderForTesting()->UnlockOrientation();
  }

 private:
  FakeWebContentsDelegate wc_delegate_;
};

// Lock operation is not available.
TEST_F(ScreenOrientationProviderTest, DelegateNotAvailableLockOnce) {
  // No ScreenOrientationDelegate.
  std::optional<ScreenOrientationLockResult> result_1;
  CallLockAndGetResult(
      device::mojom::ScreenOrientationLockType::LANDSCAPE_SECONDARY, &result_1);
  EXPECT_EQ(ScreenOrientationLockResult::
                SCREEN_ORIENTATION_LOCK_RESULT_ERROR_NOT_AVAILABLE,
            *result_1);

  // ScreenOrientationDelegate not supported.
  FakeScreenOrientationDelegate delegate(false, false);
  std::optional<ScreenOrientationLockResult> result_2;
  CallLockAndGetResult(
      device::mojom::ScreenOrientationLockType::LANDSCAPE_SECONDARY, &result_2);
  EXPECT_EQ(ScreenOrientationLockResult::
                SCREEN_ORIENTATION_LOCK_RESULT_ERROR_NOT_AVAILABLE,
            *result_2);
}

// Full screen is not required by delegate, normally lock once.
TEST_F(ScreenOrientationProviderTest, DelegateLockOnce) {
  // ScreenOrientationDelegate does not require full screen.
  FakeScreenOrientationDelegate delegate(true, false);

  // Navigate to a site.
  const GURL url("http://www.google.com");
  controller().LoadURL(url, Referrer(), ui::PAGE_TRANSITION_TYPED,
                       std::string());

  std::optional<ScreenOrientationLockResult> result_1;
  CallLockAndGetResult(
      device::mojom::ScreenOrientationLockType::LANDSCAPE_SECONDARY, &result_1);
  // Lock request is pending.
  EXPECT_FALSE(result_1.has_value());
  // Delegate did apply lock once.
  EXPECT_EQ(1, delegate.lock_count());
}

// Full screen is required by delegate.
TEST_F(ScreenOrientationProviderTest, DelegateRequireFullScreenLockOnce) {
  // ScreenOrientationDelegate requires full screen.
  FakeScreenOrientationDelegate delegate(true, true);

  // Navigate to a site.
  const GURL url("http://www.google.com");
  controller().LoadURL(url, Referrer(), ui::PAGE_TRANSITION_TYPED,
                       std::string());

  // Current web contents is not in full screen.
  ASSERT_FALSE(contents()->IsFullscreen());
  std::optional<ScreenOrientationLockResult> result_1;
  CallLockAndGetResult(
      device::mojom::ScreenOrientationLockType::LANDSCAPE_SECONDARY, &result_1);
  EXPECT_EQ(ScreenOrientationLockResult::
                SCREEN_ORIENTATION_LOCK_RESULT_ERROR_FULLSCREEN_REQUIRED,
            *result_1);
  // Delegate did not apply any lock.
  EXPECT_EQ(0, delegate.lock_count());

  // Simulates entering full screen.
  contents()->DidChangeScreenOrientation();
  main_test_rfh()->EnterFullscreen(blink::mojom::FullscreenOptions::New(),
                                   base::DoNothing());
  ASSERT_TRUE(contents()->IsFullscreen());

  std::optional<ScreenOrientationLockResult> result_2;
  CallLockAndGetResult(
      device::mojom::ScreenOrientationLockType::LANDSCAPE_SECONDARY, &result_2);
  // Lock request is pending.
  EXPECT_FALSE(result_2.has_value());
  // Delegate did apply lock once.
  EXPECT_EQ(1, delegate.lock_count());
}

// Lock once, then unlock once, the pending lock request will be cancelled.
TEST_F(ScreenOrientationProviderTest, DelegateLockThenUnlock) {
  FakeScreenOrientationDelegate delegate(true, false);

  // Navigate to a site.
  const GURL url("http://www.google.com");
  controller().LoadURL(url, Referrer(), ui::PAGE_TRANSITION_TYPED,
                       std::string());

  std::optional<ScreenOrientationLockResult> result_1;
  CallLockAndGetResult(
      device::mojom::ScreenOrientationLockType::LANDSCAPE_SECONDARY, &result_1);
  // The lock request will be pending.
  EXPECT_FALSE(result_1.has_value());
  // Delegate did apply lock once.
  EXPECT_EQ(1, delegate.lock_count());
  EXPECT_EQ(0, delegate.unlock_count());

  CallUnlock();
  // The pending lock request is cancelled.
  EXPECT_EQ(ScreenOrientationLockResult::
                SCREEN_ORIENTATION_LOCK_RESULT_ERROR_CANCELED,
            result_1);
  // Delegate did apply unlock once.
  EXPECT_EQ(1, delegate.unlock_count());
}

// Lock twice, the first lock request will be cancelled by the second one.
TEST_F(ScreenOrientationProviderTest, DelegateLockThenLock) {
  FakeScreenOrientationDelegate delegate(true, false);

  // Navigate to a site.
  const GURL url("http://www.google.com");
  controller().LoadURL(url, Referrer(), ui::PAGE_TRANSITION_TYPED,
                       std::string());

  std::optional<ScreenOrientationLockResult> result_1;
  CallLockAndGetResult(
      device::mojom::ScreenOrientationLockType::LANDSCAPE_SECONDARY, &result_1);
  // The lock request will be pending.
  EXPECT_FALSE(result_1.has_value());
  // Delegate did apply lock once.
  EXPECT_EQ(1, delegate.lock_count());
  EXPECT_EQ(0, delegate.unlock_count());

  std::optional<ScreenOrientationLockResult> result_2;
  CallLockAndGetResult(
      device::mojom::ScreenOrientationLockType::LANDSCAPE_SECONDARY, &result_2);
  // The pending lock request is cancelled.
  EXPECT_EQ(ScreenOrientationLockResult::
                SCREEN_ORIENTATION_LOCK_RESULT_ERROR_CANCELED,
            result_1);
  // The second one became pending.
  EXPECT_FALSE(result_2.has_value());
  // Delegate did apply lock once more.
  EXPECT_EQ(2, delegate.lock_count());
  EXPECT_EQ(0, delegate.unlock_count());
}

// Unlock won't be applied if no lock has been applied previously.
TEST_F(ScreenOrientationProviderTest, NoUnlockWithoutLock) {
  FakeScreenOrientationDelegate delegate(true, false);

  // Navigate to a site.
  const GURL url("http://www.google.com");
  controller().LoadURL(url, Referrer(), ui::PAGE_TRANSITION_TYPED,
                       std::string());

  CallUnlock();
  // Delegate did not apply any unlock.
  EXPECT_EQ(0, delegate.unlock_count());
}

// If lock already applied once in full screen, then unlock should be triggered
// once automatically when exiting full screen, and previous pending lock
// request will be cancelled.
TEST_F(ScreenOrientationProviderTest, UnlockWhenExitingFullScreen) {
  // ScreenOrientationDelegate requires full screen.
  FakeScreenOrientationDelegate delegate(true, true);

  // Navigate to a site.
  const GURL url("http://www.google.com");
  controller().LoadURL(url, Referrer(), ui::PAGE_TRANSITION_TYPED,
                       std::string());

  // Simulates entering full screen.
  contents()->DidChangeScreenOrientation();
  main_test_rfh()->EnterFullscreen(blink::mojom::FullscreenOptions::New(),
                                   base::DoNothing());
  ASSERT_TRUE(contents()->IsFullscreen());

  std::optional<ScreenOrientationLockResult> result;
  CallLockAndGetResult(
      device::mojom::ScreenOrientationLockType::LANDSCAPE_SECONDARY, &result);
  // The lock request will be pending.
  EXPECT_FALSE(result.has_value());
  // Delegate did apply lock once.
  EXPECT_EQ(1, delegate.lock_count());
  EXPECT_EQ(0, delegate.unlock_count());

  // Simulates exiting full screen.
  main_test_rfh()->ExitFullscreen();
  ASSERT_FALSE(contents()->IsFullscreen());
  // The pending lock request is cancelled.
  EXPECT_EQ(ScreenOrientationLockResult::
                SCREEN_ORIENTATION_LOCK_RESULT_ERROR_CANCELED,
            result);
  // Delegate did apply unlock once.
  EXPECT_EQ(1, delegate.unlock_count());
}

// If lock already applied once, then unlock should be triggered once
// automatically when navigating to other web page, and previous pending lock
// request will be cancelled.
TEST_F(ScreenOrientationProviderTest, UnlockWhenNavigation) {
  FakeScreenOrientationDelegate delegate(true, false);

  // Navigate to a site.
  const GURL url("http://www.google.com");
  controller().LoadURL(url, Referrer(), ui::PAGE_TRANSITION_TYPED,
                       std::string());

  std::optional<ScreenOrientationLockResult> result;
  CallLockAndGetResult(
      device::mojom::ScreenOrientationLockType::LANDSCAPE_SECONDARY, &result);
  // The lock request will be pending.
  EXPECT_FALSE(result.has_value());
  // Delegate did apply lock once.
  EXPECT_EQ(1, delegate.lock_count());
  EXPECT_EQ(0, delegate.unlock_count());

  // Navigate to another site.
  const GURL another_url("http://www.google.com/abc.html");
  contents()->NavigateAndCommit(another_url);
  // The pending lock request is cancelled.
  EXPECT_EQ(ScreenOrientationLockResult::
                SCREEN_ORIENTATION_LOCK_RESULT_ERROR_CANCELED,
            result);
  // Delegate did apply unlock once.
  EXPECT_EQ(1, delegate.unlock_count());
}

TEST_F(ScreenOrientationProviderTest,
       DelegateRequireDisplayModeFullScreenLockOnce) {
  // ScreenOrientationDelegate requires full screen.
  FakeScreenOrientationDelegate delegate(true, true);
  std::unique_ptr<FakeWebContentsDelegate> wc_delegate(
      new FakeWebContentsDelegate());
  contents()->SetDelegate(wc_delegate.get());

  // Navigate to a site.
  const GURL url("http://www.google.com");
  controller().LoadURL(url, Referrer(), ui::PAGE_TRANSITION_TYPED,
                       std::string());

  // Current web contents is not in full screen.
  ASSERT_FALSE(contents()->IsFullscreen());
  EXPECT_EQ(blink::mojom::DisplayMode::kBrowser, contents()->GetDisplayMode());

  std::optional<ScreenOrientationLockResult> result_1;
  CallLockAndGetResult(
      device::mojom::ScreenOrientationLockType::LANDSCAPE_SECONDARY, &result_1);
  EXPECT_EQ(ScreenOrientationLockResult::
                SCREEN_ORIENTATION_LOCK_RESULT_ERROR_FULLSCREEN_REQUIRED,
            *result_1);
  // Delegate did not apply any lock.
  EXPECT_EQ(0, delegate.lock_count());

  // Simulates DisplayMode updating to full screen.
  wc_delegate->SetDisplayMode(blink::mojom::DisplayMode::kFullscreen);

  std::optional<ScreenOrientationLockResult> result_2;
  CallLockAndGetResult(
      device::mojom::ScreenOrientationLockType::LANDSCAPE_SECONDARY, &result_2);

  // Lock request is pending.
  EXPECT_FALSE(result_2.has_value());
  // Delegate did apply lock once.
  EXPECT_EQ(1, delegate.lock_count());

  EXPECT_EQ(blink::mojom::DisplayMode::kFullscreen,
            contents()->GetDisplayMode());
  ASSERT_FALSE(contents()->IsFullscreen());
}

TEST_F(ScreenOrientationProviderTest, ProviderReportsSupported) {
  FakeScreenOrientationDelegate delegate(/*supported=*/true,
                                         /*full_screen_required=*/false);
  std::unique_ptr<FakeWebContentsDelegate> wc_delegate(
      new FakeWebContentsDelegate());
  contents()->SetDelegate(wc_delegate.get());
  EXPECT_TRUE(contents()
                  ->GetScreenOrientationProviderForTesting()
                  ->IsOrientationLockSupported());
}

TEST_F(ScreenOrientationProviderTest, ProviderReportsNotSupported) {
  FakeScreenOrientationDelegate delegate(/*supported=*/false,
                                         /*full_screen_required=*/false);
  std::unique_ptr<FakeWebContentsDelegate> wc_delegate(
      new FakeWebContentsDelegate());
  contents()->SetDelegate(wc_delegate.get());
  EXPECT_FALSE(contents()
                   ->GetScreenOrientationProviderForTesting()
                   ->IsOrientationLockSupported());
}

// DevTools emulation enables orientation lock without a platform delegate.
TEST_F(ScreenOrientationProviderTest, DevToolsEmulationEnablesLock) {
  // Ensure no ScreenOrientationDelegate is set -- lock would normally fail.
  ScreenOrientationProvider::SetDelegate(nullptr);
  auto* provider = contents()->GetScreenOrientationProviderForTesting();
  ASSERT_FALSE(provider->IsOrientationLockSupported());

  // Enable DevTools emulation.
  provider->SetDevToolsEmulationEnabled(true);
  EXPECT_TRUE(provider->IsOrientationLockSupported());

  // Lock should succeed immediately.
  std::optional<ScreenOrientationLockResult> result;
  CallLockAndGetResult(
      device::mojom::ScreenOrientationLockType::PORTRAIT_PRIMARY, &result);
  EXPECT_EQ(ScreenOrientationLockResult::SCREEN_ORIENTATION_LOCK_RESULT_SUCCESS,
            *result);

  // Disable emulation.
  provider->SetDevToolsEmulationEnabled(false);
  EXPECT_FALSE(provider->IsOrientationLockSupported());
}

// DevTools emulation lock fires the callback.
TEST_F(ScreenOrientationProviderTest, DevToolsEmulationCallbackOnLock) {
  ScreenOrientationProvider::SetDelegate(nullptr);
  auto* provider = contents()->GetScreenOrientationProviderForTesting();
  provider->SetDevToolsEmulationEnabled(true);

  bool callback_locked = false;
  std::optional<device::mojom::ScreenOrientationLockType> callback_orientation;

  provider->SetOrientationLockChangedCallback(base::BindRepeating(
      [](bool* out_locked,
         std::optional<device::mojom::ScreenOrientationLockType>*
             out_orientation,
         bool locked,
         std::optional<device::mojom::ScreenOrientationLockType> orientation) {
        *out_locked = locked;
        *out_orientation = orientation;
      },
      &callback_locked, &callback_orientation));

  // Lock should trigger callback with locked=true.
  std::optional<ScreenOrientationLockResult> result;
  CallLockAndGetResult(
      device::mojom::ScreenOrientationLockType::LANDSCAPE_PRIMARY, &result);
  EXPECT_EQ(ScreenOrientationLockResult::SCREEN_ORIENTATION_LOCK_RESULT_SUCCESS,
            *result);
  EXPECT_TRUE(callback_locked);
  EXPECT_EQ(device::mojom::ScreenOrientationLockType::LANDSCAPE_PRIMARY,
            callback_orientation);

  // Unlock should trigger callback with locked=false.
  CallUnlock();
  EXPECT_FALSE(callback_locked);
  EXPECT_FALSE(callback_orientation.has_value());
}

// Disabling DevTools emulation auto-unlocks and fires callback.
TEST_F(ScreenOrientationProviderTest, DevToolsEmulationDisableUnlocks) {
  ScreenOrientationProvider::SetDelegate(nullptr);
  auto* provider = contents()->GetScreenOrientationProviderForTesting();
  provider->SetDevToolsEmulationEnabled(true);

  bool callback_locked = true;
  provider->SetOrientationLockChangedCallback(base::BindRepeating(
      [](bool* out_locked, bool locked,
         std::optional<device::mojom::ScreenOrientationLockType>) {
        *out_locked = locked;
      },
      &callback_locked));

  // Lock orientation.
  std::optional<ScreenOrientationLockResult> result;
  CallLockAndGetResult(
      device::mojom::ScreenOrientationLockType::PORTRAIT_PRIMARY, &result);
  EXPECT_EQ(ScreenOrientationLockResult::SCREEN_ORIENTATION_LOCK_RESULT_SUCCESS,
            *result);
  EXPECT_TRUE(callback_locked);

  // Disabling emulation should auto-unlock and fire callback.
  provider->SetDevToolsEmulationEnabled(false);
  EXPECT_FALSE(callback_locked);
}

// DevTools emulation still falls back to delegate when delegate exists.
TEST_F(ScreenOrientationProviderTest, DevToolsEmulationWithDelegate) {
  FakeScreenOrientationDelegate delegate(/*supported=*/true,
                                         /*full_screen_required=*/false);
  auto* provider = contents()->GetScreenOrientationProviderForTesting();

  // Even without emulation, lock is supported via delegate.
  EXPECT_TRUE(provider->IsOrientationLockSupported());

  // With emulation enabled, lock still works (emulation path takes priority).
  provider->SetDevToolsEmulationEnabled(true);
  EXPECT_TRUE(provider->IsOrientationLockSupported());

  // Navigate to a site.
  const GURL url("http://www.google.com");
  controller().LoadURL(url, Referrer(), ui::PAGE_TRANSITION_TYPED,
                       std::string());

  std::optional<ScreenOrientationLockResult> result;
  CallLockAndGetResult(
      device::mojom::ScreenOrientationLockType::LANDSCAPE_PRIMARY, &result);
  // Emulation path succeeds immediately (doesn't go through delegate).
  EXPECT_EQ(ScreenOrientationLockResult::SCREEN_ORIENTATION_LOCK_RESULT_SUCCESS,
            *result);
  // Delegate was NOT called since emulation path handles it.
  EXPECT_EQ(0, delegate.lock_count());
}

// When delegate->Lock() returns false, the lock request fails immediately with
// ERROR_NOT_AVAILABLE without leaving a pending lock or marking lock_applied_.
TEST_F(ScreenOrientationProviderTest, DelegateLockReturnsFalse) {
  FakeScreenOrientationDelegate delegate(/*supported=*/true,
                                         /*full_screen_required=*/false);
  delegate.set_lock_succeeds(false);

  const GURL url("http://www.google.com");
  controller().LoadURL(url, Referrer(), ui::PAGE_TRANSITION_TYPED,
                       std::string());

  std::optional<ScreenOrientationLockResult> result;
  CallLockAndGetResult(
      device::mojom::ScreenOrientationLockType::LANDSCAPE_PRIMARY, &result);
  EXPECT_EQ(ScreenOrientationLockResult::
                SCREEN_ORIENTATION_LOCK_RESULT_ERROR_NOT_AVAILABLE,
            result);
  EXPECT_EQ(1, delegate.lock_count());

  // Because the lock was not applied, UnlockOrientation() should be a no-op.
  CallUnlock();
  EXPECT_EQ(0, delegate.unlock_count());
}

}  // namespace content
