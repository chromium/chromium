// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"

#include <memory>

#include "base/run_loop.h"
#include "base/test/gtest_util.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/bindings/core/v8/script_function.h"
#include "third_party/blink/renderer/bindings/core/v8/script_value.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/core/dom/dom_exception.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/platform/bindings/dom_wrapper_world.h"
#include "third_party/blink/renderer/platform/bindings/exception_code.h"
#include "third_party/blink/renderer/platform/bindings/exception_context.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_forbidden_scope.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/bindings/v8_per_isolate_data.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/scheduler/public/thread.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/url_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "v8/include/v8.h"

namespace blink {

namespace {

class TestResolveFunction
    : public ThenCallable<IDLString, TestResolveFunction> {
 public:
  explicit TestResolveFunction(String* value) : value_(value) {}
  void React(ScriptState*, String value) { *value_ = value; }

 private:
  String* value_;
};

class TestRejectFunction : public ThenCallable<IDLAny, TestRejectFunction> {
 public:
  explicit TestRejectFunction(String* value) : value_(value) {}

  void React(ScriptState* script_state, ScriptValue value) {
    DCHECK(!value.IsEmpty());
    *value_ = ToCoreString(
        script_state->GetIsolate(),
        value.V8Value()->ToString(script_state->GetContext()).ToLocalChecked());
  }

 private:
  String* value_;
};

class ScriptPromiseResolverBaseTest : public testing::Test {
 public:
  ScriptPromiseResolverBaseTest()
      : page_holder_(std::make_unique<DummyPageHolder>()) {}

  ~ScriptPromiseResolverBaseTest() override {
    // Execute all pending microtasks
    PerformMicrotaskCheckpoint();
  }

  test::TaskEnvironment task_environment_;
  std::unique_ptr<DummyPageHolder> page_holder_;
  ScriptState* GetScriptState() const {
    return ToScriptStateForMainWorld(&page_holder_->GetFrame());
  }
  ExecutionContext* GetExecutionContext() const {
    return page_holder_->GetFrame().DomWindow();
  }
  v8::Isolate* GetIsolate() const { return GetScriptState()->GetIsolate(); }

