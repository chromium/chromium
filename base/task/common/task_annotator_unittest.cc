// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/task/common/task_annotator.h"

#include <stdint.h>

#include <algorithm>
#include <array>
#include <vector>

#include "base/allocator/partition_alloc_features.h"
#include "base/containers/flat_map.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/safety_checks.h"
#include "base/pending_task.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/synchronization/lock.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/test/tracing/test_trace_processor.h"
#include "base/test/tracing/trace_test_utils.h"
#include "base/threading/platform_thread.h"
#include "base/threading/simple_thread.h"
#include "base/threading/thread.h"
#include "base/trace_event/trace_event.h"
#include "build/build_config.h"
#include "partition_alloc/buildflags.h"
#include "partition_alloc/extended_api.h"
#include "partition_alloc/partition_alloc_for_testing.h"
#include "partition_alloc/partition_alloc_public_constants.h"
#include "partition_alloc/partition_root.h"
#include "partition_alloc/scheduler_loop_quarantine.h"
#include "partition_alloc/scheduler_loop_quarantine_support.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/status/status.h"

#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
#include "partition_alloc/shim/allocator_shim_default_dispatch_to_partition_alloc.h"
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)

namespace base {
namespace {

void TestTask(int* result) {
  *result = 123;
}

}  // namespace

TEST(TaskAnnotatorTest, QueueAndRunTask) {
  int result = 0;
  PendingTask pending_task(FROM_HERE, BindOnce(&TestTask, &result));

  TaskAnnotator annotator;
  annotator.WillQueueTask("TaskAnnotatorTest::Queue", &pending_task);
  EXPECT_EQ(0, result);
  annotator.RunTask("TaskAnnotator::RunTask", pending_task);
  EXPECT_EQ(123, result);
}

// Test task annotator integration in base APIs and ensuing support for
// backtraces. Tasks posted across multiple threads in this test fixture should
// be synchronized as BeforeRunTask() and VerifyTraceAndPost() assume tasks are
// observed in lock steps, one at a time, on a given thread.
class TaskAnnotatorBacktraceIntegrationTest
    : public ::testing::Test,
      public TaskAnnotator::ObserverForTesting {
 public:
  using ExpectedTrace = std::vector<uintptr_t>;

  TaskAnnotatorBacktraceIntegrationTest() = default;

  TaskAnnotatorBacktraceIntegrationTest(
      const TaskAnnotatorBacktraceIntegrationTest&) = delete;
  TaskAnnotatorBacktraceIntegrationTest& operator=(
      const TaskAnnotatorBacktraceIntegrationTest&) = delete;

  ~TaskAnnotatorBacktraceIntegrationTest() override = default;

  // TaskAnnotator::ObserverForTesting:
  void BeforeRunTask(const PendingTask* pending_task) override {
    // This hook is invoked for every task run in the process, including tasks
    // that are unrelated to this test (e.g. ThreadPool internal tasks running
    // on its service thread). It is however always invoked on the thread that
    // is about to run |pending_task|, immediately before it runs, so keying
    // the observed state by thread guarantees that VerifyTraceAndPost() below
    // reads the state of the very task it runs in, no matter what other
    // threads are up to.
    AutoLock auto_lock(last_task_state_lock_);
    TaskState& state = last_task_state_[PlatformThread::CurrentId()];
    state.posted_from = pending_task->posted_from;
    state.task_backtrace = pending_task->task_backtrace;
    state.ipc_hash = pending_task->ipc_hash;
  }

  void SetUp() override { TaskAnnotator::RegisterObserverForTesting(this); }

  void TearDown() override { TaskAnnotator::ClearObserverForTesting(); }

  void VerifyTraceAndPost(const scoped_refptr<SequencedTaskRunner>& task_runner,
                          const Location& posted_from,
                          const Location& next_from_here,
                          const ExpectedTrace& expected_trace,
                          uint32_t expected_ipc_hash,
                          OnceClosure task) {
    SCOPED_TRACE(StringPrintf("Callback Depth: %zu", expected_trace.size()));

    const TaskState state = GetLastTaskStateForCurrentThread();

    EXPECT_EQ(posted_from, state.posted_from);
    for (size_t i = 0; i < state.task_backtrace.size(); i++) {
      SCOPED_TRACE(StringPrintf("Trace frame: %zu", i));
      if (i < expected_trace.size()) {
        EXPECT_EQ(expected_trace[i], state.task_backtrace[i]);
      } else {
        EXPECT_EQ(0, state.task_backtrace[i]);
      }
    }
    EXPECT_EQ(expected_ipc_hash, state.ipc_hash);

    task_runner->PostTask(next_from_here, std::move(task));
  }

  void VerifyTraceAndPostWithIpcContext(
      const scoped_refptr<SequencedTaskRunner>& task_runner,
      const Location& posted_from,
      const Location& next_from_here,
      const ExpectedTrace& expected_trace,
      uint32_t expected_ipc_hash,
      OnceClosure task,
      uint32_t new_ipc_hash) {
    TaskAnnotator::ScopedSetIpcHash scoped_ipc_hash(new_ipc_hash);
    VerifyTraceAndPost(task_runner, posted_from, next_from_here, expected_trace,
                       expected_ipc_hash, std::move(task));
  }

  // Same as VerifyTraceAndPost() with the exception that it also posts a task
  // that will prevent |task| from running until |wait_before_next_task| is
  // signaled.
  void VerifyTraceAndPostWithBlocker(
      const scoped_refptr<SequencedTaskRunner>& task_runner,
      const Location& posted_from,
      const Location& next_from_here,
      const ExpectedTrace& expected_trace,
      uint32_t expected_ipc_hash,
      OnceClosure task,
      WaitableEvent* wait_before_next_task) {
    DCHECK(wait_before_next_task);

    // The BeforeRunTask() hook for the posted WaitableEvent::Wait() runs on
    // |task_runner|'s thread, i.e. not on the thread running the upcoming
    // VerifyTraceAndPost(), and hence cannot interfere with it.
    task_runner->PostTask(FROM_HERE,
                          wait_before_next_task->GetWaitCallbackForTesting());
    VerifyTraceAndPost(task_runner, posted_from, next_from_here, expected_trace,
                       expected_ipc_hash, std::move(task));
  }

 protected:
  static void RunTwo(OnceClosure c1, OnceClosure c2) {
    std::move(c1).Run();
    std::move(c2).Run();
  }

 private:
  // State captured in BeforeRunTask() for the task about to run on a given
  // thread.
  struct TaskState {
    Location posted_from;
    std::array<uintptr_t, PendingTask::kTaskBacktraceLength> task_backtrace =
        {};
    uint32_t ipc_hash = 0;
  };

  TaskState GetLastTaskStateForCurrentThread() {
    AutoLock auto_lock(last_task_state_lock_);
    return last_task_state_[PlatformThread::CurrentId()];
  }

  // BeforeRunTask() is invoked from every thread running tasks in this process
  // while this observer is registered. This Lock protects |last_task_state_|
  // from concurrent access by these threads.
  Lock last_task_state_lock_;

  // Last state observed in BeforeRunTask(), per thread.
  flat_map<PlatformThreadId, TaskState> last_task_state_
      GUARDED_BY(last_task_state_lock_);
};

// Ensure the task backtrace populates correctly.
TEST_F(TaskAnnotatorBacktraceIntegrationTest, SingleThreadedSimple) {
  test::TaskEnvironment task_environment;
  const uint32_t dummy_ipc_hash = 0xDEADBEEF;
  const Location location0 = FROM_HERE;
  const Location location1 = FROM_HERE;
  const Location location2 = FROM_HERE;
  const Location location3 = FROM_HERE;
  const Location location4 = FROM_HERE;
  const Location location5 = FROM_HERE;

  RunLoop run_loop;

  // Task 0 executes with no IPC context. Task 1 executes under an explicitly
  // set IPC context. Tasks 2-5 don't necessarily inherit that context, as
  // IPCs may spawn subtasks that aren't necessarily IPCs themselves.

  // Task 5 has tasks 4/3/2/1 as parents (task 0 isn't visible as only the
  // last 4 parents are kept).
  OnceClosure task5 = BindOnce(
      &TaskAnnotatorBacktraceIntegrationTest::VerifyTraceAndPost,
      Unretained(this), SingleThreadTaskRunner::GetCurrentDefault(), location5,
      FROM_HERE,
      ExpectedTrace({location4.program_counter(), location3.program_counter(),
                     location2.program_counter(), location1.program_counter()}),
      0, run_loop.QuitClosure());

  // Task i=4/3/2/1/0 have tasks [0,i) as parents.
  OnceClosure task4 = BindOnce(
      &TaskAnnotatorBacktraceIntegrationTest::VerifyTraceAndPost,
      Unretained(this), SingleThreadTaskRunner::GetCurrentDefault(), location4,
      location5,
      ExpectedTrace({location3.program_counter(), location2.program_counter(),
                     location1.program_counter(), location0.program_counter()}),
      0, std::move(task5));
  OnceClosure task3 = BindOnce(
      &TaskAnnotatorBacktraceIntegrationTest::VerifyTraceAndPost,
      Unretained(this), SingleThreadTaskRunner::GetCurrentDefault(), location3,
      location4,
      ExpectedTrace({location2.program_counter(), location1.program_counter(),
                     location0.program_counter()}),
      0, std::move(task4));
  OnceClosure task2 = BindOnce(
      &TaskAnnotatorBacktraceIntegrationTest::VerifyTraceAndPost,
      Unretained(this), SingleThreadTaskRunner::GetCurrentDefault(), location2,
      location3,
      ExpectedTrace({location1.program_counter(), location0.program_counter()}),
      dummy_ipc_hash, std::move(task3));
  OnceClosure task1 = BindOnce(
      &TaskAnnotatorBacktraceIntegrationTest::VerifyTraceAndPostWithIpcContext,
      Unretained(this), SingleThreadTaskRunner::GetCurrentDefault(), location1,
      location2, ExpectedTrace({location0.program_counter()}), 0,
      std::move(task2), dummy_ipc_hash);
  OnceClosure task0 =
      BindOnce(&TaskAnnotatorBacktraceIntegrationTest::VerifyTraceAndPost,
               Unretained(this), SingleThreadTaskRunner::GetCurrentDefault(),
               location0, location1, ExpectedTrace({}), 0, std::move(task1));

  SingleThreadTaskRunner::GetCurrentDefault()->PostTask(location0,
                                                        std::move(task0));

  run_loop.Run();
}

// Ensure it works when posting tasks across multiple threads managed by //base.
TEST_F(TaskAnnotatorBacktraceIntegrationTest, MultipleThreads) {
  test::TaskEnvironment task_environment;

  // Use diverse task runners (a task environment main thread, a ThreadPool
  // based SequencedTaskRunner, and a ThreadPool based
  // SingleThreadTaskRunner) to verify that TaskAnnotator can capture backtraces
  // for PostTasks back-and-forth between these.
  auto main_thread_a = SingleThreadTaskRunner::GetCurrentDefault();
  auto task_runner_b = ThreadPool::CreateSingleThreadTaskRunner({});
  auto task_runner_c = ThreadPool::CreateSequencedTaskRunner(
      {base::MayBlock(), base::WithBaseSyncPrimitives()});

  const Location& location_a0 = FROM_HERE;
  const Location& location_a1 = FROM_HERE;
  const Location& location_a2 = FROM_HERE;
  const Location& location_a3 = FROM_HERE;

  const Location& location_b0 = FROM_HERE;
  const Location& location_b1 = FROM_HERE;

  const Location& location_c0 = FROM_HERE;

  RunLoop run_loop;

  // All tasks below happen in lock step by nature of being posted by the
  // previous one (plus the synchronous nature of RunTwo()) with the exception
  // of the follow-up local task to |task_b0_local|. This WaitableEvent ensures
  // it completes before |task_c0| runs to avoid racy invocations of
  // BeforeRunTask()+VerifyTraceAndPost().
  WaitableEvent lock_step(WaitableEvent::ResetPolicy::AUTOMATIC,
                          WaitableEvent::InitialState::NOT_SIGNALED);

  // Here is the execution order generated below:
  //  A: TA0 -> TA1 \                                    TA2
  //  B:            TB0L \ + TB0F \  Signal \           /
  //                      ---------\--/      \         /
  //                                \         \       /
  //  C:                            Wait........ TC0 /

  // IPC contexts:
  // TA0 and TA1 execute with no IPC context.
  // TB0L is the first task to execute with an explicit IPC context.
  // TB0F inherits no context.
  // TC0 is posted with a new IPC context from TB0L.
  // TA2 inherits that IPC context.
  const uint32_t dummy_ipc_hash0 = 0xDEADBEEF;
  const uint32_t dummy_ipc_hash1 = 0xBAADF00D;

  // On task runner c, post a task back to main thread that verifies its trace
  // and terminates after one more self-post.
  OnceClosure task_a2 = BindOnce(
      &TaskAnnotatorBacktraceIntegrationTest::VerifyTraceAndPost,
      Unretained(this), main_thread_a, location_a2, location_a3,
      ExpectedTrace(
          {location_c0.program_counter(), location_b0.program_counter(),
           location_a1.program_counter(), location_a0.program_counter()}),
      dummy_ipc_hash1, run_loop.QuitClosure());
  OnceClosure task_c0 = BindOnce(
      &TaskAnnotatorBacktraceIntegrationTest::VerifyTraceAndPostWithIpcContext,
      Unretained(this), main_thread_a, location_c0, location_a2,
      ExpectedTrace({location_b0.program_counter(),
                     location_a1.program_counter(),
                     location_a0.program_counter()}),
      0, std::move(task_a2), dummy_ipc_hash1);

  // On task runner b run two tasks that conceptually come from the same
  // location (managed via RunTwo().) One will post back to task runner b and
  // another will post to task runner c to test spawning multiple tasks on
  // different message loops. The task posted to task runner c will not get
  // location b1 whereas the one posted back to task runner b will.
  OnceClosure task_b0_fork = BindOnce(
      &TaskAnnotatorBacktraceIntegrationTest::VerifyTraceAndPostWithBlocker,
      Unretained(this), task_runner_c, location_b0, location_c0,
      ExpectedTrace(
          {location_a1.program_counter(), location_a0.program_counter()}),
      0, std::move(task_c0), &lock_step);
  OnceClosure task_b0_local = BindOnce(
      &TaskAnnotatorBacktraceIntegrationTest::VerifyTraceAndPostWithIpcContext,
      Unretained(this), task_runner_b, location_b0, location_b1,
      ExpectedTrace(
          {location_a1.program_counter(), location_a0.program_counter()}),
      0, BindOnce(&WaitableEvent::Signal, Unretained(&lock_step)),
      dummy_ipc_hash0);

  OnceClosure task_a1 =
      BindOnce(&TaskAnnotatorBacktraceIntegrationTest::VerifyTraceAndPost,
               Unretained(this), task_runner_b, location_a1, location_b0,
               ExpectedTrace({location_a0.program_counter()}), 0,
               BindOnce(&TaskAnnotatorBacktraceIntegrationTest::RunTwo,
                        std::move(task_b0_local), std::move(task_b0_fork)));
  OnceClosure task_a0 =
      BindOnce(&TaskAnnotatorBacktraceIntegrationTest::VerifyTraceAndPost,
               Unretained(this), main_thread_a, location_a0, location_a1,
               ExpectedTrace({}), 0, std::move(task_a1));

  main_thread_a->PostTask(location_a0, std::move(task_a0));

  run_loop.Run();
}

// Ensure nesting doesn't break the chain.
TEST_F(TaskAnnotatorBacktraceIntegrationTest, SingleThreadedNested) {
  test::TaskEnvironment task_environment;
  uint32_t dummy_ipc_hash = 0xDEADBEEF;
  uint32_t dummy_ipc_hash1 = 0xBAADF00D;
  uint32_t dummy_ipc_hash2 = 0x900DD099;
  const Location location0 = FROM_HERE;
  const Location location1 = FROM_HERE;
  const Location location2 = FROM_HERE;
  const Location location3 = FROM_HERE;
  const Location location4 = FROM_HERE;
  const Location location5 = FROM_HERE;

  RunLoop run_loop;

  // Task execution below looks like this, w.r.t. to RunLoop depths:
  // 1 : T0 \ + NRL1 \                                 ---------> T4 -> T5
  // 2 :     ---------> T1 \ -> NRL2 \ ----> T2 -> T3 / + Quit /
  // 3 :                    ---------> DN /

  // NRL1 tests that tasks that occur at a different nesting depth than their
  // parent have a sane backtrace nonetheless (both ways).

  // NRL2 tests that posting T2 right after exiting the RunLoop (from the same
  // task) results in NRL2 being its parent (and not the DoNothing() task that
  // just ran -- which would have been the case if the "current task" wasn't
  // restored properly when returning from a task within a task).

  // In other words, this is regression test for a bug in the previous
  // implementation. In the current implementation, replacing
  //   tls_for_current_pending_task->Set(previous_pending_task);
  // by
  //   tls_for_current_pending_task->Set(nullptr);
  // at the end of TaskAnnotator::RunTask() makes this test fail.

  // This test also validates the IPC contexts are propagated appropriately, and
  // then a context in an outer loop does not color tasks posted from a nested
  // loop.

  RunLoop nested_run_loop1(RunLoop::Type::kNestableTasksAllowed);

  // Expectations are the same as in SingleThreadedSimple test despite the
  // nested loop starting between tasks 0 and 1 and stopping between tasks 3 and
  // 4.
  OnceClosure task5 = BindOnce(
      &TaskAnnotatorBacktraceIntegrationTest::VerifyTraceAndPost,
      Unretained(this), SingleThreadTaskRunner::GetCurrentDefault(), location5,
      FROM_HERE,
      ExpectedTrace({location4.program_counter(), location3.program_counter(),
                     location2.program_counter(), location1.program_counter()}),
      0, run_loop.QuitClosure());
  OnceClosure task4 = BindOnce(
      &TaskAnnotatorBacktraceIntegrationTest::VerifyTraceAndPost,
      Unretained(this), SingleThreadTaskRunner::GetCurrentDefault(), location4,
      location5,
      ExpectedTrace({location3.program_counter(), location2.program_counter(),
                     location1.program_counter(), location0.program_counter()}),
      0, std::move(task5));
  OnceClosure task3 = BindOnce(
      &TaskAnnotatorBacktraceIntegrationTest::VerifyTraceAndPost,
      Unretained(this), SingleThreadTaskRunner::GetCurrentDefault(), location3,
      location4,
      ExpectedTrace({location2.program_counter(), location1.program_counter(),
                     location0.program_counter()}),
      0, std::move(task4));

  OnceClosure run_task_3_then_quit_nested_loop1 =
      BindOnce(&TaskAnnotatorBacktraceIntegrationTest::RunTwo, std::move(task3),
               nested_run_loop1.QuitClosure());

  OnceClosure task2 = BindOnce(
      &TaskAnnotatorBacktraceIntegrationTest::VerifyTraceAndPost,
      Unretained(this), SingleThreadTaskRunner::GetCurrentDefault(), location2,
      location3,
      ExpectedTrace({location1.program_counter(), location0.program_counter()}),
      0, std::move(run_task_3_then_quit_nested_loop1));

  // Task 1 is custom. It enters another nested RunLoop, has it do work and exit
  // before posting the next task. This confirms that |task1| is restored as the
  // current task before posting |task2| after returning from the nested loop.
  RunLoop nested_run_loop2(RunLoop::Type::kNestableTasksAllowed);
  OnceClosure task1 = BindOnce(
      BindLambdaForTesting([dummy_ipc_hash1](RunLoop* nested_run_loop,
                                             const Location& location2,
                                             OnceClosure task2) {
        {
          // Run the nested message loop with an explicitly set IPC context.
          // This context should not leak out of the inner loop and color the
          // tasks in the outer loop.
          TaskAnnotator::ScopedSetIpcHash scoped_ipc_hash(dummy_ipc_hash1);
          SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
                                                                DoNothing());
          nested_run_loop->RunUntilIdle();
        }
        SingleThreadTaskRunner::GetCurrentDefault()->PostTask(location2,
                                                              std::move(task2));
      }),
      Unretained(&nested_run_loop2), location2, std::move(task2));

