// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstdlib>

#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/with_feature_override.h"
#include "build/build_config.h"
#include "cc/base/features.h"
#include "components/input/cursor_manager.h"
#include "components/input/features.h"
#include "components/input/render_widget_host_input_event_router.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "components/viz/common/surfaces/surface_id.h"
#include "components/viz/common/surfaces/surface_info.h"
#include "components/viz/host/host_frame_sink_manager.h"
#include "content/browser/compositor/surface_utils.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/renderer_host/render_widget_host_impl.h"
#include "content/browser/renderer_host/render_widget_host_view_base.h"
#include "content/browser/renderer_host/unbounded_surface_host_impl.h"
#include "content/browser/renderer_host/unbounded_surface_window.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/common/input/synthetic_gesture_target.h"
#include "content/common/input/synthetic_pointer_driver.h"
#include "content/public/browser/host_zoom_map.h"
#include "content/public/browser/keyboard_event_processing_result.h"
#include "content/public/common/content_switches.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_browser_test.h"
#include "content/public/test/content_browser_test_content_browser_client.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/public/test/cursor_utils.h"
#include "content/public/test/hit_test_region_observer.h"
#include "content/public/test/no_renderer_crashes_assertion.h"
#include "content/public/test/popup_test_utils.h"
#include "content/public/test/scoped_web_ui_controller_factory_registration.h"
#include "content/public/test/web_ui_browsertest_util.h"
#include "content/shell/browser/shell.h"
#include "content/test/content_browser_test_utils_internal.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "services/viz/privileged/mojom/compositing/frame_sink_manager.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/input/synthetic_web_input_event_builders.h"
#include "third_party/blink/public/common/input/web_mouse_wheel_event.h"
#include "third_party/blink/public/common/page/page_zoom.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/cursor/cursor.h"
#include "ui/base/cursor/mojom/cursor_type.mojom-shared.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "url/gurl.h"

#if defined(USE_AURA)
#include "content/test/recording_cursor_client.h"
#include "ui/aura/client/cursor_client.h"
#include "ui/aura/test/test_window_delegate.h"
#include "ui/aura/window.h"
#include "ui/aura/window_delegate.h"
#include "ui/aura/window_event_dispatcher.h"
#include "ui/aura/window_targeter.h"
#include "ui/aura/window_tracker.h"
#include "ui/aura/window_tree_host.h"
#include "ui/base/ui_base_features.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/layer_type.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/event_dispatcher.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/events/test/event_generator.h"
#include "ui/wm/public/activation_client.h"
#endif

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include "base/android/android_info.h"
#include "gpu/config/gpu_finch_features.h"
#endif

namespace content {

namespace {

// Returns true if each component of `a` and `b` differs by at most `tolerance`
// DIPs, accommodating 1-DIP enclosing-rect rounding on fractional-DSF displays
// (e.g. 2.625x on Android devices).
bool RectsNear(const gfx::Rect& a, const gfx::Rect& b, int tolerance) {
  return std::abs(a.x() - b.x()) <= tolerance &&
         std::abs(a.y() - b.y()) <= tolerance &&
         std::abs(a.width() - b.width()) <= tolerance &&
         std::abs(a.height() - b.height()) <= tolerance;
}

}  // namespace

class UnboundedElementBrowserTestBase : public ContentBrowserTest {
 public:
  UnboundedElementBrowserTestBase() {
#if defined(USE_AURA)
    // Top-level owned Aura popup realignment on pure moves is gated behind
    // `features::kChildWindowRealignedOnWidgetMove`, which is off by default
    // and only enabled via `fieldtrial_testing_config.json` in unbranded
    // builds.
    aura_feature_list_.InitAndEnableFeature(
        features::kChildWindowRealignedOnWidgetMove);
#endif
  }
  ~UnboundedElementBrowserTestBase() override = default;

 protected:
  void SetUp() override {
#if BUILDFLAG(IS_IOS)
    // TODO(crbug.com/508672616): Not yet implemented on iOS.
    GTEST_SKIP();
#elif BUILDFLAG(IS_ANDROID)
    if (base::android::android_info::sdk_int() <
        base::android::android_info::SDK_VERSION_U) {
      GTEST_SKIP()
          << "Unbounded elements require Android U (API 34+ / Android 14+).";
    }
    // Even on Android U+, SurfaceControl is disabled on emulators
    // (SwiftShader/emulation EGL) and blocklisted or flag-disabled configs.
    if (!features::IsAndroidSurfaceControlEnabled()) {
      GTEST_SKIP()
          << "Unbounded elements on Android require AndroidSurfaceControl.";
    }
    ContentBrowserTest::SetUp();
#else
#if BUILDFLAG(IS_OZONE)
    if (ui::OzonePlatform::RunningOnWaylandForTest()) {
      // TODO(crbug.com/523970924): Wayland is flaky.
      GTEST_SKIP();
    }
#endif
    ContentBrowserTest::SetUp();
#endif
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    ContentBrowserTest::SetUpCommandLine(command_line);
    IsolateAllSitesForTesting(command_line);
    command_line->AppendSwitchASCII(
        switches::kTouchEventFeatureDetection,
        switches::kTouchEventFeatureDetectionEnabled);
  }

  void SetUpOnMainThread() override {
    ContentBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    content::SetupCrossSiteRedirector(embedded_test_server());
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  void TearDownOnMainThread() override {
    if (base::FeatureList::IsEnabled(blink::features::kUnboundedElement)) {
      UnboundedSurfaceWindow* window =
          primary_main_frame_host()->GetUnboundedSurfaceWindow();
      if (window) {
        auto tracker = CreateDestructionTracker(*window);
        window->Dismiss();
        WaitForDestruction(std::move(tracker));
      }
    }
    ContentBrowserTest::TearDownOnMainThread();
  }

  // Returns the browser-side host of the active surface, whichever frame of
  // the primary page requested it.
  UnboundedSurfaceHostImpl* GetActiveHost() {
    UnboundedSurfaceHostImpl* result = nullptr;
    primary_main_frame_host()->ForEachRenderFrameHost(
        [&](RenderFrameHost* rfh) {
          if (auto* host =
                  UnboundedSurfaceHostImpl::GetForCurrentDocument(rfh)) {
            result = host;
          }
        });
    return result;
  }

  UnboundedSurfaceWindow* GetActiveWindow() {
    if (!base::test::RunUntil([&]() {
          return primary_main_frame_host()->GetUnboundedSurfaceWindow() !=
                 nullptr;
        })) {
      return nullptr;
    }
    return primary_main_frame_host()->GetUnboundedSurfaceWindow();
  }

#if defined(USE_AURA)
  // Native widget destruction is async with Aura, hence we define helpers to
  // wait for destruction.
  std::unique_ptr<aura::WindowTracker> CreateDestructionTracker(
      UnboundedSurfaceWindow& window) {
    auto tracker = std::make_unique<aura::WindowTracker>();
    gfx::NativeWindow native_window = window.GetNativeWindow();
    if (!native_window) {
      return tracker;
    }
    tracker->Add(native_window);
#if BUILDFLAG(IS_WIN)
    // Explicitly wait for the top-level window to be destroyed on windows, to
    // avoid the test runner's leak detection check from failing.
    if (native_window->parent()) {
      tracker->Add(native_window->parent());
    }
#endif
    return tracker;
  }

  void WaitForDestruction(std::unique_ptr<aura::WindowTracker> tracker) {
    EXPECT_TRUE(
        base::test::RunUntil([&]() { return tracker->windows().empty(); }));
  }
#else
  base::WeakPtr<UnboundedSurfaceWindow> CreateDestructionTracker(
      UnboundedSurfaceWindow& window) {
    return window.GetWeakPtr();
  }
  void WaitForDestruction(base::WeakPtr<UnboundedSurfaceWindow> tracker) {
    EXPECT_TRUE(base::test::RunUntil([&]() { return !tracker; }));
  }
#endif  // defined(USE_AURA)

  WebContentsImpl* web_contents() const {
    return static_cast<WebContentsImpl*>(shell()->web_contents());
  }

  RenderFrameHostImpl* primary_main_frame_host() {
    return web_contents()->GetPrimaryFrameTree().root()->current_frame_host();
  }

  void HideWebContents() {
    web_contents()->WasHidden();
#if defined(USE_AURA)
    // In production Chrome (BrowserView/TabStripModel/NativeViewHost), hiding a
    // tab detaches or hides the WebContents native view (aura::Window::Hide()).
    // In content_shell, the WebContents native view is directly attached to
    // the shell WindowTreeHost. On Aura (e.g. Windows), also hide the native
    // view so the OS message pump in EvalJs() does not re-show the view.
    if (web_contents()->GetNativeView()) {
      web_contents()->GetNativeView()->Hide();
    }
#endif
  }

  void WaitForFrameReady() {
    ASSERT_NE(GetActiveWindow(), nullptr);
    WaitForHitTestData(primary_main_frame_host());
    MainThreadFrameObserver frame_observer(
        primary_main_frame_host()->GetRenderWidgetHost());
    frame_observer.Wait();
  }

#if defined(USE_AURA)
 private:
  base::test::ScopedFeatureList aura_feature_list_;
#endif
};

class UnboundedElementBrowserTest : public UnboundedElementBrowserTestBase,
                                    public testing::WithParamInterface<bool> {
 public:
  UnboundedElementBrowserTest() = default;
  ~UnboundedElementBrowserTest() override = default;
  void SetUp() override {
    std::vector<base::test::FeatureRef> enabled_features = {
        blink::features::kUnboundedElement,
        blink::features::kUnsafeUnboundedElementOnTheOpenWeb};
    std::vector<base::test::FeatureRef> disabled_features;
    if (GetParam()) {
      enabled_features.push_back(::features::kTreesInViz);
    } else {
      disabled_features.push_back(::features::kTreesInViz);
    }
    feature_list_.InitWithFeatures(enabled_features, disabled_features);
    UnboundedElementBrowserTestBase::SetUp();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

class UnboundedElementEscapingOpenWebBrowserTest
    : public base::test::WithFeatureOverride,
      public UnboundedElementBrowserTestBase {
 public:
  UnboundedElementEscapingOpenWebBrowserTest()
      : base::test::WithFeatureOverride(::features::kTreesInViz) {}
  ~UnboundedElementEscapingOpenWebBrowserTest() override = default;

 private:
  base::test::ScopedFeatureList feature_list_{{
      blink::features::kUnboundedElement,
      blink::features::kUnsafeEscapingUnboundedElementOnTheOpenWeb,
  }};
};

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest, ActivationPreconditions) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  // Create an unbounded element via HTML snippet:
  std::string script = R"(
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <div id="target" unbounded></div>
    `;
    document.getElementById('target').showUnboundedElement().catch(e => e.name);
  )";
  // showUnboundedElement throws DOMException NotAllowedError without transient
  // user gesture.
  EXPECT_EQ("NotAllowedError", EvalJs(primary_main_frame_host(), script,
                                      EXECUTE_SCRIPT_NO_USER_GESTURE));
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       WebUIPrivilegedBypassesUserActivation) {
  GURL webui_url = GURL(std::string(kChromeUIScheme) + "://" +
                        std::string(kChromeUIGpuHost));
  EXPECT_TRUE(NavigateToURL(shell(), webui_url));

  // Use DOM APIs instead of innerHTML because WebUI pages enforce TrustedTypes
  // with a strict CSP ("trusted-types static-types;") that disallows creating
  // custom policies in test scripts.
  std::string script = R"(
    const meta = document.createElement('meta');
    meta.name = 'viewport';
    meta.content = 'width=device-width, initial-scale=1';
    document.head.appendChild(meta);

    const div = document.createElement('div');
    div.id = 'target';
    div.setAttribute('unbounded', '');
    document.body.appendChild(div);

    div.showUnboundedElement().then(() => "Success", e => e.name);
  )";
  // Since it's a privileged WebUI page, it should bypass the transient user
  // activation requirement.
  EXPECT_EQ("Success", EvalJs(primary_main_frame_host(), script,
                              EXECUTE_SCRIPT_NO_USER_GESTURE));
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest, AncestorClipping) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string setup_script = R"(
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <div id="container" style="width:50px; height:50px; overflow:hidden;
           position:relative;">
        <div id="child" style="width:100px; height:100px; position:absolute;
             top:0; left:0;" unbounded></div>
      </div>
    `;
    const child = document.getElementById('child');
    child.addEventListener('mousedown', () => { window.__clicked = true; });
    child.showUnboundedElement();
  )";
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), setup_script));
  WaitForFrameReady();

  SimulateMouseClickAt(web_contents(), 0, blink::WebMouseEvent::Button::kLeft,
                       gfx::Point(75, 75));
  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());

  EXPECT_TRUE(
      EvalJs(primary_main_frame_host(), "window.__clicked").ExtractBool());
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest, InputEventRouting) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <div id="child" style="width:100px; height:100px;" unbounded></div>
    `;
    const div = document.getElementById('child');
    div.addEventListener('mousemove', (e) => {
      window.__mouse_x = e.clientX;
      window.__mouse_y = e.clientY;
    });
    div.showUnboundedElement();
  )";
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  SimulateMouseEvent(web_contents(), blink::WebInputEvent::Type::kMouseMove,
                     gfx::Point(50, 50));
  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());

  EXPECT_EQ(50, EvalJs(primary_main_frame_host(), "window.__mouse_x"));
  EXPECT_EQ(50, EvalJs(primary_main_frame_host(), "window.__mouse_y"));
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest, InputEventRoutingTouch) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <div id="child" style="width:100px; height:100px;" unbounded></div>
    `;
    const div = document.getElementById('child');
    div.addEventListener('touchstart', (e) => {
      window.__touch_x = e.touches[0].clientX;
      window.__touch_y = e.touches[0].clientY;
    });
    div.showUnboundedElement();
  )";
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  std::unique_ptr<SyntheticPointerDriver> synthetic_pointer_driver =
      SyntheticPointerDriver::Create(
          content::mojom::GestureSourceType::kTouchInput,
          /*from_devtools_debugger=*/true);
  RenderWidgetHostImpl* render_widget_host =
      primary_main_frame_host()->GetRenderWidgetHost();
  auto* root_view = render_widget_host->GetView()->GetRootView();
  std::unique_ptr<SyntheticGestureTarget> synthetic_gesture_target =
      root_view ? root_view->CreateSyntheticGestureTarget()
                : render_widget_host->GetView()->CreateSyntheticGestureTarget();

  synthetic_pointer_driver->Press(50, 50, 0,
                                  SyntheticPointerActionParams::Button::LEFT);
  synthetic_pointer_driver->DispatchEvent(synthetic_gesture_target.get(),
                                          base::TimeTicks::Now());

  RunUntilInputProcessed(render_widget_host);

  EXPECT_EQ(50, EvalJs(primary_main_frame_host(), "window.__touch_x"));
  EXPECT_EQ(50, EvalJs(primary_main_frame_host(), "window.__touch_y"));
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       TouchOutsideDismissesSurface) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <div id="target" style="width:50px; height:50px;" unbounded></div>
    `;
    document.getElementById('target').showUnboundedElement();
  )";
  ASSERT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  base::WeakPtr<UnboundedSurfaceWindow> weak_window = window->GetWeakPtr();

  // Dispatch a touch event on the page outside the unbounded element.
  std::unique_ptr<SyntheticPointerDriver> synthetic_pointer_driver =
      SyntheticPointerDriver::Create(
          content::mojom::GestureSourceType::kTouchInput,
          /*from_devtools_debugger=*/false);
  RenderWidgetHostImpl* render_widget_host =
      primary_main_frame_host()->GetRenderWidgetHost();
  auto* root_view = render_widget_host->GetView()->GetRootView();
  std::unique_ptr<SyntheticGestureTarget> synthetic_gesture_target =
      root_view ? root_view->CreateSyntheticGestureTarget()
                : render_widget_host->GetView()->CreateSyntheticGestureTarget();

  synthetic_pointer_driver->Press(200, 200, 0,
                                  SyntheticPointerActionParams::Button::LEFT);
  synthetic_pointer_driver->DispatchEvent(synthetic_gesture_target.get(),
                                          base::TimeTicks::Now());
  synthetic_pointer_driver->Release(0,
                                    SyntheticPointerActionParams::Button::LEFT);
  synthetic_pointer_driver->DispatchEvent(synthetic_gesture_target.get(),
                                          base::TimeTicks::Now());

  RunUntilInputProcessed(render_widget_host);

  // The touch on the web page outside the unbounded element must dismiss the
  // surface.
  EXPECT_TRUE(base::test::RunUntil([&]() { return !weak_window; }));
  std::string get_style =
      "getComputedStyle(document.getElementById('target')).visibility";
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return EvalJs(primary_main_frame_host(), get_style) == "hidden";
  }));
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest, LightDismissEscKey) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  // Record the order in which the page sees the Escape keydown and the
  // dismissal.
  std::string script = R"(
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <div id="target" unbounded></div>
    `;
    window.events = [];
    document.addEventListener('keydown', e => {
      window.events.push(e.type + ':' + e.key);
    });
    const target = document.getElementById('target');
    target.addEventListener('beforetoggle', e => {
      if (e.newState === 'closed') {
        window.events.push(e.type + ':' + e.newState);
      }
    });
    target.showUnboundedElement();
  )";
  ASSERT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  std::string get_style =
      "getComputedStyle(document.getElementById('target')).visibility";
  EXPECT_EQ("visible", EvalJs(primary_main_frame_host(), get_style));

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  auto tracker = CreateDestructionTracker(*window);

  SimulateKeyPress(web_contents(), ui::DomKey::ESCAPE, ui::DomCode::ESCAPE,
                   ui::VKEY_ESCAPE, false, false, false, false);
  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return EvalJs(primary_main_frame_host(), get_style) == "hidden";
  }));
  // The page sees the keydown before the dismissal it didn't prevent.
  EXPECT_EQ("keydown:Escape,beforetoggle:closed",
            EvalJs(primary_main_frame_host(), "window.events.join()"));

  WaitForDestruction(std::move(tracker));
  EXPECT_EQ("hidden", EvalJs(primary_main_frame_host(), get_style));
}

// Like a popover, an unbounded element stays open if the page consumes the
// Escape keydown, without being asked to close.
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       LightDismissEscKeyPreventedByKeydown) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <div id="target" unbounded></div>
    `;
    window.events = [];
    document.addEventListener('keydown', e => {
      window.events.push(e.type + ':' + e.key);
      if (e.key === 'Escape') {
        e.preventDefault();
      }
    });
    const target = document.getElementById('target');
    target.addEventListener('beforetoggle', e => {
      if (e.newState === 'closed') {
        window.events.push(e.type + ':' + e.newState);
      }
    });
    target.showUnboundedElement();
  )";
  ASSERT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);

  SimulateKeyPress(web_contents(), ui::DomKey::ESCAPE, ui::DomCode::ESCAPE,
                   ui::VKEY_ESCAPE, false, false, false, false);
  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());

  // A dismissal would reach the page before the script below.
  EXPECT_EQ("keydown:Escape",
            EvalJs(primary_main_frame_host(), "window.events.join()"));
  EXPECT_EQ(window, GetActiveWindow());
  EXPECT_EQ("visible",
            EvalJs(primary_main_frame_host(),
                   "getComputedStyle(document.getElementById('target'))"
                   ".visibility"));
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest, LightDismissClickOutside) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <div id="target" style="width:50px; height:50px;" unbounded></div>
    `;
    document.getElementById('target').showUnboundedElement();
  )";
  ASSERT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  std::string get_style =
      "getComputedStyle(document.getElementById('target')).visibility";
  EXPECT_EQ("visible", EvalJs(primary_main_frame_host(), get_style));

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  auto tracker = CreateDestructionTracker(*window);

  SimulateMouseClickAt(web_contents(), 0, blink::WebMouseEvent::Button::kLeft,
                       gfx::Point(300, 300));
  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());

  WaitForDestruction(std::move(tracker));
  EXPECT_EQ("hidden", EvalJs(primary_main_frame_host(), get_style));
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       LightDismissEscKeyCanceledByBeforeToggle) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <div id="target" style="width:50px; height:50px;" unbounded></div>
    `;
    const target = document.getElementById('target');
    target.addEventListener('beforetoggle', e => {
      if (e.cancelable && e.newState === 'closed') {
        e.preventDefault();
      }
    });
    target.showUnboundedElement();
  )";
  ASSERT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  std::string get_style =
      "getComputedStyle(document.getElementById('target')).visibility";
  EXPECT_EQ("visible", EvalJs(primary_main_frame_host(), get_style));

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);

  SimulateKeyPress(web_contents(), ui::DomKey::ESCAPE, ui::DomCode::ESCAPE,
                   ui::VKEY_ESCAPE, false, false, false, false);
  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());

  // Window should remain active and element visible because beforetoggle was
  // canceled.
  EXPECT_EQ("visible", EvalJs(primary_main_frame_host(), get_style));
  EXPECT_EQ(window, GetActiveWindow());

  auto tracker = CreateDestructionTracker(*window);
  EXPECT_TRUE(
      ExecJs(primary_main_frame_host(),
             "document.getElementById('target').hideUnboundedElement();"));
  WaitForDestruction(std::move(tracker));
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       LightDismissClickOutsideCanceledByBeforeToggle) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <div id="target" style="width:50px; height:50px;" unbounded></div>
    `;
    const target = document.getElementById('target');
    target.addEventListener('beforetoggle', e => {
      if (e.cancelable && e.newState === 'closed') {
        e.preventDefault();
      }
    });
    target.showUnboundedElement();
  )";
  ASSERT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  std::string get_style =
      "getComputedStyle(document.getElementById('target')).visibility";
  EXPECT_EQ("visible", EvalJs(primary_main_frame_host(), get_style));

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);

  SimulateMouseClickAt(web_contents(), 0, blink::WebMouseEvent::Button::kLeft,
                       gfx::Point(300, 300));
  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());

  // Window should remain active and element visible because beforetoggle was
  // canceled.
  EXPECT_EQ("visible", EvalJs(primary_main_frame_host(), get_style));
  EXPECT_EQ(window, GetActiveWindow());

  auto tracker = CreateDestructionTracker(*window);
  EXPECT_TRUE(
      ExecJs(primary_main_frame_host(),
             "document.getElementById('target').hideUnboundedElement();"));
  WaitForDestruction(std::move(tracker));
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest, PopoverInsideUnbounded) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <div id="child" unbounded>
        <div id="popover" popover>Nested Popover</div>
      </div>
    `;
    document.getElementById('child').showUnboundedElement().then(() => {
      document.getElementById('popover').showPopover();
    });
  )";
  ASSERT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  EXPECT_TRUE(EvalJs(primary_main_frame_host(),
                     "document.getElementById('popover')"
                     ".matches(':popover-open')")
                  .ExtractBool());
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest, CompositorPopupAllocation) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <div id="target" style="width:100px; height:100px;" unbounded></div>
    `;
    document.getElementById('target').showUnboundedElement();
  )";
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  gfx::Rect bounds = window->GetBounds();
  EXPECT_EQ(100, bounds.width());
  EXPECT_EQ(100, bounds.height());
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest, VisualOverflowBounds) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <div id="target" style="width:100px; height:100px;
           filter:drop-shadow(50px 50px 0px green);" unbounded></div>
    `;
    document.getElementById('target').showUnboundedElement();
  )";
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  gfx::Rect bounds = window->GetBounds();
  EXPECT_EQ(150, bounds.width());
  EXPECT_EQ(150, bounds.height());
}

namespace {

// Shows a 100x100 unbounded element at (50, 50) with a 20px box-shadow, in a
// page that isn't scaled to fit a wider layout viewport (as Android otherwise
// does), so that CSS pixels are DIPs. Uses DOM APIs, not innerHTML, for WebUI's
// TrustedTypes.
constexpr char kShowElementWithBoxShadowScript[] = R"(
  const meta = document.createElement('meta');
  meta.name = 'viewport';
  meta.content = 'width=device-width, initial-scale=1';
  document.head.appendChild(meta);

  const div = document.createElement('div');
  div.id = 'target';
  div.setAttribute('unbounded', '');
  div.style.position = 'fixed';
  div.style.left = '50px';
  div.style.top = '50px';
  div.style.width = '100px';
  div.style.height = '100px';
  div.style.boxShadow = '0 0 0 20px green';
  document.body.appendChild(div);
  div.showUnboundedElement().then(() => 'Success', e => e.name);
)";

constexpr int kBoxShadowExtent = 20;
// The bounds that the renderer sends for that element, in the DIPs of its
// frame.
constexpr gfx::Rect kBoxShadowElementBounds(30, 30, 140, 140);

}  // namespace

// In a privileged document, only the element's box takes input; events over
// its box-shadow go to what is beneath the window.
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       HitTestBoundsExcludeBoxShadow) {
  GURL webui_url = GURL(std::string(kChromeUIScheme) + "://" +
                        std::string(kChromeUIBlobInternalsHost));
  EXPECT_TRUE(NavigateToURL(shell(), webui_url));
  EXPECT_EQ("Success",
            EvalJs(primary_main_frame_host(), kShowElementWithBoxShadowScript,
                   EXECUTE_SCRIPT_NO_USER_GESTURE));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  const gfx::Rect bounds = window->GetBounds();
  EXPECT_EQ(gfx::Size(140, 140), bounds.size());

#if defined(USE_AURA)
  gfx::Rect expected_hit_test_bounds = bounds;
  expected_hit_test_bounds.Inset(kBoxShadowExtent);
  EXPECT_EQ(expected_hit_test_bounds, window->GetHitTestBounds());

  // On desktop Aura, the targeter is on the surface window's top-level host
  // window, and the surface window has none. Elsewhere it is on the surface
  // window.
  aura::Window* native_window = window->GetNativeWindow();
  aura::Window* hit_test_window = native_window;
  if (native_window->GetRootWindow() !=
      web_contents()->GetNativeView()->GetRootWindow()) {
    hit_test_window = native_window->parent();
    EXPECT_FALSE(native_window->targeter());
  }
  ASSERT_TRUE(hit_test_window->targeter());
  gfx::Rect mouse_rect;
  gfx::Rect touch_rect;
  ASSERT_TRUE(hit_test_window->targeter()->GetHitTestRects(
      hit_test_window, &mouse_rect, &touch_rect));
  gfx::Rect expected_rect = hit_test_window->bounds();
  expected_rect.Inset(kBoxShadowExtent);
  EXPECT_EQ(expected_rect, mouse_rect);
  EXPECT_EQ(expected_rect, touch_rect);
#else
  // TODO(crbug.com/508672616): Not implemented on this platform.
  EXPECT_EQ(bounds, window->GetHitTestBounds());
#endif  // defined(USE_AURA)
}

// Unprivileged documents' whole window takes input.
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       HitTestBoundsCoverWindowOnOpenWeb) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));
  EXPECT_EQ("Success",
            EvalJs(primary_main_frame_host(), kShowElementWithBoxShadowScript));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  EXPECT_EQ(gfx::Size(140, 140), window->GetBounds().size());
  EXPECT_EQ(window->GetBounds(), window->GetHitTestBounds());

  // The browser ignores insets sent by a compromised renderer.
  const gfx::Rect bounds = window->GetBounds();
  ASSERT_TRUE(GetActiveHost());
  GetActiveHost()->UpdateBounds(kBoxShadowElementBounds,
                                gfx::Insets(kBoxShadowExtent));
  EXPECT_EQ(bounds, window->GetBounds());
  EXPECT_EQ(bounds, window->GetHitTestBounds());
}

#if defined(USE_AURA)
// A click on the owner view under the box-shadow is outside of the element,
// so it dismisses the surface.
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       LightDismissClickOnBoxShadow) {
  GURL webui_url = GURL(std::string(kChromeUIScheme) + "://" +
                        std::string(kChromeUIBlobInternalsHost));
  EXPECT_TRUE(NavigateToURL(shell(), webui_url));
  EXPECT_EQ("Success",
            EvalJs(primary_main_frame_host(), kShowElementWithBoxShadowScript,
                   EXECUTE_SCRIPT_NO_USER_GESTURE));
  WaitForFrameReady();

  std::string get_style =
      "getComputedStyle(document.getElementById('target')).visibility";
  EXPECT_EQ("visible", EvalJs(primary_main_frame_host(), get_style,
                              EXECUTE_SCRIPT_NO_USER_GESTURE));

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);

  // The window doesn't follow the owner view when it moves, as it does while
  // the shell window settles (crbug.com/567606993). Re-place it so that the
  // screen-positioned clicks below land where the window is.
  ASSERT_TRUE(GetActiveHost());
  GetActiveHost()->UpdateBounds(kBoxShadowElementBounds,
                                gfx::Insets(kBoxShadowExtent));
  RenderWidgetHostView* view = web_contents()->GetRenderWidgetHostView();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return window->GetBounds().origin() ==
           view->GetViewBounds().origin() +
               kBoxShadowElementBounds.OffsetFromOrigin();
  })) << "window bounds: "
      << window->GetBounds().ToString()
      << ", view bounds: " << view->GetViewBounds().ToString();
  const gfx::Rect bounds = window->GetBounds();
  const gfx::Rect hit_test_bounds = window->GetHitTestBounds();
  SCOPED_TRACE(testing::Message()
               << "window bounds: " << bounds.ToString()
               << ", hit-test bounds: " << hit_test_bounds.ToString()
               << ", view bounds: " << view->GetViewBounds().ToString());

  // Inside the element: not an outside click.
  SimulateMouseClickAt(web_contents(), 0, blink::WebMouseEvent::Button::kLeft,
                       gfx::Point(100, 100));
  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());
  EXPECT_EQ("visible", EvalJs(primary_main_frame_host(), get_style,
                              EXECUTE_SCRIPT_NO_USER_GESTURE));
  ASSERT_EQ(window, GetActiveWindow());

  // Over the box-shadow left of the element: the press reaches the owner view.
  const gfx::Point point_over_shadow(bounds.x() + kBoxShadowExtent / 2,
                                     bounds.CenterPoint().y());
  ASSERT_TRUE(bounds.Contains(point_over_shadow));
  ASSERT_FALSE(hit_test_bounds.Contains(point_over_shadow));
  auto tracker = CreateDestructionTracker(*window);
  ui::test::EventGenerator generator(
      web_contents()->GetNativeView()->GetRootWindow());
  generator.MoveMouseTo(point_over_shadow);
  generator.ClickLeftButton();
  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());
  EXPECT_EQ("hidden", EvalJs(primary_main_frame_host(), get_style,
                             EXECUTE_SCRIPT_NO_USER_GESTURE));
  WaitForDestruction(std::move(tracker));
}
#endif  // defined(USE_AURA)

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       RequestWithZeroSizeBoundsSucceeds) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  // Execute script that calls showUnboundedElement on an element with zero size
  // and verify it resolves successfully with a minimum 1x1 window allocation.
  std::string script = R"(
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <div id="target" style="width:0; height:0;" unbounded></div>
    `;
    document.getElementById('target').showUnboundedElement()
        .then(() => "Success", e => e.name);
  )";
  EXPECT_EQ("Success", EvalJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  gfx::Rect bounds = window->GetBounds();
  EXPECT_EQ(1, bounds.width());
  EXPECT_EQ(1, bounds.height());
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       RequestWithoutAttributeThrowsException) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  // Execute script that calls showUnboundedElement on an element
  // without the 'unbounded' attribute and catches the exception name.
  std::string script = R"(
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <div id="target"></div>
    `;
    document.getElementById('target').showUnboundedElement()
        .then(() => "Success", e => e.name);
  )";
  EXPECT_EQ("InvalidStateError", EvalJs(primary_main_frame_host(), script));
}

class UnboundedElementHighDPIBrowserTest : public UnboundedElementBrowserTest {
 public:
  UnboundedElementHighDPIBrowserTest() = default;
  ~UnboundedElementHighDPIBrowserTest() override = default;

  void SetUp() override {
    EnablePixelOutput(2.0f);
    UnboundedElementBrowserTest::SetUp();
  }
};

IN_PROC_BROWSER_TEST_P(UnboundedElementHighDPIBrowserTest,
                       CompositorPopupAllocationHighDPI) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <div id="target" style="width:100px; height:100px;" unbounded></div>
    `;
    document.getElementById('target').showUnboundedElement();
  )";
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);

  float dsf = primary_main_frame_host()
                  ->GetRenderWidgetHost()
                  ->GetView()
                  ->GetDeviceScaleFactor();
  EXPECT_EQ(2.0f, dsf);

  gfx::Rect bounds = window->GetBounds();
  EXPECT_EQ(100, bounds.width());
  EXPECT_EQ(100, bounds.height());
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       VisualOverflowBoundsAndMasking) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <style>
        #child {
          width: 200px;
          height: 90px;
          border-radius: 6px;
          box-shadow: 0 4px 12px rgba(0,0,0,0.15);
        }
      </style>
      <div id="child" unbounded>
        <div class="item">Content</div>
      </div>
    `;
    document.getElementById('child').showUnboundedElement();
  )";

  EXPECT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  EXPECT_EQ("visible", EvalJs(primary_main_frame_host(), R"(
    window.getComputedStyle(document.querySelector('.item')).visibility;
  )"));

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  gfx::Rect popup_bounds = window->GetBounds();
  EXPECT_GE(popup_bounds.width(), 200);
  EXPECT_GE(popup_bounds.height(), 90);
}

// TODO(crbug.com/508672616): Not yet working on ChromeOS due to Aura/Ash
// popup container positioning and coordinate conversion issues.
#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_PopupInputEventRouting DISABLED_PopupInputEventRouting
#else
#define MAYBE_PopupInputEventRouting PopupInputEventRouting
#endif
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       MAYBE_PopupInputEventRouting) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    document.body.style.margin = '0';
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <div id="child" style="width:100px; height:100px;" unbounded></div>
    `;
    const div = document.getElementById('child');
    div.addEventListener('mousemove', (e) => {
      window.__mouse_x = e.clientX;
      window.__mouse_y = e.clientY;
    });
    div.showUnboundedElement();
  )";

  EXPECT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);

  blink::WebMouseEvent event(blink::WebInputEvent::Type::kMouseMove,
                             blink::WebInputEvent::kNoModifiers,
                             base::TimeTicks::Now());
  event.button = blink::WebMouseEvent::Button::kNoButton;
  gfx::Rect popup_bounds = window->GetBounds();
  const int kMouseOffsetX = 50;
  const int kMouseOffsetY = 50;
  event.SetPositionInWidget(kMouseOffsetX, kMouseOffsetY);
  event.SetPositionInScreen(popup_bounds.x() + kMouseOffsetX,
                            popup_bounds.y() + kMouseOffsetY);

  window->RouteMouseEvent(event);
  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());

  EXPECT_EQ(kMouseOffsetX,
            EvalJs(primary_main_frame_host(), "window.__mouse_x"));
  EXPECT_EQ(kMouseOffsetY,
            EvalJs(primary_main_frame_host(), "window.__mouse_y"));
}

