// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/webauthn/core/browser/passkey_model_utils.h"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "base/containers/span.h"
#include "base/rand_util.h"
#include "base/strings/string_view_util.h"
#include "base/test/protobuf_matchers.h"
#include "base/test/scoped_feature_list.h"
#include "base/types/optional_ref.h"
#include "components/sync/protocol/webauthn_credential_specifics.pb.h"
#include "components/trusted_vault/trusted_vault_key_and_version.h"
#include "components/webauthn/core/browser/device_authorization/device_authorization_features.h"
#include "components/webauthn/core/browser/device_authorization/device_authorization_types.h"
#include "components/webauthn/core/browser/passkey_model.h"
#include "crypto/keypair.h"
#include "crypto/sign.h"
#include "device/fido/attested_credential_data.h"
#include "device/fido/public/features.h"
#include "device/fido/public/fido_constants.h"
#include "device/fido/public_key.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace webauthn::passkey_model_utils {
namespace {

using ::base::test::EqualsProto;
using ::base::test::ScopedFeatureList;
using ::webauthn::features::kDeviceAuthorizationPasskeyDecryption;
using ::webauthn::features::kDeviceAuthorizationPasskeyEncryption;

const trusted_vault::TrustedVaultKeyAndVersion kTestKeyAndVersion(
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,
     0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15},
    /*version=*/23);
constexpr std::string_view kRpId = "example.com";
static const PasskeyModel::UserEntity kTestUser(std::vector<uint8_t>{1, 2, 3},
                                                "user@example.com",
                                                "Example User");

sync_pb::WebauthnCredentialSpecifics CreateValidPasskey() {
  sync_pb::WebauthnCredentialSpecifics passkey;
  passkey.set_rp_id("example.com");
  passkey.set_sync_id(base::RandBytesAsString(kSyncIdLength));
  passkey.set_credential_id(base::RandBytesAsString(kCredentialIdMinLength));
  passkey.set_user_id(base::RandBytesAsString(kUserIdMaxLength));
  passkey.set_private_key({1, 2, 3, 4});
  passkey.set_user_name("username");
  passkey.set_user_display_name("display_name");
  return passkey;
}

constexpr std::array<uint8_t, 32> kTestDeviceAuthorizationKey = {
    31, 30, 29, 28, 27, 26, 25, 24, 23, 22, 21, 20, 19, 18, 17, 16,
    15, 14, 13, 12, 11, 10, 9,  8,  7,  6,  5,  4,  3,  2,  1,  0};
constexpr int32_t kTestDeviceAuthorizationKeyVersion = 7;

DeviceAuthorizationKey CreateTestDeviceAuthorizationKey() {
  DeviceAuthorizationKey key;
  key.set_key(base::as_string_view(kTestDeviceAuthorizationKey));
  key.set_version(kTestDeviceAuthorizationKeyVersion);
  return key;
}

// A key that is neither `kTestKeyAndVersion.key` nor
// `kTestDeviceAuthorizationKey`.
constexpr std::array<uint8_t, 32> kWrongKey = {};

// A `security_domain_encrypted` value with the `CreateTestSecrets()` secrets,
// encrypted with `kTestKeyAndVersion.key` and `kTestDeviceAuthorizationKey`.
constexpr auto kTestSecurityDomainEncrypted = base::span_from_cstring(
    "\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x9d\xc7\xde\xd0"
    "\x51\x65\x77\x76\x24\x8e\x64\x4d\x12\x10\xd5\x74\x30\x73\x44\xa1"
    "\x77\xba\x83\x06\xec\x19\x43\x57\x60\x06\xf4\xa1\xb0\xb3\x57\x08"
    "\x98\x8a\x64\x29\xd6\x00\x87\x0a\x8f\x93\xd5\x5b\x64\x97\xca\x0a"
    "\x57\x87\xd2\xcd\x56\x71\x4e\xe6\xb1\x19\xe1\xb7\xf0\x48\xdc\x72"
    "\xc2\x94\x7c\x02\xb1\xb5\x12\x97\xea\xd4");

// An `encrypted` value decrypting to an invalid protobuf message, encrypted
// with `kTestKeyAndVersion.key`.
constexpr auto kTestInvalidEncrypted = base::span_from_cstring(
    "\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x24\xd4\xf2\x4f\x65"
    "\xab\x39\x94\x89\x6c\x9d\x27\x83\x0e\xac\x1a\xff");

// A `private_key` value decrypting to `"testprivatekey"`, encrypted with
// `kTestKeyAndVersion.key`.
constexpr auto kTestEncryptedPrivateKey = base::span_from_cstring(
    "\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\xe3\x9e\xa7\xae\x2b"
    "\x1d\x14\x0a\x4f\xf0\x0b\x2c\x7d\x63\xc6\x88\x33\x45\x2f\xbb\x29\x73"
    "\xff\xdd\xc2\x63\xfc\x57\xae\x3a");

// A `security_domain_encrypted` value decrypting to an invalid message (a
// single `0xff` byte), encrypted with `kTestKeyAndVersion.key`.
constexpr auto kTestInvalidSecurityDomainEncrypted = base::span_from_cstring(
    "\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x68\xee\xbe\xca"
    "\x68\x6c\xff\x93\x2e\xaa\x46\x61\xa0\x71\x2f\x30\x3c");

// Returns the secrets that `kTestSecurityDomainEncrypted` encrypts.
sync_pb::WebauthnCredentialSpecifics_Encrypted CreateTestSecrets() {
  sync_pb::WebauthnCredentialSpecifics_Encrypted secrets;
  secrets.set_private_key("testprivatekey");
  secrets.set_hmac_secret("testhmacsecret");
  return secrets;
}

// Returns a passkey whose `security_domain_encrypted` field is `encrypted`.
sync_pb::WebauthnCredentialSpecifics CreatePasskeyWithSecurityDomainEncrypted(
    base::span<const char> encrypted) {
  sync_pb::WebauthnCredentialSpecifics passkey;
  passkey.set_security_domain_encrypted(base::as_string_view(encrypted));
  return passkey;
}

// Generate a test passkey encrypted with `kTestKeyAndVersion`.
std::pair<sync_pb::WebauthnCredentialSpecifics, std::vector<uint8_t>>
GenerateTestPasskey(const ExtensionInputData& extension_input_data = {},
                    ExtensionOutputData* extension_output_data = nullptr,
                    device::CoseAlgorithmIdentifier algorithm =
                        device::CoseAlgorithmIdentifier::kEs256) {
  return GeneratePasskeyAndEncryptSecrets(
      kRpId, kTestUser, kTestKeyAndVersion,
      /*device_authorization_key=*/std::nullopt, extension_input_data,
      extension_output_data, algorithm);
}

