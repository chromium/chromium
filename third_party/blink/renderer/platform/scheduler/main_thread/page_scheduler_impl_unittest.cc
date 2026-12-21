// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/scheduler/main_thread/page_scheduler_impl.h"

#include <memory>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/field_trial.h"
#include "base/metrics/field_trial_param_associator.h"
#include "base/metrics/field_trial_params.h"
#include "base/task/sequence_manager/task_time_observer.h"
#include "base/task/sequence_manager/test/fake_task.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_timeouts.h"
#include "base/time/time.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/renderer/platform/scheduler/common/task_priority.h"
#include "third_party/blink/renderer/platform/scheduler/main_thread/frame_scheduler_impl.h"
#include "third_party/blink/renderer/platform/scheduler/main_thread/frame_task_queue_controller.h"
#include "third_party/blink/renderer/platform/scheduler/main_thread/main_thread_scheduler_impl.h"
#include "third_party/blink/renderer/platform/scheduler/main_thread/page_visibility_state.h"
#include "third_party/blink/renderer/platform/scheduler/test/task_environment.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

using base::sequence_manager::FakeTask;
using base::sequence_manager::FakeTaskTiming;
using base::sequence_manager::TaskQueue;
using testing::ElementsAre;
using VirtualTimePolicy = blink::VirtualTimeController::VirtualTimePolicy;

namespace blink {
namespace scheduler {
// To avoid symbol collisions in jumbo builds.
namespace page_scheduler_impl_unittest {

namespace {

constexpr base::TimeDelta kEpsilon = base::Milliseconds(1);

void IncrementCounter(int* counter) {
  ++*counter;
}

// This is a wrapper around MainThreadSchedulerImpl::CreatePageScheduler, that
// returns the PageScheduler as a PageSchedulerImpl.
std::unique_ptr<PageSchedulerImpl> CreatePageScheduler(
    PageScheduler::Delegate* page_scheduler_delegate,
    MainThreadSchedulerImpl* scheduler,
    AgentGroupScheduler& agent_group_scheduler) {
  std::unique_ptr<PageScheduler> page_scheduler =
      agent_group_scheduler.CreatePageScheduler(page_scheduler_delegate);
  std::unique_ptr<PageSchedulerImpl> page_scheduler_impl(
      static_cast<PageSchedulerImpl*>(page_scheduler.release()));
  return page_scheduler_impl;
}

// This is a wrapper around PageSchedulerImpl::CreateFrameScheduler, that
// returns the FrameScheduler as a FrameSchedulerImpl.
std::unique_ptr<FrameSchedulerImpl> CreateFrameScheduler(
    PageSchedulerImpl* page_scheduler,
    FrameScheduler::Delegate* delegate,
    bool is_in_embedded_frame_tree,
    FrameScheduler::FrameType frame_type) {
  auto frame_scheduler = page_scheduler->CreateFrameScheduler(
      delegate, LocalFrameToken(), is_in_embedded_frame_tree, frame_type);
  std::unique_ptr<FrameSchedulerImpl> frame_scheduler_impl(
      static_cast<FrameSchedulerImpl*>(frame_scheduler.release()));
  return frame_scheduler_impl;
}
}  // namespace

using base::Bucket;
using testing::UnorderedElementsAreArray;

class MockPageSchedulerDelegate : public PageScheduler::Delegate {
 public:
  MockPageSchedulerDelegate() {}

  void SetOnSetPageFrozenCallback(
      base::RepeatingCallback<void(bool)> callback) {
    on_set_page_frozen_callback_ = std::move(callback);
  }

 private:
  void OnSetPageFrozen(bool is_frozen) override {
    if (on_set_page_frozen_callback_) {
      on_set_page_frozen_callback_.Run(is_frozen);
    }
  }
  bool IsOrdinary() const override { return true; }

  base::RepeatingCallback<void(bool)> on_set_page_frozen_callback_;
};

class PageSchedulerImplTest : public testing::Test {
 public:
  explicit PageSchedulerImplTest(
      base::test::TaskEnvironment::TimeSource time_source,
      base::test::TaskEnvironment::ThreadingMode threading_mode)
      : feature_list_([&]() {
          base::test::ScopedFeatureList feature_list;
          feature_list.InitAndEnableFeature(blink::features::kStopInBackground);
          return feature_list;
        }()),
        task_environment_(
            time_source,
            threading_mode,
            base::test::TaskEnvironment::ThreadPoolExecutionMode::QUEUED) {}

  ~PageSchedulerImplTest() override = default;

 protected:
  void SetUp() override {
    agent_group_scheduler_ =
        task_environment_.GetMainThreadScheduler()->CreateAgentGroupScheduler();
    page_scheduler_delegate_ = std::make_unique<MockPageSchedulerDelegate>();
    page_scheduler_ = CreatePageScheduler(
        page_scheduler_delegate_.get(),
        task_environment_.GetMainThreadScheduler(), *agent_group_scheduler_);
    frame_scheduler_ =
        CreateFrameScheduler(page_scheduler_.get(), nullptr,
                             /*is_in_embedded_frame_tree=*/false,
                             FrameScheduler::FrameType::kSubframe);
  }

  void TearDown() override {
    frame_scheduler_.reset();
    page_scheduler_.reset();
    agent_group_scheduler_ = nullptr;
  }

  void FastForwardTo(base::TimeTicks time) {
    base::TimeTicks now =
        task_environment_.GetMainThreadScheduler()->GetTickClock()->NowTicks();
    CHECK_LE(now, time);
    task_environment_.FastForwardBy(time - now);
  }

  static scoped_refptr<MainThreadTaskQueue> ThrottleableTaskQueueForScheduler(
      FrameSchedulerImpl* scheduler) {
    auto* frame_task_queue_controller =
        scheduler->FrameTaskQueueControllerForTest();
    auto queue_traits = FrameSchedulerImpl::ThrottleableTaskQueueTraits();
    return frame_task_queue_controller->GetTaskQueue(queue_traits);
  }

  base::TimeDelta delay_for_background_tab_freezing() const {
    return page_scheduler_->delay_for_background_tab_freezing_;
  }

  PageScheduler::Delegate* delegate() { return page_scheduler_->delegate_; }

  static base::TimeDelta recent_audio_delay() {
    return PageSchedulerImpl::kRecentAudioDelay;
  }

  scoped_refptr<base::SingleThreadTaskRunner> ThrottleableTaskRunner() {
    return ThrottleableTaskQueue()->CreateTaskRunner(TaskType::kInternalTest);
  }

  scoped_refptr<base::SingleThreadTaskRunner> LoadingTaskRunner() {
    return LoadingTaskQueue()->CreateTaskRunner(TaskType::kInternalTest);
  }

  scoped_refptr<MainThreadTaskQueue> GetTaskQueue(
      MainThreadTaskQueue::QueueTraits queue_traits) {
    return frame_scheduler_->FrameTaskQueueControllerForTest()
        ->GetTaskQueue(queue_traits);
  }

  scoped_refptr<MainThreadTaskQueue> ThrottleableTaskQueue() {
    return GetTaskQueue(
        FrameSchedulerImpl::ThrottleableTaskQueueTraits());
  }

  scoped_refptr<MainThreadTaskQueue> LoadingTaskQueue() {
    return GetTaskQueue(
        FrameSchedulerImpl::LoadingTaskQueueTraits());
  }

  scoped_refptr<MainThreadTaskQueue> DeferrableTaskQueue() {
    return GetTaskQueue(FrameSchedulerImpl::DeferrableTaskQueueTraits());
  }

  scoped_refptr<MainThreadTaskQueue> PausableTaskQueue() {
    return GetTaskQueue(FrameSchedulerImpl::PausableTaskQueueTraits());
  }

  scoped_refptr<MainThreadTaskQueue> UnpausableTaskQueue() {
    return GetTaskQueue(FrameSchedulerImpl::UnpausableTaskQueueTraits());
  }

  // Verifies that freezing the PageScheduler prevents tasks from running. Then
  // set the page as visible or unfreezes it while still hidden (depending on
  // the argument), and verifies that tasks can run.
  void TestFreeze(bool make_page_visible) {
    int counter = 0;
    LoadingTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostTask(
        FROM_HERE,
        base::BindOnce(&IncrementCounter, base::Unretained(&counter)));
    ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostTask(
        FROM_HERE,
        base::BindOnce(&IncrementCounter, base::Unretained(&counter)));
    DeferrableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostTask(
        FROM_HERE,
        base::BindOnce(&IncrementCounter, base::Unretained(&counter)));
    PausableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostTask(
        FROM_HERE,
        base::BindOnce(&IncrementCounter, base::Unretained(&counter)));
    UnpausableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostTask(
        FROM_HERE,
        base::BindOnce(&IncrementCounter, base::Unretained(&counter)));

    page_scheduler_->SetPageVisible(false);
    EXPECT_EQ(false, page_scheduler_->IsFrozen());

    // In a backgrounded active page, all queues should run.
    task_environment_.FastForwardUntilNoTasksRemain();
    EXPECT_EQ(5, counter);

    LoadingTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostTask(
        FROM_HERE,
        base::BindOnce(&IncrementCounter, base::Unretained(&counter)));
    ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostTask(
        FROM_HERE,
        base::BindOnce(&IncrementCounter, base::Unretained(&counter)));
    DeferrableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostTask(
        FROM_HERE,
        base::BindOnce(&IncrementCounter, base::Unretained(&counter)));
    PausableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostTask(
        FROM_HERE,
        base::BindOnce(&IncrementCounter, base::Unretained(&counter)));
    UnpausableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostTask(
        FROM_HERE,
        base::BindOnce(&IncrementCounter, base::Unretained(&counter)));
    counter = 0;

    page_scheduler_->SetPageFrozen(true);
    EXPECT_EQ(true, page_scheduler_->IsFrozen());

    // In a backgrounded frozen page, only Unpausable queue should run.
    task_environment_.FastForwardUntilNoTasksRemain();
    EXPECT_EQ(1, counter);

    // Make the page visible or unfreeze it while hidden.
    if (make_page_visible)
      page_scheduler_->SetPageVisible(true);
    else
      page_scheduler_->SetPageFrozen(false);
    EXPECT_EQ(false, page_scheduler_->IsFrozen());

    // Once the page is unfrozen, the rest of the queues should run.
    task_environment_.FastForwardUntilNoTasksRemain();
    EXPECT_EQ(5, counter);
  }

