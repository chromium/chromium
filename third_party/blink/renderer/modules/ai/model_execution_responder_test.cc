// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/ai/model_execution_responder.h"

#include <optional>
#include <tuple>

#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/test/metrics/histogram_tester.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/ai/ai_common.mojom-blink.h"
#include "third_party/blink/public/mojom/ai/model_streaming_responder.mojom-blink.h"
#include "third_party/blink/public/platform/scheduler/test/renderer_scheduler_test_support.h"
#include "third_party/blink/renderer/bindings/core/v8/idl_types.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_tester.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_exception.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_readable_stream_read_result.h"
#include "third_party/blink/renderer/core/dom/abort_controller.h"
#include "third_party/blink/renderer/core/dom/dom_exception.h"
#include "third_party/blink/renderer/core/fetch/readable_stream_bytes_consumer.h"
#include "third_party/blink/renderer/core/loader/empty_clients.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/modules/ai/ai_metrics.h"
#include "third_party/blink/renderer/modules/ai/ai_utils.h"
#include "third_party/blink/renderer/modules/ai/exception_helpers.h"
#include "third_party/blink/renderer/platform/bindings/v8_binding.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"

namespace blink {
namespace {

std::tuple<String, bool> ReadString(ReadableStreamDefaultReader* reader,
                                    V8TestingScope& scope) {
  String result;
  bool done = false;
  auto read_promise = reader->read(scope.GetScriptState(), ASSERT_NO_EXCEPTION);
  ScriptPromiseTester tester(scope.GetScriptState(), read_promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsFulfilled());
  v8::Local<v8::Value> v8value;
  EXPECT_TRUE(V8UnpackIterationResult(scope.GetScriptState(),
                                      tester.Value().V8Value().As<v8::Object>(),
                                      &v8value, &done));
  if (v8value->IsString()) {
    result = ToCoreString(scope.GetIsolate(), v8value.As<v8::String>());
  }
  return std::make_tuple(result, done);
}

class CpuTimingLocalFrameClient final : public EmptyLocalFrameClient {
 public:
  void DidChangeCpuTiming(base::TimeDelta time,
                          base::TimeDelta ad_time) override {
    total_cpu_time_ += time;
    total_ad_cpu_time_ += ad_time;
  }

  base::TimeDelta total_cpu_time() const { return total_cpu_time_; }
  base::TimeDelta total_ad_cpu_time() const { return total_ad_cpu_time_; }

