// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/get_screenshot_tool.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/metrics/field_trial_params.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/test_timeouts.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/execution_engine.h"
#include "chrome/browser/actor/tool_result_data.h"
#include "chrome/browser/actor/tools/get_screenshot_tool_request.h"
#include "chrome/browser/actor/tools/get_screenshot_tool_result.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/common/actor/action_result.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/optimization_guide/content/browser/no_response_ai_page_content_agent.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/result_codes.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_utils.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/display/display_switches.h"
#include "ui/gfx/codec/jpeg_codec.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/vector2d.h"
#include "url/gurl.h"

namespace actor {
namespace {

SkBitmap CaptureScreenshotBitmap(ActorTask& task, tabs::TabInterface& tab) {
  ActResultFuture result;
  std::unique_ptr<ToolRequest> request = MakeGetScreenshotRequest(tab);
  task.Act(ToRequestList(request), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(result.Get().size(), 1u);
  if (result.Get().size() != 1u) {
    return SkBitmap();
  }
  const ToolResult& tool_result = result.Get()[0].tool_result;
  EXPECT_FALSE(
      tool_result.deprecated_action_result()->requires_page_stabilization);
  EXPECT_NE(tool_result.data(), nullptr);
  if (!tool_result.data()) {
    return SkBitmap();
  }
  const GetScreenshotToolResult* screenshot =
      tool_result.data()->As<GetScreenshotToolResult>();
  EXPECT_NE(screenshot, nullptr);
  if (!screenshot) {
    return SkBitmap();
  }
  EXPECT_EQ(screenshot->mime_type, "image/jpeg");
  SkBitmap bitmap = gfx::JPEGCodec::Decode(screenshot->image_data);
  EXPECT_FALSE(bitmap.isNull());
  if (!bitmap.isNull()) {
    EXPECT_GT(bitmap.width(), 0);
    EXPECT_GT(bitmap.height(), 0);
    EXPECT_EQ(screenshot->dimensions,
              gfx::Size(bitmap.width(), bitmap.height()));
  }
  return bitmap;
}

void ExpectPixelNear(const SkBitmap& bitmap,
                     std::optional<gfx::Point> point,
                     SkColor expected) {
  if (!point) {
    return;
  }
  ASSERT_TRUE(gfx::Rect(bitmap.width(), bitmap.height()).Contains(*point))
      << "Point " << point->ToString() << " outside " << bitmap.width() << "x"
      << bitmap.height();
  // Tolerance absorbs lossy JPEG re-encoding while keeping solid red,
  // low-opacity pink, green, white, and black well separated.
  static constexpr int kChannelTolerance = 0x3F;
  const SkColor actual = bitmap.getColor(point->x(), point->y());
  EXPECT_NEAR(SkColorGetR(actual), SkColorGetR(expected), kChannelTolerance)
      << "At " << point->ToString();
  EXPECT_NEAR(SkColorGetG(actual), SkColorGetG(expected), kChannelTolerance)
      << "At " << point->ToString();
  EXPECT_NEAR(SkColorGetB(actual), SkColorGetB(expected), kChannelTolerance)
      << "At " << point->ToString();
}

class ActorGetScreenshotToolBrowserTest : public ActorToolsTest {
 public:
  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_https_test_server().Start());
  }
};

IN_PROC_BROWSER_TEST_F(ActorGetScreenshotToolBrowserTest, GetScreenshot) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/simple.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  content::WaitForCopyableViewInWebContents(web_contents());

  SkBitmap bitmap = CaptureScreenshotBitmap(actor_task(), *active_tab());
  EXPECT_FALSE(bitmap.isNull());
}

