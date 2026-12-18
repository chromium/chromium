// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_TASK_ENTRY_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_TASK_ENTRY_H_

#import <memory>
#import <optional>
#import <variant>
#import <vector>

#import "base/containers/circular_deque.h"
#import "base/functional/callback.h"
#import "base/memory/weak_ptr.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_options.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"
#import "ios/web/public/web_state_id.h"

@protocol ActorTaskInterventionDelegate;
@protocol ActorTaskUpdatesObserver;

namespace web {
class WebState;
}

namespace actor {

class ActorTask;

// Holds an `ActorTask` (or its pending creation state) alongside its per-task
// FIFO command queue and lifecycle state.
class ActorTaskEntry {
 public:
  // Status passed to reply-bearing commands so cancelled entries can answer
  // callers with `kTaskWentAway` without executing.
  enum class CommandStatus {
    kActive,
    kCancelled,
  };

  using ReplyCommand = base::OnceCallback<void(CommandStatus)>;

  // Creates an entry for a task whose creation is still queued.
  ActorTaskEntry(ActorTaskOptions options, CreateTaskCallback on_created);
  // Creates an already-active entry.
  explicit ActorTaskEntry(std::unique_ptr<ActorTask> task);
  ActorTaskEntry(ActorTaskEntry&&) noexcept;
  ActorTaskEntry& operator=(ActorTaskEntry&&);
  ~ActorTaskEntry();

  ActorTask* task() { return task_.get(); }
  const ActorTask* task() const { return task_.get(); }
  bool is_creating() const { return state_ == State::kCreating; }
  bool is_active() const { return state_ == State::kActive; }
  bool is_stopping() const { return state_ == State::kStopping; }

  // Moves out the queued creation options when creation runs.
  ActorTaskOptions TakeCreateOptions();

  // Moves out the queued initial WebState, if one was provided, when creation
  // runs. A populated null `WeakPtr` means it was destroyed while queued.
  std::optional<base::WeakPtr<web::WebState>> TakeInitialWebState();

  // Moves out the creation callback before activation or cancellation.
  CreateTaskCallback TakeCreateCallback();

  // Transitions from `kCreating` to `kActive` (via `kActivating` while
  // attaching a non-null `initial_web_state`), transfers pending delegates,
  // registers surviving buffered observers unless stopped synchronously, and
  // returns the number of buffered commands ready to drain.
  size_t Activate(std::unique_ptr<ActorTask> task,
                  web::WebState* initial_web_state);

  // Sets or clears the intervention delegate, buffering while creating and
  // allowing only clearing while stopping.
  void SetInterventionDelegate(id<ActorTaskInterventionDelegate> delegate);

  // Sets or clears the navigation confirmation callback, buffering while
  // creating and allowing only clearing while stopping.
  void SetNavigationConfirmationCallback(
      NavigationConfirmationCallback callback);

  // Registers `observer` (buffering while creating or activating). Returns
  // false if stopping.
  bool AddObserver(id<ActorTaskUpdatesObserver> observer);

  // Stops `observer` from receiving further updates or attaching on
  // `Activate()`, ignoring nil.
  void RemoveObserver(id<ActorTaskUpdatesObserver> observer);

  // Records a queued `AddControlledWebState()` target until it runs or stops.
  void AddPendingControlledWebState(web::WebState* web_state);

  // Removes one queued `AddControlledWebState()` target once it runs.
  void RemovePendingControlledWebState(web::WebStateID web_state_id);

  // Returns whether this non-stopping entry currently controls `web_state`, has
  // it as its pending `initial_web_state`, or has a queued
  // `AddControlledWebState()` for it.
  bool ControlsOrWillControlWebState(web::WebState* web_state) const;

  // Enqueues a command if not stopping (buffering while creating or
  // activating); returns whether `RunNextCommand()` should be scheduled right
  // away (only when `is_active()`).
  bool EnqueueActive(base::OnceClosure command);

