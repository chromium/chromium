// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/bindings/core/v8/script_iterator.h"

#include "base/functional/callback.h"
#include "base/test/bind.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/bindings/core/v8/iterable.h"
#include "third_party/blink/renderer/bindings/core/v8/script_function.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_tester.h"
#include "third_party/blink/renderer/bindings/core/v8/script_value.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/platform/bindings/exception_code.h"
#include "third_party/blink/renderer/platform/bindings/exception_context.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/v8_binding.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/wtf/text/strcat.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

namespace blink {

namespace {

class ScriptIteratorTest : public testing::Test {
 protected:
  // Compiles and runs `source`, which must evaluate to an object.
  v8::Local<v8::Object> EvalObject(V8TestingScope& scope, const char* source) {
    v8::Local<v8::Script> script =
        v8::Script::Compile(scope.GetContext(),
                            V8String(scope.GetIsolate(), source))
            .ToLocalChecked();
    v8::Local<v8::Value> result =
        script->Run(scope.GetContext()).ToLocalChecked();
    CHECK(result->IsObject());
    return result.As<v8::Object>();
  }

  v8::Local<v8::Value> GlobalValue(V8TestingScope& scope, const char* name) {
    return scope.GetContext()
        ->Global()
        ->Get(scope.GetContext(), V8String(scope.GetIsolate(), name))
        .ToLocalChecked();
  }

  int32_t ReadGlobalInt(V8TestingScope& scope, const char* name) {
    return GlobalValue(scope, name)->Int32Value(scope.GetContext()).FromJust();
  }

  String ToString(const ScriptValue& value) {
    String result;
    CHECK(value.ToString(result));
    return result;
  }

  ExceptionContext TestExceptionContext() {
    return ExceptionContext(v8::ExceptionContext::kOperation, "Test",
                            "iterate");
  }

  struct LookUp {
    bool ok = false;
    v8::Local<v8::Function> method;
    ScriptIterator::Kind kind = ScriptIterator::Kind::kNull;
  };

  LookUp LookUpMethod(V8TestingScope& scope,
                      v8::Local<v8::Object> object,
                      ExceptionState& exception_state) {
    LookUp result;
    result.ok = ScriptIterator::LookUpAsyncIterableMethod(
        scope.GetIsolate(), object, &result.method, &result.kind,
        exception_state);
    return result;
  }

  // Opens `iterable` the way Web IDL's async_sequence<T> does: look the method
  // up, then call it.
  ScriptIterator OpenAsAsyncSequence(V8TestingScope& scope,
                                     v8::Local<v8::Object> iterable,
                                     ExceptionState& exception_state) {
    LookUp look_up = LookUpMethod(scope, iterable, exception_state);
    if (!look_up.ok) {
      return ScriptIterator();
    }
    CHECK(!look_up.method.IsEmpty());
    return ScriptIterator::FromIteratorMethod(scope.GetIsolate(), iterable,
                                              look_up.method, look_up.kind,
                                              exception_state);
  }

  ScriptIterator OpenSync(V8TestingScope& scope,
                          v8::Local<v8::Object> iterable,
                          ExceptionState& exception_state) {
    return ScriptIterator::FromIterable(scope.GetIsolate(), iterable,
                                        ScriptIterator::Kind::kSync,
                                        exception_state);
  }

  // Calls Next() on an async-style iterator and returns the Promise it
  // produced, settled.
  ScriptValue SettleNext(V8TestingScope& scope,
                         ScriptIterator& iterator,
                         bool* fulfilled) {
    DummyExceptionStateForTesting exception_state;
    CHECK(iterator.Next(scope.GetExecutionContext(), exception_state));
    CHECK(!exception_state.HadException());
    v8::Local<v8::Value> value = iterator.GetValue().ToLocalChecked();
    CHECK(value->IsPromise());
    ScriptPromiseTester tester(
        scope.GetScriptState(),
        ScriptPromise<IDLAny>::FromV8Promise(scope.GetIsolate(),
                                             value.As<v8::Promise>()));
    tester.WaitUntilSettled();
    *fulfilled = tester.IsFulfilled();
    return tester.Value();
  }

