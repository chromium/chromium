// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actor_proto_conversion.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/test/gmock_expected_support.h"
#include "base/test/scoped_feature_list.h"
#include "base/unguessable_token.h"
#include "chrome/browser/actor/tools/click_tool_request.h"
#include "chrome/browser/actor/tools/execute_js_tool_request.h"
#include "chrome/browser/actor/tools/file_upload_tool_request.h"
#include "chrome/browser/actor/tools/history_tool_request.h"
#include "chrome/browser/actor/tools/open_url_tool_request.h"
#include "chrome/browser/actor/tools/password_manager/change_password/change_password_tool_request.h"
#include "chrome/browser/actor/tools/script_tool_request.h"
#include "chrome/browser/actor/tools/tab_management_tool_request.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/actor/tools/type_tool_request.h"
#include "chrome/browser/actor/tools/wait_tool_request.h"
#include "chrome/common/actor/action_result.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/shared_types.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/optimization_guide/proto/features/actions_data.pb.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/optimization_guide/proto/features/common_quality_data_fuzzable.pb.h"
#include "components/origin_gating/core/task_policy_config.h"
#include "components/page_content_annotations/content/page_context_fetcher_metrics.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#include "third_party/fuzztest/src/fuzztest/fuzztest.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/gfx/geometry/point.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace actor {

namespace {

using ::optimization_guide::proto::Action;
using ::optimization_guide::proto::AgentContainerConfig;
using ::optimization_guide::proto::Protocol;
using ::optimization_guide::proto::RuleMetadata;
using ::origin_gating::ClientTool;
using ::origin_gating::TaskPolicyConfig;

using Location = TaskPolicyConfig::Location;
using Rule = TaskPolicyConfig::Rule;
using Wildcard = TaskPolicyConfig::Wildcard;

Rule CreateExpectedRule(absl::flat_hash_set<Location> navigation_sources = {},
                        Rule::ResourceSet resources = {},
                        absl::flat_hash_set<ClientTool> allowed_tools = {}) {
  return Rule(std::move(navigation_sources), resources,
              std::move(allowed_tools));
}

optimization_guide::proto::LocationRule CreateRuleProto(
    std::vector<RuleMetadata::ActuationCapability> capabilities,
    std::vector<RuleMetadata::AgentResource> resources = {}) {
  optimization_guide::proto::LocationRule rule;
  rule.mutable_metadata()->mutable_capabilities()->Assign(capabilities.begin(),
                                                          capabilities.end());
  rule.mutable_metadata()->mutable_accessible_resources()->Assign(
      resources.begin(), resources.end());
  return rule;
}

optimization_guide::proto::LocationRule CreateWildcardRuleProto(
    std::vector<RuleMetadata::ActuationCapability> capabilities,
    std::vector<RuleMetadata::AgentResource> resources = {}) {
  optimization_guide::proto::LocationRule rule =
      CreateRuleProto(std::move(capabilities), std::move(resources));
  rule.mutable_location()->mutable_wildcard();
  return rule;
}

optimization_guide::proto::LocationRule CreateHttpsSiteRuleProto(
    std::string_view domain,
    std::vector<RuleMetadata::ActuationCapability> capabilities) {
  optimization_guide::proto::LocationRule rule =
      CreateRuleProto(std::move(capabilities));
  auto* site = rule.mutable_location()->mutable_site();
  site->set_protocol(Protocol::PROTOCOL_HTTPS);
  site->set_domain(std::string(domain));
  return rule;
}

AgentContainerConfig CreateConfigProto(
    std::vector<optimization_guide::proto::LocationRule> rules) {
  AgentContainerConfig config;
  config.mutable_location_rules()->Assign(rules.begin(), rules.end());
  return config;
}

optimization_guide::proto::Actions CreateActionsWithScriptTool(
    std::optional<int32_t> tab_id,
    std::optional<std::string> document_identifier) {
  optimization_guide::proto::Actions actions;
  optimization_guide::proto::ScriptToolAction* script_action =
      actions.add_actions()->mutable_script_tool();
  if (tab_id.has_value()) {
    script_action->set_tab_id(*tab_id);
  }
  script_action->set_tool_name("echo");
  script_action->set_input_arguments(R"({"text":"sample_input"})");
  if (document_identifier.has_value()) {
    script_action->mutable_document_identifier()->set_serialized_token(
        *document_identifier);
  }
  return actions;
}

// Returns an Actions proto holding a single ClickToUploadAction with a valid
// target but no files; tests add the files they need.
optimization_guide::proto::Actions CreateActionsWithClickToUpload(
    int32_t tab_id) {
  optimization_guide::proto::Actions actions;
  optimization_guide::proto::ClickToUploadAction* upload_action =
      actions.add_actions()->mutable_click_to_upload();
  upload_action->set_tab_id(tab_id);
  optimization_guide::proto::ActionTarget* target =
      upload_action->mutable_target();
  target->set_content_node_id(42);
  target->mutable_document_identifier()->set_serialized_token(
      base::UnguessableToken::Create().ToString());
  return actions;
}

void SetDomNodeTarget(optimization_guide::proto::ActionTarget* target,
                      int node_id,
                      const std::string& doc_token) {
  target->set_content_node_id(node_id);
  target->mutable_document_identifier()->set_serialized_token(doc_token);
}

}  // namespace

