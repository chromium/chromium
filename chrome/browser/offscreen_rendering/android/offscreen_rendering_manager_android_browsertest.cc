// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/offscreen_rendering/android/offscreen_rendering_manager_android.h"

#include <memory>
#include <utility>

#include "base/memory/scoped_refptr.h"
#include "base/test/scoped_feature_list.h"
#include "cc/slim/layer.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/platform_browser_test.h"
#include "components/actor/core/actor_features.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/dns/mock_host_resolver.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/android/view_android.h"
#include "ui/android/window_android.h"
#include "ui/gfx/geometry/size.h"

namespace offscreen_rendering {

namespace {

// Waits until Viz throttling takes effect across Mojo and verifies 5
// consecutive `requestAnimationFrame` intervals are all >= 150ms.
constexpr char kMeasureMinFrameIntervalScript[] = R"(
  new Promise(resolve => {
    const intervals = [];
    let prev = null;
    let frames = 0;
    function step(ts) {
      if (prev !== null) {
        intervals.push(ts - prev);
        if (intervals.length > 5) {
          intervals.shift();
        }
        if (intervals.length === 5 && Math.min(...intervals) >= 150) {
          resolve(Math.min(...intervals));
          return;
        }
      }
      prev = ts;
      frames++;
      if (frames >= 30) {
        resolve(intervals.length ? Math.min(...intervals) : 0);
        return;
      }
      requestAnimationFrame(step);
    }
    requestAnimationFrame(step);
  })
)";

// Waits until an unthrottled `< 80ms` frame interval is observed (leaving wide
// margin below the 200ms test throttle interval on loaded Android bots).
constexpr char kWaitForUnthrottledFrameIntervalScript[] = R"(
  new Promise(resolve => {
    let prev = null;
    let attempts = 0;
    function step(ts) {
      if (prev !== null) {
        const dt = ts - prev;
        if (dt > 0 && dt < 80) {
          resolve(dt);
          return;
        }
      }
      prev = ts;
      attempts++;
      if (attempts >= 60) {
        resolve(999);
        return;
      }
      requestAnimationFrame(step);
    }
    requestAnimationFrame(step);
  })
)";

}  // namespace

class OffscreenRenderingManagerAndroidBrowserTest : public PlatformBrowserTest {
 public:
  OffscreenRenderingManagerAndroidBrowserTest() {
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        actor::kActorThrottleOffscreenFrameRate,
        {{actor::kActorOffscreenFrameInterval.name, "200ms"}});
  }

  void SetUpOnMainThread() override {
    PlatformBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_test_server()->Start());
  }

 protected:
  content::WebContents* web_contents() {
    return chrome_test_utils::GetActiveTab(this)->GetContents();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Verifies end-to-end across `OffscreenRenderingManagerAndroid` -> Viz
// `FrameSinkManagerImpl` -> Blink renderer that starting offscreen rendering
// throttles real `requestAnimationFrame` delivery to the configured interval
// (200ms in this test), survives cross-origin navigation, and restores full
// VSync frame rate when offscreen rendering stops.
IN_PROC_BROWSER_TEST_F(OffscreenRenderingManagerAndroidBrowserTest,
                       ThrottlesAndRestoresRealRendererFrameRate) {
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(), embedded_test_server()->GetURL("a.com", "/title1.html")));

  // 1. Baseline: unthrottled tab renders at full VSync rate (< 80ms interval).
  EXPECT_LT(
      content::EvalJs(web_contents(), kWaitForUnthrottledFrameIntervalScript)
          .ExtractDouble(),
      80.0);

  scoped_refptr<cc::slim::Layer> original_parent =
      web_contents()->GetNativeView()->GetLayer()->parent();
  ui::WindowAndroid* original_window =
      web_contents()->GetTopLevelNativeWindow();

  // 2. Acquire offscreen rendering hold -> Viz throttles BeginFrame to ~200ms
  // cadence.
  ScopedOffscreenRenderingHold hold =
      AcquireOffscreenRenderingHold(web_contents(), gfx::Size(800, 600));
  ASSERT_TRUE(hold.IsActive());

  EXPECT_GE(content::EvalJs(web_contents(), kMeasureMinFrameIntervalScript)
                .ExtractDouble(),
            150.0);

  // 3. Cross-origin navigation swaps RenderFrameHost; new frame sink stays
  // throttled at ~200ms cadence.
  const content::GlobalRenderFrameHostId initial_rfh_id =
      web_contents()->GetPrimaryMainFrame()->GetGlobalId();
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(), embedded_test_server()->GetURL("b.com", "/title2.html")));
  ASSERT_NE(web_contents()->GetPrimaryMainFrame()->GetGlobalId(),
            initial_rfh_id);
  EXPECT_GE(content::EvalJs(web_contents(), kMeasureMinFrameIntervalScript)
                .ExtractDouble(),
            150.0);

  // 4. Releasing the hold restores the original window and layer parent and
  // immediately restores unthrottled VSync rate.
  hold.Release();
  EXPECT_EQ(web_contents()->GetTopLevelNativeWindow(), original_window);
  EXPECT_EQ(web_contents()->GetNativeView()->GetLayer()->parent(),
            original_parent);
  EXPECT_LT(
      content::EvalJs(web_contents(), kWaitForUnthrottledFrameIntervalScript)
          .ExtractDouble(),
      80.0);
}

