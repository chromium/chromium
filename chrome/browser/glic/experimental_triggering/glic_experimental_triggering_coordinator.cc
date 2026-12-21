// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/experimental_triggering/glic_experimental_triggering_coordinator.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "base/check.h"
#include "base/containers/flat_map.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/strcat.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_actions_runner.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_proto_conversion.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/glic/actor/glic_actor_policy_checker.h"
#include "chrome/browser/glic/common/glic_locked_fullscreen.h"
#include "chrome/browser/glic/experimental_opt_in/glic_experimental_opt_in_controller.h"
#include "chrome/browser/glic/experimental_triggering/actor_log.h"
#include "chrome/browser/glic/experimental_triggering/glic_experimental_triggering_converters.h"
#include "chrome/browser/glic/experimental_triggering/glic_experimental_triggering_manager.h"
#include "chrome/browser/glic/experimental_triggering/glic_experimental_triggering_metrics.h"
#include "chrome/browser/glic/experimental_triggering/glic_experimental_triggering_types.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_api_metrics.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_feature.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_passkeys.h"
#include "chrome/browser/glic/public/glic_provider_metrics.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/public/service/glic_instance_coordinator.h"
#include "chrome/browser/glic/service/glic_instance_impl.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/common/chrome_features.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/core/task_source_info.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/sharing_message/proto/glic_experimental_triggering.pb.h"
#include "components/sync_device_info/device_info.h"
#include "components/tabs/public/tab_interface.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/browser_commands.h"  // nogncheck
#else
#include "base/android/application_status_listener.h"
#include "base/android/device_info.h"
#include "base/callback_list.h"
#include "base/timer/wall_clock_timer.h"
#include "chrome/browser/glic/android/glic_helper_android.h"
#include "chrome/browser/glic/experimental_triggering/glic_background_opt_in_notifier_android.h"
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "ui/base/base_window.h"
#endif

