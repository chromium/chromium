// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/task_ui/scripted_actor_task_ui_model.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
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
using StartMode = ScriptedActorTaskUiModel::StartMode;
using Step = ScriptedActorTaskUiModel::Step;
using TaskScript = ScriptedActorTaskUiModel::TaskScript;

class RecordingObserver : public ActorTaskUiModel::Observer {
 public:
  void OnTaskUpdated(const TaskView& task) override { updated.push_back(task); }
  void OnTaskRemoved(TaskUiId id) override { removed.push_back(id); }

  std::vector<TaskView> updated;
  std::vector<TaskUiId> removed;
};

class DestroyOnUpdateObserver : public ActorTaskUiModel::Observer {
 public:
  explicit DestroyOnUpdateObserver(
      std::unique_ptr<ScriptedActorTaskUiModel>& model)
      : model_(model) {}

  void OnTaskUpdated(const TaskView& task) override {
    ++update_count;
    (*model_)->RemoveObserver(this);
    model_->reset();
  }

  int update_count = 0;

 private:
  raw_ref<std::unique_ptr<ScriptedActorTaskUiModel>> model_;
};

class ScriptedActorTaskUiModelTest : public testing::Test {
 protected:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
};

TEST_F(ScriptedActorTaskUiModelTest, StopCancelsTaskAndStopsScript) {
  TaskScript script;
  script.initial_task.lifecycle = Lifecycle::kRunning;
  script.initial_task.allowed_controls =
      FakeActorTaskUiModel::DefaultControlsForLifecycle(Lifecycle::kRunning);
  script.steps = {
      Step::AppendWorklog("Should not run", base::Seconds(2)),
      Step::SetLifecycle(Lifecycle::kSucceeded, base::Seconds(2)),
  };

  ScriptedActorTaskUiModel model({std::move(script)});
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
  EXPECT_EQ(model.stop_call_count(id), 1);
}

TEST_F(ScriptedActorTaskUiModelTest, PauseAndResumeSuspendAndContinueScript) {
  TaskScript script;
  script.initial_task.lifecycle = Lifecycle::kRunning;
  script.initial_task.allowed_controls =
      FakeActorTaskUiModel::DefaultControlsForLifecycle(Lifecycle::kRunning);
  script.steps = {
      Step::AppendWorklog("Step 1", base::Seconds(2)),
      Step::SetLifecycle(Lifecycle::kSucceeded, base::Seconds(2), std::nullopt,
                         "ok"),
  };

  ScriptedActorTaskUiModel model({std::move(script)});
  TaskUiId id = model.GetTasks()[0].id;

  // Pause before Step 1 fires.
  task_environment_.FastForwardBy(base::Seconds(1));
  model.Pause(id);
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kPaused);
  EXPECT_EQ(model.pause_call_count(id), 1);

  // Script stays suspended while paused.
  task_environment_.FastForwardBy(base::Seconds(10));
  EXPECT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kPaused);
  EXPECT_TRUE(model.GetTask(id)->worklog.empty());

  // Resume continues remaining steps.
  model.Resume(id);
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kRunning);
  EXPECT_EQ(model.resume_call_count(id), 1);

  task_environment_.FastForwardBy(base::Seconds(5));
  EXPECT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kSucceeded);
  ASSERT_EQ(model.GetTask(id)->worklog.size(), 1u);
  EXPECT_EQ(model.GetTask(id)->worklog[0].text, "Step 1");
}

TEST_F(ScriptedActorTaskUiModelTest,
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

  ScriptedActorTaskUiModel model({std::move(script)});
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
  EXPECT_EQ(model.take_over_call_count(id), 1);
  EXPECT_FALSE(model.GetTask(id)->user_request.has_value());

  model.Resume(id);
  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kSucceeded);
}

