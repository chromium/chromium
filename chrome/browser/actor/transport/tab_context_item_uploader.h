// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TRANSPORT_TAB_CONTEXT_ITEM_UPLOADER_H_
#define CHROME_BROWSER_ACTOR_TRANSPORT_TAB_CONTEXT_ITEM_UPLOADER_H_

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/containers/flat_map.h"
#include "base/feature.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/field_trial_params.h"
#include "base/sequence_checker.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/unguessable_token.h"
#include "components/sync_tab_context/container_id.h"

namespace signin {
class IdentityManager;
}  // namespace signin

namespace sync_tab_context {
class TabContextSyncService;
enum class UploadOutcome;
}  // namespace sync_tab_context

namespace actor {

namespace proto {
class TabContextItemRef;
}  // namespace proto

// Killswitch and Finch configuration carrier for `TabContextItemUploader`.
BASE_DECLARE_FEATURE(kActorTabContextUpload);

// Maximum uncompressed payload size in bytes accepted by
// `TabContextItemUploader` (defaults to 1 MiB; non-positive overrides fall
// back to the default).
BASE_DECLARE_FEATURE_PARAM(int, kActorTabContextMaxPayloadBytes);

// Timeout for a single TabContext item upload (defaults to 10 seconds;
// non-positive or infinite overrides fall back to the default).
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kActorTabContextUploadTimeout);

// Runtime error returned when creating a TabContext container or uploading an
// encrypted item fails.
enum class TabContextUploadError {
  // Upload feature or encrypted tab context feature is disabled, required
  // profile services are unavailable, or no primary signed-in account exists.
  kUnavailable,
  // `TabContextSyncService` failed to create a container (for example, Sync is
  // not yet tracking metadata).
  kContainerCreationFailed,
  // The caller passed an empty payload.
  kEmptyPayload,
  // The payload exceeded `kActorTabContextMaxPayloadBytes`.
  kPayloadTooLarge,
  // The primary signed-in account changed or was cleared after container
  // creation or while the upload was in flight.
  kAccountChanged,
  // `TabContextSyncService` reported a failed upload.
  kUploadFailed,
  // The upload did not commit within `kActorTabContextUploadTimeout`. Because
  // `TabContextSyncService` has no cancel API, a timed-out upload may still
  // commit later.
  kTimedOut,
};

// Creates TabContext containers and uploads encrypted transport payloads
// referenced via `proto::TabContextItemRef`.
//
// Separating container creation from item upload lets callers share a single
// container across multiple items belonging to the same yield while isolating
// distinct yields.
//
// TODO(b/595205951): Absorb the remaining Sync gaps (encryption mode,
// Sync-bound GaiaId, and bounded upload timeout) into `TabContextSyncService`
// and remove this wrapper.
class TabContextItemUploader {
 public:
  // Handle to a TabContext container bound to the primary signed-in account
  // that created it. Only valid with the `TabContextItemUploader` instance
  // that created it.
  class Container {
   public:
    Container(const Container&);
    Container& operator=(const Container&);
    Container(Container&&) noexcept;
    Container& operator=(Container&&) noexcept;
    ~Container();

    const sync_tab_context::ContainerId& id() const { return id_; }
    // True when `CreateContainer()` fell back to an ephemeral container wrapped
    // with a short-lived server-minted key instead of Trusted Vault.
    bool is_ephemeral() const { return is_ephemeral_; }

   private:
    friend class TabContextItemUploader;

    Container(sync_tab_context::ContainerId id,
              std::string obfuscated_gaia_id,
              uint64_t account_epoch,
              base::UnguessableToken uploader_token,
              bool is_ephemeral);

    sync_tab_context::ContainerId id_;
    std::string obfuscated_gaia_id_;
    uint64_t account_epoch_ = 0;
    base::UnguessableToken uploader_token_;
    bool is_ephemeral_ = false;
  };

