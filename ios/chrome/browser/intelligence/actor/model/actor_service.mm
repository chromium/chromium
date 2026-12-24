// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/model/actor_service.h"

#import <algorithm>
#import <optional>
#import <string_view>
#import <utility>
#import <vector>

#import "base/check.h"
#import "base/functional/bind.h"
#import "base/functional/function_ref.h"
#import "base/location.h"
#import "base/notreached.h"
#import "base/task/sequenced_task_runner.h"
#import "base/types/expected.h"
#import "components/actor/core/aggregated_journal.h"
#import "components/actor/core/journal_details_builder.h"
#import "components/actor/core/task_source_info.h"
#import "components/actor/public/mojom/actor_types.mojom.h"
#import "components/optimization_guide/core/hints/optimization_guide_decider.h"
#import "components/optimization_guide/proto/features/actions_data.pb.h"
#import "components/optimization_guide/proto/hints.pb.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/identity_manager/primary_account_change_event.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_engine.h"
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
#import "ios/chrome/browser/intelligence/actor/tools/utils/actor_tool_utils.h"
#import "ios/chrome/browser/intelligence/actor/tools/utils/logging_util.h"
#import "ios/chrome/browser/intelligence/actor/tools/utils/profile_context_resolver.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/shared/model/browser/browser_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/browser_util.h"
#import "ios/web/public/web_state.h"
#import "ios/web/public/web_state_id.h"
#import "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace actor {

namespace {

// Resolves the live target WebState for `request` within `task`'s allowed
// browser scope, or nullptr if none applies.
web::WebState* ResolveTargetWebState(const ProfileContextResolver& resolver,
                                     const ActorTask& task,
                                     const ActorToolRequest& request) {
  const web::WebStateID target_id = request.GetTargetWebStateId();
  if (!target_id.valid()) {
    return nullptr;
  }
  return resolver.GetWebState(target_id, task.allow_incognito_web_states());
}

// Returns whether `policy_checker` is live and permits web actuation.
bool CanActOnWeb(const base::WeakPtr<EnterprisePolicyChecker>& policy_checker) {
  return policy_checker && policy_checker->CanActOnWeb();
}

// Returns the string representation of `reason`.
std::string_view StoppedReasonToString(ActorTaskStoppedReason reason) {
  switch (reason) {
    case ActorTaskStoppedReason::kStoppedByUser:
      return "StoppedByUser";
    case ActorTaskStoppedReason::kTaskComplete:
      return "TaskComplete";
    case ActorTaskStoppedReason::kModelError:
      return "ModelError";
    case ActorTaskStoppedReason::kBrowserFailure:
      return "BrowserFailure";
    case ActorTaskStoppedReason::kTabDetached:
      return "TabDetached";
    case ActorTaskStoppedReason::kShutdown:
      return "Shutdown";
    case ActorTaskStoppedReason::kUserStartedNewChat:
      return "UserStartedNewChat";
  }
  NOTREACHED();
}

// Returns the `kTaskWentAway` reply for an `ActorTask` operation result type.
template <typename ResultT>
ResultT MakeTaskWentAwayResult();

template <>
PerformActionsResult MakeTaskWentAwayResult<PerformActionsResult>() {
  return MakePerformActionsResult(mojom::ActionResultCode::kTaskWentAway);
}

template <>
InterventionResult<InterruptTaskResult>
MakeTaskWentAwayResult<InterventionResult<InterruptTaskResult>>() {
  return base::unexpected(InterventionError::kTaskWentAway);
}

template <>
CreateActorWebStateResult MakeTaskWentAwayResult<CreateActorWebStateResult>() {
  return base::unexpected(mojom::ActionResultCode::kTaskWentAway);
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

}  // namespace

#pragma mark - ActorService

ActorService::ActorService(ProfileIOS* profile,
                           signin::IdentityManager* identity_manager)
    : tool_factory_(std::make_unique<ActorToolFactory>(profile)),
      profile_context_resolver_(
          std::make_unique<ProfileContextResolver>(profile)),
      journal_(std::make_unique<AggregatedJournal>()),
      lifecycle_observers_([[PostedObserverList alloc]
          initWithProtocol:@protocol(ActorTaskLifecycleObserver)]) {
  CHECK(tool_factory_);
  CHECK(profile_context_resolver_);
  CHECK(identity_manager);
  weak_this_ = weak_ptr_factory_.GetWeakPtr();
  if (optimization_guide::OptimizationGuideDecider* optimization_guide_decider =
          profile_context_resolver_->GetOptimizationGuideDecider()) {
    optimization_guide_decider->RegisterOptimizationTypes(
        {optimization_guide::proto::GLIC_ACTION_PAGE_BLOCK});
  }
  identity_manager_observation_.Observe(identity_manager);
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
  identity_manager_observation_.Reset();
  [lifecycle_observers_ removeAllObservers];
  tasks_.clear();
  pending_delete_tasks_.clear();
  profile_context_resolver_.reset();
}

ActorTaskId ActorService::CreateTask(ActorTaskOptions options,
                                     CreateTaskCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(IsActorEnabled());
  CHECK(!IsShutDown());
  // TODO(crbug.com/504704411): Allow incognito WebStates.
  CHECK(!options.allow_incognito_web_states);

  const ActorTaskId task_id = next_task_id_.GenerateNextId();
  tasks_.emplace(task_id,
                 ActorTaskEntry(std::move(options), std::move(callback)));
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&ActorService::DoCreateTask, weak_this_, task_id));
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

  EnqueueReplyCommand(
      task_id,
      base::BindOnce(&ActorService::DoPerformActions, weak_this_, task_id,
                     std::move(actions), std::move(task_update),
                     std::move(added_writable_mainframe_origins),
                     std::move(callback)));
}

