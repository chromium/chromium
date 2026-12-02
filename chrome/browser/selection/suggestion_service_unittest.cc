// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/selection/suggestion_service.h"

#include <initializer_list>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/containers/span.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/strings/string_view_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gmock_move_support.h"
#include "base/test/gtest_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/protobuf_matchers.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/test/values_test_util.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/selection/features.h"
#include "chrome/browser/selection/feedback_zip_builder.h"
#include "chrome/browser/selection/mojom/action.mojom.h"
#include "chrome/browser/selection/page_context.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/ui/tabs/page_context_eligibility_helper.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/optimization_guide/content/browser/page_context_eligibility_observer.h"
#include "components/optimization_guide/core/model_execution/optimization_guide_model_execution_error.h"
#include "components/optimization_guide/core/model_execution/test/mock_remote_model_executor.h"
#include "components/optimization_guide/core/model_quality/model_quality_log_entry.h"
#include "components/optimization_guide/core/optimization_guide_proto_util.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/optimization_guide/proto/features/smart_selection_suggestions.pb.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/ukm/test_ukm_recorder.h"
#include "components/variations/pref_names.h"
#include "components/variations/service/google_groups_manager.h"
#include "components/variations/variations_seed_processor.h"
#include "content/public/test/browser_task_environment.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "services/metrics/public/cpp/metrics_utils.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/zlib/google/zip.h"
#include "ui/gfx/codec/jpeg_codec.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"

namespace selection {
namespace {

using ::base::test::EqualsProto;
using ::base::test::IsJson;
using ::base::test::IsSupersetOfValue;
using ::base::test::ParseJsonDict;
using ::base::test::RunOnceCallback;
using ::base::test::TestFuture;
using ::testing::_;
using ::testing::AllOf;
using ::testing::DoAll;
using ::testing::ElementsAre;
using ::testing::Field;
using ::testing::InSequence;
using ::testing::IsEmpty;
using ::testing::Key;
using ::testing::MockFunction;
using ::testing::Pointee;
using ::testing::Property;
using ::testing::Return;
using ::testing::UnorderedElementsAre;

using SuggestionsFuture =
    TestFuture<std::vector<std::unique_ptr<Suggestion>>, FeedbackZipBuilder>;

// Creates a feedback ZIP archive from `zip_builder`, unzips it into a temporary
// directory, and returns a map from filename to file contents.
base::flat_map<std::string, std::string> CreateAndUnzip(
    const FeedbackZipBuilder& zip_builder) {
  base::ScopedTempDir zip_dir;
  CHECK(zip_dir.CreateUniqueTempDir());
  const base::FilePath target_zip_path =
      zip_dir.GetPath().AppendASCII("smart_selection_feedback.zip");

  TestFuture<std::optional<base::FilePath>> future;
  zip_builder.CreateZip(target_zip_path, future.GetCallback());
  std::optional<base::FilePath> zip_path = future.Take();
  if (!zip_path.has_value() || *zip_path != target_zip_path) {
    ADD_FAILURE() << "CreateZip failed";
    return {};
  }

  base::ScopedTempDir extract_dir;
  CHECK(extract_dir.CreateUniqueTempDir());
  if (!zip::Unzip(*zip_path, extract_dir.GetPath())) {
    ADD_FAILURE() << "Unzip failed";
    return {};
  }

  base::flat_map<std::string, std::string> files;
  base::FileEnumerator enumerator(extract_dir.GetPath(), /*recursive=*/false,
                                  base::FileEnumerator::FILES);
  for (base::FilePath path = enumerator.Next(); !path.empty();
       path = enumerator.Next()) {
    std::string content;
    CHECK(base::ReadFileToString(path, &content));
    files.emplace(path.BaseName().AsUTF8Unsafe(), std::move(content));
  }
  return files;
}

auto SuggestionWithLabel(std::u16string_view label) {
  return Pointee(Property(&Suggestion::GetLabel, label));
}

auto SuggestionWith(Suggestion::ToolId tool_id, std::u16string label) {
  return Pointee(AllOf(Property(&Suggestion::GetToolId, tool_id),
                       Property(&Suggestion::GetLabel, std::move(label))));
}

auto ToolWithCapabilities(
    optimization_guide::proto::SmartSelectionToolId tool_id,
    auto capabilities_matcher) {
  using ProtoTool =
      optimization_guide::proto::SmartSelectionToolWithCapabilities;
  // `capabilities` is overloaded - this picks the overload that we want.
  using CapabilitiesGetter =
      const google::protobuf::RepeatedPtrField<std::string>& (ProtoTool::*)()
          const;
  return AllOf(
      Property(&ProtoTool::tool, tool_id),
      Property(static_cast<CapabilitiesGetter>(&ProtoTool::capabilities),
               std::move(capabilities_matcher)));
}

class TestSuggestion : public Suggestion {
 public:
  explicit TestSuggestion(
      std::u16string label,
      ToolId tool_id =
          optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME)
      : label_(std::move(label)), tool_id_(tool_id) {}
  ~TestSuggestion() override = default;

  // Suggestion:
  const std::u16string& GetLabel() const override { return label_; }
  ToolId GetToolId() const override { return tool_id_; }
  void OnSuggestionPresented() override {}
  void OnSuggestionExecuted() override {}
  mojom::ActionPtr GetAction() const override {
    return mojom::Action::NewHandoff(mojom::Handoff::New());
  }

 private:
  std::u16string label_;
  ToolId tool_id_;
};

class CustomTestTool : public SuggestionTool {
 public:
  explicit CustomTestTool(
      ToolId tool_id =
          optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME,
      std::vector<std::string> capabilities = {},
      std::optional<mojom::PromptEndpointId> allowed_endpoint = std::nullopt)
      : tool_id_(tool_id),
        capabilities_(std::move(capabilities)),
        allowed_endpoint_(allowed_endpoint) {}
  ~CustomTestTool() override = default;

  ToolId GetToolId() const override { return tool_id_; }

  std::vector<std::string> GetCapabilities() const override {
    return capabilities_;
  }

  bool IsAllowedForEndpoint(
      mojom::PromptEndpointId endpoint_id) const override {
    return !allowed_endpoint_.has_value() || *allowed_endpoint_ == endpoint_id;
  }

  std::unique_ptr<Suggestion> CreateSuggestion(
      const PageContextWithSelection& context,
      const optimization_guide::proto::SmartSelectionSuggestion&
          server_suggestion) override {
    if (server_suggestion.label().empty()) {
      return nullptr;
    }
    return std::make_unique<TestSuggestion>(
        base::UTF8ToUTF16(server_suggestion.label()), tool_id_);
  }

 private:
  const ToolId tool_id_;
  const std::vector<std::string> capabilities_;
  const std::optional<mojom::PromptEndpointId> allowed_endpoint_;
};

class FakePageContextEligibilityHelper
    : public tabs::PageContextEligibilityHelper {
 public:
  explicit FakePageContextEligibilityHelper(
      tabs::TabInterface& tab,
      optimization_guide::PageContextEligibilityStatus initial_status =
          optimization_guide::PageContextEligibilityStatus::kEligible)
      : tabs::PageContextEligibilityHelper(tab) {
    SetStatus(initial_status);
  }

  void SetStatus(optimization_guide::PageContextEligibilityStatus status) {
    NotifyEligibilityChanged(status);
  }
};

class SuggestionServiceUnitTest : public testing::Test {
 public:
  SuggestionServiceUnitTest() {
    target_prefs_.registry()->RegisterDictionaryPref(
        variations::prefs::kVariationsGoogleGroups);
    GoogleGroupsManager::RegisterProfilePrefs(source_prefs_.registry());
    google_groups_manager_.emplace(target_prefs_, "Default", source_prefs_);
    eligibility_helper_.emplace(mock_tab_);
    service_.emplace(&mock_tab_, &mock_model_executor_,
                     &google_groups_manager_.value());
  }
  ~SuggestionServiceUnitTest() override = default;

 protected:
  tabs::MockTabInterface& mock_tab() { return mock_tab_; }
  FakePageContextEligibilityHelper& eligibility_helper() {
    return *eligibility_helper_;
  }
  optimization_guide::MockRemoteModelExecutor& mock_model_executor() {
    return mock_model_executor_;
  }
  SuggestionService& service() { return *service_; }
  void FastForwardBy(base::TimeDelta delta) {
    task_environment_.FastForwardBy(delta);
  }

  static SkBitmap MakeScreenshot(int width, int height) {
    SkBitmap screenshot;
    screenshot.allocN32Pixels(width, height);
    screenshot.eraseColor(SK_ColorRED);
    return screenshot;
  }

  struct CapturedServerRequest {
    std::vector<std::unique_ptr<Suggestion>> suggestions;
    FeedbackZipBuilder zip_builder;
    std::optional<optimization_guide::proto::AreaOfInterest> proto_aoi;
  };

  CapturedServerRequest RequestSuggestionsAndCaptureAoi(
      PageContextWithSelection context,
      std::string_view response_label = "") {
    optimization_guide::proto::SmartSelectionSuggestionsResponse response;
    if (!response_label.empty()) {
      optimization_guide::proto::SmartSelectionSuggestion* s =
          response.add_suggestions();
      s->set_tool(
          optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
      s->set_label(std::string(response_label));
    }

    std::optional<optimization_guide::proto::AreaOfInterest> captured_aoi;
    EXPECT_CALL(mock_model_executor(),
                ExecuteModel(optimization_guide::ModelBasedCapabilityKey::
                                 kSmartSelectionSuggestions,
                             _, _, _))
        .WillOnce(
            [&](optimization_guide::ModelBasedCapabilityKey feature,
                const google::protobuf::MessageLite& request_metadata,
                const optimization_guide::ModelExecutionOptions& options,
                optimization_guide::
                    OptimizationGuideModelExecutionResultCallback callback) {
              const auto& request =
                  static_cast<const optimization_guide::proto::
                                  SmartSelectionSuggestionsRequest&>(
                      request_metadata);
              EXPECT_EQ(request.areas_of_interest().size(), 1);
              if (request.areas_of_interest().size() == 1) {
                captured_aoi = request.areas_of_interest(0);
              }
              std::move(callback).Run(
                  optimization_guide::OptimizationGuideModelExecutionResult(
                      base::ok(optimization_guide::AnyWrapProto(response)),
                      /*execution_info=*/nullptr),
                  /*log_entry=*/nullptr);
            });

    SuggestionsFuture future;
    service().RequestSuggestions(std::move(context),
                                 /*active_endpoint_id=*/std::nullopt,
                                 future.GetCallback());
    auto [suggestions, zip_builder] = future.Take();
    return {std::move(suggestions), std::move(zip_builder),
            std::move(captured_aoi)};
  }

 private:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TestingPrefServiceSimple target_prefs_;
  sync_preferences::TestingPrefServiceSyncable source_prefs_;
  std::optional<GoogleGroupsManager> google_groups_manager_;
  tabs::MockTabInterface mock_tab_;
  std::optional<FakePageContextEligibilityHelper> eligibility_helper_;
  optimization_guide::MockRemoteModelExecutor mock_model_executor_;
  std::optional<SuggestionService> service_;
};

// Tests that registering and unregistering tools works.
TEST_F(SuggestionServiceUnitTest, RegisterAndUnregisterCustomTool) {
  EXPECT_EQ(SuggestionService::From(&mock_tab()), &service());

  CustomTestTool tool1(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  CustomTestTool tool2(
      optimization_guide::proto::SMART_SELECTION_TOOL_GOOGLE_LENS);
  service().RegisterTool(&tool1);
  service().RegisterTool(&tool2);

  service().UnregisterTool(&tool1);
  service().UnregisterTool(&tool2);

  // Re-registering with the same ToolId succeeds after unregistering.
  service().RegisterTool(&tool1);
  service().UnregisterTool(&tool1);
}

// Tests that we CHECK that one cannot registering two tools with the same id.
TEST_F(SuggestionServiceUnitTest, DuplicateToolRegistrationChecks) {
  CustomTestTool tool1(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  CustomTestTool tool2(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service().RegisterTool(&tool1);
  EXPECT_CHECK_DEATH(service().RegisterTool(&tool2));
  service().UnregisterTool(&tool1);
}

// Tests that we CHECK that one cannot register a tool with an unspecified id.
TEST_F(SuggestionServiceUnitTest, UnspecifiedToolRegistrationChecks) {
  CustomTestTool unspecified_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_UNSPECIFIED);
  EXPECT_CHECK_DEATH(service().RegisterTool(&unspecified_tool));
}

// Tests that server suggestions are not requested when the feature is disabled.
TEST_F(SuggestionServiceUnitTest, ServerSuggestionsDisabledByDefault) {
  CustomTestTool tool;
  service().RegisterTool(&tool);

  EXPECT_CALL(mock_model_executor(), ExecuteModel).Times(0);

  PageContextWithSelection context;
  SuggestionsFuture future;
  service().RequestSuggestions(context, /*active_endpoint_id=*/std::nullopt,
                               future.GetCallback());

  EXPECT_THAT(std::get<0>(future.Take()), IsEmpty());

  service().UnregisterTool(&tool);
}

// Tests that server suggestions are not requested when the feature is
// group-controlled and the profile is not in the group.
TEST_F(SuggestionServiceUnitTest,
       ServerSuggestionsNotRequestedWhenNotInGoogleGroup) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kSmartSelectionServerSuggestions,
      {{variations::internal::kGoogleGroupFeatureParamName, "1234"}});

  CustomTestTool tool;
  service().RegisterTool(&tool);

  EXPECT_CALL(mock_model_executor(), ExecuteModel).Times(0);

  PageContextWithSelection context;
  SuggestionsFuture future;
  service().RequestSuggestions(context, /*active_endpoint_id=*/std::nullopt,
                               future.GetCallback());

  EXPECT_THAT(std::get<0>(future.Take()), IsEmpty());

  service().UnregisterTool(&tool);
}

// Tests that server suggestions fall back to `base::FeatureList::IsEnabled`
// when `GoogleGroupsManager` is null.
TEST_F(SuggestionServiceUnitTest,
       ServerSuggestionsFallbackWhenGoogleGroupsManagerIsNull) {
  base::test::ScopedFeatureList feature_list{kSmartSelectionServerSuggestions};

  tabs::MockTabInterface tab_without_groups;
  FakePageContextEligibilityHelper eligibility_helper(tab_without_groups);
  SuggestionService service_without_groups(&tab_without_groups,
                                           &mock_model_executor(),
                                           /*google_groups_manager=*/nullptr);
  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service_without_groups.RegisterTool(&gemini_tool);

  optimization_guide::proto::SmartSelectionSuggestionsResponse response;
  optimization_guide::proto::SmartSelectionSuggestion* s1 =
      response.add_suggestions();
  s1->set_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  s1->set_label("Server Gemini Action");

  EXPECT_CALL(mock_model_executor(),
              ExecuteModel(optimization_guide::ModelBasedCapabilityKey::
                               kSmartSelectionSuggestions,
                           _, _, _))
      .WillOnce(RunOnceCallback<3>(
          optimization_guide::OptimizationGuideModelExecutionResult(
              base::ok(optimization_guide::AnyWrapProto(response)),
              /*execution_info=*/nullptr),
          /*log_entry=*/nullptr));

  PageContextWithSelection context;
  SuggestionsFuture future;
  service_without_groups.RequestSuggestions(
      context, /*active_endpoint_id=*/std::nullopt, future.GetCallback());

  EXPECT_THAT(std::get<0>(future.Take()),
              ElementsAre(SuggestionWithLabel(u"Server Gemini Action")));

  service_without_groups.UnregisterTool(&gemini_tool);
}

// Tests that server suggestions are not requested when no tools are registered.
TEST_F(SuggestionServiceUnitTest,
       ServerSuggestionsNotRequestedWhenNoToolsRegistered) {
  base::test::ScopedFeatureList feature_list{kSmartSelectionServerSuggestions};

  EXPECT_CALL(mock_model_executor(), ExecuteModel).Times(0);

  PageContextWithSelection context;
  SuggestionsFuture future;
  service().RequestSuggestions(context, /*active_endpoint_id=*/std::nullopt,
                               future.GetCallback());

  EXPECT_THAT(std::get<0>(future.Take()), IsEmpty());
}

// Tests that server suggestions are requested, parsed, and returned.
TEST_F(SuggestionServiceUnitTest, RequestSuggestionsWithServerSuggestions) {
  base::test::ScopedFeatureList feature_list{kSmartSelectionServerSuggestions};

  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME,
      /*capabilities=*/{"youtube_tool", "workspace_tool"});
  service().RegisterTool(&gemini_tool);