  OnceClosure task0 = BindOnce(
      &TaskAnnotatorBacktraceIntegrationTest::VerifyTraceAndPostWithIpcContext,
      Unretained(this), SingleThreadTaskRunner::GetCurrentDefault(), location0,
      location1, ExpectedTrace({}), 0, std::move(task1), dummy_ipc_hash);

  SingleThreadTaskRunner::GetCurrentDefault()->PostTask(location0,
                                                        std::move(task0));

  {
    TaskAnnotator::ScopedSetIpcHash scoped_ipc_hash(dummy_ipc_hash2);
    SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        BindOnce(&RunLoop::Run, Unretained(&nested_run_loop1), FROM_HERE));
  }

  run_loop.Run();
}

TEST(SchedulerLoopQuarantineTaskControlledPurgeTest, PurgeAfterTaskCompletion) {
#if PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR)
  GTEST_SKIP() << "This test does not work with memory tools.";
#elif !PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) || \
    !PA_CONFIG(THREAD_CACHE_SUPPORTED)
  GTEST_SKIP() << "This test requires PA-E and ThreadCache.";
#else

  EnableSchedulerLoopQuarantineTaskControlledPurge();

  // Prepare PA root for testing.
  partition_alloc::PartitionOptions opts;
  opts.scheduler_loop_quarantine_thread_local_config.enable_quarantine = true;
  opts.scheduler_loop_quarantine_thread_local_config
      .enable_task_controlled_purge = true;
  opts.scheduler_loop_quarantine_thread_local_config.branch_capacity_in_bytes =
      4096;
  partition_alloc::PartitionAllocatorForTesting allocator(opts);
  partition_alloc::PartitionRoot& root = *allocator.root();

  // Disables ThreadCache for the default allocator and enables it for the
  // testing allocator.
  partition_alloc::internal::ThreadCacheProcessScopeForTesting tcache_scope(
      &root);

  partition_alloc::internal::
      ScopedSchedulerLoopQuarantineBranchAccessorForTesting branch_accessor(
          &root);

  void* ptr = root.Alloc(16);

  TaskAnnotator annotator;
  PendingTask pending_task(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        EXPECT_FALSE(branch_accessor.IsQuarantined(ptr));
        root.Free<
            partition_alloc::internal::FreeFlags::kSchedulerLoopQuarantine>(
            ptr);
        EXPECT_TRUE(branch_accessor.IsQuarantined(ptr));
      }));
  annotator.RunTask("TestTask", pending_task);

  // `ptr` must not be in the quarantine as RunTask finished.
  EXPECT_FALSE(branch_accessor.IsQuarantined(ptr));
