// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_shortcut_win.h"

#include <shlobj.h>

#include <string>
#include <vector>

#include "base/base_paths_win.h"
#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/path_service.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/win/shortcut.h"
#include "chrome/browser/shell_integration_win.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_icon.h"
#include "chrome/common/channel_info.h"
#include "chrome/common/chrome_constants.h"
#include "chrome/common/chrome_icon_resources_win.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/install_static/install_details.h"
#include "components/version_info/channel.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/win/shell.h"

namespace omnibox_everywhere {

namespace {

int GetIconIndex(SearchEngineIcon icon) {
  // TODO(b/579433689): The loupe is black, so it is hard to see on a dark
  // taskbar. Replace it with an asset that reads on both themes.
  return icon == SearchEngineIcon::kGoogle
             ? icon_resources::kOmniboxEverywhereIndex
             : icon_resources::kOmniboxEverywhereSearchLoupeIndex;
}

bool IsOmniboxEverywhereIconIndex(int icon_index) {
  return icon_index == icon_resources::kOmniboxEverywhereIndex ||
         icon_index == icon_resources::kOmniboxEverywhereSearchLoupeIndex;
}

base::FilePath GetChromeExePath() {
  base::FilePath chrome_dir;
  if (!base::PathService::Get(base::DIR_EXE, &chrome_dir)) {
    return base::FilePath();
  }
  return chrome_dir.Append(chrome::kBrowserProcessExecutableName);
}

base::FilePath GetChromeProxyPath() {
  base::FilePath chrome_dir;
  if (!base::PathService::Get(base::DIR_EXE, &chrome_dir)) {
    return base::FilePath();
  }
  return chrome_dir.Append(FILE_PATH_LITERAL("chrome_proxy.exe"));
}

int GetDisplayNameMessageId() {
  if (install_static::InstallDetails::Get().is_primary_mode()) {
    return IDS_OMNIBOX_EVERYWHERE_NAME;
  }
  switch (chrome::GetChannel()) {
    case version_info::Channel::BETA:
      return IDS_OMNIBOX_EVERYWHERE_NAME_BETA;
    case version_info::Channel::DEV:
      return IDS_OMNIBOX_EVERYWHERE_NAME_DEV;
    case version_info::Channel::CANARY:
      return IDS_OMNIBOX_EVERYWHERE_NAME_CANARY;
    default:
      return IDS_OMNIBOX_EVERYWHERE_NAME;
  }
}

std::wstring GetShortcutName() {
  return base::StrCat({GetDisplayName(), L".lnk"});
}

// Returns an empty path if the Start Menu directory is unavailable.
base::FilePath GetStartMenuShortcutPath() {
  base::FilePath start_menu_dir;
  if (!base::PathService::Get(base::DIR_START_MENU, &start_menu_dir) ||
      start_menu_dir.empty()) {
    return base::FilePath();
  }
  return start_menu_dir.Append(GetShortcutName());
}

// Returns whether the shortcut at `shortcut_path` already resolves to the
// launch properties in `expected`.
bool ShortcutMatches(const base::FilePath& shortcut_path,
                     const base::win::ShortcutProperties& expected) {
  base::win::ShortcutProperties existing;
  if (!base::win::ResolveShortcutProperties(
          shortcut_path,
          base::win::ShortcutProperties::PROPERTIES_TARGET |
              base::win::ShortcutProperties::PROPERTIES_ARGUMENTS |
              base::win::ShortcutProperties::PROPERTIES_ICON |
              base::win::ShortcutProperties::PROPERTIES_APP_ID,
          &existing)) {
    return false;
  }
  return base::FilePath::CompareEqualIgnoreCase(existing.target.value(),
                                                expected.target.value()) &&
         existing.arguments == expected.arguments &&
         existing.app_id == expected.app_id &&
         base::FilePath::CompareEqualIgnoreCase(existing.icon.value(),
                                                expected.icon.value()) &&
         existing.icon_index == expected.icon_index;
}

// Clears the Windows shell icon cache and asks the shell to reload each
// updated shortcut without blocking on shell propagation.
// TODO(b/579433689): Extract this method to a common location.
void RefreshShortcutIcons(base::span<const base::FilePath> shortcut_paths) {
  if (shortcut_paths.empty()) {
    return;
  }
  SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST | SHCNF_FLUSHNOWAIT, nullptr,
                 nullptr);
  for (const base::FilePath& shortcut_path : shortcut_paths) {
    SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATH | SHCNF_FLUSHNOWAIT,
                   shortcut_path.value().c_str(), nullptr);
  }
}

