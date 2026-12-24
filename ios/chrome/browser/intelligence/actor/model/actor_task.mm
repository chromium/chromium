// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/model/actor_task.h"

#import <algorithm>
#import <utility>
#import <variant>
#import <vector>

#import "base/check_op.h"
#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/functional/function_ref.h"
#import "base/ios/block_types.h"
#import "base/location.h"
#import "base/notreached.h"
#import "base/strings/string_number_conversions.h"
#import "base/strings/sys_string_conversions.h"
#import "base/strings/to_string.h"
#import "base/task/bind_post_task.h"
#import "base/task/sequenced_task_runner.h"
#import "base/time/time.h"
#import "base/timer/timer.h"
#import "base/types/expected.h"
#import "components/actor/core/aggregated_journal.h"
#import "components/actor/public/mojom/actor_types.mojom.h"
#import "components/sessions/core/session_id.h"
#import "components/url_formatter/elide_url.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_browser_agent.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_engine.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_task_background_worker.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_task_operation.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_web_state_policy_decider.h"
#import "ios/chrome/browser/intelligence/actor/model/posted_observer_list.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_control_state.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_intervention_delegate.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_updates_observer.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/actor_task_form_filling_handler.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/actor_tool_factory.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/actor_tool_request.h"
#import "ios/chrome/browser/intelligence/actor/tools/public/actor_tool_types.h"
#import "ios/chrome/browser/intelligence/actor/tools/utils/logging_util.h"
#import "ios/chrome/browser/intelligence/actor/tools/utils/profile_context_resolver.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/browser/browser_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/browser_util.h"
#import "ios/chrome/browser/shared/model/web_state_list/tab_group.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/tab_insertion/model/tab_insertion_browser_agent.h"
#import "ios/web/public/navigation/navigation_context.h"
#import "ios/web/public/sustained_page_mode.h"
#import "ios/web/public/web_state.h"
#import "url/gurl.h"
#import "url/url_constants.h"

