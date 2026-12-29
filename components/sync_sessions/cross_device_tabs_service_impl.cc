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

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/containers/flat_map.h"
#include "base/containers/to_vector.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/notreached.h"
#include "base/time/time.h"
#include "base/version.h"
#include "build/build_config.h"
#include "components/history/core/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/sessions/core/session_types.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/browser/account_list_utils.h"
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
#include "components/sync_sessions/open_tabs_ui_delegate.h"
#include "components/sync_sessions/session_sync_prefs.h"
#include "components/sync_sessions/session_sync_service.h"
#include "components/sync_sessions/synced_session.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include "components/signin/public/base/signin_pref_names.h"
#endif

namespace sync_sessions {

namespace {

// Active recency cutoff for remote devices and foreign sessions, matching the
// 14-day cross-device expiry window.
constexpr base::TimeDelta kActiveRecencyThreshold = base::Days(14);

struct ResolvedRemoteDevices {
  std::vector<CrossDeviceTabsService::RemoteDeviceTabsEntry> visible_devices;
  bool has_any_remote_device = false;
};

// Returns whether `identity_manager` has an active primary account without a
// persistent refresh-token auth error.
bool IsSignedInAndActive(const signin::IdentityManager& identity_manager) {
  const signin::SignedInState signed_in_state =
      signin::GetSignedInState(&identity_manager);
  // TODO(crbug.com/599772165): Decide whether to exclude `kSyncing`.
  return signed_in_state == signin::SignedInState::kSignedIn ||
         signed_in_state == signin::SignedInState::kSyncing;
}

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

// Collects high-precision modification times for named foreign sessions on
// devices that have not disabled `SESSIONS` sync and that are not older than
// `kActiveRecencyThreshold`. Queries `ForeignSessionFilter::kAll` (`NAMED`)
// rather than `GetAllForeignSessionLastModifiedTimes()` (`PRESENTABLE`) so
// zero-tab and New Tab Page-only devices retain their recent session header
// timestamps. Callers rely on this map both for timestamp enrichment and to
// omit expired open tabs.
base::flat_map<std::string, base::Time> BuildForeignSessionTimestampsMap(
    const syncer::DeviceInfoTracker& device_info_tracker,
    OpenTabsUIDelegate& open_tabs,
    base::Time now) {
  const std::vector<const SyncedSession*> sessions =
      open_tabs.GetAllForeignSessions(
          OpenTabsUIDelegate::ForeignSessionFilter::kAll);

  std::vector<std::pair<std::string, base::Time>> timestamps;
  timestamps.reserve(sessions.size());
  for (const SyncedSession* session : sessions) {
    CHECK(session);
    const syncer::DeviceInfo* raw_device =
        device_info_tracker.GetChromeDeviceInfo(session->GetSessionTag());
    if (!raw_device || HasRemoteDeviceDisabledTabSync(*raw_device) ||
        now - session->GetModifiedTime() > kActiveRecencyThreshold) {
      // Omit sessions without a matching Chrome `DeviceInfo`, sessions from
      // devices with tab sync disabled (the device is still surfaced as
      // `kDisabled`, without letting stale server session timestamps override
      // `DeviceInfo` recency), and sessions older than
      // `kActiveRecencyThreshold`.
      continue;
    }
    timestamps.emplace_back(session->GetSessionTag(),
                            session->GetModifiedTime());
  }
  return base::flat_map<std::string, base::Time>(std::move(timestamps));
}

// Queries `open_tabs` for presentable open tabs belonging to `cache_guid`.
std::vector<raw_ptr<const sessions::SessionTab>> GetPresentableForeignTabs(
    OpenTabsUIDelegate& open_tabs,
    const std::string& cache_guid) {
  return base::ToVector(open_tabs.GetForeignSessionTabs(cache_guid),
                        [](const sessions::SessionTab* tab) {
                          CHECK(tab);
                          return raw_ptr<const sessions::SessionTab>(tab);
                        });
}

// Builds visible `CrossDeviceTabsService::RemoteDeviceTabsEntry` items in
// recency order from `device_info_tracker` and `open_tabs`, recording whether
// any active remote device exists before filtering hidden devices.
ResolvedRemoteDevices BuildVisibleRemoteDeviceEntries(
    const syncer::DeviceInfoTracker& device_info_tracker,
    OpenTabsUIDelegate& open_tabs,
    const SessionSyncPrefs& session_sync_prefs,
    base::Time now) {
  const base::flat_map<std::string, base::Time> session_timestamps =
      BuildForeignSessionTimestampsMap(device_info_tracker, open_tabs, now);

  std::vector<syncer::RemoteDeviceInfo> remote_devices =
      syncer::GetRemoteDeviceInfoSortedList(
          device_info_tracker, session_timestamps,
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
      // Exclude devices hidden by the user in visibility settings.
      continue;
    }

    const syncer::DeviceInfo* raw_device =
        device_info_tracker.GetChromeDeviceInfo(remote_device.cache_guid);
    CHECK(raw_device);

    CrossDeviceTabsService::RemoteDeviceTabsEntry entry;
    if (HasRemoteDeviceDisabledTabSync(*raw_device)) {
      // Suppress stale server `SessionTab` entities when `SESSIONS` is no
      // longer in the remote device's `interested_data_types()`.
      entry.tab_sync_state =
          CrossDeviceTabsService::RemoteDeviceTabSyncState::kDisabled;
    } else {
      entry.tab_sync_state =
          CrossDeviceTabsService::RemoteDeviceTabSyncState::kEnabled;
      // Only query tabs when `GetAllForeignSessions(kAll)` returned a matching
      // non-expired named session for this device.
      if (session_timestamps.contains(remote_device.cache_guid)) {
        entry.open_tabs =
            GetPresentableForeignTabs(open_tabs, remote_device.cache_guid);
      }
    }

    entry.device = std::move(remote_device);
    resolved.visible_devices.push_back(std::move(entry));
  }
  return resolved;
}

// Builds `CrossDeviceTabsService::RemoteDeviceVisibilityEntry` items for all
// active remote devices (including hidden devices) from
// `device_info_tracker`, enriching timestamps from `open_tabs` when available.
std::vector<CrossDeviceTabsService::RemoteDeviceVisibilityEntry>
BuildVisibilityEntriesFromDeviceInfoTracker(
    const syncer::DeviceInfoTracker& device_info_tracker,
    OpenTabsUIDelegate* open_tabs,
    const SessionSyncPrefs& session_sync_prefs,
    base::Time now) {
  const base::flat_map<std::string, base::Time> session_timestamps =
      open_tabs ? BuildForeignSessionTimestampsMap(device_info_tracker,
                                                   *open_tabs, now)
                : base::flat_map<std::string, base::Time>();

  std::vector<syncer::RemoteDeviceInfo> remote_devices =
      syncer::GetRemoteDeviceInfoSortedList(device_info_tracker,
                                            session_timestamps,
                                            now - kActiveRecencyThreshold);
  std::vector<CrossDeviceTabsService::RemoteDeviceVisibilityEntry> entries;
  entries.reserve(remote_devices.size());
  for (syncer::RemoteDeviceInfo& remote_device : remote_devices) {
    CrossDeviceTabsService::RemoteDeviceVisibilityEntry entry;
    entry.visibility =
        session_sync_prefs.GetSessionVisibility(remote_device.cache_guid);
    entry.device = std::move(remote_device);
    entries.push_back(std::move(entry));
  }
  return entries;
}
}  // namespace

