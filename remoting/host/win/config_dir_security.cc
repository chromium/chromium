// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/win/config_dir_security.h"

#include <windows.h>

#include <algorithm>
#include <cstddef>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base_paths_win.h"
#include "base/check.h"
#include "base/check_is_test.h"
#include "base/files/file.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/no_destructor.h"
#include "base/path_service.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/synchronization/lock.h"
#include "base/thread_annotations.h"
#include "base/threading/platform_thread.h"
#include "base/threading/scoped_blocking_call.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/unguessable_token.h"
#include "base/win/registry.h"
#include "base/win/scoped_handle.h"
#include "base/win/security_descriptor.h"
#include "remoting/base/branding.h"
#include "remoting/host/win/config_dir_entry_security.h"
#include "remoting/host/win/file_security_util.h"
#include "remoting/host/win/secure_delete.h"
#include "remoting/host/win/security_descriptor.h"

namespace remoting {

namespace {

ConfigDirMoveFileExCallback DefaultMoveFileExCallback() {
  return base::BindRepeating(
      [](const wchar_t* existing, const wchar_t* new_name, DWORD flags) {
        return ::MoveFileExW(existing, new_name, flags);
      });
}

struct MoveFileExCallbackState {
  base::Lock lock;
  ConfigDirMoveFileExCallback callback GUARDED_BY(lock) =
      DefaultMoveFileExCallback();
};

MoveFileExCallbackState& GetMoveFileExCallbackState() {
  static base::NoDestructor<MoveFileExCallbackState> state;
  return *state;
}

ConfigDirMoveFileExCallback GetMoveFileExCallback() {
  auto& state = GetMoveFileExCallbackState();
  base::AutoLock lock(state.lock);
  return state.callback;
}

struct AfterCreateDirectoryCallbackState {
  base::Lock lock;
  ConfigDirAfterCreateDirectoryCallback callback GUARDED_BY(lock);
};

AfterCreateDirectoryCallbackState& GetAfterCreateDirectoryCallbackState() {
  static base::NoDestructor<AfterCreateDirectoryCallbackState> state;
  return *state;
}

ConfigDirAfterCreateDirectoryCallback GetAfterCreateDirectoryCallback() {
  auto& state = GetAfterCreateDirectoryCallbackState();
  base::AutoLock lock(state.lock);
  return state.callback;
}

bool CreateDirectoryForConfigDir(const base::FilePath& path,
                                 SECURITY_ATTRIBUTES* sa) {
  if (!::CreateDirectoryW(path.value().c_str(), sa)) {
    return false;
  }
  ConfigDirAfterCreateDirectoryCallback callback =
      GetAfterCreateDirectoryCallback();
  if (!callback.is_null()) {
    CHECK_IS_TEST();
    callback.Run(path);
  }
  return true;
}

bool MoveFileForConfigDir(const base::FilePath& from,
                          const base::FilePath& to,
                          DWORD flags) {
  return GetMoveFileExCallback().Run(from.value().c_str(),
                                     to.empty() ? nullptr : to.value().c_str(),
                                     flags) != FALSE;
}

void ScheduleConfigDirDeleteOnReboot(const base::FilePath& path) {
  if (!GetMoveFileExCallback().Run(path.value().c_str(), nullptr,
                                   MOVEFILE_DELAY_UNTIL_REBOOT)) {
    PLOG(WARNING) << "Failed to schedule deletion on reboot for "
                  << path.value();
  }
}

constexpr DWORD kShareAll =
    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
constexpr DWORD kShareNoDelete = FILE_SHARE_READ | FILE_SHARE_WRITE;

// Access requested on the directories that are pinned while the configuration
// directory is secured. Share modes are only enforced between handles that
// have data (read/execute/write/append) or delete access, so a handle with
// only `READ_CONTROL | WRITE_DAC | WRITE_OWNER | FILE_READ_ATTRIBUTES` neither
// conflicts with nor blocks a handle that has delete access.
// `FILE_LIST_DIRECTORY` makes the pinning handles take part in share-mode
// checks: opened without `FILE_SHARE_DELETE`, the open fails with
// `ERROR_SHARING_VIOLATION` if another handle with delete access already
// exists (e.g. one an unprivileged user opened before the directory was
// hardened), and no such handle can be opened while the directory is pinned.
constexpr DWORD kPinnedDirAccess = READ_CONTROL | WRITE_DAC | WRITE_OWNER |
                                   FILE_READ_ATTRIBUTES | FILE_LIST_DIRECTORY;

// Maximum non-admin rights allowed on an already-recorded `config_dir` to skip
// replacing the directory object. Accepts both `kHostConfigDirSddl` (traverse
// only) and `daemon_controller`'s `kConfigDirSecurityDescriptor` (`GRGX`),
// while rejecting any write, delete, or metadata/ACL-write rights (`WRITE_DAC`,
// `WRITE_OWNER`, `FILE_WRITE_ATTRIBUTES`, `DELETE`, `FILE_ADD_FILE`, etc.).
constexpr ACCESS_MASK kReadOnlyNonAdminMask =
    FILE_GENERIC_READ | FILE_GENERIC_EXECUTE | SYNCHRONIZE;

// Non-admin rights permitted by `kHostConfigDirSddl`, used to verify that a
// leftover staging or renamed-aside sibling directory was created/hardened by
// `SecureConfigDirectory()` before recovering or removing it.
constexpr ACCESS_MASK kTraverseOnlyNonAdminMask = FILE_TRAVERSE | SYNCHRONIZE;

// Non-admin rights permitted on pre-existing intermediate directories (such as
// `%ProgramData%\Google`): everything except delete, delete-child, and
// permission/owner writes.
constexpr ACCESS_MASK kAllowedAncestorNonAdminMask =
    ~ACCESS_MASK{DELETE | FILE_DELETE_CHILD | WRITE_DAC | WRITE_OWNER};

// Registry value under `HKLM\SOFTWARE\<kChromotingRegistryKeyPath>` recording
// the volume serial and file index of the `config_dir` created or replaced by
// `SecureConfigDirectory()`.
constexpr wchar_t kSecuredConfigDirIdValueName[] = L"SecuredConfigDirId";

constexpr wchar_t kStagingDirSuffix[] = L".new.";
constexpr wchar_t kOldDirSuffix[] = L".old.";
constexpr size_t kTokenHexLength = 32;

// Brief bounded retry for transient sharing violations (e.g. AV scanners or
// indexers) during the one-time directory swap.
constexpr int kMoveFileMaxAttempts = 3;
constexpr base::TimeDelta kMoveFileRetryDelay = base::Milliseconds(25);

bool IsNotFoundError(DWORD err) {
  return err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND;
}

bool MoveFileWithSharingRetry(const base::FilePath& from,
                              const base::FilePath& to) {
  for (int attempt = 0; attempt < kMoveFileMaxAttempts; ++attempt) {
    if (MoveFileForConfigDir(from, to, 0)) {
      return true;
    }
    const DWORD err = ::GetLastError();
    if (err != ERROR_SHARING_VIOLATION || attempt + 1 == kMoveFileMaxAttempts) {
      ::SetLastError(err);
      return false;
    }
    base::PlatformThread::Sleep(kMoveFileRetryDelay);
  }
  return false;
}

std::wstring FormatFileObjectId(const BY_HANDLE_FILE_INFORMATION& info) {
  return base::ASCIIToWide(
      base::StringPrintf("%08lx:%08lx:%08lx",
                         static_cast<unsigned long>(info.dwVolumeSerialNumber),
                         static_cast<unsigned long>(info.nFileIndexHigh),
                         static_cast<unsigned long>(info.nFileIndexLow)));
}

bool MatchesRecordedConfigDirId(const BY_HANDLE_FILE_INFORMATION& info) {
  const std::wstring key_path =
      base::StrCat({L"SOFTWARE\\", kChromotingRegistryKeyPath});
  base::win::RegKey key;
  if (key.Open(HKEY_LOCAL_MACHINE, key_path.c_str(),
               KEY_QUERY_VALUE | KEY_WOW64_64KEY) != ERROR_SUCCESS) {
    return false;
  }
  std::wstring recorded_id;
  if (key.ReadValue(kSecuredConfigDirIdValueName, &recorded_id) !=
      ERROR_SUCCESS) {
    return false;
  }
  return recorded_id == FormatFileObjectId(info);
}

void RecordTrustedConfigDirId(const BY_HANDLE_FILE_INFORMATION& info) {
  const std::wstring key_path =
      base::StrCat({L"SOFTWARE\\", kChromotingRegistryKeyPath});
  base::win::RegKey key;
  LONG result = key.Create(HKEY_LOCAL_MACHINE, key_path.c_str(),
                           KEY_SET_VALUE | KEY_WOW64_64KEY);
  if (result != ERROR_SUCCESS) {
    LOG(WARNING) << "Failed to open/create registry key " << key_path
                 << " to record secured config directory ID: " << result;
    return;
  }
  const std::wstring id = FormatFileObjectId(info);
  result = key.WriteValue(kSecuredConfigDirIdValueName, id.c_str());
  if (result != ERROR_SUCCESS) {
    LOG(WARNING) << "Failed to record secured config directory ID: " << result;
  }
}

bool IsLeftoverSiblingName(std::wstring_view entry_name,
                           std::wstring_view target_base_name,
                           std::wstring_view suffix) {
  if (entry_name.size() !=
      target_base_name.size() + suffix.size() + kTokenHexLength) {
    return false;
  }
  if (!base::FilePath::CompareEqualIgnoreCase(
          entry_name.substr(0, target_base_name.size()), target_base_name) ||
      !base::EqualsCaseInsensitiveASCII(
          entry_name.substr(target_base_name.size(), suffix.size()), suffix)) {
    return false;
  }
  const std::wstring_view token =
      entry_name.substr(target_base_name.size() + suffix.size());
  return std::ranges::all_of(token,
                             [](wchar_t ch) { return base::IsHexDigit(ch); });
}

// Enumerates the base names of direct non-directory, non-reparse files in
// `long_dir` (which must already be in extended-length form), or returns
// `std::nullopt` if enumeration fails.
std::optional<std::vector<base::FilePath::StringType>>
EnumerateRegularFileNames(const base::FilePath& long_dir) {
  std::vector<base::FilePath::StringType> file_names;
  base::FileEnumerator enumerator(
      long_dir, /*recursive=*/false,
      base::FileEnumerator::FILES | base::FileEnumerator::DIRECTORIES,
      /*pattern=*/base::FilePath::StringType(),
      base::FileEnumerator::FolderSearchPolicy::MATCH_ONLY,
      base::FileEnumerator::ErrorPolicy::STOP_ENUMERATION);
  for (base::FilePath entry = enumerator.Next(); !entry.empty();
       entry = enumerator.Next()) {
    const base::FileEnumerator::FileInfo info = enumerator.GetInfo();
    if (info.IsDirectory() || (info.find_data().dwFileAttributes &
                               FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
      continue;
    }
    file_names.push_back(entry.BaseName().value());
  }
  if (enumerator.GetError() != base::File::FILE_OK) {
    LOG(ERROR) << "Failed to enumerate directory " << long_dir.value() << ": "
               << enumerator.GetError();
    return std::nullopt;
  }
  return file_names;
}

// Returns whether `canonical_dir` currently has no direct child entries, or
// `std::nullopt` if enumeration fails.
std::optional<bool> IsDirectoryEmpty(const base::FilePath& canonical_dir) {
  const std::optional<base::FilePath> long_dir =
      ToExtendedLengthPath(canonical_dir);
  if (!long_dir.has_value()) {
    LOG(ERROR) << "Directory path cannot be converted to extended-length form: "
               << canonical_dir.value();
    return std::nullopt;
  }
  base::FileEnumerator enumerator(
      *long_dir, /*recursive=*/false,
      base::FileEnumerator::FILES | base::FileEnumerator::DIRECTORIES,
      /*pattern=*/base::FilePath::StringType(),
      base::FileEnumerator::FolderSearchPolicy::MATCH_ONLY,
      base::FileEnumerator::ErrorPolicy::STOP_ENUMERATION);
  const base::FilePath first = enumerator.Next();
  if (enumerator.GetError() != base::File::FILE_OK) {
    LOG(ERROR) << "Failed to enumerate directory " << canonical_dir.value()
               << ": " << enumerator.GetError();
    return std::nullopt;
  }
  return first.empty();
}

// Returns the path components of `child` below `parent`, or `std::nullopt` if
// `child` is not strictly below `parent` or has `.` or `..` components below
// it. Components are compared case-insensitively (unlike
// `base::FilePath::IsParent()`), so a `child` that spells `parent` with a
// different case is still recognized. Other spellings of the same directory
// (e.g. 8.3 short names) are not recognized, which fails closed.
std::optional<std::vector<base::FilePath::StringType>> GetComponentsBelow(
    const base::FilePath& parent,
    const base::FilePath& child) {
  const std::vector<base::FilePath::StringType> parent_components =
      parent.GetComponents();
  const std::vector<base::FilePath::StringType> child_components =
      child.GetComponents();
  if (parent_components.empty() ||
      parent_components.size() >= child_components.size()) {
    return std::nullopt;
  }
  for (size_t i = 0; i < parent_components.size(); ++i) {
    if (!base::FilePath::CompareEqualIgnoreCase(parent_components[i],
                                                child_components[i])) {
      return std::nullopt;
    }
  }
  std::vector<base::FilePath::StringType> relative_components;
  for (size_t i = parent_components.size(); i < child_components.size(); ++i) {
    if (child_components[i] == base::FilePath::kCurrentDirectory ||
        child_components[i] == base::FilePath::kParentDirectory) {
      return std::nullopt;
    }
    relative_components.push_back(child_components[i]);
  }
  return relative_components;
}

// Opens the directory at `path` with `kPinnedDirAccess` and without
// `FILE_SHARE_DELETE`, and verifies on that handle that it is a directory, is
// not a reparse point, and matches `expected_canonical`. If an unprivileged
// user pre-created `path` with a DACL denying Administrators,
// `OpenEntryNoFollow()` opens it with backup/restore privileges so it can be
// verified and hardened via the returned handle. Returns an invalid handle
// (after logging) on failure.
base::win::ScopedHandle OpenAndVerifyDirectory(
    const base::FilePath& path,
    const base::FilePath& expected_canonical) {
  base::expected<base::win::ScopedHandle, DWORD> opened = OpenEntryNoFollow(
      path, kPinnedDirAccess, kShareNoDelete, PrivilegedRetry::kBackupRestore);
  if (!opened.has_value()) {
    LOG(ERROR) << "Failed to open directory " << path.value() << ": "
               << logging::SystemErrorCodeToString(opened.error());
    return base::win::ScopedHandle();
  }
  base::win::ScopedHandle handle = std::move(opened).value();

  BY_HANDLE_FILE_INFORMATION info = {};
  if (!::GetFileInformationByHandle(handle.Get(), &info)) {
    PLOG(ERROR) << "GetFileInformationByHandle failed for " << path.value();
    return base::win::ScopedHandle();
  }
  if ((info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 ||
      (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0 ||
      !IsExpectedCanonicalPath(handle.Get(), expected_canonical)) {
    LOG(ERROR) << "Directory failed reparse/path verification: "
               << path.value();
    return base::win::ScopedHandle();
  }
  return handle;
}

bool HasExpectedCreatedDirectorySecurity(HANDLE handle,
                                         ACCESS_MASK allowed_non_admin_mask) {
  std::optional<SecurityDescriptorInspection> inspection =
      InspectFileSecurityDescriptor(
          handle, {.allowed_non_admin_mask = allowed_non_admin_mask});
  return inspection.has_value() && inspection->trusted_owner &&
         inspection->safe_dacl;
}

// Opens a sibling `<name>.new.<token>` or `<name>.old.<token>` directory
// without privileged retry and verifies that it is a non-reparse directory
// owned by `SY`/`BA` with a traverse-only non-admin DACL (matching
// `kHostConfigDirSddl`). Returns an invalid handle for any untrusted or
// unrelated directory (e.g. planted by a user in `%ProgramData%` on Chromium
// builds).
base::win::ScopedHandle OpenVerifiedSetupOwnedSiblingDir(
    const base::FilePath& canonical_sibling) {
  base::expected<base::win::ScopedHandle, DWORD> opened =
      OpenEntryNoFollow(canonical_sibling, kPinnedDirAccess, kShareNoDelete,
                        PrivilegedRetry::kDisabled);
  if (!opened.has_value()) {
    return base::win::ScopedHandle();
  }
  base::win::ScopedHandle handle = std::move(opened).value();

  BY_HANDLE_FILE_INFORMATION info = {};
  if (!::GetFileInformationByHandle(handle.Get(), &info)) {
    return base::win::ScopedHandle();
  }
  if ((info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 ||
      (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0 ||
      !IsExpectedCanonicalPath(handle.Get(), canonical_sibling)) {
    return base::win::ScopedHandle();
  }

  if (!HasExpectedCreatedDirectorySecurity(handle.Get(),
                                           kTraverseOnlyNonAdminMask)) {
    return base::win::ScopedHandle();
  }
  return handle;
}

// If `canonical_config_dir` does not currently exist, checks `canonical_parent`
// for a verified setup-owned `<name>.new.<token>` staging directory left behind
// by an interrupted swap, renames it back to `canonical_config_dir`, and
// returns its `BY_HANDLE_FILE_INFORMATION` so the caller can confirm identity
// and skip a redundant second replacement.
std::optional<BY_HANDLE_FILE_INFORMATION>
RecoverLeftoverStagingDirIfTargetMissing(
    const base::FilePath& canonical_parent,
    const base::FilePath& canonical_config_dir,
    std::wstring_view target_base_name) {
  const std::optional<base::FilePath> long_parent =
      ToExtendedLengthPath(canonical_parent);
  const std::optional<base::FilePath> long_target_dir =
      ToExtendedLengthPath(canonical_config_dir);
  if (!long_parent.has_value() || !long_target_dir.has_value()) {
    return std::nullopt;
  }

  if (::GetFileAttributesW(long_target_dir->value().c_str()) !=
          INVALID_FILE_ATTRIBUTES ||
      !IsNotFoundError(::GetLastError())) {
    return std::nullopt;
  }

  base::FileEnumerator enumerator(
      *long_parent, /*recursive=*/false, base::FileEnumerator::DIRECTORIES,
      /*pattern=*/base::FilePath::StringType(),
      base::FileEnumerator::FolderSearchPolicy::MATCH_ONLY,
      base::FileEnumerator::ErrorPolicy::IGNORE_ERRORS);
  for (base::FilePath entry = enumerator.Next(); !entry.empty();
       entry = enumerator.Next()) {
    const base::FilePath::StringType name = entry.BaseName().value();
    if (!IsLeftoverSiblingName(name, target_base_name, kStagingDirSuffix)) {
      continue;
    }
    const base::FilePath canonical_candidate = canonical_parent.Append(name);
    base::win::ScopedHandle candidate_handle =
        OpenVerifiedSetupOwnedSiblingDir(canonical_candidate);
    if (!candidate_handle.is_valid()) {
      continue;
    }
    BY_HANDLE_FILE_INFORMATION candidate_info = {};
    if (!::GetFileInformationByHandle(candidate_handle.Get(),
                                      &candidate_info)) {
      PLOG(WARNING) << "GetFileInformationByHandle failed for leftover "
                    << "staging directory " << canonical_candidate.value();
      continue;
    }
    const std::optional<size_t> retained = PurgeAndHardenConfigDirEntries(
        canonical_candidate, canonical_candidate,
        ConfigDirEntryRetention::kRetainVerified);
    if (!retained.has_value() || *retained == 0) {
      continue;
    }
    const std::optional<base::FilePath> long_candidate =
        ToExtendedLengthPath(canonical_candidate);
    if (!long_candidate.has_value()) {
      continue;
    }
    candidate_handle.Close();
    if (MoveFileWithSharingRetry(*long_candidate, *long_target_dir)) {
      LOG(WARNING) << "Recovered host configuration directory from leftover "
                   << "staging directory: " << canonical_candidate.value();
      return candidate_info;
    }
    PLOG(WARNING) << "Failed to recover leftover staging directory "
                  << canonical_candidate.value();
  }
  return std::nullopt;
}

// Salvages any verified configuration files missing from `canonical_config_dir`
// out of leftover setup-owned `<name>.new.<token>` directories and cleans up
// leftover `<name>.new.<token>` and `<name>.old.<token>` directories. Must be
// called only after `canonical_config_dir` is a freshly created, setup-owned,
// or already-recorded trusted directory and is pinned by `dir_handle`.
// Returns false if salvaging a missing configuration file fails.
bool CleanupAndSalvageLeftoverDirs(
    const base::FilePath& canonical_parent,
    const base::FilePath& canonical_config_dir,
    std::wstring_view target_base_name,
    const base::win::SecurityDescriptor& admin_only_sd) {
  const std::optional<base::FilePath> long_parent =
      ToExtendedLengthPath(canonical_parent);
  const std::optional<base::FilePath> long_target_dir =
      ToExtendedLengthPath(canonical_config_dir);
  if (!long_parent.has_value() || !long_target_dir.has_value()) {
    return true;
  }

  std::vector<base::FilePath::StringType> leftover_new_names;
  std::vector<base::FilePath::StringType> leftover_old_names;
  {
    base::FileEnumerator enumerator(
        *long_parent, /*recursive=*/false, base::FileEnumerator::DIRECTORIES,
        /*pattern=*/base::FilePath::StringType(),
        base::FileEnumerator::FolderSearchPolicy::MATCH_ONLY,
        base::FileEnumerator::ErrorPolicy::IGNORE_ERRORS);
    for (base::FilePath entry = enumerator.Next(); !entry.empty();
         entry = enumerator.Next()) {
      const base::FilePath::StringType name = entry.BaseName().value();
      if (IsLeftoverSiblingName(name, target_base_name, kStagingDirSuffix)) {
        leftover_new_names.push_back(name);
      } else if (IsLeftoverSiblingName(name, target_base_name, kOldDirSuffix)) {
        leftover_old_names.push_back(name);
      }
    }
  }

  for (const auto& name : leftover_new_names) {
    const base::FilePath canonical_candidate = canonical_parent.Append(name);
    base::win::ScopedHandle candidate_handle =
        OpenVerifiedSetupOwnedSiblingDir(canonical_candidate);
    if (!candidate_handle.is_valid()) {
      continue;
    }
    const std::optional<size_t> candidate_retained =
        PurgeAndHardenConfigDirEntries(
            canonical_candidate, canonical_candidate,
            ConfigDirEntryRetention::kRetainVerified);
    if (!candidate_retained.has_value()) {
      LOG(ERROR) << "Failed to verify leftover staging directory: "
                 << canonical_candidate.value();
      return false;
    }
    const std::optional<base::FilePath> long_candidate =
        ToExtendedLengthPath(canonical_candidate);
    if (!long_candidate.has_value()) {
      continue;
    }

    if (*candidate_retained > 0) {
      std::optional<std::vector<base::FilePath::StringType>> salvage_files =
          EnumerateRegularFileNames(*long_candidate);
      if (!salvage_files.has_value()) {
        return false;
      }

      for (const auto& file_name : *salvage_files) {
        const base::FilePath dst = long_target_dir->Append(file_name);
        if (::GetFileAttributesW(dst.value().c_str()) !=
                INVALID_FILE_ATTRIBUTES ||
            !IsNotFoundError(::GetLastError())) {
          continue;
        }
        const base::FilePath src = long_candidate->Append(file_name);
        if (!MoveFileWithSharingRetry(src, dst)) {
          PLOG(ERROR) << "Failed to salvage configuration file " << src.value()
                      << " to " << dst.value();
          return false;
        }
      }
    }

    candidate_handle.Close();
    if (!DeleteUntrustedEntrySafely(canonical_candidate, canonical_candidate,
                                    admin_only_sd)) {
      LOG(WARNING) << "Failed to remove leftover staging directory: "
                   << canonical_candidate.value();
    }
  }

  for (const auto& name : leftover_old_names) {
    const base::FilePath canonical_candidate = canonical_parent.Append(name);
    base::win::ScopedHandle candidate_handle =
        OpenVerifiedSetupOwnedSiblingDir(canonical_candidate);
    if (!candidate_handle.is_valid()) {
      continue;
    }
    candidate_handle.Close();
    if (!DeleteUntrustedEntrySafely(canonical_candidate, canonical_candidate,
                                    admin_only_sd)) {
      LOG(WARNING) << "Failed to remove leftover old configuration directory: "
                   << canonical_candidate.value();
    }
  }

  return true;
}

bool InspectAndHardenIntermediateDirectory(
    HANDLE ancestor_handle,
    const base::FilePath& cur_path,
    const base::win::SecurityDescriptor& intermediate_dir_sd) {
  std::optional<SecurityDescriptorInspection> inspection =
      InspectFileSecurityDescriptor(
          ancestor_handle,
          {.allow_trusted_installer = true,
           .allow_inherit_only_creator_owner = true,
           .allowed_non_admin_mask = kAllowedAncestorNonAdminMask});
  if (!inspection.has_value()) {
    return false;
  }
  if (!inspection->trusted_owner || !inspection->safe_dacl) {
    LOG(WARNING) << "Hardening untrusted or permissive ancestor directory: "
                 << cur_path.value();
    if (!WriteNonPropagatingSecurityDescriptor(ancestor_handle,
                                               intermediate_dir_sd)) {
      LOG(ERROR) << "Failed to set security descriptor on " << cur_path.value();
      return false;
    }
  }
  return true;
}

// Replaces an empty pre-existing intermediate directory with a newly created
// directory so stale metadata handles (`WRITE_DAC` / `WRITE_OWNER` /
// `FILE_WRITE_ATTRIBUTES`) opened before hardening refer to the unlinked
// directory. If the directory is non-empty (either already or because another
// product created a child concurrently), keeps the hardened directory in place
// and returns a valid pin handle. Returns an invalid handle on error.
base::win::ScopedHandle TryReplaceEmptyIntermediateDirectory(
    const base::FilePath& cur_path,
    const base::FilePath& canonical_cur,
    const base::win::SecurityDescriptor& intermediate_dir_sd,
    SECURITY_ATTRIBUTES* intermediate_dir_sa,
    base::win::ScopedHandle opened_ancestor) {
  const std::optional<bool> is_empty = IsDirectoryEmpty(canonical_cur);
  if (!is_empty.has_value()) {
    return base::win::ScopedHandle();
  }
  if (!*is_empty) {
    return opened_ancestor;
  }

  BY_HANDLE_FILE_INFORMATION old_info = {};
  if (!::GetFileInformationByHandle(opened_ancestor.Get(), &old_info)) {
    PLOG(ERROR) << "GetFileInformationByHandle failed for " << cur_path.value();
    return base::win::ScopedHandle();
  }
  opened_ancestor.Close();

  constexpr DWORD kEmptyDirDeleteAccess = DELETE | FILE_READ_ATTRIBUTES |
                                          FILE_WRITE_ATTRIBUTES |
                                          FILE_LIST_DIRECTORY;
  base::expected<base::win::ScopedHandle, DWORD> opened =
      OpenEntryNoFollow(cur_path, kEmptyDirDeleteAccess, FILE_SHARE_READ,
                        PrivilegedRetry::kBackupRestore);
  if (!opened.has_value()) {
    LOG(ERROR) << "Failed to open empty intermediate directory for "
               << "replacement: " << cur_path.value() << ": "
               << logging::SystemErrorCodeToString(opened.error());
    return base::win::ScopedHandle();
  }
  base::win::ScopedHandle delete_handle = std::move(opened).value();

  BY_HANDLE_FILE_INFORMATION delete_info = {};
  if (!::GetFileInformationByHandle(delete_handle.Get(), &delete_info)) {
    PLOG(ERROR) << "GetFileInformationByHandle failed for " << cur_path.value();
    return base::win::ScopedHandle();
  }
  if ((delete_info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 ||
      (delete_info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0 ||
      !SameFileObject(delete_info, old_info) ||
      !IsExpectedCanonicalPath(delete_handle.Get(), canonical_cur)) {
    LOG(ERROR) << "Empty intermediate directory changed before replacement: "
               << cur_path.value();
    return base::win::ScopedHandle();
  }

  switch (UnlinkEmptyDirectory(delete_handle.Get(),
                               delete_info.dwFileAttributes, cur_path)) {
    case EmptyDirectoryUnlinkResult::kFailed:
      return base::win::ScopedHandle();
    case EmptyDirectoryUnlinkResult::kNotEmpty: {
      // Another product created a child in the race window; re-pin the
      // directory and verify it is still the original directory object with a
      // safe owner and DACL (re-hardening if weakened via a stale metadata
      // handle during the race).
      delete_handle.Close();
      base::win::ScopedHandle repinned =
          OpenAndVerifyDirectory(cur_path, canonical_cur);
      if (!repinned.is_valid()) {
        return base::win::ScopedHandle();
      }
      BY_HANDLE_FILE_INFORMATION repinned_info = {};
      if (!::GetFileInformationByHandle(repinned.Get(), &repinned_info)) {
        PLOG(ERROR) << "GetFileInformationByHandle failed for "
                    << cur_path.value();
        return base::win::ScopedHandle();
      }
      if (!SameFileObject(repinned_info, old_info)) {
        LOG(ERROR) << "Intermediate directory object changed during "
                   << "replacement: " << cur_path.value();
        return base::win::ScopedHandle();
      }
      if (!InspectAndHardenIntermediateDirectory(repinned.Get(), cur_path,
                                                 intermediate_dir_sd)) {
        return base::win::ScopedHandle();
      }
      return repinned;
    }
    case EmptyDirectoryUnlinkResult::kUnlinked:
      break;
  }

  LOG(WARNING) << "Replacing empty pre-existing intermediate directory: "
               << cur_path.value();
  delete_handle.Close();

  // Fails closed with `ERROR_ALREADY_EXISTS` if another process created the
  // directory in the meantime.
  if (!CreateDirectoryForConfigDir(cur_path, intermediate_dir_sa)) {
    PLOG(ERROR) << "Failed to recreate intermediate directory: "
                << cur_path.value();
    return base::win::ScopedHandle();
  }
  base::win::ScopedHandle recreated =
      OpenAndVerifyDirectory(cur_path, canonical_cur);
  if (!recreated.is_valid()) {
    return base::win::ScopedHandle();
  }
  if (!HasExpectedCreatedDirectorySecurity(recreated.Get(),
                                           kReadOnlyNonAdminMask)) {
    LOG(ERROR) << "Recreated intermediate directory failed ownership or DACL "
               << "verification: " << cur_path.value();
    return base::win::ScopedHandle();
  }
  return recreated;
}

// Replaces an unrecorded or weakened pre-existing `target_dir` with a freshly
// created directory object so stale handles opened before hardening (including
// `FILE_WRITE_ATTRIBUTES`, `WRITE_DAC`, and `WRITE_OWNER` handles, which are
// neither blocked by share-mode checks nor revoked by DACL rewrites) refer to
// the deleted directory.
//
// When `retained_entries == 0`, deletes and recreates `target_dir` directly.
// When `retained_entries > 0`, creates a fresh sibling staging directory with
// `config_dir_sa`, moves the retained files into it, re-verifies them via
// `PurgeAndHardenConfigDirEntries()` inside the handle-free staging directory,
// renames the old `target_dir` aside (`<name>.old.<token>`), renames the
// staging directory into place, and deletes the old directory. Callers must
// pass `retained_entries > 0` only when `target_dir` already had a trusted
// owner and safe DACL before hardening. If a step fails after files have been
// moved to staging, verifies `target_dir` is still the original non-reparse
// directory before rolling the files back; otherwise leaves the setup-owned
// staging directory intact for recovery on the next run.
//
// `out_expected_info` is always reset on entry. When replacement succeeds on
// the staged-replacement path (`retained_entries > 0`), it is populated with
// the verified staging directory's `BY_HANDLE_FILE_INFORMATION`; otherwise it
// remains `std::nullopt`.
bool ReplacePreExistingConfigDirectory(
    const base::FilePath& target_dir,
    const base::FilePath& canonical_parent,
    const base::FilePath& canonical_config_dir,
    const BY_HANDLE_FILE_INFORMATION& original_target_info,
    size_t retained_entries,
    SECURITY_ATTRIBUTES* config_dir_sa,
    const base::win::SecurityDescriptor& admin_only_sd,
    base::win::ScopedHandle* dir_handle,
    std::optional<BY_HANDLE_FILE_INFORMATION>& out_expected_info) {
  out_expected_info.reset();
  if (retained_entries == 0) {
    LOG(WARNING) << "Replacing empty pre-existing configuration directory: "
                 << target_dir.value();
    dir_handle->Close();
    if (!DeleteUntrustedEntrySafely(target_dir, canonical_config_dir,
                                    admin_only_sd)) {
      return false;
    }
    // Fails closed with `ERROR_ALREADY_EXISTS` if the directory was created
    // again in the meantime.
    if (!CreateDirectoryForConfigDir(target_dir, config_dir_sa)) {
      PLOG(ERROR) << "Failed to recreate configuration directory: "
                  << target_dir.value();
      return false;
    }
    return true;
  }

  const std::optional<base::FilePath> long_target_dir =
      ToExtendedLengthPath(canonical_config_dir);
  if (!long_target_dir.has_value()) {
    LOG(ERROR) << "Configuration directory path cannot be converted to "
               << "extended-length form: " << canonical_config_dir.value();
    return false;
  }

  // Create a fresh sibling staging directory directly with `config_dir_sa` so
  // no unprivileged process can hold any pre-existing handle to it. Using
  // `canonical_parent` avoids re-traversing any `%ProgramData%` junction.
  base::FilePath staging_dir;
  std::optional<base::FilePath> long_staging_dir;
  bool created_staging = false;
  for (int attempt = 0; attempt < 5; ++attempt) {
    const std::wstring staging_name =
        target_dir.BaseName().value() + kStagingDirSuffix +
        base::ASCIIToWide(base::UnguessableToken::Create().ToString());
    staging_dir = canonical_parent.Append(staging_name);
    long_staging_dir = ToExtendedLengthPath(staging_dir);
    if (!long_staging_dir.has_value()) {
      LOG(ERROR) << "Staging directory path cannot be converted to "
                 << "extended-length form: " << staging_dir.value();
      return false;
    }
    if (CreateDirectoryForConfigDir(*long_staging_dir, config_dir_sa)) {
      created_staging = true;
      break;
    }
    if (::GetLastError() != ERROR_ALREADY_EXISTS) {
      PLOG(ERROR) << "Failed to create staging configuration directory: "
                  << staging_dir.value();
      return false;
    }
  }
  if (!created_staging) {
    LOG(ERROR) << "Failed to allocate a unique staging configuration directory";
    return false;
  }

  base::win::ScopedHandle staging_handle =
      OpenAndVerifyDirectory(staging_dir, staging_dir);
  if (!staging_handle.is_valid()) {
    return false;
  }
  if (!HasExpectedCreatedDirectorySecurity(staging_handle.Get(),
                                           kTraverseOnlyNonAdminMask)) {
    LOG(ERROR) << "Staging configuration directory failed ownership or DACL "
               << "verification: " << staging_dir.value();
    return false;
  }
  BY_HANDLE_FILE_INFORMATION staging_info = {};
  if (!::GetFileInformationByHandle(staging_handle.Get(), &staging_info)) {
    PLOG(ERROR) << "GetFileInformationByHandle failed for "
                << staging_dir.value();
    staging_handle.Close();
    ::RemoveDirectoryW(long_staging_dir->value().c_str());
    return false;
  }

  // Leave any subdirectory or reparse point (e.g. planted via a stale
  // `WRITE_DAC` handle on old `target_dir` after the initial purge) behind
  // for `DeleteUntrustedEntrySafely()` to remove.
  std::optional<std::vector<base::FilePath::StringType>> file_names =
      EnumerateRegularFileNames(*long_target_dir);
  if (!file_names.has_value()) {
    staging_handle.Close();
    ::RemoveDirectoryW(long_staging_dir->value().c_str());
    return false;
  }

  std::vector<base::FilePath::StringType> moved_names;
  moved_names.reserve(file_names->size());
  auto rollback_staging = [&]() {
    if (moved_names.empty()) {
      staging_handle.Close();
      ::RemoveDirectoryW(long_staging_dir->value().c_str());
      return;
    }

    // Defense in depth: verify `target_dir` is still the original non-reparse
    // directory before restoring files. If verification fails, leave
    // `staging_dir` intact for recovery rather than moving config files through
    // an unexpected path.
    constexpr DWORD kRestoreDirAccess =
        FILE_READ_ATTRIBUTES | FILE_LIST_DIRECTORY;
    base::expected<base::win::ScopedHandle, DWORD> opened_restore_dir =
        OpenEntryNoFollow(canonical_config_dir, kRestoreDirAccess,
                          kShareNoDelete, PrivilegedRetry::kBackupRestore);
    BY_HANDLE_FILE_INFORMATION restore_dir_info = {};
    if (!opened_restore_dir.has_value() ||
        !::GetFileInformationByHandle(opened_restore_dir->Get(),
                                      &restore_dir_info) ||
        (restore_dir_info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) !=
            0 ||
        (restore_dir_info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0 ||
        !SameFileObject(restore_dir_info, original_target_info) ||
        !IsExpectedCanonicalPath(opened_restore_dir->Get(),
                                 canonical_config_dir)) {
      LOG(ERROR) << "Refusing to restore staged configuration files into "
                 << "unverified or modified directory " << target_dir.value()
                 << "; leaving staging directory intact for recovery: "
                 << staging_dir.value();
      staging_handle.Close();
      return;
    }
    base::win::ScopedHandle restore_dir_handle =
        std::move(opened_restore_dir).value();

    bool all_restored = true;
    for (const auto& name : std::views::reverse(moved_names)) {
      BY_HANDLE_FILE_INFORMATION current_info = {};
      if (!::GetFileInformationByHandle(restore_dir_handle.Get(),
                                        &current_info) ||
          (current_info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        LOG(ERROR) << "Target directory became a reparse point during "
                   << "rollback: " << target_dir.value();
        all_restored = false;
        break;
      }
      const base::FilePath src = long_staging_dir->Append(name);
      const base::FilePath dst = long_target_dir->Append(name);
      if (!MoveFileWithSharingRetry(src, dst)) {
        const DWORD err = ::GetLastError();
        if (err != ERROR_FILE_NOT_FOUND) {
          LOG(ERROR) << "Failed to restore configuration file " << src.value()
                     << " to " << dst.value() << ": "
                     << logging::SystemErrorCodeToString(err);
          all_restored = false;
        }
      }
    }
    restore_dir_handle.Close();
    staging_handle.Close();
    if (all_restored) {
      ::RemoveDirectoryW(long_staging_dir->value().c_str());
    } else {
      LOG(ERROR) << "Leaving staging directory intact to preserve unrestored "
                 << "configuration files: " << staging_dir.value();
    }
  };

  for (const auto& name : *file_names) {
    const base::FilePath src = long_target_dir->Append(name);
    const base::FilePath dst = long_staging_dir->Append(name);
    // Same-volume `MoveFileExW` preserves each file's MFT record and security
    // descriptor (including unprotected DACLs) without copying contents.
    if (!MoveFileWithSharingRetry(src, dst)) {
      PLOG(ERROR) << "Failed to move retained configuration file "
                  << src.value() << " to " << dst.value();
      rollback_staging();
      return false;
    }
    moved_names.push_back(name);
  }

  // Re-verify moved files inside the freshly created `staging_dir` (which no
  // unprivileged process can hold a stale `WRITE_DAC` handle to), closing any
  // TOCTOU window where a stale handle on old `target_dir` planted an untrusted
  // file or hard link between the initial purge and the move loop.
  if (!PurgeAndHardenConfigDirEntries(staging_dir, staging_dir,
                                      ConfigDirEntryRetention::kRetainVerified)
           .has_value()) {
    rollback_staging();
    return false;
  }

  // Pick a unique sibling path to rename `target_dir` aside before moving
  // `staging_dir` into place, so the old directory stays intact and reversible
  // if the final rename fails.
  base::FilePath old_dir;
  std::optional<base::FilePath> long_old_dir;
  bool found_old_slot = false;
  for (int attempt = 0; attempt < 5; ++attempt) {
    const std::wstring old_name =
        target_dir.BaseName().value() + kOldDirSuffix +
        base::ASCIIToWide(base::UnguessableToken::Create().ToString());
    old_dir = canonical_parent.Append(old_name);
    long_old_dir = ToExtendedLengthPath(old_dir);
    if (!long_old_dir.has_value()) {
      LOG(ERROR) << "Old directory path cannot be converted to extended-length "
                 << "form: " << old_dir.value();
      rollback_staging();
      return false;
    }
    if (::GetFileAttributesW(long_old_dir->value().c_str()) ==
            INVALID_FILE_ATTRIBUTES &&
        ::GetLastError() == ERROR_FILE_NOT_FOUND) {
      found_old_slot = true;
      break;
    }
  }
  if (!found_old_slot) {
    LOG(ERROR) << "Failed to allocate a unique rename-aside path for "
               << target_dir.value();
    rollback_staging();
    return false;
  }

  LOG(WARNING) << "Replacing pre-existing configuration directory: "
               << target_dir.value();
  dir_handle->Close();
  if (!MoveFileWithSharingRetry(*long_target_dir, *long_old_dir)) {
    PLOG(ERROR) << "Failed to rename pre-existing configuration directory "
                << target_dir.value() << " aside to " << old_dir.value();
    rollback_staging();
    return false;
  }

  staging_handle.Close();
  if (!MoveFileWithSharingRetry(*long_staging_dir, *long_target_dir)) {
    PLOG(ERROR) << "Failed to rename staging directory " << staging_dir.value()
                << " into place at " << target_dir.value();
    if (MoveFileWithSharingRetry(*long_old_dir, *long_target_dir)) {
      rollback_staging();
    } else {
      PLOG(ERROR) << "Failed to restore old configuration directory "
                  << old_dir.value() << " back to " << target_dir.value()
                  << "; leaving staging directory intact for recovery: "
                  << staging_dir.value();
      DeleteUntrustedEntrySafely(old_dir, old_dir, admin_only_sd);
    }
    return false;
  }

  out_expected_info = staging_info;

  // `staging_dir` is now live at `target_dir`. Best-effort delete `old_dir`: if
  // deletion fails (for example on a filesystem without POSIX delete while a
  // running host's `FilePathWatcher` still holds a handle to `old_dir`),
  // schedule removal on reboot and let the next `SecureConfigDirectory()` run
  // clean it up.
  if (!DeleteUntrustedEntrySafely(old_dir, old_dir, admin_only_sd)) {
    LOG(WARNING) << "Failed to delete renamed-aside configuration directory "
                 << old_dir.value() << "; scheduling delete on reboot";
    ScheduleConfigDirDeleteOnReboot(old_dir);
  }
  return true;
}

}  // namespace

void SetConfigDirMoveFileExCallbackForTesting(
    ConfigDirMoveFileExCallback callback) {
  auto& state = GetMoveFileExCallbackState();
  base::AutoLock lock(state.lock);
  state.callback =
      callback.is_null() ? DefaultMoveFileExCallback() : std::move(callback);
}

void SetConfigDirAfterCreateDirectoryCallbackForTesting(
    ConfigDirAfterCreateDirectoryCallback callback) {
  auto& state = GetAfterCreateDirectoryCallbackState();
  base::AutoLock lock(state.lock);
  state.callback = std::move(callback);
}

bool SecureConfigDirectory(const base::FilePath& config_dir,
                           std::vector<base::FilePath>* out_created_dirs,
                           UnrecordedConfigDirPolicy unrecorded_policy) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);

  if (out_created_dirs) {
    out_created_dirs->clear();
  }

  const base::FilePath target_dir =
      config_dir.NormalizePathSeparators().StripTrailingSeparators();
  if (target_dir.empty()) {
    LOG(ERROR) << "Configuration directory path is empty";
    return false;
  }

  std::optional<base::win::SecurityDescriptor> config_dir_sd =
      base::win::SecurityDescriptor::FromSddl(kHostConfigDirSddl);
  std::optional<base::win::SecurityDescriptor> intermediate_dir_sd =
      base::win::SecurityDescriptor::FromSddl(kHostConfigIntermediateDirSddl);
  std::optional<base::win::SecurityDescriptor> admin_only_sd =
      base::win::SecurityDescriptor::FromSddl(kAdminOnlyProtectedSddl);
  if (!config_dir_sd.has_value() || !intermediate_dir_sd.has_value() ||
      !admin_only_sd.has_value()) {
    PLOG(ERROR) << "Failed to convert security descriptor strings";
    return false;
  }
  std::optional<base::win::SecurityDescriptor::SelfRelative>
      config_dir_sd_self_relative = config_dir_sd->ToSelfRelative();
  std::optional<base::win::SecurityDescriptor::SelfRelative>
      intermediate_dir_sd_self_relative = intermediate_dir_sd->ToSelfRelative();
  if (!config_dir_sd_self_relative.has_value() ||
      !intermediate_dir_sd_self_relative.has_value()) {
    PLOG(ERROR) << "Failed to build self-relative security descriptors";
    return false;
  }

  SECURITY_ATTRIBUTES config_dir_sa = {
      sizeof(config_dir_sa), config_dir_sd_self_relative->get(), FALSE};
  SECURITY_ATTRIBUTES intermediate_dir_sa = {
      sizeof(intermediate_dir_sa), intermediate_dir_sd_self_relative->get(),
      FALSE};

  // The trusted root is always `%ProgramData%` (`DIR_COMMON_APP_DATA`), and
  // `target_dir` must be below it. If it is not (or `%ProgramData%` cannot be
  // resolved), fail closed rather than falling back to another root, which
  // would leave the directories between `%ProgramData%` and `target_dir`
  // unverified. Tests redirect `DIR_COMMON_APP_DATA` to a temporary directory.
  base::FilePath trusted_root;
  if (!base::PathService::Get(base::DIR_COMMON_APP_DATA, &trusted_root) ||
      trusted_root.empty()) {
    LOG(ERROR) << "Failed to resolve DIR_COMMON_APP_DATA";
    return false;
  }
  trusted_root =
      trusted_root.NormalizePathSeparators().StripTrailingSeparators();
  const std::optional<std::vector<base::FilePath::StringType>> components =
      GetComponentsBelow(trusted_root, target_dir);
  if (!components.has_value()) {
    LOG(ERROR) << "Configuration directory " << target_dir.value()
               << " is not below " << trusted_root.value();
    return false;
  }

  // Opening `trusted_root` WITHOUT `FILE_FLAG_OPEN_REPARSE_POINT` deliberately
  // allows legitimate system-level `%ProgramData%` junctions/symlinks and
  // folder-mounted volumes, while every path component strictly below
  // `trusted_root` is opened WITH `FILE_FLAG_OPEN_REPARSE_POINT` and verified
  // against `canonical_root`.
  base::win::ScopedHandle root_handle(::CreateFileW(
      trusted_root.value().c_str(), FILE_READ_ATTRIBUTES, kShareAll, nullptr,
      OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
  if (!root_handle.is_valid()) {
    PLOG(ERROR) << "Failed to open root directory: " << trusted_root.value();
    return false;
  }
  std::optional<base::FilePath> canonical_root =
      GetCanonicalPath(root_handle.Get());
  if (!canonical_root.has_value()) {
    return false;
  }
  root_handle.Close();

  std::vector<base::FilePath> created_dirs;
  std::vector<base::win::ScopedHandle> pinned_handles;
  base::win::ScopedHandle dir_handle;
  auto cleanup_on_failure = [&created_dirs, &pinned_handles, &dir_handle]() {
    // Close the pinning handles first: they do not share delete access, so the
    // directories cannot be removed while they are open.
    dir_handle.Close();
    pinned_handles.clear();
    for (const auto& dir : std::views::reverse(created_dirs)) {
      ::RemoveDirectoryW(dir.value().c_str());
    }
  };

  base::FilePath cur_path = trusted_root;
  base::FilePath canonical_cur = *canonical_root;

  // Create (if missing), pin, and validate/harden any intermediate directories
  // strictly between `trusted_root` and `target_dir` (such as
  // `%ProgramData%\Google`). If an unprivileged user pre-created the vendor
  // directory, `CREATOR OWNER` granted them `FILE_DELETE_CHILD`, which would
  // otherwise let them rename the hardened leaf directory away after setup
  // exits. Empty pre-existing intermediates are replaced with fresh directory
  // objects so stale `WRITE_DAC` / `WRITE_OWNER` handles are invalidated;
  // non-empty shared intermediates are hardened in place.
  for (size_t i = 0; i + 1 < components->size(); ++i) {
    cur_path = cur_path.Append((*components)[i]);
    canonical_cur = canonical_cur.Append((*components)[i]);

    bool created_ancestor = false;
    if (CreateDirectoryForConfigDir(cur_path, &intermediate_dir_sa)) {
      created_ancestor = true;
    } else if (::GetLastError() != ERROR_ALREADY_EXISTS) {
      PLOG(ERROR) << "Failed to create intermediate directory: "
                  << cur_path.value();
      cleanup_on_failure();
      return false;
    }

    // The directory is opened once: it is verified, inspected, and (if needed)
    // hardened through the same handle, which then keeps it pinned. Push it
    // into `pinned_handles` right away so `cleanup_on_failure()` closes it
    // before `RemoveDirectoryW()` if a later step fails.
    base::win::ScopedHandle opened_ancestor =
        OpenAndVerifyDirectory(cur_path, canonical_cur);
    if (!opened_ancestor.is_valid()) {
      cleanup_on_failure();
      return false;
    }
    pinned_handles.push_back(std::move(opened_ancestor));
    HANDLE ancestor_handle = pinned_handles.back().Get();

    if (created_ancestor) {
      // A newly created intermediate directory already has
      // `intermediate_dir_sa`; fail closed instead of hardening in place if a
      // concurrent swap replaced it with an untrusted or permissive directory.
      if (!HasExpectedCreatedDirectorySecurity(ancestor_handle,
                                               kReadOnlyNonAdminMask)) {
        LOG(ERROR) << "Newly created intermediate directory failed ownership "
                   << "or DACL verification: " << cur_path.value();
        cleanup_on_failure();
        return false;
      }
      created_dirs.push_back(cur_path);
    } else {
      if (!InspectAndHardenIntermediateDirectory(ancestor_handle, cur_path,
                                                 *intermediate_dir_sd)) {
        cleanup_on_failure();
        return false;
      }
      base::win::ScopedHandle replaced_ancestor =
          TryReplaceEmptyIntermediateDirectory(
              cur_path, canonical_cur, *intermediate_dir_sd,
              &intermediate_dir_sa, std::move(pinned_handles.back()));
      if (!replaced_ancestor.is_valid()) {
        cleanup_on_failure();
        return false;
      }
      pinned_handles.back() = std::move(replaced_ancestor);
    }
  }

  // Create `target_dir` directly with `config_dir_sa` if it does not yet exist
  // (after first recovering any verified setup-owned staging directory left
  // behind if a prior swap was interrupted).
  const base::FilePath canonical_config_dir =
      canonical_cur.Append(components->back());
  const std::optional<BY_HANDLE_FILE_INFORMATION> recovered_dir_info =
      RecoverLeftoverStagingDirIfTargetMissing(
          canonical_cur, canonical_config_dir, components->back());

  bool created_target_dir = false;
  if (CreateDirectoryForConfigDir(target_dir, &config_dir_sa)) {
    created_target_dir = true;
  } else if (::GetLastError() != ERROR_ALREADY_EXISTS) {
    PLOG(ERROR) << "Failed to create configuration directory: "
                << target_dir.value();
    cleanup_on_failure();
    return false;
  }

  dir_handle = OpenAndVerifyDirectory(target_dir, canonical_config_dir);
  if (!dir_handle.is_valid()) {
    cleanup_on_failure();
    return false;
  }

  BY_HANDLE_FILE_INFORMATION target_info = {};
  if (!::GetFileInformationByHandle(dir_handle.Get(), &target_info)) {
    PLOG(ERROR) << "GetFileInformationByHandle failed for "
                << target_dir.value();
    cleanup_on_failure();
    return false;
  }

  // Verify a newly created `target_dir` still carries the trusted owner and
  // traverse-only DACL from `config_dir_sa` before writing an SD or recording
  // its file ID, so a concurrent swap under an intermediate directory cannot
  // trick setup into hardening an attacker-retained directory in place. For a
  // pre-existing `target_dir`, inspect it before overwriting its SD to
  // determine whether it is either the setup-owned staging directory just
  // recovered above, or already the setup-owned directory recorded in HKLM
  // without weakened permissions.
  bool is_recovered_trusted_dir = false;
  bool is_recorded_trusted_dir = false;
  bool target_had_safe_owner_and_dacl = false;
  if (created_target_dir) {
    if (!HasExpectedCreatedDirectorySecurity(dir_handle.Get(),
                                             kTraverseOnlyNonAdminMask)) {
      LOG(ERROR) << "Newly created configuration directory failed ownership or "
                 << "DACL verification: " << target_dir.value();
      cleanup_on_failure();
      return false;
    }
    created_dirs.push_back(target_dir);
  } else {
    if (recovered_dir_info.has_value() &&
        SameFileObject(target_info, *recovered_dir_info)) {
      is_recovered_trusted_dir = HasExpectedCreatedDirectorySecurity(
          dir_handle.Get(), kTraverseOnlyNonAdminMask);
    }
    if (!is_recovered_trusted_dir) {
      std::optional<SecurityDescriptorInspection> inspection =
          InspectFileSecurityDescriptor(
              dir_handle.Get(),
              {.allowed_non_admin_mask = kReadOnlyNonAdminMask});
      if (!inspection.has_value()) {
        LOG(ERROR) << "Failed to inspect security descriptor on "
                   << target_dir.value();
        cleanup_on_failure();
        return false;
      }
      target_had_safe_owner_and_dacl =
          inspection->trusted_owner && inspection->safe_dacl;
      is_recorded_trusted_dir = target_had_safe_owner_and_dacl &&
                                MatchesRecordedConfigDirId(target_info);
    }
  }

  // Applies `kHostConfigDirSddl` directly to `dir_handle` without recursively
  // propagating ACEs across existing (potentially attacker-controlled)
  // subdirectories or unprotected config files.
  if (!WriteNonPropagatingSecurityDescriptor(dir_handle.Get(),
                                             *config_dir_sd)) {
    LOG(ERROR) << "Failed to set security descriptor on " << target_dir.value();
    cleanup_on_failure();
    return false;
  }

  // `dir_handle` and the ancestor handles were opened with
  // `kPinnedDirAccess` and without `FILE_SHARE_DELETE`: no other handle with
  // delete access to these directories existed when they were opened, and none
  // can be opened until this function returns, so the directories cannot be
  // renamed or deleted in the meantime. With `target_dir`'s DACL locked down,
  // purge untrusted or reparse entries and tighten read-permissive DACLs on
  // existing admin/system entries (already done when `target_dir` was just
  // recovered from a verified setup-owned staging directory).
  // Owner and DACL on a child file do not prove provenance on NTFS (a standard
  // user with `WRITE_DAC` on a `BA`/`SY`-owned file can rename it in and strip
  // their own ACE). Only retain verified entries when `target_dir` itself was
  // freshly created, is already recorded in HKLM with a safe owner/DACL, or is
  // an unrecorded directory with a safe owner/DACL under
  // `UnrecordedConfigDirPolicy::kRetainVerifiedIfSafe`. Any directory with an
  // untrusted owner or weakened/permissive DACL discards all entries.
  size_t retained_entries = 0;
  if (!is_recovered_trusted_dir) {
    const bool retain_entries =
        created_target_dir || is_recorded_trusted_dir ||
        (target_had_safe_owner_and_dacl &&
         unrecorded_policy == UnrecordedConfigDirPolicy::kRetainVerifiedIfSafe);
    const ConfigDirEntryRetention entry_retention =
        retain_entries ? ConfigDirEntryRetention::kRetainVerified
                       : ConfigDirEntryRetention::kDiscardAll;
    std::optional<size_t> purged_retained = PurgeAndHardenConfigDirEntries(
        target_dir, canonical_config_dir, entry_retention);
    if (!purged_retained.has_value()) {
      cleanup_on_failure();
      return false;
    }
    retained_entries = *purged_retained;
  }

  BY_HANDLE_FILE_INFORMATION final_info = target_info;
  bool should_record_id = created_target_dir || is_recovered_trusted_dir;
  if (!created_target_dir && !is_recovered_trusted_dir &&
      !is_recorded_trusted_dir) {
    CHECK(retained_entries == 0 || target_had_safe_owner_and_dacl);
    std::optional<BY_HANDLE_FILE_INFORMATION> expected_replaced_info;
    if (!ReplacePreExistingConfigDirectory(
            target_dir, canonical_cur, canonical_config_dir, target_info,
            retained_entries, &config_dir_sa, *admin_only_sd, &dir_handle,
            expected_replaced_info)) {
      cleanup_on_failure();
      return false;
    }
    dir_handle = OpenAndVerifyDirectory(target_dir, canonical_config_dir);
    if (!dir_handle.is_valid() ||
        !::GetFileInformationByHandle(dir_handle.Get(), &final_info)) {
      cleanup_on_failure();
      return false;
    }
    if (!HasExpectedCreatedDirectorySecurity(dir_handle.Get(),
                                             kTraverseOnlyNonAdminMask) ||
        (expected_replaced_info.has_value() &&
         !SameFileObject(final_info, *expected_replaced_info))) {
      LOG(ERROR) << "Replaced configuration directory failed security or "
                 << "identity verification: " << target_dir.value();
      cleanup_on_failure();
      return false;
    }
    should_record_id = true;
  }

  // Salvage any remaining verified files from leftover `.new.<token>` staging
  // directories and clean up leftover `.new.<token>` / `.old.<token>` sibling
  // directories only after `target_dir` is a handle-free, pinned directory, so
  // salvaged files are never moved into an unreplaced directory that could
  // still have stale attacker handles.
  if (!CleanupAndSalvageLeftoverDirs(canonical_cur, canonical_config_dir,
                                     components->back(), *admin_only_sd)) {
    cleanup_on_failure();
    return false;
  }

  if (should_record_id) {
    RecordTrustedConfigDirId(final_info);
  }

  if (out_created_dirs) {
    *out_created_dirs = std::move(created_dirs);
  }
  return true;
}

}  // namespace remoting