  // Enqueues a reply-bearing command (buffering while creating or activating,
  // or storing it as cancelled if stopping). Returns whether `RunNextCommand()`
  // should be scheduled right away (only when `is_active()`).
  bool EnqueueReply(ReplyCommand command);

  // Pops and runs the next queued command if `is_active()`. Requires a
  // non-empty queue when active.
  void RunNextCommand();

  // Marks the entry stopping, dropping pending creation state, pending WebState
  // targets, and queued non-reply commands, and storing reply-bearing ones as
  // cancelled. Returns true on the first call.
  bool MarkStopping();

  // Returns all cancelled reply commands in FIFO order. Requires
  // `MarkStopping()` to have been called.
  base::circular_deque<ReplyCommand> TakeCancelledReplies();

 private:
  // Unidirectional lifecycle state of an `ActorTaskEntry`:
  // `kCreating` -> (`kActivating` ->) `kActive` -> `kStopping`, or
  // `kCreating` / `kActivating` -> `kStopping` if creation fails or is stopped
  // first.
  enum class State {
    // Task creation is still queued; `pending_creation_` is populated, `task_`
    // is null, and commands/registrations are buffered.
    kCreating,
    // `task_` is live with delegates transferred and `pending_creation_` is
    // empty while `initial_web_state` attaches synchronously inside
    // `Activate()`; `pending_observers_` and commands stay buffered.
    kActivating,
    // `task_` is live, `pending_creation_` and `pending_observers_` are empty,
    // and commands drain in FIFO order.
    kActive,
    // Marked stopping; `pending_creation_` and `pending_observers_` are empty,
    // and queued reply commands are stored as cancelled.
    kStopping,
  };

  // Creation parameters and delegates buffered while `kCreating`.
  struct PendingCreation {
    PendingCreation(ActorTaskOptions options, CreateTaskCallback on_created);
    PendingCreation(PendingCreation&&) noexcept;
    PendingCreation& operator=(PendingCreation&&) noexcept;
    ~PendingCreation();

    // Task creation parameters; moved out and reset by `TakeCreateOptions()`.
    // `initial_web_state` is cleared on construction and tracked below.
    std::optional<ActorTaskOptions> options;
    // Initial WebState captured as a `WeakPtr` when provided, keeping queued
    // destruction distinct from omission; reset by `TakeInitialWebState()`.
    std::optional<base::WeakPtr<web::WebState>> initial_web_state;
    // Optional completion callback moved out before activation or cancellation.
    CreateTaskCallback on_created;
    // Non-owning intervention delegate attached once `Activate()` runs.
    __weak id<ActorTaskInterventionDelegate> intervention_delegate = nil;
    // Navigation confirmation callback attached once `Activate()` runs.
    NavigationConfirmationCallback navigation_confirmation_callback;
  };

  using QueuedCommand = std::variant<base::OnceClosure, ReplyCommand>;

  // Current lifecycle state of this entry.
  State state_;
  // Owned task once activating or active; null while `kCreating`.
  std::unique_ptr<ActorTask> task_;
  // Populated only while `kCreating`; moved out on `Activate()` or cleared on
  // `MarkStopping()`.
  std::optional<PendingCreation> pending_creation_;
  // Non-owning task update observers buffered while `kCreating` or
  // `kActivating`.
  std::vector<__weak id<ActorTaskUpdatesObserver>> pending_observers_;
  // WebState IDs with queued `AddControlledWebState()` commands not yet run.
  std::vector<web::WebStateID> pending_controlled_web_states_;
  // FIFO queue of commands waiting to run (or buffered until `Activate()`).
  base::circular_deque<QueuedCommand> pending_commands_;
  // FIFO queue of reply-bearing commands cancelled by `MarkStopping()` or
  // enqueued while stopping; drained on `TakeCancelledReplies()`.
  base::circular_deque<ReplyCommand> cancelled_replies_;
};

}  // namespace actor

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_TASK_ENTRY_H_