 private:
  base::TimeDelta total_cpu_time_;
  base::TimeDelta total_ad_cpu_time_;
};

mojo::PendingRemote<mojom::blink::ModelStreamingResponder>
CreateStringResponderForCpuTimingTest(
    ScriptState* script_state,
    AbortSignal* signal,
    ScriptPromiseResolver<IDLString>* resolver,
    bool is_ad_script_in_stack) {
  return CreateModelExecutionResponder(
      script_state, signal,
      blink::scheduler::GetSequencedTaskRunnerForTesting(),
      AIMetrics::AISessionType::kLanguageModel,
      base::BindOnce(&ResolvePromiseOnCompletion<IDLString>,
                     WrapPersistent(resolver)),
      /*tool_call_callback=*/base::NullCallback(),
      /*overflow_callback=*/base::DoNothing(),
      base::BindOnce(&RejectPromiseOnError<IDLString>,
                     WrapPersistent(resolver)),
      base::BindOnce(&RejectPromiseOnAbort<IDLString>, WrapPersistent(resolver),
                     WrapPersistent(signal), WrapPersistent(script_state)),
      is_ad_script_in_stack);
}

}  // namespace

TEST(CreateModelExecutionResponder, Simple) {
  base::HistogramTester histogram_tester;
  uint64_t kTestTokenNumber = 1u;
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  auto* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<IDLString>>(script_state);
  auto promise = resolver->Promise();
  base::RunLoop disconnect_runloop;
  base::RunLoop complete_runloop;
  base::RunLoop overflow_runloop;
  auto pending_remote = CreateModelExecutionResponder(
      script_state, /*signal=*/nullptr,
      blink::scheduler::GetSequencedTaskRunnerForTesting(),
      AIMetrics::AISessionType::kLanguageModel,
      /*complete_callback=*/
      blink::BindOnce(
          [](uint64_t expected_tokens, base::RunLoop* runloop,
             ScriptPromiseResolver<IDLString>* resolver, const String& response,
             mojom::blink::ModelExecutionContextInfoPtr context_info) {
            EXPECT_TRUE(context_info);
            EXPECT_EQ(context_info->current_tokens, expected_tokens);
            ResolvePromiseOnCompletion(resolver, response,
                                       std::move(context_info));
            runloop->Quit();
          },
          kTestTokenNumber, blink::Unretained(&complete_runloop),
          WrapPersistent(resolver)),
      /*tool_call_callback=*/base::NullCallback(),
      /*overflow_callback=*/overflow_runloop.QuitClosure(),
      base::BindOnce(&RejectPromiseOnError<IDLString>,
                     WrapPersistent(resolver)),
      base::BindOnce(&RejectPromiseOnAbort<IDLString>, WrapPersistent(resolver),
                     nullptr, WrapPersistent(script_state)),
      /*is_ad_script_in_stack=*/false);

  mojo::Remote<blink::mojom::blink::ModelStreamingResponder> responder(
      std::move(pending_remote));
  responder.set_disconnect_handler(disconnect_runloop.QuitClosure());
  responder->OnStreaming("a");
  responder->OnStreaming("b");
  responder->OnContextOverflow();
  responder->OnCompletion(mojom::blink::ModelExecutionContextInfo::New(
      kTestTokenNumber, /*response_tokens=*/0));
  // Check that the promise will be resolved with the "result" string.
  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsFulfilled());
  EXPECT_TRUE(tester.Value().V8Value()->IsString());
  EXPECT_EQ("ab", ToCoreString(scope.GetIsolate(),
                               tester.Value().V8Value().As<v8::String>()));

  // Check that the complete and overflow callback is run.
  complete_runloop.Run();
  overflow_runloop.Run();
  // Check that the Mojo handle will be disconnected.
  disconnect_runloop.Run();

  histogram_tester.ExpectTotalCount(
      AIMetrics::GetAISessionResponseCompleteTimeMetricName(
          AIMetrics::AISessionType::kLanguageModel),
      1);
  histogram_tester.ExpectTotalCount(
      AIMetrics::GetAISessionFirstResponseTimeMetricName(
          AIMetrics::AISessionType::kLanguageModel),
      1);
  histogram_tester.ExpectUniqueSample(
      AIMetrics::GetAISessionContextTokensMetricName(
          AIMetrics::AISessionType::kLanguageModel),
      static_cast<int>(kTestTokenNumber), 1);
  histogram_tester.ExpectUniqueSample(
      AIMetrics::GetAISessionCrashedMetricName(
          AIMetrics::AISessionType::kLanguageModel),
      false, 1);
  histogram_tester.ExpectUniqueSample(
      AIMetrics::GetAISessionResponseSizeMetricName(
          AIMetrics::AISessionType::kLanguageModel),
      2, 1);
}

