// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/task_ui/test/fake_scripted_actor_task_ui_model.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check_deref.h"
#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "chrome/browser/actor/task_ui/actor_task_client_ui_config.h"
#include "chrome/browser/actor/task_ui/test/fake_actor_task_ui_model.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace actor {
namespace {

using Control = ActorTaskUiModel::Control;
using Lifecycle = ActorTaskUiModel::Lifecycle;
using TaskUiId = ActorTaskUiModel::TaskUiId;
using TaskView = ActorTaskUiModel::TaskView;
using UserRequest = ActorTaskUiModel::UserRequest;
using StartMode = FakeScriptedActorTaskUiModel::StartMode;
using Step = FakeScriptedActorTaskUiModel::Step;
using TaskScript = FakeScriptedActorTaskUiModel::TaskScript;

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
  DestroyOnUpdateObserver(std::unique_ptr<FakeScriptedActorTaskUiModel>* model,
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
  const raw_ref<std::unique_ptr<FakeScriptedActorTaskUiModel>> model_;
  const raw_ref<ActorTaskUiModel::Observer> other_observer_;
};

class FakeScriptedActorTaskUiModelTest : public testing::Test {
 protected:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
};

TEST_F(FakeScriptedActorTaskUiModelTest, StopCancelsTaskAndStopsScript) {
  TaskScript script;
  script.initial_task.lifecycle = Lifecycle::kRunning;
  script.initial_task.allowed_controls =
      FakeActorTaskUiModel::DefaultControlsForLifecycle(Lifecycle::kRunning);
  script.steps = {
      Step::AppendWorklog("Should not run", base::Seconds(2)),
      Step::SetLifecycle(Lifecycle::kSucceeded, base::Seconds(2)),
  };

  FakeScriptedActorTaskUiModel model({std::move(script)});
  RecordingObserver observer;
  base::ScopedObservation<ActorTaskUiModel, ActorTaskUiModel::Observer>
      observation(&observer);
  observation.Observe(&model);

  TaskUiId id = model.GetTasks()[0].id;
  model.Stop(id);
  task_environment_.FastForwardBy(base::Seconds(10));

  ASSERT_EQ(observer.updated.size(), 1u);
  EXPECT_EQ(observer.updated[0].lifecycle, Lifecycle::kCancelled);
  EXPECT_TRUE(observer.updated[0].worklog.empty());
}

TEST_F(FakeScriptedActorTaskUiModelTest,
       PauseAndResumeSuspendAndContinueScript) {
  TaskScript script;
  script.initial_task.lifecycle = Lifecycle::kRunning;
  script.initial_task.allowed_controls =
      FakeActorTaskUiModel::DefaultControlsForLifecycle(Lifecycle::kRunning);
  script.steps = {
      Step::AppendWorklog("Step 1", base::Seconds(2)),
      Step::Finish(Lifecycle::kSucceeded, "ok", base::Seconds(2)),
  };

  FakeScriptedActorTaskUiModel model({std::move(script)});
  TaskUiId id = model.GetTasks()[0].id;

  // Pause before Step 1 fires.
  task_environment_.FastForwardBy(base::Seconds(1));
  model.Pause(id);
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kPaused);

  // Script stays suspended while paused.
  task_environment_.FastForwardBy(base::Seconds(10));
  EXPECT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kPaused);
  EXPECT_TRUE(model.GetTask(id)->worklog.empty());

  // Resume continues remaining steps.
  model.Resume(id);
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kRunning);

  task_environment_.FastForwardBy(base::Seconds(5));
  EXPECT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kSucceeded);
  ASSERT_EQ(model.GetTask(id)->worklog.size(), 1u);
  EXPECT_EQ(model.GetTask(id)->worklog[0].text, "Step 1");
}

