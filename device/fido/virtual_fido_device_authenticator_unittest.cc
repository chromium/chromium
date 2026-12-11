// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "device/fido/virtual_fido_device_authenticator.h"

#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "crypto/hash.h"
#include "device/fido/ctap_get_assertion_request.h"
#include "device/fido/discoverable_credential_metadata.h"
#include "device/fido/fido_request_handler_base.h"
#include "device/fido/public/fido_constants.h"
#include "device/fido/public/fido_transport_protocol.h"
#include "device/fido/public/fido_types.h"
#include "device/fido/public/public_key_credential_descriptor.h"
#include "device/fido/public/public_key_credential_rp_entity.h"
#include "device/fido/public/public_key_credential_user_entity.h"
#include "device/fido/virtual_ctap2_device.h"
#include "device/fido/virtual_fido_device.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace device {

namespace {

using CredentialInfoFuture =
    base::test::TestFuture<std::vector<DiscoverableCredentialMetadata>,
                           FidoRequestHandlerBase::RecognizedCredential>;

class VirtualFidoDeviceAuthenticatorTest : public testing::Test {
 protected:
  void SetUp() override {
    VirtualCtap2Device::Config config;
    config.pin_support = true;
    config.resident_key_support = true;
    config.pin_uv_auth_token_support = true;
    config.ctap2_versions = {Ctap2Version::kCtap2_1};

    authenticator_state_ = base::MakeRefCounted<VirtualFidoDevice::State>();
    auto virtual_device =
        std::make_unique<VirtualCtap2Device>(authenticator_state_, config);
    virtual_device_ = virtual_device.get();
    authenticator_ = std::make_unique<VirtualFidoDeviceAuthenticator>(
        std::move(virtual_device));

    base::test::TestFuture<void> future;
    authenticator_->InitializeAuthenticator(future.GetCallback());
    EXPECT_TRUE(future.Wait());
  }

 protected:
  scoped_refptr<VirtualFidoDevice::State> authenticator_state_;
  std::unique_ptr<VirtualFidoDeviceAuthenticator> authenticator_;
  raw_ptr<VirtualCtap2Device> virtual_device_;

