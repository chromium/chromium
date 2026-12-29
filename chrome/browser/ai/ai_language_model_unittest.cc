// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ai/ai_language_model.h"

#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/metrics/field_trial_params.h"
#include "base/notreached.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/task/current_thread.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "chrome/browser/ai/ai_test_utils.h"
#include "chrome/browser/ai/features.h"
#include "components/on_device_ai/ai_utils.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/test/fake_manifest_broker.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/test/scenario_builder.h"
#include "components/optimization_guide/core/model_execution/multimodal_message.h"
#include "components/optimization_guide/core/model_execution/on_device_capability.h"
#include "components/optimization_guide/core/model_execution/on_device_telemetry_logger.h"
#include "components/optimization_guide/core/model_execution/performance_class.h"
#include "components/optimization_guide/core/model_execution/session_impl.h"
#include "components/optimization_guide/core/model_execution/test/feature_config_builder.h"
#include "components/optimization_guide/core/model_execution/test/mock_download_progress_observer.h"
#include "components/optimization_guide/core/model_execution/test/mock_on_device_capability.h"
#include "components/optimization_guide/core/optimization_guide_proto_util.h"
#include "components/optimization_guide/proto/common_types.pb.h"
#include "components/optimization_guide/proto/descriptors.pb.h"
#include "components/optimization_guide/proto/feature_configs.pb.h"
#include "components/optimization_guide/proto/features/prompt_api.pb.h"
#include "components/optimization_guide/proto/on_device_model_execution_config.pb.h"
#include "components/optimization_guide/proto/string_value.pb.h"
#include "components/optimization_guide/public/mojom/model_broker.mojom-shared.h"
#include "components/update_client/update_client.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom.h"
#include "services/on_device_model/public/cpp/capabilities.h"
#include "services/on_device_model/public/cpp/features.h"
#include "services/on_device_model/public/cpp/tool_validation.h"
#include "services/on_device_model/public/mojom/on_device_model.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/mojom/ai/ai_common.mojom.h"
#include "third_party/blink/public/mojom/ai/ai_language_model.mojom.h"
#include "third_party/blink/public/mojom/ai/ai_manager.mojom-shared.h"
#include "third_party/blink/public/mojom/ai/model_streaming_responder.mojom-shared.h"

namespace {

namespace proto = ::optimization_guide::proto;

using ::base::test::TestFuture;
using ::on_device_model::mojom::PerformanceClass;
using ::optimization_guide::FieldSubstitution;
using ::optimization_guide::StringValueField;
using ::testing::_;
using ::testing::ElementsAre;
using ::testing::ElementsAreArray;
using ::testing::Return;
using Role = ::blink::mojom::AILanguageModelPromptRole;
using ThinkingEffort = ::blink::mojom::AILanguageModelThinkingEffort;

constexpr uint32_t kTestMaxContextToken = 10u;
constexpr uint32_t kTestDefaultTopK = 1u;
constexpr float kTestDefaultTemperature = 0.0f;
constexpr uint32_t kTestMaxTopK = 200u;
constexpr float kTestMaxTemperature = 1.5;
constexpr uint32_t kTestMaxTokens = 100u;
constexpr uint32_t kTestConfiguredMaxOutputTokens = 10u;
static_assert(kTestDefaultTopK <= kTestMaxTopK);
static_assert(kTestDefaultTemperature <= kTestMaxTemperature);

MATCHER_P2(IsPromptWithParams, expected_top_k, expected_temp, "") {
  int top_k;
  double temp;
  static const base::NoDestructor<re2::RE2> re("TopK: (\\d+), Temp: ([\\d.]+)");
  if (re2::RE2::FullMatch(arg, *re, &top_k, &temp)) {
    return top_k == expected_top_k && std::abs(temp - expected_temp) < 0.001;
  }
  return false;
}

struct Result {
  mojo::PendingRemote<blink::mojom::AILanguageModel> language_model;
  blink::mojom::AILanguageModelInstanceInfoPtr info;
};

struct Error {
  blink::mojom::AIManagerCreateClientError error;
  blink::mojom::QuotaErrorInfoPtr quota_error_info;
};

class TestCreateLanguageModelClient
    : public blink::mojom::AIManagerCreateLanguageModelClient {
 public:
  TestCreateLanguageModelClient() = default;
  ~TestCreateLanguageModelClient() override = default;
  TestCreateLanguageModelClient(const TestCreateLanguageModelClient&) = delete;
  TestCreateLanguageModelClient& operator=(
      const TestCreateLanguageModelClient&) = delete;

  mojo::PendingRemote<blink::mojom::AIManagerCreateLanguageModelClient>
  BindNewPipeAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  void OnResult(
      mojo::PendingRemote<blink::mojom::AILanguageModel> language_model,
      blink::mojom::AILanguageModelInstanceInfoPtr info) override {
    result_.SetValue(Result{std::move(language_model), std::move(info)});
  }

  void OnError(blink::mojom::AIManagerCreateClientError error,
               blink::mojom::QuotaErrorInfoPtr quota_error_info) override {
    result_.SetValue(
        base::unexpected(Error{error, std::move(quota_error_info)}));
  }

  TestFuture<base::expected<Result, Error>>& result() { return result_; }

 private:
  TestFuture<base::expected<Result, Error>> result_;
  mojo::Receiver<blink::mojom::AIManagerCreateLanguageModelClient> receiver_{
      this};
};

SkBitmap CreateTestBitmap(int width, int height) {
  SkBitmap bitmap;
  bitmap.allocN32Pixels(width, height);
  bitmap.eraseColor(SK_ColorRED);
  return bitmap;
}

on_device_model::mojom::AudioDataPtr CreateTestAudio() {
  return on_device_model::mojom::AudioData::New();
}

// Convert a single AILanguageModelPromptContentPtr to a vector.
std::vector<blink::mojom::AILanguageModelPromptContentPtr> ToVector(
    blink::mojom::AILanguageModelPromptContentPtr content) {
  std::vector<blink::mojom::AILanguageModelPromptContentPtr> vector;
  vector.push_back(std::move(content));
  return vector;
}

// Convert a list of strings to a AILanguageModelPromptContentPtr vector.
std::vector<blink::mojom::AILanguageModelPromptContentPtr> ToContentVector(
    std::initializer_list<std::string> texts) {
  std::vector<blink::mojom::AILanguageModelPromptContentPtr> vector;
  for (const std::string& text : texts) {
    vector.push_back(blink::mojom::AILanguageModelPromptContent::NewText(text));
  }
  return vector;
}

// Build a mojo prompt struct with the specified `role` and `text`
blink::mojom::AILanguageModelPromptPtr MakePrompt(Role role,
                                                  const std::string& text,
                                                  bool is_prefix = false) {
  return blink::mojom::AILanguageModelPrompt::New(role, ToContentVector({text}),
                                                  is_prefix);
}

std::vector<blink::mojom::AILanguageModelPromptPtr> MakeToolCallInput(
    base::DictValue tool_call) {
  std::vector<blink::mojom::AILanguageModelPromptPtr> prompts;
  prompts.push_back(blink::mojom::AILanguageModelPrompt::New(
      Role::kAssistant,
      ToVector(blink::mojom::AILanguageModelPromptContent::NewToolCall(
          std::move(tool_call))),
      /*is_prefix=*/false));
  return prompts;
}

std::vector<blink::mojom::AILanguageModelPromptPtr> MakeToolCallInput(
    const std::string& call_id,
    const std::string& name,
    base::DictValue arguments) {
  base::DictValue tool_call;
  tool_call.Set("callId", call_id);
  tool_call.Set("name", name);
  tool_call.Set("arguments", std::move(arguments));
  return MakeToolCallInput(std::move(tool_call));
}

// Build a vector with a single prompt that has multiple user text contents.
std::vector<blink::mojom::AILanguageModelPromptPtr> MakeInput(
    std::initializer_list<std::string> texts) {
  std::vector<blink::mojom::AILanguageModelPromptPtr> prompts;
  prompts.push_back(blink::mojom::AILanguageModelPrompt::New(
      Role::kUser, ToContentVector(std::move(texts)), /*is_prefix=*/false));
  return prompts;
}

// Build a vector with a single prompt that has a single user text content.
std::vector<blink::mojom::AILanguageModelPromptPtr> MakeInput(
    const std::string& text) {
  return MakeInput({text});
}

// Construct a ContextItem with system prompt text.
AILanguageModel::Context::ContextItem SimpleContextItem(std::string text,
                                                        uint32_t size) {
  auto item = AILanguageModel::Context::ContextItem();
  item.tokens = size;
  item.input = on_device_model::mojom::Input::New();
  item.input->pieces.push_back(
      on_device_model::mojom::InputPiece::NewToken(ml::Token::kSystem));
  item.input->pieces.push_back(
      on_device_model::mojom::InputPiece::NewText(std::move(text)));
  return item;
}

// Convert a ml::Token to a string for expectation matching.
const char* FormatToken(ml::Token token) {
  switch (token) {
    case ml::Token::kSystem:
      return "S: ";
    case ml::Token::kUser:
      return "U: ";
    case ml::Token::kModel:
      return "M: ";
    default:
      NOTREACHED();
  }
}

// Convert an Input to a string for expectation matching.
std::string FormatInput(const on_device_model::mojom::Input& input) {
  using Tag = on_device_model::mojom::InputPiece::Tag;
  std::string str;
  for (const auto& piece : input.pieces) {
    switch (piece->which()) {
      case Tag::kToken:
        str += FormatToken(piece->get_token());
        break;
      case Tag::kText:
        str += piece->get_text();
        break;
      case Tag::kBitmap:
        str += "<image>";
        break;
      case Tag::kAudio:
        str += "<audio>";
        break;
      case Tag::kToolDeclaration:
      case Tag::kToolCall:
      case Tag::kToolResponse:
      case Tag::kUnknownType:
        // Not exercised by tests that format input for expectation matching.
        break;
    }
  }
  return str;
}

// Convert a Context to string for expectation matching.
std::string GetContextString(AILanguageModel::Context& ctx) {
  return FormatInput(*ctx.GetNonInitialPrompts());
}

class AILanguageModelTest : public AITestUtils::AITestBase {
 public:
  AILanguageModelTest() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{blink::features::kAIPromptAPI, {}},
         {blink::features::kAIPromptAPIMultimodalInput, {}},
         {features::kAILanguageModelOverrideConfiguration,
          {{"ai_language_model_output_buffer", "100"}}},
         {optimization_guide::features::kAIModelUnloadableProgress,
          {{"ai_model_unloadable_progress_percent", "0"}}}},
        {});
  }

 protected:
  proto::SolutionConfig CreateSolution() override {
    proto::OnDeviceModelExecutionFeatureConfig config;
    proto::SamplingParams default_sampling_params;
    default_sampling_params.set_top_k(kTestDefaultTopK);
    default_sampling_params.set_temperature(kTestDefaultTemperature);
    *config.mutable_sampling_params() = default_sampling_params;

    config.mutable_input_config()->set_max_context_tokens(kTestMaxTokens);

    proto::PromptApiMetadata metadata;
    proto::SamplingParams max_sampling_params;
    max_sampling_params.set_top_k(kTestMaxTopK);
    max_sampling_params.set_temperature(kTestMaxTemperature);
    *metadata.mutable_max_sampling_params() = max_sampling_params;
    *config.mutable_feature_metadata() =
        optimization_guide::AnyWrapProto(metadata);

    config.set_feature(
        proto::ModelExecutionFeature::MODEL_EXECUTION_FEATURE_PROMPT_API);

    proto::SolutionConfig solution_config;
    *solution_config.mutable_feature() = config;
    return solution_config;
  }

  mojo::Remote<blink::mojom::AILanguageModel> CreateSession(
      blink::mojom::AILanguageModelCreateOptionsPtr options =
          blink::mojom::AILanguageModelCreateOptions::New(),
      mojo::PendingRemote<on_device_model::mojom::DownloadObserver> monitor =
          mojo::NullRemote()) {
    TestCreateLanguageModelClient language_model_client;
    GetAIManagerRemote()->CreateLanguageModel(
        language_model_client.BindNewPipeAndPassRemote(), std::move(options),
        /*monitor=*/std::move(monitor));

    auto result = language_model_client.result().Take();
    EXPECT_OK(result);
    return mojo::Remote<blink::mojom::AILanguageModel>(
        std::move(result.value().language_model));
  }

  std::vector<std::string> Prompt(
      blink::mojom::AILanguageModel& model,
      std::vector<blink::mojom::AILanguageModelPromptPtr> input,
      on_device_model::mojom::ResponseConstraintPtr constraint = nullptr) {
    AITestUtils::TestStreamingResponder responder;
    model.Prompt(std::move(input), std::move(constraint),
                 /*thinking_effort=*/std::nullopt, responder.BindRemote());
    EXPECT_TRUE(responder.WaitForCompletion());
    return responder.responses();
  }

  void Append(blink::mojom::AILanguageModel& model,
              std::vector<blink::mojom::AILanguageModelPromptPtr> input) {
    AITestUtils::TestStreamingResponder responder;
    model.Append(std::move(input), responder.BindRemote());
    EXPECT_TRUE(responder.WaitForCompletion());
  }

  mojo::Remote<blink::mojom::AILanguageModel> Fork(
      blink::mojom::AILanguageModel& model) {
    TestCreateLanguageModelClient language_model_client;
    model.Fork(language_model_client.BindNewPipeAndPassRemote());

    auto result = language_model_client.result().Take();
    EXPECT_OK(result);
    return mojo::Remote<blink::mojom::AILanguageModel>(
        std::move(result.value().language_model));
  }

  void EnsureModelIsReady() {
    blink::mojom::AILanguageModelCreateOptionsPtr options =
        blink::mojom::AILanguageModelCreateOptions::New();

    TestCreateLanguageModelClient language_model_client;
    GetAIManagerRemote()->CreateLanguageModel(
        language_model_client.BindNewPipeAndPassRemote(), std::move(options),
        /*monitor=*/mojo::NullRemote());

    auto result = language_model_client.result().Take();
    EXPECT_OK(result);
  }

  static std::vector<std::string> MakeRepeatingLoopChunks() {
    // "#PetHacks " has a 10-byte period; with default min_repeat_bytes=20 and
    // min_consecutive_repeats=5, its 20-byte double period
    // ("#PetHacks #PetHacks ") repeats 5 times on chunk 10.
    return std::vector<std::string>(12, "#PetHacks ");
  }

  void ExpectPromptHaltedForRepetition(
      blink::mojom::AILanguageModel& session,
      const std::vector<std::string>& chunks,
      size_t expected_streamed_chunks,
      std::vector<std::string>* out_thoughts = nullptr) {
    fake_broker_->settings().set_execute_result(chunks);
    AITestUtils::TestStreamingResponder responder;
    session.Prompt(MakeInput("p"), /*constraint=*/nullptr,
                   /*thinking_effort=*/std::nullopt, responder.BindRemote());
    EXPECT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(
        responder.error_status(),
        blink::mojom::ModelStreamingResponseStatus::kErrorResponseLowQuality);
    EXPECT_EQ(responder.responses().size(), expected_streamed_chunks);
    if (out_thoughts) {
      *out_thoughts = responder.thoughts();
    }
  }

  void ExpectCreateOptionsUnavailable(
      blink::mojom::AILanguageModelCreateOptionsPtr options) {
    TestFuture<blink::mojom::ModelAvailabilityCheckResult> availability;
    GetAIManagerInterface()->CanCreateLanguageModel(options.Clone(),
                                                    availability.GetCallback());
    EXPECT_EQ(availability.Get(), blink::mojom::ModelAvailabilityCheckResult::
                                      kUnavailableModelAdaptationNotAvailable);

    TestCreateLanguageModelClient client;
    GetAIManagerRemote()->CreateLanguageModel(client.BindNewPipeAndPassRemote(),
                                              std::move(options),
                                              /*monitor=*/mojo::NullRemote());
    auto result = client.result().Take();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().error,
              blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
  }

  void ExpectThinkingToggleBadMessage(blink::mojom::AILanguageModel& session,
                                      ThinkingEffort thinking_effort) {
    AITestUtils::TestStreamingResponder responder;
    mojo::test::BadMessageObserver observer;
    session.Prompt(MakeInput("foo"), /*constraint=*/nullptr, thinking_effort,
                   responder.BindRemote());
    EXPECT_EQ(observer.WaitForBadMessage(),
              "Cannot toggle thinking mode mid-session.");
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Tests the `AIContextBoundObjectSet`'s behavior of managing the lifetime of
// `AILanguageModel`s.
TEST_F(AILanguageModelTest, AIContextBoundObjectSet) {
  mojo::Remote<blink::mojom::AIManager> mock_remote = GetAIManagerRemote();
  // Initially the `AIContextBoundObjectSet` is empty.
  ASSERT_EQ(0u, GetAIManagerContextBoundObjectSetSize());

  // After creating one `AILanguageModel`, the `AIContextBoundObjectSet`
  // contains 1 element.
  auto mock_session = CreateSession();
  ASSERT_EQ(1u, GetAIManagerContextBoundObjectSetSize());

  // After resetting the session, the size of `AIContextBoundObjectSet` becomes
  // empty again.
  mock_session.reset();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return GetAIManagerContextBoundObjectSetSize() == 0u; }));
}

TEST_F(AILanguageModelTest, Prompt) {
  auto session = CreateSession();
  EXPECT_THAT(Prompt(*session, MakeInput("foo")), ElementsAreArray({"UfooEM"}));
}

TEST_F(AILanguageModelTest, PromptTelemetry) {
  SetSolutionConfig([&]() {
    auto solution_config = CreateSolution();
    solution_config.mutable_model_versions()
        ->mutable_on_device_model_service_version()
        ->mutable_on_device_base_model_metadata()
        ->set_base_model_name("gemma4_component");
    return solution_config;
  }());

  base::HistogramTester histogram_tester;
  EXPECT_CALL(*mock_optimization_guide_keyed_service_,
              GetOnDeviceModelEligibility(
                  optimization_guide::mojom::OnDeviceFeature::kPromptApi))
      .WillOnce(testing::Return(
          optimization_guide::OnDeviceModelEligibilityReason::kSuccess));
  auto session = CreateSession();
  Prompt(*session, MakeInput("foo"));

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution."
      "OnDeviceModelEligibilityReason.PromptApi",
      optimization_guide::OnDeviceModelEligibilityReason::kSuccess, 1);

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceModelCompleted",
      optimization_guide::OnDeviceBaseModel::kGemma4, 1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceModelCompleted.PromptApi",
      optimization_guide::OnDeviceBaseModel::kGemma4, 1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceExecuteModelResult.PromptApi",
      optimization_guide::OnDeviceRequestTelemetryLogger::Result::kUsedOnDevice,
      1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceExecuteModelResult.PromptApi."
      "Gemma4",
      optimization_guide::OnDeviceRequestTelemetryLogger::Result::kUsedOnDevice,
      1);

  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.ModelExecution."
      "OnDeviceFirstResponseTime.PromptApi",
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.ModelExecution."
      "OnDeviceResponseCompleteTime.PromptApi",
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.ModelExecution."
      "OnDeviceResponseCompleteTokens.PromptApi",
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.ModelExecution."
      "OnDeviceResponseTokensTimeToNextToken.PromptApi",
      1);
}

TEST_F(AILanguageModelTest, PromptErrorTelemetry) {
  SetSolutionConfig([&]() {
    auto solution_config = CreateSolution();
    solution_config.mutable_model_versions()
        ->mutable_on_device_model_service_version()
        ->mutable_on_device_base_model_metadata()
        ->set_base_model_name("gemma4_component");
    return solution_config;
  }());

  auto session = CreateSession();
  base::HistogramTester histogram_tester;

  // InputTooLarge -> kFailedConstructingMessage
  {
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(MakeInput(std::string(kTestMaxTokens + 1, 'a')), nullptr,
                    std::nullopt, responder.BindRemote());
    EXPECT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::kErrorInputTooLarge);
  }
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceExecuteModelResult.PromptApi",
      optimization_guide::OnDeviceRequestTelemetryLogger::Result::
          kFailedConstructingMessage,
      1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceExecuteModelResult.PromptApi."
      "Gemma4",
      optimization_guide::OnDeviceRequestTelemetryLogger::Result::
          kFailedConstructingMessage,
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.ModelExecution.OnDeviceModelCompleted", 0);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.ModelExecution.OnDeviceModelCompleted.PromptApi", 0);

  // ResponseExceedsMaxTokens -> kUsedOnDevice
  {
    fake_broker_->settings().set_execute_result(
        {std::string(2 * optimization_guide::kOnDeviceModelMaxTokens, 'a')});
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(MakeInput("foo"), nullptr, std::nullopt,
                    responder.BindRemote());
    EXPECT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::
                  kErrorResponseExceedsMaxTokens);
    fake_broker_->settings().set_execute_result({});
  }
  histogram_tester.ExpectBucketCount(
      "OptimizationGuide.ModelExecution.OnDeviceExecuteModelResult.PromptApi."
      "Gemma4",
      optimization_guide::OnDeviceRequestTelemetryLogger::Result::kUsedOnDevice,
      1);

  // DisconnectErrorUnknown -> kDisconnectAndCancel
  {
    fake_broker_->settings().set_execute_error(
        on_device_model::mojom::GenerateError::kUnknown);
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(MakeInput("foo"), nullptr, std::nullopt,
                    responder.BindRemote());
    EXPECT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::kErrorUnknown);
  }
  histogram_tester.ExpectBucketCount(
      "OptimizationGuide.ModelExecution.OnDeviceExecuteModelResult.PromptApi."
      "Gemma4",
      optimization_guide::OnDeviceRequestTelemetryLogger::Result::
          kDisconnectAndCancel,
      1);

  // Responder disconnect while waiting -> kCancelled
  fake_broker_->settings().execute_error.reset();
  fake_broker_->settings().set_execute_delay(base::Minutes(1));
  {
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(MakeInput("foo"), nullptr, std::nullopt,
                    responder.BindRemote());
    session.FlushForTesting();
  }
  EXPECT_TRUE(base::test::RunUntil([&] {
    return histogram_tester.GetBucketCount(
               "OptimizationGuide.ModelExecution.OnDeviceExecuteModelResult."
               "PromptApi.Gemma4",
               optimization_guide::OnDeviceRequestTelemetryLogger::Result::
                   kCancelled) == 1;
  }));

  // Session destroyed while waiting -> kDestroyedWhileWaitingForResponse
  {
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(MakeInput("foo"), nullptr, std::nullopt,
                    responder.BindRemote());
    session->Destroy();
    EXPECT_FALSE(responder.WaitForCompletion());
  }
  histogram_tester.ExpectBucketCount(
      "OptimizationGuide.ModelExecution.OnDeviceExecuteModelResult.PromptApi."
      "Gemma4",
      optimization_guide::OnDeviceRequestTelemetryLogger::Result::
          kDestroyedWhileWaitingForResponse,
      1);
}

TEST_F(AILanguageModelTest, MultiplePrompts) {
  auto session = CreateSession();
  EXPECT_THAT(Prompt(*session, MakeInput("foo")), ElementsAreArray({"UfooEM"}));
  EXPECT_THAT(Prompt(*session, MakeInput("bar")),
              ElementsAreArray({"UfooEM", "UbarEM"}));
  EXPECT_THAT(Prompt(*session, MakeInput("baz")),
              ElementsAreArray({"UfooEM", "UbarEM", "UbazEM"}));
}

TEST_F(AILanguageModelTest, PromptMultipleContents) {
  auto session = CreateSession();
  EXPECT_THAT(Prompt(*session, MakeInput({"foo", "bar"})),
              ElementsAreArray({"UfoobarEM"}));
}

TEST_F(AILanguageModelTest, Append) {
  auto session = CreateSession();
  Append(*session, MakeInput("foo"));
  EXPECT_THAT(Prompt(*session, MakeInput("bar")),
              ElementsAre("UfooE", "UbarEM"));
}

TEST_F(AILanguageModelTest, AppendMultipleContents) {
  auto session = CreateSession();
  Append(*session, MakeInput({"foo", "bar"}));
  EXPECT_THAT(Prompt(*session, MakeInput("baz")),
              ElementsAre("UfoobarE", "UbazEM"));
}

TEST_F(AILanguageModelTest, AppendTelemetry) {
  base::HistogramTester histogram_tester;
  auto session = CreateSession();
  Append(*session, MakeInput("foo"));

  session.reset();

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceAddContextResult.PromptApi",
      optimization_guide::SessionImpl::AddContextResult::kUsingOnDevice, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.ModelExecution."
      "OnDeviceDestroyedWhileWaitingForResponseTime.PromptApi",
      0);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.ModelExecution.OnDeviceModelCompleted", 0);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.ModelExecution.OnDeviceModelCompleted.PromptApi", 0);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.ModelExecution.OnDeviceExecuteModelResult.PromptApi",
      0);
}

TEST_F(AILanguageModelTest, AppendErrorTelemetry) {
  auto session = CreateSession();
  base::HistogramTester histogram_tester;

  // Input is too large.
  {
    AITestUtils::TestStreamingResponder responder;
    session->Append(MakeInput(std::string(kTestMaxTokens + 1, 'a')),
                    responder.BindRemote());
    EXPECT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::kErrorInputTooLarge);
  }
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceAddContextResult.PromptApi",
      optimization_guide::SessionImpl::AddContextResult::
          kFailedConstructingInput,
      1);

  // Responder disconnect while waiting.
  fake_broker_->settings().set_append_delay(base::Minutes(1));
  {
    AITestUtils::TestStreamingResponder responder;
    session->Append(MakeInput("foo"), responder.BindRemote());
    task_environment()->FastForwardBy(base::Seconds(1));
  }
  task_environment()->FastForwardBy(base::Seconds(1));
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.ModelExecution."
      "OnDeviceDestroyedWhileWaitingForResponseTime.PromptApi",
      0);

  // Session destroyed while waiting.
  {
    AITestUtils::TestStreamingResponder responder;
    session->Append(MakeInput("foo"), responder.BindRemote());
    task_environment()->FastForwardBy(base::Seconds(1));
    session->Destroy();
    EXPECT_FALSE(responder.WaitForCompletion());
  }
  histogram_tester.ExpectBucketCount(
      "OptimizationGuide.ModelExecution.OnDeviceAddContextResult.PromptApi",
      optimization_guide::SessionImpl::AddContextResult::kUsingOnDevice, 2);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.ModelExecution."
      "OnDeviceDestroyedWhileWaitingForResponseTime.PromptApi",
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.ModelExecution.OnDeviceModelCompleted", 0);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.ModelExecution.OnDeviceModelCompleted.PromptApi", 0);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.ModelExecution.OnDeviceExecuteModelResult.PromptApi",
      0);
}

TEST_F(AILanguageModelTest, PromptTokenCounts) {
  fake_broker_->settings().set_execute_result({"hi"});
  auto session = CreateSession();

  std::string expected_tokens = "UfooEMhiE";
  {
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(MakeInput("foo"), nullptr, std::nullopt,
                    responder.BindRemote());
    EXPECT_TRUE(responder.WaitForCompletion());
    EXPECT_EQ(responder.current_tokens(), expected_tokens.size());
  }
  expected_tokens += "UbarEMhiE";
  {
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(MakeInput("bar"), nullptr, std::nullopt,
                    responder.BindRemote());
    EXPECT_TRUE(responder.WaitForCompletion());
    EXPECT_EQ(responder.current_tokens(), expected_tokens.size());
  }
  auto fork = Fork(*session);
  expected_tokens += "UbazEMhiE";
  {
    AITestUtils::TestStreamingResponder responder;
    fork->Prompt(MakeInput("baz"), nullptr, std::nullopt,
                 responder.BindRemote());
    EXPECT_TRUE(responder.WaitForCompletion());
    EXPECT_EQ(responder.current_tokens(), expected_tokens.size());
  }
}

TEST_F(AILanguageModelTest, AppendTokenCounts) {
  auto session = CreateSession();

  std::string expected_tokens = "UfooE";
  {
    AITestUtils::TestStreamingResponder responder;
    session->Append(MakeInput("foo"), responder.BindRemote());
    EXPECT_TRUE(responder.WaitForCompletion());
    EXPECT_EQ(responder.current_tokens(), expected_tokens.size());
  }
  expected_tokens += "UbarE";
  {
    AITestUtils::TestStreamingResponder responder;
    session->Append(MakeInput("bar"), responder.BindRemote());
    EXPECT_TRUE(responder.WaitForCompletion());
    EXPECT_EQ(responder.current_tokens(), expected_tokens.size());
  }
  auto fork = Fork(*session);
  expected_tokens += "UbazE";
  {
    AITestUtils::TestStreamingResponder responder;
    fork->Append(MakeInput("baz"), responder.BindRemote());
    EXPECT_TRUE(responder.WaitForCompletion());
    EXPECT_EQ(responder.current_tokens(), expected_tokens.size());
  }
}

TEST_F(AILanguageModelTest, Roles) {
  auto session = CreateSession();
  std::vector<blink::mojom::AILanguageModelPromptPtr> prompts;
  prompts.push_back(MakePrompt(Role::kUser, "user"));
  prompts.push_back(MakePrompt(Role::kSystem, "system"));
  prompts.push_back(MakePrompt(Role::kAssistant, "model"));
  EXPECT_THAT(Prompt(*session, std::move(prompts)),
              ElementsAreArray({"UuserESsystemEMmodelEM"}));
}

TEST_F(AILanguageModelTest, Fork) {
  auto session = CreateSession();
  auto fork1 = Fork(*session);

  EXPECT_THAT(Prompt(*session, MakeInput("foo")), ElementsAreArray({"UfooEM"}));
  auto fork2 = Fork(*session);

  EXPECT_THAT(Prompt(*session, MakeInput("bar")),
              ElementsAreArray({"UfooEM", "UbarEM"}));
  auto fork3 = Fork(*session);

  EXPECT_THAT(Prompt(*fork1, MakeInput("fork")), ElementsAreArray({"UforkEM"}));
  EXPECT_THAT(Prompt(*fork2, MakeInput("fork")),
              ElementsAreArray({"UfooEM", "UforkEM"}));
  auto fork4 = Fork(*fork2);
  EXPECT_THAT(Prompt(*fork3, MakeInput("fork")),
              ElementsAreArray({"UfooEM", "UbarEM", "UforkEM"}));
  EXPECT_THAT(Prompt(*session, MakeInput("baz")),
              ElementsAreArray({"UfooEM", "UbarEM", "UbazEM"}));

  EXPECT_THAT(Prompt(*fork4, MakeInput("more")),
              ElementsAreArray({"UfooEM", "UforkEM", "UmoreEM"}));
}

TEST_F(AILanguageModelTest, SamplingParams) {
  auto sampling_params = blink::mojom::AILanguageModelSamplingParams::New();
  sampling_params->top_k = 2;
  sampling_params->temperature = 1.0;

  auto options = blink::mojom::AILanguageModelCreateOptions::New();
  options->sampling_params = std::move(sampling_params);
  auto session = CreateSession(std::move(options));
  auto fork = Fork(*session);

  EXPECT_THAT(Prompt(*session, MakeInput("foo")),
              ElementsAre("UfooEM", "TopK: 2, Temp: 1"));
  EXPECT_THAT(Prompt(*fork, MakeInput("bar")),
              ElementsAre("UbarEM", "TopK: 2, Temp: 1"));
}

