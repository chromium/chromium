// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ai/ai_summarizer.h"

#include <string_view>
#include <tuple>

#include "base/memory/weak_ptr.h"
#include "base/metrics/statistics_recorder.h"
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
#include "base/time/time.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "chrome/browser/ai/ai_test_utils.h"
#include "chrome/browser/optimization_guide/mock_optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "components/optimization_guide/core/model_execution/configs/substitution_builder.h"
#include "components/optimization_guide/core/model_execution/configs/summarize_solution_config.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/test/fake_manifest_broker.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/test/scenario_builder.h"
#include "components/optimization_guide/core/model_execution/model_broker_client.h"
#include "components/optimization_guide/core/model_execution/test/feature_config_builder.h"
#include "components/optimization_guide/core/model_execution/test/mock_on_device_capability.h"
#include "components/optimization_guide/core/optimization_guide_proto_util.h"
#include "components/optimization_guide/core/optimization_guide_util.h"
#include "components/optimization_guide/proto/feature_configs.pb.h"
#include "components/optimization_guide/proto/features/summarize.pb.h"
#include "components/optimization_guide/proto/string_value.pb.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/test_renderer_host.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom.h"
#include "services/on_device_model/public/cpp/features.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/mojom/ai/ai_manager.mojom.h"
#include "third_party/blink/public/mojom/ai/model_streaming_responder.mojom.h"

namespace {

// Keep test expectations aligned with each platform's production default. The
// tests verify behavior relative to this limit, not its specific numeric value.
#if BUILDFLAG(IS_ANDROID)
constexpr uint32_t kDefaultInputContextLimit =
    optimization_guide::kAndroidMaxExecuteTokens;
#else
constexpr uint32_t kDefaultInputContextLimit =
    blink::mojom::kWritingAssistanceMaxInputTokenSize;
#endif

namespace proto = ::optimization_guide::proto;

using ::base::test::TestFuture;
using ::blink::mojom::AILanguageCode;
using ::blink::mojom::AILanguageCodePtr;
using ::on_device_model::mojom::PerformanceClass;
using ::optimization_guide::FieldSubstitution;
using ::optimization_guide::ProtoField;
using ::optimization_guide::StringValueField;
using ::optimization_guide::proto::SummarizeRequest;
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

using CreateSummarizerResult =
    base::expected<mojo::PendingRemote<blink::mojom::AISummarizer>, Error>;

class TestCreateSummarizerClient
    : public blink::mojom::AIManagerCreateSummarizerClient {
 public:
  TestCreateSummarizerClient() = default;
  ~TestCreateSummarizerClient() override = default;
  TestCreateSummarizerClient(const TestCreateSummarizerClient&) = delete;
  TestCreateSummarizerClient& operator=(const TestCreateSummarizerClient&) =
      delete;

  mojo::PendingRemote<blink::mojom::AIManagerCreateSummarizerClient>
  BindNewPipeAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  void OnResult(mojo::PendingRemote<::blink::mojom::AISummarizer> summarizer,
                uint64_t context_window,
                uint64_t context_usage) override {
    context_window_ = context_window;
    context_usage_ = context_usage;
    result_.SetValue(std::move(summarizer));
  }

  void OnError(blink::mojom::AIManagerCreateClientError error,
               blink::mojom::QuotaErrorInfoPtr quota_error_info) override {
    result_.SetValue(
        base::unexpected(Error{error, std::move(quota_error_info)}));
  }

  TestFuture<CreateSummarizerResult>& result() { return result_; }
  uint64_t context_window() const { return context_window_; }
  uint64_t context_usage() const { return context_usage_; }

 private:
  TestFuture<CreateSummarizerResult> result_;
  uint64_t context_window_ = 0;
  uint64_t context_usage_ = 0;
  mojo::Receiver<blink::mojom::AIManagerCreateSummarizerClient> receiver_{this};
};

blink::mojom::AISummarizerCreateOptionsPtr GetDefaultOptions() {
  return blink::mojom::AISummarizerCreateOptions::New(
      /*shared_context=*/"", blink::mojom::AISummarizerType::kKeyPoints,
      blink::mojom::AISummarizerFormat::kMarkDown,
      blink::mojom::AISummarizerLength::kShort,
      blink::mojom::PerformancePreference::kAuto,
      /*expected_input_languages=*/std::vector<AILanguageCodePtr>(),
      /*expected_context_languages=*/std::vector<AILanguageCodePtr>(),
      /*output_language=*/AILanguageCode::New(""));
}

class AISummarizerTest : public AITestUtils::AITestBase {
 public:
  AISummarizerTest() {
    scoped_feature_list_.InitWithFeatures(
        {blink::features::kAISummarizationAPI,
         blink::features::kAISummarizationPerformancePreference},
        {});
  }

 protected:
  proto::SolutionConfig CreateSolution() override {
    return CreateSolution(/*prefill_shared_context=*/false);
  }

  // Returns the test solution. If `prefill_shared_context` is true,
  // `shared_context` is rendered via `input_context_substitutions` (prefilled
  // at session creation) instead of `execute_substitutions`.
  proto::SolutionConfig CreateSolution(bool prefill_shared_context) {
    proto::OnDeviceModelExecutionFeatureConfig config;
    config.set_feature(proto::ModelExecutionFeature::
                           MODEL_EXECUTION_FEATURE_SUMMARIZE);

    auto& input_config = *config.mutable_input_config();
    input_config.set_request_base_name(SummarizeRequest().GetTypeName());
    input_config.set_max_execute_tokens(kDefaultInputContextLimit);

    const auto shared_context = FieldSubstitution(
        "%s", ProtoField({SummarizeRequest::kSharedContextFieldNumber}));
    if (prefill_shared_context) {
      *input_config.add_input_context_substitutions() = shared_context;
    } else {
      // Order `shared_context` first so session creation renders it before
      // stopping at the per-call fields `ToInitialRequest()` marks pending.
      *input_config.add_execute_substitutions() = shared_context;
    }
    *input_config.add_execute_substitutions() = FieldSubstitution(
        "%s", ProtoField({SummarizeRequest::kArticleFieldNumber}));
    *input_config.add_execute_substitutions() = FieldSubstitution(
        "%s", ProtoField({SummarizeRequest::kContextFieldNumber}));

    auto& output_config = *config.mutable_output_config();
    output_config.set_proto_type(
        proto::StringValue().GetTypeName());
    *output_config.mutable_proto_field() = StringValueField();

    proto::SolutionConfig solution_config;
    *solution_config.mutable_feature() = config;
    return solution_config;
  }

  mojo::Remote<blink::mojom::AISummarizer> GetAISummarizerRemote(
      blink::mojom::AISummarizerCreateOptionsPtr options =
          GetDefaultOptions()) {
    TestCreateSummarizerClient create_summarizer_client;
    GetAIManagerRemote()->CreateSummarizer(
        create_summarizer_client.BindNewPipeAndPassRemote(), std::move(options),
        /*monitor=*/mojo::NullRemote());

    CreateSummarizerResult result = create_summarizer_client.result().Take();
    EXPECT_OK(result);
    return mojo::Remote<blink::mojom::AISummarizer>(std::move(result.value()));
  }

