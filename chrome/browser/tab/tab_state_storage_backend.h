// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TAB_TAB_STATE_STORAGE_BACKEND_H_
#define CHROME_BROWSER_TAB_TAB_STATE_STORAGE_BACKEND_H_

#include <memory>
#include <optional>
#include <string_view>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/callback_forward.h"
#include "base/memory/weak_ptr.h"
#include "base/task/task_traits.h"
#include "base/task/updateable_sequenced_task_runner.h"
#include "chrome/browser/tab/storage_database_connection.h"
#include "chrome/browser/tab/tab_state_storage_database.h"
#include "chrome/browser/tab/tab_state_storage_updater.h"

namespace tabs {

// Backend for TabStateStorage, responsible for coordinating with the storage
// layer.
class TabStateStorageBackend {
 public:
  TabStateStorageBackend(
      const base::FilePath& profile_path,
      bool support_off_the_record_data,
      std::optional<int> expected_client_version = std::nullopt);
  TabStateStorageBackend(const TabStateStorageBackend&) = delete;
  TabStateStorageBackend& operator=(const TabStateStorageBackend&) = delete;
  ~TabStateStorageBackend();

  void Initialize(StorageDatabaseConnection::OnRecoveryCallback on_recovery);

  // Boosts the priority of the database operations to USER_BLOCKING until all
  // current pending operations are complete. This should be used when it is
  // critical to save user data.
  void BoostPriority();

  void WaitForAllPendingOperations(base::OnceClosure on_idle);

  // Performs an atomic database update and invokes `on_write` on the calling
  // sequence with whether the transaction succeeded.
  void Update(std::unique_ptr<TabStateStorageUpdater> updater,
              base::OnceCallback<void(bool)> on_write);

  // Invoked on the background DB sequence with the loaded data, returning a
  // closure to run on the UI sequence once the load finishes.
  // TODO(crbug.com/582296321): Decouple LoadAllNodes from UI-closure return
  // callbacks.
  using OnStorageLoadedData =
      base::OnceCallback<base::OnceClosure(std::unique_ptr<StorageLoadedData>)>;
  void LoadAllNodes(std::string_view window_tag,
                    bool is_off_the_record,
                    std::unique_ptr<StorageLoadedData::Builder> builder,
                    OnStorageLoadedData on_storage_loaded_data);

  using OnCountTabsForWindow = base::OnceCallback<void(int)>;
  void CountTabsForWindow(std::string_view window_tag,
                          bool is_off_the_record,
                          OnCountTabsForWindow on_counted);

  void ClearAllNodes();

  void ClearAllDivergentNodes();

  void ClearWindow(std::string_view window_tag);

  void ClearDivergenceWindow(std::string_view window_tag);

  void ClearAllWindowsExcept(std::vector<std::string> window_tags);

  void SetKey(std::string_view window_tag, std::vector<uint8_t> key);
  void RemoveKey(std::string_view window_tag);

#if defined(NDEBUG)
  void PrintAll();
#endif

 private:
  void OnDBReady(bool success);
  void OnWrite(base::OnceCallback<void(bool)> on_write, bool success);

  void IncrementBoostCounter();
  void DecrementBoostCounter();
  void OnLoadDone(base::OnceClosure on_load_done);

  const base::FilePath profile_path_;
  const bool support_off_the_record_data_;
  const std::optional<int> expected_client_version_;
  scoped_refptr<base::UpdateableSequencedTaskRunner> db_task_runner_;
  int boosted_priority_count_{0};

  // Use unique_ptr to allow for delayed destruction, as we want all pending
  // tasks to complete before destroying the object.
  std::unique_ptr<TabStateStorageDatabase> database_;

  base::WeakPtrFactory<TabStateStorageBackend> weak_ptr_factory_{this};
};

}  // namespace tabs

#endif  // CHROME_BROWSER_TAB_TAB_STATE_STORAGE_BACKEND_H_