// TODO(crbug.com/508672616): Not yet working on ChromeOS due to Aura/Ash
// popup container positioning and coordinate conversion issues.
#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_PopupOutsideViewportInputEventRouting \
  DISABLED_PopupOutsideViewportInputEventRouting
#else
#define MAYBE_PopupOutsideViewportInputEventRouting \
  PopupOutsideViewportInputEventRouting
#endif
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       MAYBE_PopupOutsideViewportInputEventRouting) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  const int kOutsideElementLeft = 50;
  const int kOutsideElementTop = 400;
  std::string script = base::StringPrintf(
      R"(
    document.body.style.margin = '0';
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <div id="child" style="width:100px; height:100px; position:absolute;
           top:%dpx; left:%dpx;" unbounded></div>
    `;
    const div = document.getElementById('child');
    div.addEventListener('mousemove', (e) => {
      window.__mouse_x = e.clientX;
      window.__mouse_y = e.clientY;
    });
    div.showUnboundedElement();
  )",
      kOutsideElementTop, kOutsideElementLeft);

  EXPECT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);

  blink::WebMouseEvent event(blink::WebInputEvent::Type::kMouseMove,
                             blink::WebInputEvent::kNoModifiers,
                             base::TimeTicks::Now());
  event.button = blink::WebMouseEvent::Button::kNoButton;
  gfx::Rect popup_bounds = window->GetBounds();
  const int kMouseOffsetX = 50;
  const int kMouseOffsetY = 70;
  event.SetPositionInWidget(kMouseOffsetX, kMouseOffsetY);
  event.SetPositionInScreen(popup_bounds.x() + kMouseOffsetX,
                            popup_bounds.y() + kMouseOffsetY);

  window->RouteMouseEvent(event);
  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());

  // The expected document coordinates are calculated as:
  // element_coordinate + mouse_offset_inside_popup.
  constexpr int kExpectedMouseX = kOutsideElementLeft + kMouseOffsetX;
  constexpr int kExpectedMouseY = kOutsideElementTop + kMouseOffsetY;
  EXPECT_EQ(kExpectedMouseX,
            EvalJs(primary_main_frame_host(), "window.__mouse_x"));
  EXPECT_EQ(kExpectedMouseY,
            EvalJs(primary_main_frame_host(), "window.__mouse_y"));
}

#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_PopupOutsideViewportMouseWheelEventRouting \
  DISABLED_PopupOutsideViewportMouseWheelEventRouting
#else
#define MAYBE_PopupOutsideViewportMouseWheelEventRouting \
  PopupOutsideViewportMouseWheelEventRouting
#endif
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       MAYBE_PopupOutsideViewportMouseWheelEventRouting) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  const int kOutsideElementLeft = 50;
  const int kOutsideElementTop = 400;
  std::string script = base::StringPrintf(
      R"(
    document.body.style.margin = '0';
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <div id="child" style="width:100px; height:100px; position:absolute;
           top:%dpx; left:%dpx;" unbounded></div>
    `;
    const div = document.getElementById('child');
    div.addEventListener('wheel', (e) => {
      window.__wheel_x = e.clientX;
      window.__wheel_y = e.clientY;
      window.__wheel_delta_y = e.deltaY;
    });
    div.showUnboundedElement();
  )",
      kOutsideElementTop, kOutsideElementLeft);

  EXPECT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);

  blink::WebMouseWheelEvent event(blink::WebInputEvent::Type::kMouseWheel,
                                  blink::WebInputEvent::kNoModifiers,
                                  base::TimeTicks::Now());
  event.button = blink::WebMouseEvent::Button::kNoButton;
  gfx::Rect popup_bounds = window->GetBounds();
  const int kMouseOffsetX = 50;
  const int kMouseOffsetY = 70;
  event.SetPositionInWidget(kMouseOffsetX, kMouseOffsetY);
  event.SetPositionInScreen(popup_bounds.x() + kMouseOffsetX,
                            popup_bounds.y() + kMouseOffsetY);
  event.delta_y = -50.0f;
  event.wheel_ticks_y = -1.0f;
  event.phase = blink::WebMouseWheelEvent::kPhaseBegan;

  window->RouteMouseWheelEvent(event);
  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());

  constexpr int kExpectedMouseX = kOutsideElementLeft + kMouseOffsetX;
  constexpr int kExpectedMouseY = kOutsideElementTop + kMouseOffsetY;
  EXPECT_EQ(kExpectedMouseX,
            EvalJs(primary_main_frame_host(), "window.__wheel_x"));
  EXPECT_EQ(kExpectedMouseY,
            EvalJs(primary_main_frame_host(), "window.__wheel_y"));
  EXPECT_GT(EvalJs(primary_main_frame_host(), "window.__wheel_delta_y")
                .ExtractDouble(),
            0.0);
}

#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_ScrollerOutsideViewportMouseWheelScroll \
  DISABLED_ScrollerOutsideViewportMouseWheelScroll
#else
#define MAYBE_ScrollerOutsideViewportMouseWheelScroll \
  ScrollerOutsideViewportMouseWheelScroll
#endif
IN_PROC_BROWSER_TEST_P(UnboundedElementEscapingOpenWebBrowserTest,
                       MAYBE_ScrollerOutsideViewportMouseWheelScroll) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  const int kOutsideElementLeft = 50;
  const int kOutsideElementTop = 800;
  std::string script = base::StringPrintf(
      R"(
    document.body.style.margin = '0';
    document.body.style.height = '3000px';
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <div id="scroller" style="width:200px; height:150px; position:absolute;
           top:%dpx; left:%dpx; overflow-y:scroll;" unbounded>
        <div style="height:1000px;">Scroller content</div>
      </div>
    `;
    const scroller = document.getElementById('scroller');
    scroller.showUnboundedElement();
  )",
      kOutsideElementTop, kOutsideElementLeft);

  EXPECT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);

  blink::WebMouseWheelEvent event(blink::WebInputEvent::Type::kMouseWheel,
                                  blink::WebInputEvent::kNoModifiers,
                                  base::TimeTicks::Now());
  event.button = blink::WebMouseEvent::Button::kNoButton;
  gfx::Rect popup_bounds = window->GetBounds();
  const int kMouseOffsetX = 50;
  const int kMouseOffsetY = 50;
  event.SetPositionInWidget(kMouseOffsetX, kMouseOffsetY);
  event.SetPositionInScreen(popup_bounds.x() + kMouseOffsetX,
                            popup_bounds.y() + kMouseOffsetY);
  event.delta_y = -50.0f;
  event.wheel_ticks_y = -1.0f;
  event.phase = blink::WebMouseWheelEvent::kPhaseBegan;

  window->RouteMouseWheelEvent(event);
  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return EvalJs(primary_main_frame_host(),
                  "document.getElementById('scroller').scrollTop")
               .ExtractDouble() > 0.0;
  }));
  EXPECT_EQ(0, EvalJs(primary_main_frame_host(), "window.scrollY"));
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       InputEventRoutingWithScroll) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    document.body.style.margin = '0';
    document.body.style.height = '2000px';
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <div id="child" style="width:100px; height:100px; position:absolute;
           top:400px; left:50px;" unbounded></div>
    `;
    window.scrollTo(0, 100);
    const div = document.getElementById('child');
    div.addEventListener('mousemove', (e) => {
      window.__mouse_x = e.clientX;
      window.__mouse_y = e.clientY;
    });
    div.showUnboundedElement();
  )";
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  // Element is at document (50, 400).
  // Scroll is 100 down.
  // Element is visible at viewport (50, 300).
  // Simulate mouse move at viewport (100, 370) which is offset (50, 70) inside
  // the element.
  SimulateMouseEvent(web_contents(), blink::WebInputEvent::Type::kMouseMove,
                     gfx::Point(100, 370));
  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());

  // We expect the event to be received with client coordinates matching the
  // simulation.
  EXPECT_EQ(100, EvalJs(primary_main_frame_host(), "window.__mouse_x"));
  EXPECT_EQ(370, EvalJs(primary_main_frame_host(), "window.__mouse_y"));
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       HoverOutsideBrowserWindowRendering) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  // The browser window size is typically 800x600.
  // Place an unbounded menu with two items outside the window:
  // btn1 at y: 700..750 and btn2 at y: 800..850.
  std::string script = R"(
    const meta = document.createElement('meta');
    meta.name = 'viewport';
    meta.content = 'width=device-width, initial-scale=1';
    document.head.appendChild(meta);
    document.body.style.margin = '0';
    document.body.innerHTML = `
      <style>
        #menu {
          position: absolute;
          top: 0;
          left: 0;
          width: 100px;
          height: 1000px;
        }
        .item {
          display: block;
          width: 100px;
          height: 50px;
          border: none;
          padding: 0;
          margin: 0;
          background-color: rgb(0, 0, 255);
        }
        .item:hover {
          background-color: rgb(0, 255, 0);
        }
      </style>
      <div id="menu" unbounded>
        <div id="btn1" class="item" style="position:absolute; top:700px;"></div>
        <div id="btn2" class="item" style="position:absolute; top:800px;"></div>
      </div>
    `;
    document.getElementById('menu').showUnboundedElement();
  )";
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);

  // 1. Move mouse to btn1 (y: 725, outside viewport) to establish baseline
  // outside viewport.
  gfx::Rect popup_bounds = window->GetBounds();
  {
    blink::WebMouseEvent event(blink::WebInputEvent::Type::kMouseMove,
                               blink::WebInputEvent::kNoModifiers,
                               base::TimeTicks::Now());
    event.button = blink::WebMouseEvent::Button::kNoButton;
    event.SetPositionInWidget(50, 725);
    event.SetPositionInScreen(popup_bounds.x() + 50, popup_bounds.y() + 725);
    window->RouteMouseEvent(event);
    RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());
  }

  // Force an animation frame so any lingering root damage from the initial
  // transition settles.
  std::ignore = EvalJs(primary_main_frame_host(),
                       "new Promise(r => requestAnimationFrame(() => "
                       "requestAnimationFrame(r)))");

  // 2. Now move mouse from btn1 (y: 725) to btn2 (y: 825).
  // Both btn1 and btn2 are outside the 800x600 window.
  {
    blink::WebMouseEvent event(blink::WebInputEvent::Type::kMouseMove,
                               blink::WebInputEvent::kNoModifiers,
                               base::TimeTicks::Now());
    event.button = blink::WebMouseEvent::Button::kNoButton;
    event.SetPositionInWidget(50, 825);
    event.SetPositionInScreen(popup_bounds.x() + 50, popup_bounds.y() + 825);
    window->RouteMouseEvent(event);
    RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());
  }

  // Verify that Blink JS computes the hover state as green on btn2.
  EXPECT_EQ("rgb(0, 255, 0)",
            EvalJs(primary_main_frame_host(),
                   "getComputedStyle(document.getElementById('btn2'))."
                   "backgroundColor"));
  EXPECT_EQ("rgb(0, 0, 255)",
            EvalJs(primary_main_frame_host(),
                   "getComputedStyle(document.getElementById('btn1'))."
                   "backgroundColor"));
}

// TODO(crbug.com/508672616): Not yet working on ChromeOS due to Aura/Ash
// popup container positioning and coordinate conversion issues.
#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_IframeClickEventRouting DISABLED_IframeClickEventRouting
#else
#define MAYBE_IframeClickEventRouting IframeClickEventRouting
#endif
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       MAYBE_IframeClickEventRouting) {
  GURL url(embedded_test_server()->GetURL("/page_with_iframe.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  // Position and style the iframe.
  std::string setup_script = R"(
    const meta = document.createElement('meta');
    meta.name = 'viewport';
    meta.content = 'width=device-width, initial-scale=1';
    document.head.appendChild(meta);
    document.getElementById('test_iframe').style.cssText =
        'width:100px; height:100px; border:none; margin:0; ' +
        'position:absolute; top:50px; left:50px;';
  )";
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), setup_script));

  RenderFrameHost* iframe = ChildFrameAt(primary_main_frame_host(), 0);
  ASSERT_TRUE(iframe);

  // Set up the unbounded element inside the iframe with a button extending
  // outside the iframe's 100x100 bounds.
  std::string iframe_script = R"(
    document.body.style.margin = '0';
    document.body.innerHTML = `
      <div id="child" style="width:50px; height:50px; position:absolute;
           top:120px; left:120px;" unbounded>
        <button id="btn" style="width:50px; height:50px;">Click</button>
      </div>
    `;
    const btn = document.getElementById('btn');
    btn.addEventListener('click', () => {
      window.__clicked = true;
    });
    document.getElementById('child').showUnboundedElement();
  )";
  EXPECT_TRUE(ExecJs(iframe, iframe_script));
  WaitForFrameReady();

  // The iframe is at document (50, 50). Its bounds are [50, 50] to [150, 150].
  // The child element is at iframe-document (120, 120), which is document (170,
  // 170). Simulate mouse click at viewport (180, 180) which is offset (10, 10)
  // inside the child button, and completely outside the iframe bounds.
  SimulateMouseClickAt(web_contents(), 0, blink::WebMouseEvent::Button::kLeft,
                       gfx::Point(180, 180));
  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());

  EXPECT_TRUE(EvalJs(iframe, "window.__clicked").ExtractBool());
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest, IframeInputEventRouting) {
  GURL url(embedded_test_server()->GetURL("/page_with_iframe.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  // Position and style the iframe.
  std::string setup_script = R"(
    const meta = document.createElement('meta');
    meta.name = 'viewport';
    meta.content = 'width=device-width, initial-scale=1';
    document.head.appendChild(meta);
    document.getElementById('test_iframe').style.cssText =
        'width:100px; height:100px; border:none; margin:0; ' +
        'position:absolute; top:50px; left:50px;';
  )";
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), setup_script));

  RenderFrameHost* iframe = ChildFrameAt(primary_main_frame_host(), 0);
  ASSERT_TRUE(iframe);

  // Set up the unbounded element inside the iframe.
  std::string iframe_script = R"(
    document.body.style.margin = '0';
    document.body.innerHTML = `
      <div id="child" style="width:50px; height:50px; position:absolute;
           top:120px; left:120px;" unbounded></div>
    `;
    const div = document.getElementById('child');
    div.addEventListener('mousemove', (e) => {
      window.__mouse_x = e.clientX;
      window.__mouse_y = e.clientY;
    });
    div.showUnboundedElement();
  )";
  EXPECT_TRUE(ExecJs(iframe, iframe_script));
  WaitForFrameReady();

  // The iframe is at document (50, 50). Its bounds are [50, 50] to [150, 150].
  // The child element is at iframe-document (120, 120), which is document (170,
  // 170). Simulate mouse move at viewport (180, 180) which is offset (10, 10)
  // inside the child element, and completely outside the iframe bounds.
  SimulateMouseEvent(web_contents(), blink::WebInputEvent::Type::kMouseMove,
                     gfx::Point(180, 180));
  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());

  // We expect the event to be received by the iframe with client coordinates
  // matching the simulation.
  EXPECT_EQ(130, EvalJs(iframe, "window.__mouse_x"));
  EXPECT_EQ(130, EvalJs(iframe, "window.__mouse_y"));
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest, SubframeInputEventRouting) {
  GURL url(embedded_test_server()->GetURL("a.com", "/unbounded_subframe.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  RenderFrameHost* iframe = ChildFrameAt(primary_main_frame_host(), 0);
  ASSERT_TRUE(iframe);
  EXPECT_TRUE(WaitForLoadStop(web_contents()));
  WaitForHitTestData(iframe);

  RenderWidgetHostViewBase* child_view =
      static_cast<RenderFrameHostImpl*>(iframe)
          ->GetRenderWidgetHost()
          ->GetView();
  ASSERT_TRUE(child_view);
  EXPECT_TRUE(child_view->IsRenderWidgetHostViewChildFrame());

  EXPECT_TRUE(ExecJs(iframe, "window.openUnbounded()"));

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  MainThreadFrameObserver frame_observer(iframe->GetRenderWidgetHost());
  frame_observer.Wait();

  EXPECT_EQ(window->GetTargetView(), child_view);

  RenderWidgetHostViewBase* root_view = static_cast<RenderWidgetHostViewBase*>(
      primary_main_frame_host()->GetRenderWidgetHost()->GetView());
  gfx::Point root_origin = root_view->GetViewBounds().origin();

  double btn_center_x =
      EvalJs(iframe,
             "(() => {"
             "  const r = "
             "document.getElementById('flyout_btn').getBoundingClientRect();"
             "  return r.left + r.width / 2;"
             "})()")
          .ExtractDouble();
  double btn_center_y =
      EvalJs(iframe,
             "(() => {"
             "  const r = "
             "document.getElementById('flyout_btn').getBoundingClientRect();"
             "  return r.top + r.height / 2;"
             "})()")
          .ExtractDouble();

  gfx::PointF btn_center_in_child(btn_center_x, btn_center_y);
  gfx::PointF btn_center_in_root =
      child_view->TransformPointToRootCoordSpaceF(btn_center_in_child);
  gfx::Point screen_point = gfx::ToRoundedPoint(
      gfx::PointF(root_origin) + btn_center_in_root.OffsetFromOrigin());

  // Route mouse move to the unbounded surface window.
  blink::WebMouseEvent move_event = blink::SyntheticWebMouseEventBuilder::Build(
      blink::WebInputEvent::Type::kMouseMove, screen_point.x(),
      screen_point.y(), 0);
  move_event.button = blink::WebMouseEvent::Button::kNoButton;
  move_event.SetPositionInScreen(screen_point.x(), screen_point.y());
  window->RouteMouseEvent(move_event);
  RunUntilInputProcessed(iframe->GetRenderWidgetHost());

  EXPECT_EQ(btn_center_x, EvalJs(iframe, "window.__mouse_x").ExtractDouble());
  EXPECT_EQ(btn_center_y, EvalJs(iframe, "window.__mouse_y").ExtractDouble());

  // Route mouse click to the unbounded surface window.
  blink::WebMouseEvent down_event = blink::SyntheticWebMouseEventBuilder::Build(
      blink::WebInputEvent::Type::kMouseDown, screen_point.x(),
      screen_point.y(), blink::WebInputEvent::kLeftButtonDown);
  down_event.button = blink::WebMouseEvent::Button::kLeft;
  down_event.click_count = 1;
  down_event.SetPositionInScreen(screen_point.x(), screen_point.y());
  window->RouteMouseEvent(down_event);

  blink::WebMouseEvent up_event = blink::SyntheticWebMouseEventBuilder::Build(
      blink::WebInputEvent::Type::kMouseUp, screen_point.x(), screen_point.y(),
      0);
  up_event.button = blink::WebMouseEvent::Button::kLeft;
  up_event.click_count = 1;
  up_event.SetPositionInScreen(screen_point.x(), screen_point.y());
  window->RouteMouseEvent(up_event);
  RunUntilInputProcessed(iframe->GetRenderWidgetHost());

  EXPECT_TRUE(EvalJs(iframe, "window.__clicked").ExtractBool());
}

// Verifies that a surface requested from an OOPIF follows the OOPIF when the
// embedder moves it. The element does not move within the OOPIF, so the OOPIF's
// renderer does not send new bounds, and the browser has to reposition the
// surface when the OOPIF's transform changes (crbug.com/567606993).
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       SubframeSurfaceFollowsEmbedderRelayout) {
  GURL url(embedded_test_server()->GetURL("a.com", "/unbounded_subframe.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));
  RenderFrameHost* iframe = ChildFrameAt(primary_main_frame_host(), 0);
  ASSERT_TRUE(iframe);
  EXPECT_TRUE(WaitForLoadStop(web_contents()));
  WaitForHitTestData(iframe);

  EXPECT_TRUE(ExecJs(iframe, "window.openUnbounded()"));
  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  MainThreadFrameObserver(iframe->GetRenderWidgetHost()).Wait();

  // The iframe is at document (50, 50) and the element at (120, 120) within
  // it.
  RenderWidgetHostViewBase* root_view = static_cast<RenderWidgetHostViewBase*>(
      primary_main_frame_host()->GetRenderWidgetHost()->GetView());
  const gfx::Vector2d root_offset =
      root_view->GetViewBounds().OffsetFromOrigin();
  const gfx::Rect initial_expected = gfx::Rect(170, 170, 50, 50) + root_offset;
  EXPECT_TRUE(RectsNear(initial_expected, window->GetBounds(), 1))
      << "Expected " << initial_expected.ToString() << ", got "
      << window->GetBounds().ToString();
  const viz::LocalSurfaceId initial_surface_id = window->GetLocalSurfaceId();

  EXPECT_TRUE(ExecJs(primary_main_frame_host(), R"(
    const iframe = document.getElementById('test_iframe');
    iframe.style.left = '150px';
    iframe.style.top = '100px';
  )"));

  const gfx::Rect expected_bounds = gfx::Rect(270, 220, 50, 50) + root_offset;
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return RectsNear(expected_bounds, window->GetBounds(), 1);
  })) << "Expected "
      << expected_bounds.ToString() << ", got "
      << window->GetBounds().ToString();
  EXPECT_EQ(initial_surface_id, window->GetLocalSurfaceId());
}

// Verifies that a surface requested from an OOPIF stays anchored to it when the
// zoom level changes. Both the OOPIF and the element within it move, and the
// OOPIF's renderer can send its new bounds before the browser knows the OOPIF's
// new position.
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       SubframeSurfaceFollowsZoomChange) {
  GURL url(embedded_test_server()->GetURL("a.com", "/unbounded_subframe.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));
  RenderFrameHost* iframe = ChildFrameAt(primary_main_frame_host(), 0);
  ASSERT_TRUE(iframe);
  EXPECT_TRUE(WaitForLoadStop(web_contents()));
  WaitForHitTestData(iframe);

  EXPECT_TRUE(ExecJs(iframe, "window.openUnbounded()"));
  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  MainThreadFrameObserver(iframe->GetRenderWidgetHost()).Wait();

  RenderWidgetHostViewBase* root_view = static_cast<RenderWidgetHostViewBase*>(
      primary_main_frame_host()->GetRenderWidgetHost()->GetView());
  const gfx::Vector2d root_offset =
      root_view->GetViewBounds().OffsetFromOrigin();
  const gfx::Rect initial_expected = gfx::Rect(170, 170, 50, 50) + root_offset;
  EXPECT_TRUE(RectsNear(initial_expected, window->GetBounds(), 1))
      << "Expected " << initial_expected.ToString() << ", got "
      << window->GetBounds().ToString();
  const viz::LocalSurfaceId initial_surface_id = window->GetLocalSurfaceId();

  HostZoomMap::SetZoomLevel(web_contents(), blink::ZoomFactorToZoomLevel(1.5));

  // At 150%, the iframe is at (75, 75) and the element at (180, 180) within
  // it, and the element is 75x75.
  const gfx::Rect expected_bounds = gfx::Rect(255, 255, 75, 75) + root_offset;
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return RectsNear(expected_bounds, window->GetBounds(), 1);
  })) << "Expected "
      << expected_bounds.ToString() << ", got "
      << window->GetBounds().ToString();
  // The resize is embedded from a child LocalSurfaceId once the renderer's
  // resized surface activates, which can be after the window is resized.
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return window->GetLocalSurfaceId() != initial_surface_id; }));
}

