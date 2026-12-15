// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/execution_engine.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/browser/actor/ui/actor_task_unload_handler.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/unload_controller.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/task_id.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/result_codes.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/window/dialog_delegate.h"
#include "url/url_util.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chromeos/constants/chromeos_features.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

using base::test::TestFuture;
using content::ChildFrameAt;
using content::EvalJs;
using content::GetDOMNodeId;
using content::NavigateIframeToURL;
using content::RenderFrameHost;
using content::TestNavigationManager;
using content::WebContents;

namespace actor {

namespace {

views::Widget* GetActorDialogWidget(UnloadController* controller) {
  for (const auto& h : controller->tab_unload_handlers_for_testing()) {
    if (auto* handler = static_cast<ActorTaskUnloadHandler*>(h.get())) {
      if (auto* widget = handler->GetActiveDialogWidgetForTesting()) {
        return widget;
      }
    }
  }
  return nullptr;
}

class ActorToolAgnosticBrowserTest : public ActorToolsTest {
 public:
  ActorToolAgnosticBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{},
        /*disabled_features=*/{
#if BUILDFLAG(IS_CHROMEOS)
            // TODO(crbug.com/465305046): Investigate how the rounded windows
            // feature affects the hit test.
            chromeos::features::kFeatureManagementRoundedWindows,
#endif  // BUILDFLAG(IS_CHROMEOS)
            kGlicCrossOriginNavigationGating});
  }
  ~ActorToolAgnosticBrowserTest() override = default;

  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Test that requesting tool use on a page that's not active fails. In this case
// we use BFCache but a prerendered page would be another example of an inactive
// page with a live RenderFrameHost.
IN_PROC_BROWSER_TEST_F(ActorToolAgnosticBrowserTest,
                       InvokeToolInInactiveFrame) {
  // This test relies on BFCache so don't run it if it's not available.
  if (!content::BackForwardCache::IsBackForwardCacheFeatureEnabled()) {
    GTEST_SKIP();
  }

  const GURL url_first = embedded_https_test_server().GetURL(
      "example.com", "/actor/blank.html?start");
  const GURL url_second = embedded_https_test_server().GetURL(
      "example.com", "/actor/blank.html?target");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_first));

  content::WeakDocumentPtr first_rfh = main_frame()->GetWeakDocumentPtr();
  ASSERT_TRUE(first_rfh.AsRenderFrameHostIfValid()->IsActive());

  std::optional<int> body_id = GetDOMNodeId(*main_frame(), "body");
  ASSERT_TRUE(body_id);

  // Create an action that targets the first document.
  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*first_rfh.AsRenderFrameHostIfValid(), body_id.value());

  // Navigate to the second document - we expect this should put the first
  // document into the BFCache rather than destroying the RenderFrameHost.
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_second));
  ASSERT_TRUE(first_rfh.AsRenderFrameHostIfValid());
  EXPECT_EQ(first_rfh.AsRenderFrameHostIfValid()->GetLifecycleState(),
            content::RenderFrameHost::LifecycleState::kInBackForwardCache);

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kFrameWentAway);
}

