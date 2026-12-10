// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/sync/password_sync_bridge.h"

#include <map>
#include <memory>
#include <random>
#include <string>
#include <utility>

#include "base/feature_list.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/browser/sync/password_proto_utils.h"
#include "components/password_manager/core/browser/sync/password_store_sync.h"
#include "components/password_manager/core/common/password_manager_features.h"
#include "components/sync/base/client_tag_hash.h"
#include "components/sync/model/data_batch.h"
#include "components/sync/model/entity_change.h"
#include "components/sync/model/in_memory_metadata_change_list.h"
#include "components/sync/model/metadata_batch.h"
#include "components/sync/model/sync_metadata_store_change_list.h"
#include "components/sync/protocol/data_type_state.pb.h"
#include "components/sync/protocol/entity_data.h"
#include "components/sync/protocol/entity_metadata.pb.h"
#include "components/sync/protocol/entity_specifics.pb.h"
#include "components/sync/protocol/password_specifics.pb.h"
#include "components/sync/test/mock_data_type_local_change_processor.h"
#include "components/sync/test/test_matchers.h"
#include "sql/transaction.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace password_manager {

namespace {

using testing::_;
using testing::AllOf;
using testing::Eq;
using testing::Invoke;
using testing::NotNull;
using testing::Optional;
using testing::Return;
using testing::ReturnRef;
using testing::UnorderedElementsAre;

constexpr char kSignonRealm1[] = "abc";
constexpr char kSignonRealm2[] = "def";
constexpr char kSignonRealm3[] = "xyz";
constexpr time_t kIssuesCreationTime = 10;

// |*arg| must be of type EntityData.
MATCHER_P(EntityDataHasSignonRealm, expected_signon_realm, "") {
  return arg->specifics.password()
             .client_only_encrypted_data()
             .signon_realm() == expected_signon_realm;
}

bool PasswordIssuesHasExpectedInsecureTypes(
    const sync_pb::PasswordIssues& issues,
    const std::vector<InsecureType>& expected_types) {
  return std::ranges::all_of(expected_types, [&issues](auto type) {
    switch (type) {
      case InsecureType::kLeaked:
        return issues.has_leaked_password_issue();
      case InsecureType::kPhished:
        return issues.has_phished_password_issue();
      case InsecureType::kWeak:
        return issues.has_weak_password_issue();
      case InsecureType::kReused:
        return issues.has_reused_password_issue();
    }
  });
}

MATCHER_P(EntityDataHasSecurityIssueTypes, expected_issue_types, "") {
  const auto& password_issues_data =
      arg->specifics.password().client_only_encrypted_data().password_issues();
  return PasswordIssuesHasExpectedInsecureTypes(password_issues_data,
                                                expected_issue_types);
}

// |*arg| must be of type sync_pb::PasswordSpecificsData.
MATCHER_P(CredHasSignonRealm, expected_signon_realm, "") {
  return arg.signon_realm() == expected_signon_realm;
}

// |*arg| must be of type sync_pb::PasswordSpecificsData..
MATCHER_P(CredHasPasswordIssues, expected_issues, "") {
  return StoredCredentialFromSpecifics(arg).password_issues == expected_issues;
}

// |*arg| must be of type PasswordStoreChange.
MATCHER_P(ChangeHasPrimaryKey, expected_primary_key, "") {
  return arg.credential().primary_key.value().value() == expected_primary_key;
}

// |*arg| must be of type SyncMetadataStoreChangeList.
MATCHER_P(IsSyncMetadataStoreChangeListWithStore, expected_metadata_store, "") {
  return static_cast<const syncer::SyncMetadataStoreChangeList*>(arg)
             ->GetMetadataStoreForTesting() == expected_metadata_store;
}

sync_pb::PasswordIssues CreatePasswordIssues(
    const std::vector<InsecureType>& issue_types) {
  sync_pb::PasswordIssues remote_issues;
  for (auto type : issue_types) {
    sync_pb::PasswordIssues_PasswordIssue remote_issue;
    remote_issue.set_date_first_detection_windows_epoch_micros(
        base::Time::FromTimeT(kIssuesCreationTime)
            .ToDeltaSinceWindowsEpoch()
            .InMicroseconds());
    remote_issue.set_is_muted(false);
    switch (type) {
      case InsecureType::kLeaked:
        *remote_issues.mutable_leaked_password_issue() = remote_issue;
        break;
      case InsecureType::kPhished:
        *remote_issues.mutable_phished_password_issue() = remote_issue;
        break;
      case InsecureType::kWeak:
        *remote_issues.mutable_weak_password_issue() = remote_issue;
        break;
      case InsecureType::kReused:
        *remote_issues.mutable_reused_password_issue() = remote_issue;
        break;
    }
  }
  return remote_issues;
}

sync_pb::PasswordSpecifics CreateSpecifics(
    const std::string& origin,
    const std::string& username_element,
    const std::string& username_value,
    const std::string& password_element,
    const std::string& signon_realm,
    const std::vector<InsecureType>& issue_types) {
  sync_pb::EntitySpecifics password_specifics;
  sync_pb::PasswordSpecificsData* password_data =
      password_specifics.mutable_password()
          ->mutable_client_only_encrypted_data();
  password_data->set_origin(origin);
  password_data->set_username_element(username_element);
  password_data->set_username_value(username_value);
  password_data->set_password_element(password_element);
  password_data->set_signon_realm(signon_realm);
  if (!issue_types.empty()) {
    *password_data->mutable_password_issues() =
        CreatePasswordIssues(issue_types);
  }
  return password_specifics.password();
}

sync_pb::PasswordSpecifics CreateSpecificsWithSignonRealm(
    const std::string& signon_realm) {
  return CreateSpecifics("http://www.origin.com/", "username_element",
                         "username_value", "password_element", signon_realm,
                         {});
}

sync_pb::PasswordSpecifics CreateSpecificsWithSignonRealmAndIssues(
    const std::string& signon_realm,
    const std::vector<InsecureType>& issue_types) {
  return CreateSpecifics("http://www.origin.com/", "username_element",
                         "username_value", "password_element", signon_realm,
                         issue_types);
}

StoredCredential MakeStoredCredentialWithIssues(
    const std::string& signon_realm,
    int primary_key,
    const std::vector<InsecureType>& issue_types) {
  StoredCredential cred;
  cred.primary_key = FormPrimaryKey(primary_key);
  cred.url = GURL("http://www.origin.com");
  cred.username_element = u"username_element";
  cred.username_value = u"username_value";
  cred.password_element = u"password_element";
  cred.signon_realm = signon_realm;
  for (const auto& issue_type : issue_types) {
    cred.password_issues.insert_or_assign(
        issue_type,
        InsecurityMetadata(base::Time::FromTimeT(kIssuesCreationTime),
                           IsMuted(false), TriggerBackendNotification(false)));
  }
  return cred;
}

StoredCredential MakeStoredCredential(const std::string& signon_realm,
                                      int primary_key = 1) {
  return MakeStoredCredentialWithIssues(signon_realm, primary_key,
                                        /*issue_types=*/{});
}

// A mini database class the supports Add/Update/Remove functionality. It also
// supports an auto increment primary key that starts from 1. It will be used to
// empower the MockPasswordStoreSync be forwarding all database calls to an
// instance of this class.
class FakeDatabase {
 public:
  FakeDatabase() = default;

  FakeDatabase(const FakeDatabase&) = delete;
  FakeDatabase& operator=(const FakeDatabase&) = delete;

  ~FakeDatabase() = default;

  FormRetrievalResult ReadAllCredentials(
      PrimaryKeyToPasswordSpecificsDataMap* map) {
    map->clear();
    for (const auto& [primary_key, cred] : data_) {
      map->emplace(
          primary_key,
          std::make_unique<sync_pb::PasswordSpecificsData>(
              SpecificsDataFromStoredCredential(*cred,
                                                /*base_password_data=*/{})));
    }
    return FormRetrievalResult::kSuccess;
  }

  PasswordStoreChangeList AddCredential(
      const sync_pb::PasswordSpecificsData& specifics,
      AddCredentialError* error) {
    if (error) {
      *error = error_;
    }
    if (error_ == AddCredentialError::kNone) {
      StoredCredential cred = StoredCredentialFromSpecifics(specifics);
      cred.primary_key = FormPrimaryKey(primary_key_);
      StoredCredential cred_copy = CloneStoredCredential(cred);
      data_[FormPrimaryKey(primary_key_++)] =
          std::make_unique<StoredCredential>(std::move(cred));
      return {
          PasswordStoreChange(PasswordStoreChange::ADD, std::move(cred_copy))};
    }
    return PasswordStoreChangeList();
  }

  PasswordStoreChangeList AddLoginWithPrimaryKey(StoredCredential cred) {
    FormPrimaryKey form_primary_key(cred.primary_key.value());
    DCHECK_EQ(0U, data_.count(form_primary_key));
    StoredCredential cred_copy = CloneStoredCredential(cred);
    data_[form_primary_key] =
        std::make_unique<StoredCredential>(std::move(cred));
    return {
        PasswordStoreChange(PasswordStoreChange::ADD, std::move(cred_copy))};
  }

  PasswordStoreChangeList UpdateCredential(
      const sync_pb::PasswordSpecificsData& specifics,
      UpdateCredentialError* error) {
    if (error) {
      *error = UpdateCredentialError::kNone;
    }
    StoredCredential cred = StoredCredentialFromSpecifics(specifics);
    FormPrimaryKey key = GetPrimaryKey(cred);
    cred.primary_key = key;
    DCHECK_NE(-1, key.value());
    bool password_changed = data_[key]->password_value != cred.password_value;
    // Insecure credentials don't change if neither the form nor the db
    // contain any password_issues.
    bool insecure_changed =
        password_changed ||
        !(cred.password_issues.empty() && data_[key]->password_issues.empty());

    StoredCredential cred_copy = CloneStoredCredential(cred);
    data_[key] = std::make_unique<StoredCredential>(std::move(cred));

    return {PasswordStoreChange(PasswordStoreChange::UPDATE,
                                std::move(cred_copy), password_changed,
                                InsecureCredentialsChanged(insecure_changed))};
  }

  PasswordStoreChangeList RemoveCredential(FormPrimaryKey key) {
    DCHECK_NE(0U, data_.count(key));
    StoredCredential cred = CloneStoredCredential(*data_[key]);
    data_.erase(key);
    return {PasswordStoreChange(PasswordStoreChange::REMOVE, std::move(cred))};
  }

  void SetAddLoginError(AddCredentialError error) { error_ = error; }

 private:
  FormPrimaryKey GetPrimaryKey(const StoredCredential& cred) const {
    for (const auto& [primary_key, other_cred] : data_) {
      if (ArePasswordFormUniqueKeysEqual(ToPasswordForm(*other_cred),
                                         ToPasswordForm(cred))) {
        return primary_key;
      }
    }
    return FormPrimaryKey(-1);
  }

