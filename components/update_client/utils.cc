// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/update_client/utils.h"

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/heap_array.h"
#include "base/containers/span.h"
#include "base/files/file.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/memory_mapped_file.h"
#include "base/functional/callback.h"
#include "base/functional/function_ref.h"
#include "base/json/json_file_value_serializer.h"
#include "base/logging.h"
#include "base/numerics/safe_conversions.h"
#include "base/path_service.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/system/sys_info.h"
#include "base/threading/platform_thread.h"
#include "base/threading/scoped_blocking_call.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/crx_file/id_util.h"
#include "components/update_client/configurator.h"
#include "components/update_client/network.h"
#include "components/update_client/update_client.h"
#include "components/update_client/update_client_errors.h"
#include "crypto/hash.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_WIN)
#include <shlobj.h>

#include "base/win/windows_version.h"
#endif  // BUILDFLAG(IS_WIN)

namespace update_client {

#if BUILDFLAG(IS_CHROMEOS)
// In ChromeOS, /tmp is a ramfs drive that can be too small
// for large downloads like Gemini Nano2v3. A larger tmpfiles.d
// mount has been created (see https://crrev.com/c/6810025) as a
// scratch space with access to the full stateful partition to
// handle these larger downloads.
constexpr char kTempDir[] = "/var/lib/odml/chrome_component_updater";

std::optional<base::FilePath> GetChromeOSLargeTempDir() {
  const base::FilePath larger_tmp_dir(kTempDir);
  if (base::DirectoryExists(larger_tmp_dir)) {
    return larger_tmp_dir;
  }
  return std::nullopt;
}
#endif  // BUILDFLAG(IS_CHROMEOS)

bool IsHttpServerError(int status_code) {
  return 500 <= status_code && status_code < 600;
}

bool IsHttpClientError(int status_code) {
  return 400 <= status_code && status_code < 500;
}

uint64_t ElapsedMillisecondsSince(base::TimeTicks start) {
  return base::saturated_cast<uint64_t>(
      (base::TimeTicks::Now() - start).InMilliseconds());
}

bool DeleteFileAndEmptyParentDirectory(const base::FilePath& filepath) {
  if (!RetryFileOperation(&base::DeleteFile, filepath)) {
    return false;
  }

  return DeleteEmptyDirectory(filepath.DirName());
}

bool DeleteEmptyDirectory(const base::FilePath& dir_path) {
  if (!base::IsDirectoryEmpty(dir_path)) {
    return true;
  }

  return RetryFileOperation(&base::DeleteFile, dir_path);
}

std::string GetCrxComponentID(const CrxComponent& component) {
  return component.app_id.empty() ? GetCrxIdFromPublicKeyHash(component.pk_hash)
                                  : component.app_id;
}

std::string GetCrxIdFromPublicKeyHash(base::span<const uint8_t> pk_hash) {
  const std::string result = crx_file::id_util::GenerateIdFromHash(pk_hash);
  CHECK(crx_file::id_util::IdIsValid(result));
  return result;
}

bool VerifyFileHash256(const base::FilePath& filepath,
                       const std::string& expected_hash_str) {
  std::array<uint8_t, crypto::hash::kSha256Size> expected_hash = {};
  if (!base::HexStringToSpan(expected_hash_str, expected_hash)) {
    return false;
  }

  base::File file(filepath,
                  base::File::FLAG_OPEN | base::File::FLAG_WIN_SEQUENTIAL_SCAN |
                      base::File::FLAG_READ | base::File::FLAG_NO_FOLLOW);
  if (!file.IsValid()) {
    return false;
  }

  std::array<uint8_t, crypto::hash::kSha256Size> hash = {};
  if (!crypto::hash::HashFile(crypto::hash::kSha256, &file, hash)) {
    return false;
  }

  return base::span(hash) == base::span(expected_hash);
}

bool IsValidBrand(const std::string& brand) {
  static constexpr size_t kMaxBrandSize = 4;
  return brand.empty() ||
         (brand.size() == kMaxBrandSize &&
          std::ranges::all_of(brand, &base::IsAsciiAlpha<char>));
}

// Helper function.
// Returns true if |part| matches the expression
// ^[<special_chars>a-zA-Z0-9]{min_length,max_length}$
bool IsValidInstallerAttributePart(const std::string& part,
                                   const std::string& special_chars,
                                   size_t min_length,
                                   size_t max_length) {
  return part.size() >= min_length && part.size() <= max_length &&
         std::ranges::all_of(part, [&special_chars](char ch) {
           return base::IsAsciiAlpha(ch) || base::IsAsciiDigit(ch) ||
                  special_chars.contains(ch);
         });
}

// Returns true if the |name| parameter matches ^[-_a-zA-Z0-9]{1,256}$ .
bool IsValidInstallerAttributeName(const std::string& name) {
  return IsValidInstallerAttributePart(name, "-_", 1, 256);
}

// Returns true if the |value| parameter matches ^[-.,;+_=$a-zA-Z0-9]{0,256}$ .
bool IsValidInstallerAttributeValue(const std::string& value) {
  return IsValidInstallerAttributePart(value, "-.,;+_=$", 0, 256);
}

bool IsValidInstallerAttribute(const InstallerAttribute& attr) {
  return IsValidInstallerAttributeName(attr.first) &&
         IsValidInstallerAttributeValue(attr.second);
}

void RemoveUnsecureUrls(std::vector<GURL>* urls) {
  CHECK(urls);
  std::erase_if(*urls,
                [](const GURL& url) { return !url.SchemeIsCryptographic(); });
}

CrxInstaller::Result InstallFunctionWrapper(
    base::OnceCallback<bool()> callback) {
  return CrxInstaller::Result(std::move(callback).Run()
                                  ? InstallError::NONE
                                  : InstallError::GENERIC_ERROR);
}

std::optional<base::DictValue> ReadManifest(const base::FilePath& unpack_path) {
  base::FilePath manifest =
      unpack_path.Append(FILE_PATH_LITERAL("manifest.json"));
  if (!base::PathExists(manifest)) {
    return std::nullopt;
  }
  JSONFileValueDeserializer deserializer(manifest);
  std::string error;
  std::unique_ptr<base::Value> root = deserializer.Deserialize(nullptr, &error);
  if (!root || !root->is_dict()) {
    return std::nullopt;
  }
  return std::move(root->GetDict());
}

std::string GetArchitecture() {
#if BUILDFLAG(IS_WIN)
  const base::win::OSInfo* os_info = base::win::OSInfo::GetInstance();
  return (os_info->IsWowX86OnARM64() || os_info->IsWowAMD64OnARM64())
             ? kArchArm64
             : base::SysInfo().OperatingSystemArchitecture();
#else   // BUILDFLAG(IS_WIN)
  return base::SysInfo().OperatingSystemArchitecture();
#endif  // BUILDFLAG(IS_WIN)
}

bool RetryFileOperation(
    base::FunctionRef<bool(const base::FilePath&)> file_operation,
    const base::FilePath& path,
    size_t tries,
    base::TimeDelta time_between_tries) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::WILL_BLOCK);

  while (!file_operation(path) && --tries) {
    base::PlatformThread::Sleep(time_between_tries);
  }
  return tries;
}

