// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/compute_pressure/pressure_observer.h"

#include <memory>
#include <ranges>
#include <tuple>

#include "base/check.h"
#include "base/functional/callback.h"
#include "base/run_loop.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "services/device/public/mojom/pressure_manager.mojom-blink.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/compute_pressure/web_pressure_manager.mojom-blink.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/renderer/bindings/core/v8/native_value_traits.h"
#include "third_party/blink/renderer/bindings/core/v8/script_evaluation_result.h"
#include "third_party/blink/renderer/bindings/core/v8/script_function.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/bindings/core/v8/script_value.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_microtasks_scope.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_pressure_observer.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_pressure_observer_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_pressure_record.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_pressure_state.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/inspector/main_thread_debugger.h"
#include "third_party/blink/renderer/core/inspector/v8_inspector_string.h"
#include "third_party/blink/renderer/core/inspector/v8_session_holder.h"
#include "third_party/blink/renderer/core/script/classic_script.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/modules/compute_pressure/pressure_observer_test_utils.h"
#include "third_party/blink/renderer/modules/compute_pressure/pressure_record.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/bindings/v8_binding.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/wtf_size_t.h"
#include "v8/include/v8-inspector.h"
#include "v8/include/v8.h"

using device::mojom::blink::PressureState;

namespace blink {

namespace {

using device::mojom::blink::PressureManagerAddClientResult;

// Constants to modify ChangeRateMonitor settings for deterministic test.
constexpr uint64_t kChangeCount = 2;
constexpr base::TimeDelta kDelayTime = base::Seconds(1);
constexpr base::TimeDelta kPenaltyDuration = base::Seconds(4);

class ClosureRunnerCallable final : public ScriptFunction {
 public:
  explicit ClosureRunnerCallable(base::OnceClosure callback)
      : callback_(std::move(callback)) {}

  ScriptValue Call(ScriptState*, ScriptValue) override {
    if (callback_) {
      std::move(callback_).Run();
    }
    return ScriptValue();
  }

 private:
  base::OnceClosure callback_;
};

// Helper class for WaitForPromiseFulfillment(). It provides a
// function that invokes |callback| when a ScriptPromise is resolved.
class ThenClosureRunner final
    : public ThenCallable<IDLUndefined, ThenClosureRunner> {
 public:
  explicit ThenClosureRunner(base::OnceClosure callback)
      : callback_(std::move(callback)) {}

  void React(ScriptState*) {
    if (callback_) {
      std::move(callback_).Run();
    }
  }

 private:
  base::OnceClosure callback_;
};

// Helper class expected to be used as a PressureObserver callback (i.e.
// PressureUpdateCallback). When invoked, it takes the |changes| array passed as
// a first argument to the callback and stores its elements, which can later be
// retrieved by the pressure_records() method.
//
// This is similar to the following in JS:
//
// let pressure_records = [];
// const PressureRecordAccumulator = (changes) => {
//   pressure_records = pressure_records.concat(changes);
// }
// /* Later on */
// const observer = new PressureObserver(PressureRecordAccumulator);
class PressureRecordAccumulator final : public ScriptFunction {
 public:
  ScriptValue Call(ScriptState*, ScriptValue script_value) override {
    {
      NonThrowableExceptionState exception_state;
      const auto& updates =
          NativeValueTraits<IDLSequence<PressureRecord>>::NativeValue(
              script_value.GetIsolate(), script_value.V8Value(),
              exception_state);
      pressure_records_.append_range(updates);
    }
    return ScriptValue();
  }

  const auto& pressure_records() const { return pressure_records_; }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(pressure_records_);
    ScriptFunction::Trace(visitor);
  }

 private:
  HeapVector<Member<PressureRecord>> pressure_records_;
};

void WaitForPromiseFulfillment(ScriptState* script_state,
                               ScriptPromise<IDLUndefined> promise) {
  base::RunLoop run_loop;
  promise.Then(script_state,
               MakeGarbageCollected<ThenClosureRunner>(run_loop.QuitClosure()));
  // Execute pending microtasks, otherwise it can take a few seconds for the
  // promise to resolve.
  script_state->GetContext()->GetMicrotaskQueue()->PerformCheckpoint(
      script_state->GetIsolate());
  run_loop.Run();
}

class NoOpInspectorChannel final : public v8_inspector::V8Inspector::Channel {
 public:
  void sendResponse(int, std::unique_ptr<v8_inspector::StringBuffer>) override {
  }
  void sendNotification(std::unique_ptr<v8_inspector::StringBuffer>) override {}
  void flushProtocolNotifications() override {}
};

// Connects an in-process V8InspectorSession with pause-on-uncaught enabled so
// Error.prepareStackTrace runs synchronously when DOMException is constructed
// for a handler-less rejected promise.
class ScopedPauseOnExceptionsSession final {
  STACK_ALLOCATED();

 public:
  ScopedPauseOnExceptionsSession(v8::Isolate* isolate, LocalFrame& frame)
      : isolate_(isolate) {
    MainThreadDebugger* debugger = MainThreadDebugger::Instance(isolate_);
    session_ = V8SessionHolder(debugger->GetV8Inspector()->connectShared(
        debugger->ContextGroupId(&frame), &channel_, v8_inspector::StringView(),
        v8_inspector::V8Inspector::kFullyTrusted,
        v8_inspector::V8Inspector::kNotWaitingForDebugger));
    session_->dispatchProtocolMessage(
        ToV8InspectorStringView(R"({"id":1,"method":"Debugger.enable"})"));
    session_->dispatchProtocolMessage(ToV8InspectorStringView(
        R"({"id":2,"method":"Debugger.setPauseOnExceptions","params":{"state":"uncaught"}})"));
  }

  ScopedPauseOnExceptionsSession(const ScopedPauseOnExceptionsSession&) =
      delete;
  ScopedPauseOnExceptionsSession& operator=(
      const ScopedPauseOnExceptionsSession&) = delete;

  ~ScopedPauseOnExceptionsSession() {
    session_->stop();
    session_.reset();
    MainThreadDebugger* debugger = MainThreadDebugger::Instance(isolate_);
    if (debugger && debugger->IsPaused()) {
      static_cast<v8_inspector::V8InspectorClient*>(debugger)
          ->quitMessageLoopOnPause();
    }
  }

 private:
  v8::Isolate* isolate_;
  NoOpInspectorChannel channel_;
  V8SessionHolder session_;
};

// RAII test helper that installs a V8 PromiseHook for kResolve to
// synchronously invoke `js_hook` with microtasks suppressed whenever a promise
// settles. Only one instance may be active at a time.
class ScopedPromiseResolveHook final {
  STACK_ALLOCATED();

 public:
  ScopedPromiseResolveHook(ScriptState* script_state,
                           v8::Local<v8::Function> js_hook)
      : script_state_(script_state), js_hook_(js_hook) {
    CHECK(!active_instance_);
    active_instance_ = this;
    script_state_->GetIsolate()->SetPromiseHook(&HookCallback);
  }

