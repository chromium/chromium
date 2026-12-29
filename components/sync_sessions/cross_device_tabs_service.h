// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SYNC_SESSIONS_CROSS_DEVICE_TABS_SERVICE_H_
#define COMPONENTS_SYNC_SESSIONS_CROSS_DEVICE_TABS_SERVICE_H_

#include <optional>
#include <string_view>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/observer_list_types.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/sync_device_info/remote_device_info.h"
#include "components/sync_sessions/session_sync_prefs.h"

namespace sessions {
struct SessionTab;
}  // namespace sessions

namespace sync_sessions {

// Profile-scoped service providing a unified view of cross-device tab
// eligibility, active remote devices, and visible foreign tabs for
// desktop UI surfaces. Must be used on the UI thread.
class CrossDeviceTabsService : public KeyedService {
 public:
  // High-level availability state for cross-device tab UIs, evaluated as a
  // prioritized list in declaration order (the first matching state wins).
  enum class Status {
    // Unavailable due to disabled browser history, policy/custodian restriction
    // on `kTabs`, or sign-in being unsupported or disallowed
    // (`prefs::kSigninAllowed` false or ChromeOS) while signed out.
    kUnavailable,
    // Signed out (`Snapshot::promo_account` is populated when an
    // eligible web-signed-in account is available).
    kSignedOut,
    // Primary account requires reauthentication
    // (`signin::SignedInState::kSignInPending` or
    // `signin::SignedInState::kSyncPaused`).
    kSignInPending,
    // Signed in, but local tab sync is off (not opted in).
    kLocalTabSyncOff,
    // No remote devices active within 14 days, or upstream device or
    // foreign-session data is not yet available.
    kNoOtherDevices,
    // All active remote devices are hidden locally.
    kAllDevicesHidden,
    // At least one visible remote device exists (check per-device
    // `tab_sync_state` and `open_tabs`).
    kAvailable,
  };

  // Tab-sync state of an individual remote device.
  enum class RemoteDeviceTabSyncState {
    // Tab sync is disabled on the remote device.
    kDisabled,
    // Tab sync is enabled (or unknown) on the remote device.
    kEnabled,
  };

  // Metadata, tab-sync status, and open tabs for one visible remote device.
  struct RemoteDeviceTabsEntry {
    RemoteDeviceTabsEntry();
    RemoteDeviceTabsEntry(const RemoteDeviceTabsEntry&);
    RemoteDeviceTabsEntry& operator=(const RemoteDeviceTabsEntry&);
    RemoteDeviceTabsEntry(RemoteDeviceTabsEntry&&) noexcept;
    RemoteDeviceTabsEntry& operator=(RemoteDeviceTabsEntry&&) noexcept;
    ~RemoteDeviceTabsEntry();

    syncer::RemoteDeviceInfo device;
    RemoteDeviceTabSyncState tab_sync_state =
        RemoteDeviceTabSyncState::kEnabled;
    // Presentable tabs ordered most-recent-first across windows. Non-null,
    // valid only during the current task. Always empty when `kDisabled`, and
    // may also be empty when `kEnabled` (e.g. zero-tab devices).
    std::vector<raw_ptr<const sessions::SessionTab>> open_tabs;
  };

  // Metadata and local visibility state for one active remote device.
  struct RemoteDeviceVisibilityEntry {
    RemoteDeviceVisibilityEntry();
    RemoteDeviceVisibilityEntry(const RemoteDeviceVisibilityEntry&);
    RemoteDeviceVisibilityEntry& operator=(const RemoteDeviceVisibilityEntry&);
    RemoteDeviceVisibilityEntry(RemoteDeviceVisibilityEntry&&) noexcept;
    RemoteDeviceVisibilityEntry& operator=(
        RemoteDeviceVisibilityEntry&&) noexcept;
    ~RemoteDeviceVisibilityEntry();

    syncer::RemoteDeviceInfo device;
    SessionVisibility visibility = SessionVisibility::kVisible;
  };

  // Point-in-time snapshot of cross-device tab state. Do not cache across
  // tasks, Sync updates, or `Shutdown()`.
  struct Snapshot {
    Snapshot();
    Snapshot(const Snapshot&);
    Snapshot& operator=(const Snapshot&);
    Snapshot(Snapshot&&) noexcept;
    Snapshot& operator=(Snapshot&&) noexcept;
    ~Snapshot();

    Status status = Status::kUnavailable;
    // Populated for `kSignedOut` when an eligible web-signed-in account exists,
    // or for `kSignInPending` when `AccountInfo` is available (extended fields
    // such as full name or avatar may still be loading); `std::nullopt`
    // otherwise.
    std::optional<AccountInfo> promo_account;
    // Recency-ordered active remote devices for `kAvailable`.
    std::vector<RemoteDeviceTabsEntry> visible_devices;
  };

  // Observer notified on state changes and service shutdown.
  class Observer : public base::CheckedObserver {
   public:
    virtual void OnCrossDeviceTabsChanged();
    virtual void OnCrossDeviceTabsServiceShutdown();

   protected:
    ~Observer() override;
  };

  CrossDeviceTabsService();
  CrossDeviceTabsService(const CrossDeviceTabsService&) = delete;
  CrossDeviceTabsService& operator=(const CrossDeviceTabsService&) = delete;
  ~CrossDeviceTabsService() override;

  // Resolves the current cross-device tab snapshot and visible remote devices.
  // Must not be called after `Shutdown()`.
  virtual Snapshot GetSnapshot() const = 0;

  // Returns active remote devices (within 14 days) in recency order, including
  // hidden/zero-session devices (empty if unavailable, signed out, reauth
  // required, or `DeviceInfoTracker` is not yet syncing). Must only be called
  // before `Shutdown()` when
  // `SessionSyncPrefs::IsDeviceTabVisibilityEnabled()` is true.
  virtual std::vector<RemoteDeviceVisibilityEntry> GetAllRemoteDevices()
      const = 0;

  // Updates local visibility for non-empty `cache_guid` (matching
  // `syncer::RemoteDeviceInfo::cache_guid`), notifying observers on change.
  // Must only be called before `Shutdown()` when
  // `SessionSyncPrefs::IsDeviceTabVisibilityEnabled()` is true. No-op if
  // unavailable or signed out/reauth required. Tags are stored
  // without remote-device validation and pruned later by `SessionSyncBridge`
  // GC.
  // TODO(crbug.com/570417844): Move hidden-device GC out of
  // `SessionSyncBridge` so `DeviceInfoTracker` entries without a foreign
  // session (zero-session and remote-tab-sync-off devices) are retained before
  // enabling `kDeviceTabVisibilitySettings`.
  virtual void SetDeviceVisibility(std::string_view cache_guid,
                                   SessionVisibility visibility) = 0;

  // Registers or unregisters a non-null `observer` for coarse-grained updates
  // across foreign sessions, `DeviceInfo`, Sync, identity, visibility prefs,
  // and `kSavingBrowserHistoryDisabled` / `kSigninAllowed`. Spurious
  // notifications may fire; `AccountPreviewDataService` fetches do not notify.
  // `AddObserver()` must not be called after `Shutdown()`; `RemoveObserver()`
  // remains safe after `Shutdown()` (for example, from
  // `OnCrossDeviceTabsServiceShutdown()`).
  virtual void AddObserver(Observer* observer) = 0;
  virtual void RemoveObserver(Observer* observer) = 0;
};

}  // namespace sync_sessions

#endif  // COMPONENTS_SYNC_SESSIONS_CROSS_DEVICE_TABS_SERVICE_H_
