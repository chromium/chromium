// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/task_ui/scripted_actor_task_ui_model.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"

namespace actor {

namespace {

using Control = ActorTaskUiModel::Control;
using Controls = ActorTaskUiModel::Controls;
using Lifecycle = ActorTaskUiModel::Lifecycle;
using TaskView = ActorTaskUiModel::TaskView;
using UserRequest = ActorTaskUiModel::UserRequest;
using Step = ScriptedActorTaskUiModel::Step;
using TaskScript = ScriptedActorTaskUiModel::TaskScript;
using Scenario = ScriptedActorTaskUiModel::Scenario;

constexpr std::string_view kCallerDefault = "fake_caller";
constexpr std::string_view kCallerPasswordChange = "password_change";
constexpr std::string_view kCallerRemoteAssistant = "remote_assistant";

bool DefaultWaitForResume(Lifecycle lifecycle) {
  return lifecycle == Lifecycle::kPaused ||
         lifecycle == Lifecycle::kNeedsUser ||
         lifecycle == Lifecycle::kUserInControl;
}

TaskView MakeInitialTask(std::string_view caller_id,
                         Lifecycle lifecycle = Lifecycle::kStarting) {
  TaskView view;
  view.caller_id = std::string(caller_id);
  view.lifecycle = lifecycle;
  view.allowed_controls =
      FakeActorTaskUiModel::DefaultControlsForLifecycle(lifecycle);
  return view;
}

struct NamedScenario {
  std::string_view name;
  Scenario (*build)();
};

// The single list of named scenarios. Both `GetScenario()` and
// `GetScenarioNames()` read it so no scenario exists without a name.
constexpr NamedScenario kNamedScenarios[] = {
    {"success",
     [] {
       TaskScript script;
       script.initial_task = MakeInitialTask(kCallerDefault);
       script.steps = {
           Step::SetLifecycle(Lifecycle::kRunning, base::Milliseconds(500),
                              "navigating"),
           Step::AppendWorklog("Opening the website", base::Seconds(1)),
           Step::SetLifecycle(Lifecycle::kRunning, base::Milliseconds(500),
                              "filling_form"),
           Step::AppendWorklog("Filling in the requested details",
                               base::Seconds(1)),
           Step::AppendWorklog("Submitting the form", base::Milliseconds(1500)),
           Step::SetLifecycle(Lifecycle::kSucceeded, base::Seconds(1),
                              std::nullopt, "ok"),
       };
       Scenario scenario;
       scenario.push_back(std::move(script));
       return scenario;
     }},
    {"sign-in",
     [] {
       TaskScript script;
       script.initial_task = MakeInitialTask(kCallerDefault);
       script.steps = {
           Step::SetLifecycle(Lifecycle::kRunning, base::Milliseconds(500),
                              "navigating"),
           Step::AppendWorklog("Opening the account page", base::Seconds(1)),
           Step::RequestUser(
               UserRequest::Kind::kSignIn,
               "Sign in to your account to continue.",
               {Control::kStop, Control::kTakeOver, Control::kResume},
               base::Seconds(1)),
           Step::AppendWorklog("Continuing after sign-in", base::Seconds(1)),
           Step::SetLifecycle(Lifecycle::kSucceeded, base::Seconds(1),
                              std::nullopt, "ok"),
       };
       Scenario scenario;
       scenario.push_back(std::move(script));
       return scenario;
     }},
    {"confirmation",
     [] {
       TaskScript script;
       script.initial_task = MakeInitialTask(kCallerDefault);
       script.steps = {
           Step::SetLifecycle(Lifecycle::kRunning, base::Milliseconds(500),
                              "preparing"),
           Step::AppendWorklog("Preparing the action", base::Seconds(1)),
           Step::RequestUser(UserRequest::Kind::kConfirmation,
                             "Confirm that you want to submit this request.",
                             {Control::kStop, Control::kResume},
                             base::Seconds(1)),
           Step::AppendWorklog("Completing the confirmed action",
                               base::Seconds(1)),
           Step::SetLifecycle(Lifecycle::kSucceeded, base::Seconds(1),
                              std::nullopt, "ok"),
       };
       Scenario scenario;
       scenario.push_back(std::move(script));
       return scenario;
     }},
    {"reply",
     [] {
       TaskScript script;
       script.initial_task = MakeInitialTask(kCallerRemoteAssistant);
       script.steps.push_back(Step::SetLifecycle(
           Lifecycle::kRunning, base::Milliseconds(500), "working"));
       for (int i = 1; i <= 5; ++i) {
         script.steps.push_back(Step::AppendWorklog(
             base::StrCat({"Working on step ", base::NumberToString(i)}),
             base::Milliseconds(800)));
       }
       script.steps.push_back(Step::RequestUser(
           UserRequest::Kind::kReply, "Which option would you like to choose?",
           {Control::kStop, Control::kResume}, base::Seconds(1)));
       script.steps.push_back(
           Step::AppendWorklog("Applying your choice", base::Seconds(1)));
       script.steps.push_back(Step::SetLifecycle(
           Lifecycle::kSucceeded, base::Seconds(1), std::nullopt, "ok"));
       Scenario scenario;
       scenario.push_back(std::move(script));
       return scenario;
     }},
    {"act-on-page",
     [] {
       TaskScript script;
       script.initial_task = MakeInitialTask(kCallerPasswordChange);
       script.steps = {
           Step::SetLifecycle(Lifecycle::kRunning, base::Milliseconds(500),
                              "navigating"),
           Step::AppendWorklog("Opening password settings", base::Seconds(1)),
           Step::RequestUser(
               UserRequest::Kind::kActOnPage,
               "Complete the verification check on the page.",
               {Control::kStop, Control::kTakeOver, Control::kResume},
               base::Seconds(1)),
           Step::AppendWorklog("Saving the updated password", base::Seconds(1)),
           Step::SetLifecycle(Lifecycle::kSucceeded, base::Seconds(1),
                              std::nullopt, "ok"),
       };
       Scenario scenario;
       scenario.push_back(std::move(script));
       return scenario;
     }},
    {"failure",
     [] {
       TaskScript script;
       script.initial_task = MakeInitialTask(kCallerDefault);
       script.steps = {
           Step::SetLifecycle(Lifecycle::kRunning, base::Milliseconds(500),
                              "navigating"),
           Step::AppendWorklog("Opening the website", base::Seconds(1)),
           Step::SetLifecycle(Lifecycle::kFailed, base::Milliseconds(1500),
                              std::nullopt, "action_failed"),
       };
       Scenario scenario;
       scenario.push_back(std::move(script));
       return scenario;
     }},
    // Fails during startup before entering `kRunning`, matching fast start
    // failure or retry exhaustion on the task client.
    {"start-failed",
     [] {
       TaskScript script;
       script.initial_task = MakeInitialTask(kCallerDefault);
       script.steps = {
           Step::SetLifecycle(Lifecycle::kFailed, base::Seconds(1),
                              std::nullopt, "start_failed"),
       };
       Scenario scenario;
       scenario.push_back(std::move(script));
       return scenario;
     }},
    {"cancelled",
     [] {
       TaskScript script;
       script.initial_task = MakeInitialTask(kCallerDefault);
       script.steps = {
           Step::SetLifecycle(Lifecycle::kRunning, base::Milliseconds(500),
                              "navigating"),
           Step::AppendWorklog("Opening the website", base::Seconds(1)),
           Step::SetLifecycle(Lifecycle::kCancelled, base::Milliseconds(1500),
                              std::nullopt, "cancelled"),
       };
       Scenario scenario;
       scenario.push_back(std::move(script));
       return scenario;
     }},
    {"multi-task",
     [] {
       Scenario scenario;

       // 1. Finished (succeeded) task.
       {
         TaskScript script;
         script.initial_task =
             MakeInitialTask(kCallerDefault, Lifecycle::kSucceeded);
         script.initial_task.outcome_code = "ok";
         script.initial_task.worklog.push_back(
             {base::Time(), "Completed the requested task"});
         scenario.push_back(std::move(script));
       }
       // 2. Finished (failed) task.
       {
         TaskScript script;
         script.initial_task =
             MakeInitialTask(kCallerPasswordChange, Lifecycle::kFailed);
         script.initial_task.outcome_code = "action_failed";
         script.initial_task.worklog.push_back(
             {base::Time(), "Could not find the form"});
         scenario.push_back(std::move(script));
       }
       // 3. Paused task.
       {
         TaskScript script;
         script.initial_task =
             MakeInitialTask(kCallerRemoteAssistant, Lifecycle::kPaused);
         script.initial_task.worklog.push_back(
             {base::Time(), "Paused by the user"});
         script.steps = {
             Step::AppendWorklog("Resumed task work", base::Seconds(1)),
             Step::SetLifecycle(Lifecycle::kSucceeded, base::Seconds(1),
                                std::nullopt, "ok"),
         };
         scenario.push_back(std::move(script));
       }
       // 4. Task waiting on the user.
       {
         TaskScript script;
         script.initial_task =
             MakeInitialTask(kCallerDefault, Lifecycle::kNeedsUser);
         script.initial_task.user_request = UserRequest{
             .kind = UserRequest::Kind::kSignIn,
             .message = "Sign in to continue.",
         };
         script.steps = {
             Step::AppendWorklog("Finished after sign-in", base::Seconds(1)),
             Step::SetLifecycle(Lifecycle::kSucceeded, base::Seconds(1),
                                std::nullopt, "ok"),
         };
         scenario.push_back(std::move(script));
       }
       // 5. Actively running task.
       {
         TaskScript script;
         script.initial_task =
             MakeInitialTask(kCallerRemoteAssistant, Lifecycle::kRunning);
         script.initial_task.phase = "working";
         script.steps = {
             Step::AppendWorklog("Scanning the page", base::Seconds(1)),
             Step::AppendWorklog("Comparing results", base::Seconds(2)),
             Step::SetLifecycle(Lifecycle::kSucceeded, base::Seconds(2),
                                std::nullopt, "ok"),
         };
         scenario.push_back(std::move(script));
       }

       return scenario;
     }},
};

}  // namespace

// static
Step Step::SetLifecycle(Lifecycle lifecycle,
                        base::TimeDelta delay,
                        std::optional<std::string> phase,
                        std::optional<std::string> outcome_code,
                        std::optional<Controls> allowed_controls,
                        std::optional<bool> wait_for_resume) {
  Step step;
  step.type = Type::kSetLifecycle;
  step.delay = delay;
  step.lifecycle = lifecycle;
  step.phase = std::move(phase);
  step.outcome_code = std::move(outcome_code);
  step.allowed_controls = allowed_controls;
  step.wait_for_resume =
      wait_for_resume.value_or(DefaultWaitForResume(lifecycle));
  return step;
}

// static
Step Step::AppendWorklog(std::string text,
                         base::TimeDelta delay,
                         bool wait_for_resume) {
  Step step;
  step.type = Type::kAppendWorklog;
  step.delay = delay;
  step.worklog_text = std::move(text);
  step.wait_for_resume = wait_for_resume;
  return step;
}

// static
Step Step::RequestUser(UserRequest::Kind kind,
                       std::string message,
                       Controls allowed_controls,
                       base::TimeDelta delay,
                       bool wait_for_resume) {
  Step step;
  step.type = Type::kSetUserRequest;
  step.delay = delay;
  step.lifecycle = Lifecycle::kNeedsUser;
  step.user_request = UserRequest{kind, std::move(message)};
  step.allowed_controls = allowed_controls;
  step.wait_for_resume = wait_for_resume;
  return step;
}

// static
Step Step::RemoveTask(base::TimeDelta delay) {
  Step step;
  step.type = Type::kRemoveTask;
  step.delay = delay;
  return step;
}

Step::Step() = default;
Step::Step(const Step&) = default;
Step& Step::operator=(const Step&) = default;
Step::Step(Step&&) noexcept = default;
Step& Step::operator=(Step&&) noexcept = default;
Step::~Step() = default;

TaskScript::TaskScript() = default;
TaskScript::TaskScript(const TaskScript&) = default;
TaskScript& TaskScript::operator=(const TaskScript&) = default;
TaskScript::TaskScript(TaskScript&&) noexcept = default;
TaskScript& TaskScript::operator=(TaskScript&&) noexcept = default;
TaskScript::~TaskScript() = default;

ScriptedActorTaskUiModel::ScriptState::ScriptState() = default;
ScriptedActorTaskUiModel::ScriptState::ScriptState(ScriptState&&) noexcept =
    default;
ScriptedActorTaskUiModel::ScriptState&
ScriptedActorTaskUiModel::ScriptState::operator=(ScriptState&&) noexcept =
    default;
ScriptedActorTaskUiModel::ScriptState::~ScriptState() = default;

// static
std::optional<Scenario> ScriptedActorTaskUiModel::GetScenario(
    std::string_view name) {
  for (const auto& entry : kNamedScenarios) {
    if (entry.name == name) {
      return entry.build();
    }
  }
  return std::nullopt;
}

// static
std::vector<std::string_view> ScriptedActorTaskUiModel::GetScenarioNames() {
  std::vector<std::string_view> names;
  names.reserve(std::size(kNamedScenarios));
  for (const auto& entry : kNamedScenarios) {
    names.push_back(entry.name);
  }
  return names;
}

ScriptedActorTaskUiModel::ScriptedActorTaskUiModel() = default;

ScriptedActorTaskUiModel::ScriptedActorTaskUiModel(Scenario scenario,
                                                   StartMode start_mode) {
  StartScenario(std::move(scenario), start_mode);
}

ScriptedActorTaskUiModel::~ScriptedActorTaskUiModel() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void ScriptedActorTaskUiModel::StartScenario(Scenario scenario,
                                             StartMode start_mode) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  scenario_weak_factory_.InvalidateWeakPtrs();
  pending_scenario_.reset();
  scripts_.clear();