TEST(CreateModelExecutionResponder, NonStreaming) {
  uint64_t kTestTokenNumber = 1u;
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  auto* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<IDLString>>(script_state);
  auto promise = resolver->Promise();
  base::RunLoop disconnect_runloop;
  base::RunLoop complete_runloop;

  base::HistogramTester histogram_tester;

  auto pending_remote = CreateModelExecutionResponder(
      script_state, /*signal=*/nullptr,
      blink::scheduler::GetSequencedTaskRunnerForTesting(),
      AIMetrics::AISessionType::kLanguageModel,
      blink::BindOnce(
          [](base::RunLoop* runloop, ScriptPromiseResolver<IDLString>* resolver,
             const String& response,
             mojom::blink::ModelExecutionContextInfoPtr context_info) {
            ResolvePromiseOnCompletion(resolver, response,
                                       std::move(context_info));
            runloop->Quit();
          },
          blink::Unretained(&complete_runloop), WrapPersistent(resolver)),
      /*tool_call_callback=*/base::NullCallback(),
      /*overflow_callback=*/base::DoNothing(),
      base::BindOnce(&RejectPromiseOnError<IDLString>,
                     WrapPersistent(resolver)),
      base::BindOnce(&RejectPromiseOnAbort<IDLString>, WrapPersistent(resolver),
                     nullptr, WrapPersistent(script_state)),
      /*is_ad_script_in_stack=*/false);

  mojo::Remote<blink::mojom::blink::ModelStreamingResponder> responder(
      std::move(pending_remote));
  responder.set_disconnect_handler(disconnect_runloop.QuitClosure());
  responder->OnCompletion(mojom::blink::ModelExecutionContextInfo::New(
      kTestTokenNumber, /*response_tokens=*/0));

  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsFulfilled());

  complete_runloop.Run();
  disconnect_runloop.Run();

  histogram_tester.ExpectTotalCount(
      AIMetrics::GetAISessionResponseCompleteTimeMetricName(
          AIMetrics::AISessionType::kLanguageModel),
      1);
  histogram_tester.ExpectTotalCount(
      AIMetrics::GetAISessionFirstResponseTimeMetricName(
          AIMetrics::AISessionType::kLanguageModel),
      1);
  histogram_tester.ExpectUniqueSample(
      AIMetrics::GetAISessionContextTokensMetricName(
          AIMetrics::AISessionType::kLanguageModel),
      static_cast<int>(kTestTokenNumber), 1);
  histogram_tester.ExpectUniqueSample(
      AIMetrics::GetAISessionCrashedMetricName(
          AIMetrics::AISessionType::kLanguageModel),
      false, 1);
}

TEST(CreateModelExecutionResponder, ErrorPermissionDenied) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  auto* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<IDLString>>(script_state);
  auto promise = resolver->Promise();
  auto pending_remote = CreateModelExecutionResponder(
      script_state, /*signal=*/nullptr,
      blink::scheduler::GetSequencedTaskRunnerForTesting(),
      AIMetrics::AISessionType::kLanguageModel,
      base::BindOnce(&ResolvePromiseOnCompletion<IDLString>,
                     WrapPersistent(resolver)),
      /*tool_call_callback=*/base::NullCallback(),
      /*overflow_callback=*/base::DoNothing(),
      base::BindOnce(&RejectPromiseOnError<IDLString>,
                     WrapPersistent(resolver)),
      base::BindOnce(&RejectPromiseOnAbort<IDLString>, WrapPersistent(resolver),
                     nullptr, WrapPersistent(script_state)),
      /*is_ad_script_in_stack=*/false);

  mojo::Remote<blink::mojom::blink::ModelStreamingResponder> responder(
      std::move(pending_remote));
  base::RunLoop runloop;
  responder.set_disconnect_handler(runloop.QuitClosure());
  responder->OnError(
      blink::mojom::ModelStreamingResponseStatus::kErrorPermissionDenied,
      blink::mojom::blink::QuotaErrorInfo::New(0u, 0u));

  // Check that the promise will be rejected with an ErrorInvalidRequest.
  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsRejected());
  auto* dom_exception = V8DOMException::ToWrappable(script_state->GetIsolate(),
                                                    tester.Value().V8Value());
  ASSERT_TRUE(dom_exception);
  EXPECT_EQ(DOMException(DOMExceptionCode::kNotAllowedError).name(),
            dom_exception->name());
  EXPECT_EQ(
      "A user permission error occurred, such as not signed-in or not allowed "
      "to execute model.",
      dom_exception->message());

  // Check that the Mojo handle will be disconnected.
  runloop.Run();
}

