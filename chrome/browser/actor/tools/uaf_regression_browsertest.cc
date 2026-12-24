// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/actor/action_result.h"
#include "components/actor/core/actor_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features_generated.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/point_conversions.h"

namespace actor {

namespace {

using base::test::TestFuture;
using content::ChildFrameAt;
using content::ExecJs;
using content::GetDOMNodeId;
using content::RenderFrameHost;

class ActorUafRegressionBrowserTest : public ActorToolsTest {
 public:
  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
    embedded_https_test_server().SetSSLConfig(
        net::EmbeddedTestServer::CERT_TEST_NAMES);
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

  void SetupAbaFrames(const std::string& inner_path) {
    GURL outer_url =
        embedded_https_test_server().GetURL("a.test", "/actor/uaf_outer.html");
    GURL mid_url =
        embedded_https_test_server().GetURL("b.test", "/actor/uaf_mid.html");
    GURL inner_url = embedded_https_test_server().GetURL("a.test", inner_path);

    ASSERT_TRUE(content::NavigateToURL(web_contents(), outer_url));
    content::WaitForLoadStop(web_contents());

    // Set mid iframe src
    ASSERT_TRUE(
        ExecJs(web_contents(),
               content::JsReplace("document.getElementById('mid').src = $1",
                                  mid_url)));
    content::WaitForLoadStop(web_contents());

    RenderFrameHost* mid_rfh = ChildFrameAt(main_frame(), 0);
    ASSERT_TRUE(mid_rfh);

    // Set inner iframe src
    ASSERT_TRUE(ExecJs(
        mid_rfh, content::JsReplace("document.getElementById('inner').src = $1",
                                    inner_url)));
    content::WaitForLoadStop(web_contents());
  }

  RenderFrameHost* GetInnerRfh() {
    RenderFrameHost* mid_rfh = ChildFrameAt(main_frame(), 0);
    if (!mid_rfh) {
      return nullptr;
    }
    return ChildFrameAt(mid_rfh, 0);
  }
};

// Regression test for UAF in Glic actor tools.
// See crbug.com/506150628.
IN_PROC_BROWSER_TEST_F(ActorUafRegressionBrowserTest,
                       ClickTool_HandlesSynchronousFrameDetachment) {
  SetupAbaFrames("/actor/click_tool_uaf_inner.html");
  RenderFrameHost* inner_rfh = GetInnerRfh();
  ASSERT_TRUE(inner_rfh);

  const int32_t target_id = GetDOMNodeId(*inner_rfh, "#target").value();

  std::unique_ptr<ToolRequest> action = MakeClickRequest(*inner_rfh, target_id);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());

  // This should not crash the renderer.
  ASSERT_TRUE(result.Wait());
  ExpectErrorResult(result, mojom::ActionResultCode::kFrameWentAway);
  EXPECT_TRUE(main_frame()->IsRenderFrameLive());
}

// Regression test for UAF in Glic actor tools.
// See crbug.com/558301759.
IN_PROC_BROWSER_TEST_F(ActorUafRegressionBrowserTest,
                       ClickTool_HandlesSynchronousFrameDetachmentOnMouseMove) {
  SetupAbaFrames("/actor/click_tool_uaf_mousemove_inner.html");
  RenderFrameHost* inner_rfh = GetInnerRfh();
  ASSERT_TRUE(inner_rfh);

  const int32_t target_id = GetDOMNodeId(*inner_rfh, "#target").value();

  std::unique_ptr<ToolRequest> action = MakeClickRequest(*inner_rfh, target_id);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());

  // This should not crash the renderer.
  ASSERT_TRUE(result.Wait());
  ExpectErrorResult(result, mojom::ActionResultCode::kFrameWentAway);
  EXPECT_TRUE(main_frame()->IsRenderFrameLive());
}

// Regression test for UAF in Glic actor tools.
// See crbug.com/506150628.
IN_PROC_BROWSER_TEST_F(ActorUafRegressionBrowserTest,
                       TypeTool_HandlesSynchronousFrameDetachment) {
  SetupAbaFrames("/actor/type_tool_uaf_inner.html");
  RenderFrameHost* inner_rfh = GetInnerRfh();
  ASSERT_TRUE(inner_rfh);

  const int32_t target_id = GetDOMNodeId(*inner_rfh, "#target").value();

  std::unique_ptr<ToolRequest> action = MakeTypeRequest(
      *inner_rfh, target_id, "hello", /* follow_by_enter= */ false);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());

  // This should not crash the renderer.
  ASSERT_TRUE(result.Wait());
}

