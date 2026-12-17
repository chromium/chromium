// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/payments/payment_request_update_event.h"

#include <memory>

#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/frame/user_activation_notification_type.mojom-blink.h"
#include "third_party/blink/public/mojom/payments/payment_request.mojom-blink.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_tester.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_payment_details_update.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/modules/payments/payment_request.h"
#include "third_party/blink/renderer/modules/payments/payment_request_delegate.h"
#include "third_party/blink/renderer/modules/payments/payment_response.h"
#include "third_party/blink/renderer/modules/payments/payment_test_helper.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/bindings/v8_binding.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "v8/include/v8.h"

namespace blink {
namespace {

class MockPaymentRequest : public GarbageCollected<MockPaymentRequest>,
                           public PaymentRequestDelegate {
 public:
  MockPaymentRequest() = default;

  MockPaymentRequest(const MockPaymentRequest&) = delete;
  MockPaymentRequest& operator=(const MockPaymentRequest&) = delete;

  ~MockPaymentRequest() override = default;

  MOCK_METHOD(void,
              OnUpdatePaymentDetails,
              (ScriptState*, PaymentDetailsUpdate*),
              (override));
  MOCK_METHOD1(OnUpdatePaymentDetailsFailure, void(const String& error));
  bool IsInteractive() const override { return true; }

  void Trace(Visitor* visitor) const override {}
};

TEST(PaymentRequestUpdateEventTest, OnUpdatePaymentDetailsCalled) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  PaymentRequestUpdateEvent* event = PaymentRequestUpdateEvent::Create(
      scope.GetExecutionContext(), event_type_names::kShippingaddresschange);
  MockPaymentRequest* request = MakeGarbageCollected<MockPaymentRequest>();
  event->SetTrusted(true);
  event->SetPaymentRequest(request);
  event->SetEventPhase(Event::PhaseType::kCapturingPhase);
  auto* payment_details =
      MakeGarbageCollected<ScriptPromiseResolver<PaymentDetailsUpdate>>(
          scope.GetScriptState());
  event->updateWith(scope.GetScriptState(), payment_details->Promise(),
                    scope.GetExceptionState());
  EXPECT_FALSE(scope.GetExceptionState().HadException());

  EXPECT_CALL(*request,
              OnUpdatePaymentDetails(scope.GetScriptState(), testing::_));
  EXPECT_CALL(*request, OnUpdatePaymentDetailsFailure(testing::_)).Times(0);

  payment_details->Resolve();
}

TEST(PaymentRequestUpdateEventTest, OnUpdatePaymentDetailsFailureCalled) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  PaymentRequestUpdateEvent* event = PaymentRequestUpdateEvent::Create(
      scope.GetExecutionContext(), event_type_names::kShippingaddresschange);
  MockPaymentRequest* request = MakeGarbageCollected<MockPaymentRequest>();
  event->SetTrusted(true);
  event->SetPaymentRequest(request);
  event->SetEventPhase(Event::PhaseType::kCapturingPhase);
  auto* payment_details =
      MakeGarbageCollected<ScriptPromiseResolver<PaymentDetailsUpdate>>(
          scope.GetScriptState());
  event->updateWith(scope.GetScriptState(), payment_details->Promise(),
                    scope.GetExceptionState());
  EXPECT_FALSE(scope.GetExceptionState().HadException());

  EXPECT_CALL(*request, OnUpdatePaymentDetails(testing::_, testing::_))
      .Times(0);
  EXPECT_CALL(*request, OnUpdatePaymentDetailsFailure(testing::_));

  payment_details->Reject("oops");
}

TEST(PaymentRequestUpdateEventTest, CannotUpdateWithoutDispatching) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  PaymentRequestUpdateEvent* event = PaymentRequestUpdateEvent::Create(
      scope.GetExecutionContext(), event_type_names::kShippingaddresschange);
  event->SetPaymentRequest((MakeGarbageCollected<MockPaymentRequest>()));

  event->updateWith(
      scope.GetScriptState(),
      MakeGarbageCollected<ScriptPromiseResolver<PaymentDetailsUpdate>>(
          scope.GetScriptState())
          ->Promise(),
      scope.GetExceptionState());

  EXPECT_TRUE(scope.GetExceptionState().HadException());
}

