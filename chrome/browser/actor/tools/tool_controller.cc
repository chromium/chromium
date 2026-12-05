// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/tool_controller.h"

#include <algorithm>
#include <memory>
#include <string>
#include <utility>

#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "base/memory/safe_ref.h"
#include "base/state_transitions.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/actor/actor_metrics.h"
#include "chrome/browser/actor/actor_tab_data.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/tools/tool.h"
#include "chrome/browser/actor/tools/tool_callbacks.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/actor.mojom-forward.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/chrome_features.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/core/journal_details_builder.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "third_party/abseil-cpp/absl/strings/str_format.h"
#include "url/gurl.h"

namespace actor {

using ::optimization_guide::proto::AnnotatedPageContent;

namespace {

std::optional<ActorBundleBoundaryReason> GetNavigationBoundaryReason(
    const ObservationDelayController& delayer) {
  switch (delayer.GetPreWaitNavigationType()) {
    case ObservationDelayController::PreWaitNavigationType::kNone:
      return std::nullopt;
    case ObservationDelayController::PreWaitNavigationType::kSameDocument:
      return ActorBundleBoundaryReason::kSameDocumentNavigation;
    case ObservationDelayController::PreWaitNavigationType::kCrossDocument:
      return ActorBundleBoundaryReason::kCrossDocumentNavigation;
  }
}

}  // namespace

ToolController::ActiveState::ActiveState(
    std::unique_ptr<Tool> tool,
    ValidateCallback validate_callback,
    std::unique_ptr<AggregatedJournal::PendingAsyncEntry> journal_entry)
    : tool(std::move(tool)),
      validate_callback(std::move(validate_callback)),
      journal_entry(std::move(journal_entry)) {
  CHECK(this->tool);
  CHECK(!this->validate_callback.is_null());
}
ToolController::ActiveState::~ActiveState() = default;

ToolController::DeferredObservation::DeferredObservation(
    ObservationDelayController::PageStabilityConfig config,
    BoundaryReasonCallback get_boundary_reason)
    : config(std::move(config)),
      get_boundary_reason(std::move(get_boundary_reason)) {
  CHECK(this->get_boundary_reason);
}
ToolController::DeferredObservation::~DeferredObservation() = default;
ToolController::DeferredObservation::DeferredObservation(
    DeferredObservation&&) noexcept = default;
ToolController::DeferredObservation&
ToolController::DeferredObservation::operator=(DeferredObservation&&) noexcept =
    default;

ToolController::PendingObservation::PendingObservation(
    std::unique_ptr<ObservationDelayController> delayer,
    ActorSurfaceHandle actor_surface,
    bool requires_page_stabilization,
    base::TimeDelta start_delay)
    : delayer(std::move(delayer)),
      actor_surface(actor_surface),
      requires_page_stabilization(requires_page_stabilization),
      start_delay(start_delay) {
  CHECK(this->delayer);
}
ToolController::PendingObservation::~PendingObservation() = default;
ToolController::PendingObservation::PendingObservation(
    PendingObservation&&) noexcept = default;
ToolController::PendingObservation&
ToolController::PendingObservation::operator=(PendingObservation&&) noexcept =
    default;

ToolController::ToolController(ActorTask& task, ToolDelegate& tool_delegate)
    : task_(&task), tool_delegate_(tool_delegate) {
  CHECK(base::FeatureList::IsEnabled(features::kGlicActor));
}

ToolController::~ToolController() = default;

void ToolController::SetState(State state) {
  journal().Log(active_state_ ? active_state_->tool->JournalURL() : GURL(),
                task_->id(), "ToolControllerStateChange",
                JournalDetailsBuilder()
                    .Add("current_state", StateToString(state_))
                    .Add("new_state", StateToString(state))
                    .Build());
#if DCHECK_IS_ON()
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
  DCHECK_STATE_TRANSITION(transitions, state_, state);
#endif  // DCHECK_IS_ON()
  state_ = state;
}

std::string ToolController::StateToString(State state) {
  switch (state) {
    case State::kInit:
      return "INIT";
    case State::kReady:
      return "READY";
    case State::kCreating:
      return "CREATING";
    case State::kValidating:
      return "VALIDATING";
    case State::kPostValidate:
      return "POST_VALIDATE";
    case State::kInvokable:
      return "INVOKABLE";
    case State::kPreInvoke:
      return "PREINVOKE";
    case State::kInvoking:
      return "INVOKING";
    case State::kPostInvoke:
      return "POSTINVOKE";
  }
}

std::ostream& operator<<(std::ostream& o, const ToolController::State& s) {
  return o << ToolController::StateToString(s);
}

void ToolController::CreateToolAndValidate(const ToolRequest& request,
                                           ValidateCallback result_callback) {
  SetState(State::kCreating);
  recorded_bundle_boundary_reason_ = false;
  ToolRequest::CreateToolResult create_result =
      request.CreateTool(task_->id(), *tool_delegate_);
  VLOG(4) << "Creating Tool for " << request.JournalEvent() << " "
          << request.GetURLForJournal();

  if (!IsOk(*create_result.result)) {
    CHECK(!create_result.tool);
    journal().Log(request.GetURLForJournal(), task_->id(),
                  "ToolController CreateToolAndValidate Failed",
                  JournalDetailsBuilder()
                      .AddError(create_result.result->message)
                      .Build());
    PostResponseTask(std::move(result_callback),
                     std::move(create_result.result));
    ResetActiveTool();
    return;
  }

  observation_page_stability_config_ =
      request.GetObservationPageStabilityConfig();
  skip_observation_delay_ = request.ShouldSkipObservationDelay();

  std::unique_ptr<Tool>& tool = create_result.tool;
  CHECK(tool);

  auto journal_event = journal().CreatePendingAsyncEntry(
      tool->JournalURL(), task_->id(), MakeBrowserTrackUUID(task_->id()),
      tool->JournalEvent(),
      JournalDetailsBuilder().Add("tool", tool->DebugString()).Build());
  active_state_.emplace(std::move(tool), std::move(result_callback),
                        std::move(journal_event));

  SetState(State::kValidating);

  mojom::ActionResultPtr target_result = ValidateTarget(*active_state_->tool);
  if (!IsOk(*target_result)) {
    PostValidate(std::move(target_result));
    return;
  }

  active_state_->tool->Validate(base::BindOnce(&ToolController::PostValidate,
                                               weak_ptr_factory_.GetWeakPtr()));
}

void ToolController::PostValidate(mojom::ActionResultPtr result) {
  if (!IsOk(*result)) {
    // TODO(b/455139841): Ensure that even if a tool fails validation it gets
    // the change to update the controlled tab set so an observation can be
    // removed. This is band-aid fix but we'll need to rethink how tab-adding
    // works since clients rely on observations always being available.
    active_state_->tool->UpdateTaskBeforeInvoke(
        *task_, base::BindOnce(
                    [](base::WeakPtr<ToolController> tool_controller_this,
                       mojom::ActionResultPtr validate_result,
                       mojom::ActionResultPtr update_task_result_unused) {
                      if (!tool_controller_this) {
                        return;
                      }
                      tool_controller_this->CompleteToolRequest(
                          ToolResult::FromDeprecatedActionResult(
                              std::move(validate_result)));
                    },
                    weak_ptr_factory_.GetWeakPtr(), std::move(result)));
    return;
  }
  SetState(State::kPostValidate);
  active_state_->tool->UpdateTaskBeforeInvoke(
      *task_, base::BindOnce(&ToolController::PostUpdateTask,
                             weak_ptr_factory_.GetWeakPtr()));
}

void ToolController::PostUpdateTask(mojom::ActionResultPtr result) {
  CHECK(active_state_);

  if (!IsOk(*result)) {
    CompleteToolRequest(
        ToolResult::FromDeprecatedActionResult(std::move(result)));
    return;
  }
  SetState(State::kInvokable);
  PostResponseTask(std::move(active_state_->validate_callback), MakeOkResult());
}

void ToolController::Invoke(
    ToolResultCallback result_callback,
    std::optional<DeferredObservation> deferred_observation) {
  SetState(State::kPreInvoke);
  active_state_->invoke_callback = std::move(result_callback);
  deferred_observation_ = std::move(deferred_observation);

  Tool& tool = *active_state_->tool;

  ActorSurfaceHandle target_actor_surface_handle = tool.GetTargetActorSurface();
  mojom::ActionResultPtr target_result = ValidateTarget(tool);
  if (!IsOk(*target_result)) {
    journal().Log(tool.JournalURL(), task_->id(), "Surface Validation Failed",
                  JournalDetailsBuilder()
                      .AddError(ToDebugString(*target_result))
                      .Build());
    CompleteToolRequest(
        ToolResult::FromDeprecatedActionResult(std::move(target_result)));
    return;
  }

  const optimization_guide::proto::AnnotatedPageContent*
      last_observed_page_content = nullptr;

  // Not all tools operate on a surface.
  if (ActorSurface* actor_surface = target_actor_surface_handle.Get()) {
    last_observed_page_content =
        actor_surface->GetActorTabData()->GetLastObservedPageContent();
  }

  mojom::ActionResultPtr toctou_result =
      tool.TimeOfUseValidation(last_observed_page_content);
  if (!IsOk(*toctou_result)) {
    journal().Log(tool.JournalURL(), task_->id(), "TOCTOU Check Failed",
                  JournalDetailsBuilder()
                      .AddError(ToDebugString(*toctou_result))
                      .Build());
    CompleteToolRequest(
        ToolResult::FromDeprecatedActionResult(std::move(toctou_result)));
    return;
  }

  // TODO(crbug.com/389739308): Ensure the acting tab remains valid (i.e.
  // alive and focused), return error otherwise.

  SetState(State::kInvoking);
  // If a navigation committed or the target surface changed between the
  // previous tool finishing and this tool's `Invoke()`, the pending
  // observation's delayer cannot be reused.
  if (pending_observation_ &&
      (pending_observation_->actor_surface != tool.GetTargetActorSurface() ||
       !tool.GetTargetFrame() ||
       !pending_observation_->delayer->IsMonitoringDocumentOf(
           *tool.GetTargetFrame()))) {
    pending_observation_.reset();
  }
  // A pending observation was left by the previous tool in the bundle after
  // checking that this tool's request acts on the same document. Its delayer
  // was armed before the bundle's first tool acted, so a single wait covers the
  // changes made by every tool of the bundle.
  if (!pending_observation_) {
    if (skip_observation_delay_) {
      journal().Log(tool.JournalURL(), task_->id(),
                    "ObservationDelay: Skipped by request", {});
    } else if (std::unique_ptr<ObservationDelayController> delayer =
                   tool.GetObservationDelayer(
                       deferred_observation_
                           ? deferred_observation_->config
                           : observation_page_stability_config_)) {
      pending_observation_.emplace(
          std::move(delayer), tool.GetTargetActorSurface(),
          /*requires_page_stabilization=*/false,
          observation_page_stability_config_.start_delay);
    }
  }
  tool.Invoke(base::BindOnce(&ToolController::DidFinishToolInvoke,
                             weak_ptr_factory_.GetWeakPtr()));
}

void ToolController::Pause() {
  if (active_state_ && state_ == State::kInvoking) {
    active_state_->tool->NotifyPaused();
  }
}

void ToolController::Cancel() {
  StopStabilizationWaitTimer();
  pending_observation_.reset();
  if (settling_delayer_) {
    settling_delayer_.reset();
    weak_ptr_factory_.InvalidateWeakPtrs();
  }
  ResetActiveTool();
}

void ToolController::ResetActiveTool() {
  // Only cancel callbacks and states if the tool has been created.
  if (state_ != State::kInit && state_ != State::kReady) {
    weak_ptr_factory_.InvalidateWeakPtrs();
    StopStabilizationWaitTimer();
    settling_delayer_.reset();
    deferred_observation_.reset();
    if (active_state_) {
      active_state_->tool->Cancel();
    }
    active_state_.reset();
    SetState(State::kReady);
  }
}

void ToolController::DidFinishToolInvoke(ToolResult tool_result) {
  CHECK(active_state_);
  // TODO(crbug.com/574534362): Remove once all tools migrate off
  // mojom::ActionResult.
  CHECK(tool_result.deprecated_action_result());

  // Renderers will mark end of execution time.
  if (!tool_result.deprecated_action_result()->execution_end_time) {
    tool_result.deprecated_action_result()->execution_end_time =
        base::TimeTicks::Now();
  }

  if (!pending_observation_) {
    PostInvokeTool(std::move(tool_result));
    return;
  }

  // The observation now covers this tool too: it waits on this tool's surface
  // (which may have been created during `Invoke()`, e.g. by TabManagementTool)
  // with the max start delay across the bundle, and requires page stabilization
  // if any tool that used it does.
  const Tool& tool = *active_state_->tool;
  pending_observation_->actor_surface = tool.GetTargetActorSurface();
  pending_observation_->start_delay =
      std::max(pending_observation_->start_delay,
               observation_page_stability_config_.start_delay);
  const bool requires_page_stabilization =
      RequiresPageStabilization(*tool_result.deprecated_action_result());
  // A wait was skipped if an earlier tool in the bundle deferred one and this
  // tool needed one too.
  if (pending_observation_->requires_page_stabilization &&
      requires_page_stabilization && tool_result.Ok()) {
    ++skipped_waits_count_;
  }
  pending_observation_->requires_page_stabilization |=
      requires_page_stabilization;

  // Leave the observation pending if the next request continues the bundle,
  // i.e. the caller confirms it acts on the same document and the page didn't
  // start navigating. Otherwise the bundle ends here.
  if (deferred_observation_ && tool_result.Ok()) {
    // Check navigation first: a cross-document navigation also invalidates
    // the document the next request is checked against.
    std::optional<ActorBundleBoundaryReason> boundary_reason =
        GetNavigationBoundaryReason(*pending_observation_->delayer);
    if (!boundary_reason) {
      boundary_reason =
          std::move(deferred_observation_->get_boundary_reason).Run();
    }
    if (!boundary_reason) {
      journal().Log(tool.JournalURL(), task_->id(),
                    "ToolController Deferring Observation", {});
      PostInvokeTool(std::move(tool_result));
      return;
    }
    RecordActorBundleBoundaryReason(*boundary_reason);
    recorded_bundle_boundary_reason_ = true;
  }

  if (!pending_observation_->requires_page_stabilization) {
    pending_observation_.reset();
    PostInvokeTool(std::move(tool_result));
    return;
  }

  if (!pending_observation_->actor_surface.Get()) {
    journal().Log(
        tool.JournalURL(), task_->id(), "ToolController DidFinishToolInvoke",
        JournalDetailsBuilder()
            .AddError("Surface is gone when tool finishes successfully")
            .Build());
    pending_observation_.reset();
    PostInvokeTool(std::move(tool_result));
    return;
  }

  SettlePendingObservation(base::BindOnce(&ToolController::PostInvokeTool,
                                          weak_ptr_factory_.GetWeakPtr(),
                                          std::move(tool_result)));
}

void ToolController::PostInvokeTool(ToolResult tool_result) {
  if (!tool_result.Ok()) {
    CompleteToolRequest(std::move(tool_result));
    return;
  }

  SetState(State::kPostInvoke);
  active_state_->tool->UpdateTaskAfterInvoke(
      *task_, std::move(tool_result),
      base::BindOnce(&ToolController::CompleteToolRequest,
                     weak_ptr_factory_.GetWeakPtr()));
}

void ToolController::CompleteToolRequest(ToolResult tool_result) {
  CHECK(active_state_);
  // TODO(crbug.com/574534362): Remove once all tools migrate off
  // mojom::ActionResult.
  CHECK(tool_result.deprecated_action_result());

  SetState(State::kReady);
  deferred_observation_.reset();
  if (tool_result.Ok()) {
    active_state_->journal_entry->EndEntry(
        JournalDetailsBuilder().Add("result", "success").Build());
  } else {
    active_state_->journal_entry->EndEntry(
        JournalDetailsBuilder()
            .AddError(ToDebugString(*tool_result.deprecated_action_result()))
            .Build());
  }
  if (active_state_->invoke_callback) {
    PostResponseTask(std::move(active_state_->invoke_callback),
                     std::move(tool_result));
  } else {
    CHECK(active_state_->validate_callback);
    PostResponseTask(std::move(active_state_->validate_callback),
                     std::move(tool_result.deprecated_action_result()));
  }
  active_state_.reset();
}

bool ToolController::HasPendingObservation() const {
  return pending_observation_.has_value();
}

bool ToolController::DidRecordBundleBoundaryReason() const {
  return recorded_bundle_boundary_reason_;
}

bool ToolController::HasPendingStabilization() const {
  return pending_observation_ &&
         pending_observation_->requires_page_stabilization;
}

void ToolController::ResetSkippedWaitsCount() {
  skipped_waits_count_ = 0;
}

size_t ToolController::TakeSkippedWaitsCount() {
  return std::exchange(skipped_waits_count_, 0);
}

void ToolController::SettlePendingObservation(base::OnceClosure callback) {
  CHECK(pending_observation_);
  CHECK(!settling_delayer_);

  PendingObservation pending = std::move(*pending_observation_);
  pending_observation_.reset();

  ActorSurface* actor_surface = pending.actor_surface.Get();
  if (!pending.requires_page_stabilization || !actor_surface) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, std::move(callback));
    return;
  }

  journal().Log(actor_surface->GetWebContents()->GetLastCommittedURL(),
                task_->id(), "ToolController Settling Observation", {});
  settling_delayer_ = std::move(pending.delayer);
  settling_delayer_->SetStartDelay(pending.start_delay);
  StartStabilizationWaitTimer();
  settling_delayer_->Wait(
      *actor_surface,
      base::BindOnce(&ToolController::OnPendingObservationSettled,
                     weak_ptr_factory_.GetWeakPtr(), pending.actor_surface,
                     std::move(callback)));
}

