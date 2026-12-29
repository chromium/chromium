// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_TABS_REMOTE_TABS_MENU_UTIL_H_
#define CHROME_BROWSER_UI_TABS_REMOTE_TABS_MENU_UTIL_H_

#include <optional>
#include <string>
#include <vector>

#include "base/containers/span.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/user_metrics_action.h"
#include "components/sessions/core/session_id.h"
#include "components/sync_device_info/device_info.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"

class BrowserWindowInterface;
class GURL;
class Profile;

namespace sync_sessions {
class OpenTabsUIDelegate;
class SyncedSession;
}  // namespace sync_sessions

namespace ui {
class SimpleMenuModel;
}  // namespace ui

// Helpers shared by the menus that list open tabs from the user's other
// devices: the History submenu (both app menu implementations) and the "Other
// device tabs" app menu entry.
namespace remote_tabs_menu_util {

// Returns false if tabs from other devices must not be offered for `profile`:
// tab sync is disabled by policy, or the signed-in user has explicitly turned
// history sync off.
bool ShouldShowTabsFromOtherDevices(Profile* profile);

// State of the "Other device tabs" app menu entry for a profile.
enum class OtherDeviceTabsMenuState {
  kHidden,
  kHistorySyncOff,
  // All remote devices are hidden in per-device tab visibility settings.
  kAllDevicesHidden,
  kShowingTabs,
};

// Returns the state of the "Other device tabs" app menu entry for `profile`.
// Returns `kHidden` when `profile` is null or the entry cannot be shown (e.g.,
// feature disabled, signed out, disallowed by policy, or a blocking sync
// error).
OtherDeviceTabsMenuState GetOtherDeviceTabsMenuState(Profile* profile);

// Returns true if the "Other device tabs" app menu entry should be shown for
// `profile` (`GetOtherDeviceTabsMenuState(profile) != kHidden`).
bool ShouldShowOtherDeviceTabsMenuItem(Profile* profile);

// Outcome of evaluating a single visible remote device's
// `server_determined_model_name()` for the cross-device tabs app menu label.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(CrossDeviceTabsModelNameHygiene)
enum class CrossDeviceTabsModelNameHygiene {
  kCleanModelName = 0,
  kFallbackMissingDeviceInfo = 1,
  kFallbackMissingModelName = 2,
  kFallbackTooLong = 3,
  kMaxValue = kFallbackTooLong,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/sync/enums.xml:CrossDeviceTabsModelNameHygiene)

// Raw (unescaped for mnemonics) label and icon overriding the top-level
// "Other device tabs" app menu entry when
// `syncer::kCrossDeviceTabsInAppMenuNaming` applies.
struct OtherDeviceTabsMenuOverride {
  std::u16string text;
  ui::ImageModel icon;
};

// Returns the overridden label (unescaped for mnemonics) and icon for the
// "Other device tabs" app menu entry when `GetOtherDeviceTabsMenuState` is
// `kShowingTabs`, sessions and device info are ready, exactly one visible
// remote device with a supported form factor (phone, tablet, or desktop) is
// present, and `syncer::kCrossDeviceTabsInAppMenuNaming` is enabled; returns
// `std::nullopt` otherwise (including when `profile` is null). Checks the
// naming feature lazily only when eligible, and evaluates
// `server_determined_model_name()` / emits
// `Sync.CrossDeviceTabsInAppMenu.ModelNameHygiene` only when the feature is
// enabled with the `kDeviceModel` variant. Callers should invoke this at most
// once per menu open to avoid over-counting the histogram, and must escape
// ampersands when rendering `text` in a mnemonic-enabled menu.
std::optional<OtherDeviceTabsMenuOverride> GetOtherDeviceTabsMenuOverride(
    Profile* profile);

// Opens the history sync opt-in flow from the "Other device tabs" menu.
// `profile` must be non-null.
void EnableHistorySyncFromOtherDeviceTabsMenu(Profile* profile);

// Returns visible foreign sessions in recency order, including zero-tab
// sessions. `profile` must be non-null.
std::vector<const sync_sessions::SyncedSession*> GetVisibleForeignSessions(
    const Profile* profile,
    sync_sessions::OpenTabsUIDelegate& open_tabs);

// Returns visible non-stale remote Chrome devices with history sync off that
// are not represented in `sessions` and have a non-empty display name.
// `profile` must be non-null.
// TODO(crbug.com/593074561): Migrate to CrossDeviceTabsService once it
// supports open tabs and observers.
std::vector<const syncer::DeviceInfo*> GetVisibleHistorySyncOffDevices(
    Profile* profile,
    base::span<const sync_sessions::SyncedSession* const> sessions);

// Opens the sign-in-on-phone QR code bubble from the "Other device tabs" menu.
// `browser` must be non-null.
void OpenSignInOnPhoneFromOtherDeviceTabsMenu(BrowserWindowInterface* browser);

// Returns the menu icon representing a device of `form_factor`.
ui::ImageModel GetDeviceFormFactorIcon(
    syncer::DeviceInfo::FormFactor form_factor);

// Sets the default favicon on the item with `command_id` in `menu_model` and
// asynchronously replaces it with the favicon of `url`, a tab from another
// device. `owner` is the model whose `ui::MenuModelDelegate` is told about the
// icon change; the pending request is dropped once `owner` is invalidated.
void AddRemoteTabFavicon(Profile* profile,
                         base::WeakPtr<ui::SimpleMenuModel> owner,
                         ui::SimpleMenuModel* menu_model,
                         int command_id,
                         const GURL& url);

// Opens the tab identified by `session_tag` and `tab_id` from another device
// in `browser`. Records `user_action` for an attempted restore, even if a
// required window cannot be created.
// Returns false if the tab is no longer known to `open_tabs`, has no
// navigations, or cannot be restored.
bool OpenForeignSessionTab(BrowserWindowInterface* browser,
                           sync_sessions::OpenTabsUIDelegate* open_tabs,
                           const std::string& session_tag,
                           SessionID tab_id,
                           ui::mojom::WindowOpenDisposition disposition,
                           base::UserMetricsAction user_action);

}  // namespace remote_tabs_menu_util

#endif  // CHROME_BROWSER_UI_TABS_REMOTE_TABS_MENU_UTIL_H_
