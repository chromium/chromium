// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SYNC_SESSIONS_CROSS_DEVICE_TABS_SERVICE_IMPL_H_
#define COMPONENTS_SYNC_SESSIONS_CROSS_DEVICE_TABS_SERVICE_IMPL_H_

#include <optional>
#include <string_view>
#include <vector>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/observer_list.h"
#include "base/scoped_observation.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/sync/service/sync_service_observer.h"
#include "components/sync_device_info/device_info_tracker.h"
#include "components/sync_sessions/cross_device_tabs_service.h"
#include "components/sync_sessions/session_sync_prefs.h"

class PrefService;

namespace signin {
class AccountPreviewDataService;
}  // namespace signin

namespace syncer {
class SyncService;
}  // namespace syncer

namespace sync_sessions {

class SessionSyncService;

// Observes upstream services only while at least one observer is registered.
class CrossDeviceTabsServiceImpl final
    : public CrossDeviceTabsService,
      public syncer::DeviceInfoTracker::Observer,
      public syncer::SyncServiceObserver,
      public signin::IdentityManager::Observer {
 public:
  // `profile_prefs` holds per-profile preferences (`Profile::GetPrefs()`),
  // whereas `local_state` holds browser-process preferences
  // (`BrowserProcess::local_state()`, used to check enterprise sign-in
  // username restrictions). `profile_prefs`, `sync_service`,
  // `identity_manager`, `device_info_tracker`, and `session_sync_service` must
  // be non-null, and `sync_service->IsLocalSyncEnabled()` must be false;
  // `local_state` and `account_preview_data_service` may be null. Non-null
  // arguments must remain valid until `Shutdown()` or destruction.
  CrossDeviceTabsServiceImpl(
      PrefService* profile_prefs,
      PrefService* local_state,
      syncer::SyncService* sync_service,
      signin::IdentityManager* identity_manager,
      signin::AccountPreviewDataService* account_preview_data_service,
      syncer::DeviceInfoTracker* device_info_tracker,
      SessionSyncService* session_sync_service);

  CrossDeviceTabsServiceImpl(const CrossDeviceTabsServiceImpl&) = delete;
  CrossDeviceTabsServiceImpl& operator=(const CrossDeviceTabsServiceImpl&) =
      delete;

  ~CrossDeviceTabsServiceImpl() override;

  // CrossDeviceTabsService:
  Snapshot GetSnapshot() const override;
  std::vector<RemoteDeviceVisibilityEntry> GetAllRemoteDevices() const override;
  void SetDeviceVisibility(std::string_view cache_guid,
                           SessionVisibility visibility) override;
  void AddObserver(CrossDeviceTabsService::Observer* observer) override;
  void RemoveObserver(CrossDeviceTabsService::Observer* observer) override;

  // KeyedService:
  void Shutdown() override;

  // syncer::DeviceInfoTracker::Observer:
  void OnDeviceInfoChange() override;

  // syncer::SyncServiceObserver:
  void OnStateChanged(syncer::SyncService* sync) override;
  void OnSyncShutdown(syncer::SyncService* sync) override;

  // signin::IdentityManager::Observer:
  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event_details) override;
  void OnRefreshTokenUpdatedForAccount(
      const CoreAccountInfo& account_info) override;
  void OnRefreshTokenRemovedForAccount(
      const CoreAccountId& account_id) override;
  void OnRefreshTokensLoaded() override;
  void OnErrorStateOfRefreshTokenUpdatedForAccount(
      const CoreAccountInfo& account_info,
      const GoogleServiceAuthError& error,
      signin_metrics::SourceForRefreshTokenOperation token_operation_source)
      override;
  void OnAccountsInCookieUpdated(
      const signin::AccountsInCookieJarInfo& accounts_in_cookie_jar_info,
      const GoogleServiceAuthError& error) override;
  void OnExtendedAccountInfoUpdated(const AccountInfo& info) override;
  void OnExtendedAccountInfoRemoved(const AccountInfo& info) override;
  void OnIdentityManagerShutdown(
      signin::IdentityManager* identity_manager) override;

 private:
  bool IsDisabledByEnterprisePolicyOrCustodian() const;

  void StartObservingUpstream();
  void StopObservingUpstream();
  void NotifyObservers();

  bool is_shutdown_ = false;
  bool is_observing_upstream_ = false;
  bool is_notifying_observers_ = false;
  raw_ptr<PrefService> profile_prefs_;
  raw_ptr<PrefService> local_state_;
  // Populated until `Shutdown()`, when it is reset before `profile_prefs_` is
  // cleared.
  std::optional<SessionSyncPrefs> session_sync_prefs_;
  raw_ptr<syncer::SyncService> sync_service_;
  raw_ptr<signin::IdentityManager> identity_manager_;
  raw_ptr<signin::AccountPreviewDataService> account_preview_data_service_;
  raw_ptr<syncer::DeviceInfoTracker> device_info_tracker_;
  // TODO(crbug.com/593074561): Design the replacement architecture when
  // deprecating `SessionSyncService` and split out the remaining session
  // sync logic (bridge ownership, `OpenTabsUIDelegate`, and foreign-session
  // change notifications) instead of depending on `SessionSyncService` here.
  raw_ptr<SessionSyncService> session_sync_service_;

  base::ObserverList<CrossDeviceTabsService::Observer> observers_;
  base::CallbackListSubscription foreign_sessions_subscription_;
  base::ScopedObservation<syncer::DeviceInfoTracker,
                          syncer::DeviceInfoTracker::Observer>
      device_info_observation_{this};
  base::ScopedObservation<syncer::SyncService, syncer::SyncServiceObserver>
      sync_service_observation_{this};
  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      identity_manager_observation_{this};
  PrefChangeRegistrar pref_change_registrar_;
};

}  // namespace sync_sessions

#endif  // COMPONENTS_SYNC_SESSIONS_CROSS_DEVICE_TABS_SERVICE_IMPL_H_
