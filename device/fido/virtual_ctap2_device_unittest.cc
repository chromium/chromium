// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "device/fido/virtual_ctap2_device.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/numerics/byte_conversions.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "components/cbor/reader.h"
#include "components/cbor/values.h"
#include "components/cbor/writer.h"
#include "crypto/hash.h"
#include "device/fido/attestation_statement.h"
#include "device/fido/authenticator_get_assertion_response.h"
#include "device/fido/authenticator_make_credential_response.h"
#include "device/fido/ctap_get_assertion_request.h"
#include "device/fido/ctap_make_credential_request.h"
#include "device/fido/device_response_converter.h"
#include "device/fido/fido_device.h"
#include "device/fido/fido_test_data.h"
#include "device/fido/large_blob.h"
#include "device/fido/public/fido_constants.h"
#include "device/fido/public/fido_transport_protocol.h"
#include "device/fido/public/fido_types.h"
#include "device/fido/public/public_key_credential_descriptor.h"
#include "device/fido/public/public_key_credential_params.h"
#include "device/fido/public/public_key_credential_rp_entity.h"
#include "device/fido/public/public_key_credential_user_entity.h"
#include "device/fido/virtual_fido_device.h"
#include "net/cert/asn1_util.h"
#include "net/cert/x509_certificate.h"
#include "net/cert/x509_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace device {

namespace {

using TestFuture = base::test::TestFuture<std::optional<std::vector<uint8_t>>>;

void SendCommand(VirtualCtap2Device* device,
                 base::span<const uint8_t> command,
                 FidoDevice::DeviceCallback callback = base::DoNothing()) {
  device->DeviceTransact(base::ToVector(command), std::move(callback));
}

// DecodeCBOR parses a CBOR structure, ignoring the first byte of |in|, which is
// assumed to be a CTAP2 status byte.
std::optional<cbor::Value> DecodeCBOR(base::span<const uint8_t> in) {
  CHECK(!in.empty());
  return cbor::Reader::Read(in.subspan<1>());
}

std::vector<uint8_t> ToCTAP2Command(
    const std::pair<device::CtapRequestCommand, std::optional<cbor::Value>>&
        parts) {
  std::vector<uint8_t> ret;

  if (parts.second.has_value()) {
    std::optional<std::vector<uint8_t>> cbor_bytes =
        cbor::Writer::Write(std::move(*parts.second));
    ret.swap(*cbor_bytes);
  }

  ret.insert(ret.begin(), static_cast<uint8_t>(parts.first));
  return ret;
}
struct MockObserver : public VirtualFidoDevice::Observer {
  void OnCredentialCreated(
      const VirtualFidoDevice::Credential& credential) override {}
  void OnCredentialDeleted(base::span<const uint8_t> credential_id) override {
    deleted_credential_ids.push_back(base::ToVector(credential_id));
  }
  void OnCredentialUpdated(
      const VirtualFidoDevice::Credential& credential) override {}
  void OnAssertion(const VirtualFidoDevice::Credential& credential) override {}

  std::vector<std::vector<uint8_t>> deleted_credential_ids;
};

}  // namespace

class VirtualCtap2DeviceTest : public ::testing::Test {
 protected:
  void MakeDevice() { device_ = std::make_unique<VirtualCtap2Device>(); }

  void MakeDevice(scoped_refptr<VirtualFidoDevice::State>& state,
                  const VirtualCtap2Device::Config& config) {
    device_ = std::make_unique<VirtualCtap2Device>(state, config);
  }

  void MakeSelfDestructingDevice() {
    MakeDevice();
    device_->mutable_state()->simulate_press_callback =
        base::BindLambdaForTesting([&](VirtualFidoDevice* _) {
          device_.reset();
          return true;
        });
  }

  std::optional<AuthenticatorMakeCredentialResponse> MakeCredential(
      const std::string& rp_id,
      const std::vector<uint8_t>& user_id,
      bool resident_key = true,
      bool replaced_credentials = false,
      std::vector<PublicKeyCredentialDescriptor> exclude_list = {},
      CtapDeviceResponseCode expected_code = CtapDeviceResponseCode::kSuccess) {
    CtapMakeCredentialRequest request(
        test_data::kClientDataJson, PublicKeyCredentialRpEntity(rp_id),
        PublicKeyCredentialUserEntity(user_id, "user", "User"),
        PublicKeyCredentialParams(
            {PublicKeyCredentialParams::CredentialInfo()}));
    request.resident_key_required = resident_key;
    request.replaced_credentials = replaced_credentials;
    request.exclude_list = std::move(exclude_list);

    TestFuture future;
    SendCommand(device_.get(), ToCTAP2Command(AsCTAPRequestValuePair(request)),
                future.GetCallback());
    std::optional<std::vector<uint8_t>> response = future.Get();
    EXPECT_TRUE(response.has_value());
    EXPECT_EQ(response->at(0), static_cast<uint8_t>(expected_code));
    if (expected_code != CtapDeviceResponseCode::kSuccess) {
      return std::nullopt;
    }
    return ReadCTAPMakeCredentialResponse(
        FidoTransportProtocol::kUsbHumanInterfaceDevice, DecodeCBOR(*response));
  }

  std::vector<uint8_t> MakeResidentCredential(
      const std::string& rp_id,
      const std::vector<uint8_t>& user_id,
      std::vector<PublicKeyCredentialDescriptor> exclude_list = {},
      CtapDeviceResponseCode expected_code = CtapDeviceResponseCode::kSuccess) {
    const std::optional<AuthenticatorMakeCredentialResponse> parsed =
        MakeCredential(rp_id, user_id, /*resident_key=*/true,
                       /*replaced_credentials=*/false, std::move(exclude_list),
                       expected_code);
    if (expected_code != CtapDeviceResponseCode::kSuccess) {
      return {};
    }
    CHECK(parsed.has_value());
    return parsed->attestation_object.authenticator_data().GetCredentialId();
  }

  std::optional<AuthenticatorGetAssertionResponse> GetAssertion(
      const std::string& rp_id,
      std::vector<PublicKeyCredentialDescriptor> allow_list,
      bool clean_up_allowed) {
    CtapGetAssertionRequest request(rp_id, test_data::kClientDataJson);
    request.allow_list = std::move(allow_list);
    request.clean_up_allowed = clean_up_allowed;

    TestFuture future;
    SendCommand(device_.get(), ToCTAP2Command(AsCTAPRequestValuePair(request)),
                future.GetCallback());
    std::optional<std::vector<uint8_t>> response = future.Get();
    if (!response.has_value() ||
        response->at(0) !=
            static_cast<uint8_t>(CtapDeviceResponseCode::kSuccess)) {
      return std::nullopt;
    }
    return ReadCTAPGetAssertionResponse(
        FidoTransportProtocol::kUsbHumanInterfaceDevice, DecodeCBOR(*response));
  }

  std::unique_ptr<VirtualCtap2Device> device_;

