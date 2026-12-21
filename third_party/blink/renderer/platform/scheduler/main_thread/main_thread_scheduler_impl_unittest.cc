// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/scheduler/main_thread/main_thread_scheduler_impl.h"

#include <atomic>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ptr_util.h"
#include "base/metrics/field_trial_params.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/synchronization/lock.h"
#include "base/task/common/task_annotator.h"
#include "base/task/sequence_manager/test/fake_task.h"
#include "base/task/sequence_manager/test/sequence_manager_for_test.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/simple_test_tick_clock.h"
#include "base/test/test_mock_time_task_runner.h"
#include "base/threading/platform_thread.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "cc/base/features.h"
#include "components/performance_manager/scenario_api/performance_scenario_observer.h"
#include "components/performance_manager/scenario_api/performance_scenario_test_support.h"
#include "components/performance_manager/scenario_api/performance_scenarios.h"
#include "components/viz/common/frame_sinks/begin_frame_args.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_mouse_wheel_event.h"
#include "third_party/blink/public/common/input/web_touch_event.h"
#include "third_party/blink/public/common/page/launching_process_state.h"
#include "third_party/blink/public/platform/web_input_event_result.h"
#include "third_party/blink/renderer/platform/scheduler/common/auto_advancing_virtual_time_domain.h"
#include "third_party/blink/renderer/platform/scheduler/common/features.h"
#include "third_party/blink/renderer/platform/scheduler/common/idle_helper.h"
#include "third_party/blink/renderer/platform/scheduler/common/task_priority.h"
#include "third_party/blink/renderer/platform/scheduler/common/throttling/budget_pool.h"
#include "third_party/blink/renderer/platform/scheduler/main_thread/find_in_page_budget_pool_controller.h"
#include "third_party/blink/renderer/platform/scheduler/main_thread/frame_scheduler_impl.h"
#include "third_party/blink/renderer/platform/scheduler/main_thread/frame_task_queue_controller.h"
#include "third_party/blink/renderer/platform/scheduler/main_thread/main_thread_scheduler_impl.h"
#include "third_party/blink/renderer/platform/scheduler/main_thread/use_case.h"
#include "third_party/blink/renderer/platform/scheduler/public/frame_scheduler.h"
#include "third_party/blink/renderer/platform/scheduler/public/web_scheduling_priority.h"
#include "third_party/blink/renderer/platform/scheduler/public/web_scheduling_queue_type.h"
#include "third_party/blink/renderer/platform/scheduler/public/web_scheduling_task_queue.h"
#include "third_party/blink/renderer/platform/scheduler/test/recording_task_time_observer.h"
#include "third_party/blink/renderer/platform/scheduler/test/task_environment.h"
#include "third_party/blink/renderer/platform/scheduler/test/web_scheduling_test_helper.h"
#include "v8/include/v8.h"

#if BUILDFLAG(IS_ANDROID)
#include <sched.h>

#include "base/system/sys_info.h"
#endif

using base::sequence_manager::TaskQueue;

namespace blink {
namespace scheduler {
// To avoid symbol collisions in jumbo builds.
namespace main_thread_scheduler_impl_unittest {

namespace {
using ::base::Feature;
using ::base::sequence_manager::FakeTask;
using ::base::sequence_manager::FakeTaskTiming;
using blink::WebInputEvent;
using ::testing::InSequence;
using ::testing::Mock;
using ::testing::NiceMock;
using ::testing::NotNull;
using ::testing::Return;
using ::testing::ReturnRef;
using InputEventState = WidgetScheduler::InputEventState;

// This is a wrapper around MainThreadSchedulerImpl::CreatePageScheduler, that
// returns the PageScheduler as a PageSchedulerImpl.
std::unique_ptr<PageSchedulerImpl> CreatePageScheduler(
    PageScheduler::Delegate* page_scheduler_delegate,
    ThreadSchedulerBase* scheduler,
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

class MockFrameDelegate : public FrameScheduler::Delegate {
 public:
  MockFrameDelegate() {
    ON_CALL(*this, GetAgentClusterId)
        .WillByDefault(ReturnRef(agent_cluster_id_));
  }

  MOCK_METHOD(const base::UnguessableToken&,
              GetAgentClusterId,
              (),
              (const, override));
  MOCK_METHOD(void, UpdateTaskTime, (base::TimeDelta));
  MOCK_METHOD(void, UpdateActiveSchedulerTrackedFeatures, (uint64_t));

 private:
  base::UnguessableToken agent_cluster_id_ = base::UnguessableToken::Create();
};

class MockWidgetSchedulerDelegate : public WidgetScheduler::Delegate {
 public:
  MockWidgetSchedulerDelegate() = default;
  ~MockWidgetSchedulerDelegate() override = default;

  MOCK_METHOD(void, RequestBeginMainFrameNotExpected, (bool));
  MOCK_METHOD(bool, AreMainFramesPausedOrDeferred, (), (const, override));
};

}  // namespace

class FakeInputEvent : public blink::WebInputEvent {
 public:
  explicit FakeInputEvent(blink::WebInputEvent::Type event_type,
                          int modifiers = WebInputEvent::kNoModifiers)
      : WebInputEvent(event_type,
                      blink::WebInputEvent::Type::kTypeFirst,
                      blink::WebInputEvent::Type::kTypeLast,
                      modifiers,
                      WebInputEvent::GetStaticTimeStampForTests()) {}

  std::unique_ptr<WebInputEvent> Clone() const override {
    return std::make_unique<FakeInputEvent>(*this);
  }

  bool CanCoalesce(const blink::WebInputEvent& event) const override {
    return false;
  }

  void Coalesce(const WebInputEvent& event) override { NOTREACHED(); }
};

class FakeTouchEvent : public blink::WebTouchEvent {
 public:
  explicit FakeTouchEvent(blink::WebInputEvent::Type event_type,
                          DispatchType dispatch_type =
                              blink::WebInputEvent::DispatchType::kBlocking)
      : WebTouchEvent(event_type,
                      WebInputEvent::kNoModifiers,
                      WebInputEvent::GetStaticTimeStampForTests()) {
    this->dispatch_type = dispatch_type;
  }
};

class FakeMouseWheelEvent : public blink::WebMouseWheelEvent {
 public:
  explicit FakeMouseWheelEvent(
      blink::WebInputEvent::Type event_type,
      DispatchType dispatch_type =
          blink::WebInputEvent::DispatchType::kBlocking)
      : WebMouseWheelEvent(event_type,
                           WebInputEvent::kNoModifiers,
                           WebInputEvent::GetStaticTimeStampForTests()) {
    this->dispatch_type = dispatch_type;
  }
};

void AppendToVectorTestTask(Vector<String>* vector, String value) {
  vector->push_back(value);
}

void AppendToVectorIdleTestTask(Vector<String>* vector,
                                String value,
                                base::TimeTicks deadline) {
  AppendToVectorTestTask(vector, value);
}

void NullTask() {}

void AppendToVectorReentrantTask(base::SingleThreadTaskRunner* task_runner,
                                 Vector<int>* vector,
                                 int* reentrant_count,
                                 int max_reentrant_count) {
  vector->push_back((*reentrant_count)++);
  if (*reentrant_count < max_reentrant_count) {
    task_runner->PostTask(FROM_HERE,
                          base::BindOnce(AppendToVectorReentrantTask,
                                         base::Unretained(task_runner), vector,
                                         reentrant_count, max_reentrant_count));
  }
}

void IdleTestTask(int* run_count,
                  base::TimeTicks* deadline_out,
                  base::TimeTicks deadline) {
  (*run_count)++;
  *deadline_out = deadline;
}

int g_max_idle_task_reposts = 2;

void RepostingIdleTestTask(SingleThreadIdleTaskRunner* idle_task_runner,
                           int* run_count,
                           base::TimeTicks deadline) {
  if ((*run_count + 1) < g_max_idle_task_reposts) {
    idle_task_runner->PostIdleTask(
        FROM_HERE,
        base::BindOnce(&RepostingIdleTestTask,
                       base::Unretained(idle_task_runner), run_count));
  }
  (*run_count)++;
}

void RepostingUpdateClockIdleTestTask(
    SingleThreadIdleTaskRunner* idle_task_runner,
    int* run_count,
    base::test::TaskEnvironment* env,
    base::TimeDelta advance_time,
    Vector<base::TimeTicks>* deadlines,
    base::TimeTicks deadline) {
  if ((*run_count + 1) < g_max_idle_task_reposts) {
    idle_task_runner->PostIdleTask(
        FROM_HERE, base::BindOnce(&RepostingUpdateClockIdleTestTask,
                                  base::Unretained(idle_task_runner), run_count,
                                  env, advance_time, deadlines));
  }
  deadlines->push_back(deadline);
  (*run_count)++;
  env->AdvanceClock(advance_time);
}

void WillBeginFrameIdleTask(MainThreadSchedulerImpl* scheduler,
                            uint64_t sequence_number,
                            const base::TickClock* clock,
                            base::TimeTicks deadline) {
  scheduler->WillBeginFrame(viz::BeginFrameArgs::Create(
      BEGINFRAME_FROM_HERE, 0, sequence_number, clock->NowTicks(),
      base::TimeTicks(), base::Milliseconds(1000),
      viz::BeginFrameArgs::NORMAL));
}

void UpdateClockToDeadlineIdleTestTask(base::test::TaskEnvironment* env,
                                       int* run_count,
                                       base::TimeTicks deadline) {
  env->AdvanceClock(deadline - base::TimeTicks::Now());
  (*run_count)++;
}

void PostingYieldingTestTask(MainThreadSchedulerImpl* scheduler,
                             base::SingleThreadTaskRunner* task_runner,
                             bool simulate_input,
                             bool* should_yield_before,
                             bool* should_yield_after) {
  *should_yield_before = scheduler->ShouldYieldForHighPriorityWork();
  task_runner->PostTask(FROM_HERE, base::BindOnce(NullTask));
  if (simulate_input) {
    scheduler->DidHandleInputEventOnCompositorThread(
        FakeInputEvent(blink::WebInputEvent::Type::kTouchMove),
        InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);
  }
  *should_yield_after = scheduler->ShouldYieldForHighPriorityWork();
}

enum class SimulateInputType {
  kNone,
  kTouchStart,
  kTouchEnd,
  kGestureScrollBegin,
  kGestureScrollEnd
};

class MockPageSchedulerImpl : public PageSchedulerImpl {
 public:
  explicit MockPageSchedulerImpl(MainThreadSchedulerImpl* main_thread_scheduler,
                                 AgentGroupSchedulerImpl& agent_group_scheduler)
      : PageSchedulerImpl(nullptr, agent_group_scheduler) {
    ON_CALL(*this, IsWaitingForMainFrameContentfulPaint)
        .WillByDefault(Return(false));
    ON_CALL(*this, IsWaitingForMainFrameContentfulPaintPresentation)
        .WillByDefault(Return(false));
    ON_CALL(*this, IsWaitingForMainFrameMeaningfulPaint)
        .WillByDefault(Return(false));
    ON_CALL(*this, IsOrdinary).WillByDefault(Return(true));

    // This would normally be called by
    // MainThreadSchedulerImpl::CreatePageScheduler.
    main_thread_scheduler->AddPageScheduler(this);
  }
  MockPageSchedulerImpl(const MockPageSchedulerImpl&) = delete;
  MockPageSchedulerImpl& operator=(const MockPageSchedulerImpl&) = delete;
  ~MockPageSchedulerImpl() override = default;

  MOCK_METHOD(bool, RequestBeginMainFrameNotExpected, (bool));
  MOCK_METHOD(bool, IsWaitingForMainFrameContentfulPaint, (), (const));
  MOCK_METHOD(bool,
              IsWaitingForMainFrameContentfulPaintPresentation,
              (),
              (const));
  MOCK_METHOD(bool, IsWaitingForMainFrameMeaningfulPaint, (), (const));
  MOCK_METHOD(bool, IsOrdinary, (), (const));
};

class MainThreadSchedulerImplForTest : public MainThreadSchedulerImpl {
 public:
  using MainThreadSchedulerImpl::ControlTaskQueue;
  using MainThreadSchedulerImpl::DefaultTaskQueue;
  using MainThreadSchedulerImpl::OnPendingTasksChanged;
  using MainThreadSchedulerImpl::V8TaskQueue;

  explicit MainThreadSchedulerImplForTest(
      base::sequence_manager::SequenceManager* manager)
      : MainThreadSchedulerImpl(manager), update_policy_count_(0) {}

  void UpdatePolicyLocked(UpdateType update_type) override
      EXCLUSIVE_LOCKS_REQUIRED(any_thread_lock_) {
    update_policy_count_++;
    MainThreadSchedulerImpl::UpdatePolicyLocked(update_type);

    String use_case =
        UseCaseToString(main_thread_only().current_use_case).value;
    if (main_thread_only().blocking_input_expected_soon) {
      use_cases_.push_back((use_case ? use_case : "none") +
                           " blocking input expected");
    } else {
      use_cases_.push_back(use_case);
    }
  }

  void EnsureUrgentPolicyUpdatePostedOnMainThread() {
    base::AutoLock lock(any_thread_lock_);
    MainThreadSchedulerImpl::EnsureUrgentPolicyUpdatePostedOnMainThread(
        FROM_HERE);
  }

  void ScheduleDelayedPolicyUpdate(base::TimeTicks now, base::TimeDelta delay) {
    delayed_update_policy_runner_.SetDeadline(FROM_HERE, delay, now);
  }

  bool BeginMainFrameOnCriticalPath() {
    base::AutoLock lock(any_thread_lock_);
    return any_thread().begin_main_frame_on_critical_path;
  }

  void PerformMicrotaskCheckpoint() override {
    if (on_microtask_checkpoint_)
      std::move(on_microtask_checkpoint_).Run();
  }

  UseCase ComputeCurrentUseCase(base::TimeTicks now,
                                base::TimeDelta* expected_use_case_duration)
      const override EXCLUSIVE_LOCKS_REQUIRED(any_thread_lock_) {
    if (use_case_override_) {
      return use_case_override_.value();
    }
    return MainThreadSchedulerImpl::ComputeCurrentUseCase(
        now, expected_use_case_duration);
  }

  void UpdatePolicyForTesting() { UpdatePolicy(); }
  const MainThreadOnly& main_thread_only_for_testing() const {
    return main_thread_only();
  }

  int update_policy_count_;
  Vector<String> use_cases_;
  base::OnceClosure on_microtask_checkpoint_;
  std::optional<UseCase> use_case_override_;
};

using TaskEnvironmentForMainThreadSchedulerTest =
    test::TaskEnvironmentWithMainThreadSchedulerBase<
        MainThreadSchedulerImplForTest>;

// Lets gtest print human readable Policy values.
::std::ostream& operator<<(::std::ostream& os, const UseCase& use_case) {
  return os << UseCaseToString(use_case);
}

class MainThreadSchedulerImplTest : public testing::Test {
 public:
  MainThreadSchedulerImplTest(
      const std::vector<base::test::FeatureRef>& features_to_enable,
      const std::vector<base::test::FeatureRef>& features_to_disable)
      : feature_list_([&]() {
          base::test::ScopedFeatureList feature_list;
          feature_list.InitWithFeatures(features_to_enable,
                                        features_to_disable);
          return feature_list;
        }()),
        task_environment_(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME,
            base::test::TaskEnvironment::ThreadingMode::MAIN_THREAD_ONLY) {}

  explicit MainThreadSchedulerImplTest(
      std::vector<::base::test::FeatureRefAndParams> features_to_enable)
      : feature_list_([&]() {
          base::test::ScopedFeatureList feature_list;
          feature_list.InitWithFeaturesAndParameters(features_to_enable, {});
          return feature_list;
        }()),
        task_environment_(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME,
            base::test::TaskEnvironment::ThreadingMode::MAIN_THREAD_ONLY) {}

  explicit MainThreadSchedulerImplTest(
      base::test::TaskEnvironment::TimeSource time_source =
          base::test::TaskEnvironment::TimeSource::MOCK_TIME)
      : task_environment_(
            time_source,
            base::test::TaskEnvironment::ThreadingMode::MAIN_THREAD_ONLY) {}

  MainThreadSchedulerImplTest(const MainThreadSchedulerImplTest&) = delete;
  MainThreadSchedulerImplTest& operator=(const MainThreadSchedulerImplTest&) =
      delete;

  ~MainThreadSchedulerImplTest() override = default;

  void SetUp() override {
    Initialize(task_environment_.GetMainThreadScheduler());


    EXPECT_EQ(ForceUpdatePolicyAndGetCurrentUseCase(), UseCase::kNone);
    // Don't count the above policy change.
    scheduler_->update_policy_count_ = 0;
    scheduler_->use_cases_.clear();
    scheduler_->use_case_override_ = std::nullopt;
  }

  void Initialize(MainThreadSchedulerImplForTest* scheduler) {
    scheduler_ = scheduler;

    if (kLaunchingProcessIsBackgrounded) {
      scheduler_->SetRendererBackgrounded(false);
      // Reset the policy count as foregrounding would force an initial update.
      scheduler_->update_policy_count_ = 0;
      scheduler_->use_cases_.clear();
    }

    default_task_runner_ =
        scheduler_->DefaultTaskQueue()->GetTaskRunnerWithDefaultTaskType();
    idle_task_runner_ = scheduler_->IdleTaskRunner();
    v8_task_runner_ =
        scheduler_->V8TaskQueue()->GetTaskRunnerWithDefaultTaskType();

    agent_group_scheduler_ = static_cast<AgentGroupSchedulerImpl*>(
        scheduler_->CreateAgentGroupScheduler());
    compositor_task_runner_ = agent_group_scheduler_->CompositorTaskQueue()
                                  ->GetTaskRunnerWithDefaultTaskType();
    page_scheduler_ = std::make_unique<NiceMock<MockPageSchedulerImpl>>(
        scheduler_, *agent_group_scheduler_);
    agent_group_scheduler_->AddPageSchedulerForTesting(page_scheduler_.get());
    main_frame_scheduler_ =
        CreateFrameScheduler(page_scheduler_.get(), nullptr,
                             /*is_in_embedded_frame_tree=*/false,
                             FrameScheduler::FrameType::kMainFrame);

    widget_scheduler_delegate_ =
        std::make_unique<NiceMock<MockWidgetSchedulerDelegate>>();
    widget_scheduler_ =
        scheduler_->CreateWidgetScheduler(widget_scheduler_delegate_.get());
    input_task_runner_ = widget_scheduler_->InputTaskRunner();

    loading_control_task_runner_ =
        main_frame_scheduler_->FrameTaskQueueControllerForTest()
            ->GetTaskQueue(
                main_frame_scheduler_->LoadingControlTaskQueueTraits())
            ->GetTaskRunnerWithDefaultTaskType();
    throttleable_task_runner_ =
        throttleable_task_queue()->GetTaskRunnerWithDefaultTaskType();
    find_in_page_task_runner_ = main_frame_scheduler_->GetTaskRunner(
        blink::TaskType::kInternalFindInPage);
    prioritised_local_frame_task_runner_ = main_frame_scheduler_->GetTaskRunner(
        blink::TaskType::kInternalHighPriorityLocalFrame);
    render_blocking_task_runner_ = main_frame_scheduler_->GetTaskRunner(
        blink::TaskType::kNetworkingUnfreezableRenderBlockingLoading);
  }

  MainThreadTaskQueue* compositor_task_queue() {
    return agent_group_scheduler_->CompositorTaskQueue().get();
  }

  MainThreadTaskQueue* loading_task_queue() {
    auto queue_traits = FrameSchedulerImpl::LoadingTaskQueueTraits();
    return main_frame_scheduler_->FrameTaskQueueControllerForTest()
        ->GetTaskQueue(queue_traits)
        .get();
  }

  MainThreadTaskQueue* throttleable_task_queue() {
    auto* frame_task_queue_controller =
        main_frame_scheduler_->FrameTaskQueueControllerForTest();
    return frame_task_queue_controller
        ->GetTaskQueue(main_frame_scheduler_->ThrottleableTaskQueueTraits())
        .get();
  }

  MainThreadTaskQueue* find_in_page_task_queue() {
    auto* frame_task_queue_controller =
        main_frame_scheduler_->FrameTaskQueueControllerForTest();

    return frame_task_queue_controller
        ->GetTaskQueue(main_frame_scheduler_->FindInPageTaskQueueTraits())
        .get();
  }

  scoped_refptr<MainThreadTaskQueue> NewUnpausableTaskQueue() {
    return scheduler_->NewTaskQueue(
        MainThreadTaskQueue::QueueCreationParams(
            MainThreadTaskQueue::QueueType::kFrameUnpausable)
            .SetQueueTraits(
                main_frame_scheduler_->UnpausableTaskQueueTraits()));
  }

  void TearDown() override {
    ShutdownWidgetScheduler();
    main_frame_scheduler_.reset();
    page_scheduler_.reset();
    agent_group_scheduler_ = nullptr;
    scheduler_->Shutdown();
    base::RunLoop().RunUntilIdle();
    scheduler_ = nullptr;
    base::PlatformThread::SetDefaultThreadType(thread_type_);
  }

  void ShutdownWidgetScheduler() {
    if (!widget_scheduler_) {
      return;
    }
    widget_scheduler_->WillShutdown();
    widget_scheduler_delegate_.reset();
    widget_scheduler_->Shutdown();
    widget_scheduler_.reset();
  }

  virtual base::TimeTicks Now() { return base::TimeTicks::Now(); }

  void AdvanceMockTickClockTo(base::TimeTicks time) {
    CHECK_LE(Now(), time);
    task_environment_.AdvanceClock(time - Now());
  }

  void AdvanceMockTickClockBy(base::TimeDelta delta) {
    CHECK_LE(base::TimeDelta(), delta);
    task_environment_.AdvanceClock(delta);
  }

  void DoMainFrame(WidgetScheduler* widget_scheduler,
                   base::TimeDelta simulated_task_duration = {}) {
    viz::BeginFrameArgs begin_frame_args = viz::BeginFrameArgs::Create(
        BEGINFRAME_FROM_HERE, 0, next_begin_frame_number_++, Now(),
        base::TimeTicks(), base::Milliseconds(16), viz::BeginFrameArgs::NORMAL);
    begin_frame_args.on_critical_path = false;
    widget_scheduler->WillBeginFrame(begin_frame_args);
    if (simulated_task_duration.is_positive()) {
      task_environment_.AdvanceClock(simulated_task_duration);
    }
    widget_scheduler->DidCommitFrameToCompositor();
  }

  void DoMainFrame(base::TimeDelta simulated_task_duration = {}) {
    DoMainFrame(widget_scheduler_.get(), simulated_task_duration);
  }

  void DoMainFrameOnCriticalPath() {
    viz::BeginFrameArgs begin_frame_args = viz::BeginFrameArgs::Create(
        BEGINFRAME_FROM_HERE, 0, next_begin_frame_number_++, Now(),
        base::TimeTicks(), base::Milliseconds(16), viz::BeginFrameArgs::NORMAL);
    begin_frame_args.on_critical_path = true;
    widget_scheduler_->WillBeginFrame(begin_frame_args);
  }

  void ForceBlockingInputToBeExpectedSoon() {
    scheduler_->DidHandleInputEventOnCompositorThread(
        FakeInputEvent(blink::WebInputEvent::Type::kGestureScrollUpdate),
        InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);
    scheduler_->DidHandleInputEventOnCompositorThread(
        FakeInputEvent(blink::WebInputEvent::Type::kGestureScrollEnd),
        InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);
    task_environment_.AdvanceClock(UserModel::kGestureEstimationLimit * 2);
    scheduler_->ForceUpdatePolicy();
  }

  void SimulateExpensiveTasks(
      const scoped_refptr<base::SingleThreadTaskRunner>& task_runner) {
    // Simulate a bunch of expensive tasks.
    for (int i = 0; i < 10; i++) {
      task_runner->PostTask(FROM_HERE,
                            base::BindOnce(
                                [](base::test::TaskEnvironment* env) {
                                  env->AdvanceClock(base::Milliseconds(500));
                                },
                                &task_environment_));
    }
    task_environment_.FastForwardUntilNoTasksRemain();
  }

  void SimulateEnteringCompositorGestureUseCase() {
    SimulateCompositorGestureStart(TouchEventPolicy::kDontSendTouchStart);
    base::RunLoop().RunUntilIdle();
    EXPECT_EQ(UseCase::kCompositorGesture, CurrentUseCase());
  }

  void SimulateRenderBlockingTask(base::TimeDelta duration) {
    render_blocking_task_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(
            [](base::test::TaskEnvironment* env, base::TimeDelta duration) {
              env->AdvanceClock(duration);
            },
            &task_environment_, duration));
    task_environment_.FastForwardUntilNoTasksRemain();
  }

  enum class TouchEventPolicy {
    kSendTouchStart,
    kDontSendTouchStart,
  };

