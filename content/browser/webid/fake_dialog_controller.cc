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

bool FakeDialogController::ShowLoading(const RelyingPartyData& rp_data,
                                       const std::string& idp_for_display,
                                       blink::mojom::RpContext rp_context,
                                       blink::mojom::RpMode rp_mode) {
  title_ = "Loading";
  subtitle_ = "";
  return true;
}

bool FakeDialogController::ShowAccounts(
    const RelyingPartyData& rp_data,
    std::vector<IdentityProviderDataPtr> idps,
    std::vector<IdentityRequestAccountPtr> accounts,
    std::vector<IdentityRequestAccountPtr> filtered_accounts,
    blink::mojom::RpMode rp_mode,
    bool is_autofill_disclosure) {
  CHECK_GT(accounts.size(), 0ul);
  CHECK_GT(idps.size(), 0ul);

  // We're faking this so that browser automation and tests can verify that
  // the RP context was read properly.
  switch (idps[0]->rp_context) {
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
                            idps[0]->idp_metadata.config_url));
  }
  if (delegate()) {
    delegate()->OnAccountsDisplayed();
  }
  return true;
}

bool FakeDialogController::ShowAutoReauthn(const RelyingPartyData& rp_data,
                                           IdentityProviderDataPtr idp,
                                           IdentityRequestAccountPtr account,
                                           blink::mojom::RpMode rp_mode) {
  title_ = "Signing you in";
  subtitle_ = "";
  if (delegate()) {
    delegate()->OnAccountsDisplayed();
  }
  return true;
}

bool FakeDialogController::ShowIdpLoginPrompt(
    const RelyingPartyData& rp_data,
    IdentityProviderDataPtr idp,
    std::vector<IdentityRequestAccountPtr> filtered_accounts,
    blink::mojom::RpMode rp_mode) {
  title_ = "Confirm IDP Login";
  subtitle_ = "";
  return true;
}

bool FakeDialogController::ShowError(const RelyingPartyData& rp_data,
                                     IdentityProviderDataPtr idp,
                                     std::optional<TokenError> error,
                                     blink::mojom::RpMode rp_mode) {
  if (!is_interception_enabled_) {
    CHECK(delegate());
    // We don't need to call PostTask here because we're returning false.
    delegate()->OnDismissed(DismissReason::kOther);
    return false;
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

WebContents* FakeDialogController::OpenPopup(const IdpPopup& popup,
                                             blink::mojom::RpMode rp_mode) {
  if (!web_contents_) {
    return nullptr;
  }

  // This follows the code in FedCmModalDialogView::ShowPopupWindow.
  OpenURLParams params = OpenURLParams::CreateBrowserInitiated(
      popup.url, ui::mojom::WindowOpenDisposition::kNewPopup,
      ui::PAGE_TRANSITION_AUTO_TOPLEVEL);
  popup_window_ = web_contents_->GetDelegate()->OpenURLFromTab(
      web_contents_, params, /*navigation_handle_callback=*/{});
  Observe(popup_window_);
  return popup_window_;
}

void FakeDialogController::ClosePopup() {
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
  if (delegate()) {
    delegate()->OnAccountSelected(idp_config_url, *selected_account_,
                                  /*is_sign_in=*/true);
  }
}

void FakeDialogController::NotifyPopupDismissed() {
  if (delegate()) {
    delegate()->OnDismissed(DismissReason::kOther);
  }
}

}  // namespace content::webid
