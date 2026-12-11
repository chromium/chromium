// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/transport/actor_keyed_service_adapter.h"

#include <stdint.h>

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/types/expected.h"
#include "base/types/optional_util.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_surface_registry.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_task_options.h"
#include "chrome/browser/actor/execution_engine.h"
#include "chrome/browser/actor/transport/actuation_yield_coordinator.h"
#include "chrome/browser/actor/ui/actor_ui_state_manager.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/actor_webui.mojom.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/task_source_info.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "components/optimization_guide/proto/features/actions_data.pb.h"
#include "components/tabs/public/tab_interface.h"

namespace actor {
namespace {

ActorTask::StoppedReason ToStoppedReason(
    proto::StopTaskRequest::Reason reason) {
  switch (reason) {
    case proto::StopTaskRequest::USER_CANCELLED:
      return ActorTask::StoppedReason::kStoppedByUser;
    case proto::StopTaskRequest::TIMEOUT:
      return ActorTask::StoppedReason::kTimeout;
    case proto::StopTaskRequest::POLICY_ABORT:
      return ActorTask::StoppedReason::kAbortedByPolicy;
    case proto::StopTaskRequest::REASON_UNSPECIFIED:
    case proto::StopTaskRequest::TASK_COMPLETED:
    default:
      return ActorTask::StoppedReason::kTaskComplete;
  }
}

proto::PerformActionsResponse::Status ToPerformActionsStatus(
    int32_t action_result) {
  switch (static_cast<mojom::ActionResultCode>(action_result)) {
    case mojom::ActionResultCode::kOk:
      return proto::PerformActionsResponse::STATUS_OK;
    case mojom::ActionResultCode::kActionsCancelled:
      return proto::PerformActionsResponse::STATUS_TASK_CANCELLED;
    case mojom::ActionResultCode::kTaskPaused:
    // Returned by `ActorTask::Act()` when the task is `kWaitingOnUser` (such
    // as during an `AWAITING_USER_CONFIRMATION` pause).
    case mojom::ActionResultCode::kInvalidTaskStateForAct:
      return proto::PerformActionsResponse::STATUS_TASK_PAUSED_BY_USER;
    case mojom::ActionResultCode::kTaskWentAway:
    case mojom::ActionResultCode::kTabWentAway:
      return proto::PerformActionsResponse::STATUS_TAB_DISCONNECTED;
    case mojom::ActionResultCode::kUrlBlocked:
      return proto::PerformActionsResponse::STATUS_SECURITY_VIOLATION;
    default:
      return proto::PerformActionsResponse::STATUS_ACTION_FAILED;
  }
}

proto::BrowserObservation::Status ToBrowserObservationStatus(
    optimization_guide::proto::TabObservation::TabObservationResult result) {
  switch (result) {
    case optimization_guide::proto::TabObservation::TAB_OBSERVATION_OK:
    case optimization_guide::proto::TabObservation::TAB_OBSERVATION_FETCH_ERROR:
    case optimization_guide::proto::TabObservation::
        TAB_OBSERVATION_SCREENSHOT_TIMEOUT:
      return proto::BrowserObservation::STATUS_OBSERVED;
    case optimization_guide::proto::TabObservation::
        TAB_OBSERVATION_TAB_WENT_AWAY:
      return proto::BrowserObservation::STATUS_TAB_WENT_AWAY;
    case optimization_guide::proto::TabObservation::
        TAB_OBSERVATION_PAGE_CRASHED:
      return proto::BrowserObservation::STATUS_PAGE_CRASHED;
    case optimization_guide::proto::TabObservation::
        TAB_OBSERVATION_WEB_CONTENTS_CHANGED:
      return proto::BrowserObservation::STATUS_WEB_CONTENTS_CHANGED;
    case optimization_guide::proto::TabObservation::
        TAB_OBSERVATION_PAGE_CONTEXT_NOT_ELIGIBLE:
      return proto::BrowserObservation::STATUS_NOT_ELIGIBLE;
    case optimization_guide::proto::TabObservation::
        TAB_OBSERVATION_UNKNOWN_ERROR:
    default:
      return proto::BrowserObservation::STATUS_UNKNOWN_ERROR;
  }
}

proto::ObservationError::Code ToScreenshotErrorCode(
    const optimization_guide::proto::TabObservation& tab_obs) {
  if (tab_obs.result() == optimization_guide::proto::TabObservation::
                              TAB_OBSERVATION_SCREENSHOT_TIMEOUT ||
      tab_obs.screenshot_result() ==
          optimization_guide::proto::TabObservation::SCREENSHOT_TIMEOUT) {
    return proto::ObservationError::CODE_TIMEOUT;
  }
  return proto::ObservationError::CODE_FAILED;
}

proto::ObservationError::Code ToPageContentErrorCode(
    const optimization_guide::proto::TabObservation& tab_obs) {
  if (tab_obs.annotated_page_content_result() ==
      optimization_guide::proto::TabObservation::
          ANNOTATED_PAGE_CONTENT_TIMEOUT) {
    return proto::ObservationError::CODE_TIMEOUT;
  }
  return proto::ObservationError::CODE_FAILED;
}

bool ShouldSkipAsyncObservationCollection(
    proto::ObservationConfig::ObservationLevel level) {
  switch (level) {
    case proto::ObservationConfig::OBSERVATION_LEVEL_UNSPECIFIED:
    case proto::ObservationConfig::OBSERVATION_LEVEL_STATUS_ONLY:
    case proto::ObservationConfig::OBSERVATION_LEVEL_SCREENSHOT_ONLY:
    case proto::ObservationConfig::OBSERVATION_LEVEL_APC_ONLY:
    case proto::ObservationConfig::OBSERVATION_LEVEL_FULL:
      return false;
    case proto::ObservationConfig::OBSERVATION_LEVEL_NONE:
    default:
      return true;
  }
}

bool ShouldIncludeObservations(
    proto::ObservationConfig::ObservationLevel level) {
  switch (level) {
    case proto::ObservationConfig::OBSERVATION_LEVEL_UNSPECIFIED:
    case proto::ObservationConfig::OBSERVATION_LEVEL_STATUS_ONLY:
    case proto::ObservationConfig::OBSERVATION_LEVEL_SCREENSHOT_ONLY:
    case proto::ObservationConfig::OBSERVATION_LEVEL_APC_ONLY:
    case proto::ObservationConfig::OBSERVATION_LEVEL_FULL:
      return true;
    case proto::ObservationConfig::OBSERVATION_LEVEL_NONE:
    default:
      return false;
  }
}

bool ShouldIncludeScreenshot(proto::ObservationConfig::ObservationLevel level) {
  switch (level) {
    case proto::ObservationConfig::OBSERVATION_LEVEL_UNSPECIFIED:
    case proto::ObservationConfig::OBSERVATION_LEVEL_SCREENSHOT_ONLY:
    case proto::ObservationConfig::OBSERVATION_LEVEL_FULL:
      return true;
    case proto::ObservationConfig::OBSERVATION_LEVEL_NONE:
    case proto::ObservationConfig::OBSERVATION_LEVEL_STATUS_ONLY:
    case proto::ObservationConfig::OBSERVATION_LEVEL_APC_ONLY:
    default:
      return false;
  }
}

bool ShouldIncludePageContent(
    proto::ObservationConfig::ObservationLevel level) {
  switch (level) {
    case proto::ObservationConfig::OBSERVATION_LEVEL_UNSPECIFIED:
    case proto::ObservationConfig::OBSERVATION_LEVEL_APC_ONLY:
    case proto::ObservationConfig::OBSERVATION_LEVEL_FULL:
      return true;
    case proto::ObservationConfig::OBSERVATION_LEVEL_NONE:
    case proto::ObservationConfig::OBSERVATION_LEVEL_STATUS_ONLY:
    case proto::ObservationConfig::OBSERVATION_LEVEL_SCREENSHOT_ONLY:
    default:
      return false;
  }
}

void PopulateBrowserObservations(
    google::protobuf::RepeatedPtrField<
        optimization_guide::proto::TabObservation>& tabs,
    const proto::ObservationConfig* observation_config,
    google::protobuf::RepeatedPtrField<proto::BrowserObservation>*
        out_observations) {
  proto::ObservationConfig::ObservationLevel level =
      proto::ObservationConfig::OBSERVATION_LEVEL_FULL;
  if (observation_config) {
    level = observation_config->level();
  }
  if (!ShouldIncludeObservations(level)) {
    return;
  }

  for (optimization_guide::proto::TabObservation& tab_obs : tabs) {
    proto::BrowserObservation* browser_obs = out_observations->Add();
    browser_obs->set_tab_id(tab_obs.id());
    if (tab_obs.has_annotated_page_content() &&
        tab_obs.annotated_page_content().has_main_frame_data()) {
      browser_obs->set_current_url(
          tab_obs.annotated_page_content().main_frame_data().url());
    }
    browser_obs->set_status(ToBrowserObservationStatus(tab_obs.result()));
    if (browser_obs->status() != proto::BrowserObservation::STATUS_OBSERVED) {
      continue;
    }

    if (ShouldIncludeScreenshot(level)) {
      if (tab_obs.has_screenshot() && !tab_obs.screenshot().empty()) {
        proto::BinaryData* screenshot_data =
            browser_obs->mutable_screenshot_data();
        screenshot_data->set_inline_data(
            std::move(*tab_obs.mutable_screenshot()));
        if (tab_obs.has_screenshot_mime_type()) {
          screenshot_data->set_mime_type(
              std::move(*tab_obs.mutable_screenshot_mime_type()));
        }
      } else {
        browser_obs->mutable_screenshot_error()->set_code(
            ToScreenshotErrorCode(tab_obs));
      }
    }

    if (ShouldIncludePageContent(level)) {
      if (tab_obs.has_annotated_page_content()) {
        *browser_obs->mutable_inline_annotated_page_content() =
            std::move(*tab_obs.mutable_annotated_page_content());
      } else {
        browser_obs->mutable_page_content_error()->set_code(
            ToPageContentErrorCode(tab_obs));
      }
    }
  }
}

// Returns STATUS_OK if `actor_surface_handle` names a registered surface that
// no task owns, or the failure status otherwise.
proto::StartTaskResponse::Status ValidateExistingSurface(
    ActorKeyedService& actor_service,
    ActorSurfaceHandle actor_surface_handle) {
  if (!actor_service.GetSurfaceRegistry().Get(actor_surface_handle)) {
    return proto::StartTaskResponse::STATUS_TARGET_TAB_NOT_FOUND;
  }
  if (actor_service.GetTaskFromActorSurface(actor_surface_handle)) {
    return proto::StartTaskResponse::STATUS_TARGET_TAB_OWNED_BY_ANOTHER_TASK;
  }
  return proto::StartTaskResponse::STATUS_OK;
}

// Returns the source info for a task started by `request`.
TaskSourceInfo BuildTaskSourceInfo(const proto::StartTaskRequest& request) {
  const proto::ConversationContext& conversation_context =
      request.conversation_context();
  switch (conversation_context.source_case()) {
    case proto::ConversationContext::kGemini: {
      const std::string& conversation_id =
          conversation_context.gemini().conversation_id();
      if (!conversation_id.empty()) {
        return TaskSourceInfo(
            TaskSourceInfo::Client::kBrowserActuator, /*id=*/std::nullopt,
            TaskSourceInfo::Conversation{
                TaskSourceInfo::Conversation::Provider::kGemini,
                conversation_id});
      }
      break;
    }
    case proto::ConversationContext::SOURCE_NOT_SET:
      break;
  }
  return TaskSourceInfo(TaskSourceInfo::Client::kBrowserActuator,
                        /*id=*/std::nullopt);
}

}  // namespace

ActorKeyedServiceAdapter::ActorKeyedServiceAdapter(
    ActorKeyedService* actor_service,
    const EnterprisePolicyChecker* enterprise_policy_checker,
    std::string transport_session_id)
    : actor_service_(&CHECK_DEREF(actor_service)),
      enterprise_policy_checker_(enterprise_policy_checker),
      transport_session_id_(std::move(transport_session_id)),
      flow_delegate_(*actor_service_) {
  CHECK(enterprise_policy_checker_);
  CHECK(!transport_session_id_.empty());
  task_state_changed_subscription_ =
      actor_service_->AddTaskStateChangedCallback(
          base::BindRepeating(&ActorKeyedServiceAdapter::OnTaskStateChanged,
                              base::Unretained(this)));
}

ActorKeyedServiceAdapter::~ActorKeyedServiceAdapter() = default;

void ActorKeyedServiceAdapter::StartTask(const proto::StartTaskRequest& request,
                                         StartTaskCallback callback) {
  ActorTaskOptions options;
  options.webui_task_options = webui::mojom::TaskOptions::New();
  if (!request.task_title().empty()) {
    options.webui_task_options->title = request.task_title();
  }

  proto::StartTaskResponse response;
  // TODO(crbug.com/576384635): Support binding multiple initial target surfaces
  // and failing task creation on unbindable tabs in ActorKeyedService.
  if (!request.target_surfaces().empty()) {
    const proto::TargetSurface& surface = request.target_surfaces(0);
    // `tab_id` holds an actor surface ID, so it can name a tab-backed or a
    // headless surface. An unset or 0 ID asks Chrome to create a surface.
    // ActorKeyedService creates one only for HEADLESS targets. For other modes,
    // the registry lookup below finds no surface.
    if (surface.tab_id() == 0 &&
        surface.execution_mode() == proto::TargetSurface::HEADLESS) {
      options.execution_mode = proto::TargetSurface::HEADLESS;
    } else {
      const proto::StartTaskResponse::Status status = ValidateExistingSurface(
          *actor_service_, ActorSurfaceHandle::FromRawValue(surface.tab_id()));
      if (status != proto::StartTaskResponse::STATUS_OK) {
        response.set_status(status);
        std::move(callback).Run(TaskId(), std::move(response));
        return;
      }
      options.webui_task_options->actuation_tab_id = surface.tab_id();
    }
  }

  options.delegate = weak_ptr_factory_.GetWeakPtr();
  options.flow_delegate = flow_delegate_.GetWeakPtr();
  // Transport tasks currently have no UI to prompt the user to focus a tab.
  options.can_interrupt_for_focus = false;
  options.transport_session_id = transport_session_id_;
  if (request.has_agent_container_config()) {
    options.agent_container_config = request.agent_container_config();
  }

  TaskId task_id = actor_service_->CreateTaskWithOptions(
      BuildTaskSourceInfo(request), enterprise_policy_checker_,
      ui::ActorUiStateManager::Get(actor_service_->GetProfile()),
      std::move(options));

  if (!request.target_surfaces().empty()) {
    ActorTask* task = actor_service_->GetTask(task_id);
    CHECK(task);
    // A new task's last actuated surface is the surface it bound at creation:
    // the surface in `tab_id` or a new headless surface.
    const ActorSurfaceHandle bound_handle = task->GetLastActuatedActorSurface();
    const ActorSurface* bound_actor_surface =
        actor_service_->GetSurfaceRegistry().Get(bound_handle);
    if (!bound_actor_surface) {
      actor_service_->StopTask(task_id,
                               ActorTask::StoppedReason::kChromeFailure);
      response.set_status(
          proto::StartTaskResponse::STATUS_TARGET_TAB_NOT_FOUND);
      std::move(callback).Run(TaskId(), std::move(response));
      return;
    }
    proto::StartTaskResponse::BoundSurface* bound_surface =
        response.add_bound_surfaces();
    bound_surface->set_tab_id(bound_handle.raw_value());
    bound_surface->set_execution_mode(bound_actor_surface->IsTab()
                                          ? proto::TargetSurface::HEADED
                                          : proto::TargetSurface::HEADLESS);
  }

  response.set_status(proto::StartTaskResponse::STATUS_OK);
  std::move(callback).Run(task_id, std::move(response));
}

void ActorKeyedServiceAdapter::StopTask(TaskId task_id,
                                        const proto::StopTaskRequest& request,
                                        StopTaskCallback callback) {
  if (!actor_service_->GetTask(task_id)) {
    std::move(callback).Run(false);
    return;
  }

  actor_service_->StopTask(task_id, ToStoppedReason(request.reason()));
  std::move(callback).Run(true);
}

void ActorKeyedServiceAdapter::PauseTask(TaskId task_id,
                                         const proto::PauseTaskRequest& request,
                                         PauseTaskCallback callback) {
  proto::PauseTaskResponse response;
  ActorTask* task = actor_service_->GetTask(task_id);
  if (!task || task->IsCompleted() || task->IsUnderUserControl()) {
    response.set_status(proto::PauseTaskResponse::STATUS_FAILED);
    std::move(callback).Run(std::move(response));
    return;
  }

  switch (request.reason()) {
    case proto::PauseTaskRequest::USER_REQUESTED:
      task->Pause(/*from_actor=*/false);
      break;
    case proto::PauseTaskRequest::AWAITING_USER_CONFIRMATION:
      // Reject duplicate confirmation waits (or interrupting an already-waiting
      // task), while still allowing other pause reasons such as
      // `USER_REQUESTED` to pause a waiting task.
      if (task->GetState() == ActorTask::State::kWaitingOnUser) {
        response.set_status(proto::PauseTaskResponse::STATUS_FAILED);
        std::move(callback).Run(std::move(response));
        return;
      }
      // The server sends `AWAITING_USER_CONFIRMATION` between actions while
      // waiting for a caller-collected confirmation; `Interrupt()` pauses
      // rather than cancels any in-flight action.
      task->Interrupt(/*retain_user_control=*/false,
                      ActorTask::InterruptReason::kWaitingUserConfirmation);
      break;
    case proto::PauseTaskRequest::REASON_UNSPECIFIED:
    case proto::PauseTaskRequest::YIELD_TO_USER:
    default:
      task->Pause(/*from_actor=*/true);
      break;
  }
  response.set_status(proto::PauseTaskResponse::STATUS_OK);
  std::move(callback).Run(std::move(response));
}

void ActorKeyedServiceAdapter::ResumeTask(
    TaskId task_id,
    const proto::ResumeTaskRequest& request,
    ResumeTaskCallback callback) {
  ActorTask* task = actor_service_->GetTask(task_id);
  const bool is_paused =
      task && (task->GetState() == ActorTask::State::kPausedByActor ||
               task->GetState() == ActorTask::State::kPausedByUser);
  // Only uninterrupt confirmation waits; tool-initiated waits (such as login
  // reauthentication, including those with `retain_user_control = true`) keep
  // failing on a stray `ResumeTask()`.
  const bool is_waiting_for_confirmation =
      task && task->GetState() == ActorTask::State::kWaitingOnUser &&
      task->GetInterruptReason() ==
          ActorTask::InterruptReason::kWaitingUserConfirmation;
  if (!task || (!is_paused && !is_waiting_for_confirmation)) {
    proto::ResumeTaskResponse response;
    response.set_status(proto::ResumeTaskResponse::STATUS_FAILED);
    std::move(callback).Run(std::move(response));
    return;
  }

  // Clear before resuming: state-change observers run synchronously inside
  // `Uninterrupt()`/`Resume()` and may stop or destroy `task`.
  task->GetExecutionEngine().set_user_take_over_result(std::nullopt);
  if (is_waiting_for_confirmation) {
    task->Uninterrupt(std::nullopt);
  } else {
    task->Resume();
  }

  std::optional<proto::ObservationConfig> observation_config;
  if (request.has_observation_config()) {
    observation_config = request.observation_config();
  }
  const bool skip_async_observation_collection =
      observation_config &&
      ShouldSkipAsyncObservationCollection(observation_config->level());
  actor_keyed_service_proto_wrapper_.CollectObservations(
      task_id, skip_async_observation_collection,
      base::BindOnce(
          [](std::optional<proto::ObservationConfig> observation_config,
             ResumeTaskCallback callback,
             optimization_guide::proto::ActionsResult result) {
            std::move(callback).Run(BuildResumeTaskResponse(
                std::move(result), base::OptionalToPtr(observation_config)));
          },
          std::move(observation_config), std::move(callback)));
}

void ActorKeyedServiceAdapter::Act(TaskId task_id,
                                   const proto::PerformActionsRequest& request,
                                   ActCallback callback) {
  const proto::ObservationConfig* observation_config =
      request.has_observation_config() ? &request.observation_config()
                                       : nullptr;
  base::expected<ActuationYieldCoordinator::StartedAct, ActCallback> started =
      yield_coordinator_.TryStartAct(task_id, observation_config,
                                     std::move(callback));
  if (!started.has_value()) {
    proto::PerformActionsResponse response;
    response.set_status(proto::PerformActionsResponse::STATUS_ACTION_FAILED);
    response.set_action_status_code(
        static_cast<int32_t>(mojom::ActionResultCode::kInvalidTaskStateForAct));
    std::move(started.error()).Run(std::move(response));
    return;
  }

  const uint64_t generation = started->generation();
  auto post_action_observation_mode_callback = base::BindOnce(
      [](base::WeakPtr<ActorKeyedServiceAdapter> self, TaskId id, uint64_t gen)
          -> ActorKeyedServiceProtoWrapper::PostActionObservationMode {
        using Mode = ActorKeyedServiceProtoWrapper::PostActionObservationMode;
        if (!self) {
          return Mode::kSkipAll;
        }
        ActuationYieldCoordinator::ObservationPolicy policy =
            self->yield_coordinator_.GetObservationPolicyForAct(id, gen);
        if (policy.skip_observations) {
          return Mode::kSkipAll;
        }
        if (policy.config.has_value() &&
            ShouldSkipAsyncObservationCollection(policy.config->level())) {
          return Mode::kSkipAsync;
        }
        return Mode::kCollectAll;
      },
      weak_ptr_factory_.GetWeakPtr(), task_id, generation);

  actor_keyed_service_proto_wrapper_.PerformActions(
      BuildActionsProto(task_id, request),
      /*on_actions_accepted=*/base::OnceClosure(),
      std::move(post_action_observation_mode_callback),
      base::BindOnce(
          [](base::WeakPtr<ActorKeyedServiceAdapter> self,
             ActuationYieldCoordinator::StartedAct started_act,
             optimization_guide::proto::ActionsResult result) {
            if (!self) {
              return;
            }
            self->yield_coordinator_.CompleteAct(
                std::move(started_act),
                base::BindOnce(
                    &ActorKeyedServiceAdapter::BuildPerformActionsResponse,
                    std::move(result)));
          },
          weak_ptr_factory_.GetWeakPtr(), std::move(*started)));
}

void ActorKeyedServiceAdapter::ResolveYield(
    TaskId task_id,
    const proto::ResolveYieldRequest& request,
    ResolveYieldCallback callback) {
  yield_coordinator_.ResolveYield(task_id, request, std::move(callback));
}

// static
optimization_guide::proto::Actions ActorKeyedServiceAdapter::BuildActionsProto(
    TaskId task_id,
    const proto::PerformActionsRequest& request) {
  optimization_guide::proto::Actions actions;
  actions.set_task_id(task_id.value());
  *actions.mutable_actions() = request.actions();
  if (request.has_agent_container_config()) {
    *actions.mutable_task_metadata()
         ->mutable_security()
         ->mutable_agent_container_config() = request.agent_container_config();
  }
  return actions;
}

// static
proto::PerformActionsResponse
ActorKeyedServiceAdapter::BuildPerformActionsResponse(
    optimization_guide::proto::ActionsResult result,
    const proto::ObservationConfig* observation_config) {
  proto::PerformActionsResponse response;
  response.set_status(ToPerformActionsStatus(result.action_result()));
  response.set_action_status_code(result.action_result());
  if (result.has_index_of_failed_action() &&
      result.index_of_failed_action() >= 0) {
    response.set_failed_action_index(result.index_of_failed_action());
  }
  for (std::string& info : *result.mutable_extra_information()) {
    response.add_extra_information(std::move(info));
  }

  PopulateBrowserObservations(*result.mutable_tabs(), observation_config,
                              response.mutable_observations());
  return response;
}

// static
proto::ResumeTaskResponse ActorKeyedServiceAdapter::BuildResumeTaskResponse(
    optimization_guide::proto::ActionsResult result,
    const proto::ObservationConfig* observation_config) {
  proto::ResumeTaskResponse response;
  if (result.action_result() !=
      static_cast<int32_t>(mojom::ActionResultCode::kOk)) {
    response.set_status(proto::ResumeTaskResponse::STATUS_FAILED);
    return response;
  }
  response.set_status(proto::ResumeTaskResponse::STATUS_OK);
  PopulateBrowserObservations(*result.mutable_tabs(), observation_config,
                              response.mutable_observations());
  return response;
}

void ActorKeyedServiceAdapter::OnTabAddedToTask(
    TaskId task_id,
    const tabs::TabInterface::Handle& tab_handle) {}

void ActorKeyedServiceAdapter::OnTaskTabsVisibilityChanged(
    TaskId task_id,
    bool has_visible_tab) {}

void ActorKeyedServiceAdapter::RequestToShowCredentialSelectionDialog(
    TaskId task_id,
    const base::flat_map<std::string, gfx::Image>& icons,
    const std::vector<actor_login::Credential>& credentials,
    CredentialSelectedCallback callback) {
  // TODO(crbug.com/591850687): Forward credential selection request over
  // transport instead of failing the task.
  auto response = webui::mojom::SelectCredentialDialogResponse::New();
  response->task_id = task_id.value();
  FailTaskForUnsupportedRequest(
      task_id, base::BindOnce(std::move(callback), std::move(response)));
}

void ActorKeyedServiceAdapter::RequestToShowUserConfirmationDialog(
    TaskId task_id,
    const url::Origin& navigation_origin,
    bool for_blocklisted_origin,
    UserConfirmationDialogCallback callback) {
  // TODO(crbug.com/591851144): Forward user confirmation request over
  // transport instead of failing the task.
  FailTaskForUnsupportedRequest(
      task_id,
      base::BindOnce(
          std::move(callback),
          webui::mojom::UserConfirmationDialogResponse::New(
              webui::mojom::ConfirmationRequestResult::NewPermissionGranted(
                  false))));
}

void ActorKeyedServiceAdapter::RequestToConfirmNavigation(
    TaskId task_id,
    const url::Origin& navigation_origin,
    NavigationConfirmationCallback callback) {
  // TODO(crbug.com/591850700): Forward navigation confirmation request over
  // transport. Until then, auto-approve without stopping the task so
  // navigations can complete, and revisit the `Actor.NavigationGating` metrics
  // this records. The response is posted so the requesting tool is never
  // re-entered.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          std::move(callback),
          webui::mojom::NavigationConfirmationResponse::New(
              webui::mojom::ConfirmationRequestResult::NewPermissionGranted(
                  true))));
}