  int primary_key_ = 1;
  std::map<FormPrimaryKey, std::unique_ptr<StoredCredential>> data_;
  AddCredentialError error_ = AddCredentialError::kNone;
};

class MockSyncMetadataStore : public PasswordStoreSync::MetadataStore {
 public:
  MOCK_METHOD(std::unique_ptr<syncer::MetadataBatch>,
              GetAllSyncMetadata,
              (syncer::DataType),
              (override));
  MOCK_METHOD(void, DeleteAllSyncMetadata, (syncer::DataType), (override));
  MOCK_METHOD(bool,
              UpdateEntityMetadata,
              (syncer::DataType,
               const std::string&,
               const sync_pb::EntityMetadata&),
              (override));
  MOCK_METHOD(bool,
              ClearEntityMetadata,
              (syncer::DataType, const std::string&),
              (override));
  MOCK_METHOD(bool,
              UpdateDataTypeState,
              (syncer::DataType, const sync_pb::DataTypeState&),
              (override));
  MOCK_METHOD(bool, ClearDataTypeState, (syncer::DataType), (override));
};

class MockPasswordStoreSync : public PasswordStoreSync {
 public:
  MOCK_METHOD(FormRetrievalResult,
              ReadAllCredentials,
              (PrimaryKeyToPasswordSpecificsDataMap*),
              (override));
  MOCK_METHOD(PasswordStoreChangeList,
              RemoveCredentialByPrimaryKeySync,
              (FormPrimaryKey),
              (override));
  MOCK_METHOD(DatabaseCleanupResult,
              DeleteUndecryptableCredentials,
              (),
              (override));
  MOCK_METHOD(PasswordStoreChangeList,
              AddCredentialSync,
              (const sync_pb::PasswordSpecificsData&, AddCredentialError*),
              (override));
  MOCK_METHOD(PasswordStoreChangeList,
              UpdateCredentialSync,
              (const sync_pb::PasswordSpecificsData&, UpdateCredentialError*),
              (override));
  MOCK_METHOD(void,
              NotifyCredentialsChanged,
              (const PasswordStoreChangeList&),
              (override));
  MOCK_METHOD(std::unique_ptr<sql::Transaction>,
              CreateTransaction,
              (),
              (override));
  MOCK_METHOD(PasswordStoreSync::MetadataStore*,
              GetMetadataStore,
              (),
              (override));
  MOCK_METHOD(bool, IsAccountStore, (), (const, override));
  MOCK_METHOD(bool, DeleteAndRecreateDatabaseFile, (), (override));
  MOCK_METHOD(std::optional<bool>,
              WereUndecryptableLoginsDeleted,
              (),
              (const, override));
  MOCK_METHOD(void, ClearWereUndecryptableLoginsDeleted, (), (override));
};

}  // namespace

class PasswordSyncBridgeTest : public testing::Test {
 public:
  explicit PasswordSyncBridgeTest(
      syncer::WipeModelUponSyncDisabledBehavior
          wipe_model_upon_sync_disabled_behavior =
              syncer::WipeModelUponSyncDisabledBehavior::kNever) {
    ON_CALL(mock_password_store_sync_, GetMetadataStore())
        .WillByDefault(testing::Return(&mock_sync_metadata_store_sync_));
    ON_CALL(mock_password_store_sync_, ReadAllCredentials)
        .WillByDefault(Invoke(&fake_db_, &FakeDatabase::ReadAllCredentials));
    ON_CALL(mock_password_store_sync_, AddCredentialSync)
        .WillByDefault(Invoke(&fake_db_, &FakeDatabase::AddCredential));
    ON_CALL(mock_password_store_sync_, UpdateCredentialSync)
        .WillByDefault(Invoke(&fake_db_, &FakeDatabase::UpdateCredential));
    ON_CALL(mock_password_store_sync_, RemoveCredentialByPrimaryKeySync)
        .WillByDefault(Invoke(&fake_db_, &FakeDatabase::RemoveCredential));

    bridge_ = std::make_unique<PasswordSyncBridge>(
        mock_processor_.CreateForwardingProcessor(),
        wipe_model_upon_sync_disabled_behavior);
    bridge_->Init(&mock_password_store_sync_,
                  sync_enabled_or_disabled_cb_.Get());
    bool is_account_store = wipe_model_upon_sync_disabled_behavior ==
                            syncer::WipeModelUponSyncDisabledBehavior::kAlways;
    ON_CALL(mock_password_store_sync_, IsAccountStore())
        .WillByDefault(Return(is_account_store));

    // It's the responsibility of the PasswordStoreSync to inform the bridge
    // about changes in the password store. The bridge notifies the
    // PasswordStoreSync about the new changes even if they are initiated by the
    // bridge itself.
    ON_CALL(mock_password_store_sync_, NotifyCredentialsChanged)
        .WillByDefault([this](const PasswordStoreChangeList& changes) {
          bridge()->ActOnPasswordStoreChanges(FROM_HERE, changes);
        });

    ON_CALL(mock_sync_metadata_store_sync_, GetAllSyncMetadata)
        .WillByDefault(
            []() { return std::make_unique<syncer::MetadataBatch>(); });
    ON_CALL(mock_sync_metadata_store_sync_, UpdateEntityMetadata)
        .WillByDefault(testing::Return(true));
    ON_CALL(mock_sync_metadata_store_sync_, ClearEntityMetadata)
        .WillByDefault(testing::Return(true));
    ON_CALL(mock_sync_metadata_store_sync_, UpdateDataTypeState)
        .WillByDefault(testing::Return(true));
    ON_CALL(mock_sync_metadata_store_sync_, ClearDataTypeState)
        .WillByDefault(testing::Return(true));

    ON_CALL(mock_processor_, GetPossiblyTrimmedRemoteSpecifics)
        .WillByDefault(ReturnRef(sync_pb::EntitySpecifics::default_instance()));
    ON_CALL(mock_processor_, ReportError)
        .WillByDefault([this](const syncer::ModelError& error) {
          ON_CALL(mock_processor_, GetError())
              .WillByDefault(testing::Return(error));
        });
  }

  // Creates an EntityData around a copy of the given specifics.
  syncer::EntityData SpecificsToEntity(
      const sync_pb::PasswordSpecifics& specifics) {
    syncer::EntityData data;
    *data.specifics.mutable_password() = specifics;
    data.client_tag_hash = syncer::ClientTagHash::FromUnhashed(
        syncer::PASSWORDS, bridge()->GetClientTag(data));
    return data;
  }

  std::optional<sync_pb::PasswordSpecifics> GetDataFromBridge(
      const std::string& storage_key) {
    std::unique_ptr<syncer::DataBatch> batch =
        bridge_->GetDataForCommit({storage_key});
    EXPECT_THAT(batch, NotNull());
    if (!batch || !batch->HasNext()) {
      return std::nullopt;
    }
    auto [other_storage_key, entity_data] = batch->Next();
    EXPECT_THAT(other_storage_key, Eq(storage_key));
    EXPECT_FALSE(batch->HasNext());
    return entity_data->specifics.password();
  }

  FakeDatabase* fake_db() { return &fake_db_; }

  PasswordSyncBridge* bridge() { return bridge_.get(); }

  syncer::MockDataTypeLocalChangeProcessor& mock_processor() {
    return mock_processor_;
  }

  MockSyncMetadataStore* mock_sync_metadata_store_sync() {
    return &mock_sync_metadata_store_sync_;
  }

  MockPasswordStoreSync* mock_password_store_sync() {
    return &mock_password_store_sync_;
  }

  base::MockRepeatingClosure* mock_sync_enabled_or_disabled_cb() {
    return &sync_enabled_or_disabled_cb_;
  }

 private:
  FakeDatabase fake_db_;
  testing::NiceMock<syncer::MockDataTypeLocalChangeProcessor> mock_processor_;
  testing::NiceMock<MockSyncMetadataStore> mock_sync_metadata_store_sync_;
  testing::NiceMock<MockPasswordStoreSync> mock_password_store_sync_;
  testing::NiceMock<base::MockRepeatingClosure> sync_enabled_or_disabled_cb_;
  std::unique_ptr<PasswordSyncBridge> bridge_;
};

TEST_F(PasswordSyncBridgeTest, ShouldComputeClientTagHash) {
  syncer::EntityData data;
  *data.specifics.mutable_password() = CreateSpecifics(
      "http://www.origin.com", "username_element", "username_value",
      "password_element", "signon_realm", /*issue_types=*/{});

  EXPECT_THAT(
      bridge()->GetClientTag(data),
      Eq("http%3A//www.origin.com/"
         "|username_element|username_value|password_element|signon_realm"));
}

TEST_F(PasswordSyncBridgeTest, ShouldForwardLocalChangesToTheProcessor) {
  ON_CALL(mock_processor(), IsTrackingMetadata()).WillByDefault(Return(true));

  PasswordStoreChangeList changes;
  changes.emplace_back(PasswordStoreChange::ADD,
                       MakeStoredCredential(kSignonRealm1, 1));
  changes.emplace_back(PasswordStoreChange::UPDATE,
                       MakeStoredCredential(kSignonRealm2, 2));
  changes.emplace_back(PasswordStoreChange::REMOVE,
                       MakeStoredCredential(kSignonRealm3, 3));
  PasswordStoreSync::MetadataStore* store =
      mock_password_store_sync()->GetMetadataStore();
  EXPECT_CALL(mock_processor(),
              Put("1", EntityDataHasSignonRealm(kSignonRealm1),
                  IsSyncMetadataStoreChangeListWithStore(store)));
  EXPECT_CALL(mock_processor(),
              Put("2", EntityDataHasSignonRealm(kSignonRealm2),
                  IsSyncMetadataStoreChangeListWithStore(store)));
  EXPECT_CALL(mock_processor(),
              Delete("3", _, IsSyncMetadataStoreChangeListWithStore(store)));

  bridge()->ActOnPasswordStoreChanges(FROM_HERE, changes);
}

TEST_F(PasswordSyncBridgeTest,
       ShouldNotForwardLocalChangesToTheProcessorIfSyncDisabled) {
  ON_CALL(mock_processor(), IsTrackingMetadata()).WillByDefault(Return(false));

  PasswordStoreChangeList changes;
  changes.emplace_back(PasswordStoreChange::ADD,
                       MakeStoredCredential(kSignonRealm1, 1));
  changes.emplace_back(PasswordStoreChange::UPDATE,
                       MakeStoredCredential(kSignonRealm2, 2));
  changes.emplace_back(PasswordStoreChange::REMOVE,
                       MakeStoredCredential(kSignonRealm3, 3));

  EXPECT_CALL(mock_processor(), Put).Times(0);
  EXPECT_CALL(mock_processor(), Delete).Times(0);

  bridge()->ActOnPasswordStoreChanges(FROM_HERE, changes);
}

TEST_F(PasswordSyncBridgeTest, ShouldApplyEmptySyncChangesWithoutError) {
  std::optional<syncer::ModelError> error =
      bridge()->ApplyIncrementalSyncChanges(
          bridge()->CreateMetadataChangeList(), syncer::EntityChangeList());
  EXPECT_FALSE(error);
}

TEST_F(PasswordSyncBridgeTest, ShouldApplyMetadataWithEmptySyncChanges) {
  const std::string kStorageKey = "1";
  const std::string kServerId = "TestServerId";
  sync_pb::EntityMetadata metadata;
  metadata.set_server_id(kServerId);
  auto metadata_change_list =
      std::make_unique<syncer::InMemoryMetadataChangeList>();
  metadata_change_list->UpdateMetadata(kStorageKey, metadata);

  EXPECT_CALL(*mock_password_store_sync(), NotifyCredentialsChanged).Times(0);

  EXPECT_CALL(*mock_sync_metadata_store_sync(),
              UpdateEntityMetadata(syncer::PASSWORDS, kStorageKey, _));

  std::optional<syncer::ModelError> error =
      bridge()->ApplyIncrementalSyncChanges(std::move(metadata_change_list),
                                            syncer::EntityChangeList());
  EXPECT_FALSE(error);
}