namespace glic {

namespace {

const base::FeatureParam<base::TimeDelta>
    kGlicExperimentalTriggeringScriptToolsTimeout{
        &features::kGlicExperimentalTriggeringScriptTools, "timeout",
        base::Minutes(2)};

GlicInvokeOptions CreateInvokeOptions(
    const ExperimentalTriggeringRequest& request,
    BrowserWindowInterface* window,
    tabs::TabInterface* tab) {
  GlicInvokeOptions options{mojom::InvocationSource::kExperimentalTriggering};

  if (tab) {
    options.target.surface = ExistingTab{tab->GetHandle()};
  } else {
    LastActiveOrNew last_active_or_new;
    last_active_or_new.window = window;
    last_active_or_new.open_in_foreground = false;
    options.target.surface = last_active_or_new;
  }
  options.target.actuation_target = mojom::ActuationTarget::kTargetSurface;

  options.timeout = base::Minutes(5);

  if (std::holds_alternative<TriggerActuationRequest>(request.payload)) {
    const auto& trigger_req =
        std::get<TriggerActuationRequest>(request.payload);
    options.feature_mode = mojom::FeatureMode::kExperimentalTriggering;
    if (!trigger_req.initial_prompt.empty()) {
      options.prompts.push_back(trigger_req.initial_prompt);
    }
    auto et_payload = mojom::ExperimentalTriggeringPayload::New();
    et_payload->payment_metadata = trigger_req.payment_metadata;
    options.source_or_payload =
        mojom::InvocationPayload::NewExperimentalTriggering(
            std::move(et_payload));
  } else if (std::holds_alternative<ContinueActuationRequest>(
                 request.payload)) {
    options.feature_mode = mojom::FeatureMode::kActuation;
    options.supersede_if_in_progress = true;
    const auto& continue_req =
        std::get<ContinueActuationRequest>(request.payload);
    if (!continue_req.continuation_prompt.empty()) {
      options.prompts.push_back(continue_req.continuation_prompt);
    }
  }

  if (request.task_metadata.has_value() &&
      request.task_metadata->parent_conversation_metadata.has_value()) {
    const auto& parent_metadata =
        *request.task_metadata->parent_conversation_metadata;
    auto context = mojom::AdditionalContext::New();
    context->source = mojom::AdditionalContextSource::kExperimentalTriggering;
    auto parent_conversation = mojom::ParentConversationMetadata::New();
    if (!parent_metadata.conversation_id.empty()) {
      parent_conversation->conversation_id = parent_metadata.conversation_id;
    }
    if (!parent_metadata.conversation_title.empty()) {
      parent_conversation->conversation_title =
          parent_metadata.conversation_title;
    }
    context->parts.push_back(
        mojom::AdditionalContextPart::NewParentConversationMetadata(
            std::move(parent_conversation)));
    options.additional_context = AdditionalTabContext(
        std::move(context), content::GlobalRenderFrameHostId(),
        PolicyCheck::kNone);
  }

  if (request.task_metadata.has_value() &&
      !request.task_metadata->conversation_id.empty()) {
    options.target.conversation =
        ConversationId(request.task_metadata->conversation_id);
  } else {
    options.target.conversation = NewConversation();
  }
  return options;
}

// Builds base response metadata for synchronous request replies (using incoming
// request metadata).
ExperimentalTriggeringResponse CreateBaseResponseMessage(
    const std::string& context_id,
    const TaskMetadata* request_task_metadata,
    int64_t sender_sequence_number) {
  ExperimentalTriggeringResponse response;
  response.context_id = context_id;
  TaskMetadata metadata;
  if (request_task_metadata) {
    metadata.conversation_id = request_task_metadata->conversation_id;
    metadata.task_id = request_task_metadata->task_id;
    if (request_task_metadata->sender_sequence_number.has_value()) {
      metadata.last_seen_sequence_number =
          request_task_metadata->sender_sequence_number;
    }
  }
  metadata.sender_sequence_number = sender_sequence_number;
  response.task_metadata = std::move(metadata);
  return response;
}

// Builds a complete task update response for synchronous request replies.
ExperimentalTriggeringResponse CreateResponseMessage(
    const std::string& context_id,
    TaskUpdate::State state,
    std::optional<TaskUpdate::DataType> data_type,
    const std::string& message,
    const TaskMetadata* request_task_metadata,
    int64_t sender_sequence_number,
    std::map<std::string, std::string> task_update_metadata) {
  if (data_type == TaskUpdate::DataType::kErrorMessage) {
    DLOG(WARNING) << message;
  }
  ExperimentalTriggeringResponse response = CreateBaseResponseMessage(
      context_id, request_task_metadata, sender_sequence_number);
  TaskUpdate task_update;
  task_update.state = state;
  task_update.data_type = data_type;
  task_update.data = message;
  task_update.metadata = std::move(task_update_metadata);
  response.task_update = std::move(task_update);
  return response;
}

ExperimentalTriggeringResponse CreateResponseMessage(
    const std::string& context_id,
    TaskUpdate::State state,
    std::optional<TaskUpdate::DataType> data_type,
    const std::string& message,
    const TaskMetadata* request_task_metadata,
    int64_t sender_sequence_number) {
  return CreateResponseMessage(context_id, state, data_type, message,
                               request_task_metadata, sender_sequence_number,
                               /*task_update_metadata=*/{});
}

void RejectProtoMessage(
    const std::string& context_id,
    const components_sharing_message::GlicExperimentalTriggering& proto,
    ScopedIncomingMessageResultLogger& result_logger,
    GlicExperimentalTriggeringIncomingMessageResult result,
    const std::string& error_message,
    GlicExperimentalTriggeringResponseCallback response_callback,
    std::map<std::string, std::string> task_update_metadata) {
  result_logger.set_result(result);
  std::optional<TaskMetadata> request_metadata = ProtoToTaskMetadata(proto);
  std::move(response_callback)
      .Run(CreateResponseMessage(
          context_id, TaskUpdate::State::kFailed,
          TaskUpdate::DataType::kErrorMessage, error_message,
          request_metadata.has_value() ? &*request_metadata : nullptr,
          /*sender_sequence_number=*/0, std::move(task_update_metadata)));
}

void RejectProtoMessage(
    const std::string& context_id,
    const components_sharing_message::GlicExperimentalTriggering& proto,
    ScopedIncomingMessageResultLogger& result_logger,
    GlicExperimentalTriggeringIncomingMessageResult result,
    const std::string& error_message,
    GlicExperimentalTriggeringResponseCallback response_callback) {
  RejectProtoMessage(context_id, proto, result_logger, result, error_message,
                     std::move(response_callback), /*task_update_metadata=*/{});
}

// Builds a device opt-in response for synchronous request replies.
ExperimentalTriggeringResponse CreateDeviceOptInResponse(
    const std::string& context_id,
    DeviceOptInResult opt_in_result,
    const TaskMetadata* request_task_metadata,
    int64_t sender_sequence_number) {
  ExperimentalTriggeringResponse response = CreateBaseResponseMessage(
      context_id, request_task_metadata, sender_sequence_number);
  response.device_opt_in_result = opt_in_result;
  return response;
}

// Builds a screenshot result with the specified status and tokens.
ScreenshotResult CreateScreenshotResult(
    ScreenshotResult::Status status,
    std::string_view file_token = {},
    std::vector<uint8_t> request_token = {}) {
  ScreenshotResult result;
  result.status = status;
  if (!file_token.empty()) {
    result.file_token = std::string(file_token);
  }
  if (!request_token.empty()) {
    result.request_token = std::move(request_token);
  }
  return result;
}

// Builds a screenshot result response for synchronous request replies.
ExperimentalTriggeringResponse CreateScreenshotResultResponse(
    const std::string& context_id,
    ScreenshotResult screenshot_result,
    const TaskMetadata* request_task_metadata,
    int64_t sender_sequence_number) {
  ExperimentalTriggeringResponse response = CreateBaseResponseMessage(
      context_id, request_task_metadata, sender_sequence_number);
  response.screenshot_result = std::move(screenshot_result);
  return response;
}

// Builds a confirmation result with the specified status.
ConfirmationResult CreateConfirmationResult(ConfirmationResult::Status status,
                                            std::string error_message = {}) {
  ConfirmationResult result;
  result.status = status;
  result.error_message = std::move(error_message);
  return result;
}

// Builds a confirmation result response for synchronous request replies.
ExperimentalTriggeringResponse CreateConfirmationResultResponse(
    const std::string& context_id,
    ConfirmationResult confirmation_result,
    const TaskMetadata* request_task_metadata,
    int64_t sender_sequence_number) {
  ExperimentalTriggeringResponse response = CreateBaseResponseMessage(
      context_id, request_task_metadata, sender_sequence_number);
  response.confirmation_result = std::move(confirmation_result);
  return response;
}

// Builds base response metadata for asynchronous Mojo updates and callbacks
// (using instance state or stored request metadata).
ExperimentalTriggeringResponse CreateBaseResponse(
    const std::string& context_id,
    int64_t sender_sequence_number,
    std::optional<int64_t> last_seen_sequence_number,
    const GlicInstance* instance,
    std::string_view conversation_id = {},
    std::string_view task_id = {}) {
  ExperimentalTriggeringResponse response;
  response.context_id = context_id;
  TaskMetadata metadata;
  metadata.sender_sequence_number = sender_sequence_number;
  if (last_seen_sequence_number.has_value()) {
    metadata.last_seen_sequence_number = last_seen_sequence_number;
  }
  if (instance && instance->conversation_id()) {
    metadata.conversation_id = *instance->conversation_id();
  } else if (!conversation_id.empty()) {
    metadata.conversation_id = std::string(conversation_id);
  }
  if (!task_id.empty()) {
    metadata.task_id = std::string(task_id);
  }
  response.task_metadata = std::move(metadata);
  return response;
}

GlicExperimentalTriggeringExecutionOutcome GlicInvokeErrorToOutcome(
    GlicInvokeError error,
    bool client_connected) {
  switch (error) {
    case GlicInvokeError::kTimeout:
      return client_connected ? GlicExperimentalTriggeringExecutionOutcome::
                                    kTimeoutWaitingForActuation
                              : GlicExperimentalTriggeringExecutionOutcome::
                                    kTimeoutWaitingForClient;
    case GlicInvokeError::kInvokeInProgress:
      return GlicExperimentalTriggeringExecutionOutcome::
          kInvokeErrorInvokeInProgress;
    case GlicInvokeError::kTabClosed:
      return GlicExperimentalTriggeringExecutionOutcome::kInvokeErrorTabClosed;
    default:
      return GlicExperimentalTriggeringExecutionOutcome::kInvokeErrorOther;
  }
}

bool IsChromeDiagnosticMetadataKey(std::string_view key) {
  static_assert(kMetadataTimeToPanelOpenMsKey.starts_with("t_to_"));
  static_assert(kMetadataTimeToClientConnectedMsKey.starts_with("t_to_"));
  static_assert(kMetadataTimeToFirstResponseMsKey.starts_with("t_to_"));
  static_assert(kMetadataTimeToTerminalMsKey.starts_with("t_to_"));
  return key == kMetadataChromeErrorCodeKey ||
         key == kMetadataChromeInvokeDiagnosticsKey ||
         key == kMetadataPanelOpenedKey || key == kMetadataClientConnectedKey ||
         key.starts_with("t_to_");
}

bool CanActOnWeb(GlicKeyedService& glic_service) {
  return glic_service.HasActorPolicyChecker() &&
         glic_service.actor_policy_checker().CanActOnWeb();
}

std::string_view ChromeErrorCodeForTeardownReason(
    GlicExperimentalTriggeringManager::InstanceTeardownReason reason) {
  switch (reason) {
    case GlicExperimentalTriggeringManager::InstanceTeardownReason::kTabClosed:
      return kErrorCodeGlicTabClosed;
    case GlicExperimentalTriggeringManager::InstanceTeardownReason::
        kInstanceDestroyed:
      return kErrorCodeGlicDestroyedBeforeCompletion;
  }
}

GlicExperimentalTriggeringHandlerDestroyReason GlicInvokeErrorToDestroyReason(
    GlicInvokeError error) {
  switch (error) {
    case GlicInvokeError::kSuperseded:
      return GlicExperimentalTriggeringHandlerDestroyReason::kSuperseded;
    case GlicInvokeError::kTabClosed:
      return GlicExperimentalTriggeringHandlerDestroyReason::kTabClosed;
    case GlicInvokeError::kInstanceDestroyedBlankInstanceClosed:
    case GlicInvokeError::kInstanceDestroyedUnbound:
    case GlicInvokeError::kInstanceDestroyedArchived:
    case GlicInvokeError::kInstanceDestroyedSignedOut:
    case GlicInvokeError::kInstanceDestroyedShutdown:
      return GlicExperimentalTriggeringHandlerDestroyReason::kInstanceDestroyed;
    default:
      return GlicExperimentalTriggeringHandlerDestroyReason::kInvokeError;
  }
}

GlicExperimentalTriggeringHandlerDestroyReason TeardownReasonToDestroyReason(
    GlicExperimentalTriggeringManager::InstanceTeardownReason reason) {
  switch (reason) {
    case GlicExperimentalTriggeringManager::InstanceTeardownReason::kTabClosed:
      return GlicExperimentalTriggeringHandlerDestroyReason::kTabClosed;
    case GlicExperimentalTriggeringManager::InstanceTeardownReason::
        kInstanceDestroyed:
      return GlicExperimentalTriggeringHandlerDestroyReason::kInstanceDestroyed;
  }
}

base::WeakPtr<actor::ActorKeyedService> GetActorServiceWeakPtr(
    Profile* profile) {
  if (!profile) {
    return nullptr;
  }
  if (auto* actor_service = actor::ActorKeyedService::Get(profile)) {
    return actor_service->GetWeakPtr();
  }
  return nullptr;
}
}  // namespace

// Handles every request for one context id, and owns the session that those
// requests drive.
//
// Lifetime: the coordinator keeps one handler per context id, so a handler must
// stay alive for as long as it has live work (see HasLiveWork()). Deleting it
// earlier drops the session's web client updates, and the next request creates
// a new handler whose sequence numbers restart at 0, so the server discards its
// replies as stale (b/574916669).
//
// The handler is deleted only in these places:
//  - GlicExperimentalTriggeringCoordinator::OnRequest(): after the handler
//    returns, if the request returned a terminal TaskUpdate synchronously, or
//    if the handler has no live work. A Process* method that starts async work
//    sets the state that HasLiveWork() reads, so it needs no other code to keep
//    the handler alive.
//  - HandleTerminalUpdate(): the handler sent a terminal task update
//    (COMPLETE, STOPPED or FAILED). The server treats every terminal update as
//    the end of the task and sends nothing more for it, so the handler stops
//    the work it still owns (StopOwnedLiveWork()) and ends the session too.
//  - SendDeviceOptInResponse() and SendExecuteActionsResponse(): the async work
//    that a request started has finished, and the handler has no other live
//    work.
//  - GlicExperimentalTriggeringCoordinator::RejectBeforeHandler(): the
//    coordinator rejected a request before it reached the handler, with a
//    terminal reply, so the handler's session ends too.
class ExperimentalTriggeringUpdatesHandler
    : public mojom::ExperimentalTriggeringUpdatesHandler {
 public:
  ExperimentalTriggeringUpdatesHandler(
      Profile* profile,
      const std::string& context_id,
      InvokeWithAutoSubmitPasskey passkey,
      InvokeErrorDiagnosticsPasskey error_diagnostics_passkey,
      base::WeakPtr<GlicExperimentalTriggeringCoordinator> coordinator)
      : context_id_(context_id),
        passkey_(std::move(passkey)),
        error_diagnostics_passkey_(std::move(error_diagnostics_passkey)),
        coordinator_(std::move(coordinator)),
        actor_service_(coordinator_ ? coordinator_->actor_service_
                                    : GetActorServiceWeakPtr(profile)),
        journal_(actor_service_ ? actor_service_->GetJournal().GetWeakPtr()
                                : nullptr),
        receiver_(this),
        metric_reporter_(profile) {}

  ~ExperimentalTriggeringUpdatesHandler() override {
    const GlicExperimentalTriggeringHandlerDestroyReason destroy_reason =
        ComputeDestroyReason();
    const UpdatesHandlerDestroyedJournalSnapshot snapshot{
        .has_instance = static_cast<bool>(instance_),
        .has_actions_runner = static_cast<bool>(actions_runner_),
        .awaiting_opt_in = awaiting_opt_in_ || IsWaitingForBackgroundOptIn(),
        .pending_invoke_count = pending_invocations_.size(),
        .is_actuation_started = is_actuation_started_,
        .terminal_update_sent = terminal_update_sent_,
    };
    StopWaitingForBackgroundOptIn();
    // Covers destruction without a terminal update.
    RemovePendingTask();
    if (is_actuation_started_) {
      if (!terminal_update_sent_) {
        HandleTerminalUpdate(
            TaskUpdate::State::kFailed, TaskUpdate::DataType::kErrorMessage,
            GlicExperimentalTriggeringExecutionOutcome::
                kDestroyedBeforeCompletion,
            destroy_reason,
            "Experimental triggering handler destroyed before completion.",
            BuildChromeErrorMetadata(kErrorCodeGlicDestroyedBeforeCompletion));
      } else if (!outcome_recorded_) {
        RecordOutcome(GlicExperimentalTriggeringExecutionOutcome::
                          kDestroyedBeforeCompletion);
      }
    }
    CancelPendingInvocations();
    metric_reporter_.RecordEnumeration(
        "ExperimentalTriggering.UpdatesHandlerDestroyed", destroy_reason);
    LogGlicExperimentalTriggeringHandlerDestroyed(journal_.get(), context_id_,
                                                  destroy_reason, snapshot);
  }

  enum class DeletionPath { kUnapproved, kCleanup, kCoordinatorShutdown };

  void SetDeletionPath(DeletionPath path) { deletion_path_ = path; }

  // Ends the session for a terminal TaskUpdate (`state`, FAILED or STOPPED)
  // that the caller returns as the request's reply. Unlike
  // HandleTerminalUpdate(), it does not send the update or post a cleanup: the
  // caller does both.
  void EndSessionForSyncReply(TaskUpdate::State state) {
    DCHECK(state == TaskUpdate::State::kFailed ||
           state == TaskUpdate::State::kStopped);
    // A refused first request or a direct action execution started no
    // actuation, so it records no outcome, like the destructor.
    std::optional<GlicExperimentalTriggeringExecutionOutcome> outcome;
    if (is_actuation_started_) {
      outcome =
          state == TaskUpdate::State::kStopped
              ? GlicExperimentalTriggeringExecutionOutcome::kTerminalStopped
              : GlicExperimentalTriggeringExecutionOutcome::kTerminalFailed;
    }
    const GlicExperimentalTriggeringHandlerDestroyReason destroy_reason =
        state == TaskUpdate::State::kStopped
            ? GlicExperimentalTriggeringHandlerDestroyReason::kSessionStopped
            : GlicExperimentalTriggeringHandlerDestroyReason::
                  kRejectedSynchronously;
    // If the session already ended with an earlier terminal update, and its
    // cleanup is still pending, this does nothing. In particular, it doesn't
    // cancel the actor task after COMPLETE.
    EndSession(state, outcome, destroy_reason);
  }

  // Sets `result` and builds a FAILED reply with `error` and this handler's
  // next sender sequence number.
  ExperimentalTriggeringResponse Reject(
      ScopedIncomingMessageResultLogger& result_logger,
      GlicExperimentalTriggeringIncomingMessageResult result,
      const std::string& error,
      const TaskMetadata* request_metadata,
      std::map<std::string, std::string> task_update_metadata = {}) {
    result_logger.set_result(result);
    return CreateResponseMessage(
        context_id_, TaskUpdate::State::kFailed,
        TaskUpdate::DataType::kErrorMessage, error, request_metadata,
        sequence_generator_.GetNext(), std::move(task_update_metadata));
  }

  // Like Reject(), and also ends the session, for a request that the
  // coordinator rejects before it reaches OnRequest(). The reply takes its
  // sequence number before the session ends.
  ExperimentalTriggeringResponse RejectAndEndSession(
      ScopedIncomingMessageResultLogger& result_logger,
      GlicExperimentalTriggeringIncomingMessageResult result,
      const std::string& error,
      const TaskMetadata* request_metadata,
      std::map<std::string, std::string> task_update_metadata) {
    ExperimentalTriggeringResponse response =
        Reject(result_logger, result, error, request_metadata,
               std::move(task_update_metadata));
    EndSessionForSyncReply(TaskUpdate::State::kFailed);
    return response;
  }

  void RemovePendingTask() {
    if (actor_service_) {
      actor_service_->RemovePendingTask(context_id_);
    }
  }

  void ObserveActorTaskCreation() {
    if (!instance_ || actuating_subscription_) {
      return;
    }
    if (auto* task_manager = instance_->GetActorTaskManager()) {
      actuating_subscription_ =
          task_manager->AddActuatingChangedCallback(base::BindRepeating(
              &ExperimentalTriggeringUpdatesHandler::OnActuatingChanged,
              weak_ptr_factory_.GetWeakPtr()));
    }
  }

  void OnActuatingChanged(bool is_actuating) {
    if (!is_actuating) {
      return;
    }
    actuating_subscription_ = {};
    task_created_ = true;
    RemovePendingTask();
  }

  // Whether this handler has work that still reports back through it: a Glic
  // instance driving an actuation, an in-flight direct action execution, an
  // open device opt-in dialog, a deferred background device opt-in wait, or a
  // Glic invocation that has not finished. A request deletes a handler that
  // has live work only if it returns a terminal TaskUpdate: then OnRequest()
  // stops the work and ends the session.
  //
  // A yielded turn still counts: `instance_` stays set while the task waits
  // for a continuation, so that the continuation keeps its sequence numbers.
  // So this means "a session is still open", not "something is running right
  // now". A terminal update ends the session (see HandleTerminalUpdate()).
  bool HasLiveWork() const {
    return instance_ || actions_runner_ || awaiting_opt_in_ ||
           IsWaitingForBackgroundOptIn() || !pending_invocations_.empty();
  }

  base::WeakPtr<ExperimentalTriggeringUpdatesHandler> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

  // Cancels any live work owned by this handler when the browser enters
  // ChromeOS locked fullscreen mode.
  void CancelForLockedFullscreen() {
    auto weak_this = weak_ptr_factory_.GetWeakPtr();
    if (actions_runner_) {
      FailInFlightActions(actor::mojom::ActionResultCode::kTaskWentAway);
      if (!weak_this) {
        return;
      }
    }
    if (awaiting_opt_in_) {
      awaiting_opt_in_ = false;
      SendDeviceOptInResponse(DeviceOptInResult::kFailed);
      if (!weak_this) {
        return;
      }
    }
    if (is_actuation_started_ && !terminal_update_sent_) {
      // `HandleTerminalUpdate()` calls `EndSession()`, which also cancels any
      // active reconnect grace timer (`CanEnterReconnectGrace()` requires
      // `is_actuation_started_ && !terminal_update_sent_`).
      HandleTerminalUpdate(
          TaskUpdate::State::kFailed, TaskUpdate::DataType::kErrorMessage,
          GlicExperimentalTriggeringExecutionOutcome::kInvokeErrorOther,
          GlicExperimentalTriggeringHandlerDestroyReason::kInvokeError,
          "Browser entered locked fullscreen mode.");
    }
  }

  std::optional<ExperimentalTriggeringResponse> OnRequest(
      const ExperimentalTriggeringRequest& request,
      ScopedIncomingMessageResultLogger result_logger,
      GlicExperimentalTriggeringUpdateCallback update_callback,
      tabs::TabInterface* prepared_tab) {
    if (!request.task_metadata.has_value()) {
      return EndSessionIfTerminal(Reject(
          result_logger,
          GlicExperimentalTriggeringIncomingMessageResult::kMissingTaskMetadata,
          "Received GlicExperimentalTriggering message with missing "
          "task metadata.",
          /*request_metadata=*/nullptr));
    }

    // Evaluate sequence-number anomalies before IsDuplicateStart() so replayed
    // start requests are counted under kDuplicateOrReplayedRequest while still
    // being dropped without mutating last_seen_sequence_number_.
    CheckAndRecordSequenceAnomalies(request);

    if (IsDuplicateStart(request)) {
      // Drop it before it changes any state, so that the running task keeps
      // its update callback and its last seen sequence number. A terminal
      // reply here would end the running task for the server. The handler has
      // live work, so the coordinator keeps it.
      result_logger.set_result(
          GlicExperimentalTriggeringIncomingMessageResult::kTaskAlreadyRunning);
      return std::nullopt;
    }

    if (update_callback) {
      update_callback_ = std::move(update_callback);
    }
    if (request.task_metadata->sender_sequence_number.has_value() &&
        *request.task_metadata->sender_sequence_number >= 0 &&
        (!last_seen_sequence_number_.has_value() ||
         *request.task_metadata->sender_sequence_number >
             *last_seen_sequence_number_)) {
      last_seen_sequence_number_ =
          *request.task_metadata->sender_sequence_number;
    }
    return EndSessionIfTerminal(
        DispatchRequest(request, prepared_tab, std::move(result_logger)));
  }

  // If `response` is a terminal task update, the task is over for the server
  // too. Stops any work this handler still owns. The coordinator then deletes
  // the handler. Returns `response`.
  std::optional<ExperimentalTriggeringResponse> EndSessionIfTerminal(
      std::optional<ExperimentalTriggeringResponse> response) {
    if (response.has_value() && response->task_update.has_value() &&
        response->task_update->IsTerminal()) {
      EndSessionForSyncReply(response->task_update->state);
    }
    return response;
  }

  struct LockedFullscreenRejection {
    std::optional<ExperimentalTriggeringResponse> response;
  };

  // Rejects requests that must not run while ChromeOS locked fullscreen is
  // active, returning a rejection wrapper with the payload-appropriate reply.
  // Returns `std::nullopt` for payloads that should fall through to normal
  // dispatch (stop requests and invalid/empty payloads).
  std::optional<LockedFullscreenRejection> MaybeRejectForLockedFullscreen(
      const ExperimentalTriggeringRequest& request,
      ScopedIncomingMessageResultLogger& result_logger) {
    using Rejection = std::optional<LockedFullscreenRejection>;
    constexpr char kError[] = "Browser is in locked fullscreen mode.";
    constexpr auto kResult =
        GlicExperimentalTriggeringIncomingMessageResult::kLockedFullscreen;
    const TaskMetadata* task_metadata = &*request.task_metadata;
    auto reject_task = [&]() -> Rejection {
      return LockedFullscreenRejection{
          Reject(result_logger, kResult, kError, task_metadata)};
    };
    return std::visit(
        absl::Overload{
            [&](const TriggerActuationRequest&) { return reject_task(); },
            [&](const ContinueActuationRequest&) { return reject_task(); },
            [&](const ExecuteActionsRequest&) { return reject_task(); },
            [&](const DeviceOptInRequest&) -> Rejection {
              StopWaitingForBackgroundOptIn();
              result_logger.set_result(kResult);
              return LockedFullscreenRejection{CreateDeviceOptInResponse(
                  context_id_, DeviceOptInResult::kFailed, task_metadata,
                  sequence_generator_.GetNext())};
            },
            [&](const GetScreenshotRequest& payload) -> Rejection {
              result_logger.set_result(kResult);
              DLOG(WARNING) << kError;
              return LockedFullscreenRejection{CreateScreenshotResultResponse(
                  context_id_,
                  CreateScreenshotResult(
                      ScreenshotResult::Status::kErrorDisabled,
                      /*file_token=*/std::string_view(), payload.request_token),
                  task_metadata, sequence_generator_.GetNext())};
            },
            [&](const SubmitConfirmation&) -> Rejection {
              result_logger.set_result(kResult);
              DLOG(WARNING) << kError;
              return LockedFullscreenRejection{CreateConfirmationResultResponse(
                  context_id_,
                  CreateConfirmationResult(
                      ConfirmationResult::Status::kErrorUnavailable, kError),
                  task_metadata, sequence_generator_.GetNext())};
            },
            [&](const TaskMetadataUpdated&) -> Rejection {
              result_logger.set_result(kResult);
              return LockedFullscreenRejection{std::nullopt};
            },
            [](const StopActuationRequest&) -> Rejection {
              return std::nullopt;
            },
            [](const RequestPayloadNotSet&) -> Rejection {
              return std::nullopt;
            },
            [](const std::monostate&) -> Rejection { return std::nullopt; },
        },
        request.payload);
  }

  // Passes `request` to the Process* method for its payload.
  std::optional<ExperimentalTriggeringResponse> DispatchRequest(
      const ExperimentalTriggeringRequest& request,
      tabs::TabInterface* prepared_tab,
      ScopedIncomingMessageResultLogger result_logger) {
    if (coordinator_ && coordinator_->IsAnyBrowserLockedFullscreen()) {
      if (std::optional<LockedFullscreenRejection> rejection =
              MaybeRejectForLockedFullscreen(request, result_logger)) {
        return std::move(rejection->response);
      }
    }
    return std::visit(
        absl::Overload{
            [&](const TaskMetadataUpdated&)
                -> std::optional<ExperimentalTriggeringResponse> {
              return ProcessTaskMetadataUpdated(request,
                                                std::move(result_logger));
            },
            [&](const TriggerActuationRequest&)
                -> std::optional<ExperimentalTriggeringResponse> {
              return ProcessTriggerOrContinueActuationRequest(
                  request, prepared_tab, std::move(result_logger));
            },
            [&](const ContinueActuationRequest&)
                -> std::optional<ExperimentalTriggeringResponse> {
              return ProcessTriggerOrContinueActuationRequest(
                  request, prepared_tab, std::move(result_logger));
            },
            [&](const StopActuationRequest&)
                -> std::optional<ExperimentalTriggeringResponse> {
              return ProcessStopActuationRequest(&*request.task_metadata,
                                                 std::move(result_logger));
            },
            [&](const DeviceOptInRequest&)
                -> std::optional<ExperimentalTriggeringResponse> {
              return ProcessDeviceOptInRequest(&*request.task_metadata,
                                               std::move(result_logger));
            },
            [&](const GetScreenshotRequest& payload)
                -> std::optional<ExperimentalTriggeringResponse> {
              return ProcessGetScreenshotRequest(
                  payload, &*request.task_metadata, std::move(result_logger));
            },
            [&](const ExecuteActionsRequest& payload)
                -> std::optional<ExperimentalTriggeringResponse> {
              return ProcessExecuteActionsRequest(
                  payload, &*request.task_metadata, std::move(result_logger));
            },
            [&](const SubmitConfirmation& payload)
                -> std::optional<ExperimentalTriggeringResponse> {
              return ProcessSubmitConfirmation(payload, &*request.task_metadata,
                                               std::move(result_logger));
            },
            [&](const RequestPayloadNotSet&)
                -> std::optional<ExperimentalTriggeringResponse> {
              return Reject(result_logger,
                            GlicExperimentalTriggeringIncomingMessageResult::
                                kNoActionableRequest,
                            "Received GlicExperimentalTriggering message "
                            "with no actionable request.",
                            &*request.task_metadata);
            },
            [&](const std::monostate&)
                -> std::optional<ExperimentalTriggeringResponse> {
              return Reject(result_logger,
                            GlicExperimentalTriggeringIncomingMessageResult::
                                kUnexpectedRequestPayload,
                            "Received GlicExperimentalTriggering message "
                            "with no actionable request.",
                            &*request.task_metadata);
            },
        },
        request.payload);
  }

  void OnUpdate(mojom::ExperimentalTriggeringUpdatePtr update,
                mojom::SubscriberObservationType observation) override {
    if (terminal_update_sent_) {
      return;
    }
    LogApiRequestCount(GlicHostApiRequestId::kOnExperimentalTriggeringUpdate);
    switch (observation) {
      case mojom::SubscriberObservationType::kComplete:
        HandleTerminalUpdate(
            TaskUpdate::State::kComplete, TaskUpdate::DataType::kFinalResponse,
            GlicExperimentalTriggeringExecutionOutcome::kSuccess,
            GlicExperimentalTriggeringHandlerDestroyReason::kSessionComplete);
        break;
      case mojom::SubscriberObservationType::kError:
        HandleTerminalUpdate(
            TaskUpdate::State::kFailed, TaskUpdate::DataType::kErrorMessage,
            GlicExperimentalTriggeringExecutionOutcome::kTerminalFailed,
            GlicExperimentalTriggeringHandlerDestroyReason::kSessionFailed);
        break;
      case mojom::SubscriberObservationType::kUpdate: {
        if (!update) {
          DLOG(ERROR) << "Received kUpdate observation with null update";
          return;
        }
        std::map<std::string, std::string> metadata;
        if (base::FeatureList::IsEnabled(
                features::kGlicStructuredYieldMetadata) &&
            update->metadata.has_value()) {
          for (auto& [key, val] : *update->metadata) {
            if (!IsChromeDiagnosticMetadataKey(key)) {
              metadata[key] = std::move(val);
            }
          }
        }
        if (!first_response_received_ && is_actuation_started_) {
          first_response_received_ = true;
          CancelReconnectGrace();
          const base::TimeTicks now = base::TimeTicks::Now();
          if (!time_to_first_response_.has_value()) {
            time_to_first_response_ = now - task_start_time_;
          }
          metric_reporter_.RecordMediumTimes(
              "ExperimentalTriggering.Latency.ToFirstResponse",
              now - turn_start_time_);
        }
        switch (update->type) {
          case mojom::ExperimentalTriggeringUpdateType::kWorklog:
            SendTaskUpdateMessage(TaskUpdate::State::kRunning,
                                  TaskUpdate::DataType::kWorklog,
                                  std::move(update->data), std::move(metadata));
            break;
          case mojom::ExperimentalTriggeringUpdateType::kPaused:
            // The turn handed control back without a pending setup to wait
            // for. A live actor task keeps the foreground service on its own.
            RemovePendingTask();
            SendTaskUpdateMessage(TaskUpdate::State::kPaused, std::nullopt,
                                  std::move(update->data), std::move(metadata));
            break;
          case mojom::ExperimentalTriggeringUpdateType::kTerminalCompletion:
            HandleTerminalUpdate(
                TaskUpdate::State::kComplete,
                TaskUpdate::DataType::kFinalResponse,
                GlicExperimentalTriggeringExecutionOutcome::kSuccess,
                GlicExperimentalTriggeringHandlerDestroyReason::
                    kSessionComplete,
                std::move(update->data), std::move(metadata));
            break;
          case mojom::ExperimentalTriggeringUpdateType::kTerminalStopped:
            HandleTerminalUpdate(
                TaskUpdate::State::kStopped, std::nullopt,
                GlicExperimentalTriggeringExecutionOutcome::kTerminalStopped,
                GlicExperimentalTriggeringHandlerDestroyReason::kSessionStopped,
                std::move(update->data), std::move(metadata));
            break;
          case mojom::ExperimentalTriggeringUpdateType::kTerminalFailed:
            HandleTerminalUpdate(
                TaskUpdate::State::kFailed, TaskUpdate::DataType::kErrorMessage,
                GlicExperimentalTriggeringExecutionOutcome::kTerminalFailed,
                GlicExperimentalTriggeringHandlerDestroyReason::kSessionFailed,
                std::move(update->data), std::move(metadata));
            break;
          case mojom::ExperimentalTriggeringUpdateType::kYieldToUser:
            // Same as kPaused: the turn may yield (e.g. a clarifying question)
            // before any actor task starts, and pending entries never expire.
            RemovePendingTask();
            SendTaskUpdateMessage(TaskUpdate::State::kYield, std::nullopt,
                                  std::move(update->data), std::move(metadata));
            break;
          case mojom::ExperimentalTriggeringUpdateType::kResumed:
            SendTaskUpdateMessage(TaskUpdate::State::kResumed, std::nullopt,
                                  std::move(update->data));
            break;
          case mojom::ExperimentalTriggeringUpdateType::kUnknown:
            SendTaskUpdateMessage(TaskUpdate::State::kUnknown, std::nullopt,
                                  std::move(update->data), std::move(metadata));
            break;
        }
        break;
      }
    }
  }

 private:
  // Issues this handler's reply sequence numbers
  // (`TaskMetadata.sender_sequence_number`), starting at 0. Used instead of
  // `base::AtomicSequenceNumber` because the handler lives on a single
  // sequence, the proto field is `int64`, and sequence-anomaly detection needs
  // to read `issued_count()` without consuming a number.
  class SequenceGenerator {
   public:
    int64_t GetNext() { return next_++; }
    // Number of reply sequence numbers issued so far.
    int64_t issued_count() const { return next_; }

   private:
    int64_t next_ = 0;
  };

  GlicExperimentalTriggeringHandlerDestroyReason ComputeDestroyReason() const {
    using Reason = GlicExperimentalTriggeringHandlerDestroyReason;
    if (deletion_path_ == DeletionPath::kUnapproved) {
      return Reason::kUnexpectedLiveDestruction;
    }
    if (end_session_reason_) {
      return *end_session_reason_;
    }
    if (deletion_path_ == DeletionPath::kCoordinatorShutdown) {
      return Reason::kCoordinatorShutdown;
    }
    // `terminal_update_sent_` covers late non-actuation work (e.g. DeviceOptIn
    // or ExecuteActions) that cleared `end_session_reason_` after an actuation
    // ended and then finished cleanly (`!HasLiveWork()`).
    return !HasLiveWork() && (!is_actuation_started_ || terminal_update_sent_)
               ? Reason::kIdle
               : Reason::kUnexpectedLiveDestruction;
  }

  void RecordSequenceAnomaly(
      const ExperimentalTriggeringRequest& request,
      std::optional<int64_t> prev_max_seen_seq,
      GlicExperimentalTriggeringSequenceAnomaly anomaly) {
    metric_reporter_.RecordEnumeration("ExperimentalTriggering.SequenceAnomaly",
                                       anomaly);
    LogGlicExperimentalTriggeringSequenceAnomaly(
        journal_.get(), context_id_, anomaly, request, prev_max_seen_seq,
        sequence_generator_.issued_count());
  }

  // Evaluates incoming `TaskMetadata` sequence numbers against this handler's
  // issued reply count and monotonic incoming sequence high-water mark,
  // recording at most the single most specific anomaly per request:
  // StreamRestarted > MissingHistory > LastSeenAheadOfSent >
  // DuplicateOrReplayedRequest > RequestGap.
  void CheckAndRecordSequenceAnomalies(
      const ExperimentalTriggeringRequest& request) {
    CHECK(request.task_metadata.has_value());
    const TaskMetadata& metadata = *request.task_metadata;
    const int64_t sent_reply_count = sequence_generator_.issued_count();
    const std::optional<int64_t> prev_max_seen =
        max_seen_request_sequence_number_;
    const bool is_exempt_on_fresh_handler =
        std::holds_alternative<StopActuationRequest>(request.payload) ||
        std::holds_alternative<TaskMetadataUpdated>(request.payload);
    const bool has_non_negative_last_seen =
        metadata.last_seen_sequence_number.has_value() &&
        *metadata.last_seen_sequence_number >= 0;
    const bool has_non_negative_sender_seq =
        metadata.sender_sequence_number.has_value() &&
        *metadata.sender_sequence_number >= 0;

    if (has_non_negative_sender_seq &&
        (!max_seen_request_sequence_number_.has_value() ||
         *metadata.sender_sequence_number >
             *max_seen_request_sequence_number_)) {
      max_seen_request_sequence_number_ = *metadata.sender_sequence_number;
    }

    using Anomaly = GlicExperimentalTriggeringSequenceAnomaly;
    std::optional<Anomaly> anomaly;
    if (has_non_negative_last_seen && sent_reply_count == 0 &&
        (!is_exempt_on_fresh_handler || prev_max_seen.has_value())) {
      anomaly = Anomaly::kStreamRestarted;
    } else if (has_non_negative_sender_seq && !prev_max_seen.has_value() &&
               *metadata.sender_sequence_number > 0 &&
               !is_exempt_on_fresh_handler) {
      anomaly = Anomaly::kMissingHistory;
    } else if (has_non_negative_last_seen && sent_reply_count > 0 &&
               *metadata.last_seen_sequence_number >= sent_reply_count) {
      anomaly = Anomaly::kLastSeenAheadOfSent;
    } else if (has_non_negative_sender_seq && prev_max_seen.has_value()) {
      if (*metadata.sender_sequence_number <= *prev_max_seen) {
        // TODO(b/580926994): Remove this exemption once Chrome Sync opt-in
        // requests are numbered from the task counter rather than stamping 0.
        if (!std::holds_alternative<DeviceOptInRequest>(request.payload)) {
          anomaly = Anomaly::kDuplicateOrReplayedRequest;
        }
      } else if (*metadata.sender_sequence_number - 1 > *prev_max_seen) {
        anomaly = Anomaly::kRequestGap;
      }
    }

    if (anomaly.has_value()) {
      RecordSequenceAnomaly(request, prev_max_seen, *anomaly);
    }
  }
  bool IsWaitingForBackgroundOptIn() const {
#if BUILDFLAG(IS_ANDROID)
    return static_cast<bool>(opt_in_subscription_);
#else
    return false;
#endif
  }

  // Returns true if `request` would start work while this handler already has
  // some. The server sends one start request per task, and each task has its
  // own context id, so such a request is a duplicate. A Continue is valid while
  // a Glic instance exists (after a YIELD), so only a running action execution
  // makes it a duplicate. An invocation that has not produced an instance yet
  // is in `pending_invocations_`.
  bool IsDuplicateStart(const ExperimentalTriggeringRequest& request) const {
    if (std::holds_alternative<ContinueActuationRequest>(request.payload)) {
      return !!actions_runner_;
    }
    if (std::holds_alternative<TriggerActuationRequest>(request.payload) ||
        std::holds_alternative<ExecuteActionsRequest>(request.payload)) {
      return actions_runner_ || instance_ || !pending_invocations_.empty();
    }
    return false;
  }

  bool HandleUnavailableExperimentalTriggering(GlicKeyedService* glic_service) {
    auto state = glic_service->enabling().GetExperimentalTriggeringState();
    metric_reporter_.RecordEnumeration(
        "ExperimentalTriggering.StateOnActuationRequest", state);

    if (state == syncer::DeviceInfo::GlicExperimentalTriggeringState::kReady) {
      return false;
    }

    DLOG(WARNING) << "Rejecting remote request: Glic not opted-in for "
                     "experimental triggering.";
    return true;
  }

  // On Android, a continuation can run without a browser window when its
  // conversation still has a live surface (e.g. the offscreen tab of a
  // background task): LastActiveOrNew resolves to that surface. Without one,
  // LastActiveOrNew falls back to NewTab{nullptr}, which fails asynchronously
  // with kTabClosed on Android, so the request is rejected up front instead.
  bool CanContinueWithoutBrowserWindow(
      const ExperimentalTriggeringRequest& request,
      const GlicKeyedService& glic_service) const {
#if BUILDFLAG(IS_ANDROID)
    if (!std::holds_alternative<ContinueActuationRequest>(request.payload) ||
        !request.task_metadata.has_value() ||
        request.task_metadata->conversation_id.empty()) {
      return false;
    }
    const GlicInstance* instance =
        glic_service.instance_coordinator().GetInstanceForConversationId(
            request.task_metadata->conversation_id);
    return instance && instance->HasLiveSurface();
#else
    return false;
#endif
  }
  void SubscribeForTriggeringUpdates(base::WeakPtr<GlicInstance> instance) {
    instance_ = std::move(instance);
    BindInstanceSessionState();
    if (!instance_ || receiver_.is_bound()) {
      return;
    }
    auto* manager = instance_->GetExperimentalTriggeringManager();
    if (!manager) {
      DLOG(WARNING) << "GlicExperimentalTriggeringManager is not available.";
      HandleTerminalUpdate(
          TaskUpdate::State::kFailed, TaskUpdate::DataType::kErrorMessage,
          GlicExperimentalTriggeringExecutionOutcome::
              kUpdatesRegistrationFailed,
          GlicExperimentalTriggeringHandlerDestroyReason::kRegistrationFailed,
          "GlicExperimentalTriggeringManager is not available.");
      return;
    }
    mojo::PendingRemote<mojom::ExperimentalTriggeringUpdatesHandler> remote;
    receiver_.Bind(remote.InitWithNewPipeAndPassReceiver());
    receiver_.set_disconnect_handler(
        base::BindOnce(&ExperimentalTriggeringUpdatesHandler::OnDisconnect,
                       weak_ptr_factory_.GetWeakPtr()));
    manager->GetExperimentalTriggeringUpdates(
        std::move(remote),
        base::BindOnce(&ExperimentalTriggeringUpdatesHandler::
                           OnUpdatesRegistrationComplete,
                       weak_ptr_factory_.GetWeakPtr()));
  }

  void OnUpdatesRegistrationComplete(bool success) {
    if (success || terminal_update_sent_ || is_cleaning_up_) {
      return;
    }
    auto* manager =
        instance_ ? instance_->GetExperimentalTriggeringManager() : nullptr;
    if ((!manager || !manager->IsClientBound()) && MaybeEnterReconnectGrace()) {
      return;
    }
    DLOG(WARNING) << "Failed to register experimental triggering updates "
                     "handler.";
    HandleTerminalUpdate(
        TaskUpdate::State::kFailed, TaskUpdate::DataType::kErrorMessage,
        GlicExperimentalTriggeringExecutionOutcome::kUpdatesRegistrationFailed,
        GlicExperimentalTriggeringHandlerDestroyReason::kRegistrationFailed,
        "Failed to register experimental triggering updates handler.");
  }

  std::map<std::string, std::string> WithActuationDiagnosticMetadata(
      std::map<std::string, std::string> metadata) const {
    if (!is_actuation_started_) {
      return metadata;
    }
    metadata.insert_or_assign(std::string(kMetadataPanelOpenedKey),
                              panel_opened_ ? "1" : "0");
    metadata.insert_or_assign(std::string(kMetadataClientConnectedKey),
                              client_connected_ ? "1" : "0");
    if (time_to_panel_open_.has_value()) {
      metadata.insert_or_assign(std::string(kMetadataTimeToPanelOpenMsKey),
                                FormatMetadataDurationMs(*time_to_panel_open_));
    }
    if (time_to_client_connected_.has_value()) {
      metadata.insert_or_assign(
          std::string(kMetadataTimeToClientConnectedMsKey),
          FormatMetadataDurationMs(*time_to_client_connected_));
    }
    if (time_to_first_response_.has_value()) {
      metadata.insert_or_assign(
          std::string(kMetadataTimeToFirstResponseMsKey),
          FormatMetadataDurationMs(*time_to_first_response_));
    }
    if (!task_start_time_.is_null()) {
      metadata.insert_or_assign(
          std::string(kMetadataTimeToTerminalMsKey),
          FormatMetadataDurationMs(base::TimeTicks::Now() - task_start_time_));
    }
    return metadata;
  }

  // Ends the session once, for a terminal update in `state`: marks the
  // terminal update as sent, so that no other one is sent, records `outcome`
  // if set, and stops the work that this handler owns. Returns false if the
  // session already ended.
  bool EndSession(
      TaskUpdate::State state,
      std::optional<GlicExperimentalTriggeringExecutionOutcome> outcome,
      GlicExperimentalTriggeringHandlerDestroyReason destroy_reason) {
    if (terminal_update_sent_) {
      return false;
    }
    terminal_update_sent_ = true;
    end_session_reason_ = destroy_reason;
    CancelReconnectGrace();
    ReleaseActiveSession();
    if (outcome.has_value()) {
      RecordOutcome(*outcome);
    }
    // After COMPLETE the web client stops its actor task itself, with the
    // completion reason. Cancelling it here could record a successful task as
    // stopped by the user.
    StopOwnedLiveWork(/*cancel_actor_task=*/state !=
                      TaskUpdate::State::kComplete);
    return true;
  }

  // Sends the terminal update for the current turn, then ends the session.
  // COMPLETE, STOPPED and FAILED are terminal: after one, the task is over for
  // the server too, and nothing more arrives for it. So Chrome must not keep
  // any work running, or keep the handler, once it has sent one.
  void HandleTerminalUpdate(
      TaskUpdate::State state,
      std::optional<TaskUpdate::DataType> data_type,
      GlicExperimentalTriggeringExecutionOutcome outcome,
      GlicExperimentalTriggeringHandlerDestroyReason destroy_reason,
      std::optional<std::string> data = std::nullopt,
      std::map<std::string, std::string> metadata = {}) {
    DCHECK(TaskUpdate::IsTerminalState(state));
    const base::TimeTicks end_time = base::TimeTicks::Now();
    if (!EndSession(state, outcome, destroy_reason)) {
      return;
    }
    if (outcome == GlicExperimentalTriggeringExecutionOutcome::kSuccess &&
        is_actuation_started_) {
      metric_reporter_.RecordLongTimes(
          "ExperimentalTriggering.Latency.ToTerminalCompletion",
          end_time - task_start_time_);
    }
    CleanupAsync();
    // Send last: the update callback may end this session synchronously.
    SendTaskUpdateMessage(state, data_type, std::move(data),
                          WithActuationDiagnosticMetadata(std::move(metadata)));
  }

  // After COMPLETE when an actor task was created, `WaitForActuationTask` stays
  // running until the web client stops that actor task
  // (`OnActuatingChanged(false)`), so pending handles must be dropped without
  // cancelling to let the invocation finish as `kSuccess` rather than
  // `GlicInvokeError::kCancelled`.
  bool ShouldLetInvocationsFinish() const {
    return end_session_reason_ ==
               GlicExperimentalTriggeringHandlerDestroyReason::
                   kSessionComplete &&
           task_created_;
  }

  void CancelPendingInvocations() {
    for (auto& [invoke_id, handle] : std::exchange(pending_invocations_, {})) {
      handle.Cancel();
    }
  }

  // Stops the work that this handler started and that may still be running:
  // its direct action execution, any in-flight Glic invocations, and, if
  // `cancel_actor_task`, the actor task that was created after its trigger.
  // Must only be called once the task is over.
  void StopOwnedLiveWork(bool cancel_actor_task) {
    StopWaitingForBackgroundOptIn();
    // The task is over, so it is no longer pending. Don't wait for the posted
    // cleanup, which is skipped if the coordinator goes away first.
    actuating_subscription_ = {};
    RemovePendingTask();
    actions_timeout_timer_.Stop();
    actions_runner_.reset();
    actions_conversation_id_.clear();
    actions_task_id_.clear();
    if (ShouldLetInvocationsFinish()) {
      pending_invocations_.clear();
    } else {
      CancelPendingInvocations();
    }
    if (!instance_) {
      return;
    }
    if (cancel_actor_task && task_created_) {
      instance_->CancelTask();
    }
  }

  void OnPanelOpened() {
    if (panel_opened_) {
      return;
    }
    panel_opened_ = true;
    if (is_actuation_started_) {
      const base::TimeDelta elapsed = base::TimeTicks::Now() - task_start_time_;
      time_to_panel_open_ = elapsed;
      metric_reporter_.RecordMediumTimes(
          "ExperimentalTriggering.Latency.ToSidePanelOpened", elapsed);
    }
  }

  void OnClientConnected(base::WeakPtr<GlicInstance> instance) {
    if (!client_connected_) {
      client_connected_ = true;
      if (is_actuation_started_) {
        const base::TimeDelta elapsed =
            base::TimeTicks::Now() - task_start_time_;
        time_to_client_connected_ = elapsed;
        metric_reporter_.RecordMediumTimes(
            "ExperimentalTriggering.Latency.ToClientConnected", elapsed);
      }
    }
    SubscribeForTriggeringUpdates(std::move(instance));
  }

  void OnInvokeSuccess(int invoke_id) { pending_invocations_.erase(invoke_id); }

  void OnInvokeError(int invoke_id,
                     GlicInvokeError error,
                     std::string diagnostic_info) {
    pending_invocations_.erase(invoke_id);
    if (error == GlicInvokeError::kSuperseded) {
      // Handlers are shared per context id, so a continuation or reconnect
      // request invokes on the same handler that owns the in-flight invocation
      // it supersedes. If this handler has already started a newer invocation
      // (whether still pending or already succeeded), that newer invocation is
      // responsible for this handler, so it must not be torn down.
      if (!pending_invocations_.empty() || invoke_id + 1 < next_invoke_id_) {
        return;
      }
      // Superseded by some other (non experimental triggering) invocation.
      // Preserve existing ExecutionOutcome semantics while still notifying the
      // remote caller so it does not stall waiting for a terminal update.
      outcome_recorded_ = true;
      HandleTerminalUpdate(TaskUpdate::State::kFailed,
                           TaskUpdate::DataType::kErrorMessage,
                           GlicInvokeErrorToOutcome(error, client_connected_),
                           GlicInvokeErrorToDestroyReason(error),
                           base::StrCat({"Glic invocation failed: ",
                                         GlicInvokeErrorToString(error)}),
                           BuildInvokeErrorMetadata(error, diagnostic_info));
      return;
    }
    DLOG(WARNING) << "Glic invocation failed with error: "
                  << GlicInvokeErrorToString(error);
    HandleTerminalUpdate(TaskUpdate::State::kFailed,
                         TaskUpdate::DataType::kErrorMessage,
                         GlicInvokeErrorToOutcome(error, client_connected_),
                         GlicInvokeErrorToDestroyReason(error),
                         base::StrCat({"Glic invocation failed: ",
                                       GlicInvokeErrorToString(error)}),
                         BuildInvokeErrorMetadata(error, diagnostic_info));
  }

  void OnDisconnect() {
    if (MaybeEnterReconnectGrace()) {
      return;
    }
    FailClientDisconnected();
  }

  void CancelReconnectGrace() {
    reconnect_grace_timer_.Stop();
    client_bound_subscription_ = {};
  }

  bool CanEnterReconnectGrace() const {
    return coordinator_ && !coordinator_->IsAnyBrowserLockedFullscreen() &&
           base::FeatureList::IsEnabled(
               features::kGlicExperimentalTriggeringNavigationReconnectGrace) &&
           is_actuation_started_ && !first_response_received_ &&
           !terminal_update_sent_ && !is_cleaning_up_ &&
           !reconnect_attempted_ && last_actuation_request_.has_value() &&
           instance_ && instance_->GetExperimentalTriggeringManager();
  }

  bool MaybeEnterReconnectGrace() {
    if (reconnect_grace_timer_.IsRunning()) {
      return true;
    }
    if (!CanEnterReconnectGrace()) {
      return false;
    }
    reconnect_attempted_ = true;
    receiver_.reset();
    auto* manager = instance_->GetExperimentalTriggeringManager();
    client_bound_subscription_ =
        manager->AddClientBoundCallback(base::BindRepeating(
            &ExperimentalTriggeringUpdatesHandler::OnClientRebound,
            weak_ptr_factory_.GetWeakPtr()));
    reconnect_grace_timer_.Start(
        FROM_HERE,
        features::kGlicExperimentalTriggeringNavigationReconnectGracePeriod
            .Get(),
        base::BindOnce(
            &ExperimentalTriggeringUpdatesHandler::OnReconnectGraceTimeout,
            weak_ptr_factory_.GetWeakPtr()));
    return true;
  }

  // `is_reconnect` is set when re-delivering the current turn to a reloaded
  // guest (OnClientRebound()); such an invocation never starts a new actor
  // task.
  void StartInvocation(GlicKeyedService* glic_service,
                       GlicInvokeOptions options,
                       tabs::TabInterface* prepared_tab,
                       bool is_continuation,
                       bool is_reconnect) {
    options.on_panel_opened =
        base::BindOnce(&ExperimentalTriggeringUpdatesHandler::OnPanelOpened,
                       weak_ptr_factory_.GetWeakPtr());
    options.on_client_connected =
        base::BindOnce(&ExperimentalTriggeringUpdatesHandler::OnClientConnected,
                       weak_ptr_factory_.GetWeakPtr());
    const int invoke_id = next_invoke_id_++;
    pending_invocations_.emplace(invoke_id, GlicInvocationHandle());
    options.on_success =
        base::BindOnce(&ExperimentalTriggeringUpdatesHandler::OnInvokeSuccess,
                       weak_ptr_factory_.GetWeakPtr(), invoke_id);
    options.SetOnErrorWithDiagnostics(
        error_diagnostics_passkey_,
        base::BindOnce(&ExperimentalTriggeringUpdatesHandler::OnInvokeError,
                       weak_ptr_factory_.GetWeakPtr(), invoke_id));

    GlicInvokeWithAutoSubmitOptions auto_submit_options;
    // Only the initial trigger opens the panel. If the user closed it since
    // (the active session keeps the instance alive, see
    // GlicInstanceImpl::MaybeRemoveBlankInstanceOnClose()), a continuation or
    // a re-delivery to a reloaded guest keeps running in the background rather
    // than reopening it; the invocation then binds the target tab silently via
    // SetupHiddenPanelTask instead of ShowInstanceTask.
    if ((is_continuation || is_reconnect) && instance_ &&
        !instance_->IsShowing()) {
      auto_submit_options.show_panel = false;
    }
#if BUILDFLAG(IS_ANDROID)
    // TODO(b/568925496): Follow up to remove platform ifdefs across
    // experimental triggering.
    // The background check runs only once when Glic is invoked. Handling Chrome
    // moving from foreground to background mid-task would require observing
    // ApplicationStatusListener and dynamically updating offscreen rendering.
    const bool is_chrome_in_background = coordinator_->IsChromeInBackground();
    if ((prepared_tab || is_continuation) && is_chrome_in_background) {
      auto_submit_options.show_panel = false;
    }
#endif

    auto weak_this = weak_ptr_factory_.GetWeakPtr();
    GlicInvocationHandle handle = glic_service->InvokeWithAutoSubmit(
        passkey_, std::move(options), std::move(auto_submit_options));
    base::WeakPtr<GlicInstance> instance = handle.instance();
    if (weak_this) {
      if (auto it = weak_this->pending_invocations_.find(invoke_id);
          it != weak_this->pending_invocations_.end()) {
        it->second = std::move(handle);
      } else if (weak_this->terminal_update_sent_ &&
                 !weak_this->ShouldLetInvocationsFinish()) {
        // The session ended synchronously inside `InvokeWithAutoSubmit()` (for
        // example when updates registration fails in `OnClientConnected()`),
        // before `handle` was stored in `pending_invocations_`.
        handle.Cancel();
      }
#if BUILDFLAG(IS_ANDROID)
      const bool has_invoked_instance = static_cast<bool>(instance);
#endif
      if (instance || !weak_this->instance_) {
        weak_this->instance_ = std::move(instance);
      }
      weak_this->BindInstanceSessionState();
      bool should_observe_task_creation = !weak_this->terminal_update_sent_ &&
                                          !is_continuation && !is_reconnect;
#if BUILDFLAG(IS_ANDROID)
      if (!is_reconnect && is_continuation && is_chrome_in_background &&
          !weak_this->terminal_update_sent_ && weak_this->coordinator_ &&
          has_invoked_instance && weak_this->instance_ &&
          !weak_this->instance_->IsActuating()) {
        if (actor::ActorKeyedService* actor_service =
                weak_this->actor_service_.get()) {
          actor_service->AddPendingTaskWithoutBackgroundSetup(context_id_);
          should_observe_task_creation = true;
        }
      }
#endif
      if (should_observe_task_creation) {
        weak_this->ObserveActorTaskCreation();
      }
    } else {
      handle.Cancel();
    }
  }

  void OnClientRebound() {
    if (!reconnect_grace_timer_.IsRunning()) {
      return;
    }
    CancelReconnectGrace();
    if (!coordinator_ || !instance_ || terminal_update_sent_ ||
        is_cleaning_up_ || !last_actuation_request_.has_value()) {
      return;
    }
    if (coordinator_->IsAnyBrowserLockedFullscreen()) {
      CancelForLockedFullscreen();
      return;
    }
    GlicKeyedService* glic_service =
        GlicKeyedServiceFactory::GetGlicKeyedService(coordinator_->profile_,
                                                     /*create=*/false);
    if (!glic_service) {
      FailClientDisconnected();
      return;
    }

    const bool is_continuation =
        std::holds_alternative<ContinueActuationRequest>(
            last_actuation_request_->payload);
    tabs::TabInterface* prepared_tab = nullptr;
    BrowserWindowInterface* browser_window = nullptr;
    if (last_prepared_tab_.has_value()) {
      prepared_tab = last_prepared_tab_->get();
      if (!prepared_tab) {
        FailPreparedTabClosed();
        return;
      }
    } else {
      browser_window = coordinator_->GetBrowserWindow();
      if (!browser_window && !CanContinueWithoutBrowserWindow(
                                 *last_actuation_request_, *glic_service)) {
        FailClientDisconnected();
        return;
      }
    }

    // Bind updates to the reloaded guest immediately so early updates are not
    // missed while the superseded invocation re-delivers the prompt.
    SubscribeForTriggeringUpdates(instance_);
    if (terminal_update_sent_ || is_cleaning_up_) {
      return;
    }

    GlicInvokeOptions options = CreateInvokeOptions(
        *last_actuation_request_, browser_window, prepared_tab);
    options.target.conversation = instance_->id();
    options.supersede_if_in_progress = true;
    StartInvocation(glic_service, std::move(options), prepared_tab,
                    is_continuation, /*is_reconnect=*/true);
  }

  void OnReconnectGraceTimeout() { FailClientDisconnected(); }

  void BindInstanceSessionState() {
    if (!instance_ || is_cleaning_up_) {
      ReleaseInstanceSessionState();
      return;
    }
    auto* manager = instance_->GetExperimentalTriggeringManager();
    if (!manager) {
      ReleaseInstanceSessionState();
      return;
    }
    if (observed_session_instance_.get() != instance_.get()) {
      active_session_registration_.RunAndReset();
      instance_destroyed_subscription_ =
          manager->AddInstanceWillBeDestroyedCallback(base::BindRepeating(
              &ExperimentalTriggeringUpdatesHandler::OnInstanceWillBeDestroyed,
              weak_ptr_factory_.GetWeakPtr()));
      observed_session_instance_ = instance_;
    }
    if (is_actuation_started_ && !terminal_update_sent_ &&
        !active_session_registration_) {
      active_session_registration_ = manager->RegisterActiveActuationSession();
    }
  }

  void ReleaseActiveSession() { active_session_registration_.RunAndReset(); }

  void ReleaseInstanceSessionState() {
    active_session_registration_.RunAndReset();
    instance_destroyed_subscription_ = {};
    observed_session_instance_ = nullptr;
  }

  void OnInstanceWillBeDestroyed(
      GlicExperimentalTriggeringManager::InstanceTeardownReason reason) {
    if (!is_actuation_started_ || terminal_update_sent_ || is_cleaning_up_) {
      ReleaseInstanceSessionState();
      return;
    }
    CancelReconnectGrace();
    receiver_.reset();
    ReleaseInstanceSessionState();

    std::string message;
    switch (reason) {
      case GlicExperimentalTriggeringManager::InstanceTeardownReason::
          kTabClosed:
        message = "Target tab closed before completion.";
        break;
      case GlicExperimentalTriggeringManager::InstanceTeardownReason::
          kInstanceDestroyed:
        message = "Glic instance destroyed before completion.";
        break;
    }
    HandleTerminalUpdate(
        TaskUpdate::State::kFailed, TaskUpdate::DataType::kErrorMessage,
        GlicExperimentalTriggeringExecutionOutcome::kDestroyedBeforeCompletion,
        TeardownReasonToDestroyReason(reason), std::move(message),
        BuildChromeErrorMetadata(ChromeErrorCodeForTeardownReason(reason)));
  }

  void FailClientDisconnected() {
    CancelReconnectGrace();
    HandleTerminalUpdate(
        TaskUpdate::State::kFailed, TaskUpdate::DataType::kErrorMessage,
        GlicExperimentalTriggeringExecutionOutcome::
            kClientDisconnectedBeforeResponse,
        GlicExperimentalTriggeringHandlerDestroyReason::kClientDisconnected,
        "Client disconnected unexpectedly.",
        BuildChromeErrorMetadata(kErrorCodeGlicClientDisconnected));
  }

  // The prepared target tab closed while waiting for the reloaded guest to
  // reconnect. This is a tab closure, not a client disconnect: report it the
  // same way GlicInvokeHandler reports GlicInvokeError::kTabClosed.
  void FailPreparedTabClosed() {
    CancelReconnectGrace();
    HandleTerminalUpdate(
        TaskUpdate::State::kFailed, TaskUpdate::DataType::kErrorMessage,
        GlicExperimentalTriggeringExecutionOutcome::kInvokeErrorTabClosed,
        GlicExperimentalTriggeringHandlerDestroyReason::kTabClosed,
        "Target tab closed before completion.",
        BuildChromeErrorMetadata(kErrorCodeGlicTabClosed));
  }

  void CleanupAsync() {
    if (is_cleaning_up_) {
      return;
    }
    is_cleaning_up_ = true;
    CancelReconnectGrace();
    ReleaseInstanceSessionState();
    receiver_.reset();
    if (coordinator_) {
      // Only erase this handler. If it is already gone, for example because
      // this runs from the destructor, the entry for `context_id_` may belong
      // to a newer handler.
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(
              [](base::WeakPtr<GlicExperimentalTriggeringCoordinator>
                     coordinator,
                 base::WeakPtr<ExperimentalTriggeringUpdatesHandler> handler,
                 std::string context_id) {
                if (coordinator && handler) {
                  coordinator->OnUpdatesHandlerCleanup(context_id);
                }
              },
              coordinator_, weak_ptr_factory_.GetWeakPtr(), context_id_));
    }
  }

