// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Tests for PaymentRequest::OnUpdatePaymentDetails() when updateWith() runs in
// a different world from show()/retry() (e.g. page vs. extension content
// script).

#include <cstdint>
#include <memory>

#include "base/test/scoped_feature_list.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/payments/payment_request.mojom-blink.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_tester.h"
#include "third_party/blink/renderer/bindings/core/v8/script_value.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_microtasks_scope.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_payment_details_modifier.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_payment_details_update.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_payment_response.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_payment_validation_errors.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/modules/payments/payment_request.h"
#include "third_party/blink/renderer/modules/payments/payment_request_update_event.h"
#include "third_party/blink/renderer/modules/payments/payment_response.h"
#include "third_party/blink/renderer/modules/payments/payment_test_helper.h"
#include "third_party/blink/renderer/platform/bindings/dom_wrapper_world.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/bindings/v8_binding.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"
#include "third_party/blink/renderer/platform/wtf/text/string_view.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "v8/include/v8.h"

namespace blink {
namespace {

using payments::mojom::blink::PaymentRequestClient;

ScriptState* CreateIsolatedWorldScriptState(LocalFrame& frame) {
  static constexpr int32_t kIsolatedWorldId = 1;
  v8::Isolate* isolate = ToIsolate(&frame);
  DOMWrapperWorld* isolated_world =
      DOMWrapperWorld::EnsureIsolatedWorld(isolate, kIsolatedWorldId);
  // Force window proxy initialization so ToScriptState() returns a valid
  // ScriptState.
  frame.GetWindowProxy(*isolated_world);
  return ToScriptState(&frame, *isolated_world);
}

v8::Local<v8::Value> EvalInScriptState(ScriptState* script_state,
                                       const StringView& source) {
  ScriptState::EscapableScope scope(script_state);
  v8::Isolate* isolate = script_state->GetIsolate();
  v8::Local<v8::Context> context = script_state->GetContext();
  v8::Local<v8::Script> script =
      v8::Script::Compile(context, V8String(isolate, source)).ToLocalChecked();
  return scope.Escape(script->Run(context).ToLocalChecked());
}

// Returns success iff `value` is a TypeError created in `script_state`'s world
// whose constructor and prototype belong to that world and whose own properties
// hold only primitive values (preventing foreign objects from leaking via e.g.
// `cause`).
testing::AssertionResult IsTypeErrorFromWorld(v8::Local<v8::Value> value,
                                              ScriptState* script_state) {
  if (value.IsEmpty()) {
    return testing::AssertionFailure() << "value is empty";
  }
  if (!value->IsObject()) {
    return testing::AssertionFailure() << "value is not an object";
  }

  v8::Isolate* isolate = script_state->GetIsolate();
  v8::Local<v8::Object> object = value.As<v8::Object>();
  v8::Local<v8::Context> creation_context;
  if (!object->GetCreationContext(isolate).ToLocal(&creation_context)) {
    return testing::AssertionFailure() << "value has no creation context";
  }

  ScriptState::Scope scope(script_state);
  v8::Local<v8::Context> expected_context = script_state->GetContext();
  if (creation_context != expected_context) {
    return testing::AssertionFailure()
           << "value creation context does not match expected world";
  }

  v8::Local<v8::Object> type_error =
      EvalInScriptState(script_state, "TypeError").As<v8::Object>();
  if (!value->InstanceOf(expected_context, type_error).FromMaybe(false)) {
    return testing::AssertionFailure()
           << "value is not an instance of expected world's TypeError";
  }

  v8::Local<v8::Value> type_error_proto =
      EvalInScriptState(script_state, "TypeError.prototype");
  if (!object->GetPrototype()->StrictEquals(type_error_proto)) {
    return testing::AssertionFailure()
           << "value prototype does not match expected world's "
              "TypeError.prototype";
  }

  v8::Local<v8::Array> own_keys;
  if (!object->GetOwnPropertyNames(expected_context, v8::ALL_PROPERTIES)
           .ToLocal(&own_keys)) {
    return testing::AssertionFailure()
           << "failed to enumerate own properties on TypeError";
  }
  for (uint32_t i = 0; i < own_keys->Length(); ++i) {
    v8::Local<v8::Value> key;
    v8::Local<v8::Value> prop_value;
    if (!own_keys->Get(expected_context, i).ToLocal(&key) ||
        !object->Get(expected_context, key).ToLocal(&prop_value)) {
      return testing::AssertionFailure()
             << "failed to read own property on TypeError";
    }
    if (prop_value->IsObject()) {
      return testing::AssertionFailure()
             << "TypeError own property holds a non-primitive object";
    }
  }

  return testing::AssertionSuccess()
         << "value is a TypeError from the given world";
}

// Event listener that responds to PaymentRequestUpdateEvent by calling
// updateWith() in `script_state_`, and exposes the underlying promise resolver
// so that tests can settle the update promise on demand.
class UpdateWithListener final : public NativeEventListener {
 public:
  explicit UpdateWithListener(ScriptState* script_state)
      : script_state_(script_state) {}

