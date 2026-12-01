// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/ai/on_device_translation/translator.h"

#include <cmath>
#include <cstdint>
#include <optional>
#include <utility>

#include "base/containers/span.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/metrics/histogram_tester.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/ai/model_streaming_responder.mojom-blink.h"
#include "third_party/blink/public/mojom/on_device_translation/translator.mojom-blink.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_tester.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_exception.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_quota_exceeded_error.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_readable_stream_read_result.h"  // Required by ScriptPromiseTester for ReadableStreamDefaultReader::read().
#include "third_party/blink/renderer/bindings/modules/v8/v8_translator_translate_options.h"
#include "third_party/blink/renderer/core/dom/dom_exception.h"
#include "third_party/blink/renderer/core/dom/quota_exceeded_error.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/streams/readable_stream.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/scheduler/test/fake_task_runner.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_uchar.h"
#include "v8/include/v8.h"

namespace blink {
namespace {

class FakeMojoTranslator final : public mojom::blink::Translator {
 public:
  mojo::PendingRemote<mojom::blink::Translator> BindNewPipeAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  int translate_call_count() const { return translate_call_count_; }
  int translate_streaming_call_count() const {
    return translate_streaming_call_count_;
  }

  // mojom::blink::Translator:
  void Translate(const String& input,
                 mojo::PendingRemote<mojom::blink::ModelStreamingResponder>
                     pending_responder) override {
    ++translate_call_count_;
    mojo::Remote<mojom::blink::ModelStreamingResponder> responder(
        std::move(pending_responder));
    responder->OnStreaming(input);
    responder->OnCompletion(/*context_info=*/nullptr);
  }

  void TranslateStreaming(
      const String& input,
      mojo::PendingRemote<mojom::blink::ModelStreamingResponder>
          pending_responder) override {
    ++translate_streaming_call_count_;
    mojo::Remote<mojom::blink::ModelStreamingResponder> responder(
        std::move(pending_responder));
    responder->OnStreaming(input);
    responder->OnCompletion(/*context_info=*/nullptr);
  }

 private:
  mojo::Receiver<mojom::blink::Translator> receiver_{this};
  int translate_call_count_ = 0;
  int translate_streaming_call_count_ = 0;
};

void ExpectQuotaExceededError(V8TestingScope& scope,
                              v8::Local<v8::Value> value,
                              double expected_quota,
                              double expected_requested) {
  auto* dom_exception = V8DOMException::ToWrappable(scope.GetIsolate(), value);
  ASSERT_TRUE(dom_exception);
  EXPECT_EQ(DOMException::GetErrorName(DOMExceptionCode::kQuotaExceededError),
            dom_exception->name());
  auto* quota_error =
      V8QuotaExceededError::ToWrappable(scope.GetIsolate(), value);
  ASSERT_TRUE(quota_error);
  EXPECT_EQ(quota_error->quota(), std::optional<double>(expected_quota));
  EXPECT_EQ(quota_error->requested(),
            std::optional<double>(expected_requested));
}

}  // namespace

TEST(TranslatorTest, PromptRequestSizeMetric) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  base::HistogramTester histogram_tester;
  scoped_refptr<base::SequencedTaskRunner> task_runner =
      base::MakeRefCounted<scheduler::FakeTaskRunner>();
  mojo::PendingRemote<mojom::blink::Translator> pending_remote;
  auto pending_receiver = pending_remote.InitWithNewPipeAndPassReceiver();
  auto* translator = MakeGarbageCollected<Translator>(
      scope.GetScriptState(), std::move(pending_remote), task_runner, "en",
      "ja", /*abort_signal=*/nullptr, /*input_quota=*/std::nullopt);

  DummyExceptionStateForTesting exception_state;

  // Use a 16-bit string where CharactersSizeInBytes() != length().
  const String kInput = String::FromUtf8("こんにちは");
  ASSERT_FALSE(kInput.Is8Bit());
  EXPECT_NE(kInput.CharactersSizeInBytes(), kInput.length());
  translator->translate(scope.GetScriptState(), kInput,
                        TranslatorTranslateOptions::Create(), exception_state);

  histogram_tester.ExpectUniqueSample("AI.Session.Translator.PromptRequestSize",
                                      kInput.length(), 1);