  optimization_guide::proto::SmartSelectionSuggestionsResponse response;
  optimization_guide::proto::SmartSelectionSuggestion* s1 =
      response.add_suggestions();
  s1->set_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  s1->set_label("Server Gemini Action");

  optimization_guide::proto::SmartSelectionSuggestion* s2 =
      response.add_suggestions();
  s2->set_tool(optimization_guide::proto::SMART_SELECTION_TOOL_GOOGLE_LENS);
  s2->set_label("Unregistered Tool Action");

  optimization_guide::proto::SmartSelectionSuggestion* s3 =
      response.add_suggestions();
  s3->set_tool(optimization_guide::proto::SMART_SELECTION_TOOL_UNSPECIFIED);
  s3->set_label("Unspecified Tool Action");

  EXPECT_CALL(mock_model_executor(),
              ExecuteModel(optimization_guide::ModelBasedCapabilityKey::
                               kSmartSelectionSuggestions,
                           _, _, _))
      .WillOnce(
          [&](optimization_guide::ModelBasedCapabilityKey feature,
              const google::protobuf::MessageLite& request_metadata,
              const optimization_guide::ModelExecutionOptions& options,
              optimization_guide::OptimizationGuideModelExecutionResultCallback
                  callback) {
            EXPECT_EQ(options.execution_timeout, base::Seconds(20));
            const auto& request =
                static_cast<const optimization_guide::proto::
                                SmartSelectionSuggestionsRequest&>(
                    request_metadata);
            EXPECT_THAT(request.client_capabilities().available_tools(),
                        ElementsAre(ToolWithCapabilities(
                            optimization_guide::proto::
                                SMART_SELECTION_TOOL_GEMINI_IN_CHROME,
                            ElementsAre("youtube_tool", "workspace_tool"))));
            ASSERT_EQ(request.areas_of_interest().size(), 1);
            const optimization_guide::proto::AreaOfInterest& proto_aoi =
                request.areas_of_interest(0);
            EXPECT_FALSE(proto_aoi.image_bytes().empty());
            EXPECT_EQ(proto_aoi.mime_type(), "image/png");
            SkBitmap decoded = gfx::PNGCodec::Decode(
                base::as_byte_span(proto_aoi.image_bytes()));
            EXPECT_EQ(decoded.width(), 50);
            EXPECT_EQ(decoded.height(), 50);
            EXPECT_EQ(proto_aoi.selection().x(), 10);
            EXPECT_EQ(proto_aoi.selection().y(), 20);
            EXPECT_EQ(proto_aoi.selection().width(), 30);
            EXPECT_EQ(proto_aoi.selection().height(), 40);
            EXPECT_TRUE(proto_aoi.has_annotated_page_content());
            std::move(callback).Run(
                optimization_guide::OptimizationGuideModelExecutionResult(
                    base::ok(optimization_guide::AnyWrapProto(response)),
                    /*execution_info=*/nullptr),
                /*log_entry=*/nullptr);
          });

  PageContextWithSelection context;
  context.page_context.screenshot.allocN32Pixels(50, 50);
  context.page_context.screenshot.eraseColor(SK_ColorRED);
  context.area_of_interest.bounds = gfx::Rect(10, 20, 30, 40);

  SuggestionsFuture future;
  service().RequestSuggestions(context, /*active_endpoint_id=*/std::nullopt,
                               future.GetCallback());

  EXPECT_THAT(std::get<0>(future.Take()),
              ElementsAre(SuggestionWithLabel(u"Server Gemini Action")));

  service().UnregisterTool(&gemini_tool);
}

// Fixture for testing prompt-endpoint-dependent tool filtering with server
// suggestions enabled.
class SuggestionServiceEndpointUnitTest : public SuggestionServiceUnitTest {
 public:
  struct RequestResult {
    optimization_guide::proto::SmartSelectionSuggestionsRequest request;
    std::vector<std::unique_ptr<Suggestion>> suggestions;
  };

  SuggestionServiceEndpointUnitTest() = default;
  ~SuggestionServiceEndpointUnitTest() override {
    for (const auto& tool : registered_tools_) {
      service().UnregisterTool(tool.get());
    }
  }

 protected:
  void RegisterTool(
      SuggestionTool::ToolId tool_id,
      std::vector<std::string> capabilities = {},
      std::optional<mojom::PromptEndpointId> allowed_endpoint = std::nullopt) {
    auto tool = std::make_unique<CustomTestTool>(
        tool_id, std::move(capabilities), allowed_endpoint);
    service().RegisterTool(tool.get());
    registered_tools_.push_back(std::move(tool));
  }

  RequestResult ExecuteRequest(
      std::optional<mojom::PromptEndpointId> active_endpoint_id,
      std::initializer_list<std::pair<SuggestionTool::ToolId, std::string_view>>
          server_suggestions) {
    optimization_guide::proto::SmartSelectionSuggestionsResponse response;
    for (const auto& [tool_id, label] : server_suggestions) {
      auto* suggestion = response.add_suggestions();
      suggestion->set_tool(tool_id);
      suggestion->set_label(std::string(label));
    }

    optimization_guide::proto::SmartSelectionSuggestionsRequest
        captured_request;
    EXPECT_CALL(mock_model_executor(),
                ExecuteModel(optimization_guide::ModelBasedCapabilityKey::
                                 kSmartSelectionSuggestions,
                             _, _, _))
        .WillOnce(DoAll(
            testing::WithArg<1>(
                [&](const google::protobuf::MessageLite& request_metadata) {
                  captured_request =
                      static_cast<const optimization_guide::proto::
                                      SmartSelectionSuggestionsRequest&>(
                          request_metadata);
                }),
            RunOnceCallback<3>(
                optimization_guide::OptimizationGuideModelExecutionResult(
                    base::ok(optimization_guide::AnyWrapProto(response)),
                    /*execution_info=*/nullptr),
                /*log_entry=*/nullptr)));

    SuggestionsFuture future;
    service().RequestSuggestions(PageContextWithSelection(), active_endpoint_id,
                                 future.GetCallback());
    std::vector<std::unique_ptr<Suggestion>> suggestions =
        std::get<0>(future.Take());
    return {std::move(captured_request), std::move(suggestions)};
  }

 private:
  base::test::ScopedFeatureList feature_list_{kSmartSelectionServerSuggestions};
  std::vector<std::unique_ptr<CustomTestTool>> registered_tools_;
};

// Tests that the Google Search endpoint temporarily advertises bare
// GEMINI_IN_CHROME (without GiC-only capabilities) and remaps returned
// GEMINI_IN_CHROME suggestions to GOOGLE_SEARCH while preserving native
// GOOGLE_SEARCH, GOOGLE_LENS, and QUICK_ANSWERS.
TEST_F(SuggestionServiceEndpointUnitTest, GoogleSearchRemapsGeminiTool) {
  RegisterTool(optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME,
               /*capabilities=*/{"calendar_mcp"},
               mojom::PromptEndpointId::kGemini);
  RegisterTool(optimization_guide::proto::SMART_SELECTION_TOOL_GOOGLE_SEARCH,
               /*capabilities=*/{}, mojom::PromptEndpointId::kGoogleSearch);
  RegisterTool(optimization_guide::proto::SMART_SELECTION_TOOL_GOOGLE_LENS);
  RegisterTool(optimization_guide::proto::SMART_SELECTION_TOOL_QUICK_ANSWERS);

  RequestResult result = ExecuteRequest(
      mojom::PromptEndpointId::kGoogleSearch,
      {{optimization_guide::proto::SMART_SELECTION_TOOL_GOOGLE_SEARCH,
        "Search this equation"},
       {optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME,
        "Remapped Gemini Action"},
       {optimization_guide::proto::SMART_SELECTION_TOOL_GOOGLE_LENS,
        "Search with Google Lens"},
       {optimization_guide::proto::SMART_SELECTION_TOOL_QUICK_ANSWERS,
        "Explain"}});

  EXPECT_THAT(
      result.request.client_capabilities().available_tools(),
      UnorderedElementsAre(
          ToolWithCapabilities(
              optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME,
              IsEmpty()),
          ToolWithCapabilities(
              optimization_guide::proto::SMART_SELECTION_TOOL_GOOGLE_LENS,
              IsEmpty()),
          ToolWithCapabilities(
              optimization_guide::proto::SMART_SELECTION_TOOL_QUICK_ANSWERS,
              IsEmpty())));
  EXPECT_THAT(
      result.suggestions,
      ElementsAre(
          SuggestionWith(
              optimization_guide::proto::SMART_SELECTION_TOOL_GOOGLE_SEARCH,
              u"Search this equation"),
          SuggestionWith(
              optimization_guide::proto::SMART_SELECTION_TOOL_GOOGLE_SEARCH,
              u"Remapped Gemini Action"),
          SuggestionWith(
              optimization_guide::proto::SMART_SELECTION_TOOL_GOOGLE_LENS,
              u"Search with Google Lens"),
          SuggestionWith(
              optimization_guide::proto::SMART_SELECTION_TOOL_QUICK_ANSWERS,
              u"Explain")));
}

// Tests that the Google Search endpoint still requests bare GEMINI_IN_CHROME
// and remaps responses even when no GEMINI_IN_CHROME tool is registered.
TEST_F(SuggestionServiceEndpointUnitTest,
       GoogleSearchWorksWithoutGeminiToolRegistered) {
  RegisterTool(optimization_guide::proto::SMART_SELECTION_TOOL_GOOGLE_SEARCH);

  RequestResult result = ExecuteRequest(
      mojom::PromptEndpointId::kGoogleSearch,
      {{optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME,
        "Search this term"}});

  EXPECT_THAT(
      result.request.client_capabilities().available_tools(),
      ElementsAre(ToolWithCapabilities(
          optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME,
          IsEmpty())));
  EXPECT_THAT(result.suggestions,
              ElementsAre(SuggestionWith(
                  optimization_guide::proto::SMART_SELECTION_TOOL_GOOGLE_SEARCH,
                  u"Search this term")));
}

// Tests that requesting suggestions for Google Search skips the MES call when
// only GEMINI_IN_CHROME is registered (leaving no applicable tools).
TEST_F(SuggestionServiceEndpointUnitTest,
       GoogleSearchWithoutApplicableToolsSkipsServer) {
  RegisterTool(optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME,
               /*capabilities=*/{}, mojom::PromptEndpointId::kGemini);

  EXPECT_CALL(mock_model_executor(), ExecuteModel).Times(0);

  SuggestionsFuture future;
  service().RequestSuggestions(PageContextWithSelection(),
                               mojom::PromptEndpointId::kGoogleSearch,
                               future.GetCallback());

  EXPECT_THAT(std::get<0>(future.Take()), IsEmpty());
}

// Tests that the Gemini endpoint omits GOOGLE_SEARCH from the request, keeps
// GiC tool capabilities, and drops any GOOGLE_SEARCH suggestions returned by
// MES.
TEST_F(SuggestionServiceEndpointUnitTest, GeminiFiltersOutGoogleSearchTool) {
  RegisterTool(optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME,
               /*capabilities=*/{"calendar_mcp"},
               mojom::PromptEndpointId::kGemini);
  RegisterTool(optimization_guide::proto::SMART_SELECTION_TOOL_GOOGLE_SEARCH,
               /*capabilities=*/{}, mojom::PromptEndpointId::kGoogleSearch);

  RequestResult result = ExecuteRequest(
      mojom::PromptEndpointId::kGemini,
      {{optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME,
        "Add to calendar"},
       {optimization_guide::proto::SMART_SELECTION_TOOL_GOOGLE_SEARCH,
        "Ignored Search Action"}});

  EXPECT_THAT(
      result.request.client_capabilities().available_tools(),
      ElementsAre(ToolWithCapabilities(
          optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME,
          ElementsAre("calendar_mcp"))));
  EXPECT_THAT(
      result.suggestions,
      ElementsAre(SuggestionWith(
          optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME,
          u"Add to calendar")));
}

// Tests that requesting suggestions for Gemini skips the MES call when only
// GOOGLE_SEARCH is registered (leaving no applicable tools).
TEST_F(SuggestionServiceEndpointUnitTest,
       GeminiWithoutApplicableToolsSkipsServer) {
  RegisterTool(optimization_guide::proto::SMART_SELECTION_TOOL_GOOGLE_SEARCH,
               /*capabilities=*/{}, mojom::PromptEndpointId::kGoogleSearch);

  EXPECT_CALL(mock_model_executor(), ExecuteModel).Times(0);

  SuggestionsFuture future;
  service().RequestSuggestions(PageContextWithSelection(),
                               mojom::PromptEndpointId::kGemini,
                               future.GetCallback());

  EXPECT_THAT(std::get<0>(future.Take()), IsEmpty());
}

// Tests that screenshots are encoded as JPEG when
// `kSmartSelectionServerJpegQuality` is in [0, 100].
TEST_F(SuggestionServiceUnitTest, RequestSuggestionsWithJpegScreenshot) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kSmartSelectionServerSuggestions,
      {{kSmartSelectionServerJpegQuality.name, "85"}});

  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service().RegisterTool(&gemini_tool);