  void SimulateCompositorGestureStart(TouchEventPolicy touch_event_policy) {
    if (touch_event_policy == TouchEventPolicy::kSendTouchStart) {
      scheduler_->DidHandleInputEventOnCompositorThread(
          FakeTouchEvent(blink::WebInputEvent::Type::kTouchStart),
          InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
      scheduler_->DidHandleInputEventOnCompositorThread(
          FakeInputEvent(blink::WebInputEvent::Type::kTouchMove),
          InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
      scheduler_->DidHandleInputEventOnCompositorThread(
          FakeInputEvent(blink::WebInputEvent::Type::kTouchMove),
          InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
    }
    scheduler_->DidHandleInputEventOnCompositorThread(
        FakeInputEvent(blink::WebInputEvent::Type::kGestureScrollBegin),
        InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);
    scheduler_->DidHandleInputEventOnCompositorThread(
        FakeInputEvent(blink::WebInputEvent::Type::kGestureScrollUpdate),
        InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);
  }

  // Simulate a gesture where there is an active compositor scroll, but no
  // scroll updates are generated. Instead, the main thread handles
  // non-canceleable touch events, making this an effectively main thread
  // driven gesture.
  void SimulateMainThreadGestureWithoutScrollUpdates() {
    scheduler_->DidHandleInputEventOnCompositorThread(
        FakeTouchEvent(blink::WebInputEvent::Type::kTouchStart),
        InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
    scheduler_->DidHandleInputEventOnCompositorThread(
        FakeInputEvent(blink::WebInputEvent::Type::kTouchMove),
        InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
    scheduler_->DidHandleInputEventOnCompositorThread(
        FakeInputEvent(blink::WebInputEvent::Type::kGestureScrollBegin),
        InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);
    scheduler_->DidHandleInputEventOnCompositorThread(
        FakeInputEvent(blink::WebInputEvent::Type::kTouchMove),
        InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
  }

  // Simulate a gesture where the main thread handles touch events but does not
  // preventDefault(), allowing the gesture to turn into a compositor driven
  // gesture. This function also verifies the necessary policy updates are
  // scheduled.
  void SimulateMainThreadGestureWithoutPreventDefault() {
    scheduler_->DidHandleInputEventOnCompositorThread(
        FakeTouchEvent(blink::WebInputEvent::Type::kTouchStart),
        InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);

    // Touchstart policy update.
    EXPECT_TRUE(scheduler_->PolicyNeedsUpdateForTesting());
    EXPECT_EQ(UseCase::kTouchstart, ForceUpdatePolicyAndGetCurrentUseCase());
    EXPECT_FALSE(scheduler_->PolicyNeedsUpdateForTesting());

    scheduler_->DidHandleInputEventOnCompositorThread(
        FakeInputEvent(blink::WebInputEvent::Type::kTouchMove),
        InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
    scheduler_->DidHandleInputEventOnCompositorThread(
        FakeInputEvent(blink::WebInputEvent::Type::kGestureTapCancel),
        InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
    scheduler_->DidHandleInputEventOnCompositorThread(
        FakeInputEvent(blink::WebInputEvent::Type::kGestureScrollBegin),
        InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);

    // Main thread gesture policy update.
    EXPECT_TRUE(scheduler_->PolicyNeedsUpdateForTesting());
    EXPECT_EQ(UseCase::kMainThreadCustomInputHandling,
              ForceUpdatePolicyAndGetCurrentUseCase());
    EXPECT_FALSE(scheduler_->PolicyNeedsUpdateForTesting());

    scheduler_->DidHandleInputEventOnCompositorThread(
        FakeInputEvent(blink::WebInputEvent::Type::kGestureScrollUpdate),
        InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);
    scheduler_->DidHandleInputEventOnCompositorThread(
        FakeInputEvent(blink::WebInputEvent::Type::kTouchScrollStarted),
        InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
    scheduler_->DidHandleInputEventOnCompositorThread(
        FakeInputEvent(blink::WebInputEvent::Type::kTouchMove),
        InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);

    // Compositor thread gesture policy update.
    EXPECT_TRUE(scheduler_->PolicyNeedsUpdateForTesting());
    EXPECT_EQ(UseCase::kCompositorGesture,
              ForceUpdatePolicyAndGetCurrentUseCase());
    EXPECT_FALSE(scheduler_->PolicyNeedsUpdateForTesting());
  }

  void SimulateMainThreadGestureStart(TouchEventPolicy touch_event_policy,
                                      blink::WebInputEvent::Type gesture_type) {
    if (touch_event_policy == TouchEventPolicy::kSendTouchStart) {
      scheduler_->DidHandleInputEventOnCompositorThread(
          FakeTouchEvent(blink::WebInputEvent::Type::kTouchStart),
          InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
      scheduler_->DidHandleInputEventOnMainThread(
          FakeTouchEvent(blink::WebInputEvent::Type::kTouchStart),
          WebInputEventResult::kHandledSystem,
          /*is_frame_expected=*/true);

      scheduler_->DidHandleInputEventOnCompositorThread(
          FakeInputEvent(blink::WebInputEvent::Type::kTouchMove),
          InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
      scheduler_->DidHandleInputEventOnMainThread(
          FakeInputEvent(blink::WebInputEvent::Type::kTouchMove),
          WebInputEventResult::kHandledSystem,
          /*is_frame_expected=*/true);

      scheduler_->DidHandleInputEventOnCompositorThread(
          FakeInputEvent(blink::WebInputEvent::Type::kTouchMove),
          InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
      scheduler_->DidHandleInputEventOnMainThread(
          FakeInputEvent(blink::WebInputEvent::Type::kTouchMove),
          WebInputEventResult::kHandledSystem,
          /*is_frame_expected=*/true);
    }
    if (gesture_type != blink::WebInputEvent::Type::kUndefined) {
      scheduler_->DidHandleInputEventOnCompositorThread(
          FakeInputEvent(gesture_type),
          InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
      scheduler_->DidHandleInputEventOnMainThread(
          FakeInputEvent(gesture_type), WebInputEventResult::kHandledSystem,
          /*is_frame_expected=*/true);
    }
  }

  void SimulateMainThreadCompositor(base::TimeTicks frame_time,
                                    base::TimeDelta begin_main_frame_duration) {
    base::RunLoop run_loop;
    compositor_task_runner_->PostDelayedTask(
        FROM_HERE, base::BindLambdaForTesting([&]() {
          task_environment_.AdvanceClock(begin_main_frame_duration);
          scheduler_->DidCommitFrameToCompositor();
          run_loop.Quit();
        }),
        frame_time - Now());
    run_loop.Run();
  }

  void SimulateInitializingCompositingWithTask(
      scoped_refptr<WidgetScheduler>* widget_scheduler,
      WidgetScheduler::Delegate* delegate) {
    scheduler_->DefaultTaskQueue()
        ->GetTaskRunnerWithDefaultTaskType()
        ->PostTask(FROM_HERE,
                   base::BindOnce(
                       [](scoped_refptr<WidgetScheduler>* widget_scheduler,
                          WidgetScheduler::Delegate* delegate,
                          MainThreadSchedulerImpl* scheduler) {
                         *widget_scheduler =
                             scheduler->CreateWidgetScheduler(delegate);
                       },
                       widget_scheduler, delegate, scheduler_));
    base::RunLoop().RunUntilIdle();
  }

  void EnableIdleTasks() { DoMainFrame(); }

  UseCase CurrentUseCase() {
    return scheduler_->main_thread_only().current_use_case;
  }

  UseCase ForceUpdatePolicyAndGetCurrentUseCase() {
    scheduler_->ForceUpdatePolicy();
    return scheduler_->main_thread_only().current_use_case;
  }

  RAILMode GetRAILMode() {
    return scheduler_->main_thread_only().current_policy.rail_mode;
  }

  bool BlockingInputExpectedSoon() {
    return scheduler_->main_thread_only().blocking_input_expected_soon;
  }

  base::TimeTicks EstimatedNextFrameBegin() {
    return scheduler_->main_thread_only().estimated_next_frame_begin;
  }

#if BUILDFLAG(IS_ANDROID)
  PerformanceHelper::State CurrentPerformanceState() const {
    return scheduler_->performance_helper_.current_state();
  }

  bool RestrictCpuPerformance() const {
    return scheduler_->main_thread_only().restrict_cpu_performance;
  }
#endif

  bool HaveSeenABlockingGesture() {
    base::AutoLock lock(scheduler_->any_thread_lock_);
    return scheduler_->any_thread().have_seen_a_blocking_gesture;
  }

  void AdvanceTimeWithTask(base::TimeDelta duration) {
    RunTask(base::BindOnce(
        [](base::test::TaskEnvironment* env, base::TimeDelta duration) {
          env->AdvanceClock(duration);
        },
        &task_environment_, duration));
  }

  void RunTask(base::OnceClosure task) {
    scoped_refptr<MainThreadTaskQueue> fake_queue =
        scheduler_->NewTaskQueue(MainThreadTaskQueue::QueueCreationParams(
            MainThreadTaskQueue::QueueType::kTest));

    base::TimeTicks start = Now();
    FakeTask fake_task;
    fake_task.set_enqueue_order(
        base::sequence_manager::EnqueueOrder::FromIntForTesting(42));
    scheduler_->OnTaskStarted(fake_queue.get(), fake_task,
                              FakeTaskTiming(start, base::TimeTicks()));
    std::move(task).Run();
    base::TimeTicks end = Now();
    FakeTaskTiming task_timing(start, end);
    scheduler_->OnTaskCompleted(fake_queue->weak_ptr_factory_.GetWeakPtr(),
                                fake_task, &task_timing, nullptr);
  }

  void RunSlowCompositorTask() {
    // Run a long compositor task so that compositor tasks appear to be running
    // slow and thus compositor tasks will not be prioritized.
    base::RunLoop run_loop;
    compositor_task_runner_->PostTask(FROM_HERE,
                                      base::BindLambdaForTesting([&]() {
                                        DoMainFrame(base::Milliseconds(1000));
                                        run_loop.Quit();
                                      }));
    run_loop.Run();
  }

  void AppendToVectorBeginMainFrameTask(Vector<String>* vector, String value) {
    DoMainFrame();
    AppendToVectorTestTask(vector, value);
  }

  void AppendToVectorBeginMainFrameTaskWithInput(Vector<String>* vector,
                                                 String value) {
    scheduler_->DidHandleInputEventOnMainThread(
        FakeInputEvent(WebInputEvent::Type::kMouseMove),
        WebInputEventResult::kHandledApplication,
        /*is_frame_expected=*/true);
    AppendToVectorBeginMainFrameTask(vector, value);
  }

  void AppendToVectorInputEventTask(WebInputEvent::Type event_type,
                                    Vector<String>* vector,
                                    String value) {
    scheduler_->DidHandleInputEventOnMainThread(
        FakeInputEvent(event_type), WebInputEventResult::kHandledApplication,
        /*is_frame_expected=*/true);
    AppendToVectorTestTask(vector, value);
  }

  // Helper for posting several tasks of specific types. |task_descriptor| is a
  // string with space delimited task identifiers. The first letter of each
  // task identifier specifies the task type. For 'C' and 'P' types, the second
  // letter specifies that type of task to simulate.
  // - 'D': Default task
  // - 'C': Compositor task
  //   - "CM": Compositor task that simulates running a main frame
  //   - "CI": Compositor task that simulates running a main frame with
  //            rAF-algined input
  // - 'P': Input task
  //   - "PC": Input task that simulates dispatching a continuous input event
  //   - "PD": Input task that simulates dispatching a discrete input event
  // - 'E': Input task that dispatches input events
  // - 'L': Loading task
  // - 'M': Loading Control task
  // - 'I': Idle task
  // - 'R': Render-blocking task
  // - 'T': Throttleable task
  // - 'V': kV8 task
  // - 'F': FindInPage task
  // - 'U': Prioritised local frame task
  void PostTestTasks(Vector<String>* run_order, const String& task_descriptor) {
    std::istringstream stream(task_descriptor.Utf8());
    while (!stream.eof()) {
      std::string task;
      stream >> task;
      switch (task[0]) {
        case 'D':
          default_task_runner_->PostTask(
              FROM_HERE, base::BindOnce(&AppendToVectorTestTask, run_order,
                                        String::FromUtf8(task)));
          break;
        case 'C':
          if (task.starts_with("CM")) {
            compositor_task_runner_->PostTask(
                FROM_HERE, base::BindOnce(&MainThreadSchedulerImplTest::
                                              AppendToVectorBeginMainFrameTask,
                                          base::Unretained(this), run_order,
                                          String::FromUtf8(task)));
          } else if (task.starts_with("CI")) {
            compositor_task_runner_->PostTask(
                FROM_HERE,
                base::BindOnce(&MainThreadSchedulerImplTest::
                                   AppendToVectorBeginMainFrameTaskWithInput,
                               base::Unretained(this), run_order,
                               String::FromUtf8(task)));
          } else {
            compositor_task_runner_->PostTask(
                FROM_HERE, base::BindOnce(&AppendToVectorTestTask, run_order,
                                          String::FromUtf8(task)));
          }
          break;
        case 'P':
          if (task.starts_with("PC")) {
            input_task_runner_->PostTask(
                FROM_HERE,
                base::BindOnce(
                    &MainThreadSchedulerImplTest::AppendToVectorInputEventTask,
                    base::Unretained(this), WebInputEvent::Type::kMouseMove,
                    run_order, String::FromUtf8(task)));

          } else if (task.starts_with("PD")) {
            input_task_runner_->PostTask(
                FROM_HERE,
                base::BindOnce(
                    &MainThreadSchedulerImplTest::AppendToVectorInputEventTask,
                    base::Unretained(this), WebInputEvent::Type::kMouseUp,
                    run_order, String::FromUtf8(task)));
          } else {
            input_task_runner_->PostTask(
                FROM_HERE, base::BindOnce(&AppendToVectorTestTask, run_order,
                                          String::FromUtf8(task)));
          }
          break;
        case 'L':
          loading_task_queue()->GetTaskRunnerWithDefaultTaskType()->PostTask(
              FROM_HERE, base::BindOnce(&AppendToVectorTestTask, run_order,
                                        String::FromUtf8(task)));
          break;
        case 'M':
          loading_control_task_runner_->PostTask(
              FROM_HERE, base::BindOnce(&AppendToVectorTestTask, run_order,
                                        String::FromUtf8(task)));
          break;
        case 'I':
          idle_task_runner_->PostIdleTask(
              FROM_HERE, base::BindOnce(&AppendToVectorIdleTestTask, run_order,
                                        String::FromUtf8(task)));
          break;
        case 'R':
          render_blocking_task_runner_->PostTask(
              FROM_HERE, base::BindOnce(&AppendToVectorTestTask, run_order,
                                        String::FromUtf8(task)));
          break;
        case 'T':
          throttleable_task_runner_->PostTask(
              FROM_HERE, base::BindOnce(&AppendToVectorTestTask, run_order,
                                        String::FromUtf8(task)));
          break;
        case 'V':
          v8_task_runner_->PostTask(
              FROM_HERE, base::BindOnce(&AppendToVectorTestTask, run_order,
                                        String::FromUtf8(task)));
          break;
        case 'F':
          find_in_page_task_runner_->PostTask(
              FROM_HERE, base::BindOnce(&AppendToVectorTestTask, run_order,
                                        String::FromUtf8(task)));
          break;
        case 'U':
          prioritised_local_frame_task_runner_->PostTask(
              FROM_HERE, base::BindOnce(&AppendToVectorTestTask, run_order,
                                        String::FromUtf8(task)));
          break;
        default:
          NOTREACHED();
      }
    }
  }

  void SetUseCaseAndUpdatePolicy(UseCase use_case) {
    scheduler_->use_case_override_ = use_case;
    scheduler_->UpdatePolicyForTesting();
  }

  void StartEarlyLoading() {
    ON_CALL(*page_scheduler_, IsWaitingForMainFrameContentfulPaint)
        .WillByDefault(Return(true));
    ON_CALL(*page_scheduler_, IsWaitingForMainFrameMeaningfulPaint)
        .WillByDefault(Return(true));
    scheduler_->DidStartProvisionalLoad(true);
    EXPECT_EQ(UseCase::kEarlyLoading, ForceUpdatePolicyAndGetCurrentUseCase());
  }

  float BusyLoopScaleFactor() const {
    return scheduler_->main_thread_only().busy_loop_scale_factor;
  }

 protected:
  static base::TimeDelta maximum_idle_period_duration() {
    return IdleHelper::kMaximumIdlePeriodDuration;
  }

  static base::TimeDelta end_idle_when_hidden_delay() {
    return base::Milliseconds(
        MainThreadSchedulerImpl::kEndIdleWhenHiddenDelayMillis);
  }

  static scoped_refptr<MainThreadTaskQueue> ThrottleableTaskQueue(
      FrameSchedulerImpl* scheduler) {
    auto* frame_task_queue_controller =
        scheduler->FrameTaskQueueControllerForTest();
    auto queue_traits = FrameSchedulerImpl::ThrottleableTaskQueueTraits();
    return frame_task_queue_controller->GetTaskQueue(queue_traits);
  }

  static scoped_refptr<MainThreadTaskQueue> QueueForTaskType(
      FrameSchedulerImpl* scheduler,
      TaskType task_type) {
    return scheduler->GetTaskQueue(task_type);
  }

  base::test::ScopedFeatureList feature_list_;

  base::ThreadType thread_type_{base::PlatformThread::GetCurrentThreadType()};
  TaskEnvironmentForMainThreadSchedulerTest task_environment_;

  raw_ptr<MainThreadSchedulerImplForTest> scheduler_;
  Persistent<AgentGroupSchedulerImpl> agent_group_scheduler_;
  std::unique_ptr<MockPageSchedulerImpl> page_scheduler_;
  std::unique_ptr<FrameSchedulerImpl> main_frame_scheduler_;
  std::unique_ptr<MockWidgetSchedulerDelegate> widget_scheduler_delegate_;
  scoped_refptr<WidgetScheduler> widget_scheduler_;

  scoped_refptr<base::SingleThreadTaskRunner> default_task_runner_;
  scoped_refptr<base::SingleThreadTaskRunner> compositor_task_runner_;
  scoped_refptr<base::SingleThreadTaskRunner> input_task_runner_;
  scoped_refptr<base::SingleThreadTaskRunner> loading_control_task_runner_;
  scoped_refptr<SingleThreadIdleTaskRunner> idle_task_runner_;
  scoped_refptr<base::SingleThreadTaskRunner> throttleable_task_runner_;
  scoped_refptr<base::SingleThreadTaskRunner> v8_task_runner_;
  scoped_refptr<base::SingleThreadTaskRunner> find_in_page_task_runner_;
  scoped_refptr<base::SingleThreadTaskRunner>
      prioritised_local_frame_task_runner_;
  scoped_refptr<base::SingleThreadTaskRunner> render_blocking_task_runner_;
  bool simulate_throttleable_task_ran_;
  uint64_t next_begin_frame_number_ = viz::BeginFrameArgs::kStartingFrameNumber;
};

TEST_F(MainThreadSchedulerImplTest, TestPostDefaultTask) {
  Vector<String> run_order;
  PostTestTasks(&run_order, "D1 D2 D3 D4");

  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("D1", "D2", "D3", "D4"));
}

TEST_F(MainThreadSchedulerImplTest, TestPostDefaultAndCompositor) {
  Vector<String> run_order;
  PostTestTasks(&run_order, "D1 C1 P1");
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::Contains("D1"));
  EXPECT_THAT(run_order, testing::Contains("C1"));
  EXPECT_THAT(run_order, testing::Contains("P1"));
}

TEST_F(MainThreadSchedulerImplTest, TestRentrantTask) {
  int count = 0;
  Vector<int> run_order;
  default_task_runner_->PostTask(
      FROM_HERE, base::BindOnce(AppendToVectorReentrantTask,
                                base::RetainedRef(default_task_runner_),
                                &run_order, &count, 5));
  base::RunLoop().RunUntilIdle();

  EXPECT_THAT(run_order, testing::ElementsAre(0, 1, 2, 3, 4));
}

TEST_F(MainThreadSchedulerImplTest, TestPostIdleTask) {
  int run_count = 0;
  base::TimeTicks expected_deadline = Now() + base::Milliseconds(2300);
  base::TimeTicks deadline_in_task;

  task_environment_.AdvanceClock(base::Milliseconds(100));
  idle_task_runner_->PostIdleTask(
      FROM_HERE, base::BindOnce(&IdleTestTask, &run_count, &deadline_in_task));

  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0, run_count);  // Shouldn't run yet as no WillBeginFrame.

  scheduler_->WillBeginFrame(viz::BeginFrameArgs::Create(
      BEGINFRAME_FROM_HERE, 0, next_begin_frame_number_++, Now(),
      base::TimeTicks(), base::Milliseconds(1000),
      viz::BeginFrameArgs::NORMAL));
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0, run_count);  // Shouldn't run as no DidCommitFrameToCompositor.

  task_environment_.AdvanceClock(base::Milliseconds(1200));
  scheduler_->DidCommitFrameToCompositor();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0, run_count);  // We missed the deadline.

  scheduler_->WillBeginFrame(viz::BeginFrameArgs::Create(
      BEGINFRAME_FROM_HERE, 0, next_begin_frame_number_++, Now(),
      base::TimeTicks(), base::Milliseconds(1000),
      viz::BeginFrameArgs::NORMAL));
  task_environment_.AdvanceClock(base::Milliseconds(800));
  scheduler_->DidCommitFrameToCompositor();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1, run_count);
  EXPECT_EQ(expected_deadline, deadline_in_task);
}

TEST_F(MainThreadSchedulerImplTest, TestRepostingIdleTask) {
  int run_count = 0;

  g_max_idle_task_reposts = 2;
  idle_task_runner_->PostIdleTask(
      FROM_HERE,
      base::BindOnce(&RepostingIdleTestTask,
                     base::RetainedRef(idle_task_runner_), &run_count));
  EnableIdleTasks();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1, run_count);

  // Reposted tasks shouldn't run until next idle period.
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1, run_count);

  EnableIdleTasks();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(2, run_count);
}

TEST_F(MainThreadSchedulerImplTest, TestIdleTaskExceedsDeadline) {
  int run_count = 0;

  // Post two UpdateClockToDeadlineIdleTestTask tasks.
  idle_task_runner_->PostIdleTask(
      FROM_HERE, base::BindOnce(&UpdateClockToDeadlineIdleTestTask,
                                &task_environment_, &run_count));
  idle_task_runner_->PostIdleTask(
      FROM_HERE, base::BindOnce(&UpdateClockToDeadlineIdleTestTask,
                                &task_environment_, &run_count));

  EnableIdleTasks();
  base::RunLoop().RunUntilIdle();
  // Only the first idle task should execute since it's used up the deadline.
  EXPECT_EQ(1, run_count);

  EnableIdleTasks();
  base::RunLoop().RunUntilIdle();
  // Second task should be run on the next idle period.
  EXPECT_EQ(2, run_count);
}

TEST_F(MainThreadSchedulerImplTest, TestDelayedEndIdlePeriodCanceled) {
  int run_count = 0;

  base::TimeTicks deadline_in_task;
  idle_task_runner_->PostIdleTask(
      FROM_HERE, base::BindOnce(&IdleTestTask, &run_count, &deadline_in_task));

  // Trigger the beginning of an idle period for 1000ms.
  scheduler_->WillBeginFrame(viz::BeginFrameArgs::Create(
      BEGINFRAME_FROM_HERE, 0, next_begin_frame_number_++, Now(),
      base::TimeTicks(), base::Milliseconds(1000),
      viz::BeginFrameArgs::NORMAL));
  DoMainFrame();

  // End the idle period early (after 500ms), and send a WillBeginFrame which
  // specifies that the next idle period should end 1000ms from now.
  task_environment_.AdvanceClock(base::Milliseconds(500));
  scheduler_->WillBeginFrame(viz::BeginFrameArgs::Create(
      BEGINFRAME_FROM_HERE, 0, next_begin_frame_number_++, Now(),
      base::TimeTicks(), base::Milliseconds(1000),
      viz::BeginFrameArgs::NORMAL));

  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0, run_count);  // Not currently in an idle period.

  // Trigger the start of the idle period before the task to end the previous
  // idle period has been triggered.
  task_environment_.AdvanceClock(base::Milliseconds(400));
  scheduler_->DidCommitFrameToCompositor();

  // Post a task which simulates running until after the previous end idle
  // period delayed task was scheduled for
  scheduler_->DefaultTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostTask(
      FROM_HERE, base::BindOnce(NullTask));
  task_environment_.FastForwardBy(base::Milliseconds(300));
  EXPECT_EQ(1, run_count);  // We should still be in the new idle period.
}

TEST_F(MainThreadSchedulerImplTest, TestDefaultPolicy) {
  Vector<String> run_order;
  PostTestTasks(&run_order, "L1 I1 D1 P1 C1 D2 P2 C2 U1");

  EnableIdleTasks();
  base::RunLoop().RunUntilIdle();
  // High-priority input is enabled and input tasks are processed first.
  // One compositing event is prioritized after an input event but still
  // has lower priority than input event.
  EXPECT_THAT(run_order, testing::ElementsAre("P1", "P2", "U1", "L1", "D1",
                                              "C1", "D2", "C2", "I1"));
  EXPECT_EQ(UseCase::kNone, CurrentUseCase());
}

TEST_F(MainThreadSchedulerImplTest, TestDefaultPolicyWithSlowCompositor) {
  RunSlowCompositorTask();

  Vector<String> run_order;
  PostTestTasks(&run_order, "L1 I1 D1 C1 P1 D2 C2");

  EnableIdleTasks();
  base::RunLoop().RunUntilIdle();
  // Even with slow compositor input tasks are handled first.
  EXPECT_THAT(run_order,
              testing::ElementsAre("P1", "L1", "D1", "C1", "D2", "C2", "I1"));
  EXPECT_EQ(UseCase::kNone, CurrentUseCase());
}

TEST_F(MainThreadSchedulerImplTest,
       TestCompositorPolicy_CompositorHandlesInput_WithTouchHandler) {
  Vector<String> run_order;
  PostTestTasks(&run_order, "L1 I1 D1 C1 D2 C2");

  EnableIdleTasks();
  SimulateCompositorGestureStart(TouchEventPolicy::kSendTouchStart);
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order,
              testing::ElementsAre("L1", "D1", "D2", "C1", "C2", "I1"));
  EXPECT_EQ(UseCase::kCompositorGesture, CurrentUseCase());
}

TEST_F(MainThreadSchedulerImplTest,
       TestCompositorPolicy_MainThreadHandlesInput_WithoutScrollUpdates) {
  Vector<String> run_order;
  PostTestTasks(&run_order, "L1 I1 D1 C1 D2 C2");

  EnableIdleTasks();
  SimulateMainThreadGestureWithoutScrollUpdates();
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order,
              testing::ElementsAre("C1", "C2", "L1", "D1", "D2", "I1"));
  EXPECT_EQ(UseCase::kMainThreadCustomInputHandling, CurrentUseCase());
}

TEST_F(MainThreadSchedulerImplTest,
       TestCompositorPolicy_MainThreadHandlesInput_WithoutPreventDefault) {
  Vector<String> run_order;
  PostTestTasks(&run_order, "L1 I1 D1 C1 D2 C2");

  EnableIdleTasks();
  SimulateMainThreadGestureWithoutPreventDefault();
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order,
              testing::ElementsAre("L1", "D1", "D2", "C1", "C2", "I1"));
  EXPECT_EQ(UseCase::kCompositorGesture, CurrentUseCase());
}

TEST_F(MainThreadSchedulerImplTest,
       TestCompositorPolicy_CompositorHandlesInput_LongGestureDuration) {
  EnableIdleTasks();
  SimulateCompositorGestureStart(TouchEventPolicy::kSendTouchStart);

  base::TimeTicks loop_end_time = Now() + UserModel::kMedianGestureDuration * 2;

  // The UseCase::kCompositorGesture usecase initially deprioritizes
  // compositor tasks (see
  // TestCompositorPolicy_CompositorHandlesInput_WithTouchHandler) but if the
  // gesture is long enough, compositor tasks get prioritized again.
  while (Now() < loop_end_time) {
    scheduler_->DidHandleInputEventOnCompositorThread(
        FakeInputEvent(blink::WebInputEvent::Type::kTouchMove),
        InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);
    task_environment_.AdvanceClock(base::Milliseconds(16));
    base::RunLoop().RunUntilIdle();
  }

  Vector<String> run_order;
  PostTestTasks(&run_order, "L1 I1 D1 C1 D2 C2");

  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("C1", "C2", "L1", "D1", "D2"));
  EXPECT_EQ(UseCase::kCompositorGesture, CurrentUseCase());
}

TEST_F(MainThreadSchedulerImplTest,
       TestCompositorPolicy_CompositorHandlesInput_WithoutTouchHandler) {
  Vector<String> run_order;
  PostTestTasks(&run_order, "L1 I1 D1 C1 D2 C2");

  EnableIdleTasks();
  SimulateCompositorGestureStart(TouchEventPolicy::kDontSendTouchStart);
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order,
              testing::ElementsAre("L1", "D1", "D2", "C1", "C2", "I1"));
  EXPECT_EQ(UseCase::kCompositorGesture, CurrentUseCase());
}

TEST_F(MainThreadSchedulerImplTest,
       TestCompositorPolicy_MainThreadHandlesInput_WithTouchHandler) {
  Vector<String> run_order;
  PostTestTasks(&run_order, "L1 I1 D1 C1 D2 C2");

  EnableIdleTasks();
  SimulateMainThreadGestureStart(
      TouchEventPolicy::kSendTouchStart,
      blink::WebInputEvent::Type::kGestureScrollBegin);
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order,
              testing::ElementsAre("C1", "C2", "L1", "D1", "D2", "I1"));
  EXPECT_EQ(UseCase::kMainThreadCustomInputHandling, CurrentUseCase());
  scheduler_->DidHandleInputEventOnMainThread(
      FakeInputEvent(blink::WebInputEvent::Type::kGestureFlingStart),
      WebInputEventResult::kHandledSystem,
      /*is_frame_expected=*/true);
}

TEST_F(MainThreadSchedulerImplTest,
       TestCompositorPolicy_MainThreadHandlesInput_WithoutTouchHandler) {
  Vector<String> run_order;
  PostTestTasks(&run_order, "L1 I1 D1 C1 D2 C2");

  EnableIdleTasks();
  SimulateMainThreadGestureStart(
      TouchEventPolicy::kDontSendTouchStart,
      blink::WebInputEvent::Type::kGestureScrollBegin);
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order,
              testing::ElementsAre("C1", "C2", "L1", "D1", "D2", "I1"));
  EXPECT_EQ(UseCase::kMainThreadCustomInputHandling, CurrentUseCase());
  scheduler_->DidHandleInputEventOnMainThread(
      FakeInputEvent(blink::WebInputEvent::Type::kGestureFlingStart),
      WebInputEventResult::kHandledSystem,
      /*is_frame_expected=*/true);
}

TEST_F(MainThreadSchedulerImplTest,
       TestCompositorPolicy_MainThreadHandlesInput_SingleEvent_PreventDefault) {
  Vector<String> run_order;
  PostTestTasks(&run_order, "L1 I1 D1 C1 D2 C2");

  EnableIdleTasks();
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeTouchEvent(blink::WebInputEvent::Type::kTouchStart),
      InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
  scheduler_->DidHandleInputEventOnMainThread(
      FakeTouchEvent(blink::WebInputEvent::Type::kTouchStart),
      WebInputEventResult::kHandledApplication,
      /*is_frame_expected=*/true);
  base::RunLoop().RunUntilIdle();
  // Because the main thread is performing custom input handling, we let all
  // tasks run. However compositing tasks are still given priority.
  EXPECT_THAT(run_order,
              testing::ElementsAre("C1", "C2", "L1", "D1", "D2", "I1"));
  EXPECT_EQ(UseCase::kMainThreadCustomInputHandling, CurrentUseCase());
}

