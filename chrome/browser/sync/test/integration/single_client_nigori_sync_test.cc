// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/sync_ui_util.h"
#include "chrome/browser/sync/test/integration/bookmarks_helper.h"
#include "chrome/browser/sync/test/integration/cookie_helper.h"
#include "chrome/browser/sync/test/integration/encryption_helper.h"
#include "chrome/browser/sync/test/integration/password_sharing_invitation_helper.h"
#include "chrome/browser/sync/test/integration/passwords_helper.h"
#include "chrome/browser/sync/test/integration/single_client_status_change_checker.h"
#include "chrome/browser/sync/test/integration/status_change_checker.h"
#include "chrome/browser/sync/test/integration/sync_disabled_checker.h"
#include "chrome/browser/sync/test/integration/sync_engine_stopped_checker.h"
#include "chrome/browser/sync/test/integration/sync_service_impl_harness.h"
#include "chrome/browser/sync/test/integration/sync_test.h"
#include "chrome/browser/trusted_vault/trusted_vault_service_factory.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/browser_sync/browser_sync_switches.h"
#include "components/metrics/metrics_service.h"
#include "components/password_manager/core/browser/features/password_manager_features_util.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/password_store_interface.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/sync/base/data_type.h"
#include "components/sync/base/features.h"
#include "components/sync/base/time.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/engine/loopback_server/loopback_server_entity.h"
#include "components/sync/model/crypto/key_derivation_params.h"
#include "components/sync/model/crypto/nigori.h"
#include "components/sync/model/model_error.h"
#include "components/sync/nigori/cross_user_sharing_keys.h"
#include "components/sync/nigori/cross_user_sharing_public_private_key_pair.h"
#include "components/sync/nigori/cryptographer_impl.h"
#include "components/sync/protocol/nigori_local_data.pb.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_service_crypto.h"
#include "components/sync/service/sync_user_settings.h"
#include "components/sync/service/trusted_vault_synthetic_field_trial.h"
#include "components/sync/test/fake_server_nigori_helper.h"
#include "components/sync/test/nigori_test_utils.h"
#include "components/trusted_vault/command_line_switches.h"
#include "components/trusted_vault/features.h"
#include "components/trusted_vault/proto/vault.pb.h"
#include "components/trusted_vault/securebox.h"
#include "components/trusted_vault/standalone_trusted_vault_client.h"
#include "components/trusted_vault/standalone_trusted_vault_server_constants.h"
#include "components/trusted_vault/test/fake_security_domains_server.h"
#include "components/trusted_vault/trusted_vault_client.h"
#include "components/trusted_vault/trusted_vault_connection.h"
#include "components/trusted_vault/trusted_vault_histograms.h"
#include "components/trusted_vault/trusted_vault_server_constants.h"
#include "components/trusted_vault/trusted_vault_service.h"
#include "components/variations/synthetic_trial_registry.h"
#include "components/variations/variations_test_utils.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/test_launcher.h"
#include "google_apis/gaia/gaia_id.h"
#include "google_apis/gaia/gaia_switches.h"
#include "google_apis/gaia/gaia_urls.h"
#include "net/base/features.h"
#include "net/dns/mock_host_resolver.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/url_constants.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_switches.h"
#include "ash/strings/grit/ash_strings.h"
#include "chrome/browser/ash/sync/sync_error_notifier.h"
#include "chrome/browser/ash/sync/sync_error_notifier_factory.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "ui/message_center/message_center.h"
#include "ui/message_center/public/cpp/notification.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace {

using fake_server::GetServerNigori;
using fake_server::SetNigoriInFakeServer;
using password_sharing_helper::CreateDefaultIncomingInvitation;
using password_sharing_helper::CreateDefaultSenderDisplayInfo;
using password_sharing_helper::CreateEncryptedIncomingInvitationSpecifics;
using syncer::BuildCustomPassphraseNigoriSpecifics;
using syncer::BuildKeystoreNigoriSpecifics;
using syncer::BuildTrustedVaultNigoriSpecifics;
using syncer::KeyParamsForTesting;
using syncer::KeystoreKeyParamsForTesting;
using syncer::Pbkdf2PassphraseKeyParamsForTesting;
using syncer::TrustedVaultKeyParamsForTesting;
using testing::Contains;
using testing::ElementsAre;
using testing::Eq;
using testing::Field;
using testing::Ne;
using testing::NotNull;
using testing::SizeIs;

constexpr int kKeyPairVersion = 0;

// This constant matches SyncSigninDelegate's internal implementation when using
// fake accounts. Ideally it shouldn't be hardcoded here and instead the fake
// server that implements the retrieval page should be able to determine the
// gaia ID from cookies, but this is currently not implemented.
constexpr GaiaId::Literal kDefaultGaiaId("gaia_id_for_user1_gmail.com");

MATCHER_P(IsDataEncryptedWith, key_params, "") {
  const sync_pb::EncryptedData& encrypted_data = arg;
  std::unique_ptr<syncer::Nigori> nigori = syncer::Nigori::CreateByDerivation(
      syncer::NigoriPassKey::ForTesting(), key_params.derivation_params,
      key_params.password);
  return encrypted_data.key_name() == nigori->GetKeyName();
}

syncer::CrossUserSharingKeys GenerateNewKeyPair() {
  syncer::CrossUserSharingKeys cross_user_sharing_keys =
      syncer::CrossUserSharingKeys::CreateEmpty();
  syncer::CrossUserSharingPublicPrivateKeyPair key_pair =
      syncer::CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair();
  cross_user_sharing_keys.SetKeyPair(std::move(key_pair), kKeyPairVersion);
  return cross_user_sharing_keys;
}

class WifiConfigurationsSyncActiveChecker
    : public SingleClientStatusChangeChecker {
 public:
  explicit WifiConfigurationsSyncActiveChecker(
      syncer::SyncServiceImpl* sync_service)
      : SingleClientStatusChangeChecker(sync_service) {}
  ~WifiConfigurationsSyncActiveChecker() override = default;

  bool IsExitConditionSatisfied(std::ostream* os) override {
    *os << "Waiting for WIFI_CONFIGURATIONS sync to become active";
    return service()->GetActiveDataTypes().Has(syncer::WIFI_CONFIGURATIONS);
  }
};

// Used to wait until a tab closes.
class TabClosedChecker : public StatusChangeChecker,
                         public content::WebContentsObserver {
 public:
  explicit TabClosedChecker(content::WebContents* web_contents)
      : WebContentsObserver(web_contents) {
    DCHECK(web_contents);
  }

  TabClosedChecker(const TabClosedChecker&) = delete;
  TabClosedChecker& operator=(const TabClosedChecker&) = delete;

  ~TabClosedChecker() override = default;

  // StatusChangeChecker overrides.
  bool IsExitConditionSatisfied(std::ostream* os) override {
    *os << "Waiting for the tab to be closed";
    return closed_;
  }

  // content::WebContentsObserver overrides.
  void WebContentsDestroyed() override {
    closed_ = true;
    CheckExitCondition();
  }

 private:
  bool closed_ = false;
};

// Used to wait until IsTrustedVaultKeyRequiredForPreferredDataTypes() returns
// true.
class TrustedVaultKeyRequiredForPreferredDataTypesChecker
    : public SingleClientStatusChangeChecker {
 public:
  explicit TrustedVaultKeyRequiredForPreferredDataTypesChecker(
      syncer::SyncServiceImpl* service)
      : SingleClientStatusChangeChecker(service) {}
  ~TrustedVaultKeyRequiredForPreferredDataTypesChecker() override = default;

 protected:
  // StatusChangeChecker implementation.
  bool IsExitConditionSatisfied(std::ostream* os) override {
    *os << "Waiting until trusted vault key is required for preferred "
           "datatypes";
    return service()
        ->GetUserSettings()
        ->IsTrustedVaultKeyRequiredForPreferredDataTypes();
  }
};

class FakeSecurityDomainsServerMemberStatusChecker
    : public StatusChangeChecker,
      public trusted_vault::FakeSecurityDomainsServer::Observer {
 public:
  FakeSecurityDomainsServerMemberStatusChecker(
      size_t expected_member_count,
      const std::vector<uint8_t>& expected_trusted_vault_key,
      trusted_vault::FakeSecurityDomainsServer* server)
      : expected_member_count_(expected_member_count),
        expected_trusted_vault_key_(expected_trusted_vault_key),
        server_(server) {
    server_->AddObserver(this);
  }

  ~FakeSecurityDomainsServerMemberStatusChecker() override {
    server_->RemoveObserver(this);
  }

 protected:
  // StatusChangeChecker implementation.
  bool IsExitConditionSatisfied(std::ostream* os) override {
    *os << "Waiting for security domains server to have members with"
           " expected key.";
    if (const size_t member_count = server_->GetMemberCount(
            trusted_vault::SecurityDomainId::kChromeSync);
        member_count != expected_member_count_) {
      *os << "Security domains server member count (" << member_count
          << ") doesn't match expected value (" << expected_member_count_
          << ").";
      return false;
    }
    if (!server_->AllMembersHaveKey(
            trusted_vault::SecurityDomainId::kChromeSync,
            expected_trusted_vault_key_)) {
      *os << "Some members in security domains service don't have expected "
             "key.";
      return false;
    }
    return true;
  }

 private:
  // FakeSecurityDomainsServer::Observer implementation.
  void OnRequestHandled() override { CheckExitCondition(); }

  const size_t expected_member_count_;
  const std::vector<uint8_t> expected_trusted_vault_key_;
  const raw_ptr<trusted_vault::FakeSecurityDomainsServer> server_;
};