  optimization_guide::proto::SmartSelectionSuggestionsResponse response;
  optimization_guide::proto::SmartSelectionSuggestion* s1 =
      response.add_suggestions();
  s1->set_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  s1->set_label("Jpeg Action");

  EXPECT_CALL(mock_model_executor(),
              ExecuteModel(optimization_guide::ModelBasedCapabilityKey::
                               kSmartSelectionSuggestions,
                           _, _, _))
      .WillOnce(
          [&](optimization_guide::ModelBasedCapabilityKey feature,
              const google::protobuf::MessageLite& request_metadata,
              const optimization_guide::ModelExecutionOptions& options,
              optimization_guide::OptimizationGuideModelExecutionResultCallback
                  callback) {
            const auto& request =
                static_cast<const optimization_guide::proto::
                                SmartSelectionSuggestionsRequest&>(
                    request_metadata);
            ASSERT_EQ(request.areas_of_interest().size(), 1);
            const optimization_guide::proto::AreaOfInterest& proto_aoi =
                request.areas_of_interest(0);
            EXPECT_FALSE(proto_aoi.image_bytes().empty());
            EXPECT_EQ(proto_aoi.mime_type(), "image/jpeg");
            SkBitmap decoded = gfx::JPEGCodec::Decode(
                base::as_byte_span(proto_aoi.image_bytes()));
            EXPECT_FALSE(decoded.isNull());
            EXPECT_EQ(decoded.width(), 50);
            EXPECT_EQ(decoded.height(), 50);
            std::move(callback).Run(
                optimization_guide::OptimizationGuideModelExecutionResult(
                    base::ok(optimization_guide::AnyWrapProto(response)),
                    /*execution_info=*/nullptr),
                /*log_entry=*/nullptr);
          });

  PageContextWithSelection context;
  context.page_context.screenshot.allocN32Pixels(50, 50);
  context.page_context.screenshot.eraseColor(SK_ColorRED);
  context.area_of_interest.bounds = gfx::Rect(10, 20, 30, 40);

  SuggestionsFuture future;
  service().RequestSuggestions(context, /*active_endpoint_id=*/std::nullopt,
                               future.GetCallback());
  EXPECT_THAT(std::get<0>(future.Take()),
              ElementsAre(SuggestionWithLabel(u"Jpeg Action")));

  service().UnregisterTool(&gemini_tool);
}

// Tests that `annotated_page_content` is omitted when
// `kSmartSelectionServerAppendApc` is false.
TEST_F(SuggestionServiceUnitTest, RequestSuggestionsWithoutApc) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kSmartSelectionServerSuggestions,
      {{kSmartSelectionServerAppendApc.name, "false"}});

  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service().RegisterTool(&gemini_tool);

  optimization_guide::proto::SmartSelectionSuggestionsResponse response;
  optimization_guide::proto::SmartSelectionSuggestion* s1 =
      response.add_suggestions();
  s1->set_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  s1->set_label("Action Without APC");

  EXPECT_CALL(mock_model_executor(),
              ExecuteModel(optimization_guide::ModelBasedCapabilityKey::
                               kSmartSelectionSuggestions,
                           _, _, _))
      .WillOnce([&](optimization_guide::ModelBasedCapabilityKey feature,
                    const google::protobuf::MessageLite& request_metadata,
                    const optimization_guide::ModelExecutionOptions& options,
                    optimization_guide::
                        OptimizationGuideModelExecutionResultCallback
                            callback) {
        const auto& request = static_cast<
            const optimization_guide::proto::SmartSelectionSuggestionsRequest&>(
            request_metadata);
        ASSERT_EQ(request.areas_of_interest().size(), 1);
        EXPECT_FALSE(request.areas_of_interest(0).has_annotated_page_content());
        std::move(callback).Run(
            optimization_guide::OptimizationGuideModelExecutionResult(
                base::ok(optimization_guide::AnyWrapProto(response)),
                /*execution_info=*/nullptr),
            /*log_entry=*/nullptr);
      });

  PageContextWithSelection context;
  context.page_context.screenshot.allocN32Pixels(50, 50);
  context.page_context.screenshot.eraseColor(SK_ColorRED);
  context.area_of_interest.bounds = gfx::Rect(10, 20, 30, 40);

  SuggestionsFuture future;
  service().RequestSuggestions(context, /*active_endpoint_id=*/std::nullopt,
                               future.GetCallback());

  EXPECT_THAT(std::get<0>(future.Take()),
              ElementsAre(SuggestionWithLabel(u"Action Without APC")));

  service().UnregisterTool(&gemini_tool);
}

// Tests that screenshot cropping and selection coordinate rebasing work when
// `kSmartSelectionServerCropPadding` is non-negative.
TEST_F(SuggestionServiceUnitTest, RequestSuggestionsWithCroppedScreenshot) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kSmartSelectionServerSuggestions,
      {{kSmartSelectionServerCropPadding.name, "15"}});

  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service().RegisterTool(&gemini_tool);

  optimization_guide::proto::SmartSelectionSuggestionsResponse response;
  optimization_guide::proto::SmartSelectionSuggestion* s1 =
      response.add_suggestions();
  s1->set_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  s1->set_label("Cropped Action");

  EXPECT_CALL(mock_model_executor(),
              ExecuteModel(optimization_guide::ModelBasedCapabilityKey::
                               kSmartSelectionSuggestions,
                           _, _, _))
      .WillOnce(
          [&](optimization_guide::ModelBasedCapabilityKey feature,
              const google::protobuf::MessageLite& request_metadata,
              const optimization_guide::ModelExecutionOptions& options,
              optimization_guide::OptimizationGuideModelExecutionResultCallback
                  callback) {
            const auto& request =
                static_cast<const optimization_guide::proto::
                                SmartSelectionSuggestionsRequest&>(
                    request_metadata);
            ASSERT_EQ(request.areas_of_interest().size(), 1);
            const optimization_guide::proto::AreaOfInterest& proto_aoi =
                request.areas_of_interest(0);
            EXPECT_EQ(proto_aoi.mime_type(), "image/png");
            SkBitmap decoded = gfx::PNGCodec::Decode(
                base::as_byte_span(proto_aoi.image_bytes()));
            // Selection (10, 20, 30, 40) outset by 15 is (-5, 5, 60, 70),
            // which clamps to (0, 5, 55, 70) within the 100x100 screenshot.
            EXPECT_EQ(decoded.width(), 55);
            EXPECT_EQ(decoded.height(), 70);
            EXPECT_EQ(proto_aoi.selection().x(), 10);
            EXPECT_EQ(proto_aoi.selection().y(), 15);
            EXPECT_EQ(proto_aoi.selection().width(), 30);
            EXPECT_EQ(proto_aoi.selection().height(), 40);
            std::move(callback).Run(
                optimization_guide::OptimizationGuideModelExecutionResult(
                    base::ok(optimization_guide::AnyWrapProto(response)),
                    /*execution_info=*/nullptr),
                /*log_entry=*/nullptr);
          });

  PageContextWithSelection context;
  context.page_context.screenshot.allocN32Pixels(100, 100);
  context.page_context.screenshot.eraseColor(SK_ColorRED);
  context.area_of_interest.bounds = gfx::Rect(10, 20, 30, 40);

  SuggestionsFuture future;
  service().RequestSuggestions(context, /*active_endpoint_id=*/std::nullopt,
                               future.GetCallback());

  EXPECT_THAT(std::get<0>(future.Take()),
              ElementsAre(SuggestionWithLabel(u"Cropped Action")));

  service().UnregisterTool(&gemini_tool);
}

// Tests that screenshot downscaling and selection scaling work when
// `kSmartSelectionServerMaxScreenshotDimension` is non-negative and exceeded.
TEST_F(SuggestionServiceUnitTest, RequestSuggestionsWithDownscaledScreenshot) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kSmartSelectionServerSuggestions,
      {{kSmartSelectionServerMaxScreenshotDimension.name, "100"}});

  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service().RegisterTool(&gemini_tool);

  optimization_guide::proto::SmartSelectionSuggestionsResponse response;
  optimization_guide::proto::SmartSelectionSuggestion* s1 =
      response.add_suggestions();
  s1->set_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  s1->set_label("Downscaled Action");

  EXPECT_CALL(mock_model_executor(),
              ExecuteModel(optimization_guide::ModelBasedCapabilityKey::
                               kSmartSelectionSuggestions,
                           _, _, _))
      .WillOnce(
          [&](optimization_guide::ModelBasedCapabilityKey feature,
              const google::protobuf::MessageLite& request_metadata,
              const optimization_guide::ModelExecutionOptions& options,
              optimization_guide::OptimizationGuideModelExecutionResultCallback
                  callback) {
            const auto& request =
                static_cast<const optimization_guide::proto::
                                SmartSelectionSuggestionsRequest&>(
                    request_metadata);
            ASSERT_EQ(request.areas_of_interest().size(), 1);
            const optimization_guide::proto::AreaOfInterest& proto_aoi =
                request.areas_of_interest(0);
            SkBitmap decoded = gfx::PNGCodec::Decode(
                base::as_byte_span(proto_aoi.image_bytes()));
            // Original 200x100 downscaled by 0.5 to fit within 100.
            EXPECT_EQ(decoded.width(), 100);
            EXPECT_EQ(decoded.height(), 50);
            EXPECT_EQ(proto_aoi.selection().x(), 10);
            EXPECT_EQ(proto_aoi.selection().y(), 10);
            EXPECT_EQ(proto_aoi.selection().width(), 30);
            EXPECT_EQ(proto_aoi.selection().height(), 20);
            std::move(callback).Run(
                optimization_guide::OptimizationGuideModelExecutionResult(
                    base::ok(optimization_guide::AnyWrapProto(response)),
                    /*execution_info=*/nullptr),
                /*log_entry=*/nullptr);
          });

  PageContextWithSelection context;
  context.page_context.screenshot.allocN32Pixels(200, 100);
  context.page_context.screenshot.eraseColor(SK_ColorRED);
  context.area_of_interest.bounds = gfx::Rect(20, 20, 60, 40);

  SuggestionsFuture future;
  service().RequestSuggestions(context, /*active_endpoint_id=*/std::nullopt,
                               future.GetCallback());

  EXPECT_THAT(std::get<0>(future.Take()),
              ElementsAre(SuggestionWithLabel(u"Downscaled Action")));

  service().UnregisterTool(&gemini_tool);
}

// Tests that screenshot is not downscaled when its longest side does not exceed
// `kSmartSelectionServerMaxScreenshotDimension`.
TEST_F(SuggestionServiceUnitTest,
       RequestSuggestionsScreenshotBelowMaxDimensionNotDownscaled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kSmartSelectionServerSuggestions,
      {{kSmartSelectionServerMaxScreenshotDimension.name, "200"}});

  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service().RegisterTool(&gemini_tool);

  optimization_guide::proto::SmartSelectionSuggestionsResponse response;
  optimization_guide::proto::SmartSelectionSuggestion* s1 =
      response.add_suggestions();
  s1->set_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  s1->set_label("Not Downscaled Action");

  EXPECT_CALL(mock_model_executor(),
              ExecuteModel(optimization_guide::ModelBasedCapabilityKey::
                               kSmartSelectionSuggestions,
                           _, _, _))
      .WillOnce(
          [&](optimization_guide::ModelBasedCapabilityKey feature,
              const google::protobuf::MessageLite& request_metadata,
              const optimization_guide::ModelExecutionOptions& options,
              optimization_guide::OptimizationGuideModelExecutionResultCallback
                  callback) {
            const auto& request =
                static_cast<const optimization_guide::proto::
                                SmartSelectionSuggestionsRequest&>(
                    request_metadata);
            ASSERT_EQ(request.areas_of_interest().size(), 1);
            const optimization_guide::proto::AreaOfInterest& proto_aoi =
                request.areas_of_interest(0);
            SkBitmap decoded = gfx::PNGCodec::Decode(
                base::as_byte_span(proto_aoi.image_bytes()));
            EXPECT_EQ(decoded.width(), 100);
            EXPECT_EQ(decoded.height(), 80);
            EXPECT_EQ(proto_aoi.selection().x(), 10);
            EXPECT_EQ(proto_aoi.selection().y(), 10);
            EXPECT_EQ(proto_aoi.selection().width(), 20);
            EXPECT_EQ(proto_aoi.selection().height(), 20);
            std::move(callback).Run(
                optimization_guide::OptimizationGuideModelExecutionResult(
                    base::ok(optimization_guide::AnyWrapProto(response)),
                    /*execution_info=*/nullptr),
                /*log_entry=*/nullptr);
          });

  PageContextWithSelection context;
  context.page_context.screenshot.allocN32Pixels(100, 80);
  context.page_context.screenshot.eraseColor(SK_ColorRED);
  context.area_of_interest.bounds = gfx::Rect(10, 10, 20, 20);

  SuggestionsFuture future;
  service().RequestSuggestions(context, /*active_endpoint_id=*/std::nullopt,
                               future.GetCallback());

  EXPECT_THAT(std::get<0>(future.Take()),
              ElementsAre(SuggestionWithLabel(u"Not Downscaled Action")));

  service().UnregisterTool(&gemini_tool);
}

