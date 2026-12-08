// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/credential_provider/model/credential_provider_migrator.h"

#import <memory>
#import <optional>

#import "base/functional/callback_helpers.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/task_environment.h"
#import "base/test/test_future.h"
#import "components/password_manager/core/browser/password_form.h"
#import "components/password_manager/core/browser/password_manager_test_utils.h"
#import "components/password_manager/core/browser/password_store/mock_password_store_interface.h"
#import "components/password_manager/core/browser/password_store/password_form_converters.h"
#import "components/webauthn/core/browser/test_passkey_model.h"
#import "ios/chrome/browser/credential_provider/model/archivable_credential+password_form.h"
#import "ios/chrome/common/credential_provider/archivable_credential+passkey.h"
#import "ios/chrome/common/credential_provider/archivable_credential_test_util.h"
#import "ios/chrome/common/credential_provider/user_defaults_credential_store.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

namespace {

NSString* const kMismatchingGaia = @"654321";

using ::base::SysNSStringToUTF8;
using ::password_manager::MockPasswordStoreInterface;
using ::password_manager::PasswordForm;
using ::testing::_;
using ::testing::IsEmpty;
using ::testing::SizeIs;
using AnyRp = ::webauthn::PasskeyModel::AnyRp;
using ShadowedCredentials = ::webauthn::PasskeyModel::ShadowedCredentials;

ArchivableCredential* TestPasswordCredential(NSString* gaia = nil) {
  NSString* username = @"username_value";
  NSString* password = @"qwerty123";
  NSString* url = @"http://www.alpha.example.com/path/and?args=8";
  NSString* recordIdentifier = @"recordIdentifier";
  NSString* note = @"note";
  return [[ArchivableCredential alloc] initWithFavicon:nil
                                                  gaia:gaia
                                              password:password
                                                  rank:1
                                      recordIdentifier:recordIdentifier
                                     serviceIdentifier:url
                                           serviceName:nil
                              registryControlledDomain:nil
                                              username:username
                                                  note:note
                                          lastUsedTime:0];
}

class CredentialProviderMigratorTest : public PlatformTest {
 protected:
  void SetUp() override { [user_defaults_ removeObjectForKey:store_key_]; }
  void TearDown() override { [user_defaults_ removeObjectForKey:store_key_]; }

  NSUserDefaults* user_defaults_ = [NSUserDefaults standardUserDefaults];
  NSString* store_key_ = @"store_key";
  scoped_refptr<MockPasswordStoreInterface> mock_store_ =
      base::MakeRefCounted<testing::NiceMock<MockPasswordStoreInterface>>();
  webauthn::TestPasskeyModel test_passkey_model_;
  const base::HistogramTester histogram_tester_;

 private:
  // Mocking time is required for password notes since they are created with the
  // creation_date metadata, which is compared in AddLogin() call expectations.
  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::MainThreadType::UI,
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
};

// Tests basic migration for 1 password credential.
TEST_F(CredentialProviderMigratorTest, Migration) {
  // Create temp store and add 1 credential.
  UserDefaultsCredentialStore* store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  id<Credential> credential = TestPasswordCredential();
  [store addCredential:credential];
  [store saveDataWithCompletion:^(NSError* error) {
    EXPECT_TRUE(error == nil)
        << SysNSStringToUTF8([error localizedDescription]);
  }];
  EXPECT_EQ(store.credentials.count, 1u);

  // Create the migrator to be tested.
  CredentialProviderMigrator* migrator =
      [[CredentialProviderMigrator alloc] initWithUserDefaults:user_defaults_
                                                           key:store_key_
                                                          gaia:nil
                                                 passwordStore:mock_store_
                                                  passkeyStore:nil];
  ASSERT_TRUE(migrator);

  // Start migration.
  PasswordForm expected = PasswordFormFromCredential(credential);
  EXPECT_CALL(*mock_store_, AddLogin(EqStoredCredential(expected), _));
  base::test::TestFuture<CredentialMigrationResult> future;
  [migrator startMigrationWithCompletion:future.GetCallback()];
  CredentialMigrationResult result = future.Take();
  ASSERT_TRUE(result.has_value())
      << SysNSStringToUTF8(result.error().localizedDescription);
  EXPECT_THAT(*result, IsEmpty());

  // Reload temp store.
  store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  // Verify credentials are empty.
  EXPECT_EQ(store.credentials.count, 0u);
}

// Tests basic migration for 1 passkey credential.
TEST_F(CredentialProviderMigratorTest, PasskeyMigration) {
  // Create temp store and add 1 credential.
  UserDefaultsCredentialStore* store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  id<Credential> credential = TestPasskeyCredential();
  [store addCredential:credential];
  [store saveDataWithCompletion:^(NSError* error) {
    EXPECT_TRUE(error == nil)
        << SysNSStringToUTF8([error localizedDescription]);
  }];
  EXPECT_EQ(store.credentials.count, 1u);

  // Create the migrator to be tested.
  CredentialProviderMigrator* migrator = [[CredentialProviderMigrator alloc]
      initWithUserDefaults:user_defaults_
                       key:store_key_
                      gaia:kDefaultGaia
             passwordStore:mock_store_
              passkeyStore:&test_passkey_model_];
  ASSERT_TRUE(migrator);

  histogram_tester_.ExpectBucketCount(
      "Passkeys.IOSMigration", PasskeysMigrationStatus::kPasskeyCreated, 0);

  // Start migration.
  sync_pb::WebauthnCredentialSpecifics expected =
      PasskeyFromCredential(credential);
  base::test::TestFuture<CredentialMigrationResult> future;
  [migrator startMigrationWithCompletion:future.GetCallback()];
  CredentialMigrationResult result = future.Take();
  ASSERT_TRUE(result.has_value())
      << SysNSStringToUTF8(result.error().localizedDescription);
  ASSERT_THAT(*result, SizeIs(1));
  EXPECT_EQ((*result)[0].sync_id(), expected.sync_id());
  EXPECT_EQ((*result)[0].credential_id(), expected.credential_id());
  EXPECT_EQ((*result)[0].rp_id(), expected.rp_id());
  EXPECT_EQ((*result)[0].user_name(), expected.user_name());

  histogram_tester_.ExpectBucketCount(
      "Passkeys.IOSMigration", PasskeysMigrationStatus::kPasskeyCreated, 1);

  // Reload temp store.
  store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  // Verify credentials are empty.
  EXPECT_EQ(store.credentials.count, 0u);

  // Verify that the credential is migrated.
  std::vector<sync_pb::WebauthnCredentialSpecifics> passkeys =
      test_passkey_model_.GetPasskeys(AnyRp(), ShadowedCredentials::kInclude);
  EXPECT_THAT(passkeys, SizeIs(1));
  EXPECT_EQ(passkeys[0].sync_id(), expected.sync_id());
  EXPECT_EQ(passkeys[0].credential_id(), expected.credential_id());
  EXPECT_EQ(passkeys[0].rp_id(), expected.rp_id());
  EXPECT_EQ(passkeys[0].user_id(), expected.user_id());
  EXPECT_EQ(passkeys[0].user_name(), expected.user_name());
  EXPECT_EQ(passkeys[0].user_display_name(), expected.user_display_name());
  EXPECT_EQ(passkeys[0].creation_time(), expected.creation_time());
  EXPECT_EQ(passkeys[0].last_used_time_windows_epoch_micros(),
            expected.last_used_time_windows_epoch_micros());

  // Try to only update the last used time.
  credential.lastUsedTime = kDefaultLastUsedTime + 10;
  [store updateCredential:credential];
  [store saveDataWithCompletion:^(NSError* error) {
    EXPECT_TRUE(error == nil)
        << SysNSStringToUTF8([error localizedDescription]);
  }];
  EXPECT_EQ(store.credentials.count, 1u);

  histogram_tester_.ExpectBucketCount(
      "Passkeys.IOSMigration", PasskeysMigrationStatus::kPasskeyUpdated, 0);

  base::test::TestFuture<CredentialMigrationResult> update_future;

  migrator = [[CredentialProviderMigrator alloc]
      initWithUserDefaults:user_defaults_
                       key:store_key_
                      gaia:kDefaultGaia
             passwordStore:mock_store_
              passkeyStore:&test_passkey_model_];

  [migrator startMigrationWithCompletion:update_future.GetCallback()];
  CredentialMigrationResult update_result = update_future.Take();
  ASSERT_TRUE(update_result.has_value())
      << SysNSStringToUTF8(update_result.error().localizedDescription);
  EXPECT_THAT(*update_result, IsEmpty());

  histogram_tester_.ExpectBucketCount(
      "Passkeys.IOSMigration", PasskeysMigrationStatus::kPasskeyUpdated, 1);

  // Reload temp store.
  store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  // Verify credentials are empty.
  EXPECT_EQ(store.credentials.count, 0u);

  // Verify that we still have only 1 passkey and that its last used time was
  // updated.
  passkeys =
      test_passkey_model_.GetPasskeys(AnyRp(), ShadowedCredentials::kInclude);
  EXPECT_THAT(passkeys, SizeIs(1));
  EXPECT_EQ(passkeys[0].last_used_time_windows_epoch_micros(),
            credential.lastUsedTime);
}

// Tests basic migration for 1 passkey credential.
TEST_F(CredentialProviderMigratorTest, InvalidPasskeyMigration) {
  // Create temp store and add 1 credential.
  UserDefaultsCredentialStore* store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  id<Credential> invalidCredential =
      TestPasskeyCredential(TestPasskeyCredentialOverrides{.rp_id = nil});

  [store addCredential:invalidCredential];
  [store saveDataWithCompletion:^(NSError* error) {
    EXPECT_TRUE(error == nil)
        << SysNSStringToUTF8([error localizedDescription]);
  }];
  EXPECT_EQ(store.credentials.count, 1u);

  // Create the migrator to be tested.
  CredentialProviderMigrator* migrator = [[CredentialProviderMigrator alloc]
      initWithUserDefaults:user_defaults_
                       key:store_key_
                      gaia:kDefaultGaia
             passwordStore:mock_store_
              passkeyStore:&test_passkey_model_];
  ASSERT_TRUE(migrator);

  histogram_tester_.ExpectBucketCount(
      "Passkeys.IOSMigration", PasskeysMigrationStatus::kInvalidPasskey, 0);

  // Start migration.
  base::test::TestFuture<CredentialMigrationResult> future;
  [migrator startMigrationWithCompletion:future.GetCallback()];
  CredentialMigrationResult result = future.Take();
  ASSERT_TRUE(result.has_value())
      << SysNSStringToUTF8(result.error().localizedDescription);
  EXPECT_THAT(*result, IsEmpty());

  histogram_tester_.ExpectBucketCount(
      "Passkeys.IOSMigration", PasskeysMigrationStatus::kInvalidPasskey, 1);

  // Reload temp store.
  store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  // Verify credentials are empty.
  EXPECT_EQ(store.credentials.count, 0u);

  // Verify that the credential is not migrated.
  EXPECT_THAT(
      test_passkey_model_.GetPasskeys(AnyRp(), ShadowedCredentials::kInclude),
      IsEmpty());
}

TEST_F(CredentialProviderMigratorTest, PasskeyMigrationUpdatesHidden) {
  UserDefaultsCredentialStore* store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];

