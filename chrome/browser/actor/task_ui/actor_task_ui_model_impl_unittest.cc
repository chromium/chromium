// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/task_ui/actor_task_ui_model_impl.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/actor/actor_keyed_service_fake.h"
#include "chrome/browser/actor/actor_surface_registry.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_task_options.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/task_source_info.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace actor {
namespace {

using ::testing::ElementsAre;
using ::testing::Field;
using Lifecycle = ActorTaskUiModel::Lifecycle;
using State = ActorTask::State;
using TaskUiId = ActorTaskUiModel::TaskUiId;
using TaskView = ActorTaskUiModel::TaskView;
using UserRequest = ActorTaskUiModel::UserRequest;

class RecordingObserver : public ActorTaskUiModel::Observer {
 public:
  void OnTaskUpdated(const TaskView& task) override { updated.push_back(task); }
  void OnTaskRemoved(TaskUiId id) override { removed.push_back(id); }

  std::vector<TaskView> updated;
  std::vector<TaskUiId> removed;
};

class ActorTaskUiModelImplTest : public testing::Test {
 public:
  void SetUp() override {
    profile_ =
        TestingProfile::Builder()
            .AddTestingFactory(
                ActorKeyedServiceFactory::GetInstance(),
                base::BindRepeating([](content::BrowserContext* context)
                                        -> std::unique_ptr<KeyedService> {
                  return std::make_unique<ActorKeyedServiceFake>(
                      Profile::FromBrowserContext(context));
                }))
            .Build();
    observation_.Observe(&model());
  }

  ActorKeyedServiceFake& service() {
    return static_cast<ActorKeyedServiceFake&>(
        *ActorKeyedService::Get(profile_.get()));
  }
  ActorTaskUiModel& model() { return *service().GetActorTaskUiModel(); }

  // Creates a task from `client`. The model lists only browser actuation tasks.
  ActorTask& CreateTask(
      TaskSourceInfo::Client client = TaskSourceInfo::Client::kBrowserActuator,
      std::optional<ActorTaskOptions> options = std::nullopt) {
    return *service().GetTask(service().CreateTaskForTesting(
        TaskSourceInfo(client, /*id=*/std::nullopt), std::move(options)));
  }

  // Creates a task that has started acting, so that it can be interrupted.
  ActorTask& CreateRunningTask() {
    ActorTask& task = CreateTask();
    task.SetState(State::kReflecting);
    return task;
  }