  void RecordOutcome(GlicExperimentalTriggeringExecutionOutcome outcome) {
    if (outcome_recorded_) {
      return;
    }
    outcome_recorded_ = true;
    metric_reporter_.RecordEnumeration(
        "ExperimentalTriggering.ExecutionOutcome", outcome);
    if (is_actuation_started_) {
      metric_reporter_.RecordBoolean("ExperimentalTriggering.SidePanelOpened",
                                     panel_opened_);
      metric_reporter_.RecordBoolean("ExperimentalTriggering.ClientConnected",
                                     client_connected_);
    }
  }

  std::optional<ExperimentalTriggeringResponse>
  ProcessTriggerOrContinueActuationRequest(
      const ExperimentalTriggeringRequest& request,
      tabs::TabInterface* prepared_tab,
      ScopedIncomingMessageResultLogger result_logger) {
    if (!coordinator_) {
      result_logger.set_result(GlicExperimentalTriggeringIncomingMessageResult::
                                   kCoordinatorUnavailable);
      return CreateResponseMessage(
          context_id_, TaskUpdate::State::kFailed,
          TaskUpdate::DataType::kErrorMessage,
          "Message handler is no longer available.",
          request.task_metadata.has_value() ? &*request.task_metadata : nullptr,
          sequence_generator_.GetNext());
    }

    GlicKeyedService* glic_service =
        GlicKeyedServiceFactory::GetGlicKeyedService(coordinator_->profile_,
                                                     /*create=*/false);
    if (!glic_service) {
      result_logger.set_result(GlicExperimentalTriggeringIncomingMessageResult::
                                   kGlicServiceUnavailable);
      return CreateResponseMessage(
          context_id_, TaskUpdate::State::kFailed,
          TaskUpdate::DataType::kErrorMessage,
          "GlicKeyedService is not available.",
          request.task_metadata.has_value() ? &*request.task_metadata : nullptr,
          sequence_generator_.GetNext());
    }

    if (HandleUnavailableExperimentalTriggering(glic_service)) {
      result_logger.set_result(
          GlicExperimentalTriggeringIncomingMessageResult::kUserNotOptedIn);
      return CreateResponseMessage(
          context_id_, TaskUpdate::State::kFailed,
          TaskUpdate::DataType::kErrorMessage,
          "User is not opted in to experimental triggering.",
          request.task_metadata.has_value() ? &*request.task_metadata : nullptr,
          sequence_generator_.GetNext(),
          BuildUnavailableTriggeringMetadata(glic_service->enabling()));
    }

    const bool is_continuation =
        std::holds_alternative<ContinueActuationRequest>(request.payload);
    BrowserWindowInterface* browser_window = nullptr;
    if (!prepared_tab) {
      browser_window = coordinator_->GetBrowserWindow();
      if (!browser_window &&
          !CanContinueWithoutBrowserWindow(request, *glic_service)) {
        if (base::FeatureList::IsEnabled(
                features::kGlicExperimentalTriggeringOpenWindowIfNone)) {
#if !BUILDFLAG(IS_ANDROID)
          // TODO(ritikagup): Align window/tab creation lifecycle across
          // platforms. Desktop initializes the target surface synchronously
          // during request processing, whereas Android triggers an async
          // foreground service that sets up the background tab later in
          // different methods.
          browser_window = chrome::OpenEmptyWindow(coordinator_->profile_);
#endif
        }
        if (!browser_window) {
          result_logger.set_result(
              GlicExperimentalTriggeringIncomingMessageResult::
                  kNoBrowserWindow);
          return CreateResponseMessage(
              context_id_, TaskUpdate::State::kFailed,
              TaskUpdate::DataType::kErrorMessage,
              "No browser window found for current profile.",
              request.task_metadata.has_value() ? &*request.task_metadata
                                                : nullptr,
              sequence_generator_.GetNext(),
              BuildChromeErrorMetadata(kErrorCodeEtNoBrowserWindow));
        }
      }
    }

    GlicInvokeOptions options =
        CreateInvokeOptions(request, browser_window, prepared_tab);
    StopWaitingForBackgroundOptIn();
    // A handler serves one task: a second Trigger is dropped as a duplicate
    // start (IsDuplicateStart()), and a terminal update ends the session. So
    // the task milestones never need a reset, and a Continue keeps the start
    // time of its task.
    if (task_start_time_.is_null()) {
      task_start_time_ = base::TimeTicks::Now();
    }
    CancelReconnectGrace();
    reconnect_attempted_ = false;
    last_actuation_request_ = request;
    if (prepared_tab) {
      last_prepared_tab_ = prepared_tab->GetWeakPtr();
    } else {
      last_prepared_tab_.reset();
    }
    turn_start_time_ = base::TimeTicks::Now();
    is_actuation_started_ = true;
    first_response_received_ = false;
    terminal_update_sent_ = false;
    outcome_recorded_ = false;
    end_session_reason_.reset();

    auto response = CreateResponseMessage(
        context_id_, TaskUpdate::State::kStarting, std::nullopt, "",
        request.task_metadata.has_value() ? &*request.task_metadata : nullptr,
        sequence_generator_.GetNext());

    StartInvocation(glic_service, std::move(options), prepared_tab,
                    is_continuation, /*is_reconnect=*/false);

    result_logger.set_result(
        GlicExperimentalTriggeringIncomingMessageResult::kSuccess);
    return response;
  }