void ActorService::PauseTask(ActorTaskId task_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  EnqueueActiveCommand(
      task_id, base::BindOnce(&ActorService::DoPauseTask, weak_this_, task_id));
}

void ActorService::ResumeTask(ActorTaskId task_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  EnqueueActiveCommand(task_id, base::BindOnce(&ActorService::DoResumeTask,
                                               weak_this_, task_id));
}

void ActorService::SetTaskInterventionDelegate(
    ActorTaskId task_id,
    id<ActorTaskInterventionDelegate> delegate) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (auto it = tasks_.find(task_id); it != tasks_.end()) {
    it->second.SetInterventionDelegate(delegate);
  }
}

void ActorService::SetNavigationConfirmationCallback(
    ActorTaskId task_id,
    NavigationConfirmationCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (auto it = tasks_.find(task_id); it != tasks_.end()) {
    it->second.SetNavigationConfirmationCallback(std::move(callback));
  }
}

void ActorService::InterruptTask(
    ActorTaskId task_id,
    InterruptRequest request,
    InterventionResultCallback<InterruptTaskResult> callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  EnqueueReplyCommand(
      task_id,
      base::BindOnce(&ActorService::DoInterruptTask, weak_this_, task_id,
                     std::move(request), std::move(callback)));
}

void ActorService::StopTask(ActorTaskId task_id,
                            ActorTaskStoppedReason reason) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = tasks_.find(task_id);
  if (it == tasks_.end()) {
    return;
  }
  if (it->second.is_creating()) {
    FailPendingTaskCreation(task_id, "ActorService::StopTask",
                            JournalDetailsBuilder()
                                .Add("reason", StoppedReasonToString(reason))
                                .Build());
    return;
  }
  if (!it->second.MarkStopping()) {
    return;
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&ActorService::DoStopTask, weak_this_, task_id, reason));
}

bool ActorService::AddTaskUpdatesObserver(
    ActorTaskId task_id,
    id<ActorTaskUpdatesObserver> observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(observer);
  auto it = tasks_.find(task_id);
  return it != tasks_.end() && it->second.AddObserver(observer);
}

