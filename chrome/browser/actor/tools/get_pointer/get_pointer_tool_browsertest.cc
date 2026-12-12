// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/get_pointer/get_pointer_tool.h"

#include <stdint.h>

#include <array>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/test_timeouts.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/execution_engine.h"
#include "chrome/browser/actor/tool_result_data.h"
#include "chrome/browser/actor/tools/get_pointer/get_pointer_tool_request.h"
#include "chrome/browser/actor/tools/get_pointer/get_pointer_tool_result.h"
#include "chrome/browser/actor/tools/get_pointer/pointer_snapshot.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/common/actor/action_result.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_widget_host_view.h"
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

  // Shows a page with a paragraph, an image in a block of its own and another
  // paragraph, and waits for the image to load. The image is drawn here, so
  // that the test needs no image file.
  void NavigateToPageWithImageBetweenParagraphs() {
    static constexpr char kHtml[] = R"html(
        <p id="before">Before</p>
        <div><img id="image" alt="Green box" width="120" height="80"></div>
        <p id="after">After</p>
    )html";
    static constexpr char kScript[] = R"js(
        document.body.innerHTML = $1;
        const canvas = document.createElement('canvas');
        canvas.width = 120;
        canvas.height = 80;
        const context = canvas.getContext('2d');
        context.fillStyle = 'green';
        context.fillRect(0, 0, canvas.width, canvas.height);
        const image = document.getElementById('image');
        image.src = canvas.toDataURL();
        image.decode();
    )js";
    ASSERT_TRUE(
        content::NavigateToURL(web_contents(), GetUrl("/actor/blank.html")));
    ASSERT_TRUE(
        content::ExecJs(web_contents(), content::JsReplace(kScript, kHtml)));
  }

  // Returns a request for the active tab. By default the user has pressed on
  // one place in it.
  std::unique_ptr<ToolRequest> MakeRequest(
      std::vector<PointerLocation> locations = {{.point = gfx::PointF(30, 18),
                                                 .is_press = true}},
      base::TimeDelta capture_timeout = TestTimeouts::action_timeout(),
      PointerSnapshotSource snapshot_source = {}) {
    return std::make_unique<GetPointerToolRequest>(
        ActorSurfaceHandle::From(active_tab()->GetHandle()),
        std::move(locations), capture_timeout, std::move(snapshot_source));
  }

  // Returns a source that answers at once, with `snapshots`.
  static PointerSnapshotSource SourceOf(
      std::vector<PointerSnapshot> snapshots) {
    return base::BindRepeating(
        [](const std::vector<PointerSnapshot>& snapshots,
           PointerSnapshotsCallback callback) {
          std::move(callback).Run(snapshots);
        },
        std::move(snapshots));
  }

  // Runs the tool for `request`, expects it to succeed and returns its answer,
  // which `result` owns. Null if the tool failed.
  const GetPointerToolResult* ActAndGetResult(
      std::unique_ptr<ToolRequest> request,
      ActResultFuture& result) {
    actor_task().Act(ToRequestList(request), result.GetCallback());
    ExpectOkResult(result);
    const ToolResultData* data = result.Get().size() == 1u
                                     ? result.Get()[0].tool_result.data()
                                     : nullptr;
    return data ? data->As<GetPointerToolResult>() : nullptr;
  }

  std::optional<PointerSnapshot> CaptureSnapshot(std::string word,
                                                 const gfx::PointF& point) {
    PointerSnapshotCapturer capturer(TestTimeouts::action_timeout());
    base::test::TestFuture<std::optional<PointerSnapshot>> future;
    capturer.Capture(web_contents(), {.word = std::move(word), .point = point},
                     future.GetCallback());
    return future.Take();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// The tool answers with an image and a description of the place that the
// request says the user pointed at.
IN_PROC_BROWSER_TEST_F(ActorGetPointerToolBrowserTest, GetPointer) {
  base::HistogramTester histograms;
  NavigateToPageWithButton();

  ActResultFuture result;
  const GetPointerToolResult* pointer = ActAndGetResult(MakeRequest(), result);
  ASSERT_TRUE(pointer);
  EXPECT_FALSE(result.Get()[0]
                   .tool_result.deprecated_action_result()
                   ->requires_page_stabilization);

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

// A request without locations, on a page where nothing is selected, is
// answered without an image.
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

// A user who has dragged over an image, from the end of the text before it to
// the start of the text after it, has selected the image and no text.
IN_PROC_BROWSER_TEST_F(ActorGetPointerToolBrowserTest, SelectedImage) {
  NavigateToPageWithImageBetweenParagraphs();
  ASSERT_TRUE(content::ExecJs(web_contents(), R"js(
      const before = document.getElementById('before').firstChild;
      const after = document.getElementById('after').firstChild;
      getSelection().setBaseAndExtent(before, before.length, after, 0);
  )js"));

  ActResultFuture result;
  const GetPointerToolResult* pointer =
      ActAndGetResult(MakeRequest(/*locations=*/{}), result);
  ASSERT_TRUE(pointer);
  const base::DictValue& dict = pointer->dict;
  EXPECT_EQ(dict.FindStr("status"), "ok");
  EXPECT_FALSE(dict.contains("points"));
  EXPECT_FALSE(dict.FindStrByDottedPath("selection.text"));
  const base::ListValue* nodes = dict.FindListByDottedPath("selection.nodes");
  ASSERT_TRUE(nodes);
  ASSERT_EQ(nodes->size(), 1u);
  const base::DictValue& node = nodes->front().GetDict();
  EXPECT_EQ(node.FindStr("type"), "image");
  EXPECT_EQ(node.FindStr("text"), "Green box");
  EXPECT_TRUE(dict.FindDictByDottedPath("selection.bounds"));
  EXPECT_FALSE(gfx::JPEGCodec::Decode(pointer->image_data).isNull());
}

// A selection of text and an image is reported as its text only. The image is
// within the selection's bounds, and so in the picture.
IN_PROC_BROWSER_TEST_F(ActorGetPointerToolBrowserTest,
                       SelectedTextAroundAnImage) {
  NavigateToPageWithImageBetweenParagraphs();
  ASSERT_TRUE(content::ExecJs(web_contents(), R"js(
      const before = document.getElementById('before').firstChild;
      const after = document.getElementById('after').firstChild;
      getSelection().setBaseAndExtent(before, 0, after, after.length);
  )js"));

  ActResultFuture result;
  const GetPointerToolResult* pointer =
      ActAndGetResult(MakeRequest(/*locations=*/{}), result);
  ASSERT_TRUE(pointer);
  const base::DictValue& dict = pointer->dict;
  const std::optional<std::string_view> text =
      dict.FindStrByDottedPath("selection.text");
  ASSERT_TRUE(text);
  EXPECT_TRUE(text->starts_with("Before"));
  EXPECT_TRUE(text->ends_with("After"));
  EXPECT_FALSE(dict.FindListByDottedPath("selection.nodes"));
  // From the first paragraph to the second, so taller than the image between
  // them. How tall the image is in the viewport's DIPs depends on how the page
  // is scaled.
  const double image_height =
      content::EvalJs(
          web_contents(),
          content::JsReplace(
              "document.getElementById('image').getBoundingClientRect().height"
              " * window.devicePixelRatio * visualViewport.scale / $1",
              web_contents()
                  ->GetRenderWidgetHostView()
                  ->GetDeviceScaleFactor()))
          .ExtractDouble();
  EXPECT_GT(image_height, 0);
  EXPECT_GT(dict.FindIntByDottedPath("selection.bounds.height").value_or(0),
            image_height);
  EXPECT_FALSE(pointer->image_data.empty());
}

// A link in running text is the element at a point on it, on whichever line
// of its paragraph the link is.
IN_PROC_BROWSER_TEST_F(ActorGetPointerToolBrowserTest, LinkInRunningText) {
  static constexpr char kHtml[] = R"html(
      <p style="width: 300px">
        Like that of the related <a id="apple" href="#apple">apple</a>, the
        pear fruit is a <a id="pome" href="#pome">pome</a>, which in most wild
        species is small, but in some cultivated forms is long and
        <a id="broad" href="#broad">broad</a>.
      </p>
  )html";
  // In the order pointed at. The last is on the paragraph's last line.
  static constexpr auto kLinks =
      std::to_array<std::string_view>({"apple", "pome", "broad"});
  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GetUrl("/actor/blank.html")));
  ASSERT_TRUE(content::ExecJs(
      web_contents(),
      content::JsReplace("document.body.innerHTML = $1", kHtml)));

  // A request has the latest place first.
  std::vector<PointerLocation> locations;
  for (std::string_view id : std::views::reverse(kLinks)) {
    locations.push_back({.point = content::GetCenterCoordinatesOfElementWithId(
                             web_contents(), id),
                         .is_press = true});
  }
  ActResultFuture result;
  const GetPointerToolResult* pointer =
      ActAndGetResult(MakeRequest(std::move(locations)), result);
  ASSERT_TRUE(pointer);
  const base::ListValue* points = pointer->dict.FindList("points");
  ASSERT_TRUE(points);
  ASSERT_EQ(points->size(), 3u);
  // The answer is in the order pointed at.
  const base::DictValue& apple = (*points)[0].GetDict();
  EXPECT_EQ(apple.FindStrByDottedPath("node.type"), "anchor");
  EXPECT_EQ(apple.FindStrByDottedPath("node.text"), "apple");
  const base::DictValue& pome = (*points)[1].GetDict();
  EXPECT_EQ(pome.FindStrByDottedPath("node.type"), "anchor");
  EXPECT_EQ(pome.FindStrByDottedPath("node.text"), "pome");
  const base::DictValue& broad = (*points)[2].GetDict();
  EXPECT_EQ(broad.FindStrByDottedPath("node.type"), "anchor");
  EXPECT_EQ(broad.FindStrByDottedPath("node.text"), "broad");
  // Each link has a node id of its own.
  const std::optional<int> apple_id =
      apple.FindIntByDottedPath("node.dom_node_id");
  const std::optional<int> pome_id =
      pome.FindIntByDottedPath("node.dom_node_id");
  const std::optional<int> broad_id =
      broad.FindIntByDottedPath("node.dom_node_id");
  EXPECT_TRUE(apple_id && pome_id && broad_id);
  EXPECT_NE(apple_id, pome_id);
  EXPECT_NE(apple_id, broad_id);
  EXPECT_NE(pome_id, broad_id);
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
  actor_task().AddActorSurface(
      ActorSurfaceHandle::From(active_tab()->GetHandle()),
      /*stop_task_on_detach=*/true, add_tab_result.GetCallback());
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

// Concurrent Capture() requests on the same page share one in-flight capture,
// Cancel() drops pending callbacks, and a null WebContents returns nullopt.
IN_PROC_BROWSER_TEST_F(ActorGetPointerToolBrowserTest,
                       PointerSnapshotCapturerSharesInFlightCaptureAndCancel) {
  NavigateToPageWithButton();

  PointerSnapshotCapturer capturer(TestTimeouts::action_timeout());
  base::test::TestFuture<std::optional<PointerSnapshot>> null_future;
  capturer.Capture(/*web_contents=*/nullptr,
                   {.word = "this", .point = gfx::PointF(10, 10)},
                   null_future.GetCallback());
  EXPECT_FALSE(null_future.Get().has_value());
  EXPECT_EQ(capturer.capture_count_for_testing(), 0u);

  base::test::TestFuture<std::optional<PointerSnapshot>> first;
  base::test::TestFuture<std::optional<PointerSnapshot>> second;
  capturer.Capture(web_contents(),
                   {.word = "this", .point = gfx::PointF(20, 18)},
                   first.GetCallback());
  capturer.Capture(web_contents(),
                   {.word = "that", .point = gfx::PointF(40, 28)},
                   second.GetCallback());

  std::optional<PointerSnapshot> first_snapshot = first.Take();
  std::optional<PointerSnapshot> second_snapshot = second.Take();
  EXPECT_EQ(capturer.capture_count_for_testing(), 1u);
  ASSERT_TRUE(first_snapshot.has_value());
  ASSERT_TRUE(second_snapshot.has_value());
  EXPECT_EQ(first_snapshot->word, "this");
  EXPECT_EQ(second_snapshot->word, "that");
  EXPECT_EQ(first_snapshot->page.get(), &web_contents()->GetPrimaryPage());
  EXPECT_EQ(second_snapshot->page.get(), &web_contents()->GetPrimaryPage());
  EXPECT_FALSE(first_snapshot->crop_jpeg.empty());
  EXPECT_FALSE(second_snapshot->crop_jpeg.empty());

  bool cancelled_called = false;
  capturer.Capture(
      web_contents(), {.word = "here", .point = gfx::PointF(20, 18)},
      base::BindOnce(
          [](bool* called, std::optional<PointerSnapshot>) { *called = true; },
          &cancelled_called));
  capturer.Cancel();

  // Waiting for a follow-up capture proves Cancel() dropped the earlier
  // request instead of letting it ride along.
  base::test::TestFuture<std::optional<PointerSnapshot>> after_cancel;
  capturer.Capture(web_contents(),
                   {.word = "there", .point = gfx::PointF(20, 18)},
                   after_cancel.GetCallback());
  std::optional<PointerSnapshot> after_snapshot = after_cancel.Take();
  ASSERT_TRUE(after_snapshot.has_value());
  EXPECT_EQ(after_snapshot->word, "there");
  EXPECT_FALSE(cancelled_called);
  EXPECT_EQ(capturer.capture_count_for_testing(), 3u);
}

IN_PROC_BROWSER_TEST_F(ActorGetPointerToolBrowserTest,
                       PointerSnapshotCapturerNavigationDuringCapture) {
  NavigateToPageWithButton();

  const GURL url = GetUrl("/actor/blank.html");
  content::TestNavigationManager nav_manager(web_contents(), url);
  web_contents()->GetController().LoadURLWithParams(
      content::NavigationController::LoadURLParams(url));
  ASSERT_TRUE(nav_manager.WaitForResponse());

  PointerSnapshotCapturer capturer(TestTimeouts::action_timeout());
  base::test::TestFuture<std::optional<PointerSnapshot>> future;
  capturer.Capture(web_contents(),
                   {.word = "this", .point = gfx::PointF(20, 18)},
                   future.GetCallback());

  nav_manager.ResumeNavigation();
  ASSERT_TRUE(nav_manager.WaitForNavigationFinished());

  EXPECT_FALSE(future.Take().has_value());
}

IN_PROC_BROWSER_TEST_F(ActorGetPointerToolBrowserTest,
                       PointerSnapshotCapturerDropsStaleRequestsOnOtherPage) {
  NavigateToPageWithButton();
  content::WebContents* first_contents = web_contents();

  OpenForegroundTab(GetUrl("/actor/blank.html"));
  content::WebContents* second_contents = web_contents();
  ASSERT_NE(first_contents, second_contents);
  content::WaitForCopyableViewInWebContents(second_contents);

  PointerSnapshotCapturer capturer(TestTimeouts::action_timeout());
  base::test::TestFuture<std::optional<PointerSnapshot>> stale_future;
  capturer.Capture(first_contents,
                   {.word = "old", .point = gfx::PointF(20, 18)},
                   stale_future.GetCallback());

  // Starting a capture on a different page while the first is in flight drops
  // the stale request synchronously and captures the new page.
  base::test::TestFuture<std::optional<PointerSnapshot>> fresh_future;
  capturer.Capture(second_contents,
                   {.word = "new", .point = gfx::PointF(20, 18)},
                   fresh_future.GetCallback());
  EXPECT_TRUE(stale_future.IsReady());
  EXPECT_FALSE(stale_future.Take().has_value());

  std::optional<PointerSnapshot> fresh_snapshot = fresh_future.Take();
  ASSERT_TRUE(fresh_snapshot.has_value());
  EXPECT_EQ(fresh_snapshot->word, "new");
  EXPECT_EQ(fresh_snapshot->page.get(), &second_contents->GetPrimaryPage());
}

// When the snapshot source has snapshots, the tool answers directly from them
// without capturing the page.
IN_PROC_BROWSER_TEST_F(ActorGetPointerToolBrowserTest,
                       AnswersFromSnapshotWithoutCapturing) {
  NavigateToPageWithButton();

  std::optional<PointerSnapshot> snapshot =
      CaptureSnapshot("this", gfx::PointF(30, 18));
  ASSERT_TRUE(snapshot.has_value());
  const std::vector<uint8_t> expected_jpeg = snapshot->crop_jpeg;

  base::HistogramTester histograms;
  std::vector<PointerSnapshot> snapshots;
  snapshots.push_back(std::move(*snapshot));
  ActResultFuture result;
  const GetPointerToolResult* pointer = ActAndGetResult(
      MakeRequest(/*locations=*/{}, TestTimeouts::action_timeout(),
                  SourceOf(std::move(snapshots))),
      result);
  ASSERT_TRUE(pointer);
  EXPECT_EQ(pointer->dict.FindStr("status"), "ok");
  EXPECT_TRUE(pointer->dict.FindDict("crop_region"));
  const base::ListValue* points = pointer->dict.FindList("points");
  ASSERT_TRUE(points);
  ASSERT_EQ(points->size(), 1u);
  const base::DictValue& point = points->front().GetDict();
  EXPECT_EQ(point.FindStr("word"), "this");
  EXPECT_EQ(point.FindStr("kind"), "word");
  const base::DictValue* node = point.FindDict("node");
  ASSERT_TRUE(node);
  EXPECT_TRUE(node->contains("dom_node_id"));
  EXPECT_TRUE(node->contains("document_id"));
  EXPECT_EQ(pointer->image_data, expected_jpeg);

  histograms.ExpectTotalCount(kGetPointerCaptureLatencyHistogram, 0);
  histograms.ExpectUniqueSample(kGetPointerImageBytesHistogram,
                                expected_jpeg.size(), 1);
}

// The tool waits for a source that answers later, e.g. once a capture that is
// under way has finished.
IN_PROC_BROWSER_TEST_F(ActorGetPointerToolBrowserTest, WaitsForSnapshotSource) {
  NavigateToPageWithButton();

  std::optional<PointerSnapshot> snapshot =
      CaptureSnapshot("this", gfx::PointF(30, 18));
  ASSERT_TRUE(snapshot.has_value());

  base::HistogramTester histograms;
  PointerSnapshotsCallback answer;
  std::unique_ptr<ToolRequest> request = MakeRequest(
      /*locations=*/{{.point = gfx::PointF(30, 18), .is_press = true}},
      TestTimeouts::action_timeout(),
      base::BindLambdaForTesting([&](PointerSnapshotsCallback callback) {
        answer = std::move(callback);
      }));
  ActResultFuture result;
  actor_task().Act(ToRequestList(request), result.GetCallback());
  ASSERT_TRUE(base::test::RunUntil([&]() { return !answer.is_null(); }));
  EXPECT_FALSE(result.IsReady());

  std::vector<PointerSnapshot> snapshots;
  snapshots.push_back(std::move(*snapshot));
  std::move(answer).Run(std::move(snapshots));
  ExpectOkResult(result);
  ASSERT_EQ(result.Get().size(), 1u);
  const GetPointerToolResult* pointer =
      result.Get()[0].tool_result.data()->As<GetPointerToolResult>();
  ASSERT_TRUE(pointer);
  const base::ListValue* points = pointer->dict.FindList("points");
  ASSERT_TRUE(points);
  ASSERT_EQ(points->size(), 1u);
  EXPECT_EQ(points->front().GetDict().FindStr("kind"), "word");
  histograms.ExpectTotalCount(kGetPointerCaptureLatencyHistogram, 0);
}

// With a source that has no snapshots, the tool captures the page and answers
// from where the request says the user pointed.
IN_PROC_BROWSER_TEST_F(ActorGetPointerToolBrowserTest,
                       CapturesPageWhenSourceHasNoSnapshots) {
  base::HistogramTester histograms;
  NavigateToPageWithButton();

  ActResultFuture result;
  const GetPointerToolResult* pointer = ActAndGetResult(
      MakeRequest(
          /*locations=*/{{.point = gfx::PointF(30, 18), .is_press = true}},
          TestTimeouts::action_timeout(), SourceOf(/*snapshots=*/{})),
      result);
  ASSERT_TRUE(pointer);
  const base::ListValue* points = pointer->dict.FindList("points");
  ASSERT_TRUE(points);
  ASSERT_EQ(points->size(), 1u);
  EXPECT_EQ(points->front().GetDict().FindStr("kind"), "press");
  histograms.ExpectTotalCount(kGetPointerCaptureLatencyHistogram, 1);
}

// Without snapshots or locations, the tool still captures the page, to see
// whether the user has selected something. If not, the user is not pointing.
IN_PROC_BROWSER_TEST_F(ActorGetPointerToolBrowserTest,
                       NoActivePointerWhenSourceHasNoSnapshots) {
  base::HistogramTester histograms;
  NavigateToPageWithButton();

  ActResultFuture result;
  const GetPointerToolResult* pointer = ActAndGetResult(
      MakeRequest(/*locations=*/{}, TestTimeouts::action_timeout(),
                  SourceOf(/*snapshots=*/{})),
      result);
  ASSERT_TRUE(pointer);
  EXPECT_EQ(pointer->dict.FindStr("status"), "no_active_pointer");
  EXPECT_TRUE(pointer->image_data.empty());
  histograms.ExpectTotalCount(kGetPointerCaptureLatencyHistogram, 1);
}

// Without snapshots or locations, the tool answers with what the user has
// selected.
IN_PROC_BROWSER_TEST_F(ActorGetPointerToolBrowserTest,
                       SelectionWhenSourceHasNoSnapshots) {
  NavigateToPageWithImageBetweenParagraphs();
  ASSERT_TRUE(content::ExecJs(
      web_contents(),
      "getSelection().selectAllChildren(document.getElementById('before'));"));

  ActResultFuture result;
  const GetPointerToolResult* pointer = ActAndGetResult(
      MakeRequest(/*locations=*/{}, TestTimeouts::action_timeout(),
                  SourceOf(/*snapshots=*/{})),
      result);
  ASSERT_TRUE(pointer);
  EXPECT_EQ(pointer->dict.FindStr("status"), "ok");
  EXPECT_EQ(pointer->dict.FindStrByDottedPath("selection.text"), "Before");
  EXPECT_FALSE(gfx::JPEGCodec::Decode(pointer->image_data).isNull());
}

// A source can tell the tool to give up. The tool then fails without capturing
// the page.
IN_PROC_BROWSER_TEST_F(ActorGetPointerToolBrowserTest,
                       GivesUpWhenSourceSaysSo) {
  base::HistogramTester histograms;
  NavigateToPageWithButton();

  std::unique_ptr<ToolRequest> request = MakeRequest(
      /*locations=*/{{.point = gfx::PointF(30, 18), .is_press = true}},
      TestTimeouts::action_timeout(),
      base::BindRepeating([](PointerSnapshotsCallback callback) {
        std::move(callback).Run(std::nullopt);
      }));
  ActResultFuture result;
  actor_task().Act(ToRequestList(request), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kActionsCancelled);
  histograms.ExpectTotalCount(kGetPointerCaptureLatencyHistogram, 0);
}

// The tool gives up on a source that does not answer, and fails rather than
// capture the page.
IN_PROC_BROWSER_TEST_F(ActorGetPointerToolBrowserTest,
                       SourceThatDoesNotAnswerTimesOut) {
  base::HistogramTester histograms;
  NavigateToPageWithButton();

  PointerSnapshotsCallback answer;
  std::unique_ptr<ToolRequest> request = MakeRequest(
      /*locations=*/{{.point = gfx::PointF(30, 18), .is_press = true}},
      /*capture_timeout=*/base::TimeDelta(),
      base::BindLambdaForTesting([&](PointerSnapshotsCallback callback) {
        answer = std::move(callback);
      }));
  ActResultFuture result;
  actor_task().Act(ToRequestList(request), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kToolTimeout);
  EXPECT_FALSE(answer.is_null());
  histograms.ExpectTotalCount(kGetPointerCaptureLatencyHistogram, 0);
}

// The tool answers about the page that the tab showed when the request was
// made. If the tab goes to another page while the tool waits for its source,
// the tool fails, whatever the source then answers.
IN_PROC_BROWSER_TEST_F(ActorGetPointerToolBrowserTest,
                       FailsIfPageChangesWhileWaitingForSource) {
  base::HistogramTester histograms;
  NavigateToPageWithButton();

  PointerSnapshotsCallback answer;
  std::unique_ptr<ToolRequest> request = MakeRequest(
      /*locations=*/{{.point = gfx::PointF(30, 18), .is_press = true}},
      TestTimeouts::action_timeout(),
      base::BindLambdaForTesting([&](PointerSnapshotsCallback callback) {
        answer = std::move(callback);
      }));
  ActResultFuture result;
  actor_task().Act(ToRequestList(request), result.GetCallback());
  ASSERT_TRUE(base::test::RunUntil([&]() { return !answer.is_null(); }));

  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GetUrl("/actor/blank.html")));
  std::move(answer).Run(std::vector<PointerSnapshot>());
  ExpectErrorResult(result,
                    mojom::ActionResultCode::kScreenshotCapturePageChanged);
  histograms.ExpectTotalCount(kGetPointerCaptureLatencyHistogram, 0);
}

