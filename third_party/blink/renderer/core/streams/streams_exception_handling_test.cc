// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "testing/gmock/include/gmock/gmock-matchers.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/streams/miscellaneous_operations.h"
#include "third_party/blink/renderer/core/streams/readable_stream.h"
#include "third_party/blink/renderer/core/streams/underlying_byte_source_base.h"
#include "third_party/blink/renderer/core/streams/writable_stream.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/to_blink_string.h"
#include "third_party/blink/renderer/platform/bindings/v8_binding.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "v8/include/v8-microtask-queue.h"
#include "v8/include/v8.h"

namespace blink {

namespace {

class DummyUnderlyingByteSource final : public UnderlyingByteSourceBase {
 public:
  explicit DummyUnderlyingByteSource(ScriptState* script_state)
      : script_state_(script_state) {}

  ScriptPromise<IDLUndefined> Pull(ReadableByteStreamController*,
                                   ExceptionState&) override {
    return ToResolvedUndefinedPromise(script_state_.Get());
  }

  ScriptPromise<IDLUndefined> Cancel() override {
    return ToResolvedUndefinedPromise(script_state_.Get());
  }

  ScriptPromise<IDLUndefined> Cancel(v8::Local<v8::Value>) override {
    return ToResolvedUndefinedPromise(script_state_.Get());
  }

  ScriptState* GetScriptState() override { return script_state_.Get(); }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(script_state_);
    UnderlyingByteSourceBase::Trace(visitor);
  }

 private:
  const Member<ScriptState> script_state_;
};

TEST(StreamsExceptionHandlingTest, ExceptionDuringConstruction) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;

  static constexpr char kScript[] = R"((
    async function (promise) {
      await promise;
      new CompressionStream("gzip").readable;
    }
  ))";
  v8::Isolate* isolate = scope.GetIsolate();
  v8::Local<v8::Context> context = scope.GetContext();
  v8::Local<v8::Script> script =
      v8::Script::Compile(context, V8String(isolate, kScript)).ToLocalChecked();
  v8::Local<v8::Function> func =
      script->Run(scope.GetContext()).ToLocalChecked().As<v8::Function>();

  auto* resolver = MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(
      scope.GetScriptState());

  v8::Local<v8::Value> args[] = {resolver->V8Promise()};
  std::ignore = func->Call(scope.GetContext(), v8::Null(isolate), 1, args);
  // TODO(caseq): consider enforcing the callback is not called more than once.
  scope.GetContext()->SetAbortScriptExecution(
      [](v8::Isolate*, v8::Local<v8::Context>) {});
  resolver->Resolve();
  v8::MicrotasksScope::PerformCheckpoint(isolate);
}

// Regression test for https://crbug.com/590747423.
// Creating an internal byte stream from top-level C++ while execution
// termination is pending must not trip ASSERT_NO_EXCEPTION.
TEST(StreamsExceptionHandlingTest, CreateByteStreamWhileTerminatingAtTopLevel) {
  test::TaskEnvironment task_environment;
  auto page_holder =
      DummyPageHolder::CreateAndCommitNavigation(KURL("https://example.com/"));
  ScriptState* script_state =
      ToScriptStateForMainWorld(page_holder->GetDocument().GetFrame());
  v8::Isolate* isolate = script_state->GetIsolate();
  ScriptState::Scope script_state_scope(script_state);

  auto* source = MakeGarbageCollected<DummyUnderlyingByteSource>(script_state);

  isolate->TerminateExecution();
  ReadableStream* stream =
      ReadableStream::CreateByteStream(script_state, source);
  EXPECT_NE(stream, nullptr);
  isolate->CancelTerminateExecution();
}