// Points the shortcut at `shortcut_path` at `icon_index` if it belongs to this
// installation's Omnibox Everywhere and shows another icon. Returns whether it
// was rewritten.
bool UpdateShortcutIcon(const base::FilePath& shortcut_path, int icon_index) {
  const base::FilePath chrome_proxy = GetChromeProxyPath();
  if (chrome_proxy.empty()) {
    return false;
  }

  base::win::ShortcutProperties existing;
  if (!base::win::ResolveShortcutProperties(
          shortcut_path,
          base::win::ShortcutProperties::PROPERTIES_TARGET |
              base::win::ShortcutProperties::PROPERTIES_ICON |
              base::win::ShortcutProperties::PROPERTIES_APP_ID,
          &existing) ||
      existing.app_id != GetAppUserModelId() ||
      !base::FilePath::CompareEqualIgnoreCase(existing.target.value(),
                                              chrome_proxy.value())) {
    return false;
  }

  const base::FilePath chrome_exe = GetChromeExePath();
  if (base::FilePath::CompareEqualIgnoreCase(existing.icon.value(),
                                             chrome_exe.value()) &&
      existing.icon_index == icon_index) {
    return false;
  }

  base::win::ShortcutProperties update;
  update.set_icon(chrome_exe, icon_index);
  return base::win::CreateOrUpdateShortcutLink(
      shortcut_path, update, base::win::ShortcutOperation::kUpdateExisting);
}

}  // namespace

std::wstring GetDisplayName() {
  return base::UTF16ToWide(
      l10n_util::GetStringUTF16(GetDisplayNameMessageId()));
}

std::wstring GetAppUserModelId() {
  return shell_integration::win::GetAppUserModelIdForApp(
      chrome::kOmniboxEverywhereAppName,
      /*profile_path=*/base::FilePath());
}

void SetWindowProperties(HWND hwnd,
                         bool is_ephemeral,
                         bool allow_pinning,
                         SearchEngineIcon icon) {
  if (!hwnd) {
    return;
  }
  if (is_ephemeral) {
    // Ephemeral widgets are hidden from the taskbar and should not be pinned.
    ui::win::PreventWindowFromPinning(hwnd);
    return;
  }

  // Must precede SetAppDetailsForWindow(): the Shell ignores PreventPinning
  // once the AUMID is set.
  if (!allow_pinning) {
    ui::win::PreventWindowFromPinning(hwnd);
  }

  // In persistent mode, assign the dedicated AppUserModelId and relaunch
  // command so the widget groups separately on the taskbar and can be pinned.
  std::wstring app_id = GetAppUserModelId();
  base::FilePath target_exe = GetChromeProxyPath();
  base::CommandLine relaunch_command(
      target_exe.empty() ? base::CommandLine::ForCurrentProcess()->GetProgram()
                         : target_exe);
  relaunch_command.AppendSwitch(switches::kOmniboxEverywhere);

  ui::win::SetAppDetailsForWindow(app_id, /*app_icon_path=*/GetChromeExePath(),
                                  /*app_icon_index=*/GetIconIndex(icon),
                                  relaunch_command.GetCommandLineString(),
                                  /*relaunch_display_name=*/GetDisplayName(),
                                  hwnd);
}

void SetWindowRelaunchIcon(HWND hwnd, SearchEngineIcon icon) {
  if (!hwnd) {
    return;
  }
  ui::win::SetAppIconForWindow(GetChromeExePath(), GetIconIndex(icon), hwnd);
}

OmniboxEverywhereShortcutHelperWin::OmniboxEverywhereShortcutHelperWin() =
    default;

OmniboxEverywhereShortcutHelperWin::~OmniboxEverywhereShortcutHelperWin() =
    default;