std::optional<base::FilePath> GetTempDirectory() {
#if BUILDFLAG(IS_CHROMEOS)
  if (std::optional<base::FilePath> larger_tmp_dir =
          GetChromeOSLargeTempDir()) {
    return larger_tmp_dir;
  }
#endif
  base::FilePath temp_dir;
#if BUILDFLAG(IS_WIN)
  if (base::GetSecureTempDirectory(&temp_dir)) {
    return temp_dir.StripTrailingSeparators();
  }
#else
  if (base::GetTempDir(&temp_dir)) {
    return temp_dir.StripTrailingSeparators();
  }
#endif
  return std::nullopt;
}

bool CreateTempDirectory(const base::FilePath::StringType& prefix,
                         base::FilePath* new_temp_path) {
#if BUILDFLAG(IS_CHROMEOS)
  if (std::optional<base::FilePath> larger_tmp_dir =
          GetChromeOSLargeTempDir()) {
    return base::CreateTemporaryDirInDir(*larger_tmp_dir, prefix,
                                         new_temp_path);
  }
#endif
  return base::CreateNewTempDirectory(prefix, new_temp_path);
}

#if BUILDFLAG(IS_WIN)
base::FilePath::StringType UTF8ToStringType(const std::string& utf8) {
  return base::UTF8ToWide(utf8);
}

std::string StringTypeToUTF8(const base::FilePath::StringType& stringtype) {
  return base::WideToUTF8(stringtype);
}
#endif  // BUILDFLAG(IS_WIN)

void CleanupDirectoriesOlderThan(const base::FilePath& dir,
                                 const base::FilePath::StringType& matcher,
                                 base::TimeDelta older_than) {
  // Enumerate the directories matching `matcher`.
  base::FileEnumerator(dir,
                       /*recursive=*/false, base::FileEnumerator::DIRECTORIES,
                       matcher)
      .ForEach([&](const base::FilePath& dir) {
        base::File::Info info;

        // Delete the directories older than `older_than`.
        if (base::GetFileInfo(dir, &info) &&
            ((info.creation_time + older_than) < base::Time::Now())) {
          RetryFileOperation(&base::DeletePathRecursively, dir);
        }
      });
}

