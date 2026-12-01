// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/get_pointer/get_pointer_tool.h"

#include <memory>
#include <string_view>
#include <utility>
#include <vector>

#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/test_timeouts.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/actor/actor_surface_handle.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/execution_engine.h"
#include "chrome/browser/actor/tools/get_pointer/get_pointer_result_builder.h"
#include "chrome/browser/actor/tools/get_pointer/get_pointer_tool_request.h"
#include "chrome/browser/actor/tools/get_pointer/get_pointer_tool_result.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/common/actor/action_result.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/codec/jpeg_codec.h"
#include "ui/gfx/geometry/point_f.h"
#include "url/gurl.h"

namespace actor {
namespace {

class ActorGetPointerToolBrowserTest : public ActorToolsTest {
 public:
  explicit ActorGetPointerToolBrowserTest(bool enable_tool = true) {
    feature_list_.InitWithFeatureState(kActorGetPointerTool, enable_tool);
  }

  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

  GURL GetUrl(std::string_view path) {
    return embedded_https_test_server().GetURL("example.com", path);
  }

  // Shows a page whose viewport is filled by a button.
  void NavigateToPageWithButton() {
    ASSERT_TRUE(
        content::NavigateToURL(web_contents(), GetUrl("/actor/simple.html")));
    ASSERT_TRUE(content::ExecJs(
        web_contents(),
        "document.body.innerHTML = \"<button style='position: fixed; left: 0; "
        "top: 0; width: 100%; height: 100%'>Buy</button>\";"));
    content::WaitForCopyableViewInWebContents(web_contents());
  }

  // Returns a request for the active tab. By default the user has pressed on
  // one place in it.
  std::unique_ptr<ToolRequest> MakeRequest(
      std::vector<PointerLocation> locations = {{.point = gfx::PointF(30, 18),
                                                 .is_press = true}},
      base::TimeDelta capture_timeout = TestTimeouts::action_timeout()) {
    return std::make_unique<GetPointerToolRequest>(
        ActorSurfaceHandle::From(active_tab()->GetHandle()),
        std::move(locations), GetPointerResultOptions(), capture_timeout);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// The tool answers with an image and a description of the place that the
// request says the user pointed at.
IN_PROC_BROWSER_TEST_F(ActorGetPointerToolBrowserTest, GetPointer) {
  base::HistogramTester histograms;
  NavigateToPageWithButton();

  std::unique_ptr<ToolRequest> request = MakeRequest();
  ActResultFuture result;
  actor_task().Act(ToRequestList(request), result.GetCallback());
  ExpectOkResult(result);

  ASSERT_EQ(result.Get().size(), 1u);
  const ToolResult& tool_result = result.Get()[0].tool_result;
  EXPECT_FALSE(
      tool_result.deprecated_action_result()->requires_page_stabilization);
  ASSERT_NE(tool_result.data(), nullptr);
  const GetPointerToolResult* pointer =
      tool_result.data()->As<GetPointerToolResult>();
  ASSERT_NE(pointer, nullptr);

  EXPECT_EQ(pointer->dict.FindStr("status"), "ok");
  const base::ListValue* points = pointer->dict.FindList("points");
  ASSERT_TRUE(points);
  ASSERT_EQ(points->size(), 1u);
  const base::DictValue& point = points->front().GetDict();
  EXPECT_EQ(point.FindStr("kind"), "press");
  EXPECT_TRUE(point.FindDict("node"));
  EXPECT_FALSE(gfx::JPEGCodec::Decode(pointer->image_data).isNull());

  histograms.ExpectTotalCount(kGetPointerCaptureLatencyHistogram, 1);
  histograms.ExpectUniqueSample(kGetPointerImageBytesHistogram,
                                pointer->image_data.size(), 1);
}

// A request without locations is answered, but without an image.
IN_PROC_BROWSER_TEST_F(ActorGetPointerToolBrowserTest, NoActivePointer) {
  base::HistogramTester histograms;
  NavigateToPageWithButton();

  std::unique_ptr<ToolRequest> request = MakeRequest(/*locations=*/{});
  ActResultFuture result;
  actor_task().Act(ToRequestList(request), result.GetCallback());
  ExpectOkResult(result);

  histograms.ExpectTotalCount(kGetPointerCaptureLatencyHistogram, 1);
  histograms.ExpectTotalCount(kGetPointerImageBytesHistogram, 0);
}

// Like the actor's other tools, this one only runs on pages that the actor
// may act on.
IN_PROC_BROWSER_TEST_F(ActorGetPointerToolBrowserTest, DisallowedScheme) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GURL("chrome://version")));