class SingleClientNigoriSyncTest
    : public SyncTest,
      public testing::WithParamInterface<SyncTest::SetupSyncMode> {
 public:
  SingleClientNigoriSyncTest() : SyncTest(SINGLE_CLIENT) {
    if (GetSetupSyncMode() == SyncTest::SetupSyncMode::kSyncTransportOnly) {
      scoped_feature_list_.InitAndEnableFeature(
          switches::kSyncEnableBookmarksInTransportMode);
    } else {
      // Skip sync-to-signin migration for sync-the-feature tests. This is to
      // avoid the sync state changing between the PRE_ tests.
      scoped_feature_list_.InitAndDisableFeature(
          switches::kMigrateSyncingUserToSignedIn);
    }
  }

  SingleClientNigoriSyncTest(const SingleClientNigoriSyncTest&) = delete;
  SingleClientNigoriSyncTest& operator=(const SingleClientNigoriSyncTest&) =
      delete;

  ~SingleClientNigoriSyncTest() override = default;

  SyncTest::SetupSyncMode GetSetupSyncMode() const override {
    return GetParam();
  }

  password_manager::PasswordForm::Store GetPasswordStoreType() const {
    if (GetSetupSyncMode() == SetupSyncMode::kSyncTransportOnly) {
      return password_manager::PasswordForm::Store::kAccountStore;
    }
    return password_manager::PasswordForm::Store::kProfileStore;
  }

  password_manager::PasswordStoreInterface* GetPasswordStore() {
    return passwords_helper::GetPasswordStoreInterface(0,
                                                       GetPasswordStoreType());
  }

  [[nodiscard]] bool WaitForPasswordForms(
      const std::vector<password_manager::PasswordForm>& forms) const {
    return PasswordFormsChecker(0, forms, GetPasswordStoreType()).Wait();
  }

  std::vector<variations::ActiveGroupId> GetSyntheticFieldTrials() {
    return g_browser_process->metrics_service()
        ->GetSyntheticTrialRegistry()
        ->GetCurrentSyntheticFieldTrialsForTest();
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    /* no prefix */,
    SingleClientNigoriSyncTest,
    GetSyncTestModes(),
    testing::PrintToStringParamName());

class SingleClientNigoriSyncTestWithNotAwaitQuiescence
    : public SingleClientNigoriSyncTest {
 public:
  SingleClientNigoriSyncTestWithNotAwaitQuiescence() = default;

  SingleClientNigoriSyncTestWithNotAwaitQuiescence(
      const SingleClientNigoriSyncTestWithNotAwaitQuiescence&) = delete;
  SingleClientNigoriSyncTestWithNotAwaitQuiescence& operator=(
      const SingleClientNigoriSyncTestWithNotAwaitQuiescence&) = delete;

  ~SingleClientNigoriSyncTestWithNotAwaitQuiescence() override = default;

  bool TestUsesSelfNotifications() override {
    // This test fixture is used with tests, which expect SetupSync() to be
    // waiting for completion, but not for quiescence, because it can't be
    // achieved and isn't needed.
    return false;
  }
};

INSTANTIATE_TEST_SUITE_P(
    /* no prefix */,
    SingleClientNigoriSyncTestWithNotAwaitQuiescence,
    GetSyncTestModes(),
    testing::PrintToStringParamName());

class SingleClientNigoriCrossUserSharingPublicPrivateKeyPairSyncTest
    : public SingleClientNigoriSyncTest {
 public:
  SingleClientNigoriCrossUserSharingPublicPrivateKeyPairSyncTest() = default;
  SingleClientNigoriCrossUserSharingPublicPrivateKeyPairSyncTest(
      const SingleClientNigoriCrossUserSharingPublicPrivateKeyPairSyncTest&) =
      delete;
  SingleClientNigoriCrossUserSharingPublicPrivateKeyPairSyncTest& operator=(
      const SingleClientNigoriCrossUserSharingPublicPrivateKeyPairSyncTest&) =
      delete;

  ~SingleClientNigoriCrossUserSharingPublicPrivateKeyPairSyncTest() override =
      default;

  void InjectInvitationToServer(
      const sync_pb::IncomingPasswordSharingInvitationSpecifics&
          invitation_specifics) {
    sync_pb::EntitySpecifics specifics;
    specifics.mutable_incoming_password_sharing_invitation()->CopyFrom(
        invitation_specifics);
    GetFakeServer()->InjectEntity(
        syncer::PersistentUniqueClientEntity::CreateFromSpecificsForTesting(
            /*non_unique_name=*/"",
            /*client_tag=*/
            specifics.incoming_password_sharing_invitation().guid(), specifics,
            /*creation_time=*/0, /*last_modified_time=*/0));
  }

  // Returns the current public key from the server.
  sync_pb::CrossUserSharingPublicKey GetPublicKeyFromServer() const {
    sync_pb::NigoriSpecifics nigori_specifics;
    CHECK(fake_server::GetServerNigori(GetFakeServer(), &nigori_specifics));
    CHECK(nigori_specifics.has_cross_user_sharing_public_key());
    return nigori_specifics.cross_user_sharing_public_key();
  }

  void InjectNigoriWithCrossUserSharingKey(
      const std::vector<uint8_t>& keystore_key,
      const syncer::CrossUserSharingKeys& key_pair) {
    const KeyParamsForTesting keystore_key_params =
        KeystoreKeyParamsForTesting(keystore_key);
    SetNigoriInFakeServer(
        BuildKeystoreNigoriSpecificsWithCrossUserSharingKeys(
            /*keybag_keys_params=*/{keystore_key_params},
            /*keystore_decryptor_params*/ {keystore_key_params},
            /*keystore_key_params=*/keystore_key_params,
            /*cross_user_sharing_keys=*/key_pair,
            /*cross_user_sharing_public_key=*/
            syncer::CrossUserSharingPublicKey::CreateByImport(
                key_pair.GetKeyPair(kKeyPairVersion).GetRawPublicKey())
                .value(),
            /*cross_user_sharing_public_key_version=*/kKeyPairVersion),
        GetFakeServer());
  }

  // This method injects a Nigori node with two different generated keys for
  // public and private keys. This causes the key pair to mismatch.
  void InjectNigoriWithCorruptedCrossUserSharingKey(
      const std::vector<uint8_t>& keystore_key) {
    const KeyParamsForTesting keystore_key_params =
        KeystoreKeyParamsForTesting(keystore_key);
    SetNigoriInFakeServer(
        BuildKeystoreNigoriSpecificsWithCrossUserSharingKeys(
            /*keybag_keys_params=*/{keystore_key_params},
            /*keystore_decryptor_params*/ {keystore_key_params},
            /*keystore_key_params=*/keystore_key_params,
            /*cross_user_sharing_keys=*/GenerateNewKeyPair(),
            /*cross_user_sharing_public_key=*/
            syncer::CrossUserSharingPublicKey::CreateByImport(
                GenerateNewKeyPair()
                    .GetKeyPair(kKeyPairVersion)
                    .GetRawPublicKey())
                .value(),
            /*cross_user_sharing_public_key_version=*/kKeyPairVersion),
        GetFakeServer());
  }

  // Waits for the Nigori node to be downloaded from the server. Avoid using
  // this method if possible (e.g. prefer waiting for passphrase type change).
  bool WaitForNigoriDownloaded() {
    // There is no easy way to wait for Cryptographer update to make it sure
    // that the new key pair is propagated, so use bookmarks to verify that
    // there was a sync cycle before testing password sharing.
    // TODO(crbug.com/41483767): consider waiting for Cryptographer update
    // rather than relying on bookmarks.
    GetFakeServer()->InjectEntity(bookmarks_helper::CreateBookmarkServerEntity(
        u"title", GURL("http://abc.com")));
    return bookmarks_helper::BookmarksTitleChecker(0, u"title", 1).Wait();
  }
};

INSTANTIATE_TEST_SUITE_P(
    /* no prefix */,
    SingleClientNigoriCrossUserSharingPublicPrivateKeyPairSyncTest,
    GetSyncTestModes(),
    testing::PrintToStringParamName());

IN_PROC_BROWSER_TEST_P(SingleClientNigoriSyncTest,
                       ShouldCommitKeystoreNigoriWhenReceivedDefault) {
  // SetupSync() should make FakeServer send default NigoriSpecifics.
  ASSERT_TRUE(SetupSync());
  // TODO(crbug.com/40609954): we may want to actually wait for specifics update
  // in fake server. Due to implementation details it's not currently needed.
  sync_pb::NigoriSpecifics specifics;
  EXPECT_TRUE(GetServerNigori(GetFakeServer(), &specifics));

  const std::vector<std::vector<uint8_t>>& keystore_keys =
      GetFakeServer()->GetKeystoreKeys();
  ASSERT_THAT(keystore_keys, SizeIs(1));
  EXPECT_THAT(
      specifics.encryption_keybag(),
      IsDataEncryptedWith(KeystoreKeyParamsForTesting(keystore_keys.back())));
  EXPECT_THAT(specifics.passphrase_type(),
              Eq(sync_pb::NigoriSpecifics::KEYSTORE_PASSPHRASE));
  EXPECT_TRUE(specifics.keybag_is_frozen());
  EXPECT_TRUE(specifics.has_keystore_migration_time());
}

// Tests that client can decrypt passwords, encrypted with implicit passphrase.
// Test first injects implicit passphrase Nigori and encrypted password form to
// fake server and then checks that client successfully received and decrypted
// this password form.
IN_PROC_BROWSER_TEST_P(SingleClientNigoriSyncTest,
                       ShouldDecryptWithImplicitPassphraseNigori) {
  const KeyParamsForTesting kKeyParams =
      Pbkdf2PassphraseKeyParamsForTesting("passphrase");
  sync_pb::NigoriSpecifics specifics;
  std::unique_ptr<syncer::CryptographerImpl> cryptographer =
      syncer::CryptographerImpl::FromSingleKeyForTesting(
          kKeyParams.password, kKeyParams.derivation_params);
  *specifics.mutable_encryption_keybag() =
      cryptographer->ExportEncryptedKeyBag();
  SetNigoriInFakeServer(specifics, GetFakeServer());

  const password_manager::PasswordForm password_form =
      passwords_helper::CreateTestPasswordForm(0, GetPasswordStoreType());
  passwords_helper::InjectEncryptedServerPassword(
      password_form, kKeyParams.password, kKeyParams.derivation_params,
      GetFakeServer());

  ASSERT_TRUE(SetupSync());
  EXPECT_TRUE(GetSyncService(0)->GetUserSettings()->SetDecryptionPassphrase(
      kKeyParams.password));
  EXPECT_TRUE(WaitForPasswordForms({password_form}));
}

// Tests that client can decrypt passwords, encrypted with keystore key in case
// Nigori node contains only this key. We first inject keystore Nigori and
// encrypted password form to fake server and then check that client
// successfully received and decrypted this password form.
IN_PROC_BROWSER_TEST_P(SingleClientNigoriSyncTest,
                       ShouldDecryptWithKeystoreNigori) {
  const std::vector<std::vector<uint8_t>>& keystore_keys =
      GetFakeServer()->GetKeystoreKeys();
  ASSERT_THAT(keystore_keys, SizeIs(1));
  const KeyParamsForTesting kKeystoreKeyParams =
      KeystoreKeyParamsForTesting(keystore_keys.back());
  SetNigoriInFakeServer(BuildKeystoreNigoriSpecifics(
                            /*keybag_keys_params=*/{kKeystoreKeyParams},
                            /*keystore_decryptor_params=*/kKeystoreKeyParams,
                            /*keystore_key_params=*/kKeystoreKeyParams),
                        GetFakeServer());

  const password_manager::PasswordForm password_form =
      passwords_helper::CreateTestPasswordForm(0, GetPasswordStoreType());
  passwords_helper::InjectEncryptedServerPassword(
      password_form, kKeystoreKeyParams.password,
      kKeystoreKeyParams.derivation_params, GetFakeServer());
  ASSERT_TRUE(SetupSync());
  EXPECT_TRUE(WaitForPasswordForms({password_form}));
}

IN_PROC_BROWSER_TEST_P(
    SingleClientNigoriSyncTest,
    UnexpectedEncryptedIncrementalUpdateShouldBeDecryptedAndReCommitted) {
  // Init NIGORI with a single encryption key.
  const std::vector<std::vector<uint8_t>>& keystore_keys =
      GetFakeServer()->GetKeystoreKeys();
  ASSERT_THAT(keystore_keys, SizeIs(1));
  const KeyParamsForTesting kKeystoreKeyParams =
      KeystoreKeyParamsForTesting(keystore_keys.back());
  SetNigoriInFakeServer(BuildKeystoreNigoriSpecifics(
                            /*keybag_keys_params=*/{kKeystoreKeyParams},
                            /*keystore_decryptor_params=*/kKeystoreKeyParams,
                            /*keystore_key_params=*/kKeystoreKeyParams),
                        GetFakeServer());

  ASSERT_TRUE(SetupSync());

  // Despite BOOKMARKS not being an encrypted type, send an update encrypted
  // with the single key known to this client. This happens after SetupSync(),
  // so it's an incremental update.
  ASSERT_FALSE(
      GetSyncService(0)->GetUserSettings()->GetAllEncryptedDataTypes().Has(
          syncer::DataType::BOOKMARKS));
  const std::u16string kTitle = u"Bookmark title";
  const GURL kUrl = GURL("https://g.com");
  std::unique_ptr<syncer::LoopbackServerEntity> bookmark =
      bookmarks_helper::CreateBookmarkServerEntity(kTitle, kUrl);
  bookmark->SetSpecifics(syncer::GetEncryptedBookmarkEntitySpecifics(
      bookmark->GetSpecifics().bookmark(), kKeystoreKeyParams));
  GetFakeServer()->InjectEntity(std::move(bookmark));

  // The client should decrypt the update and re-commit an unencrypted version.
  EXPECT_TRUE(bookmarks_helper::BookmarksTitleChecker(0, kTitle, 1).Wait());
  EXPECT_TRUE(bookmarks_helper::ServerBookmarksEqualityChecker(
                  GetFakeServer(), {{kTitle, kUrl}},
                  /*cryptographer=*/nullptr)
                  .Wait());
}

// Tests that client can decrypt passwords, encrypted with primary key, while
// Nigori node is in backward-compatible keystore mode (i.e. primary key isn't
// a keystore key, but keystore decryptor token contains this key and encrypted
// with a keystore key).
IN_PROC_BROWSER_TEST_P(SingleClientNigoriSyncTest,
                       ShouldDecryptWithBackwardCompatibleKeystoreNigori) {
  const std::vector<std::vector<uint8_t>>& keystore_keys =
      GetFakeServer()->GetKeystoreKeys();
  ASSERT_THAT(keystore_keys, SizeIs(1));
  const KeyParamsForTesting kKeystoreKeyParams =
      KeystoreKeyParamsForTesting(keystore_keys.back());
  const KeyParamsForTesting kPrimaryKeyParams =
      Pbkdf2PassphraseKeyParamsForTesting("password");
  SetNigoriInFakeServer(
      BuildKeystoreNigoriSpecifics(
          /*keybag_keys_params=*/{kPrimaryKeyParams, kKeystoreKeyParams},
          /*keystore_decryptor_params*/ {kPrimaryKeyParams},
          /*keystore_key_params=*/kKeystoreKeyParams),
      GetFakeServer());
  const password_manager::PasswordForm password_form =
      passwords_helper::CreateTestPasswordForm(0, GetPasswordStoreType());
  passwords_helper::InjectEncryptedServerPassword(
      password_form, kPrimaryKeyParams.password,
      kPrimaryKeyParams.derivation_params, GetFakeServer());
  ASSERT_TRUE(SetupSync());
  EXPECT_TRUE(WaitForPasswordForms({password_form}));
}

// Tests that when `keystore_decryptor_token` is non-decryptable (corrupted) in
// backward-compatible keystore mode, the client reports keystore keys required
// and does not accept a passphrase for decryption.
IN_PROC_BROWSER_TEST_P(
    SingleClientNigoriSyncTest,
    ShouldRequireKeystoreKeysWhenBackwardCompatibleKeystoreDecryptorCorrupted) {
  const std::vector<std::vector<uint8_t>>& keystore_keys =
      GetFakeServer()->GetKeystoreKeys();
  ASSERT_THAT(keystore_keys, SizeIs(1));

  // Emulates mismatch between keystore key returned by the server and keystore
  // key used in NigoriSpecifics.
  std::vector<uint8_t> corrupted_keystore_key = keystore_keys[0];
  corrupted_keystore_key.push_back(42u);
  const KeyParamsForTesting kKeystoreKeyParams =
      KeystoreKeyParamsForTesting(corrupted_keystore_key);
  const KeyParamsForTesting kPrimaryKeyParams =
      Pbkdf2PassphraseKeyParamsForTesting("password");
  SetNigoriInFakeServer(
      BuildKeystoreNigoriSpecifics(
          /*keybag_keys_params=*/{kPrimaryKeyParams, kKeystoreKeyParams},
          /*keystore_decryptor_params*/ {kPrimaryKeyParams},
          /*keystore_key_params=*/kKeystoreKeyParams),
      GetFakeServer());

  const password_manager::PasswordForm password_form =
      passwords_helper::CreateTestPasswordForm(0, GetPasswordStoreType());
  passwords_helper::InjectEncryptedServerPassword(
      password_form, kPrimaryKeyParams.password,
      kPrimaryKeyParams.derivation_params, GetFakeServer());
  ASSERT_TRUE(SetupSync(NO_WAITING));

  EXPECT_TRUE(KeystoreKeysRequiredChecker(GetSyncService(0)).Wait());
  EXPECT_FALSE(GetSyncService(0)->GetActiveDataTypes().Has(syncer::PASSWORDS));
  EXPECT_FALSE(GetSyncService(0)->GetUserSettings()->IsPassphraseRequired());
}

IN_PROC_BROWSER_TEST_P(
    SingleClientNigoriSyncTest,
    ShouldFollowRewritingKeystoreMigrationWhenDataNonDecryptable) {
  // Setup with implicit passphrase.
  const KeyParamsForTesting kPassphraseKeyParams =
      Pbkdf2PassphraseKeyParamsForTesting("passphrase");
  sync_pb::NigoriSpecifics specifics;
  std::unique_ptr<syncer::CryptographerImpl> cryptographer =
      syncer::CryptographerImpl::FromSingleKeyForTesting(
          kPassphraseKeyParams.password,
          kPassphraseKeyParams.derivation_params);
  *specifics.mutable_encryption_keybag() =
      cryptographer->ExportEncryptedKeyBag();
  SetNigoriInFakeServer(specifics, GetFakeServer());

  // Mimic passwords encrypted with implicit passphrase stored by the server.
  const password_manager::PasswordForm password_form1 =
      passwords_helper::CreateTestPasswordForm(1, GetPasswordStoreType());
  passwords_helper::InjectEncryptedServerPassword(
      password_form1, kPassphraseKeyParams.password,
      kPassphraseKeyParams.derivation_params, GetFakeServer());

  ASSERT_TRUE(SetupSync());
  ASSERT_TRUE(PassphraseRequiredChecker(GetSyncService(0)).Wait());

  // Add local passwords.
  const password_manager::PasswordForm password_form2 =
      passwords_helper::CreateTestPasswordForm(2, GetPasswordStoreType());
  GetPasswordStore()->AddLogin(
      password_manager::FromPasswordForm(password_form2));

  // Mimic server-side keystore migration:
  // 1. Issue CLIENT_DATA_OBSOLETE.
  // 2. Delete server-side passwords (without creating tombstones).
  // 3. Rewrite server-side nigori with keystore one (this also triggers an
  // invalidation, so client should see CLIENT_DATA_OBSOLETE).
  GetFakeServer()->TriggerError(sync_pb::SyncEnums::CLIENT_DATA_OBSOLETE);
  GetFakeServer()->DeleteAllEntitiesForDataType(syncer::PASSWORDS);

  const std::vector<std::vector<uint8_t>>& keystore_keys =
      GetFakeServer()->GetKeystoreKeys();
  ASSERT_THAT(keystore_keys, SizeIs(1));
  const KeyParamsForTesting kKeystoreKeyParams =
      KeystoreKeyParamsForTesting(keystore_keys.back());
  SetNigoriInFakeServer(BuildKeystoreNigoriSpecifics(
                            /*keybag_keys_params=*/{kKeystoreKeyParams},
                            /*keystore_decryptor_params*/ {kKeystoreKeyParams},
                            /*keystore_key_params=*/kKeystoreKeyParams),
                        GetFakeServer());
  // Nigori change triggers invalidation, so client should observe
  // CLIENT_DATA_OBSOLETE and stop the engine.
  ASSERT_TRUE(syncer::SyncEngineStoppedChecker(GetSyncService(0)).Wait());

  // Make server return SUCCESS so that sync can initialize.
  GetFakeServer()->TriggerError(sync_pb::SyncEnums::SUCCESS);
  ASSERT_TRUE(GetClient(0)->AwaitEngineInitialization());

  // Verify client and server side state (|password_form1| is lost, while
  // |password_form2| is retained and committed to the server).
  EXPECT_TRUE(WaitForPasswordForms({password_form2}));
  EXPECT_TRUE(
      ServerPasswordsEqualityChecker(GetFakeServer(), {password_form2},
                                     kKeystoreKeyParams.password,
                                     kKeystoreKeyParams.derivation_params)
          .Wait());
}

IN_PROC_BROWSER_TEST_P(
    SingleClientNigoriSyncTest,
    ShouldFollowRewritingKeystoreMigrationWhenDataDecryptable) {
  // Setup with implicit passphrase.
  const KeyParamsForTesting kPassphraseKeyParams =
      Pbkdf2PassphraseKeyParamsForTesting("passphrase");
  sync_pb::NigoriSpecifics specifics;
  std::unique_ptr<syncer::CryptographerImpl> cryptographer =
      syncer::CryptographerImpl::FromSingleKeyForTesting(
          kPassphraseKeyParams.password,
          kPassphraseKeyParams.derivation_params);
  *specifics.mutable_encryption_keybag() =
      cryptographer->ExportEncryptedKeyBag();
  SetNigoriInFakeServer(specifics, GetFakeServer());

  // Mimic passwords encrypted with implicit passphrase stored by the server.
  const password_manager::PasswordForm password_form1 =
      passwords_helper::CreateTestPasswordForm(1, GetPasswordStoreType());
  passwords_helper::InjectEncryptedServerPassword(
      password_form1, kPassphraseKeyParams.password,
      kPassphraseKeyParams.derivation_params, GetFakeServer());

  ASSERT_TRUE(SetupSync());
  ASSERT_TRUE(PassphraseRequiredChecker(GetSyncService(0)).Wait());

  // Mimic that passphrase is provided by the user.
  ASSERT_TRUE(GetSyncService(0)->GetUserSettings()->SetDecryptionPassphrase(
      kPassphraseKeyParams.password));
  ASSERT_TRUE(PassphraseAcceptedChecker(GetSyncService(0)).Wait());
  ASSERT_TRUE(WaitForPasswordForms({password_form1}));

  // Add local passwords.
  const password_manager::PasswordForm password_form2 =
      passwords_helper::CreateTestPasswordForm(2, GetPasswordStoreType());
  GetPasswordStore()->AddLogin(
      password_manager::FromPasswordForm(password_form2));

  // Mimic server-side keystore migration:
  // 1. Issue CLIENT_DATA_OBSOLETE.
  // 2. Delete server-side passwords (without creating tombstones).
  // 3. Rewrite server-side nigori with keystore one (this also triggers an
  // invalidation, so client should see CLIENT_DATA_OBSOLETE).
  GetFakeServer()->TriggerError(sync_pb::SyncEnums::CLIENT_DATA_OBSOLETE);
  GetFakeServer()->DeleteAllEntitiesForDataType(syncer::PASSWORDS);

  const std::vector<std::vector<uint8_t>>& keystore_keys =
      GetFakeServer()->GetKeystoreKeys();
  ASSERT_THAT(keystore_keys, SizeIs(1));
  const KeyParamsForTesting kKeystoreKeyParams =
      KeystoreKeyParamsForTesting(keystore_keys.back());
  SetNigoriInFakeServer(BuildKeystoreNigoriSpecifics(
                            /*keybag_keys_params=*/{kKeystoreKeyParams},
                            /*keystore_decryptor_params*/ {kKeystoreKeyParams},
                            /*keystore_key_params=*/kKeystoreKeyParams),
                        GetFakeServer());
  // Nigori change triggers invalidation, so client should observe
  // CLIENT_DATA_OBSOLETE and stop the engine.
  ASSERT_TRUE(syncer::SyncEngineStoppedChecker(GetSyncService(0)).Wait());

  // Make server return SUCCESS so that sync can initialize.
  GetFakeServer()->TriggerError(sync_pb::SyncEnums::SUCCESS);
  ASSERT_TRUE(GetClient(0)->AwaitEngineInitialization());

  // Verify client and server side state.
  if (GetSetupSyncMode() == SyncTest::SetupSyncMode::kSyncTransportOnly) {
    // In transport mode, previous passwords should have been lost. However,
    // newly-created passwords should be uploaded using the keystore key.
    const password_manager::PasswordForm password_form3 =
        passwords_helper::CreateTestPasswordForm(3, GetPasswordStoreType());
    GetPasswordStore()->AddLogin(
        password_manager::FromPasswordForm(password_form3));
    EXPECT_TRUE(
        ServerPasswordsEqualityChecker(GetFakeServer(), {password_form3},
                                       kKeystoreKeyParams.password,
                                       kKeystoreKeyParams.derivation_params)
            .Wait());
  } else {
    // With sync the feature enabled, both passwords should be stored and
    // encrypted with keystore passphrase.
    EXPECT_TRUE(WaitForPasswordForms({password_form1, password_form2}));
    EXPECT_TRUE(ServerPasswordsEqualityChecker(
                    GetFakeServer(), {password_form1, password_form2},
                    kKeystoreKeyParams.password,
                    kKeystoreKeyParams.derivation_params)
                    .Wait());
  }
}

IN_PROC_BROWSER_TEST_P(SingleClientNigoriSyncTest,
                       PRE_ShouldRegisterTrustedVaultSyntheticFieldTrial) {
  const std::vector<std::vector<uint8_t>>& keystore_keys =
      GetFakeServer()->GetKeystoreKeys();
  ASSERT_THAT(keystore_keys, SizeIs(1));

  const KeyParamsForTesting kKeystoreKeyParams =
      KeystoreKeyParamsForTesting(keystore_keys.back());
  sync_pb::NigoriSpecifics nigori_specifics = BuildKeystoreNigoriSpecifics(
      /*keybag_keys_params=*/{kKeystoreKeyParams},
      /*keystore_decryptor_params=*/kKeystoreKeyParams,
      /*keystore_key_params=*/kKeystoreKeyParams);

  const std::string kGroupName = "Cohort7_Control";
  sync_pb::TrustedVaultAutoUpgradeExperimentGroup* experiment_group =
      nigori_specifics.mutable_trusted_vault_debug_info()
          ->mutable_auto_upgrade_experiment_group();
  experiment_group->set_cohort(7);
  experiment_group->set_type(
      sync_pb::TrustedVaultAutoUpgradeExperimentGroup::CONTROL);

  SetNigoriInFakeServer(nigori_specifics, GetFakeServer());

  ASSERT_TRUE(SetupSync());

  EXPECT_TRUE(ContainsTrialAndGroupName(
      GetSyntheticFieldTrials(),
      syncer::kTrustedVaultAutoUpgradeSyntheticFieldTrialName, kGroupName));
}

IN_PROC_BROWSER_TEST_P(SingleClientNigoriSyncTest,
                       ShouldRegisterTrustedVaultSyntheticFieldTrial) {
  // Same as in previous test (PRE_ test).
  const std::string kGroupName = "Cohort7_Control";

  ASSERT_TRUE(SetupClients());

  // Shortly after profile startup, the group should be re-registered
  // automatically.
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(ContainsTrialAndGroupName(
      GetSyntheticFieldTrials(),
      syncer::kTrustedVaultAutoUpgradeSyntheticFieldTrialName, kGroupName));
}

// Tests that a client with an implicit passphrase accepts a remote migration to
// keystore passphrase, when the local keybag is unlocked or decryptable as a
// result of the user having entered their implicit passphrase.
IN_PROC_BROWSER_TEST_P(
    SingleClientNigoriSyncTest,
    ShouldAcceptRemoteMigrationToKeystoreFromUnlockedImplicitPassphrase) {
  const KeyParamsForTesting kKeyParams =
      Pbkdf2PassphraseKeyParamsForTesting("passphrase");
  sync_pb::NigoriSpecifics specifics;
  std::unique_ptr<syncer::CryptographerImpl> cryptographer =
      syncer::CryptographerImpl::FromSingleKeyForTesting(
          kKeyParams.password, kKeyParams.derivation_params);
  *specifics.mutable_encryption_keybag() =
      cryptographer->ExportEncryptedKeyBag();
  SetNigoriInFakeServer(specifics, GetFakeServer());

  const password_manager::PasswordForm password_form =
      passwords_helper::CreateTestPasswordForm(0, GetPasswordStoreType());
  passwords_helper::InjectEncryptedServerPassword(
      password_form, kKeyParams.password, kKeyParams.derivation_params,
      GetFakeServer());

  ASSERT_TRUE(SetupSync());
  ASSERT_TRUE(PassphraseRequiredChecker(GetSyncService(0)).Wait());
  ASSERT_EQ(GetSyncService(0)->GetPassphraseType(),
            syncer::PassphraseType::kImplicitPassphrase);

  ASSERT_TRUE(GetSyncService(0)->GetUserSettings()->SetDecryptionPassphrase(
      kKeyParams.password));
  ASSERT_TRUE(WaitForPasswordForms({password_form}));

  // Mimic a transition to keystore passphrase on the server.
  const std::vector<std::vector<uint8_t>>& keystore_keys =
      GetFakeServer()->GetKeystoreKeys();
  ASSERT_THAT(keystore_keys, SizeIs(1));
  const KeyParamsForTesting kKeystoreKeyParams =
      KeystoreKeyParamsForTesting(keystore_keys.back());
  SetNigoriInFakeServer(BuildKeystoreNigoriSpecifics(
                            /*keybag_keys_params=*/{kKeystoreKeyParams},
                            /*keystore_decryptor_params*/ {kKeystoreKeyParams},
                            /*keystore_key_params=*/kKeystoreKeyParams),
                        GetFakeServer());
  EXPECT_TRUE(PassphraseTypeChecker(GetSyncService(0),
                                    syncer::PassphraseType::kKeystorePassphrase)
                  .Wait());
  // The password should have been re-encrypted.
  EXPECT_TRUE(ServerPasswordsEqualityChecker(
                  GetFakeServer(), {password_form}, kKeystoreKeyParams.password,
                  kKeystoreKeyParams.derivation_params)
                  .Wait());
}

// Tests that a client with an implicit passphrase accepts a remote migration to
// keystore passphrase, when the local keybag cannot be decrypted, because the
// user didn't enter their implicit passphrase.
IN_PROC_BROWSER_TEST_P(
    SingleClientNigoriSyncTest,
    ShouldAcceptRemoteMigrationToKeystoreFromImplicitPassphraseWithoutKey) {
  const KeyParamsForTesting kKeyParams =
      Pbkdf2PassphraseKeyParamsForTesting("passphrase");
  sync_pb::NigoriSpecifics specifics;
  std::unique_ptr<syncer::CryptographerImpl> cryptographer =
      syncer::CryptographerImpl::FromSingleKeyForTesting(
          kKeyParams.password, kKeyParams.derivation_params);
  *specifics.mutable_encryption_keybag() =
      cryptographer->ExportEncryptedKeyBag();
  SetNigoriInFakeServer(specifics, GetFakeServer());

  ASSERT_TRUE(SetupSync());
  ASSERT_TRUE(PassphraseRequiredChecker(GetSyncService(0)).Wait());
  ASSERT_EQ(GetSyncService(0)->GetPassphraseType(),
            syncer::PassphraseType::kImplicitPassphrase);
  ASSERT_FALSE(GetSyncService(0)->GetActiveDataTypes().Has(syncer::PASSWORDS));

  // Mimic a transition to keystore passphrase on the server.
  const std::vector<std::vector<uint8_t>>& keystore_keys =
      GetFakeServer()->GetKeystoreKeys();
  ASSERT_THAT(keystore_keys, SizeIs(1));
  const KeyParamsForTesting kKeystoreKeyParams =
      KeystoreKeyParamsForTesting(keystore_keys.back());
  SetNigoriInFakeServer(BuildKeystoreNigoriSpecifics(
                            /*keybag_keys_params=*/{kKeystoreKeyParams},
                            /*keystore_decryptor_params*/ {kKeystoreKeyParams},
                            /*keystore_key_params=*/kKeystoreKeyParams),
                        GetFakeServer());
  EXPECT_TRUE(PassphraseTypeChecker(GetSyncService(0),
                                    syncer::PassphraseType::kKeystorePassphrase)
                  .Wait());
  EXPECT_TRUE(PasswordSyncActiveChecker(GetSyncService(0)).Wait());

  // Verify that newly saved passwords are encrypted with keystore passphrase.
  const password_manager::PasswordForm password_form =
      passwords_helper::CreateTestPasswordForm(0, GetPasswordStoreType());
  GetPasswordStore()->AddLogin(
      password_manager::FromPasswordForm(password_form));
  EXPECT_TRUE(ServerPasswordsEqualityChecker(
                  GetFakeServer(), {password_form}, kKeystoreKeyParams.password,
                  kKeystoreKeyParams.derivation_params)
                  .Wait());
}

IN_PROC_BROWSER_TEST_P(
    SingleClientNigoriCrossUserSharingPublicPrivateKeyPairSyncTest,
    ShouldBootstrapCrossUserSharingPublicPrivateKeyPairWhenReceivedDefault) {
  ASSERT_TRUE(SetupSync());
  sync_pb::NigoriSpecifics specifics;

  // Commit of specifics with key pair happens during SetupSync().
  ASSERT_TRUE(GetServerNigori(GetFakeServer(), &specifics));

  EXPECT_TRUE(specifics.has_cross_user_sharing_public_key());
  EXPECT_TRUE(
      specifics.cross_user_sharing_public_key().has_x25519_public_key());
  EXPECT_TRUE(specifics.cross_user_sharing_public_key().has_version());
  EXPECT_EQ(specifics.cross_user_sharing_public_key().version(), 0);
  EXPECT_THAT(specifics.cross_user_sharing_public_key().x25519_public_key(),
              SizeIs(X25519_PUBLIC_VALUE_LEN));

  const std::vector<std::vector<uint8_t>>& keystore_keys =
      GetFakeServer()->GetKeystoreKeys();
  EXPECT_THAT(
      specifics.encryption_keybag(),
      IsDataEncryptedWith(KeystoreKeyParamsForTesting(keystore_keys.back())));
  const KeyParamsForTesting kKeystoreKeyParams =
      KeystoreKeyParamsForTesting(keystore_keys.back());
  std::unique_ptr<syncer::CryptographerImpl> cryptographer =
      syncer::CryptographerImpl::FromSingleKeyForTesting(
          kKeystoreKeyParams.password, kKeystoreKeyParams.derivation_params);

  std::string decrypted_keys_str;
  EXPECT_TRUE(cryptographer->DecryptToString(specifics.encryption_keybag(),
                                             &decrypted_keys_str));
  sync_pb::EncryptionKeys decrypted_keys;

  EXPECT_TRUE(decrypted_keys.ParseFromString(decrypted_keys_str));
  ASSERT_THAT(decrypted_keys.cross_user_sharing_private_key(), SizeIs(1));
  auto private_key_proto = decrypted_keys.cross_user_sharing_private_key()
                               .at(0)
                               .x25519_private_key();
  EXPECT_THAT(private_key_proto, SizeIs(X25519_PRIVATE_KEY_LEN));
  EXPECT_EQ(decrypted_keys.cross_user_sharing_private_key().at(0).version(), 0);
  std::vector<uint8_t> raw_private_key(private_key_proto.begin(),
                                       private_key_proto.end());
  std::optional<base::span<uint8_t, X25519_PRIVATE_KEY_LEN>> fixed_private_key =
      base::span(raw_private_key).to_fixed_extent<X25519_PRIVATE_KEY_LEN>();
  ASSERT_TRUE(fixed_private_key);

  syncer::CrossUserSharingPublicPrivateKeyPair private_key(*fixed_private_key);
  EXPECT_THAT(specifics.cross_user_sharing_public_key().x25519_public_key(),
              testing::ElementsAreArray(private_key.GetRawPublicKey()));
}

IN_PROC_BROWSER_TEST_P(
    SingleClientNigoriCrossUserSharingPublicPrivateKeyPairSyncTest,
    ShouldPreferServerKeyPair) {
  // Generates a local key pair and uploads it to the server.
  ASSERT_TRUE(SetupSync());

  sync_pb::NigoriSpecifics specifics;
  ASSERT_TRUE(GetServerNigori(GetFakeServer(), &specifics));
  ASSERT_TRUE(specifics.has_cross_user_sharing_public_key());

  const std::vector<std::vector<uint8_t>>& keystore_keys =
      GetFakeServer()->GetKeystoreKeys();
  ASSERT_THAT(keystore_keys, SizeIs(1));
  ASSERT_THAT(
      specifics.encryption_keybag(),
      IsDataEncryptedWith(KeystoreKeyParamsForTesting(keystore_keys.back())));

  // Mimic server-side Nigori update by some other client. Current client should
  // honor the server version of the key pair with the same version.
  syncer::CrossUserSharingKeys new_key_pair = GenerateNewKeyPair();
  InjectNigoriWithCrossUserSharingKey(keystore_keys.front(), new_key_pair);
  ASSERT_TRUE(WaitForNigoriDownloaded());

  // Add a new invitation encrypted using the new generated public key. The
  // client should be able to decrypt this invitation.
  PasswordFormsAddedChecker password_forms_added_checker(
      GetPasswordStore(),
      /*expected_new_password_forms=*/1);
  InjectInvitationToServer(CreateEncryptedIncomingInvitationSpecifics(
      CreateDefaultIncomingInvitation("username", "password"),
      CreateDefaultSenderDisplayInfo(),
      /*recipient_public_key=*/GetPublicKeyFromServer(),
      syncer::CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair()));

  // Wait the invitation to be processed and the password stored.
  EXPECT_TRUE(password_forms_added_checker.Wait());
}

IN_PROC_BROWSER_TEST_P(
    SingleClientNigoriCrossUserSharingPublicPrivateKeyPairSyncTest,
    PRE_ShouldSyncCrossUserSharingPublicPrivateKeyPair) {
  const std::vector<std::vector<uint8_t>>& keystore_keys =
      GetFakeServer()->GetKeystoreKeys();
  ASSERT_THAT(keystore_keys, SizeIs(1));
  const KeyParamsForTesting kKeystoreKeyParams =
      KeystoreKeyParamsForTesting(keystore_keys.back());
  SetNigoriInFakeServer(BuildKeystoreNigoriSpecifics(
                            /*keybag_keys_params=*/{kKeystoreKeyParams},
                            /*keystore_decryptor_params=*/kKeystoreKeyParams,
                            /*keystore_key_params=*/kKeystoreKeyParams),
                        GetFakeServer());

  ASSERT_TRUE(SetupSync());
}

IN_PROC_BROWSER_TEST_P(
    SingleClientNigoriCrossUserSharingPublicPrivateKeyPairSyncTest,
    ShouldSyncCrossUserSharingPublicPrivateKeyPair) {
  ASSERT_TRUE(SetupSync());
  sync_pb::NigoriSpecifics specifics;

  // Commit of specifics with key pair happens during SetupSync().
  ASSERT_TRUE(GetServerNigori(GetFakeServer(), &specifics));

  EXPECT_TRUE(specifics.has_cross_user_sharing_public_key());
  EXPECT_TRUE(
      specifics.cross_user_sharing_public_key().has_x25519_public_key());
  EXPECT_TRUE(specifics.cross_user_sharing_public_key().has_version());
  EXPECT_EQ(specifics.cross_user_sharing_public_key().version(), 0);
  EXPECT_THAT(specifics.cross_user_sharing_public_key().x25519_public_key(),
              SizeIs(X25519_PUBLIC_VALUE_LEN));

  const std::vector<std::vector<uint8_t>>& keystore_keys =
      GetFakeServer()->GetKeystoreKeys();
  EXPECT_THAT(
      specifics.encryption_keybag(),
      IsDataEncryptedWith(KeystoreKeyParamsForTesting(keystore_keys.back())));

  const KeyParamsForTesting kKeystoreKeyParams =
      KeystoreKeyParamsForTesting(keystore_keys.back());
  std::unique_ptr<syncer::CryptographerImpl> cryptographer =
      syncer::CryptographerImpl::FromSingleKeyForTesting(
          kKeystoreKeyParams.password, kKeystoreKeyParams.derivation_params);

  std::string decrypted_keys_str;
  EXPECT_TRUE(cryptographer->DecryptToString(specifics.encryption_keybag(),
                                             &decrypted_keys_str));
  sync_pb::EncryptionKeys decrypted_keys;
  EXPECT_TRUE(decrypted_keys.ParseFromString(decrypted_keys_str));
  ASSERT_THAT(decrypted_keys.cross_user_sharing_private_key(), SizeIs(1));
  auto private_key_proto = decrypted_keys.cross_user_sharing_private_key()
                               .at(0)
                               .x25519_private_key();
  EXPECT_THAT(private_key_proto, SizeIs(X25519_PRIVATE_KEY_LEN));
  EXPECT_EQ(decrypted_keys.cross_user_sharing_private_key().at(0).version(), 0);
  std::vector<uint8_t> raw_private_key(private_key_proto.begin(),
                                       private_key_proto.end());
  std::optional<base::span<uint8_t, X25519_PRIVATE_KEY_LEN>> fixed_private_key =
      base::span(raw_private_key).to_fixed_extent<X25519_PRIVATE_KEY_LEN>();
  ASSERT_TRUE(fixed_private_key);

  syncer::CrossUserSharingPublicPrivateKeyPair private_key(*fixed_private_key);
  EXPECT_THAT(specifics.cross_user_sharing_public_key().x25519_public_key(),
              testing::ElementsAreArray(private_key.GetRawPublicKey()));
}

IN_PROC_BROWSER_TEST_P(
    SingleClientNigoriCrossUserSharingPublicPrivateKeyPairSyncTest,
    PRE_ShouldRecreateKeyPairUponClientServerInconsistency) {
  ASSERT_TRUE(SetupSync());
  sync_pb::NigoriSpecifics specifics;

  ASSERT_TRUE(GetServerNigori(GetFakeServer(), &specifics));
  EXPECT_TRUE(specifics.has_cross_user_sharing_public_key());
  EXPECT_TRUE(
      specifics.cross_user_sharing_public_key().has_x25519_public_key());

  // Mimic remote transition to custom passphrase without
  // cross_user_sharing_public_key.
  const KeyParamsForTesting kCustomPassphraseKeyParams =
      Pbkdf2PassphraseKeyParamsForTesting("passphrase");
  SetNigoriInFakeServer(BuildCustomPassphraseNigoriSpecifics(
                            kCustomPassphraseKeyParams,
                            /*old_key_params=*/KeystoreKeyParamsForTesting(
                                GetFakeServer()->GetKeystoreKeys().back())),
                        GetFakeServer());

  EXPECT_TRUE(PassphraseRequiredChecker(GetSyncService(0)).Wait());
  EXPECT_TRUE(GetSyncService(0)->GetUserSettings()->SetDecryptionPassphrase(
      kCustomPassphraseKeyParams.password));
  EXPECT_TRUE(PassphraseAcceptedChecker(GetSyncService(0)).Wait());
}

// Tests that upon an inconsistent state between client and server in which the
// cross-user sharing key-pair is missing on the server, a new cross-user
// sharing key-pair is created on the client and synced to the server.
IN_PROC_BROWSER_TEST_P(
    SingleClientNigoriCrossUserSharingPublicPrivateKeyPairSyncTest,
    ShouldRecreateKeyPairUponClientServerInconsistency) {
  ASSERT_TRUE(SetupClients());
  EXPECT_TRUE(
      ServerCrossUserSharingPublicKeyChangedChecker(GetFakeServer()).Wait());
}

IN_PROC_BROWSER_TEST_P(
    SingleClientNigoriCrossUserSharingPublicPrivateKeyPairSyncTest,
    PRE_ShouldRecreateKeyPairUponCorruptedServerKeyPair) {
  ASSERT_TRUE(SetupSync());

  sync_pb::NigoriSpecifics specifics;
  ASSERT_TRUE(GetServerNigori(GetFakeServer(), &specifics));
  ASSERT_TRUE(
      specifics.cross_user_sharing_public_key().has_x25519_public_key());

  const std::vector<std::vector<uint8_t>>& keystore_keys =
      GetFakeServer()->GetKeystoreKeys();
  ASSERT_THAT(keystore_keys, SizeIs(1));
  ASSERT_THAT(
      specifics.encryption_keybag(),
      IsDataEncryptedWith(KeystoreKeyParamsForTesting(keystore_keys.back())));

  InjectNigoriWithCorruptedCrossUserSharingKey(keystore_keys.front());

  // When the Nigori node is downloaded, the new state is also stored to the
  // disk.
  ASSERT_TRUE(WaitForNigoriDownloaded());
}

IN_PROC_BROWSER_TEST_P(
    SingleClientNigoriCrossUserSharingPublicPrivateKeyPairSyncTest,
    ShouldRecreateKeyPairUponCorruptedServerKeyPair) {
  base::HistogramTester histogram_tester;
  const std::string old_public_key =
      GetPublicKeyFromServer().x25519_public_key();
  ASSERT_FALSE(old_public_key.empty());
  ASSERT_TRUE(SetupClients());
  ASSERT_TRUE(GetClient(0)->AwaitSyncTransportActive());

  EXPECT_TRUE(ServerCrossUserSharingPublicKeyChangedChecker(GetFakeServer(),
                                                            old_public_key)
                  .Wait());

  // Add a new invitation encrypted using the new generated public key. The
  // client should be able to decrypt this invitation.
  PasswordFormsAddedChecker password_forms_added_checker(
      GetPasswordStore(),
      /*expected_new_password_forms=*/1);
  InjectInvitationToServer(CreateEncryptedIncomingInvitationSpecifics(
      CreateDefaultIncomingInvitation("username", "password"),
      CreateDefaultSenderDisplayInfo(),
      /*recipient_public_key=*/GetPublicKeyFromServer(),
      syncer::CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair()));

  // Wait the invitation to be processed and the password stored.
  EXPECT_TRUE(password_forms_added_checker.Wait());
}

IN_PROC_BROWSER_TEST_P(
    SingleClientNigoriCrossUserSharingPublicPrivateKeyPairSyncTest,
    ShouldReplaceCrossUserSharingKeyPairWhenCustomPassphraseSet) {
  ASSERT_TRUE(SetupSync());

  const sync_pb::CrossUserSharingPublicKey initial_public_key =
      GetPublicKeyFromServer();
  ASSERT_FALSE(initial_public_key.x25519_public_key().empty());

  // Setting a custom passphrase must replace the published cross-user sharing
  // public key while preserving version 0.
  GetSyncService(0)->GetUserSettings()->SetEncryptionPassphrase("hunter2");
  ASSERT_TRUE(PassphraseTypeChecker(GetSyncService(0),
                                    syncer::PassphraseType::kCustomPassphrase)
                  .Wait());
  ASSERT_TRUE(ServerPassphraseTypeChecker(
                  GetFakeServer(), syncer::PassphraseType::kCustomPassphrase)
                  .Wait());

  const sync_pb::CrossUserSharingPublicKey replaced_public_key =
      GetPublicKeyFromServer();
  EXPECT_EQ(replaced_public_key.version(), initial_public_key.version());
  EXPECT_NE(replaced_public_key.x25519_public_key(),
            initial_public_key.x25519_public_key());

  // An invitation encrypted to the previous keystore-era public key must not
  // decrypt, whereas an invitation encrypted to the new public key must be
  // decrypted and saved.
  InjectInvitationToServer(CreateEncryptedIncomingInvitationSpecifics(
      CreateDefaultIncomingInvitation("user_old_key", "password_old_key"),
      CreateDefaultSenderDisplayInfo(),
      /*recipient_public_key=*/initial_public_key,
      syncer::CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair()));

  PasswordFormsAddedChecker password_forms_added_checker(
      GetPasswordStore(),
      /*expected_new_password_forms=*/1);
  InjectInvitationToServer(CreateEncryptedIncomingInvitationSpecifics(
      CreateDefaultIncomingInvitation("user_new_key", "password_new_key"),
      CreateDefaultSenderDisplayInfo(),
      /*recipient_public_key=*/replaced_public_key,
      syncer::CrossUserSharingPublicPrivateKeyPair::GenerateNewKeyPair()));

  EXPECT_TRUE(password_forms_added_checker.Wait());

  std::vector<std::unique_ptr<password_manager::PasswordForm>> all_logins =
      passwords_helper::GetAllLogins(GetPasswordStore());
  ASSERT_EQ(all_logins.size(), 1u);
  EXPECT_EQ(all_logins.front()->username_value, u"user_new_key");
  EXPECT_EQ(all_logins.front()->password_value.value(), u"password_new_key");
}

// Performs initial sync for Nigori, but doesn't allow initialized Nigori to be
// committed.
IN_PROC_BROWSER_TEST_P(SingleClientNigoriSyncTestWithNotAwaitQuiescence,
                       PRE_ShouldCompleteKeystoreInitializationAfterRestart) {
  GetFakeServer()->TriggerCommitError(sync_pb::SyncEnums::THROTTLED);

  // Do not wait for commits due to commit error.
  ASSERT_TRUE(SetupSync(WAIT_FOR_SYNC_SETUP_TO_COMPLETE));

  sync_pb::NigoriSpecifics specifics;
  ASSERT_TRUE(GetServerNigori(GetFakeServer(), &specifics));
  ASSERT_THAT(specifics.passphrase_type(),
              Eq(sync_pb::NigoriSpecifics::IMPLICIT_PASSPHRASE));
}

// After browser restart the client should commit initialized Nigori.
IN_PROC_BROWSER_TEST_P(SingleClientNigoriSyncTestWithNotAwaitQuiescence,
                       ShouldCompleteKeystoreInitializationAfterRestart) {
  sync_pb::NigoriSpecifics specifics;
  ASSERT_TRUE(GetServerNigori(GetFakeServer(), &specifics));
  ASSERT_THAT(specifics.passphrase_type(),
              Eq(sync_pb::NigoriSpecifics::IMPLICIT_PASSPHRASE));

  ASSERT_TRUE(SetupClients());
  EXPECT_TRUE(ServerPassphraseTypeChecker(
                  GetFakeServer(), syncer::PassphraseType::kKeystorePassphrase)
                  .Wait());
}

class SingleClientNigoriWithWebApiTest : public SingleClientNigoriSyncTest {
 public:
  SingleClientNigoriWithWebApiTest() = default;

  SingleClientNigoriWithWebApiTest(const SingleClientNigoriWithWebApiTest&) =
      delete;
  SingleClientNigoriWithWebApiTest& operator=(
      const SingleClientNigoriWithWebApiTest&) = delete;

  ~SingleClientNigoriWithWebApiTest() override = default;

  // InProcessBrowserTest:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    ASSERT_TRUE(embedded_https_test_server().InitializeAndListen());
    const GURL& base_url = embedded_https_test_server().base_url();
    command_line->AppendSwitchASCII(switches::kGaiaUrl, base_url.spec());
    command_line->AppendSwitchASCII(
        trusted_vault::kTrustedVaultServiceURLSwitch,
        trusted_vault::FakeSecurityDomainsServer::GetServerURL(
            embedded_https_test_server().base_url())
            .spec());

    SingleClientNigoriSyncTest::SetUpCommandLine(command_line);
  }

  void SetUpOnMainThread() override {
    SingleClientNigoriSyncTest::SetUpOnMainThread();

    host_resolver()->AddRule("*", "127.0.0.1");

    security_domains_server_ =
        std::make_unique<trusted_vault::FakeSecurityDomainsServer>(
            embedded_https_test_server().base_url());
    embedded_https_test_server().RegisterRequestHandler(base::BindRepeating(
        &trusted_vault::FakeSecurityDomainsServer::HandleRequest,
        base::Unretained(security_domains_server_.get())));

    encryption_helper::SetupFakeTrustedVaultPages(
        kDefaultGaiaId, kTestEncryptionKey, kTestEncryptionKeyVersion,
        kTestRecoveryMethodPublicKey, &embedded_https_test_server());

    embedded_https_test_server().StartAcceptingConnections();
  }

  void TearDown() override {
    // Test server shutdown is required before |security_domains_server_| can be
    // destroyed.
    ASSERT_TRUE(embedded_https_test_server().ShutdownAndWaitUntilComplete());
    SingleClientNigoriSyncTest::TearDown();
  }

  trusted_vault::FakeSecurityDomainsServer* GetSecurityDomainsServer() {
    return security_domains_server_.get();
  }

  void RequirePublicKeyToAvoidRecoverabilityDegraded(
      const std::vector<uint8_t>& public_key) {
    GetSecurityDomainsServer()->SetIsRecoverabilityDegradedCallback(
        trusted_vault::SecurityDomainId::kChromeSync,
        base::BindRepeating(
            [](const std::vector<uint8_t>& required_key,
               trusted_vault::FakeSecurityDomainsServer::DomainStatus status,
               base::span<
                   const trusted_vault::FakeSecurityDomainsServer::Member>
                   members) {
              return status == trusted_vault::FakeSecurityDomainsServer::
                                   DomainStatus::kEnrolled &&
                     !std::ranges::contains(
                         members, required_key,
                         &trusted_vault::FakeSecurityDomainsServer::Member::
                             public_key);
            },
            public_key));
  }

  trusted_vault::TrustedVaultClient* GetSyncTrustedVaultClient() {
    return TrustedVaultServiceFactory::GetForProfile(GetProfile(0))
        ->GetTrustedVaultClient(trusted_vault::SecurityDomainId::kChromeSync);
  }

  [[nodiscard]] bool SetTrustedVaultPassphraseEligibilityCapability(
      bool eligible) {
    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(GetProfile(0));
    AccountInfo account_info = identity_manager->FindExtendedAccountInfo(
        GetSyncService(0)->GetAccountInfo());
    if (account_info.IsEmpty()) {
      return false;
    }
    AccountCapabilitiesTestMutator(&account_info)
        .set_is_trusted_vault_passphrase_eligible(eligible);
    signin::UpdateAccountInfoForAccount(identity_manager, account_info);
    return true;
  }

 protected:
  // Arbitrary encryption key that the Gaia retrieval page returns via
  // Javascript API if the retrieval page is visited.
  const std::vector<uint8_t> kTestEncryptionKey = {1, 2, 3, 4};
  const int kTestEncryptionKeyVersion = 23;

  // Arbitrary (but valid) public key of a recovery method that gets
  // automatically added if the Gaia recoverability page is visited.
  const std::vector<uint8_t> kTestRecoveryMethodPublicKey =
      trusted_vault::SecureBoxKeyPair::GenerateRandom()
          ->public_key()
          .ExportToBytes();

 private:
  std::unique_ptr<trusted_vault::FakeSecurityDomainsServer>
      security_domains_server_;
};