  void RunSimpleSummarizeTest(blink::mojom::AISummarizerType type,
                              blink::mojom::AISummarizerFormat format,
                              blink::mojom::AISummarizerLength length) {
    SetExecuteResult({"Result text"});

    const auto options = blink::mojom::AISummarizerCreateOptions::New(
        /*shared_context=*/"", type, format, length,
        blink::mojom::PerformancePreference::kAuto,
        /*expected_input_languages=*/std::vector<AILanguageCodePtr>(),
        /*expected_context_languages=*/std::vector<AILanguageCodePtr>(),
        /*output_language=*/AILanguageCode::New(""));
    mojo::Remote<blink::mojom::AISummarizer> summarizer_remote =
        GetAISummarizerRemote(options.Clone());

    EXPECT_THAT(Summarize(*summarizer_remote, kInputString, kContextString),
                ElementsAreArray({"Result text"}));
  }

  std::vector<std::string> Summarize(blink::mojom::AISummarizer& summarizer,
                                     std::string_view input,
                                     std::string_view context) {
    AITestUtils::TestStreamingResponder responder;
    summarizer.Summarize(std::string(input), std::string(context),
                         responder.BindRemote());
    EXPECT_TRUE(responder.WaitForCompletion());
    return responder.responses();
  }

  void EnsureModelIsReady() {
    TestCreateSummarizerClient summarizer_client;
    GetAIManagerRemote()->CreateSummarizer(
        summarizer_client.BindNewPipeAndPassRemote(), GetDefaultOptions(),
        /*monitor=*/mojo::NullRemote());

    auto result = summarizer_client.result().Take();
    EXPECT_OK(result);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(AISummarizerTest, CanCreateDefaultOptions) {
  {
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    GetAIManagerInterface()->CanCreateSummarizer(GetDefaultOptions(),
                                                 future.GetCallback());
    EXPECT_EQ(future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kDownloadable);
  }

  // After model is ready, `CanCreateSummarizer` should return available.
  EnsureModelIsReady();

  {
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    GetAIManagerInterface()->CanCreateSummarizer(GetDefaultOptions(),
                                                 future.GetCallback());
    EXPECT_EQ(future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kAvailable);
  }
}

TEST_F(AISummarizerTest, CanCreateIsLanguagesSupported) {
  EnsureModelIsReady();

  auto options = GetDefaultOptions();
  options->output_language = AILanguageCode::New("en");
  options->expected_input_languages =
      AITestUtils::ToMojoLanguageCodes({"en-US", ""});
  options->expected_context_languages =
      AITestUtils::ToMojoLanguageCodes({"en-GB", ""});

  base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
  GetAIManagerInterface()->CanCreateSummarizer(std::move(options),
                                               future.GetCallback());
  EXPECT_EQ(future.Get(),
            blink::mojom::ModelAvailabilityCheckResult::kAvailable);
}

TEST_F(AISummarizerTest, CanCreateUnIsLanguagesSupported) {
  auto options = GetDefaultOptions();
  options->output_language = AILanguageCode::New("es-ES");
  options->expected_input_languages =
      AITestUtils::ToMojoLanguageCodes({"en", "tlh", "ja"});
  options->expected_context_languages =
      AITestUtils::ToMojoLanguageCodes({"ar", "zh", "hi"});
  base::MockCallback<AIManager::CanCreateSummarizerCallback> callback;
  EXPECT_CALL(callback, Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableUnsupportedLanguage));
  GetAIManagerInterface()->CanCreateSummarizer(std::move(options),
                                               callback.Get());
}

TEST_F(AISummarizerTest, ToProtoOptionsLanguagesSupported) {
  // Summarizer proto expects a limited set of BCP 47 base language codes.
  std::vector<std::pair<std::string, std::string>> languages = {
      {"en", "en"}, {"en-us", "en"}, {"en-uk", "en"},
      {"es", "es"}, {"es-sp", "es"}, {"es-mx", "es"},
      {"ja", "ja"}, {"ja-jp", "ja"}, {"ja-foo", "ja"},
  };
  blink::mojom::AISummarizerCreateOptionsPtr options = GetDefaultOptions();
  for (const auto& language : languages) {
    options->output_language = AILanguageCode::New(language.first);
    const auto proto_options = AISummarizer::ToProtoOptions(options);
    EXPECT_EQ(proto_options->output_language(), language.second);
  }
}

TEST_F(AISummarizerTest, CreateSummarizerNoService) {
  SetupNullOptimizationGuideKeyedService();

  TestCreateSummarizerClient create_summarizer_client;
  GetAIManagerRemote()->CreateSummarizer(
      create_summarizer_client.BindNewPipeAndPassRemote(), GetDefaultOptions(),
      /*monitor=*/mojo::NullRemote());

  CreateSummarizerResult result = create_summarizer_client.result().Take();
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(result.error().error,
            blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
}

TEST_F(AISummarizerTest, SummarizeTelemetry) {
  base::HistogramTester histogram_tester;
  EXPECT_CALL(*mock_optimization_guide_keyed_service_,
              GetOnDeviceModelEligibility(
                  optimization_guide::mojom::OnDeviceFeature::kSummarize))
      .WillRepeatedly(testing::Return(
          optimization_guide::OnDeviceModelEligibilityReason::kSuccess));
  EnsureModelIsReady();
  GetAISummarizerRemote();

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.ModelExecution."
      "OnDeviceModelEligibilityReason.Summarize",
      optimization_guide::OnDeviceModelEligibilityReason::kSuccess, 2);
}

TEST_F(AISummarizerTest, CreateSummarizerModelNotEligible) {
#if BUILDFLAG(IS_ANDROID)
  UnInstallBaseModel();
  fake_broker_->java_helper().settings().SetDefaultStatusCheckResult(
      on_device_model::ModelDownloaderAndroid::ModelStatus::kUnavailable);
#else
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {on_device_model::features::kOnDeviceModelPerformanceParams},
      {on_device_model::features::kOnDeviceModelCpuBackend});

  fake_broker_->settings().performance_class =
      on_device_model::mojom::PerformanceClass::kVeryLow;
#endif  // BUILDFLAG(IS_ANDROID)

  TestCreateSummarizerClient create_summarizer_client;
  GetAIManagerRemote()->CreateSummarizer(
      create_summarizer_client.BindNewPipeAndPassRemote(), GetDefaultOptions(),
      /*monitor=*/mojo::NullRemote());