// Test decryption of the `encrypted` case for
// `WebAuthnCredentialSpecifics.encrypted_data`.
TEST(PasskeyModelUtilsTest, DecryptWebauthnCredentialSpecificsData_Encrypted) {
  static const struct {
    base::span<const char> encrypted;
    bool result;
    struct {
      std::string private_key;
      std::string hmac_secret;
      std::string cred_blob;
      std::string large_blob;
      uint64_t large_blob_uncompressed_size;
    } expected;
  } kTestCases[] = {
      {base::span_from_cstring(""), false, {}},
      // Short ciphertext
      {base::span_from_cstring("\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a"),
       false,
       {}},
      // Invalid message
      {kTestInvalidEncrypted, false, {}},
      // Empty message
      {base::span_from_cstring(
           "\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x9d\xfb\xc6\xda"
           "\x41\x6f\x5f\x7c\x06\x84\x02\xf8\x7f\x13\x61\x2f\xe4\xae\x37\x1b"
           "\x40\x7b\x8a\x65\x94\x65"),
       true,
       {}},
      {base::span_from_cstring(
           "\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x9d\xf5\xa0\xbf"
           "\x28\x1b\x0d\x0e\x47\xf2\x0f\x33\x7d\x71\xe7\x62\x00\x25\xe4\xde"
           "\x99\x78\x0c\x2a\xa8\xe3\x30\x4c\xc2\x1e\xa4\x53\x25\xba\xdc\xa1"
           "\x21\xfb\x11\x0c\x40\x92\x08\xa8\x8f\xb8\x9f\xaa\xad\x51\xfc\xf9"
           "\x75\x9a\xbe\x91\x0e\xaf\xb4\x5c\x46\x0a\x05\x9e\xb2\xda\x98\xd0"
           "\xb3\x87\xd2\x3c\x52\x57\xb2\x57\x08\xb7\x18"),
       true,
       {"testprivatekey", "testhmacsecret", "testcredblob", "testlargeblob",
        23}},
  };
  int i = 0;
  for (const auto& t : kTestCases) {
    SCOPED_TRACE(testing::Message() << i++);
    sync_pb::WebauthnCredentialSpecifics in;
    in.set_encrypted(base::as_string_view(t.encrypted));
    sync_pb::WebauthnCredentialSpecifics_Encrypted out;
    EXPECT_EQ(
        DecryptWebauthnCredentialSpecificsData(
            kTestKeyAndVersion.key, /*device_authorization_key=*/{}, in, &out),
        t.result);
    EXPECT_EQ(out.private_key(), t.expected.private_key);
    EXPECT_EQ(out.hmac_secret(), t.expected.hmac_secret);
    EXPECT_EQ(out.cred_blob(), t.expected.cred_blob);
    EXPECT_EQ(out.large_blob(), t.expected.large_blob);
    EXPECT_EQ(out.large_blob_uncompressed_size(),
              t.expected.large_blob_uncompressed_size);
  }
}

// Test decryption of the `private_key` case for
// `WebAuthnCredentialSpecifics.encrypted_data`.
TEST(PasskeyModelUtilsTest, DecryptWebauthnCredentialSpecificsData_PrivateKey) {
  static const struct {
    base::span<const char> encrypted;
    bool result;
    std::string expected_private_key;
  } kTestCases[] = {
      {base::span_from_cstring(""), false, {}},
      // Short ciphertext
      {base::span_from_cstring("\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a"),
       false, ""},
      // Empty key
      {base::span_from_cstring(
           "\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x54\x2a\x4c\x37"
           "\xe0\x35\xbc\xc6\x64\x9d\x57\x9c\x8f\x12\xe6\xa3"),
       true, ""},
      {kTestEncryptedPrivateKey, true, "testprivatekey"},
  };
  int i = 0;
  for (const auto& t : kTestCases) {
    SCOPED_TRACE(testing::Message() << i++);
    sync_pb::WebauthnCredentialSpecifics in;
    in.set_private_key(base::as_string_view(t.encrypted));
    sync_pb::WebauthnCredentialSpecifics_Encrypted out;
    EXPECT_EQ(
        DecryptWebauthnCredentialSpecificsData(
            kTestKeyAndVersion.key, /*device_authorization_key=*/{}, in, &out),
        t.result);
    EXPECT_EQ(out.private_key(), t.expected_private_key);
    EXPECT_FALSE(out.has_hmac_secret());
    EXPECT_FALSE(out.has_cred_blob());
    EXPECT_FALSE(out.has_large_blob());
    EXPECT_FALSE(out.has_large_blob_uncompressed_size());
  }
}

TEST(PasskeyModelUtilsTest, DecryptWebauthnCredentialSpecificsData_NotSet) {
  sync_pb::WebauthnCredentialSpecifics in;
  sync_pb::WebauthnCredentialSpecifics_Encrypted out;
  EXPECT_FALSE(DecryptWebauthnCredentialSpecificsData(
      kTestKeyAndVersion.key, /*device_authorization_key=*/{}, in, &out));
}

TEST(PasskeyModelUtilsTest, EncryptWebauthnCredentialSpecificsData) {
  sync_pb::WebauthnCredentialSpecifics_Encrypted plain;
  plain.set_private_key("a");
  plain.set_hmac_secret("b");
  plain.set_cred_blob("c");
  plain.set_large_blob("d");
  plain.set_large_blob_uncompressed_size(1u);
  sync_pb::WebauthnCredentialSpecifics encrypted;
  ASSERT_TRUE(EncryptWebauthnCredentialSpecificsData(
      kTestKeyAndVersion, /*device_authorization_key=*/std::nullopt, plain,
      &encrypted));
  EXPECT_TRUE(encrypted.has_encrypted());
  EXPECT_TRUE(encrypted.has_key_version());
  EXPECT_EQ(encrypted.key_version(), kTestKeyAndVersion.version);

  sync_pb::WebauthnCredentialSpecifics_Encrypted decrypted;
  EXPECT_TRUE(DecryptWebauthnCredentialSpecificsData(
      kTestKeyAndVersion.key, /*device_authorization_key=*/{}, encrypted,
      &decrypted));
  EXPECT_EQ(decrypted.private_key(), plain.private_key());
  EXPECT_EQ(decrypted.hmac_secret(), plain.hmac_secret());
  EXPECT_EQ(decrypted.cred_blob(), plain.cred_blob());
  EXPECT_EQ(decrypted.large_blob(), plain.large_blob());
  EXPECT_EQ(decrypted.large_blob_uncompressed_size(),
            plain.large_blob_uncompressed_size());
}

TEST(PasskeyModelUtilsTest, GeneratePasskeyAndEncryptSecrets) {
  auto [passkey, public_key_spki_der] = GeneratePasskeyAndEncryptSecrets(
      kRpId, kTestUser, kTestKeyAndVersion,
      /*device_authorization_key=*/std::nullopt, /*extension_input_data=*/{},
      /*extension_output_data=*/nullptr,
      device::CoseAlgorithmIdentifier::kEs256);
  EXPECT_EQ(passkey.sync_id().size(), 16u);
  EXPECT_EQ(passkey.credential_id().size(), 16u);
  EXPECT_EQ(passkey.rp_id(), kRpId);
  EXPECT_EQ(passkey.user_id(),
            std::string(reinterpret_cast<const char*>(kTestUser.id.data()),
                        kTestUser.id.size()));
  EXPECT_EQ(passkey.user_name(), kTestUser.name);
  EXPECT_EQ(passkey.user_display_name(), kTestUser.display_name);
  EXPECT_FALSE(passkey.third_party_payments_support());
  EXPECT_EQ(passkey.last_used_time_windows_epoch_micros(), 0u);
  EXPECT_GT(passkey.creation_time(), 0u);
  EXPECT_EQ(passkey.key_version(), kTestKeyAndVersion.version);

  // Filled in by the Sync model.
  EXPECT_TRUE(passkey.newly_shadowed_credential_ids().empty());

  EXPECT_TRUE(passkey.has_encrypted());
  sync_pb::WebauthnCredentialSpecifics_Encrypted encrypted_data;
  ASSERT_TRUE(DecryptWebauthnCredentialSpecificsData(
      kTestKeyAndVersion.key, /*device_authorization_key=*/{}, passkey,
      &encrypted_data));
  EXPECT_FALSE(encrypted_data.private_key().empty());
  auto ec_key = crypto::keypair::PrivateKey::FromPrivateKeyInfo(
      base::as_byte_span(encrypted_data.private_key()));
  ASSERT_TRUE(ec_key.has_value());
  ASSERT_TRUE(ec_key->IsEcP256());
  std::vector<uint8_t> ec_key_pub = ec_key->ToSubjectPublicKeyInfo();
  EXPECT_EQ(ec_key_pub, public_key_spki_der);

  EXPECT_TRUE(encrypted_data.hmac_secret().empty());
  EXPECT_TRUE(encrypted_data.cred_blob().empty());
  EXPECT_TRUE(encrypted_data.large_blob().empty());
  EXPECT_EQ(encrypted_data.large_blob_uncompressed_size(), 0u);
}

