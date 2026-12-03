// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sync_sessions/cross_device_tabs_service_impl.h"

#include <optional>
#include <string_view>
#include <vector>

#include "base/check.h"
#include "base/notimplemented.h"
#include "build/build_config.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/identity_manager/identity_utils.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_user_settings.h"
#include "components/sync_sessions/session_sync_prefs.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include "components/signin/public/base/signin_pref_names.h"
#endif

namespace sync_sessions {

namespace {

bool IsSigninPossible([[maybe_unused]] const PrefService& pref_service) {
#if BUILDFLAG(IS_CHROMEOS)
  // In-browser sign-in is not supported on ChromeOS because accounts are
  // managed at the OS level (for example, in Managed Guest or kiosk sessions).
  return false;
#else
  return pref_service.GetBoolean(prefs::kSigninAllowed);
#endif  // BUILDFLAG(IS_CHROMEOS)
}

// Returns an early `Status` (`kUnavailable`, `kSignedOut`, or `kSignInPending`)
// when the user does not have an active signed-in primary account, or
// `std::nullopt` when signed in and active.
std::optional<CrossDeviceTabsService::Status> ResolveNonSignedInStatus(
    const signin::IdentityManager& identity_manager,
    const PrefService& pref_service) {
  switch (signin::GetSignedInState(&identity_manager)) {
    case signin::SignedInState::kSignedOut:
    case signin::SignedInState::kWebOnlySignedIn:
      return IsSigninPossible(pref_service)
                 ? CrossDeviceTabsService::Status::kSignedOut
                 : CrossDeviceTabsService::Status::kUnavailable;

    case signin::SignedInState::kSignInPending:
    case signin::SignedInState::kSyncPaused:
      return CrossDeviceTabsService::Status::kSignInPending;

    case signin::SignedInState::kSignedIn:
    case signin::SignedInState::kSyncing:
      return std::nullopt;
  }
}

}  // namespace

CrossDeviceTabsServiceImpl::CrossDeviceTabsServiceImpl(
    PrefService* pref_service,
    syncer::SyncService* sync_service,
    signin::IdentityManager* identity_manager)
    : pref_service_(pref_service),
      sync_service_(sync_service),
      identity_manager_(identity_manager) {
  CHECK(pref_service_);
  CHECK(sync_service_);
  CHECK(identity_manager_);
}

CrossDeviceTabsServiceImpl::~CrossDeviceTabsServiceImpl() = default;

CrossDeviceTabsService::Snapshot CrossDeviceTabsServiceImpl::GetSnapshot()
    const {
  CrossDeviceTabsService::Snapshot snapshot;
  if (is_shutdown_ || sync_service_->IsLocalSyncEnabled()) {
    snapshot.status = CrossDeviceTabsService::Status::kUnavailable;
    return snapshot;
  }

  if (std::optional<Status> status =
          ResolveNonSignedInStatus(*identity_manager_, *pref_service_)) {
    snapshot.status = *status;
    return snapshot;
  }

  // Check `kTabs` rather than `kHistory && kTabs`: in UNO Account Settings,
  // the merged History and Tabs toggle sets both together (and renders as on
  // when `kTabs` is selected), while legacy or migrated accounts with `kTabs`
  // enabled and `kHistory` off still actively sync `SESSIONS`.
  if (!sync_service_->GetUserSettings()->GetSelectedTypes().Has(
          syncer::UserSelectableType::kTabs)) {
    snapshot.status = CrossDeviceTabsService::Status::kLocalTabSyncOff;
    return snapshot;
  }

  // TODO(crbug.com/570417844): Resolve policy gates and remote devices.
  snapshot.status = CrossDeviceTabsService::Status::kNoOtherDevices;
  return snapshot;
}

std::vector<CrossDeviceTabsService::RemoteDeviceVisibilityEntry>
CrossDeviceTabsServiceImpl::GetAllRemoteDevices() const {
  // TODO(crbug.com/572717502): Implement device visibility listing.
  NOTIMPLEMENTED();
  return {};
}

void CrossDeviceTabsServiceImpl::SetDeviceVisibility(
    std::string_view cache_guid,
    SessionVisibility visibility) {
  // TODO(crbug.com/572717502): Implement visibility updates.
  NOTIMPLEMENTED();
}

void CrossDeviceTabsServiceImpl::AddObserver(Observer* observer) {
  // TODO(crbug.com/570417844): Implement upstream observation.
  NOTIMPLEMENTED();
}

void CrossDeviceTabsServiceImpl::RemoveObserver(Observer* observer) {
  // TODO(crbug.com/570417844): Implement upstream observation.
  NOTIMPLEMENTED();
}

void CrossDeviceTabsServiceImpl::Shutdown() {
  is_shutdown_ = true;
  pref_service_ = nullptr;
  sync_service_ = nullptr;
  identity_manager_ = nullptr;
}

}  // namespace sync_sessions
