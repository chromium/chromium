// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SYNC_SESSIONS_FAKE_CROSS_DEVICE_TABS_SERVICE_H_
#define COMPONENTS_SYNC_SESSIONS_FAKE_CROSS_DEVICE_TABS_SERVICE_H_

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/observer_list.h"
#include "components/sync_sessions/cross_device_tabs_service.h"
#include "components/sync_sessions/session_sync_prefs.h"

namespace sync_sessions {

// Fake `CrossDeviceTabsService` for UI unit tests.
//
// Skips the `SessionSyncPrefs::IsDeviceTabVisibilityEnabled()` check.
// `SetDeviceVisibility()` only updates `all_remote_devices_` and only notifies
// observers when an existing entry's visibility changes (unlike the real
// service, which also stores unknown hidden `cache_guid`s).
class FakeCrossDeviceTabsService : public CrossDeviceTabsService {
 public:
  FakeCrossDeviceTabsService();
  FakeCrossDeviceTabsService(const FakeCrossDeviceTabsService&) = delete;
  FakeCrossDeviceTabsService& operator=(const FakeCrossDeviceTabsService&) =
      delete;
  ~FakeCrossDeviceTabsService() override;

  // KeyedService:
  void Shutdown() override;

  // CrossDeviceTabsService:
  Snapshot GetSnapshot() const override;
  std::vector<RemoteDeviceVisibilityEntry> GetAllRemoteDevices() const override;
  void SetDeviceVisibility(std::string_view cache_guid,
                           SessionVisibility visibility) override;
  void AddObserver(Observer* observer) override;
  void RemoveObserver(Observer* observer) override;

  void SetAllRemoteDevices(std::vector<RemoteDeviceVisibilityEntry> devices);
  void NotifyObservers();

  bool HasObservers() const { return !observers_.empty(); }

  const std::vector<std::pair<std::string, SessionVisibility>>&
  visibility_updates() const {
    return visibility_updates_;
  }

 private:
  bool is_shutdown_ = false;
  std::vector<RemoteDeviceVisibilityEntry> all_remote_devices_;
  std::vector<std::pair<std::string, SessionVisibility>> visibility_updates_;
  base::ObserverList<Observer> observers_;
};

}  // namespace sync_sessions

#endif  // COMPONENTS_SYNC_SESSIONS_FAKE_CROSS_DEVICE_TABS_SERVICE_H_