void ToolController::OnPendingObservationSettled(
    ActorSurfaceHandle actor_surface_handle,
    base::OnceClosure callback,
    ObservationDelayController::Result observation_result) {
  CHECK(settling_delayer_);

  ActorSurface* actor_surface = actor_surface_handle.Get();
  if (observation_result ==
          ObservationDelayController::Result::kPageNavigated &&
      actor_surface) {
    // The page navigated, restart the observation.
    size_t last_navigation_count = settling_delayer_->NavigationCount();
    journal().Log(actor_surface->GetWebContents()->GetLastCommittedURL(),
                  task_->id(), "ToolController Restarting Observation", {});
    settling_delayer_ = std::make_unique<ObservationDelayController>(
        *actor_surface->GetWebContents()->GetPrimaryMainFrame(), task_->id(),
        journal(), observation_page_stability_config_);
    settling_delayer_->SetNavigationCount(last_navigation_count + 1);
    settling_delayer_->Wait(
        *actor_surface,
        base::BindOnce(&ToolController::OnPendingObservationSettled,
                       weak_ptr_factory_.GetWeakPtr(), actor_surface_handle,
                       std::move(callback)));
    return;
  }

  StopStabilizationWaitTimer();
  settling_delayer_.reset();
  std::move(callback).Run();
}

