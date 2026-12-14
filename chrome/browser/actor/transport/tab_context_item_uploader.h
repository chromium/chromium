// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TRANSPORT_TAB_CONTEXT_ITEM_UPLOADER_H_
#define CHROME_BROWSER_ACTOR_TRANSPORT_TAB_CONTEXT_ITEM_UPLOADER_H_

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <string>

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
#include "google_apis/gaia/gaia_id.h"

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
  // Upload feature or encrypted tab context feature is disabled,
  // `TabContextSyncService` is unavailable, or tab context sync is not
  // currently tracking an account.
  kUnavailable,
  // `TabContextSyncService` failed to create a container (for example, the Sync
  // passphrase type is not yet known).
  kContainerCreationFailed,
  // The caller passed an empty payload.
  kEmptyPayload,
  // The payload exceeded `kActorTabContextMaxPayloadBytes`.
  kPayloadTooLarge,
  // The account tracked by `TabContextSyncService` differs from the container's
  // creating account or is cleared during upload or completion.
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
// TODO(b/595205951): Absorb the remaining Sync gaps (encryption mode and
// bounded upload timeout) into `TabContextSyncService` and remove this wrapper.
class TabContextItemUploader {
 public:
  // Handle to a TabContext container bound to the Sync-tracked account that
  // created it. Only valid with the `TabContextItemUploader` instance that
  // created it.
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
              GaiaId gaia_id,
              base::UnguessableToken uploader_token,
              bool is_ephemeral);

    sync_tab_context::ContainerId id_;
    GaiaId gaia_id_;
    base::UnguessableToken uploader_token_;
    bool is_ephemeral_ = false;
  };

  using UploadCallback = base::OnceCallback<void(
      base::expected<proto::TabContextItemRef, TabContextUploadError>)>;

  // `tab_context_sync_service` may be null (for example, on off-the-record or
  // guest profiles), in which case operations fail with
  // `TabContextUploadError::kUnavailable`. When non-null,
  // `tab_context_sync_service` must outlive this uploader (and must not be shut
  // down while this uploader is in use).
  explicit TabContextItemUploader(
      sync_tab_context::TabContextSyncService* tab_context_sync_service);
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
  // service, and a Sync-tracked account) are met.
  bool CanUpload() const;

  // Synchronously creates a new TabContext container bound to the account
  // currently tracked by `TabContextSyncService` (using Trusted Vault when
  // active, or falling back to an ephemeral container whose key is wrapped with
  // a short-lived server-minted key).
  // Note: `TabContextSyncService` currently has no container deletion API, so
  // callers should reuse a container within the same yield rather than creating
  // one per item unnecessarily.
  base::expected<Container, TabContextUploadError> CreateContainer();

  // Encrypts and uploads `payload` as a new item inside `container`, then
  // invokes `callback` asynchronously with the resulting
  // `proto::TabContextItemRef` or error. Fails with `kAccountChanged` if the
  // account currently tracked by `TabContextSyncService` differs from
  // `container`'s creating account or is cleared. If the uploader is destroyed
  // before `callback` is delivered, `callback` is not invoked.
  void Upload(const Container& container,
              std::string payload,
              UploadCallback callback);

 private:
  struct InFlightUpload;

  bool IsAvailable() const;
  GaiaId GetTrackedGaiaId() const;
  bool IsTrackedAccountUnchanged(const GaiaId& expected_gaia_id) const;
  void PostResult(
      UploadCallback callback,
      base::expected<proto::TabContextItemRef, TabContextUploadError> result);
  void DeliverPostedResult(
      UploadCallback callback,
      base::expected<proto::TabContextItemRef, TabContextUploadError> result);
  void OnUploadComplete(uint64_t upload_id,
                        sync_tab_context::UploadOutcome outcome);
  void OnUploadTimedOut(uint64_t upload_id);

  const raw_ptr<sync_tab_context::TabContextSyncService>
      tab_context_sync_service_;
  const base::UnguessableToken uploader_token_ =
      base::UnguessableToken::Create();

  uint64_t next_upload_id_ = 1;
  base::flat_map<uint64_t, std::unique_ptr<InFlightUpload>> in_flight_uploads_;

  SEQUENCE_CHECKER(sequence_checker_);
  base::WeakPtrFactory<TabContextItemUploader> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TRANSPORT_TAB_CONTEXT_ITEM_UPLOADER_H_
