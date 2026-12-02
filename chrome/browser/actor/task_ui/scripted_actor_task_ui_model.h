// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TASK_UI_SCRIPTED_ACTOR_TASK_UI_MODEL_H_
#define CHROME_BROWSER_ACTOR_TASK_UI_SCRIPTED_ACTOR_TASK_UI_MODEL_H_

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "chrome/browser/actor/task_ui/actor_task_ui_model.h"
#include "chrome/browser/actor/task_ui/fake_actor_task_ui_model.h"

namespace actor {

// Command-line switch that wires a `ScriptedActorTaskUiModel` playing the named
// scenario into `ActorKeyedService` in non-official builds.
inline constexpr char kActorTaskUiFakeScenarioSwitch[] =
    "actor-task-ui-fake-scenario";

// Plays scripted task UI scenarios against an owned, journey-agnostic
// `FakeActorTaskUiModel` so task UI surfaces and tests can run locally without
// a backend server or live actor tasks.
//
// Each `TaskScript` adds a task and schedules delayed `Step` mutations on the
// current sequence. Interactive controls (`Stop()`, `Pause()`, `TakeOver()`,
// `Resume()`) post asynchronous transitions and cancel, suspend, or resume the
// affected task's script steps.
//
// Observers may call async controls (`Stop()`, `Pause()`, `TakeOver()`,
// `Resume()`) or destroy this model inside an observer callback, but must not
// invoke synchronous mutators (`StartScenario()`, `StartNamedScenario()`)
// reentrantly during a callback.
class ScriptedActorTaskUiModel : public ActorTaskUiModel {
 public:
  // Controls when a scenario begins playing its tasks and timers.
  enum class StartMode {
    // Starts tasks and timers immediately when constructed or when
    // `StartScenario()` is called.
    kImmediate,
    // Holds the scenario until an observer is attached so short scenarios do
    // not finish before a UI surface opens. When the first `AddObserver()`
    // arrives, playback is posted on the current sequence so `AddObserver()`
    // never fires observer callbacks synchronously. If an observer is already
    // attached when `StartScenario()` runs, playback starts immediately.
    kOnFirstObserver,
  };

  // One scripted mutation on a task. `delay` is measured from the previous step
  // (or from task creation for the first step).
  struct Step {
    enum class Type {
      kSetLifecycle,
      kAppendWorklog,
      kSetUserRequest,
      kRemoveTask,
    };

    // Sets `lifecycle`, optional `phase`, optional `outcome_code`, and optional
    // `allowed_controls`. When `wait_for_resume` is `std::nullopt`, defaults to
    // true for `kPaused`, `kNeedsUser`, and `kUserInControl`, and false
    // otherwise.
    static Step SetLifecycle(
        Lifecycle lifecycle,
        base::TimeDelta delay = base::TimeDelta(),
        std::optional<std::string> phase = std::nullopt,
        std::optional<std::string> outcome_code = std::nullopt,
        std::optional<Controls> allowed_controls = std::nullopt,
        std::optional<bool> wait_for_resume = std::nullopt);
    static Step AppendWorklog(std::string text,
                              base::TimeDelta delay = base::TimeDelta(),
                              bool wait_for_resume = false);
    static Step RequestUser(UserRequest::Kind kind,
                            std::string message,
                            Controls allowed_controls,
                            base::TimeDelta delay = base::TimeDelta(),
                            bool wait_for_resume = true);
    static Step RemoveTask(base::TimeDelta delay = base::TimeDelta());

    Step();
    Step(const Step&);
    Step& operator=(const Step&);
    Step(Step&&) noexcept;
    Step& operator=(Step&&) noexcept;
    ~Step();

    Type type = Type::kSetLifecycle;
    base::TimeDelta delay;
    Lifecycle lifecycle = Lifecycle::kRunning;
    std::optional<std::string> phase;
    std::optional<std::string> outcome_code;
    std::optional<Controls> allowed_controls;
    std::string worklog_text;
    std::optional<UserRequest> user_request;
    // When true, the task's script pauses after applying this step until
    // `Resume()` runs.
    bool wait_for_resume = false;
  };

  // Script for a single task within a scenario.
  struct TaskScript {
    TaskScript();
    TaskScript(const TaskScript&);
    TaskScript& operator=(const TaskScript&);
    TaskScript(TaskScript&&) noexcept;
    TaskScript& operator=(TaskScript&&) noexcept;
    ~TaskScript();

