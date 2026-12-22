// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TAB_TAB_STATE_STORAGE_SERVICE_H_
#define CHROME_BROWSER_TAB_TAB_STATE_STORAGE_SERVICE_H_

#include <memory>
#include <optional>
#include <string_view>
#include <vector>

#include "base/android/token_android.h"
#include "base/files/file_path.h"
#include "base/functional/callback_forward.h"
#include "base/functional/function_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "base/supports_user_data.h"
#include "chrome/browser/tab/restore_entity_tracker.h"
#include "chrome/browser/tab/storage_id.h"
#include "chrome/browser/tab/storage_id_mapping.h"
#include "chrome/browser/tab/storage_loaded_data.h"
#include "chrome/browser/tab/tab_group_collection_data.h"
#include "chrome/browser/tab/tab_state_storage_backend.h"
#include "chrome/browser/tab/tab_state_storage_database.h"
#include "chrome/browser/tab/tab_state_storage_updater_builder.h"
#include "chrome/browser/tab/tab_storage_packager.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/tabs/public/tab_collection.h"
#include "components/tabs/public/tab_interface.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "third_party/jni_zero/jni_zero.h"

namespace tabs {

class StorageRestoreOrchestrator;

// Constructs an associater using the specified callbacks. This indirection is
// required to minimize OS-specific coupling.
using RestoreEntityTrackerFactory = base::RepeatingCallback<std::unique_ptr<
    RestoreEntityTracker>(OnTabAssociation, OnCollectionAssociation)>;

class TabStateStorageService : public KeyedService,
                               public base::SupportsUserData,
                               public StorageIdMapping {
 public:
  class Observer : public base::CheckedObserver {
   public:
    virtual void OnDatabaseRazed() {}
    virtual void OnDatabaseRecovered() {}
  };

  using LoadDataCallback = TabStateStorageBackend::OnStorageLoadedData;
  using CountTabsForWindowCallback = base::OnceCallback<void(int)>;

  // A scoped helper to batch storage operations. All operations performed on
  // the service while this object is alive will be batched and committed
  // when all ScopedBatches are destroyed.
  class ScopedBatch {
   public:
    ScopedBatch();
    ~ScopedBatch();

    ScopedBatch(ScopedBatch&&);
    ScopedBatch& operator=(ScopedBatch&&);

    ScopedBatch(const ScopedBatch&) = delete;
    ScopedBatch& operator=(const ScopedBatch&) = delete;

    // Registers a callback to be invoked on the background DB sequence upon
    // the changes in this ScopedBatch being committed (not invoked on failure;
    // prefer `AddCompletionCallback()` for calling-sequence callbacks).
    void AddCallback(base::OnceClosure callback);

    // Registers a callback to be invoked on the calling sequence after the
    // enclosing batch transaction is attempted, receiving whether it succeeded.
    // Null callbacks are ignored; callbacks are dropped if the service is
    // destroyed before the reply runs.
    void AddCompletionCallback(base::OnceCallback<void(bool)> callback);

   private:
    friend class TabStateStorageService;
    explicit ScopedBatch(base::WeakPtr<TabStateStorageService> service);

    base::WeakPtr<TabStateStorageService> service_;
  };

  TabStateStorageService(
      const base::FilePath& profile_path,
      bool support_off_the_record_data,
      std::unique_ptr<TabStoragePackager> packager,
      RestoreEntityTrackerFactory builder_factory,
      std::optional<int> expected_client_version = std::nullopt);
  ~TabStateStorageService() override;

  // KeyedService:
  void Shutdown() override;

  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

  // Boosts the priority of the database operations to USER_BLOCKING until all
  // current pending operations are complete. This should be used when it is
  // critical to save user data.
  void BoostPriority();

  // StorageIdMapping:
  StorageId GetStorageId(const TabCollection* collection) override;
  StorageId GetStorageId(const TabInterface* tab) override;

  // Schedules a task to be run after all currently pending operations are
  // complete. Primarily useful if you want to wait to ensure events prior to
  // calling this method are flushed to the database. There is no guarantee
  // that future operations will complete prior to the callback being invoked.
  void WaitForAllPendingOperations(base::OnceClosure on_idle);

  // Creates a scoped batch. Operations are batched and committed when all open
  // ScopedBatches are destroyed.
  ScopedBatch CreateScopedBatch();

  void Save(const TabInterface* tab);
  void Save(const TabCollection* collection);

  // Saves the tab state directly using an explicit window_tag and
  // off-the-record status. This is used when a Tab lacks a parent
  // TabCollection.
  void Save(std::string window_tag,
            bool is_off_the_record,
            const TabInterface* tab);

  // These will silently fail if the collection has not already been saved to
  // the database.
  void SavePayload(const TabCollection* collection);
  void SaveChildren(const TabCollection* collection);

  // Saves the divergent children of the collection to the database. This must
  // only be used during restore orchestration.
  void SaveDivergentChildren(const TabCollection* collection,
                             base::PassKey<StorageRestoreOrchestrator>);

  void Remove(const TabInterface* tab);
  void Remove(const TabCollection* collection);
  void Remove(StorageId id);

  // Loads all nodes for `window_tag` and `is_off_the_record`. `callback` runs
  // on the background DB sequence to package the loaded data and returns a
  // closure that runs on the UI sequence once loading completes.
  void LoadAllNodes(std::string_view window_tag,
                    bool is_off_the_record,
                    LoadDataCallback callback);

  void CountTabsForWindow(std::string_view window_tag,
                          bool is_off_the_record,
                          CountTabsForWindowCallback callback);

  void ClearAllWindows();
  void ClearAllDivergenceWindows();

  void ClearWindow(std::string_view window_tag);

  void ClearDivergentNodesForWindow(std::string_view window_tag,
                                    bool is_off_the_record);

  void ClearDivergenceWindow(std::string_view window_tag);

  void ClearAllWindowsExcept(std::vector<std::string> window_tags);

  void ClearNodesForWindowExcept(std::string_view window_tag,
                                 bool is_off_the_record,
                                 std::vector<StorageId> ids);

  // Helper methods to query window tag and OTR status from packager.
  std::string GetWindowTag(const TabCollection* collection) const;
  bool IsOffTheRecord(const TabCollection* collection) const;

  // Sets the key for encryption.
  void SetKey(std::string_view window_tag, std::vector<uint8_t> key);

  // Removes the key for encryption.
  void RemoveKey(std::string_view window_tag);

  // Generates a new key for encryption.
  std::vector<uint8_t> GenerateKey(std::string_view window_tag);

#if defined(NDEBUG)
  void PrintAll();
#endif

  // Returns a Java object of the type TabStateStorageService. This is
  // implemented in tab_state_storage_service_android.cc
  static jni_zero::ScopedJavaLocalRef<jobject> GetJavaObject(
      TabStateStorageService* tab_state_storage_service);

 private:
  using UpdateOperation =
      base::FunctionRef<void(TabStateStorageUpdaterBuilder&)>;

  // Tracks active batches and the associated builder. Operations are executed
  // immediately if no batches are open.
  struct OpenBatches {
    OpenBatches(TabStateStorageService& service, TabStoragePackager* packager);
    ~OpenBatches();

    TabStateStorageUpdaterBuilder builder;
    int batch_cnt = 0;
    std::vector<base::OnceClosure> pending_idle_callbacks;
    std::vector<base::OnceCallback<void(bool)>> completion_callbacks;
  };

  void OnTabCreated(StorageId storage_id, const TabInterface* tab);
  void OnCollectionCreated(StorageId storage_id,
                           const TabCollection* collection);

  // Commits the current batch of updates.
  void CommitCurrentBatch();

  void OnScopedBatchDestroyed();

  // Using function refs here is safe since operations are executed
  // synchronously.
  void ApplyUpdate(UpdateOperation operation);

  void OnDatabaseRecovery(bool razed);

  TabStateStorageBackend tab_backend_;
  std::unique_ptr<TabStoragePackager> packager_;

  RestoreEntityTrackerFactory tracker_factory_;

  // Storage ids need to be unique across tabs and collections, but the handles
  // do not have this guarantee. Track them separately.
  absl::flat_hash_map<int32_t, StorageId> tab_handle_to_storage_id_;
  absl::flat_hash_map<int32_t, StorageId> collection_handle_to_storage_id_;

  std::optional<OpenBatches> open_batches_;
  bool is_shut_down_ = false;
  base::ObserverList<Observer> observers_;

  base::WeakPtrFactory<TabStateStorageService> weak_ptr_factory_{this};
};

}  // namespace tabs

#endif  // CHROME_BROWSER_TAB_TAB_STATE_STORAGE_SERVICE_H_