TEST_F(AILanguageModelTest, SamplingModeMappings) {
  auto test_sampling_mode =
      [this](blink::mojom::AILanguageModelSamplingMode sampling_mode,
             testing::Matcher<std::vector<std::string>> matcher) {
        auto options = blink::mojom::AILanguageModelCreateOptions::New();
        options->sampling_mode = sampling_mode;
        auto session = CreateSession(std::move(options));
        EXPECT_THAT(Prompt(*session, MakeInput("foo")), matcher);
      };

  // Test most-predictable (uses default values). Default values are omitted
  // from the output by the fake API in
  // services/on_device_model/fake/fake_chrome_ml_api.cc
  test_sampling_mode(
      blink::mojom::AILanguageModelSamplingMode::kMostPredictable,
      ElementsAre("UfooEM"));

  // Test predictable
  test_sampling_mode(blink::mojom::AILanguageModelSamplingMode::kPredictable,
                     ElementsAre("UfooEM", IsPromptWithParams(32, 0.3)));

  // Test slightly-predictable
  test_sampling_mode(
      blink::mojom::AILanguageModelSamplingMode::kSlightlyPredictable,
      ElementsAre("UfooEM", IsPromptWithParams(64, 0.7)));

  // Test balanced
  test_sampling_mode(blink::mojom::AILanguageModelSamplingMode::kBalanced,
                     ElementsAre("UfooEM", IsPromptWithParams(64, 1.0)));

  // Test slightly-creative
  test_sampling_mode(
      blink::mojom::AILanguageModelSamplingMode::kSlightlyCreative,
      ElementsAre("UfooEM", IsPromptWithParams(72, 1.1)));

  // Test creative
  test_sampling_mode(blink::mojom::AILanguageModelSamplingMode::kCreative,
                     ElementsAre("UfooEM", IsPromptWithParams(80, 1.15f)));

  // Test most-creative
  test_sampling_mode(blink::mojom::AILanguageModelSamplingMode::kMostCreative,
                     ElementsAre("UfooEM", IsPromptWithParams(100, 1.2)));

  // Test custom presets configured in metadata.
  SetSolutionConfig([&]() {
    auto solution_config = CreateSolution();
    optimization_guide::proto::PromptApiMetadata metadata;

    // Fully overridden preset: predictable
    auto* preset_predictable = metadata.add_sampling_presets();
    preset_predictable->set_name("predictable");
    preset_predictable->set_top_k(20);
    preset_predictable->set_temperature(0.1f);

    // Partial preset override: slightly-creative (overrides temperature only,
    // top_k falls back to mode-specific default 72).
    auto* preset_partial = metadata.add_sampling_presets();
    preset_partial->set_name("slightly-creative");
    preset_partial->set_temperature(0.5f);

    *solution_config.mutable_feature()->mutable_feature_metadata() =
        optimization_guide::AnyWrapProto(metadata);
    return solution_config;
  }());

  // Test predictable (custom preset overrides both top_k and temperature)
  test_sampling_mode(blink::mojom::AILanguageModelSamplingMode::kPredictable,
                     ElementsAre("UfooEM", IsPromptWithParams(20, 0.1f)));

  // Test slightly-creative (partial preset: custom temperature, default top_k
  // fallback of 72)
  test_sampling_mode(
      blink::mojom::AILanguageModelSamplingMode::kSlightlyCreative,
      ElementsAre("UfooEM", IsPromptWithParams(72, 0.5f)));

  // Test balanced (unconfigured preset falls back to default C++ values)
  test_sampling_mode(blink::mojom::AILanguageModelSamplingMode::kBalanced,
                     ElementsAre("UfooEM", IsPromptWithParams(64, 1.0f)));
}

TEST_F(AILanguageModelTest, SamplingModeDefault) {
  // Fallback to default values. Default values are omitted
  // from the output by the fake API in
  // services/on_device_model/fake/fake_chrome_ml_api.cc
  auto session = CreateSession();
  EXPECT_THAT(Prompt(*session, MakeInput("foo")), ElementsAre("UfooEM"));
}

TEST_F(AILanguageModelTest, SpeculativeDecodingSamplingDefault) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      on_device_model::features::kOnDeviceModelSpeculativeDecoding);

  auto session = CreateSession();
  EXPECT_THAT(Prompt(*session, MakeInput("foo")), ElementsAre("UfooEM"));
}

TEST_F(AILanguageModelTest, SpeculativeDecodingSamplingParams) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      on_device_model::features::kOnDeviceModelSpeculativeDecoding);

  // Greedy sampling (top_k = 1, temperature = 0.0) should succeed.
  {
    auto sampling_params = blink::mojom::AILanguageModelSamplingParams::New();
    sampling_params->top_k = 1;
    sampling_params->temperature = 0.0f;

    auto options = blink::mojom::AILanguageModelCreateOptions::New();
    options->sampling_params = std::move(sampling_params);
    auto session = CreateSession(std::move(options));
    EXPECT_THAT(Prompt(*session, MakeInput("foo")), ElementsAre("UfooEM"));
  }

  // Greedy sampling (top_k = 1, temperature = 0.5) should succeed.
  {
    auto sampling_params = blink::mojom::AILanguageModelSamplingParams::New();
    sampling_params->top_k = 1;
    sampling_params->temperature = 0.5f;

    auto options = blink::mojom::AILanguageModelCreateOptions::New();
    options->sampling_params = std::move(sampling_params);
    auto session = CreateSession(std::move(options));
    EXPECT_THAT(Prompt(*session, MakeInput("foo")),
                ElementsAre("UfooEM", "TopK: 1, Temp: 0.5"));
  }

  // Greedy sampling (top_k = 2, temperature = 0.0) should succeed.
  {
    auto sampling_params = blink::mojom::AILanguageModelSamplingParams::New();
    sampling_params->top_k = 2;
    sampling_params->temperature = 0.0f;

    auto options = blink::mojom::AILanguageModelCreateOptions::New();
    options->sampling_params = std::move(sampling_params);
    auto session = CreateSession(std::move(options));
    EXPECT_THAT(Prompt(*session, MakeInput("foo")),
                ElementsAre("UfooEM", "TopK: 2, Temp: 0"));
  }

  // Non-greedy sampling (top_k = 2, temperature = 0.5) should succeed with
  // standard decode.
  {
    auto sampling_params = blink::mojom::AILanguageModelSamplingParams::New();
    sampling_params->top_k = 2;
    sampling_params->temperature = 0.5f;

    auto options = blink::mojom::AILanguageModelCreateOptions::New();
    options->sampling_params = std::move(sampling_params);
    auto session = CreateSession(std::move(options));
    EXPECT_THAT(Prompt(*session, MakeInput("foo")),
                ElementsAre("UfooEM", "TopK: 2, Temp: 0.5"));
  }
}

TEST_F(AILanguageModelTest, SpeculativeDecodingSamplingMode) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      on_device_model::features::kOnDeviceModelSpeculativeDecoding);

  // kMostPredictable mode should succeed.
  {
    auto options = blink::mojom::AILanguageModelCreateOptions::New();
    options->sampling_mode =
        blink::mojom::AILanguageModelSamplingMode::kMostPredictable;
    auto session = CreateSession(std::move(options));
    EXPECT_THAT(Prompt(*session, MakeInput("foo")), ElementsAre("UfooEM"));
  }

  // Other modes (e.g. kBalanced) should succeed with standard decode.
  {
    auto options = blink::mojom::AILanguageModelCreateOptions::New();
    options->sampling_mode =
        blink::mojom::AILanguageModelSamplingMode::kBalanced;
    auto session = CreateSession(std::move(options));
    EXPECT_THAT(Prompt(*session, MakeInput("foo")),
                ElementsAre("UfooEM", IsPromptWithParams(64, 1.0)));
  }
}

TEST_F(AILanguageModelTest, SamplingParamsTopKOutOfRange) {
  auto sampling_params = blink::mojom::AILanguageModelSamplingParams::New();
  sampling_params->top_k = 0;
  sampling_params->temperature = 1.5f;

  auto options = blink::mojom::AILanguageModelCreateOptions::New();
  options->sampling_params = std::move(sampling_params);
  auto session = CreateSession(std::move(options));

  EXPECT_THAT(Prompt(*session, MakeInput("foo")),
              ElementsAre("UfooEM", "TopK: 1, Temp: 1.5"));
}

TEST_F(AILanguageModelTest, SamplingParamsTemperatureOutOfRange) {
  auto sampling_params = blink::mojom::AILanguageModelSamplingParams::New();
  sampling_params->top_k = 2;
  sampling_params->temperature = -1.0f;

  auto options = blink::mojom::AILanguageModelCreateOptions::New();
  options->sampling_params = std::move(sampling_params);
  auto session = CreateSession(std::move(options));

  EXPECT_THAT(Prompt(*session, MakeInput("foo")),
              ElementsAre("UfooEM", "TopK: 2, Temp: 0"));
}

TEST_F(AILanguageModelTest, MaxSamplingParams) {
  auto sampling_params = blink::mojom::AILanguageModelSamplingParams::New();
  sampling_params->top_k = kTestMaxTopK + 1;
  sampling_params->temperature = kTestMaxTemperature + 1;

  auto options = blink::mojom::AILanguageModelCreateOptions::New();
  options->sampling_params = std::move(sampling_params);
  auto session = CreateSession(std::move(options));

  EXPECT_THAT(Prompt(*session, MakeInput("foo")),
              ElementsAre("UfooEM", "TopK: 200, Temp: 1.5"));
}

TEST_F(AILanguageModelTest, InitialPrompts) {
  auto options = blink::mojom::AILanguageModelCreateOptions::New();
  options->initial_prompts.push_back(MakePrompt(Role::kSystem, "hi"));
  options->initial_prompts.push_back(MakePrompt(Role::kUser, "bye"));
  auto session = CreateSession(std::move(options));

  EXPECT_THAT(Prompt(*session, MakeInput("foo")),
              ElementsAre("ShiEUbyeE", "UfooEM"));
}

TEST_F(AILanguageModelTest, InitialPromptsMultipleContents) {
  auto options = blink::mojom::AILanguageModelCreateOptions::New();
  options->initial_prompts = MakeInput({"foo", "bar"});
  auto session = CreateSession(std::move(options));

  EXPECT_THAT(Prompt(*session, MakeInput("baz")),
              ElementsAre("UfoobarE", "UbazEM"));
}

TEST_F(AILanguageModelTest, InitialPromptsInstanceInfo) {
  TestCreateLanguageModelClient language_model_client;
  auto options = blink::mojom::AILanguageModelCreateOptions::New();
  options->initial_prompts.push_back(MakePrompt(Role::kSystem, "hi"));
  GetAIManagerRemote()->CreateLanguageModel(
      language_model_client.BindNewPipeAndPassRemote(), std::move(options),
      /*monitor=*/mojo::NullRemote());

  auto result = language_model_client.result().Take();
  ASSERT_OK(result);

  auto info = std::move(result.value().info);
  EXPECT_EQ(info->input_quota, kTestMaxTokens);
  EXPECT_EQ(info->input_usage, std::strlen("ShiE"));
}

TEST_F(AILanguageModelTest, InitialPromptsTooLarge) {
  auto options = blink::mojom::AILanguageModelCreateOptions::New();
  options->initial_prompts.push_back(
      MakePrompt(Role::kSystem, std::string(kTestMaxTokens + 1, 'a')));

  TestCreateLanguageModelClient language_model_client;
  GetAIManagerRemote()->CreateLanguageModel(
      language_model_client.BindNewPipeAndPassRemote(), std::move(options),
      /*monitor=*/mojo::NullRemote());

  auto result = language_model_client.result().Take();
  EXPECT_FALSE(result.has_value());

  EXPECT_EQ(result.error().error,
            blink::mojom::AIManagerCreateClientError::kInitialInputTooLarge);
  ASSERT_GT(result.error().quota_error_info->requested, kTestMaxTokens);
  ASSERT_EQ(result.error().quota_error_info->quota, kTestMaxTokens);
}

TEST_F(AILanguageModelTest, CreateResolvesAfterInitialPromptsAreAppended) {
  auto options = blink::mojom::AILanguageModelCreateOptions::New();
  options->initial_prompts.push_back(MakePrompt(Role::kSystem, "hi"));

  fake_broker_->settings().set_append_delay(base::Seconds(5));

  TestCreateLanguageModelClient language_model_client;
  GetAIManagerRemote()->CreateLanguageModel(
      language_model_client.BindNewPipeAndPassRemote(), std::move(options),
      /*monitor=*/mojo::NullRemote());

  // Creation will not be complete yet, because Append is delayed.
  task_environment()->FastForwardBy(base::Seconds(1));
  EXPECT_FALSE(language_model_client.result().IsReady());

  // Fast forward time to allow Append to complete.
  task_environment()->FastForwardBy(base::Seconds(5));
  EXPECT_TRUE(language_model_client.result().IsReady());
}

TEST_F(AILanguageModelTest, CreateResolvesAfterEmptyInitialPromptsAreAppended) {
  auto options = blink::mojom::AILanguageModelCreateOptions::New();

  fake_broker_->settings().set_append_delay(base::Seconds(5));

  TestCreateLanguageModelClient language_model_client;
  GetAIManagerRemote()->CreateLanguageModel(
      language_model_client.BindNewPipeAndPassRemote(), std::move(options),
      /*monitor=*/mojo::NullRemote());

  // Creation will not be complete yet, because Append is delayed.
  task_environment()->FastForwardBy(base::Seconds(1));
  EXPECT_FALSE(language_model_client.result().IsReady());

  // Fast forward time to allow Append to complete.
  task_environment()->FastForwardBy(base::Seconds(5));
  EXPECT_TRUE(language_model_client.result().IsReady());
}

TEST_F(AILanguageModelTest, InputTooLarge) {
  auto session = CreateSession();

  AITestUtils::TestStreamingResponder responder;
  session->Prompt(MakeInput(std::string(kTestMaxTokens + 1, 'a')), nullptr,
                  std::nullopt, responder.BindRemote());
  EXPECT_FALSE(responder.WaitForCompletion());
  EXPECT_EQ(responder.error_status(),
            blink::mojom::ModelStreamingResponseStatus::kErrorInputTooLarge);
  ASSERT_GT(responder.quota_error_info().requested, kTestMaxTokens);
  ASSERT_EQ(responder.quota_error_info().quota, kTestMaxTokens);
}

TEST_F(AILanguageModelTest, QuotaOverflowOnPromptInput) {
  // Set the execute result so the long prompt is not echoed back as the
  // response.
  fake_broker_->settings().set_execute_result({"hi"});
  // Initial prompt should be kept on overflow.
  auto options = blink::mojom::AILanguageModelCreateOptions::New();
  options->initial_prompts.push_back(MakePrompt(Role::kSystem, "init"));
  auto session = CreateSession(std::move(options));
  // Set a prompt that is close to max token length. This string should be
  // stripped from the prompt history, while the initial prompts and
  // `long_prompt` will be kept.
  EXPECT_THAT(
      Prompt(*session, MakeInput(std::string(kTestMaxTokens - 20, 'a'))),
      ElementsAre("hi"));
  EXPECT_THAT(Prompt(*session, MakeInput("foo")), ElementsAre("hi"));

  // Clear execute result so we can verify the input by checking the response.
  fake_broker_->settings().set_execute_result({});
  std::string long_prompt(kTestMaxTokens / 3, 'a');
  AITestUtils::TestStreamingResponder responder;
  session->Prompt(MakeInput(long_prompt), nullptr, std::nullopt,
                  responder.BindRemote());
  responder.WaitForContextOverflow();
  EXPECT_TRUE(responder.WaitForCompletion());
  // Response should include input/output of previous prompt with the original
  // long prompt not present.
  EXPECT_THAT(responder.responses(),
              ElementsAre("SinitE", "UfooEMhiE", "U" + long_prompt + "EM"));
}

TEST_F(AILanguageModelTest, QuotaOverflowOnAppend) {
  // Initial prompt should be kept on overflow.
  auto options = blink::mojom::AILanguageModelCreateOptions::New();
  options->initial_prompts.push_back(MakePrompt(Role::kSystem, "init"));
  auto session = CreateSession(std::move(options));
  // Set a prompt that is close to max token length.
  Append(*session, MakeInput(std::string(kTestMaxTokens - 20, 'a')));

  std::string long_prompt(kTestMaxTokens / 3, 'a');
  AITestUtils::TestStreamingResponder responder;
  session->Append(MakeInput(long_prompt), responder.BindRemote());
  responder.WaitForContextOverflow();
  EXPECT_TRUE(responder.WaitForCompletion());

  EXPECT_THAT(Prompt(*session, MakeInput("foo")),
              ElementsAre("SinitE", "U" + long_prompt + "E", "UfooEM"));
}

TEST_F(AILanguageModelTest, QuotaOverflowOnOutput) {
  // Set the execute result so the long prompt is not echoed back as the
  // response.
  fake_broker_->settings().set_execute_result({"hi"});
  auto session = CreateSession();
  // Set a prompt that is close to max token length. This string should be
  // stripped from the prompt history, while the next prompt's input and output
  // will be kept.
  EXPECT_THAT(
      Prompt(*session, MakeInput(std::string(kTestMaxTokens - 20, 'a'))),
      ElementsAre("hi"));

  // Reset result to a long response that should cause overflow. `long_response`
  // should be kept, but the previous prompt will be removed.
  std::string long_response(kTestMaxTokens / 3, 'a');
  fake_broker_->settings().set_execute_result({long_response});

  AITestUtils::TestStreamingResponder responder;
  session->Prompt(MakeInput("foo"), nullptr, std::nullopt,
                  responder.BindRemote());
  responder.WaitForContextOverflow();
  EXPECT_TRUE(responder.WaitForCompletion());
  EXPECT_THAT(responder.responses(), ElementsAre(long_response));

  // Verify the original long response was removed. The response should contain:
  // - "foo"+long_response from the previous prompt call
  // - "bar" from the current prompt call
  fake_broker_->settings().set_execute_result({});
  EXPECT_THAT(Prompt(*session, MakeInput("bar")),
              ElementsAre("UfooEM" + long_response + "E", "UbarEM"));
}

TEST_F(AILanguageModelTest, OutputOverflowsModelMaxTokens) {
  auto session = CreateSession();
  // Add a prompt to start, this should be kept after the overflow.
  EXPECT_THAT(Prompt(*session, MakeInput("foo")), ElementsAreArray({"UfooEM"}));

  // Set a fake response that will overrun the max model tokens.
  fake_broker_->settings().set_execute_result(
      {std::string(2 * optimization_guide::kOnDeviceModelMaxTokens, 'a')});
  AITestUtils::TestStreamingResponder responder;
  session->Prompt(MakeInput("bar"), nullptr, std::nullopt,
                  responder.BindRemote());
  EXPECT_FALSE(responder.WaitForCompletion());
  EXPECT_EQ(responder.error_status(),
            blink::mojom::ModelStreamingResponseStatus::
                kErrorResponseExceedsMaxTokens);

  // Now prompt again, the failed prompt should not be present.
  fake_broker_->settings().set_execute_result({});
  EXPECT_THAT(Prompt(*session, MakeInput("baz")),
              ElementsAreArray({"UfooEM", "UbazEM"}));
}

TEST_F(AILanguageModelTest, OutputOverflowsAdditionalBuffer) {
  base::test::ScopedFeatureList scoped_feature_list;
  // Use a smaller output buffer to test the value is used correctly.
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kAILanguageModelOverrideConfiguration,
      {{"ai_language_model_output_buffer", "10"}});
  auto session = CreateSession();
  // Append an input that is just below max tokens, the next output should
  // overflow the buffer and cause an error.
  Append(*session, MakeInput(std::string(kTestMaxTokens - 5, 'a')));

  // Create a response that will be just larger than the output buffer.
  fake_broker_->settings().set_execute_result({std::string(15, 'a')});
  AITestUtils::TestStreamingResponder responder;
  session->Prompt(MakeInput(""), nullptr, std::nullopt, responder.BindRemote());
  EXPECT_FALSE(responder.WaitForCompletion());
  EXPECT_EQ(responder.error_status(),
            blink::mojom::ModelStreamingResponseStatus::
                kErrorResponseExceedsMaxTokens);
}

TEST_F(AILanguageModelTest, OutputOverflowsContextMaxTokens) {
  auto session = CreateSession();
  // Add a prompt to start, this should be kept after the overflow.
  EXPECT_THAT(Prompt(*session, MakeInput("foo")), ElementsAreArray({"UfooEM"}));

  // Set a fake response that will overflow the maximum context size.
  fake_broker_->settings().set_execute_result(
      {std::string(kTestMaxTokens, 'a')});
  AITestUtils::TestStreamingResponder responder;
  session->Prompt(MakeInput("bar"), nullptr, std::nullopt,
                  responder.BindRemote());
  EXPECT_FALSE(responder.WaitForCompletion());
  EXPECT_EQ(responder.error_status(),
            blink::mojom::ModelStreamingResponseStatus::
                kErrorResponseExceedsRemainingContext);

  // Now prompt again, the failed prompt should not be present.
  fake_broker_->settings().set_execute_result({});
  EXPECT_THAT(Prompt(*session, MakeInput("baz")),
              ElementsAreArray({"UfooEM", "UbazEM"}));
}

TEST_F(AILanguageModelTest, DisconnectErrorUnknown) {
  auto session = CreateSession();
  fake_broker_->settings().set_execute_error(
      on_device_model::mojom::GenerateError::kUnknown);
  AITestUtils::TestStreamingResponder responder;
  session->Prompt(MakeInput("foo"), nullptr, std::nullopt,
                  responder.BindRemote());
  EXPECT_FALSE(responder.WaitForCompletion());
  EXPECT_EQ(responder.error_status(),
            blink::mojom::ModelStreamingResponseStatus::kErrorUnknown);
}

TEST_F(AILanguageModelTest, DisconnectErrorInvalidConstraint) {
  auto session = CreateSession();
  fake_broker_->settings().set_execute_error(
      on_device_model::mojom::GenerateError::kInvalidConstraint);
  AITestUtils::TestStreamingResponder responder;
  session->Prompt(MakeInput("foo"), nullptr, std::nullopt,
                  responder.BindRemote());
  EXPECT_FALSE(responder.WaitForCompletion());
  EXPECT_EQ(responder.error_status(),
            blink::mojom::ModelStreamingResponseStatus::kErrorInvalidRequest);
}

TEST_F(AILanguageModelTest, DisconnectErrorContextWindowExceeded) {
  auto session = CreateSession();
  fake_broker_->settings().set_execute_error(
      on_device_model::mojom::GenerateError::kContextWindowExceeded);
  AITestUtils::TestStreamingResponder responder;
  session->Prompt(MakeInput("foo"), nullptr, std::nullopt,
                  responder.BindRemote());
  EXPECT_FALSE(responder.WaitForCompletion());
  EXPECT_EQ(responder.error_status(),
            blink::mojom::ModelStreamingResponseStatus::
                kErrorResponseExceedsRemainingContext);
}

TEST_F(AILanguageModelTest, Destroy) {
  auto session = CreateSession();
  base::RunLoop run_loop;
  session.set_disconnect_handler(run_loop.QuitClosure());
  EXPECT_THAT(Prompt(*session, MakeInput("foo")), ElementsAreArray({"UfooEM"}));
  session->Destroy();
  run_loop.Run();
}

TEST_F(AILanguageModelTest, DestroyWithActivePrompt) {
  fake_broker_->settings().set_execute_delay(base::Minutes(1));
  auto session = CreateSession();
  base::RunLoop run_loop;
  session.set_disconnect_handler(run_loop.QuitClosure());

  AITestUtils::TestStreamingResponder responder;
  session->Prompt(MakeInput("foo"), nullptr, std::nullopt,
                  responder.BindRemote());
  session->Destroy();
  run_loop.Run();

  EXPECT_FALSE(responder.WaitForCompletion());
}

struct LanguageParams {
  std::string enabled_languages;
  std::vector<std::string> expected_input_language;
  bool expect_error;
};

std::ostream& operator<<(std::ostream& os, const LanguageParams& params) {
  // Print the desired data members of params to the output stream (os)
  os << "enabled_languages:" << params.enabled_languages
     << ", expected_input_language:"
     << base::JoinString(params.expected_input_language, ", ")
     << ", expect_error:" << params.expect_error;
  return os;  // Return the ostream reference for chaining
}

class AILanguageModelTestWithLanguageParams
    : public AILanguageModelTest,
      public testing::WithParamInterface<LanguageParams> {
 public:
  AILanguageModelTestWithLanguageParams() {
    features_.InitWithFeaturesAndParameters(
        {{blink::features::kAIPromptAPI,
          {{"langs", GetParam().enabled_languages}}}},
        {});
  }
  base::test::ScopedFeatureList features_;
};

TEST_P(AILanguageModelTestWithLanguageParams, PromptWithEnabledLanguages) {
  auto expected_input = blink::mojom::AILanguageModelExpected::New();
  expected_input->languages.emplace();
  for (const auto& language : GetParam().expected_input_language) {
    expected_input->languages->push_back(
        blink::mojom::AILanguageCode::New(language));
  }

  auto options = blink::mojom::AILanguageModelCreateOptions::New();
  options->expected_inputs.emplace();
  options->expected_inputs->push_back(std::move(expected_input));

  TestCreateLanguageModelClient language_model_client;
  mojo::test::BadMessageObserver observer;
  GetAIManagerRemote()->CreateLanguageModel(
      language_model_client.BindNewPipeAndPassRemote(), std::move(options),
      /*monitor=*/mojo::NullRemote());
  if (GetParam().expect_error) {
    EXPECT_EQ(observer.WaitForBadMessage(), "Unsupported language options");
    return;
  }
  EXPECT_OK(language_model_client.result().Take());
}

INSTANTIATE_TEST_SUITE_P(
    /* no prefix */,
    AILanguageModelTestWithLanguageParams,
    ::testing::Values(LanguageParams{"en,es,ja", {"en"}, false},
                      LanguageParams{"*", {"en"}, false},
                      LanguageParams{"*", {"fr"}, false},
                      LanguageParams{"", {"en"}, false},
                      LanguageParams{"", {"de"}, false},
                      LanguageParams{"", {"tlh"}, true},
                      LanguageParams{"es,ja", {"es"}, false},
                      LanguageParams{"en,es,ja", {"ja"}, false},
                      LanguageParams{"en,es,ja", {"ja", "es"}, false},
                      LanguageParams{"en,es,ja", {"ja", "tlh"}, true},
                      LanguageParams{"en,es,ja,de", {"de"}, false}));

TEST_F(AILanguageModelTest, UnsupportedInputCapability) {
  TestCreateLanguageModelClient language_model_client;
  auto expected_input = blink::mojom::AILanguageModelExpected::New();
  expected_input->type = blink::mojom::AILanguageModelPromptType::kImage;

  auto options = blink::mojom::AILanguageModelCreateOptions::New();
  options->expected_inputs.emplace();
  options->expected_inputs->push_back(std::move(expected_input));
  GetAIManagerRemote()->CreateLanguageModel(
      language_model_client.BindNewPipeAndPassRemote(), std::move(options),
      /*monitor=*/mojo::NullRemote());

  auto result = language_model_client.result().Take();
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(result.error().error,
            blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
}

TEST_F(AILanguageModelTest, UnsupportedOutputCapability) {
  auto expected_output = blink::mojom::AILanguageModelExpected::New();
  expected_output->type = blink::mojom::AILanguageModelPromptType::kImage;

  auto options = blink::mojom::AILanguageModelCreateOptions::New();
  options->expected_outputs.emplace();
  options->expected_outputs->push_back(std::move(expected_output));
  TestCreateLanguageModelClient language_model_client;
  mojo::test::BadMessageObserver observer;
  GetAIManagerRemote()->CreateLanguageModel(
      language_model_client.BindNewPipeAndPassRemote(), std::move(options),
      /*monitor=*/mojo::NullRemote());

  EXPECT_EQ(observer.WaitForBadMessage(), "Invalid output types");
}

TEST_F(AILanguageModelTest, MultimodalInputImageNotSpecified) {
  SetSolutionConfig([&]() {
    auto solution_config = CreateSolution();
    solution_config.add_capabilities(
        proto::OnDeviceModelCapability::ON_DEVICE_MODEL_CAPABILITY_IMAGE_INPUT);
    solution_config.add_capabilities(
        proto::OnDeviceModelCapability::ON_DEVICE_MODEL_CAPABILITY_AUDIO_INPUT);
    return solution_config;
  }());

  auto audio_input = blink::mojom::AILanguageModelExpected::New();
  audio_input->type = blink::mojom::AILanguageModelPromptType::kAudio;
  auto options = blink::mojom::AILanguageModelCreateOptions::New();
  options->expected_inputs.emplace();
  options->expected_inputs->push_back(std::move(audio_input));
  auto session = CreateSession(std::move(options));

  auto make_input = [] {
    std::vector<blink::mojom::AILanguageModelPromptPtr> input =
        MakeInput("foo");
    input.push_back(blink::mojom::AILanguageModelPrompt::New(
        Role::kUser,
        ToVector(blink::mojom::AILanguageModelPromptContent::NewBitmap(
            CreateTestBitmap(10, 10))),
        /*is_prefix=*/false));
    return input;
  };
  {
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(make_input(), nullptr, std::nullopt,
                    responder.BindRemote());
    EXPECT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::kErrorInvalidRequest);
  }
  {
    AITestUtils::TestStreamingResponder responder;
    session->Append(make_input(), responder.BindRemote());
    EXPECT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::kErrorInvalidRequest);
  }
  base::test::TestFuture<std::optional<uint32_t>> measure_future;
  session->MeasureInputUsage(make_input(), measure_future.GetCallback());
  EXPECT_EQ(measure_future.Get(), std::nullopt);
}

TEST_F(AILanguageModelTest, MultimodalInputAudioNotSpecified) {
  SetSolutionConfig([&]() {
    auto solution_config = CreateSolution();
    solution_config.add_capabilities(
        proto::OnDeviceModelCapability::ON_DEVICE_MODEL_CAPABILITY_IMAGE_INPUT);
    solution_config.add_capabilities(
        proto::OnDeviceModelCapability::ON_DEVICE_MODEL_CAPABILITY_AUDIO_INPUT);
    return solution_config;
  }());

  auto image_input = blink::mojom::AILanguageModelExpected::New();
  image_input->type = blink::mojom::AILanguageModelPromptType::kImage;
  auto options = blink::mojom::AILanguageModelCreateOptions::New();
  options->expected_inputs.emplace();
  options->expected_inputs->push_back(std::move(image_input));
  auto session = CreateSession(std::move(options));

  auto make_input = [] {
    std::vector<blink::mojom::AILanguageModelPromptPtr> input =
        MakeInput("foo");
    input.push_back(blink::mojom::AILanguageModelPrompt::New(
        Role::kUser,
        ToVector(blink::mojom::AILanguageModelPromptContent::NewAudio(
            CreateTestAudio())),
        /*is_prefix=*/false));
    return input;
  };
  {
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(make_input(), nullptr, std::nullopt,
                    responder.BindRemote());
    EXPECT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::kErrorInvalidRequest);
  }
  {
    AITestUtils::TestStreamingResponder responder;
    session->Append(make_input(), responder.BindRemote());
    EXPECT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::kErrorInvalidRequest);
  }
  base::test::TestFuture<std::optional<uint32_t>> measure_future;
  session->MeasureInputUsage(make_input(), measure_future.GetCallback());
  EXPECT_EQ(measure_future.Get(), std::nullopt);
}

