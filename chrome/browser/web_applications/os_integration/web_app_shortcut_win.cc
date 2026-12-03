// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/web_applications/os_integration/web_app_shortcut_win.h"

#include <shlobj.h>
#include <stddef.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check_is_test.h"
#include "base/check_op.h"
#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/file_util_icu.h"
#include "base/logging.h"
#include "base/path_service.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/threading/scoped_blocking_call.h"
#include "base/win/shortcut.h"
#include "base/win/windows_version.h"
#include "chrome/browser/shell_integration.h"
#include "chrome/browser/shell_integration_win.h"
#include "chrome/browser/shortcuts/platform_util_win.h"
#include "chrome/browser/web_applications/os_integration/os_integration_test_override.h"
#include "chrome/browser/web_applications/os_integration/web_app_shortcuts_menu_win.h"
#include "chrome/browser/web_applications/web_app_constants.h"
#include "chrome/browser/win/taskbar_manager.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/install_static/install_util.h"
#include "chrome/installer/util/shell_util.h"
#include "chrome/installer/util/taskbar_util.h"
#include "chrome/installer/util/util_constants.h"
#include "content/public/browser/browser_thread.h"
#include "crypto/obsolete/md5.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/win/shell.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_family.h"
#include "ui/gfx/win/icon_util.h"