  ScopedPromiseResolveHook(const ScopedPromiseResolveHook&) = delete;
  ScopedPromiseResolveHook& operator=(const ScopedPromiseResolveHook&) = delete;

  ~ScopedPromiseResolveHook() {
    script_state_->GetIsolate()->SetPromiseHook(nullptr);
    active_instance_ = nullptr;
  }

 private:
  static void HookCallback(v8::PromiseHookType type,
                           v8::Local<v8::Promise> promise,
                           v8::Local<v8::Value> /*parent*/) {
    if (type != v8::PromiseHookType::kResolve) {
      return;
    }
    ASSERT_TRUE(active_instance_);
    ScriptState* script_state = active_instance_->script_state_;
    ScriptState::Scope scope(script_state);
    v8::MicrotasksScope microtasks_scope(
        script_state->GetContext(), v8::MicrotasksScope::kDoNotRunMicrotasks);
    v8::TryCatch try_catch(script_state->GetIsolate());
    v8::Local<v8::Value> arg = promise;
    std::ignore = active_instance_->js_hook_->Call(
        script_state->GetContext(), v8::Undefined(script_state->GetIsolate()),
        1, &arg);
    EXPECT_FALSE(try_catch.HasCaught());
  }

  static ScopedPromiseResolveHook* active_instance_;
  ScriptState* script_state_;
  v8::Local<v8::Function> js_hook_;
};

ScopedPromiseResolveHook* ScopedPromiseResolveHook::active_instance_ = nullptr;

v8::Local<v8::Value> EvalClassicScript(ScriptState* script_state,
                                       const char* source) {
  ScriptEvaluationResult result =
      ClassicScript::CreateUnspecifiedScript(String(source))
          ->RunScriptOnScriptStateAndReturnValue(script_state);
  EXPECT_EQ(result.GetResultType(),
            ScriptEvaluationResult::ResultType::kSuccess);
  return result.GetSuccessValueOrEmpty();
}

v8::Local<v8::Value> EvalClassicScript(ComputePressureTestingContext& scope,
                                       const char* script) {
  return EvalClassicScript(scope.GetScriptState(), script);
}

v8::Local<v8::Value> EvalGlobalProperty(ScriptState* script_state,
                                        const char* property_name) {
  v8::Local<v8::Context> context = script_state->GetContext();
  return context->Global()
      ->Get(context, V8String(script_state->GetIsolate(), property_name))
      .ToLocalChecked();
}

bool GetGlobalBool(ScriptState* script_state, const char* property_name) {
  return EvalGlobalProperty(script_state, property_name)
      ->BooleanValue(script_state->GetIsolate());
}

bool GetGlobalBool(ComputePressureTestingContext& scope,
                   const char* property_name) {
  return GetGlobalBool(scope.GetScriptState(), property_name);
}

int GetGlobalInt(ScriptState* script_state, const char* property_name) {
  return EvalGlobalProperty(script_state, property_name)
      ->Int32Value(script_state->GetContext())
      .FromJust();
}

int GetGlobalInt(ComputePressureTestingContext& scope,
                 const char* property_name) {
  return GetGlobalInt(scope.GetScriptState(), property_name);
}

void SetGlobalInt(ScriptState* script_state,
                  const char* property_name,
                  int value) {
  v8::Local<v8::Context> context = script_state->GetContext();
  ASSERT_TRUE(context->Global()
                  ->Set(context,
                        V8String(script_state->GetIsolate(), property_name),
                        v8::Integer::New(script_state->GetIsolate(), value))
                  .FromJust());
}

// Shared helper verifying that calling observe() re-entrantly while a prior
// observe() promise is rejecting does not get dropped when the manager resets
// state. See https://crbug.com/584312716.
void RunReobserveDuringRejectionTest(
    base::OnceCallback<void(FakePressureService&)> trigger_rejection) {
  test::TaskEnvironment task_environment;
  FakePressureService pressure_service;
  pressure_service.SetShouldDeferAddClient(true);
  ComputePressureTestingContext scope(&pressure_service,
                                      KURL("https://example.test/"));

  // Start an initial observe() call whose AddClient reply is deferred.
  EvalClassicScript(scope, R"JS(
    globalThis.firstRejected = false;
    globalThis.secondResolved = false;
    globalThis.secondRejected = false;
    globalThis.reentered = false;
    globalThis.obs = new PressureObserver(() => {});
    globalThis.p1 = globalThis.obs.observe('cpu').then(
        () => {},
        (e) => { globalThis.firstRejected = (e.name === 'NotSupportedError'); });
  )JS");

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return pressure_service.HasPendingAddClientCallbacks(); }));

  // Re-enter observe() synchronously when the first promise settles.
  v8::Local<v8::Value> hook_val = EvalClassicScript(scope, R"JS(
    (() => {
      if (!globalThis.reentered) {
        globalThis.reentered = true;
        globalThis.p2 = globalThis.obs.observe('cpu').then(
            () => { globalThis.secondResolved = true; },
            () => { globalThis.secondRejected = true; });
      }
    })
  )JS");
  ASSERT_TRUE(hook_val->IsFunction());
  {
    ScopedPromiseResolveHook resolve_hook(scope.GetScriptState(),
                                          hook_val.As<v8::Function>());
    // Trigger the rejection path; the hook runs during promise settlement.
    std::move(trigger_rejection).Run(pressure_service);
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return pressure_service.HasPendingAddClientCallbacks(); }));
    scope.PerformMicrotaskCheckpoint();
  }

  // The first promise should have rejected, and the re-entrant observe() must
  // remain pending with exactly one AddClient IPC in flight.
  EXPECT_TRUE(GetGlobalBool(scope, "reentered"));
  EXPECT_TRUE(GetGlobalBool(scope, "firstRejected"));
  EXPECT_FALSE(GetGlobalBool(scope, "secondRejected"));
  EXPECT_FALSE(GetGlobalBool(scope, "secondResolved"));
  ASSERT_EQ(pressure_service.PendingAddClientCallbackCount(), 1u);

  // Fulfill the second AddClient request and verify the new promise resolves.
  pressure_service.RespondToNextAddClient(PressureManagerAddClientResult::kOk);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    scope.PerformMicrotaskCheckpoint();
    return GetGlobalBool(scope, "secondResolved") ||
           GetGlobalBool(scope, "secondRejected");
  }));

  EXPECT_TRUE(GetGlobalBool(scope, "secondResolved"));
  EXPECT_FALSE(GetGlobalBool(scope, "secondRejected"));

  EvalClassicScript(scope, "globalThis.obs.disconnect();");
  ThreadState::Current()->CollectAllGarbageForTesting();
}

enum class ExpectedStaleCallback { kNone, kPresent };
enum class ExpectedFreshOutcome { kResolve, kReject };

