// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webid/chrome_dialog_controller.h"

#include <memory>
#include <utility>

#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "build/build_config.h"
#include "chrome/browser/ui/webid/account_selection_view.h"
#include "chrome/browser/webid/identity_provider_permission_request.h"
#include "components/favicon/content/content_favicon_driver.h"
#include "components/favicon/core/favicon_driver.h"
#include "components/permissions/permission_request_manager.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/webid/federated_embedder_login_request.h"
#include "content/public/browser/webid/identity_credential_source.h"
#include "third_party/blink/public/mojom/webid/federated_request.mojom-shared.h"
#include "third_party/blink/public/mojom/webid/federated_request.mojom.h"
#include "url/origin.h"

// We add nognchecks on these includes so that Android bots do not fail
// dependency checks.
#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"  // nogncheck
#include "chrome/browser/ui/views/webid/fedcm_account_selection_view_desktop.h"  // nogncheck
#include "components/tabs/public/tab_interface.h"  // nogncheck
#endif

namespace webid {

using content::webid::FederatedLoginResult;

ChromeDialogController::ChromeDialogController(
    content::WebContents* rp_web_contents,
    segmentation_platform::SegmentationPlatformService* service,
    optimization_guide::OptimizationGuideDecider* decider)
    : rp_web_contents_(rp_web_contents),
      feedback_tracker_(rp_web_contents, service, decider),
      actor_ui_blocker_(
          rp_web_contents,
          base::BindRepeating(&ChromeDialogController::OnCanShowUiChanged,
                              base::Unretained(this))) {}

ChromeDialogController::~ChromeDialogController() = default;

void ChromeDialogController::SetDelegate(
    content::webid::DialogController::Delegate* delegate) {
  if (delegate != this->delegate()) {
    popup_weak_ptr_factory_.InvalidateWeakPtrs();
    ResetDialogState();
  }
  content::webid::DialogController::SetDelegate(delegate);
}

void ChromeDialogController::ResetDialogState() {
  accepts_dismiss_ = false;
  awaiting_account_selection_ = false;
  can_append_hints_for_login_ = false;
  is_error_dialog_ = false;
  accepts_native_result_ = false;
}

void ChromeDialogController::OnCanShowUiChanged(bool can_show_ui) {
  if (account_view_) {
    // Showing the UI again may dismiss it synchronously, which may destroy
    // this object.
    base::WeakPtr<ChromeDialogController> weak_this =
        weak_ptr_factory_.GetWeakPtr();
    account_view_->SetCanShowUi(can_show_ui);
    if (!weak_this) {
      return;
    }
    if (can_show_ui) {
      feedback_tracker_.OnCanShowUiBecameTrue();
    }
  }
  // If there is no longer an active task (e.g. user takes over the task) and we
  // previously invoked active mode UI, dismiss the current API call.
  if (can_show_ui && rp_mode_ == blink::mojom::RpMode::kActive &&
      accepts_dismiss_) {
    ResetDialogState();
    if (delegate()) {
      delegate()->OnDismissed(DismissReason::kOther);
    }
  }
}

int ChromeDialogController::GetBrandIconMinimumSize(
    blink::mojom::RpMode rp_mode) {
  return AccountSelectionView::GetBrandIconMinimumSize(rp_mode);
}

int ChromeDialogController::GetBrandIconIdealSize(
    blink::mojom::RpMode rp_mode) {
  return AccountSelectionView::GetBrandIconIdealSize(rp_mode);
}

void ChromeDialogController::GetPassiveDialogVolume(
    GetPassiveDialogVolumeCallback cb) {
  feedback_tracker_.GetPassiveDialogVolume(std::move(cb));
}

content::webid::DialogController::PassiveDialogVolume
ChromeDialogController::GetPassiveDialogVolume() const {
  return feedback_tracker_.GetPassiveDialogVolume();
}

bool ChromeDialogController::ShowAccountsDialog(
    content::RelyingPartyData rp_data,
    const std::vector<IdentityProviderDataPtr>& identity_provider_data,
    const std::vector<IdentityRequestAccountPtr>& accounts,
    const std::vector<IdentityRequestAccountPtr>& filtered_accounts,
    blink::mojom::RpMode rp_mode) {
  ResetDialogState();
  awaiting_account_selection_ = true;
  accepts_dismiss_ = true;
  rp_mode_ = rp_mode;
  feedback_tracker_.SetRpMode(rp_mode);

  // If there is an actor login request, we will not show the accounts
  // dialog. Pretend that we did for the caller and automatically select the
  // account.
  content::webid::FederatedEmbedderLoginRequest* embedder_login_request =
      content::webid::FederatedEmbedderLoginRequest::Get(rp_web_contents_);
  if (embedder_login_request) {
    url::Origin idp_origin = embedder_login_request->idp_origin();
    std::string account_id = embedder_login_request->account_id();
    for (const auto& account : accounts) {
      if (account->id != account_id ||
          url::Origin::Create(
              account->identity_provider->idp_metadata.config_url) !=
              idp_origin) {
        continue;
      }
      bool is_sign_in = account->idp_claimed_login_state.value_or(
                            account->browser_trusted_login_state) ==
                        content::IdentityRequestAccount::LoginState::kSignIn;
      if (is_sign_in) {
        awaiting_account_selection_ = false;
        if (delegate()) {
          delegate()->OnAccountSelected(
              account->identity_provider->idp_metadata.config_url, account_id,
              /*is_sign_in=*/true);
        }
        return true;
      } else {
        // It is possible that the account is a sign up even though the actor
        // explicitly requested an account to be automatically selected. This
        // could happen if the account was revoked between being shown to the
        // user and the actor login request being sent.
        NotifyEmbedderOfResult(FederatedLoginResult::kAccountIsSignUp);
        return false;
      }
    }

    // If the account is not available in the accounts list, check the
    // filtered_accounts list. The current FedCM flow could have filtered out
    // the account despite it being displayed in the initial account chooser
    // from the actor.
    for (const auto& account : filtered_accounts) {
      if (account->id == account_id &&
          url::Origin::Create(
              account->identity_provider->idp_metadata.config_url) ==
              idp_origin) {
        NotifyEmbedderOfResult(FederatedLoginResult::kAccountNotAvailable);
        return false;
      }
    }

    // The selected account was not found in the list of accounts fetched from
    // the IdP.
    NotifyEmbedderOfResult(FederatedLoginResult::kAccountNotLoggedIn);
    return false;
  }
  // If the dialog is triggered in active mode and the FedCM UI should not be
  // shown but there was no embedder request, we consider the flow to failed
  // without trying to show any UI and reject the FedCM API call accordingly.
  // Note that actor initiated login is already handled in the above if
  // statement. This is a case where the user has not yet selected an account so
  // account autoselection is not possible, but somehow the API call is
  // triggered. Since we cannot autoselect an account nor show UI, reject.
  if (rp_mode_ == blink::mojom::RpMode::kActive && !ShouldShowFedCmUi()) {
    return false;
  }

  if (!TrySetAccountView()) {
    NotifyEmbedderOfResult(FederatedLoginResult::kFrameNotActive);
    return false;
  }
  favicon::FaviconDriver* favicon_driver =
      favicon::ContentFaviconDriver::FromWebContents(rp_web_contents_);
  // Currently, FaviconIsValid() is never true on Android, and GetFavicon()
  // returns the default favicon, so we will not use this result and instead
  // obtain the favicon from the Java code.
  if (favicon_driver && favicon_driver->FaviconIsValid()) {
    rp_data.rp_icon = favicon_driver->GetFavicon();
  }

  std::vector<IdentityRequestAccountPtr> new_accounts;
  for (const auto& account : accounts) {
    if (account->display_priority ==
        content::IdentityRequestAccount::DisplayPriority::kNew) {
      new_accounts.push_back(account);
    }
  }
  // Do not access any member variables if the accounts dialog is not shown or
  // if showing it destroyed this object, e.g. because the dialog was dismissed
  // right away.
  base::WeakPtr<ChromeDialogController> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  if (account_view_->Show(rp_data, identity_provider_data, accounts, rp_mode,
                          new_accounts) &&
      weak_this) {
    feedback_tracker_.OnAccountsShown(
        accounts, /*account_already_selected=*/!awaiting_account_selection_,
        ShouldShowFedCmUi());
    return true;
  }
  return false;
}

bool ChromeDialogController::ShowFailureDialog(
    const content::RelyingPartyData& rp_data,
    const std::string& idp_for_display,
    blink::mojom::RpContext rp_context,
    blink::mojom::RpMode rp_mode,
    const content::IdentityProviderMetadata& idp_metadata,
    const std::vector<IdentityRequestAccountPtr>& filtered_accounts) {
  ResetDialogState();
  accepts_dismiss_ = true;
  can_append_hints_for_login_ = true;
  rp_mode_ = rp_mode;
  feedback_tracker_.SetRpMode(rp_mode);

  // If there is an actor login request, check if the account is filtered.
  content::webid::FederatedEmbedderLoginRequest* embedder_login_request =
      content::webid::FederatedEmbedderLoginRequest::Get(rp_web_contents_);
  if (embedder_login_request) {
    url::Origin idp_origin = embedder_login_request->idp_origin();
    std::string account_id = embedder_login_request->account_id();
    // There were no available accounts, but the selected account may have been
    // filtered out, in which case we want to send the correct message to the
    // actor.
    for (const auto& account : filtered_accounts) {
      if (account->id == account_id &&
          url::Origin::Create(
              account->identity_provider->idp_metadata.config_url) ==
              idp_origin) {
        NotifyEmbedderOfResult(FederatedLoginResult::kAccountNotAvailable);
        return false;
      }
    }
  }

  if (!TrySetAccountView()) {
    NotifyEmbedderOfResult(FederatedLoginResult::kFrameNotActive);
    return false;
  }
  // Else:
  //   TODO: If the failure dialog is already being shown, notify user that
  //   sign-in attempt failed.

  // Do not access any member variables if the failure dialog is not shown
  // because the caller may have destroyed this object. `ShowFailureDialog()` is
  // not known to destroy `this` when returning true, but check `weak_this` as a
  // preventative measure.
  base::WeakPtr<ChromeDialogController> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  if (account_view_->ShowFailureDialog(rp_data, idp_for_display, rp_context,
                                       rp_mode, idp_metadata) &&
      weak_this) {
    feedback_tracker_.OnUiInvoked(ShouldShowFedCmUi());
    NotifyEmbedderOfResult(FederatedLoginResult::kAccountNotLoggedIn);
    return true;
  }
  return false;
}

bool ChromeDialogController::ShowErrorDialog(
    const content::RelyingPartyData& rp_data,
    const std::string& idp_for_display,
    blink::mojom::RpContext rp_context,
    blink::mojom::RpMode rp_mode,
    const content::IdentityProviderMetadata& idp_metadata,
    const std::optional<TokenError>& error) {
  ResetDialogState();
  accepts_dismiss_ = true;
  is_error_dialog_ = true;
  rp_mode_ = rp_mode;
  feedback_tracker_.SetRpMode(rp_mode);

  if (rp_mode == blink::mojom::RpMode::kActive && !ShouldShowFedCmUi()) {
    NotifyEmbedderOfResult(FederatedLoginResult::kIdpReturnedError);
    return false;
  }

  if (!TrySetAccountView()) {
    NotifyEmbedderOfResult(FederatedLoginResult::kFrameNotActive);
    return false;
  }

  // Do not access any member variables if the error dialog is not shown or if
  // showing it destroyed this object, e.g. because the dialog was dismissed
  // right away.
  base::WeakPtr<ChromeDialogController> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  if (account_view_->ShowErrorDialog(rp_data, idp_for_display, rp_context,
                                     rp_mode, idp_metadata, error) &&
      weak_this) {
    feedback_tracker_.OnUiInvoked(ShouldShowFedCmUi());
    NotifyEmbedderOfResult(FederatedLoginResult::kIdpReturnedError);
    return true;
  }
  return false;
}

bool ChromeDialogController::ShowLoadingDialog(
    const content::RelyingPartyData& rp_data,
    const std::string& idp_for_display,
    blink::mojom::RpContext rp_context,
    blink::mojom::RpMode rp_mode) {
  ResetDialogState();
  accepts_dismiss_ = true;
  rp_mode_ = rp_mode;
  feedback_tracker_.SetRpMode(rp_mode);

  // If the dialog is triggered in active mode and the FedCM UI should not be
  // shown, early return as if successful so the flow continues.
  if (rp_mode == blink::mojom::RpMode::kActive && !ShouldShowFedCmUi()) {
    return true;
  }

  if (!TrySetAccountView()) {
    NotifyEmbedderOfResult(FederatedLoginResult::kFrameNotActive);
    return false;
  }

  // Do not access any member variables if the loading dialog is not shown, as
  // `account_view_->ShowLoadingDialog()` may have called `OnDismiss()` and
  // destroyed `this`. It is not known to destroy `this` when returning true,
  // but check `weak_this` as a preventative measure.
  base::WeakPtr<ChromeDialogController> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  if (account_view_->ShowLoadingDialog(rp_data, idp_for_display, rp_context,
                                       rp_mode) &&
      weak_this) {
    feedback_tracker_.OnLoadingShown();
    return true;
  }
  return false;
}

bool ChromeDialogController::ShowVerifyingDialog(
    const content::RelyingPartyData& rp_data,
    const IdentityProviderDataPtr& idp_data,
    const IdentityRequestAccountPtr& account,
    Account::SignInMode sign_in_mode,
    blink::mojom::RpMode rp_mode) {
  // Preserve `accepts_dismiss_` because active-mode verification can still be
  // cancelled by the user or when an actor task finishes.
  awaiting_account_selection_ = false;
  can_append_hints_for_login_ = false;
  is_error_dialog_ = false;
  accepts_native_result_ = false;
  rp_mode_ = rp_mode;
  feedback_tracker_.SetRpMode(rp_mode);
  feedback_tracker_.OnVerifyingDialogStarted(
      sign_in_mode == content::IdentityRequestAccount::SignInMode::kAuto);

  // If the dialog is triggered in active mode and the FedCM UI should not be
  // shown, early return as if successful so the flow continues.
  if (rp_mode == blink::mojom::RpMode::kActive && !ShouldShowFedCmUi()) {
    return true;
  }

  if (!TrySetAccountView()) {
    NotifyEmbedderOfResult(FederatedLoginResult::kFrameNotActive);
    return false;
  }
  // Do not modify any member variables if the verifying dialog is not shown
  // or if showing it destroyed this object, e.g. because the dialog was
  // dismissed right away.
  base::WeakPtr<ChromeDialogController> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  if (account_view_->ShowVerifyingDialog(rp_data, idp_data, account,
                                         sign_in_mode, rp_mode) &&
      weak_this) {
    feedback_tracker_.OnUiInvoked(ShouldShowFedCmUi());
    return true;
  }
  return false;
}

bool ChromeDialogController::ShowNativeAppUi(
    const content::NativeAppRequestOptions& request_options) {
  // The native app UI is an active mode surface, so it is subject to the same
  // restriction as ShowAccountsDialog(): when an actor is driving the tab we
  // must not hand control to a third party application on the user's behalf.
  if (!ShouldShowFedCmUi()) {
    return false;
  }

  ResetDialogState();
  accepts_dismiss_ = true;
  accepts_native_result_ = true;

  if (!TrySetAccountView()) {
    NotifyEmbedderOfResult(FederatedLoginResult::kFrameNotActive);
    return false;
  }

  // Preventative check: do not access any member variables if the native app
  // UI is not initiated or if `ShowNativeAppUi()` destroyed this object.
  base::WeakPtr<ChromeDialogController> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  if (account_view_->ShowNativeAppUi(request_options) && weak_this) {
    feedback_tracker_.OnUiInvoked(ShouldShowFedCmUi());
    return true;
  }
  return false;
}

void ChromeDialogController::OnLoginToIdP(const GURL& idp_config_url,
                                          const GURL& idp_login_url) {
  if (delegate()) {
    delegate()->OnLoginToIdP(idp_config_url, idp_login_url,
                             can_append_hints_for_login_);
  }
}

void ChromeDialogController::OnMoreDetails() {
  if (!accepts_dismiss_) {
    return;
  }
  ResetDialogState();
  feedback_tracker_.OnDismissed(DismissReason::kMoreDetailsButton,
                                /*is_account_selection=*/false);
  if (delegate()) {
    delegate()->OnErrorAcknowledged(/*more_details=*/true);
  }
}

void ChromeDialogController::OnAccountsDisplayed() {
  if (delegate()) {
    delegate()->OnAccountsDisplayed();
  }
}

void ChromeDialogController::OnPopupOpened(content::WebContents* popup) {
  if (delegate()) {
    delegate()->OnPopupOpened(popup);
  }
}

void ChromeDialogController::NotifyNativeAppResult(NativeAppResult result) {
  accepts_dismiss_ = false;
  if (!accepts_native_result_) {
    return;
  }
  accepts_native_result_ = false;
  if (delegate()) {
    delegate()->OnNativeAppResult(std::move(result));
  }
}

void ChromeDialogController::OnNativeAppResult(const std::string& token) {
  NotifyNativeAppResult(NativeAppResult{NativeAppResult::Type::kToken, token});
}

void ChromeDialogController::OnNativeAppError(
    const content::IdentityCredentialTokenError& error) {
  NotifyNativeAppResult(
      NativeAppResult{NativeAppResult::Type::kError, "", error});
}

void ChromeDialogController::OnNativeAppLoginFinished() {
  NotifyNativeAppResult(
      NativeAppResult{NativeAppResult::Type::kLoginFinished, ""});
}

void ChromeDialogController::OnAccountSelected(
    const GURL& idp_config_url,
    const std::string& account_id,
    const content::IdentityRequestAccount::LoginState& login_state) {
  // Do nothing if `OnAccountSelected` is called after `OnDismiss`, which clears
  // `accepts_dismiss_`.
  if (!accepts_dismiss_) {
    return;
  }
  CHECK(awaiting_account_selection_);
  awaiting_account_selection_ = false;

  feedback_tracker_.OnAccountSelected(login_state);

  // We only allow dismiss after account selection on active modes and not on
  // passive mode.
  // TODO(crbug.com/335886093): Figure out whether users can cancel after
  // selecting an account on active mode modal.
  if (rp_mode_ == blink::mojom::RpMode::kPassive) {
    accepts_dismiss_ = false;
  }

  if (delegate()) {
    delegate()->OnAccountSelected(
        idp_config_url, account_id,
        login_state == content::IdentityRequestAccount::LoginState::kSignIn);
  }
}

void ChromeDialogController::OnDismiss(DismissReason dismiss_reason) {
  accepts_native_result_ = false;
  // `OnDismiss` can be called after `OnAccountSelected`, which clears
  // `accepts_dismiss_` in passive mode.
  if (!accepts_dismiss_) {
    return;
  }

  const bool is_account_selection = awaiting_account_selection_;
  const bool is_error_dialog = is_error_dialog_;
  feedback_tracker_.OnDismissed(dismiss_reason, is_account_selection);

  ResetDialogState();
  if (!delegate()) {
    return;
  }
  if (is_error_dialog && dismiss_reason == DismissReason::kGotItButton) {
    delegate()->OnErrorAcknowledged(/*more_details=*/false);
    return;
  }
  delegate()->OnDismissed(dismiss_reason);

  // Do not access member variables from this point onwards because the
  // delegate call may have destroyed this object.
}

std::string ChromeDialogController::GetTitle() const {
  return account_view_->GetTitle();
}

std::optional<std::string> ChromeDialogController::GetSubtitle() const {
  return account_view_->GetSubtitle();
}

bool ChromeDialogController::IsAmbientBubbleUsed() const {
  return account_view_ && account_view_->IsAmbientBubbleUsed();
}

gfx::NativeView ChromeDialogController::GetNativeView() {
  return rp_web_contents_->GetNativeView();
}

content::WebContents* ChromeDialogController::GetWebContents() {
  return rp_web_contents_;
}

void ChromeDialogController::ShowUrl(LinkType type, const GURL& url) {
  if (!account_view_) {
    return;
  }
  // Cannot be invoked if FedCM UI is being shown.
  CHECK(ShouldShowFedCmUi(), base::NotFatalUntil::M162);
  account_view_->ShowUrl(type, url);
}

content::WebContents* ChromeDialogController::ShowModalDialog(
    const GURL& url,
    blink::mojom::RpMode rp_mode) {
  // Preserve `awaiting_account_selection_` and `can_append_hints_for_login_`:
  // closing a login popup returns to the underlying chooser or failure dialog
  // without calling `ShowAccountsDialog()` or `ShowFailureDialog()` again.
  accepts_dismiss_ = true;
  accepts_native_result_ = true;
  is_error_dialog_ = false;
  rp_mode_ = rp_mode;
  feedback_tracker_.SetRpMode(rp_mode);
  if (!TrySetAccountView()) {
    NotifyEmbedderOfResult(FederatedLoginResult::kFrameNotActive);
    return nullptr;
  }

  popup_weak_ptr_factory_.InvalidateWeakPtrs();
  feedback_tracker_.OnModalDialogShown();
  NotifyEmbedderOfResult(FederatedLoginResult::kContinuation);
  // Show the modal dialog even if FedCM UI is not being shown.
  return account_view_->ShowModalDialog(
      url, rp_mode,
      base::BindOnce(&ChromeDialogController::OnPopupOpened,
                     popup_weak_ptr_factory_.GetWeakPtr()));
}

void ChromeDialogController::CloseModalDialog() {
  accepts_native_result_ = false;
  popup_weak_ptr_factory_.InvalidateWeakPtrs();
#if BUILDFLAG(IS_ANDROID)
  // On Android, this method is invoked on the modal dialog controller,
  // which means we may need to initialize the |account_view|.
  if (!account_view_) {
    account_view_ = AccountSelectionView::Create(this);
  }
#endif  // BUILDFLAG(IS_ANDROID)
  CHECK(account_view_);
  account_view_->CloseModalDialog();
}

content::WebContents* ChromeDialogController::GetRpWebContents() {
#if BUILDFLAG(IS_ANDROID)
  // On Android, this method is invoked on the modal dialog controller,
  // which means we may need to initialize the |account_view|.
  if (!account_view_) {
    account_view_ = AccountSelectionView::Create(this);
  }
#endif  // BUILDFLAG(IS_ANDROID)
  CHECK(account_view_);
  return account_view_->GetRpWebContents();
}

void ChromeDialogController::RequestIdPRegistrationPermision(
    const url::Origin& origin,
    base::OnceCallback<void(bool accepted)> callback) {
  permissions::PermissionRequestManager* permission_request_manager =
      permissions::PermissionRequestManager::FromWebContents(rp_web_contents_);

  permission_request_manager->AddRequest(
      rp_web_contents_->GetPrimaryMainFrame(),
      std::make_unique<IdentityProviderPermissionRequest>(origin,
                                                          std::move(callback)));
}

void ChromeDialogController::SetAccountSelectionViewForTesting(
    std::unique_ptr<AccountSelectionView> account_view) {
  account_view_ = std::move(account_view);
}

void ChromeDialogController::SetActingTaskIdForTesting(actor::TaskId task_id) {
  actor_ui_blocker_.SetActingTaskIdForTesting(task_id);
}

void ChromeDialogController::OnFedCmFederatedLoginForTesting(bool success) {
  feedback_tracker_.OnFedCmFederatedLogin(success);
}

bool ChromeDialogController::TrySetAccountView() {
  if (account_view_) {
    return true;
  }
#if BUILDFLAG(IS_ANDROID)
  account_view_ = AccountSelectionView::Create(this);
#else
  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(rp_web_contents_);
  // FedCM is supported in general web content, but not in chrome UI. Of the
  // BrowserWindow types, devtools show Chrome UI and the rest show general web
  // content.
  if (!tab || tab->GetBrowserWindowInterface()->GetType() ==
                  BrowserWindowInterface::Type::TYPE_DEVTOOLS) {
    return false;
  }
  account_view_ = std::make_unique<FedCmAccountSelectionView>(this, tab);
#endif
  account_view_->SetCanShowUi(ShouldShowFedCmUi());
  return true;
}

bool ChromeDialogController::ShouldShowFedCmUi() const {
  return actor_ui_blocker_.ShouldShowUi();
}

void ChromeDialogController::NotifyEmbedderOfResult(
    FederatedLoginResult result) {
  content::webid::FederatedEmbedderLoginRequest* embedder_login_request =
      content::webid::FederatedEmbedderLoginRequest::Get(rp_web_contents_);
  if (embedder_login_request) {
    embedder_login_request->OnFederatedResultReceived(result);
  }
}

}  // namespace webid