// Generating a passkey with ES384 should produce a valid P-384 keypair.
TEST(PasskeyModelUtilsTest, GeneratePasskeyAndEncryptSecrets_Es384) {
  const auto [passkey, public_key_spki_der] =
      GenerateTestPasskey(/*extension_input_data=*/{},
                          /*extension_output_data=*/nullptr,
                          device::CoseAlgorithmIdentifier::kEs384);
  EXPECT_TRUE(IsGpmPasskeyValid(passkey));

  sync_pb::WebauthnCredentialSpecifics_Encrypted encrypted_data;
  ASSERT_TRUE(DecryptWebauthnCredentialSpecificsData(
      kTestKeyAndVersion.key, /*device_authorization_key=*/{}, passkey,
      &encrypted_data));
  const auto ec_key = crypto::keypair::PrivateKey::FromPrivateKeyInfo(
      base::as_byte_span(encrypted_data.private_key()));
  ASSERT_TRUE(ec_key.has_value());
  EXPECT_TRUE(ec_key->IsEcP384());
  EXPECT_EQ(ec_key->ToSubjectPublicKeyInfo(), public_key_spki_der);
}

// Building an attestation object should preserve P-256 and P-384 keys and
// algorithms.
TEST(PasskeyModelUtilsTest, MakeAttestationObjectForCreation_P256AndP384) {
  for (const auto algorithm : {device::CoseAlgorithmIdentifier::kEs256,
                               device::CoseAlgorithmIdentifier::kEs384}) {
    SCOPED_TRACE(static_cast<int32_t>(algorithm));
    const auto [passkey, public_key_spki_der] =
        GenerateTestPasskey(/*extension_input_data=*/{},
                            /*extension_output_data=*/nullptr, algorithm);

    const device::AttestationObject attestation_object =
        MakeAttestationObjectForCreation(
            kRpId, /*did_complete_uv=*/true,
            base::as_byte_span(passkey.credential_id()), public_key_spki_der);
    const std::optional<device::AttestedCredentialData>& attested_data =
        attestation_object.authenticator_data().attested_data();
    ASSERT_TRUE(attested_data.has_value());
    ASSERT_TRUE(attested_data->public_key());
    EXPECT_EQ(attested_data->public_key()->algorithm,
              static_cast<int32_t>(algorithm));
    EXPECT_EQ(attested_data->public_key()->der_bytes, public_key_spki_der);

    // Round-trip through CBOR serialization to verify the encoded COSE_Key.
    const std::optional<device::AttestationObject> parsed =
        device::AttestationObject::Parse(attestation_object.AsCBOR());
    ASSERT_TRUE(parsed.has_value());
    const std::optional<device::AttestedCredentialData>& parsed_attested =
        parsed->authenticator_data().attested_data();
    ASSERT_TRUE(parsed_attested.has_value());
    ASSERT_TRUE(parsed_attested->public_key());
    EXPECT_EQ(parsed_attested->public_key()->algorithm,
              static_cast<int32_t>(algorithm));
    EXPECT_EQ(parsed_attested->public_key()->der_bytes, public_key_spki_der);
  }
}

TEST(PasskeyModelUtilsTest, GeneratePasskeyWithPRFAndEncryptSecrets) {
  std::vector<uint8_t> prf_input1;
  prf_input1.emplace_back('a');
  ExtensionInputData extension_input_data(
      device::PRFInput::FromUnhashedInputs(prf_input1, std::nullopt));
  ExtensionOutputData extension_output_data;
  auto [passkey, public_key_spki_der] =
      GenerateTestPasskey(extension_input_data, &extension_output_data);
  EXPECT_EQ(passkey.sync_id().size(), 16u);
  EXPECT_EQ(passkey.credential_id().size(), 16u);
  EXPECT_EQ(passkey.rp_id(), kRpId);
  EXPECT_EQ(passkey.user_id(),
            std::string(reinterpret_cast<const char*>(kTestUser.id.data()),
                        kTestUser.id.size()));
  EXPECT_EQ(passkey.user_name(), kTestUser.name);
  EXPECT_EQ(passkey.user_display_name(), kTestUser.display_name);
  EXPECT_FALSE(passkey.third_party_payments_support());
  EXPECT_EQ(passkey.last_used_time_windows_epoch_micros(), 0u);
  EXPECT_GT(passkey.creation_time(), 0u);
  EXPECT_EQ(passkey.key_version(), kTestKeyAndVersion.version);

  // Filled in by the Sync model.
  EXPECT_TRUE(passkey.newly_shadowed_credential_ids().empty());

  EXPECT_TRUE(passkey.has_encrypted());
  sync_pb::WebauthnCredentialSpecifics_Encrypted encrypted_data;
  ASSERT_TRUE(DecryptWebauthnCredentialSpecificsData(
      kTestKeyAndVersion.key, /*device_authorization_key=*/{}, passkey,
      &encrypted_data));
  EXPECT_FALSE(encrypted_data.private_key().empty());
  auto ec_key = crypto::keypair::PrivateKey::FromPrivateKeyInfo(
      base::as_byte_span(encrypted_data.private_key()));
  ASSERT_TRUE(ec_key.has_value());
  ASSERT_TRUE(ec_key->IsEcP256());
  std::vector<uint8_t> ec_key_pub = ec_key->ToSubjectPublicKeyInfo();
  EXPECT_EQ(ec_key_pub, public_key_spki_der);

  EXPECT_EQ(encrypted_data.hmac_secret().size(), 32u);
  EXPECT_TRUE(encrypted_data.cred_blob().empty());
  EXPECT_TRUE(encrypted_data.large_blob().empty());
  EXPECT_EQ(encrypted_data.large_blob_uncompressed_size(), 0u);

  EXPECT_EQ(extension_output_data.prf_result.size(), 32u);
  EXPECT_EQ(extension_output_data.prf_result,
            EvaluateHMAC(encrypted_data, device::PRFInput::FromUnhashedInputs(
                                             prf_input1, std::nullopt)));
}

TEST(PasskeyModelUtilsTest, GeneratePasskeyWithPRFWithoutEval) {
  ExtensionInputData extension_input_data(/*has_prf=*/true,
                                          /*prf_input=*/std::nullopt);
  ExtensionOutputData extension_output_data;
  auto [passkey, public_key_spki_der] =
      GenerateTestPasskey(extension_input_data, &extension_output_data);

  sync_pb::WebauthnCredentialSpecifics_Encrypted encrypted_data;
  ASSERT_TRUE(DecryptWebauthnCredentialSpecificsData(
      kTestKeyAndVersion.key, /*device_authorization_key=*/{}, passkey,
      &encrypted_data));
  EXPECT_EQ(encrypted_data.hmac_secret().size(), 32u);
  EXPECT_TRUE(extension_output_data.prf_result.empty());
}

