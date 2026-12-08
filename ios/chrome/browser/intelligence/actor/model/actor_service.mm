// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/model/actor_service.h"

#import <optional>
#import <set>
#import <utility>

#import "base/barrier_callback.h"
#import "base/base64.h"
#import "base/check.h"
#import "base/functional/bind.h"
#import "base/location.h"
#import "base/task/sequenced_task_runner.h"
#import "base/types/expected.h"
#import "components/actor/core/aggregated_journal.h"
#import "components/actor/core/journal_details_builder.h"
#import "components/actor/core/task_source_info.h"
#import "components/actor/public/mojom/actor_types.mojom.h"
#import "components/optimization_guide/core/hints/optimization_guide_decider.h"
#import "components/optimization_guide/proto/features/actions_data.pb.h"
#import "components/optimization_guide/proto/hints.pb.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_engine.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_enterprise_policy_checker_ios.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_task.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_task_background_worker.h"
#import "ios/chrome/browser/intelligence/actor/model/posted_observer_list.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_intervention_delegate.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_lifecycle_observer.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_options.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"
#import "ios/chrome/browser/intelligence/actor/public/enterprise_policy_checker.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/actor_tool_factory.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/actor_tool_request.h"
#import "ios/chrome/browser/intelligence/actor/tools/public/actor_tool_types.h"
#import "ios/chrome/browser/intelligence/actor/tools/utils/actor_tool_utils.h"
#import "ios/chrome/browser/intelligence/actor/tools/utils/logging_util.h"
#import "ios/chrome/browser/intelligence/actor/tools/utils/profile_context_resolver.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_wrapper.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_wrapper_config.h"
#import "ios/chrome/browser/shared/model/browser/browser_list.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/browser_util.h"
#import "ios/web/public/web_state.h"
#import "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace actor {

namespace {

// Returns the code of the first failed action in `results`, or `kOk` if every
// action succeeded.
mojom::ActionResultCode GetFirstFailedActionResultCode(
    const std::vector<ActionResult>& results) {
  for (const ActionResult& result : results) {
    if (!result.tool_result.IsOk()) {
      return result.tool_result.code();
    }
  }
  return mojom::ActionResultCode::kOk;
}

// Serializes and logs the given batch of `actions` as an Actions proto
// associated with `task_id` to `journal` for Protoshop inspection and Perfetto
// tracing.
void LogActionsProto(
    AggregatedJournal* journal,
    ActorTaskId task_id,
    const std::vector<optimization_guide::proto::Action>& actions,
    const absl::flat_hash_set<url::Origin>& added_writable_mainframe_origins) {
  if (!journal) {
    return;
  }
  optimization_guide::proto::Actions actions_proto;
  actions_proto.set_task_id(task_id.value());
  actions_proto.mutable_actions()->Reserve(actions.size());
  for (const auto& action : actions) {
    *actions_proto.add_actions() = action;
  }
  if (!added_writable_mainframe_origins.empty()) {
    auto* origins_proto = actions_proto.mutable_task_metadata()
                              ->mutable_security()
                              ->mutable_added_writable_mainframe_origins();
    origins_proto->Reserve(added_writable_mainframe_origins.size());
    for (const url::Origin& origin : added_writable_mainframe_origins) {
      origins_proto->Add(origin.Serialize());
    }
  }
  journal->LogProto(GURL(), task_id, "PerformActions", /*details=*/{},
                    actions_proto,
                    "chrome_intelligence_proto_features.Actions");
}

// Returns a `PerformActionsResult` with a single `code` result.
PerformActionsResult MakePerformActionsResult(mojom::ActionResultCode code) {
  PerformActionsResult result;
  result.action_results = MakeActionResults(code);
  return result;
}

// Returns the first live WebState controlled by `task`, or null.
// TODO(crbug.com/505080093): Remove once acts and interrupts observe every
// controlled WebState.
web::WebState* GetFirstLiveControlledWebState(const ActorTask& task) {
  for (const auto& weak_web_state : task.controlled_web_states()) {
    if (web::WebState* web_state = weak_web_state.get()) {
      return web_state;
    }
  }
  return nullptr;
}

}  // namespace

