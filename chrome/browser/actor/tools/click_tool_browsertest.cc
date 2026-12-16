// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <sstream>
#include <string>
#include <string_view>
#include <tuple>

#include "base/strings/strcat.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/test_timeouts.h"
#include "base/values.h"
#include "chrome/browser/actor/actor_metrics.h"
#include "chrome/browser/actor/actor_tab_data.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/tools/click_tool_request.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/actor/actor_constants.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_render_frame.mojom.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/metrics/content/subprocess_metrics_provider.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/download_test_observer.h"
#include "content/public/test/hit_test_region_observer.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "pdf/buildflags.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "ui/gfx/geometry/rect.h"

using base::test::TestFuture;
using content::ChildFrameAt;
using content::EvalJs;
using content::ExecJs;
using content::GetDOMNodeId;
using content::NavigateIframeToURL;
using content::RenderFrameHost;

namespace actor {

namespace {

constexpr char kTargetCenterHitElementIdScript[] = R"JS(
  const target_rect =
      document.getElementById('target').getBoundingClientRect();
  const x = target_rect.left + target_rect.width / 2;
  const y = target_rect.top + target_rect.height / 2;
  document.elementFromPoint(x, y).id;
)JS";

mojom::ToolInvocationPtr MakeZeroAreaNormalClickInvocation(
    TaskId task_id,
    int target_id,
    mojom::ToolTargetPtr target,
    float device_scale_factor) {
  auto observed_target = mojom::ObservedToolTarget::New();
  observed_target->node_attribute =
      blink::mojom::AIPageContentAttributes::New();
  observed_target->node_attribute->dom_node_id = target_id;
  observed_target->node_attribute->geometry =
      blink::mojom::AIPageContentGeometry::New();
  auto& geometry = *observed_target->node_attribute->geometry;
  // Actor validation receives the repaired unioned bounds in widget pixels.
  // Current descendant client rects, not APC fragment boxes, provide the live
  // click point.
  const gfx::Rect observed_bounds = gfx::ScaleToEnclosingRect(
      gfx::Rect(50, 50, 210, 40), device_scale_factor);
  geometry.outer_bounding_box = observed_bounds;
  geometry.visible_bounding_box = observed_bounds;

  auto click = mojom::ClickAction::New();
  click->type = mojom::ClickType::kLeft;
  click->count = mojom::ClickCount::kSingle;

  auto invocation = mojom::ToolInvocation::New();
  invocation->task_id = task_id;
  invocation->action = mojom::ToolAction::NewClick(std::move(click));
  invocation->target = std::move(target);
  invocation->observed_target = std::move(observed_target);
  return invocation;
}

// This observer detects when WebContents receives notification of a user
// gesture having occurred, following a user input event targeted to
// a RenderWidgetHost under that WebContents.
class UserInteractionObserver : public content::WebContentsObserver {
 public:
  explicit UserInteractionObserver(content::WebContents* web_contents)
      : WebContentsObserver(web_contents) {}

  UserInteractionObserver(const UserInteractionObserver&) = delete;
  UserInteractionObserver& operator=(const UserInteractionObserver&) = delete;

  ~UserInteractionObserver() override {}

  // Retrieve the flag. There is no need to wait on a loop since
  // DidGetUserInteraction() should be called synchronously with the input
  // event processing in the browser process.
  bool WasUserInteractionReceived() { return user_interaction_received_; }

  void Reset() { user_interaction_received_ = false; }

 private:
  // WebContentsObserver
  void DidGetUserInteraction(const blink::WebInputEvent& event) override {
    user_interaction_received_ = true;
  }

  bool user_interaction_received_ = false;
};

class ActorClickToolBrowserTest : public ActorToolsTest {
 public:
  ActorClickToolBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {{::features::kGlicActor, {}},
         {features::kGlicActorPolicyControlExemption, {}},
         {kActorClickDelay, {{kActorClickDelayParam.name, "200ms"}}},
         {features::kGlicActorRejectInteractionDisallowedTargets, {}}},
        /*disabled_features=*/{});
  }

  ~ActorClickToolBrowserTest() override = default;

  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

  void CacheDefaultModePageApc() {
    auto options = optimization_guide::DefaultAIPageContentOptions(
        /*on_critical_path=*/true);
    TestFuture<optimization_guide::AIPageContentResultOrError> future;
    optimization_guide::GetAIPageContent(web_contents(), std::move(options),
                                         future.GetCallback());
    optimization_guide::AIPageContentResultOrError result = future.Take();
    ASSERT_TRUE(result.has_value());
    auto* tab_data =
        ActorTabData::From(ActorSurfaceHandle::From(active_tab()->GetHandle()));
    ASSERT_NE(tab_data, nullptr);
    tab_data->DidObserveContent(result->proto, ApcSource::kGlic);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

class ActorClickToolInteractionDisallowedTargetFeatureDisabledTest
    : public ActorToolsTest {
 public:
  ActorClickToolInteractionDisallowedTargetFeatureDisabledTest() {
    feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {{::features::kGlicActor, {}},
         {features::kGlicActorPolicyControlExemption, {}},
         {kActorClickDelay, {{kActorClickDelayParam.name, "200ms"}}}},
        /*disabled_features=*/
        {features::kGlicActorRejectInteractionDisallowedTargets});
  }

  ~ActorClickToolInteractionDisallowedTargetFeatureDisabledTest() override =
      default;

  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Basic test to ensure sending a click to an element works.
IN_PROC_BROWSER_TEST_F(ActorClickToolBrowserTest, ClickTool_SentToElement) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  // Send a click to the document body.
  {
    std::optional<int> body_id = GetDOMNodeId(*main_frame(), "body");
    ASSERT_TRUE(body_id);

    std::unique_ptr<ToolRequest> action =
        MakeClickRequest(*main_frame(), body_id.value());
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);
    EXPECT_THAT(
        EvalJs(web_contents(), "mouse_event_log.join(',')").ExtractString(),
        testing::EndsWith(
            "mousemove[BODY#],mousedown[BODY#],mouseup[BODY#],click[BODY#]"));
  }

  ASSERT_TRUE(ExecJs(web_contents(), "mouse_event_log = []"));

  // Send a second click to the button.
  {
    std::optional<int> button_id =
        GetDOMNodeId(*main_frame(), "button#clickable");
    ASSERT_TRUE(button_id);

    std::unique_ptr<ToolRequest> action =
        MakeClickRequest(*main_frame(), button_id.value());
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);
    EXPECT_THAT(
        EvalJs(web_contents(), "mouse_event_log.join(',')").ExtractString(),
        testing::EndsWith(
            "mousemove[BUTTON#clickable],mousedown[BUTTON#clickable],"
            "mouseup[BUTTON#clickable],click[BUTTON#clickable]"));

    // Ensure the button's event handler was invoked.
    EXPECT_EQ(true, EvalJs(web_contents(), "button_clicked"));
  }
}

// Ensure mouse event modifiers (e.g. event.buttons) are set properly during
// mousedown and cleared during mouseup for left, right, and middle clicks.
IN_PROC_BROWSER_TEST_F(ActorClickToolBrowserTest, ClickTool_Modifiers) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  ASSERT_TRUE(ExecJs(web_contents(), R"JS(
    window.recorded_events = [];
    const recordEvent = (e) => {
      window.recorded_events.push({
        type: e.type,
        button: e.button,
        buttons: e.buttons,
      });
    };
    const button = document.getElementById('clickable');
    button.addEventListener('mousedown', recordEvent);
    button.addEventListener('mouseup', recordEvent);
  )JS"));

  std::optional<int> button_id =
      GetDOMNodeId(*main_frame(), "button#clickable");
  ASSERT_TRUE(button_id);

  // 1. Left click: mousedown has buttons=1, mouseup has buttons=0.
  {
    std::unique_ptr<ToolRequest> action =
        MakeClickRequest(*main_frame(), button_id.value());
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);

    content::EvalJsResult events_result =
        EvalJs(web_contents(), "window.recorded_events");
    const base::ListValue& events = events_result.ExtractList();
    ASSERT_EQ(events.size(), 2u);
    EXPECT_EQ("mousedown", *events[0].GetDict().FindString("type"));
    EXPECT_EQ(0, events[0].GetDict().FindInt("button").value_or(-1));
    EXPECT_EQ(1, events[0].GetDict().FindInt("buttons").value_or(-1));

    EXPECT_EQ("mouseup", *events[1].GetDict().FindString("type"));
    EXPECT_EQ(0, events[1].GetDict().FindInt("button").value_or(-1));
    EXPECT_EQ(0, events[1].GetDict().FindInt("buttons").value_or(-1));
  }

  // 2. Right click: mousedown has buttons=2, mouseup has buttons=0.
  {
    ASSERT_TRUE(ExecJs(web_contents(), "window.recorded_events = [];"));

    std::unique_ptr<ToolRequest> action = MakeClickRequest(
        *main_frame(), button_id.value(), mojom::ClickType::kRight);
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);

    content::EvalJsResult events_result =
        EvalJs(web_contents(), "window.recorded_events");
    const base::ListValue& events = events_result.ExtractList();
    ASSERT_EQ(events.size(), 2u);
    EXPECT_EQ("mousedown", *events[0].GetDict().FindString("type"));
    EXPECT_EQ(2, events[0].GetDict().FindInt("button").value_or(-1));
    EXPECT_EQ(2, events[0].GetDict().FindInt("buttons").value_or(-1));

    EXPECT_EQ("mouseup", *events[1].GetDict().FindString("type"));
    EXPECT_EQ(2, events[1].GetDict().FindInt("button").value_or(-1));
    EXPECT_EQ(0, events[1].GetDict().FindInt("buttons").value_or(-1));
  }

  // 3. Middle click: mousedown has buttons=4, mouseup has buttons=0.
  {
    ASSERT_TRUE(ExecJs(web_contents(), "window.recorded_events = [];"));

    std::unique_ptr<ToolRequest> action = MakeClickRequest(
        *main_frame(), button_id.value(), mojom::ClickType::kMiddle);
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);

    content::EvalJsResult events_result =
        EvalJs(web_contents(), "window.recorded_events");
    const base::ListValue& events = events_result.ExtractList();
    ASSERT_EQ(events.size(), 2u);
    EXPECT_EQ("mousedown", *events[0].GetDict().FindString("type"));
    EXPECT_EQ(1, events[0].GetDict().FindInt("button").value_or(-1));
    EXPECT_EQ(4, events[0].GetDict().FindInt("buttons").value_or(-1));

    EXPECT_EQ("mouseup", *events[1].GetDict().FindString("type"));
    EXPECT_EQ(1, events[1].GetDict().FindInt("button").value_or(-1));
    EXPECT_EQ(0, events[1].GetDict().FindInt("buttons").value_or(-1));
  }
}

// Ensure mouse events (mousemove, mousedown, mouseup) have their screen
// coordinates (screenX, screenY) populated.
IN_PROC_BROWSER_TEST_F(ActorClickToolBrowserTest, ClickTool_ScreenPosition) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  ASSERT_TRUE(ExecJs(web_contents(), R"JS(
    window.screen_positions = [];
    const recordPosition = (e) => {
      window.screen_positions.push({
        type: e.type,
        screenX: e.screenX,
        screenY: e.screenY,
      });
    };
    const button = document.getElementById('clickable');
    button.addEventListener('mousemove', recordPosition);
    button.addEventListener('mousedown', recordPosition);
    button.addEventListener('mouseup', recordPosition);
  )JS"));

  std::optional<int> button_id =
      GetDOMNodeId(*main_frame(), "button#clickable");
  ASSERT_TRUE(button_id);

  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*main_frame(), button_id.value());
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  content::EvalJsResult positions_result =
      EvalJs(web_contents(), "window.screen_positions");
  const base::ListValue& positions = positions_result.ExtractList();
  EXPECT_GE(positions.size(), 2u);

  for (const base::Value& pos : positions) {
    EXPECT_GT(pos.GetDict().FindInt("screenX").value_or(0), 0);
    EXPECT_GT(pos.GetDict().FindInt("screenY").value_or(0), 0);
  }
}

