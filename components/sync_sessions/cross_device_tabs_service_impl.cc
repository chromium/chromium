// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sync_sessions/cross_device_tabs_service_impl.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/flat_map.h"
#include "base/notimplemented.h"
#include "base/time/time.h"
#include "base/version.h"
#include "build/build_config.h"
#include "components/history/core/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/signin/core/browser/account_list_utils.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_utils.h"
#include "components/sync/base/data_type.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_service_utils.h"
#include "components/sync/service/sync_user_settings.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/device_info_tracker.h"
#include "components/sync_device_info/remote_device_info.h"
#include "components/sync_sessions/session_sync_prefs.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include "components/signin/public/base/signin_pref_names.h"
#endif

namespace sync_sessions {

namespace {

// Active recency cutoff for remote devices, matching the 14-day cross-device
// expiry window.
constexpr base::TimeDelta kActiveRecencyThreshold = base::Days(14);

struct ResolvedRemoteDevices {
  std::vector<CrossDeviceTabsService::RemoteDeviceTabsEntry> visible_devices;
  bool has_any_remote_device = false;
};

bool IsSigninPossible([[maybe_unused]] const PrefService& profile_prefs) {
#if BUILDFLAG(IS_CHROMEOS)
  // In-browser sign-in is not supported on ChromeOS because accounts are
  // managed at the OS level (for example, in Managed Guest or kiosk sessions).
  return false;
#else
  return profile_prefs.GetBoolean(prefs::kSigninAllowed);
#endif  // BUILDFLAG(IS_CHROMEOS)
}

// Resolves the best eligible web-signed-in account for an account-aware
// sign-in promo, honoring `account_preview_data_service` when available.
std::optional<AccountInfo> ResolveWebSignedInPromoAccount(
    const signin::IdentityManager& identity_manager,
    const PrefService* local_state,
    const signin::AccountPreviewDataService* account_preview_data_service) {
  CHECK(!identity_manager.HasPrimaryAccount(signin::ConsentLevel::kSignin));
  AccountInfo account = signin::GetSingleAccountForPromos(
      &identity_manager, account_preview_data_service, local_state);
  if (account.IsEmpty()) {
    return std::nullopt;
  }
  return account;
}

// Resolves `AccountInfo` for the primary account in sign-in pending or sync
// paused states when seeded in `IdentityManager` (extended fields may still be
// loading), or `std::nullopt` if not yet available.
std::optional<AccountInfo> ResolvePrimaryAccountInfo(
    const signin::IdentityManager& identity_manager) {
  const CoreAccountInfo primary_account =
      identity_manager.GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  CHECK(!primary_account.IsEmpty());
  AccountInfo account =
      identity_manager.FindExtendedAccountInfo(primary_account);
  if (account.IsEmpty()) {
    return std::nullopt;
  }
  return account;
}

// Returns a `Snapshot` (`kUnavailable`, `kSignedOut`, or `kSignInPending`,
// along with any eligible `promo_account`) when the user does not have an
// active signed-in primary account, or `std::nullopt` when signed in and
// active.
std::optional<CrossDeviceTabsService::Snapshot> ResolveNonSignedInSnapshot(
    const signin::IdentityManager& identity_manager,
    const PrefService& profile_prefs,
    const PrefService* local_state,
    const signin::AccountPreviewDataService* account_preview_data_service) {
  CrossDeviceTabsService::Snapshot snapshot;
  switch (signin::GetSignedInState(&identity_manager)) {
    case signin::SignedInState::kSignedOut:
      snapshot.status = IsSigninPossible(profile_prefs)
                            ? CrossDeviceTabsService::Status::kSignedOut
                            : CrossDeviceTabsService::Status::kUnavailable;
      break;

    case signin::SignedInState::kWebOnlySignedIn:
      if (!IsSigninPossible(profile_prefs)) {
        snapshot.status = CrossDeviceTabsService::Status::kUnavailable;
        break;
      }
      snapshot.promo_account = ResolveWebSignedInPromoAccount(
          identity_manager, local_state, account_preview_data_service);
      snapshot.status = CrossDeviceTabsService::Status::kSignedOut;
      break;

    case signin::SignedInState::kSignInPending:
    case signin::SignedInState::kSyncPaused:
      snapshot.status = CrossDeviceTabsService::Status::kSignInPending;
      snapshot.promo_account = ResolvePrimaryAccountInfo(identity_manager);
      break;

    case signin::SignedInState::kSignedIn:
    case signin::SignedInState::kSyncing:
      return std::nullopt;
  }
  return snapshot;
}

// Returns whether `raw_device` is an Android client predating M156 (the first
// full milestone after crrev.com/c/8369905 landed mid-M155). Strips any channel
// or developer-build suffix appended after the first space by
// `version_info::GetVersionStringWithModifier()`. Unparsable versions fail open
// so live tabs are not suppressed.
bool IsLegacyAndroidSessionsInvalidationsClient(
    const syncer::DeviceInfo& raw_device) {
  if (raw_device.os_type() != syncer::DeviceInfo::OsType::kAndroid) {
    return false;
  }
  const std::string_view version_str(raw_device.chrome_version());
  const base::Version version(version_str.substr(0, version_str.find(' ')));
  if (!version.IsValid()) {
    return true;
  }
  constexpr uint32_t kMinAndroidSessionsInvalidationsMilestone = 156;
  return version.components()[0] < kMinAndroidSessionsInvalidationsMilestone;
}

// Returns whether `raw_device` advertises a non-empty set of interested Sync
// data types that omits `SESSIONS`, used as a proxy for tab sync being disabled
// on that device. An empty `interested_data_types()` set is treated as unknown
// (`kEnabled`).
//
// Tradeoff: `interested_data_types()` reflects invalidation subscriptions
// rather than strictly user-enabled data types. For example,
// `SyncServiceImpl::UpdateDataTypesForInvalidations()` also omits types with
// permanent errors and policy-disabled types while keeping crypto-error types.
// Pre-M156 Android clients stripped `SESSIONS` outside Recent Tabs and are
// unconditionally treated as `kEnabled` here (leaving disabled tab sync on
// those legacy Android clients unhandled rather than suppressing live tabs).
bool HasRemoteDeviceDisabledTabSync(const syncer::DeviceInfo& raw_device) {
  if (IsLegacyAndroidSessionsInvalidationsClient(raw_device)) {
    return false;
  }
  return !raw_device.interested_data_types().empty() &&
         !raw_device.interested_data_types().Has(syncer::SESSIONS);
}

// Builds visible `CrossDeviceTabsService::RemoteDeviceTabsEntry` items in
// recency order from `device_info_tracker`, recording whether any active remote
// device exists before filtering hidden devices.
ResolvedRemoteDevices BuildVisibleEntriesFromDeviceInfoTracker(
    const syncer::DeviceInfoTracker& device_info_tracker,
    const SessionSyncPrefs& session_sync_prefs,
    base::Time now) {
  std::vector<syncer::RemoteDeviceInfo> remote_devices =
      syncer::GetRemoteDeviceInfoSortedList(
          device_info_tracker,
          /*session_last_modified_times=*/
          base::flat_map<std::string, base::Time>(),
          /*min_last_active_time=*/now - kActiveRecencyThreshold);
  ResolvedRemoteDevices resolved;
  const bool visibility_enabled =
      SessionSyncPrefs::IsDeviceTabVisibilityEnabled();
  resolved.has_any_remote_device = !remote_devices.empty();
  resolved.visible_devices.reserve(remote_devices.size());
  for (syncer::RemoteDeviceInfo& remote_device : remote_devices) {
    if (visibility_enabled &&
        session_sync_prefs.GetSessionVisibility(remote_device.cache_guid) ==
            SessionVisibility::kHidden) {
      continue;
    }

    const syncer::DeviceInfo* raw_device =
        device_info_tracker.GetChromeDeviceInfo(remote_device.cache_guid);
    CHECK(raw_device);

    CrossDeviceTabsService::RemoteDeviceTabsEntry entry;
    entry.tab_sync_state =
        HasRemoteDeviceDisabledTabSync(*raw_device)
            ? CrossDeviceTabsService::RemoteDeviceTabSyncState::kDisabled
            : CrossDeviceTabsService::RemoteDeviceTabSyncState::kEnabled;
    entry.device = std::move(remote_device);
    resolved.visible_devices.push_back(std::move(entry));
  }
  return resolved;
}

}  // namespace

CrossDeviceTabsServiceImpl::CrossDeviceTabsServiceImpl(
    PrefService* profile_prefs,
    PrefService* local_state,
    syncer::SyncService* sync_service,
    signin::IdentityManager* identity_manager,
    signin::AccountPreviewDataService* account_preview_data_service,
    syncer::DeviceInfoTracker* device_info_tracker)
    : profile_prefs_(profile_prefs),
      local_state_(local_state),
      sync_service_(sync_service),
      identity_manager_(identity_manager),
      account_preview_data_service_(account_preview_data_service),
      device_info_tracker_(device_info_tracker) {
  CHECK(profile_prefs_);
  CHECK(sync_service_);
  CHECK(identity_manager_);
  session_sync_prefs_.emplace(profile_prefs_);
}

CrossDeviceTabsServiceImpl::~CrossDeviceTabsServiceImpl() = default;

CrossDeviceTabsService::Snapshot CrossDeviceTabsServiceImpl::GetSnapshot()
    const {
  CrossDeviceTabsService::Snapshot snapshot;
  if (is_shutdown_ || sync_service_->IsLocalSyncEnabled() ||
      IsDisabledByEnterprisePolicyOrCustodian()) {
    snapshot.status = CrossDeviceTabsService::Status::kUnavailable;
    return snapshot;
  }

  if (std::optional<Snapshot> non_signed_in_snapshot =
          ResolveNonSignedInSnapshot(*identity_manager_, *profile_prefs_,
                                     local_state_,
                                     account_preview_data_service_)) {
    return *std::move(non_signed_in_snapshot);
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

  // TODO(crbug.com/570417844): Populate open tabs, high-precision session
  // timestamps, and a startup fallback via `SessionSyncBridge`.
  if (!device_info_tracker_ || !device_info_tracker_->IsSyncing()) {
    snapshot.status = CrossDeviceTabsService::Status::kNoOtherDevices;
    return snapshot;
  }

  ResolvedRemoteDevices resolved = BuildVisibleEntriesFromDeviceInfoTracker(
      *device_info_tracker_, *session_sync_prefs_, base::Time::Now());
  if (!resolved.has_any_remote_device) {
    snapshot.status = CrossDeviceTabsService::Status::kNoOtherDevices;
    return snapshot;
  }

  if (resolved.visible_devices.empty()) {
    snapshot.status = CrossDeviceTabsService::Status::kAllDevicesHidden;
    return snapshot;
  }

  snapshot.status = CrossDeviceTabsService::Status::kAvailable;
  snapshot.visible_devices = std::move(resolved.visible_devices);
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
  session_sync_prefs_.reset();
  profile_prefs_ = nullptr;
  local_state_ = nullptr;
  sync_service_ = nullptr;
  identity_manager_ = nullptr;
  account_preview_data_service_ = nullptr;
  device_info_tracker_ = nullptr;
}

bool CrossDeviceTabsServiceImpl::IsDisabledByEnterprisePolicyOrCustodian()
    const {
  // TODO(crbug.com/570417844): Reconsider this `LINT.IfChange` approach and
  // replace it with a proper shared mechanism to resolve datatype precondition
  // state (for example, decoupling `HistoryDataTypeControllerHelper` or
  // exposing datatype precondition state on `SyncService`).
  // LINT.IfChange(SessionSyncPreconditions)
  if (profile_prefs_->GetBoolean(prefs::kSavingBrowserHistoryDisabled)) {
    return true;
  }
  // LINT.ThenChange()
  return !syncer::IsSyncingUserSelectableTypesAllowedByPolicy(
      sync_service_, {syncer::UserSelectableType::kTabs});
}

}  // namespace sync_sessions
