// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/ai/exception_helpers.h"

#include <optional>

#include "base/functional/callback_helpers.h"
#include "base/notreached.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/ai/ai_common.mojom-blink.h"
#include "third_party/blink/public/mojom/ai/ai_manager.mojom-blink-test-utils.h"
#include "third_party/blink/public/mojom/ai/ai_manager.mojom-blink.h"
#include "third_party/blink/public/mojom/ai/model_streaming_responder.mojom-blink.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/renderer/bindings/core/v8/idl_types.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_tester.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_exception.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_create_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_proofreader_create_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_semantic_embedder_create_options.h"
#include "third_party/blink/renderer/core/dom/dom_exception.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/inspector/console_message.h"
#include "third_party/blink/renderer/core/inspector/console_message_storage.h"
#include "third_party/blink/renderer/core/inspector/inspector_issue_storage.h"
#include "third_party/blink/renderer/core/inspector/protocol/audits.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/modules/ai/language_model.h"
#include "third_party/blink/renderer/modules/ai/proofreader.h"
#include "third_party/blink/renderer/modules/ai/semantic_embedder.h"
#include "third_party/blink/renderer/platform/bindings/exception_code.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"

namespace blink {
namespace {

class MockUnavailableAIManager final
    : public mojom::blink::AIManagerInterceptorForTesting {
 public:
  explicit MockUnavailableAIManager(
      mojom::blink::ModelAvailabilityCheckResult result)
      : result_(result) {}
  ~MockUnavailableAIManager() override = default;

  // All AIManager methods called by these tests are overridden below, so
  // nothing is forwarded.
  mojom::blink::AIManager* GetForwardingInterface() override { NOTREACHED(); }

  void Bind(mojo::ScopedMessagePipeHandle handle) {
    receiver_.reset();
    receiver_.Bind(
        mojo::PendingReceiver<mojom::blink::AIManager>(std::move(handle)));
  }

  void CanCreateLanguageModel(
      mojom::blink::AILanguageModelCreateOptionsPtr options,
      CanCreateLanguageModelCallback callback) override {
    std::move(callback).Run(result_);
  }

  void CanCreateProofreader(mojom::blink::AIProofreaderCreateOptionsPtr options,
                            CanCreateProofreaderCallback callback) override {
    std::move(callback).Run(result_);
  }

  void CanCreateSemanticEmbedder(
      mojom::blink::AISemanticEmbedderCreateOptionsPtr options,
      CanCreateSemanticEmbedderCallback callback) override {
    std::move(callback).Run(result_);
  }

 private:
  mojom::blink::ModelAvailabilityCheckResult result_;
  mojo::Receiver<mojom::blink::AIManager> receiver_{this};
};

Vector<String> GetConsoleWarnings(V8TestingScope& scope) {
  Vector<String> warnings;
  const auto& storage = scope.GetPage().GetConsoleMessageStorage();
  for (wtf_size_t i = 0; i < storage.size(); ++i) {
    if (storage.at(i)->GetLevel() ==
        mojom::blink::ConsoleMessageLevel::kWarning) {
      warnings.push_back(storage.at(i)->Message());
    }
  }
  return warnings;
}

void ExpectGenericModelNotAvailableRejection(
    V8TestingScope& scope,
    ScriptPromiseTester& tester,
    std::optional<mojom::blink::ModelAvailabilityCheckResult> expected_warning =
        std::nullopt) {
  ASSERT_TRUE(tester.IsRejected());
  auto* dom_exception =
      V8DOMException::ToWrappable(scope.GetIsolate(), tester.Value().V8Value());
  ASSERT_TRUE(dom_exception);
  EXPECT_EQ(dom_exception->name(), "NotSupportedError");
  EXPECT_EQ(dom_exception->message(), kExceptionMessageModelNotAvailable);

  Vector<String> warnings = GetConsoleWarnings(scope);
  if (!expected_warning) {
    EXPECT_TRUE(warnings.empty());
    return;
  }
  ASSERT_EQ(warnings.size(), 1u);
  EXPECT_EQ(warnings[0], ConvertModelAvailabilityCheckResultToDebugString(
                             *expected_warning));
}

[[nodiscard]] base::ScopedClosureRunner BindMockAIManager(
    V8TestingScope& scope,
    MockUnavailableAIManager& mock_ai_manager) {
  const BrowserInterfaceBrokerProxy& broker =
      scope.GetExecutionContext()->GetBrowserInterfaceBroker();
  broker.SetBinderForTesting(mojom::blink::AIManager::Name_,
                             BindRepeating(&MockUnavailableAIManager::Bind,
                                           Unretained(&mock_ai_manager)));
  return base::ScopedClosureRunner(BindOnce(
      [](const BrowserInterfaceBrokerProxy* broker) {
        broker->SetBinderForTesting(mojom::blink::AIManager::Name_, {});
      },
      Unretained(&broker)));
}

TEST(ConvertModelStreamingResponseErrorToDOMException,
     InputTooLargeIncludesTokenCounts) {
  test::TaskEnvironment task_environment;
  DOMException* exception = ConvertModelStreamingResponseErrorToDOMException(
      mojom::blink::ModelStreamingResponseStatus::kErrorInputTooLarge,
      mojom::blink::QuotaErrorInfo::New(/*requested=*/5000u,
                                        /*quota=*/4096u));
  ASSERT_TRUE(exception);
  EXPECT_EQ(DOMException::GetErrorName(DOMExceptionCode::kQuotaExceededError),
            exception->name());
  EXPECT_EQ(
      "The input (5000 tokens) exceeds the model's context window quota (4096 "
      "tokens).",
      exception->message());
}

TEST(ConvertModelStreamingResponseErrorToDOMException,
     AwaitingToolResponsesMapsToInvalidStateError) {
  test::TaskEnvironment task_environment;
  DOMException* exception = ConvertModelStreamingResponseErrorToDOMException(
      mojom::blink::ModelStreamingResponseStatus::kErrorAwaitingToolResponses,
      /*quota_error_info=*/nullptr);
  ASSERT_TRUE(exception);
  EXPECT_EQ(DOMException::GetErrorName(DOMExceptionCode::kInvalidStateError),
            exception->name());
  EXPECT_EQ("The session is awaiting tool responses for pending tool calls.",
            exception->message());
}

TEST(ConvertModelStreamingResponseErrorToDOMException,
     InvalidToolResponseMapsToInvalidStateError) {
  test::TaskEnvironment task_environment;
  DOMException* exception = ConvertModelStreamingResponseErrorToDOMException(
      mojom::blink::ModelStreamingResponseStatus::kErrorInvalidToolResponse,
      /*quota_error_info=*/nullptr);
  ASSERT_TRUE(exception);
  EXPECT_EQ(DOMException::GetErrorName(DOMExceptionCode::kInvalidStateError),
            exception->name());
  EXPECT_EQ("The tool response does not match a pending tool call.",
            exception->message());
}

TEST(ExceptionHelpersTest, RejectPromiseWithModelNotAvailableReportsIssue) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;

