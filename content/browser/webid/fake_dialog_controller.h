// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_WEBID_FAKE_DIALOG_CONTROLLER_H_
#define CONTENT_BROWSER_WEBID_FAKE_DIALOG_CONTROLLER_H_

#include <optional>
#include <string>

#include "base/functional/callback_forward.h"
#include "base/memory/weak_ptr.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/webid/dialog_controller.h"

namespace base {
class Location;
}  // namespace base

namespace content {
class WebContents;

namespace webid {

// This fakes the request dialogs to always provide user consent.
// Used by tests and if the --use-fake-ui-for-fedcm command-line
// flag is provided.
class CONTENT_EXPORT FakeDialogController : public DialogController,
                                            public WebContentsObserver {
 public:
  using TokenError = IdentityCredentialTokenError;

  FakeDialogController(std::optional<std::string> selected_account,
                       WebContents* web_contents);
  ~FakeDialogController() override;

  // DialogController:
  void SetDelegate(Delegate* delegate) override;

  bool ShowLoading(const RelyingPartyData& rp_data,
                   const std::string& idp_for_display,
                   blink::mojom::RpContext rp_context,
                   blink::mojom::RpMode rp_mode) override;

  bool ShowAccounts(const RelyingPartyData& rp_data,
                    std::vector<IdentityProviderDataPtr> idps,
                    std::vector<IdentityRequestAccountPtr> accounts,
                    std::vector<IdentityRequestAccountPtr> filtered_accounts,
                    blink::mojom::RpMode rp_mode,
                    bool is_autofill_disclosure) override;

  bool ShowAutoReauthn(const RelyingPartyData& rp_data,
                       IdentityProviderDataPtr idp,
                       IdentityRequestAccountPtr account,
                       blink::mojom::RpMode rp_mode) override;

  bool ShowIdpLoginPrompt(
      const RelyingPartyData& rp_data,
      IdentityProviderDataPtr idp,
      std::vector<IdentityRequestAccountPtr> filtered_accounts,
      blink::mojom::RpMode rp_mode) override;

  bool ShowError(const RelyingPartyData& rp_data,
                 IdentityProviderDataPtr idp,
                 std::optional<TokenError> error,
                 blink::mojom::RpMode rp_mode) override;

  std::string GetTitle() const override;
  std::optional<std::string> GetSubtitle() const override;

  void ShowUrl(LinkType link_type, const GURL& url) override;

  WebContents* OpenPopup(const IdpPopup& popup,
                         blink::mojom::RpMode rp_mode) override;

  void ClosePopup() override;

  void RequestIdPRegistrationPermision(
      const url::Origin& origin,
      base::OnceCallback<void(bool accepted)> callback) override;

  // WebContentsObserver:
  void WebContentsDestroyed() override;

 private:
  void PostTask(const base::Location& from_here, base::OnceClosure task);
  void NotifyAccountSelected(const GURL& idp_config_url);
  void NotifyPopupDismissed();

  std::optional<std::string> selected_account_;
  std::string title_;
  std::string subtitle_;
  // The caller ensures that this object does not outlive the web_contents_.
  raw_ptr<WebContents> web_contents_;
  // We observe WebContentsDestroyed to ensure that this pointer is valid.
  // Cleared in `ClosePopup()` so programmatic close does not report dismissal
  // in `WebContentsDestroyed()`.
  raw_ptr<WebContents> popup_window_{nullptr};
  base::WeakPtrFactory<FakeDialogController> weak_ptr_factory_{this};
};

}  // namespace webid
}  // namespace content

#endif  // CONTENT_BROWSER_WEBID_FAKE_DIALOG_CONTROLLER_H_