IN_PROC_BROWSER_TEST_F(OffscreenRenderingManagerAndroidBrowserTest,
                       ScopedHoldLifecycleMoveAndLegacyShims) {
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(), embedded_test_server()->GetURL("a.com", "/title1.html")));
  ui::WindowAndroid* original_window =
      web_contents()->GetTopLevelNativeWindow();
  ASSERT_NE(original_window, nullptr);

  // Default-constructed and null-WebContents holds are inactive.
  ScopedOffscreenRenderingHold empty_hold;
  EXPECT_FALSE(empty_hold.IsActive());
  EXPECT_FALSE(static_cast<bool>(empty_hold));
  EXPECT_EQ(empty_hold.web_contents(), nullptr);
  empty_hold.Release();

  ScopedOffscreenRenderingHold null_hold =
      AcquireOffscreenRenderingHold(nullptr, gfx::Size(800, 600));
  EXPECT_FALSE(null_hold.IsActive());

  // Move construction and move assignment transfer ownership cleanly.
  {
    ScopedOffscreenRenderingHold hold1 =
        AcquireOffscreenRenderingHold(web_contents(), gfx::Size(800, 600));
    ASSERT_TRUE(hold1.IsActive());
    EXPECT_EQ(hold1.web_contents(), web_contents());
    EXPECT_NE(web_contents()->GetTopLevelNativeWindow(), original_window);
    EXPECT_EQ(web_contents()->GetNativeView()->GetPhysicalBackingSize(),
              gfx::Size(800, 600));

    ScopedOffscreenRenderingHold moved_constructed(std::move(hold1));
    EXPECT_FALSE(hold1.IsActive());  // NOLINT(bugprone-use-after-move)
    EXPECT_EQ(hold1.web_contents(),  // NOLINT(bugprone-use-after-move)
              nullptr);
    EXPECT_TRUE(moved_constructed.IsActive());
    EXPECT_EQ(moved_constructed.web_contents(), web_contents());

    ScopedOffscreenRenderingHold hold2 =
        AcquireOffscreenRenderingHold(web_contents(), gfx::Size(640, 480));
    ASSERT_TRUE(hold2.IsActive());
    EXPECT_EQ(web_contents()->GetNativeView()->GetPhysicalBackingSize(),
              gfx::Size(640, 480));

    hold2 = std::move(moved_constructed);
    EXPECT_FALSE(
        moved_constructed.IsActive());  // NOLINT(bugprone-use-after-move)
    EXPECT_EQ(
        moved_constructed.web_contents(),  // NOLINT(bugprone-use-after-move)
        nullptr);
    EXPECT_TRUE(hold2.IsActive());
    EXPECT_EQ(hold2.web_contents(), web_contents());
    EXPECT_EQ(web_contents()->GetNativeView()->GetPhysicalBackingSize(),
              gfx::Size(800, 600));
  }
  // Scope exit releases the final hold and restores the original window.
  EXPECT_EQ(web_contents()->GetTopLevelNativeWindow(), original_window);

  // Explicit Release() is idempotent and clears active state immediately.
  ScopedOffscreenRenderingHold hold3 =
      AcquireOffscreenRenderingHold(web_contents(), gfx::Size(800, 600));
  ASSERT_TRUE(hold3.IsActive());
  hold3.Release();
  EXPECT_FALSE(hold3.IsActive());
  EXPECT_EQ(hold3.web_contents(), nullptr);
  EXPECT_EQ(web_contents()->GetTopLevelNativeWindow(), original_window);
  hold3.Release();

  // Destroying a standalone WebContents auto-revokes its active hold.
  {
    std::unique_ptr<content::WebContents> standalone_contents =
        content::WebContents::Create(content::WebContents::CreateParams(
            web_contents()->GetBrowserContext()));
    ScopedOffscreenRenderingHold standalone_hold =
        AcquireOffscreenRenderingHold(standalone_contents.get(),
                                      gfx::Size(800, 600));
    ASSERT_TRUE(standalone_hold.IsActive());
    EXPECT_EQ(standalone_hold.web_contents(), standalone_contents.get());

    standalone_contents.reset();
    EXPECT_FALSE(standalone_hold.IsActive());
    EXPECT_FALSE(static_cast<bool>(standalone_hold));
    EXPECT_EQ(standalone_hold.web_contents(), nullptr);
  }

  // Legacy shims are null-safe, idempotent, and release on Stop or WebContents
  // destruction.
  StartOffscreenRenderingForWebContents(nullptr);
  StopOffscreenRenderingForWebContents(nullptr);

  StartOffscreenRenderingForWebContents(web_contents());
  EXPECT_NE(web_contents()->GetTopLevelNativeWindow(), original_window);
  StartOffscreenRenderingForWebContents(web_contents());
  EXPECT_NE(web_contents()->GetTopLevelNativeWindow(), original_window);

  StopOffscreenRenderingForWebContents(web_contents());
  EXPECT_EQ(web_contents()->GetTopLevelNativeWindow(), original_window);
  StopOffscreenRenderingForWebContents(web_contents());

  std::unique_ptr<content::WebContents> legacy_standalone_contents =
      content::WebContents::Create(content::WebContents::CreateParams(
          web_contents()->GetBrowserContext()));
  StartOffscreenRenderingForWebContents(legacy_standalone_contents.get());
  EXPECT_NE(legacy_standalone_contents->GetTopLevelNativeWindow(), nullptr);
  legacy_standalone_contents.reset();
}

}  // namespace offscreen_rendering
