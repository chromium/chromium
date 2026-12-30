// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <optional>

#include "base/strings/strcat.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/tools/drag_and_release_tool_request.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/chrome_features.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/hit_test_region_observer.h"
#include "ui/events/platform/platform_event_source.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/vector2d.h"

#if BUILDFLAG(IS_LINUX)
#include "chrome/test/base/ui_test_utils.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "chromeos/constants/chromeos_features.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

using base::test::TestFuture;
using content::EvalJs;
using content::ExecJs;

namespace actor {

namespace {

int GetRangeValue(content::RenderFrameHost& rfh, std::string_view query) {
  return content::EvalJs(
             &rfh, content::JsReplace(
                       "parseInt(document.querySelector($1).value)", query))
      .ExtractInt();
}

class ActorDragAndReleaseToolBrowserTest : public ActorToolsTest {
 public:
  ActorDragAndReleaseToolBrowserTest() {
#if BUILDFLAG(IS_CHROMEOS)
    // TODO(crbug.com/465305046): Investigate how the rounded windows feature
    // affects the hit test.
    scoped_feature_list_.InitAndDisableFeature(
        chromeos::features::kFeatureManagementRoundedWindows);
#endif  // BUILDFLAG(IS_CHROMEOS)
  }
  ~ActorDragAndReleaseToolBrowserTest() override = default;

  void SetUp() override {
    // Prevent native and Aura-synthesized OS mouse events from interfering with
    // page mouse event logs (e.g., if the idle OS cursor rests over
    // #dragLogger). Actor tools inject input directly into Blink.
    old_ignore_native_platform_events_ =
        ::ui::PlatformEventSource::ShouldIgnoreNativePlatformEvents();
    ::ui::PlatformEventSource::SetIgnoreNativePlatformEvents(true);
    ActorToolsTest::SetUp();
  }

  void TearDown() override {
    ActorToolsTest::TearDown();
    ::ui::PlatformEventSource::SetIgnoreNativePlatformEvents(
        old_ignore_native_platform_events_);
  }

  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

 private:
  bool old_ignore_native_platform_events_ = false;
#if BUILDFLAG(IS_CHROMEOS)
  base::test::ScopedFeatureList scoped_feature_list_;
#endif  // BUILDFLAG(IS_CHROMEOS)
};

class ActorDragAndReleaseToolToctouBrowserTest
    : public ActorDragAndReleaseToolBrowserTest {
 public:
  ActorDragAndReleaseToolToctouBrowserTest() {
    feature_list_.InitAndEnableFeature(features::kGlicActorToctouValidation);
  }
  ~ActorDragAndReleaseToolToctouBrowserTest() override = default;

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Test the drag and release tool by moving the thumb on a range slider control.
IN_PROC_BROWSER_TEST_F(ActorDragAndReleaseToolBrowserTest,
                       DragAndReleaseTool_Range) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/drag.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  gfx::RectF range_rect = GetBoundingClientRect(*main_frame(), "#range");

  ASSERT_EQ(0, GetRangeValue(*main_frame(), "#range"));

  // Padding to roughly hit the center of the range drag thumb.
  const int thumb_padding = range_rect.height() / 2;

  gfx::Point start(range_rect.x() + thumb_padding,
                   range_rect.y() + thumb_padding);
  gfx::Point end = gfx::ToFlooredPoint(range_rect.CenterPoint());

  std::unique_ptr<ToolRequest> action =
      MakeDragAndReleaseRequest(*active_tab(), start, end);

  ActResultFuture result_success;
  actor_task().Act(ToRequestList(action), result_success.GetCallback());
  ExpectOkResult(result_success);

  EXPECT_EQ(50, GetRangeValue(*main_frame(), "#range"));
}

// Ensure the drag tool sends the expected mouse down, move and up events.
IN_PROC_BROWSER_TEST_F(ActorDragAndReleaseToolBrowserTest,
                       DragAndReleaseTool_Events) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/drag.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  // The dragLogger starts in the bottom right of the viewport. Scroll it to the
  // top left to ensure client coordinates are being used (i.e. drag coordinates
  // should not be affected by scroll and should match the mousemove client
  // coordinates reported by the page).
  ASSERT_TRUE(ExecJs(web_contents(), "window.scrollTo(450, 250)"));