namespace actor {

namespace {

// Returns the type of the Browsers a task is allowed to act in.
BrowserList::BrowserType AllowedBrowserType(bool allow_incognito_web_states) {
  return allow_incognito_web_states
             ? BrowserList::BrowserType::kRegularAndIncognito
             : BrowserList::BrowserType::kRegular;
}

// Safety timeout duration to wait for pages to finish loading.
constexpr base::TimeDelta kPageLoadTimeout = base::Seconds(7);

// Returns the string representation of the ActorTaskState.
std::string ActorTaskStateToString(ActorTaskState state) {
  switch (state) {
    case ActorTaskState::kInit:
      return "Init";
    case ActorTaskState::kActing:
      return "Acting";
    case ActorTaskState::kReflecting:
      return "Reflecting";
    case ActorTaskState::kPausedByActor:
      return "PausedByActor";
    case ActorTaskState::kPausedByUser:
      return "PausedByUser";
    case ActorTaskState::kCancelled:
      return "Cancelled";
    case ActorTaskState::kFinished:
      return "Finished";
    case ActorTaskState::kWaitingOnUser:
      return "WaitingOnUser";
    case ActorTaskState::kFailed:
      return "Failed";
  }
}

// Returns the control state corresponding to `task_state`.
ActorControlState ControlStateForTaskState(ActorTaskState task_state) {
  switch (task_state) {
    case ActorTaskState::kInit:
    case ActorTaskState::kActing:
    case ActorTaskState::kReflecting:
    case ActorTaskState::kWaitingOnUser:
      return ActorControlState::kActorControlled;
    case ActorTaskState::kPausedByUser:
    case ActorTaskState::kPausedByActor:
      return ActorControlState::kUserControlled;
    case ActorTaskState::kCancelled:
    case ActorTaskState::kFinished:
    case ActorTaskState::kFailed:
      return ActorControlState::kInactive;
  }
  NOTREACHED();
}

// Returns whether a blocked navigation in `state` may overwrite a deferred
// `Act()` result.
bool CanOverrideActResultInState(ActorTaskState state) {
  switch (state) {
    case ActorTaskState::kActing:
    case ActorTaskState::kWaitingOnUser:
      return true;
    case ActorTaskState::kInit:
    case ActorTaskState::kReflecting:
    case ActorTaskState::kPausedByActor:
    case ActorTaskState::kPausedByUser:
    case ActorTaskState::kCancelled:
    case ActorTaskState::kFinished:
    case ActorTaskState::kFailed:
      return false;
  }
  NOTREACHED();
}

// Returns the first live WebState in `web_states`, or null.
web::WebState* GetFirstLiveControlledWebState(
    const std::vector<base::WeakPtr<web::WebState>>& web_states) {
  for (const auto& weak_web_state : web_states) {
    if (web::WebState* web_state = weak_web_state.get()) {
      return web_state;
    }
  }
  return nullptr;
}

// Returns a weak pointer to the live WebState in `web_states` matching
// `web_state_id`, or null if none matches or `web_state_id` is invalid.
base::WeakPtr<web::WebState> FindControlledWebState(
    const std::vector<base::WeakPtr<web::WebState>>& web_states,
    web::WebStateID web_state_id) {
  if (!web_state_id.valid()) {
    return nullptr;
  }

  for (const auto& weak_web_state : web_states) {
    if (!weak_web_state) {
      continue;
    }

    if (weak_web_state->GetUniqueIdentifier() == web_state_id) {
      return weak_web_state;
    }
  }

  return nullptr;
}

// Returns the terminal state of a task stopped for `reason`. Stops that are
// neither a completion nor an error, e.g. by the user, cancel the task. Matches
// the desktop `ActorTask::GetTaskStateFromStoppedReason()`.
ActorTaskState TerminalStateForStopReason(ActorTaskStoppedReason reason) {
  switch (reason) {
    case ActorTaskStoppedReason::kTaskComplete:
      return ActorTaskState::kFinished;
    case ActorTaskStoppedReason::kModelError:
    case ActorTaskStoppedReason::kBrowserFailure:
      return ActorTaskState::kFailed;
    case ActorTaskStoppedReason::kStoppedByUser:
    case ActorTaskStoppedReason::kTabDetached:
    case ActorTaskStoppedReason::kShutdown:
    case ActorTaskStoppedReason::kUserStartedNewChat:
      return ActorTaskState::kCancelled;
  }
  NOTREACHED();
}

// Maps an `InterventionDelegateError` to the corresponding `InterventionError`.
InterventionError ToInterventionError(InterventionDelegateError error) {
  switch (error) {
    case InterventionDelegateError::kUnsupported:
      return InterventionError::kDelegateUnsupported;
  }
  NOTREACHED();
}

// Returns the action failure reported when a controlled tab reloads to enter
// the sustained page mode.
ActionResult MakeReloadActionResult() {
  return ActionResult(ToolExecutionResult(
      mojom::ActionResultCode::kFrameWentAway,
      /*requires_page_stabilization=*/false,
      "The page reloaded; retry with the updated observation."));
}

// Sends `observer` the snapshot of a task taken when it registered.
void SendRegistrationSnapshot(
    id<ActorTaskUpdatesObserver> observer,
    ActorTaskId task_id,
    NSString* title,
    NSString* task_update,
    ActorTaskState state,
    const std::vector<base::WeakPtr<web::WebState>>& web_states) {
  // TODO(crbug.com/501043031): Remove the check once `didRegister` is a
  // required protocol method.
  if (![observer
          respondsToSelector:@selector(didRegisterAsObserverForTaskID:taskTitle:
                                       taskUpdate:currentState:webStates:)]) {
    return;
  }

  [observer didRegisterAsObserverForTaskID:task_id
                                 taskTitle:title
                                taskUpdate:task_update
                              currentState:state
                                 webStates:web_states];
}
}  // namespace

#pragma mark - ActorTask::WaitingOnUser

ActorTask::WaitingOnUser::WaitingOnUser(uint64_t id,
                                        ActorTaskState waiting_state,
                                        ActorTaskState resumed_state,
                                        base::OnceClosure on_cancel)
    : id(id),
      waiting_state(waiting_state),
      resumed_state(resumed_state),
      on_cancel(std::move(on_cancel)) {}

ActorTask::WaitingOnUser::WaitingOnUser(WaitingOnUser&&) noexcept = default;

ActorTask::WaitingOnUser& ActorTask::WaitingOnUser::operator=(
    WaitingOnUser&&) noexcept = default;

ActorTask::WaitingOnUser::~WaitingOnUser() = default;

#pragma mark - ActorTask

ActorTask::ActorTask(ActorTaskId task_id,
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
                     std::vector<HostSuffix> preapproved_sensitive_sites)
    : task_id_(task_id),
      browser_list_(browser_list),
      title_(title),
      source_info_(source_info),
      allow_incognito_web_states_(allow_incognito_web_states),
      journal_(journal),
      tool_factory_(tool_factory),
      profile_context_resolver_(profile_context_resolver),
      policy_checker_(std::move(policy_checker)),
      on_stopped_(std::move(on_stopped)),
      on_stop_requested_(std::move(on_stop_requested)),
      preapproved_sensitive_sites_(std::move(preapproved_sensitive_sites)) {
  CHECK(journal);
  CHECK(tool_factory);
  CHECK(profile_context_resolver);
  CHECK(browser_list);
  CHECK(on_stopped_);
  CHECK(on_stop_requested_);
  // TODO(crbug.com/504704411): Allow incognito WebStates.
  CHECK(!allow_incognito_web_states_);
  engine_ = std::make_unique<ActorEngine>(/*execution_updates_delegate=*/this,
                                          /*owner_task=*/this);
  observers_ = [[PostedObserverList alloc]
      initWithProtocol:@protocol(ActorTaskUpdatesObserver)];

  // TODO(crbug.com/571205137): Inject as dependency.
  background_worker_ = std::make_unique<ActorTaskBackgroundWorker>(
      /*delegate=*/this, task_id_, *journal_);
}

ActorTask::~ActorTask() {
  InvalidateOperationAsyncWork();
  scoped_web_state_observations_.RemoveAllObservations();
  // Drop the operation and the wait without running their callbacks. Dropping
  // `pending_navigation_confirmation_callback_` makes ios/web cancel the
  // navigation.
  waiting_on_user_.reset();
  active_operation_.reset();
  ClearObservedPageContentOnWebStates();
  SetControlStateOnWebStates(ActorControlState::kInactive);

  // Stops the heartbeat and fails any live background task.
  background_worker_.reset();

  [observers_ removeAllObservers];
  observers_ = nil;
}

void ActorTask::AddObserver(id<ActorTaskUpdatesObserver> observer) {
  std::vector<base::WeakPtr<web::WebState>> web_states;
  web_states.reserve(controlled_web_states_.size());
  for (const auto& web_state_weak : controlled_web_states_) {
    if (web_state_weak) {
      web_states.push_back(web_state_weak);
    }
  }

  const ActorTaskId task_id = task_id_;
  NSString* title = base::SysUTF8ToNSString(title_);
  NSString* task_update = base::SysUTF8ToNSString(last_task_update_);
  const ActorTaskState state = state_;
  [observers_ addObserver:observer
             onRegistered:^(id<ActorTaskUpdatesObserver> target) {
               SendRegistrationSnapshot(target, task_id, title, task_update,
                                        state, web_states);
             }];
}

void ActorTask::RemoveObserver(id<ActorTaskUpdatesObserver> observer) {
  [observers_ removeObserver:observer];
}

ActorEngine& ActorTask::engine() const {
  CHECK(engine_);
  return *engine_;
}

ActorTaskState ActorTask::GetState() const {
  return state_;
}

bool ActorTask::IsCompleted() const {
  return IsTerminalState(state_);
}

void ActorTask::Act(std::vector<std::unique_ptr<ActorToolRequest>> actions,
                    const std::string& task_update,
                    PerformActionsCallback callback) {
  if (IsCompleted()) {
    ActorTaskOperation::PostActErrorReply(
        std::move(callback), mojom::ActionResultCode::kTaskWentAway);
    return;
  }
  // TODO(crbug.com/503054406): Reject `Act()` in other invalid states (e.g.
  // `kWaitingOnUser`).
  if (HasPendingOperation()) {
    constexpr mojom::ActionResultCode kRejectionCode =
        mojom::ActionResultCode::kExecutionEngineExistingAction;
    LogActRejection(*journal_, task_id_, "ActorTask::Act", kRejectionCode);
    ActorTaskOperation::PostActErrorReply(std::move(callback), kRejectionCode);
    return;
  }

  active_operation_ = ActorTaskOperation::ForAct(std::move(callback));
  // Held without executing the actions: the reply tells the caller the task
  // was paused once the user resumes it.
  if (state_ == ActorTaskState::kPausedByUser) {
    return;
  }
  switch (pending_notice_) {
    case PendingNotice::kNone:
      break;
    case PendingNotice::kPause:
      CompleteWithPauseNotice();
      return;
    case PendingNotice::kReload: {
      // An empty batch already requests a new observation.
      if (actions.empty()) {
        break;
      }
      std::vector<ActionResult> results;
      results.push_back(MakeReloadActionResult());
      active_operation_->SetActResults(std::move(results));
      WaitForLoadsOrObserve();
      return;
    }
  }

  if (!task_update.empty()) {
    last_task_update_ = task_update;
  }
  SetState(ActorTaskState::kActing);

  engine_->Act(std::move(actions),
               base::BindOnce(&ActorTask::OnActCompleted,
                              operation_weak_ptr_factory_.GetWeakPtr()));
}

bool ActorTask::HasPendingPauseNotice() const {
  return state_ == ActorTaskState::kPausedByUser ||
         pending_notice_ == PendingNotice::kPause;
}

bool ActorTask::HasPendingOperation() const {
  return active_operation_ != nullptr;
}

void ActorTask::AddControlledWebState(web::WebState* web_state) {
  if (!web_state || IsCompleted()) {
    return;
  }

  if (!std::ranges::contains(controlled_web_states_, web_state,
                             &base::WeakPtr<web::WebState>::get)) {
    LogJournalEvent(
        *journal_, GURL(), task_id_, "ActorTask::AddControlledWebState",
        {{"web_state_id", base::NumberToString(
                              web_state->GetUniqueIdentifier().identifier())}});
    controlled_web_states_.push_back(web_state->GetWeakPtr());
    scoped_web_state_observations_.AddObservation(web_state);

    // Attach a policy decider to intercept and gate implicit navigations
    // (e.g., link clicks, redirects) against origin policies.
    if (engine_) {
      policy_deciders_[web_state->GetUniqueIdentifier()] =
          std::make_unique<ActorWebStatePolicyDecider>(
              web_state, profile_context_resolver_->GetOriginGatingService(),
              engine_->GetOriginGatingCheckerId(), task_id_,
              base::BindRepeating(
                  &ActorTask::OnNavigationBlocked,
                  task_lifetime_weak_ptr_factory_.GetWeakPtr()));
    }

    if (ActorTabHelper* tab_helper = ActorTabHelper::FromWebState(web_state)) {
      tab_helper->SetControlState(ControlStateForTaskState(state_),
                                  source_info_);
    }

    background_worker_->OnWebStateAdded(web_state);

    const ActorTaskId task_id = task_id_;
    base::WeakPtr<web::WebState> weak_web_state = web_state->GetWeakPtr();
    [observers_ postNotification:^(id<ActorTaskUpdatesObserver> observers) {
      [observers actorTaskWithID:task_id didAddWebState:weak_web_state];
    }];
  }
}

void ActorTask::RemoveControlledWebState(web::WebState* web_state) {
  if (!IsControllingWebState(web_state)) {
    return;
  }
  LogJournalEvent(
      *journal_, GURL(), task_id_, "ActorTask::RemoveControlledWebState",
      {{"web_state_id",
        base::NumberToString(web_state->GetUniqueIdentifier().identifier())}});
  // Before the release, which may get the task stopped.
  background_worker_->OnWebStateRemoved(web_state);
  ReleaseWebState(web_state);
}

void ActorTask::OnProfileEnteredBackground(
    TaskBackgroundStatusQuery get_status) {
  background_worker_->OnProfileEnteredBackground(controlled_web_states_,
                                                 get_status);
}

void ActorTask::OnControlledWebStateReloaded(web::WebState* web_state) {
  const bool should_ignore = IsCompleted() || HasPendingPauseNotice() ||
                             !IsControllingWebState(web_state);
  if (should_ignore) {
    return;
  }

  // An interrupt can fail without returning a new observation. Keep the
  // notice until the next observation in that case.
  pending_notice_ = PendingNotice::kReload;
  if (!active_operation_) {
    return;
  }

  if (!active_operation_->HasReplyPayload()) {
    engine_->FailActiveBatch(mojom::ActionResultCode::kFrameWentAway);
    return;
  }

  if (active_operation_->IsObserving()) {
    active_operation_->CancelObservation();
    WaitForLoadsOrObserve();
    return;
  }

  // Join an existing wait without extending its deadline. If resumption after
  // a user decision is still queued, it will check for loads itself.
  // TODO(crbug.com/587358758): Also cover reloads that have not yet surfaced
  // in `IsLoading()` when deciding whether to start observation.
  const bool join_wait =
      !pending_loading_web_states_.empty() && web_state->IsLoading();
  if (join_wait) {
    pending_loading_web_states_.insert(web_state->GetUniqueIdentifier());
  }
}

void ActorTask::Stop(ActorTaskStoppedReason stop_reason) {
  if (IsCompleted()) {
    return;
  }
  // The task stops, so its task-wide callbacks are cancelled too.
  task_lifetime_weak_ptr_factory_.InvalidateWeakPtrs();
  // Replied first so that any reply is posted before the state transition.
  AbortOperationWork();
  if (std::unique_ptr<ActorTaskOperation> operation =
          std::move(active_operation_)) {
    operation->ReplyTaskWentAway(task_id_, *journal_);
  }
  policy_deciders_.clear();
  scoped_web_state_observations_.RemoveAllObservations();
  SetInterventionDelegate(nil);
  navigation_confirmation_callback_.Reset();
  preapproved_sensitive_sites_.clear();
  // `SetState` also clears cached observations and transitions the web states
  // to `kInactive` control state.
  SetState(TerminalStateForStopReason(stop_reason));
  // Detach controlled tabs on stop; deferred destruction only cleans up tasks
  // torn down without `Stop()`.
  controlled_web_states_.clear();

  const bool success = stop_reason == ActorTaskStoppedReason::kTaskComplete ||
                       stop_reason == ActorTaskStoppedReason::kStoppedByUser;
  background_worker_->OnStopped(success);

  std::move(on_stopped_).Run();
}

void ActorTask::Pause() {
  if (!CanBePaused()) {
    return;
  }
  pending_notice_ = PendingNotice::kPause;
  AbortOperationWork();
  SetState(ActorTaskState::kPausedByUser);
}

void ActorTask::Resume() {
  if (state_ != ActorTaskState::kPausedByUser) {
    return;
  }
  if (!active_operation_) {
    SetState(ActorTaskState::kReflecting);
    return;
  }
  CompleteWithPauseNotice();
}

void ActorTask::SetInterventionDelegate(
    id<ActorTaskInterventionDelegate> delegate) {
  intervention_delegate_ = delegate;
  if (engine_) {
    engine_->GetActorTaskFormFillingHandler()->SetInterventionDelegate(
        base::PassKey<ActorTask>(), delegate);
  }
}

void ActorTask::Interrupt(
    const InterruptRequest& request,
    InterventionResultCallback<InterruptTaskResult> on_response) {
  if (IsCompleted() || HasPendingOperation()) {
    ActorTaskOperation::PostInterruptReply(
        std::move(on_response),
        base::unexpected(InterventionError::kTaskRejected));
    return;
  }
  // Held without prompting: the reply tells the caller the task was paused
  // once the user resumes it.
  if (state_ == ActorTaskState::kPausedByUser) {
    active_operation_ =
        ActorTaskOperation::ForInterrupt(std::move(on_response));
    return;
  }
  if (!CanBeInterrupted()) {
    ActorTaskOperation::PostInterruptReply(
        std::move(on_response),
        base::unexpected(InterventionError::kTaskRejected));
    return;
  }
  if (pending_notice_ == PendingNotice::kPause) {
    active_operation_ =
        ActorTaskOperation::ForInterrupt(std::move(on_response));
    CompleteWithPauseNotice();
    return;
  }
  std::visit(
      [&](const auto& interrupt) {
        InterruptFor(interrupt, std::move(on_response));
      },
      request);
}

void ActorTask::InterruptForTool(base::PassKey<ActorEngine> pass_key) {
  if (!CanBeInterrupted()) {
    return;
  }
  tool_wait_id_ = EnterWaitingOnUser(ActorTaskState::kWaitingOnUser,
                                     ActorTaskState::kActing);
}

void ActorTask::UninterruptForTool(base::PassKey<ActorEngine> pass_key) {
  if (!tool_wait_id_) {
    return;
  }
  const ActorTaskState resumed_state =
      ExitWaitingOnUser(*std::exchange(tool_wait_id_, std::nullopt));
  ResumeAfterWaitingOnUser(resumed_state);
}

bool ActorTask::CanBeInterrupted() const {
  // TODO(crbug.com/578539528): Enforce valid state transitions with a CHECK or
  // log a signal when an unexpected interrupt occurs.
  switch (state_) {
    case ActorTaskState::kInit:
    case ActorTaskState::kActing:
    case ActorTaskState::kReflecting:
      return true;
    case ActorTaskState::kPausedByActor:
    case ActorTaskState::kPausedByUser:
    case ActorTaskState::kCancelled:
    case ActorTaskState::kFinished:
    case ActorTaskState::kWaitingOnUser:
    case ActorTaskState::kFailed:
      return false;
  }
  NOTREACHED();
}

bool ActorTask::CanObserveAct() const {
  return state_ == ActorTaskState::kActing && active_operation_ &&
         active_operation_->HasReplyPayload() &&
         !active_operation_->IsObserving();
}

bool ActorTask::HasPendingObservation() const {
  return active_operation_ && active_operation_->IsObserving();
}

template <typename ResultT>
base::OnceCallback<void(ResultT)> ActorTask::EnterWaitingOnUserWithCallback(
    ActorTaskState waiting_state,
    ActorTaskState resumed_state,
    base::OnceCallback<void(ResultT)> on_resolved,
    const base::Location& location) {
  const uint64_t wait_id = EnterWaitingOnUser(waiting_state, resumed_state);
  // Post to avoid re-entering the task; bind to the operation weak factory to
  // drop late replies after cancel or destruction.
  return base::BindPostTaskToCurrentDefault(
      base::BindOnce(&ActorTask::OnWaitingOnUserResolved<ResultT>,
                     operation_weak_ptr_factory_.GetWeakPtr(), wait_id,
                     std::move(on_resolved)),
      location);
}

template <typename ResultT>
void ActorTask::OnWaitingOnUserResolved(
    uint64_t wait_id,
    base::OnceCallback<void(ResultT)> on_resolved,
    ResultT result) {
  const ActorTaskState resumed_state = ExitWaitingOnUser(wait_id);
  ResumeAfterWaitingOnUser(resumed_state);
  std::move(on_resolved).Run(std::move(result));
}

uint64_t ActorTask::EnterWaitingOnUser(ActorTaskState waiting_state,
                                       ActorTaskState resumed_state,
                                       base::OnceClosure on_cancel) {
  CHECK(!waiting_on_user_);
  engine_->PauseOngoingActions();
  ClearPendingPageLoads();
  const uint64_t wait_id = ++next_waiting_on_user_id_;
  waiting_on_user_.emplace(wait_id, waiting_state, resumed_state,
                           std::move(on_cancel));
  SetState(waiting_state);
  return wait_id;
}

ActorTaskState ActorTask::ExitWaitingOnUser(uint64_t wait_id) {
  CHECK(waiting_on_user_);
  CHECK_EQ(state_, waiting_on_user_->waiting_state);
  CHECK_EQ(waiting_on_user_->id, wait_id);
  const ActorTaskState resumed_state = waiting_on_user_->resumed_state;
  waiting_on_user_.reset();
  SetState(resumed_state);
  return resumed_state;
}

void ActorTask::ResumeAfterWaitingOnUser(ActorTaskState resumed_state) {
  // An outbound callback run before resuming (e.g. a navigation confirmation
  // decision) may synchronously re-enter `kWaitingOnUser`, pause, or stop.
  if (state_ != resumed_state) {
    return;
  }
  engine_->DidUninterruptTask();
  if (CanObserveAct()) {
    // Post so any already-queued WebKit policy decision (e.g. posted by
    // `OriginGatingChecker::ResolveGatingDecision()`) runs before observing.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&ActorTask::WaitForLoadsOrObserveForAct,
                                  operation_weak_ptr_factory_.GetWeakPtr()));
  }
}

