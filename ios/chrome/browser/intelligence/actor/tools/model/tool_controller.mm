// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/tools/model/tool_controller.h"

#import <ostream>

#import "base/check.h"
#import "base/check_op.h"
#import "base/functional/bind.h"
#import "base/location.h"
#import "base/logging.h"
#import "base/no_destructor.h"
#import "base/not_fatal_until.h"
#import "base/state_transitions.h"
#import "base/strings/stringprintf.h"
#import "base/task/bind_post_task.h"
#import "base/task/sequenced_task_runner.h"
#import "base/time/time.h"
#import "components/actor/core/aggregated_journal.h"
#import "components/actor/core/journal_details_builder.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/actor_tool.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/actor_tool_factory.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/actor_tool_request.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/tool_delegate.h"
#import "ios/chrome/browser/intelligence/actor/tools/public/actor_tool_types.h"
#import "ios/chrome/browser/intelligence/actor/tools/public/metrics.h"
#import "ios/chrome/browser/intelligence/actor/tools/utils/logging_util.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/web/public/web_state.h"

namespace actor {

namespace {

std::string StateToString(ToolController::State state) {
  switch (state) {
    case ToolController::State::kInit:
      return "INIT";
    case ToolController::State::kReady:
      return "READY";
    case ToolController::State::kCreating:
      return "CREATING";
    case ToolController::State::kValidating:
      return "VALIDATING";
    case ToolController::State::kPostValidate:
      return "POST_VALIDATE";
    case ToolController::State::kInvokable:
      return "INVOKABLE";
    case ToolController::State::kPreInvoke:
      return "PREINVOKE";
    case ToolController::State::kInvoking:
      return "INVOKING";
    case ToolController::State::kPostInvoke:
      return "POSTINVOKE";
  }
}

// Runs `callback` with `result` unless `controller` was cancelled or destroyed.
// A free function so that no `ToolController` method is on the stack if
// `callback` destroys the controller.
void RunResultIfNotCancelled(base::WeakPtr<ToolController> controller,
                             ToolController::ResultCallback callback,
                             ToolExecutionResult result) {
  if (!controller) {
    return;
  }
  std::move(callback).Run(std::move(result));
}

// Posts `callback` from `location` with `result` unless `controller` is
// cancelled first, avoiding re-entrancy. Assumes `callback` is non-null.
void PostResult(base::WeakPtr<ToolController> controller,
                ToolController::ResultCallback callback,
                ToolExecutionResult result,
                const base::Location& location) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      location, base::BindOnce(&RunResultIfNotCancelled, std::move(controller),
                               std::move(callback), std::move(result)));
}

}  // namespace

ToolController::ActiveState::ActiveState(
    std::unique_ptr<ActorTool> tool,
    ResultCallback completion_callback,
    std::unique_ptr<AggregatedJournal::PendingAsyncEntry> journal_entry)
    : tool(std::move(tool)),
      completion_callback(std::move(completion_callback)),
      journal_entry(std::move(journal_entry)) {
  CHECK(this->tool);
  CHECK(!this->completion_callback.is_null());
}

ToolController::ActiveState::~ActiveState() = default;

ToolController::ToolController(ToolDelegate* tool_delegate)
    : tool_delegate_(tool_delegate) {
  CHECK(tool_delegate_);
  state_ = State::kReady;
}

ToolController::~ToolController() {
  // Not `Cancel()`, as it journals through `tool_delegate_`, whose owner may be
  // partially destroyed.
  ResetActiveTool();
}

void ToolController::SetState(State state) {
  GURL journal_url;
  if (active_state_ && active_state_->tool) {
    if (base::WeakPtr<web::WebState> target_web_state =
            active_state_->tool->GetTargetWebState()) {
      journal_url = target_web_state->GetLastCommittedURL();
    }
  }

  std::vector<mojom::JournalDetailsPtr> details =
      JournalDetailsBuilder()
          .Add("current_state", StateToString(state_))
          .Add("new_state", StateToString(state))
          .Build();

  journal().Log(journal_url, task_id(), "ToolControllerStateChange",
                std::move(details));

  static const base::NoDestructor<base::StateTransitions<State>> transitions(
      base::StateTransitions<State>({
          {State::kInit, {State::kCreating}},
          {State::kReady, {State::kCreating}},
          {State::kCreating, {State::kValidating, State::kReady}},
          {State::kValidating, {State::kPostValidate, State::kReady}},
          {State::kPostValidate, {State::kInvokable, State::kReady}},
          {State::kInvokable, {State::kPreInvoke, State::kReady}},
          {State::kPreInvoke, {State::kInvoking, State::kReady}},
          {State::kInvoking, {State::kPostInvoke, State::kReady}},
          {State::kPostInvoke, {State::kReady}},
      }));
  CHECK(transitions->IsTransitionValid(state_, state),
        base::NotFatalUntil::M160)
      << "Invalid transition: " << state_ << " -> " << state;
  state_ = state;
}