TEST(PaymentRequestUpdateEventTest, CannotUpdateTwice) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  PaymentRequestUpdateEvent* event = PaymentRequestUpdateEvent::Create(
      scope.GetExecutionContext(), event_type_names::kShippingaddresschange);
  MockPaymentRequest* request = MakeGarbageCollected<MockPaymentRequest>();
  event->SetTrusted(true);
  event->SetPaymentRequest(request);
  event->SetEventPhase(Event::PhaseType::kCapturingPhase);
  event->updateWith(
      scope.GetScriptState(),
      MakeGarbageCollected<ScriptPromiseResolver<PaymentDetailsUpdate>>(
          scope.GetScriptState())
          ->Promise(),
      scope.GetExceptionState());
  EXPECT_FALSE(scope.GetExceptionState().HadException());

  event->updateWith(
      scope.GetScriptState(),
      MakeGarbageCollected<ScriptPromiseResolver<PaymentDetailsUpdate>>(
          scope.GetScriptState())
          ->Promise(),
      scope.GetExceptionState());

  EXPECT_TRUE(scope.GetExceptionState().HadException());
}

TEST(PaymentRequestUpdateEventTest, UpdaterNotRequired) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  PaymentRequestUpdateEvent* event = PaymentRequestUpdateEvent::Create(
      scope.GetExecutionContext(), event_type_names::kShippingaddresschange);
  event->SetTrusted(true);

  event->updateWith(
      scope.GetScriptState(),
      MakeGarbageCollected<ScriptPromiseResolver<PaymentDetailsUpdate>>(
          scope.GetScriptState())
          ->Promise(),
      scope.GetExceptionState());

  EXPECT_FALSE(scope.GetExceptionState().HadException());
}

TEST(PaymentRequestUpdateEventTest, AddressChangeUpdateWithTimeout) {
  test::TaskEnvironment task_environment;
  PaymentRequestV8TestingScope scope;
  PaymentRequest* request = PaymentRequest::Create(
      scope.GetExecutionContext(), BuildPaymentMethodDataForTest(),
      BuildPaymentDetailsInitForTest(), scope.GetExceptionState());
  PaymentRequestUpdateEvent* event = PaymentRequestUpdateEvent::Create(
      scope.GetExecutionContext(), event_type_names::kShippingaddresschange);
  event->SetPaymentRequest(request);
  event->SetTrusted(true);
  EXPECT_FALSE(scope.GetExceptionState().HadException());

  LocalFrame::NotifyUserActivation(
      &scope.GetFrame(), mojom::UserActivationNotificationType::kTest);
  ScriptPromiseTester promise_tester(
      scope.GetScriptState(),
      request->show(scope.GetScriptState(), scope.GetExceptionState()));

  static_cast<payments::mojom::blink::PaymentRequestClient*>(request)
      ->OnShippingAddressChange(BuildPaymentAddressForTest());
  request->OnUpdatePaymentDetailsTimeoutForTesting();

  scope.PerformMicrotaskCheckpoint();
  EXPECT_TRUE(promise_tester.IsRejected());
  EXPECT_EQ(
      "AbortError: Timed out waiting for a "
      "PaymentRequestUpdateEvent.updateWith(promise) to resolve.",
      promise_tester.ValueAsString());

  event->updateWith(
      scope.GetScriptState(),
      MakeGarbageCollected<ScriptPromiseResolver<PaymentDetailsUpdate>>(
          scope.GetScriptState())
          ->Promise(),
      scope.GetExceptionState());

  EXPECT_TRUE(scope.GetExceptionState().HadException());
  EXPECT_EQ("PaymentRequest is no longer interactive",
            scope.GetExceptionState().Message());
}