void ToolController::ResetTotalStabilizationWait() {
  total_stabilization_wait_ = base::TimeDelta();
}

base::TimeDelta ToolController::TakeTotalStabilizationWait() {
  return std::exchange(total_stabilization_wait_, base::TimeDelta());
}

void ToolController::StartStabilizationWaitTimer() {
  CHECK(stabilization_wait_start_time_.is_null());
  stabilization_wait_start_time_ = base::TimeTicks::Now();
}

void ToolController::StopStabilizationWaitTimer() {
  if (stabilization_wait_start_time_.is_null()) {
    return;
  }
  total_stabilization_wait_ +=
      base::TimeTicks::Now() -
      std::exchange(stabilization_wait_start_time_, base::TimeTicks());
}

mojom::ActionResultPtr ToolController::ValidateTarget(const Tool& tool) const {
  ActorSurfaceHandle actor_surface_handle = tool.GetTargetActorSurface();
  if (actor_surface_handle.is_null()) {
    // Not all tools target a surface.
    return MakeOkResult();
  }

  ActorSurface* actor_surface = actor_surface_handle.Get();
  if (!actor_surface) {
    return MakeResult(mojom::ActionResultCode::kTabWentAway,
                      /*requires_page_stabilization=*/false,
                      "The target surface is no longer present.");
  }
  // ActorSurfaceHandle::Get() is profile-agnostic, so verify the surface
  // belongs to this profile.
  if (actor_surface->GetWebContents()->GetBrowserContext() !=
      &tool_delegate_->GetProfile()) {
    return MakeResult(mojom::ActionResultCode::kActionTargetCrossProfile,
                      /*requires_page_stabilization=*/false,
                      "The target surface belongs to a different profile.");
  }
  return MakeOkResult();
}

}  // namespace actor
