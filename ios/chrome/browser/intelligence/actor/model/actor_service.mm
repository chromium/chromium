// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/model/actor_service.h"

#import <optional>
#import <utility>
#import <variant>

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
#import "third_party/abseil-cpp/absl/functional/overload.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace actor {

namespace {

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

#pragma mark - ActorService::TaskEntry

ActorService::TaskEntry::TaskEntry(std::unique_ptr<ActorTask> task)
    : task_(std::move(task)) {
  CHECK(task_);
}

ActorService::TaskEntry::TaskEntry(TaskEntry&&) noexcept = default;

ActorService::TaskEntry& ActorService::TaskEntry::operator=(TaskEntry&&) =
    default;

ActorService::TaskEntry::~TaskEntry() = default;

bool ActorService::TaskEntry::EnqueueActive(base::OnceClosure command) {
  if (stopping_) {
    return false;
  }
  pending_commands_.push_back(std::move(command));
  return true;
}

bool ActorService::TaskEntry::EnqueueReply(ReplyCommand command) {
  if (stopping_) {
    cancelled_replies_.push_back(std::move(command));
    return false;
  }
  pending_commands_.push_back(std::move(command));
  return true;
}

void ActorService::TaskEntry::RunNextCommand() {
  if (stopping_) {
    // Tasks posted before the stop find an empty queue.
    return;
  }
  CHECK(!pending_commands_.empty());
  QueuedCommand command = std::move(pending_commands_.front());
  pending_commands_.pop_front();
  std::visit(
      absl::Overload{[](base::OnceClosure&& active_command) {
                       std::move(active_command).Run();
                     },
                     [](ReplyCommand&& reply_command) {
                       std::move(reply_command).Run(CommandStatus::kActive);
                     }},
      std::move(command));
}

bool ActorService::TaskEntry::MarkStopping() {
  if (stopping_) {
    return false;
  }
  stopping_ = true;
  while (!pending_commands_.empty()) {
    QueuedCommand command = std::move(pending_commands_.front());
    pending_commands_.pop_front();
    if (auto* reply_command = std::get_if<ReplyCommand>(&command)) {
      cancelled_replies_.push_back(std::move(*reply_command));
    }
  }
  return true;
}

base::circular_deque<ActorService::ReplyCommand>
ActorService::TaskEntry::TakeCancelledReplies() {
  CHECK(stopping_);
  return std::exchange(cancelled_replies_, {});
}

#pragma mark - ActorService

ActorService::ActorService(ProfileIOS* profile)
    : tool_factory_(std::make_unique<ActorToolFactory>(profile)),
      profile_context_resolver_(
          std::make_unique<ProfileContextResolver>(profile)),
      journal_(std::make_unique<AggregatedJournal>()),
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
  // TODO(crbug.com/568342921): Gracefully cleanup tasks.
  active_tasks_.clear();
  pending_delete_tasks_.clear();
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

  active_tasks_.emplace(task_id, TaskEntry(std::move(task)));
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
  // Allow clearing while stopping so teardown detaches; ignore new delegates.
  const TaskFilter filter =
      delegate ? TaskFilter::kActiveOnly : TaskFilter::kIncludeStopping;
  if (ActorTask* task = FindTask(task_id, filter)) {
    task->SetInterventionDelegate(delegate);
  }
}

void ActorService::SetNavigationConfirmationCallback(
    ActorTaskId task_id,
    NavigationConfirmationCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Allow clearing while stopping so teardown detaches; ignore new callbacks.
  const TaskFilter filter =
      callback ? TaskFilter::kActiveOnly : TaskFilter::kIncludeStopping;
  if (ActorTask* task = FindTask(task_id, filter)) {
    task->SetNavigationConfirmationCallback(std::move(callback));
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
                            ActorTaskStoppedReason reason,
                            base::OnceClosure callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = active_tasks_.find(task_id);
  if (it == active_tasks_.end()) {
    if (callback) {
      PostReply(std::move(callback));
    }
    return;
  }
  CancelAndStopTask(task_id, it->second, reason, std::move(callback));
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
  for (auto& [task_id, entry] : active_tasks_) {
    if (entry.is_stopping() ||
        !entry.task()->IsControllingWebState(web_state)) {
      continue;
    }
    CancelAndStopTask(task_id, entry, reason, base::OnceClosure());
  }
}

bool ActorService::AddTaskUpdatesObserver(
    ActorTaskId task_id,
    id<ActorTaskUpdatesObserver> observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(observer);
  ActorTask* task = FindTask(task_id);
  if (!task) {
    return false;
  }
  task->AddObserver(observer);
  return true;
}

void ActorService::RemoveTaskUpdatesObserver(
    ActorTaskId task_id,
    id<ActorTaskUpdatesObserver> observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Include stopping and pending-delete tasks so queued notifications stop.
  for (auto* tasks : {&active_tasks_, &pending_delete_tasks_}) {
    if (auto it = tasks->find(task_id); it != tasks->end()) {
      it->second.task()->RemoveObserver(observer);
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
  for (auto it = active_tasks_.rbegin(); it != active_tasks_.rend(); ++it) {
    if (!it->second.is_stopping()) {
      return it->second.task()->GetState();
    }
  }
  return std::nullopt;
}

void ActorService::AddControlledWebState(ActorTaskId task_id,
                                         web::WebState* web_state) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(IsActorEnabled());

  if (ActorTask* task = FindTask(task_id)) {
    task->AddControlledWebState(web_state);
  }
}

std::vector<base::WeakPtr<ActorTaskBackgroundWorker>>
ActorService::GetWeakTaskBackgroundWorkers() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::vector<base::WeakPtr<ActorTaskBackgroundWorker>> workers;
  workers.reserve(active_tasks_.size());
  for (auto& [task_id, entry] : active_tasks_) {
    if (!entry.is_stopping()) {
      workers.push_back(entry.task()->background_worker()->GetWeakPtr());
    }
  }
  return workers;
}

#pragma mark - Private

void ActorService::EnqueueActiveCommand(ActorTaskId task_id,
                                        base::OnceClosure command,
                                        const base::Location& location) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = active_tasks_.find(task_id);
  if (it == active_tasks_.end() ||
      !it->second.EnqueueActive(std::move(command))) {
    return;
  }
  PostRunNextCommand(task_id, location);
}