// Ensure actuation for a page tool simulates the page having focus. This is
// important to ensure, e.g. 'focus' events are fired on the page in a way that
// matches if a real user was interacting with the page.
// TODO(crbug.com/460575305): Re-enable when no longer flaky.
IN_PROC_BROWSER_TEST_F(ActorToolAgnosticBrowserTest,
                       DISABLED_EnsureFocusSimulatedWhenActing) {
  const GURL url_background =
      embedded_https_test_server().GetURL("example.com", "/actor/focus.html");
  const GURL url_foreground =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html");

  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_background));

  WebContents* background_contents = web_contents();

  NavigateParams params(browser(), url_foreground, ::ui::PAGE_TRANSITION_LINK);
  params.disposition = ::ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  ::ui_test_utils::NavigateToURL(&params);

  WebContents* foreground_contents = web_contents();
  ASSERT_NE(foreground_contents, background_contents);
  // Clear native widget focus and explicitly focus `foreground_contents`'s
  // `RenderWidgetHost` so that `foreground_contents` has page focus regardless
  // of OS window activation state in parallel browser_tests shards, and cannot
  // lose it if another test window steals OS activation mid-test.
  if (views::Widget* widget = views::Widget::GetTopLevelWidgetForNativeView(
          foreground_contents->GetNativeView())) {
    widget->GetFocusManager()->ClearFocus();
  }
  foreground_contents->GetPrimaryMainFrame()->GetRenderWidgetHost()->Focus();
  ASSERT_FALSE(background_contents->GetPrimaryMainFrame()
                   ->GetRenderWidgetHost()
                   ->GetView()
                   ->HasFocus());

  content::RenderFrameHost* background_main_frame =
      background_contents->GetPrimaryMainFrame();
  std::optional<int> input_id = GetDOMNodeId(*background_main_frame, "input");
  ASSERT_TRUE(input_id);

  ASSERT_EQ(false, EvalJs(background_contents, "focus_fired"));

  // Create an action that targets the first document.
  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*background_main_frame, input_id.value());

  {
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);

    // We shouldn't have change the active web contents, just renderer focus.
    ASSERT_NE(web_contents(), background_contents);
    ASSERT_EQ(web_contents(), foreground_contents);

    ASSERT_EQ(true, EvalJs(background_contents, "focus_fired"));
    EXPECT_EQ(true, EvalJs(background_contents, "document.hasFocus()"));
    // The foreground tab should still think it has focus.
    EXPECT_EQ(true, EvalJs(foreground_contents, "document.hasFocus()"));
  }

  // Reset the page for the next check
  ASSERT_TRUE(ExecJs(background_contents, "focus_fired = false;"));

  // Check that a second action during this task doesn't get another focus
  // event.
  {
    ActResultFuture result;
    action = MakeClickRequest(*background_main_frame, input_id.value());
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);

    EXPECT_EQ(false, EvalJs(background_contents, "focus_fired"));
    EXPECT_EQ(true, EvalJs(background_contents, "document.hasFocus()"));
    // The foreground tab should still think it has focus and is the active web
    // contents.
    EXPECT_EQ(true, EvalJs(foreground_contents, "document.hasFocus()"));
    ASSERT_EQ(web_contents(), foreground_contents);
  }

  actor_task().Stop(ActorTask::StoppedReason::kTaskComplete);

  // Now that the actor has stopped, the background should lose focus
  EXPECT_EQ(false, EvalJs(background_contents, "document.hasFocus()"));
  // Normally would check that the foreground tab still has focus, but
  // ActorTaskListBubble is expected to show immediately after a task is done
  // and is expected to steal focus.
  ASSERT_EQ(web_contents(), foreground_contents);
}

// Basic test to ensure sending a click to an element in a same-site subframe
// works.
IN_PROC_BROWSER_TEST_F(ActorToolAgnosticBrowserTest,
                       InvokeToolSameSiteSubframe) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/positioned_iframe.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  const GURL subframe_url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(NavigateIframeToURL(web_contents(), "iframe", subframe_url));

  content::RenderFrameHost* subframe =
      ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_FALSE(subframe->IsCrossProcessSubframe());
  ASSERT_TRUE(subframe);

  // Send a click to the button in the subframe.
  std::optional<int> button_id = GetDOMNodeIdFromLocalSubframe(
      *main_frame(), "#iframe", "button#clickable");
  ASSERT_TRUE(button_id);
  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*subframe, button_id.value());

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  // Ensure the button's event handler was invoked.
  EXPECT_EQ(true, EvalJs(subframe, "button_clicked"));
}

