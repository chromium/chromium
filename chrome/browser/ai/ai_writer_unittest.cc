// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ai/ai_writer.h"

#include <memory>
#include <string_view>

#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/test/bind.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/protobuf_matchers.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "chrome/browser/ai/ai_test_utils.h"
#include "chrome/browser/optimization_guide/mock_optimization_guide_keyed_service.h"
#include "components/optimization_guide/core/model_execution/configs/substitution_builder.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/test/scenario_builder.h"
#include "components/optimization_guide/core/model_execution/test/feature_config_builder.h"
#include "components/optimization_guide/core/model_execution/test/mock_on_device_capability.h"
#include "components/optimization_guide/core/optimization_guide_proto_util.h"
#include "components/optimization_guide/core/optimization_guide_util.h"
#include "components/optimization_guide/proto/feature_configs.pb.h"
#include "components/optimization_guide/proto/features/writing_assistance_api.pb.h"
#include "components/optimization_guide/proto/string_value.pb.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom.h"
#include "services/on_device_model/public/cpp/features.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/mojom/ai/ai_manager.mojom.h"
#include "third_party/blink/public/mojom/ai/model_streaming_responder.mojom.h"

namespace {

namespace proto = ::optimization_guide::proto;

using ::base::test::TestFuture;
using ::blink::mojom::AILanguageCode;
using ::blink::mojom::AILanguageCodePtr;
using ::on_device_model::mojom::PerformanceClass;
using ::optimization_guide::FieldSubstitution;
using ::optimization_guide::ProtoField;
using ::optimization_guide::StringValueField;
using ::optimization_guide::proto::WritingAssistanceApiRequest;
using ::optimization_guide::proto::WritingAssistanceApiResponse;
using ::testing::_;
using ::testing::ElementsAre;
using ::testing::ElementsAreArray;
using ::testing::HasSubstr;
using ::testing::Not;

constexpr std::string_view kSharedContextString = "test shared context";
constexpr std::string_view kContextString = "test context";
constexpr std::string_view kInputString = "input string";

struct Error {
  blink::mojom::AIManagerCreateClientError error;
  blink::mojom::QuotaErrorInfoPtr quota_error_info;
};

using CreateWriterResult =
    base::expected<mojo::PendingRemote<blink::mojom::AIWriter>, Error>;

class TestCreateWriterClient
    : public blink::mojom::AIManagerCreateWriterClient {
 public:
  TestCreateWriterClient() = default;
  ~TestCreateWriterClient() override = default;
  TestCreateWriterClient(const TestCreateWriterClient&) = delete;
  TestCreateWriterClient& operator=(const TestCreateWriterClient&) = delete;

  mojo::PendingRemote<blink::mojom::AIManagerCreateWriterClient>
  BindNewPipeAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  void OnResult(mojo::PendingRemote<::blink::mojom::AIWriter> writer,
                uint64_t context_window,
                uint64_t context_usage) override {
    context_window_ = context_window;
    context_usage_ = context_usage;
    result_.SetValue(std::move(writer));
  }

  void OnError(blink::mojom::AIManagerCreateClientError error,
               blink::mojom::QuotaErrorInfoPtr quota_error_info) override {
    result_.SetValue(
        base::unexpected(Error{error, std::move(quota_error_info)}));
  }

  TestFuture<CreateWriterResult>& result() { return result_; }
  uint64_t context_window() const { return context_window_; }
  uint64_t context_usage() const { return context_usage_; }

 private:
  TestFuture<CreateWriterResult> result_;
  uint64_t context_window_ = 0;
  uint64_t context_usage_ = 0;
  mojo::Receiver<blink::mojom::AIManagerCreateWriterClient> receiver_{this};
};

blink::mojom::AIWriterCreateOptionsPtr GetDefaultOptions() {
  return blink::mojom::AIWriterCreateOptions::New(
      std::string(kSharedContextString), blink::mojom::AIWriterTone::kNeutral,
      blink::mojom::AIWriterFormat::kPlainText,
      blink::mojom::AIWriterLength::kMedium,
      /*expected_input_languages=*/std::vector<AILanguageCodePtr>(),
      /*expected_context_languages=*/std::vector<AILanguageCodePtr>(),
      /*output_language=*/AILanguageCode::New(""));
}

// Returns the test feature config. If `prefill_shared_context` is true,
// `shared_context` is rendered via `input_context_substitutions` (prefilled at
// session creation) instead of `execute_substitutions`.
optimization_guide::proto::OnDeviceModelExecutionFeatureConfig
CreateWriterConfig(bool prefill_shared_context = false) {
  optimization_guide::proto::OnDeviceModelExecutionFeatureConfig config;
  config.set_feature(optimization_guide::proto::ModelExecutionFeature::
                         MODEL_EXECUTION_FEATURE_WRITING_ASSISTANCE_API);

  auto& input_config = *config.mutable_input_config();
  input_config.set_request_base_name(
      WritingAssistanceApiRequest().GetTypeName());
  input_config.set_max_execute_tokens(
      blink::mojom::kWritingAssistanceMaxInputTokenSize);

  const auto shared_context = FieldSubstitution(
      "%s",
      ProtoField({WritingAssistanceApiRequest::kSharedContextFieldNumber}));
  if (prefill_shared_context) {
    *input_config.add_input_context_substitutions() = shared_context;
  } else {
    // Order `shared_context` first so session creation renders it before
    // stopping at the per-call fields `ToInitialRequest()` marks pending.
    *input_config.add_execute_substitutions() = shared_context;
  }
  *input_config.add_execute_substitutions() = FieldSubstitution(
      "%s", ProtoField({WritingAssistanceApiRequest::kContextFieldNumber}));
  *input_config.add_execute_substitutions() = FieldSubstitution(
      "%s",
      ProtoField({WritingAssistanceApiRequest::kInstructionsFieldNumber}));

  auto& output_config = *config.mutable_output_config();
  output_config.set_proto_type(WritingAssistanceApiResponse().GetTypeName());
  *output_config.mutable_proto_field() = optimization_guide::ProtoField({1});

  return config;
}

class AIWriterTest : public AITestUtils::AITestBase {
 public:
  AIWriterTest() {
    scoped_feature_list_.InitAndEnableFeature(blink::features::kAIWriterAPI);
  }

