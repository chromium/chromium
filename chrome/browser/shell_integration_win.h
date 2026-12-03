// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SHELL_INTEGRATION_WIN_H_
#define CHROME_BROWSER_SHELL_INTEGRATION_WIN_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/callback_forward.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"
#include "base/win/windows_types.h"

namespace base::win {
struct ShortcutProperties;
enum class ShortcutOperation;
}  // namespace base::win

namespace shell_integration {
enum class LocalOnlyAppProtocolState;
}  // namespace shell_integration

namespace shell_integration::win {

// Controls whether taskbar shortcuts are migrated to include
// `--source-shortcut-location=taskbar` and periodically re-checked.
BASE_DECLARE_FEATURE(kMigrateTaskbarShortcutLocation);

// Interval between periodic taskbar shortcut migration re-checks. Set to 0 or
// negative to disable periodic re-checks.
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta,
                           kTaskbarShortcutMigrationInterval);

// Controls whether system-settings default-client monitoring watches the
// `UrlAssociations` root key with a trailing-edge quiet period instead of
// legacy per-scheme `UrlAssociations\<scheme>\UserChoice` keys.
BASE_DECLARE_FEATURE(kOpenSystemSettingsWatchUrlAssociations);

// Quiet period after the last `UrlAssociations` subtree write before
// system-settings monitoring evaluates the resulting protocol associations.
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kOpenSystemSettingsQuietPeriod);

// Returns whether the effective Windows registration for `scheme` contains a
// LocalOnly value. `scheme` must be non-empty ASCII without a trailing colon.
// Missing registrations and markers return kNotLocalOnly; invalid schemes and
// lookup failures return kUnknown. Must be called on a blocking COM STA
// sequence.
LocalOnlyAppProtocolState GetLocalOnlyAppProtocolState(std::string_view scheme);

// Maps an IQueryAssociations::GetData result to the LocalOnly state.
LocalOnlyAppProtocolState ClassifyLocalOnlyAppProtocolQueryResult(
    HRESULT result);

// Initiates the interaction with the system settings for the default browser.
// Runs non-null `on_finished_callback` at most once on the calling sequence
// when the interaction concludes (destroying it there); a newer call cancels
// any in-flight monitor and destroys its callback without running it. Must be
// called on a COM-initialized sequence that allows blocking, and on the same
// sequence as any in-flight call (cross-sequence calls are currently
// unsynchronized; see crbug.com/592627117).
void SetAsDefaultBrowserUsingSystemSettings(
    base::OnceClosure on_finished_callback);

// Initiates the interaction with the system settings for the default handler of
// `scheme`. Runs non-null `on_finished_callback` at most once on the calling
// sequence when the interaction concludes (destroying it there); a newer call
// cancels any in-flight monitor and destroys its callback without running it.
// Must be called on a COM-initialized sequence that allows blocking, and on the
// same sequence as any in-flight call (cross-sequence calls are currently
// unsynchronized; see crbug.com/592627117).
void SetAsDefaultClientForSchemeUsingSystemSettings(
    const std::string& scheme,
    base::OnceClosure on_finished_callback);

// Callback used in tests to arm a registry watch on `key_path`. Returns true if
// the watch was armed, or false if the key is unavailable. Must not invoke
// `on_change_callback` synchronously, invoke it after the monitor is cancelled
// or concluded, or re-entrantly call the test hooks below.
using SystemSettingsRegistryWatchCallback =
    base::RepeatingCallback<bool(std::wstring_view key_path,
                                 base::OnceClosure on_change_callback)>;

// Callback used in tests to return the effective ProgId for `scheme`, or
// `std::nullopt` on query failure / unset association. Must not re-entrantly
// call the test hooks below.
using SystemSettingsSchemeProgIdCallback =
    base::RepeatingCallback<std::optional<std::wstring>(
        std::wstring_view scheme)>;

// Starts monitoring `schemes` (must be non-empty) without launching Windows
// Settings, running non-null `on_finished_callback` at most once on the calling
// sequence (a newer call cancels any in-flight monitor and destroys its
// callback without running it). Uses `prog_id_callback` (if non-null) instead
// of COM `UserChoice` queries, and `watch_callback` (if non-null) instead of
// real registry watches. When `prog_id_callback` is null, must be called on a
// COM-initialized sequence that allows blocking. Must be called on the same
// sequence as `ResetSystemSettingsMonitorForTesting` and any prior call.
void BeginSystemSettingsMonitorForTesting(
    base::span<const std::wstring_view> schemes,
    base::OnceClosure on_finished_callback,
    SystemSettingsSchemeProgIdCallback prog_id_callback,
    SystemSettingsRegistryWatchCallback watch_callback);

// Cancels any in-flight system-settings monitor without running its completion
// callback. Must be called on the same sequence as
// `BeginSystemSettingsMonitorForTesting`.
void ResetSystemSettingsMonitorForTesting();