  // Log starts off empty.
  ASSERT_EQ("", EvalJs(web_contents(), "event_log.join(',')"));

  gfx::RectF target_rect = GetBoundingClientRect(*main_frame(), "#dragLogger");

  // Arbitrary pad to hit a few pixels inside the logger element.
  const int kPadding = 10;
  gfx::Vector2d delta(100, 150);
  gfx::Point start(target_rect.x() + kPadding, target_rect.y() + kPadding);
  gfx::Point end = start + delta;

  std::unique_ptr<ToolRequest> action =
      MakeDragAndReleaseRequest(*active_tab(), start, end);

  ActResultFuture result_success;
  actor_task().Act(ToRequestList(action), result_success.GetCallback());
  ExpectOkResult(result_success);

  EXPECT_THAT(
      EvalJs(web_contents(), "event_log.join(',')").ExtractString(),
      testing::AllOf(
          testing::StartsWith(
              base::StrCat({"mousemove[", start.ToString(), "],", "mousedown[",
                            start.ToString(), "],"})),
          testing::EndsWith(base::StrCat({"mousemove[", end.ToString(), "],",
                                          "mouseup[", end.ToString(), "]"}))));
}

// Ensure the drag tool sends the expected pointer down, move and up events and
// responds appropriately to setPointerCapture
IN_PROC_BROWSER_TEST_F(ActorDragAndReleaseToolBrowserTest,
                       DragAndReleaseTool_PointerEvents) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/drag.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  // Log starts off empty.
  ASSERT_EQ("", EvalJs(web_contents(), "pointer_log.join(',')"));

  gfx::RectF target_rect =
      GetBoundingClientRect(*main_frame(), "#pointerLogger");

  // Arbitrary pad to hit a few pixels inside the logger element.
  const int kPadding = 10;
  gfx::Vector2d delta(100, 150);
  gfx::Point start(target_rect.x() + kPadding, target_rect.y() + kPadding);
  gfx::Point end = start + delta;

  std::unique_ptr<ToolRequest> action =
      MakeDragAndReleaseRequest(*active_tab(), start, end);

  ActResultFuture result_success;
  actor_task().Act(ToRequestList(action), result_success.GetCallback());
  ExpectOkResult(result_success);

  EXPECT_THAT(EvalJs(web_contents(), "pointer_log.join(',')").ExtractString(),
              testing::AllOf(testing::StartsWith(base::StrCat({
                                 "pointermove[",
                                 start.ToString(),
                                 "]: 0,",
                                 "pointerdown[",
                                 start.ToString(),
                                 "]: 1,",
                                 "gotpointercapture[",
                             })),
                             testing::EndsWith(base::StrCat(
                                 {"pointermove[", end.ToString(), "]: 1,",
                                  "pointerup[", end.ToString(), "]: 0"}))));
}