INSTANTIATE_TEST_SUITE_P(
    /* no prefix */,
    SingleClientNigoriWithWebApiTest,
    GetSyncTestModes(),
    testing::PrintToStringParamName());

IN_PROC_BROWSER_TEST_P(SingleClientNigoriWithWebApiTest,
                       ShouldAcceptEncryptionKeysFromTheWebIfSyncEnabled) {
  // Mimic the account being already using a trusted vault passphrase.
  SetNigoriInFakeServer(BuildTrustedVaultNigoriSpecifics({kTestEncryptionKey}),
                        GetFakeServer());

  ASSERT_TRUE(SetupSync());
  ASSERT_TRUE(GetSyncService(0)
                  ->GetUserSettings()
                  ->IsTrustedVaultKeyRequiredForPreferredDataTypes());
  ASSERT_FALSE(GetSyncService(0)->GetActiveDataTypes().Has(syncer::PASSWORDS));

#if !BUILDFLAG(IS_CHROMEOS)
  // Verify the profile-menu error string.
  ASSERT_THAT(GetSyncService(0)->GetUserActionableError(),
              Eq(syncer::SyncService::UserActionableError::
                     kNeedsTrustedVaultKeyForPasswords));
#endif  // !BUILDFLAG(IS_CHROMEOS)

  // There needs to be an existing tab for the second tab (the retrieval flow)
  // to be closeable via javascript.
  chrome::AddTabAt(GetBrowser(0), GURL(url::kAboutBlankURL), /*index=*/0,
                   /*foreground=*/true);

  ASSERT_EQ(GetSyncService(0)->GetAccountInfo().gaia, kDefaultGaiaId);

  base::HistogramTester histogram_tester;

  // Mimic opening a web page where the user can interact with the retrieval
  // flow.
  OpenTabForSyncKeyRetrieval(
      GetBrowser(0),
      trusted_vault::TrustedVaultUserActionTriggerForUMA::kProfileMenu);
  ASSERT_THAT(GetBrowser(0)->tab_strip_model()->GetActiveWebContents(),
              NotNull());

  // Wait until the page closes, which indicates successful completion.
  EXPECT_TRUE(
      TabClosedChecker(GetBrowser(0)->tab_strip_model()->GetActiveWebContents())
          .Wait());

  EXPECT_TRUE(PasswordSyncActiveChecker(GetSyncService(0)).Wait());
  EXPECT_FALSE(GetSyncService(0)
                   ->GetUserSettings()
                   ->IsTrustedVaultKeyRequiredForPreferredDataTypes());

  histogram_tester.ExpectUniqueSample(
      "TrustedVault.RecoveryFlowTriggeredEndpoint",
      trusted_vault::TrustedVaultRecoveryFlowEndpoint::kDesktop, 1);

#if !BUILDFLAG(IS_CHROMEOS)
  // Verify the profile-menu error string is empty.
  EXPECT_EQ(GetSyncService(0)->GetUserActionableError(),
            syncer::SyncService::UserActionableError::kNone);
#endif  // !BUILDFLAG(IS_CHROMEOS)
}