TEST(PaymentRequestUpdateEventTest, OptionChangeUpdateWithTimeout) {
  test::TaskEnvironment task_environment;
  PaymentRequestV8TestingScope scope;
  PaymentRequest* request = PaymentRequest::Create(
      scope.GetExecutionContext(), BuildPaymentMethodDataForTest(),
      BuildPaymentDetailsInitForTest(), scope.GetExceptionState());
  PaymentRequestUpdateEvent* event = PaymentRequestUpdateEvent::Create(
      scope.GetExecutionContext(), event_type_names::kShippingoptionchange);
  event->SetTrusted(true);
  event->SetPaymentRequest(request);
  EXPECT_FALSE(scope.GetExceptionState().HadException());

  LocalFrame::NotifyUserActivation(
      &scope.GetFrame(), mojom::UserActivationNotificationType::kTest);
  ScriptPromiseTester promise_tester(
      scope.GetScriptState(),
      request->show(scope.GetScriptState(), scope.GetExceptionState()));

  static_cast<payments::mojom::blink::PaymentRequestClient*>(request)
      ->OnShippingAddressChange(BuildPaymentAddressForTest());
  request->OnUpdatePaymentDetailsTimeoutForTesting();

  scope.PerformMicrotaskCheckpoint();
  EXPECT_TRUE(promise_tester.IsRejected());
  EXPECT_EQ(
      "AbortError: Timed out waiting for a "
      "PaymentRequestUpdateEvent.updateWith(promise) to resolve.",
      promise_tester.ValueAsString());

  event->updateWith(
      scope.GetScriptState(),
      MakeGarbageCollected<ScriptPromiseResolver<PaymentDetailsUpdate>>(
          scope.GetScriptState())
          ->Promise(),
      scope.GetExceptionState());

  EXPECT_TRUE(scope.GetExceptionState().HadException());
  EXPECT_EQ("PaymentRequest is no longer interactive",
            scope.GetExceptionState().Message());
}

TEST(PaymentRequestUpdateEventTest, AddressChangePromiseTimeout) {
  test::TaskEnvironment task_environment;
  PaymentRequestV8TestingScope scope;
  PaymentRequest* request = PaymentRequest::Create(
      scope.GetExecutionContext(), BuildPaymentMethodDataForTest(),
      BuildPaymentDetailsInitForTest(), scope.GetExceptionState());
  EXPECT_FALSE(scope.GetExceptionState().HadException());
  PaymentRequestUpdateEvent* event = PaymentRequestUpdateEvent::Create(
      scope.GetExecutionContext(), event_type_names::kShippingaddresschange);
  event->SetTrusted(true);
  event->SetPaymentRequest(request);
  event->SetEventPhase(Event::PhaseType::kCapturingPhase);

  LocalFrame::NotifyUserActivation(
      &scope.GetFrame(), mojom::UserActivationNotificationType::kTest);
  ScriptPromiseTester promise_tester(
      scope.GetScriptState(),
      request->show(scope.GetScriptState(), scope.GetExceptionState()));
  static_cast<payments::mojom::blink::PaymentRequestClient*>(request)
      ->OnShippingAddressChange(BuildPaymentAddressForTest());
  auto* payment_details =
      MakeGarbageCollected<ScriptPromiseResolver<PaymentDetailsUpdate>>(
          scope.GetScriptState());
  event->updateWith(scope.GetScriptState(), payment_details->Promise(),
                    scope.GetExceptionState());
  EXPECT_FALSE(scope.GetExceptionState().HadException());

  request->OnUpdatePaymentDetailsTimeoutForTesting();

  scope.PerformMicrotaskCheckpoint();
  EXPECT_TRUE(promise_tester.IsRejected());
  EXPECT_EQ(
      "AbortError: Timed out waiting for a "
      "PaymentRequestUpdateEvent.updateWith(promise) to resolve.",
      promise_tester.ValueAsString());

  payment_details->Resolve();
}