 protected:
  proto::SolutionConfig CreateSolution() override {
    return CreateSolution(/*prefill_shared_context=*/false);
  }

  proto::SolutionConfig CreateSolution(bool prefill_shared_context) {
    proto::SolutionConfig solution_config;
    *solution_config.mutable_feature() =
        CreateWriterConfig(prefill_shared_context);
    return solution_config;
  }

  mojo::Remote<blink::mojom::AIWriter> GetAIWriterRemote(
      blink::mojom::AIWriterCreateOptionsPtr options = GetDefaultOptions()) {
    TestCreateWriterClient create_writer_client;
    GetAIManagerRemote()->CreateWriter(
        create_writer_client.BindNewPipeAndPassRemote(), std::move(options),
        /*monitor=*/mojo::NullRemote());

    CreateWriterResult result = create_writer_client.result().Take();
    EXPECT_OK(result);
    return mojo::Remote<blink::mojom::AIWriter>(std::move(result.value()));
  }

  void RunSimpleWriteTest(blink::mojom::AIWriterTone tone,
                          blink::mojom::AIWriterFormat format,
                          blink::mojom::AIWriterLength length) {
    fake_broker_->settings().set_execute_result({"Result text"});

    const auto options = blink::mojom::AIWriterCreateOptions::New(
        std::string(kSharedContextString), tone, format, length,
        /*expected_input_languages=*/std::vector<AILanguageCodePtr>(),
        /*expected_context_languages=*/std::vector<AILanguageCodePtr>(),
        /*output_language=*/AILanguageCode::New(""));

    mojo::Remote<blink::mojom::AIWriter> writer_remote =
        GetAIWriterRemote(options.Clone());

    EXPECT_THAT(Write(*writer_remote, kInputString, kContextString),
                ElementsAreArray({"Result text"}));
  }

  std::vector<std::string> Write(blink::mojom::AIWriter& writer,
                                 std::string_view input,
                                 std::string_view context) {
    AITestUtils::TestStreamingResponder responder;
    writer.Write(std::string(input), std::string(context),
                 responder.BindRemote());
    EXPECT_TRUE(responder.WaitForCompletion());
    return responder.responses();
  }