  base::test::TaskEnvironment task_environment_;
};

TEST_F(VirtualCtap2DeviceTest, ParseMakeCredentialRequestForVirtualCtapKey) {
  const auto& cbor_request = cbor::Reader::Read(
      base::span(test_data::kCtapMakeCredentialRequest).subspan<1>());
  ASSERT_TRUE(cbor_request);
  ASSERT_TRUE(cbor_request->is_map());
  const std::optional<CtapMakeCredentialRequest> request =
      CtapMakeCredentialRequest::Parse(cbor_request->GetMap());
  ASSERT_TRUE(request);
  EXPECT_THAT(request->client_data_hash,
              ::testing::ElementsAreArray(test_data::kClientDataHash));
  EXPECT_EQ(test_data::kRelyingPartyId, request->rp.id);
  EXPECT_EQ("Acme", request->rp.name);
  EXPECT_THAT(request->user.id,
              ::testing::ElementsAreArray(test_data::kUserId));
  ASSERT_TRUE(request->user.name);
  EXPECT_EQ("johnpsmith@example.com", *request->user.name);
  ASSERT_TRUE(request->user.display_name);
  EXPECT_EQ("John P. Smith", *request->user.display_name);
  ASSERT_EQ(2u,
            request->public_key_credential_params.public_key_credential_params()
                .size());
  EXPECT_EQ(-7,
            request->public_key_credential_params.public_key_credential_params()
                .at(0)
                .algorithm);
  EXPECT_EQ(257,
            request->public_key_credential_params.public_key_credential_params()
                .at(1)
                .algorithm);
  EXPECT_EQ(UserVerificationRequirement::kRequired, request->user_verification);
  EXPECT_TRUE(request->resident_key_required);
}

TEST_F(VirtualCtap2DeviceTest, ParseGetAssertionRequestForVirtualCtapKey) {
  constexpr uint8_t kAllowedCredentialOne[] = {
      0xf2, 0x20, 0x06, 0xde, 0x4f, 0x90, 0x5a, 0xf6, 0x8a, 0x43, 0x94,
      0x2f, 0x02, 0x4f, 0x2a, 0x5e, 0xce, 0x60, 0x3d, 0x9c, 0x6d, 0x4b,
      0x3d, 0xf8, 0xbe, 0x08, 0xed, 0x01, 0xfc, 0x44, 0x26, 0x46, 0xd0,
      0x34, 0x85, 0x8a, 0xc7, 0x5b, 0xed, 0x3f, 0xd5, 0x80, 0xbf, 0x98,
      0x08, 0xd9, 0x4f, 0xcb, 0xee, 0x82, 0xb9, 0xb2, 0xef, 0x66, 0x77,
      0xaf, 0x0a, 0xdc, 0xc3, 0x58, 0x52, 0xea, 0x6b, 0x9e};
  constexpr uint8_t kAllowedCredentialTwo[] = {
      0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03,
      0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03,
      0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03,
      0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03,
      0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03};

  const auto& cbor_request = cbor::Reader::Read(
      base::span(test_data::kTestComplexCtapGetAssertionRequest).subspan<1>());
  ASSERT_TRUE(cbor_request);
  ASSERT_TRUE(cbor_request->is_map());

  const std::optional<CtapGetAssertionRequest> request =
      CtapGetAssertionRequest::Parse(cbor_request->GetMap());
  EXPECT_THAT(request->client_data_hash,
              ::testing::ElementsAreArray(test_data::kClientDataHash));
  EXPECT_EQ(test_data::kRelyingPartyId, request->rp_id);
  EXPECT_EQ(UserVerificationRequirement::kRequired, request->user_verification);
  EXPECT_FALSE(request->user_presence_required);
  ASSERT_EQ(2u, request->allow_list.size());

  EXPECT_THAT(request->allow_list.at(0).id,
              ::testing::ElementsAreArray(kAllowedCredentialOne));
  EXPECT_THAT(request->allow_list.at(1).id,
              ::testing::ElementsAreArray(kAllowedCredentialTwo));
}

// Tests that destroying the virtual device from the |simulate_press_callback|
// does not crash.
TEST_F(VirtualCtap2DeviceTest, DestroyInsideSimulatePressCallback) {
  MakeSelfDestructingDevice();
  SendCommand(device_.get(), test_data::kCtapSimpleMakeCredentialRequest);
  ASSERT_FALSE(device_);

  MakeSelfDestructingDevice();
  SendCommand(device_.get(), test_data::kCtapGetAssertionRequest);
  ASSERT_FALSE(device_);
}

// Tests that the attestation certificate returned on MakeCredential is valid.
// See
// https://w3c.github.io/webauthn/#sctn-packed-attestation-cert-requirements
TEST_F(VirtualCtap2DeviceTest, AttestationCertificateIsValid) {
  MakeDevice();
  TestFuture future;
  SendCommand(device_.get(), test_data::kCtapSimpleMakeCredentialRequest,
              future.GetCallback());
  EXPECT_TRUE(future.Wait());

  std::optional<cbor::Value> cbor = DecodeCBOR(future.Take().value());
  ASSERT_TRUE(cbor);
  std::optional<AuthenticatorMakeCredentialResponse> response =
      ReadCTAPMakeCredentialResponse(
          FidoTransportProtocol::kUsbHumanInterfaceDevice, std::move(cbor));
  ASSERT_TRUE(response);

  const AttestationStatement& attestation =
      response->attestation_object.attestation_statement();

  EXPECT_FALSE(attestation.IsSelfAttestation());
  EXPECT_FALSE(
      attestation.IsAttestationCertificateInappropriatelyIdentifying());

  base::span<const uint8_t> cert_bytes = *attestation.GetLeafCertificate();
  scoped_refptr<net::X509Certificate> cert =
      net::X509Certificate::CreateFromBytes(cert_bytes);
  ASSERT_TRUE(cert);

  const auto& subject = cert->subject();
  EXPECT_EQ("Batch Certificate", subject.common_name);
  EXPECT_EQ("US", subject.country_name);
  EXPECT_THAT(subject.organization_names, testing::ElementsAre("Chromium"));
  EXPECT_THAT(subject.organization_unit_names,
              testing::ElementsAre("Authenticator Attestation"));

  base::Time now = base::Time::Now();
  EXPECT_LT(cert->valid_start(), now);
  EXPECT_GT(cert->valid_expiry(), now);

  bool present;
  bool critical;
  std::string_view contents;
  ASSERT_TRUE(net::asn1::ExtractExtensionFromDERCert(
      net::x509_util::CryptoBufferAsStringPiece(cert->cert_buffer()),
      std::string_view("\x55\x1d\x13"), &present, &critical, &contents));
  EXPECT_TRUE(present);
  EXPECT_TRUE(critical);
  EXPECT_EQ(std::string_view("\x30\x00", 2), contents);
}

