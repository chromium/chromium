// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TASK_UI_ACTOR_TASK_UI_MODEL_IMPL_H_
#define CHROME_BROWSER_ACTOR_TASK_UI_ACTOR_TASK_UI_MODEL_IMPL_H_

#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/scoped_observation.h"
#include "base/sequence_checker.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "chrome/browser/actor/actor_surface_registry.h"
#include "chrome/browser/actor/task_ui/actor_task_ui_model.h"
#include "components/actor/core/task_id.h"

namespace actor {

class ActorKeyedService;
class ActorSurfaceHandle;
class ActorTask;

// The `ActorTaskUiModel` that `ActorKeyedService` owns. Lists the profile's
// browser actuation tasks (`TaskSourceInfo::Client::kBrowserActuator`), built
// from the service's task callbacks:
// - A task is listed the first time the service reports its state, which is
//   when creating the task reports `kCreated`.
// - `ActorTask::State` maps to `Lifecycle`. For Chrome-UI clients
//   (`uses_chrome_user_request_ui`), a task's pending `UserRequest` is
//   projected directly when present; otherwise the interrupt reason maps to a
//   passive `UserRequest::Kind`.
// - Each new step progress text becomes a worklog entry. The model keeps the
//   whole worklog; surfaces decide how many entries to show.
// - The actor surface the task last acted in is kept after the task ends.
// - A finished task stays listed with its final `TaskView` until the model is
//   destroyed. Surfaces decide how many finished tasks to show.
//
// Observers get `OnTaskUpdated()` when a task's `TaskView` changes, and on
// every actor surface change, since a surface that moves into a tab keeps its
// handle. They also get `OnTaskUpdated()` when the surface behind a task's
// `actor_surface_handle` is destroyed. Observers must not change task state or
// destroy surfaces (including closing tabs) synchronously in `OnTaskUpdated()`.
// `observers_` forbids re-entrancy, and the call runs inside `ActorTask` or
// `ActorSurfaceRegistry`.
//
// Controls run in a posted task and act on the `ActorTask`. Their result
// arrives as a task state change, like any other.
class ActorTaskUiModelImpl : public ActorTaskUiModel,
                             public ActorSurfaceRegistry::Observer {
 public:
  // Disambiguate from `ActorSurfaceRegistry::Observer`.
  using Observer = ActorTaskUiModel::Observer;

  // `service` must outlive this object.
  explicit ActorTaskUiModelImpl(ActorKeyedService& service);
  ActorTaskUiModelImpl(const ActorTaskUiModelImpl&) = delete;
  ActorTaskUiModelImpl& operator=(const ActorTaskUiModelImpl&) = delete;
  ~ActorTaskUiModelImpl() override;

  // ActorTaskUiModel:
  void AddObserver(Observer* observer) override;
  void RemoveObserver(Observer* observer) override;
  std::vector<TaskView> GetTasks() const override;
  std::optional<TaskView> GetTask(TaskUiId id) const override;
  void Stop(TaskUiId id) override;
  void Pause(TaskUiId id) override;
  void TakeOver(TaskUiId id) override;
  void Resume(TaskUiId id) override;
  void FocusTab(TaskUiId id) override;
  void AnswerUserRequest(TaskUiId id, UserResponse response) override;

 private:
  // Called by `ActorKeyedService` on every state change of every task,
  // starting with `kCreated` when the task is created, and when the user takes
  // over a task whose state doesn't change (see `ActorTask::TakeOver()`).
  void OnTaskStateChanged(ActorTask& task);
  // Called by `ActorKeyedService` when a task reports new step progress text.
  void OnTaskStepProgressChanged(ActorTask& task,
                                 const std::string& step_progress);
  // Called by `ActorKeyedService` when a task's actor surfaces change.
  void OnTaskActorSurfacesChanged(ActorTask& task);

  // ActorSurfaceRegistry::Observer:
  void OnActorSurfaceDestroyed(
      ActorSurfaceHandle actor_surface_handle) override;

  // Returns the view of the actor task `task_id`, or null if the model doesn't
  // list it.
  TaskView* FindTaskView(TaskId task_id);
  // Creates the view of `task`, or updates it from `task`. Returns the view,
  // and whether it is new or changed.
  std::pair<TaskView*, bool> CreateOrUpdateTaskView(const ActorTask& task);
  // Notifies observers of `snapshot` by value so an observer cannot see a
  // mutated or dangling reference into `tasks_`.
  void NotifyTaskUpdated(TaskView snapshot);

  // Posts a task to run `control` on `id` if currently allowed.
  void PostControl(TaskUiId id, Control control);
  // Refreshes the task view and runs `control` on `id` if still allowed.
  void RunControl(TaskUiId id, Control control);
  // Activates `actor_surface_handle`'s tab and, if the task and tab remain
  // valid for takeover, takes over `actor_task_id`.
  void RunTakeOver(TaskId actor_task_id,
                   const ActorTask& task,
                   ActorSurfaceHandle actor_surface_handle);
  // Selects `id`'s acting tab and raises its window without changing task
  // state.
  void RunFocusTab(TaskUiId id);
  // Delivers a validated user response for `id` on a posted task.
  void RunAnswerUserRequest(TaskUiId id, UserResponse response);

  // Per-task metrics state tracked alongside `tasks_`.
  struct TaskMetricsState {
    base::TimeTicks created_time;
    bool recorded_first_status = false;
    bool recorded_outcome = false;
    bool had_take_over = false;
    bool was_stopped = false;
  };

  SEQUENCE_CHECKER(sequence_checker_);

  const raw_ref<ActorKeyedService> service_;

  TaskUiId::Generator task_ui_id_generator_
      GUARDED_BY_CONTEXT(sequence_checker_);
  // The view of every listed task, running or finished, by its `TaskUiId`.
  std::map<TaskUiId, TaskView> tasks_ GUARDED_BY_CONTEXT(sequence_checker_);
  // Per-task metrics bookkeeping, keyed by `TaskUiId`.
  std::map<TaskUiId, TaskMetricsState> task_metrics_state_
      GUARDED_BY_CONTEXT(sequence_checker_);
  // The `TaskUiId` of every listed actor task.
  std::map<TaskId, TaskUiId> task_id_to_task_ui_id_
      GUARDED_BY_CONTEXT(sequence_checker_);

  // Observers must stop observing before `ActorKeyedService::Shutdown()`
  // destroys this model.
  base::ObserverList<Observer, /*check_empty=*/true> observers_
      GUARDED_BY_CONTEXT(sequence_checker_);

  base::CallbackListSubscription task_state_changed_subscription_;
  base::CallbackListSubscription task_step_progress_changed_subscription_;
  // TODO(b/592647201): Move to a general per-task observer once
  // `ActorKeyedService` has one; `AddTaskSurfacesChangedCallback()` is
  // temporary.
  base::CallbackListSubscription task_actor_surfaces_changed_subscription_;
  base::ScopedObservation<ActorSurfaceRegistry, ActorSurfaceRegistry::Observer>
      surface_registry_observation_{this};

  base::WeakPtrFactory<ActorTaskUiModelImpl> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TASK_UI_ACTOR_TASK_UI_MODEL_IMPL_H_