class ActorProtoConversionTest : public testing::Test {
 public:
  ActorProtoConversionTest() {
    feature_list_.InitAndEnableFeature(kGlicActorEnableScriptTools);
  }
  ~ActorProtoConversionTest() override = default;

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(ActorProtoConversionTest, ConvertEmptyConfig) {
  AgentContainerConfig proto;
  EXPECT_EQ(
      ConvertAgentContainerConfig(proto),
      TaskPolicyConfig({}, ClientTool(RuleMetadata::CAPABILITY_NAVIGATE)));
}

TEST_F(ActorProtoConversionTest, ConvertWildcardRule) {
  AgentContainerConfig proto;
  auto* rule = proto.add_location_rules();
  rule->mutable_location()->mutable_wildcard();
  rule->mutable_metadata()->add_capabilities(RuleMetadata::CAPABILITY_ALL);
  rule->mutable_metadata()->add_accessible_resources(
      RuleMetadata::RESOURCE_SESSION);

  EXPECT_EQ(
      ConvertAgentContainerConfig(proto),
      TaskPolicyConfig({{
                           {Location(Wildcard()),
                            CreateExpectedRule({}, {Rule::Resource::kSession},
                                               GetAllActorTools())},
                       }},
                       ClientTool(RuleMetadata::CAPABILITY_NAVIGATE)));
}

TEST_F(ActorProtoConversionTest, ConvertSiteRule) {
  AgentContainerConfig proto;
  auto* rule = proto.add_location_rules();
  auto* site = rule->mutable_location()->mutable_site();
  site->set_protocol(Protocol::PROTOCOL_HTTPS);
  site->set_domain("example.com");
  rule->mutable_metadata()->add_capabilities(RuleMetadata::CAPABILITY_ALL);
  rule->mutable_metadata()->add_accessible_resources(
      RuleMetadata::RESOURCE_SESSION);

  EXPECT_EQ(ConvertAgentContainerConfig(proto),
            TaskPolicyConfig(
                {{
                    {Location(net::SchemefulSite(GURL("https://example.com"))),
                     CreateExpectedRule({}, {Rule::Resource::kSession},
                                        GetAllActorTools())},
                }},
                ClientTool(RuleMetadata::CAPABILITY_NAVIGATE)));
}

TEST_F(ActorProtoConversionTest, ConvertOriginRule) {
  AgentContainerConfig proto;
  auto* rule = proto.add_location_rules();
  auto* origin = rule->mutable_location()->mutable_origin();
  origin->set_protocol(Protocol::PROTOCOL_HTTPS);
  origin->set_host("a.example.com");
  rule->mutable_metadata()->add_capabilities(RuleMetadata::CAPABILITY_ALL);
  rule->mutable_metadata()->add_accessible_resources(
      RuleMetadata::RESOURCE_SESSION);

  EXPECT_EQ(
      ConvertAgentContainerConfig(proto),
      TaskPolicyConfig(
          {{
              {Location(url::Origin::Create(GURL("https://a.example.com"))),
               CreateExpectedRule({}, {Rule::Resource::kSession},
                                  GetAllActorTools())},
          }},
          ClientTool(RuleMetadata::CAPABILITY_NAVIGATE)));
}

TEST_F(ActorProtoConversionTest, ConvertMultipleRules) {
  AgentContainerConfig proto;
  {
    auto* rule = proto.add_location_rules();
    rule->mutable_location()->mutable_wildcard();
    rule->mutable_metadata()->add_capabilities(RuleMetadata::CAPABILITY_ALL);
    rule->mutable_metadata()->add_accessible_resources(
        RuleMetadata::RESOURCE_SESSION);
  }
  {
    auto* rule = proto.add_location_rules();
    auto* site = rule->mutable_location()->mutable_site();
    site->set_protocol(Protocol::PROTOCOL_HTTPS);
    site->set_domain("example.com");
    rule->mutable_metadata()->add_capabilities(RuleMetadata::CAPABILITY_ALL);
  }

  EXPECT_EQ(ConvertAgentContainerConfig(proto),
            TaskPolicyConfig(
                {{
                    {Location(Wildcard()),
                     CreateExpectedRule({}, {Rule::Resource::kSession},
                                        GetAllActorTools())},
                    {Location(net::SchemefulSite(GURL("https://example.com"))),
                     CreateExpectedRule({}, {}, GetAllActorTools())},
                }},
                ClientTool(RuleMetadata::CAPABILITY_NAVIGATE)));
}

TEST_F(ActorProtoConversionTest, ConvertMixedResourcesAndCapabilities) {
  AgentContainerConfig proto;
  auto* rule = proto.add_location_rules();
  rule->mutable_location()->mutable_wildcard();
  rule->mutable_metadata()->add_capabilities(RuleMetadata::CAPABILITY_ALL);
  rule->mutable_metadata()->add_capabilities(RuleMetadata::CAPABILITY_UNKNOWN);
  rule->mutable_metadata()->add_accessible_resources(
      RuleMetadata::RESOURCE_SESSION);
  rule->mutable_metadata()->add_accessible_resources(
      RuleMetadata::RESOURCE_UNKNOWN);

  EXPECT_EQ(
      ConvertAgentContainerConfig(proto),
      TaskPolicyConfig({{
                           {Location(Wildcard()),
                            CreateExpectedRule({}, {Rule::Resource::kSession},
                                               GetAllActorTools())},
                       }},
                       ClientTool(RuleMetadata::CAPABILITY_NAVIGATE)));
}

TEST_F(ActorProtoConversionTest, ConvertRuleWithNoCapabilities) {
  AgentContainerConfig proto;
  auto* rule = proto.add_location_rules();
  rule->mutable_location()->mutable_wildcard();
  rule->mutable_metadata()->add_accessible_resources(
      RuleMetadata::RESOURCE_SESSION);

  EXPECT_EQ(ConvertAgentContainerConfig(proto),
            TaskPolicyConfig(
                {{
                    {Location(Wildcard()),
                     CreateExpectedRule({}, {Rule::Resource::kSession}, {})},
                }},
                ClientTool(RuleMetadata::CAPABILITY_NAVIGATE)));
}

TEST_F(ActorProtoConversionTest, ConvertProtocols_Http_Ws_Wss) {
  AgentContainerConfig proto;
  {
    auto* rule = proto.add_location_rules();
    auto* site = rule->mutable_location()->mutable_site();
    site->set_protocol(Protocol::PROTOCOL_HTTP);
    site->set_domain("http.com");
    rule->mutable_metadata()->add_capabilities(RuleMetadata::CAPABILITY_ALL);
  }
  {
    auto* rule = proto.add_location_rules();
    auto* origin = rule->mutable_location()->mutable_origin();
    origin->set_protocol(Protocol::PROTOCOL_WS);
    origin->set_host("ws.com");
    rule->mutable_metadata()->add_capabilities(RuleMetadata::CAPABILITY_ALL);
  }
  {
    auto* rule = proto.add_location_rules();
    auto* origin = rule->mutable_location()->mutable_origin();
    origin->set_protocol(Protocol::PROTOCOL_WSS);
    origin->set_host("wss.com");
    rule->mutable_metadata()->add_capabilities(RuleMetadata::CAPABILITY_ALL);
  }

  EXPECT_EQ(ConvertAgentContainerConfig(proto),
            TaskPolicyConfig(
                {{
                    {Location(net::SchemefulSite(GURL("http://http.com"))),
                     CreateExpectedRule({}, {}, GetAllActorTools())},
                    {Location(url::Origin::Create(GURL("ws://ws.com"))),
                     CreateExpectedRule({}, {}, GetAllActorTools())},
                    {Location(url::Origin::Create(GURL("wss://wss.com"))),
                     CreateExpectedRule({}, {}, GetAllActorTools())},
                }},
                ClientTool(RuleMetadata::CAPABILITY_NAVIGATE)));
}

TEST_F(ActorProtoConversionTest, ConvertWithNavigationSources) {
  AgentContainerConfig proto;
  auto* rule = proto.add_location_rules();
  rule->mutable_location()->mutable_wildcard();
  rule->mutable_metadata()->add_capabilities(RuleMetadata::CAPABILITY_ALL);
  rule->mutable_metadata()->add_accessible_resources(
      RuleMetadata::RESOURCE_SESSION);

  auto* nav_source = rule->add_navigation_sources();
  auto* source_origin = nav_source->mutable_source()->mutable_origin();
  source_origin->set_protocol(Protocol::PROTOCOL_HTTPS);
  source_origin->set_host("source.com");

  EXPECT_EQ(
      ConvertAgentContainerConfig(proto),
      TaskPolicyConfig(
          {{
              {Location(Wildcard()),
               CreateExpectedRule(
                   {Location(url::Origin::Create(GURL("https://source.com")))},
                   {Rule::Resource::kSession}, GetAllActorTools())},
          }},
          ClientTool(RuleMetadata::CAPABILITY_NAVIGATE)));
}

TEST_F(ActorProtoConversionTest, FiltersOutMalformedRules_SiteUnknownProtocol) {
  AgentContainerConfig proto;
  auto* rule = proto.add_location_rules();
  rule->mutable_metadata()->add_capabilities(RuleMetadata::CAPABILITY_ALL);
  rule->mutable_metadata()->add_accessible_resources(
      RuleMetadata::RESOURCE_SESSION);

  auto* site = rule->mutable_location()->mutable_site();
  site->set_domain("example.com");
  site->set_protocol(Protocol::PROTOCOL_UNKNOWN);

  auto* valid_rule = proto.add_location_rules();
  valid_rule->mutable_location()->mutable_wildcard();
  valid_rule->mutable_metadata()->add_capabilities(
      RuleMetadata::CAPABILITY_ALL);

  EXPECT_EQ(
      ConvertAgentContainerConfig(proto),
      TaskPolicyConfig({{
                           {Location(Wildcard()),
                            CreateExpectedRule({}, {}, GetAllActorTools())},
                       }},
                       ClientTool(RuleMetadata::CAPABILITY_NAVIGATE)));
}

TEST_F(ActorProtoConversionTest,
       FiltersOutMalformedRules_OriginUnknownProtocol) {
  AgentContainerConfig proto;
  auto* rule = proto.add_location_rules();
  rule->mutable_metadata()->add_capabilities(RuleMetadata::CAPABILITY_ALL);
  rule->mutable_metadata()->add_accessible_resources(
      RuleMetadata::RESOURCE_SESSION);

  auto* origin = rule->mutable_location()->mutable_origin();
  origin->set_host("a.example.com");
  origin->set_protocol(Protocol::PROTOCOL_UNKNOWN);

  auto* valid_rule = proto.add_location_rules();
  valid_rule->mutable_location()->mutable_wildcard();
  valid_rule->mutable_metadata()->add_capabilities(
      RuleMetadata::CAPABILITY_ALL);

  EXPECT_EQ(
      ConvertAgentContainerConfig(proto),
      TaskPolicyConfig({{
                           {Location(Wildcard()),
                            CreateExpectedRule({}, {}, GetAllActorTools())},
                       }},
                       ClientTool(RuleMetadata::CAPABILITY_NAVIGATE)));
}

TEST_F(ActorProtoConversionTest, FiltersOutMalformedRules_SiteNoDomain) {
  AgentContainerConfig proto;
  auto* rule = proto.add_location_rules();
  rule->mutable_metadata()->add_capabilities(RuleMetadata::CAPABILITY_ALL);
  rule->mutable_metadata()->add_accessible_resources(
      RuleMetadata::RESOURCE_SESSION);

  auto* site = rule->mutable_location()->mutable_site();
  site->set_protocol(Protocol::PROTOCOL_HTTPS);

  auto* valid_rule = proto.add_location_rules();
  valid_rule->mutable_location()->mutable_wildcard();
  valid_rule->mutable_metadata()->add_capabilities(
      RuleMetadata::CAPABILITY_ALL);

  EXPECT_EQ(
      ConvertAgentContainerConfig(proto),
      TaskPolicyConfig({{
                           {Location(Wildcard()),
                            CreateExpectedRule({}, {}, GetAllActorTools())},
                       }},
                       ClientTool(RuleMetadata::CAPABILITY_NAVIGATE)));
}

TEST_F(ActorProtoConversionTest, FiltersOutMalformedRules_EmptyLocationRule) {
  AgentContainerConfig proto;
  auto* rule = proto.add_location_rules();
  rule->mutable_metadata()->add_capabilities(RuleMetadata::CAPABILITY_ALL);
  rule->mutable_metadata()->add_accessible_resources(
      RuleMetadata::RESOURCE_SESSION);

  auto* valid_rule = proto.add_location_rules();
  valid_rule->mutable_location()->mutable_wildcard();
  valid_rule->mutable_metadata()->add_capabilities(
      RuleMetadata::CAPABILITY_ALL);

  EXPECT_EQ(
      ConvertAgentContainerConfig(proto),
      TaskPolicyConfig({{
                           {Location(Wildcard()),
                            CreateExpectedRule({}, {}, GetAllActorTools())},
                       }},
                       ClientTool(RuleMetadata::CAPABILITY_NAVIGATE)));
}

TEST_F(ActorProtoConversionTest,
       FiltersOutMalformedRules_SiteEmptyNavigationSource) {
  AgentContainerConfig proto;
  auto* rule = proto.add_location_rules();
  rule->mutable_metadata()->add_capabilities(RuleMetadata::CAPABILITY_ALL);
  rule->mutable_metadata()->add_accessible_resources(
      RuleMetadata::RESOURCE_SESSION);

  auto* site = rule->mutable_location()->mutable_site();
  site->set_domain("example.com");
  site->set_protocol(Protocol::PROTOCOL_HTTPS);

  rule->add_navigation_sources();

  auto* valid_rule = proto.add_location_rules();
  valid_rule->mutable_location()->mutable_wildcard();
  valid_rule->mutable_metadata()->add_capabilities(
      RuleMetadata::CAPABILITY_ALL);

  EXPECT_EQ(
      ConvertAgentContainerConfig(proto),
      TaskPolicyConfig({{
                           {Location(Wildcard()),
                            CreateExpectedRule({}, {}, GetAllActorTools())},
                       }},
                       ClientTool(RuleMetadata::CAPABILITY_NAVIGATE)));
}

TEST_F(ActorProtoConversionTest, ValidateActionsAreScriptTools_EmptyActions) {
  optimization_guide::proto::Actions actions;
  EXPECT_TRUE(ValidateActionsAreScriptTools(actions));
}

TEST_F(ActorProtoConversionTest,
       ValidateActionsAreScriptTools_OnlyScriptTools) {
  optimization_guide::proto::Actions actions;
  auto* action1 = actions.add_actions();
  action1->mutable_script_tool();
  auto* action2 = actions.add_actions();
  action2->mutable_script_tool();

  EXPECT_TRUE(ValidateActionsAreScriptTools(actions));
}

TEST_F(ActorProtoConversionTest,
       ValidateActionsAreScriptTools_NonScriptToolAction) {
  optimization_guide::proto::Actions actions;
  auto* action = actions.add_actions();
  action->mutable_wait();

  EXPECT_FALSE(ValidateActionsAreScriptTools(actions));
}

TEST_F(ActorProtoConversionTest, ValidateActionsAreScriptTools_MixedActions) {
  optimization_guide::proto::Actions actions;
  auto* action1 = actions.add_actions();
  action1->mutable_script_tool();
  auto* action2 = actions.add_actions();
  action2->mutable_click();

  EXPECT_FALSE(ValidateActionsAreScriptTools(actions));
}

TEST_F(
    ActorProtoConversionTest,
    BuildToolRequest_ScriptTool_ValidProto_CreatesRequestWithCorrectParameters) {
  base::UnguessableToken token = base::UnguessableToken::Create();
  optimization_guide::proto::Actions actions =
      CreateActionsWithScriptTool(/*tab_id=*/100, token.ToString());

  BuildToolRequestResult requests = BuildToolRequest(actions);
  ASSERT_TRUE(requests.has_value());
  ASSERT_EQ(requests.value().size(), 1u);

  ToolRequest& created_request = *requests.value().front();
  EXPECT_EQ(ScriptToolRequest::kName, created_request.Name());

  const ScriptToolRequest& script_request =
      static_cast<const ScriptToolRequest&>(created_request);
  EXPECT_EQ(100, script_request.GetActorSurfaceHandle().raw_value());
  EXPECT_EQ(token, script_request.GetTargetDocumentIdForTesting());
  EXPECT_EQ("echo", script_request.GetNameForTesting());
  EXPECT_EQ(R"({"text":"sample_input"})",
            script_request.GetInputArgumentsForTesting());
}

TEST_F(ActorProtoConversionTest, BuildToolRequest_Wait_ObserveIdIsSurfaceId) {
  // `observe_tab_id` holds a surface ID, which need not resolve to a surface.
  const ActorSurfaceHandle observe_actor_surface_handle =
      ActorSurfaceHandle::CreateForTesting();
  optimization_guide::proto::Actions actions;
  actions.add_actions()->mutable_wait()->set_observe_tab_id(
      observe_actor_surface_handle.raw_value());

  BuildToolRequestResult requests = BuildToolRequest(actions);
  ASSERT_TRUE(requests.has_value());
  ASSERT_EQ(requests.value().size(), 1u);
  const ToolRequest& request = *requests.value().front();
  EXPECT_EQ(WaitToolRequest::kName, request.Name());
  EXPECT_EQ(request.GetActorSurfaceForValidation(),
            observe_actor_surface_handle);
  EXPECT_TRUE(request.RequiresUrlCheckInCurrentTab());
}

TEST_F(ActorProtoConversionTest, BuildToolRequest_Wait_NoObserveId) {
  optimization_guide::proto::Actions actions;
  actions.add_actions()->mutable_wait();

  BuildToolRequestResult requests = BuildToolRequest(actions);
  ASSERT_TRUE(requests.has_value());
  ASSERT_EQ(requests.value().size(), 1u);
  const ToolRequest& request = *requests.value().front();
  EXPECT_TRUE(request.GetActorSurfaceForValidation().is_null());
  EXPECT_FALSE(request.RequiresUrlCheckInCurrentTab());
}

TEST_F(ActorProtoConversionTest,
       BuildToolRequest_ScriptTool_MissingDocumentIdentifier_ReturnsError) {
  optimization_guide::proto::Actions actions = CreateActionsWithScriptTool(
      /*tab_id=*/100, /*document_identifier=*/std::nullopt);

  EXPECT_THAT(BuildToolRequest(actions),
              base::test::ErrorIs(testing::Pair(
                  0u, mojom::ActionResultCode::kArgumentsInvalid)));
}

TEST_F(ActorProtoConversionTest,
       BuildToolRequest_ScriptTool_InvalidDocumentIdentifier_ReturnsError) {
  optimization_guide::proto::Actions actions =
      CreateActionsWithScriptTool(/*tab_id=*/100, "invalid_token");

  EXPECT_THAT(BuildToolRequest(actions),
              base::test::ErrorIs(testing::Pair(
                  0u, mojom::ActionResultCode::kArgumentsInvalid)));
}

TEST_F(ActorProtoConversionTest,
       BuildToolRequest_ScriptTool_MissingTabId_ReturnsError) {
  base::UnguessableToken token = base::UnguessableToken::Create();
  optimization_guide::proto::Actions actions =
      CreateActionsWithScriptTool(/*tab_id=*/std::nullopt, token.ToString());

  EXPECT_THAT(BuildToolRequest(actions),
              base::test::ErrorIs(testing::Pair(
                  0u, mojom::ActionResultCode::kArgumentsInvalid)));
}

TEST_F(ActorProtoConversionTest,
       BuildToolRequest_ClickToUpload_CreatesRequestWithFiles) {
  base::test::ScopedFeatureList file_upload_feature;
  file_upload_feature.InitAndEnableFeature(kGlicActorFileUploadTool);

  optimization_guide::proto::Actions actions =
      CreateActionsWithClickToUpload(/*tab_id=*/100);
  optimization_guide::proto::ClickToUploadAction::File* file =
      actions.mutable_actions(0)->mutable_click_to_upload()->add_files();
  file->set_download_url("https://example.com/download?id=1");
  file->set_file_name("resume.pdf");

  BuildToolRequestResult requests = BuildToolRequest(actions);
  ASSERT_TRUE(requests.has_value());
  ASSERT_EQ(requests.value().size(), 1u);

  ToolRequest& created_request = *requests.value().front();
  EXPECT_EQ(FileUploadToolRequest::kName, created_request.Name());

  const FileUploadToolRequest& upload_request =
      static_cast<const FileUploadToolRequest&>(created_request);
  EXPECT_EQ(100, upload_request.GetActorSurfaceHandle().raw_value());
  ASSERT_EQ(1u, upload_request.files().size());
  const FileUploadSource& source = upload_request.files().front();
  EXPECT_EQ(FileUploadSource::Type::kUrl, source.type);
  EXPECT_EQ(GURL("https://example.com/download?id=1"), source.url);
  EXPECT_EQ("resume.pdf", source.file_name);
}

TEST_F(ActorProtoConversionTest,
       BuildToolRequest_ClickToUpload_MissingDownloadUrl_ReturnsError) {
  base::test::ScopedFeatureList file_upload_feature;
  file_upload_feature.InitAndEnableFeature(kGlicActorFileUploadTool);

  optimization_guide::proto::Actions actions =
      CreateActionsWithClickToUpload(/*tab_id=*/100);
  // A file with only display metadata cannot be fetched.
  actions.mutable_actions(0)
      ->mutable_click_to_upload()
      ->add_files()
      ->set_file_name("resume.pdf");

  EXPECT_THAT(BuildToolRequest(actions),
              base::test::ErrorIs(testing::Pair(
                  0u, mojom::ActionResultCode::kArgumentsInvalid)));
}

TEST_F(ActorProtoConversionTest,
       BuildToolRequest_ClickToUpload_NoFiles_ReturnsError) {
  base::test::ScopedFeatureList file_upload_feature;
  file_upload_feature.InitAndEnableFeature(kGlicActorFileUploadTool);

  optimization_guide::proto::Actions actions =
      CreateActionsWithClickToUpload(/*tab_id=*/100);

  EXPECT_THAT(BuildToolRequest(actions),
              base::test::ErrorIs(testing::Pair(
                  0u, mojom::ActionResultCode::kFileUploadEmptyFileList)));
}

TEST_F(ActorProtoConversionTest, ConvertRuleWithSpecificCapabilities) {
  AgentContainerConfig proto = CreateConfigProto({CreateWildcardRuleProto(
      {RuleMetadata::CAPABILITY_CLICK, RuleMetadata::CAPABILITY_TYPE},
      {RuleMetadata::RESOURCE_SESSION})});

  EXPECT_EQ(
      ConvertAgentContainerConfig(proto),
      TaskPolicyConfig(
          {{
              {Location(Wildcard()),
               CreateExpectedRule({}, {Rule::Resource::kSession},
                                  {ClientTool(RuleMetadata::CAPABILITY_CLICK),
                                   ClientTool(RuleMetadata::CAPABILITY_TYPE)})},
          }},
          ClientTool(RuleMetadata::CAPABILITY_NAVIGATE)));
}

TEST_F(ActorProtoConversionTest, ConvertRuleWithSpecificAndAllCapabilities) {
  AgentContainerConfig proto = CreateConfigProto({
      CreateWildcardRuleProto(
          {RuleMetadata::CAPABILITY_CLICK, RuleMetadata::CAPABILITY_ALL}),
      CreateHttpsSiteRuleProto("example.com", {RuleMetadata::CAPABILITY_ALL,
                                               RuleMetadata::CAPABILITY_CLICK}),
  });

  EXPECT_EQ(ConvertAgentContainerConfig(proto),
            TaskPolicyConfig(
                {{
                    {Location(Wildcard()),
                     CreateExpectedRule({}, {}, GetAllActorTools())},
                    {Location(net::SchemefulSite(GURL("https://example.com"))),
                     CreateExpectedRule({}, {}, GetAllActorTools())},
                }},
                ClientTool(RuleMetadata::CAPABILITY_NAVIGATE)));
}

TEST_F(ActorProtoConversionTest,
       ConvertRuleWithSpecificAndUnknownCapabilities) {
  AgentContainerConfig proto = CreateConfigProto({CreateWildcardRuleProto(
      {RuleMetadata::CAPABILITY_UNKNOWN, RuleMetadata::CAPABILITY_CLICK})});

  EXPECT_EQ(ConvertAgentContainerConfig(proto),
            TaskPolicyConfig(
                {{
                    {Location(Wildcard()),
                     CreateExpectedRule(
                         {}, {}, {ClientTool(RuleMetadata::CAPABILITY_CLICK)})},
                }},
                ClientTool(RuleMetadata::CAPABILITY_NAVIGATE)));
}

TEST_F(ActorProtoConversionTest, ConvertRuleWithOnlyUnknownCapability) {
  AgentContainerConfig proto = CreateConfigProto(
      {CreateWildcardRuleProto({RuleMetadata::CAPABILITY_UNKNOWN})});

  EXPECT_EQ(ConvertAgentContainerConfig(proto),
            TaskPolicyConfig(
                {{
                    {Location(Wildcard()), CreateExpectedRule({}, {}, {})},
                }},
                ClientTool(RuleMetadata::CAPABILITY_NAVIGATE)));
}

TEST_F(ActorProtoConversionTest, ConvertRuleWithDuplicateCapabilities) {
  AgentContainerConfig proto = CreateConfigProto({CreateWildcardRuleProto(
      {RuleMetadata::CAPABILITY_CLICK, RuleMetadata::CAPABILITY_CLICK})});

  EXPECT_EQ(ConvertAgentContainerConfig(proto),
            TaskPolicyConfig(
                {{
                    {Location(Wildcard()),
                     CreateExpectedRule(
                         {}, {}, {ClientTool(RuleMetadata::CAPABILITY_CLICK)})},
                }},
                ClientTool(RuleMetadata::CAPABILITY_NAVIGATE)));
}

TEST_F(ActorProtoConversionTest, GetClientToolForRequest) {
  ClickToolRequest click_req(
      ActorSurfaceHandle::CreateForTesting(), PageTarget(gfx::Point(0, 0)),
      mojom::ClickType::kLeft, mojom::ClickCount::kSingle);
  EXPECT_EQ(GetClientToolForRequest(click_req),
            ClientTool(RuleMetadata::CAPABILITY_CLICK));

  WaitToolRequest wait_req(base::Seconds(1),
                           ActorSurfaceHandle::CreateForTesting());
  EXPECT_EQ(GetClientToolForRequest(wait_req),
            ClientTool(RuleMetadata::CAPABILITY_WAIT));

  HistoryBackToolRequest back_req(ActorSurfaceHandle::CreateForTesting());
  EXPECT_EQ(GetClientToolForRequest(back_req),
            ClientTool(RuleMetadata::CAPABILITY_BACK));

  HistoryForwardToolRequest forward_req(ActorSurfaceHandle::CreateForTesting());
  EXPECT_EQ(GetClientToolForRequest(forward_req),
            ClientTool(RuleMetadata::CAPABILITY_FORWARD));

  CreateTabToolRequest create_tab_req(
      /*window_id=*/1, ::ui::mojom::WindowOpenDisposition::kNewForegroundTab);
  EXPECT_EQ(GetClientToolForRequest(create_tab_req),
            ClientTool(RuleMetadata::CAPABILITY_CREATE_TAB));

  ActivateTabToolRequest activate_tab_req(ActorSurfaceHandle::FromRawValue(1));
  EXPECT_EQ(GetClientToolForRequest(activate_tab_req),
            ClientTool(RuleMetadata::CAPABILITY_ACTIVATE_TAB));

  CloseTabToolRequest close_tab_req(ActorSurfaceHandle::FromRawValue(1));
  EXPECT_EQ(GetClientToolForRequest(close_tab_req),
            ClientTool(RuleMetadata::CAPABILITY_CLOSE_TAB));

  ChangePasswordToolRequest change_password_req(
      ActorSurfaceHandle::CreateForTesting(),
      /*current_password_field=*/std::nullopt,
      /*new_password_field=*/PageTarget(gfx::Point(0, 0)),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/std::nullopt);
  EXPECT_EQ(GetClientToolForRequest(change_password_req),
            ClientTool(RuleMetadata::CAPABILITY_CHANGE_PASSWORD));

  ExecuteJsToolRequest execute_js_req(ActorSurfaceHandle::CreateForTesting(),
                                      base::UnguessableToken::Create(),
                                      /*script_code=*/"1 + 1");
  EXPECT_EQ(GetClientToolForRequest(execute_js_req),
            ClientTool(RuleMetadata::CAPABILITY_EXECUTE_JS));
}

TEST_F(ActorProtoConversionTest, GetClientToolForRequest_NoCapability) {
  ReloadPageToolRequest reload_req(ActorSurfaceHandle::CreateForTesting());
  EXPECT_EQ(GetClientToolForRequest(reload_req),
            ClientTool(RuleMetadata::CAPABILITY_UNKNOWN));
  EXPECT_FALSE(GetAllActorTools().contains(
      ClientTool(RuleMetadata::CAPABILITY_UNKNOWN)));
}

TEST_F(
    ActorProtoConversionTest,
    BuildToolRequest_ChangePassword_ValidProto_CreatesRequestWithCorrectParameters) {
  base::test::ScopedFeatureList change_password_feature;
  change_password_feature.InitAndEnableFeature(
      password_manager::features::kChangePasswordTool);

  optimization_guide::proto::Actions actions;
  optimization_guide::proto::ChangePasswordAction* change_password_action =
      actions.add_actions()->mutable_change_password();
  change_password_action->set_tab_id(100);
  SetDomNodeTarget(change_password_action->mutable_current_password_field(), 10,
                   "doc_token_1");
  SetDomNodeTarget(change_password_action->mutable_new_password_field(), 20,
                   "doc_token_1");
  SetDomNodeTarget(change_password_action->mutable_confirm_new_password_field(),
                   30, "doc_token_1");

  ASSERT_OK_AND_ASSIGN(std::vector<std::unique_ptr<ToolRequest>> requests,
                       BuildToolRequest(actions));
  ASSERT_EQ(requests.size(), 1u);

  ToolRequest& created_request = *requests.front();
  EXPECT_EQ(ChangePasswordToolRequest::kName, created_request.Name());

  const ChangePasswordToolRequest& change_password_request =
      static_cast<const ChangePasswordToolRequest&>(created_request);
  EXPECT_EQ(100, change_password_request.GetActorSurfaceHandle().raw_value());
  EXPECT_EQ(
      change_password_request.GetCurrentPasswordFieldForTesting(),
      PageTarget(DomNode{.node_id = 10, .document_identifier = "doc_token_1"}));
  EXPECT_EQ(
      change_password_request.GetNewPasswordFieldForTesting(),
      PageTarget(DomNode{.node_id = 20, .document_identifier = "doc_token_1"}));
  EXPECT_EQ(
      change_password_request.GetConfirmNewPasswordFieldForTesting(),
      PageTarget(DomNode{.node_id = 30, .document_identifier = "doc_token_1"}));
}

TEST_F(ActorProtoConversionTest,
       BuildToolRequest_ChangePassword_PartialPasswordFields_Succeeds) {
  base::test::ScopedFeatureList change_password_feature;
  change_password_feature.InitAndEnableFeature(
      password_manager::features::kChangePasswordTool);

  optimization_guide::proto::Actions actions;
  optimization_guide::proto::ChangePasswordAction* change_password_action =
      actions.add_actions()->mutable_change_password();
  change_password_action->set_tab_id(100);
  SetDomNodeTarget(change_password_action->mutable_new_password_field(), 20,
                   "doc_token_1");

  ASSERT_OK_AND_ASSIGN(std::vector<std::unique_ptr<ToolRequest>> requests,
                       BuildToolRequest(actions));
  ASSERT_EQ(requests.size(), 1u);

  const ChangePasswordToolRequest& change_password_request =
      static_cast<const ChangePasswordToolRequest&>(*requests.front());
  EXPECT_EQ(change_password_request.GetCurrentPasswordFieldForTesting(),
            std::nullopt);
  EXPECT_EQ(
      change_password_request.GetNewPasswordFieldForTesting(),
      PageTarget(DomNode{.node_id = 20, .document_identifier = "doc_token_1"}));
  EXPECT_EQ(change_password_request.GetConfirmNewPasswordFieldForTesting(),
            std::nullopt);
  EXPECT_EQ(change_password_request.GetConfirmButtonForTesting(), std::nullopt);
}

TEST_F(ActorProtoConversionTest,
       BuildToolRequest_ChangePassword_FlagDisabled_ReturnsError) {
  base::test::ScopedFeatureList change_password_feature;
  change_password_feature.InitAndDisableFeature(
      password_manager::features::kChangePasswordTool);

  optimization_guide::proto::Actions actions;
  optimization_guide::proto::ChangePasswordAction* change_password_action =
      actions.add_actions()->mutable_change_password();
  change_password_action->set_tab_id(100);
  SetDomNodeTarget(change_password_action->mutable_new_password_field(), 20,
                   "doc_token_1");

  EXPECT_THAT(BuildToolRequest(actions),
              base::test::ErrorIs(testing::Pair(
                  0u, mojom::ActionResultCode::kArgumentsInvalid)));
}

TEST_F(ActorProtoConversionTest,
       BuildToolRequest_ChangePassword_MissingTabId_ReturnsError) {
  base::test::ScopedFeatureList change_password_feature;
  change_password_feature.InitAndEnableFeature(
      password_manager::features::kChangePasswordTool);

  optimization_guide::proto::Actions actions;
  optimization_guide::proto::ChangePasswordAction* change_password_action =
      actions.add_actions()->mutable_change_password();
  SetDomNodeTarget(change_password_action->mutable_new_password_field(), 20,
                   "doc_token_1");

  EXPECT_THAT(BuildToolRequest(actions),
              base::test::ErrorIs(testing::Pair(
                  0u, mojom::ActionResultCode::kArgumentsInvalid)));
}

TEST_F(ActorProtoConversionTest,
       BuildToolRequest_ChangePassword_MissingAllPasswordFields_ReturnsError) {
  base::test::ScopedFeatureList change_password_feature;
  change_password_feature.InitAndEnableFeature(
      password_manager::features::kChangePasswordTool);

  optimization_guide::proto::Actions actions;
  optimization_guide::proto::ChangePasswordAction* change_password_action =
      actions.add_actions()->mutable_change_password();
  change_password_action->set_tab_id(100);
  SetDomNodeTarget(change_password_action->mutable_confirm_button(), 40,
                   "doc_token_1");

  EXPECT_THAT(BuildToolRequest(actions),
              base::test::ErrorIs(testing::Pair(
                  0u, mojom::ActionResultCode::kArgumentsInvalid)));
}

TEST_F(
    ActorProtoConversionTest,
    BuildToolRequest_ChangePassword_InvalidCurrentPasswordFieldTarget_ReturnsError) {
  base::test::ScopedFeatureList change_password_feature;
  change_password_feature.InitAndEnableFeature(
      password_manager::features::kChangePasswordTool);

  optimization_guide::proto::Actions actions;
  optimization_guide::proto::ChangePasswordAction* change_password_action =
      actions.add_actions()->mutable_change_password();
  change_password_action->set_tab_id(100);
  // Empty ActionTarget without content_node_id or coordinate is invalid.
  change_password_action->mutable_current_password_field();

  EXPECT_THAT(BuildToolRequest(actions),
              base::test::ErrorIs(testing::Pair(
                  0u, mojom::ActionResultCode::kArgumentsInvalid)));
}

TEST_F(
    ActorProtoConversionTest,
    BuildToolRequest_ChangePassword_InvalidNewPasswordFieldTarget_ReturnsError) {
  base::test::ScopedFeatureList change_password_feature;
  change_password_feature.InitAndEnableFeature(
      password_manager::features::kChangePasswordTool);

  optimization_guide::proto::Actions actions;
  optimization_guide::proto::ChangePasswordAction* change_password_action =
      actions.add_actions()->mutable_change_password();
  change_password_action->set_tab_id(100);
  change_password_action->mutable_new_password_field();

  EXPECT_THAT(BuildToolRequest(actions),
              base::test::ErrorIs(testing::Pair(
                  0u, mojom::ActionResultCode::kArgumentsInvalid)));
}

TEST_F(
    ActorProtoConversionTest,
    BuildToolRequest_ChangePassword_InvalidConfirmNewPasswordFieldTarget_ReturnsError) {
  base::test::ScopedFeatureList change_password_feature;
  change_password_feature.InitAndEnableFeature(
      password_manager::features::kChangePasswordTool);

  optimization_guide::proto::Actions actions;
  optimization_guide::proto::ChangePasswordAction* change_password_action =
      actions.add_actions()->mutable_change_password();
  change_password_action->set_tab_id(100);
  change_password_action->mutable_confirm_new_password_field();

  EXPECT_THAT(BuildToolRequest(actions),
              base::test::ErrorIs(testing::Pair(
                  0u, mojom::ActionResultCode::kArgumentsInvalid)));
}

TEST_F(
    ActorProtoConversionTest,
    BuildToolRequest_ChangePassword_InvalidConfirmButtonTarget_ReturnsError) {
  base::test::ScopedFeatureList change_password_feature;
  change_password_feature.InitAndEnableFeature(
      password_manager::features::kChangePasswordTool);

  optimization_guide::proto::Actions actions;
  optimization_guide::proto::ChangePasswordAction* change_password_action =
      actions.add_actions()->mutable_change_password();
  change_password_action->set_tab_id(100);
  SetDomNodeTarget(change_password_action->mutable_new_password_field(), 20,
                   "doc_token_1");
  change_password_action->mutable_confirm_button();

  EXPECT_THAT(BuildToolRequest(actions),
              base::test::ErrorIs(testing::Pair(
                  0u, mojom::ActionResultCode::kArgumentsInvalid)));
}

TEST_F(ActorProtoConversionTest, ToAnnotatedPageContentResult) {
  using optimization_guide::AIPageContentExtractionStatus;
  using optimization_guide::proto::TabObservation;

  EXPECT_EQ(
      ToAnnotatedPageContentResult(AIPageContentExtractionStatus::kSuccess),
      TabObservation::ANNOTATED_PAGE_CONTENT_OK);
  EXPECT_EQ(ToAnnotatedPageContentResult(
                AIPageContentExtractionStatus::kMainFrameTimeout),
            TabObservation::ANNOTATED_PAGE_CONTENT_TIMEOUT);
  EXPECT_EQ(
      ToAnnotatedPageContentResult(AIPageContentExtractionStatus::kUnknown),
      TabObservation::ANNOTATED_PAGE_CONTENT_ERROR);
  EXPECT_EQ(ToAnnotatedPageContentResult(
                AIPageContentExtractionStatus::kMainFrameNotLive),
            TabObservation::ANNOTATED_PAGE_CONTENT_ERROR);
  EXPECT_EQ(ToAnnotatedPageContentResult(
                AIPageContentExtractionStatus::
                    kMainFrameEmptyOrDisconnectedRendererResponse),
            TabObservation::ANNOTATED_PAGE_CONTENT_ERROR);
}

TEST_F(ActorProtoConversionTest, ToScreenshotResult) {
  using optimization_guide::proto::TabObservation;
  using page_content_annotations::ScreenshotCaptureStatus;

  EXPECT_EQ(ToScreenshotResult(ScreenshotCaptureStatus::kSuccess),
            TabObservation::SCREENSHOT_OK);
  EXPECT_EQ(ToScreenshotResult(ScreenshotCaptureStatus::kTimeout),
            TabObservation::SCREENSHOT_TIMEOUT);
  EXPECT_EQ(ToScreenshotResult(ScreenshotCaptureStatus::kUnknown),
            TabObservation::SCREENSHOT_ERROR);
  EXPECT_EQ(ToScreenshotResult(ScreenshotCaptureStatus::kNoViewOrSurface),
            TabObservation::SCREENSHOT_ERROR);
  EXPECT_EQ(ToScreenshotResult(ScreenshotCaptureStatus::kCopyFromSurfaceError),
            TabObservation::SCREENSHOT_ERROR);
  EXPECT_EQ(ToScreenshotResult(ScreenshotCaptureStatus::kEncodingError),
            TabObservation::SCREENSHOT_ERROR);
  EXPECT_EQ(
      ToScreenshotResult(ScreenshotCaptureStatus::kBlockedByEnterprisePolicy),
      TabObservation::SCREENSHOT_ERROR);
}

TEST_F(ActorProtoConversionTest, BuildToolRequest_Navigate_WithTabId) {
  optimization_guide::proto::Actions actions;
  optimization_guide::proto::NavigateAction* navigate_action =
      actions.add_actions()->mutable_navigate();
  navigate_action->set_tab_id(42);
  navigate_action->set_url("https://example.com");

  ASSERT_OK_AND_ASSIGN(std::vector<std::unique_ptr<ToolRequest>> requests,
                       BuildToolRequest(actions));
  ASSERT_EQ(requests.size(), 1u);
  ASSERT_EQ(OpenUrlToolRequest::kName, requests.front()->Name());
  const auto& request = static_cast<const OpenUrlToolRequest&>(*requests[0]);
  EXPECT_EQ(42, request.GetActorSurfaceHandle().raw_value());
  EXPECT_EQ(request.target_tab(), OpenUrlToolRequest::TargetTab::kExistingTab);
}

TEST_F(ActorProtoConversionTest, BuildToolRequest_Navigate_NoTabFails) {
  optimization_guide::proto::Actions zero_tab_actions;
  optimization_guide::proto::NavigateAction* zero_tab_navigate =
      zero_tab_actions.add_actions()->mutable_navigate();
  zero_tab_navigate->set_tab_id(0);
  zero_tab_navigate->set_url("https://example.com");

  optimization_guide::proto::Actions unset_tab_actions;
  unset_tab_actions.add_actions()->mutable_navigate()->set_url(
      "https://example.com");

  for (const auto* actions : {&zero_tab_actions, &unset_tab_actions}) {
    auto result = BuildToolRequest(*actions);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().first, 0u);
    EXPECT_EQ(result.error().second,
              mojom::ActionResultCode::kArgumentsInvalid);
  }
}