  base::WeakPtr<ScriptedActorTaskUiModel> weak_self =
      scenario_weak_factory_.GetWeakPtr();
  for (const TaskView& task : fake_.GetTasks()) {
    fake_.RemoveTask(task.id);
    if (!weak_self) {
      return;
    }
  }

  if (start_mode == StartMode::kOnFirstObserver && active_observers_.empty()) {
    pending_scenario_ = std::move(scenario);
    return;
  }
  BeginScenario(std::move(scenario));
}

bool ScriptedActorTaskUiModel::StartNamedScenario(std::string_view name,
                                                  StartMode start_mode) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::optional<Scenario> scenario = GetScenario(name);
  if (!scenario.has_value()) {
    return false;
  }
  StartScenario(std::move(*scenario), start_mode);
  return true;
}

std::vector<TaskView> ScriptedActorTaskUiModel::GetTasks() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return fake_.GetTasks();
}

std::optional<TaskView> ScriptedActorTaskUiModel::GetTask(TaskUiId id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return fake_.GetTask(id);
}

void ScriptedActorTaskUiModel::AddObserver(Observer* observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  active_observers_.insert(observer);
  fake_.AddObserver(observer);
  if (pending_scenario_.has_value()) {
    Scenario scenario = std::move(*pending_scenario_);
    pending_scenario_.reset();
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&ScriptedActorTaskUiModel::BeginScenario,
                                  scenario_weak_factory_.GetWeakPtr(),
                                  std::move(scenario)));
  }
}