TEST(PaymentRequestUpdateEventTest, OptionChangePromiseTimeout) {
  test::TaskEnvironment task_environment;
  PaymentRequestV8TestingScope scope;
  PaymentRequest* request = PaymentRequest::Create(
      scope.GetExecutionContext(), BuildPaymentMethodDataForTest(),
      BuildPaymentDetailsInitForTest(), scope.GetExceptionState());
  EXPECT_FALSE(scope.GetExceptionState().HadException());
  PaymentRequestUpdateEvent* event = PaymentRequestUpdateEvent::Create(
      scope.GetExecutionContext(), event_type_names::kShippingoptionchange);
  event->SetTrusted(true);
  event->SetPaymentRequest(request);
  event->SetEventPhase(Event::PhaseType::kCapturingPhase);

  LocalFrame::NotifyUserActivation(
      &scope.GetFrame(), mojom::UserActivationNotificationType::kTest);
  ScriptPromiseTester promise_tester(
      scope.GetScriptState(),
      request->show(scope.GetScriptState(), scope.GetExceptionState()));
  static_cast<payments::mojom::blink::PaymentRequestClient*>(request)
      ->OnShippingAddressChange(BuildPaymentAddressForTest());
  auto* payment_details =
      MakeGarbageCollected<ScriptPromiseResolver<PaymentDetailsUpdate>>(
          scope.GetScriptState());
  event->updateWith(scope.GetScriptState(), payment_details->Promise(),
                    scope.GetExceptionState());
  EXPECT_FALSE(scope.GetExceptionState().HadException());

  request->OnUpdatePaymentDetailsTimeoutForTesting();

  scope.PerformMicrotaskCheckpoint();
  EXPECT_TRUE(promise_tester.IsRejected());
  EXPECT_EQ(
      "AbortError: Timed out waiting for a "
      "PaymentRequestUpdateEvent.updateWith(promise) to resolve.",
      promise_tester.ValueAsString());

  payment_details->Resolve();
}

TEST(PaymentRequestUpdateEventTest, NotAllowUntrustedEvent) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  PaymentRequestUpdateEvent* event = PaymentRequestUpdateEvent::Create(
      scope.GetExecutionContext(), event_type_names::kShippingaddresschange);
  event->SetTrusted(false);

  event->updateWith(
      scope.GetScriptState(),
      MakeGarbageCollected<ScriptPromiseResolver<PaymentDetailsUpdate>>(
          scope.GetScriptState())
          ->Promise(),
      scope.GetExceptionState());

  EXPECT_TRUE(scope.GetExceptionState().HadException());
}

TEST(PaymentRequestUpdateEventTest, RejectUpdateWithSymbol) {
  test::TaskEnvironment task_environment;
  PaymentRequestV8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  PaymentRequest* request = PaymentRequest::Create(
      scope.GetExecutionContext(), BuildPaymentMethodDataForTest(),
      BuildPaymentDetailsInitForTest(), ASSERT_NO_EXCEPTION);
  auto* listener = MakeGarbageCollected<UpdateWithListener>(script_state);
  request->addEventListener(event_type_names::kShippingaddresschange, listener);

  ScriptPromiseTester show_tester(
      script_state, request->show(script_state, ASSERT_NO_EXCEPTION));
  static_cast<payments::mojom::blink::PaymentRequestClient*>(request)
      ->OnShippingAddressChange(BuildPaymentAddressForTest());
  ASSERT_TRUE(listener->Resolver());

  // Reject the updateWith promise with a JS Symbol, which cannot be
  // stringified. This should be cleanly handled and result in AbortError.
  listener->Resolver()->Reject(
      EvalInScriptState(script_state, "Symbol('secret')"));
  scope.PerformMicrotaskCheckpoint();

  EXPECT_TRUE(show_tester.IsRejected());
  EXPECT_EQ("AbortError: Failed to update payment details.",
            show_tester.ValueAsString());
  EXPECT_FALSE(scope.GetIsolate()->HasPendingException());
}

