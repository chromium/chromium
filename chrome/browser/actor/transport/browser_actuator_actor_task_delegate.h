// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TRANSPORT_BROWSER_ACTUATOR_ACTOR_TASK_DELEGATE_H_
#define CHROME_BROWSER_ACTOR_TRANSPORT_BROWSER_ACTUATOR_ACTOR_TASK_DELEGATE_H_

#include <stdint.h>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "chrome/browser/actor/actor_task_delegate.h"
#include "chrome/browser/actor/transport/tab_context_item_uploader.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/task_id.h"
#include "components/autofill/core/browser/integrators/actor/actor_form_filling_types.h"
#include "components/password_manager/core/browser/actor_login/actor_login_types.h"
#include "components/tabs/public/tab_interface.h"
#include "ui/gfx/image/image.h"
#include "url/origin.h"

namespace actor {

namespace proto {
class TabContextItemRef;
}  // namespace proto

class ActorKeyedService;
class ActuationYieldCoordinator;
class AutofillSelectionDialogEventHandler;
class ToolRequest;
class UserConfirmationYieldHandler;
struct CredentialSelectionChoice;

// A delegate request that can't be served over the actuation transport yet, so
// it fails the task. Recorded in the
// "Actor.Transport.UnsupportedDialogRequest" histogram. These values are
// persisted to logs. Entries should not be renumbered and numeric values
// should never be reused.
// LINT.IfChange(ActorTransportUnsupportedDialogRequest)
enum class UnsupportedTransportDialogRequest {
  kCredentialSelection = 0,
  kUserConfirmation = 1,
  kAutofillSuggestions = 2,
  kGmailOtpOptIn = 3,
  kGmailOtpConfirmation = 4,
  kMaxValue = kGmailOtpConfirmation,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/actor/enums.xml:ActorTransportUnsupportedDialogRequest)

// Handles `ActorTaskDelegate` callbacks (user interventions, confirmation
// prompts, and task lifecycle hooks) for tasks started over the actuation
// transport.
class BrowserActuatorActorTaskDelegate final : public ActorTaskDelegate {
 public:
  // `actor_service` and `yield_coordinator` must be non-null and outlive this
  // delegate. If non-null, `tab_context_item_uploader` must outlive this
  // delegate; passing nullptr causes credential selection requests to fail the
  // task as unsupported instead of yielding.
  BrowserActuatorActorTaskDelegate(
      ActorKeyedService* actor_service,
      ActuationYieldCoordinator* yield_coordinator,
      TabContextItemUploader* tab_context_item_uploader = nullptr);
  BrowserActuatorActorTaskDelegate(const BrowserActuatorActorTaskDelegate&) =
      delete;
  BrowserActuatorActorTaskDelegate& operator=(
      const BrowserActuatorActorTaskDelegate&) = delete;
  ~BrowserActuatorActorTaskDelegate() override;

  base::WeakPtr<ActorTaskDelegate> GetWeakPtr();

  // ActorTaskDelegate:
  void OnTabAddedToTask(TaskId task_id,
                        const tabs::TabInterface::Handle& tab_handle) override;
  void OnTaskTabsVisibilityChanged(TaskId task_id,
                                   bool has_visible_tab) override;
  void RequestToShowCredentialSelectionDialog(
      TaskId task_id,
      const base::flat_map<std::string, gfx::Image>& icons,
      const std::vector<actor_login::Credential>& credentials,
      CredentialSelectedCallback callback) override;
  void RequestToShowUserConfirmationDialog(
      TaskId task_id,
      const url::Origin& navigation_origin,
      bool for_blocklisted_origin,
      UserConfirmationDialogCallback callback) override;
  void RequestToConfirmNavigation(
      TaskId task_id,
      const url::Origin& navigation_origin,
      NavigationConfirmationCallback callback) override;
  void RequestToShowAutofillSuggestionsDialog(
      TaskId task_id,
      std::vector<autofill::ActorFormFillingRequest> requests,
      base::WeakPtr<AutofillSelectionDialogEventHandler> event_handler,
      AutofillSuggestionSelectedCallback callback) override;
  void RequestToShowGmailOtpOptInDialog(
      TaskId task_id,
      GmailOtpOptInCallback callback) override;
  void RequestToShowGmailOtpConfirmationDialog(
      TaskId task_id,
      const std::string& verification_code,
      const std::string& sender_address,
      GmailOtpConfirmationCallback callback) override;
  void DidToolValidation(TaskId task_id,
                         const ToolRequest& request,
                         ToolValidationCallback callback) override;
  bool CanObserveActorSurface(
      TaskId task_id,
      ActorSurfaceHandle actor_surface_handle) const override;

 private:
  // Fails a task whose delegate request cannot be served over transport yet.
  // Logs `request` to the journal and to the
  // "Actor.Transport.UnsupportedDialogRequest" histogram, then posts a task
  // that stops the task with `kChromeFailure` and then runs `respond`, which
  // runs the request's callback with a decline response. Posting keeps the
  // requesting tool from being re-entered or destroyed while it is still on
  // the stack.
  void FailTaskForUnsupportedRequest(TaskId task_id,
                                     UnsupportedTransportDialogRequest request,
                                     base::OnceClosure respond);
  void StopTaskAndRespond(TaskId task_id, base::OnceClosure respond);
  void PostDeclineCredentialSelection(TaskId task_id,
                                      CredentialSelectedCallback callback);
  void DeliverDeclineCredentialSelection(TaskId task_id,
                                         CredentialSelectedCallback callback);
  void PostNoSubscriberUserConfirmation(
      TaskId task_id,
      std::string_view reason,
      UserConfirmationDialogCallback callback);
  void PostNoSubscriberUserConfirmation(
      TaskId task_id,
      std::string_view reason,
      std::unique_ptr<UserConfirmationYieldHandler> handler);
  void DeliverNoSubscriberUserConfirmation(
      std::unique_ptr<UserConfirmationYieldHandler> handler);
  void PostFailNavigationConfirmation(NavigationConfirmationCallback callback);
  void DeliverFailNavigationConfirmation(
      NavigationConfirmationCallback callback);
  void OnCredentialSelectionPayloadUploaded(
      TaskId task_id,
      uint64_t generation,
      base::Time expire_time,
      base::flat_map<std::string, CredentialSelectionChoice> choice_map,
      CredentialSelectedCallback callback,
      base::expected<proto::TabContextItemRef, TabContextUploadError>
          upload_result);

  const raw_ptr<ActorKeyedService> actor_service_;
  const raw_ptr<ActuationYieldCoordinator> yield_coordinator_;
  const raw_ptr<TabContextItemUploader> tab_context_item_uploader_;
  base::WeakPtrFactory<BrowserActuatorActorTaskDelegate> weak_ptr_factory_{
      this};
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TRANSPORT_BROWSER_ACTUATOR_ACTOR_TASK_DELEGATE_H_