// Basic test to ensure sending a click to a coordinate in cross origin subframe
// works.
IN_PROC_BROWSER_TEST_F(ActorToolAgnosticBrowserTest,
                       InvokeToolCrossSiteSubframeWithCoordinateTarget) {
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
      "a.com", "/actor/positioned_iframe_no_scroll.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  const GURL cross_origin_iframe_url = embedded_https_test_server().GetURL(
      "b.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(
      NavigateIframeToURL(web_contents(), "iframe", cross_origin_iframe_url));

  content::RenderFrameHost* subframe =
      ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0);
  // Addressing flaky test due to layout shift on the iframe
  ASSERT_TRUE(content::ExecJs(web_contents(), "wait()"));
  ASSERT_TRUE(subframe->IsCrossProcessSubframe());

  ASSERT_EQ(EvalJs(subframe, "button_clicked"), false);
  gfx::Point click_point = gfx::ToFlooredPoint(
      GetCenterCoordinatesOfElementWithId(subframe, "clickable"));
  gfx::RectF subframe_rect = GetBoundingClientRect(*main_frame(), "#iframe");
  gfx::Point transformed_point = gfx::Point(
      subframe_rect.x() + click_point.x(), subframe_rect.y() + click_point.y());

  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*active_tab(), transformed_point);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  // Ensure the button's event handler was invoked.
  EXPECT_EQ(true, EvalJs(subframe, "button_clicked"));
}

// Sending an action to an offscreen element on a page should succeed by
// scrolling it into view first.
IN_PROC_BROWSER_TEST_F(ActorToolAgnosticBrowserTest, OffscreenElement) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  ASSERT_EQ(EvalJs(web_contents(), "offscreen_button_clicked"), false);

  std::optional<int> button_id =
      GetDOMNodeId(*main_frame(), "button#offscreen");
  ASSERT_TRUE(button_id);

  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*main_frame(), button_id.value());
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);
  EXPECT_EQ(EvalJs(web_contents(), "offscreen_button_clicked"), true);
}

// Same as above but the element is an inline element. (i.e. doesn't have a
// LayoutBox).
IN_PROC_BROWSER_TEST_F(ActorToolAgnosticBrowserTest, OffscreenElementInline) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  ASSERT_EQ(EvalJs(web_contents(), "offscreen_inline_clicked"), false);

  std::optional<int> anchor_id =
      GetDOMNodeId(*main_frame(), "a#offscreenInline");
  ASSERT_TRUE(anchor_id);

  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*main_frame(), anchor_id.value());
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);
  EXPECT_EQ(EvalJs(web_contents(), "offscreen_inline_clicked"), true);
}

// Sending an action to an offscreen coordinate should fail.
IN_PROC_BROWSER_TEST_F(ActorToolAgnosticBrowserTest, OffscreenCoordinate) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  {
    ASSERT_EQ(EvalJs(web_contents(), "offscreen_button_clicked"), false);
    gfx::Point click_point = gfx::ToFlooredPoint(
        GetCenterCoordinatesOfElementWithId(web_contents(), "offscreen"));
    // The point is offscreen.
    ASSERT_GT(click_point.y(), web_contents()->GetSize().height());

    std::unique_ptr<ToolRequest> action =
        MakeClickRequest(*active_tab(), click_point);
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectErrorResult(result, mojom::ActionResultCode::kCoordinatesOutOfBounds);
    EXPECT_EQ(EvalJs(web_contents(), "offscreen_button_clicked"), false);
  }
}

// Sending an action to a coordinate that's outside the document bounds (i.e.
// cannot be scrolled to) should fail.
IN_PROC_BROWSER_TEST_F(ActorToolAgnosticBrowserTest, InvalidCoordinate) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  {
    ASSERT_EQ(EvalJs(web_contents(), "window.scrollY"), 0);
    // A negative coordinate cannot be scrolled to.
    gfx::Point click_point(-1, -10);

    std::unique_ptr<ToolRequest> action =
        MakeClickRequest(*active_tab(), click_point);
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectErrorResult(result, mojom::ActionResultCode::kCoordinatesOutOfBounds);
  }

  {
    ASSERT_EQ(EvalJs(web_contents(), "window.scrollY"), 0);
    // y-coordinate is outside the document bounds.
    gfx::Point click_point(1, 10000000);

    std::unique_ptr<ToolRequest> action =
        MakeClickRequest(*active_tab(), click_point);
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectErrorResult(result, mojom::ActionResultCode::kCoordinatesOutOfBounds);
  }
}