  TaskView TaskViewOf(TaskId actor_task_id) {
    for (const TaskView& task_view : model().GetTasks()) {
      if (task_view.actor_task_id == actor_task_id) {
        return task_view;
      }
    }
    ADD_FAILURE() << "No view for " << actor_task_id;
    return TaskView();
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_{features::kGlicActor};
  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<TestingProfile> profile_;
  RecordingObserver observer_;
  base::ScopedObservation<ActorTaskUiModel, ActorTaskUiModel::Observer>
      observation_{&observer_};
};

TEST_F(ActorTaskUiModelImplTest, AddsTaskWhenCreated) {
  const TaskId id = CreateTask().id();

  ASSERT_EQ(observer_.updated.size(), 1u);
  EXPECT_EQ(observer_.updated[0].actor_task_id, id);
  EXPECT_EQ(observer_.updated[0].lifecycle, Lifecycle::kStarting);
  EXPECT_EQ(model().GetTask(observer_.updated[0].id)->actor_task_id, id);
}

TEST_F(ActorTaskUiModelImplTest, IgnoresTasksFromOtherClients) {
  CreateTask(TaskSourceInfo::Client::kGlic).SetState(State::kReflecting);

  EXPECT_TRUE(model().GetTasks().empty());
  EXPECT_TRUE(observer_.updated.empty());
}

TEST_F(ActorTaskUiModelImplTest, GetTaskReturnsNulloptForUnknownId) {
  CreateTask();
  EXPECT_FALSE(model().GetTask(TaskUiId(1000)).has_value());
}

TEST_F(ActorTaskUiModelImplTest, ListsMostRecentlyStartedFirst) {
  const TaskId first = CreateTask().id();
  task_environment_.FastForwardBy(base::Seconds(1));
  const TaskId second = CreateTask().id();
  // Same start time as `second`.
  const TaskId third = CreateTask().id();

  EXPECT_THAT(model().GetTasks(),
              ElementsAre(Field(&TaskView::actor_task_id, third),
                          Field(&TaskView::actor_task_id, second),
                          Field(&TaskView::actor_task_id, first)));
}

TEST_F(ActorTaskUiModelImplTest, MapsStateToLifecycle) {
  ActorTask& task = CreateRunningTask();
  EXPECT_EQ(TaskViewOf(task.id()).lifecycle, Lifecycle::kRunning);

  task.Pause(/*from_actor=*/false);
  EXPECT_EQ(observer_.updated.back().lifecycle, Lifecycle::kPaused);

  task.Resume();
  EXPECT_EQ(observer_.updated.back().lifecycle, Lifecycle::kRunning);

  task.Pause(/*from_actor=*/true);
  EXPECT_EQ(observer_.updated.back().lifecycle, Lifecycle::kNeedsUser);

  ActorTask& waiting = CreateRunningTask();
  waiting.Interrupt(/*retain_user_control=*/false,
                    ActorTask::InterruptReason::kWaitingUserConfirmation);
  EXPECT_EQ(TaskViewOf(waiting.id()).lifecycle, Lifecycle::kNeedsUser);

  ActorTask& stopped = CreateRunningTask();
  service().StopTask(stopped.id(), ActorTask::StoppedReason::kStoppedByUser);
  EXPECT_EQ(observer_.updated.back().lifecycle, Lifecycle::kCancelled);
}

TEST_F(ActorTaskUiModelImplTest, DoesNotNotifyWhenTaskViewIsUnchanged) {
  ActorTask& task = CreateTask();
  task.SetState(State::kActing);
  ASSERT_EQ(observer_.updated.size(), 2u);

  // Both states map to `kRunning`, so the view doesn't change.
  task.SetState(State::kReflecting);
  EXPECT_EQ(observer_.updated.size(), 2u);
}

TEST_F(ActorTaskUiModelImplTest, InterruptReasonBecomesUserRequest) {
  using enum ActorTask::InterruptReason;
  const struct {
    ActorTask::InterruptReason reason;
    UserRequest::Kind kind;
  } kCases[] = {
      {kWaitingUserConfirmation, UserRequest::Kind::kConfirmation},
      {kWaitingUserInput, UserRequest::Kind::kReply},
      {kWaitingUserClarification, UserRequest::Kind::kReply},
      {kWaitingUserTakeOver, UserRequest::Kind::kActOnPage},
      {kWaitingIrrelevantUserInput, UserRequest::Kind::kOther},
  };
  for (const auto& test_case : kCases) {
    ActorTask& task = CreateRunningTask();
    task.Interrupt(/*retain_user_control=*/false, test_case.reason);

    const TaskView task_view = TaskViewOf(task.id());
    EXPECT_EQ(task_view.lifecycle, Lifecycle::kNeedsUser);
    ASSERT_TRUE(task_view.user_request);
    EXPECT_EQ(task_view.user_request->kind, test_case.kind);
  }
}

TEST_F(ActorTaskUiModelImplTest, PausedByActorAsksUserToActOnPage) {
  ActorTask& task = CreateRunningTask();
  task.Pause(/*from_actor=*/true);

  const TaskView task_view = TaskViewOf(task.id());
  EXPECT_EQ(task_view.lifecycle, Lifecycle::kNeedsUser);
  ASSERT_TRUE(task_view.user_request);
  EXPECT_EQ(task_view.user_request->kind, UserRequest::Kind::kActOnPage);

  task.Resume();
  EXPECT_FALSE(TaskViewOf(task.id()).user_request);
}

TEST_F(ActorTaskUiModelImplTest, PausedByActorIgnoresEarlierInterruptReason) {
  ActorTask& task = CreateRunningTask();
  task.Interrupt(/*retain_user_control=*/false,
                 ActorTask::InterruptReason::kWaitingUserConfirmation);
  // The interrupt reason stays set after the actor pauses the task.
  task.Pause(/*from_actor=*/true);

  const TaskView task_view = TaskViewOf(task.id());
  ASSERT_TRUE(task_view.user_request);
  EXPECT_EQ(task_view.user_request->kind, UserRequest::Kind::kActOnPage);
}

TEST_F(ActorTaskUiModelImplTest, StepProgressAddsWorklogEntries) {
  ActorTask& task = CreateRunningTask();
  task.SetStepProgress("Opening the page");
  task_environment_.FastForwardBy(base::Seconds(1));
  task.SetStepProgress("Filling in the form");
  task.SetStepProgress("");

  const TaskView task_view = TaskViewOf(task.id());
  ASSERT_EQ(task_view.worklog.size(), 2u);
  EXPECT_EQ(task_view.worklog[0].text, "Opening the page");
  EXPECT_EQ(task_view.worklog[1].text, "Filling in the form");
  EXPECT_EQ(task_view.worklog[1].time - task_view.worklog[0].time,
            base::Seconds(1));
  EXPECT_EQ(observer_.updated.back().worklog.size(), 2u);
}

// Surfaces decide how many entries to show, so the model drops none.
TEST_F(ActorTaskUiModelImplTest, KeepsWholeWorklog) {
  constexpr size_t kEntryCount = 51;
  ActorTask& task = CreateRunningTask();
  for (size_t i = 0; i < kEntryCount; ++i) {
    task.SetStepProgress("Step " + base::NumberToString(i));
  }

  const TaskView task_view = TaskViewOf(task.id());
  ASSERT_EQ(task_view.worklog.size(), kEntryCount);
  for (size_t i = 0; i < kEntryCount; ++i) {
    EXPECT_EQ(task_view.worklog[i].text, "Step " + base::NumberToString(i));
  }
}

// An observer that checks, on every update, that the service already lists
// the task.
class ServiceListsTaskObserver : public ActorTaskUiModel::Observer {
 public:
  explicit ServiceListsTaskObserver(ActorKeyedService& service)
      : service_(service) {}

  void OnTaskUpdated(const TaskView& task) override {
    ++update_count;
    EXPECT_TRUE(service_->GetTask(*task.actor_task_id));
  }

  int update_count = 0;

 private:
  const raw_ref<ActorKeyedService> service_;
};

TEST_F(ActorTaskUiModelImplTest, ListsTaskWithInitialSurfaceOnceServiceDoes) {
  ServiceListsTaskObserver observer(service());
  base::ScopedObservation<ActorTaskUiModel, ActorTaskUiModel::Observer>
      observation(&observer);
  observation.Observe(&model());

  // A headless task gets its actor surface before the service lists it.
  ActorTaskOptions options;
  options.execution_mode = proto::TargetSurface::HEADLESS;
  ActorTask& task =
      CreateTask(TaskSourceInfo::Client::kBrowserActuator, std::move(options));

  EXPECT_EQ(observer.update_count, 1);
  ASSERT_FALSE(task.GetLastActuatedActorSurface().is_null());
  EXPECT_EQ(TaskViewOf(task.id()).actor_surface_handle,
            task.GetLastActuatedActorSurface());
}

TEST_F(ActorTaskUiModelImplTest, NotifiesWhenActorSurfacesChangeInPlace) {
  ActorTask& task = CreateRunningTask();
  const size_t update_count = observer_.updated.size();

  // For example, a headless actor surface moved into a tab: the handle stays
  // the same, but the tab behind it changes.
  service().NotifyTaskSurfacesChanged(task);

  EXPECT_EQ(observer_.updated.size(), update_count + 1);
}

TEST_F(ActorTaskUiModelImplTest, IgnoresStepProgressOfUnlistedOrEndedTasks) {
  ActorTask& other_client = CreateTask(TaskSourceInfo::Client::kGlic);
  service().NotifyTaskStepProgressChanged(other_client, "Opening the page");
  EXPECT_TRUE(model().GetTasks().empty());

  ActorTask& task = CreateRunningTask();
  service().StopTask(task.id(), ActorTask::StoppedReason::kTaskComplete);
  const size_t update_count = observer_.updated.size();
  // `task` stays alive until a posted task deletes it.
  service().NotifyTaskStepProgressChanged(task, "Too late");
  EXPECT_EQ(observer_.updated.size(), update_count);
  EXPECT_TRUE(TaskViewOf(task.id()).worklog.empty());
}

TEST_F(ActorTaskUiModelImplTest, IgnoresActorSurfaceChangesOfEndedTasks) {
  ActorTask& task = CreateRunningTask();
  service().StopTask(task.id(), ActorTask::StoppedReason::kTaskComplete);
  const size_t update_count = observer_.updated.size();
  // `task` stays alive until a posted task deletes it.
  service().NotifyTaskSurfacesChanged(task);
  EXPECT_EQ(observer_.updated.size(), update_count);
}

TEST_F(ActorTaskUiModelImplTest,
       DoesNotNotifyWhenRequestAndWorklogAreUnchanged) {
  ActorTask& task = CreateRunningTask();
  task.SetStepProgress("Opening the page");
  task.Interrupt(/*retain_user_control=*/true,
                 ActorTask::InterruptReason::kWaitingUserTakeOver);
  const TaskView before = TaskViewOf(task.id());
  ASSERT_TRUE(before.user_request);
  ASSERT_EQ(before.worklog.size(), 1u);
  const size_t update_count = observer_.updated.size();

  // A new state with the same lifecycle, user request, and worklog.
  task.Pause(/*from_actor=*/true);
  ASSERT_EQ(task.GetState(), State::kPausedByActor);
  EXPECT_EQ(observer_.updated.size(), update_count);
  EXPECT_EQ(TaskViewOf(task.id()), before);
}

TEST_F(ActorTaskUiModelImplTest, KeepsLastSurfaceAfterTaskEnds) {
  ActorTask& task = CreateTask();
  const TaskId id = task.id();
  tabs::MockTabInterface tab;
  ON_CALL(tab, GetProfile).WillByDefault(testing::Return(profile_.get()));
  service().GetSurfaceRegistry().OnTabCreated(tab);
  AddTabToTask(tab, task);

  const ActorSurfaceHandle handle = ActorSurfaceHandle::From(tab.GetHandle());
  EXPECT_EQ(TaskViewOf(id).actor_surface_handle, handle);

  service().StopTask(id, ActorTask::StoppedReason::kTaskComplete);
  EXPECT_EQ(TaskViewOf(id).actor_surface_handle, handle);
}

TEST_F(ActorTaskUiModelImplTest, KeepsFinishedTaskAfterServiceDropsIt) {
  ActorTask& task = CreateRunningTask();
  const TaskId id = task.id();
  base::WeakPtr<ActorTask> weak_task = task.GetWeakPtr();
  task.SetStepProgress("Opening the page");
  service().StopTask(id, ActorTask::StoppedReason::kTaskComplete);
  // The service deletes the task in a posted task.
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_FALSE(weak_task);

  const TaskView task_view = TaskViewOf(id);
  EXPECT_EQ(task_view.lifecycle, Lifecycle::kSucceeded);
  EXPECT_EQ(task_view.worklog.size(), 1u);
  EXPECT_TRUE(observer_.removed.empty());
}

}  // namespace
}  // namespace actor
