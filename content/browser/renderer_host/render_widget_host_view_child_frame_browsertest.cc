// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/render_widget_host_view_child_frame.h"

#include <memory>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_timeouts.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/viz/common/surfaces/surface_id.h"
#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/renderer_host/render_frame_host_manager.h"
#include "content/browser/renderer_host/render_process_host_impl.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/public/browser/guest_page_holder.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_browser_test.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/public/test/prerender_test_util.h"
#include "content/public/test/test_content_browser_client.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "content/shell/browser/shell.h"
#include "content/test/content_browser_test_utils_internal.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/page/content_to_visible_time_request.h"
#include "third_party/blink/public/mojom/manifest/application_context.mojom.h"
#include "third_party/blink/public/mojom/manifest/display_mode.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/gfx/geometry/size.h"

namespace content {

namespace {

class RenderWidgetHostViewChildFrameBrowserTest : public ContentBrowserTest {
 public:
  RenderWidgetHostViewChildFrameBrowserTest() = default;

  RenderWidgetHostViewChildFrameBrowserTest(
      const RenderWidgetHostViewChildFrameBrowserTest&) = delete;
  RenderWidgetHostViewChildFrameBrowserTest& operator=(
      const RenderWidgetHostViewChildFrameBrowserTest&) = delete;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    IsolateAllSitesForTesting(command_line);
  }

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    SetupCrossSiteRedirector(embedded_test_server());
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  // Tests that the FrameSinkId of each child frame has been updated by the
  // `blink::RemoteFrame`.
  void CheckFrameSinkId(RenderFrameHost* render_frame_host) {
    RenderWidgetHostViewBase* child_view =
        static_cast<RenderFrameHostImpl*>(render_frame_host)
            ->GetRenderWidgetHost()
            ->GetView();
    // Only interested in updated FrameSinkIds on child frames.
    if (!child_view || !child_view->IsRenderWidgetHostViewChildFrame())
      return;

    // Ensure that the received viz::FrameSinkId was correctly set on the child
    // frame.
    viz::FrameSinkId actual_frame_sink_id_ = child_view->GetFrameSinkId();
    EXPECT_EQ(expected_frame_sink_id_, actual_frame_sink_id_);

    // The viz::FrameSinkID will be replaced while the test blocks for
    // navigation. It should differ from the information stored in the child's
    // RenderWidgetHost.
    EXPECT_NE(
        base::checked_cast<uint32_t>(
            child_view->GetRenderWidgetHost()->GetProcess()->GetDeprecatedID()),
        actual_frame_sink_id_.client_id());
    EXPECT_NE(base::checked_cast<uint32_t>(
                  child_view->GetRenderWidgetHost()->GetRoutingID()),
              actual_frame_sink_id_.sink_id());
  }

  void GiveItSomeTime() {
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, run_loop.QuitClosure(), TestTimeouts::tiny_timeout());
    run_loop.Run();
  }

  void set_expected_frame_sink_id(viz::FrameSinkId frame_sink_id) {
    expected_frame_sink_id_ = frame_sink_id;
  }

 private:
  viz::FrameSinkId expected_frame_sink_id_;
};

// Tests that the screen is properly reflected for RWHVChildFrame.
IN_PROC_BROWSER_TEST_F(RenderWidgetHostViewChildFrameBrowserTest, Screen) {
  GURL main_url(embedded_test_server()->GetURL("/site_per_process_main.html"));
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  FrameTreeNode* root = static_cast<WebContentsImpl*>(shell()->web_contents())
                            ->GetPrimaryFrameTree()
                            .root();

  // Load cross-site page into iframe.
  GURL cross_site_url(
      embedded_test_server()->GetURL("foo.com", "/title2.html"));
  EXPECT_TRUE(NavigateToURLFromRenderer(root->child_at(0), cross_site_url));

  int main_frame_screen_width =
      EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
             "window.screen.width")
          .ExtractInt();
  EXPECT_NE(main_frame_screen_width, 0);

  shell()->web_contents()->GetPrimaryMainFrame()->ForEachRenderFrameHost(
      [&](RenderFrameHost* frame_host) {
        EXPECT_EQ(main_frame_screen_width,
                  EvalJs(frame_host, "window.screen.width"));
      });
}

// Auto-resize is only implemented for Ash and GuestViews. So we need to inject
// an implementation that actually resizes the top level widget.
class AutoResizeWebContentsDelegate : public WebContentsDelegate {
  void ResizeDueToAutoResize(WebContents* web_contents,
                             const gfx::Size& new_size) override {
    RenderWidgetHostView* view =
        web_contents->GetTopLevelRenderWidgetHostView();
    view->SetSize(new_size);
  }
};

// Test that the |visible_viewport_size| from the top frame is propagated to all
// local roots (aka RenderWidgets):
// a) Initially upon adding the child frame (we create this scenario by
// navigating a child on b.com to c.com, where we already have a RenderProcess
// active for c.com).
// b) When resizing the top level widget.
// c) When auto-resize is enabled for the top level main frame and the renderer
// resizes the top level widget.
// d) When auto-resize is enabled for the nested main frame and the renderer
// resizes the nested widget.
// TODO(crbug.com/40945321): Flaky on Fuchsia, Linux, ChromeOS, Windows, and
// Mac.
#if BUILDFLAG(IS_FUCHSIA) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || \
    BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
#define MAYBE_VisualPropertiesPropagation_VisibleViewportSize \
  DISABLED_VisualPropertiesPropagation_VisibleViewportSize
#else
#define MAYBE_VisualPropertiesPropagation_VisibleViewportSize \
  VisualPropertiesPropagation_VisibleViewportSize