  void EnsureModelIsReady() {
    TestCreateWriterClient writer_client;
    GetAIManagerRemote()->CreateWriter(writer_client.BindNewPipeAndPassRemote(),
                                       GetDefaultOptions(),
                                       /*monitor=*/mojo::NullRemote());

    auto result = writer_client.result().Take();
    EXPECT_OK(result);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(AIWriterTest, CanCreateDefaultOptions) {
  {
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    GetAIManagerInterface()->CanCreateWriter(GetDefaultOptions(),
                                             future.GetCallback());
    EXPECT_EQ(future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kDownloadable);
  }

  // After model is ready, `CanCreateWriter` should return available.
  EnsureModelIsReady();

  {
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    GetAIManagerInterface()->CanCreateWriter(GetDefaultOptions(),
                                             future.GetCallback());
    EXPECT_EQ(future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kAvailable);
  }
}

TEST_F(AIWriterTest, CanCreateIsLanguagesSupported) {
  EnsureModelIsReady();

  auto options = GetDefaultOptions();
  options->output_language = AILanguageCode::New("en");
  options->expected_input_languages =
      AITestUtils::ToMojoLanguageCodes({"en-US", ""});
  options->expected_context_languages =
      AITestUtils::ToMojoLanguageCodes({"en-GB", ""});

  base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
  GetAIManagerInterface()->CanCreateWriter(std::move(options),
                                           future.GetCallback());
  EXPECT_EQ(future.Get(),
            blink::mojom::ModelAvailabilityCheckResult::kAvailable);
}

TEST_F(AIWriterTest, CanCreateUnIsLanguagesSupported) {
  auto options = GetDefaultOptions();
  options->output_language = AILanguageCode::New("es-ES");
  options->expected_input_languages =
      AITestUtils::ToMojoLanguageCodes({"en", "tlh", "ja"});
  options->expected_context_languages =
      AITestUtils::ToMojoLanguageCodes({"ar", "zh", "hi"});
  base::MockCallback<AIManager::CanCreateWriterCallback> callback;
  EXPECT_CALL(callback, Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableUnsupportedLanguage));
  GetAIManagerInterface()->CanCreateWriter(std::move(options), callback.Get());
}

TEST_F(AIWriterTest, ToProtoOptionsLanguagesSupported) {
  // Writer proto expects base language display names in English.
  std::vector<std::pair<std::string, std::string>> languages = {
      {"en", "English"},  {"en-us", "English"},  {"en-gb", "English"},
      {"es", "Spanish"},  {"es-es", "Spanish"},  {"es-mx", "Spanish"},
      {"ja", "Japanese"}, {"ja-jp", "Japanese"},
  };
  blink::mojom::AIWriterCreateOptionsPtr options = GetDefaultOptions();
  for (const auto& language : languages) {
    options->output_language = AILanguageCode::New(language.first);
    const auto proto_options = AIWriter::ToProtoOptions(options);
    EXPECT_EQ(proto_options->output_language(), language.second);
  }
}

TEST_F(AIWriterTest, CreateWriterNoService) {
  SetupNullOptimizationGuideKeyedService();

  TestCreateWriterClient create_writer_client;
  GetAIManagerRemote()->CreateWriter(
      create_writer_client.BindNewPipeAndPassRemote(), GetDefaultOptions(),
      /*monitor=*/mojo::NullRemote());

  CreateWriterResult result = create_writer_client.result().Take();
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(result.error().error,
            blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
}

TEST_F(AIWriterTest, WriterTelemetry) {
  base::HistogramTester histogram_tester;
  EXPECT_CALL(
      *mock_optimization_guide_keyed_service_,
      GetOnDeviceModelEligibility(
          optimization_guide::mojom::OnDeviceFeature::kWritingAssistanceApi))
      .WillRepeatedly(testing::Return(
          optimization_guide::OnDeviceModelEligibilityReason::kSuccess));
  EnsureModelIsReady();
  GetAIWriterRemote();

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution."
      "OnDeviceModelEligibilityReason.WritingAssistanceApi",
      optimization_guide::OnDeviceModelEligibilityReason::kSuccess, 2);
}

TEST_F(AIWriterTest, CreateWriterModelNotEligible) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{on_device_model::features::kOnDeviceModelPerformanceParams,
        {{"compatible_on_device_performance_classes", "3,4,5,6"}}}},
      {{on_device_model::features::kOnDeviceModelCpuBackend}});

  fake_broker_->settings().performance_class =
      on_device_model::mojom::PerformanceClass::kVeryLow;

  TestCreateWriterClient create_writer_client;
  GetAIManagerRemote()->CreateWriter(
      create_writer_client.BindNewPipeAndPassRemote(), GetDefaultOptions(),
      /*monitor=*/mojo::NullRemote());

  CreateWriterResult result = create_writer_client.result().Take();
  EXPECT_EQ(result.error().error,
            blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
}