  ScriptPromiseResolver<PaymentDetailsUpdate>* Resolver() { return resolver_; }

  // NativeEventListener:
  void Invoke(ExecutionContext*, Event* event) override {
    ScriptState::Scope scope(script_state_);
    resolver_ =
        MakeGarbageCollected<ScriptPromiseResolver<PaymentDetailsUpdate>>(
            script_state_);
    static_cast<PaymentRequestUpdateEvent*>(event)->updateWith(
        script_state_, resolver_->Promise(), ASSERT_NO_EXCEPTION);
  }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(script_state_);
    visitor->Trace(resolver_);
    NativeEventListener::Trace(visitor);
  }

 private:
  Member<ScriptState> script_state_;
  Member<ScriptPromiseResolver<PaymentDetailsUpdate>> resolver_;
};

PaymentDetailsUpdate* BuildNegativeTotalUpdate() {
  return BuildPaymentDetailsUpdateForTest(kPaymentTestDetailTotal,
                                          kPaymentTestDataValue,
                                          kPaymentTestOverwriteValue, "-1.00");
}

PaymentDetailsUpdate* BuildModifierDataUpdate(v8::Isolate* isolate,
                                              const String& supported_method,
                                              v8::Local<v8::Object> data) {
  PaymentDetailsModifier* modifier = PaymentDetailsModifier::Create();
  modifier->setSupportedMethod(supported_method);
  modifier->setData(ScriptObject(isolate, data));
  PaymentDetailsUpdate* update = PaymentDetailsUpdate::Create();
  update->setModifiers({modifier});
  return update;
}

void SimulateShippingAddressChange(PaymentRequest* request) {
  static_cast<PaymentRequestClient*>(request)->OnShippingAddressChange(
      BuildPaymentAddressForTest());
}

// Verifies that an updateWith() call in an isolated world can cause the show()
// promise from the main world to be rejected, but with a main world error that
// does not leak any V8 objects cross-world.
TEST(PaymentRequestCrossWorldTest,
     UpdateFromIsolatedWorldRejectsWithMainWorldTypeError) {
  test::TaskEnvironment task_environment;
  PaymentRequestV8TestingScope scope;
  ScriptState* main_script_state = scope.GetScriptState();
  ScriptState* isolated_script_state =
      CreateIsolatedWorldScriptState(scope.GetFrame());
  ASSERT_TRUE(isolated_script_state);

  // Create a PaymentRequest in the main world, and register a listener to it in
  // the isolated world.
  PaymentRequest* request = PaymentRequest::Create(
      scope.GetExecutionContext(), BuildPaymentMethodDataForTest(),
      BuildPaymentDetailsInitForTest(), ASSERT_NO_EXCEPTION);
  auto* listener =
      MakeGarbageCollected<UpdateWithListener>(isolated_script_state);
  request->addEventListener(event_type_names::kShippingaddresschange, listener);

  // Trigger show() in the main world, and then cause a shipping address change
  // (which will invoke the listener).
  ScriptPromiseTester show_tester(
      main_script_state, request->show(main_script_state, ASSERT_NO_EXCEPTION));
  SimulateShippingAddressChange(request);
  ASSERT_TRUE(listener->Resolver());

  // Switch into the isolated world scope and resolve the updateWith promise
  // with an invalid update (negative total).
  {
    ScriptState::Scope isolated_scope(isolated_script_state);
    listener->Resolver()->Resolve(BuildNegativeTotalUpdate());
  }
  scope.PerformMicrotaskCheckpoint();

  // The show() promise in the main world should have been rejected, with a
  // TypeError belonging to that world.
  EXPECT_TRUE(show_tester.IsRejected());
  v8::Local<v8::Value> reason = show_tester.Value().V8Value();
  EXPECT_TRUE(IsTypeErrorFromWorld(reason, main_script_state));
  EXPECT_FALSE(IsTypeErrorFromWorld(reason, isolated_script_state));
  EXPECT_EQ("TypeError: Invalid payment details update.",
            show_tester.ValueAsString());
}

// Verifies the kill switch restores the pre-fix behavior of rejecting with the
// isolated world's exception. Remove this test when removing
// kPaymentRequestIsolateCrossWorldUpdateErrors.
TEST(
    PaymentRequestCrossWorldTest,
    UpdateFromIsolatedWorldRejectsWithIsolatedWorldErrorWhenKillSwitchDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      kPaymentRequestIsolateCrossWorldUpdateErrors);