  std::unique_ptr<ToolRequest> request = MakeRequest();
  ActResultFuture result;
  actor_task().Act(ToRequestList(request), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kActionsBlockedForScheme);
}

IN_PROC_BROWSER_TEST_F(ActorGetPointerToolBrowserTest,
                       PageChangedBeforeToolCreation) {
  NavigateToPageWithButton();
  std::unique_ptr<ToolRequest> request = MakeRequest();
  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GetUrl("/actor/blank.html")));

  ActResultFuture result;
  actor_task().Act(ToRequestList(request), result.GetCallback());
  ExpectErrorResult(result,
                    mojom::ActionResultCode::kScreenshotCapturePageChanged);
}

IN_PROC_BROWSER_TEST_F(ActorGetPointerToolBrowserTest,
                       PageChangedDuringCapture) {
  NavigateToPageWithButton();
  base::test::TestFuture<mojom::ActionResultPtr> add_tab_result;
  actor_task().AddTab(active_tab()->GetHandle(), /*stop_task_on_detach=*/true,
                      add_tab_result.GetCallback());
  ASSERT_TRUE(IsOk(*add_tab_result.Get()));

  // A navigation that is ready to commit when the tool is invoked.
  const GURL url = GetUrl("/actor/blank.html");
  content::TestNavigationManager nav_manager(web_contents(), url);
  web_contents()->GetController().LoadURLWithParams(
      content::NavigationController::LoadURLParams(url));
  ASSERT_TRUE(nav_manager.WaitForResponse());

  std::unique_ptr<ToolRequest> request = MakeRequest();
  ActResultFuture result;
  actor_task().Act(ToRequestList(request), result.GetCallback());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return execution_engine().state() == ExecutionEngine::State::kToolInvoke;
  }));
  nav_manager.ResumeNavigation();
  ASSERT_TRUE(nav_manager.WaitForNavigationFinished());

  ExpectErrorResult(result,
                    mojom::ActionResultCode::kScreenshotCapturePageChanged);
}

IN_PROC_BROWSER_TEST_F(ActorGetPointerToolBrowserTest, CaptureTimesOut) {
  base::HistogramTester histograms;
  NavigateToPageWithButton();

  // No time at all: the capture cannot finish before the timer fires.
  std::unique_ptr<ToolRequest> request =
      MakeRequest(/*locations=*/{}, /*capture_timeout=*/base::TimeDelta());
  ActResultFuture result;
  actor_task().Act(ToRequestList(request), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kToolTimeout);

  histograms.ExpectTotalCount(kGetPointerCaptureLatencyHistogram, 0);
}

class ActorGetPointerToolDisabledBrowserTest
    : public ActorGetPointerToolBrowserTest {
 public:
  ActorGetPointerToolDisabledBrowserTest()
      : ActorGetPointerToolBrowserTest(/*enable_tool=*/false) {}
};

// The tool does not run while its feature is off.
IN_PROC_BROWSER_TEST_F(ActorGetPointerToolDisabledBrowserTest, NotImplemented) {
  base::HistogramTester histograms;
  NavigateToPageWithButton();

  std::unique_ptr<ToolRequest> request = MakeRequest();
  ActResultFuture result;
  actor_task().Act(ToRequestList(request), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kNotImplemented);

  histograms.ExpectTotalCount(kGetPointerCaptureLatencyHistogram, 0);
}

}  // namespace
}  // namespace actor