TEST_F(ActorProtoConversionTest, BuildToolRequest_Navigate_NewSurface) {
  optimization_guide::proto::Actions actions;
  optimization_guide::proto::NavigateAction* navigate_action =
      actions.add_actions()->mutable_navigate();
  navigate_action->set_url("https://example.com");
  navigate_action->mutable_new_surface();

  ASSERT_OK_AND_ASSIGN(std::vector<std::unique_ptr<ToolRequest>> requests,
                       BuildToolRequest(actions));
  ASSERT_EQ(requests.size(), 1u);
  ASSERT_EQ(OpenUrlToolRequest::kName, requests.front()->Name());
  const auto& request = static_cast<const OpenUrlToolRequest&>(*requests[0]);
  EXPECT_TRUE(request.GetActorSurfaceHandle().is_null());
  EXPECT_TRUE(request.open_in_new_tab());
  EXPECT_EQ(request.target_tab(),
            OpenUrlToolRequest::TargetTab::kNewBackgroundTab);
}

TEST_F(ActorProtoConversionTest, BuildToolRequest_Navigate_MissingUrlFails) {
  optimization_guide::proto::Actions tab_actions;
  tab_actions.add_actions()->mutable_navigate()->set_tab_id(42);

  optimization_guide::proto::Actions new_surface_actions;
  new_surface_actions.add_actions()->mutable_navigate()->mutable_new_surface();

  for (const auto* actions : {&tab_actions, &new_surface_actions}) {
    auto result = BuildToolRequest(*actions);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().second,
              mojom::ActionResultCode::kArgumentsInvalid);
  }
}