namespace web_app {
namespace {

constexpr base::FilePath::CharType kIconChecksumFileExt[] =
    FILE_PATH_LITERAL(".ico.md5");

}  // namespace

namespace internals {

// Not in namespace {} so it can be friended from //crypto to allow access to
// the private Md5 constructor.
crypto::obsolete::Md5 MakeMd5HasherForWebAppShortcutIcon() {
  return crypto::obsolete::Md5();
}

namespace {

using Md5Result = std::array<uint8_t, crypto::obsolete::Md5::kSize>;

// Calculates checksum of an icon family using MD5.
// The checksum is derived from all of the icons in the family.
Md5Result GetImageCheckSum(const gfx::ImageFamily& image_family) {
  crypto::obsolete::Md5 md5 = MakeMd5HasherForWebAppShortcutIcon();

  for (const auto& image : image_family) {
    SkBitmap bitmap = image.AsBitmap();
    // SAFETY: Skia guarantees that computeByteSize() returns the number of
    // bytes that the pointer returned by getPixels() points to.
    UNSAFE_BUFFERS(base::span<const uint8_t> pixels(
        reinterpret_cast<const uint8_t*>(bitmap.getPixels()),
        bitmap.computeByteSize()));
    md5.Update(pixels);
  }

  return md5.Finish();
}

// Saves |image| as an |icon_file| with the checksum.
bool SaveIconWithCheckSum(const base::FilePath& icon_file,
                          const gfx::ImageFamily& image) {
  if (!IconUtil::CreateIconFileFromImageFamily(image, icon_file))
    return false;

  Md5Result checksum = GetImageCheckSum(image);

  base::FilePath checksum_file(
      icon_file.ReplaceExtension(kIconChecksumFileExt));
  // Passing digest as one element in a span of digest fields, therefore the 1u,
  // and then having as_bytes converting it to a new span of uint8_t's.
  return base::WriteFile(checksum_file, checksum);
}

// Returns true if |icon_file| is missing or different from |image|.
bool ShouldUpdateIcon(const base::FilePath& icon_file,
                      const gfx::ImageFamily& image) {
  base::FilePath checksum_file(
      icon_file.ReplaceExtension(kIconChecksumFileExt));

  // Returns true if icon_file or checksum file is missing.
  if (!base::PathExists(icon_file) || !base::PathExists(checksum_file))
    return true;

  Md5Result persisted_image_checksum;
  if (base::ReadFile(checksum_file, persisted_image_checksum).value_or(0) !=
      sizeof(persisted_image_checksum)) {
    return true;
  }

  Md5Result downloaded_image_checksum = GetImageCheckSum(image);

  // Update icon if checksums are not equal.
  return persisted_image_checksum != downloaded_image_checksum;
}

// Creates application shortcuts in a given set of paths.
// |shortcut_paths| is a list of directories in which shortcuts should be
// created. If |creation_reason| is SHORTCUT_CREATION_AUTOMATED and there is an
// existing shortcut to this app for this profile, does nothing (succeeding).
// Returns true on success, false on failure.
// Must be called on a task runner that allows blocking.
bool CreateShortcutsInPaths(const base::FilePath& web_app_path,
                            const ShortcutInfo& shortcut_info,
                            const std::vector<base::FilePath>& shortcut_paths,
                            ShortcutCreationReason creation_reason,
                            const std::string& run_on_os_login_mode) {
  // Generates file name to use with persisted ico and shortcut file.
  base::FilePath icon_file = GetIconFilePath(web_app_path, shortcut_info.title);
  if (!CheckAndSaveIcon(icon_file, shortcut_info.favicon, false)) {
    return false;
  }

  base::FilePath chrome_proxy_path = shortcuts::GetChromeProxyPath();

  // Working directory.
  base::FilePath working_dir(chrome_proxy_path.DirName());

  base::CommandLine cmd_line(base::CommandLine::NO_PROGRAM);
  cmd_line = shell_integration::CommandLineArgsForLauncher(
      shortcut_info.url, shortcut_info.app_id, shortcut_info.profile_path,
      run_on_os_login_mode);

  // TODO(evan): we rely on the fact that command_line_string() is
  // properly quoted for a Windows command line.  The method on
  // base::CommandLine should probably be renamed to better reflect that
  // fact.
  std::wstring wide_switches(cmd_line.GetCommandLineString());

  // Sanitize description.
  std::u16string description = shortcut_info.description;
  if (description.length() >= MAX_PATH)
    description.resize(MAX_PATH - 1);

  // Generates app id from the browser's appid, and the app's app_id or
  // web app url, and the profile path.
  std::string app_name(GenerateApplicationNameFromInfo(shortcut_info));
  std::wstring win_app_id(shell_integration::win::GetAppUserModelIdForApp(
      base::UTF8ToWide(app_name), shortcut_info.profile_path));

  bool success = true;
  for (const auto& shortcut_path : shortcut_paths) {
    base::FilePath shortcut_file =
        shortcut_path.Append(GetSanitizedFileName(shortcut_info.title))
            .AddExtension(installer::kLnkExt);
    if (creation_reason == SHORTCUT_CREATION_AUTOMATED) {
      // Check whether there is an existing shortcut to this app.
      std::vector<base::FilePath> shortcut_files =
          FindAppShortcutsByProfileAppIdAndTitle(
              shortcut_path, shortcut_info.profile_path, shortcut_info.title,
              shortcut_info.app_id);
      if (!shortcut_files.empty())
        continue;
    }
    if (shortcut_path != web_app_path) {
      shortcut_file = base::GetUniquePath(shortcut_file);
      if (shortcut_file.empty()) {
        success = false;
        continue;
      }
    }
    base::win::ShortcutProperties shortcut_properties;
    // Target a proxy executable instead of Chrome directly to ensure start menu
    // pinning uses the correct icon. See https://crbug.com/40525317 for
    // details.
    shortcut_properties.set_target(chrome_proxy_path);
    shortcut_properties.set_working_dir(working_dir);
    shortcut_properties.set_arguments(wide_switches);
    shortcut_properties.set_description(base::AsWString(description));
    shortcut_properties.set_icon(icon_file, 0);
    shortcut_properties.set_app_id(win_app_id);

    // We only need to do this for shortcuts in the start menu but we don't know
    // which path is in the start menu. It shouldn't hurt to always set the
    // property.
    const CLSID toast_activator_clsid =
        install_static::GetToastActivatorClsid();
    if (toast_activator_clsid != CLSID_NULL) {
      shortcut_properties.set_toast_activator_clsid(toast_activator_clsid);
    }

    if (!base::PathExists(shortcut_file.DirName()) &&
        !base::CreateDirectory(shortcut_file.DirName())) {
      success = false;
      break;
    }
    success = base::win::CreateOrUpdateShortcutLink(
                  shortcut_file, shortcut_properties,
                  base::win::ShortcutOperation::kCreateAlways) &&
              success;
  }

  return success;
}

void DeleteShortcuts(std::vector<base::FilePath> all_shortcuts,
                     DeleteShortcutsCallback result_callback) {
  bool result = true;
  for (const auto& shortcut : all_shortcuts) {
    if (!base::DeleteFile(shortcut))
      result = false;
    SHChangeNotify(SHCNE_DELETE, SHCNF_PATH, shortcut.value().c_str(), nullptr);
  }
  std::move(result_callback).Run(result);
}

// Returns a vector of shortcuts that match `app_title` belonging to app
// `app_id`, with the profile name specified in `profile_path`. If `app_title`
// is empty, it will try to find all shortucts in a `profile_path`. If
// |web_app_path| is not empty, it will also search in the web app install dir.
std::vector<base::FilePath> FindMatchingShortcuts(
    const base::FilePath& web_app_path,
    const base::FilePath& profile_path,
    std::optional<std::u16string> app_title,
    std::optional<webapps::AppId> app_id) {
  // Get all possible locations for shortcuts.
  ShortcutLocations all_shortcut_locations;
  all_shortcut_locations.in_quick_launch_bar = true;
  all_shortcut_locations.on_desktop = true;
  // Rename shortcuts from the Chrome Apps subdirectory.
  // This matches the subdir name set by CreateApplicationShortcutView::Accept
  // for Chrome apps (not URL apps, but this function does not apply for them).
  all_shortcut_locations.applications_menu_location =
      APP_MENU_LOCATION_SUBDIR_CHROMEAPPS;
  std::vector<base::FilePath> all_paths =
      GetShortcutPaths(all_shortcut_locations);
  if (!web_app_path.empty())
    all_paths.push_back(web_app_path);

  std::vector<base::FilePath> matching_shortcuts;
  for (const auto& path : all_paths) {
    std::vector<base::FilePath> shortcut_files =
        FindAppShortcutsByProfileAppIdAndTitle(path, profile_path, app_title,
                                               app_id);
    matching_shortcuts.insert(matching_shortcuts.end(), shortcut_files.begin(),
                              shortcut_files.end());
  }
  return matching_shortcuts;
}

void UpdateIconFileForShortcut(const base::FilePath& web_app_path,
                               const base::FilePath& shortcut,
                               const std::u16string& new_app_title) {
  const base::FilePath icon_file = GetIconFilePath(web_app_path, new_app_title);
  base::win::ShortcutProperties shortcut_properties;
  shortcut_properties.set_icon(icon_file, 0);
  if (!base::win::CreateOrUpdateShortcutLink(
          shortcut, shortcut_properties,
          base::win::ShortcutOperation::kUpdateExisting)) {
    DVLOG(1) << "Error updating icon for shortcut " << new_app_title;
  }
}

void UpdateToastActivationForShortcut(const base::FilePath& shortcut) {
  base::win::ShortcutProperties shortcut_properties;
  const CLSID toast_activator_clsid = install_static::GetToastActivatorClsid();
  if (toast_activator_clsid != CLSID_NULL) {
    shortcut_properties.set_toast_activator_clsid(toast_activator_clsid);
  }
  if (!base::win::CreateOrUpdateShortcutLink(
          shortcut, shortcut_properties,
          base::win::ShortcutOperation::kUpdateExisting)) {
    DVLOG(1) << "Error updating toast activator clsid for shortcut "
             << shortcut;
  }
}

Result UpdateAppMenuShortcuts(const base::FilePath& profile_path,
                              const std::u16string& app_title,
                              const webapps::AppId& app_id) {
  // Empty titles match all shortcuts, which we don't want, so if we somehow
  // get an empty app title, ignore the update.
  if (app_title.empty()) {
    return Result::kOk;
  }

  std::vector<base::FilePath> app_menu_shortcuts;
  // Find matching shortcuts in app menu directories.
  base::FilePath chrome_apps_dir;
  if (ShellUtil::GetShortcutPath(
          ShellUtil::SHORTCUT_LOCATION_START_MENU_CHROME_APPS_DIR,
          ShellUtil::CURRENT_USER, &chrome_apps_dir)) {
    const std::vector<base::FilePath> shortcut_files =
        FindAppShortcutsByProfileAppIdAndTitle(chrome_apps_dir, profile_path,
                                               app_title, app_id);
    app_menu_shortcuts.insert(app_menu_shortcuts.end(), shortcut_files.begin(),
                              shortcut_files.end());
  }
  if (app_menu_shortcuts.empty()) {
    return Result::kOk;
  }

  // Update the toast activation property for app menu shortcuts.
  for (const auto& shortcut : app_menu_shortcuts) {
    UpdateToastActivationForShortcut(shortcut);
  }
  return Result::kOk;
}

// Returns the path to use for updating an existing shortcut.
// `desired_path` is the ideal path (based on the new title).
// `profile_path` and `app_id` identify the app.
// `current_path` is the path of the shortcut currently being updated.
//
// If `desired_path` is not taken, or is already taken by this app, we use it.
// Otherwise, we look for a unique path like "desired_path (N)".
// To avoid toggling between "desired_path (1)" and "desired_path (2)" on
// subsequent updates (if "desired_path" remains taken by another app), we
// reuse `current_path` if it matches one of the unique path candidates.
base::FilePath GetShortcutUpdatePath(const base::FilePath& desired_path,
                                     const base::FilePath& profile_path,
                                     const webapps::AppId& app_id,
                                     const base::FilePath& current_path) {
  if (!base::PathExists(desired_path)) {
    return desired_path;
  }
  if (IsAppShortcutForProfile(desired_path, profile_path, app_id)) {
    return desired_path;
  }

  for (int i = 1;; ++i) {
    const base::FilePath candidate =
        desired_path.InsertBeforeExtensionASCII(base::StringPrintf(" (%d)", i));
    if (!base::PathExists(candidate)) {
      return candidate;
    }
    if (IsAppShortcutForProfile(candidate, profile_path, app_id) &&
        candidate == current_path) {
      return candidate;
    }
  }
}

Result UpdateShortcuts(const base::FilePath& web_app_path,
                       const base::FilePath& profile_path,
                       const std::u16string& old_app_title,
                       const ShortcutInfo& shortcut_info) {
  // Empty titles match all shortcuts, which we don't want, so if we somehow
  // get an empty app title, ignore the update.
  if (old_app_title.empty())
    return Result::kOk;

  const std::vector<base::FilePath> all_shortcuts = FindMatchingShortcuts(
      web_app_path, profile_path, old_app_title, shortcut_info.app_id);

  const bool title_change = old_app_title != shortcut_info.title;
  Result result = Result::kOk;
  for (const auto& shortcut : all_shortcuts) {
    const base::FilePath desired_shortcut =
        shortcut.DirName()
            .Append(GetSanitizedFileName(shortcut_info.title))
            .AddExtension(installer::kLnkExt);

    const base::FilePath new_shortcut = GetShortcutUpdatePath(
        desired_shortcut, profile_path, shortcut_info.app_id, shortcut);

    if (new_shortcut.empty()) {
      DVLOG(1) << "Error finding unique path for shortcut "
               << shortcut_info.title;
      result = Result::kError;
      continue;
    }

    if (title_change) {
      // When the title changes, it is not enough to rename the shortcut file,
      // because it still points to the old icon. Update the icon file before
      // renaming.
      UpdateIconFileForShortcut(web_app_path, shortcut, shortcut_info.title);
      // Let the Windows shell know the item has been updated. SHCNF_FLUSH must
      // be used, because we will rename the icon below (thereby sending back to
      // back SHChangeNotify events for the same file) and if the image hasn't
      // had a chance to update, the end result might be a blank image on the
      // shortcut.
      SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATH | SHCNF_FLUSH,
                     shortcut.value().c_str(), nullptr);
    }

    if (shortcut != new_shortcut) {
      base::File::Error error = base::File::Error::FILE_OK;
      const bool success = base::ReplaceFile(shortcut, new_shortcut, &error);
      if (success) {
        SHChangeNotify(SHCNE_RENAMEITEM, SHCNF_PATH | SHCNF_FLUSHNOWAIT,
                       shortcut.value().c_str(), new_shortcut.value().c_str());
      } else {
        DVLOG(1) << "Error renaming shortcut " << shortcut_info.title
                 << " error code " << std::hex << error;
        result = Result::kError;
      }
    }
  }