// Ensure coordinates outside of the viewport are rejected.
IN_PROC_BROWSER_TEST_F(ActorDragAndReleaseToolBrowserTest,
                       DragAndReleaseTool_Offscreen) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/drag.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  // Try to drag the range - it should fail since the range is offscreen (and so
  // the range_rect has bounds outside the viewport).
  {
    gfx::RectF range_rect =
        GetBoundingClientRect(*main_frame(), "#offscreenRange");

    // Padding to roughly hit the center of the range drag thumb.
    const int thumb_padding = range_rect.height() / 2;
    gfx::Point start(range_rect.x() + thumb_padding,
                     range_rect.y() + thumb_padding);
    gfx::Point end = gfx::ToFlooredPoint(range_rect.CenterPoint());

    std::unique_ptr<ToolRequest> action =
        MakeDragAndReleaseRequest(*active_tab(), start, end);
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectErrorResult(result, mojom::ActionResultCode::kCoordinatesOutOfBounds);
  }

  // Scroll the range into the viewport.
  ASSERT_TRUE(
      ExecJs(web_contents(),
             "document.getElementById('offscreenRange').scrollIntoView()"));

  // Try to drag the range - now that it's been scrolled into the viewport this
  // should succeed.
  {
    // Recompute the client rect since it depends on scroll offset.
    gfx::RectF range_rect =
        GetBoundingClientRect(*main_frame(), "#offscreenRange");
    const int thumb_padding = range_rect.height() / 2;
    gfx::Point start(range_rect.x() + thumb_padding,
                     range_rect.y() + thumb_padding);
    gfx::Point end = gfx::ToFlooredPoint(range_rect.CenterPoint());

    std::unique_ptr<ToolRequest> action =
        MakeDragAndReleaseRequest(*active_tab(), start, end);
    ActResultFuture result_success;
    actor_task().Act(ToRequestList(action), result_success.GetCallback());
    ExpectOkResult(result_success);
  }

  EXPECT_EQ(50, GetRangeValue(*main_frame(), "#offscreenRange"));
}

IN_PROC_BROWSER_TEST_F(ActorDragAndReleaseToolBrowserTest,
                       DragAndReleaseTool_CrossOriginSubframe) {
#if BUILDFLAG(IS_LINUX)
  // TODO(crbug.com/465305046): Investigate how the rounded windows feature
  // affects the hit test.
  // Rounded corners of restored windows make viz hit testing of the main
  // frame asynchronous, so coordinates can't be routed synchronously to
  // cross-process subframes. Go fullscreen, as page_tool_toctou_popup
  // browser tests do on ChromeOS.
  ui_test_utils::ToggleFullscreenModeAndWait(browser());
#endif
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/positioned_iframe_no_scroll.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  const GURL cross_origin_iframe_url =
      embedded_https_test_server().GetURL("foo.com", "/actor/drag.html");
  ASSERT_TRUE(
      NavigateIframeToURL(web_contents(), "iframe", cross_origin_iframe_url));

  content::RenderFrameHost* subframe =
      ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0);
  // Addressing flaky test due to layout shift on the iframe
  ASSERT_TRUE(content::ExecJs(web_contents(), "wait()"));
  ASSERT_TRUE(subframe->IsCrossProcessSubframe());

  ASSERT_EQ(0, GetRangeValue(*subframe, "#range"));

  gfx::RectF range_rect = GetBoundingClientRect(*subframe, "#range");
  const int thumb_padding = range_rect.height() / 2;
  gfx::Point start_in_subframe(range_rect.x() + thumb_padding,
                               range_rect.y() + thumb_padding);
  gfx::Point end_in_subframe = gfx::ToFlooredPoint(range_rect.CenterPoint());

  gfx::RectF subframe_rect = GetBoundingClientRect(*main_frame(), "#iframe");
  gfx::Point start_in_viewport(subframe_rect.x() + start_in_subframe.x(),
                               subframe_rect.y() + start_in_subframe.y());
  gfx::Point end_in_viewport(subframe_rect.x() + end_in_subframe.x(),
                             subframe_rect.y() + end_in_subframe.y());

  std::unique_ptr<ToolRequest> action = MakeDragAndReleaseRequest(
      *active_tab(), start_in_viewport, end_in_viewport);

  ActResultFuture result_success;
  actor_task().Act(ToRequestList(action), result_success.GetCallback());
  ExpectOkResult(result_success);

#if BUILDFLAG(IS_WIN)
  // TODO(crbug.com/447000769): Allow 1 pixel of slop - probably due to
  // different display densities and the ToFlooredPoint above.
  EXPECT_NEAR(50, GetRangeValue(*subframe, "#range"), 1);
#else
  EXPECT_EQ(50, GetRangeValue(*subframe, "#range"));