template <typename Method, typename... Args>
void ActorService::EnqueueCommand(const base::Location& location,
                                  Method method,
                                  Args&&... args) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      location,
      base::BindOnce(method, weak_this_, std::forward<Args>(args)...));
}

void ActorService::PostReply(base::OnceClosure reply,
                             const base::Location& location) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      location,
      base::BindOnce(&ActorService::RunReply, weak_this_, std::move(reply)));
}

void ActorService::RunReply(base::OnceClosure reply) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::move(reply).Run();
}

ActorService::ActorService(ProfileIOS* profile)
    : tool_factory_(std::make_unique<ActorToolFactory>(profile)),
      profile_context_resolver_(
          std::make_unique<ProfileContextResolver>(profile)),
      journal_(std::make_unique<AggregatedJournal>()),
      policy_checker_(std::make_unique<ActorEnterprisePolicyCheckerIOS>(
          profile ? profile->GetPrefs() : nullptr,
          profile_context_resolver_->GetManagementService(),
          profile_context_resolver_->GetIdentityManager())),
      lifecycle_observers_([[PostedObserverList alloc]
          initWithProtocol:@protocol(ActorTaskLifecycleObserver)]) {
  CHECK(tool_factory_);
  CHECK(profile_context_resolver_);
  weak_this_ = weak_ptr_factory_.GetWeakPtr();
  if (optimization_guide::OptimizationGuideDecider* optimization_guide_decider =
          profile_context_resolver_->GetOptimizationGuideDecider()) {
    optimization_guide_decider->RegisterOptimizationTypes(
        {optimization_guide::proto::GLIC_ACTION_PAGE_BLOCK});
  }
}

ActorService::~ActorService() {
  Shutdown();
}

void ActorService::Shutdown() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (IsShutDown()) {
    return;
  }
  // No command, reply or lifecycle notification runs after `Shutdown()`:
  // queued and pending ones are dropped, as are the ones issued afterwards.
  weak_ptr_factory_.InvalidateWeakPtrsAndDoom();
  task_policy_subscriptions_.clear();
  [lifecycle_observers_ removeAllObservers];
  pending_observations_.clear();
  // TODO(crbug.com/568342921): Gracefully cleanup tasks.
  active_tasks_.clear();
  pending_delete_tasks_.clear();
  policy_checker_.reset();
  profile_context_resolver_.reset();
}

ActorTaskId ActorService::CreateTask(ActorTaskOptions options) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(IsActorEnabled());
  CHECK(!IsShutDown());
  const bool can_act_on_web =
      options.policy_checker && options.policy_checker->CanActOnWeb();
  if (!can_act_on_web) {
    journal_->Log(GURL(), ActorTaskId(), "ActorService::CreateTask",
                  JournalDetailsBuilder()
                      .AddError("Blocked by enterprise policy")
                      .Build());
    // TODO(crbug.com/567036075): Signal task creation failure to callers and
    // handle tasks not created properly at the caller level.
    return ActorTaskId();
  }

  const ActorTaskId task_id = next_task_id_.GenerateNextId();
  base::CallbackListSubscription policy_subscription =
      options.policy_checker->AddCanActOnWebChangedCallback(base::BindRepeating(
          &ActorService::OnTaskCanActOnWebChanged, weak_this_, task_id));
  BrowserList* browser_list = profile_context_resolver_->GetBrowserList();
  auto task = std::make_unique<ActorTask>(
      task_id, options.title, options.source_info,
      options.allow_incognito_web_states, journal_.get(), tool_factory_.get(),
      profile_context_resolver_.get(), browser_list,
      std::move(options.policy_checker),
      base::BindOnce(&ActorService::OnTaskStopped, weak_this_, task_id));

  active_tasks_[task_id] = std::move(task);
  task_policy_subscriptions_[task_id] = std::move(policy_subscription);
  // Extracted so the posted block captures only `TaskSourceInfo` instead of
  // the full `options` struct.
  const TaskSourceInfo source = std::move(options.source_info);
  [lifecycle_observers_
      postNotification:^(id<ActorTaskLifecycleObserver> observers) {
        [observers actorServiceDidStartTaskWithID:task_id sourceInfo:source];
      }];
  return task_id;
}

