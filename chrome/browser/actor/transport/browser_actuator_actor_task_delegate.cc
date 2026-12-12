// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/transport/browser_actuator_actor_task_delegate.h"

#include <string>
#include <utility>
#include <vector>

#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/actor_webui.mojom.h"
#include "components/actor/core/task_id.h"
#include "components/autofill/core/browser/integrators/actor/actor_form_filling_types.h"
#include "components/password_manager/core/browser/actor_login/actor_login_types.h"
#include "components/tabs/public/tab_interface.h"
#include "ui/gfx/image/image.h"
#include "url/origin.h"

namespace actor {

BrowserActuatorActorTaskDelegate::BrowserActuatorActorTaskDelegate(
    ActorKeyedService* actor_service)
    : actor_service_(&CHECK_DEREF(actor_service)) {}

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
  // TODO(crbug.com/591850687): Forward credential selection request over
  // transport instead of failing the task.
  auto response = webui::mojom::SelectCredentialDialogResponse::New();
  response->task_id = task_id.value();
  FailTaskForUnsupportedRequest(
      task_id, base::BindOnce(std::move(callback), std::move(response)));
}

void BrowserActuatorActorTaskDelegate::RequestToShowUserConfirmationDialog(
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

void BrowserActuatorActorTaskDelegate::RequestToConfirmNavigation(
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

void BrowserActuatorActorTaskDelegate::RequestToShowAutofillSuggestionsDialog(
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

void BrowserActuatorActorTaskDelegate::RequestToShowGmailOtpOptInDialog(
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

void BrowserActuatorActorTaskDelegate::RequestToShowGmailOtpConfirmationDialog(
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

void BrowserActuatorActorTaskDelegate::DidToolValidation(
    TaskId task_id,
    const ToolRequest& request,
    ToolValidationCallback callback) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback), MakeOkResult()));
}

void BrowserActuatorActorTaskDelegate::FailTaskForUnsupportedRequest(
    TaskId task_id,
    base::OnceClosure respond) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&BrowserActuatorActorTaskDelegate::RespondAndStopTask,
                     weak_ptr_factory_.GetWeakPtr(), task_id,
                     std::move(respond)));
}

void BrowserActuatorActorTaskDelegate::RespondAndStopTask(
    TaskId task_id,
    base::OnceClosure respond) {
  base::WeakPtr<BrowserActuatorActorTaskDelegate> weak_self =
      weak_ptr_factory_.GetWeakPtr();
  std::move(respond).Run();
  if (!weak_self) {
    return;
  }
  actor_service_->StopTask(task_id, ActorTask::StoppedReason::kChromeFailure);
}

}  // namespace actor