  test::TaskEnvironment task_environment;
  PaymentRequestV8TestingScope scope;
  ScriptState* main_script_state = scope.GetScriptState();
  ScriptState* isolated_script_state =
      CreateIsolatedWorldScriptState(scope.GetFrame());
  ASSERT_TRUE(isolated_script_state);

  PaymentRequest* request = PaymentRequest::Create(
      scope.GetExecutionContext(), BuildPaymentMethodDataForTest(),
      BuildPaymentDetailsInitForTest(), ASSERT_NO_EXCEPTION);
  auto* listener =
      MakeGarbageCollected<UpdateWithListener>(isolated_script_state);
  request->addEventListener(event_type_names::kShippingaddresschange, listener);

  // Inspect the V8 promise directly rather than via ScriptPromiseTester, as
  // ScriptPromiseTester's ScriptFunction handler wraps the rejection reason in
  // a WorldSafeV8Reference that would CHECK fail on the cross-world object.
  v8::Local<v8::Promise> show_promise =
      request->show(main_script_state, ASSERT_NO_EXCEPTION).V8Promise();
  show_promise->MarkAsHandled();
  SimulateShippingAddressChange(request);
  ASSERT_TRUE(listener->Resolver());

  {
    ScriptState::Scope isolated_scope(isolated_script_state);
    listener->Resolver()->Resolve(BuildNegativeTotalUpdate());
  }
  scope.PerformMicrotaskCheckpoint();

  ASSERT_EQ(v8::Promise::kRejected, show_promise->State());
  v8::Local<v8::Value> reason = show_promise->Result();
  EXPECT_TRUE(IsTypeErrorFromWorld(reason, isolated_script_state));
  EXPECT_FALSE(IsTypeErrorFromWorld(reason, main_script_state));
  EXPECT_EQ(
      "TypeError: Failed to construct 'PaymentDetailsUpdate': Total amount "
      "value should be non-negative",
      ToCoreString(
          scope.GetIsolate(),
          reason->ToString(main_script_state->GetContext()).ToLocalChecked()));
}

// Inverse of UpdateFromIsolatedWorldRejectsWithMainWorldTypeError; call show()
// from the isolated world, and have a listener on the main world (that
// originally created the Payment Request).
TEST(PaymentRequestCrossWorldTest,
     UpdateFromMainWorldRejectsWithIsolatedWorldTypeError) {
  test::TaskEnvironment task_environment;
  PaymentRequestV8TestingScope scope;
  ScriptState* main_script_state = scope.GetScriptState();
  ScriptState* isolated_script_state =
      CreateIsolatedWorldScriptState(scope.GetFrame());
  ASSERT_TRUE(isolated_script_state);

  // Create a PaymentRequest in the main world, and register a listener to it in
  // the main world as well.
  PaymentRequest* request = PaymentRequest::Create(
      scope.GetExecutionContext(), BuildPaymentMethodDataForTest(),
      BuildPaymentDetailsInitForTest(), ASSERT_NO_EXCEPTION);
  auto* listener = MakeGarbageCollected<UpdateWithListener>(main_script_state);
  request->addEventListener(event_type_names::kShippingaddresschange, listener);

  // Enter the isolated world as the show() caller's world for the remainder of
  // the test (the testing scope defaults to the main world).
  ScriptState::Scope isolated_scope(isolated_script_state);
  ScriptPromiseTester show_tester(
      isolated_script_state,
      request->show(isolated_script_state, ASSERT_NO_EXCEPTION));
  SimulateShippingAddressChange(request);
  ASSERT_TRUE(listener->Resolver());

  // Switch back to the main world to resolve the updateWith promise with an
  // invalid update (negative total).
  {
    ScriptState::Scope main_scope(main_script_state);
    listener->Resolver()->Resolve(BuildNegativeTotalUpdate());
  }
  scope.PerformMicrotaskCheckpoint();

  // The show() promise in the isolated world should have been rejected, with a
  // TypeError belonging to that world.
  EXPECT_TRUE(show_tester.IsRejected());
  v8::Local<v8::Value> reason = show_tester.Value().V8Value();
  EXPECT_TRUE(IsTypeErrorFromWorld(reason, isolated_script_state));
  EXPECT_FALSE(IsTypeErrorFromWorld(reason, main_script_state));
  EXPECT_EQ("TypeError: Invalid payment details update.",
            show_tester.ValueAsString());
}