void ActorService::EnqueueReplyCommand(ActorTaskId task_id,
                                       ReplyCommand command,
                                       const base::Location& location) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = active_tasks_.find(task_id);
  if (it == active_tasks_.end()) {
    PostReply(base::BindOnce(std::move(command), CommandStatus::kCancelled),
              location);
    return;
  }
  if (!it->second.EnqueueReply(std::move(command))) {
    // Stored as cancelled while stopping; flushed in `OnTaskStopped()`.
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
  if (auto it = active_tasks_.find(task_id); it != active_tasks_.end()) {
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

ActorTask* ActorService::FindTask(ActorTaskId task_id, TaskFilter filter) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = active_tasks_.find(task_id);
  if (it == active_tasks_.end()) {
    return nullptr;
  }
  if (filter == TaskFilter::kActiveOnly && it->second.is_stopping()) {
    return nullptr;
  }
  return it->second.task();
}

void ActorService::DoPerformActions(
    ActorTaskId task_id,
    std::vector<optimization_guide::proto::Action> actions,
    std::string task_update,
    const absl::flat_hash_set<url::Origin>& added_writable_mainframe_origins,
    PerformActionsCallback callback,
    CommandStatus status) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (status == CommandStatus::kCancelled) {
    // Already posted via `PostReply()`; invoke directly to keep FIFO order.
    std::move(callback).Run(
        MakePerformActionsResult(mojom::ActionResultCode::kTaskWentAway));
    return;
  }

  ActorTask* task = FindTask(task_id);
  CHECK(task);

  LogActionsProto(journal_.get(), task_id, actions,
                  added_writable_mainframe_origins);

  const base::WeakPtr<EnterprisePolicyChecker>& policy_checker =
      task->policy_checker();
  const bool can_act_on_web = policy_checker && policy_checker->CanActOnWeb();
  if (!can_act_on_web) {
    constexpr mojom::ActionResultCode kRejectionCode =
        mojom::ActionResultCode::kActionsBlockedByEnterprisePolicy;
    LogActRejection(*journal_, task_id, "ActorService::PerformActions",
                    kRejectionCode);
    PostReply(
        base::BindOnce(&ActorService::DeliverTaskReply<PerformActionsResult>,
                       weak_this_, task_id, std::move(callback),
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
    PostReply(
        base::BindOnce(&ActorService::DeliverTaskReply<PerformActionsResult>,
                       weak_this_, task_id, std::move(callback),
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

  task->Act(
      std::move(tool_requests), task_update,
      base::BindOnce(&ActorService::DeliverTaskReply<PerformActionsResult>,
                     weak_this_, task_id, std::move(callback)));
}

void ActorService::DoInterruptTask(
    ActorTaskId task_id,
    InterruptRequest request,
    InterventionResultCallback<InterruptTaskResult> callback,
    CommandStatus status) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (status == CommandStatus::kCancelled) {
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
                              ActorTaskStoppedReason reason,
                              base::OnceClosure callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ActorTask* task = FindTask(task_id, TaskFilter::kIncludeStopping)) {
    task->Stop(reason);
  }
  if (callback) {
    PostReply(std::move(callback));
  }
}

void ActorService::CancelAndStopTask(ActorTaskId task_id,
                                     TaskEntry& entry,
                                     ActorTaskStoppedReason reason,
                                     base::OnceClosure callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const bool newly_stopping = entry.MarkStopping();
  if (!newly_stopping) {
    if (callback) {
      // Defer `PostReply()` by one turn so `callback` queues behind the
      // pending stop's destruction and reply.
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(&ActorService::PostReply, weak_this_,
                                    std::move(callback), FROM_HERE));
    }
    return;
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&ActorService::DoStopTask, weak_this_, task_id,
                                reason, std::move(callback)));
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

void ActorService::OnTaskStopped(ActorTaskId task_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  task_policy_subscriptions_.erase(task_id);
  auto node = active_tasks_.extract(task_id);
  CHECK(!node.empty());
  TaskEntry& entry = node.mapped();
  // Cancel queued replies if the task stopped on its own.
  entry.MarkStopping();
  for (ReplyCommand& command : entry.TakeCancelledReplies()) {
    PostReply(base::BindOnce(std::move(command), CommandStatus::kCancelled));
  }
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

  if (FindTask(task_id)) {
    StopTask(task_id, ActorTaskStoppedReason::kBrowserFailure);
  }
}

}  // namespace actor