TEST_F(
    MainThreadSchedulerImplTest,
    TestCompositorPolicy_MainThreadHandlesInput_SingleEvent_NoPreventDefault) {
  Vector<String> run_order;
  PostTestTasks(&run_order, "L1 I1 D1 C1 D2 C2");

  EnableIdleTasks();
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeTouchEvent(blink::WebInputEvent::Type::kTouchStart),
      InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
  scheduler_->DidHandleInputEventOnMainThread(
      FakeTouchEvent(blink::WebInputEvent::Type::kTouchStart),
      WebInputEventResult::kHandledSystem,
      /*is_frame_expected=*/true);
  base::RunLoop().RunUntilIdle();
  // Because we are still waiting for the touchstart to be processed,
  // non-essential tasks like loading tasks are blocked.
  EXPECT_THAT(run_order, testing::ElementsAre("C1", "C2", "D1", "D2", "I1"));
  EXPECT_EQ(UseCase::kTouchstart, CurrentUseCase());
}

TEST_F(MainThreadSchedulerImplTest, Navigation_ResetsTaskCostEstimations) {
  Vector<String> run_order;

  SimulateExpensiveTasks(throttleable_task_runner_);
  DoMainFrame();
  // A navigation occurs which creates a new Document thus resetting the task
  // cost estimations.
  scheduler_->DidStartProvisionalLoad(true);
  SimulateMainThreadGestureStart(
      TouchEventPolicy::kSendTouchStart,
      blink::WebInputEvent::Type::kGestureScrollUpdate);

  PostTestTasks(&run_order, "C1 T1");

  base::RunLoop().RunUntilIdle();

  EXPECT_THAT(run_order, testing::ElementsAre("C1", "T1"));
}

TEST_F(MainThreadSchedulerImplTest, TestTouchstartPolicy_Compositor) {
  Vector<String> run_order;
  PostTestTasks(&run_order, "L1 D1 C1 D2 C2 T1 T2");

  // Observation of touchstart should defer execution of throttleable, idle and
  // loading tasks.
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeTouchEvent(blink::WebInputEvent::Type::kTouchStart),
      InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);
  EnableIdleTasks();
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("C1", "C2", "D1", "D2"));

  // Animation or meta events like TapDown/FlingCancel shouldn't affect the
  // priority.
  run_order.clear();
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kGestureFlingCancel),
      InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kGestureTapDown),
      InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre());

  // Action events like ScrollBegin will kick us back into compositor priority,
  // allowing service of the throttleable, loading and idle queues.
  run_order.clear();
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kGestureScrollBegin),
      InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);
  base::RunLoop().RunUntilIdle();

  EXPECT_THAT(run_order, testing::ElementsAre("L1", "T1", "T2"));
}

TEST_F(MainThreadSchedulerImplTest, TestTouchstartPolicy_MainThread) {
  Vector<String> run_order;
  PostTestTasks(&run_order, "L1 D1 C1 D2 C2 T1 T2");

  // Observation of touchstart should defer execution of throttleable, idle and
  // loading tasks.
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeTouchEvent(blink::WebInputEvent::Type::kTouchStart),
      InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
  scheduler_->DidHandleInputEventOnMainThread(
      FakeTouchEvent(blink::WebInputEvent::Type::kTouchStart),
      WebInputEventResult::kHandledSystem,
      /*is_frame_expected=*/true);
  EnableIdleTasks();
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("C1", "C2", "D1", "D2"));

  // Meta events like TapDown/FlingCancel shouldn't affect the priority.
  run_order.clear();
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kGestureFlingCancel),
      InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
  scheduler_->DidHandleInputEventOnMainThread(
      FakeInputEvent(blink::WebInputEvent::Type::kGestureFlingCancel),
      WebInputEventResult::kHandledSystem,
      /*is_frame_expected=*/true);
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kGestureTapDown),
      InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
  scheduler_->DidHandleInputEventOnMainThread(
      FakeInputEvent(blink::WebInputEvent::Type::kGestureTapDown),
      WebInputEventResult::kHandledSystem,
      /*is_frame_expected=*/true);
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre());

  // Action events like ScrollBegin will kick us back into compositor priority,
  // allowing service of the throttleable, loading and idle queues.
  run_order.clear();
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kGestureScrollBegin),
      InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
  scheduler_->DidHandleInputEventOnMainThread(
      FakeInputEvent(blink::WebInputEvent::Type::kGestureScrollBegin),
      WebInputEventResult::kHandledSystem,
      /*is_frame_expected=*/true);
  base::RunLoop().RunUntilIdle();

  EXPECT_THAT(run_order, testing::ElementsAre("L1", "T1", "T2"));
}

TEST_F(MainThreadSchedulerImplTest, InitiallyInEarlyLoadingUseCase) {
  // `IsWaitingForMainFrame(Contentful|Meaningful)Paint return true for a new
  // page scheduler in production.
  ON_CALL(*page_scheduler_, IsWaitingForMainFrameContentfulPaint)
      .WillByDefault(Return(true));
  ON_CALL(*page_scheduler_, IsWaitingForMainFrameMeaningfulPaint)
      .WillByDefault(Return(true));

  scheduler_->OnMainFramePaint();

  // Should be early loading by default.
  EXPECT_EQ(UseCase::kEarlyLoading, ForceUpdatePolicyAndGetCurrentUseCase());

  ON_CALL(*page_scheduler_, IsWaitingForMainFrameContentfulPaint)
      .WillByDefault(Return(false));
  scheduler_->OnMainFramePaint();
  EXPECT_EQ(UseCase::kLoading, CurrentUseCase());

  ON_CALL(*page_scheduler_, IsWaitingForMainFrameMeaningfulPaint)
      .WillByDefault(Return(false));
  scheduler_->OnMainFramePaint();
  EXPECT_EQ(UseCase::kNone, CurrentUseCase());
}

TEST_F(MainThreadSchedulerImplTest,
       NonOrdinaryPageDoesNotTriggerLoadingUseCase) {
  // `IsWaitingForMainFrame(Contentful|Meaningful)Paint return true for a new
  // page scheduler in production.
  ON_CALL(*page_scheduler_, IsWaitingForMainFrameContentfulPaint)
      .WillByDefault(Return(true));
  ON_CALL(*page_scheduler_, IsWaitingForMainFrameMeaningfulPaint)
      .WillByDefault(Return(true));

  // Make the page non-ordinary.
  ON_CALL(*page_scheduler_, IsOrdinary).WillByDefault(Return(false));

  // The UseCase should be `kNone` event if the page is waiting for a first
  // contentful/meaningful paint.
  scheduler_->OnMainFramePaint();
  EXPECT_EQ(UseCase::kNone, CurrentUseCase());
}

TEST_F(MainThreadSchedulerImplTest,
       IsWaitingForMainFrameContentfulPaintPresentation) {
  ON_CALL(*page_scheduler_, IsWaitingForMainFrameContentfulPaintPresentation)
      .WillByDefault(Return(true));

  EXPECT_TRUE(scheduler_->IsWaitingForMainFrameContentfulPaintPresentation());

  page_scheduler_->SetPageVisible(false);

  EXPECT_FALSE(scheduler_->IsWaitingForMainFrameContentfulPaintPresentation());

  page_scheduler_->SetPageVisible(true);

  EXPECT_TRUE(scheduler_->IsWaitingForMainFrameContentfulPaintPresentation());

  scheduler_->SetAllRenderWidgetsHidden(true);

  EXPECT_FALSE(scheduler_->IsWaitingForMainFrameContentfulPaintPresentation());

  scheduler_->SetAllRenderWidgetsHidden(false);

  EXPECT_TRUE(scheduler_->IsWaitingForMainFrameContentfulPaintPresentation());

  ON_CALL(*page_scheduler_, IsOrdinary).WillByDefault(Return(false));

  EXPECT_FALSE(scheduler_->IsWaitingForMainFrameContentfulPaintPresentation());

  ON_CALL(*page_scheduler_, IsOrdinary).WillByDefault(Return(true));
  ON_CALL(*page_scheduler_, IsWaitingForMainFrameContentfulPaintPresentation)
      .WillByDefault(Return(false));

  EXPECT_FALSE(scheduler_->IsWaitingForMainFrameContentfulPaintPresentation());
}

TEST_F(MainThreadSchedulerImplTest,
       EventConsumedOnCompositorThread_IgnoresMouseMove_WhenMouseUp) {
  RunSlowCompositorTask();

  Vector<String> run_order;
  PostTestTasks(&run_order, "I1 D1 C1 D2 C2");

  EnableIdleTasks();
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kMouseMove),
      InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);
  base::RunLoop().RunUntilIdle();
  // Note compositor tasks are not prioritized.
  EXPECT_EQ(UseCase::kNone, CurrentUseCase());
  EXPECT_THAT(run_order, testing::ElementsAre("D1", "C1", "D2", "C2", "I1"));
}

TEST_F(MainThreadSchedulerImplTest,
       EventForwardedToMainThread_IgnoresMouseMove_WhenMouseUp) {
  RunSlowCompositorTask();

  Vector<String> run_order;
  PostTestTasks(&run_order, "I1 D1 C1 D2 C2");

  EnableIdleTasks();
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kMouseMove),
      InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
  base::RunLoop().RunUntilIdle();
  // Note compositor tasks are not prioritized.
  EXPECT_EQ(UseCase::kNone, CurrentUseCase());
  EXPECT_THAT(run_order, testing::ElementsAre("D1", "C1", "D2", "C2", "I1"));
}

TEST_F(MainThreadSchedulerImplTest,
       EventConsumedOnCompositorThread_MouseMove_WhenMouseDown) {
  Vector<String> run_order;
  PostTestTasks(&run_order, "I1 D1 C1 D2 C2");

  // Note that currently the compositor will never consume mouse move events,
  // but this test reflects what should happen if that was the case.
  EnableIdleTasks();
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kMouseMove,
                     blink::WebInputEvent::kLeftButtonDown),
      InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);
  base::RunLoop().RunUntilIdle();
  // Note compositor tasks deprioritized.
  EXPECT_EQ(UseCase::kCompositorGesture, CurrentUseCase());
  EXPECT_THAT(run_order, testing::ElementsAre("D1", "D2", "C1", "C2", "I1"));
}

TEST_F(MainThreadSchedulerImplTest,
       EventForwardedToMainThread_MouseMove_WhenMouseDown) {
  Vector<String> run_order;
  PostTestTasks(&run_order, "I1 D1 C1 D2 C2");

  EnableIdleTasks();
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kMouseMove,
                     blink::WebInputEvent::kLeftButtonDown),
      InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
  base::RunLoop().RunUntilIdle();
  // Note compositor tasks are prioritized.
  EXPECT_THAT(run_order, testing::ElementsAre("C1", "C2", "D1", "D2", "I1"));
  scheduler_->DidHandleInputEventOnMainThread(
      FakeInputEvent(blink::WebInputEvent::Type::kMouseMove,
                     blink::WebInputEvent::kLeftButtonDown),
      WebInputEventResult::kHandledSystem,
      /*is_frame_expected=*/true);
}

TEST_F(MainThreadSchedulerImplTest,
       EventForwardedToMainThread_MouseMove_WhenMouseDown_AfterMouseWheel) {
  // Simulate a main thread driven mouse wheel scroll gesture.
  SimulateMainThreadGestureStart(
      TouchEventPolicy::kSendTouchStart,
      blink::WebInputEvent::Type::kGestureScrollUpdate);
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(BlockingInputExpectedSoon());
  EXPECT_EQ(UseCase::kMainThreadGesture, CurrentUseCase());

  // Now start a main thread mouse touch gesture. It should be detected as main
  // thread custom input handling.
  Vector<String> run_order;
  PostTestTasks(&run_order, "I1 D1 C1 D2 C2");
  EnableIdleTasks();

  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kMouseDown,
                     blink::WebInputEvent::kLeftButtonDown),
      InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kMouseMove,
                     blink::WebInputEvent::kLeftButtonDown),
      InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(UseCase::kMainThreadCustomInputHandling, CurrentUseCase());

  // Note compositor tasks are prioritized.
  EXPECT_THAT(run_order, testing::ElementsAre("C1", "C2", "D1", "D2", "I1"));
}

TEST_F(MainThreadSchedulerImplTest, EventForwardedToMainThread_MouseClick) {
  // A mouse click should be detected as main thread input handling, which means
  // we won't try to defer expensive tasks because of one. We can, however,
  // prioritize compositing/input handling.
  Vector<String> run_order;
  PostTestTasks(&run_order, "I1 D1 C1 D2 C2");
  EnableIdleTasks();

  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kMouseDown,
                     blink::WebInputEvent::kLeftButtonDown),
      InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kMouseUp,
                     blink::WebInputEvent::kLeftButtonDown),
      InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(UseCase::kMainThreadCustomInputHandling, CurrentUseCase());

  // Note compositor tasks are prioritized.
  EXPECT_THAT(run_order, testing::ElementsAre("C1", "C2", "D1", "D2", "I1"));
}

TEST_F(MainThreadSchedulerImplTest,
       EventConsumedOnCompositorThread_MouseWheel) {
  Vector<String> run_order;
  PostTestTasks(&run_order, "I1 D1 C1 D2 C2");

  EnableIdleTasks();
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeMouseWheelEvent(blink::WebInputEvent::Type::kMouseWheel),
      InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);
  base::RunLoop().RunUntilIdle();
  // Note compositor tasks are not prioritized.
  EXPECT_THAT(run_order, testing::ElementsAre("D1", "D2", "C1", "C2", "I1"));
  EXPECT_EQ(UseCase::kCompositorGesture, CurrentUseCase());
}

TEST_F(MainThreadSchedulerImplTest,
       EventForwardedToMainThread_MouseWheel_PreventDefault) {
  Vector<String> run_order;
  PostTestTasks(&run_order, "I1 D1 C1 D2 C2");

  EnableIdleTasks();
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeMouseWheelEvent(blink::WebInputEvent::Type::kMouseWheel),
      InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
  base::RunLoop().RunUntilIdle();
  // Note compositor tasks are prioritized (since they are fast).
  EXPECT_THAT(run_order, testing::ElementsAre("C1", "C2", "D1", "D2", "I1"));
  EXPECT_EQ(UseCase::kMainThreadCustomInputHandling, CurrentUseCase());
}

TEST_F(MainThreadSchedulerImplTest,
       EventForwardedToMainThread_NoPreventDefault) {
  Vector<String> run_order;
  PostTestTasks(&run_order, "I1 D1 C1 D2 C2");

  EnableIdleTasks();
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeMouseWheelEvent(blink::WebInputEvent::Type::kMouseWheel),
      InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kGestureScrollBegin),
      InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kGestureScrollUpdate),
      InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kGestureScrollUpdate),
      InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
  base::RunLoop().RunUntilIdle();
  // Note compositor tasks are prioritized.
  EXPECT_THAT(run_order, testing::ElementsAre("C1", "C2", "D1", "D2", "I1"));
  EXPECT_EQ(UseCase::kMainThreadGesture, CurrentUseCase());
}

TEST_F(
    MainThreadSchedulerImplTest,
    EventForwardedToMainThreadAndBackToCompositor_MouseWheel_NoPreventDefault) {
  Vector<String> run_order;
  PostTestTasks(&run_order, "I1 D1 C1 D2 C2");

  EnableIdleTasks();
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeMouseWheelEvent(blink::WebInputEvent::Type::kMouseWheel),
      InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kGestureScrollBegin),
      InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kGestureScrollUpdate),
      InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kGestureScrollUpdate),
      InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);
  base::RunLoop().RunUntilIdle();
  // Note compositor tasks are not prioritized.
  EXPECT_THAT(run_order, testing::ElementsAre("D1", "D2", "C1", "C2", "I1"));
  EXPECT_EQ(UseCase::kCompositorGesture, CurrentUseCase());
}

TEST_F(MainThreadSchedulerImplTest,
       EventConsumedOnCompositorThread_IgnoresKeyboardEvents) {
  RunSlowCompositorTask();

  Vector<String> run_order;
  PostTestTasks(&run_order, "I1 D1 C1 D2 C2");

  EnableIdleTasks();
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kKeyDown),
      InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);
  base::RunLoop().RunUntilIdle();
  // Note compositor tasks are not prioritized.
  EXPECT_THAT(run_order, testing::ElementsAre("D1", "C1", "D2", "C2", "I1"));
  EXPECT_EQ(UseCase::kNone, CurrentUseCase());
}

TEST_F(MainThreadSchedulerImplTest,
       EventForwardedToMainThread_IgnoresKeyboardEvents) {
  RunSlowCompositorTask();

  Vector<String> run_order;
  PostTestTasks(&run_order, "I1 D1 C1 D2 C2");

  EnableIdleTasks();
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kKeyDown),
      InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
  base::RunLoop().RunUntilIdle();
  // Note compositor tasks are not prioritized.
  EXPECT_THAT(run_order, testing::ElementsAre("D1", "C1", "D2", "C2", "I1"));
  EXPECT_EQ(UseCase::kNone, CurrentUseCase());
  // Note compositor tasks are not prioritized.
  scheduler_->DidHandleInputEventOnMainThread(
      FakeInputEvent(blink::WebInputEvent::Type::kKeyDown),
      WebInputEventResult::kHandledSystem,
      /*is_frame_expected=*/true);
}

TEST_F(MainThreadSchedulerImplTest,
       TestMainthreadScrollingUseCaseDoesNotStarveDefaultTasks) {
  SimulateMainThreadGestureStart(
      TouchEventPolicy::kDontSendTouchStart,
      blink::WebInputEvent::Type::kGestureScrollBegin);
  EnableIdleTasks();

  Vector<String> run_order;
  PostTestTasks(&run_order, "D1 C1");

  for (int i = 0; i < 20; i++) {
    compositor_task_runner_->PostTask(FROM_HERE, base::BindOnce(&NullTask));
  }
  PostTestTasks(&run_order, "C2");

  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kGestureFlingStart),
      InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);
  base::RunLoop().RunUntilIdle();

  EXPECT_THAT(run_order, testing::ElementsAre("C1", "C2", "D1"));
}

TEST_F(MainThreadSchedulerImplTest,
       TestCompositorPolicyEnds_CompositorHandlesInput) {
  SimulateCompositorGestureStart(TouchEventPolicy::kDontSendTouchStart);
  EXPECT_EQ(UseCase::kCompositorGesture,
            ForceUpdatePolicyAndGetCurrentUseCase());

  task_environment_.AdvanceClock(base::Seconds(1));
  EXPECT_EQ(UseCase::kNone, ForceUpdatePolicyAndGetCurrentUseCase());
}

TEST_F(MainThreadSchedulerImplTest,
       TestCompositorPolicyEnds_MainThreadHandlesInput) {
  SimulateMainThreadGestureStart(
      TouchEventPolicy::kDontSendTouchStart,
      blink::WebInputEvent::Type::kGestureScrollBegin);
  EXPECT_EQ(UseCase::kMainThreadCustomInputHandling,
            ForceUpdatePolicyAndGetCurrentUseCase());

  task_environment_.AdvanceClock(base::Seconds(1));
  EXPECT_EQ(UseCase::kNone, ForceUpdatePolicyAndGetCurrentUseCase());
}

TEST_F(MainThreadSchedulerImplTest, TestTouchstartPolicyEndsAfterTimeout) {
  Vector<String> run_order;
  PostTestTasks(&run_order, "L1 D1 C1 D2 C2");

  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeTouchEvent(blink::WebInputEvent::Type::kTouchStart),
      InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("C1", "C2", "D1", "D2"));

  run_order.clear();
  task_environment_.AdvanceClock(base::Seconds(1));

  // Don't post any compositor tasks to simulate a very long running event
  // handler.
  PostTestTasks(&run_order, "D1 D2");

  // Touchstart policy mode should have ended now that the clock has advanced.
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("L1", "D1", "D2"));
}

TEST_F(MainThreadSchedulerImplTest,
       TestTouchstartPolicyEndsAfterConsecutiveTouchmoves) {
  Vector<String> run_order;
  PostTestTasks(&run_order, "L1 D1 C1 D2 C2");

  // Observation of touchstart should defer execution of idle and loading tasks.
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeTouchEvent(blink::WebInputEvent::Type::kTouchStart),
      InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("C1", "C2", "D1", "D2"));

  // Receiving the first touchmove will not affect scheduler priority.
  run_order.clear();
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kTouchMove),
      InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre());

  // Receiving the second touchmove will kick us back into compositor priority.
  run_order.clear();
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kTouchMove),
      InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("L1"));
}

TEST_F(MainThreadSchedulerImplTest, TestShouldYield) {
  bool should_yield_before = false;
  bool should_yield_after = false;

  default_task_runner_->PostTask(
      FROM_HERE, base::BindOnce(&PostingYieldingTestTask, scheduler_,
                                base::RetainedRef(default_task_runner_), false,
                                &should_yield_before, &should_yield_after));
  base::RunLoop().RunUntilIdle();
  // Posting to default runner shouldn't cause yielding.
  EXPECT_FALSE(should_yield_before);
  EXPECT_FALSE(should_yield_after);

  default_task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(&PostingYieldingTestTask, scheduler_,
                     base::RetainedRef(compositor_task_runner_), false,
                     &should_yield_before, &should_yield_after));
  base::RunLoop().RunUntilIdle();
  // Posting while not mainthread scrolling shouldn't cause yielding.
  EXPECT_FALSE(should_yield_before);
  EXPECT_FALSE(should_yield_after);

  default_task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(&PostingYieldingTestTask, scheduler_,
                     base::RetainedRef(compositor_task_runner_), true,
                     &should_yield_before, &should_yield_after));
  base::RunLoop().RunUntilIdle();
  // We should be able to switch to compositor priority mid-task.
  EXPECT_FALSE(should_yield_before);
  EXPECT_TRUE(should_yield_after);
}

TEST_F(MainThreadSchedulerImplTest, TestShouldYield_TouchStart) {
  // Receiving a touchstart should immediately trigger yielding, even if
  // there's no immediately pending work in the compositor queue.
  EXPECT_FALSE(scheduler_->ShouldYieldForHighPriorityWork());
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeTouchEvent(blink::WebInputEvent::Type::kTouchStart),
      InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);
  EXPECT_TRUE(scheduler_->ShouldYieldForHighPriorityWork());
  base::RunLoop().RunUntilIdle();
}

TEST_F(MainThreadSchedulerImplTest, SlowMainThreadInputEvent) {
  EXPECT_EQ(UseCase::kNone, CurrentUseCase());

  // An input event should bump us into input priority.
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kGestureFlingStart),
      InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(UseCase::kMainThreadCustomInputHandling, CurrentUseCase());

  // Simulate the input event being queued for a very long time. The compositor
  // task we post here represents the enqueued input task.
  task_environment_.AdvanceClock(UserModel::kGestureEstimationLimit * 2);
  scheduler_->DidHandleInputEventOnMainThread(
      FakeInputEvent(blink::WebInputEvent::Type::kGestureFlingStart),
      WebInputEventResult::kHandledSystem,
      /*is_frame_expected=*/true);
  base::RunLoop().RunUntilIdle();

  // Even though we exceeded the input priority escalation period, we should
  // still be in main thread gesture since the input remains queued.
  EXPECT_EQ(UseCase::kMainThreadCustomInputHandling, CurrentUseCase());

  // After the escalation period ends we should go back into normal mode.
  task_environment_.FastForwardBy(UserModel::kGestureEstimationLimit * 2);
  EXPECT_EQ(UseCase::kNone, CurrentUseCase());
}

TEST_F(MainThreadSchedulerImplTest, OnlyOnePendingUrgentPolicyUpdate) {
  for (int i = 0; i < 4; i++) {
    scheduler_->EnsureUrgentPolicyUpdatePostedOnMainThread();
  }
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1, scheduler_->update_policy_count_);
}

TEST_F(MainThreadSchedulerImplTest, OnePendingDelayedAndOneUrgentUpdatePolicy) {
  scheduler_->ScheduleDelayedPolicyUpdate(Now(), base::Milliseconds(1));
  scheduler_->EnsureUrgentPolicyUpdatePostedOnMainThread();

  task_environment_.FastForwardUntilNoTasksRemain();
  // We expect both the urgent and the delayed updates to run.
  EXPECT_EQ(2, scheduler_->update_policy_count_);
}

TEST_F(MainThreadSchedulerImplTest, OneUrgentAndOnePendingDelayedUpdatePolicy) {
  scheduler_->EnsureUrgentPolicyUpdatePostedOnMainThread();
  scheduler_->ScheduleDelayedPolicyUpdate(Now(), base::Milliseconds(1));

  task_environment_.FastForwardUntilNoTasksRemain();
  // We expect both the urgent and the delayed updates to run.
  EXPECT_EQ(2, scheduler_->update_policy_count_);
}

TEST_F(MainThreadSchedulerImplTest, UpdatePolicyCountTriggeredByOneInputEvent) {
  // We expect DidHandleInputEventOnCompositorThread to post an urgent policy
  // update.
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeTouchEvent(blink::WebInputEvent::Type::kTouchStart),
      InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
  EXPECT_EQ(0, scheduler_->update_policy_count_);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1, scheduler_->update_policy_count_);

  scheduler_->DidHandleInputEventOnMainThread(
      FakeTouchEvent(blink::WebInputEvent::Type::kTouchStart),
      WebInputEventResult::kHandledSystem,
      /*is_frame_expected=*/true);
  EXPECT_EQ(1, scheduler_->update_policy_count_);

  task_environment_.AdvanceClock(base::Seconds(1));
  base::RunLoop().RunUntilIdle();
  // We finally expect a delayed policy update 100ms later.
  EXPECT_EQ(2, scheduler_->update_policy_count_);
}

TEST_F(MainThreadSchedulerImplTest,
       UpdatePolicyCountTriggeredByThreeInputEvents) {
  // We expect DidHandleInputEventOnCompositorThread to post
  // an urgent policy update.
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeTouchEvent(blink::WebInputEvent::Type::kTouchStart,
                     blink::WebInputEvent::DispatchType::kEventNonBlocking),
      InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
  EXPECT_EQ(0, scheduler_->update_policy_count_);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1, scheduler_->update_policy_count_);

  scheduler_->DidHandleInputEventOnMainThread(
      FakeTouchEvent(blink::WebInputEvent::Type::kTouchStart),
      WebInputEventResult::kHandledSystem,
      /*is_frame_expected=*/true);
  EXPECT_EQ(1, scheduler_->update_policy_count_);

  // The second call to DidHandleInputEventOnCompositorThread should not post
  // a policy update because we are already in compositor priority.
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kTouchMove),
      InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1, scheduler_->update_policy_count_);

  // We expect DidHandleInputEvent to trigger a policy update.
  scheduler_->DidHandleInputEventOnMainThread(
      FakeInputEvent(blink::WebInputEvent::Type::kTouchMove),
      WebInputEventResult::kHandledSystem,
      /*is_frame_expected=*/true);
  EXPECT_EQ(1, scheduler_->update_policy_count_);

  // The third call to DidHandleInputEventOnCompositorThread should post a
  // policy update because the awaiting_touch_start_response_ flag changed.
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kTouchMove),
      InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
  EXPECT_EQ(1, scheduler_->update_policy_count_);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(2, scheduler_->update_policy_count_);

  // We expect DidHandleInputEvent to trigger a policy update.
  scheduler_->DidHandleInputEventOnMainThread(
      FakeInputEvent(blink::WebInputEvent::Type::kTouchMove),
      WebInputEventResult::kHandledSystem,
      /*is_frame_expected=*/true);
  EXPECT_EQ(2, scheduler_->update_policy_count_);
  task_environment_.FastForwardBy(base::Seconds(1));
  // We finally expect a delayed policy update.
  EXPECT_EQ(3, scheduler_->update_policy_count_);
}

TEST_F(MainThreadSchedulerImplTest,
       UpdatePolicyCountTriggeredByTwoInputEventsWithALongSeparatingDelay) {
  // We expect DidHandleInputEventOnCompositorThread to post an urgent policy
  // update.
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeTouchEvent(blink::WebInputEvent::Type::kTouchStart,
                     blink::WebInputEvent::DispatchType::kEventNonBlocking),
      InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
  EXPECT_EQ(0, scheduler_->update_policy_count_);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1, scheduler_->update_policy_count_);

  scheduler_->DidHandleInputEventOnMainThread(
      FakeTouchEvent(blink::WebInputEvent::Type::kTouchStart),
      WebInputEventResult::kHandledSystem,
      /*is_frame_expected=*/true);
  EXPECT_EQ(1, scheduler_->update_policy_count_);
  task_environment_.FastForwardBy(base::Seconds(1));
  // We expect a delayed policy update.
  EXPECT_EQ(2, scheduler_->update_policy_count_);

  // We expect the second call to DidHandleInputEventOnCompositorThread to post
  // an urgent policy update because we are no longer in compositor priority.
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kTouchMove),
      InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
  EXPECT_EQ(2, scheduler_->update_policy_count_);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(3, scheduler_->update_policy_count_);

  scheduler_->DidHandleInputEventOnMainThread(
      FakeInputEvent(blink::WebInputEvent::Type::kTouchMove),
      WebInputEventResult::kHandledSystem,
      /*is_frame_expected=*/true);
  EXPECT_EQ(3, scheduler_->update_policy_count_);
  task_environment_.FastForwardBy(base::Seconds(1));
  // We finally expect a delayed policy update.
  EXPECT_EQ(4, scheduler_->update_policy_count_);
}

