// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/dom/events/event_target.h"

#include <utility>

#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"
#include "third_party/blink/renderer/bindings/core/v8/js_event_listener.h"
#include "third_party/blink/renderer/bindings/core/v8/script_evaluation_result.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_add_event_listener_options.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_observable_event_listener_options.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_observer.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_subscribe_options.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_observer_observercallback.h"
#include "third_party/blink/renderer/core/dom/abort_controller.h"
#include "third_party/blink/renderer/core/dom/events/add_event_listener_options_resolved.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/dom/observable.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/script/classic_script.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"
#include "third_party/blink/renderer/platform/bindings/script_forbidden_scope.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/bindings/v8_binding.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "v8/include/v8.h"

namespace blink {

namespace {

class DispatchInScriptForbiddenScopeListener final
    : public NativeEventListener {
 public:
  DispatchInScriptForbiddenScopeListener(EventTarget* target,
                                         AtomicString event_type)
      : target_(target), event_type_(std::move(event_type)) {}

  void Invoke(ExecutionContext*, Event*) override {
    ScriptForbiddenScope forbid_script;
    target_->DispatchEvent(*Event::Create(event_type_));
  }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(target_);
    NativeEventListener::Trace(visitor);
  }

 private:
  Member<EventTarget> target_;
  AtomicString event_type_;
};

}  // namespace

class EventTargetTest : public RenderingTest {
 public:
  EventTargetTest() = default;
  ~EventTargetTest() override = default;
};

TEST_F(EventTargetTest, UseCountPassiveTouchEventListener) {
  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kPassiveTouchEventListener));
  GetDocument().GetSettings()->SetScriptEnabled(true);
  ClassicScript::CreateUnspecifiedScript(
      "window.addEventListener('touchstart', function() {}, "
      "{passive: true});")
      ->RunScript(GetDocument().domWindow());
  EXPECT_TRUE(
      GetDocument().IsUseCounted(WebFeature::kPassiveTouchEventListener));
  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kNonPassiveTouchEventListener));
}

TEST_F(EventTargetTest, UseCountNonPassiveTouchEventListener) {
  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kNonPassiveTouchEventListener));
  GetDocument().GetSettings()->SetScriptEnabled(true);
  ClassicScript::CreateUnspecifiedScript(
      "window.addEventListener('touchstart', function() {}, "
      "{passive: false});")
      ->RunScript(GetDocument().domWindow());
  EXPECT_TRUE(
      GetDocument().IsUseCounted(WebFeature::kNonPassiveTouchEventListener));
  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kPassiveTouchEventListener));
}

TEST_F(EventTargetTest, UseCountPassiveTouchEventListenerPassiveNotSpecified) {
  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kPassiveTouchEventListener));
  GetDocument().GetSettings()->SetScriptEnabled(true);
  ClassicScript::CreateUnspecifiedScript(
      "window.addEventListener('touchstart', function() {});")
      ->RunScript(GetDocument().domWindow());
  EXPECT_TRUE(
      GetDocument().IsUseCounted(WebFeature::kPassiveTouchEventListener));
  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kNonPassiveTouchEventListener));
}

TEST_F(EventTargetTest, UseCountBeforematch) {
  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kBeforematchHandlerRegistered));
  GetDocument().GetSettings()->SetScriptEnabled(true);
  ClassicScript::CreateUnspecifiedScript(R"HTML(
                       const element = document.createElement('div');
                       document.body.appendChild(element);
                       element.addEventListener('beforematch', () => {});
                      )HTML")
      ->RunScript(GetDocument().domWindow());
  EXPECT_TRUE(
      GetDocument().IsUseCounted(WebFeature::kBeforematchHandlerRegistered));
}

TEST_F(EventTargetTest, UseCountAbortSignal) {
  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kAddEventListenerWithAbortSignal));
  GetDocument().GetSettings()->SetScriptEnabled(true);
  ClassicScript::CreateUnspecifiedScript(R"HTML(
                       const element = document.createElement('div');
                       const ac = new AbortController();
                       element.addEventListener(
                         'test', () => {}, {signal: ac.signal});
                      )HTML")
      ->RunScript(GetDocument().domWindow());
  EXPECT_TRUE(
      GetDocument().IsUseCounted(WebFeature::kAddEventListenerWithAbortSignal));
}