  translator->translateStreaming(scope.GetScriptState(), kInput,
                                 TranslatorTranslateOptions::Create(),
                                 exception_state);

  histogram_tester.ExpectUniqueSample("AI.Session.Translator.PromptRequestSize",
                                      kInput.length(), 2);
}

TEST(TranslatorTest, InputQuotaAndMeasureInputUsage) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  scoped_refptr<base::SequencedTaskRunner> task_runner =
      scope.GetExecutionContext()->GetTaskRunner(TaskType::kInternalDefault);

  auto Measure = [&](Translator* translator, const String& text) {
    DummyExceptionStateForTesting exception_state;
    ScriptPromiseTester tester(
        scope.GetScriptState(),
        translator->measureInputUsage(scope.GetScriptState(), text,
                                      TranslatorTranslateOptions::Create(),
                                      exception_state));
    tester.WaitUntilSettled();
    EXPECT_TRUE(tester.IsFulfilled());
    return tester.Value().V8Value().As<v8::Number>()->Value();
  };

  {
    mojo::PendingRemote<mojom::blink::Translator> pending_remote;
    auto pending_receiver = pending_remote.InitWithNewPipeAndPassReceiver();
    auto* unlimited = MakeGarbageCollected<Translator>(
        scope.GetScriptState(), std::move(pending_remote), task_runner, "en",
        "ja", /*abort_signal=*/nullptr, /*input_quota=*/std::nullopt);
    EXPECT_TRUE(std::isinf(unlimited->inputQuota()));
    EXPECT_GT(unlimited->inputQuota(), 0);
    EXPECT_EQ(Measure(unlimited, String::FromUtf8("こんにちは")), 0.0);
  }

  {
    // Matches the Android default for `TranslationAPIMaxInputSizeBytes`
    // (256 KiB).
    constexpr uint64_t kTestInputQuota = 262144;
    mojo::PendingRemote<mojom::blink::Translator> pending_remote;
    auto pending_receiver = pending_remote.InitWithNewPipeAndPassReceiver();
    auto* bounded = MakeGarbageCollected<Translator>(
        scope.GetScriptState(), std::move(pending_remote), task_runner, "en",
        "ja", /*abort_signal=*/nullptr, kTestInputQuota);
    EXPECT_EQ(bounded->inputQuota(), static_cast<double>(kTestInputQuota));
    EXPECT_EQ(Measure(bounded, String()), 0.0);
    EXPECT_EQ(Measure(bounded, g_empty_string), 0.0);
    EXPECT_EQ(Measure(bounded, "hello"), 5.0);

    constexpr LChar kLatin1EAcute = 0xE9;
    const String latin1_input(base::span_from_ref(kLatin1EAcute));
    ASSERT_TRUE(latin1_input.Is8Bit());
    EXPECT_EQ(Measure(bounded, latin1_input), 2.0);

    EXPECT_EQ(Measure(bounded, String::FromUtf8("こんにちは")), 15.0);
    EXPECT_EQ(Measure(bounded, String::FromUtf8("\xf0\x9f\x98\x80")), 4.0);

    constexpr UChar kLoneHighSurrogate = 0xD800;
    EXPECT_EQ(Measure(bounded, String(base::span_from_ref(kLoneHighSurrogate))),
              3.0);

    constexpr UChar kLoneLowSurrogate = 0xDC00;
    EXPECT_EQ(Measure(bounded, String(base::span_from_ref(kLoneLowSurrogate))),
              3.0);
  }
}