TEST_F(AILanguageModelTest, MultimodalInput) {
  SetSolutionConfig([&]() {
    auto solution_config = CreateSolution();
    solution_config.add_capabilities(
        proto::OnDeviceModelCapability::ON_DEVICE_MODEL_CAPABILITY_IMAGE_INPUT);
    solution_config.add_capabilities(
        proto::OnDeviceModelCapability::ON_DEVICE_MODEL_CAPABILITY_AUDIO_INPUT);
    return solution_config;
  }());

  auto audio_input = blink::mojom::AILanguageModelExpected::New();
  audio_input->type = blink::mojom::AILanguageModelPromptType::kAudio;
  auto image_input = blink::mojom::AILanguageModelExpected::New();
  image_input->type = blink::mojom::AILanguageModelPromptType::kImage;

  auto options = blink::mojom::AILanguageModelCreateOptions::New();
  options->expected_inputs.emplace();
  options->expected_inputs->push_back(std::move(audio_input));
  options->expected_inputs->push_back(std::move(image_input));
  auto session = CreateSession(std::move(options));

  std::vector<blink::mojom::AILanguageModelPromptPtr> input = MakeInput("foo");
  input.push_back(blink::mojom::AILanguageModelPrompt::New(
      Role::kUser,
      ToVector(blink::mojom::AILanguageModelPromptContent::NewBitmap(
          CreateTestBitmap(10, 10))),
      /*is_prefix=*/false));
  input.push_back(blink::mojom::AILanguageModelPrompt::New(
      Role::kUser,
      ToVector(blink::mojom::AILanguageModelPromptContent::NewAudio(
          CreateTestAudio())),
      /*is_prefix=*/false));
  EXPECT_THAT(Prompt(*session, std::move(input)),
              ElementsAreArray({"UfooEU<image>EU<audio>EM"}));
}

TEST_F(AILanguageModelTest, MeasureInputUsage) {
  auto session = CreateSession();
  base::test::TestFuture<std::optional<uint32_t>> measure_future;
  session->MeasureInputUsage(MakeInput("foo"), measure_future.GetCallback());
  EXPECT_EQ(measure_future.Get(), std::string("UfooE").size());
}

TEST_F(AILanguageModelTest, QueuesOperations) {
  auto session = CreateSession();
  AITestUtils::TestStreamingResponder responder1;
  AITestUtils::TestStreamingResponder responder2;
  AITestUtils::TestStreamingResponder responder3;
  // Add three prompts and a fork, all these operations should complete
  // successfully and in order.
  session->Prompt(MakeInput("foo"), nullptr, std::nullopt,
                  responder1.BindRemote());
  session->Prompt(MakeInput("bar"), nullptr, std::nullopt,
                  responder2.BindRemote());

  TestCreateLanguageModelClient fork_client;
  session->Fork(fork_client.BindNewPipeAndPassRemote());
  session->Prompt(MakeInput("baz"), nullptr, std::nullopt,
                  responder3.BindRemote());

  EXPECT_TRUE(responder1.WaitForCompletion());
  EXPECT_THAT(responder1.responses(), ElementsAreArray({"UfooEM"}));

  EXPECT_TRUE(responder2.WaitForCompletion());
  EXPECT_THAT(responder2.responses(), ElementsAreArray({"UfooEM", "UbarEM"}));

  EXPECT_TRUE(responder3.WaitForCompletion());
  EXPECT_THAT(responder3.responses(),
              ElementsAreArray({"UfooEM", "UbarEM", "UbazEM"}));

  auto fork_future = fork_client.result().Take();
  ASSERT_OK(fork_future);
  mojo::Remote<blink::mojom::AILanguageModel> fork_model =
      mojo::Remote<blink::mojom::AILanguageModel>(
          std::move(fork_future.value().language_model));
  EXPECT_THAT(Prompt(*fork_model, MakeInput("fork")),
              ElementsAreArray({"UfooEM", "UbarEM", "UforkEM"}));
}

TEST_F(AILanguageModelTest, ConcurrentInterleavedPromptsAcrossSessions) {
  auto options1 = blink::mojom::AILanguageModelCreateOptions::New();
  options1->initial_prompts.push_back(MakePrompt(Role::kSystem, "s1"));
  auto session1 = CreateSession(std::move(options1));

  auto options2 = blink::mojom::AILanguageModelCreateOptions::New();
  options2->initial_prompts.push_back(MakePrompt(Role::kSystem, "s2"));
  auto session2 = CreateSession(std::move(options2));

  fake_broker_->settings().set_append_delay(base::Seconds(2));
  fake_broker_->settings().set_execute_delay(base::Seconds(3));

  AITestUtils::TestStreamingResponder responder1a;
  AITestUtils::TestStreamingResponder responder1b;
  session1->Prompt(MakeInput("one"), nullptr, /*thinking_effort=*/std::nullopt,
                   responder1a.BindRemote());
  session1->Prompt(MakeInput("two"), nullptr, /*thinking_effort=*/std::nullopt,
                   responder1b.BindRemote());

  // Advance partway through `session1`'s in-flight append before starting
  // `session2` so both sessions execute concurrently.
  task_environment()->FastForwardBy(base::Seconds(1));

  AITestUtils::TestStreamingResponder responder2a;
  AITestUtils::TestStreamingResponder responder2b;
  session2->Prompt(MakeInput("alpha"), nullptr,
                   /*thinking_effort=*/std::nullopt, responder2a.BindRemote());
  session2->Prompt(MakeInput("beta"), nullptr, /*thinking_effort=*/std::nullopt,
                   responder2b.BindRemote());

  task_environment()->FastForwardBy(base::Seconds(10));

  EXPECT_TRUE(responder1a.WaitForCompletion());
  EXPECT_THAT(responder1a.responses(), ElementsAreArray({"Ss1E", "UoneEM"}));
  EXPECT_EQ(responder1a.execution_duration(), base::Seconds(5));

  EXPECT_TRUE(responder1b.WaitForCompletion());
  EXPECT_THAT(responder1b.responses(),
              ElementsAreArray({"Ss1E", "UoneEM", "UtwoEM"}));
  EXPECT_EQ(responder1b.execution_duration(), base::Seconds(5));

  EXPECT_TRUE(responder2a.WaitForCompletion());
  EXPECT_THAT(responder2a.responses(), ElementsAreArray({"Ss2E", "UalphaEM"}));
  EXPECT_EQ(responder2a.execution_duration(), base::Seconds(5));

  EXPECT_TRUE(responder2b.WaitForCompletion());
  EXPECT_THAT(responder2b.responses(),
              ElementsAreArray({"Ss2E", "UalphaEM", "UbetaEM"}));
  EXPECT_EQ(responder2b.execution_duration(), base::Seconds(5));
}

TEST_F(AILanguageModelTest, Constraint) {
  auto session = CreateSession();
  EXPECT_THAT(
      Prompt(*session, MakeInput("foo"),
             on_device_model::mojom::ResponseConstraint::NewRegex("reg")),
      ElementsAre("Hint: constrained_decoding ", "Constraint: regex reg",
                  "UfooEM"));
}

TEST_F(AILanguageModelTest, Prefix) {
  auto session = CreateSession();
  std::vector<blink::mojom::AILanguageModelPromptPtr> prompts;
  prompts.push_back(MakePrompt(Role::kUser, "foo"));
  prompts.push_back(MakePrompt(Role::kAssistant, "bar", /*is_prefix=*/true));
  // Expect no 'bar' end token, nor separate model response start token.
  EXPECT_THAT(Prompt(*session, std::move(prompts)), ElementsAre("UfooEMbar"));
}

TEST_F(AILanguageModelTest, ServiceCrash) {
  auto session = CreateSession();
  AITestUtils::TestStreamingResponder responder;
  session->Prompt(MakeInput("bar"), nullptr, std::nullopt,
                  responder.BindRemote());
  fake_broker_->launcher().CrashService();
  EXPECT_FALSE(responder.WaitForCompletion());
  EXPECT_EQ(responder.error_status(),
            blink::mojom::ModelStreamingResponseStatus::kErrorSessionDestroyed);

  // Recreating the session should be fine.
  session = CreateSession();
  EXPECT_THAT(Prompt(*session, MakeInput("foo")), ElementsAreArray({"UfooEM"}));
}

TEST_F(AILanguageModelTest, CrashRecovery) {
  auto session = CreateSession();
  Append(*session, MakeInput("foo"));

  fake_broker_->launcher().CrashService();
  task_environment()->RunUntilIdle();

  EXPECT_THAT(Prompt(*session, MakeInput("bar")),
              ElementsAre("UfooE", "UbarEM"));
}

TEST_F(AILanguageModelTest, CrashRecoveryWithMultipleCrashes) {
  auto session = CreateSession();
  Append(*session, MakeInput("foo"));
  fake_broker_->launcher().CrashService();
  task_environment()->RunUntilIdle();

  Append(*session, MakeInput("bar"));
  fake_broker_->launcher().CrashService();
  task_environment()->RunUntilIdle();

  EXPECT_THAT(Prompt(*session, MakeInput("baz")),
              ElementsAre("UfooEUbarE", "UbazEM"));
}

TEST_F(AILanguageModelTest, CrashRecoveryWithInitialPrompts) {
  auto options = blink::mojom::AILanguageModelCreateOptions::New();
  options->initial_prompts.push_back(MakePrompt(Role::kSystem, "hi"));
  auto session = CreateSession(std::move(options));
  Append(*session, MakeInput("foo"));

  fake_broker_->launcher().CrashService();
  task_environment()->RunUntilIdle();

  EXPECT_THAT(Prompt(*session, MakeInput("bar")),
              ElementsAre("ShiE", "UfooE", "UbarEM"));
}

TEST_F(AILanguageModelTest, CrashRecoveryWithInitialPromptsAfterFork) {
  auto options = blink::mojom::AILanguageModelCreateOptions::New();
  options->initial_prompts.push_back(MakePrompt(Role::kSystem, "hi"));
  auto session = CreateSession(std::move(options));
  Append(*session, MakeInput("foo"));

  auto forked = Fork(*session);
  fake_broker_->launcher().CrashService();
  task_environment()->RunUntilIdle();

  EXPECT_THAT(Prompt(*forked, MakeInput("bar")),
              ElementsAre("ShiE", "UfooE", "UbarEM"));
}

TEST_F(AILanguageModelTest, CrashRecoveryMeasureInputUsage) {
  auto session = CreateSession();
  Append(*session, MakeInput("foo"));

  fake_broker_->launcher().CrashService();
  task_environment()->RunUntilIdle();

  base::test::TestFuture<std::optional<uint32_t>> measure_future;
  session->MeasureInputUsage(MakeInput("foo"), measure_future.GetCallback());
  EXPECT_EQ(measure_future.Get(), std::string("UfooE").size());
}

TEST_F(AILanguageModelTest, CanCreate_DefaultOptions) {
  blink::mojom::AILanguageModelCreateOptionsPtr options =
      blink::mojom::AILanguageModelCreateOptions::New();

  {
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    GetAIManagerInterface()->CanCreateLanguageModel(options.Clone(),
                                                    future.GetCallback());
    EXPECT_EQ(future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kDownloadable);
  }

  // After model is ready, `CanCreateLanguageModel` should return available.
  EnsureModelIsReady();

  {
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    GetAIManagerInterface()->CanCreateLanguageModel(options.Clone(),
                                                    future.GetCallback());
    EXPECT_EQ(future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kAvailable);
  }
}

TEST_F(AILanguageModelTest, CanCreate_SupportedLanguages) {
  EnsureModelIsReady();

  auto options = blink::mojom::AILanguageModelCreateOptions::New();
  options->expected_inputs.emplace();
  options->expected_inputs->push_back(
      blink::mojom::AILanguageModelExpected::New(
          blink::mojom::AILanguageModelPromptType::kText,
          AITestUtils::ToMojoLanguageCodes({"en"})));
  options->expected_outputs.emplace();
  options->expected_outputs->push_back(
      blink::mojom::AILanguageModelExpected::New(
          blink::mojom::AILanguageModelPromptType::kText,
          AITestUtils::ToMojoLanguageCodes({"en"})));

  base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
  GetAIManagerInterface()->CanCreateLanguageModel(std::move(options),
                                                  future.GetCallback());
  EXPECT_EQ(future.Get(),
            blink::mojom::ModelAvailabilityCheckResult::kAvailable);
}

TEST_F(AILanguageModelTest, CanCreate_UnsupportedInputLanguages) {
  base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
  auto options = blink::mojom::AILanguageModelCreateOptions::New();
  options->expected_inputs.emplace();
  options->expected_inputs->push_back(
      blink::mojom::AILanguageModelExpected::New(
          blink::mojom::AILanguageModelPromptType::kText,
          AITestUtils::ToMojoLanguageCodes({"tlh"})));
  GetAIManagerInterface()->CanCreateLanguageModel(std::move(options),
                                                  future.GetCallback());
  EXPECT_EQ(future.Get(), blink::mojom::ModelAvailabilityCheckResult::
                              kUnavailableUnsupportedLanguage);
}

TEST_F(AILanguageModelTest, CanCreate_UnsupportedOutputLanguages) {
  base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
  auto options = blink::mojom::AILanguageModelCreateOptions::New();
  options->expected_outputs.emplace();
  options->expected_outputs->push_back(
      blink::mojom::AILanguageModelExpected::New(
          blink::mojom::AILanguageModelPromptType::kText,
          AITestUtils::ToMojoLanguageCodes({"tlh"})));
  GetAIManagerInterface()->CanCreateLanguageModel(std::move(options),
                                                  future.GetCallback());
  EXPECT_EQ(future.Get(), blink::mojom::ModelAvailabilityCheckResult::
                              kUnavailableUnsupportedLanguage);
}

TEST_F(AILanguageModelTest, CanCreate_TextInputCapabilities) {
  blink::mojom::AILanguageModelCreateOptionsPtr options =
      blink::mojom::AILanguageModelCreateOptions::New();

  EnsureModelIsReady();

  {
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    GetAIManagerInterface()->CanCreateLanguageModel(options.Clone(),
                                                    future.GetCallback());
    EXPECT_EQ(future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kAvailable);
  }
  {
    auto image_input = blink::mojom::AILanguageModelExpected::New();
    image_input->type = blink::mojom::AILanguageModelPromptType::kImage;
    options->expected_inputs.emplace();
    options->expected_inputs->push_back(std::move(image_input));

    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    GetAIManagerInterface()->CanCreateLanguageModel(options.Clone(),
                                                    future.GetCallback());
    EXPECT_EQ(future.Get(), blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableModelAdaptationNotAvailable);
  }

  {
    auto audio_input = blink::mojom::AILanguageModelExpected::New();
    audio_input->type = blink::mojom::AILanguageModelPromptType::kAudio;
    options->expected_inputs.emplace();
    options->expected_inputs->push_back(std::move(audio_input));

    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    GetAIManagerInterface()->CanCreateLanguageModel(options.Clone(),
                                                    future.GetCallback());
    EXPECT_EQ(future.Get(), blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableModelAdaptationNotAvailable);
  }
}

TEST_F(AILanguageModelTest, CanCreate_ImageAndAudioInputCapabilities) {
  SetSolutionConfig([&]() {
    auto solution_config = CreateSolution();
    solution_config.add_capabilities(
        proto::OnDeviceModelCapability::ON_DEVICE_MODEL_CAPABILITY_IMAGE_INPUT);
    solution_config.add_capabilities(
        proto::OnDeviceModelCapability::ON_DEVICE_MODEL_CAPABILITY_AUDIO_INPUT);
    return solution_config;
  }());

  EnsureModelIsReady();

  blink::mojom::AILanguageModelCreateOptionsPtr options =
      blink::mojom::AILanguageModelCreateOptions::New();
  {
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    GetAIManagerInterface()->CanCreateLanguageModel(options.Clone(),
                                                    future.GetCallback());
    EXPECT_EQ(future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kAvailable);
  }
  {
    auto image_input = blink::mojom::AILanguageModelExpected::New();
    image_input->type = blink::mojom::AILanguageModelPromptType::kImage;
    options->expected_inputs.emplace();
    options->expected_inputs->push_back(std::move(image_input));

    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    GetAIManagerInterface()->CanCreateLanguageModel(options.Clone(),
                                                    future.GetCallback());
    EXPECT_EQ(future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kAvailable);
  }
  {
    auto audio_input = blink::mojom::AILanguageModelExpected::New();
    audio_input->type = blink::mojom::AILanguageModelPromptType::kAudio;
    options->expected_inputs->push_back(std::move(audio_input));

    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    GetAIManagerInterface()->CanCreateLanguageModel(options.Clone(),
                                                    future.GetCallback());
    EXPECT_EQ(future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kAvailable);
  }
}

TEST_F(AILanguageModelTest, CanCreate_DeviceCapabilities) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{on_device_model::features::kOnDeviceModelPerformanceParams,
        {{"compatible_on_device_performance_classes", "3,4,5,6"}}}},
      {{on_device_model::features::kOnDeviceModelCpuBackend}});

  optimization_guide::UpdatePerformanceClassPref(
      &fake_broker_->local_state(),
      optimization_guide::OnDeviceModelPerformanceClass::kVeryLow);
  fake_broker_->SimulateShutdown();
  fake_broker_->Startup();
  ai_manager_ =
      std::make_unique<AIManager>(main_rfh()->GetBrowserContext(), main_rfh());

  auto options = blink::mojom::AILanguageModelCreateOptions::New();
  {
    auto image_input = blink::mojom::AILanguageModelExpected::New();
    image_input->type = blink::mojom::AILanguageModelPromptType::kImage;
    options->expected_inputs.emplace();
    options->expected_inputs->push_back(std::move(image_input));

    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    GetAIManagerInterface()->CanCreateLanguageModel(options.Clone(),
                                                    future.GetCallback());
    EXPECT_EQ(future.Get(), blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableConfigNotAvailableForFeature);
  }

  {
    auto audio_input = blink::mojom::AILanguageModelExpected::New();
    audio_input->type = blink::mojom::AILanguageModelPromptType::kAudio;
    options->expected_inputs.emplace();
    options->expected_inputs->push_back(std::move(audio_input));

    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    GetAIManagerInterface()->CanCreateLanguageModel(options.Clone(),
                                                    future.GetCallback());
    EXPECT_EQ(future.Get(), blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableConfigNotAvailableForFeature);
  }
}

TEST_F(AILanguageModelTest, CanCreate_DeviceAudioCapabilities) {
  fake_broker_->settings().vram_mb = on_device_model::kAudioVramMinMb - 1;

  auto options = blink::mojom::AILanguageModelCreateOptions::New();
  {
    auto image_input = blink::mojom::AILanguageModelExpected::New();
    image_input->type = blink::mojom::AILanguageModelPromptType::kImage;
    options->expected_inputs.emplace();
    options->expected_inputs->push_back(std::move(image_input));

    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    GetAIManagerInterface()->CanCreateLanguageModel(options.Clone(),
                                                    future.GetCallback());
    EXPECT_EQ(future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kDownloadable);
  }

  {
    auto audio_input = blink::mojom::AILanguageModelExpected::New();
    audio_input->type = blink::mojom::AILanguageModelPromptType::kAudio;
    options->expected_inputs.emplace();
    options->expected_inputs->push_back(std::move(audio_input));

    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    GetAIManagerInterface()->CanCreateLanguageModel(options.Clone(),
                                                    future.GetCallback());
    EXPECT_EQ(future.Get(), blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableModelAdaptationNotAvailable);
  }
}

TEST_F(AILanguageModelTest, CreateLanguageModelModelNotEligible) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{on_device_model::features::kOnDeviceModelPerformanceParams,
        {{"compatible_on_device_performance_classes", "3,4,5,6"}}}},
      {{on_device_model::features::kOnDeviceModelCpuBackend}});

  fake_broker_->settings().performance_class =
      on_device_model::mojom::PerformanceClass::kVeryLow;

  auto options = blink::mojom::AILanguageModelCreateOptions::New();
  TestCreateLanguageModelClient language_model_client;
  GetAIManagerRemote()->CreateLanguageModel(
      language_model_client.BindNewPipeAndPassRemote(), std::move(options),
      /*monitor=*/mojo::NullRemote());

  auto result = language_model_client.result().Take();
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(result.error().error,
            blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
}

// Tests the `AILanguageModel::Context` that's initialized with/without any
// initial prompt.
class AILanguageModelContextTest : public testing::Test {
 public:
  AILanguageModel::Context context_{kTestMaxContextToken};
};

// Tests `GetContextString()` when the context is empty.
TEST_F(AILanguageModelContextTest, TestContextOperation_Empty) {
  EXPECT_EQ(GetContextString(context_), "");
}

// Tests `GetContextString()` when some items are added to the context.
TEST_F(AILanguageModelContextTest, TestContextOperation_NonEmpty) {
  EXPECT_EQ(context_.AddContextItem(SimpleContextItem("test", 1u)),
            AILanguageModel::Context::SpaceReservationResult::kSufficientSpace);
  EXPECT_EQ(GetContextString(context_), "S: test");

  context_.AddContextItem(SimpleContextItem(" test again", 2u));
  EXPECT_EQ(GetContextString(context_), "S: testS:  test again");
}

// Tests `GetContextString()` when the items overflow.
TEST_F(AILanguageModelContextTest, TestContextOperation_Overflow) {
  EXPECT_EQ(context_.AddContextItem(SimpleContextItem("test", 1u)),
            AILanguageModel::Context::SpaceReservationResult::kSufficientSpace);
  EXPECT_EQ(GetContextString(context_), "S: test");

  // Since the total number of tokens will exceed `kTestMaxContextToken`, the
  // old item will be evicted.
  EXPECT_EQ(
      context_.AddContextItem(
          SimpleContextItem("long token", kTestMaxContextToken)),
      AILanguageModel::Context::SpaceReservationResult::kSpaceMadeAvailable);
  EXPECT_EQ(GetContextString(context_), "S: long token");
}

TEST_F(AILanguageModelContextTest, TestContextOperation_PartialOverflow) {
  EXPECT_EQ(context_.AddContextItem(SimpleContextItem("foo", 1u)),
            AILanguageModel::Context::SpaceReservationResult::kSufficientSpace);
  EXPECT_EQ(GetContextString(context_), "S: foo");

  EXPECT_EQ(context_.AddContextItem(SimpleContextItem("bar", 1u)),
            AILanguageModel::Context::SpaceReservationResult::kSufficientSpace);
  EXPECT_EQ(GetContextString(context_), "S: fooS: bar");

  // Add 1 token less than `kTestMaxContextToken` so one of the previous items
  // will be kept.
  EXPECT_EQ(
      context_.AddContextItem(
          SimpleContextItem("long token", kTestMaxContextToken - 1)),
      AILanguageModel::Context::SpaceReservationResult::kSpaceMadeAvailable);
  EXPECT_EQ(GetContextString(context_), "S: barS: long token");
}

// Tests `GetContextString()` when the items overflow on the first insertion.
TEST_F(AILanguageModelContextTest, TestContextOperation_OverflowOnFirstItem) {
  EXPECT_EQ(
      context_.AddContextItem(
          SimpleContextItem("test very long token", kTestMaxContextToken + 1u)),
      AILanguageModel::Context::SpaceReservationResult::kInsufficientSpace);
  EXPECT_EQ(GetContextString(context_), "");
}

TEST_F(AILanguageModelTest, Priority) {
  fake_broker_->settings().set_execute_result({"hi"});
  auto session = CreateSession();

  EXPECT_THAT(Prompt(*session, MakeInput("foo")), ElementsAre("hi"));

  web_contents()->WasHidden();
  EXPECT_THAT(Prompt(*session, MakeInput("bar")),
              ElementsAre("Priority: background", "hi"));

  auto fork = Fork(*session);
  EXPECT_THAT(Prompt(*fork, MakeInput("bar")),
              ElementsAre("Priority: background", "hi"));

  web_contents()->WasShown();
  EXPECT_THAT(Prompt(*session, MakeInput("baz")), ElementsAre("hi"));
}

// Test that GetLanguageModelParams returns null when sampling config is
// not available (model not downloaded yet).
TEST_F(AILanguageModelTest, GetLanguageModelParamsReturnsNullWhenNotAvailable) {
  base::test::TestFuture<blink::mojom::AILanguageModelParamsPtr> future;
  ai_manager_->GetLanguageModelParams(future.GetCallback());

  EXPECT_FALSE(future.Get());
}

// Test that GetLanguageModelParams returns params when config is available
TEST_F(AILanguageModelTest,
       GetLanguageModelParamsReturnsValidParamsWhenAvailable) {
  EnsureModelIsReady();

  base::test::TestFuture<blink::mojom::AILanguageModelParamsPtr> future;
  ai_manager_->GetLanguageModelParams(future.GetCallback());

  EXPECT_TRUE(future.IsReady());
  const auto& params = future.Get();

  ASSERT_TRUE(!params.is_null());
  ASSERT_TRUE(!params->default_sampling_params.is_null());
  EXPECT_EQ(kTestDefaultTopK, params->default_sampling_params->top_k);
  EXPECT_FLOAT_EQ(kTestDefaultTemperature,
                  params->default_sampling_params->temperature);
}

// Test that GetLanguageModelParams resolves asynchronously when the model is
// already installed and availability was checked without creating a session.
TEST_F(AILanguageModelTest,
       GetLanguageModelParamsReturnsValidParamsAfterAvailabilityCheck) {
  EnsureModelIsReady();
  // Recreate AIManager with no cached ModelSubscriber while keeping the
  // preinstalled model in the broker.
  ai_manager_ =
      std::make_unique<AIManager>(main_rfh()->GetBrowserContext(), main_rfh());

  base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult>
      availability_future;
  GetAIManagerInterface()->CanCreateLanguageModel(
      blink::mojom::AILanguageModelCreateOptions::New(),
      availability_future.GetCallback());
  EXPECT_EQ(availability_future.Get(),
            blink::mojom::ModelAvailabilityCheckResult::kAvailable);

  base::test::TestFuture<blink::mojom::AILanguageModelParamsPtr> params_future;
  ai_manager_->GetLanguageModelParams(params_future.GetCallback());
  const blink::mojom::AILanguageModelParamsPtr& params = params_future.Get();

  ASSERT_TRUE(!params.is_null());
  ASSERT_TRUE(!params->default_sampling_params.is_null());
  EXPECT_EQ(kTestDefaultTopK, params->default_sampling_params->top_k);
  EXPECT_FLOAT_EQ(kTestDefaultTemperature,
                  params->default_sampling_params->temperature);
}

// Test class for `Tool Use` functionality.
class AILanguageModelOpenLoopToolTest : public AILanguageModelTest {
 public:
  AILanguageModelOpenLoopToolTest() {
    scoped_feature_list_.InitAndEnableFeature(
        blink::features::kAIPromptAPIToolUse);
  }

 protected:
  // Override CreateSolution to use higher max tokens for `Tool Use` testing.
  optimization_guide::proto::SolutionConfig CreateSolution() override {
    auto solution = AILanguageModelTest::CreateSolution();
    // Use higher max tokens to accommodate tool declarations/responses.
    solution.mutable_feature()->mutable_input_config()->set_max_context_tokens(
        3000);
    return solution;
  }