TEST_F(ActorProtoConversionTest, CopyExecuteJsResults_PopulatesProto) {
  std::vector<ToolResultWithLatencyInfo> action_results;
  base::TimeTicks now = base::TimeTicks::Now();
  mojom::ActionResultPtr result = MakeOkResult();
  result->execute_js_response =
      mojom::ExecuteJsResponse::New("\"hello world\"", /*truncated=*/false,
                                    /*js_error_message=*/std::nullopt,
                                    /*console_logs=*/"");
  action_results.emplace_back(now, now, std::move(result));

  optimization_guide::proto::ActionsResult actions_result;
  CopyExecuteJsResults(actions_result, action_results);

  ASSERT_EQ(actions_result.execute_js_results_size(), 1);
  EXPECT_EQ(actions_result.execute_js_results(0).index_of_execute_js_action(),
            0);
  EXPECT_EQ(actions_result.execute_js_results(0).result(), "\"hello world\"");
  EXPECT_FALSE(actions_result.execute_js_results(0).truncated());
  EXPECT_FALSE(actions_result.execute_js_results(0).has_js_error_message());
  EXPECT_FALSE(actions_result.execute_js_results(0).has_console_logs());
}

TEST_F(ActorProtoConversionTest,
       CopyExecuteJsResults_CopiesConsoleLogsOnSuccess) {
  std::vector<ToolResultWithLatencyInfo> action_results;
  base::TimeTicks now = base::TimeTicks::Now();
  mojom::ActionResultPtr result = MakeOkResult();
  result->execute_js_response = mojom::ExecuteJsResponse::New(
      "42", /*truncated=*/false,
      /*js_error_message=*/std::nullopt, "[log] step 1\n[warn] caution");
  action_results.emplace_back(now, now, std::move(result));

  optimization_guide::proto::ActionsResult actions_result;
  CopyExecuteJsResults(actions_result, action_results);

  ASSERT_EQ(actions_result.execute_js_results_size(), 1);
  const optimization_guide::proto::ExecuteJsResult& execute_js_result =
      actions_result.execute_js_results(0);
  EXPECT_EQ(execute_js_result.index_of_execute_js_action(), 0);
  EXPECT_EQ(execute_js_result.result(), "42");
  EXPECT_FALSE(execute_js_result.truncated());
  EXPECT_FALSE(execute_js_result.has_js_error_message());
  ASSERT_TRUE(execute_js_result.has_console_logs());
  EXPECT_EQ(execute_js_result.console_logs(), "[log] step 1\n[warn] caution");
}