TEST_F(FakeScriptedActorTaskUiModelTest,
       TakeOverAndResumeSuspendAndContinueScript) {
  TaskScript script;
  script.initial_task.lifecycle = Lifecycle::kRunning;
  script.initial_task.allowed_controls =
      FakeActorTaskUiModel::DefaultControlsForLifecycle(Lifecycle::kRunning);
  script.steps = {
      Step::RequestUser(UserRequest::Kind::kSignIn, "Sign in",
                        {Control::kStop, Control::kTakeOver, Control::kResume},
                        base::Seconds(1)),
      Step::SetLifecycle(Lifecycle::kSucceeded, base::Seconds(1)),
  };

  FakeScriptedActorTaskUiModel model({std::move(script)});
  TaskUiId id = model.GetTasks()[0].id;

  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kNeedsUser);
  ASSERT_TRUE(model.GetTask(id)->user_request.has_value());

  // Waiting for resume: advancing time alone does not finish the task.
  task_environment_.FastForwardBy(base::Seconds(10));
  EXPECT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kNeedsUser);

  model.TakeOver(id);
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kUserInControl);
  EXPECT_FALSE(model.GetTask(id)->user_request.has_value());

  model.Resume(id);
  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kSucceeded);
}

TEST_F(FakeScriptedActorTaskUiModelTest, ScriptedPauseStepWaitsForResume) {
  TaskScript script;
  script.initial_task.lifecycle = Lifecycle::kRunning;
  script.initial_task.allowed_controls =
      FakeActorTaskUiModel::DefaultControlsForLifecycle(Lifecycle::kRunning);
  script.steps = {
      Step::SetLifecycle(Lifecycle::kPaused, base::Seconds(1)),
      Step::Finish(Lifecycle::kSucceeded, "ok", base::Seconds(1)),
  };

  FakeScriptedActorTaskUiModel model({std::move(script)});
  TaskUiId id = model.GetTasks()[0].id;

  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kPaused);

  // Subsequent step does not run while paused.
  task_environment_.FastForwardBy(base::Seconds(10));
  EXPECT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kPaused);

  model.Resume(id);
  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kSucceeded);
}

TEST_F(FakeScriptedActorTaskUiModelTest,
       TakeOverWhilePausedKeepsScriptSuspended) {
  TaskScript script;
  script.initial_task.lifecycle = Lifecycle::kRunning;
  script.initial_task.allowed_controls =
      FakeActorTaskUiModel::DefaultControlsForLifecycle(Lifecycle::kRunning);
  script.steps = {
      Step::AppendWorklog("After resume", base::Seconds(1)),
      Step::SetLifecycle(Lifecycle::kSucceeded, base::Seconds(1)),
  };

  FakeScriptedActorTaskUiModel model({std::move(script)});
  TaskUiId id = model.GetTasks()[0].id;

  model.Pause(id);
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kPaused);

  model.TakeOver(id);
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kUserInControl);

  task_environment_.FastForwardBy(base::Seconds(10));
  EXPECT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kUserInControl);
  EXPECT_TRUE(model.GetTask(id)->worklog.empty());

  model.Resume(id);
  task_environment_.FastForwardBy(base::Seconds(3));
  EXPECT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kSucceeded);
  ASSERT_EQ(model.GetTask(id)->worklog.size(), 1u);
  EXPECT_EQ(model.GetTask(id)->worklog[0].text, "After resume");
}

TEST_F(FakeScriptedActorTaskUiModelTest, ScriptStepTiming) {
  TaskScript script;
  script.initial_task.caller_id = "timed";
  script.initial_task.lifecycle = Lifecycle::kStarting;
  script.steps = {
      Step::SetLifecycle(Lifecycle::kRunning, base::Seconds(1), "phase_1"),
      Step::Finish(Lifecycle::kSucceeded, "ok", base::Seconds(1)),
  };

  FakeScriptedActorTaskUiModel model;
  RecordingObserver observer;
  base::ScopedObservation<ActorTaskUiModel, ActorTaskUiModel::Observer>
      observation(&observer);
  observation.Observe(&model);

  model.StartScenario({std::move(script)});
  ASSERT_EQ(observer.updated.size(), 1u);
  TaskUiId id = observer.updated[0].id;
  EXPECT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kStarting);

  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kRunning);
  EXPECT_EQ(model.GetTask(id)->phase, "phase_1");

  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kSucceeded);
  EXPECT_EQ(model.GetTask(id)->outcome_code, "ok");
}

