// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_SERVICE_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_SERVICE_H_

#import <map>
#import <memory>
#import <optional>
#import <string>
#import <string_view>
#import <vector>

#import "base/callback_list.h"
#import "base/functional/callback.h"
#import "base/location.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/scoped_observation.h"
#import "base/sequence_checker.h"
#import "components/actor/public/mojom/actor_types.mojom-forward.h"
#import "components/keyed_service/core/keyed_service.h"
#import "components/optimization_guide/proto/features/actions_data.pb.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_task_entry.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"
#import "ios/chrome/browser/intelligence/actor/public/host_suffix.h"
#import "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#import "url/origin.h"

@class PostedObserverList<ObserverType>;
@protocol ActorTaskInterventionDelegate;
@protocol ActorTaskLifecycleObserver;
@protocol ActorTaskUpdatesObserver;
class ProfileIOS;

namespace web {
class WebState;
}  // namespace web

namespace actor {

class ActorTask;
class ActorTaskBackgroundWorker;
class ActorToolRequest;
class ActorToolFactory;
class AggregatedJournal;
class ProfileContextResolver;
struct ActorTaskOptions;
enum class TaskBackgroundStatus;

// Manages Actor task lifecycles and command dispatch on a single sequence.
// Any method may be called from anywhere on that sequence, including observer,
// delegate, and reply callbacks.
//
// Execution contract. Every method falls into one of five kinds:
//
// COMMANDS: async, FIFO per task, never run on the caller's stack.
//   `CreateTask`, `CreateActorWebState`, `PerformActions`, `InterruptTask`,
//   `PauseTask`, `ResumeTask`.
//   `CreateTask()` allocates the ID synchronously, so commands and wiring for
//   it may be issued immediately.
//
// STOPS: bypass the queue. Sync cancel, async teardown.
//   `StopTask` (also triggered for all tasks on primary account sign-out or
//   switch).
//   Synchronously cancel queued commands and hide the task from getters. Any
//   live task is stopped asynchronously, releasing its tabs and posting its
//   stop notification before any subsequent `CreateTask()` (and its start
//   notification) or command on another task runs.
//
// WIRING: sync, effective immediately (even on a just-created ID or during
// teardown).
//   `Add/Remove*Observer`, `SetTaskInterventionDelegate`,
//   `SetNavigationConfirmationCallback`.
//   Removed or cleared targets are never invoked again. `Add*Observer()`
//   rejects nil; `Remove*Observer()` ignores nil.
//
// PROFILE LIFECYCLE: sync, bypasses the command queue.
//   `OnProfileEnteredBackground`, `OnProfileEnteredForeground`.
//   Background entry may reload controlled tabs and notify their tasks before
//   returning. This does not wait for a grant of background execution time.
//
// GETTERS: sync, reflect only applied state (lag queued commands).
//   Don't poll. Sequence via commands, react via callbacks and observers.
//
// Replies and observer notifications: posted in causal order, run at most
// once, dropped on `Shutdown()`. Release reply-keyed state in your own
// teardown, which precedes `Shutdown()`.
//
// Tab ownership: a tab belongs to at most one task at a time (including while
// a stop is queued), until that task releases it (e.g. when
// `CreateActorWebState()` replaces an initiator tab or when `StopTask()`
// finishes running).
class ActorService : public KeyedService,
                     public signin::IdentityManager::Observer {
 public:
  ActorService(ProfileIOS* profile, signin::IdentityManager* identity_manager);
  ~ActorService() override;

  // KeyedService:
  void Shutdown() override;

  // signin::IdentityManager::Observer:
  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event_details) override;
  void OnIdentityManagerShutdown(
      signin::IdentityManager* identity_manager) override;

  // Allocates a task ID and enqueues task creation with `options`, failing
  // closed if `options.policy_checker` is null or disallows web actuation, or
  // if a non-null `options.initial_web_state` is destroyed, not in an allowed
  // browser for this profile, or already controlled by another task when
  // creation runs. `callback`, if non-null, runs once creation completes,
  // fails, or is stopped.
  ActorTaskId CreateTask(ActorTaskOptions options,
                         CreateTaskCallback callback = {});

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
  // - `kTabOwnedByAnotherTask` if another task controls one of the request's
  //   target WebStates. Target WebStates and
  //   `added_writable_mainframe_origins` are then not added to the task.
  // If the user paused the task since the last reply, it instead runs once the
  // task resumes, with a single `kTaskPaused` result and a fresh observation;
  // actions not yet run are skipped. A tool requesting direct user takeover
  // similarly holds the reply in `kPausedByActor` until the user returns
  // control and replies `kTaskPaused` with a fresh observation (or the tool's
  // fallback error if no supporting intervention delegate is available).
  // A sustained page mode reload during a batch preserves tool results queued
  // for or held by the engine and stops remaining work with `kFrameWentAway`.
  // The last action can succeed even if the reload loses page state. A reload
  // between operations skips the next non-empty batch with one `kFrameWentAway`
  // result, unless a pause notice takes precedence. An intervening observation
  // from an empty batch or an interrupt consumes the reload notice.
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