TEST(CreateModelExecutionResponder, AbortWithoutResponse) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  auto* controller = AbortController::Create(scope.GetScriptState());
  auto* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<IDLString>>(script_state);
  auto promise = resolver->Promise();
  auto pending_remote = CreateModelExecutionResponder(
      script_state, controller->signal(),
      blink::scheduler::GetSequencedTaskRunnerForTesting(),
      AIMetrics::AISessionType::kLanguageModel,
      base::BindOnce(&ResolvePromiseOnCompletion<IDLString>,
                     WrapPersistent(resolver)),
      /*tool_call_callback=*/base::NullCallback(),
      /*overflow_callback=*/base::DoNothing(),
      base::BindOnce(&RejectPromiseOnError<IDLString>,
                     WrapPersistent(resolver)),
      base::BindOnce(&RejectPromiseOnAbort<IDLString>, WrapPersistent(resolver),
                     WrapPersistent(controller->signal()),
                     WrapPersistent(script_state)),
      /*is_ad_script_in_stack=*/false);

  controller->abort(scope.GetScriptState());

  mojo::Remote<blink::mojom::blink::ModelStreamingResponder> responder(
      std::move(pending_remote));
  base::RunLoop runloop;
  responder.set_disconnect_handler(runloop.QuitClosure());

  // Check that the promise will be rejected with an AbortError.
  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsRejected());
  auto* dom_exception = V8DOMException::ToWrappable(script_state->GetIsolate(),
                                                    tester.Value().V8Value());
  ASSERT_TRUE(dom_exception);
  EXPECT_EQ(DOMException(DOMExceptionCode::kAbortError).name(),
            dom_exception->name());

  // Check that the Mojo handle will be disconnected.
  runloop.Run();
}

TEST(CreateModelExecutionResponder, AbortAfterResponse) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  auto* controller = AbortController::Create(scope.GetScriptState());
  auto* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<IDLString>>(script_state);
  auto promise = resolver->Promise();
  auto pending_remote = CreateModelExecutionResponder(
      script_state, controller->signal(),
      blink::scheduler::GetSequencedTaskRunnerForTesting(),
      AIMetrics::AISessionType::kLanguageModel,
      base::BindOnce(&ResolvePromiseOnCompletion<IDLString>,
                     WrapPersistent(resolver)),
      /*tool_call_callback=*/base::NullCallback(),
      /*overflow_callback=*/base::DoNothing(),
      base::BindOnce(&RejectPromiseOnError<IDLString>,
                     WrapPersistent(resolver)),
      base::BindOnce(&RejectPromiseOnAbort<IDLString>, WrapPersistent(resolver),
                     WrapPersistent(controller->signal()),
                     WrapPersistent(script_state)),
      /*is_ad_script_in_stack=*/false);

  mojo::Remote<blink::mojom::blink::ModelStreamingResponder> responder(
      std::move(pending_remote));
  base::RunLoop runloop;
  responder.set_disconnect_handler(runloop.QuitClosure());
  responder->OnStreaming("result");
  responder->OnCompletion(mojom::blink::ModelExecutionContextInfo::New(
      /*current_tokens=*/1u, /*response_tokens=*/0u));

  controller->abort(scope.GetScriptState());

  // Check that the promise will be rejected with an AbortError.
  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsRejected());
  auto* dom_exception = V8DOMException::ToWrappable(script_state->GetIsolate(),
                                                    tester.Value().V8Value());
  ASSERT_TRUE(dom_exception);
  EXPECT_EQ(DOMException(DOMExceptionCode::kAbortError).name(),
            dom_exception->name());

  // Check that the Mojo handle will be disconnected.
  runloop.Run();
}

TEST(CreateModelExecutionResponder, RejectOnMojoDisconnection) {
  base::HistogramTester histogram_tester;
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  auto* controller = AbortController::Create(scope.GetScriptState());
  auto* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<IDLString>>(script_state);
  auto promise = resolver->Promise();
  auto pending_remote = CreateModelExecutionResponder(
      script_state, controller->signal(),
      blink::scheduler::GetSequencedTaskRunnerForTesting(),
      AIMetrics::AISessionType::kLanguageModel,
      base::BindOnce(&ResolvePromiseOnCompletion<IDLString>,
                     WrapPersistent(resolver)),
      /*tool_call_callback=*/base::NullCallback(),
      /*overflow_callback=*/base::DoNothing(),
      base::BindOnce(&RejectPromiseOnError<IDLString>,
                     WrapPersistent(resolver)),
      base::BindOnce(&RejectPromiseOnAbort<IDLString>, WrapPersistent(resolver),
                     WrapPersistent(controller->signal()),
                     WrapPersistent(script_state)),
      /*is_ad_script_in_stack=*/false);

  pending_remote.reset();

  // Check that the promise will be rejected with an InvalidStateError.
  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsRejected());
  auto* dom_exception = V8DOMException::ToWrappable(script_state->GetIsolate(),
                                                    tester.Value().V8Value());
  ASSERT_TRUE(dom_exception);
  EXPECT_EQ(DOMException(DOMExceptionCode::kInvalidStateError).name(),
            dom_exception->name());

  histogram_tester.ExpectUniqueSample(
      AIMetrics::GetAISessionCrashedMetricName(
          AIMetrics::AISessionType::kLanguageModel),
      true, 1);
}

