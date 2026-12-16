// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_BROWSER_ACTUATOR_COLOCATION_COLOCATION_PROOF_SERVICE_H_
#define CHROME_BROWSER_BROWSER_ACTUATOR_COLOCATION_COLOCATION_PROOF_SERVICE_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/files/file_path.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/sequence_checker.h"
#include "base/time/clock.h"
#include "base/time/default_clock.h"
#include "base/time/default_tick_clock.h"
#include "base/time/tick_clock.h"
#include "base/time/time.h"
#include "base/timer/wall_clock_timer.h"
#include "chrome/browser/browser_actuator/colocation/colocation_proof_signer.h"
#include "chrome/browser/profiles/profile_attributes_storage_observer.h"
#include "chrome/browser/profiles/profile_manager_observer.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/sync_device_info/device_info_tracker.h"

struct CoreAccountInfo;
class GoogleServiceAuthError;
class PrefService;
class ProfileAttributesStorage;
class ProfileManager;

namespace network_time {
class NetworkTimeTracker;
}  // namespace network_time

namespace signin {
class PrimaryAccountChangeEvent;
}  // namespace signin

namespace syncer {
class DeviceInfo;
class DeviceInfoSyncService;
}  // namespace syncer

namespace browser_actuator {

// Writes the profile's signed co-location proof to the shared macOS Data
// Protection Keychain access group while the profile is signed in with valid
// credentials and local Sync `DeviceInfo` is ready, rewriting on local
// `cache_guid` or published keyset changes, every 24 hours, and once network
// time becomes available after a local-clock write. Deletes the proof and
// signing key on sign-out, and deletes the proof
// while credentials are in persistent error or the profile is omitted, forced
// ephemeral, or marked for deletion.
class ColocationProofService : public KeyedService,
                               public signin::IdentityManager::Observer,
                               public syncer::DeviceInfoTracker::Observer,
                               public ProfileAttributesStorageObserver,
                               public ProfileManagerObserver {
 public:
  // `keychain_account` is the item's `kSecAttrAccount` and must not be empty.
  // Only `network_time_tracker` may be null.
  //
  // Lifetimes:
  // - `clock`, `tick_clock`: must outlive this service.
  // - `profile_prefs`, `identity_manager`, `device_info_sync_service`: valid
  //   until `Shutdown()`.
  // - `profile_manager`, `network_time_tracker`: observed; may be destroyed
  //   before `Shutdown()`.
  ColocationProofService(
      std::string keychain_account,
      base::FilePath profile_path,
      PrefService* profile_prefs,
      ProfileManager* profile_manager,
      signin::IdentityManager* identity_manager,
      syncer::DeviceInfoSyncService* device_info_sync_service,
      network_time::NetworkTimeTracker* network_time_tracker,
      std::unique_ptr<ColocationProofSigner> signer,
      const base::Clock* clock = base::DefaultClock::GetInstance(),
      const base::TickClock* tick_clock =
          base::DefaultTickClock::GetInstance());
  ColocationProofService(const ColocationProofService&) = delete;
  ColocationProofService& operator=(const ColocationProofService&) = delete;
  ~ColocationProofService() override;

  // KeyedService:
  void Shutdown() override;

  // signin::IdentityManager::Observer:
  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event_details) override;
  void OnErrorStateOfRefreshTokenUpdatedForAccount(
      const CoreAccountInfo& account_info,
      const GoogleServiceAuthError& error,
      signin_metrics::SourceForRefreshTokenOperation token_operation_source)
      override;
  void OnRefreshTokensLoaded() override;

  // syncer::DeviceInfoTracker::Observer:
  void OnDeviceInfoChange() override;

  // ProfileAttributesStorageObserver:
  void OnProfileIsOmittedChanged(const base::FilePath& profile_path) override;

  // ProfileManagerObserver:
  void OnProfileManagerDestroying() override;

  // Runs `task` on the Keychain sequence, after any writes already posted.
  void PostKeychainTaskForTesting(base::OnceClosure task);
  bool IsRefreshTimerRunningForTesting() const;

 private:
  class NetworkTimeObserverImpl;

  // Local `DeviceInfo` fields a proof was made for. `guid` isn't in the proof
  // or its Keychain account; tracking it prepares `OnDeviceInfoChange()` to
  // delete the key when the client ID changes.
  struct DeviceKeyState {
    DeviceKeyState(std::string guid, std::vector<uint8_t> public_keyset);
    DeviceKeyState(const DeviceKeyState&);
    DeviceKeyState& operator=(const DeviceKeyState&);
    DeviceKeyState(DeviceKeyState&&) noexcept;
    DeviceKeyState& operator=(DeviceKeyState&&) noexcept;
    ~DeviceKeyState();

    friend bool operator==(const DeviceKeyState&,
                           const DeviceKeyState&) = default;

    std::string guid;
    std::vector<uint8_t> public_keyset;
  };

  enum class ProofEligibility {
    // Profile may write and refresh proofs.
    kAllowed,
    // Profile is signed in without a known exclusion, but refresh tokens
    // have not finished loading from disk yet.
    kPendingRefreshTokens,
    // Profile must not hold a proof; any existing Keychain proof must be
    // deleted.
    kIneligible,
  };