void ActorService::PerformActions(
    ActorTaskId task_id,
    std::vector<optimization_guide::proto::Action> actions,
    std::string task_update,
    absl::flat_hash_set<url::Origin> added_writable_mainframe_origins,
    PerformActionsCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(IsActorEnabled());

  EnqueueCommand(FROM_HERE, &ActorService::DoPerformActions, task_id,
                 std::move(actions), std::move(task_update),
                 std::move(added_writable_mainframe_origins),
                 std::move(callback));
}

void ActorService::PauseTask(ActorTaskId task_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  EnqueueCommand(FROM_HERE, &ActorService::DoPauseTask, task_id);
}

void ActorService::ResumeTask(ActorTaskId task_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  EnqueueCommand(FROM_HERE, &ActorService::DoResumeTask, task_id);
}

void ActorService::SetTaskInterventionDelegate(
    ActorTaskId task_id,
    id<ActorTaskInterventionDelegate> delegate) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ActorTask* task = FindActiveTask(task_id)) {
    task->SetInterventionDelegate(delegate);
  }
}

void ActorService::SetNavigationConfirmationCallback(
    ActorTaskId task_id,
    NavigationConfirmationCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ActorTask* task = FindActiveTask(task_id)) {
    task->SetNavigationConfirmationCallback(std::move(callback));
  }
}

void ActorService::InterruptTask(
    ActorTaskId task_id,
    InterruptRequest request,
    InterventionResultCallback<InterruptTaskResult> callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  EnqueueCommand(FROM_HERE, &ActorService::DoInterruptTask, task_id,
                 std::move(request), std::move(callback));
}

void ActorService::StopTask(ActorTaskId task_id,
                            ActorTaskStoppedReason reason,
                            base::OnceClosure callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  EnqueueCommand(FROM_HERE, &ActorService::DoStopTask, task_id, reason,
                 std::move(callback));
}

void ActorService::StopTaskControllingWebState(web::WebState* web_state,
                                               ActorTaskStoppedReason reason) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!web_state) {
    return;
  }
  // A WebState is meant to be controlled by a single task, but this is not
  // enforced yet: until then, every task controlling it is stopped.
  // TODO(crbug.com/592706874): Stop at the first task once it is enforced.
  // The task is only looked up here: `StopTask()` enqueues the command.
  for (const auto& [task_id, task] : active_tasks_) {
    if (task->IsControllingWebState(web_state)) {
      StopTask(task_id, reason);
    }
  }
}

bool ActorService::AddTaskUpdatesObserver(
    ActorTaskId task_id,
    id<ActorTaskUpdatesObserver> observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(observer);
  auto it = active_tasks_.find(task_id);
  if (it == active_tasks_.end()) {
    return false;
  }
  it->second->AddObserver(observer);
  return true;
}

void ActorService::RemoveTaskUpdatesObserver(
    ActorTaskId task_id,
    id<ActorTaskUpdatesObserver> observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  for (const auto* tasks : {&active_tasks_, &pending_delete_tasks_}) {
    if (auto it = tasks->find(task_id); it != tasks->end()) {
      it->second->RemoveObserver(observer);
    }
  }
}

void ActorService::AddTaskLifecycleObserver(
    id<ActorTaskLifecycleObserver> observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(observer);
  [lifecycle_observers_ addObserver:observer];
}

void ActorService::RemoveTaskLifecycleObserver(
    id<ActorTaskLifecycleObserver> observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  [lifecycle_observers_ removeObserver:observer];
}

std::optional<ActorTaskState> ActorService::GetActiveTaskState() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (active_tasks_.empty()) {
    return std::nullopt;
  }
  return active_tasks_.rbegin()->second->GetState();
}

web::WebState* ActorService::GetWebStateForID(web::WebStateID web_state_id,
                                              ActorTaskId task_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ActorTask* task = FindActiveTask(task_id);
  if (!task) {
    return nullptr;
  }

  for (const auto& weak_ptr : task->controlled_web_states()) {
    if (weak_ptr && weak_ptr->GetUniqueIdentifier() == web_state_id) {
      return weak_ptr.get();
    }
  }

  return nullptr;
}