// Sending an action to an offscreen element on a page that cannot be scrolled
// should fail.
IN_PROC_BROWSER_TEST_F(ActorToolAgnosticBrowserTest,
                       OffscreenElementNonScrollablePage) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_TRUE(ExecJs(web_contents(),
                     "document.documentElement.style.overflow = 'hidden';"));

  // Page starts unscrolled
  ASSERT_EQ(EvalJs(web_contents(), "window.scrollY"), 0);

  std::optional<int> button_id =
      GetDOMNodeId(*main_frame(), "button#offscreen");
  ASSERT_TRUE(button_id);

  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*main_frame(), button_id.value());
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kElementOffscreen);

  EXPECT_EQ(EvalJs(web_contents(), "window.scrollY"), 0);
}

// Sending an action to an offscreen fixed position element should fail.
IN_PROC_BROWSER_TEST_F(ActorToolAgnosticBrowserTest, OffscreenFixedElement) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  // Page starts unscrolled
  ASSERT_EQ(EvalJs(web_contents(), "window.scrollY"), 0);

  std::optional<int> button_id =
      GetDOMNodeId(*main_frame(), "button#offscreenfixed");
  ASSERT_TRUE(button_id);

  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*main_frame(), button_id.value());
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kElementOffscreen);

  EXPECT_EQ(EvalJs(web_contents(), "window.scrollY"), 0);
}

IN_PROC_BROWSER_TEST_F(ActorToolAgnosticBrowserTest,
                       ToolFailsWhenNodeInteractionPointObscured) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_obscured_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_EQ(EvalJs(web_contents(), "target_button_clicked"), false);
  ASSERT_EQ(EvalJs(web_contents(), "obstruction_button_clicked"), false);
  std::optional<int> button_id = GetDOMNodeId(*main_frame(), "button#target");
  ASSERT_TRUE(button_id);
  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*main_frame(), button_id.value());
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  if (base::FeatureList::IsEnabled(features::kGlicActorToctouValidation)) {
    ExpectErrorResult(
        result, mojom::ActionResultCode::kTargetNodeInteractionPointObscured);
    EXPECT_EQ(EvalJs(web_contents(), "target_button_clicked"), false);
    EXPECT_EQ(EvalJs(web_contents(), "obstruction_button_clicked"), false);
  } else {
    ExpectOkResult(result);
    EXPECT_EQ(EvalJs(web_contents(), "target_button_clicked"), false);
    EXPECT_EQ(EvalJs(web_contents(), "obstruction_button_clicked"), true);
  }
}

IN_PROC_BROWSER_TEST_F(ActorToolAgnosticBrowserTest,
                       ToolFailingValidationAddsTab) {
  const GURL url_start = embedded_https_test_server().GetURL(
      "example.com", "/actor/blank.html?start");
  const GURL url_target = embedded_https_test_server().GetURL(
      "blocked.example.com", "/actor/blank.html?target");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url_start));

  // A navigation to a blocked URL fails in the Validation phase.
  std::unique_ptr<ToolRequest> action =
      MakeNavigateRequest(*active_tab(), url_target.spec());
  ActResultFuture result;

  ASSERT_TRUE(actor_task().GetLastActedActorSurfaces().empty());

  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kUrlBlocked);

  // Ensure the tab was added to the tab set even though the tool failed before
  // invoking.
  EXPECT_FALSE(actor_task().GetLastActedActorSurfaces().empty());
}