std::ostream& operator<<(std::ostream& o, const ToolController::State& s) {
  return o << StateToString(s);
}

void ToolController::ReplyAndSetState(ResultCallback callback,
                                      ToolExecutionResult result,
                                      State state,
                                      const base::Location& location) {
  PostResult(weak_ptr_factory_.GetWeakPtr(), std::move(callback),
             std::move(result), location);
  SetState(state);
}

void ToolController::CreateToolAndValidate(const ActorToolRequest& request,
                                           ResultCallback callback) {
  CHECK_EQ(state_, State::kReady);
  SetState(State::kCreating);
  ToolType tool_type = request.GetToolType();
  std::string journal_tool_name =
      ToolTypeToToolName(tool_type).value_or("UnknownTool");

  LogToolExecutionResult(journal(), GURL(), task_id(),
                         "Attempting to create tool: " + journal_tool_name,
                         ToolExecutionResult::Ok());

  ActorToolFactory& factory = tool_delegate_->GetToolFactory();
  base::expected<std::unique_ptr<ActorTool>, ToolExecutionResult> tool_result =
      factory.CreateTool(request, tool_delegate_);

  if (!tool_result.has_value()) {
    RecordToolActionResultCode(tool_type, tool_result.error());
    LogToolExecutionResult(
        journal(), GURL(), task_id(),
        "Failed to create tool request: " + journal_tool_name,
        tool_result.error());
    ReplyAndSetState(std::move(callback), std::move(tool_result).error(),
                     State::kReady);
    return;
  }

  std::unique_ptr<ActorTool> tool = std::move(tool_result).value();
  CHECK(tool);

  GURL journal_url;
  if (tool->GetTargetWebState()) {
    journal_url = tool->GetTargetWebState()->GetLastCommittedURL();
  }

  std::unique_ptr<AggregatedJournal::PendingAsyncEntry> journal_entry =
      StartAsyncJournalEntry(journal(), journal_url, task_id(),
                             tool->GetToolType(), "Execute Tool",
                             tool->DebugString());

  active_state_.emplace(std::move(tool), std::move(callback),
                        std::move(journal_entry));

  SetState(State::kValidating);
  // Posted so that the tool is never destroyed while it is on the stack, even
  // if it runs the callback synchronously.
  active_state_->tool->Validate(
      base::BindPostTaskToCurrentDefault(base::BindOnce(
          &ToolController::PostValidate, weak_ptr_factory_.GetWeakPtr())));
}

void ToolController::PostValidate(ToolExecutionResult result) {
  CHECK(active_state_);
  if (!result.IsOk()) {
    CompleteToolRequest(std::move(result));
    return;
  }
  SetState(State::kPostValidate);
  // TODO(crbug.com/520098751): Call ActorTool::UpdateTaskBeforeInvoke here.
  PostUpdateTask(ToolExecutionResult::Ok());
}

void ToolController::PostUpdateTask(ToolExecutionResult result) {
  CHECK(active_state_);

  if (!result.IsOk()) {
    CompleteToolRequest(std::move(result));
    return;
  }
  ReplyAndSetState(std::move(active_state_->completion_callback),
                   ToolExecutionResult::Ok(), State::kInvokable);
}

void ToolController::Invoke(ResultCallback result_callback) {
  CHECK(active_state_);
  SetState(State::kPreInvoke);
  active_state_->completion_callback = std::move(result_callback);

  if (!IsActorTimeOfUseValidationEnabled()) {
    PostTimeOfUseValidation(ToolExecutionResult::Ok());
    return;
  }

  const optimization_guide::proto::AnnotatedPageContent* last_observation =
      nullptr;
  if (base::WeakPtr<web::WebState> target_web_state =
          active_state_->tool->GetTargetWebState()) {
    if (ActorTabHelper* tab_helper =
            ActorTabHelper::FromWebState(target_web_state.get())) {
      last_observation = tab_helper->GetLastObservedPageContent();
    }
  }

  active_state_->tool->TimeOfUseValidation(
      last_observation, base::BindOnce(&ToolController::PostTimeOfUseValidation,
                                       weak_ptr_factory_.GetWeakPtr()));
}