// Sending a click to an element that doesn't exist fails.
IN_PROC_BROWSER_TEST_F(ActorClickToolBrowserTest,
                       ClickTool_NonExistentElement) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  // Use a random node id that doesn't exist.
  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*main_frame(), kNonExistentContentNodeId);
  ActResultFuture result_fail;
  actor_task().Act(ToRequestList(action), result_fail.GetCallback());
  // The node id doesn't exist so the tool will return false.
  ExpectErrorResult(result_fail, mojom::ActionResultCode::kInvalidDomNodeId);

  // The page should not have received any click events.
  EXPECT_THAT(
      EvalJs(web_contents(), "mouse_event_log.join(',')").ExtractString(),
      testing::Not(testing::HasSubstr("mousedown")));
}

// Middle-clicking a link opens the destination in a new background tab (since
// `ClickType::kMiddle` implies `RequiresOpeningWebContents()`) and leaves the
// source tab active.
IN_PROC_BROWSER_TEST_F(ActorClickToolBrowserTest,
                       ClickTool_MiddleClickOpensLinkInBackgroundTab) {
  const GURL source_url =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html");
  const GURL dest_url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), source_url));
  ASSERT_TRUE(ExecJs(web_contents(), content::JsReplace(R"JS(
    const link = document.createElement('a');
    link.id = 'link';
    link.href = $1;
    link.textContent = 'Open link';
    link.style.cssText = 'display:inline-block; padding:20px;';
    document.body.appendChild(link);
  )JS",
                                                        dest_url)));

  tabs::TabInterface* source_tab = active_tab();
  ASSERT_EQ(tab_list()->GetTabCount(), 1);
  std::optional<int> link_id = GetDOMNodeId(*main_frame(), "a#link");
  ASSERT_TRUE(link_id);

  const std::string document_identifier =
      optimization_guide::DocumentIdentifierUserData::
          GetOrCreateForCurrentDocument(main_frame())
              ->serialized_token();
  std::unique_ptr<ToolRequest> action = std::make_unique<ClickToolRequest>(
      ActorSurfaceHandle::From(source_tab->GetHandle()),
      DomNode{.node_id = *link_id, .document_identifier = document_identifier},
      mojom::ClickType::kMiddle, mojom::ClickCount::kSingle);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return tab_list()->GetTabCount() == 2; }));
  tabs::TabInterface* new_tab = tab_list()->GetTab(0) == source_tab
                                    ? tab_list()->GetTab(1)
                                    : tab_list()->GetTab(0);
  ASSERT_NE(new_tab, nullptr);
  ASSERT_TRUE(content::WaitForLoadStop(new_tab->GetContents()));

  EXPECT_EQ(tab_list()->GetActiveTab(), source_tab);
  EXPECT_EQ(source_tab->GetContents()->GetLastCommittedURL(), source_url);
  EXPECT_EQ(new_tab->GetContents()->GetLastCommittedURL(), dest_url);
  EXPECT_FALSE(actor_task().IsActingOnActorSurface(
      ActorSurfaceHandle::From(new_tab->GetHandle())));
}

// Double middle-clicking is rejected with kArgumentsInvalid both on the
// browser side (`ClickToolRequest::CreateTool()`) and in renderer validation
// (`ClickTool::Validate()`).
IN_PROC_BROWSER_TEST_F(ActorClickToolBrowserTest,
                       ClickTool_MiddleClickRejectsDoubleClick) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  std::optional<int> button_id =
      GetDOMNodeId(*main_frame(), "button#clickable");
  ASSERT_TRUE(button_id);

  const std::string document_identifier =
      optimization_guide::DocumentIdentifierUserData::
          GetOrCreateForCurrentDocument(main_frame())
              ->serialized_token();
  std::unique_ptr<ToolRequest> action = std::make_unique<ClickToolRequest>(
      ActorSurfaceHandle::From(active_tab()->GetHandle()),
      DomNode{.node_id = *button_id,
              .document_identifier = document_identifier},
      mojom::ClickType::kMiddle, mojom::ClickCount::kDouble);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kArgumentsInvalid);

  // Also verify renderer-side defense in depth when invoked directly over IPC.
  auto click = mojom::ClickAction::New();
  click->type = mojom::ClickType::kMiddle;
  click->count = mojom::ClickCount::kDouble;

  auto invocation = mojom::ToolInvocation::New();
  invocation->task_id = actor_task().id();
  invocation->action = mojom::ToolAction::NewClick(std::move(click));
  invocation->target = mojom::ToolTarget::NewDomNodeId(*button_id);

  mojo::AssociatedRemote<chrome::mojom::ChromeRenderFrame> chrome_render_frame;
  main_frame()->GetRemoteAssociatedInterfaces()->GetInterface(
      &chrome_render_frame);

  TestFuture<mojom::InitializeToolResultPtr> initialize_future;
  chrome_render_frame->InitializeTool(std::move(invocation),
                                      initialize_future.GetCallback());
  mojom::InitializeToolResultPtr initialize_result = initialize_future.Take();
  ASSERT_TRUE(initialize_result->is_error_result());
  EXPECT_EQ(initialize_result->get_error_result()->code,
            mojom::ActionResultCode::kArgumentsInvalid);
}

// Sending a click to a disabled element should fail without dispatching events.
IN_PROC_BROWSER_TEST_F(ActorClickToolBrowserTest, ClickTool_DisabledElement) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  std::optional<int> button_id = GetDOMNodeId(*main_frame(), "button#disabled");
  ASSERT_TRUE(button_id);

  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*main_frame(), button_id.value());
  ActResultFuture result_fail;
  actor_task().Act(ToRequestList(action), result_fail.GetCallback());
  ExpectElementDisabledResultWithReason(result_fail, "disabled");

  // The page should not have received any click events.
  EXPECT_THAT(
      EvalJs(web_contents(), "mouse_event_log.join(',')").ExtractString(),
      testing::Not(testing::HasSubstr("mousedown")));
}

IN_PROC_BROWSER_TEST_F(ActorClickToolBrowserTest,
                       ClickTool_DisabledCoordinateTextFailsValidation) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  // Aim at the button text because coordinate hit testing may return that text
  // node instead of the disabled <button> element.
  gfx::Point click_point = gfx::ToFlooredPoint(
      GetCenterCoordinatesOfElementWithId(web_contents(), "disabled"));

  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*active_tab(), click_point);
  ActResultFuture result_fail;
  actor_task().Act(ToRequestList(action), result_fail.GetCallback());
  ExpectErrorResult(result_fail, mojom::ActionResultCode::kElementDisabled);

  // Actor validation should stop before Blink sees trusted mouse events.
  EXPECT_THAT(
      EvalJs(web_contents(), "mouse_event_log.join(',')").ExtractString(),
      testing::Not(testing::HasSubstr("mousedown")));
}

IN_PROC_BROWSER_TEST_F(
    ActorClickToolBrowserTest,
    ClickTool_DisabledFieldsetNonFormControlTargetsStillClick) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  ASSERT_TRUE(ExecJs(web_contents(), R"JS(
    document.body.innerHTML = `
      <fieldset id="disabled-fieldset" disabled>
        <legend><div id="legend-action">Legend action</div></legend>
        <div id="non-form-control-action">Non-form-control action</div>
        <input id="disabled-input" value="still disabled">
      </fieldset>`;
    mouse_event_log = [];
    legend_clicked = false;
    non_form_control_clicked = false;
    input_clicked = false;
    document.getElementById('legend-action').addEventListener('click', () => {
      legend_clicked = true;
    });
    document.getElementById('non-form-control-action')
        .addEventListener('click', () => {
      non_form_control_clicked = true;
    });
    document.getElementById('disabled-input').addEventListener('click', () => {
      input_clicked = true;
    });
  )JS"));

  struct ClickableDescendant {
    const char* selector;
    const char* clicked_flag;
  };
  const ClickableDescendant clickable_descendants[] = {
      {
          // The first legend is exempt from disabled fieldset inheritance.
          "#legend-action",
          "legend_clicked",
      },
      {
          // Disabled fieldsets only disable descendant form controls. Custom
          // clickable content still receives normal trusted click events.
          "#non-form-control-action",
          "non_form_control_clicked",
      },
  };

  for (const ClickableDescendant& descendant : clickable_descendants) {
    SCOPED_TRACE(descendant.selector);
    ASSERT_TRUE(ExecJs(web_contents(), "mouse_event_log = []"));

    std::optional<int> target_id =
        GetDOMNodeId(*main_frame(), descendant.selector);
    ASSERT_TRUE(target_id);

    std::unique_ptr<ToolRequest> action =
        MakeClickRequest(*main_frame(), target_id.value());
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);

    EXPECT_EQ(true, EvalJs(web_contents(), descendant.clicked_flag));
    EXPECT_THAT(
        EvalJs(web_contents(), "mouse_event_log.join(',')").ExtractString(),
        testing::HasSubstr("mousedown"));
  }

  ASSERT_TRUE(ExecJs(web_contents(), "mouse_event_log = []"));
  std::optional<int> input_id = GetDOMNodeId(*main_frame(), "#disabled-input");
  ASSERT_TRUE(input_id);

  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*main_frame(), input_id.value());
  ActResultFuture result_fail;
  actor_task().Act(ToRequestList(action), result_fail.GetCallback());
  ExpectErrorResult(result_fail, mojom::ActionResultCode::kElementDisabled);

  // The disabled fieldset still blocks real form controls under it.
  EXPECT_EQ(false, EvalJs(web_contents(), "input_clicked"));
  EXPECT_THAT(
      EvalJs(web_contents(), "mouse_event_log.join(',')").ExtractString(),
      testing::Not(testing::HasSubstr("mousedown")));
}

IN_PROC_BROWSER_TEST_F(
    ActorClickToolBrowserTest,
    ClickTool_InteractionDisallowedDomNodeTargetsDoNotClick) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  ASSERT_TRUE(ExecJs(web_contents(), R"JS(
    const wrapper = document.createElement('div');
    wrapper.inert = true;
    const button = document.getElementById('clickable');
    button.parentNode.insertBefore(wrapper, button);
    wrapper.appendChild(button);
    mouse_event_log = [];
    button_clicked = false;
    button_click_count = null;
  )JS"));

  std::optional<int> node_id = GetDOMNodeId(*main_frame(), "button#clickable");
  ASSERT_TRUE(node_id);

  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*main_frame(), node_id.value());
  ActResultFuture result_fail;
  actor_task().Act(ToRequestList(action), result_fail.GetCallback());
  ExpectElementDisabledResultWithReason(result_fail, "inert");

  // Validation must stop before the page sees trusted mouse events.
  EXPECT_THAT(
      EvalJs(web_contents(), "mouse_event_log.join(',')").ExtractString(),
      testing::Not(testing::HasSubstr("mousedown")));
  EXPECT_EQ(false, EvalJs(web_contents(), "button_clicked"));
}

IN_PROC_BROWSER_TEST_F(ActorClickToolBrowserTest,
                       ClickTool_AriaDisabledAncestorStillClicksDescendant) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  ASSERT_TRUE(ExecJs(web_contents(), R"(
    const button = document.getElementById('clickable');
    const disabled_root = document.createElement('div');
    disabled_root.id = 'disabled-root';
    disabled_root.ariaDisabled = true;
    button.parentNode.insertBefore(disabled_root, button);
    disabled_root.appendChild(button);
    button.textContent = 'Aria disabled subtree button';
  )"));

  ASSERT_TRUE(ExecJs(web_contents(),
                     "mouse_event_log = [];"
                     "button_clicked = false;"
                     "button_click_count = null;"));

  std::optional<int> button_id =
      GetDOMNodeId(*main_frame(), "button#clickable");
  ASSERT_TRUE(button_id);

  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*main_frame(), button_id.value());
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_THAT(
      EvalJs(web_contents(), "mouse_event_log.join(',')").ExtractString(),
      testing::HasSubstr("mousedown[BUTTON#clickable]"));
  EXPECT_EQ(true, EvalJs(web_contents(), "button_clicked"));
}