// Regression test for UAF in Glic actor tools.
// See crbug.com/558301759.
IN_PROC_BROWSER_TEST_F(ActorUafRegressionBrowserTest,
                       TypeTool_HandlesSynchronousFrameDetachmentOnMouseMove) {
  SetupAbaFrames("/actor/type_tool_uaf_mousemove_inner.html");
  RenderFrameHost* inner_rfh = GetInnerRfh();
  ASSERT_TRUE(inner_rfh);

  const int32_t target_id = GetDOMNodeId(*inner_rfh, "#target").value();

  std::unique_ptr<ToolRequest> action = MakeTypeRequest(
      *inner_rfh, target_id, "hello", /* follow_by_enter= */ false);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());

  // This should not crash the renderer.
  ASSERT_TRUE(result.Wait());
}

// Regression test for UAF in Glic actor tools.
// See crbug.com/506150628.
IN_PROC_BROWSER_TEST_F(ActorUafRegressionBrowserTest,
                       DragAndReleaseTool_HandlesSynchronousFrameDetachment) {
  SetupAbaFrames("/actor/drag_and_release_tool_uaf_inner.html");
  RenderFrameHost* inner_rfh = GetInnerRfh();
  ASSERT_TRUE(inner_rfh);

  gfx::RectF bounds = GetBoundingClientRect(*inner_rfh, "#target");
  gfx::Point from_point = gfx::ToRoundedPoint(bounds.CenterPoint());
  gfx::Point to_point = from_point + gfx::Vector2d(100, 100);

  // Drag from target to somewhere else.
  std::unique_ptr<ToolRequest> action =
      MakeDragAndReleaseRequest(*active_tab(), from_point, to_point);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());

  // This should not crash the renderer.
  ASSERT_TRUE(result.Wait());
}

// Regression test for UAF in Glic actor tools.
// See crbug.com/506377279.
IN_PROC_BROWSER_TEST_F(ActorUafRegressionBrowserTest,
                       SelectTool_HandlesSynchronousFrameDetachment) {
  SetupAbaFrames("/actor/select_tool_uaf_inner.html");
  RenderFrameHost* inner_rfh = GetInnerRfh();
  ASSERT_TRUE(inner_rfh);

  const int32_t target_id = GetDOMNodeId(*inner_rfh, "#s").value();

  std::unique_ptr<ToolRequest> action =
      MakeSelectRequest(*inner_rfh, target_id, "b");
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());

  // This should not crash the renderer.
  ASSERT_TRUE(result.Wait());
}

IN_PROC_BROWSER_TEST_F(ActorUafRegressionBrowserTest,
                       ScrollToTool_HandlesSynchronousFrameDetachment) {
  SetupAbaFrames("/actor/scroll_to_tool_detached_frame_inner.html");
  RenderFrameHost* inner_rfh = GetInnerRfh();
  ASSERT_TRUE(inner_rfh);

  const int32_t target_id = GetDOMNodeId(*inner_rfh, "#target").value();

  std::unique_ptr<ToolRequest> action =
      MakeScrollToRequest(*inner_rfh, target_id);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());

  // Frame detachment during tool initialization should be handled cleanly
  // without crashing the renderer.
  ASSERT_TRUE(result.Wait());
}

IN_PROC_BROWSER_TEST_F(ActorUafRegressionBrowserTest,
                       MouseMoveTool_HandlesSynchronousFrameDetachment) {
  SetupAbaFrames("/actor/mouse_move_tool_detached_frame_inner.html");
  RenderFrameHost* inner_rfh = GetInnerRfh();
  ASSERT_TRUE(inner_rfh);

  const int32_t target_id = GetDOMNodeId(*inner_rfh, "#target").value();

  std::unique_ptr<ToolRequest> action =
      MakeMouseMoveRequest(*inner_rfh, target_id);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());

  // Frame detachment during mouse move event dispatch should be handled cleanly
  // without crashing the renderer.
  ASSERT_TRUE(result.Wait());
}

class ActorUafRegressionScriptToolBrowserTest
    : public ActorUafRegressionBrowserTest {
 public:
  ActorUafRegressionScriptToolBrowserTest() {
    features_.InitWithFeatures(
        {blink::features::kWebMCP, actor::kGlicActorEnableScriptTools}, {});
  }

 private:
  base::test::ScopedFeatureList features_;
};

