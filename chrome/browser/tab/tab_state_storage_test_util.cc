// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/tab/tab_state_storage_test_util.h"

#include <optional>
#include <utility>

#include "chrome/browser/tab/protocol/children.pb.h"
#include "chrome/browser/tab/protocol/tab_state.pb.h"
#include "chrome/browser/tab/protocol/tab_strip_collection_state.pb.h"
#include "sql/database.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace tabs {
namespace {

template <typename Proto>
std::vector<uint8_t> SerializeProto(const Proto& proto) {
  std::vector<uint8_t> bytes(proto.ByteSizeLong());
  proto.SerializeToArray(bytes.data(), bytes.size());
  return bytes;
}

}  // namespace

TestRestoreEntityTracker::TestRestoreEntityTracker() = default;
TestRestoreEntityTracker::~TestRestoreEntityTracker() = default;

void TestRestoreEntityTracker::SetLoadingContext(
    StorageLoadingContext* context) {}

void TestRestoreEntityTracker::Reset(base::PassKey<TabStateStorageDatabase>) {
  registered_collection_children_.clear();
}

void TestRestoreEntityTracker::RegisterCollection(
    StorageId storage_id,
    TabStorageType type,
    const tabs_pb::Children& children,
    std::optional<base::Token> collection_specific_id,
    base::PassKey<TabStateStorageDatabase>) {
  std::vector<StorageId> child_ids;
  child_ids.reserve(children.storage_id_size());
  for (const auto& token_proto : children.storage_id()) {
    child_ids.push_back(StorageIdFromTokenProto(token_proto));
  }
  registered_collection_children_[storage_id] = std::move(child_ids);
}

void TestRestoreEntityTracker::RegisterTab(
    StorageId storage_id,
    const tabs_pb::TabState& tab_state,
    base::PassKey<TabStateStorageDatabase>) {}

bool TestRestoreEntityTracker::AssociateTab(const TabInterface* tab) {
  return true;
}

bool TestRestoreEntityTracker::AssociateCollection(
    const TabCollection* collection) {
  return true;
}

bool TestRestoreEntityTracker::HasTabBeenAssociated(const TabInterface* tab) {
  return true;
}

bool TestRestoreEntityTracker::HasCollectionBeenAssociated(
    TabCollection::Handle handle) {
  return true;
}

bool TestRestoreEntityTracker::HasNothingToAssociate() {
  return true;
}

std::vector<StorageId> TestRestoreEntityTracker::GetRegisteredChildren(
    StorageId id) const {
  auto it = registered_collection_children_.find(id);
  return it != registered_collection_children_.end() ? it->second
                                                     : std::vector<StorageId>{};
}

bool TestRestoreEntityTracker::HasRegisteredCollection(StorageId id) const {
  return registered_collection_children_.contains(id);
}

size_t TestRestoreEntityTracker::registered_collection_count() const {
  return registered_collection_children_.size();
}

base::FilePath GetTabDbPath(const base::FilePath& profile_path) {
  return profile_path.Append(FILE_PATH_LITERAL("Tabs"))
      .Append(FILE_PATH_LITERAL("TabDB"));
}

std::unique_ptr<StorageDatabaseConnection> CreateDatabaseConnection(
    const base::FilePath& profile_path,
    StorageDatabaseConnection::OnRecoveryCallback on_recovery) {
  return std::make_unique<StorageDatabaseConnection>(
      GetTabDbPath(profile_path), sql::DatabaseOptions(),
      sql::Database::Tag("TabStateStorage"), std::move(on_recovery));
}

std::unique_ptr<TabStateStorageDatabase> CreateInitializedDatabase(
    const base::FilePath& profile_path,
    bool support_off_the_record_data,
    std::optional<int> expected_client_version) {
  auto db = std::make_unique<TabStateStorageDatabase>(
      CreateDatabaseConnection(profile_path), support_off_the_record_data,
      expected_client_version);
  if (!db->Initialize()) {
    ADD_FAILURE() << "Failed to initialize TabStateStorageDatabase.";
    return nullptr;
  }
  return db;
}

std::vector<uint8_t> SerializeChildrenIds(const std::vector<StorageId>& ids) {
  tabs_pb::Children proto;
  for (const auto& id : ids) {
    StorageIdToTokenProto(id, proto.add_storage_id());
  }
  return SerializeProto(proto);
}

std::vector<uint8_t> SerializeTabStatePayload(int tab_id) {
  tabs_pb::TabState proto;
  proto.set_tab_id(tab_id);
  return SerializeProto(proto);
}

std::vector<uint8_t> SerializeTabStripPayload(
    std::optional<StorageId> active_id) {
  tabs_pb::TabStripCollectionState proto;
  if (active_id) {
    StorageIdToTokenProto(*active_id, proto.mutable_active_tab_storage_id());
  }
  return SerializeProto(proto);
}

SeededTabTree SeedSingleTabTree(TabStateStorageDatabase& db,
                                std::string_view window_tag,
                                int tab_id,
                                bool is_off_the_record) {
  SeededTabTree tree = {
      .root_id = StorageId::Create(),
      .unpinned_id = StorageId::Create(),
      .tab_id = StorageId::Create(),
  };
  auto* tx = db.CreateTransaction();
  EXPECT_NE(tx, nullptr);
  if (!tx) {
    return {};
  }
  EXPECT_TRUE(db.SaveNode(tx, tree.root_id, window_tag, is_off_the_record,
                          TabStorageType::kTabStrip,
                          SerializeTabStripPayload(tree.tab_id),
                          SerializeChildrenIds({tree.unpinned_id})));
  EXPECT_TRUE(db.SaveNode(tx, tree.unpinned_id, window_tag, is_off_the_record,
                          TabStorageType::kUnpinned, {},
                          SerializeChildrenIds({tree.tab_id})));
  EXPECT_TRUE(db.SaveNode(tx, tree.tab_id, window_tag, is_off_the_record,
                          TabStorageType::kTab,
                          SerializeTabStatePayload(tab_id), {}));
  EXPECT_TRUE(db.CloseTransaction(tx));
  return tree;
}

LoadedWindowNodes LoadWindowNodes(TabStateStorageDatabase& db,
                                  std::string_view window_tag,
                                  bool is_off_the_record) {
  auto loaded_builder = std::make_unique<StorageLoadedData::Builder>(
      window_tag, is_off_the_record,
      std::make_unique<TestRestoreEntityTracker>());
  return {db.LoadAllNodes(window_tag, is_off_the_record,
                          std::move(loaded_builder))};
}

}  // namespace tabs
