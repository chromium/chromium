// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/task_ui/test/fake_actor_task_ui_model.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check_deref.h"
#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace actor {
namespace {

using Control = ActorTaskUiModel::Control;
using Lifecycle = ActorTaskUiModel::Lifecycle;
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

class DestroyOnUpdateObserver : public ActorTaskUiModel::Observer {
 public:
  // `model` and `other_observer` must be non-null and outlive this observer.
  DestroyOnUpdateObserver(std::unique_ptr<FakeActorTaskUiModel>* model,
                          ActorTaskUiModel::Observer* other_observer)
      : model_(CHECK_DEREF(model)),
        other_observer_(CHECK_DEREF(other_observer)) {}

  void OnTaskUpdated(const TaskView& task) override {
    ++update_count;
    (*model_)->RemoveObserver(this);
    (*model_)->RemoveObserver(&other_observer_.get());
    model_->reset();
  }

  int update_count = 0;

 private:
  const raw_ref<std::unique_ptr<FakeActorTaskUiModel>> model_;
  const raw_ref<ActorTaskUiModel::Observer> other_observer_;
};

class FakeActorTaskUiModelTest : public testing::Test {
 protected:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
};

TEST_F(FakeActorTaskUiModelTest, EmptyByDefault) {
  FakeActorTaskUiModel model;
  EXPECT_TRUE(model.GetTasks().empty());
  EXPECT_FALSE(model.GetTask(TaskUiId(1)).has_value());
}

TEST_F(FakeActorTaskUiModelTest, AddGetAndRemoveTask) {
  FakeActorTaskUiModel model;
  RecordingObserver observer;
  base::ScopedObservation<ActorTaskUiModel, ActorTaskUiModel::Observer>
      observation(&observer);
  observation.Observe(&model);

  TaskView view;
  view.caller_id = "test_caller";
  view.lifecycle = Lifecycle::kRunning;
  view.allowed_controls =
      FakeActorTaskUiModel::DefaultControlsForLifecycle(Lifecycle::kRunning);

  TaskUiId id = model.AddTask(std::move(view));
  EXPECT_FALSE(id.is_null());
  // A new task is reported through `OnTaskUpdated()`.
  ASSERT_EQ(observer.updated.size(), 1u);
  EXPECT_EQ(observer.updated[0].id, id);
  EXPECT_EQ(observer.updated[0].caller_id, "test_caller");

  std::optional<TaskView> fetched = model.GetTask(id);
  ASSERT_TRUE(fetched.has_value());
  EXPECT_EQ(fetched->id, id);
  EXPECT_EQ(fetched->lifecycle, Lifecycle::kRunning);

  model.RemoveTask(id);
  EXPECT_FALSE(model.GetTask(id).has_value());
  EXPECT_TRUE(model.GetTasks().empty());
  EXPECT_THAT(observer.removed, testing::ElementsAre(id));
}

TEST_F(FakeActorTaskUiModelTest, GetTasksSortedMostRecentFirst) {
  FakeActorTaskUiModel model;

  TaskView older;
  older.caller_id = "older";
  older.start_time = base::Time::Now();
  TaskUiId older_id = model.AddTask(std::move(older));

  task_environment_.FastForwardBy(base::Seconds(5));

  const base::Time newer_time = base::Time::Now();
  TaskView newer;
  newer.caller_id = "newer";
  newer.start_time = newer_time;
  TaskUiId newer_id = model.AddTask(std::move(newer));

  // Same timestamp as `newer`: higher TaskUiId sorts first.
  TaskView newest;
  newest.caller_id = "newest";
  newest.start_time = newer_time;
  TaskUiId newest_id = model.AddTask(std::move(newest));

  std::vector<TaskView> tasks = model.GetTasks();
  ASSERT_EQ(tasks.size(), 3u);
  EXPECT_EQ(tasks[0].id, newest_id);
  EXPECT_EQ(tasks[1].id, newer_id);
  EXPECT_EQ(tasks[2].id, older_id);
}

TEST_F(FakeActorTaskUiModelTest, ManualMutatorsNotifyAndNormalizeUserRequest) {
  FakeActorTaskUiModel model;
  RecordingObserver observer;
  TaskView view;
  view.caller_id = "test_caller";
  view.lifecycle = Lifecycle::kRunning;
  TaskUiId id = model.AddTask(std::move(view));
  base::ScopedObservation<ActorTaskUiModel, ActorTaskUiModel::Observer>
      observation(&observer);
  observation.Observe(&model);

  model.AppendWorklog(id, "Step 1");
  ASSERT_EQ(observer.updated.size(), 1u);
  ASSERT_EQ(observer.updated.back().worklog.size(), 1u);
  EXPECT_EQ(observer.updated.back().worklog[0].text, "Step 1");

  model.SetUserRequest(id,
                       UserRequest{.kind = UserRequest::Kind::kConfirmation,
                                   .message = "Confirm?"},
                       {Control::kStop, Control::kResume});
  ASSERT_EQ(observer.updated.size(), 2u);
  EXPECT_EQ(observer.updated.back().lifecycle, Lifecycle::kNeedsUser);
  ASSERT_TRUE(observer.updated.back().user_request.has_value());
  EXPECT_EQ(observer.updated.back().user_request->kind,
            UserRequest::Kind::kConfirmation);

  // Leaving kNeedsUser clears `user_request`.
  model.SetLifecycle(id, Lifecycle::kSucceeded, "ok");
  ASSERT_EQ(observer.updated.size(), 3u);
  EXPECT_EQ(observer.updated.back().lifecycle, Lifecycle::kSucceeded);
  EXPECT_FALSE(observer.updated.back().user_request.has_value());
  EXPECT_EQ(observer.updated.back().outcome_code, "ok");
  EXPECT_TRUE(observer.updated.back().allowed_controls.empty());
}

TEST_F(FakeActorTaskUiModelTest, ControlsAreAsyncAndRespectAllowedControls) {
  FakeActorTaskUiModel model;
  RecordingObserver observer;
  TaskView view;
  view.lifecycle = Lifecycle::kRunning;
  view.allowed_controls = {Control::kStop};
  TaskUiId id = model.AddTask(std::move(view));
  base::ScopedObservation<ActorTaskUiModel, ActorTaskUiModel::Observer>
      observation(&observer);
  observation.Observe(&model);

  // Disallowed control is a no-op but still records the call count.
  model.Pause(id);
  EXPECT_EQ(model.pause_call_count(id), 1);
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_TRUE(observer.updated.empty());
  EXPECT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kRunning);