  CreateSummarizerResult result = create_summarizer_client.result().Take();
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(result.error().error,
            blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
}

TEST_F(AISummarizerTest, CreateSummarizerUnableToCalculateTokenSize) {
  // Incorrect `request_base_name` cause session to fail constructing input
  // string and checking token size.
  SetSolutionConfig([&]() {
    auto solution_config = CreateSolution();
    solution_config.mutable_feature()
        ->mutable_input_config()
        ->set_request_base_name("InvalidRequestBaseName");
    return solution_config;
  }());

  TestCreateSummarizerClient create_summarizer_client;
  auto options = GetDefaultOptions();
  options->shared_context = kSharedContextString;
  GetAIManagerRemote()->CreateSummarizer(
      create_summarizer_client.BindNewPipeAndPassRemote(), std::move(options),
      /*monitor=*/mojo::NullRemote());

  CreateSummarizerResult result = create_summarizer_client.result().Take();
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(
      result.error().error,
      blink::mojom::AIManagerCreateClientError::kUnableToCalculateTokenSize);
}

TEST_F(AISummarizerTest, CreateSummarizerContextLimitExceededError) {
  SetSizeInTokens(kDefaultInputContextLimit + 1);

  TestCreateSummarizerClient create_summarizer_client;
  auto options = GetDefaultOptions();
  options->shared_context = kSharedContextString;
  GetAIManagerRemote()->CreateSummarizer(
      create_summarizer_client.BindNewPipeAndPassRemote(), std::move(options),
      /*monitor=*/mojo::NullRemote());

  CreateSummarizerResult result = create_summarizer_client.result().Take();
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(result.error().error,
            blink::mojom::AIManagerCreateClientError::kInitialInputTooLarge);
  EXPECT_EQ(result.error().quota_error_info->requested,
            kDefaultInputContextLimit + 1);
  EXPECT_EQ(result.error().quota_error_info->quota, kDefaultInputContextLimit);
}

TEST_F(AISummarizerTest, CreateSummarizerInputContextLimitExceededError) {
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

  TestCreateSummarizerClient create_client;
  auto options = GetDefaultOptions();
  options->shared_context = kSharedContextString;
  GetAIManagerRemote()->CreateSummarizer(
      create_client.BindNewPipeAndPassRemote(), std::move(options),
      /*monitor=*/mojo::NullRemote());

  CreateSummarizerResult result = create_client.result().Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().error,
            blink::mojom::AIManagerCreateClientError::kInitialInputTooLarge);
  EXPECT_EQ(result.error().quota_error_info->requested, shared_context_size);
  EXPECT_EQ(result.error().quota_error_info->quota, quota);
}

TEST_F(AISummarizerTest, SummarizeDefault) {
  RunSimpleSummarizeTest(blink::mojom::AISummarizerType::kTLDR,
                         blink::mojom::AISummarizerFormat::kPlainText,
                         blink::mojom::AISummarizerLength::kMedium);
}

TEST_F(AISummarizerTest, SummarizeWithOptions) {
  blink::mojom::AISummarizerType types[]{
      blink::mojom::AISummarizerType::kTLDR,
      blink::mojom::AISummarizerType::kKeyPoints,
      blink::mojom::AISummarizerType::kTeaser,
      blink::mojom::AISummarizerType::kHeadline,
  };
  blink::mojom::AISummarizerFormat formats[]{
      blink::mojom::AISummarizerFormat::kPlainText,
      blink::mojom::AISummarizerFormat::kMarkDown,
  };
  blink::mojom::AISummarizerLength lengths[]{
      blink::mojom::AISummarizerLength::kShort,
      blink::mojom::AISummarizerLength::kMedium,
      blink::mojom::AISummarizerLength::kLong,
  };
  for (const auto& type : types) {
    for (const auto& format : formats) {
      for (const auto& length : lengths) {
        SCOPED_TRACE(testing::Message()
                     << type << " " << format << " " << length);
        RunSimpleSummarizeTest(type, format, length);
      }
    }
  }
}

TEST_F(AISummarizerTest, InputLimitExceededError) {
  auto summarizer_remote = GetAISummarizerRemote();

  SetSizeInTokens(kDefaultInputContextLimit + 1);

  // The requested size includes any input context prefilled at creation, so
  // compare against what MeasureUsage() reports rather than the fake size.
  base::test::TestFuture<std::optional<uint32_t>> measure_future;
  summarizer_remote->MeasureUsage(std::string(kInputString),
                                  std::string(kContextString),
                                  measure_future.GetCallback());
  ASSERT_TRUE(measure_future.Get().has_value());
  const uint32_t requested = measure_future.Get().value();
  ASSERT_GT(requested, kDefaultInputContextLimit);

  AITestUtils::TestStreamingResponder responder;
  summarizer_remote->Summarize(std::string(kInputString),
                               std::string(kContextString),
                               responder.BindRemote());
  EXPECT_FALSE(responder.WaitForCompletion());
  EXPECT_EQ(responder.error_status(),
            blink::mojom::ModelStreamingResponseStatus::kErrorInputTooLarge);
  ASSERT_EQ(responder.quota_error_info().requested, requested);
  ASSERT_EQ(responder.quota_error_info().quota, kDefaultInputContextLimit);
}

TEST_F(AISummarizerTest, ContextWindowUsesContextLimit) {
  TestCreateSummarizerClient client;
  GetAIManagerRemote()->CreateSummarizer(client.BindNewPipeAndPassRemote(),
                                         GetDefaultOptions(),
                                         /*monitor=*/mojo::NullRemote());
  CreateSummarizerResult result = client.result().Take();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(client.context_window(), kDefaultInputContextLimit);
}

TEST_F(AISummarizerTest, ContextUsage) {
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
      TestCreateSummarizerClient client;
      auto options = GetDefaultOptions();
      options->shared_context = shared_context;
      GetAIManagerRemote()->CreateSummarizer(client.BindNewPipeAndPassRemote(),
                                             std::move(options),
                                             /*monitor=*/mojo::NullRemote());
      CreateSummarizerResult result = client.result().Take();
      ASSERT_TRUE(result.has_value());
      EXPECT_EQ(client.context_usage(),
                static_prefix_size + shared_context.size());

      mojo::Remote<blink::mojom::AISummarizer> summarizer_remote(
          std::move(result.value()));
      base::test::TestFuture<std::optional<uint32_t>> measure_future;
      summarizer_remote->MeasureUsage(std::string(kInputString),
                                      std::string(kContextString),
                                      measure_future.GetCallback());
      EXPECT_EQ(
          measure_future.Get(),
          client.context_usage() + kInputString.size() + kContextString.size());
    }
  }
}

TEST_F(AISummarizerTest, CustomInputContextLimit) {
  constexpr uint32_t kCustomMaxTokens = 5000;
  SetModelInputContextLimit(kCustomMaxTokens);

  TestCreateSummarizerClient client;
  GetAIManagerRemote()->CreateSummarizer(client.BindNewPipeAndPassRemote(),
                                         GetDefaultOptions(),
                                         /*monitor=*/mojo::NullRemote());
  CreateSummarizerResult result = client.result().Take();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(client.context_window(), kCustomMaxTokens);

  SetSizeInTokens(kCustomMaxTokens + 1);

  TestCreateSummarizerClient create_client;
  auto options = GetDefaultOptions();
  options->shared_context = kSharedContextString;
  GetAIManagerRemote()->CreateSummarizer(
      create_client.BindNewPipeAndPassRemote(), std::move(options),
      /*monitor=*/mojo::NullRemote());
  CreateSummarizerResult create_result = create_client.result().Take();
  EXPECT_FALSE(create_result.has_value());
  EXPECT_EQ(create_result.error().error,
            blink::mojom::AIManagerCreateClientError::kInitialInputTooLarge);
  EXPECT_EQ(create_result.error().quota_error_info->requested,
            kCustomMaxTokens + 1);
  EXPECT_EQ(create_result.error().quota_error_info->quota, kCustomMaxTokens);

  mojo::Remote<blink::mojom::AISummarizer> summarizer_remote(
      std::move(result.value()));
  // The requested size includes any input context prefilled at creation, so
  // compare against what MeasureUsage() reports rather than the fake size.
  base::test::TestFuture<std::optional<uint32_t>> measure_future;
  summarizer_remote->MeasureUsage(std::string(kInputString),
                                  std::string(kContextString),
                                  measure_future.GetCallback());
  ASSERT_TRUE(measure_future.Get().has_value());
  const uint32_t requested = measure_future.Get().value();
  ASSERT_GT(requested, kCustomMaxTokens);

  AITestUtils::TestStreamingResponder responder;
  summarizer_remote->Summarize(std::string(kInputString),
                               std::string(kContextString),
                               responder.BindRemote());
  EXPECT_FALSE(responder.WaitForCompletion());
  EXPECT_EQ(responder.error_status(),
            blink::mojom::ModelStreamingResponseStatus::kErrorInputTooLarge);
  ASSERT_EQ(responder.quota_error_info().requested, requested);
  ASSERT_EQ(responder.quota_error_info().quota, kCustomMaxTokens);
}

