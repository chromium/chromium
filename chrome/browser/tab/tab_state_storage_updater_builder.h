// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TAB_TAB_STATE_STORAGE_UPDATER_BUILDER_H_
#define CHROME_BROWSER_TAB_TAB_STATE_STORAGE_UPDATER_BUILDER_H_

#include <initializer_list>
#include <memory>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "chrome/browser/tab/storage_id.h"
#include "chrome/browser/tab/storage_id_mapping.h"
#include "chrome/browser/tab/storage_pending_updates.h"
#include "chrome/browser/tab/storage_update_unit.h"
#include "chrome/browser/tab/tab_state_storage_updater.h"
#include "chrome/browser/tab/tab_storage_packager.h"
#include "chrome/browser/tab/tab_storage_type.h"
#include "components/tabs/public/tab_collection.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"

namespace tabs {

// Builder for TabStateStorageUpdater. Coalesces per-node updates between
// window-level clear barriers for the corresponding table so clears execute in
// exact call order relative to surrounding updates within the same transaction.
class TabStateStorageUpdaterBuilder {
 public:
  TabStateStorageUpdaterBuilder(StorageIdMapping& mapping,
                                TabStoragePackager* packager);
  ~TabStateStorageUpdaterBuilder();

  TabStateStorageUpdaterBuilder(const TabStateStorageUpdaterBuilder&) = delete;
  TabStateStorageUpdaterBuilder& operator=(
      const TabStateStorageUpdaterBuilder&) = delete;

  TabStateStorageUpdaterBuilder(TabStateStorageUpdaterBuilder&&);
  TabStateStorageUpdaterBuilder& operator=(TabStateStorageUpdaterBuilder&&);

  void SaveNode(StorageId id,
                std::string window_tag,
                bool is_off_the_record,
                TabStorageType type,
                TabCollectionNodeHandle handle);
  void SaveNodePayload(StorageId id, TabCollectionNodeHandle handle);
  // Use a pointer instead of a handle, since converting back to a pointer can
  // be slow.
  void SaveChildren(StorageId id, const TabCollection* collection);
  void SaveDivergentChildren(StorageId id, const TabCollection* collection);
  void RemoveNode(StorageId id);
  // Window-level clear operations act as ordering barriers for their target
  // table: buffered updates for that table (`divergent_nodes` for
  // ClearDivergentNodesForWindow, `nodes` for ClearNodesForWindowExcept) are
  // flushed first, then the clear runs, and subsequent updates for that table
  // run after the clear within the same transaction.
  void ClearDivergentNodesForWindow(std::string window_tag,
                                    bool is_off_the_record);
  void ClearNodesForWindowExcept(std::string window_tag,
                                 bool is_off_the_record,
                                 std::vector<StorageId> ids);
  void AddCallback(base::OnceClosure callback);

  // Returns the UnitType of each committed and buffered update awaiting
  // Build().
  std::vector<UnitType> GetPendingUnitTypes() const;

  std::unique_ptr<TabStateStorageUpdater> Build();

 private:
  using PendingUpdateMap =
      absl::flat_hash_map<StorageId, std::unique_ptr<StoragePendingUpdate>>;

  // Returns true if an update for `id` exists and its type is one of `types`.
  bool ContainsUpdateWithAnyType(StorageId id,
                                 std::initializer_list<UnitType> types);
  // Helper to squash save payload and save children updates into a single save
  // node update.
  void SquashIntoSaveNode(StorageId id, const TabCollection* collection);
  // Materializes buffered updates in `pending_updates` into
  // `committed_updates_` and clears `pending_updates` to preserve barrier
  // ordering.
  void FlushPendingUpdates(PendingUpdateMap& pending_updates);

  raw_ref<StorageIdMapping> mapping_;
  raw_ptr<TabStoragePackager> packager_;
  PendingUpdateMap update_for_id_;
  PendingUpdateMap divergence_update_for_id_;
  std::vector<std::unique_ptr<StorageUpdateUnit>> committed_updates_;
  std::vector<base::OnceClosure> callbacks_;
};

}  // namespace tabs

#endif  // CHROME_BROWSER_TAB_TAB_STATE_STORAGE_UPDATER_BUILDER_H_
