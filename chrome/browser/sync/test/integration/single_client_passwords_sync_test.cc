// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/base64.h"
#include "base/test/metrics/histogram_tester.h"
#include "build/build_config.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/test/integration/committed_all_nudged_changes_checker.h"
#include "chrome/browser/sync/test/integration/encryption_helper.h"
#include "chrome/browser/sync/test/integration/passwords_helper.h"
#include "chrome/browser/sync/test/integration/sync_integration_test_util.h"
#include "chrome/browser/sync/test/integration/sync_service_impl_harness.h"
#include "chrome/browser/sync/test/integration/sync_test.h"
#include "components/browser_sync/browser_sync_switches.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/features/password_manager_features_util.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_manager_test_utils.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/password_store_interface.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/browser/sync/password_sync_bridge.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/sync/base/data_type.h"
#include "components/sync/engine/cycle/entity_change_metric_recording.h"
#include "components/sync/nigori/cryptographer_impl.h"
#include "components/sync/protocol/nigori_specifics.pb.h"
#include "components/sync/service/sync_service_impl.h"
#include "components/sync/test/fake_server_nigori_helper.h"
#include "components/sync/test/nigori_test_utils.h"
#include "components/sync/test/test_matchers.h"
#include "components/version_info/version_info.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/test_launcher.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "net/base/features.h"
#include "third_party/protobuf/src/google/protobuf/io/zero_copy_stream_impl_lite.h"