void ActorTask::CancelWaitingOnUser() {
  tool_wait_id_.reset();
  std::optional<WaitingOnUser> wait =
      std::exchange(waiting_on_user_, std::nullopt);
  if (wait && wait->on_cancel) {
    std::move(wait->on_cancel).Run();
  }
}

void ActorTask::InterruptFor(
    const ConfirmationInterrupt& confirmation,
    InterventionResultCallback<InterruptTaskResult> on_response) {
  if (confirmation.message.empty() || !intervention_delegate_) {
    ActorTaskOperation::PostInterruptReply(
        std::move(on_response),
        base::unexpected(InterventionError::kTaskRejected));
    return;
  }
  active_operation_ = ActorTaskOperation::ForInterrupt(std::move(on_response));
  ShowInterruptConfirmation(confirmation);
}

void ActorTask::ShowInterruptConfirmation(
    const ConfirmationInterrupt& confirmation) {
  ActorConfirmationCallback callback =
      base::CallbackToBlock(EnterWaitingOnUserWithCallback(
          ActorTaskState::kWaitingOnUser, ActorTaskState::kReflecting,
          base::BindOnce(&ActorTask::OnInterruptAnswered,
                         operation_weak_ptr_factory_.GetWeakPtr())));

  NSString* suggested_response =
      confirmation.suggested_response.empty()
          ? nil
          : base::SysUTF8ToNSString(confirmation.suggested_response);
  [intervention_delegate_ actorTask:task_id_
      requestConfirmationWithMessage:base::SysUTF8ToNSString(
                                         confirmation.message)
                   suggestedResponse:suggested_response
                            callback:callback];
}