TEST_F(MainThreadSchedulerImplTest, EnsureUpdatePolicyNotTriggeredTooOften) {
  EXPECT_EQ(0, scheduler_->update_policy_count_);
  ForceUpdatePolicyAndGetCurrentUseCase();
  EXPECT_EQ(1, scheduler_->update_policy_count_);

  SimulateCompositorGestureStart(TouchEventPolicy::kSendTouchStart);

  // We expect the first call to ShouldYieldForHighPriorityWork to be called
  // after receiving an input event (but before the UpdateTask was processed) to
  // call UpdatePolicy.
  EXPECT_EQ(1, scheduler_->update_policy_count_);
  scheduler_->ShouldYieldForHighPriorityWork();
  EXPECT_EQ(2, scheduler_->update_policy_count_);
  // Subsequent calls should not call UpdatePolicy.
  scheduler_->ShouldYieldForHighPriorityWork();
  scheduler_->ShouldYieldForHighPriorityWork();
  scheduler_->ShouldYieldForHighPriorityWork();

  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kGestureScrollEnd),
      InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kTouchEnd),
      InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);

  scheduler_->DidHandleInputEventOnMainThread(
      FakeTouchEvent(blink::WebInputEvent::Type::kTouchStart),
      WebInputEventResult::kHandledSystem,
      /*is_frame_expected=*/true);
  scheduler_->DidHandleInputEventOnMainThread(
      FakeInputEvent(blink::WebInputEvent::Type::kTouchMove),
      WebInputEventResult::kHandledSystem,
      /*is_frame_expected=*/true);
  scheduler_->DidHandleInputEventOnMainThread(
      FakeInputEvent(blink::WebInputEvent::Type::kTouchMove),
      WebInputEventResult::kHandledSystem,
      /*is_frame_expected=*/true);
  scheduler_->DidHandleInputEventOnMainThread(
      FakeInputEvent(blink::WebInputEvent::Type::kTouchEnd),
      WebInputEventResult::kHandledSystem,
      /*is_frame_expected=*/true);

  EXPECT_EQ(2, scheduler_->update_policy_count_);

  // We expect both the urgent and the delayed updates to run in addition to the
  // earlier updated cause by ShouldYieldForHighPriorityWork, a final update
  // transitions from 'not_scrolling touchstart expected' to 'not_scrolling'.
  task_environment_.FastForwardUntilNoTasksRemain();
  EXPECT_THAT(scheduler_->use_cases_,
              testing::ElementsAre(nullptr, "compositor_gesture",
                                   "compositor_gesture blocking input expected",
                                   "none blocking input expected", nullptr));
}

TEST_F(MainThreadSchedulerImplTest,
       BlockingInputExpectedSoonWhenBlockInputEventSeen) {
  SimulateCompositorGestureStart(TouchEventPolicy::kSendTouchStart);
  EXPECT_TRUE(HaveSeenABlockingGesture());
  ForceBlockingInputToBeExpectedSoon();
  EXPECT_TRUE(BlockingInputExpectedSoon());
}

TEST_F(MainThreadSchedulerImplTest,
       BlockingInputNotExpectedSoonWhenNoBlockInputEventSeen) {
  SimulateCompositorGestureStart(TouchEventPolicy::kDontSendTouchStart);
  EXPECT_FALSE(HaveSeenABlockingGesture());
  ForceBlockingInputToBeExpectedSoon();
  EXPECT_FALSE(BlockingInputExpectedSoon());
}

TEST_F(MainThreadSchedulerImplTest, TestBeginMainFrameNotExpectedUntil) {
  base::TimeDelta ten_millis(base::Milliseconds(10));
  base::TimeTicks expected_deadline = Now() + ten_millis;
  base::TimeTicks deadline_in_task;
  int run_count = 0;

  idle_task_runner_->PostIdleTask(
      FROM_HERE, base::BindOnce(&IdleTestTask, &run_count, &deadline_in_task));

  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0, run_count);  // Shouldn't run yet as no idle period.

  base::TimeTicks now = Now();
  base::TimeTicks frame_time = now + ten_millis;
  // No main frame is expected until frame_time, so short idle work can be
  // scheduled in the mean time.
  scheduler_->BeginMainFrameNotExpectedUntil(frame_time);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1, run_count);  // Should have run in a long idle time.
  EXPECT_EQ(expected_deadline, deadline_in_task);
}

TEST_F(MainThreadSchedulerImplTest, TestLongIdlePeriod) {
  base::TimeTicks expected_deadline = Now() + maximum_idle_period_duration();
  base::TimeTicks deadline_in_task;
  int run_count = 0;

  idle_task_runner_->PostIdleTask(
      FROM_HERE, base::BindOnce(&IdleTestTask, &run_count, &deadline_in_task));

  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0, run_count);  // Shouldn't run yet as no idle period.

  scheduler_->BeginFrameNotExpectedSoon();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1, run_count);  // Should have run in a long idle time.
  EXPECT_EQ(expected_deadline, deadline_in_task);
}

TEST_F(MainThreadSchedulerImplTest, TestLongIdlePeriodWithPendingDelayedTask) {
  base::TimeDelta pending_task_delay = base::Milliseconds(30);
  base::TimeTicks expected_deadline = Now() + pending_task_delay;
  base::TimeTicks deadline_in_task;
  int run_count = 0;

  idle_task_runner_->PostIdleTask(
      FROM_HERE, base::BindOnce(&IdleTestTask, &run_count, &deadline_in_task));
  default_task_runner_->PostDelayedTask(FROM_HERE, base::BindOnce(&NullTask),
                                        pending_task_delay);

  scheduler_->BeginFrameNotExpectedSoon();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1, run_count);  // Should have run in a long idle time.
  EXPECT_EQ(expected_deadline, deadline_in_task);
}

TEST_F(MainThreadSchedulerImplTest,
       TestLongIdlePeriodWithLatePendingDelayedTask) {
  base::TimeDelta pending_task_delay = base::Milliseconds(10);
  base::TimeTicks deadline_in_task;
  int run_count = 0;

  default_task_runner_->PostDelayedTask(FROM_HERE, base::BindOnce(&NullTask),
                                        pending_task_delay);

  // Advance clock until after delayed task was meant to be run.
  task_environment_.AdvanceClock(base::Milliseconds(20));

  // Post an idle task and BeginFrameNotExpectedSoon to initiate a long idle
  // period. Since there is a late pending delayed task this shouldn't actually
  // start an idle period.
  idle_task_runner_->PostIdleTask(
      FROM_HERE, base::BindOnce(&IdleTestTask, &run_count, &deadline_in_task));
  scheduler_->BeginFrameNotExpectedSoon();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0, run_count);

  // After the delayed task has been run we should trigger an idle period.
  task_environment_.FastForwardBy(maximum_idle_period_duration());
  EXPECT_EQ(1, run_count);
}

TEST_F(MainThreadSchedulerImplTest, TestLongIdlePeriodRepeating) {
  Vector<base::TimeTicks> actual_deadlines;
  int run_count = 0;

  g_max_idle_task_reposts = 3;
  base::TimeTicks clock_before = Now();
  base::TimeDelta idle_task_runtime(base::Milliseconds(10));
  idle_task_runner_->PostIdleTask(
      FROM_HERE,
      base::BindOnce(&RepostingUpdateClockIdleTestTask,
                     base::RetainedRef(idle_task_runner_), &run_count,
                     &task_environment_, idle_task_runtime, &actual_deadlines));
  scheduler_->BeginFrameNotExpectedSoon();
  task_environment_.FastForwardUntilNoTasksRemain();
  EXPECT_EQ(3, run_count);
  EXPECT_THAT(
      actual_deadlines,
      testing::ElementsAre(clock_before + maximum_idle_period_duration(),
                           clock_before + 2 * maximum_idle_period_duration(),
                           clock_before + 3 * maximum_idle_period_duration()));

  // Check that idle tasks don't run after the idle period ends with a
  // new BeginMainFrame.
  g_max_idle_task_reposts = 5;
  idle_task_runner_->PostIdleTask(
      FROM_HERE,
      base::BindOnce(&RepostingUpdateClockIdleTestTask,
                     base::RetainedRef(idle_task_runner_), &run_count,
                     &task_environment_, idle_task_runtime, &actual_deadlines));
  idle_task_runner_->PostIdleTask(
      FROM_HERE,
      base::BindOnce(&WillBeginFrameIdleTask, base::Unretained(scheduler_),
                     next_begin_frame_number_++,
                     base::Unretained(task_environment_.GetMockTickClock())));
  task_environment_.FastForwardUntilNoTasksRemain();
  EXPECT_EQ(4, run_count);
}

TEST_F(MainThreadSchedulerImplTest, TestLongIdlePeriodInTouchStartPolicy) {
  base::TimeTicks deadline_in_task;
  int run_count = 0;

  idle_task_runner_->PostIdleTask(
      FROM_HERE, base::BindOnce(&IdleTestTask, &run_count, &deadline_in_task));

  // Observation of touchstart should defer the start of the long idle period.
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeTouchEvent(blink::WebInputEvent::Type::kTouchStart),
      InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);
  scheduler_->BeginFrameNotExpectedSoon();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0, run_count);

  // The long idle period should start after the touchstart policy has finished.
  task_environment_.FastForwardBy(UserModel::kGestureEstimationLimit);
  EXPECT_EQ(1, run_count);
}

TEST_F(MainThreadSchedulerImplTest, TestRendererHiddenIdlePeriod) {
  int run_count = 0;

  g_max_idle_task_reposts = 2;
  idle_task_runner_->PostIdleTask(
      FROM_HERE,
      base::BindOnce(&RepostingIdleTestTask,
                     base::RetainedRef(idle_task_runner_), &run_count));

  // Renderer should start in visible state.
  task_environment_.FastForwardUntilNoTasksRemain();
  EXPECT_EQ(0, run_count);

  // When we hide the renderer it should start a max deadline idle period, which
  // will run an idle task and then immediately start a new idle period, which
  // runs the second idle task.
  scheduler_->SetAllRenderWidgetsHidden(true);
  task_environment_.FastForwardUntilNoTasksRemain();
  EXPECT_EQ(2, run_count);

  // Advance time by amount of time by the maximum amount of time we execute
  // idle tasks when hidden (plus some slack) - idle period should have ended.
  g_max_idle_task_reposts = 3;
  idle_task_runner_->PostIdleTask(
      FROM_HERE,
      base::BindOnce(&RepostingIdleTestTask,
                     base::RetainedRef(idle_task_runner_), &run_count));
  task_environment_.FastForwardBy(end_idle_when_hidden_delay() +
                                  base::Milliseconds(10));
  EXPECT_EQ(2, run_count);
}

TEST_F(MainThreadSchedulerImplTest, ThrottleableQueueEnabledByDefault) {
  Vector<String> run_order;
  PostTestTasks(&run_order, "T1 T2");
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("T1", "T2"));
}

TEST_F(MainThreadSchedulerImplTest, StopAndResumeRenderer) {
  Vector<String> run_order;
  PostTestTasks(&run_order, "T1 T2");

  auto pause_handle = scheduler_->PauseScheduler();
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre());

  pause_handle.reset();
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("T1", "T2"));
}

TEST_F(MainThreadSchedulerImplTest, StopAndThrottleThrottleableQueue) {
  Vector<String> run_order;
  PostTestTasks(&run_order, "T1 T2");

  auto pause_handle = scheduler_->PauseScheduler();
  base::RunLoop().RunUntilIdle();
  MainThreadTaskQueue::ThrottleHandle handle =
      throttleable_task_queue()->Throttle();
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre());
}

TEST_F(MainThreadSchedulerImplTest, MultipleStopsNeedMultipleResumes) {
  Vector<String> run_order;
  PostTestTasks(&run_order, "T1 T2");

  auto pause_handle1 = scheduler_->PauseScheduler();
  auto pause_handle2 = scheduler_->PauseScheduler();
  auto pause_handle3 = scheduler_->PauseScheduler();
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre());

  pause_handle1.reset();
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre());

  pause_handle2.reset();
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre());

  pause_handle3.reset();
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("T1", "T2"));
}

TEST_F(MainThreadSchedulerImplTest, PauseRenderer) {
  // Tasks in some queues don't fire when the renderer is paused.
  Vector<String> run_order;
  PostTestTasks(&run_order, "D1 C1 L1 I1 T1");
  auto pause_handle = scheduler_->PauseScheduler();
  EnableIdleTasks();
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("D1", "C1", "I1"));

  // Tasks are executed when renderer is resumed.
  run_order.clear();
  pause_handle.reset();
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("L1", "T1"));
}

TEST_F(MainThreadSchedulerImplTest, UseCaseToString) {
  for (unsigned i = 0; i <= static_cast<unsigned>(UseCase::kMaxValue); i++) {
    UseCaseToString(static_cast<UseCase>(i));
  }
}

TEST_F(MainThreadSchedulerImplTest, MismatchedDidHandleInputEventOnMainThread) {
  // This should not DCHECK because there was no corresponding compositor side
  // call to DidHandleInputEventOnCompositorThread with
  // blink::mojom::InputEventResultState::kNotConsumed. There are legitimate
  // reasons for the compositor to not be there and we don't want to make
  // debugging impossible.
  scheduler_->DidHandleInputEventOnMainThread(
      FakeInputEvent(blink::WebInputEvent::Type::kGestureFlingStart),
      WebInputEventResult::kHandledSystem,
      /*is_frame_expected=*/true);
}

TEST_F(MainThreadSchedulerImplTest, BeginMainFrameOnCriticalPath) {
  ASSERT_FALSE(scheduler_->BeginMainFrameOnCriticalPath());
  viz::BeginFrameArgs begin_frame_args = viz::BeginFrameArgs::Create(
      BEGINFRAME_FROM_HERE, 0, next_begin_frame_number_++, Now(),
      base::TimeTicks(), base::Milliseconds(1000), viz::BeginFrameArgs::NORMAL);
  scheduler_->WillBeginFrame(begin_frame_args);
  ASSERT_TRUE(scheduler_->BeginMainFrameOnCriticalPath());

  begin_frame_args.on_critical_path = false;
  scheduler_->WillBeginFrame(begin_frame_args);
  ASSERT_FALSE(scheduler_->BeginMainFrameOnCriticalPath());
}

TEST_F(MainThreadSchedulerImplTest, ShutdownPreventsPostingOfNewTasks) {
  main_frame_scheduler_.reset();
  page_scheduler_.reset();
  scheduler_->Shutdown();
  Vector<String> run_order;
  PostTestTasks(&run_order, "D1 C1");
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre());
}

namespace {
void SlowCountingTask(
    size_t* count,
    base::test::TaskEnvironment* env,
    int task_duration,
    scoped_refptr<base::SingleThreadTaskRunner> throttleable_queue) {
  env->AdvanceClock(base::Milliseconds(task_duration));
  if (++(*count) < 500) {
    throttleable_queue->PostTask(
        FROM_HERE, base::BindOnce(SlowCountingTask, count, env, task_duration,
                                  throttleable_queue));
  }
}
}  // namespace

TEST_F(
    MainThreadSchedulerImplTest,
    SYNCHRONIZED_GESTURE_ThrottleableTaskThrottling_ThrottleableQueuesStopped) {
  SimulateCompositorGestureStart(TouchEventPolicy::kSendTouchStart);

  base::TimeTicks first_run_time = Now();

  size_t count = 0;
  // With the compositor task taking 10ms, there is not enough time to run this
  // 7ms throttleable task in the 16ms frame.
  throttleable_task_runner_->PostTask(
      FROM_HERE, base::BindOnce(SlowCountingTask, &count, &task_environment_, 7,
                                throttleable_task_runner_));

  std::unique_ptr<MainThreadScheduler::RendererPauseHandle> paused;
  auto next_frame = Now();
  for (int i = 0; i < 1000; i++) {
    viz::BeginFrameArgs begin_frame_args = viz::BeginFrameArgs::Create(
        BEGINFRAME_FROM_HERE, 0, next_begin_frame_number_++, Now(),
        base::TimeTicks(), base::Milliseconds(16), viz::BeginFrameArgs::NORMAL);
    begin_frame_args.on_critical_path = true;
    scheduler_->WillBeginFrame(begin_frame_args);
    scheduler_->DidHandleInputEventOnCompositorThread(
        FakeInputEvent(blink::WebInputEvent::Type::kGestureScrollUpdate),
        InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);

    SimulateMainThreadCompositor(next_frame, base::Milliseconds(10));
    next_frame = std::max(next_frame + begin_frame_args.interval, Now());

    EXPECT_EQ(UseCase::kSynchronizedGesture, CurrentUseCase()) << "i = " << i;

    // Before the policy is updated the queue will be enabled. Subsequently it
    // will be disabled until the throttled queue is pumped.
    bool expect_queue_enabled = (i == 0) || (Now() > first_run_time);
    if (paused)
      expect_queue_enabled = false;
    EXPECT_EQ(expect_queue_enabled, throttleable_task_queue()->IsQueueEnabled())
        << "i = " << i;

    // After we've run any expensive tasks suspend the queue.  The throttling
    // helper should /not/ re-enable this queue under any circumstances while
    // throttleable queues are paused.
    if (count > 0 && !paused) {
      EXPECT_EQ(1u, count) << "i = " << i;
      paused = scheduler_->PauseScheduler();
    }
  }

  // Make sure the throttleable queue stayed paused!
  EXPECT_EQ(1u, count);
}

TEST_F(MainThreadSchedulerImplTest,
       SYNCHRONIZED_GESTURE_ThrottleableTaskThrottling_task_not_expensive) {
  SimulateCompositorGestureStart(TouchEventPolicy::kSendTouchStart);

  size_t count = 0;
  // With the compositor task taking 10ms, there is enough time to run this 6ms
  // throttleable task in the 16ms frame.
  throttleable_task_runner_->PostTask(
      FROM_HERE, base::BindOnce(SlowCountingTask, &count, &task_environment_, 6,
                                throttleable_task_runner_));

  auto next_frame = Now();
  for (int i = 0; i < 1000; i++) {
    viz::BeginFrameArgs begin_frame_args = viz::BeginFrameArgs::Create(
        BEGINFRAME_FROM_HERE, 0, next_begin_frame_number_++, Now(),
        base::TimeTicks(), base::Milliseconds(16), viz::BeginFrameArgs::NORMAL);
    begin_frame_args.on_critical_path = true;
    scheduler_->WillBeginFrame(begin_frame_args);
    scheduler_->DidHandleInputEventOnCompositorThread(
        FakeInputEvent(blink::WebInputEvent::Type::kGestureScrollUpdate),
        InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);

    SimulateMainThreadCompositor(next_frame, base::Milliseconds(10));
    next_frame = std::max(next_frame + begin_frame_args.interval, Now());

    EXPECT_EQ(UseCase::kSynchronizedGesture, CurrentUseCase()) << "i = " << i;
    EXPECT_TRUE(throttleable_task_queue()->IsQueueEnabled()) << "i = " << i;
  }

  // Task is not throttled.
  EXPECT_EQ(500u, count);
}

TEST_F(MainThreadSchedulerImplTest, DenyLongIdleDuringTouchStart) {
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeTouchEvent(blink::WebInputEvent::Type::kTouchStart),
      InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);
  EXPECT_EQ(UseCase::kTouchstart, ForceUpdatePolicyAndGetCurrentUseCase());

  // First check that long idle is denied during the TOUCHSTART use case.
  IdleHelper::Delegate* idle_delegate = scheduler_;
  base::TimeTicks now;
  base::TimeDelta next_time_to_check;
  EXPECT_FALSE(idle_delegate->CanEnterLongIdlePeriod(now, &next_time_to_check));
  EXPECT_GE(next_time_to_check, base::TimeDelta());

  // Check again at a time past the TOUCHSTART expiration. We should still get a
  // non-negative delay to when to check again.
  now += base::Milliseconds(500);
  EXPECT_FALSE(idle_delegate->CanEnterLongIdlePeriod(now, &next_time_to_check));
  EXPECT_GE(next_time_to_check, base::TimeDelta());
}

TEST_F(MainThreadSchedulerImplTest, SYNCHRONIZED_GESTURE_CompositingExpensive) {
  SimulateCompositorGestureStart(TouchEventPolicy::kSendTouchStart);

  // With the compositor task taking 20ms, there is not enough time to run
  // other tasks in the same 16ms frame. To avoid starvation, compositing tasks
  // should therefore not get prioritized.
  Vector<String> run_order;
  for (int i = 0; i < 1000; i++)
    PostTestTasks(&run_order, "T1");

  auto next_frame = Now();
  for (int i = 0; i < 100; i++) {
    viz::BeginFrameArgs begin_frame_args = viz::BeginFrameArgs::Create(
        BEGINFRAME_FROM_HERE, 0, next_begin_frame_number_++, Now(),
        base::TimeTicks(), base::Milliseconds(16), viz::BeginFrameArgs::NORMAL);
    begin_frame_args.on_critical_path = true;
    scheduler_->WillBeginFrame(begin_frame_args);
    scheduler_->DidHandleInputEventOnCompositorThread(
        FakeInputEvent(blink::WebInputEvent::Type::kGestureScrollUpdate),
        InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);

    SimulateMainThreadCompositor(next_frame, base::Milliseconds(20));
    next_frame = std::max(next_frame + begin_frame_args.interval, Now());

    EXPECT_EQ(UseCase::kSynchronizedGesture, CurrentUseCase()) << "i = " << i;
  }

  // Throttleable tasks should not have been starved by the expensive compositor
  // tasks.
  EXPECT_EQ(TaskPriority::kNormalPriority,
            compositor_task_queue()->GetQueuePriority());
  EXPECT_EQ(1000u, run_order.size());
}

TEST_F(MainThreadSchedulerImplTest, MAIN_THREAD_CUSTOM_INPUT_HANDLING) {
  SimulateMainThreadGestureStart(
      TouchEventPolicy::kSendTouchStart,
      blink::WebInputEvent::Type::kGestureScrollBegin);

  // With the compositor task taking 20ms, there is not enough time to run
  // other tasks in the same 16ms frame. To avoid starvation, compositing tasks
  // should therefore not get prioritized.
  Vector<String> run_order;
  for (int i = 0; i < 1000; i++)
    PostTestTasks(&run_order, "T1");

  auto next_frame = Now();
  for (int i = 0; i < 100; i++) {
    viz::BeginFrameArgs begin_frame_args = viz::BeginFrameArgs::Create(
        BEGINFRAME_FROM_HERE, 0, next_begin_frame_number_++, Now(),
        base::TimeTicks(), base::Milliseconds(16), viz::BeginFrameArgs::NORMAL);
    begin_frame_args.on_critical_path = true;
    scheduler_->WillBeginFrame(begin_frame_args);
    scheduler_->DidHandleInputEventOnCompositorThread(
        FakeInputEvent(blink::WebInputEvent::Type::kTouchMove),
        InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);

    SimulateMainThreadCompositor(next_frame, base::Milliseconds(20));
    next_frame = std::max(next_frame + begin_frame_args.interval, Now());

    EXPECT_EQ(UseCase::kMainThreadCustomInputHandling, CurrentUseCase())
        << "i = " << i;
  }

  // Throttleable tasks should not have been starved by the expensive compositor
  // tasks.
  EXPECT_EQ(TaskPriority::kNormalPriority,
            compositor_task_queue()->GetQueuePriority());
  EXPECT_EQ(1000u, run_order.size());
}

TEST_F(MainThreadSchedulerImplTest, MAIN_THREAD_GESTURE) {
  SimulateMainThreadGestureStart(
      TouchEventPolicy::kDontSendTouchStart,
      blink::WebInputEvent::Type::kGestureScrollBegin);

  // With the compositor task taking 20ms, there is not enough time to run
  // other tasks in the same 16ms frame. However because this is a main thread
  // gesture instead of custom main thread input handling, we allow the
  // throttleable tasks to be starved.
  Vector<String> run_order;
  for (int i = 0; i < 1000; i++)
    PostTestTasks(&run_order, "T1");

  auto next_frame = Now();
  for (int i = 0; i < 100; i++) {
    viz::BeginFrameArgs begin_frame_args = viz::BeginFrameArgs::Create(
        BEGINFRAME_FROM_HERE, 0, next_begin_frame_number_++, Now(),
        base::TimeTicks(), base::Milliseconds(16), viz::BeginFrameArgs::NORMAL);
    begin_frame_args.on_critical_path = true;
    scheduler_->WillBeginFrame(begin_frame_args);
    scheduler_->DidHandleInputEventOnCompositorThread(
        FakeInputEvent(blink::WebInputEvent::Type::kGestureScrollUpdate),
        InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);

    SimulateMainThreadCompositor(next_frame, base::Milliseconds(20));
    next_frame = std::max(next_frame + begin_frame_args.interval, Now());

    EXPECT_EQ(UseCase::kMainThreadGesture, CurrentUseCase()) << "i = " << i;
  }

  EXPECT_EQ(TaskPriority::kHighestPriority,
            compositor_task_queue()->GetQueuePriority());
  EXPECT_EQ(0u, run_order.size());
}

class MockRAILModeObserver : public RAILModeObserver {
 public:
  MOCK_METHOD(void, OnRAILModeChanged, (RAILMode rail_mode));
};

TEST_F(MainThreadSchedulerImplTest, TestDefaultRAILMode) {
  MockRAILModeObserver observer;
  EXPECT_CALL(observer, OnRAILModeChanged(RAILMode::kDefault));
  scheduler_->AddRAILModeObserver(&observer);

  EXPECT_EQ(UseCase::kNone, ForceUpdatePolicyAndGetCurrentUseCase());
  EXPECT_EQ(RAILMode::kDefault, GetRAILMode());
  scheduler_->RemoveRAILModeObserver(&observer);
}

TEST_F(MainThreadSchedulerImplTest, TestLoadRAILMode) {
  InSequence s;
  MockRAILModeObserver observer;
  EXPECT_CALL(observer, OnRAILModeChanged(RAILMode::kDefault));
  EXPECT_CALL(observer, OnRAILModeChanged(RAILMode::kLoad));
  EXPECT_CALL(observer, OnRAILModeChanged(RAILMode::kDefault));
  scheduler_->AddRAILModeObserver(&observer);

  ON_CALL(*page_scheduler_, IsWaitingForMainFrameContentfulPaint)
      .WillByDefault(Return(true));
  ON_CALL(*page_scheduler_, IsWaitingForMainFrameMeaningfulPaint)
      .WillByDefault(Return(true));
  scheduler_->DidStartProvisionalLoad(true);
  EXPECT_EQ(RAILMode::kLoad, GetRAILMode());
  EXPECT_EQ(UseCase::kEarlyLoading, ForceUpdatePolicyAndGetCurrentUseCase());
  ON_CALL(*page_scheduler_, IsWaitingForMainFrameContentfulPaint)
      .WillByDefault(Return(false));
  scheduler_->OnMainFramePaint();
  EXPECT_EQ(UseCase::kLoading, ForceUpdatePolicyAndGetCurrentUseCase());
  ON_CALL(*page_scheduler_, IsWaitingForMainFrameMeaningfulPaint)
      .WillByDefault(Return(false));
  scheduler_->OnMainFramePaint();
  EXPECT_EQ(UseCase::kNone, ForceUpdatePolicyAndGetCurrentUseCase());
  EXPECT_EQ(RAILMode::kDefault, GetRAILMode());
  scheduler_->RemoveRAILModeObserver(&observer);
}

