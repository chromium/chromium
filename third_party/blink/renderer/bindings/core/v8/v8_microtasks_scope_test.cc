// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/bindings/core/v8/v8_microtasks_scope.h"

#include <optional>
#include <utility>

#include "base/functional/callback.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/frame/lifecycle.mojom-blink.h"
#include "third_party/blink/public/platform/scheduler/test/renderer_scheduler_test_support.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/core/execution_context/execution_context_lifecycle_state_observer.h"
#include "third_party/blink/renderer/core/page/scoped_page_pauser.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/scheduler/public/event_loop.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "v8/include/v8-context.h"
#include "v8/include/v8-data.h"
#include "v8/include/v8-external.h"
#include "v8/include/v8-isolate.h"
#include "v8/include/v8-local-handle.h"
#include "v8/include/v8-microtask-queue.h"

namespace blink {

namespace {

// Runs `first_task`, then `second_task` after `first_task`'s OnTaskCompleted(),
// inside a nestable base::RunLoop.
void RunInNestedLoop(base::OnceClosure first_task,
                     base::OnceClosure second_task) {
  base::RunLoop nested_loop(base::RunLoop::Type::kNestableTasksAllowed);
  auto task_runner = scheduler::GetSingleThreadTaskRunnerForTesting();
  task_runner->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&] {
        std::move(first_task).Run();
        task_runner->PostTask(
            FROM_HERE, std::move(second_task).Then(nested_loop.QuitClosure()));
      }));
  nested_loop.Run();
}

class PauseLifecycleObserver final
    : public GarbageCollected<PauseLifecycleObserver>,
      public ExecutionContextLifecycleStateObserver {
 public:
  explicit PauseLifecycleObserver(ExecutionContext* context)
      : ExecutionContextLifecycleStateObserver(context) {
    UpdateStateIfNeeded();
  }

  void ContextLifecycleStateChanged(
      mojom::blink::FrameLifecycleState state) override {
    if (state == mojom::blink::FrameLifecycleState::kRunning) {
      deferred_on_unpause_ =
          ToEventLoop(GetExecutionContext()).ShouldDeferMicrotaskCheckpoints();
    }
  }

  void ContextDestroyed() override {}

  std::optional<bool> DeferredOnUnpause() const { return deferred_on_unpause_; }

  void Trace(Visitor* visitor) const override {
    ExecutionContextLifecycleStateObserver::Trace(visitor);
  }

 private:
  std::optional<bool> deferred_on_unpause_;
};

}  // namespace

TEST(V8MicrotasksScopeTest, RunMicrotasks) {
  bool microtask_run = false;

  test::TaskEnvironment task_environment;
  V8TestingScope scope;

  v8::MicrotaskQueue* queue = scope.GetContext()->GetMicrotaskQueue();
  queue->EnqueueMicrotask(
      scope.GetIsolate(),
      [](v8::Local<v8::Data> data) {
        *static_cast<bool*>(data.As<v8::External>()->Value(
            v8::kExternalPointerTypeTagDefault)) = true;
      },
      v8::External::New(scope.GetIsolate(), &microtask_run,
                        v8::kExternalPointerTypeTagDefault));

  EXPECT_FALSE(microtask_run);
  {
    V8RunMicrotasksScope microtasks_scope(scope.GetScriptState());
    EXPECT_FALSE(microtask_run);
  }
  EXPECT_TRUE(microtask_run);
}

TEST(V8MicrotasksScopeTest, DoNotRunMicrotasks) {
  bool microtask_run = false;

  test::TaskEnvironment task_environment;
  V8TestingScope scope;

  v8::MicrotaskQueue* queue = scope.GetContext()->GetMicrotaskQueue();
  queue->EnqueueMicrotask(
      scope.GetIsolate(),
      [](v8::Local<v8::Data> data) {
        *static_cast<bool*>(data.As<v8::External>()->Value(
            v8::kExternalPointerTypeTagDefault)) = true;
      },
      v8::External::New(scope.GetIsolate(), &microtask_run,
                        v8::kExternalPointerTypeTagDefault));

  EXPECT_FALSE(microtask_run);
  {
    V8DoNotRunMicrotasksScope microtasks_scope(scope.GetScriptState());
  }
  EXPECT_FALSE(microtask_run);
}