void ActorTask::InterruptFor(
    const ClarificationInterrupt& clarification,
    InterventionResultCallback<InterruptTaskResult> on_response) {
  if (clarification.message.empty() || !intervention_delegate_) {
    ActorTaskOperation::PostInterruptReply(
        std::move(on_response),
        base::unexpected(InterventionError::kTaskRejected));
    return;
  }
  active_operation_ = ActorTaskOperation::ForInterrupt(std::move(on_response));
  ShowInterruptClarification(clarification);
}

void ActorTask::ShowInterruptClarification(
    const ClarificationInterrupt& clarification) {
  ActorClarificationCallback callback =
      base::CallbackToBlock(EnterWaitingOnUserWithCallback(
          ActorTaskState::kWaitingOnUser, ActorTaskState::kReflecting,
          base::BindOnce(&ActorTask::OnInterruptAnswered,
                         operation_weak_ptr_factory_.GetWeakPtr())));
  [intervention_delegate_ actorTask:task_id_
      requestClarificationWithMessage:base::SysUTF8ToNSString(
                                          clarification.message)
                             callback:callback];
}

void ActorTask::OnInterruptAnswered(
    InterventionDelegateResult<NSString*> result) {
  if (!result.has_value()) {
    ResolveInterrupt(base::unexpected(ToInterventionError(result.error())));
    return;
  }
  ResolveInterrupt(
      InterruptReply::Answered(base::SysNSStringToUTF8(result.value())));
}