namespace {

using passwords_helper::CreateTestPasswordForm;
using passwords_helper::GetAccountPasswordStoreInterface;

using password_manager::PasswordForm;
using password_manager::PasswordStoreInterface;
using password_manager::PasswordString;

using syncer::MatchesLocalDataDescription;
using syncer::MatchesLocalDataItemModel;
using testing::_;
using testing::Contains;
using testing::ElementsAre;
using testing::Field;
using testing::IsEmpty;
using testing::Property;
using testing::SizeIs;
using testing::UnorderedElementsAre;

#if !BUILDFLAG(IS_CHROMEOS)
MATCHER_P2(HasPasswordValue, fake_server_, password_value, "") {
  sync_pb::PasswordSpecificsData decrypted;
  syncer::CryptographerImpl::FromSingleKeyForTesting(
      base::Base64Encode(fake_server_->GetKeystoreKeys().back()),
      syncer::KeyDerivationParams::CreateForPbkdf2())
      ->Decrypt(arg.specifics().password().encrypted(), &decrypted);
  return decrypted.password_value() == password_value;
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

MATCHER_P3(HasPasswordValueAndUnsupportedFields,
           cryptographer,
           password_value,
           unknown_fields,
           "") {
  sync_pb::PasswordSpecificsData decrypted;
  cryptographer->Decrypt(arg.specifics().password().encrypted(), &decrypted);
  return decrypted.password_value() == password_value &&
         decrypted.unknown_fields() == unknown_fields;
}

std::string CreateSerializedProtoField(int field_number,
                                       const std::string& value) {
  std::string result;
  google::protobuf::io::StringOutputStream string_stream(&result);
  google::protobuf::io::CodedOutputStream output(&string_stream);
  google::protobuf::internal::WireFormatLite::WriteTag(
      field_number,
      google::protobuf::internal::WireFormatLite::WIRETYPE_LENGTH_DELIMITED,
      &output);
  output.WriteVarint32(value.size());
  output.WriteString(value);
  return result;
}

class SingleClientPasswordsSyncTest
    : public SyncTest,
      public testing::WithParamInterface<SyncTest::SetupSyncMode> {
 public:
  SingleClientPasswordsSyncTest() : SyncTest(SINGLE_CLIENT) {
    if (GetSetupSyncMode() != SetupSyncMode::kSyncTransportOnly) {
      // Skip sync-to-signin migration for sync-the-feature tests. This is to
      // avoid the sync state changing between the PRE_ tests.
      scoped_feature_list_.InitAndDisableFeature(
          switches::kMigrateSyncingUserToSignedIn);
    }
  }
  ~SingleClientPasswordsSyncTest() override = default;

  SyncTest::SetupSyncMode GetSetupSyncMode() const override {
    return GetParam();
  }

  PasswordForm::Store GetStoreType() const {
    switch (GetSetupSyncMode()) {
      case SetupSyncMode::kSyncTransportOnly:
        return PasswordForm::Store::kAccountStore;
      case SetupSyncMode::kSyncTheFeature:
        return PasswordForm::Store::kProfileStore;
    }
  }

  PasswordStoreInterface* GetPasswordStoreInterface() {
    return passwords_helper::GetPasswordStoreInterface(0, GetStoreType());
  }

  int GetPasswordCount() const {
    return passwords_helper::GetPasswordCount(0, GetStoreType());
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(,
                         SingleClientPasswordsSyncTest,
                         GetSyncTestModes(),
                         testing::PrintToStringParamName());

IN_PROC_BROWSER_TEST_P(SingleClientPasswordsSyncTest, Sanity) {
  ASSERT_TRUE(SetupSync());

  PasswordForm form = CreateTestPasswordForm(0, GetStoreType());
  GetPasswordStoreInterface()->AddLogin(
      password_manager::FromPasswordForm(form));
  ASSERT_EQ(1, GetPasswordCount());

  EXPECT_TRUE(
      ServerCountMatchStatusChecker(GetFakeServer(), syncer::PASSWORDS, 1)
          .Wait());
  EXPECT_EQ(1, GetPasswordCount());
}

// Verifies that committed passwords contain the appropriate proto fields, and
// in particular lack some others that could potentially contain unencrypted
// data. In this test, custom passphrase is NOT set.
IN_PROC_BROWSER_TEST_P(SingleClientPasswordsSyncTest,
                       CommitWithoutCustomPassphrase) {
  ASSERT_TRUE(SetupSync());

  PasswordForm form = CreateTestPasswordForm(0, GetStoreType());
  GetPasswordStoreInterface()->AddLogin(
      password_manager::FromPasswordForm(form));
  ASSERT_EQ(1, GetPasswordCount());
  ASSERT_TRUE(
      ServerCountMatchStatusChecker(GetFakeServer(), syncer::PASSWORDS, 1)
          .Wait());

  const std::vector<sync_pb::SyncEntity> entities =
      fake_server_->GetSyncEntitiesByDataType(syncer::PASSWORDS);
  ASSERT_EQ(1U, entities.size());
  EXPECT_EQ("", entities[0].non_unique_name());
  EXPECT_TRUE(entities[0].specifics().password().has_encrypted());
  EXPECT_FALSE(
      entities[0].specifics().password().has_client_only_encrypted_data());
  EXPECT_TRUE(entities[0].specifics().password().has_unencrypted_metadata());
  EXPECT_TRUE(
      entities[0].specifics().password().unencrypted_metadata().has_url());
  EXPECT_TRUE(entities[0]
                  .specifics()
                  .password()
                  .unencrypted_metadata()
                  .has_password_issues());
}

// Same as above but with custom passphrase set, which requires to prune commit
// data even further.
IN_PROC_BROWSER_TEST_P(SingleClientPasswordsSyncTest,
                       CommitWithCustomPassphrase) {
  ASSERT_TRUE(SetupSync());
  GetSyncService(0)->GetUserSettings()->SetEncryptionPassphrase("hunter2");

  PasswordForm form = CreateTestPasswordForm(0, GetStoreType());
  GetPasswordStoreInterface()->AddLogin(
      password_manager::FromPasswordForm(form));
  ASSERT_EQ(1, GetPasswordCount());
  ASSERT_TRUE(
      ServerCountMatchStatusChecker(GetFakeServer(), syncer::PASSWORDS, 1)
          .Wait());

  const std::vector<sync_pb::SyncEntity> entities =
      fake_server_->GetSyncEntitiesByDataType(syncer::PASSWORDS);
  ASSERT_EQ(1U, entities.size());
  EXPECT_EQ("", entities[0].non_unique_name());
  EXPECT_TRUE(entities[0].specifics().password().has_encrypted());
  EXPECT_FALSE(
      entities[0].specifics().password().has_client_only_encrypted_data());
  EXPECT_FALSE(entities[0].specifics().password().has_unencrypted_metadata());
}

// Tests the scenario when a syncing user enables a custom passphrase. PASSWORDS
// should be recommitted with the new encryption key.
IN_PROC_BROWSER_TEST_P(SingleClientPasswordsSyncTest,
                       ReencryptsDataWhenPassphraseIsSet) {
  ASSERT_TRUE(SetupSync());
  ASSERT_TRUE(ServerPassphraseTypeChecker(
                  GetFakeServer(), syncer::PassphraseType::kKeystorePassphrase)
                  .Wait());

  PasswordForm form = CreateTestPasswordForm(0, GetStoreType());
  GetPasswordStoreInterface()->AddLogin(
      password_manager::FromPasswordForm(form));
  ASSERT_EQ(1, GetPasswordCount());
  ASSERT_TRUE(
      ServerCountMatchStatusChecker(GetFakeServer(), syncer::PASSWORDS, 1)
          .Wait());

  std::string prior_encryption_key_name;
  {
    const std::vector<sync_pb::SyncEntity> entities =
        fake_server_->GetSyncEntitiesByDataType(syncer::PASSWORDS);
    ASSERT_EQ(1U, entities.size());
    ASSERT_EQ("", entities[0].non_unique_name());
    ASSERT_TRUE(entities[0].specifics().password().has_encrypted());
    ASSERT_FALSE(
        entities[0].specifics().password().has_client_only_encrypted_data());
    ASSERT_TRUE(entities[0].specifics().password().has_unencrypted_metadata());
    prior_encryption_key_name =
        entities[0].specifics().password().encrypted().key_name();
  }

  ASSERT_FALSE(prior_encryption_key_name.empty());

  GetSyncService(0)->GetUserSettings()->SetEncryptionPassphrase("hunter2");
  ASSERT_TRUE(ServerPassphraseTypeChecker(
                  GetFakeServer(), syncer::PassphraseType::kCustomPassphrase)
                  .Wait());
  ASSERT_TRUE(CommittedAllNudgedChangesChecker(GetSyncService(0)).Wait());

  const std::vector<sync_pb::SyncEntity> entities =
      fake_server_->GetSyncEntitiesByDataType(syncer::PASSWORDS);
  ASSERT_EQ(1U, entities.size());
  EXPECT_EQ("", entities[0].non_unique_name());
  EXPECT_TRUE(entities[0].specifics().password().has_encrypted());
  EXPECT_FALSE(
      entities[0].specifics().password().has_client_only_encrypted_data());
  EXPECT_FALSE(entities[0].specifics().password().has_unencrypted_metadata());

  const std::string new_encryption_key_name =
      entities[0].specifics().password().encrypted().key_name();
  EXPECT_FALSE(new_encryption_key_name.empty());
  EXPECT_NE(new_encryption_key_name, prior_encryption_key_name);
}

IN_PROC_BROWSER_TEST_P(SingleClientPasswordsSyncTest,
                       PRE_PersistProgressMarkerOnRestart) {
  ASSERT_TRUE(SetupClients());
  PasswordForm form = CreateTestPasswordForm(0, GetStoreType());
  GetPasswordStoreInterface()->AddLogin(
      password_manager::FromPasswordForm(form));
  ASSERT_EQ(1, GetPasswordCount());
  // Setup sync, wait for its completion, and make sure changes were synced.
  base::HistogramTester histogram_tester;
  ASSERT_TRUE(SetupSync());
  // Upon a local creation, the received update will be seen as reflection and
  // get counted as incremental update.
  EXPECT_EQ(1, histogram_tester.GetBucketCount(
                   "Sync.DataTypeEntityChange.PASSWORD",
                   syncer::DataTypeEntityChange::kRemoteNonInitialUpdate));
}

IN_PROC_BROWSER_TEST_P(SingleClientPasswordsSyncTest,
                       PersistProgressMarkerOnRestart) {
  base::HistogramTester histogram_tester;
  ASSERT_TRUE(SetupClients());
  ASSERT_EQ(1, GetPasswordCount());

  // Wait for data types to be ready for sync and trigger a sync cycle.
  // Otherwise, `TriggerRefreshAndWait()` would be no-op.
  ASSERT_TRUE(GetClient(0)->AwaitSyncTransportActive());
  EXPECT_TRUE(GetClient(0)->TriggerRefreshAndWait({syncer::PASSWORDS}));

  // If that metadata hasn't been properly persisted, the password stored on the
  // server will be received at the client as an initial update or an
  // incremental once.
  EXPECT_EQ(0, histogram_tester.GetBucketCount(
                   "Sync.DataTypeEntityChange.PASSWORD",
                   syncer::DataTypeEntityChange::kRemoteInitialUpdate));
  EXPECT_EQ(0, histogram_tester.GetBucketCount(
                   "Sync.DataTypeEntityChange.PASSWORD",
                   syncer::DataTypeEntityChange::kRemoteNonInitialUpdate));
}

class SingleClientPasswordsWithAccountStorageSyncTest : public SyncTest {
 public:
  SingleClientPasswordsWithAccountStorageSyncTest() : SyncTest(SINGLE_CLIENT) {}

  SingleClientPasswordsWithAccountStorageSyncTest(
      const SingleClientPasswordsWithAccountStorageSyncTest&) = delete;
  SingleClientPasswordsWithAccountStorageSyncTest& operator=(
      const SingleClientPasswordsWithAccountStorageSyncTest&) = delete;

  ~SingleClientPasswordsWithAccountStorageSyncTest() override = default;

  SyncTest::SetupSyncMode GetSetupSyncMode() const override {
    // The tests in this fixture use SetupSyncWithMode(..) explicitly so this
    // method is not used.
    NOTREACHED();
  }

  void SetUpOnMainThread() override {
    SyncTest::SetUpOnMainThread();

    fake_server::SetKeystoreNigoriInFakeServer(GetFakeServer());
  }

  void AddTestPasswordToFakeServer() {
    sync_pb::PasswordSpecificsData password_data;
    // Used for computing the client tag.
    password_data.set_origin("https://origin.com");
    password_data.set_username_element("username_element");
    password_data.set_username_value("username_value");
    password_data.set_password_element("password_element");
    password_data.set_signon_realm("abc");
    // Other data.
    password_data.set_password_value("password_value");

    passwords_helper::InjectKeystoreEncryptedServerPassword(password_data,
                                                            GetFakeServer());
  }
};

// Sanity check: For Sync-the-feature, password data still ends up in the
// profile database.
IN_PROC_BROWSER_TEST_F(SingleClientPasswordsWithAccountStorageSyncTest,
                       StoresDataForSyncingPrimaryAccountInProfileDB) {
  AddTestPasswordToFakeServer();

  // Sign in and enable Sync.
  ASSERT_TRUE(SetupSyncWithMode(SetupSyncMode::kSyncTheFeature));
  ASSERT_TRUE(GetSyncService(0)->IsSyncFeatureEnabled());
  ASSERT_TRUE(GetSyncService(0)->GetActiveDataTypes().Has(syncer::PASSWORDS));

  // Make sure the password showed up in the profile store and not in the
  // account store.
  password_manager::PasswordStoreInterface* profile_store =
      passwords_helper::GetProfilePasswordStoreInterface(0);
  EXPECT_EQ(passwords_helper::GetAllLogins(profile_store).size(), 1u);

  password_manager::PasswordStoreInterface* account_store =
      passwords_helper::GetAccountPasswordStoreInterface(0);
  EXPECT_EQ(passwords_helper::GetAllLogins(account_store).size(), 0u);
}

// On ChromeOS, Sync-the-feature gets started automatically once a primary
// account is signed in and the transport mode is not a thing.
#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(SingleClientPasswordsWithAccountStorageSyncTest,
                       StoresDataForNonSyncingPrimaryAccountInAccountDB) {
  AddTestPasswordToFakeServer();

  ASSERT_TRUE(SignIn());
  ASSERT_TRUE(GetSyncService(0)->GetActiveDataTypes().Has(syncer::PASSWORDS));

  // Make sure the password showed up in the account store and not in the
  // profile store.
  password_manager::PasswordStoreInterface* profile_store =
      passwords_helper::GetProfilePasswordStoreInterface(0);
  EXPECT_EQ(passwords_helper::GetAllLogins(profile_store).size(), 0u);

  password_manager::PasswordStoreInterface* account_store =
      passwords_helper::GetAccountPasswordStoreInterface(0);
  EXPECT_EQ(passwords_helper::GetAllLogins(account_store).size(), 1u);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

// The unconsented primary account isn't supported on ChromeOS.
#if !BUILDFLAG(IS_CHROMEOS)
// This test verifies that account storage is used when an account is signed in
// but Sync-the-feature is not enabled.
IN_PROC_BROWSER_TEST_F(SingleClientPasswordsWithAccountStorageSyncTest,
                       StoresDataForSecondaryAccountInAccountDB) {
  AddTestPasswordToFakeServer();

  ASSERT_TRUE(SignIn());
  ASSERT_TRUE(GetSyncService(0)->GetActiveDataTypes().Has(syncer::PASSWORDS));

  // Make sure the password showed up in the account store and not in the
  // profile store.
  password_manager::PasswordStoreInterface* profile_store =
      passwords_helper::GetProfilePasswordStoreInterface(0);
  EXPECT_EQ(passwords_helper::GetAllLogins(profile_store).size(), 0u);

  password_manager::PasswordStoreInterface* account_store =
      passwords_helper::GetAccountPasswordStoreInterface(0);
  EXPECT_EQ(passwords_helper::GetAllLogins(account_store).size(), 1u);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

// ChromeOS does not support signing out of a primary account.
#if !BUILDFLAG(IS_CHROMEOS)

// Sanity check: The profile database should *not* get cleared on signout.
IN_PROC_BROWSER_TEST_F(SingleClientPasswordsWithAccountStorageSyncTest,
                       DoesNotClearProfileDBOnSignout) {
  AddTestPasswordToFakeServer();

  // Sign in and enable Sync.
  ASSERT_TRUE(SetupSyncWithMode(SetupSyncMode::kSyncTheFeature));
  ASSERT_TRUE(GetSyncService(0)->IsSyncFeatureEnabled());

  // Make sure the password showed up in the profile store.
  password_manager::PasswordStoreInterface* profile_store =
      passwords_helper::GetProfilePasswordStoreInterface(0);
  ASSERT_EQ(passwords_helper::GetAllLogins(profile_store).size(), 1u);

  // Sign out again.
  GetClient(0)->SignOutPrimaryAccount();
  ASSERT_FALSE(GetSyncService(0)->IsSyncFeatureEnabled());

  // Make sure the password is still in the store.
  ASSERT_EQ(passwords_helper::GetAllLogins(profile_store).size(), 1u);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

// The unconsented primary account isn't supported on ChromeOS so Sync won't
// start up for an unconsented account.
#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(SingleClientPasswordsWithAccountStorageSyncTest,
                       ClearsAccountDBOnSignout) {
  AddTestPasswordToFakeServer();

  ASSERT_TRUE(SignIn());
  ASSERT_TRUE(GetSyncService(0)->GetActiveDataTypes().Has(syncer::PASSWORDS));

  // Make sure the password showed up in the account store.
  password_manager::PasswordStoreInterface* account_store =
      passwords_helper::GetAccountPasswordStoreInterface(0);
  ASSERT_EQ(passwords_helper::GetAllLogins(account_store).size(), 1u);

  // Sign out again.
  GetClient(0)->SignOutPrimaryAccount();

  // Make sure the password is gone from the store.
  ASSERT_EQ(passwords_helper::GetAllLogins(account_store).size(), 0u);
}

IN_PROC_BROWSER_TEST_F(SingleClientPasswordsWithAccountStorageSyncTest,
                       SwitchesStoresOnEnablingSyncTheFeature) {
  AddTestPasswordToFakeServer();

  // Setup Sync in transport mode.
  ASSERT_TRUE(SignIn());
  ASSERT_TRUE(GetSyncService(0)->GetActiveDataTypes().Has(syncer::PASSWORDS));

  // Make sure the password showed up in the account store.
  password_manager::PasswordStoreInterface* account_store =
      passwords_helper::GetAccountPasswordStoreInterface(0);
  ASSERT_EQ(passwords_helper::GetAllLogins(account_store).size(), 1u);

  // Turn on Sync-the-feature.
  ASSERT_TRUE(GetClient(0)->SetupSync());
  ASSERT_TRUE(GetSyncService(0)->IsSyncFeatureEnabled());

  // Make sure the password is now in the profile store, but *not* in the
  // account store anymore.
  password_manager::PasswordStoreInterface* profile_store =
      passwords_helper::GetProfilePasswordStoreInterface(0);
  EXPECT_EQ(passwords_helper::GetAllLogins(profile_store).size(), 1u);
  EXPECT_EQ(passwords_helper::GetAllLogins(account_store).size(), 0u);

  // Clear the primary account to put Sync into transport mode again.
  // Note: Clearing the primary account without also signing out isn't exposed
  // to the user, so this shouldn't happen. Still best to cover it here.
  signin::RevokeSyncConsent(
      IdentityManagerFactory::GetForProfile(GetProfile(0)));
  ASSERT_TRUE(GetClient(0)->AwaitSyncTransportActive());
  ASSERT_FALSE(GetSyncService(0)->IsSyncFeatureEnabled());

  // The account-storage opt-in is still present, so PASSWORDS should become
  // active.
  ASSERT_TRUE(PasswordSyncActiveChecker(GetSyncService(0)).Wait());

  // Now the password should be in both stores: The profile store does *not* get
  // cleared when Sync gets disabled.
  EXPECT_EQ(passwords_helper::GetAllLogins(profile_store).size(), 1u);
  EXPECT_EQ(passwords_helper::GetAllLogins(account_store).size(), 1u);
}

// In pending state, account storage is deleted and re-downloaded on reauth.
IN_PROC_BROWSER_TEST_F(SingleClientPasswordsWithAccountStorageSyncTest,
                       PendingState) {
  AddTestPasswordToFakeServer();

  ASSERT_TRUE(SignIn());
  ASSERT_TRUE(GetSyncService(0)->GetActiveDataTypes().Has(syncer::PASSWORDS));

  // Make sure the password showed up in the account store.
  password_manager::PasswordStoreInterface* account_store =
      passwords_helper::GetAccountPasswordStoreInterface(0);
  ASSERT_EQ(passwords_helper::GetAllLogins(account_store).size(), 1u);

  // Go to error state, sync stops.
  GetClient(0)->EnterSignInPendingStateForPrimaryAccount();
  ASSERT_FALSE(GetSyncService(0)->GetActiveDataTypes().Has(syncer::PASSWORDS));

  // Make sure the password is gone from the store.
  ASSERT_EQ(passwords_helper::GetAllLogins(account_store).size(), 0u);

  // Fix the authentication error, sync is available again.
  GetClient(0)->ExitSignInPendingStateForPrimaryAccount();
  ASSERT_TRUE(GetSyncService(0)->GetActiveDataTypes().Has(syncer::PASSWORDS));

  // Make sure the password is back.
  ASSERT_EQ(passwords_helper::GetAllLogins(account_store).size(), 1u);
}

IN_PROC_BROWSER_TEST_F(SingleClientPasswordsWithAccountStorageSyncTest,
                       SyncPaused) {
  // Setup Sync with 2 local passwords.
  ASSERT_TRUE(SetupClients());
  PasswordForm form0 =
      CreateTestPasswordForm(0, PasswordForm::Store::kProfileStore);
  PasswordForm form1 =
      CreateTestPasswordForm(1, PasswordForm::Store::kProfileStore);
  passwords_helper::GetProfilePasswordStoreInterface(0)->AddLogin(
      password_manager::FromPasswordForm(form0));
  ASSERT_TRUE(SetupSyncWithMode(SetupSyncMode::kSyncTheFeature));
  ASSERT_TRUE(
      ServerCountMatchStatusChecker(GetFakeServer(), syncer::PASSWORDS, 1)
          .Wait());
  std::vector<sync_pb::SyncEntity> server_passwords =
      GetFakeServer()->GetSyncEntitiesByDataType(syncer::PASSWORDS);
  ASSERT_EQ(1ul, server_passwords.size());
  sync_pb::SyncEntity entity0 = server_passwords[0];
  passwords_helper::GetProfilePasswordStoreInterface(0)->AddLogin(
      password_manager::FromPasswordForm(form1));
  ASSERT_TRUE(
      ServerCountMatchStatusChecker(GetFakeServer(), syncer::PASSWORDS, 2)
          .Wait());
  server_passwords =
      GetFakeServer()->GetSyncEntitiesByDataType(syncer::PASSWORDS);
  ASSERT_EQ(2ul, server_passwords.size());
  ASSERT_TRUE(CommittedAllNudgedChangesChecker(GetSyncService(0)).Wait());

  // Go to sync paused.
  GetClient(0)->EnterSyncPausedStateForPrimaryAccount();
  ASSERT_FALSE(GetSyncService(0)->GetActiveDataTypes().Has(syncer::PASSWORDS));

  // Delete `form0` on the server.
  GetFakeServer()->InjectEntity(
      syncer::PersistentTombstoneEntity::CreateFromEntity(entity0));

  // Update `form1` locally.
  form1.password_value = PasswordString(u"updated_password");
  form1.date_created = base::Time::Now();
  passwords_helper::GetProfilePasswordStoreInterface(0)->UpdateLogin(
      password_manager::FromPasswordForm(form1));

  // The passwords are still existing locally.
  ASSERT_TRUE(
      PasswordFormsChecker(0, {form0, form1},
                           password_manager::PasswordForm::Store::kProfileStore)
          .Wait());

  // Fix the authentication error, sync is available again.
  GetClient(0)->ExitSyncPausedStateForPrimaryAccount();
  ASSERT_TRUE(GetSyncService(0)->GetActiveDataTypes().Has(syncer::PASSWORDS));

  // `form0` has been deleted locally, only `form1` remains.
  ASSERT_TRUE(
      PasswordFormsChecker(0, {form1},
                           password_manager::PasswordForm::Store::kProfileStore)
          .Wait());

  // `form1` was updated on the server.
  EXPECT_TRUE(ServerPasswordsEqualityChecker(
                  GetFakeServer(), {form1},
                  base::Base64Encode(GetFakeServer()->GetKeystoreKeys().back()),
                  syncer::KeyDerivationParams::CreateForPbkdf2())
                  .Wait());
}

IN_PROC_BROWSER_TEST_F(SingleClientPasswordsWithAccountStorageSyncTest,
                       ShouldReturnLocalDataDescriptions) {
  ASSERT_TRUE(SetupClients()) << "SetupClients() failed.";

  // Add one local password.
  passwords_helper::GetProfilePasswordStoreInterface(0)->AddLogin(
      password_manager::FromPasswordForm(
          CreateTestPasswordForm(0, PasswordForm::Store::kProfileStore)));

  // Set up sync in transport mode.
  ASSERT_TRUE(SignIn());
  ASSERT_TRUE(GetSyncService(0)->GetActiveDataTypes().Has(syncer::PASSWORDS));

  // Make sure the password is still in the profile store and not in the account
  // store.
  password_manager::PasswordStoreInterface* profile_store =
      passwords_helper::GetProfilePasswordStoreInterface(0);
  ASSERT_EQ(passwords_helper::GetAllLogins(profile_store).size(), 1u);

  password_manager::PasswordStoreInterface* account_store =
      passwords_helper::GetAccountPasswordStoreInterface(0);
  ASSERT_EQ(passwords_helper::GetAllLogins(account_store).size(), 0u);

  EXPECT_THAT(GetClient(0)->GetLocalDataDescriptionAndWait(syncer::PASSWORDS),
              MatchesLocalDataDescription(
                  syncer::PASSWORDS,
                  ElementsAre(MatchesLocalDataItemModel(
                      /*id=*/_,
                      syncer::LocalDataItemModel::PageUrlIcon(
                          GURL("http://fake-signon-realm.google.com/0")),
                      /*title=*/"fake-signon-realm.google.com",
                      /*subtitle=*/"username0")),
                  /*item_count=*/1u,
                  /*domains=*/ElementsAre("fake-signon-realm.google.com"),
                  /*domain_count=*/1u));
}

IN_PROC_BROWSER_TEST_F(SingleClientPasswordsWithAccountStorageSyncTest,
                       ShouldBatchUploadAllEntries) {
  ASSERT_TRUE(SetupClients()) << "SetupClients() failed.";

  // Add two local passwords.
  PasswordForm form1 =
      CreateTestPasswordForm(1, PasswordForm::Store::kProfileStore);
  PasswordForm form2 =
      CreateTestPasswordForm(2, PasswordForm::Store::kProfileStore);
  passwords_helper::GetProfilePasswordStoreInterface(0)->AddLogin(
      password_manager::FromPasswordForm(form1));
  passwords_helper::GetProfilePasswordStoreInterface(0)->AddLogin(
      password_manager::FromPasswordForm(form2));

  // Set up sync in transport mode.
  ASSERT_TRUE(SignIn());
  ASSERT_TRUE(GetSyncService(0)->GetActiveDataTypes().Has(syncer::PASSWORDS));

  // Make sure the passwords are still in the profile store and not in the
  // account store.
  password_manager::PasswordStoreInterface* profile_store =
      passwords_helper::GetProfilePasswordStoreInterface(0);
  ASSERT_EQ(passwords_helper::GetAllLogins(profile_store).size(), 2u);

  password_manager::PasswordStoreInterface* account_store =
      passwords_helper::GetAccountPasswordStoreInterface(0);
  ASSERT_EQ(passwords_helper::GetAllLogins(account_store).size(), 0u);

  ASSERT_TRUE(
      PasswordFormsChecker(0, {form1, form2},
                           password_manager::PasswordForm::Store::kProfileStore)
          .Wait());
  ASSERT_TRUE(
      ServerCountMatchStatusChecker(GetFakeServer(), syncer::PASSWORDS, 0)
          .Wait());

  GetSyncService(0)->TriggerLocalDataMigration({syncer::PASSWORDS});

  ASSERT_TRUE(PasswordFormsChecker(
                  0, {}, password_manager::PasswordForm::Store::kProfileStore)
                  .Wait());
  EXPECT_TRUE(
      ServerCountMatchStatusChecker(GetFakeServer(), syncer::PASSWORDS, 2)
          .Wait());

  EXPECT_THAT(
      fake_server_->GetSyncEntitiesByDataType(syncer::PASSWORDS),
      UnorderedElementsAre(HasPasswordValue(fake_server_.get(), "password1"),
                           HasPasswordValue(fake_server_.get(), "password2")));

  EXPECT_THAT(passwords_helper::GetAllLogins(profile_store), IsEmpty());
  EXPECT_THAT(passwords_helper::GetAllLogins(account_store),
              UnorderedElementsAre(
                  testing::Pointee(AllOf(
                      Field(&PasswordForm::username_value, u"username1"),
                      Field(&PasswordForm::password_value,
                            Property(&PasswordString::value, u"password1")))),
                  testing::Pointee(AllOf(
                      Field(&PasswordForm::username_value, u"username2"),
                      Field(&PasswordForm::password_value,
                            Property(&PasswordString::value, u"password2"))))));
}

IN_PROC_BROWSER_TEST_F(SingleClientPasswordsWithAccountStorageSyncTest,
                       ShouldBatchUploadSomeEntries) {
  ASSERT_TRUE(SetupClients()) << "SetupClients() failed.";

  // Add two local passwords.
  PasswordForm form1 =
      CreateTestPasswordForm(1, PasswordForm::Store::kProfileStore);
  PasswordForm form2 =
      CreateTestPasswordForm(2, PasswordForm::Store::kProfileStore);
  passwords_helper::GetProfilePasswordStoreInterface(0)->AddLogin(
      password_manager::FromPasswordForm(form1));
  passwords_helper::GetProfilePasswordStoreInterface(0)->AddLogin(
      password_manager::FromPasswordForm(form2));

  // Set up sync in transport mode.
  ASSERT_TRUE(SignIn());
  ASSERT_TRUE(GetSyncService(0)->GetActiveDataTypes().Has(syncer::PASSWORDS));

  // Make sure the passwords are still in the profile store and not in the
  // account store.
  password_manager::PasswordStoreInterface* profile_store =
      passwords_helper::GetProfilePasswordStoreInterface(0);
  ASSERT_EQ(passwords_helper::GetAllLogins(profile_store).size(), 2u);

  password_manager::PasswordStoreInterface* account_store =
      passwords_helper::GetAccountPasswordStoreInterface(0);
  ASSERT_EQ(passwords_helper::GetAllLogins(account_store).size(), 0u);

  ASSERT_TRUE(
      PasswordFormsChecker(0, {form1, form2},
                           password_manager::PasswordForm::Store::kProfileStore)
          .Wait());
  ASSERT_TRUE(
      ServerCountMatchStatusChecker(GetFakeServer(), syncer::PASSWORDS, 0)
          .Wait());

  GetSyncService(0)->TriggerLocalDataMigrationForItems(
      {{syncer::PASSWORDS, {PasswordFormUniqueKey(form1)}}});

  ASSERT_TRUE(
      PasswordFormsChecker(0, {form2},
                           password_manager::PasswordForm::Store::kProfileStore)
          .Wait());
  EXPECT_TRUE(
      ServerCountMatchStatusChecker(GetFakeServer(), syncer::PASSWORDS, 1)
          .Wait());

  EXPECT_THAT(fake_server_->GetSyncEntitiesByDataType(syncer::PASSWORDS),
              ElementsAre(HasPasswordValue(fake_server_.get(), "password1")));

  EXPECT_THAT(passwords_helper::GetAllLogins(profile_store),
              ElementsAre(testing::Pointee(AllOf(
                  Field(&PasswordForm::username_value, u"username2"),
                  Field(&PasswordForm::password_value,
                        Property(&PasswordString::value, u"password2"))))));
  EXPECT_THAT(passwords_helper::GetAllLogins(account_store),
              ElementsAre(testing::Pointee(AllOf(
                  Field(&PasswordForm::username_value, u"username1"),
                  Field(&PasswordForm::password_value,
                        Property(&PasswordString::value, u"password1"))))));
}

#endif  // !BUILDFLAG(IS_CHROMEOS)

IN_PROC_BROWSER_TEST_P(SingleClientPasswordsSyncTest,
                       PreservesUnsupportedFieldsDataOnCommits) {
  // Create an unsupported field with an unused tag.
  const std::string kUnsupportedField =
      CreateSerializedProtoField(/*field_number=*/999999, "unknown_field");

  // Create a password on the server with an unsupported field.
  sync_pb::PasswordSpecificsData password_data;
  password_data.set_origin("http://fake-site.com/");
  password_data.set_signon_realm("http://fake-site.com/");
  password_data.set_username_value("username");
  password_data.set_password_value("password");
  *password_data.mutable_unknown_fields() = kUnsupportedField;
  passwords_helper::InjectKeystoreEncryptedServerPassword(password_data,
                                                          GetFakeServer());

  // Sign in and enable Sync.
  ASSERT_TRUE(SetupSync());
  ASSERT_TRUE(GetSyncService(0)->GetActiveDataTypes().Has(syncer::PASSWORDS));

  // Make a local update to the password.
  PasswordForm form;
  form.signon_realm = "http://fake-site.com/";
  form.url = GURL("http://fake-site.com/");
  form.username_value = u"username";
  form.password_value = PasswordString(u"new_password");
  form.date_created = base::Time::Now();
  GetPasswordStoreInterface()->UpdateLogin(
      password_manager::FromPasswordForm(form));

  // Add an obsolete password to make sure that the server has received the
  // update. Otherwise, calling count match could finish before the local update
  // actually goes through (as there is already 1 password entity on the
  // server).
  GetPasswordStoreInterface()->AddLogin(password_manager::FromPasswordForm(
      CreateTestPasswordForm(2, GetStoreType())));
  ASSERT_TRUE(
      ServerCountMatchStatusChecker(GetFakeServer(), syncer::PASSWORDS, 2)
          .Wait());

  // Check that the password was updated and the commit preserved the data for
  // an unsupported field.
  std::unique_ptr<syncer::CryptographerImpl> cryptographer =
      syncer::CryptographerImpl::FromSingleKeyForTesting(
          base::Base64Encode(fake_server_->GetKeystoreKeys().back()),
          syncer::KeyDerivationParams::CreateForPbkdf2());

  const std::vector<sync_pb::SyncEntity> entities =
      fake_server_->GetSyncEntitiesByDataType(syncer::PASSWORDS);
  EXPECT_THAT(entities,
              Contains(HasPasswordValueAndUnsupportedFields(
                  cryptographer.get(), "new_password", kUnsupportedField)));
}

IN_PROC_BROWSER_TEST_P(SingleClientPasswordsSyncTest,
                       PreservesUnsupportedNotesFieldsDataOnCommits) {
  // Create an unsupported field in the PasswordSpecificsData_Notes with an
  // unused tag.
  const std::string kUnsupportedNotesField =
      CreateSerializedProtoField(/*field_number=*/999999, "unknown_field 1");
  // Create an unsupported field in the PasswordSpecificsData_Notes_Note with an
  // unused tag. Since they are different protos, they can use the same
  // field_number.
  const std::string kUnsupportedNoteField =
      CreateSerializedProtoField(/*field_number=*/999999, "unknown_field 2");

  // Create a password on the server with an unsupported field in the notes
  // proto as well as the individual notes.
  sync_pb::PasswordSpecificsData password_data;
  password_data.set_origin("http://fake-site.com/");
  password_data.set_signon_realm("http://fake-site.com/");
  password_data.set_username_value("username-with-note");
  password_data.set_password_value("password");

  *password_data.mutable_notes()->mutable_unknown_fields() =
      kUnsupportedNotesField;

  sync_pb::PasswordSpecificsData_Notes_Note* note =
      password_data.mutable_notes()->add_note();
  note->set_value("note value");
  *note->mutable_unknown_fields() = kUnsupportedNoteField;

  passwords_helper::InjectKeystoreEncryptedServerPassword(password_data,
                                                          GetFakeServer());

  // Sign in and enable Sync.
  ASSERT_TRUE(SetupSync());
  ASSERT_TRUE(GetSyncService(0)->GetActiveDataTypes().Has(syncer::PASSWORDS));

  // Make a local update to the password note.
  PasswordForm form;
  form.signon_realm = "http://fake-site.com/";
  form.url = GURL("http://fake-site.com/");
  form.username_value = u"username-with-note";
  form.password_value = PasswordString(u"password");
  form.notes.emplace_back(u"new note value",
                          /*date_created=*/base::Time::Now());
  form.in_store = GetStoreType();
  GetPasswordStoreInterface()->UpdateLogin(
      password_manager::FromPasswordForm(form));

  // Add an obsolete password to make sure that the server has received the
  // update. Otherwise, calling count match could finish before the local update
  // actually goes through (as there is already 1 password entity on the
  // server).
  GetPasswordStoreInterface()->AddLogin(password_manager::FromPasswordForm(
      CreateTestPasswordForm(2, GetStoreType())));
  ASSERT_TRUE(
      ServerCountMatchStatusChecker(GetFakeServer(), syncer::PASSWORDS, 2)
          .Wait());

  // Check that the password note was updated and the commit preserved the data
  // for an unsupported field.
  std::unique_ptr<syncer::CryptographerImpl> cryptographer =
      syncer::CryptographerImpl::FromSingleKeyForTesting(
          base::Base64Encode(fake_server_->GetKeystoreKeys().back()),
          syncer::KeyDerivationParams::CreateForPbkdf2());

  const std::vector<sync_pb::SyncEntity> entities =
      fake_server_->GetSyncEntitiesByDataType(syncer::PASSWORDS);
  for (const sync_pb::SyncEntity& entity : entities) {
    // Find the password with the notes.
    sync_pb::PasswordSpecificsData decrypted;
    cryptographer->Decrypt(entity.specifics().password().encrypted(),
                           &decrypted);
    if (decrypted.username_value() != "username-with-note") {
      continue;
    }
    EXPECT_EQ(kUnsupportedNotesField, decrypted.notes().unknown_fields());
    ASSERT_EQ(1, decrypted.notes().note_size());
    sync_pb::PasswordSpecificsData_Notes_Note decrypted_note =
        decrypted.notes().note(0);
    EXPECT_EQ("new note value", decrypted_note.value());
    EXPECT_EQ(kUnsupportedNoteField, decrypted_note.unknown_fields());
  }
}

IN_PROC_BROWSER_TEST_P(SingleClientPasswordsSyncTest,
                       ClientReadsNotesFromTheBackup) {
  base::HistogramTester histogram_tester;

  const std::string& kEncryptionPassphrase =
      base::Base64Encode(GetFakeServer()->GetKeystoreKeys().back());

  // Add an entity on the server that does *not* have the notes field set.
  sync_pb::PasswordSpecificsData password_data;
  password_data.set_origin("http://fake-site.com/");
  password_data.set_signon_realm("http://fake-site.com/");
  password_data.set_username_value("username");
  password_data.set_password_value("password");
  passwords_helper::InjectKeystoreEncryptedServerPassword(password_data,
                                                          GetFakeServer());

  // Set the notes backup field to simulate a notes backup preserved by the
  // server upon a commit from a legacy client that didn't set the notes field
  // in the password specifics data.
  std::vector<sync_pb::SyncEntity> server_passwords =
      GetFakeServer()->GetSyncEntitiesByDataType(syncer::PASSWORDS);
  ASSERT_EQ(1ul, server_passwords.size());
  std::string entity_id = server_passwords[0].id_string();
  sync_pb::EntitySpecifics specifics = server_passwords[0].specifics();
  sync_pb::PasswordSpecifics* password_specifics = specifics.mutable_password();
  std::unique_ptr<syncer::CryptographerImpl> cryptographer =
      syncer::CryptographerImpl::FromSingleKeyForTesting(
          kEncryptionPassphrase,
          syncer::KeyDerivationParams::CreateForPbkdf2());
  sync_pb::PasswordSpecificsData_Notes notes;
  sync_pb::PasswordSpecificsData_Notes_Note* note = notes.add_note();
  note->set_value("some important note");
  cryptographer->Encrypt(notes,
                         password_specifics->mutable_encrypted_notes_backup());
  GetFakeServer()->ModifyEntitySpecifics(entity_id, specifics);

  // The server now should have one password entity.
  ASSERT_THAT(fake_server_->GetSyncEntitiesByDataType(syncer::PASSWORDS),
              testing::SizeIs(1));

  // Enable sync to download the passwords on the server.
  ASSERT_TRUE(SetupClients());

  ASSERT_TRUE(SetupSync());
  ASSERT_TRUE(PasswordSyncActiveChecker(GetSyncService(0)).Wait());

  // The local store should contain the note since the client should read the
  // backup when the note in the specifics data isn't set.
  EXPECT_THAT(passwords_helper::GetAllLogins(GetPasswordStoreInterface()),
              Contains(Pointee(AllOf(
                  Field(&PasswordForm::signon_realm, "http://fake-site.com/"),
                  Field(&PasswordForm::username_value, u"username"),
                  Field(&PasswordForm::password_value,
                        Property(&PasswordString::value, u"password")),
                  Field(&PasswordForm::notes,
                        Contains(Field(&password_manager::PasswordNote::value,
                                       u"some important note")))))));
  histogram_tester.ExpectUniqueSample("Sync.PasswordNotesStateInUpdate2",
                                      /*kSetOnlyInBackupNonEmpty*/ 6, 1);
}

IN_PROC_BROWSER_TEST_P(SingleClientPasswordsSyncTest,
                       ClientIgnoresNotesBackupEncryptedWithDifferentKey) {
  ASSERT_TRUE(SetupSync());
  ASSERT_TRUE(ServerPassphraseTypeChecker(
                  GetFakeServer(), syncer::PassphraseType::kKeystorePassphrase)
                  .Wait());

  // Switch to a custom passphrase so both the prior keystore key and the new
  // custom passphrase key exist in the client's key bag.
  const std::string kCustomPassphrase = "custom_passphrase";
  GetSyncService(0)->GetUserSettings()->SetEncryptionPassphrase(
      kCustomPassphrase);
  ASSERT_TRUE(ServerPassphraseTypeChecker(
                  GetFakeServer(), syncer::PassphraseType::kCustomPassphrase)
                  .Wait());
  ASSERT_TRUE(CommittedAllNudgedChangesChecker(GetSyncService(0)).Wait());

  sync_pb::NigoriSpecifics nigori;
  ASSERT_TRUE(fake_server::GetServerNigori(GetFakeServer(), &nigori));
  const syncer::KeyDerivationParams custom_key_derivation_params =
      syncer::InitCustomPassphraseKeyDerivationParamsFromNigori(nigori);
  std::unique_ptr<syncer::CryptographerImpl> custom_cryptographer =
      syncer::CryptographerImpl::FromSingleKeyForTesting(
          kCustomPassphrase, custom_key_derivation_params);

  // Encrypt a non-empty notes backup blob under the custom passphrase key.
  sync_pb::PasswordSpecificsData_Notes backup_notes;
  backup_notes.add_note()->set_value("custom_passphrase_note");
  sync_pb::EncryptedData custom_encrypted_notes_backup;
  ASSERT_TRUE(custom_cryptographer->Encrypt(backup_notes,
                                            &custom_encrypted_notes_backup));

  // Inject entity 1: `encrypted` uses the keystore key (without `notes`), while
  // `encrypted_notes_backup` uses the custom passphrase key.
  sync_pb::PasswordSpecificsData mismatched_key_data;
  mismatched_key_data.set_origin("https://mismatched-key.example/");
  mismatched_key_data.set_signon_realm("https://mismatched-key.example/");
  mismatched_key_data.set_username_value("user1");
  mismatched_key_data.set_password_value("pass1");
  passwords_helper::InjectKeystoreEncryptedServerPassword(mismatched_key_data,
                                                          GetFakeServer());
  {
    std::vector<sync_pb::SyncEntity> server_passwords =
        GetFakeServer()->GetSyncEntitiesByDataType(syncer::PASSWORDS);
    ASSERT_EQ(1ul, server_passwords.size());
    sync_pb::EntitySpecifics specifics = server_passwords[0].specifics();
    ASSERT_NE(specifics.password().encrypted().key_name(),
              custom_encrypted_notes_backup.key_name());
    *specifics.mutable_password()->mutable_encrypted_notes_backup() =
        custom_encrypted_notes_backup;
    ASSERT_TRUE(GetFakeServer()->ModifyEntitySpecifics(
        server_passwords[0].id_string(), specifics));
  }

  // Inject entity 2: both blobs use the custom passphrase key, with `notes`
  // omitted from `encrypted`.
  sync_pb::PasswordSpecificsData same_key_data;
  same_key_data.set_origin("https://same-key.example/");
  same_key_data.set_signon_realm("https://same-key.example/");
  same_key_data.set_username_value("user2");
  same_key_data.set_password_value("pass2");
  passwords_helper::InjectEncryptedServerPassword(
      same_key_data, kCustomPassphrase, custom_key_derivation_params,
      GetFakeServer());
  {
    std::vector<sync_pb::SyncEntity> server_passwords =
        GetFakeServer()->GetSyncEntitiesByDataType(syncer::PASSWORDS);
    ASSERT_EQ(2ul, server_passwords.size());
    bool updated = false;
    for (const sync_pb::SyncEntity& entity : server_passwords) {
      if (entity.specifics().password().encrypted().key_name() ==
          custom_encrypted_notes_backup.key_name()) {
        sync_pb::EntitySpecifics specifics = entity.specifics();
        *specifics.mutable_password()->mutable_encrypted_notes_backup() =
            custom_encrypted_notes_backup;
        ASSERT_TRUE(GetFakeServer()->ModifyEntitySpecifics(entity.id_string(),
                                                           specifics));
        updated = true;
      }
    }
    ASSERT_TRUE(updated);
  }

  base::HistogramTester histogram_tester;
  ASSERT_TRUE(GetClient(0)->TriggerRefreshAndWait({syncer::PASSWORDS}));

  // Entity 1 must sync its password without adopting the mismatched-key backup;
  // entity 2 uses the same key for both blobs and still adopts the backup note.
  EXPECT_THAT(
      passwords_helper::GetAllLogins(GetPasswordStoreInterface()),
      UnorderedElementsAre(
          Pointee(AllOf(Field(&PasswordForm::signon_realm,
                              "https://mismatched-key.example/"),
                        Field(&PasswordForm::username_value, u"user1"),
                        Field(&PasswordForm::password_value,
                              Property(&PasswordString::value, u"pass1")),
                        Field(&PasswordForm::notes, IsEmpty()))),
          Pointee(AllOf(
              Field(&PasswordForm::signon_realm, "https://same-key.example/"),
              Field(&PasswordForm::username_value, u"user2"),
              Field(&PasswordForm::password_value,
                    Property(&PasswordString::value, u"pass2")),
              Field(&PasswordForm::notes,
                    Contains(Field(&password_manager::PasswordNote::value,
                                   u"custom_passphrase_note")))))));

  histogram_tester.ExpectBucketCount("Sync.PasswordNotesStateInUpdate2",
                                     /*kSetOnlyInBackupNonEmpty*/ 6, 1);
  histogram_tester.ExpectBucketCount("Sync.PasswordNotesStateInUpdate2",
                                     /*kSetOnlyInBackupWithDifferentKey*/ 4, 1);
}

IN_PROC_BROWSER_TEST_P(SingleClientPasswordsSyncTest, Delete) {
  ASSERT_TRUE(SetupClients());

  const PasswordForm form0 = CreateTestPasswordForm(0, GetStoreType());
  GetPasswordStoreInterface()->AddLogin(
      password_manager::FromPasswordForm(form0));

  ASSERT_TRUE(SetupSync());
  ASSERT_EQ(
      1ul,
      GetFakeServer()->GetSyncEntitiesByDataType(syncer::PASSWORDS).size());

  const base::Location kDeletionLocation = FROM_HERE;
  GetPasswordStoreInterface()->RemoveLogin(
      kDeletionLocation, password_manager::FromPasswordForm(form0));

  // Wait until there are no passwords in the FakeServer.
  EXPECT_TRUE(ServerPasswordsEqualityChecker(
                  GetFakeServer(), {}, "",
                  syncer::KeyDerivationParams::CreateForPbkdf2())
                  .Wait());

  EXPECT_THAT(
      GetFakeServer()->GetCommittedDeletionOrigins(syncer::DataType::PASSWORDS),
      ElementsAre(syncer::MatchesDeletionOrigin(
          version_info::GetVersionNumber(), kDeletionLocation)));
}

}  // namespace