// Verifies that same-world updateWith() failures are unaffected and still
// reject with the specific validation error message.
TEST(PaymentRequestCrossWorldTest,
     UpdateFromSameWorldRejectsWithDetailedValidationError) {
  test::TaskEnvironment task_environment;
  PaymentRequestV8TestingScope scope;
  ScriptState* main_script_state = scope.GetScriptState();

  PaymentRequest* request = PaymentRequest::Create(
      scope.GetExecutionContext(), BuildPaymentMethodDataForTest(),
      BuildPaymentDetailsInitForTest(), ASSERT_NO_EXCEPTION);
  auto* listener = MakeGarbageCollected<UpdateWithListener>(main_script_state);
  request->addEventListener(event_type_names::kShippingaddresschange, listener);

  ScriptPromiseTester show_tester(
      main_script_state, request->show(main_script_state, ASSERT_NO_EXCEPTION));
  SimulateShippingAddressChange(request);
  ASSERT_TRUE(listener->Resolver());

  listener->Resolver()->Resolve(BuildNegativeTotalUpdate());
  scope.PerformMicrotaskCheckpoint();

  EXPECT_TRUE(show_tester.IsRejected());
  EXPECT_TRUE(
      IsTypeErrorFromWorld(show_tester.Value().V8Value(), main_script_state));
  EXPECT_EQ(
      "TypeError: Failed to construct 'PaymentDetailsUpdate': Total amount "
      "value should be non-negative",
      show_tester.ValueAsString());
}

// Verifies that a cross-world updateWith() failure during
// PaymentResponse.retry() (rather than PaymentRequest.show()) also rejects
// the main-world retry() promise with a main-world TypeError.
TEST(PaymentRequestCrossWorldTest,
     RetryUpdateFromIsolatedWorldRejectsWithMainWorldTypeError) {
  test::TaskEnvironment task_environment;
  PaymentRequestV8TestingScope scope;
  ScriptState* main_script_state = scope.GetScriptState();
  ScriptState* isolated_script_state =
      CreateIsolatedWorldScriptState(scope.GetFrame());
  ASSERT_TRUE(isolated_script_state);

  PaymentRequest* request = PaymentRequest::Create(
      scope.GetExecutionContext(), BuildPaymentMethodDataForTest(),
      BuildPaymentDetailsInitForTest(), ASSERT_NO_EXCEPTION);
  auto* client = static_cast<PaymentRequestClient*>(request);

  // Resolve show() in the main world to obtain a PaymentResponse.
  ScriptPromiseTester show_tester(
      main_script_state, request->show(main_script_state, ASSERT_NO_EXCEPTION));
  client->OnPaymentResponse(BuildPaymentResponseForTest());
  scope.PerformMicrotaskCheckpoint();
  ASSERT_TRUE(show_tester.IsFulfilled());

  PaymentResponse* response = V8PaymentResponse::ToWrappable(
      scope.GetIsolate(), show_tester.Value().V8Value());
  ASSERT_TRUE(response);

  // Register an isolated-world listener on the PaymentResponse, trigger
  // retry() in the main world, and dispatch a payer detail change event.
  auto* listener =
      MakeGarbageCollected<UpdateWithListener>(isolated_script_state);
  response->addEventListener(event_type_names::kPayerdetailchange, listener);

  ScriptPromiseTester retry_tester(
      main_script_state,
      response->retry(main_script_state, PaymentValidationErrors::Create(),
                      ASSERT_NO_EXCEPTION));
  client->OnPayerDetailChange(payments::mojom::blink::PayerDetail::New());
  ASSERT_TRUE(listener->Resolver());

  // Resolve the isolated-world updateWith() promise with an invalid update
  // (negative total).
  {
    ScriptState::Scope isolated_scope(isolated_script_state);
    listener->Resolver()->Resolve(BuildNegativeTotalUpdate());
  }
  scope.PerformMicrotaskCheckpoint();

  EXPECT_TRUE(retry_tester.IsRejected());
  v8::Local<v8::Value> reason = retry_tester.Value().V8Value();
  EXPECT_TRUE(IsTypeErrorFromWorld(reason, main_script_state));
  EXPECT_FALSE(IsTypeErrorFromWorld(reason, isolated_script_state));
  EXPECT_EQ("TypeError: Invalid payment details update.",
            retry_tester.ValueAsString());
}