// Tests that screenshot cropping and downscaling work together properly.
TEST_F(SuggestionServiceUnitTest, RequestSuggestionsWithCropAndDownscale) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kSmartSelectionServerSuggestions,
      {{kSmartSelectionServerCropPadding.name, "10"},
       {kSmartSelectionServerMaxScreenshotDimension.name, "50"}});

  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service().RegisterTool(&gemini_tool);

  optimization_guide::proto::SmartSelectionSuggestionsResponse response;
  optimization_guide::proto::SmartSelectionSuggestion* s1 =
      response.add_suggestions();
  s1->set_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  s1->set_label("Cropped and Downscaled Action");

  EXPECT_CALL(mock_model_executor(),
              ExecuteModel(optimization_guide::ModelBasedCapabilityKey::
                               kSmartSelectionSuggestions,
                           _, _, _))
      .WillOnce(
          [&](optimization_guide::ModelBasedCapabilityKey feature,
              const google::protobuf::MessageLite& request_metadata,
              const optimization_guide::ModelExecutionOptions& options,
              optimization_guide::OptimizationGuideModelExecutionResultCallback
                  callback) {
            const auto& request =
                static_cast<const optimization_guide::proto::
                                SmartSelectionSuggestionsRequest&>(
                    request_metadata);
            ASSERT_EQ(request.areas_of_interest().size(), 1);
            const optimization_guide::proto::AreaOfInterest& proto_aoi =
                request.areas_of_interest(0);
            SkBitmap decoded = gfx::PNGCodec::Decode(
                base::as_byte_span(proto_aoi.image_bytes()));
            // Original: 200x200, selection (40, 40, 60, 60).
            // Padded selection with padding 10: (30, 30, 80, 80).
            // Cropped size: 80x80. Selection relative to crop: (10, 10, 60,
            // 60). Downscaled to max dimension 50: scale 50 / 80 = 0.625.
            // Downscaled size: 50x50.
            // Scaled selection: (round(10 * 0.625), round(10 * 0.625),
            //                    round(70 * 0.625) - 6, round(70 * 0.625) - 6)
            //                 = (6, 6, 38, 38).
            EXPECT_EQ(decoded.width(), 50);
            EXPECT_EQ(decoded.height(), 50);
            EXPECT_EQ(proto_aoi.selection().x(), 6);
            EXPECT_EQ(proto_aoi.selection().y(), 6);
            EXPECT_EQ(proto_aoi.selection().width(), 38);
            EXPECT_EQ(proto_aoi.selection().height(), 38);
            std::move(callback).Run(
                optimization_guide::OptimizationGuideModelExecutionResult(
                    base::ok(optimization_guide::AnyWrapProto(response)),
                    /*execution_info=*/nullptr),
                /*log_entry=*/nullptr);
          });

  PageContextWithSelection context;
  context.page_context.screenshot.allocN32Pixels(200, 200);
  context.page_context.screenshot.eraseColor(SK_ColorRED);
  context.area_of_interest.bounds = gfx::Rect(40, 40, 60, 60);

  SuggestionsFuture future;
  service().RequestSuggestions(context, /*active_endpoint_id=*/std::nullopt,
                               future.GetCallback());

  EXPECT_THAT(
      std::get<0>(future.Take()),
      ElementsAre(SuggestionWithLabel(u"Cropped and Downscaled Action")));

  service().UnregisterTool(&gemini_tool);
}

// Tests that a polyline selection populates `proto::AreaOfInterest::selection`
// with its enclosing bounding box.
TEST_F(SuggestionServiceUnitTest, RequestSuggestionsWithPolylineSelection) {
  base::test::ScopedFeatureList feature_list{kSmartSelectionServerSuggestions};

  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service().RegisterTool(&gemini_tool);

  PageContextWithSelection context;
  context.page_context.screenshot = MakeScreenshot(100, 100);
  context.area_of_interest.bounds = std::vector<gfx::Point>{
      gfx::Point(10, 40),
      gfx::Point(25, 20),
      gfx::Point(40, 35),
      gfx::Point(30, 60),
  };

  CapturedServerRequest result =
      RequestSuggestionsAndCaptureAoi(std::move(context), "Polyline Action");
  EXPECT_THAT(result.suggestions,
              ElementsAre(SuggestionWithLabel(u"Polyline Action")));
  ASSERT_TRUE(result.proto_aoi.has_value());
  SkBitmap decoded = gfx::PNGCodec::Decode(
      base::as_byte_span(result.proto_aoi->image_bytes()));
  EXPECT_EQ(decoded.width(), 100);
  EXPECT_EQ(decoded.height(), 100);
  ASSERT_TRUE(result.proto_aoi->has_selection());
  EXPECT_EQ(result.proto_aoi->selection().x(), 10);
  EXPECT_EQ(result.proto_aoi->selection().y(), 20);
  EXPECT_EQ(result.proto_aoi->selection().width(), 30);
  EXPECT_EQ(result.proto_aoi->selection().height(), 40);

  service().UnregisterTool(&gemini_tool);
}

// Tests that polyline selections participate in screenshot cropping,
// downscaling, and feedback ZIP capture using their enclosing bounding box.
TEST_F(SuggestionServiceUnitTest,
       RequestSuggestionsWithPolylineCropAndDownscale) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kSmartSelectionServerSuggestions,
      {{kSmartSelectionServerCropPadding.name, "10"},
       {kSmartSelectionServerMaxScreenshotDimension.name, "50"}});

  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service().RegisterTool(&gemini_tool);

  PageContextWithSelection context;
  context.page_context.screenshot = MakeScreenshot(200, 200);
  context.area_of_interest.bounds = std::vector<gfx::Point>{
      gfx::Point(40, 70),
      gfx::Point(65, 40),
      gfx::Point(100, 80),
      gfx::Point(70, 100),
  };

  CapturedServerRequest result = RequestSuggestionsAndCaptureAoi(
      std::move(context), "Cropped Polyline Action");
  EXPECT_THAT(result.suggestions,
              ElementsAre(SuggestionWithLabel(u"Cropped Polyline Action")));
  ASSERT_TRUE(result.proto_aoi.has_value());
  SkBitmap decoded = gfx::PNGCodec::Decode(
      base::as_byte_span(result.proto_aoi->image_bytes()));
  // Polyline enclosing rect is (40, 40, 60, 60), padded by 10 to (30, 30, 80,
  // 80), then downscaled to 50x50 (scale 0.625).
  EXPECT_EQ(decoded.width(), 50);
  EXPECT_EQ(decoded.height(), 50);
  ASSERT_TRUE(result.proto_aoi->has_selection());
  EXPECT_EQ(result.proto_aoi->selection().x(), 6);
  EXPECT_EQ(result.proto_aoi->selection().y(), 6);
  EXPECT_EQ(result.proto_aoi->selection().width(), 38);
  EXPECT_EQ(result.proto_aoi->selection().height(), 38);

  base::flat_map<std::string, std::string> files =
      CreateAndUnzip(result.zip_builder);
  SkBitmap full_screenshot =
      gfx::PNGCodec::Decode(base::as_byte_span(files["screenshot.png"]));
  EXPECT_EQ(full_screenshot.width(), 200);
  EXPECT_EQ(full_screenshot.height(), 200);
  SkBitmap mes_screenshot =
      gfx::PNGCodec::Decode(base::as_byte_span(files["mes_screenshot.png"]));
  EXPECT_EQ(mes_screenshot.width(), 50);
  EXPECT_EQ(mes_screenshot.height(), 50);
  optimization_guide::proto::SmartSelectionSuggestionsRequest zip_request;
  ASSERT_TRUE(zip_request.ParseFromString(files["request.pb"]));
  ASSERT_EQ(zip_request.areas_of_interest_size(), 1);
  EXPECT_THAT(zip_request.areas_of_interest(0), EqualsProto(*result.proto_aoi));

  service().UnregisterTool(&gemini_tool);
}

// Tests that an empty polyline leaves `proto::AreaOfInterest::selection` unset
// and does not crop the screenshot while still respecting downscaling.
TEST_F(SuggestionServiceUnitTest,
       RequestSuggestionsWithEmptyPolylineLeavesSelectionUnset) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kSmartSelectionServerSuggestions,
      {{kSmartSelectionServerCropPadding.name, "10"},
       {kSmartSelectionServerMaxScreenshotDimension.name, "50"}});

  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service().RegisterTool(&gemini_tool);

  PageContextWithSelection context;
  context.page_context.screenshot = MakeScreenshot(200, 100);
  context.area_of_interest.bounds = std::vector<gfx::Point>{};

  CapturedServerRequest result =
      RequestSuggestionsAndCaptureAoi(std::move(context));
  EXPECT_THAT(result.suggestions, IsEmpty());
  ASSERT_TRUE(result.proto_aoi.has_value());
  EXPECT_FALSE(result.proto_aoi->has_selection());
  SkBitmap decoded = gfx::PNGCodec::Decode(
      base::as_byte_span(result.proto_aoi->image_bytes()));
  // Original 200x100 uncropped, downscaled by 0.25 to fit within 50.
  EXPECT_EQ(decoded.width(), 50);
  EXPECT_EQ(decoded.height(), 25);

  service().UnregisterTool(&gemini_tool);
}

// Tests that setting `kSmartSelectionServerMaxScreenshotDimension` to 0 drops
// both the screenshot and `proto::AreaOfInterest::selection`.
TEST_F(SuggestionServiceUnitTest,
       RequestSuggestionsWithMaxDimensionZeroDropsImageAndSelection) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kSmartSelectionServerSuggestions,
      {{kSmartSelectionServerMaxScreenshotDimension.name, "0"}});

  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service().RegisterTool(&gemini_tool);

  // Empty polyline with non-empty screenshot.
  {
    SCOPED_TRACE("empty polyline");
    PageContextWithSelection context;
    context.page_context.screenshot = MakeScreenshot(200, 100);
    context.area_of_interest.bounds = std::vector<gfx::Point>{};
    CapturedServerRequest result =
        RequestSuggestionsAndCaptureAoi(std::move(context));
    ASSERT_TRUE(result.proto_aoi.has_value());
    EXPECT_FALSE(result.proto_aoi->has_image_bytes());
    EXPECT_FALSE(result.proto_aoi->has_selection());
  }

  // Non-empty polyline with non-empty screenshot.
  {
    SCOPED_TRACE("non-empty polyline");
    PageContextWithSelection context;
    context.page_context.screenshot = MakeScreenshot(200, 100);
    context.area_of_interest.bounds =
        std::vector<gfx::Point>{gfx::Point(10, 20), gfx::Point(40, 60)};
    CapturedServerRequest result =
        RequestSuggestionsAndCaptureAoi(std::move(context));
    ASSERT_TRUE(result.proto_aoi.has_value());
    EXPECT_FALSE(result.proto_aoi->has_image_bytes());
    EXPECT_FALSE(result.proto_aoi->has_selection());
  }

  // Non-empty polyline with already-empty screenshot.
  {
    SCOPED_TRACE("empty screenshot");
    PageContextWithSelection context;
    context.area_of_interest.bounds =
        std::vector<gfx::Point>{gfx::Point(10, 20), gfx::Point(40, 60)};
    CapturedServerRequest result =
        RequestSuggestionsAndCaptureAoi(std::move(context));
    ASSERT_TRUE(result.proto_aoi.has_value());
    EXPECT_FALSE(result.proto_aoi->has_image_bytes());
    EXPECT_FALSE(result.proto_aoi->has_selection());
  }

  service().UnregisterTool(&gemini_tool);
}

// Tests that downscaling keeps edge-adjacent 1px polylines inside the
// downscaled screenshot bounds even when the shorter dimension rounds down.
TEST_F(SuggestionServiceUnitTest,
       RequestSuggestionsWithDownscaledEdgePolyline) {
  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service().RegisterTool(&gemini_tool);

  // Uncropped 400x101 downscaled to 100x25 with bottom-row underline y=100.
  {
    SCOPED_TRACE("uncropped 400x101 bottom row");
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        kSmartSelectionServerSuggestions,
        {{kSmartSelectionServerMaxScreenshotDimension.name, "100"}});

    PageContextWithSelection context;
    context.page_context.screenshot = MakeScreenshot(400, 101);
    context.area_of_interest.bounds =
        std::vector<gfx::Point>{gfx::Point(100, 100), gfx::Point(200, 100)};
    CapturedServerRequest result =
        RequestSuggestionsAndCaptureAoi(std::move(context));
    ASSERT_TRUE(result.proto_aoi.has_value());
    SkBitmap decoded = gfx::PNGCodec::Decode(
        base::as_byte_span(result.proto_aoi->image_bytes()));
    EXPECT_EQ(decoded.width(), 100);
    EXPECT_EQ(decoded.height(), 25);
    ASSERT_TRUE(result.proto_aoi->has_selection());
    EXPECT_EQ(result.proto_aoi->selection().x(), 25);
    EXPECT_EQ(result.proto_aoi->selection().y(), 24);
    EXPECT_EQ(result.proto_aoi->selection().width(), 25);
    EXPECT_EQ(result.proto_aoi->selection().height(), 1);
  }

  // Cropped + downscaled 500x500 (padding=5 -> 405x6 -> 100x1) bottom-edge
  // underline y=499.
  {
    SCOPED_TRACE("cropped and downscaled 500x500 bottom edge");
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        kSmartSelectionServerSuggestions,
        {{kSmartSelectionServerCropPadding.name, "5"},
         {kSmartSelectionServerMaxScreenshotDimension.name, "100"}});

    PageContextWithSelection context;
    context.page_context.screenshot = MakeScreenshot(500, 500);
    context.area_of_interest.bounds =
        std::vector<gfx::Point>{gfx::Point(0, 499), gfx::Point(400, 499)};
    CapturedServerRequest result =
        RequestSuggestionsAndCaptureAoi(std::move(context));
    ASSERT_TRUE(result.proto_aoi.has_value());
    SkBitmap decoded = gfx::PNGCodec::Decode(
        base::as_byte_span(result.proto_aoi->image_bytes()));
    EXPECT_EQ(decoded.width(), 100);
    EXPECT_EQ(decoded.height(), 1);
    ASSERT_TRUE(result.proto_aoi->has_selection());
    EXPECT_EQ(result.proto_aoi->selection().x(), 0);
    EXPECT_EQ(result.proto_aoi->selection().y(), 0);
    EXPECT_EQ(result.proto_aoi->selection().width(), 99);
    EXPECT_EQ(result.proto_aoi->selection().height(), 1);
  }

  service().UnregisterTool(&gemini_tool);
}