TEST_F(VirtualCtap2DeviceTest, RejectsCredentialsWithExtraKeys) {
  // The VirtualCtap2Device should reject assertion requests where a credential
  // contains extra keys. This is to ensure that we catch if we trigger
  // crbug.com/1270757 again.
  for (const bool include_extra_keys : {false, true}) {
    SCOPED_TRACE(include_extra_keys);

    cbor::Value::MapValue map;
    map.emplace(1, "example.com");

    const uint8_t k32Bytes[32] = {1, 2, 3};
    map.emplace(2, base::span<const uint8_t>(k32Bytes));

    cbor::Value::MapValue cred;
    cred.emplace("type", "public-key");
    cred.emplace("id", base::span<const uint8_t>(k32Bytes));
    if (include_extra_keys) {
      cred.emplace("extra", true);
    }
    cbor::Value::ArrayValue allow_list;
    allow_list.emplace_back(std::move(cred));
    map.emplace(3, std::move(allow_list));

    std::optional<std::vector<uint8_t>> bytes =
        cbor::Writer::Write(cbor::Value(std::move(map)));
    ASSERT_TRUE(bytes.has_value());

    bytes->insert(
        bytes->begin(),
        static_cast<uint8_t>(CtapRequestCommand::kAuthenticatorGetAssertion));

    MakeDevice();
    TestFuture future;
    SendCommand(device_.get(), *bytes, future.GetCallback());
    EXPECT_TRUE(future.Wait());

    ASSERT_TRUE(future.Get().has_value());
    base::span<const uint8_t> result = future.Get().value();
    ASSERT_EQ(result.size(), 1u);
    EXPECT_EQ(result[0],
              static_cast<uint8_t>(
                  include_extra_keys
                      ? CtapDeviceResponseCode::kCtap2ErrInvalidCBOR
                      : CtapDeviceResponseCode::kCtap2ErrNoCredentials));
  }
}

TEST_F(VirtualCtap2DeviceTest, OnGetAssertionBogusSignature) {
  MakeDevice();
  device_->mutable_state()->ctap2_invalid_signature = true;

  constexpr uint8_t bogus_sig[] = {0x00};
  static constexpr uint8_t kCredentialId[] = {1, 2, 3, 4};
  device_->mutable_state()->InjectRegistration(kCredentialId,
                                               test_data::kRelyingPartyId);

  TestFuture future;
  device::CtapGetAssertionRequest request = CtapGetAssertionRequest(
      test_data::kRelyingPartyId, test_data::kClientDataJson);
  std::vector<uint8_t> credential_id = base::ToVector(kCredentialId);
  PublicKeyCredentialDescriptor descriptor(
      CredentialType::kPublicKey, std::move(credential_id),
      {FidoTransportProtocol::kUsbHumanInterfaceDevice});

  request.allow_list.push_back(std::move(descriptor));
  device_->DeviceTransact(
      ToCTAP2Command(AsCTAPRequestValuePair(std::move(request))),
      base::BindOnce(future.GetCallback()));
  EXPECT_TRUE(future.Wait());

  std::optional<cbor::Value> cbor = DecodeCBOR(future.Take().value());
  ASSERT_TRUE(cbor);

  std::optional<AuthenticatorGetAssertionResponse> response =
      ReadCTAPGetAssertionResponse(
          FidoTransportProtocol::kUsbHumanInterfaceDevice, std::move(cbor));
  ASSERT_TRUE(response);
  EXPECT_THAT(response->signature, testing::ElementsAreArray(bogus_sig));
}

TEST_F(VirtualCtap2DeviceTest, OnMakeCredentialBogusSignature) {
  MakeDevice();
  device_->mutable_state()->ctap2_invalid_signature = true;

  constexpr uint8_t bogus_sig[] = {0x00};
  TestFuture future;
  SendCommand(device_.get(), test_data::kCtapSimpleMakeCredentialRequest,
              future.GetCallback());
  EXPECT_TRUE(future.Wait());
  std::optional<cbor::Value> cbor = DecodeCBOR(future.Take().value());
  ASSERT_TRUE(cbor);
  std::optional<AuthenticatorMakeCredentialResponse> response =
      ReadCTAPMakeCredentialResponse(
          FidoTransportProtocol::kUsbHumanInterfaceDevice, std::move(cbor));
  const AttestationStatement& attestation =
      response->attestation_object.attestation_statement();
  auto attestation_cbor = attestation.AsCBOR();
  const cbor::Value::MapValue& map = attestation_cbor.GetMap();
  const auto type_it = map.find(cbor::Value("sig"));
  EXPECT_THAT(type_it->second.GetBytestring(),
              testing::ElementsAreArray(bogus_sig));
}

TEST_F(VirtualCtap2DeviceTest, OnGetAssertionUnsetUPBit) {
  MakeDevice();
  device_->mutable_state()->unset_up_bit = true;

  static constexpr uint8_t kCredentialId[] = {1, 2, 3, 4};
  device_->mutable_state()->InjectRegistration(kCredentialId,
                                               test_data::kRelyingPartyId);

  TestFuture future;
  device::CtapGetAssertionRequest request = CtapGetAssertionRequest(
      test_data::kRelyingPartyId, test_data::kClientDataJson);
  std::vector<uint8_t> credential_id = base::ToVector(kCredentialId);
  PublicKeyCredentialDescriptor descriptor(
      CredentialType::kPublicKey, std::move(credential_id),
      {FidoTransportProtocol::kUsbHumanInterfaceDevice});

  request.allow_list.push_back(std::move(descriptor));
  device_->DeviceTransact(
      ToCTAP2Command(AsCTAPRequestValuePair(std::move(request))),
      base::BindOnce(future.GetCallback()));
  EXPECT_TRUE(future.Wait());

  std::optional<cbor::Value> cbor = DecodeCBOR(future.Take().value());
  ASSERT_TRUE(cbor);

  std::optional<AuthenticatorGetAssertionResponse> response =
      ReadCTAPGetAssertionResponse(
          FidoTransportProtocol::kUsbHumanInterfaceDevice, std::move(cbor));
  ASSERT_TRUE(response);
  EXPECT_FALSE(response->authenticator_data.obtained_user_presence());
}