TEST_F(AISummarizerTest, SummarizeMultipleResponse) {
  auto summarizer_remote = GetAISummarizerRemote();

  std::vector<std::string> result = {"Result ", "text"};
  SetExecuteResult(result);
  EXPECT_THAT(Summarize(*summarizer_remote, kInputString, kContextString),
              ElementsAreArray(result));
}

TEST_F(AISummarizerTest, MultipleSummarize) {
  auto summarizer_remote = GetAISummarizerRemote();

  std::vector<std::string> result = {"Result ", "text"};
  SetExecuteResult(result);
  EXPECT_THAT(Summarize(*summarizer_remote, kInputString, kContextString),
              ElementsAreArray(result));

  std::vector<std::string> result2 = {"Result ", "text ", "2"};
  SetExecuteResult(result2);
  EXPECT_THAT(Summarize(*summarizer_remote, "input string 2", "test context 2"),
              ElementsAreArray(result2));
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(AISummarizerTest, SummarizeReportsExecutionDuration) {
  auto summarizer_remote = GetAISummarizerRemote();
  fake_broker_->settings().set_append_delay(base::Milliseconds(45));
  fake_broker_->settings().set_execute_delay(base::Milliseconds(123));

  AITestUtils::TestStreamingResponder responder;
  summarizer_remote->Summarize(std::string(kInputString),
                               std::string(kContextString),
                               responder.BindRemote());
  task_environment()->FastForwardBy(base::Milliseconds(168));
  EXPECT_TRUE(responder.WaitForCompletion());
  EXPECT_EQ(responder.execution_duration(), base::Milliseconds(168));
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(AISummarizerTest, MeasureUsage) {
#if BUILDFLAG(IS_ANDROID)
  // Use the simple test template so the token count covers just the supplied
  // strings, without the built-in production prompt's instructions.
  SetSolutionConfig(CreateSolution());
#endif
  auto options = GetDefaultOptions();
  options->shared_context = kSharedContextString;
  auto summarizer_remote = GetAISummarizerRemote(std::move(options));

  base::test::TestFuture<std::optional<uint32_t>> measure_future;
  summarizer_remote->MeasureUsage(std::string(kInputString),
                                  std::string(kContextString),
                                  measure_future.GetCallback());

  EXPECT_EQ(measure_future.Get(), kInputString.size() + kContextString.size() +
                                      kSharedContextString.size());
}

TEST_F(AISummarizerTest, InputContextSubstitutionsCountTowardUsageAndQuota) {
  // The execution input (article + context) fits within the quota, but the
  // total including the prefilled shared context does not.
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

  auto options = GetDefaultOptions();
  options->shared_context = kSharedContextString;
  auto summarizer_remote = GetAISummarizerRemote(std::move(options));

  base::test::TestFuture<std::optional<uint32_t>> measure_future;
  summarizer_remote->MeasureUsage(std::string(kInputString),
                                  std::string(kContextString),
                                  measure_future.GetCallback());
  EXPECT_EQ(measure_future.Get(), total_size);

  // Summarize() rejects with the same requested size measureInputUsage()
  // reports.
  AITestUtils::TestStreamingResponder responder;
  summarizer_remote->Summarize(std::string(kInputString),
                               std::string(kContextString),
                               responder.BindRemote());
  EXPECT_FALSE(responder.WaitForCompletion());
  EXPECT_EQ(responder.error_status(),
            blink::mojom::ModelStreamingResponseStatus::kErrorInputTooLarge);
  EXPECT_EQ(responder.quota_error_info().requested, total_size);
  EXPECT_EQ(responder.quota_error_info().quota, quota);
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(AISummarizerTest, Priority) {
  SetExecuteResult({"hi"});
  auto summarizer_remote = GetAISummarizerRemote();

  EXPECT_THAT(Summarize(*summarizer_remote, kInputString, kContextString),
              ElementsAre("hi"));

  web_contents()->WasHidden();
  EXPECT_THAT(Summarize(*summarizer_remote, kInputString, kContextString),
              ElementsAre("Priority: background", "hi"));

  web_contents()->WasShown();
  EXPECT_THAT(Summarize(*summarizer_remote, kInputString, kContextString),
              ElementsAre("hi"));
}

TEST_F(AISummarizerTest, ServiceCrash) {
  SetExecuteResult({"hi"});

  auto summarizer_remote = GetAISummarizerRemote();
  EXPECT_THAT(Summarize(*summarizer_remote, kInputString, kContextString),
              ElementsAre("hi"));

  AITestUtils::TestStreamingResponder responder;
  summarizer_remote->Summarize(std::string(kInputString),
                               std::string(kContextString),
                               responder.BindRemote());
  fake_broker_->launcher().CrashService();

  EXPECT_FALSE(responder.WaitForCompletion());
  // TODO(crbug.com/494980521): Crashes should be yield kErrorSessionDestroyed.
  EXPECT_EQ(
      responder.error_status(),
      blink::mojom::ModelStreamingResponseStatus::kErrorFailedToCountTokens);

  summarizer_remote = GetAISummarizerRemote();
  EXPECT_THAT(Summarize(*summarizer_remote, kInputString, kContextString),
              ElementsAre("hi"));
}

TEST_F(AISummarizerTest, CrashRecoveryMeasureInputUsage) {
  auto options = GetDefaultOptions();
  options->shared_context = kSharedContextString;
  auto summarizer_remote = GetAISummarizerRemote(std::move(options));
  fake_broker_->launcher().CrashService();

  base::test::TestFuture<std::optional<uint32_t>> measure_future;
  summarizer_remote->MeasureUsage(std::string(kInputString),
                                  std::string(kContextString),
                                  measure_future.GetCallback());

  EXPECT_EQ(measure_future.Get(), kInputString.size() + kContextString.size() +
                                      kSharedContextString.size());
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(AISummarizerTest, CanCreatePermissionsPolicyDisabled) {
  DisablePolicy(network::mojom::PermissionsPolicyFeature::kSummarizer);
  mojo::test::BadMessageObserver observer;
  GetAIManagerRemote()->CanCreateSummarizer(GetDefaultOptions(),
                                            base::DoNothing());
  EXPECT_EQ(observer.WaitForBadMessage(), "Permissions policy disabled");
}

TEST_F(AISummarizerTest, CreatePermissionsPolicyDisabled) {
  DisablePolicy(network::mojom::PermissionsPolicyFeature::kSummarizer);
  mojo::test::BadMessageObserver observer;
  TestCreateSummarizerClient create_summarizer_client;
  GetAIManagerRemote()->CreateSummarizer(
      create_summarizer_client.BindNewPipeAndPassRemote(), GetDefaultOptions(),
      /*monitor=*/mojo::NullRemote());
  EXPECT_EQ(observer.WaitForBadMessage(), "Policy or user setting disabled");
}

TEST_F(AISummarizerTest, CreateBuiltInAIAPIsEnterprisePolicyDisabled) {
  SetBuiltInAIAPIsEnterprisePolicy(false);
  base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
  GetAIManagerInterface()->CanCreateSummarizer(GetDefaultOptions(),
                                               future.GetCallback());
  EXPECT_EQ(future.Get(), blink::mojom::ModelAvailabilityCheckResult::
                              kUnavailableEnterprisePolicyDisabled);

  mojo::test::BadMessageObserver observer;
  TestCreateSummarizerClient create_summarizer_client;
  GetAIManagerRemote()->CreateSummarizer(
      create_summarizer_client.BindNewPipeAndPassRemote(), GetDefaultOptions(),
      /*monitor=*/mojo::NullRemote());
  EXPECT_EQ(observer.WaitForBadMessage(), "Policy or user setting disabled");
  SetBuiltInAIAPIsEnterprisePolicy(true);
}

TEST_F(AISummarizerTest, CreateGenAILocalEnterprisePolicyDisabled) {
  SetGenAILocalEnterprisePolicy(false);
  base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
  GetAIManagerInterface()->CanCreateSummarizer(GetDefaultOptions(),
                                               future.GetCallback());
  EXPECT_EQ(future.Get(), blink::mojom::ModelAvailabilityCheckResult::
                              kUnavailableEnterprisePolicyDisabled);

  mojo::test::BadMessageObserver observer;
  TestCreateSummarizerClient create_summarizer_client;
  GetAIManagerRemote()->CreateSummarizer(
      create_summarizer_client.BindNewPipeAndPassRemote(), GetDefaultOptions(),
      /*monitor=*/mojo::NullRemote());
  EXPECT_EQ(observer.WaitForBadMessage(), "Policy or user setting disabled");
  SetGenAILocalEnterprisePolicy(true);
}

TEST_F(AISummarizerTest, CreateOnDeviceAiUserSettingDisabled) {
  SetOnDeviceAiUserSetting(false);
  base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
  GetAIManagerInterface()->CanCreateSummarizer(GetDefaultOptions(),
                                               future.GetCallback());
  EXPECT_EQ(future.Get(), blink::mojom::ModelAvailabilityCheckResult::
                              kUnavailableUserSettingDisabled);

  mojo::test::BadMessageObserver observer;
  TestCreateSummarizerClient create_summarizer_client;
  GetAIManagerRemote()->CreateSummarizer(
      create_summarizer_client.BindNewPipeAndPassRemote(), GetDefaultOptions(),
      /*monitor=*/mojo::NullRemote());
  EXPECT_EQ(observer.WaitForBadMessage(), "Policy or user setting disabled");
  SetOnDeviceAiUserSetting(true);
}

#if !BUILDFLAG(IS_ANDROID)
// Android doesn't support constraints yet. crbug.com/515155969
TEST_F(AISummarizerTest, DynamicConstraints) {
  SetSolutionConfig([&]() {
    auto solution_config = CreateSolution();
    optimization_guide::proto::SummarizeMetadata metadata;
    metadata.mutable_constraints()->mutable_tldr_constraint()->set_regex(
        "^TLDR:.*");

    *solution_config.mutable_feature()->mutable_feature_metadata() =
        optimization_guide::AnyWrapProto(metadata);
    return solution_config;
  }());

  SetExecuteResult({"TLDR: Result text"});

  auto options = GetDefaultOptions();
  options->type = blink::mojom::AISummarizerType::kTLDR;
  mojo::Remote<blink::mojom::AISummarizer> summarizer_remote =
      GetAISummarizerRemote(std::move(options));

  EXPECT_THAT(
      Summarize(*summarizer_remote, kInputString, kContextString),
      ElementsAreArray({"Hint: constrained_decoding ",
                        "Constraint: regex ^TLDR:.*", "TLDR: Result text"}));
}

TEST_F(AISummarizerTest, NoConstraints) {
  SetSolutionConfig([&]() {
    auto solution_config = CreateSolution();
    optimization_guide::proto::SummarizeMetadata metadata;

    *solution_config.mutable_feature()->mutable_feature_metadata() =
        optimization_guide::AnyWrapProto(metadata);
    return solution_config;
  }());

  SetExecuteResult({"Result text"});

  mojo::Remote<blink::mojom::AISummarizer> summarizer_remote =
      GetAISummarizerRemote(GetDefaultOptions());

  EXPECT_THAT(Summarize(*summarizer_remote, kInputString, kContextString),
              ElementsAreArray({"Result text"}));
}

TEST_F(AISummarizerTest, NoMetadata) {
  SetSolutionConfig([&]() {
    return CreateSolution();
  }());

  SetExecuteResult({"Result text"});

  mojo::Remote<blink::mojom::AISummarizer> summarizer_remote =
      GetAISummarizerRemote(GetDefaultOptions());

  EXPECT_THAT(Summarize(*summarizer_remote, kInputString, kContextString),
              ElementsAreArray({"Result text"}));
}

TEST_F(AISummarizerTest, SpeculativeDecodingGreedySamplingDefault) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      on_device_model::features::kOnDeviceModelSpeculativeDecoding);

  mojo::Remote<blink::mojom::AISummarizer> summarizer_remote =
      GetAISummarizerRemote(GetDefaultOptions());

  std::vector<std::string> responses =
      Summarize(*summarizer_remote, kInputString, kContextString);
  // FakeService only appends a "TopK: ..." chunk when sampling parameters
  // differ from greedy sampling (top_k=1, temperature=0.0). The absence of
  // "TopK:" indicates that greedy sampling was configured.
  EXPECT_THAT(responses,
              testing::Not(testing::Contains(testing::HasSubstr("TopK:"))));
}

TEST_F(AISummarizerTest, SpeculativeDecodingGreedySamplingCapability) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      on_device_model::features::kOnDeviceModelSpeculativeDecoding);

  auto options = GetDefaultOptions();
  options->preference = blink::mojom::PerformancePreference::kCapability;
  mojo::Remote<blink::mojom::AISummarizer> summarizer_remote =
      GetAISummarizerRemote(std::move(options));

  std::vector<std::string> responses =
      Summarize(*summarizer_remote, kInputString, kContextString);
  // FakeService only appends a "TopK: ..." chunk when sampling parameters
  // differ from greedy sampling (top_k=1, temperature=0.0). The absence of
  // "TopK:" indicates that greedy sampling was configured.
  EXPECT_THAT(responses,
              testing::Not(testing::Contains(testing::HasSubstr("TopK:"))));
}