void ScriptedActorTaskUiModel::RemoveObserver(Observer* observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  active_observers_.erase(observer);
  fake_.RemoveObserver(observer);
}

void ScriptedActorTaskUiModel::Stop(TaskUiId id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ++control_counts_[id].stop;
  ScheduleControl(id, Control::kStop);
}

void ScriptedActorTaskUiModel::Pause(TaskUiId id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ++control_counts_[id].pause;
  ScheduleControl(id, Control::kPause);
}

void ScriptedActorTaskUiModel::TakeOver(TaskUiId id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ++control_counts_[id].take_over;
  ScheduleControl(id, Control::kTakeOver);
}

void ScriptedActorTaskUiModel::Resume(TaskUiId id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ++control_counts_[id].resume;
  ScheduleControl(id, Control::kResume);
}

int ScriptedActorTaskUiModel::stop_call_count(TaskUiId id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = control_counts_.find(id);
  return it == control_counts_.end() ? 0 : it->second.stop;
}

int ScriptedActorTaskUiModel::pause_call_count(TaskUiId id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = control_counts_.find(id);
  return it == control_counts_.end() ? 0 : it->second.pause;
}

int ScriptedActorTaskUiModel::take_over_call_count(TaskUiId id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = control_counts_.find(id);
  return it == control_counts_.end() ? 0 : it->second.take_over;
}