TEST_F(PasswordSyncBridgeTest, ShouldApplyRemoteCreation) {
  ON_CALL(mock_processor(), IsTrackingMetadata()).WillByDefault(Return(true));
  // Since this remote creation is the first entry in the FakeDatabase, it will
  // be assigned a primary key 1.
  const std::string kStorageKey = "1";

  sync_pb::PasswordSpecifics specifics =
      CreateSpecificsWithSignonRealm(kSignonRealm1);

  testing::InSequence in_sequence;
  EXPECT_CALL(*mock_password_store_sync(), CreateTransaction());
  EXPECT_CALL(*mock_password_store_sync(),
              AddCredentialSync(CredHasSignonRealm(kSignonRealm1), _));
  EXPECT_CALL(mock_processor(), UpdateStorageKey(_, kStorageKey, _));
  EXPECT_CALL(
      *mock_password_store_sync(),
      NotifyCredentialsChanged(UnorderedElementsAre(ChangeHasPrimaryKey(1))));

  // Processor shouldn't be notified about remote changes.
  EXPECT_CALL(mock_processor(), Put).Times(0);

  syncer::EntityChangeList entity_change_list;
  entity_change_list.push_back(syncer::EntityChange::CreateAdd(
      /*storage_key=*/"", SpecificsToEntity(specifics)));
  std::optional<syncer::ModelError> error =
      bridge()->ApplyIncrementalSyncChanges(
          bridge()->CreateMetadataChangeList(), std::move(entity_change_list));
  EXPECT_FALSE(error);
}

TEST_F(PasswordSyncBridgeTest,
       ShouldIgnoreAndUntrackRemoteCreationWithInvalidData) {
  ON_CALL(mock_processor(), IsTrackingMetadata()).WillByDefault(Return(true));
  fake_db()->SetAddLoginError(AddCredentialError::kConstraintViolation);

  sync_pb::PasswordSpecifics specifics =
      CreateSpecificsWithSignonRealm(kSignonRealm1);

  EXPECT_CALL(mock_processor(),
              UntrackEntityForClientTagHash(
                  SpecificsToEntity(specifics).client_tag_hash));

  syncer::EntityChangeList entity_change_list;
  entity_change_list.push_back(syncer::EntityChange::CreateAdd(
      /*storage_key=*/"", SpecificsToEntity(specifics)));
  std::optional<syncer::ModelError> error =
      bridge()->ApplyIncrementalSyncChanges(
          bridge()->CreateMetadataChangeList(), std::move(entity_change_list));
  EXPECT_FALSE(error);
}

TEST_F(PasswordSyncBridgeTest, ShouldApplyRemoteUpdate) {
  const int kPrimaryKey = 1000;
  const std::string kStorageKey = "1000";
  // Add the form to the DB.
  fake_db()->AddLoginWithPrimaryKey(
      MakeStoredCredential(kSignonRealm1, kPrimaryKey));

  sync_pb::PasswordSpecifics specifics =
      CreateSpecificsWithSignonRealm(kSignonRealm1);

  testing::InSequence in_sequence;
  base::flat_map<InsecureType, InsecurityMetadata> no_issues;
  EXPECT_CALL(*mock_password_store_sync(), CreateTransaction());
  EXPECT_CALL(*mock_password_store_sync(),
              UpdateCredentialSync(AllOf(CredHasSignonRealm(kSignonRealm1),
                                         CredHasPasswordIssues(no_issues)),
                                   _));
  EXPECT_CALL(*mock_password_store_sync(),
              NotifyCredentialsChanged(
                  UnorderedElementsAre(ChangeHasPrimaryKey(kPrimaryKey))));

  // Processor shouldn't be notified about remote changes.
  EXPECT_CALL(mock_processor(), Put).Times(0);
  EXPECT_CALL(mock_processor(), UpdateStorageKey).Times(0);

  syncer::EntityChangeList entity_change_list;
  entity_change_list.push_back(syncer::EntityChange::CreateUpdate(
      kStorageKey, SpecificsToEntity(specifics)));
  std::optional<syncer::ModelError> error =
      bridge()->ApplyIncrementalSyncChanges(
          bridge()->CreateMetadataChangeList(), std::move(entity_change_list));
  EXPECT_FALSE(error);
}

TEST_F(PasswordSyncBridgeTest, ShouldApplyRemoteDeletion) {
  const int kPrimaryKey = 1000;
  const std::string kStorageKey = "1000";
  // Add the form to the DB.
  fake_db()->AddLoginWithPrimaryKey(
      MakeStoredCredential(kSignonRealm1, kPrimaryKey));

  testing::InSequence in_sequence;
  EXPECT_CALL(*mock_password_store_sync(), CreateTransaction());
  EXPECT_CALL(*mock_password_store_sync(),
              RemoveCredentialByPrimaryKeySync(FormPrimaryKey(kPrimaryKey)));
  EXPECT_CALL(*mock_password_store_sync(),
              NotifyCredentialsChanged(
                  UnorderedElementsAre(ChangeHasPrimaryKey(kPrimaryKey))));

  // Processor shouldn't be notified about remote changes.
  EXPECT_CALL(mock_processor(), Delete).Times(0);

  syncer::EntityChangeList entity_change_list;
  entity_change_list.push_back(
      syncer::EntityChange::CreateDelete(kStorageKey, syncer::EntityData()));
  std::optional<syncer::ModelError> error =
      bridge()->ApplyIncrementalSyncChanges(
          bridge()->CreateMetadataChangeList(), std::move(entity_change_list));
  EXPECT_FALSE(error);
}

TEST_F(PasswordSyncBridgeTest, ShouldGetDataForStorageKey) {
  const int kPrimaryKey1 = 1000;
  const int kPrimaryKey2 = 1001;
  const std::string kPrimaryKeyStr1 = "1000";
  const std::string kPrimaryKeyStr2 = "1001";
  StoredCredential form1 = MakeStoredCredential(kSignonRealm1, kPrimaryKey1);
  StoredCredential form2 = MakeStoredCredential(kSignonRealm2, kPrimaryKey2);

  fake_db()->AddLoginWithPrimaryKey(std::move(form1));
  fake_db()->AddLoginWithPrimaryKey(std::move(form2));

  std::optional<sync_pb::PasswordSpecifics> optional_specifics =
      GetDataFromBridge(/*storage_key=*/kPrimaryKeyStr1);
  ASSERT_TRUE(optional_specifics.has_value());
  EXPECT_EQ(
      kSignonRealm1,
      optional_specifics.value().client_only_encrypted_data().signon_realm());

  optional_specifics = GetDataFromBridge(/*storage_key=*/kPrimaryKeyStr2);
  ASSERT_TRUE(optional_specifics.has_value());
  EXPECT_EQ(kSignonRealm2,
            optional_specifics->client_only_encrypted_data().signon_realm());
}

TEST_F(PasswordSyncBridgeTest, ShouldNotGetDataForNonExistingStorageKey) {
  const std::string kPrimaryKeyStr = "1";

  std::optional<sync_pb::PasswordSpecifics> optional_specifics =
      GetDataFromBridge(/*storage_key=*/kPrimaryKeyStr);
  EXPECT_FALSE(optional_specifics.has_value());
}

TEST_F(PasswordSyncBridgeTest, ShouldMergeSyncRemoteAndLocalPasswords) {
  ON_CALL(mock_processor(), IsTrackingMetadata()).WillByDefault(Return(true));
  // Setup the test to have Form 1 and Form 2 stored locally, and Form 2 and
  // Form 3 coming as remote changes. We will assign primary keys for Form 1 and
  // Form 2. Form 3 will arrive as remote creation, and FakeDatabase will assign
  // it primary key 1.
  const int kPrimaryKey1 = 1000;
  const int kPrimaryKey2 = 1001;
  const int kExpectedPrimaryKey3 = 1;
  const std::string kPrimaryKeyStr1 = "1000";
  const std::string kPrimaryKeyStr2 = "1001";
  const std::string kExpectedPrimaryKeyStr3 = "1";
  StoredCredential form1 = MakeStoredCredential(kSignonRealm1, kPrimaryKey1);
  StoredCredential form2 = MakeStoredCredential(kSignonRealm2, kPrimaryKey2);
  sync_pb::PasswordSpecifics specifics2 =
      CreateSpecificsWithSignonRealm(kSignonRealm2);
  sync_pb::PasswordSpecifics specifics3 =
      CreateSpecificsWithSignonRealm(kSignonRealm3);

  base::Time now = base::Time::Now();
  base::Time yesterday = now - base::Days(1);

  form2.date_created = yesterday;
  specifics2.mutable_client_only_encrypted_data()->set_date_created(
      now.ToDeltaSinceWindowsEpoch().InMicroseconds());

  fake_db()->AddLoginWithPrimaryKey(std::move(form1));
  fake_db()->AddLoginWithPrimaryKey(std::move(form2));

  // Form 1 will be added to the change processor. The local version of Form 2
  // isn't more recent than the remote version, therefore it  will be updated in
  // the password sync store using the remote version. Form 3 will be added to
  // the password store sync.

  // Interactions should happen in this order:
  //           +--> Put(1) ----------------------------------------+
  //           |                                                   |
  //           |--> UpdateStorageKey(2) ---------------------------|
  // Begin() --|                                                   |--> Commit()
  //           |--> UpdateCredentialSync(3) -----------------------|
  //           |                                                   |
  //           +--> AddCredentialSync (4) ---> UpdateStorageKey(4)-+

  testing::Sequence s1, s2, s3, s4;
  EXPECT_CALL(*mock_password_store_sync(), CreateTransaction())
      .InSequence(s1, s2, s3, s4);
  EXPECT_CALL(mock_processor(),
              Put(kPrimaryKeyStr1, EntityDataHasSignonRealm(kSignonRealm1), _))
      .InSequence(s1);

  EXPECT_CALL(mock_processor(), UpdateStorageKey(_, kPrimaryKeyStr2, _))
      .InSequence(s2);

  EXPECT_CALL(*mock_password_store_sync(),
              UpdateCredentialSync(CredHasSignonRealm(kSignonRealm2), _))
      .InSequence(s3);

  EXPECT_CALL(*mock_password_store_sync(),
              AddCredentialSync(CredHasSignonRealm(kSignonRealm3), _))
      .InSequence(s4);
  EXPECT_CALL(mock_processor(), UpdateStorageKey(_, kExpectedPrimaryKeyStr3, _))
      .InSequence(s4);

  EXPECT_CALL(*mock_password_store_sync(),
              NotifyCredentialsChanged(UnorderedElementsAre(
                  ChangeHasPrimaryKey(kPrimaryKey2),
                  ChangeHasPrimaryKey(kExpectedPrimaryKey3))))
      .InSequence(s1, s2, s3, s4);

  // Processor shouldn't be informed about Form 2 or Form 3.
  EXPECT_CALL(mock_processor(), Put(kPrimaryKeyStr2, _, _)).Times(0);
  EXPECT_CALL(mock_processor(), Put(kExpectedPrimaryKeyStr3, _, _)).Times(0);

  syncer::EntityChangeList entity_change_list;
  entity_change_list.push_back(syncer::EntityChange::CreateAdd(
      /*storage_key=*/"", SpecificsToEntity(specifics2)));
  entity_change_list.push_back(syncer::EntityChange::CreateAdd(
      /*storage_key=*/"", SpecificsToEntity(specifics3)));

  std::optional<syncer::ModelError> error = bridge()->MergeFullSyncData(
      bridge()->CreateMetadataChangeList(), std::move(entity_change_list));
  EXPECT_FALSE(error);
}