TEST(TranslatorTest, TranslateRejectsInputExceedingQuotaWithoutIpc) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  base::HistogramTester histogram_tester;
  scoped_refptr<base::SequencedTaskRunner> task_runner =
      scope.GetExecutionContext()->GetTaskRunner(TaskType::kInternalDefault);

  FakeMojoTranslator fake_translator;
  constexpr uint64_t kQuota = 5;
  auto* translator = MakeGarbageCollected<Translator>(
      scope.GetScriptState(), fake_translator.BindNewPipeAndPassRemote(),
      task_runner, "en", "ja", /*abort_signal=*/nullptr, kQuota);

  {
    DummyExceptionStateForTesting exception_state;
    ScriptPromiseTester tester(
        scope.GetScriptState(),
        translator->translate(scope.GetScriptState(), "hello!",
                              TranslatorTranslateOptions::Create(),
                              exception_state));
    EXPECT_FALSE(exception_state.HadException());
    tester.WaitUntilSettled();
    ASSERT_TRUE(tester.IsRejected());
    ExpectQuotaExceededError(scope, tester.Value().V8Value(), 5.0, 6.0);
  }

  {
    // Multi-byte UTF-8: 2 UTF-16 code units, 6 UTF-8 bytes (> quota 5).
    DummyExceptionStateForTesting exception_state;
    ScriptPromiseTester tester(
        scope.GetScriptState(),
        translator->translate(scope.GetScriptState(), String::FromUtf8("あい"),
                              TranslatorTranslateOptions::Create(),
                              exception_state));
    EXPECT_FALSE(exception_state.HadException());
    tester.WaitUntilSettled();
    ASSERT_TRUE(tester.IsRejected());
    ExpectQuotaExceededError(scope, tester.Value().V8Value(), 5.0, 6.0);
  }

  task_environment.RunUntilIdle();
  EXPECT_EQ(fake_translator.translate_call_count(), 0);
  histogram_tester.ExpectUniqueSample(
      "AI.Session.Translator.PromptResponseStatus",
      mojom::blink::ModelStreamingResponseStatus::kErrorInputTooLarge, 2);
  histogram_tester.ExpectUniqueSample(
      "AI.Session.Translator.PromptResponseSize", 0, 2);
  histogram_tester.ExpectUniqueSample(
      "AI.Session.Translator.PromptResponseCallbackCount", 1, 2);

  // Input at exact quota is sent over Mojo and resolves.
  {
    DummyExceptionStateForTesting exception_state;
    ScriptPromiseTester tester(
        scope.GetScriptState(),
        translator->translate(scope.GetScriptState(), "hello",
                              TranslatorTranslateOptions::Create(),
                              exception_state));
    EXPECT_FALSE(exception_state.HadException());
    tester.WaitUntilSettled();
    EXPECT_TRUE(tester.IsFulfilled());
    EXPECT_EQ(fake_translator.translate_call_count(), 1);
  }
}

TEST(TranslatorTest, TranslateRejectsLoneSurrogateExceedingQuotaWithoutIpc) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  scoped_refptr<base::SequencedTaskRunner> task_runner =
      scope.GetExecutionContext()->GetTaskRunner(TaskType::kInternalDefault);

  FakeMojoTranslator fake_translator;
  auto* translator = MakeGarbageCollected<Translator>(
      scope.GetScriptState(), fake_translator.BindNewPipeAndPassRemote(),
      task_runner, "en", "ja", /*abort_signal=*/nullptr, /*input_quota=*/2);

  constexpr UChar kLoneHighSurrogate = 0xD800;
  DummyExceptionStateForTesting exception_state;
  ScriptPromiseTester tester(
      scope.GetScriptState(),
      translator->translate(scope.GetScriptState(),
                            String(base::span_from_ref(kLoneHighSurrogate)),
                            TranslatorTranslateOptions::Create(),
                            exception_state));
  EXPECT_FALSE(exception_state.HadException());
  tester.WaitUntilSettled();
  ASSERT_TRUE(tester.IsRejected());
  ExpectQuotaExceededError(scope, tester.Value().V8Value(), 2.0, 3.0);

  task_environment.RunUntilIdle();
  EXPECT_EQ(fake_translator.translate_call_count(), 0);
}