TEST(PasskeyModelUtilsTest, PRFInputsEmptyVSMissing) {
  std::vector<uint8_t> prf_empty_input, prf_non_empty_input;
  prf_non_empty_input.emplace_back('a');

  ExtensionOutputData extension_output_data;

  // First input empty, 2nd input missing, 1 PRF output.
  device::PRFInput input_data_0X =
      device::PRFInput::FromUnhashedInputs(prf_empty_input, std::nullopt);
  EXPECT_TRUE(input_data_0X.input1.empty());
  EXPECT_FALSE(input_data_0X.input2.has_value());
  GenerateTestPasskey(ExtensionInputData(input_data_0X),
                      &extension_output_data);
  EXPECT_EQ(extension_output_data.prf_result.size(), 32u);

  // First input non empty, 2nd input missing, 1 PRF output.
  device::PRFInput input_data_1X =
      device::PRFInput::FromUnhashedInputs(prf_non_empty_input, std::nullopt);
  EXPECT_FALSE(input_data_1X.input1.empty());
  EXPECT_FALSE(input_data_1X.input2.has_value());
  GenerateTestPasskey(ExtensionInputData(input_data_1X),
                      &extension_output_data);
  EXPECT_EQ(extension_output_data.prf_result.size(), 32u);

  // First input empty, 2nd input empty, 2 PRF outputs.
  device::PRFInput input_data_00 =
      device::PRFInput::FromUnhashedInputs(prf_empty_input, prf_empty_input);
  EXPECT_TRUE(input_data_00.input1.empty());
  EXPECT_TRUE(input_data_00.input2.has_value());
  EXPECT_TRUE(input_data_00.input2->empty());
  GenerateTestPasskey(ExtensionInputData(input_data_00),
                      &extension_output_data);
  EXPECT_EQ(extension_output_data.prf_result.size(), 64u);

  // First input empty, 2nd input non empty, 2 PRF output2.
  device::PRFInput input_data_01 = device::PRFInput::FromUnhashedInputs(
      prf_empty_input, prf_non_empty_input);
  EXPECT_TRUE(input_data_01.input1.empty());
  EXPECT_TRUE(input_data_01.input2.has_value());
  EXPECT_FALSE(input_data_01.input2->empty());
  GenerateTestPasskey(ExtensionInputData(input_data_01),
                      &extension_output_data);
  EXPECT_EQ(extension_output_data.prf_result.size(), 64u);

  // First input non empty, 2nd input empty, 2 PRF outputs.
  device::PRFInput input_data_10 = device::PRFInput::FromUnhashedInputs(
      prf_non_empty_input, prf_empty_input);
  EXPECT_FALSE(input_data_10.input1.empty());
  EXPECT_TRUE(input_data_10.input2.has_value());
  EXPECT_TRUE(input_data_10.input2->empty());
  GenerateTestPasskey(ExtensionInputData(input_data_10),
                      &extension_output_data);
  EXPECT_EQ(extension_output_data.prf_result.size(), 64u);

  // First input non empty, 2nd input non empty, 2 PRF outputs.
  device::PRFInput input_data_11 = device::PRFInput::FromUnhashedInputs(
      prf_non_empty_input, prf_non_empty_input);
  EXPECT_FALSE(input_data_11.input1.empty());
  EXPECT_TRUE(input_data_11.input2.has_value());
  EXPECT_FALSE(input_data_11.input2->empty());
  GenerateTestPasskey(ExtensionInputData(input_data_11),
                      &extension_output_data);
  EXPECT_EQ(extension_output_data.prf_result.size(), 64u);
}

TEST(PasskeyModelUtilsTest, ReturnsTrueForValidPasskey) {
  sync_pb::WebauthnCredentialSpecifics passkey = CreateValidPasskey();

  EXPECT_TRUE(IsPasskeyValid(passkey));
  EXPECT_TRUE(IsGpmPasskeyValid(passkey));
}

TEST(PasskeyModelUtilsTest, ValidatesIncorrectSyncIdLength) {
  sync_pb::WebauthnCredentialSpecifics passkey = CreateValidPasskey();
  passkey.set_sync_id(base::RandBytesAsString(kSyncIdLength - 1));

  EXPECT_FALSE(IsPasskeyValid(passkey));
  EXPECT_FALSE(IsGpmPasskeyValid(passkey));
}

TEST(PasskeyModelUtilsTest, ValidatesRpIdPresence) {
  sync_pb::WebauthnCredentialSpecifics passkey = CreateValidPasskey();
  passkey.clear_rp_id();

  EXPECT_FALSE(IsPasskeyValid(passkey));
  EXPECT_FALSE(IsGpmPasskeyValid(passkey));
}

TEST(PasskeyModelUtilsTest, ValidatesCredentialIdLength) {
  sync_pb::WebauthnCredentialSpecifics passkey = CreateValidPasskey();

  passkey.set_credential_id(
      base::RandBytesAsString(kCredentialIdMinLength - 1));
  EXPECT_FALSE(IsPasskeyValid(passkey));
  EXPECT_FALSE(IsGpmPasskeyValid(passkey));

  passkey.set_credential_id(
      base::RandBytesAsString(kCredentialIdMaxLength + 1));
  EXPECT_FALSE(IsPasskeyValid(passkey));
  EXPECT_FALSE(IsGpmPasskeyValid(passkey));

  passkey.set_credential_id(
      base::RandBytesAsString(kGpmCreatedCredentialIdLength + 1));
  EXPECT_TRUE(IsPasskeyValid(passkey));
  EXPECT_FALSE(IsGpmPasskeyValid(passkey));

  passkey.set_credential_id(
      base::RandBytesAsString(kGpmCreatedCredentialIdLength));
  EXPECT_TRUE(IsPasskeyValid(passkey));
  EXPECT_TRUE(IsGpmPasskeyValid(passkey));
}

TEST(PasskeyModelUtilsTest, ValidatesUserIdLength) {
  sync_pb::WebauthnCredentialSpecifics passkey = CreateValidPasskey();

  passkey.set_user_id(base::RandBytesAsString(kUserIdMaxLength + 1));
  EXPECT_FALSE(IsPasskeyValid(passkey));
  EXPECT_FALSE(IsGpmPasskeyValid(passkey));
}

TEST(PasskeyModelUtilsTest, ValidatesMissingEncryptedFields) {
  sync_pb::WebauthnCredentialSpecifics passkey = CreateValidPasskey();

  passkey.clear_private_key();
  passkey.clear_encrypted();
  EXPECT_FALSE(IsPasskeyValid(passkey));
  EXPECT_FALSE(IsGpmPasskeyValid(passkey));
}

TEST(PasskeyModelUtilsTest, GenerateEcSignature_ValidP256) {
  auto ec_p256_key = crypto::keypair::PrivateKey::GenerateEcP256();
  std::vector<uint8_t> pkcs8 = ec_p256_key.ToPrivateKeyInfo();
  const std::vector<uint8_t> data = {1, 2, 3, 4, 5};

  std::optional<std::vector<uint8_t>> signature =
      GenerateEcSignature(pkcs8, data);
  ASSERT_TRUE(signature.has_value());

  auto public_key = crypto::keypair::PublicKey::FromPrivateKey(ec_p256_key);
  EXPECT_TRUE(crypto::sign::Verify(crypto::sign::SignatureKind::ECDSA_SHA256,
                                   public_key, data, *signature));
}