// Shared helper verifying that when two observers share a pending AddClient
// request that fails, and settling the first observer synchronously re-observes
// both, draining all pending resolvers before resetting/rejecting ensures the
// original pair rejects exactly once while the new pair stays pending (ignoring
// any stale pre-disconnect AddClient reply when `expected_stale_callback` is
// `ExpectedStaleCallback::kPresent`) and resolves on the subsequent AddClient
// reply. See https://crbug.com/584312716.
void RunCrossObserverReobserveDuringErrorTest(
    base::OnceCallback<void(FakePressureService&)> trigger_error,
    ExpectedStaleCallback expected_stale_callback =
        ExpectedStaleCallback::kNone) {
  const bool expect_stale_callback =
      expected_stale_callback == ExpectedStaleCallback::kPresent;
  test::TaskEnvironment task_environment;
  FakePressureService pressure_service;
  pressure_service.SetShouldDeferAddClient(true);
  ComputePressureTestingContext scope(&pressure_service,
                                      KURL("https://example.test/"));

  // Register two observers on 'cpu' sharing a single deferred AddClient call.
  EvalClassicScript(scope, R"JS(
    globalThis.p1RejectedCount = 0;
    globalThis.p2RejectedCount = 0;
    globalThis.p2NewRejectedCount = 0;
    globalThis.p2NewResolvedCount = 0;
    globalThis.p1NewResolvedCount = 0;
    globalThis.reentered = false;
    globalThis.obs1 = new PressureObserver(() => {});
    globalThis.obs2 = new PressureObserver(() => {});
    globalThis.p1 = globalThis.obs1.observe('cpu').then(
        () => {},
        (e) => {
          if (e.name === 'NotSupportedError') globalThis.p1RejectedCount++;
        });
    globalThis.p2 = globalThis.obs2.observe('cpu').then(
        () => {},
        (e) => {
          if (e.name === 'NotSupportedError') globalThis.p2RejectedCount++;
        });
  )JS");

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return pressure_service.HasPendingAddClientCallbacks(); }));

  // Re-observe both observers synchronously when the first promise settles.
  v8::Local<v8::Value> hook_val = EvalClassicScript(scope, R"JS(
    (() => {
      if (!globalThis.reentered) {
        globalThis.reentered = true;
        globalThis.p1New = globalThis.obs1.observe('cpu').then(
            () => { globalThis.p1NewResolvedCount++; },
            () => {});
        globalThis.p2New = globalThis.obs2.observe('cpu').then(
            () => { globalThis.p2NewResolvedCount++; },
            () => { globalThis.p2NewRejectedCount++; });
      }
    })
  )JS");
  ASSERT_TRUE(hook_val->IsFunction());
  // For a client-only disconnect, the pre-disconnect AddClient callback stays
  // pending alongside the new request (2 pending callbacks total).
  const wtf_size_t expected_pending_callback_count =
      expect_stale_callback ? 2u : 1u;
  {
    ScopedPromiseResolveHook resolve_hook(scope.GetScriptState(),
                                          hook_val.As<v8::Function>());
    // Trigger the failure path for this test case.
    std::move(trigger_error).Run(pressure_service);

    // Wait until both original promises have rejected and the re-entrant
    // observe() calls have queued a single new AddClient request.
    ASSERT_TRUE(base::test::RunUntil([&]() {
      scope.PerformMicrotaskCheckpoint();
      return GetGlobalBool(scope, "reentered") &&
             GetGlobalInt(scope, "p1RejectedCount") == 1 &&
             GetGlobalInt(scope, "p2RejectedCount") == 1 &&
             pressure_service.PendingAddClientCallbackCount() ==
                 expected_pending_callback_count;
    }));
  }

  // Critical invariant: neither new promise may be settled by the first error
  // or disconnect, and only the expected AddClient callbacks should be pending.
  EXPECT_TRUE(GetGlobalBool(scope, "reentered"));
  EXPECT_EQ(GetGlobalInt(scope, "p1RejectedCount"), 1);
  EXPECT_EQ(GetGlobalInt(scope, "p2RejectedCount"), 1);
  EXPECT_EQ(GetGlobalInt(scope, "p2NewRejectedCount"), 0);
  EXPECT_EQ(GetGlobalInt(scope, "p2NewResolvedCount"), 0);
  EXPECT_EQ(GetGlobalInt(scope, "p1NewResolvedCount"), 0);
  ASSERT_EQ(pressure_service.PendingAddClientCallbackCount(),
            expected_pending_callback_count);

  if (expect_stale_callback) {
    // Respond to and ignore the stale AddClient callback from before
    // DisconnectClientRemote(), leaving only the re-observed AddClient pending.
    pressure_service.RespondToNextAddClient(
        PressureManagerAddClientResult::kOk);
    test::RunPendingTasks();
    scope.PerformMicrotaskCheckpoint();
    EXPECT_EQ(GetGlobalInt(scope, "p1NewResolvedCount"), 0);
    EXPECT_EQ(GetGlobalInt(scope, "p2NewResolvedCount"), 0);
    EXPECT_EQ(GetGlobalInt(scope, "p2NewRejectedCount"), 0);
    ASSERT_EQ(pressure_service.PendingAddClientCallbackCount(), 1u);
  }

  // Fulfill the new AddClient request and confirm both new promises resolve.
  pressure_service.RespondToNextAddClient(PressureManagerAddClientResult::kOk);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    scope.PerformMicrotaskCheckpoint();
    return GetGlobalInt(scope, "p1NewResolvedCount") == 1 &&
           (GetGlobalInt(scope, "p2NewResolvedCount") == 1 ||
            GetGlobalInt(scope, "p2NewRejectedCount") == 1);
  }));

  EXPECT_EQ(GetGlobalInt(scope, "p1NewResolvedCount"), 1);
  EXPECT_EQ(GetGlobalInt(scope, "p2NewResolvedCount"), 1);
  EXPECT_EQ(GetGlobalInt(scope, "p2NewRejectedCount"), 0);

  EvalClassicScript(scope, R"JS(
    globalThis.obs1.disconnect();
    globalThis.obs2.disconnect();
  )JS");
  pressure_service.Reset();
  test::RunPendingTasks();
  EXPECT_EQ(pressure_service.PendingAddClientCallbackCount(), 0u);
  ThreadState::Current()->CollectAllGarbageForTesting();
}

