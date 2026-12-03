// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/task_ui/actor_task_ui_model_impl.h"

#include <optional>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/adapters.h"
#include "base/functional/bind.h"
#include "base/notreached.h"
#include "base/time/time.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "components/actor/core/task_source_info.h"

namespace actor {

namespace {

using Lifecycle = ActorTaskUiModel::Lifecycle;
using State = ActorTask::State;

// Whether the model tracks `task`. Only browser actuation tasks are tracked;
// other clients have their own task UI.
bool SupportsTaskType(const ActorTask& task) {
  return task.source_info().type == TaskSourceInfo::Client::kBrowserActuator;
}

Lifecycle GetLifecycle(const ActorTask& task) {
  switch (task.GetState()) {
    case State::kCreated:
      return Lifecycle::kStarting;
    case State::kActing:
    case State::kReflecting:
      return Lifecycle::kRunning;
    case State::kPausedByUser:
      return Lifecycle::kPaused;
    case State::kPausedByActor:
    case State::kWaitingOnUser:
      return Lifecycle::kNeedsUser;
    case State::kFinished:
      return Lifecycle::kSucceeded;
    case State::kFailed:
      return Lifecycle::kFailed;
    case State::kCancelled:
      return Lifecycle::kCancelled;
  }
  NOTREACHED();
}

}  // namespace

ActorTaskUiModelImpl::ActorTaskUiModelImpl(ActorKeyedService& service)
    : service_(service) {
  task_state_changed_subscription_ = service_->AddTaskStateChangedCallback(
      base::BindRepeating(&ActorTaskUiModelImpl::OnTaskStateChanged,
                          weak_ptr_factory_.GetWeakPtr()));
}

ActorTaskUiModelImpl::~ActorTaskUiModelImpl() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void ActorTaskUiModelImpl::AddObserver(Observer* observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  observers_.AddObserver(observer);
}

void ActorTaskUiModelImpl::RemoveObserver(Observer* observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  observers_.RemoveObserver(observer);
}

std::vector<ActorTaskUiModel::TaskView> ActorTaskUiModelImpl::GetTasks() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::vector<TaskView> tasks;
  tasks.reserve(tasks_.size());
  // Most recently started first. IDs increase as tasks are added, so that is
  // the reverse of the `tasks_` order.
  for (const auto& [_, task_view] : base::Reversed(tasks_)) {
    tasks.push_back(task_view);
  }
  return tasks;
}

std::optional<ActorTaskUiModel::TaskView> ActorTaskUiModelImpl::GetTask(
    TaskUiId id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = tasks_.find(id);
  if (it == tasks_.end()) {
    return std::nullopt;
  }
  return it->second;
}

// Controls come in a follow-up CL. Until then no control is allowed, so they
// do nothing.
void ActorTaskUiModelImpl::Stop(TaskUiId id) {}

void ActorTaskUiModelImpl::Pause(TaskUiId id) {}

void ActorTaskUiModelImpl::TakeOver(TaskUiId id) {}

void ActorTaskUiModelImpl::Resume(TaskUiId id) {}

void ActorTaskUiModelImpl::OnTaskStateChanged(ActorTask& task) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!SupportsTaskType(task)) {
    return;
  }
  auto [task_view, changed] = CreateOrUpdateTaskView(task);
  if (changed) {
    observers_.Notify(&Observer::OnTaskUpdated, *task_view);
  }
}

ActorTaskUiModel::TaskView* ActorTaskUiModelImpl::FindTaskView(TaskId task_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = task_id_to_task_ui_id_.find(task_id);
  if (it == task_id_to_task_ui_id_.end()) {
    return nullptr;
  }
  return &tasks_.at(it->second);
}

std::pair<ActorTaskUiModel::TaskView*, bool>
ActorTaskUiModelImpl::CreateOrUpdateTaskView(const ActorTask& task) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  TaskView* task_view = FindTaskView(task.id());
  std::optional<TaskView> old_task_view;
  if (task_view) {
    old_task_view = *task_view;
  } else {
    const TaskUiId id = task_ui_id_generator_.GenerateNextId();
    task_id_to_task_ui_id_.emplace(task.id(), id);
    auto [it, inserted] = tasks_.try_emplace(id);
    CHECK(inserted);
    task_view = &it->second;
    task_view->id = id;
    task_view->actor_task_id = task.id();
    task_view->start_time = base::Time::Now();
  }
  task_view->lifecycle = GetLifecycle(task);
  return {task_view, !old_task_view || *old_task_view != *task_view};
}

}  // namespace actor