#endif
IN_PROC_BROWSER_TEST_F(RenderWidgetHostViewChildFrameBrowserTest,
                       MAYBE_VisualPropertiesPropagation_VisibleViewportSize) {
  GURL main_url(embedded_test_server()->GetURL(
      "a.com", "/cross_site_iframe_factory.html?a(b,c,about:blank)"));
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  auto* web_contents = static_cast<WebContentsImpl*>(shell()->web_contents());
  FrameTreeNode* root = web_contents->GetPrimaryFrameTree().root();
  RenderWidgetHostView* root_view =
      root->current_frame_host()->GetRenderWidgetHost()->GetView();

  // We attach an inner WebContents which contains b.com and c.com subframes,
  // too.
  auto* nested_contents = static_cast<WebContentsImpl*>(
      CreateAndAttachInnerContents(root->child_at(2)->current_frame_host()));
  EXPECT_TRUE(NavigateToURL(
      nested_contents, embedded_test_server()->GetURL(
                           "a.com", "/cross_site_iframe_factory.html?a(b,c)")));
  FrameTreeNode* nested_root = nested_contents->GetPrimaryFrameTree().root();
  RenderWidgetHostView* nested_root_view =
      nested_root->current_frame_host()->GetRenderWidgetHost()->GetView();

  // Watch processes for a.com and c.com, as we will throw away b.com when we
  // navigate it below.
  auto* root_rwh = root->current_frame_host()->GetRenderWidgetHost();
  auto* child_rwh =
      root->child_at(1)->current_frame_host()->GetRenderWidgetHost();
  ASSERT_NE(root_rwh->GetProcess(), child_rwh->GetProcess());

  auto* nested_root_rwh =
      nested_root->current_frame_host()->GetRenderWidgetHost();
  auto* nested_child_rwh =
      nested_root->child_at(1)->current_frame_host()->GetRenderWidgetHost();
  ASSERT_NE(nested_root_rwh->GetProcess(), nested_child_rwh->GetProcess());

  const gfx::Size initial_size = root_view->GetVisibleViewportSizeDevicePx();
  ASSERT_FALSE(initial_size.IsEmpty());

  gfx::Size nested_initial_size =
      nested_root_view->GetVisibleViewportSizeDevicePx();
  while (nested_initial_size.IsEmpty()) {
    // CrossProcessFrameConnector for `nested_child_rwh` must receive a
    // SetRectInParentView() IPC before it has a viewport size. Run tasks until
    // that IPC arrives.
    base::RunLoop().RunUntilIdle();
    nested_initial_size = nested_root_view->GetVisibleViewportSizeDevicePx();
  }
  ASSERT_NE(initial_size, nested_initial_size);

  // We should see the top level widget's size in the visible_viewport_size
  // in both local roots. When a child local root is added in the parent
  // renderer, the value is propagated down through the browser to the child
  // renderer's RenderWidget.
  //
  // This property is not directly visible in the renderer, so we can only
  // check that the value is sent to the appropriate RenderWidget.
  {
    GURL cross_site_url(
        embedded_test_server()->GetURL("c.com", "/title2.html"));
    EXPECT_TRUE(NavigateToURLFromRenderer(root->child_at(0), cross_site_url));

    // Wait to see the size sent to the child RenderWidget.
    while (true) {
      std::optional<blink::VisualProperties> properties =
          child_rwh->LastComputedVisualProperties();
      if (properties &&
          properties->visible_viewport_size_device_px == initial_size) {
        break;
      }
      base::RunLoop().RunUntilIdle();
    }
  }

  // Same check as above but for a nested WebContents.
  {
    GURL cross_site_url(
        embedded_test_server()->GetURL("c.com", "/title2.html"));
    EXPECT_TRUE(
        NavigateToURLFromRenderer(nested_root->child_at(0), cross_site_url));

    // Wait to see the size sent to the child RenderWidget.
    while (true) {
      std::optional<blink::VisualProperties> properties =
          nested_child_rwh->LastComputedVisualProperties();
      if (properties &&
          properties->visible_viewport_size_device_px == nested_initial_size) {
        break;
      }
      base::RunLoop().RunUntilIdle();
    }
  }

// This part of the test does not work well on Android, for a few reasons:
// 1. RenderWidgetHostViewAndroid can not be resized, the Java objects need to
// be resized somehow through ui::ViewAndroid.
// 2. AutoResize on Android does not size to the min/max bounds specified, it
// ends up ignoring them and sizing to the screen (I think).
// Luckily this test is verifying interactions and behaviour of
// RenderWidgetHostImpl - RenderWidget - `blink::RemoteFrame` -
// CrossProcessFrameConnector, and this isn't Android-specific code.
// For iOS, RenderWidgetHostViewIOS can't be resized, either.
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  float scale_factor = root_rwh->GetDeviceScaleFactor();

  // Resize the top level widget to cause its |visible_viewport_size| to be
  // changed. The change should propagate down to the child RenderWidget.
  {
    gfx::Size resize_to(gfx::ScaleToCeiledSize(initial_size, 1 / scale_factor));
    resize_to.SetSize(resize_to.width() - 10, resize_to.height() - 10);
    const gfx::Size resize_to_device_px(
        gfx::ScaleToCeiledSize(resize_to, scale_factor));

    root_view->SetSize(resize_to);

    // Wait to see both RenderWidgets receive the message.
    while (true) {
      std::optional<blink::VisualProperties> properties =
          root_rwh->LastComputedVisualProperties();
      if (properties &&
          properties->visible_viewport_size_device_px == resize_to_device_px) {
        break;
      }
      base::RunLoop().RunUntilIdle();
    }
    while (true) {
      std::optional<blink::VisualProperties> properties =
          child_rwh->LastComputedVisualProperties();
      if (properties &&
          properties->visible_viewport_size_device_px == resize_to_device_px) {
        break;
      }
      base::RunLoop().RunUntilIdle();
    }
  }

  // Same check as above but resizing the nested WebContents' main frame
  // instead.
  // Resize the top level widget to cause its |visible_viewport_size| to be
  // changed. The change should propagate down to the child RenderWidget.
  {
    gfx::Size resize_to(
        gfx::ScaleToCeiledSize(nested_initial_size, 1 / scale_factor));
    resize_to.SetSize(resize_to.width() - 10, resize_to.height() - 10);
    const gfx::Size resize_to_device_px(
        gfx::ScaleToCeiledSize(resize_to, scale_factor));

    EXPECT_TRUE(
        ExecJs(root->current_frame_host(),
               JsReplace("document.getElementById('child-2').width = '$1px';"
                         "document.getElementById('child-2').height = '$2px';",
                         resize_to.width(), resize_to.height())));

    // Wait to see both RenderWidgets receive the message.
    while (true) {
      std::optional<blink::VisualProperties> properties =
          nested_root_rwh->LastComputedVisualProperties();
      if (properties &&
          properties->visible_viewport_size_device_px == resize_to_device_px) {
        break;
      }
      base::RunLoop().RunUntilIdle();
    }
    while (true) {
      std::optional<blink::VisualProperties> properties =
          nested_child_rwh->LastComputedVisualProperties();
      if (properties &&
          properties->visible_viewport_size_device_px == resize_to_device_px) {
        break;
      }
      base::RunLoop().RunUntilIdle();
    }
  }

  // Informs the top-level frame it can auto-resize. It will shrink down to its
  // minimum window size based on the empty content we've loaded, which is
  // 100x100.
  //
  // When the renderer resizes, thanks to our AutoResizeWebContentsDelegate
  // the top level widget will resize. That size will be reflected in the
  // visible_viewport_size which is sent back through the top level RenderWidget
  // to propagte down to child local roots.
  //
  // This property is not directly visible in the renderer, so we can only
  // check that the value is sent to both RenderWidgets.
  {
    const gfx::Size auto_resize_to(105, 100);
    const gfx::Size auto_resize_to_device_px(
        gfx::ScaleToCeiledSize(auto_resize_to, scale_factor));

    // Replace the WebContentsDelegate so that we can use the auto-resize
    // changes to adjust the size of the top widget.
    WebContentsDelegate* old_delegate = shell()->web_contents()->GetDelegate();
    AutoResizeWebContentsDelegate resize_delegate;
    shell()->web_contents()->SetDelegate(&resize_delegate);

    root_view->EnableAutoResize(auto_resize_to, auto_resize_to);

    // Wait for the renderer side to resize itself and the RenderWidget
    // waterfall to pass the new |visible_viewport_size| down.
    while (true) {
      std::optional<blink::VisualProperties> properties =
          root_rwh->LastComputedVisualProperties();
      if (properties && properties->visible_viewport_size_device_px ==
                            auto_resize_to_device_px) {
        break;
      }
      base::RunLoop().RunUntilIdle();
    }
    while (true) {
      std::optional<blink::VisualProperties> properties =
          child_rwh->LastComputedVisualProperties();
      if (properties && properties->visible_viewport_size_device_px ==
                            auto_resize_to_device_px) {
        break;
      }
      base::RunLoop().RunUntilIdle();
    }

    shell()->web_contents()->SetDelegate(old_delegate);
  }

  // TODO(danakj): We'd like to run the same check as above but tell the main
  // frame of the nested WebContents that it can auto-resize. However this seems
  // to get through to the main frame's RenderWidget and propagate correctly but
  // no size change occurs in the renderer.
#endif
}

