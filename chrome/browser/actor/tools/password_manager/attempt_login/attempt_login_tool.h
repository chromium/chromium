// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_PASSWORD_MANAGER_ATTEMPT_LOGIN_ATTEMPT_LOGIN_TOOL_H_
#define CHROME_BROWSER_ACTOR_TOOLS_PASSWORD_MANAGER_ATTEMPT_LOGIN_ATTEMPT_LOGIN_TOOL_H_

#include <memory>
#include <optional>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/flat_map.h"
#include "base/functional/callback_forward.h"
#include "base/memory/weak_ptr.h"
#include "base/task/cancelable_task_tracker.h"
#include "base/values.h"
#include "chrome/browser/actor/tool_result_data.h"
#include "chrome/browser/actor/tools/tool.h"
#include "chrome/browser/actor/tools/tool_callbacks.h"
#include "chrome/common/actor_webui.mojom-forward.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/shared_types.h"
#include "components/actor/public/mojom/actor_types.mojom-forward.h"
#include "components/password_manager/core/browser/actor_login/actor_login_quality_logger.h"
#include "components/password_manager/core/browser/actor_login/actor_login_service.h"
#include "components/tabs/public/tab_interface.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/scoped_observation.h"
#include "chrome/browser/ui/browser_window/public/browser_collection_observer.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#endif

class GURL;
namespace favicon_base {
struct FaviconImageResult;
}  // namespace favicon_base

namespace gfx {
class Image;
}  // namespace gfx

namespace actor {

class ActorSurface;

// Returned as the ToolResult data from a successful AttemptLoginTool invocation
// when the login flow must be completed by clicking a button on the page.
// Consumed by the AttemptLoginToolRequest's dispatcher to issue the click.
struct AttemptLoginToolResult : public ToolResultData {
  explicit AttemptLoginToolResult(PageTarget button_to_click);
  AttemptLoginToolResult(const AttemptLoginToolResult&);
  AttemptLoginToolResult& operator=(const AttemptLoginToolResult&);
  AttemptLoginToolResult(AttemptLoginToolResult&&) noexcept;
  AttemptLoginToolResult& operator=(AttemptLoginToolResult&&) noexcept;
  ~AttemptLoginToolResult() override;

  // ToolResultData:
  base::DictValue ToDict() const override;
  std::unique_ptr<ToolResultData> Clone() const override;

  PageTarget button_to_click;
};

class AttemptLoginTool : public Tool
#if BUILDFLAG(IS_ANDROID)
    ,
                         public BrowserCollectionObserver
#endif
{
 public:
  AttemptLoginTool(TaskId task_id,
                   ToolDelegate& tool_delegate,
                   ActorSurface& actor_surface,
                   std::optional<PageTarget> password_button,
                   std::optional<PageTarget> sign_in_with_google_button);
  ~AttemptLoginTool() override;

  // actor::Tool
  void Validate(DeprecatedToolCallback callback) override;
  void Invoke(ToolResultCallback callback) override;
  std::string DebugString() const override;
  std::string JournalEvent() const override;
  std::unique_ptr<ObservationDelayController> GetObservationDelayer(
      ObservationDelayController::PageStabilityConfig page_stability_config)
      override;
  ActorSurfaceHandle GetTargetActorSurface() const override;

#if BUILDFLAG(IS_ANDROID)
  // BrowserCollectionObserver:
  void OnBrowserActivated(BrowserWindowInterface* browser) override;
#endif

 private:
  void OnGetCredentials(actor_login::CredentialsOrError credentials);
  void FetchIcons();
  void OnIconFetched(base::RepeatingClosure barrier,
                     GURL origin,
                     const favicon_base::FaviconImageResult& result);
  void OnAllIconsFetched();
  void OnAffiliationsUpdated();
  void OnCredentialCachingDone(
      actor_login::Credential selected_credential,
      webui::mojom::UserGrantedPermissionDuration permission_duration);
  void OnCredentialSelected(
      webui::mojom::SelectCredentialDialogResponsePtr response);
  void SetUserSelectedCredential(
      actor_login::Credential selected_credential,
      webui::mojom::UserGrantedPermissionDuration permission_duration);
  void OnAttemptLogin(actor_login::Credential selected_credential,
                      bool should_store_permission,
                      actor_login::LoginStatusResultOrError login_status);

  // Callbacks for the various activation subscriptions.
  void OnWillDetach(tabs::TabInterface* tab,
                    tabs::TabInterface::DetachReason reason);
  void HandleTabActivatedChange(tabs::TabInterface* tab);
#if !BUILDFLAG(IS_ANDROID)
  void HandleWindowActivatedChange(BrowserWindowInterface* browser_window);
#endif

  void ObserveTabToAwaitFocus();
  void StopObservingTab();
  void MaybeRetryCredentialNeedingFocus();

  actor_login::ActorLoginService& GetActorLoginService();
  actor_login::FrameFillingStartedCallback GetFrameFillingStartedCallback(
      const actor_login::Credential& credential);

  // Holds the credentials after they are returned from the login service. The
  // credentials are cleared after the login attempt is made.
  std::vector<actor_login::Credential> credentials_;

  // If present, the attempt to use this credential was temporarily rejected due
  // to the need to focus the affected task. Once we have focus, we'll retry.
  std::optional<
      std::pair<actor_login::Credential, bool /*should_store_permission*/>>
      credential_awaiting_task_focus_;

  // These activation related subscriptions are to monitor for when we can retry
  // `credential_awaiting_task_focus_`.
  base::CallbackListSubscription will_detach_subscription_;
  base::CallbackListSubscription tab_did_activate_subscription_;
#if BUILDFLAG(IS_ANDROID)
  base::ScopedObservation<GlobalBrowserCollection, BrowserCollectionObserver>
      browser_observation_{this};
#else
  base::CallbackListSubscription window_did_become_active_subscription_;
#endif  // BUILDFLAG(IS_ANDROID)

  // Stores the icons for each unique `source_site_or_app` in `credentials_`.
  // Populated by `OnIconFetched()`.
  base::flat_map<std::string, gfx::Image> fetched_icons_;

  std::vector<base::CancelableTaskTracker> favicon_requests_tracker_;

  ActorSurfaceHandle actor_surface_handle_;

  // Identifies a button to submit (or advance) a password form.
  std::optional<PageTarget> password_button_;
  // Identifies a "Sign in with Google" button.
  std::optional<PageTarget> sign_in_with_google_button_;

  // The time where the attempt tool is created, used to calculate the overall
  // time of the flow until filling and submission time.
  const base::TimeTicks attempt_login_tool_start_time_;

  // Helper class which collects the model quality log for this login flow.
  // Shared with the login service internals: participants such as the
  // Sign-in-with-Google controller can outlive this tool, and the log is
  // uploaded once the last of them is done with it.
  scoped_refptr<ActorLoginQualityLogger> quality_logger_;

  // Set on invocation. Used to check if the document changed during credential
  // selection.
  content::GlobalRenderFrameHostToken main_rfh_token_;

  ToolResultCallback invoke_callback_;

  // Track if the affiliations update has finished. This is only relevant on
  // Android. On other platforms, the update happens on startup.
  bool affiliations_updated_ = !BUILDFLAG(IS_ANDROID);
  base::OnceClosure on_affiliations_updated_callback_;

  base::WeakPtrFactory<AttemptLoginTool> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_PASSWORD_MANAGER_ATTEMPT_LOGIN_ATTEMPT_LOGIN_TOOL_H_