TEST_F(AISummarizerTest, SpeculativeDecodingDisabledUsesDefaultSampling) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      on_device_model::features::kOnDeviceModelSpeculativeDecoding);

  mojo::Remote<blink::mojom::AISummarizer> summarizer_remote =
      GetAISummarizerRemote(GetDefaultOptions());

  std::vector<std::string> responses =
      Summarize(*summarizer_remote, kInputString, kContextString);
  // When speculative decoding is disabled, default sampling parameters are used
  // (which differ from greedy sampling), so FakeService emits a "TopK: ..."
  // chunk.
  EXPECT_THAT(responses, testing::Contains(testing::HasSubstr("TopK:")));
}

TEST_F(AISummarizerTest, DestroyAIManagerCancelsPendingPrefill) {
  SetSolutionConfig(CreateSolution(/*prefill_shared_context=*/true));
  fake_broker_->settings().set_append_delay(base::Seconds(10));

  base::HistogramTester histogram_tester;
  base::StatisticsRecorder::HistogramWaiter prefill_started(
      "OptimizationGuide.ModelExecution.OnDeviceAddContextResult.Summarize");

  TestCreateSummarizerClient create_client;
  auto options = GetDefaultOptions();
  options->shared_context = kSharedContextString;
  GetAIManagerRemote()->CreateSummarizer(
      create_client.BindNewPipeAndPassRemote(), std::move(options),
      /*monitor=*/mojo::NullRemote());

  prefill_started.Wait();
  EXPECT_EQ(GetAIManagerContextBoundObjectSetSize(), 1u);
  EXPECT_FALSE(create_client.result().IsReady());

  ai_manager_.reset();
  task_environment()->FastForwardBy(base::Seconds(10));
  EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                  "OptimizationGuide.ModelExecution."
                  "OnDeviceContextTokensProcessed."),
              testing::IsEmpty());
}