  base::test::ScopedFeatureList feature_list_;

  blink::test::TaskEnvironmentWithMainThreadScheduler task_environment_;

  Persistent<AgentGroupScheduler> agent_group_scheduler_;
  std::unique_ptr<PageSchedulerImpl> page_scheduler_;
  std::unique_ptr<FrameSchedulerImpl> frame_scheduler_;
  std::unique_ptr<MockPageSchedulerDelegate> page_scheduler_delegate_;
};

class PageSchedulerImplTestWithVirtualTime : public PageSchedulerImplTest {
 public:
  PageSchedulerImplTestWithVirtualTime()
      : PageSchedulerImplTest(
            base::test::TaskEnvironment::TimeSource::SYSTEM_TIME,
            base::test::TaskEnvironment::ThreadingMode::MAIN_THREAD_ONLY) {}

 protected:
  base::test::ScopedDisableRunLoopTimeout disable_timeout_;
};

class PageSchedulerImplTestWithMockTime : public PageSchedulerImplTest {
 public:
  PageSchedulerImplTestWithMockTime()
      : PageSchedulerImplTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME,
            // ThreadPool is used by MemoryPurgeManager as a side effect of
            // freezing.
            base::test::TaskEnvironment::ThreadingMode::MULTIPLE_THREADS) {}

  void SetUp() override {
    // A null clock triggers some assertions.
    auto now = base::TimeTicks::Now();
    task_environment_.AdvanceClock(
        now.SnappedToNextTick(base::TimeTicks(), base::Seconds(1)) - now);
    start_time_ =
        task_environment_.GetMainThreadScheduler()->GetTickClock()->NowTicks();
    PageSchedulerImplTest::SetUp();
  }