TEST_F(AIWriterTest, CreateWriterUnableToCalculateTokenSize) {
  // Incorrect `request_base_name` cause session to fail constructing input
  // string and checking token size.
  SetSolutionConfig([&]() {
    auto solution_config = CreateSolution();
    solution_config.mutable_feature()
        ->mutable_input_config()
        ->set_request_base_name("InvalidRequestBaseName");
    return solution_config;
  }());

  TestCreateWriterClient create_writer_client;
  GetAIManagerRemote()->CreateWriter(
      create_writer_client.BindNewPipeAndPassRemote(), GetDefaultOptions(),
      /*monitor=*/mojo::NullRemote());

  CreateWriterResult result = create_writer_client.result().Take();
  EXPECT_EQ(
      result.error().error,
      blink::mojom::AIManagerCreateClientError::kUnableToCalculateTokenSize);
}

TEST_F(AIWriterTest, CreateWriterContextLimitExceededError) {
  fake_broker_->settings().set_size_in_tokens(
      blink::mojom::kWritingAssistanceMaxInputTokenSize + 1);

  TestCreateWriterClient create_writer_client;
  GetAIManagerRemote()->CreateWriter(
      create_writer_client.BindNewPipeAndPassRemote(), GetDefaultOptions(),
      /*monitor=*/mojo::NullRemote());

  CreateWriterResult result = create_writer_client.result().Take();
  EXPECT_EQ(result.error().error,
            blink::mojom::AIManagerCreateClientError::kInitialInputTooLarge);
  EXPECT_EQ(result.error().quota_error_info->requested,
            blink::mojom::kWritingAssistanceMaxInputTokenSize + 1);
  EXPECT_EQ(result.error().quota_error_info->quota,
            blink::mojom::kWritingAssistanceMaxInputTokenSize);
}

TEST_F(AIWriterTest, CreateWriterInputContextLimitExceededError) {
  // The prefilled shared context alone exceeds the input quota.
  const uint32_t shared_context_size = kSharedContextString.size();
  const uint32_t quota = shared_context_size - 1;
  SetSolutionConfig([&]() {
    auto solution_config = CreateSolution(/*prefill_shared_context=*/true);
    solution_config.mutable_feature()
        ->mutable_input_config()
        ->set_max_execute_tokens(quota);
    return solution_config;
  }());

  TestCreateWriterClient create_client;
  GetAIManagerRemote()->CreateWriter(
      create_client.BindNewPipeAndPassRemote(), GetDefaultOptions(),
      /*monitor=*/mojo::NullRemote());

  CreateWriterResult result = create_client.result().Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().error,
            blink::mojom::AIManagerCreateClientError::kInitialInputTooLarge);
  EXPECT_EQ(result.error().quota_error_info->requested, shared_context_size);
  EXPECT_EQ(result.error().quota_error_info->quota, quota);
}

TEST_F(AIWriterTest, ContextWindowUsesContextLimit) {
  TestCreateWriterClient client;
  GetAIManagerRemote()->CreateWriter(client.BindNewPipeAndPassRemote(),
                                     GetDefaultOptions(),
                                     /*monitor=*/mojo::NullRemote());
  CreateWriterResult result = client.result().Take();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(client.context_window(),
            blink::mojom::kWritingAssistanceMaxInputTokenSize);
}

TEST_F(AIWriterTest, ContextUsage) {
  constexpr std::string_view kInstructionsPrefix = "Instructions.\n";
  constexpr std::string_view kTextPrefix = "Text: ";
  const size_t static_prefix_size =
      kInstructionsPrefix.size() + kTextPrefix.size();

  for (bool prefill_shared_context : {false, true}) {
    SCOPED_TRACE(testing::Message()
                 << "prefill_shared_context=" << prefill_shared_context);
    SetSolutionConfig([&]() {
      auto solution_config = CreateSolution(prefill_shared_context);
      auto* input_config =
          solution_config.mutable_feature()->mutable_input_config();
      if (prefill_shared_context) {
        input_config->mutable_input_context_substitutions(0)
            ->set_string_template(base::StrCat({kInstructionsPrefix, "%s"}));
        input_config->mutable_execute_substitutions(0)->set_string_template(
            base::StrCat({kTextPrefix, "%s"}));
      } else {
        input_config->mutable_execute_substitutions(0)->set_string_template(
            base::StrCat({kInstructionsPrefix, "%s"}));
        input_config->mutable_execute_substitutions(1)->set_string_template(
            base::StrCat({kTextPrefix, "%s"}));
      }
      return solution_config;
    }());

    for (std::string_view shared_context :
         {std::string_view(""), kSharedContextString}) {
      SCOPED_TRACE(testing::Message()
                   << "shared_context=\"" << shared_context << "\"");
      TestCreateWriterClient client;
      auto options = GetDefaultOptions();
      options->shared_context = shared_context;
      GetAIManagerRemote()->CreateWriter(client.BindNewPipeAndPassRemote(),
                                         std::move(options),
                                         /*monitor=*/mojo::NullRemote());
      CreateWriterResult result = client.result().Take();
      ASSERT_TRUE(result.has_value());
      EXPECT_EQ(client.context_usage(),
                static_prefix_size + shared_context.size());

      mojo::Remote<blink::mojom::AIWriter> writer_remote(
          std::move(result.value()));
      base::test::TestFuture<std::optional<uint32_t>> measure_future;
      writer_remote->MeasureUsage(std::string(kInputString),
                                  std::string(kContextString),
                                  measure_future.GetCallback());
      EXPECT_EQ(
          measure_future.Get(),
          client.context_usage() + kInputString.size() + kContextString.size());
    }
  }
}