  // Helper to create a weather tool for testing.
  blink::mojom::AILanguageModelToolDeclarationPtr CreateWeatherTool() {
    auto tool = blink::mojom::AILanguageModelToolDeclaration::New();
    tool->name = "get_weather";
    tool->description = "Get current weather for a location";

    auto schema = base::JSONReader::ReadDict(R"({
      "type": "object",
      "properties": {
        "location": {
          "type": "string",
          "description": "City name"
        }
      },
      "required": ["location"]
    })",
                                             base::JSON_PARSE_RFC);
    CHECK(schema);
    tool->input_schema = std::move(*schema);
    return tool;
  }

  blink::mojom::AILanguageModelCreateOptionsPtr
  CreateOptionsWithInitialToolCallHistory(const std::string& call_id,
                                          base::DictValue arguments,
                                          base::DictValue result) {
    auto options = blink::mojom::AILanguageModelCreateOptions::New();
    options->tools.emplace();
    options->tools->push_back(CreateWeatherTool());
    options->initial_prompts.push_back(MakePrompt(Role::kSystem, "System"));

    auto tool_call =
        MakeToolCallInput(call_id, "get_weather", std::move(arguments));
    options->initial_prompts.push_back(std::move(tool_call.front()));

    base::DictValue tool_response;
    tool_response.Set("callId", call_id);
    tool_response.Set("name", "get_weather");
    tool_response.Set("result", std::move(result));
    options->initial_prompts.push_back(blink::mojom::AILanguageModelPrompt::New(
        Role::kUser,
        ToVector(blink::mojom::AILanguageModelPromptContent::NewToolResponse(
            std::move(tool_response))),
        /*is_prefix=*/false));
    return options;
  }

  // Helper to configure simulated tool call.
  void SetupSimulatedToolCall(const std::string& call_id,
                              const std::string& tool_name,
                              const std::string& location) {
    base::DictValue args;
    args.Set("location", location);

    auto tool_call = on_device_model::mojom::ToolCall::New();
    tool_call->call_id = call_id;
    tool_call->name = tool_name;
    tool_call->arguments = std::move(args);

    std::vector<on_device_model::mojom::ToolCallPtr> simulated_calls;
    simulated_calls.push_back(std::move(tool_call));
    fake_broker_->settings().simulated_tool_calls = std::move(simulated_calls);
  }

  void SetupSimulatedToolCalls(
      std::initializer_list<std::pair<std::string, std::string>> calls) {
    std::vector<on_device_model::mojom::ToolCallPtr> simulated_calls;
    for (const auto& [call_id, tool_name] : calls) {
      auto tool_call = on_device_model::mojom::ToolCall::New();
      tool_call->call_id = call_id;
      tool_call->name = tool_name;
      simulated_calls.push_back(std::move(tool_call));
    }
    fake_broker_->settings().simulated_tool_calls = std::move(simulated_calls);
  }

  blink::mojom::AILanguageModelPromptPtr MakeToolResponsePrompt(
      const std::string& call_id,
      const std::string& name,
      std::string_view value = "ok") {
    base::DictValue tool_response;
    tool_response.Set("callId", call_id);
    tool_response.Set("name", name);
    base::DictValue result;
    result.Set("value", value);
    tool_response.Set("result", std::move(result));
    return blink::mojom::AILanguageModelPrompt::New(
        Role::kUser,
        ToVector(blink::mojom::AILanguageModelPromptContent::NewToolResponse(
            std::move(tool_response))),
        /*is_prefix=*/false);
  }

  std::vector<blink::mojom::AILanguageModelPromptPtr> MakeToolResponseInput(
      const std::string& call_id,
      const std::string& name,
      std::string_view value = "ok") {
    std::vector<blink::mojom::AILanguageModelPromptPtr> prompts;
    prompts.push_back(MakeToolResponsePrompt(call_id, name, value));
    return prompts;
  }

  blink::mojom::AILanguageModelToolDeclarationPtr CreateCalculatorTool() {
    auto tool = blink::mojom::AILanguageModelToolDeclaration::New();
    tool->name = "calculate";
    tool->description = "Perform calculations";
    auto schema = base::JSONReader::ReadDict(R"({
      "type": "object",
      "properties": {
        "expression": { "type": "string" }
      }
    })",
                                             base::JSON_PARSE_RFC);
    CHECK(schema);
    tool->input_schema = std::move(*schema);
    return tool;
  }

  // Helper to create session with tools and system prompt.
  mojo::Remote<blink::mojom::AILanguageModel>
  CreateSessionWithToolsAndSystemPrompt(
      std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools,
      const std::string& system_prompt = "You are a helpful assistant.") {
    auto options = blink::mojom::AILanguageModelCreateOptions::New();
    options->tools = std::move(tools);
    options->initial_prompts.push_back(
        MakePrompt(Role::kSystem, system_prompt));
    return CreateSession(std::move(options));
  }

  // Helper to setup tool call simulation and create session with tools.
  mojo::Remote<blink::mojom::AILanguageModel> SetupToolCallTestSession(
      const std::string& call_id,
      const std::string& location) {
    SetupSimulatedToolCall(call_id, "get_weather", location);

    std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools;
    tools.push_back(CreateWeatherTool());
    return CreateSessionWithToolsAndSystemPrompt(std::move(tools));
  }

  // Helper to disable tool call simulation.
  void DisableToolCallSimulation() {
    fake_broker_->settings().simulated_tool_calls.clear();
  }

  static constexpr char kYesOrNoSchema[] =
      R"({"type":"string","enum":["yes","no"]})";
  static constexpr char kYesNoRegex[] = "(yes|no)";

  mojo::Remote<blink::mojom::AILanguageModel> CreateWeatherSession() {
    std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools;
    tools.push_back(CreateWeatherTool());
    return CreateSessionWithToolsAndSystemPrompt(std::move(tools));
  }

  void ExpectWeatherToolAndConstraintInResponse(
      const std::string& response,
      std::string_view expected_constraint) {
    EXPECT_THAT(response, testing::HasSubstr("Hint: constrained_decoding "));
    EXPECT_THAT(response, testing::HasSubstr(base::StrCat(
                              {"Constraint: ", expected_constraint})));
    EXPECT_THAT(response, testing::HasSubstr("<tool name=get_weather>"));
  }

  void ExpectWeatherToolPromptsWithJsonSchemaAndRegex(
      blink::mojom::AILanguageModel& session) {
    ExpectWeatherToolAndConstraintInResponse(
        base::JoinString(
            Prompt(session, MakeInput("Weather json"),
                   on_device_model::mojom::ResponseConstraint::NewJsonSchema(
                       kYesOrNoSchema)),
            ""),
        base::StrCat({"json ", kYesOrNoSchema}));
    ExpectWeatherToolAndConstraintInResponse(
        base::JoinString(
            Prompt(session, MakeInput("Weather regex"),
                   on_device_model::mojom::ResponseConstraint::NewRegex(
                       kYesNoRegex)),
            ""),
        base::StrCat({"regex ", kYesNoRegex}));
  }

  base::test::ScopedFeatureList scoped_feature_list_;
};

// Test that tools are embedded in the session's initial context.
TEST_F(AILanguageModelOpenLoopToolTest, ToolsEmbeddedInSystemPrompt) {
  std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools;
  tools.push_back(CreateWeatherTool());
  auto session = CreateSessionWithToolsAndSystemPrompt(std::move(tools));

  // Verify tool declarations are passed to the on_device_model service.
  // The fake service echoes back its accumulated context, which includes tool
  // declarations formatted as "<tool name=...>".
  auto responses = Prompt(*session, MakeInput("Test"));
  ASSERT_THAT(responses, testing::SizeIs(testing::Ge(1)));

  std::string full_response = base::JoinString(responses, "");
  // Verify tool declaration content was embedded in context.
  EXPECT_THAT(full_response, testing::HasSubstr("<tool name=get_weather>"));
}

TEST_F(AILanguageModelOpenLoopToolTest, ToolCallInputHandled) {
  std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools;
  tools.push_back(CreateWeatherTool());
  auto session = CreateSessionWithToolsAndSystemPrompt(std::move(tools));

  base::DictValue options;
  options.Set("units", "celsius");
  base::ListValue days;
  days.Append("today");
  days.Append("tomorrow");

  base::DictValue arguments;
  arguments.Set("location", "Seattle");
  arguments.Set("options", std::move(options));
  arguments.Set("days", std::move(days));

  Append(*session,
         MakeToolCallInput("call_input", "get_weather", std::move(arguments)));
  std::string response = base::JoinString(
      Prompt(*session, MakeToolResponseInput("call_input", "get_weather")), "");
  EXPECT_THAT(response,
              testing::HasSubstr("<tool-call id=call_input name=get_weather"));
  EXPECT_THAT(response, testing::HasSubstr("\"location\":\"Seattle\""));
  EXPECT_THAT(response, testing::HasSubstr("\"units\":\"celsius\""));
  EXPECT_THAT(response,
              testing::HasSubstr("\"days\":[\"today\",\"tomorrow\"]"));
}

TEST_F(AILanguageModelOpenLoopToolTest, InitialToolCallHistoryPreservedInFork) {
  base::DictValue arguments;
  arguments.Set("location", "Paris");
  base::DictValue result;
  result.Set("temperature", 18);
  auto options = CreateOptionsWithInitialToolCallHistory(
      "call_history", std::move(arguments), std::move(result));

  auto session = CreateSession(std::move(options));
  auto fork = Fork(*session);
  // The fake service generates by echoing its accumulated context, allowing
  // this prompt to expose the initial history retained by the fork.
  std::string response =
      base::JoinString(Prompt(*fork, MakeInput("Continue")), "");
  EXPECT_THAT(response, testing::HasSubstr(
                            "<tool-call id=call_history name=get_weather"));
  EXPECT_THAT(response, testing::HasSubstr(
                            "<tool-response id=call_history name=get_weather"));
  EXPECT_THAT(response, testing::HasSubstr("\"temperature\":18"));
}

TEST_F(AILanguageModelOpenLoopToolTest, InstanceInfoAdvertisesToolInputTypes) {
  auto options = blink::mojom::AILanguageModelCreateOptions::New();
  options->tools.emplace();
  options->tools->push_back(CreateWeatherTool());

  TestCreateLanguageModelClient client;
  GetAIManagerRemote()->CreateLanguageModel(client.BindNewPipeAndPassRemote(),
                                            std::move(options),
                                            /*monitor=*/mojo::NullRemote());
  auto result = client.result().Take();
  ASSERT_OK(result);
  ASSERT_TRUE(result.value().info->input_types);
  EXPECT_THAT(*result.value().info->input_types,
              testing::UnorderedElementsAre(
                  blink::mojom::AILanguageModelPromptType::kText,
                  blink::mojom::AILanguageModelPromptType::kToolCall,
                  blink::mojom::AILanguageModelPromptType::kToolResponse));
  ASSERT_TRUE(result.value().info->output_types);
  EXPECT_THAT(*result.value().info->output_types,
              testing::UnorderedElementsAre(
                  blink::mojom::AILanguageModelPromptType::kText,
                  blink::mojom::AILanguageModelPromptType::kToolCall));
}

TEST_F(AILanguageModelOpenLoopToolTest, RejectMalformedToolCallInput) {
  std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools;
  tools.push_back(CreateWeatherTool());
  auto session = CreateSessionWithToolsAndSystemPrompt(std::move(tools));

  base::DictValue tool_call;
  tool_call.Set("callId", "call_missing_arguments");
  tool_call.Set("name", "get_weather");

  AITestUtils::TestStreamingResponder responder;
  session->Prompt(MakeToolCallInput(std::move(tool_call)),
                  /*constraint=*/nullptr, /*thinking_effort=*/std::nullopt,
                  responder.BindRemote());
  EXPECT_FALSE(responder.WaitForCompletion());
  EXPECT_EQ(responder.error_status(),
            blink::mojom::ModelStreamingResponseStatus::kErrorInvalidRequest);
}

TEST_F(AILanguageModelOpenLoopToolTest, RejectToolCallWithoutCapability) {
  // A session without tool declarations does not have the tool use capability.
  auto session = CreateSession();
  base::DictValue arguments;
  arguments.Set("location", "Seattle");

  AITestUtils::TestStreamingResponder responder;
  session->Prompt(MakeToolCallInput("call_without_tool", "get_weather",
                                    std::move(arguments)),
                  /*constraint=*/nullptr, /*thinking_effort=*/std::nullopt,
                  responder.BindRemote());
  EXPECT_FALSE(responder.WaitForCompletion());
  EXPECT_EQ(responder.error_status(),
            blink::mojom::ModelStreamingResponseStatus::kErrorInvalidRequest);
}

// Test that empty tools array doesn't break session creation or prompting.
TEST_F(AILanguageModelOpenLoopToolTest, EmptyToolsArrayHandled) {
  std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> empty_tools;
  auto session = CreateSessionWithToolsAndSystemPrompt(std::move(empty_tools));

  // Session should work normally with empty tools array.
  auto responses = Prompt(*session, MakeInput("Hello"));
  ASSERT_THAT(responses, testing::SizeIs(testing::Ge(1)));

  // Verify the prompt was echoed back (no tool declarations should appear).
  std::string full_response = base::JoinString(responses, "");
  EXPECT_THAT(full_response, testing::HasSubstr("Hello"));
  EXPECT_THAT(full_response, testing::Not(testing::HasSubstr("<tool name=")));
}

// Test that tools without a system prompt are embedded in a synthetic system
// prompt.
TEST_F(AILanguageModelOpenLoopToolTest, ToolsEmbeddedWithoutSystemPrompt) {
  auto options = blink::mojom::AILanguageModelCreateOptions::New();
  std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools;
  tools.push_back(CreateWeatherTool());
  options->tools = std::move(tools);
  // No initial_prompts (no system prompt).
  auto session = CreateSession(std::move(options));

  auto responses = Prompt(*session, MakeInput("Test"));
  ASSERT_THAT(responses, testing::SizeIs(testing::Ge(1)));

  // Tool declarations should appear in the echo from a synthetic system prompt.
  std::string full_response = base::JoinString(responses, "");
  EXPECT_THAT(full_response, testing::HasSubstr("<tool name="));
}

// Test that multiple tools are properly embedded in system prompt.
TEST_F(AILanguageModelOpenLoopToolTest, MultipleToolsSupported) {
  std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools;
  tools.push_back(CreateWeatherTool());

  // Add a calculator tool.
  auto calc_tool = blink::mojom::AILanguageModelToolDeclaration::New();
  calc_tool->name = "calculate";
  calc_tool->description = "Perform calculations";
  auto calc_schema = base::JSONReader::ReadDict(R"({
    "type": "object",
    "properties": {
      "expression": {
        "type": "string",
        "description": "Math expression"
      }
    },
    "required": ["expression"]
  })",
                                                base::JSON_PARSE_RFC);
  ASSERT_TRUE(calc_schema);
  calc_tool->input_schema = std::move(*calc_schema);
  tools.push_back(std::move(calc_tool));

  auto session = CreateSessionWithToolsAndSystemPrompt(std::move(tools));

  // Verify both tool declarations are passed to the on_device_model service.
  auto responses = Prompt(*session, MakeInput("Test"));
  ASSERT_THAT(responses, testing::SizeIs(testing::Ge(1)));

  std::string full_response = base::JoinString(responses, "");
  // Verify tool declarations were embedded in the context.
  EXPECT_THAT(full_response, testing::HasSubstr("<tool name=get_weather>"));
  EXPECT_THAT(full_response, testing::HasSubstr("<tool name=calculate>"));
}

// Test that OnToolCalls from the on_device_model service side is forwarded to
// Blink responder.
TEST_F(AILanguageModelOpenLoopToolTest, OnToolCallsForwardedToBlink) {
  auto session = SetupToolCallTestSession("call_123", "Seattle");

  // Execute prompt and verify tool calls are received.
  AITestUtils::TestStreamingResponder responder;
  session->Prompt(MakeInput("What's the weather?"), /*constraint=*/nullptr,
                  /*thinking_effort=*/std::nullopt, responder.BindRemote());

  // Wait for tool calls to be forwarded.
  EXPECT_TRUE(responder.WaitForToolCalls());
  ASSERT_EQ(responder.tool_calls().size(), 1u);
  EXPECT_EQ(responder.tool_calls()[0]->call_id, "call_123");
  EXPECT_EQ(responder.tool_calls()[0]->name, "get_weather");
}

// Test that tool response is handled.
TEST_F(AILanguageModelOpenLoopToolTest, ToolResponseHandled) {
  auto session = SetupToolCallTestSession("call_456", "Tokyo");

  // Get tool call.
  AITestUtils::TestStreamingResponder responder1;
  session->Prompt(MakeInput("Weather in Tokyo?"), /*constraint=*/nullptr,
                  /*thinking_effort=*/std::nullopt, responder1.BindRemote());
  EXPECT_TRUE(responder1.WaitForToolCalls());

  // Disable tool simulation.
  DisableToolCallSimulation();

  // Send structured tool response with nested objects/arrays.
  base::DictValue tool_response_dict;
  tool_response_dict.Set("callId", "call_456");
  tool_response_dict.Set("name", "get_weather");

  base::DictValue result;
  result.Set("temperature", 28);
  result.Set("condition", "Rainy");
  result.Set("humidity", 85);

  base::ListValue forecast;
  base::DictValue day1;
  day1.Set("day", "today");
  day1.Set("high", 30);
  day1.Set("low", 25);
  forecast.Append(std::move(day1));

  base::DictValue day2;
  day2.Set("day", "tomorrow");
  day2.Set("high", 32);
  day2.Set("low", 27);
  forecast.Append(std::move(day2));

  result.Set("forecast", std::move(forecast));

  base::ListValue alerts;
  alerts.Append("Heavy rain warning");
  result.Set("alerts", std::move(alerts));

  tool_response_dict.Set("result", std::move(result));

  // Create prompt with tool response as structured content with kUser role.
  std::vector<blink::mojom::AILanguageModelPromptPtr> tool_response_prompts;
  auto prompt = blink::mojom::AILanguageModelPrompt::New();
  prompt->role = blink::mojom::AILanguageModelPromptRole::kUser;
  prompt->content.push_back(
      blink::mojom::AILanguageModelPromptContent::NewToolResponse(
          std::move(tool_response_dict)));
  tool_response_prompts.push_back(std::move(prompt));

  // Verify model receives and processes structured data.
  AITestUtils::TestStreamingResponder responder2;
  session->Prompt(std::move(tool_response_prompts), /*constraint=*/nullptr,
                  /*thinking_effort=*/std::nullopt, responder2.BindRemote());
  EXPECT_TRUE(responder2.WaitForCompletion());

  std::string response = base::JoinString(responder2.responses(), "");
  // The fake service echoes back its accumulated context. The context includes
  // the ToolResponse formatted by fake_service.cc's OnDeviceInputToString().
  // Verify that tool response was properly formatted.
  EXPECT_THAT(response, testing::HasSubstr(
                            "<tool-response id=call_456 name=get_weather"));
  // Verify the result JSON was serialized and included.
  EXPECT_THAT(response, testing::HasSubstr("\"temperature\":28"));
  EXPECT_THAT(response, testing::HasSubstr("\"condition\":\"Rainy\""));
  EXPECT_THAT(response, testing::HasSubstr("\"humidity\":85"));
  // Verify nested arrays in the result JSON.
  EXPECT_THAT(response, testing::HasSubstr("\"forecast\":["));
  EXPECT_THAT(response, testing::HasSubstr("\"day\":\"today\""));
  EXPECT_THAT(response, testing::HasSubstr("\"day\":\"tomorrow\""));
  EXPECT_THAT(response, testing::HasSubstr("\"high\":30"));
  EXPECT_THAT(response, testing::HasSubstr("\"high\":32"));
  // Verify alerts array.
  EXPECT_THAT(response,
              testing::HasSubstr("\"alerts\":[\"Heavy rain warning\"]"));
}

// Test that tool response with error is handled.
TEST_F(AILanguageModelOpenLoopToolTest, ToolResponseWithError) {
  auto session = SetupToolCallTestSession("call_789", "InvalidCity");

  // Get tool call.
  AITestUtils::TestStreamingResponder responder1;
  session->Prompt(MakeInput("Weather in InvalidCity?"), /*constraint=*/nullptr,
                  /*thinking_effort=*/std::nullopt, responder1.BindRemote());
  EXPECT_TRUE(responder1.WaitForToolCalls());

  // Disable simulation.
  DisableToolCallSimulation();

  // Send tool error response.
  base::DictValue error_response_dict;
  error_response_dict.Set("callId", "call_789");
  error_response_dict.Set("name", "get_weather");
  error_response_dict.Set("errorMessage",
                          "Unable to find weather data for InvalidCity");

  std::vector<blink::mojom::AILanguageModelPromptPtr> error_prompts;
  auto prompt = blink::mojom::AILanguageModelPrompt::New();
  prompt->role = blink::mojom::AILanguageModelPromptRole::kUser;
  prompt->content.push_back(
      blink::mojom::AILanguageModelPromptContent::NewToolResponse(
          std::move(error_response_dict)));
  error_prompts.push_back(std::move(prompt));

  // Verify model handles error gracefully.
  AITestUtils::TestStreamingResponder responder2;
  session->Prompt(std::move(error_prompts), /*constraint=*/nullptr,
                  /*thinking_effort=*/std::nullopt, responder2.BindRemote());
  EXPECT_TRUE(responder2.WaitForCompletion());

  std::string response = base::JoinString(responder2.responses(), "");
  // The fake service echoes back its accumulated context. The context includes
  // the ToolResponse formatted by fake_service.cc's OnDeviceInputToString().
  // Verify that tool response error was properly formatted.
  EXPECT_THAT(response, testing::HasSubstr(
                            "<tool-response id=call_789 name=get_weather"));
  // Verify error message was included (not result JSON).
  EXPECT_THAT(response,
              testing::HasSubstr(
                  "error=\"Unable to find weather data for InvalidCity\""));
  EXPECT_THAT(response, testing::Not(testing::HasSubstr("result=")));
}

// Test complete open-loop tool call flow.
TEST_F(AILanguageModelOpenLoopToolTest, CompleteOpenLoopToolCallFlow) {
  // ========== STEP 1: Setup tool call simulation ==========
  auto session = SetupToolCallTestSession("call_123", "Seattle");

  // ========== STEP 2: Send initial prompt, receive tool call ==========
  AITestUtils::TestStreamingResponder responder1;
  session->Prompt(MakeInput("What's the weather in Seattle?"),
                  /*constraint=*/nullptr, /*thinking_effort=*/std::nullopt,
                  responder1.BindRemote());

  EXPECT_TRUE(responder1.WaitForToolCalls());
  ASSERT_EQ(responder1.tool_calls().size(), 1u);
  EXPECT_EQ(responder1.tool_calls()[0]->call_id, "call_123");
  EXPECT_EQ(responder1.tool_calls()[0]->name, "get_weather");

  // Tool call arguments should match what we expect.
  const std::string* location =
      responder1.tool_calls()[0]->arguments.FindString("location");
  ASSERT_TRUE(location);
  EXPECT_EQ(*location, "Seattle");

  // ========== STEP 3: Disable tool simulation for next prompt ==========
  // Important! Otherwise the model will trigger tools again.
  DisableToolCallSimulation();

  // ========== STEP 4: Create and send tool response as new prompt ==========
  // Compose the result for ToolResponse.
  base::DictValue tool_result_dict;
  tool_result_dict.Set("callId", "call_123");
  tool_result_dict.Set("name", "get_weather");

  base::DictValue result;
  result.Set("temperature", 72);
  result.Set("condition", "Sunny");
  result.Set("location", "Seattle");
  tool_result_dict.Set("result", std::move(result));

  std::vector<blink::mojom::AILanguageModelPromptPtr> tool_result_prompts;
  auto tool_prompt = blink::mojom::AILanguageModelPrompt::New();
  tool_prompt->role = blink::mojom::AILanguageModelPromptRole::kUser;
  tool_prompt->content.push_back(
      blink::mojom::AILanguageModelPromptContent::NewToolResponse(
          std::move(tool_result_dict)));
  tool_result_prompts.push_back(std::move(tool_prompt));

  // ========== STEP 5: Send tool result and verify final response ==========
  AITestUtils::TestStreamingResponder responder2;
  session->Prompt(std::move(tool_result_prompts), /*constraint=*/nullptr,
                  /*thinking_effort=*/std::nullopt, responder2.BindRemote());

  // Should receive completion, NOT another tool call.
  EXPECT_TRUE(responder2.WaitForCompletion());
  EXPECT_EQ(responder2.tool_calls().size(), 0u);  // No more tool calls.

  // ========== STEP 6: Verify final response uses tool result ==========
  ASSERT_GT(responder2.responses().size(), 0u);
  std::string final_response = base::JoinString(responder2.responses(), "");

  // The fake service echoes back its accumulated context. The context includes
  // the ToolResponse formatted by fake_service.cc's OnDeviceInputToString().
  // Verify that tool response was properly formatted.
  EXPECT_THAT(
      final_response,
      testing::HasSubstr("<tool-response id=call_123 name=get_weather"));
  // Verify the result JSON was serialized and included.
  EXPECT_THAT(final_response, testing::HasSubstr("\"temperature\":72"));
  EXPECT_THAT(final_response, testing::HasSubstr("\"condition\":\"Sunny\""));
  EXPECT_THAT(final_response, testing::HasSubstr("\"location\":\"Seattle\""));
}

TEST_F(AILanguageModelOpenLoopToolTest,
       GeneratedToolCallHistoryPreservedAfterOverflow) {
  fake_broker_->settings().set_execute_result({"hi"});
  std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools;
  tools.push_back(CreateWeatherTool());
  auto session = CreateSessionWithToolsAndSystemPrompt(std::move(tools));

  // Fill most of the context with an exchange that can be evicted.
  EXPECT_THAT(Prompt(*session, MakeInput(std::string(2400, 'a'))),
              ElementsAre("hi"));

  // Generate a structured tool call and append its matching response.
  SetupSimulatedToolCall("call_overflow", "get_weather", "Seattle");
  AITestUtils::TestStreamingResponder tool_call_responder;
  session->Prompt(MakeInput("What's the weather in Seattle?"),
                  /*constraint=*/nullptr, /*thinking_effort=*/std::nullopt,
                  tool_call_responder.BindRemote());
  EXPECT_TRUE(tool_call_responder.WaitForToolCalls());
  EXPECT_TRUE(tool_call_responder.WaitForCompletion());

  DisableToolCallSimulation();
  base::DictValue tool_response;
  tool_response.Set("callId", "call_overflow");
  tool_response.Set("name", "get_weather");
  base::DictValue result;
  result.Set("temperature", 72);
  tool_response.Set("result", std::move(result));
  std::vector<blink::mojom::AILanguageModelPromptPtr> tool_response_prompts;
  tool_response_prompts.push_back(blink::mojom::AILanguageModelPrompt::New(
      Role::kUser,
      ToVector(blink::mojom::AILanguageModelPromptContent::NewToolResponse(
          std::move(tool_response))),
      /*is_prefix=*/false));
  EXPECT_THAT(Prompt(*session, std::move(tool_response_prompts)),
              ElementsAre("hi"));

  // Force the older exchange out and rebuild the retained session history.
  fake_broker_->settings().set_execute_result({});
  std::string overflow_prompt(600, 'b');
  AITestUtils::TestStreamingResponder overflow_responder;
  session->Append(MakeInput(overflow_prompt), overflow_responder.BindRemote());
  overflow_responder.WaitForContextOverflow();
  EXPECT_TRUE(overflow_responder.WaitForCompletion());

  // Echo the rebuilt context to verify both structured pieces were replayed.
  AITestUtils::TestStreamingResponder replay_responder;
  session->Prompt(MakeInput("Continue"), /*constraint=*/nullptr,
                  /*thinking_effort=*/std::nullopt,
                  replay_responder.BindRemote());
  EXPECT_TRUE(replay_responder.WaitForCompletion());
  std::string response = base::JoinString(replay_responder.responses(), "");
  EXPECT_THAT(response, testing::HasSubstr(
                            "<tool-call id=call_overflow name=get_weather"));
  EXPECT_THAT(
      response,
      testing::HasSubstr("<tool-response id=call_overflow name=get_weather"));
}

// Test that cloned sessions preserve tools and tool call functionality.
TEST_F(AILanguageModelOpenLoopToolTest, ClonedSessionPreservesTools) {
  // ========== STEP 1: Create original session with tools ==========
  SetupSimulatedToolCall("call_clone_001", "get_weather", "Paris");

  std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools;
  tools.push_back(CreateWeatherTool());
  auto session = CreateSessionWithToolsAndSystemPrompt(std::move(tools));

  // ========== STEP 2: Send prompt to original session ==========
  AITestUtils::TestStreamingResponder responder1;
  session->Prompt(MakeInput("What's the weather in Paris?"),
                  /*constraint=*/nullptr, /*thinking_effort=*/std::nullopt,
                  responder1.BindRemote());
  EXPECT_TRUE(responder1.WaitForToolCalls());
  ASSERT_EQ(responder1.tool_calls().size(), 1u);
  EXPECT_EQ(responder1.tool_calls()[0]->call_id, "call_clone_001");
  EXPECT_EQ(responder1.tool_calls()[0]->name, "get_weather");
  EXPECT_TRUE(responder1.WaitForCompletion());

  // Answer the pending tool call before cloning so the forked session is ready
  // to accept a new prompt.
  DisableToolCallSimulation();
  Append(*session, MakeToolResponseInput("call_clone_001", "get_weather"));

  // ========== STEP 3: Clone the session ==========
  mojo::Remote<blink::mojom::AILanguageModel> cloned_session = Fork(*session);

  // ========== STEP 4: Verify tool calls work in cloned session ==========
  // Configure new tool call for cloned session.
  SetupSimulatedToolCall("call_clone_002", "get_weather", "London");

  AITestUtils::TestStreamingResponder responder2;
  cloned_session->Prompt(MakeInput("What's the weather in London?"),
                         /*constraint=*/nullptr,
                         /*thinking_effort=*/std::nullopt,
                         responder2.BindRemote());
  EXPECT_TRUE(responder2.WaitForToolCalls());
  ASSERT_EQ(responder2.tool_calls().size(), 1u);
  EXPECT_EQ(responder2.tool_calls()[0]->call_id, "call_clone_002");
  EXPECT_EQ(responder2.tool_calls()[0]->name, "get_weather");

  // ========== STEP 5: Verify tool responses work in cloned session ==========
  // Disable tool simulation.
  DisableToolCallSimulation();

  // Send tool response to cloned session.
  base::DictValue tool_response_dict;
  tool_response_dict.Set("callId", "call_clone_002");
  tool_response_dict.Set("name", "get_weather");

  base::DictValue result;
  result.Set("temperature", 18);
  result.Set("condition", "Cloudy");
  tool_response_dict.Set("result", std::move(result));

  std::vector<blink::mojom::AILanguageModelPromptPtr> tool_result_prompts;
  auto tool_prompt = blink::mojom::AILanguageModelPrompt::New();
  tool_prompt->role = blink::mojom::AILanguageModelPromptRole::kUser;
  tool_prompt->content.push_back(
      blink::mojom::AILanguageModelPromptContent::NewToolResponse(
          std::move(tool_response_dict)));
  tool_result_prompts.push_back(std::move(tool_prompt));

  AITestUtils::TestStreamingResponder responder3;
  cloned_session->Prompt(std::move(tool_result_prompts),
                         /*constraint=*/nullptr,
                         /*thinking_effort=*/std::nullopt,
                         responder3.BindRemote());
  EXPECT_TRUE(responder3.WaitForCompletion());

  // Verify tool response was properly formatted in cloned session.
  std::string final_response = base::JoinString(responder3.responses(), "");
  EXPECT_THAT(
      final_response,
      testing::HasSubstr("<tool-response id=call_clone_002 name=get_weather"));
  EXPECT_THAT(final_response, testing::HasSubstr("\"temperature\":18"));
  EXPECT_THAT(final_response, testing::HasSubstr("\"condition\":\"Cloudy\""));
}

// Verify that CanCreate and Create correctly handle the disabled tool use flag.
TEST_F(AILanguageModelOpenLoopToolTest, RejectCreateWithFlagDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      blink::features::kAIPromptAPIToolUse);

  auto tools_options = blink::mojom::AILanguageModelCreateOptions::New();
  tools_options->tools.emplace();
  tools_options->tools->push_back(CreateWeatherTool());

  auto expected_output_options =
      blink::mojom::AILanguageModelCreateOptions::New();
  auto expected_tool_call = blink::mojom::AILanguageModelExpected::New();
  expected_tool_call->type = blink::mojom::AILanguageModelPromptType::kToolCall;
  expected_output_options->expected_outputs.emplace();
  expected_output_options->expected_outputs->push_back(
      std::move(expected_tool_call));

  std::pair<const char*, blink::mojom::AILanguageModelCreateOptionsPtr>
      test_cases[] = {
          {"tools", std::move(tools_options)},
          {"expected_tool_call_output", std::move(expected_output_options)},
      };
  for (auto& [name, options] : test_cases) {
    SCOPED_TRACE(name);
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    GetAIManagerInterface()->CanCreateLanguageModel(options.Clone(),
                                                    future.GetCallback());
    EXPECT_EQ(future.Get(), blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableModelAdaptationNotAvailable);

    TestCreateLanguageModelClient client;
    GetAIManagerRemote()->CreateLanguageModel(client.BindNewPipeAndPassRemote(),
                                              std::move(options),
                                              /*monitor=*/mojo::NullRemote());
    auto result = client.result().Take();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().error,
              blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
  }
}