  std::optional<ExperimentalTriggeringResponse> ProcessGetScreenshotRequest(
      const GetScreenshotRequest& screenshot_req,
      const TaskMetadata* task_metadata,
      ScopedIncomingMessageResultLogger result_logger) {
    // Like `ProcessSubmitConfirmation`, failures are reported as a
    // `ScreenshotResult` rather than a failed `TaskUpdate`: being unable to
    // capture a screenshot says nothing about the health of the actuation task,
    // so it must not end the task.
    auto create_error_response = [&](ScreenshotResult::Status status,
                                     std::string_view error_message) {
      DLOG(WARNING) << error_message;
      return CreateScreenshotResultResponse(
          context_id_,
          CreateScreenshotResult(status, /*file_token=*/std::string_view(),
                                 screenshot_req.request_token),
          task_metadata, sequence_generator_.GetNext());
    };

    if (!coordinator_) {
      result_logger.set_result(GlicExperimentalTriggeringIncomingMessageResult::
                                   kCoordinatorUnavailable);
      return create_error_response(ScreenshotResult::Status::kErrorCapture,
                                   "Message handler is no longer available.");
    }

    GlicKeyedService* glic_service =
        GlicKeyedServiceFactory::GetGlicKeyedService(coordinator_->profile_,
                                                     /*create=*/false);
    if (!glic_service) {
      result_logger.set_result(GlicExperimentalTriggeringIncomingMessageResult::
                                   kGlicServiceUnavailable);
      return create_error_response(ScreenshotResult::Status::kErrorCapture,
                                   "GlicKeyedService is not available.");
    }

    if (HandleUnavailableExperimentalTriggering(glic_service)) {
      result_logger.set_result(
          GlicExperimentalTriggeringIncomingMessageResult::kUserNotOptedIn);
      return create_error_response(
          ScreenshotResult::Status::kErrorDisabled,
          "User is not opted in to experimental triggering.");
    }

    if (!glic_service->provider_spec().SupportsFeature(
            GlicFeature::kExperimentalTriggeringScreenshot)) {
      result_logger.set_result(GlicExperimentalTriggeringIncomingMessageResult::
                                   kUnexpectedRequestPayload);
      return create_error_response(ScreenshotResult::Status::kErrorDisabled,
                                   "Screenshot feature is disabled.");
    }

    if (screenshot_req.request_token.empty()) {
      result_logger.set_result(GlicExperimentalTriggeringIncomingMessageResult::
                                   kUnexpectedRequestPayload);
      return create_error_response(
          ScreenshotResult::Status::kErrorInvalidRequest,
          "Received a screenshot request with an empty request token.");
    }

    GlicInstance* instance = instance_.get();
    if (!instance) {
      result_logger.set_result(
          GlicExperimentalTriggeringIncomingMessageResult::kNoInstance);
      return create_error_response(
          ScreenshotResult::Status::kErrorCapture,
          "No active Glic instance available for screenshot.");
    }

    GlicExperimentalTriggeringManager* triggering_manager =
        instance->GetExperimentalTriggeringManager();
    if (!triggering_manager) {
      result_logger.set_result(GlicExperimentalTriggeringIncomingMessageResult::
                                   kTriggeringManagerUnavailable);
      return create_error_response(
          ScreenshotResult::Status::kErrorCapture,
          "GlicExperimentalTriggeringManager is not available.");
    }

    triggering_manager->CaptureAndUploadEncryptedScreenshot(
        screenshot_req.public_key, screenshot_req.auth_secret,
        base::BindOnce(
            [](base::WeakPtr<ExperimentalTriggeringUpdatesHandler> handler,
               std::vector<uint8_t> request_token,
               base::expected<std::string, ScreenshotResult::Status> result) {
              if (!handler) {
                return;
              }
              if (!result.has_value() || result.value().empty()) {
                ScreenshotResult::Status status =
                    !result.has_value()
                        ? result.error()
                        : ScreenshotResult::Status::kErrorServer;
                handler->SendScreenshotResult(status,
                                              /*file_token=*/std::string_view(),
                                              std::move(request_token));
                return;
              }
              handler->SendScreenshotResult(ScreenshotResult::Status::kSuccess,
                                            result.value(),
                                            std::move(request_token));
            },
            weak_ptr_factory_.GetWeakPtr(), screenshot_req.request_token));

    result_logger.set_result(
        GlicExperimentalTriggeringIncomingMessageResult::kSuccess);
    // No synchronous reply: the `ScreenshotResult` above is the only meaningful
    // response, and emitting a task update here would imply a task state
    // transition that did not happen.
    return std::nullopt;
  }