  // `TestPasskeyCredential()` is created with hidden = NO.
  ArchivableCredential* credential = TestPasskeyCredential();
  [store addCredential:credential];
  [store saveDataWithCompletion:^(NSError* error) {
    EXPECT_TRUE(error == nil)
        << SysNSStringToUTF8([error localizedDescription]);
  }];
  EXPECT_EQ(store.credentials.count, 1u);

  // Create the migrator.
  CredentialProviderMigrator* migrator = [[CredentialProviderMigrator alloc]
      initWithUserDefaults:user_defaults_
                       key:store_key_
                      gaia:kDefaultGaia
             passwordStore:mock_store_
              passkeyStore:&test_passkey_model_];
  ASSERT_TRUE(migrator);

  histogram_tester_.ExpectBucketCount(
      "Passkeys.IOSMigration.SignalAction",
      PasskeysSignalMigrationAction::kPasskeyHidden, 0);

  // Start initial migration.
  base::test::TestFuture<CredentialMigrationResult> future;
  [migrator startMigrationWithCompletion:future.GetCallback()];
  CredentialMigrationResult result = future.Take();
  ASSERT_TRUE(result.has_value())
      << SysNSStringToUTF8(result.error().localizedDescription);
  EXPECT_THAT(*result, SizeIs(1));

  // Verify the passkey was migrated and is not hidden.
  std::vector<sync_pb::WebauthnCredentialSpecifics> passkeys =
      test_passkey_model_.GetPasskeys(AnyRp(), ShadowedCredentials::kInclude);
  EXPECT_THAT(passkeys, SizeIs(1));
  EXPECT_FALSE(passkeys[0].hidden());
  EXPECT_FALSE(passkeys[0].has_hidden_time());

  // Verify temporal store is empty.
  store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  EXPECT_EQ(store.credentials.count, 0u);

  // Add the same credential back to the store, but this time set `hidden: YES`.
  credential.hidden = YES;
  credential.hiddenTime = kDefaultLastUsedTime;
  [store addCredential:credential];
  [store saveDataWithCompletion:^(NSError* error) {
    EXPECT_TRUE(error == nil)
        << SysNSStringToUTF8([error localizedDescription]);
  }];
  EXPECT_EQ(store.credentials.count, 1u);

  // Start migration again.
  base::test::TestFuture<CredentialMigrationResult> update_future;

  migrator = [[CredentialProviderMigrator alloc]
      initWithUserDefaults:user_defaults_
                       key:store_key_
                      gaia:kDefaultGaia
             passwordStore:mock_store_
              passkeyStore:&test_passkey_model_];

  [migrator startMigrationWithCompletion:update_future.GetCallback()];
  CredentialMigrationResult update_result = update_future.Take();
  ASSERT_TRUE(update_result.has_value())
      << SysNSStringToUTF8(update_result.error().localizedDescription);
  EXPECT_THAT(*update_result, IsEmpty());

  // Verify temporal store is empty again.
  store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  EXPECT_EQ(store.credentials.count, 0u);

  // Verify we still have only 1 passkey, but it's hidden now.
  passkeys =
      test_passkey_model_.GetPasskeys(AnyRp(), ShadowedCredentials::kInclude);
  EXPECT_THAT(passkeys, SizeIs(1));
  EXPECT_TRUE(passkeys[0].hidden());
  EXPECT_EQ(passkeys[0].hidden_time(), kDefaultLastUsedTime);

  histogram_tester_.ExpectBucketCount(
      "Passkeys.IOSMigration.SignalAction",
      PasskeysSignalMigrationAction::kPasskeyHidden, 1);
}

// Tests that migrating a non-hidden credential restores an existing hidden
// passkey in the model.
TEST_F(CredentialProviderMigratorTest, PasskeyMigrationRestoresHiddenPasskey) {
  ArchivableCredential* credential = TestPasskeyCredential();
  credential.hidden = YES;
  sync_pb::WebauthnCredentialSpecifics passkey =
      PasskeyFromCredential(credential);
  test_passkey_model_.AddNewPasskeyForTesting(std::move(passkey));

  // Verify the passkey is initially hidden.
  std::vector<sync_pb::WebauthnCredentialSpecifics> passkeys =
      test_passkey_model_.GetPasskeys(AnyRp(), ShadowedCredentials::kInclude);
  ASSERT_THAT(passkeys, SizeIs(1));
  ASSERT_TRUE(passkeys[0].hidden());

  // Add the credential to the store with `hidden: NO`.
  UserDefaultsCredentialStore* store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  credential.hidden = NO;
  [store addCredential:credential];
  [store saveDataWithCompletion:^(NSError* error) {
    EXPECT_TRUE(error == nil)
        << SysNSStringToUTF8([error localizedDescription]);
  }];
  EXPECT_EQ(store.credentials.count, 1u);

  // Create the migrator.
  CredentialProviderMigrator* migrator = [[CredentialProviderMigrator alloc]
      initWithUserDefaults:user_defaults_
                       key:store_key_
                      gaia:kDefaultGaia
             passwordStore:mock_store_
              passkeyStore:&test_passkey_model_];
  ASSERT_TRUE(migrator);

  histogram_tester_.ExpectBucketCount(
      "Passkeys.IOSMigration.SignalAction",
      PasskeysSignalMigrationAction::kPasskeyRestored, 0);

  // Start migration.
  base::test::TestFuture<CredentialMigrationResult> future;
  [migrator startMigrationWithCompletion:future.GetCallback()];
  CredentialMigrationResult result = future.Take();
  ASSERT_TRUE(result.has_value())
      << SysNSStringToUTF8(result.error().localizedDescription);
  EXPECT_THAT(*result, IsEmpty());

  // Verify temporal store is empty.
  store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  EXPECT_EQ(store.credentials.count, 0u);

  // Verify passkey is restored (not hidden).
  passkeys =
      test_passkey_model_.GetPasskeys(AnyRp(), ShadowedCredentials::kInclude);
  EXPECT_THAT(passkeys, SizeIs(1));
  EXPECT_FALSE(passkeys[0].hidden());

  histogram_tester_.ExpectBucketCount(
      "Passkeys.IOSMigration.SignalAction",
      PasskeysSignalMigrationAction::kPasskeyRestored, 1);
}