TEST_F(AILanguageModelOpenLoopToolTest, RejectInvalidToolCallRole) {
  auto make_invalid_tool_call = [](Role role) {
    base::DictValue arguments;
    arguments.Set("location", "TestCity");
    auto prompts =
        MakeToolCallInput("call_bad_role", "get_weather", std::move(arguments));
    prompts.front()->role = role;
    return prompts;
  };

  for (Role role : {Role::kUser, Role::kSystem}) {
    SCOPED_TRACE(testing::Message() << role);
    {
      auto options = blink::mojom::AILanguageModelCreateOptions::New();
      options->tools.emplace();
      options->tools->push_back(CreateWeatherTool());
      options->initial_prompts = make_invalid_tool_call(role);
      TestCreateLanguageModelClient client;
      mojo::test::BadMessageObserver observer;
      GetAIManagerRemote()->CreateLanguageModel(
          client.BindNewPipeAndPassRemote(), std::move(options),
          /*monitor=*/mojo::NullRemote());
      EXPECT_EQ(observer.WaitForBadMessage(),
                "Tool calls must use the assistant role.");
    }
    {
      auto session = CreateWeatherSession();
      AITestUtils::TestStreamingResponder responder;
      mojo::test::BadMessageObserver observer;
      session->Prompt(make_invalid_tool_call(role), /*constraint=*/nullptr,
                      /*thinking_effort=*/std::nullopt, responder.BindRemote());
      EXPECT_EQ(observer.WaitForBadMessage(),
                "Tool calls must use the assistant role.");
    }
    {
      auto session = CreateWeatherSession();
      AITestUtils::TestStreamingResponder responder;
      mojo::test::BadMessageObserver observer;
      session->Append(make_invalid_tool_call(role), responder.BindRemote());
      EXPECT_EQ(observer.WaitForBadMessage(),
                "Tool calls must use the assistant role.");
    }
    {
      auto session = CreateWeatherSession();
      mojo::test::BadMessageObserver observer;
      session->MeasureInputUsage(make_invalid_tool_call(role),
                                 base::DoNothing());
      EXPECT_EQ(observer.WaitForBadMessage(),
                "Tool calls must use the assistant role.");
    }
  }

  // Verify a queued Prompt reports a bad message synchronously during dispatch.
  fake_broker_->settings().set_execute_delay(base::Minutes(1));
  auto session = CreateWeatherSession();
  AITestUtils::TestStreamingResponder first_responder;
  session->Prompt(MakeInput("first"), /*constraint=*/nullptr,
                  /*thinking_effort=*/std::nullopt,
                  first_responder.BindRemote());
  session.FlushForTesting();
  AITestUtils::TestStreamingResponder second_responder;
  mojo::test::BadMessageObserver observer;
  session->Prompt(make_invalid_tool_call(Role::kUser), /*constraint=*/nullptr,
                  /*thinking_effort=*/std::nullopt,
                  second_responder.BindRemote());
  EXPECT_EQ(observer.WaitForBadMessage(),
            "Tool calls must use the assistant role.");
  fake_broker_->settings().set_execute_delay(base::TimeDelta());
}

TEST_F(AILanguageModelOpenLoopToolTest, RejectInvalidToolResponseRole) {
  auto make_invalid_tool_response = [](Role role) {
    base::DictValue tool_response;
    tool_response.Set("callId", "call_bad_role");
    tool_response.Set("name", "get_weather");
    base::DictValue result;
    result.Set("temperature", 72);
    tool_response.Set("result", std::move(result));
    std::vector<blink::mojom::AILanguageModelPromptPtr> prompts;
    prompts.push_back(blink::mojom::AILanguageModelPrompt::New(
        role,
        ToVector(blink::mojom::AILanguageModelPromptContent::NewToolResponse(
            std::move(tool_response))),
        /*is_prefix=*/false));
    return prompts;
  };

  for (Role role : {Role::kAssistant, Role::kSystem}) {
    SCOPED_TRACE(testing::Message() << role);
    {
      auto options = blink::mojom::AILanguageModelCreateOptions::New();
      options->tools.emplace();
      options->tools->push_back(CreateWeatherTool());
      options->initial_prompts = make_invalid_tool_response(role);
      TestCreateLanguageModelClient client;
      mojo::test::BadMessageObserver observer;
      GetAIManagerRemote()->CreateLanguageModel(
          client.BindNewPipeAndPassRemote(), std::move(options),
          /*monitor=*/mojo::NullRemote());
      EXPECT_EQ(observer.WaitForBadMessage(),
                "Tool responses must use the user role.");
    }
    {
      auto session = CreateWeatherSession();
      AITestUtils::TestStreamingResponder responder;
      mojo::test::BadMessageObserver observer;
      session->Prompt(make_invalid_tool_response(role), /*constraint=*/nullptr,
                      /*thinking_effort=*/std::nullopt, responder.BindRemote());
      EXPECT_EQ(observer.WaitForBadMessage(),
                "Tool responses must use the user role.");
    }
    {
      auto session = CreateWeatherSession();
      AITestUtils::TestStreamingResponder responder;
      mojo::test::BadMessageObserver observer;
      session->Append(make_invalid_tool_response(role), responder.BindRemote());
      EXPECT_EQ(observer.WaitForBadMessage(),
                "Tool responses must use the user role.");
    }
    {
      auto session = CreateWeatherSession();
      mojo::test::BadMessageObserver observer;
      session->MeasureInputUsage(make_invalid_tool_response(role),
                                 base::DoNothing());
      EXPECT_EQ(observer.WaitForBadMessage(),
                "Tool responses must use the user role.");
    }
  }

  // Verify a queued Append reports a bad message synchronously during dispatch.
  fake_broker_->settings().set_execute_delay(base::Minutes(1));
  auto session = CreateWeatherSession();
  AITestUtils::TestStreamingResponder first_responder;
  session->Prompt(MakeInput("first"), /*constraint=*/nullptr,
                  /*thinking_effort=*/std::nullopt,
                  first_responder.BindRemote());
  session.FlushForTesting();
  AITestUtils::TestStreamingResponder second_responder;
  mojo::test::BadMessageObserver observer;
  session->Append(make_invalid_tool_response(Role::kAssistant),
                  second_responder.BindRemote());
  EXPECT_EQ(observer.WaitForBadMessage(),
            "Tool responses must use the user role.");
  fake_broker_->settings().set_execute_delay(base::TimeDelta());
}

// Ensure Prompt rejects tool responses on sessions without the tool capability.
TEST_F(AILanguageModelOpenLoopToolTest, RejectToolResponseWithoutCapability) {
  auto session = CreateSession();
  base::DictValue tool_response_dict;
  tool_response_dict.Set("callId", "c0");
  tool_response_dict.Set("name", "no_such_tool");
  base::DictValue result;
  result.Set("arbitrary_field", "arbitrary_value");
  tool_response_dict.Set("result", std::move(result));

  std::vector<blink::mojom::AILanguageModelPromptPtr> prompts;
  auto prompt = blink::mojom::AILanguageModelPrompt::New();
  prompt->role = Role::kUser;
  prompt->content.push_back(
      blink::mojom::AILanguageModelPromptContent::NewToolResponse(
          std::move(tool_response_dict)));
  prompts.push_back(std::move(prompt));

  AITestUtils::TestStreamingResponder responder;
  session->Prompt(std::move(prompts), /*constraint=*/nullptr,
                  /*thinking_effort=*/std::nullopt, responder.BindRemote());
  ASSERT_FALSE(responder.WaitForCompletion());
  EXPECT_EQ(responder.error_status(),
            blink::mojom::ModelStreamingResponseStatus::kErrorInvalidRequest);
}

// Verify tool schemas with property names colliding with JSON Schema keywords
// (including nested `items.properties`) survive `AILanguageModel` to
// `FakeOnDeviceSession`.
TEST_F(AILanguageModelOpenLoopToolTest,
       ToolSchemaWithJsonSchemaKeywordsSurvivesToService) {
  auto schema = base::JSONReader::ReadDict(R"({
    "type": "object",
    "properties": {
      "type": {
        "type": "string",
        "description": "Record kind",
        "nullable": true
      },
      "description": {
        "type": "string",
        "description": "Summary text"
      },
      "properties": {
        "type": "object",
        "properties": {
          "required": {
            "type": "boolean"
          },
          "nullable": {
            "type": "boolean"
          }
        },
        "required": ["required"]
      },
      "required": {
        "type": "array",
        "items": {
          "type": "object",
          "properties": {
            "type": {
              "type": "string"
            },
            "description": {
              "type": "string"
            },
            "properties": {
              "type": "string",
              "nullable": true
            },
            "required": {
              "type": "boolean"
            },
            "nullable": {
              "type": "boolean"
            }
          },
          "required": ["type", "description"]
        }
      },
      "nullable": {
        "type": "boolean"
      }
    },
    "required": ["type", "description", "properties", "required", "nullable"]
  })",
                                           base::JSON_PARSE_RFC);
  ASSERT_TRUE(schema);
  base::DictValue expected_schema = schema->Clone();

  auto tool = blink::mojom::AILanguageModelToolDeclaration::New();
  tool->name = "describe_schema";
  tool->description = "Inspect JSON schema fields";
  tool->input_schema = std::move(*schema);

  std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools;
  tools.push_back(std::move(tool));
  auto session = CreateSessionWithToolsAndSystemPrompt(std::move(tools));

  std::string response =
      base::JoinString(Prompt(*session, MakeInput("Test")), "");
  EXPECT_THAT(response, testing::HasSubstr("<tool name=describe_schema>"));

  const auto& recorded_decls =
      fake_broker_->settings().recorded_tool_declarations;
  ASSERT_EQ(recorded_decls.size(), 1u);
  const auto& recorded_decl = *recorded_decls[0];
  EXPECT_EQ(recorded_decl.name, "describe_schema");
  EXPECT_EQ(recorded_decl.description, "Inspect JSON schema fields");
  EXPECT_EQ(recorded_decl.input_schema, expected_schema);

  const base::DictValue* items_properties =
      recorded_decl.input_schema.FindDictByDottedPath(
          "properties.required.items.properties");
  ASSERT_TRUE(items_properties);
  EXPECT_TRUE(items_properties->contains("type"));
  EXPECT_TRUE(items_properties->contains("description"));
  EXPECT_TRUE(items_properties->contains("properties"));
  EXPECT_TRUE(items_properties->contains("required"));
  EXPECT_TRUE(items_properties->contains("nullable"));
}

TEST_F(AILanguageModelOpenLoopToolTest,
       RejectInvalidToolDeclarationsInCreateLanguageModel) {
  auto make_valid_schema = []() {
    base::DictValue schema;
    schema.Set("type", "object");
    return schema;
  };
  auto make_tool = [&](std::string name, std::string description,
                       base::DictValue schema) {
    auto tool = blink::mojom::AILanguageModelToolDeclaration::New();
    tool->name = std::move(name);
    tool->description = std::move(description);
    tool->input_schema = std::move(schema);
    return tool;
  };
  auto expect_bad_message =
      [&](std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools,
          std::string_view expected_substr) {
        auto options = blink::mojom::AILanguageModelCreateOptions::New();
        options->tools = std::move(tools);
        TestCreateLanguageModelClient client;
        mojo::test::BadMessageObserver observer;
        GetAIManagerRemote()->CreateLanguageModel(
            client.BindNewPipeAndPassRemote(), std::move(options),
            /*monitor=*/mojo::NullRemote());
        EXPECT_THAT(observer.WaitForBadMessage(),
                    testing::HasSubstr(expected_substr));
      };

  // Invalid tool names (empty, leading digit, space, control token, >64B).
  {
    std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools;
    tools.push_back(make_tool("", "Desc", make_valid_schema()));
    expect_bad_message(std::move(tools), "must not be empty");
  }
  for (const std::string& bad_name : {
           std::string("1bad"),
           std::string("bad name"),
           std::string("foo<|turn|>bar"),
           std::string(on_device_model::kMaxToolNameLength + 1, 'a'),
       }) {
    SCOPED_TRACE(bad_name);
    std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools;
    tools.push_back(make_tool(bad_name, "Desc", make_valid_schema()));
    expect_bad_message(std::move(tools), "Tool name");
  }

  // Duplicate tool names.
  {
    std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools;
    tools.push_back(make_tool("dup_tool", "Desc 1", make_valid_schema()));
    tools.push_back(make_tool("dup_tool", "Desc 2", make_valid_schema()));
    expect_bad_message(std::move(tools), "Duplicate tool name");
  }

  // Empty description and description exceeding limit.
  {
    std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools;
    tools.push_back(make_tool("empty_desc", "", make_valid_schema()));
    expect_bad_message(std::move(tools), "description cannot be empty");
  }
  {
    std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools;
    tools.push_back(make_tool(
        "long_desc",
        std::string(on_device_model::kMaxToolDescriptionLength + 1, 'd'),
        make_valid_schema()));
    expect_bad_message(std::move(tools), "Tool description exceeds maximum");
  }

  // Missing or non-"object" `inputSchema.type`.
  {
    std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools;
    tools.push_back(make_tool("no_type", "Desc", base::DictValue()));
    expect_bad_message(std::move(tools), "'type' must be 'object'");
  }
  {
    base::DictValue schema;
    schema.Set("type", "string");
    std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools;
    tools.push_back(make_tool("wrong_type", "Desc", std::move(schema)));
    expect_bad_message(std::move(tools), "'type' must be 'object'");
  }

  // Tool count exceeding kMaxToolCount.
  {
    std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools;
    for (size_t i = 0; i <= on_device_model::kMaxToolCount; ++i) {
      tools.push_back(make_tool("tool_" + base::NumberToString(i), "Desc",
                                make_valid_schema()));
    }
    expect_bad_message(std::move(tools), "Tool count exceeds maximum");
  }

  // Excessive schema depth (> kMaxToolSchemaDepth).
  {
    base::Value deep(1);
    for (size_t i = 0; i < on_device_model::kMaxToolSchemaDepth; ++i) {
      base::ListValue list;
      list.Append(std::move(deep));
      deep = base::Value(std::move(list));
    }
    base::DictValue schema = make_valid_schema();
    schema.Set("examples", std::move(deep));
    std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools;
    tools.push_back(make_tool("deep_tool", "Desc", std::move(schema)));
    expect_bad_message(std::move(tools), "maximum nesting depth");
  }

  // Invalid property name and excessive per-object / session property counts.
  {
    base::DictValue props;
    props.Set("bad prop", base::DictValue());
    base::DictValue schema = make_valid_schema();
    schema.Set("properties", std::move(props));
    std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools;
    tools.push_back(make_tool("bad_prop", "Desc", std::move(schema)));
    expect_bad_message(std::move(tools), "Tool property name");
  }
  {
    base::DictValue props;
    for (size_t i = 0; i <= on_device_model::kMaxToolSchemaPropertiesPerObject;
         ++i) {
      props.Set("p_" + base::NumberToString(i), base::DictValue());
    }
    base::DictValue schema = make_valid_schema();
    schema.Set("properties", std::move(props));
    std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools;
    tools.push_back(make_tool("wide_tool", "Desc", std::move(schema)));
    expect_bad_message(std::move(tools), "properties");
  }
  {
    std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools;
    constexpr size_t kPropsPerTool =
        on_device_model::kMaxToolSchemaPropertiesPerObject;
    const size_t num_tools =
        on_device_model::kMaxToolSchemaTotalProperties / kPropsPerTool + 1;
    for (size_t t = 0; t < num_tools; ++t) {
      base::DictValue props;
      for (size_t p = 0; p < kPropsPerTool; ++p) {
        props.Set("p_" + base::NumberToString(p), base::DictValue());
      }
      base::DictValue schema = make_valid_schema();
      schema.Set("properties", std::move(props));
      tools.push_back(
          make_tool("t_" + base::NumberToString(t), "Desc", std::move(schema)));
    }
    expect_bad_message(std::move(tools), "across session");
  }

  // Excessive enum count.
  {
    base::ListValue enum_list;
    for (size_t i = 0; i <= on_device_model::kMaxToolSchemaEnumValues; ++i) {
      enum_list.Append("v" + base::NumberToString(i));
    }
    base::DictValue prop;
    prop.Set("type", "string");
    prop.Set("enum", std::move(enum_list));
    base::DictValue props;
    props.Set("choice", std::move(prop));
    base::DictValue schema = make_valid_schema();
    schema.Set("properties", std::move(props));
    std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools;
    tools.push_back(make_tool("many_enums", "Desc", std::move(schema)));
    expect_bad_message(std::move(tools), "'enum' array exceeds maximum");
  }
}

TEST_F(AILanguageModelOpenLoopToolTest,
       CanCreateLanguageModelRejectsInvalidTools) {
  // Include an unsupported input language so valid tools stop at
  // `CheckAndFixLanguages()` with `kUnavailableUnsupportedLanguage` instead of
  // reaching `ModelBrokerClient::CheckAvailability()`.
  // `PerformanceClassifier::GetPossibleOnDeviceCapabilities()` does not yet
  // report `CapabilityFlags::kToolUse` (see crbug.com/422803232), so the broker
  // currently reports `kUnavailableModelAdaptationNotAvailable` even for valid
  // tools.
  auto make_options = [](blink::mojom::AILanguageModelToolDeclarationPtr tool) {
    auto options = blink::mojom::AILanguageModelCreateOptions::New();
    options->tools.emplace();
    options->tools->push_back(std::move(tool));
    options->expected_inputs.emplace();
    options->expected_inputs->push_back(
        blink::mojom::AILanguageModelExpected::New(
            blink::mojom::AILanguageModelPromptType::kText,
            AITestUtils::ToMojoLanguageCodes({"tlh"})));
    return options;
  };

  {
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    GetAIManagerInterface()->CanCreateLanguageModel(
        make_options(CreateWeatherTool()), future.GetCallback());
    EXPECT_EQ(future.Get(), blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableUnsupportedLanguage);
  }

  auto invalid_tool = CreateWeatherTool();
  invalid_tool->name = "invalid name";
  {
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    GetAIManagerInterface()->CanCreateLanguageModel(
        make_options(std::move(invalid_tool)), future.GetCallback());
    EXPECT_EQ(future.Get(), blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableModelAdaptationNotAvailable);
  }
}

TEST_F(AILanguageModelOpenLoopToolTest, InitializeRejectsInvalidToolsDirectly) {
  AIContextBoundObjectSet object_set(
      on_device_model::mojom::Priority::kForeground);
  mojo::PendingRemote<on_device_model::mojom::Session> session_remote;
  auto session_receiver = session_remote.InitWithNewPipeAndPassReceiver();
  auto session_params = on_device_model::mojom::SessionParams::New();
  session_params->capabilities.Put(on_device_model::CapabilityFlags::kToolUse);

  AILanguageModel model(object_set, std::move(session_params),
                        /*model_client=*/nullptr, std::move(session_remote),
                        /*logger=*/nullptr);

  auto bad_tool = CreateWeatherTool();
  bad_tool->name = "bad name";
  std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools;
  tools.push_back(std::move(bad_tool));

  TestCreateLanguageModelClient client;
  model.Initialize(/*initial_prompts=*/{}, std::move(tools),
                   blink::mojom::AILanguageModelThinkingEffort::kNone,
                   /*include_thoughts=*/false,
                   client.BindNewPipeAndPassRemote());
  auto result = client.result().Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().error,
            blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
}

// Verify tools combined with JSON Schema and regex `ResponseConstraint`s are
// forwarded cleanly to `FakeOnDeviceSession`.
TEST_F(AILanguageModelOpenLoopToolTest,
       ToolsWithJsonSchemaAndRegexConstraints) {
  auto session = CreateWeatherSession();

  ExpectWeatherToolPromptsWithJsonSchemaAndRegex(*session);

  const auto& constraints = fake_broker_->settings().recorded_constraints;
  ASSERT_EQ(constraints.size(), 2u);
  ASSERT_TRUE(constraints[0]->is_json_schema());
  EXPECT_EQ(constraints[0]->get_json_schema(), kYesOrNoSchema);
  ASSERT_TRUE(constraints[1]->is_regex());
  EXPECT_EQ(constraints[1]->get_regex(), kYesNoRegex);
}

// Verify tools combined with JSON Schema and regex `ResponseConstraint`s are
// preserved across `Fork()`.
TEST_F(AILanguageModelOpenLoopToolTest, ToolsAndConstraintsPreservedInFork) {
  auto session = CreateWeatherSession();

  ExpectWeatherToolAndConstraintInResponse(
      base::JoinString(
          Prompt(*session, MakeInput("Original"),
                 on_device_model::mojom::ResponseConstraint::NewJsonSchema(
                     kYesOrNoSchema)),
          ""),
      base::StrCat({"json ", kYesOrNoSchema}));

  auto forked_session = Fork(*session);
  ExpectWeatherToolPromptsWithJsonSchemaAndRegex(*forked_session);

  const auto& constraints = fake_broker_->settings().recorded_constraints;
  ASSERT_EQ(constraints.size(), 3u);
  ASSERT_TRUE(constraints[0]->is_json_schema());
  EXPECT_EQ(constraints[0]->get_json_schema(), kYesOrNoSchema);
  ASSERT_TRUE(constraints[1]->is_json_schema());
  EXPECT_EQ(constraints[1]->get_json_schema(), kYesOrNoSchema);
  ASSERT_TRUE(constraints[2]->is_regex());
  EXPECT_EQ(constraints[2]->get_regex(), kYesNoRegex);
}

// Verify tools combined with JSON Schema and regex `ResponseConstraint`s work
// cleanly across context overflow and replay.
TEST_F(AILanguageModelOpenLoopToolTest,
       ToolsAndConstraintsPreservedAfterOverflow) {
  auto session = CreateWeatherSession();

  // Append two items so the overflow prompt evicts the first item while
  // replaying the second non-initial item via `HandleOverflow()`, keeping the
  // echoed context under the 1024-token default `max_output_tokens` cap.
  Append(*session, MakeInput(std::string(2650, 'a')));
  Append(*session, MakeInput(std::string(150, 'b')));

  AITestUtils::TestStreamingResponder overflow_responder;
  session->Prompt(
      MakeInput(std::string(250, 'c')),
      on_device_model::mojom::ResponseConstraint::NewJsonSchema(kYesOrNoSchema),
      /*thinking_effort=*/std::nullopt, overflow_responder.BindRemote());
  overflow_responder.WaitForContextOverflow();
  EXPECT_TRUE(overflow_responder.WaitForCompletion());

  std::string overflow_response =
      base::JoinString(overflow_responder.responses(), "");
  ExpectWeatherToolAndConstraintInResponse(
      overflow_response, base::StrCat({"json ", kYesOrNoSchema}));
  EXPECT_THAT(overflow_response,
              testing::Not(testing::HasSubstr(std::string(2650, 'a'))));
  EXPECT_THAT(overflow_response, testing::HasSubstr(std::string(150, 'b')));

  ExpectWeatherToolAndConstraintInResponse(
      base::JoinString(
          Prompt(*session, MakeInput("Followup"),
                 on_device_model::mojom::ResponseConstraint::NewRegex(
                     kYesNoRegex)),
          ""),
      base::StrCat({"regex ", kYesNoRegex}));

  const auto& constraints = fake_broker_->settings().recorded_constraints;
  ASSERT_EQ(constraints.size(), 2u);
  ASSERT_TRUE(constraints[0]->is_json_schema());
  EXPECT_EQ(constraints[0]->get_json_schema(), kYesOrNoSchema);
  ASSERT_TRUE(constraints[1]->is_regex());
  EXPECT_EQ(constraints[1]->get_regex(), kYesNoRegex);
}

TEST_F(AILanguageModelOpenLoopToolTest, RejectUndeclaredToolCallName) {
  auto session = CreateWeatherSession();
  SetupSimulatedToolCall("call_undeclared", "undeclared_tool", "TestCity");

  mojo::test::BadMessageObserver observer;
  AITestUtils::TestStreamingResponder responder;
  session->Prompt(MakeInput("What's the weather?"), /*constraint=*/nullptr,
                  /*thinking_effort=*/std::nullopt, responder.BindRemote());
  EXPECT_EQ(observer.WaitForBadMessage(),
            "Received undeclared tool call name.");
  EXPECT_FALSE(responder.WaitForCompletion());
  EXPECT_EQ(
      responder.error_status(),
      blink::mojom::ModelStreamingResponseStatus::kErrorResponseParsingFailed);
  EXPECT_TRUE(responder.tool_calls().empty());

  // The failed turn must roll back cleanly without polluting context.
  DisableToolCallSimulation();
  std::string followup =
      base::JoinString(Prompt(*session, MakeInput("Followup")), "");
  EXPECT_THAT(followup, testing::HasSubstr("Followup"));
  EXPECT_THAT(followup, testing::Not(testing::HasSubstr("call_undeclared")));
  EXPECT_THAT(followup, testing::Not(testing::HasSubstr("undeclared_tool")));
}

TEST_F(AILanguageModelOpenLoopToolTest,
       RejectMixedBatchWithUndeclaredToolCallAtomically) {
  auto session = CreateWeatherSession();

  auto make_call = [](std::string call_id, std::string name) {
    base::DictValue args;
    args.Set("location", "TestCity");
    return on_device_model::mojom::ToolCall::New(
        std::move(call_id), std::move(name), std::move(args));
  };

  std::vector<on_device_model::mojom::ToolCallPtr> batch;
  batch.push_back(make_call("call_valid", "get_weather"));
  batch.push_back(make_call("call_bad", "undeclared_tool"));
  fake_broker_->settings().simulated_tool_calls = std::move(batch);

  mojo::test::BadMessageObserver observer;
  AITestUtils::TestStreamingResponder responder;
  session->Prompt(MakeInput("Check weather"), /*constraint=*/nullptr,
                  /*thinking_effort=*/std::nullopt, responder.BindRemote());
  EXPECT_EQ(observer.WaitForBadMessage(),
            "Received undeclared tool call name.");
  EXPECT_FALSE(responder.WaitForCompletion());
  EXPECT_EQ(
      responder.error_status(),
      blink::mojom::ModelStreamingResponseStatus::kErrorResponseParsingFailed);
  EXPECT_TRUE(responder.tool_calls().empty());

  // A subsequent valid prompt succeeds cleanly after atomic rejection.
  SetupSimulatedToolCall("call_valid", "get_weather", "TestCity");
  AITestUtils::TestStreamingResponder retry;
  session->Prompt(MakeInput("Retry"), /*constraint=*/nullptr,
                  /*thinking_effort=*/std::nullopt, retry.BindRemote());
  EXPECT_TRUE(retry.WaitForToolCalls());
  EXPECT_TRUE(retry.WaitForCompletion());
  ASSERT_EQ(retry.tool_calls().size(), 1u);
  EXPECT_EQ(retry.tool_calls()[0]->call_id, "call_valid");
}

TEST_F(AILanguageModelOpenLoopToolTest, RejectToolCallWithoutDeclaredTools) {
  auto session = CreateSession();
  SetupSimulatedToolCall("call_no_tools", "get_weather", "TestCity");

  mojo::test::BadMessageObserver observer;
  AITestUtils::TestStreamingResponder responder;
  session->Prompt(MakeInput("Hello"), /*constraint=*/nullptr,
                  /*thinking_effort=*/std::nullopt, responder.BindRemote());
  EXPECT_EQ(observer.WaitForBadMessage(),
            "Received undeclared tool call name.");
  EXPECT_FALSE(responder.WaitForCompletion());
  EXPECT_EQ(
      responder.error_status(),
      blink::mojom::ModelStreamingResponseStatus::kErrorResponseParsingFailed);
  EXPECT_TRUE(responder.tool_calls().empty());
}

TEST_F(AILanguageModelOpenLoopToolTest, RejectEmptyToolCallNameAndEmptyCallId) {
  auto session = CreateWeatherSession();

  {
    SetupSimulatedToolCall("call_empty_name", "", "TestCity");
    mojo::test::BadMessageObserver observer;
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(MakeInput("Empty name"), /*constraint=*/nullptr,
                    /*thinking_effort=*/std::nullopt, responder.BindRemote());
    EXPECT_EQ(observer.WaitForBadMessage(),
              "Received undeclared tool call name.");
    EXPECT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::
                  kErrorResponseParsingFailed);
    EXPECT_TRUE(responder.tool_calls().empty());
  }

  {
    SetupSimulatedToolCall("", "get_weather", "TestCity");
    mojo::test::BadMessageObserver observer;
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(MakeInput("Empty id"), /*constraint=*/nullptr,
                    /*thinking_effort=*/std::nullopt, responder.BindRemote());
    EXPECT_EQ(observer.WaitForBadMessage(), "Received empty tool call id.");
    EXPECT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::
                  kErrorResponseParsingFailed);
    EXPECT_TRUE(responder.tool_calls().empty());
  }
}

TEST_F(AILanguageModelOpenLoopToolTest, RejectDuplicateToolCallIdInBatch) {
  auto session = CreateWeatherSession();

  auto make_call = [](std::string call_id) {
    base::DictValue args;
    args.Set("location", "TestCity");
    return on_device_model::mojom::ToolCall::New(
        std::move(call_id), "get_weather", std::move(args));
  };
  std::vector<on_device_model::mojom::ToolCallPtr> batch;
  batch.push_back(make_call("dup_id"));
  batch.push_back(make_call("dup_id"));
  fake_broker_->settings().simulated_tool_calls = std::move(batch);

  mojo::test::BadMessageObserver observer;
  AITestUtils::TestStreamingResponder responder;
  session->Prompt(MakeInput("Duplicate in batch"), /*constraint=*/nullptr,
                  /*thinking_effort=*/std::nullopt, responder.BindRemote());
  EXPECT_EQ(observer.WaitForBadMessage(), "Received duplicate tool call id.");
  EXPECT_FALSE(responder.WaitForCompletion());
  EXPECT_EQ(
      responder.error_status(),
      blink::mojom::ModelStreamingResponseStatus::kErrorResponseParsingFailed);
  EXPECT_TRUE(responder.tool_calls().empty());
}

TEST_F(AILanguageModelOpenLoopToolTest, ForkPreservesDeclaredToolNames) {
  auto session = CreateWeatherSession();
  auto forked = Fork(*session);

  SetupSimulatedToolCall("call_undeclared", "undeclared_tool", "TestCity");
  {
    mojo::test::BadMessageObserver observer;
    AITestUtils::TestStreamingResponder responder;
    forked->Prompt(MakeInput("Undeclared on fork"), /*constraint=*/nullptr,
                   /*thinking_effort=*/std::nullopt, responder.BindRemote());
    EXPECT_EQ(observer.WaitForBadMessage(),
              "Received undeclared tool call name.");
    EXPECT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::
                  kErrorResponseParsingFailed);
    EXPECT_TRUE(responder.tool_calls().empty());
  }

  SetupSimulatedToolCall("call_declared", "get_weather", "OtherCity");
  {
    AITestUtils::TestStreamingResponder responder;
    forked->Prompt(MakeInput("Declared on fork"), /*constraint=*/nullptr,
                   /*thinking_effort=*/std::nullopt, responder.BindRemote());
    EXPECT_TRUE(responder.WaitForToolCalls());
    EXPECT_TRUE(responder.WaitForCompletion());
    ASSERT_EQ(responder.tool_calls().size(), 1u);
    EXPECT_EQ(responder.tool_calls()[0]->call_id, "call_declared");
  }
}