TEST_F(ScriptedActorTaskUiModelTest, ScriptedPauseStepWaitsForResume) {
  TaskScript script;
  script.initial_task.lifecycle = Lifecycle::kRunning;
  script.initial_task.allowed_controls =
      FakeActorTaskUiModel::DefaultControlsForLifecycle(Lifecycle::kRunning);
  script.steps = {
      Step::SetLifecycle(Lifecycle::kPaused, base::Seconds(1)),
      Step::SetLifecycle(Lifecycle::kSucceeded, base::Seconds(1), std::nullopt,
                         "ok"),
  };

  ScriptedActorTaskUiModel model({std::move(script)});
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

TEST_F(ScriptedActorTaskUiModelTest, ScriptTimingAndDelayedTaskStart) {
  TaskScript script;
  script.start_delay = base::Seconds(2);
  script.initial_task.caller_id = "delayed";
  script.initial_task.lifecycle = Lifecycle::kStarting;
  script.steps = {
      Step::SetLifecycle(Lifecycle::kRunning, base::Seconds(1), "phase_1"),
      Step::RemoveTask(base::Seconds(1)),
  };

  ScriptedActorTaskUiModel model;
  RecordingObserver observer;
  base::ScopedObservation<ActorTaskUiModel, ActorTaskUiModel::Observer>
      observation(&observer);
  observation.Observe(&model);

  model.StartScenario({std::move(script)});
  EXPECT_TRUE(model.GetTasks().empty());

  task_environment_.FastForwardBy(base::Seconds(2));
  ASSERT_EQ(observer.updated.size(), 1u);
  TaskUiId id = observer.updated[0].id;
  EXPECT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kStarting);

  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_EQ(model.GetTask(id)->lifecycle, Lifecycle::kRunning);
  EXPECT_EQ(model.GetTask(id)->phase, "phase_1");

  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_FALSE(model.GetTask(id).has_value());
  EXPECT_THAT(observer.removed, testing::ElementsAre(id));
}