void ActorService::AddControlledWebState(ActorTaskId task_id,
                                         web::WebState* web_state) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(IsActorEnabled());

  if (ActorTask* task = FindActiveTask(task_id)) {
    task->AddControlledWebState(web_state);
  }
}

std::vector<base::WeakPtr<ActorTaskBackgroundWorker>>
ActorService::GetWeakTaskBackgroundWorkers() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::vector<base::WeakPtr<ActorTaskBackgroundWorker>> workers;
  workers.reserve(active_tasks_.size());
  for (const auto& [task_id, task] : active_tasks_) {
    workers.push_back(task->background_worker()->GetWeakPtr());
  }
  return workers;
}

bool ActorService::CanActOnWeb() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return policy_checker_ && policy_checker_->CanActOnWeb();
}

EnterprisePolicyChecker* ActorService::policy_checker() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return policy_checker_.get();
}

#pragma mark - Private

ActorTask* ActorService::FindActiveTask(ActorTaskId task_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = active_tasks_.find(task_id);
  return it == active_tasks_.end() ? nullptr : it->second.get();
}

void ActorService::DoPerformActions(
    ActorTaskId task_id,
    std::vector<optimization_guide::proto::Action> actions,
    std::string task_update,
    const absl::flat_hash_set<url::Origin>& added_writable_mainframe_origins,
    PerformActionsCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  LogActionsProto(journal_.get(), task_id, actions,
                  added_writable_mainframe_origins);

  ActorTask* task = FindActiveTask(task_id);
  if (!task) {
    PostReply(base::BindOnce(
        std::move(callback),
        MakePerformActionsResult(mojom::ActionResultCode::kTaskWentAway)));
    return;
  }

  const base::WeakPtr<EnterprisePolicyChecker>& policy_checker =
      task->policy_checker();
  const bool can_act_on_web = policy_checker && policy_checker->CanActOnWeb();
  if (!can_act_on_web) {
    constexpr mojom::ActionResultCode kRejectionCode =
        mojom::ActionResultCode::kActionsBlockedByEnterprisePolicy;
    LogActRejection(*journal_, task_id, "ActorService::PerformActions",
                    kRejectionCode);
    PostReply(base::BindOnce(std::move(callback),
                             MakePerformActionsResult(kRejectionCode)));
    return;
  }

  // Reject before `AddControlledWebStates`, so that a rejected request does not
  // leave its target WebStates controlled by the task.
  // TODO(crbug.com/568338837): Rely on the `ActorTask::Act()` check once the
  // task registers its controlled WebStates.
  if (task->HasPendingOperation()) {
    constexpr mojom::ActionResultCode kRejectionCode =
        mojom::ActionResultCode::kExecutionEngineExistingAction;
    LogActRejection(*journal_, task_id, "ActorService::PerformActions",
                    kRejectionCode);
    PostReply(base::BindOnce(std::move(callback),
                             MakePerformActionsResult(kRejectionCode)));
    return;
  }

  std::vector<std::unique_ptr<ActorToolRequest>> tool_requests;
  tool_requests.reserve(actions.size());
  for (const auto& action : actions) {
    tool_requests.push_back(std::make_unique<ActorToolRequest>(action));
  }

  // Resolve and register target WebStates from requests before execution.
  // TODO(crbug.com/568338837): Skip both for requests held while paused or
  // replied `kTaskPaused`, as their actions are not executed.
  AddControlledWebStates(task, tool_requests);

  task->engine().AddWritableMainframeOrigins(added_writable_mainframe_origins);

  task->Act(std::move(tool_requests), task_update,
            base::BindOnce(&ActorService::OnActCompleted, weak_this_, task_id,
                           std::move(callback)));
}