#endif
}

IN_PROC_BROWSER_TEST_F(ActorDragAndReleaseToolBrowserTest,
                       DragAndReleaseTool_CrossOriginSubframeTransformFailure) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/positioned_iframe_no_scroll.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  const GURL cross_origin_iframe_url =
      embedded_https_test_server().GetURL("foo.com", "/actor/drag.html");
  ASSERT_TRUE(
      NavigateIframeToURL(web_contents(), "iframe", cross_origin_iframe_url));

  content::RenderFrameHost* subframe = ChildFrameAt(main_frame(), 0);
  ASSERT_TRUE(subframe);
  ASSERT_TRUE(subframe->IsCrossProcessSubframe());

  // Position the iframe at a known non-zero offset and place #dragLogger at
  // the top-left of the subframe so both transformed and untransformed points
  // would fall inside #dragLogger if dispatched.
  ASSERT_TRUE(content::ExecJs(web_contents(), R"(
    const iframe = document.getElementById('iframe');
    iframe.style.left = '50px';
    iframe.style.top = '50px';
    iframe.style.right = 'auto';
    iframe.style.bottom = 'auto';
    iframe.style.width = '400px';
    iframe.style.height = '400px';
    iframe.style.border = 'none';
  )"));
  ASSERT_TRUE(content::ExecJs(subframe, R"(
    const logger = document.getElementById('dragLogger');
    logger.style.left = '10px';
    logger.style.top = '10px';
  )"));
  content::WaitForHitTestData(subframe);

  std::optional<DomNode> drag_logger_node =
      GetDomNodeOnPage(*subframe, "#dragLogger");
  ASSERT_TRUE(drag_logger_node.has_value());

  gfx::RectF subframe_rect = GetBoundingClientRect(*main_frame(), "#iframe");
  const gfx::Point end_in_subframe(100, 100);
  const gfx::Point end_in_viewport(subframe_rect.x() + end_in_subframe.x(),
                                   subframe_rect.y() + end_in_subframe.y());
  ASSERT_NE(end_in_subframe, end_in_viewport);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    std::optional<gfx::PointF> transformed =
        subframe->GetView()->TryTransformRootPointToViewCoordSpace(
            gfx::PointF(end_in_viewport));
    return transformed.has_value() &&
           gfx::ToRoundedPoint(*transformed) == end_in_subframe;
  }));

  const PageTarget from_target(*drag_logger_node);
  const PageTarget to_target(end_in_viewport);
  const ActorSurfaceHandle surface_handle =
      ActorSurfaceHandle::From(active_tab()->GetHandle());

  // 1. When hit-test data for the subframe is valid, ToMojoToolAction
  // transforms the root coordinate into the subframe's local coordinate space,
  // and the drag release lands at the transformed point.
  {
    DragAndReleaseToolRequest request(surface_handle, from_target, to_target);
    mojom::ToolActionPtr mojo_action = request.ToMojoToolAction(*subframe);
    ASSERT_TRUE(mojo_action);
    ASSERT_TRUE(mojo_action->is_drag_and_release());
    ASSERT_TRUE(mojo_action->get_drag_and_release()->to_target);
    ASSERT_TRUE(
        mojo_action->get_drag_and_release()->to_target->is_coordinate_dip());
    EXPECT_EQ(
        end_in_subframe,
        mojo_action->get_drag_and_release()->to_target->get_coordinate_dip());

    std::unique_ptr<ToolRequest> action =
        std::make_unique<DragAndReleaseToolRequest>(surface_handle, from_target,
                                                    to_target);
    ActResultFuture result_success;
    actor_task().Act(ToRequestList(action), result_success.GetCallback());
    ExpectOkResult(result_success);

    EXPECT_THAT(EvalJs(subframe, "event_log.join(',')").ExtractString(),
                testing::EndsWith(base::StrCat(
                    {"mousemove[", end_in_subframe.ToString(), "],", "mouseup[",
                     end_in_subframe.ToString(), "]"})));
  }

  // 2. When the subframe's hit-test transform is unavailable (e.g. hidden in
  // the embedding document), ToMojoToolAction returns nullptr rather than
  // falling back to untransformed root coordinates, and the action fails
  // without dispatching displaced events to the subframe.
  ASSERT_TRUE(content::ExecJs(subframe, "event_log = [];"));
  ASSERT_TRUE(content::ExecJs(
      web_contents(),
      "document.getElementById('iframe').style.visibility = 'hidden';"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !subframe->GetView()
                ->TryTransformRootPointToViewCoordSpace(
                    gfx::PointF(end_in_viewport))
                .has_value();
  }));

  {
    DragAndReleaseToolRequest request(surface_handle, from_target, to_target);
    EXPECT_FALSE(request.ToMojoToolAction(*subframe));

    std::unique_ptr<ToolRequest> action =
        std::make_unique<DragAndReleaseToolRequest>(surface_handle, from_target,
                                                    to_target);
    ActResultFuture result_error;
    actor_task().Act(ToRequestList(action), result_error.GetCallback());
    ExpectErrorResult(
        result_error,
        mojom::ActionResultCode::kFrameLocationChangedSinceObservation);

    EXPECT_EQ("", EvalJs(subframe, "event_log.join(',')"));
  }
}