// Ensures that a Tool that would normally return !page_stabilization_required
// still returns the requirement if an out-of-viewport scroll into view was
// performed.
IN_PROC_BROWSER_TEST_F(ActorToolAgnosticBrowserTest,
                       ScrollIntoViewForcesPageStabilization) {
  const GURL url =
      embedded_https_test_server().GetURL("example.com", "/actor/input.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  const std::string_view selector = "#offscreen-disabled-input";
  std::optional<int> input_id = GetDOMNodeId(*main_frame(), selector);
  ASSERT_TRUE(input_id);

  // We need an action that normally fails without page stabilization. Ensure
  // that's the case to show the latter half of the test - which repeats but
  // with the element offscreen - validates it's the scroll into view causing
  // the page stability request.

  {
    // Bring the input into view first to ensure the tool invocation doesn't
    // request a scroll.
    ASSERT_TRUE(
        ExecJs(web_contents(),
               content::JsReplace("document.querySelector($1).scrollIntoView()",
                                  selector)));
    int scroll_before = EvalJs(web_contents(), "window.scrollY").ExtractInt();
    ASSERT_GT(scroll_before, 0);

    std::unique_ptr<ToolRequest> action =
        MakeTypeRequest(*main_frame(), input_id.value(), "TEST",
                        /*follow_by_enter=*/false);
    ActResultFuture future;
    actor_task().Act(ToRequestList(action), future.GetCallback());
    const auto& action_results = future.Get();
    ASSERT_EQ(action_results.size(), 1u);
    const mojom::ActionResult& result =
        *action_results[0].tool_result.deprecated_action_result();
    ASSERT_EQ(result.code, mojom::ActionResultCode::kElementDisabled);
    ASSERT_FALSE(result.requires_page_stabilization);
    ASSERT_EQ(EvalJs(web_contents(), "window.scrollY"), scroll_before);
  }

  // Reset scroll so that repeating the action does cause a scroll into view.
  ASSERT_TRUE(ExecJs(web_contents(), "window.scrollTo(0, 0)"));

  {
    ASSERT_EQ(EvalJs(web_contents(), "window.scrollY"), 0);
    std::unique_ptr<ToolRequest> action =
        MakeTypeRequest(*main_frame(), input_id.value(), "TEST",
                        /*follow_by_enter=*/false);
    ActResultFuture future;
    actor_task().Act(ToRequestList(action), future.GetCallback());
    const auto& action_results = future.Get();
    ASSERT_EQ(action_results.size(), 1u);
    const mojom::ActionResult& result =
        *action_results[0].tool_result.deprecated_action_result();
    ASSERT_EQ(result.code, mojom::ActionResultCode::kElementDisabled);
    ASSERT_GT(EvalJs(web_contents(), "window.scrollY"), 0);

    // This time - since a scroll was produced, the result should require page
    // stabilization.
    EXPECT_TRUE(result.requires_page_stabilization);
  }
}

// Ensure that a tab-scoped action associates the tab with the ActorTask
// immediately after calling Act.
IN_PROC_BROWSER_TEST_F(ActorToolAgnosticBrowserTest,
                       TabScopedToolRequestAddsTabImmediately) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  std::optional<int> button_id =
      GetDOMNodeId(*main_frame(), "button#clickable");
  ASSERT_TRUE(button_id);

  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*main_frame(), button_id.value());
  ActorSurfaceHandle actor_surface_handle = action->GetActorSurfaceHandle();
  ASSERT_NE(actor_surface_handle.GetTabHandle(), tabs::TabHandle::Null());
  ASSERT_FALSE(actor_task().GetActorSurfaces().contains(actor_surface_handle));

  // Tab-scoped actions require async site_policy checks.
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());

  // Tabs are added asynchronously so the execution engine isn't started until
  // tabs are added. Wait until tabs are added.
  ASSERT_EQ(actor_task().GetExecutionEngine().state(),
            ExecutionEngine::State::kInit);
  base::test::TestFuture<void> started_future;
  ExecutionEngineStateWaiter waiter(started_future.GetCallback(),
                                    actor_task().GetExecutionEngine(),
                                    ExecutionEngine::State::kStartAction);
  ASSERT_TRUE(started_future.Wait());

  // Now that tabs have been added the execution engine should be in an async
  // site policy checks state before the tool is created.
  ASSERT_EQ(actor_task().GetExecutionEngine().state(),
            ExecutionEngine::State::kStartAction);
  ASSERT_FALSE(result.IsReady());

  // Ensure the tab is added to the task without waiting for those checks to
  // resolve. This is needed as the site policy checks may query task tabs (e.g.
  // a "Switch To Tab" button while confirming a non-allowlisted URL).
  EXPECT_TRUE(actor_task().GetActorSurfaces().contains(actor_surface_handle));
}

