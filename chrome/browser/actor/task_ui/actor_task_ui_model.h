// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TASK_UI_ACTOR_TASK_UI_MODEL_H_
#define CHROME_BROWSER_ACTOR_TASK_UI_ACTOR_TASK_UI_MODEL_H_

#include <optional>
#include <string>
#include <vector>

#include "base/containers/enum_set.h"
#include "base/observer_list_types.h"
#include "base/time/time.h"
#include "base/types/id_type.h"
#include "chrome/browser/actor/actor_user_request.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/task_id.h"

namespace actor {

// One per-profile view of the actor tasks that run through browser actuation,
// for the UI surfaces that show them: a side panel, an entry point,
// notifications, and later a task list. Every surface reads tasks through this
// interface instead of reading actor or transport internals, so the surfaces
// don't depend on each other or on where a task came from.
//
// The model combines what the browser knows about a task: its actor task, if
// one runs on this device, and the events its caller receives (progress, a
// request to the user, the outcome). It holds no surface-specific state.
// Controls act on the task itself, so they keep working when a surface is
// closed.
//
// Unlike `ui::ActorUiStateManager` (chrome/browser/actor/ui/), which drives
// the in-tab UI for actor tasks running on this device, such as the tab
// indicator, the overlay, and the handoff button, this model serves surfaces
// outside the tab, such as a side panel, an entry point, and notifications.
//
// Lives on the UI thread.
class ActorTaskUiModel {
 public:
  // Identifies a task in this model. Stable for the task's lifetime, including
  // before an actor task exists for it and after the actor task is gone.
  using TaskUiId = base::IdType32<class TaskUiIdTag>;

  // Where a task is in its life, as the UI presents it. Finer-grained actor
  // states (acting, reflecting) collapse into kRunning.
  enum class Lifecycle {
    // Requested, but no actions have run yet.
    kStarting,
    // The task is running.
    kRunning,
    // The user paused the task without taking control of its page. The task
    // waits until resumed.
    kPaused,
    // The task is waiting on the user, for example for a confirmation, a
    // reply, or an action on the page. See `TaskView::user_request`.
    kNeedsUser,
    // The user took control of the task's page. The task waits until the user
    // hands control back.
    kUserInControl,
    // Terminal states.
    kSucceeded,
    kFailed,
    kCancelled,
  };

  // The controls a surface can offer for a task. See
  // `TaskView::allowed_controls`.
  enum class Control {
    kStop,
    kPause,
    kTakeOver,
    kResume,
    kMinValue = kStop,
    kMaxValue = kResume,
  };
  using Controls =
      base::EnumSet<Control, Control::kMinValue, Control::kMaxValue>;

  // A line of the task's worklog: what the task is doing or just did.
  struct WorklogEntry {
    // When the task reported this entry.
    base::Time time;
    // What the task reported, ready to show.
    std::string text;

    friend bool operator==(const WorklogEntry&, const WorklogEntry&) = default;
  };

  // A snapshot of one task. Surfaces render it as is; they don't keep it.
  struct TaskView {
    TaskView();
    TaskView(const TaskView&);
    TaskView& operator=(const TaskView&);
    TaskView(TaskView&&) noexcept;
    TaskView& operator=(TaskView&&) noexcept;
    ~TaskView();

    // Identifies this task in the model.
    TaskUiId id;
    // Identifies who started the task, so surfaces can show its name and
    // icon: one of the client IDs in `ActorTaskClientUiConfig`, or empty when
    // Chrome doesn't know who started the task.
    std::string caller_id;
    // The actor task that acts for this task on this device, if there is one.
    std::optional<TaskId> actor_task_id;
    // The server-side task ID, when the task came from the server.
    std::optional<std::string> server_task_id;
    // What the task is doing, for example "Book a flight", ready to show.
    // Empty when the caller gave no title. Doesn't change for the task's
    // lifetime.
    std::string title;

