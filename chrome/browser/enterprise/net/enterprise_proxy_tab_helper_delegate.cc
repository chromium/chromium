// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/net/enterprise_proxy_tab_helper_delegate.h"

#include <memory>
#include <utility>

#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/primary_account_change_event.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "google_apis/gaia/core_account_id.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "url/gurl.h"

namespace enterprise_net {

namespace {

bool IsPrimaryAccountTokenReady(
    const signin::IdentityManager& identity_manager) {
  const CoreAccountId primary_account_id =
      identity_manager.GetPrimaryAccountId(signin::ConsentLevel::kSignin);
  return !primary_account_id.empty() &&
         identity_manager.HasAccountWithRefreshToken(primary_account_id) &&
         !identity_manager.HasAccountWithRefreshTokenInPersistentErrorState(
             primary_account_id);
}

}  // namespace

// Observes `IdentityManager` and `WebContents` during an in-flight sign-in or
// re-auth UI flow and reloads `web_contents` in-place once a valid primary
// account refresh token is available. Cancels automatically if the tab starts
// navigating to a different URL, commits a non-error page or a different URL,
// is destroyed, or if the sign-in/re-auth flow is dismissed, rejected, or
// fails.
class EnterpriseProxyTabHelperDelegate::PendingAuthReloadObserver
    : public content::WebContentsObserver,
      public signin::IdentityManager::Observer {
 public:
  // `owner`, `web_contents`, and `identity_manager` must be non-null and
  // outlive `this`.
  PendingAuthReloadObserver(EnterpriseProxyTabHelperDelegate* owner,
                            content::WebContents* web_contents,
                            signin::IdentityManager* identity_manager,
                            bool wait_for_flow_completion)
      : content::WebContentsObserver(web_contents),
        owner_(CHECK_DEREF(owner)),
        identity_manager_(CHECK_DEREF(identity_manager)),
        // Use the last committed entry's real URL to match
        // `NavigationHandle::GetURL()` and avoid pending entries from
        // `WebContents::GetVisibleURL()`. `GetLastCommittedEntry()` is always
        // non-null once the FrameTree is initialized.
        initial_url_(
            web_contents->GetController().GetLastCommittedEntry()->GetURL()),
        reload_allowed_(!wait_for_flow_completion) {
    identity_manager_observation_.Observe(&identity_manager_.get());
  }

  PendingAuthReloadObserver(const PendingAuthReloadObserver&) = delete;
  PendingAuthReloadObserver& operator=(const PendingAuthReloadObserver&) =
      delete;
  ~PendingAuthReloadObserver() override = default;

  bool is_flow_in_progress() const { return flow_in_progress_; }

  base::OnceCallback<void(bool)> GetFlowCompletionCallback() {
    return base::BindOnce(&PendingAuthReloadObserver::OnFlowCompleted,
                          weak_ptr_factory_.GetWeakPtr());
  }

  // content::WebContentsObserver:
  void DidStartNavigation(
      content::NavigationHandle* navigation_handle) override {
    if (!navigation_handle || !navigation_handle->IsInPrimaryMainFrame() ||
        navigation_handle->IsSameDocument()) {
      return;
    }
    // Cancel if a primary main-frame navigation to a different URL starts so a
    // subsequent token-ready event does not call `Reload()` and discard the
    // in-flight navigation. Ignore same-URL starts (e.g., from
    // `NetErrorAutoReloader`).
    if (!navigation_handle->GetURL().EqualsIgnoringRef(initial_url_)) {
      owner_->ClearPendingReload();
    }
  }

  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override {
    if (!navigation_handle || !navigation_handle->IsInPrimaryMainFrame() ||
        navigation_handle->IsSameDocument() ||
        !navigation_handle->HasCommitted()) {
      return;
    }
    // Ignore same-URL error page re-commits (e.g., from `NetErrorAutoReloader`
    // while the sign-in UI keeps the tab visible), while cancelling if a
    // non-error page or a different URL commits.
    if (!navigation_handle->IsErrorPage() ||
        !navigation_handle->GetURL().EqualsIgnoringRef(initial_url_)) {
      owner_->ClearPendingReload();
    }
  }

  // signin::IdentityManager::Observer:
  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event_details) override {
    MaybeReload();
  }

  void OnRefreshTokenUpdatedForAccount(
      const CoreAccountInfo& account_info) override {
    MaybeReload();
  }

  void OnErrorStateOfRefreshTokenUpdatedForAccount(
      const CoreAccountInfo& account_info,
      const GoogleServiceAuthError& error,
      signin_metrics::SourceForRefreshTokenOperation token_operation_source)
      override {
    MaybeReload();
  }

