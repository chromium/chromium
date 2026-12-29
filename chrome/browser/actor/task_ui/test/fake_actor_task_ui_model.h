// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TASK_UI_TEST_FAKE_ACTOR_TASK_UI_MODEL_H_
#define CHROME_BROWSER_ACTOR_TASK_UI_TEST_FAKE_ACTOR_TASK_UI_MODEL_H_

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/sequence_checker.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "chrome/browser/actor/actor_user_request.h"
#include "chrome/browser/actor/task_ui/actor_task_ui_model.h"

namespace actor {

// A fake `ActorTaskUiModel` for UI development and tests that needs no backend
// server and no live actor task.
//
// Tests drive it directly through `AddTask()`, `UpdateTask()`,
// `AppendWorklog()`, `SetLifecycle()`, `SetUserRequest()`, and `RemoveTask()`,
// which update the stored `TaskView` and notify observers synchronously.
//
// Controls (`Stop()`, `Pause()`, `TakeOver()`, `Resume()`) always record their
// call count, check `TaskView::allowed_controls`, and deliver any resulting
// lifecycle transition asynchronously via `Observer::OnTaskUpdated()`.
//
// Observers may invoke async controls (`Stop()`, `Pause()`, `TakeOver()`,
// `Resume()`) or destroy this model inside an observer callback, but must not
// call synchronous mutators reentrantly (`base::ObserverList` defaults to
// non-reentrant iteration).
class FakeActorTaskUiModel : public ActorTaskUiModel {
 public:
  // Returns true for terminal lifecycles (`kSucceeded`, `kFailed`,
  // `kCancelled`).
  static bool IsTerminalLifecycle(Lifecycle lifecycle);

  // Returns the default allowed UI controls for `lifecycle`. Used by
  // `SetLifecycle()` and async control transitions; `AddTask()` does not fill
  // `allowed_controls` automatically.
  static Controls DefaultControlsForLifecycle(Lifecycle lifecycle);

  FakeActorTaskUiModel();
  ~FakeActorTaskUiModel() override;

  // ActorTaskUiModel:
  std::vector<TaskView> GetTasks() const override;
  std::optional<TaskView> GetTask(TaskUiId id) const override;
  void AddObserver(Observer* observer) override;
  void RemoveObserver(Observer* observer) override;
  void Stop(TaskUiId id) override;
  void Pause(TaskUiId id) override;
  void TakeOver(TaskUiId id) override;
  void Resume(TaskUiId id) override;
  void FocusTab(TaskUiId id) override;
  void AnswerUserRequest(TaskUiId id, UserResponse response) override;

  // Manual test mutators. Each one updates state, clears `user_request` unless
  // `lifecycle == Lifecycle::kNeedsUser`, and notifies observers synchronously.
  // All mutators other than `AddTask()` `CHECK` that the target task exists.

  // Adds `task`. Assigns a unique, non-reused `TaskUiId` if `task.id` is null
  // (`CHECK`s if an explicit ID is already live), defaults null `start_time`
  // to `base::Time::Now()` and null worklog timestamps to `task.start_time`,
  // auto-assigns a monotonic non-null `UserRequestId` for inline-answerable
  // requests when `lifecycle == kNeedsUser` with a null `user_request->id`
  // (leaving passive `kActOnPage` / `kOther` requests null unless explicitly
  // seeded, and advancing past explicit IDs),
  // and does not modify `allowed_controls`.
  TaskUiId AddTask(TaskView task);
  // Replaces the stored `TaskView` for `task.id`. Auto-assigns a monotonic
  // non-null `UserRequestId` for inline-answerable requests when
  // `lifecycle == kNeedsUser` with a null `user_request->id` (leaving passive
  // `kActOnPage` / `kOther` requests null unless explicitly seeded, and
  // advancing past explicit IDs).
  void UpdateTask(const TaskView& task);
  // Appends a worklog entry, defaulting `std::nullopt` `time` to
  // `base::Time::Now()`. Ignores empty `text` and terminal tasks.
  void AppendWorklog(TaskUiId id,
                     std::string text,
                     std::optional<base::Time> time = std::nullopt);
  // Transitions `id` to `lifecycle`, resets `allowed_controls` via
  // `DefaultControlsForLifecycle()`, and sets `outcome_code` if provided
  // (preserving any existing value otherwise).
  void SetLifecycle(TaskUiId id,
                    Lifecycle lifecycle,
                    std::optional<std::string> outcome_code = std::nullopt);
  // Transitions `id` to `Lifecycle::kNeedsUser` with `request` and
  // `allowed_controls`. Auto-assigns a monotonic non-null `UserRequestId` for
  // inline-answerable requests when `request.id` is null (leaving passive
  // `kActOnPage` / `kOther` requests null unless explicitly seeded), and
  // advances the generator past explicit non-null IDs so later auto-assigned
  // IDs never collide with them.
  void SetUserRequest(TaskUiId id,
                      UserRequest request,
                      Controls allowed_controls);
  void RemoveTask(TaskUiId id);