IN_PROC_BROWSER_TEST_F(ActorToolAgnosticBrowserTest,
                       NewlyAddedTabsVisibleFromStateChangeCallback) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  std::optional<int> button_id =
      GetDOMNodeId(*main_frame(), "button#clickable");
  ASSERT_TRUE(button_id);

  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*main_frame(), button_id.value());
  ActorSurfaceHandle actor_surface_handle = action->GetActorSurfaceHandle();

  ASSERT_TRUE(actor_task().GetActorSurfaces().empty());

  std::optional<ActorTask::ActorSurfaceHandleSet> surfaces_at_acting_start;
  auto subscription = actor_keyed_service().AddTaskStateChangedCallback(
      base::BindLambdaForTesting([&](ActorTask& task) {
        CHECK(task.id() == actor_task().id());
        if (task.GetState() == ActorTask::State::kActing) {
          surfaces_at_acting_start.emplace(actor_task().GetActorSurfaces());
        }
      }));

  // Tab-scoped actions require async site_policy checks.
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  ASSERT_TRUE(surfaces_at_acting_start.has_value());
  EXPECT_TRUE(surfaces_at_acting_start->contains(actor_surface_handle));
}

// Ensure ActorKeyedService removes a task from its tracked task set when the
// task is stopped.
IN_PROC_BROWSER_TEST_F(ActorToolAgnosticBrowserTest, ActorTaskRemovedOnStop) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  TaskId task_id = actor_task().id();

  ASSERT_EQ(actor_task().GetState(), ActorTask::State::kCreated);
  ASSERT_EQ(actor_keyed_service().GetTask(task_id), &actor_task());

  actor_task().Stop(ActorTask::StoppedReason::kTaskComplete);

  EXPECT_EQ(actor_keyed_service().GetTask(task_id), nullptr);
}

IN_PROC_BROWSER_TEST_F(ActorToolAgnosticBrowserTest,
                       ActorTaskNoLongerAvailableInStopStateCallback) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  ASSERT_EQ(actor_task().GetState(), ActorTask::State::kCreated);

  TaskId task_at_created_state = actor_task().id();

  std::optional<TaskId> task_at_finished_state;
  auto subscription = actor_keyed_service().AddTaskStateChangedCallback(
      base::BindLambdaForTesting([&](ActorTask& task) {
        if (task.GetState() == ActorTask::State::kFinished) {
          // We get a reference to the task.
          task_at_finished_state = task.id();
          // But the task is no longer available in ActorKeyedService.
          CHECK(!actor_keyed_service().GetTask(task.id()));
        }
      }));

  actor_keyed_service().StopTask(task_id_,
                                 ActorTask::StoppedReason::kTaskComplete);

  ASSERT_TRUE(task_at_finished_state.has_value());
  EXPECT_EQ(task_at_created_state, *task_at_finished_state);
}