#endif
}

TEST(SchedulerLoopQuarantineTaskControlledPurgeTest, PauseInBetweenTasks) {
#if PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR)
  GTEST_SKIP() << "This test does not work with memory tools.";
#elif !PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) || \
    !PA_CONFIG(THREAD_CACHE_SUPPORTED)
  GTEST_SKIP() << "This test requires PA-E and ThreadCache.";
#else
  EnableSchedulerLoopQuarantineTaskControlledPurge();

  partition_alloc::PartitionOptions opts;
  opts.scheduler_loop_quarantine_thread_local_config.enable_quarantine = true;
  opts.scheduler_loop_quarantine_thread_local_config.pause_in_between_tasks =
      true;
  opts.scheduler_loop_quarantine_thread_local_config.branch_capacity_in_bytes =
      4096;
  partition_alloc::PartitionAllocatorForTesting allocator(opts);
  partition_alloc::PartitionRoot& root = *allocator.root();

  partition_alloc::internal::ThreadCacheProcessScopeForTesting tcache_scope(
      &root);

  partition_alloc::internal::
      ScopedSchedulerLoopQuarantineBranchAccessorForTesting branch_accessor(
          &root);

  // Initially the branch should be paused (PausedCount should be 1).
  EXPECT_EQ(1, branch_accessor.PausedCount());

  void* ptr = root.Alloc(16);

  // Freeing outside of TaskRunner/TaskAnnotator should NOT quarantine.
  root.Free<partition_alloc::internal::FreeFlags::kSchedulerLoopQuarantine>(
      ptr);
  EXPECT_FALSE(branch_accessor.IsQuarantined(ptr));

  // Alloc again.
  ptr = root.Alloc(16);

  TaskAnnotator annotator;
  PendingTask pending_task(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        // Inside Task, it should be active (PausedCount should be 0).
        EXPECT_EQ(0, branch_accessor.PausedCount());
        EXPECT_FALSE(branch_accessor.IsQuarantined(ptr));
        root.Free<
            partition_alloc::internal::FreeFlags::kSchedulerLoopQuarantine>(
            ptr);
        EXPECT_TRUE(branch_accessor.IsQuarantined(ptr));
      }));
  annotator.RunTask("TestTask", pending_task);

  // After Task, it should be paused again (PausedCount should be 1).
  EXPECT_EQ(1, branch_accessor.PausedCount());

  // The quarantined pointer should have been purged at the end of RunTask.
  EXPECT_FALSE(branch_accessor.IsQuarantined(ptr));
