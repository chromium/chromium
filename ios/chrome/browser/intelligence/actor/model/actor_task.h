// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_TASK_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_TASK_H_

#import <Foundation/Foundation.h>

#import <cstdint>
#import <memory>
#import <optional>
#import <string>
#import <string_view>
#import <vector>

#import "base/containers/flat_map.h"
#import "base/containers/flat_set.h"
#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "base/location.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/scoped_multi_source_observation.h"
#import "base/timer/timer.h"
#import "base/types/pass_key.h"
#import "components/actor/core/task_source_info.h"
#import "components/actor/public/mojom/actor_types.mojom-forward.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_engine.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_task_background_worker.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_web_state_policy_decider.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_control_state.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"
#import "ios/chrome/browser/intelligence/actor/public/host_suffix.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/web_state_id.h"
#import "ios/web/public/web_state_observer.h"

@class PostedObserverList<ObserverType>;
@protocol ActorTaskInterventionDelegate;
@protocol ActorTaskUpdatesObserver;

class Browser;
class BrowserList;
class WebStateList;

namespace TabInsertion {
struct Params;
}  // namespace TabInsertion

namespace web {
class NavigationContext;
class WebState;
}  // namespace web

namespace actor {

class ActorTaskOperation;
class ActorToolFactory;
class ActorToolRequest;
class AggregatedJournal;
class EnterprisePolicyChecker;
class ProfileContextResolver;

// A class representing a task managed by `ActorService`. A task should live for
// a whole Actor journey and be passed multiple sets of actions to execute
// sequentially.
//
// Re-entrancy: code outside the actor model must never run task logic while a
// task method is on the stack. Therefore:
// - Outbound call-outs (observer notifications and `Act()`/`Interrupt()`
//   replies) are always posted with snapshot arguments.
// - Intervention delegate and navigation confirmation requests are issued
//   synchronously. External callers never re-enter the task, as they only reach
//   it through `ActorService` enqueued commands.
// - Callbacks handed to code outside the actor model (e.g. intervention
//   delegate and navigation confirmation completions) are wrapped with
//   `BindPostTaskToCurrentDefault`, and `TabObservationController` always
//   posts its completions.
// Callbacks handed to the engine or timers stay synchronous.
class ActorTask : public web::WebStateObserver,
                  public ActorEngine::ExecutionUpdatesDelegate,
                  public ActorTaskBackgroundWorker::TaskStateDelegate {
 public:
  using StopRequestCallback = base::OnceCallback<void(ActorTaskStoppedReason)>;

  // `on_stopped` runs synchronously when the task stops; the owner must not
  // destroy the task from it. `on_stop_requested` runs at most once, from
  // `RemoveControlledWebState()` or `WebStateDestroyed()`, with `kTabDetached`
  // when no controlled WebState remains. The owner must post `Stop()` and not
  // destroy the task from inside the callback; until then, any pending
  // operation gets no reply.
  ActorTask(ActorTaskId task_id,
            const std::string& title,
            const TaskSourceInfo& source_info,
            bool allow_incognito_web_states,
            AggregatedJournal* journal,
            ActorToolFactory* tool_factory,
            const ProfileContextResolver* profile_context_resolver,
            BrowserList* browser_list,
            base::WeakPtr<EnterprisePolicyChecker> policy_checker,
            base::OnceClosure on_stopped,
            StopRequestCallback on_stop_requested,
            std::vector<HostSuffix> preapproved_sensitive_sites);
  ~ActorTask() override;

  ActorTask(const ActorTask&) = delete;
  ActorTask& operator=(const ActorTask&) = delete;

  // Adds an observer of task state transitions and tool executions. `observer`
  // first receives a posted `didRegisterAsObserverForTaskID:` with the task
  // state at call time, then exactly the notifications posted after this call.
  // No-op if `observer` is already added.
  void AddObserver(id<ActorTaskUpdatesObserver> observer);

  // Removes `observer` and drops its pending notifications, including the
  // registration snapshot.
  void RemoveObserver(id<ActorTaskUpdatesObserver> observer);

  const std::string& title() const { return title_; }

  // Returns information about the client that created this task.
  const TaskSourceInfo& source_info() const { return source_info_; }

  // Returns the unique identifier of the task.
  ActorTaskId task_id() const { return task_id_; }

  // Returns the enterprise policy checker associated with this task.
  const base::WeakPtr<EnterprisePolicyChecker>& policy_checker() const {
    return policy_checker_;
  }

  // Returns the host suffixes of sensitive sites pre-approved by the user on
  // the Start Task confirmation card.
  const std::vector<HostSuffix>& preapproved_sensitive_sites() const {
    return preapproved_sensitive_sites_;
  }

  // Returns the execution engine associated with this task.
  ActorEngine& engine() const;

  // Returns the current execution state of the task.
  ActorTaskState GetState() const;

  // Returns whether the task is in a terminal state.
  bool IsCompleted() const;

  // Begins executing the given sequence of actions on the underlying execution
  // engine with a string update blurb in plain language about what the actor is
  // doing. `callback` is posted, so a reply is delivered even if the task is
  // destroyed after replying:
  // - with the engine results and an observation of the first live controlled
  //   WebState once actions complete and pages finish loading;
  // - with a single `kTaskWentAway` result (and no observation) if the task
  //   stops;
  // - with a single `kExecutionEngineExistingAction` result (and no
  //   observation) if an operation (`Act()` or `Interrupt()`) is pending;
  // - with a single `kTaskPaused` result and a fresh observation, without
  //   executing the actions, if the user paused the task since the last reply.
  //   While the task is paused, the reply waits until the user resumes it. A
  //   pause while the actions run, while waiting on the user, during the page
  //   load wait, or during the observation also replies `kTaskPaused`,
  //   dropping the results of actions that completed before it. A tool
  //   requesting direct takeover similarly holds the reply in `kPausedByActor`
  //   until the user hands control back and replies `kTaskPaused` + a fresh
  //   observation (or the tool's fallback error if no supporting intervention
  //   delegate is available);
  // - for a non-empty `actions` list, with a single `kFrameWentAway` result and
  //   a fresh observation without executing the actions (once loading
  //   controlled `WebState`s finish or the ordinary page-load timeout expires),
  //   if a controlled `WebState` reloaded for sustained page mode since the
  //   last observation and no pause notice applies. An empty batch consumes
  //   the notice by requesting a new observation.
  void Act(std::vector<std::unique_ptr<ActorToolRequest>> actions,
           const std::string& task_update,
           PerformActionsCallback callback);

  // Returns whether an `Act()` or `Interrupt()` is pending (including any
  // post-action or post-interrupt tab observation).
  bool HasPendingOperation() const;

  // Adds a WebState to the set of controlled WebStates.
  void AddControlledWebState(web::WebState* web_state);

  // Inserts a new blank (`about:blank`) controlled WebState next to
  // `initiator_web_state` (in its tab group if any), activating it unless
  // `options.in_background`, and optionally releasing `initiator_web_state`
  // once the new WebState is controlled. Returns `kTaskWentAway`,
  // `kExecutionEngineExistingAction`, `kTaskPaused`, or
  // `kNewTabCreationFailed` without modifying tabs on rejection/failure.
  CreateActorWebStateResult CreateActorWebState(
      web::WebState* initiator_web_state,
      CreateActorWebStateOptions options);

  // Synchronously forwards background entry in tab acquisition order.
  // `get_status` reports whether this task is active and the profile is
  // still in the background.
  void OnProfileEnteredBackground(TaskBackgroundStatusQuery get_status);

  // Stops the task, cancels any pending actions or observations, and runs
  // `on_stopped`. No-op if the task is already stopped.
  virtual void Stop(ActorTaskStoppedReason stop_reason);

  // Pauses the task for the user, cancelling in-progress actions and
  // observations. The pending operation's reply, if any, waits until
  // `Resume()`. No-op unless the task is in `kInit`, `kActing`, `kReflecting`
  // or `kWaitingOnUser`.
  void Pause();

  // Resumes the task paused by `Pause()`: transitions to `kReflecting` and
  // answers the held operation, if any, with a fresh tab observation and
  // `kPausedAndResumed` or `kTaskPaused`, even if the operation had completed
  // before the pause (e.g. the user had answered an interrupt), since the user
  // may have changed the page. No-op unless the task is in `kPausedByUser`.
  void Resume();

  // Sets the intervention delegate for UI interaction.
  void SetInterventionDelegate(id<ActorTaskInterventionDelegate> delegate);

  // Interrupts the task as described by `request` and prompts the user.
  // `on_response` is posted at most once with:
  // - the user's answer and a tab observation once the task has resumed
  //   (`kPausedAndResumed`, without prompting, if the user paused the task
  //   since the last reply; waits until resumed while paused),
  // - `kTaskRejected` if the task cannot take the interrupt,
  // - `kTaskWentAway` if it stops first, or
  // - the intervention delegate's error once the task has resumed.
  void Interrupt(const InterruptRequest& request,
                 InterventionResultCallback<InterruptTaskResult> on_response);

  // Interrupts the task while a tool waits on the user, without prompting.
  void InterruptForTool(base::PassKey<ActorEngine> pass_key);

  // Resumes acting once the tool no longer waits on the user.
  void UninterruptForTool(base::PassKey<ActorEngine> pass_key);

  // Returns whether this task's underlying engine is actively controlling
  // or observing the given WebState.
  bool IsControllingWebState(web::WebState* web_state) const override;

  // Returns the journal used for logging.
  AggregatedJournal& GetJournal() const;

  // Returns the tool factory associated with this task.
  ActorToolFactory& GetToolFactory() const;

  // Returns the profile context resolver associated with this task.
  const ProfileContextResolver& profile_context_resolver() const;

  // Returns whether the window identified by `window_id` exists.
  bool IsWindowIdValid(int32_t window_id);

  // Inserts a new WebState with `load_params` in the window identified by
  // `window_id`. Position of the new tab is determined by the task. Returns
  // the inserted WebState, or nullptr if the insertion failed.
  web::WebState* InsertWebState(
      int32_t window_id,
      const web::NavigationManager::WebLoadParams& load_params,
      bool in_background);

  // Returns whether this task allows actuating on incognito WebStates.
  bool allow_incognito_web_states() const;

  // Returns the worker of this task's background work. Owned by this task
  // and valid for its lifetime.
  ActorTaskBackgroundWorker* background_worker() const {
    return background_worker_.get();
  }

  // Sets the callback used to query the Origin Critic model for out-of-turn
  // cross-origin navigations.
  void SetNavigationConfirmationCallback(
      NavigationConfirmationCallback callback);

  // Requests confirmation from the Origin Critic model for an out-of-turn
  // navigation to `navigation_origin`.
  void ConfirmNavigationToOrigin(
      const url::Origin& navigation_origin,
      NavigationConfirmationDecisionCallback callback);

  // Requests user confirmation to navigate to `navigation_origin`. When the
  // task is in `kActing`, `for_blocklisted_origin` is true,
  // `kActorSkipPreapprovedSensitiveSiteConfirmation` is enabled, and
  // `navigation_origin` matches `preapproved_sensitive_sites()`, invokes
  // `callback` immediately with `kAutoApproved` without prompting or leaving
  // `kActing`. Otherwise, prompts via the intervention delegate and transitions
  // from `kActing` to `kWaitingOnUser` until the user responds
  // (`kApprovedByUser` or `kDenied`), or fails closed immediately with
  // `kDenied` if the task is not in `kActing` or has no intervention delegate.
  void RequestUserConfirmationForNavigation(
      const url::Origin& navigation_origin,
      bool for_blocklisted_origin,
      UserConfirmationDialogDecisionCallback callback);

  // web::WebStateObserver overrides.
  void DidFinishNavigation(web::WebState* web_state,
                           web::NavigationContext* navigation_context) override;
  void DidStopLoading(web::WebState* web_state) override;
  void WebStateDestroyed(web::WebState* web_state) override;

 private:
  friend class ActorServiceTest;
  friend class ActorTaskTest;

  // Why the client's last observation is stale and what the task owes it
  // until a reply provides a fresh observation.
  enum class PendingNotice {
    // No pause or reload notice is due.
    kNone,
    // Reports `kTaskPaused` for `Act()` or `kPausedAndResumed` for
    // `Interrupt()`. A pause supersedes a reload because both invalidate
    // the client's view.
    kPause,
    // Skips the next non-empty `Act()` with `kFrameWentAway` unless another
    // operation returns a fresh observation first.
    kReload,
  };

  // State of the task while it waits on the user (`kWaitingOnUser`, or
  // `kPausedByActor` while the user takes over).
  struct WaitingOnUser {
    WaitingOnUser(uint64_t id,
                  ActorTaskState waiting_state,
                  ActorTaskState resumed_state,
                  base::OnceClosure on_cancel);
    WaitingOnUser(WaitingOnUser&&) noexcept;
    WaitingOnUser& operator=(WaitingOnUser&&) noexcept;
    ~WaitingOnUser();

    // Token matching the wait to its resolver.
    uint64_t id;
    // State of the task during the wait.
    ActorTaskState waiting_state;
    // State restored when the wait resolves.
    ActorTaskState resumed_state;
    // Called if cancelled by `Pause()` or `Stop()` (not on destruction).
    base::OnceClosure on_cancel;
  };

  // Returns whether the next `Act()` replies `kTaskPaused` without executing
  // its actions, as the user paused the task since the last reply.
  bool HasPendingPauseNotice() const;

  // Removes a WebState from the set of controlled WebStates. No-op if the task
  // does not control `web_state`.
  void RemoveControlledWebState(web::WebState* web_state);

  // Sets the `ActorControlState` on all controlled `WebState`s based on
  // `control_state`.
  void SetControlStateOnWebStates(ActorControlState control_state);

  // Clears cached `AnnotatedPageContent` observations on all live controlled
  // `WebState`s.
  void ClearObservedPageContentOnWebStates();

  // Sets the task state and logs the transition. Must not be called once the
  // task is completed.
  void SetState(ActorTaskState new_state);

  // Cancels operation-scoped async work without running external callbacks.
  void InvalidateOperationAsyncWork();

  // Aborts in-flight engine work, page load wait, wait on the user, and tab
  // observations of the pending operation, and clears its payload. The
  // operation's callback stays held for `Pause()` until `Resume()` or `Stop()`
  // answers it.
  void AbortOperationWork();

  // Called when the engine finishes executing the pending `Act()` actions.
  void OnActCompleted(std::vector<ActionResult> results);

  // Handles a tool-initiated takeover result from `OnActCompleted()`, reporting
  // the tool's fallback error if no intervention delegate is available.
  void HandleToolTakeover(std::vector<ActionResult> results);

  // Handles completion of a tool-initiated takeover, replying `kTaskPaused` on
  // success or `fallback_results` if the delegate returned an error.
  void OnToolTakeoverResolved(std::vector<ActionResult> fallback_results,
                              InterventionDelegateResult<void> result);

  // Completes `active_operation_` with a pause notice and observes after loads.
  void CompleteWithPauseNotice();

  // Calls `WaitForLoadsOrObserve()` if `CanObserveAct()` holds.
  void WaitForLoadsOrObserveForAct();

  // Waits on loading controlled WebStates if any are still loading, otherwise
  // proceeds directly to `ObserveForOperation()`.
  void WaitForLoadsOrObserve();

  // Records controlled WebStates that are currently loading in
  // `pending_loading_web_states_`. Returns true if any are being waited on.
  bool TrackLoadingWebStates();

  // Starts the safety timeout timer for a pending operation waiting on page
  // loads.
  void StartPageLoadTimeout();

  // Clears `pending_loading_web_states_` and stops `load_timeout_timer_`.
  void ClearPendingPageLoads();

  // Transitions to `kReflecting` and observes the first live controlled
  // WebState (if any) before replying to the pending operation.
  void ObserveForOperation();

  // Detaches the pending operation and posts its reply.
  void ReplyToOperation();

  // Removes `web_state` from the pending load set when it finishes loading or
  // is detached, and observes the pending operation if no tracked WebStates
  // remain loading.
  void OnWebStateFinishedLoading(web::WebState* web_state);

  // Handles the page load timeout.
  void OnPageLoadedTimeout();

  // ActorEngine::ExecutionUpdatesDelegate.
  void OnWillExecuteTool(ToolType tool_type,
                         web::WebStateID web_state_id) override;

  // ActorTaskBackgroundWorker::TaskStateDelegate.
  ActorTaskState GetTaskState() const override;
  const std::string& GetTaskTitle() const override;
  const std::string& GetLastTaskUpdate() const override;

  // Stops stale actions and restarts any pending observation. Ignores tabs
  // outside the task and tasks that are complete or owe a pause notice.
  void OnControlledWebStateReloaded(web::WebState* web_state) override;

  // Returns the Browser associated with the given `window_id`.
  Browser* GetBrowserForWindowId(int32_t window_id) const;

  // Returns the Browser containing `web_state`, among those the task is
  // allowed to act in, or nullptr.
  Browser* GetBrowserForWebState(web::WebState* web_state) const;

  // Makes the task control `web_state`, which is in `web_state_list`, then
  // activates it unless `in_background`. The WebState is controlled first so
  // that the actor overlay is not hidden then shown again.
  void ControlWebState(WebStateList* web_state_list,
                       web::WebState* web_state,
                       bool in_background);

  // Configures `params` for a task-created tab, placing it next to
  // `anchor_web_state` when it belongs to `web_state_list`.
  static void ConfigureTabInsertion(const WebStateList& web_state_list,
                                    const web::WebState* anchor_web_state,
                                    TabInsertion::Params& params);

  // Inserts a new WebState with `load_params` in `browser`, next to
  // `anchor_web_state` if it is in `browser`, and makes the task control it.
  // Returns the inserted WebState, or nullptr if the insertion failed.
  web::WebState* InsertWebStateInBrowser(
      Browser* browser,
      const web::NavigationManager::WebLoadParams& load_params,
      bool in_background,
      web::WebState* anchor_web_state);

  // Stops controlling `web_state`, which is being destroyed or removed from
  // the controlled WebStates, and asks the owner to stop the task if none
  // remain.
  void ReleaseWebState(web::WebState* web_state);

  // Prunes destroyed or null WebStates from `controlled_web_states_`, including
  // the matching `destroying_web_state`.
  void PruneDestroyedWebStates(web::WebState* destroying_web_state);

  // Handles an implicit navigation on a controlled WebState being
  // blocked by origin gating policy.
  void OnNavigationBlocked(mojom::ActionResultCode code);

  // Returns whether the task is in a state that can be interrupted.
  bool CanBeInterrupted() const;

  // Returns whether the task is acting with a completed `Act()` ready to wait
  // for page loads or start observing.
  bool CanObserveAct() const;

  // Returns whether the active operation has a tab observation in progress.
  bool HasPendingObservation() const;

  // Enters `waiting_state` and returns a posted callback that leaves the wait,
  // resumes the engine, and runs `on_resolved`. Use when `ActorTask` owns the
  // prompt callback.
  template <typename ResultT>
  base::OnceCallback<void(ResultT)> EnterWaitingOnUserWithCallback(
      ActorTaskState waiting_state,
      ActorTaskState resumed_state,
      base::OnceCallback<void(ResultT)> on_resolved,
      const base::Location& location = base::Location::Current());

  // Internal callback target for `EnterWaitingOnUserWithCallback()`. Leaves
  // the wait, resumes the engine, and runs `on_resolved`.
  template <typename ResultT>
  void OnWaitingOnUserResolved(uint64_t wait_id,
                               base::OnceCallback<void(ResultT)> on_resolved,
                               ResultT result);

  // Enters `waiting_state` and returns the wait's token, for waits whose end
  // is signaled by another owner (e.g. a tool) rather than a prompt callback.
  // The owner must pass the token to `ExitWaitingOnUser()`, which restores
  // `resumed_state`; `Pause()` or `Stop()` instead run `on_cancel`.
  uint64_t EnterWaitingOnUser(
      ActorTaskState waiting_state,
      ActorTaskState resumed_state,
      base::OnceClosure on_cancel = base::NullCallback());

  // Exits the wait for `wait_id`, restoring and returning its `resumed_state`.
  ActorTaskState ExitWaitingOnUser(uint64_t wait_id);

  // Resumes the engine (and posts `WaitForLoadsOrObserveForAct()` if
  // `CanObserveAct()`) if the task is still in `resumed_state`.
  void ResumeAfterWaitingOnUser(ActorTaskState resumed_state);

  // Clears `waiting_on_user_` and runs its `on_cancel` hook, if any.
  void CancelWaitingOnUser();

  // Handles `Interrupt()` for a `ConfirmationInterrupt`.
  void InterruptFor(
      const ConfirmationInterrupt& confirmation,
      InterventionResultCallback<InterruptTaskResult> on_response);

  // Shows the `confirmation` prompt via the intervention delegate.
  void ShowInterruptConfirmation(const ConfirmationInterrupt& confirmation);

  // Handles `Interrupt()` for a `ClarificationInterrupt`.
  void InterruptFor(
      const ClarificationInterrupt& clarification,
      InterventionResultCallback<InterruptTaskResult> on_response);

  // Asks the `clarification` question via the intervention delegate.
  void ShowInterruptClarification(const ClarificationInterrupt& clarification);

  // Handles the user's answer to a confirmation or clarification interrupt, or
  // the delegate failing with an error.
  void OnInterruptAnswered(InterventionDelegateResult<NSString*> result);

  // Handles `Interrupt()` for a `TakeoverInterrupt`.
  void InterruptFor(
      const TakeoverInterrupt& takeover,
      InterventionResultCallback<InterruptTaskResult> on_response);

  // Hands control to the user via `intervention_delegate_`. If `prompt` is
  // set, waits in `kWaitingOnUser` until the user accepts, then enters
  // `kPausedByActor`; otherwise enters `kPausedByActor` immediately.
  // `on_resolved` runs when control is given back or the delegate fails.
  void StartUserTakeover(
      std::optional<std::string_view> prompt,
      base::OnceCallback<void(InterventionDelegateResult<void>)> on_resolved);

  // Transitions the takeover wait to `kPausedByActor` once the user accepts a
  // prompted takeover, unlocking controlled tabs.
  void OnUserTakeoverStarted(uint64_t wait_id);

  // Handles the user handing control back, or the delegate failing with an
  // error.
  void OnInterruptTakeoverResolved(InterventionDelegateResult<void> result);

  // Replies to the pending interrupt with `result` (including a tab observation
  // on success).
  void ResolveInterrupt(
      InterventionResult<InterruptReply> result,
      const base::Location& location = base::Location::Current());

  // Returns whether the task is in a state that can be paused.
  bool CanBePaused() const;

  // Handles the user's decision on a navigation confirmation prompt, or the
  // delegate failing with an error. Static so the outbound decision callback
  // runs without `ActorTask` on the stack, in the same turn that exits
  // `kWaitingOnUser` and resumes the engine.
  static void OnNavigationUserConfirmationResolved(
      base::WeakPtr<ActorTask> weak_self,
      uint64_t wait_id,
      InterventionDelegateResult<bool> result);

  // Fails closed any pending navigation confirmation when cancelled by
  // `Pause()` or `Stop()`.
  void CancelPendingNavigationConfirmation();

  // The task state.
  ActorTaskState state_ = ActorTaskState::kInit;

  // The task's ID.
  const ActorTaskId task_id_;

  // The BrowserList associated with this task. ActorTask is owned by
  // ActorService, which depends on BrowserList (as declared in
  // ActorServiceFactory). Consequently, ActorService and this task are
  // destroyed before the BrowserList during profile shutdown.
  raw_ptr<BrowserList> browser_list_ = nullptr;

  // The task's title.
  const std::string title_;

  // Information about the client that created this task.
  const TaskSourceInfo source_info_;

  const bool allow_incognito_web_states_;

  // The execution engine for this task.
  std::unique_ptr<ActorEngine> engine_;

  // The aggregated journal for logging. Owned by the ActorService, which is
  // guaranteed to outlive this ActorTask.
  raw_ptr<AggregatedJournal> journal_;

  // The tool factory used for creating tools under this task. Owned by the
  // ActorService, which is guaranteed to outlive this ActorTask.
  raw_ptr<ActorToolFactory> tool_factory_;

  // Resolves profile-scoped services and browser state. Owned by the
  // `ActorService`, which is guaranteed to outlive this `ActorTask`.
  raw_ptr<const ProfileContextResolver> profile_context_resolver_;

  // Enterprise policy checker gating this task. Fails closed when invalidated.
  base::WeakPtr<EnterprisePolicyChecker> policy_checker_;

  // Set of web states actively controlled (observed and/or being actuated on)
  // by this task.
  std::vector<base::WeakPtr<web::WebState>> controlled_web_states_;

  // Navigation policy deciders attached to each controlled WebState to gate
  // implicit navigations.
  base::flat_map<web::WebStateID, std::unique_ptr<ActorWebStatePolicyDecider>>
      policy_deciders_;

  // Scoped observation covering all controlled WebStates while the task is
  // active.
  base::ScopedMultiSourceObservation<web::WebState, web::WebStateObserver>
      scoped_web_state_observations_{this};

  // Controlled WebStates the current deferred `Act()` is waiting to finish
  // loading before observing.
  base::flat_set<web::WebStateID> pending_loading_web_states_;

  // The pending `Act()` or `Interrupt()` operation, if any.
  std::unique_ptr<ActorTaskOperation> active_operation_;

  // Set while the task waits on the user.
  std::optional<WaitingOnUser> waiting_on_user_;

  // Monotonic counter for `WaitingOnUser::id`.
  uint64_t next_waiting_on_user_id_ = 0;

  // Token of the active `InterruptForTool()` wait, if any.
  std::optional<uint64_t> tool_wait_id_;

  // Notice owed until the next reply with a new observation.
  PendingNotice pending_notice_ = PendingNotice::kNone;

  // Run once by `Stop()`.
  base::OnceClosure on_stopped_;

  // Run at most once when the task must be stopped.
  StopRequestCallback on_stop_requested_;

  // Timer to enforce the page load timeout, bounding how long `ActorTask` waits
  // for loading pages before observing for the pending operation.
  base::OneShotTimer load_timeout_timer_;

  // The latest non-empty task update string.
  std::string last_task_update_;

  // Host suffixes of sensitive sites pre-approved on the Start Task
  // confirmation card.
  std::vector<HostSuffix> preapproved_sensitive_sites_;

  // The delegate handling user intervention UI. Weak reference.
  __weak id<ActorTaskInterventionDelegate> intervention_delegate_ = nil;

  // Observers notified of task state changes and tool executions. Posted, so
  // observers cannot re-enter the task mid-transition. Like Desktop, `Stop()`
  // posts its reply before the terminal state change.
  __strong PostedObserverList<id<ActorTaskUpdatesObserver>>* observers_ = nil;

  // Handles the background continued processing task and the heartbeat.
  std::unique_ptr<ActorTaskBackgroundWorker> background_worker_;

  // Callback for confirming out-of-turn cross-origin navigations via the
  // Origin Critic model.
  NavigationConfirmationCallback navigation_confirmation_callback_;

  // Held while waiting on the user to confirm a cross-origin navigation.
  UserConfirmationDialogDecisionCallback
      pending_navigation_confirmation_callback_;

  // Weak pointers scoped to the current operation. Invalidated only via
  // `InvalidateOperationAsyncWork()` when the operation is paused, stopped,
  // or destroyed, or when the last controlled WebState is released, so late
  // callbacks of a cancelled operation are dropped.
  base::WeakPtrFactory<ActorTask> operation_weak_ptr_factory_{this};

  // Weak pointer factory for callbacks registered once for the task's lifetime
  // (e.g. navigation gating per controlled WebState). Separate from
  // `operation_weak_ptr_factory_` because they are not re-registered on resume,
  // so they must survive a pause. Invalidated only when the task stops.
  base::WeakPtrFactory<ActorTask> task_lifetime_weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_TASK_H_