TEST_F(MainThreadSchedulerImplTest, TestLoadRAILModeWhileHidden) {
  InSequence s;
  MockRAILModeObserver observer;
  EXPECT_CALL(observer, OnRAILModeChanged(RAILMode::kDefault));
  scheduler_->AddRAILModeObserver(&observer);
  scheduler_->SetAllRenderWidgetsHidden(true);

  ON_CALL(*page_scheduler_, IsWaitingForMainFrameContentfulPaint)
      .WillByDefault(Return(true));
  ON_CALL(*page_scheduler_, IsWaitingForMainFrameMeaningfulPaint)
      .WillByDefault(Return(true));

  // Because the widget is hidden, the mode should still be kDefault while
  // loading.
  scheduler_->DidStartProvisionalLoad(true);
  EXPECT_EQ(RAILMode::kDefault, GetRAILMode());
  EXPECT_EQ(UseCase::kEarlyLoading, ForceUpdatePolicyAndGetCurrentUseCase());
  ON_CALL(*page_scheduler_, IsWaitingForMainFrameContentfulPaint)
      .WillByDefault(Return(false));
  scheduler_->OnMainFramePaint();
  EXPECT_EQ(UseCase::kLoading, ForceUpdatePolicyAndGetCurrentUseCase());
  ON_CALL(*page_scheduler_, IsWaitingForMainFrameMeaningfulPaint)
      .WillByDefault(Return(false));
  scheduler_->OnMainFramePaint();
  EXPECT_EQ(UseCase::kNone, ForceUpdatePolicyAndGetCurrentUseCase());
  EXPECT_EQ(RAILMode::kDefault, GetRAILMode());
  scheduler_->RemoveRAILModeObserver(&observer);
}

TEST_F(MainThreadSchedulerImplTest, InputTerminatesLoadRAILMode) {
  InSequence s;
  MockRAILModeObserver observer;
  EXPECT_CALL(observer, OnRAILModeChanged(RAILMode::kDefault));
  EXPECT_CALL(observer, OnRAILModeChanged(RAILMode::kLoad));
  EXPECT_CALL(observer, OnRAILModeChanged(RAILMode::kDefault));
  scheduler_->AddRAILModeObserver(&observer);

  ON_CALL(*page_scheduler_, IsWaitingForMainFrameContentfulPaint)
      .WillByDefault(Return(true));
  ON_CALL(*page_scheduler_, IsWaitingForMainFrameMeaningfulPaint)
      .WillByDefault(Return(true));
  scheduler_->DidStartProvisionalLoad(true);
  EXPECT_EQ(RAILMode::kLoad, GetRAILMode());
  EXPECT_EQ(UseCase::kEarlyLoading, ForceUpdatePolicyAndGetCurrentUseCase());
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kGestureScrollBegin),
      InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kGestureScrollUpdate),
      InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);
  EXPECT_EQ(UseCase::kCompositorGesture,
            ForceUpdatePolicyAndGetCurrentUseCase());
  EXPECT_EQ(RAILMode::kDefault, GetRAILMode());
  scheduler_->RemoveRAILModeObserver(&observer);
}

TEST_F(MainThreadSchedulerImplTest, UnthrottledTaskRunner) {
  // Ensure neither suspension nor throttleable task throttling affects an
  // unthrottled task runner.
  SimulateCompositorGestureStart(TouchEventPolicy::kSendTouchStart);
  scoped_refptr<MainThreadTaskQueue> unthrottled_task_queue =
      NewUnpausableTaskQueue();

  size_t throttleable_count = 0;
  size_t unthrottled_count = 0;
  throttleable_task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(SlowCountingTask, &throttleable_count, &task_environment_,
                     7, throttleable_task_runner_));
  unthrottled_task_queue->GetTaskRunnerWithDefaultTaskType()->PostTask(
      FROM_HERE,
      base::BindOnce(
          SlowCountingTask, &unthrottled_count, &task_environment_, 7,
          unthrottled_task_queue->GetTaskRunnerWithDefaultTaskType()));
  auto handle = scheduler_->PauseScheduler();

  auto next_frame = Now();
  for (int i = 0; i < 1000; i++) {
    viz::BeginFrameArgs begin_frame_args = viz::BeginFrameArgs::Create(
        BEGINFRAME_FROM_HERE, 0, next_begin_frame_number_++, Now(),
        base::TimeTicks(), base::Milliseconds(16), viz::BeginFrameArgs::NORMAL);
    begin_frame_args.on_critical_path = true;
    scheduler_->WillBeginFrame(begin_frame_args);
    scheduler_->DidHandleInputEventOnCompositorThread(
        FakeInputEvent(blink::WebInputEvent::Type::kGestureScrollUpdate),
        InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);

    SimulateMainThreadCompositor(next_frame, base::Milliseconds(10));
    next_frame = std::max(next_frame + begin_frame_args.interval, Now());

    EXPECT_EQ(UseCase::kSynchronizedGesture, CurrentUseCase()) << "i = " << i;
  }

  EXPECT_EQ(0u, throttleable_count);
  EXPECT_EQ(500u, unthrottled_count);
}

class MainThreadSchedulerImplTestWithVirtualTime
    : public MainThreadSchedulerImplTest {
 public:
  MainThreadSchedulerImplTestWithVirtualTime()
      : MainThreadSchedulerImplTest(
            base::test::TaskEnvironment::TimeSource::SYSTEM_TIME) {}

 protected:
  base::test::ScopedDisableRunLoopTimeout disable_timeout_;
};

TEST_F(MainThreadSchedulerImplTestWithVirtualTime, EnableVirtualTime) {
  EXPECT_FALSE(scheduler_->IsVirtualTimeEnabled());
  scheduler_->EnableVirtualTime(base::Time());
  EXPECT_TRUE(scheduler_->IsVirtualTimeEnabled());
  EXPECT_TRUE(scheduler_->GetVirtualTimeDomain());
}

TEST_F(MainThreadSchedulerImplTestWithVirtualTime,
       DisableVirtualTimeForTesting) {
  scheduler_->EnableVirtualTime(base::Time());
  scheduler_->DisableVirtualTimeForTesting();
  EXPECT_FALSE(scheduler_->IsVirtualTimeEnabled());
}

TEST_F(MainThreadSchedulerImplTestWithVirtualTime, VirtualTimePauser) {
  scheduler_->EnableVirtualTime(base::Time());
  scheduler_->SetVirtualTimePolicy(
      VirtualTimeController::VirtualTimePolicy::kDeterministicLoading);

  WebScopedVirtualTimePauser pauser(
      scheduler_, WebScopedVirtualTimePauser::VirtualTaskDuration::kInstant,
      "test");

  base::TimeTicks before = scheduler_->NowTicks();
  EXPECT_TRUE(scheduler_->VirtualTimeAllowedToAdvance());
  pauser.PauseVirtualTime();
  EXPECT_FALSE(scheduler_->VirtualTimeAllowedToAdvance());

  pauser.UnpauseVirtualTime();
  EXPECT_TRUE(scheduler_->VirtualTimeAllowedToAdvance());
  base::TimeTicks after = scheduler_->NowTicks();
  EXPECT_EQ(after, before);
}

TEST_F(MainThreadSchedulerImplTestWithVirtualTime,
       VirtualTimePauserNonInstantTask) {
  scheduler_->EnableVirtualTime(base::Time());
  scheduler_->SetVirtualTimePolicy(
      VirtualTimeController::VirtualTimePolicy::kDeterministicLoading);

  WebScopedVirtualTimePauser pauser(
      scheduler_, WebScopedVirtualTimePauser::VirtualTaskDuration::kNonInstant,
      "test");

  base::TimeTicks before = scheduler_->NowTicks();
  pauser.PauseVirtualTime();
  pauser.UnpauseVirtualTime();
  base::TimeTicks after = scheduler_->NowTicks();
  EXPECT_GT(after, before);
}

TEST_F(MainThreadSchedulerImplTestWithVirtualTime,
       VirtualTimeWithOneQueueWithoutVirtualTime) {
  // This test ensures that we do not do anything strange like stopping
  // processing task queues after we encountered one task queue with
  // DoNotUseVirtualTime trait.
  scheduler_->EnableVirtualTime(base::Time());
  scheduler_->SetVirtualTimePolicy(
      VirtualTimeController::VirtualTimePolicy::kDeterministicLoading);

  WebScopedVirtualTimePauser pauser(
      scheduler_, WebScopedVirtualTimePauser::VirtualTaskDuration::kNonInstant,
      "test");

  // Test will pass if the queue without virtual is the last one in the
  // iteration order. Create 100 of them and ensure that it is created in the
  // middle.
  std::vector<scoped_refptr<MainThreadTaskQueue>> task_queues;
  constexpr int kTaskQueueCount = 100;

  for (size_t i = 0; i < kTaskQueueCount; ++i) {
    task_queues.push_back(scheduler_->NewTaskQueue(
        MainThreadTaskQueue::QueueCreationParams(
            MainThreadTaskQueue::QueueType::kFrameThrottleable)
            .SetCanRunWhenVirtualTimePaused(i == 42)));
  }

  // This should install a fence on all queues with virtual time.
  pauser.PauseVirtualTime();

  int counter = 0;

  for (const auto& task_queue : task_queues) {
    task_queue->GetTaskRunnerWithDefaultTaskType()->PostTask(
        FROM_HERE, base::BindOnce([](int* counter) { ++*counter; }, &counter));
  }

  // Only the queue without virtual time should run, all others should be
  // blocked by their fences.
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(counter, 1);

  pauser.UnpauseVirtualTime();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(counter, kTaskQueueCount);
}

TEST_F(MainThreadSchedulerImplTest, Tracing) {
  // This test sets renderer scheduler to some non-trivial state
  // (by posting tasks, creating child schedulers, etc) and converts it into a
  // traced value. This test checks that no internal checks fire during this.

  std::unique_ptr<PageSchedulerImpl> page_scheduler1 =
      CreatePageScheduler(nullptr, scheduler_, *agent_group_scheduler_);
  scheduler_->AddPageScheduler(page_scheduler1.get());

  std::unique_ptr<FrameSchedulerImpl> frame_scheduler =
      CreateFrameScheduler(page_scheduler1.get(), nullptr,
                           /*is_in_embedded_frame_tree=*/false,
                           FrameScheduler::FrameType::kSubframe);

  std::unique_ptr<PageSchedulerImpl> page_scheduler2 =
      CreatePageScheduler(nullptr, scheduler_, *agent_group_scheduler_);
  scheduler_->AddPageScheduler(page_scheduler2.get());

  std::unique_ptr<CPUTimeBudgetPool> time_budget_pool =
      scheduler_->CreateCPUTimeBudgetPoolForTesting("test");

  throttleable_task_queue()->AddToBudgetPool(base::TimeTicks(),
                                             time_budget_pool.get());

  throttleable_task_runner_->PostTask(FROM_HERE, base::BindOnce(NullTask));

  loading_task_queue()->GetTaskRunnerWithDefaultTaskType()->PostDelayedTask(
      FROM_HERE, base::BindOnce(NullTask), base::Milliseconds(10));

  scheduler_->CreateTraceEventObjectSnapshot();
}

TEST_F(MainThreadSchedulerImplTest,
       LogIpcsPostedToDocumentsInBackForwardCache) {
  base::HistogramTester histogram_tester;

  // Store documents inside the back-forward cache. IPCs are only tracked IFF
  // all pages are in the back-forward cache.
  PageSchedulerImpl* page_scheduler = page_scheduler_.get();
  page_scheduler->SetPageBackForwardCached(true);
  task_environment_.FastForwardBy(
      PageSchedulerImpl::kDelayForTrackingIPCsPostedToCachedFrames);
  {
    base::TaskAnnotator::ScopedSetIpcHash scoped_set_ipc_hash(1);
    default_task_runner_->PostTask(FROM_HERE, base::DoNothing());
  }
  base::RunLoop().RunUntilIdle();

  // Adding a new page scheduler results in IPCs not being logged, as this
  // page scheduler is not in the cache.
  std::unique_ptr<PageSchedulerImpl> page_scheduler1 =
      CreatePageScheduler(nullptr, scheduler_, *agent_group_scheduler_);
  scheduler_->AddPageScheduler(page_scheduler1.get());
  base::RunLoop().RunUntilIdle();
  {
    base::TaskAnnotator::ScopedSetIpcHash scoped_set_ipc_hash(2);
    default_task_runner_->PostTask(FROM_HERE, base::DoNothing());
  }
  base::RunLoop().RunUntilIdle();

  // Removing an un-cached page scheduler results in IPCs being logged, as all
  // page schedulers are now in the cache.
  page_scheduler1.reset();
  base::RunLoop().RunUntilIdle();
  {
    base::TaskAnnotator::ScopedSetIpcHash scoped_set_ipc_hash(3);
    default_task_runner_->PostTask(FROM_HERE, base::DoNothing());
  }
  base::RunLoop().RunUntilIdle();

  // When a page is restored from the back-forward cache, IPCs should not be
  // recorded anymore, as not all pages are in the cache.
  page_scheduler->SetPageBackForwardCached(false);
  base::RunLoop().RunUntilIdle();
  {
    base::TaskAnnotator::ScopedSetIpcHash scoped_set_ipc_hash(4);
    default_task_runner_->PostTask(FROM_HERE, base::DoNothing());
  }
  base::RunLoop().RunUntilIdle();

  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "BackForwardCache.Experimental."
          "UnexpectedIPCMessagePostedToCachedFrame.MethodHash"),
      testing::UnorderedElementsAre(base::Bucket(1, 1), base::Bucket(3, 1)));
}

void RecordingTimeTestTask(
    Vector<base::TimeTicks>* run_times,
    scoped_refptr<base::TestMockTimeTaskRunner> task_runner) {
  run_times->push_back(task_runner->GetMockTickClock()->NowTicks());
}

TEST_F(MainThreadSchedulerImplTest, LoadingControlTasks) {
  // Expect control loading tasks (M) to jump ahead of any regular loading
  // tasks (L).
  Vector<String> run_order;
  PostTestTasks(&run_order, "L1 L2 M1 L3 L4 M2 L5 L6");
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("M1", "M2", "L1", "L2", "L3",
                                              "L4", "L5", "L6"));
}

TEST_F(MainThreadSchedulerImplTest, RequestBeginMainFrameNotExpected) {
  scheduler_->OnPendingTasksChanged(true);
  EXPECT_CALL(*widget_scheduler_delegate_,
              RequestBeginMainFrameNotExpected(true))
      .Times(1);
  base::RunLoop().RunUntilIdle();
  EXPECT_CALL(*page_scheduler_, RequestBeginMainFrameNotExpected(true))
      .Times(0);
  base::RunLoop().RunUntilIdle();

  Mock::VerifyAndClearExpectations(page_scheduler_.get());
  Mock::VerifyAndClearExpectations(widget_scheduler_delegate_.get());

  scheduler_->OnPendingTasksChanged(false);
  EXPECT_CALL(*widget_scheduler_delegate_,
              RequestBeginMainFrameNotExpected(false))
      .Times(1);
  EXPECT_CALL(*page_scheduler_, RequestBeginMainFrameNotExpected(false))
      .Times(0);
  base::RunLoop().RunUntilIdle();

  Mock::VerifyAndClearExpectations(page_scheduler_.get());
  Mock::VerifyAndClearExpectations(widget_scheduler_delegate_.get());
}

TEST_F(MainThreadSchedulerImplTest,
       RequestBeginMainFrameNotExpected_MultipleCalls) {
  scheduler_->OnPendingTasksChanged(true);
  scheduler_->OnPendingTasksChanged(true);
  // Multiple calls should result in only one call.
  EXPECT_CALL(*widget_scheduler_delegate_,
              RequestBeginMainFrameNotExpected(true))
      .Times(1);
  EXPECT_CALL(*page_scheduler_, RequestBeginMainFrameNotExpected(true))
      .Times(0);
  base::RunLoop().RunUntilIdle();

  Mock::VerifyAndClearExpectations(page_scheduler_.get());
  Mock::VerifyAndClearExpectations(widget_scheduler_delegate_.get());
}

TEST_F(MainThreadSchedulerImplTest,
       IdleTasksPostedBeforeWidgetSchedulerCreated) {
  // Start without any `WidgetScheduler`s registered.
  ShutdownWidgetScheduler();

  scheduler_->OnPendingTasksChanged(true);
  base::RunLoop().RunUntilIdle();
  // Simulate initializing compositing after an idle task has been posted.
  auto delegate = std::make_unique<NiceMock<MockWidgetSchedulerDelegate>>();
  scoped_refptr<WidgetScheduler> widget_scheduler;
  EXPECT_CALL(*delegate, RequestBeginMainFrameNotExpected(true)).Times(1);
  SimulateInitializingCompositingWithTask(&widget_scheduler, delegate.get());
  Mock::VerifyAndClearExpectations(delegate.get());

  widget_scheduler->WillShutdown();
  widget_scheduler->Shutdown();
}

TEST_F(MainThreadSchedulerImplTest,
       RequestBeginMainFrameNotExpected_MultipleWidgets) {
  auto delegate1 = std::make_unique<NiceMock<MockWidgetSchedulerDelegate>>();
  scoped_refptr<WidgetScheduler> widget_scheduler1;

  // This shouldn't be called since no idle tasks are pending.
  EXPECT_CALL(*delegate1, RequestBeginMainFrameNotExpected(true)).Times(0);
  SimulateInitializingCompositingWithTask(&widget_scheduler1, delegate1.get());
  Mock::VerifyAndClearExpectations(delegate1.get());

  scheduler_->OnPendingTasksChanged(true);
  EXPECT_CALL(*widget_scheduler_delegate_,
              RequestBeginMainFrameNotExpected(true))
      .Times(1);
  EXPECT_CALL(*delegate1, RequestBeginMainFrameNotExpected(true)).Times(1);
  base::RunLoop().RunUntilIdle();

  Mock::VerifyAndClearExpectations(widget_scheduler_delegate_.get());
  Mock::VerifyAndClearExpectations(delegate1.get());

  // Add another delegate while there are idle tasks pending. The signals should
  // be requested from the new delegate immediately.
  auto delegate2 = std::make_unique<NiceMock<MockWidgetSchedulerDelegate>>();
  scoped_refptr<WidgetScheduler> widget_scheduler2;
  EXPECT_CALL(*widget_scheduler_delegate_,
              RequestBeginMainFrameNotExpected(true))
      .Times(0);
  EXPECT_CALL(*delegate1, RequestBeginMainFrameNotExpected(true)).Times(0);
  EXPECT_CALL(*delegate2, RequestBeginMainFrameNotExpected(true)).Times(1);

  SimulateInitializingCompositingWithTask(&widget_scheduler2, delegate2.get());
  Mock::VerifyAndClearExpectations(widget_scheduler_delegate_.get());
  Mock::VerifyAndClearExpectations(delegate1.get());
  Mock::VerifyAndClearExpectations(delegate2.get());

  widget_scheduler1->WillShutdown();
  widget_scheduler1->Shutdown();
  widget_scheduler2->WillShutdown();
  widget_scheduler2->Shutdown();
}

TEST_F(MainThreadSchedulerImplTest, LongIdlePeriodAfterWidgetShutdown) {
  // Simulate creating a popup window, which has a separate widget scheduler.
  auto delegate = std::make_unique<NiceMock<MockWidgetSchedulerDelegate>>();
  scoped_refptr<WidgetScheduler> popup_widget_scheduler;
  SimulateInitializingCompositingWithTask(&popup_widget_scheduler,
                                          delegate.get());

  // Simulate queuing an idle task so the compositor signals are requested.
  scheduler_->OnPendingTasksChanged(true);
  base::RunLoop().RunUntilIdle();

  // The user is idle, both widgets stop pumping frames.
  const IdleHelper& idle_helper = scheduler_->GetIdleHelperForTesting();
  EXPECT_FALSE(idle_helper.IsInIdlePeriod());
  widget_scheduler_->BeginFrameNotExpectedSoon();
  EXPECT_TRUE(idle_helper.IsInLongIdlePeriod());
  popup_widget_scheduler->BeginFrameNotExpectedSoon();
  EXPECT_TRUE(idle_helper.IsInLongIdlePeriod());

  // The user makes a selection on the popup, which triggers frames, followed by
  // the popup closing.
  DoMainFrame(popup_widget_scheduler.get());
  EXPECT_TRUE(idle_helper.IsInIdlePeriod());
  EXPECT_FALSE(idle_helper.IsInLongIdlePeriod());

  // The popup closes, but the main frame doesn't need to repaint. The scheduler
  // should be in a long idle period since the remaining widget scheduler is
  // idle.
  popup_widget_scheduler->WillShutdown();
  popup_widget_scheduler->Shutdown();
  EXPECT_TRUE(idle_helper.IsInIdlePeriod());
  EXPECT_TRUE(idle_helper.IsInLongIdlePeriod());
}

TEST_F(MainThreadSchedulerImplTest, LongIdlePeriodAfterWidgetShutdown_Hidden) {
  // Simulate creating a second page, which has a separate widget scheduler.
  auto delegate = std::make_unique<NiceMock<MockWidgetSchedulerDelegate>>();
  scoped_refptr<WidgetScheduler> second_widget_scheduler;
  SimulateInitializingCompositingWithTask(&second_widget_scheduler,
                                          delegate.get());

  // Simulate queuing an idle task so the compositor signals are requested.
  scheduler_->OnPendingTasksChanged(true);
  base::RunLoop().RunUntilIdle();

  // Simulate both widgets going idle.
  const IdleHelper& idle_helper = scheduler_->GetIdleHelperForTesting();
  EXPECT_FALSE(idle_helper.IsInIdlePeriod());
  widget_scheduler_->BeginFrameNotExpectedSoon();
  second_widget_scheduler->BeginFrameNotExpectedSoon();
  EXPECT_TRUE(idle_helper.IsInLongIdlePeriod());

  // Both pages become hidden, which starts a limited-duration long idle period.
  scheduler_->SetAllRenderWidgetsHidden(true);
  EXPECT_TRUE(idle_helper.IsInLongIdlePeriod());
  task_environment_.FastForwardBy(end_idle_when_hidden_delay() +
                                  base::Milliseconds(10));
  EXPECT_FALSE(idle_helper.IsInIdlePeriod());
  EXPECT_FALSE(idle_helper.IsInLongIdlePeriod());

  // Close one of the pages while in the background, which shouldn't restart
  // long idle periods because the renderer is still backgrounded.
  second_widget_scheduler->WillShutdown();
  second_widget_scheduler->Shutdown();
  EXPECT_FALSE(idle_helper.IsInIdlePeriod());
  EXPECT_FALSE(idle_helper.IsInLongIdlePeriod());
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(MainThreadSchedulerImplTest, PauseTimersForAndroidWebView) {
  // Tasks in some queues don't fire when the throttleable queues are paused.
  Vector<String> run_order;
  PostTestTasks(&run_order, "D1 C1 L1 I1 T1");
  scheduler_->PauseTimersForAndroidWebView();
  EnableIdleTasks();
  task_environment_.FastForwardUntilNoTasksRemain();
  EXPECT_THAT(run_order, testing::ElementsAre("D1", "C1", "L1", "I1"));
  // The rest queued tasks fire when the throttleable queues are resumed.
  run_order.clear();
  scheduler_->ResumeTimersForAndroidWebView();
  task_environment_.FastForwardUntilNoTasksRemain();
  EXPECT_THAT(run_order, testing::ElementsAre("T1"));
}
#endif  // BUILDFLAG(IS_ANDROID)

TEST_F(MainThreadSchedulerImplTest, FreezesCompositorQueueWhenAllPagesFrozen) {
  main_frame_scheduler_.reset();
  page_scheduler_.reset();

  std::unique_ptr<PageScheduler> sched_1 =
      agent_group_scheduler_->CreatePageScheduler(nullptr);
  sched_1->SetPageVisible(false);
  std::unique_ptr<PageScheduler> sched_2 =
      agent_group_scheduler_->CreatePageScheduler(nullptr);
  sched_2->SetPageVisible(false);

  Vector<String> run_order;

  sched_1->SetPageVisible(false);
  sched_1->SetPageFrozen(true);
  PostTestTasks(&run_order, "D1 C1");
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("D1", "C1"));

  run_order.clear();
  sched_2->SetPageFrozen(true);
  PostTestTasks(&run_order, "D2 C2");
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("D2"));

  run_order.clear();
  std::unique_ptr<PageScheduler> sched_3 =
      agent_group_scheduler_->CreatePageScheduler(nullptr);
  sched_3->SetPageVisible(false);
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("C2"));

  run_order.clear();
  PostTestTasks(&run_order, "D3 C3");
  sched_3.reset();
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("D3"));

  run_order.clear();
  sched_1.reset();
  sched_2.reset();
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("C3"));
}

class MainThreadSchedulerImplWithInitalVirtualTimeTest
    : public MainThreadSchedulerImplTest {
 public:
  MainThreadSchedulerImplWithInitalVirtualTimeTest()
      : MainThreadSchedulerImplTest(
            base::test::TaskEnvironment::TimeSource::SYSTEM_TIME) {}

  void SetUp() override {
    auto* main_thread_scheduler = task_environment_.GetMainThreadScheduler();
    main_thread_scheduler->EnableVirtualTime(
        /* initial_time= */ base::Time::FromMillisecondsSinceUnixEpoch(
            1000000.0));
    main_thread_scheduler->SetVirtualTimePolicy(
        VirtualTimeController::VirtualTimePolicy::kPause);
    Initialize(main_thread_scheduler);
    // Used to reset the thread type, since tests can change it.
  }
};

TEST_F(MainThreadSchedulerImplWithInitalVirtualTimeTest, VirtualTimeOverride) {
  EXPECT_TRUE(scheduler_->IsVirtualTimeEnabled());
  EXPECT_EQ(VirtualTimeController::VirtualTimePolicy::kPause,
            scheduler_->GetVirtualTimePolicyForTest());
  EXPECT_EQ(base::Time::Now(),
            base::Time::FromMillisecondsSinceUnixEpoch(1000000.0));
}

TEST_F(MainThreadSchedulerImplTest, CompositingAfterInput) {
  Vector<String> run_order;

  // Input tasks don't cause compositor tasks to be prioritized unless an input
  // event was handled.
  PostTestTasks(&run_order, "P1 T1 C1 C2");
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("P1", "T1", "C1", "C2"));
  run_order.clear();

  // Tasks with input events cause compositor tasks to be prioritized until a
  // BeginMainFrame runs.
  PostTestTasks(&run_order, "T1 P1 PD1 C1 C2 CM1 C2 T2 CM2");
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("P1", "PD1", "C1", "C2", "CM1",
                                              "T1", "C2", "T2", "CM2"));
  run_order.clear();

  // Input tasks and compositor tasks will be interleaved because they have the
  // same priority.
  PostTestTasks(&run_order, "T1 PD1 C1 PD2 C2 CM1");
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order,
              testing::ElementsAre("PD1", "C1", "PD2", "C2", "CM1", "T1"));
  run_order.clear();
}

TEST_F(MainThreadSchedulerImplTest,
       CompositorNotPrioritizedAfterContinuousInput) {
  Vector<String> run_order;

  // rAF-aligned input should not cause the next frame to be prioritized.
  PostTestTasks(&run_order, "P1 T1 CI1 T2 CI2 T3 CM1");
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("P1", "T1", "CI1", "T2", "CI2",
                                              "T3", "CM1"));
  run_order.clear();

  // Continuous input that runs outside of rAF should not cause the next frame
  // to be prioritized.
  PostTestTasks(&run_order, "PC1 T1 CM1 T2 CM2");
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("PC1", "T1", "CM1", "T2", "CM2"));
  run_order.clear();
}

TEST_F(MainThreadSchedulerImplTest,
       CompositorNotPrioritizedAfterContinuousInputTasks) {
  Vector<String> run_order;

  input_task_runner_->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        scheduler_->DidHandleInputEventOnMainThread(
            FakeInputEvent(WebInputEvent::Type::kMouseLeave),
            WebInputEventResult::kHandledApplication,
            /*is_frame_expected=*/true);
        run_order.push_back("I1");
      }));
  PostTestTasks(&run_order, "D1 D2 CM1");
  base::RunLoop().RunUntilIdle();

  EXPECT_THAT(run_order, testing::ElementsAre("I1", "D1", "D2", "CM1"));

  run_order.clear();
  input_task_runner_->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        scheduler_->DidHandleInputEventOnMainThread(
            FakeInputEvent(WebInputEvent::Type::kTouchMove),
            WebInputEventResult::kHandledApplication,
            /*is_frame_expected=*/true);
        run_order.push_back("I1");
      }));
  PostTestTasks(&run_order, "D1 D2 CM1");
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("I1", "D1", "D2", "CM1"));
}

