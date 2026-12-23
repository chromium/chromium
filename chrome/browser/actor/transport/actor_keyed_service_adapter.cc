// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/transport/actor_keyed_service_adapter.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/types/optional_util.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_surface_registry.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_task_options.h"
#include "chrome/browser/actor/actor_util.h"
#include "chrome/browser/actor/execution_engine.h"
#include "chrome/browser/actor/transport/actuation_yield_coordinator.h"
#include "chrome/browser/actor/transport/tab_context_item_uploader.h"
#include "chrome/browser/actor/transport/yield_screenshot_capturer.h"
#include "chrome/browser/actor/ui/actor_ui_state_manager.h"
#include "chrome/browser/critical_actions/critical_action_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/actor_webui.mojom.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/task_source_info.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "components/critical_actions/core/browser/critical_action_service.h"
#include "components/optimization_guide/proto/features/actions_data.pb.h"
#include "content/public/browser/web_contents.h"
#include "ui/gfx/geometry/size.h"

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

bool CanKeepPauseYieldScreenshot(const ActorTask& task) {
  return task.GetState() == ActorTask::State::kPausedByActor ||
         task.GetState() == ActorTask::State::kWaitingOnUser;
}

bool ShouldCaptureYieldScreenshotForPauseReason(
    proto::PauseTaskRequest::Reason reason) {
  switch (reason) {
    case proto::PauseTaskRequest::YIELD_TO_USER:
    case proto::PauseTaskRequest::AWAITING_USER_CONFIRMATION:
      return true;
    case proto::PauseTaskRequest::REASON_UNSPECIFIED:
    case proto::PauseTaskRequest::USER_REQUESTED:
    default:
      return false;
  }
}

proto::TaskStopped::Reason ToTaskStoppedReason(
    ActorTask::StoppedReason reason) {
  switch (reason) {
    case ActorTask::StoppedReason::kStoppedByUser:
      return proto::TaskStopped::STOPPED_BY_USER;
    case ActorTask::StoppedReason::kUserNavigatedAway:
      return proto::TaskStopped::USER_NAVIGATED_AWAY;
    case ActorTask::StoppedReason::kTabDetached:
      return proto::TaskStopped::TAB_DETACHED;
    case ActorTask::StoppedReason::kShutdown:
      return proto::TaskStopped::BROWSER_SHUTDOWN;
    case ActorTask::StoppedReason::kChromeFailure:
      return proto::TaskStopped::CHROME_FAILURE;
    case ActorTask::StoppedReason::kTaskComplete:
    case ActorTask::StoppedReason::kModelError:
    case ActorTask::StoppedReason::kUserStartedNewChat:
    case ActorTask::StoppedReason::kUserLoadedPreviousChat:
    case ActorTask::StoppedReason::kTimeout:
    case ActorTask::StoppedReason::kAbortedByPolicy:
      return proto::TaskStopped::REASON_UNSPECIFIED;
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
            TaskSourceInfo::Client::kBrowserActuator,
            TaskSourceInfo::Conversation{
                TaskSourceInfo::Conversation::Provider::kGemini,
                conversation_id});
      }
      break;
    }
    case proto::ConversationContext::SOURCE_NOT_SET:
      break;
  }
  return TaskSourceInfo(TaskSourceInfo::Client::kBrowserActuator);
}

// Anchors critical actions logged for `task_id` to the Gemini turn that started
// the task, if `request` has one.
void SetConversationAnchor(Profile* profile,
                           TaskId task_id,
                           const proto::StartTaskRequest& request) {
  const proto::ConversationContext& conversation_context =
      request.conversation_context();
  switch (conversation_context.source_case()) {
    case proto::ConversationContext::kGemini:
      break;
    case proto::ConversationContext::SOURCE_NOT_SET:
      return;
  }
  const proto::ConversationContext::GeminiConversation& gemini_conversation =
      conversation_context.gemini();
  // Linkouts need both IDs, so skip anchoring when either is missing.
  if (gemini_conversation.conversation_id().empty() ||
      gemini_conversation.turn_id().empty()) {
    return;
  }
  critical_actions::CriticalActionService* critical_action_service =
      critical_actions::CriticalActionFactory::GetForProfile(profile);
  if (!critical_action_service) {
    return;
  }
  critical_action_service->SetActorTaskConversationAnchorId(
      base::NumberToString(task_id.value()), gemini_conversation.turn_id());
}

}  // namespace