TEST_F(CredentialProviderMigratorTest, PasskeyMigrationUpdatesUsername) {
  UserDefaultsCredentialStore* store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  ArchivableCredential* credential = TestPasskeyCredential();
  [store addCredential:credential];
  [store saveDataWithCompletion:^(NSError* error) {
    EXPECT_TRUE(error == nil)
        << SysNSStringToUTF8([error localizedDescription]);
  }];
  EXPECT_EQ(store.credentials.count, 1u);

  // Create the migrator and start the initial migration.
  CredentialProviderMigrator* migrator = [[CredentialProviderMigrator alloc]
      initWithUserDefaults:user_defaults_
                       key:store_key_
                      gaia:kDefaultGaia
             passwordStore:mock_store_
              passkeyStore:&test_passkey_model_];
  ASSERT_TRUE(migrator);

  histogram_tester_.ExpectBucketCount(
      "Passkeys.IOSMigration.SignalAction",
      PasskeysSignalMigrationAction::kPasskeyDetailsUpdated, 0);

  base::test::TestFuture<CredentialMigrationResult> future;
  [migrator startMigrationWithCompletion:future.GetCallback()];
  CredentialMigrationResult result = future.Take();
  ASSERT_TRUE(result.has_value())
      << SysNSStringToUTF8(result.error().localizedDescription);
  EXPECT_THAT(*result, SizeIs(1));

  // Verify the passkey was migrated and has the initial names.
  std::vector<sync_pb::WebauthnCredentialSpecifics> passkeys =
      test_passkey_model_.GetPasskeys(AnyRp(), ShadowedCredentials::kInclude);
  EXPECT_THAT(passkeys, SizeIs(1));
  EXPECT_EQ(passkeys[0].user_name(), SysNSStringToUTF8(kDefaultUsername));
  EXPECT_EQ(passkeys[0].user_display_name(),
            SysNSStringToUTF8(kDefaultUserDisplayName));

  // Verify temporal store is empty.
  store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  EXPECT_EQ(store.credentials.count, 0u);

  // Add the same credential with a new username.
  credential.username = @"newUsername";
  [store addCredential:credential];
  [store saveDataWithCompletion:^(NSError* error) {
    EXPECT_TRUE(error == nil)
        << SysNSStringToUTF8([error localizedDescription]);
  }];
  EXPECT_EQ(store.credentials.count, 1u);

  // Start migration again.
  base::test::TestFuture<CredentialMigrationResult> update_future;

  migrator = [[CredentialProviderMigrator alloc]
      initWithUserDefaults:user_defaults_
                       key:store_key_
                      gaia:kDefaultGaia
             passwordStore:mock_store_
              passkeyStore:&test_passkey_model_];

  [migrator startMigrationWithCompletion:update_future.GetCallback()];
  CredentialMigrationResult update_result = update_future.Take();
  ASSERT_TRUE(update_result.has_value())
      << SysNSStringToUTF8(update_result.error().localizedDescription);
  EXPECT_THAT(*update_result, IsEmpty());

  // Verify temporal store is empty again.
  store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  EXPECT_EQ(store.credentials.count, 0u);

  // Verify there is still 1 passkey, but with an updated username and the same
  // user display name.
  passkeys =
      test_passkey_model_.GetPasskeys(AnyRp(), ShadowedCredentials::kInclude);
  EXPECT_THAT(passkeys, SizeIs(1));
  EXPECT_EQ(passkeys[0].user_name(), "newUsername");
  EXPECT_EQ(passkeys[0].user_display_name(),
            SysNSStringToUTF8(kDefaultUserDisplayName));

  histogram_tester_.ExpectBucketCount(
      "Passkeys.IOSMigration.SignalAction",
      PasskeysSignalMigrationAction::kPasskeyDetailsUpdated, 1);
}

// Tests that credentials with a mismatching GAIA ID are ignored.
TEST_F(CredentialProviderMigratorTest, MigrationFiltersByGaiaID) {
  // Create temp store and add 2 credentials: 1 matching, 1 mismatching.
  UserDefaultsCredentialStore* store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  id<Credential> matchingCredential = TestPasswordCredential(kDefaultGaia);
  // Use unique identifiers for the mismatching credential.
  id<Credential> mismatchingCredential = [[ArchivableCredential alloc]
               initWithFavicon:nil
                          gaia:kMismatchingGaia
                      password:@"password"
                          rank:1
              recordIdentifier:@"recordIdentifier2"
             serviceIdentifier:@"http://www.beta.example.com"
                   serviceName:nil
      registryControlledDomain:nil
                      username:@"username2"
                          note:nil
                  lastUsedTime:0];
  [store addCredential:matchingCredential];
  [store addCredential:mismatchingCredential];
  [store saveDataWithCompletion:^(NSError* error) {
    EXPECT_TRUE(error == nil);
  }];
  EXPECT_EQ(store.credentials.count, 2u);

  // Create the migrator with the matching GAIA ID.
  CredentialProviderMigrator* migrator =
      [[CredentialProviderMigrator alloc] initWithUserDefaults:user_defaults_
                                                           key:store_key_
                                                          gaia:kDefaultGaia
                                                 passwordStore:mock_store_
                                                  passkeyStore:nil];

  // Start migration. Only the matching one should be migrated.
  PasswordForm expected = PasswordFormFromCredential(matchingCredential);
  EXPECT_CALL(*mock_store_, AddLogin(EqStoredCredential(expected), _));
  base::test::TestFuture<CredentialMigrationResult> future;
  [migrator startMigrationWithCompletion:future.GetCallback()];
  CredentialMigrationResult result = future.Take();
  ASSERT_TRUE(result.has_value());
  EXPECT_THAT(*result, IsEmpty());

  // Reload temp store.
  store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  // Verify only 1 credential remains (the mismatching one).
  EXPECT_EQ(store.credentials.count, 1u);
  EXPECT_NSEQ(store.credentials[0].gaia, kMismatchingGaia);
}

// Tests that credentials with a nil GAIA ID are migrated if the migrator's
// GAIA ID is also nil.
TEST_F(CredentialProviderMigratorTest, MigrationAllowsNilGaiaID) {
  UserDefaultsCredentialStore* store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  id<Credential> credential = TestPasswordCredential(nil);
  [store addCredential:credential];
  [store saveDataWithCompletion:^(NSError* error) {
    EXPECT_TRUE(error == nil);
  }];
  EXPECT_EQ(store.credentials.count, 1u);

  CredentialProviderMigrator* migrator =
      [[CredentialProviderMigrator alloc] initWithUserDefaults:user_defaults_
                                                           key:store_key_
                                                          gaia:nil
                                                 passwordStore:mock_store_
                                                  passkeyStore:nil];

  PasswordForm expected = PasswordFormFromCredential(credential);
  EXPECT_CALL(*mock_store_, AddLogin(EqStoredCredential(expected), _));
  base::test::TestFuture<CredentialMigrationResult> future;
  [migrator startMigrationWithCompletion:future.GetCallback()];
  CredentialMigrationResult result = future.Take();
  ASSERT_TRUE(result.has_value());
  EXPECT_THAT(*result, IsEmpty());

  store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  EXPECT_EQ(store.credentials.count, 0u);
}

// Tests that starting a second migration while one is already in progress
// returns `kCredentialProviderMigratorErrorAlreadyRunning`.
TEST_F(CredentialProviderMigratorTest, AlreadyRunningReturnsError) {
  CredentialProviderMigrator* migrator =
      [[CredentialProviderMigrator alloc] initWithUserDefaults:user_defaults_
                                                           key:store_key_
                                                          gaia:nil
                                                 passwordStore:mock_store_
                                                  passkeyStore:nil];

  base::test::TestFuture<CredentialMigrationResult> first_future;
  [migrator startMigrationWithCompletion:first_future.GetCallback()];

  base::test::TestFuture<CredentialMigrationResult> second_future;
  [migrator startMigrationWithCompletion:second_future.GetCallback()];
  CredentialMigrationResult second_result = second_future.Take();
  ASSERT_FALSE(second_result.has_value());
  EXPECT_NSEQ(second_result.error().domain,
              kCredentialProviderMigratorErrorDomain);
  EXPECT_EQ(second_result.error().code,
            kCredentialProviderMigratorErrorAlreadyRunning);

  CredentialMigrationResult first_result = first_future.Take();
  ASSERT_TRUE(first_result.has_value());
  EXPECT_THAT(*first_result, IsEmpty());
}

