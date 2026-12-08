// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_SERVICE_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_SERVICE_H_

#import <map>
#import <memory>
#import <optional>
#import <string>
#import <vector>

#import "base/callback_list.h"
#import "base/functional/callback.h"
#import "base/location.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/sequence_checker.h"
#import "components/actor/core/aggregated_journal.h"
#import "components/keyed_service/core/keyed_service.h"
#import "components/optimization_guide/proto/features/actions_data.pb.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"
#import "ios/web/public/web_state_id.h"
#import "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#import "url/origin.h"

@class PageContextWrapper;
@class PostedObserverList<ObserverType>;
@protocol ActorTaskInterventionDelegate;
@protocol ActorTaskLifecycleObserver;
@protocol ActorTaskUpdatesObserver;
class ProfileIOS;

namespace web {
class WebState;
}

namespace actor {

class ActorEnterprisePolicyCheckerIOS;
class ActorTask;
class ActorTaskBackgroundWorker;
class ActorToolRequest;
class ActorToolFactory;
class AggregatedJournal;
class EnterprisePolicyChecker;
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
// - Commands (`PerformActions`, `PauseTask`, `ResumeTask`, `InterruptTask`,
//   `StopTask`, `StopTaskControllingWebState`) are enqueued and return
//   immediately. They run in call order, each as its own task, so task logic
//   never runs on the caller's stack.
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
  // down first. If the task is not active or stops before the reply runs, it
  // runs with a single `mojom::ActionResultCode::kTaskWentAway` result. If the
  // task is still executing a previous request, it runs with a single
  // `mojom::ActionResultCode::kExecutionEngineExistingAction` result and
  // neither the request's target WebStates nor
  // `added_writable_mainframe_origins` are added to the task. If the user
  // paused the task since the last reply, it runs with a single
  // `mojom::ActionResultCode::kTaskPaused` result without executing the
  // actions, once the task resumes. If the user pauses the task while the
  // actions run, while waiting on the user, or while their page loads are
  // awaited, it also runs with a single `kTaskPaused` result once the task
  // resumes, dropping the results of actions that completed before the pause.
  // Unless the request is rejected or the task stops, `page_contexts` holds an
  // observation of the task's first live controlled WebState, if any, even if
  // an action failed.
  void PerformActions(
      ActorTaskId task_id,
      std::vector<optimization_guide::proto::Action> actions,
      std::string task_update,
      absl::flat_hash_set<url::Origin> added_writable_mainframe_origins,
      PerformActionsCallback callback);

  // Enqueues a pause of a task from outside the actuation requests (e.g. by the
  // user, or when the background task expires): in-progress actions are
  // cancelled and the task transitions to `kPausedByUser`. The reply to the
  // pending or next request waits until `ResumeTask()` or `StopTask()`.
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
  // first, or the intervention delegate's error. The answer is
  // `kPausedAndResumed` if the user paused the task since the last reply, once
  // the task resumes. When `callback` runs with an answer or a delegate error,
  // the task has resumed.
  void InterruptTask(ActorTaskId task_id,
                     InterruptRequest request,
                     InterventionResultCallback<InterruptTaskResult> callback);

  // Enqueues a stop of a task. The task remains active, e.g. for getters,
  // until the command runs. `callback` runs after the task has stopped and
  // been destroyed (or after any queued stops finish if the task is already
  // gone). A stop still queued at `Shutdown()` never runs: the task is then
  // destroyed without `ActorTask::Stop()` nor a stop notification. `callback`
  // is destroyed without running if the service shuts down first.
  // TODO(crbug.com/593071081): Remove `callback` once `CreateTask()` waits for
  // stopped tasks to be torn down.
  void StopTask(ActorTaskId task_id,
                ActorTaskStoppedReason reason,
                base::OnceClosure callback = {});

  // Enqueues a stop, with `reason`, of the active task controlling
  // `web_state`. The task is resolved immediately, so `web_state` may be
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
  // Returns false if there is no active task with `task_id`. A stop enqueued
  // before this call is still delivered to `observer`.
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

  // Returns the execution state of the most recently created active task, or
  // `std::nullopt` if there are no active tasks.
  std::optional<ActorTaskState> GetActiveTaskState() const;

  // Returns the WebState associated with the given ActorTask by its ID, or
  // nullptr if not found or is not in the set of the task's controlled
  // WebStates.
  // TODO(crbug.com/568338837): Remove once tab observation moves into
  // `ActorTask`.
  web::WebState* GetWebStateForID(web::WebStateID web_state_id,
                                  ActorTaskId task_id);

  // Adds a WebState to the set of controlled WebStates for the given task.
  void AddControlledWebState(ActorTaskId task_id, web::WebState* web_state);

  // Returns a weak pointer to the background worker of each active task.
  std::vector<base::WeakPtr<ActorTaskBackgroundWorker>>
  GetWeakTaskBackgroundWorkers();

  // Returns whether enterprise policy allows acting on the web for this
  // profile, on at least some URLs. Returns false after `Shutdown()`.
  bool CanActOnWeb() const;

  // Returns the enterprise policy checker owned by this service, or nullptr
  // after `Shutdown()`.
  // TODO(crbug.com/556861715): Remove once the concrete policy checker moves to
  // its provider.
  EnterprisePolicyChecker* policy_checker();