void ToolController::PostTimeOfUseValidation(ToolExecutionResult result) {
  CHECK(active_state_);
  if (!result.IsOk()) {
    // Posted so that the tool is never destroyed while it is on the stack if it
    // ran the `TimeOfUseValidation()` callback synchronously.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&ToolController::FailTimeOfUseValidation,
                       weak_ptr_factory_.GetWeakPtr(), std::move(result)));
    return;
  }

  SetState(State::kInvoking);
  // Created per tool so that no observation state carries over from the
  // previous tool.
  if (IsPageStabilityEnabled()) {
    observation_delayer_ =
        std::make_unique<ObservationDelayController>(task_id(), &journal());
  }
  // Capture whether `Pause()` arrived during `kPreInvoke` before entering
  // `Execute()`. Because `state_` is already `kInvoking`, a synchronous
  // `Pause()` triggered from inside `Execute()` will notify the tool itself,
  // whereas a `kPreInvoke` pause was deferred until `Execute()` starts the
  // tool's internal timers (e.g. navigation timeout timers).
  const bool paused_during_pre_invoke = is_paused_;
  base::WeakPtr<ToolController> weak_this = weak_ptr_factory_.GetWeakPtr();
  active_state_->execute_start_time = base::TimeTicks::Now();
  // Posted so that the tool is never destroyed while it is on the stack, even
  // if it runs the callback synchronously.
  active_state_->tool->Execute(base::BindPostTaskToCurrentDefault(
      base::BindOnce(&ToolController::DidFinishToolExecution, weak_this)));
  // Notify the tool after `Execute()` so timers started during `Execute()` are
  // running when `NotifyPaused()` inspects them. Re-check `weak_this`,
  // `is_paused_`, and `active_state_` in case `Execute()` synchronously
  // destroyed, cancelled, or resumed the controller.
  if (weak_this && paused_during_pre_invoke && is_paused_ && active_state_ &&
      active_state_->tool) {
    active_state_->tool->NotifyPaused();
  }
}

void ToolController::FailTimeOfUseValidation(ToolExecutionResult result) {
  if (state_ != State::kPreInvoke || !active_state_) {
    return;
  }
  GURL journal_url;
  if (base::WeakPtr<web::WebState> target_web_state =
          active_state_->tool->GetTargetWebState()) {
    journal_url = target_web_state->GetLastCommittedURL();
  }
  LogToolExecutionResult(journal(), journal_url, task_id(),
                         "TOCTOU Check Failed", result);
  CompleteToolRequest(std::move(result));
}

void ToolController::Cancel() {
  // Drops results that are posted but not yet delivered, even when idle.
  weak_ptr_factory_.InvalidateWeakPtrs();
  if (state_ == State::kInit || state_ == State::kReady) {
    return;
  }
  ResetActiveTool();
  SetState(State::kReady);
}

bool ToolController::IsActiveInvocation() const {
  return state_ == State::kPreInvoke || state_ == State::kInvoking;
}

void ToolController::FailCurrentTool(mojom::ActionResultCode code) {
  if (!IsActiveInvocation()) {
    return;
  }

  // Posted so that the tool is never cancelled while it is on the stack.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&ToolController::DoFailCurrentTool,
                                weak_ptr_factory_.GetWeakPtr(), code));
}

void ToolController::Pause() {
  if (!IsActiveInvocation() || !active_state_ || is_paused_) {
    return;
  }
  is_paused_ = true;
  if (state_ != State::kInvoking) {
    // Still in `kPreInvoke`: `PostTimeOfUseValidation()` will notify the tool
    // once `Execute()` starts.
    return;
  }
  if (active_state_->tool) {
    active_state_->tool->NotifyPaused();
  }
  if (observation_delayer_) {
    observation_delayer_->Pause();
  }
}

void ToolController::Resume() {
  if (!IsActiveInvocation() || !active_state_ || !is_paused_) {
    return;
  }
  is_paused_ = false;
  if (state_ != State::kInvoking) {
    // Still in `kPreInvoke`: `NotifyPaused()` was deferred and never sent.
    return;
  }
  if (active_state_->tool) {
    active_state_->tool->NotifyResumed();
  }
  if (observation_delayer_) {
    observation_delayer_->Resume();
  }
}