TEST(V8MicrotasksScopeTest, DeferInScopedPagePauserWithNestedRunLoop) {
  bool event_loop_microtask_ran = false;
  bool isolate_microtask_ran = false;
  bool nested_tasks_ran = false;

  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  task_environment.RunUntilIdle();

  scheduler::EventLoop& event_loop = ToEventLoop(scope.GetExecutionContext());

  scheduler::GetSingleThreadTaskRunnerForTesting()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&] {
        ASSERT_TRUE(scope.GetIsolate()->InContext());
        event_loop.EnqueueMicrotask(base::BindLambdaForTesting(
            [&] { event_loop_microtask_ran = true; }));
        scope.GetIsolate()->EnqueueMicrotask(
            [](void* data) { *static_cast<bool*>(data) = true; },
            &isolate_microtask_ran);

        {
          ScopedPagePauser pauser(scope.GetIsolate());
          RunInNestedLoop(
              base::BindLambdaForTesting([&] {
                EXPECT_TRUE(event_loop.ShouldDeferMicrotaskCheckpoints());
                EXPECT_FALSE(event_loop.AreMicrotasksPaused());
                ASSERT_FALSE(event_loop_microtask_ran);
                ASSERT_FALSE(isolate_microtask_ran);

                EXPECT_EQ(V8RunMicrotasksScope::GetCurrentDepth(
                              scope.GetExecutionContext()),
                          0);
                {
                  V8RunMicrotasksScope microtasks_scope(scope.GetScriptState());
                  EXPECT_EQ(V8RunMicrotasksScope::GetCurrentDepth(
                                scope.GetExecutionContext()),
                            1);
                }
                EXPECT_EQ(V8RunMicrotasksScope::GetCurrentDepth(
                              scope.GetExecutionContext()),
                          0);
                EXPECT_FALSE(event_loop_microtask_ran);

                event_loop.PerformMicrotaskCheckpoint();
                scheduler::EventLoop::PerformIsolateGlobalMicrotasksCheckpoint(
                    scope.GetIsolate());
                EXPECT_FALSE(event_loop_microtask_ran);
                EXPECT_FALSE(isolate_microtask_ran);
              }),
              base::BindLambdaForTesting([&] {
                // Runs after the first nested task's OnTaskCompleted(),
                // verifying scheduler microtask checkpoints (including
                // isolate-global) stay deferred.
                EXPECT_FALSE(event_loop_microtask_ran);
                EXPECT_FALSE(isolate_microtask_ran);
                nested_tasks_ran = true;
              }));
        }

        EXPECT_FALSE(event_loop.ShouldDeferMicrotaskCheckpoints());
        EXPECT_FALSE(event_loop_microtask_ran);
        EXPECT_FALSE(isolate_microtask_ran);
      }));

  task_environment.RunUntilIdle();
  EXPECT_TRUE(nested_tasks_ran);
  EXPECT_TRUE(event_loop_microtask_ran);
  EXPECT_TRUE(isolate_microtask_ran);
}

TEST(V8MicrotasksScopeTest, ScopedPagePauserDefersOnlyWithActiveContext) {
  int microtasks_ran = 0;
  bool nested_tasks_ran = false;

  test::TaskEnvironment task_environment;
  DummyPageHolder holder;
  task_environment.RunUntilIdle();

  ScriptState* script_state = ToScriptStateForMainWorld(&holder.GetFrame());
  ASSERT_TRUE(script_state);
  scheduler::EventLoop& event_loop = ToEventLoop(script_state);

  // A ScopedPagePauser entered without an active V8 context (e.g., browser-
  // initiated print or Page.waitForDebugger) must not defer microtasks, even
  // across a nested run loop.
  scheduler::GetSingleThreadTaskRunnerForTesting()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&] {
        ASSERT_FALSE(task_environment.isolate()->InContext());
        event_loop.EnqueueMicrotask(
            base::BindLambdaForTesting([&] { ++microtasks_ran; }));
        ScopedPagePauser pauser(task_environment.isolate());
        EXPECT_FALSE(event_loop.ShouldDeferMicrotaskCheckpoints());
        RunInNestedLoop(
            base::BindLambdaForTesting([&] {
              ScriptState::Scope script_scope(script_state);
              EXPECT_FALSE(event_loop.ShouldDeferMicrotaskCheckpoints());
              {
                V8RunMicrotasksScope microtasks_scope(script_state);
              }
              EXPECT_EQ(microtasks_ran, 1);

              // Queue a microtask for this nested task's OnTaskCompleted().
              event_loop.EnqueueMicrotask(
                  base::BindLambdaForTesting([&] { ++microtasks_ran; }));
            }),
            base::BindLambdaForTesting([&] {
              EXPECT_EQ(microtasks_ran, 2);
              nested_tasks_ran = true;
            }));
      }));
  task_environment.RunUntilIdle();
  EXPECT_TRUE(nested_tasks_ran);
  EXPECT_EQ(microtasks_ran, 2);

  // Outer pauser constructed out-of-context, inner pauser constructed
  // in-context, and outer pauser destroyed in-context: the inner pauser defers
  // while alive, and the outer destructor defers during SetPaused(false).
  auto* observer = MakeGarbageCollected<PauseLifecycleObserver>(
      ExecutionContext::From(script_state));
  std::optional<ScopedPagePauser> outer_pauser;
  outer_pauser.emplace(task_environment.isolate());
  EXPECT_FALSE(event_loop.ShouldDeferMicrotaskCheckpoints());
  {
    ScriptState::Scope script_scope(script_state);
    // A pauser constructed with a null isolate (e.g., OomInterventionImpl)
    // does not defer microtasks.
    {
      ScopedPagePauser null_isolate_pauser(/*isolate=*/nullptr);
      EXPECT_FALSE(event_loop.ShouldDeferMicrotaskCheckpoints());
    }
    event_loop.EnqueueMicrotask(
        base::BindLambdaForTesting([&] { ++microtasks_ran; }));
    {
      ScopedPagePauser inner_pauser(task_environment.isolate());
      EXPECT_TRUE(event_loop.ShouldDeferMicrotaskCheckpoints());
      EXPECT_FALSE(event_loop.AreMicrotasksPaused());
      {
        V8RunMicrotasksScope microtasks_scope(script_state);
      }
      EXPECT_EQ(microtasks_ran, 2);
    }
    EXPECT_FALSE(event_loop.ShouldDeferMicrotaskCheckpoints());
    EXPECT_FALSE(observer->DeferredOnUnpause().has_value());
    outer_pauser.reset();
    EXPECT_EQ(observer->DeferredOnUnpause(), true);
    EXPECT_FALSE(event_loop.ShouldDeferMicrotaskCheckpoints());
    {
      V8RunMicrotasksScope microtasks_scope(script_state);
    }
    EXPECT_EQ(microtasks_ran, 3);
  }
}

