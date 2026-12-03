// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/updater/win/manifest_util.h"

#include <windows.h>

#include <stdint.h>

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/base_paths.h"
#include "base/containers/fixed_flat_map.h"
#include "base/files/file.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/logging.h"
#include "base/path_service.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/version.h"
#include "base/win/windows_version.h"
#include "chrome/updater/util/win_util.h"
#include "chrome/updater/win/protocol_parser_xml.h"
#include "components/update_client/utils.h"

namespace updater {
namespace {

constexpr char kArchAmd64Omaha3[] = "x64";

// Returns `true` if `arch` names `current_architecture`, treating the Omaha 3
// offline manifest name "x64" as `update_client::kArchAmd64`.
bool IsArchitectureMatch(std::string_view arch,
                         std::string_view current_architecture) {
  return arch == current_architecture ||
         (arch == kArchAmd64Omaha3 &&
          current_architecture == update_client::kArchAmd64);
}

std::optional<base::FilePath> GetOfflineManifest(
    const base::FilePath& offline_dir,
    std::string_view app_id) {
  // Check manifest with fixed name first.
  base::FilePath manifest_path = offline_dir.Append(L"OfflineManifest.gup");
  if (base::PathExists(manifest_path)) {
    return manifest_path;
  }

  // Then check the legacy app specific manifest.
  manifest_path =
      offline_dir.AppendUTF8(app_id).AddExtension(FILE_PATH_LITERAL(".gup"));
  return base::PathExists(manifest_path)
             ? std::optional<base::FilePath>(manifest_path)
             : std::nullopt;
}

std::optional<ProtocolParserXML::Results> ParseOfflineManifest(
    const base::FilePath& offline_dir,
    std::string_view app_id) {
  std::optional<base::FilePath> manifest_path =
      GetOfflineManifest(offline_dir, app_id);
  if (!manifest_path) {
    VLOG(2) << "Cannot find manifest file in: " << offline_dir;
    return std::nullopt;
  }

  std::optional<int64_t> file_size = base::GetFileSize(manifest_path.value());
  if (!file_size.has_value()) {
    VLOG(2) << "Cannot determine manifest file size.";
    return std::nullopt;
  }

  static constexpr int64_t kMaxManifestSize = 1024 * 1024;
  if (file_size.value() > kMaxManifestSize) {
    VLOG(2) << "Manifest file is too large.";
    return std::nullopt;
  }

  std::string contents(file_size.value(), '\0');
  if (base::ReadFile(manifest_path.value(), contents.data(),
                     file_size.value()) == -1) {
    VLOG(2) << "Failed to load manifest file: " << manifest_path.value();
    return std::nullopt;
  }
  std::optional<ProtocolParserXML::Results> parsed_manifest =
      ProtocolParserXML::Parse(contents);
  VLOG_IF(2, !parsed_manifest)
      << "Failed to parse XML manifest file: " << manifest_path.value();
  return parsed_manifest;
}

}  // namespace

OfflineInstallInfo ReadOfflineInstallInfo(const std::wstring& offline_dir_guid,
                                          std::string_view app_id,
                                          std::string_view install_data_index) {
  if (offline_dir_guid.empty()) {
    VLOG(1) << "Unexpected: offline install without an offline directory.";
    return {};
  }

  if (!IsGuid(offline_dir_guid)) {
    VLOG(1) << "Unexpected: offline directory needs to be a GUID: "
            << offline_dir_guid;
    return {};
  }

  const base::FilePath offline_dir = [&offline_dir_guid] {
    base::FilePath offline_dir;
    return base::PathService::Get(base::DIR_EXE, &offline_dir)
               ? offline_dir.Append(L"Offline").Append(offline_dir_guid)
               : base::FilePath();
  }();
  if (offline_dir.empty()) {
    VLOG(1) << "Unexpected: offline directory empty.";
    return {};
  }

  const std::optional<ProtocolParserXML::Results> manifest_parsed =
      ParseOfflineManifest(offline_dir, app_id);
  if (!manifest_parsed) {
    return {};
  }

  OfflineInstallInfo install_info;
  install_info.requirements = manifest_parsed->system_requirements;
  const std::vector<ProtocolParserXML::App>& app_list = manifest_parsed->apps;
  auto it = std::ranges::find_if(
      app_list, [&app_id](const ProtocolParserXML::App& result) {
        return base::EqualsCaseInsensitiveASCII(result.app_id, app_id);
      });
  if (it == std::end(app_list)) {
    VLOG(2) << "No manifest data for app: " << app_id;
    return install_info;
  }

  install_info.installer_version = it->manifest.version;
  install_info.installer_path = [&offline_dir, &app_id, &it] {
    const base::FilePath app_dir(offline_dir.AppendUTF8(app_id));
    const base::FilePath run_path(
        base::FilePath::FromUTF8Unsafe(it->manifest.run));
    if (run_path.IsAbsolute() || run_path.ReferencesParent()) {
      VLOG(1) << "Manifest run path is unsafe (absolute or traversal): "
              << it->manifest.run;
      return base::FilePath();
    }

    // An empty `run` names `app_dir` itself, so check that `path` is a file.
    const base::FilePath path(app_dir.AppendUTF8(it->manifest.run));
    base::File::Info info;
    if (base::GetFileInfo(path, &info) && !info.is_directory) {
      return path;
    }
    return base::FileEnumerator(
               app_dir, /*recursive=*/false, base::FileEnumerator::FILES,
               /*pattern=*/{}, base::FileEnumerator::FolderSearchPolicy::ALL,
               base::FileEnumerator::ErrorPolicy::IGNORE_ERRORS)
        .Next();
  }();
  install_info.install_args = it->manifest.arguments;

  if (!install_data_index.empty()) {
    auto data_iter =
        std::ranges::find(it->data, install_data_index,
                          &ProtocolParserXML::Data::install_data_index);
    if (data_iter == std::end(it->data)) {
      VLOG(2) << "Install data index not found: " << install_data_index;
      return install_info;
    }
    install_info.install_data = data_iter->text;
  }
  return install_info;
}

bool IsArchitectureSupported(std::string_view arch,
                             std::string_view current_architecture) {
  if (arch.empty() || IsArchitectureMatch(arch, current_architecture)) {
    return true;
  }

  using IsWow64GuestMachineSupportedFunc = HRESULT(WINAPI*)(USHORT, BOOL*);
  const IsWow64GuestMachineSupportedFunc is_wow64_guest_machine_supported =
      reinterpret_cast<IsWow64GuestMachineSupportedFunc>(::GetProcAddress(
          ::GetModuleHandle(L"kernel32.dll"), "IsWow64GuestMachineSupported"));

  if (is_wow64_guest_machine_supported) {
    static constexpr auto kNativeArchitectureStringsToImages =
        base::MakeFixedFlatMap<std::string_view, int>({
            {update_client::kArchIntel, IMAGE_FILE_MACHINE_I386},
            {kArchAmd64Omaha3, IMAGE_FILE_MACHINE_AMD64},
            {update_client::kArchAmd64, IMAGE_FILE_MACHINE_AMD64},
            {update_client::kArchArm64, IMAGE_FILE_MACHINE_ARM64},
        });

    const auto image = kNativeArchitectureStringsToImages.find(arch);
    if (image != kNativeArchitectureStringsToImages.end()) {
      BOOL is_machine_supported = false;
      if (SUCCEEDED(is_wow64_guest_machine_supported(
              static_cast<USHORT>(image->second), &is_machine_supported))) {
        return is_machine_supported;
      }
    }
  }

  return arch == update_client::kArchIntel;
}

bool IsPlatformCompatible(std::string_view platform) {
  return platform.empty() || base::EqualsCaseInsensitiveASCII(platform, "win");
}

bool IsArchitectureCompatible(std::string_view arch_list,
                              std::string_view current_architecture) {
  std::vector<std::string_view> included_archs;
  for (std::string_view entry : base::SplitStringPiece(
           arch_list, ",", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY)) {
    if (const std::optional<std::string_view> excluded_arch =
            base::RemovePrefix(entry, "-")) {
      if (IsArchitectureMatch(*excluded_arch, current_architecture)) {
        return false;
      }
    } else {
      included_archs.push_back(entry);
    }
  }
  return included_archs.empty() ||
         std::ranges::any_of(included_archs, [&](std::string_view arch) {
           return IsArchitectureSupported(arch, current_architecture);
         });
}

bool IsOSVersionCompatible(std::string_view min_os_version) {
  if (min_os_version.empty()) {
    return true;
  }

  // `base::win::OSInfo` gets the `major`, `minor` and `build` from
  // `::GetVersionEx()`, and the `patch` from the `UBR` value under the registry
  // path `HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion`.
  const base::win::OSInfo::VersionNumber& version_number =
      base::win::OSInfo::GetInstance()->version_number();

  const base::Version current_version(
      {version_number.major, version_number.minor, version_number.build,
       version_number.patch});
  const base::Version other_version(min_os_version);
  return current_version.IsValid() && other_version.IsValid() &&
         (current_version.CompareTo(other_version) >= 0);
}

bool IsOsSupported(
    const OfflineManifestSystemRequirements& system_requirements) {
  return IsPlatformCompatible(system_requirements.platform) &&
         IsArchitectureCompatible(system_requirements.arch,
                                  update_client::GetArchitecture()) &&
         IsOSVersionCompatible(system_requirements.min_os_version);
}

}  // namespace updater