// Regression test for https://crbug.com/590747423.
// Creating an internal byte stream while nested inside an outer v8::TryCatch
// must not trip ASSERT_NO_EXCEPTION and must either propagate termination or
// leave the pending termination request intact.
TEST(StreamsExceptionHandlingTest,
     CreateByteStreamPropagatesNestedTermination) {
  test::TaskEnvironment task_environment;
  auto page_holder =
      DummyPageHolder::CreateAndCommitNavigation(KURL("https://example.com/"));
  ScriptState* script_state =
      ToScriptStateForMainWorld(page_holder->GetDocument().GetFrame());
  v8::Isolate* isolate = script_state->GetIsolate();
  ScriptState::Scope script_state_scope(script_state);

  auto* source = MakeGarbageCollected<DummyUnderlyingByteSource>(script_state);

  v8::TryCatch outer_try_catch(isolate);
  isolate->TerminateExecution();

  ReadableStream* stream =
      ReadableStream::CreateByteStream(script_state, source);
  EXPECT_NE(stream, nullptr);
  if (!outer_try_catch.HasTerminated()) {
    // `v8::Promise::Then` does not perform an interrupt check; verify that the
    // pending termination request was not swallowed.
    v8::Local<v8::Context> context = script_state->GetContext();
    v8::MicrotasksScope microtasks_scope(
        context, v8::MicrotasksScope::kDoNotRunMicrotasks);
    v8::Local<v8::Script> script =
        v8::Script::Compile(context, V8String(isolate, "0")).ToLocalChecked();
    EXPECT_TRUE(script->Run(context).IsEmpty());
  }
  EXPECT_TRUE(isolate->IsExecutionTerminating());
  EXPECT_TRUE(outer_try_catch.HasTerminated());

  isolate->CancelTerminateExecution();
  outer_try_catch.Reset();
}

// `TerminateExecution()` only requests a stack-guard interrupt; V8 does not
// enter the `IsExecutionTerminating()` state until JS executes and throws the
// termination exception.
void TriggerExecutionTermination(ScriptState* script_state) {
  v8::Isolate* isolate = script_state->GetIsolate();
  v8::Local<v8::Context> context = script_state->GetContext();
  v8::Local<v8::Script> script =
      v8::Script::Compile(context, V8String(isolate, "0")).ToLocalChecked();
  isolate->TerminateExecution();
  ASSERT_TRUE(script->Run(context).IsEmpty());
  ASSERT_TRUE(isolate->IsExecutionTerminating());
}

// Regression test for https://crbug.com/593891795.
// When V8 execution is already terminating, ScriptPromise::FromV8Value returns
// an empty promise without triggering a fresh TryRethrowScope.
TEST(StreamsExceptionHandlingTest, CreateByteStreamWhileAlreadyTerminating) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  v8::Isolate* isolate = scope.GetIsolate();
  auto* source = MakeGarbageCollected<DummyUnderlyingByteSource>(script_state);

  v8::TryCatch try_catch(isolate);
  TriggerExecutionTermination(script_state);

  ReadableStream* stream =
      ReadableStream::CreateByteStream(script_state, source);
  EXPECT_NE(stream, nullptr);
  EXPECT_TRUE(isolate->IsExecutionTerminating());
  EXPECT_TRUE(try_catch.HasTerminated());

  isolate->CancelTerminateExecution();
}

TEST(StreamsExceptionHandlingTest,
     CreateReadableStreamWhileAlreadyTerminating) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  v8::Isolate* isolate = scope.GetIsolate();

  v8::TryCatch try_catch(isolate);
  TriggerExecutionTermination(script_state);

  DummyExceptionStateForTesting exception_state;
  ReadableStream* stream = ReadableStream::Create(
      script_state, CreateTrivialStartAlgorithm(),
      CreateTrivialStreamAlgorithm(), CreateTrivialStreamAlgorithm(), 1,
      CreateDefaultSizeAlgorithm(), exception_state);
  EXPECT_NE(stream, nullptr);
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_TRUE(isolate->IsExecutionTerminating());
  EXPECT_TRUE(try_catch.HasTerminated());

  isolate->CancelTerminateExecution();
}

TEST(StreamsExceptionHandlingTest,
     CreateWritableStreamWhileAlreadyTerminating) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  v8::Isolate* isolate = scope.GetIsolate();

  v8::TryCatch try_catch(isolate);
  TriggerExecutionTermination(script_state);

  DummyExceptionStateForTesting exception_state;
  WritableStream* stream = WritableStream::Create(
      script_state, CreateTrivialStartAlgorithm(),
      CreateTrivialStreamAlgorithm(), CreateTrivialStreamAlgorithm(),
      CreateTrivialStreamAlgorithm(), 1, CreateDefaultSizeAlgorithm(),
      exception_state);
  EXPECT_NE(stream, nullptr);
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_TRUE(isolate->IsExecutionTerminating());
  EXPECT_TRUE(try_catch.HasTerminated());

  isolate->CancelTerminateExecution();
}

}  // namespace

}  // namespace blink