TEST_F(VirtualCtap2DeviceTest, OnGetAssertionUnsetUVBit) {
  static constexpr uint8_t kCredentialId[] = {1, 2, 3, 4};

  device::VirtualCtap2Device::Config config;
  config.internal_uv_support = true;
  scoped_refptr<VirtualFidoDevice::State> state =
      base::MakeRefCounted<VirtualFidoDevice::State>();
  state->fingerprints_enrolled = true;
  state->unset_uv_bit = true;
  state->InjectRegistration(kCredentialId, test_data::kRelyingPartyId);
  MakeDevice(state, config);

  TestFuture future;
  device::CtapGetAssertionRequest request = CtapGetAssertionRequest(
      test_data::kRelyingPartyId, test_data::kClientDataJson);
  std::vector<uint8_t> credential_id = base::ToVector(kCredentialId);
  PublicKeyCredentialDescriptor descriptor(
      CredentialType::kPublicKey, std::move(credential_id),
      {FidoTransportProtocol::kUsbHumanInterfaceDevice});

  request.allow_list.push_back(std::move(descriptor));
  request.user_verification = UserVerificationRequirement::kRequired;
  device_->DeviceTransact(
      ToCTAP2Command(AsCTAPRequestValuePair(std::move(request))),
      base::BindOnce(future.GetCallback()));
  EXPECT_TRUE(future.Wait());

  std::optional<cbor::Value> cbor = DecodeCBOR(future.Take().value());
  ASSERT_TRUE(cbor);

  std::optional<AuthenticatorGetAssertionResponse> response =
      ReadCTAPGetAssertionResponse(
          FidoTransportProtocol::kUsbHumanInterfaceDevice, std::move(cbor));
  ASSERT_TRUE(response);
  EXPECT_FALSE(response->authenticator_data.obtained_user_verification());
}

TEST_F(VirtualCtap2DeviceTest, OnMakeCredentialUnsetUPBit) {
  MakeDevice();
  device_->mutable_state()->unset_up_bit = true;

  TestFuture future;
  SendCommand(device_.get(), test_data::kCtapSimpleMakeCredentialRequest,
              future.GetCallback());
  EXPECT_TRUE(future.Wait());
  std::optional<cbor::Value> cbor = DecodeCBOR(future.Take().value());
  ASSERT_TRUE(cbor);
  std::optional<AuthenticatorMakeCredentialResponse> response =
      ReadCTAPMakeCredentialResponse(
          FidoTransportProtocol::kUsbHumanInterfaceDevice, std::move(cbor));

  EXPECT_FALSE(response->attestation_object.authenticator_data()
                   .obtained_user_presence());
}

TEST_F(VirtualCtap2DeviceTest, OnMakeCredentialUnsetUVBit) {
  device::VirtualCtap2Device::Config config;
  config.internal_uv_support = true;
  config.resident_key_support = true;
  scoped_refptr<VirtualFidoDevice::State> state =
      base::MakeRefCounted<VirtualFidoDevice::State>();
  state->fingerprints_enrolled = true;
  state->unset_uv_bit = true;
  MakeDevice(state, config);

  TestFuture future;
  SendCommand(device_.get(), test_data::kCtapMakeCredentialRequest,
              future.GetCallback());
  EXPECT_TRUE(future.Wait());

  std::optional<cbor::Value> cbor = DecodeCBOR(future.Take().value());
  ASSERT_TRUE(cbor);
  std::optional<AuthenticatorMakeCredentialResponse> response =
      ReadCTAPMakeCredentialResponse(
          FidoTransportProtocol::kUsbHumanInterfaceDevice, std::move(cbor));

  EXPECT_FALSE(response->attestation_object.authenticator_data()
                   .obtained_user_verification());
}

// Tests injecting and getting a large blob.
TEST_F(VirtualCtap2DeviceTest, InjectLargeBlob) {
  MakeDevice();
  std::vector<uint8_t> credential1 = {1, 2, 3, 4};
  ASSERT_TRUE(device_->mutable_state()->InjectResidentKey(
      credential1, test_data::kRelyingPartyId, std::vector<uint8_t>{5, 6, 7, 8},
      std::nullopt, std::nullopt));

  std::vector<uint8_t> credential2 = {5, 6, 7, 8};
  ASSERT_TRUE(device_->mutable_state()->InjectResidentKey(
      credential2, test_data::kRelyingPartyId, std::vector<uint8_t>{9, 0, 1, 2},
      std::nullopt, std::nullopt));

  // Inject two large blobs.
  LargeBlob blob1({'b', 'l', 'o', 'b', '1'}, 5);
  device_->mutable_state()->InjectLargeBlob(
      device_->mutable_state()->FindRegistration(credential1), blob1);

  LargeBlob blob2({'b', 'l', 'o', 'b', '2'}, 5);
  device_->mutable_state()->InjectLargeBlob(
      device_->mutable_state()->FindRegistration(credential2), blob2);

  // Replace the first one with a new one.
  LargeBlob blob3({'b', 'l', 'o', 'b', '3'}, 5);
  device_->mutable_state()->InjectLargeBlob(
      device_->mutable_state()->FindRegistration(credential1), blob3);

  std::optional<LargeBlob> blob_cred1 = device_->mutable_state()->GetLargeBlob(
      *device_->mutable_state()->FindRegistration(credential1));
  EXPECT_EQ(*blob_cred1, blob3);

  std::optional<LargeBlob> blob_cred2 = device_->mutable_state()->GetLargeBlob(
      *device_->mutable_state()->FindRegistration(credential2));
  EXPECT_EQ(*blob_cred2, blob2);
}

TEST_F(VirtualCtap2DeviceTest, CmtgKeyMakeCredentialUnsupported) {
  scoped_refptr<VirtualFidoDevice::State> state =
      base::MakeRefCounted<VirtualFidoDevice::State>();
  VirtualCtap2Device::Config config;
  config.cmtg_key_support = false;
  MakeDevice(state, config);

  PublicKeyCredentialRpEntity rp("acme.com");
  PublicKeyCredentialUserEntity user(base::ToVector(test_data::kUserId));
  CtapMakeCredentialRequest request(
      test_data::kClientDataJson, std::move(rp), std::move(user),
      PublicKeyCredentialParams({{CredentialType::kPublicKey, -7}}));
  request.cmtg_key = true;

  TestFuture future;
  SendCommand(device_.get(), ToCTAP2Command(AsCTAPRequestValuePair(request)),
              future.GetCallback());
  std::optional<std::vector<uint8_t>> response = future.Get();
  ASSERT_TRUE(response);
  ASSERT_EQ(response->at(0),
            static_cast<uint8_t>(
                CtapDeviceResponseCode::kCtap2ErrUnsupportedExtension));
}

TEST_F(VirtualCtap2DeviceTest, CmtgKeyGetAssertionUnsupported) {
  scoped_refptr<VirtualFidoDevice::State> state =
      base::MakeRefCounted<VirtualFidoDevice::State>();
  VirtualCtap2Device::Config config;
  config.cmtg_key_support = false;
  MakeDevice(state, config);

  std::vector<uint8_t> credential_id = {1, 2, 3, 4};
  ASSERT_TRUE(state->InjectResidentKey(credential_id, "acme.com",
                                       std::vector<uint8_t>{5, 6, 7, 8},
                                       std::nullopt, std::nullopt));

  CtapGetAssertionRequest request("acme.com", test_data::kClientDataJson);
  request.allow_list = {
      PublicKeyCredentialDescriptor(CredentialType::kPublicKey, credential_id)};
  request.cmtg_key = true;

  TestFuture future;
  SendCommand(device_.get(), ToCTAP2Command(AsCTAPRequestValuePair(request)),
              future.GetCallback());
  std::optional<std::vector<uint8_t>> response = future.Get();
  ASSERT_TRUE(response);
  ASSERT_EQ(response->at(0),
            static_cast<uint8_t>(
                CtapDeviceResponseCode::kCtap2ErrUnsupportedExtension));
}

