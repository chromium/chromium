// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TAB_TAB_STATE_STORAGE_TEST_UTIL_H_
#define CHROME_BROWSER_TAB_TAB_STATE_STORAGE_TEST_UTIL_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/callback_helpers.h"
#include "base/token.h"
#include "base/types/pass_key.h"
#include "chrome/browser/tab/restore_entity_tracker.h"
#include "chrome/browser/tab/storage_database_connection.h"
#include "chrome/browser/tab/storage_id.h"
#include "chrome/browser/tab/storage_loaded_data.h"
#include "chrome/browser/tab/tab_state_storage_database.h"
#include "chrome/browser/tab/tab_storage_type.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"

namespace tabs {

// Test RestoreEntityTracker that records registered collections and their
// children without associating real TabInterface/TabCollection instances.
class TestRestoreEntityTracker : public RestoreEntityTracker {
 public:
  TestRestoreEntityTracker();
  ~TestRestoreEntityTracker() override;

  void SetLoadingContext(StorageLoadingContext* context) override;
  void Reset(base::PassKey<TabStateStorageDatabase>) override;
  void RegisterCollection(StorageId storage_id,
                          TabStorageType type,
                          const tabs_pb::Children& children,
                          std::optional<base::Token> collection_specific_id,
                          base::PassKey<TabStateStorageDatabase>) override;
  void RegisterTab(StorageId storage_id,
                   const tabs_pb::TabState& tab_state,
                   base::PassKey<TabStateStorageDatabase>) override;
  bool AssociateTab(const TabInterface* tab) override;
  bool AssociateCollection(const TabCollection* collection) override;
  bool HasTabBeenAssociated(const TabInterface* tab) override;
  bool HasCollectionBeenAssociated(TabCollection::Handle handle) override;
  bool HasNothingToAssociate() override;

  std::vector<StorageId> GetRegisteredChildren(StorageId id) const;
  bool HasRegisteredCollection(StorageId id) const;
  size_t registered_collection_count() const;

 private:
  absl::flat_hash_map<StorageId, std::vector<StorageId>>
      registered_collection_children_;
};

struct LoadedWindowNodes {
  TestRestoreEntityTracker* tracker() const {
    return data ? static_cast<TestRestoreEntityTracker*>(data->GetTracker())
                : nullptr;
  }

  std::unique_ptr<StorageLoadedData> data;
};

struct SeededTabTree {
  StorageId root_id;
  StorageId unpinned_id;
  StorageId tab_id;
};

base::FilePath GetTabDbPath(const base::FilePath& profile_path);

std::unique_ptr<StorageDatabaseConnection> CreateDatabaseConnection(
    const base::FilePath& profile_path,
    StorageDatabaseConnection::OnRecoveryCallback on_recovery =
        base::NullCallback());

std::unique_ptr<TabStateStorageDatabase> CreateInitializedDatabase(
    const base::FilePath& profile_path,
    bool support_off_the_record_data = false,
    std::optional<int> expected_client_version = std::nullopt);

std::vector<uint8_t> SerializeChildrenIds(const std::vector<StorageId>& ids);
std::vector<uint8_t> SerializeTabStatePayload(int tab_id);
std::vector<uint8_t> SerializeTabStripPayload(
    std::optional<StorageId> active_id);

SeededTabTree SeedSingleTabTree(TabStateStorageDatabase& db,
                                std::string_view window_tag,
                                int tab_id,
                                bool is_off_the_record = false);

LoadedWindowNodes LoadWindowNodes(TabStateStorageDatabase& db,
                                  std::string_view window_tag,
                                  bool is_off_the_record = false);

}  // namespace tabs

#endif  // CHROME_BROWSER_TAB_TAB_STATE_STORAGE_TEST_UTIL_H_