TEST_F(PasswordSyncBridgeTest,
       ShouldMergeSyncRemoteAndLocalPasswordsChoosingTheMoreRecent) {
  // Setup the test to have Form 1 and Form 2 stored locally and remotely. Local
  // Form 1 is more recent than the remote one. Remote Form 2 is more recent
  // than the local one. We will assign primary keys for Form 1 and Form 2 in
  // the local DB.
  base::Time now = base::Time::Now();
  base::Time yesterday = now - base::Days(1);
  const int kPrimaryKey1 = 1000;
  const int kPrimaryKey2 = 1001;
  const std::string kPrimaryKeyStr1 = "1000";
  const std::string kPrimaryKeyStr2 = "1001";

  // Local form 1 is more recent than the remote.
  StoredCredential form1 = MakeStoredCredential(kSignonRealm1, kPrimaryKey1);
  form1.date_created = now;
  sync_pb::PasswordSpecifics specifics1 =
      CreateSpecificsWithSignonRealm(kSignonRealm1);
  specifics1.mutable_client_only_encrypted_data()->set_date_created(
      yesterday.ToDeltaSinceWindowsEpoch().InMicroseconds());

  // Remote form 2 is more recent than the local.
  StoredCredential form2 = MakeStoredCredential(kSignonRealm2, kPrimaryKey2);
  form2.date_created = yesterday;
  sync_pb::PasswordSpecifics specifics2 =
      CreateSpecificsWithSignonRealm(kSignonRealm2);
  specifics2.mutable_client_only_encrypted_data()->set_date_created(
      now.ToDeltaSinceWindowsEpoch().InMicroseconds());

  fake_db()->AddLoginWithPrimaryKey(std::move(form1));
  fake_db()->AddLoginWithPrimaryKey(std::move(form2));

  // The processor should be informed about the storage keys of both passwords.
  EXPECT_CALL(mock_processor(), UpdateStorageKey(_, kPrimaryKeyStr1, _));
  EXPECT_CALL(mock_processor(), UpdateStorageKey(_, kPrimaryKeyStr2, _));

  // Since local Form 1 is more recent, it will be put() in the processor.
  EXPECT_CALL(mock_processor(),
              Put(kPrimaryKeyStr1, EntityDataHasSignonRealm(kSignonRealm1), _));

  // Since the remote Form 2 is more recent, it will be updated in the password
  // store.
  EXPECT_CALL(*mock_password_store_sync(),
              UpdateCredentialSync(CredHasSignonRealm(kSignonRealm2), _));
  syncer::EntityChangeList entity_change_list;
  entity_change_list.push_back(syncer::EntityChange::CreateAdd(
      /*storage_key=*/"", SpecificsToEntity(specifics1)));
  entity_change_list.push_back(syncer::EntityChange::CreateAdd(
      /*storage_key=*/"", SpecificsToEntity(specifics2)));
  std::optional<syncer::ModelError> error = bridge()->MergeFullSyncData(
      bridge()->CreateMetadataChangeList(), std::move(entity_change_list));
  EXPECT_FALSE(error);
}

// This tests that if reading sync metadata from the store fails,
// metadata should be deleted and Sync starts without error.
TEST_F(
    PasswordSyncBridgeTest,
    ShouldMergeSyncRemoteAndLocalPasswordsWithoutErrorWhenMetadataReadFails) {
  // Simulate a failed GetAllSyncMetadata() by returning a nullptr.
  ON_CALL(*mock_sync_metadata_store_sync(), GetAllSyncMetadata)
      .WillByDefault(testing::ReturnNull());

  EXPECT_CALL(*mock_sync_metadata_store_sync(),
              DeleteAllSyncMetadata(syncer::PASSWORDS));
  EXPECT_CALL(mock_processor(), ModelReadyToSync(MetadataBatchContains(
                                    /*state=*/syncer::HasNotInitialSyncDone(),
                                    /*entities=*/testing::SizeIs(0))));
  auto bridge = std::make_unique<PasswordSyncBridge>(
      mock_processor().CreateForwardingProcessor(),
      syncer::WipeModelUponSyncDisabledBehavior::kNever);
  bridge->Init(mock_password_store_sync(), base::DoNothing());
}

// This tests that if reading logins from the store fails,
// ShouldMergeSync() would return an error without crashing.
TEST_F(PasswordSyncBridgeTest,
       ShouldMergeSyncRemoteAndLocalPasswordsWithErrorWhenStoreReadFails) {
  // Simulate a failed ReadAllCredentials() by returning a kDbError.
  ON_CALL(*mock_password_store_sync(), ReadAllCredentials)
      .WillByDefault(testing::Return(FormRetrievalResult::kDbError));
  std::optional<syncer::ModelError> error =
      bridge()->MergeFullSyncData(bridge()->CreateMetadataChangeList(), {});
  EXPECT_TRUE(error);
}

TEST_F(PasswordSyncBridgeTest, ShouldNotDeleteSyncMetadataWhenDoesNotExist) {
  base::HistogramTester histogram_tester;

  EXPECT_CALL(*mock_sync_metadata_store_sync(),
              GetAllSyncMetadata(syncer::PASSWORDS));
  EXPECT_CALL(*mock_sync_metadata_store_sync(), DeleteAllSyncMetadata).Times(0);

  auto bridge =
      PasswordSyncBridge(mock_processor().CreateForwardingProcessor(),
                         syncer::WipeModelUponSyncDisabledBehavior::kAlways);
  bridge.Init(mock_password_store_sync(), base::DoNothing());

  histogram_tester.ExpectUniqueSample("PasswordManager.SyncMetadataReadError2",
                                      /*kNone*/ 0, 1);
}

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
TEST_F(PasswordSyncBridgeTest,
       ShouldRemoveSyncMetadataWhenSpecificsCacheContainsSupportedFields) {
  base::HistogramTester histogram_tester;

  ON_CALL(*mock_sync_metadata_store_sync(), GetAllSyncMetadata)
      .WillByDefault([&]() {
        // Create entity with a cached supported field.
        auto metadata_batch = std::make_unique<syncer::MetadataBatch>();
        sync_pb::PasswordSpecificsData password_data;
        password_data.set_username_value("username");
        sync_pb::EntitySpecifics entity_specifics;
        *entity_specifics.mutable_password()
             ->mutable_client_only_encrypted_data() = password_data;
        sync_pb::EntityMetadata entity_metadata;
        *entity_metadata.mutable_possibly_trimmed_base_specifics() =
            entity_specifics;
        auto metadata_ptr =
            std::make_unique<sync_pb::EntityMetadata>(entity_metadata);
        metadata_batch->AddMetadata("storage_key", std::move(metadata_ptr));
        return metadata_batch;
      });

  EXPECT_CALL(*mock_sync_metadata_store_sync(),
              DeleteAllSyncMetadata(syncer::PASSWORDS));
  EXPECT_CALL(mock_processor(), ModelReadyToSync(MetadataBatchContains(
                                    /*state=*/syncer::HasNotInitialSyncDone(),
                                    /*entities=*/testing::SizeIs(0))));

  auto bridge = std::make_unique<PasswordSyncBridge>(
      mock_processor().CreateForwardingProcessor(),
      syncer::WipeModelUponSyncDisabledBehavior::kNever);
  bridge->Init(mock_password_store_sync(), base::DoNothing());
  histogram_tester.ExpectUniqueSample("PasswordManager.SyncMetadataReadError2",
                                      4, 1);
}

TEST_F(
    PasswordSyncBridgeTest,
    ShouldNotRemoveSyncMetadataWhenSpecificsCacheContainsUnsupportedFieldsOnly) {
  ON_CALL(*mock_sync_metadata_store_sync(), GetAllSyncMetadata)
      .WillByDefault([&]() {
        // Create entity with a cached unsupported field.
        auto metadata_batch = std::make_unique<syncer::MetadataBatch>();
        sync_pb::PasswordSpecificsData password_data;
        *password_data.mutable_unknown_fields() = "unknown";
        sync_pb::EntitySpecifics entity_specifics;
        *entity_specifics.mutable_password()
             ->mutable_client_only_encrypted_data() = password_data;
        sync_pb::EntityMetadata entity_metadata;
        *entity_metadata.mutable_possibly_trimmed_base_specifics() =
            entity_specifics;
        auto metadata_ptr =
            std::make_unique<sync_pb::EntityMetadata>(entity_metadata);
        metadata_batch->AddMetadata("storage_key", std::move(metadata_ptr));
        return metadata_batch;
      });

  EXPECT_CALL(mock_processor(), ModelReadyToSync(MetadataBatchContains(
                                    /*state=*/syncer::HasNotInitialSyncDone(),
                                    /*entities=*/testing::SizeIs(1))));
  EXPECT_CALL(*mock_sync_metadata_store_sync(), DeleteAllSyncMetadata).Times(0);

  auto bridge = std::make_unique<PasswordSyncBridge>(
      mock_processor().CreateForwardingProcessor(),
      syncer::WipeModelUponSyncDisabledBehavior::kNever);
  bridge->Init(mock_password_store_sync(), base::DoNothing());
}

TEST_F(PasswordSyncBridgeTest,
       ShouldRemoveSyncMetadataToRedownloadPasswordNotes) {
  base::HistogramTester histogram_tester;

  ON_CALL(*mock_sync_metadata_store_sync(), GetAllSyncMetadata)
      .WillByDefault([&]() {
        // Create entity without the flag that the password have been
        // redownloaded for notes already.
        auto metadata_batch = std::make_unique<syncer::MetadataBatch>();
        sync_pb::DataTypeState data_type_state;
        data_type_state.set_initial_sync_state(
            sync_pb::DataTypeState_InitialSyncState_INITIAL_SYNC_DONE);
        metadata_batch->SetDataTypeState(data_type_state);
        return metadata_batch;
      });

  EXPECT_CALL(*mock_sync_metadata_store_sync(),
              DeleteAllSyncMetadata(syncer::PASSWORDS));
  EXPECT_CALL(mock_processor(), ModelReadyToSync(MetadataBatchContains(
                                    /*state=*/syncer::HasNotInitialSyncDone(),
                                    /*entities=*/testing::SizeIs(0))));

  auto bridge = std::make_unique<PasswordSyncBridge>(
      mock_processor().CreateForwardingProcessor(),
      syncer::WipeModelUponSyncDisabledBehavior::kNever);
  bridge->Init(mock_password_store_sync(), base::DoNothing());
  histogram_tester.ExpectUniqueSample("PasswordManager.SyncMetadataReadError2",
                                      5, 1);
}

TEST_F(
    PasswordSyncBridgeTest,
    ShouldNotRemoveSyncMetadataToRedownloadPasswordNotesWhenHasBeenAlreadyRedownloaded) {
  base::HistogramTester histogram_tester;

  ON_CALL(*mock_sync_metadata_store_sync(), GetAllSyncMetadata)
      .WillByDefault([&]() {
        // Create entity with the flag that the password have been redownloaded
        // for notes already.
        auto metadata_batch = std::make_unique<syncer::MetadataBatch>();
        sync_pb::DataTypeState data_type_state;
        data_type_state.set_initial_sync_state(
            sync_pb::DataTypeState_InitialSyncState_INITIAL_SYNC_DONE);
        data_type_state.set_notes_enabled_before_initial_sync_for_passwords(
            true);
        metadata_batch->SetDataTypeState(data_type_state);
        return metadata_batch;
      });

  EXPECT_CALL(mock_processor(), ModelReadyToSync(MetadataBatchContains(
                                    /*state=*/syncer::HasInitialSyncDone(),
                                    /*entities=*/testing::SizeIs(0))));
  EXPECT_CALL(*mock_sync_metadata_store_sync(), DeleteAllSyncMetadata).Times(0);

  auto bridge = std::make_unique<PasswordSyncBridge>(
      mock_processor().CreateForwardingProcessor(),
      syncer::WipeModelUponSyncDisabledBehavior::kNever);
  bridge->Init(mock_password_store_sync(), base::DoNothing());
}

