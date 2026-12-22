// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TAB_STORAGE_COLLECTION_SYNCHRONIZER_H_
#define CHROME_BROWSER_TAB_STORAGE_COLLECTION_SYNCHRONIZER_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab/node_hash_cache.h"
#include "chrome/browser/tab/tab_state_storage_service.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_collection_observer.h"
#include "components/tabs/public/tab_interface.h"
#include "components/tabs/public/tab_strip_collection.h"

namespace tabs {

// Provides updates to storage to match the state of a TabStripCollection.
class StorageCollectionSynchronizer {
 public:
  class CollectionSynchronizerObserver : public TabCollectionObserver {
   public:
    // Saves a structural snapshot of the collection tree.
    virtual void SaveStructureSnapshot(bool clear_unused_nodes) = 0;

    virtual void SetSynchronizer(StorageCollectionSynchronizer* synchronizer);

    // Called when the restoration process is cancelled.
    virtual void OnRestoreCancelled();
  };

  StorageCollectionSynchronizer(TabStripCollection* collection,
                                TabStateStorageService* service);
  ~StorageCollectionSynchronizer();

  StorageCollectionSynchronizer(const StorageCollectionSynchronizer&) = delete;
  StorageCollectionSynchronizer& operator=(
      const StorageCollectionSynchronizer&) = delete;

  // Saves an authoritative structural snapshot of the collection tree.
  // Coalesces rapid mutations via a 0ms PostTask. `callback` is invoked only
  // when the snapshot is successfully committed to storage; it is dropped on
  // write failure, missing observer, `CancelRestore()`, synchronizer
  // destruction, or service destruction.
  void SaveStructureSnapshot(bool clear_unused_nodes,
                             base::OnceClosure callback = base::NullCallback());

  // Cancels the restoration process.
  void CancelRestore();

  // Sets the TabCollectionObserver. If an observer is already set, it will be
  // unregistered before the new one is registered.
  void SetCollectionObserver(
      std::unique_ptr<CollectionSynchronizerObserver> new_observer);

  // Returns the cache of collection node hashes used for delta snapshots.
  NodeHashCache& hash_cache() { return hash_cache_; }
  const NodeHashCache& hash_cache() const { return hash_cache_; }

  // Flushes any queued structural snapshot synchronously if one is scheduled.
  void FlushPendingStructureSnapshot();

 private:
  void OnSnapshotWriteComplete(uint64_t snapshot_id,
                               std::vector<base::OnceClosure> callbacks,
                               bool success);

  raw_ptr<TabStripCollection> collection_;
  raw_ptr<TabStateStorageService> service_;
  NodeHashCache hash_cache_;
  std::unique_ptr<CollectionSynchronizerObserver> observer_;

  bool is_snapshot_scheduled_ = false;
  bool pending_clear_unused_nodes_ = false;
  std::vector<base::OnceClosure> pending_callbacks_;
  size_t in_flight_snapshots_ = 0;
  // Monotonic 1-based IDs for flushed snapshots; 0 means none yet.
  uint64_t latest_snapshot_id_ = 0;
  base::WeakPtrFactory<StorageCollectionSynchronizer> weak_ptr_factory_{this};
};

}  // namespace tabs

#endif  // CHROME_BROWSER_TAB_STORAGE_COLLECTION_SYNCHRONIZER_H_