  const auto kResult = mojom::blink::ModelAvailabilityCheckResult::
      kUnavailableInsufficientDiskSpaceForCaches;
  auto* resolver = MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(
      scope.GetScriptState());
  ScriptPromiseTester tester(scope.GetScriptState(), resolver->Promise());

  RejectPromiseWithModelNotAvailable(
      resolver, AIMetrics::AISessionType::kLanguageModel, kResult);
  tester.WaitUntilSettled();

  ExpectGenericModelNotAvailableRejection(scope, tester);

  // The Chrome-specific reason goes to DevTools as a BuiltInAIIssue.
  const auto& issues = scope.GetPage().GetInspectorIssueStorage();
  ASSERT_EQ(issues.size(), 1u);
  auto* details = issues.at(0)->getDetails()->getBuiltInAIIssueDetails(nullptr);
  ASSERT_TRUE(details);
  EXPECT_EQ(details->getApi(),
            protocol::Audits::BuiltInAIApiEnum::LanguageModel);
  EXPECT_EQ(details->getReason(),
            protocol::Audits::BuiltInAIIssueReasonEnum::InsufficientDiskSpace);
}

TEST(ExceptionHelpersTest, ReportModelUnavailableMapsReasons) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  auto& issues = scope.GetPage().GetInspectorIssueStorage();
  using mojom::blink::ModelAvailabilityCheckResult;
  namespace Reason = protocol::Audits::BuiltInAIIssueReasonEnum;