// Validate that OOPIFs receive presentation feedbacks.
IN_PROC_BROWSER_TEST_F(RenderWidgetHostViewChildFrameBrowserTest,
                       PresentationFeedback) {
  base::HistogramTester histogram_tester;
  GURL main_url(embedded_test_server()->GetURL("/site_per_process_main.html"));
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  FrameTreeNode* root = static_cast<WebContentsImpl*>(shell()->web_contents())
                            ->GetPrimaryFrameTree()
                            .root();
  // Load cross-site page into iframe.
  GURL cross_site_url(
      embedded_test_server()->GetURL("foo.com", "/title2.html"));
  EXPECT_TRUE(NavigateToURLFromRenderer(root->child_at(0), cross_site_url));

  const auto trigger_subframe_tab_switch = [&root]() -> bool {
    auto* child_rwh_impl =
        root->child_at(0)->current_frame_host()->GetRenderWidgetHost();
    // Hide the frame and make it visible again, to force it to record the
    // tab-switch time, which is generated from presentation-feedback.
    child_rwh_impl->WasHidden();
    child_rwh_impl->WasShown(
        blink::RecordContentToVisibleTimeRequest({blink::VisibleTimeEvent{
            .event_start_time = base::TimeTicks::Now(),
            .reason = blink::VisibleTimeEvent::TabSwitchReason{
                .destination_is_loaded = true,
                .had_saved_frame_at_start = false}}}));
    // Force the child to submit a new frame.
    return ExecJs(root->child_at(0)->current_frame_host(),
                  "document.write('Force a new frame.');");
  };
  ASSERT_TRUE(trigger_subframe_tab_switch());

  // Ensure the loop starts in the right state.
  ASSERT_TRUE(
      histogram_tester.GetAllSamples("Browser.Tabs.TotalSwitchDuration3")
          .empty());

  // Once the tab switch completes the PresentationFeedback should cause a
  // single TotalSwitchDuration3 histogram to be logged.
  bool got_incomplete_tab_switch = false;
  const base::TimeTicks start_time = base::TimeTicks::Now();
  while (histogram_tester.GetAllSamples("Browser.Tabs.TotalSwitchDuration3")
             .empty()) {
    ASSERT_LT(base::TimeTicks::Now() - start_time,
              TestTimeouts::action_timeout())
        << "Timed out waiting for Browser.Tabs.TotalSwitchDuration3.";
    FetchHistogramsFromChildProcesses();
    GiveItSomeTime();

    // Work around a race condition while loading the cross-site iframe.
    //
    // The NavigateToURLFromRenderer call above replaces the
    // LocalFrame/LocalFrameView in renderer process A with a
    // RemoteFrame/RemoteFrameView proxy for the frame which is now hosted in
    // renderer process B. During initialization the RemoteFrameView sends a
    // series of VisibilityChanged messages to the browser process, which cause
    // CrossProcessFrameConnector to call WasHidden and then WasShown on
    // `child_rwh_impl`. Depending on the timing these might arrive during the
    // NavigateToURLFromRenderer call or the ExecJS call above, both of which
    // pump the message loop. If CrossProcessFrameConnector calls WasHidden
    // after the WasShown call above, it will cancel the simulated tab switch.
    // This causes ContentToVisibleTimeReporter to log
    // TotalIncompleteSwitchDuration3, which is not based on
    // PresentationFeedback, instead of TotalSwitchDuration3. See
    // crbug.com/1288560 for more details.
    //
    // The race condition can only cause a single incomplete tab switch, so
    // only check for this once. If the second simulated tab switch is also
    // cancelled something else is wrong, so the loop will time out and fail
    // the test.
    //
    // TODO(crbug.com/40817022): Remove this once the race condition is
    // fixed.
    if (!got_incomplete_tab_switch &&
        !histogram_tester
             .GetAllSamples("Browser.Tabs.TotalIncompleteSwitchDuration3")
             .empty()) {
      LOG(ERROR) << "Incomplete tab switch - try again.";
      got_incomplete_tab_switch = true;
      ASSERT_TRUE(trigger_subframe_tab_switch());
    }
  }
}

// Auto-resize is only implemented for Ash and GuestViews. So we need to inject
// an implementation that actually resizes the top level widget.
class DisplayModeControllingWebContentsDelegate : public WebContentsDelegate {
 public:
  blink::mojom::DisplayMode GetDisplayMode(
      const WebContents* web_contents) override {
    return mode_;
  }

  void set_display_mode(blink::mojom::DisplayMode mode) { mode_ = mode; }

  blink::mojom::ApplicationContext GetApplicationContext(
      const WebContents* web_contents) override {
    return application_context_;
  }

  void set_application_context(blink::mojom::ApplicationContext context) {
    application_context_ = context;
  }

  PreloadingEligibility IsPrerender2Supported(
      WebContents& web_contents,
      PreloadingTriggerType trigger_type) override {
    return PreloadingEligibility::kEligible;
  }

 private:
  // The is the default value throughout the browser and renderer.
  blink::mojom::DisplayMode mode_ = blink::mojom::DisplayMode::kBrowser;
  blink::mojom::ApplicationContext application_context_ =
      blink::mojom::ApplicationContext::kNone;
};

