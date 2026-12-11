// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <ostream>
#include <string_view>

#include "base/base64.h"
#include "base/memory/raw_ptr.h"
#include "build/build_config.h"
#include "chrome/browser/sync/test/integration/bookmarks_helper.h"
#include "chrome/browser/sync/test/integration/encryption_helper.h"
#include "chrome/browser/sync/test/integration/fake_server_match_status_checker.h"
#include "chrome/browser/sync/test/integration/passwords_helper.h"
#include "chrome/browser/sync/test/integration/sync_engine_stopped_checker.h"
#include "chrome/browser/sync/test/integration/sync_service_impl_harness.h"
#include "chrome/browser/sync/test/integration/sync_test.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/browser_sync/browser_sync_switches.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/sync/base/data_type.h"
#include "components/sync/base/passphrase_enums.h"
#include "components/sync/model/crypto/key_derivation_params.h"
#include "components/sync/model/crypto/nigori.h"
#include "components/sync/nigori/cryptographer_impl.h"
#include "components/sync/protocol/nigori_specifics.pb.h"
#include "components/sync/protocol/sync.pb.h"
#include "components/sync/protocol/sync_entity.pb.h"
#include "components/sync/service/sync_service_impl.h"
#include "components/sync/test/fake_server_nigori_helper.h"
#include "components/sync/test/nigori_test_utils.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/test_launcher.h"
#include "net/http/http_status_code.h"
#include "testing/gmock/include/gmock/gmock.h"

namespace {

using bookmarks_helper::AddURL;
using bookmarks_helper::BookmarksTitleChecker;
using bookmarks_helper::CreateBookmarkServerEntity;
using bookmarks_helper::ServerBookmarksEqualityChecker;
using fake_server::FakeServer;
using fake_server::GetServerNigori;
using fake_server::SetNigoriInFakeServer;
using sync_pb::NigoriSpecifics;
using syncer::BuildCustomPassphraseNigoriSpecifics;
using syncer::Cryptographer;
using syncer::DataTypeSet;
using syncer::GetEncryptedBookmarkEntitySpecifics;
using syncer::InitCustomPassphraseCryptographerFromNigori;
using syncer::KeyParamsForTesting;
using syncer::KeystoreKeyParamsForTesting;
using syncer::LoopbackServerEntity;
using syncer::PassphraseType;
using syncer::Pbkdf2PassphraseKeyParamsForTesting;
using syncer::ProtoPassphraseInt32ToEnum;
using syncer::ScryptPassphraseKeyParamsForTesting;
using syncer::SyncEngineStoppedChecker;
using testing::ElementsAre;

// Intercepts all bookmark entity names as committed to the FakeServer.
class CommittedBookmarkEntityNameObserver : public FakeServer::Observer {
 public:
  explicit CommittedBookmarkEntityNameObserver(FakeServer* fake_server)
      : fake_server_(fake_server) {
    fake_server->AddObserver(this);
  }

  ~CommittedBookmarkEntityNameObserver() override {
    fake_server_->RemoveObserver(this);
  }

  void OnCommit(std::string_view committer_cache_guid,
                DataTypeSet committed_data_types) override {
    sync_pb::ClientToServerMessage message;
    fake_server_->GetLastCommitMessage(&message);
    for (const sync_pb::SyncEntity& entity : message.commit().entries()) {
      if (syncer::GetDataTypeFromSpecifics(entity.specifics()) ==
          syncer::BOOKMARKS) {
        committed_names_.insert(entity.name());
      }
    }
  }

  const std::set<std::string> GetCommittedEntityNames() const {
    return committed_names_;
  }