// Tests that migrating a mixed batch containing newly created passkeys, an
// update to an existing passkey, an invalid passkey, and a password returns
// only the newly created valid passkeys in `CredentialMigrationResult`.
TEST_F(CredentialProviderMigratorTest,
       MixedBatchReturnsOnlyNewlyCreatedPasskeys) {
  ArchivableCredential* existing_passkey = TestPasskeyCredential({
      .record_identifier = @"existing_record",
      .sync_id = TestDataFromString("syncIdExisting16"),
      .username = @"existing_user",
      .credential_id = TestDataFromString("credIdExisting16"),
  });
  test_passkey_model_.AddNewPasskeyForTesting(
      PasskeyFromCredential(existing_passkey));
  existing_passkey.lastUsedTime = kDefaultLastUsedTime + 50;

  ArchivableCredential* created_passkey_1 = TestPasskeyCredential({
      .record_identifier = @"created_record_1",
      .sync_id = TestDataFromString("syncIdCreated116"),
      .username = @"created_user_1",
      .credential_id = TestDataFromString("credIdCreated116"),
  });
  ArchivableCredential* created_passkey_2 = TestPasskeyCredential({
      .record_identifier = @"created_record_2",
      .sync_id = TestDataFromString("syncIdCreated216"),
      .username = @"created_user_2",
      .credential_id = TestDataFromString("credIdCreated216"),
  });
  ArchivableCredential* invalid_passkey = TestPasskeyCredential({
      .record_identifier = @"invalid_record",
      .sync_id = TestDataFromString("syncIdInvalid016"),
      .credential_id = TestDataFromString("credIdInvalid016"),
      .rp_id = nil,
  });
  ArchivableCredential* password_credential =
      TestPasswordCredential(kDefaultGaia);

  UserDefaultsCredentialStore* store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  [store addCredential:existing_passkey];
  [store addCredential:created_passkey_1];
  [store addCredential:invalid_passkey];
  [store addCredential:password_credential];
  [store addCredential:created_passkey_2];
  base::test::TestFuture<NSError*> save_future;
  [store
      saveDataWithCompletion:base::CallbackToBlock(save_future.GetCallback())];
  ASSERT_FALSE(save_future.Get());

  PasswordForm expected_password =
      PasswordFormFromCredential(password_credential);
  EXPECT_CALL(*mock_store_, AddLogin(EqStoredCredential(expected_password), _));

  CredentialProviderMigrator* migrator = [[CredentialProviderMigrator alloc]
      initWithUserDefaults:user_defaults_
                       key:store_key_
                      gaia:kDefaultGaia
             passwordStore:mock_store_
              passkeyStore:&test_passkey_model_];
  base::test::TestFuture<CredentialMigrationResult> migration_future;
  [migrator startMigrationWithCompletion:migration_future.GetCallback()];
  CredentialMigrationResult result = migration_future.Take();
  ASSERT_TRUE(result.has_value())
      << SysNSStringToUTF8(result.error().localizedDescription);
  ASSERT_THAT(*result, SizeIs(2));
  EXPECT_EQ("created_user_1", (*result)[0].user_name());
  EXPECT_EQ("created_user_2", (*result)[1].user_name());
}

// Tests that when `PasskeyModel` is not yet ready, passwords migrate
// immediately while passkeys wait until `PasskeyModel` becomes ready.
TEST_F(CredentialProviderMigratorTest,
       DefersPasskeysWhileMigratingPasswordsImmediately) {
  test_passkey_model_.SetReady(false);

  ArchivableCredential* password_credential =
      TestPasswordCredential(kDefaultGaia);
  ArchivableCredential* passkey_credential = TestPasskeyCredential({
      .record_identifier = @"passkey_record",
  });

  UserDefaultsCredentialStore* store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  [store addCredential:password_credential];
  [store addCredential:passkey_credential];
  base::test::TestFuture<NSError*> save_future;
  [store
      saveDataWithCompletion:base::CallbackToBlock(save_future.GetCallback())];
  ASSERT_FALSE(save_future.Get());

  PasswordForm expected_password =
      PasswordFormFromCredential(password_credential);
  EXPECT_CALL(*mock_store_, AddLogin(EqStoredCredential(expected_password), _));

  CredentialProviderMigrator* migrator = [[CredentialProviderMigrator alloc]
      initWithUserDefaults:user_defaults_
                       key:store_key_
                      gaia:kDefaultGaia
             passwordStore:mock_store_
              passkeyStore:&test_passkey_model_];
  base::test::TestFuture<CredentialMigrationResult> migration_future;
  [migrator startMigrationWithCompletion:migration_future.GetCallback()];

  testing::Mock::VerifyAndClearExpectations(mock_store_.get());
  EXPECT_FALSE(migration_future.IsReady());
  EXPECT_THAT(
      test_passkey_model_.GetPasskeys(AnyRp(), ShadowedCredentials::kInclude),
      IsEmpty());
  histogram_tester_.ExpectTotalCount("Passkeys.IOSMigration", 0);

  test_passkey_model_.SetReady(true);

  CredentialMigrationResult result = migration_future.Take();
  ASSERT_TRUE(result.has_value())
      << SysNSStringToUTF8(result.error().localizedDescription);
  ASSERT_THAT(*result, SizeIs(1));
  EXPECT_EQ(PasskeyFromCredential(passkey_credential).sync_id(),
            (*result)[0].sync_id());
  EXPECT_THAT(
      test_passkey_model_.GetPasskeys(AnyRp(), ShadowedCredentials::kInclude),
      SizeIs(1));
  histogram_tester_.ExpectUniqueSample(
      "Passkeys.IOSMigration", PasskeysMigrationStatus::kPasskeyCreated, 1);

  store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  EXPECT_EQ(0u, store.credentials.count);
}

// Tests that when no passkeys match the profile's GAIA ID, migration finishes
// without waiting for an unready `PasskeyModel`.
TEST_F(CredentialProviderMigratorTest,
       PasswordOnlyBatchDoesNotWaitForUnreadyPasskeyModel) {
  test_passkey_model_.SetReady(false);

  ArchivableCredential* password_credential =
      TestPasswordCredential(kDefaultGaia);
  ArchivableCredential* other_account_passkey = TestPasskeyCredential({
      .gaia = kMismatchingGaia,
      .record_identifier = @"other_passkey_record",
  });

  UserDefaultsCredentialStore* store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  [store addCredential:password_credential];
  [store addCredential:other_account_passkey];
  base::test::TestFuture<NSError*> save_future;
  [store
      saveDataWithCompletion:base::CallbackToBlock(save_future.GetCallback())];
  ASSERT_FALSE(save_future.Get());

  PasswordForm expected_password =
      PasswordFormFromCredential(password_credential);
  EXPECT_CALL(*mock_store_, AddLogin(EqStoredCredential(expected_password), _));

  CredentialProviderMigrator* migrator = [[CredentialProviderMigrator alloc]
      initWithUserDefaults:user_defaults_
                       key:store_key_
                      gaia:kDefaultGaia
             passwordStore:mock_store_
              passkeyStore:&test_passkey_model_];
  base::test::TestFuture<CredentialMigrationResult> migration_future;
  [migrator startMigrationWithCompletion:migration_future.GetCallback()];

  CredentialMigrationResult result = migration_future.Take();
  ASSERT_TRUE(result.has_value())
      << SysNSStringToUTF8(result.error().localizedDescription);
  EXPECT_THAT(*result, IsEmpty());

  store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  ASSERT_EQ(1u, store.credentials.count);
  EXPECT_NSEQ(kMismatchingGaia, store.credentials[0].gaia);
}

// Tests that when `PasskeyModel` fails initialization while passkeys are
// deferred, completed password removals are persisted while unmigrated passkeys
// remain in the temporal store.
TEST_F(CredentialProviderMigratorTest,
       PasskeyModelFailedInitializationPersistsPasswordsAndPreservesPasskeys) {
  test_passkey_model_.SetReady(false);

  ArchivableCredential* password_credential =
      TestPasswordCredential(kDefaultGaia);
  ArchivableCredential* passkey_credential = TestPasskeyCredential({
      .record_identifier = @"passkey_record",
  });

  UserDefaultsCredentialStore* store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  [store addCredential:password_credential];
  [store addCredential:passkey_credential];
  base::test::TestFuture<NSError*> save_future;
  [store
      saveDataWithCompletion:base::CallbackToBlock(save_future.GetCallback())];
  ASSERT_FALSE(save_future.Get());

  PasswordForm expected_password =
      PasswordFormFromCredential(password_credential);
  EXPECT_CALL(*mock_store_, AddLogin(EqStoredCredential(expected_password), _));

  CredentialProviderMigrator* migrator = [[CredentialProviderMigrator alloc]
      initWithUserDefaults:user_defaults_
                       key:store_key_
                      gaia:kDefaultGaia
             passwordStore:mock_store_
              passkeyStore:&test_passkey_model_];
  base::test::TestFuture<CredentialMigrationResult> migration_future;
  [migrator startMigrationWithCompletion:migration_future.GetCallback()];

  testing::Mock::VerifyAndClearExpectations(mock_store_.get());
  EXPECT_FALSE(migration_future.IsReady());

  test_passkey_model_.SetReady(false);

  CredentialMigrationResult result = migration_future.Take();
  ASSERT_TRUE(result.has_value())
      << SysNSStringToUTF8(result.error().localizedDescription);
  EXPECT_THAT(*result, IsEmpty());
  EXPECT_THAT(
      test_passkey_model_.GetPasskeys(AnyRp(), ShadowedCredentials::kInclude),
      IsEmpty());
  histogram_tester_.ExpectTotalCount("Passkeys.IOSMigration", 0);

  store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  ASSERT_EQ(1u, store.credentials.count);
  EXPECT_TRUE([store.credentials[0] isPasskey]);
  EXPECT_NSEQ(@"passkey_record", store.credentials[0].recordIdentifier);
}