// Verify HTML5 draggable="true" drag-and-drop works in-process without relying
// on an OS drag session or the physical mouse cursor.
IN_PROC_BROWSER_TEST_F(ActorDragAndReleaseToolBrowserTest,
                       DragAndReleaseTool_Html5DragAndDrop) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/drag.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  ASSERT_EQ("", EvalJs(web_contents(), "html5_drag_log.join(',')"));
  ASSERT_EQ("", EvalJs(web_contents(), "html5_dropped_data"));

  gfx::RectF source_rect =
      GetBoundingClientRect(*main_frame(), "#html5DragSource");
  gfx::RectF target_rect =
      GetBoundingClientRect(*main_frame(), "#html5DropTarget");

  gfx::Point start = gfx::ToFlooredPoint(source_rect.CenterPoint());
  gfx::Point end = gfx::ToFlooredPoint(target_rect.CenterPoint());

  std::unique_ptr<ToolRequest> action =
      MakeDragAndReleaseRequest(*active_tab(), start, end);

  ActResultFuture result_success;
  actor_task().Act(ToRequestList(action), result_success.GetCallback());
  ExpectOkResult(result_success);

  EXPECT_EQ("{\"item\":\"drag-json\"}",
            EvalJs(web_contents(), "html5_dropped_data"));
  EXPECT_EQ("dragstart,dragenter,dragover,drop,dragend:copy",
            EvalJs(web_contents(), "html5_drag_log.join(',')"));
}

// Ensure a drag passes the time-of-use check when the node at the "from"
// coordinate matches the last observation.
IN_PROC_BROWSER_TEST_F(ActorDragAndReleaseToolToctouBrowserTest,
                       DragAndReleaseTool_FromTargetUnchanged) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/drag.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  GetPageApc();

  gfx::RectF range_rect = GetBoundingClientRect(*main_frame(), "#range");
  const int thumb_padding = range_rect.height() / 2;
  gfx::Point start(range_rect.x() + thumb_padding,
                   range_rect.y() + thumb_padding);
  gfx::Point end = gfx::ToFlooredPoint(range_rect.CenterPoint());

  std::unique_ptr<ToolRequest> action =
      MakeDragAndReleaseRequest(*active_tab(), start, end);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(50, GetRangeValue(*main_frame(), "#range"));
}