TEST(CreateModelExecutionStreamingResponder, Simple) {
  base::HistogramTester histogram_tester;
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  auto [stream, pending_remote] = CreateModelExecutionStreamingResponder(
      script_state, /*signal=*/nullptr,
      blink::scheduler::GetSequencedTaskRunnerForTesting(),
      AIMetrics::AISessionType::kLanguageModel,
      /*complete_callback=*/base::DoNothing(),
      /*overflow_callback=*/base::DoNothing(),
      /*is_ad_script_in_stack=*/false);

  mojo::Remote<blink::mojom::blink::ModelStreamingResponder> responder(
      std::move(pending_remote));
  base::RunLoop runloop;
  responder.set_disconnect_handler(runloop.QuitClosure());
  responder->OnStreaming("result");
  responder->OnCompletion(mojom::blink::ModelExecutionContextInfo::New(
      /*current_tokens=*/1u, /*response_tokens=*/0u));

  // Check that we can read the stream.
  auto* reader =
      stream->GetDefaultReaderForTesting(script_state, ASSERT_NO_EXCEPTION);
  String result;
  bool done;
  std::tie(result, done) = ReadString(reader, scope);
  EXPECT_EQ("result", result);
  EXPECT_FALSE(done);
  std::tie(result, done) = ReadString(reader, scope);
  EXPECT_TRUE(result.IsNull());
  EXPECT_TRUE(done);

  // Check that the Mojo handle will be disconnected.
  runloop.Run();

  histogram_tester.ExpectTotalCount(
      AIMetrics::GetAISessionResponseCompleteTimeMetricName(
          AIMetrics::AISessionType::kLanguageModel),
      1);
  histogram_tester.ExpectTotalCount(
      AIMetrics::GetAISessionFirstResponseTimeMetricName(
          AIMetrics::AISessionType::kLanguageModel),
      1);
  histogram_tester.ExpectUniqueSample(
      AIMetrics::GetAISessionContextTokensMetricName(
          AIMetrics::AISessionType::kLanguageModel),
      1, 1);
  histogram_tester.ExpectUniqueSample(
      AIMetrics::GetAISessionCrashedMetricName(
          AIMetrics::AISessionType::kLanguageModel),
      false, 1);
  histogram_tester.ExpectUniqueSample(
      AIMetrics::GetAISessionResponseSizeMetricName(
          AIMetrics::AISessionType::kLanguageModel),
      6, 1);
}

TEST(CreateModelExecutionStreamingResponder, ErrorPermissionDenied) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  auto [stream, pending_remote] = CreateModelExecutionStreamingResponder(
      script_state, /*signal=*/nullptr,
      blink::scheduler::GetSequencedTaskRunnerForTesting(),
      AIMetrics::AISessionType::kLanguageModel,
      /*complete_callback=*/base::DoNothing(),
      /*overflow_callback=*/base::DoNothing(),
      /*is_ad_script_in_stack=*/false);

  mojo::Remote<blink::mojom::blink::ModelStreamingResponder> responder(
      std::move(pending_remote));
  base::RunLoop runloop;
  responder.set_disconnect_handler(runloop.QuitClosure());
  responder->OnError(
      blink::mojom::ModelStreamingResponseStatus::kErrorPermissionDenied,
      blink::mojom::blink::QuotaErrorInfo::New(0u, 0u));

  // Check that the NotAllowedError is passed to the stream.
  auto* reader =
      stream->GetDefaultReaderForTesting(script_state, ASSERT_NO_EXCEPTION);
  auto read_promise = reader->read(scope.GetScriptState(), ASSERT_NO_EXCEPTION);
  ScriptPromiseTester tester(scope.GetScriptState(), read_promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsRejected());
  auto* dom_exception = V8DOMException::ToWrappable(script_state->GetIsolate(),
                                                    tester.Value().V8Value());
  ASSERT_TRUE(dom_exception);
  EXPECT_EQ(DOMException(DOMExceptionCode::kNotAllowedError).name(),
            dom_exception->name());

  // Check that the Mojo handle will be disconnected.
  runloop.Run();
}