 private:
  base::test::SingleThreadTaskEnvironment task_environment_;
};

TEST_F(VirtualFidoDeviceAuthenticatorTest,
       TestGetPlatformCredentialInfoForRequest) {
  constexpr char kRpId[] = "forgerfamily.com";
  CtapGetAssertionRequest request(kRpId, /*client_data_json=*/"");
  authenticator_state_->transport = FidoTransportProtocol::kInternal;
  {
    // No credentials.
    CredentialInfoFuture future;
    authenticator_->GetPlatformCredentialInfoForRequest(
        request, CtapGetAssertionOptions(), future.GetCallback());
    EXPECT_TRUE(future.Wait());
    EXPECT_EQ(std::get<0>(future.Get()),
              std::vector<DiscoverableCredentialMetadata>{});
    EXPECT_EQ(
        std::get<1>(future.Get()),
        FidoRequestHandlerBase::RecognizedCredential::kNoRecognizedCredential);
  }
  {
    // A credential for a different RP ID.
    ASSERT_TRUE(authenticator_state_->InjectResidentKey(
        std::vector<uint8_t>{1, 2, 3, 4},
        PublicKeyCredentialRpEntity("eden-academy.com"),
        PublicKeyCredentialUserEntity()));
    CredentialInfoFuture future;
    authenticator_->GetPlatformCredentialInfoForRequest(
        request, CtapGetAssertionOptions(), future.GetCallback());
    EXPECT_TRUE(future.Wait());
    EXPECT_EQ(std::get<0>(future.Get()),
              std::vector<DiscoverableCredentialMetadata>{});
    EXPECT_EQ(
        std::get<1>(future.Get()),
        FidoRequestHandlerBase::RecognizedCredential::kNoRecognizedCredential);
    authenticator_state_->ClearRegistrations();
  }
  {
    // A non-resident credential with an empty allow-list.
    ASSERT_TRUE(authenticator_state_->InjectRegistration(
        std::vector<uint8_t>{1, 2, 3, 4}, kRpId));
    CredentialInfoFuture future;
    authenticator_->GetPlatformCredentialInfoForRequest(
        request, CtapGetAssertionOptions(), future.GetCallback());
    EXPECT_TRUE(future.Wait());
    EXPECT_EQ(std::vector<DiscoverableCredentialMetadata>{},
              std::get<0>(future.Get()));
    EXPECT_EQ(
        std::get<1>(future.Get()),
        FidoRequestHandlerBase::RecognizedCredential::kNoRecognizedCredential);
    authenticator_state_->ClearRegistrations();
  }
  {
    // A non-resident credential that matches the allow-list.
    std::vector<uint8_t> credential_id = {1, 2, 3, 4};
    ASSERT_TRUE(authenticator_state_->InjectRegistration(credential_id, kRpId));
    CredentialInfoFuture future;
    CtapGetAssertionRequest allow_list_request = request;
    allow_list_request.allow_list.emplace_back(
        CredentialType::kPublicKey, std::vector<uint8_t>{1, 2, 3, 4});
    authenticator_->GetPlatformCredentialInfoForRequest(
        allow_list_request, CtapGetAssertionOptions(), future.GetCallback());
    EXPECT_TRUE(future.Wait());
    DiscoverableCredentialMetadata expected = DiscoverableCredentialMetadata(
        AuthenticatorType::kOther, kRpId, credential_id,
        PublicKeyCredentialUserEntity(), /*provider_name=*/std::nullopt);
    EXPECT_THAT(std::get<0>(future.Get()),
                testing::UnorderedElementsAre(expected));
    EXPECT_EQ(
        std::get<1>(future.Get()),
        FidoRequestHandlerBase::RecognizedCredential::kHasRecognizedCredential);
    authenticator_state_->ClearRegistrations();
  }
  {
    // A set of matching resident credentials.
    PublicKeyCredentialUserEntity user1(std::vector<uint8_t>{1, 2, 3, 4});
    PublicKeyCredentialUserEntity user2(std::vector<uint8_t>{5, 6, 7, 8});
    std::vector<uint8_t> id1 = {1, 2, 3, 4};
    std::vector<uint8_t> id2 = {5, 6, 7, 8};
    ASSERT_TRUE(authenticator_state_->InjectResidentKey(
        id1, PublicKeyCredentialRpEntity(kRpId), user1));
    ASSERT_TRUE(authenticator_state_->InjectResidentKey(
        id2, PublicKeyCredentialRpEntity(kRpId), user2));
    CredentialInfoFuture future;
    authenticator_->GetPlatformCredentialInfoForRequest(
        request, CtapGetAssertionOptions(), future.GetCallback());
    EXPECT_TRUE(future.Wait());
    DiscoverableCredentialMetadata expected1 =
        DiscoverableCredentialMetadata(AuthenticatorType::kOther, kRpId, id1,
                                       user1, /*provider_name=*/std::nullopt);
    DiscoverableCredentialMetadata expected2 =
        DiscoverableCredentialMetadata(AuthenticatorType::kOther, kRpId, id2,
                                       user2, /*provider_name=*/std::nullopt);
    EXPECT_THAT(std::get<0>(future.Get()),
                testing::UnorderedElementsAre(expected1, expected2));
    EXPECT_EQ(
        std::get<1>(future.Get()),
        FidoRequestHandlerBase::RecognizedCredential::kHasRecognizedCredential);
    authenticator_state_->ClearRegistrations();
  }
}

TEST_F(VirtualFidoDeviceAuthenticatorTest,
       GetPlatformCredentialInfoForRequestBackedUpCredentials) {
  constexpr char kRpId[] = "forgerfamily.com";
  authenticator_state_->transport = FidoTransportProtocol::kInternal;

  PublicKeyCredentialRpEntity rp(kRpId);
  PublicKeyCredentialUserEntity user(std::vector<uint8_t>{1, 2, 3, 4});
  std::vector<uint8_t> id1 = {1, 2, 3, 4};
  std::vector<uint8_t> id2 = {5, 6, 7, 8};

  // Populate two ordered resident credentials (id1 oldest, id2 newest) for the
  // same (RP ID, user ID).
  auto rp_id_hash = crypto::hash::Sha256(kRpId);
  auto& entries =
      authenticator_state_->resident_registrations[{rp_id_hash, user.id}];
  for (const auto& id : {id1, id2}) {
    VirtualFidoDevice::RegistrationData reg(
        std::make_unique<VirtualFidoDevice::PrivateKey>(
            CoseAlgorithmIdentifier::kEs256),
        rp_id_hash, /*counter=*/0);
    reg.is_resident = true;
    reg.rp = rp;
    reg.user = user;
    entries.emplace_back(id, std::move(reg));
  }

  DiscoverableCredentialMetadata expected1(AuthenticatorType::kOther, kRpId,
                                           id1, user, std::nullopt);
  DiscoverableCredentialMetadata expected2(AuthenticatorType::kOther, kRpId,
                                           id2, user, std::nullopt);

  {
    // Empty allow-list returns only the most recent credential (id2).
    CtapGetAssertionRequest request(kRpId, /*client_data_json=*/"");
    CredentialInfoFuture future;
    authenticator_->GetPlatformCredentialInfoForRequest(
        request, CtapGetAssertionOptions(), future.GetCallback());
    EXPECT_TRUE(future.Wait());
    EXPECT_THAT(std::get<0>(future.Get()), testing::ElementsAre(expected2));
  }
  {
    // Non-empty allow-list containing both [id1, id2] returns only id2.
    CtapGetAssertionRequest request(kRpId, /*client_data_json=*/"");
    request.allow_list = {
        PublicKeyCredentialDescriptor(CredentialType::kPublicKey, id1),
        PublicKeyCredentialDescriptor(CredentialType::kPublicKey, id2),
    };
    CredentialInfoFuture future;
    authenticator_->GetPlatformCredentialInfoForRequest(
        request, CtapGetAssertionOptions(), future.GetCallback());
    EXPECT_TRUE(future.Wait());
    EXPECT_THAT(std::get<0>(future.Get()), testing::ElementsAre(expected2));
  }
  {
    // Non-empty allow-list containing only [id1] returns id1.
    CtapGetAssertionRequest request(kRpId, /*client_data_json=*/"");
    request.allow_list = {
        PublicKeyCredentialDescriptor(CredentialType::kPublicKey, id1),
    };
    CredentialInfoFuture future;
    authenticator_->GetPlatformCredentialInfoForRequest(
        request, CtapGetAssertionOptions(), future.GetCallback());
    EXPECT_TRUE(future.Wait());
    EXPECT_THAT(std::get<0>(future.Get()), testing::ElementsAre(expected1));
  }
}

}  // namespace

}  // namespace device
