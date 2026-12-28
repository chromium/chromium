// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/task_ui/test/fake_actor_task_ui_model.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/notreached.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"

namespace actor {

// static
bool FakeActorTaskUiModel::IsTerminalLifecycle(Lifecycle lifecycle) {
  switch (lifecycle) {
    case Lifecycle::kSucceeded:
    case Lifecycle::kFailed:
    case Lifecycle::kCancelled:
      return true;
    case Lifecycle::kStarting:
    case Lifecycle::kRunning:
    case Lifecycle::kPaused:
    case Lifecycle::kNeedsUser:
    case Lifecycle::kUserInControl:
      return false;
  }
  NOTREACHED();
}

// static
ActorTaskUiModel::Controls FakeActorTaskUiModel::DefaultControlsForLifecycle(
    Lifecycle lifecycle) {
  switch (lifecycle) {
    case Lifecycle::kStarting:
      return {Control::kStop};
    case Lifecycle::kRunning:
      return {Control::kStop, Control::kPause, Control::kTakeOver};
    case Lifecycle::kPaused:
      return {Control::kStop, Control::kTakeOver, Control::kResume};
    case Lifecycle::kUserInControl:
      return {Control::kStop, Control::kResume};
    case Lifecycle::kNeedsUser:
      return {Control::kStop, Control::kTakeOver, Control::kResume};
    case Lifecycle::kSucceeded:
    case Lifecycle::kFailed:
    case Lifecycle::kCancelled:
      return {};
  }
  NOTREACHED();
}

FakeActorTaskUiModel::FakeActorTaskUiModel() = default;

FakeActorTaskUiModel::~FakeActorTaskUiModel() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

std::vector<ActorTaskUiModel::TaskView> FakeActorTaskUiModel::GetTasks() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::vector<TaskView> result;
  result.reserve(tasks_.size());
  for (const auto& [_, view] : tasks_) {
    result.push_back(view);
  }
  // Most recently started first; break ties by higher `TaskUiId` first so
  // tasks added in the same clock tick stay in most-recent-first order.
  std::sort(result.begin(), result.end(),
            [](const TaskView& a, const TaskView& b) {
              if (a.start_time != b.start_time) {
                return a.start_time > b.start_time;
              }
              return a.id > b.id;
            });
  return result;
}

std::optional<ActorTaskUiModel::TaskView> FakeActorTaskUiModel::GetTask(
    TaskUiId id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = tasks_.find(id);
  if (it == tasks_.end()) {
    return std::nullopt;
  }
  return it->second;
}

void FakeActorTaskUiModel::AddObserver(Observer* observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  observers_.AddObserver(observer);
}

void FakeActorTaskUiModel::RemoveObserver(Observer* observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  observers_.RemoveObserver(observer);
}

void FakeActorTaskUiModel::Stop(TaskUiId id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ++control_counts_[id].stop;
  ScheduleControl(id, Control::kStop);
}

void FakeActorTaskUiModel::Pause(TaskUiId id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ++control_counts_[id].pause;
  ScheduleControl(id, Control::kPause);
}

void FakeActorTaskUiModel::TakeOver(TaskUiId id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ++control_counts_[id].take_over;
  ScheduleControl(id, Control::kTakeOver);
}

void FakeActorTaskUiModel::Resume(TaskUiId id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ++control_counts_[id].resume;
  ScheduleControl(id, Control::kResume);
}

void FakeActorTaskUiModel::FocusTab(TaskUiId id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ++control_counts_[id].focus_tab;
}

void FakeActorTaskUiModel::AnswerUserRequest(TaskUiId id,
                                             UserResponse response) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  answered_user_requests_[id].push_back(response);
  auto it = tasks_.find(id);
  if (it == tasks_.end() || it->second.lifecycle != Lifecycle::kNeedsUser ||
      !it->second.user_request.has_value() ||
      !IsValidUserResponse(*it->second.user_request, response)) {
    return;
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&FakeActorTaskUiModel::ApplyUserResponse,
                     weak_factory_.GetWeakPtr(), id, std::move(response)));
}

ActorTaskUiModel::TaskUiId FakeActorTaskUiModel::AddTask(TaskView task) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (task.id.is_null()) {
    do {
      task.id = id_generator_.GenerateNextId();
    } while (issued_ids_.contains(task.id));
  }
  if (task.start_time.is_null()) {
    task.start_time = base::Time::Now();
  }
  for (auto& worklog_entry : task.worklog) {
    if (worklog_entry.time.is_null()) {
      worklog_entry.time = task.start_time;
    }
  }
  NormalizeView(task);

  TaskUiId id = task.id;
  auto [it, inserted] = tasks_.emplace(id, std::move(task));
  CHECK(inserted) << "Duplicate TaskUiId: " << id;
  issued_ids_.insert(id);
  NotifyTaskUpdated(it->second);
  return id;
}

void FakeActorTaskUiModel::UpdateTask(const TaskView& task) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = tasks_.find(task.id);
  CHECK(it != tasks_.end());
  it->second = task;
  NormalizeView(it->second);
  NotifyTaskUpdated(it->second);
}

void FakeActorTaskUiModel::AppendWorklog(TaskUiId id,
                                         std::string text,
                                         std::optional<base::Time> time) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = tasks_.find(id);
  CHECK(it != tasks_.end());
  if (IsTerminalLifecycle(it->second.lifecycle) || text.empty()) {
    return;
  }
  it->second.worklog.push_back(
      {time.value_or(base::Time::Now()), std::move(text)});
  NotifyTaskUpdated(it->second);
}

