// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_TTC_ACTOR_TASK_DELEGATE_H_
#define CHROME_BROWSER_TTC_CORE_TTC_ACTOR_TASK_DELEGATE_H_

#include <string>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/actor/actor_task_delegate.h"

namespace ttc {

class SessionControllerImpl;

// The `ActorTaskDelegate` of a TTC session's actor task.
//
// Navigation confirmation and user confirmation dialog requests are granted
// without asking the user (see `RequestToConfirmNavigation()` and
// `RequestToShowUserConfirmationDialog()`). Click tool executions ask the
// session for Human-on-the-Loop confirmation when `kTtcHotlClickConfirmation`
// is enabled. The other dialog requests are only made by tools that TTC
// doesn't expose, so they're `NOTREACHED()`.
class TtcActorTaskDelegate : public actor::ActorTaskDelegate {
 public:
  explicit TtcActorTaskDelegate(SessionControllerImpl& session_controller);
  TtcActorTaskDelegate(const TtcActorTaskDelegate&) = delete;
  TtcActorTaskDelegate& operator=(const TtcActorTaskDelegate&) = delete;
  ~TtcActorTaskDelegate() override;

  base::WeakPtr<TtcActorTaskDelegate> GetWeakPtr();

  // Detaches from `session_controller_` and invalidates outstanding weak
  // pointers before the owning `ActorTaskHolder` stops its actor task.
  void Reset();

  // actor::ActorTaskDelegate:
  void OnTabAddedToTask(actor::TaskId task_id,
                        const tabs::TabInterface::Handle& tab_handle) override;
  void OnTaskTabsVisibilityChanged(actor::TaskId task_id,
                                   bool has_visible_tab) override;
  void RequestToShowCredentialSelectionDialog(
      actor::TaskId task_id,
      const base::flat_map<std::string, gfx::Image>& icons,
      const std::vector<actor_login::Credential>& credentials,
      CredentialSelectedCallback callback) override;
  // Grants every request without showing a dialog. Unlike the other
  // dialog requests, this is reachable through any navigation or page action
  // that targets a sensitive origin. Hard blocks (e.g. the actor safety lists
  // or enterprise policy) are decided before this and aren't affected.
  void RequestToShowUserConfirmationDialog(
      actor::TaskId task_id,
      const url::Origin& navigation_origin,
      bool for_blocklisted_origin,
      UserConfirmationDialogCallback callback) override;
  // Grants every request, so every navigation to an origin the task hasn't
  // visited proceeds without any user or server confirmation. A navigation
  // reaches this only after the actor framework's other origin gating checks
  // (Safe Browsing, the actor safety lists, enterprise policy, lookalike and
  // sensitive-origin checks) found no reason to block or prompt for it, and
  // only when `confirm_navigation_to_new_origins` is enabled. Glic answers this
  // by asking its server whether the navigation fits the user's task; TTC has
  // no such check, so without this the actor framework would deny every such
  // navigation, e.g. following a search result or navigating to the user's
  // default search engine via `TemplateUrlSearchToolRequest` (which resolves
  // the search provider origin on the client without an `ActorTaskMetadata`
  // origin grant).
  // TODO(b/578062960): Decide how TTC should confirm these navigations (and
  // ensure `perform_search`/`site_based_search` still grant the search
  // engine provider origin if this stops failing open).
  void RequestToConfirmNavigation(
      actor::TaskId task_id,
      const url::Origin& navigation_origin,
      NavigationConfirmationCallback callback) override;
  void RequestToShowAutofillSuggestionsDialog(
      actor::TaskId task_id,
      std::vector<autofill::ActorFormFillingRequest> requests,
      base::WeakPtr<actor::AutofillSelectionDialogEventHandler> event_handler,
      AutofillSuggestionSelectedCallback callback) override;
  void RequestToShowGmailOtpOptInDialog(
      actor::TaskId task_id,
      GmailOtpOptInCallback callback) override;
  void RequestToShowGmailOtpConfirmationDialog(
      actor::TaskId task_id,
      const std::string& verification_code,
      const std::string& sender_address,
      GmailOtpConfirmationCallback callback) override;
  void DidToolValidation(actor::TaskId task_id,
                         const actor::ToolRequest& request,
                         ToolValidationCallback callback) override;
  bool CanObserveActorSurface(
      actor::TaskId task_id,
      actor::ActorSurfaceHandle actor_surface_handle) const override;

 private:
  raw_ptr<SessionControllerImpl> session_controller_ = nullptr;

  base::WeakPtrFactory<TtcActorTaskDelegate> weak_ptr_factory_{this};
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_TTC_ACTOR_TASK_DELEGATE_H_
