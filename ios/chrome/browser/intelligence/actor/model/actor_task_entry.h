// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_TASK_ENTRY_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_TASK_ENTRY_H_

#import <memory>
#import <variant>

#import "base/containers/circular_deque.h"
#import "base/functional/callback.h"

namespace actor {

class ActorTask;

// Holds an `ActorTask` alongside its per-task FIFO command queue and stopping
// state.
class ActorTaskEntry {
 public:
  // Status passed to reply-bearing commands so cancelled entries can answer
  // callers with `kTaskWentAway` without executing.
  enum class CommandStatus {
    kActive,
    kCancelled,
  };

  using ReplyCommand = base::OnceCallback<void(CommandStatus)>;

  explicit ActorTaskEntry(std::unique_ptr<ActorTask> task);
  ActorTaskEntry(ActorTaskEntry&&) noexcept;
  ActorTaskEntry& operator=(ActorTaskEntry&&);
  ~ActorTaskEntry();

  ActorTask* task() { return task_.get(); }
  const ActorTask* task() const { return task_.get(); }
  bool is_stopping() const { return stopping_; }

  // Enqueues a command if not currently stopping; returns whether it was
  // enqueued.
  bool EnqueueActive(base::OnceClosure command);

  // Enqueues a reply-bearing command (or stores it as cancelled if currently
  // stopping). Returns whether `RunNextCommand()` should be scheduled.
  bool EnqueueReply(ReplyCommand command);

  // Pops and runs the next queued command; no-op if currently stopping.
  // Requires a non-empty queue otherwise.
  void RunNextCommand();

  // Marks the task stopping, dropping queued non-reply commands and storing
  // reply-bearing ones as cancelled. Returns true on the first call.
  bool MarkStopping();

  // Returns all cancelled reply commands in FIFO order. Requires
  // `MarkStopping()` to have been called.
  base::circular_deque<ReplyCommand> TakeCancelledReplies();

 private:
  using QueuedCommand = std::variant<base::OnceClosure, ReplyCommand>;

  // Owned task instance; never null while active.
  std::unique_ptr<ActorTask> task_;
  // Whether a stop has been requested for `task_`.
  bool stopping_ = false;
  // FIFO queue of commands awaiting execution while not stopping.
  base::circular_deque<QueuedCommand> pending_commands_;
  // FIFO queue of reply-bearing commands cancelled by `MarkStopping()` or
  // enqueued while stopping; drained on `TakeCancelledReplies()`.
  base::circular_deque<ReplyCommand> cancelled_replies_;
};

}  // namespace actor

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_TASK_ENTRY_H_