  // Opens `iterable` and returns the settled result of CloseAsync(reason).
  ScriptValue SettleClose(
      V8TestingScope& scope,
      v8::Local<v8::Object> iterable,
      bool* fulfilled,
      v8::Local<v8::Value> reason = v8::Local<v8::Value>()) {
    DummyExceptionStateForTesting exception_state;
    ScriptIterator iterator =
        OpenAsAsyncSequence(scope, iterable, exception_state);
    CHECK(!iterator.IsNull());
    ScriptPromiseTester tester(
        scope.GetScriptState(),
        iterator.CloseAsync(scope.GetScriptState(), TestExceptionContext(),
                            reason));
    tester.WaitUntilSettled();
    *fulfilled = tester.IsFulfilled();
    return tester.Value();
  }

  // Reads `done` and `value` from an iterator result object, returning the
  // value as a string.
  String ReadIterResult(V8TestingScope& scope,
                        const ScriptValue& result,
                        bool* done) {
    CHECK(result.V8Value()->IsObject());
    v8::Local<v8::Value> value;
    CHECK(bindings::ESUnpackIterResultObject(scope.GetScriptState(),
                                             result.V8Value().As<v8::Object>(),
                                             done, &value));
    return ToString(ScriptValue(scope.GetIsolate(), value));
  }

  // Asserts that a test script's `return()` recorded exactly `reason` in
  // `globalThis.returnArgs`.
  void ExpectReturnCalledWith(V8TestingScope& scope,
                              v8::Local<v8::Value> reason) {
    v8::Local<v8::Object> args = EvalObject(scope, "globalThis.returnArgs");
    ASSERT_TRUE(args->IsArray());
    EXPECT_EQ(1u, args.As<v8::Array>()->Length());
    EXPECT_TRUE(args.As<v8::Array>()
                    ->Get(scope.GetContext(), 0)
                    .ToLocalChecked()
                    ->StrictEquals(reason));
  }

