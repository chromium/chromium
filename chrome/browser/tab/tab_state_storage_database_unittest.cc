// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/tab/tab_state_storage_database.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <utility>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "chrome/browser/tab/payload_util.h"
#include "chrome/browser/tab/storage_database_connection.h"
#include "chrome/browser/tab/storage_id.h"
#include "chrome/browser/tab/storage_loaded_data.h"
#include "chrome/browser/tab/storage_loading_context.h"
#include "chrome/browser/tab/tab_state_storage_test_util.h"
#include "chrome/browser/tab/tab_storage_type.h"
#include "sql/database.h"
#include "sql/meta_table.h"
#include "sql/statement.h"
#include "sql/test/test_helpers.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace tabs {
namespace {

constexpr char kClientVersionKey[] = "client_version";
constexpr int kTestClientVersion = 5;

class TabStateStorageDatabaseTest : public ::testing::Test {
 public:
  void SetUp() override { ASSERT_TRUE(temp_dir_.CreateUniqueTempDir()); }

  base::FilePath DatabasePath() const {
    return GetTabDbPath(temp_dir_.GetPath());
  }

  std::unique_ptr<TabStateStorageDatabase> CreateInitializedDatabase(
      bool support_off_the_record_data = false,
      std::optional<int> expected_client_version = std::nullopt) {
    return tabs::CreateInitializedDatabase(temp_dir_.GetPath(),
                                           support_off_the_record_data,
                                           expected_client_version);
  }

  void SeedSampleNodes(TabStateStorageDatabase* db) {
    auto* tx = db->CreateTransaction();
    ASSERT_NE(tx, nullptr);
    StorageId tab_id = StorageId::Create();
    EXPECT_TRUE(db->SaveNode(tx, tab_id, "win0", /*is_off_the_record=*/false,
                             TabStorageType::kTab, /*payload=*/{1, 2, 3},
                             /*children=*/{}));
    EXPECT_TRUE(db->SaveDivergentNode(tx, tab_id, "win0",
                                      /*is_off_the_record=*/false,
                                      /*children=*/{}));
    ASSERT_TRUE(db->CloseTransaction(tx));
    ASSERT_EQ(db->CountTabsForWindow("win0", /*is_off_the_record=*/false), 1);
  }

  void VerifyDatabaseState(
      size_t expected_node_count,
      std::optional<int> expected_client_version = kTestClientVersion) {
    sql::Database raw_db(sql::test::kTestTag);
    ASSERT_TRUE(raw_db.Open(DatabasePath()));
    int version = 0;
    sql::InitializedMetaTable meta(raw_db);
    if (expected_client_version.has_value()) {
      EXPECT_TRUE(meta.GetValue(kClientVersionKey, &version));
      EXPECT_EQ(version, *expected_client_version);
    } else {
      EXPECT_FALSE(meta.GetValue(kClientVersionKey, &version));
    }
    ExpectTableRowCount(raw_db, "nodes", expected_node_count);
    ExpectTableRowCount(raw_db, "divergent_nodes", expected_node_count);
  }

  void ExpectTableRowCount(sql::Database& raw_db,
                           const char* table,
                           size_t expected) {
    size_t count = expected + 1;
    ASSERT_TRUE(sql::test::CountTableRows(&raw_db, table, &count));
    EXPECT_EQ(count, expected);
  }

  void CreateLegacyNodesTableWithOneTab() {
    ASSERT_TRUE(base::CreateDirectory(DatabasePath().DirName()));
    sql::Database raw_db(sql::test::kTestTag);
    ASSERT_TRUE(raw_db.Open(DatabasePath()));
    ASSERT_TRUE(raw_db.Execute(
        "CREATE TABLE nodes(id BLOB PRIMARY KEY NOT NULL, window_tag TEXT NOT "
        "NULL, is_off_the_record INTEGER NOT NULL, type INTEGER NOT NULL, "
        "children BLOB, payload BLOB)"));
    sql::Statement insert(raw_db.GetUniqueStatement(
        "INSERT INTO nodes(id, window_tag, is_off_the_record, type, children, "
        "payload) VALUES (?, 'win0', 0, 1, X'', X'')"));
    insert.BindBlob(0, StorageIdToBlob(StorageId::Create()));
    ASSERT_TRUE(insert.Run());
  }