TEST_F(VirtualCtap2DeviceTest, CmtgKeySimulateFailure) {
  scoped_refptr<VirtualFidoDevice::State> state =
      base::MakeRefCounted<VirtualFidoDevice::State>();
  VirtualCtap2Device::Config config;
  config.cmtg_key_support = true;
  MakeDevice(state, config);

  state->simulate_cmtg_key_failure = true;

  PublicKeyCredentialRpEntity rp("acme.com");
  PublicKeyCredentialUserEntity user(base::ToVector(test_data::kUserId));
  CtapMakeCredentialRequest request(
      test_data::kClientDataJson, std::move(rp), std::move(user),
      PublicKeyCredentialParams({{CredentialType::kPublicKey, -7}}));
  request.cmtg_key = true;

  TestFuture future;
  SendCommand(device_.get(), ToCTAP2Command(AsCTAPRequestValuePair(request)),
              future.GetCallback());
  std::optional<std::vector<uint8_t>> response = future.Get();
  ASSERT_TRUE(response);
  ASSERT_EQ(response->at(0),
            static_cast<uint8_t>(CtapDeviceResponseCode::kSuccess));

  auto parsed_response = ReadCTAPMakeCredentialResponse(
      FidoTransportProtocol::kUsbHumanInterfaceDevice, DecodeCBOR(*response));
  ASSERT_TRUE(parsed_response);
  EXPECT_FALSE(parsed_response->cmtg_keys);
}

TEST_F(VirtualCtap2DeviceTest, CmtgKeyIndexOutOfBounds) {
  scoped_refptr<VirtualFidoDevice::State> state =
      base::MakeRefCounted<VirtualFidoDevice::State>();
  VirtualCtap2Device::Config config;
  config.cmtg_key_support = true;
  MakeDevice(state, config);

  PublicKeyCredentialRpEntity rp("acme.com");
  PublicKeyCredentialUserEntity user(base::ToVector(test_data::kUserId));
  CtapMakeCredentialRequest request(
      test_data::kClientDataJson, std::move(rp), std::move(user),
      PublicKeyCredentialParams({{CredentialType::kPublicKey, -7}}));
  request.cmtg_key = true;

  TestFuture future;
  SendCommand(device_.get(), ToCTAP2Command(AsCTAPRequestValuePair(request)),
              future.GetCallback());
  std::optional<std::vector<uint8_t>> make_response = future.Get();
  ASSERT_TRUE(make_response);
  auto parsed_make_response = ReadCTAPMakeCredentialResponse(
      FidoTransportProtocol::kUsbHumanInterfaceDevice,
      DecodeCBOR(*make_response));
  ASSERT_TRUE(parsed_make_response);

  std::vector<uint8_t> credential_id =
      parsed_make_response->attestation_object.authenticator_data()
          .GetCredentialId();

  // Set the selected index to an out-of-bounds value.
  state->FindRegistration(credential_id)->selected_cmtg_key_index = 100;

  CtapGetAssertionRequest get_request("acme.com", test_data::kClientDataJson);
  get_request.allow_list = {
      PublicKeyCredentialDescriptor(CredentialType::kPublicKey, credential_id)};
  get_request.cmtg_key = true;

  future.Clear();
  SendCommand(device_.get(),
              ToCTAP2Command(AsCTAPRequestValuePair(get_request)),
              future.GetCallback());
  std::optional<std::vector<uint8_t>> get_response = future.Get();
  ASSERT_TRUE(get_response);
  ASSERT_EQ(get_response->at(0),
            static_cast<uint8_t>(CtapDeviceResponseCode::kSuccess));

  auto parsed_get_response = ReadCTAPGetAssertionResponse(
      FidoTransportProtocol::kUsbHumanInterfaceDevice,
      DecodeCBOR(*get_response));
  ASSERT_TRUE(parsed_get_response);
  // It falls back silently to index 0, so the request succeeds with the first
  // key.
  EXPECT_TRUE(parsed_get_response->cmtg_keys);
}

TEST_F(VirtualCtap2DeviceTest, GetAssertionNoSignatureCounter) {
  MakeDevice();

  static constexpr uint8_t kCredentialId[] = {1, 2, 3, 4};
  device::VirtualFidoDevice::RegistrationData registration(
      std::make_unique<device::VirtualFidoDevice::PrivateKey>(
          CoseAlgorithmIdentifier::kEs256),
      crypto::hash::Sha256(test_data::kRelyingPartyId), std::nullopt);
  device_->mutable_state()->InjectRegistration(kCredentialId,
                                               std::move(registration));

  CtapGetAssertionRequest get_request(test_data::kRelyingPartyId,
                                      test_data::kClientDataJson);
  get_request.allow_list = {PublicKeyCredentialDescriptor(
      CredentialType::kPublicKey, base::ToVector(kCredentialId))};

  TestFuture future;
  SendCommand(device_.get(),
              ToCTAP2Command(AsCTAPRequestValuePair(get_request)),
              future.GetCallback());
  std::optional<std::vector<uint8_t>> get_response = future.Get();
  ASSERT_TRUE(get_response);
  ASSERT_EQ(get_response->at(0),
            static_cast<uint8_t>(CtapDeviceResponseCode::kSuccess));

  auto parsed_get_response = ReadCTAPGetAssertionResponse(
      FidoTransportProtocol::kUsbHumanInterfaceDevice,
      DecodeCBOR(*get_response));
  ASSERT_TRUE(parsed_get_response);
  EXPECT_EQ(0u, base::U32FromBigEndian(
                    parsed_get_response->authenticator_data.counter()));

  future.Clear();
  SendCommand(device_.get(),
              ToCTAP2Command(AsCTAPRequestValuePair(get_request)),
              future.GetCallback());
  get_response = future.Get();
  ASSERT_TRUE(get_response);
  parsed_get_response = ReadCTAPGetAssertionResponse(
      FidoTransportProtocol::kUsbHumanInterfaceDevice,
      DecodeCBOR(*get_response));
  ASSERT_TRUE(parsed_get_response);
  EXPECT_EQ(0u, base::U32FromBigEndian(
                    parsed_get_response->authenticator_data.counter()));
}