  // Registers the safety-check callback for a task's out-of-turn navigations.
  // Confined to the ActorService sequence. Safely does nothing if the task has
  // already ended.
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

  // Stops `task_id` with `reason`, preempting queued commands and pending
  // creation.
  void StopTask(ActorTaskId task_id, ActorTaskStoppedReason reason);

  // Returns the aggregated journal for this service.
  AggregatedJournal* GetJournal() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return journal_.get();
  }

  // Registers `observer` for updates of the task identified by `task_id` only.
  // Returns false if `task_id` is unknown or already stopping. When called
  // while creation is pending, returns true and attaches once creation
  // succeeds, or drops `observer` without notification if creation later fails
  // or is stopped.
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
  // creating or stopping) task, or `std::nullopt` if there are no active tasks.
  std::optional<ActorTaskState> GetActiveTaskState() const;

  // Enqueues inserting a new blank (`about:blank`) controlled WebState next to
  // `initiator_web_state` (in its tab group if any), activating it unless
  // `options.in_background`. When `options.replace_initiator` is true, releases
  // `initiator_web_state` from the task once the new WebState is controlled
  // (no-op if this task does not control it). Callers decide whether to reuse
  // an existing empty tab before calling this method.
  //
  // `callback` must be non-null and runs at most once, asynchronously and never
  // after `Shutdown()`, with the identifier of the new WebState, or with:
  // - `kTaskWentAway` if the task is not active or stops before the reply. A
  //   WebState inserted before the task stopped is left open.
  // No tab is changed when it runs with:
  // - `kActionsBlockedByEnterprisePolicy` if web actuation is blocked by
  //   enterprise policy.
  // - `kExecutionEngineExistingAction` if a previous request is pending.
  // - `kTaskPaused` if the user paused the task since the last reply: the
  //   next `PerformActions()` then skips its actions.
  // - `kNewTabCreationFailed` if `initiator_web_state` is null, was destroyed,
  //   or is not in a window the task is allowed to act in, or if the insertion
  //   failed.
  void CreateActorWebState(ActorTaskId task_id,
                           web::WebState* initiator_web_state,
                           CreateActorWebStateOptions options,
                           CreateActorWebStateCallback callback);

  // Returns a weak pointer to the background worker of each active task.
  std::vector<base::WeakPtr<ActorTaskBackgroundWorker>>
  GetWeakTaskBackgroundWorkers();

  // Notifies the service that the profile has no foreground scenes left.
  // A reload restarts any pending action or interrupt observation. The task
  // waits for loads it can already see, subject to the page-load timeout;
  // the observation may precede a delayed load or see an incomplete page.
  void OnProfileEnteredBackground();

  // Notifies the service that a scene of the profile reached the foreground.
  void OnProfileEnteredForeground();

  // Returns whether the profile currently has no foreground scene.
  bool IsProfileInBackgroundForTesting() const;

  // Returns a weak pointer to this service instance, which is null after
  // `Shutdown()`.
  base::WeakPtr<ActorService> GetWeakPtr() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return weak_this_;
  }

  // Returns the pre-approved sensitive sites stored on the active task
  // identified by `task_id`, or `std::nullopt` if `task_id` is not active.
  std::optional<std::vector<HostSuffix>>
  GetTaskPreapprovedSensitiveSitesForTesting(ActorTaskId task_id) const;

  // Exposes `GetTaskControllingWebState()` for tests.
  ActorTaskId GetTaskControllingWebStateForTesting(
      web::WebState* web_state) const;

 private:
  friend class ActorServiceTest;

  // Actor tool factory.
  std::unique_ptr<ActorToolFactory> tool_factory_;

  // Resolves profile-scoped services and browser state for tasks.
  std::unique_ptr<ProfileContextResolver> profile_context_resolver_;

  // Journal used for logging task tools, state transitions, and results.
  std::unique_ptr<AggregatedJournal> journal_;

  // Per-task subscriptions to enterprise policy actuation-capability updates.
  std::map<ActorTaskId, base::CallbackListSubscription>
      task_policy_subscriptions_;

  // Observes primary account changes to stop tasks of a previous account.
  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      identity_manager_observation_{this};

  // Task entries (creating, active, and stopping), keyed by task ID.
  std::map<ActorTaskId, ActorTaskEntry> tasks_;

  // Stopped tasks awaiting asynchronous destruction.
  std::map<ActorTaskId, ActorTaskEntry> pending_delete_tasks_;

  // Observers notified of task start and stop, held weakly.
  __strong PostedObserverList<id<ActorTaskLifecycleObserver>>*
      lifecycle_observers_;

  // Whether the profile has no foreground scenes. Even an empty profile
  // consumes the transition; tasks activated later wait for the next one.
  bool profile_in_background_ = false;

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
      ActorTaskEntry::ReplyCommand command,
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
  void DoCreateTask(ActorTaskId task_id);
  void DoPerformActions(
      ActorTaskId task_id,
      std::vector<optimization_guide::proto::Action> actions,
      std::string task_update,
      const absl::flat_hash_set<url::Origin>& added_writable_mainframe_origins,
      PerformActionsCallback callback,
      ActorTaskEntry::CommandStatus status);
  void DoInterruptTask(ActorTaskId task_id,
                       InterruptRequest request,
                       InterventionResultCallback<InterruptTaskResult> callback,
                       ActorTaskEntry::CommandStatus status);
  void DoCreateActorWebState(ActorTaskId task_id,
                             base::WeakPtr<web::WebState> initiator_web_state,
                             CreateActorWebStateOptions options,
                             CreateActorWebStateCallback callback,
                             ActorTaskEntry::CommandStatus status);
  void DoPauseTask(ActorTaskId task_id);
  void DoResumeTask(ActorTaskId task_id);
  void DoStopTask(ActorTaskId task_id, ActorTaskStoppedReason reason);

  // Builds `ActorTask` for `task_id` and subscribes to its policy updates.
  std::unique_ptr<ActorTask> BuildTask(ActorTaskId task_id,
                                       ActorTaskOptions options);

  // Activates `entry` with `task` and optional `initial_web_state`, posts
  // lifecycle start and creation reply, and schedules any buffered commands.
  void ActivateTask(ActorTaskEntry& entry,
                    std::unique_ptr<ActorTask> task,
                    web::WebState* initial_web_state);

  // Logs `event_name` with `details`, extracts a pending creation entry, posts
  // its failed creation callback, and replies `kTaskWentAway` to any buffered
  // reply commands.
  void FailPendingTaskCreation(ActorTaskId task_id,
                               std::string_view event_name,
                               std::vector<mojom::JournalDetailsPtr> details);

  // Marks `entry` stopping and posts `kTaskWentAway` for all queued replies.
  void CancelQueuedReplies(ActorTaskEntry& entry);

  // Posts `callback` through `OnCreateTaskCompleted()` if non-null.
  void PostCreateTaskReply(ActorTaskId task_id, CreateTaskCallback callback);

  // Delivers a posted `CreateTask()` reply, overriding with failure if the task
  // stopped after posting the reply.
  void OnCreateTaskCompleted(ActorTaskId task_id, CreateTaskCallback callback);

  // Delivers `result` from an `ActorTask` operation to `callback`, overriding
  // the result with `kTaskWentAway` if the task stopped after posting the
  // reply.
  template <typename ResultT>
  void DeliverTaskReply(ActorTaskId task_id,
                        base::OnceCallback<void(ResultT)> callback,
                        ResultT result);

  // Returns whether `Shutdown()` ran.
  bool IsShutDown() const { return !weak_this_; }

  // Returns the active (not creating or stopping) task for `task_id`, or
  // nullptr.
  ActorTask* FindTask(ActorTaskId task_id);

  // Returns the active membership and current profile visibility for `task_id`.
  TaskBackgroundStatus GetTaskBackgroundStatus(ActorTaskId task_id);

  // Returns the ID of the task controlling `web_state`, or a null ID. Reflects
  // applied state only (lags queued commands) and includes stopping tasks until
  // `ActorTask::Stop()` clears their controlled WebStates.
  ActorTaskId GetTaskControllingWebState(web::WebState* web_state) const;

  // Posts the lifecycle start of `task` to lifecycle observers.
  void NotifyTaskStarted(const ActorTask& task);

  // Posts the lifecycle stop of `task` to lifecycle observers.
  void NotifyTaskStopped(const ActorTask& task);

  // Removes the stopped task from `tasks_`, notifies lifecycle
  // observers, and schedules its destruction.
  void OnTaskStopped(ActorTaskId task_id);

  // Stops the task `task_id`, which asked to be stopped with `reason`.
  void OnTaskRequestedStop(ActorTaskId task_id, ActorTaskStoppedReason reason);

  // Destroys the stopped task for `task_id`.
  void FinishStoppedTask(ActorTaskId task_id);

  // Returns whether another task controls any target WebState in `actions`.
  bool IsTargetControlledByAnotherTask(
      const ActorTask& task,
      const std::vector<std::unique_ptr<ActorToolRequest>>& actions) const;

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