    // Initial snapshot for the task. If `id` is null, the model assigns a new
    // unique `TaskUiId`. If `start_time` is null, the model uses
    // `base::Time::Now()`.
    TaskView initial_task;
    // Delay before adding the task after playback begins. Zero adds the task
    // immediately; a positive delay adds it in a posted task.
    base::TimeDelta start_delay;
    std::vector<Step> steps;
  };

  using Scenario = std::vector<TaskScript>;

  // Returns the named scenario, or `std::nullopt` if `name` is unknown.
  static std::optional<Scenario> GetScenario(std::string_view name);

  // Returns the names that `GetScenario()` accepts.
  static std::vector<std::string_view> GetScenarioNames();

  // Creates an empty scripted model with no scenario running.
  ScriptedActorTaskUiModel();
  // Creates a scripted model and loads `scenario` with `start_mode`.
  explicit ScriptedActorTaskUiModel(
      Scenario scenario,
      StartMode start_mode = StartMode::kImmediate);
  ~ScriptedActorTaskUiModel() override;

  // Replaces any current tasks, pending scripts, and in-flight controls with
  // `scenario`. Existing tasks trigger `OnTaskRemoved()`.
  void StartScenario(Scenario scenario,
                     StartMode start_mode = StartMode::kImmediate);
  // Starts the named scenario. Returns false and leaves the model unchanged if
  // `name` is unknown.
  bool StartNamedScenario(std::string_view name,
                          StartMode start_mode = StartMode::kImmediate);

  // ActorTaskUiModel:
  std::vector<TaskView> GetTasks() const override;
  std::optional<TaskView> GetTask(TaskUiId id) const override;
  void AddObserver(Observer* observer) override;
  void RemoveObserver(Observer* observer) override;
  void Stop(TaskUiId id) override;
  void Pause(TaskUiId id) override;
  void TakeOver(TaskUiId id) override;
  void Resume(TaskUiId id) override;

  // Per-task control invocation counts, matching `FakeActorTaskUiModel`.
  int stop_call_count(TaskUiId id) const;
  int pause_call_count(TaskUiId id) const;
  int take_over_call_count(TaskUiId id) const;
  int resume_call_count(TaskUiId id) const;

 private:
  // Per-task playback state for an active `TaskScript`.
  struct ScriptState {
    ScriptState();
    ScriptState(ScriptState&&) noexcept;
    ScriptState& operator=(ScriptState&&) noexcept;
    ~ScriptState();

    std::vector<Step> steps;
    size_t next_step_index = 0;
    // Incremented whenever scheduled steps for this task are cancelled or
    // superseded, so stale posted callbacks become no-ops.
    uint64_t generation = 0;
    bool waiting_for_resume = false;
  };

  // Per-task invocation counts for the four control methods.
  struct ControlCounts {
    int stop = 0;
    int pause = 0;
    int take_over = 0;
    int resume = 0;
  };

  void BeginScenario(Scenario scenario);
  void AddScriptedTask(TaskView initial_task, std::vector<Step> steps);
  void StartDelayedTask(TaskScript script);
  void ScheduleNextStep(TaskUiId id);
  void RunNextStep(TaskUiId id, uint64_t generation);
  void ScheduleControl(TaskUiId id, Control control);
  void ApplyControl(TaskUiId id, Control control);

  SEQUENCE_CHECKER(sequence_checker_);

  FakeActorTaskUiModel fake_ GUARDED_BY_CONTEXT(sequence_checker_);
  base::flat_set<raw_ptr<Observer>> active_observers_
      GUARDED_BY_CONTEXT(sequence_checker_);
  std::optional<Scenario> pending_scenario_
      GUARDED_BY_CONTEXT(sequence_checker_);
  std::map<TaskUiId, ScriptState> scripts_
      GUARDED_BY_CONTEXT(sequence_checker_);
  std::map<TaskUiId, ControlCounts> control_counts_
      GUARDED_BY_CONTEXT(sequence_checker_);

  // Invalidated by `StartScenario()` to drop delayed task starts, delayed
  // steps, and in-flight controls from any previous scenario.
  base::WeakPtrFactory<ScriptedActorTaskUiModel> scenario_weak_factory_{this};
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TASK_UI_SCRIPTED_ACTOR_TASK_UI_MODEL_H_
