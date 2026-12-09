// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_SERVICE_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_SERVICE_H_

#import <map>
#import <memory>
#import <optional>
#import <string>
#import <variant>
#import <vector>

#import "base/callback_list.h"
#import "base/containers/circular_deque.h"
#import "base/functional/callback.h"
#import "base/location.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/sequence_checker.h"
#import "components/keyed_service/core/keyed_service.h"
#import "components/optimization_guide/proto/features/actions_data.pb.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"
#import "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#import "url/origin.h"

@class PostedObserverList<ObserverType>;
@protocol ActorTaskInterventionDelegate;
@protocol ActorTaskLifecycleObserver;
@protocol ActorTaskUpdatesObserver;
class ProfileIOS;

namespace web {
class WebState;
}

namespace actor {

class ActorTask;
class ActorTaskBackgroundWorker;
class ActorToolRequest;
class ActorToolFactory;
class AggregatedJournal;
class ProfileContextResolver;
struct ActorTaskOptions;

// Service responsible for handling Actor requests. The normal flow is to
// `CreateTask` and reuse this ID for an entire Actor task (journey).
// `PerformActions` can be called multiple times on the same task sequentially.
// Must be created and used on a single sequence. Observers passed to
// `Add*Observer()` must not be nil, `Remove*Observer()` ignores nil.
//
// Ordering model. Callers observe a single timeline, and may call any method
// from anywhere on the service's sequence, including from observer and
// delegate callbacks:
// - Commands (`PerformActions`, `PauseTask`, `ResumeTask`, `InterruptTask`)
//   are enqueued per task and return immediately. They run in call order,
//   each as its own task, so task logic never runs on the caller's stack.
// - `StopTask` and `StopTaskControllingWebState` preempt queued commands:
//   they synchronously mark matching tasks stopping (dropping queued
//   pause/resume, cancelling queued requests with `kTaskWentAway`, hiding them
//   from active-task getters, and ignoring new registrations while still
//   allowing teardown clearing), then asynchronously stop them.
// - Task setup (`CreateTask`, `AddControlledWebState`) applies immediately, so
//   that the task is usable as soon as the call returns.
// - Replies and notifications are posted, in the order of the effects that
//   produced them. Replies run at most once, and pending commands, replies,
//   and notifications are dropped on `Shutdown()`. Callers holding state keyed
//   on a pending reply must release it in their own teardown, which always
//   precedes `Shutdown()`.
// - Registrations (observers and the intervention delegate, and the navigation
//   confirmation callback) apply immediately:
//   an observer receives a notification if and only if it was posted after
//   the observer is added and is delivered before it is removed.
// - Getters return the state applied so far: commands still queued are not
//   reflected yet, and notifications not delivered yet may be behind. Prefer
//   replies and notifications over polling getters.
// - A stopped task leaves the active set immediately and is destroyed from a
//   posted task, since it may still be on the call stack.
class ActorService : public KeyedService {
 public:
  explicit ActorService(ProfileIOS* profile);
  ~ActorService() override;

  // KeyedService:
  void Shutdown() override;

  // Creates a new task configured with `options`. Fails closed (returning a
  // null task ID) if `options.policy_checker` is null or disallows web
  // actuation.
  ActorTaskId CreateTask(ActorTaskOptions options);