ActorKeyedServiceAdapter::ActorKeyedServiceAdapter(
    ActorKeyedService* actor_service,
    const EnterprisePolicyChecker* enterprise_policy_checker,
    std::string transport_session_id,
    ActuationFlowLogger::FlowSink flow_log_sink,
    std::unique_ptr<TabContextItemUploader> tab_context_item_uploader)
    : ActorKeyedServiceAdapter(
          actor_service,
          enterprise_policy_checker,
          std::move(transport_session_id),
          std::move(flow_log_sink),
          std::move(tab_context_item_uploader),
          YieldScreenshotCapturer::FetchScreenshotCallback()) {}

ActorKeyedServiceAdapter::ActorKeyedServiceAdapter(
    ActorKeyedService* actor_service,
    const EnterprisePolicyChecker* enterprise_policy_checker,
    std::string transport_session_id,
    ActuationFlowLogger::FlowSink flow_log_sink,
    std::unique_ptr<TabContextItemUploader> tab_context_item_uploader,
    YieldScreenshotCapturer::FetchScreenshotCallback fetch_screenshot)
    : actor_service_(&CHECK_DEREF(actor_service)),
      enterprise_policy_checker_(enterprise_policy_checker),
      transport_session_id_(std::move(transport_session_id)),
      flow_log_sink_(std::move(flow_log_sink)),
      flow_delegate_(*actor_service_),
      // `base::Unretained(this)` is safe: `yield_coordinator_` is destroyed
      // before `actor_service_` and `flow_log_sink_` (see the member order in
      // the header).
      yield_coordinator_(
          base::BindRepeating(&ActorKeyedServiceAdapter::OnYieldBegan,
                              base::Unretained(this)),
          base::BindRepeating(&ActorKeyedServiceAdapter::OnYieldResolved,
                              base::Unretained(this)),
          base::BindRepeating(&ActorKeyedServiceAdapter::OnYieldCancelled,
                              base::Unretained(this))),
      tab_context_item_uploader_(std::move(tab_context_item_uploader)),
      yield_screenshot_capturer_(tab_context_item_uploader_.get(),
                                 std::move(fetch_screenshot)),
      task_delegate_(actor_service_,
                     &yield_coordinator_,
                     tab_context_item_uploader_.get()) {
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

  const int32_t initial_turn_index = StartNextSessionTurn();
  const TaskSourceInfo source_info = BuildTaskSourceInfo(request);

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
      if (!SupportsHeadlessSurfaceCreation()) {
        response.set_status(
            proto::StartTaskResponse::STATUS_TARGET_TAB_NOT_FOUND);
        std::move(callback).Run(TaskId(), std::move(response));
        return;
      }
      options.execution_mode = proto::TargetSurface::HEADLESS;
    } else {
      // Caller specified a target surface (tab or headless); validate it
      // exists.
      const proto::StartTaskResponse::Status status = ValidateExistingSurface(
          *actor_service_, ActorSurfaceHandle::FromRawValue(surface.tab_id()));
      if (status != proto::StartTaskResponse::STATUS_OK) {
        // No task exists yet, so log the failed creation with a temporary
        // logger.
        if (auto flow_logger = ActuationFlowLogger::MaybeCreate(
                source_info, transport_session_id_, /*task_id=*/std::nullopt,
                flow_log_sink_)) {
          flow_logger->LogCreateTask(initial_turn_index);
          flow_logger->LogActuationFailed(
              ActuationFlowLogger::ActuationTurnMetadata::CREATE_TASK_FAILED);
        }
        response.set_status(status);
        std::move(callback).Run(TaskId(), std::move(response));
        return;
      }
      options.webui_task_options->actuation_tab_id = surface.tab_id();
    }
  }

  options.delegate = task_delegate_.GetWeakPtr();
  options.flow_delegate = flow_delegate_.GetWeakPtr();
  // Transport tasks currently have no UI to prompt the user to focus a tab.
  options.can_interrupt_for_focus = false;
  options.transport_session_id = transport_session_id_;
  options.initial_flow_turn_index = initial_turn_index;
  options.flow_log_sink = flow_log_sink_;
  options.skip_history_recording = request.skip_history_recording();
  if (request.has_agent_container_config()) {
    options.agent_container_config = request.agent_container_config();
  }

  TaskId task_id = actor_service_->CreateTaskWithOptions(
      source_info, enterprise_policy_checker_,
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
      if (ActuationFlowLogger* flow_logger = task->flow_logger()) {
        flow_logger->SetPendingFailure(ActuationFlowLogger::FailureDetails{
            .reason = ActuationFlowLogger::ActuationTurnMetadata::
                CREATE_TASK_FAILED});
      }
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

  if (request.capture_yield_screenshots()) {
    yield_screenshot_enabled_tasks_.insert(task_id);
  }

  SetConversationAnchor(actor_service_->GetProfile(), task_id, request);

  started_task_ids_.insert(task_id);
  response.set_status(proto::StartTaskResponse::STATUS_OK);
  std::move(callback).Run(task_id, std::move(response));
}