void ActorService::RemoveTaskUpdatesObserver(
    ActorTaskId task_id,
    id<ActorTaskUpdatesObserver> observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Include creating, stopping, and pending-delete tasks so pending
  // registrations and queued notifications stop.
  for (auto* tasks : {&tasks_, &pending_delete_tasks_}) {
    if (auto it = tasks->find(task_id); it != tasks->end()) {
      it->second.RemoveObserver(observer);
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
  for (auto it = tasks_.rbegin(); it != tasks_.rend(); ++it) {
    if (it->second.is_active()) {
      return it->second.task()->GetState();
    }
  }
  return std::nullopt;
}

void ActorService::CreateActorWebState(ActorTaskId task_id,
                                       web::WebState* initiator_web_state,
                                       CreateActorWebStateOptions options,
                                       CreateActorWebStateCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(IsActorEnabled());
  CHECK(callback);
  EnqueueReplyCommand(
      task_id,
      base::BindOnce(
          &ActorService::DoCreateActorWebState, weak_this_, task_id,
          initiator_web_state ? initiator_web_state->GetWeakPtr() : nullptr,
          options, std::move(callback)));
}

std::vector<base::WeakPtr<ActorTaskBackgroundWorker>>
ActorService::GetWeakTaskBackgroundWorkers() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::vector<base::WeakPtr<ActorTaskBackgroundWorker>> workers;
  workers.reserve(tasks_.size());
  for (auto& [task_id, entry] : tasks_) {
    if (entry.is_active()) {
      workers.push_back(entry.task()->background_worker()->GetWeakPtr());
    }
  }
  return workers;
}

std::optional<std::vector<HostSuffix>>
ActorService::GetTaskPreapprovedSensitiveSitesForTesting(
    ActorTaskId task_id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = tasks_.find(task_id);
  if (it == tasks_.end() || !it->second.is_active()) {
    return std::nullopt;
  }
  return it->second.task()->preapproved_sensitive_sites();
}

ActorTaskId ActorService::GetTaskControllingWebStateForTesting(
    web::WebState* web_state) const {
  return GetTaskControllingWebState(web_state);
}

void ActorService::OnProfileEnteredBackground() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const bool ignore_transition = IsShutDown() || profile_in_background_;
  if (ignore_transition) {
    return;
  }
  profile_in_background_ = true;

  // Replacing a web view can synchronously stop tasks or shut down the
  // service. Snapshot IDs, not iterators, and recheck active membership:
  // `StopTask()` hides a task before its worker is destroyed.
  std::vector<ActorTaskId> active_ids;
  active_ids.reserve(tasks_.size());
  for (const auto& [task_id, entry] : tasks_) {
    if (entry.is_active()) {
      active_ids.push_back(task_id);
    }
  }

  const base::WeakPtr<ActorService> service = weak_this_;
  for (ActorTaskId task_id : active_ids) {
    const bool still_in_background = service && service->profile_in_background_;
    if (!still_in_background) {
      return;
    }
    if (ActorTask* task = service->FindTask(task_id)) {
      task->OnProfileEnteredBackground([service, task_id] {
        return service ? service->GetTaskBackgroundStatus(task_id)
                       : TaskBackgroundStatus::kInactive;
      });
    }
  }
}

void ActorService::OnProfileEnteredForeground() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  profile_in_background_ = false;
}

bool ActorService::IsProfileInBackgroundForTesting() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return profile_in_background_;
}

#pragma mark - Private

void ActorService::EnqueueActiveCommand(ActorTaskId task_id,
                                        base::OnceClosure command,
                                        const base::Location& location) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = tasks_.find(task_id);
  if (it == tasks_.end() || !it->second.EnqueueActive(std::move(command))) {
    return;
  }
  PostRunNextCommand(task_id, location);
}

void ActorService::EnqueueReplyCommand(ActorTaskId task_id,
                                       ActorTaskEntry::ReplyCommand command,
                                       const base::Location& location) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = tasks_.find(task_id);
  if (it == tasks_.end()) {
    PostReply(base::BindOnce(std::move(command),
                             ActorTaskEntry::CommandStatus::kCancelled),
              location);
    return;
  }
  if (!it->second.EnqueueReply(std::move(command))) {
    // Buffered while creating, or stored as cancelled while stopping.
    return;
  }
  PostRunNextCommand(task_id, location);
}

