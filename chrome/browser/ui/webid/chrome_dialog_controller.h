// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBID_CHROME_DIALOG_CONTROLLER_H_
#define CHROME_BROWSER_UI_WEBID_CHROME_DIALOG_CONTROLLER_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/ui/webid/account_selection_view.h"
#include "chrome/browser/ui/webid/actor_ui_blocker.h"
#include "chrome/browser/ui/webid/ui_feedback_tracker.h"
#include "components/actor/core/task_id.h"
#include "content/public/browser/webid/dialog_controller.h"
#include "third_party/blink/public/mojom/webid/federated_request.mojom-shared.h"
#include "ui/gfx/native_ui_types.h"

namespace content {
class WebContents;

namespace webid {
enum class FederatedLoginResult;
}  // namespace webid
}  // namespace content

namespace optimization_guide {
class OptimizationGuideDecider;
}

namespace segmentation_platform {
class SegmentationPlatformService;
}

namespace webid {

class ChromeDialogControllerBrowserTest;

// ChromeDialogController controls the views that are used across
// browser-mediated federated sign-in flows.
class ChromeDialogController : public content::webid::DialogController,
                               public AccountSelectionView::Delegate {
 public:
  using UserAction = UiFeedbackTracker::UserAction;

  explicit ChromeDialogController(
      content::WebContents* rp_web_contents,
      segmentation_platform::SegmentationPlatformService* service = nullptr,
      optimization_guide::OptimizationGuideDecider* decider = nullptr);

  ChromeDialogController(const ChromeDialogController&) = delete;
  ChromeDialogController& operator=(const ChromeDialogController&) = delete;

  ~ChromeDialogController() override;

  // content::webid::DialogController:
  void SetDelegate(
      content::webid::DialogController::Delegate* delegate) override;
  int GetBrandIconMinimumSize(blink::mojom::RpMode rp_mode) override;
  int GetBrandIconIdealSize(blink::mojom::RpMode rp_mode) override;
  void GetPassiveDialogVolume(GetPassiveDialogVolumeCallback cb) override;
  bool ShowAccountsDialog(
      content::RelyingPartyData rp_data,
      const std::vector<IdentityProviderDataPtr>& identity_provider_data,
      const std::vector<IdentityRequestAccountPtr>& accounts,
      const std::vector<IdentityRequestAccountPtr>& filtered_accounts,
      blink::mojom::RpMode rp_mode) override;
  bool ShowFailureDialog(
      const content::RelyingPartyData& rp_data,
      const std::string& idp_for_display,
      blink::mojom::RpContext rp_context,
      blink::mojom::RpMode rp_mode,
      const content::IdentityProviderMetadata& idp_metadata,
      const std::vector<IdentityRequestAccountPtr>& filtered_accounts) override;
  bool ShowErrorDialog(const content::RelyingPartyData& rp_data,
                       const std::string& idp_for_display,
                       blink::mojom::RpContext rp_context,
                       blink::mojom::RpMode rp_mode,
                       const content::IdentityProviderMetadata& idp_metadata,
                       const std::optional<TokenError>& error) override;
  bool ShowLoadingDialog(const content::RelyingPartyData& rp_data,
                         const std::string& idp_for_display,
                         blink::mojom::RpContext rp_context,
                         blink::mojom::RpMode rp_mode) override;
  bool ShowVerifyingDialog(const content::RelyingPartyData& rp_data,
                           const IdentityProviderDataPtr& idp_data,
                           const IdentityRequestAccountPtr& account,
                           Account::SignInMode sign_in_mode,
                           blink::mojom::RpMode rp_mode) override;
  bool ShowNativeAppUi(
      const content::NativeAppRequestOptions& request_options) override;

  std::string GetTitle() const override;
  std::optional<std::string> GetSubtitle() const override;
  bool IsAmbientBubbleUsed() const override;

  void ShowUrl(LinkType type, const GURL& url) override;
  // Show a modal dialog that loads content from the IdP in a WebView.
  content::WebContents* ShowModalDialog(const GURL& url,
                                        blink::mojom::RpMode rp_mode) override;
  void CloseModalDialog() override;
  content::WebContents* GetRpWebContents() override;
  void RequestIdPRegistrationPermision(
      const url::Origin& origin,
      base::OnceCallback<void(bool accepted)> callback) override;

  // AccountSelectionView::Delegate:
  void OnAccountSelected(
      const GURL& idp_config_url,
      const std::string& account_id,
      const content::IdentityRequestAccount::LoginState& login_state) override;
  void OnDismiss(DismissReason dismiss_reason) override;
  void OnLoginToIdP(const GURL& idp_config_url,
                    const GURL& idp_login_url) override;
  void OnMoreDetails() override;
  void OnAccountsDisplayed() override;
  void OnNativeAppResult(const std::string& token) override;
  void OnNativeAppError(
      const content::IdentityCredentialTokenError& error) override;
  void OnNativeAppLoginFinished() override;
  gfx::NativeView GetNativeView() override;
  content::WebContents* GetWebContents() override;
  PassiveDialogVolume GetPassiveDialogVolume() const override;

  // Allows setting a mock AccountSelectionView for testing purposes.
  void SetAccountSelectionViewForTesting(
      std::unique_ptr<AccountSelectionView> account_view);

  // Set acting_task_id for testing purposes.
  void SetActingTaskIdForTesting(actor::TaskId task_id);

  // Simulates `WebContentsObserver::OnFedCmFederatedLogin` for testing
  // purposes.
  void OnFedCmFederatedLoginForTesting(bool success);

 private:
  friend class ChromeDialogControllerTest;
  friend class ChromeDialogControllerBrowserTest;

  // Attempts to set `account_view_` if it is not already set -- directly on
  // Android, via TabFeatures on desktop.
  bool TrySetAccountView();

  // Whether to show FedCM UI or not.
  bool ShouldShowFedCmUi() const;

  void OnCanShowUiChanged(bool can_show_ui);
  void OnPopupOpened(content::WebContents* popup);
  void NotifyNativeAppResult(NativeAppResult result);
  void ResetDialogState();

  void NotifyEmbedderOfResult(content::webid::FederatedLoginResult result);

  // Whether the active dialog accepts a dismissal (false once dismissed, after
  // passive-mode account selection, or after a native app result).
  bool accepts_dismiss_ = false;
  // Whether an accounts dialog is currently awaiting account selection.
  bool awaiting_account_selection_ = false;
  // Whether `OnLoginToIdP()` should forward `can_append_hints = true` (true
  // for failure dialogs, false for accounts dialogs).
  bool can_append_hints_for_login_ = false;
  // Whether the current dialog is an error dialog (so `kGotItButton` routes to
  // `Delegate::OnErrorAcknowledged(false)`).
  bool is_error_dialog_ = false;
  // Whether a native app UI or modal popup is awaiting a native app result.
  bool accepts_native_result_ = false;
  raw_ptr<content::WebContents> rp_web_contents_{nullptr};
  blink::mojom::RpMode rp_mode_ = blink::mojom::RpMode::kPassive;

  UiFeedbackTracker feedback_tracker_;

  // Declared after `feedback_tracker_` so the view is destroyed while
  // `feedback_tracker_` remains valid.
  std::unique_ptr<AccountSelectionView> account_view_{nullptr};

  // Declared after `feedback_tracker_` and `account_view_` because its
  // `OnCanShowUiChanged` callback captures `base::Unretained(this)` and
  // accesses both, so it must unsubscribe before either is torn down.
  ActorUiBlocker actor_ui_blocker_;

  // Invalidated whenever the delegate changes or a new modal dialog is shown so
  // an async popup association from an earlier request or popup cannot notify a
  // newer delegate.
  base::WeakPtrFactory<ChromeDialogController> popup_weak_ptr_factory_{this};
  base::WeakPtrFactory<ChromeDialogController> weak_ptr_factory_{this};
};

}  // namespace webid

#endif  // CHROME_BROWSER_UI_WEBID_CHROME_DIALOG_CONTROLLER_H_