void ActorKeyedServiceAdapter::RequestToShowAutofillSuggestionsDialog(
    TaskId task_id,
    std::vector<autofill::ActorFormFillingRequest> requests,
    base::WeakPtr<AutofillSelectionDialogEventHandler> event_handler,
    AutofillSuggestionSelectedCallback callback) {
  // TODO(crbug.com/591851968): Forward autofill suggestions request over
  // transport instead of failing the task.
  FailTaskForUnsupportedRequest(
      task_id,
      base::BindOnce(
          std::move(callback),
          webui::mojom::SelectAutofillSuggestionsDialogResponse::New(
              task_id.value(),
              webui::mojom::SelectAutofillSuggestionsDialogResult::
                  NewErrorReason(
                      webui::mojom::SelectAutofillSuggestionsDialogErrorReason::
                          kNoActorTaskDelegate))));
}

void ActorKeyedServiceAdapter::RequestToShowGmailOtpOptInDialog(
    TaskId task_id,
    GmailOtpOptInCallback callback) {
  // TODO(crbug.com/591851224): Forward Gmail OTP opt-in request over transport
  // instead of failing the task.
  FailTaskForUnsupportedRequest(
      task_id,
      base::BindOnce(
          std::move(callback),
          webui::mojom::GmailOtpOptInResult::NewErrorReason(
              webui::mojom::GmailOtpErrorReason::kRequestPromiseNoSubscriber)));
}