void ActorService::PostRunNextCommand(ActorTaskId task_id,
                                      const base::Location& location) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      location,
      base::BindOnce(&ActorService::RunNextCommand, weak_this_, task_id));
}

void ActorService::RunNextCommand(ActorTaskId task_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (auto it = tasks_.find(task_id); it != tasks_.end()) {
    it->second.RunNextCommand();
  }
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

ActorTask* ActorService::FindTask(ActorTaskId task_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = tasks_.find(task_id);
  if (it == tasks_.end() || !it->second.is_active()) {
    return nullptr;
  }
  return it->second.task();
}

TaskBackgroundStatus ActorService::GetTaskBackgroundStatus(
    ActorTaskId task_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!FindTask(task_id)) {
    return TaskBackgroundStatus::kInactive;
  }

  return profile_in_background_ ? TaskBackgroundStatus::kBackground
                                : TaskBackgroundStatus::kForeground;
}

ActorTaskId ActorService::GetTaskControllingWebState(
    web::WebState* web_state) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!web_state) {
    return ActorTaskId();
  }
  for (const auto& [task_id, entry] : tasks_) {
    if (entry.task() && entry.task()->IsControllingWebState(web_state)) {
      return task_id;
    }
  }
  return ActorTaskId();
}

void ActorService::DoCreateTask(ActorTaskId task_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = tasks_.find(task_id);
  if (it == tasks_.end()) {
    // Stopped before creation ran.
    return;
  }
  ActorTaskOptions options = it->second.TakeCreateOptions();

  if (!CanActOnWeb(options.policy_checker)) {
    FailPendingTaskCreation(task_id, "ActorService::CreateTask",
                            JournalDetailsBuilder()
                                .AddError("Blocked by enterprise policy")
                                .Build());
    return;
  }

  web::WebState* initial_web_state = nullptr;
  std::optional<base::WeakPtr<web::WebState>> pending_initial_web_state =
      it->second.TakeInitialWebState();
  if (pending_initial_web_state.has_value()) {
    initial_web_state = pending_initial_web_state->get();
    if (!initial_web_state) {
      FailPendingTaskCreation(task_id, "ActorService::CreateTask",
                              JournalDetailsBuilder()
                                  .AddError("Initial WebState was destroyed")
                                  .Build());
      return;
    }
    const web::WebStateID web_state_id =
        initial_web_state->GetUniqueIdentifier();
    if (!web_state_id.valid() ||
        profile_context_resolver_->GetWebState(
            web_state_id, options.allow_incognito_web_states) !=
            initial_web_state) {
      FailPendingTaskCreation(
          task_id, "ActorService::CreateTask",
          JournalDetailsBuilder()
              .AddError("Initial WebState is not in an allowed "
                        "browser for this profile")
              .Build());
      return;
    }
    const ActorTaskId existing_task_id =
        GetTaskControllingWebState(initial_web_state);
    if (!existing_task_id.is_null()) {
      FailPendingTaskCreation(
          task_id, "ActorService::CreateTask",
          JournalDetailsBuilder()
              .Add("existing_task_id", existing_task_id.value())
              .AddError("Tab already controlled by another task")
              .Build());
      return;
    }
  }

  ActivateTask(it->second, BuildTask(task_id, std::move(options)),
               initial_web_state);
}

std::unique_ptr<ActorTask> ActorService::BuildTask(ActorTaskId task_id,
                                                   ActorTaskOptions options) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(options.policy_checker);
  task_policy_subscriptions_[task_id] =
      options.policy_checker->AddCanActOnWebChangedCallback(base::BindRepeating(
          &ActorService::OnTaskCanActOnWebChanged, weak_this_, task_id));
  BrowserList* browser_list = profile_context_resolver_->GetBrowserList();
  return std::make_unique<ActorTask>(
      task_id, options.title, options.source_info,
      options.allow_incognito_web_states, journal_.get(), tool_factory_.get(),
      profile_context_resolver_.get(), browser_list,
      std::move(options.policy_checker),
      base::BindOnce(&ActorService::OnTaskStopped, weak_this_, task_id),
      base::BindOnce(&ActorService::OnTaskRequestedStop, weak_this_, task_id),
      std::move(options.preapproved_sensitive_sites));
}

