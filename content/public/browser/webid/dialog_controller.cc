// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/public/browser/webid/dialog_controller.h"

#include <memory>
#include <optional>

#include "content/public/browser/web_contents.h"
#include "content/public/browser/webid/identity_credential_source.h"

namespace content {

ClientMetadata::ClientMetadata(const GURL& terms_of_service_url,
                               const GURL& privacy_policy_url,
                               const GURL& brand_icon_url,
                               const gfx::Image& brand_decoded_icon)
    : terms_of_service_url{terms_of_service_url},
      privacy_policy_url(privacy_policy_url),
      brand_icon_url(brand_icon_url),
      brand_decoded_icon(brand_decoded_icon) {}
ClientMetadata::ClientMetadata(const ClientMetadata& other) = default;
ClientMetadata::~ClientMetadata() = default;

IdentityProviderMetadata::IdentityProviderMetadata() = default;
IdentityProviderMetadata::~IdentityProviderMetadata() = default;
IdentityProviderMetadata::IdentityProviderMetadata(
    const IdentityProviderMetadata& other) = default;

IdentityProviderData::IdentityProviderData(
    const std::string& idp_for_display,
    const IdentityProviderMetadata& idp_metadata,
    const ClientMetadata& client_metadata,
    blink::mojom::RpContext rp_context,
    std::optional<blink::mojom::Format> format,
    const std::vector<IdentityRequestDialogDisclosureField>& disclosure_fields,
    bool has_login_status_mismatch)
    : idp_for_display{idp_for_display},
      idp_metadata{idp_metadata},
      client_metadata{client_metadata},
      rp_context(rp_context),
      format(format),
      disclosure_fields(disclosure_fields),
      has_login_status_mismatch(has_login_status_mismatch) {}

IdentityProviderData::~IdentityProviderData() = default;

RelyingPartyData::RelyingPartyData(const std::u16string& rp_for_display,
                                   const std::u16string& iframe_for_display,
                                   bool display_strings_may_change)
    : rp_for_display(rp_for_display),
      iframe_for_display(iframe_for_display),
      display_strings_may_change(display_strings_may_change) {}
RelyingPartyData::RelyingPartyData(const RelyingPartyData& other) = default;
RelyingPartyData::~RelyingPartyData() = default;

NativeAppRequestOptions::NativeAppRequestOptions() = default;
NativeAppRequestOptions::NativeAppRequestOptions(
    const GURL& config_url,
    const url::Origin& rp_origin,
    const std::string& assertion_params,
    const std::string& login_hint,
    const std::string& domain_hint)
    : config_url(config_url),
      rp_origin(rp_origin),
      assertion_params(assertion_params),
      login_hint(login_hint),
      domain_hint(domain_hint) {}
NativeAppRequestOptions::NativeAppRequestOptions(
    const NativeAppRequestOptions& other) = default;
NativeAppRequestOptions::NativeAppRequestOptions(
    NativeAppRequestOptions&& other) = default;
NativeAppRequestOptions& NativeAppRequestOptions::operator=(
    const NativeAppRequestOptions& other) = default;
NativeAppRequestOptions& NativeAppRequestOptions::operator=(
    NativeAppRequestOptions&& other) = default;
NativeAppRequestOptions::~NativeAppRequestOptions() = default;

namespace webid {

IdpPopup::IdpPopup() = default;
IdpPopup::IdpPopup(Type type, const GURL& idp_config_url, const GURL& url)
    : type(type), idp_config_url(idp_config_url), url(url) {}
IdpPopup::IdpPopup(const IdpPopup&) = default;
IdpPopup::IdpPopup(IdpPopup&&) noexcept = default;
IdpPopup& IdpPopup::operator=(const IdpPopup&) = default;
IdpPopup& IdpPopup::operator=(IdpPopup&&) = default;
IdpPopup::~IdpPopup() = default;

void DialogController::SetDelegate(Delegate* delegate) {
  delegate_ = delegate;
}

int DialogController::GetBrandIconIdealSize(blink::mojom::RpMode rp_mode) {
  return 0;
}

int DialogController::GetBrandIconMinimumSize(blink::mojom::RpMode rp_mode) {
  return 0;
}

void DialogController::SetIsInterceptionEnabled(bool enabled) {
  is_interception_enabled_ = enabled;
}

void DialogController::GetPassiveDialogVolume(
    GetPassiveDialogVolumeCallback cb) {
  std::move(cb).Run(PassiveDialogVolume::kDefault);
}

bool DialogController::ShowLoading(const RelyingPartyData& rp_data,
                                   const std::string& idp_for_display,
                                   blink::mojom::RpContext rp_context,
                                   blink::mojom::RpMode rp_mode) {
  if (!is_interception_enabled_) {
    if (delegate_) {
      delegate_->OnDismissed(DismissReason::kOther);
    }
    return false;
  }
  return true;
}

bool DialogController::ShowAccounts(
    const RelyingPartyData& rp_data,
    std::vector<IdentityProviderDataPtr> idps,
    std::vector<IdentityRequestAccountPtr> accounts,
    std::vector<IdentityRequestAccountPtr> filtered_accounts,
    blink::mojom::RpMode rp_mode,
    bool is_autofill_disclosure) {
  if (!is_interception_enabled_) {
    if (delegate_) {
      delegate_->OnDismissed(DismissReason::kOther);
    }
    return false;
  }
  return true;
}

bool DialogController::ShowAutoReauthn(const RelyingPartyData& rp_data,
                                       IdentityProviderDataPtr idp,
                                       IdentityRequestAccountPtr account,
                                       blink::mojom::RpMode rp_mode) {
  if (!is_interception_enabled_) {
    return false;
  }
  return true;
}

bool DialogController::ShowIdpLoginPrompt(
    const RelyingPartyData& rp_data,
    IdentityProviderDataPtr idp,
    std::vector<IdentityRequestAccountPtr> filtered_accounts,
    blink::mojom::RpMode rp_mode) {
  if (!is_interception_enabled_) {
    if (delegate_) {
      delegate_->OnDismissed(DismissReason::kOther);
    }
    return false;
  }
  return true;
}

bool DialogController::ShowError(
    const RelyingPartyData& rp_data,
    IdentityProviderDataPtr idp,
    std::optional<IdentityCredentialTokenError> error,
    blink::mojom::RpMode rp_mode) {
  if (!is_interception_enabled_) {
    if (delegate_) {
      delegate_->OnDismissed(DismissReason::kOther);
    }
    return false;
  }
  return true;
}

bool DialogController::ShowNativeAppUi(
    const NativeAppRequestOptions& request_options) {
  return false;
}

std::string DialogController::GetTitle() const {
  return std::string();
}

std::optional<std::string> DialogController::GetSubtitle() const {
  return std::nullopt;
}

bool DialogController::IsAmbientBubbleUsed() const {
  return false;
}

void DialogController::ShowUrl(LinkType type, const GURL& url) {}

WebContents* DialogController::OpenPopup(const IdpPopup& popup,
                                         blink::mojom::RpMode rp_mode) {
  if (!is_interception_enabled_ && delegate_) {
    delegate_->OnDismissed(DismissReason::kOther);
  }
  return nullptr;
}

void DialogController::ClosePopup() {}

WebContents* DialogController::GetRpWebContents() {
  return nullptr;
}

void DialogController::RequestIdPRegistrationPermision(
    const url::Origin& origin,
    base::OnceCallback<void(bool accepted)> callback) {
  std::move(callback).Run(false);
}

void DialogController::NotifyAutofillSourceReadyForTesting() {}

}  // namespace webid

}  // namespace content