// Tests that in-bounds collinear and single-point polylines expand their
// degenerate axes by 1px inside the screenshot so cropping succeeds, while
// out-of-bounds collinear polylines remain degenerate and do not crop.
TEST_F(SuggestionServiceUnitTest,
       RequestSuggestionsWithCollinearAndSinglePointPolylines) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kSmartSelectionServerSuggestions,
      {{kSmartSelectionServerCropPadding.name, "10"}});

  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service().RegisterTool(&gemini_tool);

  auto run_case = [&](std::vector<gfx::Point> points,
                      const SkBitmap& screenshot) {
    PageContextWithSelection context;
    context.page_context.screenshot = screenshot;
    context.area_of_interest.bounds = std::move(points);
    return RequestSuggestionsAndCaptureAoi(std::move(context));
  };

  const SkBitmap screenshot = MakeScreenshot(200, 100);

  // Horizontal underline inside the screenshot expands via `++max_y`.
  {
    SCOPED_TRACE("horizontal interior");
    CapturedServerRequest result =
        run_case({gfx::Point(40, 50), gfx::Point(80, 50), gfx::Point(120, 50)},
                 screenshot);
    ASSERT_TRUE(result.proto_aoi.has_value());
    SkBitmap decoded = gfx::PNGCodec::Decode(
        base::as_byte_span(result.proto_aoi->image_bytes()));
    EXPECT_EQ(decoded.width(), 100);
    EXPECT_EQ(decoded.height(), 21);
    ASSERT_TRUE(result.proto_aoi->has_selection());
    EXPECT_EQ(result.proto_aoi->selection().x(), 10);
    EXPECT_EQ(result.proto_aoi->selection().y(), 10);
    EXPECT_EQ(result.proto_aoi->selection().width(), 80);
    EXPECT_EQ(result.proto_aoi->selection().height(), 1);
  }

  // Vertical line inside the screenshot expands via `++max_x`.
  {
    SCOPED_TRACE("vertical interior");
    CapturedServerRequest result =
        run_case({gfx::Point(50, 20), gfx::Point(50, 80)}, screenshot);
    ASSERT_TRUE(result.proto_aoi.has_value());
    SkBitmap decoded = gfx::PNGCodec::Decode(
        base::as_byte_span(result.proto_aoi->image_bytes()));
    EXPECT_EQ(decoded.width(), 21);
    EXPECT_EQ(decoded.height(), 80);
    ASSERT_TRUE(result.proto_aoi->has_selection());
    EXPECT_EQ(result.proto_aoi->selection().x(), 10);
    EXPECT_EQ(result.proto_aoi->selection().y(), 10);
    EXPECT_EQ(result.proto_aoi->selection().width(), 1);
    EXPECT_EQ(result.proto_aoi->selection().height(), 60);
  }

  // Vertical line on the right edge nudges inward via `--min_x`.
  {
    SCOPED_TRACE("vertical right edge");
    CapturedServerRequest result =
        run_case({gfx::Point(200, 20), gfx::Point(200, 80)}, screenshot);
    ASSERT_TRUE(result.proto_aoi.has_value());
    SkBitmap decoded = gfx::PNGCodec::Decode(
        base::as_byte_span(result.proto_aoi->image_bytes()));
    EXPECT_EQ(decoded.width(), 11);
    EXPECT_EQ(decoded.height(), 80);
    ASSERT_TRUE(result.proto_aoi->has_selection());
    EXPECT_EQ(result.proto_aoi->selection().x(), 10);
    EXPECT_EQ(result.proto_aoi->selection().y(), 10);
    EXPECT_EQ(result.proto_aoi->selection().width(), 1);
    EXPECT_EQ(result.proto_aoi->selection().height(), 60);
  }

  // Single point on the bottom-right corner nudges inward to stay in-bounds.
  {
    SCOPED_TRACE("bottom-right corner single point");
    CapturedServerRequest result = run_case({gfx::Point(200, 100)}, screenshot);
    ASSERT_TRUE(result.proto_aoi.has_value());
    SkBitmap decoded = gfx::PNGCodec::Decode(
        base::as_byte_span(result.proto_aoi->image_bytes()));
    EXPECT_EQ(decoded.width(), 11);
    EXPECT_EQ(decoded.height(), 11);
    ASSERT_TRUE(result.proto_aoi->has_selection());
    EXPECT_EQ(result.proto_aoi->selection().x(), 10);
    EXPECT_EQ(result.proto_aoi->selection().y(), 10);
    EXPECT_EQ(result.proto_aoi->selection().width(), 1);
    EXPECT_EQ(result.proto_aoi->selection().height(), 1);
  }

  // Partially overlapping horizontal line expands Y and clamps X on crop.
  {
    SCOPED_TRACE("partially overlapping horizontal");
    CapturedServerRequest result =
        run_case({gfx::Point(-20, 50), gfx::Point(30, 50)}, screenshot);
    ASSERT_TRUE(result.proto_aoi.has_value());
    SkBitmap decoded = gfx::PNGCodec::Decode(
        base::as_byte_span(result.proto_aoi->image_bytes()));
    EXPECT_EQ(decoded.width(), 40);
    EXPECT_EQ(decoded.height(), 21);
    ASSERT_TRUE(result.proto_aoi->has_selection());
    EXPECT_EQ(result.proto_aoi->selection().x(), 0);
    EXPECT_EQ(result.proto_aoi->selection().y(), 10);
    EXPECT_EQ(result.proto_aoi->selection().width(), 30);
    EXPECT_EQ(result.proto_aoi->selection().height(), 1);
  }

  // Boundary-touching out-of-bounds horizontal lines remain unexpanded.
  for (const auto& [start, end] :
       std::vector<std::pair<gfx::Point, gfx::Point>>{
           {gfx::Point(200, 50), gfx::Point(300, 50)},
           {gfx::Point(-20, 50), gfx::Point(0, 50)},
       }) {
    SCOPED_TRACE(start.ToString() + ".." + end.ToString());
    CapturedServerRequest result = run_case({start, end}, screenshot);
    ASSERT_TRUE(result.proto_aoi.has_value());
    SkBitmap decoded = gfx::PNGCodec::Decode(
        base::as_byte_span(result.proto_aoi->image_bytes()));
    EXPECT_EQ(decoded.width(), 200);
    EXPECT_EQ(decoded.height(), 100);
    ASSERT_TRUE(result.proto_aoi->has_selection());
    EXPECT_EQ(result.proto_aoi->selection().x(), start.x());
    EXPECT_EQ(result.proto_aoi->selection().y(), start.y());
    EXPECT_EQ(result.proto_aoi->selection().width(), end.x() - start.x());
    EXPECT_EQ(result.proto_aoi->selection().height(), 0);
  }

  // Out-of-bounds X horizontal line does not expand and does not crop.
  {
    SCOPED_TRACE("out-of-bounds X");
    CapturedServerRequest result =
        run_case({gfx::Point(300, 50), gfx::Point(400, 50)}, screenshot);
    ASSERT_TRUE(result.proto_aoi.has_value());
    SkBitmap decoded = gfx::PNGCodec::Decode(
        base::as_byte_span(result.proto_aoi->image_bytes()));
    EXPECT_EQ(decoded.width(), 200);
    EXPECT_EQ(decoded.height(), 100);
    ASSERT_TRUE(result.proto_aoi->has_selection());
    EXPECT_EQ(result.proto_aoi->selection().x(), 300);
    EXPECT_EQ(result.proto_aoi->selection().y(), 50);
    EXPECT_EQ(result.proto_aoi->selection().width(), 100);
    EXPECT_EQ(result.proto_aoi->selection().height(), 0);
  }

  // Out-of-bounds Y horizontal line with in-bounds X does not expand.
  {
    SCOPED_TRACE("out-of-bounds Y");
    CapturedServerRequest result =
        run_case({gfx::Point(40, 101), gfx::Point(80, 101)}, screenshot);
    ASSERT_TRUE(result.proto_aoi.has_value());
    SkBitmap decoded = gfx::PNGCodec::Decode(
        base::as_byte_span(result.proto_aoi->image_bytes()));
    EXPECT_EQ(decoded.width(), 200);
    EXPECT_EQ(decoded.height(), 100);
    ASSERT_TRUE(result.proto_aoi->has_selection());
    EXPECT_EQ(result.proto_aoi->selection().x(), 40);
    EXPECT_EQ(result.proto_aoi->selection().y(), 101);
    EXPECT_EQ(result.proto_aoi->selection().width(), 40);
    EXPECT_EQ(result.proto_aoi->selection().height(), 0);
  }

  // Single point with an empty screenshot does not nudge into negative coords.
  {
    SCOPED_TRACE("empty screenshot");
    CapturedServerRequest result = run_case({gfx::Point(0, 0)}, SkBitmap());
    ASSERT_TRUE(result.proto_aoi.has_value());
    ASSERT_TRUE(result.proto_aoi->has_selection());
    EXPECT_EQ(result.proto_aoi->selection().x(), 0);
    EXPECT_EQ(result.proto_aoi->selection().y(), 0);
    EXPECT_EQ(result.proto_aoi->selection().width(), 0);
    EXPECT_EQ(result.proto_aoi->selection().height(), 0);
  }

  service().UnregisterTool(&gemini_tool);
}

// Tests that partially out-of-bounds and extreme polyline coordinates clamp
// cleanly during cropping and do not overflow when computing bounds.
TEST_F(SuggestionServiceUnitTest,
       RequestSuggestionsWithOutOfBoundsAndExtremePolylineCoordinates) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kSmartSelectionServerSuggestions,
      {{kSmartSelectionServerCropPadding.name, "15"}});

  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service().RegisterTool(&gemini_tool);

  // Partially out-of-bounds polyline clamps to screenshot bounds when cropped.
  {
    SCOPED_TRACE("partially out-of-bounds");
    PageContextWithSelection context;
    context.page_context.screenshot = MakeScreenshot(100, 100);
    context.area_of_interest.bounds =
        std::vector<gfx::Point>{gfx::Point(-10, -20), gfx::Point(40, 60)};
    CapturedServerRequest result =
        RequestSuggestionsAndCaptureAoi(std::move(context));
    ASSERT_TRUE(result.proto_aoi.has_value());
    SkBitmap decoded = gfx::PNGCodec::Decode(
        base::as_byte_span(result.proto_aoi->image_bytes()));
    EXPECT_EQ(decoded.width(), 55);
    EXPECT_EQ(decoded.height(), 75);
    ASSERT_TRUE(result.proto_aoi->has_selection());
    EXPECT_EQ(result.proto_aoi->selection().x(), 0);
    EXPECT_EQ(result.proto_aoi->selection().y(), 0);
    EXPECT_EQ(result.proto_aoi->selection().width(), 40);
    EXPECT_EQ(result.proto_aoi->selection().height(), 60);
  }

  // Extreme int coordinates without screenshot saturate via `SetByBounds`.
  {
    SCOPED_TRACE("extreme without screenshot");
    PageContextWithSelection context;
    context.area_of_interest.bounds = std::vector<gfx::Point>{
        gfx::Point(std::numeric_limits<int>::min(),
                   std::numeric_limits<int>::min()),
        gfx::Point(std::numeric_limits<int>::max(),
                   std::numeric_limits<int>::max()),
    };
    CapturedServerRequest result =
        RequestSuggestionsAndCaptureAoi(std::move(context));
    ASSERT_TRUE(result.proto_aoi.has_value());
    ASSERT_TRUE(result.proto_aoi->has_selection());
    EXPECT_LE(result.proto_aoi->selection().x(), 0);
    EXPECT_LE(result.proto_aoi->selection().y(), 0);
    EXPECT_EQ(result.proto_aoi->selection().width(),
              std::numeric_limits<int>::max());
    EXPECT_EQ(result.proto_aoi->selection().height(),
              std::numeric_limits<int>::max());
  }

  // Extreme spanning coordinates with a non-empty screenshot clamp cleanly to
  // the full screenshot.
  {
    SCOPED_TRACE("extreme spanning with screenshot");
    PageContextWithSelection context;
    context.page_context.screenshot = MakeScreenshot(100, 100);
    context.area_of_interest.bounds = std::vector<gfx::Point>{
        gfx::Point(std::numeric_limits<int>::min(),
                   std::numeric_limits<int>::min()),
        gfx::Point(std::numeric_limits<int>::max(),
                   std::numeric_limits<int>::max()),
    };
    CapturedServerRequest result =
        RequestSuggestionsAndCaptureAoi(std::move(context));
    ASSERT_TRUE(result.proto_aoi.has_value());
    SkBitmap decoded = gfx::PNGCodec::Decode(
        base::as_byte_span(result.proto_aoi->image_bytes()));
    EXPECT_EQ(decoded.width(), 100);
    EXPECT_EQ(decoded.height(), 100);
    ASSERT_TRUE(result.proto_aoi->has_selection());
    EXPECT_EQ(result.proto_aoi->selection().x(), 0);
    EXPECT_EQ(result.proto_aoi->selection().y(), 0);
    EXPECT_EQ(result.proto_aoi->selection().width(), 100);
    EXPECT_EQ(result.proto_aoi->selection().height(), 100);
  }

  // Extreme degenerate point with a non-empty screenshot does not overflow or
  // crop.
  {
    SCOPED_TRACE("extreme degenerate with screenshot");
    PageContextWithSelection context;
    context.page_context.screenshot = MakeScreenshot(100, 100);
    context.area_of_interest.bounds = std::vector<gfx::Point>{
        gfx::Point(std::numeric_limits<int>::max(),
                   std::numeric_limits<int>::max()),
    };
    CapturedServerRequest result =
        RequestSuggestionsAndCaptureAoi(std::move(context));
    ASSERT_TRUE(result.proto_aoi.has_value());
    SkBitmap decoded = gfx::PNGCodec::Decode(
        base::as_byte_span(result.proto_aoi->image_bytes()));
    EXPECT_EQ(decoded.width(), 100);
    EXPECT_EQ(decoded.height(), 100);
    ASSERT_TRUE(result.proto_aoi->has_selection());
    EXPECT_EQ(result.proto_aoi->selection().x(),
              std::numeric_limits<int>::max());
    EXPECT_EQ(result.proto_aoi->selection().y(),
              std::numeric_limits<int>::max());
    EXPECT_EQ(result.proto_aoi->selection().width(), 0);
    EXPECT_EQ(result.proto_aoi->selection().height(), 0);
  }

  service().UnregisterTool(&gemini_tool);
}

// Tests that server errors still complete the suggestion request.
TEST_F(SuggestionServiceUnitTest, RequestSuggestionsServerError) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kSmartSelectionServerSuggestions,
      {{kSmartSelectionServerTimeout.name, "5s"}});

  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service().RegisterTool(&gemini_tool);

  EXPECT_CALL(
      mock_model_executor(),
      ExecuteModel(
          optimization_guide::ModelBasedCapabilityKey::
              kSmartSelectionSuggestions,
          _,
          Field(&optimization_guide::ModelExecutionOptions::execution_timeout,
                base::Seconds(5)),
          _))
      .WillOnce(RunOnceCallback<3>(
          optimization_guide::OptimizationGuideModelExecutionResult(
              base::unexpected(
                  optimization_guide::OptimizationGuideModelExecutionError::
                      FromModelExecutionError(
                          optimization_guide::
                              OptimizationGuideModelExecutionError::
                                  ModelExecutionError::kGenericFailure)),
              /*execution_info=*/nullptr),
          /*log_entry=*/nullptr));

  PageContextWithSelection context;
  SuggestionsFuture future;
  service().RequestSuggestions(context, /*active_endpoint_id=*/std::nullopt,
                               future.GetCallback());

  EXPECT_THAT(std::get<0>(future.Take()), IsEmpty());

  service().UnregisterTool(&gemini_tool);
}

