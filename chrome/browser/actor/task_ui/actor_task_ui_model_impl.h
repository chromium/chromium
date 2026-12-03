// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TASK_UI_ACTOR_TASK_UI_MODEL_IMPL_H_
#define CHROME_BROWSER_ACTOR_TASK_UI_ACTOR_TASK_UI_MODEL_IMPL_H_

#include <map>
#include <optional>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/sequence_checker.h"
#include "base/thread_annotations.h"
#include "chrome/browser/actor/task_ui/actor_task_ui_model.h"
#include "components/actor/core/task_id.h"

namespace actor {

class ActorKeyedService;
class ActorTask;

// The `ActorTaskUiModel` that `ActorKeyedService` owns. Lists the profile's
// browser actuation tasks (`TaskSourceInfo::Client::kBrowserActuator`), built
// from the service's task callbacks:
// - A task is listed the first time the service reports its state, which is
//   when creating the task reports `kCreated`.
// - `ActorTask::State` maps to `Lifecycle`.
// - A finished task stays listed with its final `TaskView` until the model is
//   destroyed. Surfaces decide how many finished tasks to show.
//
// Observers get `OnTaskUpdated()` only when a task's `TaskView` changes. They
// must not change task state from it synchronously: the notification comes
// from inside the `ActorTask` change.
//
// Controls aren't supported yet: `allowed_controls` is always empty, so the
// control methods do nothing.
class ActorTaskUiModelImpl : public ActorTaskUiModel {
 public:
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

 private:
  // Called by `ActorKeyedService` on every state change of every task,
  // starting with `kCreated` when the task is created.
  void OnTaskStateChanged(ActorTask& task);

  // Returns the view of the actor task `task_id`, or null if the model doesn't
  // list it.
  TaskView* FindTaskView(TaskId task_id);
  // Creates the view of `task`, or updates it from `task`. Returns the view,
  // and whether it is new or changed.
  std::pair<TaskView*, bool> CreateOrUpdateTaskView(const ActorTask& task);

  SEQUENCE_CHECKER(sequence_checker_);

  const raw_ref<ActorKeyedService> service_;

  TaskUiId::Generator task_ui_id_generator_
      GUARDED_BY_CONTEXT(sequence_checker_);
  // The view of every listed task, running or finished, by its `TaskUiId`.
  std::map<TaskUiId, TaskView> tasks_ GUARDED_BY_CONTEXT(sequence_checker_);
  // The `TaskUiId` of every listed actor task.
  std::map<TaskId, TaskUiId> task_id_to_task_ui_id_
      GUARDED_BY_CONTEXT(sequence_checker_);

  // Observers must stop observing before `ActorKeyedService::Shutdown()`
  // destroys this model.
  base::ObserverList<Observer, /*check_empty=*/true> observers_
      GUARDED_BY_CONTEXT(sequence_checker_);

  base::CallbackListSubscription task_state_changed_subscription_;

  base::WeakPtrFactory<ActorTaskUiModelImpl> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TASK_UI_ACTOR_TASK_UI_MODEL_IMPL_H_
