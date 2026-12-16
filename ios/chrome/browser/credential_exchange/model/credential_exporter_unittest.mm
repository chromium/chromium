// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/credential_exchange/model/credential_exporter.h"

#import <optional>
#import <vector>

#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "components/password_manager/core/browser/password_form.h"
#import "components/password_manager/core/browser/password_store/password_form_converters.h"
#import "components/password_manager/core/browser/ui/credential_ui_entry.h"
#import "components/sync/protocol/webauthn_credential_specifics.pb.h"
#import "components/trusted_vault/trusted_vault_key_and_version.h"
#import "components/webauthn/core/browser/passkey_model_utils.h"
#import "ios/chrome/browser/credential_exchange/model/credential_exchange_passkey.h"
#import "ios/chrome/browser/credential_exchange/model/credential_exchange_password.h"
#import "ios/chrome/browser/credential_exchange/model/credential_export_manager_swift.h"
#import "ios/chrome/browser/credential_exchange/model/features.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "url/gurl.h"

namespace {

NSString* const kUserEmail = @"test@example.com";

std::vector<uint8_t> GetTrustedVaultKey() {
  return {1, 2, 3, 4, 5};
}

trusted_vault::TrustedVaultKeyAndVersion GetTrustedVaultKeyAndVersion() {
  return trusted_vault::TrustedVaultKeyAndVersion(GetTrustedVaultKey(),
                                                  /*version=*/1);
}

NSData* ToNSData(const std::string& str) {
  return [NSData dataWithBytes:str.data() length:str.size()];
}

password_manager::StoredCredential CreateStoredCredential() {
  password_manager::StoredCredential cred;
  cred.username_value = u"username";
  cred.password_value = password_manager::PasswordString(u"password");
  cred.signon_realm = "http://www.example.com/";
  cred.url = GURL("http://www.example.com/");
  cred.date_created = base::Time::FromMillisecondsSinceUnixEpoch(987654321000);
  cred.in_store = password_manager::PasswordForm::Store::kProfileStore;
  cred.notes = {password_manager::PasswordNote(u"note", base::Time::Now())};
  return cred;
}

std::vector<uint8_t> GetWrongTrustedVaultKey() {
  return {9, 8, 7, 6, 5};
}

struct PasskeyOptions {
  bool include_hmac_secret = false;
  bool include_large_blob = false;
  std::optional<int32_t> key_version = std::nullopt;
};

sync_pb::WebauthnCredentialSpecifics CreatePasskeySpecifics(
    PasskeyOptions options) {
  sync_pb::WebauthnCredentialSpecifics passkey;
  passkey.set_credential_id("1234567890123456");
  passkey.set_rp_id("example.com");
  passkey.set_user_id("user_id");
  passkey.set_user_name("userName");
  passkey.set_user_display_name("userDisplayName");
  passkey.set_creation_time(123456789000);
  std::vector<uint8_t> private_key = {'p', 'r', 'i', 'v', 'a', 't',
                                      'e', '_', 'k', 'e', 'y'};
  sync_pb::WebauthnCredentialSpecifics_Encrypted encrypted;
  encrypted.set_private_key(private_key.data(), private_key.size());
  if (options.include_hmac_secret) {
    encrypted.set_hmac_secret("hmac_secret");
  }
  if (options.include_large_blob) {
    encrypted.set_large_blob("large_blob_data");
    encrypted.set_large_blob_uncompressed_size(100);
  }
  webauthn::passkey_model_utils::EncryptWebauthnCredentialSpecificsData(
      trusted_vault::TrustedVaultKeyAndVersion(GetTrustedVaultKey(),
                                               options.key_version.value_or(0)),
      /*device_authorization_key=*/std::nullopt, encrypted, &passkey);
  if (!options.key_version.has_value()) {
    passkey.clear_key_version();
  }
  return passkey;
}

CredentialExchangePassword* CreateCredentialExchangePassword() {
  return [[CredentialExchangePassword alloc]
       initWithURL:[NSURL URLWithString:@"http://www.example.com/"]
          username:@"username"
          password:@"password"
              note:@"note"
      creationDate:[NSDate dateWithTimeIntervalSince1970:987654321.0]];
}

CredentialExchangePasskey* CreateCredentialExchangePasskey() {
  return [[CredentialExchangePasskey alloc]
           initWithCredentialId:ToNSData("1234567890123456")
                           rpId:@"example.com"
                       userName:@"userName"
                userDisplayName:@"userDisplayName"
                         userId:ToNSData("user_id")
                     privateKey:ToNSData("private_key")
                   creationDate:[NSDate
                                    dateWithTimeIntervalSince1970:123456789.0]
                     hmacSecret:nil
            hmacSecretAlgorithm:nil
                      largeBlob:nil
      largeBlobUncompressedSize:nil];
}

class CredentialExporterTest : public PlatformTest {
 protected:
  void SetUp() override {
    mock_delegate_ = OCMProtocolMock(@protocol(CredentialExporterDelegate));
    window_ = [[UIWindow alloc]
        initWithWindowScene:chrome_test_util::GetAnyWindowScene()];
    exporter_ = [[CredentialExporter alloc] initWithWindow:window_
                                                  delegate:mock_delegate_];
  }