TEST_F(EventTargetTest, UseCountScrollend) {
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kScrollend));
  GetDocument().GetSettings()->SetScriptEnabled(true);
  ClassicScript::CreateUnspecifiedScript(R"HTML(
                       const element = document.createElement('div');
                       element.addEventListener('scrollend', () => {});
                       )HTML")
      ->RunScript(GetDocument().domWindow());
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kScrollend));
}

// See https://crbug.com/1357453.
// Tests that we don't crash when adding a unload event handler to a target
// that has no ExecutionContext.
TEST_F(EventTargetTest, UnloadWithoutExecutionContext) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  ClassicScript::CreateUnspecifiedScript(R"JS(
      document.createElement("track").track.addEventListener(
          "unload",() => {});
                      )JS")
      ->RunScript(GetDocument().domWindow());
}

// See https://crbug.com/1472739.
// Tests that we don't crash if the abort algorithm for a destroyed EventTarget
// runs because the associated EventListener hasn't yet been GCed.
TEST_F(EventTargetTest, EventTargetWithAbortSignalDestroyed) {
  V8TestingScope scope;
  Persistent<AbortController> controller =
      AbortController::Create(scope.GetScriptState());
  Persistent<EventListener> listener = JSEventListener::CreateOrNull(
      V8EventListener::Create(scope.GetContext()->Global()));
  {
    EventTarget* event_target = EventTarget::Create(scope.GetScriptState());
    auto* options = AddEventListenerOptions::Create();
    options->setSignal(controller->signal());
    AddEventListenerOptionsResolved resolved_options(options);
    event_target->addEventListener(AtomicString("test"), listener.Get(),
                                   resolved_options);
    event_target = nullptr;
  }
  ThreadState::Current()->CollectAllGarbageForTesting();
  controller->abort(scope.GetScriptState());
}

// EventTarget-constructed Observables add an event listener for each
// subscription. Ensure that when a subscription becomes inactive, the event
// listener is removed.
TEST_F(EventTargetTest,
       ObservableSubscriptionBecomingInactiveRemovesEventListener) {
  V8TestingScope scope;
  EventTarget* event_target = EventTarget::Create(scope.GetScriptState());
  Observable* observable = event_target->when(
      AtomicString("test"),
      MakeGarbageCollected<ObservableEventListenerOptions>());
  EXPECT_FALSE(event_target->HasEventListeners());

  AbortController* controller = AbortController::Create(scope.GetScriptState());

  Observer* observer = MakeGarbageCollected<Observer>();
  V8UnionObserverOrObserverCallback* observer_union =
      MakeGarbageCollected<V8UnionObserverOrObserverCallback>(observer);
  SubscribeOptions* options = MakeGarbageCollected<SubscribeOptions>();
  options->setSignal(controller->signal());
  observable->subscribe(scope.GetScriptState(), observer_union,
                        /*options=*/options);
  EXPECT_TRUE(event_target->HasEventListeners());

  controller->abort(scope.GetScriptState());
  EXPECT_FALSE(event_target->HasEventListeners());
}

TEST_F(EventTargetTest, UseCountScrollsnapchanging) {
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kSnapEvent));
  GetDocument().GetSettings()->SetScriptEnabled(true);
  ClassicScript::CreateUnspecifiedScript(R"HTML(
    const element = document.createElement('div');
    element.addEventListener('scrollsnapchanging', () => {});
  )HTML")
      ->RunScript(GetDocument().domWindow());
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kSnapEvent));
}

TEST_F(EventTargetTest, UseCountScrollsnapchange) {
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kSnapEvent));
  GetDocument().GetSettings()->SetScriptEnabled(true);
  ClassicScript::CreateUnspecifiedScript(R"HTML(
    const element = document.createElement('div');
    element.addEventListener('scrollsnapchange', () => {});
  )HTML")
      ->RunScript(GetDocument().domWindow());
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kSnapEvent));
}

TEST_F(EventTargetTest, UseCountMove) {
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kMoveEvent));
  GetDocument().GetSettings()->SetScriptEnabled(true);
  ClassicScript::CreateUnspecifiedScript(R"HTML(
    window.addEventListener('move', () => {});
  )HTML")
      ->RunScript(GetDocument().domWindow());
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kMoveEvent));
}

TEST_F(EventTargetTest, UseCountOnMove) {
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kMoveEvent));
  GetDocument().GetSettings()->SetScriptEnabled(true);
  ClassicScript::CreateUnspecifiedScript(R"HTML(
    window.onmove = () => {};
  )HTML")
      ->RunScript(GetDocument().domWindow());
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kMoveEvent));
}

