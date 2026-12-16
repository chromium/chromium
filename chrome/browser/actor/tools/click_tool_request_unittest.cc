// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/click_tool_request.h"

#include <cstdint>
#include <memory>
#include <vector>

#include "base/test/gmock_expected_support.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/actor/actor_proto_conversion.h"
#include "chrome/browser/actor/actor_surface_impl.h"
#include "chrome/browser/actor/tools/drag_and_release_tool_request.h"
#include "chrome/browser/actor/tools/move_mouse_tool_request.h"
#include "chrome/browser/actor/tools/scroll_to_tool_request.h"
#include "chrome/browser/actor/tools/scroll_tool_request.h"
#include "chrome/browser/actor/tools/select_tool_request.h"
#include "chrome/browser/actor/tools/tool.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/browser/actor/tools/type_tool_request.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/actor/actor_constants.h"
#include "chrome/common/chrome_features.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/task_id.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/optimization_guide/proto/features/actions_data.pb.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/point.h"

namespace actor {
namespace {

constexpr char kDocumentIdentifier[] = "doc_id";
constexpr int32_t kFakeActorSurfaceId = 123;

ActorSurfaceHandle NonNullSurfaceHandleForRequestPolicyTest() {
  return ActorSurfaceHandle::FromRawValue(kFakeActorSurfaceId);
}

PageTarget NonRootDomNodeTarget() {
  return DomNode{.node_id = 456, .document_identifier = kDocumentIdentifier};
}

PageTarget RootDomTarget() {
  return DomNode{.node_id = kRootElementDomNodeId,
                 .document_identifier = kDocumentIdentifier};
}

PageTarget CoordinateTarget() {
  return gfx::Point(10, 20);
}

TEST(ClickToolRequestTest,
     BuildToolRequest_MapsLeftOnOccludedTargetToMojomClickType) {
  optimization_guide::proto::Actions actions;
  optimization_guide::proto::ClickAction* click =
      actions.add_actions()->mutable_click();
  click->set_tab_id(123);
  click->set_click_type(
      optimization_guide::proto::ClickAction_ClickType_LEFT_ON_OCCLUDED_TARGET);
  click->set_click_count(
      optimization_guide::proto::ClickAction_ClickCount_SINGLE);
  click->mutable_target()->set_content_node_id(456);
  click->mutable_target()->mutable_document_identifier()->set_serialized_token(
      "doc_id");

  ASSERT_OK_AND_ASSIGN(std::vector<std::unique_ptr<ToolRequest>> requests,
                       BuildToolRequest(actions));
  ASSERT_EQ(1u, requests.size());

  // This covers actor_proto_conversion.cc's explicit mapping for the new
  // click-behind type. The other proto fields above only make the request
  // valid enough to reach the click-type conversion branch.
  ClickToolRequest& request = static_cast<ClickToolRequest&>(*requests.front());
  EXPECT_EQ(mojom::ClickType::kLeftOnOccludedTarget, request.GetClickType());
}

TEST(ClickToolRequestTest, RequiresTargetInLastApc_ForOccludedClick) {
  // Direct activation always reaches APC validation. The validator rejects
  // malformed targets instead of silently bypassing the check.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kGlicActorToctouValidation);

  ClickToolRequest occluded_dom_node(
      NonNullSurfaceHandleForRequestPolicyTest(), NonRootDomNodeTarget(),
      mojom::ClickType::kLeftOnOccludedTarget, mojom::ClickCount::kSingle);
  EXPECT_TRUE(occluded_dom_node.RequiresTargetInLastApc());

  ClickToolRequest occluded_root(
      NonNullSurfaceHandleForRequestPolicyTest(), RootDomTarget(),
      mojom::ClickType::kLeftOnOccludedTarget, mojom::ClickCount::kSingle);
  EXPECT_TRUE(occluded_root.RequiresTargetInLastApc());

  ClickToolRequest occluded_coordinate(
      NonNullSurfaceHandleForRequestPolicyTest(), CoordinateTarget(),
      mojom::ClickType::kLeftOnOccludedTarget, mojom::ClickCount::kSingle);
  EXPECT_TRUE(occluded_coordinate.RequiresTargetInLastApc());

  ClickToolRequest regular_dom_node(
      NonNullSurfaceHandleForRequestPolicyTest(), NonRootDomNodeTarget(),
      mojom::ClickType::kLeft, mojom::ClickCount::kSingle);
  EXPECT_FALSE(regular_dom_node.RequiresTargetInLastApc());
}

TEST(ClickToolRequestTest, RequiresOpeningWebContents_ForMiddleClick) {
  ClickToolRequest middle_click(
      NonNullSurfaceHandleForRequestPolicyTest(), NonRootDomNodeTarget(),
      mojom::ClickType::kMiddle, mojom::ClickCount::kSingle);
  EXPECT_TRUE(middle_click.RequiresOpeningWebContents());

  ClickToolRequest left_click(NonNullSurfaceHandleForRequestPolicyTest(),
                              NonRootDomNodeTarget(), mojom::ClickType::kLeft,
                              mojom::ClickCount::kSingle);
  EXPECT_FALSE(left_click.RequiresOpeningWebContents());

  ClickToolRequest right_click(NonNullSurfaceHandleForRequestPolicyTest(),
                               NonRootDomNodeTarget(), mojom::ClickType::kRight,
                               mojom::ClickCount::kSingle);
  EXPECT_FALSE(right_click.RequiresOpeningWebContents());

  ClickToolRequest explicit_left_click(
      NonNullSurfaceHandleForRequestPolicyTest(), NonRootDomNodeTarget(),
      mojom::ClickType::kLeft, mojom::ClickCount::kSingle,
      /*requires_opening_web_contents=*/true);
  EXPECT_TRUE(explicit_left_click.RequiresOpeningWebContents());
}

TEST(ClickToolRequestTest, CreateTool_RejectsDoubleMiddleClick) {
  MockToolDelegate delegate;
  tabs::MockTabInterface mock_tab;
  ActorSurfaceImpl actor_surface(ActorSurfaceHandle::CreateForTesting(),
                                 mock_tab.GetHandle());

  ClickToolRequest single_middle_click(
      actor_surface.GetHandle(), NonRootDomNodeTarget(),
      mojom::ClickType::kMiddle, mojom::ClickCount::kSingle);
  auto single_result = single_middle_click.CreateTool(TaskId(1), delegate);
  EXPECT_NE(single_result.tool, nullptr);
  ASSERT_TRUE(single_result.result);
  EXPECT_EQ(single_result.result->code, mojom::ActionResultCode::kOk);

  ClickToolRequest double_middle_click(
      actor_surface.GetHandle(), NonRootDomNodeTarget(),
      mojom::ClickType::kMiddle, mojom::ClickCount::kDouble);
  auto double_result = double_middle_click.CreateTool(TaskId(1), delegate);
  EXPECT_EQ(double_result.tool, nullptr);
  ASSERT_TRUE(double_result.result);
  EXPECT_EQ(double_result.result->code,
            mojom::ActionResultCode::kArgumentsInvalid);
}

TEST(ClickToolRequestTest, GetObservationPageStabilityConfig_Default) {
  ClickToolRequest request(NonNullSurfaceHandleForRequestPolicyTest(),
                           NonRootDomNodeTarget(), mojom::ClickType::kLeft,
                           mojom::ClickCount::kSingle);
  auto config = request.GetObservationPageStabilityConfig();
  EXPECT_TRUE(config.supports_paint_stability);
  EXPECT_EQ(config.start_delay, base::TimeDelta());
}

TEST(ClickToolRequestTest, GetObservationPageStabilityConfig_Custom) {
  ObservationDelayController::PageStabilityConfig custom_config{
      .supports_paint_stability = false,
      .start_delay = base::Seconds(4),
  };
  ClickToolRequest request(
      NonNullSurfaceHandleForRequestPolicyTest(), NonRootDomNodeTarget(),
      mojom::ClickType::kLeft, mojom::ClickCount::kSingle,
      /*requires_opening_web_contents=*/false, custom_config);
  auto config = request.GetObservationPageStabilityConfig();
  EXPECT_FALSE(config.supports_paint_stability);
  EXPECT_EQ(config.start_delay, base::Seconds(4));
}

TEST(PageToolRequestTargetApcTest,
     PageTools_RequireTargetInLastApcForEnabledNonRootDomNodes) {
  // With TOCTOU validation enabled, page tools check DOM targets against APC.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kGlicActorToctouValidation);

  ClickToolRequest regular_click(
      NonNullSurfaceHandleForRequestPolicyTest(), NonRootDomNodeTarget(),
      mojom::ClickType::kLeft, mojom::ClickCount::kSingle);
  EXPECT_TRUE(regular_click.RequiresTargetInLastApc());

  MoveMouseToolRequest move_mouse(NonNullSurfaceHandleForRequestPolicyTest(),
                                  NonRootDomNodeTarget());
  EXPECT_TRUE(move_mouse.RequiresTargetInLastApc());

  DragAndReleaseToolRequest drag(NonNullSurfaceHandleForRequestPolicyTest(),
                                 NonRootDomNodeTarget(), CoordinateTarget());
  EXPECT_TRUE(drag.RequiresTargetInLastApc());

  TypeToolRequest type(NonNullSurfaceHandleForRequestPolicyTest(),
                       NonRootDomNodeTarget(), "hello",
                       /*follow_by_enter=*/false,
                       TypeToolRequest::Mode::kAppend);
  EXPECT_TRUE(type.RequiresTargetInLastApc());

  SelectToolRequest select(NonNullSurfaceHandleForRequestPolicyTest(),
                           NonRootDomNodeTarget(), "beta");
  EXPECT_TRUE(select.RequiresTargetInLastApc());

  ScrollToolRequest scroll(NonNullSurfaceHandleForRequestPolicyTest(),
                           NonRootDomNodeTarget(),
                           ScrollToolRequest::Direction::kDown,
                           /*distance=*/100);
  EXPECT_TRUE(scroll.RequiresTargetInLastApc());

  ScrollToToolRequest scroll_to(NonNullSurfaceHandleForRequestPolicyTest(),
                                NonRootDomNodeTarget());
  EXPECT_TRUE(scroll_to.RequiresTargetInLastApc());
}

TEST(PageToolRequestTargetApcTest,
     PageTools_SkipTargetInLastApcForRootAndCoordinateTargets) {
  // Enable TOCTOU validation to exercise the APC node-id check. The check does
  // not apply to these targets:
  // - Node id 0 is a sentinel for the document viewport, not an APC node id.
  // - A coordinate identifies a point, so APC resolves it through hit testing.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kGlicActorToctouValidation);

  TypeToolRequest type_root(
      NonNullSurfaceHandleForRequestPolicyTest(), RootDomTarget(), "hello",
      /*follow_by_enter=*/false, TypeToolRequest::Mode::kAppend);
  EXPECT_FALSE(type_root.RequiresTargetInLastApc());

  SelectToolRequest select_root(NonNullSurfaceHandleForRequestPolicyTest(),
                                RootDomTarget(), "beta");
  EXPECT_FALSE(select_root.RequiresTargetInLastApc());

  ScrollToolRequest scroll_root(NonNullSurfaceHandleForRequestPolicyTest(),
                                RootDomTarget(),
                                ScrollToolRequest::Direction::kDown,
                                /*distance=*/100);
  EXPECT_FALSE(scroll_root.RequiresTargetInLastApc());

  ScrollToToolRequest scroll_to_root(NonNullSurfaceHandleForRequestPolicyTest(),
                                     RootDomTarget());
  EXPECT_FALSE(scroll_to_root.RequiresTargetInLastApc());

  TypeToolRequest type_coordinate(
      NonNullSurfaceHandleForRequestPolicyTest(), CoordinateTarget(), "hello",
      /*follow_by_enter=*/false, TypeToolRequest::Mode::kAppend);
  EXPECT_FALSE(type_coordinate.RequiresTargetInLastApc());

  ScrollToolRequest scroll_coordinate(
      NonNullSurfaceHandleForRequestPolicyTest(), CoordinateTarget(),
      ScrollToolRequest::Direction::kDown,
      /*distance=*/100);
  EXPECT_FALSE(scroll_coordinate.RequiresTargetInLastApc());
}

TEST(PageToolRequestTargetApcTest,
     PageTools_SkipTargetInLastApcWhenFeatureDisabled) {
  // Without TOCTOU validation, ordinary page tools do not require target ids
  // from APC.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kGlicActorToctouValidation);

  MoveMouseToolRequest move_mouse(NonNullSurfaceHandleForRequestPolicyTest(),
                                  NonRootDomNodeTarget());
  EXPECT_FALSE(move_mouse.RequiresTargetInLastApc());

  DragAndReleaseToolRequest drag(NonNullSurfaceHandleForRequestPolicyTest(),
                                 NonRootDomNodeTarget(), CoordinateTarget());
  EXPECT_FALSE(drag.RequiresTargetInLastApc());

  TypeToolRequest type(NonNullSurfaceHandleForRequestPolicyTest(),
                       NonRootDomNodeTarget(), "hello",
                       /*follow_by_enter=*/false,
                       TypeToolRequest::Mode::kAppend);
  EXPECT_FALSE(type.RequiresTargetInLastApc());

  SelectToolRequest select(NonNullSurfaceHandleForRequestPolicyTest(),
                           NonRootDomNodeTarget(), "beta");
  EXPECT_FALSE(select.RequiresTargetInLastApc());

  ScrollToolRequest scroll(NonNullSurfaceHandleForRequestPolicyTest(),
                           NonRootDomNodeTarget(),
                           ScrollToolRequest::Direction::kDown,
                           /*distance=*/100);
  EXPECT_FALSE(scroll.RequiresTargetInLastApc());

  ScrollToToolRequest scroll_to(NonNullSurfaceHandleForRequestPolicyTest(),
                                NonRootDomNodeTarget());
  EXPECT_FALSE(scroll_to.RequiresTargetInLastApc());
}

}  // namespace
}  // namespace actor
