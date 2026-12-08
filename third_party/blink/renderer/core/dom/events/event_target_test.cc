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
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/events/error_event.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/script/classic_script.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"
#include "third_party/blink/renderer/platform/bindings/dom_wrapper_world.h"
#include "third_party/blink/renderer/platform/bindings/script_forbidden_scope.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "v8/include/v8.h"

namespace blink {

namespace {

constexpr int32_t kTestIsolatedWorldId = 1;

class WorldRestrictedTestEvent final : public Event {
 public:
  WorldRestrictedTestEvent(const AtomicString& type, DOMWrapperWorld* world)
      : Event(type, Bubbles::kNo, Cancelable::kYes), world_(world) {}

  bool CanBeDispatchedInWorld(const DOMWrapperWorld& world) const override {
    return !world_ || world_ == &world;
  }

  void DoneDispatchingEventAtCurrentTarget() override {
    done_dispatching_count_++;
  }

  int done_dispatching_count() const { return done_dispatching_count_; }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(world_);
    Event::Trace(visitor);
  }

 private:
  Member<DOMWrapperWorld> world_;
  int done_dispatching_count_ = 0;
};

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

void RunScriptInWorld(ScriptState* script_state, const char* source) {
  v8::HandleScope handle_scope(script_state->GetIsolate());
  ScriptEvaluationResult result =
      ClassicScript::CreateUnspecifiedScript(source)
          ->RunScriptOnScriptStateAndReturnValue(script_state);
  CHECK_EQ(result.GetResultType(),
           ScriptEvaluationResult::ResultType::kSuccess);
}

int EvalIntInWorld(ScriptState* script_state, const char* expression) {
  v8::HandleScope handle_scope(script_state->GetIsolate());
  ScriptEvaluationResult result =
      ClassicScript::CreateUnspecifiedScript(expression)
          ->RunScriptOnScriptStateAndReturnValue(script_state);
  CHECK_EQ(result.GetResultType(),
           ScriptEvaluationResult::ResultType::kSuccess);
  return result.GetSuccessValue()
      ->Int32Value(script_state->GetContext())
      .ToChecked();
}

}  // namespace

class EventTargetTest : public RenderingTest {
 public:
  EventTargetTest()
      : RenderingTest(MakeGarbageCollected<SingleChildLocalFrameClient>()) {}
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

TEST_F(EventTargetTest,
       IsolatedWorldRemoveAttributeDeactivatesContentAttributeEventHandler) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  v8::HandleScope scope(GetDocument().domWindow()->GetIsolate());
  constexpr int kIsolatedWorldId = 1;

  // Cover element, document-forwarded (`onselectionchange`), and
  // window-forwarded (`onresize`) content attributes.
  ClassicScript::CreateUnspecifiedScript(R"JS(
    document.body.innerHTML = '<button id="btn" onclick="1"></button>';
    document.body.setAttribute('onselectionchange', '1');
    document.body.setAttribute('onresize', '1');
  )JS")
      ->RunScriptInIsolatedWorldAndReturnValue(GetDocument().domWindow(),
                                               kIsolatedWorldId);

  Element* btn = GetDocument().getElementById(AtomicString("btn"));
  ASSERT_TRUE(btn);
  ASSERT_EQ(1, btn->NumberOfEventListeners(event_type_names::kClick));
  ASSERT_EQ(1, GetDocument().NumberOfEventListeners(
                   event_type_names::kSelectionchange));
  ASSERT_EQ(1, GetDocument().domWindow()->NumberOfEventListeners(
                   event_type_names::kResize));

  ClassicScript::CreateUnspecifiedScript(R"JS(
    document.getElementById('btn').removeAttribute('onclick');
    document.body.removeAttribute('onselectionchange');
    document.body.removeAttribute('onresize');
  )JS")
      ->RunScriptInIsolatedWorldAndReturnValue(GetDocument().domWindow(),
                                               kIsolatedWorldId);