#endif
}

TEST(SchedulerLoopQuarantineTaskControlledPurgeTest,
     ConfigureInsideTask_TrueToTrue) {
#if PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR)
  GTEST_SKIP() << "This test does not work with memory tools.";
#elif !PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) || \
    !PA_CONFIG(THREAD_CACHE_SUPPORTED)
  GTEST_SKIP() << "This test requires PA-E and ThreadCache.";
#else
  EnableSchedulerLoopQuarantineTaskControlledPurge();

  partition_alloc::PartitionOptions opts;
  opts.scheduler_loop_quarantine_thread_local_config.enable_quarantine = true;
  opts.scheduler_loop_quarantine_thread_local_config.pause_in_between_tasks =
      true;
  opts.scheduler_loop_quarantine_thread_local_config.branch_capacity_in_bytes =
      4096;
  partition_alloc::PartitionAllocatorForTesting allocator(opts);
  partition_alloc::PartitionRoot& root = *allocator.root();

  partition_alloc::internal::ThreadCacheProcessScopeForTesting tcache_scope(
      &root);

  partition_alloc::internal::
      ScopedSchedulerLoopQuarantineBranchAccessorForTesting branch_accessor(
          &root);

  EXPECT_EQ(1, branch_accessor.PausedCount());

  TaskAnnotator annotator;
  PendingTask pending_task(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        EXPECT_EQ(0, branch_accessor.PausedCount());

        // Reconfigure inside task, keeping pause_in_between_tasks = true.
        partition_alloc::internal::SchedulerLoopQuarantineConfig new_config;
        new_config.enable_quarantine = true;
        new_config.pause_in_between_tasks = true;
        new_config.branch_capacity_in_bytes = 8192;
        root.ReconfigureSchedulerLoopQuarantineForCurrentThread(new_config);

        // Should still be active.
        EXPECT_EQ(0, branch_accessor.PausedCount());
      }));
  annotator.RunTask("TestTask", pending_task);

  // After task, it should be paused.
  EXPECT_EQ(1, branch_accessor.PausedCount());