void ActorService::StartTabObservation(ActorTaskId task_id,
                                       web::WebState* web_state,
                                       TabObservationCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(web_state);
  const GURL last_committed_url = web_state->GetLastCommittedURL();
  std::unique_ptr<AggregatedJournal::PendingAsyncEntry> journal_entry =
      journal_->CreatePendingAsyncEntry(
          last_committed_url, task_id, MakeBrowserTrackUUID(task_id),
          "RequestTabObservation", /*details=*/{});

  // Includes Autofill annotations and paid content markers, like desktop.
  // Cross-site frames stay excluded: they are redacted in the APC and
  // recorded in `ScreenshotInfo.iframe_info` for server-side blackout.
  // TODO(crbug.com/590593880): Include cross-site frames, like desktop, once
  // `ScreenshotInfo.iframe_info` covers all grafted iframes, so the server can
  // still black out cross-site frames in the screenshot.
  PageContextWrapperConfigBuilder builder;
  builder.SetDefaultRichExtraction(true);
  builder.SetUseRichExtractionWithActionable(true);
  builder.SetIncludeSameSiteOnly(true);
  builder.SetExtractAutofill(true);
  builder.SetSnapshotCachePolicy(
      PageContextWrapperConfig::SnapshotCachePolicy::kBypassCache);
  PageContextWrapperConfig config = builder.Build();

  web::WebStateID web_state_id = web_state->GetUniqueIdentifier();

  PageContextWrapper* page_context_wrapper = [[PageContextWrapper alloc]
        initWithWebState:web_state
                  config:config
      completionCallback:base::BindOnce(
                             &ActorService::OnPageContextExtractionComplete,
                             weak_this_, web_state_id, last_committed_url,
                             std::move(journal_entry), std::move(callback))];

  pending_observations_[web_state_id] = page_context_wrapper;

  [page_context_wrapper setShouldGetAnnotatedPageContent:YES];
  [page_context_wrapper setShouldGetSnapshot:YES];
  [page_context_wrapper populatePageContextFieldsAsyncWithTimeout:
                            GetActorTabObservationPageContextTimeout()];
}

void ActorService::DoInterruptTask(
    ActorTaskId task_id,
    InterruptRequest request,
    InterventionResultCallback<InterruptTaskResult> callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ActorTask* task = FindActiveTask(task_id);
  if (!task) {
    PostReply(base::BindOnce(
        std::move(callback),
        InterventionResult<InterruptTaskResult>(
            base::unexpected(InterventionError::kTaskWentAway))));
    return;
  }
  task->Interrupt(
      request, base::BindOnce(&ActorService::OnInterruptCompleted, weak_this_,
                              task_id, std::move(callback)));
}

void ActorService::OnInterruptCompleted(
    ActorTaskId task_id,
    InterventionResultCallback<InterruptTaskResult> callback,
    InterventionResult<InterruptReply> result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // `ActorTask` already posted `result`, so reply without `PostReply()`.
  // Check the task first so a stop beats a posted answer or delegate error.
  ActorTask* task = FindActiveTask(task_id);
  if (!task) {
    std::move(callback).Run(base::unexpected(InterventionError::kTaskWentAway));
    return;
  }
  if (!result.has_value()) {
    std::move(callback).Run(base::unexpected(result.error()));
    return;
  }
  web::WebState* web_state = GetFirstLiveControlledWebState(*task);
  if (!web_state) {
    std::move(callback).Run(InterruptTaskResult(std::move(result).value(),
                                                /*observation=*/nullptr));
    return;
  }
  StartTabObservation(
      task_id, web_state,
      base::BindOnce(&ActorService::OnInterruptObservationComplete, weak_this_,
                     task_id, web_state->GetUniqueIdentifier(),
                     std::move(result).value(), std::move(callback)));
}

void ActorService::OnInterruptObservationComplete(
    ActorTaskId task_id,
    web::WebStateID web_state_id,
    InterruptReply reply,
    InterventionResultCallback<InterruptTaskResult> callback,
    PageContextWrapperCallbackResponse page_context_response) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!FindActiveTask(task_id)) {
    std::move(callback).Run(base::unexpected(InterventionError::kTaskWentAway));
    return;
  }
  std::move(callback).Run(InterruptTaskResult(
      std::move(reply), std::make_unique<TabObservationResponse>(
                            web_state_id, std::move(page_context_response),
                            /*web_state_exists=*/true)));
}

