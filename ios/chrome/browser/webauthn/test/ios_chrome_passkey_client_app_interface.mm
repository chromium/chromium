// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/webauthn/test/ios_chrome_passkey_client_app_interface.h"

#import <cstdint>
#import <optional>
#import <string>
#import <utility>
#import <vector>

#import "base/check.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "components/sync/protocol/webauthn_credential_specifics.pb.h"
#import "components/trusted_vault/trusted_vault_key_and_version.h"
#import "components/webauthn/core/browser/passkey_model.h"
#import "components/webauthn/core/browser/passkey_model_utils.h"
#import "device/fido/public/fido_constants.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/webauthn/model/ios_passkey_model_factory.h"
#import "ios/chrome/browser/webauthn/public/scoped_passkey_keychain_provider_override.h"
#import "ios/chrome/common/credential_provider/passkey_keychain_provider_bridge.h"
#import "ios/chrome/common/credential_provider/test/fake_passkey_keychain_provider.h"
#import "ios/chrome/test/app/chrome_test_util.h"

namespace {

// Returns a test trusted vault key and version.
trusted_vault::TrustedVaultKeyAndVersion GetTestTrustedVaultKey() {
  // Random test key.
  const std::vector<char> key_values = {
      '\x1f', '\xfa', '\x97', '\x98', '\xdf', '\n',   '\xc7', '\xe4',
      '\xf6', 'G',    '\xd5', 'm',    'C',    '\xa2', 'P',    '\xe0',
      '\xa2', 'E',    '\x90', '\xb2', '\x86', '\xbf', '\xfc', 'E',
      '\e',   'N',    '\x15', '\xea', 'G',    '\x9b', '\x9b', '\xc8'};
  return trusted_vault::TrustedVaultKeyAndVersion(
      std::vector<uint8_t>(key_values.begin(), key_values.end()),
      /*version=*/0);
}

}  // namespace

@interface IOSChromePasskeyClientAppInterface () {
  std::unique_ptr<ScopedPasskeyKeychainProviderBridgeOverride>
      _scopedPasskeyKeychainProviderBridgeOverride;
}

@end

@implementation IOSChromePasskeyClientAppInterface

+ (instancetype)sharedInstance {
  static IOSChromePasskeyClientAppInterface* instance;
  static dispatch_once_t onceToken;
  dispatch_once(&onceToken, ^{
    instance = [[IOSChromePasskeyClientAppInterface alloc] init];
  });
  return instance;
}

+ (std::unique_ptr<ScopedPasskeyKeychainProviderBridgeOverride>&)
    scopedPasskeyKeychainProviderBridgeOverride {
  return [IOSChromePasskeyClientAppInterface sharedInstance]
      ->_scopedPasskeyKeychainProviderBridgeOverride;
}

+ (void)setUpFakePasskeyKeychainProviderBridge {
  PasskeyKeychainProviderBridge* bridge = [[PasskeyKeychainProviderBridge alloc]
      initWithPasskeyKeychainProvider:
          std::make_unique<FakePasskeyKeychainProvider>(
              std::vector<trusted_vault::TrustedVaultKeyAndVersion>{
                  GetTestTrustedVaultKey()})];
  [IOSChromePasskeyClientAppInterface
      scopedPasskeyKeychainProviderBridgeOverride] =
      ScopedPasskeyKeychainProviderBridgeOverride::MakeAndArmForTesting(bridge);
}

+ (void)addPasskeyForRPID:(NSString*)RPID
                   userID:(NSString*)userID
                 username:(NSString*)username
          userDisplayName:(NSString*)userDisplayName {
  std::string userIDString = base::SysNSStringToUTF8(userID);
  webauthn::PasskeyModel::UserEntity userEntity(
      std::vector<uint8_t>(userIDString.begin(), userIDString.end()),
      base::SysNSStringToUTF8(username),
      base::SysNSStringToUTF8(userDisplayName));
  sync_pb::WebauthnCredentialSpecifics passkey =
      webauthn::passkey_model_utils::GeneratePasskeyAndEncryptSecrets(
          base::SysNSStringToUTF8(RPID), userEntity, GetTestTrustedVaultKey(),
          /*device_authorization_key=*/std::nullopt,
          webauthn::passkey_model_utils::ExtensionInputData(),
          /*extension_output_data=*/nullptr,
          device::CoseAlgorithmIdentifier::kEs256)
          .first;
  ProfileIOS* profile = chrome_test_util::GetOriginalProfile();
  webauthn::PasskeyModel* passkeyModel =
      IOSPasskeyModelFactory::GetForProfile(profile);
  CHECK(passkeyModel);
  CHECK(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForActionTimeout, ^bool {
        return passkeyModel->IsReady();
      }));
  passkeyModel->AddNewPasskeyForTesting(std::move(passkey));
}

@end