// Shared helper verifying that after unobserving and immediately re-observing
// while an initial AddClient call is still in flight, the stale reply from the
// first call is ignored and only the fresh reply settles the new observe()
// promise. See https://crbug.com/584312716.
void RunStaleAddClientReplyTest(PressureManagerAddClientResult stale_result,
                                PressureManagerAddClientResult fresh_result,
                                ExpectedFreshOutcome expected_fresh_outcome) {
  const bool expect_resolved =
      expected_fresh_outcome == ExpectedFreshOutcome::kResolve;
  test::TaskEnvironment task_environment;
  FakePressureService pressure_service;
  pressure_service.SetShouldDeferAddClient(true);
  ComputePressureTestingContext scope(&pressure_service,
                                      KURL("https://example.test/"));

  // Start an initial observe() whose AddClient reply is deferred.
  EvalClassicScript(scope, R"JS(
    globalThis.obs = new PressureObserver(() => {});
    globalThis.staleAborted = false;
    globalThis.freshResolved = false;
    globalThis.freshRejected = false;
    globalThis.freshNotSupported = false;
    globalThis.pStale = globalThis.obs.observe('cpu').then(
        () => {},
        (e) => { globalThis.staleAborted = (e.name === 'AbortError'); });
  )JS");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return pressure_service.HasPendingAddClientCallbacks(); }));

  // Unobserve (aborting pStale) and immediately re-observe (queuing a second
  // AddClient request) before the first reply arrives.
  EvalClassicScript(scope, R"JS(
    globalThis.obs.unobserve('cpu');
    globalThis.pFresh = globalThis.obs.observe('cpu').then(
        () => { globalThis.freshResolved = true; },
        (e) => {
          globalThis.freshRejected = true;
          globalThis.freshNotSupported = (e.name === 'NotSupportedError');
        });
  )JS");
  ASSERT_TRUE(base::test::RunUntil([&]() {
    scope.PerformMicrotaskCheckpoint();
    return GetGlobalBool(scope, "staleAborted") &&
           pressure_service.PendingAddClientCallbackCount() == 2u;
  }));

  // The stale reply is ignored and must not settle or reset the fresh
  // observe() attempt.
  pressure_service.RespondToNextAddClient(stale_result);
  test::RunPendingTasks();
  scope.PerformMicrotaskCheckpoint();
  EXPECT_FALSE(GetGlobalBool(scope, "freshResolved"));
  EXPECT_FALSE(GetGlobalBool(scope, "freshRejected"));
  EXPECT_FALSE(GetGlobalBool(scope, "freshNotSupported"));
  ASSERT_EQ(pressure_service.PendingAddClientCallbackCount(), 1u);

  // The fresh reply settles the active observe() attempt as expected.
  pressure_service.RespondToNextAddClient(fresh_result);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    scope.PerformMicrotaskCheckpoint();
    return GetGlobalBool(scope, "freshResolved") ||
           GetGlobalBool(scope, "freshRejected");
  }));
  EXPECT_EQ(GetGlobalBool(scope, "freshResolved"), expect_resolved);
  EXPECT_EQ(GetGlobalBool(scope, "freshRejected"), !expect_resolved);
  EXPECT_EQ(GetGlobalBool(scope, "freshNotSupported"), !expect_resolved);

  EvalClassicScript(scope, "globalThis.obs.disconnect();");
  test::RunPendingTasks();
  EXPECT_EQ(pressure_service.PendingAddClientCallbackCount(), 0u);
  ThreadState::Current()->CollectAllGarbageForTesting();
}

}  // namespace

TEST(PressureObserverTest, RateObfuscationMitigation) {
  test::TaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);

  FakePressureService pressure_service;
  ComputePressureTestingContext scope(&pressure_service);

  auto* pressure_record_accumulator =
      MakeGarbageCollected<PressureRecordAccumulator>();
  auto* callback = V8PressureUpdateCallback::Create(
      pressure_record_accumulator->ToV8Function(scope.GetScriptState()));

  constexpr size_t kNumPressureStates =
      static_cast<size_t>(PressureState::kMaxValue) + 1U;
  constexpr std::array<device::mojom::blink::PressureState, kNumPressureStates>
      kPressureStates = {
          PressureState::kNominal,
          PressureState::kFair,
          PressureState::kSerious,
          PressureState::kCritical,
      };
  constexpr base::TimeDelta kSamplingInterval = base::Milliseconds(200);
  constexpr base::TimeDelta kSmallInterval = base::Milliseconds(100);

  auto* observer = PressureObserver::Create(callback);
  // Add 1 to kNumPressureStats because we want to initially send kNumPressure
  // updates without triggering the rate obfuscation mitigations.
  observer->change_rate_monitor_for_testing()
      .set_change_count_threshold_for_testing(kNumPressureStates + 1U);
  observer->change_rate_monitor_for_testing().set_penalty_duration_for_testing(
      kPenaltyDuration);

  auto* options = PressureObserverOptions::Create();
  options->setSampleInterval(kSamplingInterval.InMilliseconds());
  auto promise = observer->observe(
      scope.GetScriptState(), V8PressureSource(V8PressureSource::Enum::kCpu),
      options, scope.GetExceptionState());
  WaitForPromiseFulfillment(scope.GetScriptState(), promise);

  // Fast-forward by any positive amount of time just so that any
  // base::TimeTicks::Now() invocation differs from the original value recorded
  // by ChangeRateMonitor when it was created by PressureObserver.
  task_environment.FastForwardBy(kSmallInterval);

  const auto& pressure_records =
      pressure_record_accumulator->pressure_records();

  // First test sending updates without triggering the rate obfuscation
  // mitigation. We send kNumPressureStates updates and verify that they were
  // sent without delay.
  {
    for (wtf_size_t i = 0; i < kPressureStates.size(); ++i) {
      // None of these updates trigger the rate obfuscation mitigations because
      // of the value we passed to set_change_count_threshold_for_testing(), so
      // they are all dispatched immediately even if we do not advance time.
      EXPECT_EQ(pressure_records.size(), i);
      const auto& state = kPressureStates[i];
      pressure_service.SendUpdate(mojom::blink::WebPressureUpdate::New(
          device::mojom::blink::PressureSource::kCpu, state,
          base::TimeTicks::Now()));
      task_environment.FastForwardBy(base::Milliseconds(0));
      EXPECT_EQ(pressure_records.size(), i + 1);

      // Advance time nonetheless so that the next update is sent with a more
      // recent timestamp.
      task_environment.FastForwardBy(kSamplingInterval);
    }
    ASSERT_EQ(pressure_records.size(), kNumPressureStates);

    // While here, check that PressureRecord.time is recorded properly for each
    // update. The difference between each timestamp should be
    // kSamplingInterval, which is how much we fast-forwarded by in the loop
    // above.
    for (auto [curr, next] : std::views::pairwise(pressure_records)) {
      EXPECT_EQ(next->time() - curr->time(),
                kSamplingInterval.InMilliseconds());
    }
  }

  // Test the rate obfuscation mitigation. At this point, we have sent
  // kNumPressureStates updates and therefore activated the rate obfuscation
  // mitigation for future updates.
  {
    const wtf_size_t original_callback_count = pressure_records.size();

    // This update will not be sent immediately and will be queued by the rate
    // obfuscation code instead.
    pressure_service.SendUpdate(mojom::blink::WebPressureUpdate::New(
        device::mojom::blink::PressureSource::kCpu, PressureState::kNominal,
        base::TimeTicks::Now()));
    task_environment.FastForwardBy(base::Milliseconds(0));
    EXPECT_EQ(pressure_records.size(), original_callback_count);

    // Advancing by a delta smaller than kPenaltyDuration (4000ms) also does
    // not send any updates.
    task_environment.FastForwardBy(kSamplingInterval);
    EXPECT_EQ(pressure_records.size(), original_callback_count);

    // Test the what happens when an update is sent while we are already under
    // penalty: the new update must replace the previously queued one.
    pressure_service.SendUpdate(mojom::blink::WebPressureUpdate::New(
        device::mojom::blink::PressureSource::kCpu, PressureState::kFair,
        base::TimeTicks::Now()));
    // If we advance another 200ms, we are still 3600s short of the penalty
    // duration, after which we will finally send an update.
    task_environment.FastForwardBy(kSamplingInterval);
    EXPECT_EQ(pressure_records.size(), original_callback_count);
    // Advance the remaining 3600s to get out of the penalty. This is
    // kPenaltyDuration minus the two FastForwardBy(kSamplingInterval) calls we
    // have made.
    task_environment.FastForwardBy(kPenaltyDuration - kSamplingInterval * 2);
    const wtf_size_t new_callback_count = original_callback_count + 1U;
    ASSERT_EQ(pressure_records.size(), new_callback_count);

    // Verify that the update sent is the second one, not the first.
    // We compare strings to make the output easier to compare in case of error.
    EXPECT_EQ(pressure_records.back()->state().AsString(),
              V8PressureState(V8PressureState::Enum::kFair).AsString());
    // This update was sent after fast-forwarding by 100ms once and by 200ms 5
    // times.
    EXPECT_EQ(pressure_records.back()->time(),
              (kSmallInterval + (5 * kSamplingInterval)).InMilliseconds());
  }

  // Check that the rate obfuscation mitigation has been reset and not in place
  // anymore.
  {
    const wtf_size_t original_callback_count = pressure_records.size();

    // Send an update and verify it has been delivered with no delay again.
    pressure_service.SendUpdate(mojom::blink::WebPressureUpdate::New(
        device::mojom::blink::PressureSource::kCpu, PressureState::kSerious,
        base::TimeTicks::Now()));
    task_environment.FastForwardBy(base::Milliseconds(0));
    EXPECT_EQ(pressure_records.size(), original_callback_count + 1U);
    EXPECT_EQ(pressure_records.back()->state().AsString(),
              V8PressureState(V8PressureState::Enum::kSerious).AsString());
  }

  observer->disconnect();
}