// The tool fails if the page navigated before it ran, whatever its source
// has.
IN_PROC_BROWSER_TEST_F(ActorGetPointerToolBrowserTest,
                       SnapshotFailsIfPageChanged) {
  NavigateToPageWithButton();

  std::optional<PointerSnapshot> snapshot =
      CaptureSnapshot("this", gfx::PointF(30, 18));
  ASSERT_TRUE(snapshot.has_value());

  std::vector<PointerSnapshot> snapshots;
  snapshots.push_back(std::move(*snapshot));
  std::unique_ptr<ToolRequest> request = MakeRequest(
      /*locations=*/{}, TestTimeouts::action_timeout(),
      SourceOf(std::move(snapshots)));
  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GetUrl("/actor/blank.html")));

  ActResultFuture result;
  actor_task().Act(ToRequestList(request), result.GetCallback());
  ExpectErrorResult(result,
                    mojom::ActionResultCode::kScreenshotCapturePageChanged);
}

// A snapshot captured on page A is rejected even if the request is created
// after navigating to page B: the tool checks the snapshots that its source
// gives it.
IN_PROC_BROWSER_TEST_F(ActorGetPointerToolBrowserTest,
                       SnapshotFromEarlierPageRejectedAfterNavigation) {
  NavigateToPageWithButton();

  std::optional<PointerSnapshot> snapshot =
      CaptureSnapshot("this", gfx::PointF(30, 18));
  ASSERT_TRUE(snapshot.has_value());

  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GetUrl("/actor/blank.html")));

  std::vector<PointerSnapshot> snapshots;
  snapshots.push_back(std::move(*snapshot));
  std::unique_ptr<ToolRequest> request = MakeRequest(
      /*locations=*/{}, TestTimeouts::action_timeout(),
      SourceOf(std::move(snapshots)));
  ActResultFuture result;
  actor_task().Act(ToRequestList(request), result.GetCallback());
  ExpectErrorResult(result,
                    mojom::ActionResultCode::kScreenshotCapturePageChanged);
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