TEST(CreateModelExecutionStreamingResponder, AbortWithoutResponse) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  auto* controller = AbortController::Create(scope.GetScriptState());
  auto [stream, pending_remote] = CreateModelExecutionStreamingResponder(
      script_state, controller->signal(),
      blink::scheduler::GetSequencedTaskRunnerForTesting(),
      AIMetrics::AISessionType::kLanguageModel,
      /*complete_callback=*/base::DoNothing(),
      /*overflow_callback=*/base::DoNothing(),
      /*is_ad_script_in_stack=*/false);

  controller->abort(scope.GetScriptState());

  mojo::Remote<blink::mojom::blink::ModelStreamingResponder> responder(
      std::move(pending_remote));
  base::RunLoop runloop;
  responder.set_disconnect_handler(runloop.QuitClosure());

  // Check that the AbortError is passed to the stream.
  auto* reader =
      stream->GetDefaultReaderForTesting(script_state, ASSERT_NO_EXCEPTION);
  auto read_promise = reader->read(scope.GetScriptState(), ASSERT_NO_EXCEPTION);
  ScriptPromiseTester tester(scope.GetScriptState(), read_promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsRejected());
  auto* dom_exception = V8DOMException::ToWrappable(script_state->GetIsolate(),
                                                    tester.Value().V8Value());
  ASSERT_TRUE(dom_exception);
  EXPECT_EQ(DOMException(DOMExceptionCode::kAbortError).name(),
            dom_exception->name());

  // Check that the Mojo handle will be disconnected.
  runloop.Run();
}

TEST(CreateModelExecutionStreamingResponder, AbortAfterResponse) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  auto* controller = AbortController::Create(scope.GetScriptState());
  auto [stream, pending_remote] = CreateModelExecutionStreamingResponder(
      script_state, controller->signal(),
      blink::scheduler::GetSequencedTaskRunnerForTesting(),
      AIMetrics::AISessionType::kLanguageModel,
      /*complete_callback=*/base::DoNothing(),
      /*overflow_callback=*/base::DoNothing(),
      /*is_ad_script_in_stack=*/false);

  controller->abort(scope.GetScriptState());

  mojo::Remote<blink::mojom::blink::ModelStreamingResponder> responder(
      std::move(pending_remote));
  base::RunLoop runloop;
  responder.set_disconnect_handler(runloop.QuitClosure());
  responder->OnStreaming("result");
  responder->OnCompletion(mojom::blink::ModelExecutionContextInfo::New(1u, 0u));

  // Check that the AbortError is passed to the stream.
  auto* reader =
      stream->GetDefaultReaderForTesting(script_state, ASSERT_NO_EXCEPTION);
  auto read_promise = reader->read(scope.GetScriptState(), ASSERT_NO_EXCEPTION);
  ScriptPromiseTester tester(scope.GetScriptState(), read_promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsRejected());
  auto* dom_exception = V8DOMException::ToWrappable(script_state->GetIsolate(),
                                                    tester.Value().V8Value());
  ASSERT_TRUE(dom_exception);
  EXPECT_EQ(DOMException(DOMExceptionCode::kAbortError).name(),
            dom_exception->name());

  // Check that the Mojo handle will be disconnected.
  runloop.Run();
}