  EXPECT_EQ(0, btn->NumberOfEventListeners(event_type_names::kClick));
  EXPECT_EQ(0, GetDocument().NumberOfEventListeners(
                   event_type_names::kSelectionchange));
  EXPECT_EQ(0, GetDocument().domWindow()->NumberOfEventListeners(
                   event_type_names::kResize));
}

TEST_F(EventTargetTest,
       DetachedDocumentRemoveAttributeDeactivatesContentAttributeEventHandler) {
  GetDocument().GetSettings()->SetScriptEnabled(true);

  // Detaching the iframe clears its document's ExecutionContext while leaving
  // listeners on already-disconnected nodes intact; removing the content
  // attribute afterwards must still remove the handler before adoption.
  ClassicScript::CreateUnspecifiedScript(R"JS(
    const iframe = document.createElement('iframe');
    document.body.appendChild(iframe);
    iframe.contentDocument.body.innerHTML =
        '<button id="detached-btn" onclick="1"></button>';
    const btn = iframe.contentDocument.getElementById('detached-btn');
    btn.remove();
    iframe.remove();
    btn.removeAttribute('onclick');
    document.body.appendChild(btn);
  )JS")
      ->RunScript(GetDocument().domWindow());

  Element* btn = GetDocument().getElementById(AtomicString("detached-btn"));
  ASSERT_TRUE(btn);
  EXPECT_EQ(0, btn->NumberOfEventListeners(event_type_names::kClick));
}

TEST_F(EventTargetTest,
       IsolatedWorldSetAttributeReplacesContentAttributeEventHandler) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  v8::HandleScope scope(GetDocument().domWindow()->GetIsolate());
  constexpr int kIsolatedWorldId = 1;

  ClassicScript::CreateUnspecifiedScript(R"JS(
    document.body.innerHTML =
        '<button id="btn" onclick="window.clickLog.push(1)"></button>';
    window.clickLog = [];
    document.getElementById('btn').addEventListener(
        'click', () => window.clickLog.push('after'));
  )JS")
      ->RunScript(GetDocument().domWindow());

  ClassicScript::CreateUnspecifiedScript(R"JS(
    const btn = document.getElementById('btn');
    btn.setAttribute('onclick', 'window.clickLog.push(2)');
    btn.setAttribute('onclick', 'window.clickLog.push(3)');
  )JS")
      ->RunScriptInIsolatedWorldAndReturnValue(GetDocument().domWindow(),
                                               kIsolatedWorldId);

  Element* btn = GetDocument().getElementById(AtomicString("btn"));
  ASSERT_TRUE(btn);
  EXPECT_EQ(2, btn->NumberOfEventListeners(event_type_names::kClick));

  ClassicScript::CreateUnspecifiedScript(R"JS(
    document.getElementById('btn').click();
    document.body.dataset.log = window.clickLog.join(',');
  )JS")
      ->RunScript(GetDocument().domWindow());

  EXPECT_EQ(AtomicString("3,after"),
            GetDocument().body()->getAttribute(AtomicString("data-log")));
}

TEST_F(EventTargetTest, IsolatedWorldAndMainWorldEventHandlerIsolation) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  v8::HandleScope scope(GetDocument().domWindow()->GetIsolate());
  constexpr int kIsolatedWorldId = 1;

  ClassicScript::CreateUnspecifiedScript(R"JS(
    window.mainLog = [];
    document.body.innerHTML =
        '<button id="btn" onclick="window.mainLog.push(1)"></button>';
  )JS")
      ->RunScript(GetDocument().domWindow());

  // Content attribute mutations (`removeAttribute` / `setAttribute`) only
  // update the main world's handler slot, whereas IDL `onclick` reads and
  // updates only the isolated world's handler slot.
  ClassicScript::CreateUnspecifiedScript(R"JS(
    const btn = document.getElementById('btn');
    document.body.dataset.initialIsolatedOnclick = String(btn.onclick);

    let isolatedCount = 0;
    btn.onclick = () => { ++isolatedCount; };

    btn.removeAttribute('onclick');
    btn.click();

    btn.setAttribute('onclick', 'window.mainLog.push(2)');
    btn.click();

    btn.onclick = null;
    btn.click();

    document.body.dataset.isolatedCount = String(isolatedCount);
  )JS")
      ->RunScriptInIsolatedWorldAndReturnValue(GetDocument().domWindow(),
                                               kIsolatedWorldId);

  ClassicScript::CreateUnspecifiedScript(R"JS(
    document.body.dataset.mainLog = window.mainLog.join(',');
  )JS")
      ->RunScript(GetDocument().domWindow());

  EXPECT_EQ(AtomicString("null"),
            GetDocument().body()->getAttribute(
                AtomicString("data-initial-isolated-onclick")));
  EXPECT_EQ(AtomicString("2"), GetDocument().body()->getAttribute(
                                   AtomicString("data-isolated-count")));
  EXPECT_EQ(AtomicString("2,2"),
            GetDocument().body()->getAttribute(AtomicString("data-main-log")));
}