TEST_F(AILanguageModelOpenLoopToolTest,
       RejectEmptyToolCallsBatchAndDuplicateAcrossCallbacks) {
  class ScriptedToolCallSession final : public on_device_model::mojom::Session {
   public:
    mojo::PendingRemote<on_device_model::mojom::Session> BindNewPipe() {
      mojo::PendingRemote<on_device_model::mojom::Session> remote;
      receivers_.push_back(
          std::make_unique<mojo::Receiver<on_device_model::mojom::Session>>(
              this, remote.InitWithNewPipeAndPassReceiver()));
      return remote;
    }

    void SetNextBatches(
        std::vector<std::vector<on_device_model::mojom::ToolCallPtr>> batches) {
      next_batches_ = std::move(batches);
    }

    // on_device_model::mojom::Session:
    void Append(on_device_model::mojom::AppendOptionsPtr options,
                mojo::PendingRemote<on_device_model::mojom::ContextClient>
                    client) override {
      if (client.is_valid()) {
        mojo::Remote<on_device_model::mojom::ContextClient> remote(
            std::move(client));
        remote->OnComplete(/*tokens_processed=*/1,
                           /*execution_duration=*/std::nullopt);
      }
    }
    void Generate(
        on_device_model::mojom::GenerateOptionsPtr options,
        mojo::PendingRemote<on_device_model::mojom::StreamingResponder>
            responder) override {
      auto remote = std::make_unique<
          mojo::Remote<on_device_model::mojom::StreamingResponder>>(
          std::move(responder));
      for (const auto& batch : next_batches_) {
        (*remote)->OnToolCalls(mojo::Clone(batch));
      }
      (*remote)->OnComplete(on_device_model::mojom::ResponseSummary::New());
      responders_.push_back(std::move(remote));
    }
    void GetSizeInTokens(on_device_model::mojom::InputPtr input,
                         GetSizeInTokensCallback callback) override {
      std::move(callback).Run(1u);
    }
    void Score(const std::string& text, ScoreCallback callback) override {
      std::move(callback).Run(0.0f);
    }
    void ScoreTokens(const std::vector<std::string>& texts,
                     ScoreTokensCallback callback) override {
      std::move(callback).Run(std::nullopt);
    }
    void GetProbabilitiesBlocking(
        const std::string& text,
        GetProbabilitiesBlockingCallback callback) override {
      std::move(callback).Run({});
    }
    void Clone(mojo::PendingReceiver<on_device_model::mojom::Session> session)
        override {
      receivers_.push_back(
          std::make_unique<mojo::Receiver<on_device_model::mojom::Session>>(
              this, std::move(session)));
    }
    void SetPriority(on_device_model::mojom::Priority priority) override {}
    void AsrStream(
        on_device_model::mojom::AsrStreamOptionsPtr options,
        mojo::PendingReceiver<on_device_model::mojom::AsrStreamInput> stream,
        mojo::PendingRemote<on_device_model::mojom::AsrStreamResponder>
            responder) override {}
    void Hint(on_device_model::mojom::HintOptionsPtr options) override {}

   private:
    std::vector<
        std::unique_ptr<mojo::Receiver<on_device_model::mojom::Session>>>
        receivers_;
    std::vector<std::unique_ptr<
        mojo::Remote<on_device_model::mojom::StreamingResponder>>>
        responders_;
    std::vector<std::vector<on_device_model::mojom::ToolCallPtr>> next_batches_;
  };

  auto make_call = [](std::string call_id) {
    base::DictValue args;
    args.Set("location", "TestCity");
    return on_device_model::mojom::ToolCall::New(
        std::move(call_id), "get_weather", std::move(args));
  };

  EnsureModelIsReady();
  auto broker_client =
      mock_optimization_guide_keyed_service_->CreateModelBrokerClient();
  base::test::TestFuture<base::WeakPtr<optimization_guide::ModelClient>>
      client_future;
  broker_client
      ->GetSubscriber(optimization_guide::mojom::OnDeviceFeature::kPromptApi)
      .WaitForClient(client_future.GetCallback());
  auto model_client = client_future.Take();
  ASSERT_TRUE(model_client);

  ScriptedToolCallSession fake_session;
  AIContextBoundObjectSet object_set(
      on_device_model::mojom::Priority::kForeground);
  auto session_params = on_device_model::mojom::SessionParams::New();
  session_params->capabilities.Put(on_device_model::CapabilityFlags::kToolUse);
  auto model = std::make_unique<AILanguageModel>(
      object_set, std::move(session_params), model_client,
      fake_session.BindNewPipe(), /*logger=*/nullptr);
  AILanguageModel* model_ptr = model.get();
  object_set.AddContextBoundObject(std::move(model));

  std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools;
  tools.push_back(CreateWeatherTool());
  TestCreateLanguageModelClient create_client;
  model_ptr->Initialize(/*initial_prompts=*/{}, std::move(tools),
                        blink::mojom::AILanguageModelThinkingEffort::kNone,
                        /*include_thoughts=*/false,
                        create_client.BindNewPipeAndPassRemote());
  auto create_result = create_client.result().Take();
  ASSERT_TRUE(create_result.has_value());
  mojo::Remote<blink::mojom::AILanguageModel> session(
      std::move(create_result.value().language_model));

  // Empty OnToolCalls batch is rejected.
  {
    std::vector<std::vector<on_device_model::mojom::ToolCallPtr>> batches;
    batches.emplace_back();
    fake_session.SetNextBatches(std::move(batches));

    mojo::test::BadMessageObserver observer;
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(MakeInput("Empty batch"), /*constraint=*/nullptr,
                    /*thinking_effort=*/std::nullopt, responder.BindRemote());
    EXPECT_EQ(observer.WaitForBadMessage(), "Received empty tool calls batch.");
    EXPECT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::
                  kErrorResponseParsingFailed);
    EXPECT_TRUE(responder.tool_calls().empty());
  }

  // Duplicate call_id across two OnToolCalls callbacks within one prompt is
  // rejected on the second callback.
  {
    std::vector<std::vector<on_device_model::mojom::ToolCallPtr>> batches;
    batches.emplace_back();
    batches.back().push_back(make_call("dup_cb_id"));
    batches.emplace_back();
    batches.back().push_back(make_call("dup_cb_id"));
    fake_session.SetNextBatches(std::move(batches));

    mojo::test::BadMessageObserver observer;
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(MakeInput("Dup across callbacks"), /*constraint=*/nullptr,
                    /*thinking_effort=*/std::nullopt, responder.BindRemote());
    EXPECT_EQ(observer.WaitForBadMessage(), "Received duplicate tool call id.");
    EXPECT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::
                  kErrorResponseParsingFailed);
    ASSERT_EQ(responder.tool_calls().size(), 1u);
    EXPECT_EQ(responder.tool_calls()[0]->call_id, "dup_cb_id");
  }

  // Because uniqueness is scoped to a single turn, a subsequent prompt can
  // succeed cleanly (including with the same call_id).
  {
    std::vector<std::vector<on_device_model::mojom::ToolCallPtr>> batches;
    batches.emplace_back();
    batches.back().push_back(make_call("dup_cb_id"));
    fake_session.SetNextBatches(std::move(batches));

    AITestUtils::TestStreamingResponder responder;
    session->Prompt(MakeInput("Next turn"), /*constraint=*/nullptr,
                    /*thinking_effort=*/std::nullopt, responder.BindRemote());
    EXPECT_TRUE(responder.WaitForToolCalls());
    EXPECT_TRUE(responder.WaitForCompletion());
    ASSERT_EQ(responder.tool_calls().size(), 1u);
    EXPECT_EQ(responder.tool_calls()[0]->call_id, "dup_cb_id");
  }
}

TEST_F(AILanguageModelOpenLoopToolTest,
       PromptRejectedWhileAwaitingToolResponses) {
  auto session = SetupToolCallTestSession("call_pending_1", "TestCity");

  AITestUtils::TestStreamingResponder call_responder;
  session->Prompt(MakeInput("Weather in TestCity?"), /*constraint=*/nullptr,
                  /*thinking_effort=*/std::nullopt,
                  call_responder.BindRemote());
  EXPECT_TRUE(call_responder.WaitForToolCalls());
  EXPECT_TRUE(call_responder.WaitForCompletion());

  DisableToolCallSimulation();

  // Prompting with plain text or empty input while a tool call is pending must
  // be rejected with kErrorAwaitingToolResponses.
  {
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(MakeInput("Skip response"), /*constraint=*/nullptr,
                    /*thinking_effort=*/std::nullopt, responder.BindRemote());
    ASSERT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::
                  kErrorAwaitingToolResponses);
  }
  {
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(/*prompts=*/{}, /*constraint=*/nullptr,
                    /*thinking_effort=*/std::nullopt, responder.BindRemote());
    ASSERT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::
                  kErrorAwaitingToolResponses);
  }

  // Answering the pending tool call succeeds and unblocks subsequent prompts.
  EXPECT_THAT(
      base::JoinString(Prompt(*session, MakeToolResponseInput("call_pending_1",
                                                              "get_weather")),
                       ""),
      testing::HasSubstr("<tool-response id=call_pending_1 name=get_weather"));
  EXPECT_THAT(base::JoinString(Prompt(*session, MakeInput("Continue")), ""),
              testing::HasSubstr("Continue"));
}

TEST_F(AILanguageModelOpenLoopToolTest,
       ToolResponseValidationRejectsMismatchesAndDuplicates) {
  std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools;
  tools.push_back(CreateWeatherTool());
  tools.push_back(CreateCalculatorTool());
  auto session = CreateSessionWithToolsAndSystemPrompt(std::move(tools));

  SetupSimulatedToolCalls({{"call_a", "get_weather"}, {"call_b", "calculate"}});
  AITestUtils::TestStreamingResponder call_responder;
  session->Prompt(MakeInput("Run both tools"), /*constraint=*/nullptr,
                  /*thinking_effort=*/std::nullopt,
                  call_responder.BindRemote());
  EXPECT_TRUE(call_responder.WaitForToolCalls());
  EXPECT_TRUE(call_responder.WaitForCompletion());
  DisableToolCallSimulation();

  auto expect_prompt_error =
      [&](std::vector<blink::mojom::AILanguageModelPromptPtr> prompts,
          blink::mojom::ModelStreamingResponseStatus expected_status) {
        AITestUtils::TestStreamingResponder responder;
        session->Prompt(std::move(prompts), /*constraint=*/nullptr,
                        /*thinking_effort=*/std::nullopt,
                        responder.BindRemote());
        ASSERT_FALSE(responder.WaitForCompletion());
        EXPECT_EQ(responder.error_status(), expected_status);
      };
  auto expect_append_error =
      [&](std::vector<blink::mojom::AILanguageModelPromptPtr> prompts,
          blink::mojom::ModelStreamingResponseStatus expected_status) {
        AITestUtils::TestStreamingResponder responder;
        session->Append(std::move(prompts), responder.BindRemote());
        ASSERT_FALSE(responder.WaitForCompletion());
        EXPECT_EQ(responder.error_status(), expected_status);
      };

  // Unknown call_id.
  expect_prompt_error(
      MakeToolResponseInput("unknown_id", "get_weather"),
      blink::mojom::ModelStreamingResponseStatus::kErrorInvalidToolResponse);
  expect_append_error(
      MakeToolResponseInput("unknown_id", "get_weather"),
      blink::mojom::ModelStreamingResponseStatus::kErrorInvalidToolResponse);

  // Mismatched tool name.
  expect_prompt_error(
      MakeToolResponseInput("call_a", "calculate"),
      blink::mojom::ModelStreamingResponseStatus::kErrorInvalidToolResponse);
  expect_append_error(
      MakeToolResponseInput("call_a", "calculate"),
      blink::mojom::ModelStreamingResponseStatus::kErrorInvalidToolResponse);

  // Duplicate call_id in the same request.
  {
    std::vector<blink::mojom::AILanguageModelPromptPtr> dup;
    dup.push_back(MakeToolResponsePrompt("call_a", "get_weather"));
    dup.push_back(MakeToolResponsePrompt("call_a", "get_weather"));
    expect_prompt_error(
        std::move(dup),
        blink::mojom::ModelStreamingResponseStatus::kErrorInvalidToolResponse);
  }
  {
    std::vector<blink::mojom::AILanguageModelPromptPtr> dup;
    dup.push_back(MakeToolResponsePrompt("call_a", "get_weather"));
    dup.push_back(MakeToolResponsePrompt("call_a", "get_weather"));
    expect_append_error(
        std::move(dup),
        blink::mojom::ModelStreamingResponseStatus::kErrorInvalidToolResponse);
  }

  // Mixed valid + invalid batch must fail atomically without clearing call_a.
  {
    std::vector<blink::mojom::AILanguageModelPromptPtr> mixed;
    mixed.push_back(MakeToolResponsePrompt("call_a", "get_weather"));
    mixed.push_back(MakeToolResponsePrompt("wrong_id", "calculate"));
    expect_append_error(
        std::move(mixed),
        blink::mojom::ModelStreamingResponseStatus::kErrorInvalidToolResponse);
  }

  // Partial response in Prompt() must fail with kErrorAwaitingToolResponses
  // without clearing call_a.
  expect_prompt_error(
      MakeToolResponseInput("call_a", "get_weather"),
      blink::mojom::ModelStreamingResponseStatus::kErrorAwaitingToolResponses);

  // Providing both valid pending tool responses together succeeds.
  std::vector<blink::mojom::AILanguageModelPromptPtr> both;
  both.push_back(MakeToolResponsePrompt("call_a", "get_weather", "sunny"));
  both.push_back(MakeToolResponsePrompt("call_b", "calculate", "42"));
  std::string response =
      base::JoinString(Prompt(*session, std::move(both)), "");
  EXPECT_THAT(response,
              testing::HasSubstr("<tool-response id=call_a name=get_weather"));
  EXPECT_THAT(response,
              testing::HasSubstr("<tool-response id=call_b name=calculate"));
}

TEST_F(AILanguageModelOpenLoopToolTest,
       PartialToolResponsesViaAppendThenPrompt) {
  std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools;
  tools.push_back(CreateWeatherTool());
  tools.push_back(CreateCalculatorTool());
  auto session = CreateSessionWithToolsAndSystemPrompt(std::move(tools));

  SetupSimulatedToolCalls({{"call_1", "get_weather"}, {"call_2", "calculate"}});
  AITestUtils::TestStreamingResponder call_responder;
  session->Prompt(MakeInput("Run both tools"), /*constraint=*/nullptr,
                  /*thinking_effort=*/std::nullopt,
                  call_responder.BindRemote());
  EXPECT_TRUE(call_responder.WaitForToolCalls());
  EXPECT_TRUE(call_responder.WaitForCompletion());
  DisableToolCallSimulation();

  // Partial response via Append() commits call_1 while keeping call_2 pending.
  Append(*session, MakeToolResponseInput("call_1", "get_weather"));

  // Re-sending call_1 is now rejected as invalid.
  {
    AITestUtils::TestStreamingResponder responder;
    session->Append(MakeToolResponseInput("call_1", "get_weather"),
                    responder.BindRemote());
    ASSERT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(
        responder.error_status(),
        blink::mojom::ModelStreamingResponseStatus::kErrorInvalidToolResponse);
  }

  // Prompting without answering call_2 is still rejected.
  {
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(MakeInput("Still missing call_2"), /*constraint=*/nullptr,
                    /*thinking_effort=*/std::nullopt, responder.BindRemote());
    ASSERT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::
                  kErrorAwaitingToolResponses);
  }

  // Answering the remaining pending call via Append() unblocks Prompt().
  Append(*session, MakeToolResponseInput("call_2", "calculate"));
  EXPECT_THAT(
      base::JoinString(Prompt(*session, MakeInput("Summarize")), ""),
      testing::AllOf(
          testing::HasSubstr("<tool-response id=call_1 name=get_weather"),
          testing::HasSubstr("<tool-response id=call_2 name=calculate")));
}

TEST_F(AILanguageModelOpenLoopToolTest,
       FailedAppendDoesNotClearPendingToolCalls) {
  auto session = SetupToolCallTestSession("call_fail_append", "TestCity");

  AITestUtils::TestStreamingResponder call_responder;
  session->Prompt(MakeInput("Weather in TestCity?"), /*constraint=*/nullptr,
                  /*thinking_effort=*/std::nullopt,
                  call_responder.BindRemote());
  EXPECT_TRUE(call_responder.WaitForToolCalls());
  EXPECT_TRUE(call_responder.WaitForCompletion());
  DisableToolCallSimulation();

  // An Append() containing the matching tool response plus oversized text fails
  // with kErrorInputTooLarge and must not clear pending_tool_calls_.
  std::vector<blink::mojom::AILanguageModelPromptPtr> oversized_prompts;
  oversized_prompts.push_back(
      MakeToolResponsePrompt("call_fail_append", "get_weather"));
  oversized_prompts.push_back(MakePrompt(Role::kUser, std::string(4000, 'x')));
  {
    AITestUtils::TestStreamingResponder responder;
    session->Append(std::move(oversized_prompts), responder.BindRemote());
    ASSERT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::kErrorInputTooLarge);
  }

  // Prompting without the response must still be rejected.
  {
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(MakeInput("Skip after failed append"),
                    /*constraint=*/nullptr, /*thinking_effort=*/std::nullopt,
                    responder.BindRemote());
    ASSERT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::
                  kErrorAwaitingToolResponses);
  }

  // Re-sending the matching response in a valid Prompt() succeeds.
  EXPECT_THAT(
      base::JoinString(Prompt(*session, MakeToolResponseInput(
                                            "call_fail_append", "get_weather")),
                       ""),
      testing::HasSubstr(
          "<tool-response id=call_fail_append name=get_weather"));
}

TEST_F(AILanguageModelOpenLoopToolTest,
       UnexpectedToolResponseRejectedWhenNoCallsPending) {
  auto session = CreateWeatherSession();

  // Standalone tool responses without any pending call are rejected on both
  // Prompt() and Append().
  {
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(MakeToolResponseInput("unsolicited", "get_weather"),
                    /*constraint=*/nullptr, /*thinking_effort=*/std::nullopt,
                    responder.BindRemote());
    ASSERT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(
        responder.error_status(),
        blink::mojom::ModelStreamingResponseStatus::kErrorInvalidToolResponse);
  }
  {
    AITestUtils::TestStreamingResponder responder;
    session->Append(MakeToolResponseInput("unsolicited", "get_weather"),
                    responder.BindRemote());
    ASSERT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(
        responder.error_status(),
        blink::mojom::ModelStreamingResponseStatus::kErrorInvalidToolResponse);
  }

  // A tool response appearing before its matching caller-supplied tool call is
  // rejected.
  {
    std::vector<blink::mojom::AILanguageModelPromptPtr> reversed;
    reversed.push_back(MakeToolResponsePrompt("h_rev", "get_weather"));
    base::DictValue args;
    args.Set("location", "TestCity");
    auto call_prompts =
        MakeToolCallInput("h_rev", "get_weather", std::move(args));
    reversed.push_back(std::move(call_prompts.front()));
    AITestUtils::TestStreamingResponder responder;
    session->Append(std::move(reversed), responder.BindRemote());
    ASSERT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(
        responder.error_status(),
        blink::mojom::ModelStreamingResponseStatus::kErrorInvalidToolResponse);
  }

  // Paired caller-supplied [tool-call, tool-response] history in Append() is
  // accepted when no model tool calls are pending.
  {
    std::vector<blink::mojom::AILanguageModelPromptPtr> history;
    base::DictValue args;
    args.Set("location", "TestCity");
    auto call_prompts =
        MakeToolCallInput("h_ok", "get_weather", std::move(args));
    history.push_back(std::move(call_prompts.front()));
    history.push_back(MakeToolResponsePrompt("h_ok", "get_weather", "sunny"));
    Append(*session, std::move(history));
  }
  std::string response =
      base::JoinString(Prompt(*session, MakeInput("Continue")), "");
  EXPECT_THAT(response,
              testing::HasSubstr("<tool-call id=h_ok name=get_weather"));
  EXPECT_THAT(response,
              testing::HasSubstr("<tool-response id=h_ok name=get_weather"));
}

TEST_F(AILanguageModelOpenLoopToolTest,
       PendingToolCallsPreservedAcrossForkIndependently) {
  auto session = SetupToolCallTestSession("call_fork", "TestCity");

  AITestUtils::TestStreamingResponder call_responder;
  session->Prompt(MakeInput("Weather in TestCity?"), /*constraint=*/nullptr,
                  /*thinking_effort=*/std::nullopt,
                  call_responder.BindRemote());
  EXPECT_TRUE(call_responder.WaitForToolCalls());
  EXPECT_TRUE(call_responder.WaitForCompletion());
  DisableToolCallSimulation();

  auto forked = Fork(*session);

  // Both original and forked sessions reject generation while call_fork is
  // pending.
  for (auto* target : {session.get(), forked.get()}) {
    AITestUtils::TestStreamingResponder responder;
    target->Prompt(MakeInput("Skip"), /*constraint=*/nullptr,
                   /*thinking_effort=*/std::nullopt, responder.BindRemote());
    ASSERT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::
                  kErrorAwaitingToolResponses);
  }

  // Answering on the original session must not unblock the fork.
  EXPECT_THAT(
      base::JoinString(
          Prompt(*session, MakeToolResponseInput("call_fork", "get_weather")),
          ""),
      testing::HasSubstr("<tool-response id=call_fork name=get_weather"));
  {
    AITestUtils::TestStreamingResponder responder;
    forked->Prompt(MakeInput("Still blocked on fork"), /*constraint=*/nullptr,
                   /*thinking_effort=*/std::nullopt, responder.BindRemote());
    ASSERT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::
                  kErrorAwaitingToolResponses);
  }

  // Answering on the fork unblocks it independently.
  EXPECT_THAT(
      base::JoinString(
          Prompt(*forked, MakeToolResponseInput("call_fork", "get_weather")),
          ""),
      testing::HasSubstr("<tool-response id=call_fork name=get_weather"));
}

TEST_F(AILanguageModelOpenLoopToolTest,
       PendingToolCallsPreservedAcrossServiceCrashAndChainedCalls) {
  auto session = SetupToolCallTestSession("call_crash_1", "TestCity");

  AITestUtils::TestStreamingResponder call_responder1;
  session->Prompt(MakeInput("Weather in TestCity?"), /*constraint=*/nullptr,
                  /*thinking_effort=*/std::nullopt,
                  call_responder1.BindRemote());
  EXPECT_TRUE(call_responder1.WaitForToolCalls());
  EXPECT_TRUE(call_responder1.WaitForCompletion());

  // Crash the on-device service and wait for EnsureSessionConnected() to
  // relaunch it and replay the session history.
  fake_broker_->launcher().CrashService();
  fake_broker_->launcher().clear_did_launch_service();
  ASSERT_TRUE(base::test::RunUntil([&] {
    base::test::TestFuture<std::optional<uint32_t>> usage_future;
    session->MeasureInputUsage(MakeInput("probe"), usage_future.GetCallback());
    return usage_future.Get().has_value() &&
           fake_broker_->launcher().did_launch_service();
  }));

  // Pending tool calls remain enforced after service rebuild.
  {
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(MakeInput("Skip after crash"), /*constraint=*/nullptr,
                    /*thinking_effort=*/std::nullopt, responder.BindRemote());
    ASSERT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::
                  kErrorAwaitingToolResponses);
  }

  // Answering call_crash_1 can trigger a chained tool call (call_crash_2).
  SetupSimulatedToolCall("call_crash_2", "get_weather", "OtherCity");
  AITestUtils::TestStreamingResponder call_responder2;
  session->Prompt(MakeToolResponseInput("call_crash_1", "get_weather"),
                  /*constraint=*/nullptr, /*thinking_effort=*/std::nullopt,
                  call_responder2.BindRemote());
  EXPECT_TRUE(call_responder2.WaitForToolCalls());
  EXPECT_TRUE(call_responder2.WaitForCompletion());
  ASSERT_EQ(call_responder2.tool_calls().size(), 1u);
  EXPECT_EQ(call_responder2.tool_calls()[0]->call_id, "call_crash_2");

  DisableToolCallSimulation();

  // The old call_id is no longer pending, and call_crash_2 is now required.
  {
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(MakeToolResponseInput("call_crash_1", "get_weather"),
                    /*constraint=*/nullptr, /*thinking_effort=*/std::nullopt,
                    responder.BindRemote());
    ASSERT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(
        responder.error_status(),
        blink::mojom::ModelStreamingResponseStatus::kErrorInvalidToolResponse);
  }
  {
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(MakeInput("Skip second call"), /*constraint=*/nullptr,
                    /*thinking_effort=*/std::nullopt, responder.BindRemote());
    ASSERT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::
                  kErrorAwaitingToolResponses);
  }

  EXPECT_THAT(
      base::JoinString(Prompt(*session, MakeToolResponseInput("call_crash_2",
                                                              "get_weather")),
                       ""),
      testing::HasSubstr("<tool-response id=call_crash_2 name=get_weather"));
}

TEST_F(AILanguageModelOpenLoopToolTest,
       InitializeValidatesToolResponsesAndTracksPendingHistoryCalls) {
  auto make_options =
      [&](std::vector<blink::mojom::AILanguageModelPromptPtr> initial_prompts) {
        auto options = blink::mojom::AILanguageModelCreateOptions::New();
        options->tools.emplace();
        options->tools->push_back(CreateWeatherTool());
        options->tools->push_back(CreateCalculatorTool());
        options->initial_prompts.push_back(MakePrompt(Role::kSystem, "System"));
        for (auto& prompt : initial_prompts) {
          options->initial_prompts.push_back(std::move(prompt));
        }
        return options;
      };
  auto expect_create_fails =
      [&](std::vector<blink::mojom::AILanguageModelPromptPtr> initial_prompts) {
        TestCreateLanguageModelClient client;
        GetAIManagerRemote()->CreateLanguageModel(
            client.BindNewPipeAndPassRemote(),
            make_options(std::move(initial_prompts)),
            /*monitor=*/mojo::NullRemote());
        auto result = client.result().Take();
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(
            result.error().error,
            blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
      };
  auto make_tool_call_prompt = [](const std::string& call_id,
                                  const std::string& name) {
    base::DictValue args;
    args.Set("location", "TestCity");
    auto prompts = MakeToolCallInput(call_id, name, std::move(args));
    return std::move(prompts.front());
  };

  // Unsolicited tool response in initial_prompts is rejected.
  expect_create_fails(MakeToolResponseInput("unsolicited", "get_weather"));

  // Mismatched tool name in initial_prompts is rejected.
  {
    std::vector<blink::mojom::AILanguageModelPromptPtr> prompts;
    prompts.push_back(make_tool_call_prompt("init_bad_name", "get_weather"));
    prompts.push_back(MakeToolResponsePrompt("init_bad_name", "calculate"));
    expect_create_fails(std::move(prompts));
  }

  // Tool response before its matching tool call is rejected.
  {
    std::vector<blink::mojom::AILanguageModelPromptPtr> prompts;
    prompts.push_back(MakeToolResponsePrompt("init_rev", "get_weather"));
    prompts.push_back(make_tool_call_prompt("init_rev", "get_weather"));
    expect_create_fails(std::move(prompts));
  }

  // Duplicate tool response for the same call_id is rejected.
  {
    std::vector<blink::mojom::AILanguageModelPromptPtr> prompts;
    prompts.push_back(make_tool_call_prompt("init_dup", "get_weather"));
    prompts.push_back(MakeToolResponsePrompt("init_dup", "get_weather"));
    prompts.push_back(MakeToolResponsePrompt("init_dup", "get_weather"));
    expect_create_fails(std::move(prompts));
  }

  // Empty call_id, empty tool name, or duplicate call_id in initial_prompts is
  // rejected.
  expect_create_fails(MakeToolCallInput("", "get_weather", base::DictValue()));
  expect_create_fails(
      MakeToolCallInput("init_empty_name", "", base::DictValue()));
  {
    std::vector<blink::mojom::AILanguageModelPromptPtr> prompts;
    prompts.push_back(make_tool_call_prompt("init_dup_call", "get_weather"));
    prompts.push_back(make_tool_call_prompt("init_dup_call", "calculate"));
    expect_create_fails(std::move(prompts));
  }

  // An unanswered caller-supplied tool call in initial_prompts is tracked so
  // Prompt() requires its matching tool response first.
  std::vector<blink::mojom::AILanguageModelPromptPtr> init_prompts;
  init_prompts.push_back(make_tool_call_prompt("call_init_1", "get_weather"));
  auto session = CreateSession(make_options(std::move(init_prompts)));

  {
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(MakeInput("Skip initial call"), /*constraint=*/nullptr,
                    /*thinking_effort=*/std::nullopt, responder.BindRemote());
    ASSERT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::
                  kErrorAwaitingToolResponses);
  }

  {
    AITestUtils::TestStreamingResponder responder;
    session->Append(MakeToolResponseInput("call_init_1", "calculate"),
                    responder.BindRemote());
    ASSERT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(
        responder.error_status(),
        blink::mojom::ModelStreamingResponseStatus::kErrorInvalidToolResponse);
  }

  std::string response = base::JoinString(
      Prompt(*session, MakeToolResponseInput("call_init_1", "get_weather")),
      "");
  EXPECT_THAT(response,
              testing::HasSubstr("<tool-call id=call_init_1 name=get_weather"));
  EXPECT_THAT(response, testing::HasSubstr(
                            "<tool-response id=call_init_1 name=get_weather"));

  // Re-sending the already-matched tool response is rejected.
  {
    AITestUtils::TestStreamingResponder responder;
    session->Append(MakeToolResponseInput("call_init_1", "get_weather"),
                    responder.BindRemote());
    ASSERT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(
        responder.error_status(),
        blink::mojom::ModelStreamingResponseStatus::kErrorInvalidToolResponse);
  }
}