TEST_F(ActorProtoConversionTest, CopyExecuteJsResults_KeepsJsErrorMessage) {
  std::vector<ToolResultWithLatencyInfo> action_results;
  base::TimeTicks now = base::TimeTicks::Now();
  mojom::ActionResultPtr result =
      MakeResult(mojom::ActionResultCode::kExecuteJsScriptFailed,
                 /*requires_page_stabilization=*/false, "Script failed");
  result->execute_js_response = mojom::ExecuteJsResponse::New(
      /*result=*/"", /*truncated=*/false, "Error: test_error",
      /*console_logs=*/"");
  action_results.emplace_back(now, now, std::move(result));

  optimization_guide::proto::ActionsResult actions_result;
  CopyExecuteJsResults(actions_result, action_results);

  ASSERT_EQ(actions_result.execute_js_results_size(), 1);
  const optimization_guide::proto::ExecuteJsResult& execute_js_result =
      actions_result.execute_js_results(0);
  EXPECT_EQ(execute_js_result.index_of_execute_js_action(), 0);
  EXPECT_EQ(execute_js_result.js_error_message(), "Error: test_error");
  EXPECT_FALSE(execute_js_result.has_result());
  EXPECT_FALSE(execute_js_result.has_truncated());
  EXPECT_FALSE(execute_js_result.has_console_logs());
}