// App windows on Windows have an App User Model Id (AUMI) property. This is set
// in BrowserWindowPropertyManager::UpdateWindowProperties(), when a window is
// opened. Windows desktop shortcuts have an app model property, and this should
// match the open window's AUMI. Windows groups open windows with the same AUMI
// to a taskbar icon. The two methods below are used  to create AUMI's for
// shortcuts and open windows. There are two kinds of windows, Chromium windows,
// i.e., browser windows, and app windows, which include web apps,
// extensions, i.e., windows opened via --app-id or --app.

// GetAppUserModelIdForBrowser constructs an AUMI for a browser window and
// GetAppUserModelIdForApp constructs an AUMI for an app window. Each calls
// ShellUtil::BuildAppUserModelId() to construct the AUMI out of component
// strings.

// Generates an application user model ID (AppUserModelId) for a given
// app name and profile path. The returned app id format is
// "<install_static::GetBaseAppId()>.|app_name|[.<profile_id>]".
// |profile_id| is only appended when it's not the default profile.
std::wstring GetAppUserModelIdForApp(const std::wstring& app_name,
                                     const base::FilePath& profile_path);

// Generates an application user model ID (AppUserModelId) for Chromium by
// calling GetAppUserModelIdImpl() with ShellUtil::GetBrowserModelId() as
// the app_name. The returned app id format is
// "<install_static::GetBaseAppId()>[browser_suffix][.profile_id]"
// |profile_id| is only appended when it's not the default profile.
// browser_suffix is only appended to the BaseAppId if the installer
// has set the kRegisterChromeBrowserSuffix command line switch, e.g.,
// on user-level installs.
std::wstring GetAppUserModelIdForBrowser(const base::FilePath& profile_path);

// Returns the taskbar pin state of Chrome via the IsPinnedToTaskbarCallback.
// The first bool is true if the state could be calculated, and the second bool
// is true if Chrome is pinned to the taskbar.
// The ConnectionErrorCallback is called instead if something wrong happened
// with the connection to the remote process.
using ConnectionErrorCallback = base::OnceClosure;
using IsPinnedToTaskbarCallback = base::OnceCallback<void(bool, bool)>;
void GetIsPinnedToTaskbarState(IsPinnedToTaskbarCallback result_callback);

// LINT.IfChange(IsPinnedToTaskbarResult)
// Buckets for Windows.IsPinnedToTaskbar and Windows.IsPinnedToTaskbar3
// histograms.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class IsPinnedToTaskbarResult {
  kNotPinned = 0,
  kPinned = 1,
  kFailure = 2,
  kMaxValue = kFailure,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/windows/enums.xml:IsPinnedToTaskbarResult)

// Uses IPinnedList3 to verify if Chrome (chrome.exe) is pinned to the taskbar.
// Must be called on an STA COM thread.
IsPinnedToTaskbarResult GetIsPinnedToTaskbar3State();

// Unpins `shortcuts` from the taskbar, and run `completion_callback` when done.
void UnpinShortcuts(const std::vector<base::FilePath>& shortcuts,
                    base::OnceClosure completion_callback);

using CreateOrUpdateShortcutsResultCallback = base::OnceCallback<void(bool)>;
// Based on `operation`, creates or updates each shortcut in `shortcuts` to
// have the properties in the corresponding element of `properties`. Runs
// `callback` when done with a true or false bool indicating success or failure.
void CreateOrUpdateShortcuts(
    const std::vector<base::FilePath>& shortcuts,
    const std::vector<base::win::ShortcutProperties>& properties,
    base::win::ShortcutOperation operation,
    CreateOrUpdateShortcutsResultCallback callback);

// Migrates existing chrome taskbar pins by tagging them with correct app id and
// `--source-shortcut-location=taskbar`. See http://crbug.com/40330895 and
// http://crbug.com/559652784. Migrates taskbar pins via a task and runs
// |completion_callback| on the calling sequence when done.
void MigrateTaskbarPins(base::OnceClosure completion_callback);

// Callback for MigrateTaskbarPins(). Exposed for testing.
void MigrateTaskbarPinsCallback(
    const base::FilePath& pins_path,
    const base::FilePath& implicit_apps_path,
    const base::FilePath& start_menu_path = base::FilePath());

// Migrates all shortcuts in |path| which point to |chrome_exe| such that they
// have the appropriate AppUserModelId and `--source-shortcut-location=taskbar`.
// Returns the number of shortcuts migrated.
// This method should not be called prior to Windows 7.
// This method is only public for the sake of tests and shouldn't be called
// externally otherwise.
int MigrateShortcutsInPathInternal(const base::FilePath& chrome_exe,
                                   const base::FilePath& path);

}  // namespace shell_integration::win

#endif  // CHROME_BROWSER_SHELL_INTEGRATION_WIN_H_
