// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/tab/storage_collection_synchronizer.h"

#include <cstdint>
#include <memory>
#include <utility>
#include <variant>
#include <vector>

#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/types/pass_key.h"
#include "chrome/browser/tab/collection_storage_observer.h"
#include "chrome/browser/tab/node_hash_cache.h"
#include "chrome/browser/tab/tab_state_storage_service.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_collection.h"
#include "components/tabs/public/tab_collection_types.h"
#include "components/tabs/public/tab_interface.h"
#include "components/tabs/public/tab_strip_collection.h"

namespace tabs {

// CollectionSynchronizerObserver implementation.
void StorageCollectionSynchronizer::CollectionSynchronizerObserver::
    OnRestoreCancelled() {}

void StorageCollectionSynchronizer::CollectionSynchronizerObserver::
    SetSynchronizer(StorageCollectionSynchronizer* synchronizer) {}

void StorageCollectionSynchronizer::SaveStructureSnapshot(
    bool clear_unused_nodes,
    base::OnceClosure callback) {
  pending_clear_unused_nodes_ |= clear_unused_nodes;
  if (!callback.is_null()) {
    pending_callbacks_.push_back(std::move(callback));
  }
  if (is_snapshot_scheduled_) {
    return;
  }
  is_snapshot_scheduled_ = true;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          &StorageCollectionSynchronizer::FlushPendingStructureSnapshot,
          weak_ptr_factory_.GetWeakPtr()));
}

void StorageCollectionSynchronizer::FlushPendingStructureSnapshot() {
  if (!is_snapshot_scheduled_) {
    return;
  }
  is_snapshot_scheduled_ = false;
  bool clear_unused_nodes = std::exchange(pending_clear_unused_nodes_, false);
  if (!observer_) {
    pending_callbacks_.clear();
    return;
  }

  std::vector<base::OnceClosure> callbacks = std::move(pending_callbacks_);
  // Previous in-flight snapshots may have populated `hash_cache_` before
  // failing on the DB sequence; clear it so this snapshot writes all nodes.
  if (in_flight_snapshots_ > 0) {
    hash_cache_.Clear();
  }
  ++in_flight_snapshots_;
  const uint64_t snapshot_id = ++latest_snapshot_id_;

  TabStateStorageService::ScopedBatch batch = service_->CreateScopedBatch();
  observer_->SaveStructureSnapshot(clear_unused_nodes);
  batch.AddCompletionCallback(base::BindOnce(
      &StorageCollectionSynchronizer::OnSnapshotWriteComplete,
      weak_ptr_factory_.GetWeakPtr(), snapshot_id, std::move(callbacks)));
}

StorageCollectionSynchronizer::StorageCollectionSynchronizer(
    TabStripCollection* collection,
    TabStateStorageService* service)
    : collection_(collection), service_(service) {}

void StorageCollectionSynchronizer::CancelRestore() {
  weak_ptr_factory_.InvalidateWeakPtrs();
  is_snapshot_scheduled_ = false;
  pending_clear_unused_nodes_ = false;
  pending_callbacks_.clear();
  in_flight_snapshots_ = 0;
  hash_cache_.Clear();
  if (observer_) {
    observer_->OnRestoreCancelled();
    observer_->SetSynchronizer(nullptr);
    collection_->RemoveObserver(observer_.get());
    observer_.reset();
  }
}

void StorageCollectionSynchronizer::SetCollectionObserver(
    std::unique_ptr<CollectionSynchronizerObserver> new_observer) {
  if (observer_) {
    if (is_snapshot_scheduled_) {
      FlushPendingStructureSnapshot();
    }
    observer_->SetSynchronizer(nullptr);
    collection_->RemoveObserver(observer_.get());
  }
  observer_ = std::move(new_observer);
  if (observer_) {
    observer_->SetSynchronizer(this);
    collection_->AddObserver(observer_.get());
  }
}

StorageCollectionSynchronizer::~StorageCollectionSynchronizer() {
  if (observer_) {
    collection_->RemoveObserver(observer_.get());
  }
}

void StorageCollectionSynchronizer::OnSnapshotWriteComplete(
    uint64_t snapshot_id,
    std::vector<base::OnceClosure> callbacks,
    bool success) {
  DCHECK_GT(in_flight_snapshots_, 0u);
  --in_flight_snapshots_;
  if (!success) {
    if (snapshot_id == latest_snapshot_id_) {
      hash_cache_.Clear();
    }
    return;
  }
  base::WeakPtr<StorageCollectionSynchronizer> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  for (auto& callback : callbacks) {
    if (!weak_this) {
      return;
    }
    std::move(callback).Run();
  }
}

}  // namespace tabs