int ScriptedActorTaskUiModel::resume_call_count(TaskUiId id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = control_counts_.find(id);
  return it == control_counts_.end() ? 0 : it->second.resume;
}

void ScriptedActorTaskUiModel::BeginScenario(Scenario scenario) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  base::WeakPtr<ScriptedActorTaskUiModel> weak_self =
      scenario_weak_factory_.GetWeakPtr();
  for (auto& script : scenario) {
    if (script.start_delay.is_positive()) {
      base::TimeDelta delay = script.start_delay;
      base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
          FROM_HERE,
          base::BindOnce(&ScriptedActorTaskUiModel::StartDelayedTask,
                         scenario_weak_factory_.GetWeakPtr(),
                         std::move(script)),
          delay);
    } else {
      AddScriptedTask(std::move(script.initial_task), std::move(script.steps));
      if (!weak_self) {
        return;
      }
    }
  }
}

void ScriptedActorTaskUiModel::AddScriptedTask(TaskView initial_task,
                                               std::vector<Step> steps) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const bool waiting_for_resume = DefaultWaitForResume(initial_task.lifecycle);
  base::WeakPtr<ScriptedActorTaskUiModel> weak_self =
      scenario_weak_factory_.GetWeakPtr();
  TaskUiId id = fake_.AddTask(std::move(initial_task));
  if (!weak_self) {
    return;
  }

  ScriptState state;
  state.steps = std::move(steps);
  state.waiting_for_resume = waiting_for_resume;
  scripts_.insert_or_assign(id, std::move(state));

  if (!waiting_for_resume) {
    ScheduleNextStep(id);
  }
}