  std::vector<base::FilePath> pinned_shortcuts;
  // Find matching shortcuts in taskbar pin directories.
  base::FilePath taskbar_pins_dir;
  if (base::PathService::Get(base::DIR_TASKBAR_PINS, &taskbar_pins_dir)) {
    const std::vector<base::FilePath> shortcut_files =
        FindAppShortcutsByProfileAppIdAndTitle(taskbar_pins_dir, profile_path,
                                               old_app_title,
                                               shortcut_info.app_id);
    pinned_shortcuts.insert(pinned_shortcuts.end(), shortcut_files.begin(),
                            shortcut_files.end());
  }

  // Check all folders in ImplicitAppShortcuts.
  base::FilePath implicit_app_shortcuts_dir;
  if (base::PathService::Get(base::DIR_IMPLICIT_APP_SHORTCUTS,
                             &implicit_app_shortcuts_dir)) {
    base::FileEnumerator directory_enum(implicit_app_shortcuts_dir, false,
                                        base::FileEnumerator::DIRECTORIES);
    for (base::FilePath directory = directory_enum.Next(); !directory.empty();
         directory = directory_enum.Next()) {
      const std::vector<base::FilePath> shortcut_files =
          FindAppShortcutsByProfileAppIdAndTitle(
              directory, profile_path, old_app_title, shortcut_info.app_id);
      pinned_shortcuts.insert(pinned_shortcuts.end(), shortcut_files.begin(),
                              shortcut_files.end());
    }
  }
  if (pinned_shortcuts.empty())
    return result;