TEST_F(AIWriterTest, CustomInputContextLimit) {
  constexpr uint32_t kCustomMaxTokens = 5000;
  SetModelInputContextLimit(kCustomMaxTokens);

  TestCreateWriterClient client;
  GetAIManagerRemote()->CreateWriter(client.BindNewPipeAndPassRemote(),
                                     GetDefaultOptions(),
                                     /*monitor=*/mojo::NullRemote());
  CreateWriterResult result = client.result().Take();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(client.context_window(), kCustomMaxTokens);

  SetSizeInTokens(kCustomMaxTokens + 1);

  TestCreateWriterClient create_client;
  GetAIManagerRemote()->CreateWriter(
      create_client.BindNewPipeAndPassRemote(), GetDefaultOptions(),
      /*monitor=*/mojo::NullRemote());
  CreateWriterResult create_result = create_client.result().Take();
  EXPECT_FALSE(create_result.has_value());
  EXPECT_EQ(create_result.error().error,
            blink::mojom::AIManagerCreateClientError::kInitialInputTooLarge);
  EXPECT_EQ(create_result.error().quota_error_info->requested,
            kCustomMaxTokens + 1);
  EXPECT_EQ(create_result.error().quota_error_info->quota, kCustomMaxTokens);

  mojo::Remote<blink::mojom::AIWriter> writer_remote(
      std::move(result.value()));
  AITestUtils::TestStreamingResponder responder;
  writer_remote->Write(std::string(kInputString), std::string(kContextString),
                       responder.BindRemote());
  EXPECT_FALSE(responder.WaitForCompletion());
  EXPECT_EQ(responder.error_status(),
            blink::mojom::ModelStreamingResponseStatus::kErrorInputTooLarge);
  ASSERT_EQ(responder.quota_error_info().requested, kCustomMaxTokens + 1);
  ASSERT_EQ(responder.quota_error_info().quota, kCustomMaxTokens);
}

TEST_F(AIWriterTest, WriteDefault) {
  RunSimpleWriteTest(blink::mojom::AIWriterTone::kNeutral,
                     blink::mojom::AIWriterFormat::kPlainText,
                     blink::mojom::AIWriterLength::kMedium);
}

TEST_F(AIWriterTest, WriteWithOptions) {
  blink::mojom::AIWriterTone tones[]{
      blink::mojom::AIWriterTone::kFormal,
      blink::mojom::AIWriterTone::kNeutral,
      blink::mojom::AIWriterTone::kCasual,
  };
  blink::mojom::AIWriterFormat formats[]{
      blink::mojom::AIWriterFormat::kPlainText,
      blink::mojom::AIWriterFormat::kMarkdown,
  };
  blink::mojom::AIWriterLength lengths[]{
      blink::mojom::AIWriterLength::kShort,
      blink::mojom::AIWriterLength::kMedium,
      blink::mojom::AIWriterLength::kLong,
  };
  for (const auto& tone : tones) {
    for (const auto& format : formats) {
      for (const auto& length : lengths) {
        SCOPED_TRACE(testing::Message()
                     << tone << " " << format << " " << length);
        RunSimpleWriteTest(tone, format, length);
      }
    }
  }
}