TEST_F(MainThreadSchedulerImplTest, TaskQueueReferenceClearedOnShutdown) {
  // Ensure that the scheduler clears its references to a task queue after
  // |shutdown| and doesn't try to update its policies.
  scoped_refptr<MainThreadTaskQueue> queue1 =
      scheduler_->NewThrottleableTaskQueueForTest(nullptr);
  scoped_refptr<MainThreadTaskQueue> queue2 =
      scheduler_->NewThrottleableTaskQueueForTest(nullptr);

  EXPECT_TRUE(queue1->IsQueueEnabled());
  EXPECT_TRUE(queue2->IsQueueEnabled());

  scheduler_->OnShutdownTaskQueue(queue1);

  auto pause_handle = scheduler_->PauseScheduler();

  // queue2 should be disabled, as it is a regular queue and nothing should
  // change for queue1 because it was shut down.
  EXPECT_TRUE(queue1->IsQueueEnabled());
  EXPECT_FALSE(queue2->IsQueueEnabled());
}

TEST_F(MainThreadSchedulerImplTest, MicrotaskCheckpointTiming) {
  base::RunLoop().RunUntilIdle();

  base::TimeTicks start_time = Now();
  RecordingTaskTimeObserver observer;

  const base::TimeDelta kTaskTime = base::Milliseconds(100);
  const base::TimeDelta kMicrotaskTime = base::Milliseconds(200);
  default_task_runner_->PostTask(
      FROM_HERE,
      blink::BindOnce(&MainThreadSchedulerImplTest::AdvanceMockTickClockBy,
                      base::Unretained(this), kTaskTime));
  scheduler_->on_microtask_checkpoint_ =
      blink::BindOnce(&MainThreadSchedulerImplTest::AdvanceMockTickClockBy,
                      base::Unretained(this), kMicrotaskTime);

  scheduler_->AddTaskTimeObserver(&observer);
  base::RunLoop().RunUntilIdle();
  scheduler_->RemoveTaskTimeObserver(&observer);

  // Expect that the duration of microtask is counted as a part of the preceding
  // task.
  ASSERT_EQ(1u, observer.result().size());
  EXPECT_EQ(start_time, observer.result().front().first);
  EXPECT_EQ(start_time + kTaskTime + kMicrotaskTime,
            observer.result().front().second);
}

TEST_F(MainThreadSchedulerImplTest, NonWakingTaskQueue) {
  std::vector<std::pair<std::string, base::TimeTicks>> log;
  base::TimeTicks start = scheduler_->NowTicks();

  scheduler_->DefaultTaskQueue()->GetTaskRunnerWithDefaultTaskType()->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](std::vector<std::pair<std::string, base::TimeTicks>>* log,
             const base::TickClock* clock) {
            log->emplace_back("regular (immediate)", clock->NowTicks());
          },
          &log, scheduler_->GetTickClock()));
  scheduler_->NonWakingTaskRunner()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(
          [](std::vector<std::pair<std::string, base::TimeTicks>>* log,
             const base::TickClock* clock) {
            log->emplace_back("non-waking", clock->NowTicks());
          },
          &log, scheduler_->GetTickClock()),
      base::Seconds(3));
  scheduler_->DefaultTaskQueue()
      ->GetTaskRunnerWithDefaultTaskType()
      ->PostDelayedTask(
          FROM_HERE,
          base::BindOnce(
              [](std::vector<std::pair<std::string, base::TimeTicks>>* log,
                 const base::TickClock* clock) {
                log->emplace_back("regular (delayed)", clock->NowTicks());
              },
              &log, scheduler_->GetTickClock()),
          base::Seconds(5));

  task_environment_.FastForwardUntilNoTasksRemain();

  // Check that the non-waking task runner didn't generate an unnecessary
  // wake-up.
  // Note: the exact order of these tasks is not fixed and depends on the time
  // domain iteration order.
  EXPECT_THAT(
      log, testing::UnorderedElementsAre(
               std::make_pair("regular (immediate)", start),
               std::make_pair("non-waking", start + base::Seconds(5)),
               std::make_pair("regular (delayed)", start + base::Seconds(5))));
}

TEST_F(MainThreadSchedulerImplTest, FindInPageTasksAreVeryHighPriority) {
  Vector<String> run_order;
  PostTestTasks(&run_order, "D1 D2 D3 F1 F2 F3");
  EnableIdleTasks();
  EXPECT_EQ(
      scheduler_->find_in_page_priority(),
      FindInPageBudgetPoolController::kFindInPageBudgetNotExhaustedPriority);
  base::RunLoop().RunUntilIdle();
  // Find-in-page tasks have very high task priority, so we will do them before
  // the default tasks.
  EXPECT_THAT(run_order,
              testing::ElementsAre("F1", "F2", "F3", "D1", "D2", "D3"));
}

TEST_F(MainThreadSchedulerImplTest, FindInPageTasksChangeToNormalPriority) {
  EXPECT_EQ(
      scheduler_->find_in_page_priority(),
      FindInPageBudgetPoolController::kFindInPageBudgetNotExhaustedPriority);
  EnableIdleTasks();
  // Simulate a really long find-in-page task that takes 30% of CPU time
  // (300ms out of 1000 ms).
  base::TimeTicks task_start_time = Now();
  base::TimeTicks task_end_time = task_start_time + base::Milliseconds(300);
  FakeTask fake_task;
  fake_task.set_enqueue_order(
      base::sequence_manager::EnqueueOrder::FromIntForTesting(42));
  FakeTaskTiming task_timing(task_start_time, task_end_time);
  scheduler_->OnTaskStarted(find_in_page_task_queue(), fake_task, task_timing);
  AdvanceMockTickClockTo(task_start_time + base::Milliseconds(1000));
  scheduler_->OnTaskCompleted(find_in_page_task_queue()->AsWeakPtr(), fake_task,
                              &task_timing, nullptr);

  // Now the find-in-page tasks have normal priority (same priority as default
  // tasks, so we will do them in order).
  EXPECT_EQ(scheduler_->find_in_page_priority(),
            FindInPageBudgetPoolController::kFindInPageBudgetExhaustedPriority);
  Vector<String> run_order;
  PostTestTasks(&run_order, "D1 D2 F1 F2 D3 F3");

  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order,
              testing::ElementsAre("D1", "D2", "F1", "F2", "D3", "F3"));
}

TEST_F(MainThreadSchedulerImplTest,
       TestCompositorPolicy_CompositorStaysAtNormalPriority) {
  Vector<String> run_order;
  PostTestTasks(&run_order, "I1 D1 C1 D2 C2 P1");

  DoMainFrame();
  EnableIdleTasks();
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order,
              testing::ElementsAre("P1", "D1", "C1", "D2", "C2", "I1"));
  EXPECT_EQ(UseCase::kNone, CurrentUseCase());
}

TEST_F(MainThreadSchedulerImplTest,
       TestCompositorPolicy_FirstCompositorTaskSetToVeryHighPriority) {
  AdvanceTimeWithTask(
      MainThreadSchedulerImpl::kDefaultRenderingStarvationThreshold);

  Vector<String> run_order;
  PostTestTasks(&run_order, "D1 C1 D2 C2 P1");

  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("P1", "C1", "C2", "D1", "D2"));
  EXPECT_EQ(UseCase::kNone, CurrentUseCase());

  // The next compositor task is the BeginMainFrame, after which the priority is
  // returned to normal.
  PostTestTasks(&run_order, "CM");
  base::RunLoop().RunUntilIdle();

  run_order.clear();
  PostTestTasks(&run_order, "C1 D1 D2 C2 P1");

  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("P1", "C1", "D1", "D2", "C2"));
  EXPECT_EQ(UseCase::kNone, CurrentUseCase());
}

TEST_F(MainThreadSchedulerImplTest,
       TestCompositorPolicy_FirstCompositorTaskStaysAtNormalPriority) {
  // A short task should not cause compositor tasks to be prioritized.
  AdvanceTimeWithTask(base::Milliseconds(5));

  Vector<String> run_order;
  PostTestTasks(&run_order, "I1 D1 C1 D2 C2 P1");

  EnableIdleTasks();
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order,
              testing::ElementsAre("P1", "D1", "C1", "D2", "C2", "I1"));
  EXPECT_EQ(UseCase::kNone, CurrentUseCase());
}

TEST_F(MainThreadSchedulerImplTest, ThrottleHandleThrottlesQueue) {
  EXPECT_FALSE(throttleable_task_queue()->IsThrottled());
  {
    MainThreadTaskQueue::ThrottleHandle handle =
        throttleable_task_queue()->Throttle();
    EXPECT_TRUE(throttleable_task_queue()->IsThrottled());
    {
      MainThreadTaskQueue::ThrottleHandle handle_2 =
          throttleable_task_queue()->Throttle();
      EXPECT_TRUE(throttleable_task_queue()->IsThrottled());
    }
    EXPECT_TRUE(throttleable_task_queue()->IsThrottled());
  }
  EXPECT_FALSE(throttleable_task_queue()->IsThrottled());
}

class ThreadedScrollPreventRenderingStarvationTest
    : public MainThreadSchedulerImplTest {
 public:
  static constexpr base::TimeDelta StarvationThreshold() {
    return MainThreadSchedulerImpl::kDefaultRenderingStarvationThreshold;
  }
};

TEST_F(ThreadedScrollPreventRenderingStarvationTest, CompositorPriority) {
  SimulateEnteringCompositorGestureUseCase();

  // Compositor task queues should initially have low priority.
  Vector<String> run_order;
  PostTestTasks(&run_order, "D1 C1 D2 C2");
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("D1", "D2", "C1", "C2"));
  EXPECT_EQ(UseCase::kCompositorGesture, CurrentUseCase());

  // The priority should remain low up to the timeout.
  AdvanceTimeWithTask(StarvationThreshold() - base::Milliseconds(1));
  // The policy has a max duration, so simulate a longer scroll (multiple
  // updates) with another scroll start.
  SimulateEnteringCompositorGestureUseCase();

  run_order.clear();
  PostTestTasks(&run_order, "D1 D2 C1 C2");
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("D1", "D2", "C1", "C2"));
  EXPECT_EQ(UseCase::kCompositorGesture, CurrentUseCase());

  // Reaching the configurable delay should boost the compositor TQ priority
  // until the next frame.
  run_order.clear();
  AdvanceTimeWithTask(base::Milliseconds(1));
  PostTestTasks(&run_order, "D1 C1 D2 C2");
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("C1", "C2", "D1", "D2"));
  EXPECT_EQ(UseCase::kCompositorGesture, CurrentUseCase());

  // The next BeginMainFrame (CM1) should reset the frame delay counter so that
  // the compositor task queues drop back down to low priority.
  PostTestTasks(&run_order, "CM1");
  base::RunLoop().RunUntilIdle();

  run_order.clear();
  PostTestTasks(&run_order, "D1 C1 D2 C2");
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("D1", "D2", "C1", "C2"));
  EXPECT_EQ(UseCase::kCompositorGesture, CurrentUseCase());
}

TEST_F(ThreadedScrollPreventRenderingStarvationTest,
       CompositorPriorityWithRenderBlockingTaskStarvation) {
  // The starved-by-render-blocking-tasks bit isn't cleared when we change use
  // cases, so start out in scrolling use case.
  SimulateEnteringCompositorGestureUseCase();
  SimulateRenderBlockingTask(
      MainThreadSchedulerImpl::kRenderBlockingStarvationThreshold);

  // The use case will have been cleared because the policy timeout will have
  // been reached.
  SimulateEnteringCompositorGestureUseCase();

  Vector<String> run_order;
  PostTestTasks(&run_order, "D1 C1 D2 R1 C2");
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(UseCase::kCompositorGesture, CurrentUseCase());

  EXPECT_THAT(run_order, testing::ElementsAre("C1", "R1", "C2", "D1", "D2"));
}

TEST_F(MainThreadSchedulerImplTest, RenderBlockingTaskPriority) {
  Vector<String> run_order;
  PostTestTasks(&run_order, "D1 CM1 R1 R2 R3");
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("R1", "R2", "R3", "D1", "CM1"));
}

TEST_F(MainThreadSchedulerImplTest, RenderBlockingAndDiscreteInput) {
  Vector<String> run_order;
  PostTestTasks(&run_order, "D1 CM1 R1 PD1 R2 R3");
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order,
              testing::ElementsAre("PD1", "CM1", "R1", "R2", "R3", "D1"));
}

TEST_F(MainThreadSchedulerImplTest, RenderBlockingStarvationPrevention) {
  SimulateRenderBlockingTask(
      MainThreadSchedulerImpl::kRenderBlockingStarvationThreshold);
  Vector<String> run_order;
  PostTestTasks(&run_order, "D1 R1 CM1 R2 R3");
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("R1", "CM1", "R2", "R3", "D1"));
}

TEST_F(MainThreadSchedulerImplTest,
       RenderBlockingStarvationPreventionAffectsCompositorGestures) {
  SimulateEnteringCompositorGestureUseCase();
  SimulateRenderBlockingTask(
      MainThreadSchedulerImpl::kRenderBlockingStarvationThreshold);

  // The use case will have been cleared because the policy timeout will have
  // been reached.
  SimulateEnteringCompositorGestureUseCase();

  Vector<String> run_order;
  PostTestTasks(&run_order, "D1 R1 CM1 R2 R3");
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(UseCase::kCompositorGesture, CurrentUseCase());
  EXPECT_THAT(run_order, testing::ElementsAre("R1", "CM1", "R2", "R3", "D1"));
}

TEST_F(MainThreadSchedulerImplTest, DetachRunningTaskQueue) {
  scoped_refptr<MainThreadTaskQueue> queue =
      scheduler_->NewThrottleableTaskQueueForTest(nullptr);
  base::WeakPtr<MainThreadTaskQueue> weak_queue = queue->AsWeakPtr();
  scoped_refptr<base::SingleThreadTaskRunner> task_runner =
      queue->GetTaskRunnerWithDefaultTaskType();
  queue = nullptr;

  task_runner->PostTask(FROM_HERE, base::BindLambdaForTesting([&]() {
                          weak_queue->DetachTaskQueue();
                        }));

  EXPECT_TRUE(weak_queue);
  // `queue` is deleted while running its last task, but sequence manager should
  // keep the underlying queue alive while its needed, so this shouldn't crash.
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(weak_queue);
}

TEST_F(MainThreadSchedulerImplTest, PrioritizeUrgentMessageIPCTasks) {
  Vector<String> run_order;
  PostTestTasks(&run_order, "T1 D1 T2");
  // Default TQ tasks after this are prioritized until the there are no more
  // pending urgent messages, which happens in the "D5" task.
  default_task_runner_->PostTask(FROM_HERE, base::BindLambdaForTesting([&]() {
                                   run_order.push_back("D2a");
                                   scheduler_->OnUrgentMessageReceived();
                                 }));
  default_task_runner_->PostTask(FROM_HERE, base::BindLambdaForTesting([&]() {
                                   run_order.push_back("D2b");
                                   scheduler_->OnUrgentMessageReceived();
                                 }));
  default_task_runner_->PostTask(FROM_HERE, base::BindLambdaForTesting([&]() {
                                   run_order.push_back("D2c");
                                   scheduler_->OnUrgentMessageProcessed();
                                 }));
  PostTestTasks(&run_order, "T3 T4 T5 D3 D4");
  default_task_runner_->PostTask(FROM_HERE, base::BindLambdaForTesting([&]() {
                                   run_order.push_back("D5");
                                   scheduler_->OnUrgentMessageProcessed();
                                 }));
  PostTestTasks(&run_order, "T6 D6");

  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order,
              testing::ElementsAre("T1", "D1", "T2", "D2a", "D2b", "D2c", "D3",
                                   "D4", "D5", "T3", "T4", "T5", "T6", "D6"));
}

TEST_F(MainThreadSchedulerImplTest, UrgentMessageAndCompositorPriority) {
  Vector<String> run_order;
  PostTestTasks(&run_order, "T1 T2 D1 PD1 C1");
  // Simulate receiving an urgent message while running a BeginMainFrame to make
  // sure the policy reflects both.
  compositor_task_runner_->PostTask(FROM_HERE,
                                    base::BindLambdaForTesting([&]() {
                                      scheduler_->OnUrgentMessageReceived();
                                      DoMainFrame();
                                      run_order.push_back("CM");
                                    }));
  PostTestTasks(&run_order, "C2 C3 D2");

  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("PD1", "C1", "CM", "D1", "D2",
                                              "T1", "T2", "C2", "C3"));
}

class MainThreadSchedulerPerformanceScenarioTest
    : public MainThreadSchedulerImplTest {
 protected:
  // Convenience aliases
  using PerformanceScenarioObserverList =
      performance_scenarios::PerformanceScenarioObserverList;
  using PerformanceScenarioTestHelper =
      performance_scenarios::PerformanceScenarioTestHelper;

  using PerformanceScenarioObserver =
      performance_scenarios::PerformanceScenarioObserver;
  using MatchingScenarioObserver =
      performance_scenarios::MatchingScenarioObserver;

  using ScenarioScope = performance_scenarios::ScenarioScope;
  using ScenarioPattern = performance_scenarios::ScenarioPattern;
  using LoadingScenario = performance_scenarios::LoadingScenario;
  using InputScenario = performance_scenarios::InputScenario;

  class MockPerformanceScenarioObserver : public PerformanceScenarioObserver {
   public:
    MockPerformanceScenarioObserver() {
      PerformanceScenarioObserverList::GetForScope(
          ScenarioScope::kCurrentProcess)
          ->AddObserver(this);
    }

    ~MockPerformanceScenarioObserver() override {
      PerformanceScenarioObserverList::GetForScope(
          ScenarioScope::kCurrentProcess)
          ->RemoveObserver(this);
    }

    MOCK_METHOD(void,
                OnLoadingScenarioChanged,
                (ScenarioScope scope,
                 LoadingScenario old_scenario,
                 LoadingScenario new_scenario),
                (override));
    MOCK_METHOD(void,
                OnInputScenarioChanged,
                (ScenarioScope scope,
                 InputScenario old_scenario,
                 InputScenario new_scenario),
                (override));
  };
  using StrictMockPerformanceScenarioObserver =
      ::testing::StrictMock<MockPerformanceScenarioObserver>;

  class MockMatchingScenarioObserver : public MatchingScenarioObserver {
   public:
    explicit MockMatchingScenarioObserver(ScenarioPattern pattern)
        : MatchingScenarioObserver(pattern) {
      PerformanceScenarioObserverList::GetForScope(
          ScenarioScope::kCurrentProcess)
          ->AddMatchingObserver(this);
    }

    ~MockMatchingScenarioObserver() override {
      PerformanceScenarioObserverList::GetForScope(
          ScenarioScope::kCurrentProcess)
          ->RemoveMatchingObserver(this);
    }

    MOCK_METHOD(void,
                OnScenarioMatchChanged,
                (ScenarioScope scope, bool matches_pattern),
                (override));
  };
  using StrictMockMatchingScenarioObserver =
      ::testing::StrictMock<MockMatchingScenarioObserver>;

  void SetUp() override {
    MainThreadSchedulerImplTest::SetUp();

    // Ensure scenarios start in a known state.
    ASSERT_EQ(performance_scenarios::GetLoadingScenario(
                  ScenarioScope::kCurrentProcess)
                  ->load(std::memory_order_relaxed),
              LoadingScenario::kNoPageLoading);
    ASSERT_EQ(
        performance_scenarios::GetInputScenario(ScenarioScope::kCurrentProcess)
            ->load(std::memory_order_relaxed),
        InputScenario::kNoInput);
    ASSERT_TRUE(performance_scenarios::CurrentScenariosMatch(
        ScenarioScope::kCurrentProcess,
        performance_scenarios::kDefaultIdleScenarios));
  }

  void SetLoadingScenario(LoadingScenario scenario) {
    // Don't notify from the test helper. MainThreadSchedulerImpl should notice
    // the change and notify observers.
    performance_scenario_helper_->SetLoadingScenario(
        ScenarioScope::kCurrentProcess, scenario,
        /*notify=*/false);
  }

  void SetInputScenario(InputScenario scenario) {
    // Don't notify from the test helper. MainThreadSchedulerImpl should notice
    // the change and notify observers.
    performance_scenario_helper_->SetInputScenario(
        ScenarioScope::kCurrentProcess, scenario,
        /*notify=*/false);
  }

 private:
  std::unique_ptr<PerformanceScenarioTestHelper> performance_scenario_helper_ =
      PerformanceScenarioTestHelper::Create();
};

TEST_F(MainThreadSchedulerPerformanceScenarioTest, NoChange) {
  StrictMockPerformanceScenarioObserver mock_scenario_observer;
  StrictMockMatchingScenarioObserver mock_matching_observer(
      performance_scenarios::kDefaultIdleScenarios);

  // Posting a task without updating any scenarios shouldn't notify observers.
  Vector<String> run_order;
  PostTestTasks(&run_order, "D1");
  base::RunLoop().RunUntilIdle();
}

TEST_F(MainThreadSchedulerPerformanceScenarioTest, LoadingScenario) {
  StrictMockPerformanceScenarioObserver mock_scenario_observer;
  StrictMockMatchingScenarioObserver mock_matching_observer(
      performance_scenarios::kDefaultIdleScenarios);

  // kVisiblePageLoading doesn't match the "idle" scenario.
  EXPECT_CALL(mock_scenario_observer,
              OnLoadingScenarioChanged(ScenarioScope::kCurrentProcess,
                                       LoadingScenario::kNoPageLoading,
                                       LoadingScenario::kVisiblePageLoading));
  EXPECT_CALL(mock_matching_observer,
              OnScenarioMatchChanged(ScenarioScope::kCurrentProcess, false));

  SetLoadingScenario(LoadingScenario::kVisiblePageLoading);

  // Observers should be notified when the next task is processed.
  Vector<String> run_order;
  PostTestTasks(&run_order, "D1");
  base::RunLoop().RunUntilIdle();
  ::testing::Mock::VerifyAndClearExpectations(&mock_scenario_observer);
  ::testing::Mock::VerifyAndClearExpectations(&mock_matching_observer);

  // kFocusedPageLoading also doesn't match the "idle" scenario so the matching
  // observer shouldn't be notified again.
  EXPECT_CALL(mock_scenario_observer,
              OnLoadingScenarioChanged(ScenarioScope::kCurrentProcess,
                                       LoadingScenario::kVisiblePageLoading,
                                       LoadingScenario::kFocusedPageLoading));

  SetLoadingScenario(LoadingScenario::kFocusedPageLoading);

  // Observers should be notified when the next task is processed.
  PostTestTasks(&run_order, "D1");
  base::RunLoop().RunUntilIdle();
}

TEST_F(MainThreadSchedulerPerformanceScenarioTest, InputScenario) {
  StrictMockPerformanceScenarioObserver mock_scenario_observer;
  StrictMockMatchingScenarioObserver mock_matching_observer(
      performance_scenarios::kDefaultIdleScenarios);

  // Any input doesn't match the "idle" scenario.
  EXPECT_CALL(
      mock_scenario_observer,
      OnInputScenarioChanged(ScenarioScope::kCurrentProcess,
                             InputScenario::kNoInput, InputScenario::kScroll));
  EXPECT_CALL(mock_matching_observer,
              OnScenarioMatchChanged(ScenarioScope::kCurrentProcess, false));

  SetInputScenario(InputScenario::kScroll);

  // Observers should be notified when the next task is processed.
  Vector<String> run_order;
  PostTestTasks(&run_order, "D1");
  base::RunLoop().RunUntilIdle();
  ::testing::Mock::VerifyAndClearExpectations(&mock_scenario_observer);
  ::testing::Mock::VerifyAndClearExpectations(&mock_matching_observer);

  // Returning to kNoInput matches the "idle" scenario again.
  EXPECT_CALL(
      mock_scenario_observer,
      OnInputScenarioChanged(ScenarioScope::kCurrentProcess,
                             InputScenario::kScroll, InputScenario::kNoInput));
  EXPECT_CALL(mock_matching_observer,
              OnScenarioMatchChanged(ScenarioScope::kCurrentProcess, true));

  SetInputScenario(InputScenario::kNoInput);

  // Observers should be notified when the next task is processed.
  PostTestTasks(&run_order, "D1");
  base::RunLoop().RunUntilIdle();
}

TEST_F(MainThreadSchedulerPerformanceScenarioTest, MultipleScenarios) {
  StrictMockPerformanceScenarioObserver mock_scenario_observer;

  StrictMockMatchingScenarioObserver mock_idle_observer(
      performance_scenarios::kDefaultIdleScenarios);

  StrictMockMatchingScenarioObserver mock_scroll_while_loading_observer(
      performance_scenarios::ScenarioPattern{
          .loading = {LoadingScenario::kFocusedPageLoading},
          .input = {InputScenario::kScroll}});

  // Make multiple updates between tasks. Only the final notification of each
  // type should be sent.
  EXPECT_CALL(mock_scenario_observer,
              OnLoadingScenarioChanged(ScenarioScope::kCurrentProcess,
                                       LoadingScenario::kNoPageLoading,
                                       LoadingScenario::kVisiblePageLoading));
  EXPECT_CALL(
      mock_scenario_observer,
      OnInputScenarioChanged(ScenarioScope::kCurrentProcess,
                             InputScenario::kNoInput, InputScenario::kScroll));
  EXPECT_CALL(mock_idle_observer,
              OnScenarioMatchChanged(ScenarioScope::kCurrentProcess, false));

  SetLoadingScenario(LoadingScenario::kVisiblePageLoading);
  // The state no longer matches kDefaultIdleScenarios.
  SetInputScenario(InputScenario::kTap);
  SetLoadingScenario(LoadingScenario::kBackgroundPageLoading);
  SetInputScenario(InputScenario::kNoInput);
  // The state now matches kDefaultIdleScenarios again.
  SetLoadingScenario(LoadingScenario::kFocusedPageLoading);
  // The state no longer matches kDefaultIdleScenarios.
  SetInputScenario(InputScenario::kScroll);
  // The state now matches the `scroll_while_loading` pattern.
  SetLoadingScenario(LoadingScenario::kVisiblePageLoading);
  // The state no longer matches the `scroll_while_loading` pattern.

  // Observers should be notified when the next task is processed.
  Vector<String> run_order;
  PostTestTasks(&run_order, "D1");
  base::RunLoop().RunUntilIdle();
  ::testing::Mock::VerifyAndClearExpectations(&mock_scenario_observer);
  ::testing::Mock::VerifyAndClearExpectations(&mock_idle_observer);
  ::testing::Mock::VerifyAndClearExpectations(
      &mock_scroll_while_loading_observer);

  // Changing to kFocusedPageLoading should now notify
  // `mock_scroll_while_loading_observer`. `mock_idle_observer` isn't notified
  // again since it didn't change.
  EXPECT_CALL(mock_scenario_observer,
              OnLoadingScenarioChanged(ScenarioScope::kCurrentProcess,
                                       LoadingScenario::kVisiblePageLoading,
                                       LoadingScenario::kFocusedPageLoading));
  EXPECT_CALL(mock_scroll_while_loading_observer,
              OnScenarioMatchChanged(ScenarioScope::kCurrentProcess, true));

  SetLoadingScenario(LoadingScenario::kFocusedPageLoading);

  // Observers should be notified when the next task is processed.
  PostTestTasks(&run_order, "D1");
  base::RunLoop().RunUntilIdle();
}

class DeferRendererTasksAfterInputTest
    : public MainThreadSchedulerImplTest,
      public ::testing::WithParamInterface<features::TaskDeferralPolicy>,
      public WebSchedulingTestHelper::Delegate {
 public:
  static std::string GetFieldTrialParamName(
      features::TaskDeferralPolicy policy) {
    switch (policy) {
      case features::TaskDeferralPolicy::kMinimalTypes:
        return "minimal-types";
      case features::TaskDeferralPolicy::kNonUserBlockingDeferrableTypes:
        return "non-user-blocking-deferrable-types";
      case features::TaskDeferralPolicy::kNonUserBlockingTypes:
        return "non-user-blocking-types";
      case features::TaskDeferralPolicy::kAllDeferrableTypes:
        return "all-deferrable-types";
      case features::TaskDeferralPolicy::kAllTypes:
        return "all-types";
    }
  }

  DeferRendererTasksAfterInputTest()
      : MainThreadSchedulerImplTest(
            {{features::kDeferRendererTasksAfterInput,
              base::FieldTrialParams(
                  {{"policy", GetFieldTrialParamName(GetParam())}})}}) {}

  void SetUp() override {
    MainThreadSchedulerImplTest::SetUp();
    web_scheduling_test_helper_ =
        std::make_unique<WebSchedulingTestHelper>(*this);
  }

  void TearDown() override {
    MainThreadSchedulerImplTest::TearDown();
    web_scheduling_test_helper_.reset();
  }

  FrameOrWorkerScheduler& GetFrameOrWorkerScheduler() override {
    return *main_frame_scheduler_.get();
  }

  scoped_refptr<base::SingleThreadTaskRunner> GetTaskRunner(
      TaskType task_type) override {
    return main_frame_scheduler_->GetTaskRunner(task_type);
  }

 protected:
  using TestTaskSpecEntry = WebSchedulingTestHelper::TestTaskSpecEntry;
  using WebSchedulingParams = WebSchedulingTestHelper::WebSchedulingParams;

  std::unique_ptr<WebSchedulingTestHelper> web_scheduling_test_helper_;
};

TEST_P(DeferRendererTasksAfterInputTest, TaskDeferral) {
  Vector<String> run_order;

  // Simulate a long idle period starting.
  scheduler_->BeginFrameNotExpectedSoon();

  // Post potentially deferrable tasks.
  Vector<TestTaskSpecEntry> test_spec = {
      {.descriptor = "F1", .type_info = TaskType::kDOMManipulation},
      {.descriptor = "F2", .type_info = TaskType::kPostedMessage},
      {.descriptor = "F3", .type_info = TaskType::kInternalMediaRealTime},
      {.descriptor = "F4", .type_info = TaskType::kJavascriptTimerImmediate},
      {.descriptor = "BG1",
       .type_info = WebSchedulingParams(
           {.queue_type = WebSchedulingQueueType::kTaskQueue,
            .priority = WebSchedulingPriority::kBackgroundPriority})},
      {.descriptor = "UV1",
       .type_info = WebSchedulingParams(
           {.queue_type = WebSchedulingQueueType::kTaskQueue,
            .priority = WebSchedulingPriority::kUserVisiblePriority})},
      {.descriptor = "UB1",
       .type_info = WebSchedulingParams(
           {.queue_type = WebSchedulingQueueType::kTaskQueue,
            .priority = WebSchedulingPriority::kUserBlockingPriority})}};
  web_scheduling_test_helper_->PostTestTasks(&run_order, test_spec);

  // The input task will run first and change the UseCase.
  PostTestTasks(&run_order, "PD1 D1 I1");

  EXPECT_EQ(CurrentUseCase(), UseCase::kNone);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(CurrentUseCase(), UseCase::kDiscreteInputResponse);

  // The main frame task will reset the UseCase and unblock the deferred queues.
  PostTestTasks(&run_order, "CM1");
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(CurrentUseCase(), UseCase::kNone);

  switch (GetParam()) {
    case features::TaskDeferralPolicy::kMinimalTypes:
      EXPECT_THAT(run_order,
                  testing::ElementsAre("PD1", "UB1", "F2", "F3", "F4", "UV1",
                                       "D1", "CM1", "F1", "BG1", "I1"));
      break;
    case features::TaskDeferralPolicy::kNonUserBlockingDeferrableTypes:
      EXPECT_THAT(run_order,
                  testing::ElementsAre("PD1", "UB1", "F3", "D1", "CM1", "F1",
                                       "F2", "F4", "UV1", "BG1", "I1"));
      break;
    case features::TaskDeferralPolicy::kAllDeferrableTypes:
      EXPECT_THAT(run_order,
                  testing::ElementsAre("PD1", "F3", "D1", "CM1", "UB1", "F1",
                                       "F2", "F4", "UV1", "BG1", "I1"));
      break;
    case features::TaskDeferralPolicy::kNonUserBlockingTypes:
      EXPECT_THAT(run_order,
                  testing::ElementsAre("PD1", "UB1", "D1", "CM1", "F1", "F2",
                                       "F3", "F4", "UV1", "BG1", "I1"));
      break;
    case features::TaskDeferralPolicy::kAllTypes:
      EXPECT_THAT(run_order,
                  testing::ElementsAre("PD1", "D1", "CM1", "UB1", "F1", "F2",
                                       "F3", "F4", "UV1", "BG1", "I1"));
      break;
  }
}

TEST_P(DeferRendererTasksAfterInputTest, DynamicPriorityTaskDeferral) {
  Vector<String> run_order;

  PostTestTasks(&run_order, "PD1");
  EXPECT_EQ(CurrentUseCase(), UseCase::kNone);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(CurrentUseCase(), UseCase::kDiscreteInputResponse);
  EXPECT_THAT(run_order, testing::ElementsAre("PD1"));

  // Post potentially deferrable tasks.
  Vector<TestTaskSpecEntry> test_spec = {
      {.descriptor = "UV1",
       .type_info = WebSchedulingParams(
           {.queue_type = WebSchedulingQueueType::kTaskQueue,
            .priority = WebSchedulingPriority::kUserVisiblePriority})},
      {.descriptor = "UB1",
       .type_info = WebSchedulingParams(
           {.queue_type = WebSchedulingQueueType::kTaskQueue,
            .priority = WebSchedulingPriority::kUserBlockingPriority})}};
  web_scheduling_test_helper_->PostTestTasks(&run_order, test_spec);

  web_scheduling_test_helper_
      ->GetWebSchedulingTaskQueue(WebSchedulingQueueType::kTaskQueue,
                                  WebSchedulingPriority::kUserBlockingPriority)
      ->SetPriority(WebSchedulingPriority::kBackgroundPriority);
  web_scheduling_test_helper_
      ->GetWebSchedulingTaskQueue(WebSchedulingQueueType::kTaskQueue,
                                  WebSchedulingPriority::kUserVisiblePriority)
      ->SetPriority(WebSchedulingPriority::kUserBlockingPriority);

  // Run whatever isn't deferrable.
  base::RunLoop().RunUntilIdle();

  // The main frame task will reset the UseCase and unblock the deferred queues.
  PostTestTasks(&run_order, "CM1");
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(CurrentUseCase(), UseCase::kNone);

  // UB1, which is now background priority, should be deferred by every policy.
  // UV1, which is now user-blocking priority, will should only be deferred for
  // the all-types and all-deferrable policies.
  switch (GetParam()) {
    case features::TaskDeferralPolicy::kMinimalTypes:
    case features::TaskDeferralPolicy::kNonUserBlockingDeferrableTypes:
    case features::TaskDeferralPolicy::kNonUserBlockingTypes:
      EXPECT_THAT(run_order, testing::ElementsAre("PD1", "UV1", "CM1", "UB1"));
      break;
    case features::TaskDeferralPolicy::kAllDeferrableTypes:
    case features::TaskDeferralPolicy::kAllTypes:
      EXPECT_THAT(run_order, testing::ElementsAre("PD1", "CM1", "UV1", "UB1"));
      break;
  }
}

TEST_P(DeferRendererTasksAfterInputTest, TaskDeferralTimeout) {
  Vector<String> run_order;

  Vector<TestTaskSpecEntry> test_spec = {
      {.descriptor = "F1", .type_info = TaskType::kDOMManipulation}};
  web_scheduling_test_helper_->PostTestTasks(&run_order, test_spec);

  PostTestTasks(&run_order, "PD1 D1");
  EXPECT_EQ(CurrentUseCase(), UseCase::kNone);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(CurrentUseCase(), UseCase::kDiscreteInputResponse);
  EXPECT_THAT(run_order, testing::ElementsAre("PD1", "D1"));

  // Simulate reaching the discrete input deferral timeout.
  run_order.clear();
  task_environment_.FastForwardBy(base::Milliseconds(50));
  EXPECT_EQ(CurrentUseCase(), UseCase::kNone);
  EXPECT_THAT(run_order, testing::ElementsAre("F1"));
}

TEST_P(DeferRendererTasksAfterInputTest,
       DiscreteInputUseCaseDependsOnFrameRequested) {
  input_task_runner_->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        scheduler_->DidHandleInputEventOnMainThread(
            FakeInputEvent(WebInputEvent::Type::kMouseUp),
            WebInputEventResult::kHandledApplication,
            /*is_frame_expected=*/false);
      }));
  EXPECT_EQ(CurrentUseCase(), UseCase::kNone);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(CurrentUseCase(), UseCase::kNone);

  input_task_runner_->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        scheduler_->DidHandleInputEventOnMainThread(
            FakeInputEvent(WebInputEvent::Type::kMouseUp),
            WebInputEventResult::kHandledApplication,
            /*is_frame_expected=*/true);
      }));
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(CurrentUseCase(), UseCase::kDiscreteInputResponse);
}

TEST_P(DeferRendererTasksAfterInputTest,
       DiscreteInputUseCaseIgnoresContinuous) {
  input_task_runner_->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        scheduler_->DidHandleInputEventOnMainThread(
            FakeInputEvent(WebInputEvent::Type::kMouseMove),
            WebInputEventResult::kHandledApplication,
            /*is_frame_expected=*/false);
      }));
  EXPECT_EQ(CurrentUseCase(), UseCase::kNone);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(CurrentUseCase(), UseCase::kNone);
}

TEST_P(DeferRendererTasksAfterInputTest, UseCaseTimeout) {
  Vector<String> run_order;
  PostTestTasks(&run_order, "PD1");
  EXPECT_EQ(CurrentUseCase(), UseCase::kNone);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(CurrentUseCase(), UseCase::kDiscreteInputResponse);

  task_environment_.AdvanceClock(UserModel::kDiscreteInputResponseDeadline);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(CurrentUseCase(), UseCase::kNone);
}

TEST_P(DeferRendererTasksAfterInputTest, TouchStartAndDiscreteInput) {
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeTouchEvent(blink::WebInputEvent::Type::kTouchStart),
      InputEventState::EVENT_CONSUMED_BY_COMPOSITOR);
  EXPECT_EQ(ForceUpdatePolicyAndGetCurrentUseCase(), UseCase::kTouchstart);

  Vector<String> run_order;
  PostTestTasks(&run_order, "PD1");
  base::RunLoop().RunUntilIdle();
  // The touchstart use case should take precedent.
  EXPECT_EQ(CurrentUseCase(), UseCase::kTouchstart);
  EXPECT_THAT(run_order, testing::ElementsAre("PD1"));
}

TEST_P(DeferRendererTasksAfterInputTest, DiscreteInputDuringContinuousGesture) {
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kMouseDown,
                     blink::WebInputEvent::kLeftButtonDown),
      InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
  scheduler_->DidHandleInputEventOnCompositorThread(
      FakeInputEvent(blink::WebInputEvent::Type::kMouseMove,
                     blink::WebInputEvent::kLeftButtonDown),
      InputEventState::EVENT_FORWARDED_TO_MAIN_THREAD);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(CurrentUseCase(), UseCase::kMainThreadCustomInputHandling);

  // Actually handling the mousedown event should transition to discrete input.
  input_task_runner_->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        scheduler_->DidHandleInputEventOnMainThread(
            FakeInputEvent(WebInputEvent::Type::kMouseDown,
                           blink::WebInputEvent::kLeftButtonDown),
            WebInputEventResult::kHandledApplication,
            /*is_frame_expected=*/true);
      }));
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(CurrentUseCase(), UseCase::kDiscreteInputResponse);

  // Handling the mousemove shouldn't change anything. Note: This is necessary
  // to bring the pending event count to 0 so that the use case gets cleared
  // after the second timeout.
  input_task_runner_->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        scheduler_->DidHandleInputEventOnMainThread(
            FakeInputEvent(WebInputEvent::Type::kMouseMove,
                           blink::WebInputEvent::kLeftButtonDown),
            WebInputEventResult::kHandledApplication,
            /*is_frame_expected=*/true);
      }));
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(CurrentUseCase(), UseCase::kDiscreteInputResponse);

  // Fast forwarding past the discrete input policy timeout should then fall
  // back to the previous policy, since that has a longer timeout.
  EXPECT_LT(UserModel::kDiscreteInputResponseDeadline,
            UserModel::kGestureEstimationLimit);
  task_environment_.AdvanceClock(UserModel::kDiscreteInputResponseDeadline);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(CurrentUseCase(), UseCase::kMainThreadCustomInputHandling);

  // Fast forwarding past the continuous gesture timeout should then reset the
  // use case.
  task_environment_.AdvanceClock(UserModel::kGestureEstimationLimit -
                                 UserModel::kDiscreteInputResponseDeadline);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(CurrentUseCase(), UseCase::kNone);
}

TEST_P(DeferRendererTasksAfterInputTest, DiscreteInputDoesNotChangeRAILMode) {
  ON_CALL(*page_scheduler_, IsWaitingForMainFrameContentfulPaint)
      .WillByDefault(Return(true));
  ON_CALL(*page_scheduler_, IsWaitingForMainFrameMeaningfulPaint)
      .WillByDefault(Return(true));
  scheduler_->DidStartProvisionalLoad(true);
  EXPECT_EQ(ForceUpdatePolicyAndGetCurrentUseCase(), UseCase::kEarlyLoading);
  EXPECT_EQ(GetRAILMode(), RAILMode::kLoad);

  Vector<String> run_order;
  PostTestTasks(&run_order, "PD1");
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(CurrentUseCase(), UseCase::kDiscreteInputResponse);
  EXPECT_EQ(GetRAILMode(), RAILMode::kLoad);

  PostTestTasks(&run_order, "CM1");
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(CurrentUseCase(), UseCase::kEarlyLoading);
  EXPECT_EQ(GetRAILMode(), RAILMode::kLoad);
}

TEST_P(DeferRendererTasksAfterInputTest, TasksAreNotDeferredIfRenderingPaused) {
  // Simulate pausing or deferring rendering.
  ON_CALL(*widget_scheduler_delegate_, AreMainFramesPausedOrDeferred)
      .WillByDefault(Return(true));

  // Post potentially deferrable tasks.
  Vector<String> run_order;
  Vector<TestTaskSpecEntry> test_spec = {
      {.descriptor = "F1", .type_info = TaskType::kDOMManipulation},
      {.descriptor = "F2", .type_info = TaskType::kPostedMessage},
      {.descriptor = "F3", .type_info = TaskType::kInternalMediaRealTime},
      {.descriptor = "F4", .type_info = TaskType::kJavascriptTimerImmediate},
      {.descriptor = "BG1",
       .type_info = WebSchedulingParams(
           {.queue_type = WebSchedulingQueueType::kTaskQueue,
            .priority = WebSchedulingPriority::kBackgroundPriority})},
      {.descriptor = "UV1",
       .type_info = WebSchedulingParams(
           {.queue_type = WebSchedulingQueueType::kTaskQueue,
            .priority = WebSchedulingPriority::kUserVisiblePriority})},
      {.descriptor = "UB1",
       .type_info = WebSchedulingParams(
           {.queue_type = WebSchedulingQueueType::kTaskQueue,
            .priority = WebSchedulingPriority::kUserBlockingPriority})}};
  web_scheduling_test_helper_->PostTestTasks(&run_order, test_spec);

  // The input task will run first, but the UseCase shouldn't change because
  // rendering is paused, so all of the tasks should run.
  input_task_runner_->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        widget_scheduler_->DidHandleInputEventOnMainThread(
            FakeInputEvent(WebInputEvent::Type::kMouseDown,
                           blink::WebInputEvent::kLeftButtonDown),
            WebInputEventResult::kHandledApplication,
            /*frame_requested=*/true);
        run_order.push_back("PD1");
      }));

  EXPECT_EQ(CurrentUseCase(), UseCase::kNone);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(CurrentUseCase(), UseCase::kNone);
  EXPECT_THAT(run_order, testing::ElementsAre("PD1", "UB1", "F1", "F2", "F3",
                                              "F4", "UV1", "BG1"));
}

TEST_P(DeferRendererTasksAfterInputTest, TasksAreDeferredIfRenderingNotPaused) {
  // Test that when going through the `widget_scheduler_`, tasks the UseCase
  // changes as expected, which controls task deferral.
  ON_CALL(*widget_scheduler_delegate_, AreMainFramesPausedOrDeferred)
      .WillByDefault(Return(false));

  EXPECT_EQ(CurrentUseCase(), UseCase::kNone);
  input_task_runner_->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        widget_scheduler_->DidHandleInputEventOnMainThread(
            FakeInputEvent(WebInputEvent::Type::kMouseDown,
                           blink::WebInputEvent::kLeftButtonDown),
            WebInputEventResult::kHandledApplication,
            /*frame_requested=*/true);
      }));
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(CurrentUseCase(), UseCase::kDiscreteInputResponse);
}

INSTANTIATE_TEST_SUITE_P(
    ,
    DeferRendererTasksAfterInputTest,
    testing::Values(
        features::TaskDeferralPolicy::kMinimalTypes,
        features::TaskDeferralPolicy::kNonUserBlockingDeferrableTypes,
        features::TaskDeferralPolicy::kNonUserBlockingTypes,
        features::TaskDeferralPolicy::kAllDeferrableTypes,
        features::TaskDeferralPolicy::kAllTypes),
    [](const testing::TestParamInfo<features::TaskDeferralPolicy>& info) {
      switch (info.param) {
        case features::TaskDeferralPolicy::kMinimalTypes:
          return "MinimalTypes";
        case features::TaskDeferralPolicy::kNonUserBlockingDeferrableTypes:
          return "NonUserBlockingDeferrableTypes";
        case features::TaskDeferralPolicy::kNonUserBlockingTypes:
          return "NonUserBlockingTypes";
        case features::TaskDeferralPolicy::kAllDeferrableTypes:
          return "AllDeferrableTypes";
        case features::TaskDeferralPolicy::kAllTypes:
          return "AllTypes";
      }
    });

TEST_F(MainThreadSchedulerImplTest, ThreadPriorityUseCaseChangesScrolling) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kLowerPriorityForCompositorGestures);

  // Compositor gesture, lower priority.
  SimulateCompositorGestureStart(TouchEventPolicy::kDontSendTouchStart);
  ForceUpdatePolicyAndGetCurrentUseCase();
  EXPECT_EQ(base::PlatformThread::GetCurrentThreadType(),
            base::ThreadType::kDefault);

  // Which gets reset.
  task_environment_.AdvanceClock(base::Seconds(1));
  ForceUpdatePolicyAndGetCurrentUseCase();
  EXPECT_EQ(base::PlatformThread::GetCurrentThreadType(),
            base::ThreadType::kPresentation);

  // Compositor gesture, lower priority.
  SimulateCompositorGestureStart(TouchEventPolicy::kDontSendTouchStart);
  ForceUpdatePolicyAndGetCurrentUseCase();
  EXPECT_EQ(base::PlatformThread::GetCurrentThreadType(),
            base::ThreadType::kDefault);

  // As soon as there is another use case, go back to kPresentation.
  SimulateMainThreadGestureStart(
      TouchEventPolicy::kSendTouchStart,
      blink::WebInputEvent::Type::kGestureScrollBegin);
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(UseCase::kMainThreadCustomInputHandling, CurrentUseCase());

  EXPECT_NE(ForceUpdatePolicyAndGetCurrentUseCase(),
            UseCase::kCompositorGesture);
  EXPECT_EQ(base::PlatformThread::GetCurrentThreadType(),
            base::ThreadType::kPresentation);
}

TEST_F(MainThreadSchedulerImplTest,
       ThreadPriorityUseCaseChangesMainThreadScrolling) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kLowerPriorityForCompositorGestures);

  // Main thread scrolling without preventDefault is also a compositor-driven
  // one.
  SimulateMainThreadGestureWithoutPreventDefault();
  ForceUpdatePolicyAndGetCurrentUseCase();
  EXPECT_EQ(base::PlatformThread::GetCurrentThreadType(),
            base::ThreadType::kDefault);
}


struct BusyLoopOnRendererMainTestConfig {
  bool is_feature_enabled;
  bool is_120hz_display;

  // Used to generate test names
  struct PrintToStringParamName {
    std::string operator()(
        const testing::TestParamInfo<BusyLoopOnRendererMainTestConfig>& info)
        const {
      std::stringstream ss;
      ss << "Feature"
         << (info.param.is_feature_enabled ? "Enabled" : "Disabled") << "On"
         << (info.param.is_120hz_display ? "120" : "60") << "HzDisplay";
      return ss.str();
    }
  };
};

class BusyLoopOnRendererMainTest
    : public MainThreadSchedulerImplTest,
      public ::testing::WithParamInterface<BusyLoopOnRendererMainTestConfig> {
 protected:
  BusyLoopOnRendererMainTest() = default;

  void SetUp() override {
    feature_list_.Reset();
    if (IsFeatureEnabled()) {
      feature_list_.InitAndEnableFeature(kBusyLoopOnRendererMain);
    } else {
      feature_list_.InitAndDisableFeature(kBusyLoopOnRendererMain);
    }
    ::features::SetIsEligibleForThrottleMainFrameTo60Hz(Is120HzDisplay());

    MainThreadSchedulerImplTest::SetUp();
  }

  void CheckScaleFactor(
      base::FunctionRef<::testing::AssertionResult(UseCase, float)>
          check_scale_factor) {
    for (UseCase use_case : kAllUseCases) {
      SetUseCaseAndUpdatePolicy(use_case);
      EXPECT_TRUE(check_scale_factor(use_case, BusyLoopScaleFactor()));
    }
    SetUseCaseAndUpdatePolicy(UseCase::kNone);
  }

  void CheckScaleFactorIsAlwaysZero() {
    CheckScaleFactor([](UseCase use_case, float scale_factor) {
      if (scale_factor == 0.f) {
        return ::testing::AssertionSuccess();
      }
      return ::testing::AssertionFailure()
             << "scale factor is " << scale_factor << "for use case "
             << UseCaseToString(use_case).value;
    });
  }

  void SetRendererBackgrounded(bool is_background) {
    scheduler_->SetRendererBackgrounded(is_background);
    SetUseCaseAndUpdatePolicy(UseCase::kNone);
  }

  bool IsFeatureEnabled() const { return GetParam().is_feature_enabled; }
  bool Is120HzDisplay() const { return GetParam().is_120hz_display; }

 private:
  static constexpr auto kAllUseCases =
      base::EnumSet<UseCase, UseCase::kNone, UseCase::kMaxValue>::All();
};

INSTANTIATE_TEST_SUITE_P(
    ,  // Empty to simplify gtest output
    BusyLoopOnRendererMainTest,
    ::testing::ValuesIn(std::vector<BusyLoopOnRendererMainTestConfig>(
        {{.is_feature_enabled = true, .is_120hz_display = true},
         {.is_feature_enabled = true, .is_120hz_display = false},
         {.is_feature_enabled = false, .is_120hz_display = true},
         {.is_feature_enabled = false, .is_120hz_display = false}})),
    BusyLoopOnRendererMainTestConfig::PrintToStringParamName());

TEST_P(BusyLoopOnRendererMainTest, BackgroundRendererDoesNotBusyLoop) {
  SetRendererBackgrounded(true);
  CheckScaleFactorIsAlwaysZero();

  SetRendererBackgrounded(false);
  if (!IsFeatureEnabled() || !Is120HzDisplay()) {
    CheckScaleFactorIsAlwaysZero();
  } else {
    CheckScaleFactor([](UseCase use_case, float scale_factor) {
      if (scale_factor > 0.f) {
        return ::testing::AssertionSuccess();
      }
      return ::testing::AssertionFailure()
             << "scale factor is " << scale_factor << ", "
             << "expected non-zero value for use case "
             << UseCaseToString(use_case).value;
    });
  }

  SetRendererBackgrounded(true);
  CheckScaleFactorIsAlwaysZero();
}

TEST_P(BusyLoopOnRendererMainTest,
       ForegroundRendererBusyLoopingScalesBasedOnUseCase) {
  SetRendererBackgrounded(false);
  if (!IsFeatureEnabled() || !Is120HzDisplay()) {
    CheckScaleFactorIsAlwaysZero();
  } else {
    CheckScaleFactor([](UseCase use_case, float scale_factor) {
      const float expected_scale_factor =
          (use_case == UseCase::kNone ||
           (use_case == UseCase::kCompositorGesture &&
            base::FeatureList::IsEnabled(kBusyLoopLessWhenCompositorGesture)))
              ? .5f
              : 1.f;
      if (scale_factor == expected_scale_factor) {
        return ::testing::AssertionSuccess();
      }
      return ::testing::AssertionFailure()
             << "scale factor is " << scale_factor << ", "
             << "expected " << expected_scale_factor << " "
             << "for use case " << UseCaseToString(use_case).value;
    });
  }
}

TEST_P(BusyLoopOnRendererMainTest, BusyLoopLessWhenCompositorGesture) {
  if (!IsFeatureEnabled() || !Is120HzDisplay()) {
    GTEST_SKIP() << "The BusyLoopLessWhenCompositorGesture feature only impacts"
                 << "clients that busy loop.";
  }

  feature_list_.Reset();
  feature_list_.InitWithFeatures(
      {kBusyLoopOnRendererMain, kBusyLoopLessWhenCompositorGesture}, {});

  CheckScaleFactor([](UseCase use_case, float scale_factor) {
    const float expected_scale_factor =
        (use_case == UseCase::kNone || use_case == UseCase::kCompositorGesture)
            ? .5f
            : 1.f;
    if (scale_factor == expected_scale_factor) {
      return ::testing::AssertionSuccess();
    }
    return ::testing::AssertionFailure()
           << "scale factor is " << scale_factor << ", "
           << "expected " << expected_scale_factor << " "
           << "for use case " << UseCaseToString(use_case).value;
  });
}

namespace {

::testing::AssertionResult Report(UseCase use_case,
                                  float expected_scale_factor,
                                  float scale_factor) {
  if (scale_factor == expected_scale_factor) {
    return ::testing::AssertionSuccess();
  }
  return ::testing::AssertionFailure()
         << "scale factor is " << scale_factor << ", "
         << "expected " << expected_scale_factor << " "
         << "for use case " << UseCaseToString(use_case).value;
}

}  // namespace

TEST_P(BusyLoopOnRendererMainTest, BusyLoopAggressiveAfterCommittedLoad) {
  if (!IsFeatureEnabled() || !Is120HzDisplay()) {
    GTEST_SKIP() << "The BusyLoopLessWhenCompositorGesture feature only impacts"
                 << "clients that busy loop.";
  }

  auto expect_regular_factor = [](UseCase use_case, float scale_factor) {
    const float expected_scale_factor =
        (use_case == UseCase::kNone ||
         (use_case == UseCase::kCompositorGesture &&
          base::FeatureList::IsEnabled(kBusyLoopLessWhenCompositorGesture)))
            ? .5f
            : 1.f;
    return Report(use_case, scale_factor, expected_scale_factor);
  };

  auto expect_boosted_factor = [](UseCase use_case, float scale_factor) {
    return Report(use_case, scale_factor, 1.5f);
  };

  feature_list_.Reset();
  feature_list_.InitWithFeatures(
      {kBusyLoopOnRendererMain, kBusyLoopAggressiveAfterCommittedLoad}, {});

  CheckScaleFactor(expect_regular_factor);

  // Close to a provisional load, factor is increased.
  scheduler_->DidCommitProvisionalLoad(false, false, true);
  CheckScaleFactor(expect_boosted_factor);

  // It persists for some time.
  scheduler_->DidCommitProvisionalLoad(false, false, true);
  task_environment_.FastForwardBy(base::Milliseconds(100));
  CheckScaleFactor(expect_boosted_factor);

  // Back to the normal factor since it's been too long.
  task_environment_.FastForwardBy(base::Seconds(1));
  CheckScaleFactor(expect_regular_factor);
}

#if BUILDFLAG(IS_ANDROID)
namespace {

// Places a mid-tier core at CPU 0 so all three `CoreAffinityPolicy` masks
// intersect CPU 0 even when tests execute on single-core or dual-core VMs.
std::vector<uint64_t> EligibleThreeClusterFrequencies() {
  return {2000, 2000, 2000, 3000, 1000, 1000};
}

// Places LITTLE cores on all online indices (`0..num_cpus-1`) and Mid/Big on
// offline indices so `sched_setaffinity(kMidAndBigCores)` fails with `EINVAL`
// while topology eligibility still holds.
std::vector<uint64_t> LittleOnlyOnlineFrequencies(int num_cpus) {
  std::vector<uint64_t> frequencies(static_cast<size_t>(num_cpus + 4), 1000);
  frequencies[static_cast<size_t>(num_cpus)] = 2000;
  frequencies[static_cast<size_t>(num_cpus + 1)] = 2000;
  frequencies[static_cast<size_t>(num_cpus + 2)] = 2000;
  frequencies[static_cast<size_t>(num_cpus + 3)] = 3000;
  return frequencies;
}

// Overrides feature flags and CPU frequencies while restoring the test runner
// thread's original kernel affinity mask on destruction so truncated fake
// topologies cannot strip upper online CPUs for subsequent tests in the shard.
class ScopedCoreAffinityTestEnvironment {
 public:
  ScopedCoreAffinityTestEnvironment(
      std::vector<uint64_t> frequencies,
      const std::vector<base::test::FeatureRefAndParams>& enabled_features,
      const std::vector<base::test::FeatureRef>& disabled_features)
      : frequencies_(std::move(frequencies)) {
    feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                disabled_features);
    cpu_set_t cpuset{};
    if (sched_getaffinity(0, sizeof(cpu_set_t), &cpuset) == 0) {
      original_cpuset_ = cpuset;
    }
    base::SetMaxFrequencyPerProcessorOverrideForTesting(&frequencies_);
    base::PlatformThread::InitializeFeatures();
  }
  ScopedCoreAffinityTestEnvironment(const ScopedCoreAffinityTestEnvironment&) =
      delete;
  ScopedCoreAffinityTestEnvironment& operator=(
      const ScopedCoreAffinityTestEnvironment&) = delete;
  ~ScopedCoreAffinityTestEnvironment() {
    feature_list_.Reset();
    base::SetMaxFrequencyPerProcessorOverrideForTesting(nullptr);
    base::PlatformThread::InitializeFeatures();
    if (original_cpuset_.has_value()) {
      sched_setaffinity(0, sizeof(cpu_set_t), &*original_cpuset_);
    }
  }

  void SetFrequencies(std::vector<uint64_t> frequencies) {
    frequencies_ = std::move(frequencies);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  std::vector<uint64_t> frequencies_;
  std::optional<cpu_set_t> original_cpuset_;
};

struct CoreAffinityEligibilityCase {
  const char* test_name;
  std::vector<uint64_t> frequencies;
  std::vector<base::test::FeatureRefAndParams> enabled_features;
  base::CoreAffinityPolicy expected_policy_on_commit;
};

}  // namespace

// `ScopedCoreAffinityTestEnvironment` must precede
// `MainThreadSchedulerImplTest` in the base-specifier list because
// `MainThreadSchedulerImplTest` constructs and tears down
// `MainThreadSchedulerImpl` in its member initializer / destructor, reading
// feature flags and CPU frequency overrides during both.
class CoreAffinityPolicySchedulerTest
    : protected ScopedCoreAffinityTestEnvironment,
      public MainThreadSchedulerImplTest {
 public:
  // Disables `kUsePerformanceHelper` (enabled by default on Android) unless a
  // subclass explicitly opts in, so single-feature tests isolate
  // `kRendererNeverLittleAffinity`.
  CoreAffinityPolicySchedulerTest(
      std::vector<uint64_t> frequencies,
      const std::vector<base::test::FeatureRefAndParams>& enabled_features,
      const std::vector<base::test::FeatureRef>& disabled_features =
          {features::kUsePerformanceHelper})
      : ScopedCoreAffinityTestEnvironment(std::move(frequencies),
                                          enabled_features,
                                          disabled_features) {}

  base::CoreAffinityPolicy AppliedPolicy() const {
    switch (CurrentPerformanceState()) {
      case PerformanceHelper::State::kEfficient:
        return base::CoreAffinityPolicy::kLittleAndMidCores;
      case PerformanceHelper::State::kNormal:
        return base::CoreAffinityPolicy::kAllCores;
      case PerformanceHelper::State::kHighPerformance:
        return base::CoreAffinityPolicy::kMidAndBigCores;
    }
  }

  void RunNoopTaskToTriggerCompletionCheck() {
    base::RunLoop run_loop;
    default_task_runner_->PostTask(FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  base::HistogramTester histogram_tester_;
};

class CoreAffinityEligibilityTest
    : public CoreAffinityPolicySchedulerTest,
      public testing::WithParamInterface<CoreAffinityEligibilityCase> {
 public:
  CoreAffinityEligibilityTest()
      : CoreAffinityPolicySchedulerTest(GetParam().frequencies,
                                        GetParam().enabled_features) {}
};

TEST_P(CoreAffinityEligibilityTest, GatesActivationOnFeatureAndTopology) {
  const CoreAffinityEligibilityCase& param = GetParam();

  // Unnavigated renderers never pin upper cores at construction or foreground
  // promotion.
  EXPECT_EQ(AppliedPolicy(), base::CoreAffinityPolicy::kAllCores);

  main_frame_scheduler_->DidCommitProvisionalLoad(
      /*is_web_history_inert_commit=*/false,
      FrameScheduler::NavigationType::kOther);
  EXPECT_EQ(AppliedPolicy(), param.expected_policy_on_commit);
  const int expected_samples =
      param.expected_policy_on_commit == base::CoreAffinityPolicy::kAllCores
          ? 0
          : 1;
  histogram_tester_.ExpectTotalCount(
      "RendererScheduler.CoreAffinityPolicyApplied", expected_samples);
  histogram_tester_.ExpectTotalCount(
      "RendererScheduler.CoreAffinityPolicyApplySuccess", expected_samples);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    CoreAffinityEligibilityTest,
    testing::Values(
        CoreAffinityEligibilityCase{
            .test_name = "DisabledByDefault",
            .frequencies = EligibleThreeClusterFrequencies(),
            .enabled_features = {},
            .expected_policy_on_commit = base::CoreAffinityPolicy::kAllCores,
        },
        // Two-cluster topologies no-op even when >= 4 upper cores exist.
        CoreAffinityEligibilityCase{
            .test_name = "TwoClusterTopology",
            .frequencies = {2000, 2000, 2000, 2000, 1000, 1000},
            .enabled_features = {{kRendererNeverLittleAffinity, {}}},
            .expected_policy_on_commit = base::CoreAffinityPolicy::kAllCores,
        },
        CoreAffinityEligibilityCase{
            .test_name = "NonPositiveLoadBoost",
            .frequencies = EligibleThreeClusterFrequencies(),
            .enabled_features = {{kRendererNeverLittleAffinity,
                                  {{"page_load_boost", "0s"}}}},
            .expected_policy_on_commit = base::CoreAffinityPolicy::kAllCores,
        },
        // Mutual exclusion with `kRestrictBigCoreThreadAffinity` avoids hitting
        // the `CHECK` in `base::SetThreadCoreAffinityPolicy()`.
        CoreAffinityEligibilityCase{
            .test_name = "RestrictBigCoreThreadAffinityEnabled",
            .frequencies = EligibleThreeClusterFrequencies(),
            .enabled_features = {{kRendererNeverLittleAffinity, {}},
                                 {base::kRestrictBigCoreThreadAffinity, {}}},
            .expected_policy_on_commit = base::CoreAffinityPolicy::kAllCores,
        },
        CoreAffinityEligibilityCase{
            .test_name = "EligibleThreeClusterTopology",
            .frequencies = EligibleThreeClusterFrequencies(),
            .enabled_features = {{kRendererNeverLittleAffinity, {}}},
            .expected_policy_on_commit =
                base::CoreAffinityPolicy::kMidAndBigCores,
        }),
    [](const testing::TestParamInfo<CoreAffinityEligibilityCase>& info) {
      return info.param.test_name;
    });

class NeverLittleCoreAffinitySchedulerTest
    : public CoreAffinityPolicySchedulerTest {
 public:
  NeverLittleCoreAffinitySchedulerTest()
      : CoreAffinityPolicySchedulerTest(EligibleThreeClusterFrequencies(),
                                        {{kRendererNeverLittleAffinity, {}}}) {}
};

TEST_F(NeverLittleCoreAffinitySchedulerTest,
       ScopesToVisibleOutermostCrossDocumentLoads) {
  // Spare, Service Worker, and OOPIF-only renderers stay at `kAllCores` upon
  // foreground promotion until a visible outermost main-frame commit.
  EXPECT_EQ(AppliedPolicy(), base::CoreAffinityPolicy::kAllCores);

  // Provisional load start alone must not pin upper cores because
  // cross-process or aborted navigations started via
  // `FrameLoader::WillStartNavigation()` have no matching cancel hook.
  main_frame_scheduler_->DidStartProvisionalLoad();
  EXPECT_EQ(AppliedPolicy(), base::CoreAffinityPolicy::kAllCores);

  // Subframes, embedded FencedFrame trees, and same-document
  // (`pushState`/`replaceState`) commits must not pin settled or OOPIF
  // renderers to `kMidAndBigCores`.
  std::unique_ptr<FrameSchedulerImpl> subframe_scheduler =
      CreateFrameScheduler(page_scheduler_.get(), nullptr,
                           /*is_in_embedded_frame_tree=*/false,
                           FrameScheduler::FrameType::kSubframe);
  std::unique_ptr<FrameSchedulerImpl> embedded_main_frame_scheduler =
      CreateFrameScheduler(page_scheduler_.get(), nullptr,
                           /*is_in_embedded_frame_tree=*/true,
                           FrameScheduler::FrameType::kMainFrame);
  subframe_scheduler->DidCommitProvisionalLoad(
      /*is_web_history_inert_commit=*/false,
      FrameScheduler::NavigationType::kOther);
  embedded_main_frame_scheduler->DidCommitProvisionalLoad(
      /*is_web_history_inert_commit=*/false,
      FrameScheduler::NavigationType::kOther);
  main_frame_scheduler_->DidCommitProvisionalLoad(
      /*is_web_history_inert_commit=*/false,
      FrameScheduler::NavigationType::kSameDocument);
  subframe_scheduler.reset();
  embedded_main_frame_scheduler.reset();
  EXPECT_EQ(AppliedPolicy(), base::CoreAffinityPolicy::kAllCores);

  // Committing in a hidden page must not arm `kMidAndBigCores`.
  std::unique_ptr<PageSchedulerImpl> hidden_page =
      CreatePageScheduler(nullptr, scheduler_, *agent_group_scheduler_);
  hidden_page->SetPageVisible(false);
  std::unique_ptr<FrameSchedulerImpl> hidden_main_frame = CreateFrameScheduler(
      hidden_page.get(), nullptr, /*is_in_embedded_frame_tree=*/false,
      FrameScheduler::FrameType::kMainFrame);
  hidden_main_frame->DidCommitProvisionalLoad(
      /*is_web_history_inert_commit=*/false,
      FrameScheduler::NavigationType::kOther);
  hidden_main_frame.reset();
  hidden_page.reset();
  EXPECT_EQ(AppliedPolicy(), base::CoreAffinityPolicy::kAllCores);

  // Committing a visible outermost main-frame cross-document navigation
  // promotes immediately to `kMidAndBigCores`.
  main_frame_scheduler_->DidCommitProvisionalLoad(
      /*is_web_history_inert_commit=*/false,
      FrameScheduler::NavigationType::kOther);
  EXPECT_EQ(AppliedPolicy(), base::CoreAffinityPolicy::kMidAndBigCores);

  // Hidden widgets, paused WebViews, and backgrounded renderers immediately
  // release upper cores and restore them if re-shown before boost expiry.
  scheduler_->SetAllRenderWidgetsHidden(true);
  EXPECT_EQ(AppliedPolicy(), base::CoreAffinityPolicy::kAllCores);
  scheduler_->SetAllRenderWidgetsHidden(false);
  EXPECT_EQ(AppliedPolicy(), base::CoreAffinityPolicy::kMidAndBigCores);

  scheduler_->PauseTimersForAndroidWebView();
  EXPECT_EQ(AppliedPolicy(), base::CoreAffinityPolicy::kAllCores);
  scheduler_->ResumeTimersForAndroidWebView();
  EXPECT_EQ(AppliedPolicy(), base::CoreAffinityPolicy::kMidAndBigCores);

  scheduler_->SetRendererBackgrounded(true);
  EXPECT_EQ(AppliedPolicy(), base::CoreAffinityPolicy::kAllCores);
  scheduler_->SetRendererBackgrounded(false);
  EXPECT_EQ(AppliedPolicy(), base::CoreAffinityPolicy::kMidAndBigCores);

  // Window expires back to `kAllCores` after the 1.0s default boost duration.
  task_environment_.FastForwardBy(base::Milliseconds(1500));
  RunNoopTaskToTriggerCompletionCheck();
  EXPECT_EQ(AppliedPolicy(), base::CoreAffinityPolicy::kAllCores);

  // Re-promote via a history-inert cross-document commit (such as
  // `kReplaceCurrentItem` or `kReloadBypassingCache`) and verify closing the
  // last visible widget and shutting down both leave `kAllCores`.
  main_frame_scheduler_->DidCommitProvisionalLoad(
      /*is_web_history_inert_commit=*/true,
      FrameScheduler::NavigationType::kOther);
  EXPECT_EQ(AppliedPolicy(), base::CoreAffinityPolicy::kMidAndBigCores);

  ShutdownWidgetScheduler();
  EXPECT_EQ(AppliedPolicy(), base::CoreAffinityPolicy::kAllCores);

  main_frame_scheduler_.reset();
  page_scheduler_.reset();
  agent_group_scheduler_ = nullptr;
  scheduler_->Shutdown();
  EXPECT_EQ(AppliedPolicy(), base::CoreAffinityPolicy::kAllCores);
}

TEST_F(NeverLittleCoreAffinitySchedulerTest,
       EinvalFailureDropsCurrentWindowUntilNextLoad) {
  const int num_cpus = base::SysInfo::NumberOfProcessors();
  if (num_cpus <= 0 || num_cpus + 4 > CPU_SETSIZE) {
    GTEST_SKIP() << "Host CPU count leaves fewer than 4 offline indices below "
                    "CPU_SETSIZE";
  }

  // Simulate `SetRendererBackgrounded(false)` racing ahead of Android's async
  // `cpuset/background` -> `cpuset/top-app` promotion.
  SetFrequencies(LittleOnlyOnlineFrequencies(num_cpus));

  // `sched_setaffinity` fails with `EINVAL`: `PerformanceHelper` keeps
  // `State::kNormal` (`kAllCores`), drops the current load window instead of
  // retrying on every subsequent task, omits `CoreAffinityPolicyApplied`, and
  // records the failure in `CoreAffinityPolicyApplySuccess`.
  main_frame_scheduler_->DidCommitProvisionalLoad(
      /*is_web_history_inert_commit=*/false,
      FrameScheduler::NavigationType::kOther);
  EXPECT_EQ(AppliedPolicy(), base::CoreAffinityPolicy::kAllCores);
  histogram_tester_.ExpectTotalCount(
      "RendererScheduler.CoreAffinityPolicyApplied", 0);
  histogram_tester_.ExpectUniqueSample(
      "RendererScheduler.CoreAffinityPolicyApplySuccess", false, 1);

  // Even after upper cores become schedulable, subsequent tasks within the
  // dropped window do not retry until a new visible navigation arms a fresh
  // window.
  SetFrequencies(EligibleThreeClusterFrequencies());
  RunNoopTaskToTriggerCompletionCheck();
  EXPECT_EQ(AppliedPolicy(), base::CoreAffinityPolicy::kAllCores);
  histogram_tester_.ExpectTotalCount(
      "RendererScheduler.CoreAffinityPolicyApplied", 0);
  histogram_tester_.ExpectUniqueSample(
      "RendererScheduler.CoreAffinityPolicyApplySuccess", false, 1);

  main_frame_scheduler_->DidCommitProvisionalLoad(
      /*is_web_history_inert_commit=*/false,
      FrameScheduler::NavigationType::kOther);
  EXPECT_EQ(AppliedPolicy(), base::CoreAffinityPolicy::kMidAndBigCores);
  histogram_tester_.ExpectBucketCount(
      "RendererScheduler.CoreAffinityPolicyApplied",
      base::CoreAffinityPolicy::kMidAndBigCores, 1);
  histogram_tester_.ExpectBucketCount(
      "RendererScheduler.CoreAffinityPolicyApplySuccess", false, 1);
  histogram_tester_.ExpectBucketCount(
      "RendererScheduler.CoreAffinityPolicyApplySuccess", true, 1);
  histogram_tester_.ExpectTotalCount(
      "RendererScheduler.CoreAffinityPolicyApplySuccess", 2);
}

class ThreeTierCoreAffinitySchedulerTest
    : public CoreAffinityPolicySchedulerTest {
 public:
  ThreeTierCoreAffinitySchedulerTest()
      : CoreAffinityPolicySchedulerTest(
            EligibleThreeClusterFrequencies(),
            {{kRendererNeverLittleAffinity, {{"page_load_boost", "1s"}}},
             {features::kUsePerformanceHelper, {{"page_load_boost", "60s"}}}},
            /*disabled_features=*/{}) {}
};

TEST_F(ThreeTierCoreAffinitySchedulerTest,
       StepsThroughAllThreeTiersWithIndependentLoadWindows) {
  // Expire `kUsePerformanceHelper`'s initial load window so the idle renderer
  // settles into `kLittleAndMidCores`.
  task_environment_.FastForwardBy(base::Seconds(65));
  RunNoopTaskToTriggerCompletionCheck();
  EXPECT_EQ(AppliedPolicy(), base::CoreAffinityPolicy::kLittleAndMidCores);
  histogram_tester_.ExpectBucketCount(
      "RendererScheduler.CoreAffinityPolicyApplied",
      base::CoreAffinityPolicy::kLittleAndMidCores, 1);
  histogram_tester_.ExpectTotalCount(
      "RendererScheduler.CoreAffinityPolicyApplied", 1);

  // A visible cross-document commit promotes from `kLittleAndMidCores` directly
  // to `kMidAndBigCores` for 1.0s (while lifting `kUsePerformanceHelper`'s
  // Big-core ban for 60.0s) without emitting a spurious intermediate
  // `kAllCores` sample.
  main_frame_scheduler_->DidCommitProvisionalLoad(
      /*is_web_history_inert_commit=*/false,
      FrameScheduler::NavigationType::kOther);
  EXPECT_EQ(AppliedPolicy(), base::CoreAffinityPolicy::kMidAndBigCores);
  histogram_tester_.ExpectBucketCount(
      "RendererScheduler.CoreAffinityPolicyApplied",
      base::CoreAffinityPolicy::kMidAndBigCores, 1);
  histogram_tester_.ExpectBucketCount(
      "RendererScheduler.CoreAffinityPolicyApplied",
      base::CoreAffinityPolicy::kAllCores, 0);

  // Periodic pre-6.2 re-applies after 50ms must not emit a duplicate sample.
  task_environment_.FastForwardBy(base::Milliseconds(60));
  RunNoopTaskToTriggerCompletionCheck();
  histogram_tester_.ExpectBucketCount(
      "RendererScheduler.CoreAffinityPolicyApplied",
      base::CoreAffinityPolicy::kMidAndBigCores, 1);
  histogram_tester_.ExpectUniqueSample(
      "RendererScheduler.CoreAffinityPolicyApplySuccess", true, 2);

  // At 1.5s (> 1.0s Never-Little load window, < 60.0s PerformanceHelper load
  // window), `CrRendererMain` steps down to the intermediate `kAllCores` tier.
  task_environment_.FastForwardBy(base::Milliseconds(1500));
  RunNoopTaskToTriggerCompletionCheck();
  EXPECT_EQ(AppliedPolicy(), base::CoreAffinityPolicy::kAllCores);
  histogram_tester_.ExpectBucketCount(
      "RendererScheduler.CoreAffinityPolicyApplied",
      base::CoreAffinityPolicy::kAllCores, 1);

  // Once `kUsePerformanceHelper`'s 60.0s window expires, `CrRendererMain` steps
  // down to `kLittleAndMidCores`.
  task_environment_.FastForwardBy(base::Seconds(60));
  RunNoopTaskToTriggerCompletionCheck();
  EXPECT_EQ(AppliedPolicy(), base::CoreAffinityPolicy::kLittleAndMidCores);
  histogram_tester_.ExpectBucketCount(
      "RendererScheduler.CoreAffinityPolicyApplied",
      base::CoreAffinityPolicy::kLittleAndMidCores, 2);
  histogram_tester_.ExpectTotalCount(
      "RendererScheduler.CoreAffinityPolicyApplied", 4);
  histogram_tester_.ExpectUniqueSample(
      "RendererScheduler.CoreAffinityPolicyApplySuccess", true, 4);
}

TEST_F(ThreeTierCoreAffinitySchedulerTest,
       FailedEinvalPreservesRestrictCpuPerformanceTraceState) {
  const int num_cpus = base::SysInfo::NumberOfProcessors();
  if (num_cpus <= 0 || num_cpus + 4 > CPU_SETSIZE) {
    GTEST_SKIP() << "Host CPU count leaves fewer than 4 offline indices below "
                    "CPU_SETSIZE";
  }

  // Settle into `kLittleAndMidCores` (`restrict_cpu_performance == true`).
  task_environment_.FastForwardBy(base::Seconds(65));
  RunNoopTaskToTriggerCompletionCheck();
  ASSERT_EQ(AppliedPolicy(), base::CoreAffinityPolicy::kLittleAndMidCores);
  ASSERT_TRUE(RestrictCpuPerformance());

  // If promoting from `kEfficient` to `kHighPerformance` fails with `EINVAL`,
  // `PerformanceHelper` drops the current high-performance window and keeps
  // both `current_state()` and the trace state restricted.
  SetFrequencies(LittleOnlyOnlineFrequencies(num_cpus));
  scheduler_->OnVisibleOutermostMainFrameLoad();
  EXPECT_EQ(AppliedPolicy(), base::CoreAffinityPolicy::kLittleAndMidCores);
  EXPECT_TRUE(RestrictCpuPerformance());

  // On a full commit where `kMidAndBigCores` fails with `EINVAL`,
  // `kUsePerformanceHelper`'s `kPageLoad` boost immediately lifts the thread to
  // `kAllCores` and clears `restrict_cpu_performance`, and subsequent tasks do
  // not retry `kMidAndBigCores` within the dropped window.
  main_frame_scheduler_->DidCommitProvisionalLoad(
      /*is_web_history_inert_commit=*/false,
      FrameScheduler::NavigationType::kOther);
  EXPECT_EQ(AppliedPolicy(), base::CoreAffinityPolicy::kAllCores);
  EXPECT_FALSE(RestrictCpuPerformance());

  SetFrequencies(EligibleThreeClusterFrequencies());
  RunNoopTaskToTriggerCompletionCheck();
  EXPECT_EQ(AppliedPolicy(), base::CoreAffinityPolicy::kAllCores);
  EXPECT_FALSE(RestrictCpuPerformance());

  // A new visible navigation arms a fresh window and latches `kMidAndBigCores`.
  main_frame_scheduler_->DidCommitProvisionalLoad(
      /*is_web_history_inert_commit=*/false,
      FrameScheduler::NavigationType::kOther);
  EXPECT_EQ(AppliedPolicy(), base::CoreAffinityPolicy::kMidAndBigCores);
  EXPECT_FALSE(RestrictCpuPerformance());
}
#endif  // BUILDFLAG(IS_ANDROID)

TEST_F(MainThreadSchedulerImplTest,
       PrioritizeCompositorDuringEarlyLoading_DisabledByDefault) {
  StartEarlyLoading();
  AdvanceTimeWithTask(base::Milliseconds(16));

  Vector<String> run_order;
  PostTestTasks(&run_order, "D1 C1 D2 C2 R1 P1");
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order,
              testing::ElementsAre("P1", "R1", "D1", "C1", "D2", "C2"));
}

TEST_F(MainThreadSchedulerImplTest, PrioritizeCompositorDuringEarlyLoading) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kPrioritizeCompositorDuringEarlyLoading);

  StartEarlyLoading();

  // Before the first BeginMainFrame, compositor_frame_interval is 0ms so the
  // first completed task immediately prioritizes compositor tasks above
  // normal-priority tasks while staying strictly below input (P1) and
  // render-blocking tasks (R1).
  AdvanceTimeWithTask(base::Milliseconds(1));

  Vector<String> run_order;
  PostTestTasks(&run_order, "D1 C1 D2 R1 C2 P1");
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order,
              testing::ElementsAre("P1", "R1", "C1", "C2", "D1", "D2"));

  // A main frame resets compositor priority to normal and records the 16ms
  // frame interval, preventing continuous rAF loops from starving normal tasks.
  run_order.clear();
  PostTestTasks(&run_order, "CM");
  base::RunLoop().RunUntilIdle();

  run_order.clear();
  PostTestTasks(&run_order, "D1 C1 D2 C2");
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("D1", "C1", "D2", "C2"));

  // Below one frame interval (16ms), compositor tasks remain at normal
  // priority.
  AdvanceTimeWithTask(base::Milliseconds(15));
  run_order.clear();
  PostTestTasks(&run_order, "D1 C1 D2 C2");
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("D1", "C1", "D2", "C2"));

  // Reaching one frame interval re-elevates compositor tasks to
  // kVeryHighPriority for the next frame.
  AdvanceTimeWithTask(base::Milliseconds(1));
  run_order.clear();
  PostTestTasks(&run_order, "D1 C1 D2 C2");
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("C1", "C2", "D1", "D2"));

  // Once FCP occurs and the scheduler transitions to UseCase::kLoading, a
  // single frame interval no longer elevates compositor tasks.
  ON_CALL(*page_scheduler_, IsWaitingForMainFrameContentfulPaint)
      .WillByDefault(Return(false));
  scheduler_->OnMainFramePaint();
  run_order.clear();
  PostTestTasks(&run_order, "CM");
  base::RunLoop().RunUntilIdle();
  ASSERT_EQ(UseCase::kLoading, ForceUpdatePolicyAndGetCurrentUseCase());

  AdvanceTimeWithTask(base::Milliseconds(16));
  run_order.clear();
  PostTestTasks(&run_order, "D1 C1 D2 C2");
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("D1", "C1", "D2", "C2"));
}

TEST_F(MainThreadSchedulerImplTest,
       PrioritizeCompositorDuringEarlyLoading_ThrottledFrameIntervalCapped) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kPrioritizeCompositorDuringEarlyLoading);

  StartEarlyLoading();

  // Simulate a throttled frame sink (e.g., 5Hz = 200ms) whose interval exceeds
  // kDefaultRenderingStarvationThreshold (100ms).
  compositor_task_runner_->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        viz::BeginFrameArgs args = viz::BeginFrameArgs::Create(
            BEGINFRAME_FROM_HERE, 0, next_begin_frame_number_++, Now(),
            base::TimeTicks(), base::Milliseconds(200),
            viz::BeginFrameArgs::NORMAL);
        widget_scheduler_->WillBeginFrame(args);
        widget_scheduler_->DidCommitFrameToCompositor();
      }));
  base::RunLoop().RunUntilIdle();

  // Below kDefaultRenderingStarvationThreshold, compositor tasks remain at
  // normal priority.
  AdvanceTimeWithTask(
      MainThreadSchedulerImpl::kDefaultRenderingStarvationThreshold -
      base::Milliseconds(1));
  Vector<String> run_order;
  PostTestTasks(&run_order, "D1 C1 D2 C2");
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("D1", "C1", "D2", "C2"));

  // Reaching kDefaultRenderingStarvationThreshold still elevates compositor
  // tasks rather than waiting for the 200ms frame interval.
  AdvanceTimeWithTask(base::Milliseconds(1));
  run_order.clear();
  PostTestTasks(&run_order, "D1 C1 D2 C2");
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("C1", "C2", "D1", "D2"));
}

TEST_F(MainThreadSchedulerImplTest,
       PrioritizeCompositorDuringEarlyLoading_ReconcilesWithStarvation) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kPrioritizeCompositorDuringEarlyLoading);

  StartEarlyLoading();

  // Starvation by normal tasks (kRenderingStarved -> kVeryHighPriority)
  // elevates compositor tasks above normal tasks but below render-blocking.
  AdvanceTimeWithTask(
      MainThreadSchedulerImpl::kDefaultRenderingStarvationThreshold);
  ASSERT_EQ(UseCase::kEarlyLoading, ForceUpdatePolicyAndGetCurrentUseCase());

  Vector<String> run_order;
  PostTestTasks(&run_order, "D1 C1 R1 D2 C2");
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("R1", "C1", "C2", "D1", "D2"));

  // Starvation by render-blocking tasks (kRenderingStarvedByRenderBlocking ->
  // kExtremelyHighPriority) takes precedence over kRenderingStarved so
  // compositor tasks interleave with render-blocking tasks.
  SimulateRenderBlockingTask(
      MainThreadSchedulerImpl::kRenderBlockingStarvationThreshold);
  ASSERT_EQ(UseCase::kEarlyLoading, ForceUpdatePolicyAndGetCurrentUseCase());

  run_order.clear();
  PostTestTasks(&run_order, "D1 C1 R1 D2 C2");
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("C1", "R1", "C2", "D1", "D2"));

  // Discrete input (kWaitingForInputResponse -> kHighestPriority) takes
  // precedence over both kRenderingStarved and render-blocking tasks.
  run_order.clear();
  PostTestTasks(&run_order, "D1 CM1 R1 PD1 R2");
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(run_order, testing::ElementsAre("PD1", "CM1", "R1", "R2", "D1"));
}

}  // namespace main_thread_scheduler_impl_unittest
}  // namespace scheduler
}  // namespace blink