// Sending a click to an element that's not in the viewport should cause it to
// first be scrolled into view then clicked.
IN_PROC_BROWSER_TEST_F(ActorClickToolBrowserTest, ClickTool_OffscreenElement) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  // Page starts unscrolled
  ASSERT_EQ(0, EvalJs(web_contents(), "window.scrollY"));

  std::optional<int> button_id =
      GetDOMNodeId(*main_frame(), "button#offscreen");
  ASSERT_TRUE(button_id);

  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*main_frame(), button_id.value());
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  // Page is now scrolled.
  ASSERT_GT(EvalJs(web_contents(), "window.scrollY"), 0);
  // The page should not have received any events.
  EXPECT_THAT(
      EvalJs(web_contents(), "mouse_event_log.join(',')").ExtractString(),
      testing::EndsWith(
          "mousemove[BUTTON#offscreen],mousedown[BUTTON#offscreen],"
          "mouseup[BUTTON#offscreen],click[BUTTON#offscreen]"));
}

// Sending a click to an element that's not in the viewport should cause it to
// first be scrolled into view then clicked.
IN_PROC_BROWSER_TEST_F(ActorClickToolBrowserTest,
                       ClickTool_OffscreenHiddenElement) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/oov_elements.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  for (const char* selector :
       {"#detailButton", "#hiddenButton", "#autoButton"}) {
    SCOPED_TRACE(selector);
    // Starts unscrolled
    ASSERT_TRUE(EvalJs(web_contents(), "window.scroll(0,0)").is_ok());

    std::optional<int> button_id = GetDOMNodeId(*main_frame(), selector);
    ASSERT_TRUE(button_id);

    std::unique_ptr<ToolRequest> action =
        MakeClickRequest(*main_frame(), button_id.value());
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);

    // Page is now scrolled.
    EXPECT_GT(EvalJs(web_contents(), "window.scrollY"), 0);
  }
}

// Ensure clicks can be sent to elements that are only partially onscreen.
IN_PROC_BROWSER_TEST_F(ActorClickToolBrowserTest, ClickTool_ClippedElements) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/click_with_overflow_clip.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  std::vector<std::string> test_cases = {
      "offscreenButton", "overflowHiddenButton", "overflowScrollButton"};

  for (auto button : test_cases) {
    SCOPED_TRACE(testing::Message() << "WHILE TESTING: " << button);
    std::optional<int> button_id =
        GetDOMNodeId(*main_frame(), base::StrCat({"#", button}));
    ASSERT_TRUE(button_id);

    std::unique_ptr<ToolRequest> action =
        MakeClickRequest(*main_frame(), button_id.value());
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);
    EXPECT_EQ(button, EvalJs(web_contents(), "clicked_button"));

    ASSERT_TRUE(ExecJs(web_contents(), "clicked_button = ''"));
  }
}

// Ensure clicks can be sent to a coordinate onscreen.
IN_PROC_BROWSER_TEST_F(ActorClickToolBrowserTest, ClickTool_SentToCoordinate) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  // Send a click to a (0,0) coordinate inside the document.
  {
    std::unique_ptr<ToolRequest> action =
        MakeClickRequest(*active_tab(), gfx::Point(0, 0));
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);
    EXPECT_THAT(
        EvalJs(web_contents(), "mouse_event_log.join(',')").ExtractString(),
        testing::EndsWith(
            "mousemove[HTML#],mousedown[HTML#],mouseup[HTML#],click[HTML#]"));
  }

  ASSERT_TRUE(ExecJs(web_contents(), "mouse_event_log = []"));
  ASSERT_TRUE(ExecJs(web_contents(),
                     "document.getElementById('clickable').ariaDisabled = "
                     "true"));

  // Coordinate clicks use normal DOM-event behavior and skip ARIA checks.
  {
    gfx::Point click_point = gfx::ToFlooredPoint(
        GetCenterCoordinatesOfElementWithId(web_contents(), "clickable"));

    std::unique_ptr<ToolRequest> action =
        MakeClickRequest(*active_tab(), click_point);
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);
    EXPECT_THAT(
        EvalJs(web_contents(), "mouse_event_log.join(',')").ExtractString(),
        testing::EndsWith(
            "mousemove[BUTTON#clickable],mousedown[BUTTON#clickable],"
            "mouseup[BUTTON#clickable],click[BUTTON#clickable]"));

    // Ensure the button's event handler was invoked.
    EXPECT_EQ(true, EvalJs(web_contents(), "button_clicked"));
  }
}

// Regression test for b/554167296: when a default-mode APC (which lacks
// actionable geometry needed for coordinate hit-testing) is cached in
// ActorTabData, coordinate-targeted clicks should still succeed when
// kGlicActorToctouValidation is disabled.
IN_PROC_BROWSER_TEST_F(ActorClickToolBrowserTest,
                       ClickTool_SentToCoordinateWithDefaultModeApc) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  ASSERT_NO_FATAL_FAILURE(CacheDefaultModePageApc());

  gfx::Point click_point = gfx::ToFlooredPoint(
      GetCenterCoordinatesOfElementWithId(web_contents(), "clickable"));
  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*active_tab(), click_point);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);
  EXPECT_EQ(true, EvalJs(web_contents(), "button_clicked"));
}

// Sending a click to a coordinate not in the viewport should fail without
// dispatching events.
IN_PROC_BROWSER_TEST_F(ActorClickToolBrowserTest,
                       ClickTool_SentToCoordinateOffScreen) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  // Send a click to a negative coordinate offscreen.
  {
    gfx::Point negative_offscreen = {-1, 0};
    std::unique_ptr<ToolRequest> action =
        MakeClickRequest(*active_tab(), negative_offscreen);
    ActResultFuture result_fail;
    actor_task().Act(ToRequestList(action), result_fail.GetCallback());
    ExpectErrorResult(result_fail,
                      mojom::ActionResultCode::kCoordinatesOutOfBounds);

    // The page should not have received any click events.
    EXPECT_THAT(
        EvalJs(web_contents(), "mouse_event_log.join(',')").ExtractString(),
        testing::Not(testing::HasSubstr("mousedown")));
  }

  // Send a click to a positive coordinate offscreen.
  {
    gfx::Point positive_offscreen = gfx::ToFlooredPoint(
        GetCenterCoordinatesOfElementWithId(web_contents(), "offscreen"));
    std::unique_ptr<ToolRequest> action =
        MakeClickRequest(*active_tab(), positive_offscreen);
    ActResultFuture result_fail;
    actor_task().Act(ToRequestList(action), result_fail.GetCallback());
    ExpectErrorResult(result_fail,
                      mojom::ActionResultCode::kCoordinatesOutOfBounds);
    // The page should not have received any click events.
    EXPECT_THAT(
        EvalJs(web_contents(), "mouse_event_log.join(',')").ExtractString(),
        testing::Not(testing::HasSubstr("mousedown")));
  }
}

// Ensure click is using viewport coordinate.
IN_PROC_BROWSER_TEST_F(ActorClickToolBrowserTest,
                       ClickTool_ViewportCoordinate) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  // Scroll the window by 100vh so #offscreen button is in viewport.
  ASSERT_TRUE(ExecJs(web_contents(), "window.scrollBy(0, window.innerHeight)"));

  // Send a click to button's viewport coordinate.
  {
    gfx::Point click_point = gfx::ToFlooredPoint(
        GetCenterCoordinatesOfElementWithId(web_contents(), "offscreen"));

    std::unique_ptr<ToolRequest> action =
        MakeClickRequest(*active_tab(), click_point);
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);
    EXPECT_THAT(
        EvalJs(web_contents(), "mouse_event_log.join(',')").ExtractString(),
        testing::EndsWith(
            "mousemove[BUTTON#offscreen],mousedown[BUTTON#offscreen],"
            "mouseup[BUTTON#offscreen],click[BUTTON#offscreen]"));

    // Ensure the button's event handler was invoked.
    EXPECT_EQ(true, EvalJs(web_contents(), "offscreen_button_clicked"));
  }
}

// Ensure click works correctly when clicking on a cross process iframe using a
// DomNodeId
IN_PROC_BROWSER_TEST_F(ActorClickToolBrowserTest,
                       ClickTool_Subframe_DomNodeId) {
  // This test only applies if cross-origin frames are put into separate
  // processes.
  if (!content::AreAllSitesIsolatedForTesting()) {
    GTEST_SKIP();
  }

  const GURL url = embedded_https_test_server().GetURL(
      "foo.com", "/actor/positioned_iframe.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  const GURL subframe_url = embedded_https_test_server().GetURL(
      "bar.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(NavigateIframeToURL(web_contents(), "iframe", subframe_url));

  RenderFrameHost* subframe =
      ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(subframe);
  ASSERT_TRUE(subframe->IsCrossProcessSubframe());

  // Send a click to the button in the subframe.
  std::optional<int> button_id = GetDOMNodeId(*subframe, "button#clickable");
  ASSERT_TRUE(button_id);
  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*subframe, button_id.value());

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  // Ensure the button's event handler was invoked.
  EXPECT_EQ(true, EvalJs(subframe, "button_clicked"));
}

// Reject DOM node ID clicks targeting a same-origin iframe owner element.
IN_PROC_BROWSER_TEST_F(ActorClickToolBrowserTest,
                       ClickTool_RejectsSameOriginIframeOwner_DomNodeId) {
  const GURL url = embedded_https_test_server().GetURL(
      "foo.com", "/actor/positioned_iframe.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  const GURL subframe_url = embedded_https_test_server().GetURL(
      "foo.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(NavigateIframeToURL(web_contents(), "iframe", subframe_url));

  RenderFrameHost* subframe =
      ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(subframe);

  std::optional<int> iframe_id = GetDOMNodeId(*main_frame(), "iframe#iframe");
  ASSERT_TRUE(iframe_id);
  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*main_frame(), iframe_id.value());

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kClickTargetIsFrameOwner);
  EXPECT_EQ(false, EvalJs(subframe, "button_clicked"));
  EXPECT_EQ("", EvalJs(subframe, "mouse_event_log.join(',')"));
}

// Reject DOM node ID clicks targeting a cross-origin iframe owner element.
IN_PROC_BROWSER_TEST_F(ActorClickToolBrowserTest,
                       ClickTool_RejectsCrossOriginIframeOwner_DomNodeId) {
  const GURL url = embedded_https_test_server().GetURL(
      "foo.com", "/actor/positioned_iframe.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  const GURL subframe_url = embedded_https_test_server().GetURL(
      "bar.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(NavigateIframeToURL(web_contents(), "iframe", subframe_url));

  RenderFrameHost* subframe =
      ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(subframe);
  if (content::AreAllSitesIsolatedForTesting()) {
    ASSERT_TRUE(subframe->IsCrossProcessSubframe());
  }

  std::optional<int> iframe_id = GetDOMNodeId(*main_frame(), "iframe#iframe");
  ASSERT_TRUE(iframe_id);
  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*main_frame(), iframe_id.value());

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kClickTargetIsFrameOwner);
  EXPECT_EQ(false, EvalJs(subframe, "button_clicked"));
  EXPECT_EQ("", EvalJs(subframe, "mouse_event_log.join(',')"));
}

// Ensure that page tools (click is arbitrary here) correctly add the acted on
// tab to the task's tab set.
IN_PROC_BROWSER_TEST_F(ActorClickToolBrowserTest,
                       ClickTool_RecordActingOnTask) {
  ASSERT_TRUE(actor_task().GetActorSurfaces().empty());

  // Send a click to the document body.
  std::optional<int> body_id = GetDOMNodeId(*main_frame(), "body");
  ASSERT_TRUE(body_id);

  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*main_frame(), body_id.value());
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  EXPECT_TRUE(actor_task().GetActorSurfaces().contains(
      ActorSurfaceHandle::From(active_tab()->GetHandle())));
}

