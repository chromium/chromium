// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/common/credential_provider/passkey_keychain_provider_bridge.h"

#import <Foundation/Foundation.h>

#import <memory>
#import <optional>
#import <utility>
#import <vector>

#import "base/check.h"
#import "base/functional/callback.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/gtest_util.h"
#import "base/test/scoped_feature_list.h"
#import "components/sync/protocol/webauthn_credential_specifics.pb.h"
#import "components/trusted_vault/trusted_vault_key_and_version.h"
#import "components/webauthn/core/browser/device_authorization/device_authorization_features.h"
#import "components/webauthn/core/browser/device_authorization/proto/device_authorization_key.pb.h"
#import "components/webauthn/core/browser/passkey_model.h"
#import "components/webauthn/core/browser/passkey_model_utils.h"
#import "components/webauthn/ios/passkey_types.h"
#import "device/fido/public/fido_constants.h"
#import "ios/chrome/common/credential_provider/archivable_credential+passkey.h"
#import "ios/chrome/common/credential_provider/archivable_credential.h"
#import "ios/chrome/common/credential_provider/archivable_credential_test_util.h"
#import "ios/chrome/common/credential_provider/test/fake_passkey_keychain_provider.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

// Fake `PasskeyKeychainProviderBridgeDelegate` for testing key fetches and
// reauthentication flows without UI.
@interface FakePasskeyKeychainProviderBridgeDelegate
    : NSObject <PasskeyKeychainProviderBridgeDelegate>

@property(nonatomic, assign) BOOL userVerificationResult;
@property(nonatomic, readonly) BOOL userVerificationCalled;
@property(nonatomic, readonly) BOOL providerDidCompleteReauthenticationCalled;
@property(nonatomic, readonly) NSArray<NSNumber*>* welcomeScreenPurposes;

@end

@implementation FakePasskeyKeychainProviderBridgeDelegate {
  NSMutableArray<NSNumber*>* _welcomeScreenPurposes;
}

- (instancetype)init {
  self = [super init];
  if (self) {
    _userVerificationResult = YES;
    _welcomeScreenPurposes = [NSMutableArray array];
  }
  return self;
}

- (NSArray<NSNumber*>*)welcomeScreenPurposes {
  return [_welcomeScreenPurposes copy];
}

#pragma mark - PasskeyKeychainProviderBridgeDelegate

- (void)performUserVerificationIfNeeded:
    (UserVerificationCompletionBlock)completion {
  _userVerificationCalled = YES;
  completion(self.userVerificationResult);
}

- (void)showWelcomeScreenWithPurpose:
            (webauthn::PasskeyWelcomeScreenPurpose)purpose
                          completion:
                              (webauthn::PasskeyWelcomeScreenAction)completion {
  [_welcomeScreenPurposes addObject:@(static_cast<int>(purpose))];
  completion(/*navigationController=*/nil);
}

- (void)providerDidCompleteReauthentication {
  _providerDidCompleteReauthenticationCalled = YES;
}

@end

namespace {

NSString* const kTestGaiaId = @"gaia_id";
NSString* const kTestErrorDomain = @"TestErrorDomain";
constexpr int32_t kDeviceAuthorizationKeyVersion = 1;
constexpr char kDeviceAuthorizationKey[] = "device_authorization_key_0123456";

trusted_vault::TrustedVaultKeyAndVersion GetValidTrustedVaultKey(
    int version = 1) {
  return trusted_vault::TrustedVaultKeyAndVersion(std::vector<uint8_t>(32, 7),
                                                  version);
}

trusted_vault::TrustedVaultKeyAndVersion GetWrongTrustedVaultKey(
    int version = 1) {
  return trusted_vault::TrustedVaultKeyAndVersion(std::vector<uint8_t>(32, 9),
                                                  version);
}

// Returns a passkey `ArchivableCredential` encrypted with `trusted_vault_key`.
ArchivableCredential* TestEncryptedPasskeyCredential(
    const trusted_vault::TrustedVaultKeyAndVersion& trusted_vault_key) {
  std::vector<uint8_t> user_id(kDefaultUserId.begin(), kDefaultUserId.end());
  webauthn::PasskeyModel::UserEntity user_entity(
      user_id, base::SysNSStringToUTF8(kDefaultUsername),
      base::SysNSStringToUTF8(kDefaultUserDisplayName));
  auto generated_passkey =
      webauthn::passkey_model_utils::GeneratePasskeyAndEncryptSecrets(
          base::SysNSStringToUTF8(kDefaultRpId), user_entity, trusted_vault_key,
          /*device_authorization_key=*/std::nullopt,
          /*extension_input_data=*/{}, /*extension_output_data=*/nullptr,
          device::CoseAlgorithmIdentifier::kEs256);
  return [[ArchivableCredential alloc] initWithFavicon:kDefaultFavicon
                                                  gaia:kTestGaiaId
                                               passkey:generated_passkey.first];
}

// Returns a `security_domain_encrypted` passkey `ArchivableCredential`
// encrypted with `GetValidTrustedVaultKey()`.
ArchivableCredential* CreateSecurityDomainEncryptedCredential(
    std::optional<int32_t> trusted_vault_key_version = std::nullopt) {
  base::test::ScopedFeatureList feature_list{
      webauthn::features::kDeviceAuthorizationPasskeyEncryption};
  webauthn::DeviceAuthorizationKey da_key;
  da_key.set_version(kDeviceAuthorizationKeyVersion);
  da_key.set_key(kDeviceAuthorizationKey);
  sync_pb::WebauthnCredentialSpecifics_Encrypted secrets;
  secrets.set_private_key("testprivatekey");
  sync_pb::WebauthnCredentialSpecifics passkey;
  CHECK(webauthn::passkey_model_utils::EncryptWebauthnCredentialSpecificsData(
      GetValidTrustedVaultKey().key, da_key, secrets, &passkey));
  NSNumber* key_version =
      trusted_vault_key_version ? @(*trusted_vault_key_version) : nil;
  return TestPasskeyCredential(TestPasskeyCredentialOverrides{
      .security_domain_encrypted =
          TestDataFromString(passkey.security_domain_encrypted()),
      .device_auth_key_version = kDeviceAuthorizationKeyVersion,
      .trusted_vault_key_version = key_version,
  });
}

// Test fixture for `PasskeyKeychainProviderBridge` keeping the bridge and fake
// delegate alive across each test under ARC.
class PasskeyKeychainProviderBridgeTest : public PlatformTest {
 protected:
  // Creates `bridge_` backed by a default `FakePasskeyKeychainProvider`.
  FakePasskeyKeychainProvider* CreateBridge() {
    return CreateBridge(/*fetch_keys_result=*/{},
                        /*reauthenticate_result=*/{});
  }