  // Allowed control transitions asynchronously.
  model.Stop(id);
  EXPECT_EQ(model.stop_call_count(id), 1);
  EXPECT_TRUE(observer.updated.empty());
  EXPECT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kRunning);

  ASSERT_TRUE(base::test::RunUntil([&] { return !observer.updated.empty(); }));
  ASSERT_EQ(observer.updated.size(), 1u);
  EXPECT_EQ(observer.updated[0].lifecycle, Lifecycle::kCancelled);
  EXPECT_TRUE(observer.updated[0].allowed_controls.empty());
}

TEST_F(FakeActorTaskUiModelTest, PauseTakeOverAndResumeTransitions) {
  FakeActorTaskUiModel model;
  TaskView view;
  view.lifecycle = Lifecycle::kRunning;
  view.allowed_controls =
      FakeActorTaskUiModel::DefaultControlsForLifecycle(Lifecycle::kRunning);
  TaskUiId id = model.AddTask(std::move(view));

  model.Pause(id);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return model.GetTask(id)->lifecycle == Lifecycle::kPaused; }));
  EXPECT_EQ(model.pause_call_count(id), 1);
  EXPECT_EQ(model.GetTask(id)->allowed_controls,
            ActorTaskUiModel::Controls(
                {Control::kStop, Control::kTakeOver, Control::kResume}));

  // `TakeOver()` is allowed while paused and transitions to `kUserInControl`.
  model.TakeOver(id);
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kUserInControl);
  EXPECT_EQ(model.take_over_call_count(id), 1);
  EXPECT_EQ(model.GetTask(id)->allowed_controls,
            ActorTaskUiModel::Controls({Control::kStop, Control::kResume}));

  model.Resume(id);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return model.GetTask(id)->lifecycle == Lifecycle::kRunning; }));
  EXPECT_EQ(model.resume_call_count(id), 1);

  model.TakeOver(id);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return model.GetTask(id)->lifecycle == Lifecycle::kUserInControl;
  }));
  EXPECT_EQ(model.take_over_call_count(id), 2);

  model.Resume(id);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return model.GetTask(id)->lifecycle == Lifecycle::kRunning; }));
  EXPECT_EQ(model.resume_call_count(id), 2);
}