  std::optional<ExperimentalTriggeringResponse> ProcessSubmitConfirmation(
      const SubmitConfirmation& confirmation_req,
      const TaskMetadata* task_metadata,
      ScopedIncomingMessageResultLogger result_logger) {
    // Unlike actuation requests, delivery failures are reported as a
    // `ConfirmationResult` rather than a failed `TaskUpdate`. A confirmation
    // that could not be delivered says nothing about the health of the
    // actuation task, so surfacing it as a task failure would be misleading.
    auto fail = [&](ConfirmationResult::Status status,
                    const std::string& error_message) {
      DLOG(WARNING) << error_message;
      return CreateConfirmationResultResponse(
          context_id_, CreateConfirmationResult(status, error_message),
          task_metadata, sequence_generator_.GetNext());
    };

    if (confirmation_req.confirmation_response.empty()) {
      result_logger.set_result(GlicExperimentalTriggeringIncomingMessageResult::
                                   kUnexpectedRequestPayload);
      return fail(ConfirmationResult::Status::kErrorInvalidRequest,
                  "Received a confirmation with an empty response payload.");
    }

    if (!coordinator_) {
      result_logger.set_result(GlicExperimentalTriggeringIncomingMessageResult::
                                   kCoordinatorUnavailable);
      return fail(ConfirmationResult::Status::kErrorUnavailable,
                  "Message handler is no longer available.");
    }

    GlicKeyedService* glic_service =
        GlicKeyedServiceFactory::GetGlicKeyedService(coordinator_->profile_,
                                                     /*create=*/false);
    if (!glic_service) {
      result_logger.set_result(GlicExperimentalTriggeringIncomingMessageResult::
                                   kGlicServiceUnavailable);
      return fail(ConfirmationResult::Status::kErrorUnavailable,
                  "GlicKeyedService is not available.");
    }

    if (HandleUnavailableExperimentalTriggering(glic_service)) {
      result_logger.set_result(
          GlicExperimentalTriggeringIncomingMessageResult::kUserNotOptedIn);
      return fail(ConfirmationResult::Status::kErrorUnavailable,
                  "User is not opted in to experimental triggering.");
    }

    GlicInstance* instance = instance_.get();
    if (!instance) {
      result_logger.set_result(
          GlicExperimentalTriggeringIncomingMessageResult::kNoInstance);
      return fail(
          ConfirmationResult::Status::kErrorUnavailable,
          "No active Glic instance available to receive the confirmation.");
    }

    GlicExperimentalTriggeringManager* triggering_manager =
        instance->GetExperimentalTriggeringManager();
    if (!triggering_manager) {
      result_logger.set_result(GlicExperimentalTriggeringIncomingMessageResult::
                                   kTriggeringManagerUnavailable);
      return fail(ConfirmationResult::Status::kErrorUnavailable,
                  "GlicExperimentalTriggeringManager is not available.");
    }

    triggering_manager->SubmitConfirmationResponse(
        confirmation_req.confirmation_response,
        base::BindOnce(
            [](base::WeakPtr<ExperimentalTriggeringUpdatesHandler> handler,
               bool accepted) {
              if (!handler) {
                return;
              }
              handler->SendConfirmationResult(
                  accepted ? ConfirmationResult::Status::kApplied
                           : ConfirmationResult::Status::kNotApplied);
            },
            weak_ptr_factory_.GetWeakPtr()));

    result_logger.set_result(
        GlicExperimentalTriggeringIncomingMessageResult::kSuccess);
    // No synchronous reply: the `ConfirmationResult` above is the only
    // meaningful response, and emitting a task update here would imply a task
    // state transition that did not happen.
    return std::nullopt;
  }

