// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/credential_provider_extension/passkey_request_details.h"

#import <AuthenticationServices/AuthenticationServices.h>

#import <cstdint>
#import <optional>
#import <vector>

#import "base/apple/foundation_util.h"
#import "base/numerics/safe_conversions.h"
#import "base/time/time.h"
#import "components/cbor/reader.h"
#import "components/cbor/values.h"
#import "components/trusted_vault/trusted_vault_key_and_version.h"
#import "device/fido/attestation_object.h"
#import "device/fido/attested_credential_data.h"
#import "device/fido/authenticator_data.h"
#import "device/fido/public/fido_constants.h"
#import "device/fido/public_key.h"
#import "ios/chrome/common/app_group/app_group_constants.h"
#import "ios/chrome/common/credential_provider/archivable_credential.h"
#import "ios/chrome/common/credential_provider/archivable_credential_test_util.h"
#import "ios/chrome/common/credential_provider/constants.h"
#import "ios/chrome/credential_provider_extension/passkey_request_details+Testing.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"

namespace {

NSString* const url1 = @"http://www.example.com";
NSString* const url2 = @"http://www.example2.com";
NSString* const url3 = @"http://www.example3.com";

NSString* const domain1 = @"example.com";
NSString* const domain2 = @"example2.com";
NSString* const domain3 = @"example3.com";

NSString* const user1 = @"user1";
NSString* const user2 = @"user2";
NSString* const user3 = @"user3";

ArchivableCredential* TestPasswordCredential(NSString* username,
                                             NSString* url,
                                             NSString* domain,
                                             int64_t lastUsedTime) {
  return [[ArchivableCredential alloc] initWithFavicon:nil
                                                  gaia:nil
                                              password:@"qwerty123"
                                                  rank:1
                                      recordIdentifier:@"recordIdentifier"
                                     serviceIdentifier:url
                                           serviceName:url
                              registryControlledDomain:domain
                                              username:username
                                                  note:@"note"
                                          lastUsedTime:lastUsedTime];
}

}  // namespace