TEST_F(EventTargetTest,
       MainWorldOnceListenerPreservedAcrossIsolatedWorldDispatch) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  LocalFrame* frame = GetDocument().GetFrame();
  LocalDOMWindow* window = GetDocument().domWindow();
  ScriptState* main_script_state = ToScriptStateForMainWorld(frame);
  DOMWrapperWorld* isolated_world = DOMWrapperWorld::EnsureIsolatedWorld(
      main_script_state->GetIsolate(), kTestIsolatedWorldId);

  const AtomicString kRestrictedType("worldrestricted");
  RunScriptInWorld(main_script_state, R"JS(
    window.errorCount = 0;
    window.addEventListener('error', () => { window.errorCount++; },
                            {once: true});
    window.restrictedCount = 0;
    window.addEventListener('worldrestricted',
                            () => { window.restrictedCount++; },
                            {once: true});
  )JS");
  ASSERT_EQ(1, window->NumberOfEventListeners(event_type_names::kError));
  ASSERT_EQ(1, window->NumberOfEventListeners(kRestrictedType));

  // Dispatching isolated-world events on the shared window must not invoke,
  // remove, or count main-world `{once: true}` listeners as fired.
  window->DispatchEvent(*ErrorEvent::CreateSanitizedError(isolated_world));
  EXPECT_EQ(0, EvalIntInWorld(main_script_state, "window.errorCount"));
  EXPECT_EQ(1, window->NumberOfEventListeners(event_type_names::kError));

  auto* cross_world_event = MakeGarbageCollected<WorldRestrictedTestEvent>(
      kRestrictedType, isolated_world);
  window->DispatchEvent(*cross_world_event);
  EXPECT_EQ(0, EvalIntInWorld(main_script_state, "window.restrictedCount"));
  EXPECT_EQ(1, window->NumberOfEventListeners(kRestrictedType));
  EXPECT_EQ(0, cross_world_event->done_dispatching_count());

  // Subsequent main-world events must fire each `{once: true}` listener once
  // and then remove it.
  window->DispatchEvent(
      *ErrorEvent::CreateSanitizedError(&main_script_state->World()));
  EXPECT_EQ(1, EvalIntInWorld(main_script_state, "window.errorCount"));
  EXPECT_EQ(0, window->NumberOfEventListeners(event_type_names::kError));

  window->DispatchEvent(
      *ErrorEvent::CreateSanitizedError(&main_script_state->World()));
  EXPECT_EQ(1, EvalIntInWorld(main_script_state, "window.errorCount"));

  auto* same_world_event = MakeGarbageCollected<WorldRestrictedTestEvent>(
      kRestrictedType, &main_script_state->World());
  window->DispatchEvent(*same_world_event);
  EXPECT_EQ(1, EvalIntInWorld(main_script_state, "window.restrictedCount"));
  EXPECT_EQ(0, window->NumberOfEventListeners(kRestrictedType));
  EXPECT_EQ(1, same_world_event->done_dispatching_count());
}

