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
#include "components/keyed_service/core/keyed_service.h"
#include "components/sync_device_info/device_info_tracker.h"

namespace network_time {
class NetworkTimeTracker;
}  // namespace network_time

namespace syncer {
class DeviceInfo;
class DeviceInfoSyncService;
}  // namespace syncer

namespace browser_actuator {

// Writes the profile's signed co-location proof to the shared macOS Data
// Protection Keychain access group once the local Sync `DeviceInfo` is ready,
// and again whenever the local `cache_guid` or published keyset changes. Also
// rewrites it every 24 hours, and once network time becomes available if the
// newest write used the local clock.
class ColocationProofService : public KeyedService,
                               public syncer::DeviceInfoTracker::Observer {
 public:
  // `keychain_account` is the `kSecAttrAccount` of this profile's proof item
  // and must not be empty. `network_time_tracker` may be null, and may be
  // destroyed before this service. The other pointers must not be null.
  // `device_info_sync_service` must stay valid until `Shutdown()`; `clock` and
  // `tick_clock` must outlive this service.
  ColocationProofService(
      std::string keychain_account,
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

  // syncer::DeviceInfoTracker::Observer:
  void OnDeviceInfoChange() override;

  // Runs `task` on the Keychain sequence, after any writes already posted.
  void PostKeychainTaskForTesting(base::OnceClosure task);

 private:
  class NetworkTimeObserverImpl;

  // Local `DeviceInfo` fields a proof was made for. `guid` isn't in the proof
  // or its Keychain account; tracking it prepares `OnDeviceInfoChange()` to
  // rotate the key when the client ID changes.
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

  const syncer::DeviceInfo* GetLocalDeviceInfo() const;
  // Returns the state of the pending sign, else of the pending Keychain write,
  // else of the last successful write, else `nullptr`.
  const DeviceKeyState* GetTargetState() const;
  void OnLocalDeviceInfoReady();
  void OnRefreshTimerFired();
  void ScheduleRefresh(base::TimeDelta delay);
  void OnNetworkTimeAvailable();
  void OnNetworkTimeTrackerDestroyed();

  // Starts signing a proof, or asks `signer_` to publish a key if local
  // `DeviceInfo` has none. Returns true if signing started, including
  // synchronously while publishing.
  bool StartWrite();
  // Like `StartWrite()`, but schedules a retry if no sign started.
  void StartWriteOrScheduleRetry();
  void OnPayloadSigned(uint64_t sign_generation,
                       std::string guid,
                       std::vector<uint8_t> published_at_start,
                       int64_t seconds,
                       std::optional<ColocationSignature> signature);
  void OnKeychainWriteComplete(uint64_t sign_generation,
                               uint64_t keychain_write_generation,
                               DeviceKeyState written_state,
                               bool wrote);

  const std::string keychain_account_;
  raw_ptr<syncer::DeviceInfoSyncService> device_info_sync_service_;
  raw_ptr<network_time::NetworkTimeTracker> network_time_tracker_;
  std::unique_ptr<ColocationProofSigner> signer_;
  const raw_ptr<const base::Clock> clock_;

  base::ScopedObservation<syncer::DeviceInfoTracker,
                          syncer::DeviceInfoTracker::Observer>
      device_info_observation_{this};
  base::CallbackListSubscription local_device_info_ready_subscription_;
  std::unique_ptr<NetworkTimeObserverImpl> network_time_observer_;
  base::WallClockTimer refresh_timer_;

  // True if a local-clock write has started and no network-time write has
  // started since.
  bool waiting_for_network_time_ = false;
  // Incremented for each sign and each Keychain write to detect stale replies.
  uint64_t sign_generation_ = 0;
  uint64_t keychain_write_generation_ = 0;
  std::optional<DeviceKeyState> signing_state_;
  std::optional<DeviceKeyState> writing_state_;
  std::optional<DeviceKeyState> last_written_state_;

  SEQUENCE_CHECKER(sequence_checker_);
  base::WeakPtrFactory<ColocationProofService> weak_ptr_factory_{this};
};

}  // namespace browser_actuator

#endif  // CHROME_BROWSER_BROWSER_ACTUATOR_COLOCATION_COLOCATION_PROOF_SERVICE_H_
