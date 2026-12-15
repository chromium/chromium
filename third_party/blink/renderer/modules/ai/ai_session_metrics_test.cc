// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/ai/ai_session_metrics.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/notreached.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "components/language_detection/content/common/language_detection.mojom-blink.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/ai/ai_common.mojom-blink.h"
#include "third_party/blink/public/mojom/ai/ai_language_model.mojom-blink.h"
#include "third_party/blink/public/mojom/ai/ai_manager.mojom-blink-test-utils.h"
#include "third_party/blink/public/mojom/ai/ai_semantic_embedder.mojom-blink.h"
#include "third_party/blink/public/mojom/ai/ai_summarizer.mojom-blink.h"
#include "third_party/blink/public/mojom/frame/user_activation_notification_type.mojom-blink.h"
#include "third_party/blink/public/mojom/on_device_translation/translation_manager.mojom-blink.h"
#include "third_party/blink/public/mojom/on_device_translation/translator.mojom-blink.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/renderer/bindings/core/v8/idl_types.h"
#include "third_party/blink/renderer/bindings/core/v8/script_evaluation_result.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_tester.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_detector_create_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_create_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_semantic_embedder.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_semantic_embedder_create_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_translator.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_translator_create_options.h"
#include "third_party/blink/renderer/core/dom/abort_controller.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/script/classic_script.h"
#include "third_party/blink/renderer/modules/ai/language_model.h"
#include "third_party/blink/renderer/modules/ai/on_device_translation/language_detector.h"
#include "third_party/blink/renderer/modules/ai/on_device_translation/translator.h"
#include "third_party/blink/renderer/modules/ai/semantic_embedder.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"

#if !BUILDFLAG(IS_ANDROID)
#include "third_party/blink/public/mojom/ai/ai_decision_model.mojom-blink.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_decision_model.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_decision_model_create_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_decision_model_question.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_decision_model_question_type.h"
#include "third_party/blink/renderer/modules/ai/decision_model.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace blink {
namespace {

class FakeSessionLanguageModel : public mojom::blink::AILanguageModel {
 public:
  explicit FakeSessionLanguageModel(
      mojo::PendingReceiver<mojom::blink::AILanguageModel> receiver)
      : receiver_(this, std::move(receiver)) {}

  void Prompt(Vector<mojom::blink::AILanguageModelPromptPtr> /*prompt*/,
              on_device_model::mojom::blink::ResponseConstraintPtr /*c*/,
              std::optional<mojom::blink::AILanguageModelThinkingEffort> /*e*/,
              mojo::PendingRemote<mojom::blink::ModelStreamingResponder>
              /*pending_responder*/) override {}
  void Append(Vector<mojom::blink::AILanguageModelPromptPtr> /*prompt*/,
              mojo::PendingRemote<mojom::blink::ModelStreamingResponder>
              /*client*/) override {}
  void MeasureInputUsage(
      Vector<mojom::blink::AILanguageModelPromptPtr> /*prompt*/,
      MeasureInputUsageCallback callback) override {
    std::move(callback).Run(0);
  }
  void Destroy() override {}
  void Fork(
      mojo::PendingRemote<mojom::blink::AIManagerCreateLanguageModelClient>
          client) override {
    mojo::PendingRemote<mojom::blink::AILanguageModel> pending_remote;
    cloned_model_ = std::make_unique<FakeSessionLanguageModel>(
        pending_remote.InitWithNewPipeAndPassReceiver());
    auto info = mojom::blink::AILanguageModelInstanceInfo::New();
    info->sampling_params =
        mojom::blink::AILanguageModelSamplingParams::New(3, 1.0f);
    mojo::Remote<mojom::blink::AIManagerCreateLanguageModelClient>(
        std::move(client))
        ->OnResult(std::move(pending_remote), std::move(info));
  }

  std::unique_ptr<FakeSessionLanguageModel> cloned_model_;
  mojo::Receiver<mojom::blink::AILanguageModel> receiver_;
};

class FakeSessionSummarizer : public mojom::blink::AISummarizer {
 public:
  explicit FakeSessionSummarizer(
      mojo::PendingReceiver<mojom::blink::AISummarizer> receiver)
      : receiver_(this, std::move(receiver)) {}

  void Summarize(const String& /*input*/,
                 const String& /*context*/,
                 mojo::PendingRemote<mojom::blink::ModelStreamingResponder>
                 /*pending_responder*/) override {}
  void MeasureUsage(const String& /*input*/,
                    const String& /*context*/,
                    MeasureUsageCallback callback) override {
    std::move(callback).Run(10);
  }

  mojo::Receiver<mojom::blink::AISummarizer> receiver_;
};

#if !BUILDFLAG(IS_ANDROID)
class FakeSessionDecisionModel : public mojom::blink::AIDecisionModel {
 public:
  explicit FakeSessionDecisionModel(
      mojo::PendingReceiver<mojom::blink::AIDecisionModel> receiver)
      : receiver_(this, std::move(receiver)) {}

  void Decide(const String& /*input*/, DecideCallback callback) override {
    std::move(callback).Run(
        base::ok(mojom::blink::AIDecisionModelResult::New()));
  }

  mojo::Receiver<mojom::blink::AIDecisionModel> receiver_;
};
#endif  // !BUILDFLAG(IS_ANDROID)

class FakeSessionSemanticEmbedder : public mojom::blink::AISemanticEmbedder {
 public:
  explicit FakeSessionSemanticEmbedder(
      mojo::PendingReceiver<mojom::blink::AISemanticEmbedder> receiver)
      : receiver_(this, std::move(receiver)) {}

  void Embed(uint64_t /*request_id*/,
             const Vector<String>& /*inputs*/,
             mojom::blink::AISemanticEmbedderEmbedOptionsPtr /*options*/,
             EmbedCallback callback) override {
    std::move(callback).Run(mojom::blink::SemanticEmbedderResult::New());
  }
  void CancelEmbed(uint64_t /*request_id*/) override {}

  mojo::Receiver<mojom::blink::AISemanticEmbedder> receiver_;
};

class FakeSessionTranslator : public mojom::blink::Translator {
 public:
  explicit FakeSessionTranslator(
      mojo::PendingReceiver<mojom::blink::Translator> receiver)
      : receiver_(this, std::move(receiver)) {}

  void Translate(const String& /*input*/,
                 mojo::PendingRemote<mojom::blink::ModelStreamingResponder>
                 /*pending_responder*/) override {}
  void TranslateStreaming(
      const String& /*input*/,
      mojo::PendingRemote<mojom::blink::ModelStreamingResponder>
      /*pending_responder*/) override {}