void ActorTask::InterruptFor(
    const TakeoverInterrupt& takeover,
    InterventionResultCallback<InterruptTaskResult> on_response) {
  if (takeover.message.empty() || !intervention_delegate_) {
    ActorTaskOperation::PostInterruptReply(
        std::move(on_response),
        base::unexpected(InterventionError::kTaskRejected));
    return;
  }
  active_operation_ = ActorTaskOperation::ForInterrupt(std::move(on_response));
  StartUserTakeover(takeover.message,
                    base::BindOnce(&ActorTask::OnInterruptTakeoverResolved,
                                   operation_weak_ptr_factory_.GetWeakPtr()));
}

void ActorTask::StartUserTakeover(
    std::optional<std::string_view> prompt,
    base::OnceCallback<void(InterventionDelegateResult<void>)> on_resolved) {
  CHECK(intervention_delegate_);
  ActorTakeoverCallback completion_callback =
      base::CallbackToBlock(EnterWaitingOnUserWithCallback(
          prompt ? ActorTaskState::kWaitingOnUser
                 : ActorTaskState::kPausedByActor,
          ActorTaskState::kReflecting, std::move(on_resolved)));
  std::optional<TakeoverPrompt> takeover_prompt;
  if (prompt) {
    // Post to avoid re-entering the task; bind to the operation weak factory to
    // drop late calls after cancel or destruction.
    ProceduralBlock start_callback =
        base::CallbackToBlock(base::BindPostTaskToCurrentDefault(base::BindOnce(
            &ActorTask::OnUserTakeoverStarted,
            operation_weak_ptr_factory_.GetWeakPtr(), waiting_on_user_->id)));
    takeover_prompt.emplace(base::SysUTF8ToNSString(*prompt), start_callback);
  }
  [intervention_delegate_ actorTask:task_id_
      requestUserTakeoverWithPrompt:std::move(takeover_prompt)
                 completionCallback:completion_callback];
}

void ActorTask::OnUserTakeoverStarted(uint64_t wait_id) {
  if (!waiting_on_user_ || waiting_on_user_->id != wait_id) {
    return;
  }
  CHECK_EQ(state_, ActorTaskState::kWaitingOnUser);
  CHECK_EQ(waiting_on_user_->waiting_state, ActorTaskState::kWaitingOnUser);
  waiting_on_user_->waiting_state = ActorTaskState::kPausedByActor;
  SetState(ActorTaskState::kPausedByActor);
}

void ActorTask::OnInterruptTakeoverResolved(
    InterventionDelegateResult<void> result) {
  if (!result.has_value()) {
    ResolveInterrupt(base::unexpected(ToInterventionError(result.error())));
    return;
  }
  ResolveInterrupt(InterruptReply::TakeoverCompleted());
}

void ActorTask::ResolveInterrupt(InterventionResult<InterruptReply> result,
                                 const base::Location& location) {
  CHECK(active_operation_);
  if (!result.has_value()) {
    std::unique_ptr<ActorTaskOperation> operation =
        std::move(active_operation_);
    operation->ReplyInterruptError(result.error(), location);
    return;
  }

  active_operation_->SetInterruptReply(std::move(result).value());
  WaitForLoadsOrObserve();
}

bool ActorTask::CanBePaused() const {
  switch (state_) {
    case ActorTaskState::kInit:
    case ActorTaskState::kActing:
    case ActorTaskState::kReflecting:
    case ActorTaskState::kWaitingOnUser:
      return true;
    case ActorTaskState::kPausedByActor:
    case ActorTaskState::kPausedByUser:
    case ActorTaskState::kCancelled:
    case ActorTaskState::kFinished:
    case ActorTaskState::kFailed:
      return false;
  }
  NOTREACHED();
}

bool ActorTask::IsControllingWebState(web::WebState* web_state) const {
  if (!web_state) {
    return false;
  }

  return FindControlledWebState(controlled_web_states_,
                                web_state->GetUniqueIdentifier()) != nullptr;
}

AggregatedJournal& ActorTask::GetJournal() const {
  CHECK(journal_);
  return *journal_;
}

ActorToolFactory& ActorTask::GetToolFactory() const {
  CHECK(tool_factory_);
  return *tool_factory_;
}

const ProfileContextResolver& ActorTask::profile_context_resolver() const {
  CHECK(profile_context_resolver_);
  return *profile_context_resolver_;
}

bool ActorTask::IsWindowIdValid(int32_t window_id) {
  return GetBrowserForWindowId(window_id) != nullptr;
}

web::WebState* ActorTask::InsertWebState(
    int32_t window_id,
    const web::NavigationManager::WebLoadParams& load_params,
    bool in_background) {
  Browser* targeted_browser = GetBrowserForWindowId(window_id);
  if (!targeted_browser) {
    return nullptr;
  }

  // Position the new tab immediately to the right of the first controlled
  // WebState: the prompting tab, or the tab the task was moved to.
  return InsertWebStateInBrowser(
      targeted_browser, load_params, in_background,
      GetFirstLiveControlledWebState(controlled_web_states_));
}

// static
void ActorTask::ConfigureTabInsertion(const WebStateList& web_state_list,
                                      const web::WebState* anchor_web_state,
                                      TabInsertion::Params& params) {
  // `ControlWebState()` activates the tab once the task controls it.
  params.in_background = true;
  if (IsActorSustainedPageModeEnabled()) {
    params.sustained_page_mode = web::SustainedPageMode::kActive;
  }

  if (!anchor_web_state) {
    return;
  }

  const int anchor_index = web_state_list.GetIndexOfWebState(anchor_web_state);
  if (anchor_index == WebStateList::kInvalidIndex) {
    return;
  }

  // A tab inserted after the last tab of a group would otherwise be left out.
  if (const TabGroup* group =
          web_state_list.GetGroupOfWebStateAt(anchor_index)) {
    params.insert_in_group = true;
    params.tab_group = group->GetWeakPtr();
  }
  // An unpinned tab can't go among the pinned tabs.
  params.index = std::max(anchor_index + 1, web_state_list.pinned_tabs_count());
}

web::WebState* ActorTask::InsertWebStateInBrowser(
    Browser* browser,
    const web::NavigationManager::WebLoadParams& load_params,
    bool in_background,
    web::WebState* anchor_web_state) {
  TabInsertionBrowserAgent* insertion_agent =
      TabInsertionBrowserAgent::FromBrowser(browser);
  if (!insertion_agent) {
    return nullptr;
  }

  WebStateList* web_state_list = browser->GetWebStateList();
  TabInsertion::Params insertion_params;
  ConfigureTabInsertion(*web_state_list, anchor_web_state, insertion_params);
  web::WebState* web_state =
      insertion_agent->InsertWebState(load_params, insertion_params);
  if (!web_state) {
    return nullptr;
  }
  ControlWebState(web_state_list, web_state, in_background);
  // A tab that was never displayed does not load, nor navigate, until it is:
  // this makes a tab left in background ready for the task to act on.
  if (web_state->IsRealized()) {
    web_state->GetNavigationManager()->LoadIfNecessary();
  }
  return web_state;
}

