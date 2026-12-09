// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/service_worker/wait_until_observer.h"

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/bindings/core/v8/idl_types.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/v8_binding.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "v8/include/v8.h"

namespace blink {

TEST(WaitUntilObserverTest, WaitUntilSucceeds) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  v8::Isolate* isolate = scope.GetIsolate();
  ScriptState* script_state = scope.GetScriptState();

  auto* observer = MakeGarbageCollected<WaitUntilObserver>(
      scope.GetExecutionContext(), WaitUntilObserver::kInstall, 0);
  observer->WillDispatchEvent();

  auto* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(script_state);
  auto promise = resolver->Promise();

  ExceptionState exception_state(isolate);
  bool result = observer->WaitUntil(script_state, promise, exception_state);

  EXPECT_TRUE(result);
  EXPECT_FALSE(exception_state.HadException());
}

// Regression test for https://crbug.com/477424489.
// WaitUntil() calls ScriptPromise::Then(). When V8 execution termination is
// pending, either Then() fails (in which case WaitUntil() must return false
// with the exception recorded on ExceptionState) or Then() succeeds without an
// interrupt check (in which case WaitUntil() must leave the pending
// termination request intact and no exception pending).
TEST(WaitUntilObserverTest, WaitUntilReturnsFalseWhenThenFails) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  v8::Isolate* isolate = scope.GetIsolate();
  ScriptState* script_state = scope.GetScriptState();

  auto* observer = MakeGarbageCollected<WaitUntilObserver>(
      scope.GetExecutionContext(), WaitUntilObserver::kInstall, 0);
  observer->WillDispatchEvent();

  auto* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(script_state);
  auto promise = resolver->Promise();

  // Simulate worker termination before WaitUntil().
  isolate->TerminateExecution();

  bool result = false;
  {
    ExceptionState exception_state(isolate);
    result = observer->WaitUntil(script_state, promise, exception_state);

    if (!result) {
      EXPECT_TRUE(exception_state.HadException());
    } else {
      EXPECT_FALSE(exception_state.HadException());
    }

    // ExceptionState destructor DCHECKs that the isolate still has a pending
    // exception if had_exception_ is true, so it must destruct before we
    // cancel termination.
  }

  if (result) {
    // Verify that the pending termination request was not swallowed.
    v8::TryCatch try_catch(isolate);
    v8::Local<v8::Context> context = scope.GetContext();
    v8::Local<v8::Script> script =
        v8::Script::Compile(context, V8String(isolate, "0")).ToLocalChecked();
    EXPECT_TRUE(script->Run(context).IsEmpty());
    EXPECT_TRUE(try_catch.HasTerminated());
    EXPECT_TRUE(isolate->IsExecutionTerminating());
    isolate->CancelTerminateExecution();
    try_catch.Reset();
  } else {
    isolate->CancelTerminateExecution();
  }
}

}  // namespace blink