void ActorService::DoPauseTask(ActorTaskId task_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ActorTask* task = FindActiveTask(task_id)) {
    task->Pause();
  }
}

void ActorService::DoResumeTask(ActorTaskId task_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ActorTask* task = FindActiveTask(task_id)) {
    task->Resume();
  }
}

void ActorService::DoStopTask(ActorTaskId task_id,
                              ActorTaskStoppedReason reason,
                              base::OnceClosure callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ActorTask* task = FindActiveTask(task_id)) {
    task->Stop(reason);
  }
  if (callback) {
    PostReply(std::move(callback));
  }
}

void ActorService::NotifyTaskStopped(const ActorTask& task) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const ActorTaskId task_id = task.task_id();
  const TaskSourceInfo source = task.source_info();
  const ActorTaskState final_state = task.GetState();
  [lifecycle_observers_
      postNotification:^(id<ActorTaskLifecycleObserver> observers) {
        [observers actorServiceDidStopTaskWithID:task_id
                                      sourceInfo:source
                                      finalState:final_state];
      }];
}

void ActorService::OnPageContextExtractionComplete(
    web::WebStateID web_state_id,
    const GURL& last_committed_url,
    std::unique_ptr<AggregatedJournal::PendingAsyncEntry> pending_journal_entry,
    TabObservationCallback callback,
    PageContextWrapperCallbackResponse response) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  pending_observations_.erase(web_state_id);

  if (pending_journal_entry) {
    if (!response.has_value() || !response.value()) {
      pending_journal_entry->EndEntry(
          JournalDetailsBuilder()
              .AddError("Failed to extract page context")
              .Build());
    } else {
      const optimization_guide::proto::PageContext& page_context =
          *response.value();
      if (page_context.has_annotated_page_content()) {
        const auto& apc = page_context.annotated_page_content();
        std::vector<uint8_t> buffer(apc.ByteSizeLong());
        if (apc.SerializeToArray(buffer.data(), buffer.size())) {
          pending_journal_entry->GetJournal().LogAnnotatedPageContent(
              last_committed_url, pending_journal_entry->GetTaskId(), buffer);
        }
      }
      if (page_context.has_tab_screenshot()) {
        std::optional<std::vector<uint8_t>> decoded_screenshot =
            base::Base64Decode(page_context.tab_screenshot());
        if (decoded_screenshot.has_value()) {
          pending_journal_entry->GetJournal().LogScreenshot(
              last_committed_url, pending_journal_entry->GetTaskId(),
              "image/png", *decoded_screenshot,
              /*iframe_data=*/std::nullopt);
        }
      }
      pending_journal_entry->EndEntry({});
    }
  }

  // TODO(crbug.com/578549018): Reply a dedicated error, matching Desktop's
  // `kWebContentsWentAway`, when the WebState is destroyed during the
  // extraction.
  std::move(callback).Run(std::move(response));
}

void ActorService::OnTaskStopped(ActorTaskId task_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  task_policy_subscriptions_.erase(task_id);
  auto node = active_tasks_.extract(task_id);
  CHECK(!node.empty());
  const ActorTask& task = *node.mapped();
  NotifyTaskStopped(task);
  pending_delete_tasks_.insert(std::move(node));
  // Destruction is enqueued since the task is still on the call stack.
  EnqueueCommand(FROM_HERE, &ActorService::FinishStoppedTask, task_id);
}

void ActorService::FinishStoppedTask(ActorTaskId task_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  pending_delete_tasks_.erase(task_id);
}

void ActorService::OnActObservationsComplete(
    ActorTaskId task_id,
    std::unique_ptr<AggregatedJournal::PendingAsyncEntry> observation_entry,
    PerformActionsCallback callback,
    PerformActionsResult result,
    std::vector<std::unique_ptr<TabObservationResponse>> contexts) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // End the slice before replying so it only covers the observation.
  observation_entry->EndEntry(/*details=*/{});
  if (!FindActiveTask(task_id)) {
    std::move(callback).Run(
        MakePerformActionsResult(mojom::ActionResultCode::kTaskWentAway));
    return;
  }
  result.page_contexts = std::move(contexts);
  std::move(callback).Run(std::move(result));
}