  // Rename the pinned shortcuts. The shortcut filename is used to determine the
  // display name for a pinned icon, so renaming the shortcut file in the
  // taskbar dir is the only way to update the display name. Setting properties
  // like PKEY_ItemName on the shortcut does not seem to change the shortcut's
  // properties, as determined by shortcut_properties.py.
  for (const auto& shortcut : pinned_shortcuts) {
    const base::FilePath desired_shortcut =
        shortcut.DirName()
            .Append(GetSanitizedFileName(shortcut_info.title))
            .AddExtension(installer::kLnkExt);

    const base::FilePath new_shortcut = GetShortcutUpdatePath(
        desired_shortcut, profile_path, shortcut_info.app_id, shortcut);

    if (new_shortcut.empty()) {
      DVLOG(1) << "Error finding unique path for shortcut "
               << shortcut_info.title;
      result = Result::kError;
      continue;
    }

    if (title_change) {
      UpdateIconFileForShortcut(web_app_path, shortcut, shortcut_info.title);
      SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATH | SHCNF_FLUSH,
                     shortcut.value().c_str(), nullptr);
    }

    if (shortcut != new_shortcut) {
      base::File::Error error = base::File::Error::FILE_OK;
      const bool success = base::ReplaceFile(shortcut, new_shortcut, &error);
      if (success) {
        // Tell the Windows shell the shortcut has been renamed. Using
        // SHCNF_FLUSH also works, but blocking is probably a bad idea.
        SHChangeNotify(SHCNE_RENAMEITEM, SHCNF_PATH | SHCNF_FLUSHNOWAIT,
                       shortcut.value().c_str(), new_shortcut.value().c_str());
      } else {
        DVLOG(1) << "Error renaming shortcut " << shortcut_info.title
                 << " error code " << std::hex << error;
        result = Result::kError;
      }
    }
  }
  // SHCNE_ALLEVENTS prevents the WebApp icon on the taskbar from becoming a
  // blank document. It's not needed if we use SHCNF_FLUSH above.
  // This fixes the name of the web app in the pinned icon context menu.
  // However, the tooltip will show the old web app name until the user logs
  // out of Windows and logs back in.
  SHChangeNotify(SHCNE_ASSOCCHANGED,
                 SHCNF_IDLIST | SHCNE_ALLEVENTS | SHCNF_FLUSHNOWAIT, nullptr,
                 nullptr);
  return result;
}

// Gets the directories with shortcuts for an app, and deletes the shortcuts.
// This will search the standard locations for shortcuts named |title| that open
// in the profile with |profile_path|.
// If |web_app_path| is empty, this will not delete shortcuts from the web app
// directory. If |title| is empty, all shortcuts for this profile will be
// deleted.
void GetShortcutLocationsAndDeleteShortcuts(
    const base::FilePath& web_app_path,
    const base::FilePath& profile_path,
    std::optional<std::u16string> title,
    std::optional<webapps::AppId> app_id,
    DeleteShortcutsCallback result_callback) {
  const std::vector<base::FilePath> all_shortcuts =
      FindMatchingShortcuts(web_app_path, profile_path, title, app_id);

  if (all_shortcuts.empty()) {
    std::move(result_callback).Run(/*shortcut_deleted=*/true);
    return;
  }

  // If this is set, then keeping this as a local variable ensures it is not
  // destroyed while we use state from it (retrieved in `GetShortcutPaths()`).
  scoped_refptr<OsIntegrationTestOverride> test_override =
      OsIntegrationTestOverride::Get();
  if (test_override) {
    CHECK_IS_TEST();
    if (app_id) {
      test_override->RecordUnpinAppFromTaskbar(*app_id);
    }
    DeleteShortcuts(all_shortcuts, std::move(result_callback));
    return;
  }

  // TODO(crbug.com/40250252): Figure out how to make this call not crash &
  // incorporate unpin / pin methods in unit-tests.
  shell_integration::win::UnpinShortcuts(
      all_shortcuts, base::BindOnce(&DeleteShortcuts, all_shortcuts,
                                    std::move(result_callback)));
}

void CreateIconAndSetRelaunchDetails(const base::FilePath& web_app_path,
                                     const base::FilePath& icon_file,
                                     HWND hwnd,
                                     const ShortcutInfo& shortcut_info) {
  base::CommandLine command_line =
      shell_integration::CommandLineArgsForLauncher(
          shortcut_info.url, shortcut_info.app_id, shortcut_info.profile_path,
          "");

  command_line.SetProgram(shortcuts::GetChromeProxyPath());
  ui::win::SetRelaunchDetailsForWindow(command_line.GetCommandLineString(),
                                       base::AsWString(shortcut_info.title),
                                       hwnd);

  ui::win::SetAppIconForWindow(icon_file, 0, hwnd);
  CheckAndSaveIcon(icon_file, shortcut_info.favicon, true);
}

// Looks for a shortcut at "|shortcut_path|/|sanitized_shortcut_name|.lnk", plus
// any duplicates of it (i.e., ending in (1), (2), etc.). Appends any that are
// app shortcuts for the profile at |profile_path| to |shortcut_paths|.
void AppendShortcutsMatchingName(std::vector<base::FilePath>& shortcut_paths,
                                 const base::FilePath& shortcut_path,
                                 const base::FilePath& profile_path,
                                 const base::FilePath& sanitized_shortcut_name,
                                 std::optional<webapps::AppId> app_id) {
  const base::FilePath shortcut_filename =
      sanitized_shortcut_name.AddExtension(FILE_PATH_LITERAL(".lnk"));
  const base::FilePath shortcut_file_path =
      shortcut_path.Append(shortcut_filename);
  if (base::PathExists(shortcut_file_path) &&
      IsAppShortcutForProfile(shortcut_file_path, profile_path, app_id)) {
    shortcut_paths.push_back(shortcut_file_path);
  }

  base::FileEnumerator files(
      shortcut_path, false, base::FileEnumerator::FILES,
      shortcut_filename.InsertBeforeExtension(FILE_PATH_LITERAL(" (*)"))
          .value());
  base::FilePath shortcut_file = files.Next();
  while (!shortcut_file.empty()) {
    if (IsAppShortcutForProfile(shortcut_file, profile_path, app_id)) {
      shortcut_paths.push_back(shortcut_file);
    }
    shortcut_file = files.Next();
  }
}

void PinAppResult(bool pin_result) {
  // TODO(crbug.com/343734031): Log metric for pin PWA result.
}

bool CreatePlatformShortcuts(const base::FilePath& web_app_path,
                             const ShortcutLocations& creation_locations,
                             ShortcutCreationReason creation_reason,
                             const ShortcutInfo& shortcut_info) {
  // Nothing to do on Windows for hidden apps.
  if (creation_locations.applications_menu_location ==
      APP_MENU_LOCATION_HIDDEN) {
    return true;
  }

  // If this is set, then keeping this as a local variable ensures it is not
  // destroyed while we use state from it (retrieved in `GetShortcutPaths()`).
  scoped_refptr<OsIntegrationTestOverride> test_override =
      OsIntegrationTestOverride::Get();

  bool pin_to_taskbar =
      creation_locations.in_quick_launch_bar && CanPinShortcutToTaskbar();

  // We don't want to actually create shortcuts in the quick launch directory.
  // Those are created by Windows as a side effect of pinning a shortcut to
  // the taskbar, e.g., a desktop shortcut. So, create a copy of
  // shortcut_locations with in_quick_launch_bar turned off and pass that
  // to GetShortcutPaths.
  ShortcutLocations shortcut_locations_wo_quick_launch(creation_locations);
  shortcut_locations_wo_quick_launch.in_quick_launch_bar = false;

  // Shortcut paths under which to create shortcuts.
  std::vector<base::FilePath> shortcut_paths =
      GetShortcutPaths(shortcut_locations_wo_quick_launch);
  // Create/update the shortcut in the web app path for the "Pin To Taskbar"
  // option in the Windows versions that support pinning. We use the web app
  // path shortcut because we will overwrite it rather than appending unique
  // numbers if the shortcut already exists. This prevents pinned apps from
  // having unique numbers in their names.
  if (pin_to_taskbar) {
    shortcut_paths.push_back(web_app_path);
  }

  if (shortcut_paths.empty()) {
    return false;
  }

  if (!CreateShortcutsInPaths(
          web_app_path, shortcut_info, shortcut_paths, creation_reason,
          creation_locations.in_startup ? kRunOnOsLoginModeWindowed : "")) {
    return false;
  }

  if (!pin_to_taskbar) {
    return true;
  }

  // If the shortcut is pinned to the taskbar, ensure that we "mock" out that
  // behavior instead of actually changing OS state and pinning/unpinning on
  // Windows.
  // Pinning shortcuts on Windows requires approving an OS specific notification
  // dialog that pops up, which cannot be interacted with for testing due
  // to Windows limited access feature limitations. As such, storing the user
  // intent that the user wanted to pin the app to taskbar is enough here for
  // testing Chromium's behavior, instead of actually testing the OS state.
  if (test_override) {
    test_override->RecordPinAppToTaskbar(shortcut_info.app_id);
    return true;
  }

  base::FilePath file_name = GetSanitizedFileName(shortcut_info.title);
  // Use the web app path shortcut for pinning to avoid having unique numbers
  // in the application name.
  base::FilePath shortcut_to_pin =
      web_app_path.Append(file_name).AddExtension(installer::kLnkExt);

  // Prior to WIN11_24H2, Microsoft allowed Chrome to pin PWAs using
  // `IPinnedList3`.
  if (base::win::GetVersion() < base::win::Version::WIN11_24H2) {
    if (!PinShortcutToTaskbar(shortcut_to_pin)) {
      return false;
    }
    // This invalidates the Windows icon cache and causes the icon changes
    // to register with the taskbar and desktop.
    ::SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return true;
  }

  if (!base::FeatureList::IsEnabled(features::kWinPinPWAShortcutWithLAF)) {
    return false;
  }
  // Use the `ITaskbarManager` limited access feature to pin the PWA to the
  // taskbar.
  const std::wstring app_id(shell_integration::win::GetAppUserModelIdForApp(
      base::UTF8ToWide(GenerateApplicationNameFromInfo(shortcut_info)),
      shortcut_info.profile_path));

  // Define a lambda function that captures the PWA's `app_id` so the shortcut
  // can be pinned.
  browser_util::PinResultCallback can_pin_result_callback(base::BindOnce(
      [](const std::wstring& app_user_model_id, bool result) {
        if (result) {
          browser_util::PinAppToTaskbar(
              app_user_model_id,
              browser_util::PinAppToTaskbarChannel::kPinWebApp,
              base::BindOnce(&PinAppResult));
        }
      },
      app_id));

  browser_util::ShouldOfferToPin(
      app_id, browser_util::PinAppToTaskbarChannel::kPinWebApp,
      /*check_if_profiles_pinned=*/false, std::move(can_pin_result_callback));
  return true;
}

}  // namespace