  // Creates `bridge_` backed by a `FakePasskeyKeychainProvider` initialized
  // with `fetch_keys_result` and `reauthenticate_result`, sets `delegate_`, and
  // returns the unowned provider pointer.
  FakePasskeyKeychainProvider* CreateBridge(
      std::vector<trusted_vault::TrustedVaultKeyAndVersion> fetch_keys_result,
      std::vector<trusted_vault::TrustedVaultKeyAndVersion>
          reauthenticate_result) {
    auto fake_provider = std::make_unique<FakePasskeyKeychainProvider>(
        std::move(fetch_keys_result));
    fake_provider->SetReauthenticateResult(std::move(reauthenticate_result));
    FakePasskeyKeychainProvider* provider_ptr = fake_provider.get();
    delegate_ = [[FakePasskeyKeychainProviderBridgeDelegate alloc] init];
    bridge_ = [[PasskeyKeychainProviderBridge alloc]
        initWithPasskeyKeychainProvider:std::move(fake_provider)];
    bridge_.delegate = delegate_;
    return provider_ptr;
  }

  // Fetches trusted vault keys for decryption of `credential` via `bridge_`.
  std::vector<trusted_vault::TrustedVaultKeyAndVersion> FetchDecryptKeys(
      id<Credential> credential) {
    __block bool completion_called = false;
    __block std::vector<trusted_vault::TrustedVaultKeyAndVersion> fetched_keys;
    [bridge_
        fetchTrustedVaultKeysForGaia:kTestGaiaId
                          credential:credential
                             purpose:webauthn::ReauthenticatePurpose::kDecrypt
                             allowUI:YES
                          completion:^(
                              std::vector<
                                  trusted_vault::TrustedVaultKeyAndVersion>
                                  trusted_vault_keys,
                              NSError* error) {
                            completion_called = true;
                            EXPECT_FALSE(error);
                            fetched_keys = std::move(trusted_vault_keys);
                          }];
    EXPECT_TRUE(completion_called);
    return fetched_keys;
  }