  std::optional<ExperimentalTriggeringResponse> ProcessTaskMetadataUpdated(
      const ExperimentalTriggeringRequest& request,
      ScopedIncomingMessageResultLogger result_logger) {
    if (!instance_) {
      result_logger.set_result(
          GlicExperimentalTriggeringIncomingMessageResult::kNoInstance);
      return std::nullopt;
    }
    if (request.task_metadata.has_value() &&
        request.task_metadata->parent_conversation_metadata.has_value()) {
      const auto& parent_metadata =
          *request.task_metadata->parent_conversation_metadata;
      auto context = mojom::AdditionalContext::New();
      context->source = mojom::AdditionalContextSource::kExperimentalTriggering;
      auto parent_conversation = mojom::ParentConversationMetadata::New();
      if (!parent_metadata.conversation_id.empty()) {
        parent_conversation->conversation_id = parent_metadata.conversation_id;
      }
      if (!parent_metadata.conversation_title.empty()) {
        parent_conversation->conversation_title =
            parent_metadata.conversation_title;
      }
      context->parts.push_back(
          mojom::AdditionalContextPart::NewParentConversationMetadata(
              std::move(parent_conversation)));
      instance_->SendAdditionalContext(std::move(context));
    }
    result_logger.set_result(
        GlicExperimentalTriggeringIncomingMessageResult::kSuccess);
    return std::nullopt;
  }

  std::optional<ExperimentalTriggeringResponse> ProcessStopActuationRequest(
      const TaskMetadata* request_metadata,
      ScopedIncomingMessageResultLogger result_logger) {
    CancelReconnectGrace();
    ReleaseInstanceSessionState();

    // This only picks the reply. Both replies are terminal, so OnRequest()
    // then stops the work that this handler owns (EndSessionForSyncReply()).
    // That cancels the actor task only if it was created after this handler's
    // trigger, so a Stop can't cancel another caller's task on a shared Glic
    // instance.
    std::optional<ExperimentalTriggeringResponse> response;
    if (!actions_runner_ && !instance_) {
      response =
          Reject(result_logger,
                 GlicExperimentalTriggeringIncomingMessageResult::kNoInstance,
                 "Failed to stop task due to missing glic instance.",
                 request_metadata, WithActuationDiagnosticMetadata({}));
    } else {
      result_logger.set_result(
          GlicExperimentalTriggeringIncomingMessageResult::kSuccess);
      response = CreateResponseMessage(context_id_, TaskUpdate::State::kStopped,
                                       std::nullopt, "", request_metadata,
                                       sequence_generator_.GetNext(),
                                       WithActuationDiagnosticMetadata({}));
    }

    // If task is not yet started by glic session or is in a pending state,
    // clean up any pending state in actor related to the context.
    if (actor_service_) {
      actor_service_->OnMessageTriggerTaskStopped(context_id_);
    }

    return response;
  }

  std::optional<ExperimentalTriggeringResponse> ProcessExecuteActionsRequest(
      const ExecuteActionsRequest& request,
      const TaskMetadata* task_metadata,
      ScopedIncomingMessageResultLogger result_logger) {
    if (!base::FeatureList::IsEnabled(
            features::kGlicExperimentalTriggeringScriptTools) ||
        !base::FeatureList::IsEnabled(actor::kGlicActorEnableScriptTools)) {
      result_logger.set_result(GlicExperimentalTriggeringIncomingMessageResult::
                                   kScriptToolsDisabled);
      return CreateResponseMessage(context_id_, TaskUpdate::State::kFailed,
                                   TaskUpdate::DataType::kErrorMessage,
                                   "Script tool execution is not enabled.",
                                   task_metadata,
                                   sequence_generator_.GetNext());
    }

    if (!coordinator_) {
      result_logger.set_result(GlicExperimentalTriggeringIncomingMessageResult::
                                   kCoordinatorUnavailable);
      return CreateResponseMessage(context_id_, TaskUpdate::State::kFailed,
                                   TaskUpdate::DataType::kErrorMessage,
                                   "Message handler is no longer available.",
                                   task_metadata,
                                   sequence_generator_.GetNext());
    }

    GlicKeyedService* glic_service =
        GlicKeyedServiceFactory::GetGlicKeyedService(coordinator_->profile_,
                                                     /*create=*/false);
    if (!glic_service) {
      result_logger.set_result(GlicExperimentalTriggeringIncomingMessageResult::
                                   kGlicServiceUnavailable);
      return CreateResponseMessage(context_id_, TaskUpdate::State::kFailed,
                                   TaskUpdate::DataType::kErrorMessage,
                                   "GlicKeyedService is not available.",
                                   task_metadata,
                                   sequence_generator_.GetNext());
    }

    if (HandleUnavailableExperimentalTriggering(glic_service)) {
      result_logger.set_result(
          GlicExperimentalTriggeringIncomingMessageResult::kUserNotOptedIn);
      return CreateResponseMessage(
          context_id_, TaskUpdate::State::kFailed,
          TaskUpdate::DataType::kErrorMessage,
          "User is not opted in to experimental triggering.", task_metadata,
          sequence_generator_.GetNext(),
          BuildUnavailableTriggeringMetadata(glic_service->enabling()));
    }

    if (!actor::ValidateActionsAreScriptTools(request.actions)) {
      result_logger.set_result(GlicExperimentalTriggeringIncomingMessageResult::
                                   kNonScriptToolAction);
      return CreateResponseMessage(
          context_id_, TaskUpdate::State::kFailed,
          TaskUpdate::DataType::kErrorMessage,
          "ExecuteActions contained non-ScriptTool actions.", task_metadata,
          sequence_generator_.GetNext());
    }

    // Actions delivered here originate from the server rather than from a
    // trusted in-browser feature, so this has to apply the same bar as the
    // regular actuation flow, which refuses to start a task unless the profile
    // may act on the web at all. Per-URL blocking is enforced separately by the
    // policy checker handed to ActorActionsRunner below; a policy configuration
    // with a URL allowlist leaves CanActOnWeb() true precisely so that
    // per-URL evaluation gets to make the decision. A profile without a policy
    // checker has no actor service backing it, so it cannot act either.
    if (!CanActOnWeb(*glic_service)) {
      result_logger.set_result(
          GlicExperimentalTriggeringIncomingMessageResult::kCannotActOnWeb);
      return CreateResponseMessage(
          context_id_, TaskUpdate::State::kFailed,
          TaskUpdate::DataType::kErrorMessage,
          "Acting on the web is not allowed for this profile.", task_metadata,
          sequence_generator_.GetNext(),
          BuildChromeErrorMetadata(kErrorCodeEtCannotActOnWeb));
    }

    actor::TaskSourceInfo source_info(actor::TaskSourceInfo::Client::kGlic);

    // The only thing this flow needs to return to the server is the result of
    // the script tools themselves, so disable everything else. Skipping the
    // async observation collection avoids paying for page context we would
    // throw away, and clearing the screenshot options makes sure this cannot be
    // used as an alternate way to obtain a screenshot: those have to go through
    // GetScreenshotRequest, which is separately gated on
    // kGlicExperimentalTriggeringScreenshot, is limited to tabs the task has
    // acted on, and only ever returns an encrypted, out-of-band uploaded image.
    optimization_guide::proto::Actions sanitized_actions = request.actions;
    sanitized_actions.set_skip_async_observation_collection(true);
    sanitized_actions.clear_screenshot_options();

    if (!actor::PopulateTabIdsForScriptToolActions(
            *coordinator_->profile_, sanitized_actions,
            coordinator_->GetActiveTab())) {
      result_logger.set_result(
          GlicExperimentalTriggeringIncomingMessageResult::kTabNotFound);
      return CreateResponseMessage(
          context_id_, TaskUpdate::State::kFailed,
          TaskUpdate::DataType::kErrorMessage,
          "Target tab for document identifier could not be found.",
          task_metadata, sequence_generator_.GetNext());
    }

    // Passing a raw pointer is safe: the policy checker is owned by the
    // profile's GlicKeyedService, and the runner only consults it while its
    // task is running, which it stops from its destructor.
    end_session_reason_.reset();
    actions_conversation_id_ =
        task_metadata ? task_metadata->conversation_id : "";
    actions_task_id_ = task_metadata ? task_metadata->task_id : "";
    actions_runner_ = std::make_unique<actor::ActorActionsRunner>(
        *coordinator_->profile_, std::move(source_info),
        std::move(sanitized_actions),
        base::BindOnce(&ExperimentalTriggeringUpdatesHandler::OnActionsComplete,
                       weak_ptr_factory_.GetWeakPtr()),
        /*tab_id=*/0, &glic_service->actor_policy_checker());
    actions_runner_->Start();

    // TODO(crbug.com/562073719): Move timeout handling into ActorActionsRunner
    // directly so individual callsites do not need to manage their own timers.
    actions_timeout_timer_.Start(
        FROM_HERE, kGlicExperimentalTriggeringScriptToolsTimeout.Get(),
        base::BindOnce(&ExperimentalTriggeringUpdatesHandler::OnActionsTimeout,
                       weak_ptr_factory_.GetWeakPtr()));

    result_logger.set_result(
        GlicExperimentalTriggeringIncomingMessageResult::kSuccess);
    return std::nullopt;
  }

  std::optional<ExperimentalTriggeringResponse> ProcessDeviceOptInRequest(
      const TaskMetadata* task_metadata,
      ScopedIncomingMessageResultLogger result_logger) {
    if (!coordinator_) {
      StopWaitingForBackgroundOptIn();
      result_logger.set_result(GlicExperimentalTriggeringIncomingMessageResult::
                                   kCoordinatorUnavailable);
      return CreateDeviceOptInResponse(context_id_, DeviceOptInResult::kFailed,
                                       task_metadata,
                                       sequence_generator_.GetNext());
    }

    GlicKeyedService* glic_service =
        GlicKeyedServiceFactory::GetGlicKeyedService(coordinator_->profile_,
                                                     /*create=*/false);
    if (!glic_service) {
      StopWaitingForBackgroundOptIn();
      result_logger.set_result(GlicExperimentalTriggeringIncomingMessageResult::
                                   kGlicServiceUnavailable);
      return CreateDeviceOptInResponse(context_id_, DeviceOptInResult::kFailed,
                                       task_metadata,
                                       sequence_generator_.GetNext());
    }
    if (glic_service->enabling().GetExperimentalTriggeringState() ==
        syncer::DeviceInfo::GlicExperimentalTriggeringState::kUnavailable) {
      awaiting_opt_in_ = false;
      StopWaitingForBackgroundOptIn();
      result_logger.set_result(GlicExperimentalTriggeringIncomingMessageResult::
                                   kVersionMismatchOrUnavailable);
      return CreateDeviceOptInResponse(context_id_, DeviceOptInResult::kFailed,
                                       task_metadata,
                                       sequence_generator_.GetNext());
    }

#if BUILDFLAG(IS_ANDROID)
    if (!CanShowDeviceOptInUi()) {
      if (!base::FeatureList::IsEnabled(
              features::
                  kGlicExperimentalTriggeringBackgroundOptInNotification)) {
        StopWaitingForBackgroundOptIn();
        result_logger.set_result(
            GlicExperimentalTriggeringIncomingMessageResult::
                kAndroidOptInUnsupported);
        return CreateDeviceOptInResponse(
            context_id_, DeviceOptInResult::kFailed, task_metadata,
            sequence_generator_.GetNext());
      }
      if (awaiting_opt_in_) {
        // The dialog is already showing; its result answers this request too.
        result_logger.set_result(
            GlicExperimentalTriggeringIncomingMessageResult::
                kOptInDialogAlreadyShowing);
        return std::nullopt;
      }
      if (glic_service->enabling().GetRequiredExperimentalOptIn() ==
          RequiredExperimentalOptIn::kNotNeeded) {
        StopWaitingForBackgroundOptIn();
        result_logger.set_result(
            GlicExperimentalTriggeringIncomingMessageResult::kSuccess);
        return CreateDeviceOptInResponse(
            context_id_, DeviceOptInResult::kAccepted, task_metadata,
            sequence_generator_.GetNext());
      }
      if (IsWaitingForBackgroundOptIn()) {
        result_logger.set_result(
            GlicExperimentalTriggeringIncomingMessageResult::
                kDeferredForBackgroundOptIn);
        return std::nullopt;
      }
      if (DeferDeviceOptInUntilForeground()) {
        end_session_reason_.reset();
        result_logger.set_result(
            GlicExperimentalTriggeringIncomingMessageResult::
                kDeferredForBackgroundOptIn);
        return std::nullopt;
      }
      StopWaitingForBackgroundOptIn();
      result_logger.set_result(GlicExperimentalTriggeringIncomingMessageResult::
                                   kAndroidOptInUnsupported);
      // Chrome isn't in the foreground, so the opt-in UI can't be shown.
      // Reply with a device opt-in result so the server stops waiting.
      return CreateDeviceOptInResponse(context_id_, DeviceOptInResult::kFailed,
                                       task_metadata,
                                       sequence_generator_.GetNext());
    }
    StopWaitingForBackgroundOptIn();
#endif

    if (awaiting_opt_in_) {
      // The dialog is already showing; its result answers this request too.
      result_logger.set_result(GlicExperimentalTriggeringIncomingMessageResult::
                                   kOptInDialogAlreadyShowing);
      return std::nullopt;
    }

    content::WebContents* web_contents = FindOrCreateOptInWebContents();
    if (!web_contents) {
      DLOG(ERROR) << "No target web contents found or created for "
                     "GlicExperimentalTriggering";
      result_logger.set_result(GlicExperimentalTriggeringIncomingMessageResult::
                                   kNoWebContentsForOptIn);
      return CreateDeviceOptInResponse(context_id_, DeviceOptInResult::kFailed,
                                       task_metadata,
                                       sequence_generator_.GetNext());
    }

    auto callback = base::BindOnce(
        &ExperimentalTriggeringUpdatesHandler::SendDeviceOptInResult,
        weak_ptr_factory_.GetWeakPtr());

    // Set before ShowDialog(), which may answer right away.
    end_session_reason_.reset();
    awaiting_opt_in_ = true;
    glic_service->opt_in_controller().ShowDialog(web_contents,
                                                 std::move(callback));

    result_logger.set_result(
        GlicExperimentalTriggeringIncomingMessageResult::kSuccess);
    return std::nullopt;
  }

  content::WebContents* FindOrCreateOptInWebContents() {
    if (!coordinator_) {
      return nullptr;
    }
    GlicKeyedService* glic_service =
        GlicKeyedServiceFactory::GetGlicKeyedService(coordinator_->profile_,
                                                     /*create=*/false);
    if (!glic_service) {
      return nullptr;
    }
    content::WebContents* web_contents = nullptr;
    if (base::FeatureList::IsEnabled(
            features::kGlicExperimentalTriggeringOptInTabFocus)) {
      web_contents =
          glic_service->opt_in_controller().GetOrCreateSuitableWebContents();
    }
    if (!web_contents) {
      if (tabs::TabInterface* active_tab = coordinator_->GetActiveTab()) {
        web_contents = active_tab->GetContents();
      }
    }
    return web_contents;
  }

#if BUILDFLAG(IS_ANDROID)
  bool CanShowDeviceOptInUi() const {
    return coordinator_ && !coordinator_->IsChromeInBackground();
  }

  bool DeferDeviceOptInUntilForeground() {
    opt_in_subscription_ =
        BackgroundOptInNotifier::Get().Subscribe(base::BindRepeating(
            &ExperimentalTriggeringUpdatesHandler::OnBackgroundOptInEvent,
            weak_ptr_factory_.GetWeakPtr()));
    if (!opt_in_subscription_) {
      return false;
    }

    opt_in_foreground_timeout_timer_.Start(
        FROM_HERE,
        base::Time::Now() +
            features::kGlicExperimentalTriggeringBackgroundOptInTimeout.Get(),
        base::BindOnce(
            &ExperimentalTriggeringUpdatesHandler::FailBackgroundOptIn,
            weak_ptr_factory_.GetWeakPtr()));
    return true;
  }