TEST_F(FakeScriptedActorTaskUiModelTest,
       StartModeOnFirstObserverDefersPlayback) {
  FakeScriptedActorTaskUiModel model(
      *FakeScriptedActorTaskUiModel::GetScenario("success"),
      StartMode::kOnFirstObserver);

  // Even after a long delay before any observer attaches, playback has not
  // started.
  task_environment_.FastForwardBy(base::Seconds(60));
  EXPECT_TRUE(model.GetTasks().empty());

  RecordingObserver observer;
  base::ScopedObservation<ActorTaskUiModel, ActorTaskUiModel::Observer>
      observation(&observer);
  observation.Observe(&model);

  // `AddObserver()` posts playback instead of firing callbacks synchronously,
  // so `Observe()` followed by `GetTasks()` does not duplicate initial tasks.
  EXPECT_TRUE(observer.updated.empty());
  EXPECT_TRUE(model.GetTasks().empty());

  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_EQ(observer.updated.size(), 1u);
  EXPECT_EQ(observer.updated[0].lifecycle, Lifecycle::kStarting);

  task_environment_.FastForwardBy(base::Seconds(10));
  ASSERT_EQ(model.GetTasks().size(), 1u);
  EXPECT_EQ(model.GetTasks()[0].lifecycle, Lifecycle::kSucceeded);
}

TEST_F(FakeScriptedActorTaskUiModelTest,
       StartScenarioCancelsPendingStepsAndQueuedControls) {
  constexpr TaskUiId kExplicitId(42);

  TaskScript first_script;
  first_script.initial_task.id = kExplicitId;
  first_script.initial_task.lifecycle = Lifecycle::kRunning;
  first_script.initial_task.allowed_controls =
      FakeActorTaskUiModel::DefaultControlsForLifecycle(Lifecycle::kRunning);
  first_script.steps = {
      Step::AppendWorklog("Stale step", base::Seconds(2)),
  };

  FakeScriptedActorTaskUiModel model;
  RecordingObserver observer;
  base::ScopedObservation<ActorTaskUiModel, ActorTaskUiModel::Observer>
      observation(&observer);
  observation.Observe(&model);

  model.StartScenario({std::move(first_script)});

  // Queue a `Stop()` on `kExplicitId`, then replace the scenario with a new
  // task reusing `kExplicitId` before the queued `Stop()` or step runs.
  model.Stop(kExplicitId);

  TaskScript second_script;
  second_script.initial_task.id = kExplicitId;
  second_script.initial_task.caller_id = "fresh";
  second_script.initial_task.lifecycle = Lifecycle::kRunning;
  second_script.initial_task.allowed_controls =
      FakeActorTaskUiModel::DefaultControlsForLifecycle(Lifecycle::kRunning);
  model.StartScenario({std::move(second_script)});

  EXPECT_THAT(observer.removed, testing::ElementsAre(kExplicitId));

  task_environment_.FastForwardBy(base::Seconds(10));
  ASSERT_EQ(model.GetTasks().size(), 1u);
  EXPECT_EQ(model.GetTasks()[0].id, kExplicitId);
  EXPECT_EQ(model.GetTasks()[0].caller_id, "fresh");
  EXPECT_EQ(model.GetTasks()[0].lifecycle, Lifecycle::kRunning);
  EXPECT_TRUE(model.GetTasks()[0].worklog.empty());
  // Only the two added tasks were reported: no stale step or `Stop()` ran.
  EXPECT_THAT(
      observer.updated,
      testing::ElementsAre(testing::Field(&TaskView::caller_id, std::string()),
                           testing::Field(&TaskView::caller_id, "fresh")));
}