TEST_F(AISummarizerTest, DisconnectCreateClientCancelsPendingPrefill) {
  SetSolutionConfig(CreateSolution(/*prefill_shared_context=*/true));
  fake_broker_->settings().set_append_delay(base::Seconds(10));

  base::HistogramTester histogram_tester;
  base::StatisticsRecorder::HistogramWaiter prefill_started(
      "OptimizationGuide.ModelExecution.OnDeviceAddContextResult.Summarize");

  auto create_client = std::make_unique<TestCreateSummarizerClient>();
  auto options = GetDefaultOptions();
  options->shared_context = kSharedContextString;
  GetAIManagerRemote()->CreateSummarizer(
      create_client->BindNewPipeAndPassRemote(), std::move(options),
      /*monitor=*/mojo::NullRemote());

  prefill_started.Wait();
  EXPECT_EQ(GetAIManagerContextBoundObjectSetSize(), 1u);
  EXPECT_FALSE(create_client->result().IsReady());

  create_client.reset();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return GetAIManagerContextBoundObjectSetSize() == 0u; }));
  task_environment()->FastForwardBy(base::Seconds(10));
  EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                  "OptimizationGuide.ModelExecution."
                  "OnDeviceContextTokensProcessed."),
              testing::IsEmpty());
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(AISummarizerTest, VerifyPromptComposition) {
  auto options = GetDefaultOptions();
  options->shared_context = kSharedContextString;
  mojo::Remote<blink::mojom::AISummarizer> summarizer_remote =
      GetAISummarizerRemote(std::move(options));

  // First execution verifies that shared_context, per-call context, and input
  // are all composed into the prompt.
  {
    AITestUtils::TestStreamingResponder responder;
    summarizer_remote->Summarize("First article", "First context",
                                 responder.BindRemote());
    ASSERT_TRUE(responder.WaitForCompletion());
    std::string prompt1 = base::JoinString(responder.responses(), "");
    EXPECT_THAT(prompt1, HasSubstr(kSharedContextString));
    EXPECT_THAT(prompt1, HasSubstr("First context"));
    EXPECT_THAT(prompt1, HasSubstr("First article"));
  }

  // Second execution on the same session verifies that shared_context is
  // retained while execution fields are updated without leaking previous
  // inputs.
  {
    AITestUtils::TestStreamingResponder responder;
    summarizer_remote->Summarize("Second article", "Second context",
                                 responder.BindRemote());
    ASSERT_TRUE(responder.WaitForCompletion());
    std::string prompt2 = base::JoinString(responder.responses(), "");
    EXPECT_THAT(prompt2, HasSubstr(kSharedContextString));
    EXPECT_THAT(prompt2, HasSubstr("Second context"));
    EXPECT_THAT(prompt2, HasSubstr("Second article"));
    EXPECT_THAT(prompt2, Not(HasSubstr("First article")));
  }
}

#if !BUILDFLAG(IS_ANDROID)
constexpr uint32_t kSpeedMaxExecuteTokens = 8192;

// Returns options that satisfy all speed preference compatibility checks.
// Negative speed-preference tests mutate a single field from this baseline so
// they isolate the intended incompatibility check.
blink::mojom::AISummarizerCreateOptionsPtr GetDefaultSpeedOptions() {
  auto options = GetDefaultOptions();
  options->preference = blink::mojom::PerformancePreference::kSpeed;
  options->format = blink::mojom::AISummarizerFormat::kPlainText;
  options->output_language = blink::mojom::AILanguageCode::New("en");
  return options;
}

class AISummarizerWithFeatureConfigTest : public AISummarizerTest {
 public:
  void SetupBroker() override {
    proto::SummarizerFeatureConfig summarizer_cfg;
    summarizer_cfg.set_default_use_case("summarizer_api");
    (*summarizer_cfg.mutable_preference_use_cases())["speed"] =
        "summarizer_small_expert_model";
    (*summarizer_cfg.mutable_preference_use_cases())["capability"] =
        "summarizer_api";
    (*summarizer_cfg.mutable_experimental_use_cases())["v4"] =
        "summarizer_gemma4";

    // Explicit BaseModelRecipeArgs and empty FakeBaseModelAsset::Content are
    // needed: ScenarioBuilder::AddBaseModel(name) defaults to 100 max_tokens
    // and non-empty cache weights (1015, 1016, 1017), which causes
    // FakeOnDeviceModel to emit dummy cache weight response chunks.
    constexpr uint32_t kDefaultMaxTokens = 8096;
    proto::SolutionConfig default_solution = CreateSolution();

    proto::SolutionConfig speed_solution = default_solution;
    speed_solution.mutable_feature()
        ->mutable_input_config()
        ->set_max_execute_tokens(kSpeedMaxExecuteTokens);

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
        .AddBaseModel(
            "small_expert_base",
            optimization_guide::BaseModelRecipeArgs(
                proto::BaseModelRecipe::BACKEND_TYPE_CPU,
                proto::BaseModelRecipe::PERFORMANCE_HINT_UNSPECIFIED,
                {}, kDefaultMaxTokens),
            optimization_guide::FakeBaseModelAsset::Content{}, "1.0.0.0")
        .AddUnsafeSolution("summarizer_api", "base", default_solution)
        .AddUnsafeSolution("summarizer_small_expert_model", "small_expert_base",
                           speed_solution)
        .AddUnsafeSolution("summarizer_gemma4", "gemma4_base",
                           default_solution)
        .SetFeatureConfig("summarizer_api",
                          optimization_guide::AnyWrapProto(summarizer_cfg))
        .Finish();

    fake_broker_->settings().performance_class =
        on_device_model::mojom::PerformanceClass::kHigh;
    fake_broker_->Startup();
  }
};

class AISummarizerSpeedPreferenceParamsTest
    : public AISummarizerWithFeatureConfigTest,
      public testing::WithParamInterface<
          std::tuple<blink::mojom::AISummarizerType,
                     blink::mojom::AISummarizerLength>> {};