TEST_F(VirtualCtap2DeviceTest, DefaultMaximumCredentialCountOverwrites) {
  auto state = base::MakeRefCounted<VirtualFidoDevice::State>();
  MockObserver observer;
  state->AddObserver(&observer);

  VirtualCtap2Device::Config config;
  config.resident_key_support = true;
  config.resident_credential_storage = 10;
  MakeDevice(state, config);

  const std::vector<uint8_t> kUserId = {1, 2, 3, 4};
  std::vector<uint8_t> cred1 =
      MakeResidentCredential(test_data::kRelyingPartyId, kUserId);
  std::vector<uint8_t> cred2 =
      MakeResidentCredential(test_data::kRelyingPartyId, kUserId);

  EXPECT_EQ(state->NumResidentRegistrations(), 1u);
  EXPECT_EQ(state->FindRegistration(cred1), nullptr);
  EXPECT_NE(state->FindRegistration(cred2), nullptr);
  EXPECT_THAT(observer.deleted_credential_ids, testing::ElementsAre(cred1));
  state->RemoveObserver(&observer);
}

TEST_F(VirtualCtap2DeviceTest, BacksUpAndEvictsOldestWhenMaximumReached) {
  auto state = base::MakeRefCounted<VirtualFidoDevice::State>();
  MockObserver observer;
  state->AddObserver(&observer);

  VirtualCtap2Device::Config config;
  config.resident_key_support = true;
  config.resident_credential_storage = 10;
  state->maximum_credential_count_per_rp_and_user = 2;
  MakeDevice(state, config);

  const std::vector<uint8_t> kUserId = {1, 2, 3, 4};
  std::vector<uint8_t> cred1 =
      MakeResidentCredential(test_data::kRelyingPartyId, kUserId);
  std::vector<uint8_t> cred2 =
      MakeResidentCredential(test_data::kRelyingPartyId, kUserId);

  EXPECT_EQ(state->NumResidentRegistrations(), 2u);
  EXPECT_NE(state->FindRegistration(cred1), nullptr);
  EXPECT_NE(state->FindRegistration(cred2), nullptr);
  EXPECT_TRUE(observer.deleted_credential_ids.empty());

  // Creating a third credential evicts the oldest one (cred1).
  std::vector<uint8_t> cred3 =
      MakeResidentCredential(test_data::kRelyingPartyId, kUserId);
  EXPECT_EQ(state->NumResidentRegistrations(), 2u);
  EXPECT_EQ(state->FindRegistration(cred1), nullptr);
  EXPECT_NE(state->FindRegistration(cred2), nullptr);
  EXPECT_NE(state->FindRegistration(cred3), nullptr);
  EXPECT_THAT(observer.deleted_credential_ids, testing::ElementsAre(cred1));

  // Exclude list matches both the backed-up credential (cred2) and the primary
  // credential (cred3).
  MakeResidentCredential(
      test_data::kRelyingPartyId, kUserId,
      {PublicKeyCredentialDescriptor(CredentialType::kPublicKey, cred2)},
      CtapDeviceResponseCode::kCtap2ErrCredentialExcluded);
  MakeResidentCredential(
      test_data::kRelyingPartyId, kUserId,
      {PublicKeyCredentialDescriptor(CredentialType::kPublicKey, cred3)},
      CtapDeviceResponseCode::kCtap2ErrCredentialExcluded);

  state->RemoveObserver(&observer);
}

TEST_F(VirtualCtap2DeviceTest, GetAssertionSelection) {
  auto state = base::MakeRefCounted<VirtualFidoDevice::State>();

  VirtualCtap2Device::Config config;
  config.resident_key_support = true;
  config.resident_credential_storage = 10;
  state->maximum_credential_count_per_rp_and_user = 2;
  config.include_credential_in_assertion_response =
      VirtualCtap2Device::Config::IncludeCredential::ALWAYS;
  MakeDevice(state, config);

  const std::vector<uint8_t> kUserId = {1, 2, 3, 4};
  std::vector<uint8_t> cred1 =
      MakeResidentCredential(test_data::kRelyingPartyId, kUserId);
  std::vector<uint8_t> cred2 =
      MakeResidentCredential(test_data::kRelyingPartyId, kUserId);

  // Empty allow list returns only the most recent credential (cred2).
  {
    std::optional<AuthenticatorGetAssertionResponse> assertion =
        GetAssertion(test_data::kRelyingPartyId, /*allow_list=*/{},
                     /*clean_up_allowed=*/false);
    ASSERT_TRUE(assertion.has_value());
    ASSERT_TRUE(assertion->credential.has_value());
    EXPECT_EQ(assertion->credential->id, cred2);
    EXPECT_FALSE(assertion->num_credentials.has_value());
  }

  // Non-empty allow list containing [cred1, cred2] (older first) selects the
  // most recent matching credential (cred2).
  {
    std::optional<AuthenticatorGetAssertionResponse> assertion = GetAssertion(
        test_data::kRelyingPartyId,
        {PublicKeyCredentialDescriptor(CredentialType::kPublicKey, cred1),
         PublicKeyCredentialDescriptor(CredentialType::kPublicKey, cred2)},
        /*clean_up_allowed=*/false);
    ASSERT_TRUE(assertion.has_value());
    ASSERT_TRUE(assertion->credential.has_value());
    EXPECT_EQ(assertion->credential->id, cred2);
    EXPECT_EQ(state->NumResidentRegistrations(), 2u);
  }

  // Allow list with only cred1 asserts the backed-up cred1.
  {
    std::optional<AuthenticatorGetAssertionResponse> assertion = GetAssertion(
        test_data::kRelyingPartyId,
        {PublicKeyCredentialDescriptor(CredentialType::kPublicKey, cred1)},
        /*clean_up_allowed=*/false);
    ASSERT_TRUE(assertion.has_value());
    ASSERT_TRUE(assertion->credential.has_value());
    EXPECT_EQ(assertion->credential->id, cred1);
    EXPECT_EQ(state->NumResidentRegistrations(), 2u);
  }
}

TEST_F(VirtualCtap2DeviceTest,
       GetAssertionCredProtectFiltersBeforeDeduplication) {
  auto state = base::MakeRefCounted<VirtualFidoDevice::State>();

  VirtualCtap2Device::Config config;
  config.resident_key_support = true;
  config.resident_credential_storage = 10;
  state->maximum_credential_count_per_rp_and_user = 2;
  config.include_credential_in_assertion_response =
      VirtualCtap2Device::Config::IncludeCredential::ALWAYS;
  MakeDevice(state, config);

  const std::vector<uint8_t> kUserId = {1, 2, 3, 4};
  const std::vector<uint8_t> cred1 =
      MakeResidentCredential(test_data::kRelyingPartyId, kUserId);
  const std::vector<uint8_t> cred2 =
      MakeResidentCredential(test_data::kRelyingPartyId, kUserId);
  state->FindRegistration(cred1)->protection = CredProtect::kUVOptional;
  state->FindRegistration(cred2)->protection = CredProtect::kUVRequired;

  // Without UV, a non-empty allow list containing [cred1, cred2] must filter
  // out the UV-required cred2 before deduplicating, so cred1 is asserted.
  {
    const std::optional<AuthenticatorGetAssertionResponse> assertion =
        GetAssertion(
            test_data::kRelyingPartyId,
            {PublicKeyCredentialDescriptor(CredentialType::kPublicKey, cred1),
             PublicKeyCredentialDescriptor(CredentialType::kPublicKey, cred2)},
            /*clean_up_allowed=*/false);
    ASSERT_TRUE(assertion.has_value());
    ASSERT_TRUE(assertion->credential.has_value());
    EXPECT_EQ(assertion->credential->id, cred1);
  }

  // Without UV, an empty allow list only considers the primary credential
  // (cred2) and does not fall back to cred1.
  EXPECT_FALSE(GetAssertion(test_data::kRelyingPartyId, /*allow_list=*/{},
                            /*clean_up_allowed=*/false)
                   .has_value());
}