TEST_F(FakeScriptedActorTaskUiModelTest,
       DestroyModelInsideScenarioStepCallbackIsSafe) {
  TaskScript script;
  script.initial_task.lifecycle = Lifecycle::kRunning;
  script.steps = {
      Step::AppendWorklog("Triggers destroy", base::Seconds(1)),
      Step::SetLifecycle(Lifecycle::kSucceeded, base::Seconds(1)),
  };

  auto model = std::make_unique<FakeScriptedActorTaskUiModel>();
  RecordingObserver second_observer;
  DestroyOnUpdateObserver destroying_observer(&model, &second_observer);
  model->StartScenario({std::move(script)});
  // Observe after the task is added, so the first update comes from the
  // scenario.
  model->AddObserver(&destroying_observer);
  model->AddObserver(&second_observer);

  task_environment_.FastForwardBy(base::Seconds(5));
  EXPECT_EQ(destroying_observer.update_count, 1);
  EXPECT_TRUE(second_observer.updated.empty());
  EXPECT_EQ(model, nullptr);
}

TEST_F(FakeScriptedActorTaskUiModelTest,
       DestroyModelInsideResumeCallbackIsSafe) {
  TaskScript script;
  script.initial_task.lifecycle = Lifecycle::kPaused;
  script.initial_task.allowed_controls =
      FakeActorTaskUiModel::DefaultControlsForLifecycle(Lifecycle::kPaused);
  script.steps = {
      Step::AppendWorklog("Should not run after destroy", base::Seconds(1)),
  };

  auto model = std::make_unique<FakeScriptedActorTaskUiModel>();
  RecordingObserver second_observer;
  DestroyOnUpdateObserver destroying_observer(&model, &second_observer);
  model->StartScenario({std::move(script)});
  // Observe after the task is added, so the first update comes from `Resume()`.
  model->AddObserver(&destroying_observer);
  model->AddObserver(&second_observer);

  TaskUiId id = model->GetTasks()[0].id;
  model->Resume(id);
  task_environment_.FastForwardBy(base::Seconds(5));
  EXPECT_EQ(destroying_observer.update_count, 1);
  EXPECT_TRUE(second_observer.updated.empty());
  EXPECT_EQ(model, nullptr);
}

TEST_F(FakeScriptedActorTaskUiModelTest, UnknownScenarioLeavesModelUnchanged) {
  TaskScript script;
  script.initial_task.caller_id = "existing";
  FakeScriptedActorTaskUiModel model({std::move(script)});
  TaskUiId id = model.GetTasks()[0].id;

  EXPECT_FALSE(
      FakeScriptedActorTaskUiModel::GetScenario("does-not-exist").has_value());
  EXPECT_FALSE(model.StartNamedScenario("does-not-exist"));
  EXPECT_TRUE(model.GetTask(id).has_value());
}

TEST_F(FakeScriptedActorTaskUiModelTest,
       StartFailedTransitionsDirectlyToFailed) {
  FakeScriptedActorTaskUiModel model;
  RecordingObserver observer;
  base::ScopedObservation<ActorTaskUiModel, ActorTaskUiModel::Observer>
      observation(&observer);
  observation.Observe(&model);

  ASSERT_TRUE(model.StartNamedScenario("start-failed"));
  ASSERT_EQ(model.GetTasks().size(), 1u);
  EXPECT_EQ(model.GetTasks()[0].lifecycle, Lifecycle::kStarting);

  task_environment_.FastForwardBy(base::Seconds(2));
  // The first update reports the new task.
  ASSERT_EQ(observer.updated.size(), 2u);
  EXPECT_EQ(observer.updated[0].lifecycle, Lifecycle::kStarting);
  EXPECT_EQ(observer.updated[1].lifecycle, Lifecycle::kFailed);
  EXPECT_EQ(observer.updated[1].outcome_code, "start_failed");
  EXPECT_TRUE(observer.updated[1].worklog.empty());
  EXPECT_TRUE(observer.updated[1].allowed_controls.empty());
}