  mojo::Receiver<mojom::blink::Translator> receiver_;
};

class FakeSessionTranslationManager : public mojom::blink::TranslationManager {
 public:
  void Bind(mojo::ScopedMessagePipeHandle handle) {
    receiver_.reset();
    receiver_.Bind(mojo::PendingReceiver<mojom::blink::TranslationManager>(
        std::move(handle)));
  }

  void TranslationAvailable(mojom::blink::TranslatorLanguageCodePtr /*source*/,
                            mojom::blink::TranslatorLanguageCodePtr /*target*/,
                            TranslationAvailableCallback callback) override {
    std::move(callback).Run(availability_);
  }

  void CreateTranslator(
      mojo::PendingRemote<
          mojom::blink::TranslationManagerCreateTranslatorClient> client,
      mojom::blink::TranslatorCreateOptionsPtr options) override {
    mojo::Remote<mojom::blink::TranslationManagerCreateTranslatorClient>
        remote_client(std::move(client));
    if (create_error_) {
      remote_client->OnResult(
          mojom::blink::CreateTranslatorResult::NewError(*create_error_),
          nullptr, nullptr, /*input_quota=*/std::nullopt);
      return;
    }
    mojo::PendingRemote<mojom::blink::Translator> pending_remote;
    translator_.emplace(pending_remote.InitWithNewPipeAndPassReceiver());
    remote_client->OnResult(mojom::blink::CreateTranslatorResult::NewTranslator(
                                std::move(pending_remote)),
                            std::move(options->source_lang),
                            std::move(options->target_lang),
                            /*input_quota=*/4096);
  }

  mojom::blink::CanCreateTranslatorResult availability_ =
      mojom::blink::CanCreateTranslatorResult::kReadily;
  std::optional<mojom::blink::CreateTranslatorError> create_error_;
  std::optional<FakeSessionTranslator> translator_;
  mojo::Receiver<mojom::blink::TranslationManager> receiver_{this};
};

class FakeSessionLanguageDetectionDriver
    : public language_detection::mojom::blink::ContentLanguageDetectionDriver {
 public:
  void Bind(mojo::ScopedMessagePipeHandle handle) {
    receiver_.reset();
    receiver_.Bind(
        mojo::PendingReceiver<
            language_detection::mojom::blink::ContentLanguageDetectionDriver>(
            std::move(handle)));
  }

  void GetLanguageDetectionModelStatus(
      GetLanguageDetectionModelStatusCallback callback) override {
    if (disconnect_on_status_) {
      receiver_.reset();
      return;
    }
    std::move(callback).Run(status_);
  }

  void GetLanguageDetectionModel(
      GetLanguageDetectionModelCallback callback) override {
    ++load_model_call_count_;
    if (disconnect_on_load_) {
      receiver_.reset();
      return;
    }
    std::move(callback).Run(base::File());
  }

  language_detection::mojom::blink::LanguageDetectionModelStatus status_ =
      language_detection::mojom::blink::LanguageDetectionModelStatus::kReadily;
  int load_model_call_count_ = 0;
  bool disconnect_on_status_ = false;
  bool disconnect_on_load_ = false;
  mojo::Receiver<
      language_detection::mojom::blink::ContentLanguageDetectionDriver>
      receiver_{this};
};

class FakeSessionAIManager
    : public mojom::blink::AIManagerInterceptorForTesting {
 public:
  FakeSessionAIManager() = default;
  ~FakeSessionAIManager() override = default;

  mojom::blink::AIManager* GetForwardingInterface() override { NOTREACHED(); }

  void Bind(mojo::ScopedMessagePipeHandle handle) {
    receiver_.reset();
    receiver_.Bind(
        mojo::PendingReceiver<mojom::blink::AIManager>(std::move(handle)));
  }

  void CanCreateLanguageModel(
      mojom::blink::AILanguageModelCreateOptionsPtr /*options*/,
      CanCreateLanguageModelCallback callback) override {
    std::move(callback).Run(availability_result_);
  }

  void CreateLanguageModel(
      mojo::PendingRemote<mojom::blink::AIManagerCreateLanguageModelClient>
          client,
      mojom::blink::AILanguageModelCreateOptionsPtr /*options*/,
      mojo::PendingRemote<on_device_model::mojom::blink::DownloadObserver>
      /*monitor*/) override {
    if (hold_create_client_) {
      held_language_model_client_.Bind(std::move(client));
      if (on_create_held_) {
        std::move(on_create_held_).Run();
      }
      return;
    }
    mojo::Remote<mojom::blink::AIManagerCreateLanguageModelClient>
        remote_client(std::move(client));
    if (create_error_) {
      remote_client->OnError(*create_error_,
                             mojom::blink::QuotaErrorInfo::New(1024, 2048));
      return;
    }
    mojo::PendingRemote<mojom::blink::AILanguageModel> pending_remote;
    language_model_.emplace(pending_remote.InitWithNewPipeAndPassReceiver());
    auto info = mojom::blink::AILanguageModelInstanceInfo::New();
    info->sampling_params =
        mojom::blink::AILanguageModelSamplingParams::New(3, 1.0f);
    remote_client->OnResult(std::move(pending_remote), std::move(info));
  }

  void CanCreateSummarizer(
      mojom::blink::AISummarizerCreateOptionsPtr /*options*/,
      CanCreateSummarizerCallback callback) override {
    std::move(callback).Run(availability_result_);
  }

  void CreateSummarizer(
      mojo::PendingRemote<mojom::blink::AIManagerCreateSummarizerClient> client,
      mojom::blink::AISummarizerCreateOptionsPtr /*options*/,
      mojo::PendingRemote<on_device_model::mojom::blink::DownloadObserver>
      /*monitor*/) override {
    mojo::Remote<mojom::blink::AIManagerCreateSummarizerClient> remote_client(
        std::move(client));
    if (create_error_) {
      remote_client->OnError(*create_error_,
                             mojom::blink::QuotaErrorInfo::New(1024, 2048));
      return;
    }
    mojo::PendingRemote<mojom::blink::AISummarizer> pending_remote;
    summarizer_.emplace(pending_remote.InitWithNewPipeAndPassReceiver());
    remote_client->OnResult(std::move(pending_remote), /*context_window=*/4096);
  }

#if !BUILDFLAG(IS_ANDROID)
  void CanCreateDecisionModel(
      mojom::blink::AIDecisionModelCreateOptionsPtr /*options*/,
      CanCreateDecisionModelCallback callback) override {
    std::move(callback).Run(availability_result_);
  }

  void CreateDecisionModel(
      mojo::PendingRemote<mojom::blink::AIManagerCreateDecisionModelClient>
          client,
      mojom::blink::AIDecisionModelCreateOptionsPtr /*options*/,
      mojo::PendingRemote<on_device_model::mojom::blink::DownloadObserver>
      /*monitor*/) override {
    mojo::Remote<mojom::blink::AIManagerCreateDecisionModelClient>
        remote_client(std::move(client));
    if (create_error_) {
      remote_client->OnError(*create_error_,
                             mojom::blink::QuotaErrorInfo::New(1024, 2048));
      return;
    }
    mojo::PendingRemote<mojom::blink::AIDecisionModel> pending_remote;
    decision_model_.emplace(pending_remote.InitWithNewPipeAndPassReceiver());
    remote_client->OnSessionCreated(std::move(pending_remote));
  }
#endif  // !BUILDFLAG(IS_ANDROID)

  void CanCreateSemanticEmbedder(
      mojom::blink::AISemanticEmbedderCreateOptionsPtr /*options*/,
      CanCreateSemanticEmbedderCallback callback) override {
    std::move(callback).Run(availability_result_);
  }

  void CreateSemanticEmbedder(
      mojo::PendingRemote<mojom::blink::AIManagerCreateSemanticEmbedderClient>
          client,
      mojom::blink::AISemanticEmbedderCreateOptionsPtr /*options*/,
      mojo::PendingRemote<on_device_model::mojom::blink::DownloadObserver>
      /*monitor*/) override {
    mojo::Remote<mojom::blink::AIManagerCreateSemanticEmbedderClient>
        remote_client(std::move(client));
    if (create_error_) {
      remote_client->OnError(*create_error_);
      return;
    }
    mojo::PendingRemote<mojom::blink::AISemanticEmbedder> pending_remote;
    semantic_embedder_.emplace(pending_remote.InitWithNewPipeAndPassReceiver());
    auto info =
        mojom::blink::AISemanticEmbedderInfo::New(/*max_input_tokens=*/512);
    remote_client->OnResult(std::move(pending_remote), std::move(info));
  }

  mojom::blink::ModelAvailabilityCheckResult availability_result_ =
      mojom::blink::ModelAvailabilityCheckResult::kAvailable;
  bool hold_create_client_ = false;
  base::OnceClosure on_create_held_;
  std::optional<mojom::blink::AIManagerCreateClientError> create_error_;
  mojo::Remote<mojom::blink::AIManagerCreateLanguageModelClient>
      held_language_model_client_;
  std::optional<FakeSessionLanguageModel> language_model_;
  std::optional<FakeSessionSummarizer> summarizer_;
#if !BUILDFLAG(IS_ANDROID)
  std::optional<FakeSessionDecisionModel> decision_model_;
#endif  // !BUILDFLAG(IS_ANDROID)
  std::optional<FakeSessionSemanticEmbedder> semantic_embedder_;
  mojo::Receiver<mojom::blink::AIManager> receiver_{this};
};

class AISessionMetricsTest : public testing::Test {
 protected:
  [[nodiscard]] base::ScopedClosureRunner BindInterfaces(
      V8TestingScope& scope) {
    const BrowserInterfaceBrokerProxy& broker =
        scope.GetExecutionContext()->GetBrowserInterfaceBroker();
    broker.SetBinderForTesting(mojom::blink::AIManager::Name_, {});
    broker.SetBinderForTesting(mojom::blink::TranslationManager::Name_, {});
    broker.SetBinderForTesting(
        language_detection::mojom::blink::ContentLanguageDetectionDriver::Name_,
        {});
    broker.SetBinderForTesting(
        mojom::blink::AIManager::Name_,
        BindRepeating(&FakeSessionAIManager::Bind, Unretained(&manager_)));
    broker.SetBinderForTesting(
        mojom::blink::TranslationManager::Name_,
        BindRepeating(&FakeSessionTranslationManager::Bind,
                      Unretained(&translation_manager_)));
    broker.SetBinderForTesting(
        language_detection::mojom::blink::ContentLanguageDetectionDriver::Name_,
        BindRepeating(&FakeSessionLanguageDetectionDriver::Bind,
                      Unretained(&language_detection_driver_)));
    return base::ScopedClosureRunner(BindOnce(
        [](const BrowserInterfaceBrokerProxy* broker) {
          broker->SetBinderForTesting(mojom::blink::AIManager::Name_, {});
          broker->SetBinderForTesting(mojom::blink::TranslationManager::Name_,
                                      {});
          broker->SetBinderForTesting(language_detection::mojom::blink::
                                          ContentLanguageDetectionDriver::Name_,
                                      {});
        },
        Unretained(&broker)));
  }