TEST_F(PasswordSyncBridgeTest,
       ShouldNotRemoveSyncMetadataWhenSpecificsCacheIsEmpty) {
  ON_CALL(*mock_sync_metadata_store_sync(), GetAllSyncMetadata)
      .WillByDefault([&]() {
        // Create entity with empty `possibly_trimmed_base_specifics`.
        auto metadata_batch = std::make_unique<syncer::MetadataBatch>();
        sync_pb::EntityMetadata entity_metadata;
        auto metadata_ptr =
            std::make_unique<sync_pb::EntityMetadata>(entity_metadata);
        metadata_batch->AddMetadata("storage_key", std::move(metadata_ptr));
        return metadata_batch;
      });

  EXPECT_CALL(mock_processor(), ModelReadyToSync(MetadataBatchContains(
                                    /*state=*/syncer::HasNotInitialSyncDone(),
                                    /*entities=*/testing::SizeIs(1))));
  EXPECT_CALL(*mock_sync_metadata_store_sync(), DeleteAllSyncMetadata).Times(0);

  auto bridge = std::make_unique<PasswordSyncBridge>(
      mock_processor().CreateForwardingProcessor(),
      syncer::WipeModelUponSyncDisabledBehavior::kNever);
  bridge->Init(mock_password_store_sync(), base::DoNothing());
}
#endif

TEST_F(PasswordSyncBridgeTest,
       ShouldNotRemoveSyncMetadataWhenUndecryptablePasswordsWereNotDeleted) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list{};
  feature_list.InitAndEnableFeature(features::kClearUndecryptablePasswords);

  EXPECT_CALL(*mock_password_store_sync(), WereUndecryptableLoginsDeleted)
      .WillOnce(Return(false));
  EXPECT_CALL(*mock_sync_metadata_store_sync(),
              GetAllSyncMetadata(syncer::PASSWORDS));
  EXPECT_CALL(*mock_sync_metadata_store_sync(),
              DeleteAllSyncMetadata(syncer::PASSWORDS))
      .Times(0);

  auto bridge =
      PasswordSyncBridge(mock_processor().CreateForwardingProcessor(),
                         syncer::WipeModelUponSyncDisabledBehavior::kAlways);
  bridge.Init(mock_password_store_sync(), base::DoNothing());

  histogram_tester.ExpectUniqueSample("PasswordManager.SyncMetadataReadError2",
                                      0, 1);
}

TEST_F(PasswordSyncBridgeTest,
       ShouldRemoveSyncMetadataWhenUndecryptablePasswordsWereDeleted) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list{};
  feature_list.InitAndEnableFeature(features::kClearUndecryptablePasswords);

  EXPECT_CALL(*mock_password_store_sync(), WereUndecryptableLoginsDeleted)
      .WillOnce(Return(std::optional<bool>()))
      .WillOnce(Return(true));
  EXPECT_CALL(*mock_sync_metadata_store_sync(),
              GetAllSyncMetadata(syncer::PASSWORDS));
  EXPECT_CALL(*mock_password_store_sync(), ReadAllCredentials)
      .WillOnce(Return(FormRetrievalResult::kSuccess));
  EXPECT_CALL(*mock_sync_metadata_store_sync(),
              DeleteAllSyncMetadata(syncer::PASSWORDS));

  auto bridge =
      PasswordSyncBridge(mock_processor().CreateForwardingProcessor(),
                         syncer::WipeModelUponSyncDisabledBehavior::kAlways);
  bridge.Init(mock_password_store_sync(), base::DoNothing());

  histogram_tester.ExpectUniqueSample("PasswordManager.SyncMetadataReadError2",
                                      3, 1);
}

TEST_F(PasswordSyncBridgeTest,
       ShouldRemoveSyncMetadataWhenUndecryptablePasswordsWereDeletedEarlier) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list{};
  feature_list.InitAndEnableFeature(features::kClearUndecryptablePasswords);

  EXPECT_CALL(*mock_password_store_sync(), WereUndecryptableLoginsDeleted)
      .WillOnce(Return(true));
  EXPECT_CALL(*mock_sync_metadata_store_sync(),
              GetAllSyncMetadata(syncer::PASSWORDS));
  EXPECT_CALL(*mock_password_store_sync(), ReadAllCredentials).Times(0);
  EXPECT_CALL(*mock_sync_metadata_store_sync(),
              DeleteAllSyncMetadata(syncer::PASSWORDS));

  auto bridge =
      PasswordSyncBridge(mock_processor().CreateForwardingProcessor(),
                         syncer::WipeModelUponSyncDisabledBehavior::kAlways);
  bridge.Init(mock_password_store_sync(), base::DoNothing());

  histogram_tester.ExpectUniqueSample("PasswordManager.SyncMetadataReadError2",
                                      3, 1);
}

TEST_F(
    PasswordSyncBridgeTest,
    ShouldRemoveSyncMetadataWhenUndecryptablePasswordsDetectedAndFeatureEnabled) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kClearUndecryptablePasswordsOnSync,
       features::kTriggerPasswordResyncWhenUndecryptablePasswordsDetected},
      /*disabled_features=*/{});

  // 1. Mock GetAllSyncMetadata to return a valid batch that wouldn't trigger
  //    other metadata clearing conditions.
  ON_CALL(*mock_sync_metadata_store_sync(), GetAllSyncMetadata)
      .WillByDefault([&]() {
        auto metadata_batch = std::make_unique<syncer::MetadataBatch>();
        sync_pb::DataTypeState data_type_state;
        data_type_state.set_initial_sync_state(
            sync_pb::DataTypeState_InitialSyncState_INITIAL_SYNC_DONE);
        // Ensure notes_enabled flag is set to avoid triggering notes
        // redownload.
        data_type_state.set_notes_enabled_before_initial_sync_for_passwords(
            true);
        metadata_batch->SetDataTypeState(data_type_state);
        // Add some metadata to ensure the batch isn't empty and to verify it
        // gets cleared. This metadata should not trigger
        // SyncMetadataCacheContainsSupportedFields or
        // DoesPasswordStoreContainAccidentalBatchDeletions.
        sync_pb::EntityMetadata dummy_entity_metadata;
        metadata_batch->AddMetadata(
            "some_storage_key",
            std::make_unique<sync_pb::EntityMetadata>(dummy_entity_metadata));
        return metadata_batch;
      });

  // 2. Mock ReadAllCredentials to simulate undecryptable passwords.
  //    This will make DoesPasswordStoreContainUndecryptablePasswords() return
  //    true. It will also make WereUndecryptablePasswordsDeleted() return false
  //    if called, avoiding that specific metadata clearing path.
  ON_CALL(*mock_password_store_sync(), ReadAllCredentials(_))
      .WillByDefault(Return(FormRetrievalResult::kEncryptionServiceFailure));

  // Expectations:
  // - Metadata should be deleted.
  EXPECT_CALL(*mock_sync_metadata_store_sync(),
              DeleteAllSyncMetadata(syncer::PASSWORDS));
  // - ModelReadyToSync should be called with an empty batch.
  EXPECT_CALL(mock_processor(), ModelReadyToSync(MetadataBatchContains(
                                    /*state=*/syncer::HasNotInitialSyncDone(),
                                    /*entities=*/testing::SizeIs(0))));

  // Re-initialize the bridge to trigger Init() with the new mock setups.
  auto bridge = std::make_unique<PasswordSyncBridge>(
      mock_processor().CreateForwardingProcessor(),
      syncer::WipeModelUponSyncDisabledBehavior::kNever);
  bridge->Init(mock_password_store_sync(), base::DoNothing());

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.SyncMetadataReadError2",
      7,  // SyncMetadataReadError::
          //   kReadSuccessButClearedDueToUndecryptablePasswords
      1);
}

TEST_F(
    PasswordSyncBridgeTest,
    ShouldNotRemoveSyncMetadataWhenUndecryptablePasswordsDetectedAndFeatureDisabled) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kClearUndecryptablePasswordsOnSync},
      /*disabled_features=*/{
          features::kTriggerPasswordResyncWhenUndecryptablePasswordsDetected});

  // 1. Mock GetAllSyncMetadata to return a valid batch that wouldn't trigger
  //    other metadata clearing conditions.
  ON_CALL(*mock_sync_metadata_store_sync(), GetAllSyncMetadata)
      .WillByDefault([&]() {
        auto metadata_batch = std::make_unique<syncer::MetadataBatch>();
        sync_pb::DataTypeState data_type_state;
        data_type_state.set_initial_sync_state(
            sync_pb::DataTypeState_InitialSyncState_INITIAL_SYNC_DONE);
        // Ensure notes_enabled flag is set to avoid triggering notes
        // redownload.
        data_type_state.set_notes_enabled_before_initial_sync_for_passwords(
            true);
        metadata_batch->SetDataTypeState(data_type_state);
        // Add some metadata to ensure the batch isn't empty and to verify it
        // gets cleared. This metadata should not trigger
        // SyncMetadataCacheContainsSupportedFields or
        // DoesPasswordStoreContainAccidentalBatchDeletions.
        sync_pb::EntityMetadata dummy_entity_metadata;
        metadata_batch->AddMetadata(
            "some_storage_key",
            std::make_unique<sync_pb::EntityMetadata>(dummy_entity_metadata));
        return metadata_batch;
      });

  // 2. Mock ReadAllCredentials to simulate undecryptable passwords.
  //    This will make DoesPasswordStoreContainUndecryptablePasswords() return
  //    true. It will also make WereUndecryptablePasswordsDeleted() return false
  //    if called, avoiding that specific metadata clearing path.
  ON_CALL(*mock_password_store_sync(), ReadAllCredentials(_))
      .WillByDefault(Return(FormRetrievalResult::kEncryptionServiceFailure));

  // Expectations:
  // - Metadata should not be deleted.
  EXPECT_CALL(*mock_sync_metadata_store_sync(),
              DeleteAllSyncMetadata(syncer::PASSWORDS))
      .Times(0);

  // Re-initialize the bridge to trigger Init() with the new mock setups.
  auto bridge = std::make_unique<PasswordSyncBridge>(
      mock_processor().CreateForwardingProcessor(),
      syncer::WipeModelUponSyncDisabledBehavior::kNever);
  bridge->Init(mock_password_store_sync(), base::DoNothing());

  histogram_tester.ExpectUniqueSample("PasswordManager.SyncMetadataReadError2",
                                      0,  // SyncMetadataReadError::kNone
                                      1);
}