 private:
  const raw_ptr<FakeServer> fake_server_;
  std::set<std::string> committed_names_;
};

// These tests use a gray-box testing approach to verify that the data committed
// to the server is encrypted properly, and that properly-encrypted data from
// the server is successfully decrypted by the client. They also verify that the
// key derivation methods are set, read and handled properly. They do not,
// however, directly ensure that two clients syncing through the same account
// will be able to access each others' data in the presence of a custom
// passphrase. For this, a separate two-client test is used.
class SingleClientCustomPassphraseSyncTest
    : public SyncTest,
      public testing::WithParamInterface<SyncTest::SetupSyncMode> {
 public:
  SingleClientCustomPassphraseSyncTest() : SyncTest(SINGLE_CLIENT) {
    if (GetSetupSyncMode() == SetupSyncMode::kSyncTransportOnly) {
      scoped_feature_list_.InitAndEnableFeature(
          switches::kSyncEnableBookmarksInTransportMode);
    }
  }

  SingleClientCustomPassphraseSyncTest(
      const SingleClientCustomPassphraseSyncTest&) = delete;
  SingleClientCustomPassphraseSyncTest& operator=(
      const SingleClientCustomPassphraseSyncTest&) = delete;

  ~SingleClientCustomPassphraseSyncTest() override = default;

  SyncTest::SetupSyncMode GetSetupSyncMode() const override {
    return GetParam();
  }

  // Waits until the given set of bookmarks appears on the server, encrypted
  // according to the server-side Nigori and with the given passphrase.
  bool WaitForEncryptedServerBookmarks(
      const std::vector<ServerBookmarksEqualityChecker::ExpectedBookmark>&
          expected_bookmarks,
      const std::string& passphrase) {
    std::unique_ptr<Cryptographer> cryptographer =
        CreateCryptographerFromServerNigori(passphrase);
    return ServerBookmarksEqualityChecker(GetFakeServer(), expected_bookmarks,
                                          cryptographer.get())
        .Wait();
  }

  bool WaitForUnencryptedServerBookmarks(
      const std::vector<ServerBookmarksEqualityChecker::ExpectedBookmark>&
          expected_bookmarks) {
    return ServerBookmarksEqualityChecker(GetFakeServer(), expected_bookmarks,
                                          /*cryptographer=*/nullptr)
        .Wait();
  }

  bool WaitForNigori(PassphraseType expected_passphrase_type) {
    return ServerPassphraseTypeChecker(GetFakeServer(),
                                       expected_passphrase_type)
        .Wait();
  }

  bool WaitForPassphraseRequired() {
    return PassphraseRequiredChecker(GetSyncService()).Wait();
  }

  bool WaitForPassphraseAccepted() {
    return PassphraseAcceptedChecker(GetSyncService()).Wait();
  }

  bool WaitForClientBookmarkWithTitle(const std::u16string title) {
    return BookmarksTitleChecker(/*profile_index=*/0, title,
                                 /*expected_count=*/1)
        .Wait();
  }

  syncer::SyncServiceImpl* GetSyncService() {
    return SyncTest::GetSyncService(0);
  }

  // When the cryptographer is initialized with a passphrase, it uses the key
  // derivation method and other parameters from the server-side Nigori. Thus,
  // checking that the server-side Nigori contains the desired key derivation
  // method and checking that the server-side encrypted bookmarks can be
  // decrypted using a cryptographer initialized with this function is
  // sufficient to determine that a given key derivation method is being
  // correctly used for encryption.
  std::unique_ptr<Cryptographer> CreateCryptographerFromServerNigori(
      const std::string& passphrase) {
    NigoriSpecifics nigori;
    EXPECT_TRUE(GetServerNigori(GetFakeServer(), &nigori));
    EXPECT_EQ(ProtoPassphraseInt32ToEnum(nigori.passphrase_type()),
              PassphraseType::kCustomPassphrase);
    return InitCustomPassphraseCryptographerFromNigori(nigori, passphrase);
  }

  void InjectEncryptedServerBookmark(const std::u16string& title,
                                     const GURL& url,
                                     const KeyParamsForTesting& key_params) {
    std::unique_ptr<LoopbackServerEntity> server_entity =
        CreateBookmarkServerEntity(title, url);
    server_entity->SetSpecifics(GetEncryptedBookmarkEntitySpecifics(
        server_entity->GetSpecifics().bookmark(), key_params));
    GetFakeServer()->InjectEntity(std::move(server_entity));
  }

  password_manager::PasswordForm::Store GetPasswordsStoreType() const {
    switch (GetSetupSyncMode()) {
      case SetupSyncMode::kSyncTransportOnly:
        return password_manager::PasswordForm::Store::kAccountStore;
      case SetupSyncMode::kSyncTheFeature:
        return password_manager::PasswordForm::Store::kProfileStore;
    }
  }

  const bookmarks::BookmarkNode* GetLocalBookmarkBarNode() {
    bookmarks::BookmarkModel* model = bookmarks_helper::GetBookmarkModel(0);
    return model->bookmark_bar_node();
  }

  bookmarks_helper::StoreType GetBookmarksStoreType() {
    return GetSetupSyncMode() == SyncTest::SetupSyncMode::kSyncTransportOnly
               ? bookmarks_helper::StoreType::kAccountStore
               : bookmarks_helper::StoreType::kLocalOrSyncableStore;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(,
                         SingleClientCustomPassphraseSyncTest,
                         GetSyncTestModes(),
                         testing::PrintToStringParamName());

IN_PROC_BROWSER_TEST_P(SingleClientCustomPassphraseSyncTest,
                       ShouldSetNewPassphraseAndCommitEncryptedData) {
  const std::u16string title1 = u"Hello world";
  const std::u16string title2 = u"Bookmark #2";
  const GURL page_url1("https://google.com/");
  const GURL page_url2("https://example.com/");

  ASSERT_TRUE(SetupSync());
  GetSyncService()->GetUserSettings()->SetEncryptionPassphrase("hunter2");

  ASSERT_TRUE(
      AddURL(/*profile=*/0, title1, page_url1, GetBookmarksStoreType()));
  ASSERT_TRUE(
      AddURL(/*profile=*/0, title2, page_url2, GetBookmarksStoreType()));

  ASSERT_TRUE(WaitForNigori(PassphraseType::kCustomPassphrase));
  NigoriSpecifics nigori;
  EXPECT_TRUE(GetServerNigori(GetFakeServer(), &nigori));
  EXPECT_EQ(nigori.custom_passphrase_key_derivation_method(),
            sync_pb::NigoriSpecifics::SCRYPT_8192_8_11);

  EXPECT_TRUE(WaitForEncryptedServerBookmarks(
      {{title1, page_url1}, {title2, page_url2}},
      /*passphrase=*/"hunter2"));
}

IN_PROC_BROWSER_TEST_P(SingleClientCustomPassphraseSyncTest,
                       ShouldDecryptPbkdf2KeyEncryptedData) {
  const KeyParamsForTesting kKeyParams =
      Pbkdf2PassphraseKeyParamsForTesting("hunter2");
  InjectEncryptedServerBookmark(u"PBKDF2-encrypted bookmark",
                                GURL("http://example.com/doesnt-matter"),
                                kKeyParams);
  SetNigoriInFakeServer(BuildCustomPassphraseNigoriSpecifics(kKeyParams),
                        GetFakeServer());
  ASSERT_TRUE(SetupSync(WAIT_FOR_SYNC_SETUP_TO_COMPLETE));
  EXPECT_TRUE(GetSyncService()->GetUserSettings()->SetDecryptionPassphrase(
      kKeyParams.password));
  EXPECT_TRUE(WaitForPassphraseAccepted());

  EXPECT_TRUE(WaitForClientBookmarkWithTitle(u"PBKDF2-encrypted bookmark"));
}

IN_PROC_BROWSER_TEST_P(SingleClientCustomPassphraseSyncTest,
                       ShouldEncryptDataWithPbkdf2Key) {
  const KeyParamsForTesting kKeyParams =
      Pbkdf2PassphraseKeyParamsForTesting("hunter2");
  SetNigoriInFakeServer(BuildCustomPassphraseNigoriSpecifics(kKeyParams),
                        GetFakeServer());
  ASSERT_TRUE(SetupSync(WAIT_FOR_SYNC_SETUP_TO_COMPLETE));
  EXPECT_TRUE(GetSyncService()->GetUserSettings()->SetDecryptionPassphrase(
      kKeyParams.password));
  EXPECT_TRUE(WaitForPassphraseAccepted());
  ASSERT_TRUE(GetClient(0)->AwaitSyncTransportActive());

  const std::u16string kTitle = u"Should be encrypted";
  const GURL kURL("https://google.com/encrypted");
  ASSERT_TRUE(AddURL(/*profile=*/0, kTitle, kURL, GetBookmarksStoreType()));

  EXPECT_TRUE(WaitForEncryptedServerBookmarks({{kTitle, kURL}},
                                              /*passphrase=*/"hunter2"));
}

IN_PROC_BROWSER_TEST_P(SingleClientCustomPassphraseSyncTest,
                       ShouldDecryptScryptKeyEncryptedData) {
  const KeyParamsForTesting kKeyParams =
      ScryptPassphraseKeyParamsForTesting("hunter2");
  InjectEncryptedServerBookmark(u"scypt-encrypted bookmark",
                                GURL("http://example.com/doesnt-matter"),
                                kKeyParams);
  SetNigoriInFakeServer(BuildCustomPassphraseNigoriSpecifics(kKeyParams),
                        GetFakeServer());

  ASSERT_TRUE(SetupSync(WAIT_FOR_SYNC_SETUP_TO_COMPLETE));
  EXPECT_TRUE(GetSyncService()->GetUserSettings()->SetDecryptionPassphrase(
      kKeyParams.password));
  EXPECT_TRUE(WaitForPassphraseAccepted());

  EXPECT_TRUE(WaitForClientBookmarkWithTitle(u"scypt-encrypted bookmark"));
}

IN_PROC_BROWSER_TEST_P(SingleClientCustomPassphraseSyncTest,
                       ShouldEncryptDataWithScryptKey) {
  const KeyParamsForTesting kKeyParams =
      ScryptPassphraseKeyParamsForTesting("hunter2");
  SetNigoriInFakeServer(BuildCustomPassphraseNigoriSpecifics(kKeyParams),
                        GetFakeServer());
  ASSERT_TRUE(SetupSync(WAIT_FOR_SYNC_SETUP_TO_COMPLETE));
  EXPECT_TRUE(GetSyncService()->GetUserSettings()->SetDecryptionPassphrase(
      kKeyParams.password));
  EXPECT_TRUE(WaitForPassphraseAccepted());
  ASSERT_TRUE(GetClient(0)->AwaitSyncTransportActive());

  const std::u16string kTitle = u"Should be encrypted";
  const GURL kURL("https://google.com/encrypted");
  ASSERT_TRUE(AddURL(/*profile=*/0, kTitle, kURL, GetBookmarksStoreType()));

  EXPECT_TRUE(WaitForEncryptedServerBookmarks({{kTitle, kURL}},
                                              /*passphrase=*/"hunter2"));
}

IN_PROC_BROWSER_TEST_P(SingleClientCustomPassphraseSyncTest,
                       DoesNotLeakUnencryptedData) {
  const std::u16string title = u"Should be encrypted";
  const GURL page_url("https://google.com/encrypted");

  ASSERT_TRUE(SetupClients());

  // Create a local bookmark before setting up sync.
  CommittedBookmarkEntityNameObserver observer(GetFakeServer());
  ASSERT_TRUE(
      AddURL(/*profile=*/0, GetLocalBookmarkBarNode(), 0, title, page_url));

  if (GetSetupSyncMode() == SetupSyncMode::kSyncTheFeature) {
    // Mimic custom passphrase being set during initial sync setup.
    ASSERT_TRUE(GetClient(0)->SetupSyncWithCustomSettings(
        /*user_settings_callback=*/base::BindOnce(
            [](syncer::SyncUserSettings* user_settings) {
              user_settings->SetEncryptionPassphrase("hunter2");
#if !BUILDFLAG(IS_CHROMEOS)
              user_settings->SetInitialSyncFeatureSetupComplete();
#endif  // !BUILDFLAG(IS_CHROMEOS)
            })));
  } else {
    ASSERT_TRUE(SignIn());
    GetSyncService()->GetUserSettings()->SetEncryptionPassphrase("hunter2");
  }

  ASSERT_TRUE(WaitForNigori(PassphraseType::kCustomPassphrase));

  if (GetSetupSyncMode() == SetupSyncMode::kSyncTransportOnly) {
    GetSyncService()->TriggerLocalDataMigration({syncer::BOOKMARKS});
  }
  // Ensure that only encrypted bookmarks were committed and that they are
  // encrypted using custom passprhase.
  EXPECT_TRUE(WaitForEncryptedServerBookmarks({{title, page_url}},
                                              /*passphrase=*/"hunter2"));
  EXPECT_THAT(observer.GetCommittedEntityNames(), ElementsAre("encrypted"));
}

IN_PROC_BROWSER_TEST_P(SingleClientCustomPassphraseSyncTest,
                       ReencryptsDataWhenPassphraseIsSet) {
  const std::u16string title = u"Re-encryption is great";
  const GURL page_url("https://google.com/re-encrypted");
  ASSERT_TRUE(SetupSync());
  ASSERT_TRUE(WaitForNigori(PassphraseType::kKeystorePassphrase));
  ASSERT_TRUE(AddURL(/*profile=*/0, title, page_url, GetBookmarksStoreType()));
  const std::vector<ServerBookmarksEqualityChecker::ExpectedBookmark> expected =
      {{title, page_url}};
  ASSERT_TRUE(WaitForUnencryptedServerBookmarks(expected));

  GetSyncService()->GetUserSettings()->SetEncryptionPassphrase("hunter2");
  ASSERT_TRUE(WaitForNigori(PassphraseType::kCustomPassphrase));

  // If WaitForEncryptedServerBookmarks() succeeds, that means that a
  // cryptographer initialized with only the key params was able to decrypt the
  // data, so the data must be encrypted using a passphrase-derived key (and not
  // e.g. the previous keystore key which was stored in the Nigori keybag),
  // because that cryptographer has never seen the server-side Nigori.
  EXPECT_TRUE(
      WaitForEncryptedServerBookmarks(expected, /*passphrase=*/"hunter2"));
}

// Tests that on receiving CLIENT_DATA_OBSOLETE passphrase is silently restored,
// e.g. user input is not needed.
IN_PROC_BROWSER_TEST_P(
    SingleClientCustomPassphraseSyncTest,
    ShouldRestorePassphraseOnClientDataObsoleteResponseWhenPassphraseSetByDecryption) {
  // Set up sync with custom passphrase.
  ASSERT_TRUE(SetupSync());
  const KeyParamsForTesting kKeyParams =
      ScryptPassphraseKeyParamsForTesting("hunter2");
  SetNigoriInFakeServer(BuildCustomPassphraseNigoriSpecifics(
                            kKeyParams,
                            /*old_key_params=*/KeystoreKeyParamsForTesting(
                                GetFakeServer()->GetKeystoreKeys().back())),
                        GetFakeServer());
  ASSERT_TRUE(WaitForPassphraseRequired());
  ASSERT_TRUE(GetSyncService()->GetUserSettings()->SetDecryptionPassphrase(
      kKeyParams.password));
  ASSERT_TRUE(WaitForPassphraseAccepted());

  // Mimic going through CLIENT_DATA_OBSOLETE state.
  GetFakeServer()->TriggerError(sync_pb::SyncEnums::CLIENT_DATA_OBSOLETE);
  // Trigger sync by making one more change.
  ASSERT_TRUE(AddURL(/*profile=*/0, /*title=*/u"title1",
                     GURL("https://www.google.com"), GetBookmarksStoreType()));
  ASSERT_TRUE(SyncEngineStoppedChecker(GetSyncService()).Wait());
  GetFakeServer()->TriggerError(sync_pb::SyncEnums::SUCCESS);
  ASSERT_TRUE(GetClient(0)->AwaitEngineInitialization());

  // Make sure the client is still able to decrypt the data.
  EXPECT_TRUE(WaitForPassphraseAccepted());
  const std::u16string kEncryptedBookmarkTitle = u"title2";
  InjectEncryptedServerBookmark(kEncryptedBookmarkTitle,
                                GURL("https://www.google.com"), kKeyParams);
  EXPECT_TRUE(WaitForClientBookmarkWithTitle(kEncryptedBookmarkTitle));
}

// Similar to the above, but passphrase is obtained by
// SetEncryptionPassphrase(). Regression test for crbug.com/40822722.
IN_PROC_BROWSER_TEST_P(
    SingleClientCustomPassphraseSyncTest,
    ShouldRestorePassphraseOnClientDataObsoleteResponseWhenPassphraseSetByEncryption) {
  // Set up sync with custom passphrase.
  ASSERT_TRUE(SetupSync());
  const std::string kPassphrase = "hunter2";
  // Mimic user just enabled custom passphrase.
  GetSyncService()->GetUserSettings()->SetEncryptionPassphrase(kPassphrase);
  ASSERT_TRUE(WaitForNigori(PassphraseType::kCustomPassphrase));

  // Mimic going through CLIENT_DATA_OBSOLETE state.
  GetFakeServer()->TriggerError(sync_pb::SyncEnums::CLIENT_DATA_OBSOLETE);
  // Trigger sync by making one more change.
  ASSERT_TRUE(AddURL(/*profile=*/0, /*title=*/u"title1",
                     GURL("https://www.google.com"), GetBookmarksStoreType()));
  ASSERT_TRUE(SyncEngineStoppedChecker(GetSyncService()).Wait());
  GetFakeServer()->TriggerError(sync_pb::SyncEnums::SUCCESS);
  ASSERT_TRUE(GetClient(0)->AwaitEngineInitialization());

  // Make sure the client is still able to decrypt the data.
  EXPECT_TRUE(WaitForPassphraseAccepted());
  const std::u16string kEncryptedBookmarkTitle = u"title2";

  NigoriSpecifics nigori;
  EXPECT_TRUE(GetServerNigori(GetFakeServer(), &nigori));
  const KeyParamsForTesting key_params{
      syncer::InitCustomPassphraseKeyDerivationParamsFromNigori(nigori),
      kPassphrase};

  InjectEncryptedServerBookmark(kEncryptedBookmarkTitle,
                                GURL("https://www.google.com"), key_params);
  EXPECT_TRUE(WaitForClientBookmarkWithTitle(kEncryptedBookmarkTitle));
}

// Intercepts the first commit request carrying a `CUSTOM_PASSPHRASE` NIGORI
// entity and injects an HTTP 500 error. Leaves the error active until the
// caller explicitly clears it on `FakeServer`.
class NigoriCommitFailureInjectorChecker
    : public fake_server::FakeServerMatchStatusChecker {
 public:
  explicit NigoriCommitFailureInjectorChecker(FakeServer* fake_server)
      : fake_server::FakeServerMatchStatusChecker(fake_server) {}

  ~NigoriCommitFailureInjectorChecker() override = default;

  void OnWillCommit() override {
    sync_pb::ClientToServerMessage message;
    fake_server()->GetLastCommitMessage(&message);
    for (const sync_pb::SyncEntity& entity : message.commit().entries()) {
      if (syncer::GetDataTypeFromSpecifics(entity.specifics()) ==
              syncer::NIGORI &&
          entity.specifics().nigori().passphrase_type() ==
              NigoriSpecifics::CUSTOM_PASSPHRASE) {
        ++custom_passphrase_nigori_commit_attempts_;
        if (!failure_injected_) {
          failure_injected_ = true;
          fake_server()->SetHttpError(net::HTTP_INTERNAL_SERVER_ERROR);
          CheckExitCondition();
        }
        return;
      }
    }
  }

  bool IsExitConditionSatisfied(std::ostream* os) override {
    *os << "Waiting for first CUSTOM_PASSPHRASE NIGORI commit failure.";
    return failure_injected_;
  }

  int custom_passphrase_nigori_commit_attempts() const {
    return custom_passphrase_nigori_commit_attempts_;
  }

 private:
  bool failure_injected_ = false;
  int custom_passphrase_nigori_commit_attempts_ = 0;
};

IN_PROC_BROWSER_TEST_P(
    SingleClientCustomPassphraseSyncTest,
    ShouldNotCommitUnencryptedDataAfterTransientNigoriCommitFailure) {
  const std::u16string kTitle = u"Sample Bookmark";
  const GURL kUrl("https://example.com/page");

  ASSERT_TRUE(SetupSync());
  ASSERT_TRUE(WaitForNigori(PassphraseType::kKeystorePassphrase));

  // Observe all bookmark commits sent to the server to catch any unencrypted
  // upload before the custom passphrase takes effect.
  CommittedBookmarkEntityNameObserver bookmark_observer(GetFakeServer());
  NigoriCommitFailureInjectorChecker failure_injector(GetFakeServer());

  // Set a custom passphrase and wait for its first NIGORI commit to hit HTTP
  // 500.
  GetSyncService()->GetUserSettings()->SetEncryptionPassphrase("hunter2");
  ASSERT_TRUE(failure_injector.Wait());

  // Add a bookmark while HTTP 500 is still active so NIGORI cannot recover
  // before the bookmark exists locally.
  ASSERT_TRUE(AddURL(/*profile=*/0, kTitle, kUrl, GetBookmarksStoreType()));

  // Clear the transient HTTP error and verify NIGORI retries first and the
  // bookmark is only ever committed encrypted.
  GetFakeServer()->ClearHttpError();
  ASSERT_TRUE(WaitForNigori(PassphraseType::kCustomPassphrase));
  // Expect at least 2 attempts (the failed attempt plus the successful retry);
  // additional retries can occur while HTTP 500 is still active before
  // `ClearHttpError()` runs.
  EXPECT_GE(failure_injector.custom_passphrase_nigori_commit_attempts(), 2);
  EXPECT_TRUE(WaitForEncryptedServerBookmarks({{kTitle, kUrl}},
                                              /*passphrase=*/"hunter2"));
  EXPECT_THAT(bookmark_observer.GetCommittedEntityNames(),
              ElementsAre("encrypted"));
}

IN_PROC_BROWSER_TEST_P(
    SingleClientCustomPassphraseSyncTest,
    ShouldNotApplyBootstrapTokenToKeystoreNigoriOnClientDataObsoleteResponse) {
  // Set up sync with custom passphrase so the bootstrap token is persisted.
  ASSERT_TRUE(SetupSync());
  const KeyParamsForTesting kCustomKeyParams =
      ScryptPassphraseKeyParamsForTesting("hunter2");
  SetNigoriInFakeServer(BuildCustomPassphraseNigoriSpecifics(
                            kCustomKeyParams,
                            /*old_key_params=*/KeystoreKeyParamsForTesting(
                                GetFakeServer()->GetKeystoreKeys().back())),
                        GetFakeServer());
  ASSERT_TRUE(WaitForPassphraseRequired());
  ASSERT_TRUE(GetSyncService()->GetUserSettings()->SetDecryptionPassphrase(
      kCustomKeyParams.password));
  ASSERT_TRUE(WaitForPassphraseAccepted());

  // Trigger CLIENT_DATA_OBSOLETE to wipe local Nigori state while keeping the
  // cached custom passphrase bootstrap token.
  GetFakeServer()->TriggerError(sync_pb::SyncEnums::CLIENT_DATA_OBSOLETE);
  ASSERT_TRUE(AddURL(/*profile=*/0, /*title=*/u"title1",
                     GURL("https://www.google.com"), GetBookmarksStoreType()));
  ASSERT_TRUE(SyncEngineStoppedChecker(GetSyncService()).Wait());

  // Serve a relabelled KEYSTORE_PASSPHRASE Nigori whose keybag is encrypted
  // with `kCustomKeyParams` and whose `keystore_decryptor_token` is not
  // decryptable with the server keystore key.
  const KeyParamsForTesting kOtherKeystoreKeyParams =
      KeystoreKeyParamsForTesting({1, 2, 3, 4});
  SetNigoriInFakeServer(syncer::BuildKeystoreNigoriSpecifics(
                            /*keybag_keys_params=*/{kCustomKeyParams},
                            /*keystore_decryptor_params=*/kCustomKeyParams,
                            /*keystore_key_params=*/kOtherKeystoreKeyParams),
                        GetFakeServer());

  GetFakeServer()->TriggerError(sync_pb::SyncEnums::SUCCESS);
  ASSERT_TRUE(GetClient(0)->AwaitEngineInitialization());

  // The cached custom passphrase bootstrap token must not be applied to a
  // KEYSTORE_PASSPHRASE Nigori.
  EXPECT_TRUE(KeystoreKeysRequiredChecker(GetSyncService()).Wait());
  EXPECT_FALSE(GetSyncService()->GetUserSettings()->IsPassphraseRequired());
  EXPECT_FALSE(GetSyncService()->GetActiveDataTypes().Has(syncer::PASSWORDS));
}

IN_PROC_BROWSER_TEST_P(
    SingleClientCustomPassphraseSyncTest,
    ShouldNotApplyBootstrapTokenToImplicitPassphraseNigoriOnClientDataObsoleteResponse) {
  // Set up sync with a scrypt custom passphrase so the bootstrap token is
  // persisted.
  ASSERT_TRUE(SetupSync());
  const KeyParamsForTesting kCustomKeyParams =
      ScryptPassphraseKeyParamsForTesting("hunter2");
  SetNigoriInFakeServer(BuildCustomPassphraseNigoriSpecifics(
                            kCustomKeyParams,
                            /*old_key_params=*/KeystoreKeyParamsForTesting(
                                GetFakeServer()->GetKeystoreKeys().back())),
                        GetFakeServer());
  ASSERT_TRUE(WaitForPassphraseRequired());
  ASSERT_TRUE(GetSyncService()->GetUserSettings()->SetDecryptionPassphrase(
      kCustomKeyParams.password));
  ASSERT_TRUE(WaitForPassphraseAccepted());

  // Trigger CLIENT_DATA_OBSOLETE to wipe local Nigori state while keeping the
  // cached custom passphrase bootstrap token.
  GetFakeServer()->TriggerError(sync_pb::SyncEnums::CLIENT_DATA_OBSOLETE);
  ASSERT_TRUE(AddURL(/*profile=*/0, /*title=*/u"title1",
                     GURL("https://www.google.com"), GetBookmarksStoreType()));
  ASSERT_TRUE(SyncEngineStoppedChecker(GetSyncService()).Wait());

  // Serve a relabelled IMPLICIT_PASSPHRASE Nigori carrying the custom
  // passphrase keybag.
  std::unique_ptr<syncer::CryptographerImpl> custom_cryptographer =
      syncer::CryptographerImpl::FromSingleKeyForTesting(
          kCustomKeyParams.password, kCustomKeyParams.derivation_params);
  NigoriSpecifics implicit_nigori;
  *implicit_nigori.mutable_encryption_keybag() =
      custom_cryptographer->ExportEncryptedKeyBag();
  SetNigoriInFakeServer(implicit_nigori, GetFakeServer());

  GetFakeServer()->TriggerError(sync_pb::SyncEnums::SUCCESS);
  ASSERT_TRUE(GetClient(0)->AwaitEngineInitialization());

  // The cached custom passphrase bootstrap token must not be auto-applied to
  // an IMPLICIT_PASSPHRASE Nigori.
  EXPECT_TRUE(WaitForPassphraseRequired());
  EXPECT_EQ(GetSyncService()->GetPassphraseType(),
            PassphraseType::kImplicitPassphrase);
  EXPECT_FALSE(GetSyncService()->GetActiveDataTypes().Has(syncer::PASSWORDS));
}

}  // namespace