  test::TaskEnvironment task_environment_;
  ScopedAIPromptAPIForTest scoped_prompt_api_{true};
  ScopedTranslationAPIForTest scoped_translation_api_{true};
  FakeSessionAIManager manager_;
  FakeSessionTranslationManager translation_manager_;
  FakeSessionLanguageDetectionDriver language_detection_driver_;
};

TEST_F(AISessionMetricsTest, LanguageModelDownloadRequiredCreateSuccess) {
  manager_.availability_result_ =
      mojom::blink::ModelAvailabilityCheckResult::kDownloadable;
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  auto unbind = BindInterfaces(scope);

  LocalFrame::NotifyUserActivation(
      &scope.GetFrame(), mojom::blink::UserActivationNotificationType::kTest);

  base::HistogramTester histograms;
  DummyExceptionStateForTesting exception_state;
  ScriptPromiseTester create_tester(
      script_state,
      LanguageModel::create(script_state, LanguageModelCreateOptions::Create(),
                            exception_state));
  create_tester.WaitUntilSettled();
  ASSERT_TRUE(create_tester.IsFulfilled());

  histograms.ExpectUniqueSample("AI.Session.LanguageModel.CreateResult",
                                AISessionCreateResult::kSuccess, 1);
  histograms.ExpectUniqueSample(
      "AI.Session.LanguageModel.CreateResult.DownloadRequired",
      AISessionCreateResult::kSuccess, 1);
  histograms.ExpectTotalCount(
      "AI.Session.LanguageModel.CreateDuration.DownloadRequired", 1);
  histograms.ExpectTotalCount("AI.Session.LanguageModel.CreateResult.Available",
                              0);
}

TEST_F(AISessionMetricsTest, DownloadRequiredCreateFailureReasons) {
  manager_.availability_result_ =
      mojom::blink::ModelAvailabilityCheckResult::kDownloadable;
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  auto unbind = BindInterfaces(scope);

  // 1. Missing user activation when download is required.
  {
    base::HistogramTester histograms;
    DummyExceptionStateForTesting exception_state;
    ScriptPromiseTester tester(
        script_state, LanguageModel::create(
                          script_state, LanguageModelCreateOptions::Create(),
                          exception_state));
    tester.WaitUntilSettled();
    EXPECT_TRUE(tester.IsRejected());
    histograms.ExpectUniqueSample(
        "AI.Session.LanguageModel.CreateResult.DownloadRequired",
        AISessionCreateResult::kMissingUserActivation, 1);
    histograms.ExpectTotalCount(
        "AI.Session.LanguageModel.CreateDuration.DownloadRequired", 0);
  }

  // 2. Aborted while CreateLanguageModel is in flight waiting for download.
  {
    base::HistogramTester histograms;
    base::test::TestFuture<void> create_in_flight;
    manager_.hold_create_client_ = true;
    manager_.on_create_held_ = create_in_flight.GetCallback();
    LocalFrame::NotifyUserActivation(
        &scope.GetFrame(), mojom::blink::UserActivationNotificationType::kTest);
    AbortController* abort_controller = AbortController::Create(script_state);
    auto* options = LanguageModelCreateOptions::Create();
    options->setSignal(abort_controller->signal());
    DummyExceptionStateForTesting exception_state;
    ScriptPromiseTester tester(
        script_state,
        LanguageModel::create(script_state, options, exception_state));
    ASSERT_TRUE(create_in_flight.Wait());
    abort_controller->abort(script_state);
    tester.WaitUntilSettled();
    EXPECT_TRUE(tester.IsRejected());
    histograms.ExpectUniqueSample(
        "AI.Session.LanguageModel.CreateResult.DownloadRequired",
        AISessionCreateResult::kAbortedOrContextDestroyed, 1);
    manager_.hold_create_client_ = false;
  }

  // 3. Download / model load fails with kUnableToCreateSession.
  {
    base::HistogramTester histograms;
    manager_.create_error_ =
        mojom::blink::AIManagerCreateClientError::kUnableToCreateSession;
    LocalFrame::NotifyUserActivation(
        &scope.GetFrame(), mojom::blink::UserActivationNotificationType::kTest);
    DummyExceptionStateForTesting exception_state;
    ScriptPromiseTester tester(
        script_state, LanguageModel::create(
                          script_state, LanguageModelCreateOptions::Create(),
                          exception_state));
    tester.WaitUntilSettled();
    EXPECT_TRUE(tester.IsRejected());
    histograms.ExpectUniqueSample(
        "AI.Session.LanguageModel.CreateResult.DownloadRequired",
        AISessionCreateResult::kUnableToCreateSession, 1);
    manager_.create_error_.reset();
  }
}

TEST_F(AISessionMetricsTest, AvailableCreateAcrossTaskAPIs) {
  ScopedAISummarizationAPIForTest scoped_summarizer(true);
  ScopedAIEmbeddingsAPIForTest scoped_embeddings(true);
#if !BUILDFLAG(IS_ANDROID)
  ScopedAIDecisionModelAPIForTest scoped_decision_model(true);
#endif  // !BUILDFLAG(IS_ANDROID)
  V8TestingScope scope(KURL("https://example.com"));
  ScriptState* script_state = scope.GetScriptState();
  auto unbind = BindInterfaces(scope);

  // 1. Summarizer Available create().
  {
    base::HistogramTester histograms;
    ClassicScript* script = ClassicScript::CreateUnspecifiedScript(
        "(async () => { await Summarizer.create(); return true; })()");
    ScriptEvaluationResult eval_result =
        script->RunScriptOnScriptStateAndReturnValue(script_state);
    ASSERT_EQ(eval_result.GetResultType(),
              ScriptEvaluationResult::ResultType::kSuccess);
    ScriptPromiseTester tester(
        script_state, ScriptPromise<IDLBoolean>::FromV8Value(
                          script_state, eval_result.GetSuccessValue()));
    tester.WaitUntilSettled();
    ASSERT_TRUE(tester.IsFulfilled());

    histograms.ExpectUniqueSample(
        "AI.Session.Summarizer.CreateResult.Available",
        AISessionCreateResult::kSuccess, 1);
    histograms.ExpectTotalCount(
        "AI.Session.Summarizer.CreateDuration.Available", 1);
  }

#if !BUILDFLAG(IS_ANDROID)
  // 2. DecisionModel Available create().
  {
    base::HistogramTester histograms;
    DummyExceptionStateForTesting exception_state;
    auto* q = DecisionModelQuestion::Create();
    q->setId("q1");
    q->setPrompt("Is it urgent?");
    q->setType(V8DecisionModelQuestionType(
        V8DecisionModelQuestionType::Enum::kBoolean));
    auto* create_opts = DecisionModelCreateOptions::Create();
    create_opts->setQuestions({q});

    ScriptPromiseTester create_tester(
        script_state,
        DecisionModel::create(script_state, create_opts, exception_state));
    create_tester.WaitUntilSettled();
    ASSERT_TRUE(create_tester.IsFulfilled());

    histograms.ExpectUniqueSample(
        "AI.Session.DecisionModel.CreateResult.Available",
        AISessionCreateResult::kSuccess, 1);
    histograms.ExpectTotalCount(
        "AI.Session.DecisionModel.CreateDuration.Available", 1);
  }
#endif  // !BUILDFLAG(IS_ANDROID)

  // 3. SemanticEmbedder Available create() and pre-aborted create() signal.
  {
    base::HistogramTester histograms;
    DummyExceptionStateForTesting exception_state;
    auto* opts = SemanticEmbedderCreateOptions::Create();
    opts->setEmbeddingSpace("embeddinggemma-300m");
    ScriptPromiseTester create_tester(
        script_state,
        SemanticEmbedder::create(script_state, opts, exception_state));
    create_tester.WaitUntilSettled();
    ASSERT_TRUE(create_tester.IsFulfilled());

    histograms.ExpectUniqueSample(
        "AI.Session.SemanticEmbedder.CreateResult.Available",
        AISessionCreateResult::kSuccess, 1);
    histograms.ExpectTotalCount(
        "AI.Session.SemanticEmbedder.CreateDuration.Available", 1);
  }
  {
    base::HistogramTester histograms;
    AbortController* abort_controller = AbortController::Create(script_state);
    abort_controller->abort(script_state);
    auto* opts = LanguageModelCreateOptions::Create();
    opts->setSignal(abort_controller->signal());
    DummyExceptionStateForTesting exception_state;
    ScriptPromiseTester tester(
        script_state,
        LanguageModel::create(script_state, opts, exception_state));
    tester.WaitUntilSettled();
    EXPECT_TRUE(tester.IsRejected());

    histograms.ExpectUniqueSample(
        "AI.Session.LanguageModel.CreateResult",
        AISessionCreateResult::kAbortedOrContextDestroyed, 1);
    histograms.ExpectTotalCount(
        "AI.Session.LanguageModel.CreateResult.DownloadRequired", 0);
    histograms.ExpectTotalCount(
        "AI.Session.LanguageModel.CreateResult.Available", 0);
  }
}

struct UnavailableMappingCase {
  mojom::blink::ModelAvailabilityCheckResult availability;
  AISessionCreateResult expected_result;
};

class AISessionUnavailableMappingTest
    : public AISessionMetricsTest,
      public testing::WithParamInterface<UnavailableMappingCase> {};

TEST_P(AISessionUnavailableMappingTest,
       RecordsMappedReasonOnlyInOverallCreateResult) {
  const auto& param = GetParam();
  manager_.availability_result_ = param.availability;
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  auto unbind = BindInterfaces(scope);

  base::HistogramTester histograms;
  DummyExceptionStateForTesting exception_state;
  ScriptPromiseTester tester(
      script_state,
      LanguageModel::create(script_state, LanguageModelCreateOptions::Create(),
                            exception_state));
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsRejected());