CreateActorWebStateResult ActorTask::CreateActorWebState(
    web::WebState* initiator_web_state,
    CreateActorWebStateOptions options) {
  if (IsCompleted()) {
    return base::unexpected(mojom::ActionResultCode::kTaskWentAway);
  }
  if (HasPendingOperation()) {
    return base::unexpected(
        mojom::ActionResultCode::kExecutionEngineExistingAction);
  }
  if (HasPendingPauseNotice()) {
    return base::unexpected(mojom::ActionResultCode::kTaskPaused);
  }
  // No Browser means that `initiator_web_state` was closed, or that it is in
  // a window the task must not act in, e.g. an incognito one.
  Browser* browser = GetBrowserForWebState(initiator_web_state);
  if (!browser) {
    return base::unexpected(mojom::ActionResultCode::kNewTabCreationFailed);
  }

  LogJournalEvent(
      *journal_, GURL(), task_id_, "ActorTask::CreateActorWebState",
      {{"initiator_web_state_id",
        base::NumberToString(
            initiator_web_state->GetUniqueIdentifier().identifier())},
       {"replace_initiator", base::ToString(options.replace_initiator)}});

  base::WeakPtr<web::WebState> weak_initiator =
      initiator_web_state->GetWeakPtr();
  web::WebState* new_web_state = InsertWebStateInBrowser(
      browser, web::NavigationManager::WebLoadParams(GURL(url::kAboutBlankURL)),
      options.in_background, initiator_web_state);
  CHECK(!IsCompleted());
  if (!new_web_state) {
    return base::unexpected(mojom::ActionResultCode::kNewTabCreationFailed);
  }
  // Capture before releasing `weak_initiator`, whose control-state callback
  // could destroy `new_web_state` synchronously.
  const web::WebStateID new_id = new_web_state->GetUniqueIdentifier();
  if (options.replace_initiator && weak_initiator) {
    RemoveControlledWebState(weak_initiator.get());
  }
  return new_id;
}

bool ActorTask::allow_incognito_web_states() const {
  return allow_incognito_web_states_;
}

#pragma mark - web::WebStateObserver

void ActorTask::DidFinishNavigation(
    web::WebState* web_state,
    web::NavigationContext* navigation_context) {
  CHECK(navigation_context);
  CHECK(!IsCompleted());
  if (!navigation_context->HasCommitted()) {
    return;
  }

  const ActorTaskId task_id = task_id_;
  base::WeakPtr<web::WebState> weak_web_state = web_state->GetWeakPtr();
  [observers_ postNotification:^(id<ActorTaskUpdatesObserver> observers) {
    [observers actorTaskWithID:task_id didNavigateWebState:weak_web_state];
  }];
}

void ActorTask::DidStopLoading(web::WebState* web_state) {
  OnWebStateFinishedLoading(web_state);
}

void ActorTask::WebStateDestroyed(web::WebState* web_state) {
  ReleaseWebState(web_state);
}

#pragma mark - Private

void ActorTask::ReleaseWebState(web::WebState* web_state) {
  CHECK(!IsCompleted());
  scoped_web_state_observations_.RemoveObservation(web_state);
  policy_deciders_.erase(web_state->GetUniqueIdentifier());
  if (ActorTabHelper* tab_helper = ActorTabHelper::FromWebState(web_state)) {
    tab_helper->SetControlState(ActorControlState::kInactive);
    // `Stop()` and `Pause()` no longer reach `web_state` to clear it.
    tab_helper->ClearLastObservedPageContent();
  }
  // Pruned first so that a pending operation observed below does not observe
  // the WebState being destroyed.
  PruneDestroyedWebStates(web_state);

  // Cancel async operation work and request stop when no tab remains. Defer
  // engine cancellation to `Stop()`: cancellation destroys the active tool
  // synchronously, and `WebStateDestroyed()` runs inline when a tool closes the
  // last tab during `Execute()`.
  if (controlled_web_states_.empty()) {
    InvalidateOperationAsyncWork();
    if (on_stop_requested_) {
      std::move(on_stop_requested_).Run(ActorTaskStoppedReason::kTabDetached);
    }
    return;
  }
  OnWebStateFinishedLoading(web_state);
}

void ActorTask::SetControlStateOnWebStates(ActorControlState control_state) {
  for (const base::WeakPtr<web::WebState>& web_state_weak :
       controlled_web_states_) {
    web::WebState* web_state = web_state_weak.get();
    if (!web_state) {
      continue;
    }
    ActorTabHelper* tab_helper = ActorTabHelper::FromWebState(web_state);
    if (!tab_helper) {
      continue;
    }
    tab_helper->SetControlState(control_state, source_info_);
  }
}

void ActorTask::ClearObservedPageContentOnWebStates() {
  for (const base::WeakPtr<web::WebState>& web_state_weak :
       controlled_web_states_) {
    web::WebState* web_state = web_state_weak.get();
    if (!web_state) {
      continue;
    }
    if (ActorTabHelper* tab_helper = ActorTabHelper::FromWebState(web_state)) {
      tab_helper->ClearLastObservedPageContent();
    }
  }
}

void ActorTask::SetState(ActorTaskState new_state) {
  CHECK(!IsCompleted()) << "Transition from terminal state "
                        << ActorTaskStateToString(state_) << " to "
                        << ActorTaskStateToString(new_state);
  LogJournalEvent(*journal_, GURL(), task_id_, "ActorTask::SetState",
                  {{"current_state", ActorTaskStateToString(state_)},
                   {"new_state", ActorTaskStateToString(new_state)}});
  ActorTaskState old_state = state_;
  state_ = new_state;

  ActorControlState old_control_state = ControlStateForTaskState(old_state);
  ActorControlState new_control_state = ControlStateForTaskState(new_state);
  if (old_control_state != new_control_state) {
    if (new_control_state != ActorControlState::kActorControlled) {
      ClearObservedPageContentOnWebStates();
    }
    SetControlStateOnWebStates(new_control_state);
  }

  background_worker_->OnStateChanged(new_state);

  const ActorTaskId task_id = task_id_;
  [observers_ postNotification:^(id<ActorTaskUpdatesObserver> observers) {
    [observers actorTaskWithID:task_id
                didChangeState:new_state
                     fromState:old_state];
  }];
}

void ActorTask::InvalidateOperationAsyncWork() {
  operation_weak_ptr_factory_.InvalidateWeakPtrs();
  ClearPendingPageLoads();
  if (active_operation_) {
    active_operation_->CancelObservation();
  }
}