  // Inspection helpers for tests. Call counts and `answered_user_requests()`
  // record every invocation for `id`, even if the action was disallowed or
  // failed validation.
  int stop_call_count(TaskUiId id) const;
  int pause_call_count(TaskUiId id) const;
  int take_over_call_count(TaskUiId id) const;
  int resume_call_count(TaskUiId id) const;
  int focus_tab_call_count(TaskUiId id) const;
  const std::vector<UserResponse>& answered_user_requests(TaskUiId id) const;

 private:
  // Per-task invocation counts for control and navigation methods, kept for
  // test inspection even after a task is removed.
  struct ControlCounts {
    int stop = 0;
    int pause = 0;
    int take_over = 0;
    int resume = 0;
    int focus_tab = 0;
  };

  void ScheduleControl(TaskUiId id, Control control);
  void ApplyControl(TaskUiId id, Control control);
  void ApplyUserResponse(TaskUiId id, UserResponse response);
  // Clears `user_request` whenever `lifecycle != Lifecycle::kNeedsUser` to
  // match `ActorTaskUiModel::TaskView`'s invariant, and assigns a monotonic
  // non-null `UserRequest::id` for inline-answerable `kNeedsUser` requests
  // when `id` is null (leaving passive `kActOnPage` / `kOther` requests null
  // unless explicitly seeded).
  void NormalizeView(TaskView& view);
  // Takes `snapshot` by value so an observer destroying `this` cannot dangle a
  // reference into `tasks_`.
  void NotifyTaskUpdated(TaskView snapshot);

  SEQUENCE_CHECKER(sequence_checker_);

  TaskUiId::Generator id_generator_ GUARDED_BY_CONTEXT(sequence_checker_);
  uint32_t next_user_request_id_ GUARDED_BY_CONTEXT(sequence_checker_) = 1;
  // Every `TaskUiId` ever assigned or added, so auto-generated IDs never
  // collide with a previously removed task's `control_counts_` or in-flight
  // control callbacks.
  base::flat_set<TaskUiId> issued_ids_ GUARDED_BY_CONTEXT(sequence_checker_);
  std::map<TaskUiId, TaskView> tasks_ GUARDED_BY_CONTEXT(sequence_checker_);
  std::map<TaskUiId, ControlCounts> control_counts_
      GUARDED_BY_CONTEXT(sequence_checker_);
  std::map<TaskUiId, std::vector<UserResponse>> answered_user_requests_
      GUARDED_BY_CONTEXT(sequence_checker_);
  // Observers must stop observing before this model is destroyed, matching
  // `ActorTaskUiModelImpl`.
  base::ObserverList<Observer, /*check_empty=*/true> observers_
      GUARDED_BY_CONTEXT(sequence_checker_);

  base::WeakPtrFactory<FakeActorTaskUiModel> weak_factory_{this};
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TASK_UI_TEST_FAKE_ACTOR_TASK_UI_MODEL_H_