  // Enqueues `actions` for the active task identified by `task_id` with
  // `task_update` (a short blurb telling the user what the Actor is currently
  // doing in plain language). Grants `added_writable_mainframe_origins` as
  // non-user-confirmed allowed mainframe navigation origins for the task before
  // executing `actions`.
  //
  // `actions` are validated and executed sequentially. If any action fails
  // validation or execution, the sequence is aborted immediately, and
  // subsequent actions will not be run.
  //
  // `callback` runs exactly once, asynchronously, unless the service is shut
  // down first. It runs with the action results and, even if an action failed,
  // an observation of the task's first live controlled WebState, if any.
  // Instead, it runs with a single result and no observation:
  // - `kTaskWentAway` if the task is not active or stops before the reply.
  // - `kActionsBlockedByEnterprisePolicy` if web actuation is blocked by
  //   enterprise policy.
  // - `kExecutionEngineExistingAction` if a previous request, including its
  //   tab observation, is pending. The request's target WebStates and
  //   `added_writable_mainframe_origins` are then not added to the task.
  // If the user paused the task since the last reply, it instead runs once the
  // task resumes, with a single `kTaskPaused` result and a fresh observation;
  // actions not yet run are skipped.
  void PerformActions(
      ActorTaskId task_id,
      std::vector<optimization_guide::proto::Action> actions,
      std::string task_update,
      absl::flat_hash_set<url::Origin> added_writable_mainframe_origins,
      PerformActionsCallback callback);

  // Enqueues a pause of a task from outside the actuation requests (e.g. by the
  // user, or when the background task expires): in-progress actions and
  // observations are cancelled and the task transitions to `kPausedByUser`. The
  // reply to the pending or next request waits until `ResumeTask()` or
  // `StopTask()`.
  void PauseTask(ActorTaskId task_id);

  // Enqueues a resume of a task paused by `PauseTask()`. The held request, if
  // any, is answered with a fresh observation and `kTaskPaused` for
  // `PerformActions()` or `kPausedAndResumed` for `InterruptTask()`.
  void ResumeTask(ActorTaskId task_id);

  // Sets the intervention delegate for UI interaction on the given task.
  void SetTaskInterventionDelegate(ActorTaskId task_id,
                                   id<ActorTaskInterventionDelegate> delegate);

  // Registers the safety-check callback for an active task's out-of-turn
  // navigations. Confined to the ActorService sequence. Safely does nothing if
  // the task has already ended.
  void SetNavigationConfirmationCallback(
      ActorTaskId task_id,
      NavigationConfirmationCallback callback);

  // Enqueues the interrupt described by `request`. `callback` runs at most
  // once, asynchronously and never after `Shutdown()`: with the user's answer
  // and an observation of the task's tab, `kTaskRejected` if the task cannot
  // take the interrupt, `kTaskWentAway` if the task does not exist or stops
  // first, or the intervention delegate's error. If the user paused the task
  // since the last reply, even after answering, the answer is
  // `kPausedAndResumed` once the task resumes. When `callback` runs with an
  // answer or a delegate error, the task has resumed.
  void InterruptTask(ActorTaskId task_id,
                     InterruptRequest request,
                     InterventionResultCallback<InterruptTaskResult> callback);

  // Stops `task_id`, preempting queued commands: synchronously marks it
  // stopping and cancels queued commands, then asynchronously stops the task.
  // Dropped on `Shutdown()` without a stop notification. `callback` runs
  // asynchronously after the task has stopped and been destroyed (or on the
  // next turn if the task is already gone), and is destroyed without running if
  // the service shuts down first.
  // TODO(crbug.com/593608788): Remove `callback` once `CreateTask()` is
  // enqueued.
  void StopTask(ActorTaskId task_id,
                ActorTaskStoppedReason reason,
                base::OnceClosure callback = {});

  // Stops, with `reason`, the active task controlling `web_state`, preempting
  // queued commands. The task is resolved immediately, so `web_state` may be
  // destroyed before the stop runs. No-op if `web_state` is null or if no
  // active task controls it.
  void StopTaskControllingWebState(web::WebState* web_state,
                                   ActorTaskStoppedReason reason);

  // Returns the aggregated journal for this service.
  AggregatedJournal* GetJournal() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return journal_.get();
  }

  // Registers `observer` for updates of the task identified by `task_id` only.
  // Returns false if `task_id` is unknown or already stopping.
  bool AddTaskUpdatesObserver(ActorTaskId task_id,
                              id<ActorTaskUpdatesObserver> observer);