TEST_F(
    PasswordSyncBridgeTest,
    ShouldNotRemoveSyncMetadataWhenUndecryptablePasswordsDetectedAndFeatureEnabledButShouldRecoverPasswordsDuringMergeIsFalse) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kTriggerPasswordResyncWhenUndecryptablePasswordsDetected},
      /*disabled_features=*/{features::kClearUndecryptablePasswordsOnSync});

  // 1. Mock GetAllSyncMetadata to return a valid batch that wouldn't trigger
  //    other metadata clearing conditions.
  ON_CALL(*mock_sync_metadata_store_sync(), GetAllSyncMetadata)
      .WillByDefault([&]() {
        auto metadata_batch = std::make_unique<syncer::MetadataBatch>();
        sync_pb::DataTypeState data_type_state;
        data_type_state.set_initial_sync_state(
            sync_pb::DataTypeState_InitialSyncState_INITIAL_SYNC_DONE);
        // Ensure notes_enabled flag is set to avoid triggering notes
        // redownload.
        data_type_state.set_notes_enabled_before_initial_sync_for_passwords(
            true);
        metadata_batch->SetDataTypeState(data_type_state);
        // Add some metadata to ensure the batch isn't empty and to verify it
        // gets cleared. This metadata should not trigger
        // SyncMetadataCacheContainsSupportedFields or
        // DoesPasswordStoreContainAccidentalBatchDeletions.
        sync_pb::EntityMetadata dummy_entity_metadata;
        metadata_batch->AddMetadata(
            "some_storage_key",
            std::make_unique<sync_pb::EntityMetadata>(dummy_entity_metadata));
        return metadata_batch;
      });

  // 2. Mock ReadAllCredentials to simulate undecryptable passwords.
  //    This will make DoesPasswordStoreContainUndecryptablePasswords() return
  //    true. It will also make WereUndecryptablePasswordsDeleted() return false
  //    if called, avoiding that specific metadata clearing path.
  ON_CALL(*mock_password_store_sync(), ReadAllCredentials(_))
      .WillByDefault(Return(FormRetrievalResult::kEncryptionServiceFailure));

  // Expectations:
  // - Metadata should not be deleted.
  EXPECT_CALL(*mock_sync_metadata_store_sync(),
              DeleteAllSyncMetadata(syncer::PASSWORDS))
      .Times(0);

  // Re-initialize the bridge to trigger Init() with the new mock setups.
  auto bridge = std::make_unique<PasswordSyncBridge>(
      mock_processor().CreateForwardingProcessor(),
      syncer::WipeModelUponSyncDisabledBehavior::kNever);
  bridge->Init(mock_password_store_sync(), base::DoNothing());

  histogram_tester.ExpectUniqueSample("PasswordManager.SyncMetadataReadError2",
                                      0,  // SyncMetadataReadError::kNone
                                      1);
}

// This tests that if adding logins to the store fails,
// ShouldMergeSync() would return an error without crashing.
TEST_F(PasswordSyncBridgeTest,
       ShouldMergeSyncRemoteAndLocalPasswordsWithErrorWhenStoreAddFails) {
  fake_db()->SetAddLoginError(AddCredentialError::kDbError);

  syncer::EntityChangeList entity_change_list;
  entity_change_list.push_back(syncer::EntityChange::CreateAdd(
      /*storage_key=*/"",
      SpecificsToEntity(CreateSpecificsWithSignonRealm(kSignonRealm1))));

  std::optional<syncer::ModelError> error = bridge()->MergeFullSyncData(
      bridge()->CreateMetadataChangeList(), std::move(entity_change_list));
  EXPECT_TRUE(error);
}

// This tests that if storing data type state fails,
// ShouldMergeSync() would return an error without crashing.
TEST_F(
    PasswordSyncBridgeTest,
    ShouldMergeSyncRemoteAndLocalPasswordsWithErrorWhenStoreUpdateDataTypeStateFails) {
  // Simulate failure in UpdateDataTypeState();
  ON_CALL(*mock_sync_metadata_store_sync(), UpdateDataTypeState)
      .WillByDefault(testing::Return(false));

  sync_pb::DataTypeState data_type_state;
  data_type_state.set_initial_sync_state(
      sync_pb::DataTypeState_InitialSyncState_INITIAL_SYNC_DONE);

  std::unique_ptr<syncer::MetadataChangeList> metadata_changes =
      bridge()->CreateMetadataChangeList();
  metadata_changes->UpdateDataTypeState(data_type_state);

  std::optional<syncer::ModelError> error =
      bridge()->MergeFullSyncData(std::move(metadata_changes), {});
  EXPECT_TRUE(error);
}

TEST_F(
    PasswordSyncBridgeTest,
    ShouldMergeSyncRemoteAndLocalPasswordsWithErrorWhenStoreUpdateEntityMetadataFails) {
  // Simulate failure in UpdateEntityMetadata();
  ON_CALL(*mock_sync_metadata_store_sync(), UpdateEntityMetadata)
      .WillByDefault(testing::Return(false));

  const std::string kStorageKey = "1";
  sync_pb::EntityMetadata metadata;
  metadata.set_server_id("TestServerId");

  std::unique_ptr<syncer::MetadataChangeList> metadata_changes =
      bridge()->CreateMetadataChangeList();
  metadata_changes->UpdateMetadata(kStorageKey, metadata);

  std::optional<syncer::ModelError> error =
      bridge()->MergeFullSyncData(std::move(metadata_changes), {});
  EXPECT_TRUE(error.has_value());
}

TEST_F(
    PasswordSyncBridgeTest,
    ShouldApplyIncrementalSyncChangesWithErrorWhenStoreUpdateDataTypeStateFails) {
  // Simulate failure in UpdateDataTypeState();
  ON_CALL(*mock_sync_metadata_store_sync(), UpdateDataTypeState)
      .WillByDefault(testing::Return(false));

  sync_pb::DataTypeState data_type_state;
  data_type_state.set_initial_sync_state(
      sync_pb::DataTypeState_InitialSyncState_INITIAL_SYNC_DONE);

  std::unique_ptr<syncer::MetadataChangeList> metadata_changes =
      bridge()->CreateMetadataChangeList();
  metadata_changes->UpdateDataTypeState(data_type_state);

  std::optional<syncer::ModelError> error =
      bridge()->ApplyIncrementalSyncChanges(std::move(metadata_changes),
                                            syncer::EntityChangeList());
  EXPECT_TRUE(error.has_value());
}

TEST_F(
    PasswordSyncBridgeTest,
    ShouldApplyIncrementalSyncChangesWithErrorWhenStoreUpdateEntityMetadataFails) {
  // Simulate failure in UpdateEntityMetadata();
  ON_CALL(*mock_sync_metadata_store_sync(), UpdateEntityMetadata)
      .WillByDefault(testing::Return(false));

  const std::string kStorageKey = "1";
  sync_pb::EntityMetadata metadata;
  metadata.set_server_id("TestServerId");

  std::unique_ptr<syncer::MetadataChangeList> metadata_changes =
      bridge()->CreateMetadataChangeList();
  metadata_changes->UpdateMetadata(kStorageKey, metadata);

  std::optional<syncer::ModelError> error =
      bridge()->ApplyIncrementalSyncChanges(std::move(metadata_changes),
                                            syncer::EntityChangeList());
  EXPECT_TRUE(error.has_value());
}

TEST_F(PasswordSyncBridgeTest,
       ShouldMergeAndIgnoreAndUntrackRemotePasswordWithInvalidData) {
  fake_db()->SetAddLoginError(AddCredentialError::kConstraintViolation);

  sync_pb::PasswordSpecifics specifics =
      CreateSpecificsWithSignonRealm(kSignonRealm1);

  EXPECT_CALL(mock_processor(),
              UntrackEntityForClientTagHash(
                  SpecificsToEntity(specifics).client_tag_hash));

  syncer::EntityChangeList entity_change_list;
  entity_change_list.push_back(syncer::EntityChange::CreateAdd(
      /*storage_key=*/"", SpecificsToEntity(specifics)));
  std::optional<syncer::ModelError> error = bridge()->MergeFullSyncData(
      bridge()->CreateMetadataChangeList(), std::move(entity_change_list));
  EXPECT_FALSE(error.has_value());
}

TEST_F(PasswordSyncBridgeTest,
       ShouldGetAllDataForDebuggingWithRedactedPassword) {
  const int kPrimaryKey1 = 1000;
  const int kPrimaryKey2 = 1001;
  StoredCredential form1 = MakeStoredCredential(kSignonRealm1, kPrimaryKey1);
  form1.password_value = PasswordString(u"hunter2");
  form1.notes = {PasswordNote(u"recovery", u"my secret note",
                              base::Time::FromTimeT(100),
                              /*hide_by_default=*/true)};
  StoredCredential form2 = MakeStoredCredential(kSignonRealm2, kPrimaryKey2);
  form2.password_value = PasswordString(u"another_pwd");

  fake_db()->AddLoginWithPrimaryKey(std::move(form1));
  fake_db()->AddLoginWithPrimaryKey(std::move(form2));

  std::unique_ptr<syncer::DataBatch> batch = bridge()->GetAllDataForDebugging();

  ASSERT_THAT(batch, NotNull());
  ASSERT_TRUE(batch->HasNext());
  auto [key1, data1] = batch->Next();
  ASSERT_TRUE(batch->HasNext());
  auto [key2, data2] = batch->Next();
  EXPECT_FALSE(batch->HasNext());

  std::map<std::string, base::DictValue> dicts_by_key;
  dicts_by_key.emplace(key1, data1->ToDictionaryValue());
  dicts_by_key.emplace(key2, data2->ToDictionaryValue());
  ASSERT_TRUE(dicts_by_key.contains(base::NumberToString(kPrimaryKey1)));
  ASSERT_TRUE(dicts_by_key.contains(base::NumberToString(kPrimaryKey2)));

  const base::DictValue& dict1 =
      dicts_by_key.at(base::NumberToString(kPrimaryKey1));
  EXPECT_THAT(
      dict1.FindStrByDottedPath(
          "SPECIFICS.password.client_only_encrypted_data.password_value"),
      Optional(Eq("<7-byte secret>")));
  const base::ListValue* notes_list = dict1.FindListByDottedPath(
      "SPECIFICS.password.client_only_encrypted_data.notes.note");
  ASSERT_THAT(notes_list, NotNull());
  ASSERT_EQ(1u, notes_list->size());
  EXPECT_THAT((*notes_list)[0].GetDict().FindStr("value"),
              Optional(Eq("<14-byte secret>")));

  const base::DictValue& dict2 =
      dicts_by_key.at(base::NumberToString(kPrimaryKey2));
  EXPECT_THAT(
      dict2.FindStrByDottedPath(
          "SPECIFICS.password.client_only_encrypted_data.password_value"),
      Optional(Eq("<11-byte secret>")));
}

TEST_F(PasswordSyncBridgeTest,
       ShouldCallModelReadyUponConstructionWithMetadata) {
  ON_CALL(*mock_sync_metadata_store_sync(), GetAllSyncMetadata)
      .WillByDefault([&]() {
        sync_pb::DataTypeState data_type_state;
        data_type_state.set_initial_sync_state(
            sync_pb::DataTypeState_InitialSyncState_INITIAL_SYNC_DONE);
        data_type_state.set_notes_enabled_before_initial_sync_for_passwords(
            true);
        auto metadata_batch = std::make_unique<syncer::MetadataBatch>();
        metadata_batch->SetDataTypeState(data_type_state);
        metadata_batch->AddMetadata(
            "storage_key", std::make_unique<sync_pb::EntityMetadata>());
        return metadata_batch;
      });

  EXPECT_CALL(mock_processor(), ModelReadyToSync(MetadataBatchContains(
                                    /*state=*/syncer::HasInitialSyncDone(),
                                    /*entities=*/testing::SizeIs(1))));

  PasswordSyncBridge bridge(mock_processor().CreateForwardingProcessor(),
                            syncer::WipeModelUponSyncDisabledBehavior::kNever);
  bridge.Init(mock_password_store_sync(), base::DoNothing());
}

