// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/remote_tabs_menu_util.h"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/user_metrics.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/favicon/favicon_utils.h"
#include "chrome/browser/favicon/history_ui_favicon_request_handler_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sessions/session_restore.h"
#include "chrome/browser/signin/account_consistency_mode_manager.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/signin_ui_util.h"
#include "chrome/browser/signin/signin_util.h"
#include "chrome/browser/sync/device_info_sync_service_factory.h"
#include "chrome/browser/sync/session_sync_service_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/tabs/pick_up_cuj_controller.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/grit/generated_resources.h"
#include "components/favicon/core/history_ui_favicon_request_handler.h"
#include "components/favicon_base/favicon_types.h"
#include "components/history/core/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/sessions/core/session_types.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_utils.h"
#include "components/sync/base/data_type.h"
#include "components/sync/base/features.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_service_utils.h"
#include "components/sync/service/sync_user_settings.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/device_info_sync_service.h"
#include "components/sync_device_info/device_info_tracker.h"
#include "components/sync_device_info/device_name_util.h"
#include "components/sync_sessions/open_tabs_ui_delegate.h"
#include "components/sync_sessions/session_sync_prefs.h"
#include "components/sync_sessions/session_sync_service.h"
#include "components/sync_sessions/synced_session.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/base/models/menu_model.h"
#include "ui/base/models/menu_model_delegate.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_id.h"
#include "ui/gfx/favicon_size.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/menus/simple_menu_model.h"
#include "url/gurl.h"

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "base/functional/callback_helpers.h"
#include "chrome/browser/signin/cross_device_signin_promo_manager.h"
#else
#include "base/notreached.h"
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