TEST(TranslatorTest, TranslateStreamingErrorsStreamExceedingQuotaWithoutIpc) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  base::HistogramTester histogram_tester;
  scoped_refptr<base::SequencedTaskRunner> task_runner =
      scope.GetExecutionContext()->GetTaskRunner(TaskType::kInternalDefault);

  FakeMojoTranslator fake_translator;
  constexpr uint64_t kQuota = 5;
  auto* translator = MakeGarbageCollected<Translator>(
      scope.GetScriptState(), fake_translator.BindNewPipeAndPassRemote(),
      task_runner, "en", "ja", /*abort_signal=*/nullptr, kQuota);

  {
    DummyExceptionStateForTesting exception_state;
    ReadableStream* stream = translator->translateStreaming(
        scope.GetScriptState(), "hello!", TranslatorTranslateOptions::Create(),
        exception_state);
    EXPECT_FALSE(exception_state.HadException());
    ASSERT_TRUE(stream);

    auto* reader = stream->GetDefaultReaderForTesting(scope.GetScriptState(),
                                                      ASSERT_NO_EXCEPTION);
    ScriptPromiseTester tester(
        scope.GetScriptState(),
        reader->read(scope.GetScriptState(), ASSERT_NO_EXCEPTION));
    tester.WaitUntilSettled();
    ASSERT_TRUE(tester.IsRejected());
    ExpectQuotaExceededError(scope, tester.Value().V8Value(), 5.0, 6.0);
  }

  task_environment.RunUntilIdle();
  EXPECT_EQ(fake_translator.translate_streaming_call_count(), 0);
  histogram_tester.ExpectUniqueSample(
      "AI.Session.Translator.PromptResponseStatus",
      mojom::blink::ModelStreamingResponseStatus::kErrorInputTooLarge, 1);
  histogram_tester.ExpectUniqueSample(
      "AI.Session.Translator.PromptResponseSize", 0, 1);
  histogram_tester.ExpectUniqueSample(
      "AI.Session.Translator.PromptResponseCallbackCount", 1, 1);

  // Input at exact quota is sent over Mojo.
  {
    DummyExceptionStateForTesting exception_state;
    ReadableStream* stream = translator->translateStreaming(
        scope.GetScriptState(), "hello", TranslatorTranslateOptions::Create(),
        exception_state);
    EXPECT_FALSE(exception_state.HadException());
    ASSERT_TRUE(stream);
    auto* reader = stream->GetDefaultReaderForTesting(scope.GetScriptState(),
                                                      ASSERT_NO_EXCEPTION);
    ScriptPromiseTester tester(
        scope.GetScriptState(),
        reader->read(scope.GetScriptState(), ASSERT_NO_EXCEPTION));
    tester.WaitUntilSettled();
    EXPECT_TRUE(tester.IsFulfilled());
    EXPECT_EQ(fake_translator.translate_streaming_call_count(), 1);
  }
}

TEST(TranslatorTest, UnlimitedQuotaForwardsToMojo) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  scoped_refptr<base::SequencedTaskRunner> task_runner =
      scope.GetExecutionContext()->GetTaskRunner(TaskType::kInternalDefault);

  FakeMojoTranslator fake_translator;
  auto* translator = MakeGarbageCollected<Translator>(
      scope.GetScriptState(), fake_translator.BindNewPipeAndPassRemote(),
      task_runner, "en", "ja", /*abort_signal=*/nullptr,
      /*input_quota=*/std::nullopt);

  {
    DummyExceptionStateForTesting exception_state;
    ScriptPromiseTester tester(
        scope.GetScriptState(),
        translator->translate(scope.GetScriptState(), "hello!",
                              TranslatorTranslateOptions::Create(),
                              exception_state));
    EXPECT_FALSE(exception_state.HadException());
    tester.WaitUntilSettled();
    EXPECT_TRUE(tester.IsFulfilled());
  }

  {
    DummyExceptionStateForTesting exception_state;
    ReadableStream* stream = translator->translateStreaming(
        scope.GetScriptState(), "hello!", TranslatorTranslateOptions::Create(),
        exception_state);
    EXPECT_FALSE(exception_state.HadException());
    ASSERT_TRUE(stream);
    auto* reader = stream->GetDefaultReaderForTesting(scope.GetScriptState(),
                                                      ASSERT_NO_EXCEPTION);
    ScriptPromiseTester tester(
        scope.GetScriptState(),
        reader->read(scope.GetScriptState(), ASSERT_NO_EXCEPTION));
    tester.WaitUntilSettled();
    EXPECT_TRUE(tester.IsFulfilled());
  }

  EXPECT_EQ(fake_translator.translate_call_count(), 1);
  EXPECT_EQ(fake_translator.translate_streaming_call_count(), 1);
}

}  // namespace blink