TEST(PressureObserverTest, PressureObserverDisconnectBeforePenaltyEnd) {
  test::TaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);

  FakePressureService pressure_service;
  ComputePressureTestingContext scope(&pressure_service);

  base::RunLoop callback_run_loop;

  auto* callback_function = MakeGarbageCollected<ClosureRunnerCallable>(
      callback_run_loop.QuitClosure());
  auto* callback = V8PressureUpdateCallback::Create(
      callback_function->ToV8Function(scope.GetScriptState()));

  V8PressureSource source(V8PressureSource::Enum::kCpu);
  auto* options = PressureObserverOptions::Create();
  auto* observer = PressureObserver::Create(callback);
  auto promise = observer->observe(scope.GetScriptState(), source, options,
                                   scope.GetExceptionState());

  WaitForPromiseFulfillment(scope.GetScriptState(), promise);

  observer->change_rate_monitor_for_testing().set_change_count_threshold_for_testing(
      kChangeCount);
  observer->change_rate_monitor_for_testing().set_penalty_duration_for_testing(
      kPenaltyDuration);

  // First update.
  task_environment.FastForwardBy(kDelayTime);
  pressure_service.SendUpdate(mojom::blink::WebPressureUpdate::New(
      device::mojom::blink::PressureSource::kCpu, PressureState::kCritical,
      base::TimeTicks::Now()));

  callback_run_loop.Run();

  // Second update triggering the penalty.
  task_environment.FastForwardBy(kDelayTime);
  pressure_service.SendUpdate(mojom::blink::WebPressureUpdate::New(
      device::mojom::blink::PressureSource::kCpu, PressureState::kNominal,
      base::TimeTicks::Now()));
  // The number of seconds here should not exceed the penalty time, we just
  // want to run some code like OnUpdate() but not the pending delayed task
  // that it should have created.
  task_environment.FastForwardBy(kDelayTime);

  observer->disconnect();
  // This should not crash.
  // The number of seconds here together with the previous FastForwardBy() call
  // needs to exceed the chosen penalty time.
  task_environment.FastForwardBy(kPenaltyDuration);
}

TEST(PressureObserverTest, PressureObserverUnobserveBeforePenaltyEnd) {
  test::TaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);

  FakePressureService pressure_service;
  ComputePressureTestingContext scope(&pressure_service);

  base::RunLoop callback_run_loop;

  auto* callback_function = MakeGarbageCollected<ClosureRunnerCallable>(
      callback_run_loop.QuitClosure());
  auto* callback = V8PressureUpdateCallback::Create(
      callback_function->ToV8Function(scope.GetScriptState()));

  V8PressureSource source(V8PressureSource::Enum::kCpu);
  auto* options = PressureObserverOptions::Create();
  auto* observer = PressureObserver::Create(callback);
  auto promise = observer->observe(scope.GetScriptState(), source, options,
                                   scope.GetExceptionState());

  WaitForPromiseFulfillment(scope.GetScriptState(), promise);

  observer->change_rate_monitor_for_testing().set_change_count_threshold_for_testing(
      kChangeCount);
  observer->change_rate_monitor_for_testing().set_penalty_duration_for_testing(
      kPenaltyDuration);

  // First update.
  task_environment.FastForwardBy(kDelayTime);
  pressure_service.SendUpdate(mojom::blink::WebPressureUpdate::New(
      device::mojom::blink::PressureSource::kCpu, PressureState::kNominal,
      base::TimeTicks::Now()));

  callback_run_loop.Run();

  // Second update triggering the penalty.
  task_environment.FastForwardBy(kDelayTime);
  pressure_service.SendUpdate(mojom::blink::WebPressureUpdate::New(
      device::mojom::blink::PressureSource::kCpu, PressureState::kCritical,
      base::TimeTicks::Now()));
  // The number of seconds here should not exceed the penalty time, we just
  // want to run some code like OnUpdate() but not the pending delayed task
  // that it should have created.
  task_environment.FastForwardBy(kDelayTime);

  observer->unobserve(source);
  // This should not crash.
  // The number of seconds here together with the previous FastForwardBy() call
  // needs to exceed the chosen penalty time.
  task_environment.FastForwardBy(kPenaltyDuration);
}

