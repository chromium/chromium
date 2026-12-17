// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/workers/worker_thread.h"

#include <atomic>
#include <memory>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/synchronization/lock.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "gin/public/gin_embedders.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/frame/lifecycle.mojom-blink.h"
#include "third_party/blink/public/mojom/v8_cache_options.mojom-blink.h"
#include "third_party/blink/renderer/core/execution_context/agent.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/inspector/inspector_task_runner.h"
#include "third_party/blink/renderer/core/inspector/worker_devtools_params.h"
#include "third_party/blink/renderer/core/inspector/worker_thread_debugger.h"
#include "third_party/blink/renderer/core/script/script.h"
#include "third_party/blink/renderer/core/workers/global_scope_creation_params.h"
#include "third_party/blink/renderer/core/workers/worker_global_scope.h"
#include "third_party/blink/renderer/core/workers/worker_reporting_proxy.h"
#include "third_party/blink/renderer/core/workers/worker_thread_test_helper.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/bindings/v8_binding.h"
#include "third_party/blink/renderer/platform/loader/fetch/loader_freeze_mode.h"
#include "third_party/blink/renderer/platform/scheduler/public/event_loop.h"
#include "third_party/blink/renderer/platform/scheduler/public/post_cross_thread_task.h"
#include "third_party/blink/renderer/platform/scheduler/test/fake_task_runner.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/wtf.h"

using testing::_;
using testing::AtMost;

namespace blink {

using ExitCode = WorkerThread::ExitCode;
using mojom::blink::FrameLifecycleState;

namespace {

// Used as a debugger task. Waits for a signal from the main thread.
void WaitForSignalTask(WorkerThread* worker_thread,
                       base::WaitableEvent* waitable_event,
                       CrossThreadOnceClosure quit_closure) {
  EXPECT_TRUE(worker_thread->IsCurrentThread());

  worker_thread->DebuggerTaskStarted();
  // Notify the main thread that the debugger task is waiting for the signal.
  PostCrossThreadTask(*worker_thread->GetParentTaskRunnerForTesting(),
                      FROM_HERE, CrossThreadBindOnce(std::move(quit_closure)));
  waitable_event->Wait();
  worker_thread->DebuggerTaskFinished();
}

void TerminateParentOfNestedWorker(WorkerThread* parent_thread,
                                   base::WaitableEvent* waitable_event) {
  EXPECT_TRUE(IsMainThread());
  parent_thread->Terminate();
  waitable_event->Signal();
}

void PauseExecution(v8::Isolate* isolate, void* data) {
  WorkerThread* worker_thread = static_cast<WorkerThread*>(data);
  WorkerThreadDebugger* debugger =
      WorkerThreadDebugger::From(worker_thread->GetIsolate());
  debugger->PauseWorkerOnStart(worker_thread);
}

// This helper managers a child worker thread and a reporting proxy
// and ensures they stay alive for the duration of the test. The struct
// is created on the main thread, but its members are created and
// destroyed on the parent worker thread.
struct NestedWorkerHelper {
 public:
  NestedWorkerHelper() = default;
  ~NestedWorkerHelper() = default;

  std::unique_ptr<MockWorkerReportingProxy> reporting_proxy;
  std::unique_ptr<WorkerThreadForTest> worker_thread;
};

void CreateNestedWorkerThenTerminateParent(
    WorkerThread* parent_thread,
    NestedWorkerHelper* nested_worker_helper,
    CrossThreadOnceClosure quit_closure) {
  EXPECT_TRUE(parent_thread->IsCurrentThread());

  nested_worker_helper->reporting_proxy =
      std::make_unique<MockWorkerReportingProxy>();
  EXPECT_CALL(*nested_worker_helper->reporting_proxy,
              DidCreateWorkerGlobalScope(_))
      .Times(1);
  EXPECT_CALL(*nested_worker_helper->reporting_proxy, WillEvaluateScriptMock())
      .Times(1);
  EXPECT_CALL(*nested_worker_helper->reporting_proxy,
              DidEvaluateTopLevelScriptMock(true, _))
      .Times(1);
  EXPECT_CALL(*nested_worker_helper->reporting_proxy,
              WillDestroyWorkerGlobalScope())
      .Times(1);
  EXPECT_CALL(*nested_worker_helper->reporting_proxy,
              DidTerminateWorkerThread())
      .Times(1);

  nested_worker_helper->worker_thread = std::make_unique<WorkerThreadForTest>(
      *nested_worker_helper->reporting_proxy);
  nested_worker_helper->worker_thread->StartWithSourceCode(
      SecurityOrigin::Create(KURL("http://fake.url/")).get(),
      "//fake source code");
  nested_worker_helper->reporting_proxy->WaitUntilDidEvaluateTopLevelScript();

  // Ask the main threat to terminate this parent thread.
  base::WaitableEvent child_waitable;
  PostCrossThreadTask(
      *parent_thread->GetParentTaskRunnerForTesting(), FROM_HERE,
      CrossThreadBindOnce(&TerminateParentOfNestedWorker,
                          CrossThreadUnretained(parent_thread),
                          CrossThreadUnretained(&child_waitable)));
  child_waitable.Wait();
  EXPECT_EQ(ExitCode::kNotTerminated, parent_thread->GetExitCodeForTesting());

  parent_thread->ChildThreadStartedOnWorkerThread(
      nested_worker_helper->worker_thread.get());
  PostCrossThreadTask(*parent_thread->GetParentTaskRunnerForTesting(),
                      FROM_HERE, CrossThreadBindOnce(std::move(quit_closure)));
}

void VerifyParentAndChildAreTerminated(WorkerThread* parent_thread,
                                       NestedWorkerHelper* nested_worker_helper,
                                       base::WaitableEvent* waitable_event) {
  EXPECT_TRUE(parent_thread->IsCurrentThread());
  EXPECT_EQ(ExitCode::kGracefullyTerminated,
            parent_thread->GetExitCodeForTesting());
  EXPECT_NE(nullptr, parent_thread->GlobalScope());

  parent_thread->ChildThreadTerminatedOnWorkerThread(
      nested_worker_helper->worker_thread.get());
  EXPECT_EQ(nullptr, parent_thread->GlobalScope());

  nested_worker_helper->worker_thread = nullptr;
  nested_worker_helper->reporting_proxy = nullptr;
  waitable_event->Signal();
}

// Tracks main-thread calls to `GetWorkerBackingThread()` while enabled so tests
// can verify post-shutdown lifecycle calls do not touch the backing thread. All
// tracking state is accessed only on the main thread.
class TrackingWorkerThread final : public WorkerThreadForTest {
 public:
  using WorkerThreadForTest::WorkerThreadForTest;

  void StartTrackingMainThreadBackingThreadAccess() {
    CHECK(IsMainThread());
    is_tracking_main_thread_access_ = true;
    did_access_backing_thread_on_main_thread_ = false;
  }

  bool StopTrackingMainThreadBackingThreadAccess() {
    CHECK(IsMainThread());
    is_tracking_main_thread_access_ = false;
    return did_access_backing_thread_on_main_thread_;
  }

  WorkerBackingThread& GetWorkerBackingThread() override {
    if (IsMainThread() && is_tracking_main_thread_access_) {
      did_access_backing_thread_on_main_thread_ = true;
    }
    return WorkerThreadForTest::GetWorkerBackingThread();
  }

 private:
  bool is_tracking_main_thread_access_ = false;
  bool did_access_backing_thread_on_main_thread_ = false;
};

}  // namespace

class WorkerThreadTest : public testing::Test {
 public:
  WorkerThreadTest() = default;

  void SetUp() override {
    reporting_proxy_ = std::make_unique<MockWorkerReportingProxy>();
    security_origin_ = SecurityOrigin::Create(KURL("http://fake.url/"));
    worker_thread_ = std::make_unique<TrackingWorkerThread>(*reporting_proxy_);
  }

  void TearDown() override {}

  void Start() {
    worker_thread_->StartWithSourceCode(security_origin_.get(),
                                        "//fake source code");
  }

  void StartWithSourceCodeNotToFinish() {
    // Use a JavaScript source code that makes an infinite loop so that we
    // can catch some kind of issues as a timeout.
    worker_thread_->StartWithSourceCode(security_origin_.get(),
                                        "while(true) {}");
  }

  void SetForcibleTerminationDelay(base::TimeDelta forcible_termination_delay) {
    worker_thread_->forcible_termination_delay_ = forcible_termination_delay;
  }

  bool IsForcibleTerminationTaskScheduled() {
    return worker_thread_->forcible_termination_task_handle_.IsActive();
  }