void ActorService::OnActCompleted(ActorTaskId task_id,
                                  PerformActionsCallback callback,
                                  std::vector<ActionResult> results) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Reply directly, unlike commands: this completion and the extraction's are
  // already posted or async, and bound to `weak_this_`.
  ActorTask* task = FindActiveTask(task_id);
  const mojom::ActionResultCode result_code =
      task ? GetFirstFailedActionResultCode(results)
           : mojom::ActionResultCode::kTaskWentAway;
  // Matches the entry logged by Desktop's `ActorKeyedServiceProtoWrapper`.
  journal_->Log(
      GURL(), task_id, "PerformActionsFinished",
      JournalDetailsBuilder().Add("result_code", result_code).Build());

  if (!task) {
    std::move(callback).Run(
        MakePerformActionsResult(mojom::ActionResultCode::kTaskWentAway));
    return;
  }

  PerformActionsResult perform_actions_result;
  perform_actions_result.action_results = std::move(results);

  std::vector<web::WebState*> web_states_to_extract;
  if (web::WebState* web_state = GetFirstLiveControlledWebState(*task)) {
    web_states_to_extract.push_back(web_state);
  }

  if (web_states_to_extract.empty()) {
    std::move(callback).Run(std::move(perform_actions_result));
    return;
  }

  // Spans every tab observation of this batch so that each
  // `RequestTabObservation` slice nests under it on the Browser track, as on
  // Desktop. iOS always captures the screenshot and the APC, so the observation
  // never skips them.
  std::unique_ptr<AggregatedJournal::PendingAsyncEntry> observation_entry =
      journal_->CreatePendingAsyncEntry(
          GURL(), task_id, MakeBrowserTrackUUID(task_id),
          "TabObservationController",
          JournalDetailsBuilder()
              .Add("result_code", result_code)
              .Add("skip_async_observation_information", false)
              .Build());

  // Barrier to wait for all PageContext extractions and add them to
  // ActionsResult.
  auto barrier = base::BarrierCallback<std::unique_ptr<TabObservationResponse>>(
      web_states_to_extract.size(),
      base::BindOnce(&ActorService::OnActObservationsComplete, weak_this_,
                     task_id, std::move(observation_entry), std::move(callback),
                     std::move(perform_actions_result)));

  for (web::WebState* web_state : web_states_to_extract) {
    web::WebStateID id = web_state->GetUniqueIdentifier();
    // Started directly: the observation is part of this act's reply, so no
    // command queued meanwhile may run before it starts. Its reply is not
    // posted, so that `Shutdown()` destroys `barrier`, whose journal entry
    // needs `journal_`, along with the extraction.
    StartTabObservation(
        task_id, web_state,
        base::BindOnce(
            [](web::WebStateID id,
               base::RepeatingCallback<void(
                   std::unique_ptr<actor::TabObservationResponse>)> barrier,
               PageContextWrapperCallbackResponse response) {
              barrier.Run(std::make_unique<actor::TabObservationResponse>(
                  id, std::move(response), true));
            },
            id, barrier));
  }
}

void ActorService::AddControlledWebStates(
    ActorTask* task,
    const std::vector<std::unique_ptr<ActorToolRequest>>& actions) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(IsActorEnabled());
  CHECK(task);

  for (const auto& request : actions) {
    // The vector is populated by `CreateActorToolRequests` with non-null
    // entries, and since `AddControlledWebStates` is called before the vector
    // is moved to the task, the pointers are guaranteed to still be valid.
    CHECK(request);
    web::WebStateID target_id = request->GetTargetWebStateId();
    if (!target_id.valid()) {
      continue;
    }

    web::WebState* web_state = profile_context_resolver_->GetWebState(
        target_id, task->allow_incognito_web_states());
    if (web_state) {
      task->AddControlledWebState(web_state);
    }
  }
}

void ActorService::OnTaskCanActOnWebChanged(ActorTaskId task_id,
                                            bool can_act_on_web) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (can_act_on_web) {
    return;
  }

  if (FindActiveTask(task_id)) {
    StopTask(task_id, ActorTaskStoppedReason::kBrowserFailure);
  }
}
}  // namespace actor