// Tests that in case ReadAllCredentials() during initial merge returns
// encryption service failure, the bridge would try to do a DB clean up.
class PasswordSyncBridgeMergeTest
    : public PasswordSyncBridgeTest,
      public testing::WithParamInterface<FormRetrievalResult> {
 protected:
  void ShouldDeleteUndecryptableLoginsDuringMerge() {
    ON_CALL(*mock_password_store_sync(), DeleteUndecryptableCredentials())
        .WillByDefault(Return(DatabaseCleanupResult::kSuccess));

    // We should try to read first, and simulate an encryption failure. Then,
    // cleanup the database and try to read again which should be successful
    // now.
    testing::InSequence in_sequence;
    EXPECT_CALL(*mock_password_store_sync(), ReadAllCredentials)
        .WillOnce(Return(GetParam()));
    EXPECT_CALL(*mock_password_store_sync(), DeleteUndecryptableCredentials());
    EXPECT_CALL(*mock_password_store_sync(), ReadAllCredentials)
        .WillOnce(Return(FormRetrievalResult::kSuccess));

    std::optional<syncer::ModelError> error =
        bridge()->MergeFullSyncData(bridge()->CreateMetadataChangeList(), {});
    EXPECT_FALSE(error);
  }
};

TEST_P(PasswordSyncBridgeMergeTest, ShouldFixWhenDatabaseEncryptionFails) {
  base::test::ScopedFeatureList feature_list(
      features::kClearUndecryptablePasswordsOnSync);
  ShouldDeleteUndecryptableLoginsDuringMerge();
}

INSTANTIATE_TEST_SUITE_P(
    PasswordSyncBridgeTest,
    PasswordSyncBridgeMergeTest,
    testing::Values(
        FormRetrievalResult::kEncryptionServiceFailure,
        FormRetrievalResult::kEncryptionServiceFailureWithPartialData));

TEST_F(PasswordSyncBridgeTest,
       ShouldDeleteSyncMetadataWhenApplyDisableSyncChanges) {
  EXPECT_CALL(*mock_sync_metadata_store_sync(),
              DeleteAllSyncMetadata(syncer::PASSWORDS));
  bridge()->ApplyDisableSyncChanges(bridge()->CreateMetadataChangeList());
}

class PasswordSyncBridgeAccountStoreTest : public PasswordSyncBridgeTest {
 public:
  PasswordSyncBridgeAccountStoreTest()
      : PasswordSyncBridgeTest(
            /*wipe_model_upon_sync_disabled_behavior=*/syncer::
                WipeModelUponSyncDisabledBehavior::kAlways) {}
};

TEST_F(PasswordSyncBridgeAccountStoreTest, ShouldNotifyOnSyncEnable) {
  // New password data becoming available because sync was newly enabled should
  // trigger the callback.
  EXPECT_CALL(*mock_sync_enabled_or_disabled_cb(), Run());

  syncer::EntityChangeList initial_entity_data;
  initial_entity_data.push_back(syncer::EntityChange::CreateAdd(
      /*storage_key=*/"",
      SpecificsToEntity(CreateSpecificsWithSignonRealm(kSignonRealm1))));

  std::optional<syncer::ModelError> error = bridge()->MergeFullSyncData(
      bridge()->CreateMetadataChangeList(), std::move(initial_entity_data));
  ASSERT_FALSE(error);
}

TEST_F(PasswordSyncBridgeAccountStoreTest, ShouldNotNotifyOnSyncChange) {
  // New password data becoming available due to an incoming sync change should
  // *not* trigger the callback. This is mainly for performance reasons: In
  // practice, this callback will cause all PasswordFormManagers to re-query
  // from the password store, which can be expensive.
  EXPECT_CALL(*mock_sync_enabled_or_disabled_cb(), Run()).Times(0);

  syncer::EntityChangeList entity_changes;
  entity_changes.push_back(syncer::EntityChange::CreateAdd(
      /*storage_key=*/"",
      SpecificsToEntity(CreateSpecificsWithSignonRealm(kSignonRealm1))));

  std::optional<syncer::ModelError> error =
      bridge()->ApplyIncrementalSyncChanges(
          bridge()->CreateMetadataChangeList(), std::move(entity_changes));
  ASSERT_FALSE(error);
}

TEST_F(PasswordSyncBridgeAccountStoreTest,
       ShouldNotifyOnSyncDisableIfAccountStore) {
  // The account password store gets cleared when sync is disabled, so this
  // should trigger the callback.
  EXPECT_CALL(*mock_sync_enabled_or_disabled_cb(), Run());

  bridge()->ApplyDisableSyncChanges(bridge()->CreateMetadataChangeList());
}

TEST_F(PasswordSyncBridgeTest, ShouldNotNotifyOnSyncChange) {
  // New password data becoming available due to an incoming sync change should
  // *not* trigger the callback. This is mainly for performance reasons: In
  // practice, this callback will cause all PasswordFormManagers to re-query
  // from the password store, which can be expensive.
  EXPECT_CALL(*mock_sync_enabled_or_disabled_cb(), Run()).Times(0);

  syncer::EntityChangeList entity_changes;
  entity_changes.push_back(syncer::EntityChange::CreateAdd(
      /*storage_key=*/"",
      SpecificsToEntity(CreateSpecificsWithSignonRealm(kSignonRealm1))));

  std::optional<syncer::ModelError> error =
      bridge()->ApplyIncrementalSyncChanges(
          bridge()->CreateMetadataChangeList(), std::move(entity_changes));
  ASSERT_FALSE(error);
}

TEST_F(PasswordSyncBridgeTest, ShouldNotifyOnSyncEnable) {
  EXPECT_CALL(*mock_sync_enabled_or_disabled_cb(), Run());

  syncer::EntityChangeList initial_entity_data;
  initial_entity_data.push_back(syncer::EntityChange::CreateAdd(
      /*storage_key=*/"",
      SpecificsToEntity(CreateSpecificsWithSignonRealm(kSignonRealm1))));

  std::optional<syncer::ModelError> error = bridge()->MergeFullSyncData(
      bridge()->CreateMetadataChangeList(), std::move(initial_entity_data));
  ASSERT_FALSE(error);
}

TEST_F(PasswordSyncBridgeTest, ShouldNotifyOnSyncDisableIfProfileStore) {
  EXPECT_CALL(*mock_sync_enabled_or_disabled_cb(), Run());

  bridge()->ApplyDisableSyncChanges(bridge()->CreateMetadataChangeList());
}

TEST_F(PasswordSyncBridgeTest,
       ShouldAddRemoteInsecureCredentilasUponRemoteCreation) {
  ON_CALL(mock_processor(), IsTrackingMetadata()).WillByDefault(Return(true));
  const std::vector<InsecureType> kIssuesTypes = {InsecureType::kLeaked,
                                                  InsecureType::kWeak};
  const StoredCredential kForm = MakeStoredCredentialWithIssues(
      kSignonRealm1, /*primary_key=*/1, kIssuesTypes);
  sync_pb::PasswordSpecifics specifics =
      CreateSpecificsWithSignonRealmAndIssues(kSignonRealm1, kIssuesTypes);

  testing::InSequence in_sequence;
  EXPECT_CALL(*mock_password_store_sync(), CreateTransaction());
  EXPECT_CALL(
      *mock_password_store_sync(),
      AddCredentialSync(CredHasPasswordIssues(kForm.password_issues), _));

  syncer::EntityChangeList entity_change_list;
  entity_change_list.push_back(syncer::EntityChange::CreateAdd(
      /*storage_key=*/"", SpecificsToEntity(specifics)));
  std::optional<syncer::ModelError> error =
      bridge()->ApplyIncrementalSyncChanges(
          bridge()->CreateMetadataChangeList(), std::move(entity_change_list));
  EXPECT_FALSE(error);
}

TEST_F(PasswordSyncBridgeTest,
       ShouldAddRemoteInsecureCredentialsDuringInitialMerge) {
  ON_CALL(mock_processor(), IsTrackingMetadata()).WillByDefault(Return(true));
  const std::vector<InsecureType> kIssuesTypes = {InsecureType::kLeaked,
                                                  InsecureType::kReused};
  const StoredCredential kForm = MakeStoredCredentialWithIssues(
      kSignonRealm1, /*primary_key=*/1, kIssuesTypes);
  sync_pb::PasswordSpecifics specifics =
      CreateSpecificsWithSignonRealmAndIssues(kSignonRealm1, kIssuesTypes);

  // Form will be added to the password store sync. We use sequence since the
  // order is important. The form itself should be added before we add the
  // insecure credentials.

  testing::Sequence in_sequence;
  EXPECT_CALL(*mock_password_store_sync(), CreateTransaction());

  EXPECT_CALL(
      *mock_password_store_sync(),
      AddCredentialSync(CredHasPasswordIssues(kForm.password_issues), _));

  syncer::EntityChangeList entity_change_list;
  entity_change_list.push_back(syncer::EntityChange::CreateAdd(
      /*storage_key=*/"", SpecificsToEntity(specifics)));

  std::optional<syncer::ModelError> error = bridge()->MergeFullSyncData(
      bridge()->CreateMetadataChangeList(), std::move(entity_change_list));
  EXPECT_EQ(error, std::nullopt);
}

TEST_F(PasswordSyncBridgeTest, ShouldPutSecurityIssuesOnLoginChange) {
  ON_CALL(mock_processor(), IsTrackingMetadata()).WillByDefault(Return(true));
  // Since this remote creation is the first entry in the FakeDatabase, it will
  // be assigned a primary key 1.
  const int kPrimaryKey1 = 1;
  const std::string kPrimaryKeyStr1 = "1";
  std::vector<InsecureType> kIssuesTypes = {InsecureType::kLeaked,
                                            InsecureType::kReused};
  StoredCredential kForm =
      MakeStoredCredentialWithIssues(kSignonRealm1, kPrimaryKey1, kIssuesTypes);

  fake_db()->AddLoginWithPrimaryKey(CloneStoredCredential(kForm));
  PasswordStoreChangeList changes;
  changes.emplace_back(PasswordStoreChange::UPDATE, std::move(kForm));
  EXPECT_CALL(
      mock_processor(),
      Put(kPrimaryKeyStr1, EntityDataHasSecurityIssueTypes(kIssuesTypes), _));

  bridge()->ActOnPasswordStoreChanges(FROM_HERE, changes);
}

TEST_F(PasswordSyncBridgeTest, ShouldAddLocalSecurityIssuesDuringInitialMerge) {
  const int kPrimaryKey1 = 1000;
  const std::string kPrimaryKeyStr1 = "1000";
  std::vector<InsecureType> kIssuesTypes = {InsecureType::kLeaked,
                                            InsecureType::kReused};
  StoredCredential kForm =
      MakeStoredCredentialWithIssues(kSignonRealm1, kPrimaryKey1, kIssuesTypes);

  fake_db()->AddLoginWithPrimaryKey(std::move(kForm));

  EXPECT_CALL(
      mock_processor(),
      Put(kPrimaryKeyStr1, EntityDataHasSecurityIssueTypes(kIssuesTypes), _));

  std::optional<syncer::ModelError> error =
      bridge()->MergeFullSyncData(bridge()->CreateMetadataChangeList(), {});
  EXPECT_FALSE(error);
}

