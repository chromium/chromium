// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/installer/win/setup/config_dir_security.h"

#include <windows.h>

#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

#include "base/base_paths_win.h"
#include "base/containers/adapters.h"
#include "base/files/file_path.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/path_service.h"
#include "base/threading/scoped_blocking_call.h"
#include "base/types/expected.h"
#include "base/win/scoped_handle.h"
#include "base/win/security_descriptor.h"
#include "remoting/host/installer/win/setup/config_dir_entry_security.h"
#include "remoting/host/win/file_security_util.h"
#include "remoting/host/win/security_descriptor.h"

namespace remoting::installer {

namespace {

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

}  // namespace

bool SecureConfigDirectory(const base::FilePath& config_dir,
                           std::vector<base::FilePath>* out_created_dirs) {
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
  if (!config_dir_sd.has_value() || !intermediate_dir_sd.has_value()) {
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
    for (const auto& dir : base::Reversed(created_dirs)) {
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
  // exits.
  constexpr ACCESS_MASK kAllowedAncestorNonAdminMask =
      ~ACCESS_MASK{DELETE | FILE_DELETE_CHILD | WRITE_DAC | WRITE_OWNER};
  for (size_t i = 0; i + 1 < components->size(); ++i) {
    cur_path = cur_path.Append((*components)[i]);
    canonical_cur = canonical_cur.Append((*components)[i]);

    if (::CreateDirectoryW(cur_path.value().c_str(), &intermediate_dir_sa)) {
      created_dirs.push_back(cur_path);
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

    std::optional<SecurityDescriptorInspection> inspection =
        InspectFileSecurityDescriptor(
            ancestor_handle,
            {.allow_trusted_installer = true,
             .allow_inherit_only_creator_owner = true,
             .allowed_non_admin_mask = kAllowedAncestorNonAdminMask});
    if (!inspection.has_value()) {
      cleanup_on_failure();
      return false;
    }

    if (!inspection->trusted_owner || !inspection->safe_dacl) {
      LOG(WARNING) << "Hardening untrusted or permissive ancestor directory: "
                   << cur_path.value();
      if (!WriteNonPropagatingSecurityDescriptor(ancestor_handle,
                                                 *intermediate_dir_sd)) {
        LOG(ERROR) << "Failed to set security descriptor on "
                   << cur_path.value();
        cleanup_on_failure();
        return false;
      }
    }
  }

  // Create `target_dir` directly with `config_dir_sa` if it does not yet exist
  // so there is never a window with inherited user-writable `%ProgramData%`
  // permissions.
  const base::FilePath canonical_config_dir =
      canonical_cur.Append(components->back());
  if (::CreateDirectoryW(target_dir.value().c_str(), &config_dir_sa)) {
    created_dirs.push_back(target_dir);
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
  // existing admin/system entries.
  if (!PurgeAndHardenConfigDirEntries(target_dir, canonical_config_dir)
           .has_value()) {
    cleanup_on_failure();
    return false;
  }

  if (out_created_dirs) {
    *out_created_dirs = std::move(created_dirs);
  }
  return true;
}

}  // namespace remoting::installer