// This test is for behavior guarded by a killswitch.
class ActorToolAgnosticBrowserTestWithDeferWhileInterrupted
    : public ActorToolAgnosticBrowserTest {
 public:
  void SetUp() override {
    feature_list_.InitAndEnableFeature(kGlicDeferActUntilUninterrupted);
    ActorToolAgnosticBrowserTest::SetUp();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(ActorToolAgnosticBrowserTestWithDeferWhileInterrupted,
                       ActCallbackDeferredWhileInterrupted) {
  const GURL next_url =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html");
  const GURL start_url = embedded_https_test_server().GetURL(
      "example.com", base::StrCat({"/actor/link_full_page.html?href=",
                                   url::EncodeUriComponent(next_url.spec())}));

  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));

  const std::string_view selector = "#link";
  std::optional<int> link = GetDOMNodeId(*main_frame(), selector);
  ASSERT_TRUE(link);

  base::test::TestFuture<void> tool_invoked_future;
  actor_task()
      .GetExecutionEngine()
      .set_tool_invoke_complete_callback_for_testing(
          tool_invoked_future.GetCallback());

  // Inject a click action that causes a navigation. However, the navigation
  // blocks on start so the action doesn't finish; it should block on page
  // stabilization because of the navigation.
  TestNavigationManager navigation_manager(web_contents(), next_url);
  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*main_frame(), link.value());
  ActResultFuture act_result;
  actor_task().Act(ToRequestList(action), act_result.GetCallback());
  ASSERT_TRUE(navigation_manager.WaitForRequestStart());
  ASSERT_EQ(actor_task().GetState(), ActorTask::State::kActing);

  // The action should be blocked on the in-progress navigation.
  // Put the task into a state where it's waiting on a user action.
  actor_task().Interrupt();
  EXPECT_EQ(actor_task().GetState(), ActorTask::State::kWaitingOnUser);

  TinyWait();
  EXPECT_FALSE(act_result.IsReady());
  EXPECT_FALSE(tool_invoked_future.IsReady());

  // Now unblock the navigation. This should allow the click action to complete;
  // however, because the task is waiting on a user action it shouldn't appear
  // to complete yet.
  ASSERT_TRUE(navigation_manager.WaitForNavigationFinished());
  ASSERT_TRUE(tool_invoked_future.Wait());

  // Ensure the execution engine doesn't consider the tool invocation to be
  // complete since the actor task is paused. This also means the ActorTask::Act
  // callback isn't replied to.
  TinyWait();
  EXPECT_EQ(actor_task().GetExecutionEngine().state(),
            ExecutionEngine::State::kToolInvoke);
  EXPECT_FALSE(act_result.IsReady());

  actor_task().GetExecutionEngine().FailCurrentTool(
      mojom::ActionResultCode::kNavigateCommittedErrorPage);

  // Uninterrupting the task should unblock everything to completion.
  base::test::TestFuture<void> completion_future;
  ExecutionEngineStateWaiter waiter(completion_future.GetCallback(),
                                    actor_task().GetExecutionEngine(),
                                    ExecutionEngine::State::kComplete);
  actor_task().Uninterrupt(ActorTask::State::kActing);
  ASSERT_TRUE(completion_future.Wait());
  ExpectErrorResult(act_result,
                    mojom::ActionResultCode::kNavigateCommittedErrorPage);
  EXPECT_EQ(actor_task().GetState(), ActorTask::State::kReflecting);
}

