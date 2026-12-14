// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SYNC_TAB_CONTEXT_TAB_CONTEXT_SYNC_SERVICE_H_
#define COMPONENTS_SYNC_TAB_CONTEXT_TAB_CONTEXT_SYNC_SERVICE_H_

#include <optional>
#include <string>

#include "base/functional/callback_forward.h"
#include "base/memory/weak_ptr.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/sync_tab_context/container_id.h"
#include "components/sync_tab_context/upload_outcome.h"

class GaiaId;

namespace syncer {
class DataTypeControllerDelegate;
}  // namespace syncer

namespace sync_tab_context {

// Command-line switch that, if set, triggers creating a container and uploading
// a test item with the passed string value (or the contents of the referenced
// file if the value starts with "file:").
inline constexpr char kSyncTabContextTestUploadSwitch[] =
    "sync-tab-context-test-upload";

// Service that allows sync-ing page context to the server in encrypted form.
// The design is based on two primitives:
// 1. Containers: a set of entries that are logically grouped and share
//    encryption keys.
// 2. Entries: individual data units that can be created, mutated or deleted.
class TabContextSyncService : public KeyedService {
 public:
  TabContextSyncService();
  ~TabContextSyncService() override;

  TabContextSyncService(const TabContextSyncService&) = delete;
  TabContextSyncService& operator=(const TabContextSyncService&) = delete;

  // Returns the obfuscated Gaia ID of the account currently tracked by tab
  // context sync, or an empty `GaiaId` if sync metadata is not currently being
  // tracked (e.g. Sync is disabled, signed out, or metadata has not been
  // loaded/initialized yet).
  // Note that because container metadata is persisted on disk, this can return
  // a non-empty `GaiaId` even when Sync is not currently active (most
  // importantly during deferred Sync startup or while Sync is paused due to a
  // persistent auth error).
  virtual GaiaId GetTrackedGaiaId() const = 0;

  // Creates a new container that can later be used to upload entries into.
  // Returns `std::nullopt` in case of failure (e.g. if Trusted Vault encryption
  // is not active).
  virtual std::optional<ContainerId> CreateContainer() = 0;

  // Similar to `CreateContainer()`, but allows creating a container even when
  // Trusted Vault passphrase is not active, in which case an ephemeral
  // container is created whose encryption key is wrapped using a short-lived
  // server-minted ephemeral key instead of being uploaded to Sync in raw form.
  virtual std::optional<ContainerId>
  CreateContainerPossiblyUnencryptedEphemeral() = 0;

  // Inserts or updates an entry into a container identified via
  // `container_id`. `entry_id` acts as uniqueness key within the container.
  // Invokes `callback` with `UploadOutcome::kSucceeded` once the item is
  // committed to the server, or `UploadOutcome::kFailed` on failure.
  // `callback` must be non-null and is never invoked synchronously from within
  // `UploadPageContext()`.
  virtual void UploadPageContext(
      const ContainerId& container_id,
      const std::string& entry_id,
      std::string page_context,
      base::OnceCallback<void(UploadOutcome)> callback) = 0;

  // Asynchronously returns an access token that can be used to access the
  // contents of a container. The precise means the token may be consumed is
  // unspecified and implementation-specific.
  virtual void GetContainerAccessToken(
      const ContainerId& container_id,
      base::OnceCallback<void(std::optional<std::string>)> cb) = 0;

  // Return the delegates responsible for integrating with sync.
  virtual base::WeakPtr<syncer::DataTypeControllerDelegate>
  GetSyncControllerDelegateForContainer() = 0;
  virtual base::WeakPtr<syncer::DataTypeControllerDelegate>
  GetSyncControllerDelegateForItem() = 0;
};

}  // namespace sync_tab_context

#endif  // COMPONENTS_SYNC_TAB_CONTEXT_TAB_CONTEXT_SYNC_SERVICE_H_
