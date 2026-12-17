// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/credential_provider_extension/passkey_util.h"

#import <CommonCrypto/CommonCrypto.h>

#import <optional>
#import <utility>
#import <vector>

#import "base/apple/foundation_util.h"
#import "base/strings/string_number_conversions.h"
#import "components/cbor/reader.h"
#import "components/cbor/values.h"
#import "components/sync/protocol/webauthn_credential_specifics.pb.h"
#import "components/trusted_vault/trusted_vault_key_and_version.h"
#import "components/webauthn/core/browser/passkey_model_utils.h"
#import "crypto/keypair.h"
#import "crypto/sign.h"
#import "device/fido/attestation_object.h"
#import "device/fido/attested_credential_data.h"
#import "device/fido/authenticator_data.h"
#import "device/fido/public/fido_constants.h"
#import "device/fido/public_key.h"
#import "ios/chrome/common/app_group/app_group_constants.h"
#import "ios/chrome/common/credential_provider/archivable_credential+passkey.h"
#import "ios/chrome/common/credential_provider/constants.h"
#import "ios/chrome/credential_provider_extension/passkey_util_swift.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

namespace {

void Append(std::vector<uint8_t>& container, NSData* data) {
  base::span<const uint8_t> span = base::apple::NSDataToSpan(data);
  container.insert(container.end(), span.begin(), span.end());
}

NSData* StringToData(std::string str) {
  return [NSData dataWithBytes:str.data() length:str.length()];
}

NSData* Sha256(NSData* data) {
  NSMutableData* mac_out =
      [NSMutableData dataWithLength:CC_SHA256_DIGEST_LENGTH];
  CC_SHA256(data.bytes, data.length,
            static_cast<unsigned char*>(mac_out.mutableBytes));
  return mac_out;
}

NSData* ClientDataHash() {
  return Sha256(StringToData("ClientDataHash"));
}

std::vector<trusted_vault::TrustedVaultKeyAndVersion> TrustedVaultKeys() {
  const std::vector<char> key_values = {
      '\x1f', '\xfa', '\x97', '\x98', '\xdf', '\n',   '\xc7', '\xe4',
      '\xf6', 'G',    '\xd5', 'm',    'C',    '\xa2', 'P',    '\xe0',
      '\xa2', 'E',    '\x90', '\xb2', '\x86', '\xbf', '\xfc', 'E',
      '\e',   'N',    '\x15', '\xea', 'G',    '\x9b', '\x9b', '\xc8'};
  return {trusted_vault::TrustedVaultKeyAndVersion(
      std::vector<uint8_t>(key_values.begin(), key_values.end()),
      /*version=*/0)};
}

std::vector<uint8_t> WrongTrustedVaultKey() {
  return std::vector<uint8_t>(32u, 0);
}

NSArray<NSData*>* PRFInputs() {
  NSData* input1 = [@"01234567890123456789012345678901"
      dataUsingEncoding:NSUTF8StringEncoding];
  NSData* input2 = [@"abcdefghijabcdefghijabcdefghijab"
      dataUsingEncoding:NSUTF8StringEncoding];
  return [NSArray arrayWithObjects:input1, input2, nil];
}

std::pair<ArchivableCredential*, std::vector<uint8_t>>
TestPasskeyCredentialWithAlgorithm(std::optional<int32_t> key_version,
                                   device::CoseAlgorithmIdentifier algorithm) {
  std::vector<uint8_t> user_id;
  Append(user_id, StringToData("userId"));
  std::string rp_id_str("rpId");
  std::string user_name_str("username");

  // Generate a key pair containing the webauthn specifics and the public key.
  std::pair<sync_pb::WebauthnCredentialSpecifics, std::vector<uint8_t>>
      generated_passkey =
          webauthn::passkey_model_utils::GeneratePasskeyAndEncryptSecrets(
              rp_id_str,
              webauthn::PasskeyModel::UserEntity(user_id, user_name_str,
                                                 user_name_str),
              trusted_vault::TrustedVaultKeyAndVersion(
                  TrustedVaultKeys()[0].key, key_version.value_or(0)),
              /*device_authorization_key=*/std::nullopt,
              /*extension_input_data=*/{},
              /*extension_output_data=*/nullptr, algorithm);
  if (!key_version.has_value()) {
    generated_passkey.first.clear_key_version();
  }

  return {
      [[ArchivableCredential alloc] initWithFavicon:nil
                                               gaia:nil
                                            passkey:generated_passkey.first],
      std::move(generated_passkey.second)};
}

ArchivableCredential* TestPasskeyCredential(
    std::optional<int32_t> key_version = 0) {
  return TestPasskeyCredentialWithAlgorithm(
             key_version, device::CoseAlgorithmIdentifier::kEs256)
      .first;
}

}  // namespace