// Verifies that when an isolated-world update throws an arbitrary JS object via
// an SPC modifier getter, the cross-world rejection path does not inspect the
// thrown object before rejecting the main-world show() promise.
//
// This is largely a regression test against someone moving
// ApplyContextToException() above the cross-world check, or otherwise
// copying/cloning the foreign exception across worlds. Doing so would run
// foreign getters or leak data cross-world.
TEST(PaymentRequestCrossWorldTest,
     UpdateFromIsolatedWorldDoesNotInspectThrownException) {
  test::TaskEnvironment task_environment;
  PaymentRequestV8TestingScope scope;
  ScriptState* main_script_state = scope.GetScriptState();
  ScriptState* isolated_script_state =
      CreateIsolatedWorldScriptState(scope.GetFrame());
  ASSERT_TRUE(isolated_script_state);

  // Create a Payment Request in the main world, and add a listener in the
  // isolated world.
  PaymentRequest* request = PaymentRequest::Create(
      scope.GetExecutionContext(), BuildPaymentMethodDataForTest(),
      BuildPaymentDetailsInitForTest(), ASSERT_NO_EXCEPTION);
  auto* listener =
      MakeGarbageCollected<UpdateWithListener>(isolated_script_state);
  request->addEventListener(event_type_names::kShippingaddresschange, listener);

  // Trigger show() in the main world, and simulate a shipping address change
  // which will trigger the isolated world listener.
  ScriptPromiseTester show_tester(
      main_script_state, request->show(main_script_state, ASSERT_NO_EXCEPTION));
  SimulateShippingAddressChange(request);
  ASSERT_TRUE(listener->Resolver());

  // From the isolated world, return data which will cause an arbitrary JS
  // object to be thrown. This uses a "secure-payment-confirmation" modifier, as
  // SPC modifier parsing is the only path that propagates an author-thrown JS
  // value (arguably a bug in itself!).
  //
  // The SPC modifier parser will attempt to access `challenge`, which will
  // throw a JS object whose `message` getter sets `messageGetterCalled` and
  // itself throws.
  {
    ScriptState::Scope isolated_scope(isolated_script_state);
    v8::Local<v8::Object> data = EvalInScriptState(isolated_script_state, R"js(
      globalThis.challengeGetterCalled = false;
      globalThis.messageGetterCalled = false;
      ({
        // Bypass JSON.stringify() which otherwise would catch this.
        toJSON() { return {}; },
        get challenge() {
          globalThis.challengeGetterCalled = true;
          throw {
            get message() {
              globalThis.messageGetterCalled = true;
              throw 1;
            },
          };
        },
      });
    )js")
                                     .As<v8::Object>();
    listener->Resolver()->Resolve(BuildModifierDataUpdate(
        scope.GetIsolate(), "secure-payment-confirmation", data));
  }
  scope.PerformMicrotaskCheckpoint();

  // SPC modifier parsing should have accessed `challenge`; however, the JS
  // object thrown from it should NOT have been accessed as this is a
  // cross-world case.
  EXPECT_TRUE(EvalInScriptState(isolated_script_state,
                                "globalThis.challengeGetterCalled")
                  ->BooleanValue(scope.GetIsolate()));
  EXPECT_FALSE(
      EvalInScriptState(isolated_script_state, "globalThis.messageGetterCalled")
          ->BooleanValue(scope.GetIsolate()));
  EXPECT_TRUE(show_tester.IsRejected());
  v8::Local<v8::Value> reason = show_tester.Value().V8Value();
  EXPECT_TRUE(IsTypeErrorFromWorld(reason, main_script_state));
  EXPECT_FALSE(IsTypeErrorFromWorld(reason, isolated_script_state));
  EXPECT_EQ("TypeError: Invalid payment details update.",
            show_tester.ValueAsString());
}