class MockGuestPageDelegate : public GuestPageHolder::Delegate {
 public:
  MOCK_METHOD(void, GuestDidStopLoading, (), (override));
  MOCK_METHOD(bool,
              GuestHandleContextMenu,
              (RenderFrameHost&, const ContextMenuParams&),
              (override));
  MOCK_METHOD(JavaScriptDialogManager*,
              GuestGetJavascriptDialogManager,
              (),
              (override));
  MOCK_METHOD(void,
              GuestOverrideRendererPreferences,
              (blink::RendererPreferences&),
              (override));
  MOCK_METHOD(void, GuestDocumentOnLoadCompleted, (), (override));
  MOCK_METHOD(void, GuestDidChangeLoadProgress, (double), (override));
  MOCK_METHOD(void,
              GuestMainFrameProcessGone,
              (base::TerminationStatus),
              (override));
  MOCK_METHOD(void, GuestResizeDueToAutoResize, (const gfx::Size&), (override));
  MOCK_METHOD(void,
              GuestUpdateWindowPreferredSize,
              (const gfx::Size&),
              (override));
  MOCK_METHOD(RenderFrameHost*, GetProspectiveOuterDocument, (), (override));
  MOCK_METHOD(GuestPageHolder*,
              GuestCreateNewWindow,
              (ui::mojom::WindowOpenDisposition,
               const GURL&,
               const std::string&,
               RenderFrameHost*,
               scoped_refptr<SiteInstance>),
              (override));
  MOCK_METHOD(void,
              GuestOpenURL,
              (const OpenURLParams&,
               base::OnceCallback<void(NavigationHandle&)>),
              (override));
  MOCK_METHOD(void, GuestClose, (), (override));
  MOCK_METHOD(void,
              GuestRequestMediaAccessPermission,
              (const MediaStreamRequest&, MediaResponseCallback),
              (override));
  MOCK_METHOD(bool,
              GuestCheckMediaAccessPermission,
              (RenderFrameHost*,
               const url::Origin&,
               blink::mojom::MediaStreamType),
              (override));
  MOCK_METHOD(bool,
              GuestShouldAllowRendererInitiatedCrossProcessNavigation,
              (bool),
              (override));
};

class ApplicationVisualPropertiesBrowserTest
    : public RenderWidgetHostViewChildFrameBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  ApplicationVisualPropertiesBrowserTest() {
    if (GetParam()) {
      feature_list_.InitWithFeatures({features::kGuestViewMPArch,
                                      blink::features::kDisplayModeApplication},
                                     {});
    } else {
      feature_list_.InitWithFeatures(
          {features::kGuestViewMPArch},
          {blink::features::kDisplayModeApplication});
    }
    prerender_helper_ =
        std::make_unique<test::PrerenderTestHelper>(base::BindRepeating(
            [](ApplicationVisualPropertiesBrowserTest* test) {
              return test->shell()->web_contents();
            },
            base::Unretained(this)));
  }

  void SetUpOnMainThread() override {
    embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
        [](const net::test_server::HttpRequest& request)
            -> std::unique_ptr<net::test_server::HttpResponse> {
          if (request.GetURL().path() != "/application-context.html") {
            return nullptr;
          }
          auto response =
              std::make_unique<net::test_server::BasicHttpResponse>();
          response->set_content_type("text/html");
          response->set_content(R"HTML(
            <!doctype html>
            <script>
              window.initialMatches = [
                matchMedia('(display-mode: application)').matches,
                matchMedia('(display-mode: standalone)').matches
              ];
            </script>
          )HTML");
          return response;
        }));
    RenderWidgetHostViewChildFrameBrowserTest::SetUpOnMainThread();
  }

  void TearDownOnMainThread() override {
    shell()->web_contents()->SetDelegate(nullptr);
    RenderWidgetHostViewChildFrameBrowserTest::TearDownOnMainThread();
  }

 protected:
  void ExpectProperties(RenderFrameHostImpl* frame,
                        blink::mojom::DisplayMode mode,
                        blink::mojom::ApplicationContext context) {
    auto properties =
        frame->GetRenderWidgetHost()->LastComputedVisualProperties();
    ASSERT_TRUE(properties);
    EXPECT_EQ(mode, properties->display_mode);
    EXPECT_EQ(context, properties->application_context);
  }

  void SynchronizeWidgets() {
    shell()->web_contents()->ForEachRenderFrameHost([](RenderFrameHost* frame) {
      auto* impl = static_cast<RenderFrameHostImpl*>(frame);
      if (impl->is_local_root()) {
        impl->GetRenderWidgetHost()
            ->SynchronizeVisualPropertiesIgnoringPendingAck();
      }
    });
  }

  DisplayModeControllingWebContentsDelegate delegate_;

 private:
  base::test::ScopedFeatureList feature_list_;

 protected:
  std::unique_ptr<test::PrerenderTestHelper> prerender_helper_;
};

// Inspect the initial payload already sent to each newly created OOPIF, not
// just the renderer's filtered matchMedia result.
class InitialApplicationPropertiesObserver : public WebContentsObserver {
 public:
  InitialApplicationPropertiesObserver(WebContents* contents, bool enabled)
      : WebContentsObserver(contents), enabled_(enabled) {}

  void RenderFrameCreated(RenderFrameHost* frame) override {
    auto* impl = static_cast<RenderFrameHostImpl*>(frame);
    if (!impl->is_local_root() || impl->IsOutermostMainFrame()) {
      return;
    }
    const bool shares_main_process =
        impl->GetProcess() == impl->GetOutermostMainFrame()->GetProcess();
    auto properties =
        impl->GetRenderWidgetHost()->LastComputedVisualProperties();
    ASSERT_TRUE(properties);
    EXPECT_EQ(shares_main_process
                  ? blink::mojom::ApplicationContext::kApplication
                  : blink::mojom::ApplicationContext::kNone,
              properties->application_context);
    EXPECT_EQ(enabled_ && !shares_main_process
                  ? blink::mojom::DisplayMode::kBrowser
                  : blink::mojom::DisplayMode::kStandalone,
              properties->display_mode);
    ++observed_widgets_;
  }

  size_t observed_widgets() const { return observed_widgets_; }

 private:
  const bool enabled_;
  size_t observed_widgets_ = 0;
};

INSTANTIATE_TEST_SUITE_P(All,
                         ApplicationVisualPropertiesBrowserTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "Enabled" : "Disabled";
                         });