// Regression test for UAF in ScriptTool and ModelContext.
// See crbug.com/513147880.
IN_PROC_BROWSER_TEST_F(ActorUafRegressionScriptToolBrowserTest,
                       ScriptToolExecute_HandlesSynchronousFrameDetachment) {
  SetupAbaFrames("/actor/script_tool_uaf_inner.html");
  RenderFrameHost* inner_rfh = GetInnerRfh();
  ASSERT_TRUE(inner_rfh);

  std::unique_ptr<ToolRequest> action =
      MakeScriptToolRequest(*inner_rfh, "detach_on_execute", "{}");
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());

  // This should not crash the renderer.
  ASSERT_TRUE(result.Wait());
}

// Regression test for UAF in ScriptTool and ModelContext.
// See crbug.com/513147880.
IN_PROC_BROWSER_TEST_F(ActorUafRegressionScriptToolBrowserTest,
                       ScriptToolCancel_HandlesSynchronousFrameDetachment) {
  SetupAbaFrames("/actor/script_tool_uaf_inner.html");
  RenderFrameHost* inner_rfh = GetInnerRfh();
  ASSERT_TRUE(inner_rfh);

  content::DOMMessageQueue message_queue(web_contents());
  std::unique_ptr<ToolRequest> action =
      MakeScriptToolRequest(*inner_rfh, "hang", "{}");
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());

  std::string message;
  ASSERT_TRUE(message_queue.WaitForMessage(&message));
  EXPECT_EQ("\"hang_started\"", message);

  // The page's `abort` / `toolcancel` handler synchronously detaches the
  // local-root frame running the tool while ScriptTool::Cancel and
  // ToolExecutor::CancelTool are on the stack.
  actor_task().CancelOngoingActions(mojom::ActionResultCode::kActionsCancelled);

  // This should not crash the renderer.
  ASSERT_TRUE(result.Wait());
}

class ActorUafRegressionTypeToolCancelBrowserTest
    : public ActorUafRegressionBrowserTest {
 public:
  ActorUafRegressionTypeToolCancelBrowserTest() {
    features_.InitAndEnableFeatureWithParameters(
        kActorClickDelay, {{kActorClickDelayParam.name, "10s"}});
  }

 private:
  base::test::ScopedFeatureList features_;
};

// Regression test for UAF in TypeTool::Cancel.
// See crbug.com/581490460.
IN_PROC_BROWSER_TEST_F(ActorUafRegressionTypeToolCancelBrowserTest,
                       TypeToolCancel_HandlesSynchronousFrameDetachment) {
  SetupAbaFrames("/actor/type_tool_cancel_uaf_inner.html");
  RenderFrameHost* inner_rfh = GetInnerRfh();
  ASSERT_TRUE(inner_rfh);

  const int32_t target_id = GetDOMNodeId(*inner_rfh, "#target").value();

  content::DOMMessageQueue message_queue(web_contents());
  std::unique_ptr<ToolRequest> action = MakeTypeRequest(
      *inner_rfh, target_id, "hello", /*follow_by_enter=*/false);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());

  std::string message;
  ASSERT_TRUE(message_queue.WaitForMessage(&message));
  EXPECT_EQ("\"mousedown\"", message);

  // Cancelling while the focusing click is in progress synchronously dispatches
  // `mouseup` via ClickDispatcher::Cancel(), whose handler detaches the
  // local-root frame owning TypeTool while TypeTool::Cancel() is on the stack.
  actor_task().CancelOngoingActions(mojom::ActionResultCode::kActionsCancelled);

  // This should not crash the renderer.
  ASSERT_TRUE(result.Wait());
  EXPECT_EQ(true, content::EvalJs(main_frame(),
                                  "document.getElementById('mid') === null"));
  EXPECT_TRUE(main_frame()->IsRenderFrameLive());
}

class ActorUafRegressionTypeToolKeyboardSelectAllBrowserTest
    : public ActorUafRegressionBrowserTest {
 public:
  ActorUafRegressionTypeToolKeyboardSelectAllBrowserTest() {
    features_.InitAndEnableFeatureWithParameters(
        kActorTypeToolKeyboardSelectAll,
        {{kActorTypeToolKeyboardSelectAllScope.name, "all_editable"}});
  }

 private:
  base::test::ScopedFeatureList features_;
};

