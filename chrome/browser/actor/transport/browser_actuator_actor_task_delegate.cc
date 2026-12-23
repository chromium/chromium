// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/transport/browser_actuator_actor_task_delegate.h"

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check_deref.h"
#include "base/containers/flat_map.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actuation_flow_logger.h"
#include "chrome/browser/actor/transport/actuation_yield_coordinator.h"
#include "chrome/browser/actor/transport/credential_selection_payload.h"
#include "chrome/browser/actor/transport/credential_selection_yield_handler.h"
#include "chrome/browser/actor/transport/navigation_confirmation_yield_handler.h"
#include "chrome/browser/actor/transport/tab_context_item_uploader.h"
#include "chrome/browser/actor/transport/user_confirmation_yield_handler.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/actor_webui.mojom.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/core/journal_details_builder.h"
#include "components/actor/core/task_id.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "components/autofill/core/browser/integrators/actor/actor_form_filling_types.h"
#include "components/password_manager/core/browser/actor_login/actor_login_types.h"
#include "components/tabs/public/tab_interface.h"
#include "ui/gfx/image/image.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace actor {

namespace {

std::string_view UnsupportedTransportDialogRequestName(
    UnsupportedTransportDialogRequest request) {
  switch (request) {
    case UnsupportedTransportDialogRequest::kCredentialSelection:
      return "CredentialSelection";
    case UnsupportedTransportDialogRequest::kUserConfirmation:
      return "UserConfirmation";
    case UnsupportedTransportDialogRequest::kAutofillSuggestions:
      return "AutofillSuggestions";
    case UnsupportedTransportDialogRequest::kGmailOtpOptIn:
      return "GmailOtpOptIn";
    case UnsupportedTransportDialogRequest::kGmailOtpConfirmation:
      return "GmailOtpConfirmation";
  }
  NOTREACHED();
}

}  // namespace

BrowserActuatorActorTaskDelegate::BrowserActuatorActorTaskDelegate(
    ActorKeyedService* actor_service,
    ActuationYieldCoordinator* yield_coordinator,
    TabContextItemUploader* tab_context_item_uploader)
    : actor_service_(&CHECK_DEREF(actor_service)),
      yield_coordinator_(&CHECK_DEREF(yield_coordinator)),
      tab_context_item_uploader_(tab_context_item_uploader) {}

BrowserActuatorActorTaskDelegate::~BrowserActuatorActorTaskDelegate() = default;

base::WeakPtr<ActorTaskDelegate>
BrowserActuatorActorTaskDelegate::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

void BrowserActuatorActorTaskDelegate::OnTabAddedToTask(
    TaskId task_id,
    const tabs::TabInterface::Handle& tab_handle) {}

void BrowserActuatorActorTaskDelegate::OnTaskTabsVisibilityChanged(
    TaskId task_id,
    bool has_visible_tab) {}