// Regression test for crbug.com/40930088: test verifies that client is able to
// fix degraded recoverability if trusted vault keys were obtained by key
// retrieval. In particular, this requires plumbing correct key version
// (verified by FakeSecurityDomainsServer).
IN_PROC_BROWSER_TEST_P(
    SingleClientNigoriWithWebApiTest,
    ShouldAddRecoveryMethodAfterAcceptingEncryptionKeysFromWeb) {
  // Setup SecurityDomainsServer to mimic that it has a single non-constant key.
  GetSecurityDomainsServer()->ResetDataToState(
      trusted_vault::SecurityDomainId::kChromeSync, {kTestEncryptionKey},
      kTestEncryptionKeyVersion);
  // Mimic the account being already using a trusted vault passphrase.
  SetNigoriInFakeServer(BuildTrustedVaultNigoriSpecifics({kTestEncryptionKey}),
                        GetFakeServer());

  ASSERT_TRUE(SetupSync());
  ASSERT_TRUE(GetSyncService(0)
                  ->GetUserSettings()
                  ->IsTrustedVaultKeyRequiredForPreferredDataTypes());

  // There needs to be an existing tab for the second tab (the retrieval flow)
  // to be closeable via javascript.
  chrome::AddTabAt(GetBrowser(0), GURL(url::kAboutBlankURL), /*index=*/0,
                   /*foreground=*/true);

  // Mimic opening a web page where the user can interact with the retrieval
  // flow.
  OpenTabForSyncKeyRetrieval(
      GetBrowser(0),
      trusted_vault::TrustedVaultUserActionTriggerForUMA::kProfileMenu);
  ASSERT_THAT(GetBrowser(0)->tab_strip_model()->GetActiveWebContents(),
              NotNull());

  // Wait until the page closes and passwords are active, which indicates
  // successful completion.
  ASSERT_TRUE(
      TabClosedChecker(GetBrowser(0)->tab_strip_model()->GetActiveWebContents())
          .Wait());
  ASSERT_TRUE(PasswordSyncActiveChecker(GetSyncService(0)).Wait());
  ASSERT_FALSE(GetSyncService(0)
                   ->GetUserSettings()
                   ->IsTrustedVaultKeyRequiredForPreferredDataTypes());

  // Now mimic entering degraded recoverability state.
  RequirePublicKeyToAvoidRecoverabilityDegraded(kTestRecoveryMethodPublicKey);
  ASSERT_TRUE(GetSecurityDomainsServer()->IsRecoverabilityDegraded(
      trusted_vault::SecurityDomainId::kChromeSync));

  // Note: this test doesn't expect degraded recoverability state to be shown
  // (this is not needed and requires more sophisticated setup, because client
  // normally doesn't refresh this state often). Instead, it expects relevant
  // API to work as intended and verifies that client state is sufficient to
  // add recovery method.
  OpenTabForSyncKeyRecoverabilityDegraded(
      GetBrowser(0),
      trusted_vault::TrustedVaultUserActionTriggerForUMA::kProfileMenu);
  // Expect two members: one corresponds to the client and another to
  // kTestRecoveryMethodPublicKey.
  EXPECT_TRUE(FakeSecurityDomainsServerMemberStatusChecker(
                  /*expected_member_count=*/2, kTestEncryptionKey,
                  GetSecurityDomainsServer())
                  .Wait());
  EXPECT_FALSE(GetSecurityDomainsServer()->IsRecoverabilityDegraded(
      trusted_vault::SecurityDomainId::kChromeSync));
}

#if BUILDFLAG(IS_CHROMEOS)
class SingleClientNigoriWithWebApiAndDialogUIParamTest
    : public SingleClientNigoriWithWebApiTest {
 public:
  SingleClientNigoriWithWebApiAndDialogUIParamTest() {
    SetUsePrimaryUserProfile(true);
  }
  ~SingleClientNigoriWithWebApiAndDialogUIParamTest() override = default;

  bool WaitForTrustedVaultReauthCompletion() {
    BrowserWindowInterface* browser =
        ProfileBrowserCollection::GetForProfile(GetProfile(0))
            ->FindTabbedBrowser();
    return TabClosedChecker(browser->GetTabStripModel()->GetActiveWebContents())
        .Wait();
  }
};