TEST_F(ActorProtoConversionTest,
       CopyExecuteJsResults_CopiesConsoleLogsWithJsError) {
  std::vector<ToolResultWithLatencyInfo> action_results;
  base::TimeTicks now = base::TimeTicks::Now();
  mojom::ActionResultPtr result =
      MakeResult(mojom::ActionResultCode::kExecuteJsScriptFailed,
                 /*requires_page_stabilization=*/false, "Error: boom");
  result->execute_js_response = mojom::ExecuteJsResponse::New(
      /*result=*/"", /*truncated=*/false, "Error: boom",
      "[log] before throw\n[error] oops");
  action_results.emplace_back(now, now, std::move(result));

  optimization_guide::proto::ActionsResult actions_result;
  CopyExecuteJsResults(actions_result, action_results);

  ASSERT_EQ(actions_result.execute_js_results_size(), 1);
  const optimization_guide::proto::ExecuteJsResult& execute_js_result =
      actions_result.execute_js_results(0);
  EXPECT_EQ(execute_js_result.index_of_execute_js_action(), 0);
  EXPECT_EQ(execute_js_result.js_error_message(), "Error: boom");
  ASSERT_TRUE(execute_js_result.has_console_logs());
  EXPECT_EQ(execute_js_result.console_logs(),
            "[log] before throw\n[error] oops");
  EXPECT_FALSE(execute_js_result.has_result());
  EXPECT_FALSE(execute_js_result.has_truncated());
}