 protected:
  void ExpectReportingCalls() {
    EXPECT_CALL(*reporting_proxy_, DidCreateWorkerGlobalScope(_)).Times(1);
    EXPECT_CALL(*reporting_proxy_, WillEvaluateScriptMock()).Times(1);
    EXPECT_CALL(*reporting_proxy_, DidEvaluateTopLevelScriptMock(true, _))
        .Times(1);
    EXPECT_CALL(*reporting_proxy_, WillDestroyWorkerGlobalScope()).Times(1);
    EXPECT_CALL(*reporting_proxy_, DidTerminateWorkerThread()).Times(1);
  }

  void ExpectReportingCallsForWorkerPossiblyTerminatedBeforeInitialization() {
    EXPECT_CALL(*reporting_proxy_, DidCreateWorkerGlobalScope(_)).Times(1);
    EXPECT_CALL(*reporting_proxy_, WillEvaluateScriptMock()).Times(AtMost(1));
    EXPECT_CALL(*reporting_proxy_, DidEvaluateTopLevelScriptMock(_, _))
        .Times(AtMost(1));
    EXPECT_CALL(*reporting_proxy_, WillDestroyWorkerGlobalScope())
        .Times(AtMost(1));
    EXPECT_CALL(*reporting_proxy_, DidTerminateWorkerThread()).Times(1);
  }

  void ExpectReportingCallsForWorkerForciblyTerminated() {
    EXPECT_CALL(*reporting_proxy_, DidCreateWorkerGlobalScope(_)).Times(1);
    EXPECT_CALL(*reporting_proxy_, WillEvaluateScriptMock()).Times(1);
    EXPECT_CALL(*reporting_proxy_, DidEvaluateTopLevelScriptMock(false, _))
        .Times(1);
    EXPECT_CALL(*reporting_proxy_, WillDestroyWorkerGlobalScope()).Times(1);
    EXPECT_CALL(*reporting_proxy_, DidTerminateWorkerThread()).Times(1);
  }

  ExitCode GetExitCode() { return worker_thread_->GetExitCodeForTesting(); }

  // Freezes the worker and waits until its nested event loop runs a task.
  void FreezeAndWaitForNestedLoop(bool is_in_back_forward_cache) {
    base::WaitableEvent child_waitable;
    PostCrossThreadTask(
        *worker_thread_->GetTaskRunner(TaskType::kInternalTest), FROM_HERE,
        CrossThreadBindOnce(&base::WaitableEvent::Signal,
                            CrossThreadUnretained(&child_waitable)));

    // Freeze() enters a nested event loop where the kInternalTest should run.
    worker_thread_->Freeze(is_in_back_forward_cache);
    child_waitable.Wait();
  }

  static bool IsInNestedLoopOnWorkerThread(WorkerThread* thread) {
    CHECK(thread->IsCurrentThread());
    return !thread->quit_nested_runner_.is_null();
  }

  struct WorkerPauseState {
    FrameLifecycleState lifecycle_state = FrameLifecycleState::kFrozen;
    bool is_in_back_forward_cache = false;
    LoaderFreezeMode loader_freeze_mode = LoaderFreezeMode::kNone;
    bool is_in_nested_loop = false;
  };

  // Blocks a worker's backing task queue until Unblock() or destruction.
  class ScopedBackingThreadBlocker {
   public:
    explicit ScopedBackingThreadBlocker(WorkerThread* thread) {
      PostCrossThreadTask(
          *thread->GetWorkerBackingThread().BackingThread().GetTaskRunner(),
          FROM_HERE,
          CrossThreadBindOnce(
              [](base::WaitableEvent* blocked, base::WaitableEvent* unblock,
                 base::WaitableEvent* unblocked) {
                blocked->Signal();
                unblock->Wait();
                unblocked->Signal();
              },
              CrossThreadUnretained(&blocked_),
              CrossThreadUnretained(&unblock_),
              CrossThreadUnretained(&unblocked_)));
      blocked_.Wait();
    }

    ScopedBackingThreadBlocker(const ScopedBackingThreadBlocker&) = delete;
    ScopedBackingThreadBlocker& operator=(const ScopedBackingThreadBlocker&) =
        delete;

    ~ScopedBackingThreadBlocker() { Unblock(); }

    void Unblock() {
      if (is_unblocked_) {
        return;
      }
      is_unblocked_ = true;
      unblock_.Signal();
      unblocked_.Wait();
    }

   private:
    base::WaitableEvent blocked_;
    base::WaitableEvent unblock_;
    base::WaitableEvent unblocked_;
    bool is_unblocked_ = false;
  };

  static WorkerPauseState ProbePauseState(WorkerThread* thread) {
    WorkerPauseState result;
    base::WaitableEvent done;
    PostCrossThreadTask(
        *thread->GetWorkerBackingThread().BackingThread().GetTaskRunner(),
        FROM_HERE,
        CrossThreadBindOnce(
            [](WorkerThread* worker, WorkerPauseState* out_state,
               base::WaitableEvent* event) {
              WorkerOrWorkletGlobalScope* global_scope = worker->GlobalScope();
              out_state->lifecycle_state = global_scope->ContextPauseState();
              out_state->is_in_back_forward_cache =
                  global_scope->is_in_back_forward_cache();
              out_state->loader_freeze_mode =
                  global_scope->GetLoaderFreezeMode();
              out_state->is_in_nested_loop =
                  IsInNestedLoopOnWorkerThread(worker);
              event->Signal();
            },
            CrossThreadUnretained(thread), CrossThreadUnretained(&result),
            CrossThreadUnretained(&done)));
    done.Wait();
    return result;
  }

  static void StartNestedChildWorker(WorkerThread* parent,
                                     NestedWorkerHelper* out_helper) {
    base::WaitableEvent child_started;
    PostCrossThreadTask(
        *parent->GetWorkerBackingThread().BackingThread().GetTaskRunner(),
        FROM_HERE,
        CrossThreadBindOnce(
            [](WorkerThread* parent_thread, NestedWorkerHelper* out_nested,
               base::WaitableEvent* started) {
              out_nested->reporting_proxy =
                  std::make_unique<MockWorkerReportingProxy>();
              EXPECT_CALL(*out_nested->reporting_proxy,
                          DidCreateWorkerGlobalScope(_))
                  .Times(1);
              EXPECT_CALL(*out_nested->reporting_proxy,
                          WillDestroyWorkerGlobalScope())
                  .Times(1);
              EXPECT_CALL(*out_nested->reporting_proxy,
                          DidTerminateWorkerThread())
                  .Times(1);
              out_nested->worker_thread = std::make_unique<WorkerThreadForTest>(
                  *out_nested->reporting_proxy,
                  /*should_install_fake_ukm_recorder=*/false);
              EXPECT_TRUE(parent_thread->ChildThreadStartedOnWorkerThread(
                  out_nested->worker_thread.get()));
              out_nested->worker_thread->Start(
                  GlobalScopeCreationParams::CreateForWorkerForTesting(
                      SecurityOrigin::Create(KURL("http://fake.url/")).get(),
                      KURL("http://fake.url/")),
                  WorkerBackingThreadStartupData::CreateDefault(),
                  std::make_unique<WorkerDevToolsParams>());
              started->Signal();
            },
            CrossThreadUnretained(parent), CrossThreadUnretained(out_helper),
            CrossThreadUnretained(&child_started)));
    child_started.Wait();
  }

  static void TerminateNestedChildWorker(WorkerThread* parent,
                                         NestedWorkerHelper* helper) {
    base::WaitableEvent child_terminated;
    PostCrossThreadTask(
        *parent->GetWorkerBackingThread().BackingThread().GetTaskRunner(),
        FROM_HERE,
        CrossThreadBindOnce(
            [](WorkerThread* parent_thread, NestedWorkerHelper* nested_helper,
               base::WaitableEvent* done) {
              nested_helper->worker_thread->Terminate();
              nested_helper->worker_thread->WaitForShutdownForTesting();
              parent_thread->ChildThreadTerminatedOnWorkerThread(
                  nested_helper->worker_thread.get());
              nested_helper->worker_thread.reset();
              nested_helper->reporting_proxy.reset();
              done->Signal();
            },
            CrossThreadUnretained(parent), CrossThreadUnretained(helper),
            CrossThreadUnretained(&child_terminated)));
    child_terminated.Wait();
  }