  // Returns a weak pointer to this service instance, which is null after
  // `Shutdown()`.
  base::WeakPtr<ActorService> GetWeakPtr() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return weak_this_;
  }

 private:
  friend class ActorServiceTest;

  // Actor tool factory.
  std::unique_ptr<ActorToolFactory> tool_factory_;

  // Resolves profile-scoped services and browser state for tasks.
  std::unique_ptr<ProfileContextResolver> profile_context_resolver_;

  // Journal used for logging task tools, state transitions, and results.
  std::unique_ptr<AggregatedJournal> journal_;

  // Enterprise policy checker for this profile.
  std::unique_ptr<ActorEnterprisePolicyCheckerIOS> policy_checker_;

  // Per-task subscriptions to enterprise policy actuation-capability updates.
  std::map<ActorTaskId, base::CallbackListSubscription>
      task_policy_subscriptions_;

  // Map of active tasks, keyed by their task ID.
  std::map<ActorTaskId, std::unique_ptr<ActorTask>> active_tasks_;

  // Stopped tasks awaiting asynchronous destruction.
  std::map<ActorTaskId, std::unique_ptr<ActorTask>> pending_delete_tasks_;

  // Observers notified of task start and stop, held weakly.
  __strong PostedObserverList<id<ActorTaskLifecycleObserver>>*
      lifecycle_observers_;

  // Map of pending PageContext extractions ("observations"). Used to keep the
  // wrapper alive while the extraction is in progress.
  // TODO(crbug.com/568339898): Move tab observation into `ActorTask` so it is
  // covered by `pending_act_`. Until then, a pause during the observation is
  // answered on the next request instead of this one.
  std::map<web::WebStateID, PageContextWrapper*> pending_observations_;

  // Posts `method` with `args` as a command from `location`. Commands run in
  // call order, each as its own task, so that task logic never runs on a
  // caller's stack. Bound to `weak_this_`, so commands still queued at
  // `Shutdown()`, or enqueued after it, never run.
  template <typename Method, typename... Args>
  void EnqueueCommand(const base::Location& location,
                      Method method,
                      Args&&... args);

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
      PerformActionsCallback callback);
  void DoInterruptTask(
      ActorTaskId task_id,
      InterruptRequest request,
      InterventionResultCallback<InterruptTaskResult> callback);
  void DoPauseTask(ActorTaskId task_id);
  void DoResumeTask(ActorTaskId task_id);
  void DoStopTask(ActorTaskId task_id,
                  ActorTaskStoppedReason reason,
                  base::OnceClosure callback);

  // Starts a PageContext extraction of `web_state` for the task `task_id`.
  // `callback` may run synchronously, and is destroyed without running if the
  // service shuts down first.
  void StartTabObservation(ActorTaskId task_id,
                           web::WebState* web_state,
                           TabObservationCallback callback);

  // Returns whether `Shutdown()` ran.
  bool IsShutDown() const { return !weak_this_; }

  // Observes the tab of the task `task_id` once the user answered its
  // interrupt, then runs `callback`.
  void OnInterruptCompleted(
      ActorTaskId task_id,
      InterventionResultCallback<InterruptTaskResult> callback,
      InterventionResult<InterruptReply> result);

  // Runs `callback` with `reply` and the observation of the tab
  // `web_state_id`, or with `kTaskWentAway` if the task stopped meanwhile.
  // TODO(crbug.com/568338837): Move the interrupt observation into `ActorTask`.
  // Until then, a pause during the observation is answered on the next request
  // instead of this one.
  void OnInterruptObservationComplete(
      ActorTaskId task_id,
      web::WebStateID web_state_id,
      InterruptReply reply,
      InterventionResultCallback<InterruptTaskResult> callback,
      PageContextWrapperCallbackResponse page_context_response);

  // Returns the active task identified by `task_id`, or nullptr.
  ActorTask* FindActiveTask(ActorTaskId task_id);

  // Posts the lifecycle stop of `task` to lifecycle observers.
  void NotifyTaskStopped(const ActorTask& task);

  // Callback for when PageContext extraction completes.
  void OnPageContextExtractionComplete(
      web::WebStateID web_state_id,
      const GURL& last_committed_url,
      std::unique_ptr<AggregatedJournal::PendingAsyncEntry>
          pending_journal_entry,
      TabObservationCallback callback,
      PageContextWrapperCallbackResponse response);

  // Removes the stopped task from `active_tasks_`, notifies lifecycle
  // observers, and schedules its destruction.
  void OnTaskStopped(ActorTaskId task_id);

  // Destroys the stopped task for `task_id`.
  void FinishStoppedTask(ActorTaskId task_id);

  // Completes `PerformActions` once post-action tab observations finish.
  void OnActObservationsComplete(
      ActorTaskId task_id,
      std::unique_ptr<AggregatedJournal::PendingAsyncEntry> observation_entry,
      PerformActionsCallback callback,
      PerformActionsResult result,
      std::vector<std::unique_ptr<TabObservationResponse>> contexts);

  // Callback for when a task finishes executing its actions.
  void OnActCompleted(ActorTaskId task_id,
                      PerformActionsCallback callback,
                      std::vector<ActionResult> results);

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