void FakeActorTaskUiModel::SetLifecycle(
    TaskUiId id,
    Lifecycle lifecycle,
    std::optional<std::string> outcome_code) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = tasks_.find(id);
  CHECK(it != tasks_.end());
  it->second.lifecycle = lifecycle;
  it->second.allowed_controls = DefaultControlsForLifecycle(lifecycle);
  if (outcome_code.has_value()) {
    it->second.outcome_code = std::move(outcome_code);
  }
  NormalizeView(it->second);
  NotifyTaskUpdated(it->second);
}

void FakeActorTaskUiModel::SetUserRequest(TaskUiId id,
                                          UserRequest request,
                                          Controls allowed_controls) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = tasks_.find(id);
  CHECK(it != tasks_.end());
  it->second.lifecycle = Lifecycle::kNeedsUser;
  it->second.user_request = std::move(request);
  it->second.allowed_controls = allowed_controls;
  NormalizeView(it->second);
  NotifyTaskUpdated(it->second);
}

void FakeActorTaskUiModel::RemoveTask(TaskUiId id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = tasks_.find(id);
  CHECK(it != tasks_.end());
  tasks_.erase(it);
  observers_.Notify(&Observer::OnTaskRemoved, id);
}

int FakeActorTaskUiModel::stop_call_count(TaskUiId id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = control_counts_.find(id);
  return it == control_counts_.end() ? 0 : it->second.stop;
}

int FakeActorTaskUiModel::pause_call_count(TaskUiId id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = control_counts_.find(id);
  return it == control_counts_.end() ? 0 : it->second.pause;
}

int FakeActorTaskUiModel::take_over_call_count(TaskUiId id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = control_counts_.find(id);
  return it == control_counts_.end() ? 0 : it->second.take_over;
}

int FakeActorTaskUiModel::resume_call_count(TaskUiId id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = control_counts_.find(id);
  return it == control_counts_.end() ? 0 : it->second.resume;
}

int FakeActorTaskUiModel::focus_tab_call_count(TaskUiId id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = control_counts_.find(id);
  return it == control_counts_.end() ? 0 : it->second.focus_tab;
}

const std::vector<ActorTaskUiModel::UserResponse>&
FakeActorTaskUiModel::answered_user_requests(TaskUiId id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  static const base::NoDestructor<std::vector<UserResponse>> kEmpty;
  auto it = answered_user_requests_.find(id);
  return it == answered_user_requests_.end() ? *kEmpty : it->second;
}

void FakeActorTaskUiModel::ScheduleControl(TaskUiId id, Control control) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = tasks_.find(id);
  if (it == tasks_.end() || !it->second.allowed_controls.Has(control)) {
    return;
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&FakeActorTaskUiModel::ApplyControl,
                                weak_factory_.GetWeakPtr(), id, control));
}

void FakeActorTaskUiModel::ApplyControl(TaskUiId id, Control control) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Re-check after the post: an earlier queued control (such as `Stop()`) or a
  // manual mutator may have removed or transitioned the task in the meantime.
  auto it = tasks_.find(id);
  if (it == tasks_.end() || !it->second.allowed_controls.Has(control)) {
    return;
  }

  TaskView& view = it->second;
  switch (control) {
    case Control::kStop:
      view.lifecycle = Lifecycle::kCancelled;
      break;
    case Control::kPause:
      view.lifecycle = Lifecycle::kPaused;
      break;
    case Control::kTakeOver:
      view.lifecycle = Lifecycle::kUserInControl;
      break;
    case Control::kResume:
      view.lifecycle = Lifecycle::kRunning;
      break;
  }
  view.allowed_controls = DefaultControlsForLifecycle(view.lifecycle);

  NormalizeView(view);
  NotifyTaskUpdated(view);
}

void FakeActorTaskUiModel::ApplyUserResponse(TaskUiId id,
                                             UserResponse response) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = tasks_.find(id);
  if (it == tasks_.end() || it->second.lifecycle != Lifecycle::kNeedsUser ||
      !it->second.user_request.has_value() ||
      !IsValidUserResponse(*it->second.user_request, response)) {
    return;
  }
  // Transition back to `kRunning` for all valid actions (including `kDismiss`)
  // to mirror a task resuming after receiving the user's decision.
  TaskView& view = it->second;
  view.lifecycle = Lifecycle::kRunning;
  view.allowed_controls = DefaultControlsForLifecycle(view.lifecycle);
  NormalizeView(view);
  NotifyTaskUpdated(view);
}

void FakeActorTaskUiModel::NormalizeView(TaskView& view) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (view.lifecycle != Lifecycle::kNeedsUser) {
    view.user_request.reset();
  } else if (view.user_request.has_value()) {
    if (view.user_request->id.is_null()) {
      if (IsAnswerableUserRequest(*view.user_request)) {
        view.user_request->id =
            UserRequestId::FromUnsafeValue(next_user_request_id_++);
      }
    } else {
      CHECK_LT(view.user_request->id.value(),
               std::numeric_limits<uint32_t>::max());
      next_user_request_id_ =
          std::max(next_user_request_id_, view.user_request->id.value() + 1);
    }
  }
}

void FakeActorTaskUiModel::NotifyTaskUpdated(TaskView snapshot) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  observers_.Notify(&Observer::OnTaskUpdated, snapshot);
}

}  // namespace actor