TEST_F(AILanguageModelOpenLoopToolTest, MultiCallCallerSuppliedHistoryReplay) {
  std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools;
  tools.push_back(CreateWeatherTool());
  tools.push_back(CreateCalculatorTool());
  auto session = CreateSessionWithToolsAndSystemPrompt(std::move(tools));

  auto make_tool_call_prompt = [](const std::string& call_id,
                                  const std::string& name) {
    base::DictValue args;
    args.Set("location", "TestCity");
    auto prompts = MakeToolCallInput(call_id, name, std::move(args));
    return std::move(prompts.front());
  };

  // Multiple caller-supplied tool calls answered out-of-order in a single
  // Append() call succeed.
  {
    std::vector<blink::mojom::AILanguageModelPromptPtr> single_call_history;
    single_call_history.push_back(make_tool_call_prompt("s1", "get_weather"));
    single_call_history.push_back(make_tool_call_prompt("s2", "calculate"));
    single_call_history.push_back(MakeToolResponsePrompt("s2", "calculate"));
    single_call_history.push_back(MakeToolResponsePrompt("s1", "get_weather"));
    Append(*session, std::move(single_call_history));
  }

  // Replaying tool calls and responses across separate Append()/Prompt() calls
  // succeeds and preserves matching checks.
  {
    std::vector<blink::mojom::AILanguageModelPromptPtr> call1;
    call1.push_back(make_tool_call_prompt("h1", "get_weather"));
    Append(*session, std::move(call1));
  }
  {
    std::vector<blink::mojom::AILanguageModelPromptPtr> call2;
    call2.push_back(make_tool_call_prompt("h2", "calculate"));
    Append(*session, std::move(call2));
  }

  // Mismatched name for h1 is rejected without consuming h1.
  {
    AITestUtils::TestStreamingResponder responder;
    session->Append(MakeToolResponseInput("h1", "calculate"),
                    responder.BindRemote());
    ASSERT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(
        responder.error_status(),
        blink::mojom::ModelStreamingResponseStatus::kErrorInvalidToolResponse);
  }

  // Answering h1 succeeds, and re-sending h1 is rejected.
  Append(*session, MakeToolResponseInput("h1", "get_weather", "sunny"));
  {
    AITestUtils::TestStreamingResponder responder;
    session->Append(MakeToolResponseInput("h1", "get_weather"),
                    responder.BindRemote());
    ASSERT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(
        responder.error_status(),
        blink::mojom::ModelStreamingResponseStatus::kErrorInvalidToolResponse);
  }

  // A failed oversized Append() does not consume h2.
  {
    std::vector<blink::mojom::AILanguageModelPromptPtr> oversized;
    oversized.push_back(MakeToolResponsePrompt("h2", "calculate"));
    oversized.push_back(MakePrompt(Role::kUser, std::string(4000, 'x')));
    AITestUtils::TestStreamingResponder responder;
    session->Append(std::move(oversized), responder.BindRemote());
    ASSERT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::kErrorInputTooLarge);
  }

  // Fork() preserves unanswered caller-supplied history calls independently.
  auto forked = Fork(*session);
  std::string orig_response = base::JoinString(
      Prompt(*session, MakeToolResponseInput("h2", "calculate", "42")), "");
  EXPECT_THAT(orig_response,
              testing::AllOf(
                  testing::HasSubstr("<tool-call id=h1 name=get_weather"),
                  testing::HasSubstr("<tool-call id=h2 name=calculate"),
                  testing::HasSubstr("<tool-response id=h1 name=get_weather"),
                  testing::HasSubstr("<tool-response id=h2 name=calculate")));
  EXPECT_THAT(
      base::JoinString(
          Prompt(*forked, MakeToolResponseInput("h2", "calculate", "99")), ""),
      testing::HasSubstr("<tool-response id=h2 name=calculate"));

  // An unanswered caller-supplied tool call blocks Prompt() until answered and
  // rejects duplicate call_ids.
  {
    std::vector<blink::mojom::AILanguageModelPromptPtr> pending_call;
    pending_call.push_back(make_tool_call_prompt("h3", "get_weather"));
    Append(*session, std::move(pending_call));
  }
  {
    std::vector<blink::mojom::AILanguageModelPromptPtr> dup_call;
    dup_call.push_back(make_tool_call_prompt("h3", "calculate"));
    AITestUtils::TestStreamingResponder responder;
    session->Append(std::move(dup_call), responder.BindRemote());
    ASSERT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(
        responder.error_status(),
        blink::mojom::ModelStreamingResponseStatus::kErrorInvalidToolResponse);
  }
  {
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(MakeInput("Skip h3"), /*constraint=*/nullptr,
                    /*thinking_effort=*/std::nullopt, responder.BindRemote());
    ASSERT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::
                  kErrorAwaitingToolResponses);
  }
  fake_broker_->settings().set_execute_result({"answered"});
  EXPECT_THAT(Prompt(*session, MakeToolResponseInput("h3", "get_weather")),
              ElementsAre("answered"));
  {
    AITestUtils::TestStreamingResponder responder;
    session->Append(MakeToolResponseInput("h3", "get_weather"),
                    responder.BindRemote());
    ASSERT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(
        responder.error_status(),
        blink::mojom::ModelStreamingResponseStatus::kErrorInvalidToolResponse);
  }
}

TEST_F(AILanguageModelOpenLoopToolTest,
       FailedPromptDoesNotMutatePendingToolCalls) {
  fake_broker_->settings().set_execute_result({"h"});
  auto session = SetupToolCallTestSession("call_fail_prompt", "TestCity");

  AITestUtils::TestStreamingResponder call_responder;
  session->Prompt(MakeInput("w"), /*constraint=*/nullptr,
                  /*thinking_effort=*/std::nullopt,
                  call_responder.BindRemote());
  EXPECT_TRUE(call_responder.WaitForToolCalls());
  EXPECT_TRUE(call_responder.WaitForCompletion());
  DisableToolCallSimulation();
  fake_broker_->settings().set_execute_result({});

  auto expect_still_awaiting = [&]() {
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(MakeInput("Skip after failed prompt"),
                    /*constraint=*/nullptr, /*thinking_effort=*/std::nullopt,
                    responder.BindRemote());
    ASSERT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::
                  kErrorAwaitingToolResponses);
  };

  // Pre-generation failure (kErrorInputTooLarge) must not clear pending calls.
  {
    std::vector<blink::mojom::AILanguageModelPromptPtr> oversized_prompts;
    oversized_prompts.push_back(
        MakeToolResponsePrompt("call_fail_prompt", "get_weather"));
    oversized_prompts.push_back(
        MakePrompt(Role::kUser, std::string(4000, 'x')));
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(std::move(oversized_prompts), /*constraint=*/nullptr,
                    /*thinking_effort=*/std::nullopt, responder.BindRemote());
    ASSERT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::kErrorInputTooLarge);
  }
  expect_still_awaiting();

  // Mid-generation failure (kErrorUnknown) must not clear pending calls.
  {
    fake_broker_->settings().set_execute_error(
        on_device_model::mojom::GenerateError::kUnknown);
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(MakeToolResponseInput("call_fail_prompt", "get_weather"),
                    /*constraint=*/nullptr, /*thinking_effort=*/std::nullopt,
                    responder.BindRemote());
    ASSERT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::kErrorUnknown);
    fake_broker_->settings().execute_error.reset();
  }
  expect_still_awaiting();

  // Commit-time failure (kErrorResponseExceedsRemainingContext) must neither
  // clear the matched pending call nor commit a newly emitted tool call.
  // Keep input below capacity minus Turn 1 tokens so ReserveSpace() does not
  // evict Turn 1 before OnPromptOutputComplete() rejects the oversized total.
  {
    fake_broker_->settings().set_execute_result({std::string(80, 'a')});
    SetupSimulatedToolCall("call_uncommitted", "get_weather", "OtherCity");
    std::vector<blink::mojom::AILanguageModelPromptPtr> near_limit_prompts;
    near_limit_prompts.push_back(
        MakeToolResponsePrompt("call_fail_prompt", "get_weather"));
    near_limit_prompts.push_back(
        MakePrompt(Role::kUser, std::string(2820, 'x')));
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(std::move(near_limit_prompts), /*constraint=*/nullptr,
                    /*thinking_effort=*/std::nullopt, responder.BindRemote());
    ASSERT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::
                  kErrorResponseExceedsRemainingContext);
    fake_broker_->settings().set_execute_result({});
    DisableToolCallSimulation();
  }
  expect_still_awaiting();
  {
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(MakeToolResponseInput("call_uncommitted", "get_weather"),
                    /*constraint=*/nullptr, /*thinking_effort=*/std::nullopt,
                    responder.BindRemote());
    ASSERT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(
        responder.error_status(),
        blink::mojom::ModelStreamingResponseStatus::kErrorInvalidToolResponse);
  }

  // Re-sending the matching response succeeds and unblocks subsequent prompts.
  EXPECT_THAT(
      base::JoinString(Prompt(*session, MakeToolResponseInput(
                                            "call_fail_prompt", "get_weather")),
                       ""),
      testing::HasSubstr(
          "<tool-response id=call_fail_prompt name=get_weather"));
  EXPECT_THAT(base::JoinString(Prompt(*session, MakeInput("Continue")), ""),
              testing::HasSubstr("Continue"));
}

TEST_F(AILanguageModelOpenLoopToolTest,
       PendingToolCallsPreservedAcrossContextOverflow) {
  fake_broker_->settings().set_execute_result({"hi"});
  auto session = CreateWeatherSession();

  // Fill most of the context with an evictable turn.
  EXPECT_THAT(Prompt(*session, MakeInput(std::string(2400, 'a'))),
              ElementsAre("hi"));

  // Emit a pending tool call.
  SetupSimulatedToolCall("call_overflow_pending", "get_weather", "TestCity");
  AITestUtils::TestStreamingResponder call_responder;
  session->Prompt(MakeInput("Weather in TestCity?"), /*constraint=*/nullptr,
                  /*thinking_effort=*/std::nullopt,
                  call_responder.BindRemote());
  EXPECT_TRUE(call_responder.WaitForToolCalls());
  EXPECT_TRUE(call_responder.WaitForCompletion());
  DisableToolCallSimulation();
  fake_broker_->settings().set_execute_result({});

  // Trigger context overflow while the tool call is still pending, causing
  // HandleOverflow() to rebuild current_session_ from initial_session_.
  {
    AITestUtils::TestStreamingResponder overflow_responder;
    session->Append(MakeInput(std::string(600, 'b')),
                    overflow_responder.BindRemote());
    overflow_responder.WaitForContextOverflow();
    EXPECT_TRUE(overflow_responder.WaitForCompletion());
  }

  // Pending tool calls remain enforced after context overflow.
  {
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(MakeInput("Skip after overflow"), /*constraint=*/nullptr,
                    /*thinking_effort=*/std::nullopt, responder.BindRemote());
    ASSERT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::
                  kErrorAwaitingToolResponses);
  }
  {
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(MakeToolResponseInput("wrong_id", "get_weather"),
                    /*constraint=*/nullptr, /*thinking_effort=*/std::nullopt,
                    responder.BindRemote());
    ASSERT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(
        responder.error_status(),
        blink::mojom::ModelStreamingResponseStatus::kErrorInvalidToolResponse);
  }

  // Answering the pending tool call after overflow succeeds and unblocks
  // subsequent prompts.
  std::string response = base::JoinString(
      Prompt(*session,
             MakeToolResponseInput("call_overflow_pending", "get_weather")),
      "");
  EXPECT_THAT(response,
              testing::HasSubstr("<tool-call id=call_overflow_pending "
                                 "name=get_weather"));
  EXPECT_THAT(response,
              testing::HasSubstr("<tool-response id=call_overflow_pending "
                                 "name=get_weather"));
  fake_broker_->settings().set_execute_result({"continued"});
  EXPECT_THAT(Prompt(*session, MakeInput("Continue")),
              ElementsAre("continued"));
}

TEST_F(AILanguageModelOpenLoopToolTest,
       EvictedPendingToolCallClearsAwaitingState) {
  fake_broker_->settings().set_execute_result({"hi"});
  auto session = SetupToolCallTestSession("call_evicted", "TestCity");

  // Emit a pending tool call in an evictable turn.
  AITestUtils::TestStreamingResponder call_responder;
  session->Prompt(MakeInput(std::string(200, 'a')), /*constraint=*/nullptr,
                  /*thinking_effort=*/std::nullopt,
                  call_responder.BindRemote());
  EXPECT_TRUE(call_responder.WaitForToolCalls());
  EXPECT_TRUE(call_responder.WaitForCompletion());
  DisableToolCallSimulation();

  // Append enough context to evict the turn containing the pending tool call.
  {
    AITestUtils::TestStreamingResponder overflow_responder;
    session->Append(MakeInput(std::string(2800, 'b')),
                    overflow_responder.BindRemote());
    overflow_responder.WaitForContextOverflow();
    EXPECT_TRUE(overflow_responder.WaitForCompletion());
  }

  // The evicted tool call is no longer tracked, so answering it fails and
  // normal prompting is unblocked.
  {
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(MakeToolResponseInput("call_evicted", "get_weather"),
                    /*constraint=*/nullptr, /*thinking_effort=*/std::nullopt,
                    responder.BindRemote());
    ASSERT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(
        responder.error_status(),
        blink::mojom::ModelStreamingResponseStatus::kErrorInvalidToolResponse);
  }
  fake_broker_->settings().set_execute_result({"unblocked"});
  EXPECT_THAT(Prompt(*session, MakeInput("Continue")),
              ElementsAre("unblocked"));
}

TEST_F(AILanguageModelTest, CanCreatePermissionsPolicyDisabled) {
  DisablePolicy(network::mojom::PermissionsPolicyFeature::kLanguageModel);
  mojo::test::BadMessageObserver observer;
  GetAIManagerRemote()->CanCreateLanguageModel(
      blink::mojom::AILanguageModelCreateOptions::New(), base::DoNothing());
  EXPECT_EQ(observer.WaitForBadMessage(), "Permissions policy disabled");
}

TEST_F(AILanguageModelTest, CreatePermissionsPolicyDisabled) {
  DisablePolicy(network::mojom::PermissionsPolicyFeature::kLanguageModel);
  mojo::test::BadMessageObserver observer;
  TestCreateLanguageModelClient language_model_client;
  GetAIManagerRemote()->CreateLanguageModel(
      language_model_client.BindNewPipeAndPassRemote(),
      blink::mojom::AILanguageModelCreateOptions::New(),
      /*monitor=*/mojo::NullRemote());
  EXPECT_EQ(observer.WaitForBadMessage(), "Policy or user setting disabled");
}

TEST_F(AILanguageModelTest, CreateBuiltInAIAPIsEnterprisePolicyDisabled) {
  SetBuiltInAIAPIsEnterprisePolicy(false);
  base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
  ai_manager_->CanCreateLanguageModel(
      blink::mojom::AILanguageModelCreateOptions::New(), future.GetCallback());
  EXPECT_EQ(future.Get(), blink::mojom::ModelAvailabilityCheckResult::
                              kUnavailableEnterprisePolicyDisabled);

  mojo::test::BadMessageObserver observer;
  TestCreateLanguageModelClient language_model_client;
  GetAIManagerRemote()->CreateLanguageModel(
      language_model_client.BindNewPipeAndPassRemote(),
      blink::mojom::AILanguageModelCreateOptions::New(),
      /*monitor=*/mojo::NullRemote());
  EXPECT_EQ(observer.WaitForBadMessage(), "Policy or user setting disabled");
  SetBuiltInAIAPIsEnterprisePolicy(true);
}

TEST_F(AILanguageModelTest, CreateGenAILocalEnterprisePolicyDisabled) {
  SetGenAILocalEnterprisePolicy(false);
  base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
  ai_manager_->CanCreateLanguageModel(
      blink::mojom::AILanguageModelCreateOptions::New(), future.GetCallback());
  EXPECT_EQ(future.Get(), blink::mojom::ModelAvailabilityCheckResult::
                              kUnavailableEnterprisePolicyDisabled);

  mojo::test::BadMessageObserver observer;
  TestCreateLanguageModelClient language_model_client;
  GetAIManagerRemote()->CreateLanguageModel(
      language_model_client.BindNewPipeAndPassRemote(),
      blink::mojom::AILanguageModelCreateOptions::New(),
      /*monitor=*/mojo::NullRemote());
  EXPECT_EQ(observer.WaitForBadMessage(), "Policy or user setting disabled");
  SetGenAILocalEnterprisePolicy(true);
}

TEST_F(AILanguageModelTest, CreateOnDeviceAiUserSettingDisabled) {
  SetOnDeviceAiUserSetting(false);
  base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
  ai_manager_->CanCreateLanguageModel(
      blink::mojom::AILanguageModelCreateOptions::New(), future.GetCallback());
  EXPECT_EQ(future.Get(), blink::mojom::ModelAvailabilityCheckResult::
                              kUnavailableUserSettingDisabled);

  mojo::test::BadMessageObserver observer;
  TestCreateLanguageModelClient language_model_client;
  GetAIManagerRemote()->CreateLanguageModel(
      language_model_client.BindNewPipeAndPassRemote(),
      blink::mojom::AILanguageModelCreateOptions::New(),
      /*monitor=*/mojo::NullRemote());
  EXPECT_EQ(observer.WaitForBadMessage(), "Policy or user setting disabled");
  SetOnDeviceAiUserSetting(true);
}

class AILanguageModelConfiguredMaxOutputTokensTest
    : public AILanguageModelTest {
 protected:
  optimization_guide::proto::SolutionConfig CreateSolution() override {
    auto solution = AILanguageModelTest::CreateSolution();
    solution.mutable_feature()->mutable_output_config()->set_max_output_tokens(
        kTestConfiguredMaxOutputTokens);
    return solution;
  }
};

TEST_F(AILanguageModelConfiguredMaxOutputTokensTest,
       OutputCappedByConfiguredMaxOutputTokens) {
  auto session = CreateSession();
  // Set a fake response that exceeds the configured max_output_tokens (10) but
  // is well within the context-window capacity. Without the cap, this would
  // succeed; with the cap it should trigger kErrorResponseExceedsMaxTokens.
  fake_broker_->settings().set_execute_result({std::string(15, 'a')});
  AITestUtils::TestStreamingResponder responder;
  session->Prompt(MakeInput("foo"), nullptr, std::nullopt,
                  responder.BindRemote());
  EXPECT_FALSE(responder.WaitForCompletion());
  EXPECT_EQ(responder.error_status(),
            blink::mojom::ModelStreamingResponseStatus::
                kErrorResponseExceedsMaxTokens);
}

#if !BUILDFLAG(IS_ANDROID)
class AILanguageModelWithFeatureConfigTest : public AILanguageModelTest {
 public:
  void SetupBroker() override {
    proto::PromptApiFeatureConfig prompt_api_cfg;
    prompt_api_cfg.set_default_use_case("prompt_api");
    (*prompt_api_cfg.mutable_experimental_use_cases())["v4"] =
        "prompt_api_gemma4";

    // Explicit BaseModelRecipeArgs and empty FakeBaseModelAsset::Content are
    // needed: ScenarioBuilder::AddBaseModel(name) defaults to 100 max_tokens
    // and non-empty cache weights (1015, 1016, 1017), which causes
    // FakeOnDeviceModel to emit dummy cache weight response chunks.
    constexpr uint32_t kDefaultMaxTokens = 8096;
    proto::SolutionConfig default_solution = CreateSolution();

    fake_broker_ = std::make_unique<optimization_guide::FakeManifestBroker>();
    optimization_guide::ScenarioBuilder(fake_broker_->component_state())
        .AddBaseModel(
            "base",
            optimization_guide::BaseModelRecipeArgs(
                proto::BaseModelRecipe::BACKEND_TYPE_GPU,
                proto::BaseModelRecipe::PERFORMANCE_HINT_HIGHEST_QUALITY, {},
                kDefaultMaxTokens),
            optimization_guide::FakeBaseModelAsset::Content{}, "1.0.0.0")
        .AddBaseModel(
            "gemma4_base",
            optimization_guide::BaseModelRecipeArgs(
                proto::BaseModelRecipe::BACKEND_TYPE_GPU,
                proto::BaseModelRecipe::PERFORMANCE_HINT_HIGHEST_QUALITY, {},
                kDefaultMaxTokens),
            optimization_guide::FakeBaseModelAsset::Content{}, "1.0.0.0")
        .AddUnsafeSolution("prompt_api", "base", default_solution)
        .AddUnsafeSolution("prompt_api_gemma4", "gemma4_base", default_solution)
        .SetFeatureConfig("prompt_api",
                          optimization_guide::AnyWrapProto(prompt_api_cfg))
        .Finish();

    fake_broker_->settings().performance_class =
        on_device_model::mojom::PerformanceClass::kHigh;
    fake_broker_->Startup();
  }
};

TEST_F(AILanguageModelWithFeatureConfigTest,
       CanCreateAndCreateWithManifestGemma4) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      on_device_model::features::kAIApiFoundationalModel,
      {{"model_version", "v4"}});

  fake_broker_->client().RequestAssetsFor("prompt_api_gemma4");
  ASSERT_TRUE(base::test::RunUntil([&] {
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    ai_manager_->CanCreateLanguageModel(
        blink::mojom::AILanguageModelCreateOptions::New(),
        future.GetCallback());
    return future.Get() ==
           blink::mojom::ModelAvailabilityCheckResult::kAvailable;
  }));

  // Verify CreateLanguageModel can retrieve the model successfully.
  TestCreateLanguageModelClient language_model_client;
  GetAIManagerRemote()->CreateLanguageModel(
      language_model_client.BindNewPipeAndPassRemote(),
      blink::mojom::AILanguageModelCreateOptions::New(),
      /*monitor=*/mojo::NullRemote());

  auto result = language_model_client.result().Take();
  EXPECT_TRUE(result.has_value());
}

TEST_F(AILanguageModelWithFeatureConfigTest, CanCreateBeforeDownloadGemma4) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      on_device_model::features::kAIApiFoundationalModel,
      {{"model_version", "v4"}});

  ASSERT_TRUE(fake_broker_);

  // Assets are requested for prompt_api, but since gemma4 is the configured
  // model_version, we should get kDownloadable for gemma4.
  fake_broker_->client().RequestAssetsFor("prompt_api");

  // Verify CanCreateLanguageModel check returns kDownloadable before assets are
  // requested.
  base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
  ai_manager_->CanCreateLanguageModel(
      blink::mojom::AILanguageModelCreateOptions::New(), future.GetCallback());
  EXPECT_EQ(future.Get(),
            blink::mojom::ModelAvailabilityCheckResult::kDownloadable);
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Returns create options with `thinking_effort` that also expect thought
// outputs if `include_thoughts` is true.
blink::mojom::AILanguageModelCreateOptionsPtr MakeThinkingOptions(
    ThinkingEffort thinking_effort,
    bool include_thoughts) {
  auto options = blink::mojom::AILanguageModelCreateOptions::New();
  options->thinking_effort = thinking_effort;
  if (include_thoughts) {
    auto expected_output = blink::mojom::AILanguageModelExpected::New();
    expected_output->type = blink::mojom::AILanguageModelPromptType::kThought;
    options->expected_outputs.emplace();
    options->expected_outputs->push_back(std::move(expected_output));
  }
  return options;
}

blink::mojom::AILanguageModelCreateOptionsPtr MakeThoughtInputOptions() {
  auto options = blink::mojom::AILanguageModelCreateOptions::New();
  auto expected_input = blink::mojom::AILanguageModelExpected::New();
  expected_input->type = blink::mojom::AILanguageModelPromptType::kThought;
  options->expected_inputs.emplace();
  options->expected_inputs->push_back(std::move(expected_input));
  return options;
}

TEST_F(AILanguageModelTest, ThinkingModeRequiresFeature) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(blink::features::kAIPromptAPIThinkingMode);

  // A thinking effort or thought inputs need the Thinking Mode feature.
  std::pair<const char*, blink::mojom::AILanguageModelCreateOptionsPtr>
      test_cases[] = {
          {"thinking_effort", MakeThinkingOptions(ThinkingEffort::kLow,
                                                  /*include_thoughts=*/false)},
          {"thought_inputs", MakeThoughtInputOptions()},
      };
  for (auto& [name, options] : test_cases) {
    SCOPED_TRACE(name);
    ExpectCreateOptionsUnavailable(std::move(options));
  }

  // Explicit kNone without thought outputs is allowed.
  EnsureModelIsReady();
  auto none_options = MakeThinkingOptions(ThinkingEffort::kNone,
                                          /*include_thoughts=*/false);
  {
    TestFuture<blink::mojom::ModelAvailabilityCheckResult> availability;
    GetAIManagerInterface()->CanCreateLanguageModel(none_options.Clone(),
                                                    availability.GetCallback());
    EXPECT_EQ(availability.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kAvailable);
  }
  auto session = CreateSession(std::move(none_options));

  // Thought prompt content is also rejected when the feature is disabled.
  std::vector<blink::mojom::AILanguageModelPromptPtr> prompts;
  auto prompt = blink::mojom::AILanguageModelPrompt::New();
  prompt->role = Role::kAssistant;
  prompt->content.push_back(
      blink::mojom::AILanguageModelPromptContent::NewThought("thought"));
  prompts.push_back(std::move(prompt));
  {
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(std::move(prompts), /*constraint=*/nullptr,
                    /*thinking_effort=*/std::nullopt, responder.BindRemote());
    EXPECT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::kErrorInvalidRequest);
  }

  // Explicit `kNone` is allowed; enabling thinking mid-session reports a bad
  // message.
  {
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(MakeInput("foo"), /*constraint=*/nullptr,
                    ThinkingEffort::kNone, responder.BindRemote());
    EXPECT_TRUE(responder.WaitForCompletion());
    EXPECT_THAT(responder.responses(), ElementsAre("UfooEM"));
  }
  ExpectThinkingToggleBadMessage(*session, ThinkingEffort::kLow);
}

TEST_F(AILanguageModelTest, ThoughtOutputsRequireFeatureParam) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(blink::features::kAIPromptAPIThinkingMode);
  EnsureModelIsReady();

  // Hidden thinking effort is allowed when only the base feature is enabled.
  auto hidden_options =
      MakeThinkingOptions(ThinkingEffort::kLow, /*include_thoughts=*/false);
  {
    TestFuture<blink::mojom::ModelAvailabilityCheckResult> availability;
    GetAIManagerInterface()->CanCreateLanguageModel(hidden_options.Clone(),
                                                    availability.GetCallback());
    EXPECT_EQ(availability.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kAvailable);
  }
  auto hidden_session = CreateSession(std::move(hidden_options));
  {
    AITestUtils::TestStreamingResponder responder;
    hidden_session->Prompt(MakeInput("foo"), /*constraint=*/nullptr,
                           /*thinking_effort=*/std::nullopt,
                           responder.BindRemote());
    EXPECT_TRUE(responder.WaitForCompletion());
    EXPECT_THAT(responder.thoughts(), testing::IsEmpty());
    EXPECT_THAT(responder.responses(), ElementsAre("UfooEM"));
  }

  // Requesting thought outputs is rejected unless `enable_thought_outputs` is
  // explicitly enabled, even when a thinking effort is set.
  ExpectCreateOptionsUnavailable(
      MakeThinkingOptions(ThinkingEffort::kLow, /*include_thoughts=*/true));
}

class AILanguageModelThinkingModeTest : public AILanguageModelTest {
 public:
  AILanguageModelThinkingModeTest() {
    thinking_mode_feature_list_.InitAndEnableFeatureWithParameters(
        blink::features::kAIPromptAPIThinkingMode,
        {{"enable_thought_outputs", "true"}});
  }

 protected:
  void SetTokenLimits(uint32_t max_context_tokens, uint32_t max_output_tokens) {
    auto solution = CreateSolution();
    solution.mutable_feature()->mutable_input_config()->set_max_context_tokens(
        max_context_tokens);
    solution.mutable_feature()->mutable_output_config()->set_max_output_tokens(
        max_output_tokens);
    SetSolutionConfig(std::move(solution));
  }

  // Creates a thinking session whose 20 token context is filled by the next
  // "foo" prompt ("UfooEM", 6 tokens).
  mojo::Remote<blink::mojom::AILanguageModel> CreateSessionNearContextLimit() {
    SetTokenLimits(/*max_context_tokens=*/20, /*max_output_tokens=*/4096);
    // The default fake response echoes the whole context and would not fit.
    fake_broker_->settings().set_execute_result({"hi"});
    auto session = CreateSession(
        MakeThinkingOptions(ThinkingEffort::kHigh, /*include_thoughts=*/true));
    Append(*session, MakeInput(std::string(12, 'a')));  // 14 tokens.
    return session;
  }

  // Prompts `model` with "foo" and returns the streamed thoughts.
  std::vector<std::string> PromptAndGetThoughts(
      blink::mojom::AILanguageModel& model,
      std::optional<ThinkingEffort> thinking_effort = std::nullopt) {
    AITestUtils::TestStreamingResponder responder;
    model.Prompt(MakeInput("foo"), /*constraint=*/nullptr, thinking_effort,
                 responder.BindRemote());
    EXPECT_TRUE(responder.WaitForCompletion());
    return responder.thoughts();
  }

 private:
  base::test::ScopedFeatureList thinking_mode_feature_list_;
};

TEST_F(AILanguageModelThinkingModeTest, CanCreateWithThinkingOptions) {
  EnsureModelIsReady();
  std::pair<const char*, blink::mojom::AILanguageModelCreateOptionsPtr>
      test_cases[] = {
          {"thinking_effort", MakeThinkingOptions(ThinkingEffort::kLow,
                                                  /*include_thoughts=*/false)},
          {"thought_outputs", MakeThinkingOptions(ThinkingEffort::kLow,
                                                  /*include_thoughts=*/true)},
          {"thought_inputs", MakeThoughtInputOptions()},
      };
  for (auto& [name, options] : test_cases) {
    SCOPED_TRACE(name);
    TestFuture<blink::mojom::ModelAvailabilityCheckResult> availability;
    GetAIManagerInterface()->CanCreateLanguageModel(std::move(options),
                                                    availability.GetCallback());
    EXPECT_EQ(availability.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kAvailable);
  }
}

TEST_F(AILanguageModelThinkingModeTest, ThoughtOutputsRequireThinkingEffort) {
  EnsureModelIsReady();
  auto options =
      MakeThinkingOptions(ThinkingEffort::kNone, /*include_thoughts=*/true);
  {
    SCOPED_TRACE("none");
    ExpectCreateOptionsUnavailable(options.Clone());
  }
  options->thinking_effort.reset();
  {
    SCOPED_TRACE("omitted");
    ExpectCreateOptionsUnavailable(std::move(options));
  }
}

TEST_F(AILanguageModelThinkingModeTest, EffortAndThoughtVisibility) {
  // Leave room for the default budgets and the answer.
  SetTokenLimits(/*max_context_tokens=*/4096, /*max_output_tokens=*/4096);

  const struct {
    ThinkingEffort effort;
    bool include_thoughts;
    std::vector<std::string> expected_thoughts;
  } kTestCases[] = {
      {ThinkingEffort::kNone, false, {}},
      {ThinkingEffort::kLow, true, {"Thinking (budget=512)"}},
      {ThinkingEffort::kMedium, true, {"Thinking (budget=1024)"}},
      {ThinkingEffort::kHigh, true, {"Thinking (budget=2048)"}},
      // Thoughts are dropped unless the session expects them.
      {ThinkingEffort::kHigh, false, {}},
  };
  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(testing::Message() << test_case.effort << " include_thoughts="
                                    << test_case.include_thoughts);
    auto session = CreateSession(
        MakeThinkingOptions(test_case.effort, test_case.include_thoughts));
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(MakeInput("foo"), /*constraint=*/nullptr,
                    /*thinking_effort=*/std::nullopt, responder.BindRemote());
    EXPECT_TRUE(responder.WaitForCompletion());
    EXPECT_EQ(responder.thoughts(), test_case.expected_thoughts);
    EXPECT_THAT(responder.responses(), ElementsAre("UfooEM"));
  }
}

TEST_F(AILanguageModelThinkingModeTest, FeatureParamsSetBudgets) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      blink::features::kAIPromptAPIThinkingMode,
      {{"enable_thought_outputs", "true"},
       {"thinking_effort_low_tokens", "3"},
       {"thinking_effort_medium_tokens", "6"},
       {"thinking_effort_high_tokens", "11"}});
  const std::pair<ThinkingEffort, const char*> kTestCases[] = {
      {ThinkingEffort::kLow, "Thinking (budget=3)"},
      {ThinkingEffort::kMedium, "Thinking (budget=6)"},
      {ThinkingEffort::kHigh, "Thinking (budget=11)"}};
  for (const auto& [effort, expected_thought] : kTestCases) {
    SCOPED_TRACE(testing::Message() << effort);
    auto session =
        CreateSession(MakeThinkingOptions(effort, /*include_thoughts=*/true));
    EXPECT_THAT(PromptAndGetThoughts(*session), ElementsAre(expected_thought));
  }
}