namespace credential_provider_extension {

class PasskeyUtilTest : public PlatformTest {
 public:
  void SetUp() override;
  void TearDown() override;
};

void PasskeyUtilTest::SetUp() {}

void PasskeyUtilTest::TearDown() {
  [app_group::GetGroupUserDefaults()
      removeObjectForKey:
          AppGroupUserDefaultsCredentialProviderPasskeyP384AssertEnabled()];
}

// Tests assertion returns valid authenticator data.
TEST_F(PasskeyUtilTest, AssertionAuthenticatorDataIsValid) {
  NSData* clientDataHash = ClientDataHash();
  id<Credential> credential = TestPasskeyCredential();

  // An empty allowedCredentials list means all credentials are accepted.
  NSArray<NSData*>* allowedCredentials = [NSArray array];

  // Compute the SHA256 of rpId, which is included in the assertion
  // credential.
  NSRange rpIdRange = NSMakeRange(0, 32);
  NSData* rpIdSha =
      Sha256([credential.rpId dataUsingEncoding:NSUTF8StringEncoding]);

  PasskeyAssertionOutput passkeyAssertionOutput =
      PerformPasskeyAssertion(credential, clientDataHash, allowedCredentials,
                              TrustedVaultKeys(), /*prf_inputs=*/nil,
                              /*did_complete_uv=*/true);

  EXPECT_NSEQ(clientDataHash, passkeyAssertionOutput.credential.clientDataHash);
  EXPECT_NSEQ(credential.credentialId,
              passkeyAssertionOutput.credential.credentialID);
  EXPECT_NSEQ(credential.rpId, passkeyAssertionOutput.credential.relyingParty);
  EXPECT_NSEQ(credential.userId, passkeyAssertionOutput.credential.userHandle);

  // Verify that the first 32 bytes of the authenticator data are the SHA256
  // of rpId.
  EXPECT_NSEQ([passkeyAssertionOutput.credential.authenticatorData
                  subdataWithRange:rpIdRange],
              rpIdSha);
}

// Tests that values passed as the `did_complete_uv` param for
// PerformPasskeyAssertion are correctly represented in the authenticator data.
TEST_F(PasskeyUtilTest, PerformPasskeyAssertionPropagatesUVBit) {
  for (bool did_complete_uv : std::vector<bool>{true, false}) {
    PasskeyAssertionOutput passkeyAssertionOutput = PerformPasskeyAssertion(
        TestPasskeyCredential(), ClientDataHash(), /*allowed_credentials=*/@[],
        TrustedVaultKeys(), /*prf_inputs=*/nil, did_complete_uv);

    std::optional<device::AuthenticatorData> auth_data =
        device::AuthenticatorData::DecodeAuthenticatorData(
            base::apple::NSDataToSpan(
                passkeyAssertionOutput.credential.authenticatorData));
    ASSERT_TRUE(auth_data.has_value());

    bool uv_flag_value =
        auth_data->flags() &
        static_cast<uint8_t>(
            device::AuthenticatorData::Flag::kTestOfUserVerification);
    EXPECT_EQ(did_complete_uv, uv_flag_value);
  }
}

// Tests assertion fails if the credential is not allowed.
TEST_F(PasskeyUtilTest, AssertionFailsOnCredentialId) {
  NSData* clientDataHash = ClientDataHash();
  id<Credential> credential = TestPasskeyCredential();

  NSArray<NSData*>* allowedCredentials =
      [NSArray arrayWithObject:StringToData("otherCredentialId")];
  PasskeyAssertionOutput passkeyAssertionOutput = PerformPasskeyAssertion(
      credential, clientDataHash, allowedCredentials, TrustedVaultKeys(),
      /*prf_inputs=*/nil, /*did_complete_uv=*/true);
  EXPECT_NSEQ(passkeyAssertionOutput.credential, nil);
}

// Tests assertion succeeds if the credential is allowed.
TEST_F(PasskeyUtilTest, AssertionSucceedsOnCredentialId) {
  NSData* clientDataHash = ClientDataHash();
  id<Credential> credential = TestPasskeyCredential();

  NSArray<NSData*>* allowedCredentials =
      [NSArray arrayWithObject:credential.credentialId];
  PasskeyAssertionOutput passkeyAssertionOutput = PerformPasskeyAssertion(
      credential, clientDataHash, allowedCredentials, TrustedVaultKeys(),
      /*prf_inputs=*/nil, /*did_complete_uv=*/true);
  EXPECT_NSNE(passkeyAssertionOutput.credential, nil);
}

// Tests that creating a passkey works properly for ES256 and ES384.
TEST_F(PasskeyUtilTest, CreationSucceeds) {
  NSData* client_data_hash = ClientDataHash();
  id<Credential> credential = TestPasskeyCredential();
  NSString* rp_id = credential.rpId;
  NSString* username = credential.username;
  NSData* user_id = credential.userId;

  for (device::CoseAlgorithmIdentifier algorithm :
       {device::CoseAlgorithmIdentifier::kEs256,
        device::CoseAlgorithmIdentifier::kEs384}) {
    PasskeyCreationOutput passkey_creation_output = PerformPasskeyCreation(
        client_data_hash, rp_id, username, user_id, /*gaia=*/nil,
        TrustedVaultKeys(), algorithm, /*prf_inputs=*/nil,
        /*did_complete_uv=*/true);

    ASPasskeyRegistrationCredential* created_credential =
        passkey_creation_output.credential;
    EXPECT_NSEQ(created_credential.clientDataHash, client_data_hash);
    EXPECT_EQ(created_credential.credentialID.length, 16u);
    EXPECT_NSEQ(created_credential.relyingParty, rp_id);

    NSData* attestation_object_data = created_credential.attestationObject;
    ASSERT_NSNE(attestation_object_data, nil);

    std::optional<cbor::Value> attestation_cbor =
        cbor::Reader::Read(base::apple::NSDataToSpan(attestation_object_data));
    ASSERT_TRUE(attestation_cbor.has_value());
    std::optional<device::AttestationObject> attestation_object =
        device::AttestationObject::Parse(*attestation_cbor);
    ASSERT_TRUE(attestation_object.has_value());
    const std::optional<device::AttestedCredentialData>& attested_data =
        attestation_object->authenticator_data().attested_data();
    ASSERT_TRUE(attested_data.has_value());
    ASSERT_TRUE(attested_data->public_key());
    EXPECT_EQ(attested_data->public_key()->algorithm,
              static_cast<int32_t>(algorithm));
  }
}

// Tests that asserting a P-384 passkey produces a valid ECDSA-SHA384 signature.
TEST_F(PasskeyUtilTest, AssertionSucceedsForP384) {
  NSData* client_data_hash = ClientDataHash();
  auto [credential, public_key_spki_der] = TestPasskeyCredentialWithAlgorithm(
      /*key_version=*/0, device::CoseAlgorithmIdentifier::kEs384);

  PasskeyAssertionOutput passkey_assertion_output = PerformPasskeyAssertion(
      credential, client_data_hash, /*allowed_credentials=*/@[],
      TrustedVaultKeys(), /*prf_inputs=*/nil, /*did_complete_uv=*/true);
  ASPasskeyAssertionCredential* assertion_credential =
      passkey_assertion_output.credential;
  ASSERT_NSNE(assertion_credential, nil);

  std::optional<crypto::keypair::PublicKey> public_key =
      crypto::keypair::PublicKey::FromSubjectPublicKeyInfo(public_key_spki_der);
  ASSERT_TRUE(public_key.has_value());
  EXPECT_TRUE(public_key->IsEcP384());

  std::vector<uint8_t> signed_data;
  Append(signed_data, assertion_credential.authenticatorData);
  Append(signed_data, client_data_hash);
  EXPECT_TRUE(crypto::sign::Verify(
      crypto::sign::SignatureKind::ECDSA_SHA384, *public_key, signed_data,
      base::apple::NSDataToSpan(assertion_credential.signature)));
}

// Tests that asserting a P-384 passkey fails when the mirrored P-384 assertion
// kill switch is disabled, while P-256 assertions continue to succeed.
TEST_F(PasskeyUtilTest, AssertionBlockedForP384WhenDisabled) {
  NSUserDefaults* user_defaults = app_group::GetGroupUserDefaults();
  [user_defaults
      setObject:@NO
         forKey:
             AppGroupUserDefaultsCredentialProviderPasskeyP384AssertEnabled()];

  NSData* client_data_hash = ClientDataHash();
  ArchivableCredential* p384_credential =
      TestPasskeyCredentialWithAlgorithm(
          /*key_version=*/0, device::CoseAlgorithmIdentifier::kEs384)
          .first;
  PasskeyAssertionOutput p384_output = PerformPasskeyAssertion(
      p384_credential, client_data_hash, /*allowed_credentials=*/@[],
      TrustedVaultKeys(), /*prf_inputs=*/nil, /*did_complete_uv=*/true);
  EXPECT_NSEQ(p384_output.credential, nil);

  // P-256 assertion must remain unaffected when P-384 assertion is disabled.
  id<Credential> p256_credential = TestPasskeyCredential();
  PasskeyAssertionOutput p256_output = PerformPasskeyAssertion(
      p256_credential, client_data_hash, /*allowed_credentials=*/@[],
      TrustedVaultKeys(), /*prf_inputs=*/nil, /*did_complete_uv=*/true);
  EXPECT_NSNE(p256_output.credential, nil);

  // Re-enabling P-384 assertion allows signing again.
  [user_defaults
      setObject:@YES
         forKey:
             AppGroupUserDefaultsCredentialProviderPasskeyP384AssertEnabled()];
  PasskeyAssertionOutput reenabled_p384_output = PerformPasskeyAssertion(
      p384_credential, client_data_hash, /*allowed_credentials=*/@[],
      TrustedVaultKeys(), /*prf_inputs=*/nil, /*did_complete_uv=*/true);
  EXPECT_NSNE(reenabled_p384_output.credential, nil);
}

// Tests that values passed as the `did_complete_uv` param for
// PerformPasskeyCreation are correctly represented in the authenticator data.
TEST_F(PasskeyUtilTest, PerformPasskeyCreationPropagatesUVBit) {
  id<Credential> credential = TestPasskeyCredential();

  for (bool did_complete_uv : std::vector<bool>{true, false}) {
    PasskeyCreationOutput passkeyCreationOutput = PerformPasskeyCreation(
        ClientDataHash(), credential.rpId, credential.username,
        credential.userId,
        /*gaia=*/nil, TrustedVaultKeys(),
        device::CoseAlgorithmIdentifier::kEs256, /*prf_inputs=*/nil,
        /*did_complete_uv=*/did_complete_uv);

    NSData* attestationObjectData =
        passkeyCreationOutput.credential.attestationObject;
    std::optional<cbor::Value> attestation_cbor =
        cbor::Reader::Read(base::apple::NSDataToSpan(attestationObjectData));
    ASSERT_TRUE(attestation_cbor.has_value());

    std::optional<device::AttestationObject> attestation_object =
        device::AttestationObject::Parse(*attestation_cbor);
    ASSERT_TRUE(attestation_object.has_value());

    const device::AuthenticatorData& auth_data =
        attestation_object->authenticator_data();
    bool uv_flag_value =
        auth_data.flags() &
        static_cast<uint8_t>(
            device::AuthenticatorData::Flag::kTestOfUserVerification);
    EXPECT_EQ(did_complete_uv, uv_flag_value);
  }
}

// Tests assertion succeeds with PRF data.
TEST_F(PasskeyUtilTest, AssertionSucceedsWithPRF) {
  NSData* clientDataHash = ClientDataHash();
  id<Credential> credential = TestPasskeyCredential();

  PasskeyAssertionOutput passkeyAssertionOutput = PerformPasskeyAssertion(
      credential, clientDataHash, /*allowedCredentials=*/nil,
      TrustedVaultKeys(), PRFInputs(),
      /*did_complete_uv=*/true);
  EXPECT_NSNE(passkeyAssertionOutput.credential, nil);
  ASSERT_EQ(passkeyAssertionOutput.prf_outputs.count, 2u);
  EXPECT_EQ(passkeyAssertionOutput.prf_outputs[0].length, 32u);
  EXPECT_EQ(passkeyAssertionOutput.prf_outputs[1].length, 32u);
}

// Tests that creating a passkey works properly with PRF data.
TEST_F(PasskeyUtilTest, CreationSucceedsWithPRF) {
  NSData* clientDataHash = ClientDataHash();
  id<Credential> credential = TestPasskeyCredential();

  PasskeyCreationOutput passkeyCreationOutput = PerformPasskeyCreation(
      clientDataHash, credential.rpId, credential.username, credential.userId,
      /*gaia=*/nil, TrustedVaultKeys(), device::CoseAlgorithmIdentifier::kEs256,
      PRFInputs(),
      /*did_complete_uv=*/true);

  EXPECT_NSEQ(clientDataHash, passkeyCreationOutput.credential.clientDataHash);
  EXPECT_EQ(passkeyCreationOutput.credential.credentialID.length, 16u);
  EXPECT_NSEQ(credential.rpId, passkeyCreationOutput.credential.relyingParty);
  EXPECT_NSNE(passkeyCreationOutput.credential.attestationObject, nil);
  ASSERT_EQ(passkeyCreationOutput.prf_outputs.count, 2u);
  EXPECT_EQ(passkeyCreationOutput.prf_outputs[0].length, 32u);
  EXPECT_EQ(passkeyCreationOutput.prf_outputs[1].length, 32u);
}

// Tests that `ShouldPerformUserVerificationForPreference` gives the expected
// result for a diverse set of arguments.
TEST_F(PasskeyUtilTest,
       ShouldPerformUserVerificationForPreferenceGivesExpectedResults) {
  // Cases where user verification should be performed.
  EXPECT_TRUE(ShouldPerformUserVerificationForPreference(
      ASAuthorizationPublicKeyCredentialUserVerificationPreferenceRequired,
      /*is_biometric_authentication_enabled=*/YES,
      /*is_conditional_create=*/NO));
  EXPECT_TRUE(ShouldPerformUserVerificationForPreference(
      ASAuthorizationPublicKeyCredentialUserVerificationPreferenceRequired,
      /*is_biometric_authentication_enabled=*/NO,
      /*is_conditional_create=*/NO));
  EXPECT_TRUE(ShouldPerformUserVerificationForPreference(
      ASAuthorizationPublicKeyCredentialUserVerificationPreferencePreferred,
      /*is_biometric_authentication_enabled=*/YES,
      /*is_conditional_create=*/NO));
  EXPECT_TRUE(ShouldPerformUserVerificationForPreference(
      @"invalid preference",  // Falls back to "preferred" preference.
      /*is_biometric_authentication_enabled=*/YES,
      /*is_conditional_create=*/NO));

  // Cases where user verification shouldn't be performed.
  EXPECT_FALSE(ShouldPerformUserVerificationForPreference(
      ASAuthorizationPublicKeyCredentialUserVerificationPreferencePreferred,
      /*is_biometric_authentication_enabled=*/NO,
      /*is_conditional_create=*/NO));
  EXPECT_FALSE(ShouldPerformUserVerificationForPreference(
      @"invalid preference",  // Falls back to "preferred" preference.
      /*is_biometric_authentication_enabled=*/NO,
      /*is_conditional_create=*/NO));
  EXPECT_FALSE(ShouldPerformUserVerificationForPreference(
      ASAuthorizationPublicKeyCredentialUserVerificationPreferenceDiscouraged,
      /*is_biometric_authentication_enabled=*/YES,
      /*is_conditional_create=*/NO));
  EXPECT_FALSE(ShouldPerformUserVerificationForPreference(
      ASAuthorizationPublicKeyCredentialUserVerificationPreferenceDiscouraged,
      /*is_biometric_authentication_enabled=*/NO,
      /*is_conditional_create=*/NO));

  // Cases where user verification would usually be performed, but not for
  // conditional creation.
  EXPECT_FALSE(ShouldPerformUserVerificationForPreference(
      ASAuthorizationPublicKeyCredentialUserVerificationPreferenceRequired,
      /*is_biometric_authentication_enabled=*/YES,
      /*is_conditional_create=*/YES));
  EXPECT_FALSE(ShouldPerformUserVerificationForPreference(
      ASAuthorizationPublicKeyCredentialUserVerificationPreferenceRequired,
      /*is_biometric_authentication_enabled=*/NO,
      /*is_conditional_create=*/YES));
  EXPECT_FALSE(ShouldPerformUserVerificationForPreference(
      ASAuthorizationPublicKeyCredentialUserVerificationPreferencePreferred,
      /*is_biometric_authentication_enabled=*/YES,
      /*is_conditional_create=*/YES));
  EXPECT_FALSE(ShouldPerformUserVerificationForPreference(
      @"invalid preference",  // Falls back to "preferred" preference.
      /*is_biometric_authentication_enabled=*/YES,
      /*is_conditional_create=*/YES));
}

// Tests that the 'setLargeBlobIsSupported' setter works to mark Large Blob
// support in iOS 18.0+.
TEST_F(PasskeyUtilTest, LargeBlobRegistrationIsSupportedWorks) {
  NSData* clientDataHash = ClientDataHash();
  id<Credential> seed = TestPasskeyCredential();

  PasskeyCreationOutput passkeyCreationOutput = PerformPasskeyCreation(
      clientDataHash, seed.rpId, seed.username, seed.userId,
      /*gaia=*/nil, TrustedVaultKeys(), device::CoseAlgorithmIdentifier::kEs256,
      /*prf_inputs=*/nil,
      /*did_complete_uv=*/true);
  ASSERT_NSNE(passkeyCreationOutput.credential, nil);
  // By default there should be no Large Blob support marked.
  ASPasskeyRegistrationCredentialExtensionOutput* ext0 =
      passkeyCreationOutput.credential.extensionOutput;
  if ([ext0 respondsToSelector:@selector(largeBlobRegistrationOutput)]) {
    EXPECT_TRUE([ext0 largeBlobRegistrationOutput] == nil ||
                ![[ext0 largeBlobRegistrationOutput] isSupported]);
  }
  // Mark support and verify it propagates into the extension output.
  [passkeyCreationOutput.credential setLargeBlobIsSupported];
  ASPasskeyRegistrationCredentialExtensionOutput* ext =
      passkeyCreationOutput.credential.extensionOutput;
  ASSERT_NSNE(ext, nil);
  ASAuthorizationPublicKeyCredentialLargeBlobRegistrationOutput*
      large_blob_output = [ext largeBlobRegistrationOutput];
  ASSERT_NSNE(large_blob_output, nil);
  EXPECT_TRUE([large_blob_output isSupported]);
}

// Tests that `PerformPasskeyAssertion` selects the matching
// `trustedVaultKeyVersion` when multiple trusted vault keys are provided.
TEST_F(PasskeyUtilTest, AssertionSucceedsWithMatchingKeyVersion) {
  id<Credential> credential = TestPasskeyCredential(/*key_version=*/2);
  ASSERT_NSEQ(credential.trustedVaultKeyVersion, @2);

  std::vector<trusted_vault::TrustedVaultKeyAndVersion> keys = {
      trusted_vault::TrustedVaultKeyAndVersion(WrongTrustedVaultKey(),
                                               /*version=*/1),
      trusted_vault::TrustedVaultKeyAndVersion(TrustedVaultKeys()[0].key,
                                               /*version=*/2),
      trusted_vault::TrustedVaultKeyAndVersion(WrongTrustedVaultKey(),
                                               /*version=*/3),
  };

  PasskeyAssertionOutput passkey_assertion_output = PerformPasskeyAssertion(
      credential, ClientDataHash(), /*allowed_credentials=*/@[],
      std::move(keys), /*prf_inputs=*/nil, /*did_complete_uv=*/true);
  EXPECT_TRUE(passkey_assertion_output.credential);
}

// Tests that `PerformPasskeyAssertion` does not trial-decrypt keys with
// mismatched versions when `trustedVaultKeyVersion` is present.
TEST_F(PasskeyUtilTest, AssertionFailsWithMismatchedKeyVersion) {
  id<Credential> credential = TestPasskeyCredential(/*key_version=*/2);

  std::vector<trusted_vault::TrustedVaultKeyAndVersion> keys = {
      trusted_vault::TrustedVaultKeyAndVersion(TrustedVaultKeys()[0].key,
                                               /*version=*/1),
      trusted_vault::TrustedVaultKeyAndVersion(WrongTrustedVaultKey(),
                                               /*version=*/2),
  };

  PasskeyAssertionOutput passkey_assertion_output = PerformPasskeyAssertion(
      credential, ClientDataHash(), /*allowed_credentials=*/@[],
      std::move(keys), /*prf_inputs=*/nil, /*did_complete_uv=*/true);
  EXPECT_FALSE(passkey_assertion_output.credential);
}

// Tests that `PerformPasskeyAssertion` falls back to trial decryption across
// multiple keys when `trustedVaultKeyVersion` is `nil`.
TEST_F(PasskeyUtilTest, AssertionFallsBackWhenKeyVersionUnset) {
  id<Credential> credential =
      TestPasskeyCredential(/*key_version=*/std::nullopt);
  ASSERT_FALSE(credential.trustedVaultKeyVersion);

  std::vector<trusted_vault::TrustedVaultKeyAndVersion> keys = {
      trusted_vault::TrustedVaultKeyAndVersion(TrustedVaultKeys()[0].key,
                                               /*version=*/1),
      trusted_vault::TrustedVaultKeyAndVersion(WrongTrustedVaultKey(),
                                               /*version=*/2),
  };

  PasskeyAssertionOutput passkey_assertion_output = PerformPasskeyAssertion(
      credential, ClientDataHash(), /*allowed_credentials=*/@[],
      std::move(keys), /*prf_inputs=*/nil, /*did_complete_uv=*/true);
  EXPECT_TRUE(passkey_assertion_output.credential);
}

}  // namespace credential_provider_extension