    // Where the task is in its life.
    Lifecycle lifecycle = Lifecycle::kStarting;
    // A caller-defined step, for example "filling in the form", that a
    // surface maps to its own copy. Unset when the caller defines no steps.
    std::optional<std::string> phase;
    // Set only while `lifecycle` is `Lifecycle::kNeedsUser`. May be
    // `std::nullopt` while `lifecycle` is still `Lifecycle::kNeedsUser` after
    // an inline prompt has been answered or cleared and the task is waiting to
    // uninterrupt; surfaces should hide prompt cards in that gap.
    std::optional<UserRequest> user_request;
    // A caller-defined outcome code, set once the task ends, for surfaces
    // that show more than success or failure.
    std::optional<std::string> outcome_code;
    // Oldest first. Surfaces decide how many entries to show.
    std::vector<WorklogEntry> worklog;

    // The surface the task most recently acted in on this device: a tab, or a
    // headless page that isn't in any tab (`GetTabHandle()` is then null). Kept
    // after the task ends. Null when the task has no surface on this device.
    // `Get()` is null once the surface is destroyed. After a tab closes,
    // `GetTabHandle()` still returns its handle until the current posted task
    // finishes.
    ActorSurfaceHandle actor_surface_handle;

    // When the task was requested.
    base::Time start_time;

    // Which controls the task allows right now, given its lifecycle, its
    // state, such as whether its page is in a tab, and the controls its client
    // permits in `ActorTaskClientUiConfig`. Surfaces offer only these. Empty
    // when none apply.
    Controls allowed_controls;

    friend bool operator==(const TaskView&, const TaskView&) = default;
  };

  class Observer : public base::CheckedObserver {
   public:
    // Called when the model starts listing `task`, and whenever any field of
    // `task` changes after that, including a new worklog entry. Even when no
    // `TaskView` field changes, the model calls `OnTaskUpdated()` when the
    // surface behind `task.actor_surface_handle` is destroyed, or when the
    // task's surfaces change before the task ends (except moving out of a tab).
    virtual void OnTaskUpdated(const TaskView& task) {}
    // The model no longer lists the task.
    virtual void OnTaskRemoved(TaskUiId id) {}
  };

  virtual ~ActorTaskUiModel() = default;

  // Running and finished tasks, most recently started first.
  virtual std::vector<TaskView> GetTasks() const = 0;
  virtual std::optional<TaskView> GetTask(TaskUiId id) const = 0;

  virtual void AddObserver(Observer* observer) = 0;
  virtual void RemoveObserver(Observer* observer) = 0;

  // Controls. Each one acts on the task, not on a surface, and does nothing
  // unless `TaskView::allowed_controls` contains it. The result arrives
  // asynchronously, as a lifecycle change through `Observer::OnTaskUpdated()`.

  // Ends the task as cancelled.
  virtual void Stop(TaskUiId id) = 0;
  // Pauses the task without giving the user its page. The task waits until
  // `Resume()`.
  virtual void Pause(TaskUiId id) = 0;
  // Gives the user control of the task's page, selects its tab, and brings its
  // window to the front. For a headless task, only a surface the actor layer
  // owns can be moved into a tab; otherwise the caller decides how to show the
  // page.
  virtual void TakeOver(TaskUiId id) = 0;
  // Hands control back to the task after `kPaused`, `kNeedsUser`, or
  // `kUserInControl`.
  virtual void Resume(TaskUiId id) = 0;

  // Selects the task's acting tab and brings its window to the front, without
  // pausing or taking over the task. For a live headless task, promotes the
  // headless surface into a browser tab first. Works for finished tasks while
  // their tab is still open. Does nothing when the task is unknown, has no live
  // surface, has no window available for promotion, or its tab is not in a
  // window's tab list.
  virtual void FocusTab(TaskUiId id) = 0;

  // Submits the user's answer to the active `TaskView::user_request` for `id`.
  // Does nothing when `id` is unknown, the task is not in `kNeedsUser`, there
  // is no active `user_request`, or `IsValidUserResponse()` returns false. Any
  // resulting state change arrives asynchronously through
  // `Observer::OnTaskUpdated()`.
  virtual void AnswerUserRequest(TaskUiId id, UserResponse response) = 0;
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TASK_UI_ACTOR_TASK_UI_MODEL_H_