#endif
}

TEST(SchedulerLoopQuarantineTaskControlledPurgeTest,
     ConfigureInsideTask_TrueToFalse) {
#if PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR)
  GTEST_SKIP() << "This test does not work with memory tools.";
#elif !PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) || \
    !PA_CONFIG(THREAD_CACHE_SUPPORTED)
  GTEST_SKIP() << "This test requires PA-E and ThreadCache.";
#else
  EnableSchedulerLoopQuarantineTaskControlledPurge();

  partition_alloc::PartitionOptions opts;
  opts.scheduler_loop_quarantine_thread_local_config.enable_quarantine = true;
  opts.scheduler_loop_quarantine_thread_local_config.pause_in_between_tasks =
      true;
  opts.scheduler_loop_quarantine_thread_local_config.branch_capacity_in_bytes =
      4096;
  partition_alloc::PartitionAllocatorForTesting allocator(opts);
  partition_alloc::PartitionRoot& root = *allocator.root();

  partition_alloc::internal::ThreadCacheProcessScopeForTesting tcache_scope(
      &root);

  partition_alloc::internal::
      ScopedSchedulerLoopQuarantineBranchAccessorForTesting branch_accessor(
          &root);

  EXPECT_EQ(1, branch_accessor.PausedCount());

  TaskAnnotator annotator;
  PendingTask pending_task(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        EXPECT_EQ(0, branch_accessor.PausedCount());

        // Reconfigure inside task, changing pause_in_between_tasks to false.
        partition_alloc::internal::SchedulerLoopQuarantineConfig new_config;
        new_config.enable_quarantine = true;
        new_config.pause_in_between_tasks = false;
        new_config.branch_capacity_in_bytes = 8192;
        root.ReconfigureSchedulerLoopQuarantineForCurrentThread(new_config);

        // Should still be active (0).
        EXPECT_EQ(0, branch_accessor.PausedCount());
      }));
  annotator.RunTask("TestTask", pending_task);

  // After task, it should remain active (0) because pause_in_between_tasks is
  // now false.
  EXPECT_EQ(0, branch_accessor.PausedCount());