void BrowserActuatorActorTaskDelegate::RequestToShowCredentialSelectionDialog(
    TaskId task_id,
    const base::flat_map<std::string, gfx::Image>& icons,
    const std::vector<actor_login::Credential>& credentials,
    CredentialSelectedCallback callback) {
  if (!tab_context_item_uploader_ ||
      !base::FeatureList::IsEnabled(kActorTransportCredentialSelectionYield) ||
      !TabContextItemUploader::IsFeatureEnabled()) {
    FailTaskForUnsupportedRequest(
        task_id, UnsupportedTransportDialogRequest::kCredentialSelection,
        base::BindOnce(
            std::move(callback),
            CredentialSelectionYieldHandler::MakeDeclineResponse(task_id)));
    return;
  }

  std::optional<uint64_t> generation =
      yield_coordinator_->GetActiveActGeneration(task_id);
  if (!generation.has_value()) {
    PostDeclineCredentialSelection(task_id, std::move(callback));
    return;
  }

  // Build, serialize, and size-check the picker before creating a TabContext
  // container so invalid, unserializable, or oversized payloads never leak an
  // empty container.
  static constexpr base::TimeDelta kTrustedVaultCredentialSelectionTtl =
      base::Hours(24);
  std::optional<CredentialSelectionPayload> payload =
      BuildCredentialSelectionPayload(
          credentials, icons,
          base::Time::Now() + kTrustedVaultCredentialSelectionTtl);
  const size_t max_payload_bytes = TabContextItemUploader::GetMaxPayloadBytes();
  std::string serialized_payload;
  if (!payload.has_value() ||
      !payload->picker.SerializeToString(&serialized_payload) ||
      serialized_payload.empty() ||
      serialized_payload.size() > max_payload_bytes) {
    PostDeclineCredentialSelection(task_id, std::move(callback));
    return;
  }

  base::expected<TabContextItemUploader::Container, TabContextUploadError>
      container = tab_context_item_uploader_->CreateContainer();
  if (!container.has_value()) {
    PostDeclineCredentialSelection(task_id, std::move(callback));
    return;
  }

  if (container->is_ephemeral()) {
    // Conservative TTL when TabContext falls back to an ephemeral server-minted
    // key; see b/594878715 for surfacing the server's actual expiry.
    static constexpr base::TimeDelta kEphemeralCredentialSelectionTtl =
        base::Minutes(30);
    if (!SetCredentialSelectionPayloadExpireTime(
            *payload, base::Time::Now() + kEphemeralCredentialSelectionTtl) ||
        !payload->picker.SerializeToString(&serialized_payload) ||
        serialized_payload.empty() ||
        serialized_payload.size() > max_payload_bytes) {
      PostDeclineCredentialSelection(task_id, std::move(callback));
      return;
    }
  }

  tab_context_item_uploader_->Upload(
      *container, std::move(serialized_payload),
      base::BindOnce(&BrowserActuatorActorTaskDelegate::
                         OnCredentialSelectionPayloadUploaded,
                     weak_ptr_factory_.GetWeakPtr(), task_id, *generation,
                     payload->expire_time, std::move(payload->choice_map),
                     std::move(callback)));
}

void BrowserActuatorActorTaskDelegate::RequestToShowUserConfirmationDialog(
    TaskId task_id,
    const url::Origin& navigation_origin,
    bool for_blocklisted_origin,
    UserConfirmationDialogCallback callback) {
  if (!base::FeatureList::IsEnabled(kActorTransportUserConfirmationYield)) {
    // Respond with an error rather than a denied permission: the task isn't
    // always cancelled by the time the response runs, and an error isn't
    // recorded as a user decision in `Actor.NavigationGating` metrics.
    FailTaskForUnsupportedRequest(
        task_id, UnsupportedTransportDialogRequest::kUserConfirmation,
        base::BindOnce(
            std::move(callback),
            UserConfirmationYieldHandler::MakeNoSubscriberResponse()));
    return;
  }

  if (!for_blocklisted_origin) {
    PostNoSubscriberUserConfirmation(task_id, "non_sensitive_origin",
                                     std::move(callback));
    return;
  }

  if (navigation_origin.opaque()) {
    PostNoSubscriberUserConfirmation(task_id, "opaque_origin",
                                     std::move(callback));
    return;
  }

  std::optional<uint64_t> generation =
      yield_coordinator_->GetActiveActGeneration(task_id);
  if (!generation.has_value()) {
    PostNoSubscriberUserConfirmation(task_id, "no_active_act",
                                     std::move(callback));
    return;
  }

  ActorTask* task = actor_service_->GetTask(task_id);
  if (!task || task->GetState() != ActorTask::State::kActing) {
    PostNoSubscriberUserConfirmation(task_id,
                                     !task ? "missing_task" : "task_not_acting",
                                     std::move(callback));
    return;
  }

  auto split_cb = base::SplitOnceCallback(std::move(callback));
  base::WeakPtr<BrowserActuatorActorTaskDelegate> weak_self =
      weak_ptr_factory_.GetWeakPtr();
  // Construct `handler` before `task->Interrupt()` and `fallback_cb` so
  // reverse destruction drops `fallback_cb` first and
  // `~UserConfirmationYieldHandler()` drops the last callback reference before
  // uninterrupting `task` if a re-entrant observer destroys `this`.
  auto handler = std::make_unique<UserConfirmationYieldHandler>(
      task->GetWeakPtr(), std::move(split_cb.first));
  UserConfirmationDialogCallback fallback_cb = std::move(split_cb.second);
  task->Interrupt(
      /*retain_user_control=*/false,
      ActorTask::InterruptReason::kWaitingUserNavigationConfirmation);
  if (!weak_self) {
    return;
  }
  ActorTask* post_task = actor_service_->GetTask(task_id);
  if (!post_task || post_task->GetState() != ActorTask::State::kWaitingOnUser ||
      post_task->GetInterruptReason() !=
          ActorTask::InterruptReason::kWaitingUserNavigationConfirmation ||
      yield_coordinator_->GetActiveActGeneration(task_id) != generation) {
    PostNoSubscriberUserConfirmation(task_id, "post_interrupt_mismatch",
                                     std::move(handler));
    return;
  }

  proto::UserYield user_yield;
  user_yield.mutable_user_confirmation()
      ->mutable_sensitive_site()
      ->set_navigation_origin(navigation_origin.Serialize());

  static constexpr base::TimeDelta kUserConfirmationYieldTtl = base::Hours(24);
  if (!yield_coordinator_->BeginYield(
          task_id, *generation, std::move(user_yield),
          base::Time::Now() + kUserConfirmationYieldTtl, std::move(handler))) {
    PostNoSubscriberUserConfirmation(task_id, "begin_yield_failed",
                                     std::move(fallback_cb));
  }
}