IN_PROC_BROWSER_TEST_F(ActorUafRegressionTypeToolKeyboardSelectAllBrowserTest,
                       DetachOnSelectAllKeyDown) {
  SetupAbaFrames("/actor/input.html");
  RenderFrameHost* inner_rfh = GetInnerRfh();
  ASSERT_TRUE(inner_rfh);

  ASSERT_TRUE(ExecJs(inner_rfh, R"JS(
    const input = document.getElementById('input');
    input.value = 'existing';
    input.addEventListener('keydown', e => {
      if ((e.ctrlKey || e.metaKey) && e.key === 'a') {
        parent.parent.window.detachedOn = 'chord_keydown';
        parent.parent.document.getElementById('mid').remove();
      }
    });
  )JS"));

  const int32_t target_id = GetDOMNodeId(*inner_rfh, "#input").value();
  std::unique_ptr<ToolRequest> action = MakeTypeRequest(
      *inner_rfh, target_id, "hello", /*follow_by_enter=*/false);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());

  ASSERT_TRUE(result.Wait());
  ASSERT_TRUE(main_frame()->IsRenderFrameLive());
  EXPECT_EQ(true, content::EvalJs(main_frame(),
                                  "document.getElementById('mid') === null"));
  EXPECT_EQ("chord_keydown",
            content::EvalJs(main_frame(), "window.detachedOn"));
}

IN_PROC_BROWSER_TEST_F(ActorUafRegressionTypeToolKeyboardSelectAllBrowserTest,
                       DetachOnSelectAllKeyUp) {
  SetupAbaFrames("/actor/input.html");
  RenderFrameHost* inner_rfh = GetInnerRfh();
  ASSERT_TRUE(inner_rfh);

  ASSERT_TRUE(ExecJs(inner_rfh, R"JS(
    const input = document.getElementById('input');
    input.value = 'existing';
    input.addEventListener('keyup', e => {
      if ((e.ctrlKey || e.metaKey) && e.key === 'a') {
        parent.parent.window.detachedOn = 'chord_keyup';
        parent.parent.document.getElementById('mid').remove();
      }
    });
  )JS"));

  const int32_t target_id = GetDOMNodeId(*inner_rfh, "#input").value();
  std::unique_ptr<ToolRequest> action = MakeTypeRequest(
      *inner_rfh, target_id, "hello", /*follow_by_enter=*/false);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());

  ASSERT_TRUE(result.Wait());
  ASSERT_TRUE(main_frame()->IsRenderFrameLive());
  EXPECT_EQ(true, content::EvalJs(main_frame(),
                                  "document.getElementById('mid') === null"));
  EXPECT_EQ("chord_keyup", content::EvalJs(main_frame(), "window.detachedOn"));
}

IN_PROC_BROWSER_TEST_F(ActorUafRegressionTypeToolKeyboardSelectAllBrowserTest,
                       DetachOnPasteFallbackBackspaceKeyDown) {
  SetupAbaFrames("/actor/input.html");
  RenderFrameHost* inner_rfh = GetInnerRfh();
  ASSERT_TRUE(inner_rfh);

  ASSERT_TRUE(ExecJs(inner_rfh, R"JS(
    const input = document.getElementById('input');
    input.value = 'existing';
    input.addEventListener('keydown', e => {
      if (e.key === 'Backspace') {
        parent.parent.window.detachedOn = 'backspace_keydown';
        parent.parent.document.getElementById('mid').remove();
      }
    });
  )JS"));

  const int32_t target_id = GetDOMNodeId(*inner_rfh, "#input").value();
  // Multiline text forces PasteTextFallback, which sends Backspace first when
  // the Select-All chord ran on a non-empty native editable.
  std::unique_ptr<ToolRequest> action = MakeTypeRequest(
      *inner_rfh, target_id, "line1\nline2", /*follow_by_enter=*/false);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());

  ASSERT_TRUE(result.Wait());
  ASSERT_TRUE(main_frame()->IsRenderFrameLive());
  EXPECT_EQ(true, content::EvalJs(main_frame(),
                                  "document.getElementById('mid') === null"));
  EXPECT_EQ("backspace_keydown",
            content::EvalJs(main_frame(), "window.detachedOn"));
}

}  // namespace
}  // namespace actor
