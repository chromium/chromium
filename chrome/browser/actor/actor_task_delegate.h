// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_ACTOR_TASK_DELEGATE_H_
#define CHROME_BROWSER_ACTOR_ACTOR_TASK_DELEGATE_H_

#include <string>

#include "base/containers/flat_map.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "chrome/common/actor.mojom-forward.h"
#include "chrome/common/actor_webui.mojom-forward.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/task_id.h"
#include "components/actor/public/mojom/actor_types.mojom-forward.h"
#include "components/autofill/core/browser/integrators/actor/actor_form_filling_types.h"
#include "components/password_manager/core/browser/actor_login/actor_login_types.h"
#include "components/tabs/public/tab_interface.h"
#include "ui/gfx/image/image.h"
#include "url/origin.h"

namespace actor {

class AutofillSelectionDialogEventHandler;
class ToolRequest;

// Delegate interface for ActorTask to communicate with other classes.
class ActorTaskDelegate {
 public:
  virtual ~ActorTaskDelegate() = default;

  // Returns whether `tab_handle` can be added to the task. Any code other than
  // `kOk` rejects the tab with that code. Returns `kOk` by default.
  virtual mojom::ActionResultCode CanAddTabToTask(
      TaskId task_id,
      const tabs::TabInterface::Handle& tab_handle);

  // Called asynchronously when a tab is added to a task.
  virtual void OnTabAddedToTask(
      TaskId task_id,
      const tabs::TabInterface::Handle& tab_handle) = 0;

  // Called when the visibility of the controlled tabs changes.
  virtual void OnTaskTabsVisibilityChanged(TaskId task_id,
                                           bool has_visible_tab) = 0;

  using CredentialSelectedCallback =
      base::OnceCallback<void(webui::mojom::SelectCredentialDialogResponsePtr)>;
  virtual void RequestToShowCredentialSelectionDialog(
      TaskId task_id,
      const base::flat_map<std::string, gfx::Image>& icons,
      const std::vector<actor_login::Credential>& credentials,
      CredentialSelectedCallback callback) = 0;

  using UserConfirmationDialogCallback =
      base::OnceCallback<void(webui::mojom::UserConfirmationDialogResponsePtr)>;
  virtual void RequestToShowUserConfirmationDialog(
      TaskId task_id,
      const url::Origin& navigation_origin,
      bool for_blocklisted_origin,
      UserConfirmationDialogCallback callback) = 0;

  using NavigationConfirmationCallback =
      base::OnceCallback<void(webui::mojom::NavigationConfirmationResponsePtr)>;
  virtual void RequestToConfirmNavigation(
      TaskId task_id,
      const url::Origin& navigation_origin,
      NavigationConfirmationCallback callback) = 0;

  using AutofillSuggestionSelectedCallback = base::OnceCallback<void(
      webui::mojom::SelectAutofillSuggestionsDialogResponsePtr)>;
  virtual void RequestToShowAutofillSuggestionsDialog(
      actor::TaskId task_id,
      std::vector<autofill::ActorFormFillingRequest> requests,
      base::WeakPtr<AutofillSelectionDialogEventHandler> event_handler,
      AutofillSuggestionSelectedCallback callback) = 0;

  using GmailOtpOptInCallback =
      base::OnceCallback<void(webui::mojom::GmailOtpOptInResultPtr)>;
  virtual void RequestToShowGmailOtpOptInDialog(
      TaskId task_id,
      GmailOtpOptInCallback callback) = 0;

  using GmailOtpConfirmationCallback =
      base::OnceCallback<void(webui::mojom::GmailOtpConfirmationResultPtr)>;
  virtual void RequestToShowGmailOtpConfirmationDialog(
      TaskId task_id,
      const std::string& verification_code,
      const std::string& sender_address,
      GmailOtpConfirmationCallback callback) = 0;

  // Called after `request` passes browser-side validation and before pre-tool
  // UI or tool invocation runs. Running `callback` with a non-OK result fails
  // the action without invoking the tool. The delegate must eventually run
  // `callback` asynchronously, or the action waits until the task stops or
  // pauses. A delegate that blocks on user input should interrupt the task into
  // `kWaitingOnUser` and uninterrupt back to `kActing` before running
  // `callback`. If the task stops or pauses first, running `callback` does
  // nothing. `request` is valid only during this call.
  using ToolValidationCallback =
      base::OnceCallback<void(mojom::ActionResultPtr)>;
  virtual void DidToolValidation(TaskId task_id,
                                 const ToolRequest& request,
                                 ToolValidationCallback callback) = 0;

  // Returns whether `task_id` may observe `actor_surface_handle` without
  // controlling it (e.g., via `WaitAction.observe_tab_id`). Checked before
  // safety checks and tool execution so disallowed surfaces are neither probed
  // nor observed.
  virtual bool CanObserveActorSurface(
      TaskId task_id,
      ActorSurfaceHandle actor_surface_handle) const = 0;
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_ACTOR_TASK_DELEGATE_H_