base::FilePath GetPartialDownloadAppDir(const base::FilePath& cache_root,
                                        const std::string& app_id) {
  if (cache_root.empty() || app_id.empty()) {
    return base::FilePath();
  }
  // Hash `app_id` to a fixed-length lowercase hex directory name so any
  // non-empty app ID is safe across platforms (no path separators, Windows
  // reserved names, trailing dots/spaces, or case-insensitive collisions).
  const std::array<uint8_t, crypto::hash::kSha256Size> digest =
      crypto::hash::Sha256(app_id);
  return cache_root.AppendUTF8(kUrlFetcherPartialDir)
      .AppendUTF8(base::HexEncodeLower(base::span(digest).first<16>()));
}

base::FilePath GetPartialDownloadDir(const base::FilePath& cache_root,
                                     const std::string& app_id,
                                     std::string_view expected_hash) {
  const base::FilePath app_dir = GetPartialDownloadAppDir(cache_root, app_id);
  if (app_dir.empty() || expected_hash.size() != 64 ||
      !std::ranges::all_of(expected_hash, base::IsHexDigit<char>)) {
    return base::FilePath();
  }
  return app_dir.AppendUTF8(base::ToLowerASCII(expected_hash));
}

void PurgePartialDownloads(const base::FilePath& cache_root,
                           const std::string& app_id) {
  const base::FilePath app_dir = GetPartialDownloadAppDir(cache_root, app_id);
  if (app_dir.empty()) {
    return;
  }
  const base::FilePath partial_root =
      cache_root.AppendUTF8(kUrlFetcherPartialDir);
  if (base::IsLink(partial_root)) {
    VLOG(1) << "Skipping partial download purge under symlinked root: "
            << partial_root;
    return;
  }
  if (base::IsLink(app_dir)) {
    if (!RetryFileOperation(&base::DeleteFile, app_dir)) {
      VLOG(1) << "Failed to remove partial download link: " << app_dir;
    }
  } else if (base::PathExists(app_dir)) {
    if (!RetryFileOperation(&base::DeletePathRecursively, app_dir)) {
      VLOG(1) << "Failed to purge partial download dir: " << app_dir;
    }
  }
  if (base::DirectoryExists(partial_root) &&
      !DeleteEmptyDirectory(partial_root)) {
    VLOG(1) << "Failed to delete empty partial download root: " << partial_root;
  }
}

void CleanupStalePartialDownloads(const base::FilePath& cache_root,
                                  base::Time cutoff) {
  if (cache_root.empty()) {
    return;
  }
  const base::FilePath partial_root =
      cache_root.AppendUTF8(kUrlFetcherPartialDir);
  if (base::IsLink(partial_root) || !base::DirectoryExists(partial_root)) {
    return;
  }
  constexpr int kPartialCacheEnumTypes = base::FileEnumerator::FILES |
                                         base::FileEnumerator::DIRECTORIES
#if BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_FUCHSIA)
                                         | base::FileEnumerator::SHOW_SYM_LINKS
#endif
      ;
  base::FileEnumerator app_enum(partial_root, /*recursive=*/false,
                                kPartialCacheEnumTypes);
  for (base::FilePath app_entry = app_enum.Next(); !app_entry.empty();
       app_entry = app_enum.Next()) {
    if (base::IsLink(app_entry) || !app_enum.GetInfo().IsDirectory()) {
      if (!base::DeleteFile(app_entry)) {
        VLOG(1) << "Failed to delete unexpected partial cache entry: "
                << app_entry;
      }
      continue;
    }
    base::FileEnumerator hash_enum(app_entry, /*recursive=*/false,
                                   kPartialCacheEnumTypes);
    for (base::FilePath hash_entry = hash_enum.Next(); !hash_entry.empty();
         hash_entry = hash_enum.Next()) {
      if (base::IsLink(hash_entry) || !hash_enum.GetInfo().IsDirectory()) {
        if (!base::DeleteFile(hash_entry)) {
          VLOG(1) << "Failed to delete unexpected partial hash entry: "
                  << hash_entry;
        }
        continue;
      }
      const base::FilePath part_file =
          hash_entry.Append(kPartialPayloadFileName);
      bool should_delete = false;
      if (base::IsLink(part_file)) {
        should_delete = true;
      } else if (base::File::Info info; base::GetFileInfo(part_file, &info)) {
        should_delete = info.is_directory || info.last_modified < cutoff;
      } else {
        base::File::Info dir_info;
        should_delete = !base::GetFileInfo(hash_entry, &dir_info) ||
                        dir_info.last_modified < cutoff;
      }
      if (should_delete && !base::DeletePathRecursively(hash_entry)) {
        VLOG(1) << "Failed to delete stale partial download dir: "
                << hash_entry;
      }
    }
    if (!DeleteEmptyDirectory(app_entry)) {
      VLOG(1) << "Failed to delete empty partial app dir: " << app_entry;
    }
  }
  if (!DeleteEmptyDirectory(partial_root)) {
    VLOG(1) << "Failed to delete empty partial download root: " << partial_root;
  }
}

}  // namespace update_client