// Signing with a P-384 private key should produce a valid ECDSA-SHA384
// signature even when P-384 creation is disabled.
TEST(PasskeyModelUtilsTest, GenerateEcSignature_ValidP384) {
  ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({device::kWebAuthnGpmPasskeysP384Assert},
                                {device::kWebAuthnGpmPasskeysP384Create});

  const auto ec_p384_key = crypto::keypair::PrivateKey::GenerateEcP384();
  const std::vector<uint8_t> pkcs8 = ec_p384_key.ToPrivateKeyInfo();
  const std::vector<uint8_t> data = {1, 2, 3, 4, 5};

  const std::optional<std::vector<uint8_t>> signature =
      GenerateEcSignature(pkcs8, data);
  ASSERT_TRUE(signature.has_value());

  const auto public_key =
      crypto::keypair::PublicKey::FromPrivateKey(ec_p384_key);
  EXPECT_TRUE(crypto::sign::Verify(crypto::sign::SignatureKind::ECDSA_SHA384,
                                   public_key, data, *signature));
}

// Signing with a P-384 private key should fail when P-384 assertion is
// disabled.
TEST(PasskeyModelUtilsTest, GenerateEcSignature_P384Disabled) {
  ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(device::kWebAuthnGpmPasskeysP384Assert);

  const std::vector<uint8_t> data = {1, 2, 3, 4, 5};
  const auto ec_p384_key = crypto::keypair::PrivateKey::GenerateEcP384();
  EXPECT_FALSE(
      GenerateEcSignature(ec_p384_key.ToPrivateKeyInfo(), data).has_value());

  const auto ec_p256_key = crypto::keypair::PrivateKey::GenerateEcP256();
  EXPECT_TRUE(
      GenerateEcSignature(ec_p256_key.ToPrivateKeyInfo(), data).has_value());
}

TEST(PasskeyModelUtilsTest, GenerateEcSignature_UnsupportedKey) {
  const std::vector<uint8_t> data = {1, 2, 3, 4, 5};

  // RSA key should be rejected.
  auto rsa_key = crypto::keypair::PrivateKey::GenerateRsa2048();
  EXPECT_FALSE(
      GenerateEcSignature(rsa_key.ToPrivateKeyInfo(), data).has_value());

  // Ed25519 key should be rejected.
  auto ed25519_key = crypto::keypair::PrivateKey::GenerateEd25519();
  EXPECT_FALSE(
      GenerateEcSignature(ed25519_key.ToPrivateKeyInfo(), data).has_value());

  // Invalid bytes should be rejected.
  const std::vector<uint8_t> invalid_bytes = {0x01, 0x02, 0x03};
  EXPECT_FALSE(GenerateEcSignature(invalid_bytes, data).has_value());
}

// Test that the device authorization key is ignored when decrypting the
// `encrypted` case.
TEST(PasskeyModelUtilsTest, IgnoresDeviceAuthorizationKeyForEncryptedCase) {
  const sync_pb::WebauthnCredentialSpecifics_Encrypted secrets =
      CreateTestSecrets();
  sync_pb::WebauthnCredentialSpecifics passkey;
  ASSERT_TRUE(EncryptWebauthnCredentialSpecificsData(
      kTestKeyAndVersion, /*device_authorization_key=*/std::nullopt, secrets,
      &passkey));

  sync_pb::WebauthnCredentialSpecifics_Encrypted out;
  EXPECT_TRUE(DecryptWebauthnCredentialSpecificsData(kTestKeyAndVersion.key,
                                                     kWrongKey, passkey, &out));
  EXPECT_THAT(out, EqualsProto(secrets));
}

// Tests that `EncryptWebauthnCredentialSpecificsData` ignores the device
// authorization key and writes `encrypted` if
// `kDeviceAuthorizationPasskeyEncryption` is disabled.
TEST(PasskeyModelUtilsTest, EncryptsAsEncryptedWithFeatureDisabled) {
  ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kDeviceAuthorizationPasskeyEncryption);
  const sync_pb::WebauthnCredentialSpecifics_Encrypted secrets =
      CreateTestSecrets();
  sync_pb::WebauthnCredentialSpecifics passkey;
  ASSERT_TRUE(EncryptWebauthnCredentialSpecificsData(
      kTestKeyAndVersion, CreateTestDeviceAuthorizationKey(), secrets,
      &passkey));
  EXPECT_TRUE(passkey.has_encrypted());
  EXPECT_TRUE(passkey.has_key_version());
  EXPECT_EQ(passkey.key_version(), kTestKeyAndVersion.version);
  EXPECT_FALSE(passkey.has_device_authorization_key_version());

  sync_pb::WebauthnCredentialSpecifics_Encrypted out;
  EXPECT_TRUE(DecryptWebauthnCredentialSpecificsData(
      kTestKeyAndVersion.key, /*device_authorization_key=*/{}, passkey, &out));
  EXPECT_THAT(out, EqualsProto(secrets));
}

// Test that the `security_domain_encrypted` case can't be decrypted if
// `kDeviceAuthorizationPasskeyDecryption` is disabled.
TEST(PasskeyModelUtilsTest,
     FailsToDecryptSecurityDomainPasskeyWithFeatureDisabled) {
  ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kDeviceAuthorizationPasskeyDecryption);
  sync_pb::WebauthnCredentialSpecifics_Encrypted out;
  EXPECT_FALSE(DecryptWebauthnCredentialSpecificsData(
      kTestKeyAndVersion.key, kTestDeviceAuthorizationKey,
      CreatePasskeyWithSecurityDomainEncrypted(kTestSecurityDomainEncrypted),
      &out));
}

// Test fixture with `kDeviceAuthorizationPasskeyDecryption` and
// `kDeviceAuthorizationPasskeyEncryption` enabled.
class PasskeyModelUtilsDeviceAuthorizationTest : public testing::Test {
 public:
  PasskeyModelUtilsDeviceAuthorizationTest() {
    feature_list_.InitWithFeatures({kDeviceAuthorizationPasskeyDecryption,
                                    kDeviceAuthorizationPasskeyEncryption},
                                   {});
  }

 private:
  ScopedFeatureList feature_list_;
};

// Tests that `EncryptWebauthnCredentialSpecificsData` writes
// `security_domain_encrypted` and `device_authorization_key_version`, and can
// be decrypted with valid keys.
TEST_F(PasskeyModelUtilsDeviceAuthorizationTest,
       EncryptsAndDecryptsSecurityDomainPasskey) {
  const sync_pb::WebauthnCredentialSpecifics_Encrypted secrets =
      CreateTestSecrets();
  sync_pb::WebauthnCredentialSpecifics passkey;
  ASSERT_TRUE(EncryptWebauthnCredentialSpecificsData(
      kTestKeyAndVersion, CreateTestDeviceAuthorizationKey(), secrets,
      &passkey));
  EXPECT_TRUE(passkey.has_security_domain_encrypted());
  EXPECT_TRUE(passkey.has_key_version());
  EXPECT_EQ(passkey.key_version(), kTestKeyAndVersion.version);
  EXPECT_EQ(passkey.device_authorization_key_version(),
            kTestDeviceAuthorizationKeyVersion);

  sync_pb::WebauthnCredentialSpecifics_Encrypted out;
  EXPECT_TRUE(DecryptWebauthnCredentialSpecificsData(
      kTestKeyAndVersion.key, kTestDeviceAuthorizationKey, passkey, &out));
  EXPECT_THAT(out, EqualsProto(secrets));
}