TEST(PressureObserverTest, DisconnectDuringUncaughtRejection) {
  test::TaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);

  {
    FakePressureService pressure_service;
    ComputePressureTestingContext scope(&pressure_service,
                                        KURL("https://example.com/"));
    ScopedPauseOnExceptionsSession debugger_session(scope.GetIsolate(),
                                                    scope.GetFrame());

    // Exceed 16 entries so HeapHashSet grows to a 64-bucket backing and
    // exercises backing re-allocation/freeing during re-entrant disconnect().
    constexpr int kPendingObserveCount = 17;
    SetGlobalInt(scope.GetScriptState(), "pendingCount", kPendingObserveCount);

    EvalClassicScript(scope.GetScriptState(), R"JS(
      globalThis.reentered = false;
      globalThis.recordsDuringReentry = -1;
      globalThis.abortRejections = 0;
      globalThis.pendingPromises = [];
      globalThis.obs = new PressureObserver(() => {});
    )JS");

    task_environment.FastForwardBy(kDelayTime);

    EvalClassicScript(scope.GetScriptState(), R"JS(
      for (let i = 0; i < globalThis.pendingCount; ++i) {
        globalThis.pendingPromises.push(globalThis.obs.observe('cpu'));
      }
    )JS");

    PressureObserver* observer = V8PressureObserver::ToWrappable(
        scope.GetIsolate(), EvalGlobalProperty(scope.GetScriptState(), "obs"));
    ASSERT_NE(observer, nullptr);
    observer->OnUpdate(scope.DomWindow(), V8PressureSource::Enum::kCpu,
                       V8PressureState::Enum::kCritical, 100.0);

    EvalClassicScript(scope.GetScriptState(), R"JS(
      Error.prepareStackTrace = () => {
        if (!globalThis.reentered) {
          globalThis.reentered = true;
          globalThis.recordsDuringReentry =
              globalThis.obs.takeRecords().length;
          globalThis.obs.disconnect();
        }
        return '';
      };

      globalThis.obs.disconnect();
      Error.prepareStackTrace = undefined;
      for (const p of globalThis.pendingPromises) {
        p.catch(e => {
          if (e && e.name === 'AbortError') {
            globalThis.abortRejections++;
          }
        });
      }
    )JS");

    scope.PerformMicrotaskCheckpoint();

    EXPECT_TRUE(GetGlobalBool(scope.GetScriptState(), "reentered"));
    EXPECT_EQ(0, GetGlobalInt(scope.GetScriptState(), "recordsDuringReentry"));
    EXPECT_EQ(kPendingObserveCount,
              GetGlobalInt(scope.GetScriptState(), "abortRejections"));
  }

  ThreadState::Current()->CollectAllGarbageForTesting(
      cppgc::EmbedderStackState::kNoHeapPointers);
}

TEST(PressureObserverTest, UnobserveAndReobserveDuringUncaughtRejection) {
  test::TaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);

  {
    FakePressureService pressure_service;
    ComputePressureTestingContext scope(&pressure_service,
                                        KURL("https://example.com/"));
    ScopedPauseOnExceptionsSession debugger_session(scope.GetIsolate(),
                                                    scope.GetFrame());

    constexpr int kPendingObserveCount = 4;
    SetGlobalInt(scope.GetScriptState(), "pendingCount", kPendingObserveCount);

    EvalClassicScript(scope.GetScriptState(), R"JS(
      globalThis.reentered = false;
      globalThis.recordsDuringReentry = -1;
      globalThis.reobserveResolved = false;
      globalThis.reobserveRejected = false;
      globalThis.abortRejections = 0;
      globalThis.pendingPromises = [];
      globalThis.obs = new PressureObserver(() => {});
    )JS");

    task_environment.FastForwardBy(kDelayTime);

    EvalClassicScript(scope.GetScriptState(), R"JS(
      for (let i = 0; i < globalThis.pendingCount; ++i) {
        globalThis.pendingPromises.push(globalThis.obs.observe('cpu'));
      }
    )JS");

    PressureObserver* observer = V8PressureObserver::ToWrappable(
        scope.GetIsolate(), EvalGlobalProperty(scope.GetScriptState(), "obs"));
    ASSERT_NE(observer, nullptr);
    observer->OnUpdate(scope.DomWindow(), V8PressureSource::Enum::kCpu,
                       V8PressureState::Enum::kCritical, 100.0);

    EvalClassicScript(scope.GetScriptState(), R"JS(
      Error.prepareStackTrace = () => {
        if (!globalThis.reentered) {
          globalThis.reentered = true;
          globalThis.recordsDuringReentry =
              globalThis.obs.takeRecords().length;
          globalThis.obs.unobserve('cpu');
          globalThis.obs.observe('cpu').then(
              () => { globalThis.reobserveResolved = true; },
              () => { globalThis.reobserveRejected = true; });
        }
        return '';
      };

      globalThis.obs.unobserve('cpu');
      Error.prepareStackTrace = undefined;
      for (const p of globalThis.pendingPromises) {
        p.catch(e => {
          if (e && e.name === 'AbortError') {
            globalThis.abortRejections++;
          }
        });
      }
    )JS");

    scope.PerformMicrotaskCheckpoint();

    EXPECT_TRUE(GetGlobalBool(scope.GetScriptState(), "reentered"));
    EXPECT_EQ(0, GetGlobalInt(scope.GetScriptState(), "recordsDuringReentry"));
    EXPECT_EQ(kPendingObserveCount,
              GetGlobalInt(scope.GetScriptState(), "abortRejections"));
    EXPECT_FALSE(GetGlobalBool(scope.GetScriptState(), "reobserveResolved"));
    EXPECT_FALSE(GetGlobalBool(scope.GetScriptState(), "reobserveRejected"));

    task_environment.FastForwardBy(base::Milliseconds(0));
    scope.PerformMicrotaskCheckpoint();

    EXPECT_TRUE(GetGlobalBool(scope.GetScriptState(), "reobserveResolved"));
    EXPECT_FALSE(GetGlobalBool(scope.GetScriptState(), "reobserveRejected"));
    EvalClassicScript(scope.GetScriptState(), "globalThis.obs.disconnect();");
  }

  ThreadState::Current()->CollectAllGarbageForTesting(
      cppgc::EmbedderStackState::kNoHeapPointers);
}

TEST(PressureObserverTest, DetachContextDuringUncaughtRejection) {
  test::TaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);

  {
    FakePressureService pressure_service;
    ComputePressureTestingContext scope(&pressure_service,
                                        KURL("https://example.com/"));

    auto child_holder = DummyPageHolder::CreateAndCommitNavigation(
        KURL("https://example.com/subframe.html"));
    child_holder->GetFrame().GetSettings()->SetScriptEnabled(true);
    child_holder->GetFrame()
        .DomWindow()
        ->GetBrowserInterfaceBroker()
        .SetBinderForTesting(mojom::blink::WebPressureManager::Name_,
                             BindRepeating(&FakePressureService::BindRequest,
                                           Unretained(&pressure_service)));
    Persistent<ScriptState> child_script_state =
        ToScriptStateForMainWorld(&child_holder->GetFrame());
    ASSERT_TRUE(child_script_state->ContextIsValid());

    ScopedPauseOnExceptionsSession debugger_session(scope.GetIsolate(),
                                                    child_holder->GetFrame());

    constexpr int kPendingObserveCount = 5;
    bool reentered = false;
    {
      V8DoNotRunMicrotasksScope child_microtasks_scope(child_script_state);
      ScriptState::Scope child_scope(child_script_state);
      SetGlobalInt(child_script_state, "pendingCount", kPendingObserveCount);
      auto* detach_fn = MakeGarbageCollected<ClosureRunnerCallable>(BindOnce(
          [](std::unique_ptr<DummyPageHolder>* holder, bool* flag) {
            *flag = true;
            (*holder)
                ->GetFrame()
                .DomWindow()
                ->GetBrowserInterfaceBroker()
                .SetBinderForTesting(mojom::blink::WebPressureManager::Name_,
                                     {});
            holder->reset();
          },
          Unretained(&child_holder), Unretained(&reentered)));
      v8::Local<v8::Context> child_context = child_script_state->GetContext();
      ASSERT_TRUE(child_context->Global()
                      ->Set(child_context,
                            V8String(scope.GetIsolate(), "detachContextNow"),
                            detach_fn->ToV8Function(child_script_state))
                      .FromJust());
      EvalClassicScript(child_script_state, R"JS(
        const obs = new PressureObserver(() => {});
        for (let i = 0; i < globalThis.pendingCount; ++i) {
          obs.observe('cpu');
        }
        Error.prepareStackTrace = () => {
          if (globalThis.detachContextNow) {
            const fn = globalThis.detachContextNow;
            globalThis.detachContextNow = null;
            fn();
          }
          return '';
        };
        obs.disconnect();
      )JS");
    }

    EXPECT_TRUE(reentered);
    EXPECT_FALSE(child_script_state->ContextIsValid());
  }

  ThreadState::Current()->CollectAllGarbageForTesting(
      cppgc::EmbedderStackState::kNoHeapPointers);
}