void ActorService::ActivateTask(ActorTaskEntry& entry,
                                std::unique_ptr<ActorTask> task,
                                web::WebState* initial_web_state) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const ActorTaskId task_id = task->task_id();
  CreateTaskCallback on_created = entry.TakeCreateCallback();
  // Post lifecycle start before `Activate()` (registration snapshots) and
  // `on_created` so start observers run before update snapshots and the
  // creation callback.
  NotifyTaskStarted(*task);
  // `Activate()` attaches `initial_web_state` synchronously while the entry is
  // `kActivating`, firing `ActorTabHelper` control-state observers before
  // posted lifecycle start and `on_created` run; `GetActiveTaskState()` and
  // `FindTask()` return empty/null during that window.
  const size_t buffered_commands =
      entry.Activate(std::move(task), initial_web_state);

  PostCreateTaskReply(task_id, std::move(on_created));

  // Schedule buffered commands after `NotifyTaskStarted()` and `on_created` so
  // start observers attach their delegates first.
  for (size_t i = 0; i < buffered_commands; ++i) {
    PostRunNextCommand(task_id, FROM_HERE);
  }
}

void ActorService::FailPendingTaskCreation(
    ActorTaskId task_id,
    std::string_view event_name,
    std::vector<mojom::JournalDetailsPtr> details) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  journal_->Log(GURL(), task_id, event_name, std::move(details));
  auto node = tasks_.extract(task_id);
  CHECK(!node.empty());
  ActorTaskEntry& entry = node.mapped();
  // Post the create reply before cancelled commands to preserve FIFO order.
  PostCreateTaskReply(task_id, entry.TakeCreateCallback());
  CancelQueuedReplies(entry);
}

void ActorService::CancelQueuedReplies(ActorTaskEntry& entry) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  entry.MarkStopping();
  for (ActorTaskEntry::ReplyCommand& command : entry.TakeCancelledReplies()) {
    PostReply(base::BindOnce(std::move(command),
                             ActorTaskEntry::CommandStatus::kCancelled));
  }
}

void ActorService::PostCreateTaskReply(ActorTaskId task_id,
                                       CreateTaskCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!callback) {
    return;
  }
  PostReply(base::BindOnce(&ActorService::OnCreateTaskCompleted, weak_this_,
                           task_id, std::move(callback)));
}