bool OmniboxEverywhereShortcutHelperWin::CreateStartMenuShortcut(
    SearchEngineIcon icon) {
  const base::FilePath shortcut_path = GetStartMenuShortcutPath();
  if (shortcut_path.empty()) {
    return false;
  }

  base::FilePath chrome_proxy_path = GetChromeProxyPath();
  if (chrome_proxy_path.empty()) {
    return false;
  }

  base::win::ShortcutProperties shortcut_properties;
  shortcut_properties.set_target(chrome_proxy_path);
  shortcut_properties.set_arguments(
      base::StrCat({L"--", base::ASCIIToWide(switches::kOmniboxEverywhere)}));
  shortcut_properties.set_app_id(GetAppUserModelId());
  int icon_index = GetIconIndex(icon);
  if (icon == SearchEngineIcon::kUnknown) {
    // Preserve an existing Omnibox Everywhere icon while the default search
    // engine is unknown, rather than returning early, so `ShortcutMatches()`
    // below still repairs a stale target, arguments, or AUMID.
    base::win::ShortcutProperties existing;
    if (base::PathExists(shortcut_path) &&
        base::win::ResolveShortcutProperties(
            shortcut_path, base::win::ShortcutProperties::PROPERTIES_ICON,
            &existing) &&
        base::FilePath::CompareEqualIgnoreCase(existing.icon.value(),
                                               GetChromeExePath().value()) &&
        IsOmniboxEverywhereIconIndex(existing.icon_index)) {
      icon_index = existing.icon_index;
    }
  }
  shortcut_properties.set_icon(GetChromeExePath(), icon_index);
  shortcut_properties.set_description(GetDisplayName());

  // A shortcut left by an older install may point at a stale target or AUMID,
  // which breaks taskbar pinning, so rewrite anything that does not match.
  if (base::PathExists(shortcut_path) &&
      ShortcutMatches(shortcut_path, shortcut_properties)) {
    return true;
  }

  const bool created = base::win::CreateOrUpdateShortcutLink(
      shortcut_path, shortcut_properties,
      base::win::ShortcutOperation::kCreateAlways);
  if (created) {
    RefreshShortcutIcons(base::span_from_ref(shortcut_path));
  }
  return created;
}

void OmniboxEverywhereShortcutHelperWin::UpdateShortcutIcons(
    SearchEngineIcon icon) {
  if (icon == SearchEngineIcon::kUnknown) {
    return;
  }
  const int icon_index = GetIconIndex(icon);
  std::vector<base::FilePath> rewritten_shortcuts;

  const base::FilePath start_menu_shortcut = GetStartMenuShortcutPath();
  if (!start_menu_shortcut.empty() && base::PathExists(start_menu_shortcut) &&
      UpdateShortcutIcon(start_menu_shortcut, icon_index)) {
    rewritten_shortcuts.push_back(start_menu_shortcut);
  }

  // Pinning copies the shortcut, so the copies have to be updated separately.
  // TODO(b/579433689): Extract pinned-shortcut enumeration into a shared helper
  // (also duplicated in shell_integration_win.cc,
  // profile_shortcut_manager_win.cc, and web_app_shortcut_win.cc).
  std::vector<base::FilePath> pin_dirs;
  base::FilePath dir;
  if (base::PathService::Get(base::DIR_TASKBAR_PINS, &dir)) {
    pin_dirs.push_back(dir);
  }
  if (base::PathService::Get(base::DIR_IMPLICIT_APP_SHORTCUTS, &dir)) {
    base::FileEnumerator subdirs(dir, /*recursive=*/false,
                                 base::FileEnumerator::DIRECTORIES);
    for (base::FilePath subdir = subdirs.Next(); !subdir.empty();
         subdir = subdirs.Next()) {
      pin_dirs.push_back(subdir);
    }
  }
  for (const base::FilePath& pin_dir : pin_dirs) {
    base::FileEnumerator shortcuts(pin_dir, /*recursive=*/false,
                                   base::FileEnumerator::FILES,
                                   FILE_PATH_LITERAL("*.lnk"));
    for (base::FilePath shortcut = shortcuts.Next(); !shortcut.empty();
         shortcut = shortcuts.Next()) {
      if (UpdateShortcutIcon(shortcut, icon_index)) {
        rewritten_shortcuts.push_back(shortcut);
      }
    }
  }

  RefreshShortcutIcons(rewritten_shortcuts);
}

}  // namespace omnibox_everywhere
