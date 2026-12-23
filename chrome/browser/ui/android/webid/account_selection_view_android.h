// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_ANDROID_WEBID_ACCOUNT_SELECTION_VIEW_ANDROID_H_
#define CHROME_BROWSER_UI_ANDROID_WEBID_ACCOUNT_SELECTION_VIEW_ANDROID_H_

#include <string>
#include <vector>

#include "base/containers/flat_map.h"
#include "chrome/browser/ui/android/webid/internal/jni/AccountSelectionBridge_shared_jni.h"
#include "chrome/browser/ui/webid/account_selection_view.h"
#include "content/public/browser/web_contents.h"
#include "third_party/blink/public/mojom/webid/federated_request.mojom-shared.h"

using IdentityProviderDataPtr = scoped_refptr<content::IdentityProviderData>;
using IdentityRequestAccountPtr =
    scoped_refptr<content::IdentityRequestAccount>;
using TokenError = content::IdentityCredentialTokenError;

// This class provides an implementation of the AccountSelectionView interface
// and communicates via JNI with its AccountSelectionBridge Java counterpart.
class AccountSelectionViewAndroid : public AccountSelectionView {
 public:
  explicit AccountSelectionViewAndroid(
      AccountSelectionView::Delegate* delegate);
  ~AccountSelectionViewAndroid() override;

  // AccountSelectionView:
  void OnPageActionClicked() override;
  bool Show(
      const content::RelyingPartyData& rp_data,
      const std::vector<IdentityProviderDataPtr>& idp_list,
      const std::vector<IdentityRequestAccountPtr>& accounts,
      blink::mojom::RpMode rp_mode,
      const std::vector<IdentityRequestAccountPtr>& new_accounts) override;
  bool ShowFailureDialog(
      const content::RelyingPartyData& rp_data,
      const std::string& idp_for_display,
      blink::mojom::RpContext rp_context,
      blink::mojom::RpMode rp_mode,
      const content::IdentityProviderMetadata& idp_metadata) override;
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
  void ShowUrl(LinkType link_type, const GURL& url) override;
  content::WebContents* ShowModalDialog(
      const GURL& url,
      blink::mojom::RpMode rp_mode,
      content::webid::DialogController::ShownModalAsyncCallback on_shown_async)
      override;
  void CloseModalDialog() override;
  content::WebContents* GetRpWebContents() override;
  void SetCanShowUi(bool can_show_ui) override;

  void OnAccountSelected(const GURL& idp_config_url,
                         const std::string& account_id,
                         bool is_sign_in);
  void OnDismiss(int32_t dismiss_reason);
  void OnLoginToIdP(const GURL& idp_config_url, const GURL& idp_login_url);
  void OnMoreDetails();
  void OnAccountsDisplayed();
  void OnNativeAppResult(const std::string& token);
  void OnNativeAppError(const std::string& code, const GURL& url);
  void OnNativeAppLoginFinished();
  void OnModalDialogAssociated(content::WebContents* web_contents);

  static std::vector<jni_zero::ScopedJavaLocalRef<jobject>>
  ConvertToJavaIdentityProvidersListForTesting(
      const std::vector<IdentityProviderDataPtr>& identity_providers,
      const base::flat_map<IdentityProviderDataPtr,
                           jni_zero::ScopedJavaLocalRef<jobject>>&
          identity_providers_map);

 private:
  jni_zero::ScopedJavaLocalRef<JNativeAppRequestOptions>
  ConvertToJavaNativeAppRequestOptions(
      JNIEnv* env,
      const content::NativeAppRequestOptions& request_options);

  // Returns either true if the java counterpart of this bridge is initialized
  // successfully or false if the creation failed.
  bool MaybeCreateJavaObject(std::optional<blink::mojom::RpMode> rp_mode);

  // Applies to both active mode (modal) and passive mode (widget/bottom sheet).
  bool can_show_ui_ = true;
  // The callback passed to the last `ShowModalDialog()` call. The Custom Tab
  // that it opened can't be returned from `ShowModalDialog()`, so this is run
  // with its WebContents once the Custom Tab is associated with this object.
  // See `OnModalDialogAssociated()`.
  content::webid::DialogController::ShownModalAsyncCallback on_shown_async_;
  jni_zero::ScopedJavaGlobalRef<JAccountSelectionBridge> java_object_internal_;
};

#endif  // CHROME_BROWSER_UI_ANDROID_WEBID_ACCOUNT_SELECTION_VIEW_ANDROID_H_