TEST_F(VirtualCtap2DeviceTest, GetAssertionCleanUpAllowed) {
  auto state = base::MakeRefCounted<VirtualFidoDevice::State>();
  MockObserver observer;
  state->AddObserver(&observer);

  VirtualCtap2Device::Config config;
  config.resident_key_support = true;
  config.resident_credential_storage = 10;
  state->maximum_credential_count_per_rp_and_user = 2;
  config.include_credential_in_assertion_response =
      VirtualCtap2Device::Config::IncludeCredential::ALWAYS;
  MakeDevice(state, config);

  EXPECT_TRUE(device_->device_info()->options.supports_restoring_credentials);

  const std::vector<uint8_t> kUserId = {1, 2, 3, 4};
  std::vector<uint8_t> cred1 =
      MakeResidentCredential(test_data::kRelyingPartyId, kUserId);
  std::vector<uint8_t> cred2 =
      MakeResidentCredential(test_data::kRelyingPartyId, kUserId);

  // With clean_up_allowed=false, asserting cred1 preserves cred2.
  {
    std::optional<AuthenticatorGetAssertionResponse> assertion = GetAssertion(
        test_data::kRelyingPartyId,
        {PublicKeyCredentialDescriptor(CredentialType::kPublicKey, cred1)},
        /*clean_up_allowed=*/false);
    ASSERT_TRUE(assertion.has_value());
    ASSERT_TRUE(assertion->credential.has_value());
    EXPECT_EQ(assertion->credential->id, cred1);
    EXPECT_EQ(state->NumResidentRegistrations(), 2u);
  }

  // With clean_up_allowed=true, asserting cred1 restores it and erases cred2.
  {
    std::optional<AuthenticatorGetAssertionResponse> assertion = GetAssertion(
        test_data::kRelyingPartyId,
        {PublicKeyCredentialDescriptor(CredentialType::kPublicKey, cred1)},
        /*clean_up_allowed=*/true);
    ASSERT_TRUE(assertion.has_value());
    ASSERT_TRUE(assertion->credential.has_value());
    EXPECT_EQ(assertion->credential->id, cred1);
    EXPECT_EQ(state->NumResidentRegistrations(), 1u);
    EXPECT_NE(state->FindRegistration(cred1), nullptr);
    EXPECT_EQ(state->FindRegistration(cred2), nullptr);
    EXPECT_THAT(observer.deleted_credential_ids, testing::ElementsAre(cred2));
  }

  // Subsequent empty allow-list assertion returns the restored cred1.
  {
    std::optional<AuthenticatorGetAssertionResponse> assertion =
        GetAssertion(test_data::kRelyingPartyId, /*allow_list=*/{},
                     /*clean_up_allowed=*/false);
    ASSERT_TRUE(assertion.has_value());
    ASSERT_TRUE(assertion->credential.has_value());
    EXPECT_EQ(assertion->credential->id, cred1);
  }

  // Create cred3 (backing up cred1), then assert cred3 with
  // clean_up_allowed=true to clean up cred1.
  observer.deleted_credential_ids.clear();
  std::vector<uint8_t> cred3 =
      MakeResidentCredential(test_data::kRelyingPartyId, kUserId);
  EXPECT_EQ(state->NumResidentRegistrations(), 2u);
  {
    std::optional<AuthenticatorGetAssertionResponse> assertion = GetAssertion(
        test_data::kRelyingPartyId,
        {PublicKeyCredentialDescriptor(CredentialType::kPublicKey, cred3)},
        /*clean_up_allowed=*/true);
    ASSERT_TRUE(assertion.has_value());
    ASSERT_TRUE(assertion->credential.has_value());
    EXPECT_EQ(assertion->credential->id, cred3);
    EXPECT_EQ(state->NumResidentRegistrations(), 1u);
    EXPECT_EQ(state->FindRegistration(cred1), nullptr);
    EXPECT_NE(state->FindRegistration(cred3), nullptr);
    EXPECT_THAT(observer.deleted_credential_ids, testing::ElementsAre(cred1));
  }

  state->RemoveObserver(&observer);
}

TEST_F(VirtualCtap2DeviceTest, EvictsBackedUpCredentialWhenStorageFull) {
  auto state = base::MakeRefCounted<VirtualFidoDevice::State>();
  MockObserver observer;
  state->AddObserver(&observer);

  VirtualCtap2Device::Config config;
  config.resident_key_support = true;
  config.resident_credential_storage = 3;
  state->maximum_credential_count_per_rp_and_user = 2;
  MakeDevice(state, config);

  const std::vector<uint8_t> kUserA = {1};
  const std::vector<uint8_t> kUserB = {2};
  const std::vector<uint8_t> kUserC = {3};
  const std::vector<uint8_t> kUserD = {4};

  // Fill storage with User A's [cred_a1, cred_a2] and User B's [cred_b1].
  const std::vector<uint8_t> cred_a1 =
      MakeResidentCredential(test_data::kRelyingPartyId, kUserA);
  const std::vector<uint8_t> cred_a2 =
      MakeResidentCredential(test_data::kRelyingPartyId, kUserA);
  const std::vector<uint8_t> cred_b1 =
      MakeResidentCredential(test_data::kRelyingPartyId, kUserB);
  EXPECT_EQ(state->NumResidentRegistrations(), 3u);
  EXPECT_TRUE(observer.deleted_credential_ids.empty());

  // Creating a credential for User C evicts User A's backed-up cred_a1 to
  // make space, while keeping all primary credentials.
  const std::vector<uint8_t> cred_c1 =
      MakeResidentCredential(test_data::kRelyingPartyId, kUserC);
  EXPECT_EQ(state->NumResidentRegistrations(), 3u);
  EXPECT_EQ(state->FindRegistration(cred_a1), nullptr);
  EXPECT_NE(state->FindRegistration(cred_a2), nullptr);
  EXPECT_NE(state->FindRegistration(cred_b1), nullptr);
  EXPECT_NE(state->FindRegistration(cred_c1), nullptr);
  EXPECT_THAT(observer.deleted_credential_ids, testing::ElementsAre(cred_a1));

  // Now all 3 slots hold primary credentials with no backups left. Creating a
  // credential for a new User D fails with kCtap2ErrKeyStoreFull.
  observer.deleted_credential_ids.clear();
  MakeResidentCredential(test_data::kRelyingPartyId, kUserD,
                         /*exclude_list=*/{},
                         CtapDeviceResponseCode::kCtap2ErrKeyStoreFull);
  EXPECT_EQ(state->NumResidentRegistrations(), 3u);
  EXPECT_TRUE(observer.deleted_credential_ids.empty());

  // Re-registering for User A still succeeds by evicting User A's newly
  // shadowed credential (cred_a2).
  const std::vector<uint8_t> cred_a3 =
      MakeResidentCredential(test_data::kRelyingPartyId, kUserA);
  EXPECT_EQ(state->NumResidentRegistrations(), 3u);
  EXPECT_EQ(state->FindRegistration(cred_a2), nullptr);
  EXPECT_NE(state->FindRegistration(cred_a3), nullptr);
  EXPECT_THAT(observer.deleted_credential_ids, testing::ElementsAre(cred_a2));

  state->RemoveObserver(&observer);
}