  void OnRefreshTokensLoaded() override { MaybeReload(); }

  void OnIdentityManagerShutdown(
      signin::IdentityManager* identity_manager) override {
    owner_->ClearPendingReload();
  }

 private:
  void OnFlowCompleted(bool success) {
    flow_in_progress_ = false;
    if (!success) {
      owner_->ClearPendingReload();
      return;
    }
    reload_allowed_ = true;
    MaybeReload();
  }

  void MaybeReload() {
    if (!web_contents()) {
      owner_->ClearPendingReload();
      return;
    }
    if (!reload_allowed_ || !IsPrimaryAccountTokenReady(*identity_manager_)) {
      return;
    }
    content::WebContents* target_web_contents = web_contents();
    // Destroy `this` before calling `Reload()` to avoid re-entrant observer
    // notifications.
    owner_->ClearPendingReload();
    target_web_contents->GetController().Reload(content::ReloadType::NORMAL,
                                                /*check_for_repost=*/false);
  }

  const raw_ref<EnterpriseProxyTabHelperDelegate> owner_;
  const raw_ref<signin::IdentityManager> identity_manager_;
  const GURL initial_url_;
  bool flow_in_progress_ = true;
  bool reload_allowed_ = false;
  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      identity_manager_observation_{this};
  base::WeakPtrFactory<PendingAuthReloadObserver> weak_ptr_factory_{this};
};

bool EnterpriseProxyTabHelperDelegate::PlatformDelegate::
    ShouldWaitForFlowCompletion(bool is_reauth) const {
  return is_reauth;
}

EnterpriseProxyTabHelperDelegate::EnterpriseProxyTabHelperDelegate()
    : EnterpriseProxyTabHelperDelegate(PlatformDelegate::Create()) {}

EnterpriseProxyTabHelperDelegate::EnterpriseProxyTabHelperDelegate(
    std::unique_ptr<PlatformDelegate> platform_delegate)
    : platform_delegate_(std::move(platform_delegate)) {}

EnterpriseProxyTabHelperDelegate::~EnterpriseProxyTabHelperDelegate() = default;

#if !BUILDFLAG(IS_ANDROID)
// static
std::unique_ptr<EnterpriseProxyTabHelperDelegate::PlatformDelegate>
EnterpriseProxyTabHelperDelegate::PlatformDelegate::Create() {
  // TODO(crbug.com/532559920): Implement desktop re-auth and login flow for
  // enterprise proxy.
  return nullptr;
}
#endif

void EnterpriseProxyTabHelperDelegate::SignIn(
    content::WebContents* web_contents) {
  if (!web_contents) {
    return;
  }

  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());

  // This case should not happen for normal tab execution, but can be reached in
  // case of shutdown races. Defensively return instead of CHECK to avoid
  // crashing.
  if (!profile) {
    return;
  }

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  if (!identity_manager) {
    return;
  }

  // If the primary account is already signed in with a valid refresh token
  // (e.g. when the error page was force-triggered for testing or shown due to a
  // transient challenge), reload the page directly instead of starting an auth
  // UI flow.
  if (IsPrimaryAccountTokenReady(*identity_manager)) {
    ClearPendingReload();
    web_contents->GetController().Reload(content::ReloadType::NORMAL,
                                         /*check_for_repost=*/false);
    return;
  }

  if (!platform_delegate_) {
    return;
  }

  if (pending_reload_ && pending_reload_->is_flow_in_progress()) {
    return;
  }

  const CoreAccountId primary_account_id =
      identity_manager->GetPrimaryAccountId(signin::ConsentLevel::kSignin);
  const bool is_reauth = !primary_account_id.empty();
  pending_reload_ = std::make_unique<PendingAuthReloadObserver>(
      this, web_contents, identity_manager,
      platform_delegate_->ShouldWaitForFlowCompletion(is_reauth));
  base::OnceCallback<void(bool)> completion_callback =
      pending_reload_->GetFlowCompletionCallback();
  if (is_reauth) {
    platform_delegate_->StartReauthFlow(profile, web_contents,
                                        primary_account_id,
                                        std::move(completion_callback));
  } else {
    platform_delegate_->StartSignInFlow(profile, web_contents,
                                        std::move(completion_callback));
  }
}

void EnterpriseProxyTabHelperDelegate::ClearPendingReload() {
  pending_reload_.reset();
}

}  // namespace enterprise_net