class SuggestionServiceMetricsTest : public ChromeRenderViewHostTestHarness {
 public:
  SuggestionServiceMetricsTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    target_prefs_.registry()->RegisterDictionaryPref(
        variations::prefs::kVariationsGoogleGroups);
    GoogleGroupsManager::RegisterProfilePrefs(source_prefs_.registry());
    google_groups_manager_.emplace(target_prefs_, "Default", source_prefs_);
    eligibility_helper_.emplace(mock_tab_);
    service_.emplace(&mock_tab_, &mock_model_executor_,
                     &google_groups_manager_.value());
    service_->RegisterTool(&gemini_tool_);
  }

  void TearDown() override {
    service_->UnregisterTool(&gemini_tool_);
    service_.reset();
    eligibility_helper_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  optimization_guide::proto::SmartSelectionSuggestionsResponse
  RequestSuggestion(
      const optimization_guide::proto::SmartSelectionLatencyMetrics&
          latency_metrics) {
    optimization_guide::proto::SmartSelectionSuggestionsResponse response;
    auto* s1 = response.add_suggestions();
    s1->set_tool(
        optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
    s1->set_label("Action");

    *response.mutable_latency_metrics() = latency_metrics;

    EXPECT_CALL(mock_model_executor_,
                ExecuteModel(optimization_guide::ModelBasedCapabilityKey::
                                 kSmartSelectionSuggestions,
                             _, _, _))
        .WillOnce(DoAll(
            [this](auto&&...) {
              task_environment()->AdvanceClock(base::Milliseconds(950));
            },
            RunOnceCallback<3>(
                optimization_guide::OptimizationGuideModelExecutionResult(
                    base::ok(optimization_guide::AnyWrapProto(response)),
                    /*execution_info=*/nullptr),
                /*log_entry=*/nullptr)));

    PageContextWithSelection context;
    context.page_context.screenshot.allocN32Pixels(100, 100);
    context.area_of_interest.bounds = gfx::Rect(10, 10, 20, 20);

    SuggestionsFuture future;
    service_->RequestSuggestions(context, /*active_endpoint_id=*/std::nullopt,
                                 future.GetCallback());
    task_environment()->AdvanceClock(base::Milliseconds(300));
    EXPECT_THAT(std::get<0>(future.Take()),
                ElementsAre(SuggestionWithLabel(u"Action")));
    return response;
  }

  void EmitMetrics() {
    NavigateAndCommit(GURL("https://example.com/test"));

    optimization_guide::proto::SmartSelectionLatencyMetrics latency_metrics;
    latency_metrics.set_mes_total_ms(800);
    latency_metrics.set_model_execution_ms(500);
    latency_metrics.set_mes_image_preprocessing_ms(50);
    latency_metrics.set_model_content_processing_ms(100);
    latency_metrics.set_model_prefill_queue_wait_ms(30);
    latency_metrics.set_model_prefill_ms(120);
    latency_metrics.set_model_decode_queue_wait_ms(20);
    latency_metrics.set_model_decode_ms(200);
    RequestSuggestion(latency_metrics);
  }

  tabs::MockTabInterface& mock_tab() { return mock_tab_; }

 private:
  base::test::ScopedFeatureList feature_list_{kSmartSelectionServerSuggestions};
  TestingPrefServiceSimple target_prefs_;
  sync_preferences::TestingPrefServiceSyncable source_prefs_;
  std::optional<GoogleGroupsManager> google_groups_manager_;
  tabs::MockTabInterface mock_tab_;
  std::optional<FakePageContextEligibilityHelper> eligibility_helper_;
  optimization_guide::MockRemoteModelExecutor mock_model_executor_;
  std::optional<SuggestionService> service_;
  CustomTestTool gemini_tool_{
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME};
};

// Tests that when WebContents is null (e.g. detached tab), UMA is recorded but
// no UKM is emitted and it does not crash.
TEST_F(SuggestionServiceMetricsTest,
       RequestSuggestionsWithoutWebContentsDoesNotRecordUkm) {
  base::HistogramTester histogram_tester;
  ukm::TestAutoSetUkmRecorder ukm_recorder;

  RequestSuggestion({});

  histogram_tester.ExpectTotalCount(
      "SmartSelection.Suggestions.Latency.EndToEnd", 1);

  EXPECT_THAT(ukm_recorder.GetEntriesByName(
                  ukm::builders::SmartSelection_Suggestions::kEntryName),
              IsEmpty());
}

// Tests that successful suggestion requests record UMA metrics with all
// breakdown stages.
TEST_F(SuggestionServiceMetricsTest, RecordsUmaMetricsOnSuccess) {
  ON_CALL(mock_tab(), GetContents()).WillByDefault(Return(web_contents()));
  base::HistogramTester histogram_tester;
  EmitMetrics();
  histogram_tester.ExpectUniqueTimeSample(
      "SmartSelection.Suggestions.Latency.EndToEnd",
      base::Milliseconds(300 + 950), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "SmartSelection.Suggestions.Latency.ClientPrep", base::Milliseconds(300),
      1);
  histogram_tester.ExpectUniqueTimeSample(
      "SmartSelection.Suggestions.Latency.ClientMesRpc",
      base::Milliseconds(950), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "SmartSelection.Suggestions.Latency.MesTotal", base::Milliseconds(800),
      1);
  histogram_tester.ExpectUniqueTimeSample(
      "SmartSelection.Suggestions.Latency.Transmission",
      base::Milliseconds(950 - 800), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "SmartSelection.Suggestions.Latency.ModelRun", base::Milliseconds(500),
      1);
  histogram_tester.ExpectUniqueTimeSample(
      "SmartSelection.Suggestions.Latency.MesOverhead",
      base::Milliseconds(800 - 500), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "SmartSelection.Suggestions.Latency.MesImagePrep", base::Milliseconds(50),
      1);
  histogram_tester.ExpectUniqueTimeSample(
      "SmartSelection.Suggestions.Latency.MesOtherOverhead",
      base::Milliseconds(300 - 50), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "SmartSelection.Suggestions.Latency.ModelContentProc",
      base::Milliseconds(100), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "SmartSelection.Suggestions.Latency.ModelPrefillQueueWait",
      base::Milliseconds(30), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "SmartSelection.Suggestions.Latency.ModelPrefill",
      base::Milliseconds(120), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "SmartSelection.Suggestions.Latency.ModelDecodeQueueWait",
      base::Milliseconds(20), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "SmartSelection.Suggestions.Latency.ModelDecode", base::Milliseconds(200),
      1);
  histogram_tester.ExpectUniqueTimeSample(
      "SmartSelection.Suggestions.Latency.ModelOther",
      base::Milliseconds(500 - 100 - 30 - 120 - 20 - 200), 1);
  histogram_tester.ExpectUniqueSample(
      "SmartSelection.Suggestions.Response.SuggestionCount", 1, 1);
}

// Tests that successful suggestion requests record UKM metrics with all
// breakdown stages.
TEST_F(SuggestionServiceMetricsTest, RecordsUkmMetricsOnSuccess) {
  ON_CALL(mock_tab(), GetContents()).WillByDefault(Return(web_contents()));
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  EmitMetrics();

  auto entries = ukm_recorder.GetEntriesByName(
      ukm::builders::SmartSelection_Suggestions::kEntryName);
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0]->source_id,
            web_contents()->GetPrimaryMainFrame()->GetPageUkmSourceId());

  ukm_recorder.ExpectEntryMetric(
      entries[0],
      ukm::builders::SmartSelection_Suggestions::kLatency_EndToEndMsName,
      ukm::GetExponentialBucketMinForFineUserTiming(300 + 950));
  ukm_recorder.ExpectEntryMetric(
      entries[0],
      ukm::builders::SmartSelection_Suggestions::kLatency_ClientPrepMsName,
      ukm::GetExponentialBucketMinForFineUserTiming(300));
  ukm_recorder.ExpectEntryMetric(
      entries[0],
      ukm::builders::SmartSelection_Suggestions::kLatency_ClientMesRpcMsName,
      ukm::GetExponentialBucketMinForFineUserTiming(950));
  ukm_recorder.ExpectEntryMetric(
      entries[0],
      ukm::builders::SmartSelection_Suggestions::kLatency_MesTotalMsName,
      ukm::GetExponentialBucketMinForFineUserTiming(800));
  ukm_recorder.ExpectEntryMetric(
      entries[0],
      ukm::builders::SmartSelection_Suggestions::kLatency_TransmissionMsName,
      ukm::GetExponentialBucketMinForFineUserTiming(950 - 800));
  ukm_recorder.ExpectEntryMetric(
      entries[0],
      ukm::builders::SmartSelection_Suggestions::kLatency_ModelRunMsName,
      ukm::GetExponentialBucketMinForFineUserTiming(500));
  ukm_recorder.ExpectEntryMetric(
      entries[0],
      ukm::builders::SmartSelection_Suggestions::kLatency_MesOverheadMsName,
      ukm::GetExponentialBucketMinForFineUserTiming(800 - 500));
  ukm_recorder.ExpectEntryMetric(
      entries[0],
      ukm::builders::SmartSelection_Suggestions::kLatency_MesImagePrepMsName,
      ukm::GetExponentialBucketMinForFineUserTiming(50));
  ukm_recorder.ExpectEntryMetric(
      entries[0],
      ukm::builders::SmartSelection_Suggestions::
          kLatency_MesOtherOverheadMsName,
      ukm::GetExponentialBucketMinForFineUserTiming(300 - 50));
  ukm_recorder.ExpectEntryMetric(
      entries[0],
      ukm::builders::SmartSelection_Suggestions::
          kLatency_ModelContentProcMsName,
      ukm::GetExponentialBucketMinForFineUserTiming(100));
  ukm_recorder.ExpectEntryMetric(
      entries[0],
      ukm::builders::SmartSelection_Suggestions::
          kLatency_ModelPrefillQueueWaitMsName,
      ukm::GetExponentialBucketMinForFineUserTiming(30));
  ukm_recorder.ExpectEntryMetric(
      entries[0],
      ukm::builders::SmartSelection_Suggestions::kLatency_ModelPrefillMsName,
      ukm::GetExponentialBucketMinForFineUserTiming(120));
  ukm_recorder.ExpectEntryMetric(
      entries[0],
      ukm::builders::SmartSelection_Suggestions::
          kLatency_ModelDecodeQueueWaitMsName,
      ukm::GetExponentialBucketMinForFineUserTiming(20));
  ukm_recorder.ExpectEntryMetric(
      entries[0],
      ukm::builders::SmartSelection_Suggestions::kLatency_ModelDecodeMsName,
      ukm::GetExponentialBucketMinForFineUserTiming(200));
  ukm_recorder.ExpectEntryMetric(
      entries[0],
      ukm::builders::SmartSelection_Suggestions::kLatency_ModelOtherMsName,
      ukm::GetExponentialBucketMinForFineUserTiming(500 - 100 - 30 - 120 - 20 -
                                                    200));
  ukm_recorder.ExpectEntryMetric(
      entries[0],
      ukm::builders::SmartSelection_Suggestions::kResponse_SuggestionCountName,
      1);
}

// Tests that `FeedbackZipBuilder::CreateZip` creates a valid ZIP archive
// containing the recorded artifacts.
TEST_F(SuggestionServiceUnitTest, CreateFeedbackZip) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kSmartSelectionServerSuggestions,
      {{kSmartSelectionServerCropPadding.name, "15"}});

  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME,
      {"youtube_tool", "workspace_tool"});
  service().RegisterTool(&gemini_tool);

  optimization_guide::proto::SmartSelectionSuggestionsResponse response;
  auto* suggestion1 = response.add_suggestions();
  suggestion1->set_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  suggestion1->set_label("Server Gemini Action");
  auto* suggestion2 = response.add_suggestions();
  suggestion2->set_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GOOGLE_LENS);
  suggestion2->set_label("Unregistered Tool Action");

  EXPECT_CALL(mock_model_executor(),
              ExecuteModel(optimization_guide::ModelBasedCapabilityKey::
                               kSmartSelectionSuggestions,
                           _, _, _))
      .WillOnce(RunOnceCallback<3>(
          optimization_guide::OptimizationGuideModelExecutionResult(
              base::ok(optimization_guide::AnyWrapProto(response)),
              /*execution_info=*/nullptr),
          /*log_entry=*/nullptr));

  PageContextWithSelection context;
  context.page_context.screenshot.allocN32Pixels(100, 100);
  context.page_context.screenshot.eraseColor(SK_ColorGREEN);
  context.area_of_interest.bounds = gfx::Rect(10, 20, 30, 40);
  context.page_context.apc.mutable_main_frame_data()->set_title(
      "Feedback Test Page");
  context.page_context.apc.mutable_main_frame_data()->set_url(
      "https://example.com/feedback");
  context.area_of_interest.selected_text = u"Selected feedback text";

  SuggestionsFuture suggestions_future;
  service().RequestSuggestions(context, /*active_endpoint_id=*/std::nullopt,
                               suggestions_future.GetCallback());
  auto [suggestions, zip_builder] = suggestions_future.Take();

  base::flat_map<std::string, std::string> files = CreateAndUnzip(zip_builder);
  ASSERT_THAT(files,
              ElementsAre(Key("apc.pb"), Key("mes_screenshot.png"),
                          Key("metadata.json"), Key("request.pb"),
                          Key("response.pb"), Key("screenshot.png"),
                          Key("selection.txt"), Key("suggestions.json")));

  SkBitmap screenshot =
      gfx::PNGCodec::Decode(base::as_byte_span(files["screenshot.png"]));
  EXPECT_EQ(screenshot.width(), 100);
  EXPECT_EQ(screenshot.height(), 100);

  SkBitmap mes_screenshot =
      gfx::PNGCodec::Decode(base::as_byte_span(files["mes_screenshot.png"]));
  EXPECT_EQ(mes_screenshot.width(), 55);
  EXPECT_EQ(mes_screenshot.height(), 70);

  optimization_guide::proto::AnnotatedPageContent apc;
  ASSERT_TRUE(apc.ParseFromString(files["apc.pb"]));
  EXPECT_THAT(apc, EqualsProto(context.page_context.apc));

  EXPECT_EQ(files["selection.txt"], "Selected feedback text");

  optimization_guide::proto::SmartSelectionSuggestionsRequest request;
  ASSERT_TRUE(request.ParseFromString(files["request.pb"]));
  EXPECT_THAT(
      request.client_capabilities().available_tools(),
      ElementsAre(ToolWithCapabilities(
          optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME,
          ElementsAre("youtube_tool", "workspace_tool"))));
  ASSERT_EQ(request.areas_of_interest_size(), 1);
  const optimization_guide::proto::AreaOfInterest& proto_aoi =
      request.areas_of_interest(0);
  EXPECT_EQ(proto_aoi.mime_type(), "image/png");
  EXPECT_EQ(proto_aoi.image_bytes(), files["mes_screenshot.png"]);
  EXPECT_EQ(proto_aoi.selection().x(), 10);
  EXPECT_EQ(proto_aoi.selection().y(), 15);
  EXPECT_EQ(proto_aoi.selection().width(), 30);
  EXPECT_EQ(proto_aoi.selection().height(), 40);
  EXPECT_THAT(proto_aoi.annotated_page_content(),
              EqualsProto(context.page_context.apc));

  base::DictValue metadata_dict = ParseJsonDict(files["metadata.json"]);
  EXPECT_THAT(metadata_dict, IsSupersetOfValue(R"({
    "page_url": "https://example.com/feedback",
    "page_context_eligibility": "Eligible",
    "account": {
      "state": "Signed Out",
      "is_signed_in": false,
      "is_google_internal_account": false
    },
    "smart_selection_feature_params": {
      "enabled": true,
      "crop_padding": 15,
      "append_apc": true
    }
  })"));
  EXPECT_NE(metadata_dict.FindDict("os"), nullptr);
  EXPECT_NE(metadata_dict.FindDict("chrome"), nullptr);
  EXPECT_NE(metadata_dict.FindDict("variations"), nullptr);

  optimization_guide::proto::SmartSelectionSuggestionsResponse response_proto;
  ASSERT_TRUE(response_proto.ParseFromString(files["response.pb"]));
  EXPECT_THAT(response_proto, EqualsProto(response));

  EXPECT_THAT(files["suggestions.json"], IsJson(R"([
    {
      "label": "Server Gemini Action",
      "tool": "SMART_SELECTION_TOOL_GEMINI_IN_CHROME"
    }
  ])"));

  service().UnregisterTool(&gemini_tool);
}