INSTANTIATE_TEST_SUITE_P(
    /* no prefix */,
    SingleClientNigoriWithWebApiAndDialogUIParamTest,
    GetSyncTestModes(),
    testing::PrintToStringParamName());

IN_PROC_BROWSER_TEST_P(SingleClientNigoriWithWebApiAndDialogUIParamTest,
                       ShouldAcceptTrustedVaultKeysUponAshSystemNotification) {
  // Mimic the account being already using a trusted vault passphrase.
  SetNigoriInFakeServer(BuildTrustedVaultNigoriSpecifics({kTestEncryptionKey}),
                        GetFakeServer());

  ASSERT_TRUE(SetupClients());
  ASSERT_TRUE(GetBrowser(0));

  // SyncErrorNotifier needs explicit instantiation in tests, because the test
  // profile at hands doesn't exercise ChromeBrowserMainExtraPartsAsh.
  const ash::SyncErrorNotifier* const sync_error_notifier =
      ash::SyncErrorNotifierFactory::GetForProfile(GetProfile(0));

  ASSERT_TRUE(SetupSync());
  ASSERT_TRUE(GetSyncService(0)
                  ->GetUserSettings()
                  ->IsTrustedVaultKeyRequiredForPreferredDataTypes());
  ASSERT_FALSE(
      GetSyncService(0)->GetActiveDataTypes().Has(syncer::WIFI_CONFIGURATIONS));

  // Verify that a notification was displayed.
  const std::string& notification_id =
      sync_error_notifier->GetNotificationIdForTesting();
  const message_center::Notification* notification =
      message_center::MessageCenter::Get()->FindNotificationById(
          notification_id);
  ASSERT_TRUE(notification);
  int expected_title_id =
      GetSetupSyncMode() == SyncTest::SetupSyncMode::kSyncTransportOnly
          ? IDS_SYNC_ERROR_BUBBLE_VIEW_TITLE_2
          : IDS_SYNC_ERROR_PASSWORDS_BUBBLE_VIEW_TITLE;
  int expected_message_id =
      GetSetupSyncMode() == SyncTest::SetupSyncMode::kSyncTransportOnly
          ? IDS_SYNC_NEEDS_KEYS_FOR_PASSWORDS_ERROR_BUBBLE_VIEW_MESSAGE_2
          : IDS_SYNC_NEEDS_KEYS_FOR_PASSWORDS_ERROR_BUBBLE_VIEW_MESSAGE;

  EXPECT_THAT(notification->title(),
              Eq(l10n_util::GetStringUTF16(expected_title_id)));
  EXPECT_THAT(notification->message(),
              Eq(l10n_util::GetStringUTF16(expected_message_id)));

  // Mimic the user clicking on the system notification, which opens up a
  // tab where the user can interact with the retrieval flow.
  message_center::MessageCenter::Get()->ClickOnNotification(notification_id);

  // Wait until successful completion.
  EXPECT_TRUE(WaitForTrustedVaultReauthCompletion());

  EXPECT_TRUE(WifiConfigurationsSyncActiveChecker(GetSyncService(0)).Wait());
  EXPECT_FALSE(GetSyncService(0)
                   ->GetUserSettings()
                   ->IsTrustedVaultKeyRequiredForPreferredDataTypes());
}

IN_PROC_BROWSER_TEST_P(
    SingleClientNigoriWithWebApiAndDialogUIParamTest,
    ShouldImproveTrustedVaultRecoverabilityUponAshSystemNotification) {
  // Mimic the key being available upon startup but recoverability degraded.
  const std::vector<uint8_t> trusted_vault_key =
      GetSecurityDomainsServer()->RotateTrustedVaultKey(
          trusted_vault::SecurityDomainId::kChromeSync,
          /*last_trusted_vault_key=*/trusted_vault::
              GetConstantTrustedVaultKey());
  RequirePublicKeyToAvoidRecoverabilityDegraded(kTestRecoveryMethodPublicKey);
  SetNigoriInFakeServer(BuildTrustedVaultNigoriSpecifics(
                            /*trusted_vault_keys=*/{trusted_vault_key}),
                        GetFakeServer());
  ASSERT_TRUE(SetupClients());
  GetSyncTrustedVaultClient()->StoreKeys(
      kDefaultGaiaId,
      GetSecurityDomainsServer()->GetAllTrustedVaultKeys(
          trusted_vault::SecurityDomainId::kChromeSync),
      /*last_key_version=*/
      GetSecurityDomainsServer()->GetCurrentEpoch(
          trusted_vault::SecurityDomainId::kChromeSync),
      /*trigger=*/std::nullopt);

  // SyncErrorNotifier needs explicit instantiation in tests, because the test
  // profile at hands doesn't exercise ChromeBrowserMainExtraPartsAsh.
  const ash::SyncErrorNotifier* const sync_error_notifier =
      ash::SyncErrorNotifierFactory::GetForProfile(GetProfile(0));

  ASSERT_TRUE(SetupSync());

  ASSERT_TRUE(GetSecurityDomainsServer()->IsRecoverabilityDegraded(
      trusted_vault::SecurityDomainId::kChromeSync));
  EXPECT_TRUE(TrustedVaultRecoverabilityDegradedStateChecker(GetSyncService(0),
                                                             /*degraded=*/true)
                  .Wait());

  // Verify that a notification was displayed.
  const std::string& notification_id =
      sync_error_notifier->GetNotificationIdForTesting();
  const message_center::Notification* notification =
      message_center::MessageCenter::Get()->FindNotificationById(
          notification_id);
  ASSERT_TRUE(notification);
  int expected_title_id =
      GetSetupSyncMode() == SyncTest::SetupSyncMode::kSyncTransportOnly
          ? IDS_SYNC_ERROR_BUBBLE_VIEW_TITLE_2
          : IDS_SYNC_NEEDS_VERIFICATION_BUBBLE_VIEW_TITLE;
  int expected_message_id =
      GetSetupSyncMode() == SyncTest::SetupSyncMode::kSyncTransportOnly
          ? IDS_SYNC_RECOVERABILITY_DEGRADED_FOR_PASSWORDS_ERROR_BUBBLE_VIEW_MESSAGE_2
          : IDS_SYNC_RECOVERABILITY_DEGRADED_FOR_PASSWORDS_ERROR_BUBBLE_VIEW_MESSAGE;

  EXPECT_THAT(notification->title(),
              Eq(l10n_util::GetStringUTF16(expected_title_id)));
  EXPECT_THAT(notification->message(),
              Eq(l10n_util::GetStringUTF16(expected_message_id)));

  // Mimic the user clicking on the system notification, which opens up a
  // tab where the user can interact with the degraded recoverability flow.
  message_center::MessageCenter::Get()->ClickOnNotification(notification_id);

  // Wait until successful completion.
  EXPECT_TRUE(WaitForTrustedVaultReauthCompletion());

  EXPECT_TRUE(TrustedVaultRecoverabilityDegradedStateChecker(GetSyncService(0),
                                                             /*degraded=*/false)
                  .Wait());
}

#endif  // BUILDFLAG(IS_CHROMEOS)

IN_PROC_BROWSER_TEST_P(SingleClientNigoriWithWebApiTest,
                       ShouldAcceptEncryptionKeysFromSubFrameIfSyncEnabled) {
  // Mimic the account being already using a trusted vault passphrase.
  SetNigoriInFakeServer(BuildTrustedVaultNigoriSpecifics({kTestEncryptionKey}),
                        GetFakeServer());

  ASSERT_TRUE(SetupSync());
  ASSERT_TRUE(GetSyncService(0)
                  ->GetUserSettings()
                  ->IsTrustedVaultKeyRequiredForPreferredDataTypes());
  ASSERT_FALSE(GetSyncService(0)->GetActiveDataTypes().Has(syncer::PASSWORDS));

  // Mimic opening a page that embeds the retrieval page as a cross-origin
  // iframe.
  chrome::AddTabAt(
      GetBrowser(0),
      embedded_https_test_server().GetURL(
          "foo.com", base::StringPrintf(
                         "/sync/encryption_keys_retrieval_with_iframe.html?%s",
                         GaiaUrls::GetInstance()
                             ->SigninChromeSyncKeysRetrievalUrl(
                                 /*account_index=*/0)
                             .spec()
                             .c_str())),
      /*index=*/0,
      /*foreground=*/true);

  // Wait until the keys-missing error gets resolved.
  EXPECT_TRUE(PasswordSyncActiveChecker(GetSyncService(0)).Wait());
  EXPECT_FALSE(GetSyncService(0)
                   ->GetUserSettings()
                   ->IsTrustedVaultKeyRequiredForPreferredDataTypes());
}