  // Declared before `bridge_` so `bridge_` (which holds a `weak` reference to
  // `delegate_`) is destroyed first on teardown. Storing both as fixture
  // members prevents ARC from shrinking their lifetimes before assertions on
  // `delegate_` or unowned `FakePasskeyKeychainProvider*` pointers complete.
  FakePasskeyKeychainProviderBridgeDelegate* delegate_ = nil;
  PasskeyKeychainProviderBridge* bridge_ = nil;
};
// Tests that `fetchTrustedVaultKeysForGaia:` forwards keys returned in
// ascending version order by `FetchKeys()`.
TEST_F(PasskeyKeychainProviderBridgeTest, FetchKeysReturnsAscendingKeys) {
  std::vector<trusted_vault::TrustedVaultKeyAndVersion> expected_keys = {
      trusted_vault::TrustedVaultKeyAndVersion({1, 2, 3}, /*version=*/2),
      trusted_vault::TrustedVaultKeyAndVersion({4, 5, 6}, /*version=*/5),
  };
  CreateBridge(expected_keys, {});

  __block bool completion_called = false;
  __block std::vector<trusted_vault::TrustedVaultKeyAndVersion> fetched_keys;
  [bridge_
      fetchTrustedVaultKeysForGaia:kTestGaiaId
                        credential:nil
                           purpose:webauthn::ReauthenticatePurpose::kEncrypt
                           allowUI:NO
                        completion:^(
                            std::vector<
                                trusted_vault::TrustedVaultKeyAndVersion>
                                trusted_vault_keys,
                            NSError* error) {
                          completion_called = true;
                          EXPECT_FALSE(error);
                          fetched_keys = std::move(trusted_vault_keys);
                        }];

  EXPECT_TRUE(completion_called);
  EXPECT_EQ(fetched_keys, expected_keys);
}

// Tests that `fetchTrustedVaultKeysForGaia:` triggers a `CHECK` crash if
// `FetchKeys()` returns keys that are not sorted by ascending version.
TEST_F(PasskeyKeychainProviderBridgeTest, FetchKeysUnorderedCrashes) {
  std::vector<trusted_vault::TrustedVaultKeyAndVersion> unsorted_keys = {
      trusted_vault::TrustedVaultKeyAndVersion({4, 5, 6}, /*version=*/5),
      trusted_vault::TrustedVaultKeyAndVersion({1, 2, 3}, /*version=*/2),
  };
  CreateBridge(std::move(unsorted_keys), {});

  FetchTrustedVaultKeysCompletionBlock noop_completion =
      ^(std::vector<trusted_vault::TrustedVaultKeyAndVersion>, NSError*) {
      };
  EXPECT_CHECK_DEATH([bridge_
      fetchTrustedVaultKeysForGaia:kTestGaiaId
                        credential:nil
                           purpose:webauthn::ReauthenticatePurpose::kEncrypt
                           allowUI:NO
                        completion:noop_completion]);
}

// Tests that `fetchTrustedVaultKeysForGaia:` forwards keys returned in
// ascending version order by `Reauthenticate()`.
TEST_F(PasskeyKeychainProviderBridgeTest, ReauthenticateReturnsAscendingKeys) {
  std::vector<trusted_vault::TrustedVaultKeyAndVersion> expected_keys = {
      trusted_vault::TrustedVaultKeyAndVersion({1, 2, 3}, /*version=*/2),
      trusted_vault::TrustedVaultKeyAndVersion({4, 5, 6}, /*version=*/5),
  };
  CreateBridge({}, expected_keys);

  __block bool completion_called = false;
  __block std::vector<trusted_vault::TrustedVaultKeyAndVersion> fetched_keys;
  [bridge_
      fetchTrustedVaultKeysForGaia:kTestGaiaId
                        credential:nil
                           purpose:webauthn::ReauthenticatePurpose::kDecrypt
                           allowUI:YES
                        completion:^(
                            std::vector<
                                trusted_vault::TrustedVaultKeyAndVersion>
                                trusted_vault_keys,
                            NSError* error) {
                          completion_called = true;
                          EXPECT_FALSE(error);
                          fetched_keys = std::move(trusted_vault_keys);
                        }];

  EXPECT_TRUE(delegate_.providerDidCompleteReauthenticationCalled);
  EXPECT_TRUE(completion_called);
  EXPECT_EQ(fetched_keys, expected_keys);
}

// Tests that `fetchTrustedVaultKeysForGaia:` triggers a `CHECK` crash if
// `Reauthenticate()` returns keys that are not sorted by ascending version.
TEST_F(PasskeyKeychainProviderBridgeTest, ReauthenticateUnorderedCrashes) {
  std::vector<trusted_vault::TrustedVaultKeyAndVersion> unsorted_keys = {
      trusted_vault::TrustedVaultKeyAndVersion({4, 5, 6}, /*version=*/5),
      trusted_vault::TrustedVaultKeyAndVersion({1, 2, 3}, /*version=*/2),
  };
  CreateBridge({}, std::move(unsorted_keys));

  FetchTrustedVaultKeysCompletionBlock noop_completion =
      ^(std::vector<trusted_vault::TrustedVaultKeyAndVersion>, NSError*) {
      };
  EXPECT_CHECK_DEATH([bridge_
      fetchTrustedVaultKeysForGaia:kTestGaiaId
                        credential:nil
                           purpose:webauthn::ReauthenticatePurpose::kDecrypt
                           allowUI:YES
                        completion:noop_completion]);
}

// Tests that `fetchTrustedVaultKeysForGaia:` skips fetching keys and returns
// the error when `CheckEnrolled()` fails.
TEST_F(PasskeyKeychainProviderBridgeTest, CheckEnrolledErrorSkipsFetchKeys) {
  FakePasskeyKeychainProvider* provider_ptr = CreateBridge();
  NSError* expected_error = [NSError errorWithDomain:kTestErrorDomain
                                                code:1
                                            userInfo:nil];
  provider_ptr->SetIsEnrolled(false, expected_error);

  __block bool completion_called = false;
  __block std::vector<trusted_vault::TrustedVaultKeyAndVersion> fetched_keys;
  __block NSError* received_error = nil;
  [bridge_
      fetchTrustedVaultKeysForGaia:kTestGaiaId
                        credential:nil
                           purpose:webauthn::ReauthenticatePurpose::kDecrypt
                           allowUI:YES
                        completion:^(
                            std::vector<
                                trusted_vault::TrustedVaultKeyAndVersion>
                                trusted_vault_keys,
                            NSError* error) {
                          completion_called = true;
                          fetched_keys = std::move(trusted_vault_keys);
                          received_error = error;
                        }];

  EXPECT_TRUE(completion_called);
  EXPECT_TRUE(fetched_keys.empty());
  EXPECT_NSEQ(received_error, expected_error);
  EXPECT_EQ(provider_ptr->fetch_keys_call_count(), 0);
}

// Tests that `fetchTrustedVaultKeysForGaia:` returns empty keys without
// presenting enrollment UI when not enrolled and `allowUI` is `NO`.
TEST_F(PasskeyKeychainProviderBridgeTest,
       NotEnrolledSilentSkipsEnrollAndFetchKeys) {
  FakePasskeyKeychainProvider* provider_ptr = CreateBridge();
  provider_ptr->SetIsEnrolled(false);

  __block bool completion_called = false;
  __block std::vector<trusted_vault::TrustedVaultKeyAndVersion> fetched_keys;
  __block NSError* received_error = nil;
  [bridge_
      fetchTrustedVaultKeysForGaia:kTestGaiaId
                        credential:nil
                           purpose:webauthn::ReauthenticatePurpose::kEncrypt
                           allowUI:NO
                        completion:^(
                            std::vector<
                                trusted_vault::TrustedVaultKeyAndVersion>
                                trusted_vault_keys,
                            NSError* error) {
                          completion_called = true;
                          fetched_keys = std::move(trusted_vault_keys);
                          received_error = error;
                        }];

  EXPECT_TRUE(completion_called);
  EXPECT_TRUE(fetched_keys.empty());
  EXPECT_FALSE(received_error);
  EXPECT_EQ(provider_ptr->enroll_call_count(), 0);
  EXPECT_EQ(provider_ptr->fetch_keys_call_count(), 0);
  EXPECT_EQ(delegate_.welcomeScreenPurposes.count, 0u);
}

// Tests that `fetchTrustedVaultKeysForGaia:` enrolls and fetches keys without
// prompting for reauthentication afterwards when not enrolled and `allowUI` is
// `YES`.
TEST_F(PasskeyKeychainProviderBridgeTest,
       NotEnrolledInteractiveEnrollsAndDoesNotReauthenticate) {
  FakePasskeyKeychainProvider* provider_ptr = CreateBridge();
  provider_ptr->SetIsEnrolled(false);
  NSError* expected_error = [NSError errorWithDomain:kTestErrorDomain
                                                code:2
                                            userInfo:nil];
  provider_ptr->SetFetchKeysError(expected_error);

  __block bool completion_called = false;
  __block NSError* received_error = nil;
  [bridge_
      fetchTrustedVaultKeysForGaia:kTestGaiaId
                        credential:nil
                           purpose:webauthn::ReauthenticatePurpose::kEncrypt
                           allowUI:YES
                        completion:^(
                            std::vector<
                                trusted_vault::TrustedVaultKeyAndVersion>
                                trusted_vault_keys,
                            NSError* error) {
                          completion_called = true;
                          EXPECT_TRUE(trusted_vault_keys.empty());
                          received_error = error;
                        }];

  EXPECT_TRUE(completion_called);
  EXPECT_NSEQ(received_error, expected_error);
  EXPECT_EQ(provider_ptr->enroll_call_count(), 1);
  EXPECT_EQ(provider_ptr->fetch_keys_call_count(), 1);
  EXPECT_EQ(provider_ptr->reauthenticate_call_count(), 0);
  NSArray<NSNumber*>* expected_purposes =
      @[ @(static_cast<int>(webauthn::PasskeyWelcomeScreenPurpose::kEnroll)) ];
  EXPECT_NSEQ(delegate_.welcomeScreenPurposes, expected_purposes);
}

// Tests that `fetchTrustedVaultKeysForGaia:` skips fetching keys and returns
// the error when `Enroll()` fails.
TEST_F(PasskeyKeychainProviderBridgeTest, EnrollErrorSkipsFetchKeys) {
  FakePasskeyKeychainProvider* provider_ptr = CreateBridge();
  provider_ptr->SetIsEnrolled(false);
  NSError* expected_error = [NSError errorWithDomain:kTestErrorDomain
                                                code:6
                                            userInfo:nil];
  provider_ptr->SetEnrollError(expected_error);

  __block bool completion_called = false;
  __block std::vector<trusted_vault::TrustedVaultKeyAndVersion> fetched_keys;
  __block NSError* received_error = nil;
  [bridge_
      fetchTrustedVaultKeysForGaia:kTestGaiaId
                        credential:nil
                           purpose:webauthn::ReauthenticatePurpose::kEncrypt
                           allowUI:YES
                        completion:^(
                            std::vector<
                                trusted_vault::TrustedVaultKeyAndVersion>
                                trusted_vault_keys,
                            NSError* error) {
                          completion_called = true;
                          fetched_keys = std::move(trusted_vault_keys);
                          received_error = error;
                        }];

  EXPECT_TRUE(completion_called);
  EXPECT_TRUE(fetched_keys.empty());
  EXPECT_NSEQ(received_error, expected_error);
  EXPECT_EQ(provider_ptr->enroll_call_count(), 1);
  EXPECT_EQ(provider_ptr->fetch_keys_call_count(), 0);
  NSArray<NSNumber*>* expected_purposes =
      @[ @(static_cast<int>(webauthn::PasskeyWelcomeScreenPurpose::kEnroll)) ];
  EXPECT_NSEQ(delegate_.welcomeScreenPurposes, expected_purposes);
}

// Tests that `fetchTrustedVaultKeysForGaia:` skips reauthentication when keys
// are empty and `allowUI` is `NO`.
TEST_F(PasskeyKeychainProviderBridgeTest, EmptyKeysSilentSkipsReauthenticate) {
  FakePasskeyKeychainProvider* provider_ptr = CreateBridge();
  NSError* expected_error = [NSError errorWithDomain:kTestErrorDomain
                                                code:3
                                            userInfo:nil];
  provider_ptr->SetFetchKeysError(expected_error);

  __block bool completion_called = false;
  __block NSError* received_error = nil;
  [bridge_
      fetchTrustedVaultKeysForGaia:kTestGaiaId
                        credential:nil
                           purpose:webauthn::ReauthenticatePurpose::kDecrypt
                           allowUI:NO
                        completion:^(
                            std::vector<
                                trusted_vault::TrustedVaultKeyAndVersion>
                                trusted_vault_keys,
                            NSError* error) {
                          completion_called = true;
                          EXPECT_TRUE(trusted_vault_keys.empty());
                          received_error = error;
                        }];

  EXPECT_TRUE(completion_called);
  EXPECT_NSEQ(received_error, expected_error);
  EXPECT_EQ(provider_ptr->reauthenticate_call_count(), 0);
  EXPECT_EQ(delegate_.welcomeScreenPurposes.count, 0u);
}

// Tests that `fetchTrustedVaultKeysForGaia:` does not re-prompt for
// reauthentication when `Reauthenticate()` returns empty keys.
TEST_F(PasskeyKeychainProviderBridgeTest,
       EmptyKeysAfterReauthenticateDoesNotLoop) {
  FakePasskeyKeychainProvider* provider_ptr = CreateBridge();
  NSError* expected_error = [NSError errorWithDomain:kTestErrorDomain
                                                code:4
                                            userInfo:nil];
  provider_ptr->SetReauthenticateError(expected_error);

  __block bool completion_called = false;
  __block NSError* received_error = nil;
  [bridge_
      fetchTrustedVaultKeysForGaia:kTestGaiaId
                        credential:nil
                           purpose:webauthn::ReauthenticatePurpose::kDecrypt
                           allowUI:YES
                        completion:^(
                            std::vector<
                                trusted_vault::TrustedVaultKeyAndVersion>
                                trusted_vault_keys,
                            NSError* error) {
                          completion_called = true;
                          EXPECT_TRUE(trusted_vault_keys.empty());
                          received_error = error;
                        }];

  EXPECT_TRUE(completion_called);
  EXPECT_NSEQ(received_error, expected_error);
  EXPECT_FALSE(delegate_.providerDidCompleteReauthenticationCalled);
  EXPECT_EQ(provider_ptr->reauthenticate_call_count(), 1);
  NSArray<NSNumber*>* expected_purposes = @[ @(static_cast<int>(
      webauthn::PasskeyWelcomeScreenPurpose::kReauthenticate)) ];
  EXPECT_NSEQ(delegate_.welcomeScreenPurposes, expected_purposes);
}

// Tests that `fetchTrustedVaultKeysForGaia:` marks keys as stale and retries
// once when decryption keys cannot decrypt `credential`.
TEST_F(PasskeyKeychainProviderBridgeTest,
       StaleDecryptKeysRefetchOnceAndSucceed) {
  trusted_vault::TrustedVaultKeyAndVersion stale_key(
      std::vector<uint8_t>(32, 1), /*version=*/1);
  trusted_vault::TrustedVaultKeyAndVersion valid_key(
      std::vector<uint8_t>(32, 2), /*version=*/2);
  ArchivableCredential* credential = TestEncryptedPasskeyCredential(valid_key);

  FakePasskeyKeychainProvider* provider_ptr = CreateBridge();
  provider_ptr->SetFetchKeysResults({{stale_key}, {valid_key}});

  __block bool completion_called = false;
  __block std::vector<trusted_vault::TrustedVaultKeyAndVersion> fetched_keys;
  [bridge_
      fetchTrustedVaultKeysForGaia:kTestGaiaId
                        credential:credential
                           purpose:webauthn::ReauthenticatePurpose::kDecrypt
                           allowUI:YES
                        completion:^(
                            std::vector<
                                trusted_vault::TrustedVaultKeyAndVersion>
                                trusted_vault_keys,
                            NSError* error) {
                          completion_called = true;
                          EXPECT_FALSE(error);
                          fetched_keys = std::move(trusted_vault_keys);
                        }];

  EXPECT_TRUE(completion_called);
  EXPECT_EQ(provider_ptr->mark_keys_as_stale_call_count(), 1);
  EXPECT_EQ(provider_ptr->fetch_keys_call_count(), 2);
  EXPECT_EQ(provider_ptr->reauthenticate_call_count(), 0);
  EXPECT_EQ(fetched_keys,
            std::vector<trusted_vault::TrustedVaultKeyAndVersion>{valid_key});
}

// Tests that `fetchTrustedVaultKeysForGaia:` marks keys as stale at most once
// even if the refetched keys still cannot decrypt `credential`.
TEST_F(PasskeyKeychainProviderBridgeTest, StaleDecryptKeysRefetchAtMostOnce) {
  trusted_vault::TrustedVaultKeyAndVersion stale_key(
      std::vector<uint8_t>(32, 1), /*version=*/1);
  trusted_vault::TrustedVaultKeyAndVersion valid_key(
      std::vector<uint8_t>(32, 2), /*version=*/2);
  ArchivableCredential* credential = TestEncryptedPasskeyCredential(valid_key);

  FakePasskeyKeychainProvider* provider_ptr = CreateBridge({stale_key}, {});

  __block bool completion_called = false;
  __block std::vector<trusted_vault::TrustedVaultKeyAndVersion> fetched_keys;
  [bridge_
      fetchTrustedVaultKeysForGaia:kTestGaiaId
                        credential:credential
                           purpose:webauthn::ReauthenticatePurpose::kDecrypt
                           allowUI:NO
                        completion:^(
                            std::vector<
                                trusted_vault::TrustedVaultKeyAndVersion>
                                trusted_vault_keys,
                            NSError* error) {
                          completion_called = true;
                          EXPECT_FALSE(error);
                          fetched_keys = std::move(trusted_vault_keys);
                        }];

  EXPECT_TRUE(completion_called);
  EXPECT_EQ(provider_ptr->mark_keys_as_stale_call_count(), 1);
  EXPECT_EQ(provider_ptr->fetch_keys_call_count(), 2);
  EXPECT_EQ(fetched_keys,
            std::vector<trusted_vault::TrustedVaultKeyAndVersion>{stale_key});
}

// Tests that `fetchTrustedVaultKeysForGaia:` prompts to fix degraded
// recoverability when needed in interactive mode before completing.
TEST_F(PasskeyKeychainProviderBridgeTest,
       DegradedRecoverabilityShowsFixScreen) {
  std::vector<trusted_vault::TrustedVaultKeyAndVersion> expected_keys = {
      trusted_vault::TrustedVaultKeyAndVersion({1, 2, 3}, /*version=*/2),
  };
  FakePasskeyKeychainProvider* provider_ptr = CreateBridge(expected_keys, {});
  provider_ptr->SetInDegradedRecoverability(true);

  __block bool completion_called = false;
  __block std::vector<trusted_vault::TrustedVaultKeyAndVersion> fetched_keys;
  [bridge_
      fetchTrustedVaultKeysForGaia:kTestGaiaId
                        credential:nil
                           purpose:webauthn::ReauthenticatePurpose::kEncrypt
                           allowUI:YES
                        completion:^(
                            std::vector<
                                trusted_vault::TrustedVaultKeyAndVersion>
                                trusted_vault_keys,
                            NSError* error) {
                          completion_called = true;
                          EXPECT_FALSE(error);
                          fetched_keys = std::move(trusted_vault_keys);
                        }];

  EXPECT_TRUE(completion_called);
  EXPECT_EQ(fetched_keys, expected_keys);
  EXPECT_EQ(provider_ptr->fix_degraded_recoverability_call_count(), 1);
  NSArray<NSNumber*>* expected_purposes = @[ @(static_cast<int>(
      webauthn::PasskeyWelcomeScreenPurpose::kFixDegradedRecoverability)) ];
  EXPECT_NSEQ(delegate_.welcomeScreenPurposes, expected_purposes);
}

// Tests that `fetchTrustedVaultKeysForGaia:` returns the error and skips user
// verification when `CheckDegradedRecoverability()` fails.
TEST_F(PasskeyKeychainProviderBridgeTest,
       DegradedRecoverabilityErrorSkipsUserVerification) {
  std::vector<trusted_vault::TrustedVaultKeyAndVersion> keys = {
      trusted_vault::TrustedVaultKeyAndVersion({1, 2, 3}, /*version=*/2),
  };
  FakePasskeyKeychainProvider* provider_ptr = CreateBridge(std::move(keys), {});
  NSError* expected_error = [NSError errorWithDomain:kTestErrorDomain
                                                code:5
                                            userInfo:nil];
  provider_ptr->SetInDegradedRecoverability(false, expected_error);

  __block bool completion_called = false;
  __block std::vector<trusted_vault::TrustedVaultKeyAndVersion> fetched_keys;
  __block NSError* received_error = nil;
  [bridge_
      fetchTrustedVaultKeysForGaia:kTestGaiaId
                        credential:nil
                           purpose:webauthn::ReauthenticatePurpose::kEncrypt
                           allowUI:YES
                        completion:^(
                            std::vector<
                                trusted_vault::TrustedVaultKeyAndVersion>
                                trusted_vault_keys,
                            NSError* error) {
                          completion_called = true;
                          fetched_keys = std::move(trusted_vault_keys);
                          received_error = error;
                        }];

  EXPECT_TRUE(completion_called);
  EXPECT_TRUE(fetched_keys.empty());
  EXPECT_NSEQ(received_error, expected_error);
  EXPECT_EQ(provider_ptr->fix_degraded_recoverability_call_count(), 0);
  EXPECT_FALSE(delegate_.userVerificationCalled);
  EXPECT_EQ(delegate_.welcomeScreenPurposes.count, 0u);
}

// Tests that `fetchTrustedVaultKeysForGaia:` returns the error and skips user
// verification when `FixDegradedRecoverability()` fails.
TEST_F(PasskeyKeychainProviderBridgeTest,
       FixDegradedRecoverabilityErrorSkipsUserVerification) {
  std::vector<trusted_vault::TrustedVaultKeyAndVersion> keys = {
      trusted_vault::TrustedVaultKeyAndVersion({1, 2, 3}, /*version=*/2),
  };
  FakePasskeyKeychainProvider* provider_ptr = CreateBridge(std::move(keys), {});
  provider_ptr->SetInDegradedRecoverability(true);
  NSError* expected_error = [NSError errorWithDomain:kTestErrorDomain
                                                code:7
                                            userInfo:nil];
  provider_ptr->SetFixDegradedRecoverabilityError(expected_error);

  __block bool completion_called = false;
  __block std::vector<trusted_vault::TrustedVaultKeyAndVersion> fetched_keys;
  __block NSError* received_error = nil;
  [bridge_
      fetchTrustedVaultKeysForGaia:kTestGaiaId
                        credential:nil
                           purpose:webauthn::ReauthenticatePurpose::kEncrypt
                           allowUI:YES
                        completion:^(
                            std::vector<
                                trusted_vault::TrustedVaultKeyAndVersion>
                                trusted_vault_keys,
                            NSError* error) {
                          completion_called = true;
                          fetched_keys = std::move(trusted_vault_keys);
                          received_error = error;
                        }];

  EXPECT_TRUE(completion_called);
  EXPECT_TRUE(fetched_keys.empty());
  EXPECT_NSEQ(received_error, expected_error);
  EXPECT_EQ(provider_ptr->fix_degraded_recoverability_call_count(), 1);
  EXPECT_FALSE(delegate_.userVerificationCalled);
  NSArray<NSNumber*>* expected_purposes = @[ @(static_cast<int>(
      webauthn::PasskeyWelcomeScreenPurpose::kFixDegradedRecoverability)) ];
  EXPECT_NSEQ(delegate_.welcomeScreenPurposes, expected_purposes);
}

// Tests that `fetchTrustedVaultKeysForGaia:` returns
// `PasskeyKeychainError::kUserVerificationFailed` when user verification fails.
TEST_F(PasskeyKeychainProviderBridgeTest, UserVerificationFailureReturnsError) {
  std::vector<trusted_vault::TrustedVaultKeyAndVersion> keys = {
      trusted_vault::TrustedVaultKeyAndVersion({1, 2, 3}, /*version=*/2),
  };
  CreateBridge(std::move(keys), {});
  delegate_.userVerificationResult = NO;

  __block bool completion_called = false;
  __block std::vector<trusted_vault::TrustedVaultKeyAndVersion> fetched_keys;
  __block NSError* received_error = nil;
  [bridge_
      fetchTrustedVaultKeysForGaia:kTestGaiaId
                        credential:nil
                           purpose:webauthn::ReauthenticatePurpose::kEncrypt
                           allowUI:YES
                        completion:^(
                            std::vector<
                                trusted_vault::TrustedVaultKeyAndVersion>
                                trusted_vault_keys,
                            NSError* error) {
                          completion_called = true;
                          fetched_keys = std::move(trusted_vault_keys);
                          received_error = error;
                        }];

  EXPECT_TRUE(completion_called);
  EXPECT_TRUE(fetched_keys.empty());
  ASSERT_TRUE(received_error);
  EXPECT_NSEQ(received_error.domain, kPasskeyKeychainProviderBridgeErrorDomain);
  EXPECT_EQ(
      received_error.code,
      static_cast<NSInteger>(PasskeyKeychainError::kUserVerificationFailed));
}

// Tests that a valid Trusted Vault key for a `security_domain_encrypted`
// passkey is accepted without marking keys as stale.
TEST_F(PasskeyKeychainProviderBridgeTest,
       ValidTrustedVaultKeyForSecurityDomainEncryptedPasskeyNotMarkedStale) {
  FakePasskeyKeychainProvider* provider_ptr =
      CreateBridge({GetValidTrustedVaultKey()}, {});
  ArchivableCredential* credential = CreateSecurityDomainEncryptedCredential();

  std::vector<trusted_vault::TrustedVaultKeyAndVersion> keys =
      FetchDecryptKeys(credential);

  EXPECT_EQ(provider_ptr->mark_keys_as_stale_call_count(), 0);
  ASSERT_EQ(keys.size(), 1u);
  EXPECT_EQ(keys[0], GetValidTrustedVaultKey());
}

// Tests that an invalid Trusted Vault key for a `security_domain_encrypted`
// passkey triggers `MarkKeysAsStale`.
TEST_F(PasskeyKeychainProviderBridgeTest,
       WrongTrustedVaultKeyForSecurityDomainEncryptedPasskeyMarkedStale) {
  FakePasskeyKeychainProvider* provider_ptr = CreateBridge();
  provider_ptr->SetFetchKeysResults({{GetWrongTrustedVaultKey()}, {}});
  ArchivableCredential* credential = CreateSecurityDomainEncryptedCredential();

  std::vector<trusted_vault::TrustedVaultKeyAndVersion> keys =
      FetchDecryptKeys(credential);

  EXPECT_EQ(provider_ptr->mark_keys_as_stale_call_count(), 1);
  EXPECT_TRUE(keys.empty());
}

// Tests that key validation matches the key with `trustedVaultKeyVersion` when
// multiple keys are present.
TEST_F(PasskeyKeychainProviderBridgeTest,
       ValidatesMatchingTrustedVaultKeyVersion) {
  FakePasskeyKeychainProvider* provider_ptr =
      CreateBridge({GetWrongTrustedVaultKey(/*version=*/1),
                    GetValidTrustedVaultKey(/*version=*/2),
                    GetWrongTrustedVaultKey(/*version=*/3)},
                   {});
  ArchivableCredential* credential =
      CreateSecurityDomainEncryptedCredential(/*trusted_vault_key_version=*/2);

  std::vector<trusted_vault::TrustedVaultKeyAndVersion> keys =
      FetchDecryptKeys(credential);

  EXPECT_EQ(provider_ptr->mark_keys_as_stale_call_count(), 0);
  ASSERT_EQ(keys.size(), 3u);
}

// Tests that key validation does not trial-validate keys with mismatched
// versions when `trustedVaultKeyVersion` is present.
TEST_F(PasskeyKeychainProviderBridgeTest,
       MarksKeysAsStaleWhenMatchingKeyVersionFails) {
  FakePasskeyKeychainProvider* provider_ptr = CreateBridge();
  provider_ptr->SetFetchKeysResults({{GetValidTrustedVaultKey(/*version=*/1),
                                      GetWrongTrustedVaultKey(/*version=*/2)},
                                     {}});
  ArchivableCredential* credential =
      CreateSecurityDomainEncryptedCredential(/*trusted_vault_key_version=*/2);

  std::vector<trusted_vault::TrustedVaultKeyAndVersion> keys =
      FetchDecryptKeys(credential);

  EXPECT_EQ(provider_ptr->mark_keys_as_stale_call_count(), 1);
  EXPECT_TRUE(keys.empty());
}

// Tests that key validation falls back across multiple keys when
// `trustedVaultKeyVersion` is `nil`.
TEST_F(PasskeyKeychainProviderBridgeTest,
       FallsBackWhenTrustedVaultKeyVersionUnset) {
  FakePasskeyKeychainProvider* provider_ptr =
      CreateBridge({GetValidTrustedVaultKey(/*version=*/1),
                    GetWrongTrustedVaultKey(/*version=*/2)},
                   {});
  ArchivableCredential* credential = CreateSecurityDomainEncryptedCredential(
      /*trusted_vault_key_version=*/std::nullopt);

  std::vector<trusted_vault::TrustedVaultKeyAndVersion> keys =
      FetchDecryptKeys(credential);

  EXPECT_EQ(provider_ptr->mark_keys_as_stale_call_count(), 0);
  ASSERT_EQ(keys.size(), 2u);
}

// Tests that key validation falls back across multiple keys when
// `trustedVaultKeyVersion` is `@0` (historical unknown sentinel).
TEST_F(PasskeyKeychainProviderBridgeTest,
       FallsBackWhenTrustedVaultKeyVersionZero) {
  FakePasskeyKeychainProvider* provider_ptr =
      CreateBridge({GetValidTrustedVaultKey(/*version=*/1),
                    GetWrongTrustedVaultKey(/*version=*/2)},
                   {});
  ArchivableCredential* credential =
      CreateSecurityDomainEncryptedCredential(/*trusted_vault_key_version=*/0);

  std::vector<trusted_vault::TrustedVaultKeyAndVersion> keys =
      FetchDecryptKeys(credential);

  EXPECT_EQ(provider_ptr->mark_keys_as_stale_call_count(), 0);
  ASSERT_EQ(keys.size(), 2u);
}

}  // namespace