void ScriptedActorTaskUiModel::StartDelayedTask(TaskScript script) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  AddScriptedTask(std::move(script.initial_task), std::move(script.steps));
}

void ScriptedActorTaskUiModel::ScheduleNextStep(TaskUiId id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = scripts_.find(id);
  if (it == scripts_.end()) {
    return;
  }
  ScriptState& state = it->second;
  if (state.waiting_for_resume || state.next_step_index >= state.steps.size()) {
    return;
  }
  const base::TimeDelta delay = state.steps[state.next_step_index].delay;
  const uint64_t generation = state.generation;
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&ScriptedActorTaskUiModel::RunNextStep,
                     scenario_weak_factory_.GetWeakPtr(), id, generation),
      delay);
}

void ScriptedActorTaskUiModel::RunNextStep(TaskUiId id, uint64_t generation) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = scripts_.find(id);
  if (it == scripts_.end()) {
    return;
  }
  ScriptState& state = it->second;
  if (state.generation != generation || state.waiting_for_resume ||
      state.next_step_index >= state.steps.size()) {
    return;
  }

  Step step = std::move(state.steps[state.next_step_index++]);
  const bool wait_for_resume = step.wait_for_resume;
  base::WeakPtr<ScriptedActorTaskUiModel> weak_self =
      scenario_weak_factory_.GetWeakPtr();

  switch (step.type) {
    case Step::Type::kSetLifecycle: {
      std::optional<TaskView> current = fake_.GetTask(id);
      if (!current.has_value()) {
        return;
      }
      current->lifecycle = step.lifecycle;
      if (step.phase.has_value()) {
        current->phase = std::move(step.phase);
      }
      if (step.outcome_code.has_value()) {
        current->outcome_code = std::move(step.outcome_code);
      }
      current->allowed_controls = step.allowed_controls.value_or(
          FakeActorTaskUiModel::DefaultControlsForLifecycle(step.lifecycle));
      fake_.UpdateTask(*current);
      break;
    }
    case Step::Type::kAppendWorklog:
      fake_.AppendWorklog(id, std::move(step.worklog_text));
      break;
    case Step::Type::kSetUserRequest:
      fake_.SetUserRequest(
          id, std::move(*step.user_request),
          step.allowed_controls.value_or(
              FakeActorTaskUiModel::DefaultControlsForLifecycle(
                  Lifecycle::kNeedsUser)));
      break;
    case Step::Type::kRemoveTask:
      scripts_.erase(it);
      fake_.RemoveTask(id);
      return;
  }

  if (!weak_self) {
    return;
  }
  if (wait_for_resume) {
    state.waiting_for_resume = true;
    return;
  }
  ScheduleNextStep(id);
}