  // Installs shouldStop() on the global object of the worker, which returns
  // the value of `should_stop_`. Must be called on the worker thread.
  void InstallShouldStop() {
    ScriptState* script_state =
        worker_thread_->GlobalScope()->ScriptController()->GetScriptState();
    ScriptState::Scope scope(script_state);
    v8::Isolate* isolate = script_state->GetIsolate();
    v8::Local<v8::Context> context = script_state->GetContext();
    v8::MicrotasksScope microtasks_scope(
        isolate, context->GetMicrotaskQueue(),
        v8::MicrotasksScope::kDoNotRunMicrotasks);

    v8::Local<v8::External> external_this = v8::External::New(
        isolate, this, gin::kExternalPointerTypeTagDefaultTag);

    context->Global()
        ->Set(context, V8AtomicString(isolate, "shouldStop"),
              v8::Function::New(context, &WorkerThreadTest::ShouldStopThunk,
                                external_this)
                  .ToLocalChecked())
        .Check();
  }

  test::TaskEnvironment task_environment_;
  scoped_refptr<const SecurityOrigin> security_origin_;
  std::unique_ptr<MockWorkerReportingProxy> reporting_proxy_;
  std::unique_ptr<TrackingWorkerThread> worker_thread_;
  // Set on the main thread and read by shouldStop() on the worker thread.
  std::atomic<bool> should_stop_{false};