 protected:
  base::TimeTicks start_time_;
};

TEST_F(PageSchedulerImplTestWithMockTime,
       TestDestructionOfFrameSchedulersBefore) {
  std::unique_ptr<blink::FrameScheduler> frame1(
      page_scheduler_->CreateFrameScheduler(
          nullptr, LocalFrameToken(), /*is_in_embedded_frame_tree=*/false,
          FrameScheduler::FrameType::kSubframe));
  std::unique_ptr<blink::FrameScheduler> frame2(
      page_scheduler_->CreateFrameScheduler(
          nullptr, LocalFrameToken(), /*is_in_embedded_frame_tree=*/false,
          FrameScheduler::FrameType::kSubframe));
}

TEST_F(PageSchedulerImplTestWithMockTime,
       TestDestructionOfFrameSchedulersAfter) {
  std::unique_ptr<blink::FrameScheduler> frame1(
      page_scheduler_->CreateFrameScheduler(
          nullptr, LocalFrameToken(), /*is_in_embedded_frame_tree=*/false,
          FrameScheduler::FrameType::kSubframe));
  std::unique_ptr<blink::FrameScheduler> frame2(
      page_scheduler_->CreateFrameScheduler(
          nullptr, LocalFrameToken(), /*is_in_embedded_frame_tree=*/false,
          FrameScheduler::FrameType::kSubframe));
  page_scheduler_.reset();
}

namespace {

void RunRepeatingTask(scoped_refptr<base::SingleThreadTaskRunner>,
                      int* run_count,
                      base::TimeDelta delay);

base::OnceClosure MakeRepeatingTask(
    scoped_refptr<base::SingleThreadTaskRunner> task_runner,
    int* run_count,
    base::TimeDelta delay) {
  return base::BindOnce(&RunRepeatingTask, std::move(task_runner),
                        base::Unretained(run_count), delay);
}

void RunRepeatingTask(scoped_refptr<base::SingleThreadTaskRunner> task_runner,
                      int* run_count,
                      base::TimeDelta delay) {
  // Limit the number of repetitions.
  // Test cases can make expectations against this number.
  if (++*run_count == 2000)
    return;
  task_runner->PostDelayedTask(
      FROM_HERE, MakeRepeatingTask(task_runner, run_count, delay), delay);
}

}  // namespace

TEST_F(PageSchedulerImplTestWithMockTime, RepeatingTimer_PageInForeground) {
  page_scheduler_->SetPageVisible(true);

  int run_count = 0;
  ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostDelayedTask(
      FROM_HERE,
      MakeRepeatingTask(
          ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType(),
          &run_count, base::Milliseconds(1)),
      base::Milliseconds(1));

  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_EQ(1000, run_count);
}

TEST_F(PageSchedulerImplTestWithMockTime,
       RepeatingTimer_PageInBackgroundThenForeground) {
  page_scheduler_->SetPageVisible(false);

  int run_count = 0;
  ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostDelayedTask(
      FROM_HERE,
      MakeRepeatingTask(
          ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType(),
          &run_count, base::Milliseconds(20)),
      base::Milliseconds(20));

  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_EQ(1, run_count);

  // Make sure there's no delay in throttling being removed for pages that have
  // become visible.
  page_scheduler_->SetPageVisible(true);

  run_count = 0;
  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_EQ(50, run_count);
}

TEST_F(PageSchedulerImplTestWithMockTime,
       RepeatingLoadingTask_PageInBackground) {
  page_scheduler_->SetPageVisible(false);

  int run_count = 0;
  LoadingTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostDelayedTask(
      FROM_HERE,
      MakeRepeatingTask(LoadingTaskQueue()->GetTaskRunnerWithDefaultTaskType(),
                        &run_count, base::Milliseconds(1)),
      base::Milliseconds(1));

  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_EQ(1000, run_count);  // Loading tasks should not be throttled
}

TEST_F(PageSchedulerImplTestWithMockTime,
       RepeatingTimers_OneBackgroundOneForeground) {
  std::unique_ptr<PageSchedulerImpl> page_scheduler2 =
      CreatePageScheduler(nullptr, task_environment_.GetMainThreadScheduler(),
                          *agent_group_scheduler_);
  std::unique_ptr<FrameSchedulerImpl> frame_scheduler2 =
      CreateFrameScheduler(page_scheduler2.get(), nullptr,
                           /*is_in_embedded_frame_tree=*/false,
                           FrameScheduler::FrameType::kSubframe);

  page_scheduler_->SetPageVisible(true);
  page_scheduler2->SetPageVisible(false);

  int run_count1 = 0;
  int run_count2 = 0;
  ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostDelayedTask(
      FROM_HERE,
      MakeRepeatingTask(
          ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType(),
          &run_count1, base::Milliseconds(20)),
      base::Milliseconds(20));
  ThrottleableTaskQueueForScheduler(frame_scheduler2.get())
      ->GetTaskRunnerWithDefaultTaskType()
      ->PostDelayedTask(
          FROM_HERE,
          MakeRepeatingTask(
              ThrottleableTaskQueueForScheduler(frame_scheduler2.get())
                  ->GetTaskRunnerWithDefaultTaskType(),
              &run_count2, base::Milliseconds(20)),
          base::Milliseconds(20));

  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_EQ(50, run_count1);
  EXPECT_EQ(1, run_count2);
}

TEST_F(PageSchedulerImplTestWithMockTime, IsLoadingTest) {
  // 1st Page is loaded.
  EXPECT_FALSE(page_scheduler_->IsLoading());

  std::unique_ptr<PageSchedulerImpl> page_scheduler2 =
      CreatePageScheduler(nullptr, task_environment_.GetMainThreadScheduler(),
                          *agent_group_scheduler_);
  std::unique_ptr<FrameSchedulerImpl> frame_scheduler2 =
      CreateFrameScheduler(page_scheduler2.get(), nullptr,
                           /*is_in_embedded_frame_tree=*/false,
                           FrameScheduler::FrameType::kMainFrame);

  // 1st Page is loaded. 2nd page is loading.
  EXPECT_FALSE(page_scheduler_->IsLoading());
  EXPECT_TRUE(page_scheduler2->IsLoading());

  // 2nd page finishes loading.
  frame_scheduler2->OnFirstContentfulPaintInMainFrame();
  frame_scheduler2->OnFirstMeaningfulPaint();

  // Both pages are loaded.
  EXPECT_FALSE(page_scheduler_->IsLoading());
  EXPECT_FALSE(page_scheduler2->IsLoading());
}

namespace {

void RunVirtualTimeRecorderTask(MainThreadSchedulerImpl* scheduler,
                                Vector<base::TimeTicks>* out_real_times,
                                Vector<base::TimeTicks>* out_virtual_times) {
  out_real_times->push_back(base::subtle::TimeTicksNowIgnoringOverride());
  out_virtual_times->push_back(scheduler->NowTicks());
}

base::OnceClosure MakeVirtualTimeRecorderTask(
    MainThreadSchedulerImpl* scheduler,
    Vector<base::TimeTicks>* out_real_times,
    Vector<base::TimeTicks>* out_virtual_times) {
  return base::BindOnce(
      &RunVirtualTimeRecorderTask, base::Unretained(scheduler),
      base::Unretained(out_real_times), base::Unretained(out_virtual_times));
}
}  // namespace

TEST_F(PageSchedulerImplTestWithVirtualTime, VirtualTime_TimerFastForwarding) {
  Vector<base::TimeTicks> real_times;
  Vector<base::TimeTicks> virtual_times;

  page_scheduler_->GetVirtualTimeController()->EnableVirtualTime(base::Time());

  base::TimeTicks initial_real_time =
      base::subtle::TimeTicksNowIgnoringOverride();
  base::TimeTicks initial_virtual_time =
      task_environment_.GetMainThreadScheduler()->NowTicks();

  ThrottleableTaskRunner()->PostDelayedTask(
      FROM_HERE,
      MakeVirtualTimeRecorderTask(task_environment_.GetMainThreadScheduler(),
                                  &real_times, &virtual_times),
      base::Milliseconds(2));

  ThrottleableTaskRunner()->PostDelayedTask(
      FROM_HERE,
      MakeVirtualTimeRecorderTask(task_environment_.GetMainThreadScheduler(),
                                  &real_times, &virtual_times),
      base::Milliseconds(20));

  ThrottleableTaskRunner()->PostDelayedTask(
      FROM_HERE,
      MakeVirtualTimeRecorderTask(task_environment_.GetMainThreadScheduler(),
                                  &real_times, &virtual_times),
      base::Milliseconds(200));

  task_environment_.RunUntilIdle();

  EXPECT_EQ(3u, real_times.size());
  for (base::TimeTicks real_time : real_times) {
    EXPECT_LT(real_time - initial_real_time, TestTimeouts::tiny_timeout());
  }
  EXPECT_THAT(virtual_times,
              ElementsAre(initial_virtual_time + base::Milliseconds(2),
                          initial_virtual_time + base::Milliseconds(20),
                          initial_virtual_time + base::Milliseconds(200)));
}

TEST_F(PageSchedulerImplTestWithVirtualTime,
       VirtualTime_LoadingTaskFastForwarding) {
  Vector<base::TimeTicks> real_times;
  Vector<base::TimeTicks> virtual_times;

  page_scheduler_->GetVirtualTimeController()->EnableVirtualTime(base::Time());

  base::TimeTicks initial_real_time =
      base::subtle::TimeTicksNowIgnoringOverride();
  base::TimeTicks initial_virtual_time =
      task_environment_.GetMainThreadScheduler()->NowTicks();

  LoadingTaskRunner()->PostDelayedTask(
      FROM_HERE,
      MakeVirtualTimeRecorderTask(task_environment_.GetMainThreadScheduler(),
                                  &real_times, &virtual_times),
      base::Milliseconds(2));

  LoadingTaskRunner()->PostDelayedTask(
      FROM_HERE,
      MakeVirtualTimeRecorderTask(task_environment_.GetMainThreadScheduler(),
                                  &real_times, &virtual_times),
      base::Milliseconds(20));

  LoadingTaskRunner()->PostDelayedTask(
      FROM_HERE,
      MakeVirtualTimeRecorderTask(task_environment_.GetMainThreadScheduler(),
                                  &real_times, &virtual_times),
      base::Milliseconds(200));

  task_environment_.RunUntilIdle();

  EXPECT_EQ(3u, real_times.size());
  for (base::TimeTicks real_time : real_times) {
    EXPECT_LT(real_time - initial_real_time, TestTimeouts::tiny_timeout());
  }
  EXPECT_THAT(virtual_times,
              ElementsAre(initial_virtual_time + base::Milliseconds(2),
                          initial_virtual_time + base::Milliseconds(20),
                          initial_virtual_time + base::Milliseconds(200)));
}

TEST_F(PageSchedulerImplTestWithVirtualTime,
       RepeatingTimer_PageInBackground_MeansNothingForVirtualTime) {
  page_scheduler_->GetVirtualTimeController()->EnableVirtualTime(base::Time());
  page_scheduler_->SetPageVisible(false);
  task_environment_.GetMainThreadScheduler()
      ->GetSchedulerHelperForTesting()
      ->SetWorkBatchSizeForTesting(1);
  base::TimeTicks initial_real_time =
      base::subtle::TimeTicksNowIgnoringOverride();

  int run_count = 0;
  ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostDelayedTask(
      FROM_HERE,
      MakeRepeatingTask(
          ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType(),
          &run_count, base::Milliseconds(1)),
      base::Milliseconds(1));

  task_environment_.RunUntilIdle();
  // Virtual time means page visibility is ignored.
  // 2000 is the |run_count| limit, we expect to reach it.
  EXPECT_EQ(2000, run_count);

  // We ran a large number of "delayed" tasks despite calling
  // setPageVisible(false) in virtual time, but the real wall time should not
  // advance significantly.
  EXPECT_LE(base::subtle::TimeTicksNowIgnoringOverride() - initial_real_time,
            TestTimeouts::action_timeout());
}

// Check that enabling virtual time while the page is backgrounded prevents a
// page from being frozen if it wasn't already.
TEST_F(PageSchedulerImplTestWithVirtualTime,
       PageBackgrounded_EnableVirtualTime) {
  page_scheduler_->SetPageVisible(false);
  EXPECT_FALSE(page_scheduler_->IsFrozen());

  page_scheduler_->GetVirtualTimeController()->EnableVirtualTime(base::Time());
  task_environment_.RunUntilIdle();

  // Page should not be frozen after a delay since virtual time
  // was enabled.
  EXPECT_FALSE(page_scheduler_->IsFrozen());
}

// Check that enabling virtual time while a backgrounded page is frozen
// unfreezes it.
TEST_F(PageSchedulerImplTestWithVirtualTime, PageFrozen_EnableVirtualTime) {
  page_scheduler_->SetPageVisible(false);
  page_scheduler_->SetPageFrozen(true);
  EXPECT_TRUE(page_scheduler_->IsFrozen());

  page_scheduler_->GetVirtualTimeController()->EnableVirtualTime(base::Time());

  // Page should not be frozen since virtual time was enabled.
  EXPECT_FALSE(page_scheduler_->IsFrozen());
}

namespace {

void RunOrderTask(int index, Vector<int>* out_run_order) {
  out_run_order->push_back(index);
}

void DelayedRunOrderTask(
    int index,
    scoped_refptr<base::SingleThreadTaskRunner> task_runner,
    Vector<int>* out_run_order) {
  out_run_order->push_back(index);
  task_runner->PostTask(FROM_HERE,
                        base::BindOnce(&RunOrderTask, index + 1,
                                       base::Unretained(out_run_order)));
}
}  // namespace

TEST_F(PageSchedulerImplTestWithVirtualTime, VirtualTime_NotAllowedToAdvance) {
  Vector<int> run_order;

  VirtualTimeController* vtc = page_scheduler_->GetVirtualTimeController();
  vtc->EnableVirtualTime(base::Time());
  vtc->SetVirtualTimePolicy(VirtualTimePolicy::kPause);

  ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostTask(
      FROM_HERE,
      base::BindOnce(&RunOrderTask, 0, base::Unretained(&run_order)));

  ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(
          &DelayedRunOrderTask, 1,
          ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType(),
          base::Unretained(&run_order)),
      base::Milliseconds(2));

  ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(
          &DelayedRunOrderTask, 3,
          ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType(),
          base::Unretained(&run_order)),
      base::Milliseconds(4));

  task_environment_.RunUntilIdle();

  // No timer tasks are allowed to run.
  EXPECT_THAT(run_order, ElementsAre());
}

TEST_F(PageSchedulerImplTestWithVirtualTime, VirtualTime_AllowedToAdvance) {
  Vector<int> run_order;

  VirtualTimeController* vtc = page_scheduler_->GetVirtualTimeController();
  vtc->EnableVirtualTime(base::Time());
  vtc->SetVirtualTimePolicy(VirtualTimePolicy::kAdvance);

  ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostTask(
      FROM_HERE,
      base::BindOnce(&RunOrderTask, 0, base::Unretained(&run_order)));

  ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(
          &DelayedRunOrderTask, 1,
          ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType(),
          base::Unretained(&run_order)),
      base::Milliseconds(2));

  ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(
          &DelayedRunOrderTask, 3,
          ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType(),
          base::Unretained(&run_order)),
      base::Milliseconds(4));

  task_environment_.RunUntilIdle();

  EXPECT_THAT(run_order, ElementsAre(0, 1, 2, 3, 4));
}

TEST_F(PageSchedulerImplTestWithMockTime, RepeatingTimer_PageInBackground) {
  ScopedTimerThrottlingForBackgroundTabsForTest timer_throttling_enabler(false);
  page_scheduler_->SetPageVisible(false);

  int run_count = 0;
  ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostDelayedTask(
      FROM_HERE,
      MakeRepeatingTask(
          ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType(),
          &run_count, base::Milliseconds(1)),
      base::Milliseconds(1));

  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_EQ(1000, run_count);
}