#endif
}

TEST(SchedulerLoopQuarantineTaskControlledPurgeTest,
     ConfigureInsideTask_FalseToTrue) {
#if PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR)
  GTEST_SKIP() << "This test does not work with memory tools.";
#elif !PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) || \
    !PA_CONFIG(THREAD_CACHE_SUPPORTED)
  GTEST_SKIP() << "This test requires PA-E and ThreadCache.";
#else
  EnableSchedulerLoopQuarantineTaskControlledPurge();

  partition_alloc::PartitionOptions opts;
  opts.scheduler_loop_quarantine_thread_local_config.enable_quarantine = true;
  opts.scheduler_loop_quarantine_thread_local_config.pause_in_between_tasks =
      false;
  opts.scheduler_loop_quarantine_thread_local_config.branch_capacity_in_bytes =
      4096;
  partition_alloc::PartitionAllocatorForTesting allocator(opts);
  partition_alloc::PartitionRoot& root = *allocator.root();

  partition_alloc::internal::ThreadCacheProcessScopeForTesting tcache_scope(
      &root);

  partition_alloc::internal::
      ScopedSchedulerLoopQuarantineBranchAccessorForTesting branch_accessor(
          &root);

  EXPECT_EQ(0, branch_accessor.PausedCount());

  TaskAnnotator annotator;
  PendingTask pending_task(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        EXPECT_EQ(0, branch_accessor.PausedCount());

        // Reconfigure inside task, changing pause_in_between_tasks to true.
        partition_alloc::internal::SchedulerLoopQuarantineConfig new_config;
        new_config.enable_quarantine = true;
        new_config.pause_in_between_tasks = true;
        new_config.branch_capacity_in_bytes = 8192;
        root.ReconfigureSchedulerLoopQuarantineForCurrentThread(new_config);

        // Should still be active (0) during the task.
        EXPECT_EQ(0, branch_accessor.PausedCount());
      }));
  annotator.RunTask("TestTask", pending_task);

  // After task, it should be paused (1) because pause_in_between_tasks is now
  // true.
  EXPECT_EQ(1, branch_accessor.PausedCount());
#endif
}

TEST(SchedulerLoopQuarantineTaskControlledPurgeTest,
     ExcludeNonIpcTasks_PIBT_False) {
#if defined(MEMORY_TOOL_REPLACES_ALLOCATOR)
  GTEST_SKIP() << "This test does not work with memory tools.";
#elif !PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) || \
    !PA_CONFIG(THREAD_CACHE_SUPPORTED)
  GTEST_SKIP() << "This test requires PA-E and ThreadCache.";
#else
  EnableSchedulerLoopQuarantineTaskControlledPurge();

  partition_alloc::PartitionOptions opts;
  opts.scheduler_loop_quarantine_thread_local_config.enable_quarantine = true;
  opts.scheduler_loop_quarantine_thread_local_config.pause_in_between_tasks =
      false;
  opts.scheduler_loop_quarantine_thread_local_config.exclude_non_ipc_tasks =
      true;
  opts.scheduler_loop_quarantine_thread_local_config.branch_capacity_in_bytes =
      4096;
  partition_alloc::PartitionAllocatorForTesting allocator(opts);
  partition_alloc::PartitionRoot& root = *allocator.root();

  partition_alloc::internal::ThreadCacheProcessScopeForTesting tcache_scope(
      &root);

  partition_alloc::internal::
      ScopedSchedulerLoopQuarantineBranchAccessorForTesting branch_accessor(
          &root);

  // Initially active (0) because PIBT is false.
  EXPECT_EQ(0, branch_accessor.PausedCount());

  TaskAnnotator annotator;

  // Test with Non-IPC task (should be paused during execution)
  {
    PendingTask non_ipc_task(FROM_HERE, base::BindLambdaForTesting([&]() {
                               EXPECT_EQ(1, branch_accessor.PausedCount());
                             }));
    annotator.RunTask("TestNonIpcTask", non_ipc_task);
    EXPECT_EQ(0, branch_accessor.PausedCount());
  }

  // Test with IPC task (should be active during execution)
  {
    PendingTask ipc_task(FROM_HERE, base::BindLambdaForTesting([&]() {
                           EXPECT_EQ(0, branch_accessor.PausedCount());
                         }));
    ipc_task.ipc_interface_name = "TestInterface";
    ipc_task.ipc_hash = 12345;
    annotator.RunTask("TestIpcTask", ipc_task);
    EXPECT_EQ(0, branch_accessor.PausedCount());
  }
#endif
}

TEST(SchedulerLoopQuarantineTaskControlledPurgeTest,
     ExcludeNonIpcTasks_PIBT_True) {
#if defined(MEMORY_TOOL_REPLACES_ALLOCATOR)
  GTEST_SKIP() << "This test does not work with memory tools.";
#elif !PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) || \
    !PA_CONFIG(THREAD_CACHE_SUPPORTED)
  GTEST_SKIP() << "This test requires PA-E and ThreadCache.";
#else
  EnableSchedulerLoopQuarantineTaskControlledPurge();

  partition_alloc::PartitionOptions opts;
  opts.scheduler_loop_quarantine_thread_local_config.enable_quarantine = true;
  opts.scheduler_loop_quarantine_thread_local_config.pause_in_between_tasks =
      true;
  opts.scheduler_loop_quarantine_thread_local_config.exclude_non_ipc_tasks =
      true;
  opts.scheduler_loop_quarantine_thread_local_config.branch_capacity_in_bytes =
      4096;
  partition_alloc::PartitionAllocatorForTesting allocator(opts);
  partition_alloc::PartitionRoot& root = *allocator.root();

  partition_alloc::internal::ThreadCacheProcessScopeForTesting tcache_scope(
      &root);

  partition_alloc::internal::
      ScopedSchedulerLoopQuarantineBranchAccessorForTesting branch_accessor(
          &root);

  // Initially paused (1) because PIBT is true.
  EXPECT_EQ(1, branch_accessor.PausedCount());

  TaskAnnotator annotator;

  // Test with Non-IPC task (should remain paused during execution)
  {
    PendingTask non_ipc_task(FROM_HERE, base::BindLambdaForTesting([&]() {
                               EXPECT_EQ(1, branch_accessor.PausedCount());
                             }));
    annotator.RunTask("TestNonIpcTask", non_ipc_task);
    EXPECT_EQ(1, branch_accessor.PausedCount());
  }

  // Test with IPC task (should be active during execution)
  {
    PendingTask ipc_task(FROM_HERE, base::BindLambdaForTesting([&]() {
                           EXPECT_EQ(0, branch_accessor.PausedCount());
                         }));
    ipc_task.ipc_interface_name = "TestInterface";
    ipc_task.ipc_hash = 12345;
    annotator.RunTask("TestIpcTask", ipc_task);
    EXPECT_EQ(1, branch_accessor.PausedCount());
  }
#endif
}