TEST_F(PasswordSyncBridgeTest, GetDataWithIssuesForStorageKey) {
  const int kPrimaryKey1 = 1000;
  const std::string kPrimaryKeyStr1 = "1000";
  const std::vector<InsecureType> kIssuesTypes = {InsecureType::kLeaked,
                                                  InsecureType::kReused};
  StoredCredential kForm =
      MakeStoredCredentialWithIssues(kSignonRealm1, kPrimaryKey1, kIssuesTypes);

  fake_db()->AddLoginWithPrimaryKey(std::move(kForm));

  std::optional<sync_pb::PasswordSpecifics> optional_specifics =
      GetDataFromBridge(/*storage_key=*/kPrimaryKeyStr1);
  ASSERT_TRUE(optional_specifics.has_value());
  ASSERT_TRUE(PasswordIssuesHasExpectedInsecureTypes(
      optional_specifics.value().client_only_encrypted_data().password_issues(),
      kIssuesTypes));
}

TEST_F(PasswordSyncBridgeTest,
       ShouldUpdateInsecureCredentialsDuringRemoteUpdate) {
  const int kPrimaryKey = 1000;
  const std::string kStorageKey = "1000";
  // Add the form to the DB.
  StoredCredential kForm = MakeStoredCredential(kSignonRealm1, kPrimaryKey);
  fake_db()->AddLoginWithPrimaryKey(std::move(kForm));

  const std::vector<InsecureType> kIssuesTypes = {InsecureType::kLeaked,
                                                  InsecureType::kReused};

  // Expect that an update call will be made with the same form passed above,
  // but with added password issues.
  const StoredCredential kExpectedForm =
      MakeStoredCredentialWithIssues(kSignonRealm1, kPrimaryKey, kIssuesTypes);
  EXPECT_CALL(*mock_password_store_sync(),
              UpdateCredentialSync(
                  CredHasPasswordIssues(kExpectedForm.password_issues), _));

  sync_pb::PasswordSpecifics specifics =
      CreateSpecificsWithSignonRealmAndIssues(kSignonRealm1, kIssuesTypes);
  syncer::EntityChangeList entity_change_list;
  entity_change_list.push_back(syncer::EntityChange::CreateUpdate(
      kStorageKey, SpecificsToEntity(specifics)));
  std::optional<syncer::ModelError> error =
      bridge()->ApplyIncrementalSyncChanges(
          bridge()->CreateMetadataChangeList(), std::move(entity_change_list));
  EXPECT_FALSE(error);
}

TEST_F(PasswordSyncBridgeTest,
       ShouldUploadLocalWhenEqualPasswordsAndLocalPhishedDuringMerge) {
  const int kPrimaryKey = 1000;
  // Test that during merge when Passwords are equal but have different
  // insecure credentials, remote data gets updated if the local password
  // has been marked as phished.
  const std::string kStorageKey = "1000";
  const std::vector<InsecureType> kLocalIssuesTypes = {InsecureType::kPhished};
  StoredCredential kForm = MakeStoredCredentialWithIssues(
      kSignonRealm1, kPrimaryKey, kLocalIssuesTypes);
  std::vector<InsecureType> kRemoteIssuesTypes = {InsecureType::kReused,
                                                  InsecureType::kWeak};

  fake_db()->AddLoginWithPrimaryKey(std::move(kForm));

  sync_pb::PasswordSpecifics specifics =
      CreateSpecificsWithSignonRealmAndIssues(kSignonRealm1,
                                              kRemoteIssuesTypes);

  syncer::EntityChangeList entity_change_list;
  entity_change_list.push_back(syncer::EntityChange::CreateAdd(
      kStorageKey, SpecificsToEntity(specifics)));

  EXPECT_CALL(
      mock_processor(),
      Put(kStorageKey, EntityDataHasSecurityIssueTypes(kLocalIssuesTypes), _));

  std::optional<syncer::ModelError> error = bridge()->MergeFullSyncData(
      bridge()->CreateMetadataChangeList(), std::move(entity_change_list));
  EXPECT_FALSE(error);
}

TEST_F(PasswordSyncBridgeTest,
       EqualPasswordsAndEqualInsecureCredentialsDuringMerge) {
  // Test that during merge when Passwords and insecure credentials are equal
  // there are no updates.
  const int kPrimaryKey = 1000;
  const std::string kStorageKey = "1000";
  std::vector<InsecureType> kIssuesTypes = {InsecureType::kReused,
                                            InsecureType::kWeak};
  StoredCredential kForm =
      MakeStoredCredentialWithIssues(kSignonRealm1, kPrimaryKey, kIssuesTypes);
  base::Time now = base::Time::Now();
  kForm.date_created = now;

  fake_db()->AddLoginWithPrimaryKey(std::move(kForm));

  sync_pb::PasswordSpecifics specifics =
      CreateSpecificsWithSignonRealmAndIssues(kSignonRealm1, kIssuesTypes);
  specifics.mutable_client_only_encrypted_data()->set_date_created(
      now.ToDeltaSinceWindowsEpoch().InMicroseconds());

  // Test that neither password store nor processor is invoked.
  EXPECT_CALL(*mock_password_store_sync(), UpdateCredentialSync).Times(0);
  EXPECT_CALL(mock_processor(), Put).Times(0);

  syncer::EntityChangeList entity_change_list;
  entity_change_list.push_back(syncer::EntityChange::CreateAdd(
      kStorageKey, SpecificsToEntity(specifics)));
  std::optional<syncer::ModelError> error = bridge()->MergeFullSyncData(
      bridge()->CreateMetadataChangeList(), std::move(entity_change_list));
  EXPECT_FALSE(error);
}

TEST_F(
    PasswordSyncBridgeTest,
    TrimAllSupportedFieldsFromRemoteSpecificsPreservesOnlyUnknownFieldsWithActorPermissions) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      password_manager::features::kActorLoginSyncsPasswordPermissions);
  sync_pb::EntitySpecifics specifics_with_only_unknown_fields;
  *specifics_with_only_unknown_fields.mutable_password()
       ->mutable_client_only_encrypted_data()
       ->mutable_unknown_fields() = "unknown_fields";

  sync_pb::EntitySpecifics specifics;
  sync_pb::PasswordSpecificsData* password_data =
      specifics.mutable_password()->mutable_client_only_encrypted_data();
  password_data->set_scheme(2);
  password_data->set_signon_realm(kSignonRealm1);
  password_data->set_origin("http://www.origin.com/");
  password_data->set_action("action");
  password_data->set_username_element("username_element");
  password_data->set_username_value("username_value");
  password_data->set_password_element("password_element");
  password_data->set_password_value("password_value");
  password_data->set_date_created(1000);
  password_data->set_blacklisted(false);
  password_data->set_type(0);
  password_data->set_times_used(1);
  password_data->set_display_name("display_name");
  password_data->set_avatar_url("avatar_url");
  password_data->set_federation_url("federation_url");
  password_data->set_date_last_used(1000);
  *password_data->mutable_password_issues() =
      CreatePasswordIssues({InsecureType::kLeaked});
  password_data->set_date_password_modified_windows_epoch_micros(1000);
  password_data->set_actor_login_approved(true);

  *specifics.mutable_password()
       ->mutable_client_only_encrypted_data()
       ->mutable_unknown_fields() = "unknown_fields";

  sync_pb::EntitySpecifics trimmed_specifics =
      bridge()->TrimAllSupportedFieldsFromRemoteSpecifics(specifics);

  EXPECT_EQ(trimmed_specifics.SerializeAsString(),
            specifics_with_only_unknown_fields.SerializeAsString());
}

TEST_F(
    PasswordSyncBridgeTest,
    TrimAllSupportedFieldsFromRemoteSpecificsPreservesOnlyUnknownFieldsNoActorPermissions) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      password_manager::features::kActorLoginSyncsPasswordPermissions);
  sync_pb::EntitySpecifics specifics_with_only_unknown_fields;
  *specifics_with_only_unknown_fields.mutable_password()
       ->mutable_client_only_encrypted_data()
       ->mutable_unknown_fields() = "unknown_fields";
  specifics_with_only_unknown_fields.mutable_password()
      ->mutable_client_only_encrypted_data()
      ->set_actor_login_approved(true);

  sync_pb::EntitySpecifics specifics;
  sync_pb::PasswordSpecificsData* password_data =
      specifics.mutable_password()->mutable_client_only_encrypted_data();
  password_data->set_scheme(2);
  password_data->set_signon_realm(kSignonRealm1);
  password_data->set_origin("http://www.origin.com/");
  password_data->set_action("action");
  password_data->set_username_element("username_element");
  password_data->set_username_value("username_value");
  password_data->set_password_element("password_element");
  password_data->set_password_value("password_value");
  password_data->set_date_created(1000);
  password_data->set_blacklisted(false);
  password_data->set_type(0);
  password_data->set_times_used(1);
  password_data->set_display_name("display_name");
  password_data->set_avatar_url("avatar_url");
  password_data->set_federation_url("federation_url");
  password_data->set_date_last_used(1000);
  *password_data->mutable_password_issues() =
      CreatePasswordIssues({InsecureType::kLeaked});
  password_data->set_date_password_modified_windows_epoch_micros(1000);

  // Set the field in the inbound proto to verify that it survives.
  password_data->set_actor_login_approved(true);

  *specifics.mutable_password()
       ->mutable_client_only_encrypted_data()
       ->mutable_unknown_fields() = "unknown_fields";

  sync_pb::EntitySpecifics trimmed_specifics =
      bridge()->TrimAllSupportedFieldsFromRemoteSpecifics(specifics);

  EXPECT_EQ(trimmed_specifics.SerializeAsString(),
            specifics_with_only_unknown_fields.SerializeAsString());
}

TEST_F(PasswordSyncBridgeTest,
       TrimRemoteSpecificsReturnsEmptyProtoWhenAllFieldsAreSupported) {
  sync_pb::EntitySpecifics specifics;
  sync_pb::PasswordSpecificsData* password_data =
      specifics.mutable_password()->mutable_client_only_encrypted_data();
  password_data->set_username_value("username_value");

  EXPECT_EQ(bridge()
                ->TrimAllSupportedFieldsFromRemoteSpecifics(specifics)
                .ByteSizeLong(),
            0u);
}

TEST_F(PasswordSyncBridgeTest, ShouldIgnoreDuplicateClientTagsInLocalStorage) {
  const int kPrimaryKey1 = 1000;
  const int kPrimaryKey2 = 1001;
  StoredCredential form1 = MakeStoredCredential(kSignonRealm1, kPrimaryKey1);
  StoredCredential form2 = MakeStoredCredential(kSignonRealm1, kPrimaryKey2);

  fake_db()->AddLoginWithPrimaryKey(CloneStoredCredential(form1));
  fake_db()->AddLoginWithPrimaryKey(CloneStoredCredential(form2));

  // The two local passwords share the same client tag hash.
  ASSERT_EQ(SpecificsToEntity(SpecificsFromStoredCredential(
                                  form1, sync_pb::PasswordSpecificsData()))
                .client_tag_hash,
            SpecificsToEntity(SpecificsFromStoredCredential(
                                  form2, sync_pb::PasswordSpecificsData()))
                .client_tag_hash);

  const sync_pb::PasswordSpecifics specifics =
      CreateSpecificsWithSignonRealm(kSignonRealm1);

  syncer::EntityChangeList entity_change_list;
  entity_change_list.push_back(syncer::EntityChange::CreateAdd(
      /*storage_key=*/"", SpecificsToEntity(specifics)));

  // UpdateStorageKey() should be called for exactly one of them, but not the
  // other.
  EXPECT_CALL(mock_processor(), UpdateStorageKey(_, _, _));
  EXPECT_CALL(mock_processor(), Put).Times(0);

  std::optional<syncer::ModelError> error = bridge()->MergeFullSyncData(
      bridge()->CreateMetadataChangeList(), std::move(entity_change_list));
  EXPECT_FALSE(error);
}

}  // namespace password_manager