// Tests that `EncryptWebauthnCredentialSpecificsData` fails without a device
// authorization key when `kDeviceAuthorizationPasskeyEncryption` is enabled.
TEST_F(PasskeyModelUtilsDeviceAuthorizationTest,
       EncryptionFailsWithoutDeviceAuthorizationKey) {
  sync_pb::WebauthnCredentialSpecifics passkey;
  EXPECT_FALSE(EncryptWebauthnCredentialSpecificsData(
      kTestKeyAndVersion, /*device_authorization_key=*/std::nullopt,
      CreateTestSecrets(), &passkey));
  EXPECT_EQ(passkey.encrypted_data_case(),
            sync_pb::WebauthnCredentialSpecifics::ENCRYPTED_DATA_NOT_SET);
  EXPECT_FALSE(passkey.has_key_version());
  EXPECT_FALSE(passkey.has_device_authorization_key_version());
}

// Test decryption of the `security_domain_encrypted` case for
// `WebAuthnCredentialSpecifics.encrypted_data`.
TEST_F(PasskeyModelUtilsDeviceAuthorizationTest, DecryptsWithValidKeys) {
  sync_pb::WebauthnCredentialSpecifics_Encrypted out;
  EXPECT_TRUE(DecryptWebauthnCredentialSpecificsData(
      kTestKeyAndVersion.key, kTestDeviceAuthorizationKey,
      CreatePasskeyWithSecurityDomainEncrypted(kTestSecurityDomainEncrypted),
      &out));
  EXPECT_THAT(out, EqualsProto(CreateTestSecrets()));
}

// Test that the `security_domain_encrypted` case can't be decrypted without a
// device authorization key.
TEST_F(PasskeyModelUtilsDeviceAuthorizationTest,
       DecryptionFailsWithoutDeviceAuthorizationKey) {
  sync_pb::WebauthnCredentialSpecifics_Encrypted out;
  EXPECT_FALSE(DecryptWebauthnCredentialSpecificsData(
      kTestKeyAndVersion.key, /*device_authorization_key=*/{},
      CreatePasskeyWithSecurityDomainEncrypted(kTestSecurityDomainEncrypted),
      &out));
}

// Test that the `security_domain_encrypted` case can't be decrypted with the
// wrong trusted vault key.
TEST_F(PasskeyModelUtilsDeviceAuthorizationTest,
       DecryptionFailsWithWrongTrustedVaultKey) {
  sync_pb::WebauthnCredentialSpecifics_Encrypted out;
  EXPECT_FALSE(DecryptWebauthnCredentialSpecificsData(
      kWrongKey, kTestDeviceAuthorizationKey,
      CreatePasskeyWithSecurityDomainEncrypted(kTestSecurityDomainEncrypted),
      &out));
}

// Test that the `security_domain_encrypted` case can't be decrypted with the
// wrong device authorization key.
TEST_F(PasskeyModelUtilsDeviceAuthorizationTest,
       DecryptionFailsWithWrongDeviceAuthorizationKey) {
  sync_pb::WebauthnCredentialSpecifics_Encrypted out;
  EXPECT_FALSE(DecryptWebauthnCredentialSpecificsData(
      kTestKeyAndVersion.key, kWrongKey,
      CreatePasskeyWithSecurityDomainEncrypted(kTestSecurityDomainEncrypted),
      &out));
}

// Test that decryption fails if `security_domain_encrypted` doesn't decrypt to
// a valid `SecurityDomainEncrypted` message.
TEST_F(PasskeyModelUtilsDeviceAuthorizationTest,
       DecryptionFailsWithInvalidOuterProto) {
  sync_pb::WebauthnCredentialSpecifics_Encrypted out;
  EXPECT_FALSE(DecryptWebauthnCredentialSpecificsData(
      kTestKeyAndVersion.key, kTestDeviceAuthorizationKey,
      CreatePasskeyWithSecurityDomainEncrypted(
          kTestInvalidSecurityDomainEncrypted),
      &out));
}

// Test that decryption fails if `security_domain_encrypted` decrypts to a
// `SecurityDomainEncrypted` message without `device_authorization_encrypted`.
TEST_F(PasskeyModelUtilsDeviceAuthorizationTest,
       DecryptionFailsWithEmptyOuterProto) {
  // An empty `SecurityDomainEncrypted` message encrypted with
  // `kTestKeyAndVersion.key`.
  static constexpr auto kSecurityDomainEncrypted = base::span_from_cstring(
      "\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\xdd\x7c\xdf\xef"
      "\x9d\x6f\x60\x19\xe5\xaa\x0a\xa0\x69\x90\x07\x98");
  sync_pb::WebauthnCredentialSpecifics_Encrypted out;
  EXPECT_FALSE(DecryptWebauthnCredentialSpecificsData(
      kTestKeyAndVersion.key, kTestDeviceAuthorizationKey,
      CreatePasskeyWithSecurityDomainEncrypted(kSecurityDomainEncrypted),
      &out));
}

// Test that decryption fails if `device_authorization_encrypted` doesn't
// decrypt to a valid `Encrypted` message.
TEST_F(PasskeyModelUtilsDeviceAuthorizationTest,
       DecryptionFailsWithInvalidInnerProto) {
  // Like `kTestSecurityDomainEncrypted`, but with an invalid message (a single
  // `0xff` byte) instead of the `CreateTestSecrets()` secrets.
  static constexpr auto kSecurityDomainEncrypted = base::span_from_cstring(
      "\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x0a\x9d\xe6\xde\xd0"
      "\x51\x65\x77\x76\x24\x8e\x64\x4d\x12\x10\x20\xd2\xb1\x05\x9b\xeb"
      "\xdf\x19\x93\xbe\xac\xfe\x0b\xf1\x91\x09\xf0\x33\x78\x71\x85\x1f"
      "\x94\x2d\x2c\xe4\x95\xe5\xcc\x20\x64\x84\x53");
  sync_pb::WebauthnCredentialSpecifics_Encrypted out;
  EXPECT_FALSE(DecryptWebauthnCredentialSpecificsData(
      kTestKeyAndVersion.key, kTestDeviceAuthorizationKey,
      CreatePasskeyWithSecurityDomainEncrypted(kSecurityDomainEncrypted),
      &out));
}

TEST(PasskeyModelUtilsTest,
     ShouldReturnNulloptWhenFindingLatestKeyInEmptyKeys) {
  DeviceAuthorizationKeys empty_keys;
  EXPECT_FALSE(FindLatestDeviceAuthorizationKey(empty_keys).has_value());
}

TEST(PasskeyModelUtilsTest, ShouldFindLatestDeviceAuthorizationKey) {
  DeviceAuthorizationKeys keys;
  DeviceAuthorizationKey* key1 = keys.add_keys();
  key1->set_version(2);
  key1->set_key("key_v2");
  DeviceAuthorizationKey* key2 = keys.add_keys();
  key2->set_version(5);
  key2->set_key("key_v5");
  DeviceAuthorizationKey* key3 = keys.add_keys();
  key3->set_version(3);
  key3->set_key("key_v3");

  base::optional_ref<const DeviceAuthorizationKey> latest =
      FindLatestDeviceAuthorizationKey(keys);
  ASSERT_TRUE(latest.has_value());
  EXPECT_EQ(latest->version(), 5);
  EXPECT_EQ(latest->key(), "key_v5");
}

TEST(PasskeyModelUtilsTest,
     ShouldReturnNulloptWhenFindingKeyWithVersionInEmptyKeys) {
  EXPECT_FALSE(
      FindDeviceAuthorizationKeyWithVersion(DeviceAuthorizationKeys(), 0)
          .has_value());
}