TEST(PressureObserverTest, TerminateExecutionDuringPendingRejection) {
  test::TaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);

  {
    FakePressureService pressure_service;
    ComputePressureTestingContext scope(&pressure_service,
                                        KURL("https://example.com/"));

    constexpr int kPendingObserveCount = 4;
    SetGlobalInt(scope.GetScriptState(), "pendingCount", kPendingObserveCount);

    EvalClassicScript(scope.GetScriptState(), R"JS(
      globalThis.obs = new PressureObserver(() => {});
      for (let i = 0; i < globalThis.pendingCount; ++i) {
        globalThis.obs.observe('cpu');
      }
    )JS");

    PressureObserver* observer = V8PressureObserver::ToWrappable(
        scope.GetIsolate(), EvalGlobalProperty(scope.GetScriptState(), "obs"));
    ASSERT_NE(observer, nullptr);

    v8::Isolate* isolate = scope.GetIsolate();
    v8::TryCatch outer_try_catch(isolate);
    v8::Local<v8::Function> noop =
        EvalClassicScript(scope.GetScriptState(), "(function() {})")
            .As<v8::Function>();
    isolate->TerminateExecution();
    // Execute a JS frame so V8 hits the termination interrupt and transitions
    // IsExecutionTerminating() to true before disconnect() settles resolvers.
    EXPECT_TRUE(noop->Call(scope.GetScriptState()->GetContext(),
                           v8::Undefined(isolate), 0, nullptr)
                    .IsEmpty());
    ASSERT_TRUE(isolate->IsExecutionTerminating());

    observer->disconnect();

    EXPECT_TRUE(isolate->IsExecutionTerminating());
    EXPECT_TRUE(outer_try_catch.HasTerminated());
    isolate->CancelTerminateExecution();
    outer_try_catch.Reset();
    scope.PerformMicrotaskCheckpoint();
  }

  ThreadState::Current()->CollectAllGarbageForTesting(
      cppgc::EmbedderStackState::kNoHeapPointers);
}

// Verifies that a re-entrant observe() triggered synchronously during
// OnConnectionError rejection stays pending and resolves on the next AddClient
// reply instead of being dropped by Reset(). See https://crbug.com/584312716.
TEST(PressureObserverTest, ReobserveDuringOnConnectionError) {
  RunReobserveDuringRejectionTest(BindOnce(
      [](FakePressureService& pressure_service) { pressure_service.Reset(); }));
}

// Verifies that a re-entrant observe() triggered synchronously during
// DidAddClient(kNotSupported) rejection stays pending and resolves on the next
// AddClient reply instead of being dropped by Reset().
// See https://crbug.com/584312716.
TEST(PressureObserverTest, ReobserveDuringDidAddClientNotSupported) {
  RunReobserveDuringRejectionTest(
      BindOnce([](FakePressureService& pressure_service) {
        pressure_service.RespondToNextAddClient(
            PressureManagerAddClientResult::kNotSupported);
      }));
}

// Verifies that when two observers share a pending AddClient(kOk) reply and
// settling the first synchronously unobserves and re-observes both, the first
// pair of promises still resolves while the new pair stays pending for the next
// AddClient reply. See https://crbug.com/584312716.
TEST(PressureObserverTest, CrossObserverReobserveDuringDidAddClientOk) {
  test::TaskEnvironment task_environment;
  FakePressureService pressure_service;
  pressure_service.SetShouldDeferAddClient(true);
  ComputePressureTestingContext scope(&pressure_service,
                                      KURL("https://example.test/"));

  // Register two observers on 'cpu' sharing one deferred AddClient call.
  EvalClassicScript(scope, R"JS(
    globalThis.p1Resolved = false;
    globalThis.p2Resolved = false;
    globalThis.p1NewResolved = false;
    globalThis.p1NewNotSupported = false;
    globalThis.p2NewResolved = false;
    globalThis.p2NewNotSupported = false;
    globalThis.reentered = false;
    globalThis.obs1 = new PressureObserver(() => {});
    globalThis.obs2 = new PressureObserver(() => {});
    globalThis.p1 = globalThis.obs1.observe('cpu').then(
        () => { globalThis.p1Resolved = true; });
    globalThis.p2 = globalThis.obs2.observe('cpu').then(
        () => { globalThis.p2Resolved = true; });
  )JS");

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return pressure_service.HasPendingAddClientCallbacks(); }));

  // On the first promise resolution, unobserve and re-observe both observers.
  v8::Local<v8::Value> hook_val = EvalClassicScript(scope, R"JS(
    (() => {
      if (!globalThis.reentered) {
        globalThis.reentered = true;
        globalThis.obs1.unobserve('cpu');
        globalThis.obs2.unobserve('cpu');
        globalThis.p1New = globalThis.obs1.observe('cpu').then(
            () => { globalThis.p1NewResolved = true; },
            (e) => {
              globalThis.p1NewNotSupported = (e.name === 'NotSupportedError');
            });
        globalThis.p2New = globalThis.obs2.observe('cpu').then(
            () => { globalThis.p2NewResolved = true; },
            (e) => {
              globalThis.p2NewNotSupported = (e.name === 'NotSupportedError');
            });
      }
    })
  )JS");
  ASSERT_TRUE(hook_val->IsFunction());
  {
    ScopedPromiseResolveHook resolve_hook(scope.GetScriptState(),
                                          hook_val.As<v8::Function>());
    // Resolve the first AddClient request; the hook fires on p1 settlement.
    pressure_service.RespondToNextAddClient(
        PressureManagerAddClientResult::kOk);
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return pressure_service.HasPendingAddClientCallbacks(); }));
    scope.PerformMicrotaskCheckpoint();
  }

  // Both original promises must resolve, while both re-entrant promises stay
  // pending with exactly one new AddClient IPC in flight.
  EXPECT_TRUE(GetGlobalBool(scope, "reentered"));
  EXPECT_TRUE(GetGlobalBool(scope, "p1Resolved"));
  EXPECT_TRUE(GetGlobalBool(scope, "p2Resolved"));
  EXPECT_FALSE(GetGlobalBool(scope, "p1NewResolved"));
  EXPECT_FALSE(GetGlobalBool(scope, "p1NewNotSupported"));
  EXPECT_FALSE(GetGlobalBool(scope, "p2NewResolved"));
  EXPECT_FALSE(GetGlobalBool(scope, "p2NewNotSupported"));
  ASSERT_EQ(pressure_service.PendingAddClientCallbackCount(), 1u);

  // Reject the second AddClient request and confirm both new promises reject
  // with NotSupportedError.
  pressure_service.RespondToNextAddClient(
      PressureManagerAddClientResult::kNotSupported);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    scope.PerformMicrotaskCheckpoint();
    return (GetGlobalBool(scope, "p1NewResolved") ||
            GetGlobalBool(scope, "p1NewNotSupported")) &&
           (GetGlobalBool(scope, "p2NewResolved") ||
            GetGlobalBool(scope, "p2NewNotSupported"));
  }));

  EXPECT_FALSE(GetGlobalBool(scope, "p1NewResolved"));
  EXPECT_TRUE(GetGlobalBool(scope, "p1NewNotSupported"));
  EXPECT_FALSE(GetGlobalBool(scope, "p2NewResolved"));
  EXPECT_TRUE(GetGlobalBool(scope, "p2NewNotSupported"));

  EvalClassicScript(scope, R"JS(
    globalThis.obs1.disconnect();
    globalThis.obs2.disconnect();
  )JS");
  ThreadState::Current()->CollectAllGarbageForTesting();
}

