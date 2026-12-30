// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sync_sessions/fake_cross_device_tabs_service.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"

namespace sync_sessions {

FakeCrossDeviceTabsService::FakeCrossDeviceTabsService() = default;
FakeCrossDeviceTabsService::~FakeCrossDeviceTabsService() = default;

void FakeCrossDeviceTabsService::Shutdown() {
  if (is_shutdown_) {
    return;
  }
  is_shutdown_ = true;
  all_remote_devices_.clear();
  observers_.Notify(&Observer::OnCrossDeviceTabsServiceShutdown);
  observers_.Clear();
}

CrossDeviceTabsService::Snapshot FakeCrossDeviceTabsService::GetSnapshot()
    const {
  CHECK(!is_shutdown_);
  return {};
}

std::vector<CrossDeviceTabsService::RemoteDeviceVisibilityEntry>
FakeCrossDeviceTabsService::GetAllRemoteDevices() const {
  CHECK(!is_shutdown_);
  return all_remote_devices_;
}

void FakeCrossDeviceTabsService::SetDeviceVisibility(
    std::string_view cache_guid,
    SessionVisibility visibility) {
  CHECK(!is_shutdown_);
  CHECK(!cache_guid.empty());
  visibility_updates_.emplace_back(std::string(cache_guid), visibility);

  bool changed = false;
  for (CrossDeviceTabsService::RemoteDeviceVisibilityEntry& entry :
       all_remote_devices_) {
    if (entry.device.cache_guid == cache_guid &&
        entry.visibility != visibility) {
      entry.visibility = visibility;
      changed = true;
    }
  }
  if (changed) {
    NotifyObservers();
  }
}

void FakeCrossDeviceTabsService::AddObserver(Observer* observer) {
  CHECK(observer);
  CHECK(!is_shutdown_);
  observers_.AddObserver(observer);
}

void FakeCrossDeviceTabsService::RemoveObserver(Observer* observer) {
  CHECK(observer);
  observers_.RemoveObserver(observer);
}

void FakeCrossDeviceTabsService::SetAllRemoteDevices(
    std::vector<CrossDeviceTabsService::RemoteDeviceVisibilityEntry> devices) {
  all_remote_devices_ = std::move(devices);
}

void FakeCrossDeviceTabsService::NotifyObservers() {
  observers_.Notify(&Observer::OnCrossDeviceTabsChanged);
}

}  // namespace sync_sessions