base::FilePath GetSanitizedFileName(const std::u16string& name) {
  std::wstring file_name = base::AsWString(name);
  base::i18n::ReplaceIllegalCharactersInPath(&file_name, ' ');
  // Also remove '%' to avoid ShellExecute expansion issues if the filename
  // is used in registry commands.
  base::ReplaceChars(file_name, L"%", L" ", &file_name);
  if (base::IsReservedNameOnWindows(file_name)) {
    file_name.insert(0, 1, FILE_PATH_LITERAL('_'));
  }
  return base::FilePath(file_name);
}

std::vector<base::FilePath> FindAppShortcutsByProfileAppIdAndTitle(
    const base::FilePath& shortcut_path,
    const base::FilePath& profile_path,
    std::optional<std::u16string> shortcut_name,
    std::optional<webapps::AppId> app_id) {
  std::vector<base::FilePath> shortcut_paths;

  if (!shortcut_name.has_value()) {
    // Find all shortcuts for this profile.
    base::FileEnumerator files(shortcut_path, false,
                               base::FileEnumerator::FILES,
                               FILE_PATH_LITERAL("*.lnk"));
    base::FilePath shortcut_file = files.Next();
    while (!shortcut_file.empty()) {
      if (IsAppShortcutForProfile(shortcut_file, profile_path, app_id)) {
        shortcut_paths.push_back(shortcut_file);
      }
      shortcut_file = files.Next();
    }
  } else {
    // Find all shortcuts matching |shortcut_name|. Includes duplicates, if any
    // exist (e.g., "|shortcut_name| (2).lnk").
    AppendShortcutsMatchingName(shortcut_paths, shortcut_path, profile_path,
                                GetSanitizedFileName(*shortcut_name), app_id);
  }
  return shortcut_paths;
}