IN_PROC_BROWSER_TEST_F(ActorGetScreenshotToolBrowserTest,
                       FailsClosedWhenPageContentUnavailable) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/simple.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  content::WaitForCopyableViewInWebContents(web_contents());

  optimization_guide::NoResponseAIPageContentAgent apc_agent(
      web_contents()->GetPrimaryMainFrame());
  ActResultFuture result;
  std::unique_ptr<ToolRequest> request =
      MakeGetScreenshotRequest(*active_tab());
  actor_task().Act(ToRequestList(request), result.GetCallback());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return execution_engine().state() == ExecutionEngine::State::kToolInvoke;
  }));
  apc_agent.WaitForRequest();
  apc_agent.Disconnect();

  ExpectErrorResult(result, mojom::ActionResultCode::kScreenshotCaptureFailed);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_EQ(result.Get()[0].tool_result.data(), nullptr);
}

IN_PROC_BROWSER_TEST_F(ActorGetScreenshotToolBrowserTest, TabWentAway) {
  ActResultFuture result;
  std::unique_ptr<ToolRequest> request =
      std::make_unique<GetScreenshotToolRequest>(
          ActorSurfaceHandle::CreateForTesting());
  actor_task().Act(ToRequestList(request), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kTabWentAway);
}

IN_PROC_BROWSER_TEST_F(ActorGetScreenshotToolBrowserTest, DisallowedScheme) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GURL("chrome://version")));

  ActResultFuture result;
  std::unique_ptr<ToolRequest> request =
      MakeGetScreenshotRequest(*active_tab());
  actor_task().Act(ToRequestList(request), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kActionsBlockedForScheme);
}

IN_PROC_BROWSER_TEST_F(ActorGetScreenshotToolBrowserTest, CrashedTab) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/simple.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  content::CrashTab(web_contents());
  ASSERT_TRUE(web_contents()->IsCrashed());

  ActResultFuture result;
  std::unique_ptr<ToolRequest> request =
      MakeGetScreenshotRequest(*active_tab());
  actor_task().Act(ToRequestList(request), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kRendererCrashed);
}

IN_PROC_BROWSER_TEST_F(ActorGetScreenshotToolBrowserTest,
                       PageChangedBeforeToolCreation) {
  const GURL url1 =
      embedded_https_test_server().GetURL("example.com", "/actor/simple.html");
  const GURL url2 =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url1));

  std::unique_ptr<ToolRequest> request =
      MakeGetScreenshotRequest(*active_tab());
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url2));

  ActResultFuture result;
  actor_task().Act(ToRequestList(request), result.GetCallback());
  ExpectErrorResult(result,
                    mojom::ActionResultCode::kScreenshotCapturePageChanged);
}

IN_PROC_BROWSER_TEST_F(ActorGetScreenshotToolBrowserTest,
                       PageChangedDuringCapture) {
  const GURL url1 =
      embedded_https_test_server().GetURL("example.com", "/actor/simple.html");
  const GURL url2 =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url1));
  content::WaitForCopyableViewInWebContents(web_contents());

  base::test::TestFuture<mojom::ActionResultPtr> add_tab_result;
  actor_task().AddActorSurface(
      ActorSurfaceHandle::From(active_tab()->GetHandle()),
      /*stop_task_on_detach=*/true, add_tab_result.GetCallback());
  ASSERT_TRUE(IsOk(*add_tab_result.Get()));

  content::TestNavigationManager nav_manager(web_contents(), url2);
  content::NavigationController::LoadURLParams params(url2);
  web_contents()->GetController().LoadURLWithParams(params);
  ASSERT_TRUE(nav_manager.WaitForResponse());

  ActResultFuture result;
  std::unique_ptr<ToolRequest> request =
      MakeGetScreenshotRequest(*active_tab());
  actor_task().Act(ToRequestList(request), result.GetCallback());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return execution_engine().state() == ExecutionEngine::State::kToolInvoke;
  }));

  nav_manager.ResumeNavigation();
  ASSERT_TRUE(nav_manager.WaitForNavigationFinished());

  ExpectErrorResult(result,
                    mojom::ActionResultCode::kScreenshotCapturePageChanged);
}