TEST_F(PageSchedulerImplTestWithVirtualTime,
       VirtualTimeSettings_NewFrameScheduler) {
  Vector<int> run_order;

  VirtualTimeController* vtc = page_scheduler_->GetVirtualTimeController();
  vtc->EnableVirtualTime(base::Time());
  vtc->SetVirtualTimePolicy(VirtualTimePolicy::kPause);

  std::unique_ptr<FrameSchedulerImpl> frame_scheduler =
      CreateFrameScheduler(page_scheduler_.get(), nullptr,
                           /*is_in_embedded_frame_tree=*/false,
                           FrameScheduler::FrameType::kSubframe);

  ThrottleableTaskQueueForScheduler(frame_scheduler.get())
      ->GetTaskRunnerWithDefaultTaskType()
      ->PostDelayedTask(
          FROM_HERE,
          base::BindOnce(&RunOrderTask, 1, base::Unretained(&run_order)),
          base::Milliseconds(1));

  task_environment_.RunUntilIdle();
  EXPECT_TRUE(run_order.empty());

  vtc->SetVirtualTimePolicy(VirtualTimePolicy::kAdvance);
  task_environment_.RunUntilIdle();

  EXPECT_THAT(run_order, ElementsAre(1));
}

namespace {

template <typename T>
base::OnceClosure MakeDeletionTask(T* obj) {
  return base::BindOnce([](T* obj) { delete obj; }, base::Unretained(obj));
}

}  // namespace

TEST_F(PageSchedulerImplTestWithMockTime, DeleteFrameSchedulers_InTask) {
  for (int i = 0; i < 10; i++) {
    FrameSchedulerImpl* frame_scheduler =
        CreateFrameScheduler(page_scheduler_.get(), nullptr,
                             /*is_in_embedded_frame_tree=*/false,
                             FrameScheduler::FrameType::kSubframe)
            .release();
    ThrottleableTaskQueueForScheduler(frame_scheduler)
        ->GetTaskRunnerWithDefaultTaskType()
        ->PostDelayedTask(FROM_HERE, MakeDeletionTask(frame_scheduler),
                          base::Milliseconds(1));
  }
  task_environment_.FastForwardUntilNoTasksRemain();
}

TEST_F(PageSchedulerImplTestWithMockTime, DeletePageScheduler_InTask) {
  ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostTask(
      FROM_HERE, MakeDeletionTask(page_scheduler_.release()));
  task_environment_.FastForwardUntilNoTasksRemain();
}

TEST_F(PageSchedulerImplTestWithMockTime, DeleteThrottledQueue_InTask) {
  page_scheduler_->SetPageVisible(false);

  FrameSchedulerImpl* frame_scheduler =
      CreateFrameScheduler(page_scheduler_.get(), nullptr,
                           /*is_in_embedded_frame_tree=*/false,
                           FrameScheduler::FrameType::kSubframe)
          .release();
  scoped_refptr<MainThreadTaskQueue> timer_task_queue =
      ThrottleableTaskQueueForScheduler(frame_scheduler);

  int run_count = 0;
  timer_task_queue->GetTaskRunnerWithDefaultTaskType()->PostDelayedTask(
      FROM_HERE,
      MakeRepeatingTask(timer_task_queue->GetTaskRunnerWithDefaultTaskType(),
                        &run_count, base::Milliseconds(100)),
      base::Milliseconds(100));

  // Note this will run at time t = 10s since we start at time t = 5000us.
  // However, we still should run all tasks after frame scheduler deletion.
  timer_task_queue->GetTaskRunnerWithDefaultTaskType()->PostDelayedTask(
      FROM_HERE, MakeDeletionTask(frame_scheduler), base::Milliseconds(9990));

  task_environment_.FastForwardBy(base::Seconds(20));
  EXPECT_EQ(110, run_count);
}

TEST_F(PageSchedulerImplTestWithVirtualTime,
       VirtualTimePauseCount_DETERMINISTIC_LOADING) {
  VirtualTimeController* vtc = page_scheduler_->GetVirtualTimeController();
  vtc->EnableVirtualTime(base::Time());
  vtc->SetVirtualTimePolicy(VirtualTimePolicy::kDeterministicLoading);
  EXPECT_TRUE(task_environment_.GetMainThreadScheduler()
                  ->VirtualTimeAllowedToAdvance());

  task_environment_.GetMainThreadScheduler()->IncrementVirtualTimePauseCount();
  EXPECT_FALSE(task_environment_.GetMainThreadScheduler()
                   ->VirtualTimeAllowedToAdvance());

  task_environment_.GetMainThreadScheduler()->IncrementVirtualTimePauseCount();
  EXPECT_FALSE(task_environment_.GetMainThreadScheduler()
                   ->VirtualTimeAllowedToAdvance());

  task_environment_.GetMainThreadScheduler()->DecrementVirtualTimePauseCount();
  EXPECT_FALSE(task_environment_.GetMainThreadScheduler()
                   ->VirtualTimeAllowedToAdvance());

  task_environment_.GetMainThreadScheduler()->DecrementVirtualTimePauseCount();
  EXPECT_TRUE(task_environment_.GetMainThreadScheduler()
                  ->VirtualTimeAllowedToAdvance());

  task_environment_.GetMainThreadScheduler()->IncrementVirtualTimePauseCount();
  EXPECT_FALSE(task_environment_.GetMainThreadScheduler()
                   ->VirtualTimeAllowedToAdvance());

  task_environment_.GetMainThreadScheduler()->DecrementVirtualTimePauseCount();
  EXPECT_TRUE(task_environment_.GetMainThreadScheduler()
                  ->VirtualTimeAllowedToAdvance());
}

TEST_F(PageSchedulerImplTestWithVirtualTime,
       WebScopedVirtualTimePauser_DETERMINISTIC_LOADING) {
  VirtualTimeController* vtc = page_scheduler_->GetVirtualTimeController();
  vtc->EnableVirtualTime(base::Time());
  vtc->SetVirtualTimePolicy(VirtualTimePolicy::kDeterministicLoading);

  std::unique_ptr<FrameSchedulerImpl> frame_scheduler =
      CreateFrameScheduler(page_scheduler_.get(), nullptr,
                           /*is_in_embedded_frame_tree=*/false,
                           FrameScheduler::FrameType::kSubframe);

  {
    WebScopedVirtualTimePauser virtual_time_pauser =
        frame_scheduler->CreateWebScopedVirtualTimePauser(
            "test",
            WebScopedVirtualTimePauser::VirtualTaskDuration::kNonInstant);
    EXPECT_TRUE(task_environment_.GetMainThreadScheduler()
                    ->VirtualTimeAllowedToAdvance());

    virtual_time_pauser.PauseVirtualTime();
    EXPECT_FALSE(task_environment_.GetMainThreadScheduler()
                     ->VirtualTimeAllowedToAdvance());

    virtual_time_pauser.UnpauseVirtualTime();
    EXPECT_TRUE(task_environment_.GetMainThreadScheduler()
                    ->VirtualTimeAllowedToAdvance());

    virtual_time_pauser.PauseVirtualTime();
    EXPECT_FALSE(task_environment_.GetMainThreadScheduler()
                     ->VirtualTimeAllowedToAdvance());
  }

  EXPECT_TRUE(task_environment_.GetMainThreadScheduler()
                  ->VirtualTimeAllowedToAdvance());
}

namespace {

void RecordVirtualTime(MainThreadSchedulerImpl* scheduler,
                       base::TimeTicks* out) {
  *out = scheduler->NowTicks();
}

void PauseAndUnpauseVirtualTime(MainThreadSchedulerImpl* scheduler,
                                FrameSchedulerImpl* frame_scheduler,
                                base::TimeTicks* paused,
                                base::TimeTicks* unpaused) {
  *paused = scheduler->NowTicks();

  {
    WebScopedVirtualTimePauser virtual_time_pauser =
        frame_scheduler->CreateWebScopedVirtualTimePauser(
            "test",
            WebScopedVirtualTimePauser::VirtualTaskDuration::kNonInstant);
    virtual_time_pauser.PauseVirtualTime();
  }

  *unpaused = scheduler->NowTicks();
}

}  // namespace

TEST_F(PageSchedulerImplTestWithVirtualTime,
       WebScopedVirtualTimePauserWithInterleavedTasks_DETERMINISTIC_LOADING) {
  // after each task.
  task_environment_.GetMainThreadScheduler()
      ->GetSchedulerHelperForTesting()
      ->SetWorkBatchSizeForTesting(1);

  VirtualTimeController* vtc = page_scheduler_->GetVirtualTimeController();
  vtc->EnableVirtualTime(base::Time());
  vtc->SetVirtualTimePolicy(VirtualTimePolicy::kDeterministicLoading);

  base::TimeTicks initial_virtual_time =
      task_environment_.GetMainThreadScheduler()->NowTicks();

  base::TimeTicks time_paused;
  base::TimeTicks time_unpaused;
  base::TimeTicks time_second_task;

  std::unique_ptr<FrameSchedulerImpl> frame_scheduler =
      CreateFrameScheduler(page_scheduler_.get(), nullptr,
                           /*is_in_embedded_frame_tree=*/false,
                           FrameScheduler::FrameType::kSubframe);

  // Pauses and unpauses virtual time, thereby advancing virtual time by an
  // additional 10ms due to WebScopedVirtualTimePauser's delay.
  ThrottleableTaskRunner()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(
          &PauseAndUnpauseVirtualTime,
          base::Unretained(task_environment_.GetMainThreadScheduler()),
          base::Unretained(frame_scheduler.get()),
          base::Unretained(&time_paused), base::Unretained(&time_unpaused)),
      base::Milliseconds(3));

  // Will run after the first task has advanced virtual time past 5ms.
  ThrottleableTaskRunner()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(
          &RecordVirtualTime,
          base::Unretained(task_environment_.GetMainThreadScheduler()),
          base::Unretained(&time_second_task)),
      base::Milliseconds(5));

  task_environment_.RunUntilIdle();

  EXPECT_EQ(time_paused, initial_virtual_time + base::Milliseconds(3));
  EXPECT_EQ(time_unpaused, initial_virtual_time + base::Milliseconds(13));
  EXPECT_EQ(time_second_task, initial_virtual_time + base::Milliseconds(13));
}