TEST_F(FakeActorTaskUiModelTest, AppendWorklogIgnoresEmptyAndTerminal) {
  FakeActorTaskUiModel model;
  RecordingObserver observer;
  TaskView view;
  view.lifecycle = Lifecycle::kRunning;
  TaskUiId id = model.AddTask(std::move(view));
  base::ScopedObservation<ActorTaskUiModel, ActorTaskUiModel::Observer>
      observation(&observer);
  observation.Observe(&model);

  // Empty text is ignored.
  model.AppendWorklog(id, "");
  EXPECT_TRUE(observer.updated.empty());
  EXPECT_TRUE(model.GetTask(id)->worklog.empty());

  model.AppendWorklog(id, "Step 1");
  ASSERT_EQ(model.GetTask(id)->worklog.size(), 1u);
  EXPECT_EQ(model.GetTask(id)->worklog[0].text, "Step 1");

  // Terminal tasks ignore further worklog entries.
  model.SetLifecycle(id, Lifecycle::kSucceeded, "ok");
  const size_t updates_before = observer.updated.size();
  model.AppendWorklog(id, "After completion");
  EXPECT_EQ(observer.updated.size(), updates_before);
  ASSERT_EQ(model.GetTask(id)->worklog.size(), 1u);
  EXPECT_EQ(model.GetTask(id)->worklog[0].text, "Step 1");
}

TEST_F(FakeActorTaskUiModelTest,
       UpdateTaskReplacesViewAndNormalizesUserRequest) {
  FakeActorTaskUiModel model;
  RecordingObserver observer;
  TaskView view;
  view.caller_id = "test_caller";
  view.lifecycle = Lifecycle::kNeedsUser;
  view.user_request =
      UserRequest{.kind = UserRequest::Kind::kSignIn, .message = "Sign in"};
  TaskUiId id = model.AddTask(std::move(view));
  base::ScopedObservation<ActorTaskUiModel, ActorTaskUiModel::Observer>
      observation(&observer);
  observation.Observe(&model);

  // Updating to a non-kNeedsUser lifecycle clears user_request.
  TaskView updated = *model.GetTask(id);
  updated.lifecycle = Lifecycle::kRunning;
  updated.phase = "resumed";
  model.UpdateTask(updated);

  ASSERT_EQ(observer.updated.size(), 1u);
  EXPECT_EQ(observer.updated[0].lifecycle, Lifecycle::kRunning);
  EXPECT_EQ(observer.updated[0].phase, "resumed");
  EXPECT_FALSE(observer.updated[0].user_request.has_value());
}