 protected:
  base::ScopedTempDir temp_dir_;
};

TEST_F(TabStateStorageDatabaseTest, Initialize_CreatesSchemaAndMetaTable) {
  {
    auto db = CreateInitializedDatabase();
    ASSERT_NE(db, nullptr);
  }
  sql::Database raw_db(sql::test::kTestTag);
  ASSERT_TRUE(raw_db.Open(DatabasePath()));
  EXPECT_TRUE(raw_db.DoesTableExist("nodes"));
  EXPECT_TRUE(raw_db.DoesTableExist("divergent_nodes"));
  EXPECT_TRUE(sql::MetaTable::DoesTableExist(&raw_db));
  sql::InitializedMetaTable meta(raw_db);
  EXPECT_EQ(meta.GetVersionNumber(), 4);
  EXPECT_EQ(meta.GetCompatibleVersionNumber(), 3);
}

TEST_F(TabStateStorageDatabaseTest, SaveAndLoadAllNodes_RoundTripAndDivergent) {
  {
    auto db = CreateInitializedDatabase();
    ASSERT_NE(db, nullptr);
    SeedSingleTabTree(*db, "win0", /*tab_id=*/42);

    auto* tx = db->CreateTransaction();
    ASSERT_NE(tx, nullptr);
    ASSERT_TRUE(db->SaveDivergentNode(tx, StorageId::Create(), "win0", false,
                                      SerializeChildrenIds({})));
    ASSERT_TRUE(db->CloseTransaction(tx));
  }
  {
    sql::Database raw_db(sql::test::kTestTag);
    ASSERT_TRUE(raw_db.Open(DatabasePath()));
    ExpectTableRowCount(raw_db, "divergent_nodes", 1u);
  }
  {
    auto db = CreateInitializedDatabase();
    ASSERT_NE(db, nullptr);
    auto* tx = db->CreateTransaction();
    ASSERT_NE(tx, nullptr);
    ASSERT_TRUE(db->ClearDivergentNodesForWindow(tx, "win0", false));
    ASSERT_TRUE(db->CloseTransaction(tx));
  }
  {
    sql::Database raw_db(sql::test::kTestTag);
    ASSERT_TRUE(raw_db.Open(DatabasePath()));
    ExpectTableRowCount(raw_db, "divergent_nodes", 0u);
  }
  {
    auto db = CreateInitializedDatabase();
    ASSERT_NE(db, nullptr);
    LoadedWindowNodes loaded = LoadWindowNodes(*db, "win0");
    ASSERT_NE(loaded.data, nullptr);
    EXPECT_TRUE(loaded.data->GetLoadingContext().warnings().empty());
    ASSERT_EQ(loaded.data->GetLoadedTabs().size(), 1u);
    EXPECT_EQ(loaded.data->GetLoadedTabs()[0].tab_id(), 42);
    EXPECT_EQ(loaded.data->GetActiveTabIndex(), 0);
  }
}

TEST_F(TabStateStorageDatabaseTest,
       SaveNodePayloadAndChildrenAndRemoveNode_UpdatesPersistedNodes) {
  auto db = CreateInitializedDatabase();
  ASSERT_NE(db, nullptr);
  SeededTabTree tree = SeedSingleTabTree(*db, "win0", /*tab_id=*/10);

  auto* tx = db->CreateTransaction();
  ASSERT_NE(tx, nullptr);
  ASSERT_TRUE(db->SaveNodePayload(tx, tree.tab_id, "win0", false,
                                  SerializeTabStatePayload(20)));
  ASSERT_TRUE(db->CloseTransaction(tx));
  LoadedWindowNodes loaded = LoadWindowNodes(*db, "win0");
  ASSERT_NE(loaded.data, nullptr);
  EXPECT_TRUE(loaded.data->GetLoadingContext().warnings().empty());
  ASSERT_EQ(loaded.data->GetLoadedTabs().size(), 1u);
  EXPECT_EQ(loaded.data->GetLoadedTabs()[0].tab_id(), 20);

  StorageId tab2_id = StorageId::Create();
  tx = db->CreateTransaction();
  ASSERT_NE(tx, nullptr);
  ASSERT_TRUE(db->SaveNode(tx, tab2_id, "win0", false, TabStorageType::kTab,
                           SerializeTabStatePayload(30), {}));
  ASSERT_TRUE(db->SaveNodeChildren(tx, tree.unpinned_id,
                                   SerializeChildrenIds({tab2_id})));
  ASSERT_TRUE(db->RemoveNode(tx, tree.tab_id));
  ASSERT_TRUE(db->CloseTransaction(tx));

  loaded = LoadWindowNodes(*db, "win0");
  ASSERT_NE(loaded.data, nullptr);
  EXPECT_TRUE(loaded.data->GetLoadingContext().warnings().empty());
  ASSERT_EQ(loaded.data->GetLoadedTabs().size(), 1u);
  EXPECT_EQ(loaded.data->GetLoadedTabs()[0].tab_id(), 30);
}

TEST_F(TabStateStorageDatabaseTest,
       SaveNode_OffTheRecordUnsupported_ReturnsTrueWithoutPersisting) {
  {
    auto db = CreateInitializedDatabase(/*support_off_the_record_data=*/false);
    ASSERT_NE(db, nullptr);
    auto* tx = db->CreateTransaction();
    ASSERT_NE(tx, nullptr);
    EXPECT_TRUE(db->SaveNode(tx, StorageId::Create(), "win0",
                             /*is_off_the_record=*/true, TabStorageType::kTab,
                             SerializeTabStatePayload(42), {}));
    EXPECT_TRUE(db->CloseTransaction(tx));
    EXPECT_EQ(db->CountTabsForWindow("win0", /*is_off_the_record=*/true), 0);
  }
  sql::Database raw_db(sql::test::kTestTag);
  ASSERT_TRUE(raw_db.Open(DatabasePath()));
  ExpectTableRowCount(raw_db, "nodes", 0u);
}

TEST_F(TabStateStorageDatabaseTest,
       OffTheRecord_RequiresKeyAndRoundTripsWithKey) {
  auto db = CreateInitializedDatabase(/*support_off_the_record_data=*/true);
  ASSERT_NE(db, nullptr);

  auto* tx = db->CreateTransaction();
  ASSERT_NE(tx, nullptr);
  EXPECT_FALSE(db->SaveNode(tx, StorageId::Create(), "win0",
                            /*is_off_the_record=*/true, TabStorageType::kTab,
                            SerializeTabStatePayload(42), {}));
  tx->MarkFailed();
  EXPECT_FALSE(db->CloseTransaction(tx));

  tx = db->CreateTransaction();
  ASSERT_NE(tx, nullptr);
  EXPECT_FALSE(db->SaveNodePayload(tx, StorageId::Create(), "win0",
                                   /*is_off_the_record=*/true,
                                   SerializeTabStatePayload(42)));
  tx->MarkFailed();
  EXPECT_FALSE(db->CloseTransaction(tx));
  EXPECT_EQ(db->CountTabsForWindow("win0", /*is_off_the_record=*/true), 0);

  db->SetKey("win0", GenerateKeyForOtrPayloads());
  StorageId tab_id =
      SeedSingleTabTree(*db, "win0", /*tab_id=*/42, /*is_off_the_record=*/true)
          .tab_id;
  EXPECT_EQ(db->CountTabsForWindow("win0", /*is_off_the_record=*/true), 1);
  EXPECT_EQ(db->CountTabsForWindow("win0", /*is_off_the_record=*/false), 0);

  LoadedWindowNodes loaded =
      LoadWindowNodes(*db, "win0", /*is_off_the_record=*/true);
  ASSERT_NE(loaded.data, nullptr);
  EXPECT_TRUE(loaded.data->GetLoadingContext().warnings().empty());
  EXPECT_TRUE(loaded.data->IsOffTheRecord());
  ASSERT_EQ(loaded.data->GetLoadedTabs().size(), 1u);
  EXPECT_EQ(loaded.data->GetLoadedTabs()[0].tab_id(), 42);
  EXPECT_EQ(loaded.data->GetActiveTabIndex(), 0);

  db->RemoveKey("win0");
  tx = db->CreateTransaction();
  ASSERT_NE(tx, nullptr);
  EXPECT_FALSE(db->SaveNodePayload(tx, tab_id, "win0",
                                   /*is_off_the_record=*/true,
                                   SerializeTabStatePayload(99)));
  tx->MarkFailed();
  EXPECT_FALSE(db->CloseTransaction(tx));

  LoadedWindowNodes missing_key_loaded =
      LoadWindowNodes(*db, "win0", /*is_off_the_record=*/true);
  ASSERT_NE(missing_key_loaded.data, nullptr);
  EXPECT_TRUE(missing_key_loaded.data->GetLoadedTabs().empty());
}

TEST_F(TabStateStorageDatabaseTest, ClearWindow_ClearsTargetWindowNodesOnly) {
  {
    auto db = CreateInitializedDatabase();
    ASSERT_NE(db, nullptr);
    SeedSingleTabTree(*db, "win0", /*tab_id=*/1);
    SeedSingleTabTree(*db, "win1", /*tab_id=*/2);

    auto* tx = db->CreateTransaction();
    ASSERT_NE(tx, nullptr);
    ASSERT_TRUE(
        db->SaveDivergentNode(tx, StorageId::Create(), "win0", false, {}));
    ASSERT_TRUE(db->CloseTransaction(tx));

    db->ClearWindow("win0");
    EXPECT_EQ(db->CountTabsForWindow("win0", false), 0);
    EXPECT_EQ(db->CountTabsForWindow("win1", false), 1);
  }
  sql::Database raw_db(sql::test::kTestTag);
  ASSERT_TRUE(raw_db.Open(DatabasePath()));
  ExpectTableRowCount(raw_db, "nodes", 3u);
  ExpectTableRowCount(raw_db, "divergent_nodes", 1u);
}

TEST_F(TabStateStorageDatabaseTest,
       ClearAllWindowsExcept_ClearsOtherWindowsFromNodesAndDivergentNodes) {
  {
    auto db = CreateInitializedDatabase();
    ASSERT_NE(db, nullptr);
    SeedSingleTabTree(*db, "win0", /*tab_id=*/1);
    SeedSingleTabTree(*db, "win1", /*tab_id=*/2);
    SeedSingleTabTree(*db, "win2", /*tab_id=*/3);

    auto* tx = db->CreateTransaction();
    ASSERT_NE(tx, nullptr);
    ASSERT_TRUE(
        db->SaveDivergentNode(tx, StorageId::Create(), "win0", false, {}));
    ASSERT_TRUE(
        db->SaveDivergentNode(tx, StorageId::Create(), "win1", false, {}));
    ASSERT_TRUE(db->CloseTransaction(tx));

    EXPECT_TRUE(db->ClearAllWindowsExcept({"win1"}));
    EXPECT_EQ(db->CountTabsForWindow("win1", false), 1);
    EXPECT_EQ(db->CountTabsForWindow("win0", false), 0);
    EXPECT_EQ(db->CountTabsForWindow("win2", false), 0);
  }
  sql::Database raw_db(sql::test::kTestTag);
  ASSERT_TRUE(raw_db.Open(DatabasePath()));
  ExpectTableRowCount(raw_db, "nodes", 3u);
  ExpectTableRowCount(raw_db, "divergent_nodes", 1u);
  sql::Statement stmt(
      raw_db.GetUniqueStatement("SELECT window_tag FROM divergent_nodes"));
  ASSERT_TRUE(stmt.Step());
  EXPECT_EQ(stmt.ColumnString(0), "win1");
  EXPECT_FALSE(stmt.Step());
}

TEST_F(TabStateStorageDatabaseTest,
       ClearAllNodes_ClearsAllNodesAndPreservesDivergentNodes) {
  {
    auto db = CreateInitializedDatabase();
    ASSERT_NE(db, nullptr);
    SeedSingleTabTree(*db, "win0", /*tab_id=*/1);
    SeedSingleTabTree(*db, "win1", /*tab_id=*/2);

    auto* tx = db->CreateTransaction();
    ASSERT_NE(tx, nullptr);
    ASSERT_TRUE(
        db->SaveDivergentNode(tx, StorageId::Create(), "win0", false, {}));
    ASSERT_TRUE(db->CloseTransaction(tx));

    db->ClearAllNodes();
    EXPECT_EQ(db->CountTabsForWindow("win0", false), 0);
    EXPECT_EQ(db->CountTabsForWindow("win1", false), 0);
  }
  sql::Database raw_db(sql::test::kTestTag);
  ASSERT_TRUE(raw_db.Open(DatabasePath()));
  ExpectTableRowCount(raw_db, "nodes", 0u);
  ExpectTableRowCount(raw_db, "divergent_nodes", 1u);
}

TEST_F(TabStateStorageDatabaseTest, CountTabsForWindow_CountsOnlyTabNodes) {
  auto db = CreateInitializedDatabase();
  ASSERT_NE(db, nullptr);
  SeedSingleTabTree(*db, "win0", /*tab_id=*/1);
  SeedSingleTabTree(*db, "win1", /*tab_id=*/2);
  auto* tx = db->CreateTransaction();
  ASSERT_NE(tx, nullptr);
  ASSERT_TRUE(db->SaveNode(tx, StorageId::Create(), "win0", false,
                           TabStorageType::kTab, SerializeTabStatePayload(3),
                           {}));
  ASSERT_TRUE(db->CloseTransaction(tx));

  EXPECT_EQ(db->CountTabsForWindow("win0", false), 2);
  EXPECT_EQ(db->CountTabsForWindow("win0", true), 0);
  EXPECT_EQ(db->CountTabsForWindow("win1", false), 1);
}

TEST_F(TabStateStorageDatabaseTest,
       TransactionRollbackAndUninitialized_DoNotPersistOrOpen) {
  TabStateStorageDatabase uninitialized(
      CreateDatabaseConnection(temp_dir_.GetPath()),
      /*support_off_the_record_data=*/false);
  EXPECT_EQ(uninitialized.CreateTransaction(), nullptr);

  auto db = CreateInitializedDatabase();
  ASSERT_NE(db, nullptr);
  auto* tx = db->CreateTransaction();
  ASSERT_NE(tx, nullptr);
  ASSERT_TRUE(db->SaveNode(tx, StorageId::Create(), "win0", false,
                           TabStorageType::kTab, SerializeTabStatePayload(55),
                           {}));
  tx->MarkFailed();
  EXPECT_FALSE(db->CloseTransaction(tx));
  EXPECT_EQ(db->CountTabsForWindow("win0", false), 0);
}

TEST_F(TabStateStorageDatabaseTest,
       Initialize_NodesWithoutMetaTable_RazesAndRecreatesSchema) {
  CreateLegacyNodesTableWithOneTab();

  {
    auto db = CreateInitializedDatabase();
    ASSERT_NE(db, nullptr);
    EXPECT_EQ(db->CountTabsForWindow("win0", false), 0);
  }
  sql::Database raw_db(sql::test::kTestTag);
  ASSERT_TRUE(raw_db.Open(DatabasePath()));
  EXPECT_TRUE(raw_db.DoesTableExist("nodes"));
  EXPECT_TRUE(raw_db.DoesTableExist("divergent_nodes"));
  EXPECT_TRUE(sql::MetaTable::DoesTableExist(&raw_db));
  sql::InitializedMetaTable meta(raw_db);
  EXPECT_EQ(meta.GetVersionNumber(), 4);
  EXPECT_EQ(meta.GetCompatibleVersionNumber(), 3);
  ExpectTableRowCount(raw_db, "nodes", 0u);
}

TEST_F(TabStateStorageDatabaseTest,
       Initialize_UpgradesV3SchemaAndRazesIncompatibleV2Schema) {
  CreateLegacyNodesTableWithOneTab();
  {
    sql::Database raw_db(sql::test::kTestTag);
    ASSERT_TRUE(raw_db.Open(DatabasePath()));
    sql::MetaTable meta;
    ASSERT_TRUE(meta.Init(&raw_db, /*version=*/3, /*compatible_version=*/3));
  }

  {
    auto db = CreateInitializedDatabase();
    ASSERT_NE(db, nullptr);
    EXPECT_EQ(db->CountTabsForWindow("win0", false), 1);
  }
  {
    sql::Database raw_db(sql::test::kTestTag);
    ASSERT_TRUE(raw_db.Open(DatabasePath()));
    EXPECT_TRUE(raw_db.DoesTableExist("divergent_nodes"));
    EXPECT_EQ(sql::InitializedMetaTable(raw_db).GetVersionNumber(), 4);
    ASSERT_TRUE(sql::InitializedMetaTable(raw_db).SetVersionNumber(2));
  }

  auto razed_db = CreateInitializedDatabase();
  ASSERT_NE(razed_db, nullptr);
  EXPECT_EQ(razed_db->CountTabsForWindow("win0", false), 0);
}

TEST_F(TabStateStorageDatabaseTest,
       Initialize_BrandNewDatabase_StampsClientVersionAndPreservesNodes) {
  {
    auto db = CreateInitializedDatabase(
        /*support_off_the_record_data=*/false, kTestClientVersion);
    ASSERT_NE(db, nullptr);
    SeedSampleNodes(db.get());
  }

  VerifyDatabaseState(/*expected_node_count=*/1u);

  {
    auto db = CreateInitializedDatabase(
        /*support_off_the_record_data=*/false, kTestClientVersion);
    ASSERT_NE(db, nullptr);
    EXPECT_EQ(db->CountTabsForWindow("win0", /*is_off_the_record=*/false), 1);
  }

  VerifyDatabaseState(/*expected_node_count=*/1u);
}

TEST_F(TabStateStorageDatabaseTest,
       Initialize_ExistingDatabaseWithoutClientVersion_RazesAndStampsVersion) {
  {
    auto db = CreateInitializedDatabase(
        /*support_off_the_record_data=*/false, kTestClientVersion);
    ASSERT_NE(db, nullptr);
    SeedSampleNodes(db.get());
  }

  {
    sql::Database raw_db(sql::test::kTestTag);
    ASSERT_TRUE(raw_db.Open(DatabasePath()));
    ASSERT_TRUE(sql::InitializedMetaTable(raw_db).DeleteKey(kClientVersionKey));
  }
  VerifyDatabaseState(/*expected_node_count=*/1u,
                      /*expected_client_version=*/std::nullopt);

  {
    auto db = CreateInitializedDatabase(
        /*support_off_the_record_data=*/false, kTestClientVersion);
    ASSERT_NE(db, nullptr);
    EXPECT_EQ(db->CountTabsForWindow("win0", /*is_off_the_record=*/false), 0);
  }

  VerifyDatabaseState(/*expected_node_count=*/0u);
}

TEST_F(
    TabStateStorageDatabaseTest,
    Initialize_ExistingDatabaseWithStaleClientVersion_RazesAndStampsVersion) {
  {
    auto db = CreateInitializedDatabase(
        /*support_off_the_record_data=*/false, kTestClientVersion);
    ASSERT_NE(db, nullptr);
    SeedSampleNodes(db.get());
  }

  {
    sql::Database raw_db(sql::test::kTestTag);
    ASSERT_TRUE(raw_db.Open(DatabasePath()));
    ASSERT_TRUE(sql::InitializedMetaTable(raw_db).SetValue(
        kClientVersionKey, kTestClientVersion - 1));
  }

  {
    auto db = CreateInitializedDatabase(
        /*support_off_the_record_data=*/false, kTestClientVersion);
    ASSERT_NE(db, nullptr);
    EXPECT_EQ(db->CountTabsForWindow("win0", /*is_off_the_record=*/false), 0);
  }

  VerifyDatabaseState(/*expected_node_count=*/0u);
}

TEST_F(
    TabStateStorageDatabaseTest,
    Initialize_ExistingDatabaseWithFutureClientVersion_RazesAndStampsVersion) {
  {
    auto db = CreateInitializedDatabase(
        /*support_off_the_record_data=*/false, kTestClientVersion);
    ASSERT_NE(db, nullptr);
    SeedSampleNodes(db.get());
  }

  {
    sql::Database raw_db(sql::test::kTestTag);
    ASSERT_TRUE(raw_db.Open(DatabasePath()));
    ASSERT_TRUE(sql::InitializedMetaTable(raw_db).SetValue(
        kClientVersionKey, kTestClientVersion + 1));
  }

  {
    auto db = CreateInitializedDatabase(
        /*support_off_the_record_data=*/false, kTestClientVersion);
    ASSERT_NE(db, nullptr);
    EXPECT_EQ(db->CountTabsForWindow("win0", /*is_off_the_record=*/false), 0);
  }

  VerifyDatabaseState(/*expected_node_count=*/0u);
}

TEST_F(
    TabStateStorageDatabaseTest,
    Initialize_NoExpectedClientVersion_PreservesExistingDatabaseWithoutStamping) {
  {
    auto db = CreateInitializedDatabase(
        /*support_off_the_record_data=*/false, std::nullopt);
    ASSERT_NE(db, nullptr);
    SeedSampleNodes(db.get());
  }
  VerifyDatabaseState(/*expected_node_count=*/1u,
                      /*expected_client_version=*/std::nullopt);

  {
    auto db = CreateInitializedDatabase(
        /*support_off_the_record_data=*/false, std::nullopt);
    ASSERT_NE(db, nullptr);
    EXPECT_EQ(db->CountTabsForWindow("win0", /*is_off_the_record=*/false), 1);
  }
  VerifyDatabaseState(/*expected_node_count=*/1u,
                      /*expected_client_version=*/std::nullopt);

  {
    sql::Database raw_db(sql::test::kTestTag);
    ASSERT_TRUE(raw_db.Open(DatabasePath()));
    ASSERT_TRUE(sql::InitializedMetaTable(raw_db).SetValue(
        kClientVersionKey, kTestClientVersion + 99));
  }

  {
    auto db = CreateInitializedDatabase(
        /*support_off_the_record_data=*/false, std::nullopt);
    ASSERT_NE(db, nullptr);
    EXPECT_EQ(db->CountTabsForWindow("win0", /*is_off_the_record=*/false), 1);
  }
  VerifyDatabaseState(/*expected_node_count=*/1u,
                      /*expected_client_version=*/kTestClientVersion + 99);
}

TEST_F(TabStateStorageDatabaseTest,
       RunWithRetry_PrepareFailureOnLockedUncachedStatements_FailsGracefully) {
  {
    auto seed_db = CreateInitializedDatabase();
    ASSERT_NE(seed_db, nullptr);
    SeedSingleTabTree(*seed_db, "test_window", /*tab_id=*/42);
    auto* tx = seed_db->CreateTransaction();
    ASSERT_NE(tx, nullptr);
    ASSERT_TRUE(seed_db->SaveDivergentNode(
        tx, StorageId::Create(), "test_window",
        /*is_off_the_record=*/false, SerializeChildrenIds({})));
    ASSERT_TRUE(seed_db->CloseTransaction(tx));
  }

  auto connection = std::make_unique<StorageDatabaseConnection>(
      DatabasePath(), sql::DatabaseOptions().set_exclusive_locking(false),
      sql::Database::Tag("TabStateStorage"));
  StorageDatabaseConnection* conn = connection.get();
  TabStateStorageDatabase db(std::move(connection),
                             /*support_off_the_record_data=*/false);
  ASSERT_TRUE(db.Initialize());

  sql::Database locking_db(sql::DatabaseOptions().set_exclusive_locking(false),
                           sql::test::kTestTag);
  ASSERT_TRUE(locking_db.Open(DatabasePath()));
  ASSERT_TRUE(locking_db.Execute("BEGIN EXCLUSIVE"));
  ASSERT_NE(conn->db(), nullptr);
  ASSERT_TRUE(conn->db()->Execute("PRAGMA writable_schema=RESET"));
  EXPECT_FALSE(conn->db()->IsSQLValid("SELECT 1 FROM nodes"));

  LoadedWindowNodes loaded = LoadWindowNodes(db, "test_window");
  ASSERT_NE(loaded.data, nullptr);
  EXPECT_TRUE(loaded.data->GetLoadedTabs().empty());
  ASSERT_EQ(loaded.data->GetLoadingContext().warnings().size(), 1u);
  EXPECT_EQ(loaded.data->GetLoadingContext().warnings()[0].status,
            StorageLoadWarningCode::kDatabaseError);

  EXPECT_EQ(0, db.CountTabsForWindow("test_window",
                                     /*is_off_the_record=*/false));
  EXPECT_FALSE(db.ClearAllWindowsExcept({"other_window"}));
  db.ClearWindow("test_window");
  db.ClearDivergenceWindow("test_window");
  db.ClearAllNodes();
  db.ClearAllDivergentNodes();
#if defined(NDEBUG)
  db.PrintAll();
#endif

  ASSERT_TRUE(locking_db.Execute("COMMIT"));
  locking_db.Close();

  EXPECT_EQ(1, db.CountTabsForWindow("test_window",
                                     /*is_off_the_record=*/false));
  {
    sql::Database check_db(sql::DatabaseOptions().set_exclusive_locking(false),
                           sql::test::kTestTag);
    ASSERT_TRUE(check_db.Open(DatabasePath()));
    ExpectTableRowCount(check_db, "divergent_nodes", 1u);
  }

  LoadedWindowNodes reloaded = LoadWindowNodes(db, "test_window");
  ASSERT_NE(reloaded.data, nullptr);
  EXPECT_TRUE(reloaded.data->GetLoadingContext().warnings().empty());
  EXPECT_EQ(reloaded.data->GetLoadedTabs().size(), 1u);
}

TEST_F(TabStateStorageDatabaseTest,
       ClearAllWindowsExcept_MissingDivergentTable_ReturnsFalseAndRollsBack) {
  {
    auto seed_db = CreateInitializedDatabase();
    ASSERT_NE(seed_db, nullptr);
    SeedSingleTabTree(*seed_db, "drop_window", /*tab_id=*/11);
    SeedSingleTabTree(*seed_db, "keep_window", /*tab_id=*/12);
  }

  auto connection = std::make_unique<StorageDatabaseConnection>(
      DatabasePath(), sql::DatabaseOptions().set_exclusive_locking(false),
      sql::Database::Tag("TabStateStorage"));
  TabStateStorageDatabase db(std::move(connection),
                             /*support_off_the_record_data=*/false);
  ASSERT_TRUE(db.Initialize());

  sql::Database helper_db(sql::DatabaseOptions().set_exclusive_locking(false),
                          sql::test::kTestTag);
  ASSERT_TRUE(helper_db.Open(DatabasePath()));
  ASSERT_TRUE(helper_db.Execute("DROP TABLE divergent_nodes"));
  helper_db.Close();

  EXPECT_FALSE(db.ClearAllWindowsExcept({"keep_window"}));
  EXPECT_EQ(1, db.CountTabsForWindow("drop_window",
                                     /*is_off_the_record=*/false));
  EXPECT_EQ(1, db.CountTabsForWindow("keep_window",
                                     /*is_off_the_record=*/false));
}

TEST_F(TabStateStorageDatabaseTest,
       TransactionScopedMethods_PrepareFailureOnLockedDatabase_ReturnFalse) {
  {
    auto seed_db = CreateInitializedDatabase();
    ASSERT_NE(seed_db, nullptr);
    SeedSingleTabTree(*seed_db, "test_window", /*tab_id=*/42);
  }

  auto connection = std::make_unique<StorageDatabaseConnection>(
      DatabasePath(), sql::DatabaseOptions().set_exclusive_locking(false),
      sql::Database::Tag("TabStateStorage"));
  StorageDatabaseConnection* conn = connection.get();
  TabStateStorageDatabase db(std::move(connection),
                             /*support_off_the_record_data=*/false);
  ASSERT_TRUE(db.Initialize());

  sql::Database locking_db(sql::DatabaseOptions().set_exclusive_locking(false),
                           sql::test::kTestTag);
  ASSERT_TRUE(locking_db.Open(DatabasePath()));
  ASSERT_TRUE(locking_db.Execute("BEGIN EXCLUSIVE"));

  auto* tx = db.CreateTransaction();
  ASSERT_NE(tx, nullptr);
  ASSERT_NE(conn->db(), nullptr);
  ASSERT_TRUE(conn->db()->Execute("PRAGMA writable_schema=RESET"));
  EXPECT_FALSE(conn->db()->IsSQLValid("SELECT 1 FROM nodes"));

  const StorageId id = StorageId::Create();
  EXPECT_FALSE(db.SaveNode(tx, id, "test_window", /*is_off_the_record=*/false,
                           TabStorageType::kTab, SerializeTabStatePayload(1),
                           {}));
  EXPECT_FALSE(db.SaveNodePayload(tx, id, "test_window",
                                  /*is_off_the_record=*/false,
                                  SerializeTabStatePayload(2)));
  EXPECT_FALSE(db.SaveNodeChildren(tx, id, SerializeChildrenIds({})));
  EXPECT_FALSE(db.SaveDivergentNode(tx, id, "test_window",
                                    /*is_off_the_record=*/false,
                                    SerializeChildrenIds({})));
  EXPECT_FALSE(db.RemoveNode(tx, id));
  EXPECT_FALSE(db.ClearDivergentNodesForWindow(tx, "test_window",
                                               /*is_off_the_record=*/false));
  EXPECT_FALSE(db.ClearNodesForWindowExcept(tx, "test_window",
                                            /*is_off_the_record=*/false, {}));
  EXPECT_FALSE(db.ClearNodesForWindowExcept(tx, "test_window",
                                            /*is_off_the_record=*/false, {id}));

  ASSERT_TRUE(locking_db.Execute("COMMIT"));
  locking_db.Close();

  tx->MarkFailed();
  EXPECT_FALSE(db.CloseTransaction(tx));
  EXPECT_EQ(1, db.CountTabsForWindow("test_window",
                                     /*is_off_the_record=*/false));
}

}  // namespace
}  // namespace tabs