IN_PROC_BROWSER_TEST_F(ActorClickToolBrowserTest, ClickTool_Delay) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  std::optional<int> body_id = GetDOMNodeId(*main_frame(), "body");
  ASSERT_TRUE(body_id);

  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*main_frame(), body_id.value());
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  const double mousedown_timestamp = EvalJs(main_frame(), R"(
        let index = mouse_event_log.findIndex(
          (entry) => entry.startsWith('mousedown'));
        mouse_event_timestamps[index]
      )")
                                         .ExtractDouble();
  const double mouseup_timestamp = EvalJs(main_frame(), R"(
        let index = mouse_event_log.findIndex(
          (entry) => entry.startsWith('mouseup'));
        mouse_event_timestamps[index]
      )")
                                       .ExtractDouble();
  const base::TimeDelta delta =
      base::Milliseconds(mouseup_timestamp - mousedown_timestamp);

  EXPECT_GE(delta, kActorClickDelayParam.Get());
}

IN_PROC_BROWSER_TEST_F(ActorClickToolBrowserTest, UserInteractionTriggered) {
  const GURL start_url =
      embedded_https_test_server().GetURL("example.com", "/actor/blank.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));

  UserInteractionObserver observer(web_contents());

  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*active_tab(), gfx::Point(1, 1));

  ASSERT_FALSE(observer.WasUserInteractionReceived());

  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  ASSERT_TRUE(observer.WasUserInteractionReceived());
}

// Test that we can dispatch a click to a checkbox that's entirely overlaid by
// a pseudo element in its associated label.
IN_PROC_BROWSER_TEST_F(ActorClickToolBrowserTest, CheckboxOverlayedByPseudo) {
  const GURL start_url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), start_url));

  std::optional<int> checkbox_id =
      GetDOMNodeId(*main_frame(), "#checkboxPseudo");
  ASSERT_TRUE(checkbox_id);

  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*main_frame(), checkbox_id.value());
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);
}

IN_PROC_BROWSER_TEST_F(ActorClickToolBrowserTest,
                       ClickTool_OccludedByFixedContainer) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/click_occluded_by_fixed.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  std::optional<int> target_id = GetDOMNodeId(*main_frame(), "#target");
  ASSERT_TRUE(target_id);

  // 1. Try to click target while it is occluded.
  {
    std::unique_ptr<ToolRequest> action =
        MakeClickRequest(*main_frame(), target_id.value());
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());

    // The tool itself might succeed (because validation is disabled by
    // default).
    ExpectOkResult(result);

    // But coordinate input should have hit the fixed container, not the target.
    EXPECT_THAT(EvalJs(web_contents(), "click_log.join(',')").ExtractString(),
                testing::HasSubstr("click[fixed-container]"));
  }

  // Reset log.
  ASSERT_TRUE(ExecJs(web_contents(), "click_log = []"));

  // 2. Scroll the page so that the target is no longer behind the fixed
  // container. Scroll down by 150px. Target visual y becomes 220 - 150 = 70px.
  // Fixed container is still at 200-300px.
  // Target is now fully visible and not occluded.
  ASSERT_TRUE(ExecJs(web_contents(), "window.scroll(0, 150)"));

  // Verify the test condition directly instead of depending on the exact
  // scroll offset reported by the platform. Some environments round the scroll
  // amount by a few pixels, but the important contract is that the target's
  // full visual rect is above the fixed panel's visual rect.
  ASSERT_EQ(true, EvalJs(web_contents(), R"JS(
    const target_rect =
        document.getElementById('target').getBoundingClientRect();
    const fixed_rect =
        document.getElementById('fixed-container').getBoundingClientRect();
    target_rect.bottom < fixed_rect.top;
  )JS"));

  // Try to click target again.
  {
    std::unique_ptr<ToolRequest> action =
        MakeClickRequest(*main_frame(), target_id.value());
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());

    ExpectOkResult(result);

    // Now coordinate input should have hit the target.
    EXPECT_THAT(EvalJs(web_contents(), "click_log.join(',')").ExtractString(),
                testing::HasSubstr("click[target]"));
  }
}

class ActorClickToolValidationBrowserTest : public ActorClickToolBrowserTest {
 public:
  ActorClickToolValidationBrowserTest() {
    validation_feature_list_.InitWithFeatures(
        {features::kGlicActorToctouValidation,
         features::kGlicActorOccludedDirectActivation},
        {});
  }

  void NavigateAndCaptureApc(const std::string& path) {
    const GURL url = embedded_https_test_server().GetURL("example.com", path);
    ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

    // Save APC so TOCTOU validation can find the action's target id in the last
    // page snapshot.
    GetPageApc();
  }

  static mojom::ObservedToolTargetPtr MakeBroadObservedTarget(int node_id) {
    auto observed_target = mojom::ObservedToolTarget::New();
    observed_target->node_attribute =
        blink::mojom::AIPageContentAttributes::New();
    observed_target->node_attribute->dom_node_id = node_id;
    observed_target->node_attribute->geometry =
        blink::mojom::AIPageContentGeometry::New();
    // These direct activation tests are about renderer-side validation, not
    // observed APC bounds. Use a broad synthetic APC box so validation reaches
    // the specific condition under test.
    observed_target->node_attribute->geometry->outer_bounding_box =
        gfx::Rect(0, 0, 10000, 10000);
    observed_target->node_attribute->geometry->visible_bounding_box =
        gfx::Rect(0, 0, 10000, 10000);
    return observed_target;
  }

  void ExpectDirectActivationClicksTarget(RenderFrameHost* frame = nullptr) {
    if (!frame) {
      frame = main_frame();
    }

    std::optional<int> target_id = GetDOMNodeId(*frame, "#target");
    ASSERT_TRUE(target_id);

    // Document the live geometry before the APC observation. The direct path is
    // only valid if the target's interaction point is really covered by the
    // test panel, so the test should fail early if fixture geometry changes.
    ASSERT_THAT(EvalJs(frame, kTargetCenterHitElementIdScript).ExtractString(),
                testing::AnyOf(testing::Eq("fixed-container"),
                               testing::Eq("panel-child")));

    // Direct activation still uses the normal TOCTOU contract for node-id
    // targets. The model would have learned the target id from a prior APC
    // observation, so the test records that observation before asking actor to
    // bypass the panel.
    GetPageApc();

    // The APC snapshot must not move this test out of the intended state.
    // Actor validates against the live DOM just before dispatch, so direct
    // activation should only be accepted while the panel is still on top.
    ASSERT_THAT(EvalJs(frame, kTargetCenterHitElementIdScript).ExtractString(),
                testing::AnyOf(testing::Eq("fixed-container"),
                               testing::Eq("panel-child")));

    std::unique_ptr<ToolRequest> action =
        MakeDirectElementActivationClickRequest(*frame, target_id.value());
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());

    // Direct activation is an explicit opt-in path for element-id targets that
    // are blocked by fixed or absolute panels. It should still pass validation
    // for the observed node, but it must not fail just because a coordinate hit
    // test would land on the overlay.
    ExpectOkResult(result);

    // Direct activation should dispatch the same basic pointer and mouse event
    // sequence to the target that Blink's accessibility activation path uses.
    EXPECT_THAT(
        EvalJs(frame, "click_log.join(',')").ExtractString(),
        testing::Eq("pointerdown[target],mousedown[target],pointerup[target],"
                    "mouseup[target],click[target]"));
  }

  void ExpectDirectActivationRejectedDuringRendererValidation(
      const std::string& path,
      mojom::ActionResultCode expected_code =
          mojom::ActionResultCode::kElementDisabled,
      bool expect_panel_hit = true) {
    const GURL url = embedded_https_test_server().GetURL("example.com", path);
    ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

    ExpectCurrentPageDirectActivationRejectedDuringRendererValidation(
        expected_code, expect_panel_hit);
  }

  void ExpectCurrentPageDirectActivationRejectedDuringRendererValidation(
      mojom::ActionResultCode expected_code,
      bool expect_panel_hit = true,
      std::string_view expected_message = {}) {
    std::optional<int> target_id = GetDOMNodeId(*main_frame(), "#target");
    ASSERT_TRUE(target_id);

    // Most cases keep an eligible panel as the live hit-test winner. Native
    // modal dialogs may instead make the outside page inert before hit testing
    // reaches the panel, which is also an author boundary we must respect.
    const std::string hit_element_id =
        EvalJs(web_contents(), kTargetCenterHitElementIdScript).ExtractString();
    if (expect_panel_hit) {
      ASSERT_THAT(hit_element_id, testing::AnyOf(testing::Eq("fixed-container"),
                                                 testing::Eq("panel-child")));
    } else {
      ASSERT_NE("target", hit_element_id);
    }

    auto observed_target = MakeBroadObservedTarget(target_id.value());

    auto click = mojom::ClickAction::New();
    click->type = mojom::ClickType::kLeftOnOccludedTarget;
    click->count = mojom::ClickCount::kSingle;

    auto invocation = mojom::ToolInvocation::New();
    invocation->task_id = actor_task().id();
    invocation->action = mojom::ToolAction::NewClick(std::move(click));
    invocation->target = mojom::ToolTarget::NewDomNodeId(target_id.value());
    invocation->observed_target = std::move(observed_target);

    mojo::AssociatedRemote<chrome::mojom::ChromeRenderFrame>
        chrome_render_frame;
    main_frame()->GetRemoteAssociatedInterfaces()->GetInterface(
        &chrome_render_frame);

    TestFuture<mojom::InitializeToolResultPtr> initialize_future;
    chrome_render_frame->InitializeTool(std::move(invocation),
                                        initialize_future.GetCallback());
    mojom::InitializeToolResultPtr initialize_result = initialize_future.Take();

    ASSERT_TRUE(initialize_result->is_error_result());
    const mojom::ActionResultPtr& error_result =
        initialize_result->get_error_result();
    EXPECT_EQ(expected_code, error_result->code);
    if (!expected_message.empty()) {
      EXPECT_EQ(expected_message, error_result->message);
    }
    EXPECT_FALSE(error_result->requires_page_stabilization);
    EXPECT_THAT(EvalJs(web_contents(), "click_log.join(',')").ExtractString(),
                testing::IsEmpty());
  }

  void InitializeDirectActivationToolForTesting(
      int target_id,
      mojo::AssociatedRemote<chrome::mojom::ChromeRenderFrame>*
          chrome_render_frame) {
    auto observed_target = MakeBroadObservedTarget(target_id);

    auto click = mojom::ClickAction::New();
    click->type = mojom::ClickType::kLeftOnOccludedTarget;
    click->count = mojom::ClickCount::kSingle;

    auto invocation = mojom::ToolInvocation::New();
    invocation->task_id = actor_task().id();
    invocation->action = mojom::ToolAction::NewClick(std::move(click));
    invocation->target = mojom::ToolTarget::NewDomNodeId(target_id);
    invocation->observed_target = std::move(observed_target);

    main_frame()->GetRemoteAssociatedInterfaces()->GetInterface(
        chrome_render_frame);

    TestFuture<mojom::InitializeToolResultPtr> initialize_future;
    (*chrome_render_frame)
        ->InitializeTool(std::move(invocation),
                         initialize_future.GetCallback());

    // These tests mutate the page after initialization. A setup failure here
    // means the test never reached the live execution-time revalidation path.
    ASSERT_TRUE(initialize_future.Get()->is_success_point());
  }

 private:
  base::test::ScopedFeatureList validation_feature_list_;
};

class ActorClickToolZeroAreaDomIdClicksBrowserTest
    : public ActorClickToolBrowserTest {
 public:
  ActorClickToolZeroAreaDomIdClicksBrowserTest() {
    validation_feature_list_.InitWithFeatures(
        {features::kGlicActorToctouValidation,
         features::kGlicActorDomIdClicksOnZeroAreaTargets},
        {});
  }

 private:
  base::test::ScopedFeatureList validation_feature_list_;
};