TEST_F(AIWriterTest, InputLimitExceededError) {
  auto writer_remote = GetAIWriterRemote();

  fake_broker_->settings().set_size_in_tokens(
      blink::mojom::kWritingAssistanceMaxInputTokenSize + 1);

  AITestUtils::TestStreamingResponder responder;
  writer_remote->Write(std::string(kInputString), std::string(kContextString),
                       responder.BindRemote());
  EXPECT_FALSE(responder.WaitForCompletion());
  EXPECT_EQ(responder.error_status(),
            blink::mojom::ModelStreamingResponseStatus::kErrorInputTooLarge);
  ASSERT_EQ(responder.quota_error_info().requested,
            blink::mojom::kWritingAssistanceMaxInputTokenSize + 1);
  ASSERT_EQ(responder.quota_error_info().quota,
            blink::mojom::kWritingAssistanceMaxInputTokenSize);
}

TEST_F(AIWriterTest, WriteMultipleResponse) {
  auto writer_remote = GetAIWriterRemote();

  std::vector<std::string> result = {"Result ", "text"};
  fake_broker_->settings().set_execute_result(result);
  EXPECT_THAT(Write(*writer_remote, kInputString, kContextString),
              ElementsAreArray(result));
}

TEST_F(AIWriterTest, MultipleWrite) {
  auto writer_remote = GetAIWriterRemote();

  std::vector<std::string> result = {"Result ", "text"};
  fake_broker_->settings().set_execute_result(result);
  EXPECT_THAT(Write(*writer_remote, kInputString, kContextString),
              ElementsAreArray(result));

  std::vector<std::string> result2 = {"Result ", "text ", "2"};
  fake_broker_->settings().set_execute_result(result2);
  EXPECT_THAT(Write(*writer_remote, "input string 2", "test context 2"),
              ElementsAreArray(result2));
}

TEST_F(AIWriterTest, MeasureUsage) {
  auto writer_remote = GetAIWriterRemote();

  base::test::TestFuture<std::optional<uint32_t>> future;
  writer_remote->MeasureUsage(std::string(kInputString),
                              std::string(kContextString),
                              future.GetCallback());

  auto size =
      kSharedContextString.size() + kContextString.size() + kInputString.size();
  EXPECT_EQ(future.Get(), size);
}

TEST_F(AIWriterTest, InputContextSubstitutionsCountTowardUsageAndQuota) {
  // The execution input (instructions + context) fits within the quota, but
  // the total including the prefilled shared context does not.
  const uint32_t execution_size = kInputString.size() + kContextString.size();
  const uint32_t total_size = execution_size + kSharedContextString.size();
  const uint32_t quota = execution_size + 1;
  SetSolutionConfig([&]() {
    auto solution_config = CreateSolution(/*prefill_shared_context=*/true);
    solution_config.mutable_feature()
        ->mutable_input_config()
        ->set_max_execute_tokens(quota);
    return solution_config;
  }());

  auto writer_remote = GetAIWriterRemote();

  base::test::TestFuture<std::optional<uint32_t>> measure_future;
  writer_remote->MeasureUsage(std::string(kInputString),
                              std::string(kContextString),
                              measure_future.GetCallback());
  EXPECT_EQ(measure_future.Get(), total_size);

  // Write() rejects with the same requested size measureInputUsage() reports.
  AITestUtils::TestStreamingResponder responder;
  writer_remote->Write(std::string(kInputString), std::string(kContextString),
                       responder.BindRemote());
  EXPECT_FALSE(responder.WaitForCompletion());
  EXPECT_EQ(responder.error_status(),
            blink::mojom::ModelStreamingResponseStatus::kErrorInputTooLarge);
  EXPECT_EQ(responder.quota_error_info().requested, total_size);
  EXPECT_EQ(responder.quota_error_info().quota, quota);
}

TEST_F(AIWriterTest, Priority) {
  fake_broker_->settings().set_execute_result({"hi"});
  auto writer_remote = GetAIWriterRemote();

  EXPECT_THAT(Write(*writer_remote, kInputString, kContextString),
              ElementsAre("hi"));

  web_contents()->WasHidden();
  EXPECT_THAT(Write(*writer_remote, kInputString, kContextString),
              ElementsAre("Priority: background", "hi"));

  web_contents()->WasShown();
  EXPECT_THAT(Write(*writer_remote, kInputString, kContextString),
              ElementsAre("hi"));
}

TEST_F(AIWriterTest, ServiceCrash) {
  fake_broker_->settings().set_execute_result({"hi"});

  auto writer_remote = GetAIWriterRemote();
  AITestUtils::TestStreamingResponder responder;
  writer_remote->Write(std::string(kInputString), std::string(kContextString),
                       responder.BindRemote());
  fake_broker_->launcher().CrashService();

  EXPECT_FALSE(responder.WaitForCompletion());
  // TODO(crbug.com/494980521): Crashes should be yield kErrorSessionDestroyed.
  EXPECT_EQ(
      responder.error_status(),
      blink::mojom::ModelStreamingResponseStatus::kErrorFailedToCountTokens);

  writer_remote = GetAIWriterRemote();
  EXPECT_THAT(Write(*writer_remote, kInputString, kContextString),
              ElementsAre("hi"));
}