void OnShortcutInfoLoadedForSetRelaunchDetails(
    HWND hwnd,
    std::unique_ptr<ShortcutInfo> shortcut_info) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);

  // Set window's icon to the one we're about to create/update in the web app
  // path. The icon cache will refresh on icon creation.
  base::FilePath web_app_path = GetOsIntegrationResourcesDirectoryForApp(
      shortcut_info->profile_path, shortcut_info->app_id, shortcut_info->url);
  base::FilePath icon_file =
      GetIconFilePath(web_app_path, shortcut_info->title);

  PostShortcutIOTask(base::BindOnce(&CreateIconAndSetRelaunchDetails,
                                    web_app_path, icon_file, hwnd),
                     std::move(shortcut_info));
}

bool CheckAndSaveIcon(const base::FilePath& icon_file,
                      const gfx::ImageFamily& image,
                      bool refresh_shell_icon_cache) {
  if (!ShouldUpdateIcon(icon_file, image))
    return true;

  if (!base::CreateDirectory(icon_file.DirName()))
    return false;

  if (!SaveIconWithCheckSum(icon_file, image))
    return false;

  if (refresh_shell_icon_cache) {
    // Refresh shell's icon cache. This call is quite disruptive as user would
    // see explorer rebuilding the icon cache. It would be great that we find
    // a better way to achieve this.
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST | SHCNF_FLUSHNOWAIT,
                   nullptr, nullptr);
  }
  return true;
}

void CreatePlatformShortcuts(const base::FilePath& web_app_path,
                             const ShortcutLocations& creation_locations,
                             ShortcutCreationReason creation_reason,
                             const ShortcutInfo& shortcut_info,
                             CreateShortcutsCallback callback) {
  bool result = CreatePlatformShortcuts(web_app_path, creation_locations,
                                        creation_reason, shortcut_info);
  std::move(callback).Run(result);
}