  test::TaskEnvironment task_environment_;
};

TEST_F(ScriptIteratorTest, LookUpPrefersAsyncIteratorOverIterator) {
  V8TestingScope scope;
  v8::Local<v8::Object> object = EvalObject(scope, R"JS(
      globalThis.asyncMethod = function() {};
      ({ [Symbol.asyncIterator]: globalThis.asyncMethod,
         [Symbol.iterator]() { throw new Error("must not be read"); } }))JS");

  DummyExceptionStateForTesting exception_state;
  LookUp look_up = LookUpMethod(scope, object, exception_state);
  ASSERT_TRUE(look_up.ok);
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_EQ(ScriptIterator::Kind::kAsync, look_up.kind);
  ASSERT_FALSE(look_up.method.IsEmpty());
  EXPECT_TRUE(look_up.method->StrictEquals(GlobalValue(scope, "asyncMethod")));
}

TEST_F(ScriptIteratorTest, LookUpFallsBackToIterator) {
  V8TestingScope scope;
  v8::Local<v8::Object> array = EvalObject(scope, "[1, 2, 3]");

  DummyExceptionStateForTesting exception_state;
  LookUp look_up = LookUpMethod(scope, array, exception_state);
  ASSERT_TRUE(look_up.ok);
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_EQ(ScriptIterator::Kind::kAsyncFromSync, look_up.kind);
  EXPECT_FALSE(look_up.method.IsEmpty());
}

TEST_F(ScriptIteratorTest, LookUpTreatsNullAsyncIteratorAsAbsent) {
  V8TestingScope scope;
  v8::Local<v8::Object> object = EvalObject(
      scope, "({ [Symbol.asyncIterator]: null, [Symbol.iterator]() {} })");

  DummyExceptionStateForTesting exception_state;
  LookUp look_up = LookUpMethod(scope, object, exception_state);
  ASSERT_TRUE(look_up.ok);
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_EQ(ScriptIterator::Kind::kAsyncFromSync, look_up.kind);
  EXPECT_FALSE(look_up.method.IsEmpty());
}

TEST_F(ScriptIteratorTest, LookUpReportsNoMethodWithoutThrowing) {
  V8TestingScope scope;
  v8::Local<v8::Object> object = EvalObject(scope, "({})");

  DummyExceptionStateForTesting exception_state;
  LookUp look_up = LookUpMethod(scope, object, exception_state);
  ASSERT_TRUE(look_up.ok);
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_TRUE(look_up.method.IsEmpty());
  EXPECT_EQ(ScriptIterator::Kind::kNull, look_up.kind);
}

TEST_F(ScriptIteratorTest, LookUpThrowsForNonCallableMethods) {
  V8TestingScope scope;
  for (const char* source :
       {"({ [Symbol.asyncIterator]: 42 })", "({ [Symbol.iterator]: 42 })"}) {
    SCOPED_TRACE(source);
    DummyExceptionStateForTesting exception_state;
    LookUp look_up =
        LookUpMethod(scope, EvalObject(scope, source), exception_state);
    EXPECT_FALSE(look_up.ok);
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(ESErrorType::kTypeError, exception_state.CodeAs<ESErrorType>());
  }
}

TEST_F(ScriptIteratorTest, LookUpRethrowsFromGetters) {
  V8TestingScope scope;
  v8::Local<v8::Object> object = EvalObject(scope, R"JS(
      globalThis.theError = new Error('boom');
      ({ get [Symbol.asyncIterator]() { throw globalThis.theError; } }))JS");

  // Rethrown user exceptions are not recorded as a message; observe them
  // through V8.
  v8::TryCatch try_catch(scope.GetIsolate());
  EXPECT_FALSE(
      LookUpMethod(scope, object, PassThroughException(scope.GetIsolate())).ok);
  ASSERT_TRUE(try_catch.HasCaught());
  // The user's exception is rethrown untouched.
  EXPECT_TRUE(
      try_catch.Exception()->StrictEquals(GlobalValue(scope, "theError")));
}

TEST_F(ScriptIteratorTest, FromIteratorMethodRequiresAnObjectIterator) {
  V8TestingScope scope;
  v8::Local<v8::Object> object =
      EvalObject(scope, "({ [Symbol.iterator]() { return 42; } })");

  DummyExceptionStateForTesting exception_state;
  ScriptIterator iterator = OpenAsAsyncSequence(scope, object, exception_state);
  EXPECT_TRUE(iterator.IsNull());
  EXPECT_TRUE(exception_state.HadException());
  EXPECT_EQ(ESErrorType::kTypeError, exception_state.CodeAs<ESErrorType>());
}

TEST_F(ScriptIteratorTest, FromIteratorMethodRethrowsFromTheMethod) {
  V8TestingScope scope;
  v8::Local<v8::Object> object = EvalObject(scope, R"JS(
      globalThis.theError = new Error('boom');
      ({ [Symbol.asyncIterator]() { throw globalThis.theError; } }))JS");

  v8::TryCatch try_catch(scope.GetIsolate());
  ScriptIterator iterator = OpenAsAsyncSequence(
      scope, object, PassThroughException(scope.GetIsolate()));
  EXPECT_TRUE(iterator.IsNull());
  ASSERT_TRUE(try_catch.HasCaught());
  // The user's exception is rethrown untouched.
  EXPECT_TRUE(
      try_catch.Exception()->StrictEquals(GlobalValue(scope, "theError")));
}

TEST_F(ScriptIteratorTest, FromIterableAsyncFallsBackToSyncIterator) {
  V8TestingScope scope;
  v8::Local<v8::Object> array = EvalObject(scope, "['a']");

  DummyExceptionStateForTesting exception_state;
  ScriptIterator iterator = ScriptIterator::FromIterable(
      scope.GetIsolate(), array, ScriptIterator::Kind::kAsync, exception_state);
  ASSERT_FALSE(iterator.IsNull());
  ASSERT_FALSE(exception_state.HadException());

  // Driven like any async iterator: Next() hands out a Promise for an iterator
  // result object.
  bool fulfilled = false;
  bool done = true;
  ScriptValue result = SettleNext(scope, iterator, &fulfilled);
  ASSERT_TRUE(fulfilled);
  EXPECT_EQ("a", ReadIterResult(scope, result, &done));
  EXPECT_FALSE(done);
}

TEST_F(ScriptIteratorTest, FromIterableAsyncReturnsNullWithoutAnyMethod) {
  V8TestingScope scope;
  v8::Local<v8::Object> object = EvalObject(scope, "({})");

  DummyExceptionStateForTesting exception_state;
  ScriptIterator iterator = ScriptIterator::FromIterable(
      scope.GetIsolate(), object, ScriptIterator::Kind::kAsync,
      exception_state);
  EXPECT_TRUE(iterator.IsNull());
  EXPECT_FALSE(exception_state.HadException());
}

TEST_F(ScriptIteratorTest, AsyncFromSyncNextYieldsIteratorResultPromises) {
  V8TestingScope scope;
  v8::Local<v8::Object> array = EvalObject(scope, "['a', 'b']");

  DummyExceptionStateForTesting exception_state;
  ScriptIterator iterator = OpenAsAsyncSequence(scope, array, exception_state);
  ASSERT_FALSE(iterator.IsNull());
  ASSERT_FALSE(exception_state.HadException());

  bool fulfilled = false;
  bool done = true;
  ScriptValue result = SettleNext(scope, iterator, &fulfilled);
  ASSERT_TRUE(fulfilled);
  EXPECT_EQ("a", ReadIterResult(scope, result, &done));
  EXPECT_FALSE(done);

  result = SettleNext(scope, iterator, &fulfilled);
  ASSERT_TRUE(fulfilled);
  EXPECT_EQ("b", ReadIterResult(scope, result, &done));
  EXPECT_FALSE(done);

  result = SettleNext(scope, iterator, &fulfilled);
  ASSERT_TRUE(fulfilled);
  EXPECT_EQ("undefined", ReadIterResult(scope, result, &done));
  EXPECT_TRUE(done);
}

TEST_F(ScriptIteratorTest, AsyncFromSyncNextAwaitsPromiseValues) {
  V8TestingScope scope;
  v8::Local<v8::Object> array =
      EvalObject(scope, "[Promise.resolve('awaited')]");

  DummyExceptionStateForTesting exception_state;
  ScriptIterator iterator = OpenAsAsyncSequence(scope, array, exception_state);
  ASSERT_FALSE(iterator.IsNull());

  bool fulfilled = false;
  bool done = true;
  ScriptValue result = SettleNext(scope, iterator, &fulfilled);
  ASSERT_TRUE(fulfilled);
  EXPECT_EQ("awaited", ReadIterResult(scope, result, &done));
  EXPECT_FALSE(done);
}

TEST_F(ScriptIteratorTest, AsyncFromSyncNextClosesSyncIteratorOnRejection) {
  V8TestingScope scope;
  v8::Local<v8::Object> iterable = EvalObject(scope, R"JS(
      globalThis.returnCalls = 0;
      globalThis.theError = new Error('rejected value');
      ({ [Symbol.iterator]() {
           return {
             next() {
               return { value: Promise.reject(globalThis.theError),
                        done: false };
             },
             return() { globalThis.returnCalls++; return {}; },
           };
         } }))JS");

  DummyExceptionStateForTesting exception_state;
  ScriptIterator iterator =
      OpenAsAsyncSequence(scope, iterable, exception_state);
  ASSERT_FALSE(iterator.IsNull());

  bool fulfilled = true;
  ScriptValue result = SettleNext(scope, iterator, &fulfilled);
  EXPECT_FALSE(fulfilled);
  // The reason is passed through untouched.
  EXPECT_TRUE(result.V8Value()->StrictEquals(GlobalValue(scope, "theError")));
  EXPECT_EQ(1, ReadGlobalInt(scope, "returnCalls"));
}

// IteratorClose() with a throw completion discards whatever the return()
// lookup and call do, so the rejection reason survives each of these.
TEST_F(ScriptIteratorTest, AsyncFromSyncRejectionIgnoresReturnFailures) {
  const char* const kReturnProperties[] = {
      "return() { throw new Error('from return'); }",
      "return: 42,",
      "return() { return 42; }",
      "get return() { throw new Error('from getter'); }",
  };
  for (const char* return_property : kReturnProperties) {
    SCOPED_TRACE(return_property);
    V8TestingScope scope;
    String source = StrCat({R"JS(
        globalThis.theError = new Error('rejected value');
        ({ [Symbol.iterator]() {
             return {
               next() {
                 return { value: Promise.reject(globalThis.theError),
                          done: false };
               },
               )JS",
                            return_property, "}; } })"});
    v8::Local<v8::Object> iterable = EvalObject(scope, source.Utf8().c_str());

    DummyExceptionStateForTesting exception_state;
    ScriptIterator iterator =
        OpenAsAsyncSequence(scope, iterable, exception_state);
    ASSERT_FALSE(iterator.IsNull());

    bool fulfilled = true;
    ScriptValue result = SettleNext(scope, iterator, &fulfilled);
    EXPECT_FALSE(fulfilled);
    EXPECT_TRUE(result.V8Value()->StrictEquals(GlobalValue(scope, "theError")));
  }
}

TEST_F(ScriptIteratorTest, AsyncFromSyncNextDoesNotCloseWhenDone) {
  V8TestingScope scope;
  v8::Local<v8::Object> iterable = EvalObject(scope, R"JS(
      globalThis.returnCalls = 0;
      ({ [Symbol.iterator]() {
           return {
             next() {
               return { value: Promise.reject(new Error('x')), done: true };
             },
             return() { globalThis.returnCalls++; return {}; },
           };
         } }))JS");

  DummyExceptionStateForTesting exception_state;
  ScriptIterator iterator =
      OpenAsAsyncSequence(scope, iterable, exception_state);
  ASSERT_FALSE(iterator.IsNull());

  bool fulfilled = true;
  SettleNext(scope, iterator, &fulfilled);
  EXPECT_FALSE(fulfilled);
  EXPECT_EQ(0, ReadGlobalInt(scope, "returnCalls"));
}

TEST_F(ScriptIteratorTest, CloseSyncCallsReturnAndReturnsReason) {
  V8TestingScope scope;
  v8::Local<v8::Object> iterable = EvalObject(scope, R"JS(
      globalThis.returnArgs = null;
      ({ [Symbol.iterator]() {
           return { next() { return { value: 1, done: false }; },
                    return(...args) { globalThis.returnArgs = args; return {}; }
                  };
         } }))JS");

  DummyExceptionStateForTesting exception_state;
  ScriptIterator iterator = OpenSync(scope, iterable, exception_state);
  ASSERT_FALSE(iterator.IsNull());

  v8::Local<v8::Value> reason = V8String(scope.GetIsolate(), "why");
  ScriptValue result =
      iterator.CloseSync(scope.GetScriptState(), reason, exception_state);
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_TRUE(result.V8Value()->StrictEquals(reason));
  ExpectReturnCalledWith(scope, reason);
}

TEST_F(ScriptIteratorTest, CloseSyncWithoutReturnDoesNotThrow) {
  V8TestingScope scope;
  v8::Local<v8::Object> array = EvalObject(scope, "[1]");

  DummyExceptionStateForTesting exception_state;
  ScriptIterator iterator = OpenSync(scope, array, exception_state);
  ASSERT_FALSE(iterator.IsNull());

  ScriptValue result = iterator.CloseSync(
      scope.GetScriptState(), v8::Local<v8::Value>(), exception_state);
  EXPECT_FALSE(exception_state.HadException());
  EXPECT_TRUE(result.IsEmpty());
}

TEST_F(ScriptIteratorTest, CloseSyncThrowsForNonObjectReturnResult) {
  V8TestingScope scope;
  v8::Local<v8::Object> iterable = EvalObject(scope, R"JS(
      ({ [Symbol.iterator]() {
           return { next() { return { value: 1, done: false }; },
                    return() { return 42; } };
         } }))JS");

  DummyExceptionStateForTesting exception_state;
  ScriptIterator iterator = OpenSync(scope, iterable, exception_state);
  ASSERT_FALSE(iterator.IsNull());

  iterator.CloseSync(scope.GetScriptState(), v8::Local<v8::Value>(),
                     exception_state);
  EXPECT_TRUE(exception_state.HadException());
  EXPECT_EQ(ESErrorType::kTypeError, exception_state.CodeAs<ESErrorType>());
}

TEST_F(ScriptIteratorTest, CloseSyncRethrowsWhenReturnThrows) {
  V8TestingScope scope;
  v8::Local<v8::Object> iterable = EvalObject(scope, R"JS(
      globalThis.theError = new Error('boom');
      ({ [Symbol.iterator]() {
           return { next() { return { value: 1, done: false }; },
                    return() { throw globalThis.theError; } };
         } }))JS");

  DummyExceptionStateForTesting exception_state;
  ScriptIterator iterator = OpenSync(scope, iterable, exception_state);
  ASSERT_FALSE(iterator.IsNull());

  v8::TryCatch try_catch(scope.GetIsolate());
  iterator.CloseSync(scope.GetScriptState(), v8::Local<v8::Value>(),
                     PassThroughException(scope.GetIsolate()));
  ASSERT_TRUE(try_catch.HasCaught());
  // The user's exception is rethrown untouched.
  EXPECT_TRUE(
      try_catch.Exception()->StrictEquals(GlobalValue(scope, "theError")));
}

TEST_F(ScriptIteratorTest, CloseAsyncWithoutReturnResolvesUndefined) {
  V8TestingScope scope;
  v8::Local<v8::Object> iterable = EvalObject(
      scope, "({ [Symbol.asyncIterator]() { return { next() {} }; } })");

  bool fulfilled = false;
  ScriptValue result = SettleClose(scope, iterable, &fulfilled);
  EXPECT_TRUE(fulfilled);
  EXPECT_TRUE(result.V8Value()->IsUndefined());
}

TEST_F(ScriptIteratorTest, CloseAsyncRejectsForNonCallableReturn) {
  V8TestingScope scope;
  v8::Local<v8::Object> iterable = EvalObject(
      scope,
      "({ [Symbol.asyncIterator]() { return { next() {}, return: 42 }; } })");

  bool fulfilled = true;
  ScriptValue result = SettleClose(scope, iterable, &fulfilled);
  EXPECT_FALSE(fulfilled);
  EXPECT_EQ("TypeError: return() function must be callable", ToString(result));
}

TEST_F(ScriptIteratorTest, CloseAsyncRejectsWhenReturnThrows) {
  V8TestingScope scope;
  v8::Local<v8::Object> iterable = EvalObject(scope, R"JS(
      globalThis.theError = new Error('boom');
      ({ [Symbol.asyncIterator]() {
           return { next() {}, return() { throw globalThis.theError; } };
         } }))JS");

  bool fulfilled = true;
  ScriptValue result = SettleClose(scope, iterable, &fulfilled);
  EXPECT_FALSE(fulfilled);
  EXPECT_TRUE(result.V8Value()->StrictEquals(GlobalValue(scope, "theError")));
}

TEST_F(ScriptIteratorTest, CloseAsyncRejectsForNonObjectReturnResult) {
  V8TestingScope scope;
  v8::Local<v8::Object> iterable = EvalObject(scope, R"JS(
      ({ [Symbol.asyncIterator]() {
           return { next() {}, return() { return Promise.resolve(42); } };
         } }))JS");

  bool fulfilled = true;
  ScriptValue result = SettleClose(scope, iterable, &fulfilled);
  EXPECT_FALSE(fulfilled);
  EXPECT_TRUE(result.V8Value()->IsNativeError());
}

TEST_F(ScriptIteratorTest, CloseAsyncPassesReasonToReturn) {
  V8TestingScope scope;
  v8::Local<v8::Object> iterable = EvalObject(scope, R"JS(
      globalThis.returnArgs = null;
      ({ [Symbol.asyncIterator]() {
           return { next() {},
                    return(...args) { globalThis.returnArgs = args; return {}; }
                  };
         } }))JS");

  v8::Local<v8::Value> reason = V8String(scope.GetIsolate(), "why");
  bool fulfilled = false;
  SettleClose(scope, iterable, &fulfilled, reason);
  EXPECT_TRUE(fulfilled);
  ExpectReturnCalledWith(scope, reason);
}

TEST_F(ScriptIteratorTest, CloseAsyncFromSyncForwardsToSyncReturn) {
  V8TestingScope scope;
  v8::Local<v8::Object> iterable = EvalObject(scope, R"JS(
      globalThis.returnArgs = null;
      ({ [Symbol.iterator]() {
           return { next() { return { value: 1, done: false }; },
                    return(...args) {
                      globalThis.returnArgs = args;
                      return { value: Promise.resolve('ignored'), done: true };
                    } };
         } }))JS");

  v8::Local<v8::Value> reason = V8String(scope.GetIsolate(), "why");
  bool fulfilled = false;
  ScriptValue result = SettleClose(scope, iterable, &fulfilled, reason);
  EXPECT_TRUE(fulfilled);
  EXPECT_TRUE(result.V8Value()->IsUndefined());
  ExpectReturnCalledWith(scope, reason);
}

TEST_F(ScriptIteratorTest, CloseAsyncFromSyncRejectsForNonObjectReturnResult) {
  V8TestingScope scope;
  v8::Local<v8::Object> iterable = EvalObject(scope, R"JS(
      ({ [Symbol.iterator]() {
           return { next() { return { value: 1, done: false }; },
                    return() { return 42; } };
         } }))JS");

  bool fulfilled = true;
  ScriptValue result = SettleClose(scope, iterable, &fulfilled);
  EXPECT_FALSE(fulfilled);
  EXPECT_EQ("TypeError: Expected return() to return an Object.",
            ToString(result));
}

TEST_F(ScriptIteratorTest, CloseAsyncFromSyncWithoutReturnResolvesUndefined) {
  V8TestingScope scope;
  v8::Local<v8::Object> array = EvalObject(scope, "[1]");

  bool fulfilled = false;
  ScriptValue result = SettleClose(scope, array, &fulfilled);
  EXPECT_TRUE(fulfilled);
  EXPECT_TRUE(result.V8Value()->IsUndefined());
}

void SetGlobalFunction(V8TestingScope& scope,
                       const char* name,
                       v8::FunctionCallback callback) {
  v8::Local<v8::Context> ctx = scope.GetContext();
  v8::Local<v8::Function> fn =
      v8::Function::New(ctx, callback).ToLocalChecked();
  ASSERT_TRUE(ctx->Global()
                  ->Set(ctx, V8String(scope.GetIsolate(), name), fn)
                  .FromMaybe(false));
}

// Wraps a C++ predicate returning a JS boolean so the stack-unwinding JS loop
// knows when to stop invoking the callback.
class PredicateFunction final : public ScriptFunction {
 public:
  explicit PredicateFunction(base::RepeatingCallback<bool()> callback)
      : callback_(std::move(callback)) {}

  ScriptValue Call(ScriptState* state, ScriptValue) override {
    return ScriptValue(state->GetIsolate(),
                       v8::Boolean::New(state->GetIsolate(), callback_.Run()));
  }

 private:
  base::RepeatingCallback<bool()> callback_;
};

TEST_F(ScriptIteratorTest, CloseAsyncFromSyncRejectsNearStackLimit) {
  V8TestingScope scope;
  v8::Isolate* isolate = scope.GetIsolate();
  v8::Local<v8::Context> ctx = scope.GetContext();
  // A JS return() consumes more JS stack than v8::Promise::Then(), so it would
  // overflow before reaching AsyncFromSyncIteratorContinuation(). Using a C++
  // callback lets return() succeed and pushes the overflow into
  // PerformPromiseThen(), while `return_calls` confirms return() actually ran
  // before the rejection.
  static int return_calls = 0;
  return_calls = 0;
  SetGlobalFunction(
      scope, "returnFn", [](const v8::FunctionCallbackInfo<v8::Value>& info) {
        ++return_calls;
        v8::Isolate* iso = info.GetIsolate();
        info.GetReturnValue().Set(bindings::ESCreateIterResultObject(
            ScriptState::ForCurrentRealm(iso), /*done=*/true,
            v8::Integer::New(iso, 1)));
      });
  ScriptIterator iterator = OpenAsAsyncSequence(
      scope,
      EvalObject(scope,
                 "({ [Symbol.iterator]() { return { next() {}, return: "
                 "returnFn }; } })"),
      scope.GetExceptionState());
  ASSERT_FALSE(iterator.IsNull());

  bool saw_post_return_range_error = false;
  bool saw_pending_success = false;
  // Invoked at each unwinding stack depth: verifies CloseAsync() never leaks a
  // pending exception or returns an empty promise. Returns false while still
  // hitting RangeError to keep unwinding, and true once CloseAsync() succeeds
  // (or fails unexpectedly) to stop the unwind loop.
  auto* trigger =
      MakeGarbageCollected<PredicateFunction>(base::BindLambdaForTesting([&]() {
        int before = return_calls;
        ScriptPromise<IDLUndefined> promise =
            iterator.CloseAsync(scope.GetScriptState(), TestExceptionContext());
        EXPECT_FALSE(isolate->HasPendingException());
        EXPECT_FALSE(promise.IsEmpty());
        if (promise.IsEmpty()) {
          return true;
        }
        v8::Local<v8::Promise> v8_promise = promise.V8Promise();
        if (v8_promise->State() == v8::Promise::kRejected) {
          promise.MarkAsHandled();
          v8::Local<v8::Value> reason = v8_promise->Result();
          EXPECT_TRUE(
              reason->IsObject() &&
              ToCoreString(isolate,
                           reason.As<v8::Object>()->GetConstructorName()) ==
                  "RangeError");
          saw_post_return_range_error |= return_calls > before;
          return false;
        }
        saw_pending_success = v8_promise->State() == v8::Promise::kPending;
        return true;
      }));
  ASSERT_TRUE(ctx->Global()
                  ->Set(ctx, V8String(isolate, "trigger"),
                        trigger->ToV8Function(scope.GetScriptState()))
                  .FromMaybe(false));

  // Recurse to the JS stack limit, then invoke trigger() on each unwinding
  // frame until enough stack is free for CloseAsync() to succeed.
  ASSERT_FALSE(v8::Script::Compile(ctx, V8String(isolate, R"JS(
      let done = false;
      (function step() {
        try {
          step();
        } catch {}
        if (!done) {
          done = trigger();
        }
      })();)JS"))
                   .ToLocalChecked()
                   ->Run(ctx)
                   .IsEmpty());

  // Confirm we exercised both the post-return() RangeError rejection at tight
  // stack depth and normal settlement once enough stack unwound.
  EXPECT_TRUE(saw_post_return_range_error);
  EXPECT_TRUE(saw_pending_success);
}

TEST_F(ScriptIteratorTest, AsyncFromSyncPreservesExecutionTermination) {
  V8TestingScope scope;
  v8::Isolate* isolate = scope.GetIsolate();
  SetGlobalFunction(scope, "terminate",
                    [](const v8::FunctionCallbackInfo<v8::Value>& info) {
                      info.GetIsolate()->TerminateExecution();
                    });

  // Yielding a thenable whose `then` getter calls terminate() and loops forces
  // V8 to terminate immediately inside resolver->Resolve() when reading `then`.
  ScriptIterator thenable_iter =
      OpenAsAsyncSequence(scope, EvalObject(scope, R"JS(
          ({ [Symbol.iterator]() {
               const t = { get then() { terminate(); while (true) {} } };
               return { next() { return { value: t, done: false }; },
                        return() { return { value: t, done: true }; } };
             } }))JS"),
                          scope.GetExceptionState());

  // Sync iterator that triggers termination directly inside return().
  ScriptIterator return_iter = OpenAsAsyncSequence(
      scope,
      EvalObject(scope,
                 "({ [Symbol.iterator]() { return { next() {}, return() { "
                 "terminate(); while (true) {} } }; } })"),
      scope.GetExceptionState());
  ASSERT_FALSE(thenable_iter.IsNull());
  ASSERT_FALSE(return_iter.IsNull());

  v8::TryCatch outer(isolate);
  auto close = [&](ScriptIterator& it) {
    return it.CloseAsync(scope.GetScriptState(), TestExceptionContext());
  };
  auto expect_terminated_and_reset = [&]() {
    EXPECT_TRUE(isolate->IsExecutionTerminating());
    EXPECT_TRUE(outer.HasTerminated());
    isolate->CancelTerminateExecution();
    outer.Reset();
  };

  // Next() terminating during value resolution must bail out before
  // ToV8Function() and preserve termination on the outer TryCatch.
  EXPECT_FALSE(thenable_iter.Next(scope.GetExecutionContext(),
                                  PassThroughException(isolate)));
  expect_terminated_and_reset();

  // CloseAsync() terminating during value resolution must return an empty
  // promise and preserve termination instead of rejecting with null.
  EXPECT_TRUE(close(thenable_iter).IsEmpty());
  // A repeat CloseAsync() while already terminating must return empty without
  // clearing termination or entering V8 APIs.
  EXPECT_TRUE(close(thenable_iter).IsEmpty());
  expect_terminated_and_reset();

  // CloseAsync() terminating inside return() itself must likewise return empty
  // while preserving termination on the outer TryCatch.
  EXPECT_TRUE(close(return_iter).IsEmpty());
  expect_terminated_and_reset();
}

}  // namespace

}  // namespace blink
