// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "device/fido/virtual_fido_device_authenticator.h"

#include <algorithm>

#include "base/containers/to_vector.h"
#include "crypto/hash.h"
#include "device/fido/ctap_get_assertion_request.h"
#include "device/fido/fido_device_authenticator.h"
#include "device/fido/fido_request_handler_base.h"
#include "device/fido/public/fido_constants.h"
#include "device/fido/public/fido_types.h"
#include "device/fido/public/public_key_credential_user_entity.h"

namespace device {

VirtualFidoDeviceAuthenticator::VirtualFidoDeviceAuthenticator(
    std::unique_ptr<VirtualFidoDevice> virtual_fido_device)
    : FidoDeviceAuthenticator(std::move(virtual_fido_device)) {}

VirtualFidoDeviceAuthenticator::~VirtualFidoDeviceAuthenticator() = default;

void VirtualFidoDeviceAuthenticator::GetPlatformCredentialInfoForRequest(
    const CtapGetAssertionRequest& request,
    const CtapGetAssertionOptions& options,
    GetPlatformCredentialInfoForRequestCallback callback) {
  DCHECK_EQ(device()->DeviceTransport(), FidoTransportProtocol::kInternal);

  VirtualFidoDevice* virtual_device = static_cast<VirtualFidoDevice*>(device());
  std::vector<DiscoverableCredentialMetadata> credentials;
  std::array<uint8_t, kRpIdHashLength> rp_id_hash =
      crypto::hash::Sha256(request.rp_id);
  if (request.allow_list.empty()) {
    // Discoverable credentials are found if the allow-list is empty.
    for (const auto& [key, entries] :
         virtual_device->mutable_state()->resident_registrations) {
      if (rp_id_hash == key.first) {
        for (const auto& entry : entries) {
          credentials.emplace_back(
              AuthenticatorType::kOther, request.rp_id, entry.first,
              entry.second.user.value_or(PublicKeyCredentialUserEntity()),
              std::nullopt);
        }
      }
    }
  } else {
    // Otherwise any credentials are found if enumerated in the allowlist.
    for (const auto& [cred_id, registration] :
         virtual_device->mutable_state()->GetAllRegistrations()) {
      if (rp_id_hash == registration->application_parameter &&
          std::ranges::any_of(
              request.allow_list, [&cred_id](const auto& cred_descriptor) {
                return std::ranges::equal(cred_descriptor.id, cred_id);
              })) {
        credentials.emplace_back(
            AuthenticatorType::kOther, request.rp_id, base::ToVector(cred_id),
            registration->user.value_or(PublicKeyCredentialUserEntity()),
            std::nullopt);
      }
    }
  }
  FidoRequestHandlerBase::RecognizedCredential has_credentials =
      credentials.empty() ? FidoRequestHandlerBase::RecognizedCredential::
                                kNoRecognizedCredential
                          : FidoRequestHandlerBase::RecognizedCredential::
                                kHasRecognizedCredential;
  std::move(callback).Run(std::move(credentials), has_credentials);
}

}  // namespace device