TEST_F(PageSchedulerImplTestWithVirtualTime,
       MultipleWebScopedVirtualTimePausers_DETERMINISTIC_LOADING) {
  VirtualTimeController* vtc = page_scheduler_->GetVirtualTimeController();
  vtc->EnableVirtualTime(base::Time());
  vtc->SetVirtualTimePolicy(VirtualTimePolicy::kDeterministicLoading);

  std::unique_ptr<FrameSchedulerImpl> frame_scheduler =
      CreateFrameScheduler(page_scheduler_.get(), nullptr,
                           /*is_in_embedded_frame_tree=*/false,
                           FrameScheduler::FrameType::kSubframe);

  WebScopedVirtualTimePauser virtual_time_pauser1 =
      frame_scheduler->CreateWebScopedVirtualTimePauser(
          "test", WebScopedVirtualTimePauser::VirtualTaskDuration::kNonInstant);
  WebScopedVirtualTimePauser virtual_time_pauser2 =
      frame_scheduler->CreateWebScopedVirtualTimePauser(
          "test", WebScopedVirtualTimePauser::VirtualTaskDuration::kNonInstant);

  EXPECT_TRUE(task_environment_.GetMainThreadScheduler()
                  ->VirtualTimeAllowedToAdvance());

  virtual_time_pauser1.PauseVirtualTime();
  virtual_time_pauser2.PauseVirtualTime();
  EXPECT_FALSE(task_environment_.GetMainThreadScheduler()
                   ->VirtualTimeAllowedToAdvance());

  virtual_time_pauser2.UnpauseVirtualTime();
  EXPECT_FALSE(task_environment_.GetMainThreadScheduler()
                   ->VirtualTimeAllowedToAdvance());

  virtual_time_pauser1.UnpauseVirtualTime();
  EXPECT_TRUE(task_environment_.GetMainThreadScheduler()
                  ->VirtualTimeAllowedToAdvance());
}

TEST_F(PageSchedulerImplTestWithVirtualTime,
       NestedMessageLoop_DETERMINISTIC_LOADING) {
  VirtualTimeController* vtc = page_scheduler_->GetVirtualTimeController();
  vtc->EnableVirtualTime(base::Time());
  vtc->SetVirtualTimePolicy(VirtualTimePolicy::kDeterministicLoading);
  EXPECT_TRUE(task_environment_.GetMainThreadScheduler()
                  ->VirtualTimeAllowedToAdvance());

  FakeTask fake_task;
  fake_task.set_enqueue_order(
      base::sequence_manager::EnqueueOrder::FromIntForTesting(42));
  const base::TimeTicks start =
      task_environment_.GetMainThreadScheduler()->NowTicks();
  task_environment_.GetMainThreadScheduler()->OnTaskStarted(
      nullptr, fake_task, FakeTaskTiming(start, base::TimeTicks()));
  task_environment_.GetMainThreadScheduler()
      ->GetSchedulerHelperForTesting()
      ->OnBeginNestedRunLoop();
  EXPECT_FALSE(task_environment_.GetMainThreadScheduler()
                   ->VirtualTimeAllowedToAdvance());

  task_environment_.GetMainThreadScheduler()
      ->GetSchedulerHelperForTesting()
      ->OnExitNestedRunLoop();
  EXPECT_TRUE(task_environment_.GetMainThreadScheduler()
                  ->VirtualTimeAllowedToAdvance());
  FakeTaskTiming task_timing(
      start, task_environment_.GetMainThreadScheduler()->NowTicks());
  task_environment_.GetMainThreadScheduler()->OnTaskCompleted(
      nullptr, fake_task, &task_timing, nullptr);
}

TEST_F(PageSchedulerImplTestWithVirtualTime,
       PauseTimersWhileVirtualTimeIsPaused) {
  Vector<int> run_order;

  std::unique_ptr<FrameSchedulerImpl> frame_scheduler =
      CreateFrameScheduler(page_scheduler_.get(), nullptr,
                           /*is_in_embedded_frame_tree=*/false,
                           FrameScheduler::FrameType::kSubframe);
  VirtualTimeController* vtc = page_scheduler_->GetVirtualTimeController();
  vtc->EnableVirtualTime(base::Time());
  vtc->SetVirtualTimePolicy(VirtualTimePolicy::kPause);

  ThrottleableTaskQueueForScheduler(frame_scheduler.get())
      ->GetTaskRunnerWithDefaultTaskType()
      ->PostTask(FROM_HERE, base::BindOnce(&RunOrderTask, 1,
                                           base::Unretained(&run_order)));

  task_environment_.RunUntilIdle();
  EXPECT_TRUE(run_order.empty());

  vtc->SetVirtualTimePolicy(VirtualTimePolicy::kAdvance);
  task_environment_.RunUntilIdle();

  EXPECT_THAT(run_order, ElementsAre(1));
}

// A hidden cross-origin frame would normally be throttled. Throttling and
// pausing virtual time both control the queue's fence, so frames must not be
// throttled while virtual time is enabled. Regression test for
// crbug.com/583203332.
TEST_F(PageSchedulerImplTestWithVirtualTime,
       HiddenCrossOriginFrameNotThrottledWhenVirtualTimeIsPaused) {
  Vector<int> run_order;

  std::unique_ptr<FrameSchedulerImpl> frame_scheduler =
      CreateFrameScheduler(page_scheduler_.get(), nullptr,
                           /*is_in_embedded_frame_tree=*/false,
                           FrameScheduler::FrameType::kSubframe);
  frame_scheduler->SetCrossOriginToNearestMainFrame(true);
  frame_scheduler->SetFrameVisible(false);
  scoped_refptr<MainThreadTaskQueue> task_queue =
      ThrottleableTaskQueueForScheduler(frame_scheduler.get());
  EXPECT_TRUE(task_queue->IsThrottled());

  VirtualTimeController* vtc = page_scheduler_->GetVirtualTimeController();
  vtc->EnableVirtualTime(base::Time());
  EXPECT_FALSE(task_queue->IsThrottled());

  vtc->SetVirtualTimePolicy(VirtualTimePolicy::kPause);
  task_queue->GetTaskRunnerWithDefaultTaskType()->PostTask(
      FROM_HERE,
      base::BindOnce(&RunOrderTask, 1, base::Unretained(&run_order)));
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(run_order.empty());

  vtc->SetVirtualTimePolicy(VirtualTimePolicy::kAdvance);
  task_environment_.RunUntilIdle();
  EXPECT_THAT(run_order, ElementsAre(1));
}

// A frame that becomes hidden and cross-origin while virtual time is paused
// must not be throttled: throttling would replace the virtual time fence and
// let tasks run while virtual time is paused.
TEST_F(PageSchedulerImplTestWithVirtualTime,
       FrameHiddenWhileVirtualTimeIsPausedIsNotThrottled) {
  Vector<int> run_order;

  std::unique_ptr<FrameSchedulerImpl> frame_scheduler =
      CreateFrameScheduler(page_scheduler_.get(), nullptr,
                           /*is_in_embedded_frame_tree=*/false,
                           FrameScheduler::FrameType::kSubframe);
  scoped_refptr<MainThreadTaskQueue> task_queue =
      ThrottleableTaskQueueForScheduler(frame_scheduler.get());

  VirtualTimeController* vtc = page_scheduler_->GetVirtualTimeController();
  vtc->EnableVirtualTime(base::Time());
  vtc->SetVirtualTimePolicy(VirtualTimePolicy::kPause);

  task_queue->GetTaskRunnerWithDefaultTaskType()->PostTask(
      FROM_HERE,
      base::BindOnce(&RunOrderTask, 1, base::Unretained(&run_order)));

  frame_scheduler->SetCrossOriginToNearestMainFrame(true);
  frame_scheduler->SetFrameVisible(false);
  EXPECT_FALSE(task_queue->IsThrottled());

  task_environment_.RunUntilIdle();
  EXPECT_TRUE(run_order.empty());

  vtc->SetVirtualTimePolicy(VirtualTimePolicy::kAdvance);
  task_environment_.RunUntilIdle();
  EXPECT_THAT(run_order, ElementsAre(1));
}