void BrowserActuatorActorTaskDelegate::RequestToConfirmNavigation(
    TaskId task_id,
    const url::Origin& navigation_origin,
    NavigationConfirmationCallback callback) {
  if (!base::FeatureList::IsEnabled(
          kActorTransportNavigationConfirmationYield)) {
    // Until navigation confirmation yields are enabled, auto-approve without
    // stopping the task so navigations can complete. The response is posted so
    // the requesting tool is never re-entered.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            std::move(callback),
            webui::mojom::NavigationConfirmationResponse::New(
                webui::mojom::ConfirmationRequestResult::NewPermissionGranted(
                    true))));
    return;
  }

  if (navigation_origin.opaque()) {
    PostFailNavigationConfirmation(std::move(callback));
    return;
  }

  std::optional<uint64_t> generation =
      yield_coordinator_->GetActiveActGeneration(task_id);
  if (!generation.has_value()) {
    PostFailNavigationConfirmation(std::move(callback));
    return;
  }

  ActorTask* task = actor_service_->GetTask(task_id);
  if (!task || task->GetState() != ActorTask::State::kActing) {
    PostFailNavigationConfirmation(std::move(callback));
    return;
  }

  proto::AgentYield agent_yield;
  agent_yield.mutable_navigation_confirmation()->set_navigation_origin(
      navigation_origin.Serialize());

  // Agent-resolved yields do not wait on user think time and use a bounded TTL
  // rather than 24 hours.
  static constexpr base::TimeDelta kNavigationConfirmationYieldTtl =
      base::Seconds(60);
  auto [handler_cb, fallback_cb] = base::SplitOnceCallback(std::move(callback));
  auto handler = std::make_unique<NavigationConfirmationYieldHandler>(
      std::move(handler_cb));
  if (!yield_coordinator_->BeginYield(
          task_id, *generation, std::move(agent_yield),
          base::Time::Now() + kNavigationConfirmationYieldTtl,
          std::move(handler))) {
    PostFailNavigationConfirmation(std::move(fallback_cb));
  }
}