TEST_F(FakeActorTaskUiModelTest,
       AnswerUserRequestRecordsCallsTransitionsAndDedupesDoubleSubmit) {
  FakeActorTaskUiModel model;
  TaskView view;
  view.lifecycle = Lifecycle::kNeedsUser;
  view.user_request = UserRequest{.kind = UserRequest::Kind::kReply,
                                  .title = "Select address",
                                  .message = "Which shipping address?",
                                  .options = {"Home", "Work"}};
  const TaskUiId id = model.AddTask(std::move(view));
  const ActorTaskUiModel::UserRequestId request_id =
      model.GetTask(id)->user_request->id;
  ASSERT_FALSE(request_id.is_null());

  // Invalid / stale answer is recorded for test inspection but does not
  // transition the task.
  model.AnswerUserRequest(
      id, ActorTaskUiModel::UserResponse{
              .request_id = ActorTaskUiModel::UserRequestId::FromUnsafeValue(
                  request_id.value() + 1),
              .action = ActorTaskUiModel::UserResponse::Action::kReply,
              .selected_option_index = 0});
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kNeedsUser);
  EXPECT_EQ(model.answered_user_requests(id).size(), 1u);

  // Queuing a valid answer twice before posted tasks run transitions only once.
  RecordingObserver observer;
  base::ScopedObservation<ActorTaskUiModel, ActorTaskUiModel::Observer>
      observation(&observer);
  observation.Observe(&model);

  const ActorTaskUiModel::UserResponse valid{
      .request_id = request_id,
      .action = ActorTaskUiModel::UserResponse::Action::kReply,
      .selected_option_index = 1};
  model.AnswerUserRequest(id, valid);
  model.AnswerUserRequest(id, valid);
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kRunning);
  EXPECT_FALSE(model.GetTask(id)->user_request.has_value());
  EXPECT_EQ(observer.updated.size(), 1u);
  EXPECT_EQ(model.answered_user_requests(id).size(), 3u);
}

TEST_F(FakeActorTaskUiModelTest, ConflictingQueuedControlDoesNotOverrideStop) {
  FakeActorTaskUiModel model;
  RecordingObserver observer;
  TaskView view;
  view.lifecycle = Lifecycle::kRunning;
  view.allowed_controls =
      FakeActorTaskUiModel::DefaultControlsForLifecycle(Lifecycle::kRunning);
  TaskUiId id = model.AddTask(std::move(view));
  base::ScopedObservation<ActorTaskUiModel, ActorTaskUiModel::Observer>
      observation(&observer);
  observation.Observe(&model);

  // Queue Pause right after Stop before the posted Stop task runs.
  model.Stop(id);
  model.Pause(id);

  task_environment_.FastForwardBy(base::TimeDelta());

  ASSERT_EQ(observer.updated.size(), 1u);
  EXPECT_EQ(observer.updated[0].lifecycle, Lifecycle::kCancelled);
  EXPECT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kCancelled);
}

TEST_F(FakeActorTaskUiModelTest, AutoGeneratedIdDoesNotReuseRemovedExplicitId) {
  FakeActorTaskUiModel model;
  TaskView first;
  first.id = TaskUiId(1);
  first.lifecycle = Lifecycle::kRunning;
  first.allowed_controls = {Control::kStop};
  model.AddTask(std::move(first));

  model.Stop(TaskUiId(1));
  model.RemoveTask(TaskUiId(1));

  TaskView second;
  second.lifecycle = Lifecycle::kRunning;
  TaskUiId second_id = model.AddTask(std::move(second));
  EXPECT_NE(second_id, TaskUiId(1));
  EXPECT_EQ(model.stop_call_count(second_id), 0);

  // Stale Stop(TaskUiId(1)) must not affect `second_id`.
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_EQ(model.GetTask(second_id)->lifecycle, Lifecycle::kRunning);
}

TEST_F(FakeActorTaskUiModelTest, DestroyModelInsideObserverCallbackIsSafe) {
  auto model = std::make_unique<FakeActorTaskUiModel>();
  RecordingObserver second_observer;
  DestroyOnUpdateObserver destroying_observer(&model, &second_observer);

  TaskView view;
  view.lifecycle = Lifecycle::kRunning;
  view.allowed_controls = {Control::kStop};
  TaskUiId id = model->AddTask(std::move(view));
  // Observe after the task is added, so the first update is the one `Stop()`
  // causes.
  model->AddObserver(&destroying_observer);
  model->AddObserver(&second_observer);

  model->Stop(id);
  ASSERT_TRUE(base::test::RunUntil([&] { return model == nullptr; }));
  EXPECT_EQ(destroying_observer.update_count, 1);
  EXPECT_TRUE(second_observer.updated.empty());
}

