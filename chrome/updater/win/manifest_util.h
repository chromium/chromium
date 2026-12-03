// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_UPDATER_WIN_MANIFEST_UTIL_H_
#define CHROME_UPDATER_WIN_MANIFEST_UTIL_H_

#include <string>
#include <string_view>

#include "base/files/file_path.h"
#include "chrome/updater/win/protocol_parser_xml.h"

namespace updater {

// The values that `ReadOfflineInstallInfo()` reads from an offline manifest to
// install an app. Every field is empty if the offline directory is invalid, or
// if the function can't find or parse the manifest. Otherwise, a field is empty
// if the manifest doesn't provide it, except as noted on `installer_path`.
struct OfflineInstallInfo {
  // The manifest's system requirements, which apply to all of its apps.
  OfflineManifestSystemRequirements requirements;

  // The version of the app installer.
  std::string installer_version;

  // The app installer: the file in the app's offline directory that the
  // manifest's `run` attribute names, else the first file in that directory.
  // Empty if the manifest has no entry for the app, if `run` is an absolute
  // path or contains a `..` component, or if neither file exists.
  base::FilePath installer_path;

  // The command line arguments for the app installer.
  std::string install_args;

  // The text of the manifest's `<data>` element whose `index` attribute is the
  // requested install data index.
  std::string install_data;
};

// Parses the offline manifest file and returns the values that it provides to
// install `app_id`.
//
// The function looks for the manifest file "OfflineManifest.gup" inside the
// offline directory, and falls back to "<app_id>.gup" in the same directory if
// needed.
//
// `offline_dir_guid`: the offline directory is specified on the command line as
// a relative path in the format "/offlinedir {GUID}", where `{GUID}` is the
// `offline_dir_guid` parameter.
// * The actual offline directory is at `{CURRENT_PROCESS_DIR}\Offline\{GUID}`.
// * The offline manifest is at
//   `{CURRENT_PROCESS_DIR}\Offline\{GUID}\OfflineManifest.gup`.
// * The installer is in `{CURRENT_PROCESS_DIR}\Offline\{GUID}\{app_id}`.
//
// `install_data_index`: the `index` attribute of the manifest's `<data>`
// element whose text the function returns in `install_data`. If it is empty,
// `install_data` is empty.
//
// The manifest file contains the update check response in XML format.
// See https://github.com/google/omaha/blob/master/doc/ServerProtocol.md for
// protocol details.
OfflineInstallInfo ReadOfflineInstallInfo(const std::wstring& offline_dir_guid,
                                          std::string_view app_id,
                                          std::string_view install_data_index);

// Returns `true` if:
// * `arch` is empty, or
// * `arch` matches `current_architecture` ("x64" matches "x86_64"), or
// * `arch` is supported on the machine, as determined by
//   `::IsWow64GuestMachineSupported()`.
//   * If `::IsWow64GuestMachineSupported()` is not available or fails, returns
//     `true` if `arch` is x86.
bool IsArchitectureSupported(std::string_view arch,
                             std::string_view current_architecture);

// Returns `true` if `platform` is empty or equals "win", ignoring ASCII case.
bool IsPlatformCompatible(std::string_view platform);

// Checks if `current_architecture` is compatible with the entries in
// `arch_list`. `arch_list` can be a single entry, or multiple entries separated
// with `,`. Entries prefixed with `-` (negative entries) indicate
// non-compatible hosts. Non-prefixed entries indicate compatible guests.
//
// Returns `false` if a negative entry matches `current_architecture`, where
// "x64" matches "x86_64". Otherwise, returns `true` if `arch_list` has no
// non-prefixed entries, or if `IsArchitectureSupported()` accepts one of them.
//
// Examples:
// * `arch_list` == "x86": returns `true` on any host that can run x86 code.
// * `arch_list` == "x64": returns `true` only on x64 hosts.
// * `arch_list` == "x86,x64,-arm64": returns `false` if the underlying host is
//   arm64.
// * `arch_list` == "-arm64": returns `false` if the underlying host is arm64.
bool IsArchitectureCompatible(std::string_view arch_list,
                              std::string_view current_architecture);

// Returns `true` if `min_os_version` is valid and is less than or equal to the
// current OS version in the format "major.minor.build.patch".
//
// A valid `min_os_version` is in the format `major.minor.build.patch`. The
// `major`, `minor` and `build` are the values returned by `::GetVersionEx()`.
// The `patch` is the `UBR` value under the registry path
// `HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion`.
//
// The `build` and the `patch` components may be omitted if all that is needed
// is a minimum `major.minor` version. For example, `6.0` will match all OS
// versions that are at or above that version, regardless of `build` and `patch`
// numbers.
bool IsOSVersionCompatible(std::string_view min_os_version);

// Returns `true` if the platform, architecture, and OS within the parser
// `requirements` are all compatible with the current OS.
bool IsOsSupported(const OfflineManifestSystemRequirements& requirements);

}  // namespace updater

#endif  // CHROME_UPDATER_WIN_MANIFEST_UTIL_H_