void BrowserActuatorActorTaskDelegate::RequestToShowAutofillSuggestionsDialog(
    TaskId task_id,
    std::vector<autofill::ActorFormFillingRequest> requests,
    base::WeakPtr<AutofillSelectionDialogEventHandler> event_handler,
    AutofillSuggestionSelectedCallback callback) {
  // TODO(crbug.com/591851968): Forward autofill suggestions request over
  // transport instead of failing the task.
  FailTaskForUnsupportedRequest(
      task_id, UnsupportedTransportDialogRequest::kAutofillSuggestions,
      base::BindOnce(
          std::move(callback),
          webui::mojom::SelectAutofillSuggestionsDialogResponse::New(
              task_id.value(),
              webui::mojom::SelectAutofillSuggestionsDialogResult::
                  NewErrorReason(
                      webui::mojom::SelectAutofillSuggestionsDialogErrorReason::
                          kDialogPromiseNoSubscriber))));
}

void BrowserActuatorActorTaskDelegate::RequestToShowGmailOtpOptInDialog(
    TaskId task_id,
    GmailOtpOptInCallback callback) {
  // TODO(crbug.com/591851224): Forward Gmail OTP opt-in request over transport
  // instead of failing the task.
  FailTaskForUnsupportedRequest(
      task_id, UnsupportedTransportDialogRequest::kGmailOtpOptIn,
      base::BindOnce(
          std::move(callback),
          webui::mojom::GmailOtpOptInResult::NewErrorReason(
              webui::mojom::GmailOtpErrorReason::kRequestPromiseNoSubscriber)));
}

void BrowserActuatorActorTaskDelegate::RequestToShowGmailOtpConfirmationDialog(
    TaskId task_id,
    const std::string& verification_code,
    const std::string& sender_address,
    GmailOtpConfirmationCallback callback) {
  // TODO(crbug.com/591850809): Forward Gmail OTP confirmation request over
  // transport instead of failing the task.
  FailTaskForUnsupportedRequest(
      task_id, UnsupportedTransportDialogRequest::kGmailOtpConfirmation,
      base::BindOnce(
          std::move(callback),
          webui::mojom::GmailOtpConfirmationResult::NewErrorReason(
              webui::mojom::GmailOtpErrorReason::kRequestPromiseNoSubscriber)));
}

void BrowserActuatorActorTaskDelegate::DidToolValidation(
    TaskId task_id,
    const ToolRequest& request,
    ToolValidationCallback callback) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback), MakeOkResult()));
}

bool BrowserActuatorActorTaskDelegate::CanObserveActorSurface(
    TaskId task_id,
    ActorSurfaceHandle actor_surface_handle) const {
  const ActorTask* task = actor_service_->GetTask(task_id);
  return task && task->HasActorSurface(actor_surface_handle);
}

void BrowserActuatorActorTaskDelegate::FailTaskForUnsupportedRequest(
    TaskId task_id,
    UnsupportedTransportDialogRequest request,
    base::OnceClosure respond) {
  // Record which request failed the task: `kChromeFailure` alone doesn't say
  // why. The journal shows in chrome://actor-internals, and the histogram shows
  // which requests to support over transport first.
  actor_service_->GetJournal().Log(
      GURL(), task_id, "FailTaskForUnsupportedRequest",
      JournalDetailsBuilder()
          .Add("request", UnsupportedTransportDialogRequestName(request))
          .AddError("Request not supported over transport")
          .Build());
  base::UmaHistogramEnumeration("Actor.Transport.UnsupportedDialogRequest",
                                request);
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&BrowserActuatorActorTaskDelegate::StopTaskAndRespond,
                     weak_ptr_factory_.GetWeakPtr(), task_id,
                     std::move(respond)));
}

void BrowserActuatorActorTaskDelegate::StopTaskAndRespond(
    TaskId task_id,
    base::OnceClosure respond) {
  // Stage the failure for the flow log before stopping, while the task still
  // exists.
  if (ActorTask* task = actor_service_->GetTask(task_id);
      task && task->flow_logger() && !task->flow_logger()->pending_failure()) {
    task->flow_logger()->SetPendingFailure(ActuationFlowLogger::FailureDetails{
        .reason = ActuationFlowLogger::ActuationTurnMetadata::
            PERFORM_ACTIONS_FAILED});
  }
  // Stop first: this cancels the requesting tool, so the decline response
  // below reaches no one and is not recorded as a user or server decision.
  // Still run it so the callback contract holds. Stopping the task may destroy
  // `this`, so nothing below uses it.
  actor_service_->StopTask(task_id, ActorTask::StoppedReason::kChromeFailure);
  std::move(respond).Run();
}

