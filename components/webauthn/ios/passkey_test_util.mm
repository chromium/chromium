// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "components/webauthn/ios/passkey_test_util.h"

#import <memory>

#import "base/rand_util.h"
#import "components/webauthn/ios/passkey_request_params.h"
#import "device/fido/public/fido_constants.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/security/security_style.h"
#import "ios/web/public/security/ssl_status.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "net/cert/x509_certificate.h"
#import "net/cert/x509_util.h"
#import "ui/base/page_transition_types.h"

namespace webauthn {

void SetUpNavigationStateForWebState(web::FakeWebState* web_state,
                                     const GURL& url) {
  web_state->SetCurrentURL(url);
  web_state->SetContentIsHTML(true);

  auto navigation_manager = std::make_unique<web::FakeNavigationManager>();
  navigation_manager->AddItem(url, ui::PAGE_TRANSITION_TYPED);
  web::NavigationItem* item = navigation_manager->GetItemAtIndex(
      navigation_manager->GetLastCommittedItemIndex());
  if (url.SchemeIsCryptographic()) {
    item->GetSSL().certificate = net::X509Certificate::CreateFromBytes(
        net::x509_util::CreateUnusableCert("CN=example.com"));
    item->GetSSL().security_style = web::SECURITY_STYLE_AUTHENTICATED;
  } else {
    item->GetSSL().security_style = web::SECURITY_STYLE_UNAUTHENTICATED;
  }
  navigation_manager->SetVisibleItem(item);
  navigation_manager->SetLastCommittedItem(item);
  web_state->SetNavigationManager(std::move(navigation_manager));
}

std::vector<uint8_t> AsByteVector(std::string_view str) {
  return std::vector<uint8_t>(str.begin(), str.end());
}

sync_pb::WebauthnCredentialSpecifics GetTestPasskey(
    const std::string& credential_id) {
  sync_pb::WebauthnCredentialSpecifics passkey;
  passkey.set_rp_id(kRpId);
  passkey.set_credential_id(credential_id);
  passkey.set_sync_id(base::RandBytesAsString(16));
  passkey.set_user_id(base::RandBytesAsString(16));
  passkey.set_user_name(base::RandBytesAsString(16));
  passkey.set_user_display_name(base::RandBytesAsString(16));
  return passkey;
}

PasskeyRequestParams BuildPasskeyRequestParams(
    device::UserVerificationRequirement user_verification,
    std::string request_id,
    std::string frame_id) {
  IOSPasskeyClient::RequestInfo request_info(frame_id, request_id);
  device::PublicKeyCredentialRpEntity rp_entity(kRpId);
  std::vector<uint8_t> challenge;
  PasskeyRequestParams::RequestType request_type =
      PasskeyRequestParams::RequestType::kModal;
  PasskeyExtensionData extension_data;
  return PasskeyRequestParams(std::move(request_info), std::move(rp_entity),
                              std::move(challenge), user_verification,
                              request_type, std::move(extension_data));
}

RegistrationRequestParams BuildRegistrationRequestParams(
    const std::vector<device::PublicKeyCredentialDescriptor>&
        exclude_credentials,
    device::UserVerificationRequirement user_verification,
    std::string request_id,
    std::string frame_id) {
  device::PublicKeyCredentialUserEntity user_entity;
  return RegistrationRequestParams(
      BuildPasskeyRequestParams(user_verification, request_id, frame_id),
      std::move(user_entity), exclude_credentials,
      device::CoseAlgorithmIdentifier::kEs256);
}

AssertionRequestParams BuildAssertionRequestParams(
    const std::vector<device::PublicKeyCredentialDescriptor>& allow_credentials,
    device::UserVerificationRequirement user_verification,
    std::string request_id,
    std::string frame_id) {
  return AssertionRequestParams(
      BuildPasskeyRequestParams(user_verification, request_id, frame_id),
      allow_credentials);
}

}  // namespace webauthn