class ActorClickToolZeroAreaDomIdClicksDisabledBrowserTest
    : public ActorClickToolBrowserTest {
 public:
  ActorClickToolZeroAreaDomIdClicksDisabledBrowserTest() {
    validation_feature_list_.InitWithFeatures(
        {features::kGlicActorToctouValidation},
        {features::kGlicActorDomIdClicksOnZeroAreaTargets});
  }

 private:
  base::test::ScopedFeatureList validation_feature_list_;
};

class ActorClickToolOccludedDirectActivationDisabledBrowserTest
    : public ActorClickToolBrowserTest {
 public:
  ActorClickToolOccludedDirectActivationDisabledBrowserTest() {
    // Enable normal TOCTOU validation but leave the click-behind rollout gate
    // disabled. The option alone should not unlock the direct activation path.
    validation_feature_list_.InitWithFeatures(
        {features::kGlicActorToctouValidation},
        {features::kGlicActorOccludedDirectActivation});
  }

 private:
  base::test::ScopedFeatureList validation_feature_list_;
};

class ActorClickToolDirectActivationDisallowedFlagDisabledTest
    : public ActorClickToolInteractionDisallowedTargetFeatureDisabledTest {
 public:
  ActorClickToolDirectActivationDisallowedFlagDisabledTest() {
    // Keep click-behind enabled while the broader interaction-disallowed target
    // rejection rollout is disabled. Direct activation must still reject
    // author-blocked targets because it bypasses normal DOM hit testing.
    validation_feature_list_.InitWithFeatures(
        {features::kGlicActorToctouValidation,
         features::kGlicActorOccludedDirectActivation},
        {features::kGlicActorRejectInteractionDisallowedTargets});
  }

 private:
  base::test::ScopedFeatureList validation_feature_list_;
};

class ActorClickToolDirectActivationNoToctouBrowserTest
    : public ActorClickToolBrowserTest {
 public:
  ActorClickToolDirectActivationNoToctouBrowserTest() {
    // Keep the direct-activation feature enabled while normal TOCTOU validation
    // is disabled. Direct activation still requires APC observation because it
    // bypasses renderer hit testing.
    validation_feature_list_.InitWithFeatures(
        {features::kGlicActorOccludedDirectActivation},
        {features::kGlicActorToctouValidation});
  }

 private:
  base::test::ScopedFeatureList validation_feature_list_;
};

IN_PROC_BROWSER_TEST_F(ActorClickToolValidationBrowserTest,
                       ClickTool_OccludedByFixedContainer_FailsValidation) {
  NavigateAndCaptureApc("/actor/click_occluded_by_fixed.html");

  std::optional<int> target_id = GetDOMNodeId(*main_frame(), "#target");
  ASSERT_TRUE(target_id);

  // Try to click target while it is occluded.
  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*main_frame(), target_id.value());
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());

  // Validation should fail because the target is occluded by the fixed
  // container.
  ExpectErrorResult(
      result, mojom::ActionResultCode::kTargetNodeInteractionPointObscured);

  // The page should not have received any click events on the target.
  EXPECT_THAT(EvalJs(web_contents(), "click_log.join(',')").ExtractString(),
              testing::IsEmpty());
}

IN_PROC_BROWSER_TEST_F(ActorClickToolValidationBrowserTest,
                       ClickTool_DirectActivation_OccludedByFixedContainer) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/click_occluded_by_fixed.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  ExpectDirectActivationClicksTarget();
}

IN_PROC_BROWSER_TEST_F(
    ActorClickToolValidationBrowserTest,
    ClickTool_DirectActivation_OccludedWithModelessDialogAncestor) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com",
      "/actor/click_occluded_by_fixed.html?modeless_dialog_parent=1");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  // A non-modal dialog opened with show() is ordinary page structure. The
  // native modal barrier case is covered separately by showModal().
  ExpectDirectActivationClicksTarget();
}

IN_PROC_BROWSER_TEST_F(
    ActorClickToolOccludedDirectActivationDisabledBrowserTest,
    ClickTool_DirectActivation_RequiresFeatureEnabled) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/click_occluded_by_fixed.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  std::optional<int> target_id = GetDOMNodeId(*main_frame(), "#target");
  ASSERT_TRUE(target_id);

  // Observe the page before executing so the rejection is specifically about
  // the Chrome rollout gate, not missing APC target data.
  GetPageApc();

  std::unique_ptr<ToolRequest> action =
      MakeDirectElementActivationClickRequest(*main_frame(), target_id.value());
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());

  ExpectErrorResult(result, mojom::ActionResultCode::kArgumentsInvalid);
  EXPECT_THAT(EvalJs(web_contents(), "click_log.join(',')").ExtractString(),
              testing::IsEmpty());
}

IN_PROC_BROWSER_TEST_F(
    ActorClickToolDirectActivationNoToctouBrowserTest,
    ClickTool_DirectActivation_RequiresApcObservationWithoutToctou) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/click_occluded_by_fixed.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  std::optional<int> target_id = GetDOMNodeId(*main_frame(), "#target");
  ASSERT_TRUE(target_id);

  // The live page is in the only geometry state that direct activation may
  // bypass: the target center is covered by an eligible fixed panel.
  ASSERT_THAT(
      EvalJs(web_contents(), kTargetCenterHitElementIdScript).ExtractString(),
      testing::AnyOf(testing::Eq("fixed-container"),
                     testing::Eq("panel-child")));

  // Do not call GetPageApc(). A content node id is meaningful only when it
  // came from a prior APC snapshot, so the direct path must fail closed when
  // PageTool cannot attach observed target data to the renderer invocation.
  std::unique_ptr<ToolRequest> action =
      MakeDirectElementActivationClickRequest(*main_frame(), target_id.value());
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());

  ExpectErrorResult(result, mojom::ActionResultCode::kInvalidDomNodeId);
  EXPECT_THAT(EvalJs(web_contents(), "click_log.join(',')").ExtractString(),
              testing::IsEmpty());
}

IN_PROC_BROWSER_TEST_F(
    ActorClickToolValidationBrowserTest,
    ClickTool_DirectActivation_RejectsTargetsWithoutApcNodeId) {
  // Direct activation needs a non-root DOM node so it can find the target in
  // APC. Bad targets should return an argument error instead of crashing.
  const std::string document_identifier =
      optimization_guide::DocumentIdentifierUserData::
          GetOrCreateForCurrentDocument(main_frame())
              ->serialized_token();
  const PageTarget invalid_targets[] = {
      gfx::Point(10, 20),
      DomNode{.node_id = kRootElementDomNodeId,
              .document_identifier = document_identifier},
  };

  for (const PageTarget& target : invalid_targets) {
    SCOPED_TRACE(target.index());
    std::unique_ptr<ToolRequest> action = std::make_unique<ClickToolRequest>(
        ActorSurfaceHandle::From(active_tab()->GetHandle()), target,
        mojom::ClickType::kLeftOnOccludedTarget, mojom::ClickCount::kSingle);
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());

    ExpectErrorResult(result, mojom::ActionResultCode::kArgumentsInvalid);
  }
}

IN_PROC_BROWSER_TEST_F(ActorClickToolValidationBrowserTest,
                       ClickTool_DirectActivation_RequiresTargetInLastApc) {
  // Direct activation rejects a target added after APC was saved.
  NavigateAndCaptureApc("/actor/click_occluded_by_fixed.html");

  // Add the target after saving APC. It exists in the page, but not in the
  // saved snapshot.
  ASSERT_TRUE(ExecJs(web_contents(), R"JS(
    const late_target = document.createElement('div');
    late_target.id = 'late-target';
    late_target.style.cssText =
        'position:absolute; top:220px; left:70px; width:50px; height:50px;';
    document.body.appendChild(late_target);
    recordEvents('late-target');
  )JS"));

  std::optional<int> late_target_id =
      GetDOMNodeId(*main_frame(), "#late-target");
  ASSERT_TRUE(late_target_id);

  // Confirm that the new target is behind the fixed panel. This keeps the
  // request on the direct-activation path.
  ASSERT_THAT(EvalJs(web_contents(), R"JS(
    const target_rect =
        document.getElementById('late-target').getBoundingClientRect();
    const x = target_rect.left + target_rect.width / 2;
    const y = target_rect.top + target_rect.height / 2;
    document.elementFromPoint(x, y).id;
  )JS")
                  .ExtractString(),
              testing::Eq("fixed-container"));

  std::unique_ptr<ToolRequest> action = MakeDirectElementActivationClickRequest(
      *main_frame(), late_target_id.value());
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());

  const auto& action_results = result.Get();
  ASSERT_EQ(1u, action_results.size());
  const auto& act_result =
      action_results[0].tool_result.deprecated_action_result();
  ASSERT_TRUE(act_result);
  EXPECT_EQ(mojom::ActionResultCode::kInvalidDomNodeId, act_result->code)
      << ToDebugString(*act_result);
  EXPECT_EQ("The target was not found in the last APC snapshot.",
            act_result->message);
  EXPECT_THAT(EvalJs(web_contents(), "click_log.join(',')").ExtractString(),
              testing::IsEmpty());
}

IN_PROC_BROWSER_TEST_F(ActorClickToolValidationBrowserTest,
                       ClickTool_DirectActivation_RequiresApcGeometry) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/click_occluded_by_fixed.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  std::optional<int> target_id = GetDOMNodeId(*main_frame(), "#target");
  ASSERT_TRUE(target_id);

  // Keep the live page in the valid click-behind shape. This test should fail
  // only because the APC payload lacks geometry for the observed node.
  ASSERT_THAT(
      EvalJs(web_contents(), kTargetCenterHitElementIdScript).ExtractString(),
      testing::AnyOf(testing::Eq("fixed-container"),
                     testing::Eq("panel-child")));

  auto observed_target = mojom::ObservedToolTarget::New();
  observed_target->node_attribute =
      blink::mojom::AIPageContentAttributes::New();
  observed_target->node_attribute->dom_node_id = target_id.value();
  // Leave `geometry` unset. Direct activation uses APC geometry to prove the
  // request is tied to an observed page target before it bypasses hit testing.

  auto click = mojom::ClickAction::New();
  click->type = mojom::ClickType::kLeftOnOccludedTarget;
  click->count = mojom::ClickCount::kSingle;

  auto invocation = mojom::ToolInvocation::New();
  invocation->task_id = actor_task().id();
  invocation->action = mojom::ToolAction::NewClick(std::move(click));
  invocation->target = mojom::ToolTarget::NewDomNodeId(target_id.value());
  invocation->observed_target = std::move(observed_target);

  mojo::AssociatedRemote<chrome::mojom::ChromeRenderFrame> chrome_render_frame;
  main_frame()->GetRemoteAssociatedInterfaces()->GetInterface(
      &chrome_render_frame);

  TestFuture<mojom::InitializeToolResultPtr> initialize_future;
  chrome_render_frame->InitializeTool(std::move(invocation),
                                      initialize_future.GetCallback());
  mojom::InitializeToolResultPtr initialize_result = initialize_future.Take();

  ASSERT_TRUE(initialize_result->is_error_result());
  const mojom::ActionResultPtr& error_result =
      initialize_result->get_error_result();
  EXPECT_EQ(mojom::ActionResultCode::kArgumentsInvalid, error_result->code);
  EXPECT_FALSE(error_result->requires_page_stabilization);
  EXPECT_THAT(EvalJs(web_contents(), "click_log.join(',')").ExtractString(),
              testing::IsEmpty());
}