void ActorService::DoPerformActions(
    ActorTaskId task_id,
    std::vector<optimization_guide::proto::Action> actions,
    std::string task_update,
    const absl::flat_hash_set<url::Origin>& added_writable_mainframe_origins,
    PerformActionsCallback callback,
    ActorTaskEntry::CommandStatus status) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (status == ActorTaskEntry::CommandStatus::kCancelled) {
    // Already posted via `PostReply()`; invoke directly to keep FIFO order.
    std::move(callback).Run(
        MakePerformActionsResult(mojom::ActionResultCode::kTaskWentAway));
    return;
  }

  ActorTask* task = FindTask(task_id);
  CHECK(task);

  LogActionsProto(journal_.get(), task_id, actions,
                  added_writable_mainframe_origins);

  std::vector<std::unique_ptr<ActorToolRequest>> tool_requests;
  tool_requests.reserve(actions.size());
  for (const auto& action : actions) {
    tool_requests.push_back(std::make_unique<ActorToolRequest>(action));
  }

  // Reject before `AddControlledWebStates`, so that a rejected request does not
  // leave its target WebStates controlled by the task.
  // TODO(crbug.com/568338837): Rely on the `ActorTask::Act()` check for a
  // pending operation once the task registers its controlled WebStates.
  std::optional<mojom::ActionResultCode> rejection_code;
  if (!CanActOnWeb(task->policy_checker())) {
    rejection_code = mojom::ActionResultCode::kActionsBlockedByEnterprisePolicy;
  } else if (task->HasPendingOperation()) {
    rejection_code = mojom::ActionResultCode::kExecutionEngineExistingAction;
  } else if (IsTargetControlledByAnotherTask(*task, tool_requests)) {
    rejection_code = mojom::ActionResultCode::kTabOwnedByAnotherTask;
  }
  if (rejection_code) {
    LogActRejection(*journal_, task_id, "ActorService::PerformActions",
                    *rejection_code);
    PostReply(
        base::BindOnce(&ActorService::DeliverTaskReply<PerformActionsResult>,
                       weak_this_, task_id, std::move(callback),
                       MakePerformActionsResult(*rejection_code)));
    return;
  }

  // Resolve and register target WebStates from requests before execution.
  // TODO(crbug.com/568338837): Skip both for requests held while paused or
  // replied `kTaskPaused` or `kFrameWentAway` for a pending reload notice, as
  // their actions are not executed.
  AddControlledWebStates(task, tool_requests);

  task->engine().AddWritableMainframeOrigins(added_writable_mainframe_origins);

  task->Act(
      std::move(tool_requests), task_update,
      base::BindOnce(&ActorService::DeliverTaskReply<PerformActionsResult>,
                     weak_this_, task_id, std::move(callback)));
}

void ActorService::DoInterruptTask(
    ActorTaskId task_id,
    InterruptRequest request,
    InterventionResultCallback<InterruptTaskResult> callback,
    ActorTaskEntry::CommandStatus status) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (status == ActorTaskEntry::CommandStatus::kCancelled) {
    // Already posted via `PostReply()`; invoke directly to keep FIFO order.
    std::move(callback).Run(base::unexpected(InterventionError::kTaskWentAway));
    return;
  }
  ActorTask* task = FindTask(task_id);
  CHECK(task);
  task->Interrupt(request,
                  base::BindOnce(&ActorService::DeliverTaskReply<
                                     InterventionResult<InterruptTaskResult>>,
                                 weak_this_, task_id, std::move(callback)));
}

void ActorService::OnCreateTaskCompleted(ActorTaskId task_id,
                                         CreateTaskCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Check the task first so a stop beats a posted creation reply.
  std::move(callback).Run(task_id, FindTask(task_id) != nullptr);
}

template <typename ResultT>
void ActorService::DeliverTaskReply(ActorTaskId task_id,
                                    base::OnceCallback<void(ResultT)> callback,
                                    ResultT result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Callers already posted `result`, so reply without `PostReply()`.
  // Check the task first so a stop beats a posted result.
  if (!FindTask(task_id)) {
    std::move(callback).Run(MakeTaskWentAwayResult<ResultT>());
    return;
  }
  std::move(callback).Run(std::move(result));
}

template void ActorService::DeliverTaskReply<PerformActionsResult>(
    ActorTaskId task_id,
    PerformActionsCallback callback,
    PerformActionsResult result);

void ActorService::DoCreateActorWebState(
    ActorTaskId task_id,
    base::WeakPtr<web::WebState> initiator_web_state,
    CreateActorWebStateOptions options,
    CreateActorWebStateCallback callback,
    ActorTaskEntry::CommandStatus status) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (status == ActorTaskEntry::CommandStatus::kCancelled) {
    // Already posted via `PostReply()`; invoke directly to keep FIFO order.
    std::move(callback).Run(
        base::unexpected(mojom::ActionResultCode::kTaskWentAway));
    return;
  }

  ActorTask* task = FindTask(task_id);
  CHECK(task);

  CreateActorWebStateResult result =
      CanActOnWeb(task->policy_checker())
          ? task->CreateActorWebState(initiator_web_state.get(), options)
          : base::unexpected(
                mojom::ActionResultCode::kActionsBlockedByEnterprisePolicy);
  if (!result.has_value()) {
    LogActRejection(*journal_, task_id, "ActorService::CreateActorWebState",
                    result.error());
  }
  PostReply(base::BindOnce(
      &ActorService::DeliverTaskReply<CreateActorWebStateResult>, weak_this_,
      task_id, std::move(callback), std::move(result)));
}