TEST_F(PageSchedulerImplTestWithVirtualTime,
       VirtualTimeBudgetExhaustedCallback) {
  Vector<base::TimeTicks> real_times;
  Vector<base::TimeTicks> virtual_times;

  VirtualTimeController* vtc = page_scheduler_->GetVirtualTimeController();
  vtc->EnableVirtualTime(base::Time());

  base::TimeTicks initial_real_time =
      base::subtle::TimeTicksNowIgnoringOverride();
  base::TimeTicks initial_virtual_time =
      task_environment_.GetMainThreadScheduler()->NowTicks();

  ThrottleableTaskRunner()->PostDelayedTask(
      FROM_HERE,
      MakeVirtualTimeRecorderTask(task_environment_.GetMainThreadScheduler(),
                                  &real_times, &virtual_times),
      base::Milliseconds(1));

  ThrottleableTaskRunner()->PostDelayedTask(
      FROM_HERE,
      MakeVirtualTimeRecorderTask(task_environment_.GetMainThreadScheduler(),
                                  &real_times, &virtual_times),
      base::Milliseconds(2));

  ThrottleableTaskRunner()->PostDelayedTask(
      FROM_HERE,
      MakeVirtualTimeRecorderTask(task_environment_.GetMainThreadScheduler(),
                                  &real_times, &virtual_times),
      base::Milliseconds(5));

  ThrottleableTaskRunner()->PostDelayedTask(
      FROM_HERE,
      MakeVirtualTimeRecorderTask(task_environment_.GetMainThreadScheduler(),
                                  &real_times, &virtual_times),
      base::Milliseconds(7));

  vtc->GrantVirtualTimeBudget(
      base::Milliseconds(5),
      base::BindOnce(&VirtualTimeController::SetVirtualTimePolicy,
                     base::Unretained(vtc), VirtualTimePolicy::kPause));
  task_environment_.RunUntilIdle();

  // The timer that is scheduled for the exact point in time when virtual time
  // expires will not run.
  EXPECT_EQ(3u, real_times.size());
  for (base::TimeTicks real_time : real_times) {
    EXPECT_LT(real_time - initial_real_time, TestTimeouts::tiny_timeout());
  }
  EXPECT_THAT(virtual_times,
              ElementsAre(initial_virtual_time + base::Milliseconds(1),
                          initial_virtual_time + base::Milliseconds(2),
                          initial_virtual_time + base::Milliseconds(5)));
}

namespace {
void RepostingTask(scoped_refptr<base::SingleThreadTaskRunner> task_runner,
                   int max_count,
                   int* count) {
  if (++(*count) >= max_count)
    return;

  task_runner->PostTask(FROM_HERE,
                        base::BindOnce(&RepostingTask, task_runner, max_count,
                                       base::Unretained(count)));
}

void DelayedTask(int* count_in, int* count_out) {
  *count_out = *count_in;
}

}  // namespace

TEST_F(PageSchedulerImplTestWithVirtualTime,
       MaxVirtualTimeTaskStarvationCountOneHundred) {
  VirtualTimeController* vtc = page_scheduler_->GetVirtualTimeController();

  vtc->EnableVirtualTime(base::Time());
  vtc->SetMaxVirtualTimeTaskStarvationCount(100);
  vtc->SetVirtualTimePolicy(VirtualTimePolicy::kAdvance);

  int count = 0;
  int delayed_task_run_at_count = 0;
  RepostingTask(ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType(),
                1000, &count);
  ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(DelayedTask, base::Unretained(&count),
                     base::Unretained(&delayed_task_run_at_count)),
      base::Milliseconds(10));

  vtc->GrantVirtualTimeBudget(
      base::Milliseconds(1000),
      base::BindOnce(&VirtualTimeController::SetVirtualTimePolicy,
                     base::Unretained(vtc), VirtualTimePolicy::kPause));

  task_environment_.RunUntilIdle();

  // Two delayed tasks with a run of 100 tasks, plus initial call.
  EXPECT_EQ(201, count);
  EXPECT_EQ(102, delayed_task_run_at_count);
}

TEST_F(PageSchedulerImplTestWithVirtualTime,
       MaxVirtualTimeTaskStarvationCountOneHundredNestedMessageLoop) {
  VirtualTimeController* vtc = page_scheduler_->GetVirtualTimeController();
  vtc->EnableVirtualTime(base::Time());
  vtc->SetMaxVirtualTimeTaskStarvationCount(100);
  vtc->SetVirtualTimePolicy(VirtualTimePolicy::kAdvance);

  FakeTask fake_task;
  fake_task.set_enqueue_order(
      base::sequence_manager::EnqueueOrder::FromIntForTesting(42));
  const base::TimeTicks start =
      task_environment_.GetMainThreadScheduler()->NowTicks();
  task_environment_.GetMainThreadScheduler()->OnTaskStarted(
      nullptr, fake_task, FakeTaskTiming(start, base::TimeTicks()));
  task_environment_.GetMainThreadScheduler()
      ->GetSchedulerHelperForTesting()
      ->OnBeginNestedRunLoop();

  int count = 0;
  int delayed_task_run_at_count = 0;
  RepostingTask(ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType(),
                1000, &count);
  ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(DelayedTask, base::Unretained(&count),
                     base::Unretained(&delayed_task_run_at_count)),
      base::Milliseconds(10));

  vtc->GrantVirtualTimeBudget(
      base::Milliseconds(1000),
      base::BindOnce(&VirtualTimeController::SetVirtualTimePolicy,
                     base::Unretained(vtc), VirtualTimePolicy::kPause));

  task_environment_.RunUntilIdle();

  EXPECT_EQ(1000, count);
  EXPECT_EQ(1000, delayed_task_run_at_count);
}

TEST_F(PageSchedulerImplTestWithVirtualTime,
       MaxVirtualTimeTaskStarvationCountZero) {
  VirtualTimeController* vtc = page_scheduler_->GetVirtualTimeController();
  vtc->EnableVirtualTime(base::Time());
  vtc->SetMaxVirtualTimeTaskStarvationCount(0);
  vtc->SetVirtualTimePolicy(VirtualTimePolicy::kAdvance);

  int count = 0;
  int delayed_task_run_at_count = 0;
  RepostingTask(ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType(),
                1000, &count);
  ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(DelayedTask, base::Unretained(&count),
                     base::Unretained(&delayed_task_run_at_count)),
      base::Milliseconds(10));

  vtc->GrantVirtualTimeBudget(
      base::Milliseconds(1000),
      base::BindOnce(&VirtualTimeController::SetVirtualTimePolicy,
                     base::Unretained(vtc), VirtualTimePolicy::kPause));

  task_environment_.RunUntilIdle();

  EXPECT_EQ(1000, count);
  // If the initial count had been higher, the delayed task could have been
  // arbitrarily delayed.
  EXPECT_EQ(1000, delayed_task_run_at_count);
}

namespace {

void ExpensiveTestTask(base::test::TaskEnvironment* clock,
                       Vector<base::TimeTicks>* run_times) {
  run_times->push_back(clock->NowTicks());
  clock->AdvanceClock(base::Milliseconds(250));
}

void InitializeTrialParams() {
  base::FieldTrialParams params = {{"cpu_budget", "0.01"},
                                   {"max_budget", "0.0"},
                                   {"initial_budget", "0.0"},
                                   {"max_delay", "0.0"}};
  const char kParamName[] = "ExpensiveBackgroundTimerThrottling";
  const char kGroupName[] = "Enabled";
  EXPECT_TRUE(base::AssociateFieldTrialParams(kParamName, kGroupName, params));
  EXPECT_TRUE(base::FieldTrialList::CreateFieldTrial(kParamName, kGroupName));

  base::FieldTrialParams actual_params;
  base::GetFieldTrialParams(kParamName, &actual_params);
  EXPECT_EQ(actual_params, params);
}

}  // namespace

TEST_F(PageSchedulerImplTestWithMockTime, BackgroundTimerThrottling) {
  InitializeTrialParams();
  page_scheduler_ =
      CreatePageScheduler(nullptr, task_environment_.GetMainThreadScheduler(),
                          *agent_group_scheduler_);
  EXPECT_FALSE(page_scheduler_->IsCPUTimeThrottled());

  Vector<base::TimeTicks> run_times;
  frame_scheduler_ = CreateFrameScheduler(page_scheduler_.get(), nullptr,
                                          /*is_in_embedded_frame_tree=*/false,
                                          FrameScheduler::FrameType::kSubframe);
  page_scheduler_->SetPageVisible(true);
  EXPECT_FALSE(page_scheduler_->IsCPUTimeThrottled());

  FastForwardTo(start_time_ + base::Milliseconds(2500));

  ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&ExpensiveTestTask, &task_environment_, &run_times),
      base::Milliseconds(1));
  ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&ExpensiveTestTask, &task_environment_, &run_times),
      base::Milliseconds(1));

  FastForwardTo(start_time_ + base::Milliseconds(3500));

  // Check that these tasks are aligned, but are not subject to budget-based
  // throttling.
  EXPECT_THAT(run_times, ElementsAre(start_time_ + base::Milliseconds(2501),
                                     start_time_ + base::Milliseconds(2751)));
  run_times.clear();

  page_scheduler_->SetPageVisible(false);
  EXPECT_FALSE(page_scheduler_->IsCPUTimeThrottled());

  // Ensure that the page is fully throttled.
  FastForwardTo(start_time_ + base::Seconds(15));
  EXPECT_TRUE(page_scheduler_->IsCPUTimeThrottled());

  ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&ExpensiveTestTask, &task_environment_, &run_times),
      base::Microseconds(1));
  ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&ExpensiveTestTask, &task_environment_, &run_times),
      base::Microseconds(1));

  task_environment_.FastForwardUntilNoTasksRemain();

  // Check that tasks are aligned and throttled.
  EXPECT_THAT(run_times, ElementsAre(start_time_ + base::Seconds(16),
                                     start_time_ + base::Seconds(25)));

  base::FieldTrialParamAssociator::GetInstance()->ClearAllParamsForTesting();
}