TEST_F(FakeScriptedActorTaskUiModelTest, AllNamedScenariosRunToTerminalStates) {
  struct ExpectedTaskOutcome {
    Lifecycle lifecycle;
    std::string_view outcome_code;
  };
  struct ExpectedScenario {
    std::string_view name;
    std::vector<ExpectedTaskOutcome> outcomes;
  };
  const std::vector<ExpectedScenario> kExpected = {
      {"success", {{Lifecycle::kSucceeded, "ok"}}},
      {"sign-in", {{Lifecycle::kSucceeded, "ok"}}},
      {"confirmation", {{Lifecycle::kSucceeded, "ok"}}},
      {"reply", {{Lifecycle::kSucceeded, "ok"}}},
      {"act-on-page", {{Lifecycle::kSucceeded, "ok"}}},
      {"failure", {{Lifecycle::kFailed, "action_failed"}}},
      {"start-failed", {{Lifecycle::kFailed, "start_failed"}}},
      {"cancelled", {{Lifecycle::kCancelled, "cancelled"}}},
      {"multi-task",
       {
           {Lifecycle::kSucceeded, "ok"},
           {Lifecycle::kFailed, "action_failed"},
           {Lifecycle::kSucceeded, "ok"},
           {Lifecycle::kSucceeded, "ok"},
           {Lifecycle::kSucceeded, "ok"},
       }},
  };

  std::vector<std::string_view> names =
      FakeScriptedActorTaskUiModel::GetScenarioNames();
  ASSERT_EQ(names.size(), kExpected.size());

  for (const ExpectedScenario& expected : kExpected) {
    SCOPED_TRACE(expected.name);
    FakeScriptedActorTaskUiModel model;
    ASSERT_TRUE(model.StartNamedScenario(expected.name));
    ASSERT_FALSE(model.GetTasks().empty());

    // Advance time and resume any task that pauses or waits for user input.
    for (int round = 0; round < 5; ++round) {
      task_environment_.FastForwardBy(base::Seconds(10));
      for (const TaskView& task : model.GetTasks()) {
        if (task.allowed_controls.Has(Control::kResume)) {
          EXPECT_TRUE(ActorTaskClientUiConfig::ForClient(task.caller_id)
                          .allowed_controls.Has(Control::kResume));
          model.Resume(task.id);
        }
      }
      task_environment_.FastForwardBy(base::TimeDelta());
    }

    std::vector<TaskView> tasks = model.GetTasks();
    ASSERT_EQ(tasks.size(), expected.outcomes.size());
    std::vector<std::pair<Lifecycle, std::optional<std::string>>> actual;
    std::vector<std::pair<Lifecycle, std::optional<std::string>>> want;
    for (const TaskView& task : tasks) {
      EXPECT_TRUE(task.allowed_controls.empty());
      EXPECT_FALSE(task.user_request.has_value());
      actual.emplace_back(task.lifecycle, task.outcome_code);
    }
    for (const ExpectedTaskOutcome& outcome : expected.outcomes) {
      want.emplace_back(outcome.lifecycle, std::string(outcome.outcome_code));
    }
    EXPECT_THAT(actual, testing::UnorderedElementsAreArray(want));
  }
}

TEST_F(FakeScriptedActorTaskUiModelTest, FocusTabDoesNotSuspendScriptPlayback) {
  FakeScriptedActorTaskUiModel model;
  ASSERT_TRUE(model.StartNamedScenario("success"));
  ASSERT_EQ(model.GetTasks().size(), 1u);
  const TaskUiId id = model.GetTasks()[0].id;

  model.FocusTab(id);
  task_environment_.FastForwardBy(base::Seconds(10));

  ASSERT_TRUE(model.GetTask(id).has_value());
  EXPECT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kSucceeded);
}