TEST(SchedulerLoopQuarantineTaskControlledPurgeTest,
     ConfigureInsideTask_ENIT_FalseToTrue_NonIpc) {
#if defined(MEMORY_TOOL_REPLACES_ALLOCATOR)
  GTEST_SKIP() << "This test does not work with memory tools.";
#elif !PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) || \
    !PA_CONFIG(THREAD_CACHE_SUPPORTED)
  GTEST_SKIP() << "This test requires PA-E and ThreadCache.";
#else
  EnableSchedulerLoopQuarantineTaskControlledPurge();

  partition_alloc::PartitionOptions opts;
  opts.scheduler_loop_quarantine_thread_local_config.enable_quarantine = true;
  opts.scheduler_loop_quarantine_thread_local_config.pause_in_between_tasks =
      false;
  opts.scheduler_loop_quarantine_thread_local_config.exclude_non_ipc_tasks =
      false;
  opts.scheduler_loop_quarantine_thread_local_config.branch_capacity_in_bytes =
      4096;
  partition_alloc::PartitionAllocatorForTesting allocator(opts);
  partition_alloc::PartitionRoot& root = *allocator.root();

  partition_alloc::internal::ThreadCacheProcessScopeForTesting tcache_scope(
      &root);

  partition_alloc::internal::
      ScopedSchedulerLoopQuarantineBranchAccessorForTesting branch_accessor(
          &root);

  EXPECT_EQ(0, branch_accessor.PausedCount());

  TaskAnnotator annotator;
  PendingTask pending_task(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        EXPECT_EQ(0, branch_accessor.PausedCount());

        // Reconfigure inside task, changing exclude_non_ipc_tasks to true.
        partition_alloc::internal::SchedulerLoopQuarantineConfig new_config;
        new_config.enable_quarantine = true;
        new_config.exclude_non_ipc_tasks = true;
        new_config.branch_capacity_in_bytes = 8192;
        root.ReconfigureSchedulerLoopQuarantineForCurrentThread(new_config);

        // Should become paused immediately because this is a Non-IPC task.
        EXPECT_EQ(1, branch_accessor.PausedCount());
      }));
  annotator.RunTask("TestTask", pending_task);

  // After task, it should be active again (0) because PIBT is false.
  EXPECT_EQ(0, branch_accessor.PausedCount());
#endif
}

TEST(SchedulerLoopQuarantineTaskControlledPurgeTest,
     ConfigureInsideTask_ENIT_TrueToFalse_NonIpc) {
#if defined(MEMORY_TOOL_REPLACES_ALLOCATOR)
  GTEST_SKIP() << "This test does not work with memory tools.";
#elif !PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) || \
    !PA_CONFIG(THREAD_CACHE_SUPPORTED)
  GTEST_SKIP() << "This test requires PA-E and ThreadCache.";
#else
  EnableSchedulerLoopQuarantineTaskControlledPurge();

  partition_alloc::PartitionOptions opts;
  opts.scheduler_loop_quarantine_thread_local_config.enable_quarantine = true;
  opts.scheduler_loop_quarantine_thread_local_config.pause_in_between_tasks =
      false;
  opts.scheduler_loop_quarantine_thread_local_config.exclude_non_ipc_tasks =
      true;
  opts.scheduler_loop_quarantine_thread_local_config.branch_capacity_in_bytes =
      4096;
  partition_alloc::PartitionAllocatorForTesting allocator(opts);
  partition_alloc::PartitionRoot& root = *allocator.root();

  partition_alloc::internal::ThreadCacheProcessScopeForTesting tcache_scope(
      &root);

  partition_alloc::internal::
      ScopedSchedulerLoopQuarantineBranchAccessorForTesting branch_accessor(
          &root);

  EXPECT_EQ(0, branch_accessor.PausedCount());

  TaskAnnotator annotator;
  PendingTask pending_task(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        EXPECT_EQ(1, branch_accessor.PausedCount());

        // Reconfigure inside task, changing exclude_non_ipc_tasks to false.
        partition_alloc::internal::SchedulerLoopQuarantineConfig new_config;
        new_config.enable_quarantine = true;
        new_config.exclude_non_ipc_tasks = false;
        new_config.branch_capacity_in_bytes = 8192;
        root.ReconfigureSchedulerLoopQuarantineForCurrentThread(new_config);

        // Should become active immediately.
        EXPECT_EQ(0, branch_accessor.PausedCount());
      }));
  annotator.RunTask("TestTask", pending_task);

  // After task, it should remain active.
  EXPECT_EQ(0, branch_accessor.PausedCount());
#endif
}