// TODO(crbug.com/40276245): Some changes desired once test confirmed to be
// deflaked:
// 1. ShouldRecordTrustedVaultErrorShownOnStartupWhenErrorNotShown does almost
// the same, but have unique expectation. Consider to dedup them.
// 2. BeforeSignIn is misleading (SetupClients() *does* sign in), either rename
// the test to reflect this or change it (likely we need some helper that
// creates the profile, but doesn't sign in). Same applies to comments in both
// tests.
IN_PROC_BROWSER_TEST_P(SingleClientNigoriWithWebApiTest,
                       PRE_ShouldAcceptEncryptionKeysFromTheWebBeforeSignIn) {
  ASSERT_TRUE(SetupClients());

  // There needs to be an existing tab for the second tab (the retrieval flow)
  // to be closeable via javascript.
  chrome::AddTabAt(GetBrowser(0), GURL(url::kAboutBlankURL), /*index=*/0,
                   /*foreground=*/true);

  // Mimic opening a web page where the user can interact with the retrieval
  // flow, while the user is signed out.
  OpenTabForSyncKeyRetrieval(
      GetBrowser(0),
      trusted_vault::TrustedVaultUserActionTriggerForUMA::kProfileMenu);
  ASSERT_THAT(GetBrowser(0)->tab_strip_model()->GetActiveWebContents(),
              NotNull());

  // Wait until the page closes and keys are persisted.
  EXPECT_TRUE(
      TabClosedChecker(GetBrowser(0)->tab_strip_model()->GetActiveWebContents())
          .Wait());
  base::RunLoop run_loop;
  static_cast<trusted_vault::StandaloneTrustedVaultClient*>(
      GetSyncTrustedVaultClient())
      ->WaitForIdleForTesting(run_loop.QuitClosure());
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_P(SingleClientNigoriWithWebApiTest,
                       ShouldAcceptEncryptionKeysFromTheWebBeforeSignIn) {
  // Mimic the account being already using a trusted vault passphrase.
  SetNigoriInFakeServer(BuildTrustedVaultNigoriSpecifics({kTestEncryptionKey}),
                        GetFakeServer());

  // Sign in and start sync.
  EXPECT_TRUE(SetupSync());

  ASSERT_THAT(GetSyncService(0)->GetUserSettings()->GetPassphraseType(),
              Eq(syncer::PassphraseType::kTrustedVaultPassphrase));
  EXPECT_FALSE(GetSyncService(0)
                   ->GetUserSettings()
                   ->IsTrustedVaultKeyRequiredForPreferredDataTypes());
  EXPECT_FALSE(GetSyncService(0)
                   ->GetUserSettings()
                   ->IsTrustedVaultRecoverabilityDegraded());
  EXPECT_TRUE(GetSyncService(0)->GetActiveDataTypes().Has(syncer::PASSWORDS));

#if !BUILDFLAG(IS_CHROMEOS)
  // Verify the profile-menu error string is empty.
  EXPECT_EQ(GetSyncService(0)->GetUserActionableError(),
            syncer::SyncService::UserActionableError::kNone);
#endif  // !BUILDFLAG(IS_CHROMEOS)
}

IN_PROC_BROWSER_TEST_P(
    SingleClientNigoriWithWebApiTest,
    PRE_ShouldClearEncryptionKeysFromTheWebWhenSigninCookiesCleared) {
  // TODO(crbug.com/40276245): TrustedVaultKeysChangedStateChecker may be not
  // sufficient and redundant in this test, consider rewriting it using
  // StandaloneTrustedVaultClient::WaitForIdleForTesting().
  ASSERT_TRUE(SetupClients());

  // Explicitly add signin cookie (normally it would be done during the keys
  // retrieval or before it).
  cookie_helper::AddSigninCookie(GetProfile(0));

  // There needs to be an existing tab for the second tab (the retrieval flow)
  // to be closeable via javascript.
  chrome::AddTabAt(GetBrowser(0), GURL(url::kAboutBlankURL), /*index=*/0,
                   /*foreground=*/true);

  TrustedVaultKeysChangedStateChecker keys_fetched_checker(GetSyncService(0));
  // Mimic opening a web page where the user can interact with the retrieval
  // flow, while the user is signed out.
  OpenTabForSyncKeyRetrieval(
      GetBrowser(0),
      trusted_vault::TrustedVaultUserActionTriggerForUMA::kProfileMenu);
  ASSERT_THAT(GetBrowser(0)->tab_strip_model()->GetActiveWebContents(),
              NotNull());

  // Wait until the page closes, which indicates successful completion.
  EXPECT_TRUE(
      TabClosedChecker(GetBrowser(0)->tab_strip_model()->GetActiveWebContents())
          .Wait());
  EXPECT_TRUE(keys_fetched_checker.Wait());

  // TrustedVaultClient handles IdentityManager state changes after refresh
  // tokens are loaded.
  // TODO(crbug.com/40156992): |keys_cleared_checker| should be sufficient alone
  // once test properly manipulates AccountsInCookieJarInfo (this likely
  // involves using FakeGaia).
  signin::WaitForRefreshTokensLoaded(
      IdentityManagerFactory::GetForProfile(GetProfile(0)));

  // Mimic signin cookie clearing.
  TrustedVaultKeysChangedStateChecker keys_cleared_checker(GetSyncService(0));
  cookie_helper::DeleteSigninCookies(GetProfile(0));
  EXPECT_TRUE(keys_cleared_checker.Wait());
}

IN_PROC_BROWSER_TEST_P(
    SingleClientNigoriWithWebApiTest,
    ShouldClearEncryptionKeysFromTheWebWhenSigninCookiesCleared) {
  // Mimic the account being already using a trusted vault passphrase.
  SetNigoriInFakeServer(BuildTrustedVaultNigoriSpecifics({kTestEncryptionKey}),
                        GetFakeServer());

  // Sign in and start sync.
  ASSERT_TRUE(SetupSync());

  EXPECT_TRUE(GetSyncService(0)
                  ->GetUserSettings()
                  ->IsTrustedVaultKeyRequiredForPreferredDataTypes());
  EXPECT_FALSE(GetSyncService(0)->GetActiveDataTypes().Has(syncer::PASSWORDS));
}

IN_PROC_BROWSER_TEST_P(
    SingleClientNigoriWithWebApiTest,
    ShouldRemotelyTransitFromTrustedVaultToCustomPassphrase) {
  // Mimic the account being already using a trusted vault passphrase.
  SetNigoriInFakeServer(BuildTrustedVaultNigoriSpecifics({kTestEncryptionKey}),
                        GetFakeServer());

  ASSERT_TRUE(SetupSync());
  ASSERT_TRUE(GetSyncService(0)
                  ->GetUserSettings()
                  ->IsTrustedVaultKeyRequiredForPreferredDataTypes());
  ASSERT_FALSE(GetSyncService(0)->GetActiveDataTypes().Has(syncer::PASSWORDS));

  // There needs to be an existing tab for the second tab (the retrieval flow)
  // to be closeable via javascript.
  chrome::AddTabAt(GetBrowser(0), GURL(url::kAboutBlankURL), /*index=*/0,
                   /*foreground=*/true);

  // Mimic opening a web page where the user can interact with the retrieval
  // flow.
  OpenTabForSyncKeyRetrieval(
      GetBrowser(0),
      trusted_vault::TrustedVaultUserActionTriggerForUMA::kProfileMenu);
  ASSERT_THAT(GetBrowser(0)->tab_strip_model()->GetActiveWebContents(),
              NotNull());

  // Wait until the page closes, which indicates successful completion.
  EXPECT_TRUE(
      TabClosedChecker(GetBrowser(0)->tab_strip_model()->GetActiveWebContents())
          .Wait());

  // Mimic remote transition to custom passphrase.
  const KeyParamsForTesting kCustomPassphraseKeyParams =
      Pbkdf2PassphraseKeyParamsForTesting("passphrase");
  const KeyParamsForTesting kTrustedVaultKeyParams =
      TrustedVaultKeyParamsForTesting(kTestEncryptionKey);
  SetNigoriInFakeServer(BuildCustomPassphraseNigoriSpecifics(
                            kCustomPassphraseKeyParams, kTrustedVaultKeyParams),
                        GetFakeServer());

  EXPECT_TRUE(PassphraseRequiredChecker(GetSyncService(0)).Wait());
  EXPECT_TRUE(GetSyncService(0)->GetUserSettings()->SetDecryptionPassphrase(
      kCustomPassphraseKeyParams.password));
  EXPECT_TRUE(PassphraseAcceptedChecker(GetSyncService(0)).Wait());

  // Ensure that client can decrypt with both |kTrustedVaultKeyParams|
  // and |kCustomPassphraseKeyParams|.
  const password_manager::PasswordForm password_form1 =
      passwords_helper::CreateTestPasswordForm(1, GetPasswordStoreType());
  const password_manager::PasswordForm password_form2 =
      passwords_helper::CreateTestPasswordForm(2, GetPasswordStoreType());

  passwords_helper::InjectEncryptedServerPassword(
      password_form1, kCustomPassphraseKeyParams.password,
      kCustomPassphraseKeyParams.derivation_params, GetFakeServer());
  passwords_helper::InjectEncryptedServerPassword(
      password_form2, kTrustedVaultKeyParams.password,
      kTrustedVaultKeyParams.derivation_params, GetFakeServer());

  EXPECT_TRUE(WaitForPasswordForms({password_form1, password_form2}));
}

IN_PROC_BROWSER_TEST_P(
    SingleClientNigoriWithWebApiTest,
    ShouldRecordTrustedVaultErrorShownOnStartupWhenErrorShown) {
  // 4 days is an arbitrary value between 3 days and 7 days to allow testing
  // histogram suffixes.
  const base::Time migration_time = base::Time::Now() - base::Days(4);

  // Mimic the account being already using a trusted vault passphrase.
  SetNigoriInFakeServer(
      BuildTrustedVaultNigoriSpecifics({kTestEncryptionKey}, migration_time),
      GetFakeServer());

  base::HistogramTester histogram_tester;

#if !BUILDFLAG(IS_CHROMEOS)
  ASSERT_TRUE(SignIn());
#endif  // !BUILDFLAG(IS_CHROMEOS)
  // TODO(crbug.com/40914333): SetupSync(WAIT_FOR_COMMITS_TO_COMPLETE) (e.g.
  // with default argument) causes test flakiness here due to unrelated issue in
  // SharingService. From this test perspective it doesn't matter whether to use
  // WAIT_FOR_COMMITS_TO_COMPLETE or WAIT_FOR_SYNC_SETUP_TO_COMPLETE, but it
  // would be nice to use default argument once the issue is resolved.
  ASSERT_TRUE(SetupSync(WAIT_FOR_SYNC_SETUP_TO_COMPLETE));

  ASSERT_TRUE(GetSyncService(0)
                  ->GetUserSettings()
                  ->IsTrustedVaultKeyRequiredForPreferredDataTypes());
  ASSERT_FALSE(GetSyncService(0)->GetActiveDataTypes().Has(syncer::PASSWORDS));

  histogram_tester.ExpectUniqueSample("Sync.TrustedVaultErrorShownOnStartup",
                                      /*sample=*/true,
                                      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "Sync.TrustedVaultErrorShownOnStartup.MigratedLast28Days",
      /*sample=*/true,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "Sync.TrustedVaultErrorShownOnStartup.MigratedLast7Days",
      /*sample=*/true,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectTotalCount(
      "Sync.TrustedVaultErrorShownOnStartup.MigratedLast3Days",
      /*count=*/0);
  histogram_tester.ExpectTotalCount(
      "Sync.TrustedVaultErrorShownOnStartup.MigratedLastDay",
      /*count=*/0);
  histogram_tester.ExpectUniqueSample(
      "Sync.TrustedVaultErrorShownOnFirstTimeSync2",
      /*sample=*/true,
      /*expected_bucket_count=*/1);
}

IN_PROC_BROWSER_TEST_P(
    SingleClientNigoriWithWebApiTest,
    PRE_ShouldRecordTrustedVaultErrorShownOnStartupWhenErrorNotShown) {
  ASSERT_TRUE(SetupClients());

  // There needs to be an existing tab for the second tab (the retrieval flow)
  // to be closeable via javascript.
  chrome::AddTabAt(GetBrowser(0), GURL(url::kAboutBlankURL), /*index=*/0,
                   /*foreground=*/true);

  // Mimic opening a web page where the user can interact with the retrieval
  // flow, while the user is signed out.
  OpenTabForSyncKeyRetrieval(
      GetBrowser(0),
      trusted_vault::TrustedVaultUserActionTriggerForUMA::kProfileMenu);
  ASSERT_THAT(GetBrowser(0)->tab_strip_model()->GetActiveWebContents(),
              NotNull());

  // Wait until the page closes and keys are persisted.
  ASSERT_TRUE(
      TabClosedChecker(GetBrowser(0)->tab_strip_model()->GetActiveWebContents())
          .Wait());
  base::RunLoop run_loop;
  static_cast<trusted_vault::StandaloneTrustedVaultClient*>(
      GetSyncTrustedVaultClient())
      ->WaitForIdleForTesting(run_loop.QuitClosure());
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_P(
    SingleClientNigoriWithWebApiTest,
    ShouldRecordTrustedVaultErrorShownOnStartupWhenErrorNotShown) {
  // Mimic the account being already using a trusted vault passphrase.
  SetNigoriInFakeServer(BuildTrustedVaultNigoriSpecifics({kTestEncryptionKey}),
                        GetFakeServer());

  base::HistogramTester histogram_tester;
  ASSERT_TRUE(SetupSync());
  ASSERT_FALSE(GetSyncService(0)
                   ->GetUserSettings()
                   ->IsTrustedVaultKeyRequiredForPreferredDataTypes());
  ASSERT_TRUE(GetSyncService(0)->GetActiveDataTypes().Has(syncer::PASSWORDS));

  histogram_tester.ExpectUniqueSample("Sync.TrustedVaultErrorShownOnStartup",
                                      /*sample=*/false,
                                      /*expected_bucket_count=*/1);
}

IN_PROC_BROWSER_TEST_P(SingleClientNigoriWithWebApiTest,
                       ShouldReportDegradedTrustedVaultRecoverability) {
  base::HistogramTester histogram_tester;

  // 4 days is an arbitrary value between 3 days and 7 days to allow testing
  // histogram suffixes.
  const base::Time migration_time = base::Time::Now() - base::Days(4);

  // Mimic the key being available upon startup but recoverability degraded.
  const std::vector<uint8_t> trusted_vault_key =
      GetSecurityDomainsServer()->RotateTrustedVaultKey(
          trusted_vault::SecurityDomainId::kChromeSync,
          /*last_trusted_vault_key=*/trusted_vault::
              GetConstantTrustedVaultKey());
  RequirePublicKeyToAvoidRecoverabilityDegraded(kTestRecoveryMethodPublicKey);
  SetNigoriInFakeServer(
      BuildTrustedVaultNigoriSpecifics(
          /*trusted_vault_keys=*/{trusted_vault_key}, migration_time),
      GetFakeServer());
  ASSERT_TRUE(SetupClients());
  GetSyncTrustedVaultClient()->StoreKeys(
      kDefaultGaiaId,
      GetSecurityDomainsServer()->GetAllTrustedVaultKeys(
          trusted_vault::SecurityDomainId::kChromeSync),
      /*last_key_version=*/
      GetSecurityDomainsServer()->GetCurrentEpoch(
          trusted_vault::SecurityDomainId::kChromeSync),
      /*trigger=*/std::nullopt);
  ASSERT_TRUE(SetupSync());

  ASSERT_TRUE(GetSecurityDomainsServer()->IsRecoverabilityDegraded(
      trusted_vault::SecurityDomainId::kChromeSync));
  EXPECT_TRUE(TrustedVaultRecoverabilityDegradedStateChecker(GetSyncService(0),
                                                             /*degraded=*/true)
                  .Wait());

  EXPECT_TRUE(GetSyncService(0)
                  ->GetUserSettings()
                  ->IsTrustedVaultRecoverabilityDegraded());

  ASSERT_THAT(GetSyncService(0)->GetUserSettings()->GetPassphraseType(),
              Eq(syncer::PassphraseType::kTrustedVaultPassphrase));
  ASSERT_FALSE(GetSyncService(0)
                   ->GetUserSettings()
                   ->IsTrustedVaultKeyRequiredForPreferredDataTypes());

#if !BUILDFLAG(IS_CHROMEOS)
  // Verify the profile-menu error string.
  EXPECT_THAT(GetSyncService(0)->GetUserActionableError(),
              Eq(syncer::SyncService::UserActionableError::
                     kTrustedVaultRecoverabilityDegradedForPasswords));
#endif  // !BUILDFLAG(IS_CHROMEOS)

  // Mimic opening a web page where the user can interact with the degraded
  // recoverability flow. Before that, there needs to be an existing tab for the
  // second tab to be closeable via javascript.
  chrome::AddTabAt(GetBrowser(0), GURL(url::kAboutBlankURL), /*index=*/0,
                   /*foreground=*/true);
  OpenTabForSyncKeyRecoverabilityDegraded(
      GetBrowser(0),
      trusted_vault::TrustedVaultUserActionTriggerForUMA::kProfileMenu);
  ASSERT_THAT(GetBrowser(0)->tab_strip_model()->GetActiveWebContents(),
              NotNull());

  EXPECT_TRUE(TrustedVaultRecoverabilityDegradedStateChecker(GetSyncService(0),
                                                             /*degraded=*/false)
                  .Wait());
  EXPECT_FALSE(GetSyncService(0)
                   ->GetUserSettings()
                   ->IsTrustedVaultRecoverabilityDegraded());
  EXPECT_FALSE(GetSecurityDomainsServer()->IsRecoverabilityDegraded(
      trusted_vault::SecurityDomainId::kChromeSync));

#if !BUILDFLAG(IS_CHROMEOS)
  // Verify the profile-menu error string is empty.
  EXPECT_EQ(GetSyncService(0)->GetUserActionableError(),
            syncer::SyncService::UserActionableError::kNone);
#endif  // !BUILDFLAG(IS_CHROMEOS)

  histogram_tester.ExpectUniqueSample(
      "Sync.TrustedVaultRecoverabilityDegradedOnStartup",
      /*sample=*/true, /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "Sync.TrustedVaultRecoverabilityDegradedOnStartup.MigratedLast28Days",
      /*sample=*/true,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "Sync.TrustedVaultRecoverabilityDegradedOnStartup.MigratedLast7Days",
      /*sample=*/true,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectTotalCount(
      "Sync.TrustedVaultRecoverabilityDegradedOnStartup.MigratedLast3Days",
      /*count=*/0);
  histogram_tester.ExpectTotalCount(
      "Sync.TrustedVaultRecoverabilityDegradedOnStartup.MigratedLastDay",
      /*count=*/0);

  // TODO(crbug.com/40178774): Verify the recovery method hint added to the fake
  // server.
}

IN_PROC_BROWSER_TEST_P(
    SingleClientNigoriWithWebApiTest,
    ShouldDeferAddingTrustedVaultRecoverabilityMethodUntilSignIn) {
  const int kTestMethodTypeHint = 8;

  // Mimic the account being already using a trusted vault passphrase.
  const std::vector<uint8_t> trusted_vault_key =
      GetSecurityDomainsServer()->RotateTrustedVaultKey(
          trusted_vault::SecurityDomainId::kChromeSync,
          /*last_trusted_vault_key=*/trusted_vault::
              GetConstantTrustedVaultKey());
  SetNigoriInFakeServer(BuildTrustedVaultNigoriSpecifics(
                            /*trusted_vault_keys=*/{trusted_vault_key}),
                        GetFakeServer());
  ASSERT_TRUE(SetupClients());

  // Mimic the key being available upon startup but recoverability degraded.
  RequirePublicKeyToAvoidRecoverabilityDegraded(kTestRecoveryMethodPublicKey);
  GetSyncTrustedVaultClient()->StoreKeys(
      kDefaultGaiaId,
      GetSecurityDomainsServer()->GetAllTrustedVaultKeys(
          trusted_vault::SecurityDomainId::kChromeSync),
      /*last_key_version=*/
      GetSecurityDomainsServer()->GetCurrentEpoch(
          trusted_vault::SecurityDomainId::kChromeSync),
      /*trigger=*/std::nullopt);

  // Mimic a recovery method being added before or during sign-in, which should
  // be deferred until sign-in completes.
  base::test::TestFuture<bool> future;
  GetSyncTrustedVaultClient()->AddTrustedRecoveryMethod(
      kDefaultGaiaId, kTestRecoveryMethodPublicKey, kTestMethodTypeHint,
      future.GetCallback());

  ASSERT_TRUE(GetSecurityDomainsServer()->IsRecoverabilityDegraded(
      trusted_vault::SecurityDomainId::kChromeSync));

  // Sign in now and wait until sync initializes.
  ASSERT_TRUE(SetupSync());

  // Wait until AddTrustedRecoveryMethod() completes.
  EXPECT_TRUE(future.Get());

  EXPECT_TRUE(TrustedVaultRecoverabilityDegradedStateChecker(GetSyncService(0),
                                                             /*degraded=*/false)
                  .Wait());
  EXPECT_FALSE(GetSecurityDomainsServer()->IsRecoverabilityDegraded(
      trusted_vault::SecurityDomainId::kChromeSync));
}

IN_PROC_BROWSER_TEST_P(
    SingleClientNigoriWithWebApiTest,
    ShouldDeferAddingTrustedVaultRecoverabilityMethodUntilAuthErrorFixed) {
  const int kTestMethodTypeHint = 8;

  // Mimic the account being already using a trusted vault passphrase.
  const std::vector<uint8_t> trusted_vault_key =
      GetSecurityDomainsServer()->RotateTrustedVaultKey(
          trusted_vault::SecurityDomainId::kChromeSync,
          /*last_trusted_vault_key=*/trusted_vault::
              GetConstantTrustedVaultKey());
  SetNigoriInFakeServer(BuildTrustedVaultNigoriSpecifics(
                            /*trusted_vault_keys=*/{trusted_vault_key}),
                        GetFakeServer());
  ASSERT_TRUE(SetupClients());

  // Mimic the key being available upon startup but recoverability degraded.
  RequirePublicKeyToAvoidRecoverabilityDegraded(kTestRecoveryMethodPublicKey);
  GetSyncTrustedVaultClient()->StoreKeys(
      kDefaultGaiaId,
      GetSecurityDomainsServer()->GetAllTrustedVaultKeys(
          trusted_vault::SecurityDomainId::kChromeSync),
      /*last_key_version=*/
      GetSecurityDomainsServer()->GetCurrentEpoch(
          trusted_vault::SecurityDomainId::kChromeSync),
      /*trigger=*/std::nullopt);
  ASSERT_TRUE(GetSecurityDomainsServer()->IsRecoverabilityDegraded(
      trusted_vault::SecurityDomainId::kChromeSync));

  // Sign in now and wait until sync initializes.
  ASSERT_TRUE(SetupSync());

  // Enter a persistent auth error state.
  if (GetSetupSyncMode() == SetupSyncMode::kSyncTransportOnly) {
    GetClient(0)->EnterSignInPendingStateForPrimaryAccount();
  } else {
    GetClient(0)->EnterSyncPausedStateForPrimaryAccount();
  }
  ASSERT_TRUE(GetSyncService(0)->GetAuthError().IsPersistentError());

  // Mimic a recovery method being added during a persistent auth error, which
  // should be deferred until the auth error is resolved.
  base::test::TestFuture<bool> future;
  GetSyncTrustedVaultClient()->AddTrustedRecoveryMethod(
      kDefaultGaiaId, kTestRecoveryMethodPublicKey, kTestMethodTypeHint,
      future.GetCallback());

  // Mimic the auth error state being resolved.
  ASSERT_TRUE(GetSecurityDomainsServer()->IsRecoverabilityDegraded(
      trusted_vault::SecurityDomainId::kChromeSync));
  if (GetSetupSyncMode() == SetupSyncMode::kSyncTransportOnly) {
    GetClient(0)->ExitSignInPendingStateForPrimaryAccount();
  } else {
    GetClient(0)->ExitSyncPausedStateForPrimaryAccount();
  }
  ASSERT_FALSE(GetSyncService(0)->GetAuthError().IsPersistentError());

  // Wait until AddTrustedRecoveryMethod() completes.
  EXPECT_TRUE(future.Get());

  EXPECT_TRUE(TrustedVaultRecoverabilityDegradedStateChecker(GetSyncService(0),
                                                             /*degraded=*/false)
                  .Wait());
  EXPECT_FALSE(GetSecurityDomainsServer()->IsRecoverabilityDegraded(
      trusted_vault::SecurityDomainId::kChromeSync));
}

IN_PROC_BROWSER_TEST_P(
    SingleClientNigoriWithWebApiTest,
    ShouldReportDegradedTrustedVaultRecoverabilityUponResolvedAuthError) {
  // Mimic the key being available upon startup and recoverability good (not
  // degraded).
  const std::vector<uint8_t> trusted_vault_key =
      GetSecurityDomainsServer()->RotateTrustedVaultKey(
          trusted_vault::SecurityDomainId::kChromeSync,
          /*last_trusted_vault_key=*/trusted_vault::
              GetConstantTrustedVaultKey());
  SetNigoriInFakeServer(BuildTrustedVaultNigoriSpecifics(
                            /*trusted_vault_keys=*/{trusted_vault_key}),
                        GetFakeServer());
  ASSERT_TRUE(SetupClients());
  GetSyncTrustedVaultClient()->StoreKeys(
      kDefaultGaiaId,
      GetSecurityDomainsServer()->GetAllTrustedVaultKeys(
          trusted_vault::SecurityDomainId::kChromeSync),
      /*last_key_version=*/
      GetSecurityDomainsServer()->GetCurrentEpoch(
          trusted_vault::SecurityDomainId::kChromeSync),
      /*trigger=*/std::nullopt);
  ASSERT_TRUE(SetupSync());
  ASSERT_FALSE(GetSecurityDomainsServer()->IsRecoverabilityDegraded(
      trusted_vault::SecurityDomainId::kChromeSync));
  ASSERT_FALSE(GetSyncService(0)
                   ->GetUserSettings()
                   ->IsTrustedVaultRecoverabilityDegraded());

  // Mimic a server-side persistent auth error together with a degraded
  // recoverability, such as an account recovery flow that resets the account
  // password.
  signin::UpdatePersistentErrorOfRefreshTokenForAccount(
      IdentityManagerFactory::GetForProfile(GetProfile(0)),
      GetSyncService(0)->GetAccountInfo().account_id,
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));

  RequirePublicKeyToAvoidRecoverabilityDegraded(kTestRecoveryMethodPublicKey);

  // Mimic resolving the auth error (e.g. user reauth).
  signin::UpdatePersistentErrorOfRefreshTokenForAccount(
      IdentityManagerFactory::GetForProfile(GetProfile(0)),
      GetSyncService(0)->GetAccountInfo().account_id, GoogleServiceAuthError());

  // The recoverability state should be immediately refreshed.
  EXPECT_TRUE(TrustedVaultRecoverabilityDegradedStateChecker(GetSyncService(0),
                                                             /*degraded=*/true)
                  .Wait());
}

// Device registration attempt should be taken upon sign in into primary
// profile. It should be successful when security domain server allows device
// registration with constant key.
IN_PROC_BROWSER_TEST_P(SingleClientNigoriWithWebApiTest,
                       ShouldRegisterDeviceWithConstantKey) {
  ASSERT_TRUE(SetupSync());
  // TODO(crbug.com/40143545): consider checking member public key (requires
  // either ability to overload key generator in the test or exposing public key
  // from the client).
  EXPECT_TRUE(FakeSecurityDomainsServerMemberStatusChecker(
                  /*expected_member_count=*/1,
                  /*expected_trusted_vault_key=*/
                  trusted_vault::GetConstantTrustedVaultKey(),
                  GetSecurityDomainsServer())
                  .Wait());
  EXPECT_FALSE(GetSecurityDomainsServer()->ReceivedInvalidRequest());
}

IN_PROC_BROWSER_TEST_P(
    SingleClientNigoriWithWebApiTest,
    ShouldSilentlyEnrollInTrustedVaultAndReencryptPasswords) {
  std::unique_ptr<trusted_vault::SecureBoxKeyPair> gaia_password_key_pair =
      trusted_vault::SecureBoxKeyPair::GenerateRandom();
  const std::vector<uint8_t> gaia_password_public_key =
      gaia_password_key_pair->public_key().ExportToBytes();
  GetSecurityDomainsServer()->SetGaiaPasswordKeyPair(
      std::move(gaia_password_key_pair));

  ASSERT_TRUE(SetupSync());
  ASSERT_TRUE(
      SetTrustedVaultPassphraseEligibilityCapability(/*eligible=*/true));

  ASSERT_THAT(GetSyncService(0)->GetUserSettings()->GetPassphraseType(),
              Eq(syncer::PassphraseType::kKeystorePassphrase));
  ASSERT_TRUE(FakeSecurityDomainsServerMemberStatusChecker(
                  /*expected_member_count=*/1,
                  /*expected_trusted_vault_key=*/
                  trusted_vault::GetConstantTrustedVaultKey(),
                  GetSecurityDomainsServer())
                  .Wait());
  // `FakeSecurityDomainsServerMemberStatusChecker` unblocks once the server
  // handles registration; wait for the client to finish processing the response
  // and persisting the pre-enrollment constant key locally.
  base::test::TestFuture<void> idle_future;
  static_cast<trusted_vault::StandaloneTrustedVaultClient*>(
      GetSyncTrustedVaultClient())
      ->WaitForIdleForTesting(idle_future.GetCallback());
  ASSERT_TRUE(idle_future.Wait());

  // Save a keystore-encrypted password before silent enrollment.
  const KeyParamsForTesting keystore_key_params =
      KeystoreKeyParamsForTesting(GetFakeServer()->GetKeystoreKeys().back());
  const password_manager::PasswordForm password_form1 =
      passwords_helper::CreateTestPasswordForm(1, GetPasswordStoreType());
  GetPasswordStore()->AddLogin(
      password_manager::FromPasswordForm(password_form1));
  ASSERT_TRUE(
      ServerPasswordsEqualityChecker(GetFakeServer(), {password_form1},
                                     keystore_key_params.password,
                                     keystore_key_params.derivation_params)
          .Wait());

  base::HistogramTester histogram_tester;
  base::test::TestFuture<bool> can_enroll_future;
  GetSyncService(0)->GetUserSettings()->IsTrustedVaultEnrollmentPossible(
      can_enroll_future.GetCallback());
  EXPECT_TRUE(can_enroll_future.Get());
  histogram_tester.ExpectUniqueSample(
      "Sync.TrustedVaultCanEnrollOutcome",
      syncer::SyncTrustedVaultCanEnrollOutcome::kEligible, 1);

  base::test::TestFuture<bool> enroll_future;
  GetSyncService(0)->GetUserSettings()->EnrollInTrustedVault(
      enroll_future.GetCallback());
  const bool enrolled = enroll_future.Get();
  histogram_tester.ExpectUniqueSample(
      "Sync.TrustedVaultEnrollOutcome",
      syncer::SyncTrustedVaultEnrollOutcome::kSuccess, 1);
  ASSERT_TRUE(enrolled);

  EXPECT_THAT(GetSyncService(0)->GetUserSettings()->GetPassphraseType(),
              Eq(syncer::PassphraseType::kTrustedVaultPassphrase));
  EXPECT_FALSE(GetSyncService(0)
                   ->GetUserSettings()
                   ->IsTrustedVaultKeyRequiredForPreferredDataTypes());
  EXPECT_FALSE(GetSyncService(0)
                   ->GetUserSettings()
                   ->IsTrustedVaultRecoverabilityDegraded());

  sync_pb::NigoriSpecifics specifics;
  ASSERT_TRUE(GetServerNigori(GetFakeServer(), &specifics));
  EXPECT_EQ(specifics.passphrase_type(),
            sync_pb::NigoriSpecifics::TRUSTED_VAULT_PASSPHRASE);
  EXPECT_EQ(specifics.trusted_vault_debug_info().key_version(),
            GetSecurityDomainsServer()->GetCurrentEpoch(
                trusted_vault::SecurityDomainId::kChromeSync));
  EXPECT_GT(specifics.trusted_vault_debug_info().migration_time(), 0);

  const std::vector<std::vector<uint8_t>> all_trusted_vault_keys =
      GetSecurityDomainsServer()->GetAllTrustedVaultKeys(
          trusted_vault::SecurityDomainId::kChromeSync);
  ASSERT_THAT(all_trusted_vault_keys,
              ElementsAre(trusted_vault::GetConstantTrustedVaultKey(),
                          Ne(trusted_vault::GetConstantTrustedVaultKey())));
  const std::vector<uint8_t>& rotated_key = all_trusted_vault_keys.back();

  const std::vector<trusted_vault::FakeSecurityDomainsServer::Member> members =
      GetSecurityDomainsServer()->GetMembers(
          trusted_vault::SecurityDomainId::kChromeSync);
  EXPECT_THAT(members,
              Contains(trusted_vault::FakeSecurityDomainsServer::Member{
                  .public_key = gaia_password_public_key,
                  .member_type = trusted_vault_pb::SecurityDomainMember::
                      MEMBER_TYPE_GAIA_PASSWORD}));
  EXPECT_THAT(
      members,
      Contains(
          Field(&trusted_vault::FakeSecurityDomainsServer::Member::member_type,
                trusted_vault_pb::SecurityDomainMember::
                    MEMBER_TYPE_PHYSICAL_DEVICE)));
  EXPECT_TRUE(GetSecurityDomainsServer()->AllMembersHaveKey(
      trusted_vault::SecurityDomainId::kChromeSync, rotated_key));
  EXPECT_FALSE(GetSecurityDomainsServer()->ReceivedInvalidRequest());

  // The pre-existing password on `FakeServer` must be re-encrypted with the
  // rotated Trusted Vault key, and newly saved passwords must also commit
  // encrypted with `rotated_key`.
  const KeyParamsForTesting rotated_key_params =
      TrustedVaultKeyParamsForTesting(rotated_key);
  EXPECT_TRUE(
      ServerPasswordsEqualityChecker(GetFakeServer(), {password_form1},
                                     rotated_key_params.password,
                                     rotated_key_params.derivation_params)
          .Wait());

  const password_manager::PasswordForm password_form2 =
      passwords_helper::CreateTestPasswordForm(2, GetPasswordStoreType());
  GetPasswordStore()->AddLogin(
      password_manager::FromPasswordForm(password_form2));
  EXPECT_TRUE(ServerPasswordsEqualityChecker(
                  GetFakeServer(), {password_form1, password_form2},
                  rotated_key_params.password,
                  rotated_key_params.derivation_params)
                  .Wait());

  base::test::TestFuture<bool> post_enroll_can_enroll_future;
  GetSyncService(0)->GetUserSettings()->IsTrustedVaultEnrollmentPossible(
      post_enroll_can_enroll_future.GetCallback());
  EXPECT_FALSE(post_enroll_can_enroll_future.Get());
  histogram_tester.ExpectBucketCount(
      "Sync.TrustedVaultCanEnrollOutcome",
      syncer::SyncTrustedVaultCanEnrollOutcome::kAlreadyTrustedVaultPassphrase,
      1);
}

// If device was successfully registered with constant key, it should silently
// follow key rotation and transit to trusted vault passphrase without going
// through key retrieval flow.
IN_PROC_BROWSER_TEST_P(SingleClientNigoriWithWebApiTest,
                       ShouldFollowInitialKeyRotation) {
  ASSERT_TRUE(SetupSync());
  ASSERT_TRUE(FakeSecurityDomainsServerMemberStatusChecker(
                  /*expected_member_count=*/1,
                  /*expected_trusted_vault_key=*/
                  trusted_vault::GetConstantTrustedVaultKey(),
                  GetSecurityDomainsServer())
                  .Wait());

  // Rotate trusted vault key and mimic transition to trusted vault passphrase
  // type.
  base::HistogramTester histogram_tester;
  std::vector<uint8_t> new_trusted_vault_key =
      GetSecurityDomainsServer()->RotateTrustedVaultKey(
          trusted_vault::SecurityDomainId::kChromeSync,
          /*last_trusted_vault_key=*/trusted_vault::
              GetConstantTrustedVaultKey());
  SetNigoriInFakeServer(
      BuildTrustedVaultNigoriSpecifics(
          /*trusted_vault_keys=*/{GetFakeServer()->GetKeystoreKeys().back(),
                                  new_trusted_vault_key}),
      GetFakeServer());

  // Inject password encrypted with trusted vault key and verify client is able
  // to decrypt it.
  const KeyParamsForTesting trusted_vault_key_params =
      TrustedVaultKeyParamsForTesting(new_trusted_vault_key);
  const password_manager::PasswordForm password_form =
      passwords_helper::CreateTestPasswordForm(0, GetPasswordStoreType());
  passwords_helper::InjectEncryptedServerPassword(
      password_form, trusted_vault_key_params.password,
      trusted_vault_key_params.derivation_params, GetFakeServer());
  EXPECT_TRUE(WaitForPasswordForms({password_form}));
  EXPECT_FALSE(GetSecurityDomainsServer()->ReceivedInvalidRequest());

  histogram_tester.ExpectUniqueSample(
      "TrustedVault.RecoverKeysOutcome.ChromeSync",
      /*sample=*/trusted_vault::TrustedVaultRecoverKeysOutcomeForUMA::kSuccess,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.DownloadKeysStatus.PhysicalDevice.ChromeSync",
      /*sample=*/trusted_vault::TrustedVaultDownloadKeysStatusForUMA::kSuccess,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.SecurityDomainServiceURLFetchResponse.DownloadKeys",
      /*sample=*/200,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.SecurityDomainServiceURLFetchResponse.DownloadKeys."
      "ChromeSync",
      /*sample=*/200,
      /*expected_bucket_count=*/1);
}

// Regression test for crbug.com/40802753: after following key rotation the
// client should still send all trusted vault keys (including keys that predate
// key rotation) to the server when adding recovery method.
IN_PROC_BROWSER_TEST_P(SingleClientNigoriWithWebApiTest,
                       ShouldFollowKeyRotationAndAddRecoveryMethod) {
  ASSERT_TRUE(SetupSync());
  ASSERT_TRUE(FakeSecurityDomainsServerMemberStatusChecker(
                  /*expected_member_count=*/1,
                  /*expected_trusted_vault_key=*/
                  trusted_vault::GetConstantTrustedVaultKey(),
                  GetSecurityDomainsServer())
                  .Wait());

  std::vector<uint8_t> new_trusted_vault_key =
      GetSecurityDomainsServer()->RotateTrustedVaultKey(
          trusted_vault::SecurityDomainId::kChromeSync,
          /*last_trusted_vault_key=*/trusted_vault::
              GetConstantTrustedVaultKey());
  // Trigger following key rotation client-side.
  SetNigoriInFakeServer(
      BuildTrustedVaultNigoriSpecifics(
          /*trusted_vault_keys=*/{GetFakeServer()->GetKeystoreKeys().back(),
                                  new_trusted_vault_key}),
      GetFakeServer());

  const int kTestMethodTypeHint = 8;

  // Enter degraded recoverability state.
  RequirePublicKeyToAvoidRecoverabilityDegraded(kTestRecoveryMethodPublicKey);
  ASSERT_TRUE(GetSecurityDomainsServer()->IsRecoverabilityDegraded(
      trusted_vault::SecurityDomainId::kChromeSync));
  ASSERT_TRUE(TrustedVaultRecoverabilityDegradedStateChecker(GetSyncService(0),
                                                             /*degraded=*/true)
                  .Wait());

  // Mimic a recovery method being added.
  base::test::TestFuture<bool> future;
  GetSyncTrustedVaultClient()->AddTrustedRecoveryMethod(
      kDefaultGaiaId, kTestRecoveryMethodPublicKey, kTestMethodTypeHint,
      future.GetCallback());
  EXPECT_TRUE(future.Get());

  // Verify that recovery method was added. Server rejects the request if client
  // didn't send all keys.
  EXPECT_TRUE(TrustedVaultRecoverabilityDegradedStateChecker(GetSyncService(0),
                                                             /*degraded=*/false)
                  .Wait());
  EXPECT_FALSE(GetSecurityDomainsServer()->IsRecoverabilityDegraded(
      trusted_vault::SecurityDomainId::kChromeSync));
}

// This test verifies that client handles security domain reset and able to
// register again after that and follow key rotation.
IN_PROC_BROWSER_TEST_P(SingleClientNigoriWithWebApiTest,
                       ShouldFollowKeyRotationAfterSecurityDomainReset) {
  ASSERT_TRUE(SetupSync());
  ASSERT_TRUE(FakeSecurityDomainsServerMemberStatusChecker(
                  /*expected_member_count=*/1,
                  /*expected_trusted_vault_key=*/
                  trusted_vault::GetConstantTrustedVaultKey(),
                  GetSecurityDomainsServer())
                  .Wait());

  // Rotate trusted vault key and mimic transition to trusted vault passphrase
  // type.
  std::vector<uint8_t> trusted_vault_key1 =
      GetSecurityDomainsServer()->RotateTrustedVaultKey(
          trusted_vault::SecurityDomainId::kChromeSync,
          /*last_trusted_vault_key=*/trusted_vault::
              GetConstantTrustedVaultKey());
  SetNigoriInFakeServer(
      BuildTrustedVaultNigoriSpecifics(
          /*trusted_vault_keys=*/{GetFakeServer()->GetKeystoreKeys().back(),
                                  trusted_vault_key1}),
      GetFakeServer());

  // Ensure that client has finished following key rotation by verifying
  // passwords are decryptable.
  const KeyParamsForTesting trusted_vault_key_params1 =
      TrustedVaultKeyParamsForTesting(trusted_vault_key1);
  const password_manager::PasswordForm password_form1 =
      passwords_helper::CreateTestPasswordForm(1, GetPasswordStoreType());
  passwords_helper::InjectEncryptedServerPassword(
      password_form1, trusted_vault_key_params1.password,
      trusted_vault_key_params1.derivation_params, GetFakeServer());
  ASSERT_TRUE(WaitForPasswordForms({password_form1}));

  // Reset security domain state and mimic sync data reset.
  GetSecurityDomainsServer()->ResetData();
  GetFakeServer()->ClearServerData();

  if (GetSetupSyncMode() == SyncTest::SetupSyncMode::kSyncTheFeature) {
    // If sync the feature is enabled, the sync reset via dashboard should have
    // turned it off. Wait until the client is aware of reset.
    ASSERT_TRUE(SyncDisabledChecker(GetSyncService(0)).Wait());

#if BUILDFLAG(IS_CHROMEOS)
    ASSERT_TRUE(GetSyncService(0)
                    ->GetUserSettings()
                    ->IsSyncFeatureDisabledViaDashboard());
    GetSyncService(0)
        ->GetUserSettings()
        ->ClearSyncFeatureDisabledViaDashboard();
#else   // BUILDFLAG(IS_CHROMEOS)
    ASSERT_TRUE(SetupSync());
#endif  // BUILDFLAG(IS_CHROMEOS)
  }

  // Make sure that client is able to follow key rotation with fresh security
  // domain state.
  ASSERT_TRUE(FakeSecurityDomainsServerMemberStatusChecker(
                  /*expected_member_count=*/1,
                  /*expected_trusted_vault_key=*/
                  trusted_vault::GetConstantTrustedVaultKey(),
                  GetSecurityDomainsServer())
                  .Wait());

  std::vector<uint8_t> trusted_vault_key2 =
      GetSecurityDomainsServer()->RotateTrustedVaultKey(
          trusted_vault::SecurityDomainId::kChromeSync,
          /*last_trusted_vault_key=*/trusted_vault::
              GetConstantTrustedVaultKey());
  SetNigoriInFakeServer(
      BuildTrustedVaultNigoriSpecifics(
          /*trusted_vault_keys=*/{GetFakeServer()->GetKeystoreKeys().back(),
                                  trusted_vault_key2}),
      GetFakeServer());

  const KeyParamsForTesting trusted_vault_key_params2 =
      TrustedVaultKeyParamsForTesting(trusted_vault_key2);
  const password_manager::PasswordForm password_form2 =
      passwords_helper::CreateTestPasswordForm(2, GetPasswordStoreType());
  passwords_helper::InjectEncryptedServerPassword(
      password_form2, trusted_vault_key_params2.password,
      trusted_vault_key_params2.derivation_params, GetFakeServer());

  if (GetSetupSyncMode() == SyncTest::SetupSyncMode::kSyncTransportOnly) {
    // With sync the transport , `password_form1` is permanently deleted, as it
    // doesn't exist server-side.
    EXPECT_TRUE(WaitForPasswordForms({password_form2}));
  } else {
    // |password_form1| has never been deleted locally, so client should have
    // both forms now if sync the feature is enabled.
    EXPECT_TRUE(WaitForPasswordForms({password_form1, password_form2}));
  }
  EXPECT_FALSE(GetSecurityDomainsServer()->ReceivedInvalidRequest());
}

IN_PROC_BROWSER_TEST_P(
    SingleClientNigoriSyncTest,
    ShouldPauseSyncForEncryptedTypesWhenKeystoreKeysRequired) {
  const std::vector<std::vector<uint8_t>>& server_keystore_keys =
      GetFakeServer()->GetKeystoreKeys();
  ASSERT_THAT(server_keystore_keys, SizeIs(1));

  std::vector<uint8_t> wrong_keystore_key = server_keystore_keys[0];
  wrong_keystore_key[0] ^= 0xFF;

  const KeyParamsForTesting kWrongKeystoreKeyParams =
      KeystoreKeyParamsForTesting(wrong_keystore_key);

  SetNigoriInFakeServer(
      BuildKeystoreNigoriSpecifics(
          /*keybag_keys_params=*/{kWrongKeystoreKeyParams},
          /*keystore_decryptor_params=*/kWrongKeystoreKeyParams,
          /*keystore_key_params=*/kWrongKeystoreKeyParams),
      GetFakeServer());

  const std::u16string kBookmarkTitle = u"Bookmark title";
  const GURL kBookmarkUrl = GURL("https://example.com");
  GetFakeServer()->InjectEntity(bookmarks_helper::CreateBookmarkServerEntity(
      kBookmarkTitle, kBookmarkUrl));

  ASSERT_TRUE(SetupSync(NO_WAITING));

  EXPECT_TRUE(KeystoreKeysRequiredChecker(GetSyncService(0)).Wait());

  // Bookmarks are unencrypted and should continue to sync.
  EXPECT_TRUE(
      bookmarks_helper::BookmarksTitleChecker(0, kBookmarkTitle, 1).Wait());

  // Passwords are encrypted and should be paused.
  EXPECT_FALSE(GetSyncService(0)->GetActiveDataTypes().Has(syncer::PASSWORDS));

  // The user-facing error should NOT indicate that a passphrase is required,
  // nor should it show any user-actionable errors.
  EXPECT_FALSE(GetSyncService(0)->GetUserSettings()->IsPassphraseRequired());
  EXPECT_EQ(GetSyncService(0)->GetUserActionableError(),
            syncer::SyncService::UserActionableError::kNone);
}

// ChromeOS doesn't have unconsented primary accounts.
#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_P(SingleClientNigoriWithWebApiTest,
                       ShouldAcceptEncryptionKeysFromTheWebInTransportMode) {
  // Mimic the account using a trusted vault passphrase.
  SetNigoriInFakeServer(BuildTrustedVaultNigoriSpecifics({kTestEncryptionKey}),
                        GetFakeServer());

  ASSERT_TRUE(SignIn());
  ASSERT_FALSE(GetSyncService(0)->IsSyncFeatureEnabled());

  // The error is now shown, because PASSWORDS is trying to sync. The data
  // type isn't active yet though due to the missing encryption keys.
  ASSERT_TRUE(
      TrustedVaultKeyRequiredForPreferredDataTypesChecker(GetSyncService(0))
          .Wait());
  ASSERT_THAT(GetSyncService(0)->GetUserActionableError(),
              Eq(syncer::SyncService::UserActionableError::
                     kNeedsTrustedVaultKeyForPasswords));
  ASSERT_FALSE(GetSyncService(0)->GetActiveDataTypes().Has(syncer::PASSWORDS));

  // Let's resolve the error. Mimic opening the web page where the user would
  // interact with the retrieval flow. Add an extra tab so the flow tab can be
  // closed via javascript.
  chrome::AddTabAt(GetBrowser(0), GURL(url::kAboutBlankURL), /*index=*/0,
                   /*foreground=*/true);
  OpenTabForSyncKeyRetrieval(
      GetBrowser(0),
      trusted_vault::TrustedVaultUserActionTriggerForUMA::kProfileMenu);

  // Wait until the page closes, which indicates successful completion.
  ASSERT_THAT(GetBrowser(0)->tab_strip_model()->GetActiveWebContents(),
              NotNull());
  EXPECT_TRUE(
      TabClosedChecker(GetBrowser(0)->tab_strip_model()->GetActiveWebContents())
          .Wait());

  // PASSWORDS should become active and the error should disappear.
  EXPECT_TRUE(PasswordSyncActiveChecker(GetSyncService(0)).Wait());
  EXPECT_EQ(GetSyncService(0)->GetUserActionableError(),
            syncer::SyncService::UserActionableError::kNone);
}

IN_PROC_BROWSER_TEST_P(
    SingleClientNigoriWithWebApiTest,
    ShouldReportDegradedTrustedVaultRecoverabilityInTransportMode) {
  base::HistogramTester histogram_tester;

  // Mimic the key being available upon startup but recoverability degraded.
  const std::vector<uint8_t> trusted_vault_key =
      GetSecurityDomainsServer()->RotateTrustedVaultKey(
          trusted_vault::SecurityDomainId::kChromeSync,
          /*last_trusted_vault_key=*/trusted_vault::
              GetConstantTrustedVaultKey());
  RequirePublicKeyToAvoidRecoverabilityDegraded(kTestRecoveryMethodPublicKey);
  SetNigoriInFakeServer(BuildTrustedVaultNigoriSpecifics(
                            /*trusted_vault_keys=*/{trusted_vault_key}),
                        GetFakeServer());
  ASSERT_TRUE(SetupClients());
  GetSyncTrustedVaultClient()->StoreKeys(
      kDefaultGaiaId,
      GetSecurityDomainsServer()->GetAllTrustedVaultKeys(
          trusted_vault::SecurityDomainId::kChromeSync),
      /*last_key_version=*/
      GetSecurityDomainsServer()->GetCurrentEpoch(
          trusted_vault::SecurityDomainId::kChromeSync),
      /*trigger=*/std::nullopt);

  ASSERT_TRUE(SignIn());
  ASSERT_FALSE(GetSyncService(0)->IsSyncFeatureEnabled());

  ASSERT_TRUE(TrustedVaultRecoverabilityDegradedStateChecker(GetSyncService(0),
                                                             /*degraded=*/true)
                  .Wait());

  // The error is now shown, because PASSWORDS is trying to sync.
  ASSERT_THAT(GetSyncService(0)->GetUserActionableError(),
              Eq(syncer::SyncService::UserActionableError::
                     kTrustedVaultRecoverabilityDegradedForPasswords));

  // Let's resolve the error. Mimic opening a web page where the user would
  // interact with the degraded recoverability flow. Add an extra tab so the
  // flow tab can be closed via javascript.
  chrome::AddTabAt(GetBrowser(0), GURL(url::kAboutBlankURL), /*index=*/0,
                   /*foreground=*/true);
  OpenTabForSyncKeyRecoverabilityDegraded(
      GetBrowser(0),
      trusted_vault::TrustedVaultUserActionTriggerForUMA::kProfileMenu);
  EXPECT_TRUE(TrustedVaultRecoverabilityDegradedStateChecker(GetSyncService(0),
                                                             /*degraded=*/false)
                  .Wait());

  // The error should have disappeared.
  EXPECT_EQ(GetSyncService(0)->GetUserActionableError(),
            syncer::SyncService::UserActionableError::kNone);

  histogram_tester.ExpectUniqueSample(
      "Sync.TrustedVaultRecoverabilityDegradedOnStartup",
      /*sample=*/true, /*expected_bucket_count=*/1);
}

#endif  // !BUILDFLAG(IS_CHROMEOS)

class SingleClientNigoriImplicitPassphraseMigrationSyncTest
    : public SingleClientNigoriSyncTest {
 public:
  SingleClientNigoriImplicitPassphraseMigrationSyncTest() {
    feature_list_.InitAndEnableFeature(
        syncer::kSyncMigrateFromImplicitPassphrase);
  }
  ~SingleClientNigoriImplicitPassphraseMigrationSyncTest() override = default;

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    /* no prefix */,
    SingleClientNigoriImplicitPassphraseMigrationSyncTest,
    GetSyncTestModes(),
    testing::PrintToStringParamName());

IN_PROC_BROWSER_TEST_P(SingleClientNigoriImplicitPassphraseMigrationSyncTest,
                       PRE_ShouldMigrateFromImplicitPassphraseToKeystore) {
  const KeyParamsForTesting kKeyParams =
      Pbkdf2PassphraseKeyParamsForTesting("passphrase");
  sync_pb::NigoriSpecifics specifics;
  std::unique_ptr<syncer::CryptographerImpl> cryptographer =
      syncer::CryptographerImpl::FromSingleKeyForTesting(
          kKeyParams.password, kKeyParams.derivation_params);
  *specifics.mutable_encryption_keybag() =
      cryptographer->ExportEncryptedKeyBag();
  SetNigoriInFakeServer(specifics, GetFakeServer());

  const password_manager::PasswordForm password_form =
      passwords_helper::CreateTestPasswordForm(0, GetPasswordStoreType());
  passwords_helper::InjectEncryptedServerPassword(
      password_form, kKeyParams.password, kKeyParams.derivation_params,
      GetFakeServer());

  ASSERT_TRUE(SetupSync());
  ASSERT_TRUE(PassphraseRequiredChecker(GetSyncService(0)).Wait());
  EXPECT_TRUE(GetSyncService(0)->GetUserSettings()->SetDecryptionPassphrase(
      kKeyParams.password));
  EXPECT_TRUE(WaitForPasswordForms({password_form}));
}

IN_PROC_BROWSER_TEST_P(SingleClientNigoriImplicitPassphraseMigrationSyncTest,
                       ShouldMigrateFromImplicitPassphraseToKeystore) {
  ASSERT_TRUE(SetupClients());
  EXPECT_TRUE(ServerPassphraseTypeChecker(
                  GetFakeServer(), syncer::PassphraseType::kKeystorePassphrase)
                  .Wait());
  EXPECT_TRUE(PassphraseTypeChecker(GetSyncService(0),
                                    syncer::PassphraseType::kKeystorePassphrase)
                  .Wait());
}

IN_PROC_BROWSER_TEST_P(
    SingleClientNigoriImplicitPassphraseMigrationSyncTest,
    PRE_ShouldMigrateFromImplicitPassphraseToCustomPassphrase) {
  const KeyParamsForTesting kKeyParams =
      Pbkdf2PassphraseKeyParamsForTesting("passphrase");
  sync_pb::NigoriSpecifics specifics;
  std::unique_ptr<syncer::CryptographerImpl> cryptographer =
      syncer::CryptographerImpl::FromSingleKeyForTesting(
          kKeyParams.password, kKeyParams.derivation_params);
  *specifics.mutable_encryption_keybag() =
      cryptographer->ExportEncryptedKeyBag();
  specifics.set_encrypt_everything(true);
  SetNigoriInFakeServer(specifics, GetFakeServer());

  const password_manager::PasswordForm password_form =
      passwords_helper::CreateTestPasswordForm(0, GetPasswordStoreType());
  passwords_helper::InjectEncryptedServerPassword(
      password_form, kKeyParams.password, kKeyParams.derivation_params,
      GetFakeServer());

  ASSERT_TRUE(SetupSync());
  ASSERT_TRUE(PassphraseRequiredChecker(GetSyncService(0)).Wait());
  EXPECT_TRUE(GetSyncService(0)->GetUserSettings()->SetDecryptionPassphrase(
      kKeyParams.password));
  EXPECT_TRUE(WaitForPasswordForms({password_form}));
}

IN_PROC_BROWSER_TEST_P(SingleClientNigoriImplicitPassphraseMigrationSyncTest,
                       ShouldMigrateFromImplicitPassphraseToCustomPassphrase) {
  ASSERT_TRUE(SetupClients());
  EXPECT_TRUE(ServerPassphraseTypeChecker(
                  GetFakeServer(), syncer::PassphraseType::kCustomPassphrase)
                  .Wait());
  EXPECT_TRUE(PassphraseTypeChecker(GetSyncService(0),
                                    syncer::PassphraseType::kCustomPassphrase)
                  .Wait());
  EXPECT_TRUE(GetSyncService(0)
                  ->GetUserSettings()
                  ->GetExplicitPassphraseTime()
                  .is_null());
}

class SingleClientNigoriDisallowImplicitPassphraseSyncTest
    : public SingleClientNigoriSyncTest {
 public:
  SingleClientNigoriDisallowImplicitPassphraseSyncTest() {
    disallow_feature_list_.InitAndEnableFeature(
        syncer::kSyncDisallowImplicitPassphrase);
  }
  ~SingleClientNigoriDisallowImplicitPassphraseSyncTest() override = default;

 private:
  base::test::ScopedFeatureList disallow_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    /* no prefix */,
    SingleClientNigoriDisallowImplicitPassphraseSyncTest,
    GetSyncTestModes(),
    testing::PrintToStringParamName());

// Verifies that when kSyncDisallowImplicitPassphrase is enabled, an
// initialized IMPLICIT_PASSPHRASE Nigori from the server is rejected as invalid
// rather than prompting for a passphrase or decrypting data.
IN_PROC_BROWSER_TEST_P(SingleClientNigoriDisallowImplicitPassphraseSyncTest,
                       ShouldFailOnImplicitPassphraseNigori) {
  const KeyParamsForTesting kKeyParams =
      Pbkdf2PassphraseKeyParamsForTesting("passphrase");
  sync_pb::NigoriSpecifics specifics;
  std::unique_ptr<syncer::CryptographerImpl> cryptographer =
      syncer::CryptographerImpl::FromSingleKeyForTesting(
          kKeyParams.password, kKeyParams.derivation_params);
  *specifics.mutable_encryption_keybag() =
      cryptographer->ExportEncryptedKeyBag();
  SetNigoriInFakeServer(specifics, GetFakeServer());

  const password_manager::PasswordForm password_form =
      passwords_helper::CreateTestPasswordForm(0, GetPasswordStoreType());
  passwords_helper::InjectEncryptedServerPassword(
      password_form, kKeyParams.password, kKeyParams.derivation_params,
      GetFakeServer());

  base::HistogramTester histogram_tester;
  ASSERT_TRUE(SetupSync());

  histogram_tester.ExpectUniqueSample(
      "Sync.ModelError.NIGORI",
      syncer::ModelError::Type::kNigoriInvalidSpecifics,
      /*expected_bucket_count=*/1);
  EXPECT_EQ(GetSyncService(0)->GetUserSettings()->GetPassphraseType(),
            std::nullopt);
  EXPECT_FALSE(GetSyncService(0)->GetUserSettings()->IsPassphraseRequired());
  EXPECT_TRUE(WaitForPasswordForms({}));
}

// Simulates upgrading from a version with kSyncDisallowImplicitPassphrase
// disabled (PRE_ test) to a version with it enabled (main test).
class SingleClientNigoriDisallowImplicitPassphraseUpgradeSyncTest
    : public SingleClientNigoriSyncTest {
 public:
  SingleClientNigoriDisallowImplicitPassphraseUpgradeSyncTest() {
    if (content::IsPreTest()) {
      // Disable both disallow and client-side migration in PRE_ so the client
      // persists IMPLICIT_PASSPHRASE locally.
      upgrade_feature_list_.InitWithFeatures(
          {}, {syncer::kSyncDisallowImplicitPassphrase,
               syncer::kSyncMigrateFromImplicitPassphrase});
    } else {
      upgrade_feature_list_.InitAndEnableFeature(
          syncer::kSyncDisallowImplicitPassphrase);
    }
  }
  ~SingleClientNigoriDisallowImplicitPassphraseUpgradeSyncTest() override =
      default;

 private:
  base::test::ScopedFeatureList upgrade_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    /* no prefix */,
    SingleClientNigoriDisallowImplicitPassphraseUpgradeSyncTest,
    GetSyncTestModes(),
    testing::PrintToStringParamName());

IN_PROC_BROWSER_TEST_P(
    SingleClientNigoriDisallowImplicitPassphraseUpgradeSyncTest,
    PRE_ShouldRecoverFromPersistedImplicitPassphraseAfterServerMigration) {
  const KeyParamsForTesting kKeyParams =
      Pbkdf2PassphraseKeyParamsForTesting("passphrase");
  sync_pb::NigoriSpecifics specifics;
  std::unique_ptr<syncer::CryptographerImpl> cryptographer =
      syncer::CryptographerImpl::FromSingleKeyForTesting(
          kKeyParams.password, kKeyParams.derivation_params);
  *specifics.mutable_encryption_keybag() =
      cryptographer->ExportEncryptedKeyBag();
  SetNigoriInFakeServer(specifics, GetFakeServer());

  ASSERT_TRUE(SetupSync());
  ASSERT_TRUE(PassphraseRequiredChecker(GetSyncService(0)).Wait());
  ASSERT_EQ(GetSyncService(0)->GetUserSettings()->GetPassphraseType(),
            syncer::PassphraseType::kImplicitPassphrase);
}

IN_PROC_BROWSER_TEST_P(
    SingleClientNigoriDisallowImplicitPassphraseUpgradeSyncTest,
    ShouldRecoverFromPersistedImplicitPassphraseAfterServerMigration) {
  // Simulate server-side migration from IMPLICIT_PASSPHRASE to
  // KEYSTORE_PASSPHRASE while the browser was closed.
  const std::vector<std::vector<uint8_t>>& keystore_keys =
      GetFakeServer()->GetKeystoreKeys();
  ASSERT_THAT(keystore_keys, SizeIs(1));
  const KeyParamsForTesting kKeystoreKeyParams =
      KeystoreKeyParamsForTesting(keystore_keys.back());
  SetNigoriInFakeServer(BuildKeystoreNigoriSpecifics(
                            /*keybag_keys_params=*/{kKeystoreKeyParams},
                            /*keystore_decryptor_params=*/kKeystoreKeyParams,
                            /*keystore_key_params=*/kKeystoreKeyParams),
                        GetFakeServer());

  const password_manager::PasswordForm password_form =
      passwords_helper::CreateTestPasswordForm(0, GetPasswordStoreType());
  passwords_helper::InjectEncryptedServerPassword(
      password_form, kKeystoreKeyParams.password,
      kKeystoreKeyParams.derivation_params, GetFakeServer());

  base::HistogramTester histogram_tester;
  ASSERT_TRUE(SetupClients());

  // The cached IMPLICIT_PASSPHRASE pref should be treated as unknown rather
  // than surfacing stale kImplicitPassphrase, and once the bridge drops its
  // stale local IMPLICIT_PASSPHRASE Nigori and re-syncs, it should cleanly
  // transition to kKeystorePassphrase and decrypt passwords.
  EXPECT_TRUE(PassphraseTypeChecker(GetSyncService(0),
                                    syncer::PassphraseType::kKeystorePassphrase)
                  .Wait());
  EXPECT_TRUE(WaitForPasswordForms({password_form}));
  histogram_tester.ExpectTotalCount("Sync.ModelError.NIGORI", 0);
}

}  // namespace