// Verifies that changing `page_scale_factor` in VisualProperties causes the
// OOPIF renderer to redraw at the scaled pixel size and allocate a child
// LocalSurfaceId without forcing a new parent LocalSurfaceId on pure moves.
IN_PROC_BROWSER_TEST_P(
    UnboundedElementBrowserTest,
    SubframeUpdateBoundsAllocatesSurfaceIdOnPageScaleChange) {
  GURL url(embedded_test_server()->GetURL("a.com", "/unbounded_subframe.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));
  RenderFrameHost* iframe = ChildFrameAt(primary_main_frame_host(), 0);
  ASSERT_TRUE(iframe);
  EXPECT_TRUE(WaitForLoadStop(web_contents()));
  WaitForHitTestData(iframe);

  auto* iframe_rwh =
      static_cast<RenderWidgetHostImpl*>(iframe->GetRenderWidgetHost());
  ASSERT_TRUE(iframe_rwh);
  ASSERT_TRUE(iframe_rwh->GetView());
  if (!static_cast<RenderWidgetHostViewBase*>(iframe_rwh->GetView())
           ->IsRenderWidgetHostViewChildFrame()) {
    GTEST_SKIP();
  }

  EXPECT_TRUE(ExecJs(iframe, "window.openUnbounded()"));
  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  UnboundedSurfaceHostImpl* host = GetActiveHost();
  ASSERT_TRUE(host);
  MainThreadFrameObserver(iframe_rwh).Wait();

  const viz::LocalSurfaceId initial_surface_id = window->GetLocalSurfaceId();
  EXPECT_TRUE(initial_surface_id.is_valid());
  const blink::VisualProperties initial_props =
      iframe_rwh->GetVisualProperties();

  // Pure move at the same scale preserves LocalSurfaceId.
  host->UpdateBounds(gfx::Rect(130, 130, 50, 50), gfx::Insets());
  EXPECT_EQ(initial_surface_id, window->GetLocalSurfaceId());

  // Sending a new `page_scale_factor` causes the OOPIF renderer to submit an
  // unbounded frame at the new scaled pixel size, allocating a child
  // LocalSurfaceId embedded via OnFirstSurfaceActivation().
  iframe_rwh->SetVisualPropertiesFromParentFrame(
      /*page_scale_factor=*/2.0f, initial_props.compositing_scale_factor,
      /*is_pinch_gesture_active=*/false,
      initial_props.visible_viewport_size_device_px,
      initial_props.compositor_viewport_pixel_rect,
      initial_props.root_widget_viewport_segments);
  iframe_rwh->SynchronizeVisualPropertiesIgnoringPendingAck();
  EXPECT_TRUE(base::test::RunUntil([&]() {
    const viz::LocalSurfaceId new_id = window->GetLocalSurfaceId();
    return new_id.is_valid() &&
           new_id.embed_token() == initial_surface_id.embed_token() &&
           new_id.parent_sequence_number() ==
               initial_surface_id.parent_sequence_number() &&
           new_id.child_sequence_number() >
               initial_surface_id.child_sequence_number();
  }));
}

// Verifies that when an unbounded element is positioned outside the subframe's
// `DocumentRect()` (because `overflow: hidden` clamps `DocumentRect()` to the
// 100x100 viewport), hit tests with `HitTestRequest::kIgnoreClipping` (such as
// mouse moves during active mouse capture) still use `InfiniteIntRect()` and
// reach the unbounded element.
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       SubframeInputEventRoutingIgnoreClipping) {
  GURL url(embedded_test_server()->GetURL(
      "a.com", GetParam() ? "/unbounded_subframe.html"
                          : "/unbounded_subframe.html?same_origin"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  RenderFrameHost* iframe = ChildFrameAt(primary_main_frame_host(), 0);
  ASSERT_TRUE(iframe);
  EXPECT_TRUE(WaitForLoadStop(web_contents()));
  WaitForHitTestData(iframe);

  // Clamp the iframe's `DocumentRect()` to its 100x100 viewport so the
  // unbounded element at (120, 120) lies outside `DocumentRect()`.
  EXPECT_TRUE(ExecJs(
      iframe,
      "document.documentElement.style.cssText = 'width:100%; height:100%; "
      "overflow:hidden;';"
      "document.body.style.cssText = 'margin:0; width:100%; height:100%; "
      "overflow:hidden;';"));

  RenderWidgetHostViewBase* child_view =
      static_cast<RenderFrameHostImpl*>(iframe)
          ->GetRenderWidgetHost()
          ->GetView();
  ASSERT_TRUE(child_view);

  EXPECT_TRUE(ExecJs(iframe, "window.openUnbounded()"));

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  MainThreadFrameObserver frame_observer(iframe->GetRenderWidgetHost());
  frame_observer.Wait();

  gfx::Rect popup_bounds = window->GetBounds();
  gfx::Point screen_point = popup_bounds.CenterPoint();

  double btn_center_x =
      EvalJs(iframe,
             "(() => {"
             "  const r = "
             "document.getElementById('flyout_btn').getBoundingClientRect();"
             "  return r.left + r.width / 2;"
             "})()")
          .ExtractDouble();
  double btn_center_y =
      EvalJs(iframe,
             "(() => {"
             "  const r = "
             "document.getElementById('flyout_btn').getBoundingClientRect();"
             "  return r.top + r.height / 2;"
             "})()")
          .ExtractDouble();

  // Press left mouse button down to initiate mouse capture, then send a
  // dragged mouse move (`kLeftButtonDown`), which triggers hit testing with
  // `HitTestRequest::kIgnoreClipping`.
  blink::WebMouseEvent down_event = blink::SyntheticWebMouseEventBuilder::Build(
      blink::WebInputEvent::Type::kMouseDown, screen_point.x(),
      screen_point.y(), blink::WebInputEvent::kLeftButtonDown);
  down_event.button = blink::WebMouseEvent::Button::kLeft;
  down_event.click_count = 1;
  down_event.SetPositionInScreen(screen_point.x(), screen_point.y());
  window->RouteMouseEvent(down_event);

  blink::WebMouseEvent drag_event = blink::SyntheticWebMouseEventBuilder::Build(
      blink::WebInputEvent::Type::kMouseMove, screen_point.x() + 5,
      screen_point.y() + 5, blink::WebInputEvent::kLeftButtonDown);
  drag_event.button = blink::WebMouseEvent::Button::kLeft;
  drag_event.SetPositionInScreen(screen_point.x() + 5, screen_point.y() + 5);
  window->RouteMouseEvent(drag_event);
  RunUntilInputProcessed(iframe->GetRenderWidgetHost());

  EXPECT_NEAR(btn_center_x + 5,
              EvalJs(iframe, "window.__mouse_x").ExtractDouble(), 1.0);
  EXPECT_NEAR(btn_center_y + 5,
              EvalJs(iframe, "window.__mouse_y").ExtractDouble(), 1.0);

  blink::WebMouseEvent up_event = blink::SyntheticWebMouseEventBuilder::Build(
      blink::WebInputEvent::Type::kMouseUp, screen_point.x() + 5,
      screen_point.y() + 5, 0);
  up_event.button = blink::WebMouseEvent::Button::kLeft;
  up_event.click_count = 1;
  up_event.SetPositionInScreen(screen_point.x() + 5, screen_point.y() + 5);
  window->RouteMouseEvent(up_event);
  RunUntilInputProcessed(iframe->GetRenderWidgetHost());

  EXPECT_TRUE(EvalJs(iframe, "window.__clicked").ExtractBool());
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       SubframeScrollableUnboundedElement) {
  if (!GetParam()) {
    // Same-origin subframes share the root view and compositor. Scrolling over
    // parent-level occluders is a compositor scroll hit-testing limitation
    // tracked separately (see go/same-origin-iframe-unbounded);
    // RenderWidgetHostViewChildFrame is only exercised in OOPIF mode.
    GTEST_SKIP();
  }

  GURL url(embedded_test_server()->GetURL(
      "a.com", GetParam() ? "/unbounded_subframe.html"
                          : "/unbounded_subframe.html?same_origin"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  RenderFrameHost* iframe = ChildFrameAt(primary_main_frame_host(), 0);
  ASSERT_TRUE(iframe);
  EXPECT_TRUE(WaitForLoadStop(web_contents()));
  WaitForHitTestData(iframe);

  std::string script = R"(
    document.body.innerHTML = `
      <div id="scroller" style="width:150px; height:100px; position:absolute;
           top:120px; left:120px; overflow-y:scroll;" unbounded>
        <div style="height:600px;">Scroller content</div>
      </div>
    `;
    document.getElementById('scroller').showUnboundedElement();
  )";
  EXPECT_TRUE(ExecJs(iframe, script));

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  MainThreadFrameObserver frame_observer(iframe->GetRenderWidgetHost());
  frame_observer.Wait();

  blink::WebMouseWheelEvent event(blink::WebInputEvent::Type::kMouseWheel,
                                  blink::WebInputEvent::kNoModifiers,
                                  base::TimeTicks::Now());
  event.button = blink::WebMouseEvent::Button::kNoButton;
  gfx::Rect popup_bounds = window->GetBounds();
  const int kMouseOffsetX = 25;
  const int kMouseOffsetY = 25;
  event.SetPositionInWidget(kMouseOffsetX, kMouseOffsetY);
  event.SetPositionInScreen(popup_bounds.x() + kMouseOffsetX,
                            popup_bounds.y() + kMouseOffsetY);
  event.delta_y = -50.0f;
  event.wheel_ticks_y = -1.0f;

  window->RouteMouseWheelEvent(event);
  RunUntilInputProcessed(iframe->GetRenderWidgetHost());

  double initial_scroll = 0.0;
  EXPECT_TRUE(base::test::RunUntil([&]() {
    initial_scroll =
        EvalJs(iframe, "document.getElementById('scroller').scrollTop")
            .ExtractDouble();
    return initial_scroll > 0.0;
  }));

  // Route a second wheel tick to verify multi-tick wheel scrolling.
  event.SetTimeStamp(base::TimeTicks::Now());
  window->RouteMouseWheelEvent(event);
  RunUntilInputProcessed(iframe->GetRenderWidgetHost());

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return EvalJs(iframe, "document.getElementById('scroller').scrollTop")
               .ExtractDouble() > initial_scroll;
  }));
}

// Verifies that mouse move and click events dispatched through
// RenderWidgetHostInputEventRouter (the path used on Android where the
// SurfaceControl has no OS input channel) are routed to a cross-site iframe's
// unbounded element even outside the iframe's bounds, and that clicking outside
// the unbounded surface dismisses it.
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       SubframeClickOutsideIframeViaInputEventRouter) {
  GURL url(embedded_test_server()->GetURL("a.com", "/unbounded_subframe.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  RenderFrameHost* iframe = ChildFrameAt(primary_main_frame_host(), 0);
  ASSERT_TRUE(iframe);
  EXPECT_TRUE(WaitForLoadStop(web_contents()));
  WaitForHitTestData(iframe);

  ASSERT_TRUE(iframe->IsCrossProcessSubframe());
  EXPECT_TRUE(ExecJs(iframe, "window.openUnbounded()"));

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  base::WeakPtr<UnboundedSurfaceWindow> weak_window = window->GetWeakPtr();
  MainThreadFrameObserver(iframe->GetRenderWidgetHost()).Wait();

  // The iframe is at (50, 50) with size 100x100; the unbounded element is at
  // (170, 170) with size 50x50 in root coordinates (completely outside the
  // iframe, over `#background_occluder` in the main frame).
  SimulateMouseEvent(web_contents(), blink::WebInputEvent::Type::kMouseMove,
                     gfx::Point(195, 195));
  RunUntilInputProcessed(iframe->GetRenderWidgetHost());
  EXPECT_EQ(145, EvalJs(iframe, "window.__mouse_x").ExtractDouble());
  EXPECT_EQ(145, EvalJs(iframe, "window.__mouse_y").ExtractDouble());

  RenderWidgetHostViewBase* root_view =
      primary_main_frame_host()->GetRenderWidgetHost()->GetView();
  ASSERT_TRUE(root_view);

  SimulateMouseClickAt(web_contents(), 0, blink::WebMouseEvent::Button::kLeft,
                       gfx::Point(195, 195));
  RunUntilInputProcessed(iframe->GetRenderWidgetHost());
  EXPECT_TRUE(EvalJs(iframe, "window.__clicked").ExtractBool());
  EXPECT_FALSE(
      root_view->unbounded_surface_controller().TakeDismissCalledForTesting());
  EXPECT_TRUE(weak_window);

  // Clicking on the exact top-left boundary of the unbounded surface must not
  // spuriously dismiss due to root -> child -> root coordinate round-trip.
  SimulateMouseClickAt(web_contents(), 0, blink::WebMouseEvent::Button::kLeft,
                       gfx::Point(170, 170));
  RunUntilInputProcessed(iframe->GetRenderWidgetHost());
  EXPECT_FALSE(
      root_view->unbounded_surface_controller().TakeDismissCalledForTesting());
  EXPECT_TRUE(weak_window);

  // Clicking outside the unbounded surface dismisses it.
  SimulateMouseClickAt(web_contents(), 0, blink::WebMouseEvent::Button::kLeft,
                       gfx::Point(10, 10));
  EXPECT_TRUE(base::test::RunUntil([&]() { return !weak_window; }));
}

// Verifies that touch and synthesized tap gestures on a cross-site iframe's
// unbounded element outside the iframe's bounds route to the iframe, and that
// touching outside the unbounded surface dismisses it.
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       SubframeTouchAndTapOutsideIframe) {
  GURL url(embedded_test_server()->GetURL("a.com", "/unbounded_subframe.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  RenderFrameHost* iframe = ChildFrameAt(primary_main_frame_host(), 0);
  ASSERT_TRUE(iframe);
  EXPECT_TRUE(WaitForLoadStop(web_contents()));
  WaitForHitTestData(iframe);

  ASSERT_TRUE(iframe->IsCrossProcessSubframe());
  EXPECT_TRUE(ExecJs(iframe, R"(
    window.__touched = false;
    document.getElementById('flyout_btn').addEventListener('touchstart', () => {
      window.__touched = true;
    });
    window.openUnbounded();
  )"));

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  base::WeakPtr<UnboundedSurfaceWindow> weak_window = window->GetWeakPtr();
  MainThreadFrameObserver(iframe->GetRenderWidgetHost()).Wait();

  RenderWidgetHostImpl* root_host =
      primary_main_frame_host()->GetRenderWidgetHost();
  RenderWidgetHostViewBase* root_view = root_host->GetView()->GetRootView();
  if (!root_view) {
    root_view = root_host->GetView();
  }
  ASSERT_TRUE(root_view);
  std::unique_ptr<SyntheticGestureTarget> synthetic_gesture_target =
      root_view->CreateSyntheticGestureTarget();
  std::unique_ptr<SyntheticPointerDriver> pointer_driver =
      SyntheticPointerDriver::Create(
          content::mojom::GestureSourceType::kTouchInput,
          /*from_devtools_debugger=*/false);

  // Tap at root (195, 195), inside the unbounded element but outside the
  // iframe's (50, 50)-(150, 150) bounds.
  pointer_driver->Press(195, 195, 0,
                        SyntheticPointerActionParams::Button::LEFT);
  pointer_driver->DispatchEvent(synthetic_gesture_target.get(),
                                base::TimeTicks::Now());
  pointer_driver->Release(0, SyntheticPointerActionParams::Button::LEFT);
  pointer_driver->DispatchEvent(synthetic_gesture_target.get(),
                                base::TimeTicks::Now());
  RunUntilInputProcessed(iframe->GetRenderWidgetHost());

  EXPECT_TRUE(EvalJs(iframe, "window.__touched").ExtractBool());
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return EvalJs(iframe, "window.__clicked").ExtractBool(); }));
  EXPECT_FALSE(
      root_view->unbounded_surface_controller().TakeDismissCalledForTesting());
  EXPECT_TRUE(weak_window);

  // A secondary finger landing outside while finger 0 is active inside must not
  // dismiss the surface mid-sequence.
  pointer_driver->Press(195, 195, 0,
                        SyntheticPointerActionParams::Button::LEFT);
  pointer_driver->DispatchEvent(synthetic_gesture_target.get(),
                                base::TimeTicks::Now());
  pointer_driver->Press(10, 10, 1, SyntheticPointerActionParams::Button::LEFT);
  pointer_driver->DispatchEvent(synthetic_gesture_target.get(),
                                base::TimeTicks::Now());
  RunUntilInputProcessed(root_host);
  RunUntilInputProcessed(iframe->GetRenderWidgetHost());
  EXPECT_FALSE(
      root_view->unbounded_surface_controller().TakeDismissCalledForTesting());
  EXPECT_TRUE(weak_window);

  pointer_driver->Cancel(1, SyntheticPointerActionParams::Button::LEFT);
  pointer_driver->Cancel(0, SyntheticPointerActionParams::Button::LEFT);
  pointer_driver->DispatchEvent(synthetic_gesture_target.get(),
                                base::TimeTicks::Now());
  RunUntilInputProcessed(root_host);
  EXPECT_FALSE(
      root_view->unbounded_surface_controller().TakeDismissCalledForTesting());
  EXPECT_TRUE(weak_window);

  // Tap outside the unbounded surface to dismiss it.
  pointer_driver->Press(10, 10, 0, SyntheticPointerActionParams::Button::LEFT);
  pointer_driver->DispatchEvent(synthetic_gesture_target.get(),
                                base::TimeTicks::Now());
  pointer_driver->Release(0, SyntheticPointerActionParams::Button::LEFT);
  pointer_driver->DispatchEvent(synthetic_gesture_target.get(),
                                base::TimeTicks::Now());
  RunUntilInputProcessed(root_host);
  EXPECT_TRUE(base::test::RunUntil([&]() { return !weak_window; }));
}

// Verifies that mouse wheel events dispatched through
// RenderWidgetHostInputEventRouter over a cross-site iframe's unbounded element
// outside the iframe's bounds scroll the iframe's scroller.
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       SubframeMouseWheelOutsideIframeViaInputEventRouter) {
  GURL url(embedded_test_server()->GetURL("a.com", "/unbounded_subframe.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  RenderFrameHost* iframe = ChildFrameAt(primary_main_frame_host(), 0);
  ASSERT_TRUE(iframe);
  EXPECT_TRUE(WaitForLoadStop(web_contents()));
  WaitForHitTestData(iframe);
  ASSERT_TRUE(iframe->IsCrossProcessSubframe());

  std::string script = R"(
    document.body.innerHTML = `
      <div id="scroller" style="width:150px; height:100px; position:absolute;
           top:120px; left:120px; overflow-y:scroll;" unbounded>
        <div style="height:600px;">Scroller content</div>
      </div>
    `;
    document.getElementById('scroller').showUnboundedElement();
  )";
  EXPECT_TRUE(ExecJs(iframe, script));

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  MainThreadFrameObserver(iframe->GetRenderWidgetHost()).Wait();

  auto* root_view = static_cast<RenderWidgetHostViewBase*>(
      primary_main_frame_host()->GetRenderWidgetHost()->GetView());
  blink::WebMouseWheelEvent wheel_event(blink::WebInputEvent::Type::kMouseWheel,
                                        blink::WebInputEvent::kNoModifiers,
                                        base::TimeTicks::Now());
  wheel_event.button = blink::WebMouseEvent::Button::kNoButton;
  wheel_event.SetPositionInWidget(195, 195);
  wheel_event.SetPositionInScreen(195 + root_view->GetViewBounds().x(),
                                  195 + root_view->GetViewBounds().y());
  wheel_event.delta_y = -50.0f;
  wheel_event.wheel_ticks_y = -1.0f;
  wheel_event.phase = blink::WebMouseWheelEvent::kPhaseBegan;

  web_contents()->GetInputEventRouter()->RouteMouseWheelEvent(
      root_view, &wheel_event, ui::LatencyInfo());
  RunUntilInputProcessed(iframe->GetRenderWidgetHost());

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return EvalJs(iframe, "document.getElementById('scroller').scrollTop")
               .ExtractDouble() > 0.0;
  }));
}

// Verifies that light-dismiss hit-testing compares against root-view-relative
// coordinates rather than raw screen coordinates, so platforms where
// `PositionInScreen()` includes window/top-controls offsets not reflected in
// `GetViewBounds()` (such as Android/Clank) do not spuriously dismiss on clicks
// inside the unbounded surface.
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       MouseDownWithOffsetPositionInScreenDoesNotDismiss) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    document.body.style.margin = '0';
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <div id="target" style="width:50px; height:50px;" unbounded></div>
    `;
    const target = document.getElementById('target');
    target.addEventListener('mousedown', () => { window.__mousedown = true; });
    target.showUnboundedElement();
  )";
  ASSERT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  base::WeakPtr<UnboundedSurfaceWindow> weak_window = window->GetWeakPtr();

  auto* root_view = static_cast<RenderWidgetHostViewBase*>(
      primary_main_frame_host()->GetRenderWidgetHost()->GetView());
  blink::WebMouseEvent inside_event(blink::WebInputEvent::Type::kMouseDown,
                                    blink::WebInputEvent::kLeftButtonDown,
                                    base::TimeTicks::Now());
  inside_event.button = blink::WebMouseEvent::Button::kLeft;
  inside_event.click_count = 1;
  inside_event.SetPositionInWidget(25, 25);
  // Simulate Android's raw screen coordinates shifted by caption bar + top
  // controls height (e.g. 50px + 193px = 243px).
  inside_event.SetPositionInScreen(25, 25 + 243);
  web_contents()->GetInputEventRouter()->RouteMouseEvent(
      root_view, &inside_event, ui::LatencyInfo());
  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());

  EXPECT_TRUE(
      EvalJs(primary_main_frame_host(), "window.__mousedown").ExtractBool());
  EXPECT_FALSE(
      root_view->unbounded_surface_controller().TakeDismissCalledForTesting());
  EXPECT_TRUE(weak_window);

  // Clicking outside the unbounded element still dismisses even with offset
  // PositionInScreen().
  blink::WebMouseEvent outside_event(blink::WebInputEvent::Type::kMouseDown,
                                     blink::WebInputEvent::kLeftButtonDown,
                                     base::TimeTicks::Now());
  outside_event.button = blink::WebMouseEvent::Button::kLeft;
  outside_event.click_count = 1;
  outside_event.SetPositionInWidget(200, 200);
  outside_event.SetPositionInScreen(200, 200 + 243);
  web_contents()->GetInputEventRouter()->RouteMouseEvent(
      root_view, &outside_event, ui::LatencyInfo());
  EXPECT_TRUE(base::test::RunUntil([&]() { return !weak_window; }));
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest, DynamicBoundsSync) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <div id="child" style="width:100px; height:100px; position:absolute;
           top:0; left:0;" unbounded></div>
    `;
    const div = document.getElementById('child');
    div.showUnboundedElement();
  )";

  EXPECT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window =
      primary_main_frame_host()->GetUnboundedSurfaceWindow();
  ASSERT_TRUE(window);

  // Verify initial bounds
  {
    gfx::Rect bounds = window->GetBounds();
    EXPECT_EQ(100, bounds.width());
    EXPECT_EQ(100, bounds.height());
  }

  // Update style properties to trigger bounds update
  std::string update_script = R"(
    const div = document.getElementById('child');
    div.style.width = '150px';
    div.style.height = '200px';
    div.style.left = '50px';
    div.style.top = '50px';
  )";
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), update_script));

  // Allow layout and pre-paint to propagate the new bounds to the browser
  std::ignore = EvalJs(primary_main_frame_host(),
                       "new Promise(r => requestAnimationFrame(() => "
                       "requestAnimationFrame(r)))");

  // Verify updated bounds
  {
    gfx::Rect bounds = window->GetBounds();
    EXPECT_EQ(150, bounds.width());
    EXPECT_EQ(200, bounds.height());
  }
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       ResizeEmbedsChildLocalSurfaceId) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <div id="child" style="width:100px; height:100px; position:absolute;
           top:10px; left:10px; background:green;" unbounded></div>
    `;
    document.getElementById('child').showUnboundedElement();
  )";
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  EXPECT_EQ(gfx::Size(100, 100), window->GetBounds().size());
  const viz::LocalSurfaceId initial_id = window->GetLocalSurfaceId();
  ASSERT_TRUE(initial_id.is_valid());

  // Grow within viewport bounds so the browser does not constrain the size.
  std::string resize_script = R"(
    const div = document.getElementById('child');
    div.style.width = '150px';
    div.style.height = '200px';
  )";
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), resize_script));

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return window->GetBounds().size() == gfx::Size(150, 200) &&
           window->GetLocalSurfaceId().child_sequence_number() >
               initial_id.child_sequence_number();
  }));

  const viz::LocalSurfaceId resized_id = window->GetLocalSurfaceId();
  EXPECT_EQ(initial_id.embed_token(), resized_id.embed_token());
  EXPECT_EQ(initial_id.parent_sequence_number(),
            resized_id.parent_sequence_number());

  // Browser constraints only clip the surface, so they don't allocate a new
  // LocalSurfaceId, even when they change the window size.
  ASSERT_TRUE(GetActiveHost());
  GetActiveHost()->UpdateBounds(gfx::Rect(-1000, -1000, 10000, 10000),
                                gfx::Insets());
  const gfx::Size constrained_size = window->GetBounds().size();
  EXPECT_NE(gfx::Size(150, 200), constrained_size);
  EXPECT_NE(gfx::Size(10000, 10000), constrained_size);
  EXPECT_EQ(resized_id, window->GetLocalSurfaceId());

  GetActiveHost()->UpdateBounds(gfx::Rect(20, 20, 10000, 10000), gfx::Insets());
  EXPECT_NE(constrained_size, window->GetBounds().size());
  EXPECT_EQ(resized_id, window->GetLocalSurfaceId());
}

// Under TreesInViz, the frame sink in Viz starts over from the last id that the
// renderer was given when the renderer's LayerContext is re-created. That id
// doesn't have the child ids that the window embedded since.
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       StaleChildSurfaceStartsNewAllocationGroup) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <div id="child" style="width:100px; height:100px; position:absolute;
           top:10px; left:10px; background:green;" unbounded></div>
    `;
    document.getElementById('child').showUnboundedElement();
  )";
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  const viz::LocalSurfaceId initial_id = window->GetLocalSurfaceId();

  // Resize, so that the window embeds a child id.
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), R"(
    document.getElementById('child').style.width = '150px';
    document.getElementById('child').style.height = '200px';
  )"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return window->GetBounds().size() == gfx::Size(150, 200) &&
           window->GetLocalSurfaceId().child_sequence_number() >
               initial_id.child_sequence_number();
  })) << window->GetBounds().ToString()
      << ", " << window->GetLocalSurfaceId();
  const viz::LocalSurfaceId embedded_id = window->GetLocalSurfaceId();
  ASSERT_EQ(initial_id.parent_sequence_number(),
            embedded_id.parent_sequence_number());

  // A surface activates under the id that the renderer was given.
  static_cast<viz::mojom::FrameSinkManagerClient*>(GetHostFrameSinkManager())
      ->OnFirstSurfaceActivation(
          viz::SurfaceInfo(viz::SurfaceId(window->GetFrameSinkId(), initial_id),
                           1.f, gfx::Size(150, 200)));
  const viz::LocalSurfaceId new_id = window->GetLocalSurfaceId();
  if (!GetParam()) {
    // Without TreesInViz the renderer's ids don't go back, and surfaces that
    // aren't newer are ignored.
    EXPECT_EQ(embedded_id, new_id);
    return;
  }
  EXPECT_NE(embedded_id.embed_token(), new_id.embed_token());
  EXPECT_GT(new_id.parent_sequence_number(),
            embedded_id.parent_sequence_number());
  EXPECT_EQ(embedded_id.child_sequence_number(),
            new_id.child_sequence_number());

  // The renderer is told about the new id. Its first frame under that id may
  // already have the next size, which doesn't take a child id, so resize
  // twice: the second size needs a child id, and that is only embedded if it
  // is in the new allocation group.
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), R"(
    document.getElementById('child').style.width = '180px';
    document.getElementById('child').style.height = '220px';
  )"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return window->GetBounds().size() == gfx::Size(180, 220);
  })) << window->GetBounds().ToString()
      << ", " << window->GetLocalSurfaceId();
  WaitForFrameReady();
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), R"(
    document.getElementById('child').style.width = '200px';
    document.getElementById('child').style.height = '240px';
  )"));
  EXPECT_TRUE(base::test::RunUntil([&]() {
    const viz::LocalSurfaceId id = window->GetLocalSurfaceId();
    return window->GetBounds().size() == gfx::Size(200, 240) &&
           id.embed_token() == new_id.embed_token() &&
           id.child_sequence_number() > new_id.child_sequence_number();
  })) << window->GetBounds().ToString()
      << ", " << window->GetLocalSurfaceId() << ", expected a child id of "
      << new_id;
}