TEST_F(AIWriterTest, CrashRecoveryMeasureInputUsage) {
  auto writer_remote = GetAIWriterRemote();
  fake_broker_->launcher().CrashService();

  base::test::TestFuture<std::optional<uint32_t>> measure_future;
  writer_remote->MeasureUsage(std::string(kInputString),
                              std::string(kContextString),
                              measure_future.GetCallback());

  auto size =
      kSharedContextString.size() + kContextString.size() + kInputString.size();
  EXPECT_EQ(measure_future.Get(), size);
}

TEST_F(AIWriterTest, CanCreatePermissionsPolicyDisabled) {
  DisablePolicy(network::mojom::PermissionsPolicyFeature::kWriter);
  mojo::test::BadMessageObserver observer;
  GetAIManagerRemote()->CanCreateWriter(GetDefaultOptions(), base::DoNothing());
  EXPECT_EQ(observer.WaitForBadMessage(), "Permissions policy disabled");
}

TEST_F(AIWriterTest, CreatePermissionsPolicyDisabled) {
  DisablePolicy(network::mojom::PermissionsPolicyFeature::kWriter);
  mojo::test::BadMessageObserver observer;
  TestCreateWriterClient create_writer_client;
  GetAIManagerRemote()->CreateWriter(
      create_writer_client.BindNewPipeAndPassRemote(), GetDefaultOptions(),
      /*monitor=*/mojo::NullRemote());
  EXPECT_EQ(observer.WaitForBadMessage(), "Policy or user setting disabled");
}

TEST_F(AIWriterTest, CreateBuiltInAIAPIsEnterprisePolicyDisabled) {
  SetBuiltInAIAPIsEnterprisePolicy(false);
  base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
  GetAIManagerInterface()->CanCreateWriter(GetDefaultOptions(),
                                           future.GetCallback());
  EXPECT_EQ(future.Get(), blink::mojom::ModelAvailabilityCheckResult::
                              kUnavailableEnterprisePolicyDisabled);

  mojo::test::BadMessageObserver observer;
  TestCreateWriterClient create_writer_client;
  GetAIManagerRemote()->CreateWriter(
      create_writer_client.BindNewPipeAndPassRemote(), GetDefaultOptions(),
      /*monitor=*/mojo::NullRemote());
  EXPECT_EQ(observer.WaitForBadMessage(), "Policy or user setting disabled");
  SetBuiltInAIAPIsEnterprisePolicy(true);
}

TEST_F(AIWriterTest, CreateGenAILocalEnterprisePolicyDisabled) {
  SetGenAILocalEnterprisePolicy(false);
  base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
  GetAIManagerInterface()->CanCreateWriter(GetDefaultOptions(),
                                           future.GetCallback());
  EXPECT_EQ(future.Get(), blink::mojom::ModelAvailabilityCheckResult::
                              kUnavailableEnterprisePolicyDisabled);

  mojo::test::BadMessageObserver observer;
  TestCreateWriterClient create_writer_client;
  GetAIManagerRemote()->CreateWriter(
      create_writer_client.BindNewPipeAndPassRemote(), GetDefaultOptions(),
      /*monitor=*/mojo::NullRemote());
  EXPECT_EQ(observer.WaitForBadMessage(), "Policy or user setting disabled");
  SetGenAILocalEnterprisePolicy(true);
}

TEST_F(AIWriterTest, CreateOnDeviceAiUserSettingDisabled) {
  SetOnDeviceAiUserSetting(false);
  base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
  GetAIManagerInterface()->CanCreateWriter(GetDefaultOptions(),
                                           future.GetCallback());
  EXPECT_EQ(future.Get(), blink::mojom::ModelAvailabilityCheckResult::
                              kUnavailableUserSettingDisabled);

  mojo::test::BadMessageObserver observer;
  TestCreateWriterClient create_writer_client;
  GetAIManagerRemote()->CreateWriter(
      create_writer_client.BindNewPipeAndPassRemote(), GetDefaultOptions(),
      /*monitor=*/mojo::NullRemote());
  EXPECT_EQ(observer.WaitForBadMessage(), "Policy or user setting disabled");
  SetOnDeviceAiUserSetting(true);
}