void ActorTask::AbortOperationWork() {
  // Invalidate first so `CancelOngoingAndPendingActions` does not call back.
  InvalidateOperationAsyncWork();
  if (active_operation_) {
    active_operation_->ClearPayload();
  }
  engine_->CancelOngoingAndPendingActions(
      ActorEngine::EngineResult::kCancelled);
  CancelWaitingOnUser();
}

void ActorTask::OnActCompleted(std::vector<ActionResult> results) {
  CHECK(active_operation_);
  if (!results.empty() && results.back().tool_result.requests_takeover()) {
    HandleToolTakeover(std::move(results));
    return;
  }
  // TODO(crbug.com/503054406): Check for tool errors.

  active_operation_->SetActResults(std::move(results));
  // Defers while `kWaitingOnUser`; `ResumeAfterWaitingOnUser()` re-enters
  // `WaitForLoadsOrObserveForAct()` once the wait ends.
  WaitForLoadsOrObserveForAct();
}

void ActorTask::HandleToolTakeover(std::vector<ActionResult> results) {
  CHECK_EQ(state_, ActorTaskState::kActing);
  CHECK(!waiting_on_user_);
  // Replace with the fallback error upfront so a raw takeover result never
  // leaks downstream.
  results.back().tool_result =
      results.back().tool_result.TakeoverFallbackResult();

  if (!intervention_delegate_) {
    LogJournalEvent(*journal_, GURL(), task_id_, "ActorTask::ToolTakeover",
                    {{"status", "no_delegate"}});
    active_operation_->SetActResults(std::move(results));
    WaitForLoadsOrObserve();
    return;
  }

  LogJournalEvent(*journal_, GURL(), task_id_, "ActorTask::ToolTakeover",
                  {{"status", "requested"}});
  StartUserTakeover(std::nullopt,
                    base::BindOnce(&ActorTask::OnToolTakeoverResolved,
                                   operation_weak_ptr_factory_.GetWeakPtr(),
                                   std::move(results)));
}

void ActorTask::OnToolTakeoverResolved(
    std::vector<ActionResult> fallback_results,
    InterventionDelegateResult<void> result) {
  CHECK(active_operation_);
  if (!result.has_value()) {
    active_operation_->SetActResults(std::move(fallback_results));
  } else {
    active_operation_->SetPausedPayload();
  }
  WaitForLoadsOrObserve();
}

void ActorTask::CompleteWithPauseNotice() {
  CHECK(active_operation_);
  CHECK_EQ(pending_notice_, PendingNotice::kPause);
  pending_notice_ = PendingNotice::kNone;
  // Like Desktop, the reply reports the pause instead of any pre-pause results,
  // as the user may have changed the page.
  active_operation_->SetPausedPayload();
  // Leave `kPausedByUser` before waiting so tabs and observers reflect actor
  // control even if observation waits for a loading page.
  if (state_ != ActorTaskState::kReflecting) {
    SetState(ActorTaskState::kReflecting);
  }
  WaitForLoadsOrObserve();
}

void ActorTask::WaitForLoadsOrObserveForAct() {
  if (!CanObserveAct()) {
    return;
  }
  WaitForLoadsOrObserve();
}

void ActorTask::WaitForLoadsOrObserve() {
  CHECK(active_operation_);
  CHECK(!waiting_on_user_);
  CHECK(!active_operation_->IsObserving());
  CHECK(!load_timeout_timer_.IsRunning());
  if (TrackLoadingWebStates()) {
    StartPageLoadTimeout();
    return;
  }
  ObserveForOperation();
}

bool ActorTask::TrackLoadingWebStates() {
  for (const auto& weak_web_state : controlled_web_states_) {
    web::WebState* web_state = weak_web_state.get();
    if (web_state && web_state->IsLoading()) {
      pending_loading_web_states_.insert(web_state->GetUniqueIdentifier());
    }
  }

  return !pending_loading_web_states_.empty();
}

void ActorTask::StartPageLoadTimeout() {
  load_timeout_timer_.Start(
      FROM_HERE, kPageLoadTimeout,
      base::BindOnce(&ActorTask::OnPageLoadedTimeout,
                     operation_weak_ptr_factory_.GetWeakPtr()));
}

void ActorTask::ClearPendingPageLoads() {
  pending_loading_web_states_.clear();
  load_timeout_timer_.Stop();
}

void ActorTask::ObserveForOperation() {
  CHECK(active_operation_);
  CHECK(!waiting_on_user_);
  CHECK(!active_operation_->IsObserving());

  // An observation for either `Act()` or `Interrupt()` supersedes the page
  // context invalidated by a reload between operations.
  pending_notice_ = PendingNotice::kNone;

  // Like Desktop, the task observes the tab in `kReflecting`.
  if (state_ != ActorTaskState::kReflecting) {
    SetState(ActorTaskState::kReflecting);
  }

  // TODO(crbug.com/505080093): Observe every controlled WebState instead of
  // only the first live one.
  web::WebState* web_state =
      GetFirstLiveControlledWebState(controlled_web_states_);
  if (!web_state) {
    ReplyToOperation();
    return;
  }

  active_operation_->StartObservation(
      task_id_, *journal_, web_state,
      base::BindOnce(&ActorTask::ReplyToOperation,
                     operation_weak_ptr_factory_.GetWeakPtr()));
}

void ActorTask::ReplyToOperation() {
  CHECK(active_operation_);
  // Detached before replying so a new operation issued from the callback is
  // accepted.
  std::unique_ptr<ActorTaskOperation> operation = std::move(active_operation_);
  operation->Reply(task_id_, *journal_);
}

void ActorTask::OnWebStateFinishedLoading(web::WebState* web_state) {
  if (!pending_loading_web_states_.erase(web_state->GetUniqueIdentifier())) {
    return;
  }
  CHECK(!waiting_on_user_);

  if (!pending_loading_web_states_.empty()) {
    return;
  }

  // Stop the timeout and observe the tab since no more tracked WebStates are
  // still loading.
  load_timeout_timer_.Stop();
  ObserveForOperation();
}

void ActorTask::OnPageLoadedTimeout() {
  pending_loading_web_states_.clear();
  ObserveForOperation();
}

void ActorTask::OnWillExecuteTool(ToolType tool_type,
                                  web::WebStateID web_state_id) {
  background_worker_->OnWillExecuteTool();

  const ActorTaskId task_id = task_id_;
  NSString* task_update = base::SysUTF8ToNSString(last_task_update_);
  base::WeakPtr<web::WebState> weak_web_state =
      FindControlledWebState(controlled_web_states_, web_state_id);
  [observers_ postNotification:^(id<ActorTaskUpdatesObserver> observers) {
    [observers actorTaskWithID:task_id
               willExecuteTool:tool_type
                    taskUpdate:task_update
                    onWebState:weak_web_state];
  }];
}

Browser* ActorTask::GetBrowserForWindowId(int32_t window_id) const {
  for (Browser* browser : browser_list_->BrowsersOfType(
           AllowedBrowserType(allow_incognito_web_states_))) {
    ActorBrowserAgent* agent = ActorBrowserAgent::FromBrowser(browser);
    if (agent &&
        agent->browser_id() == SessionID::FromSerializedValue(window_id)) {
      return browser;
    }
  }
  return nullptr;
}