IN_PROC_BROWSER_TEST_F(
    ActorClickToolValidationBrowserTest,
    ClickTool_DirectActivation_FailsWhenLivePointLeavesObservedApcBounds) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/click_occluded_by_fixed.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  std::optional<int> target_id = GetDOMNodeId(*main_frame(), "#target");
  ASSERT_TRUE(target_id);

  // The live target is still in the valid click-behind shape. This test is
  // only about rejecting stale or mismatched APC geometry.
  ASSERT_THAT(
      EvalJs(web_contents(), kTargetCenterHitElementIdScript).ExtractString(),
      testing::AnyOf(testing::Eq("fixed-container"),
                     testing::Eq("panel-child")));

  auto observed_target = mojom::ObservedToolTarget::New();
  observed_target->node_attribute =
      blink::mojom::AIPageContentAttributes::New();
  observed_target->node_attribute->dom_node_id = target_id.value();
  observed_target->node_attribute->geometry =
      blink::mojom::AIPageContentGeometry::New();
  // Put the observed APC box far away from the live interaction point. Direct
  // activation must prove the request still matches the last APC snapshot.
  observed_target->node_attribute->geometry->outer_bounding_box =
      gfx::Rect(0, 0, 1, 1);
  observed_target->node_attribute->geometry->visible_bounding_box =
      gfx::Rect(0, 0, 1, 1);

  auto click = mojom::ClickAction::New();
  click->type = mojom::ClickType::kLeftOnOccludedTarget;
  click->count = mojom::ClickCount::kSingle;

  auto invocation = mojom::ToolInvocation::New();
  invocation->task_id = actor_task().id();
  invocation->action = mojom::ToolAction::NewClick(std::move(click));
  invocation->target = mojom::ToolTarget::NewDomNodeId(target_id.value());
  invocation->observed_target = std::move(observed_target);

  mojo::AssociatedRemote<chrome::mojom::ChromeRenderFrame> chrome_render_frame;
  main_frame()->GetRemoteAssociatedInterfaces()->GetInterface(
      &chrome_render_frame);

  TestFuture<mojom::InitializeToolResultPtr> initialize_future;
  chrome_render_frame->InitializeTool(std::move(invocation),
                                      initialize_future.GetCallback());
  mojom::InitializeToolResultPtr initialize_result = initialize_future.Take();

  ASSERT_TRUE(initialize_result->is_error_result());
  const mojom::ActionResultPtr& error_result =
      initialize_result->get_error_result();
  EXPECT_EQ(mojom::ActionResultCode::kFrameLocationChangedSinceObservation,
            error_result->code);
  EXPECT_FALSE(error_result->requires_page_stabilization);
  EXPECT_THAT(EvalJs(web_contents(), "click_log.join(',')").ExtractString(),
              testing::IsEmpty());
}

IN_PROC_BROWSER_TEST_F(ActorClickToolValidationBrowserTest,
                       ClickTool_ToctouAllowsSameProcessSubframe) {
  // TOCTOU validation accepts an observed target in a same-process iframe.
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/positioned_iframe.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  const GURL subframe_url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(NavigateIframeToURL(web_contents(), "iframe", subframe_url));

  RenderFrameHost* subframe =
      ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(subframe);
  ASSERT_FALSE(subframe->IsCrossProcessSubframe());

  // Record the subframe button in APC. Target-id validation should find it in
  // the last snapshot.
  GetPageApc();

  std::optional<int> button_id = GetDOMNodeIdFromLocalSubframe(
      *main_frame(), "#iframe", "button#clickable");
  ASSERT_TRUE(button_id);

  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*subframe, button_id.value());
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());

  ExpectOkResult(result);
  EXPECT_EQ(true, EvalJs(subframe, "button_clicked"));
}

IN_PROC_BROWSER_TEST_F(ActorClickToolValidationBrowserTest,
                       ClickTool_ToctouAllowsCrossProcessSubframe) {
  // TOCTOU validation accepts an observed target in a cross-process iframe.
  // This test needs the iframe to run in a separate renderer process.
  if (!content::AreAllSitesIsolatedForTesting()) {
    GTEST_SKIP();
  }

  const GURL url = embedded_https_test_server().GetURL(
      "foo.com", "/actor/positioned_iframe.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  const GURL subframe_url = embedded_https_test_server().GetURL(
      "bar.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(NavigateIframeToURL(web_contents(), "iframe", subframe_url));

  RenderFrameHost* subframe =
      ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(subframe);
  ASSERT_TRUE(subframe->IsCrossProcessSubframe());

  // Save APC after loading the iframe. Validation must match the button using
  // its document id and node id.
  GetPageApc();

  std::optional<int> button_id = GetDOMNodeId(*subframe, "button#clickable");
  ASSERT_TRUE(button_id);

  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*subframe, button_id.value());
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());

  ExpectOkResult(result);
  EXPECT_EQ(true, EvalJs(subframe, "button_clicked"));
}

IN_PROC_BROWSER_TEST_F(
    ActorClickToolValidationBrowserTest,
    ClickTool_SentToCoordinateWithoutPriorObservation_FailsValidation) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  gfx::Point click_point = gfx::ToFlooredPoint(
      GetCenterCoordinatesOfElementWithId(web_contents(), "clickable"));
  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*active_tab(), click_point);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());

  ExpectErrorResult(
      result, mojom::ActionResultCode::kFrameLocationChangedSinceObservation);
  EXPECT_EQ(false, EvalJs(web_contents(), "button_clicked"));
}

IN_PROC_BROWSER_TEST_F(
    ActorClickToolValidationBrowserTest,
    ClickTool_SentToCoordinateWithDefaultModeApc_FailsValidation) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  ASSERT_NO_FATAL_FAILURE(CacheDefaultModePageApc());

  gfx::Point click_point = gfx::ToFlooredPoint(
      GetCenterCoordinatesOfElementWithId(web_contents(), "clickable"));
  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*active_tab(), click_point);
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());

  ExpectErrorResult(
      result, mojom::ActionResultCode::kFrameLocationChangedSinceObservation);
  EXPECT_EQ(false, EvalJs(web_contents(), "button_clicked"));
}

IN_PROC_BROWSER_TEST_F(ActorClickToolValidationBrowserTest,
                       ClickTool_DirectActivation_RejectsSameProcessSubframe) {
  // Direct activation bypasses normal hit testing, so it only supports targets
  // in the main frame.
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/positioned_iframe.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  const GURL subframe_url = embedded_https_test_server().GetURL(
      "example.com", "/actor/click_occluded_by_fixed.html");
  ASSERT_TRUE(NavigateIframeToURL(web_contents(), "iframe", subframe_url));

  RenderFrameHost* subframe =
      ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(subframe);
  ASSERT_FALSE(subframe->IsCrossProcessSubframe());

  std::optional<int> target_id =
      GetDOMNodeIdFromLocalSubframe(*main_frame(), "#iframe", "#target");
  ASSERT_TRUE(target_id);

  // Subframe rejection runs before APC lookup, so no snapshot is needed.
  std::unique_ptr<ToolRequest> action =
      MakeDirectElementActivationClickRequest(*subframe, target_id.value());
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());

  ExpectErrorResult(result, mojom::ActionResultCode::kArgumentsInvalid);
  EXPECT_THAT(EvalJs(subframe, "click_log.join(',')").ExtractString(),
              testing::IsEmpty());
}

IN_PROC_BROWSER_TEST_F(ActorClickToolValidationBrowserTest,
                       ClickTool_DirectActivation_RejectsCrossProcessSubframe) {
  // Direct activation rejects subframe targets even when the iframe runs in
  // another process.
  if (!content::AreAllSitesIsolatedForTesting()) {
    GTEST_SKIP();
  }

  const GURL url = embedded_https_test_server().GetURL(
      "foo.com", "/actor/positioned_iframe.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  const GURL subframe_url = embedded_https_test_server().GetURL(
      "bar.com", "/actor/click_occluded_by_fixed.html");
  ASSERT_TRUE(NavigateIframeToURL(web_contents(), "iframe", subframe_url));

  RenderFrameHost* subframe =
      ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(subframe);
  ASSERT_TRUE(subframe->IsCrossProcessSubframe());

  std::optional<int> target_id = GetDOMNodeId(*subframe, "#target");
  ASSERT_TRUE(target_id);

  // Subframe rejection runs before APC lookup, so no snapshot is needed.
  std::unique_ptr<ToolRequest> action =
      MakeDirectElementActivationClickRequest(*subframe, target_id.value());
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());

  ExpectErrorResult(result, mojom::ActionResultCode::kArgumentsInvalid);
  EXPECT_THAT(EvalJs(subframe, "click_log.join(',')").ExtractString(),
              testing::IsEmpty());
}

IN_PROC_BROWSER_TEST_F(ActorClickToolValidationBrowserTest,
                       ClickTool_DirectActivation_OccludedByAbsolutePanels) {
  const char* urls[] = {
      "/actor/click_occluded_by_fixed.html?panel=absolute",
      "/actor/click_occluded_by_fixed.html?panel=absolute&child=1"};

  for (const char* path : urls) {
    SCOPED_TRACE(path);
    const GURL url = embedded_https_test_server().GetURL("example.com", path);
    ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

    // The `child=1` case makes the live hit-test winner a child of the
    // occluder. Direct activation should still dispatch to the requested DOM
    // target once the server has chosen this action.
    ExpectDirectActivationClicksTarget();
  }
}

IN_PROC_BROWSER_TEST_F(ActorClickToolZeroAreaDomIdClicksBrowserTest,
                       ClickTool_DomIdClickUsesVisibleDescendant) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/click_zero_area_anchor.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  std::optional<int> target_id = GetDOMNodeId(*main_frame(), "#target");
  ASSERT_TRUE(target_id);
  // The anchor has no box of its own; its children provide the visible
  // geometry.
  ASSERT_EQ(0, EvalJs(web_contents(), "target.getBoundingClientRect().width"));
  ASSERT_EQ(0, EvalJs(web_contents(), "target.getBoundingClientRect().height"));

  // A DOM-ID click should use the first visible descendant as its interaction
  // point.
  auto invocation = MakeZeroAreaNormalClickInvocation(
      actor_task().id(), target_id.value(),
      mojom::ToolTarget::NewDomNodeId(target_id.value()),
      web_contents()->GetRenderWidgetHostView()->GetDeviceScaleFactor());

  mojo::AssociatedRemote<chrome::mojom::ChromeRenderFrame> chrome_render_frame;
  main_frame()->GetRemoteAssociatedInterfaces()->GetInterface(
      &chrome_render_frame);

  TestFuture<mojom::InitializeToolResultPtr> initialize_future;
  chrome_render_frame->InitializeTool(std::move(invocation),
                                      initialize_future.GetCallback());
  mojom::InitializeToolResultPtr initialize_result = initialize_future.Take();
  ASSERT_TRUE(initialize_result->is_success_point())
      << ToDebugString(*initialize_result->get_error_result());

  TestFuture<mojom::ActionResultPtr> execute_future;
  chrome_render_frame->ExecuteTool(actor_task().id(),
                                   execute_future.GetCallback());
  EXPECT_TRUE(IsOk(*execute_future.Get()));
  EXPECT_EQ(1, EvalJs(web_contents(), "click_count"));
  EXPECT_EQ("fragment", EvalJs(web_contents(), "last_click_target_id"));
}

IN_PROC_BROWSER_TEST_F(ActorClickToolZeroAreaDomIdClicksBrowserTest,
                       ClickTool_DomIdClickUsesVisibleShadowDescendant) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/click_zero_area_anchor.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  ASSERT_TRUE(ExecJs(web_contents(), R"JS(
    window.shadow_click_count = 0;
    const host = document.createElement('span');
    host.style.display = 'contents';
    const shadow_root = host.attachShadow({mode: 'open'});
    shadow_root.innerHTML = `
      <style>
        #shadow-fragment {
          position: absolute;
          left: 50px;
          top: 50px;
          width: 80px;
          height: 40px;
        }
      </style>
      <span id="shadow-fragment">Activate</span>`;
    shadow_root.querySelector('#shadow-fragment').addEventListener(
        'click', () => ++window.shadow_click_count);
    target.replaceChildren(host);
  )JS"));

  std::optional<int> target_id = GetDOMNodeId(*main_frame(), "#target");
  ASSERT_TRUE(target_id);
  ASSERT_EQ(0, EvalJs(web_contents(), "target.getBoundingClientRect().width"));
  ASSERT_EQ(0, EvalJs(web_contents(), "target.getBoundingClientRect().height"));

  auto invocation = MakeZeroAreaNormalClickInvocation(
      actor_task().id(), target_id.value(),
      mojom::ToolTarget::NewDomNodeId(target_id.value()),
      web_contents()->GetRenderWidgetHostView()->GetDeviceScaleFactor());

  mojo::AssociatedRemote<chrome::mojom::ChromeRenderFrame> chrome_render_frame;
  main_frame()->GetRemoteAssociatedInterfaces()->GetInterface(
      &chrome_render_frame);

  TestFuture<mojom::InitializeToolResultPtr> initialize_future;
  chrome_render_frame->InitializeTool(std::move(invocation),
                                      initialize_future.GetCallback());
  mojom::InitializeToolResultPtr initialize_result = initialize_future.Take();
  ASSERT_TRUE(initialize_result->is_success_point())
      << ToDebugString(*initialize_result->get_error_result());

  TestFuture<mojom::ActionResultPtr> execute_future;
  chrome_render_frame->ExecuteTool(actor_task().id(),
                                   execute_future.GetCallback());
  EXPECT_TRUE(IsOk(*execute_future.Get()));
  EXPECT_EQ(1, EvalJs(web_contents(), "shadow_click_count"));
}

