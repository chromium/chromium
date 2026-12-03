// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SYNC_SESSIONS_CROSS_DEVICE_TABS_SERVICE_IMPL_H_
#define COMPONENTS_SYNC_SESSIONS_CROSS_DEVICE_TABS_SERVICE_IMPL_H_

#include <string_view>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "components/sync_sessions/cross_device_tabs_service.h"
#include "components/sync_sessions/session_sync_prefs.h"

class PrefService;

namespace signin {
class IdentityManager;
}  // namespace signin

namespace syncer {
class SyncService;
}  // namespace syncer

namespace sync_sessions {

class CrossDeviceTabsServiceImpl final : public CrossDeviceTabsService {
 public:
  // `pref_service`, `sync_service`, and `identity_manager` must be non-null
  // and remain valid until `Shutdown()` or destruction.
  CrossDeviceTabsServiceImpl(PrefService* pref_service,
                             syncer::SyncService* sync_service,
                             signin::IdentityManager* identity_manager);

  CrossDeviceTabsServiceImpl(const CrossDeviceTabsServiceImpl&) = delete;
  CrossDeviceTabsServiceImpl& operator=(const CrossDeviceTabsServiceImpl&) =
      delete;

  ~CrossDeviceTabsServiceImpl() override;

  // CrossDeviceTabsService:
  Snapshot GetSnapshot() const override;
  std::vector<RemoteDeviceVisibilityEntry> GetAllRemoteDevices() const override;
  void SetDeviceVisibility(std::string_view cache_guid,
                           SessionVisibility visibility) override;
  void AddObserver(Observer* observer) override;
  void RemoveObserver(Observer* observer) override;

  // KeyedService:
  void Shutdown() override;

 private:
  bool is_shutdown_ = false;
  raw_ptr<PrefService> pref_service_;
  raw_ptr<syncer::SyncService> sync_service_;
  raw_ptr<signin::IdentityManager> identity_manager_;
};

}  // namespace sync_sessions

#endif  // COMPONENTS_SYNC_SESSIONS_CROSS_DEVICE_TABS_SERVICE_IMPL_H_