// Verifies that when two observers share a pending AddClient request and the
// per-source client pipe disconnects, re-observing both synchronously during
// the first observer's rejection rejects the original pair exactly once,
// ignores the stale pre-disconnect AddClient reply (leaving 2 callbacks pending
// initially: the stale pre-disconnect callback plus the new request), and
// resolves the new pair on the subsequent AddClient reply.
// See https://crbug.com/584312716.
TEST(PressureObserverTest, CrossObserverReobserveDuringClientDisconnect) {
  RunCrossObserverReobserveDuringErrorTest(
      BindOnce([](FakePressureService& pressure_service) {
        pressure_service.DisconnectClientRemote();
      }),
      ExpectedStaleCallback::kPresent);
}

// Verifies that when two observers share a pending AddClient request and a
// manager connection error fires, re-observing both synchronously during the
// first observer's rejection rejects the original pair exactly once while the
// new pair stays pending and resolves on the next AddClient reply.
// See https://crbug.com/584312716.
TEST(PressureObserverTest, CrossObserverReobserveDuringOnConnectionError) {
  RunCrossObserverReobserveDuringErrorTest(BindOnce(
      [](FakePressureService& pressure_service) { pressure_service.Reset(); }));
}

// Verifies that when two observers share a pending AddClient(kNotSupported)
// reply, re-observing both synchronously during the first observer's rejection
// rejects the original pair exactly once while the new pair stays pending and
// resolves on the next AddClient reply. See https://crbug.com/584312716.
TEST(PressureObserverTest,
     CrossObserverReobserveDuringDidAddClientNotSupported) {
  RunCrossObserverReobserveDuringErrorTest(
      BindOnce([](FakePressureService& pressure_service) {
        pressure_service.RespondToNextAddClient(
            PressureManagerAddClientResult::kNotSupported);
      }));
}

// Verifies that after unobserving and re-observing while an initial AddClient
// call is in flight, a stale kNotSupported reply is ignored and the fresh kOk
// reply resolves the new observe() promise. See https://crbug.com/584312716.
TEST(PressureObserverTest,
     StaleAddClientNotSupportedReplyIgnoredAfterReobserve) {
  RunStaleAddClientReplyTest(PressureManagerAddClientResult::kNotSupported,
                             PressureManagerAddClientResult::kOk,
                             ExpectedFreshOutcome::kResolve);
}

// Verifies that after unobserving and re-observing while an initial AddClient
// call is in flight, a stale kOk reply is ignored and the fresh kNotSupported
// reply rejects the new observe() promise with NotSupportedError.
// See https://crbug.com/584312716.
TEST(PressureObserverTest, StaleAddClientOkReplyIgnoredAfterReobserve) {
  RunStaleAddClientReplyTest(PressureManagerAddClientResult::kOk,
                             PressureManagerAddClientResult::kNotSupported,
                             ExpectedFreshOutcome::kReject);
}

// Verifies that when only the per-source WebPressureClient pipe disconnects
// (while WebPressureManager stays connected), pending observe() promises reject
// with NotSupportedError, a subsequent observe() ignores any stale AddClient
// reply from the disconnected attempt, and the fresh reply resolves the new
// promise. See https://crbug.com/584312716.
TEST(PressureObserverTest,
     ClientOnlyDisconnectRejectsPendingPromisesAndAllowsReobserve) {
  test::TaskEnvironment task_environment;
  FakePressureService pressure_service;
  pressure_service.SetShouldDeferAddClient(true);
  ComputePressureTestingContext scope(&pressure_service,
                                      KURL("https://example.test/"));

  // Start observing with a deferred AddClient reply.
  EvalClassicScript(scope, R"JS(
    globalThis.firstRejected = false;
    globalThis.secondResolved = false;
    globalThis.obs = new PressureObserver(() => {});
    globalThis.p1 = globalThis.obs.observe('cpu').then(
        () => {},
        (e) => { globalThis.firstRejected = (e.name === 'NotSupportedError'); });
  )JS");

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return pressure_service.HasPendingAddClientCallbacks(); }));

  // Disconnect only the client remote and verify the pending promise rejects.
  pressure_service.DisconnectClientRemote();
  EXPECT_TRUE(base::test::RunUntil([&]() {
    scope.PerformMicrotaskCheckpoint();
    return GetGlobalBool(scope, "firstRejected");
  }));

  // Re-observe before the stale callback from the disconnected attempt arrives.
  EvalClassicScript(scope, R"JS(
    globalThis.p2 = globalThis.obs.observe('cpu').then(() => {
      globalThis.secondResolved = true;
    });
  )JS");
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return pressure_service.PendingAddClientCallbackCount() == 2u;
  }));

  // Stale callback #1 is ignored; callback #2 resolves p2.
  pressure_service.RespondToNextAddClient(PressureManagerAddClientResult::kOk);
  test::RunPendingTasks();
  scope.PerformMicrotaskCheckpoint();
  EXPECT_FALSE(GetGlobalBool(scope, "secondResolved"));
  ASSERT_EQ(pressure_service.PendingAddClientCallbackCount(), 1u);

  pressure_service.RespondToNextAddClient(PressureManagerAddClientResult::kOk);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    scope.PerformMicrotaskCheckpoint();
    return GetGlobalBool(scope, "secondResolved");
  }));

  EvalClassicScript(scope, "globalThis.obs.disconnect();");
  ThreadState::Current()->CollectAllGarbageForTesting();
}

}  // namespace blink