IN_PROC_BROWSER_TEST_F(ActorGetScreenshotToolBrowserTest,
                       CrashedDuringCapture) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/simple.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  content::WaitForCopyableViewInWebContents(web_contents());

  content::RenderProcessHost* process =
      web_contents()->GetPrimaryMainFrame()->GetProcess();
  content::RenderProcessHostWatcher exit_watcher(
      process, content::RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
  execution_engine().set_tool_invoke_callback_for_testing(
      base::BindLambdaForTesting(
          [&]() { process->Shutdown(content::RESULT_CODE_KILLED); }));

  ActResultFuture result;
  std::unique_ptr<ToolRequest> request =
      MakeGetScreenshotRequest(*active_tab());
  actor_task().Act(ToRequestList(request), result.GetCallback());

  // Whether the capture finishes, fails, or sees the crash first depends on
  // timing, so this only checks that the tool replies.
  EXPECT_TRUE(result.Wait());
  exit_watcher.Wait();
}

IN_PROC_BROWSER_TEST_F(ActorGetScreenshotToolBrowserTest,
                       CancelledDuringCapture) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/simple.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  content::WaitForCopyableViewInWebContents(web_contents());

  std::unique_ptr<ToolRequest> request =
      MakeGetScreenshotRequest(*active_tab());
  ToolRequest::CreateToolResult create_result =
      request->CreateTool(actor_task().id(), execution_engine());
  ASSERT_TRUE(IsOk(*create_result.result));
  ASSERT_NE(create_result.tool, nullptr);

  base::test::TestFuture<ToolResult> invoke_result;
  create_result.tool->Invoke(invoke_result.GetCallback());
  create_result.tool->Cancel();
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_FALSE(invoke_result.IsReady());
}

std::unique_ptr<net::test_server::HttpResponse> HandleRedactionTestRequest(
    const net::test_server::HttpRequest& request) {
  const GURL url = request.GetURL();
  const std::string_view path = url.path();
  const std::string_view port = url.port();

  auto make_html = [](std::string body) {
    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->set_content_type("text/html");
    response->set_content(std::move(body));
    return response;
  };
  auto make_solid_page = [&](std::string_view color,
                             std::string_view extra = "") {
    return make_html(base::StrCat(
        {"<!doctype html><style>html,body{margin:0;width:100%;height:100%;"
         "background:",
         color, ";}</style>", extra}));
  };
  auto make_host_page = [&](std::string_view body_html) {
    return make_html(base::StrCat(
        {"<!doctype html>"
         "<meta name='viewport' content='width=device-width,initial-scale=1'>"
         "<style>html,body{margin:0;background:#ffffff;}</style>",
         body_html,
         "<div id='bg' style='position:fixed;left:220px;top:20px;"
         "width:60px;height:60px;background:#ffffff;'></div>"}));
  };
  auto make_target_iframe = [](std::string_view attrs,
                               std::string_view extra_style = "") {
    return base::StrCat({"<iframe id='target' ", attrs,
                         " style='position:fixed;left:20px;top:20px;"
                         "width:120px;height:120px;border:0;",
                         extra_style, "'></iframe>"});
  };

  if (path == "/red.html") {
    return make_solid_page("#ff0000");
  }
  if (path == "/green.html") {
    return make_solid_page("#00ff00");
  }
  if (path == "/cross_origin_iframe") {
    return make_host_page(make_target_iframe(
        base::StrCat({"src='https://b.test:", port, "/red.html'"})));
  }
  if (path == "/same_site_cross_origin_iframe") {
    return make_host_page(make_target_iframe(
        base::StrCat({"src='https://sub.a.test:", port, "/red.html'"})));
  }
  if (path == "/low_opacity_cross_origin_iframe") {
    return make_host_page(make_target_iframe(
        base::StrCat({"src='https://b.test:", port, "/red.html'"}),
        "opacity:0.07;"));
  }
  if (path == "/same_origin_iframe") {
    return make_host_page(make_target_iframe(
        base::StrCat({"src='https://a.test:", port, "/green.html'"})));
  }
  if (path == "/cross_origin_object") {
    return make_host_page(
        base::StrCat({"<object id='target' data='https://b.test:", port,
                      "/red.html' type='text/html' "
                      "style='position:fixed;left:20px;top:20px;"
                      "width:120px;height:120px;'></object>"}));
  }
  if (path == "/same_origin_object") {
    return make_host_page(
        base::StrCat({"<object id='target' data='https://a.test:", port,
                      "/green.html' type='text/html' "
                      "style='position:fixed;left:20px;top:20px;"
                      "width:120px;height:120px;'></object>"}));
  }
  if (path == "/sandboxed_opaque_iframe") {
    return make_host_page(make_target_iframe(
        "sandbox='allow-scripts' "
        "srcdoc=\"<style>html,body{margin:0;width:100%;height:100%;"
        "background:#ff0000;}</style>\""));
  }
  if (path == "/nested_outer_same_origin") {
    return make_solid_page(
        "#00ff00",
        base::StrCat({"<iframe id='inner' src='https://b.test:", port,
                      "/red.html' style='position:fixed;left:60px;top:60px;"
                      "width:80px;height:80px;border:0;'></iframe>"}));
  }
  if (path == "/nested_cross_origin_iframe") {
    return make_host_page(base::StrCat(
        {"<iframe id='outer' src='https://a.test:", port,
         "/nested_outer_same_origin' style='position:fixed;left:20px;top:20px;"
         "width:160px;height:160px;border:0;'></iframe>"}));
  }
  return nullptr;
}