TEST_F(PageSchedulerImplTestWithMockTime,
       OpenWebSocketExemptsFromBudgetThrottling) {
  // Disabling StopInBackground (Android only) makes this easier to test as
  // WebSockets are not exempt from background freezing.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(blink::features::kStopInBackground);
  InitializeTrialParams();
  std::unique_ptr<PageSchedulerImpl> page_scheduler =
      CreatePageScheduler(nullptr, task_environment_.GetMainThreadScheduler(),
                          *agent_group_scheduler_);

  Vector<base::TimeTicks> run_times;

  std::unique_ptr<FrameSchedulerImpl> frame_scheduler1 =
      CreateFrameScheduler(page_scheduler.get(), nullptr,
                           /*is_in_embedded_frame_tree=*/false,
                           FrameScheduler::FrameType::kSubframe);
  std::unique_ptr<FrameSchedulerImpl> frame_scheduler2 =
      CreateFrameScheduler(page_scheduler.get(), nullptr,
                           /*is_in_embedded_frame_tree=*/false,
                           FrameScheduler::FrameType::kSubframe);

  page_scheduler->SetPageVisible(false);

  // Wait for 20s to avoid initial throttling delay.
  FastForwardTo(start_time_ + base::Milliseconds(20500));

  for (size_t i = 0; i < 3; ++i) {
    ThrottleableTaskQueueForScheduler(frame_scheduler1.get())
        ->GetTaskRunnerWithDefaultTaskType()
        ->PostDelayedTask(
            FROM_HERE,
            base::BindOnce(&ExpensiveTestTask, &task_environment_, &run_times),
            base::Milliseconds(1));
  }

  FastForwardTo(start_time_ + base::Milliseconds(55500));

  // Check that tasks are throttled.
  EXPECT_THAT(run_times, ElementsAre(start_time_ + base::Seconds(21),
                                     start_time_ + base::Seconds(25),
                                     start_time_ + base::Seconds(50)));
  run_times.clear();

  FrameScheduler::SchedulingAffectingFeatureHandle websocket_feature =
      frame_scheduler1->RegisterFeature(
          SchedulingPolicy::Feature::kWebSocket,
          {SchedulingPolicy::DisableAggressiveThrottling()});

  for (size_t i = 0; i < 3; ++i) {
    ThrottleableTaskQueueForScheduler(frame_scheduler1.get())
        ->GetTaskRunnerWithDefaultTaskType()
        ->PostDelayedTask(
            FROM_HERE,
            base::BindOnce(&ExpensiveTestTask, &task_environment_, &run_times),
            base::Milliseconds(1));
  }

  FastForwardTo(start_time_ + base::Milliseconds(58500));

  // Check that the timer task queue from the first frame is aligned,
  // but not throttled.
  EXPECT_THAT(run_times, ElementsAre(start_time_ + base::Milliseconds(56000),
                                     start_time_ + base::Milliseconds(56250),
                                     start_time_ + base::Milliseconds(56500)));
  run_times.clear();

  for (size_t i = 0; i < 3; ++i) {
    ThrottleableTaskQueueForScheduler(frame_scheduler2.get())
        ->GetTaskRunnerWithDefaultTaskType()
        ->PostDelayedTask(
            FROM_HERE,
            base::BindOnce(&ExpensiveTestTask, &task_environment_, &run_times),
            base::Milliseconds(1));
  }

  FastForwardTo(start_time_ + base::Milliseconds(59500));

  // Check that the second frame scheduler becomes unthrottled.
  EXPECT_THAT(run_times, ElementsAre(start_time_ + base::Milliseconds(59000),
                                     start_time_ + base::Milliseconds(59250),
                                     start_time_ + base::Milliseconds(59500)));
  run_times.clear();

  websocket_feature.reset();

  // Wait for 10s to enable throttling back.
  FastForwardTo(start_time_ + base::Milliseconds(70500));

  for (size_t i = 0; i < 3; ++i) {
    ThrottleableTaskQueueForScheduler(frame_scheduler1.get())
        ->GetTaskRunnerWithDefaultTaskType()
        ->PostDelayedTask(
            FROM_HERE,
            base::BindOnce(&ExpensiveTestTask, &task_environment_, &run_times),
            base::Milliseconds(1));
  }

  task_environment_.FastForwardUntilNoTasksRemain();

  // WebSocket is closed, budget-based throttling now applies.
  EXPECT_THAT(run_times, ElementsAre(start_time_ + base::Milliseconds(84500),
                                     start_time_ + base::Milliseconds(109500),
                                     start_time_ + base::Milliseconds(134500)));

  base::FieldTrialParamAssociator::GetInstance()->ClearAllParamsForTesting();
}

// Verify that freezing a page prevents tasks in its task queues from running.
// Then, verify that making the page visible unfreezes it and allows tasks in
// its task queues to run.
TEST_F(PageSchedulerImplTestWithMockTime, PageFreezeAndSetVisible) {
  TestFreeze(true);
}

// Same as before, but unfreeze the page explicitly instead of making it
// visible.
TEST_F(PageSchedulerImplTestWithMockTime, PageFreezeAndUnfreeze) {
  TestFreeze(false);
}

TEST_F(PageSchedulerImplTestWithMockTime, AudioState) {
  page_scheduler_->AudioStateChanged(true);
  EXPECT_TRUE(page_scheduler_->IsAudioPlaying());

  page_scheduler_->AudioStateChanged(false);
  // We are audible for a certain period after raw signal disappearing.
  EXPECT_TRUE(page_scheduler_->IsAudioPlaying());

  task_environment_.FastForwardBy(recent_audio_delay() / 2);

  page_scheduler_->AudioStateChanged(false);
  // We are still audible. A new call to AudioStateChanged shouldn't change
  // anything.
  EXPECT_TRUE(page_scheduler_->IsAudioPlaying());

  task_environment_.FastForwardBy(recent_audio_delay() / 2);

  // Audio is finally silent.
  EXPECT_FALSE(page_scheduler_->IsAudioPlaying());
}

TEST_F(PageSchedulerImplTestWithMockTime,
       PageSchedulerDestroyedWhileAudioChangePending) {
  page_scheduler_->AudioStateChanged(true);
  EXPECT_TRUE(page_scheduler_->IsAudioPlaying());
  page_scheduler_->AudioStateChanged(false);

  page_scheduler_.reset();

  task_environment_.FastForwardUntilNoTasksRemain();
}

TEST_F(PageSchedulerImplTestWithMockTime, AudiblePagesAreNotThrottled) {
  page_scheduler_->SetPageVisible(false);
  EXPECT_TRUE(ThrottleableTaskQueue()->IsThrottled());

  // No throttling when the page is audible.
  page_scheduler_->AudioStateChanged(true);
  EXPECT_FALSE(ThrottleableTaskQueue()->IsThrottled());

  // No throttling for some time after audio signal disappears.
  page_scheduler_->AudioStateChanged(false);
  EXPECT_FALSE(ThrottleableTaskQueue()->IsThrottled());

  // Eventually throttling is reenabled again.
  task_environment_.FastForwardUntilNoTasksRemain();
  EXPECT_TRUE(ThrottleableTaskQueue()->IsThrottled());
}

// Regression test for crbug.com/1431695. Test freezing and state changes work
// correctly if the OnAudioSilent timer fires after the page is frozen.
TEST_F(PageSchedulerImplTestWithMockTime, FreezingRecentlyAudiblePage) {
  page_scheduler_->AudioStateChanged(true);
  EXPECT_TRUE(page_scheduler_->IsAudioPlaying());

  page_scheduler_->AudioStateChanged(false);
  // The page is audible for a certain period after raw signal disappearing.
  EXPECT_TRUE(page_scheduler_->IsAudioPlaying());

  page_scheduler_->SetPageVisible(false);
  // Freeze the page from the external entrypoint. This should transition the
  // page to silent and frozen.
  page_scheduler_->SetPageFrozen(true);
  EXPECT_FALSE(page_scheduler_->IsAudioPlaying());
  EXPECT_TRUE(page_scheduler_->IsFrozen());

  // Fast-forwarding past the recent audio delay should not affect the state.
  task_environment_.FastForwardBy(recent_audio_delay() +
                                  base::Milliseconds(10));
  EXPECT_FALSE(page_scheduler_->IsAudioPlaying());
  EXPECT_TRUE(page_scheduler_->IsFrozen());
}

// Regression test for crbug.com/1431695. Test freezing and state changes work
// correctly if the AudioStateChanged notification occurs after the page is
// frozen.
TEST_F(PageSchedulerImplTestWithMockTime, FreezingAudiblePage) {
  page_scheduler_->AudioStateChanged(true);
  EXPECT_TRUE(page_scheduler_->IsAudioPlaying());

  page_scheduler_->SetPageVisible(false);
  page_scheduler_->SetPageFrozen(true);
  EXPECT_TRUE(page_scheduler_->IsFrozen());

  EXPECT_TRUE(page_scheduler_->IsAudioPlaying());
  page_scheduler_->AudioStateChanged(false);
  // The page should become silent immediately.
  EXPECT_FALSE(page_scheduler_->IsAudioPlaying());
  // And the page should still be frozen.
  EXPECT_TRUE(page_scheduler_->IsFrozen());

  // Fast-forwarding past the recent audio delay should not affect the state.
  task_environment_.FastForwardBy(recent_audio_delay() +
                                  base::Milliseconds(10));
  EXPECT_FALSE(page_scheduler_->IsAudioPlaying());
  EXPECT_TRUE(page_scheduler_->IsFrozen());
}

TEST_F(PageSchedulerImplTestWithMockTime,
       BudgetBasedThrottlingForPageScheduler) {
  page_scheduler_->SetPageVisible(false);
}