TEST_P(AISummarizerSpeedPreferenceParamsTest,
       CanCreateAndCreateWithManifestSpeedPreference) {
  const auto [type, length] = GetParam();
  auto options = GetDefaultOptions();
  options->preference = blink::mojom::PerformancePreference::kSpeed;
  options->type = type;
  options->length = length;
  options->output_language = blink::mojom::AILanguageCode::New("en");

  fake_broker_->client().RequestAssetsFor("summarizer_small_expert_model");
  // Passively wait for the manifest broker to finish loading assets on the
  // background thread pool before checking availability. Polling
  // CanCreateSummarizer() with a nested TestFuture inside
  // base::test::RunUntil() posts immediate Mojo tasks on every idle callback,
  // which can starve worker threads and freeze MOCK_TIME in a tight loop.
  base::test::TestFuture<base::WeakPtr<optimization_guide::ModelClient>>
      client_future;
  fake_broker_->client()
      .GetSubscriber("summarizer_small_expert_model")
      .WaitForClient(client_future.GetCallback());
  ASSERT_TRUE(client_future.Get());

  base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult>
      availability_future;
  GetAIManagerInterface()->CanCreateSummarizer(
      options.Clone(), availability_future.GetCallback());
  EXPECT_EQ(availability_future.Get(),
            blink::mojom::ModelAvailabilityCheckResult::kAvailable);

  TestCreateSummarizerClient summarizer_client;
  GetAIManagerRemote()->CreateSummarizer(
      summarizer_client.BindNewPipeAndPassRemote(), std::move(options),
      /*monitor=*/mojo::NullRemote());

  auto result = summarizer_client.result().Take();
  EXPECT_TRUE(result.has_value());
  EXPECT_EQ(summarizer_client.context_window(), kSpeedMaxExecuteTokens);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    AISummarizerSpeedPreferenceParamsTest,
    testing::Combine(
        testing::Values(blink::mojom::AISummarizerType::kTLDR,
                        blink::mojom::AISummarizerType::kKeyPoints,
                        blink::mojom::AISummarizerType::kHeadline),
        testing::Values(blink::mojom::AISummarizerLength::kShort,
                        blink::mojom::AISummarizerLength::kMedium,
                        blink::mojom::AISummarizerLength::kLong)));

TEST_F(AISummarizerWithFeatureConfigTest,
       CanCreateAndCreateWithManifestAutoPreference) {
  // Even if gemma4 assets are available, it shouldn't use it by default.
  // Since summarizer_api is the default use case, and it's not downloaded yet,
  // it should return kDownloadable.
  fake_broker_->client().RequestAssetsFor("summarizer_gemma4");

  auto options = GetDefaultOptions();

  base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult>
      gemma4_future;
  GetAIManagerInterface()->CanCreateSummarizer(options.Clone(),
                                               gemma4_future.GetCallback());
  EXPECT_EQ(gemma4_future.Get(),
            blink::mojom::ModelAvailabilityCheckResult::kDownloadable);

  // Now request assets for summarizer_api, and it should return kAvailable.
  fake_broker_->client().RequestAssetsFor("summarizer_api");
  ASSERT_TRUE(base::test::RunUntil([&] {
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    GetAIManagerInterface()->CanCreateSummarizer(options.Clone(),
                                                 future.GetCallback());
    return future.Get() ==
           blink::mojom::ModelAvailabilityCheckResult::kAvailable;
  }));

  TestCreateSummarizerClient summarizer_client;
  GetAIManagerRemote()->CreateSummarizer(
      summarizer_client.BindNewPipeAndPassRemote(), std::move(options),
      /*monitor=*/mojo::NullRemote());

  auto result = summarizer_client.result().Take();
  EXPECT_TRUE(result.has_value());
}

// TODO(crbug.com/543507245): Flaky.
TEST_F(AISummarizerWithFeatureConfigTest,
       DISABLED_CanCreateAndCreateWithManifestCapabilityPreference) {
  fake_broker_->client().RequestAssetsFor("summarizer_api");
  auto options = GetDefaultOptions();
  options->preference = blink::mojom::PerformancePreference::kCapability;
  options->output_language = blink::mojom::AILanguageCode::New("en");

  ASSERT_TRUE(base::test::RunUntil([&] {
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    GetAIManagerInterface()->CanCreateSummarizer(options.Clone(),
                                                 future.GetCallback());
    return future.Get() ==
           blink::mojom::ModelAvailabilityCheckResult::kAvailable;
  }));

  TestCreateSummarizerClient summarizer_client;
  GetAIManagerRemote()->CreateSummarizer(
      summarizer_client.BindNewPipeAndPassRemote(), std::move(options),
      /*monitor=*/mojo::NullRemote());

  auto result = summarizer_client.result().Take();
  EXPECT_TRUE(result.has_value());
}

TEST_F(AISummarizerWithFeatureConfigTest,
       CanCreateMarkdownFormatForSpeedPreference) {
  auto* tester = content::RenderFrameHostTester::For(main_rfh());
  const size_t baseline_count = tester->GetConsoleMessages().size();

  // Plain text is compatible and does not log the markdown warning.
  {
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    GetAIManagerInterface()->CanCreateSummarizer(GetDefaultSpeedOptions(),
                                                 future.GetCallback());
    EXPECT_EQ(future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kDownloadable);
    EXPECT_EQ(tester->GetConsoleMessages().size(), baseline_count);
  }

  // Markdown format is compatible with speed preference and logs a warning
  // once.
  {
    auto options = GetDefaultSpeedOptions();
    options->format = blink::mojom::AISummarizerFormat::kMarkDown;
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    GetAIManagerInterface()->CanCreateSummarizer(std::move(options),
                                                 future.GetCallback());
    EXPECT_EQ(future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kDownloadable);
    const auto& messages = tester->GetConsoleMessages();
    ASSERT_EQ(messages.size(), baseline_count + 1);
    EXPECT_EQ(messages.back(),
              "The 'speed' performance preference utilizes a model with "
              "limited support for 'markdown' format.");
  }

  // Calling again with markdown does not duplicate the console warning.
  {
    auto options = GetDefaultSpeedOptions();
    options->format = blink::mojom::AISummarizerFormat::kMarkDown;
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    GetAIManagerInterface()->CanCreateSummarizer(std::move(options),
                                                 future.GetCallback());
    EXPECT_EQ(future.Get(),
              blink::mojom::ModelAvailabilityCheckResult::kDownloadable);
    EXPECT_EQ(tester->GetConsoleMessages().size(), baseline_count + 1);
  }
}

TEST_F(AISummarizerWithFeatureConfigTest,
       CanCreateIncompatibleTypeForSpeedPreference) {
  // Incompatible because speed preference does not support kTeaser type.
  auto options = GetDefaultSpeedOptions();
  options->type = blink::mojom::AISummarizerType::kTeaser;

  base::MockCallback<AIManager::CanCreateSummarizerCallback> callback;
  EXPECT_CALL(callback, Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableIncompatiblePreferenceOptions));

  GetAIManagerInterface()->CanCreateSummarizer(std::move(options),
                                               callback.Get());
}

TEST_F(AISummarizerWithFeatureConfigTest,
       CanCreateIncompatibleOutputLanguageForSpeedPreference) {
  // Non-English output language is incompatible with speed preference.
  {
    auto options = GetDefaultSpeedOptions();
    options->output_language = blink::mojom::AILanguageCode::New("fr");

    base::MockCallback<AIManager::CanCreateSummarizerCallback> callback;
    EXPECT_CALL(callback, Run(blink::mojom::ModelAvailabilityCheckResult::
                                  kUnavailableIncompatiblePreferenceOptions));

    GetAIManagerInterface()->CanCreateSummarizer(std::move(options),
                                                 callback.Get());
  }

  // Missing (empty) output language with no inferred language is also
  // incompatible with speed preference.
  {
    auto options = GetDefaultSpeedOptions();
    options->output_language = blink::mojom::AILanguageCode::New("");

    base::MockCallback<AIManager::CanCreateSummarizerCallback> callback;
    EXPECT_CALL(callback, Run(blink::mojom::ModelAvailabilityCheckResult::
                                  kUnavailableIncompatiblePreferenceOptions));

    GetAIManagerInterface()->CanCreateSummarizer(std::move(options),
                                                 callback.Get());
  }
}