TEST(PaymentRequestUpdateEventTest, RejectUpdateWithNullPrototypeObject) {
  test::TaskEnvironment task_environment;
  PaymentRequestV8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  PaymentRequest* request = PaymentRequest::Create(
      scope.GetExecutionContext(), BuildPaymentMethodDataForTest(),
      BuildPaymentDetailsInitForTest(), ASSERT_NO_EXCEPTION);
  auto* listener = MakeGarbageCollected<UpdateWithListener>(script_state);
  request->addEventListener(event_type_names::kShippingaddresschange, listener);

  ScriptPromiseTester show_tester(
      script_state, request->show(script_state, ASSERT_NO_EXCEPTION));
  static_cast<payments::mojom::blink::PaymentRequestClient*>(request)
      ->OnShippingAddressChange(BuildPaymentAddressForTest());
  ASSERT_TRUE(listener->Resolver());

  // Reject the updateWith promise with an empty JS object that has no
  // prototype, which cannot be stringified. This should be cleanly handled and
  // result in AbortError.
  listener->Resolver()->Reject(
      EvalInScriptState(script_state, "Object.create(null)"));
  scope.PerformMicrotaskCheckpoint();

  EXPECT_TRUE(show_tester.IsRejected());
  EXPECT_EQ("AbortError: Failed to update payment details.",
            show_tester.ValueAsString());
  EXPECT_FALSE(scope.GetIsolate()->HasPendingException());
}

TEST(PaymentRequestUpdateEventTest, RejectUpdateWithToStringThatThrows) {
  test::TaskEnvironment task_environment;
  PaymentRequestV8TestingScope scope;
  ScriptState* script_state = scope.GetScriptState();
  PaymentRequest* request = PaymentRequest::Create(
      scope.GetExecutionContext(), BuildPaymentMethodDataForTest(),
      BuildPaymentDetailsInitForTest(), ASSERT_NO_EXCEPTION);
  auto* listener = MakeGarbageCollected<UpdateWithListener>(script_state);
  request->addEventListener(event_type_names::kShippingaddresschange, listener);

  ScriptPromiseTester show_tester(
      script_state, request->show(script_state, ASSERT_NO_EXCEPTION));
  static_cast<payments::mojom::blink::PaymentRequestClient*>(request)
      ->OnShippingAddressChange(BuildPaymentAddressForTest());
  ASSERT_TRUE(listener->Resolver());

  // Reject the updateWith promise with a JS object whose toString throws an
  // exception. This should be cleanly handled and result in AbortError.
  listener->Resolver()->Reject(EvalInScriptState(
      script_state, "({ toString() { throw new Error('exception'); } })"));
  scope.PerformMicrotaskCheckpoint();

  EXPECT_TRUE(show_tester.IsRejected());
  EXPECT_EQ("AbortError: Failed to update payment details.",
            show_tester.ValueAsString());
  EXPECT_FALSE(scope.GetIsolate()->HasPendingException());
}