void UpdatePlatformShortcuts(
    const base::FilePath& web_app_path,
    const std::u16string& old_app_title,
    std::optional<ShortcutLocations> user_specified_locations,
    ResultCallback callback,
    const ShortcutInfo& shortcut_info) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  // If this is set, then keeping this as a local variable ensures it is not
  // destroyed while we use state from it (retrieved in `GetShortcutPaths()`).
  scoped_refptr<OsIntegrationTestOverride> test_override =
      OsIntegrationTestOverride::Get();

  // Update the icon if necessary.
  const base::FilePath icon_file =
      GetIconFilePath(web_app_path, shortcut_info.title);
  bool success_updating_icon =
      CheckAndSaveIcon(icon_file, shortcut_info.favicon, true);

  ShortcutLocations existing_locations;
  if (user_specified_locations.has_value()) {
    existing_locations = GetAppExistingShortCutLocationImpl(shortcut_info);
  }

  bool require_creation_in_different_places =
      user_specified_locations.has_value() &&
      (user_specified_locations.value() != existing_locations);

  // If an update is triggered due to stacked installation calls, then ensure
  // that new shortcuts are created in user specified locations before
  // triggering a name update.
  if (require_creation_in_different_places) {
    ShortcutLocations creation_locations =
        MergeLocations(user_specified_locations.value(), existing_locations);
    CreatePlatformShortcuts(web_app_path, creation_locations,
                            SHORTCUT_CREATION_BY_USER, shortcut_info);
  }

  if (old_app_title != shortcut_info.title) {
    // The app's title has changed. Rename existing shortcuts.
    if (UpdateShortcuts(web_app_path, shortcut_info.profile_path, old_app_title,
                        shortcut_info) == Result::kError) {
      success_updating_icon = false;
    }

    // Also delete the old icon file and checksum file, to avoid leaving
    // orphaned files on disk. The new one was recreated above.
    const base::FilePath old_icon_file =
        GetIconFilePath(web_app_path, old_app_title);
    const base::FilePath old_checksum_file(
        old_icon_file.ReplaceExtension(kIconChecksumFileExt));
    base::DeleteFile(old_icon_file);
    base::DeleteFile(old_checksum_file);
  } else {
    // If the app title hasn't changed, kCurrentAppShortcutsVersion must have
    // changed. Currently the only upgrade needed for Windows shortcuts is to
    // add toast activation clsids to the shortcuts in the app menu. If future
    // version changes happen, we may want to use the apps.shortcuts_arch pref
    // to decide what shortcuts to update.
    UpdateAppMenuShortcuts(shortcut_info.profile_path, shortcut_info.title,
                           shortcut_info.app_id);
    success_updating_icon = true;
  }
  Result result = (success_updating_icon ? Result::kOk : Result::kError);
  std::move(callback).Run(result);
}

ShortcutLocations GetAppExistingShortCutLocationImpl(
    const ShortcutInfo& shortcut_info) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  // If this is set, then keeping this as a local variable ensures it is not
  // destroyed while we use state from it (retrieved in `GetShortcutPaths()`).
  scoped_refptr<OsIntegrationTestOverride> test_override =
      OsIntegrationTestOverride::Get();
  ShortcutLocations result;
  ShortcutLocations desktop;
  desktop.on_desktop = true;
  auto shortcut_paths = GetShortcutPaths(desktop);
  if (!shortcut_paths.empty() &&
      !FindAppShortcutsByProfileAppIdAndTitle(
           shortcut_paths.front(), shortcut_info.profile_path,
           shortcut_info.title, shortcut_info.app_id)
           .empty()) {
    result.on_desktop = true;
  }

  ShortcutLocations app_menu;
  app_menu.applications_menu_location = APP_MENU_LOCATION_SUBDIR_CHROMEAPPS;
  shortcut_paths = GetShortcutPaths(app_menu);
  if (!shortcut_paths.empty() &&
      !FindAppShortcutsByProfileAppIdAndTitle(
           shortcut_paths.front(), shortcut_info.profile_path,
           shortcut_info.title, shortcut_info.app_id)
           .empty()) {
    result.applications_menu_location = APP_MENU_LOCATION_SUBDIR_CHROMEAPPS;
  }

  ShortcutLocations quick_launch;
  quick_launch.in_quick_launch_bar = true;
  shortcut_paths = GetShortcutPaths(quick_launch);
  if (!shortcut_paths.empty() &&
      !FindAppShortcutsByProfileAppIdAndTitle(
           shortcut_paths.front(), shortcut_info.profile_path,
           shortcut_info.title, shortcut_info.app_id)
           .empty()) {
    result.in_quick_launch_bar = true;
  }

  ShortcutLocations start_up;
  start_up.in_startup = true;
  shortcut_paths = GetShortcutPaths(start_up);
  if (!shortcut_paths.empty() &&
      !FindAppShortcutsByProfileAppIdAndTitle(
           shortcut_paths.front(), shortcut_info.profile_path,
           shortcut_info.title, shortcut_info.app_id)
           .empty()) {
    result.in_startup = true;
  }
  return result;
}