void ToolController::DoFailCurrentTool(mojom::ActionResultCode code) {
  if (!IsActiveInvocation()) {
    return;
  }

  PostInvokeTool(ToolExecutionResult(code));
}

void ToolController::PostTaskForActiveTool(base::OnceClosure task,
                                           const base::Location& location) {
  if (state_ != State::kInvoking) {
    return;
  }

  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      location,
      base::BindOnce(&ToolController::RunTaskForActiveTool,
                     weak_ptr_factory_.GetWeakPtr(), std::move(task)));
}

void ToolController::RunTaskForActiveTool(base::OnceClosure task) {
  // `Cancel()` resets the tool while still `kInvoking`, so a task posted from
  // the tool's own `Cancel()` holds a fresh weak pointer.
  if (state_ != State::kInvoking) {
    return;
  }

  std::move(task).Run();
}

void ToolController::DidFinishToolExecution(ToolExecutionResult result) {
  CHECK(active_state_);
  active_state_->execute_end_time = base::TimeTicks::Now();

  if (!IsPageStabilityEnabled() || !result.requires_page_stabilization() ||
      !observation_delayer_) {
    PostInvokeTool(std::move(result));
    return;
  }

  WaitForObservation(std::move(result));
}

void ToolController::WaitForObservation(ToolExecutionResult result) {
  CHECK(active_state_);
  CHECK(observation_delayer_);
  if (base::WeakPtr<web::WebState> target_web_state =
          active_state_->tool->GetTargetWebState()) {
    observation_delayer_->Wait(
        target_web_state, active_state_->tool->GetTargetWebFrame(),
        base::BindOnce(&ToolController::ObservationDelayComplete,
                       weak_ptr_factory_.GetWeakPtr(), std::move(result)));
    if (is_paused_) {
      observation_delayer_->Pause();
    }
  } else {
    PostInvokeTool(std::move(result));
  }
}

void ToolController::ObservationDelayComplete(
    ToolExecutionResult action_result,
    ObservationDelayController::Result observation_result) {
  switch (observation_result) {
    case ObservationDelayController::Result::kOk:
      PostInvokeTool(std::move(action_result));
      break;
    case ObservationDelayController::Result::kPageNavigated: {
      size_t last_navigation_count = observation_delayer_->NavigationCount();
      GURL journal_url;
      if (active_state_ && active_state_->tool) {
        if (base::WeakPtr<web::WebState> target_web_state =
                active_state_->tool->GetTargetWebState()) {
          journal_url = target_web_state->GetLastCommittedURL();
        }
      }
      journal().Log(journal_url, task_id(),
                    "ToolController Restarting Observation", /*details=*/{});
      observation_delayer_ =
          std::make_unique<ObservationDelayController>(task_id(), &journal());
      observation_delayer_->SetNavigationCount(last_navigation_count + 1);
      WaitForObservation(std::move(action_result));
      break;
    }
  }
}

void ToolController::PostInvokeTool(ToolExecutionResult result) {
  CHECK(active_state_);
  if (!result.IsOk()) {
    CompleteToolRequest(std::move(result));
    return;
  }

  base::TimeTicks end_time = base::TimeTicks::Now();
  RecordToolTimings(
      active_state_->tool->GetToolType(),
      active_state_->execute_end_time - active_state_->execute_start_time,
      end_time - active_state_->execute_end_time);

  SetState(State::kPostInvoke);
  // TODO(crbug.com/520098751): Call ActorTool::UpdateTaskAfterInvoke here.
  CompleteToolRequest(std::move(result));
}

void ToolController::CompleteToolRequest(ToolExecutionResult result,
                                         const base::Location& location) {
  CHECK(active_state_);

  // Drops callbacks bound to the completed tool.
  weak_ptr_factory_.InvalidateWeakPtrs();

  RecordToolActionResultCode(active_state_->tool->GetToolType(), result);

  EndAsyncJournalEntry(active_state_->journal_entry.get(), result);

  ReplyAndSetState(std::move(active_state_->completion_callback),
                   std::move(result), State::kReady, location);

  ResetActiveTool();
}

void ToolController::ResetActiveTool() {
  observation_delayer_.reset();
  is_paused_ = false;
  if (active_state_) {
    active_state_->tool->Cancel();
  }
  active_state_.reset();
}

ActorTaskId ToolController::task_id() const {
  return tool_delegate_->GetTaskId();
}

AggregatedJournal& ToolController::journal() const {
  return tool_delegate_->GetJournal();
}

}  // namespace actor