// Tests that `PasskeyModel` shutting down while passkey migration is deferred
// persists password removals, preserves unmigrated passkeys, and runs
// completion once.
TEST_F(CredentialProviderMigratorTest,
       PasskeyModelShutdownDuringDeferredMigrationCompletesCleanly) {
  auto passkey_model = std::make_unique<webauthn::TestPasskeyModel>();
  passkey_model->SetReady(false);

  ArchivableCredential* password_credential =
      TestPasswordCredential(kDefaultGaia);
  ArchivableCredential* passkey_credential = TestPasskeyCredential({
      .record_identifier = @"passkey_record",
  });

  UserDefaultsCredentialStore* store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  [store addCredential:password_credential];
  [store addCredential:passkey_credential];
  base::test::TestFuture<NSError*> save_future;
  [store
      saveDataWithCompletion:base::CallbackToBlock(save_future.GetCallback())];
  ASSERT_FALSE(save_future.Get());

  PasswordForm expected_password =
      PasswordFormFromCredential(password_credential);
  EXPECT_CALL(*mock_store_, AddLogin(EqStoredCredential(expected_password), _));

  CredentialProviderMigrator* migrator = [[CredentialProviderMigrator alloc]
      initWithUserDefaults:user_defaults_
                       key:store_key_
                      gaia:kDefaultGaia
             passwordStore:mock_store_
              passkeyStore:passkey_model.get()];
  base::test::TestFuture<CredentialMigrationResult> migration_future;
  [migrator startMigrationWithCompletion:migration_future.GetCallback()];

  testing::Mock::VerifyAndClearExpectations(mock_store_.get());
  EXPECT_FALSE(migration_future.IsReady());

  passkey_model.reset();

  CredentialMigrationResult result = migration_future.Take();
  ASSERT_TRUE(result.has_value())
      << SysNSStringToUTF8(result.error().localizedDescription);
  EXPECT_THAT(*result, IsEmpty());

  store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  ASSERT_EQ(1u, store.credentials.count);
  EXPECT_TRUE([store.credentials[0] isPasskey]);
}

// Tests that if `PasskeyModel` shuts down after signalling readiness but before
// the posted passkey import task executes, migration unwinds safely without
// dereferencing the destroyed `PasskeyModel`.
TEST_F(CredentialProviderMigratorTest,
       PasskeyModelShutdownBeforePostedReadyTaskRunsUnwindsWithoutUAF) {
  auto passkey_model = std::make_unique<webauthn::TestPasskeyModel>();
  passkey_model->SetReady(false);

  ArchivableCredential* passkey_credential = TestPasskeyCredential({
      .record_identifier = @"passkey_record",
  });

  UserDefaultsCredentialStore* store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  [store addCredential:passkey_credential];
  base::test::TestFuture<NSError*> save_future;
  [store
      saveDataWithCompletion:base::CallbackToBlock(save_future.GetCallback())];
  ASSERT_FALSE(save_future.Get());

  CredentialProviderMigrator* migrator = [[CredentialProviderMigrator alloc]
      initWithUserDefaults:user_defaults_
                       key:store_key_
                      gaia:kDefaultGaia
             passwordStore:mock_store_
              passkeyStore:passkey_model.get()];
  base::test::TestFuture<CredentialMigrationResult> migration_future;
  [migrator startMigrationWithCompletion:migration_future.GetCallback()];

  passkey_model->SetReady(true);
  passkey_model.reset();

  CredentialMigrationResult result = migration_future.Take();
  ASSERT_TRUE(result.has_value())
      << SysNSStringToUTF8(result.error().localizedDescription);
  EXPECT_THAT(*result, IsEmpty());

  store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  ASSERT_EQ(1u, store.credentials.count);
  EXPECT_NSEQ(@"passkey_record", store.credentials[0].recordIdentifier);
}

// Tests that a migrator keeps observing `PasskeyModel` after a migration
// completes, so restarting it after `PasskeyModel` shuts down completes without
// touching the destroyed `PasskeyModel`.
TEST_F(CredentialProviderMigratorTest,
       RestartAfterPasskeyModelShutdownBetweenMigrationsCompletesCleanly) {
  auto passkey_model = std::make_unique<webauthn::TestPasskeyModel>();
  CredentialProviderMigrator* migrator = [[CredentialProviderMigrator alloc]
      initWithUserDefaults:user_defaults_
                       key:store_key_
                      gaia:kDefaultGaia
             passwordStore:mock_store_
              passkeyStore:passkey_model.get()];
  base::test::TestFuture<CredentialMigrationResult> first_future;
  [migrator startMigrationWithCompletion:first_future.GetCallback()];
  ASSERT_TRUE(first_future.Take().has_value());

  passkey_model.reset();

  UserDefaultsCredentialStore* store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  [store addCredential:TestPasskeyCredential({
                           .record_identifier = @"passkey_record",
                       })];
  base::test::TestFuture<NSError*> save_future;
  [store
      saveDataWithCompletion:base::CallbackToBlock(save_future.GetCallback())];
  ASSERT_FALSE(save_future.Get());

  base::test::TestFuture<CredentialMigrationResult> second_future;
  [migrator startMigrationWithCompletion:second_future.GetCallback()];
  CredentialMigrationResult result = second_future.Take();
  ASSERT_TRUE(result.has_value())
      << SysNSStringToUTF8(result.error().localizedDescription);
  EXPECT_THAT(*result, IsEmpty());

  store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  ASSERT_EQ(1u, store.credentials.count);
  EXPECT_NSEQ(@"passkey_record", store.credentials[0].recordIdentifier);
}

// Tests that credentials written to `NSUserDefaults` while passkeys are waiting
// on `PasskeyModel` readiness are not clobbered by a stale snapshot, and that
// `-checkForNewCredentials` migrates newly added passwords immediately during
// the wait.
TEST_F(CredentialProviderMigratorTest,
       DeferredPasskeyWaitPreservesConcurrentWritesAndMigratesNewPasswords) {
  test_passkey_model_.SetReady(false);

  ArchivableCredential* initial_passkey = TestPasskeyCredential({
      .record_identifier = @"initial_passkey_record",
  });

  UserDefaultsCredentialStore* store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  [store addCredential:initial_passkey];
  base::test::TestFuture<NSError*> save_future;
  [store
      saveDataWithCompletion:base::CallbackToBlock(save_future.GetCallback())];
  ASSERT_FALSE(save_future.Get());

  CredentialProviderMigrator* migrator = [[CredentialProviderMigrator alloc]
      initWithUserDefaults:user_defaults_
                       key:store_key_
                      gaia:kDefaultGaia
             passwordStore:mock_store_
              passkeyStore:&test_passkey_model_];
  base::test::TestFuture<CredentialMigrationResult> migration_future;
  [migrator startMigrationWithCompletion:migration_future.GetCallback()];
  ASSERT_FALSE(migration_future.IsReady());

  // Simulate the CPE writing both a password for this account and a passkey for
  // another account while `test_passkey_model_` is still initializing.
  ArchivableCredential* concurrent_password =
      TestPasswordCredential(kDefaultGaia);
  ArchivableCredential* other_account_passkey = TestPasskeyCredential({
      .gaia = kMismatchingGaia,
      .record_identifier = @"other_account_passkey_record",
  });
  UserDefaultsCredentialStore* cpe_store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  [cpe_store addCredential:concurrent_password];
  [cpe_store addCredential:other_account_passkey];
  base::test::TestFuture<NSError*> cpe_save_future;
  [cpe_store saveDataWithCompletion:base::CallbackToBlock(
                                        cpe_save_future.GetCallback())];
  ASSERT_FALSE(cpe_save_future.Get());

  PasswordForm expected_password =
      PasswordFormFromCredential(concurrent_password);
  EXPECT_CALL(*mock_store_, AddLogin(EqStoredCredential(expected_password), _));

  [migrator checkForNewCredentials];
  testing::Mock::VerifyAndClearExpectations(mock_store_.get());
  EXPECT_FALSE(migration_future.IsReady());

  // Fail initialization: neither `initial_passkey` nor `other_account_passkey`
  // should be lost, while `concurrent_password` was already migrated and
  // removed.
  test_passkey_model_.SetReady(false);

  CredentialMigrationResult result = migration_future.Take();
  ASSERT_TRUE(result.has_value())
      << SysNSStringToUTF8(result.error().localizedDescription);
  EXPECT_THAT(*result, IsEmpty());

  store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  EXPECT_EQ(2u, store.credentials.count);
  EXPECT_TRUE([store credentialWithRecordIdentifier:@"initial_passkey_record"]);
  EXPECT_TRUE(
      [store credentialWithRecordIdentifier:@"other_account_passkey_record"]);
}