TEST(V8MicrotasksScopeTest, DeferralDisabledByFeatureFlag) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      kDeferMicrotasksInScopedPagePauserWithScript);

  bool microtask_ran = false;

  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  scheduler::EventLoop& event_loop = ToEventLoop(scope.GetExecutionContext());

  ASSERT_TRUE(scope.GetIsolate()->InContext());
  event_loop.EnqueueMicrotask(
      base::BindLambdaForTesting([&] { microtask_ran = true; }));
  ScopedPagePauser pauser(scope.GetIsolate());
  EXPECT_FALSE(event_loop.ShouldDeferMicrotaskCheckpoints());
  {
    V8RunMicrotasksScope microtasks_scope(scope.GetScriptState());
  }
  EXPECT_TRUE(microtask_ran);
}

TEST(V8MicrotasksScopeTest, NestedScopeStaysDeferredAfterDeferralEnds) {
  bool microtask_ran = false;

  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  scheduler::EventLoop& event_loop = ToEventLoop(scope.GetExecutionContext());

  event_loop.EnqueueMicrotask(
      base::BindLambdaForTesting([&] { microtask_ran = true; }));

  std::optional<scheduler::EventLoop::ScopedDeferMicrotasks> deferral;
  deferral.emplace();
  {
    V8RunMicrotasksScope outer_scope(scope.GetScriptState());
    deferral.reset();
    EXPECT_FALSE(
        scheduler::EventLoop::IsMainThreadMicrotaskCheckpointDeferred());
    EXPECT_TRUE(event_loop.ShouldDeferMicrotaskCheckpoints());
    {
      V8RunMicrotasksScope inner_scope(scope.GetScriptState());
      EXPECT_EQ(
          V8RunMicrotasksScope::GetCurrentDepth(scope.GetExecutionContext()),
          2);
    }
    event_loop.PerformMicrotaskCheckpoint();
    EXPECT_FALSE(microtask_ran);
  }
  EXPECT_EQ(V8RunMicrotasksScope::GetCurrentDepth(scope.GetExecutionContext()),
            0);
  EXPECT_FALSE(event_loop.ShouldDeferMicrotaskCheckpoints());
  event_loop.PerformMicrotaskCheckpoint();
  EXPECT_TRUE(microtask_ran);
}

TEST(V8MicrotasksScopeTest, ReDrainsMicrotasksDeferredInsideMicrotaskPause) {
  bool isolate_microtask_ran = false;

  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  scheduler::EventLoop& event_loop = ToEventLoop(scope.GetExecutionContext());

  // Enqueue an EventLoop microtask that enters and exits a scripted
  // ScopedPagePauser inside MainThreadSchedulerImpl::PerformMicrotaskCheckpoint
  // (after the isolate-global microtask queue was already visited in that
  // pass). Microtasks queued onto the isolate-global queue during the pause
  // must be drained on a subsequent pass of that same task's checkpoint rather
  // than left stranded.
  base::RunLoop run_loop;
  scheduler::GetSingleThreadTaskRunnerForTesting()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&] {
                   event_loop.EnqueueMicrotask(base::BindLambdaForTesting([&] {
                     ASSERT_TRUE(scope.GetIsolate()->InContext());
                     ScopedPagePauser pauser(scope.GetIsolate());
                     scope.GetIsolate()->EnqueueMicrotask(
                         [](void* data) { *static_cast<bool*>(data) = true; },
                         &isolate_microtask_ran);
                   }));
                 }).Then(run_loop.QuitClosure()));

  run_loop.Run();
  EXPECT_TRUE(isolate_microtask_ran);
}

}  // namespace blink
