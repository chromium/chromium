// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/execute_js_tool_request.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/feature_list.h"
#include "base/metrics/field_trial.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/unguessable_token.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_proto_conversion.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/tools/dry_run_tool_request_adapter.h"
#include "chrome/browser/actor/tools/wait_tool_request.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/optimization_guide/proto/features/actions_data.pb.h"
#include "components/policy/core/common/management/management_service.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace actor {
namespace {

TEST(ExecuteJsToolRequestTest, BuildToolRequest_ValidProto_ReturnsRequest) {
  base::test::ScopedFeatureList feature_list(kActorExecuteJsTool);

  optimization_guide::proto::Actions actions;
  optimization_guide::proto::ExecuteJsAction* execute_js =
      actions.add_actions()->mutable_execute_js();
  execute_js->set_tab_id(123);
  execute_js->set_script_code("2 + 2");
  execute_js->set_timeout_ms(1000);
  execute_js->mutable_document_identifier()->set_serialized_token(
      base::UnguessableToken::Create().ToString());

  ASSERT_OK_AND_ASSIGN(std::vector<std::unique_ptr<ToolRequest>> requests,
                       BuildToolRequest(actions));
  ASSERT_EQ(1u, requests.size());
  EXPECT_EQ(requests[0]->Name(), ExecuteJsToolRequest::kName);
  EXPECT_TRUE(requests[0]->InterceptsJavaScriptDialogs());

  DryRunToolRequestAdapter dry_run(std::move(requests[0]), "DryRunExecuteJs");
  EXPECT_FALSE(dry_run.InterceptsJavaScriptDialogs());

  WaitToolRequest wait_request(base::Seconds(1));
  EXPECT_FALSE(wait_request.InterceptsJavaScriptDialogs());
}

TEST(ExecuteJsToolRequestTest, BuildToolRequest_FeatureDisabled_ReturnsError) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kActorExecuteJsTool);

  optimization_guide::proto::Actions actions;
  optimization_guide::proto::ExecuteJsAction* execute_js =
      actions.add_actions()->mutable_execute_js();
  execute_js->set_tab_id(123);
  execute_js->set_script_code("2 + 2");

  auto result = BuildToolRequest(actions);
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().first, 0u);
  EXPECT_EQ(result.error().second, mojom::ActionResultCode::kToolUnknown);
}

TEST(ExecuteJsToolRequestTest, BuildToolRequest_NoTab_ReturnsError) {
  base::test::ScopedFeatureList feature_list(kActorExecuteJsTool);

  optimization_guide::proto::Actions actions;
  optimization_guide::proto::ExecuteJsAction* execute_js =
      actions.add_actions()->mutable_execute_js();
  execute_js->set_script_code("2 + 2");

  auto result = BuildToolRequest(actions);
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().second, mojom::ActionResultCode::kTabWentAway);
}

TEST(ExecuteJsToolRequestTest, BuildToolRequest_EmptyScript_ReturnsError) {
  base::test::ScopedFeatureList feature_list(kActorExecuteJsTool);

  optimization_guide::proto::Actions actions;
  optimization_guide::proto::ExecuteJsAction* execute_js =
      actions.add_actions()->mutable_execute_js();
  execute_js->set_tab_id(123);
  execute_js->mutable_document_identifier()->set_serialized_token(
      base::UnguessableToken::Create().ToString());

  auto result = BuildToolRequest(actions);
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().second, mojom::ActionResultCode::kArgumentsInvalid);
}

TEST(ExecuteJsToolRequestTest,
     BuildToolRequest_MissingDocumentIdentifier_ReturnsError) {
  base::test::ScopedFeatureList feature_list(kActorExecuteJsTool);

  optimization_guide::proto::Actions actions;
  optimization_guide::proto::ExecuteJsAction* execute_js =
      actions.add_actions()->mutable_execute_js();
  execute_js->set_tab_id(123);
  execute_js->set_script_code("2 + 2");

  auto result = BuildToolRequest(actions);
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().second, mojom::ActionResultCode::kArgumentsInvalid);
}

TEST(ExecuteJsToolRequestTest,
     BuildToolRequest_InvalidDocumentIdentifier_ReturnsError) {
  base::test::ScopedFeatureList feature_list(kActorExecuteJsTool);

  optimization_guide::proto::Actions actions;
  optimization_guide::proto::ExecuteJsAction* execute_js =
      actions.add_actions()->mutable_execute_js();
  execute_js->set_tab_id(123);
  execute_js->set_script_code("2 + 2");
  execute_js->mutable_document_identifier()->set_serialized_token(
      "not a token");

  auto result = BuildToolRequest(actions);
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().second, mojom::ActionResultCode::kArgumentsInvalid);
}

using ExecuteJsToolRequestWithProfileTest = ChromeRenderViewHostTestHarness;

TEST_F(ExecuteJsToolRequestWithProfileTest,
       BuildToolRequest_BlockedOnManagedProfileWithoutActivatingTrial) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters({{kActorExecuteJsTool, {}}},
                                             {kActorExecuteJsForEnterprise});
  base::FieldTrial* trial =
      base::FeatureList::GetFieldTrial(kActorExecuteJsTool);
  ASSERT_TRUE(trial);
  ASSERT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  ScopedUnmanagedForTesting unmanaged_override(profile());
  ActorKeyedService* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);
  ScopedHeadlessActorSurface headless =
      actor_service->CreateHeadlessActorSurface();
  const ActorSurfaceHandle handle = headless.actor_surface_handle();
  ASSERT_TRUE(handle.Get());

  optimization_guide::proto::Actions actions;
  optimization_guide::proto::ExecuteJsAction* execute_js =
      actions.add_actions()->mutable_execute_js();
  execute_js->set_tab_id(handle.raw_value());
  execute_js->set_script_code("2 + 2");
  execute_js->mutable_document_identifier()->set_serialized_token(
      base::UnguessableToken::Create().ToString());

  policy::ScopedManagementServiceOverrideForTesting profile_override(
      policy::ManagementServiceFactory::GetForProfile(profile()),
      policy::EnterpriseManagementAuthority::CLOUD);

  auto blocked_result = BuildToolRequest(actions);
  ASSERT_FALSE(blocked_result.has_value());
  EXPECT_EQ(blocked_result.error().first, 0u);
  EXPECT_EQ(blocked_result.error().second,
            mojom::ActionResultCode::kToolUnknown);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  base::test::ScopedFeatureList enterprise_feature(
      kActorExecuteJsForEnterprise);
  ASSERT_OK_AND_ASSIGN(std::vector<std::unique_ptr<ToolRequest>> requests,
                       BuildToolRequest(actions));
  ASSERT_EQ(1u, requests.size());
  EXPECT_EQ(requests[0]->Name(), ExecuteJsToolRequest::kName);
}

}  // namespace
}  // namespace actor
