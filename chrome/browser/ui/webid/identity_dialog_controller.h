// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBID_IDENTITY_DIALOG_CONTROLLER_H_
#define CHROME_BROWSER_UI_WEBID_IDENTITY_DIALOG_CONTROLLER_H_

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
#include "content/public/browser/webid/identity_request_dialog_controller.h"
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

using AccountSelectionCallback =
    content::IdentityRequestDialogController::AccountSelectionCallback;
using DismissCallback =
    content::IdentityRequestDialogController::DismissCallback;
using IdentityProviderDataPtr = scoped_refptr<content::IdentityProviderData>;
using IdentityRequestAccountPtr =
    scoped_refptr<content::IdentityRequestAccount>;
using TokenError = content::IdentityCredentialTokenError;

class IdentityDialogControllerBrowserTest;

// The IdentityDialogController controls the views that are used across
// browser-mediated federated sign-in flows.
class IdentityDialogController
    : public content::IdentityRequestDialogController,
      public AccountSelectionView::Delegate {
 public:
  using UserAction = webid::UiFeedbackTracker::UserAction;

  explicit IdentityDialogController(
      content::WebContents* rp_web_contents,
      segmentation_platform::SegmentationPlatformService* service = nullptr,
      optimization_guide::OptimizationGuideDecider* decider = nullptr);

  IdentityDialogController(const IdentityDialogController&) = delete;
  IdentityDialogController& operator=(const IdentityDialogController&) = delete;

  ~IdentityDialogController() override;

  // content::IdentityRequestDelegate
  int GetBrandIconMinimumSize(blink::mojom::RpMode rp_mode) override;
  int GetBrandIconIdealSize(blink::mojom::RpMode rp_mode) override;

  // content::IdentityRequestDialogController
  void GetPassiveDialogVolume(GetPassiveDialogVolumeCallback cb) override;
  bool ShowAccountsDialog(
      content::RelyingPartyData rp_data,
      const std::vector<IdentityProviderDataPtr>& identity_provider_data,
      const std::vector<IdentityRequestAccountPtr>& accounts,
      const std::vector<IdentityRequestAccountPtr>& filtered_accounts,
      blink::mojom::RpMode rp_mode,
      AccountSelectionCallback on_selected,
      LoginToIdPCallback on_add_account,
      DismissCallback dismiss_callback,
      AccountsDisplayedCallback accounts_displayed_callback) override;
  bool ShowFailureDialog(
      const content::RelyingPartyData& rp_data,
      const std::string& idp_for_display,
      blink::mojom::RpContext rp_context,
      blink::mojom::RpMode rp_mode,
      const content::IdentityProviderMetadata& idp_metadata,
      const std::vector<IdentityRequestAccountPtr>& filtered_accounts,
      DismissCallback dismiss_callback,
      LoginToIdPCallback login_callback) override;
  bool ShowErrorDialog(const content::RelyingPartyData& rp_data,
                       const std::string& idp_for_display,
                       blink::mojom::RpContext rp_context,
                       blink::mojom::RpMode rp_mode,
                       const content::IdentityProviderMetadata& idp_metadata,
                       const std::optional<TokenError>& error,
                       DismissCallback dismiss_callback,
                       MoreDetailsCallback more_details_callback) override;
  bool ShowLoadingDialog(const content::RelyingPartyData& rp_data,
                         const std::string& idp_for_display,
                         blink::mojom::RpContext rp_context,
                         blink::mojom::RpMode rp_mode,
                         DismissCallback dismiss_callback) override;
  bool ShowVerifyingDialog(
      const content::RelyingPartyData& rp_data,
      const IdentityProviderDataPtr& idp_data,
      const IdentityRequestAccountPtr& account,
      Account::SignInMode sign_in_mode,
      blink::mojom::RpMode rp_mode,
      AccountsDisplayedCallback accounts_displayed_callback) override;
  bool ShowNativeAppUi(const content::NativeAppRequestOptions& request_options,
                       DismissCallback dismiss_callback,
                       NativeAppResultCallback native_result_callback) override;

  std::string GetTitle() const override;
  std::optional<std::string> GetSubtitle() const override;
  bool IsAmbientBubbleUsed() const override;

  void ShowUrl(LinkType type, const GURL& url) override;
  // Show a modal dialog that loads content from the IdP in a WebView.
  content::WebContents* ShowModalDialog(
      const GURL& url,
      blink::mojom::RpMode rp_mode,
      DismissCallback dismiss_callback,
      content::IdentityRequestDialogController::ShownModalAsyncCallback
          on_shown_async,
      NativeAppResultCallback native_result_callback) override;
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
  content::IdentityRequestDialogController::PassiveDialogVolume
  GetPassiveDialogVolume() const override;

  // Allows setting a mock AccountSelectionView for testing purposes.
  void SetAccountSelectionViewForTesting(
      std::unique_ptr<AccountSelectionView> account_view);

  // Set acting_task_id for testing purposes.
  void SetActingTaskIdForTesting(actor::TaskId task_id);

  // Simulates `WebContentsObserver::OnFedCmFederatedLogin` for testing
  // purposes.
  void OnFedCmFederatedLoginForTesting(bool success);

 private:
  friend class IdentityDialogControllerTest;
  friend class IdentityDialogControllerBrowserTest;

  // Attempts to set `account_view_` if it is not already set -- directly on
  // Android, via TabFeatures on desktop.
  bool TrySetAccountView();

  // Whether to show FedCM UI or not.
  bool ShouldShowFedCmUi() const;

  void OnCanShowUiChanged(bool can_show_ui);

  void NotifyEmbedderOfResult(content::webid::FederatedLoginResult result);

  AccountSelectionCallback on_account_selection_;
  DismissCallback on_dismiss_;
  NativeAppResultCallback on_native_result_;
  LoginToIdPCallback on_login_;
  MoreDetailsCallback on_more_details_;
  AccountsDisplayedCallback on_accounts_displayed_;
  raw_ptr<content::WebContents> rp_web_contents_{nullptr};
  blink::mojom::RpMode rp_mode_ = blink::mojom::RpMode::kPassive;

  webid::UiFeedbackTracker feedback_tracker_;

  // Declared after `feedback_tracker_` so the view is destroyed while
  // `feedback_tracker_` remains valid.
  std::unique_ptr<AccountSelectionView> account_view_{nullptr};

  // Declared after `feedback_tracker_` and `account_view_` because its
  // `OnCanShowUiChanged` callback captures `base::Unretained(this)` and
  // accesses both, so it must unsubscribe before either is torn down.
  webid::ActorUiBlocker actor_ui_blocker_;

  base::WeakPtrFactory<IdentityDialogController> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_UI_WEBID_IDENTITY_DIALOG_CONTROLLER_H_