  // Removes `observer` from the task identified by `task_id`.
  void RemoveTaskUpdatesObserver(ActorTaskId task_id,
                                 id<ActorTaskUpdatesObserver> observer);

  // Registers the `observer` for task lifecycle events.
  // Events are posted, never delivered synchronously, and `observer` receives
  // those posted after this call until it is removed or the service shuts down.
  void AddTaskLifecycleObserver(id<ActorTaskLifecycleObserver> observer);

  // Removes a registered task lifecycle observer. Pending events are not
  // delivered to `observer`.
  void RemoveTaskLifecycleObserver(id<ActorTaskLifecycleObserver> observer);

  // Returns the execution state of the most recently created active (not
  // stopping) task, or `std::nullopt` if there are no active tasks.
  std::optional<ActorTaskState> GetActiveTaskState() const;

  // Adds a WebState to the set of controlled WebStates for the given task.
  void AddControlledWebState(ActorTaskId task_id, web::WebState* web_state);

  // Returns a weak pointer to the background worker of each active task.
  std::vector<base::WeakPtr<ActorTaskBackgroundWorker>>
  GetWeakTaskBackgroundWorkers();

  // Returns a weak pointer to this service instance, which is null after
  // `Shutdown()`.
  base::WeakPtr<ActorService> GetWeakPtr() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return weak_this_;
  }

 private:
  friend class ActorServiceTest;

  // Status passed to reply-bearing commands so cancelled entries can answer
  // callers with `kTaskWentAway` without executing.
  enum class CommandStatus {
    kActive,
    kCancelled,
  };

  // Controls whether `FindTask()` includes tasks already marked stopping.
  enum class TaskFilter {
    kActiveOnly,
    kIncludeStopping,
  };

  using ReplyCommand = base::OnceCallback<void(CommandStatus)>;
  using QueuedCommand = std::variant<base::OnceClosure, ReplyCommand>;

  // Holds a task alongside its per-task FIFO command queue and stopping state.
  class TaskEntry {
   public:
    explicit TaskEntry(std::unique_ptr<ActorTask> task);
    TaskEntry(TaskEntry&&) noexcept;
    TaskEntry& operator=(TaskEntry&&);
    ~TaskEntry();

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

  // Actor tool factory.
  std::unique_ptr<ActorToolFactory> tool_factory_;

  // Resolves profile-scoped services and browser state for tasks.
  std::unique_ptr<ProfileContextResolver> profile_context_resolver_;

  // Journal used for logging task tools, state transitions, and results.
  std::unique_ptr<AggregatedJournal> journal_;

  // Per-task subscriptions to enterprise policy actuation-capability updates.
  std::map<ActorTaskId, base::CallbackListSubscription>
      task_policy_subscriptions_;

  // Map of active tasks, keyed by their task ID.
  std::map<ActorTaskId, TaskEntry> active_tasks_;

  // Stopped tasks awaiting asynchronous destruction.
  std::map<ActorTaskId, TaskEntry> pending_delete_tasks_;

  // Observers notified of task start and stop, held weakly.
  __strong PostedObserverList<id<ActorTaskLifecycleObserver>>*
      lifecycle_observers_;

  // Enqueues an active-only command (e.g. `PauseTask`, `ResumeTask`) for
  // `task_id`. Dropped immediately if `task_id` is unknown or already stopping.
  void EnqueueActiveCommand(
      ActorTaskId task_id,
      base::OnceClosure command,
      const base::Location& location = base::Location::Current());

  // Enqueues a reply-bearing command for `task_id`. Posts a cancelled reply
  // immediately if unknown, or queues it behind earlier replies if stopping.
  void EnqueueReplyCommand(
      ActorTaskId task_id,
      ReplyCommand command,
      const base::Location& location = base::Location::Current());

  // Posts `RunNextCommand()` for `task_id`.
  void PostRunNextCommand(ActorTaskId task_id, const base::Location& location);

  // Executes the next queued command for `task_id`, if the task is still active
  // and not stopping.
  void RunNextCommand(ActorTaskId task_id);

  // Posts `reply`, a caller's callback bound to its result, so that callers
  // are never re-entered from within the service. Bound to `weak_this_`, so
  // replies still pending at `Shutdown()`, or posted after it, never run.
  void PostReply(base::OnceClosure reply,
                 const base::Location& location = base::Location::Current());

  // Runs a reply posted by `PostReply`.
  void RunReply(base::OnceClosure reply);

  // Command implementations of the public methods of the same name.
  void DoPerformActions(
      ActorTaskId task_id,
      std::vector<optimization_guide::proto::Action> actions,
      std::string task_update,
      const absl::flat_hash_set<url::Origin>& added_writable_mainframe_origins,
      PerformActionsCallback callback,
      CommandStatus status);
  void DoInterruptTask(ActorTaskId task_id,
                       InterruptRequest request,
                       InterventionResultCallback<InterruptTaskResult> callback,
                       CommandStatus status);
  void DoPauseTask(ActorTaskId task_id);
  void DoResumeTask(ActorTaskId task_id);
  void DoStopTask(ActorTaskId task_id,
                  ActorTaskStoppedReason reason,
                  base::OnceClosure callback);

  // Synchronously marks `entry` stopping, cancels its queued commands, and
  // posts `DoStopTask`. If `entry` is already stopping, chains `callback` (if
  // any) to run after the pending stop.
  void CancelAndStopTask(ActorTaskId task_id,
                         TaskEntry& entry,
                         ActorTaskStoppedReason reason,
                         base::OnceClosure callback);

  // Delivers `result` from an `ActorTask` operation to `callback`, overriding
  // the result with `kTaskWentAway` if the task stopped after posting the
  // reply.
  template <typename ResultT>
  void DeliverTaskReply(ActorTaskId task_id,
                        base::OnceCallback<void(ResultT)> callback,
                        ResultT result);

  // Returns whether `Shutdown()` ran.
  bool IsShutDown() const { return !weak_this_; }

  // Returns the task identified by `task_id`, or nullptr if not found (or if
  // stopping and `filter` is `kActiveOnly`).
  ActorTask* FindTask(ActorTaskId task_id,
                      TaskFilter filter = TaskFilter::kActiveOnly);

  // Posts the lifecycle stop of `task` to lifecycle observers.
  void NotifyTaskStopped(const ActorTask& task);

  // Removes the stopped task from `active_tasks_`, notifies lifecycle
  // observers, and schedules its destruction.
  void OnTaskStopped(ActorTaskId task_id);

  // Destroys the stopped task for `task_id`.
  void FinishStoppedTask(ActorTaskId task_id);

  // Resolves target WebStates from ActorToolRequests and registers them in the
  // task's controlled WebStates.
  void AddControlledWebStates(
      ActorTask* task,
      const std::vector<std::unique_ptr<ActorToolRequest>>& actions);

  // Stops `task_id` when its enterprise policy checker disables web actuation.
  void OnTaskCanActOnWebChanged(ActorTaskId task_id, bool can_act_on_web);

  // Ensures the service is only used on the sequence it was created on.
  SEQUENCE_CHECKER(sequence_checker_);

  // Generator for unique task IDs.
  ActorTaskId::Generator next_task_id_;

  // Copied by every bind of this service's deferred work (commands, replies
  // and completions) and by `GetWeakPtr()`. Invalidated in `Shutdown()`, and
  // copies of an invalidated `WeakPtr` stay invalid, so no work bound before or
  // after `Shutdown()` runs afterwards. Do not call
  // `weak_ptr_factory_.GetWeakPtr()`; copy `weak_this_` instead.
  base::WeakPtr<ActorService> weak_this_;

  // Doomed in `Shutdown()`, after which `weak_ptr_factory_.GetWeakPtr()`
  // DCHECKs, hence `weak_this_`.
  base::WeakPtrFactory<ActorService> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_SERVICE_H_