// Tests that `FeedbackZipBuilder::CreateZip` writes JPEG screenshots when JPEG
// encoding is configured.
TEST_F(SuggestionServiceUnitTest, CreateFeedbackZipWithJpeg) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kSmartSelectionServerSuggestions,
      {{kSmartSelectionServerJpegQuality.name, "80"}});

  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service().RegisterTool(&gemini_tool);

  EXPECT_CALL(mock_model_executor(),
              ExecuteModel(optimization_guide::ModelBasedCapabilityKey::
                               kSmartSelectionSuggestions,
                           _, _, _))
      .WillOnce(RunOnceCallback<3>(
          optimization_guide::OptimizationGuideModelExecutionResult(
              base::ok(optimization_guide::AnyWrapProto(
                  optimization_guide::proto::
                      SmartSelectionSuggestionsResponse())),
              /*execution_info=*/nullptr),
          /*log_entry=*/nullptr));

  PageContextWithSelection context;
  context.page_context.screenshot.allocN32Pixels(50, 40);
  context.page_context.screenshot.eraseColor(SK_ColorBLUE);
  context.area_of_interest.bounds = gfx::Rect(10, 15, 20, 25);

  SuggestionsFuture suggestions_future;
  service().RequestSuggestions(context, /*active_endpoint_id=*/std::nullopt,
                               suggestions_future.GetCallback());
  auto [suggestions, zip_builder] = suggestions_future.Take();

  base::flat_map<std::string, std::string> files = CreateAndUnzip(zip_builder);

  SkBitmap screenshot =
      gfx::JPEGCodec::Decode(base::as_byte_span(files["screenshot.jpg"]));
  EXPECT_EQ(screenshot.width(), 50);
  EXPECT_EQ(screenshot.height(), 40);

  SkBitmap mes_screenshot =
      gfx::JPEGCodec::Decode(base::as_byte_span(files["mes_screenshot.jpg"]));
  EXPECT_EQ(mes_screenshot.width(), 50);
  EXPECT_EQ(mes_screenshot.height(), 40);

  optimization_guide::proto::SmartSelectionSuggestionsRequest request;
  ASSERT_TRUE(request.ParseFromString(files["request.pb"]));
  ASSERT_EQ(request.areas_of_interest_size(), 1);
  EXPECT_EQ(request.areas_of_interest(0).mime_type(), "image/jpeg");
  EXPECT_EQ(request.areas_of_interest(0).image_bytes(),
            files["mes_screenshot.jpg"]);

  service().UnregisterTool(&gemini_tool);
}

// Tests that `metadata.json` records `"Sign-in Pending"` when the primary
// account is signed in with a persistent refresh-token auth error ("Verify it's
// you").
TEST(SuggestionServiceAccountMetadataTest, CreateFeedbackZipSigninPending) {
  content::BrowserTaskEnvironment task_environment;
  std::unique_ptr<TestingProfile> profile =
      IdentityTestEnvironmentProfileAdaptor::
          CreateProfileForIdentityTestEnvironment();
  IdentityTestEnvironmentProfileAdaptor adaptor(profile.get());
  AccountInfo account =
      adaptor.identity_test_env()->MakePrimaryAccountAvailable(
          "user@google.com", signin::ConsentLevel::kSignin);
  adaptor.identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
      account.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));

  tabs::MockTabInterface mock_tab;
  EXPECT_CALL(mock_tab, GetProfile()).WillRepeatedly(Return(profile.get()));
  EXPECT_CALL(mock_tab, GetContents()).WillRepeatedly(Return(nullptr));

  FeedbackZipBuilder zip_builder;
  zip_builder.SetTab(mock_tab, /*server_suggestions_enabled=*/true);

  base::flat_map<std::string, std::string> files = CreateAndUnzip(zip_builder);
  EXPECT_THAT(ParseJsonDict(files["metadata.json"]), IsSupersetOfValue(R"({
    "account": {
      "state": "Sign-in Pending",
      "is_signed_in": true,
      "is_google_internal_account": true
    }
  })"));
}

// Tests that when server suggestions are disabled, `RequestSuggestions`
// returns a `FeedbackZipBuilder` with no recorded artifacts.
TEST_F(SuggestionServiceUnitTest,
       CreateFeedbackZipWhenServerSuggestionsDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kSmartSelectionServerSuggestions);

  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service().RegisterTool(&gemini_tool);

  EXPECT_CALL(mock_model_executor(), ExecuteModel).Times(0);

  PageContextWithSelection context;
  context.page_context.screenshot.allocN32Pixels(60, 40);
  context.page_context.screenshot.eraseColor(SK_ColorRED);
  context.page_context.apc.mutable_main_frame_data()->set_title(
      "Disabled Server Test");
  context.area_of_interest.selected_text = u"Disabled server selection";

  SuggestionsFuture suggestions_future;
  service().RequestSuggestions(context, /*active_endpoint_id=*/std::nullopt,
                               suggestions_future.GetCallback());
  auto [suggestions, zip_builder] = suggestions_future.Take();
  EXPECT_THAT(suggestions, IsEmpty());

  base::flat_map<std::string, std::string> files = CreateAndUnzip(zip_builder);
  ASSERT_THAT(files, ElementsAre(Key("metadata.json")));
  EXPECT_FALSE(ParseJsonDict(files["metadata.json"])
                   .FindByDottedPath("smart_selection_feature_params.enabled"));

  service().UnregisterTool(&gemini_tool);
}

// Tests that `FeedbackZipBuilder::CreateZip` succeeds before any
// `RequestSuggestions` call and produces a valid ZIP archive containing
// `metadata.json`.
TEST_F(SuggestionServiceUnitTest, CreateFeedbackZipBeforeAnyRequest) {
  base::flat_map<std::string, std::string> files =
      CreateAndUnzip(FeedbackZipBuilder());
  ASSERT_THAT(files, ElementsAre(Key("metadata.json")));
  EXPECT_FALSE(
      ParseJsonDict(files["metadata.json"]).Find("page_context_eligibility"));
}

// Tests that `metadata.json` records the tab's page context eligibility status
// for each eligibility state and when the helper is missing.
TEST_F(SuggestionServiceUnitTest,
       CreateFeedbackZipRecordsPageContextEligibility) {
  auto get_eligibility_from_zip = [](tabs::TabInterface& tab) {
    FeedbackZipBuilder zip_builder;
    zip_builder.SetTab(tab, /*server_suggestions_enabled=*/true);
    base::flat_map<std::string, std::string> files =
        CreateAndUnzip(zip_builder);
    const base::DictValue metadata_dict = ParseJsonDict(files["metadata.json"]);
    const std::string* const value =
        metadata_dict.FindString("page_context_eligibility");
    return value ? *value : std::string();
  };

  eligibility_helper().SetStatus(
      optimization_guide::PageContextEligibilityStatus::kEligible);
  EXPECT_EQ(get_eligibility_from_zip(mock_tab()), "Eligible");

  eligibility_helper().SetStatus(
      optimization_guide::PageContextEligibilityStatus::kNotEligible);
  EXPECT_EQ(get_eligibility_from_zip(mock_tab()), "Not Eligible");

  eligibility_helper().SetStatus(
      optimization_guide::PageContextEligibilityStatus::kUnknown);
  EXPECT_EQ(get_eligibility_from_zip(mock_tab()), "Unknown");

  tabs::MockTabInterface tab_without_helper;
  EXPECT_EQ(get_eligibility_from_zip(tab_without_helper), "Missing");
}

// Tests that overlapping `RequestSuggestions` calls receive isolated
// `FeedbackZipBuilder` instances so a late response from an earlier request
// does not overwrite or pollute a newer request's feedback ZIP archive.
TEST_F(SuggestionServiceUnitTest,
       ConcurrentRequestsHaveIsolatedFeedbackZipBuilders) {
  base::test::ScopedFeatureList feature_list{kSmartSelectionServerSuggestions};

  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service().RegisterTool(&gemini_tool);

  optimization_guide::OptimizationGuideModelExecutionResultCallback
      mes_callback_1;
  optimization_guide::OptimizationGuideModelExecutionResultCallback
      mes_callback_2;

  EXPECT_CALL(mock_model_executor(),
              ExecuteModel(optimization_guide::ModelBasedCapabilityKey::
                               kSmartSelectionSuggestions,
                           _, _, _))
      .WillOnce(MoveArg<3>(&mes_callback_1))
      .WillOnce(MoveArg<3>(&mes_callback_2));

  PageContextWithSelection context_1;
  context_1.page_context.screenshot.allocN32Pixels(10, 10);
  context_1.page_context.screenshot.eraseColor(SK_ColorBLUE);
  context_1.area_of_interest.selected_text = u"Stale selection";

  SuggestionsFuture future_1;
  service().RequestSuggestions(context_1, /*active_endpoint_id=*/std::nullopt,
                               future_1.GetCallback());
  ASSERT_TRUE(base::test::RunUntil([&] { return !mes_callback_1.is_null(); }));

  PageContextWithSelection context_2;
  context_2.page_context.screenshot.allocN32Pixels(10, 10);
  context_2.page_context.screenshot.eraseColor(SK_ColorGREEN);
  context_2.area_of_interest.selected_text = u"Fresh selection";

  SuggestionsFuture future_2;
  service().RequestSuggestions(context_2, /*active_endpoint_id=*/std::nullopt,
                               future_2.GetCallback());
  ASSERT_TRUE(base::test::RunUntil([&] { return !mes_callback_2.is_null(); }));

  // Complete Request 2 first with "Fresh Suggestion".
  optimization_guide::proto::SmartSelectionSuggestionsResponse fresh_response;
  auto* fresh_s = fresh_response.add_suggestions();
  fresh_s->set_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  fresh_s->set_label("Fresh Suggestion");
  std::move(mes_callback_2)
      .Run(optimization_guide::OptimizationGuideModelExecutionResult(
               base::ok(optimization_guide::AnyWrapProto(fresh_response)),
               /*execution_info=*/nullptr),
           /*log_entry=*/nullptr);

  auto [suggestions_2, zip_builder_2] = future_2.Take();
  EXPECT_THAT(suggestions_2,
              ElementsAre(SuggestionWithLabel(u"Fresh Suggestion")));

  // Complete Request 1 late (after Request 2 started and completed) with
  // "Stale Suggestion".
  optimization_guide::proto::SmartSelectionSuggestionsResponse stale_response;
  auto* stale_s = stale_response.add_suggestions();
  stale_s->set_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  stale_s->set_label("Stale Suggestion");
  std::move(mes_callback_1)
      .Run(optimization_guide::OptimizationGuideModelExecutionResult(
               base::ok(optimization_guide::AnyWrapProto(stale_response)),
               /*execution_info=*/nullptr),
           /*log_entry=*/nullptr);

  auto [suggestions_1, zip_builder_1] = future_1.Take();
  EXPECT_THAT(suggestions_1,
              ElementsAre(SuggestionWithLabel(u"Stale Suggestion")));

  base::flat_map<std::string, std::string> files_2 =
      CreateAndUnzip(zip_builder_2);
  EXPECT_EQ(files_2["selection.txt"], "Fresh selection");
  EXPECT_THAT(files_2["suggestions.json"], IsJson(R"([
    {
      "label": "Fresh Suggestion",
      "tool": "SMART_SELECTION_TOOL_GEMINI_IN_CHROME"
    }
  ])"));

  base::flat_map<std::string, std::string> files_1 =
      CreateAndUnzip(zip_builder_1);
  EXPECT_EQ(files_1["selection.txt"], "Stale selection");
  EXPECT_THAT(files_1["suggestions.json"], IsJson(R"([
    {
      "label": "Stale Suggestion",
      "tool": "SMART_SELECTION_TOOL_GEMINI_IN_CHROME"
    }
  ])"));

  service().UnregisterTool(&gemini_tool);
}