TEST_F(EventTargetTest,
       IsolatedWorldOnceListenerPreservedAcrossMainWorldDispatch) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  LocalFrame* frame = GetDocument().GetFrame();
  LocalDOMWindow* window = GetDocument().domWindow();
  ScriptState* main_script_state = ToScriptStateForMainWorld(frame);
  DOMWrapperWorld* isolated_world = DOMWrapperWorld::EnsureIsolatedWorld(
      main_script_state->GetIsolate(), kTestIsolatedWorldId);
  ScriptState* isolated_script_state = ToScriptState(frame, *isolated_world);

  RunScriptInWorld(isolated_script_state, R"JS(
    window.isolatedErrorCount = 0;
    window.addEventListener('error', () => { window.isolatedErrorCount++; },
                            {once: true});
  )JS");
  ASSERT_EQ(1, window->NumberOfEventListeners(event_type_names::kError));

  // Main-world ErrorEvent must leave the isolated-world `{once: true}`
  // listener intact.
  window->DispatchEvent(
      *ErrorEvent::CreateSanitizedError(&main_script_state->World()));
  EXPECT_EQ(0,
            EvalIntInWorld(isolated_script_state, "window.isolatedErrorCount"));
  EXPECT_EQ(1, window->NumberOfEventListeners(event_type_names::kError));

  // Subsequent isolated-world ErrorEvent fires once and removes the listener.
  window->DispatchEvent(*ErrorEvent::CreateSanitizedError(isolated_world));
  EXPECT_EQ(1,
            EvalIntInWorld(isolated_script_state, "window.isolatedErrorCount"));
  EXPECT_EQ(0, window->NumberOfEventListeners(event_type_names::kError));

  window->DispatchEvent(*ErrorEvent::CreateSanitizedError(isolated_world));
  EXPECT_EQ(1,
            EvalIntInWorld(isolated_script_state, "window.isolatedErrorCount"));
}

TEST_F(EventTargetTest, ObservableWhenSkipsCrossWorldEventsBeforeFiring) {
  GetDocument().GetSettings()->SetScriptEnabled(true);
  LocalFrame* frame = GetDocument().GetFrame();
  LocalDOMWindow* window = GetDocument().domWindow();
  ScriptState* main_script_state = ToScriptStateForMainWorld(frame);
  DOMWrapperWorld* isolated_world = DOMWrapperWorld::EnsureIsolatedWorld(
      main_script_state->GetIsolate(), kTestIsolatedWorldId);

  const AtomicString kRestrictedType("worldrestricted");
  RunScriptInWorld(main_script_state, R"JS(
    window.observedErrors = 0;
    window.when('error').subscribe(() => { window.observedErrors++; });
    window.observedRestricted = 0;
    window.when('worldrestricted').subscribe(
        () => { window.observedRestricted++; });
  )JS");
  ASSERT_EQ(1, window->NumberOfEventListeners(event_type_names::kError));
  ASSERT_EQ(1, window->NumberOfEventListeners(kRestrictedType));

  window->DispatchEvent(*ErrorEvent::CreateSanitizedError(isolated_world));
  EXPECT_EQ(0, EvalIntInWorld(main_script_state, "window.observedErrors"));

  auto* cross_world_event = MakeGarbageCollected<WorldRestrictedTestEvent>(
      kRestrictedType, isolated_world);
  window->DispatchEvent(*cross_world_event);
  EXPECT_EQ(0, EvalIntInWorld(main_script_state, "window.observedRestricted"));
  EXPECT_EQ(0, cross_world_event->done_dispatching_count());

  window->DispatchEvent(
      *ErrorEvent::CreateSanitizedError(&main_script_state->World()));
  EXPECT_EQ(1, EvalIntInWorld(main_script_state, "window.observedErrors"));

  auto* same_world_event = MakeGarbageCollected<WorldRestrictedTestEvent>(
      kRestrictedType, &main_script_state->World());
  window->DispatchEvent(*same_world_event);
  EXPECT_EQ(1, EvalIntInWorld(main_script_state, "window.observedRestricted"));
  EXPECT_EQ(1, same_world_event->done_dispatching_count());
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