  using UploadCallback = base::OnceCallback<void(
      base::expected<proto::TabContextItemRef, TabContextUploadError>)>;

  // `tab_context_sync_service` and `identity_manager` may be null (for example,
  // on off-the-record or guest profiles), in which case operations fail with
  // `TabContextUploadError::kUnavailable`. When non-null,
  // `tab_context_sync_service` must outlive this uploader (and must not be shut
  // down while this uploader is in use); `identity_manager` is observed for
  // primary account changes and `OnIdentityManagerShutdown()`, detaching
  // automatically during two-phase KeyedService shutdown.
  TabContextItemUploader(
      sync_tab_context::TabContextSyncService* tab_context_sync_service,
      signin::IdentityManager* identity_manager);
  TabContextItemUploader(const TabContextItemUploader&) = delete;
  TabContextItemUploader& operator=(const TabContextItemUploader&) = delete;
  ~TabContextItemUploader();

  // Returns true when both `syncer::kSyncEncryptedTabContext` and
  // `kActorTabContextUpload` are enabled.
  static bool IsFeatureEnabled();

  // Returns the configured maximum uncompressed payload size in bytes (falling
  // back to the 1 MiB default for non-positive overrides).
  static size_t GetMaxPayloadBytes();

  // Returns whether TabContext upload prerequisites (feature flags, sync
  // service, identity manager, and primary signed-in account) are met.
  bool CanUpload() const;

  // Synchronously creates a new TabContext container bound to the current
  // primary signed-in account (using Trusted Vault when active, or falling back
  // to an ephemeral container whose key is wrapped with a short-lived
  // server-minted key).
  // Note: `TabContextSyncService` currently has no container deletion API, so
  // callers should reuse a container within the same yield rather than creating
  // one per item unnecessarily.
  base::expected<Container, TabContextUploadError> CreateContainer();

  // Encrypts and uploads `payload` as a new item inside `container`, then
  // invokes `callback` asynchronously with the resulting
  // `proto::TabContextItemRef` or error. Fails with `kAccountChanged` if the
  // primary signed-in account changed or was cleared since `CreateContainer()`.
  // If the uploader is destroyed before `callback` is delivered, `callback` is
  // not invoked.
  void Upload(const Container& container,
              std::string payload,
              UploadCallback callback);

 private:
  class IdentityObserver;
  struct InFlightUpload;

  bool IsAvailable() const;
  std::string GetPrimaryObfuscatedGaiaId() const;
  bool IsAccountUnchanged(std::string_view expected_obfuscated_gaia_id,
                          uint64_t expected_account_epoch) const;
  void OnPrimaryAccountChanged();
  void OnIdentityManagerShutdown();
  void PostResult(
      UploadCallback callback,
      base::expected<proto::TabContextItemRef, TabContextUploadError> result,
      std::optional<uint64_t> expected_account_epoch = std::nullopt);
  void DeliverPostedResult(
      UploadCallback callback,
      base::expected<proto::TabContextItemRef, TabContextUploadError> result,
      std::optional<uint64_t> expected_account_epoch);
  void OnUploadComplete(uint64_t upload_id,
                        sync_tab_context::UploadOutcome outcome);
  void OnUploadTimedOut(uint64_t upload_id);

  raw_ptr<sync_tab_context::TabContextSyncService> tab_context_sync_service_;
  raw_ptr<signin::IdentityManager> identity_manager_;
  std::unique_ptr<IdentityObserver> identity_observer_;
  const base::UnguessableToken uploader_token_ =
      base::UnguessableToken::Create();
  uint64_t account_epoch_ = 0;

  uint64_t next_upload_id_ = 1;
  base::flat_map<uint64_t, std::unique_ptr<InFlightUpload>> in_flight_uploads_;

  SEQUENCE_CHECKER(sequence_checker_);
  base::WeakPtrFactory<TabContextItemUploader> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TRANSPORT_TAB_CONTEXT_ITEM_UPLOADER_H_