  void OnBackgroundOptInEvent(BackgroundOptInNotifier::Event event) {
    switch (event) {
      case BackgroundOptInNotifier::Event::kForegrounded:
        TryShowDeferredOptInDialog();
        return;
      case BackgroundOptInNotifier::Event::kCancelled:
        FailBackgroundOptIn();
        return;
    }
  }

  void TryShowDeferredOptInDialog() {
    if (!IsWaitingForBackgroundOptIn() || !CanShowDeviceOptInUi()) {
      return;
    }
    GlicKeyedService* glic_service =
        GlicKeyedServiceFactory::GetGlicKeyedService(coordinator_->profile_,
                                                     /*create=*/false);
    if (!glic_service ||
        glic_service->enabling().GetExperimentalTriggeringState() ==
            syncer::DeviceInfo::GlicExperimentalTriggeringState::kUnavailable) {
      FailBackgroundOptIn();
      return;
    }
    if (glic_service->enabling().GetRequiredExperimentalOptIn() ==
        RequiredExperimentalOptIn::kNotNeeded) {
      StopWaitingForBackgroundOptIn();
      SendDeviceOptInResponse(DeviceOptInResult::kAccepted);
      return;
    }
    content::WebContents* web_contents = FindOrCreateOptInWebContents();
    if (!web_contents) {
      FailBackgroundOptIn();
      return;
    }

    StopWaitingForBackgroundOptIn();
    awaiting_opt_in_ = true;
    glic_service->opt_in_controller().ShowDialog(
        web_contents,
        base::BindOnce(
            &ExperimentalTriggeringUpdatesHandler::SendDeviceOptInResult,
            weak_ptr_factory_.GetWeakPtr()));
  }

  void FailBackgroundOptIn() {
    if (!IsWaitingForBackgroundOptIn()) {
      return;
    }
    StopWaitingForBackgroundOptIn();
    SendDeviceOptInResponse(DeviceOptInResult::kFailed);
  }
#endif  // BUILDFLAG(IS_ANDROID)

  void StopWaitingForBackgroundOptIn() {
#if BUILDFLAG(IS_ANDROID)
    opt_in_foreground_timeout_timer_.Stop();
    opt_in_subscription_ = {};
#endif
  }

  void SendTaskUpdateMessage(
      TaskUpdate::State state,
      std::optional<TaskUpdate::DataType> data_type = std::nullopt,
      std::optional<std::string> data = std::nullopt,
      std::map<std::string, std::string> metadata = {}) {
    if (update_callback_) {
      ExperimentalTriggeringResponse response =
          CreateBaseResponse(context_id_, sequence_generator_.GetNext(),
                             last_seen_sequence_number_, instance_.get());
      TaskUpdate task_update;
      task_update.state = state;
      task_update.data_type = data_type;
      task_update.data = data.value_or("");
      task_update.metadata = std::move(metadata);
      response.task_update = std::move(task_update);
      update_callback_.Run(std::move(response));
    }
  }

  void SendDeviceOptInResult(bool accepted) {
    // A resent DeviceOptInRequest adds a second callback for the same dialog.
    // Send only the first answer.
    if (!awaiting_opt_in_) {
      return;
    }
    awaiting_opt_in_ = false;
    if (accepted) {
      GlicKeyedService* glic_service =
          coordinator_ ? GlicKeyedServiceFactory::GetGlicKeyedService(
                             coordinator_->profile_, /*create=*/false)
                       : nullptr;
      if (!glic_service ||
          glic_service->enabling().GetExperimentalTriggeringState() ==
              syncer::DeviceInfo::GlicExperimentalTriggeringState::
                  kUnavailable) {
        SendDeviceOptInResponse(DeviceOptInResult::kFailed);
        return;
      }
    }
    SendDeviceOptInResponse(accepted ? DeviceOptInResult::kAccepted
                                     : DeviceOptInResult::kDeclined);
  }

  void SendDeviceOptInResponse(DeviceOptInResult result) {
    if (update_callback_) {
      ExperimentalTriggeringResponse response =
          CreateBaseResponse(context_id_, sequence_generator_.GetNext(),
                             last_seen_sequence_number_, instance_.get());
      response.device_opt_in_result = result;
      update_callback_.Run(std::move(response));
    }
    // A session that shares this context id still needs the handler.
    // WARNING: this deletes `this`. Do not access any member after this call.
    if (coordinator_ && !HasLiveWork()) {
      coordinator_->OnUpdatesHandlerCleanup(context_id_);
    }
  }

  void SendScreenshotResult(ScreenshotResult::Status status,
                            std::string_view file_token = {},
                            std::vector<uint8_t> request_token = {}) {
    if (update_callback_) {
      ExperimentalTriggeringResponse response =
          CreateBaseResponse(context_id_, sequence_generator_.GetNext(),
                             last_seen_sequence_number_, instance_.get());
      response.screenshot_result =
          CreateScreenshotResult(status, file_token, std::move(request_token));
      update_callback_.Run(std::move(response));
    }
  }

  void OnActionsComplete() {
    if (!actions_runner_) {
      return;
    }
    actions_timeout_timer_.Stop();
    // Defer completion handling so that ActorActionsRunner::Finish() can unwind
    // cleanly before the runner and updates handler are destroyed.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            &ExperimentalTriggeringUpdatesHandler::HandleActionsComplete,
            weak_ptr_factory_.GetWeakPtr()));
  }

  void HandleActionsComplete() {
    if (!actions_runner_) {
      return;
    }
    actions_timeout_timer_.Stop();
    std::string conversation_id = std::exchange(actions_conversation_id_, {});
    std::string task_id = std::exchange(actions_task_id_, {});
    std::unique_ptr<optimization_guide::proto::ActionsResult> result =
        actions_runner_->TakeResult();
    actions_runner_.reset();
    if (!result) {
      result = std::make_unique<optimization_guide::proto::ActionsResult>(
          actor::BuildErrorActionsResult(
              actor::mojom::ActionResultCode::kTaskWentAway, std::nullopt));
    }
    SendExecuteActionsResponse(std::move(*result), std::move(conversation_id),
                               std::move(task_id));
  }

  void OnActionsTimeout() {
    FailInFlightActions(actor::mojom::ActionResultCode::kToolTimeout);
  }

  void FailInFlightActions(actor::mojom::ActionResultCode code) {
    if (!actions_runner_) {
      return;
    }
    actions_timeout_timer_.Stop();
    std::string conversation_id = std::exchange(actions_conversation_id_, {});
    std::string task_id = std::exchange(actions_task_id_, {});
    actions_runner_.reset();
    SendExecuteActionsResponse(
        actor::BuildErrorActionsResult(code, std::nullopt),
        std::move(conversation_id), std::move(task_id));
  }

  void SendExecuteActionsResponse(
      optimization_guide::proto::ActionsResult actions_result,
      std::string conversation_id,
      std::string task_id) {
    if (update_callback_) {
      ExperimentalTriggeringResponse response =
          CreateBaseResponse(context_id_, sequence_generator_.GetNext(),
                             last_seen_sequence_number_, instance_.get(),
                             conversation_id, task_id);
      ExecuteActionsResponse exec_response;
      exec_response.actions_result = std::move(actions_result);
      response.execute_actions_response = std::move(exec_response);
      update_callback_.Run(std::move(response));
    }
    // Callers reset `actions_runner_` first. Another session on this context
    // id, for example an open device opt-in dialog, still needs the handler.
    // WARNING: this deletes `this`. Do not access any member after this call.
    if (coordinator_ && !HasLiveWork()) {
      coordinator_->OnUpdatesHandlerCleanup(context_id_);
    }
  }

  void SendConfirmationResult(ConfirmationResult::Status status,
                              std::string error_message = {}) {
    if (update_callback_) {
      ExperimentalTriggeringResponse response =
          CreateBaseResponse(context_id_, sequence_generator_.GetNext(),
                             last_seen_sequence_number_, instance_.get());
      response.confirmation_result =
          CreateConfirmationResult(status, std::move(error_message));
      update_callback_.Run(std::move(response));
    }
  }

  std::string context_id_;
  InvokeWithAutoSubmitPasskey passkey_;
  InvokeErrorDiagnosticsPasskey error_diagnostics_passkey_;
  base::WeakPtr<GlicExperimentalTriggeringCoordinator> coordinator_;
  base::WeakPtr<actor::ActorKeyedService> actor_service_;
  base::WeakPtr<actor::AggregatedJournal> journal_;
  base::WeakPtr<GlicInstance> instance_;
  base::CallbackListSubscription actuating_subscription_;
  std::unique_ptr<actor::ActorActionsRunner> actions_runner_;
  base::OneShotTimer actions_timeout_timer_;
  std::string actions_conversation_id_;
  std::string actions_task_id_;
  mojo::Receiver<mojom::ExperimentalTriggeringUpdatesHandler> receiver_;
  SequenceGenerator sequence_generator_;

  std::optional<int64_t> last_seen_sequence_number_;
  std::optional<int64_t> max_seen_request_sequence_number_;
  GlicExperimentalTriggeringUpdateCallback update_callback_;
  bool terminal_update_sent_ = false;
  bool is_actuation_started_ = false;
  bool panel_opened_ = false;
  bool client_connected_ = false;
  // True once an actor task was created on `instance_` after this handler's
  // trigger. There is no direct link between an actor task and the
  // invocation that led to it, so the first one created afterwards is
  // treated as this handler's, like WaitForActuationTask does.
  bool task_created_ = false;
  bool first_response_received_ = false;
  bool outcome_recorded_ = false;
  bool is_cleaning_up_ = false;
  DeletionPath deletion_path_ = DeletionPath::kUnapproved;
  std::optional<GlicExperimentalTriggeringHandlerDestroyReason>
      end_session_reason_;
  bool reconnect_attempted_ = false;
  std::optional<ExperimentalTriggeringRequest> last_actuation_request_;
  std::optional<base::WeakPtr<tabs::TabInterface>> last_prepared_tab_;
  base::OneShotTimer reconnect_grace_timer_;
  base::CallbackListSubscription client_bound_subscription_;
  base::WeakPtr<GlicInstance> observed_session_instance_;
  base::CallbackListSubscription instance_destroyed_subscription_;
  base::ScopedClosureRunner active_session_registration_;
  // Whether a device opt-in dialog is open and its result not yet sent.
  bool awaiting_opt_in_ = false;
#if BUILDFLAG(IS_ANDROID)
  base::CallbackListSubscription opt_in_subscription_;
  base::WallClockTimer opt_in_foreground_timeout_timer_;
#endif
  // Handles of invocations started by this handler that have neither succeeded
  // nor failed yet, keyed by invoke id.
  base::flat_map<int, GlicInvocationHandle> pending_invocations_;
  int next_invoke_id_ = 0;
  base::TimeTicks task_start_time_;
  base::TimeTicks turn_start_time_;
  std::optional<base::TimeDelta> time_to_panel_open_;
  std::optional<base::TimeDelta> time_to_client_connected_;
  std::optional<base::TimeDelta> time_to_first_response_;

  GlicMetricReporter metric_reporter_;

  base::WeakPtrFactory<ExperimentalTriggeringUpdatesHandler> weak_ptr_factory_{
      this};
};

struct GlicExperimentalTriggeringCoordinator::PendingMessageData {
  components_sharing_message::GlicExperimentalTriggering proto;
  ScopedIncomingMessageResultLogger result_logger;
  GlicExperimentalTriggeringUpdateCallback update_callback;
  GlicExperimentalTriggeringResponseCallback response_callback;
  base::TimeTicks queued_time = base::TimeTicks::Now();

  PendingMessageData(
      components_sharing_message::GlicExperimentalTriggering proto,
      ScopedIncomingMessageResultLogger result_logger,
      GlicExperimentalTriggeringUpdateCallback update_callback,
      GlicExperimentalTriggeringResponseCallback response_callback)
      : proto(std::move(proto)),
        result_logger(std::move(result_logger)),
        update_callback(std::move(update_callback)),
        response_callback(std::move(response_callback)) {}
  PendingMessageData(PendingMessageData&&) = default;
  PendingMessageData& operator=(PendingMessageData&&) = default;
  ~PendingMessageData() = default;
};

GlicExperimentalTriggeringCoordinator::GlicExperimentalTriggeringCoordinator(
    Profile* profile)
    : profile_(profile), actor_service_(GetActorServiceWeakPtr(profile)) {
  CHECK(profile_);
}

GlicExperimentalTriggeringCoordinator::
    ~GlicExperimentalTriggeringCoordinator() {
  CancelAllPendingMessages();
  for (auto& [context_id, handler] : context_id_to_updates_handler_map_) {
    handler->SetDeletionPath(ExperimentalTriggeringUpdatesHandler::
                                 DeletionPath::kCoordinatorShutdown);
  }
  // Clear handlers before `weak_ptr_factory_` is destroyed so their destructors
  // can still access `coordinator_`.
  context_id_to_updates_handler_map_.clear();
}

BrowserWindowInterface*
GlicExperimentalTriggeringCoordinator::GetBrowserWindow() const {
  BrowserWindowInterface* browser = nullptr;
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [&browser, this](BrowserWindowInterface* b) {
        if (b->GetProfile() == profile_ &&
            b->GetType() == BrowserWindowInterface::Type::TYPE_NORMAL &&
            !b->IsDeleteScheduled()) {
          browser = b;
          return false;  // Stop iteration
        }
        return true;  // Continue
      });
  return browser;
}

tabs::TabInterface* GlicExperimentalTriggeringCoordinator::GetActiveTab()
    const {
  BrowserWindowInterface* browser = GetBrowserWindow();
  return browser ? TabListInterface::From(browser)->GetActiveTab() : nullptr;
}

bool GlicExperimentalTriggeringCoordinator::IsAnyBrowserLockedFullscreen()
    const {
  return glic::IsAnyBrowserLockedFullscreen();
}

bool GlicExperimentalTriggeringCoordinator::IsChromeInBackground() const {
#if BUILDFLAG(IS_ANDROID)
  if (!base::android::ApplicationStatusListener::HasVisibleActivities()) {
    return true;
  }
  BrowserWindowInterface* browser = GetBrowserWindow();
  ui::BaseWindow* window = browser ? browser->GetWindow() : nullptr;
  if (!window) {
    return true;
  }
  TabListInterface* tab_list = TabListInterface::From(browser);
  if (!tab_list) {
    return true;
  }
  auto* tab_model = static_cast<TabModel*>(tab_list);
  if (!tab_model->IsActiveModel() ||
      (tab_model->IsSessionRestoreInProgress() && !tab_model->GetActiveTab())) {
    return true;
  }
  return !IsWindowVisible(window->GetNativeWindow());
#else
  return false;
#endif
}

bool GlicExperimentalTriggeringCoordinator::HasOrCanOpenBrowserWindow() const {
#if BUILDFLAG(IS_ANDROID)
  if (base::android::device_info::is_desktop()) {
    return GetBrowserWindow() != nullptr && !IsChromeInBackground();
  }
#endif
  if (GetBrowserWindow() != nullptr) {
    return true;
  }
#if BUILDFLAG(IS_ANDROID)
  return base::FeatureList::IsEnabled(features::kGlicBackgroundTriggering) &&
         actor::ActorKeyedService::Get(profile_) != nullptr;
#else
  return base::FeatureList::IsEnabled(
      features::kGlicExperimentalTriggeringOpenWindowIfNone);
#endif
}

bool GlicExperimentalTriggeringCoordinator::CanShowOptInUi() const {
#if BUILDFLAG(IS_ANDROID)
  if (IsChromeInBackground()) {
    return false;
  }
#endif
  if (tabs::TabInterface* active_tab = GetActiveTab();
      active_tab && active_tab->GetContents() != nullptr) {
    return true;
  }
  if (base::FeatureList::IsEnabled(
          features::kGlicExperimentalTriggeringOptInTabFocus)) {
#if BUILDFLAG(IS_ANDROID)
    return GetBrowserWindow() != nullptr;
#else
    return HasOrCanOpenBrowserWindow();
#endif
  }
  return false;
}