  histograms.ExpectUniqueSample("AI.Session.LanguageModel.CreateResult",
                                param.expected_result, 1);
  histograms.ExpectTotalCount(
      "AI.Session.LanguageModel.CreateResult.DownloadRequired", 0);
  histograms.ExpectTotalCount("AI.Session.LanguageModel.CreateResult.Available",
                              0);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    AISessionUnavailableMappingTest,
    testing::Values(
        UnavailableMappingCase{
            mojom::blink::ModelAvailabilityCheckResult::
                kUnavailableFeatureNotEnabled,
            AISessionCreateResult::kUnavailableFeatureNotEnabled},
        UnavailableMappingCase{
            mojom::blink::ModelAvailabilityCheckResult::
                kUnavailableEnterprisePolicyDisabled,
            AISessionCreateResult::kUnavailableEnterprisePolicyDisabled},
        UnavailableMappingCase{
            mojom::blink::ModelAvailabilityCheckResult::kUnavailableGpuBlocked,
            AISessionCreateResult::kUnavailableGpuBlockedOrModelNotEligible},
        UnavailableMappingCase{
            mojom::blink::ModelAvailabilityCheckResult::
                kUnavailableInsufficientDiskSpace,
            AISessionCreateResult::kUnavailableInsufficientDiskSpace},
        UnavailableMappingCase{
            mojom::blink::ModelAvailabilityCheckResult::
                kUnavailableTooManyRecentCrashes,
            AISessionCreateResult::kUnavailableServiceCrashedOrNotRunning},
        UnavailableMappingCase{
            mojom::blink::ModelAvailabilityCheckResult::
                kUnavailableUnsupportedLanguage,
            AISessionCreateResult::kUnavailableUnsupportedLanguage},
        UnavailableMappingCase{
            mojom::blink::ModelAvailabilityCheckResult::
                kUnavailableSafetyModelNotAvailable,
            AISessionCreateResult::
                kUnavailableModelAdaptationOrDependencyNotAvailable},
        UnavailableMappingCase{
            mojom::blink::ModelAvailabilityCheckResult::kUnavailableUnknown,
            AISessionCreateResult::kUnknown},
        UnavailableMappingCase{mojom::blink::ModelAvailabilityCheckResult::
                                   kUnavailableUnsupportedEmbeddingSpace,
                               AISessionCreateResult::kInvalidOptions},
        UnavailableMappingCase{mojom::blink::ModelAvailabilityCheckResult::
                                   kUnavailableMeteredNetwork,
                               AISessionCreateResult::kDownloadBlocked}));

