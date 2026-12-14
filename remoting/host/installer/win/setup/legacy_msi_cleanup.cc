// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/installer/win/setup/legacy_msi_cleanup.h"

#include <windows.h>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <initializer_list>
#include <string>
#include <vector>

#include "base/base_paths_win.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/path_service.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/threading/scoped_blocking_call.h"
#include "base/win/registry.h"
#include "remoting/base/registry_util_win.h"
#include "remoting/host/installer/win/setup/file_util.h"
#include "remoting/host/installer/win/setup/installer_constants.h"

namespace remoting::installer {

namespace {

constexpr wchar_t kClassesKeyPath[] = L"SOFTWARE\\Classes";
constexpr wchar_t kClsidKeyPath[] = L"SOFTWARE\\Classes\\CLSID";

// Deletes `subkey` (recursively) under `parent_path`. A missing key counts as
// success.
bool DeleteRegistryKey(const std::wstring& parent_path,
                       const std::wstring& subkey,
                       REGSAM view) {
  // RegKey::DeleteKey() opens the target key with the access it needs, so the
  // parent only needs to be opened for reading.
  base::win::RegKey parent;
  LONG result = parent.Open(HKEY_LOCAL_MACHINE, parent_path.c_str(),
                            KEY_QUERY_VALUE | view);
  if (result == ERROR_FILE_NOT_FOUND) {
    return true;
  }
  if (result == ERROR_SUCCESS) {
    result = parent.DeleteKey(subkey.c_str());
  }
  if (result != ERROR_SUCCESS && result != ERROR_FILE_NOT_FOUND) {
    LOG(ERROR) << "Failed to delete legacy registry key " << parent_path << "\\"
               << subkey << ": " << result;
    return false;
  }
  return true;
}

// Deletes `value_name` from `key_path`. A missing key or value counts as
// success. If `delete_key_if_empty` is true, also deletes `key_path` if it no
// longer contains any values or subkeys.
bool DeleteRegistryValue(const std::wstring& key_path,
                         const wchar_t* value_name,
                         REGSAM view,
                         bool delete_key_if_empty) {
  {
    base::win::RegKey key;
    LONG result =
        key.Open(HKEY_LOCAL_MACHINE, key_path.c_str(), KEY_SET_VALUE | view);
    if (result == ERROR_FILE_NOT_FOUND) {
      return true;
    }
    if (result == ERROR_SUCCESS) {
      result = key.DeleteValue(value_name);
    }
    if (result != ERROR_SUCCESS && result != ERROR_FILE_NOT_FOUND) {
      LOG(ERROR) << "Failed to delete legacy registry value " << key_path
                 << "\\" << value_name << ": " << result;
      return false;
    }
  }

  if (delete_key_if_empty) {
    // Best-effort: a key that cannot be removed is harmless.
    DeleteKeyIfEmpty(HKEY_LOCAL_MACHINE, key_path, view);
  }
  return true;
}

// Returns the CLSIDs registered under the RdpDesktopSession AppID. The legacy
// RdpDesktopSession CLSID is derived from the MSI's version, so it is found by
// its `AppID` value rather than by a fixed GUID.
std::vector<std::wstring> FindRdpDesktopSessionClsids(REGSAM view) {
  std::vector<std::wstring> clsids;
  for (base::win::RegistryKeyIterator it(HKEY_LOCAL_MACHINE, kClsidKeyPath,
                                         view);
       it.Valid(); ++it) {
    const std::wstring clsid = it.Name();
    if (clsid.empty()) {
      continue;
    }
    base::win::RegKey key;
    if (key.Open(HKEY_LOCAL_MACHINE,
                 base::StrCat({kClsidKeyPath, L"\\", clsid}).c_str(),
                 KEY_QUERY_VALUE | view) != ERROR_SUCCESS) {
      continue;
    }
    std::wstring app_id;
    if (key.ReadValue(L"AppID", &app_id) == ERROR_SUCCESS &&
        base::EqualsCaseInsensitiveASCII(app_id, kRdpAppId)) {
      clsids.push_back(clsid);
    }
  }
  return clsids;
}

bool CleanUpLegacyComRegistration(REGSAM view) {
  bool success = true;
  auto track = [&success](bool result) { success = success && result; };

  track(DeleteRegistryKey(base::StrCat({kClassesKeyPath, L"\\AppId"}),
                          kRdpAppId, view));
  for (const std::wstring& clsid : FindRdpDesktopSessionClsids(view)) {
    track(DeleteRegistryKey(kClsidKeyPath, clsid, view));
  }
  for (const wchar_t* proxy_stub_clsid :
       {kIRdpDesktopSessionId, kIRdpDesktopSessionEventHandlerId}) {
    track(DeleteRegistryKey(kClsidKeyPath, proxy_stub_clsid, view));
  }
  const std::wstring interface_key =
      base::StrCat({kClassesKeyPath, L"\\Interface"});
  for (const wchar_t* iid :
       {kIDaemonControlId, kIDaemonControl2Id, kIRdpDesktopSessionId,
        kIRdpDesktopSessionEventHandlerId}) {
    track(DeleteRegistryKey(interface_key, iid, view));
  }
  track(DeleteRegistryKey(base::StrCat({kClassesKeyPath, L"\\TypeLib"}),
                          kChromotingTypeLibId, view));
  return success;
}

bool CleanUpLegacyRegistry(REGSAM view) {
  static constexpr wchar_t kRegisteredApplicationsKeyPath[] =
      L"SOFTWARE\\RegisteredApplications";
  static constexpr wchar_t kSecurityKeyKeyPath[] =
      L"SOFTWARE\\Google\\SecurityKey";
  static constexpr wchar_t kRemoteSecurityKeyPathValue[] =
      L"RemoteSecurityKeyPath";
  static constexpr wchar_t kSawbuckProvidersKeyPath[] =
      L"SOFTWARE\\Google\\Sawbuck\\Providers";
  static constexpr wchar_t kSawbuckProviderId[] =
      L"{2db51ca1-4fd8-4b88-b5a2-fb8606b66b02}";

  bool success = true;
  auto track = [&success](bool result) { success = success && result; };

  // Host settings written by the MSI or migrated by
  // `LegacyRegistryMigrationWorkItem`. Anything else under the host key is
  // kept, and the host key itself is only removed if nothing else remains.
  const std::wstring host_key =
      base::StrCat({L"SOFTWARE\\", kChromotingKeyPath});
  for (const wchar_t* subkey :
       {L"paired-clients", L"logging", L"peer-connection", L"crashpad",
        L"HostSettings", L"UrlForwarder"}) {
    track(DeleteRegistryKey(host_key, subkey, view));
  }
  DeleteKeyIfEmpty(HKEY_LOCAL_MACHINE, host_key, view);

  // URL forwarder and remote security key.
  track(DeleteRegistryKey(kClassesKeyPath, kUrlForwarderProgId, view));
  track(DeleteRegistryValue(kRegisteredApplicationsKeyPath, kUrlForwarderName,
                            view,
                            /*delete_key_if_empty=*/false));
  track(DeleteRegistryValue(kSecurityKeyKeyPath, kRemoteSecurityKeyPathValue,
                            view,
                            /*delete_key_if_empty=*/true));

  // RdpDesktopSession COM registration and Sawbuck trace provider.
  track(CleanUpLegacyComRegistration(view));
  track(DeleteRegistryKey(kSawbuckProvidersKeyPath, kSawbuckProviderId, view));

  return success;
}

// Returns true if `a` and `b` are the same directory or one contains the
// other. Components are compared case-insensitively, and separator style and
// trailing separators are ignored. An empty path overlaps everything.
bool PathsOverlap(const base::FilePath& a, const base::FilePath& b) {
  const std::vector<base::FilePath::StringType> a_components =
      a.NormalizePathSeparators().GetComponents();
  const std::vector<base::FilePath::StringType> b_components =
      b.NormalizePathSeparators().GetComponents();
  const size_t common = std::min(a_components.size(), b_components.size());
  for (size_t i = 0; i < common; ++i) {
    if (!base::FilePath::CompareEqualIgnoreCase(a_components[i],
                                                b_components[i])) {
      return false;
    }
  }
  return true;
}

// Schedules whatever remains under `legacy_install_dir` (e.g. files still
// locked by a lingering process) for deletion on reboot: files first, then
// child directories before parents, and finally `legacy_install_dir` itself.
// Never traverses `legacy_install_dir` if it is a reparse point.
void ScheduleRemainingFilesForRebootDeletion(
    const base::FilePath& legacy_install_dir) {
  // `base::FileEnumerator` skips child reparse points but enumerates through
  // `root_path` unconditionally. Only enumerate when `legacy_install_dir` is
  // confirmed not to be a reparse point.
  const DWORD attributes =
      ::GetFileAttributesW(legacy_install_dir.value().c_str());
  if (attributes != INVALID_FILE_ATTRIBUTES &&
      (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0) {
    std::vector<base::FilePath> directories;
    base::FileEnumerator enumerator(
        legacy_install_dir, /*recursive=*/true,
        base::FileEnumerator::FILES | base::FileEnumerator::DIRECTORIES);
    for (base::FilePath path = enumerator.Next(); !path.empty();
         path = enumerator.Next()) {
      if (enumerator.GetInfo().IsDirectory()) {
        directories.push_back(path);
      } else {
        ScheduleDeleteOnReboot(path);
      }
    }
    // Sort longest paths first so child directories are scheduled before
    // parents.
    std::ranges::sort(
        directories, std::ranges::greater(),
        [](const base::FilePath& path) { return path.value().size(); });
    for (const base::FilePath& directory : directories) {
      ScheduleDeleteOnReboot(directory);
    }
  }
  ScheduleDeleteOnReboot(legacy_install_dir);
  LOG(WARNING) << "Scheduled remaining legacy files for deletion on reboot.";
}

bool CleanUpLegacyInstallDir(const base::FilePath& legacy_install_dir,
                             const base::FilePath& new_install_dir) {
  if (legacy_install_dir.empty() || !base::PathExists(legacy_install_dir)) {
    return true;
  }
  // Never touch the new installation (e.g. if both resolve to the same
  // `Program Files` directory).
  if (PathsOverlap(legacy_install_dir, new_install_dir)) {
    LOG(WARNING) << "Legacy install directory overlaps the new installation; "
                 << "skipping removal of " << legacy_install_dir.value();
    return true;
  }

  LOG(WARNING) << "Removing legacy install directory "
               << legacy_install_dir.value();
  // Safe to delete recursively: the legacy install tree lives under
  // admin-writable-only `Program Files (x86)`, and neither
  // `DeletePathRecursively` nor `ScheduleRemainingFilesForRebootDeletion`
  // follows reparse points.
  if (base::DeletePathRecursively(legacy_install_dir)) {
    // Remove the `Program Files (x86)\Google` vendor directory only if nothing
    // else lives there (the call fails if the directory is not empty).
    const base::FilePath vendor_dir = legacy_install_dir.DirName();
    if (base::FilePath::CompareEqualIgnoreCase(vendor_dir.BaseName().value(),
                                               FILE_PATH_LITERAL("Google"))) {
      ::RemoveDirectoryW(vendor_dir.value().c_str());
    }
    return true;
  }

  ScheduleRemainingFilesForRebootDeletion(legacy_install_dir);
  return false;
}

}  // namespace

base::FilePath GetLegacyMsiInstallDir() {
  base::FilePath program_files_x86;
  if (!base::PathService::Get(base::DIR_PROGRAM_FILESX86, &program_files_x86)) {
    LOG(ERROR) << "Failed to resolve DIR_PROGRAM_FILESX86";
    return {};
  }
  // Switch on `OFFICIAL_BUILD` to match `chromoting.wxs` and
  // `kChromotingKeyPath`.
#if defined(OFFICIAL_BUILD)
  return program_files_x86.Append(FILE_PATH_LITERAL("Google"))
      .Append(FILE_PATH_LITERAL("Chrome Remote Desktop"));
#else
  return program_files_x86.Append(FILE_PATH_LITERAL("Chromoting"));
#endif
}

bool CleanUpLegacyMsiArtifacts(const base::FilePath& legacy_install_dir,
                               const base::FilePath& new_install_dir) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  bool registry_cleaned = CleanUpLegacyRegistry(KEY_WOW64_32KEY);
  bool files_cleaned =
      CleanUpLegacyInstallDir(legacy_install_dir, new_install_dir);
  return registry_cleaned && files_cleaned;
}

}  // namespace remoting::installer