void ActorService::DoPauseTask(ActorTaskId task_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ActorTask* task = FindTask(task_id);
  CHECK(task);
  task->Pause();
}

void ActorService::DoResumeTask(ActorTaskId task_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ActorTask* task = FindTask(task_id);
  CHECK(task);
  task->Resume();
}

void ActorService::DoStopTask(ActorTaskId task_id,
                              ActorTaskStoppedReason reason) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (auto it = tasks_.find(task_id); it != tasks_.end()) {
    CHECK(it->second.is_stopping());
    it->second.task()->Stop(reason);
  }
}

void ActorService::NotifyTaskStarted(const ActorTask& task) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const ActorTaskId task_id = task.task_id();
  const TaskSourceInfo source = task.source_info();
  [lifecycle_observers_
      postNotification:^(id<ActorTaskLifecycleObserver> observers) {
        [observers actorServiceDidStartTaskWithID:task_id sourceInfo:source];
      }];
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

void ActorService::OnTaskRequestedStop(ActorTaskId task_id,
                                       ActorTaskStoppedReason reason) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  StopTask(task_id, reason);
}

void ActorService::OnTaskStopped(ActorTaskId task_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  task_policy_subscriptions_.erase(task_id);
  auto node = tasks_.extract(task_id);
  CHECK(!node.empty());
  ActorTaskEntry& entry = node.mapped();
  // Cancel queued replies if the task stopped on its own.
  CancelQueuedReplies(entry);
  const ActorTask& task = *entry.task();
  NotifyTaskStopped(task);
  pending_delete_tasks_.insert(std::move(node));
  // Destruction is enqueued since the task is still on the call stack.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&ActorService::FinishStoppedTask, weak_this_, task_id));
}

void ActorService::FinishStoppedTask(ActorTaskId task_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  pending_delete_tasks_.erase(task_id);
}

bool ActorService::IsTargetControlledByAnotherTask(
    const ActorTask& task,
    const std::vector<std::unique_ptr<ActorToolRequest>>& actions) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(IsActorEnabled());
  return std::ranges::any_of(
      actions, [&](const std::unique_ptr<ActorToolRequest>& request) {
        CHECK(request);
        web::WebState* web_state =
            ResolveTargetWebState(*profile_context_resolver_, task, *request);
        const ActorTaskId controlling_task_id =
            GetTaskControllingWebState(web_state);
        return !controlling_task_id.is_null() &&
               controlling_task_id != task.task_id();
      });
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
    if (web::WebState* web_state = ResolveTargetWebState(
            *profile_context_resolver_, *task, *request)) {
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

  StopTask(task_id, ActorTaskStoppedReason::kBrowserFailure);
}

void ActorService::OnPrimaryAccountChanged(
    const signin::PrimaryAccountChangeEvent& event_details) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (event_details.GetEventTypeFor(signin::ConsentLevel::kSignin) ==
      signin::PrimaryAccountChangeEvent::Type::kNone) {
    return;
  }

  // Switching accounts signs out then in, so this runs twice. The second
  // call is harmless: tasks from the first are already stopping or gone.
  // Collect IDs first because `StopTask()` erases pending creations from
  // `tasks_`.
  std::vector<ActorTaskId> task_ids_to_stop;
  task_ids_to_stop.reserve(tasks_.size());
  for (const auto& [task_id, entry] : tasks_) {
    task_ids_to_stop.push_back(task_id);
  }
  for (ActorTaskId task_id : task_ids_to_stop) {
    StopTask(task_id, ActorTaskStoppedReason::kBrowserFailure);
  }
}

void ActorService::OnIdentityManagerShutdown(
    signin::IdentityManager* identity_manager) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  identity_manager_observation_.Reset();
}

}  // namespace actor