  const struct {
    ModelAvailabilityCheckResult result;
    const char* expected_reason;
  } kCases[] = {
      {ModelAvailabilityCheckResult::kUnavailableEnterprisePolicyDisabled,
       Reason::DisallowedByPolicy},
      {ModelAvailabilityCheckResult::kUnavailableUserSettingDisabled,
       Reason::DisabledByUserSetting},
      {ModelAvailabilityCheckResult::kUnavailableGpuBlocked,
       Reason::UnsupportedDevice},
      {ModelAvailabilityCheckResult::kUnavailableMeteredNetwork,
       Reason::MeteredConnectionBlocked},
      {ModelAvailabilityCheckResult::kUnavailableSafetyModelNotAvailable,
       Reason::ModelNotAvailable},
      {ModelAvailabilityCheckResult::kUnavailableTooManyRecentCrashes,
       Reason::InitializationFailed},
  };
  for (const auto& test_case : kCases) {
    issues.Clear();
    ReportModelUnavailable(scope.GetExecutionContext(),
                           AIMetrics::AISessionType::kSummarizer,
                           test_case.result);
    ASSERT_EQ(issues.size(), 1u);
    auto* details =
        issues.at(0)->getDetails()->getBuiltInAIIssueDetails(nullptr);
    ASSERT_TRUE(details);
    EXPECT_EQ(details->getApi(),
              protocol::Audits::BuiltInAIApiEnum::Summarizer);
    EXPECT_EQ(details->getReason(), test_case.expected_reason);
  }

  // No issue for results without an actionable reason.
  issues.Clear();
  ReportModelUnavailable(
      scope.GetExecutionContext(), AIMetrics::AISessionType::kLanguageModel,
      ModelAvailabilityCheckResult::kUnavailableFeatureNotEnabled);
  EXPECT_EQ(issues.size(), 0u);

  // No issue for Translator (reports its own) or APIs without a BuiltInAIApi.
  for (auto session_type : {AIMetrics::AISessionType::kTranslator,
                            AIMetrics::AISessionType::kSemanticEmbedder,
                            AIMetrics::AISessionType::kDecisionModel}) {
    ReportModelUnavailable(
        scope.GetExecutionContext(), session_type,
        ModelAvailabilityCheckResult::kUnavailableEnterprisePolicyDisabled);
  }
  EXPECT_EQ(issues.size(), 0u);
}

TEST(ExceptionHelpersTest,
     WritingAssistanceCreateRejectsWithGenericModelNotAvailable) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  const auto kResult = mojom::blink::ModelAvailabilityCheckResult::
      kUnavailableInsufficientDiskSpaceForCaches;
  MockUnavailableAIManager mock_ai_manager(kResult);
  base::ScopedClosureRunner unbind = BindMockAIManager(scope, mock_ai_manager);

  DummyExceptionStateForTesting exception_state;
  auto promise =
      Proofreader::create(scope.GetScriptState(),
                          ProofreaderCreateOptions::Create(), exception_state);
  ASSERT_FALSE(exception_state.HadException());

  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();

  ExpectGenericModelNotAvailableRejection(scope, tester);
}

TEST(ExceptionHelpersTest,
     LanguageModelCreateRejectsWithGenericModelNotAvailable) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  const auto kResult =
      mojom::blink::ModelAvailabilityCheckResult::kUnavailableGpuBlocked;
  MockUnavailableAIManager mock_ai_manager(kResult);
  base::ScopedClosureRunner unbind = BindMockAIManager(scope, mock_ai_manager);

  DummyExceptionStateForTesting exception_state;
  auto promise = LanguageModel::create(scope.GetScriptState(),
                                       LanguageModelCreateOptions::Create(),
                                       exception_state);
  ASSERT_FALSE(exception_state.HadException());

  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();

  ExpectGenericModelNotAvailableRejection(scope, tester);
}

TEST(ExceptionHelpersTest,
     SemanticEmbedderCreateRejectsWithGenericModelNotAvailable) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  const auto kResult = mojom::blink::ModelAvailabilityCheckResult::
      kUnavailableUnsupportedEmbeddingSpace;
  MockUnavailableAIManager mock_ai_manager(kResult);
  base::ScopedClosureRunner unbind = BindMockAIManager(scope, mock_ai_manager);

  DummyExceptionStateForTesting exception_state;
  auto* options = SemanticEmbedderCreateOptions::Create();
  options->setEmbeddingSpace("embeddinggemma-300m");
  auto promise = SemanticEmbedder::create(scope.GetScriptState(), options,
                                          exception_state);
  ASSERT_FALSE(exception_state.HadException());

  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();

  // SemanticEmbedder does not report a BuiltInAIIssue, so it keeps the warning.
  ExpectGenericModelNotAvailableRejection(scope, tester, kResult);
}

}  // namespace
}  // namespace blink