TEST(PasskeyModelUtilsTest,
     ShouldReturnNulloptWhenFindingKeyWithMissingVersion) {
  DeviceAuthorizationKeys keys;
  DeviceAuthorizationKey* key = keys.add_keys();
  key->set_version(2);
  key->set_key("key_v2");

  EXPECT_FALSE(FindDeviceAuthorizationKeyWithVersion(keys, 3).has_value());
}

TEST(PasskeyModelUtilsTest, ShouldFindDeviceAuthorizationKeyWithVersion) {
  DeviceAuthorizationKeys keys;
  DeviceAuthorizationKey* key1 = keys.add_keys();
  key1->set_version(2);
  key1->set_key("key_v2");
  DeviceAuthorizationKey* key2 = keys.add_keys();
  key2->set_version(5);
  key2->set_key("key_v5");

  std::optional<base::span<const uint8_t>> found =
      FindDeviceAuthorizationKeyWithVersion(keys, 5);
  ASSERT_TRUE(found.has_value());
  EXPECT_EQ(base::as_string_view(*found), "key_v5");
}

TEST(PasskeyModelUtilsTest,
     DecryptWebauthnCredentialSpecificsDataWithKeys_MatchesKeyVersion) {
  sync_pb::WebauthnCredentialSpecifics passkey;
  ASSERT_TRUE(EncryptWebauthnCredentialSpecificsData(
      trusted_vault::TrustedVaultKeyAndVersion(kTestKeyAndVersion.key,
                                               /*version=*/2),
      /*device_authorization_key=*/std::nullopt, CreateTestSecrets(),
      &passkey));

  const std::vector<trusted_vault::TrustedVaultKeyAndVersion> keys = {
      trusted_vault::TrustedVaultKeyAndVersion(
          std::vector<uint8_t>(kWrongKey.begin(), kWrongKey.end()),
          /*version=*/1),
      trusted_vault::TrustedVaultKeyAndVersion(kTestKeyAndVersion.key,
                                               /*version=*/2),
      trusted_vault::TrustedVaultKeyAndVersion(
          std::vector<uint8_t>(kWrongKey.begin(), kWrongKey.end()),
          /*version=*/3),
  };

  sync_pb::WebauthnCredentialSpecifics_Encrypted out;
  EXPECT_TRUE(DecryptWebauthnCredentialSpecificsData(
      keys, /*device_authorization_key=*/{}, passkey, &out));
  EXPECT_THAT(out, EqualsProto(CreateTestSecrets()));
}

TEST(PasskeyModelUtilsTest,
     DecryptWebauthnCredentialSpecificsDataWithKeys_MismatchedKeyVersionFails) {
  sync_pb::WebauthnCredentialSpecifics passkey;
  ASSERT_TRUE(EncryptWebauthnCredentialSpecificsData(
      trusted_vault::TrustedVaultKeyAndVersion(kTestKeyAndVersion.key,
                                               /*version=*/2),
      /*device_authorization_key=*/std::nullopt, CreateTestSecrets(),
      &passkey));

  const std::vector<trusted_vault::TrustedVaultKeyAndVersion> keys = {
      trusted_vault::TrustedVaultKeyAndVersion(kTestKeyAndVersion.key,
                                               /*version=*/1),
      trusted_vault::TrustedVaultKeyAndVersion(
          std::vector<uint8_t>(kWrongKey.begin(), kWrongKey.end()),
          /*version=*/2),
  };

  sync_pb::WebauthnCredentialSpecifics_Encrypted out;
  EXPECT_FALSE(DecryptWebauthnCredentialSpecificsData(
      keys, /*device_authorization_key=*/{}, passkey, &out));
}

TEST(PasskeyModelUtilsTest,
     DecryptWebauthnCredentialSpecificsDataWithKeys_FallsBackWhenVersionUnset) {
  sync_pb::WebauthnCredentialSpecifics passkey;
  ASSERT_TRUE(EncryptWebauthnCredentialSpecificsData(
      kTestKeyAndVersion, /*device_authorization_key=*/std::nullopt,
      CreateTestSecrets(), &passkey));
  passkey.clear_key_version();

  const std::vector<trusted_vault::TrustedVaultKeyAndVersion> keys = {
      trusted_vault::TrustedVaultKeyAndVersion(kTestKeyAndVersion.key,
                                               /*version=*/1),
      trusted_vault::TrustedVaultKeyAndVersion(
          std::vector<uint8_t>(kWrongKey.begin(), kWrongKey.end()),
          /*version=*/2),
  };

  sync_pb::WebauthnCredentialSpecifics_Encrypted out;
  EXPECT_TRUE(DecryptWebauthnCredentialSpecificsData(
      keys, /*device_authorization_key=*/{}, passkey, &out));
  EXPECT_THAT(out, EqualsProto(CreateTestSecrets()));
}

TEST(PasskeyModelUtilsTest,
     DecryptWebauthnCredentialSpecificsDataWithKeys_FallsBackWhenVersionZero) {
  sync_pb::WebauthnCredentialSpecifics passkey;
  ASSERT_TRUE(EncryptWebauthnCredentialSpecificsData(
      trusted_vault::TrustedVaultKeyAndVersion(kTestKeyAndVersion.key,
                                               /*version=*/0),
      /*device_authorization_key=*/std::nullopt, CreateTestSecrets(),
      &passkey));
  ASSERT_TRUE(passkey.has_key_version());
  ASSERT_EQ(passkey.key_version(), 0);

  const std::vector<trusted_vault::TrustedVaultKeyAndVersion> keys = {
      trusted_vault::TrustedVaultKeyAndVersion(kTestKeyAndVersion.key,
                                               /*version=*/1),
      trusted_vault::TrustedVaultKeyAndVersion(
          std::vector<uint8_t>(kWrongKey.begin(), kWrongKey.end()),
          /*version=*/2),
  };

  sync_pb::WebauthnCredentialSpecifics_Encrypted out;
  EXPECT_TRUE(DecryptWebauthnCredentialSpecificsData(
      keys, /*device_authorization_key=*/{}, passkey, &out));
  EXPECT_THAT(out, EqualsProto(CreateTestSecrets()));
}

TEST(
    PasskeyModelUtilsTest,
    DecryptWebauthnCredentialSpecificsDataWithKeys_FallbackFailsWhenNoKeyMatches) {
  sync_pb::WebauthnCredentialSpecifics passkey;
  ASSERT_TRUE(EncryptWebauthnCredentialSpecificsData(
      kTestKeyAndVersion, /*device_authorization_key=*/std::nullopt,
      CreateTestSecrets(), &passkey));
  passkey.clear_key_version();

  const std::vector<trusted_vault::TrustedVaultKeyAndVersion> keys = {
      trusted_vault::TrustedVaultKeyAndVersion(
          std::vector<uint8_t>(kWrongKey.begin(), kWrongKey.end()),
          /*version=*/1),
      trusted_vault::TrustedVaultKeyAndVersion(
          std::vector<uint8_t>(kWrongKey.begin(), kWrongKey.end()),
          /*version=*/2),
  };

  sync_pb::WebauthnCredentialSpecifics_Encrypted out;
  EXPECT_FALSE(DecryptWebauthnCredentialSpecificsData(
      keys, /*device_authorization_key=*/{}, passkey, &out));
}