// Tests that when `ExecuteModel` returns an error, `SuggestionsCallback`
// receives empty suggestions and a `FeedbackZipBuilder` containing all
// request-side artifacts without `response.pb` or `suggestions.json`.
TEST_F(SuggestionServiceUnitTest, CreateFeedbackZipOnServerError) {
  base::test::ScopedFeatureList feature_list{kSmartSelectionServerSuggestions};

  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service().RegisterTool(&gemini_tool);

  EXPECT_CALL(mock_model_executor(),
              ExecuteModel(optimization_guide::ModelBasedCapabilityKey::
                               kSmartSelectionSuggestions,
                           _, _, _))
      .WillOnce(RunOnceCallback<3>(
          optimization_guide::OptimizationGuideModelExecutionResult(
              base::unexpected(
                  optimization_guide::OptimizationGuideModelExecutionError::
                      FromModelExecutionError(
                          optimization_guide::
                              OptimizationGuideModelExecutionError::
                                  ModelExecutionError::kGenericFailure)),
              /*execution_info=*/nullptr),
          /*log_entry=*/nullptr));

  PageContextWithSelection context;
  context.page_context.screenshot.allocN32Pixels(40, 30);
  context.page_context.screenshot.eraseColor(SK_ColorGREEN);
  context.area_of_interest.bounds = gfx::Rect(5, 5, 20, 15);
  context.page_context.apc.mutable_main_frame_data()->set_title(
      "Server Error Page");
  context.area_of_interest.selected_text = u"Error selection text";

  SuggestionsFuture suggestions_future;
  service().RequestSuggestions(context, /*active_endpoint_id=*/std::nullopt,
                               suggestions_future.GetCallback());
  auto [suggestions, zip_builder] = suggestions_future.Take();
  EXPECT_THAT(suggestions, IsEmpty());

  EXPECT_THAT(CreateAndUnzip(zip_builder),
              ElementsAre(Key("apc.pb"), Key("mes_screenshot.png"),
                          Key("metadata.json"), Key("request.pb"),
                          Key("screenshot.png"), Key("selection.txt")));

  service().UnregisterTool(&gemini_tool);
}

TEST_F(SuggestionServiceUnitTest, UpdateScreenContentPrewarmsAuthToken) {
  base::test::ScopedFeatureList feature_list{kSmartSelectionServerSuggestions};
  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service().RegisterTool(&gemini_tool);

  EXPECT_CALL(
      mock_model_executor(),
      PrewarmModelExecution(optimization_guide::ModelBasedCapabilityKey::
                                kSmartSelectionSuggestions));

  service().UpdateScreenContent(
      SkBitmap(), optimization_guide::proto::AnnotatedPageContent());

  service().UnregisterTool(&gemini_tool);
}

TEST_F(SuggestionServiceUnitTest, UpdateScreenContentThrottledByCooldown) {
  base::test::ScopedFeatureList feature_list{kSmartSelectionServerSuggestions};
  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service().RegisterTool(&gemini_tool);

  MockFunction<void(int check_point_id)> check;
  {
    InSequence s;
    EXPECT_CALL(
        mock_model_executor(),
        PrewarmModelExecution(optimization_guide::ModelBasedCapabilityKey::
                                  kSmartSelectionSuggestions));
    EXPECT_CALL(check, Call(1));
    EXPECT_CALL(check, Call(2));
    EXPECT_CALL(
        mock_model_executor(),
        PrewarmModelExecution(optimization_guide::ModelBasedCapabilityKey::
                                  kSmartSelectionSuggestions));
  }

  // First call should prewarm.
  service().UpdateScreenContent(
      SkBitmap(), optimization_guide::proto::AnnotatedPageContent());
  check.Call(1);

  // Second call immediately within cooldown should be dropped.
  service().UpdateScreenContent(
      SkBitmap(), optimization_guide::proto::AnnotatedPageContent());

  // Fast forward past cooldown (default 30 seconds).
  FastForwardBy(base::Seconds(35));
  check.Call(2);

  // Third call after cooldown should prewarm again.
  service().UpdateScreenContent(
      SkBitmap(), optimization_guide::proto::AnnotatedPageContent());

  service().UnregisterTool(&gemini_tool);
}

TEST_F(SuggestionServiceUnitTest,
       UpdateScreenContentDoesNotPrewarmWhenDisabled) {
  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service().RegisterTool(&gemini_tool);

  EXPECT_CALL(
      mock_model_executor(),
      PrewarmModelExecution(optimization_guide::ModelBasedCapabilityKey::
                                kSmartSelectionSuggestions))
      .Times(0);

  // Server suggestions feature is disabled by default.
  service().UpdateScreenContent(
      SkBitmap(), optimization_guide::proto::AnnotatedPageContent());

  service().UnregisterTool(&gemini_tool);
}

TEST_F(SuggestionServiceUnitTest,
       UpdateScreenContentDoesNotPrewarmWhenParamDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kSmartSelectionServerSuggestions,
      {{kSmartSelectionServerPrewarmAuthToken.name, "false"}});

  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service().RegisterTool(&gemini_tool);

  EXPECT_CALL(
      mock_model_executor(),
      PrewarmModelExecution(optimization_guide::ModelBasedCapabilityKey::
                                kSmartSelectionSuggestions))
      .Times(0);

  service().UpdateScreenContent(
      SkBitmap(), optimization_guide::proto::AnnotatedPageContent());

  service().UnregisterTool(&gemini_tool);
}

TEST_F(SuggestionServiceUnitTest,
       UpdateScreenContentDoesNotPrewarmWithoutTools) {
  base::test::ScopedFeatureList feature_list{kSmartSelectionServerSuggestions};

  EXPECT_CALL(
      mock_model_executor(),
      PrewarmModelExecution(optimization_guide::ModelBasedCapabilityKey::
                                kSmartSelectionSuggestions))
      .Times(0);

  service().UpdateScreenContent(
      SkBitmap(), optimization_guide::proto::AnnotatedPageContent());
}

TEST_F(SuggestionServiceUnitTest, RequestSuggestionsPrewarmsWhenNotPrewarmed) {
  base::test::ScopedFeatureList feature_list{kSmartSelectionServerSuggestions};
  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service().RegisterTool(&gemini_tool);

  EXPECT_CALL(
      mock_model_executor(),
      PrewarmModelExecution(optimization_guide::ModelBasedCapabilityKey::
                                kSmartSelectionSuggestions));

  PageContextWithSelection context;
  SuggestionsFuture future;
  service().RequestSuggestions(context, /*active_endpoint_id=*/std::nullopt,
                               future.GetCallback());

  service().UnregisterTool(&gemini_tool);
}

TEST_F(SuggestionServiceUnitTest,
       RequestSuggestionsDoesNotPrewarmIfRecentlyPrewarmed) {
  base::test::ScopedFeatureList feature_list{kSmartSelectionServerSuggestions};
  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service().RegisterTool(&gemini_tool);

  // Prewarm once via UpdateScreenContent.
  EXPECT_CALL(
      mock_model_executor(),
      PrewarmModelExecution(optimization_guide::ModelBasedCapabilityKey::
                                kSmartSelectionSuggestions));
  service().UpdateScreenContent(
      SkBitmap(), optimization_guide::proto::AnnotatedPageContent());

  // Calling RequestSuggestions right after should not trigger a second prewarm.
  PageContextWithSelection context;
  SuggestionsFuture future;
  service().RequestSuggestions(context, /*active_endpoint_id=*/std::nullopt,
                               future.GetCallback());

  service().UnregisterTool(&gemini_tool);
}

TEST_F(SuggestionServiceUnitTest, MaybePrewarmServerRequestPrewarmsAuthToken) {
  base::test::ScopedFeatureList feature_list{kSmartSelectionServerSuggestions};
  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service().RegisterTool(&gemini_tool);

  EXPECT_CALL(
      mock_model_executor(),
      PrewarmModelExecution(optimization_guide::ModelBasedCapabilityKey::
                                kSmartSelectionSuggestions));

  service().MaybePrewarmServerRequest();

  service().UnregisterTool(&gemini_tool);
}

TEST_F(SuggestionServiceUnitTest,
       MaybePrewarmServerRequestDoesNotPrewarmWhenNotInGoogleGroup) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kSmartSelectionServerSuggestions,
      {{variations::internal::kGoogleGroupFeatureParamName, "1234"}});

  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service().RegisterTool(&gemini_tool);

  EXPECT_CALL(
      mock_model_executor(),
      PrewarmModelExecution(optimization_guide::ModelBasedCapabilityKey::
                                kSmartSelectionSuggestions))
      .Times(0);

  service().MaybePrewarmServerRequest();

  service().UnregisterTool(&gemini_tool);
}

// Tests that server suggestions are not requested when the page is ineligible.
TEST_F(SuggestionServiceUnitTest,
       ServerSuggestionsNotRequestedWhenPageNotEligible) {
  base::test::ScopedFeatureList feature_list{kSmartSelectionServerSuggestions};
  eligibility_helper().SetStatus(
      optimization_guide::PageContextEligibilityStatus::kNotEligible);

  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service().RegisterTool(&gemini_tool);

  EXPECT_CALL(mock_model_executor(), PrewarmModelExecution).Times(0);
  EXPECT_CALL(mock_model_executor(), ExecuteModel).Times(0);

  PageContextWithSelection context;
  SuggestionsFuture future;
  service().RequestSuggestions(context, /*active_endpoint_id=*/std::nullopt,
                               future.GetCallback());

  EXPECT_THAT(std::get<0>(future.Take()), IsEmpty());

  service().UnregisterTool(&gemini_tool);
}

// Tests that server suggestions are not requested when page eligibility is
// unknown.
TEST_F(SuggestionServiceUnitTest,
       ServerSuggestionsNotRequestedWhenPageEligibilityUnknown) {
  base::test::ScopedFeatureList feature_list{kSmartSelectionServerSuggestions};
  eligibility_helper().SetStatus(
      optimization_guide::PageContextEligibilityStatus::kUnknown);

  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service().RegisterTool(&gemini_tool);

  EXPECT_CALL(mock_model_executor(), PrewarmModelExecution).Times(0);
  EXPECT_CALL(mock_model_executor(), ExecuteModel).Times(0);

  PageContextWithSelection context;
  SuggestionsFuture future;
  service().RequestSuggestions(context, /*active_endpoint_id=*/std::nullopt,
                               future.GetCallback());

  EXPECT_THAT(std::get<0>(future.Take()), IsEmpty());

  service().UnregisterTool(&gemini_tool);
}

// Tests that server suggestions fail closed when no eligibility helper is
// attached to the tab.
TEST_F(SuggestionServiceUnitTest,
       ServerSuggestionsNotRequestedWhenEligibilityHelperMissing) {
  base::test::ScopedFeatureList feature_list{kSmartSelectionServerSuggestions};

  tabs::MockTabInterface tab_without_helper;
  SuggestionService service_without_helper(&tab_without_helper,
                                           &mock_model_executor(),
                                           /*google_groups_manager=*/nullptr);
  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service_without_helper.RegisterTool(&gemini_tool);

  EXPECT_CALL(mock_model_executor(), PrewarmModelExecution).Times(0);
  EXPECT_CALL(mock_model_executor(), ExecuteModel).Times(0);

  PageContextWithSelection context;
  SuggestionsFuture future;
  service_without_helper.RequestSuggestions(
      context, /*active_endpoint_id=*/std::nullopt, future.GetCallback());

  EXPECT_THAT(std::get<0>(future.Take()), IsEmpty());

  service_without_helper.UnregisterTool(&gemini_tool);
}

// Tests that prewarming is skipped when the page is ineligible without
// consuming the prewarm cooldown.
TEST_F(SuggestionServiceUnitTest,
       MaybePrewarmServerRequestSkippedWhenPageNotEligible) {
  base::test::ScopedFeatureList feature_list{kSmartSelectionServerSuggestions};
  eligibility_helper().SetStatus(
      optimization_guide::PageContextEligibilityStatus::kNotEligible);

  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service().RegisterTool(&gemini_tool);

  EXPECT_CALL(mock_model_executor(), PrewarmModelExecution).Times(0);
  service().MaybePrewarmServerRequest();

  eligibility_helper().SetStatus(
      optimization_guide::PageContextEligibilityStatus::kEligible);
  EXPECT_CALL(
      mock_model_executor(),
      PrewarmModelExecution(optimization_guide::ModelBasedCapabilityKey::
                                kSmartSelectionSuggestions));
  service().MaybePrewarmServerRequest();

  service().UnregisterTool(&gemini_tool);
}

// Tests that a request aborted by an eligibility transition during screenshot
// encoding does not call ExecuteModel.
TEST_F(SuggestionServiceUnitTest,
       RequestSuggestionsAbortedBeforeExecuteModelWhenIneligibleDuringEncode) {
  base::test::ScopedFeatureList feature_list{kSmartSelectionServerSuggestions};

  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service().RegisterTool(&gemini_tool);

  EXPECT_CALL(mock_model_executor(), ExecuteModel).Times(0);

  PageContextWithSelection context;
  context.page_context.screenshot.allocN32Pixels(20, 20);
  context.page_context.screenshot.eraseColor(SK_ColorRED);

  SuggestionsFuture future;
  service().RequestSuggestions(context, /*active_endpoint_id=*/std::nullopt,
                               future.GetCallback());
  eligibility_helper().SetStatus(
      optimization_guide::PageContextEligibilityStatus::kNotEligible);

  EXPECT_THAT(std::get<0>(future.Take()), IsEmpty());

  service().UnregisterTool(&gemini_tool);
}

// Tests that a server response is discarded without recording latency metrics
// if the page becomes ineligible while the RPC is in flight.
TEST_F(SuggestionServiceUnitTest,
       RequestSuggestionsDiscardsResponseWhenIneligibleDuringRpc) {
  base::test::ScopedFeatureList feature_list{kSmartSelectionServerSuggestions};

  CustomTestTool gemini_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  service().RegisterTool(&gemini_tool);

  optimization_guide::OptimizationGuideModelExecutionResultCallback
      mes_callback;
  EXPECT_CALL(mock_model_executor(),
              ExecuteModel(optimization_guide::ModelBasedCapabilityKey::
                               kSmartSelectionSuggestions,
                           _, _, _))
      .WillOnce(MoveArg<3>(&mes_callback));

  base::HistogramTester histogram_tester;
  PageContextWithSelection context;
  SuggestionsFuture future;
  service().RequestSuggestions(context, /*active_endpoint_id=*/std::nullopt,
                               future.GetCallback());
  ASSERT_TRUE(base::test::RunUntil([&] { return !mes_callback.is_null(); }));

  eligibility_helper().SetStatus(
      optimization_guide::PageContextEligibilityStatus::kNotEligible);

  optimization_guide::proto::SmartSelectionSuggestionsResponse response;
  optimization_guide::proto::SmartSelectionSuggestion* const suggestion =
      response.add_suggestions();
  suggestion->set_tool(
      optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME);
  suggestion->set_label("Stale Action");
  std::move(mes_callback)
      .Run(optimization_guide::OptimizationGuideModelExecutionResult(
               base::ok(optimization_guide::AnyWrapProto(response)),
               /*execution_info=*/nullptr),
           /*log_entry=*/nullptr);

  EXPECT_THAT(std::get<0>(future.Take()), IsEmpty());
  histogram_tester.ExpectTotalCount(
      "SmartSelection.Suggestions.Latency.EndToEnd", 0);

  service().UnregisterTool(&gemini_tool);
}

}  // namespace
}  // namespace selection