#if defined(USE_AURA)
// The renderer resends its bounds after a device scale factor change, and the
// window allocates a new parent LocalSurfaceId when it gets them at a new scale
// factor.
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       DeviceScaleFactorChangeAllocatesParentLocalSurfaceId) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <div id="child" style="width:100px; height:100px; position:absolute;
           top:10px; left:10px; background:green;" unbounded></div>
    `;
    document.getElementById('child').showUnboundedElement();
  )";
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  ASSERT_TRUE(GetActiveHost());
  aura::Window* native_window = window->GetNativeWindow();
  ASSERT_TRUE(native_window);
  const gfx::Rect bounds = window->GetBounds();
  const viz::LocalSurfaceId initial_id = window->GetLocalSurfaceId();

  // Unchanged bounds at the same scale factor keep the id.
  GetActiveHost()->UpdateBounds(gfx::Rect(10, 10, 100, 100), gfx::Insets());
  EXPECT_EQ(bounds, window->GetBounds());
  EXPECT_EQ(initial_id, window->GetLocalSurfaceId());

  // The window doesn't allocate an id on its own when the scale factor
  // changes, only when it gets the bounds that the renderer resends.
  native_window->layer()->OnDeviceScaleFactorChanged(
      2 * native_window->layer()->device_scale_factor());
  EXPECT_EQ(initial_id, window->GetLocalSurfaceId());
  GetActiveHost()->UpdateBounds(gfx::Rect(10, 10, 100, 100), gfx::Insets());
  EXPECT_EQ(bounds, window->GetBounds());
  const viz::LocalSurfaceId new_id = window->GetLocalSurfaceId();
  EXPECT_EQ(initial_id.embed_token(), new_id.embed_token());
  EXPECT_GT(new_id.parent_sequence_number(),
            initial_id.parent_sequence_number());

  // Further bounds at that scale factor keep the new id.
  GetActiveHost()->UpdateBounds(gfx::Rect(10, 10, 100, 100), gfx::Insets());
  EXPECT_EQ(new_id, window->GetLocalSurfaceId());
}
#endif  // defined(USE_AURA)

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest, NestedOutOfFlowBoundsSync) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <div id="parent" unbounded
           style="width:100px; height:100px; position:relative;">
        <div id="child" style="width:100px; height:100px; position:absolute;
             top:0; left:100px; z-index:1; display:none;"></div>
        <div id="hidden_container" style="visibility:hidden; display:none;">
          <div id="visible_grandchild"
               style="width:100px; height:100px; position:absolute;
               top:0; left:200px; visibility:visible;"></div>
        </div>
        <div id="hidden_descendant"
             style="width:100px; height:100px; position:absolute;
             top:0; left:300px; visibility:hidden; display:none;"></div>
      </div>
    `;
    const parent = document.getElementById('parent');
    parent.showUnboundedElement();
  )";

  EXPECT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window =
      primary_main_frame_host()->GetUnboundedSurfaceWindow();
  ASSERT_TRUE(window);

  // Initial bounds should only be parent (100x100)
  {
    gfx::Rect bounds = window->GetBounds();
    EXPECT_EQ(100, bounds.width());
    EXPECT_EQ(100, bounds.height());
  }

  // Show nested out-of-flow child
  std::string update_script = R"(
    document.getElementById('child').style.display = 'block';
  )";
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), update_script));

  std::ignore = EvalJs(primary_main_frame_host(),
                       "new Promise(r => requestAnimationFrame(() => "
                       "requestAnimationFrame(r)))");

  {
    gfx::Rect bounds = window->GetBounds();
    EXPECT_EQ(200, bounds.width());
    EXPECT_EQ(100, bounds.height());
  }

  // Show hidden_container with visible_grandchild. Grandchild should expand
  // bounds even though its intermediate parent is visibility:hidden.
  std::string grandchild_script = R"(
    document.getElementById('hidden_container').style.display = 'block';
  )";
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), grandchild_script));

  std::ignore = EvalJs(primary_main_frame_host(),
                       "new Promise(r => requestAnimationFrame(() => "
                       "requestAnimationFrame(r)))");

  {
    gfx::Rect bounds = window->GetBounds();
    EXPECT_EQ(300, bounds.width());
    EXPECT_EQ(100, bounds.height());
  }

  // Show hidden_descendant while it still has visibility:hidden. Bounds
  // should NOT expand.
  std::string hidden_script = R"(
    document.getElementById('hidden_descendant').style.display = 'block';
  )";
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), hidden_script));

  std::ignore = EvalJs(primary_main_frame_host(),
                       "new Promise(r => requestAnimationFrame(() => "
                       "requestAnimationFrame(r)))");

  {
    gfx::Rect bounds = window->GetBounds();
    EXPECT_EQ(300, bounds.width());
    EXPECT_EQ(100, bounds.height());
  }

  // Make hidden_descendant visible. Now bounds should expand.
  std::string make_visible_script = R"(
    document.getElementById('hidden_descendant').style.visibility = 'visible';
  )";
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), make_visible_script));

  std::ignore = EvalJs(primary_main_frame_host(),
                       "new Promise(r => requestAnimationFrame(() => "
                       "requestAnimationFrame(r)))");

  {
    gfx::Rect bounds = window->GetBounds();
    EXPECT_EQ(400, bounds.width());
    EXPECT_EQ(100, bounds.height());
  }
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       NestedChildBoundsExpansionTriggersRedraw) {
#if BUILDFLAG(IS_OZONE)
  if (ui::OzonePlatform::RunningOnWaylandForTest()) {
    // TODO(crbug.com/523970924): Flaky/failing on
    // linux-wayland-mutter-rel-tests.
    GTEST_SKIP();
  }
#endif

  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <div id="parent" style="display:flex; width:100px; height:100px;"
           unbounded>
        <div style="width:100px; height:100px; flex-shrink:0;"></div>
        <div id="child" style="width:100px; height:100px; flex-shrink:0;
             display:none;"></div>
      </div>
    `;
    const parent = document.getElementById('parent');
    parent.showUnboundedElement().then(() => "OK", e => e.name);
  )";
  EXPECT_EQ("OK", EvalJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window =
      primary_main_frame_host()->GetUnboundedSurfaceWindow();
  ASSERT_TRUE(window);

  // Initial bounds should only be parent (100x100)
  {
    gfx::Rect bounds = window->GetBounds();
    EXPECT_EQ(100, bounds.width());
    EXPECT_EQ(100, bounds.height());
  }

  // Show child
  std::string update_script = R"(
    document.getElementById('child').style.display = 'block';
  )";
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), update_script));

  std::ignore = EvalJs(primary_main_frame_host(),
                       "new Promise(r => requestAnimationFrame(() => "
                       "requestAnimationFrame(r)))");

  EXPECT_EQ(200, window->GetBounds().width());
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       AnimatedChildWithBoxShadowSubmitsFrame) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <style>
        @keyframes fadeIn { from { opacity: 0; } to { opacity: 1; } }
        .submenu {
          display: none;
          width: 100px;
          height: 100px;
        }
        .submenu.is-open {
          display: block;
          animation: fadeIn 0.2s ease-in-out;
          box-shadow: 0 14px 28px rgba(0, 0, 0, 0.22);
        }
      </style>
      <div id="parent" style="display:flex; width:100px; height:100px;"
           unbounded>
        <div style="width:100px; height:100px;"></div>
        <div id="child" class="submenu"></div>
      </div>
    `;
    const parent = document.getElementById('parent');
    parent.showUnboundedElement().then(() => "OK", e => e.name);
  )";
  EXPECT_EQ("OK", EvalJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window =
      primary_main_frame_host()->GetUnboundedSurfaceWindow();
  ASSERT_TRUE(window);

  std::string update_script = R"(
    document.getElementById('child').classList.add('is-open');
  )";
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), update_script));

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return window->GetBounds().width() > 100; }));

  // Force subsequent animation frame under the same LocalSurfaceId
  std::ignore = EvalJs(primary_main_frame_host(),
                       "new Promise(r => requestAnimationFrame(() => "
                       "requestAnimationFrame(r)))");

  base::test::TestFuture<const content::CopyFromSurfaceResult&> future_result;
  window->CopyFromSurface(gfx::Rect(), window->GetBounds().size(),
                          base::TimeDelta(), future_result.GetCallback());
  auto result = future_result.Take();
  EXPECT_TRUE(result.has_value());
  if (result.has_value()) {
    EXPECT_FALSE(result.value().bitmap.drawsNothing());
  }
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       IframeDeletionDoesNotDismissUnboundedSurface) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <div id="target" unbounded></div>
      <iframe id="test_iframe" src="about:blank"></iframe>
    `;
    document.getElementById('target').showUnboundedElement();
  )";
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  EXPECT_TRUE(window->IsValid());

  // Remove the iframe and verify it doesn't dismiss the unbounded surface.
  EXPECT_TRUE(ExecJs(primary_main_frame_host(),
                     "document.getElementById('test_iframe').remove();"));
  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());
  EXPECT_TRUE(window->IsValid());
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       DoesNotStealFocusWhenOpened) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <div id="c">
        <input id="i">
      </div>
    `;
    const i = document.getElementById('i');
    const c = document.getElementById('c');
    i.focus();
    c.setAttribute('unbounded', '');
    c.showUnboundedElement();
  )";
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  EXPECT_TRUE(window->IsValid());

  SimulateKeyPress(web_contents(), ui::DomKey::FromCharacter('a'),
                   ui::DomCode::US_A, ui::VKEY_A, false, false, false, false);
  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());

  EXPECT_EQ("a", EvalJs(primary_main_frame_host(),
                        "document.getElementById('i').value"));
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest, CloseOnWindowFocusLost) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <div id="target" unbounded></div>
    `;
    document.getElementById('target').showUnboundedElement();
  )";
  ASSERT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  EXPECT_TRUE(window->IsValid());
  auto tracker = CreateDestructionTracker(*window);

  // Simulate the browser window losing focus.
  primary_main_frame_host()->GetRenderWidgetHost()->Blur();

  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());

  std::string get_style =
      "getComputedStyle(document.getElementById('target')).visibility";
  EXPECT_EQ("hidden", EvalJs(primary_main_frame_host(), get_style));

  WaitForDestruction(std::move(tracker));
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest, CloseOnTabHidden) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    document.body.innerHTML = `
      <div id="target" unbounded></div>
    `;
    document.getElementById('target').showUnboundedElement();
  )";
  ASSERT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  EXPECT_TRUE(window->IsValid());
  base::WeakPtr<UnboundedSurfaceWindow> weak_window = window->GetWeakPtr();

  // Simulate switching tabs: Blur() initiates dismissal and WasHidden() hides
  // the outgoing WebContents before a post-dismissal frame can be presented.
  primary_main_frame_host()->GetRenderWidgetHost()->Blur();
  HideWebContents();

  // The native window must be destroyed synchronously on WasHidden() rather
  // than waiting for the 10-second fallback timer.
  EXPECT_FALSE(weak_window);
  EXPECT_EQ(nullptr, primary_main_frame_host()->GetUnboundedSurfaceWindow());

  std::string get_style =
      "getComputedStyle(document.getElementById('target')).visibility";
  EXPECT_EQ("hidden", EvalJs(primary_main_frame_host(), get_style));

  // Requesting an unbounded surface while the tab is hidden must be rejected
  // without allocating a native window.
  EXPECT_EQ("AbortError", EvalJs(primary_main_frame_host(), R"(
    document.getElementById('target').showUnboundedElement().then(
        () => 'resolved', e => e.name);
  )"));
  EXPECT_EQ(nullptr, primary_main_frame_host()->GetUnboundedSurfaceWindow());
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       CloseOnTabHiddenCannotBeCanceledByBeforeToggle) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    document.body.innerHTML = `
      <div id="target" unbounded></div>
    `;
    const target = document.getElementById('target');
    target.addEventListener('beforetoggle', e => {
      if (e.cancelable && e.newState === 'closed') {
        e.preventDefault();
      }
    });
    target.showUnboundedElement();
  )";
  ASSERT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  base::WeakPtr<UnboundedSurfaceWindow> weak_window = window->GetWeakPtr();

  // Even when a beforetoggle listener cancels interactive dismissal from
  // Blur(), hiding the tab must unconditionally dismiss the unbounded element
  // and destroy the native surface window.
  primary_main_frame_host()->GetRenderWidgetHost()->Blur();
  HideWebContents();

  EXPECT_FALSE(weak_window);
  EXPECT_EQ(nullptr, primary_main_frame_host()->GetUnboundedSurfaceWindow());

  std::string get_style =
      "getComputedStyle(document.getElementById('target')).visibility";
  EXPECT_EQ("hidden", EvalJs(primary_main_frame_host(), get_style));
  EXPECT_EQ(false,
            EvalJs(primary_main_frame_host(),
                   "document.getElementById('target').matches(':unbounded')"));
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       CloseOnCrossSiteIframeTabHidden) {
  GURL url(embedded_test_server()->GetURL("a.com", "/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  GURL iframe_url(embedded_test_server()->GetURL("b.com", "/title1.html"));
  std::string setup_script = base::StringPrintf(R"(
    const iframe = document.createElement('iframe');
    iframe.id = 'subframe';
    iframe.allow = 'unbounded-element';
    iframe.src = '%s';
    iframe.style.cssText = 'width:200px; height:200px; border:none;';
    document.body.appendChild(iframe);
  )",
                                                iframe_url.spec().c_str());
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), setup_script));
  EXPECT_TRUE(WaitForLoadStop(web_contents()));

  RenderFrameHost* iframe = ChildFrameAt(primary_main_frame_host(), 0);
  ASSERT_TRUE(iframe);
  ASSERT_TRUE(iframe->IsCrossProcessSubframe());
  WaitForHitTestData(iframe);

  std::string iframe_script = R"(
    document.body.innerHTML = `<div id="target" unbounded></div>`;
    const target = document.getElementById('target');
    target.addEventListener('beforetoggle', e => {
      if (e.cancelable && e.newState === 'closed') {
        e.preventDefault();
      }
    });
    target.showUnboundedElement();
  )";
  EXPECT_TRUE(ExecJs(iframe, iframe_script));
  WaitForFrameReady();
  MainThreadFrameObserver iframe_frame_observer(iframe->GetRenderWidgetHost());
  iframe_frame_observer.Wait();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  base::WeakPtr<UnboundedSurfaceWindow> weak_window = window->GetWeakPtr();

  HideWebContents();

  EXPECT_FALSE(weak_window);
  EXPECT_EQ(nullptr, primary_main_frame_host()->GetUnboundedSurfaceWindow());

  std::string get_style =
      "getComputedStyle(document.getElementById('target')).visibility";
  EXPECT_EQ("hidden", EvalJs(iframe, get_style));
  EXPECT_EQ(false, EvalJs(iframe,
                          "document.getElementById('target')"
                          ".matches(':unbounded')"));
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       CloseOnCrossSiteIframeHiddenDirectly) {
  GURL url(embedded_test_server()->GetURL("a.com", "/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  GURL iframe_b_url(embedded_test_server()->GetURL("b.com", "/title1.html"));
  GURL iframe_c_url(embedded_test_server()->GetURL("c.com", "/title1.html"));
  std::string setup_script = base::StringPrintf(R"(
    const iframeB = document.createElement('iframe');
    iframeB.id = 'owner_subframe';
    iframeB.allow = 'unbounded-element';
    iframeB.src = '%s';
    iframeB.style.cssText = 'width:200px; height:200px; border:none;';
    document.body.appendChild(iframeB);

    const iframeC = document.createElement('iframe');
    iframeC.id = 'other_subframe';
    iframeC.src = '%s';
    iframeC.style.cssText = 'width:200px; height:200px; border:none;';
    document.body.appendChild(iframeC);
  )",
                                                iframe_b_url.spec().c_str(),
                                                iframe_c_url.spec().c_str());
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), setup_script));
  EXPECT_TRUE(WaitForLoadStop(web_contents()));

  RenderFrameHost* iframe_b = ChildFrameAt(primary_main_frame_host(), 0);
  RenderFrameHost* iframe_c = ChildFrameAt(primary_main_frame_host(), 1);
  ASSERT_TRUE(iframe_b);
  ASSERT_TRUE(iframe_c);
  ASSERT_TRUE(iframe_b->IsCrossProcessSubframe());
  ASSERT_TRUE(iframe_c->IsCrossProcessSubframe());
  WaitForHitTestData(iframe_b);

  std::string iframe_script = R"(
    document.body.innerHTML = `<div id="target" unbounded></div>`;
    document.getElementById('target').showUnboundedElement();
  )";
  EXPECT_TRUE(ExecJs(iframe_b, iframe_script));
  WaitForFrameReady();
  MainThreadFrameObserver iframe_frame_observer(
      iframe_b->GetRenderWidgetHost());
  iframe_frame_observer.Wait();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  base::WeakPtr<UnboundedSurfaceWindow> weak_window = window->GetWeakPtr();

  // Hiding a non-owning cross-site iframe must not destroy the active surface.
  static_cast<RenderWidgetHostViewBase*>(
      iframe_c->GetRenderWidgetHost()->GetView())
      ->Hide();
  EXPECT_TRUE(weak_window);

  // Hiding the owning cross-site iframe directly while the root view remains
  // visible must destroy the surface.
  static_cast<RenderWidgetHostViewBase*>(
      iframe_b->GetRenderWidgetHost()->GetView())
      ->Hide();
  EXPECT_FALSE(weak_window);
  EXPECT_EQ(nullptr, primary_main_frame_host()->GetUnboundedSurfaceWindow());

  std::string get_style =
      "getComputedStyle(document.getElementById('target')).visibility";
  EXPECT_EQ("hidden", EvalJs(iframe_b, get_style));

  // Requesting an unbounded surface from a hidden cross-site iframe while the
  // tab remains visible must be rejected without allocating a native window.
  EXPECT_EQ("AbortError", EvalJs(iframe_b, R"(
    document.getElementById('target').showUnboundedElement().then(
        () => 'resolved', e => e.name);
  )"));
  EXPECT_EQ(nullptr, primary_main_frame_host()->GetUnboundedSurfaceWindow());
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       CrossSiteIframeDeletionDestroysOwnedUnboundedSurface) {
  GURL url(embedded_test_server()->GetURL("a.com", "/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  GURL iframe_b_url(embedded_test_server()->GetURL("b.com", "/title1.html"));
  GURL iframe_c_url(embedded_test_server()->GetURL("c.com", "/title1.html"));
  std::string setup_script = base::StringPrintf(R"(
    const iframeB = document.createElement('iframe');
    iframeB.id = 'owner_subframe';
    iframeB.allow = 'unbounded-element';
    iframeB.src = '%s';
    iframeB.style.cssText = 'width:200px; height:200px; border:none;';
    document.body.appendChild(iframeB);

    const iframeC = document.createElement('iframe');
    iframeC.id = 'other_subframe';
    iframeC.src = '%s';
    iframeC.style.cssText = 'width:200px; height:200px; border:none;';
    document.body.appendChild(iframeC);
  )",
                                                iframe_b_url.spec().c_str(),
                                                iframe_c_url.spec().c_str());
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), setup_script));
  EXPECT_TRUE(WaitForLoadStop(web_contents()));

  RenderFrameHost* iframe_b = ChildFrameAt(primary_main_frame_host(), 0);
  RenderFrameHost* iframe_c = ChildFrameAt(primary_main_frame_host(), 1);
  ASSERT_TRUE(iframe_b);
  ASSERT_TRUE(iframe_c);
  ASSERT_TRUE(iframe_b->IsCrossProcessSubframe());
  ASSERT_TRUE(iframe_c->IsCrossProcessSubframe());
  WaitForHitTestData(iframe_b);

  std::string iframe_script = R"(
    document.body.innerHTML = `<div id="target" unbounded></div>`;
    document.getElementById('target').showUnboundedElement();
  )";
  EXPECT_TRUE(ExecJs(iframe_b, iframe_script));
  WaitForFrameReady();
  MainThreadFrameObserver iframe_frame_observer(
      iframe_b->GetRenderWidgetHost());
  iframe_frame_observer.Wait();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  base::WeakPtr<UnboundedSurfaceWindow> weak_window = window->GetWeakPtr();

  // Removing a non-owning cross-site iframe must not destroy the active
  // surface.
  EXPECT_TRUE(ExecJs(primary_main_frame_host(),
                     "document.getElementById('other_subframe').remove();"));
  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());
  EXPECT_TRUE(weak_window);

  // Destroying the owning cross-site iframe's RenderWidgetHostViewChildFrame
  // directly while its RenderFrameHostImpl and UnboundedSurfaceHostImpl are
  // still alive must synchronously destroy the surface before
  // CleanUpHostObservers() clears frame_connector_.
  ASSERT_TRUE(UnboundedSurfaceHostImpl::GetForCurrentDocument(iframe_b));
  static_cast<RenderWidgetHostViewBase*>(
      iframe_b->GetRenderWidgetHost()->GetView())
      ->DestroyOrDefer();
  EXPECT_FALSE(weak_window);
  EXPECT_EQ(nullptr, primary_main_frame_host()->GetUnboundedSurfaceWindow());
}

namespace {

// Appends to `parent` an <iframe> allowed to use unbounded elements, navigated
// to `url`. Returns it once loaded.
RenderFrameHost* AddUnboundedIframe(RenderFrameHost* parent, const GURL& url) {
  constexpr char kScript[] = R"(
    const iframe = document.createElement('iframe');
    iframe.id = 'subframe';
    iframe.allow = 'unbounded-element';
    iframe.src = $1;
    iframe.style.cssText = 'width:200px; height:200px; position:absolute; ' +
        'top:50px; left:50px; border:none;';
    document.body.appendChild(iframe);
  )";
  EXPECT_TRUE(ExecJs(parent, JsReplace(kScript, url)));
  EXPECT_TRUE(WaitForLoadStop(WebContents::FromRenderFrameHost(parent)));
  return ChildFrameAt(parent, 0);
}

// Shows an unbounded element in `rfh`.
void ShowUnboundedElement(RenderFrameHost* rfh) {
  EXPECT_TRUE(ExecJs(rfh, R"(
    document.body.innerHTML = `<div id="target" unbounded></div>`;
    document.getElementById('target').showUnboundedElement();
  )"));
}

}  // namespace

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       CloseOnPreHandledBrowserShortcut) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  ShowUnboundedElement(primary_main_frame_host());
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  base::WeakPtr<UnboundedSurfaceWindow> weak_window = window->GetWeakPtr();
  auto tracker = CreateDestructionTracker(*window);

  class PreHandlingDelegate : public WebContentsDelegate {
   public:
    KeyboardEventProcessingResult PreHandleKeyboardEvent(
        WebContents* source,
        const input::NativeWebKeyboardEvent& event) override {
      return KeyboardEventProcessingResult::HANDLED;
    }
  };
  WebContentsDelegate* original_delegate = web_contents()->GetDelegate();
  PreHandlingDelegate shortcut_delegate;
  web_contents()->SetDelegate(&shortcut_delegate);

  std::string get_style =
      "getComputedStyle(document.getElementById('target')).visibility";
  RenderWidgetHostViewBase* main_view =
      primary_main_frame_host()->GetRenderWidgetHost()->GetView();

  // Pre-handled kKeyUp events (e.g. releasing a modifier key that opened the
  // picker) must not dismiss the unbounded surface.
  input::NativeWebKeyboardEvent key_up_event(blink::WebInputEvent::Type::kKeyUp,
                                             blink::WebInputEvent::kControlKey,
                                             base::TimeTicks::Now());
  key_up_event.windows_key_code = ui::VKEY_T;
  primary_main_frame_host()->GetRenderWidgetHost()->ForwardKeyboardEvent(
      key_up_event);
  EXPECT_FALSE(
      main_view->unbounded_surface_controller().TakeDismissCalledForTesting());
  EXPECT_TRUE(weak_window);
  EXPECT_EQ("visible", EvalJs(primary_main_frame_host(), get_style));

  input::NativeWebKeyboardEvent key_down_event(
      blink::WebInputEvent::Type::kRawKeyDown,
      blink::WebInputEvent::kControlKey, base::TimeTicks::Now());
  key_down_event.windows_key_code = ui::VKEY_T;
  primary_main_frame_host()->GetRenderWidgetHost()->ForwardKeyboardEvent(
      key_down_event);
  EXPECT_TRUE(
      main_view->unbounded_surface_controller().TakeDismissCalledForTesting());

  web_contents()->SetDelegate(original_delegate);

  WaitForDestruction(std::move(tracker));
  EXPECT_TRUE(base::test::RunUntil([&]() { return !weak_window; }));
  EXPECT_EQ("hidden", EvalJs(primary_main_frame_host(), get_style));
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       CloseOnPreHandledBrowserShortcutInCrossSiteIframe) {
  GURL url(embedded_test_server()->GetURL("a.com", "/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));
  RenderFrameHost* iframe = AddUnboundedIframe(
      primary_main_frame_host(),
      embedded_test_server()->GetURL("b.com", "/title1.html"));
  ASSERT_TRUE(iframe);
  ASSERT_TRUE(iframe->IsCrossProcessSubframe());
  WaitForHitTestData(iframe);

  ShowUnboundedElement(iframe);
  WaitForFrameReady();
  MainThreadFrameObserver iframe_frame_observer(iframe->GetRenderWidgetHost());
  iframe_frame_observer.Wait();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  base::WeakPtr<UnboundedSurfaceWindow> weak_window = window->GetWeakPtr();
  auto tracker = CreateDestructionTracker(*window);

  class PreHandlingDelegate : public WebContentsDelegate {
   public:
    KeyboardEventProcessingResult PreHandleKeyboardEvent(
        WebContents* source,
        const input::NativeWebKeyboardEvent& event) override {
      return KeyboardEventProcessingResult::HANDLED;
    }
  };
  WebContentsDelegate* original_delegate = web_contents()->GetDelegate();
  PreHandlingDelegate shortcut_delegate;
  web_contents()->SetDelegate(&shortcut_delegate);

  input::NativeWebKeyboardEvent key_down_event(
      blink::WebInputEvent::Type::kRawKeyDown,
      blink::WebInputEvent::kControlKey, base::TimeTicks::Now());
  key_down_event.windows_key_code = ui::VKEY_T;
  iframe->GetRenderWidgetHost()->ForwardKeyboardEvent(key_down_event);

  web_contents()->SetDelegate(original_delegate);

  WaitForDestruction(std::move(tracker));
  EXPECT_TRUE(base::test::RunUntil([&]() { return !weak_window; }));
  std::string get_style =
      "getComputedStyle(document.getElementById('target')).visibility";
  EXPECT_EQ("hidden", EvalJs(iframe, get_style));
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       PostAckHandledBrowserShortcutDismissesSurface) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  ShowUnboundedElement(primary_main_frame_host());
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  base::WeakPtr<UnboundedSurfaceWindow> weak_window = window->GetWeakPtr();

  class PostAckHandlingDelegate : public WebContentsDelegate {
   public:
    KeyboardEventProcessingResult PreHandleKeyboardEvent(
        WebContents* source,
        const input::NativeWebKeyboardEvent& event) override {
      if (event.windows_key_code == ui::VKEY_S) {
        return KeyboardEventProcessingResult::NOT_HANDLED_IS_SHORTCUT;
      }
      return KeyboardEventProcessingResult::NOT_HANDLED;
    }
    bool HandleKeyboardEvent(
        WebContents* source,
        const input::NativeWebKeyboardEvent& event) override {
      // Simulate Windows DefWindowProc / macOS PWA unconditionally returning
      // true on normal keys as well as handling non-reserved shortcuts.
      return true;
    }
  };
  WebContentsDelegate* original_delegate = web_contents()->GetDelegate();
  PostAckHandlingDelegate shortcut_delegate;
  web_contents()->SetDelegate(&shortcut_delegate);

  std::string get_style =
      "getComputedStyle(document.getElementById('target')).visibility";
  RenderWidgetHostViewBase* main_view =
      primary_main_frame_host()->GetRenderWidgetHost()->GetView();

  // Normal keys (not marked as a browser shortcut) that return true from
  // HandleKeyboardEvent (e.g. DefWindowProc on Windows or PWA shims on macOS)
  // must not dismiss the unbounded surface.
  input::NativeWebKeyboardEvent normal_key_down_event(
      blink::WebInputEvent::Type::kRawKeyDown,
      blink::WebInputEvent::kNoModifiers, base::TimeTicks::Now());
  normal_key_down_event.windows_key_code = ui::VKEY_A;
  primary_main_frame_host()->GetRenderWidgetHost()->ForwardKeyboardEvent(
      normal_key_down_event);
  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());
  EXPECT_FALSE(
      main_view->unbounded_surface_controller().TakeDismissCalledForTesting());
  EXPECT_TRUE(weak_window);
  EXPECT_EQ("visible", EvalJs(primary_main_frame_host(), get_style));

  // Post-ack handled kKeyUp events on shortcuts must not dismiss the surface.
  input::NativeWebKeyboardEvent key_up_event(blink::WebInputEvent::Type::kKeyUp,
                                             blink::WebInputEvent::kControlKey,
                                             base::TimeTicks::Now());
  key_up_event.windows_key_code = ui::VKEY_S;
  primary_main_frame_host()->GetRenderWidgetHost()->ForwardKeyboardEvent(
      key_up_event);
  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());
  EXPECT_FALSE(
      main_view->unbounded_surface_controller().TakeDismissCalledForTesting());
  EXPECT_TRUE(weak_window);
  EXPECT_EQ("visible", EvalJs(primary_main_frame_host(), get_style));

  // Post-ack handled kRawKeyDown events marked with is_browser_shortcut must
  // dismiss the unbounded surface.
  auto tracker = CreateDestructionTracker(*window);
  input::NativeWebKeyboardEvent key_down_event(
      blink::WebInputEvent::Type::kRawKeyDown,
      blink::WebInputEvent::kControlKey, base::TimeTicks::Now());
  key_down_event.windows_key_code = ui::VKEY_S;
  primary_main_frame_host()->GetRenderWidgetHost()->ForwardKeyboardEvent(
      key_down_event);

  WaitForDestruction(std::move(tracker));
  EXPECT_TRUE(base::test::RunUntil([&]() { return !weak_window; }));
  EXPECT_EQ("hidden", EvalJs(primary_main_frame_host(), get_style));

  web_contents()->SetDelegate(original_delegate);
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       MultipleUnboundedElementsDismissesFirst) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"JS(
    document.body.innerHTML = `
      <div id="first" unbounded></div>
      <div id="second" unbounded></div>
    `;
    const first = document.getElementById('first');
    const second = document.getElementById('second');
    first.addEventListener('beforetoggle', e => {
      if (e.newState === 'closed') {
        e.preventDefault();
      }
    });
    let results = [];
    first.showUnboundedElement()
      .then(() => {
        results.push(getComputedStyle(first).visibility);
        results.push(getComputedStyle(second).visibility);
        return second.showUnboundedElement();
      })
      .then(() => {
        results.push(getComputedStyle(first).visibility);
        results.push(getComputedStyle(second).visibility);
        return results.join(',');
      }, err => "error:" + err);
  )JS";

  EXPECT_EQ("visible,hidden,hidden,visible",
            EvalJs(primary_main_frame_host(), script).ExtractString());
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       ShowSecondElementInsideBeforeToggleOnClose) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"JS(
    document.body.innerHTML = `
      <div id="first" unbounded></div>
      <div id="second" unbounded></div>
    `;
    const first = document.getElementById('first');
    const second = document.getElementById('second');
    let beforetoggle_count = 0;
    let second_promise = null;
    first.addEventListener('beforetoggle', e => {
      if (e.newState === 'closed') {
        beforetoggle_count++;
        second_promise = second.showUnboundedElement();
      }
    });
    first.showUnboundedElement()
      .then(() => {
        first.hideUnboundedElement();
        return second_promise;
      })
      .then(() => {
        return [
          beforetoggle_count,
          first.matches(':unbounded'),
          second.matches(':unbounded'),
          getComputedStyle(first).visibility,
          getComputedStyle(second).visibility,
        ].join(',');
      }, err => 'error:' + err);
  )JS";

  EXPECT_EQ("1,false,true,hidden,visible",
            EvalJs(primary_main_frame_host(), script).ExtractString());
  EXPECT_NE(nullptr, GetActiveWindow());
}

IN_PROC_BROWSER_TEST_P(
    UnboundedElementBrowserTest,
    DismissCancelableWithShowSecondElementAndPreventDefault) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"JS(
    document.body.innerHTML = `
      <div id="first" unbounded></div>
      <div id="second" unbounded></div>
    `;
    const first = document.getElementById('first');
    const second = document.getElementById('second');
    window.__beforetoggle_fired = false;
    first.addEventListener('beforetoggle', e => {
      if (e.newState === 'closed') {
        window.__beforetoggle_fired = true;
        e.preventDefault();
        second.showUnboundedElement();
      }
    });
    first.showUnboundedElement().then(() => 'first_ready');
  )JS";
  EXPECT_EQ("first_ready", EvalJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  // Blur() initiates cancelable dismissal.
  primary_main_frame_host()->GetRenderWidgetHost()->Blur();
  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());

  // Even though beforetoggle called e.preventDefault(), showing second must
  // suppress first and make second the active element.
  EXPECT_EQ(true,
            EvalJs(primary_main_frame_host(), "window.__beforetoggle_fired"));
  EXPECT_EQ(false,
            EvalJs(primary_main_frame_host(),
                   "document.getElementById('first').matches(':unbounded')"));
  EXPECT_EQ(
      "hidden",
      EvalJs(primary_main_frame_host(),
             "getComputedStyle(document.getElementById('first')).visibility"));
  EXPECT_EQ(true,
            EvalJs(primary_main_frame_host(),
                   "document.getElementById('second').matches(':unbounded')"));
  EXPECT_EQ(
      "visible",
      EvalJs(primary_main_frame_host(),
             "getComputedStyle(document.getElementById('second')).visibility"));
  EXPECT_NE(nullptr, GetActiveWindow());
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       ReshowSameElementInsideBeforeToggleOnClose) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"JS(
    document.body.innerHTML = `<div id="target" unbounded></div>`;
    const target = document.getElementById('target');
    let beforetoggle_count = 0;
    let reshow_promise = null;
    target.addEventListener('beforetoggle', e => {
      if (e.newState === 'closed') {
        beforetoggle_count++;
        reshow_promise = target.showUnboundedElement();
      }
    });
    target.showUnboundedElement()
      .then(() => {
        target.hideUnboundedElement();
        return reshow_promise;
      })
      .then(() => 'success', err => 'error:' + err.name);
  )JS";

  std::string result =
      EvalJs(primary_main_frame_host(), script).ExtractString();
  // Attempting to re-show the same element while it is being closed should
  // cleanly reject with InvalidStateError and not corrupt the element.
  EXPECT_EQ("error:InvalidStateError", result);
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       MutualBeforeTogglePingPongShowsDoNotLoop) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"JS(
    document.body.innerHTML = `
      <div id="first" unbounded></div>
      <div id="second" unbounded></div>
    `;
    const first = document.getElementById('first');
    const second = document.getElementById('second');
    let ping_count = 0;
    first.addEventListener('beforetoggle', e => {
      if (e.newState === 'closed' && ++ping_count < 10) {
        second.showUnboundedElement();
      }
    });
    second.addEventListener('beforetoggle', e => {
      if (e.newState === 'closed' && ++ping_count < 10) {
        first.showUnboundedElement();
      }
    });
    first.showUnboundedElement().then(() => {
      return second.showUnboundedElement();
    }).then(() => 'done', err => 'error:' + err);
  )JS";

  EXPECT_EQ("done", EvalJs(primary_main_frame_host(), script).ExtractString());
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       ThreeElementBeforeToggleShowRaceDoesNotLeak) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"JS(
    document.body.innerHTML = `
      <div id="a" unbounded></div>
      <div id="b" unbounded></div>
      <div id="c" unbounded></div>
    `;
    const a = document.getElementById('a');
    const b = document.getElementById('b');
    const c = document.getElementById('c');
    let c_result = 'pending';

    a.addEventListener('beforetoggle', e => {
      if (e.newState === 'closed') {
        c.showUnboundedElement()
            .then(() => { c_result = 'resolved'; },
                  err => { c_result = 'rejected:' + err.name; });
      }
    });

    a.showUnboundedElement()
      .then(() => b.showUnboundedElement())
      .then(() => {
        return [
          c_result,
          a.matches(':unbounded'),
          b.matches(':unbounded'),
          c.matches(':unbounded')
        ].join(',');
      }, err => 'error:' + err);
  )JS";

  EXPECT_EQ("rejected:AbortError,false,true,false",
            EvalJs(primary_main_frame_host(), script).ExtractString());
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       DisplayNoneDismissesSurface) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    document.body.innerHTML = `
      <div id="wrapper" unbounded
           style="display:flex; gap:20px; width:max-content;">
        <div id="m1" style="width:100px; height:100px; background:red;">
          Menu1
        </div>
        <div id="m2" style="width:100px; height:100px; background:blue;">
          Menu2
        </div>
      </div>
    `;
    const wrapper = document.getElementById('wrapper');
    wrapper.showUnboundedElement().then(() => "OK", e => e.name);
  )";
  EXPECT_EQ("OK", EvalJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window =
      primary_main_frame_host()->GetUnboundedSurfaceWindow();
  ASSERT_TRUE(window);
  auto tracker = CreateDestructionTracker(*window);

  EXPECT_TRUE(ExecJs(primary_main_frame_host(), R"(
    const wrapper = document.getElementById('wrapper');
    wrapper.style.display = 'none';
    document.body.offsetHeight;
  )"));

  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());

  EXPECT_EQ(false,
            EvalJs(primary_main_frame_host(),
                   "document.getElementById('wrapper').matches(':unbounded')"));
  WaitForDestruction(std::move(tracker));
}

IN_PROC_BROWSER_TEST_P(
    UnboundedElementEscapingOpenWebBrowserTest,
    WindowResizeWithScrolledPageUpdatesBoundsInViewportCoordinates) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <style>
        body { margin: 0; padding: 0; }
        #spacer { height: 3000px; }
        #target {
          position: absolute;
          top: 1000px;
          left: 100px;
          width: 100px;
          height: 100px;
        }
      </style>
      <div id="spacer"></div>
      <div id="target" unbounded></div>
    `;
    window.scrollTo(0, 500);
    document.getElementById('target').showUnboundedElement();
  )";
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  RenderWidgetHostViewBase* view = static_cast<RenderWidgetHostViewBase*>(
      primary_main_frame_host()->GetRenderWidgetHost()->GetView());
  ASSERT_TRUE(view);

  gfx::Rect initial_bounds = window->GetBounds();
  gfx::Vector2d initial_offset =
      initial_bounds.origin() - view->GetViewBounds().origin();
  EXPECT_EQ(100, initial_offset.x());
  EXPECT_EQ(500, initial_offset.y());
  EXPECT_EQ(100, initial_bounds.width());
  EXPECT_EQ(100, initial_bounds.height());

  // Trigger UpdateVisualProperties via browser window / view resize.
  gfx::Size current_size = view->GetVisibleViewportSize();
  view->SetSize(gfx::Size(current_size.width() == 800 ? 700 : 800,
                          current_size.height() == 600 ? 500 : 600));

  WaitForFrameReady();
  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());

  // Verify that after resize, the bounds are still in viewport coordinates
  // (y=500), not raw document coordinates (y=1000).
  gfx::Rect updated_bounds = window->GetBounds();
  gfx::Vector2d updated_offset =
      updated_bounds.origin() - view->GetViewBounds().origin();
  EXPECT_EQ(100, updated_offset.x());
  EXPECT_EQ(500, updated_offset.y());
  EXPECT_EQ(100, updated_bounds.width());
  EXPECT_EQ(100, updated_bounds.height());
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       OpenWebConstrainedToViewport) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    const meta = document.createElement('meta');
    meta.name = 'viewport';
    meta.content = 'width=device-width, initial-scale=1';
    document.head.appendChild(meta);
    document.body.innerHTML = `
      <style>
        body { margin: 0; padding: 0; }
        #target {
          position: absolute;
          top: -100px;
          left: -100px;
          width: 3000px;
          height: 3000px;
        }
      </style>
      <div id="target" unbounded></div>
    `;
    document.getElementById('target').showUnboundedElement();
  )";
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  RenderWidgetHostViewBase* view = static_cast<RenderWidgetHostViewBase*>(
      primary_main_frame_host()->GetRenderWidgetHost()->GetView());
  ASSERT_TRUE(view);

  EXPECT_TRUE(view->GetViewBounds().Contains(window->GetBounds()));
  EXPECT_EQ(view->GetViewBounds(), window->GetBounds());
}

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       OpenWebIframeConstrainedToViewport) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  GURL iframe_url(embedded_test_server()->GetURL("/title1.html"));
  std::string setup_script = base::StringPrintf(R"(
    const iframe = document.createElement('iframe');
    iframe.id = 'subframe';
    iframe.allow = 'unbounded-element';
    iframe.src = '%s';
    iframe.style.cssText = 'width:200px; height:200px; position:absolute; ' +
        'top:50px; left:50px; border:none;';
    document.body.appendChild(iframe);
  )",
                                                iframe_url.spec().c_str());
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), setup_script));
  EXPECT_TRUE(WaitForLoadStop(web_contents()));

  RenderFrameHost* iframe = ChildFrameAt(primary_main_frame_host(), 0);
  ASSERT_TRUE(iframe);
  WaitForHitTestData(iframe);

  std::string iframe_script = R"(
    document.body.innerHTML = `
      <style>
        body { margin: 0; padding: 0; }
        #target {
          position: absolute;
          top: -200px;
          left: -200px;
          width: 4000px;
          height: 4000px;
        }
      </style>
      <div id="target" unbounded></div>
    `;
    document.getElementById('target').showUnboundedElement();
  )";
  EXPECT_TRUE(ExecJs(iframe, iframe_script));
  WaitForFrameReady();
  MainThreadFrameObserver iframe_frame_observer(iframe->GetRenderWidgetHost());
  iframe_frame_observer.Wait();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  RenderWidgetHostViewBase* view = static_cast<RenderWidgetHostViewBase*>(
      primary_main_frame_host()->GetRenderWidgetHost()->GetView());
  ASSERT_TRUE(view);

  EXPECT_TRUE(view->GetViewBounds().Contains(window->GetBounds()));
  EXPECT_EQ(view->GetViewBounds(), window->GetBounds());
}