// Tests that `TemporalStoreSerializer` serializes concurrent
// `CredentialProviderMigrator` instances sharing `(user_defaults_, store_key_)`
// without clobbering updates, and that `PasskeyModel` shutdown or
// initialization failure while a second or third migrator is queued behind the
// first unwinds safely without losing passwords or hanging completion.
TEST_F(CredentialProviderMigratorTest,
       ConcurrentMigratorsSerializeStorePassesAndHandleQueuedShutdownAndFail) {
  NSString* const gaia_1 = @"gaia_account_1";
  NSString* const gaia_2 = @"gaia_account_2";
  NSString* const gaia_3 = @"gaia_account_3";

  ArchivableCredential* passkey_1 = TestPasskeyCredential({
      .gaia = gaia_1,
      .record_identifier = @"passkey_1",
      .sync_id = TestDataFromString("syncIdAccount116"),
      .credential_id = TestDataFromString("credIdAccount116"),
  });
  ArchivableCredential* password_2 =
      [[ArchivableCredential alloc] initWithFavicon:nil
                                               gaia:gaia_2
                                           password:@"pw_2"
                                               rank:1
                                   recordIdentifier:@"password_2"
                                  serviceIdentifier:@"https://two.example.com"
                                        serviceName:nil
                           registryControlledDomain:nil
                                           username:@"user_2"
                                               note:nil
                                       lastUsedTime:0];
  ArchivableCredential* passkey_2 = TestPasskeyCredential({
      .gaia = gaia_2,
      .record_identifier = @"passkey_2",
      .sync_id = TestDataFromString("syncIdAccount216"),
      .credential_id = TestDataFromString("credIdAccount216"),
  });
  ArchivableCredential* password_3 =
      [[ArchivableCredential alloc] initWithFavicon:nil
                                               gaia:gaia_3
                                           password:@"pw_3"
                                               rank:1
                                   recordIdentifier:@"password_3"
                                  serviceIdentifier:@"https://three.example.com"
                                        serviceName:nil
                           registryControlledDomain:nil
                                           username:@"user_3"
                                               note:nil
                                       lastUsedTime:0];
  ArchivableCredential* passkey_3 = TestPasskeyCredential({
      .gaia = gaia_3,
      .record_identifier = @"passkey_3",
      .sync_id = TestDataFromString("syncIdAccount316"),
      .credential_id = TestDataFromString("credIdAccount316"),
  });

  UserDefaultsCredentialStore* store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  [store addCredential:passkey_1];
  [store addCredential:password_2];
  [store addCredential:passkey_2];
  [store addCredential:password_3];
  [store addCredential:passkey_3];
  base::test::TestFuture<NSError*> save_future;
  [store
      saveDataWithCompletion:base::CallbackToBlock(save_future.GetCallback())];
  ASSERT_FALSE(save_future.Get());

  webauthn::TestPasskeyModel passkey_model_1;
  auto passkey_model_2 = std::make_unique<webauthn::TestPasskeyModel>();
  passkey_model_2->SetReady(false);
  webauthn::TestPasskeyModel passkey_model_3;
  passkey_model_3.SetReady(false);

  auto mock_store_2 =
      base::MakeRefCounted<testing::NiceMock<MockPasswordStoreInterface>>();
  auto mock_store_3 =
      base::MakeRefCounted<testing::NiceMock<MockPasswordStoreInterface>>();

  EXPECT_CALL(*mock_store_2, AddLogin).Times(0);
  PasswordForm expected_password_3 = PasswordFormFromCredential(password_3);
  EXPECT_CALL(*mock_store_3,
              AddLogin(EqStoredCredential(expected_password_3), _));

  CredentialProviderMigrator* migrator_1 = [[CredentialProviderMigrator alloc]
      initWithUserDefaults:user_defaults_
                       key:store_key_
                      gaia:gaia_1
             passwordStore:mock_store_
              passkeyStore:&passkey_model_1];
  CredentialProviderMigrator* migrator_2 = [[CredentialProviderMigrator alloc]
      initWithUserDefaults:user_defaults_
                       key:store_key_
                      gaia:gaia_2
             passwordStore:mock_store_2
              passkeyStore:passkey_model_2.get()];
  CredentialProviderMigrator* migrator_3 = [[CredentialProviderMigrator alloc]
      initWithUserDefaults:user_defaults_
                       key:store_key_
                      gaia:gaia_3
             passwordStore:mock_store_3
              passkeyStore:&passkey_model_3];

  base::test::TestFuture<CredentialMigrationResult> future_1;
  base::test::TestFuture<CredentialMigrationResult> future_2;
  base::test::TestFuture<CredentialMigrationResult> future_3;

  // `migrator_1` begins saving immediately, leaving `migrator_2` and
  // `migrator_3` queued in `TemporalStoreSerializer`.
  [migrator_1 startMigrationWithCompletion:future_1.GetCallback()];
  [migrator_2 startMigrationWithCompletion:future_2.GetCallback()];
  [migrator_3 startMigrationWithCompletion:future_3.GetCallback()];

  // Shut down `passkey_model_2` and fail `passkey_model_3` while both are still
  // queued behind `migrator_1`'s in-flight save.
  passkey_model_2.reset();
  passkey_model_3.SetReady(false);

  CredentialMigrationResult result_1 = future_1.Take();
  CredentialMigrationResult result_2 = future_2.Take();
  CredentialMigrationResult result_3 = future_3.Take();
  ASSERT_TRUE(result_1.has_value());
  ASSERT_THAT(*result_1, SizeIs(1));
  EXPECT_EQ(PasskeyFromCredential(passkey_1).sync_id(),
            (*result_1)[0].sync_id());
  ASSERT_TRUE(result_2.has_value());
  EXPECT_THAT(*result_2, IsEmpty());
  ASSERT_TRUE(result_3.has_value());
  EXPECT_THAT(*result_3, IsEmpty());

  // `passkey_1` and `password_3` were migrated and removed, while `password_2`,
  // `passkey_2`, and `passkey_3` remain preserved in `NSUserDefaults`.
  store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  EXPECT_EQ(3u, store.credentials.count);
  EXPECT_TRUE([store credentialWithRecordIdentifier:@"password_2"]);
  EXPECT_TRUE([store credentialWithRecordIdentifier:@"passkey_2"]);
  EXPECT_TRUE([store credentialWithRecordIdentifier:@"passkey_3"]);
}

// Tests that calling `-checkForNewCredentials` while a temporal-store save is
// in flight schedules a follow-up pass without losing passkeys created in the
// earlier pass, and that `-cancelPendingMigration` cancels a deferred passkey
// wait cleanly.
TEST_F(CredentialProviderMigratorTest,
       FollowUpPassPreservesCreatedPasskeysAndCancelStopsDeferredWait) {
  ArchivableCredential* passkey_1 = TestPasskeyCredential({
      .record_identifier = @"passkey_1",
      .sync_id = TestDataFromString("syncIdCreated116"),
      .credential_id = TestDataFromString("credIdCreated116"),
  });

  UserDefaultsCredentialStore* store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  [store addCredential:passkey_1];
  base::test::TestFuture<NSError*> save_future;
  [store
      saveDataWithCompletion:base::CallbackToBlock(save_future.GetCallback())];
  ASSERT_FALSE(save_future.Get());

  CredentialProviderMigrator* migrator = [[CredentialProviderMigrator alloc]
      initWithUserDefaults:user_defaults_
                       key:store_key_
                      gaia:kDefaultGaia
             passwordStore:mock_store_
              passkeyStore:&test_passkey_model_];
  base::test::TestFuture<CredentialMigrationResult> migration_future;
  [migrator startMigrationWithCompletion:migration_future.GetCallback()];

  // Trigger a follow-up pass while Pass 1's `saveDataWithCompletion:` is still
  // in flight (`_passState == kSaving`).
  ASSERT_FALSE(migration_future.IsReady());
  [migrator checkForNewCredentials];

  CredentialMigrationResult result = migration_future.Take();
  ASSERT_TRUE(result.has_value());
  ASSERT_THAT(*result, SizeIs(1));
  EXPECT_EQ(PasskeyFromCredential(passkey_1).sync_id(), (*result)[0].sync_id());

  // Now verify `-cancelPendingMigration` unwinds a deferred `PasskeyModel` wait
  // while leaving unmigrated passkeys in `NSUserDefaults`.
  test_passkey_model_.SetReady(false);
  ArchivableCredential* deferred_passkey = TestPasskeyCredential({
      .record_identifier = @"deferred_passkey",
      .sync_id = TestDataFromString("syncIdDeferred16"),
      .credential_id = TestDataFromString("credIdDeferred16"),
  });
  store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  [store addCredential:deferred_passkey];
  base::test::TestFuture<NSError*> deferred_save_future;
  [store saveDataWithCompletion:base::CallbackToBlock(
                                    deferred_save_future.GetCallback())];
  ASSERT_FALSE(deferred_save_future.Get());

  CredentialProviderMigrator* deferred_migrator =
      [[CredentialProviderMigrator alloc]
          initWithUserDefaults:user_defaults_
                           key:store_key_
                          gaia:kDefaultGaia
                 passwordStore:mock_store_
                  passkeyStore:&test_passkey_model_];
  base::test::TestFuture<CredentialMigrationResult> deferred_future;
  [deferred_migrator
      startMigrationWithCompletion:deferred_future.GetCallback()];
  ASSERT_FALSE(deferred_future.IsReady());

  [deferred_migrator cancelPendingMigration];
  CredentialMigrationResult cancelled_result = deferred_future.Take();
  ASSERT_TRUE(cancelled_result.has_value());
  EXPECT_THAT(*cancelled_result, IsEmpty());

  store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  ASSERT_EQ(1u, store.credentials.count);
  EXPECT_NSEQ(@"deferred_passkey", store.credentials[0].recordIdentifier);
}