TEST_F(FakeActorTaskUiModelTest,
       FocusTabRecordsCallCountWithoutChangingLifecycle) {
  FakeActorTaskUiModel model;
  TaskView task;
  task.lifecycle = Lifecycle::kRunning;
  task.allowed_controls =
      FakeActorTaskUiModel::DefaultControlsForLifecycle(Lifecycle::kRunning);
  const TaskUiId id = model.AddTask(std::move(task));

  EXPECT_EQ(model.focus_tab_call_count(id), 0);
  model.FocusTab(id);
  model.FocusTab(id);
  task_environment_.FastForwardBy(base::TimeDelta());

  EXPECT_EQ(model.focus_tab_call_count(id), 2);
  EXPECT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kRunning);
}

TEST_F(FakeActorTaskUiModelTest,
       AssignsMonotonicUserRequestIdsAndAdvancesPastExplicitIds) {
  FakeActorTaskUiModel model;
  TaskView task;
  task.lifecycle = Lifecycle::kRunning;
  const TaskUiId id = model.AddTask(std::move(task));

  model.SetUserRequest(
      id,
      UserRequest{.kind = UserRequest::Kind::kConfirmation, .message = "First"},
      {Control::kStop});
  ASSERT_TRUE(model.GetTask(id)->user_request.has_value());
  const ActorTaskUiModel::UserRequestId first_id =
      model.GetTask(id)->user_request->id;
  EXPECT_FALSE(first_id.is_null());

  // Unrelated updates while staying in `kNeedsUser` preserve the active ID.
  model.AppendWorklog(id, "Waiting on user");
  ASSERT_TRUE(model.GetTask(id)->user_request.has_value());
  EXPECT_EQ(model.GetTask(id)->user_request->id, first_id);

  // A subsequent prompt with a null ID gets a strictly greater ID.
  model.SetUserRequest(id,
                       UserRequest{.kind = UserRequest::Kind::kReply,
                                   .message = "Second",
                                   .allows_free_text = true},
                       {Control::kStop});
  ASSERT_TRUE(model.GetTask(id)->user_request.has_value());
  const ActorTaskUiModel::UserRequestId second_id =
      model.GetTask(id)->user_request->id;
  EXPECT_GT(second_id, first_id);

  // An explicit non-null ID advances the generator so later auto-assigned IDs
  // stay strictly increasing and do not collide.
  const ActorTaskUiModel::UserRequestId seeded_id =
      ActorTaskUiModel::UserRequestId::FromUnsafeValue(9);
  model.SetUserRequest(id,
                       UserRequest{.id = seeded_id,
                                   .kind = UserRequest::Kind::kSignIn,
                                   .message = "Seeded"},
                       {Control::kStop});
  ASSERT_TRUE(model.GetTask(id)->user_request.has_value());
  EXPECT_EQ(model.GetTask(id)->user_request->id, seeded_id);

  model.SetUserRequest(id,
                       UserRequest{.kind = UserRequest::Kind::kConfirmation,
                                   .message = "After seeded"},
                       {Control::kStop});
  ASSERT_TRUE(model.GetTask(id)->user_request.has_value());
  EXPECT_GT(model.GetTask(id)->user_request->id, seeded_id);

  // Passive `kActOnPage` and `kOther` prompts keep a null ID unless explicitly
  // seeded so surfaces do not draw inline answer controls.
  model.SetUserRequest(id,
                       UserRequest{.kind = UserRequest::Kind::kActOnPage,
                                   .message = "Solve CAPTCHA on page"},
                       {Control::kStop, Control::kTakeOver});
  ASSERT_TRUE(model.GetTask(id)->user_request.has_value());
  EXPECT_TRUE(model.GetTask(id)->user_request->id.is_null());

  // Passive `kReply` (no options and no free text) also keeps a null ID.
  model.SetUserRequest(id,
                       UserRequest{.kind = UserRequest::Kind::kReply,
                                   .message = "Answer in caller surface"},
                       {Control::kStop});
  ASSERT_TRUE(model.GetTask(id)->user_request.has_value());
  EXPECT_TRUE(model.GetTask(id)->user_request->id.is_null());
}

}  // namespace
}  // namespace actor