// Ensure a drag still succeeds when only the "to" coordinate changes after
// the last observation, locking in that the drop point skips TOCTOU checks.
IN_PROC_BROWSER_TEST_F(ActorDragAndReleaseToolToctouBrowserTest,
                       DragAndReleaseTool_ToTargetChanged) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/drag.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  GetPageApc();

  gfx::RectF range_rect = GetBoundingClientRect(*main_frame(), "#range");
  const int thumb_padding = range_rect.height() / 2;
  gfx::Point start(range_rect.x() + thumb_padding,
                   range_rect.y() + thumb_padding);
  gfx::Point end = gfx::ToFlooredPoint(range_rect.CenterPoint());

  // Cover only the drop point (leaving the start thumb uncovered) with an
  // element that isn't in the saved APC.
  ASSERT_TRUE(ExecJs(web_contents(), content::JsReplace(
                                         R"JS(
            const overlay = document.createElement('div');
            overlay.style.cssText = `position: fixed; left: ${$1 - 5}px;
                top: ${$2 - 5}px; width: 10px; height: 10px;`;
            document.body.appendChild(overlay);
          )JS",
                                         end.x(), end.y())));

  std::unique_ptr<ToolRequest> action =
      MakeDragAndReleaseRequest(*active_tab(), start, end);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_EQ(50, GetRangeValue(*main_frame(), "#range"));
}

// Ensure a drag fails the time-of-use check when the node at the "from"
// coordinate changed since the last observation.
IN_PROC_BROWSER_TEST_F(ActorDragAndReleaseToolToctouBrowserTest,
                       DragAndReleaseTool_FromTargetChanged) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/drag.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  GetPageApc();

  // Cover the range with an element that isn't in the saved APC.
  ASSERT_TRUE(ExecJs(web_contents(), R"JS(
    const range_rect = document.getElementById('range').getBoundingClientRect();
    const overlay = document.createElement('div');
    overlay.style.cssText = `position: fixed; left: ${range_rect.left}px;
        top: ${range_rect.top}px; width: ${range_rect.width}px;
        height: ${range_rect.height}px;`;
    document.body.appendChild(overlay);
  )JS"));

  gfx::RectF range_rect = GetBoundingClientRect(*main_frame(), "#range");
  const int thumb_padding = range_rect.height() / 2;
  gfx::Point start(range_rect.x() + thumb_padding,
                   range_rect.y() + thumb_padding);
  gfx::Point end = gfx::ToFlooredPoint(range_rect.CenterPoint());

  std::unique_ptr<ToolRequest> action =
      MakeDragAndReleaseRequest(*active_tab(), start, end);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result,
                    mojom::ActionResultCode::kObservedTargetElementChanged);

  EXPECT_EQ(0, GetRangeValue(*main_frame(), "#range"));
}

// Ensure a drag with a `DomNode` "from" target fails the time-of-use check when
// the target node is obscured by an overlay added after the last observation.
IN_PROC_BROWSER_TEST_F(ActorDragAndReleaseToolToctouBrowserTest,
                       DragAndReleaseTool_FromDomNodeObscured) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/drag.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  std::optional<DomNode> range_node = GetDomNodeOnPage(*main_frame(), "#range");
  ASSERT_TRUE(range_node.has_value());
  GetPageApc();

  ASSERT_TRUE(ExecJs(web_contents(), R"JS(
    const range_rect = document.getElementById('range').getBoundingClientRect();
    const overlay = document.createElement('div');
    overlay.style.cssText = `position: fixed; left: ${range_rect.left}px;
        top: ${range_rect.top}px; width: ${range_rect.width}px;
        height: ${range_rect.height}px;`;
    document.body.appendChild(overlay);
  )JS"));

  gfx::RectF range_rect = GetBoundingClientRect(*main_frame(), "#range");
  gfx::Point end = gfx::ToFlooredPoint(range_rect.CenterPoint());
  std::unique_ptr<ToolRequest> action =
      std::make_unique<DragAndReleaseToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          PageTarget(*range_node), PageTarget(end));
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(
      result, mojom::ActionResultCode::kTargetNodeInteractionPointObscured);

  EXPECT_EQ(0, GetRangeValue(*main_frame(), "#range"));
}

}  // namespace
}  // namespace actor