// Tests that pending updates for a passkey that has already been shadowed in
// `PasskeyModel` are evicted from the temporal store without mutating the
// shadowed passkey, creating a duplicate, or recording migration metrics.
TEST_F(CredentialProviderMigratorTest,
       ShadowedPasskeyUpdateIsEvictedWithoutMutatingModel) {
  ArchivableCredential* shadowed_credential = TestPasskeyCredential({
      .record_identifier = @"shadowed_record",
      .sync_id = TestDataFromString("syncIdShadowed16"),
      .username = @"initial_user",
      .credential_id = TestDataFromString("credIdShadowed16"),
  });
  sync_pb::WebauthnCredentialSpecifics initial_shadowed_passkey =
      PasskeyFromCredential(shadowed_credential);
  test_passkey_model_.AddNewPasskeyForTesting(initial_shadowed_passkey);

  // Create a newer passkey for the same `(rp_id, user_id)` so
  // `shadowed_credential` becomes shadowed in `test_passkey_model_`.
  ArchivableCredential* newer_credential = TestPasskeyCredential({
      .record_identifier = @"newer_record",
      .sync_id = TestDataFromString("syncIdNewer_0016"),
      .username = @"newer_user",
      .credential_id = TestDataFromString("credIdNewer_0016"),
  });
  sync_pb::WebauthnCredentialSpecifics newer_passkey =
      PasskeyFromCredential(newer_credential);
  test_passkey_model_.CreatePasskey(newer_passkey);

  ASSERT_TRUE(test_passkey_model_.GetAllSyncIds().contains(
      initial_shadowed_passkey.sync_id()));
  ASSERT_FALSE(test_passkey_model_
                   .GetPasskey(AnyRp(),
                               initial_shadowed_passkey.credential_id(),
                               ShadowedCredentials::kExclude)
                   .has_value());

  // Stage stale updates (hidden state, username, and timestamp) against the
  // shadowed passkey in the temporal store.
  shadowed_credential.hidden = YES;
  shadowed_credential.hiddenTime = kDefaultLastUsedTime;
  shadowed_credential.username = @"updated_shadowed_user";
  shadowed_credential.lastUsedTime = kDefaultLastUsedTime + 100;

  UserDefaultsCredentialStore* store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  [store addCredential:shadowed_credential];
  base::test::TestFuture<NSError*> save_future;
  [store
      saveDataWithCompletion:base::CallbackToBlock(save_future.GetCallback())];
  ASSERT_FALSE(save_future.Get());

  CredentialProviderMigrator* migrator = [[CredentialProviderMigrator alloc]
      initWithUserDefaults:user_defaults_
                       key:store_key_
                      gaia:kDefaultGaia
             passwordStore:mock_store_
              passkeyStore:&test_passkey_model_];
  base::test::TestFuture<CredentialMigrationResult> migration_future;
  [migrator startMigrationWithCompletion:migration_future.GetCallback()];
  CredentialMigrationResult result = migration_future.Take();
  ASSERT_TRUE(result.has_value())
      << SysNSStringToUTF8(result.error().localizedDescription);
  EXPECT_THAT(*result, IsEmpty());

  // The stale shadowed update was evicted from `NSUserDefaults`.
  store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  EXPECT_EQ(0u, store.credentials.count);

  // Neither the shadowed passkey nor the active passkey was mutated or
  // duplicated, and no migration histograms were emitted.
  EXPECT_THAT(
      test_passkey_model_.GetPasskeys(AnyRp(), ShadowedCredentials::kInclude),
      SizeIs(2));
  std::optional<sync_pb::WebauthnCredentialSpecifics> stored_shadowed =
      test_passkey_model_.GetPasskey(AnyRp(),
                                     initial_shadowed_passkey.credential_id(),
                                     ShadowedCredentials::kInclude);
  ASSERT_TRUE(stored_shadowed.has_value());
  EXPECT_FALSE(stored_shadowed->hidden());
  EXPECT_EQ("initial_user", stored_shadowed->user_name());
  EXPECT_EQ(kDefaultLastUsedTime,
            stored_shadowed->last_used_time_windows_epoch_micros());
  std::optional<sync_pb::WebauthnCredentialSpecifics> stored_active =
      test_passkey_model_.GetPasskey(AnyRp(), newer_passkey.credential_id(),
                                     ShadowedCredentials::kExclude);
  ASSERT_TRUE(stored_active.has_value());
  EXPECT_FALSE(stored_active->hidden());
  EXPECT_EQ("newer_user", stored_active->user_name());
  EXPECT_EQ(kDefaultLastUsedTime,
            stored_active->last_used_time_windows_epoch_micros());
  histogram_tester_.ExpectTotalCount("Passkeys.IOSMigration", 0);
  histogram_tester_.ExpectTotalCount("Passkeys.IOSMigration.SignalAction", 0);
}

// Tests that in a single multi-credential batch, newly created passkeys are
// imported in chronological order before existing-passkey updates so newer
// creations shadow older ones and stale updates to newly shadowed passkeys are
// suppressed and evicted.
TEST_F(CredentialProviderMigratorTest,
       SameBatchOrdersCreationsChronologicallyBeforeShadowedUpdates) {
  ArchivableCredential* existing_credential = TestPasskeyCredential({
      .record_identifier = @"a_existing_record",
      .sync_id = TestDataFromString("syncIdExisting16"),
      .username = @"initial_user",
      .credential_id = TestDataFromString("credIdExisting16"),
      .creation_time = 1000,
  });
  sync_pb::WebauthnCredentialSpecifics initial_existing_passkey =
      PasskeyFromCredential(existing_credential);
  test_passkey_model_.AddNewPasskeyForTesting(initial_existing_passkey);

  // Stage a stale update to `existing_credential` alongside two new passkeys
  // for the same `(rp_id, user_id)` added in reverse chronological order so
  // unsorted dictionary iteration would reverse-shadow or mutate the superseded
  // passkey.
  existing_credential.hidden = YES;
  existing_credential.hiddenTime = kDefaultLastUsedTime;
  existing_credential.username = @"stale_updated_user";
  existing_credential.lastUsedTime = kDefaultLastUsedTime + 200;

  ArchivableCredential* created_newer = TestPasskeyCredential({
      .record_identifier = @"b_created_newer",
      .sync_id = TestDataFromString("syncIdCreatedN16"),
      .username = @"created_newer_user",
      .credential_id = TestDataFromString("credIdCreatedN16"),
      .creation_time = 3000,
  });
  ArchivableCredential* created_older = TestPasskeyCredential({
      .record_identifier = @"z_created_older",
      .sync_id = TestDataFromString("syncIdCreatedO16"),
      .username = @"created_older_user",
      .credential_id = TestDataFromString("credIdCreatedO16"),
      .creation_time = 2000,
  });

  UserDefaultsCredentialStore* store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  [store addCredential:existing_credential];
  [store addCredential:created_newer];
  [store addCredential:created_older];
  base::test::TestFuture<NSError*> save_future;
  [store
      saveDataWithCompletion:base::CallbackToBlock(save_future.GetCallback())];
  ASSERT_FALSE(save_future.Get());

  CredentialProviderMigrator* migrator = [[CredentialProviderMigrator alloc]
      initWithUserDefaults:user_defaults_
                       key:store_key_
                      gaia:kDefaultGaia
             passwordStore:mock_store_
              passkeyStore:&test_passkey_model_];
  base::test::TestFuture<CredentialMigrationResult> migration_future;
  [migrator startMigrationWithCompletion:migration_future.GetCallback()];
  CredentialMigrationResult result = migration_future.Take();
  ASSERT_TRUE(result.has_value());
  ASSERT_THAT(*result, SizeIs(2));
  EXPECT_EQ("created_older_user", (*result)[0].user_name());
  EXPECT_EQ("created_newer_user", (*result)[1].user_name());

  store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  EXPECT_EQ(0u, store.credentials.count);

  // Only `created_newer` remains active after chronological import, and
  // `existing_credential` was not mutated before or after being shadowed.
  EXPECT_THAT(
      test_passkey_model_.GetPasskeys(AnyRp(), ShadowedCredentials::kInclude),
      SizeIs(3));
  std::vector<sync_pb::WebauthnCredentialSpecifics> active_passkeys =
      test_passkey_model_.GetPasskeys(AnyRp(), ShadowedCredentials::kExclude);
  ASSERT_THAT(active_passkeys, SizeIs(1));
  EXPECT_EQ("created_newer_user", active_passkeys[0].user_name());

  std::optional<sync_pb::WebauthnCredentialSpecifics> stored_existing =
      test_passkey_model_.GetPasskey(AnyRp(),
                                     initial_existing_passkey.credential_id(),
                                     ShadowedCredentials::kInclude);
  ASSERT_TRUE(stored_existing.has_value());
  EXPECT_FALSE(stored_existing->hidden());
  EXPECT_EQ("initial_user", stored_existing->user_name());
  EXPECT_EQ(kDefaultLastUsedTime,
            stored_existing->last_used_time_windows_epoch_micros());
  histogram_tester_.ExpectUniqueSample(
      "Passkeys.IOSMigration", PasskeysMigrationStatus::kPasskeyCreated, 2);
  histogram_tester_.ExpectTotalCount("Passkeys.IOSMigration.SignalAction", 0);
}