Browser* ActorTask::GetBrowserForWebState(web::WebState* web_state) const {
  if (!web_state) {
    return nullptr;
  }
  return FindBrowserAndIndex(web_state->GetUniqueIdentifier(),
                             browser_list_->BrowsersOfType(AllowedBrowserType(
                                 allow_incognito_web_states_)))
      .browser;
}

void ActorTask::ControlWebState(WebStateList* web_state_list,
                                web::WebState* web_state,
                                bool in_background) {
  AddControlledWebState(web_state);
  if (in_background) {
    return;
  }
  // Activating an invalid index would deactivate the active WebState.
  const int index = web_state_list->GetIndexOfWebState(web_state);
  CHECK_NE(index, WebStateList::kInvalidIndex);
  web_state_list->ActivateWebStateAt(index);
}

void ActorTask::PruneDestroyedWebStates(web::WebState* destroying_web_state) {
  std::erase_if(controlled_web_states_,
                [destroying_web_state](
                    const base::WeakPtr<web::WebState>& weak_web_state) {
                  return !weak_web_state ||
                         weak_web_state.get() == destroying_web_state;
                });
}

void ActorTask::OnNavigationBlocked(mojom::ActionResultCode code) {
  if (engine_) {
    engine_->FailCurrentTool(code);
  }
  if (active_operation_ && CanOverrideActResultInState(state_)) {
    active_operation_->OverrideLastActResult(code);
  }
}

void ActorTask::SetNavigationConfirmationCallback(
    NavigationConfirmationCallback callback) {
  navigation_confirmation_callback_ = std::move(callback);
}

void ActorTask::ConfirmNavigationToOrigin(
    const url::Origin& navigation_origin,
    NavigationConfirmationDecisionCallback callback) {
  if (!navigation_confirmation_callback_ || IsCompleted()) {
    std::move(callback).Run(false);
    return;
  }
  NavigationConfirmationDecisionCallback guarded_callback = base::BindOnce(
      [](base::WeakPtr<ActorTask> weak_self,
         NavigationConfirmationDecisionCallback inner_callback,
         bool permission_granted) {
        std::move(inner_callback)
            .Run(weak_self && weak_self->navigation_confirmation_callback_ &&
                 !weak_self->IsCompleted() && permission_granted);
      },
      task_lifetime_weak_ptr_factory_.GetWeakPtr(), std::move(callback));
  // Posted so that a callback completing synchronously never re-enters the
  // task.
  navigation_confirmation_callback_.Run(
      navigation_origin,
      base::BindPostTaskToCurrentDefault(std::move(guarded_callback)));
}

void ActorTask::RequestUserConfirmationForNavigation(
    const url::Origin& navigation_origin,
    bool for_blocklisted_origin,
    UserConfirmationDialogDecisionCallback callback) {
  if (state_ != ActorTaskState::kActing) {
    std::move(callback).Run(UserConfirmationDialogDecision::kDenied);
    return;
  }
  // TODO(crbug.com/587946751): Move pre-approved sensitive-site handling into
  // `EvaluateSensitiveUrl()` after crrev.com/c/9020425 lands so uncached
  // redirects still flow through Origin Critic.
  if (for_blocklisted_origin &&
      std::ranges::any_of(preapproved_sensitive_sites_,
                          [&](const HostSuffix& suffix) {
                            return suffix.Matches(navigation_origin);
                          }) &&
      IsActorSkipPreapprovedSensitiveSiteConfirmationEnabled()) {
    LogJournalEvent(*journal_, navigation_origin.GetURL(), task_id_,
                    "ActorTask::AutoApprovePreapprovedSensitiveSite", {});
    std::move(callback).Run(UserConfirmationDialogDecision::kAutoApproved);
    return;
  }
  if (!intervention_delegate_) {
    std::move(callback).Run(UserConfirmationDialogDecision::kDenied);
    return;
  }

  CHECK(!pending_navigation_confirmation_callback_);

  pending_navigation_confirmation_callback_ = std::move(callback);

  std::u16string formatted_origin =
      url_formatter::FormatOriginForSecurityDisplay(
          navigation_origin, url_formatter::SchemeDisplay::OMIT_HTTP_AND_HTTPS);

  const uint64_t wait_id = EnterWaitingOnUser(
      ActorTaskState::kWaitingOnUser, ActorTaskState::kActing,
      base::BindOnce(&ActorTask::CancelPendingNavigationConfirmation,
                     base::Unretained(this)));
  // Post to a static helper so `decision_callback` runs without `ActorTask` on
  // the stack, in the same turn that exits `kWaitingOnUser` and resumes the
  // engine.
  ActorNavigationConfirmationCallback delegate_callback =
      base::CallbackToBlock(base::BindPostTaskToCurrentDefault(
          base::BindOnce(&ActorTask::OnNavigationUserConfirmationResolved,
                         operation_weak_ptr_factory_.GetWeakPtr(), wait_id)));

  [intervention_delegate_ actorTask:task_id_
      requestNavigationConfirmationForDomain:base::SysUTF16ToNSString(
                                                 formatted_origin)
                                    callback:delegate_callback];
}

// static
void ActorTask::OnNavigationUserConfirmationResolved(
    base::WeakPtr<ActorTask> weak_self,
    uint64_t wait_id,
    InterventionDelegateResult<bool> result) {
  if (!weak_self) {
    return;
  }
  CHECK(weak_self->pending_navigation_confirmation_callback_);

  UserConfirmationDialogDecisionCallback decision_callback =
      std::move(weak_self->pending_navigation_confirmation_callback_);
  const bool permission_granted = result.value_or(false);

  const ActorTaskState resumed_state = weak_self->ExitWaitingOnUser(wait_id);
  std::move(decision_callback)
      .Run(permission_granted ? UserConfirmationDialogDecision::kApprovedByUser
                              : UserConfirmationDialogDecision::kDenied);
  if (!weak_self) {
    return;
  }
  if (!permission_granted) {
    weak_self->OnNavigationBlocked(
        mojom::ActionResultCode::kTriggeredNavigationBlocked);
  }
  weak_self->ResumeAfterWaitingOnUser(resumed_state);
}

void ActorTask::CancelPendingNavigationConfirmation() {
  CHECK(pending_navigation_confirmation_callback_);
  // Posted so external callers never re-enter the task mid-`Pause()`/`Stop()`.
  // Skip `OnNavigationBlocked()`; the engine is cancelled and results are
  // dropped.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(std::move(pending_navigation_confirmation_callback_),
                     UserConfirmationDialogDecision::kDenied));
}

#pragma mark - ActorTaskBackgroundWorker::TaskStateDelegate

ActorTaskState ActorTask::GetTaskState() const {
  return state_;
}

const std::string& ActorTask::GetTaskTitle() const {
  return title_;
}

const std::string& ActorTask::GetLastTaskUpdate() const {
  return last_task_update_;
}

}  // namespace actor