TEST_F(AILanguageModelThinkingModeTest, ManifestThinkingPresets) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      blink::features::kAIPromptAPIThinkingMode,
      {{"enable_thought_outputs", "true"},
       {"thinking_effort_low_tokens", "3"},
       {"thinking_effort_medium_tokens", "6"},
       {"thinking_effort_high_tokens", "11"}});

  // Configure custom thinking presets in manifest metadata:
  // * LOW sets an explicit budget (overrides the feature param default).
  // * MEDIUM leaves `token_budget` unset (falls back to the feature param
  //   default).
  // * HIGH is omitted (falls back to the feature param default).
  SetSolutionConfig([&]() {
    auto solution = CreateSolution();
    solution.mutable_feature()->mutable_input_config()->set_max_context_tokens(
        4096);
    solution.mutable_feature()->mutable_output_config()->set_max_output_tokens(
        4096);
    optimization_guide::proto::PromptApiMetadata metadata;

    auto* preset_low = metadata.add_thinking_presets();
    preset_low->set_effort(
        optimization_guide::proto::PROMPT_API_THINKING_EFFORT_LOW);
    preset_low->set_token_budget(128);

    auto* preset_medium = metadata.add_thinking_presets();
    preset_medium->set_effort(
        optimization_guide::proto::PROMPT_API_THINKING_EFFORT_MEDIUM);

    *solution.mutable_feature()->mutable_feature_metadata() =
        optimization_guide::AnyWrapProto(metadata);
    return solution;
  }());

  static constexpr std::pair<ThinkingEffort, const char*> kTestCases[] = {
      {ThinkingEffort::kLow, "Thinking (budget=128)"},
      {ThinkingEffort::kMedium, "Thinking (budget=6)"},
      {ThinkingEffort::kHigh, "Thinking (budget=11)"}};
  for (const auto& [effort, expected_thought] : kTestCases) {
    SCOPED_TRACE(testing::Message() << effort);
    auto session =
        CreateSession(MakeThinkingOptions(effort, /*include_thoughts=*/true));
    EXPECT_THAT(PromptAndGetThoughts(*session), ElementsAre(expected_thought));
  }

  // Non positive preset budgets turn thinking off, and large preset budgets are
  // clamped to reserve answer tokens.
  SetSolutionConfig([&]() {
    auto solution = CreateSolution();
    solution.mutable_feature()->mutable_input_config()->set_max_context_tokens(
        4096);
    solution.mutable_feature()->mutable_output_config()->set_max_output_tokens(
        1024);
    optimization_guide::proto::PromptApiMetadata metadata;

    auto* preset_low = metadata.add_thinking_presets();
    preset_low->set_effort(
        optimization_guide::proto::PROMPT_API_THINKING_EFFORT_LOW);
    preset_low->set_token_budget(0);

    auto* preset_medium = metadata.add_thinking_presets();
    preset_medium->set_effort(
        optimization_guide::proto::PROMPT_API_THINKING_EFFORT_MEDIUM);
    preset_medium->set_token_budget(-5);

    auto* preset_high = metadata.add_thinking_presets();
    preset_high->set_effort(
        optimization_guide::proto::PROMPT_API_THINKING_EFFORT_HIGH);
    preset_high->set_token_budget(8192);

    *solution.mutable_feature()->mutable_feature_metadata() =
        optimization_guide::AnyWrapProto(metadata);
    return solution;
  }());

  for (ThinkingEffort effort :
       {ThinkingEffort::kLow, ThinkingEffort::kMedium}) {
    SCOPED_TRACE(testing::Message() << effort);
    auto session =
        CreateSession(MakeThinkingOptions(effort, /*include_thoughts=*/true));
    EXPECT_THAT(PromptAndGetThoughts(*session), testing::IsEmpty());
  }
  {
    auto session = CreateSession(
        MakeThinkingOptions(ThinkingEffort::kHigh, /*include_thoughts=*/true));
    EXPECT_THAT(PromptAndGetThoughts(*session),
                ElementsAre("Thinking (budget=768)"));
  }
}

TEST_F(AILanguageModelThinkingModeTest, NonPositiveBudgetTurnsThinkingOff) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      blink::features::kAIPromptAPIThinkingMode,
      {{"enable_thought_outputs", "true"},
       {"thinking_effort_low_tokens", "0"},
       {"thinking_effort_high_tokens", "-1"}});
  for (ThinkingEffort effort : {ThinkingEffort::kLow, ThinkingEffort::kHigh}) {
    SCOPED_TRACE(testing::Message() << effort);
    auto session =
        CreateSession(MakeThinkingOptions(effort, /*include_thoughts=*/true));
    EXPECT_THAT(PromptAndGetThoughts(*session), testing::IsEmpty());
  }
}

TEST_F(AILanguageModelThinkingModeTest, SmallOutputLimitClampsBudget) {
  SetTokenLimits(/*max_context_tokens=*/4096, /*max_output_tokens=*/300);
  // With fewer than 512 output tokens, half of them are kept for the answer,
  // so the high budget, 2048, is clamped to 150.
  auto session = CreateSession(
      MakeThinkingOptions(ThinkingEffort::kHigh, /*include_thoughts=*/true));
  EXPECT_THAT(PromptAndGetThoughts(*session),
              ElementsAre("Thinking (budget=150)"));
}

TEST_F(AILanguageModelThinkingModeTest, SmallContextClampsBudget) {
  SetTokenLimits(/*max_context_tokens=*/1030, /*max_output_tokens=*/4096);
  // The prompt ("UfooEM", 6 tokens) leaves 1024 context tokens, so the output
  // limit is 1123 (1024 + 100 buffer - 1), clamping the 2048 high budget to
  // 867 (1123 - 256 reserved for the answer).
  auto session = CreateSession(
      MakeThinkingOptions(ThinkingEffort::kHigh, /*include_thoughts=*/true));
  EXPECT_THAT(PromptAndGetThoughts(*session),
              ElementsAre("Thinking (budget=867)"));
}

TEST_F(AILanguageModelThinkingModeTest, FullContextKeepsThinkingOn) {
  // Only the output buffer of 100 is left, so the output limit is 99 (100 - 1);
  // half is kept for the answer (99 - 49 = 50).
  auto session = CreateSessionNearContextLimit();
  EXPECT_THAT(PromptAndGetThoughts(*session),
              ElementsAre("Thinking (budget=50)"));
}

TEST_F(AILanguageModelThinkingModeTest, FullContextWithoutBufferFails) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kAILanguageModelOverrideConfiguration,
      {{"ai_language_model_output_buffer", "0"}});
  // The output limit is 1, so any response reaches it and fails.
  auto session = CreateSessionNearContextLimit();
  AITestUtils::TestStreamingResponder responder;
  session->Prompt(MakeInput("foo"), /*constraint=*/nullptr,
                  /*thinking_effort=*/std::nullopt, responder.BindRemote());
  EXPECT_FALSE(responder.WaitForCompletion());
  EXPECT_THAT(responder.thoughts(), ElementsAre("Thinking (budget=1)"));
  EXPECT_EQ(responder.error_status(),
            blink::mojom::ModelStreamingResponseStatus::
                kErrorResponseExceedsMaxTokens);
}

TEST_F(AILanguageModelThinkingModeTest, PromptOverridesThinkingEffort) {
  // Small budgets that fit the test context.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      blink::features::kAIPromptAPIThinkingMode,
      {{"enable_thought_outputs", "true"},
       {"thinking_effort_low_tokens", "3"},
       {"thinking_effort_medium_tokens", "6"},
       {"thinking_effort_high_tokens", "11"}});
  auto session = CreateSession(
      MakeThinkingOptions(ThinkingEffort::kMedium, /*include_thoughts=*/true));
  // A prompt on a thinking session can adjust between active efforts for that
  // prompt only, without changing the session default.
  const struct {
    const char* name;
    std::optional<ThinkingEffort> effort;
    std::vector<std::string> expected_thoughts;
  } kTestCases[] = {
      {"default_first", std::nullopt, {"Thinking (budget=6)"}},
      {"override_high", ThinkingEffort::kHigh, {"Thinking (budget=11)"}},
      {"override_low", ThinkingEffort::kLow, {"Thinking (budget=3)"}},
      {"default_again", std::nullopt, {"Thinking (budget=6)"}},
  };
  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(test_case.name);
    EXPECT_EQ(PromptAndGetThoughts(*session, test_case.effort),
              test_case.expected_thoughts);
  }

  // Disabling thinking mid-session reports a bad message.
  ExpectThinkingToggleBadMessage(*session, ThinkingEffort::kNone);

  // On a non-thinking session (default or explicit `kNone`), explicit `kNone`
  // is allowed and enabling thinking mid-session reports a bad message.
  std::pair<const char*, blink::mojom::AILanguageModelCreateOptionsPtr>
      non_thinking_cases[] = {
          {"default", blink::mojom::AILanguageModelCreateOptions::New()},
          {"none", MakeThinkingOptions(ThinkingEffort::kNone,
                                       /*include_thoughts=*/false)},
      };
  for (auto& [name, options] : non_thinking_cases) {
    SCOPED_TRACE(name);
    auto non_thinking_session = CreateSession(std::move(options));
    EXPECT_THAT(
        PromptAndGetThoughts(*non_thinking_session, ThinkingEffort::kNone),
        testing::IsEmpty());
    ExpectThinkingToggleBadMessage(*non_thinking_session, ThinkingEffort::kLow);
  }
}

TEST_F(AILanguageModelThinkingModeTest, StripsInputThoughts) {
  auto session = CreateSession();

  std::vector<blink::mojom::AILanguageModelPromptPtr> prompts;
  auto thought_only_prompt = blink::mojom::AILanguageModelPrompt::New();
  thought_only_prompt->role = Role::kAssistant;
  thought_only_prompt->content.push_back(
      blink::mojom::AILanguageModelPromptContent::NewThought("thought only"));
  prompts.push_back(std::move(thought_only_prompt));
  prompts.push_back(MakePrompt(Role::kUser, "next"));

  auto assistant_prompt = blink::mojom::AILanguageModelPrompt::New();
  assistant_prompt->role = Role::kAssistant;
  assistant_prompt->content.push_back(
      blink::mojom::AILanguageModelPromptContent::NewThought("saved thought"));
  assistant_prompt->content.push_back(
      blink::mojom::AILanguageModelPromptContent::NewText("visible answer"));
  prompts.push_back(std::move(assistant_prompt));
  prompts.push_back(MakePrompt(Role::kUser, "follow up"));

  EXPECT_THAT(Prompt(*session, std::move(prompts)),
              ElementsAre("MEUnextEMvisible answerEUfollow upEM"));
}

TEST_F(AILanguageModelThinkingModeTest, RejectsNonAssistantInputThoughts) {
  auto session = CreateSession();

  for (Role role : {Role::kUser, Role::kSystem}) {
    SCOPED_TRACE(testing::Message() << role);
    std::vector<blink::mojom::AILanguageModelPromptPtr> prompts;
    auto prompt = blink::mojom::AILanguageModelPrompt::New();
    prompt->role = role;
    prompt->content.push_back(
        blink::mojom::AILanguageModelPromptContent::NewThought("thought"));
    prompts.push_back(std::move(prompt));

    AITestUtils::TestStreamingResponder responder;
    session->Prompt(std::move(prompts), /*constraint=*/nullptr,
                    /*thinking_effort=*/std::nullopt, responder.BindRemote());
    EXPECT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::kErrorInvalidRequest);
  }
}

TEST_F(AILanguageModelThinkingModeTest, InstanceInfo) {
  constexpr auto kThought = blink::mojom::AILanguageModelPromptType::kThought;

  // Thought inputs are accepted, but thought outputs need to be expected.
  {
    TestCreateLanguageModelClient client;
    GetAIManagerRemote()->CreateLanguageModel(
        client.BindNewPipeAndPassRemote(),
        blink::mojom::AILanguageModelCreateOptions::New(),
        /*monitor=*/mojo::NullRemote());
    auto result = client.result().Take();
    ASSERT_OK(result);
    const auto& info = *result.value().info;
    EXPECT_THAT(info.input_types,
                testing::Optional(testing::Contains(kThought)));
    EXPECT_THAT(info.output_types,
                testing::Optional(testing::Not(testing::Contains(kThought))));
    EXPECT_EQ(info.thinking_effort, ThinkingEffort::kNone);
  }

  // A fork keeps the thinking effort and the thought outputs.
  auto session = CreateSession(
      MakeThinkingOptions(ThinkingEffort::kLow, /*include_thoughts=*/true));
  TestCreateLanguageModelClient fork_client;
  session->Fork(fork_client.BindNewPipeAndPassRemote());
  auto fork_result = fork_client.result().Take();
  ASSERT_OK(fork_result);
  const auto& fork_info = *fork_result.value().info;
  EXPECT_THAT(fork_info.output_types,
              testing::Optional(testing::Contains(kThought)));
  EXPECT_EQ(fork_info.thinking_effort, ThinkingEffort::kLow);
}

TEST_F(AILanguageModelThinkingModeTest, ThoughtsCountTowardMaxOutputTokens) {
  SetTokenLimits(/*max_context_tokens=*/7200, /*max_output_tokens=*/1024);
  // The 1010 character answer and the EOS token, 1011 output tokens, fit in
  // `max_output_tokens` (1024) without thinking.
  fake_broker_->settings().set_execute_result({std::string(1010, 'a')});
  Prompt(*CreateSession(), MakeInput("foo"));

  // The high budget, 2048, is clamped to leave 256 answer tokens within
  // `max_output_tokens` (1024 - 256 = 768). The thought chunk and channel
  // delimiter slack count toward `max_output_tokens`, even when the thoughts
  // are hidden, so the output is too long.
  const struct {
    bool include_thoughts;
    std::vector<std::string> expected_thoughts;
  } kTestCases[] = {
      {true, {"Thinking (budget=768)"}},
      {false, {}},
  };
  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(testing::Message()
                 << "include_thoughts=" << test_case.include_thoughts);
    auto session = CreateSession(
        MakeThinkingOptions(ThinkingEffort::kHigh, test_case.include_thoughts));
    AITestUtils::TestStreamingResponder responder;
    session->Prompt(MakeInput("foo"), /*constraint=*/nullptr,
                    /*thinking_effort=*/std::nullopt, responder.BindRemote());
    EXPECT_FALSE(responder.WaitForCompletion());
    EXPECT_EQ(responder.thoughts(), test_case.expected_thoughts);
    EXPECT_EQ(responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::
                  kErrorResponseExceedsMaxTokens);
  }
}

TEST_F(AILanguageModelThinkingModeTest, ThinkingEffortTelemetry) {
  fake_broker_->settings().set_execute_result({"hi"});
  base::HistogramTester histogram_tester;

  // Default session: `Prompt()` records `kNone`; `Append()` and rejected
  // prompts record nothing.
  auto default_session = CreateSession();
  Prompt(*default_session, MakeInput("foo"));
  Append(*default_session, MakeInput("bar"));
  {
    AITestUtils::TestStreamingResponder rejected_responder;
    default_session->Prompt(MakeInput(std::string(kTestMaxTokens + 1, 'a')),
                            /*constraint=*/nullptr,
                            /*thinking_effort=*/std::nullopt,
                            rejected_responder.BindRemote());
    EXPECT_FALSE(rejected_responder.WaitForCompletion());
    EXPECT_EQ(rejected_responder.error_status(),
              blink::mojom::ModelStreamingResponseStatus::kErrorInputTooLarge);
  }

  // Session created with `kMedium`: `Prompt()` without override records
  // `kMedium`, overrides record the overridden effort, `Fork()` preserves
  // `kMedium`, and context overflow replay does not double count.
  auto thinking_session = CreateSession(
      MakeThinkingOptions(ThinkingEffort::kMedium, /*include_thoughts=*/false));
  Prompt(*thinking_session, MakeInput("foo"));
  PromptAndGetThoughts(*thinking_session, ThinkingEffort::kHigh);
  auto cloned_session = Fork(*thinking_session);
  Prompt(*cloned_session, MakeInput("baz"));

  AITestUtils::TestStreamingResponder overflow_responder;
  thinking_session->Prompt(MakeInput(std::string(kTestMaxTokens - 20, 'a')),
                           /*constraint=*/nullptr, ThinkingEffort::kLow,
                           overflow_responder.BindRemote());
  overflow_responder.WaitForContextOverflow();
  EXPECT_TRUE(overflow_responder.WaitForCompletion());

  histogram_tester.ExpectBucketCount("AI.Session.LanguageModel.ThinkingEffort",
                                     ThinkingEffort::kNone, 1);
  histogram_tester.ExpectBucketCount("AI.Session.LanguageModel.ThinkingEffort",
                                     ThinkingEffort::kLow, 1);
  histogram_tester.ExpectBucketCount("AI.Session.LanguageModel.ThinkingEffort",
                                     ThinkingEffort::kMedium, 2);
  histogram_tester.ExpectBucketCount("AI.Session.LanguageModel.ThinkingEffort",
                                     ThinkingEffort::kHigh, 1);
  histogram_tester.ExpectTotalCount("AI.Session.LanguageModel.ThinkingEffort",
                                    5);
}

TEST_F(AILanguageModelThinkingModeTest, SessionParamsThinkingCapabilityGating) {
  SetTokenLimits(/*max_context_tokens=*/4096, /*max_output_tokens=*/4096);
  const auto& recorded = fake_broker_->settings().recorded_session_params;

  fake_broker_->settings().recorded_session_params.clear();
  auto default_session = CreateSession();
  ASSERT_EQ(recorded.size(), 1u);
  EXPECT_FALSE(recorded[0]->capabilities.Has(
      on_device_model::CapabilityFlags::kThinking));

  fake_broker_->settings().recorded_session_params.clear();
  auto none_session = CreateSession(
      MakeThinkingOptions(ThinkingEffort::kNone, /*include_thoughts=*/false));
  ASSERT_EQ(recorded.size(), 1u);
  EXPECT_FALSE(recorded[0]->capabilities.Has(
      on_device_model::CapabilityFlags::kThinking));

  fake_broker_->settings().recorded_session_params.clear();
  auto active_session = CreateSession(
      MakeThinkingOptions(ThinkingEffort::kLow, /*include_thoughts=*/true));
  ASSERT_EQ(recorded.size(), 1u);
  EXPECT_TRUE(recorded[0]->capabilities.Has(
      on_device_model::CapabilityFlags::kThinking));
}

TEST_F(AILanguageModelThinkingModeTest, ForkPreservesSessionThinking) {
  SetTokenLimits(/*max_context_tokens=*/4096, /*max_output_tokens=*/4096);
  auto session = CreateSession(
      MakeThinkingOptions(ThinkingEffort::kLow, /*include_thoughts=*/true));

  auto cloned = Fork(*session);
  EXPECT_THAT(PromptAndGetThoughts(*cloned),
              ElementsAre("Thinking (budget=512)"));
  ExpectThinkingToggleBadMessage(*cloned, ThinkingEffort::kNone);
}

TEST_F(AILanguageModelThinkingModeTest,
       ServiceCrashRecoveryPreservesSessionThinking) {
  SetTokenLimits(/*max_context_tokens=*/4096, /*max_output_tokens=*/4096);
  auto session = CreateSession(
      MakeThinkingOptions(ThinkingEffort::kLow, /*include_thoughts=*/true));

  const auto& recorded = fake_broker_->settings().recorded_session_params;
  fake_broker_->settings().recorded_session_params.clear();
  fake_broker_->launcher().CrashService();
  task_environment()->RunUntilIdle();

  EXPECT_THAT(PromptAndGetThoughts(*session),
              ElementsAre("Thinking (budget=512)"));
  ASSERT_EQ(recorded.size(), 1u);
  EXPECT_TRUE(recorded[0]->capabilities.Has(
      on_device_model::CapabilityFlags::kThinking));
}

TEST_F(AILanguageModelTest, RepetitionGuardDetectOnlyAndHaltTelemetry) {
  using Outcome = AILanguageModel::RepetitionGuardOutcome;
  using Result = optimization_guide::OnDeviceRequestTelemetryLogger::Result;
  constexpr auto kLowQuality =
      blink::mojom::ModelStreamingResponseStatus::kErrorResponseLowQuality;
  constexpr char kOutcomeHistogram[] =
      "AI.Session.LanguageModel.RepetitionGuardOutcome";

  // Fake counts 1 token/byte: 12-chunk loop (120B) completes below
  // max_output_tokens=150, while a 16-chunk loop (160B) truncates at the limit.
  SetSolutionConfig([&]() {
    auto solution_config = CreateSolution();
    solution_config.mutable_feature()
        ->mutable_input_config()
        ->set_max_context_tokens(512);
    solution_config.mutable_feature()
        ->mutable_output_config()
        ->set_max_output_tokens(150);
    solution_config.mutable_model_versions()
        ->mutable_on_device_model_service_version()
        ->mutable_on_device_base_model_metadata()
        ->set_base_model_name("gemma4_component");
    return solution_config;
  }());

  const std::vector<std::string> repeating_chunks = MakeRepeatingLoopChunks();
  std::vector<std::string> constrained_repeating_chunks = {
      "Hint: constrained_decoding ", "Constraint: regex .*"};
  constrained_repeating_chunks.insert(constrained_repeating_chunks.end(),
                                      repeating_chunks.begin(),
                                      repeating_chunks.end());

  // Default behavior: detection-only telemetry records distinct outcomes for
  // no repeats, repeats completing normally, and repeats truncated at max
  // tokens, while skipping constrained responses.
  {
    auto session = CreateSession();
    base::HistogramTester histogram_tester;

    EXPECT_THAT(Prompt(*session, MakeInput("normal")),
                ElementsAre("UnormalEM"));
    histogram_tester.ExpectBucketCount(kOutcomeHistogram, Outcome::kNoRepeats,
                                       1);

    fake_broker_->settings().set_execute_result(repeating_chunks);
    EXPECT_THAT(Prompt(*session, MakeInput("tags")),
                ElementsAreArray(repeating_chunks));
    histogram_tester.ExpectBucketCount(kOutcomeHistogram,
                                       Outcome::kRepeatsCompleted, 1);

    {
      fake_broker_->settings().set_execute_result(
          std::vector<std::string>(16, "#PetHacks "));
      AITestUtils::TestStreamingResponder responder;
      session->Prompt(MakeInput("truncated"), /*constraint=*/nullptr,
                      /*thinking_effort=*/std::nullopt, responder.BindRemote());
      EXPECT_FALSE(responder.WaitForCompletion());
      EXPECT_EQ(responder.error_status(),
                blink::mojom::ModelStreamingResponseStatus::
                    kErrorResponseExceedsMaxTokens);
    }
    histogram_tester.ExpectBucketCount(kOutcomeHistogram,
                                       Outcome::kRepeatsTruncated, 1);
    histogram_tester.ExpectUniqueSample(
        "OptimizationGuide.ModelExecution.OnDeviceExecuteModelResult.PromptApi",
        Result::kUsedOnDevice, 3);

    fake_broker_->settings().set_execute_result(repeating_chunks);
    EXPECT_THAT(
        Prompt(*session, MakeInput("constrained"),
               on_device_model::mojom::ResponseConstraint::NewRegex(".*")),
        ElementsAreArray(constrained_repeating_chunks));
    histogram_tester.ExpectTotalCount(kOutcomeHistogram, 3);
  }

  // Disabling the feature stops detection and telemetry.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(
        features::kAILanguageModelRepetitionGuard);
    auto session = CreateSession();
    base::HistogramTester histogram_tester;
    fake_broker_->settings().set_execute_result(repeating_chunks);
    EXPECT_THAT(Prompt(*session, MakeInput("disabled")),
                ElementsAreArray(repeating_chunks));
    histogram_tester.ExpectTotalCount(kOutcomeHistogram, 0);
  }

  // Enabling `halt` terminates unconstrained loops, records failure telemetry,
  // skips constrained responses, and leaves session context clean.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kAILanguageModelRepetitionGuard, {{"halt", "true"}});
  fake_broker_->settings().set_execute_result({});

  auto session = CreateSession();
  EXPECT_THAT(Prompt(*session, MakeInput("first")), ElementsAre("UfirstEM"));

  base::HistogramTester histogram_tester;
  ExpectPromptHaltedForRepetition(*session, repeating_chunks, 9u);
  histogram_tester.ExpectUniqueSample(kOutcomeHistogram, Outcome::kHalted, 1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceExecuteModelResult.PromptApi",
      Result::kResponseHadRepeats, 1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution.OnDeviceExecuteModelResult.PromptApi."
      "Gemma4",
      Result::kResponseHadRepeats, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.ModelExecution.OnDeviceModelCompleted", 0);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.ModelExecution.OnDeviceModelCompleted.PromptApi", 0);

  // Both prompts fail because the fake replays the same looping result; verify
  // the queued prompt drains cleanly without deadlock and aborted turns are not
  // committed to session context.
  {
    AITestUtils::TestStreamingResponder first;
    AITestUtils::TestStreamingResponder queued;
    session->Prompt(MakeInput("loop"), /*constraint=*/nullptr,
                    /*thinking_effort=*/std::nullopt, first.BindRemote());
    session->Prompt(MakeInput("queued"), /*constraint=*/nullptr,
                    /*thinking_effort=*/std::nullopt, queued.BindRemote());
    EXPECT_FALSE(first.WaitForCompletion());
    EXPECT_EQ(first.error_status(), kLowQuality);
    EXPECT_FALSE(queued.WaitForCompletion());
    EXPECT_EQ(queued.error_status(), kLowQuality);
  }
  fake_broker_->settings().set_execute_result({});
  EXPECT_THAT(Prompt(*session, MakeInput("next")),
              ElementsAre("UfirstEM", "UnextEM"));

  fake_broker_->settings().set_execute_result(repeating_chunks);
  EXPECT_THAT(
      Prompt(*session, MakeInput("constrained_halt"),
             on_device_model::mojom::ResponseConstraint::NewRegex(".*")),
      ElementsAreArray(constrained_repeating_chunks));
}

TEST_F(AILanguageModelTest, RepetitionGuardRespectsThresholdsAndBoundedWindow) {
  SetSolutionConfig([&]() {
    auto solution_config = CreateSolution();
    solution_config.mutable_feature()
        ->mutable_input_config()
        ->set_max_context_tokens(4096);
    solution_config.mutable_feature()
        ->mutable_output_config()
        ->set_max_output_tokens(4096);
    return solution_config;
  }());

  const std::vector<std::string> kFourRepeats(4, "twenty-char-phrase!!");

  // Below default thresholds: 4 repeats (< 5) and an 80-byte divider (< 100B)
  // pass, while chunk-unaligned 7-byte slices across a 10-byte loop still halt
  // once 5 copies of the 20-byte double period accumulate (chunk 15, 105B).
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        features::kAILanguageModelRepetitionGuard, {{"halt", "true"}});
    auto session = CreateSession();

    fake_broker_->settings().set_execute_result(kFourRepeats);
    EXPECT_EQ(Prompt(*session, MakeInput("a")).size(), 4u);

    fake_broker_->settings().set_execute_result({std::string(80, '-')});
    EXPECT_THAT(Prompt(*session, MakeInput("b")),
                ElementsAre(std::string(80, '-')));

    std::string loop = base::JoinString(MakeRepeatingLoopChunks(), "");
    std::vector<std::string> unaligned;
    for (size_t i = 0; i < loop.size(); i += 7) {
      unaligned.push_back(loop.substr(i, 7));
    }
    ExpectPromptHaltedForRepetition(*session, unaligned, 14u);
  }

  // Custom Finch thresholds take effect: lowering `min_consecutive_repeats` to
  // 4 halts `kFourRepeats` on the 4th chunk.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        features::kAILanguageModelRepetitionGuard,
        {{"halt", "true"},
         {"min_repeat_bytes", "20"},
         {"min_consecutive_repeats", "4"}});
    auto session = CreateSession();
    ExpectPromptHaltedForRepetition(*session, kFourRepeats, 3u);
  }

  // Bounded 2048-byte trailing window: a 2052-byte non-repeating multi-byte
  // UTF-8 prefix plus a 100-byte repeat (text.size() > 2048) triggers even
  // when `remove_prefix()` slices mid-codepoint inside the UTF-8 prefix.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        features::kAILanguageModelRepetitionGuard, {{"halt", "true"}});
    auto session = CreateSession();

    std::string utf8_prefix;
    for (int i = 0; i < 342; ++i) {
      utf8_prefix += base::StringPrintf("\xE3\x81\x82%03d", i);
    }
    std::vector<std::string> prefixed_repeat(6, "twenty-char-phrase!!");
    prefixed_repeat[0] = std::move(utf8_prefix);
    ExpectPromptHaltedForRepetition(*session, prefixed_repeat, 5u);
  }

  // Unmatchable or invalid Finch params safely disable the guard.
  const base::FieldTrialParams kDisabledConfigs[] = {
      {{"halt", "true"},
       {"min_repeat_bytes", "513"},
       {"min_consecutive_repeats", "4"}},
      {{"halt", "true"},
       {"min_repeat_bytes", "20"},
       {"min_consecutive_repeats", "1"}},
      {{"halt", "true"},
       {"min_repeat_bytes", "0"},
       {"min_consecutive_repeats", "4"}},
  };
  const std::vector<std::string> repeating_chunks = MakeRepeatingLoopChunks();
  for (size_t i = 0; const auto& params : kDisabledConfigs) {
    SCOPED_TRACE(testing::Message() << "disabled config index " << i++);
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        features::kAILanguageModelRepetitionGuard, params);
    auto session = CreateSession();
    base::HistogramTester histogram_tester;
    fake_broker_->settings().set_execute_result(repeating_chunks);
    EXPECT_THAT(Prompt(*session, MakeInput("d")),
                ElementsAreArray(repeating_chunks));
    histogram_tester.ExpectTotalCount(
        "AI.Session.LanguageModel.RepetitionGuardOutcome", 0);
  }
}

// Thought chunks stream cleanly without shifting the visible-text loop halt.
TEST_F(AILanguageModelThinkingModeTest,
       RepetitionGuardHaltsTextLoopAfterThoughts) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kAILanguageModelRepetitionGuard, {{"halt", "true"}});
  SetTokenLimits(/*max_context_tokens=*/4096, /*max_output_tokens=*/4096);

  auto session = CreateSession(
      MakeThinkingOptions(ThinkingEffort::kLow, /*include_thoughts=*/true));
  std::vector<std::string> thoughts;
  ExpectPromptHaltedForRepetition(*session, MakeRepeatingLoopChunks(), 9u,
                                  &thoughts);
  EXPECT_THAT(thoughts, ElementsAre("Thinking (budget=512)"));
}

}  // namespace