  base::test::TaskEnvironment task_environment_;
  id mock_delegate_;
  UIWindow* window_;
  CredentialExporter* exporter_;
};

TEST_F(CredentialExporterTest, PropagatesExportError) {
  [[mock_delegate_ expect] onExportError];

  [(id<CredentialExportManagerDelegate>)exporter_ onExportError];

  EXPECT_OCMOCK_VERIFY(mock_delegate_);
}

TEST_F(CredentialExporterTest, ExportsPasswords) {
  if (!@available(iOS 26, *)) {
    GTEST_SKIP() << "CredentialExportManager is only available on iOS 26+";
  }

  if (@available(iOS 26, *)) {
    id mockExportManager = OCMClassMock([CredentialExportManager class]);
    OCMStub([mockExportManager alloc]).andReturn(mockExportManager);
    CredentialExporter* exporter =
        [[CredentialExporter alloc] initWithWindow:window_
                                          delegate:mock_delegate_];

    [[mockExportManager expect]
        startExportWithPasswords:@[ CreateCredentialExchangePassword() ]
                        passkeys:@[]
                          window:window_
                       userEmail:kUserEmail
                    exporterName:[OCMArg any]];

    password_manager::CredentialUIEntry credential(
        password_manager::ToPasswordForm(CreateStoredCredential()));
    [exporter startExportWithPasswords:{credential}
        passkeys:{}
        trustedVaultKeys:{}
        userEmail:kUserEmail];

    EXPECT_OCMOCK_VERIFY(mockExportManager);
  }
}

TEST_F(CredentialExporterTest, ExportsPasskeys) {
  if (!@available(iOS 26, *)) {
    GTEST_SKIP() << "CredentialExportManager is only available on iOS 26+";
  }

  if (@available(iOS 26, *)) {
    id mockExportManager = OCMClassMock([CredentialExportManager class]);
    OCMStub([mockExportManager alloc]).andReturn(mockExportManager);
    CredentialExporter* exporter =
        [[CredentialExporter alloc] initWithWindow:window_
                                          delegate:mock_delegate_];

    [[mockExportManager expect]
        startExportWithPasswords:@[]
                        passkeys:@[ CreateCredentialExchangePasskey() ]
                          window:window_
                       userEmail:kUserEmail
                    exporterName:[OCMArg any]];

    [exporter startExportWithPasswords:{}
                              passkeys:{CreatePasskeySpecifics({})}
                      trustedVaultKeys:{GetTrustedVaultKeyAndVersion()}
                             userEmail:kUserEmail];

    EXPECT_OCMOCK_VERIFY(mockExportManager);
  }
}

TEST_F(CredentialExporterTest, ExportsPasskeysWithHmacSecret) {
  if (!@available(iOS 26, *)) {
    GTEST_SKIP() << "CredentialExportManager is only available on iOS 26+";
  } else {
    id mockExportManager = OCMClassMock([CredentialExportManager class]);
    OCMStub([mockExportManager alloc]).andReturn(mockExportManager);
    CredentialExporter* exporter =
        [[CredentialExporter alloc] initWithWindow:window_
                                          delegate:mock_delegate_];

    CredentialExchangePasskey* expectedPasskey =
        CreateCredentialExchangePasskey();
    expectedPasskey.hmacSecret = ToNSData("hmac_secret");

    [[mockExportManager expect] startExportWithPasswords:@[]
                                                passkeys:@[ expectedPasskey ]
                                                  window:window_
                                               userEmail:kUserEmail
                                            exporterName:[OCMArg any]];

    [exporter startExportWithPasswords:{}
                              passkeys:{CreatePasskeySpecifics(
                                           {.include_hmac_secret = true})}
                      trustedVaultKeys:{GetTrustedVaultKeyAndVersion()}
                             userEmail:kUserEmail];

    EXPECT_OCMOCK_VERIFY(mockExportManager);
  }
}

TEST_F(CredentialExporterTest, ExportsPasskeysWithLargeBlob) {
  if (!@available(iOS 26, *)) {
    GTEST_SKIP() << "CredentialExportManager is only available on iOS 26+";
  } else {
    id mockExportManager = OCMClassMock([CredentialExportManager class]);
    OCMStub([mockExportManager alloc]).andReturn(mockExportManager);
    CredentialExporter* exporter =
        [[CredentialExporter alloc] initWithWindow:window_
                                          delegate:mock_delegate_];

    CredentialExchangePasskey* expectedPasskey =
        CreateCredentialExchangePasskey();
    expectedPasskey.largeBlob = ToNSData("large_blob_data");
    expectedPasskey.largeBlobUncompressedSize = @(100);

    [[mockExportManager expect] startExportWithPasswords:@[]
                                                passkeys:@[ expectedPasskey ]
                                                  window:window_
                                               userEmail:kUserEmail
                                            exporterName:[OCMArg any]];

    [exporter startExportWithPasswords:{}
                              passkeys:{CreatePasskeySpecifics(
                                           {.include_large_blob = true})}
                      trustedVaultKeys:{GetTrustedVaultKeyAndVersion()}
                             userEmail:kUserEmail];

    EXPECT_OCMOCK_VERIFY(mockExportManager);
  }
}

class CredentialExporterFidoExtensionsDisabledTest
    : public CredentialExporterTest {
 protected:
  base::test::ScopedFeatureList feature_list_{
      {},
      {kCredentialExchangeFidoExtensions}};
};

TEST_F(CredentialExporterFidoExtensionsDisabledTest,
       ExportsPasskeysWithoutFidoExtensions) {
  if (!@available(iOS 26, *)) {
    GTEST_SKIP() << "CredentialExportManager is only available on iOS 26+";
  } else {
    id mockExportManager = OCMClassMock([CredentialExportManager class]);
    OCMStub([mockExportManager alloc]).andReturn(mockExportManager);
    CredentialExporter* exporter =
        [[CredentialExporter alloc] initWithWindow:window_
                                          delegate:mock_delegate_];

    // The input passkey has an `hmac_secret` and a `large_blob`, but because
    // exchanging extensions is disabled, the exported passkey will not have
    // either extension.
    [[mockExportManager expect]
        startExportWithPasswords:@[]
                        passkeys:@[ CreateCredentialExchangePasskey() ]
                          window:window_
                       userEmail:kUserEmail
                    exporterName:[OCMArg any]];

    [exporter startExportWithPasswords:{}
                              passkeys:{CreatePasskeySpecifics(
                                           {.include_hmac_secret = true,
                                            .include_large_blob = true})}
                      trustedVaultKeys:{GetTrustedVaultKeyAndVersion()}
                             userEmail:kUserEmail];

    EXPECT_OCMOCK_VERIFY(mockExportManager);
  }
}

TEST_F(CredentialExporterTest, ExportsPasskeysWithMatchingKeyVersion) {
  if (!@available(iOS 26, *)) {
    GTEST_SKIP() << "CredentialExportManager is only available on iOS 26+";
  } else {
    CredentialExportManager* mock_export_manager =
        OCMClassMock([CredentialExportManager class]);
    OCMStub([((id)mock_export_manager) alloc]).andReturn(mock_export_manager);
    CredentialExporter* exporter =
        [[CredentialExporter alloc] initWithWindow:window_
                                          delegate:mock_delegate_];

    OCMExpect([mock_export_manager
        startExportWithPasswords:@[]
                        passkeys:@[ CreateCredentialExchangePasskey() ]
                          window:window_
                       userEmail:kUserEmail
                    exporterName:[OCMArg any]]);

    [exporter
        startExportWithPasswords:{}
                        passkeys:{CreatePasskeySpecifics({.key_version = 2})}
                trustedVaultKeys:{trusted_vault::TrustedVaultKeyAndVersion(
                                      GetWrongTrustedVaultKey(), /*version=*/1),
                                  trusted_vault::TrustedVaultKeyAndVersion(
                                      GetTrustedVaultKey(), /*version=*/2),
                                  trusted_vault::TrustedVaultKeyAndVersion(
                                      GetWrongTrustedVaultKey(), /*version=*/3)}
                       userEmail:kUserEmail];

    EXPECT_OCMOCK_VERIFY((OCMockObject*)mock_export_manager);
  }
}

TEST_F(CredentialExporterTest, SkipsPasskeysWithMismatchedKeyVersion) {
  if (!@available(iOS 26, *)) {
    GTEST_SKIP() << "CredentialExportManager is only available on iOS 26+";
  } else {
    CredentialExportManager* mock_export_manager =
        OCMClassMock([CredentialExportManager class]);
    OCMStub([((id)mock_export_manager) alloc]).andReturn(mock_export_manager);
    CredentialExporter* exporter =
        [[CredentialExporter alloc] initWithWindow:window_
                                          delegate:mock_delegate_];

    OCMExpect([mock_export_manager startExportWithPasswords:@[]
                                                   passkeys:@[]
                                                     window:window_
                                                  userEmail:kUserEmail
                                               exporterName:[OCMArg any]]);

    [exporter
        startExportWithPasswords:{}
                        passkeys:{CreatePasskeySpecifics({.key_version = 2})}
                trustedVaultKeys:{trusted_vault::TrustedVaultKeyAndVersion(
                                      GetTrustedVaultKey(), /*version=*/1),
                                  trusted_vault::TrustedVaultKeyAndVersion(
                                      GetWrongTrustedVaultKey(), /*version=*/2)}
                       userEmail:kUserEmail];

    EXPECT_OCMOCK_VERIFY((OCMockObject*)mock_export_manager);
  }
}

TEST_F(CredentialExporterTest,
       ExportsLegacyPasskeysWithoutKeyVersionUsingMultipleKeys) {
  if (!@available(iOS 26, *)) {
    GTEST_SKIP() << "CredentialExportManager is only available on iOS 26+";
  } else {
    CredentialExportManager* mock_export_manager =
        OCMClassMock([CredentialExportManager class]);
    OCMStub([((id)mock_export_manager) alloc]).andReturn(mock_export_manager);
    CredentialExporter* exporter =
        [[CredentialExporter alloc] initWithWindow:window_
                                          delegate:mock_delegate_];

    OCMExpect([mock_export_manager
        startExportWithPasswords:@[]
                        passkeys:@[ CreateCredentialExchangePasskey() ]
                          window:window_
                       userEmail:kUserEmail
                    exporterName:[OCMArg any]]);

    [exporter
        startExportWithPasswords:{}
                        passkeys:{CreatePasskeySpecifics({})}
                trustedVaultKeys:{trusted_vault::TrustedVaultKeyAndVersion(
                                      GetTrustedVaultKey(), /*version=*/1),
                                  trusted_vault::TrustedVaultKeyAndVersion(
                                      GetWrongTrustedVaultKey(), /*version=*/2)}
                       userEmail:kUserEmail];

    EXPECT_OCMOCK_VERIFY((OCMockObject*)mock_export_manager);
  }
}

}  // namespace
