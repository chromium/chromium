// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/compute_pressure/pressure_observer.h"

#include <memory>

#include "base/run_loop.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/compute_pressure/web_pressure_manager.mojom-blink.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/renderer/bindings/core/v8/native_value_traits.h"
#include "third_party/blink/renderer/bindings/core/v8/script_evaluation_result.h"
#include "third_party/blink/renderer/bindings/core/v8/script_function.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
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

v8::Local<v8::Value> EvalClassicScript(ScriptState* script_state,
                                       const char* source) {
  ScriptEvaluationResult result =
      ClassicScript::CreateUnspecifiedScript(String(source))
          ->RunScriptOnScriptStateAndReturnValue(script_state);
  EXPECT_EQ(result.GetResultType(),
            ScriptEvaluationResult::ResultType::kSuccess);
  return result.GetSuccessValueOrEmpty();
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

int GetGlobalInt(ScriptState* script_state, const char* property_name) {
  return EvalGlobalProperty(script_state, property_name)
      ->Int32Value(script_state->GetContext())
      .FromJust();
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
    for (wtf_size_t i = 0; i < (pressure_records.size() - 1U); ++i) {
      EXPECT_EQ(pressure_records[i + 1]->time() - pressure_records[i]->time(),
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

}  // namespace blink