void ActorKeyedServiceAdapter::RequestToShowGmailOtpConfirmationDialog(
    TaskId task_id,
    const std::string& verification_code,
    const std::string& sender_address,
    GmailOtpConfirmationCallback callback) {
  // TODO(crbug.com/591850809): Forward Gmail OTP confirmation request over
  // transport instead of failing the task.
  FailTaskForUnsupportedRequest(
      task_id,
      base::BindOnce(
          std::move(callback),
          webui::mojom::GmailOtpConfirmationResult::NewErrorReason(
              webui::mojom::GmailOtpErrorReason::kRequestPromiseNoSubscriber)));
}

void ActorKeyedServiceAdapter::FailTaskForUnsupportedRequest(
    TaskId task_id,
    base::OnceClosure respond) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&ActorKeyedServiceAdapter::RespondAndStopTask,
                                weak_ptr_factory_.GetWeakPtr(), task_id,
                                std::move(respond)));
}

void ActorKeyedServiceAdapter::RespondAndStopTask(TaskId task_id,
                                                  base::OnceClosure respond) {
  std::move(respond).Run();
  actor_service_->StopTask(task_id, ActorTask::StoppedReason::kChromeFailure);
}

void ActorKeyedServiceAdapter::OnTaskStateChanged(ActorTask& task) {
  if (task.IsCompleted() ||
      task.GetState() == ActorTask::State::kPausedByActor ||
      task.GetState() == ActorTask::State::kPausedByUser) {
    yield_coordinator_.InvalidatePendingYield(task.id());
  }
}

void ActorKeyedServiceAdapter::DidToolValidation(
    TaskId task_id,
    const ToolRequest& request,
    ToolValidationCallback callback) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback), MakeOkResult()));
}

}  // namespace actor
