// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/webid/fake_dialog_controller.h"

#include "base/functional/callback.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/task_runner.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "third_party/blink/public/mojom/webid/federated_request.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"

namespace content::webid {

FakeDialogController::FakeDialogController(
    std::optional<std::string> selected_account,
    WebContents* web_contents)
    : selected_account_(selected_account), web_contents_(web_contents) {}

FakeDialogController::~FakeDialogController() = default;

void FakeDialogController::SetDelegate(Delegate* delegate) {
  if (delegate != this->delegate()) {
    weak_ptr_factory_.InvalidateWeakPtrs();
    Observe(nullptr);
    popup_window_ = nullptr;
  }
  DialogController::SetDelegate(delegate);
}

bool FakeDialogController::ShowAccountsDialog(
    RelyingPartyData rp_data,
    const std::vector<IdentityProviderDataPtr>& idp_list,
    const std::vector<IdentityRequestAccountPtr>& accounts,
    const std::vector<IdentityRequestAccountPtr>& filtered_accounts,
    blink::mojom::RpMode rp_mode) {
  CHECK_GT(accounts.size(), 0ul);
  CHECK_GT(idp_list.size(), 0ul);

  // We're faking this so that browser automation and tests can verify that
  // the RP context was read properly.
  switch (idp_list[0]->rp_context) {
    case blink::mojom::RpContext::kSignIn:
      title_ = "Sign in";
      break;
    case blink::mojom::RpContext::kSignUp:
      title_ = "Sign up";
      break;
    case blink::mojom::RpContext::kUse:
      title_ = "Use";
      break;
    case blink::mojom::RpContext::kContinue:
      title_ = "Continue";
      break;
  };
  if (!rp_data.iframe_for_display.empty()) {
    title_ += " to " + base::UTF16ToUTF8(rp_data.iframe_for_display);
    subtitle_ = "on " + base::UTF16ToUTF8(rp_data.rp_for_display);
  } else {
    title_ += " to " + base::UTF16ToUTF8(rp_data.rp_for_display);
  }

  // Use the provided account, if any. Otherwise do not run the callback right
  // away.
  if (selected_account_ && !is_interception_enabled_) {
    // TODO(crbug.com/364578201): This needs to be augmented to provide the
    // selected IDP. For now use the first one.
    PostTask(FROM_HERE,
             base::BindOnce(&FakeDialogController::NotifyAccountSelected,
                            weak_ptr_factory_.GetWeakPtr(),
                            idp_list[0]->idp_metadata.config_url));
  }
  if (delegate_) {
    delegate_->OnAccountsDisplayed();
  }
  return true;
}

bool FakeDialogController::ShowFailureDialog(
    const RelyingPartyData& rp_data,
    const std::string& idp_for_display,
    blink::mojom::RpContext rp_context,
    blink::mojom::RpMode rp_mode,
    const IdentityProviderMetadata& idp_metadata,
    const std::vector<scoped_refptr<IdentityRequestAccount>>&
        filtered_accounts) {
  title_ = "Confirm IDP Login";
  subtitle_ = "";
  return true;
}

bool FakeDialogController::ShowErrorDialog(
    const RelyingPartyData& rp_data,
    const std::string& idp_for_display,
    blink::mojom::RpContext rp_context,
    blink::mojom::RpMode rp_mode,
    const IdentityProviderMetadata& idp_metadata,
    const std::optional<TokenError>& error) {
  if (!is_interception_enabled_) {
    CHECK(delegate_);
    // We don't need to call PostTask here because we're returning false.
    delegate_->OnDismissed(DismissReason::kOther);
    return false;
  }
  return true;
}

bool FakeDialogController::ShowLoadingDialog(const RelyingPartyData& rp_data,
                                             const std::string& idp_for_display,
                                             blink::mojom::RpContext rp_context,
                                             blink::mojom::RpMode rp_mode) {
  title_ = "Loading";
  subtitle_ = "";
  return true;
}

bool FakeDialogController::ShowVerifyingDialog(
    const RelyingPartyData& rp_data,
    const IdentityProviderDataPtr& idp_data,
    const IdentityRequestAccountPtr& account,
    IdentityRequestAccount::SignInMode sign_in_mode,
    blink::mojom::RpMode rp_mode) {
  title_ = sign_in_mode == IdentityRequestAccount::SignInMode::kAuto
               ? "Signing you in"
               : "Verifying";
  subtitle_ = "";
  if (delegate_) {
    delegate_->OnAccountsDisplayed();
  }
  return true;
}

std::string FakeDialogController::GetTitle() const {
  return title_;
}

std::optional<std::string> FakeDialogController::GetSubtitle() const {
  if (subtitle_.empty()) {
    return std::nullopt;
  }
  return subtitle_;
}

void FakeDialogController::ShowUrl(LinkType link_type, const GURL& url) {
  if (!web_contents_) {
    return;
  }

  OpenURLParams params = OpenURLParams::CreateBrowserInitiated(
      url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui::PAGE_TRANSITION_AUTO_TOPLEVEL);
  web_contents_->GetDelegate()->OpenURLFromTab(
      web_contents_, params, /*navigation_handle_callback=*/{});
}

WebContents* FakeDialogController::ShowModalDialog(
    const GURL& url,
    blink::mojom::RpMode rp_mode) {
  if (!web_contents_) {
    return nullptr;
  }

  // This follows the code in FedCmModalDialogView::ShowPopupWindow.
  OpenURLParams params = OpenURLParams::CreateBrowserInitiated(
      url, ui::mojom::WindowOpenDisposition::kNewPopup,
      ui::PAGE_TRANSITION_AUTO_TOPLEVEL);
  popup_window_ = web_contents_->GetDelegate()->OpenURLFromTab(
      web_contents_, params, /*navigation_handle_callback=*/{});
  Observe(popup_window_);
  return popup_window_;
}

void FakeDialogController::CloseModalDialog() {
  // We do not want to notify dismissal when we close the popup here, because
  // that would abort the signin flow.
  if (popup_window_) {
    // Store this in a local variable to avoid triggering the dangling pointer
    // detector.
    WebContents* web_contents = popup_window_;
    popup_window_ = nullptr;
    web_contents->Close();
  }
}

void FakeDialogController::WebContentsDestroyed() {
  if (popup_window_) {
    popup_window_ = nullptr;
    // Notifying dismissal can trigger FedCM cleanup and delete `this`. Run it
    // asynchronously to avoid destroying `this` while still handling the
    // WebContentsDestroyed observer notification.
    PostTask(FROM_HERE,
             base::BindOnce(&FakeDialogController::NotifyPopupDismissed,
                            weak_ptr_factory_.GetWeakPtr()));
  }
}

void FakeDialogController::RequestIdPRegistrationPermision(
    const url::Origin& origin,
    base::OnceCallback<void(bool accepted)> callback) {
  if (!is_interception_enabled_) {
    PostTask(FROM_HERE, base::BindOnce(std::move(callback), true));
  }
}

void FakeDialogController::PostTask(const base::Location& from_here,
                                    base::OnceClosure task) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(from_here,
                                                           std::move(task));
}

void FakeDialogController::NotifyAccountSelected(const GURL& idp_config_url) {
  if (delegate_) {
    delegate_->OnAccountSelected(idp_config_url, *selected_account_,
                                 /*is_sign_in=*/true);
  }
}

void FakeDialogController::NotifyPopupDismissed() {
  if (delegate_) {
    delegate_->OnDismissed(DismissReason::kOther);
  }
}

}  // namespace content::webid
