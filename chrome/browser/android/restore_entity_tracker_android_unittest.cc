// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/restore_entity_tracker_android.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "base/token.h"
#include "chrome/browser/tab/protocol/children.pb.h"
#include "chrome/browser/tab/protocol/tab_group_collection_state.pb.h"
#include "chrome/browser/tab/protocol/tab_state.pb.h"
#include "chrome/browser/tab/protocol/tab_strip_collection_state.pb.h"
#include "chrome/browser/tab/storage_database_connection.h"
#include "chrome/browser/tab/storage_id.h"
#include "chrome/browser/tab/storage_loaded_data.h"
#include "chrome/browser/tab/tab_state_storage_database.h"
#include "chrome/browser/tab/tab_storage_type.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/mock_tab_group.h"
#include "components/tabs/public/pinned_tab_collection.h"
#include "components/tabs/public/tab_collection.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_group_tab_collection.h"
#include "components/tabs/public/tab_strip_collection.h"
#include "components/tabs/public/unpinned_tab_collection.h"
#include "sql/database.h"
#include "sql/test/test_helpers.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace tabs {
namespace {

std::vector<uint8_t> SerializeChildren(const std::vector<StorageId>& ids) {
  tabs_pb::Children proto;
  for (const auto& id : ids) {
    StorageIdToTokenProto(id, proto.add_storage_id());
  }
  std::vector<uint8_t> bytes(proto.ByteSizeLong());
  proto.SerializeToArray(bytes.data(), bytes.size());
  return bytes;
}

std::vector<uint8_t> SerializeTabState(int tab_id) {
  tabs_pb::TabState proto;
  proto.set_tab_id(tab_id);
  std::vector<uint8_t> bytes(proto.ByteSizeLong());
  proto.SerializeToArray(bytes.data(), bytes.size());
  return bytes;
}

std::vector<uint8_t> SerializeTabStripState(StorageId active_id) {
  tabs_pb::TabStripCollectionState proto;
  StorageIdToTokenProto(active_id, proto.mutable_active_tab_storage_id());
  std::vector<uint8_t> bytes(proto.ByteSizeLong());
  proto.SerializeToArray(bytes.data(), bytes.size());
  return bytes;
}

std::vector<uint8_t> SerializeGroupState(const base::Token& group_id) {
  tabs_pb::TabGroupCollectionState proto;
  proto.set_group_id_high(group_id.high());
  proto.set_group_id_low(group_id.low());
  proto.set_title("Work");
  proto.set_color(1);
  proto.set_is_collapsed(false);
  std::vector<uint8_t> bytes(proto.ByteSizeLong());
  proto.SerializeToArray(bytes.data(), bytes.size());
  return bytes;
}

void SetupGroupFactory(MockTabGroupFactory& group_factory) {
  ON_CALL(group_factory, Create)
      .WillByDefault([](TabGroupTabCollection* collection,
                        const tab_groups::TabGroupId& id,
                        const tab_groups::TabGroupVisualData& visual_data) {
        return std::make_unique<MockTabGroup>(collection, id, visual_data);
      });
}

void SeedCorruptDivergentDatabase(const base::FilePath& db_path,
                                  const base::Token& group_token,
                                  StorageId tab_id,
                                  bool include_corrupt_tab) {
  StorageId root_id = StorageId::Create();
  StorageId pinned_id = StorageId::Create();
  StorageId unpinned_id = StorageId::Create();
  StorageId group_id = StorageId::Create();
  StorageId corrupt_tab_id = StorageId::Create();

  std::vector<StorageId> unpinned_children = {group_id};
  if (include_corrupt_tab) {
    unpinned_children.push_back(corrupt_tab_id);
  }

  {
    auto connection = std::make_unique<StorageDatabaseConnection>(
        db_path, sql::DatabaseOptions(), sql::Database::Tag("TabStateStorage"));
    TabStateStorageDatabase db(std::move(connection),
                               /*support_off_the_record_data=*/false);
    ASSERT_TRUE(db.Initialize());

    auto* tx = db.CreateTransaction();
    ASSERT_NE(tx, nullptr);
    ASSERT_TRUE(db.SaveNode(tx, root_id, "test_window", false,
                            TabStorageType::kTabStrip,
                            SerializeTabStripState(tab_id),
                            SerializeChildren({pinned_id, unpinned_id})));
    ASSERT_TRUE(db.SaveNode(tx, pinned_id, "test_window", false,
                            TabStorageType::kPinned, {},
                            SerializeChildren({})));
    ASSERT_TRUE(db.SaveNode(tx, unpinned_id, "test_window", false,
                            TabStorageType::kUnpinned, {},
                            SerializeChildren(unpinned_children)));
    ASSERT_TRUE(db.SaveNode(
        tx, group_id, "test_window", false, TabStorageType::kGroup,
        SerializeGroupState(group_token), SerializeChildren({tab_id})));
    ASSERT_TRUE(db.SaveNode(tx, tab_id, "test_window", false,
                            TabStorageType::kTab, SerializeTabState(42), {}));
    if (include_corrupt_tab) {
      // Unparsable protobuf payload emits kParseError while scanning `nodes`
      // before the query reaches the corrupt `divergent_nodes` index.
      ASSERT_TRUE(db.SaveNode(tx, corrupt_tab_id, "test_window", false,
                              TabStorageType::kTab, {0xFF, 0xFF, 0xFF, 0xFF},
                              {}));
    }
    ASSERT_TRUE(db.SaveDivergentNode(tx, StorageId::Create(), "test_window",
                                     false, SerializeChildren({})));
    ASSERT_TRUE(db.CloseTransaction(tx));
  }

  ASSERT_TRUE(
      sql::test::CorruptIndexRootPage(db_path, "divergent_nodes_window_index"));
}

TEST(RestoreEntityTrackerAndroidTest,
     LoadRetryWithCorruptDivergentIndexClearsUniqueNodeStateWithoutWarnings) {
  base::test::TaskEnvironment task_environment;
  base::ScopedTempDir db_dir;
  ASSERT_TRUE(db_dir.CreateUniqueTempDir());
  const base::FilePath db_path =
      db_dir.GetPath().Append(FILE_PATH_LITERAL("TabDB"));

  StorageId tab_id = StorageId::Create();
  base::Token group_token = base::Token::CreateRandom();
  SeedCorruptDivergentDatabase(db_path, group_token, tab_id,
                               /*include_corrupt_tab=*/false);

  std::vector<bool> recovery_razed_events;
  auto connection = std::make_unique<StorageDatabaseConnection>(
      db_path, sql::DatabaseOptions(), sql::Database::Tag("TabStateStorage"),
      base::BindLambdaForTesting(
          [&](bool razed) { recovery_razed_events.push_back(razed); }));
  TabStateStorageDatabase recovered_db(std::move(connection),
                                       /*support_off_the_record_data=*/false);
  ASSERT_TRUE(recovered_db.Initialize());

  base::HistogramTester histogram_tester;
  std::vector<StorageId> associated_collection_ids;
  auto tracker = std::make_unique<RestoreEntityTrackerAndroid>(
      base::DoNothing(), base::BindLambdaForTesting(
                             [&](StorageId storage_id, const TabCollection*) {
                               associated_collection_ids.push_back(storage_id);
                             }));
  auto builder = std::make_unique<StorageLoadedData::Builder>(
      "test_window", /*is_off_the_record=*/false, std::move(tracker));

  std::unique_ptr<StorageLoadedData> data = recovered_db.LoadAllNodes(
      "test_window", /*is_off_the_record=*/false, std::move(builder));
  EXPECT_EQ(recovery_razed_events, std::vector<bool>{false});
  ASSERT_NE(data, nullptr);
  EXPECT_TRUE(data->GetLoadingContext().warnings().empty());
  histogram_tester.ExpectTotalCount("Tabs.TabStateStore.LoadWarning", 0);
  ASSERT_EQ(data->GetLoadedTabs().size(), 1u);
  EXPECT_EQ(data->GetLoadedTabs()[0].tab_id(), 42);
  EXPECT_EQ(data->GetLoadedGroups().size(), 1u);

  auto* loaded_tracker =
      static_cast<RestoreEntityTrackerAndroid*>(data->GetTracker());
  ASSERT_NE(loaded_tracker, nullptr);
  EXPECT_FALSE(loaded_tracker->HasNothingToAssociate());
  EXPECT_EQ(loaded_tracker->GetStorageIdForTab(42), tab_id);

  MockTabGroupFactory group_factory(nullptr);
  SetupGroupFactory(group_factory);

  TabStripCollection tab_strip;
  TabGroupTabCollection group(group_factory,
                              tab_groups::TabGroupId::FromRawToken(group_token),
                              tab_groups::TabGroupVisualData());

  EXPECT_TRUE(loaded_tracker->AssociateCollection(&tab_strip));
  EXPECT_TRUE(
      loaded_tracker->AssociateCollection(tab_strip.pinned_collection()));
  EXPECT_TRUE(
      loaded_tracker->AssociateCollection(tab_strip.unpinned_collection()));
  EXPECT_TRUE(loaded_tracker->AssociateCollection(&group));
  EXPECT_EQ(associated_collection_ids.size(), 4u);
  EXPECT_TRUE(
      loaded_tracker->HasCollectionBeenAssociated(tab_strip.GetHandle()));
  EXPECT_TRUE(loaded_tracker->HasCollectionBeenAssociated(group.GetHandle()));
}

TEST(RestoreEntityTrackerAndroidTest,
     LoadUnrecoverableMidQueryFailureResetsTrackerAndDiscardsAttemptWarnings) {
  base::test::TaskEnvironment task_environment;
  base::ScopedTempDir db_dir;
  ASSERT_TRUE(db_dir.CreateUniqueTempDir());
  const base::FilePath db_path =
      db_dir.GetPath().Append(FILE_PATH_LITERAL("TabDB"));

  StorageId tab_id = StorageId::Create();
  base::Token group_token = base::Token::CreateRandom();
  SeedCorruptDivergentDatabase(db_path, group_token, tab_id,
                               /*include_corrupt_tab=*/true);

  std::vector<bool> recovery_razed_events;
  auto connection = std::make_unique<StorageDatabaseConnection>(
      db_path, sql::DatabaseOptions().set_exclusive_locking(false),
      sql::Database::Tag("TabStateStorage"),
      base::BindLambdaForTesting(
          [&](bool razed) { recovery_razed_events.push_back(razed); }));
  TabStateStorageDatabase recovered_db(std::move(connection),
                                       /*support_off_the_record_data=*/false);
  ASSERT_TRUE(recovered_db.Initialize());

  sql::Database helper_db(sql::DatabaseOptions().set_exclusive_locking(false),
                          sql::test::kTestTag);
  ASSERT_TRUE(helper_db.Open(db_path));
  ASSERT_TRUE(helper_db.Execute("DELETE FROM meta WHERE key = 'version'"));
  helper_db.Close();

  base::HistogramTester histogram_tester;
  std::vector<StorageId> associated_collection_ids;
  auto tracker = std::make_unique<RestoreEntityTrackerAndroid>(
      base::DoNothing(), base::BindLambdaForTesting(
                             [&](StorageId storage_id, const TabCollection*) {
                               associated_collection_ids.push_back(storage_id);
                             }));
  auto builder = std::make_unique<StorageLoadedData::Builder>(
      "test_window", /*is_off_the_record=*/false, std::move(tracker));

  std::unique_ptr<StorageLoadedData> data = recovered_db.LoadAllNodes(
      "test_window", /*is_off_the_record=*/false, std::move(builder));
  EXPECT_EQ(recovery_razed_events, std::vector<bool>{true});
  ASSERT_NE(data, nullptr);
  EXPECT_TRUE(data->GetLoadedTabs().empty());
  EXPECT_TRUE(data->GetLoadedGroups().empty());
  ASSERT_EQ(data->GetLoadingContext().warnings().size(), 1u);
  EXPECT_EQ(data->GetLoadingContext().warnings()[0].status,
            StorageLoadWarningCode::kDatabaseError);
  histogram_tester.ExpectBucketCount("Tabs.TabStateStore.LoadWarning",
                                     StorageLoadWarningCode::kParseError, 0);
  histogram_tester.ExpectBucketCount("Tabs.TabStateStore.LoadWarning",
                                     StorageLoadWarningCode::kDatabaseError, 1);

  auto* loaded_tracker =
      static_cast<RestoreEntityTrackerAndroid*>(data->GetTracker());
  ASSERT_NE(loaded_tracker, nullptr);
  EXPECT_TRUE(loaded_tracker->HasNothingToAssociate());
  EXPECT_FALSE(loaded_tracker->GetStorageIdForTab(42).has_value());

  MockTabGroupFactory group_factory(nullptr);
  SetupGroupFactory(group_factory);

  TabStripCollection tab_strip;
  TabGroupTabCollection group(group_factory,
                              tab_groups::TabGroupId::FromRawToken(group_token),
                              tab_groups::TabGroupVisualData());
  EXPECT_FALSE(loaded_tracker->AssociateCollection(&tab_strip));
  EXPECT_FALSE(
      loaded_tracker->AssociateCollection(tab_strip.pinned_collection()));
  EXPECT_FALSE(
      loaded_tracker->AssociateCollection(tab_strip.unpinned_collection()));
  EXPECT_FALSE(loaded_tracker->AssociateCollection(&group));
  EXPECT_TRUE(associated_collection_ids.empty());
}

}  // namespace
}  // namespace tabs