TEST_F(PageSchedulerImplTestWithMockTime, TestPageBackgroundedTimerSuspension) {
  int counter = 0;
  ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostTask(
      FROM_HERE, base::BindOnce(&IncrementCounter, base::Unretained(&counter)));
  ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostTask(
      FROM_HERE, base::BindOnce(&IncrementCounter, base::Unretained(&counter)));

  // The background signal will not immediately suspend the timer queue.
  page_scheduler_->SetPageVisible(false);
  task_environment_.FastForwardBy(base::Milliseconds(1100));
  EXPECT_FALSE(page_scheduler_->IsFrozen());
  EXPECT_EQ(2, counter);

  counter = 0;
  ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostTask(
      FROM_HERE, base::BindOnce(&IncrementCounter, base::Unretained(&counter)));
  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_FALSE(page_scheduler_->IsFrozen());
  EXPECT_EQ(1, counter);

  // Advance the time until after the scheduled timer queue suspension.
  counter = 0;
  task_environment_.FastForwardBy(delay_for_background_tab_freezing() +
                                  base::Milliseconds(10));
  EXPECT_TRUE(page_scheduler_->IsFrozen());
  EXPECT_EQ(0, counter);

  // Timer tasks should be paused until the page becomes visible.
  ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostTask(
      FROM_HERE, base::BindOnce(&IncrementCounter, base::Unretained(&counter)));
  ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostTask(
      FROM_HERE, base::BindOnce(&IncrementCounter, base::Unretained(&counter)));
  UnpausableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostTask(
      FROM_HERE, base::BindOnce(&IncrementCounter, base::Unretained(&counter)));
  task_environment_.FastForwardBy(base::Seconds(10));
  EXPECT_EQ(1, counter);

  counter = 0;
  page_scheduler_->SetPageVisible(true);
  EXPECT_FALSE(page_scheduler_->IsFrozen());
  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_EQ(2, counter);

  // Subsequent timer tasks should fire as usual.
  counter = 0;
  ThrottleableTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostTask(
      FROM_HERE, base::BindOnce(&IncrementCounter, base::Unretained(&counter)));
  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_EQ(1, counter);
}

TEST_F(PageSchedulerImplTestWithMockTime, PageFrozenOnlyWhileAudioSilent) {
  page_scheduler_->AudioStateChanged(true);
  page_scheduler_->SetPageVisible(false);
  EXPECT_TRUE(page_scheduler_->IsAudioPlaying());
  EXPECT_FALSE(page_scheduler_->IsFrozen());

  page_scheduler_->AudioStateChanged(false);
  // We are audible for a certain period after raw signal disappearing. The page
  // should not be eligible to freeze until after this delay.
  EXPECT_TRUE(page_scheduler_->IsAudioPlaying());
  EXPECT_FALSE(page_scheduler_->IsFrozen());

  task_environment_.FastForwardBy(recent_audio_delay());
  // Audio is finally silent. The page should be eligible for freezing.
  EXPECT_FALSE(page_scheduler_->IsAudioPlaying());
  EXPECT_FALSE(page_scheduler_->IsFrozen());
  task_environment_.FastForwardBy(delay_for_background_tab_freezing() -
                                  kEpsilon);
  EXPECT_FALSE(page_scheduler_->IsFrozen());
  task_environment_.FastForwardBy(kEpsilon);
  EXPECT_TRUE(page_scheduler_->IsFrozen());

  // Page should unfreeze if audio starts playing.
  page_scheduler_->AudioStateChanged(true);
  EXPECT_FALSE(page_scheduler_->IsFrozen());
}

TEST_F(PageSchedulerImplTestWithMockTime, PageFrozenOnlyWhileNotVisible) {
  page_scheduler_->SetPageVisible(true);
  EXPECT_FALSE(page_scheduler_->IsFrozen());

  // Page should freeze after delay.
  page_scheduler_->SetPageVisible(false);
  task_environment_.FastForwardBy(delay_for_background_tab_freezing() -
                                  kEpsilon);
  EXPECT_FALSE(page_scheduler_->IsFrozen());
  task_environment_.FastForwardBy(kEpsilon);
  EXPECT_TRUE(page_scheduler_->IsFrozen());

  // Page should unfreeze when it becomes visible.
  page_scheduler_->SetPageVisible(true);
  EXPECT_FALSE(page_scheduler_->IsFrozen());

  // If the page becomes visible before the freezing delay expires, it should
  // not freeze after the delay elapses.
  page_scheduler_->SetPageVisible(false);
  task_environment_.FastForwardBy(delay_for_background_tab_freezing() -
                                  kEpsilon);
  EXPECT_FALSE(page_scheduler_->IsFrozen());
  page_scheduler_->SetPageVisible(true);
  task_environment_.FastForwardBy(delay_for_background_tab_freezing() +
                                  kEpsilon);
  EXPECT_FALSE(page_scheduler_->IsFrozen());
}

TEST_F(PageSchedulerImplTestWithMockTime,
       FreezeTimerNotifiesTaskTimeObservers) {
  class FreezeTaskTimeObserver
      : public base::sequence_manager::TaskTimeObserver {
   public:
    explicit FreezeTaskTimeObserver(MainThreadSchedulerImpl* scheduler)
        : scheduler_(scheduler) {}
    ~FreezeTaskTimeObserver() override { Unregister(); }

    void Register() {
      ASSERT_FALSE(is_registered_);
      scheduler_->AddTaskTimeObserver(this);
      is_registered_ = true;
    }

    void Unregister() {
      if (is_registered_) {
        scheduler_->RemoveTaskTimeObserver(this);
        is_registered_ = false;
      }
    }

    void WillProcessTask(base::TimeTicks start_time) override {
      will_process_task_called_ = true;
    }

    void DidProcessTask(base::TimeTicks start_time,
                        base::TimeTicks end_time,
                        base::TimeTicks desired_execution_time) override {
      did_process_task_called_ = true;
      Unregister();
    }

    bool WillProcessTaskCalled() const { return will_process_task_called_; }
    bool DidProcessTaskCalled() const { return did_process_task_called_; }

   private:
    raw_ptr<MainThreadSchedulerImpl> scheduler_;
    bool is_registered_ = false;
    bool will_process_task_called_ = false;
    bool did_process_task_called_ = false;
  };

  ASSERT_TRUE(base::FeatureList::IsEnabled(blink::features::kStopInBackground));
  FreezeTaskTimeObserver observer(task_environment_.GetMainThreadScheduler());
  page_scheduler_delegate_->SetOnSetPageFrozenCallback(base::BindRepeating(
      [](FreezeTaskTimeObserver* observer, bool is_frozen) {
        if (is_frozen) {
          observer->Register();
        }
      },
      base::Unretained(&observer)));

  page_scheduler_->SetPageVisible(false);
  task_environment_.FastForwardBy(delay_for_background_tab_freezing() +
                                  kEpsilon);
  // Reset the delegate callback before `observer` goes out of scope.
  page_scheduler_delegate_->SetOnSetPageFrozenCallback(base::NullCallback());
  ASSERT_TRUE(page_scheduler_->IsFrozen());

  // DidProcessTask should have been called at the end of the freeze timer task.
  EXPECT_TRUE(observer.DidProcessTaskCalled());

  // Subsequent normal tasks must not observe a stale observer registered during
  // freezing.
  agent_group_scheduler_->DefaultTaskRunner()->PostTask(FROM_HERE,
                                                        base::DoNothing());
  task_environment_.FastForwardUntilNoTasksRemain();

  EXPECT_FALSE(observer.WillProcessTaskCalled());
}

TEST_F(PageSchedulerImplTestWithMockTime,
       IsWaitingForMainFrameContentfulPaintPresentation) {
  EXPECT_FALSE(
      page_scheduler_->IsWaitingForMainFrameContentfulPaintPresentation());

  std::unique_ptr<FrameSchedulerImpl> subframe_scheduler = CreateFrameScheduler(
      page_scheduler_.get(), nullptr, /*is_in_embedded_frame_tree=*/false,
      FrameScheduler::FrameType::kSubframe);
  subframe_scheduler->DidCommitProvisionalLoad(
      /*is_web_history_inert_commit=*/false,
      FrameScheduler::NavigationType::kOther);

  EXPECT_FALSE(
      page_scheduler_->IsWaitingForMainFrameContentfulPaintPresentation());

  std::unique_ptr<FrameSchedulerImpl> embedded_main_frame_scheduler =
      CreateFrameScheduler(page_scheduler_.get(), nullptr,
                           /*is_in_embedded_frame_tree=*/true,
                           FrameScheduler::FrameType::kMainFrame);
  embedded_main_frame_scheduler->DidCommitProvisionalLoad(
      /*is_web_history_inert_commit=*/false,
      FrameScheduler::NavigationType::kOther);

  EXPECT_FALSE(
      page_scheduler_->IsWaitingForMainFrameContentfulPaintPresentation());

  std::unique_ptr<FrameSchedulerImpl> main_frame_scheduler =
      CreateFrameScheduler(page_scheduler_.get(), nullptr,
                           /*is_in_embedded_frame_tree=*/false,
                           FrameScheduler::FrameType::kMainFrame);
  main_frame_scheduler->DidCommitProvisionalLoad(
      /*is_web_history_inert_commit=*/false,
      FrameScheduler::NavigationType::kOther);

  EXPECT_TRUE(
      page_scheduler_->IsWaitingForMainFrameContentfulPaintPresentation());

  main_frame_scheduler->OnFirstContentfulPaintPresentationInMainFrame();

  EXPECT_FALSE(
      page_scheduler_->IsWaitingForMainFrameContentfulPaintPresentation());
}

}  // namespace page_scheduler_impl_unittest
}  // namespace scheduler
}  // namespace blink