TEST_F(FakeScriptedActorTaskUiModelTest,
       AnswerUserRequestResumesScriptPlayback) {
  TaskScript script;
  script.initial_task.caller_id = "gemini";
  script.initial_task.lifecycle = Lifecycle::kNeedsUser;
  ActorTaskUiModel::UserRequest request;
  request.kind = ActorTaskUiModel::UserRequest::Kind::kConfirmation;
  request.message = "Confirm action?";
  script.initial_task.user_request = std::move(request);
  script.steps = {
      Step::AppendWorklog("Confirmed and finished", base::Seconds(1)),
      Step::Finish(Lifecycle::kSucceeded, "ok", base::Seconds(1)),
  };

  FakeScriptedActorTaskUiModel model;
  model.StartScenario({std::move(script)});
  ASSERT_EQ(model.GetTasks().size(), 1u);
  const TaskUiId id = model.GetTasks()[0].id;
  ASSERT_TRUE(model.GetTask(id)->user_request.has_value());
  const ActorTaskUiModel::UserRequestId request_id =
      model.GetTask(id)->user_request->id;
  ASSERT_FALSE(request_id.is_null());

  model.AnswerUserRequest(
      id, ActorTaskUiModel::UserResponse{
              .request_id = request_id,
              .action = ActorTaskUiModel::UserResponse::Action::kConfirm});

  task_environment_.FastForwardBy(base::Seconds(5));
  ASSERT_TRUE(model.GetTask(id).has_value());
  EXPECT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kSucceeded);
  ASSERT_EQ(model.GetTask(id)->worklog.size(), 1u);
  EXPECT_EQ(model.GetTask(id)->worklog[0].text, "Confirmed and finished");
}

TEST_F(FakeScriptedActorTaskUiModelTest,
       StartScenarioCancelsQueuedAnswerUserRequest) {
  constexpr TaskUiId kExplicitId(77);
  const ActorTaskUiModel::UserRequestId kRequestId =
      ActorTaskUiModel::UserRequestId::FromUnsafeValue(9);
  TaskScript first_script;
  first_script.initial_task.id = kExplicitId;
  first_script.initial_task.lifecycle = Lifecycle::kNeedsUser;
  first_script.initial_task.user_request = ActorTaskUiModel::UserRequest{
      .id = kRequestId,
      .kind = ActorTaskUiModel::UserRequest::Kind::kConfirmation};

  FakeScriptedActorTaskUiModel model;
  model.StartScenario({std::move(first_script)});

  model.AnswerUserRequest(
      kExplicitId,
      ActorTaskUiModel::UserResponse{
          .request_id = kRequestId,
          .action = ActorTaskUiModel::UserResponse::Action::kConfirm});

  TaskScript second_script;
  second_script.initial_task.id = kExplicitId;
  second_script.initial_task.lifecycle = Lifecycle::kNeedsUser;
  second_script.initial_task.user_request = ActorTaskUiModel::UserRequest{
      .id = kRequestId,
      .kind = ActorTaskUiModel::UserRequest::Kind::kConfirmation};
  model.StartScenario({std::move(second_script)});

  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_TRUE(model.GetTask(kExplicitId).has_value());
  EXPECT_EQ(model.GetTask(kExplicitId)->lifecycle, Lifecycle::kNeedsUser);
}

TEST_F(FakeScriptedActorTaskUiModelTest,
       AnswerUserRequestIgnoresStaleOrInvalidResponse) {
  TaskScript script;
  script.initial_task.lifecycle = Lifecycle::kNeedsUser;
  script.initial_task.user_request = ActorTaskUiModel::UserRequest{
      .kind = ActorTaskUiModel::UserRequest::Kind::kConfirmation};
  script.steps = {
      Step::Finish(Lifecycle::kSucceeded, "ok", base::Seconds(1)),
  };

  FakeScriptedActorTaskUiModel model;
  model.StartScenario({std::move(script)});
  const TaskUiId id = model.GetTasks()[0].id;
  const ActorTaskUiModel::UserRequestId request_id =
      model.GetTask(id)->user_request->id;
  ASSERT_FALSE(request_id.is_null());

  // Stale ID and mismatched action both leave the script paused in kNeedsUser.
  model.AnswerUserRequest(
      id, ActorTaskUiModel::UserResponse{
              .request_id = ActorTaskUiModel::UserRequestId::FromUnsafeValue(
                  request_id.value() + 1),
              .action = ActorTaskUiModel::UserResponse::Action::kConfirm});
  model.AnswerUserRequest(
      id, ActorTaskUiModel::UserResponse{
              .request_id = request_id,
              .action = ActorTaskUiModel::UserResponse::Action::kReply,
              .reply_text = "invalid"});
  task_environment_.FastForwardBy(base::Seconds(5));
  ASSERT_TRUE(model.GetTask(id).has_value());
  EXPECT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kNeedsUser);
}

}  // namespace
}  // namespace actor