IN_PROC_BROWSER_TEST_F(ActorClickToolZeroAreaDomIdClicksDisabledBrowserTest,
                       ClickTool_DomIdClickFailsWhenFeatureDisabled) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/click_zero_area_anchor.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  std::optional<int> target_id = GetDOMNodeId(*main_frame(), "#target");
  ASSERT_TRUE(target_id);
  // Keep the same zero-area precondition as the enabled-feature test.
  ASSERT_EQ(0, EvalJs(web_contents(), "target.getBoundingClientRect().width"));
  ASSERT_EQ(0, EvalJs(web_contents(), "target.getBoundingClientRect().height"));

  auto invocation = MakeZeroAreaNormalClickInvocation(
      actor_task().id(), target_id.value(),
      mojom::ToolTarget::NewDomNodeId(target_id.value()),
      web_contents()->GetRenderWidgetHostView()->GetDeviceScaleFactor());

  mojo::AssociatedRemote<chrome::mojom::ChromeRenderFrame> chrome_render_frame;
  main_frame()->GetRemoteAssociatedInterfaces()->GetInterface(
      &chrome_render_frame);

  // The disabled gate should reject the target during initialization, before
  // any click is dispatched.
  TestFuture<mojom::InitializeToolResultPtr> initialize_future;
  chrome_render_frame->InitializeTool(std::move(invocation),
                                      initialize_future.GetCallback());
  mojom::InitializeToolResultPtr initialize_result = initialize_future.Take();
  ASSERT_TRUE(initialize_result->is_error_result());
  EXPECT_EQ(mojom::ActionResultCode::kElementOffscreen,
            initialize_result->get_error_result()->code);
  EXPECT_EQ(0, EvalJs(web_contents(), "click_count"));
}

IN_PROC_BROWSER_TEST_F(ActorClickToolValidationBrowserTest,
                       ClickTool_DirectActivation_OccludedByShadowPanel) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com",
      "/actor/click_occluded_by_fixed.html?panel=shadow_fixed_slot&child=1");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  std::optional<int> target_id = GetDOMNodeId(*main_frame(), "#target");
  ASSERT_TRUE(target_id);

  // The fixed panel is inside shadow DOM, while the hit-test winner is a
  // slotted light-DOM child. Direct activation should still dispatch to the
  // requested DOM target once the server has chosen this action.
  ASSERT_NE(
      "target",
      EvalJs(web_contents(), kTargetCenterHitElementIdScript).ExtractString());

  GetPageApc();

  std::unique_ptr<ToolRequest> action =
      MakeDirectElementActivationClickRequest(*main_frame(), target_id.value());
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());

  ExpectOkResult(result);
  EXPECT_THAT(EvalJs(web_contents(), "click_log.join(',')").ExtractString(),
              testing::Eq("pointerdown[target],mousedown[target],"
                          "pointerup[target],mouseup[target],click[target]"));
}

IN_PROC_BROWSER_TEST_F(ActorClickToolValidationBrowserTest,
                       ClickTool_DirectActivation_FailsWhenModalDialogOpen) {
  // A modal dialog makes content outside the dialog intentionally inert. Direct
  // activation should not click behind that author-provided boundary.
  ExpectDirectActivationRejectedDuringRendererValidation(
      "/actor/click_occluded_by_fixed.html?modal=1",
      mojom::ActionResultCode::kTargetNodeInteractionPointObscured,
      /*expect_panel_hit=*/false);
}

IN_PROC_BROWSER_TEST_F(ActorClickToolValidationBrowserTest,
                       ClickTool_DirectActivation_FailsWhenTargetIsInert) {
  // The direct path must respect explicit inert subtrees. Otherwise it could
  // activate content the author intentionally removed from user interaction.
  ExpectDirectActivationRejectedDuringRendererValidation(
      "/actor/click_occluded_by_fixed.html?inert=target-parent",
      mojom::ActionResultCode::kTargetNodeInteractionPointObscured);
}

IN_PROC_BROWSER_TEST_F(
    ActorClickToolDirectActivationDisallowedFlagDisabledTest,
    ClickTool_DirectActivation_RejectsInertTargetWhenFlagDisabled) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/click_occluded_by_fixed.html?inert=target-parent");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  std::optional<int> target_id = GetDOMNodeId(*main_frame(), "#target");
  ASSERT_TRUE(target_id);

  // The fixed panel still covers the inert target. The test is specifically
  // checking that direct activation refuses to bypass the target's inert state
  // even when the normal click/type rollout flag is disabled.
  ASSERT_THAT(
      EvalJs(web_contents(), kTargetCenterHitElementIdScript).ExtractString(),
      testing::AnyOf(testing::Eq("fixed-container"),
                     testing::Eq("panel-child")));

  auto click = mojom::ClickAction::New();
  click->type = mojom::ClickType::kLeftOnOccludedTarget;
  click->count = mojom::ClickCount::kSingle;

  auto invocation = mojom::ToolInvocation::New();
  invocation->task_id = actor_task().id();
  invocation->action = mojom::ToolAction::NewClick(std::move(click));
  invocation->target = mojom::ToolTarget::NewDomNodeId(target_id.value());
  invocation->observed_target =
      ActorClickToolValidationBrowserTest::MakeBroadObservedTarget(
          target_id.value());

  mojo::AssociatedRemote<chrome::mojom::ChromeRenderFrame> chrome_render_frame;
  main_frame()->GetRemoteAssociatedInterfaces()->GetInterface(
      &chrome_render_frame);

  TestFuture<mojom::InitializeToolResultPtr> initialize_future;
  chrome_render_frame->InitializeTool(std::move(invocation),
                                      initialize_future.GetCallback());
  mojom::InitializeToolResultPtr initialize_result = initialize_future.Take();

  ASSERT_TRUE(initialize_result->is_error_result());
  EXPECT_EQ(mojom::ActionResultCode::kTargetNodeInteractionPointObscured,
            initialize_result->get_error_result()->code);
  EXPECT_THAT(EvalJs(web_contents(), "click_log.join(',')").ExtractString(),
              testing::IsEmpty());
}

IN_PROC_BROWSER_TEST_F(
    ActorClickToolValidationBrowserTest,
    ClickTool_DirectActivation_FailsWhenTargetOptsOutOfHitTesting) {
  // The bypass is allowed to ignore an eligible panel above the target. It must
  // not ignore pointer-events:none on the target itself.
  ExpectDirectActivationRejectedDuringRendererValidation(
      "/actor/click_occluded_by_fixed.html?target_pointer_events=none",
      mojom::ActionResultCode::kTargetNodeInteractionPointObscured);
}

IN_PROC_BROWSER_TEST_F(ActorClickToolValidationBrowserTest,
                       ClickTool_DirectActivation_OccludedByPopover) {
  const char* urls[] = {
      "/actor/click_occluded_by_fixed.html?panel=popover&child=1",
      "/actor/click_occluded_by_fixed.html?panel=popover&child=1&"
      "child_position=fixed"};

  for (const char* path : urls) {
    SCOPED_TRACE(path);
    const GURL url = embedded_https_test_server().GetURL("example.com", path);
    ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

    // Popover is not a special actor concept. If it is the fixed-position
    // visual occluder at the target point, it follows the same eligibility
    // rule as a cookie banner or fixed footer. The model still owns whether
    // clicking behind the popover is the right task strategy.
    ExpectDirectActivationClicksTarget();
  }
}

IN_PROC_BROWSER_TEST_F(
    ActorClickToolValidationBrowserTest,
    ClickTool_DirectActivation_FailsWhenBackgroundIsScrollLocked) {
  // Scroll lock commonly means a foreground overlay is controlling
  // interaction. A target in the locked background should not be clicked
  // through the covering panel.
  ExpectDirectActivationRejectedDuringRendererValidation(
      "/actor/click_occluded_by_fixed.html?scroll_locked=1",
      mojom::ActionResultCode::kTargetNodeInteractionPointObscured);
}

IN_PROC_BROWSER_TEST_F(
    ActorClickToolValidationBrowserTest,
    ClickTool_DirectActivation_FailsWhenTargetIsNoLongerOccludedAtExecution) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/click_occluded_by_fixed.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  std::optional<int> target_id = GetDOMNodeId(*main_frame(), "#target");
  ASSERT_TRUE(target_id);

  mojo::AssociatedRemote<chrome::mojom::ChromeRenderFrame> chrome_render_frame;
  InitializeDirectActivationToolForTesting(target_id.value(),
                                           &chrome_render_frame);

  // Mutate after initialization but before execution. Once the target is not
  // covered, direct activation should decline because a normal click can now
  // use the coordinate path.
  ASSERT_TRUE(ExecJs(web_contents(), R"JS(
    window.scroll(0, 150);
    click_log = [];
  )JS"));
  ASSERT_EQ(
      "target",
      EvalJs(web_contents(), kTargetCenterHitElementIdScript).ExtractString());

  TestFuture<mojom::ActionResultPtr> execute_future;
  chrome_render_frame->ExecuteTool(actor_task().id(),
                                   execute_future.GetCallback());

  const mojom::ActionResultPtr& execute_result = execute_future.Get();
  EXPECT_EQ(mojom::ActionResultCode::kTargetNodeInteractionPointObscured,
            execute_result->code);
  EXPECT_FALSE(execute_result->requires_page_stabilization);
  EXPECT_THAT(EvalJs(web_contents(), "click_log.join(',')").ExtractString(),
              testing::IsEmpty());
}

IN_PROC_BROWSER_TEST_F(
    ActorClickToolValidationBrowserTest,
    ClickTool_DirectActivation_FailsForRelativePositionedOccluder) {
  // Relative positioning can be part of ordinary page layout. The direct path
  // is only for out-of-flow panels that deliberately cover the page.
  ExpectDirectActivationRejectedDuringRendererValidation(
      "/actor/click_occluded_by_fixed.html?panel=relative&child=1",
      mojom::ActionResultCode::kTargetNodeInteractionPointObscured);
}

IN_PROC_BROWSER_TEST_F(
    ActorClickToolValidationBrowserTest,
    ClickTool_DirectActivation_OccludedByAbsolutePanelInAbsoluteAncestor) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com",
      "/actor/click_occluded_by_fixed.html?panel=shared_absolute_ancestor");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  // The server chose direct activation from the APC tree. The client only
  // revalidates that the live occluder is still a fixed/absolute panel.
  ExpectDirectActivationClicksTarget();
}

IN_PROC_BROWSER_TEST_F(
    ActorClickToolValidationBrowserTest,
    ClickTool_DirectActivation_OccludedByAbsolutePanelInRelativeAncestor) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com",
      "/actor/click_occluded_by_fixed.html?panel=shared_relative_ancestor");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  // A relative ancestor only establishes local layout. The eligible occluder is
  // still the absolute panel at the target point.
  ExpectDirectActivationClicksTarget();
}