void ScriptedActorTaskUiModel::ScheduleControl(TaskUiId id, Control control) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::optional<TaskView> task = fake_.GetTask(id);
  if (!task.has_value() || !task->allowed_controls.Has(control)) {
    return;
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&ScriptedActorTaskUiModel::ApplyControl,
                     scenario_weak_factory_.GetWeakPtr(), id, control));
}

void ScriptedActorTaskUiModel::ApplyControl(TaskUiId id, Control control) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::optional<TaskView> task = fake_.GetTask(id);
  if (!task.has_value() || !task->allowed_controls.Has(control)) {
    return;
  }

  auto script_it = scripts_.find(id);
  bool should_schedule = false;
  Lifecycle next_lifecycle = task->lifecycle;

  switch (control) {
    case Control::kStop:
      if (script_it != scripts_.end()) {
        ++script_it->second.generation;
        script_it->second.steps.clear();
        script_it->second.next_step_index = 0;
        script_it->second.waiting_for_resume = false;
      }
      next_lifecycle = Lifecycle::kCancelled;
      break;
    case Control::kPause:
      if (script_it != scripts_.end()) {
        ++script_it->second.generation;
        script_it->second.waiting_for_resume = true;
      }
      next_lifecycle = Lifecycle::kPaused;
      break;
    case Control::kTakeOver:
      if (script_it != scripts_.end()) {
        ++script_it->second.generation;
        script_it->second.waiting_for_resume = true;
      }
      next_lifecycle = Lifecycle::kUserInControl;
      break;
    case Control::kResume:
      if (script_it != scripts_.end()) {
        ++script_it->second.generation;
        script_it->second.waiting_for_resume = false;
        should_schedule = true;
      }
      next_lifecycle = Lifecycle::kRunning;
      break;
  }

  base::WeakPtr<ScriptedActorTaskUiModel> weak_self =
      scenario_weak_factory_.GetWeakPtr();
  fake_.SetLifecycle(id, next_lifecycle);
  if (!weak_self) {
    return;
  }
  if (should_schedule) {
    ScheduleNextStep(id);
  }
}

}  // namespace actor