class ActorToolAgnosticBrowserTestWithCustomDelay
    : public ActorToolAgnosticBrowserTest {
 public:
  ActorToolAgnosticBrowserTestWithCustomDelay() {
    // Ensure tool doesn't finish before the tab is closed.
    feature_list_.InitWithFeaturesAndParameters(
        {{features::kGlicActor, {}},
         {features::kGlicActorPolicyControlExemption, {}},
         {kActorPageStability, {{kActorPageStabilityMinWait.name, "10000ms"}}}},
        {});
  }
  ~ActorToolAgnosticBrowserTestWithCustomDelay() override = default;

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Closing a tab before tool finishes should cancel callbacks and not crash.
IN_PROC_BROWSER_TEST_F(ActorToolAgnosticBrowserTestWithCustomDelay,
                       CloseTabBeforeToolFinishes) {
  actor::ActorTaskTabCloseConfirmDialog::SetSuppressForTesting(false);
  // Use a new tab so closing it later won't trigger destruction of browser
  // (needed for proper test teardown).
  AddBlankTabAndShow(browser());
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  std::optional<int> button_id =
      GetDOMNodeId(*main_frame(), "button#clickable");
  ASSERT_TRUE(button_id);

  ActResultFuture result;
  base::test::TestFuture<void> start_future;
  ExecutionEngineStateWaiter state_waiter(start_future.GetCallback(),
                                          actor_task().GetExecutionEngine(),
                                          ExecutionEngine::State::kToolInvoke);

  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*main_frame(), button_id.value());
  tabs::TabHandle tab_handle = action->GetActorSurfaceHandle().GetTabHandle();
  actor_task().Act(ToRequestList(action), result.GetCallback());

  // Wait until the tab has been associated with the task but before the tool
  // finishes invoking in ExecutionEngine.
  ASSERT_TRUE(start_future.Wait());
  ASSERT_EQ(actor_task().GetExecutionEngine().state(),
            ExecutionEngine::State::kToolInvoke);
  ASSERT_TRUE(actor_task().GetActorSurfaces().contains(
      ActorSurfaceHandle::From(tab_handle)));
  ASSERT_FALSE(result.IsReady());

  web_contents()->Close();

  // Wait for the confirmation dialog widget to appear.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return GetActorDialogWidget(UnloadController::From(browser())) != nullptr;
  }));
  views::Widget* dialog =
      GetActorDialogWidget(UnloadController::From(browser()));

  // Accept the dialog to allow the tab to close.
  dialog->widget_delegate()->AsDialogDelegate()->AcceptDialog();

  // ActorTask::OnActorSurfaceWillDetach will return kError before renderer tool
  // completes. The code is kTaskWentAway because removing a tab causes the task
  // to be stopped.
  ExpectErrorResult(result, mojom::ActionResultCode::kTaskWentAway);

  // Continue running so tool finish callback from ToolController can proceed
  // after WebContents closed, it should not crash.
  {
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, run_loop.QuitClosure(), base::Milliseconds(500));
    run_loop.Run();
  }
}

IN_PROC_BROWSER_TEST_F(ActorToolAgnosticBrowserTestWithCustomDelay,
                       RendererCrashesBeforeToolFinishes) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  std::optional<int> button_id =
      GetDOMNodeId(*main_frame(), "button#clickable");
  ASSERT_TRUE(button_id);

  base::test::TestFuture<void> tool_invoke_future;
  ExecutionEngineStateWaiter waiter(tool_invoke_future.GetCallback(),
                                    actor_task().GetExecutionEngine(),
                                    ExecutionEngine::State::kToolInvoke);
  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*main_frame(), button_id.value());
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ASSERT_TRUE(tool_invoke_future.Wait());

  // Crash the renderer.
  {
    content::RenderFrameHostWrapper crashed(
        web_contents()->GetPrimaryMainFrame());
    content::RenderProcessHostWatcher crashed_obs(
        crashed->GetProcess(),
        content::RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
    crashed->GetProcess()->Shutdown(content::RESULT_CODE_KILLED);
    crashed_obs.Wait();
    ASSERT_TRUE(crashed.WaitUntilRenderFrameDeleted());
    ASSERT_FALSE(crashed->IsRenderFrameLive());
    ASSERT_FALSE(crashed->GetView());
  }

  ExpectErrorResult(result, mojom::ActionResultCode::kRendererCrashed);

  // Finish the callback from ToolController. No crashes.
  {
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, run_loop.QuitClosure(), base::Milliseconds(500));
    run_loop.Run();
  }
}

}  // namespace
}  // namespace actor