TEST(CreateModelExecutionStreamingResponder, RejectOnMojoDisconnection) {
  base::HistogramTester histogram_tester;
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  auto* controller = AbortController::Create(scope.GetScriptState());
  auto [stream, pending_remote] = CreateModelExecutionStreamingResponder(
      script_state, controller->signal(),
      blink::scheduler::GetSequencedTaskRunnerForTesting(),
      AIMetrics::AISessionType::kLanguageModel,
      /*complete_callback=*/base::DoNothing(),
      /*overflow_callback=*/base::DoNothing(),
      /*is_ad_script_in_stack=*/false);

  pending_remote.reset();

  // Check that the InvalidStateError is passed to the stream.
  auto* reader =
      stream->GetDefaultReaderForTesting(script_state, ASSERT_NO_EXCEPTION);
  auto read_promise = reader->read(scope.GetScriptState(), ASSERT_NO_EXCEPTION);
  ScriptPromiseTester tester(scope.GetScriptState(), read_promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsRejected());
  auto* dom_exception = V8DOMException::ToWrappable(script_state->GetIsolate(),
                                                    tester.Value().V8Value());
  ASSERT_TRUE(dom_exception);
  EXPECT_EQ(DOMException(DOMExceptionCode::kInvalidStateError).name(),
            dom_exception->name());

  histogram_tester.ExpectUniqueSample(
      AIMetrics::GetAISessionCrashedMetricName(
          AIMetrics::AISessionType::kLanguageModel),
      true, 1);
}

TEST(CreateModelExecutionResponder, TokenMetrics) {
  uint64_t kCurrentTokens = 100u;
  uint64_t kResponseTokens = 60u;
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  auto* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<IDLString>>(script_state);
  auto promise = resolver->Promise();
  base::RunLoop disconnect_runloop;
  base::RunLoop complete_runloop;

  base::HistogramTester histogram_tester;

  auto pending_remote = CreateModelExecutionResponder(
      script_state, /*signal=*/nullptr,
      blink::scheduler::GetSequencedTaskRunnerForTesting(),
      AIMetrics::AISessionType::kLanguageModel,
      blink::BindOnce(
          [](base::RunLoop* runloop, ScriptPromiseResolver<IDLString>* resolver,
             const String& response,
             mojom::blink::ModelExecutionContextInfoPtr context_info) {
            ResolvePromiseOnCompletion(resolver, response,
                                       std::move(context_info));
            runloop->Quit();
          },
          blink::Unretained(&complete_runloop), WrapPersistent(resolver)),
      /*tool_call_callback=*/base::NullCallback(),
      /*overflow_callback=*/base::DoNothing(),
      base::BindOnce(&RejectPromiseOnError<IDLString>,
                     WrapPersistent(resolver)),
      base::BindOnce(&RejectPromiseOnAbort<IDLString>, WrapPersistent(resolver),
                     nullptr, WrapPersistent(script_state)),
      /*is_ad_script_in_stack=*/false);

  mojo::Remote<blink::mojom::blink::ModelStreamingResponder> responder(
      std::move(pending_remote));
  responder.set_disconnect_handler(disconnect_runloop.QuitClosure());
  responder->OnCompletion(mojom::blink::ModelExecutionContextInfo::New(
      kCurrentTokens, kResponseTokens));

  ScriptPromiseTester tester(scope.GetScriptState(), promise);
  tester.WaitUntilSettled();
  EXPECT_TRUE(tester.IsFulfilled());

  complete_runloop.Run();
  disconnect_runloop.Run();

  histogram_tester.ExpectUniqueSample(
      AIMetrics::GetAISessionContextTokensMetricName(
          AIMetrics::AISessionType::kLanguageModel),
      static_cast<int>(kCurrentTokens), 1);
  histogram_tester.ExpectUniqueSample(
      AIMetrics::GetAISessionResponseTokensMetricName(
          AIMetrics::AISessionType::kLanguageModel),
      static_cast<int>(kResponseTokens), 1);
}