void ActorKeyedServiceAdapter::StopTask(TaskId task_id,
                                        const proto::StopTaskRequest& request,
                                        StopTaskCallback callback) {
  started_task_ids_.erase(task_id);
  if (auto it = stopped_tasks_.Peek(task_id); it != stopped_tasks_.end()) {
    stopped_tasks_.Erase(it);
  }
  if (!actor_service_->GetTask(task_id)) {
    std::move(callback).Run(false);
    return;
  }

  yield_screenshot_enabled_tasks_.erase(task_id);
  actor_service_->StopTask(task_id, ToStoppedReason(request.reason()));
  std::move(callback).Run(true);
}

void ActorKeyedServiceAdapter::PauseTask(TaskId task_id,
                                         const proto::PauseTaskRequest& request,
                                         PauseTaskCallback callback) {
  if (std::optional<proto::TaskStopped> task_stopped =
          TakeTaskStopped(task_id)) {
    std::move(callback).Run(base::unexpected(std::move(*task_stopped)));
    return;
  }

  proto::PauseTaskResponse response;
  ActorTask* task = actor_service_->GetTask(task_id);
  // Reject duplicate confirmation waits (or interrupting an already-waiting
  // task), while still allowing other pause reasons such as `USER_REQUESTED`
  // to pause a waiting task.
  if (!task || task->IsCompleted() || task->IsUnderUserControl() ||
      (request.reason() ==
           proto::PauseTaskRequest::AWAITING_USER_CONFIRMATION &&
       task->GetState() == ActorTask::State::kWaitingOnUser)) {
    response.set_status(proto::PauseTaskResponse::STATUS_FAILED);
    std::move(callback).Run(std::move(response));
    return;
  }

  const bool should_capture_screenshot =
      ShouldCaptureYieldScreenshotForPauseReason(request.reason()) &&
      yield_screenshot_enabled_tasks_.contains(task_id);
  const bool can_capture_screenshot =
      should_capture_screenshot &&
      base::FeatureList::IsEnabled(kActorYieldScreenshotUpload) &&
      tab_context_item_uploader_ && tab_context_item_uploader_->CanUpload();
  ActorSurfaceHandle surface_handle;
  base::WeakPtr<content::WebContents> weak_web_contents;
  base::ScopedClosureRunner capture_count_lock;
  if (can_capture_screenshot) {
    surface_handle = task->GetLastActuatedActorSurface();
    if (task->HasActorSurface(surface_handle)) {
      const ActorSurface* actor_surface =
          actor_service_->GetSurfaceRegistry().Get(surface_handle);
      content::WebContents* web_contents =
          actor_surface ? actor_surface->GetWebContents() : nullptr;
      if (web_contents && !web_contents->IsCrashed() &&
          !web_contents->IsBeingDestroyed()) {
        weak_web_contents = web_contents->GetWeakPtr();
        // Acquire a capturer count lock before `task->Pause()` /
        // `task->Interrupt()` drops actor tab-keeping so backgrounded tabs stay
        // copyable through capture.
        capture_count_lock = web_contents->IncrementCapturerCount(
            gfx::Size(), /*stay_hidden=*/false, /*stay_awake=*/false,
            /*is_activity=*/false);
      }
    }
  }

  base::WeakPtr<ActorKeyedServiceAdapter> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  switch (request.reason()) {
    case proto::PauseTaskRequest::USER_REQUESTED:
      task->Pause(/*from_actor=*/false);
      break;
    case proto::PauseTaskRequest::AWAITING_USER_CONFIRMATION:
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
  if (weak_this) {
    CancelPendingPauseYieldScreenshot(task_id);
  }
  if (!weak_this) {
    return;
  }
  // A synchronous observer may have stopped the task inside `Pause()` /
  // `Interrupt()`.
  if (std::optional<proto::TaskStopped> task_stopped =
          TakeTaskStopped(task_id)) {
    std::move(callback).Run(base::unexpected(std::move(*task_stopped)));
    return;
  }
  if (!should_capture_screenshot) {
    std::move(callback).Run(std::move(response));
    return;
  }

  // Re-validate the task state, surface ownership, and target `WebContents`
  // after `Pause()` / `Interrupt()`, since synchronous observers may have
  // destroyed or detached the surface or stopped/resumed the task before
  // `pending_pause_yield_screenshots_` is populated.
  ActorTask* paused_task = actor_service_->GetTask(task_id);
  content::WebContents* capture_contents =
      (paused_task && CanKeepPauseYieldScreenshot(*paused_task) &&
       paused_task->HasActorSurface(surface_handle))
          ? weak_web_contents.get()
          : nullptr;
  const YieldScreenshotCapturer::RequestId request_id =
      yield_screenshot_capturer_.CaptureAndUpload(
          capture_contents,
          base::BindOnce(
              &ActorKeyedServiceAdapter::OnPauseYieldScreenshotFinished,
              weak_this, task_id, std::move(response), std::move(callback)),
          std::move(capture_count_lock));
  if (weak_this && request_id != YieldScreenshotCapturer::kInvalidRequestId) {
    pending_pause_yield_screenshots_[task_id] = request_id;
  }
}

void ActorKeyedServiceAdapter::ResumeTask(
    TaskId task_id,
    const proto::ResumeTaskRequest& request,
    ResumeTaskCallback callback) {
  if (std::optional<proto::TaskStopped> task_stopped =
          TakeTaskStopped(task_id)) {
    std::move(callback).Run(base::unexpected(std::move(*task_stopped)));
    return;
  }

  // The actuation transport reuses `PauseTask`/`ResumeTask` for both full
  // pauses (`Pause()`/`Resume()`) and confirmation waits
  // (`Interrupt()`/`Uninterrupt()`, server wiring tracked in
  // crbug.com/596037710). Only uninterrupt confirmation waits; tool-initiated
  // waits (such as login reauthentication, including those with
  // `retain_user_control = true`) keep failing on a stray `ResumeTask()`.
  ActorTask* task = actor_service_->GetTask(task_id);
  const bool is_paused = task && task->IsPaused();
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

  base::WeakPtr<ActorKeyedServiceAdapter> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  // Clear before resuming: state-change observers run synchronously inside
  // `Uninterrupt()`/`Resume()` and may stop or destroy `task` or tear down
  // this adapter.
  task->GetExecutionEngine().set_user_take_over_result(std::nullopt);
  if (is_waiting_for_confirmation) {
    task->Uninterrupt(std::nullopt);
  } else {
    task->Resume();
  }
  if (!weak_this) {
    return;
  }
  // A synchronous observer may have stopped the task inside `Uninterrupt()` /
  // `Resume()`.
  if (std::optional<proto::TaskStopped> task_stopped =
          TakeTaskStopped(task_id)) {
    std::move(callback).Run(base::unexpected(std::move(*task_stopped)));
    return;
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
          &ActorKeyedServiceAdapter::OnObservationsCollectedForResume,
          weak_ptr_factory_.GetWeakPtr(), task_id, base::TimeTicks::Now(),
          std::move(observation_config), std::move(callback)));
}