// Tests that when `PasskeyModel::UpdatePasskey` rejects a non-user Signal API
// username update because `edited_by_user()` is true, the credential is still
// evicted from the temporal store without logging `kPasskeyDetailsUpdated`.
TEST_F(CredentialProviderMigratorTest,
       UserEditedPasskeyRejectsSignalUpdateWithoutLoggingMetric) {
  ArchivableCredential* credential = TestPasskeyCredential({
      .record_identifier = @"edited_record",
      .username = @"cpe_cached_username",
  });
  sync_pb::WebauthnCredentialSpecifics stored_passkey =
      PasskeyFromCredential(credential);
  stored_passkey.set_user_name("user_edited_username");
  stored_passkey.set_edited_by_user(true);
  test_passkey_model_.AddNewPasskeyForTesting(stored_passkey);

  credential.username = @"signal_api_username";
  UserDefaultsCredentialStore* store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  [store addCredential:credential];
  base::test::TestFuture<NSError*> save_future;
  [store
      saveDataWithCompletion:base::CallbackToBlock(save_future.GetCallback())];
  ASSERT_FALSE(save_future.Get());

  CredentialProviderMigrator* migrator = [[CredentialProviderMigrator alloc]
      initWithUserDefaults:user_defaults_
                       key:store_key_
                      gaia:kDefaultGaia
             passwordStore:mock_store_
              passkeyStore:&test_passkey_model_];
  base::test::TestFuture<CredentialMigrationResult> migration_future;
  [migrator startMigrationWithCompletion:migration_future.GetCallback()];
  CredentialMigrationResult result = migration_future.Take();
  ASSERT_TRUE(result.has_value());
  EXPECT_THAT(*result, IsEmpty());

  store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  EXPECT_EQ(0u, store.credentials.count);

  std::optional<sync_pb::WebauthnCredentialSpecifics> after_passkey =
      test_passkey_model_.GetPasskey(AnyRp(), stored_passkey.credential_id(),
                                     ShadowedCredentials::kExclude);
  ASSERT_TRUE(after_passkey.has_value());
  EXPECT_EQ("user_edited_username", after_passkey->user_name());
  histogram_tester_.ExpectTotalCount("Passkeys.IOSMigration", 0);
  histogram_tester_.ExpectTotalCount("Passkeys.IOSMigration.SignalAction", 0);
}

// Tests that when two temporal-store entries in the same batch share a `syncId`
// that is not yet in `PasskeyModel`, the chronologically first entry creates
// the passkey while the second entry is routed to `pendingUpdates` and both
// `recordIdentifier`s are evicted from `NSUserDefaults`.
TEST_F(CredentialProviderMigratorTest,
       DuplicateSyncIdInSameBatchRoutesSecondEntryToUpdate) {
  NSData* shared_sync_id = TestDataFromString("syncIdDuplicate1");
  NSData* shared_credential_id = TestDataFromString("credIdDuplicate1");

  ArchivableCredential* first_entry = TestPasskeyCredential({
      .record_identifier = @"first_dup_record",
      .sync_id = shared_sync_id,
      .username = @"initial_dup_user",
      .credential_id = shared_credential_id,
      .creation_time = 1000,
  });
  ArchivableCredential* second_entry = TestPasskeyCredential({
      .record_identifier = @"second_dup_record",
      .sync_id = shared_sync_id,
      .username = @"updated_dup_user",
      .credential_id = shared_credential_id,
      .creation_time = 2000,
  });

  UserDefaultsCredentialStore* store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  [store addCredential:second_entry];
  [store addCredential:first_entry];
  base::test::TestFuture<NSError*> save_future;
  [store
      saveDataWithCompletion:base::CallbackToBlock(save_future.GetCallback())];
  ASSERT_FALSE(save_future.Get());

  CredentialProviderMigrator* migrator = [[CredentialProviderMigrator alloc]
      initWithUserDefaults:user_defaults_
                       key:store_key_
                      gaia:kDefaultGaia
             passwordStore:mock_store_
              passkeyStore:&test_passkey_model_];
  base::test::TestFuture<CredentialMigrationResult> migration_future;
  [migrator startMigrationWithCompletion:migration_future.GetCallback()];
  CredentialMigrationResult result = migration_future.Take();
  ASSERT_TRUE(result.has_value());
  ASSERT_THAT(*result, SizeIs(1));
  EXPECT_EQ("initial_dup_user", (*result)[0].user_name());

  store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  EXPECT_EQ(0u, store.credentials.count);

  std::vector<sync_pb::WebauthnCredentialSpecifics> stored_passkeys =
      test_passkey_model_.GetPasskeys(AnyRp(), ShadowedCredentials::kInclude);
  ASSERT_THAT(stored_passkeys, SizeIs(1));
  EXPECT_EQ("updated_dup_user", stored_passkeys[0].user_name());
  histogram_tester_.ExpectUniqueSample(
      "Passkeys.IOSMigration", PasskeysMigrationStatus::kPasskeyCreated, 1);
  histogram_tester_.ExpectUniqueSample(
      "Passkeys.IOSMigration.SignalAction",
      PasskeysSignalMigrationAction::kPasskeyDetailsUpdated, 1);
}

// Tests that `-checkForNewCredentials` returns `YES` only while an uncancelled
// migration is running, and returns `NO` when idle or after cancellation while
// an in-flight temporal-store save is still draining.
TEST_F(CredentialProviderMigratorTest,
       CheckForNewCredentialsReturnsFalseWhenIdleOrCancelledDuringSave) {
  ArchivableCredential* passkey_credential = TestPasskeyCredential({
      .record_identifier = @"passkey_record",
  });

  UserDefaultsCredentialStore* store =
      [[UserDefaultsCredentialStore alloc] initWithUserDefaults:user_defaults_
                                                            key:store_key_];
  [store addCredential:passkey_credential];
  base::test::TestFuture<NSError*> save_future;
  [store
      saveDataWithCompletion:base::CallbackToBlock(save_future.GetCallback())];
  ASSERT_FALSE(save_future.Get());

  CredentialProviderMigrator* migrator = [[CredentialProviderMigrator alloc]
      initWithUserDefaults:user_defaults_
                       key:store_key_
                      gaia:kDefaultGaia
             passwordStore:mock_store_
              passkeyStore:&test_passkey_model_];
  EXPECT_FALSE([migrator checkForNewCredentials]);

  base::test::TestFuture<CredentialMigrationResult> migration_future;
  [migrator startMigrationWithCompletion:migration_future.GetCallback()];
  ASSERT_FALSE(migration_future.IsReady());
  EXPECT_TRUE([migrator checkForNewCredentials]);

  [migrator cancelPendingMigration];
  ASSERT_FALSE(migration_future.IsReady());
  EXPECT_FALSE([migrator checkForNewCredentials]);

  CredentialMigrationResult result = migration_future.Take();
  ASSERT_TRUE(result.has_value());
  EXPECT_FALSE([migrator checkForNewCredentials]);
}

}  // namespace