class ActorGetScreenshotToolRedactionBrowserTest
    : public ActorToolsTest,
      public testing::WithParamInterface<float> {
 public:
  ActorGetScreenshotToolRedactionBrowserTest() {
    // `EnablePixelOutput()` uses software rendering on headless bots, which can
    // exceed the default screenshot and APC timeouts on slow builds such as
    // Windows ASan (crbug.com/598256445).
    feature_list_.InitWithFeaturesAndParameters(
        {{page_content_annotations::kGlicTabScreenshotExperiment,
          {{page_content_annotations::kScreenshotTimeout.name,
            base::StrCat({base::NumberToString(
                              TestTimeouts::action_timeout().InMilliseconds()),
                          "ms"})}}}},
        /*disabled_features=*/{optimization_guide::features::
                                   kGetAIPageContentMainFrameTimeoutEnabled,
                               optimization_guide::features::
                                   kGetAIPageContentSubframeTimeoutEnabled});
  }

  void SetUp() override {
    // Enable real pixel readback at the parameterized scale factor so black
    // redaction boxes are distinguishable from unredacted content and device
    // pixel coordinate alignment is tested on both 1x and HiDPI displays.
    EnablePixelOutput(GetParam());
    ActorToolsTest::SetUp();
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    ActorToolsTest::SetUpCommandLine(command_line);
    // `EnablePixelOutput()` sets `--force-device-scale-factor` itself and
    // DCHECKs that `SetUpCommandLine()` did not already append it.
    command_line->RemoveSwitch(switches::kForceDeviceScaleFactor);
  }

  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    embedded_https_test_server().SetSSLConfig(
        net::EmbeddedTestServer::CERT_TEST_NAMES);
    embedded_https_test_server().RegisterRequestHandler(
        base::BindRepeating(&HandleRedactionTestRequest));
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

 protected:
  void NavigateAndWaitForFrames(std::string_view path) {
    const GURL url = embedded_https_test_server().GetURL("a.test", path);
    ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
    std::vector<content::GlobalRenderFrameHostId> subframe_ids;
    content::RenderFrameHost* main_rfh = web_contents()->GetPrimaryMainFrame();
    content::RenderWidgetHost* main_rwh = main_rfh->GetRenderWidgetHost();
    main_rfh->ForEachRenderFrameHost([&](content::RenderFrameHost* rfh) {
      if (rfh->IsRenderFrameLive() && rfh->GetView() &&
          rfh->GetRenderWidgetHost() != main_rwh) {
        subframe_ids.push_back(rfh->GetGlobalId());
      }
    });
    for (const content::GlobalRenderFrameHostId& id : subframe_ids) {
      if (auto* rfh = content::RenderFrameHost::FromID(id);
          rfh && rfh->GetView()) {
        content::WaitForCopyableViewInFrame(rfh);
      }
    }
    content::WaitForCopyableViewInWebContents(web_contents());
    content::RenderWidgetHostView* view =
        web_contents()->GetRenderWidgetHostView();
    ASSERT_TRUE(view);
    ASSERT_NEAR(view->GetDeviceScaleFactor(), GetParam(), 0.001f);
  }

  // Returns the screenshot pixel coordinates for the element matching
  // `selector`: its center when `offset_css` is `std::nullopt`, or shifted by
  // `offset_css` from its top-left corner.
  std::optional<gfx::Point> ElementPixelPoint(
      std::string_view selector,
      std::optional<gfx::Vector2d> offset_css = std::nullopt) {
    const content::EvalJsResult eval_result = content::EvalJs(
        web_contents(),
        content::JsReplace(
            "(() => {"
            "  const r = document.querySelector($1).getBoundingClientRect();"
            "  const s = window.devicePixelRatio * visualViewport.scale;"
            "  const x = $2 ? (r.left + $3) : (r.left + r.width / 2);"
            "  const y = $2 ? (r.top + $4) : (r.top + r.height / 2);"
            "  return [Math.floor(x * s), Math.floor(y * s)];"
            "})()",
            selector, offset_css.has_value(), offset_css ? offset_css->x() : 0,
            offset_css ? offset_css->y() : 0));
    EXPECT_TRUE(eval_result.is_list()) << eval_result;
    if (!eval_result.is_list()) {
      return std::nullopt;
    }
    const base::ListValue& coords = eval_result.ExtractList();
    EXPECT_EQ(coords.size(), 2u);
    if (coords.size() != 2u || !coords[0].is_int() || !coords[1].is_int()) {
      ADD_FAILURE() << "Expected two integer pixel coordinates";
      return std::nullopt;
    }
    return gfx::Point(coords[0].GetInt(), coords[1].GetInt());
  }

  void ExpectTargetAndBackground(const SkBitmap& bitmap,
                                 SkColor expected_target_color) {
    // Check center and inset corners away from JPEG MCU edges, plus a nearby
    // pixel outside `#target` and `#bg`, so shifted or shrunk redaction boxes
    // fail the test.
    ExpectPixelNear(bitmap, ElementPixelPoint("#target"),
                    expected_target_color);
    ExpectPixelNear(bitmap, ElementPixelPoint("#target", gfx::Vector2d(16, 16)),
                    expected_target_color);
    ExpectPixelNear(bitmap,
                    ElementPixelPoint("#target", gfx::Vector2d(104, 104)),
                    expected_target_color);
    ExpectPixelNear(bitmap,
                    ElementPixelPoint("#target", gfx::Vector2d(136, 60)),
                    SK_ColorWHITE);
    ExpectPixelNear(bitmap, ElementPixelPoint("#bg"), SK_ColorWHITE);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    All,
    ActorGetScreenshotToolRedactionBrowserTest,
    testing::Values(1.0f, 2.0f),
    [](const testing::TestParamInfo<float>& info) {
      return base::StrCat(
          {base::NumberToString(static_cast<int>(info.param)), "x"});
    });

IN_PROC_BROWSER_TEST_P(ActorGetScreenshotToolRedactionBrowserTest,
                       RedactsCrossOriginIframe) {
  ASSERT_NO_FATAL_FAILURE(NavigateAndWaitForFrames("/cross_origin_iframe"));
  SkBitmap bitmap = CaptureScreenshotBitmap(actor_task(), *active_tab());
  ASSERT_FALSE(bitmap.isNull());

  ExpectTargetAndBackground(bitmap, SK_ColorBLACK);
}

// Regression test for b/592436054: low-opacity cross-origin iframes must still
// be redacted in screenshots.
IN_PROC_BROWSER_TEST_P(ActorGetScreenshotToolRedactionBrowserTest,
                       RedactsLowOpacityCrossOriginIframe) {
  ASSERT_NO_FATAL_FAILURE(
      NavigateAndWaitForFrames("/low_opacity_cross_origin_iframe"));
  SkBitmap bitmap = CaptureScreenshotBitmap(actor_task(), *active_tab());
  ASSERT_FALSE(bitmap.isNull());

  ExpectTargetAndBackground(bitmap, SK_ColorBLACK);
}

IN_PROC_BROWSER_TEST_P(ActorGetScreenshotToolRedactionBrowserTest,
                       PreservesSameOriginIframe) {
  ASSERT_NO_FATAL_FAILURE(NavigateAndWaitForFrames("/same_origin_iframe"));
  SkBitmap bitmap = CaptureScreenshotBitmap(actor_task(), *active_tab());
  ASSERT_FALSE(bitmap.isNull());

  ExpectTargetAndBackground(bitmap, SK_ColorGREEN);
}

IN_PROC_BROWSER_TEST_P(ActorGetScreenshotToolRedactionBrowserTest,
                       RedactsSandboxedOpaqueIframe) {
  ASSERT_NO_FATAL_FAILURE(NavigateAndWaitForFrames("/sandboxed_opaque_iframe"));
  SkBitmap bitmap = CaptureScreenshotBitmap(actor_task(), *active_tab());
  ASSERT_FALSE(bitmap.isNull());

  ExpectTargetAndBackground(bitmap, SK_ColorBLACK);
}

IN_PROC_BROWSER_TEST_P(ActorGetScreenshotToolRedactionBrowserTest,
                       RedactsNestedCrossOriginIframeInsideSameOriginIframe) {
  ASSERT_NO_FATAL_FAILURE(
      NavigateAndWaitForFrames("/nested_cross_origin_iframe"));
  SkBitmap bitmap = CaptureScreenshotBitmap(actor_task(), *active_tab());
  ASSERT_FALSE(bitmap.isNull());

  // Outer same-origin iframe (20,20 160x160) stays green around its inner
  // cross-origin iframe (at +60,+60 80x80 inside the outer iframe).
  ExpectPixelNear(bitmap, ElementPixelPoint("#outer", gfx::Vector2d(25, 25)),
                  SK_ColorGREEN);
  ExpectPixelNear(bitmap, ElementPixelPoint("#outer", gfx::Vector2d(76, 76)),
                  SK_ColorBLACK);
  ExpectPixelNear(bitmap, ElementPixelPoint("#outer", gfx::Vector2d(124, 124)),
                  SK_ColorBLACK);
  ExpectPixelNear(bitmap, ElementPixelPoint("#bg"), SK_ColorWHITE);
}

IN_PROC_BROWSER_TEST_P(ActorGetScreenshotToolRedactionBrowserTest,
                       RedactsSameSiteCrossOriginIframe) {
  ASSERT_NO_FATAL_FAILURE(
      NavigateAndWaitForFrames("/same_site_cross_origin_iframe"));
  SkBitmap bitmap = CaptureScreenshotBitmap(actor_task(), *active_tab());
  ASSERT_FALSE(bitmap.isNull());

  ExpectTargetAndBackground(bitmap, SK_ColorBLACK);
}

IN_PROC_BROWSER_TEST_P(ActorGetScreenshotToolRedactionBrowserTest,
                       FailsClosedOnCrossOriginObject) {
  ASSERT_NO_FATAL_FAILURE(NavigateAndWaitForFrames("/cross_origin_object"));

  ActResultFuture result;
  std::unique_ptr<ToolRequest> request =
      MakeGetScreenshotRequest(*active_tab());
  actor_task().Act(ToRequestList(request), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kScreenshotCaptureFailed);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_EQ(result.Get()[0].tool_result.data(), nullptr);
}

IN_PROC_BROWSER_TEST_P(ActorGetScreenshotToolRedactionBrowserTest,
                       PreservesSameOriginObject) {
  ASSERT_NO_FATAL_FAILURE(NavigateAndWaitForFrames("/same_origin_object"));
  SkBitmap bitmap = CaptureScreenshotBitmap(actor_task(), *active_tab());
  ASSERT_FALSE(bitmap.isNull());

  ExpectTargetAndBackground(bitmap, SK_ColorGREEN);
}

}  // namespace
}  // namespace actor