TEST_F(ActorProtoConversionTest,
       CopyExecuteJsResults_CopiesConsoleLogsOnFailureWithoutJsError) {
  std::vector<ToolResultWithLatencyInfo> action_results;
  base::TimeTicks now = base::TimeTicks::Now();
  mojom::ActionResultPtr result =
      MakeResult(mojom::ActionResultCode::kExecuteJsTimeout,
                 /*requires_page_stabilization=*/false, "Timed out");
  result->execute_js_response = mojom::ExecuteJsResponse::New(
      /*result=*/"", /*truncated=*/false, /*js_error_message=*/std::nullopt,
      "[log] breadcrumb before timeout");
  action_results.emplace_back(now, now, std::move(result));

  optimization_guide::proto::ActionsResult actions_result;
  CopyExecuteJsResults(actions_result, action_results);

  ASSERT_EQ(actions_result.execute_js_results_size(), 1);
  const optimization_guide::proto::ExecuteJsResult& execute_js_result =
      actions_result.execute_js_results(0);
  EXPECT_EQ(execute_js_result.index_of_execute_js_action(), 0);
  EXPECT_FALSE(execute_js_result.has_js_error_message());
  ASSERT_TRUE(execute_js_result.has_console_logs());
  EXPECT_EQ(execute_js_result.console_logs(),
            "[log] breadcrumb before timeout");
  EXPECT_FALSE(execute_js_result.has_result());
  EXPECT_FALSE(execute_js_result.has_truncated());
}

// Failures without a JavaScript error or console output from the renderer,
// e.g. ones the browser reports, aren't ExecuteJs results, even with a partial
// response.
TEST_F(ActorProtoConversionTest,
       CopyExecuteJsResults_IgnoresFailuresWithoutJsErrorOrConsoleLogs) {
  std::vector<ToolResultWithLatencyInfo> action_results;
  base::TimeTicks now = base::TimeTicks::Now();
  mojom::ActionResultPtr result =
      MakeResult(mojom::ActionResultCode::kExecuteJsScriptFailed,
                 /*requires_page_stabilization=*/false, "Script failed");
  result->execute_js_response = mojom::ExecuteJsResponse::New(
      "partial", /*truncated=*/false, /*js_error_message=*/std::nullopt,
      /*console_logs=*/"");
  action_results.emplace_back(now, now, std::move(result));

  mojom::ActionResultPtr timeout_result =
      MakeResult(mojom::ActionResultCode::kExecuteJsTimeout,
                 /*requires_page_stabilization=*/false, "Timed out");
  timeout_result->execute_js_response = mojom::ExecuteJsResponse::New(
      "partial", /*truncated=*/false, /*js_error_message=*/std::nullopt,
      /*console_logs=*/"");
  action_results.emplace_back(now, now, std::move(timeout_result));

  optimization_guide::proto::ActionsResult actions_result;
  CopyExecuteJsResults(actions_result, action_results);

  EXPECT_EQ(actions_result.execute_js_results_size(), 0);
}

TEST_F(ActorProtoConversionTest, CopyExecuteJsResults_IndexesByAction) {
  std::vector<ToolResultWithLatencyInfo> action_results;
  base::TimeTicks now = base::TimeTicks::Now();
  // An action that isn't ExecuteJs, followed by three ExecuteJs actions.
  action_results.emplace_back(now, now, MakeOkResult());
  mojom::ActionResultPtr first = MakeOkResult();
  first->execute_js_response = mojom::ExecuteJsResponse::New(
      "1", /*truncated=*/false, /*js_error_message=*/std::nullopt,
      /*console_logs=*/"");
  action_results.emplace_back(now, now, std::move(first));
  mojom::ActionResultPtr second = MakeOkResult();
  second->execute_js_response = mojom::ExecuteJsResponse::New(
      "\"abc", /*truncated=*/true, /*js_error_message=*/std::nullopt,
      "[log] partial");
  action_results.emplace_back(now, now, std::move(second));
  mojom::ActionResultPtr third =
      MakeResult(mojom::ActionResultCode::kExecuteJsTimeout,
                 /*requires_page_stabilization=*/false, "Timed out");
  third->execute_js_response = mojom::ExecuteJsResponse::New(
      /*result=*/"", /*truncated=*/false, /*js_error_message=*/std::nullopt,
      "[log] timeout_log");
  action_results.emplace_back(now, now, std::move(third));

  optimization_guide::proto::ActionsResult actions_result;
  CopyExecuteJsResults(actions_result, action_results);

  ASSERT_EQ(actions_result.execute_js_results_size(), 3);
  EXPECT_EQ(actions_result.execute_js_results(0).index_of_execute_js_action(),
            1);
  EXPECT_EQ(actions_result.execute_js_results(0).result(), "1");
  EXPECT_FALSE(actions_result.execute_js_results(0).truncated());
  EXPECT_FALSE(actions_result.execute_js_results(0).has_console_logs());
  EXPECT_EQ(actions_result.execute_js_results(1).index_of_execute_js_action(),
            2);
  EXPECT_EQ(actions_result.execute_js_results(1).result(), "\"abc");
  EXPECT_TRUE(actions_result.execute_js_results(1).truncated());
  ASSERT_TRUE(actions_result.execute_js_results(1).has_console_logs());
  EXPECT_EQ(actions_result.execute_js_results(1).console_logs(),
            "[log] partial");
  EXPECT_EQ(actions_result.execute_js_results(2).index_of_execute_js_action(),
            3);
  EXPECT_FALSE(actions_result.execute_js_results(2).has_result());
  EXPECT_FALSE(actions_result.execute_js_results(2).has_truncated());
  EXPECT_FALSE(actions_result.execute_js_results(2).has_js_error_message());
  ASSERT_TRUE(actions_result.execute_js_results(2).has_console_logs());
  EXPECT_EQ(actions_result.execute_js_results(2).console_logs(),
            "[log] timeout_log");
}

TEST_F(ActorProtoConversionTest,
       CopyExecuteJsResults_PopulatesJavaScriptDialogs) {
  using ProtoDialog =
      optimization_guide::proto::ExecuteJsResult::JavaScriptDialog;
  std::vector<ToolResultWithLatencyInfo> action_results;
  base::TimeTicks now = base::TimeTicks::Now();
  mojom::ActionResultPtr result = MakeOkResult();
  result->execute_js_response =
      mojom::ExecuteJsResponse::New("true", /*truncated=*/false,
                                    /*js_error_message=*/std::nullopt,
                                    /*console_logs=*/"");
  action_results.emplace_back(
      now, now, std::move(result), /*tool_name=*/"",
      std::vector<InterceptedJavaScriptDialog>{
          {JavaScriptDialogType::kAlert, "Successfully added to waitlist"},
          {JavaScriptDialogType::kConfirm, "Confirm delete?"},
          {JavaScriptDialogType::kPrompt, "Enter name:"},
      });

  optimization_guide::proto::ActionsResult actions_result;
  CopyExecuteJsResults(actions_result, action_results);

  ASSERT_EQ(actions_result.execute_js_results_size(), 1);
  const auto& execute_js_result = actions_result.execute_js_results(0);
  EXPECT_EQ(execute_js_result.index_of_execute_js_action(), 0);
  EXPECT_EQ(execute_js_result.result(), "true");
  ASSERT_EQ(execute_js_result.javascript_dialogs_size(), 3);
  EXPECT_EQ(execute_js_result.javascript_dialogs(0).type(),
            ProtoDialog::TYPE_ALERT);
  EXPECT_EQ(execute_js_result.javascript_dialogs(0).dialog_message(),
            "Successfully added to waitlist");
  EXPECT_EQ(execute_js_result.javascript_dialogs(1).type(),
            ProtoDialog::TYPE_CONFIRM);
  EXPECT_EQ(execute_js_result.javascript_dialogs(1).dialog_message(),
            "Confirm delete?");
  EXPECT_EQ(execute_js_result.javascript_dialogs(2).type(),
            ProtoDialog::TYPE_PROMPT);
  EXPECT_EQ(execute_js_result.javascript_dialogs(2).dialog_message(),
            "Enter name:");
}

TEST_F(ActorProtoConversionTest,
       CopyExecuteJsResults_PopulatesJavaScriptDialogsOnJsError) {
  using ProtoDialog =
      optimization_guide::proto::ExecuteJsResult::JavaScriptDialog;
  std::vector<ToolResultWithLatencyInfo> action_results;
  base::TimeTicks now = base::TimeTicks::Now();
  mojom::ActionResultPtr result =
      MakeResult(mojom::ActionResultCode::kExecuteJsScriptFailed,
                 /*requires_page_stabilization=*/false, "Script failed");
  result->execute_js_response = mojom::ExecuteJsResponse::New(
      /*result=*/"", /*truncated=*/false, "Error: boom",
      /*console_logs=*/"");
  action_results.emplace_back(
      now, now, std::move(result), ExecuteJsToolRequest::kName,
      std::vector<InterceptedJavaScriptDialog>{
          {JavaScriptDialogType::kAlert, "Before error"},
      });

  optimization_guide::proto::ActionsResult actions_result;
  CopyExecuteJsResults(actions_result, action_results);

  ASSERT_EQ(actions_result.execute_js_results_size(), 1);
  const auto& execute_js_result = actions_result.execute_js_results(0);
  EXPECT_EQ(execute_js_result.js_error_message(), "Error: boom");
  ASSERT_EQ(execute_js_result.javascript_dialogs_size(), 1);
  EXPECT_EQ(execute_js_result.javascript_dialogs(0).type(),
            ProtoDialog::TYPE_ALERT);
  EXPECT_EQ(execute_js_result.javascript_dialogs(0).dialog_message(),
            "Before error");
}