TEST_F(VirtualCtap2DeviceTest,
       EvictsGloballyOldestBackedUpCredentialWhenStorageFull) {
  auto state = base::MakeRefCounted<VirtualFidoDevice::State>();
  MockObserver observer;
  state->AddObserver(&observer);

  VirtualCtap2Device::Config config;
  config.resident_key_support = true;
  config.resident_credential_storage = 4;
  state->maximum_credential_count_per_rp_and_user = 2;
  MakeDevice(state, config);

  // User B sorts after User A in `resident_registrations`, but creates its
  // backed-up credential first.
  const std::vector<uint8_t> kUserA = {1};
  const std::vector<uint8_t> kUserB = {2};
  const std::vector<uint8_t> kUserC = {3};

  const std::vector<uint8_t> cred_b1 =
      MakeResidentCredential(test_data::kRelyingPartyId, kUserB);
  const std::vector<uint8_t> cred_b2 =
      MakeResidentCredential(test_data::kRelyingPartyId, kUserB);
  const std::vector<uint8_t> cred_a1 =
      MakeResidentCredential(test_data::kRelyingPartyId, kUserA);
  const std::vector<uint8_t> cred_a2 =
      MakeResidentCredential(test_data::kRelyingPartyId, kUserA);
  EXPECT_EQ(state->NumResidentRegistrations(), 4u);

  // Creating a credential for User C must evict `cred_b1` (the globally oldest
  // backed-up credential), not `cred_a1`.
  const std::vector<uint8_t> cred_c1 =
      MakeResidentCredential(test_data::kRelyingPartyId, kUserC);
  EXPECT_EQ(state->NumResidentRegistrations(), 4u);
  EXPECT_EQ(state->FindRegistration(cred_b1), nullptr);
  EXPECT_NE(state->FindRegistration(cred_b2), nullptr);
  EXPECT_NE(state->FindRegistration(cred_a1), nullptr);
  EXPECT_NE(state->FindRegistration(cred_a2), nullptr);
  EXPECT_NE(state->FindRegistration(cred_c1), nullptr);
  EXPECT_THAT(observer.deleted_credential_ids, testing::ElementsAre(cred_b1));

  state->RemoveObserver(&observer);
}

TEST_F(VirtualCtap2DeviceTest, ReplacedCredentialsUnsupported) {
  auto state = base::MakeRefCounted<VirtualFidoDevice::State>();
  VirtualCtap2Device::Config config;
  config.resident_key_support = true;
  config.replaced_credentials_support = false;
  MakeDevice(state, config);

  MakeCredential(test_data::kRelyingPartyId, base::ToVector(test_data::kUserId),
                 /*resident_key=*/true, /*replaced_credentials=*/true,
                 /*exclude_list=*/{},
                 CtapDeviceResponseCode::kCtap2ErrUnsupportedExtension);
}

TEST_F(VirtualCtap2DeviceTest, ReplacedCredentials) {
  auto state = base::MakeRefCounted<VirtualFidoDevice::State>();
  state->maximum_credential_count_per_rp_and_user = 2;
  VirtualCtap2Device::Config config;
  config.resident_key_support = true;
  config.resident_credential_storage = 10;
  config.replaced_credentials_support = true;
  MakeDevice(state, config);

  const std::vector<uint8_t> kUserA = {1};
  const std::vector<uint8_t> kUserB = {2};

  // First discoverable credential for User A: nothing replaced.
  const std::optional<AuthenticatorMakeCredentialResponse> resp1 =
      MakeCredential(test_data::kRelyingPartyId, kUserA, /*resident_key=*/true,
                     /*replaced_credentials=*/true);
  ASSERT_TRUE(resp1);
  ASSERT_TRUE(resp1->replaced_credentials.has_value());
  EXPECT_TRUE(resp1->replaced_credentials->empty());
  const std::vector<uint8_t> cred1 =
      resp1->attestation_object.authenticator_data().GetCredentialId();

  // Second discoverable credential for User A: reports cred1.
  const std::optional<AuthenticatorMakeCredentialResponse> resp2 =
      MakeCredential(test_data::kRelyingPartyId, kUserA, /*resident_key=*/true,
                     /*replaced_credentials=*/true);
  ASSERT_TRUE(resp2);
  ASSERT_TRUE(resp2->replaced_credentials.has_value());
  EXPECT_THAT(*resp2->replaced_credentials, testing::ElementsAre(cred1));
  const std::vector<uint8_t> cred2 =
      resp2->attestation_object.authenticator_data().GetCredentialId();

  // Third discoverable credential for User A (evicts cred1, shadows cred2):
  // reports both cred1 and cred2 in creation order.
  const std::optional<AuthenticatorMakeCredentialResponse> resp3 =
      MakeCredential(test_data::kRelyingPartyId, kUserA, /*resident_key=*/true,
                     /*replaced_credentials=*/true);
  ASSERT_TRUE(resp3);
  ASSERT_TRUE(resp3->replaced_credentials.has_value());
  EXPECT_THAT(*resp3->replaced_credentials, testing::ElementsAre(cred1, cred2));

  // Non-discoverable credential for User A: does not replace discoverable
  // credentials.
  const std::optional<AuthenticatorMakeCredentialResponse> resp_non_rk =
      MakeCredential(test_data::kRelyingPartyId, kUserA, /*resident_key=*/false,
                     /*replaced_credentials=*/true);
  ASSERT_TRUE(resp_non_rk);
  ASSERT_TRUE(resp_non_rk->replaced_credentials.has_value());
  EXPECT_TRUE(resp_non_rk->replaced_credentials->empty());

  // Discoverable credential for User B: unaffected by User A's credentials.
  const std::optional<AuthenticatorMakeCredentialResponse> resp_b =
      MakeCredential(test_data::kRelyingPartyId, kUserB, /*resident_key=*/true,
                     /*replaced_credentials=*/true);
  ASSERT_TRUE(resp_b);
  ASSERT_TRUE(resp_b->replaced_credentials.has_value());
  EXPECT_TRUE(resp_b->replaced_credentials->empty());
}

}  // namespace device