TEST(CreateModelExecutionResponder, CpuTiming) {
  test::TaskEnvironment task_environment;
  auto* frame_client = MakeGarbageCollected<CpuTimingLocalFrameClient>();
  V8TestingScope scope(std::make_unique<DummyPageHolder>(
      gfx::Size(800, 600), nullptr, frame_client));
  ScriptState* script_state = scope.GetScriptState();

  auto run_case = [&](AbortSignal* signal, bool is_ad, bool expect_fulfilled,
                      auto drive_responder) {
    auto* resolver =
        MakeGarbageCollected<ScriptPromiseResolver<IDLString>>(script_state);
    auto promise = resolver->Promise();
    base::RunLoop disconnect_runloop;
    mojo::Remote<blink::mojom::blink::ModelStreamingResponder> responder(
        CreateStringResponderForCpuTimingTest(script_state, signal, resolver,
                                              is_ad));
    responder.set_disconnect_handler(disconnect_runloop.QuitClosure());

    drive_responder(responder);

    ScriptPromiseTester tester(script_state, promise);
    tester.WaitUntilSettled();
    EXPECT_EQ(tester.IsFulfilled(), expect_fulfilled);
    disconnect_runloop.Run();
  };

  // Incremental OnExecutionDuration calls accumulate for ad scripts.
  run_case(/*signal=*/nullptr, /*is_ad=*/true, /*expect_fulfilled=*/true,
           [](auto& responder) {
             responder->OnExecutionDuration(base::Milliseconds(15));
             responder->OnStreaming("hi");
             responder->OnExecutionDuration(base::Milliseconds(27));
             responder->OnCompletion(/*context_info=*/nullptr);
           });
  EXPECT_EQ(frame_client->total_cpu_time(), base::Milliseconds(42));
  EXPECT_EQ(frame_client->total_ad_cpu_time(), base::Milliseconds(42));

  // Non-ad calls report total CPU time without adding to ad CPU time.
  run_case(/*signal=*/nullptr, /*is_ad=*/false, /*expect_fulfilled=*/true,
           [](auto& responder) {
             responder->OnExecutionDuration(base::Milliseconds(10));
             responder->OnCompletion(/*context_info=*/nullptr);
           });
  EXPECT_EQ(frame_client->total_cpu_time(), base::Milliseconds(52));
  EXPECT_EQ(frame_client->total_ad_cpu_time(), base::Milliseconds(42));

  // Aborting mid-stream preserves duration already reported for prior chunks.
  auto* controller = AbortController::Create(script_state);
  run_case(controller->signal(), /*is_ad=*/true, /*expect_fulfilled=*/false,
           [&](auto& responder) {
             responder->OnExecutionDuration(base::Milliseconds(20));
             responder->OnStreaming("partial");
             responder.FlushForTesting();
             controller->abort(script_state);
           });
  EXPECT_EQ(frame_client->total_cpu_time(), base::Milliseconds(72));
  EXPECT_EQ(frame_client->total_ad_cpu_time(), base::Milliseconds(62));
}

TEST(CreateModelExecutionStreamingResponder, CpuTiming) {
  test::TaskEnvironment task_environment;
  auto* frame_client = MakeGarbageCollected<CpuTimingLocalFrameClient>();
  V8TestingScope scope(std::make_unique<DummyPageHolder>(
      gfx::Size(800, 600), nullptr, frame_client));
  ScriptState* script_state = scope.GetScriptState();

  auto [stream, pending_remote] = CreateModelExecutionStreamingResponder(
      script_state, /*signal=*/nullptr,
      blink::scheduler::GetSequencedTaskRunnerForTesting(),
      AIMetrics::AISessionType::kLanguageModel,
      /*complete_callback=*/base::DoNothing(),
      /*overflow_callback=*/base::DoNothing(),
      /*is_ad_script_in_stack=*/true);
  mojo::Remote<blink::mojom::blink::ModelStreamingResponder> responder(
      std::move(pending_remote));
  base::RunLoop disconnect_runloop;
  responder.set_disconnect_handler(disconnect_runloop.QuitClosure());
  responder->OnExecutionDuration(base::Milliseconds(12));
  responder->OnStreaming("chunk");
  responder->OnExecutionDuration(base::Milliseconds(25));
  responder->OnCompletion(/*context_info=*/nullptr);

  auto* reader =
      stream->GetDefaultReaderForTesting(script_state, ASSERT_NO_EXCEPTION);
  EXPECT_EQ(std::make_tuple(String("chunk"), false), ReadString(reader, scope));
  EXPECT_TRUE(std::get<1>(ReadString(reader, scope)));
  disconnect_runloop.Run();

  EXPECT_EQ(frame_client->total_cpu_time(), base::Milliseconds(37));
  EXPECT_EQ(frame_client->total_ad_cpu_time(), base::Milliseconds(37));
}

}  // namespace blink