CrossDeviceTabsServiceImpl::CrossDeviceTabsServiceImpl(
    PrefService* profile_prefs,
    PrefService* local_state,
    syncer::SyncService* sync_service,
    signin::IdentityManager* identity_manager,
    signin::AccountPreviewDataService* account_preview_data_service,
    syncer::DeviceInfoTracker* device_info_tracker,
    SessionSyncService* session_sync_service)
    : profile_prefs_(profile_prefs),
      local_state_(local_state),
      sync_service_(sync_service),
      identity_manager_(identity_manager),
      account_preview_data_service_(account_preview_data_service),
      device_info_tracker_(device_info_tracker),
      session_sync_service_(session_sync_service) {
  CHECK(profile_prefs_);
  CHECK(sync_service_);
  CHECK(!sync_service_->IsLocalSyncEnabled());
  CHECK(identity_manager_);
  CHECK(device_info_tracker_);
  CHECK(session_sync_service_);
  session_sync_prefs_.emplace(profile_prefs_);
}

CrossDeviceTabsServiceImpl::~CrossDeviceTabsServiceImpl() {
  StopObservingUpstream();
}

CrossDeviceTabsService::Snapshot CrossDeviceTabsServiceImpl::GetSnapshot()
    const {
  CHECK(!is_shutdown_);
  CrossDeviceTabsService::Snapshot snapshot;
  if (IsDisabledByEnterprisePolicyOrCustodian()) {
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

  OpenTabsUIDelegate* open_tabs =
      session_sync_service_->GetOpenTabsUIDelegate();
  // TODO(crbug.com/570417844): Distinguish sync or passphrase errors blocking
  // `SESSIONS` from cold startup instead of reporting `kNoOtherDevices`.
  if (!open_tabs || !device_info_tracker_->IsSyncing()) {
    // Wait until both `SessionSyncService` and `DeviceInfoTracker` are ready so
    // UIs do not surface stale tabs or unverified foreign sessions during
    // startup.
    snapshot.status = CrossDeviceTabsService::Status::kNoOtherDevices;
    return snapshot;
  }

  ResolvedRemoteDevices resolved =
      BuildVisibleRemoteDeviceEntries(*device_info_tracker_, *open_tabs,
                                      *session_sync_prefs_, base::Time::Now());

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
  CHECK(SessionSyncPrefs::IsDeviceTabVisibilityEnabled());
  CHECK(!is_shutdown_);
  if (!device_info_tracker_->IsSyncing() ||
      IsDisabledByEnterprisePolicyOrCustodian() ||
      !IsSignedInAndActive(*identity_manager_)) {
    return {};
  }

  OpenTabsUIDelegate* open_tabs = nullptr;
  if (sync_service_->GetUserSettings()->GetSelectedTypes().Has(
          syncer::UserSelectableType::kTabs)) {
    open_tabs = session_sync_service_->GetOpenTabsUIDelegate();
  }

  return BuildVisibilityEntriesFromDeviceInfoTracker(
      *device_info_tracker_, open_tabs, *session_sync_prefs_,
      base::Time::Now());
}

void CrossDeviceTabsServiceImpl::SetDeviceVisibility(
    std::string_view cache_guid,
    SessionVisibility visibility) {
  CHECK(SessionSyncPrefs::IsDeviceTabVisibilityEnabled());
  CHECK(!is_shutdown_);
  CHECK(!cache_guid.empty());
  if (IsDisabledByEnterprisePolicyOrCustodian() ||
      !IsSignedInAndActive(*identity_manager_)) {
    return;
  }

  session_sync_prefs_->SetSessionVisibility(cache_guid, visibility);
}

void CrossDeviceTabsServiceImpl::AddObserver(
    CrossDeviceTabsService::Observer* observer) {
  CHECK(observer);
  CHECK(!is_shutdown_);
  observers_.AddObserver(observer);
  if (!is_observing_upstream_) {
    StartObservingUpstream();
  }
}

void CrossDeviceTabsServiceImpl::RemoveObserver(
    CrossDeviceTabsService::Observer* observer) {
  CHECK(observer);
  observers_.RemoveObserver(observer);
  if (!is_shutdown_ && !is_notifying_observers_ && observers_.empty()) {
    StopObservingUpstream();
  }
}

void CrossDeviceTabsServiceImpl::Shutdown() {
  if (is_shutdown_) {
    return;
  }
  is_shutdown_ = true;
  StopObservingUpstream();
  session_sync_prefs_.reset();
  profile_prefs_ = nullptr;
  local_state_ = nullptr;
  sync_service_ = nullptr;
  identity_manager_ = nullptr;
  account_preview_data_service_ = nullptr;
  device_info_tracker_ = nullptr;
  session_sync_service_ = nullptr;
  observers_.Notify(
      &CrossDeviceTabsService::Observer::OnCrossDeviceTabsServiceShutdown);
  observers_.Clear();
}

void CrossDeviceTabsServiceImpl::OnDeviceInfoChange() {
  NotifyObservers();
}

void CrossDeviceTabsServiceImpl::OnStateChanged(syncer::SyncService* sync) {
  NotifyObservers();
}

void CrossDeviceTabsServiceImpl::OnSyncShutdown(syncer::SyncService* sync) {
  // `CrossDeviceTabsService` must shut down before `SyncService`.
  NOTREACHED();
}

void CrossDeviceTabsServiceImpl::OnPrimaryAccountChanged(
    const signin::PrimaryAccountChangeEvent& event_details) {
  NotifyObservers();
}

void CrossDeviceTabsServiceImpl::OnRefreshTokenUpdatedForAccount(
    const CoreAccountInfo& account_info) {
  NotifyObservers();
}

void CrossDeviceTabsServiceImpl::OnRefreshTokenRemovedForAccount(
    const CoreAccountId& account_id) {
  NotifyObservers();
}

void CrossDeviceTabsServiceImpl::OnRefreshTokensLoaded() {
  NotifyObservers();
}

void CrossDeviceTabsServiceImpl::OnErrorStateOfRefreshTokenUpdatedForAccount(
    const CoreAccountInfo& account_info,
    const GoogleServiceAuthError& error,
    signin_metrics::SourceForRefreshTokenOperation token_operation_source) {
  NotifyObservers();
}

void CrossDeviceTabsServiceImpl::OnAccountsInCookieUpdated(
    const signin::AccountsInCookieJarInfo& accounts_in_cookie_jar_info,
    const GoogleServiceAuthError& error) {
  NotifyObservers();
}

void CrossDeviceTabsServiceImpl::OnExtendedAccountInfoUpdated(
    const AccountInfo& info) {
  NotifyObservers();
}

void CrossDeviceTabsServiceImpl::OnExtendedAccountInfoRemoved(
    const AccountInfo& info) {
  NotifyObservers();
}

void CrossDeviceTabsServiceImpl::OnIdentityManagerShutdown(
    signin::IdentityManager* identity_manager) {
  // `CrossDeviceTabsService` must shut down before `IdentityManager`.
  NOTREACHED();
}

void CrossDeviceTabsServiceImpl::StartObservingUpstream() {
  CHECK(!is_shutdown_);
  CHECK(!is_observing_upstream_);
  is_observing_upstream_ = true;

  const base::RepeatingClosure notify_cb = base::BindRepeating(
      &CrossDeviceTabsServiceImpl::NotifyObservers, base::Unretained(this));
  // `SessionSyncService` already forwards `SessionSyncPrefs` visibility changes
  // to `SubscribeToForeignSessionsChanged()` while suppressing internal
  // garbage-collection churn.
  foreign_sessions_subscription_ =
      session_sync_service_->SubscribeToForeignSessionsChanged(notify_cb);
  device_info_observation_.Observe(device_info_tracker_);
  sync_service_observation_.Observe(sync_service_);
  identity_manager_observation_.Observe(identity_manager_);
  pref_change_registrar_.Init(profile_prefs_);
  pref_change_registrar_.Add(prefs::kSavingBrowserHistoryDisabled, notify_cb);
#if !BUILDFLAG(IS_CHROMEOS)
  pref_change_registrar_.Add(prefs::kSigninAllowed, notify_cb);
#endif
}

void CrossDeviceTabsServiceImpl::StopObservingUpstream() {
  if (!is_observing_upstream_) {
    return;
  }
  is_observing_upstream_ = false;
  foreign_sessions_subscription_ = base::CallbackListSubscription();
  device_info_observation_.Reset();
  sync_service_observation_.Reset();
  identity_manager_observation_.Reset();
  pref_change_registrar_.Reset();
}

void CrossDeviceTabsServiceImpl::NotifyObservers() {
  CHECK(!is_shutdown_);
  {
    base::AutoReset<bool> notifying(&is_notifying_observers_, true);
    observers_.Notify(
        &CrossDeviceTabsService::Observer::OnCrossDeviceTabsChanged);
  }
  if (!is_shutdown_ && observers_.empty()) {
    StopObservingUpstream();
  }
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