// Sends oversized bounds directly to the browser's UnboundedSurfaceHost
// implementation, bypassing the renderer-side clamp, and checks that the
// browser clamps them to the viewport.
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       BrowserClampsOversizedBoundsFromMainFrame) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <style>
        body { margin: 0; padding: 0; }
        #target {
          position: absolute;
          top: 10px;
          left: 10px;
          width: 50px;
          height: 50px;
        }
      </style>
      <div id="target" unbounded></div>
    `;
    document.getElementById('target').showUnboundedElement();
  )";
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  RenderWidgetHostViewBase* view = static_cast<RenderWidgetHostViewBase*>(
      primary_main_frame_host()->GetRenderWidgetHost()->GetView());
  ASSERT_TRUE(view);

  gfx::Rect expected_initial_bounds(10, 10, 50, 50);
  expected_initial_bounds.Offset(view->GetViewBounds().OffsetFromOrigin());
  EXPECT_EQ(expected_initial_bounds, window->GetBounds());

  ASSERT_TRUE(GetActiveHost());
  GetActiveHost()->UpdateBounds(gfx::Rect(-1000, -1000, 10000, 10000),
                                gfx::Insets());
  EXPECT_EQ(view->GetViewBounds(), window->GetBounds());
}

// Verifies that moving an unbounded element without resizing it moves the
// surface by the same distance. On desktop Aura, the surface is hosted in its
// own top-level window, and such moves used to move it twice as far.
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest, MoveWithoutResize) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    document.body.innerHTML = `
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <style>
        body { margin: 0; padding: 0; }
        #target {
          position: absolute;
          top: 10px;
          left: 10px;
          width: 50px;
          height: 50px;
        }
      </style>
      <div id="target" unbounded></div>
    `;
    document.getElementById('target').showUnboundedElement();
  )";
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  RenderWidgetHostViewBase* view = static_cast<RenderWidgetHostViewBase*>(
      primary_main_frame_host()->GetRenderWidgetHost()->GetView());
  ASSERT_TRUE(view);
  const gfx::Vector2d view_offset = view->GetViewBounds().OffsetFromOrigin();
  EXPECT_EQ(gfx::Rect(10, 10, 50, 50) + view_offset, window->GetBounds());

  EXPECT_TRUE(ExecJs(primary_main_frame_host(),
                     "document.getElementById('target').style.left = "
                     "'110px';"));

  const gfx::Rect expected_bounds = gfx::Rect(110, 10, 50, 50) + view_offset;
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return window->GetBounds() == expected_bounds;
  })) << "Expected "
      << expected_bounds.ToString() << ", got "
      << window->GetBounds().ToString();
}

// Same as OpenWebIframeConstrainedToViewport, but with a cross-site (OOPIF)
// iframe. The iframe's renderer can't clamp to the (remote) top frame, so the
// browser is responsible for the viewport clamp.
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       OpenWebCrossSiteIframeConstrainedToViewport) {
  GURL url(embedded_test_server()->GetURL("a.com", "/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  GURL iframe_url(embedded_test_server()->GetURL("b.com", "/title1.html"));
  std::string setup_script = base::StringPrintf(R"(
    const iframe = document.createElement('iframe');
    iframe.id = 'subframe';
    iframe.allow = 'unbounded-element';
    iframe.src = '%s';
    iframe.style.cssText = 'width:200px; height:200px; position:absolute; ' +
        'top:50px; left:50px; border:none;';
    document.body.appendChild(iframe);
  )",
                                                iframe_url.spec().c_str());
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), setup_script));
  EXPECT_TRUE(WaitForLoadStop(web_contents()));

  RenderFrameHost* iframe = ChildFrameAt(primary_main_frame_host(), 0);
  ASSERT_TRUE(iframe);
  ASSERT_TRUE(iframe->IsCrossProcessSubframe());
  WaitForHitTestData(iframe);

  std::string iframe_script = R"(
    document.body.innerHTML = `
      <style>
        body { margin: 0; padding: 0; }
        #target {
          position: absolute;
          top: -200px;
          left: -200px;
          width: 4000px;
          height: 4000px;
        }
      </style>
      <div id="target" unbounded></div>
    `;
    document.getElementById('target').showUnboundedElement();
  )";
  EXPECT_TRUE(ExecJs(iframe, iframe_script));
  WaitForFrameReady();
  MainThreadFrameObserver iframe_frame_observer(iframe->GetRenderWidgetHost());
  iframe_frame_observer.Wait();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  RenderWidgetHostViewBase* view = static_cast<RenderWidgetHostViewBase*>(
      primary_main_frame_host()->GetRenderWidgetHost()->GetView());
  ASSERT_TRUE(view);
  EXPECT_EQ(view->GetViewBounds(), window->GetBounds());

  // Bypass the renderer entirely.
  ASSERT_TRUE(GetActiveHost());
  GetActiveHost()->UpdateBounds(gfx::Rect(-1000, -1000, 10000, 10000),
                                gfx::Insets());
  EXPECT_EQ(view->GetViewBounds(), window->GetBounds());
}

// Verifies that a privileged cross-site subframe (authorized via
// ContentBrowserClient::IsUnboundedElementAllowed and
// ContentBrowserClient::IsUnboundedElementEscapingAllowed, such as an
// allowlisted chrome-extension:// subframe embedded inside a trusted
// outermost main frame) with allow="unbounded-element" can escape both its
// iframe bounds and the top-level root view bounds, whereas if the outermost
// main frame is not trusted by IsUnboundedElementEscapingAllowed, the bounds
// remain clamped to the root view.
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       PrivilegedCrossSiteSubframeCanEscapeRootView) {
  class PrivilegedSubframeBrowserClient
      : public ContentBrowserTestContentBrowserClient {
   public:
    bool IsUnboundedElementAllowed(
        RenderFrameHost* render_frame_host) override {
      return render_frame_host &&
             render_frame_host->GetLastCommittedOrigin().host() == "b.com";
    }

    bool IsUnboundedElementEscapingAllowed(
        RenderFrameHost* subframe,
        RenderFrameHost* outermost_main_frame) override {
      return IsUnboundedElementAllowed(subframe) && outermost_main_frame &&
             outermost_main_frame->GetLastCommittedOrigin().host() == "a.com";
    }
  };
  PrivilegedSubframeBrowserClient browser_client;

  GURL url(embedded_test_server()->GetURL("a.com", "/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  GURL iframe_url(embedded_test_server()->GetURL("b.com", "/title1.html"));
  std::string setup_script = base::StringPrintf(R"(
    const iframe = document.createElement('iframe');
    iframe.id = 'subframe';
    iframe.allow = 'unbounded-element';
    iframe.src = '%s';
    iframe.style.cssText = 'width:200px; height:200px; position:absolute; ' +
        'top:50px; left:50px; border:none;';
    document.body.appendChild(iframe);
  )",
                                                iframe_url.spec().c_str());
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), setup_script));
  EXPECT_TRUE(WaitForLoadStop(web_contents()));

  RenderFrameHost* iframe = ChildFrameAt(primary_main_frame_host(), 0);
  ASSERT_TRUE(iframe);
  ASSERT_TRUE(iframe->IsCrossProcessSubframe());
  WaitForHitTestData(iframe);

  std::string iframe_script = R"(
    document.body.innerHTML = `
      <style>
        body { margin: 0; padding: 0; }
        #target {
          position: absolute;
          top: 0;
          left: 0;
          width: 100px;
          height: 100px;
        }
      </style>
      <div id="target" unbounded></div>
    `;
    document.getElementById('target').showUnboundedElement();
  )";
  EXPECT_TRUE(ExecJs(iframe, iframe_script));
  WaitForFrameReady();
  MainThreadFrameObserver iframe_frame_observer(iframe->GetRenderWidgetHost());
  iframe_frame_observer.Wait();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  RenderWidgetHostViewBase* view = static_cast<RenderWidgetHostViewBase*>(
      primary_main_frame_host()->GetRenderWidgetHost()->GetView());
  ASSERT_TRUE(view);

  GetActiveHost()->UpdateBounds(gfx::Rect(-100, -100, 3000, 3000),
                                gfx::Insets());
  EXPECT_FALSE(view->GetViewBounds().Contains(window->GetBounds()));
}

// A privileged subframe of an unprivileged page (e.g. an allowlisted extension
// in a web page) gets no pass-through, whatever its renderer sends.
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       PrivilegedSubframeOfUnprivilegedPageHitTestBounds) {
  class PrivilegedSubframeBrowserClient
      : public ContentBrowserTestContentBrowserClient {
   public:
    bool IsUnboundedElementAllowed(
        RenderFrameHost* render_frame_host) override {
      return render_frame_host &&
             render_frame_host->GetLastCommittedOrigin().host() == "b.com";
    }
  };
  PrivilegedSubframeBrowserClient browser_client;

  GURL url(embedded_test_server()->GetURL("a.com", "/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  GURL iframe_url(embedded_test_server()->GetURL("b.com", "/title1.html"));
  std::string setup_script = base::StringPrintf(R"(
    const iframe = document.createElement('iframe');
    iframe.allow = 'unbounded-element';
    iframe.src = '%s';
    iframe.style.cssText = 'width:300px; height:300px; position:absolute; ' +
        'top:50px; left:50px; border:none;';
    document.body.appendChild(iframe);
  )",
                                                iframe_url.spec().c_str());
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), setup_script));
  EXPECT_TRUE(WaitForLoadStop(web_contents()));

  RenderFrameHostImpl* iframe = static_cast<RenderFrameHostImpl*>(
      ChildFrameAt(primary_main_frame_host(), 0));
  ASSERT_TRUE(iframe);
  WaitForHitTestData(iframe);
  ASSERT_EQ(RenderFrameHostImpl::UnboundedElementAuth::kAllowedPrivileged,
            iframe->GetUnboundedElementAuth());
  ASSERT_NE(RenderFrameHostImpl::UnboundedElementAuth::kAllowedPrivileged,
            primary_main_frame_host()->GetUnboundedElementAuth());

  EXPECT_EQ("Success", EvalJs(iframe, kShowElementWithBoxShadowScript));
  WaitForFrameReady();
  MainThreadFrameObserver iframe_frame_observer(iframe->GetRenderWidgetHost());
  iframe_frame_observer.Wait();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  UnboundedSurfaceHostImpl* host =
      UnboundedSurfaceHostImpl::GetForCurrentDocument(iframe);
  ASSERT_TRUE(host);
  const gfx::Rect bounds = window->GetBounds();
  host->UpdateBounds(kBoxShadowElementBounds, gfx::Insets(kBoxShadowExtent));
  EXPECT_FALSE(bounds.IsEmpty());
  EXPECT_EQ(bounds, window->GetBounds());
  EXPECT_EQ(bounds, window->GetHitTestBounds());
}

#if defined(USE_AURA)
// In a rotated subframe, the hit-test area is the screen bounding box of the
// inset area, and insets that collapse one dimension leave nothing to hit.
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       HitTestInsetsCollapsingOneDimensionInRotatedSubframe) {
  class PrivilegedSubframeBrowserClient
      : public ContentBrowserTestContentBrowserClient {
   public:
    bool IsUnboundedElementAllowed(
        RenderFrameHost* render_frame_host) override {
      return render_frame_host &&
             (render_frame_host->GetLastCommittedOrigin().host() == "a.com" ||
              render_frame_host->GetLastCommittedOrigin().host() == "b.com");
    }
  };
  PrivilegedSubframeBrowserClient browser_client;

  GURL url(embedded_test_server()->GetURL("a.com", "/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  GURL iframe_url(embedded_test_server()->GetURL("b.com", "/title1.html"));
  std::string setup_script = base::StringPrintf(R"(
    const iframe = document.createElement('iframe');
    iframe.allow = 'unbounded-element';
    iframe.src = '%s';
    iframe.style.cssText = 'width:200px; height:200px; position:absolute; ' +
        'top:100px; left:100px; border:none; transform:rotate(45deg);';
    document.body.appendChild(iframe);
  )",
                                                iframe_url.spec().c_str());
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), setup_script));
  EXPECT_TRUE(WaitForLoadStop(web_contents()));

  RenderFrameHostImpl* iframe = static_cast<RenderFrameHostImpl*>(
      ChildFrameAt(primary_main_frame_host(), 0));
  ASSERT_TRUE(iframe);
  ASSERT_TRUE(iframe->IsCrossProcessSubframe());
  ASSERT_EQ(RenderFrameHostImpl::UnboundedElementAuth::kAllowedPrivileged,
            iframe->GetUnboundedElementAuth());
  WaitForHitTestData(iframe);

  EXPECT_EQ("Success", EvalJs(iframe, kShowElementWithBoxShadowScript));
  WaitForFrameReady();
  MainThreadFrameObserver iframe_frame_observer(iframe->GetRenderWidgetHost());
  iframe_frame_observer.Wait();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  UnboundedSurfaceHostImpl* host =
      UnboundedSurfaceHostImpl::GetForCurrentDocument(iframe);
  ASSERT_TRUE(host);

  const gfx::Rect bounds = window->GetBounds();
  host->UpdateBounds(kBoxShadowElementBounds, gfx::Insets(kBoxShadowExtent));
  ASSERT_EQ(bounds, window->GetBounds());
  const gfx::Rect hit_test_bounds = window->GetHitTestBounds();
  EXPECT_FALSE(hit_test_bounds.IsEmpty()) << bounds.ToString();
  EXPECT_TRUE(bounds.Contains(hit_test_bounds));
  EXPECT_NE(bounds, hit_test_bounds);

  host->UpdateBounds(kBoxShadowElementBounds, gfx::Insets::VH(70, 0));
  EXPECT_TRUE(window->GetHitTestBounds().IsEmpty())
      << window->GetHitTestBounds().ToString() << " in " << bounds.ToString();
  // Input isn't routed to the surface there either, whatever the tolerance.
  const gfx::Point origin_in_root =
      window->GetHitTestBounds().origin() - web_contents()
                                                ->GetRenderWidgetHostView()
                                                ->GetViewBounds()
                                                .OffsetFromOrigin();
  EXPECT_FALSE(window->ContainsRootPoint(gfx::PointF(origin_in_root),
                                         /*tolerance=*/0.01f));
}
#endif  // defined(USE_AURA)

// Verifies that if an untrusted outermost main frame (c.com) embeds a trusted
// intermediate frame (a.com) which in turn embeds a privileged subframe
// (b.com), ContentBrowserClient::IsUnboundedElementEscapingAllowed rejects the
// untrusted outermost main frame and clamps the unbounded element to the root
// view bounds.
IN_PROC_BROWSER_TEST_P(
    UnboundedElementBrowserTest,
    PrivilegedSubframeInUntrustedOutermostMainFrameClampedToRootView) {
  class PrivilegedSubframeBrowserClient
      : public ContentBrowserTestContentBrowserClient {
   public:
    bool IsUnboundedElementAllowed(
        RenderFrameHost* render_frame_host) override {
      return render_frame_host &&
             render_frame_host->GetLastCommittedOrigin().host() == "b.com";
    }

    bool IsUnboundedElementEscapingAllowed(
        RenderFrameHost* subframe,
        RenderFrameHost* outermost_main_frame) override {
      return IsUnboundedElementAllowed(subframe) && outermost_main_frame &&
             outermost_main_frame->GetLastCommittedOrigin().host() == "a.com";
    }
  };
  PrivilegedSubframeBrowserClient browser_client;

  GURL outer_url(embedded_test_server()->GetURL("c.com", "/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), outer_url));

  GURL middle_url(embedded_test_server()->GetURL("a.com", "/title1.html"));
  std::string outer_script = base::StringPrintf(R"(
    const iframe = document.createElement('iframe');
    iframe.id = 'middle';
    iframe.allow = 'unbounded-element';
    iframe.src = '%s';
    iframe.style.cssText = 'width:300px; height:300px; position:absolute; ' +
        'top:10px; left:10px; border:none;';
    document.body.appendChild(iframe);
  )",
                                                middle_url.spec().c_str());
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), outer_script));
  EXPECT_TRUE(WaitForLoadStop(web_contents()));

  RenderFrameHost* middle_frame = ChildFrameAt(primary_main_frame_host(), 0);
  ASSERT_TRUE(middle_frame);

  GURL inner_url(embedded_test_server()->GetURL("b.com", "/title1.html"));
  std::string middle_script = base::StringPrintf(R"(
    const iframe = document.createElement('iframe');
    iframe.id = 'inner';
    iframe.allow = 'unbounded-element';
    iframe.src = '%s';
    iframe.style.cssText = 'width:200px; height:200px; position:absolute; ' +
        'top:10px; left:10px; border:none;';
    document.body.appendChild(iframe);
  )",
                                                 inner_url.spec().c_str());
  EXPECT_TRUE(ExecJs(middle_frame, middle_script));
  EXPECT_TRUE(WaitForLoadStop(web_contents()));

  RenderFrameHost* inner_frame = ChildFrameAt(middle_frame, 0);
  ASSERT_TRUE(inner_frame);
  ASSERT_TRUE(inner_frame->IsCrossProcessSubframe());
  WaitForHitTestData(inner_frame);

  std::string inner_script = R"(
    document.body.innerHTML = `
      <style>
        body { margin: 0; padding: 0; }
        #target {
          position: absolute;
          top: 0;
          left: 0;
          width: 100px;
          height: 100px;
        }
      </style>
      <div id="target" unbounded></div>
    `;
    document.getElementById('target').showUnboundedElement();
  )";
  EXPECT_TRUE(ExecJs(inner_frame, inner_script));
  WaitForFrameReady();
  MainThreadFrameObserver inner_frame_observer(
      inner_frame->GetRenderWidgetHost());
  inner_frame_observer.Wait();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  RenderWidgetHostViewBase* view = static_cast<RenderWidgetHostViewBase*>(
      primary_main_frame_host()->GetRenderWidgetHost()->GetView());
  ASSERT_TRUE(view);

  GetActiveHost()->UpdateBounds(gfx::Rect(-100, -100, 3000, 3000),
                                gfx::Insets());
  EXPECT_EQ(view->GetViewBounds(), window->GetBounds());
}

// A cross-site (OOPIF) iframe without allow="unbounded-element" must be
// constrained to the iframe's bounds, including when oversized bounds are sent
// directly to the browser.
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       OpenWebCrossSiteIframeWithoutAllowConstrainedToIframe) {
  GURL url(embedded_test_server()->GetURL("a.com", "/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  GURL iframe_url(embedded_test_server()->GetURL("b.com", "/title1.html"));
  std::string setup_script = base::StringPrintf(R"(
    const meta = document.createElement('meta');
    meta.name = 'viewport';
    meta.content = 'width=device-width, initial-scale=1';
    document.head.appendChild(meta);
    const iframe = document.createElement('iframe');
    iframe.id = 'subframe';
    iframe.src = '%s';
    iframe.style.cssText = 'width:200px; height:200px; position:absolute; ' +
        'top:50px; left:50px; border:none;';
    document.body.appendChild(iframe);
  )",
                                                iframe_url.spec().c_str());
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), setup_script));
  EXPECT_TRUE(WaitForLoadStop(web_contents()));

  RenderFrameHost* iframe = ChildFrameAt(primary_main_frame_host(), 0);
  ASSERT_TRUE(iframe);
  ASSERT_TRUE(iframe->IsCrossProcessSubframe());
  WaitForHitTestData(iframe);

  std::string iframe_script = R"(
    document.body.innerHTML = `
      <style>
        body { margin: 0; padding: 0; }
        #target {
          position: absolute;
          top: -200px;
          left: -200px;
          width: 4000px;
          height: 4000px;
        }
      </style>
      <div id="target" unbounded></div>
    `;
    document.getElementById('target').showUnboundedElement();
  )";
  EXPECT_TRUE(ExecJs(iframe, iframe_script));
  WaitForFrameReady();
  MainThreadFrameObserver iframe_frame_observer(iframe->GetRenderWidgetHost());
  iframe_frame_observer.Wait();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  RenderWidgetHostViewBase* view = static_cast<RenderWidgetHostViewBase*>(
      primary_main_frame_host()->GetRenderWidgetHost()->GetView());
  ASSERT_TRUE(view);

  gfx::Rect expected_bounds(50, 50, 200, 200);
  expected_bounds.Offset(view->GetViewBounds().OffsetFromOrigin());
  const gfx::Rect initial_bounds = window->GetBounds();
  EXPECT_TRUE(RectsNear(expected_bounds, initial_bounds, 1))
      << "Expected " << expected_bounds.ToString() << ", got "
      << initial_bounds.ToString();

  // Bypass the renderer entirely.
  ASSERT_TRUE(GetActiveHost());
  GetActiveHost()->UpdateBounds(gfx::Rect(-1000, -1000, 10000, 10000),
                                gfx::Insets());
  EXPECT_EQ(initial_bounds, window->GetBounds());
}

// The surface must not outlive the document that requested it: removing the
// requesting <iframe> destroys the surface synchronously on the browser side,
// without waiting for the renderer to dismiss it.
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       RemovingRequestingFrameDestroysSurface) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));
  RenderFrameHost* iframe = AddUnboundedIframe(primary_main_frame_host(), url);
  ASSERT_TRUE(iframe);
  ShowUnboundedElement(iframe);
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  auto tracker = CreateDestructionTracker(*window);

  RenderFrameDeletedObserver deleted_observer(iframe);
  EXPECT_TRUE(ExecJs(primary_main_frame_host(),
                     "document.getElementById('subframe').remove();"));
  deleted_observer.WaitUntilDeleted();
  EXPECT_FALSE(primary_main_frame_host()->GetUnboundedSurfaceWindow());
  WaitForDestruction(std::move(tracker));
}

// Same as above, but the requesting <iframe> navigates to a new document.
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       NavigatingRequestingFrameDestroysSurface) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));
  RenderFrameHost* iframe = AddUnboundedIframe(primary_main_frame_host(), url);
  ASSERT_TRUE(iframe);
  ShowUnboundedElement(iframe);
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  auto tracker = CreateDestructionTracker(*window);

  EXPECT_TRUE(NavigateToURLFromRenderer(
      iframe, embedded_test_server()->GetURL("/title2.html")));
  EXPECT_FALSE(primary_main_frame_host()->GetUnboundedSurfaceWindow());
  WaitForDestruction(std::move(tracker));
}

// When another document opens a surface in the same tab, the previous surface
// is replaced, and the host of the previous document goes away with it.
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       ReplacedSurfaceDestroysPreviousHost) {
  EXPECT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("a.com", "/title1.html")));
  // Use a cross-site iframe, so that the two surfaces are requested by
  // different renderer processes, and only the browser can clean up the first
  // one.
  RenderFrameHost* iframe = AddUnboundedIframe(
      primary_main_frame_host(),
      embedded_test_server()->GetURL("b.com", "/title1.html"));
  ASSERT_TRUE(iframe);

  EXPECT_TRUE(ExecJs(primary_main_frame_host(), R"(
    const target = document.createElement('div');
    target.id = 'target';
    target.setAttribute('unbounded', '');
    target.addEventListener('beforetoggle', e => {
      if (e.newState === 'closed') {
        e.preventDefault();
      }
    });
    document.body.appendChild(target);
    target.showUnboundedElement();
  )"));
  WaitForFrameReady();
  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  auto tracker = CreateDestructionTracker(*window);
  ASSERT_TRUE(UnboundedSurfaceHostImpl::GetForCurrentDocument(
      primary_main_frame_host()));

  ShowUnboundedElement(iframe);
  WaitForDestruction(std::move(tracker));
  EXPECT_TRUE(base::test::RunUntil([&] {
    return !UnboundedSurfaceHostImpl::GetForCurrentDocument(
        primary_main_frame_host());
  }));
  EXPECT_EQ(false,
            EvalJs(primary_main_frame_host(),
                   "document.getElementById('target').matches(':unbounded')"));
  EXPECT_TRUE(UnboundedSurfaceHostImpl::GetForCurrentDocument(iframe));
  EXPECT_TRUE(primary_main_frame_host()->GetUnboundedSurfaceWindow());
}

// A document that stops being active (here, entering the BackForwardCache) is
// kept alive, but its surface must be destroyed.
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       InactiveRequestingDocumentDestroysSurface) {
  EXPECT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("a.com", "/title1.html")));
  ShowUnboundedElement(primary_main_frame_host());
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  auto tracker = CreateDestructionTracker(*window);
  RenderFrameHostWrapper old_rfh(primary_main_frame_host());

  EXPECT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("b.com", "/title1.html")));
  if (!old_rfh.IsDestroyed()) {
    EXPECT_FALSE(
        UnboundedSurfaceHostImpl::GetForCurrentDocument(old_rfh.get()));
    EXPECT_FALSE(static_cast<RenderFrameHostImpl*>(old_rfh.get())
                     ->GetUnboundedSurfaceWindow());
  }
  WaitForDestruction(std::move(tracker));
}

namespace {

// Stands in for the `UnboundedSurfaceHostImpl` of `window` while in scope, and
// counts dismissal requests. `Dismiss()` calls the delegate synchronously, so
// tests can check whether a single event dismissed the surface without
// pumping the message loop.
class ScopedDismissRecorder : public UnboundedSurfaceWindow::Delegate {
 public:
  ScopedDismissRecorder(UnboundedSurfaceWindow* window,
                        UnboundedSurfaceWindow::Delegate* original_delegate)
      : window_(window->GetWeakPtr()), original_delegate_(original_delegate) {
    window->set_delegate(this);
  }
  ScopedDismissRecorder(const ScopedDismissRecorder&) = delete;
  ScopedDismissRecorder& operator=(const ScopedDismissRecorder&) = delete;
  ~ScopedDismissRecorder() override {
    if (window_) {
      window_->set_delegate(original_delegate_);
    }
  }

  // Returns the number of dismissal requests since the last call.
  int TakeDismissCount() { return std::exchange(dismiss_count_, 0); }

  // UnboundedSurfaceWindow::Delegate:
  void OnDismissRequested() override { ++dismiss_count_; }
  void OnWindowDestroyed() override {
    if (original_delegate_) {
      original_delegate_->OnWindowDestroyed();
    }
  }
  void OnTargetViewMoved() override {
    if (original_delegate_) {
      original_delegate_->OnTargetViewMoved();
    }
  }
  void OnLocalSurfaceIdChanged() override {
    if (original_delegate_) {
      original_delegate_->OnLocalSurfaceIdChanged();
    }
  }

 private:
  base::WeakPtr<UnboundedSurfaceWindow> window_;
  raw_ptr<UnboundedSurfaceWindow::Delegate> original_delegate_;
  int dismiss_count_ = 0;
};

}  // namespace

#if defined(USE_AURA)
// The native window can be destroyed under the surface (e.g. by the window
// manager). The surface must then be fully released: the root view no longer
// holds it, and the host of the requesting document goes away.
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       NativeWindowDestroyedExternally) {
  EXPECT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  ShowUnboundedElement(primary_main_frame_host());
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  ASSERT_TRUE(window->GetNativeWindow());
  ASSERT_TRUE(UnboundedSurfaceHostImpl::GetForCurrentDocument(
      primary_main_frame_host()));

  delete window->GetNativeWindow();
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return !primary_main_frame_host()->GetUnboundedSurfaceWindow(); }));
  EXPECT_TRUE(base::test::RunUntil([&] {
    return !UnboundedSurfaceHostImpl::GetForCurrentDocument(
        primary_main_frame_host());
  }));
}

namespace {

// Dispatches a key press with `target` as its target, regardless of which
// window has focus. The event runs through the pre-target handlers of
// `aura::Env`. Returns whether the event was marked handled.
bool DispatchKeyPress(aura::Window* target,
                      ui::KeyboardCode key_code,
                      int flags) {
  // `EF_IS_SYNTHESIZED` skips the IME, which would retarget the event to the
  // focused window.
  ui::KeyEvent event(ui::EventType::kKeyPressed, key_code,
                     flags | ui::EF_IS_SYNTHESIZED);
  ui::EventDispatchDetails details =
      static_cast<ui::EventDispatcherDelegate*>(target->GetHost()->dispatcher())
          ->DispatchEvent(target, &event);
  EXPECT_FALSE(details.dispatcher_destroyed);
  return event.handled();
}

}  // namespace

// A key press aimed at a window outside the owner view (e.g. a browser
// shortcut in another browser window) dismisses the surface, while a bare
// modifier key or a key aimed at the owner view does not.
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       DismissOnKeyPressOutsideOwnerView) {
  EXPECT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  Shell* other_shell = CreateBrowser();
  ASSERT_TRUE(other_shell);
  aura::Window* other_window = other_shell->window();
  ASSERT_TRUE(other_window);

  ShowUnboundedElement(primary_main_frame_host());
  WaitForFrameReady();
  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  ScopedDismissRecorder recorder(window, GetActiveHost());

  aura::Window* owner_window =
      web_contents()->GetRenderWidgetHostView()->GetNativeView();
  ASSERT_TRUE(owner_window);

  // A bare modifier key, such as the first key of a shortcut, does not
  // dismiss the surface.
  EXPECT_FALSE(
      DispatchKeyPress(other_window, ui::VKEY_CONTROL, ui::EF_CONTROL_DOWN));
  EXPECT_EQ(0, recorder.TakeDismissCount());

  // A key aimed at the owner view is left to `RenderWidgetHostImpl`, which
  // only dismisses for shortcuts consumed by the browser.
  DispatchKeyPress(owner_window, ui::VKEY_A, ui::EF_NONE);
  EXPECT_EQ(0, recorder.TakeDismissCount());

  // Ctrl+T aimed at another window dismisses the surface, and the event is
  // not consumed, so that the shortcut still runs.
  EXPECT_FALSE(DispatchKeyPress(other_window, ui::VKEY_T, ui::EF_CONTROL_DOWN));
  EXPECT_EQ(1, recorder.TakeDismissCount());

  // A key aimed at the browser UI around the owner view (e.g. the omnibox)
  // also dismisses the surface.
  EXPECT_FALSE(
      DispatchKeyPress(shell()->window(), ui::VKEY_T, ui::EF_CONTROL_DOWN));
  EXPECT_EQ(1, recorder.TakeDismissCount());
}

// Escape aimed at the host or surface window dismisses and consumes the event;
// Escape aimed at an unrelated window dismisses without swallowing the event.
// Also verifies uncanceled Escape destroys an OOPIF unbounded surface window.
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       EscapeKeyRoutingAndUnrelatedWindow) {
  EXPECT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("a.com", "/title1.html")));
  Shell* other_shell = CreateBrowser();
  ASSERT_TRUE(other_shell);
  aura::Window* other_window = other_shell->window();
  ASSERT_TRUE(other_window);

  ShowUnboundedElement(primary_main_frame_host());
  WaitForFrameReady();
  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  ASSERT_TRUE(window->GetNativeWindow());
  {
    ScopedDismissRecorder recorder(window, GetActiveHost());

    // Escape in an unrelated window dismisses the surface without consuming
    // the event so the other window still receives it.
    EXPECT_FALSE(DispatchKeyPress(other_window, ui::VKEY_ESCAPE, ui::EF_NONE));
    EXPECT_EQ(1, recorder.TakeDismissCount());

    // Escape in the surface's host window dismisses and consumes the event.
    EXPECT_TRUE(
        DispatchKeyPress(shell()->window(), ui::VKEY_ESCAPE, ui::EF_NONE));
    EXPECT_EQ(1, recorder.TakeDismissCount());

    // Escape on the surface window itself is consumed and forwarded to the
    // page, and dismisses the surface once the page doesn't consume it.
    EXPECT_TRUE(DispatchKeyPress(window->GetNativeWindow(), ui::VKEY_ESCAPE,
                                 ui::EF_NONE));
    EXPECT_EQ(0, recorder.TakeDismissCount());
    RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());
    EXPECT_EQ(1, recorder.TakeDismissCount());
  }

  // Verify real uncanceled Escape destroys an OOPIF unbounded surface.
  RenderFrameHost* iframe = AddUnboundedIframe(
      primary_main_frame_host(),
      embedded_test_server()->GetURL("b.com", "/title1.html"));
  ASSERT_TRUE(iframe);
  ASSERT_TRUE(iframe->IsCrossProcessSubframe());
  WaitForHitTestData(iframe);

  ShowUnboundedElement(iframe);
  WaitForFrameReady();
  MainThreadFrameObserver(iframe->GetRenderWidgetHost()).Wait();

  UnboundedSurfaceWindow* oopif_window = GetActiveWindow();
  ASSERT_TRUE(oopif_window);
  ASSERT_TRUE(oopif_window->GetNativeWindow());
  auto tracker = CreateDestructionTracker(*oopif_window);

  EXPECT_TRUE(DispatchKeyPress(oopif_window->GetNativeWindow(), ui::VKEY_ESCAPE,
                               ui::EF_NONE));
  WaitForDestruction(std::move(tracker));
  EXPECT_EQ(false, EvalJs(iframe,
                          "document.getElementById('target').matches("
                          "':unbounded')"));
}

// An Escape key press aimed at the owner view goes to the page first, and
// dismisses the surface only if the page doesn't consume the keydown. One
// aimed outside the owner view dismisses the surface right away.
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       EscapeKeyPressGoesToPageInOwnerView) {
  EXPECT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  Shell* other_shell = CreateBrowser();
  ASSERT_TRUE(other_shell);
  aura::Window* other_window = other_shell->window();
  ASSERT_TRUE(other_window);

  ShowUnboundedElement(primary_main_frame_host());
  WaitForFrameReady();
  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  ScopedDismissRecorder recorder(window, GetActiveHost());

  RenderWidgetHostImpl* render_widget_host =
      primary_main_frame_host()->GetRenderWidgetHost();
  aura::Window* owner_window =
      web_contents()->GetRenderWidgetHostView()->GetNativeView();
  ASSERT_TRUE(owner_window);

  // The page ignores the keydown, so the surface is dismissed once the
  // renderer acks it.
  DispatchKeyPress(owner_window, ui::VKEY_ESCAPE, ui::EF_NONE);
  EXPECT_EQ(0, recorder.TakeDismissCount());
  RunUntilInputProcessed(render_widget_host);
  EXPECT_EQ(1, recorder.TakeDismissCount());

  // The page consumes the keydown, so the surface stays open.
  ASSERT_TRUE(ExecJs(primary_main_frame_host(), R"(
    document.addEventListener('keydown', e => {
      if (e.key === 'Escape') {
        e.preventDefault();
      }
    });
  )"));
  DispatchKeyPress(owner_window, ui::VKEY_ESCAPE, ui::EF_NONE);
  RunUntilInputProcessed(render_widget_host);
  EXPECT_EQ(0, recorder.TakeDismissCount());

  // Escape aimed at the browser UI around the owner view (e.g. the omnibox)
  // dismisses the surface right away, and is consumed.
  EXPECT_TRUE(
      DispatchKeyPress(shell()->window(), ui::VKEY_ESCAPE, ui::EF_NONE));
  EXPECT_EQ(1, recorder.TakeDismissCount());

  // So does Escape aimed at another window.
  DispatchKeyPress(other_window, ui::VKEY_ESCAPE, ui::EF_NONE);
  EXPECT_EQ(1, recorder.TakeDismissCount());
}

// Deactivating the window that hosts the owner view, or a cancel-mode event
// (e.g. the system starting a drag or showing a menu), dismisses the surface.
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       DismissOnDeactivationAndCancelMode) {
  EXPECT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  ShowUnboundedElement(primary_main_frame_host());
  WaitForFrameReady();
  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  ScopedDismissRecorder recorder(window, GetActiveHost());

  aura::Window* host_window = shell()->window();
  ASSERT_TRUE(host_window);
  aura::Window* root_window = host_window->GetRootWindow();
  ASSERT_TRUE(root_window);

  root_window->GetHost()->dispatcher()->DispatchCancelModeEvent();
  EXPECT_EQ(1, recorder.TakeDismissCount());

  wm::ActivationClient* activation_client =
      wm::GetActivationClient(root_window);
  ASSERT_TRUE(activation_client);
  // Activating the window that hosts the owner view keeps the surface open.
  activation_client->ActivateWindow(host_window);
  ASSERT_EQ(host_window, activation_client->GetActiveWindow());
  EXPECT_EQ(0, recorder.TakeDismissCount());

  // Move focus from the owner view to other browser UI in the same window
  // (e.g. the omnibox), as when the surface opened on hover without taking
  // focus. Blurring the owner view requests a dismissal of its own, so
  // discard it.
  aura::test::TestWindowDelegate browser_ui_delegate;
  aura::Window browser_ui_window(&browser_ui_delegate);
  browser_ui_window.Init(ui::LAYER_NOT_DRAWN);
  host_window->AddChild(&browser_ui_window);
  browser_ui_window.SetBounds(gfx::Rect(0, 0, 10, 10));
  browser_ui_window.Show();
  browser_ui_window.Focus();
  ASSERT_TRUE(browser_ui_window.HasFocus());
  recorder.TakeDismissCount();

  activation_client->ActivateWindow(nullptr);
  EXPECT_NE(host_window, activation_client->GetActiveWindow());
  EXPECT_EQ(1, recorder.TakeDismissCount());
}

// Clicking inside a child popup window (such as an <input type=date> picker)
// belonging to the owner view must not dismiss the unbounded surface.
IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       ClickInsideChildPopupWindowDoesNotDismiss) {
  EXPECT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));

  std::string script = R"(
    document.body.innerHTML = `
      <div id="target" style="width:200px; height:200px;" unbounded>
        <input id="d" type="date">
      </div>
    `;
    document.getElementById('target').showUnboundedElement();
  )";
  ASSERT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  ScopedDismissRecorder recorder(window, GetActiveHost());

  WaitForHitTestData(primary_main_frame_host());
  ShowPopupWidgetWaiter waiter(web_contents(), primary_main_frame_host());
  ASSERT_TRUE(ExecJs(primary_main_frame_host(),
                     "document.getElementById('d').showPicker();"));
  waiter.Wait();

  int popup_process_id =
      primary_main_frame_host()->GetProcess()->GetDeprecatedID();
  int popup_routing_id = waiter.last_routing_id();
  auto* popup =
      RenderWidgetHostImpl::FromID(popup_process_id, popup_routing_id);
  ASSERT_TRUE(popup);
  ASSERT_TRUE(popup->GetView());
  aura::Window* popup_window = popup->GetView()->GetNativeView();
  ASSERT_TRUE(popup_window);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return popup_window->IsVisible() && popup_window->GetRootWindow();
  }));

  // Click inside the popup window.
  gfx::Point click_point =
      popup_window->GetBoundsInScreen().origin() + gfx::Vector2d(5, 5);
  ui::test::EventGenerator generator(popup_window->GetRootWindow());
  generator.MoveMouseTo(click_point);
  generator.ClickLeftButton();

  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());

  // The unbounded surface must not be dismissed.
  EXPECT_EQ(0, recorder.TakeDismissCount());
  std::string get_style =
      "getComputedStyle(document.getElementById('target')).visibility";
  EXPECT_EQ("visible", EvalJs(primary_main_frame_host(), get_style));
}
#endif  // defined(USE_AURA)

IN_PROC_BROWSER_TEST_P(UnboundedElementBrowserTest,
                       UnhandledKeyPressDoesNotDismissSurface) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    document.body.innerHTML = `
      <div id="target" style="width:50px; height:50px;" unbounded></div>
    `;
    document.getElementById('target').showUnboundedElement();
  )";
  ASSERT_TRUE(ExecJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  ScopedDismissRecorder recorder(window, GetActiveHost());

  // Typing normal keys or unhandled navigation keys while focus is in the
  // WebContents must not dismiss the surface.
  SimulateKeyPress(web_contents(), ui::DomKey::FromCharacter('a'),
                   ui::DomCode::US_A, ui::VKEY_A, false, false, false, false);
  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());

  SimulateKeyPress(web_contents(), ui::DomKey::ARROW_DOWN,
                   ui::DomCode::ARROW_DOWN, ui::VKEY_DOWN, false, false, false,
                   false);
  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());

  EXPECT_EQ(0, recorder.TakeDismissCount());
  std::string get_style =
      "getComputedStyle(document.getElementById('target')).visibility";
  EXPECT_EQ("visible", EvalJs(primary_main_frame_host(), get_style));
}

INSTANTIATE_TEST_SUITE_P(All, UnboundedElementBrowserTest, testing::Bool());

#if defined(USE_AURA) || BUILDFLAG(IS_MAC)

namespace {

// Dispatches a mouse event of `type` at `screen_point` through `window`, the
// way the platform window does for pointer events over the surface.
void RouteMouseEventOverSurfaceWindow(UnboundedSurfaceWindow* window,
                                      blink::WebInputEvent::Type type,
                                      const gfx::Point& screen_point) {
  blink::WebMouseEvent event = blink::SyntheticWebMouseEventBuilder::Build(
      type, screen_point.x(), screen_point.y(), 0);
  event.button = blink::WebMouseEvent::Button::kNoButton;
  event.SetPositionInScreen(screen_point.x(), screen_point.y());
  window->RouteMouseEvent(event);
}

}  // namespace

// Cursor bookkeeping for a surface requested by a cross-site iframe. Mouse
// events over the surface bypass RenderWidgetHostInputEventRouter, so the
// CursorManager has to be told which view is under the cursor by other means.
// `unbounded_subframe.html` places the iframe at (50, 50) with size 100x100 in
// the main frame; the unbounded element covers (170, 170)-(220, 220) in root
// coordinates, outside the iframe.
class UnboundedElementCursorBrowserTest : public UnboundedElementBrowserTest {
 protected:
  // A point in the main frame, away from the iframe.
  static constexpr gfx::Point kMainFramePoint{10, 10};
  // A point inside the iframe, away from its button and unbounded element.
  static constexpr gfx::Point kIframePoint{100, 120};

  // Loads the page and caches its frames and views.
  void LoadCrossSiteIframePage() {
    GURL url(
        embedded_test_server()->GetURL("a.com", "/unbounded_subframe.html"));
    ASSERT_TRUE(NavigateToURL(shell(), url));
    iframe_ = ChildFrameAt(primary_main_frame_host(), 0);
    ASSERT_TRUE(iframe_);
    ASSERT_TRUE(WaitForLoadStop(web_contents()));
    WaitForHitTestData(iframe_);

    root_view_ = static_cast<RenderWidgetHostViewBase*>(
        primary_main_frame_host()->GetRenderWidgetHost()->GetView());
    child_view_ = static_cast<RenderFrameHostImpl*>(iframe_)
                      ->GetRenderWidgetHost()
                      ->GetView();
    ASSERT_TRUE(child_view_);
    ASSERT_TRUE(child_view_->IsRenderWidgetHostViewChildFrame());
    ASSERT_TRUE(cursor_manager());
  }

  void OpenSurfaceFromCrossSiteIframe() {
    ASSERT_NO_FATAL_FAILURE(LoadCrossSiteIframePage());
    ASSERT_TRUE(ExecJs(iframe_, "window.openUnbounded()"));
    UnboundedSurfaceWindow* window = GetActiveWindow();
    ASSERT_TRUE(window);
    window_ = window->GetWeakPtr();
    MainThreadFrameObserver frame_observer(iframe_->GetRenderWidgetHost());
    frame_observer.Wait();
    ASSERT_EQ(child_view_, window_->GetTargetView());
  }

  // Opens a surface from the main frame of the same page, covering
  // (300, 300)-(350, 350) in root coordinates.
  void OpenSurfaceFromMainFrame() {
    ASSERT_NO_FATAL_FAILURE(LoadCrossSiteIframePage());
    ASSERT_TRUE(ExecJs(primary_main_frame_host(), R"(
      const target = document.createElement('div');
      target.id = 'main_target';
      target.setAttribute('unbounded', '');
      target.style.cssText =
          'position:absolute; top:300px; left:300px; width:50px; height:50px;';
      document.body.appendChild(target);
      target.showUnboundedElement();
    )"));
    UnboundedSurfaceWindow* window = GetActiveWindow();
    ASSERT_TRUE(window);
    window_ = window->GetWeakPtr();
    MainThreadFrameObserver frame_observer(
        primary_main_frame_host()->GetRenderWidgetHost());
    frame_observer.Wait();
    ASSERT_EQ(root_view_, window_->GetTargetView());
  }

  // Screen position of the center of the main frame's unbounded element.
  gfx::Point MainFrameSurfaceScreenPoint() {
    return root_view_->GetViewBounds().origin() + gfx::Vector2d(325, 325);
  }

  input::CursorManager* cursor_manager() {
    return root_view_->GetCursorManager();
  }

  ui::mojom::CursorType last_displayed_cursor() {
    return CursorUtils::GetLastCursorForWebContents(web_contents());
  }

  // Screen position of the center of the button inside the unbounded element.
  gfx::Point FlyoutButtonScreenPoint() {
    constexpr char kCenter[] = R"(
      (() => {
        const r = document.getElementById('flyout_btn').getBoundingClientRect();
        return [r.left + r.width / 2, r.top + r.height / 2];
      })()
    )";
    base::ListValue center = EvalJs(iframe_, kCenter).ExtractList().Clone();
    gfx::PointF center_in_child(center[0].GetDouble(), center[1].GetDouble());
    gfx::PointF center_in_root =
        child_view_->TransformPointToRootCoordSpaceF(center_in_child);
    return gfx::ToRoundedPoint(
        gfx::PointF(root_view_->GetViewBounds().origin()) +
        center_in_root.OffsetFromOrigin());
  }

  // Routes a mouse event of `type` over the button inside the unbounded
  // element, the way the platform window does for pointer events over the
  // surface, and waits for the iframe to process it.
  void RouteMouseEventOverSurface(blink::WebInputEvent::Type type) {
    ASSERT_TRUE(window_);
    RouteMouseEventOverSurfaceWindow(window_.get(), type,
                                     FlyoutButtonScreenPoint());
    RunUntilInputProcessed(iframe_->GetRenderWidgetHost());
  }

  void MoveOverSurface() {
    RouteMouseEventOverSurface(blink::WebInputEvent::Type::kMouseMove);
  }

  // Routes a mouse move at `point_in_root` through the input event router,
  // which is expected to target `target`.
  void MoveOverRootView(const gfx::Point& point_in_root,
                        RenderFrameHost* target) {
    SimulateMouseEvent(web_contents(), blink::WebInputEvent::Type::kMouseMove,
                       point_in_root);
    RunUntilInputProcessed(target->GetRenderWidgetHost());
  }

#if defined(USE_AURA) && !BUILDFLAG(IS_CASTOS)
  // Returns the CursorClient attached to `root_window`, installing a
  // RecordingCursorClient in `owned_cursor_client` on ChromeOS where
  // content_shell does not install one by default.
  aura::client::CursorClient* GetOrInstallCursorClient(
      aura::Window* root_window,
      std::unique_ptr<RecordingCursorClient>& owned_cursor_client) {
    aura::client::CursorClient* cursor_client =
        aura::client::GetCursorClient(root_window);
#if BUILDFLAG(IS_CHROMEOS)
    if (!cursor_client) {
      owned_cursor_client =
          std::make_unique<RecordingCursorClient>(root_window);
      cursor_client = owned_cursor_client.get();
    }
#endif
    return cursor_client;
  }

  static ui::Cursor CreateTopHotspotCustomCursor() {
    SkBitmap bitmap;
    bitmap.allocN32Pixels(64, 64);
    bitmap.eraseColor(SK_ColorBLUE);
    return ui::Cursor::NewCustom(std::move(bitmap), gfx::Point(32, 0), 1.0f);
  }
#endif  // defined(USE_AURA) && !BUILDFLAG(IS_CASTOS)

  // Reset in TearDownOnMainThread(): the views and frame go away with the
  // renderer before the fixture is destroyed.
  void TearDownOnMainThread() override {
    UnboundedElementBrowserTest::TearDownOnMainThread();
    iframe_ = nullptr;
    root_view_ = nullptr;
    child_view_ = nullptr;
  }

  raw_ptr<RenderFrameHost> iframe_ = nullptr;
  raw_ptr<RenderWidgetHostViewBase> root_view_ = nullptr;
  raw_ptr<RenderWidgetHostViewBase> child_view_ = nullptr;
  base::WeakPtr<UnboundedSurfaceWindow> window_;
};

// Moving the pointer over the surface makes the iframe the view under the
// cursor, so a cursor update from the iframe is displayed.
IN_PROC_BROWSER_TEST_P(UnboundedElementCursorBrowserTest,
                       SurfaceMouseMoveUpdatesViewUnderCursor) {
  ASSERT_NO_FATAL_FAILURE(OpenSurfaceFromCrossSiteIframe());
  EXPECT_TRUE(cursor_manager()->IsViewUnderCursor(root_view_));
  ASSERT_TRUE(ExecJs(
      iframe_, "document.getElementById('flyout_btn').style.cursor = 'text'"));

  ASSERT_NO_FATAL_FAILURE(MoveOverSurface());
  EXPECT_TRUE(cursor_manager()->IsViewUnderCursor(child_view_));

  EXPECT_TRUE(base::test::RunUntil([&] {
    return last_displayed_cursor() == ui::mojom::CursorType::kIBeam;
  }));
  ui::Cursor cursor;
  EXPECT_TRUE(cursor_manager()->GetCursorForTesting(child_view_, cursor));
  EXPECT_EQ(ui::mojom::CursorType::kIBeam, cursor.type());
}

// Pointer path iframe -> surface -> iframe: the iframe stays the view under
// the cursor, its `:hover` state is updated as the pointer moves onto the
// surface and back into the iframe, and its cursor updates keep being
// displayed.
IN_PROC_BROWSER_TEST_P(UnboundedElementCursorBrowserTest,
                       IframeToSurfaceToIframeKeepsIframeUnderCursor) {
  ASSERT_NO_FATAL_FAILURE(OpenSurfaceFromCrossSiteIframe());

  MoveOverRootView(kIframePoint, iframe_);
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return cursor_manager()->IsViewUnderCursor(child_view_); }));
  EXPECT_TRUE(base::test::RunUntil([&] {
    return last_displayed_cursor() == ui::mojom::CursorType::kPointer;
  }));
  EXPECT_EQ(true,
            EvalJs(iframe_, "document.documentElement.matches(':hover')"));

  ASSERT_NO_FATAL_FAILURE(MoveOverSurface());
  EXPECT_TRUE(cursor_manager()->IsViewUnderCursor(child_view_));
  EXPECT_EQ(true, EvalJs(iframe_,
                         "document.getElementById('flyout_btn')"
                         ".matches(':hover')"));

  // Leaving the surface clears the override, falling back to the router's last
  // view under the cursor (`child_view_`), and clears `:hover` inside the
  // iframe until the next move over the iframe.
  ASSERT_NO_FATAL_FAILURE(
      RouteMouseEventOverSurface(blink::WebInputEvent::Type::kMouseLeave));
  EXPECT_TRUE(cursor_manager()->IsViewUnderCursor(child_view_));
  EXPECT_EQ(false, EvalJs(iframe_,
                          "document.getElementById('flyout_btn')"
                          ".matches(':hover')"));

  ASSERT_TRUE(
      ExecJs(iframe_, "document.documentElement.style.cursor = 'text'"));
  MoveOverRootView(kIframePoint, iframe_);
  EXPECT_TRUE(cursor_manager()->IsViewUnderCursor(child_view_));
  EXPECT_EQ(true,
            EvalJs(iframe_, "document.documentElement.matches(':hover')"));
  EXPECT_TRUE(base::test::RunUntil([&] {
    return last_displayed_cursor() == ui::mojom::CursorType::kIBeam;
  }));
}

// Pointer path main frame (or iframe) -> surface -> main frame: the root view
// becomes the view under the cursor again regardless of whether the surface's
// kMouseLeave arrives before or after the root window's kMouseMove.
IN_PROC_BROWSER_TEST_P(UnboundedElementCursorBrowserTest,
                       MainFrameToSurfaceToMainFrameRestoresRootUnderCursor) {
  ASSERT_NO_FATAL_FAILURE(OpenSurfaceFromCrossSiteIframe());

  // Leave-before-move ordering: kMouseLeave on the surface arrives before
  // kMouseMove on the root window.
  MoveOverRootView(kMainFramePoint, primary_main_frame_host());
  EXPECT_TRUE(cursor_manager()->IsViewUnderCursor(root_view_));

  ASSERT_NO_FATAL_FAILURE(MoveOverSurface());
  EXPECT_TRUE(cursor_manager()->IsViewUnderCursor(child_view_));

  ASSERT_NO_FATAL_FAILURE(
      RouteMouseEventOverSurface(blink::WebInputEvent::Type::kMouseLeave));
  EXPECT_TRUE(cursor_manager()->IsViewUnderCursor(root_view_));
  MoveOverRootView(kMainFramePoint, primary_main_frame_host());
  EXPECT_TRUE(cursor_manager()->IsViewUnderCursor(root_view_));

  // Move-before-leave ordering starting from the iframe: kMouseMove on the
  // root window arrives before kMouseLeave on the surface.
  MoveOverRootView(kIframePoint, iframe_);
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return cursor_manager()->IsViewUnderCursor(child_view_); }));

  ASSERT_NO_FATAL_FAILURE(MoveOverSurface());
  EXPECT_TRUE(cursor_manager()->IsViewUnderCursor(child_view_));

  MoveOverRootView(kMainFramePoint, primary_main_frame_host());
  ASSERT_NO_FATAL_FAILURE(
      RouteMouseEventOverSurface(blink::WebInputEvent::Type::kMouseLeave));
  EXPECT_TRUE(cursor_manager()->IsViewUnderCursor(root_view_));

  ASSERT_TRUE(ExecJs(primary_main_frame_host(),
                     "document.documentElement.style.cursor = 'text'"));
  MoveOverRootView(kMainFramePoint, primary_main_frame_host());
  EXPECT_TRUE(base::test::RunUntil([&] {
    return last_displayed_cursor() == ui::mojom::CursorType::kIBeam;
  }));
}

// Dismissing the surface while the pointer is over it hands the cursor back to
// the root view and restores the root view's displayed cursor.
IN_PROC_BROWSER_TEST_P(UnboundedElementCursorBrowserTest,
                       DismissWhileOverSurfaceRestoresRootUnderCursor) {
  ASSERT_NO_FATAL_FAILURE(OpenSurfaceFromCrossSiteIframe());
  ASSERT_TRUE(ExecJs(
      iframe_, "document.getElementById('flyout_btn').style.cursor = 'text'"));

  ASSERT_NO_FATAL_FAILURE(MoveOverSurface());
  EXPECT_TRUE(cursor_manager()->IsViewUnderCursor(child_view_));
  EXPECT_TRUE(base::test::RunUntil([&] {
    return last_displayed_cursor() == ui::mojom::CursorType::kIBeam;
  }));

  window_->Dismiss();
  EXPECT_TRUE(base::test::RunUntil([&] { return !window_; }));
  EXPECT_TRUE(cursor_manager()->IsViewUnderCursor(root_view_));
  EXPECT_TRUE(base::test::RunUntil([&] {
    return last_displayed_cursor() == ui::mojom::CursorType::kPointer;
  }));
}

// Dismissing the surface after the pointer went back to the iframe must leave
// the iframe as the view under the cursor; the destructor only hands the
// cursor back while the pointer is still over the surface.
IN_PROC_BROWSER_TEST_P(UnboundedElementCursorBrowserTest,
                       DismissAfterLeavingSurfaceKeepsIframeUnderCursor) {
  ASSERT_NO_FATAL_FAILURE(OpenSurfaceFromCrossSiteIframe());

  ASSERT_NO_FATAL_FAILURE(MoveOverSurface());
  // The platform sends a leave to the surface window when the pointer exits
  // it, before the move over the iframe reaches the router.
  ASSERT_NO_FATAL_FAILURE(
      RouteMouseEventOverSurface(blink::WebInputEvent::Type::kMouseLeave));
  MoveOverRootView(kIframePoint, iframe_);
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return cursor_manager()->IsViewUnderCursor(child_view_); }));

  window_->Dismiss();
  EXPECT_TRUE(base::test::RunUntil([&] { return !window_; }));
  EXPECT_TRUE(cursor_manager()->IsViewUnderCursor(child_view_));

  ASSERT_TRUE(
      ExecJs(iframe_, "document.documentElement.style.cursor = 'text'"));
  MoveOverRootView(kIframePoint, iframe_);
  EXPECT_TRUE(base::test::RunUntil([&] {
    return last_displayed_cursor() == ui::mojom::CursorType::kIBeam;
  }));
}

// Removing the iframe that owns the surface while the pointer is over it
// destroys the iframe's view and the surface; the root view ends up as the
// view under the cursor and restores the root view's displayed cursor.
IN_PROC_BROWSER_TEST_P(UnboundedElementCursorBrowserTest,
                       IframeRemovalWhileOverSurfaceRestoresRootUnderCursor) {
  ASSERT_NO_FATAL_FAILURE(OpenSurfaceFromCrossSiteIframe());
  ASSERT_TRUE(ExecJs(
      iframe_, "document.getElementById('flyout_btn').style.cursor = 'text'"));

  ASSERT_NO_FATAL_FAILURE(MoveOverSurface());
  EXPECT_TRUE(cursor_manager()->IsViewUnderCursor(child_view_));
  EXPECT_TRUE(base::test::RunUntil([&] {
    return last_displayed_cursor() == ui::mojom::CursorType::kIBeam;
  }));

  // The iframe and its view go away below.
  iframe_ = nullptr;
  child_view_ = nullptr;
  ASSERT_TRUE(ExecJs(primary_main_frame_host(),
                     "document.getElementById('test_iframe').remove()"));
  EXPECT_TRUE(base::test::RunUntil([&] { return !window_; }));
  EXPECT_TRUE(cursor_manager()->IsViewUnderCursor(root_view_));
  EXPECT_TRUE(base::test::RunUntil([&] {
    return last_displayed_cursor() == ui::mojom::CursorType::kPointer;
  }));
}

// Tearing down the root view (here through a main frame renderer crash)
// while the pointer is over an iframe-owned surface must not touch the root
// view's platform widget, which may already be gone.
IN_PROC_BROWSER_TEST_P(UnboundedElementCursorBrowserTest,
                       CrashTabWhileOverIframeSurfaceDoesNotCrash) {
  ASSERT_NO_FATAL_FAILURE(OpenSurfaceFromCrossSiteIframe());

  ASSERT_NO_FATAL_FAILURE(MoveOverSurface());
  EXPECT_TRUE(cursor_manager()->IsViewUnderCursor(child_view_));

  // All views go away below.
  iframe_ = nullptr;
  child_view_ = nullptr;
  root_view_ = nullptr;
  CrashTab(web_contents());
  EXPECT_TRUE(base::test::RunUntil([&] { return !window_; }));
}

// A surface owned by the main frame: moving from the iframe onto the surface
// makes the root view the view under the cursor and restores the root view's
// displayed cursor.
IN_PROC_BROWSER_TEST_P(UnboundedElementCursorBrowserTest,
                       MainFrameSurfaceMoveFromIframeMakesRootUnderCursor) {
  ASSERT_NO_FATAL_FAILURE(OpenSurfaceFromMainFrame());
  ASSERT_TRUE(
      ExecJs(iframe_, "document.documentElement.style.cursor = 'text'"));

  MoveOverRootView(kIframePoint, iframe_);
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return cursor_manager()->IsViewUnderCursor(child_view_); }));
  EXPECT_TRUE(base::test::RunUntil([&] {
    return last_displayed_cursor() == ui::mojom::CursorType::kIBeam;
  }));

  RouteMouseEventOverSurfaceWindow(window_.get(),
                                   blink::WebInputEvent::Type::kMouseMove,
                                   MainFrameSurfaceScreenPoint());
  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());
  EXPECT_TRUE(cursor_manager()->IsViewUnderCursor(root_view_));
  EXPECT_TRUE(base::test::RunUntil([&] {
    return last_displayed_cursor() == ui::mojom::CursorType::kPointer;
  }));
}

// If a surface never saw kMouseLeave before another view (e.g. a cross-site
// iframe) became the router's view under the cursor, dismissing the surface
// clears the override and reveals that other view rather than resetting to
// `parent_view_`.
IN_PROC_BROWSER_TEST_P(UnboundedElementCursorBrowserTest,
                       DismissWithoutMouseLeavePreservesOtherViewUnderCursor) {
  ASSERT_NO_FATAL_FAILURE(OpenSurfaceFromMainFrame());
  ASSERT_TRUE(
      ExecJs(iframe_, "document.documentElement.style.cursor = 'text'"));

  RouteMouseEventOverSurfaceWindow(window_.get(),
                                   blink::WebInputEvent::Type::kMouseMove,
                                   MainFrameSurfaceScreenPoint());
  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());
  EXPECT_TRUE(cursor_manager()->IsViewUnderCursor(root_view_));

  // Move onto the cross-site iframe without routing kMouseLeave to `window_`,
  // then dismiss `window_`: clearing the override reveals `child_view_`.
  MoveOverRootView(kIframePoint, iframe_);
  window_->Dismiss();
  EXPECT_TRUE(base::test::RunUntil([&] { return !window_; }));
  EXPECT_TRUE(cursor_manager()->IsViewUnderCursor(child_view_));
  EXPECT_TRUE(base::test::RunUntil([&] {
    return last_displayed_cursor() == ui::mojom::CursorType::kIBeam;
  }));
}

// While pointer lock is active on the root view, mouse moves over an
// unbounded surface do not override the view under the cursor.
IN_PROC_BROWSER_TEST_P(UnboundedElementCursorBrowserTest,
                       PointerLockPreventsViewUnderCursorOverride) {
  ASSERT_NO_FATAL_FAILURE(OpenSurfaceFromCrossSiteIframe());
  EXPECT_TRUE(cursor_manager()->IsViewUnderCursor(root_view_));

  ASSERT_EQ(blink::mojom::PointerLockResult::kSuccess,
            root_view_->LockPointer(/*request_unadjusted_movement=*/false));
  ASSERT_TRUE(root_view_->IsPointerLocked());

  ASSERT_NO_FATAL_FAILURE(MoveOverSurface());
  EXPECT_TRUE(cursor_manager()->IsViewUnderCursor(root_view_));
  EXPECT_FALSE(cursor_manager()->IsViewUnderCursor(child_view_));

  root_view_->UnlockPointer();
  ASSERT_FALSE(root_view_->IsPointerLocked());

  ASSERT_NO_FATAL_FAILURE(MoveOverSurface());
  EXPECT_TRUE(cursor_manager()->IsViewUnderCursor(child_view_));
}

#if defined(USE_AURA) && !BUILDFLAG(IS_CASTOS)
// Moving the pointer over the surface through the Aura event pipeline shows
// the cursor the renderer requested for that spot, as the surface window hands
// out the owner view's cursor to the root window's event filter. This does not
// depend on where the OS pointer really is, unlike the push path through
// RenderWidgetHostViewAura::DisplayCursor().
IN_PROC_BROWSER_TEST_P(UnboundedElementCursorBrowserTest,
                       AuraCursorClientShowsRendererCursorOverSurface) {
  ASSERT_NO_FATAL_FAILURE(OpenSurfaceFromCrossSiteIframe());
  ASSERT_TRUE(ExecJs(
      iframe_, "document.getElementById('flyout_btn').style.cursor = 'text'"));

  aura::Window* surface_window = window_->GetNativeWindow();
  ASSERT_TRUE(surface_window);
  // On desktop Aura the surface is a top-level window with its own root.
  aura::Window* surface_root = surface_window->GetRootWindow();
  ASSERT_TRUE(surface_root);
  // content_shell installs a cursor client on desktop Aura (through
  // DesktopNativeWidgetAura) but not on ChromeOS; provide one there so the
  // event filter has something to drive.
  std::unique_ptr<RecordingCursorClient> owned_cursor_client;
  aura::client::CursorClient* cursor_client =
      aura::client::GetCursorClient(surface_root);
#if BUILDFLAG(IS_CHROMEOS)
  ASSERT_FALSE(cursor_client);
  owned_cursor_client = std::make_unique<RecordingCursorClient>(surface_root);
  cursor_client = owned_cursor_client.get();
#else
  ASSERT_TRUE(cursor_client);
#endif

  const gfx::Point point_over_surface = FlyoutButtonScreenPoint();
  ui::test::EventGenerator generator(surface_root);
  generator.MoveMouseTo(point_over_surface);
  RunUntilInputProcessed(iframe_->GetRenderWidgetHost());
  EXPECT_TRUE(cursor_manager()->IsViewUnderCursor(child_view_));

  // The renderer answers the move with the I-beam, which the owner view caches
  // and the surface window reports from then on.
  EXPECT_TRUE(base::test::RunUntil([&] {
    return last_displayed_cursor() == ui::mojom::CursorType::kIBeam;
  }));
  EXPECT_EQ(ui::mojom::CursorType::kIBeam,
            surface_window->delegate()->GetCursor(gfx::Point()).type());

  // The next move over the surface makes the event filter show it. Plant a
  // different cursor first so the check cannot pass on a stale value.
  cursor_client->SetCursor(ui::Cursor(ui::mojom::CursorType::kPointer));
  ASSERT_EQ(ui::mojom::CursorType::kPointer, cursor_client->GetCursor().type());
  generator.MoveMouseTo(point_over_surface + gfx::Vector2d(1, 1));
  RunUntilInputProcessed(iframe_->GetRenderWidgetHost());
  EXPECT_EQ(ui::mojom::CursorType::kIBeam, cursor_client->GetCursor().type());
}

class UnboundedElementCustomCursorContainmentBrowserTest
    : public UnboundedElementCursorBrowserTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    UnboundedElementCursorBrowserTest::SetUpCommandLine(command_line);
    // Initialized here (after UnboundedElementBrowserTest::SetUp() initializes
    // its ScopedFeatureList, and before BrowserTestBase launches threads) so
    // ScopedFeatureList teardown obeys strict LIFO order.
    containment_feature_list_.InitAndEnableFeature(
        input::features::kCustomCursorViewportContainment);
  }

 private:
  base::test::ScopedFeatureList containment_feature_list_;
};

IN_PROC_BROWSER_TEST_P(UnboundedElementCustomCursorContainmentBrowserTest,
                       AuraCursorClientAllowsInteriorCustomCursorOverSurface) {
  ASSERT_NO_FATAL_FAILURE(OpenSurfaceFromMainFrame());
  ASSERT_TRUE(ExecJs(primary_main_frame_host(), R"(
    document.getElementById('main_target').style.cursor =
        "url(\"data:image/svg+xml,<svg xmlns='http://www.w3.org/2000/svg' " +
        "width='64' height='64'><rect width='64' height='64' fill='green'/>" +
        "</svg>\") 32 32, auto";
  )"));

  aura::Window* surface_window = window_->GetNativeWindow();
  ASSERT_TRUE(surface_window);
  aura::Window* surface_root = surface_window->GetRootWindow();
  ASSERT_TRUE(surface_root);
  std::unique_ptr<RecordingCursorClient> owned_surface_cursor_client;
  aura::client::CursorClient* surface_cursor_client =
      GetOrInstallCursorClient(surface_root, owned_surface_cursor_client);
  ASSERT_TRUE(surface_cursor_client);

  // Hover at (25, 25) in surface-local coordinates = (325, 325) in root_view_
  // coordinates. Even though surface-local (25, 25) is smaller than hotspot
  // (32, 32), root-relative (325, 325) fully contains the 64x64 cursor.
  const gfx::Point interior_point = MainFrameSurfaceScreenPoint();
  ui::test::EventGenerator surface_generator(surface_root);
  surface_generator.MoveMouseTo(interior_point);
  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());
  ASSERT_TRUE(base::test::RunUntil([&] {
    return last_displayed_cursor() == ui::mojom::CursorType::kCustom;
  }));

  surface_cursor_client->SetCursor(ui::Cursor(ui::mojom::CursorType::kPointer));
  surface_generator.MoveMouseTo(interior_point + gfx::Vector2d(1, 1));
  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());
  EXPECT_EQ(ui::mojom::CursorType::kCustom,
            surface_cursor_client->GetCursor().type());
}

IN_PROC_BROWSER_TEST_P(
    UnboundedElementCustomCursorContainmentBrowserTest,
    AuraCursorClientSuppressesEdgeCustomCursorAndDragOverSurface) {
  ASSERT_NO_FATAL_FAILURE(LoadCrossSiteIframePage());

  // Open an unbounded element near the top edge of root_view_ (top: 5px) with a
  // 64x64 custom cursor (hotspot 32, 32).
  ASSERT_TRUE(ExecJs(primary_main_frame_host(), R"(
    const edgeTarget = document.createElement('div');
    edgeTarget.id = 'edge_target';
    edgeTarget.setAttribute('unbounded', '');
    edgeTarget.style.cssText =
        'position:absolute; top:5px; left:300px; width:50px; height:50px; ' +
        'cursor: url("data:image/svg+xml,<svg xmlns=\'http://www.w3.org/2000/svg\' ' +
        'width=\'64\' height=\'64\'><rect width=\'64\' height=\'64\' fill=\'green\'/>' +
        '</svg>") 32 32, auto;';
    document.body.appendChild(edgeTarget);
    edgeTarget.showUnboundedElement();
  )"));
  UnboundedSurfaceWindow* edge_window = GetActiveWindow();
  ASSERT_TRUE(edge_window);
  window_ = edge_window->GetWeakPtr();
  MainThreadFrameObserver edge_frame_observer(
      primary_main_frame_host()->GetRenderWidgetHost());
  edge_frame_observer.Wait();

  aura::Window* edge_surface_root = window_->GetNativeWindow()->GetRootWindow();
  ASSERT_TRUE(edge_surface_root);
  std::unique_ptr<RecordingCursorClient> owned_edge_cursor_client;
  aura::client::CursorClient* edge_cursor_client =
      GetOrInstallCursorClient(edge_surface_root, owned_edge_cursor_client);
  ASSERT_TRUE(edge_cursor_client);

  // First hover an interior point on edgeTarget (y=40, where y - hotspot.y = 8)
  // to verify the asynchronous SVG custom cursor decoded and reached the
  // browser before testing suppression near the top edge.
  ui::test::EventGenerator edge_generator(edge_surface_root);
  edge_generator.MoveMouseTo(root_view_->GetViewBounds().origin() +
                             gfx::Vector2d(325, 40));
  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());
  ASSERT_TRUE(base::test::RunUntil([&] {
    return last_displayed_cursor() == ui::mojom::CursorType::kCustom;
  }));
  edge_generator.MoveMouseTo(root_view_->GetViewBounds().origin() +
                             gfx::Vector2d(325, 41));
  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());
  ASSERT_EQ(ui::mojom::CursorType::kCustom,
            edge_cursor_client->GetCursor().type());

  // Moving to y=20 causes the 64x64 cursor (hotspot 32, 32) to extend above y=0
  // and must transition both CursorManager and Aura's CursorClient to kPointer.
  edge_generator.MoveMouseTo(root_view_->GetViewBounds().origin() +
                             gfx::Vector2d(325, 20));
  RunUntilInputProcessed(primary_main_frame_host()->GetRenderWidgetHost());
  EXPECT_EQ(ui::mojom::CursorType::kPointer, last_displayed_cursor());
  EXPECT_EQ(ui::mojom::CursorType::kPointer,
            edge_cursor_client->GetCursor().type());

  // Pressing on the unbounded surface with a top-hotspot custom cursor (valid
  // at y=20) and dragging upward across y=0 must also update CursorClient to
  // kPointer via WindowEventDispatcher::mouse_pressed_handler().
  primary_main_frame_host()->GetRenderWidgetHost()->SetCursor(
      CreateTopHotspotCustomCursor());
  edge_generator.PressLeftButton();
  EXPECT_EQ(ui::mojom::CursorType::kCustom, last_displayed_cursor());
  EXPECT_EQ(ui::mojom::CursorType::kCustom,
            edge_cursor_client->GetCursor().type());

  edge_generator.MoveMouseTo(root_view_->GetViewBounds().origin() +
                             gfx::Vector2d(325, -10));
  EXPECT_EQ(ui::mojom::CursorType::kPointer, last_displayed_cursor());
  EXPECT_EQ(ui::mojom::CursorType::kPointer,
            edge_cursor_client->GetCursor().type());
  edge_generator.ReleaseLeftButton();
}

IN_PROC_BROWSER_TEST_P(
    UnboundedElementCustomCursorContainmentBrowserTest,
    AuraCursorClientSuppressesCustomCursorOnCapturedRootDrag) {
  ASSERT_NO_FATAL_FAILURE(LoadCrossSiteIframePage());

  // Verify that dragging upward above y=0 while mouse capture is held on
  // root_view_ updates Aura's CursorClient to kPointer immediately.
  aura::Window* root_native_view = root_view_->GetNativeView();
  aura::Window* main_root_window = root_native_view->GetRootWindow();
  ASSERT_TRUE(main_root_window);
  std::unique_ptr<RecordingCursorClient> owned_main_cursor_client;
  aura::client::CursorClient* main_cursor_client =
      GetOrInstallCursorClient(main_root_window, owned_main_cursor_client);
  ASSERT_TRUE(main_cursor_client);

  ui::test::EventGenerator main_generator(main_root_window);
  main_generator.MoveMouseTo(root_view_->GetViewBounds().origin() +
                             gfx::Vector2d(200, 10));
  primary_main_frame_host()->GetRenderWidgetHost()->SetCursor(
      CreateTopHotspotCustomCursor());
  main_generator.PressLeftButton();
  ASSERT_TRUE(root_native_view->HasCapture());
  EXPECT_EQ(ui::mojom::CursorType::kCustom, last_displayed_cursor());
  EXPECT_EQ(ui::mojom::CursorType::kCustom,
            main_cursor_client->GetCursor().type());

  main_generator.MoveMouseTo(root_view_->GetViewBounds().origin() +
                             gfx::Vector2d(200, -10));
  EXPECT_EQ(ui::mojom::CursorType::kPointer, last_displayed_cursor());
  EXPECT_EQ(ui::mojom::CursorType::kPointer,
            main_cursor_client->GetCursor().type());
  main_generator.ReleaseLeftButton();
}

INSTANTIATE_TEST_SUITE_P(All,
                         UnboundedElementCustomCursorContainmentBrowserTest,
                         testing::Bool());
#endif  // defined(USE_AURA) && !BUILDFLAG(IS_CASTOS)

INSTANTIATE_TEST_SUITE_P(All,
                         UnboundedElementCursorBrowserTest,
                         testing::Bool());

#endif  // defined(USE_AURA) || BUILDFLAG(IS_MAC)

IN_PROC_BROWSER_TEST_P(UnboundedElementEscapingOpenWebBrowserTest,
                       OpenWebCanEscapeWithUnsafeEscapingFlag) {
  GURL url(embedded_test_server()->GetURL("/title1.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url));

  std::string script = R"(
    const meta = document.createElement('meta');
    meta.name = 'viewport';
    meta.content = 'width=device-width, initial-scale=1';
    document.head.appendChild(meta);
    document.body.style.margin = '0';
    document.body.style.padding = '0';
    const target = document.createElement('div');
    target.id = 'target';
    target.setAttribute('unbounded', '');
    target.style.cssText =
        'position: absolute; top: -50px; left: -50px; ' +
        'width: 3000px; height: 3000px;';
    document.body.appendChild(target);
    target.showUnboundedElement().then(() => "Success", e => e.name);
  )";
  EXPECT_EQ("Success", EvalJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  RenderWidgetHostViewBase* view = static_cast<RenderWidgetHostViewBase*>(
      primary_main_frame_host()->GetRenderWidgetHost()->GetView());
  ASSERT_TRUE(view);

  gfx::Rect expected_screen_bounds = gfx::Rect(-50, -50, 3000, 3000);
  expected_screen_bounds.Offset(view->GetViewBounds().OffsetFromOrigin());
  EXPECT_EQ(expected_screen_bounds, window->GetBounds());
  EXPECT_FALSE(view->GetViewBounds().Contains(window->GetBounds()));
}

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(
    UnboundedElementEscapingOpenWebBrowserTest);

class UnboundedElementWebUITest : public UnboundedElementBrowserTestBase {
 public:
  UnboundedElementWebUITest() = default;
  ~UnboundedElementWebUITest() override = default;

  void SetUp() override {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{blink::features::kUnboundedElement},
        /*disabled_features=*/{
            blink::features::kUnsafeUnboundedElementOnTheOpenWeb,
            blink::features::kUnsafeEscapingUnboundedElementOnTheOpenWeb,
            ::features::kTreesInViz});
    UnboundedElementBrowserTestBase::SetUp();
  }

  void SetUpOnMainThread() override {
    UnboundedElementBrowserTestBase::SetUpOnMainThread();
    browser_client_ = std::make_unique<AllowSubframesBrowserClient>();
  }

  void TearDownOnMainThread() override {
    browser_client_.reset();
    UnboundedElementBrowserTestBase::TearDownOnMainThread();
  }

 private:
  // TODO(crbug.com/571879162): Remove once the temporary allowlist is removed.
  class AllowSubframesBrowserClient
      : public ContentBrowserTestContentBrowserClient {
   public:
    bool IsUnboundedElementAllowedForSubframesOf(
        const url::Origin& origin) override {
      return true;
    }
  };

  TestWebUIControllerFactory factory_;
  ScopedWebUIControllerFactoryRegistration factory_registration_{&factory_};
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<AllowSubframesBrowserClient> browser_client_;
};

IN_PROC_BROWSER_TEST_F(
    UnboundedElementWebUITest,
    UntrustedIframeAllowedWithPermissionsPolicyAndConstrainedToViewport) {
  GURL webui_url(
      GetWebUIURL("web-ui/title1.html?childsrc=*&notrustedtypes=true"));
  EXPECT_TRUE(NavigateToURL(shell(), webui_url));

  GURL iframe_url(embedded_test_server()->GetURL("/title1.html"));
  std::string setup_script = base::StringPrintf(R"(
    const iframe = document.createElement('iframe');
    iframe.id = 'untrusted_iframe';
    iframe.allow = 'unbounded-element';
    iframe.src = '%s';
    iframe.style.cssText = 'width:200px; height:200px; position:absolute; ' +
        'top:50px; left:50px; border:none;';
    document.body.appendChild(iframe);
  )",
                                                iframe_url.spec().c_str());
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), setup_script));
  EXPECT_TRUE(WaitForLoadStop(web_contents()));

  RenderFrameHost* iframe = ChildFrameAt(primary_main_frame_host(), 0);
  ASSERT_TRUE(iframe);
  WaitForHitTestData(iframe);

  std::string iframe_script = R"(
    document.body.innerHTML = `
      <style>
        body { margin: 0; padding: 0; }
        #target {
          position: absolute;
          top: -200px;
          left: -200px;
          width: 4000px;
          height: 4000px;
        }
      </style>
      <div id="target" unbounded></div>
    `;
    document.getElementById('target').showUnboundedElement().then(
        () => "Success", e => e.name);
  )";
  EXPECT_EQ("Success", EvalJs(iframe, iframe_script));
  WaitForFrameReady();
  MainThreadFrameObserver iframe_frame_observer(iframe->GetRenderWidgetHost());
  iframe_frame_observer.Wait();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  RenderWidgetHostViewBase* view = static_cast<RenderWidgetHostViewBase*>(
      primary_main_frame_host()->GetRenderWidgetHost()->GetView());
  ASSERT_TRUE(view);

  EXPECT_TRUE(view->GetViewBounds().Contains(window->GetBounds()));
  EXPECT_EQ(view->GetViewBounds(), window->GetBounds());
}

// A subframe opted in by a privileged main frame isn't privileged itself, so
// it gets no pass-through, whatever its renderer sends.
IN_PROC_BROWSER_TEST_F(UnboundedElementWebUITest,
                       UntrustedIframeHitTestBoundsCoverWindow) {
  GURL webui_url(
      GetWebUIURL("web-ui/title1.html?childsrc=*&notrustedtypes=true"));
  EXPECT_TRUE(NavigateToURL(shell(), webui_url));

  GURL iframe_url(embedded_test_server()->GetURL("/title1.html"));
  std::string setup_script = base::StringPrintf(R"(
    const iframe = document.createElement('iframe');
    iframe.allow = 'unbounded-element';
    iframe.src = '%s';
    iframe.style.cssText = 'width:300px; height:300px; position:absolute; ' +
        'top:50px; left:50px; border:none;';
    document.body.appendChild(iframe);
  )",
                                                iframe_url.spec().c_str());
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), setup_script));
  EXPECT_TRUE(WaitForLoadStop(web_contents()));

  RenderFrameHostImpl* iframe = static_cast<RenderFrameHostImpl*>(
      ChildFrameAt(primary_main_frame_host(), 0));
  ASSERT_TRUE(iframe);
  WaitForHitTestData(iframe);
  ASSERT_EQ(RenderFrameHostImpl::UnboundedElementAuth::kAllowedPrivileged,
            primary_main_frame_host()->GetUnboundedElementAuth());
  ASSERT_EQ(
      RenderFrameHostImpl::UnboundedElementAuth::kAllowedByPrivilegedMainFrame,
      iframe->GetUnboundedElementAuth());

  EXPECT_EQ("Success", EvalJs(iframe, kShowElementWithBoxShadowScript));
  WaitForFrameReady();
  MainThreadFrameObserver iframe_frame_observer(iframe->GetRenderWidgetHost());
  iframe_frame_observer.Wait();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  EXPECT_FALSE(window->GetBounds().IsEmpty());
  EXPECT_EQ(window->GetBounds(), window->GetHitTestBounds());

  // A compromised renderer's insets are ignored too.
  UnboundedSurfaceHostImpl* host =
      UnboundedSurfaceHostImpl::GetForCurrentDocument(iframe);
  ASSERT_TRUE(host);
  const gfx::Rect bounds = window->GetBounds();
  host->UpdateBounds(kBoxShadowElementBounds, gfx::Insets(kBoxShadowExtent));
  EXPECT_EQ(bounds, window->GetBounds());
  EXPECT_EQ(bounds, window->GetHitTestBounds());
#if defined(USE_AURA)
  // No targeter on the surface window, nor on desktop Aura on the top-level
  // window that hosts it.
  aura::Window* native_window = window->GetNativeWindow();
  EXPECT_FALSE(native_window->targeter());
  if (native_window->GetRootWindow() !=
      web_contents()->GetNativeView()->GetRootWindow()) {
    EXPECT_FALSE(native_window->parent()->targeter());
  }
#endif  // defined(USE_AURA)
}

IN_PROC_BROWSER_TEST_F(UnboundedElementWebUITest,
                       UntrustedIframeAllowedWithoutUserActivation) {
  GURL webui_url(
      GetWebUIURL("web-ui/title1.html?childsrc=*&notrustedtypes=true"));
  EXPECT_TRUE(NavigateToURL(shell(), webui_url));

  GURL iframe_url(embedded_test_server()->GetURL("/title1.html"));
  std::string setup_script = base::StringPrintf(R"(
    const iframe = document.createElement('iframe');
    iframe.allow = 'unbounded-element';
    iframe.src = '%s';
    document.body.appendChild(iframe);
  )",
                                                iframe_url.spec().c_str());
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), setup_script,
                     EXECUTE_SCRIPT_NO_USER_GESTURE));
  EXPECT_TRUE(WaitForLoadStop(web_contents()));

  RenderFrameHost* iframe = ChildFrameAt(primary_main_frame_host(), 0);
  ASSERT_TRUE(iframe);
  WaitForHitTestData(iframe);
  EXPECT_FALSE(iframe->HasTransientUserActivation());

  // The privileged main frame opted the untrusted iframe in via permissions
  // policy, so user activation is not required.
  std::string iframe_script = R"(
    const div = document.createElement('div');
    div.setAttribute('unbounded', '');
    document.body.appendChild(div);
    div.showUnboundedElement().then(() => "Success", e => e.name);
  )";
  EXPECT_EQ("Success",
            EvalJs(iframe, iframe_script, EXECUTE_SCRIPT_NO_USER_GESTURE));
}

IN_PROC_BROWSER_TEST_F(UnboundedElementWebUITest,
                       UntrustedIframeDeniedWithoutPermissionsPolicy) {
  GURL webui_url(
      GetWebUIURL("web-ui/title1.html?childsrc=*&notrustedtypes=true"));
  EXPECT_TRUE(NavigateToURL(shell(), webui_url));

  GURL iframe_url(embedded_test_server()->GetURL("/title1.html"));
  std::string setup_script = base::StringPrintf(R"(
    const iframe = document.createElement('iframe');
    iframe.id = 'untrusted_iframe';
    iframe.src = '%s';
    iframe.style.cssText = 'width:200px; height:200px; position:absolute; ' +
        'top:50px; left:50px; border:none;';
    document.body.appendChild(iframe);
  )",
                                                iframe_url.spec().c_str());
  EXPECT_TRUE(ExecJs(primary_main_frame_host(), setup_script));
  EXPECT_TRUE(WaitForLoadStop(web_contents()));

  RenderFrameHost* iframe = ChildFrameAt(primary_main_frame_host(), 0);
  ASSERT_TRUE(iframe);

  std::string check_script = R"(
    const div = document.createElement('div');
    'showUnboundedElement' in div ? "Present" : "Missing";
  )";
  EXPECT_EQ("Missing", EvalJs(iframe, check_script));
}

IN_PROC_BROWSER_TEST_F(UnboundedElementWebUITest,
                       WebUIMainFrameCanEscapeViewport) {
  GURL webui_url(
      GetWebUIURL("web-ui/title1.html?childsrc=*&notrustedtypes=true"));
  EXPECT_TRUE(NavigateToURL(shell(), webui_url));

  std::string script = R"(
    const meta = document.createElement('meta');
    meta.name = 'viewport';
    meta.content = 'width=device-width, initial-scale=1';
    document.head.appendChild(meta);
    document.body.style.margin = '0';
    document.body.style.padding = '0';
    const target = document.createElement('div');
    target.id = 'target';
    target.setAttribute('unbounded', '');
    target.style.cssText =
        'position: absolute; top: -50px; left: -50px; ' +
        'width: 3000px; height: 3000px;';
    document.body.appendChild(target);
    target.showUnboundedElement().then(() => "Success", e => e.name);
  )";
  EXPECT_EQ("Success", EvalJs(primary_main_frame_host(), script));
  WaitForFrameReady();

  UnboundedSurfaceWindow* window = GetActiveWindow();
  ASSERT_TRUE(window);
  RenderWidgetHostViewBase* view = static_cast<RenderWidgetHostViewBase*>(
      primary_main_frame_host()->GetRenderWidgetHost()->GetView());
  ASSERT_TRUE(view);

  gfx::Rect expected_screen_bounds = gfx::Rect(-50, -50, 3000, 3000);
  expected_screen_bounds.Offset(view->GetViewBounds().OffsetFromOrigin());
  EXPECT_EQ(expected_screen_bounds, window->GetBounds());
  EXPECT_FALSE(view->GetViewBounds().Contains(window->GetBounds()));
}

INSTANTIATE_TEST_SUITE_P(All,
                         UnboundedElementHighDPIBrowserTest,
                         testing::Bool());

struct UnboundedElementPermutationTestParams {
  bool unbounded_element_base_feature;
  bool unbounded_element_runtime_feature;
  bool open_web_base_feature;
  bool open_web_runtime_feature;
  bool is_privileged;
};

class UnboundedElementPermutationBrowserTest
    : public UnboundedElementBrowserTestBase,
      public ::testing::WithParamInterface<
          UnboundedElementPermutationTestParams> {
 public:
  UnboundedElementPermutationBrowserTest() = default;
  ~UnboundedElementPermutationBrowserTest() override = default;

  void SetUp() override {
    const auto& params = GetParam();
    std::vector<base::test::FeatureRef> enabled_features;
    std::vector<base::test::FeatureRef> disabled_features;

    if (params.unbounded_element_base_feature) {
      enabled_features.push_back(blink::features::kUnboundedElement);
    } else {
      disabled_features.push_back(blink::features::kUnboundedElement);
    }

    if (params.open_web_base_feature) {
      enabled_features.push_back(
          blink::features::kUnsafeUnboundedElementOnTheOpenWeb);
    } else {
      disabled_features.push_back(
          blink::features::kUnsafeUnboundedElementOnTheOpenWeb);
    }

    disabled_features.push_back(::features::kTreesInViz);

    feature_list_.InitWithFeatures(enabled_features, disabled_features);
    UnboundedElementBrowserTestBase::SetUp();
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    UnboundedElementBrowserTestBase::SetUpCommandLine(command_line);
    const auto& params = GetParam();

    std::vector<std::string> enabled_blink_features;
    std::vector<std::string> disabled_blink_features;

    if (params.unbounded_element_runtime_feature ||
        params.open_web_runtime_feature) {
      enabled_blink_features.push_back("UnboundedElement");
    } else {
      disabled_blink_features.push_back("UnboundedElement");
    }

    if (params.open_web_runtime_feature) {
      enabled_blink_features.push_back("UnsafeUnboundedElementOnTheOpenWeb");
    } else {
      disabled_blink_features.push_back("UnsafeUnboundedElementOnTheOpenWeb");
    }

    if (!enabled_blink_features.empty()) {
      command_line->AppendSwitchASCII(
          switches::kEnableBlinkFeatures,
          base::JoinString(enabled_blink_features, ","));
    }
    if (!disabled_blink_features.empty()) {
      command_line->AppendSwitchASCII(
          switches::kDisableBlinkFeatures,
          base::JoinString(disabled_blink_features, ","));
    }
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

#if BUILDFLAG(IS_IOS)
#define MAYBE_CheckPermutation DISABLED_CheckPermutation
#else
#define MAYBE_CheckPermutation CheckPermutation
#endif
IN_PROC_BROWSER_TEST_P(UnboundedElementPermutationBrowserTest,
                       MAYBE_CheckPermutation) {
  const auto& params = GetParam();

  if (params.is_privileged) {
    GURL webui_url(std::string(kChromeUIScheme) + "://" +
                   std::string(kChromeUIGpuHost));
    EXPECT_TRUE(NavigateToURL(shell(), webui_url));
  } else {
    GURL url(embedded_test_server()->GetURL("/title1.html"));
    EXPECT_TRUE(NavigateToURL(shell(), url));
  }

  // Blink's UnboundedElement runtime feature is implied if
  // UnsafeUnboundedElementOnTheOpenWeb runtime feature is enabled.
  bool effective_unbounded_runtime = params.unbounded_element_runtime_feature ||
                                     params.open_web_runtime_feature;

  // The JS API (showUnboundedElement) is exposed in Blink renderer if:
  // 1. Base feature kUnboundedElement is enabled.
  // 2. Effective UnboundedElement runtime feature is enabled.
  // 3. AND at least one of (is_privileged, open_web_base_feature) is true.
  bool expected_api_exposed =
      params.unbounded_element_base_feature && effective_unbounded_runtime &&
      (params.is_privileged || params.open_web_base_feature);

  std::string check_api_script = R"(
    const div = document.createElement('div');
    'showUnboundedElement' in div ? "Present" : "Missing";
  )";
  EXPECT_EQ(expected_api_exposed ? "Present" : "Missing",
            EvalJs(primary_main_frame_host(), check_api_script,
                   EXECUTE_SCRIPT_NO_USER_GESTURE));

  if (expected_api_exposed) {
    std::string invoke_script = R"(
      const div = document.createElement('div');
      div.setAttribute('unbounded', '');
      document.body.appendChild(div);
      div.showUnboundedElement().then(() => "Success", e => e.name);
    )";

    bool expected_browser_allowed =
        params.unbounded_element_base_feature &&
        (params.is_privileged || params.open_web_base_feature);

    if (params.is_privileged) {
      // Privileged pages bypass user activation.
      if (expected_browser_allowed) {
        EXPECT_EQ("Success", EvalJs(primary_main_frame_host(), invoke_script,
                                    EXECUTE_SCRIPT_NO_USER_GESTURE));
      } else {
        ScopedAllowRendererCrashes scoped_allow_renderer_crashes(
            primary_main_frame_host()->GetProcess());
        RenderProcessHostBadMojoMessageWaiter kill_waiter(
            primary_main_frame_host()->GetProcess());
        ExecuteScriptAsync(primary_main_frame_host(), invoke_script);
        EXPECT_TRUE(kill_waiter.Wait().has_value());
      }
    } else {
      // Non-privileged pages reject in JS with NotAllowedError when user
      // activation is missing.
      EXPECT_EQ("NotAllowedError",
                EvalJs(primary_main_frame_host(), invoke_script,
                       EXECUTE_SCRIPT_NO_USER_GESTURE));

      // With user activation:
      if (expected_browser_allowed) {
        EXPECT_EQ("Success", EvalJs(primary_main_frame_host(), invoke_script));
      } else {
        ScopedAllowRendererCrashes scoped_allow_renderer_crashes(
            primary_main_frame_host()->GetProcess());
        RenderProcessHostBadMojoMessageWaiter kill_waiter(
            primary_main_frame_host()->GetProcess());
        ExecuteScriptAsync(primary_main_frame_host(), invoke_script);
        EXPECT_TRUE(kill_waiter.Wait().has_value());
      }
    }
  }
}

namespace {
std::vector<UnboundedElementPermutationTestParams> GeneratePermutations() {
  std::vector<UnboundedElementPermutationTestParams> params;
  for (bool unbounded_base : {false, true}) {
    for (bool unbounded_runtime : {false, true}) {
      for (bool open_web_base : {false, true}) {
        for (bool open_web_runtime : {false, true}) {
          for (bool is_privileged : {false, true}) {
            params.push_back({unbounded_base, unbounded_runtime, open_web_base,
                              open_web_runtime, is_privileged});
          }
        }
      }
    }
  }
  return params;
}
}  // namespace

INSTANTIATE_TEST_SUITE_P(
    All,
    UnboundedElementPermutationBrowserTest,
    testing::ValuesIn(GeneratePermutations()),
    [](const testing::TestParamInfo<UnboundedElementPermutationTestParams>&
           info) {
      return base::StringPrintf(
          "UnboundedBase%s_UnboundedRuntime%s_OpenWebBase%s_OpenWebRuntime%s_"
          "%s",
          info.param.unbounded_element_base_feature ? "On" : "Off",
          info.param.unbounded_element_runtime_feature ? "On" : "Off",
          info.param.open_web_base_feature ? "On" : "Off",
          info.param.open_web_runtime_feature ? "On" : "Off",
          info.param.is_privileged ? "Privileged" : "OpenWeb");
    });

}  // namespace content