TEST(PaymentRequestUpdateEventTest, RejectUpdateWithToStringThatTerminatesV8) {
  // V8 function that will terminate execution in the isolate when called.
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

  // The test is wrapped in an inner V8 scope so that we can GC at the end and
  // verify that the resolver was properly detached.
  {
    v8::HandleScope inner_handle_scope(isolate);
    ScriptState* script_state = scope.GetScriptState();
    PaymentRequest* request = PaymentRequest::Create(
        scope.GetExecutionContext(), BuildPaymentMethodDataForTest(),
        BuildPaymentDetailsInitForTest(), ASSERT_NO_EXCEPTION);
    auto* listener = MakeGarbageCollected<UpdateWithListener>(script_state);
    request->addEventListener(event_type_names::kShippingaddresschange,
                              listener);

    v8::Local<v8::Promise> show_promise =
        request->show(script_state, ASSERT_NO_EXCEPTION).V8Promise();
    static_cast<payments::mojom::blink::PaymentRequestClient*>(request)
        ->OnShippingAddressChange(BuildPaymentAddressForTest());
    ASSERT_TRUE(listener->Resolver());

    v8::Local<v8::Context> context = script_state->GetContext();
    v8::Local<v8::Function> terminate =
        v8::Function::New(context, terminate_execution,
                          v8::External::New(isolate, &was_called,
                                            v8::kExternalPointerTypeTagDefault))
            .ToLocalChecked();
    ASSERT_TRUE(context->Global()
                    ->Set(context, V8String(isolate, "terminate"), terminate)
                    .FromMaybe(false));

    // Reject the updateWith promise with a JS object whose toString calls the
    // terminate function. This should be cleanly handled without crashing.
    listener->Resolver()->Reject(EvalInScriptState(script_state, R"js(
      ({
        toString() {
          terminate();
          while (true) {}
        },
      });
    )js"));

    v8::TryCatch outer_try_catch(isolate);
    scope.PerformMicrotaskCheckpoint();

    EXPECT_TRUE(was_called);
    EXPECT_TRUE(isolate->IsExecutionTerminating());
    EXPECT_TRUE(outer_try_catch.HasTerminated());
    isolate->CancelTerminateExecution();
    outer_try_catch.Reset();
    scope.PerformMicrotaskCheckpoint();
    EXPECT_FALSE(request->IsInteractive());
    EXPECT_EQ(v8::Promise::kPending, show_promise->State());
  }
  ThreadState::Current()->CollectAllGarbageForTesting();
}

TEST(PaymentRequestUpdateEventTest, ResolveUpdateWithGetterThatTerminatesV8) {
  // V8 function that will terminate execution in the isolate when called.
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

  // The test is wrapped in an inner V8 scope so that we can GC at the end and
  // verify that the resolver was properly detached.
  {
    v8::HandleScope inner_handle_scope(isolate);
    ScriptState* script_state = scope.GetScriptState();
    PaymentRequest* request = PaymentRequest::Create(
        scope.GetExecutionContext(), BuildPaymentMethodDataForTest(),
        BuildPaymentDetailsInitForTest(), ASSERT_NO_EXCEPTION);
    auto* listener = MakeGarbageCollected<UpdateWithListener>(script_state);
    request->addEventListener(event_type_names::kShippingaddresschange,
                              listener);

    v8::Local<v8::Promise> show_promise =
        request->show(script_state, ASSERT_NO_EXCEPTION).V8Promise();
    static_cast<payments::mojom::blink::PaymentRequestClient*>(request)
        ->OnShippingAddressChange(BuildPaymentAddressForTest());
    ASSERT_TRUE(listener->Resolver());

    v8::Local<v8::Context> context = script_state->GetContext();
    v8::Local<v8::Function> terminate =
        v8::Function::New(context, terminate_execution,
                          v8::External::New(isolate, &was_called,
                                            v8::kExternalPointerTypeTagDefault))
            .ToLocalChecked();
    ASSERT_TRUE(context->Global()
                    ->Set(context, V8String(isolate, "terminate"), terminate)
                    .FromMaybe(false));

    // Resolve the updateWith promise with an object whose `total` getter
    // terminates V8 during PaymentDetailsUpdate dictionary conversion, which
    // invokes UpdatePaymentDetailsReject::React() with an already-terminating
    // isolate.
    listener->Resolver()->Resolve(
        ScriptPromise<PaymentDetailsUpdate>::FromV8Value(
            script_state, EvalInScriptState(script_state, R"js(
              ({
                get total() {
                  terminate();
                  while (true) {}
                },
              });
            )js")));

    v8::TryCatch outer_try_catch(isolate);
    scope.PerformMicrotaskCheckpoint();

    EXPECT_TRUE(was_called);
    EXPECT_TRUE(isolate->IsExecutionTerminating());
    EXPECT_TRUE(outer_try_catch.HasTerminated());
    isolate->CancelTerminateExecution();
    outer_try_catch.Reset();
    scope.PerformMicrotaskCheckpoint();
    EXPECT_FALSE(request->IsInteractive());
    EXPECT_EQ(v8::Promise::kPending, show_promise->State());
  }
  ThreadState::Current()->CollectAllGarbageForTesting();
}

}  // namespace
}  // namespace blink