TEST_F(ScriptedActorTaskUiModelTest, StartModeOnFirstObserverDefersPlayback) {
  ScriptedActorTaskUiModel model(
      *ScriptedActorTaskUiModel::GetScenario("success"),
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

TEST_F(ScriptedActorTaskUiModelTest,
       StartModeOnFirstObserverStartsImmediatelyWhenObserverAlreadyAttached) {
  ScriptedActorTaskUiModel model;
  RecordingObserver observer;
  base::ScopedObservation<ActorTaskUiModel, ActorTaskUiModel::Observer>
      observation(&observer);
  observation.Observe(&model);

  model.StartScenario(*ScriptedActorTaskUiModel::GetScenario("success"),
                      StartMode::kOnFirstObserver);

  ASSERT_EQ(observer.updated.size(), 1u);
  EXPECT_EQ(observer.updated[0].lifecycle, Lifecycle::kStarting);

  task_environment_.FastForwardBy(base::Seconds(10));
  ASSERT_EQ(model.GetTasks().size(), 1u);
  EXPECT_EQ(model.GetTasks()[0].lifecycle, Lifecycle::kSucceeded);
}

TEST_F(ScriptedActorTaskUiModelTest,
       StartScenarioCancelsPendingStartsStepsAndQueuedControls) {
  constexpr TaskUiId kExplicitId(42);

  TaskScript first_immediate;
  first_immediate.initial_task.id = kExplicitId;
  first_immediate.initial_task.lifecycle = Lifecycle::kRunning;
  first_immediate.initial_task.allowed_controls =
      FakeActorTaskUiModel::DefaultControlsForLifecycle(Lifecycle::kRunning);
  first_immediate.steps = {
      Step::AppendWorklog("Stale step", base::Seconds(2)),
  };

  TaskScript first_delayed;
  first_delayed.start_delay = base::Seconds(2);
  first_delayed.initial_task.caller_id = "stale_delayed";

  ScriptedActorTaskUiModel model;
  RecordingObserver observer;
  base::ScopedObservation<ActorTaskUiModel, ActorTaskUiModel::Observer>
      observation(&observer);
  observation.Observe(&model);

  ScriptedActorTaskUiModel::Scenario first_scenario;
  first_scenario.push_back(std::move(first_immediate));
  first_scenario.push_back(std::move(first_delayed));
  model.StartScenario(std::move(first_scenario));

  // Queue a Stop() on kExplicitId, then replace the scenario with a new task
  // reusing kExplicitId before the queued Stop(), delayed task, or step runs.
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
  // Only the two added tasks were reported: no stale step, Stop(), or delayed
  // task ran.
  EXPECT_THAT(
      observer.updated,
      testing::ElementsAre(testing::Field(&TaskView::caller_id, std::string()),
                           testing::Field(&TaskView::caller_id, "fresh")));
}

TEST_F(ScriptedActorTaskUiModelTest,
       DestroyModelInsideScenarioStepCallbackIsSafe) {
  TaskScript script;
  script.initial_task.lifecycle = Lifecycle::kRunning;
  script.steps = {
      Step::AppendWorklog("Triggers destroy", base::Seconds(1)),
      Step::SetLifecycle(Lifecycle::kSucceeded, base::Seconds(1)),
  };

  auto model = std::make_unique<ScriptedActorTaskUiModel>();
  DestroyOnUpdateObserver destroying_observer(model);
  RecordingObserver second_observer;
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

TEST_F(ScriptedActorTaskUiModelTest, DestroyModelInsideResumeCallbackIsSafe) {
  TaskScript script;
  script.initial_task.lifecycle = Lifecycle::kPaused;
  script.initial_task.allowed_controls =
      FakeActorTaskUiModel::DefaultControlsForLifecycle(Lifecycle::kPaused);
  script.steps = {
      Step::AppendWorklog("Should not run after destroy", base::Seconds(1)),
  };

  auto model = std::make_unique<ScriptedActorTaskUiModel>();
  DestroyOnUpdateObserver destroying_observer(model);
  RecordingObserver second_observer;
  model->StartScenario({std::move(script)});
  // Observe after the task is added, so the first update comes from the
  // scenario.
  model->AddObserver(&destroying_observer);
  model->AddObserver(&second_observer);

  TaskUiId id = model->GetTasks()[0].id;
  model->Resume(id);
  task_environment_.FastForwardBy(base::Seconds(5));
  EXPECT_EQ(destroying_observer.update_count, 1);
  EXPECT_TRUE(second_observer.updated.empty());
  EXPECT_EQ(model, nullptr);
}

TEST_F(ScriptedActorTaskUiModelTest, UnknownScenarioLeavesModelUnchanged) {
  TaskScript script;
  script.initial_task.caller_id = "existing";
  ScriptedActorTaskUiModel model({std::move(script)});
  TaskUiId id = model.GetTasks()[0].id;

  EXPECT_FALSE(
      ScriptedActorTaskUiModel::GetScenario("does-not-exist").has_value());
  EXPECT_FALSE(model.StartNamedScenario("does-not-exist"));
  EXPECT_TRUE(model.GetTask(id).has_value());
}

TEST_F(ScriptedActorTaskUiModelTest, StartFailedTransitionsDirectlyToFailed) {
  ScriptedActorTaskUiModel model;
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

TEST_F(ScriptedActorTaskUiModelTest, AllNamedScenariosRunToTerminalStates) {
  std::vector<std::string_view> names =
      ScriptedActorTaskUiModel::GetScenarioNames();
  ASSERT_FALSE(names.empty());

  for (std::string_view name : names) {
    SCOPED_TRACE(name);
    ScriptedActorTaskUiModel model;
    ASSERT_TRUE(model.StartNamedScenario(name));
    ASSERT_FALSE(model.GetTasks().empty());

    // Advance time and resume any task that pauses or waits for user input.
    for (int round = 0; round < 5; ++round) {
      task_environment_.FastForwardBy(base::Seconds(10));
      for (const TaskView& task : model.GetTasks()) {
        if (task.allowed_controls.Has(Control::kResume)) {
          model.Resume(task.id);
        }
      }
      task_environment_.FastForwardBy(base::TimeDelta());
    }

    for (const TaskView& task : model.GetTasks()) {
      EXPECT_TRUE(task.lifecycle == Lifecycle::kSucceeded ||
                  task.lifecycle == Lifecycle::kFailed ||
                  task.lifecycle == Lifecycle::kCancelled)
          << "Scenario " << name << " did not reach a terminal state";
      EXPECT_TRUE(task.allowed_controls.empty());
      EXPECT_FALSE(task.user_request.has_value());
    }
  }
}

}  // namespace
}  // namespace actor