TEST_F(EventTargetTest, ObservableWhenDoesNotFireDuringScriptForbiddenScope) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  LocalDOMWindow* window = GetDocument().domWindow();
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ScriptState::Scope scope(script_state);

  // Case 1: Native `takeUntil()` pipeline must not abort upstream subscriptions
  // when an event fires inside `ScriptForbiddenScope`.
  ClassicScript::CreateUnspecifiedScript(R"JS(
    // Pre-warm DOMException and Event wrappers so native ObservableEventListener
    // dispatch under ScriptForbiddenScope takes the Object::Clone fast path
    // instead of hitting Function::NewInstance.
    new AbortController().abort();
    const warmup = () => {};
    window.addEventListener('warmup', warmup);

    globalThis.subSignal = null;
    new Observable(subscriber => {
      globalThis.subSignal = subscriber.signal;
    }).takeUntil(window.when('custom')).subscribe({});
  )JS")
      ->RunScript(window);
  window->DispatchEvent(*Event::Create(AtomicString("warmup")));

  {
    ScriptForbiddenScope forbid_script;
    window->DispatchEvent(*Event::Create(AtomicString("custom")));
  }

  v8::Isolate* isolate = script_state->GetIsolate();
  auto get_bool = [&](const char* expr) {
    v8::Local<v8::Value> value = ClassicScript::CreateUnspecifiedScript(expr)
                                     ->RunScriptAndReturnValue(window)
                                     .GetSuccessValue();
    return value->BooleanValue(isolate);
  };
  EXPECT_FALSE(get_bool("globalThis.subSignal.aborted"));

  window->DispatchEvent(*Event::Create(AtomicString("custom")));
  EXPECT_TRUE(get_bool("globalThis.subSignal.aborted"));

  // Case 2: Regression test for crbug.com/579285865:
  // `Observable.from(syncIterable).takeUntil(when())` reaching
  // `ScriptIterator::CloseSync()` -> `v8::Object::Get("return")` during
  // `ScriptForbiddenScope`.
  window->addEventListener(
      AtomicString("trigger"),
      MakeGarbageCollected<DispatchInScriptForbiddenScopeListener>(
          window, AtomicString("custom2")));

  ClassicScript::CreateUnspecifiedScript(R"JS(
    globalThis.returnGetterCalls = 0;
    const iterable = {
      [Symbol.iterator]() {
        return {
          next() {
            window.dispatchEvent(new Event('trigger'));
            return { done: true, value: undefined };
          },
          get return() {
            globalThis.returnGetterCalls++;
            return undefined;
          }
        };
      }
    };
    Observable.from(iterable).takeUntil(window.when('custom2')).subscribe({});
  )JS")
      ->RunScript(window);

  v8::Local<v8::Context> context = script_state->GetContext();
  EXPECT_EQ(0, context->Global()
                   ->Get(context, V8String(isolate, "returnGetterCalls"))
                   .ToLocalChecked()
                   ->Int32Value(context)
                   .FromJust());
}

TEST_F(EventTargetTest, ObservableWhenDoesNotFireWhenExecutionTerminating) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  LocalDOMWindow* window = GetDocument().domWindow();
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ScriptState::Scope scope(script_state);

  ClassicScript::CreateUnspecifiedScript(R"JS(
    new AbortController().abort();
    window.addEventListener('warmup', () => {});

    globalThis.subSignal = null;
    new Observable(subscriber => {
      globalThis.subSignal = subscriber.signal;
    }).takeUntil(window.when('custom')).subscribe({});
  )JS")
      ->RunScript(window);
  window->DispatchEvent(*Event::Create(AtomicString("warmup")));

  v8::Isolate* isolate = script_state->GetIsolate();
  {
    absl::Cleanup cancel_termination = [isolate] {
      isolate->CancelTerminateExecution();
    };
    v8::TryCatch try_catch(isolate);
    isolate->TerminateExecution();
    ClassicScript::CreateUnspecifiedScript("(() => {})()")->RunScript(window);
    ASSERT_TRUE(isolate->IsExecutionTerminating());
    window->DispatchEvent(*Event::Create(AtomicString("custom")));
  }

  v8::Local<v8::Value> value =
      ClassicScript::CreateUnspecifiedScript("globalThis.subSignal.aborted")
          ->RunScriptAndReturnValue(window)
          .GetSuccessValue();
  EXPECT_FALSE(value->BooleanValue(isolate));
}

}  // namespace blink