TEST_F(AISessionMetricsTest, TranslatorAndLanguageDetectorCreateOutcomes) {
  V8TestingScope scope(KURL("https://example.com"));
  ScriptState* script_state = scope.GetScriptState();
  auto unbind = BindInterfaces(scope);

  // 1. LanguageDetector unsupported expectedInputLanguages rejects before
  // observing start state or checking user activation (emitting only to overall
  // CreateResult, with zero per-state samples and no GetLanguageDetectionModel
  // call).
  {
    language_detection_driver_.status_ = language_detection::mojom::blink::
        LanguageDetectionModelStatus::kAfterDownload;
    language_detection_driver_.load_model_call_count_ = 0;
    base::HistogramTester histograms;
    DummyExceptionStateForTesting exception_state;
    auto* create_opts = LanguageDetectorCreateOptions::Create();
    create_opts->setExpectedInputLanguages({"tlh"});
    ScriptPromiseTester create_tester(
        script_state,
        LanguageDetector::create(script_state, create_opts, exception_state));
    create_tester.WaitUntilSettled();
    EXPECT_TRUE(create_tester.IsRejected());
    EXPECT_EQ(language_detection_driver_.load_model_call_count_, 0);
    histograms.ExpectUniqueSample(
        "AI.Session.LanguageDetector.CreateResult",
        AISessionCreateResult::kUnavailableUnsupportedLanguage, 1);
    histograms.ExpectTotalCount(
        "AI.Session.LanguageDetector.CreateResult.Available", 0);
    histograms.ExpectTotalCount(
        "AI.Session.LanguageDetector.CreateResult.DownloadRequired", 0);
  }
  {
    language_detection_driver_.status_ = language_detection::mojom::blink::
        LanguageDetectionModelStatus::kReadily;
    language_detection_driver_.load_model_call_count_ = 0;
    base::HistogramTester histograms;
    DummyExceptionStateForTesting exception_state;
    auto* create_opts = LanguageDetectorCreateOptions::Create();
    create_opts->setExpectedInputLanguages({"tlh"});
    ScriptPromiseTester create_tester(
        script_state,
        LanguageDetector::create(script_state, create_opts, exception_state));
    create_tester.WaitUntilSettled();
    EXPECT_TRUE(create_tester.IsRejected());
    EXPECT_EQ(language_detection_driver_.load_model_call_count_, 0);
    histograms.ExpectUniqueSample(
        "AI.Session.LanguageDetector.CreateResult",
        AISessionCreateResult::kUnavailableUnsupportedLanguage, 1);
    histograms.ExpectTotalCount(
        "AI.Session.LanguageDetector.CreateResult.Available", 0);
    histograms.ExpectTotalCount(
        "AI.Session.LanguageDetector.CreateResult.DownloadRequired", 0);
  }

  // 2. LanguageDetector DownloadRequired missing user activation (before sticky
  // user activation is granted on `scope.GetFrame()`).
  {
    language_detection_driver_.status_ = language_detection::mojom::blink::
        LanguageDetectionModelStatus::kAfterDownload;
    base::HistogramTester histograms;
    DummyExceptionStateForTesting exception_state;
    ScriptPromiseTester create_tester(
        script_state, LanguageDetector::create(
                          script_state, LanguageDetectorCreateOptions::Create(),
                          exception_state));
    create_tester.WaitUntilSettled();
    EXPECT_TRUE(create_tester.IsRejected());
    histograms.ExpectUniqueSample(
        "AI.Session.LanguageDetector.CreateResult.DownloadRequired",
        AISessionCreateResult::kMissingUserActivation, 1);
    language_detection_driver_.status_ = language_detection::mojom::blink::
        LanguageDetectionModelStatus::kReadily;
  }

  // 2. Translator DownloadRequired create() success.
  {
    translation_manager_.availability_ = mojom::blink::
        CanCreateTranslatorResult::kAfterDownloadLanguagePackNotReady;
    LocalFrame::NotifyUserActivation(
        &scope.GetFrame(), mojom::blink::UserActivationNotificationType::kTest);

    base::HistogramTester histograms;
    DummyExceptionStateForTesting exception_state;
    auto* create_opts = TranslatorCreateOptions::Create();
    create_opts->setSourceLanguage("en");
    create_opts->setTargetLanguage("fr");
    ScriptPromiseTester create_tester(
        script_state,
        Translator::create(script_state, create_opts, exception_state));
    create_tester.WaitUntilSettled();
    ASSERT_TRUE(create_tester.IsFulfilled());

    histograms.ExpectUniqueSample(
        "AI.Session.Translator.CreateResult.DownloadRequired",
        AISessionCreateResult::kSuccess, 1);
    histograms.ExpectTotalCount(
        "AI.Session.Translator.CreateDuration.DownloadRequired", 1);
  }

  // 2. Translator kNoNotEnoughDiskSpace without user gesture records
  // kUnavailableInsufficientDiskSpace in overall CreateResult only.
  {
    translation_manager_.availability_ =
        mojom::blink::CanCreateTranslatorResult::kNoNotEnoughDiskSpace;
    base::HistogramTester histograms;
    DummyExceptionStateForTesting exception_state;
    auto* create_opts = TranslatorCreateOptions::Create();
    create_opts->setSourceLanguage("en");
    create_opts->setTargetLanguage("fr");
    ScriptPromiseTester create_tester(
        script_state,
        Translator::create(script_state, create_opts, exception_state));
    create_tester.WaitUntilSettled();
    EXPECT_TRUE(create_tester.IsRejected());

    histograms.ExpectUniqueSample(
        "AI.Session.Translator.CreateResult",
        AISessionCreateResult::kUnavailableInsufficientDiskSpace, 1);
    histograms.ExpectTotalCount(
        "AI.Session.Translator.CreateResult.DownloadRequired", 0);
    histograms.ExpectTotalCount("AI.Session.Translator.CreateResult.Available",
                                0);
  }

  // 3. LanguageDetector driver disconnect during status check records
  // kUnavailableServiceCrashedOrNotRunning immediately.
  {
    language_detection_driver_.disconnect_on_status_ = true;
    base::HistogramTester histograms;
    DummyExceptionStateForTesting exception_state;
    ScriptPromiseTester create_tester(
        script_state, LanguageDetector::create(
                          script_state, LanguageDetectorCreateOptions::Create(),
                          exception_state));
    create_tester.WaitUntilSettled();
    EXPECT_TRUE(create_tester.IsRejected());
    histograms.ExpectUniqueSample(
        "AI.Session.LanguageDetector.CreateResult",
        AISessionCreateResult::kUnavailableServiceCrashedOrNotRunning, 1);
    language_detection_driver_.disconnect_on_status_ = false;
  }

  // 4. Translator invalid BCP-47 language tag and CreateTranslatorError
  // mappings.
  {
    base::HistogramTester histograms;
    ClassicScript* script = ClassicScript::CreateUnspecifiedScript(R"JS(
      (async () => {
        try {
          await Translator.create({
            sourceLanguage: 'invalid tag!',
            targetLanguage: 'fr'
          });
        } catch {}
        return true;
      })()
    )JS");
    ScriptEvaluationResult eval_result =
        script->RunScriptOnScriptStateAndReturnValue(script_state);
    ASSERT_EQ(eval_result.GetResultType(),
              ScriptEvaluationResult::ResultType::kSuccess);
    ScriptPromiseTester tester(
        script_state, ScriptPromise<IDLBoolean>::FromV8Value(
                          script_state, eval_result.GetSuccessValue()));
    tester.WaitUntilSettled();
    ASSERT_TRUE(tester.IsFulfilled());
    histograms.ExpectUniqueSample("AI.Session.Translator.CreateResult",
                                  AISessionCreateResult::kInvalidOptions, 1);
  }
  {
    translation_manager_.availability_ =
        mojom::blink::CanCreateTranslatorResult::kReadily;
    translation_manager_.create_error_ =
        mojom::blink::CreateTranslatorError::kOffline;
    base::HistogramTester histograms;
    DummyExceptionStateForTesting exception_state;
    auto* create_opts = TranslatorCreateOptions::Create();
    create_opts->setSourceLanguage("en");
    create_opts->setTargetLanguage("fr");
    ScriptPromiseTester create_tester(
        script_state,
        Translator::create(script_state, create_opts, exception_state));
    create_tester.WaitUntilSettled();
    EXPECT_TRUE(create_tester.IsRejected());
    histograms.ExpectUniqueSample(
        "AI.Session.Translator.CreateResult.Available",
        AISessionCreateResult::kDownloadFailed, 1);
    translation_manager_.create_error_.reset();
  }

  // 5. `kAfterDownloadTranslatorCreationRequired` records under `.Available`,
  // whereas if `CreateTranslator()` succeeds after a download blocker clears
  // (`kNoDataSaverEnabled` with user activation), only overall `CreateResult`
  // is recorded because `TranslationAvailable()` did not reveal whether packs
  // were already on disk or downloaded.
  {
    translation_manager_.availability_ = mojom::blink::
        CanCreateTranslatorResult::kAfterDownloadTranslatorCreationRequired;
    LocalFrame::NotifyUserActivation(
        &scope.GetFrame(), mojom::blink::UserActivationNotificationType::kTest);
    base::HistogramTester histograms;
    DummyExceptionStateForTesting exception_state;
    auto* create_opts = TranslatorCreateOptions::Create();
    create_opts->setSourceLanguage("en");
    create_opts->setTargetLanguage("fr");
    ScriptPromiseTester create_tester(
        script_state,
        Translator::create(script_state, create_opts, exception_state));
    create_tester.WaitUntilSettled();
    ASSERT_TRUE(create_tester.IsFulfilled());
    histograms.ExpectUniqueSample(
        "AI.Session.Translator.CreateResult.Available",
        AISessionCreateResult::kSuccess, 1);
    histograms.ExpectTotalCount(
        "AI.Session.Translator.CreateDuration.Available", 1);
    histograms.ExpectTotalCount(
        "AI.Session.Translator.CreateResult.DownloadRequired", 0);
  }
  {
    translation_manager_.availability_ =
        mojom::blink::CanCreateTranslatorResult::kNoDataSaverEnabled;
    LocalFrame::NotifyUserActivation(
        &scope.GetFrame(), mojom::blink::UserActivationNotificationType::kTest);
    base::HistogramTester histograms;
    DummyExceptionStateForTesting exception_state;
    auto* create_opts = TranslatorCreateOptions::Create();
    create_opts->setSourceLanguage("en");
    create_opts->setTargetLanguage("fr");
    ScriptPromiseTester create_tester(
        script_state,
        Translator::create(script_state, create_opts, exception_state));
    create_tester.WaitUntilSettled();
    ASSERT_TRUE(create_tester.IsFulfilled());
    histograms.ExpectUniqueSample("AI.Session.Translator.CreateResult",
                                  AISessionCreateResult::kSuccess, 1);
    histograms.ExpectTotalCount("AI.Session.Translator.CreateResult.Available",
                                0);
    histograms.ExpectTotalCount(
        "AI.Session.Translator.CreateDuration.Available", 0);
    histograms.ExpectTotalCount(
        "AI.Session.Translator.CreateResult.DownloadRequired", 0);
    histograms.ExpectTotalCount(
        "AI.Session.Translator.CreateDuration.DownloadRequired", 0);
  }
}

