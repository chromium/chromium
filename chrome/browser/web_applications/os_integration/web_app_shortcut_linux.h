// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_WEB_APPLICATIONS_OS_INTEGRATION_WEB_APP_SHORTCUT_LINUX_H_
#define CHROME_BROWSER_WEB_APPLICATIONS_OS_INTEGRATION_WEB_APP_SHORTCUT_LINUX_H_

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/auto_reset.h"
#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "base/types/expected.h"
#include "build/config/linux/dbus/buildflags.h"
#include "ui/gfx/image/image_family.h"
#include "url/gurl.h"

namespace base {
class FilePath;
class Environment;
}  // namespace base

#if BUILDFLAG(USE_DBUS)
namespace dbus_utils {
class Variant;
}  // namespace dbus_utils
#endif

namespace web_app {

BASE_DECLARE_FEATURE(kWebAppsUseDynamicLauncherPortal);

// Returns whether web app launchers are installed through the XDG
// DynamicLauncher portal. This requires kWebAppsUseDynamicLauncherPortal and
// running inside a Flatpak sandbox.
bool ShouldUseDynamicLauncherPortal();

enum class PrepareInstallError;
struct ShortcutInfo;
struct ShortcutLocations;

// Represents the info required to create a desktop action for an app.
// See
// https://specifications.freedesktop.org/desktop-entry-spec/latest/ar01s11.html.
struct DesktopActionInfo {
  DesktopActionInfo();
  DesktopActionInfo(const std::string& id,
                    const std::string& name,
                    const GURL& exec_launch_url);
  DesktopActionInfo(const DesktopActionInfo&);
  DesktopActionInfo& operator=(const DesktopActionInfo&) = delete;
  ~DesktopActionInfo();

  // Unique ID for this action. Can only contain characters A-Za-z0-9-.
  std::string id;
  // Action name to be displayed in the context menu.
  std::string name;
  // The URL to launch the app in for this action.
  GURL exec_launch_url;
  // TODO(crbug.com/40683945): Process icons.

  bool operator<(const DesktopActionInfo& other) const;
};

using LaunchXdgUtilityForTesting =
    base::RepeatingCallback<bool(const std::vector<std::string>&, int*)>;

// Test helper that hooking calls to shell_integration_linux::LaunchXdgUtility
void SetLaunchXdgUtilityForTesting(
    LaunchXdgUtilityForTesting launchXdgUtilityForTesting);

// Create shortcuts on the desktop or in the application menu (as specified by
// |shortcut_info|), for the web page or extension in |shortcut_info|.
// For extensions, duplicate shortcuts are avoided, so if a requested shortcut
// already exists it is deleted first.
void CreateDesktopShortcut(const ShortcutInfo& shortcut_info,
                           const ShortcutLocations& creation_locations,
                           base::OnceCallback<void(bool)> callback);

// Returns filename for .desktop file based on |profile_path| and
// |app_id|, sanitized for security.
base::FilePath GetAppDesktopShortcutFilename(const base::FilePath& profile_path,
                                             const std::string& app_id);

// Returns the desktop entry ID (without ".desktop") of the installed
// applications menu launcher for web app `app_id` in `profile_path`, or an
// empty string if none is installed. Blocks on file IO.
std::string GetInstalledAppDesktopEntryId(base::Environment* env,
                                          const base::FilePath& profile_path,
                                          const std::string& app_id);

// Returns the set of locations in which shortcuts are installed for the
// extension with |extension_id| in |profile_path|.
// This searches the file system for .desktop files in appropriate locations. A
// shortcut with NoDisplay=true causes hidden to become true, instead of
// creating at APP_MENU_LOCATIONS_SUBDIR_CHROMEAPPS.
ShortcutLocations GetExistingShortcutLocations(
    base::Environment* env,
    const base::FilePath& profile_path,
    const std::string& extension_id);

void UpdateDesktopShortcuts(
    const ShortcutInfo& shortcut_info,
    std::optional<ShortcutLocations> user_specified_locations,
    base::OnceCallback<void(bool)> callback);

// Delete any desktop shortcuts on desktop or in the application menu that have
// been added for the extension with |extension_id| in |profile_path|.
void DeleteDesktopShortcuts(const base::FilePath& profile_path,
                            const std::string& extension_id,
                            base::OnceCallback<void(bool)> callback);

// Delete any desktop shortcuts on desktop or in the application menu that have
// for the profile in |profile_path|.
void DeleteAllDesktopShortcuts(const base::FilePath& profile_path,
                               base::OnceCallback<void(bool)> callback);

// Returns the shortcuts that match profile for |profile_path| and
// web app with id |appid|.
std::vector<base::FilePath> GetShortcutLocations(
    base::Environment* env,
    const ShortcutLocations& locations,
    const base::FilePath& profile_path,
    const std::string& app_id);

std::vector<uint8_t> GetShortcutIconBytes(const gfx::ImageFamily& icon_family);

// Pre-flight XDG Dynamic Launcher portal installation check on the UI thread.
// Prompts the OS dialog before DB commit. Runs `callback` with the portal
// install token on approval, or a PrepareInstallError if the user cancelled or
// the portal was unavailable or failed.
void PreparePortalInstallOnUIThread(
    std::string display_name,
    std::vector<uint8_t> icon_bytes,
    GURL target_url,
    base::OnceCallback<void(base::expected<std::string, PrepareInstallError>)>
        callback);

// Runs `callback` on the calling sequence with whether shortcuts created on the
// desktop are shown to the user. They aren't if the desktop directory doesn't
// exist, on Pantheon, on GNOME Shell without a desktop icons extension, or in a
// Flatpak. Must be called on the UI thread.
void IsDesktopShortcutSupported(base::OnceCallback<void(bool)> callback);

// Makes `IsDesktopShortcutSupported()` synchronously return `supported`.
base::AutoReset<std::optional<bool>> SetDesktopShortcutSupportedForTesting(
    bool supported);

namespace internals {

#if BUILDFLAG(USE_DBUS)
// Returns whether `extensions`, the result of GNOME Shell's ListExtensions
// D-Bus method, contains an active extension that shows desktop icons.
bool HasActiveDesktopIconsExtension(
    std::map<std::string, std::map<std::string, dbus_utils::Variant>>
        extensions);
#endif

// Returns the shortcuts that match profile for |profile_path| and
// web app with id |appid| using the default environment.
std::vector<base::FilePath> GetShortcutLocations(
    const ShortcutLocations& locations,
    const base::FilePath& profile_path,
    const std::string& app_id);

std::string StripNameAndIconFromDesktopFile(std::string_view contents);

std::string GetPortalDesktopFileId(base::Environment* env,
                                   const base::FilePath& shortcut_filename);

// Returns the .directory file name used for the apps submenu by a browser
// whose desktop file is `desktop_name`.
base::FilePath GetDirectoryFilenameForDesktopNameForTesting(
    std::string_view desktop_name);

// Completes an applications menu install after the DynamicLauncher portal's
// Install call returned `portal_success`. On failure, records
// CreateShortcutResult::kPortalInstallFailed and runs `legacy_install`
// instead. Runs `callback` with the overall result.
void FinishPortalInstall(base::FilePath applications_dir,
                         base::OnceCallback<bool()> legacy_install,
                         base::OnceCallback<void(bool)> callback,
                         bool portal_success);

}  // namespace internals

}  // namespace web_app

#endif  // CHROME_BROWSER_WEB_APPLICATIONS_OS_INTEGRATION_WEB_APP_SHORTCUT_LINUX_H_
