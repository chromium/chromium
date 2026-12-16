// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_SYNC_PASSWORD_LOCAL_DATA_BATCH_UPLOADER_H_
#define COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_SYNC_PASSWORD_LOCAL_DATA_BATCH_UPLOADER_H_

#include <memory>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "components/sync/service/data_type_local_data_batch_uploader.h"

namespace password_manager {

class PasswordStoreInterface;

class PasswordLocalDataBatchUploader
    : public syncer::DataTypeLocalDataBatchUploader {
 public:
  // `profile_store` and `account_store` must either be null or non-null and
  // outlive this object.
  PasswordLocalDataBatchUploader(PasswordStoreInterface* profile_store,
                                 PasswordStoreInterface* account_store);

  PasswordLocalDataBatchUploader(const PasswordLocalDataBatchUploader&) =
      delete;
  PasswordLocalDataBatchUploader& operator=(
      const PasswordLocalDataBatchUploader&) = delete;

  ~PasswordLocalDataBatchUploader() override;

  // syncer::DataTypeLocalDataBatchUploader implementation.
  void GetLocalDataDescription(
      base::OnceCallback<void(syncer::LocalDataDescription)> callback) override;
  void TriggerLocalDataMigration() override;
  void TriggerLocalDataMigrationForItems(
      std::vector<syncer::LocalDataItemModel::DataId> items) override;

  // Test-only APIs.
  bool trigger_local_data_migration_ongoing_for_test() const {
    return trigger_local_data_migration_ongoing_;
  }

 private:
  class PasswordFetchRequest;

  bool CanUpload() const;

  void OnGotLocalPasswordsForDescription(
      base::OnceCallback<void(syncer::LocalDataDescription)>
          description_callback,
      std::unique_ptr<PasswordFetchRequest> request);

  void OnGotAllPasswordsForMigration(
      std::unique_ptr<PasswordFetchRequest> profile_store_request,
      std::unique_ptr<PasswordFetchRequest> account_store_request,
      std::optional<std::vector<syncer::LocalDataItemModel::DataId>> items);

  // If `items` is std::nullopt then all items should be moved.
  // If `items` has a value, then only the items in that have an Id in
  // that list should migrated to the account storage.
  void TriggerLocalDataMigrationInternal(
      std::optional<std::vector<syncer::LocalDataItemModel::DataId>> items);

  const raw_ptr<PasswordStoreInterface> profile_store_;
  const raw_ptr<PasswordStoreInterface> account_store_;

  bool trigger_local_data_migration_ongoing_ = false;

  base::WeakPtrFactory<PasswordLocalDataBatchUploader> weak_ptr_factory_{this};
};

}  // namespace password_manager

#endif  // COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_SYNC_PASSWORD_LOCAL_DATA_BATCH_UPLOADER_H_