namespace credential_provider_extension {

class PasskeyRequestDetailsTest : public PlatformTest {
 public:
  void SetUp() override;
  void TearDown() override;
};

void PasskeyRequestDetailsTest::SetUp() {}

void PasskeyRequestDetailsTest::TearDown() {
  NSUserDefaults* defaults = app_group::GetGroupUserDefaults();
  [defaults removeObjectForKey:
                AppGroupUserDefaultsCredentialProviderNewCredentials()];
  [defaults
      removeObjectForKey:
          AppGroupUserDefaultsCredentialProviderPasskeyP384CreateEnabled()];
  [defaults
      removeObjectForKey:
          AppGroupUserDefaultsCredentialProviderPasskeyP384AssertEnabled()];
}

// Tests that the allowed credentials list works as expected.
TEST_F(PasskeyRequestDetailsTest, MatchingPassword) {
  int64_t recentTime =
      base::Time::Now().ToDeltaSinceWindowsEpoch().InMicroseconds();

  id<Credential> credential1 =
      TestPasswordCredential(user1, url1, domain1, recentTime);
  id<Credential> credential2 =
      TestPasswordCredential(user2, url2, domain2, recentTime);
  id<Credential> credential3 =
      TestPasswordCredential(user1, url2, domain2, recentTime);
  id<Credential> credential4 = TestPasskeyCredential(
      TestPasskeyCredentialOverrides{.username = user3, .rp_id = url1});
  NSArray<id<Credential>>* credentials =
      @[ credential1, credential2, credential3, credential4 ];

  // Matching credential 1.
  PasskeyRequestDetails* details =
      [[PasskeyRequestDetails alloc] initWithURL:@"www.example.com"
                                        username:user1
                             excludedCredentials:nil];
  EXPECT_TRUE([details hasMatchingPassword:credentials]);

  // Matching credential 2.
  details = [[PasskeyRequestDetails alloc] initWithURL:@"www.abc.example2.com"
                                              username:user2
                                   excludedCredentials:nil];
  EXPECT_TRUE([details hasMatchingPassword:credentials]);

  // Private Registry boundary and hijack checks.
  id<Credential> credentialRailway = TestPasswordCredential(
      user1, @"https://railway.app/", @"railway.app", recentTime);
  NSArray<id<Credential>>* credentialsWithRailway =
      [credentials arrayByAddingObject:credentialRailway];

  // Standard subdomain should match.
  details = [[PasskeyRequestDetails alloc] initWithURL:@"www.login.railway.app"
                                              username:user1
                                   excludedCredentials:nil];
  EXPECT_TRUE([details hasMatchingPassword:credentialsWithRailway]);

  // Rogue subdomain crossing private suffix boundary should NOT match!
  details =
      [[PasskeyRequestDetails alloc] initWithURL:@"attacker.up.railway.app"
                                        username:user1
                             excludedCredentials:nil];
  EXPECT_FALSE([details hasMatchingPassword:credentialsWithRailway]);

  // False suffix match should NOT match!
  details = [[PasskeyRequestDetails alloc] initWithURL:@"evil-railway.app"
                                              username:user1
                                   excludedCredentials:nil];
  EXPECT_FALSE([details hasMatchingPassword:credentialsWithRailway]);

  // Empty credentials list.
  EXPECT_FALSE([details hasMatchingPassword:@[]]);

  // Matching no credential.
  details = [[PasskeyRequestDetails alloc] initWithURL:@"www.example23.com"
                                              username:user2
                                   excludedCredentials:nil];
  EXPECT_FALSE([details hasMatchingPassword:credentials]);

  // Matching passkey credential.
  details = [[PasskeyRequestDetails alloc] initWithURL:url1
                                              username:user3
                                   excludedCredentials:nil];
  EXPECT_FALSE([details hasMatchingPassword:credentials]);
}

// Tests that the excluded credentials list works as expected.
TEST_F(PasskeyRequestDetailsTest, ExcludedPasskey) {
  id<Credential> credential1 =
      TestPasswordCredential(user1, url1, domain1, /*lastUsedTime=*/0);
  id<Credential> credential2 =
      TestPasskeyCredential(TestPasskeyCredentialOverrides{
          .username = user2,
          .credential_id = TestDataFromString("credentialId2"),
          .rp_id = url2,
      });
  id<Credential> credential3 =
      TestPasskeyCredential(TestPasskeyCredentialOverrides{
          .username = user3,
          .credential_id = TestDataFromString("credentialId3"),
          .rp_id = url3,
      });
  id<Credential> hidden_passkey =
      TestPasskeyCredential(TestPasskeyCredentialOverrides{
          .username = user2,
          .credential_id = TestDataFromString("hiddenCredentialId"),
          .rp_id = url2,
          .hidden = YES,
      });
  NSData* id2 = credential2.credentialId;
  NSData* id3 = credential3.credentialId;
  NSData* hidden_id = hidden_passkey.credentialId;
  NSArray<id<Credential>>* credentials =
      @[ credential1, credential2, credential3, hidden_passkey ];

  // Matching password credential.
  PasskeyRequestDetails* details =
      [[PasskeyRequestDetails alloc] initWithURL:url1
                                        username:user1
                             excludedCredentials:@[ id2, id3 ]];
  EXPECT_FALSE([details hasExcludedPasskey:credentials]);

  // Matching url for credential 2.
  details = [[PasskeyRequestDetails alloc] initWithURL:url2
                                              username:user1
                                   excludedCredentials:@[ id2 ]];
  EXPECT_TRUE([details hasExcludedPasskey:credentials]);

  // Matching url for credential 3.
  details = [[PasskeyRequestDetails alloc] initWithURL:url3
                                              username:user1
                                   excludedCredentials:@[ id3 ]];
  EXPECT_TRUE([details hasExcludedPasskey:credentials]);

  // Hidden passkey matching `excludedCredentials` should be ignored.
  details = [[PasskeyRequestDetails alloc] initWithURL:url2
                                              username:user2
                                   excludedCredentials:@[ hidden_id ]];
  EXPECT_FALSE([details hasExcludedPasskey:credentials]);

  // Empty credentials list.
  EXPECT_FALSE([details hasExcludedPasskey:@[]]);

  // Matching no credential.
  details = [[PasskeyRequestDetails alloc] initWithURL:url1
                                              username:user3
                                   excludedCredentials:@[ id2, id3 ]];
  EXPECT_FALSE([details hasExcludedPasskey:credentials]);
}

TEST_F(PasskeyRequestDetailsTest, LargeBlobHelperDetectsRequest) {
  NSUserDefaults* defaults = app_group::GetGroupUserDefaults();
  [defaults
      setBool:YES
       forKey:AppGroupUserDefaultsCredentialProviderPasskeyLargeBlobEnabled()];
  [defaults synchronize];

  // Large Blob required.
  id mockInputRequired =
      OCMClassMock([ASPasskeyRegistrationCredentialExtensionInput class]);
  id mockLargeBlobRequired = OCMClassMock(
      [ASAuthorizationPublicKeyCredentialLargeBlobRegistrationInput class]);
  OCMStub([mockLargeBlobRequired supportRequirement])
      .andReturn(
          ASAuthorizationPublicKeyCredentialLargeBlobSupportRequirementRequired);
  OCMStub([mockInputRequired largeBlob]).andReturn(mockLargeBlobRequired);
  EXPECT_TRUE([PasskeyRequestDetails
      isLargeBlobSupportRequestedFromRegistrationInput:mockInputRequired]);

  // Large Blob preferred.
  id mockInputPreferred =
      OCMClassMock([ASPasskeyRegistrationCredentialExtensionInput class]);
  id mockLargeBlobPreferred = OCMClassMock(
      [ASAuthorizationPublicKeyCredentialLargeBlobRegistrationInput class]);
  OCMStub([mockLargeBlobPreferred supportRequirement])
      .andReturn(
          ASAuthorizationPublicKeyCredentialLargeBlobSupportRequirementPreferred);
  OCMStub([mockInputPreferred largeBlob]).andReturn(mockLargeBlobPreferred);
  EXPECT_TRUE([PasskeyRequestDetails
      isLargeBlobSupportRequestedFromRegistrationInput:mockInputPreferred]);

  // Large Blob preference none.
  id mockInputNil =
      OCMClassMock([ASPasskeyRegistrationCredentialExtensionInput class]);
  OCMStub([mockInputNil largeBlob]).andReturn(nil);
  EXPECT_FALSE([PasskeyRequestDetails
      isLargeBlobSupportRequestedFromRegistrationInput:mockInputNil]);

  // Clean up flag.
  [defaults
      removeObjectForKey:
          AppGroupUserDefaultsCredentialProviderPasskeyLargeBlobEnabled()];
}

// Tests that the 5-minute time constraint works as expected for passwords.
TEST_F(PasskeyRequestDetailsTest, MatchingPasswordTimeConstraints) {
  base::Time now = base::Time::Now();

  int64_t validTime = now.ToDeltaSinceWindowsEpoch().InMicroseconds();
  int64_t expiredTime =
      (now - base::Minutes(6)).ToDeltaSinceWindowsEpoch().InMicroseconds();

  id<Credential> validCred =
      TestPasswordCredential(user1, url1, domain1, validTime);
  id<Credential> expiredCred =
      TestPasswordCredential(user2, url2, domain2, expiredTime);
  id<Credential> neverUsedCred =
      TestPasswordCredential(user3, url3, domain3, /*lastUsedTime=*/0);

  // Recent credential should match.
  PasskeyRequestDetails* detailsValid =
      [[PasskeyRequestDetails alloc] initWithURL:domain1
                                        username:user1
                             excludedCredentials:nil];
  EXPECT_TRUE([detailsValid hasMatchingPassword:@[ validCred ]]);

  // Expired credential should not match.
  PasskeyRequestDetails* detailsExpired =
      [[PasskeyRequestDetails alloc] initWithURL:domain2
                                        username:user2
                             excludedCredentials:nil];
  EXPECT_FALSE([detailsExpired hasMatchingPassword:@[ expiredCred ]]);

  // Never used credential should not match.
  PasskeyRequestDetails* detailsNeverUsed =
      [[PasskeyRequestDetails alloc] initWithURL:domain3
                                        username:user3
                             excludedCredentials:nil];
  EXPECT_FALSE([detailsNeverUsed hasMatchingPassword:@[ neverUsedCred ]]);
}

// Tests that `PasskeyRequestDetails` selects the first supported algorithm in
// relying-party preference order and creates a matching passkey, gating ES384
// behind `AppGroupUserDefaultsCredentialProviderPasskeyP384CreateEnabled()` and
// rejecting unsupported or out-of-range values.
TEST_F(PasskeyRequestDetailsTest, SelectsFirstSupportedAlgorithm) {
  constexpr NSInteger kEs256 =
      base::strict_cast<NSInteger>(device::CoseAlgorithmIdentifier::kEs256);
  constexpr NSInteger kEs384 =
      base::strict_cast<NSInteger>(device::CoseAlgorithmIdentifier::kEs384);
  constexpr NSInteger kRs256 =
      base::strict_cast<NSInteger>(device::CoseAlgorithmIdentifier::kRs256);

  ASPasskeyCredentialIdentity* identity = [ASPasskeyCredentialIdentity
      identityWithRelyingPartyIdentifier:domain1
                                userName:user1
                            credentialID:TestDataFromString("credentialId")
                              userHandle:TestDataFromString("userHandle")
                        recordIdentifier:@"recordIdentifier"];
  NSData* client_data_hash =
      TestDataFromString("01234567890123456789012345678901");
  std::vector<trusted_vault::TrustedVaultKeyAndVersion> trusted_vault_keys = {
      trusted_vault::TrustedVaultKeyAndVersion(std::vector<uint8_t>(32u, 1),
                                               /*version=*/1)};

  auto create_and_extract_algorithm =
      [&](NSArray<NSNumber*>* algorithms) -> std::optional<int32_t> {
    ASPasskeyCredentialRequest* request = [ASPasskeyCredentialRequest
        requestWithCredentialIdentity:identity
                       clientDataHash:client_data_hash
           userVerificationPreference:
               ASAuthorizationPublicKeyCredentialUserVerificationPreferenceDiscouraged
                  supportedAlgorithms:algorithms];
    PasskeyRequestDetails* details =
        [[PasskeyRequestDetails alloc] initWithRequest:request
                      isBiometricAuthenticationEnabled:NO
                                   isConditionalCreate:NO];
    if (!details.algorithmIsSupported) {
      return std::nullopt;
    }
    ASPasskeyRegistrationCredential* credential =
        [details createPasskeyForGaia:nil
                       trustedVaultKeys:trusted_vault_keys
            didCompleteUserVerification:NO];
    NSData* attestation_object = credential.attestationObject;
    if (!attestation_object) {
      ADD_FAILURE() << "Expected non-nil attestationObject";
      return std::nullopt;
    }
    std::optional<cbor::Value> cbor =
        cbor::Reader::Read(base::apple::NSDataToSpan(attestation_object));
    if (!cbor) {
      ADD_FAILURE() << "Failed to decode attestationObject CBOR";
      return std::nullopt;
    }
    std::optional<device::AttestationObject> attestation =
        device::AttestationObject::Parse(*cbor);
    if (!attestation || !attestation->authenticator_data().attested_data() ||
        !attestation->authenticator_data().attested_data()->public_key()) {
      ADD_FAILURE() << "Failed to parse AttestationObject public key";
      return std::nullopt;
    }
    return attestation->authenticator_data()
        .attested_data()
        ->public_key()
        ->algorithm;
  };

  NSUserDefaults* defaults = app_group::GetGroupUserDefaults();

  // With P-384 disabled (default).
  [defaults
      removeObjectForKey:
          AppGroupUserDefaultsCredentialProviderPasskeyP384CreateEnabled()];
  EXPECT_EQ(create_and_extract_algorithm(@[ @(kEs256) ]), kEs256);
  EXPECT_EQ(create_and_extract_algorithm(@[ @(kEs384) ]), std::nullopt);
  EXPECT_EQ(create_and_extract_algorithm(@[ @(kEs384), @(kEs256) ]), kEs256);
  EXPECT_EQ(create_and_extract_algorithm(@[ @(kRs256), @(kEs256) ]), kEs256);
  EXPECT_EQ(create_and_extract_algorithm(@[ @(kRs256) ]), std::nullopt);
  EXPECT_EQ(create_and_extract_algorithm(@[]), std::nullopt);
  // Out-of-int32_t-range value that would truncate to -7 must be rejected.
  constexpr int64_t kOutOfRangeEs256 = (int64_t{1} << 32) - 7;
  EXPECT_EQ(create_and_extract_algorithm(@[ @(kOutOfRangeEs256) ]),
            std::nullopt);

  // With P-384 enabled, select the first supported algorithm in RP preference
  // order.
  [defaults
      setBool:YES
       forKey:AppGroupUserDefaultsCredentialProviderPasskeyP384CreateEnabled()];
  EXPECT_EQ(create_and_extract_algorithm(@[ @(kEs256) ]), kEs256);
  EXPECT_EQ(create_and_extract_algorithm(@[ @(kEs384) ]), kEs384);
  EXPECT_EQ(create_and_extract_algorithm(@[ @(kEs384), @(kEs256) ]), kEs384);
  EXPECT_EQ(create_and_extract_algorithm(@[ @(kEs256), @(kEs384) ]), kEs256);
  EXPECT_EQ(create_and_extract_algorithm(@[ @(kRs256), @(kEs384) ]), kEs384);
  EXPECT_EQ(create_and_extract_algorithm(@[ @(kRs256) ]), std::nullopt);
  // Out-of-int32_t-range value that would truncate to -35 must be rejected.
  constexpr int64_t kOutOfRangeEs384 = (int64_t{1} << 32) - 35;
  EXPECT_EQ(create_and_extract_algorithm(@[ @(kOutOfRangeEs384) ]),
            std::nullopt);

  // With P-384 creation enabled but the P-384 assertion kill switch disabled,
  // ES384 creation must also be rejected.
  [defaults
      setBool:NO
       forKey:AppGroupUserDefaultsCredentialProviderPasskeyP384AssertEnabled()];
  EXPECT_EQ(create_and_extract_algorithm(@[ @(kEs384) ]), std::nullopt);
  EXPECT_EQ(create_and_extract_algorithm(@[ @(kEs384), @(kEs256) ]), kEs256);
}

}  // namespace credential_provider_extension