namespace remote_tabs_menu_util {

namespace {

void OnRemoteTabFaviconAvailable(
    base::WeakPtr<ui::SimpleMenuModel> owner,
    base::WeakPtr<ui::MenuModel> menu_model,
    int command_id,
    const favicon_base::FaviconImageResult& image_result) {
  if (!owner || !menu_model || image_result.image.IsEmpty()) {
    // Default icon has already been set.
    return;
  }
  static_cast<ui::SimpleMenuModel*>(menu_model.get())
      ->SetIconForCommandId(command_id,
                            ui::ImageModel::FromImage(image_result.image));
  if (ui::MenuModelDelegate* delegate = owner->menu_model_delegate()) {
    delegate->OnIconChanged(command_id);
  }
}

template <typename T, typename Proj>
void EraseHiddenDevices(const Profile* profile,
                        std::vector<T>& devices,
                        Proj proj) {
  if (!sync_sessions::SessionSyncPrefs::IsDeviceTabVisibilityEnabled()) {
    return;
  }
  const PrefService* prefs = profile->GetPrefs();
  std::erase_if(devices, [prefs, &proj](const T& device) {
    return sync_sessions::SessionSyncPrefs::GetSessionVisibility(
               prefs, std::invoke(proj, device)) ==
           sync_sessions::SessionVisibility::kHidden;
  });
}

std::vector<const syncer::DeviceInfo*> GetHistorySyncOffDevices(
    Profile* profile,
    base::span<const sync_sessions::SyncedSession* const> sessions) {
  std::vector<const syncer::DeviceInfo*> devices;
  syncer::DeviceInfoSyncService* device_info_sync_service =
      DeviceInfoSyncServiceFactory::GetForProfile(profile);
  syncer::DeviceInfoTracker* device_info_tracker =
      device_info_sync_service
          ? device_info_sync_service->GetDeviceInfoTracker()
          : nullptr;
  if (!device_info_tracker || !device_info_tracker->IsSyncing()) {
    return devices;
  }

  const base::flat_set<std::string_view> session_tags =
      base::MakeFlatSet<std::string_view>(
          sessions, {}, &sync_sessions::SyncedSession::GetSessionTag);
  const base::Time now = base::Time::Now();
  // Match the foreign-session expiry window in `OpenTabsUIDelegateImpl`
  // (14 days under `kSyncCrossDevice14DayExpiry`, 28 days otherwise).
  const base::TimeDelta stale_device_threshold =
      base::FeatureList::IsEnabled(syncer::kSyncCrossDevice14DayExpiry)
          ? base::Days(14)
          : base::Days(28);
  for (const syncer::DeviceInfo* device :
       device_info_tracker->GetAllChromeDeviceInfo()) {
    if (session_tags.contains(device->guid()) ||
        now - device->last_updated_timestamp() > stale_device_threshold ||
        device_info_tracker->IsRecentLocalCacheGuid(device->guid())) {
      continue;
    }
    if (device->interested_data_types().empty() ||
        device->interested_data_types().Has(syncer::SESSIONS)) {
      continue;
    }
    if (base::TrimWhitespaceASCII(syncer::GetDeviceDisplayName(device),
                                  base::TRIM_ALL)
            .empty()) {
      continue;
    }
    devices.push_back(device);
  }
  return devices;
}

// Returns true when per-device tab visibility settings are enabled and the
// profile has at least one remote device (active foreign session or
// history-sync-off device), all of which are hidden.
bool AreAllRemoteDevicesHidden(Profile* profile) {
  if (!sync_sessions::SessionSyncPrefs::IsDeviceTabVisibilityEnabled()) {
    return false;
  }

  sync_sessions::SessionSyncService* session_sync_service =
      SessionSyncServiceFactory::GetForProfile(profile);
  sync_sessions::OpenTabsUIDelegate* open_tabs =
      session_sync_service ? session_sync_service->GetOpenTabsUIDelegate()
                           : nullptr;
  if (!open_tabs) {
    return false;
  }

  const PrefService* prefs = profile->GetPrefs();
  const std::vector<const sync_sessions::SyncedSession*> sessions =
      open_tabs->GetAllForeignSessions(
          sync_sessions::OpenTabsUIDelegate::ForeignSessionFilter::kAll);
  auto is_visible = [prefs](std::string_view tag) {
    return sync_sessions::SessionSyncPrefs::GetSessionVisibility(prefs, tag) !=
           sync_sessions::SessionVisibility::kHidden;
  };
  if (std::ranges::any_of(sessions, is_visible,
                          &sync_sessions::SyncedSession::GetSessionTag)) {
    return false;
  }

  const std::vector<const syncer::DeviceInfo*> history_sync_off_devices =
      GetHistorySyncOffDevices(profile, sessions);
  if (std::ranges::any_of(history_sync_off_devices, is_visible,
                          &syncer::DeviceInfo::guid)) {
    return false;
  }

  return !sessions.empty() || !history_sync_off_devices.empty();
}

// Returns `std::nullopt` for unsupported form factors so the entry keeps the
// generic label instead of defaulting to "Computer tabs" like
// `GetDeviceFormFactorIcon()`.
std::optional<int> GetFormFactorMenuStringId(
    syncer::DeviceInfo::FormFactor form_factor) {
  switch (form_factor) {
    case syncer::DeviceInfo::FormFactor::kPhone:
      return IDS_OTHER_DEVICE_TABS_MENU_PHONE;
    case syncer::DeviceInfo::FormFactor::kTablet:
      return IDS_OTHER_DEVICE_TABS_MENU_TABLET;
    case syncer::DeviceInfo::FormFactor::kDesktop:
      return IDS_OTHER_DEVICE_TABS_MENU_COMPUTER;
    case syncer::DeviceInfo::FormFactor::kUnknown:
    case syncer::DeviceInfo::FormFactor::kAutomotive:
    case syncer::DeviceInfo::FormFactor::kWearable:
    case syncer::DeviceInfo::FormFactor::kTv:
      return std::nullopt;
  }
}

void RecordModelNameHygiene(CrossDeviceTabsModelNameHygiene outcome) {
  base::UmaHistogramEnumeration(
      "Sync.CrossDeviceTabsInAppMenu.ModelNameHygiene", outcome);
}

// Evaluates `device_info`'s `server_determined_model_name()`, records
// `Sync.CrossDeviceTabsInAppMenu.ModelNameHygiene`, and returns the formatted
// (unescaped) menu label when it is present and within the menu width limit.
std::optional<std::u16string> ResolveDeviceModelMenuLabel(
    const syncer::DeviceInfo* device_info) {
  if (!device_info) {
    RecordModelNameHygiene(
        CrossDeviceTabsModelNameHygiene::kFallbackMissingDeviceInfo);
    return std::nullopt;
  }
  // Use `server_determined_model_name()` instead of `GetDeviceDisplayName()`
  // to avoid custom client names, raw OEM codes, or manufacturer+form-factor
  // fallbacks (e.g. "Samsung phone") inside "$1 tabs".
  const std::optional<std::string>& model_name =
      device_info->server_determined_model_name();
  const std::string_view trimmed_model_name =
      model_name.has_value()
          ? base::TrimWhitespaceASCII(*model_name, base::TRIM_ALL)
          : std::string_view();
  if (trimmed_model_name.empty()) {
    RecordModelNameHygiene(
        CrossDeviceTabsModelNameHygiene::kFallbackMissingModelName);
    return std::nullopt;
  }
  std::u16string rendered_label =
      l10n_util::GetStringFUTF16(IDS_OTHER_DEVICE_TABS_MENU_DEVICE_MODEL,
                                 base::UTF8ToUTF16(trimmed_model_name));
  // Fall back to the form-factor label instead of showing an ellipsized row.
  if (rendered_label.size() >
      static_cast<size_t>(
          GetLayoutConstant(LayoutConstant::kAppMenuMaximumCharacterLength))) {
    RecordModelNameHygiene(CrossDeviceTabsModelNameHygiene::kFallbackTooLong);
    return std::nullopt;
  }
  RecordModelNameHygiene(CrossDeviceTabsModelNameHygiene::kCleanModelName);
  return rendered_label;
}

OtherDeviceTabsMenuState GetBaseOtherDeviceTabsMenuState(Profile* profile) {
  // Off-the-record profiles do not sync tabs.
  if (!profile || profile->IsOffTheRecord() ||
      !base::FeatureList::IsEnabled(syncer::kCrossDeviceTabsInAppMenu)) {
    return OtherDeviceTabsMenuState::kHidden;
  }

  // Cross-device tabs are part of browsing history.
  if (profile->GetPrefs()->GetBoolean(prefs::kSavingBrowserHistoryDisabled)) {
    return OtherDeviceTabsMenuState::kHidden;
  }

  const signin::SignedInState signed_in_state =
      signin::GetSignedInState(IdentityManagerFactory::GetForProfile(profile));
  switch (signed_in_state) {
    case signin::SignedInState::kSignedOut:
    case signin::SignedInState::kWebOnlySignedIn:
    case signin::SignedInState::kSignInPending:
    case signin::SignedInState::kSyncPaused:
      // Hide when no primary account is signed in to Chrome, sign-in is
      // pending, or sync is paused.
      return OtherDeviceTabsMenuState::kHidden;
    case signin::SignedInState::kSignedIn:
    case signin::SignedInState::kSyncing:
      break;
  }

  syncer::SyncService* sync_service =
      SyncServiceFactory::GetForProfile(profile);
  // Respect enterprise policies disabling sync or tabs/history sync.
  if (!syncer::IsSyncingUserSelectableTypesAllowedByPolicy(
          sync_service, {syncer::UserSelectableType::kTabs,
                         syncer::UserSelectableType::kHistory})) {
    return OtherDeviceTabsMenuState::kHidden;
  }

  // Checked before `kHistorySyncOff` so the opt-in prompt is not shown when
  // sync is blocked. `HasUnrecoverableError()` also covers transport-mode
  // users (unlike `GetUserActionableError()`).
  if (sync_service->HasUnrecoverableError() ||
      syncer::HasUserActionableErrorBlockingSync(*sync_service)) {
    return OtherDeviceTabsMenuState::kHidden;
  }

  if (!sync_service->GetUserSettings()->GetSelectedTypes().HasAll(
          {syncer::UserSelectableType::kHistory,
           syncer::UserSelectableType::kTabs})) {
    if (signed_in_state != signin::SignedInState::kSyncing &&
        AccountConsistencyModeManager::IsDiceEnabledForProfile(profile)) {
      return OtherDeviceTabsMenuState::kHistorySyncOff;
    }
    return OtherDeviceTabsMenuState::kHidden;
  }

  return OtherDeviceTabsMenuState::kShowingTabs;
}

}  // namespace

bool ShouldShowTabsFromOtherDevices(Profile* profile) {
#if !BUILDFLAG(IS_CHROMEOS)
  syncer::SyncService* sync_service =
      SyncServiceFactory::GetForProfile(profile);
  if (!sync_service) {
    return false;
  }

  if (!syncer::IsSyncingUserSelectableTypesAllowedByPolicy(
          sync_service, {syncer::UserSelectableType::kTabs})) {
    // Tabs from other devices should not be offered if syncing tabs is
    // disabled by policy.
    return false;
  }

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  switch (signin::GetSignedInState(identity_manager)) {
    case signin::SignedInState::kSignedIn:
    case signin::SignedInState::kSignInPending:
      if (signin_util::HasExplicitlyDisabledHistorySync(sync_service,
                                                        identity_manager)) {
        // Tabs from other devices should not be offered if syncing tabs is
        // explicitly disabled by the user.
        return false;
      }
      break;
    case signin::SignedInState::kSignedOut:
    case signin::SignedInState::kWebOnlySignedIn:
    case signin::SignedInState::kSyncing:
    case signin::SignedInState::kSyncPaused:
      break;
  }
#endif  // !BUILDFLAG(IS_CHROMEOS)
  return true;
}

OtherDeviceTabsMenuState GetOtherDeviceTabsMenuState(Profile* profile) {
  const OtherDeviceTabsMenuState state =
      GetBaseOtherDeviceTabsMenuState(profile);
  if (state == OtherDeviceTabsMenuState::kShowingTabs &&
      AreAllRemoteDevicesHidden(profile)) {
    return OtherDeviceTabsMenuState::kAllDevicesHidden;
  }
  return state;
}

bool ShouldShowOtherDeviceTabsMenuItem(Profile* profile) {
  return GetBaseOtherDeviceTabsMenuState(profile) !=
         OtherDeviceTabsMenuState::kHidden;
}

std::optional<OtherDeviceTabsMenuOverride> GetOtherDeviceTabsMenuOverride(
    Profile* profile) {
  if (GetBaseOtherDeviceTabsMenuState(profile) !=
      OtherDeviceTabsMenuState::kShowingTabs) {
    return std::nullopt;
  }

  sync_sessions::SessionSyncService* session_sync_service =
      SessionSyncServiceFactory::GetForProfile(profile);
  sync_sessions::OpenTabsUIDelegate* open_tabs =
      session_sync_service ? session_sync_service->GetOpenTabsUIDelegate()
                           : nullptr;
  if (!open_tabs) {
    return std::nullopt;
  }

  // Require a syncing tracker even when a session exists to avoid miscounting
  // before remote history-sync-off devices have loaded.
  syncer::DeviceInfoSyncService* device_info_sync_service =
      DeviceInfoSyncServiceFactory::GetForProfile(profile);
  const syncer::DeviceInfoTracker* device_info_tracker =
      device_info_sync_service
          ? device_info_sync_service->GetDeviceInfoTracker()
          : nullptr;
  if (!device_info_tracker || !device_info_tracker->IsSyncing()) {
    return std::nullopt;
  }

  // Count both visible sessions (including 0-tab) and history-sync-off devices
  // to match the submenu entries (e.g. 1 active + 1 history-sync-off keeps the
  // generic label).
  const std::vector<const sync_sessions::SyncedSession*> visible_sessions =
      GetVisibleForeignSessions(profile, *open_tabs);
  if (visible_sessions.size() > 1) {
    return std::nullopt;
  }
  const std::vector<const syncer::DeviceInfo*> history_sync_off_devices =
      GetVisibleHistorySyncOffDevices(profile, visible_sessions);
  if (visible_sessions.size() + history_sync_off_devices.size() != 1) {
    return std::nullopt;
  }

  syncer::DeviceInfo::FormFactor form_factor =
      syncer::DeviceInfo::FormFactor::kUnknown;
  const syncer::DeviceInfo* device_info = nullptr;
  if (!visible_sessions.empty()) {
    const sync_sessions::SyncedSession* session = visible_sessions.front();
    device_info =
        device_info_tracker->GetChromeDeviceInfo(session->GetSessionTag());
    form_factor = session->GetDeviceFormFactor();
    // Session headers may omit form factor while `DeviceInfo` provides it.
    if (form_factor == syncer::DeviceInfo::FormFactor::kUnknown &&
        device_info) {
      form_factor = device_info->form_factor();
    }
  } else {
    device_info = history_sync_off_devices.front();
    form_factor = device_info->form_factor();
  }

  const std::optional<int> form_factor_string_id =
      GetFormFactorMenuStringId(form_factor);
  if (!form_factor_string_id.has_value()) {
    return std::nullopt;
  }

  // Check the naming feature lazily so only eligible single-device menu opens
  // activate the experiment.
  if (!base::FeatureList::IsEnabled(syncer::kCrossDeviceTabsInAppMenuNaming)) {
    return std::nullopt;
  }

  // Evaluate and log only in `kDeviceModel` to avoid string loads and UMA
  // flag-off or in `kFormFactor`; the randomized arm still yields an unbiased
  // sample.
  std::optional<std::u16string> label;
  if (syncer::kCrossDeviceTabsInAppMenuNamingVariant.Get() ==
      syncer::CrossDeviceTabsInAppMenuNamingVariant::kDeviceModel) {
    label = ResolveDeviceModelMenuLabel(device_info);
  }
  // Leave `text` unescaped so callers handle mnemonics as needed.
  return OtherDeviceTabsMenuOverride{
      .text = label.has_value()
                  ? std::move(*label)
                  : l10n_util::GetStringUTF16(*form_factor_string_id),
      .icon = GetDeviceFormFactorIcon(form_factor),
  };
}

void EnableHistorySyncFromOtherDeviceTabsMenu(Profile* profile) {
  signin_ui_util::EnableHistorySyncFromSingleAccountPromo(
      profile,
      IdentityManagerFactory::GetForProfile(profile)->GetPrimaryAccountInfo(
          signin::ConsentLevel::kSignin),
      signin_metrics::AccessPoint::kOtherDeviceTabsMenu);
}

std::vector<const sync_sessions::SyncedSession*> GetVisibleForeignSessions(
    const Profile* profile,
    sync_sessions::OpenTabsUIDelegate& open_tabs) {
  std::vector<const sync_sessions::SyncedSession*> sessions =
      open_tabs.GetAllForeignSessions(
          sync_sessions::OpenTabsUIDelegate::ForeignSessionFilter::kAll);
  EraseHiddenDevices(profile, sessions,
                     &sync_sessions::SyncedSession::GetSessionTag);
  return sessions;
}

std::vector<const syncer::DeviceInfo*> GetVisibleHistorySyncOffDevices(
    Profile* profile,
    base::span<const sync_sessions::SyncedSession* const> sessions) {
  std::vector<const syncer::DeviceInfo*> devices =
      GetHistorySyncOffDevices(profile, sessions);
  EraseHiddenDevices(profile, devices, &syncer::DeviceInfo::guid);
  return devices;
}

void OpenSignInOnPhoneFromOtherDeviceTabsMenu(BrowserWindowInterface* browser) {
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  OpenSigninToPhoneQrCodeBubble(
      browser, CrossDeviceSigninPromoEntryPoint::kOtherDeviceTabsMenu,
      base::DoNothing());
#else
  NOTREACHED();
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
}

ui::ImageModel GetDeviceFormFactorIcon(
    syncer::DeviceInfo::FormFactor form_factor) {
  const gfx::VectorIcon* icon = nullptr;
  switch (form_factor) {
    case syncer::DeviceInfo::FormFactor::kPhone:
      icon = &(features::IsRoundedIconsEnabled() ? kMobileIcon
                                                 : kSmartphoneOldIcon);
      break;
    case syncer::DeviceInfo::FormFactor::kTablet:
      icon = &(features::IsRoundedIconsEnabled() ? kTabletFilledIcon
                                                 : kTabletOldIcon);
      break;
    // Use the laptop icon as default.
    case syncer::DeviceInfo::FormFactor::kUnknown:
    case syncer::DeviceInfo::FormFactor::kAutomotive:
    case syncer::DeviceInfo::FormFactor::kWearable:
    case syncer::DeviceInfo::FormFactor::kTv:
    case syncer::DeviceInfo::FormFactor::kDesktop:
      icon = &(features::IsRoundedIconsEnabled() ? kLaptopWindowsIcon
                                                 : kLaptopOldIcon);
      break;
  }
  return ui::ImageModel::FromVectorIcon(*icon, ui::kColorMenuIcon,
                                        gfx::kFaviconSize);
}

void AddRemoteTabFavicon(Profile* profile,
                         base::WeakPtr<ui::SimpleMenuModel> owner,
                         ui::SimpleMenuModel* menu_model,
                         int command_id,
                         const GURL& url) {
  menu_model->SetIconForCommandId(command_id,
                                  favicon::GetDefaultFaviconModel());

  favicon::HistoryUiFaviconRequestHandler* history_ui_favicon_request_handler =
      HistoryUiFaviconRequestHandlerFactory::GetForBrowserContext(profile);
  // Can be null for tests.
  if (!history_ui_favicon_request_handler) {
    return;
  }
  history_ui_favicon_request_handler->GetFaviconImageForPageURL(
      url, base::BindOnce(&OnRemoteTabFaviconAvailable, std::move(owner),
                          menu_model->AsWeakPtr(), command_id));
}

bool OpenForeignSessionTab(BrowserWindowInterface* browser,
                           sync_sessions::OpenTabsUIDelegate* open_tabs,
                           const std::string& session_tag,
                           SessionID tab_id,
                           ui::mojom::WindowOpenDisposition disposition,
                           base::UserMetricsAction user_action) {
  if (!open_tabs) {
    return false;
  }
  const sessions::SessionTab* session_tab =
      open_tabs->GetForeignTab(session_tag, tab_id);
  if (!session_tab) {
    return false;
  }
  if (session_tab->navigations.empty()) {
    return false;
  }
  base::RecordAction(user_action);
  content::WebContents* const web_contents =
      SessionRestore::RestoreForeignSessionTab(
          browser->GetTabStripModel()->GetActiveWebContents(), *session_tab,
          disposition);
  if (!web_contents) {
    return false;
  }
  PickUpCujController::NotifyRevisit(
      PickUpCujController::EntryPoint::kRecentTabs, web_contents);
  return true;
}

}  // namespace remote_tabs_menu_util