TEST(SchedulerLoopQuarantineTaskControlledPurgeTest, TracesPurgeAtTaskEnd) {
#if PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR)
  GTEST_SKIP() << "This test does not work with memory tools.";
#elif !PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) || \
    !PA_CONFIG(THREAD_CACHE_SUPPORTED)
  GTEST_SKIP() << "This test requires PA-E and ThreadCache.";
#else
  // Tracing runs tasks on other threads, which could pick up a test allocator
  // swapped in for the process and outlive it. Quarantine in the process
  // allocator instead, on a thread of its own so that the configuration ends
  // with the test.
  partition_alloc::PartitionRoot* root =
      allocator_shim::internal::PartitionAllocMalloc::Allocator();
  if (!root || !root->settings_.with_thread_cache) {
    GTEST_SKIP() << "This test requires ThreadCache on the process allocator.";
  }

  test::TaskEnvironment task_environment;
  test::TracingEnvironment tracing_environment;
  EnableSchedulerLoopQuarantineTaskControlledPurge();
  ScopedClosureRunner reset_task_controlled_purge(
      BindOnce(&DisableSchedulerLoopQuarantineTaskControlledPurgeForTesting));

  test::TestTraceProcessor ttp;
  ttp.StartTrace("toplevel," TRACE_DISABLED_BY_DEFAULT("partition_alloc"));

  constexpr size_t kObjectCount = 8;
  constexpr size_t kObjectSize = 16;

  // Run directly on a `DelegateSimpleThread` so there is no message pump task
  // wrapping the `TaskAnnotator::RunTask()` calls below and the thread-local
  // quarantine configuration ends with the thread.
  class QuarantineTraceRunner : public DelegateSimpleThread::Delegate {
   public:
    explicit QuarantineTraceRunner(partition_alloc::PartitionRoot* root)
        : root_(root) {}

    void Run() override {
      partition_alloc::internal::SchedulerLoopQuarantineConfig config;
      config.enable_quarantine = true;
      config.enable_task_controlled_purge = true;
      config.pause_in_between_tasks = true;
      config.capacity_unlimited = true;
      root_->ReconfigureSchedulerLoopQuarantineForCurrentThread(config);

      TaskAnnotator annotator;

      // Empty scope: `OnceClosure()` avoids `BindState` heap frees, so nothing
      // is quarantined and no purge slice is emitted.
      {
        TRACE_EVENT("toplevel", "EmptyTask");
        PendingTask empty_task(FROM_HERE, OnceClosure());
        ScopedSchedulerLoopQuarantineTaskScope task_scope(empty_task);
      }

      // Outer task with a nested task: only the outer task purges, so only the
      // outer task emits a purge slice covering both tasks' frees.
      std::array<void*, kObjectCount> ptrs = {};
      for (void*& ptr : ptrs) {
        ptr = root_->Alloc(kObjectSize);
      }
      PendingTask outer_task(
          FROM_HERE, BindLambdaForTesting([&]() {
            PendingTask nested_task(
                FROM_HERE, BindLambdaForTesting([&]() {
                  for (size_t i = 0; i < kObjectCount / 2; ++i) {
                    root_->Free<partition_alloc::internal::FreeFlags::
                                    kSchedulerLoopQuarantine>(ptrs[i]);
                  }
                }));
            annotator.RunTask("NestedTask", nested_task);
            for (size_t i = kObjectCount / 2; i < kObjectCount; ++i) {
              root_->Free<partition_alloc::internal::FreeFlags::
                              kSchedulerLoopQuarantine>(ptrs[i]);
            }
          }));
      annotator.RunTask("OuterTask", outer_task);

      // Branch without task-controlled purge: standing occupancy must not
      // trigger a purge slice at task end.
      partition_alloc::internal::SchedulerLoopQuarantineConfig threshold_config;
      threshold_config.enable_quarantine = true;
      threshold_config.branch_capacity_in_bytes = 64 * 1024;
      root_->ReconfigureSchedulerLoopQuarantineForCurrentThread(
          threshold_config);
      void* standing_ptr = root_->Alloc(kObjectSize);
      root_->Free<
          partition_alloc::internal::FreeFlags::kSchedulerLoopQuarantine>(
          standing_ptr);
      PendingTask threshold_task(FROM_HERE, DoNothing());
      annotator.RunTask("ThresholdOnlyTask", threshold_task);
    }

   private:
    raw_ptr<partition_alloc::PartitionRoot> root_;
  };

  QuarantineTraceRunner runner(root);
  DelegateSimpleThread thread(&runner, "QuarantineTraceTest");
  thread.Start();
  thread.Join();

  absl::Status status = ttp.StopAndParseTrace();
  ASSERT_TRUE(status.ok()) << status.message();

  // Only `OuterTask` should have a nested
  // `SchedulerLoopQuarantine::OnTaskFinish` slice; `EmptyTask`, `NestedTask`,
  // and `ThresholdOnlyTask` should not.
  auto result = ttp.RunQuery(R"(
    SELECT
      parent.name,
      EXTRACT_ARG(child.arg_set_id, 'debug.quarantined_count') AS count,
      EXTRACT_ARG(child.arg_set_id, 'debug.quarantined_bytes') AS bytes
    FROM slice AS child
    JOIN slice AS parent ON child.parent_id = parent.id
    WHERE child.name = 'SchedulerLoopQuarantine::OnTaskFinish'
      AND parent.name IN (
        'EmptyTask', 'NestedTask', 'OuterTask', 'ThresholdOnlyTask')
  )");
  ASSERT_TRUE(result.has_value()) << result.error();

  // The header row, then only the row for `OuterTask`.
  ASSERT_EQ(2u, result.value().size()) << result.value();
  EXPECT_EQ("OuterTask", result.value()[1][0]);
  size_t quarantined_count = 0;
  ASSERT_TRUE(StringToSizeT(result.value()[1][1], &quarantined_count));
  EXPECT_GE(quarantined_count, kObjectCount);
  size_t quarantined_bytes = 0;
  ASSERT_TRUE(StringToSizeT(result.value()[1][2], &quarantined_bytes));
  EXPECT_GE(quarantined_bytes, kObjectCount * kObjectSize);
#endif  // PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR)
}

}  // namespace base