TEST_F(ActorProtoConversionTest,
       CopyExecuteJsResults_PopulatesJavaScriptDialogsOnExecuteJsNavigated) {
  using ProtoDialog =
      optimization_guide::proto::ExecuteJsResult::JavaScriptDialog;
  std::vector<ToolResultWithLatencyInfo> action_results;
  base::TimeTicks now = base::TimeTicks::Now();
  mojom::ActionResultPtr result =
      MakeResult(mojom::ActionResultCode::kExecuteJsNavigated,
                 /*requires_page_stabilization=*/false, "Navigated");
  action_results.emplace_back(now, now, std::move(result),
                              ExecuteJsToolRequest::kName,
                              std::vector<InterceptedJavaScriptDialog>{
                                  {JavaScriptDialogType::kAlert, "Redirecting"},
                              });

  optimization_guide::proto::ActionsResult actions_result;
  CopyExecuteJsResults(actions_result, action_results);

  ASSERT_EQ(actions_result.execute_js_results_size(), 1);
  const auto& execute_js_result = actions_result.execute_js_results(0);
  EXPECT_EQ(execute_js_result.index_of_execute_js_action(), 0);
  EXPECT_FALSE(execute_js_result.has_result());
  EXPECT_FALSE(execute_js_result.has_js_error_message());
  ASSERT_EQ(execute_js_result.javascript_dialogs_size(), 1);
  EXPECT_EQ(execute_js_result.javascript_dialogs(0).type(),
            ProtoDialog::TYPE_ALERT);
  EXPECT_EQ(execute_js_result.javascript_dialogs(0).dialog_message(),
            "Redirecting");
}

TEST_F(ActorProtoConversionTest,
       CopyExecuteJsResults_PopulatesJavaScriptDialogsOnExecuteJsTimeout) {
  using ProtoDialog =
      optimization_guide::proto::ExecuteJsResult::JavaScriptDialog;
  std::vector<ToolResultWithLatencyInfo> action_results;
  base::TimeTicks now = base::TimeTicks::Now();
  mojom::ActionResultPtr result =
      MakeResult(mojom::ActionResultCode::kExecuteJsTimeout,
                 /*requires_page_stabilization=*/false, "Timed out");
  action_results.emplace_back(
      now, now, std::move(result), ExecuteJsToolRequest::kName,
      std::vector<InterceptedJavaScriptDialog>{
          {JavaScriptDialogType::kConfirm, "Still waiting?"},
      });

  optimization_guide::proto::ActionsResult actions_result;
  CopyExecuteJsResults(actions_result, action_results);

  ASSERT_EQ(actions_result.execute_js_results_size(), 1);
  const auto& execute_js_result = actions_result.execute_js_results(0);
  EXPECT_EQ(execute_js_result.index_of_execute_js_action(), 0);
  EXPECT_FALSE(execute_js_result.has_result());
  EXPECT_FALSE(execute_js_result.has_js_error_message());
  ASSERT_EQ(execute_js_result.javascript_dialogs_size(), 1);
  EXPECT_EQ(execute_js_result.javascript_dialogs(0).type(),
            ProtoDialog::TYPE_CONFIRM);
  EXPECT_EQ(execute_js_result.javascript_dialogs(0).dialog_message(),
            "Still waiting?");
}

TEST_F(ActorProtoConversionTest,
       CopyExecuteJsResults_PopulatesJavaScriptDialogsOnOtherExecuteJsErrors) {
  using ProtoDialog =
      optimization_guide::proto::ExecuteJsResult::JavaScriptDialog;
  std::vector<ToolResultWithLatencyInfo> action_results;
  base::TimeTicks now = base::TimeTicks::Now();

  mojom::ActionResultPtr external_failure =
      MakeResult(mojom::ActionResultCode::kUrlBlocked,
                 /*requires_page_stabilization=*/false, "Blocked");
  action_results.emplace_back(
      now, now, std::move(external_failure), ExecuteJsToolRequest::kName,
      std::vector<InterceptedJavaScriptDialog>{
          {JavaScriptDialogType::kAlert, "Before external block"},
      });

  mojom::ActionResultPtr frame_gone =
      MakeResult(mojom::ActionResultCode::kFrameWentAway,
                 /*requires_page_stabilization=*/false, "Frame gone");
  action_results.emplace_back(
      now, now, std::move(frame_gone), ExecuteJsToolRequest::kName,
      std::vector<InterceptedJavaScriptDialog>{
          {JavaScriptDialogType::kConfirm, "Closing window"},
      });

  mojom::ActionResultPtr tab_gone =
      MakeResult(mojom::ActionResultCode::kTabWentAway,
                 /*requires_page_stabilization=*/false, "Tab gone");
  action_results.emplace_back(
      now, now, std::move(tab_gone), ExecuteJsToolRequest::kName,
      std::vector<InterceptedJavaScriptDialog>{
          {JavaScriptDialogType::kPrompt, "Tab closing"},
      });

  optimization_guide::proto::ActionsResult actions_result;
  CopyExecuteJsResults(actions_result, action_results);

  ASSERT_EQ(actions_result.execute_js_results_size(), 3);
  EXPECT_EQ(actions_result.execute_js_results(0).index_of_execute_js_action(),
            0);
  ASSERT_EQ(actions_result.execute_js_results(0).javascript_dialogs_size(), 1);
  EXPECT_EQ(actions_result.execute_js_results(0).javascript_dialogs(0).type(),
            ProtoDialog::TYPE_ALERT);
  EXPECT_EQ(actions_result.execute_js_results(0)
                .javascript_dialogs(0)
                .dialog_message(),
            "Before external block");

  EXPECT_EQ(actions_result.execute_js_results(1).index_of_execute_js_action(),
            1);
  ASSERT_EQ(actions_result.execute_js_results(1).javascript_dialogs_size(), 1);
  EXPECT_EQ(actions_result.execute_js_results(1).javascript_dialogs(0).type(),
            ProtoDialog::TYPE_CONFIRM);
  EXPECT_EQ(actions_result.execute_js_results(1)
                .javascript_dialogs(0)
                .dialog_message(),
            "Closing window");

  EXPECT_EQ(actions_result.execute_js_results(2).index_of_execute_js_action(),
            2);
  ASSERT_EQ(actions_result.execute_js_results(2).javascript_dialogs_size(), 1);
  EXPECT_EQ(actions_result.execute_js_results(2).javascript_dialogs(0).type(),
            ProtoDialog::TYPE_PROMPT);
  EXPECT_EQ(actions_result.execute_js_results(2)
                .javascript_dialogs(0)
                .dialog_message(),
            "Tab closing");
}

TEST_F(ActorProtoConversionTest,
       CopyExecuteJsResults_IgnoresNonExecuteJsDialogs) {
  std::vector<ToolResultWithLatencyInfo> action_results;
  base::TimeTicks now = base::TimeTicks::Now();
  mojom::ActionResultPtr click_result = MakeOkResult();
  action_results.emplace_back(now, now, std::move(click_result),
                              ClickToolRequest::kName,
                              std::vector<InterceptedJavaScriptDialog>{
                                  {JavaScriptDialogType::kAlert, "From click"},
                              });

  mojom::ActionResultPtr click_failure =
      MakeResult(mojom::ActionResultCode::kFrameWentAway,
                 /*requires_page_stabilization=*/false, "Frame gone");
  action_results.emplace_back(
      now, now, std::move(click_failure), ClickToolRequest::kName,
      std::vector<InterceptedJavaScriptDialog>{
          {JavaScriptDialogType::kAlert, "From failed click"},
      });

  mojom::ActionResultPtr untyped_result = MakeOkResult();
  action_results.emplace_back(
      now, now, std::move(untyped_result), /*tool_name=*/"",
      std::vector<InterceptedJavaScriptDialog>{
          {JavaScriptDialogType::kAlert, "From untyped action"},
      });

  optimization_guide::proto::ActionsResult actions_result;
  CopyExecuteJsResults(actions_result, action_results);

  EXPECT_EQ(actions_result.execute_js_results_size(), 0);
}

void CanConvertAnyProto(
    const fuzzable::optimization_guide::proto::AgentContainerConfig&
        fuzzable_config_proto) {
  std::string serialized;
  CHECK(fuzzable_config_proto.SerializeToString(&serialized));
  optimization_guide::proto::AgentContainerConfig config_proto;
  CHECK(config_proto.ParseFromString(serialized));

  ConvertAgentContainerConfig(config_proto);
}

FUZZ_TEST(ActorProtoConversionFuzzTest, CanConvertAnyProto);

}  // namespace actor