TEST_F(AISummarizerWithFeatureConfigTest,
       CanCreateIncompatibleInputLanguageForSpeedPreference) {
  auto options = GetDefaultSpeedOptions();
  options->expected_input_languages = AITestUtils::ToMojoLanguageCodes({"fr"});

  base::MockCallback<AIManager::CanCreateSummarizerCallback> callback;
  EXPECT_CALL(callback, Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableIncompatiblePreferenceOptions));

  GetAIManagerInterface()->CanCreateSummarizer(std::move(options),
                                               callback.Get());
}

TEST_F(AISummarizerWithFeatureConfigTest,
       CanCreateIncompatibleContextLanguageForSpeedPreference) {
  auto options = GetDefaultSpeedOptions();
  options->expected_context_languages =
      AITestUtils::ToMojoLanguageCodes({"fr"});

  base::MockCallback<AIManager::CanCreateSummarizerCallback> callback;
  EXPECT_CALL(callback, Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableIncompatiblePreferenceOptions));

  GetAIManagerInterface()->CanCreateSummarizer(std::move(options),
                                               callback.Get());
}

TEST_F(AISummarizerWithFeatureConfigTest,
       CanCreateIncompatibleSharedContextForSpeedPreference) {
  auto options = GetDefaultSpeedOptions();
  options->shared_context = "non-empty context";

  base::MockCallback<AIManager::CanCreateSummarizerCallback> callback;
  EXPECT_CALL(callback, Run(blink::mojom::ModelAvailabilityCheckResult::
                                kUnavailableIncompatiblePreferenceOptions));

  GetAIManagerInterface()->CanCreateSummarizer(std::move(options),
                                               callback.Get());
}

TEST_F(AISummarizerWithFeatureConfigTest,
       CanCreateSummarizerSpeedPreferenceFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      blink::features::kAISummarizationPerformancePreference);

  mojo::test::BadMessageObserver observer;
  GetAIManagerRemote()->CanCreateSummarizer(GetDefaultSpeedOptions(),
                                            base::DoNothing());
  EXPECT_EQ(observer.WaitForBadMessage(),
            "Speed preference requested but feature disabled");
}

TEST_F(AISummarizerWithFeatureConfigTest,
       CanCreateSummarizerNoServiceWithManifestBroker) {
  SetupNullOptimizationGuideKeyedService();

  base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
  GetAIManagerInterface()->CanCreateSummarizer(GetDefaultOptions(),
                                               future.GetCallback());
  EXPECT_EQ(future.Get(), blink::mojom::ModelAvailabilityCheckResult::
                              kUnavailableServiceNotRunning);
}

TEST_F(AISummarizerWithFeatureConfigTest,
       CreateIncompatibleOptionsForSpeedPreference) {
  // Incompatible because speed preference does not support kTeaser type.
  auto options = GetDefaultSpeedOptions();
  options->type = blink::mojom::AISummarizerType::kTeaser;

  TestCreateSummarizerClient create_summarizer_client;
  mojo::test::BadMessageObserver observer;
  GetAIManagerRemote()->CreateSummarizer(
      create_summarizer_client.BindNewPipeAndPassRemote(), std::move(options),
      /*monitor=*/mojo::NullRemote());

  EXPECT_EQ(observer.WaitForBadMessage(),
            "Incompatible speed preference options");
}

TEST_F(AISummarizerWithFeatureConfigTest,
       SummarizeWithSpeedPreferenceAndContextFails) {
  fake_broker_->client().RequestAssetsFor(
      "summarizer_small_expert_model");

  TestCreateSummarizerClient summarizer_client;
  GetAIManagerRemote()->CreateSummarizer(
      summarizer_client.BindNewPipeAndPassRemote(), GetDefaultSpeedOptions(),
      /*monitor=*/mojo::NullRemote());

  auto result = summarizer_client.result().Take();
  ASSERT_TRUE(result.has_value());

  mojo::Remote<blink::mojom::AISummarizer> summarizer_remote(
      std::move(result.value()));

  AITestUtils::TestStreamingResponder responder;
  summarizer_remote->Summarize("input", "non-empty context",
                               responder.BindRemote());
  EXPECT_FALSE(responder.WaitForCompletion());
  EXPECT_EQ(responder.error_status(),
            blink::mojom::ModelStreamingResponseStatus::kErrorInvalidRequest);
}

TEST_F(AISummarizerWithFeatureConfigTest,
       InputLimitExceededErrorSpeedPreference) {
  fake_broker_->client().RequestAssetsFor(
      "summarizer_small_expert_model");

  TestCreateSummarizerClient summarizer_client;
  GetAIManagerRemote()->CreateSummarizer(
      summarizer_client.BindNewPipeAndPassRemote(), GetDefaultSpeedOptions(),
      /*monitor=*/mojo::NullRemote());

  auto result = summarizer_client.result().Take();
  ASSERT_TRUE(result.has_value());

  mojo::Remote<blink::mojom::AISummarizer> summarizer_remote(
      std::move(result.value()));

  fake_broker_->settings().set_size_in_tokens(kSpeedMaxExecuteTokens + 1);

  AITestUtils::TestStreamingResponder responder;
  summarizer_remote->Summarize("input", "", responder.BindRemote());
  EXPECT_FALSE(responder.WaitForCompletion());
  EXPECT_EQ(responder.error_status(),
            blink::mojom::ModelStreamingResponseStatus::kErrorInputTooLarge);
  ASSERT_EQ(responder.quota_error_info().requested, kSpeedMaxExecuteTokens + 1);
  ASSERT_EQ(responder.quota_error_info().quota, kSpeedMaxExecuteTokens);
}

TEST_F(AISummarizerWithFeatureConfigTest,
       CanCreateAndCreateWithManifestGemma4) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      on_device_model::features::kAIApiFoundationalModel,
      {{"model_version", "v4"}});

  fake_broker_->client().RequestAssetsFor("summarizer_gemma4");
  ASSERT_TRUE(base::test::RunUntil([&] {
    base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
    ai_manager_->CanCreateSummarizer(GetDefaultOptions(), future.GetCallback());
    return future.Get() ==
           blink::mojom::ModelAvailabilityCheckResult::kAvailable;
  }));

  // Verify CreateSummarizer can retrieve the model successfully.
  TestCreateSummarizerClient create_summarizer_client;
  GetAIManagerRemote()->CreateSummarizer(
      create_summarizer_client.BindNewPipeAndPassRemote(), GetDefaultOptions(),
      /*monitor=*/mojo::NullRemote());

  auto result = create_summarizer_client.result().Take();
  EXPECT_TRUE(result.has_value());
}

TEST_F(AISummarizerWithFeatureConfigTest,
       CanCreateBeforeDownloadGemma4) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      on_device_model::features::kAIApiFoundationalModel,
      {{"model_version", "v4"}});

  // Assets are requested for summarizer_api, but since gemma4 is the configured
  // model_version, we should get kDownloadable for gemma4.
  fake_broker_->client().RequestAssetsFor("summarizer_api");

  base::test::TestFuture<blink::mojom::ModelAvailabilityCheckResult> future;
  ai_manager_->CanCreateSummarizer(GetDefaultOptions(), future.GetCallback());
  EXPECT_EQ(future.Get(),
            blink::mojom::ModelAvailabilityCheckResult::kDownloadable);
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace
