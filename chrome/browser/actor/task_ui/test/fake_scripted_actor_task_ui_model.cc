// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/task_ui/test/fake_scripted_actor_task_ui_model.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "chrome/browser/actor/actor_user_request.h"
#include "chrome/browser/actor/task_ui/actor_task_client_ui_config.h"
#include "chrome/browser/actor/task_ui/test/fake_actor_task_ui_model.h"

namespace actor {

namespace {

using Control = ActorTaskUiModel::Control;
using Controls = ActorTaskUiModel::Controls;
using Lifecycle = ActorTaskUiModel::Lifecycle;
using TaskView = ActorTaskUiModel::TaskView;
using Step = FakeScriptedActorTaskUiModel::Step;
using TaskScript = FakeScriptedActorTaskUiModel::TaskScript;
using Scenario = FakeScriptedActorTaskUiModel::Scenario;

// Unknown client ID used by non-interactive scenarios to exercise the neutral
// Chrome fallback config.
constexpr std::string_view kCallerDefault = "fake_caller";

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

Scenario SingleTask(std::string_view caller_id, std::vector<Step> steps) {
  TaskScript script;
  script.initial_task = MakeInitialTask(caller_id);
  script.steps = std::move(steps);
  Scenario scenario;
  scenario.push_back(std::move(script));
  return scenario;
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
       return SingleTask(
           kGeminiClientId,
           {
               Step::SetLifecycle(Lifecycle::kRunning, base::Milliseconds(500),
                                  "navigating"),
               Step::AppendWorklog("Opening the website", base::Seconds(1)),
               Step::SetLifecycle(Lifecycle::kRunning, base::Milliseconds(500),
                                  "filling_form"),
               Step::AppendWorklog("Filling in the requested details",
                                   base::Seconds(1)),
               Step::AppendWorklog("Submitting the form",
                                   base::Milliseconds(1500)),
               Step::Finish(Lifecycle::kSucceeded, "ok", base::Seconds(1)),
           });
     }},
    {"sign-in",
     [] {
       return SingleTask(
           kGeminiClientId,
           {
               Step::SetLifecycle(Lifecycle::kRunning, base::Milliseconds(500),
                                  "navigating"),
               Step::AppendWorklog("Opening the account page",
                                   base::Seconds(1)),
               Step::RequestUser(
                   UserRequest::Kind::kSignIn,
                   "Sign in to your account to continue.",
                   {Control::kStop, Control::kTakeOver, Control::kResume},
                   base::Seconds(1)),
               Step::AppendWorklog("Continuing after sign-in",
                                   base::Seconds(1)),
               Step::Finish(Lifecycle::kSucceeded, "ok", base::Seconds(1)),
           });
     }},
    {"confirmation",
     [] {
       return SingleTask(
           kGeminiClientId,
           {
               Step::SetLifecycle(Lifecycle::kRunning, base::Milliseconds(500),
                                  "preparing"),
               Step::AppendWorklog("Preparing the action", base::Seconds(1)),
               Step::RequestUser(UserRequest::Kind::kConfirmation,
                                 "Confirm that you want to submit this "
                                 "request.",
                                 {Control::kStop, Control::kResume},
                                 base::Seconds(1)),
               Step::AppendWorklog("Completing the confirmed action",
                                   base::Seconds(1)),
               Step::Finish(Lifecycle::kSucceeded, "ok", base::Seconds(1)),
           });
     }},
    {"reply",
     [] {
       std::vector<Step> steps;
       steps.push_back(Step::SetLifecycle(Lifecycle::kRunning,
                                          base::Milliseconds(500), "working"));
       for (int i = 1; i <= 5; ++i) {
         steps.push_back(Step::AppendWorklog(
             base::StrCat({"Working on step ", base::NumberToString(i)}),
             base::Milliseconds(800)));
       }
       Step reply_step = Step::RequestUser(
           UserRequest::Kind::kReply, "Which option would you like to choose?",
           {Control::kStop, Control::kResume}, base::Seconds(1));
       reply_step.user_request->options = {"Option A", "Option B"};
       reply_step.user_request->allows_free_text = true;
       steps.push_back(std::move(reply_step));
       steps.push_back(
           Step::AppendWorklog("Applying your choice", base::Seconds(1)));
       steps.push_back(
           Step::Finish(Lifecycle::kSucceeded, "ok", base::Seconds(1)));
       return SingleTask(kGeminiClientId, std::move(steps));
     }},
    {"act-on-page",
     [] {
       return SingleTask(
           kGeminiClientId,
           {
               Step::SetLifecycle(Lifecycle::kRunning, base::Milliseconds(500),
                                  "navigating"),
               Step::AppendWorklog("Opening account settings",
                                   base::Seconds(1)),
               Step::RequestUser(
                   UserRequest::Kind::kActOnPage,
                   "Complete the verification check on the page.",
                   {Control::kStop, Control::kTakeOver, Control::kResume},
                   base::Seconds(1)),
               Step::AppendWorklog("Completing the update", base::Seconds(1)),
               Step::Finish(Lifecycle::kSucceeded, "ok", base::Seconds(1)),
           });
     }},
    {"failure",
     [] {
       return SingleTask(
           kCallerDefault,
           {
               Step::SetLifecycle(Lifecycle::kRunning, base::Milliseconds(500),
                                  "navigating"),
               Step::AppendWorklog("Opening the website", base::Seconds(1)),
               Step::Finish(Lifecycle::kFailed, "action_failed",
                            base::Milliseconds(1500)),
           });
     }},
    // Fails during startup before entering `kRunning`, matching fast start
    // failure or retry exhaustion on the task client.
    {"start-failed",
     [] {
       return SingleTask(kCallerDefault,
                         {
                             Step::Finish(Lifecycle::kFailed, "start_failed",
                                          base::Seconds(1)),
                         });
     }},
    {"cancelled",
     [] {
       return SingleTask(
           kCallerDefault,
           {
               Step::SetLifecycle(Lifecycle::kRunning, base::Milliseconds(500),
                                  "navigating"),
               Step::AppendWorklog("Opening the website", base::Seconds(1)),
               Step::Finish(Lifecycle::kCancelled, "cancelled",
                            base::Milliseconds(1500)),
           });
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
             MakeInitialTask(kPasswordChangeClientId, Lifecycle::kFailed);
         script.initial_task.outcome_code = "action_failed";
         script.initial_task.worklog.push_back(
             {base::Time(), "Could not find the form"});
         scenario.push_back(std::move(script));
       }
       // 3. Paused task.
       {
         TaskScript script;
         script.initial_task =
             MakeInitialTask(kGeminiClientId, Lifecycle::kPaused);
         script.initial_task.worklog.push_back(
             {base::Time(), "Paused by the user"});
         script.steps = {
             Step::AppendWorklog("Resumed task work", base::Seconds(1)),
             Step::Finish(Lifecycle::kSucceeded, "ok", base::Seconds(1)),
         };
         scenario.push_back(std::move(script));
       }
       // 4. Task waiting on the user.
       {
         TaskScript script;
         script.initial_task =
             MakeInitialTask(kGeminiClientId, Lifecycle::kNeedsUser);
         script.initial_task.user_request = UserRequest{
             .kind = UserRequest::Kind::kSignIn,
             .message = "Sign in to continue.",
         };
         script.steps = {
             Step::AppendWorklog("Finished after sign-in", base::Seconds(1)),
             Step::Finish(Lifecycle::kSucceeded, "ok", base::Seconds(1)),
         };
         scenario.push_back(std::move(script));
       }
       // 5. Actively running task.
       {
         TaskScript script;
         script.initial_task =
             MakeInitialTask(kGeminiClientId, Lifecycle::kRunning);
         script.initial_task.phase = "working";
         script.steps = {
             Step::AppendWorklog("Scanning the page", base::Seconds(1)),
             Step::AppendWorklog("Comparing results", base::Seconds(2)),
             Step::Finish(Lifecycle::kSucceeded, "ok", base::Seconds(2)),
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
                        std::optional<std::string> phase) {
  Step step;
  step.type = Type::kSetLifecycle;
  step.delay = delay;
  step.lifecycle = lifecycle;
  step.phase = std::move(phase);
  return step;
}

// static
Step Step::Finish(Lifecycle lifecycle,
                  std::string outcome_code,
                  base::TimeDelta delay) {
  CHECK(FakeActorTaskUiModel::IsTerminalLifecycle(lifecycle));
  Step step;
  step.type = Type::kSetLifecycle;
  step.delay = delay;
  step.lifecycle = lifecycle;
  step.outcome_code = std::move(outcome_code);
  return step;
}

// static
Step Step::AppendWorklog(std::string text, base::TimeDelta delay) {
  Step step;
  step.type = Type::kAppendWorklog;
  step.delay = delay;
  step.worklog_text = std::move(text);
  return step;
}

// static
Step Step::RequestUser(UserRequest::Kind kind,
                       std::string message,
                       Controls allowed_controls,
                       base::TimeDelta delay) {
  Step step;
  step.type = Type::kSetUserRequest;
  step.delay = delay;
  step.user_request = UserRequest{.kind = kind, .message = std::move(message)};
  step.allowed_controls = allowed_controls;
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

FakeScriptedActorTaskUiModel::ScriptState::ScriptState() = default;
FakeScriptedActorTaskUiModel::ScriptState::ScriptState(ScriptState&&) noexcept =
    default;
FakeScriptedActorTaskUiModel::ScriptState&
FakeScriptedActorTaskUiModel::ScriptState::operator=(ScriptState&&) noexcept =
    default;
FakeScriptedActorTaskUiModel::ScriptState::~ScriptState() = default;

// static
std::optional<Scenario> FakeScriptedActorTaskUiModel::GetScenario(
    std::string_view name) {
  for (const auto& entry : kNamedScenarios) {
    if (entry.name == name) {
      return entry.build();
    }
  }
  return std::nullopt;
}

// static
std::vector<std::string_view> FakeScriptedActorTaskUiModel::GetScenarioNames() {
  std::vector<std::string_view> names;
  names.reserve(std::size(kNamedScenarios));
  for (const auto& entry : kNamedScenarios) {
    names.push_back(entry.name);
  }
  return names;
}

FakeScriptedActorTaskUiModel::FakeScriptedActorTaskUiModel() = default;

FakeScriptedActorTaskUiModel::FakeScriptedActorTaskUiModel(
    Scenario scenario,
    StartMode start_mode) {
  if (start_mode == StartMode::kOnFirstObserver) {
    pending_scenario_ = std::move(scenario);
    return;
  }
  BeginScenario(std::move(scenario));
}

FakeScriptedActorTaskUiModel::~FakeScriptedActorTaskUiModel() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void FakeScriptedActorTaskUiModel::StartScenario(Scenario scenario) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  scenario_weak_factory_.InvalidateWeakPtrs();
  pending_scenario_.reset();
  scripts_.clear();

  base::WeakPtr<FakeScriptedActorTaskUiModel> weak_self =
      scenario_weak_factory_.GetWeakPtr();
  for (const TaskView& task : fake_.GetTasks()) {
    fake_.RemoveTask(task.id);
    if (!weak_self) {
      return;
    }
  }

  BeginScenario(std::move(scenario));
}

bool FakeScriptedActorTaskUiModel::StartNamedScenario(std::string_view name) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::optional<Scenario> scenario = GetScenario(name);
  if (!scenario.has_value()) {
    return false;
  }
  StartScenario(std::move(*scenario));
  return true;
}

std::vector<TaskView> FakeScriptedActorTaskUiModel::GetTasks() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return fake_.GetTasks();
}

std::optional<TaskView> FakeScriptedActorTaskUiModel::GetTask(
    TaskUiId id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return fake_.GetTask(id);
}

void FakeScriptedActorTaskUiModel::AddObserver(Observer* observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  fake_.AddObserver(observer);
  if (pending_scenario_.has_value()) {
    Scenario scenario = std::move(*pending_scenario_);
    pending_scenario_.reset();
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&FakeScriptedActorTaskUiModel::BeginScenario,
                                  scenario_weak_factory_.GetWeakPtr(),
                                  std::move(scenario)));
  }
}

void FakeScriptedActorTaskUiModel::RemoveObserver(Observer* observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  fake_.RemoveObserver(observer);
}

void FakeScriptedActorTaskUiModel::Stop(TaskUiId id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ScheduleControl(id, Control::kStop);
}

void FakeScriptedActorTaskUiModel::Pause(TaskUiId id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ScheduleControl(id, Control::kPause);
}

void FakeScriptedActorTaskUiModel::TakeOver(TaskUiId id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ScheduleControl(id, Control::kTakeOver);
}

void FakeScriptedActorTaskUiModel::Resume(TaskUiId id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ScheduleControl(id, Control::kResume);
}

void FakeScriptedActorTaskUiModel::FocusTab(TaskUiId id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  fake_.FocusTab(id);
}

void FakeScriptedActorTaskUiModel::AnswerUserRequest(TaskUiId id,
                                                     UserResponse response) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::optional<TaskView> task = fake_.GetTask(id);
  if (!task.has_value() || task->lifecycle != Lifecycle::kNeedsUser ||
      !task->user_request.has_value() ||
      !IsValidUserResponse(*task->user_request, response)) {
    return;
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&FakeScriptedActorTaskUiModel::ApplyUserResponse,
                     scenario_weak_factory_.GetWeakPtr(), id,
                     std::move(response)));
}

void FakeScriptedActorTaskUiModel::BeginScenario(Scenario scenario) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  base::WeakPtr<FakeScriptedActorTaskUiModel> weak_self =
      scenario_weak_factory_.GetWeakPtr();
  for (auto& script : scenario) {
    AddScriptedTask(std::move(script.initial_task), std::move(script.steps));
    if (!weak_self) {
      return;
    }
  }
}

void FakeScriptedActorTaskUiModel::AddScriptedTask(TaskView initial_task,
                                                   std::vector<Step> steps) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const bool waiting_for_resume = DefaultWaitForResume(initial_task.lifecycle);
  base::WeakPtr<FakeScriptedActorTaskUiModel> weak_self =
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

void FakeScriptedActorTaskUiModel::ScheduleNextStep(TaskUiId id) {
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
      base::BindOnce(&FakeScriptedActorTaskUiModel::RunNextStep,
                     scenario_weak_factory_.GetWeakPtr(), id, generation),
      delay);
}

void FakeScriptedActorTaskUiModel::RunNextStep(TaskUiId id,
                                               uint64_t generation) {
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
  const bool wait_for_resume = step.type == Step::Type::kSetUserRequest ||
                               (step.type == Step::Type::kSetLifecycle &&
                                DefaultWaitForResume(step.lifecycle));
  base::WeakPtr<FakeScriptedActorTaskUiModel> weak_self =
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
      current->allowed_controls =
          FakeActorTaskUiModel::DefaultControlsForLifecycle(step.lifecycle);
      fake_.UpdateTask(*current);
      break;
    }
    case Step::Type::kAppendWorklog:
      fake_.AppendWorklog(id, std::move(step.worklog_text));
      break;
    case Step::Type::kSetUserRequest:
      fake_.SetUserRequest(id, std::move(*step.user_request),
                           step.allowed_controls);
      break;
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

void FakeScriptedActorTaskUiModel::ScheduleControl(TaskUiId id,
                                                   Control control) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::optional<TaskView> task = fake_.GetTask(id);
  if (!task.has_value() || !task->allowed_controls.Has(control)) {
    return;
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&FakeScriptedActorTaskUiModel::ApplyControl,
                     scenario_weak_factory_.GetWeakPtr(), id, control));
}

void FakeScriptedActorTaskUiModel::ApplyControl(TaskUiId id, Control control) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::optional<TaskView> task = fake_.GetTask(id);
  if (!task.has_value() || !task->allowed_controls.Has(control)) {
    return;
  }

  auto script_it = scripts_.find(id);
  if (script_it != scripts_.end()) {
    ++script_it->second.generation;
  }
  bool should_schedule = false;
  Lifecycle next_lifecycle = task->lifecycle;

  switch (control) {
    case Control::kStop:
      if (script_it != scripts_.end()) {
        scripts_.erase(script_it);
      }
      next_lifecycle = Lifecycle::kCancelled;
      break;
    case Control::kPause:
      if (script_it != scripts_.end()) {
        script_it->second.waiting_for_resume = true;
      }
      next_lifecycle = Lifecycle::kPaused;
      break;
    case Control::kTakeOver:
      if (script_it != scripts_.end()) {
        script_it->second.waiting_for_resume = true;
      }
      next_lifecycle = Lifecycle::kUserInControl;
      break;
    case Control::kResume:
      if (script_it != scripts_.end()) {
        script_it->second.waiting_for_resume = false;
        should_schedule = true;
      }
      next_lifecycle = Lifecycle::kRunning;
      break;
  }

  base::WeakPtr<FakeScriptedActorTaskUiModel> weak_self =
      scenario_weak_factory_.GetWeakPtr();
  fake_.SetLifecycle(id, next_lifecycle);
  if (!weak_self) {
    return;
  }
  if (should_schedule) {
    ScheduleNextStep(id);
  }
}

void FakeScriptedActorTaskUiModel::ApplyUserResponse(TaskUiId id,
                                                     UserResponse response) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::optional<TaskView> task = fake_.GetTask(id);
  if (!task.has_value() || task->lifecycle != Lifecycle::kNeedsUser ||
      !task->user_request.has_value() ||
      !IsValidUserResponse(*task->user_request, response)) {
    return;
  }

  // Resume playback for all valid actions (including `kDismiss`) so scripted
  // demos mirror a task continuing after receiving the user's decision.
  auto script_it = scripts_.find(id);
  bool should_schedule = false;
  if (script_it != scripts_.end()) {
    ++script_it->second.generation;
    script_it->second.waiting_for_resume = false;
    should_schedule = true;
  }

  base::WeakPtr<FakeScriptedActorTaskUiModel> weak_self =
      scenario_weak_factory_.GetWeakPtr();
  fake_.SetLifecycle(id, Lifecycle::kRunning);
  if (!weak_self) {
    return;
  }
  if (should_schedule) {
    ScheduleNextStep(id);
  }
}

}  // namespace actor
