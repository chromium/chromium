// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/offscreen_rendering/android/offscreen_rendering_manager_android.h"

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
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

  auto offscreen_window = ui::WindowAndroid::CreateForTesting();
  OffscreenRenderingManagerAndroid manager(offscreen_window->get(), 800, 600);
  scoped_refptr<cc::slim::Layer> original_parent =
      web_contents()->GetNativeView()->GetLayer()->parent();

  // 2. Start offscreen rendering -> Viz throttles BeginFrame to ~200ms cadence.
  manager.StartOffscreenRendering(/*env=*/nullptr, web_contents(), 800, 600);
  base::ScopedClosureRunner restore_layer(base::BindOnce(
      [](OffscreenRenderingManagerAndroid* mgr, content::WebContents* contents,
         scoped_refptr<cc::slim::Layer> parent) {
        mgr->StopOffscreenRendering(/*env=*/nullptr, contents);
        if (parent) {
          parent->AddChild(contents->GetNativeView()->GetLayer());
        }
      },
      &manager, web_contents(), original_parent));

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

  // 4. Stopping offscreen rendering and restoring the layer to the foreground
  // compositor immediately restores unthrottled VSync rate.
  restore_layer.RunAndReset();
  EXPECT_LT(
      content::EvalJs(web_contents(), kWaitForUnthrottledFrameIntervalScript)
          .ExtractDouble(),
      80.0);
}

}  // namespace offscreen_rendering