void BrowserActuatorActorTaskDelegate::PostDeclineCredentialSelection(
    TaskId task_id,
    CredentialSelectedCallback callback) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          &BrowserActuatorActorTaskDelegate::DeliverDeclineCredentialSelection,
          weak_ptr_factory_.GetWeakPtr(), task_id, std::move(callback)));
}

void BrowserActuatorActorTaskDelegate::DeliverDeclineCredentialSelection(
    TaskId task_id,
    CredentialSelectedCallback callback) {
  std::move(callback).Run(
      CredentialSelectionYieldHandler::MakeDeclineResponse(task_id));
}

void BrowserActuatorActorTaskDelegate::PostNoSubscriberUserConfirmation(
    TaskId task_id,
    std::string_view reason,
    UserConfirmationDialogCallback callback) {
  PostNoSubscriberUserConfirmation(
      task_id, reason,
      std::make_unique<UserConfirmationYieldHandler>(/*task=*/nullptr,
                                                     std::move(callback)));
}

void BrowserActuatorActorTaskDelegate::PostNoSubscriberUserConfirmation(
    TaskId task_id,
    std::string_view reason,
    std::unique_ptr<UserConfirmationYieldHandler> handler) {
  actor_service_->GetJournal().Log(
      GURL(), task_id, "PostNoSubscriberUserConfirmation",
      JournalDetailsBuilder().Add("reason", reason).Build());
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&BrowserActuatorActorTaskDelegate::
                         DeliverNoSubscriberUserConfirmation,
                     weak_ptr_factory_.GetWeakPtr(), std::move(handler)));
}

void BrowserActuatorActorTaskDelegate::DeliverNoSubscriberUserConfirmation(
    std::unique_ptr<UserConfirmationYieldHandler> handler) {
  handler->FailWithNoSubscriber();
}

void BrowserActuatorActorTaskDelegate::PostFailNavigationConfirmation(
    NavigationConfirmationCallback callback) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          &BrowserActuatorActorTaskDelegate::DeliverFailNavigationConfirmation,
          weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

void BrowserActuatorActorTaskDelegate::DeliverFailNavigationConfirmation(
    NavigationConfirmationCallback callback) {
  std::move(callback).Run(
      NavigationConfirmationYieldHandler::MakeNoSubscriberResponse());
}

void BrowserActuatorActorTaskDelegate::OnCredentialSelectionPayloadUploaded(
    TaskId task_id,
    uint64_t generation,
    base::Time expire_time,
    base::flat_map<std::string, CredentialSelectionChoice> choice_map,
    CredentialSelectedCallback callback,
    base::expected<proto::TabContextItemRef, TabContextUploadError>
        upload_result) {
  if (callback.IsCancelled()) {
    return;
  }

  if (!upload_result.has_value()) {
    std::move(callback).Run(
        CredentialSelectionYieldHandler::MakeDeclineResponse(task_id));
    return;
  }

  auto [handler_cb, fallback_cb] = base::SplitOnceCallback(std::move(callback));
  proto::UserYield user_yield;
  *user_yield.mutable_credential_selection()->mutable_tab_context_item() =
      std::move(*upload_result);
  auto handler = std::make_unique<CredentialSelectionYieldHandler>(
      task_id, std::move(choice_map), std::move(handler_cb));

  if (!yield_coordinator_->BeginYield(task_id, generation,
                                      std::move(user_yield), expire_time,
                                      std::move(handler))) {
    std::move(fallback_cb)
        .Run(CredentialSelectionYieldHandler::MakeDeclineResponse(task_id));
  }
}

}  // namespace actor