  void PerformMicrotaskCheckpoint() {
    ScriptState::Scope scope(GetScriptState());
    GetScriptState()->GetContext()->GetMicrotaskQueue()->PerformCheckpoint(
        GetIsolate());
  }
};

using ScriptPromiseResolverBaseDeathTest = ScriptPromiseResolverBaseTest;

TEST_F(ScriptPromiseResolverBaseTest, construct) {
  ASSERT_FALSE(GetExecutionContext()->IsContextDestroyed());
  ScriptState::Scope scope(GetScriptState());
  MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(GetScriptState());
}

TEST_F(ScriptPromiseResolverBaseTest, resolve) {
  ScriptPromiseResolver<IDLString>* resolver = nullptr;
  ScriptPromise<IDLString> promise;
  {
    ScriptState::Scope scope(GetScriptState());
    resolver = MakeGarbageCollected<ScriptPromiseResolver<IDLString>>(
        GetScriptState());
    promise = resolver->Promise();
  }

  String on_fulfilled, on_rejected;
  ASSERT_FALSE(promise.IsEmpty());
  {
    ScriptState::Scope scope(GetScriptState());
    promise.Then(GetScriptState(),
                 MakeGarbageCollected<TestResolveFunction>(&on_fulfilled),
                 MakeGarbageCollected<TestRejectFunction>(&on_rejected));
  }

  EXPECT_EQ(String(), on_fulfilled);
  EXPECT_EQ(String(), on_rejected);

  PerformMicrotaskCheckpoint();

  EXPECT_EQ(String(), on_fulfilled);
  EXPECT_EQ(String(), on_rejected);

  resolver->Resolve("hello");

  {
    ScriptState::Scope scope(GetScriptState());
    EXPECT_FALSE(resolver->Promise().IsEmpty());
  }

  EXPECT_EQ(String(), on_fulfilled);
  EXPECT_EQ(String(), on_rejected);

  PerformMicrotaskCheckpoint();

  EXPECT_EQ("hello", on_fulfilled);
  EXPECT_EQ(String(), on_rejected);

  resolver->Resolve("bye");
  resolver->Reject("bye");
  PerformMicrotaskCheckpoint();

  EXPECT_EQ("hello", on_fulfilled);
  EXPECT_EQ(String(), on_rejected);
}

TEST_F(ScriptPromiseResolverBaseTest, reject) {
  ScriptPromiseResolver<IDLString>* resolver = nullptr;
  ScriptPromise<IDLString> promise;
  {
    ScriptState::Scope scope(GetScriptState());
    resolver = MakeGarbageCollected<ScriptPromiseResolver<IDLString>>(
        GetScriptState());
    promise = resolver->Promise();
  }

  String on_fulfilled, on_rejected;
  ASSERT_FALSE(promise.IsEmpty());
  {
    ScriptState::Scope scope(GetScriptState());
    promise.Then(GetScriptState(),
                 MakeGarbageCollected<TestResolveFunction>(&on_fulfilled),
                 MakeGarbageCollected<TestRejectFunction>(&on_rejected));
  }

  EXPECT_EQ(String(), on_fulfilled);
  EXPECT_EQ(String(), on_rejected);

  PerformMicrotaskCheckpoint();

  EXPECT_EQ(String(), on_fulfilled);
  EXPECT_EQ(String(), on_rejected);

  resolver->Reject("hello");

  {
    ScriptState::Scope scope(GetScriptState());
    EXPECT_FALSE(resolver->Promise().IsEmpty());
  }

  EXPECT_EQ(String(), on_fulfilled);
  EXPECT_EQ(String(), on_rejected);

  PerformMicrotaskCheckpoint();

  EXPECT_EQ(String(), on_fulfilled);
  EXPECT_EQ("hello", on_rejected);

  resolver->Resolve("bye");
  resolver->Reject("bye");
  PerformMicrotaskCheckpoint();

  EXPECT_EQ(String(), on_fulfilled);
  EXPECT_EQ("hello", on_rejected);
}

TEST_F(ScriptPromiseResolverBaseTest, stop) {
  ScriptPromiseResolver<IDLString>* resolver = nullptr;
  ScriptPromise<IDLString> promise;
  {
    ScriptState::Scope scope(GetScriptState());
    resolver = MakeGarbageCollected<ScriptPromiseResolver<IDLString>>(
        GetScriptState());
    promise = resolver->Promise();
  }

  String on_fulfilled, on_rejected;
  ASSERT_FALSE(promise.IsEmpty());
  {
    ScriptState::Scope scope(GetScriptState());
    promise.Then(GetScriptState(),
                 MakeGarbageCollected<TestResolveFunction>(&on_fulfilled),
                 MakeGarbageCollected<TestRejectFunction>(&on_rejected));
  }

  GetExecutionContext()->NotifyContextDestroyed();

  resolver->Resolve("hello");
  PerformMicrotaskCheckpoint();

  EXPECT_EQ(String(), on_fulfilled);
  EXPECT_EQ(String(), on_rejected);
}

TEST_F(ScriptPromiseResolverBaseTest, resolveUndefined) {
  ScriptPromiseResolver<IDLString>* resolver = nullptr;
  ScriptPromise<IDLString> promise;
  {
    ScriptState::Scope scope(GetScriptState());
    resolver = MakeGarbageCollected<ScriptPromiseResolver<IDLString>>(
        GetScriptState());
    promise = resolver->Promise();
  }

  String on_fulfilled, on_rejected;
  ASSERT_FALSE(promise.IsEmpty());
  {
    ScriptState::Scope scope(GetScriptState());
    promise.Then(GetScriptState(),
                 MakeGarbageCollected<TestResolveFunction>(&on_fulfilled),
                 MakeGarbageCollected<TestRejectFunction>(&on_rejected));
  }

  resolver->Resolve();
  PerformMicrotaskCheckpoint();

  EXPECT_EQ("undefined", on_fulfilled);
  EXPECT_EQ(String(), on_rejected);
}

TEST_F(ScriptPromiseResolverBaseTest, rejectUndefined) {
  ScriptPromiseResolver<IDLString>* resolver = nullptr;
  ScriptPromise<IDLString> promise;
  {
    ScriptState::Scope scope(GetScriptState());
    resolver = MakeGarbageCollected<ScriptPromiseResolver<IDLString>>(
        GetScriptState());
    promise = resolver->Promise();
  }

  String on_fulfilled, on_rejected;
  ASSERT_FALSE(promise.IsEmpty());
  {
    ScriptState::Scope scope(GetScriptState());
    promise.Then(GetScriptState(),
                 MakeGarbageCollected<TestResolveFunction>(&on_fulfilled),
                 MakeGarbageCollected<TestRejectFunction>(&on_rejected));
  }

  resolver->Reject();
  PerformMicrotaskCheckpoint();

  EXPECT_EQ(String(), on_fulfilled);
  EXPECT_EQ("undefined", on_rejected);
}

TEST_F(ScriptPromiseResolverBaseTest, OverrideScriptStateToCurrentContext) {
  frame_test_helpers::WebViewHelper web_view_helper;
  std::string base_url = "http://www.test.com/";
  url_test_helpers::RegisterMockedURLLoadFromBase(
      WebString::FromUtf8(base_url), test::CoreTestDataPath(),
      WebString("single_iframe.html"));
  url_test_helpers::RegisterMockedURLLoadFromBase(
      WebString::FromUtf8(base_url), test::CoreTestDataPath(),
      WebString("visible_iframe.html"));
  WebViewImpl* web_view_impl =
      web_view_helper.InitializeAndLoad(base_url + "single_iframe.html");

  LocalFrame* main_frame = web_view_impl->MainFrameImpl()->GetFrame();
  LocalFrame* iframe = To<LocalFrame>(main_frame->Tree().FirstChild());
  ScriptState* main_script_state = ToScriptStateForMainWorld(main_frame);
  ScriptState* iframe_script_state = ToScriptStateForMainWorld(iframe);

  ScriptPromiseResolver<IDLString>* resolver = nullptr;
  ScriptPromise<IDLString> promise;
  {
    ScriptState::Scope scope(main_script_state);
    resolver = MakeGarbageCollected<ScriptPromiseResolver<IDLString>>(
        main_script_state);
    promise = resolver->Promise();
  }

  String on_fulfilled, on_rejected;
  ASSERT_FALSE(promise.IsEmpty());
  {
    ScriptState::Scope scope(main_script_state);
    promise.Then(main_script_state,
                 MakeGarbageCollected<TestResolveFunction>(&on_fulfilled),
                 MakeGarbageCollected<TestRejectFunction>(&on_rejected));
  }

  {
    ScriptState::Scope scope(iframe_script_state);
    iframe->DomWindow()->NotifyContextDestroyed();
    resolver->ResolveOverridingToCurrentContext("hello");
  }
  PerformMicrotaskCheckpoint();

  EXPECT_EQ(String(), on_fulfilled);
  EXPECT_EQ(String(), on_rejected);
}

TEST_F(ScriptPromiseResolverBaseTest, ExceptionStateRecordsLastException) {
  ScriptState* script_state = GetScriptState();
  v8::Isolate* isolate = script_state->GetIsolate();
  ScriptState::Scope scope(script_state);

  auto* isolate_data = V8PerIsolateData::From(isolate);
  ASSERT_TRUE(isolate_data);

  const V8PerIsolateData::LastExceptionInfo& orig_exception =
      isolate_data->GetLastExceptionInfo();
  EXPECT_EQ(orig_exception.context_type, v8::ExceptionContext::kUnknown);
  EXPECT_EQ(orig_exception.code, 0);
  EXPECT_EQ(orig_exception.interface_name, String());
  EXPECT_EQ(orig_exception.property_name, String());

  v8::TryCatch try_catch(isolate);
  ExceptionContext context(v8::ExceptionContext::kOperation, "TestInterface",
                           "testMethod");
  {
    ExceptionState exception_state(isolate, context);
    exception_state.ThrowDOMException(DOMExceptionCode::kInvalidStateError,
                                      "test error message");
  }

  const V8PerIsolateData::LastExceptionInfo& last_exception =
      isolate_data->GetLastExceptionInfo();
  EXPECT_EQ(last_exception.context_type, v8::ExceptionContext::kOperation);
  EXPECT_EQ(last_exception.code,
            ToExceptionCode(DOMExceptionCode::kInvalidStateError));
  EXPECT_EQ(last_exception.interface_name, "TestInterface");
  EXPECT_EQ(last_exception.property_name, "testMethod");

  try_catch.Reset();

  // LastExceptionInfo should outlive the try/catch block.
  EXPECT_EQ(isolate_data->GetLastExceptionInfo(), last_exception);
}

TEST_F(ScriptPromiseResolverBaseTest, AssertNoPendingException_NoException) {
  ScriptState* script_state = GetScriptState();
  v8::Isolate* isolate = script_state->GetIsolate();
  ScriptState::Scope scope(script_state);

  // AssertNoPendingException should not crash when there is no exception.
  ExceptionState::AssertNoPendingException(isolate);
}

TEST_F(ScriptPromiseResolverBaseTest,
       AssertNoPendingException_ClearedException) {
  ScriptState* script_state = GetScriptState();
  v8::Isolate* isolate = script_state->GetIsolate();
  ScriptState::Scope scope(script_state);

  {
    v8::TryCatch try_catch(isolate);
    ExceptionContext context(v8::ExceptionContext::kOperation, "TestInterface",
                             "testMethod");
    {
      ExceptionState exception_state(isolate, context);
      exception_state.ThrowDOMException(DOMExceptionCode::kInvalidStateError,
                                        "test error message");
    }
  }

  // AssertNoPendingException should not crash when the exception was cleared.
  ExceptionState::AssertNoPendingException(isolate);
}

TEST_F(ScriptPromiseResolverBaseDeathTest,
       AssertNoPendingException_PendingException) {
  ScriptState* script_state = GetScriptState();
  v8::Isolate* isolate = script_state->GetIsolate();
  ScriptState::Scope scope(script_state);

  v8::TryCatch try_catch(isolate);
  ExceptionContext context(v8::ExceptionContext::kOperation, "TestInterface",
                           "testMethod");
  {
    ExceptionState exception_state(isolate, context);
    exception_state.ThrowDOMException(DOMExceptionCode::kInvalidStateError,
                                      "test error message");
  }

  EXPECT_CHECK_DEATH_WITH(ExceptionState::AssertNoPendingException(isolate),
                          "TestInterface:testMethod");
}

TEST_F(ScriptPromiseResolverBaseTest,
       CrossWorldRejectDetachingContextDoesNotCrash) {
  auto target_page = std::make_unique<DummyPageHolder>();
  ScriptState* main_state = ToScriptStateForMainWorld(&target_page->GetFrame());
  v8::Isolate* isolate = main_state->GetIsolate();
  ScriptState* isolated_state =
      ToScriptState(&target_page->GetFrame(),
                    *DOMWrapperWorld::EnsureIsolatedWorld(isolate, 1));

  std::optional<ScriptValue> reason_value;
  {
    ScriptState::Scope main_scope(main_state);
    v8::Local<v8::Context> main_ctx = main_state->GetContext();
    v8::Local<v8::Function> getter =
        v8::FunctionTemplate::New(
            isolate,
            [](const v8::FunctionCallbackInfo<v8::Value>& info) {
              static_cast<std::unique_ptr<DummyPageHolder>*>(
                  info.Data().As<v8::External>()->Value(
                      v8::kExternalPointerTypeTagDefault))
                  ->reset();
              info.GetReturnValue().Set(1);
            },
            v8::External::New(isolate, &target_page,
                              v8::kExternalPointerTypeTagDefault))
            ->GetFunction(main_ctx)
            .ToLocalChecked();
    v8::Local<v8::Object> obj = v8::Object::New(isolate);
    obj->SetAccessorProperty(V8String(isolate, "detachSelf"), getter, {},
                             v8::None);
    reason_value.emplace(isolate, obj);
  }

  ScriptState::Scope isolated_scope(isolated_state);
  auto* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<IDLAny>>(isolated_state);
  resolver->Reject(std::move(*reason_value));
  EXPECT_FALSE(target_page);
  EXPECT_FALSE(isolated_state->ContextIsValid());
}

TEST_F(ScriptPromiseResolverBaseTest, RejectWithExceptionOnDetachedContext) {
  auto target_page = std::make_unique<DummyPageHolder>();
  ScriptState* script_state =
      ToScriptStateForMainWorld(&target_page->GetFrame());

  Persistent<ScriptPromiseResolver<IDLUndefined>> dom_resolver;
  Persistent<ScriptPromiseResolver<IDLUndefined>> security_resolver;
  Persistent<ScriptPromiseResolver<IDLUndefined>> type_resolver;
  Persistent<ScriptPromiseResolver<IDLUndefined>> range_resolver;
  {
    ScriptState::Scope scope(script_state);
    dom_resolver =
        MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(script_state);
    security_resolver =
        MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(script_state);
    type_resolver =
        MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(script_state);
    range_resolver =
        MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(script_state);
    dom_resolver->Promise();
    security_resolver->Promise();
    type_resolver->Promise();
    range_resolver->Promise();
  }

  target_page.reset();
  ASSERT_FALSE(script_state->ContextIsValid());

  dom_resolver->RejectWithDOMException(DOMExceptionCode::kAbortError, "abort");
  security_resolver->RejectWithSecurityError("sanitized", "unsanitized");
  type_resolver->RejectWithTypeError("type error");
  range_resolver->RejectWithRangeError("range error");
}

TEST_F(ScriptPromiseResolverBaseTest,
       RejectWithExceptionOnDestroyedExecutionContext) {
  v8::HandleScope handle_scope(GetIsolate());
  ScriptPromiseResolver<IDLUndefined>* dom_resolver = nullptr;
  ScriptPromiseResolver<IDLUndefined>* security_resolver = nullptr;
  ScriptPromiseResolver<IDLUndefined>* type_resolver = nullptr;
  ScriptPromiseResolver<IDLUndefined>* range_resolver = nullptr;
  {
    ScriptState::Scope scope(GetScriptState());
    dom_resolver = MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(
        GetScriptState());
    security_resolver =
        MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(
            GetScriptState());
    type_resolver = MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(
        GetScriptState());
    range_resolver = MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(
        GetScriptState());
    dom_resolver->Promise();
    security_resolver->Promise();
    type_resolver->Promise();
    range_resolver->Promise();
  }

  GetExecutionContext()->NotifyContextDestroyed();

  dom_resolver->RejectWithDOMException(DOMExceptionCode::kAbortError, "abort");
  security_resolver->RejectWithSecurityError("sanitized", "unsanitized");
  type_resolver->RejectWithTypeError("type error");
  range_resolver->RejectWithRangeError("range error");

  EXPECT_EQ(dom_resolver->V8Promise()->State(), v8::Promise::kPending);
  EXPECT_EQ(security_resolver->V8Promise()->State(), v8::Promise::kPending);
  EXPECT_EQ(type_resolver->V8Promise()->State(), v8::Promise::kPending);
  EXPECT_EQ(range_resolver->V8Promise()->State(), v8::Promise::kPending);
}

TEST_F(ScriptPromiseResolverBaseTest,
       CrossWorldRejectTerminatingExecutionDoesNotCrash) {
  auto target_page = std::make_unique<DummyPageHolder>();
  ScriptState* main_state = ToScriptStateForMainWorld(&target_page->GetFrame());
  v8::Isolate* isolate = main_state->GetIsolate();
  ScriptState* isolated_state =
      ToScriptState(&target_page->GetFrame(),
                    *DOMWrapperWorld::EnsureIsolatedWorld(isolate, 1));

  {
    v8::HandleScope handle_scope(isolate);
    std::optional<ScriptValue> reason_value;
    bool unreachable_called = false;
    {
      ScriptState::Scope main_scope(main_state);
      V8DoNotRunMicrotasksScope microtasks_scope(main_state);
      v8::Local<v8::Context> main_ctx = main_state->GetContext();
      v8::Local<v8::Function> terminate_fn =
          v8::FunctionTemplate::New(
              isolate,
              [](const v8::FunctionCallbackInfo<v8::Value>& info) {
                info.GetIsolate()->TerminateExecution();
              })
              ->GetFunction(main_ctx)
              .ToLocalChecked();
      v8::Local<v8::Function> mark_unreachable =
          v8::FunctionTemplate::New(
              isolate,
              [](const v8::FunctionCallbackInfo<v8::Value>& info) {
                *static_cast<bool*>(info.Data().As<v8::External>()->Value(
                    v8::kExternalPointerTypeTagDefault)) = true;
              },
              v8::External::New(isolate, &unreachable_called,
                                v8::kExternalPointerTypeTagDefault))
              ->GetFunction(main_ctx)
              .ToLocalChecked();
      // Invoke another JS function after TerminateExecution() so V8 converts
      // the pending stack-guard interrupt into a termination exception while
      // still inside the getter during serialization.
      v8::Local<v8::Function> make_obj =
          v8::Script::Compile(main_ctx,
                              V8String(isolate,
                                       "(terminate, markUnreachable) => ({\n"
                                       "  get terminateSelf() {\n"
                                       "    terminate();\n"
                                       "    (() => {})();\n"
                                       "    markUnreachable();\n"
                                       "  },\n"
                                       "  get afterTerminate() {\n"
                                       "    markUnreachable();\n"
                                       "  },\n"
                                       "})"))
              .ToLocalChecked()
              ->Run(main_ctx)
              .ToLocalChecked()
              .As<v8::Function>();
      v8::Local<v8::Value> args[] = {terminate_fn, mark_unreachable};
      v8::Local<v8::Value> obj =
          make_obj->Call(main_ctx, v8::Undefined(isolate), 2, args)
              .ToLocalChecked();
      reason_value.emplace(isolate, obj);
    }

    ScriptPromiseResolver<IDLAny>* resolver = nullptr;
    {
      ScriptState::Scope isolated_scope(isolated_state);
      resolver =
          MakeGarbageCollected<ScriptPromiseResolver<IDLAny>>(isolated_state);
      resolver->Promise();
    }

    v8::TryCatch outer_try_catch(isolate);
    resolver->Reject(std::move(*reason_value));
    EXPECT_FALSE(unreachable_called);
    EXPECT_TRUE(isolate->IsExecutionTerminating());
    EXPECT_TRUE(outer_try_catch.HasTerminated());

    isolate->CancelTerminateExecution();
    outer_try_catch.Reset();
    PerformMicrotaskCheckpoint();
    test::RunPendingTasks();

    EXPECT_EQ(resolver->V8Promise()->State(), v8::Promise::kPending);
  }

  ASSERT_FALSE(target_page->GetFrame().DomWindow()->IsContextDestroyed());
  ThreadState::Current()->CollectAllGarbageForTesting(
      ThreadState::StackState::kNoHeapPointers);
}

TEST_F(ScriptPromiseResolverBaseTest, RejectWithExceptionWhileTerminating) {
  test::RunPendingTasks();
  ScriptState* script_state = GetScriptState();
  v8::Isolate* isolate = GetIsolate();

  {
    v8::HandleScope handle_scope(isolate);
    ScriptPromiseResolver<IDLUndefined>* dom_resolver = nullptr;
    ScriptPromiseResolver<IDLUndefined>* security_resolver = nullptr;
    ScriptPromiseResolver<IDLUndefined>* type_resolver = nullptr;
    ScriptPromiseResolver<IDLUndefined>* range_resolver = nullptr;
    ScriptPromiseResolver<IDLUndefined>* reject_resolver = nullptr;
    ScriptPromiseResolver<IDLString>* resolve_resolver = nullptr;
    ScriptPromiseResolver<IDLString>* deferred_resolver = nullptr;
    ScriptPromiseResolver<IDLUndefined>* post_promise_resolver = nullptr;

    {
      ScriptState::Scope scope(script_state);
      dom_resolver = MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(
          script_state);
      security_resolver =
          MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(
              script_state);
      type_resolver = MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(
          script_state);
      range_resolver =
          MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(
              script_state);
      reject_resolver =
          MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(
              script_state);
      resolve_resolver =
          MakeGarbageCollected<ScriptPromiseResolver<IDLString>>(script_state);
      deferred_resolver =
          MakeGarbageCollected<ScriptPromiseResolver<IDLString>>(script_state);
      post_promise_resolver =
          MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(
              script_state);

      dom_resolver->Promise();
      security_resolver->Promise();
      type_resolver->Promise();
      range_resolver->Promise();
      reject_resolver->Promise();
      resolve_resolver->Promise();
      deferred_resolver->Promise();

      {
        ScriptForbiddenScope forbidden_scope;
        deferred_resolver->Resolve("deferred");
      }
    }

    v8::TryCatch outer_try_catch(isolate);
    {
      ScriptState::Scope scope(script_state);
      V8DoNotRunMicrotasksScope microtasks_scope(script_state);
      v8::Local<v8::Context> context = script_state->GetContext();
      v8::Local<v8::Script> script =
          v8::Script::Compile(context, V8String(isolate, "(function() {})"))
              .ToLocalChecked();
      v8::Local<v8::Function> noop =
          script->Run(context).ToLocalChecked().As<v8::Function>();

      isolate->TerminateExecution();
      EXPECT_TRUE(
          noop->Call(context, v8::Undefined(isolate), 0, nullptr).IsEmpty());
    }
    ASSERT_TRUE(isolate->IsExecutionTerminating());

    // Call without an active ScriptState::Scope to verify each method bails
    // out before entering V8 or creating exceptions.
    dom_resolver->RejectWithDOMException(DOMExceptionCode::kAbortError,
                                         "abort");
    security_resolver->RejectWithSecurityError("sanitized", "unsanitized");
    type_resolver->RejectWithTypeError("type error");
    range_resolver->RejectWithRangeError("range error");
    reject_resolver->Reject("rejected");
    resolve_resolver->Resolve("resolved");
    post_promise_resolver->RejectWithDOMException(DOMExceptionCode::kAbortError,
                                                  "abort");
    EXPECT_FALSE(post_promise_resolver->Promise().IsEmpty());

    EXPECT_TRUE(isolate->IsExecutionTerminating());
    EXPECT_TRUE(outer_try_catch.HasTerminated());

    // Runs ResolveOrRejectDeferred() for `deferred_resolver` while execution
    // is terminating.
    test::RunPendingTasks();

    EXPECT_TRUE(outer_try_catch.HasTerminated());
    isolate->CancelTerminateExecution();
    outer_try_catch.Reset();
    PerformMicrotaskCheckpoint();
    test::RunPendingTasks();

    EXPECT_EQ(dom_resolver->V8Promise()->State(), v8::Promise::kPending);
    EXPECT_EQ(security_resolver->V8Promise()->State(), v8::Promise::kPending);
    EXPECT_EQ(type_resolver->V8Promise()->State(), v8::Promise::kPending);
    EXPECT_EQ(range_resolver->V8Promise()->State(), v8::Promise::kPending);
    EXPECT_EQ(reject_resolver->V8Promise()->State(), v8::Promise::kPending);
    EXPECT_EQ(resolve_resolver->V8Promise()->State(), v8::Promise::kPending);
    EXPECT_EQ(deferred_resolver->V8Promise()->State(), v8::Promise::kPending);
    EXPECT_EQ(post_promise_resolver->V8Promise()->State(),
              v8::Promise::kPending);
  }

  // Verify that GCing the resolvers while ExecutionContext is still alive does
  // not trigger the detach DCHECK in ScriptPromiseResolverBase::Dispose().
  ASSERT_FALSE(GetExecutionContext()->IsContextDestroyed());
  ThreadState::Current()->CollectAllGarbageForTesting(
      ThreadState::StackState::kNoHeapPointers);
}

}  // namespace

}  // namespace blink