// Verifies that OnUpdatePaymentDetails() does not crash if author script
// destroys the page/execution context while throwing during a cross-world
// update.
TEST(PaymentRequestCrossWorldTest,
     NoCrashWhenUpdateDestroysContextWhileThrowing) {
  // Uses DummyPageHolder directly rather than PaymentRequestV8TestingScope,
  // which owns its page and cannot destroy it mid-call.
  struct DestroyPageState {
    STACK_ALLOCATED();

   public:
    std::unique_ptr<DummyPageHolder> holder =
        DummyPageHolder::CreateAndCommitNavigation(
            KURL("https://www.example.com"));
    bool was_called = false;
  };

  // A fake toJSON function that resets the DummyPageHolder, thus tearing down
  // the page/execution context.
  auto destroy_page_to_json =
      +[](const v8::FunctionCallbackInfo<v8::Value>& info) {
        auto* state = static_cast<DestroyPageState*>(
            info.Data().As<v8::External>()->Value(
                v8::kExternalPointerTypeTagDefault));
        state->was_called = true;
        state->holder.reset();
        v8::Isolate* isolate = info.GetIsolate();
        isolate->ThrowException(V8String(isolate, "detached during toJSON"));
      };

  test::TaskEnvironment task_environment;
  DestroyPageState state;
  {
    LocalFrame& frame = state.holder->GetFrame();
    v8::Isolate* isolate = ToIsolate(&frame);
    v8::HandleScope handle_scope(isolate);
    ScriptState* main_script_state = ScriptState::From(
        isolate,
        ToV8ContextEvenIfDetached(&frame, DOMWrapperWorld::MainWorld(isolate)));
    ScriptState* isolated_script_state = CreateIsolatedWorldScriptState(frame);
    ASSERT_TRUE(isolated_script_state);

    // Switch into the main scope to create the Payment Request object, call
    // show(), and simulate a shipping address change.
    PaymentRequest* request = nullptr;
    {
      ScriptState::Scope main_scope(main_script_state);
      V8DoNotRunMicrotasksScope microtasks_scope(main_script_state);
      request = PaymentRequest::Create(
          ExecutionContext::From(main_script_state),
          BuildPaymentMethodDataForTest(), BuildPaymentDetailsInitForTest(),
          ASSERT_NO_EXCEPTION);
      request->show(main_script_state, ASSERT_NO_EXCEPTION);
      SimulateShippingAddressChange(request);
    }

    // Switch into the isolated scope, and act as if there was a listener that
    // provides update data with a toJSON method that destroys the page.
    {
      ScriptState::Scope isolated_scope(isolated_script_state);
      V8DoNotRunMicrotasksScope microtasks_scope(isolated_script_state);
      v8::Local<v8::Context> isolated_context =
          isolated_script_state->GetContext();
      v8::Local<v8::Object> data = v8::Object::New(isolate);
      v8::Local<v8::Function> to_json =
          v8::Function::New(
              isolated_context, destroy_page_to_json,
              v8::External::New(isolate, &state,
                                v8::kExternalPointerTypeTagDefault))
              .ToLocalChecked();
      ASSERT_TRUE(
          data->Set(isolated_context, V8String(isolate, "toJSON"), to_json)
              .FromMaybe(false));
      // Invoke OnUpdatePaymentDetails() directly to exercise re-entrant context
      // destruction during validation. ValidateAndStringifyObject() invokes
      // toJSON() on modifier data for any payment method.
      request->OnUpdatePaymentDetails(
          isolated_script_state,
          BuildModifierDataUpdate(isolate, "https://example.test/pay", data));
    }
    EXPECT_FALSE(request->IsInteractive());
  }
  EXPECT_TRUE(state.was_called);
  EXPECT_EQ(nullptr, state.holder);
  // Collect garbage to verify no UAF or heap corruption after page destruction.
  ThreadState::Current()->CollectAllGarbageForTesting();
}