  // Returns whether the profile may write a proof, must wait for refresh
  // tokens to load from disk, or is ineligible and must delete any proof.
  ProofEligibility GetProofEligibility();
  // Returns true if the profile is eligible to write a proof. Deletes any
  // Keychain proof when ineligible and returns false while ineligible or
  // waiting for refresh tokens to load.
  bool EnsureEligibleOrDelete();
  // Deletes any Keychain proof if ineligible, waits while refresh tokens load,
  // or writes a proof when eligible and not already up to date.
  void UpdateProofForEligibility();
  const syncer::DeviceInfo* GetLocalDeviceInfo() const;
  // Returns local `DeviceInfo` when it has a non-empty, non-retired
  // `cache_guid`. Clears retired client ID state if local `DeviceInfo` is
  // absent, keeping `retired_keyset_` until a new keyset is published.
  const syncer::DeviceInfo* GetUsableLocalDeviceInfo();
  // Returns the state of the pending sign, else of the pending Keychain write,
  // else of the last successful write, else `nullptr`.
  const DeviceKeyState* GetTargetState() const;
  // Subscribes to OnLocalDeviceInfoReady() while local DeviceInfo is absent.
  void EnsureLocalDeviceInfoSubscription();
  void OnLocalDeviceInfoReady();

  // Clears `retired_client_id_` when Sync drops local `DeviceInfo`, keeping
  // `retired_keyset_`. Deletes any proof when ineligible, waits while
  // refresh tokens load, or drops any pending sign and subscribes for the next
  // local `DeviceInfo`.
  void OnLocalDeviceInfoCleared();

  // Drops any pending sign for missing or empty local `DeviceInfo` and
  // schedules a retry if a sign was active.
  void HandleMissingLocalDeviceInfo();
  void OnRefreshTimerFired();
  void ScheduleRefresh(base::TimeDelta delay);
  void OnNetworkTimeAvailable();
  void OnNetworkTimeTrackerDestroyed();
  // Cancels any pending sign and stops the refresh timer.
  void CancelPendingSignAndRefresh();
  // Cancels pending writes and timers and deletes any stored Keychain proof.
  void DeleteProofFromKeychain();
  // Deletes any stored Keychain proof and deletes the signer's key.
  void DeleteProofAndKey();

  // Marks the current local `DeviceInfo` retired until Sync clears or rotates
  // it, deletes any Keychain proof, and deletes the signing key.
  void RetireLocalDeviceInfoAndDeleteKey();

  // Starts signing a proof, or asks `signer_` to publish a key if local
  // `DeviceInfo` has none. Returns true if signing started, including
  // synchronously while publishing.
  bool StartWrite();
  // Like `StartWrite()`, but schedules a retry if no sign started, unless
  // retrying a Keychain delete while local `DeviceInfo` is absent. Deletes any
  // Keychain proof if ineligible, or waits while refresh tokens load.
  void StartWriteOrScheduleRetry();
  void OnPayloadSigned(uint64_t sign_generation,
                       std::string guid,
                       std::vector<uint8_t> published_at_start,
                       int64_t seconds,
                       std::optional<ColocationSignature> signature);
  void OnKeychainWriteComplete(uint64_t sign_generation,
                               uint64_t keychain_op_generation,
                               DeviceKeyState written_state,
                               bool wrote);
  void OnKeychainDeleteComplete(uint64_t keychain_op_generation, bool deleted);

  const std::string keychain_account_;
  const base::FilePath profile_path_;
  raw_ptr<PrefService> profile_prefs_;
  raw_ptr<signin::IdentityManager> identity_manager_;
  raw_ptr<syncer::DeviceInfoSyncService> device_info_sync_service_;
  raw_ptr<network_time::NetworkTimeTracker> network_time_tracker_;
  std::unique_ptr<ColocationProofSigner> signer_;
  const raw_ptr<const base::Clock> clock_;

  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      identity_manager_observation_{this};
  base::ScopedObservation<syncer::DeviceInfoTracker,
                          syncer::DeviceInfoTracker::Observer>
      device_info_observation_{this};
  base::CallbackListSubscription local_device_info_ready_subscription_;
  PrefChangeRegistrar pref_change_registrar_;
  base::ScopedObservation<ProfileAttributesStorage,
                          ProfileAttributesStorageObserver>
      profile_attributes_storage_observation_{this};
  base::ScopedObservation<ProfileManager, ProfileManagerObserver>
      profile_manager_observation_{this};
  std::unique_ptr<NetworkTimeObserverImpl> network_time_observer_;
  base::WallClockTimer refresh_timer_;

  // True if a local-clock write has started and no network-time write has
  // started since.
  bool waiting_for_network_time_ = false;
  // Whether the Keychain may hold a proof for `keychain_account_`. Starts
  // true so signed-out or ineligible sessions clean up an earlier proof.
  bool may_have_keychain_proof_ = true;
  // True after a Keychain delete fails until a delete starts or a write
  // succeeds.
  bool retry_keychain_delete_ = false;
  // Incremented for each sign and each Keychain operation to detect stale
  // replies.
  uint64_t sign_generation_ = 0;
  uint64_t keychain_op_generation_ = 0;
  uint64_t last_delete_generation_ = 0;
  std::optional<DeviceKeyState> signing_state_;
  std::optional<DeviceKeyState> writing_state_;
  std::optional<DeviceKeyState> last_written_state_;
  // Previous account's `DeviceInfo` state while sign-out waits for Sync to
  // clear or rotate local `DeviceInfo`.
  std::string retired_client_id_;
  std::vector<uint8_t> retired_keyset_;

  SEQUENCE_CHECKER(sequence_checker_);
  base::WeakPtrFactory<ColocationProofService> weak_ptr_factory_{this};
};

}  // namespace browser_actuator

#endif  // CHROME_BROWSER_BROWSER_ACTUATOR_COLOCATION_COLOCATION_PROOF_SERVICE_H_