void ActorKeyedServiceAdapter::Act(TaskId task_id,
                                   const proto::PerformActionsRequest& request,
                                   ActCallback callback) {
  if (std::optional<proto::TaskStopped> task_stopped =
          TakeTaskStopped(task_id)) {
    std::move(callback).Run(base::unexpected(std::move(*task_stopped)));
    return;
  }

  const proto::ObservationConfig* observation_config =
      request.has_observation_config() ? &request.observation_config()
                                       : nullptr;
  base::expected<ActuationYieldCoordinator::StartedAct,
                 ActuationYieldCoordinator::ActCallback>
      started = yield_coordinator_.TryStartAct(
          task_id, observation_config,
          base::BindOnce(&ActorKeyedServiceAdapter::OnActResponse,
                         weak_ptr_factory_.GetWeakPtr(), task_id,
                         std::move(callback)));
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
        ActorTask* task = self->actor_service_->GetTask(id);
        if (!task || task->stopped_reason()) {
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

  const bool turn_started = LogTurnStart(task_id, request.actions_size());

  actor_keyed_service_proto_wrapper_.PerformActions(
      BuildActionsProto(task_id, request),
      /*on_actions_accepted=*/base::OnceClosure(),
      std::move(post_action_observation_mode_callback),
      base::BindOnce(
          &ActorKeyedServiceAdapter::OnActionsPerformed,
          weak_ptr_factory_.GetWeakPtr(), task_id, base::TimeTicks::Now(),
          turn_started,
          turn_started ? request.actions() : ActuationFlowLogger::Actions(),
          std::move(*started)));
}

void ActorKeyedServiceAdapter::ResolveYield(
    TaskId task_id,
    const proto::ResolveYieldRequest& request,
    ResolveYieldCallback callback) {
  if (std::optional<proto::TaskStopped> task_stopped =
          TakeTaskStopped(task_id)) {
    std::move(callback).Run(base::unexpected(std::move(*task_stopped)));
    return;
  }

  yield_coordinator_.ResolveYield(
      task_id, request,
      base::BindOnce(&ActorKeyedServiceAdapter::OnResolveYieldResponse,
                     weak_ptr_factory_.GetWeakPtr(), task_id,
                     std::move(callback)));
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
  if (!request.added_writable_mainframe_origins().empty()) {
    *actions.mutable_task_metadata()
         ->mutable_security()
         ->mutable_added_writable_mainframe_origins() =
        request.added_writable_mainframe_origins();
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

ActuationFlowLogger* ActorKeyedServiceAdapter::GetFlowLogger(
    TaskId task_id) const {
  ActorTask* task = actor_service_->GetTask(task_id);
  return task ? task->flow_logger() : nullptr;
}

int32_t ActorKeyedServiceAdapter::StartNextSessionTurn() {
  if (has_started_any_turn_) {
    ++session_turn_index_;
  }
  has_started_any_turn_ = true;
  return session_turn_index_;
}

bool ActorKeyedServiceAdapter::LogTurnStart(TaskId task_id,
                                            int32_t action_count) {
  ActorTask* task = actor_service_->GetTask(task_id);
  // ActorTask rejects actions while it is completed, under user control, or
  // waiting on the user, so such requests start no turn.
  if (!task || !task->flow_logger() || task->IsCompleted() ||
      task->IsUnderUserControl() ||
      task->GetState() == ActorTask::State::kWaitingOnUser) {
    return false;
  }
  ActuationFlowLogger* flow_logger = task->flow_logger();
  const bool has_previous_turn =
      flow_logger->has_started_turn_beyond_creation();
  // A task's first actions continue the turn that created it.
  const int32_t turn_index =
      has_previous_turn
          ? StartNextSessionTurn()
          : flow_logger->current_turn_index().value_or(session_turn_index_);
  flow_logger->LogModelResponseWithBrowserActionsReceived(
      has_previous_turn, turn_index, action_count);
  return true;
}

void ActorKeyedServiceAdapter::OnObservationsCollectedForResume(
    TaskId task_id,
    base::TimeTicks start_time,
    std::optional<proto::ObservationConfig> observation_config,
    ResumeTaskCallback callback,
    optimization_guide::proto::ActionsResult result) {
  if (std::optional<proto::TaskStopped> task_stopped =
          TakeTaskStopped(task_id)) {
    std::move(callback).Run(base::unexpected(std::move(*task_stopped)));
    return;
  }
  ActorTask* task = actor_service_->GetTask(task_id);
  if (!task || task->IsCompleted() || task->stopped_reason()) {
    proto::ResumeTaskResponse response;
    response.set_status(proto::ResumeTaskResponse::STATUS_FAILED);
    std::move(callback).Run(std::move(response));
    return;
  }
  const proto::ObservationConfig* config =
      base::OptionalToPtr(observation_config);
  bool upload_started = false;
  if (!task->IsUnderUserControl()) {
    if (ActuationFlowLogger* flow_logger = task->flow_logger()) {
      // A resume performs no actions, so `result` holds only capture steps.
      flow_logger->LogLatencyInfo(result, start_time,
                                  ActuationFlowLogger::Actions());
      flow_logger->SetPendingFailure(
          ActuationFlowLogger::ClassifyActionsResultFailure(result, config));
      const proto::ObservationConfig::ObservationLevel level =
          config ? config->level()
                 : proto::ObservationConfig::OBSERVATION_LEVEL_FULL;
      upload_started = result.action_result() ==
                           static_cast<int32_t>(mojom::ActionResultCode::kOk) &&
                       ShouldIncludeObservations(level) &&
                       !result.tabs().empty();
      if (upload_started) {
        flow_logger->LogApcScreenshotUploadStart();
      }
    }
  }

  base::WeakPtr<ActorKeyedServiceAdapter> weak_self =
      weak_ptr_factory_.GetWeakPtr();
  std::move(callback).Run(BuildResumeTaskResponse(std::move(result), config));

  if (upload_started && weak_self) {
    ActorTask* post_task = weak_self->actor_service_->GetTask(task_id);
    if (post_task && !post_task->IsCompleted() &&
        !post_task->IsUnderUserControl()) {
      if (ActuationFlowLogger* flow_logger = post_task->flow_logger()) {
        flow_logger->LogApcScreenshotUploadEnd();
      }
    }
  }
}

void ActorKeyedServiceAdapter::OnActionsPerformed(
    TaskId task_id,
    base::TimeTicks start_time,
    bool turn_started,
    ActuationFlowLogger::Actions actions,
    ActuationYieldCoordinator::StartedAct started_act,
    optimization_guide::proto::ActionsResult result) {
  // A pause, a deleted task, or a rejected turn has no active turn flow, so
  // the response is neither staged as a turn failure nor logged as an upload.
  const auto code =
      static_cast<mojom::ActionResultCode>(result.action_result());
  ActorTask* task = actor_service_->GetTask(task_id);
  const bool log_upload = turn_started && task && !task->IsCompleted() &&
                          !task->stopped_reason() &&
                          !task->IsUnderUserControl() &&
                          code != mojom::ActionResultCode::kTaskPaused &&
                          code != mojom::ActionResultCode::kTaskWentAway;

  // `CompleteAct()` runs the response builder and turn callback synchronously,
  // and the callback may destroy `this`. The builder only runs when a response
  // is sent, so latency, failure staging, and upload steps are logged only for
  // a sent response.
  bool upload_started = false;
  base::WeakPtr<ActorKeyedServiceAdapter> weak_self =
      weak_ptr_factory_.GetWeakPtr();
  yield_coordinator_.CompleteAct(
      std::move(started_act),
      [&](const proto::ObservationConfig* observation_config) {
        if (log_upload) {
          if (ActuationFlowLogger* flow_logger = GetFlowLogger(task_id)) {
            flow_logger->LogLatencyInfo(result, start_time, actions);
            flow_logger->SetPendingFailure(
                ActuationFlowLogger::ClassifyActionsResultFailure(
                    result, observation_config));
            // Unlike a resume, a failed action still returns observations, so
            // the upload steps depend only on whether the response carries
            // observations (see `PopulateBrowserObservations()`).
            const proto::ObservationConfig::ObservationLevel level =
                observation_config
                    ? observation_config->level()
                    : proto::ObservationConfig::OBSERVATION_LEVEL_FULL;
            if (ShouldIncludeObservations(level) && !result.tabs().empty()) {
              flow_logger->LogApcScreenshotUploadStart();
              upload_started = true;
            }
          }
        }
        return BuildPerformActionsResponse(std::move(result),
                                           observation_config);
      });

  if (upload_started && weak_self) {
    ActorTask* post_task = weak_self->actor_service_->GetTask(task_id);
    if (post_task && !post_task->IsCompleted() &&
        !post_task->IsUnderUserControl()) {
      if (ActuationFlowLogger* flow_logger = post_task->flow_logger()) {
        flow_logger->LogApcScreenshotUploadEnd();
      }
    }
  }
}

void ActorKeyedServiceAdapter::CancelPendingPauseYieldScreenshot(
    TaskId task_id) {
  auto it = pending_pause_yield_screenshots_.find(task_id);
  if (it == pending_pause_yield_screenshots_.end()) {
    return;
  }
  const YieldScreenshotCapturer::RequestId request_id = it->second;
  pending_pause_yield_screenshots_.erase(it);
  yield_screenshot_capturer_.Cancel(request_id);
}

void ActorKeyedServiceAdapter::OnPauseYieldScreenshotFinished(
    TaskId task_id,
    proto::PauseTaskResponse response,
    PauseTaskCallback callback,
    proto::YieldScreenshot screenshot) {
  pending_pause_yield_screenshots_.erase(task_id);
  if (std::optional<proto::TaskStopped> task_stopped =
          TakeTaskStopped(task_id)) {
    std::move(callback).Run(base::unexpected(std::move(*task_stopped)));
    return;
  }
  *response.mutable_yield_screenshot() = std::move(screenshot);
  std::move(callback).Run(std::move(response));
}

void ActorKeyedServiceAdapter::OnTaskStateChanged(ActorTask& task) {
  const TaskId task_id = task.id();
  const bool is_completed = task.IsCompleted();
  const bool can_keep_pause_screenshot = CanKeepPauseYieldScreenshot(task);
  const bool should_invalidate_pending_yield = is_completed || task.IsPaused();

  if (is_completed) {
    yield_screenshot_enabled_tasks_.erase(task_id);
    // Record the stop before cancelling a pending pause screenshot, which runs
    // its PauseTask callback synchronously.
    if (started_task_ids_.erase(task_id)) {
      stopped_tasks_.Put(task_id,
                         ToTaskStoppedReason(task.stopped_reason().value()));
    }
  }
  base::WeakPtr<ActorKeyedServiceAdapter> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  if (!can_keep_pause_screenshot) {
    CancelPendingPauseYieldScreenshot(task_id);
    if (!weak_this) {
      return;
    }
  }
  if (should_invalidate_pending_yield) {
    yield_coordinator_.InvalidatePendingYield(task_id);
  }
}

void ActorKeyedServiceAdapter::OnYieldBegan(TaskId task_id) {
  if (ActuationFlowLogger* flow_logger = GetFlowLogger(task_id)) {
    flow_logger->LogUserConfirmationRequired();
  }
}

void ActorKeyedServiceAdapter::OnYieldResolved(TaskId task_id) {
  if (ActuationFlowLogger* flow_logger = GetFlowLogger(task_id)) {
    flow_logger->LogUserProvidedResponse();
  }
}

void ActorKeyedServiceAdapter::OnYieldCancelled(TaskId task_id) {
  if (ActuationFlowLogger* flow_logger = GetFlowLogger(task_id)) {
    flow_logger->CancelUserConfirmation();
  }
}

std::optional<proto::TaskStopped> ActorKeyedServiceAdapter::TakeTaskStopped(
    TaskId task_id) {
  std::optional<proto::TaskStopped::Reason> reason;
  if (auto it = stopped_tasks_.Peek(task_id); it != stopped_tasks_.end()) {
    reason = it->second;
    stopped_tasks_.Erase(it);
  } else if (started_task_ids_.contains(task_id)) {
    // ActorTask::Stop() can run an Act callback before OnTaskStateChanged()
    // records the stop.
    ActorTask* task = actor_service_->GetTask(task_id);
    if (task && task->stopped_reason()) {
      started_task_ids_.erase(task_id);
      reason = ToTaskStoppedReason(*task->stopped_reason());
    }
  }
  if (!reason) {
    return std::nullopt;
  }
  proto::TaskStopped task_stopped;
  task_stopped.set_reason(*reason);
  return task_stopped;
}

void ActorKeyedServiceAdapter::OnActResponse(
    TaskId task_id,
    ActCallback callback,
    proto::PerformActionsResponse response) {
  if (std::optional<proto::TaskStopped> task_stopped =
          TakeTaskStopped(task_id)) {
    std::move(callback).Run(base::unexpected(std::move(*task_stopped)));
    return;
  }
  std::move(callback).Run(std::move(response));
}

void ActorKeyedServiceAdapter::OnResolveYieldResponse(
    TaskId task_id,
    ResolveYieldCallback callback,
    proto::ResolveYieldResponse response) {
  if (std::optional<proto::TaskStopped> task_stopped =
          TakeTaskStopped(task_id)) {
    std::move(callback).Run(base::unexpected(std::move(*task_stopped)));
    return;
  }
  std::move(callback).Run(std::move(response));
}

}  // namespace actor