// Verifies that OnUpdatePaymentDetails() detaches the pending show() resolver
// cleanly without crashing when V8 terminates execution during a cross-world
// update.
TEST(PaymentRequestCrossWorldTest, NoCrashWhenUpdateTerminatesExecution) {
  // A V8 function which will request V8 execution termination when run.
  auto terminate_execution =
      +[](const v8::FunctionCallbackInfo<v8::Value>& info) {
        auto* was_called =
            static_cast<bool*>(info.Data().As<v8::External>()->Value(
                v8::kExternalPointerTypeTagDefault));
        *was_called = true;
        info.GetIsolate()->TerminateExecution();
      };

  test::TaskEnvironment task_environment;
  bool was_called = false;
  PaymentRequestV8TestingScope scope;
  v8::Isolate* isolate = scope.GetIsolate();
  {
    // Release local V8 handles before the final GC below.
    v8::HandleScope inner_handle_scope(isolate);
    ScriptState* main_script_state = scope.GetScriptState();
    ScriptState* isolated_script_state =
        CreateIsolatedWorldScriptState(scope.GetFrame());
    ASSERT_TRUE(isolated_script_state);

    // Create a Payment Request in the main world, and register a listener in
    // the isolated world.
    PaymentRequest* request = PaymentRequest::Create(
        scope.GetExecutionContext(), BuildPaymentMethodDataForTest(),
        BuildPaymentDetailsInitForTest(), ASSERT_NO_EXCEPTION);
    auto* listener =
        MakeGarbageCollected<UpdateWithListener>(isolated_script_state);
    request->addEventListener(event_type_names::kShippingaddresschange,
                              listener);

    // Trigger show() in the main world, and simulate a shipping address change
    // which will trigger the isolated world listener.
    v8::Local<v8::Promise> show_promise =
        request->show(main_script_state, ASSERT_NO_EXCEPTION).V8Promise();
    SimulateShippingAddressChange(request);
    ASSERT_TRUE(listener->Resolver());

    {
      ScriptState::Scope isolated_scope(isolated_script_state);
      v8::Local<v8::Context> isolated_context =
          isolated_script_state->GetContext();
      v8::Local<v8::Function> terminate =
          v8::Function::New(
              isolated_context, terminate_execution,
              v8::External::New(isolate, &was_called,
                                v8::kExternalPointerTypeTagDefault))
              .ToLocalChecked();
      ASSERT_TRUE(
          isolated_context->Global()
              ->Set(isolated_context, V8String(isolate, "terminate"), terminate)
              .FromMaybe(false));
      // Return data which will cause V8 to be terminated. The SPC modifier
      // parser will attempt to access `challenge`, which calls our custom
      // termination function. The infinite loop makes V8 act on the requested
      // termination.
      //
      // TODO(crbug.com/595301927): We should just be able to make toJSON()
      // call terminate(), and not require the SPC modifier parser at all, but
      // we currently don't handle termination during toJSON correctly!
      v8::Local<v8::Object> data =
          EvalInScriptState(isolated_script_state, R"js(
        ({
          // Bypass JSON.stringify() which otherwise would catch this.
          toJSON() { return {}; },
          get challenge() {
            terminate();
            while (true) {}
          },
        });
      )js")
              .As<v8::Object>();
      PaymentDetailsUpdate* update =
          BuildModifierDataUpdate(isolate, "secure-payment-confirmation", data);
      listener->Resolver()->Resolve(update);
    }

    // Catches termination propagating out of OnUpdatePaymentDetails()'s inner
    // TryCatch.
    v8::TryCatch outer_try_catch(isolate);
    scope.PerformMicrotaskCheckpoint();

    EXPECT_TRUE(was_called);
    EXPECT_TRUE(isolate->IsExecutionTerminating());
    EXPECT_TRUE(outer_try_catch.HasTerminated());
    isolate->CancelTerminateExecution();
    outer_try_catch.Reset();
    EXPECT_EQ(v8::Promise::kPending, show_promise->State());
    EXPECT_FALSE(request->IsInteractive());
  }
  // Collect while the ExecutionContext is still alive; in DCHECK builds,
  // ScriptPromiseResolverBase::Dispose() fails if the pending show() resolver
  // was neither settled nor Detach()ed.
  ThreadState::Current()->CollectAllGarbageForTesting();
}

}  // namespace
}  // namespace blink