void FinishDeletingPlatformShortcuts(
    const base::FilePath& web_app_path,
    scoped_refptr<base::TaskRunner> result_runner,
    DeleteShortcutsCallback result_callback,
    bool delete_result) {
  // If there are no more shortcuts in the Chrome Apps subdirectory, remove it.
  base::FilePath chrome_apps_dir;
  if (ShellUtil::GetShortcutPath(
          ShellUtil::SHORTCUT_LOCATION_START_MENU_CHROME_APPS_DIR,
          ShellUtil::CURRENT_USER, &chrome_apps_dir)) {
    if (base::IsDirectoryEmpty(chrome_apps_dir))
      base::DeleteFile(chrome_apps_dir);
  }
  bool result = delete_result;
  // Delete downloaded shortcut icons for the web app.
  if (!DeleteShortcutsMenuIcons(web_app_path))
    result = false;
  result_runner->PostTask(FROM_HERE,
                          BindOnce(std::move(result_callback), result));
}

void DeletePlatformShortcuts(const base::FilePath& web_app_path,
                             const ShortcutInfo& shortcut_info,
                             scoped_refptr<base::TaskRunner> result_runner,
                             DeleteShortcutsCallback callback) {
  // If this is set, then keeping this as a local variable ensures it is not
  // destroyed while we use state from it (retrieved in `GetShortcutPaths()`).
  scoped_refptr<OsIntegrationTestOverride> test_override =
      OsIntegrationTestOverride::Get();
  GetShortcutLocationsAndDeleteShortcuts(
      web_app_path, shortcut_info.profile_path, shortcut_info.title,
      shortcut_info.app_id,
      base::BindOnce(&FinishDeletingPlatformShortcuts, web_app_path,
                     std::move(result_runner), std::move(callback)));
}

void FinishDeletingAllShortcutsForProfile(bool result) {
  // If there are no more shortcuts in the Chrome Apps subdirectory, remove it.
  base::FilePath chrome_apps_dir;
  if (ShellUtil::GetShortcutPath(
          ShellUtil::SHORTCUT_LOCATION_START_MENU_CHROME_APPS_DIR,
          ShellUtil::CURRENT_USER, &chrome_apps_dir)) {
    // This will fail if dir is not empty, so no need to check if it's empty.
    base::DeleteFile(chrome_apps_dir);
  }
}

void DeleteAllShortcutsForProfile(const base::FilePath& profile_path) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  // If this is set, then keeping this as a local variable ensures it is not
  // destroyed while we use state from it (retrieved in `GetShortcutPaths()`).
  scoped_refptr<OsIntegrationTestOverride> test_override =
      OsIntegrationTestOverride::Get();
  GetShortcutLocationsAndDeleteShortcuts(
      base::FilePath(), profile_path, /*title=*/std::nullopt,
      /*app_id=*/std::nullopt,
      base::BindOnce(&FinishDeletingAllShortcutsForProfile));
}

std::vector<base::FilePath> GetShortcutPaths(
    const ShortcutLocations& creation_locations) {
  // Shortcut paths under which to create shortcuts.
  std::vector<base::FilePath> shortcut_paths;
  // if there is no ShortcutOverrirdeForTesting, set it to empty.
  scoped_refptr<OsIntegrationTestOverride> testing_shortcuts =
      OsIntegrationTestOverride::Get();
  // Locations to add to shortcut_paths.
  struct {
    bool use_this_location;
    ShellUtil::ShortcutLocation location_id;
  } locations[] = {
      {creation_locations.on_desktop, ShellUtil::SHORTCUT_LOCATION_DESKTOP},
      {creation_locations.applications_menu_location ==
           APP_MENU_LOCATION_SUBDIR_CHROMEAPPS,
       ShellUtil::SHORTCUT_LOCATION_START_MENU_CHROME_APPS_DIR},
      {// For some versions of Windows, `in_quick_launch_bar` indicates that we
       // are pinning to taskbar. This needs to be handled by callers.
       creation_locations.in_quick_launch_bar && CanPinShortcutToTaskbar(),
       ShellUtil::SHORTCUT_LOCATION_QUICK_LAUNCH},
      {creation_locations.in_startup, ShellUtil::SHORTCUT_LOCATION_STARTUP}};

  // Populate shortcut_paths.
  base::FilePath path;
  for (auto location : locations) {
    if (location.use_this_location) {
      if (ShellUtil::GetShortcutPath(location.location_id,
                                     ShellUtil::CURRENT_USER, &path)) {
        shortcut_paths.push_back(path);
      }
    }
  }
  return shortcut_paths;
}

base::FilePath GetIconFilePath(const base::FilePath& web_app_path,
                               const std::u16string& title) {
  return web_app_path.Append(GetSanitizedFileName(title))
      .AddExtension(FILE_PATH_LITERAL(".ico"));
}

bool IsAppShortcutForProfile(const base::FilePath& shortcut_file_name,
                             const base::FilePath& profile_path,
                             std::optional<webapps::AppId> app_id) {
  std::wstring cmd_line_string;
  if (base::win::ResolveShortcut(shortcut_file_name, nullptr,
                                 &cmd_line_string)) {
    cmd_line_string = L"program " + cmd_line_string;
    base::CommandLine shortcut_cmd_line =
        base::CommandLine::FromString(cmd_line_string);
    bool valid_command_line =
        shortcut_cmd_line.HasSwitch(switches::kProfileDirectory) &&
        shortcut_cmd_line.GetSwitchValuePath(switches::kProfileDirectory) ==
            profile_path.BaseName() &&
        shortcut_cmd_line.HasSwitch(switches::kAppId);
    if (app_id.has_value()) {
      valid_command_line =
          valid_command_line &&
          shortcut_cmd_line.GetSwitchValueUTF8(switches::kAppId) == app_id;
    }
    return valid_command_line;
  }

  return false;
}

}  // namespace internals

}  // namespace web_app