TEST_F(AISessionMetricsTest, TaskAPICreateErrorAndDisconnectPaths) {
  ScopedAISummarizationAPIForTest scoped_summarizer(true);
  ScopedAIProofreadingAPIForTest scoped_proofreader(true);
  ScopedAIEmbeddingsAPIForTest scoped_embeddings(true);
  ScopedAIPromptAPILegacyParamsForTest scoped_legacy_params(true);
#if !BUILDFLAG(IS_ANDROID)
  ScopedAIDecisionModelAPIForTest scoped_decision_model(true);
#endif  // !BUILDFLAG(IS_ANDROID)
  V8TestingScope scope(KURL("https://example.com"));
  ScriptState* script_state = scope.GetScriptState();
  auto unbind = BindInterfaces(scope);

  const auto run_js = [&](const char* code) {
    ClassicScript* script = ClassicScript::CreateUnspecifiedScript(code);
    ScriptEvaluationResult eval_result =
        script->RunScriptOnScriptStateAndReturnValue(script_state);
    ASSERT_EQ(eval_result.GetResultType(),
              ScriptEvaluationResult::ResultType::kSuccess);
    ScriptPromiseTester tester(
        script_state, ScriptPromise<IDLBoolean>::FromV8Value(
                          script_state, eval_result.GetSuccessValue()));
    tester.WaitUntilSettled();
    ASSERT_TRUE(tester.IsFulfilled());
  };

  // 1. Summarizer (AIWritingAssistanceCreateClient): unavailable, missing user
  // activation, OnError, and null OnResult.
  {
    manager_.availability_result_ =
        mojom::blink::ModelAvailabilityCheckResult::kUnavailableGpuBlocked;
    base::HistogramTester histograms;
    run_js(
        "(async () => { try { await Summarizer.create(); } catch {} return "
        "true; })()");
    histograms.ExpectUniqueSample(
        "AI.Session.Summarizer.CreateResult",
        AISessionCreateResult::kUnavailableGpuBlockedOrModelNotEligible, 1);
  }
  {
    manager_.availability_result_ =
        mojom::blink::ModelAvailabilityCheckResult::kDownloadable;
    base::HistogramTester histograms;
    run_js(
        "(async () => { try { await Summarizer.create(); } catch {} return "
        "true; })()");
    histograms.ExpectUniqueSample(
        "AI.Session.Summarizer.CreateResult.DownloadRequired",
        AISessionCreateResult::kMissingUserActivation, 1);
  }
  {
    manager_.availability_result_ =
        mojom::blink::ModelAvailabilityCheckResult::kAvailable;
    manager_.create_error_ =
        mojom::blink::AIManagerCreateClientError::kInitialInputTooLarge;
    base::HistogramTester histograms;
    run_js(
        "(async () => { try { await Summarizer.create(); } catch {} return "
        "true; })()");
    histograms.ExpectUniqueSample(
        "AI.Session.Summarizer.CreateResult.Available",
        AISessionCreateResult::kInitialInputTooLarge, 1);
    manager_.create_error_.reset();
  }

  // 2. SemanticEmbedder OnError.
  {
    manager_.create_error_ =
        mojom::blink::AIManagerCreateClientError::kUnableToCalculateTokenSize;
    base::HistogramTester histograms;
    run_js(R"JS(
      (async () => {
        try {
          await SemanticEmbedder.create({ embeddingSpace: 'embeddinggemma-300m' });
        } catch {}
        return true;
      })()
    )JS");
    histograms.ExpectUniqueSample(
        "AI.Session.SemanticEmbedder.CreateResult.Available",
        AISessionCreateResult::kUnableToCalculateTokenSize, 1);
    manager_.create_error_.reset();
  }

#if !BUILDFLAG(IS_ANDROID)
  // 3. DecisionModel: unsupported expectedInputs, kUnavailable, and OnError.
  {
    base::HistogramTester histograms;
    run_js(R"JS(
      (async () => {
        try {
          await DecisionModel.create({
            questions: [{ id: 'q1', prompt: 'Urgent?', type: 'boolean' }],
            expectedInputs: [{ type: 'image' }]
          });
        } catch {}
        return true;
      })()
    )JS");
    histograms.ExpectUniqueSample("AI.Session.DecisionModel.CreateResult",
                                  AISessionCreateResult::kInvalidOptions, 1);
  }
  {
    manager_.availability_result_ =
        mojom::blink::ModelAvailabilityCheckResult::kUnavailableGpuBlocked;
    base::HistogramTester histograms;
    run_js(R"JS(
      (async () => {
        try {
          await DecisionModel.create({
            questions: [{ id: 'q1', prompt: 'Urgent?', type: 'boolean' }]
          });
        } catch {}
        return true;
      })()
    )JS");
    histograms.ExpectUniqueSample(
        "AI.Session.DecisionModel.CreateResult",
        AISessionCreateResult::kUnavailableGpuBlockedOrModelNotEligible, 1);
    manager_.availability_result_ =
        mojom::blink::ModelAvailabilityCheckResult::kAvailable;
  }
  {
    manager_.create_error_ =
        mojom::blink::AIManagerCreateClientError::kUnableToCreateSession;
    base::HistogramTester histograms;
    run_js(R"JS(
      (async () => {
        try {
          await DecisionModel.create({
            questions: [{ id: 'q1', prompt: 'Urgent?', type: 'boolean' }]
          });
        } catch {}
        return true;
      })()
    )JS");
    histograms.ExpectUniqueSample(
        "AI.Session.DecisionModel.CreateResult.Available",
        AISessionCreateResult::kUnableToCreateSession, 1);
    manager_.create_error_.reset();
  }
#endif  // !BUILDFLAG(IS_ANDROID)

  // 4. LanguageModel invalid sampling params (only topK without temperature)
  // and Proofreader invalid language tag.
  {
    base::HistogramTester histograms;
    run_js(R"JS(
      (async () => {
        try { await LanguageModel.create({ topK: 3 }); } catch {}
        return true;
      })()
    )JS");
    histograms.ExpectUniqueSample("AI.Session.LanguageModel.CreateResult",
                                  AISessionCreateResult::kInvalidOptions, 1);
  }
  {
    base::HistogramTester histograms;
    run_js(R"JS(
      (async () => {
        try {
          await Proofreader.create({
            expectedInputLanguages: ['invalid tag!']
          });
        } catch {}
        return true;
      })()
    )JS");
    histograms.ExpectUniqueSample("AI.Session.Proofreader.CreateResult",
                                  AISessionCreateResult::kInvalidOptions, 1);
  }

  // 5. Disconnected AIManager remote on LanguageModel.create() and
  // Proofreader.create().
  {
    // Earlier `create()` calls bound `manager_.receiver_`; reset it and pump
    // Mojo disconnect notifications via a quick promise round-trip so
    // `ai_manager_remote.is_connected()` becomes false without calling
    // unexported `AIInterfaceProxy` or `Proofreader` C++ symbols.
    manager_.receiver_.reset();
    run_js("(async () => { await Promise.resolve(); return true; })()");

    base::HistogramTester histograms;
    run_js(R"JS(
      (async () => {
        try { await LanguageModel.create(); } catch {}
        try { await Proofreader.create(); } catch {}
        return true;
      })()
    )JS");
    histograms.ExpectUniqueSample(
        "AI.Session.LanguageModel.CreateResult",
        AISessionCreateResult::kUnavailableServiceCrashedOrNotRunning, 1);
    histograms.ExpectUniqueSample(
        "AI.Session.Proofreader.CreateResult",
        AISessionCreateResult::kUnavailableServiceCrashedOrNotRunning, 1);
  }
}