IN_PROC_BROWSER_TEST_F(
    ActorClickToolValidationBrowserTest,
    ClickTool_DirectActivation_RejectsSubframeHitInsideTarget) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/click_occluded_by_fixed.html?panel=iframe");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_TRUE(ExecJs(web_contents(), R"JS(
    const iframe = document.getElementById('fixed-container');
    const target = document.getElementById('target');
    target.appendChild(iframe);
    target.style =
        'position:relative;margin:220px 0 0 10px;width:50px;height:50px';
    iframe.style = 'position:static;width:100%;height:100%;border:0';
  )JS"));

  // The same-process hit comes from the child document, but its iframe owner
  // is inside the target's flat-tree subtree. Direct activation must recognize
  // that the target is no longer occluded instead of looking for a panel.
  ExpectCurrentPageDirectActivationRejectedDuringRendererValidation(
      mojom::ActionResultCode::kTargetNodeInteractionPointObscured,
      /*expect_panel_hit=*/true,
      "The target is no longer occluded; use a normal click instead.");
}

IN_PROC_BROWSER_TEST_F(ActorClickToolValidationBrowserTest,
                       ClickTool_DirectActivation_OccludedBySubframe) {
  // The target stays in the top document while a fixed iframe covers it.
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/click_occluded_by_fixed.html?panel=iframe");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  ExpectDirectActivationClicksTarget();
}

IN_PROC_BROWSER_TEST_F(
    ActorClickToolValidationBrowserTest,
    ClickTool_DirectActivation_OccludedBySubframeInFixedAncestor) {
  // An ordinary iframe also qualifies when a fixed top-document ancestor is
  // the panel covering the target.
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/click_occluded_by_fixed.html?panel=iframe");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_TRUE(ExecJs(web_contents(), R"JS(
    const iframe = document.getElementById('fixed-container');
    const panel = document.createElement('div');
    panel.style =
        'position:fixed;top:200px;left:0;width:100%;height:100px;z-index:10';
    iframe.before(panel);
    panel.appendChild(iframe);
    iframe.style = 'position:static;width:100%;height:100%';
  )JS"));

  ExpectDirectActivationClicksTarget();
}

IN_PROC_BROWSER_TEST_F(ActorClickToolValidationBrowserTest,
                       ClickTool_DirectActivation_RejectsPanelInsideSubframe) {
  // The iframe owner must be the panel. A fixed element inside an ordinary
  // iframe does not qualify for direct activation.
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/click_occluded_by_fixed.html?panel=iframe");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_TRUE(ExecJs(web_contents(), R"JS(
    const iframe = document.getElementById('fixed-container');
    iframe.style.position = 'relative';
    iframe.contentDocument.body.innerHTML =
        '<div style="position:fixed;inset:0">Embedded Panel</div>';
  )JS"));

  ExpectCurrentPageDirectActivationRejectedDuringRendererValidation(
      mojom::ActionResultCode::kTargetNodeInteractionPointObscured);
}

IN_PROC_BROWSER_TEST_F(ActorClickToolValidationBrowserTest,
                       ClickTool_DirectActivation_RejectsNestedSubframe) {
  // Direct activation only follows a hit into one child document. A nested
  // iframe is outside that supported scope, even when the outer iframe is the
  // fixed panel.
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/click_occluded_by_fixed.html?panel=iframe");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  ASSERT_TRUE(ExecJs(web_contents(), R"JS(
    const iframe = document.getElementById('fixed-container');
    iframe.contentDocument.body.innerHTML = `
      <iframe style="position:fixed;inset:0;width:100%;height:100%;border:0"
          srcdoc="<body style='margin:0'>Nested Frame</body>">
      </iframe>`;
  )JS"));
  ASSERT_TRUE(content::WaitForLoadStop(web_contents()));

  ExpectCurrentPageDirectActivationRejectedDuringRendererValidation(
      mojom::ActionResultCode::kTargetNodeInteractionPointObscured);
}

IN_PROC_BROWSER_TEST_F(
    ActorClickToolValidationBrowserTest,
    ClickTool_DirectActivation_OccludedByCrossProcessSubframe) {
  // A cross-process iframe can be the panel covering a top-document target.
  if (!content::AreAllSitesIsolatedForTesting()) {
    GTEST_SKIP();
  }

  const GURL url = embedded_https_test_server().GetURL(
      "foo.com", "/actor/click_occluded_by_fixed.html?panel=iframe");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  const GURL subframe_url = embedded_https_test_server().GetURL(
      "bar.com", "/actor/page_with_clickable_element.html");
  RenderFrameHost* subframe = ChildFrameAt(main_frame(), 0);
  ASSERT_TRUE(subframe);
  ASSERT_TRUE(content::NavigateToURLFromRenderer(subframe, subframe_url));
  // Cross-site navigation replaces the local frame with a remote frame.
  subframe = ChildFrameAt(main_frame(), 0);
  ASSERT_TRUE(subframe);
  ASSERT_EQ(subframe_url, subframe->GetLastCommittedURL());
  ASSERT_TRUE(subframe->IsCrossProcessSubframe());

  ExpectDirectActivationClicksTarget();
}

IN_PROC_BROWSER_TEST_F(
    ActorClickToolValidationBrowserTest,
    ClickTool_DirectActivation_RevalidatesAvailabilityBeforeDispatch) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/click_occluded_by_fixed.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  std::optional<int> target_id = GetDOMNodeId(*main_frame(), "#target");
  ASSERT_TRUE(target_id);

  auto observed_target = MakeBroadObservedTarget(target_id.value());

  auto click = mojom::ClickAction::New();
  click->type = mojom::ClickType::kLeftOnOccludedTarget;
  click->count = mojom::ClickCount::kSingle;

  auto invocation = mojom::ToolInvocation::New();
  invocation->task_id = actor_task().id();
  invocation->action = mojom::ToolAction::NewClick(std::move(click));
  invocation->target = mojom::ToolTarget::NewDomNodeId(target_id.value());
  invocation->observed_target = std::move(observed_target);

  mojo::AssociatedRemote<chrome::mojom::ChromeRenderFrame> chrome_render_frame;
  main_frame()->GetRemoteAssociatedInterfaces()->GetInterface(
      &chrome_render_frame);

  TestFuture<mojom::InitializeToolResultPtr> initialize_future;
  chrome_render_frame->InitializeTool(std::move(invocation),
                                      initialize_future.GetCallback());
  ASSERT_TRUE(initialize_future.Get()->is_success_point());

  // Mutate after validation but before execution. Direct activation must
  // re-check live target availability immediately before dispatching trusted
  // events to the target.
  ASSERT_TRUE(ExecJs(web_contents(), R"JS(
    document.getElementById('target').parentElement.inert = true;
    click_log = [];
  )JS"));

  TestFuture<mojom::ActionResultPtr> execute_future;
  chrome_render_frame->ExecuteTool(actor_task().id(),
                                   execute_future.GetCallback());

  const mojom::ActionResultPtr& execute_result = execute_future.Get();
  EXPECT_EQ(mojom::ActionResultCode::kTargetNodeInteractionPointObscured,
            execute_result->code);
  EXPECT_FALSE(execute_result->requires_page_stabilization);
  EXPECT_THAT(EvalJs(web_contents(), "click_log.join(',')").ExtractString(),
              testing::IsEmpty());
}

class ActorClickToolScaledBrowserTest : public ActorToolsTest {
 public:
  ActorClickToolScaledBrowserTest() = default;
  ~ActorClickToolScaledBrowserTest() override = default;

  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    ActorToolsTest::SetUpCommandLine(command_line);
    command_line->RemoveSwitch(switches::kForceDeviceScaleFactor);
    command_line->AppendSwitchASCII(switches::kForceDeviceScaleFactor, "2");
  }
};

// Ensure clicks can be sent to elements that are only partially onscreen with
// scaling.
IN_PROC_BROWSER_TEST_F(ActorClickToolScaledBrowserTest,
                       ClickTool_ScaledClippedElements) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/click_with_overflow_clip.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  std::vector<std::string> test_cases = {
      "offscreenButton", "overflowHiddenButton", "overflowScrollButton"};

  for (auto button : test_cases) {
    SCOPED_TRACE(testing::Message() << "WHILE TESTING: " << button);
    std::optional<int> button_id =
        GetDOMNodeId(*main_frame(), base::StrCat({"#", button}));
    ASSERT_TRUE(button_id);

    std::unique_ptr<ToolRequest> action =
        MakeClickRequest(*main_frame(), button_id.value());
    ActResultFuture result;
    actor_task().Act(ToRequestList(action), result.GetCallback());
    ExpectOkResult(result);
    EXPECT_EQ(button, EvalJs(web_contents(), "clicked_button"));

    ASSERT_TRUE(ExecJs(web_contents(), "clicked_button = ''"));
  }
}

// Ensure Time-Of-Use bounding-box validation succeeds for a cross-origin
// iframe at a non-zero offset when device scale factor > 1
// (crbug.com/585540362).
IN_PROC_BROWSER_TEST_F(ActorClickToolScaledBrowserTest,
                       ClickTool_ScaledCrossOriginIframe_TimeOfUseValidation) {
  if (!content::AreAllSitesIsolatedForTesting()) {
    GTEST_SKIP();
  }

  const GURL main_frame_url = embedded_https_test_server().GetURL(
      "a.com", "/actor/positioned_iframe_no_scroll.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), main_frame_url));

  const GURL cross_origin_iframe_url = embedded_https_test_server().GetURL(
      "b.com", "/actor/page_with_clickable_element.html");
  ASSERT_TRUE(
      NavigateIframeToURL(web_contents(), "iframe", cross_origin_iframe_url));

  RenderFrameHost* subframe = ChildFrameAt(main_frame(), 0);
  ASSERT_TRUE(subframe);
  ASSERT_TRUE(subframe->IsCrossProcessSubframe());
  content::WaitForHitTestData(subframe);
  ASSERT_EQ(subframe->GetView()->GetDeviceScaleFactor(), 2.0f);

  GetPageApc();

  std::optional<int> button_id = GetDOMNodeId(*subframe, "button#clickable");
  ASSERT_TRUE(button_id);

  base::HistogramTester histogram_tester;
  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*subframe, button_id.value());
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);
  EXPECT_EQ(true, EvalJs(subframe, "button_clicked"));

  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
  // TimeOfUseResult::kValid == 0 (defined in
  // chrome/renderer/actor/tool_base.cc).
  histogram_tester.ExpectUniqueSample("Actor.Tools.TimeOfUseValidation", 0, 1);
}

// Ensure clicks on zero-area wrapper targets inside a cross-origin iframe at a
// non-zero offset succeed when device scale factor > 1 (crbug.com/585540362).
IN_PROC_BROWSER_TEST_F(ActorClickToolScaledBrowserTest,
                       ClickTool_ScaledCrossOriginIframe_ZeroAreaTarget) {
  if (!content::AreAllSitesIsolatedForTesting()) {
    GTEST_SKIP();
  }

  const GURL main_frame_url = embedded_https_test_server().GetURL(
      "a.com", "/actor/positioned_iframe_no_scroll.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), main_frame_url));

  const GURL cross_origin_iframe_url = embedded_https_test_server().GetURL(
      "b.com", "/actor/click_zero_area_anchor.html");
  ASSERT_TRUE(
      NavigateIframeToURL(web_contents(), "iframe", cross_origin_iframe_url));

  RenderFrameHost* subframe = ChildFrameAt(main_frame(), 0);
  ASSERT_TRUE(subframe);
  ASSERT_TRUE(subframe->IsCrossProcessSubframe());
  content::WaitForHitTestData(subframe);
  ASSERT_EQ(subframe->GetView()->GetDeviceScaleFactor(), 2.0f);

  GetPageApc();

  std::optional<int> target_id = GetDOMNodeId(*subframe, "#target");
  ASSERT_TRUE(target_id);

  std::unique_ptr<ToolRequest> action =
      MakeClickRequest(*subframe, target_id.value());
  ActResultFuture result;
  actor_task().Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);
  EXPECT_EQ(1, EvalJs(subframe, "click_count"));
  EXPECT_EQ("fragment", EvalJs(subframe, "last_click_target_id"));
}

}  // namespace
}  // namespace actor