TEST_F(AIWriterTest, VerifyPromptComposition) {
  mojo::Remote<blink::mojom::AIWriter> writer_remote =
      GetAIWriterRemote(GetDefaultOptions());

  // First execution verifies that shared_context, per-call context, and input
  // are all composed into the prompt.
  {
    AITestUtils::TestStreamingResponder responder;
    writer_remote->Write("First input", "First context",
                         responder.BindRemote());
    ASSERT_TRUE(responder.WaitForCompletion());
    std::string prompt1 = base::JoinString(responder.responses(), "");
    EXPECT_THAT(prompt1, HasSubstr(kSharedContextString));
    EXPECT_THAT(prompt1, HasSubstr("First context"));
    EXPECT_THAT(prompt1, HasSubstr("First input"));
  }

  // Second execution on the same session verifies that shared_context is
  // retained while execution fields are updated without leaking previous
  // inputs.
  {
    AITestUtils::TestStreamingResponder responder;
    writer_remote->Write("Second input", "Second context",
                         responder.BindRemote());
    ASSERT_TRUE(responder.WaitForCompletion());
    std::string prompt2 = base::JoinString(responder.responses(), "");
    EXPECT_THAT(prompt2, HasSubstr(kSharedContextString));
    EXPECT_THAT(prompt2, HasSubstr("Second context"));
    EXPECT_THAT(prompt2, HasSubstr("Second input"));
    EXPECT_THAT(prompt2, Not(HasSubstr("First input")));
  }
}

#if !BUILDFLAG(IS_ANDROID)
class AIWriterWithFeatureConfigTest : public AIWriterTest {
 public:
  void SetupBroker() override {
    proto::WritingAssistanceApiFeatureConfig writer_cfg;
    writer_cfg.set_default_use_case("writing_assistance_api");
    (*writer_cfg.mutable_experimental_use_cases())["v4"] =
        "writing_assistance_gemma4";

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
                proto::BaseModelRecipe::PERFORMANCE_HINT_HIGHEST_QUALITY,
                {}, kDefaultMaxTokens),
            optimization_guide::FakeBaseModelAsset::Content{}, "1.0.0.0")
        .AddBaseModel(
            "gemma4_base",
            optimization_guide::BaseModelRecipeArgs(
                proto::BaseModelRecipe::BACKEND_TYPE_GPU,
                proto::BaseModelRecipe::PERFORMANCE_HINT_HIGHEST_QUALITY,
                {}, kDefaultMaxTokens),
            optimization_guide::FakeBaseModelAsset::Content{}, "1.0.0.0")
        .AddUnsafeSolution("writing_assistance_api", "base",
                           default_solution)
        .AddUnsafeSolution("writing_assistance_gemma4", "gemma4_base",
                           default_solution)
        .SetFeatureConfig("writing_assistance_api",
                          optimization_guide::AnyWrapProto(writer_cfg))
        .Finish();

    fake_broker_->settings().performance_class =
        on_device_model::mojom::PerformanceClass::kHigh;
    fake_broker_->Startup();
  }
};

TEST_F(AIWriterWithFeatureConfigTest, CanCreateAndCreateWithManifestGemma4) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      on_device_model::features::kAIApiFoundationalModel,
      {{"model_version", "v4"}});

  fake_broker_->client().RequestAssetsFor("writing_assistance_gemma4");
  ASSERT_TRUE(base::test::RunUntil([&] {
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    ai_manager_->CanCreateWriter(GetDefaultOptions(), future.GetCallback());
    return future.Get() ==
           blink::mojom::ModelAvailabilityCheckResult::kAvailable;
  }));

  // Verify CreateWriter can retrieve the model successfully.
  TestCreateWriterClient create_writer_client;
  GetAIManagerRemote()->CreateWriter(
      create_writer_client.BindNewPipeAndPassRemote(), GetDefaultOptions(),
      /*monitor=*/mojo::NullRemote());

  auto result = create_writer_client.result().Take();
  EXPECT_TRUE(result.has_value());
}

TEST_F(AIWriterWithFeatureConfigTest, CanCreateBeforeDownloadGemma4) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      on_device_model::features::kAIApiFoundationalModel,
      {{"model_version", "v4"}});

  fake_broker_->client().RequestAssetsFor("writing_assistance_api");

  // Verify CanCreateWriter check returns kDownloadable before assets are
  // requested.
  base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
  ai_manager_->CanCreateWriter(GetDefaultOptions(), future.GetCallback());
  EXPECT_EQ(future.Get(),
            blink::mojom::ModelAvailabilityCheckResult::kDownloadable);
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace
