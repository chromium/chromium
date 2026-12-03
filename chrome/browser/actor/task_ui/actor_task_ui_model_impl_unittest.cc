// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/task_ui/actor_task_ui_model_impl.h"

#include <memory>
#include <optional>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/actor/actor_keyed_service_fake.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/task_source_info.h"
#include "components/keyed_service/core/keyed_service.h"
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
  ActorTask& CreateTask(TaskSourceInfo::Client client =
                            TaskSourceInfo::Client::kBrowserActuator) {
    return *service().GetTask(service().CreateTaskForTesting(
        TaskSourceInfo(client, /*id=*/std::nullopt)));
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

TEST_F(ActorTaskUiModelImplTest, KeepsFinishedTaskAfterServiceDropsIt) {
  ActorTask& task = CreateRunningTask();
  const TaskId id = task.id();
  base::WeakPtr<ActorTask> weak_task = task.GetWeakPtr();
  service().StopTask(id, ActorTask::StoppedReason::kTaskComplete);
  // The service deletes the task in a posted task.
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_FALSE(weak_task);

  EXPECT_EQ(TaskViewOf(id).lifecycle, Lifecycle::kSucceeded);
  EXPECT_TRUE(observer_.removed.empty());
}

}  // namespace
}  // namespace actor