void GlicExperimentalTriggeringCoordinator::OnProtoMessage(
    const std::string& context_id,
    const components_sharing_message::GlicExperimentalTriggering& proto,
    ScopedIncomingMessageResultLogger result_logger,
    GlicExperimentalTriggeringUpdateCallback update_callback,
    GlicExperimentalTriggeringResponseCallback response_callback) {
  actor::ActorKeyedService* actor_service = actor_service_.get();
  LogGlicExperimentalTriggeringProto(
      actor_service, "GlicExperimentalTriggering", context_id, proto);

  GlicKeyedService* glic_service =
      GlicKeyedServiceFactory::GetGlicKeyedService(profile_, /*create=*/false);
  std::optional<int> local_version =
      glic_service ? glic_service->enabling().GetExperimentalTriggeringVersion()
                   : std::nullopt;
  const bool version_too_new =
      proto.has_glic_experimental_triggering_version() &&
      proto.glic_experimental_triggering_version() >
          local_version.value_or(
              GlicEnabling::kExperimentalTriggeringProtocolVersion);
  if (!local_version.has_value() || version_too_new) {
    std::map<std::string, std::string> metadata;
    if (!local_version.has_value() && glic_service && !version_too_new) {
      metadata = BuildUnavailableTriggeringMetadata(glic_service->enabling());
    }
    RejectBeforeHandler(context_id, proto, result_logger,
                        GlicExperimentalTriggeringIncomingMessageResult::
                            kVersionMismatchOrUnavailable,
                        "Rejected: version mismatch or unavailable.",
                        std::move(response_callback), std::move(metadata));
    return;
  }

  const bool has_valid_request =
      proto.has_request() &&
      proto.request().payload_case() !=
          components_sharing_message::GlicExperimentalTriggering::
              ExperimentalTriggeringRequest::PAYLOAD_NOT_SET;
  if (!has_valid_request && !proto.has_task_metadata_updated()) {
    RejectBeforeHandler(
        context_id, proto, result_logger,
        GlicExperimentalTriggeringIncomingMessageResult::kMissingPayload,
        "Received GlicExperimentalTriggering message with no request "
        "payload.",
        std::move(response_callback));
    return;
  }

  if (!HasUpdatesHandler(context_id) &&
      !pending_messages_.contains(context_id)) {
    GlicMetricReporter reporter(profile_);
    MaybeRecordInitialSharingMessageDeliveryLatency(reporter, proto);
  }

#if BUILDFLAG(IS_ANDROID)
  const bool is_background_triggering =
      base::FeatureList::IsEnabled(features::kGlicBackgroundTriggering);
  if (is_background_triggering) {
    if (proto.has_request() && proto.request().has_stop_actuation_request()) {
      if (actor_service) {
        actor_service->RemovePendingTask(context_id);
      }
      FailPendingMessages(
          context_id, TakePendingMessages(context_id),
          GlicExperimentalTriggeringIncomingMessageResult::kNoBrowserWindow,
          "Glic.ExperimentalTriggering.Android.BackgroundSetupLatency."
          "Cancelled",
          "Message cancelled by stop actuation request.");
    } else if (auto it = pending_messages_.find(context_id);
               it != pending_messages_.end()) {
      it->second.emplace_back(proto, std::move(result_logger),
                              std::move(update_callback),
                              std::move(response_callback));
      return;
    }
  }
  if (proto.has_request() && proto.request().has_trigger_actuation_request() &&
      !HasUpdatesHandler(context_id) &&
      glic_service->enabling().GetExperimentalTriggeringState() ==
          syncer::DeviceInfo::GlicExperimentalTriggeringState::kReady) {
    if (base::android::device_info::is_desktop() && IsChromeInBackground()) {
      // Only new triggers are blocked here; background continuations stay on
      // the existing tab via offscreen rendering rather than a hidden tab.
      RejectBeforeHandler(
          context_id, proto, result_logger,
          GlicExperimentalTriggeringIncomingMessageResult::kNoBrowserWindow,
          "Background actuation is unsupported on desktop.",
          std::move(response_callback),
          BuildChromeErrorMetadata(kErrorCodeEtNoBrowserWindow));
      return;
    }
    if (is_background_triggering && actor_service) {
      if (!actor_service_observation_.IsObserving()) {
        actor_service_observation_.Observe(actor_service);
      }
      pending_messages_[context_id].emplace_back(
          proto, std::move(result_logger), std::move(update_callback),
          std::move(response_callback));
      actor_service->AddPendingTask(context_id);
      return;
    }
  }
#endif  // BUILDFLAG(IS_ANDROID)

  std::move(response_callback)
      .Run(ProcessValidatedProtoMessage(
          context_id, proto, std::move(result_logger),
          std::move(update_callback), /*prepared_tab=*/nullptr));
}

std::optional<ExperimentalTriggeringResponse>
GlicExperimentalTriggeringCoordinator::ProcessValidatedProtoMessage(
    const std::string& context_id,
    const components_sharing_message::GlicExperimentalTriggering& proto,
    ScopedIncomingMessageResultLogger result_logger,
    GlicExperimentalTriggeringUpdateCallback update_callback,
    tabs::TabInterface* prepared_tab) {
  ExperimentalTriggeringRequest domain_request = ProtoToRequest(proto);
  domain_request.context_id = context_id;

  return OnRequest(context_id, domain_request, std::move(result_logger),
                   std::move(update_callback), prepared_tab);
}

void GlicExperimentalTriggeringCoordinator::OnBackgroundTabPrepared(
    tabs::TabInterface* tab,
    const std::string& context_id) {
  std::vector<PendingMessageData> messages = TakePendingMessages(context_id);
  base::WeakPtr<GlicExperimentalTriggeringCoordinator> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  base::WeakPtr<tabs::TabInterface> weak_tab =
      tab ? tab->GetWeakPtr() : nullptr;
  for (PendingMessageData& message_data : messages) {
    if (!weak_this) {
      return;
    }
    // Justification: Experimental triggering background setup latency is
    // profile-scoped and recorded outside a GlicInstance session.
    base::UmaHistogramMediumTimes(
        "Glic.ExperimentalTriggering.Android.BackgroundSetupLatency.Success",
        base::TimeTicks::Now() - message_data.queued_time);
    const bool is_trigger =
        message_data.proto.has_request() &&
        message_data.proto.request().has_trigger_actuation_request();
    std::move(message_data.response_callback)
        .Run(ProcessValidatedProtoMessage(
            context_id, message_data.proto,
            std::move(message_data.result_logger),
            std::move(message_data.update_callback),
            is_trigger ? weak_tab.get() : nullptr));
  }
}

void GlicExperimentalTriggeringCoordinator::OnBackgroundSetupFailed(
    const std::string& context_id) {
  std::vector<PendingMessageData> messages = TakePendingMessages(context_id);
  if (messages.empty()) {
    return;
  }
  if (actor_service_) {
    actor_service_->RemovePendingTask(context_id);
  }
  FailPendingMessages(
      context_id, std::move(messages),
      GlicExperimentalTriggeringIncomingMessageResult::kNoBrowserWindow,
      "Glic.ExperimentalTriggering.Android.BackgroundSetupLatency.Failed",
      "Background setup failed.");
}

std::vector<GlicExperimentalTriggeringCoordinator::PendingMessageData>
GlicExperimentalTriggeringCoordinator::TakePendingMessages(
    const std::string& context_id) {
  auto it = pending_messages_.find(context_id);
  if (it == pending_messages_.end()) {
    return {};
  }
  std::vector<PendingMessageData> messages = std::move(it->second);
  pending_messages_.erase(it);
  if (pending_messages_.empty()) {
    actor_service_observation_.Reset();
  }
  return messages;
}

void GlicExperimentalTriggeringCoordinator::FailPendingMessages(
    const std::string& context_id,
    std::vector<PendingMessageData> messages,
    GlicExperimentalTriggeringIncomingMessageResult result,
    std::string_view latency_histogram_name,
    const std::string& error_message) {
  for (PendingMessageData& message_data : messages) {
    // Justification: Experimental triggering background setup latency is
    // profile-scoped and recorded outside a GlicInstance session.
    base::UmaHistogramMediumTimes(
        latency_histogram_name,
        base::TimeTicks::Now() - message_data.queued_time);
    RejectProtoMessage(context_id, message_data.proto,
                       message_data.result_logger, result, error_message,
                       std::move(message_data.response_callback));
  }
}

void GlicExperimentalTriggeringCoordinator::CancelAllPendingMessages() {
  if (pending_messages_.empty()) {
    return;
  }
  actor::ActorKeyedService* actor_service = actor_service_.get();
  std::map<std::string, std::vector<PendingMessageData>, std::less<>>
      pending_messages = std::move(pending_messages_);
  pending_messages_.clear();
  actor_service_observation_.Reset();
  for (auto& [context_id, messages] : pending_messages) {
    if (actor_service) {
      actor_service->RemovePendingTask(context_id);
    }
    FailPendingMessages(
        context_id, std::move(messages),
        GlicExperimentalTriggeringIncomingMessageResult::
            kCoordinatorUnavailable,
        "Glic.ExperimentalTriggering.Android.BackgroundSetupLatency.Shutdown",
        "Message cancelled: Coordinator being destroyed.");
  }
}

void GlicExperimentalTriggeringCoordinator::
    EnsureLockedFullscreenSubscription() {
  if (locked_fullscreen_subscription_) {
    return;
  }
  GlicKeyedService* glic_service =
      GlicKeyedServiceFactory::GetGlicKeyedService(profile_, /*create=*/false);
  if (!glic_service) {
    return;
  }
  locked_fullscreen_subscription_ =
      glic_service->AddCloseAllForLockedFullscreenCallback(base::BindRepeating(
          &GlicExperimentalTriggeringCoordinator::OnLockedFullscreenEntered,
          weak_ptr_factory_.GetWeakPtr()));
}

void GlicExperimentalTriggeringCoordinator::OnLockedFullscreenEntered() {
  // `pending_messages_` is only populated on Android for background tab setup,
  // whereas locked fullscreen is ChromeOS-only.
  std::vector<base::WeakPtr<ExperimentalTriggeringUpdatesHandler>> handlers;
  handlers.reserve(context_id_to_updates_handler_map_.size());
  for (auto& [context_id, handler] : context_id_to_updates_handler_map_) {
    handlers.push_back(handler->GetWeakPtr());
  }
  for (const auto& handler : handlers) {
    if (handler) {
      handler->CancelForLockedFullscreen();
    }
  }
}

std::optional<ExperimentalTriggeringResponse>
GlicExperimentalTriggeringCoordinator::OnRequest(
    const std::string& context_id,
    const ExperimentalTriggeringRequest& request,
    ScopedIncomingMessageResultLogger result_logger,
    GlicExperimentalTriggeringUpdateCallback update_callback,
    tabs::TabInterface* prepared_tab) {
  EnsureLockedFullscreenSubscription();

  ExperimentalTriggeringUpdatesHandler* handler = nullptr;
  if (auto it = context_id_to_updates_handler_map_.find(context_id);
      it != context_id_to_updates_handler_map_.end()) {
    handler = it->second.get();
  } else {
    handler =
        context_id_to_updates_handler_map_
            .emplace(context_id,
                     std::make_unique<ExperimentalTriggeringUpdatesHandler>(
                         profile_, context_id,
                         InvokeWithAutoSubmitPasskeyProvider::GetPassKey(),
                         InvokeErrorDiagnosticsPasskeyProvider::GetPassKey(),
                         weak_ptr_factory_.GetWeakPtr()))
            .first->second.get();
  }

  CHECK(handler);

  // The handler may be gone after OnRequest(), for example if an answer that
  // deletes it ever arrives synchronously, so don't keep a raw pointer.
  base::WeakPtr<ExperimentalTriggeringUpdatesHandler> weak_handler =
      handler->GetWeakPtr();
  std::optional<ExperimentalTriggeringResponse> response =
      handler->OnRequest(request, std::move(result_logger),
                         std::move(update_callback), prepared_tab);
  // Decide after the request, from the handler's state: a request that started
  // async work keeps the handler alive. A terminal reply ends the task for the
  // server too, so the handler goes even if a Glic instance is still open.
  const bool is_terminal = response.has_value() &&
                           response->task_update.has_value() &&
                           response->task_update->IsTerminal();
  if (weak_handler && (is_terminal || !weak_handler->HasLiveWork())) {
    OnUpdatesHandlerCleanup(context_id);
  }
  return response;
}

std::optional<int>
GlicExperimentalTriggeringCoordinator::GetExperimentalTriggeringVersion()
    const {
  GlicKeyedService* glic_service =
      GlicKeyedServiceFactory::GetGlicKeyedService(profile_, /*create=*/false);
  return glic_service
             ? glic_service->enabling().GetExperimentalTriggeringVersion()
             : std::nullopt;
}

DeviceCapabilities
GlicExperimentalTriggeringCoordinator::GetDeviceCapabilities() const {
  DeviceCapabilities capabilities;
  GlicKeyedService* glic_service =
      GlicKeyedServiceFactory::GetGlicKeyedService(profile_, /*create=*/false);
  if (!glic_service) {
    capabilities.state = DeviceCapabilities::State::kNotEligible;
    capabilities.browser_window_available = false;
    capabilities.can_show_opt_in_ui = false;
    return capabilities;
  }

  switch (glic_service->enabling().GetExperimentalTriggeringState()) {
    case syncer::DeviceInfo::GlicExperimentalTriggeringState::kUnavailable:
      capabilities.state = DeviceCapabilities::State::kNotEligible;
      break;
    case syncer::DeviceInfo::GlicExperimentalTriggeringState::kNeedsOptIn:
      capabilities.state = DeviceCapabilities::State::kNeedsOptIn;
      break;
    case syncer::DeviceInfo::GlicExperimentalTriggeringState::kReady:
      capabilities.state = DeviceCapabilities::State::kReady;
      break;
  }
  capabilities.capabilities = glic_service->enabling()
                                  .GetExperimentalTriggeringCapabilities()
                                  .extract();
  const bool is_locked_fullscreen = IsAnyBrowserLockedFullscreen();
  capabilities.browser_window_available =
      !is_locked_fullscreen && HasOrCanOpenBrowserWindow();
  capabilities.can_show_opt_in_ui = !is_locked_fullscreen && CanShowOptInUi();
  return capabilities;
}

void GlicExperimentalTriggeringCoordinator::RejectBeforeHandler(
    const std::string& context_id,
    const components_sharing_message::GlicExperimentalTriggering& proto,
    ScopedIncomingMessageResultLogger& result_logger,
    GlicExperimentalTriggeringIncomingMessageResult result,
    const std::string& error_message,
    GlicExperimentalTriggeringResponseCallback response_callback,
    std::map<std::string, std::string> task_update_metadata) {
  // On Android, a Trigger can wait in `pending_messages_` while a background
  // tab is prepared, before any handler exists. This FAILED ends the task for
  // the server, so the queued messages must not start it later.
  if (pending_messages_.contains(context_id)) {
    if (actor_service_) {
      actor_service_->RemovePendingTask(context_id);
    }
    FailPendingMessages(
        context_id, TakePendingMessages(context_id), result,
        "Glic.ExperimentalTriggering.Android.BackgroundSetupLatency.Cancelled",
        error_message);
  }

  auto it = context_id_to_updates_handler_map_.find(context_id);
  if (it == context_id_to_updates_handler_map_.end()) {
    // No session, so this is the first reply on `context_id`.
    RejectProtoMessage(context_id, proto, result_logger, result, error_message,
                       std::move(response_callback),
                       std::move(task_update_metadata));
    return;
  }
  std::optional<TaskMetadata> request_metadata = ProtoToTaskMetadata(proto);
  ExperimentalTriggeringResponse response = it->second->RejectAndEndSession(
      result_logger, result, error_message,
      request_metadata.has_value() ? &*request_metadata : nullptr,
      std::move(task_update_metadata));
  OnUpdatesHandlerCleanup(context_id);
  std::move(response_callback).Run(std::move(response));
}

void GlicExperimentalTriggeringCoordinator::OnUpdatesHandlerCleanup(
    const std::string& context_id) {
  if (actor_service_) {
    actor_service_->RemovePendingTask(context_id);
  }
  auto it = context_id_to_updates_handler_map_.find(context_id);
  if (it != context_id_to_updates_handler_map_.end()) {
    it->second->SetDeletionPath(
        ExperimentalTriggeringUpdatesHandler::DeletionPath::kCleanup);
    context_id_to_updates_handler_map_.erase(it);
  }
}

}  // namespace glic