TEST(AISessionCreateRecorderMappingTest, CoversTranslatorErrorsAndStatuses) {
  using mojom::blink::CanCreateTranslatorResult;
  using mojom::blink::CreateTranslatorError;

  EXPECT_EQ(AISessionCreateRecorder::ToSessionCreateResult(
                CreateTranslatorError::kInvalidBinary),
            AISessionCreateResult::kUnableToCreateSession);
  EXPECT_EQ(AISessionCreateRecorder::ToSessionCreateResult(
                CreateTranslatorError::kLanguagePackDownloadFailed),
            AISessionCreateResult::kDownloadFailed);
  EXPECT_EQ(AISessionCreateRecorder::ToSessionCreateResult(
                CreateTranslatorError::kUnsupportedDevice),
            AISessionCreateResult::kUnavailableGpuBlockedOrModelNotEligible);
  EXPECT_EQ(AISessionCreateRecorder::ToSessionCreateResult(
                CreateTranslatorError::kNotEnoughDiskSpace),
            AISessionCreateResult::kUnavailableInsufficientDiskSpace);
  EXPECT_EQ(AISessionCreateRecorder::ToSessionCreateResult(
                CreateTranslatorError::kServiceCrashed),
            AISessionCreateResult::kUnavailableServiceCrashedOrNotRunning);
  EXPECT_EQ(AISessionCreateRecorder::ToSessionCreateResult(
                CreateTranslatorError::kDisallowedByPolicy),
            AISessionCreateResult::kUnavailableEnterprisePolicyDisabled);
  EXPECT_EQ(AISessionCreateRecorder::ToSessionCreateResult(
                CreateTranslatorError::kDataSaverEnabled),
            AISessionCreateResult::kDownloadBlocked);
  EXPECT_EQ(AISessionCreateRecorder::ToSessionCreateResult(
                CreateTranslatorError::kMeteredConnectionBlocked),
            AISessionCreateResult::kDownloadBlocked);
  EXPECT_EQ(AISessionCreateRecorder::ToSessionCreateResult(
                CreateTranslatorError::kInvalidStoragePartition),
            AISessionCreateResult::kUnknown);
  EXPECT_EQ(AISessionCreateRecorder::ToSessionCreateResult(
                CreateTranslatorError::kNotSupportedLanguage),
            AISessionCreateResult::kUnavailableUnsupportedLanguage);

  base::HistogramTester histograms;
  AISessionCreateRecorder recorder(AIMetrics::AISessionType::kTranslator);
  EXPECT_EQ(recorder.ObserveTranslatorAvailability(
                CanCreateTranslatorResult::kNoNotSupportedLanguage),
            AISessionCreateResult::kUnavailableUnsupportedLanguage);
  EXPECT_EQ(recorder.ObserveTranslatorAvailability(
                CanCreateTranslatorResult::kNoServiceCrashed),
            AISessionCreateResult::kUnavailableServiceCrashedOrNotRunning);
  EXPECT_EQ(recorder.ObserveTranslatorAvailability(
                CanCreateTranslatorResult::kNoDisallowedByPolicy),
            AISessionCreateResult::kUnavailableEnterprisePolicyDisabled);
  EXPECT_EQ(recorder.ObserveTranslatorAvailability(
                CanCreateTranslatorResult::kNoDataSaverEnabled),
            AISessionCreateResult::kDownloadBlocked);
  EXPECT_EQ(recorder.ObserveTranslatorAvailability(
                CanCreateTranslatorResult::kNoMeteredConnectionBlocked),
            AISessionCreateResult::kDownloadBlocked);
  EXPECT_EQ(recorder.ObserveTranslatorAvailability(
                CanCreateTranslatorResult::kNoUnsupportedDevice),
            AISessionCreateResult::kUnavailableGpuBlockedOrModelNotEligible);
  EXPECT_EQ(recorder.ObserveTranslatorAvailability(
                CanCreateTranslatorResult::kNoInvalidStoragePartition),
            AISessionCreateResult::kUnknown);
  recorder.RecordFailure(
      AISessionCreateResult::kUnavailableUnsupportedLanguage);
}

}  // namespace
}  // namespace blink