IN_PROC_BROWSER_TEST_P(ApplicationVisualPropertiesBrowserTest,
                       GuestDoesNotReceiveApplicationMetadata) {
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("a.com", "/title1.html")));
  auto* contents = static_cast<WebContentsImpl*>(shell()->web_contents());
  delegate_.set_display_mode(blink::mojom::DisplayMode::kStandalone);
  delegate_.set_application_context(
      blink::mojom::ApplicationContext::kApplication);
  contents->SetDelegate(&delegate_);
  testing::NiceMock<MockGuestPageDelegate> guest_delegate;
  base::WeakPtrFactory<GuestPageHolder::Delegate> weak_factory(&guest_delegate);
  auto guest = GuestPageHolder::Create(
      contents, SiteInstance::Create(contents->GetBrowserContext()),
      weak_factory.GetWeakPtr());
  auto* guest_main_frame =
      static_cast<RenderFrameHostImpl*>(guest->GetGuestMainFrame());
  ASSERT_TRUE(guest_main_frame->frame_tree()->is_guest());
  ASSERT_EQ(contents, guest_main_frame->GetRenderWidgetHost()->delegate());
  base::RunLoop loaded;
  EXPECT_CALL(guest_delegate, GuestDidStopLoading).WillOnce([&]() {
    loaded.Quit();
  });
  guest->GetController().LoadURL(
      embedded_test_server()->GetURL("b.com", "/title1.html"), Referrer(),
      ui::PAGE_TRANSITION_TYPED, std::string());
  loaded.Run();
  guest_main_frame =
      static_cast<RenderFrameHostImpl*>(guest->GetGuestMainFrame());
  ExpectProperties(guest_main_frame,
                   GetParam() ? blink::mojom::DisplayMode::kBrowser
                              : blink::mojom::DisplayMode::kStandalone,
                   blink::mojom::ApplicationContext::kNone);
}

IN_PROC_BROWSER_TEST_P(ApplicationVisualPropertiesBrowserTest,
                       PendingMainNavigationDoesNotExposeApplicationMetadata) {
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL(
                   "a.com", "/cross_site_iframe_factory.html?a(b)")));
  // Keep the BrowsingInstance alive so the navigation reuses the OOPIF process.
  ASSERT_TRUE(OpenPopup(shell(),
                        embedded_test_server()->GetURL("a.com", "/title1.html"),
                        "keepalive"));
  auto* contents = static_cast<WebContentsImpl*>(shell()->web_contents());
  auto* root = contents->GetPrimaryFrameTree().root();
  auto* child = root->child_at(0)->current_frame_host();
  delegate_.set_display_mode(blink::mojom::DisplayMode::kStandalone);
  delegate_.set_application_context(
      blink::mojom::ApplicationContext::kApplication);
  contents->SetDelegate(&delegate_);
  SynchronizeWidgets();
  const auto filtered_mode = GetParam()
                                 ? blink::mojom::DisplayMode::kBrowser
                                 : blink::mojom::DisplayMode::kStandalone;
  ExpectProperties(child, filtered_mode,
                   blink::mojom::ApplicationContext::kNone);

  const GURL destination =
      embedded_test_server()->GetURL("b.com", "/title2.html");
  TestNavigationManager navigation(contents, destination);
  ASSERT_TRUE(ExecJs(child, JsReplace("top.location.href = $1;", destination)));
  ASSERT_TRUE(navigation.WaitForResponse());
  auto* speculative = root->render_manager()->speculative_frame_host();
  ASSERT_TRUE(speculative);
  ASSERT_EQ(child->GetProcess(), speculative->GetProcess());
  SynchronizeWidgets();
  ExpectProperties(child, filtered_mode,
                   blink::mojom::ApplicationContext::kNone);

  contents->Stop();
  ASSERT_TRUE(navigation.WaitForNavigationFinished());
  EXPECT_FALSE(navigation.was_committed());
  EXPECT_FALSE(root->render_manager()->speculative_frame_host());
  ExpectProperties(child, filtered_mode,
                   blink::mojom::ApplicationContext::kNone);
}

IN_PROC_BROWSER_TEST_P(ApplicationVisualPropertiesBrowserTest,
                       PrerenderPreservesApplicationMetadata) {
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("a.com", "/title1.html")));
  delegate_.set_display_mode(blink::mojom::DisplayMode::kStandalone);
  delegate_.set_application_context(
      blink::mojom::ApplicationContext::kApplication);
  shell()->web_contents()->SetDelegate(&delegate_);
  const GURL destination =
      embedded_test_server()->GetURL("a.com", "/application-context.html");
  auto host_id = prerender_helper_->AddPrerender(destination);
  auto* prerender_frame = static_cast<RenderFrameHostImpl*>(
      prerender_helper_->GetPrerenderedMainFrameHost(host_id));
  ASSERT_TRUE(prerender_frame);
  ASSERT_TRUE(prerender_frame->frame_tree()->is_prerendering());
  ExpectProperties(prerender_frame, blink::mojom::DisplayMode::kStandalone,
                   blink::mojom::ApplicationContext::kApplication);
  EXPECT_EQ(GetParam(), EvalJs(prerender_frame, "initialMatches[0]"));
  EXPECT_EQ(true, EvalJs(prerender_frame, "initialMatches[1]"));
  prerender_helper_->NavigatePrimaryPage(destination);
  ExpectProperties(static_cast<WebContentsImpl*>(shell()->web_contents())
                       ->GetPrimaryMainFrame(),
                   blink::mojom::DisplayMode::kStandalone,
                   blink::mojom::ApplicationContext::kApplication);
}

IN_PROC_BROWSER_TEST_P(ApplicationVisualPropertiesBrowserTest,
                       SharedWidgetPreservesSameOriginDescendant) {
  delegate_.set_display_mode(blink::mojom::DisplayMode::kStandalone);
  delegate_.set_application_context(
      blink::mojom::ApplicationContext::kApplication);
  shell()->web_contents()->SetDelegate(&delegate_);
  ASSERT_TRUE(NavigateToURL(
      shell(),
      embedded_test_server()->GetURL(
          "a.com", "/cross_site_iframe_factory.html?a(b(sub.a.com(a)))")));
  auto* contents = static_cast<WebContentsImpl*>(shell()->web_contents());
  FrameTreeNode* root = contents->GetPrimaryFrameTree().root();
  FrameTreeNode* cross_origin_root = root->child_at(0)->child_at(0);
  FrameTreeNode* same_origin = cross_origin_root->child_at(0);
  ASSERT_EQ(root->current_frame_host()->GetProcess(),
            cross_origin_root->current_frame_host()->GetProcess());
  ASSERT_EQ(cross_origin_root->current_frame_host()->GetRenderWidgetHost(),
            same_origin->current_frame_host()->GetRenderWidgetHost());
  ExpectProperties(cross_origin_root->current_frame_host(),
                   blink::mojom::DisplayMode::kStandalone,
                   blink::mojom::ApplicationContext::kApplication);
  EXPECT_EQ(
      GetParam(),
      EvalJs(same_origin, "matchMedia('(display-mode: application)').matches"));
  EXPECT_EQ(true, EvalJs(same_origin,
                         "matchMedia('(display-mode: standalone)').matches"));
  EXPECT_EQ(false, EvalJs(cross_origin_root,
                          "matchMedia('(display-mode: application)').matches"));
  EXPECT_EQ(!GetParam(),
            EvalJs(cross_origin_root,
                   "matchMedia('(display-mode: standalone)').matches"));
}

IN_PROC_BROWSER_TEST_P(ApplicationVisualPropertiesBrowserTest,
                       HiddenSameOriginFrameHasInitialApplicationContext) {
  delegate_.set_display_mode(blink::mojom::DisplayMode::kStandalone);
  delegate_.set_application_context(
      blink::mojom::ApplicationContext::kApplication);
  shell()->web_contents()->SetDelegate(&delegate_);
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL(
                   "a.com", "/cross_site_iframe_factory.html?a(b)")));
  auto* contents = static_cast<WebContentsImpl*>(shell()->web_contents());
  FrameTreeNode* root = contents->GetPrimaryFrameTree().root();
  FrameTreeNode* parent = root->child_at(0);
  ASSERT_TRUE(
      ExecJs(parent, JsReplace(R"JS(
    const child = document.createElement('iframe');
    child.style.display = 'none';
    child.src = $1;
    document.body.appendChild(child);
  )JS",
                               embedded_test_server()->GetURL(
                                   "a.com", "/application-context.html"))));
  ASSERT_TRUE(WaitForLoadStop(contents));
  FrameTreeNode* child = parent->child_at(0);
  ASSERT_EQ(root->current_frame_host()->GetProcess(),
            child->current_frame_host()->GetProcess());
  EXPECT_EQ(GetParam(), EvalJs(child, "initialMatches[0]"));
  EXPECT_EQ(true, EvalJs(child, "initialMatches[1]"));

  // Repeat without relying on a resize, visibility change, or explicit sync.
  ASSERT_TRUE(NavigateToURLFromRenderer(
      child, embedded_test_server()->GetURL(
                 "a.com", "/application-context.html?again")));
  EXPECT_EQ(GetParam(), EvalJs(child, "initialMatches[0]"));
  EXPECT_EQ(true, EvalJs(child, "initialMatches[1]"));

  // The new outermost main-frame process also needs metadata before commit.
  ASSERT_TRUE(NavigateToURL(
      shell(),
      embedded_test_server()->GetURL("b.com", "/application-context.html")));
  EXPECT_EQ(GetParam(), EvalJs(contents, "initialMatches[0]"));
  EXPECT_EQ(true, EvalJs(contents, "initialMatches[1]"));
}

IN_PROC_BROWSER_TEST_P(ApplicationVisualPropertiesBrowserTest,
                       CrossOriginInitialPropertiesAndNavigation) {
  IsolateOriginsForTesting(embedded_test_server(), shell()->web_contents(),
                           std::vector<std::string>{"sub.a.com"});
  delegate_.set_display_mode(blink::mojom::DisplayMode::kStandalone);
  delegate_.set_application_context(
      blink::mojom::ApplicationContext::kApplication);
  shell()->web_contents()->SetDelegate(&delegate_);
  InitialApplicationPropertiesObserver observer(shell()->web_contents(),
                                                GetParam());

  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL(
                   "a.com", "/cross_site_iframe_factory.html?a(b(a),b)")));
  auto* contents = static_cast<WebContentsImpl*>(shell()->web_contents());
  FrameTreeNode* root = contents->GetPrimaryFrameTree().root();
  FrameTreeNode* child = root->child_at(0);
  const auto filtered_mode = GetParam()
                                 ? blink::mojom::DisplayMode::kBrowser
                                 : blink::mojom::DisplayMode::kStandalone;
  ExpectProperties(root->current_frame_host(),
                   blink::mojom::DisplayMode::kStandalone,
                   blink::mojom::ApplicationContext::kApplication);
  ExpectProperties(child->current_frame_host(), filtered_mode,
                   blink::mojom::ApplicationContext::kNone);
  ExpectProperties(child->child_at(0)->current_frame_host(),
                   blink::mojom::DisplayMode::kStandalone,
                   blink::mojom::ApplicationContext::kApplication);
  EXPECT_GE(observer.observed_widgets(), 2u);

  // Check a same-site cross-origin OOPIF, then reuse the b.com process.
  ASSERT_TRUE(NavigateToURLFromRenderer(
      child, embedded_test_server()->GetURL("sub.a.com", "/title2.html")));
  ASSERT_NE(root->current_frame_host()->GetProcess(),
            child->current_frame_host()->GetProcess());
  ExpectProperties(child->current_frame_host(), filtered_mode,
                   blink::mojom::ApplicationContext::kNone);
  ASSERT_TRUE(NavigateToURLFromRenderer(
      child, embedded_test_server()->GetURL("b.com", "/title2.html")));
  ExpectProperties(child->current_frame_host(), filtered_mode,
                   blink::mojom::ApplicationContext::kNone);
  EXPECT_GE(observer.observed_widgets(), 4u);

  // Returning to the top-level origin must restore the application context.
  ASSERT_TRUE(NavigateToURLFromRenderer(
      child, embedded_test_server()->GetURL("a.com", "/title2.html")));
  ExpectProperties(child->current_frame_host(),
                   blink::mojom::DisplayMode::kStandalone,
                   blink::mojom::ApplicationContext::kApplication);
}

IN_PROC_BROWSER_TEST_P(ApplicationVisualPropertiesBrowserTest,
                       CrossOriginPropertyUpdates) {
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL(
                   "a.com", "/cross_site_iframe_factory.html?a(b(a))")));
  shell()->web_contents()->SetDelegate(&delegate_);
  auto* contents = static_cast<WebContentsImpl*>(shell()->web_contents());
  FrameTreeNode* root = contents->GetPrimaryFrameTree().root();
  FrameTreeNode* cross_origin = root->child_at(0);
  FrameTreeNode* same_origin = cross_origin->child_at(0);
  delegate_.set_application_context(
      blink::mojom::ApplicationContext::kApplication);

  for (auto mode : {blink::mojom::DisplayMode::kStandalone,
                    blink::mojom::DisplayMode::kMinimalUi,
                    blink::mojom::DisplayMode::kWindowControlsOverlay,
                    blink::mojom::DisplayMode::kTabbed,
                    blink::mojom::DisplayMode::kUnframed,
                    blink::mojom::DisplayMode::kBrowser,
                    blink::mojom::DisplayMode::kFullscreen,
                    blink::mojom::DisplayMode::kPictureInPicture}) {
    SCOPED_TRACE(testing::PrintToString(mode));
    delegate_.set_display_mode(mode);
    SynchronizeWidgets();
    ExpectProperties(root->current_frame_host(), mode,
                     blink::mojom::ApplicationContext::kApplication);
    ExpectProperties(same_origin->current_frame_host(), mode,
                     blink::mojom::ApplicationContext::kApplication);
    const bool hide_mode = GetParam() &&
                           mode != blink::mojom::DisplayMode::kBrowser &&
                           mode != blink::mojom::DisplayMode::kFullscreen &&
                           mode != blink::mojom::DisplayMode::kPictureInPicture;
    ExpectProperties(cross_origin->current_frame_host(),
                     hide_mode ? blink::mojom::DisplayMode::kBrowser : mode,
                     blink::mojom::ApplicationContext::kNone);
  }

  delegate_.set_application_context(blink::mojom::ApplicationContext::kNone);
  SynchronizeWidgets();
  ExpectProperties(root->current_frame_host(),
                   blink::mojom::DisplayMode::kPictureInPicture,
                   blink::mojom::ApplicationContext::kNone);
  ExpectProperties(same_origin->current_frame_host(),
                   blink::mojom::DisplayMode::kPictureInPicture,
                   blink::mojom::ApplicationContext::kNone);
}

// TODO(crbug.com/40121997): Unlike most VisualProperties, the DisplayMode does
// not propagate down the tree of RenderWidgets, but is sent independently to
// each RenderWidget.
IN_PROC_BROWSER_TEST_F(RenderWidgetHostViewChildFrameBrowserTest,
                       VisualPropertiesPropagation_DisplayMode) {
  GURL main_url(embedded_test_server()->GetURL(
      "a.com", "/cross_site_iframe_factory.html?a(b(a))"));
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  auto* web_contents = static_cast<WebContentsImpl*>(shell()->web_contents());

  DisplayModeControllingWebContentsDelegate display_mode_delegate;
  shell()->web_contents()->SetDelegate(&display_mode_delegate);

  // Main frame.
  FrameTreeNode* root = web_contents->GetPrimaryFrameTree().root();
  RenderWidgetHostImpl* root_widget =
      root->current_frame_host()->GetRenderWidgetHost();
  // Out-of-process frame.
  FrameTreeNode* oopchild = root->child_at(0);
  RenderWidgetHostImpl* oopchild_widget =
      oopchild->current_frame_host()->GetRenderWidgetHost();
  // In-process frame.
  FrameTreeNode* ipchild = oopchild->child_at(0);
  RenderWidgetHostImpl* ipchild_widget =
      ipchild->current_frame_host()->GetRenderWidgetHost();
  EXPECT_NE(root_widget, ipchild_widget);

  // Check all frames for the initial value.
  EXPECT_EQ(
      true,
      EvalJs(root, "window.matchMedia('(display-mode: browser)').matches"));
  EXPECT_EQ(
      true,
      EvalJs(oopchild, "window.matchMedia('(display-mode: browser)').matches"));
  EXPECT_EQ(
      true,
      EvalJs(ipchild, "window.matchMedia('(display-mode: browser)').matches"));

  // The display mode changes.
  display_mode_delegate.set_display_mode(
      blink::mojom::DisplayMode::kStandalone);
  // Each RenderWidgetHost would need to hear about that by having
  // SynchronizeVisualProperties() called. It's not clear what triggers that but
  // the place that changes the DisplayMode would be responsible.
  //
  // We ignore the pending ack to ensure this IPC is sent immediately.
  EXPECT_TRUE(root_widget->SynchronizeVisualPropertiesIgnoringPendingAck());
  EXPECT_TRUE(oopchild_widget->SynchronizeVisualPropertiesIgnoringPendingAck());
  EXPECT_TRUE(ipchild_widget->SynchronizeVisualPropertiesIgnoringPendingAck());

  // Check all frames for the changed value.
  EXPECT_EQ(
      true,
      EvalJsAfterLifecycleUpdate(
          root, "", "window.matchMedia('(display-mode: standalone)').matches"));
  EXPECT_EQ(true,
            EvalJsAfterLifecycleUpdate(
                oopchild, "",
                "window.matchMedia('(display-mode: standalone)').matches"));
  EXPECT_EQ(true,
            EvalJsAfterLifecycleUpdate(
                ipchild, "",
                "window.matchMedia('(display-mode: standalone)').matches"));

  // Navigate a frame to b.com, which we already have a process for.
  GURL same_site_url(embedded_test_server()->GetURL("b.com", "/title2.html"));
  EXPECT_TRUE(NavigateToURLFromRenderer(root->child_at(0), same_site_url));

  // The navigated frame sees the correct (non-default) value.
  EXPECT_EQ(true,
            EvalJs(root->child_at(0),
                   "window.matchMedia('(display-mode: standalone)').matches"));

  // Navigate the frame to c.com, which we don't have a process for.
  GURL cross_site_url(embedded_test_server()->GetURL("c.com", "/title2.html"));
  EXPECT_TRUE(NavigateToURLFromRenderer(root->child_at(0), cross_site_url));

  // The navigated frame sees the correct (non-default) value.
  EXPECT_EQ(true,
            EvalJs(root->child_at(0),
                   "window.matchMedia('(display-mode: standalone)').matches"));
}

// Validate that the root widget's viewport segments are correctly propagated
// via the SynchronizeVisualProperties cascade.
// Flaky on Mac, Linux and Android (http://crbug/1089994).
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || \
    BUILDFLAG(IS_ANDROID)
#define MAYBE_VisualPropertiesPropagation_RootViewportSegments \
  DISABLED_VisualPropertiesPropagation_RootViewportSegments
#else
#define MAYBE_VisualPropertiesPropagation_RootViewportSegments \
  VisualPropertiesPropagation_RootViewportSegments
#endif
IN_PROC_BROWSER_TEST_F(RenderWidgetHostViewChildFrameBrowserTest,
                       MAYBE_VisualPropertiesPropagation_RootViewportSegments) {
  GURL main_url(embedded_test_server()->GetURL(
      "a.com", "/cross_site_iframe_factory.html?a(b(c),a)"));
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  auto* web_contents = static_cast<WebContentsImpl*>(shell()->web_contents());

  // Main frame/root view.
  FrameTreeNode* root = web_contents->GetPrimaryFrameTree().root();
  RenderWidgetHostImpl* root_widget =
      root->current_frame_host()->GetRenderWidgetHost();
  RenderWidgetHostViewBase* root_view = root_widget->GetView();
  // Out-of-process child frame.
  FrameTreeNode* oopchild = root->child_at(0);
  // Out-of-process descendant frame (child of the first oop-iframe).
  FrameTreeNode* oopdescendant = oopchild->child_at(0);

  const gfx::Size root_view_size = root_view->GetVisibleViewportSize();
  const int kDisplayFeatureLength = 10;
  DisplayFeature emulated_display_feature{
      DisplayFeature::Orientation::kVertical,
      /* offset */ root_view_size.width() / 2 - kDisplayFeatureLength / 2,
      /* mask_length */ kDisplayFeatureLength};
  std::vector<gfx::Rect> expected_segments;
  expected_segments.emplace_back(0, 0, emulated_display_feature.offset,
                                 root_view_size.height());
  const int second_segment_offset =
      emulated_display_feature.offset + emulated_display_feature.mask_length;
  expected_segments.emplace_back(second_segment_offset, 0,
                                 root_view_size.width() - second_segment_offset,
                                 root_view_size.height());

  std::optional<blink::VisualProperties> properties =
      oopchild->current_frame_host()
          ->GetRenderWidgetHost()
          ->LastComputedVisualProperties();
  EXPECT_TRUE(properties);
  EXPECT_TRUE(properties->local_surface_id);
  viz::LocalSurfaceId oopchild_initial_lsid =
      properties->local_surface_id.value();

  properties = oopdescendant->current_frame_host()
                   ->GetRenderWidgetHost()
                   ->LastComputedVisualProperties();
  EXPECT_TRUE(properties);
  EXPECT_TRUE(properties->local_surface_id);
  viz::LocalSurfaceId oopdescendant_initial_lsid =
      properties->local_surface_id.value();

  {
    // Watch for visual properties changes, first to the child oop-iframe, then
    // to the descendant (at which point we're done and can validate the
    // values).
    root_view->OverrideDisplayFeatureForEmulation(&emulated_display_feature);

    while (true) {
      properties = oopchild->current_frame_host()
                       ->GetRenderWidgetHost()
                       ->LastComputedVisualProperties();
      if (properties && properties->local_surface_id &&
          oopchild_initial_lsid < properties->local_surface_id) {
        EXPECT_EQ(properties->root_widget_viewport_segments, expected_segments);
        break;
      }
      base::RunLoop().RunUntilIdle();
    }
    while (true) {
      properties = oopdescendant->current_frame_host()
                       ->GetRenderWidgetHost()
                       ->LastComputedVisualProperties();
      if (properties && properties->local_surface_id &&
          oopdescendant_initial_lsid < properties->local_surface_id) {
        EXPECT_EQ(properties->root_widget_viewport_segments, expected_segments);
        break;
      }
      base::RunLoop().RunUntilIdle();
    }
  }

  {
    // Creating a new local frame root (navigating a.com to c.com) should also
    // propagate the property to the new local frame root. Note that we're
    // re-using the existing RenderProcessHost from c.com (aka
    // |oopdescendant_rph|).
    GURL new_frame_url(embedded_test_server()->GetURL("c.com", "/title2.html"));
    EXPECT_TRUE(NavigateToURLFromRenderer(root->child_at(1), new_frame_url));

    while (true) {
      properties = oopdescendant->current_frame_host()
                       ->GetRenderWidgetHost()
                       ->LastComputedVisualProperties();
      // This check is needed, since we'll get an IPC originating from
      // RenderWidgetHostImpl immediately after the frame is added with the
      // incorrect value (the segments are cascaded from the parent renderer
      // when the frame is added in that process). So we need to wait for
      // the outgoing VisualProperties triggered from the parent renderer
      // and comes in via the CrossProcessFrameConnector, which can happen
      // after NavigateToURLFromRenderer completes.
      if (properties &&
          properties->root_widget_viewport_segments == expected_segments) {
        break;
      }
      base::RunLoop().RunUntilIdle();
    }
  }
}

IN_PROC_BROWSER_TEST_F(RenderWidgetHostViewChildFrameBrowserTest,
                       SetTextDirection) {
  GURL main_url(embedded_test_server()->GetURL(
      "a.com", "/cross_site_iframe_factory.html?a(a,b)"));
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  auto* web_contents = static_cast<WebContentsImpl*>(shell()->web_contents());

  // Main frame.
  FrameTreeNode* root = web_contents->GetPrimaryFrameTree().root();
  RenderWidgetHostImpl* root_widget =
      root->current_frame_host()->GetRenderWidgetHost();
  ASSERT_TRUE(ExecJs(root->current_frame_host(),
                     "var elem = document.createElement('input'); "
                     "elem.id = 'mainframe_input_id';"
                     "document.body.appendChild(elem);"
                     "document.getElementById('mainframe_input_id').focus();"));
  root_widget->UpdateTextDirection(base::i18n::RIGHT_TO_LEFT);
  root_widget->NotifyTextDirection();
  EXPECT_EQ("rtl", EvalJs(root->current_frame_host(),
                          "document.getElementById('mainframe_input_id').dir"));

  // In-process frame.
  FrameTreeNode* ipchild = root->child_at(0);
  RenderWidgetHostImpl* ipchild_widget =
      ipchild->current_frame_host()->GetRenderWidgetHost();
  ASSERT_TRUE(ExecJs(ipchild->current_frame_host(),
                     "var elem = document.createElement('input'); "
                     "elem.id = 'ipchild_input_id';"
                     "document.body.appendChild(elem);"
                     "document.getElementById('ipchild_input_id').focus();"));
  ipchild_widget->UpdateTextDirection(base::i18n::LEFT_TO_RIGHT);
  ipchild_widget->NotifyTextDirection();
  EXPECT_EQ("ltr", EvalJs(ipchild->current_frame_host(),
                          "document.getElementById('ipchild_input_id').dir"));

  // Out-of-process frame.
  FrameTreeNode* oopchild = root->child_at(1);
  RenderWidgetHostImpl* oopchild_widget =
      oopchild->current_frame_host()->GetRenderWidgetHost();
  ASSERT_TRUE(ExecJs(oopchild->current_frame_host(),
                     "var elem = document.createElement('input'); "
                     "elem.id = 'oop_input_id';"
                     "document.body.appendChild(elem);"
                     "document.getElementById('oop_input_id').focus();"));
  oopchild_widget->UpdateTextDirection(base::i18n::RIGHT_TO_LEFT);
  oopchild_widget->NotifyTextDirection();
  EXPECT_EQ("rtl", EvalJs(oopchild->current_frame_host(),
                          "document.getElementById('oop_input_id').dir"));

  // In case of UNKNOWN_DIRECTION, old value of direction is maintained.
  oopchild_widget->UpdateTextDirection(base::i18n::UNKNOWN_DIRECTION);
  oopchild_widget->NotifyTextDirection();
  EXPECT_EQ("rtl", EvalJs(oopchild->current_frame_host(),
                          "document.getElementById('oop_input_id').dir"));
}

}  // namespace

}  // namespace content