TEST(PasskeyModelUtilsTest,
     DecryptWebauthnCredentialSpecificsDataWithKeys_EmptyKeysFails) {
  sync_pb::WebauthnCredentialSpecifics passkey;
  ASSERT_TRUE(EncryptWebauthnCredentialSpecificsData(
      kTestKeyAndVersion, /*device_authorization_key=*/std::nullopt,
      CreateTestSecrets(), &passkey));

  const std::vector<trusted_vault::TrustedVaultKeyAndVersion> keys;
  sync_pb::WebauthnCredentialSpecifics_Encrypted out;
  EXPECT_FALSE(DecryptWebauthnCredentialSpecificsData(
      keys, /*device_authorization_key=*/{}, passkey, &out));
}

TEST_F(
    PasskeyModelUtilsDeviceAuthorizationTest,
    DecryptWebauthnCredentialSpecificsDataWithKeys_ForwardsDeviceAuthorizationKey) {
  sync_pb::WebauthnCredentialSpecifics passkey =
      CreatePasskeyWithSecurityDomainEncrypted(kTestSecurityDomainEncrypted);
  passkey.set_key_version(kTestKeyAndVersion.version);

  const std::vector<trusted_vault::TrustedVaultKeyAndVersion> keys = {
      trusted_vault::TrustedVaultKeyAndVersion(
          std::vector<uint8_t>(kWrongKey.begin(), kWrongKey.end()),
          /*version=*/kTestKeyAndVersion.version - 1),
      kTestKeyAndVersion,
      trusted_vault::TrustedVaultKeyAndVersion(
          std::vector<uint8_t>(kWrongKey.begin(), kWrongKey.end()),
          /*version=*/kTestKeyAndVersion.version + 1),
  };

  sync_pb::WebauthnCredentialSpecifics_Encrypted out;
  EXPECT_FALSE(DecryptWebauthnCredentialSpecificsData(
      keys, /*device_authorization_key=*/{}, passkey, &out));
  EXPECT_TRUE(DecryptWebauthnCredentialSpecificsData(
      keys, kTestDeviceAuthorizationKey, passkey, &out));
  EXPECT_THAT(out, EqualsProto(CreateTestSecrets()));
}

TEST(PasskeyModelUtilsTest, HasValidTrustedVaultKeyForPasskey_Encrypted) {
  sync_pb::WebauthnCredentialSpecifics passkey;
  ASSERT_TRUE(EncryptWebauthnCredentialSpecificsData(
      kTestKeyAndVersion, /*device_authorization_key=*/std::nullopt,
      CreateTestSecrets(), &passkey));

  const trusted_vault::TrustedVaultKeyAndVersion wrong_key(
      std::vector<uint8_t>(kWrongKey.begin(), kWrongKey.end()),
      /*version=*/kTestKeyAndVersion.version);
  EXPECT_TRUE(HasValidTrustedVaultKeyForPasskey({kTestKeyAndVersion}, passkey));
  EXPECT_FALSE(HasValidTrustedVaultKeyForPasskey({wrong_key}, passkey));

  sync_pb::WebauthnCredentialSpecifics invalid_proto_passkey;
  invalid_proto_passkey.set_encrypted(
      base::as_string_view(kTestInvalidEncrypted));
  EXPECT_FALSE(HasValidTrustedVaultKeyForPasskey({kTestKeyAndVersion},
                                                 invalid_proto_passkey));
}

TEST(PasskeyModelUtilsTest,
     HasValidTrustedVaultKeyForPasskey_SecurityDomainEncrypted) {
  ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kDeviceAuthorizationPasskeyDecryption);

  const trusted_vault::TrustedVaultKeyAndVersion wrong_key(
      std::vector<uint8_t>(kWrongKey.begin(), kWrongKey.end()), /*version=*/1);
  const sync_pb::WebauthnCredentialSpecifics passkey =
      CreatePasskeyWithSecurityDomainEncrypted(kTestSecurityDomainEncrypted);
  EXPECT_TRUE(HasValidTrustedVaultKeyForPasskey({kTestKeyAndVersion}, passkey));
  EXPECT_FALSE(HasValidTrustedVaultKeyForPasskey({wrong_key}, passkey));

  EXPECT_FALSE(HasValidTrustedVaultKeyForPasskey(
      {kTestKeyAndVersion}, CreatePasskeyWithSecurityDomainEncrypted(
                                kTestInvalidSecurityDomainEncrypted)));
}

TEST(PasskeyModelUtilsTest,
     HasValidTrustedVaultKeyForPasskey_PrivateKeyAndNotSet) {
  const trusted_vault::TrustedVaultKeyAndVersion wrong_key(
      std::vector<uint8_t>(kWrongKey.begin(), kWrongKey.end()), /*version=*/1);
  sync_pb::WebauthnCredentialSpecifics private_key_passkey;
  private_key_passkey.set_private_key(
      base::as_string_view(kTestEncryptedPrivateKey));
  EXPECT_TRUE(HasValidTrustedVaultKeyForPasskey({kTestKeyAndVersion},
                                                private_key_passkey));
  EXPECT_FALSE(
      HasValidTrustedVaultKeyForPasskey({wrong_key}, private_key_passkey));
  EXPECT_FALSE(HasValidTrustedVaultKeyForPasskey(
      {kTestKeyAndVersion}, sync_pb::WebauthnCredentialSpecifics()));
}

TEST(PasskeyModelUtilsTest, HasValidTrustedVaultKeyForPasskey_KeyVersion) {
  ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kDeviceAuthorizationPasskeyDecryption);

  sync_pb::WebauthnCredentialSpecifics passkey =
      CreatePasskeyWithSecurityDomainEncrypted(kTestSecurityDomainEncrypted);
  passkey.set_key_version(2);

  const std::vector<uint8_t> wrong_key_bytes(kWrongKey.begin(),
                                             kWrongKey.end());
  // Matches the key with version 2.
  EXPECT_TRUE(HasValidTrustedVaultKeyForPasskey(
      {trusted_vault::TrustedVaultKeyAndVersion(wrong_key_bytes, /*version=*/1),
       trusted_vault::TrustedVaultKeyAndVersion(kTestKeyAndVersion.key,
                                                /*version=*/2),
       trusted_vault::TrustedVaultKeyAndVersion(wrong_key_bytes,
                                                /*version=*/3)},
      passkey));

  // Does not trial-validate mismatched versions when `key_version` is positive.
  EXPECT_FALSE(HasValidTrustedVaultKeyForPasskey(
      {trusted_vault::TrustedVaultKeyAndVersion(kTestKeyAndVersion.key,
                                                /*version=*/1),
       trusted_vault::TrustedVaultKeyAndVersion(wrong_key_bytes,
                                                /*version=*/2)},
      passkey));

  // Falls back across keys when `key_version` is 0 (legacy unknown sentinel).
  passkey.set_key_version(0);
  EXPECT_TRUE(HasValidTrustedVaultKeyForPasskey(
      {trusted_vault::TrustedVaultKeyAndVersion(kTestKeyAndVersion.key,
                                                /*version=*/1),
       trusted_vault::TrustedVaultKeyAndVersion(wrong_key_bytes,
                                                /*version=*/2)},
      passkey));

  // Falls back across keys when `key_version` is unset.
  passkey.clear_key_version();
  EXPECT_TRUE(HasValidTrustedVaultKeyForPasskey(
      {trusted_vault::TrustedVaultKeyAndVersion(kTestKeyAndVersion.key,
                                                /*version=*/1),
       trusted_vault::TrustedVaultKeyAndVersion(wrong_key_bytes,
                                                /*version=*/2)},
      passkey));
}

}  // namespace
}  // namespace webauthn::passkey_model_utils