 private:
  static void ShouldStopThunk(const v8::FunctionCallbackInfo<v8::Value>& info) {
    v8::Local<v8::External> external_that = info.Data().As<v8::External>();
    WorkerThreadTest* that = static_cast<WorkerThreadTest*>(
        external_that->Value(gin::kExternalPointerTypeTagDefaultTag));
    info.GetReturnValue().Set(that->should_stop_.load());
  }
};

TEST_F(WorkerThreadTest, ShouldTerminateScriptExecution) {
  using ThreadState = WorkerThread::ThreadState;

  worker_thread_->inspector_task_runner_ = InspectorTaskRunner::Create(nullptr);

  // SetExitCode() and ShouldTerminateScriptExecution() require the lock.
  base::AutoLock dummy_locker(worker_thread_->lock_);

  EXPECT_EQ(ThreadState::kNotStarted, worker_thread_->thread_state_);
  EXPECT_EQ(WorkerThread::TerminationState::kTerminationUnnecessary,
            worker_thread_->ShouldTerminateScriptExecution());

  worker_thread_->SetThreadState(ThreadState::kRunning);
  EXPECT_EQ(WorkerThread::TerminationState::kTerminate,
            worker_thread_->ShouldTerminateScriptExecution());

  worker_thread_->debugger_task_counter_ = 1;
  EXPECT_EQ(WorkerThread::TerminationState::kPostponeTerminate,
            worker_thread_->ShouldTerminateScriptExecution());
  worker_thread_->debugger_task_counter_ = 0;

  worker_thread_->SetThreadState(ThreadState::kReadyToShutdown);
  EXPECT_EQ(WorkerThread::TerminationState::kTerminate,
            worker_thread_->ShouldTerminateScriptExecution());

  worker_thread_->SetExitCode(ExitCode::kGracefullyTerminated);
  EXPECT_EQ(WorkerThread::TerminationState::kTerminationUnnecessary,
            worker_thread_->ShouldTerminateScriptExecution());
}

TEST_F(WorkerThreadTest, AsyncTerminate_OnIdle) {
  ExpectReportingCalls();
  Start();

  // Wait until the initialization completes and the worker thread becomes
  // idle.
  reporting_proxy_->WaitUntilDidEvaluateTopLevelScript();

  // The worker thread is not being blocked, so the worker thread should be
  // gracefully shut down.
  worker_thread_->Terminate();
  EXPECT_TRUE(IsForcibleTerminationTaskScheduled());
  worker_thread_->WaitForShutdownForTesting();
  EXPECT_EQ(ExitCode::kGracefullyTerminated, GetExitCode());
}

TEST_F(WorkerThreadTest, SyncTerminate_OnIdle) {
  ExpectReportingCalls();
  Start();

  // Wait until the initialization completes and the worker thread becomes
  // idle.
  reporting_proxy_->WaitUntilDidEvaluateTopLevelScript();

  worker_thread_->TerminateForTesting();
  worker_thread_->WaitForShutdownForTesting();

  // The worker thread may gracefully shut down before forcible termination
  // runs.
  ExitCode exit_code = GetExitCode();
  EXPECT_TRUE(ExitCode::kGracefullyTerminated == exit_code ||
              ExitCode::kSyncForciblyTerminated == exit_code);
}

TEST_F(WorkerThreadTest, AsyncTerminate_ImmediatelyAfterStart) {
  ExpectReportingCallsForWorkerPossiblyTerminatedBeforeInitialization();
  Start();

  // The worker thread is not being blocked, so the worker thread should be
  // gracefully shut down.
  worker_thread_->Terminate();
  worker_thread_->WaitForShutdownForTesting();
  EXPECT_EQ(ExitCode::kGracefullyTerminated, GetExitCode());
}

TEST_F(WorkerThreadTest, SyncTerminate_ImmediatelyAfterStart) {
  ExpectReportingCallsForWorkerPossiblyTerminatedBeforeInitialization();
  Start();

  // There are two possible cases depending on timing:
  // (1) If the thread hasn't been initialized on the worker thread yet,
  // TerminateForTesting() should wait for initialization and shut down the
  // thread immediately after that.
  // (2) If the thread has already been initialized on the worker thread,
  // TerminateForTesting() should synchronously forcibly terminates the worker
  // script execution.
  worker_thread_->TerminateForTesting();
  worker_thread_->WaitForShutdownForTesting();
  ExitCode exit_code = GetExitCode();
  EXPECT_TRUE(ExitCode::kGracefullyTerminated == exit_code ||
              ExitCode::kSyncForciblyTerminated == exit_code);
}

// TODO(crbug.com/1503519): The test is flaky on Linux TSan
#if BUILDFLAG(IS_LINUX) && defined(THREAD_SANITIZER)
#define MAYBE_AsyncTerminate_WhileTaskIsRunning \
  DISABLED_AsyncTerminate_WhileTaskIsRunning
#else
#define MAYBE_AsyncTerminate_WhileTaskIsRunning \
  AsyncTerminate_WhileTaskIsRunning
#endif
TEST_F(WorkerThreadTest, MAYBE_AsyncTerminate_WhileTaskIsRunning) {
  constexpr base::TimeDelta kDelay = base::Milliseconds(10);
  SetForcibleTerminationDelay(kDelay);

  ExpectReportingCallsForWorkerForciblyTerminated();
  StartWithSourceCodeNotToFinish();
  reporting_proxy_->WaitUntilWillEvaluateScript();

  // Terminate() schedules a forcible termination task.
  worker_thread_->Terminate();
  EXPECT_TRUE(IsForcibleTerminationTaskScheduled());
  EXPECT_EQ(ExitCode::kNotTerminated, GetExitCode());

  // Multiple Terminate() calls should not take effect.
  worker_thread_->Terminate();
  worker_thread_->Terminate();
  EXPECT_EQ(ExitCode::kNotTerminated, GetExitCode());

  // Wait until the forcible termination task runs.
  test::RunDelayedTasks(kDelay);
  worker_thread_->WaitForShutdownForTesting();
  EXPECT_EQ(ExitCode::kAsyncForciblyTerminated, GetExitCode());
}

TEST_F(WorkerThreadTest, SyncTerminate_WhileTaskIsRunning) {
  ExpectReportingCallsForWorkerForciblyTerminated();
  StartWithSourceCodeNotToFinish();
  reporting_proxy_->WaitUntilWillEvaluateScript();

  // TerminateForTesting() synchronously terminates the worker script execution.
  worker_thread_->TerminateForTesting();
  worker_thread_->WaitForShutdownForTesting();
  EXPECT_EQ(ExitCode::kSyncForciblyTerminated, GetExitCode());
}

TEST_F(WorkerThreadTest,
       AsyncTerminateAndThenSyncTerminate_WhileTaskIsRunning) {
  SetForcibleTerminationDelay(base::Milliseconds(10));

  ExpectReportingCallsForWorkerForciblyTerminated();
  StartWithSourceCodeNotToFinish();
  reporting_proxy_->WaitUntilWillEvaluateScript();

  // Terminate() schedules a forcible termination task.
  worker_thread_->Terminate();
  EXPECT_TRUE(IsForcibleTerminationTaskScheduled());
  EXPECT_EQ(ExitCode::kNotTerminated, GetExitCode());

  // TerminateForTesting() should overtake the scheduled forcible termination
  // task.
  worker_thread_->TerminateForTesting();
  worker_thread_->WaitForShutdownForTesting();
  EXPECT_FALSE(IsForcibleTerminationTaskScheduled());
  EXPECT_EQ(ExitCode::kSyncForciblyTerminated, GetExitCode());
}

TEST_F(WorkerThreadTest, Terminate_WhileDebuggerTaskIsRunningOnInitialization) {
  constexpr base::TimeDelta kDelay = base::Milliseconds(10);
  base::RunLoop loop;
  SetForcibleTerminationDelay(kDelay);

  EXPECT_CALL(*reporting_proxy_, DidCreateWorkerGlobalScope(_)).Times(1);
  EXPECT_CALL(*reporting_proxy_, WillDestroyWorkerGlobalScope()).Times(1);
  EXPECT_CALL(*reporting_proxy_, DidTerminateWorkerThread()).Times(1);

  // Set wait_for_debugger so that the worker thread can pause
  // on initialization to run debugger tasks.
  auto devtools_params = std::make_unique<WorkerDevToolsParams>();
  devtools_params->wait_for_debugger = true;

  worker_thread_->Start(GlobalScopeCreationParams::CreateForWorkerForTesting(
                            security_origin_.get(), KURL("http://fake.url/")),
                        WorkerBackingThreadStartupData::CreateDefault(),
                        std::move(devtools_params));

  // Used to wait for worker thread termination in a debugger task on the
  // worker thread.
  base::WaitableEvent waitable_event;
  PostCrossThreadTask(
      *worker_thread_->GetTaskRunner(TaskType::kInternalInspector), FROM_HERE,
      CrossThreadBindOnce(&WaitForSignalTask,
                          CrossThreadUnretained(worker_thread_.get()),
                          CrossThreadUnretained(&waitable_event),
                          CrossThreadOnceClosure(loop.QuitClosure())));

  // Wait for the debugger task.
  loop.Run();
  {
    base::AutoLock lock(worker_thread_->lock_);
    EXPECT_EQ(1, worker_thread_->debugger_task_counter_);
  }

  // Terminate() schedules a forcible termination task.
  worker_thread_->Terminate();
  EXPECT_TRUE(IsForcibleTerminationTaskScheduled());
  EXPECT_EQ(ExitCode::kNotTerminated, GetExitCode());

  // Wait until the task runs. It shouldn't terminate the script execution
  // because of the running debugger task but it should get reposted.
  test::RunDelayedTasks(kDelay);
  {
    base::AutoLock lock(worker_thread_->lock_);
    EXPECT_EQ(WorkerThread::TerminationState::kPostponeTerminate,
              worker_thread_->ShouldTerminateScriptExecution());
  }
  EXPECT_TRUE(IsForcibleTerminationTaskScheduled());
  EXPECT_EQ(ExitCode::kNotTerminated, GetExitCode());

  // Resume the debugger task. Shutdown starts after that.
  waitable_event.Signal();
  worker_thread_->WaitForShutdownForTesting();
  EXPECT_EQ(ExitCode::kGracefullyTerminated, GetExitCode());
}

TEST_F(WorkerThreadTest, Terminate_WhileDebuggerTaskIsRunning) {
  constexpr base::TimeDelta kDelay = base::Milliseconds(10);
  base::RunLoop loop;
  SetForcibleTerminationDelay(kDelay);

  ExpectReportingCalls();
  Start();
  reporting_proxy_->WaitUntilDidEvaluateTopLevelScript();

  // Used to wait for worker thread termination in a debugger task on the
  // worker thread.
  base::WaitableEvent waitable_event;
  PostCrossThreadTask(
      *worker_thread_->GetTaskRunner(TaskType::kInternalInspector), FROM_HERE,
      CrossThreadBindOnce(&WaitForSignalTask,
                          CrossThreadUnretained(worker_thread_.get()),
                          CrossThreadUnretained(&waitable_event),
                          CrossThreadOnceClosure(loop.QuitClosure())));

  // Wait for the debugger task.
  loop.Run();
  {
    base::AutoLock lock(worker_thread_->lock_);
    EXPECT_EQ(1, worker_thread_->debugger_task_counter_);
  }

  // Terminate() schedules a forcible termination task.
  worker_thread_->Terminate();
  EXPECT_TRUE(IsForcibleTerminationTaskScheduled());
  EXPECT_EQ(ExitCode::kNotTerminated, GetExitCode());

  // Wait until the task runs. It shouldn't terminate the script execution
  // because of the running debugger task but it should get reposted.
  test::RunDelayedTasks(kDelay);
  {
    base::AutoLock lock(worker_thread_->lock_);
    EXPECT_EQ(WorkerThread::TerminationState::kPostponeTerminate,
              worker_thread_->ShouldTerminateScriptExecution());
  }
  EXPECT_TRUE(IsForcibleTerminationTaskScheduled());
  EXPECT_EQ(ExitCode::kNotTerminated, GetExitCode());

  // Resume the debugger task. Shutdown starts after that.
  waitable_event.Signal();
  worker_thread_->WaitForShutdownForTesting();
  EXPECT_EQ(ExitCode::kGracefullyTerminated, GetExitCode());
}

// TODO(https://crbug.com/1072997): This test occasionally crashes.
TEST_F(WorkerThreadTest, DISABLED_TerminateWorkerWhileChildIsLoading) {
  base::RunLoop loop;
  ExpectReportingCalls();
  Start();
  reporting_proxy_->WaitUntilDidEvaluateTopLevelScript();

  NestedWorkerHelper nested_worker_helper;
  // Create a nested worker from the worker thread.
  PostCrossThreadTask(
      *worker_thread_->GetTaskRunner(TaskType::kInternalTest), FROM_HERE,
      CrossThreadBindOnce(&CreateNestedWorkerThenTerminateParent,
                          CrossThreadUnretained(worker_thread_.get()),
                          CrossThreadUnretained(&nested_worker_helper),
                          CrossThreadBindOnce(loop.QuitClosure())));
  loop.Run();

  base::WaitableEvent waitable_event;
  PostCrossThreadTask(
      *worker_thread_->GetWorkerBackingThread().BackingThread().GetTaskRunner(),
      FROM_HERE,
      CrossThreadBindOnce(&VerifyParentAndChildAreTerminated,
                          CrossThreadUnretained(worker_thread_.get()),
                          CrossThreadUnretained(&nested_worker_helper),
                          CrossThreadUnretained(&waitable_event)));
  waitable_event.Wait();
}

// Tests terminating a worker when debugger is paused.
// TODO(crbug.com/1503316): The test is flaky on Linux TSan
#if BUILDFLAG(IS_LINUX) && defined(THREAD_SANITIZER)
#define MAYBE_TerminateWhileWorkerPausedByDebugger \
  DISABLED_TerminateWhileWorkerPausedByDebugger
#else
#define MAYBE_TerminateWhileWorkerPausedByDebugger \
  TerminateWhileWorkerPausedByDebugger
#endif
TEST_F(WorkerThreadTest, MAYBE_TerminateWhileWorkerPausedByDebugger) {
  constexpr base::TimeDelta kDelay = base::Milliseconds(10);
  SetForcibleTerminationDelay(kDelay);

  ExpectReportingCallsForWorkerForciblyTerminated();
  StartWithSourceCodeNotToFinish();
  reporting_proxy_->WaitUntilWillEvaluateScript();

  worker_thread_->GetIsolate()->RequestInterrupt(&PauseExecution,
                                                 worker_thread_.get());

  // Terminate() schedules a forcible termination task.
  worker_thread_->Terminate();
  EXPECT_TRUE(IsForcibleTerminationTaskScheduled());
  EXPECT_EQ(ExitCode::kNotTerminated, GetExitCode());

  test::RunDelayedTasks(kDelay);
  worker_thread_->WaitForShutdownForTesting();
  EXPECT_EQ(ExitCode::kAsyncForciblyTerminated, GetExitCode());
}

// TODO(crbug.com/1503287): The test is flaky on Linux TSan
#if BUILDFLAG(IS_LINUX) && defined(THREAD_SANITIZER)
#define MAYBE_TerminateFrozenScript DISABLED_TerminateFrozenScript
#else
#define MAYBE_TerminateFrozenScript TerminateFrozenScript
#endif
TEST_F(WorkerThreadTest, MAYBE_TerminateFrozenScript) {
  constexpr base::TimeDelta kDelay = base::Milliseconds(10);
  SetForcibleTerminationDelay(kDelay);

  // The global scope must not be destroyed while the script is still running,
  // as the script may still use memory that destroying it frees.
  {
    testing::InSequence s;
    ExpectReportingCallsForWorkerForciblyTerminated();
  }
  StartWithSourceCodeNotToFinish();
  reporting_proxy_->WaitUntilWillEvaluateScript();

  FreezeAndWaitForNestedLoop(false /* is_in_back_forward_cache */);

  // The interrupted script is terminated right away, without the forcible
  // termination task, which doesn't run here.
  worker_thread_->Terminate();
  worker_thread_->WaitForShutdownForTesting();
  EXPECT_EQ(ExitCode::kGracefullyTerminated, GetExitCode());
}

// TODO(crbug.com/1508694): The test is flaky on Linux TSan
#if BUILDFLAG(IS_LINUX) && defined(THREAD_SANITIZER)
#define MAYBE_NestedPauseFreeze DISABLED_NestedPauseFreeze
#else
#define MAYBE_NestedPauseFreeze NestedPauseFreeze
#endif
TEST_F(WorkerThreadTest, MAYBE_NestedPauseFreeze) {
  constexpr base::TimeDelta kDelay = base::Milliseconds(10);
  SetForcibleTerminationDelay(kDelay);

  ExpectReportingCallsForWorkerForciblyTerminated();
  StartWithSourceCodeNotToFinish();
  reporting_proxy_->WaitUntilWillEvaluateScript();

  base::WaitableEvent child_waitable;
  PostCrossThreadTask(
      *worker_thread_->GetTaskRunner(TaskType::kInternalTest), FROM_HERE,
      CrossThreadBindOnce(&base::WaitableEvent::Signal,
                          CrossThreadUnretained(&child_waitable)));

  // Pause() enters a nested event loop where the kInternalTest should run.
  worker_thread_->Pause();
  worker_thread_->Freeze(false /* is_in_back_forward_cache */);
  child_waitable.Wait();

  // Resume Freeze.
  worker_thread_->Unfreeze();

  // Resume Pause.
  worker_thread_->Resume();

  // Ensure an extra Resume does nothing. Since this is called from
  // the javascript debugger API.
  worker_thread_->Resume();

  // Terminate() schedules a forcible termination task.
  worker_thread_->Terminate();
  EXPECT_TRUE(IsForcibleTerminationTaskScheduled());
  EXPECT_EQ(ExitCode::kNotTerminated, GetExitCode());

  test::RunDelayedTasks(kDelay);
  worker_thread_->WaitForShutdownForTesting();
  EXPECT_EQ(ExitCode::kAsyncForciblyTerminated, GetExitCode());
}

// TODO(crbug.com/1508694): The test is flaky on Linux TSan
#if BUILDFLAG(IS_LINUX) && defined(THREAD_SANITIZER)
#define MAYBE_NestedPauseFreezeNoInterrupts \
  DISABLED_NestedPauseFreezeNoInterrupts
#else
#define MAYBE_NestedPauseFreezeNoInterrupts NestedPauseFreezeNoInterrupts
#endif
TEST_F(WorkerThreadTest, MAYBE_NestedPauseFreezeNoInterrupts) {
  constexpr base::TimeDelta kDelay = base::Milliseconds(10);
  SetForcibleTerminationDelay(kDelay);

  ExpectReportingCalls();
  Start();
  reporting_proxy_->WaitUntilDidEvaluateTopLevelScript();

  base::WaitableEvent child_waitable;
  PostCrossThreadTask(
      *worker_thread_->GetTaskRunner(TaskType::kInternalTest), FROM_HERE,
      CrossThreadBindOnce(&base::WaitableEvent::Signal,
                          CrossThreadUnretained(&child_waitable)));

  child_waitable.Wait();
  base::WaitableEvent child_waitable2;
  PostCrossThreadTask(
      *worker_thread_->GetTaskRunner(TaskType::kInternalTest), FROM_HERE,
      CrossThreadBindOnce(&base::WaitableEvent::Signal,
                          CrossThreadUnretained(&child_waitable2)));

  // Pause() enters a nested event loop where the kInternalTest should run.
  worker_thread_->Pause();
  worker_thread_->Freeze(false /* is_in_back_forward_cache */);
  child_waitable2.Wait();

  // Resume for Freeze.
  worker_thread_->Unfreeze();

  // Resume for Pause.
  worker_thread_->Resume();

  // Ensure an extra Resume does nothing. Since this is called from
  // the javascript debugger API.
  worker_thread_->Resume();

  // Terminate() schedules a forcible termination task.
  worker_thread_->Terminate();
  EXPECT_TRUE(IsForcibleTerminationTaskScheduled());
  EXPECT_EQ(ExitCode::kNotTerminated, GetExitCode());

  test::RunDelayedTasks(kDelay);
  worker_thread_->WaitForShutdownForTesting();
  EXPECT_EQ(ExitCode::kGracefullyTerminated, GetExitCode());
}

// A freeze reaches a busy worker as a V8 interrupt, and V8 may serve it at a
// loop stack check that optimized code assumes writes no memory. The nested
// message loop that the freeze runs must therefore not tear down the global
// scope (which detaches and frees ArrayBuffer backing stores, e.g. mapped
// GPUBuffer ranges) while the interrupted script is still running.
// Like the other frozen worker tests, this is disabled on Linux TSan.
#if BUILDFLAG(IS_LINUX) && defined(THREAD_SANITIZER)
#define MAYBE_FreezeClosingScript DISABLED_FreezeClosingScript
#else
#define MAYBE_FreezeClosingScript FreezeClosingScript
#endif
TEST_F(WorkerThreadTest, MAYBE_FreezeClosingScript) {
  constexpr base::TimeDelta kDelay = base::Milliseconds(10);
  SetForcibleTerminationDelay(kDelay);

  {
    testing::InSequence s;
    ExpectReportingCallsForWorkerForciblyTerminated();
  }
  EXPECT_CALL(*reporting_proxy_, DidCloseWorkerGlobalScope()).Times(1);
  ON_CALL(*reporting_proxy_, WillEvaluateScriptMock()).WillByDefault([this] {
    // Same as the script calling self.close() and then carrying on running.
    To<WorkerGlobalScope>(worker_thread_->GlobalScope())->close();
  });
  StartWithSourceCodeNotToFinish();
  reporting_proxy_->WaitUntilWillEvaluateScript();

  FreezeAndWaitForNestedLoop(true /* is_in_back_forward_cache */);

  // The interrupted script is terminated right away, without the forcible
  // termination task, which doesn't run here.
  worker_thread_->Terminate();
  worker_thread_->WaitForShutdownForTesting();
  EXPECT_EQ(ExitCode::kGracefullyTerminated, GetExitCode());
}

// After shutdown is deferred, DidProcessTask() of the interrupted task must run
// it without running microtasks first.
// Like the other frozen worker tests, this is disabled on Linux TSan.
#if BUILDFLAG(IS_LINUX) && defined(THREAD_SANITIZER)
#define MAYBE_TerminateFrozenScriptSkipsMicrotasks \
  DISABLED_TerminateFrozenScriptSkipsMicrotasks
#else
#define MAYBE_TerminateFrozenScriptSkipsMicrotasks \
  TerminateFrozenScriptSkipsMicrotasks
#endif
TEST_F(WorkerThreadTest, MAYBE_TerminateFrozenScriptSkipsMicrotasks) {
  {
    testing::InSequence s;
    ExpectReportingCallsForWorkerForciblyTerminated();
  }
  // A microtask queued after the script stops must not run once shutdown has
  // been deferred.
  std::atomic<bool> microtask_ran{false};
  ON_CALL(*reporting_proxy_, DidEvaluateTopLevelScriptMock(_, _))
      .WillByDefault([this, &microtask_ran] {
        worker_thread_->GlobalScope()
            ->GetAgent()
            ->event_loop()
            ->EnqueueMicrotask(
                base::BindOnce([](std::atomic<bool>* ran) { *ran = true; },
                               base::Unretained(&microtask_ran)));
      });
  StartWithSourceCodeNotToFinish();
  reporting_proxy_->WaitUntilWillEvaluateScript();

  FreezeAndWaitForNestedLoop(true /* is_in_back_forward_cache */);

  worker_thread_->Terminate();
  worker_thread_->WaitForShutdownForTesting();
  EXPECT_EQ(ExitCode::kGracefullyTerminated, GetExitCode());
  EXPECT_FALSE(microtask_ran);
}

// Like FreezeClosingScript, but the worker is resumed and the script finishes
// on its own. close() must be handled only after the script finishes.
// Like the other frozen worker tests, this is disabled on Linux TSan.
#if BUILDFLAG(IS_LINUX) && defined(THREAD_SANITIZER)
#define MAYBE_ResumeFrozenClosingScript DISABLED_ResumeFrozenClosingScript
#else
#define MAYBE_ResumeFrozenClosingScript ResumeFrozenClosingScript
#endif
TEST_F(WorkerThreadTest, MAYBE_ResumeFrozenClosingScript) {
  constexpr base::TimeDelta kDelay = base::Milliseconds(10);
  SetForcibleTerminationDelay(kDelay);

  {
    testing::InSequence s;
    ExpectReportingCalls();
  }
  EXPECT_CALL(*reporting_proxy_, DidCloseWorkerGlobalScope()).Times(1);
  ON_CALL(*reporting_proxy_, WillEvaluateScriptMock()).WillByDefault([this] {
    // Same as the script calling self.close() and then carrying on
    // running.
    To<WorkerGlobalScope>(worker_thread_->GlobalScope())->close();
    InstallShouldStop();
  });
  worker_thread_->StartWithSourceCode(security_origin_.get(),
                                      "while (!shouldStop()) {}");
  reporting_proxy_->WaitUntilWillEvaluateScript();

  FreezeAndWaitForNestedLoop(true /* is_in_back_forward_cache */);

  // Resume Freeze, and let the script finish. close() is handled after that.
  worker_thread_->Unfreeze();
  should_stop_ = true;
  reporting_proxy_->WaitUntilDidEvaluateTopLevelScript();

  worker_thread_->Terminate();
  worker_thread_->WaitForShutdownForTesting();
  EXPECT_EQ(ExitCode::kGracefullyTerminated, GetExitCode());
}

TEST_F(WorkerThreadTest, FreezeAndUnfreezeWhileBackingThreadBlocked) {
  ExpectReportingCalls();
  Start();
  reporting_proxy_->WaitUntilDidEvaluateTopLevelScript();

  {
    ScopedBackingThreadBlocker blocker(worker_thread_.get());
    worker_thread_->Freeze(/*is_in_back_forward_cache=*/true);
    worker_thread_->Unfreeze();
  }

  WorkerPauseState state = ProbePauseState(worker_thread_.get());
  EXPECT_EQ(FrameLifecycleState::kRunning, state.lifecycle_state);
  EXPECT_FALSE(state.is_in_back_forward_cache);
  EXPECT_EQ(LoaderFreezeMode::kNone, state.loader_freeze_mode);
  EXPECT_FALSE(state.is_in_nested_loop);

  worker_thread_->Terminate();
  worker_thread_->WaitForShutdownForTesting();
  EXPECT_EQ(ExitCode::kGracefullyTerminated, GetExitCode());
}

TEST_F(WorkerThreadTest, PauseAndResumeWhileBackingThreadBlocked) {
  ExpectReportingCalls();
  Start();
  reporting_proxy_->WaitUntilDidEvaluateTopLevelScript();

  {
    ScopedBackingThreadBlocker blocker(worker_thread_.get());
    worker_thread_->Pause();
    worker_thread_->Resume();
  }

  WorkerPauseState state = ProbePauseState(worker_thread_.get());
  EXPECT_EQ(FrameLifecycleState::kRunning, state.lifecycle_state);
  EXPECT_EQ(LoaderFreezeMode::kNone, state.loader_freeze_mode);
  EXPECT_FALSE(state.is_in_nested_loop);

  worker_thread_->Terminate();
  worker_thread_->WaitForShutdownForTesting();
  EXPECT_EQ(ExitCode::kGracefullyTerminated, GetExitCode());
}

TEST_F(WorkerThreadTest, StartWithPendingFreezeAndUnfreeze) {
  EXPECT_CALL(*reporting_proxy_, DidCreateWorkerGlobalScope(_)).Times(1);
  EXPECT_CALL(*reporting_proxy_, WillDestroyWorkerGlobalScope()).Times(1);
  EXPECT_CALL(*reporting_proxy_, DidTerminateWorkerThread()).Times(1);

  worker_thread_->Freeze(/*is_in_back_forward_cache=*/true);
  {
    ScopedBackingThreadBlocker blocker(worker_thread_.get());
    worker_thread_->Start(GlobalScopeCreationParams::CreateForWorkerForTesting(
                              security_origin_.get(), KURL("http://fake.url/")),
                          WorkerBackingThreadStartupData::CreateDefault(),
                          std::make_unique<WorkerDevToolsParams>());
    worker_thread_->Unfreeze();
  }

  WorkerPauseState state = ProbePauseState(worker_thread_.get());
  EXPECT_EQ(FrameLifecycleState::kRunning, state.lifecycle_state);
  EXPECT_FALSE(state.is_in_back_forward_cache);
  EXPECT_FALSE(state.is_in_nested_loop);

  worker_thread_->Terminate();
  worker_thread_->WaitForShutdownForTesting();
  EXPECT_EQ(ExitCode::kGracefullyTerminated, GetExitCode());
}

TEST_F(WorkerThreadTest, UnfreezeOnWorkerThreadBeforeQueuedFreezeRuns) {
  ExpectReportingCalls();
  Start();
  reporting_proxy_->WaitUntilDidEvaluateTopLevelScript();

  scoped_refptr<base::SingleThreadTaskRunner> backing_task_runner =
      worker_thread_->GetWorkerBackingThread().BackingThread().GetTaskRunner();
  base::WaitableEvent worker_blocked;
  base::WaitableEvent unblock_worker;
  base::WaitableEvent unfreeze_done;

  PostCrossThreadTask(
      *backing_task_runner, FROM_HERE,
      CrossThreadBindOnce(
          [](WorkerThread* worker, base::WaitableEvent* blocked,
             base::WaitableEvent* unblock, base::WaitableEvent* done) {
            blocked->Signal();
            unblock->Wait();
            // Freeze() has already updated `freeze_state_` and queued a sync
            // task that has not executed yet. Unfreeze() clears `freeze_state_`
            // so the queued sync sees the worker should remain running.
            worker->Unfreeze();
            done->Signal();
          },
          CrossThreadUnretained(worker_thread_.get()),
          CrossThreadUnretained(&worker_blocked),
          CrossThreadUnretained(&unblock_worker),
          CrossThreadUnretained(&unfreeze_done)));

  worker_blocked.Wait();
  worker_thread_->Freeze(/*is_in_back_forward_cache=*/true);
  unblock_worker.Signal();
  unfreeze_done.Wait();

  WorkerPauseState state = ProbePauseState(worker_thread_.get());
  EXPECT_EQ(FrameLifecycleState::kRunning, state.lifecycle_state);
  EXPECT_FALSE(state.is_in_nested_loop);

  worker_thread_->Terminate();
  worker_thread_->WaitForShutdownForTesting();
  EXPECT_EQ(ExitCode::kGracefullyTerminated, GetExitCode());
}

TEST_F(WorkerThreadTest, UnfreezeOnWorkerThreadWhilePausedWithQueuedFreeze) {
  ExpectReportingCalls();
  Start();
  reporting_proxy_->WaitUntilDidEvaluateTopLevelScript();

  worker_thread_->Pause();
  WorkerPauseState paused_state = ProbePauseState(worker_thread_.get());
  EXPECT_EQ(FrameLifecycleState::kPaused, paused_state.lifecycle_state);
  EXPECT_TRUE(paused_state.is_in_nested_loop);

  scoped_refptr<base::SingleThreadTaskRunner> backing_task_runner =
      worker_thread_->GetWorkerBackingThread().BackingThread().GetTaskRunner();
  base::WaitableEvent worker_blocked;
  base::WaitableEvent unblock_worker;
  base::WaitableEvent unfreeze_done;
  bool is_in_nested_loop_after_unfreeze = false;

  PostCrossThreadTask(
      *backing_task_runner, FROM_HERE,
      CrossThreadBindOnce(
          [](WorkerThread* worker, base::WaitableEvent* blocked,
             base::WaitableEvent* unblock, bool* out_in_nested_loop,
             base::WaitableEvent* done) {
            blocked->Signal();
            unblock->Wait();
            // Unfreeze() clears the queued Freeze() without exiting Pause()'s
            // nested loop.
            worker->Unfreeze();
            *out_in_nested_loop = IsInNestedLoopOnWorkerThread(worker);
            done->Signal();
          },
          CrossThreadUnretained(worker_thread_.get()),
          CrossThreadUnretained(&worker_blocked),
          CrossThreadUnretained(&unblock_worker),
          CrossThreadUnretained(&is_in_nested_loop_after_unfreeze),
          CrossThreadUnretained(&unfreeze_done)));

  worker_blocked.Wait();
  worker_thread_->Freeze(/*is_in_back_forward_cache=*/true);
  unblock_worker.Signal();
  unfreeze_done.Wait();

  EXPECT_TRUE(is_in_nested_loop_after_unfreeze);
  WorkerPauseState after_drain = ProbePauseState(worker_thread_.get());
  EXPECT_EQ(FrameLifecycleState::kPaused, after_drain.lifecycle_state);
  EXPECT_FALSE(after_drain.is_in_back_forward_cache);
  EXPECT_EQ(LoaderFreezeMode::kStrict, after_drain.loader_freeze_mode);
  EXPECT_TRUE(after_drain.is_in_nested_loop);

  worker_thread_->Resume();
  WorkerPauseState resumed = ProbePauseState(worker_thread_.get());
  EXPECT_EQ(FrameLifecycleState::kRunning, resumed.lifecycle_state);
  EXPECT_FALSE(resumed.is_in_nested_loop);

  worker_thread_->Terminate();
  worker_thread_->WaitForShutdownForTesting();
  EXPECT_EQ(ExitCode::kGracefullyTerminated, GetExitCode());
}

TEST_F(WorkerThreadTest, FreezeUpgradesBackForwardCacheStateWhileFrozen) {
  ExpectReportingCalls();
  Start();
  reporting_proxy_->WaitUntilDidEvaluateTopLevelScript();

  // Upgrade while already frozen on the worker thread.
  worker_thread_->Freeze(/*is_in_back_forward_cache=*/false);
  WorkerPauseState state = ProbePauseState(worker_thread_.get());
  EXPECT_EQ(FrameLifecycleState::kFrozen, state.lifecycle_state);
  EXPECT_FALSE(state.is_in_back_forward_cache);
  EXPECT_EQ(LoaderFreezeMode::kStrict, state.loader_freeze_mode);
  EXPECT_TRUE(state.is_in_nested_loop);

  worker_thread_->Freeze(/*is_in_back_forward_cache=*/true);
  state = ProbePauseState(worker_thread_.get());
  EXPECT_EQ(FrameLifecycleState::kFrozen, state.lifecycle_state);
  EXPECT_TRUE(state.is_in_back_forward_cache);
  EXPECT_EQ(LoaderFreezeMode::kBufferIncoming, state.loader_freeze_mode);
  EXPECT_TRUE(state.is_in_nested_loop);

  // A subsequent non-BFCache Freeze() does not downgrade an active BFCache
  // freeze.
  worker_thread_->Freeze(/*is_in_back_forward_cache=*/false);
  state = ProbePauseState(worker_thread_.get());
  EXPECT_EQ(FrameLifecycleState::kFrozen, state.lifecycle_state);
  EXPECT_TRUE(state.is_in_back_forward_cache);
  EXPECT_EQ(LoaderFreezeMode::kBufferIncoming, state.loader_freeze_mode);
  EXPECT_TRUE(state.is_in_nested_loop);

  worker_thread_->Unfreeze();
  state = ProbePauseState(worker_thread_.get());
  EXPECT_EQ(FrameLifecycleState::kRunning, state.lifecycle_state);
  EXPECT_FALSE(state.is_in_back_forward_cache);
  EXPECT_FALSE(state.is_in_nested_loop);

  // Upgrade while the initial Freeze(false) is still queued.
  {
    ScopedBackingThreadBlocker blocker(worker_thread_.get());
    worker_thread_->Freeze(/*is_in_back_forward_cache=*/false);
    worker_thread_->Freeze(/*is_in_back_forward_cache=*/true);
  }

  state = ProbePauseState(worker_thread_.get());
  EXPECT_EQ(FrameLifecycleState::kFrozen, state.lifecycle_state);
  EXPECT_TRUE(state.is_in_back_forward_cache);
  EXPECT_EQ(LoaderFreezeMode::kBufferIncoming, state.loader_freeze_mode);
  EXPECT_TRUE(state.is_in_nested_loop);

  worker_thread_->Unfreeze();
  state = ProbePauseState(worker_thread_.get());
  EXPECT_EQ(FrameLifecycleState::kRunning, state.lifecycle_state);
  EXPECT_FALSE(state.is_in_nested_loop);

  worker_thread_->Terminate();
  worker_thread_->WaitForShutdownForTesting();
  EXPECT_EQ(ExitCode::kGracefullyTerminated, GetExitCode());
}

TEST_F(WorkerThreadTest, PauseAndFreezeAreIndependent) {
  ExpectReportingCalls();
  Start();
  reporting_proxy_->WaitUntilDidEvaluateTopLevelScript();

  // Pause() -> Freeze(true) -> Unfreeze() must restore Paused / kStrict while
  // staying in the nested loop, and duplicate Unfreeze() must not clear
  // Pause().
  worker_thread_->Pause();
  worker_thread_->Freeze(/*is_in_back_forward_cache=*/true);
  WorkerPauseState state = ProbePauseState(worker_thread_.get());
  EXPECT_EQ(FrameLifecycleState::kFrozen, state.lifecycle_state);
  EXPECT_TRUE(state.is_in_back_forward_cache);
  EXPECT_EQ(LoaderFreezeMode::kBufferIncoming, state.loader_freeze_mode);
  EXPECT_TRUE(state.is_in_nested_loop);

  worker_thread_->Unfreeze();
  worker_thread_->Unfreeze();
  state = ProbePauseState(worker_thread_.get());
  EXPECT_EQ(FrameLifecycleState::kPaused, state.lifecycle_state);
  EXPECT_FALSE(state.is_in_back_forward_cache);
  EXPECT_EQ(LoaderFreezeMode::kStrict, state.loader_freeze_mode);
  EXPECT_TRUE(state.is_in_nested_loop);

  worker_thread_->Resume();
  state = ProbePauseState(worker_thread_.get());
  EXPECT_EQ(FrameLifecycleState::kRunning, state.lifecycle_state);
  EXPECT_EQ(LoaderFreezeMode::kNone, state.loader_freeze_mode);
  EXPECT_FALSE(state.is_in_nested_loop);

  // Freeze(true) -> Pause() -> Resume() must preserve Frozen / BFCache state
  // throughout, and duplicate Resume() must not clear an active Freeze().
  worker_thread_->Freeze(/*is_in_back_forward_cache=*/true);
  worker_thread_->Pause();
  state = ProbePauseState(worker_thread_.get());
  EXPECT_EQ(FrameLifecycleState::kFrozen, state.lifecycle_state);
  EXPECT_TRUE(state.is_in_back_forward_cache);
  EXPECT_EQ(LoaderFreezeMode::kBufferIncoming, state.loader_freeze_mode);
  EXPECT_TRUE(state.is_in_nested_loop);

  worker_thread_->Resume();
  worker_thread_->Resume();
  state = ProbePauseState(worker_thread_.get());
  EXPECT_EQ(FrameLifecycleState::kFrozen, state.lifecycle_state);
  EXPECT_TRUE(state.is_in_back_forward_cache);
  EXPECT_EQ(LoaderFreezeMode::kBufferIncoming, state.loader_freeze_mode);
  EXPECT_TRUE(state.is_in_nested_loop);

  worker_thread_->Unfreeze();
  state = ProbePauseState(worker_thread_.get());
  EXPECT_EQ(FrameLifecycleState::kRunning, state.lifecycle_state);
  EXPECT_EQ(LoaderFreezeMode::kNone, state.loader_freeze_mode);
  EXPECT_FALSE(state.is_in_nested_loop);

  worker_thread_->Terminate();
  worker_thread_->WaitForShutdownForTesting();
  EXPECT_EQ(ExitCode::kGracefullyTerminated, GetExitCode());
}

// Regression test for https://crbug.com/40868102: Freeze() must propagate to
// nested child workers without waiting for the parent worker thread to run.
TEST_F(WorkerThreadTest, FreezeAndUnfreezePropagateToNestedChildWorker) {
  ExpectReportingCalls();
  Start();
  reporting_proxy_->WaitUntilDidEvaluateTopLevelScript();

  NestedWorkerHelper nested_helper;
  StartNestedChildWorker(worker_thread_.get(), &nested_helper);
  EXPECT_EQ(FrameLifecycleState::kRunning,
            ProbePauseState(nested_helper.worker_thread.get()).lifecycle_state);

  // Block the parent backing thread and confirm Freeze(true) propagates to the
  // nested child before the parent thread runs
  // SyncPauseOrFreezeStateOnWorkerThread().
  {
    ScopedBackingThreadBlocker blocker(worker_thread_.get());
    worker_thread_->Freeze(/*is_in_back_forward_cache=*/true);
    WorkerPauseState child_state =
        ProbePauseState(nested_helper.worker_thread.get());
    EXPECT_EQ(FrameLifecycleState::kFrozen, child_state.lifecycle_state);
    EXPECT_TRUE(child_state.is_in_back_forward_cache);
    EXPECT_EQ(LoaderFreezeMode::kBufferIncoming,
              child_state.loader_freeze_mode);
    EXPECT_TRUE(child_state.is_in_nested_loop);

    // Duplicate Freeze(true) on parent remains idempotent.
    worker_thread_->Freeze(/*is_in_back_forward_cache=*/true);
  }

  WorkerPauseState parent_state = ProbePauseState(worker_thread_.get());
  EXPECT_EQ(FrameLifecycleState::kFrozen, parent_state.lifecycle_state);
  EXPECT_TRUE(parent_state.is_in_back_forward_cache);
  EXPECT_TRUE(parent_state.is_in_nested_loop);
  WorkerPauseState child_state =
      ProbePauseState(nested_helper.worker_thread.get());
  EXPECT_TRUE(child_state.is_in_nested_loop);

  // Pausing then resuming the parent does not unfreeze the child.
  worker_thread_->Pause();
  worker_thread_->Resume();
  child_state = ProbePauseState(nested_helper.worker_thread.get());
  EXPECT_EQ(FrameLifecycleState::kFrozen, child_state.lifecycle_state);
  EXPECT_TRUE(child_state.is_in_back_forward_cache);
  EXPECT_TRUE(child_state.is_in_nested_loop);

  // Unfreeze() propagates and is idempotent.
  worker_thread_->Unfreeze();
  worker_thread_->Unfreeze();
  parent_state = ProbePauseState(worker_thread_.get());
  EXPECT_EQ(FrameLifecycleState::kRunning, parent_state.lifecycle_state);
  EXPECT_FALSE(parent_state.is_in_nested_loop);
  child_state = ProbePauseState(nested_helper.worker_thread.get());
  EXPECT_EQ(FrameLifecycleState::kRunning, child_state.lifecycle_state);
  EXPECT_FALSE(child_state.is_in_nested_loop);

  TerminateNestedChildWorker(worker_thread_.get(), &nested_helper);

  worker_thread_->Terminate();
  worker_thread_->WaitForShutdownForTesting();
  EXPECT_EQ(ExitCode::kGracefullyTerminated, GetExitCode());
}

TEST_F(WorkerThreadTest, ChildRegisteredWhileParentFrozenIsFrozen) {
  ExpectReportingCalls();
  Start();
  reporting_proxy_->WaitUntilDidEvaluateTopLevelScript();

  worker_thread_->Freeze(/*is_in_back_forward_cache=*/true);
  WorkerPauseState parent_state = ProbePauseState(worker_thread_.get());
  EXPECT_EQ(FrameLifecycleState::kFrozen, parent_state.lifecycle_state);
  EXPECT_TRUE(parent_state.is_in_nested_loop);

  NestedWorkerHelper nested_helper;
  StartNestedChildWorker(worker_thread_.get(), &nested_helper);

  WorkerPauseState child_state =
      ProbePauseState(nested_helper.worker_thread.get());
  EXPECT_EQ(FrameLifecycleState::kFrozen, child_state.lifecycle_state);
  EXPECT_TRUE(child_state.is_in_back_forward_cache);
  EXPECT_EQ(LoaderFreezeMode::kBufferIncoming, child_state.loader_freeze_mode);
  EXPECT_TRUE(child_state.is_in_nested_loop);

  worker_thread_->Unfreeze();
  child_state = ProbePauseState(nested_helper.worker_thread.get());
  EXPECT_EQ(FrameLifecycleState::kRunning, child_state.lifecycle_state);
  EXPECT_FALSE(child_state.is_in_back_forward_cache);
  EXPECT_FALSE(child_state.is_in_nested_loop);

  TerminateNestedChildWorker(worker_thread_.get(), &nested_helper);

  worker_thread_->Terminate();
  worker_thread_->WaitForShutdownForTesting();
  EXPECT_EQ(ExitCode::kGracefullyTerminated, GetExitCode());
}

TEST_F(WorkerThreadTest, PauseFreezeAndResumeIgnoredAfterShutdown) {
  ExpectReportingCalls();
  Start();
  reporting_proxy_->WaitUntilDidEvaluateTopLevelScript();

  worker_thread_->Freeze(/*is_in_back_forward_cache=*/false);
  EXPECT_TRUE(ProbePauseState(worker_thread_.get()).is_in_nested_loop);

  worker_thread_->Terminate();
  worker_thread_->WaitForShutdownForTesting();
  EXPECT_EQ(ExitCode::kGracefullyTerminated, GetExitCode());

  worker_thread_->StartTrackingMainThreadBackingThreadAccess();
  worker_thread_->Freeze(/*is_in_back_forward_cache=*/true);
  worker_thread_->Pause();
  worker_thread_->Unfreeze();
  worker_thread_->Resume();
  EXPECT_FALSE(worker_thread_->StopTrackingMainThreadBackingThreadAccess());
}

TEST_F(WorkerThreadTest, FreezeDuringInitializationBlocksTopLevelScript) {
  EXPECT_CALL(*reporting_proxy_, DidCreateWorkerGlobalScope(_)).Times(1);
  EXPECT_CALL(*reporting_proxy_, WillEvaluateScriptMock()).Times(0);
  EXPECT_CALL(*reporting_proxy_, DidEvaluateTopLevelScriptMock(_, _)).Times(0);
  EXPECT_CALL(*reporting_proxy_, WillDestroyWorkerGlobalScope()).Times(1);
  EXPECT_CALL(*reporting_proxy_, DidTerminateWorkerThread()).Times(1);

  base::WaitableEvent will_initialize_entered;
  base::WaitableEvent allow_initialize_to_continue;
  reporting_proxy_->SetWillInitializeWorkerContextCallback(CrossThreadBindOnce(
      [](base::WaitableEvent* entered, base::WaitableEvent* allow_continue) {
        entered->Signal();
        allow_continue->Wait();
      },
      CrossThreadUnretained(&will_initialize_entered),
      CrossThreadUnretained(&allow_initialize_to_continue)));

  // StartWithSourceCodeNotToFinish() posts InitializeOnWorkerThread(), waits
  // for `worker_task_runners_initialized_` (set just before
  // WillInitializeWorkerContext()), and posts the tight-loop script task to
  // TaskType::kDOMManipulation while the worker is still blocked in
  // WillInitializeWorkerContext() with `thread_state_ == kNotStarted`.
  StartWithSourceCodeNotToFinish();
  will_initialize_entered.Wait();

  // Freeze() arrives after the script task is queued but before `kRunning`.
  worker_thread_->Freeze(/*is_in_back_forward_cache=*/true);
  allow_initialize_to_continue.Signal();

  // InitializeOnWorkerThread() must reconcile the pending freeze before the
  // queued tight-loop script task can execute.
  WorkerPauseState state = ProbePauseState(worker_thread_.get());
  EXPECT_EQ(FrameLifecycleState::kFrozen, state.lifecycle_state);
  EXPECT_TRUE(state.is_in_back_forward_cache);
  EXPECT_EQ(LoaderFreezeMode::kBufferIncoming, state.loader_freeze_mode);
  EXPECT_TRUE(state.is_in_nested_loop);

  worker_thread_->Terminate();
  worker_thread_->WaitForShutdownForTesting();
  EXPECT_EQ(ExitCode::kGracefullyTerminated, GetExitCode());
}

TEST_F(WorkerThreadTest,
       FreezeOnWorkerThreadAfterTerminateRequestedRunsShutdown) {
  ExpectReportingCalls();
  Start();
  reporting_proxy_->WaitUntilDidEvaluateTopLevelScript();

  base::WaitableEvent worker_blocked;
  base::WaitableEvent terminate_called;
  base::WaitableEvent freeze_returned;
  bool is_context_destroyed_after_freeze = false;

  PostCrossThreadTask(
      *worker_thread_->GetTaskRunner(TaskType::kInternalTest), FROM_HERE,
      CrossThreadBindOnce(
          [](WorkerThread* worker, base::WaitableEvent* blocked,
             base::WaitableEvent* terminated, bool* out_context_destroyed,
             base::WaitableEvent* done) {
            blocked->Signal();
            terminated->Wait();
            // Even though Terminate() has already marked termination requested
            // on the main thread, Freeze() must still enter the nested loop so
            // PrepareForShutdownOnWorkerThread() runs before Freeze() returns.
            worker->Freeze(/*is_in_back_forward_cache=*/false);
            *out_context_destroyed =
                worker->GlobalScope()->ExecutionContext::IsContextDestroyed();
            done->Signal();
          },
          CrossThreadUnretained(worker_thread_.get()),
          CrossThreadUnretained(&worker_blocked),
          CrossThreadUnretained(&terminate_called),
          CrossThreadUnretained(&is_context_destroyed_after_freeze),
          CrossThreadUnretained(&freeze_returned)));

  worker_blocked.Wait();
  worker_thread_->Terminate();
  terminate_called.Signal();
  freeze_returned.Wait();

  EXPECT_TRUE(is_context_destroyed_after_freeze);
  worker_thread_->WaitForShutdownForTesting();
  EXPECT_EQ(ExitCode::kGracefullyTerminated, GetExitCode());
}

}  // namespace blink
