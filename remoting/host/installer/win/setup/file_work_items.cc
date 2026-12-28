// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Chrome Remote Desktop product-specific payload file `WorkItem`s for the
// Windows host installer.
//
// See `file_work_items.h` for the boundary between CRD payload file `WorkItem`s
// (which belong here) and generic file operation primitives (which belong in
// `file_util.{h,cc}`).

#include "remoting/host/installer/win/setup/file_work_items.h"

#include <windows.h>

#include <array>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

#include "base/base_paths_win.h"
#include "base/files/file.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/path_service.h"
#include "base/threading/scoped_blocking_call.h"
#include "base/types/expected.h"
#include "base/win/access_control_list.h"
#include "base/win/scoped_handle.h"
#include "base/win/security_descriptor.h"
#include "base/win/sid.h"
#include "remoting/host/installer/win/setup/file_util.h"
#include "remoting/host/win/config_dir_security.h"
#include "remoting/host/win/file_security_util.h"

namespace remoting::installer {

namespace {

base::win::ScopedHandle OpenVerifiedDirectoryNoFollow(const base::FilePath& dir,
                                                      DWORD desired_access) {
  constexpr DWORD kShareAll =
      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
  base::expected<base::win::ScopedHandle, DWORD> opened = OpenEntryNoFollow(
      dir, desired_access, kShareAll, PrivilegedRetry::kDisabled);
  if (!opened.has_value()) {
    LOG(ERROR) << "Failed to open directory " << dir.value() << ": "
               << logging::SystemErrorCodeToString(opened.error());
    return {};
  }

  BY_HANDLE_FILE_INFORMATION info = {};
  if (!::GetFileInformationByHandle(opened->get(), &info)) {
    PLOG(ERROR) << "GetFileInformationByHandle failed for " << dir.value();
    return {};
  }
  if ((info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
    LOG(ERROR) << "Refusing to modify ACL on reparse point: " << dir.value();
    return {};
  }
  if ((info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
    LOG(ERROR) << "Expected a directory at " << dir.value();
    return {};
  }
  return std::move(*opened);
}

void LeaveDirectoryIfCurrentWorkingDirectory(const base::FilePath& dir,
                                             const base::FilePath& fallback) {
  base::FilePath cwd;
  if (!base::GetCurrentDirectory(&cwd)) {
    return;
  }
  const base::FilePath normalized_dir =
      dir.NormalizePathSeparators().StripTrailingSeparators();
  const base::FilePath normalized_cwd =
      cwd.NormalizePathSeparators().StripTrailingSeparators();
  if (IsSameDirectoryPath(normalized_cwd, normalized_dir) ||
      IsDescendantPath(normalized_dir, normalized_cwd)) {
    base::SetCurrentDirectory(fallback);
  }
}

// Relocates a locked `remoting_setup.exe` binary out of `install_dir` into
// `DIR_SYSTEM_TEMP` (falling back to `%ProgramFiles%` on Windows builds
// without `%SystemRoot%\SystemTemp`, per `base/base_paths_win.cc`) and
// schedules the moved copy for deletion on reboot so `install_dir` can be
// removed immediately during self-uninstallation.
bool MoveRunningSetupOutOfInstallDir(const base::FilePath& setup_exe_path) {
  base::FilePath temp_dir;
  if (!base::PathService::Get(base::DIR_SYSTEM_TEMP, &temp_dir) ||
      temp_dir.empty()) {
    return false;
  }

  base::FilePath temp_file;
  {
    base::File placeholder = base::CreateAndOpenTemporaryFileInDir(
        temp_dir, &temp_file, /*additional_flags=*/0, L"remoting_setup_");
    if (!placeholder.IsValid()) {
      PLOG(WARNING) << "Failed to create temporary placeholder in "
                    << temp_dir.value() << " for self-uninstall.";
      return false;
    }
  }

  if (!MoveFileForSetup(setup_exe_path, temp_file, MOVEFILE_REPLACE_EXISTING)) {
    PLOG(WARNING) << "Failed to relocate locked setup binary "
                  << setup_exe_path.value() << " to " << temp_file.value();
    base::DeleteFile(temp_file);
    return false;
  }

  if (!ScheduleDeleteOnReboot(temp_file)) {
    // If reboot deletion could not be scheduled, try moving the binary back so
    // the caller can fall back to `.old` inside `install_dir` (which
    // `CleanupOldFiles()` sweeps) instead of stranding a copy in temp.
    if (MoveFileForSetup(temp_file, setup_exe_path,
                         MOVEFILE_REPLACE_EXISTING)) {
      return false;
    }
    LOG(WARNING) << "Relocated setup binary " << temp_file.value()
                 << " could neither be scheduled for reboot deletion nor "
                    "moved back.";
  }
  return true;
}

constexpr auto kRuntimeSubdirectories = std::to_array<const wchar_t*>({
    L"minidumps",
    L"crashpad",
});

// Best-effort removal of known CRD host runtime artifacts (`*.log`, including
// `latest.log` symlinks, plus `minidumps/` and `crashpad/` subdirectories) in
// `install_dir` without following reparse points. Assumes `install_dir` is an
// admin-only-writable directory (e.g., under `%ProgramFiles%`).
void CleanupRuntimeArtifacts(const base::FilePath& install_dir) {
  // Remove top-level `*.log` files (including `latest.log` symlinks).
  // `DeleteFileW` removes a file symlink itself without following its target.
  base::FileEnumerator log_enum(install_dir, /*recursive=*/false,
                                base::FileEnumerator::FILES, L"*.log");
  for (base::FilePath log_file = log_enum.Next(); !log_file.empty();
       log_file = log_enum.Next()) {
    // Re-check the long filename extension because Win32 `FindFirstFileEx`
    // wildcard matching also matches 8.3 short names (e.g. `notes.logbook` ->
    // `NOTES~1.LOG`).
    if (!base::FilePath::CompareEqualIgnoreCase(log_file.FinalExtension(),
                                                L".log")) {
      continue;
    }
    if (!DeleteFileForSetup(log_file)) {
      base::FilePath old_file;
      if (MoveLockedFileToOldPath(log_file, &old_file)) {
        ScheduleDeleteOnReboot(old_file);
      } else {
        ScheduleDeleteOnReboot(log_file);
      }
    }
  }

  for (const wchar_t* subdir_name : kRuntimeSubdirectories) {
    base::FilePath subdir = install_dir.Append(subdir_name);
    const DWORD attrs = ::GetFileAttributesW(subdir.value().c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES ||
        (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0) {
      continue;
    }

    if ((attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
      // Unlink a directory junction/symlink directly without traversing into
      // its target. Clear `FILE_ATTRIBUTE_READONLY` on the reparse point first
      // so `RemoveDirectoryW` (and any reboot-deletion fallback) does not fail
      // with `ERROR_ACCESS_DENIED`.
      if ((attrs & FILE_ATTRIBUTE_READONLY) != 0) {
        ::SetFileAttributesW(subdir.value().c_str(),
                             attrs & ~FILE_ATTRIBUTE_READONLY);
      }
      if (!::RemoveDirectoryW(subdir.value().c_str())) {
        const DWORD error = ::GetLastError();
        if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) {
          ScheduleDeleteOnReboot(subdir);
        }
      }
      continue;
    }

    if (!base::DeletePathRecursively(subdir)) {
      ScheduleSubtreeForRebootDeletion(subdir);
    }
  }
}

}  // namespace

SecureConfigDirWorkItem::SecureConfigDirWorkItem(
    const base::FilePath& config_dir)
    : config_dir_(config_dir) {}

SecureConfigDirWorkItem::~SecureConfigDirWorkItem() = default;

bool SecureConfigDirWorkItem::DoImpl() {
  return SecureConfigDirectory(config_dir_, &created_dirs_);
}

void SecureConfigDirWorkItem::RollbackImpl() {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);

  for (const auto& dir : std::views::reverse(created_dirs_)) {
    ::RemoveDirectoryW(dir.value().c_str());
  }
  created_dirs_.clear();
}

GrantInstallDirAppContainerAccessWorkItem::
    GrantInstallDirAppContainerAccessWorkItem(const base::FilePath& install_dir)
    : install_dir_(install_dir) {}

GrantInstallDirAppContainerAccessWorkItem::
    ~GrantInstallDirAppContainerAccessWorkItem() = default;

bool GrantInstallDirAppContainerAccessWorkItem::DoImpl() {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);

  base::win::ScopedHandle handle = OpenVerifiedDirectoryNoFollow(
      install_dir_, READ_CONTROL | WRITE_DAC | FILE_READ_ATTRIBUTES);
  if (!handle.is_valid()) {
    return false;
  }

  std::optional<base::win::SecurityDescriptor> sd =
      base::win::SecurityDescriptor::FromHandle(
          handle.get(), base::win::SecurityObjectType::kFile,
          DACL_SECURITY_INFORMATION);
  if (!sd.has_value()) {
    PLOG(ERROR) << "Failed to read DACL on installation directory "
                << install_dir_.value();
    return false;
  }
  if (!sd->dacl().has_value() || sd->dacl()->is_null()) {
    LOG(ERROR) << "Missing or NULL DACL on installation directory "
               << install_dir_.value();
    return false;
  }

  base::win::SecurityDescriptor previous_sd = sd->Clone();
  if (!sd->SetDaclEntry(base::win::WellKnownSid::kAllApplicationPackages,
                        base::win::SecurityAccessMode::kSet,
                        FILE_GENERIC_READ | FILE_GENERIC_EXECUTE,
                        OBJECT_INHERIT_ACE | CONTAINER_INHERIT_ACE)) {
    PLOG(ERROR) << "Failed to build AppContainer DACL entry for "
                << install_dir_.value();
    return false;
  }

  // Record `previous_sd_` before writing so `RollbackImpl()` can still restore
  // it if `WriteToHandle()` fails after partially mutating the object.
  previous_sd_ = std::move(previous_sd);

  // Use `SecurityObjectType::kKernel` (matching `GrantAccessToPath` with
  // `recursive=false`) so `SetSecurityInfo` updates `install_dir_` without
  // walking existing children (such as runtime logs, `minidumps/`, `crashpad/`,
  // or stale `.old` files that may deny `WRITE_DAC`). `DeployFilesWorkItem`
  // stages existing payload files to `.old` and creates fresh copies via
  // `CopyFile`, which inherit `install_dir_`'s DACL automatically.
  if (!sd->WriteToHandle(handle.get(), base::win::SecurityObjectType::kKernel,
                         DACL_SECURITY_INFORMATION)) {
    PLOG(ERROR) << "Failed to apply AppContainer DACL to "
                << install_dir_.value();
    return false;
  }

  return true;
}

void GrantInstallDirAppContainerAccessWorkItem::RollbackImpl() {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);

  if (!previous_sd_.has_value()) {
    return;
  }

  base::win::ScopedHandle handle = OpenVerifiedDirectoryNoFollow(
      install_dir_, READ_CONTROL | WRITE_DAC | FILE_READ_ATTRIBUTES);
  if (handle.is_valid()) {
    PLOG_IF(WARNING, !previous_sd_->WriteToHandle(
                         handle.get(), base::win::SecurityObjectType::kKernel,
                         DACL_SECURITY_INFORMATION))
        << "Failed to restore previous DACL on " << install_dir_.value()
        << " during rollback.";
  }
  previous_sd_.reset();
}

DeployFilesWorkItem::DeployFilesWorkItem(
    const base::FilePath& source_dir,
    const base::FilePath& install_dir,
    base::span<const wchar_t* const> file_names)
    : source_dir_(source_dir),
      install_dir_(install_dir),
      file_names_(file_names.begin(), file_names.end()) {}

DeployFilesWorkItem::~DeployFilesWorkItem() = default;

bool DeployFilesWorkItem::DoImpl() {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);

  if (!base::CreateDirectory(install_dir_)) {
    PLOG(ERROR) << "Failed to create installation directory "
                << install_dir_.value();
    return false;
  }

  // Clean up any stale unlocked .old files from previous updates first.
  CleanupOldFiles(install_dir_);

  for (const auto& file_name : file_names_) {
    base::FilePath source_file = source_dir_.Append(file_name);
    base::FilePath dest_file = install_dir_.Append(file_name);

    if (!base::PathExists(source_file)) {
      LOG(ERROR) << "Source file does not exist: " << source_file.value();
      return false;
    }

    base::FilePath dest_parent = dest_file.DirName();
    if (!base::CreateDirectory(dest_parent)) {
      PLOG(ERROR) << "Failed to create directory: " << dest_parent.value();
      return false;
    }

    if (base::PathExists(dest_file)) {
      base::FilePath old_file;
      if (!MoveLockedFileToOldPath(dest_file, &old_file)) {
        LOG(ERROR) << "Failed to stage existing file: " << dest_file.value();
        return false;
      }
      renamed_files_.emplace_back(dest_file, old_file);
      ScheduleDeleteOnReboot(old_file);
    } else {
      created_files_.push_back(dest_file);
    }

    if (!CopyFileForSetup(source_file, dest_file)) {
      LOG(ERROR) << "Failed to copy " << source_file.value() << " to "
                 << dest_file.value();
      return false;
    }
  }

  return true;
}

void DeployFilesWorkItem::RollbackImpl() {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);

  // Delete newly installed files that did not previously exist in LIFO order.
  for (const auto& file : std::views::reverse(created_files_)) {
    if (!DeleteFileForSetup(file)) {
      LOG(WARNING) << "Failed to delete newly created file during rollback: "
                   << file.value();
      base::FilePath temp_old_file;
      if (MoveLockedFileToOldPath(file, &temp_old_file)) {
        ScheduleDeleteOnReboot(temp_old_file);
      } else {
        ScheduleDeleteOnReboot(file);
      }
    }
  }

  // Restore previously existing files that were renamed to .old in LIFO order.
  for (const auto& [dest_file, old_file] :
       std::views::reverse(renamed_files_)) {
    if (base::PathExists(dest_file) && !DeleteFileForSetup(dest_file)) {
      LOG(WARNING) << "Failed to delete staged file during rollback: "
                   << dest_file.value();
      base::FilePath temp_old_file;
      if (MoveLockedFileToOldPath(dest_file, &temp_old_file)) {
        ScheduleDeleteOnReboot(temp_old_file);
      } else {
        ScheduleDeleteOnReboot(dest_file);
      }
    }
    if (base::PathExists(old_file)) {
      PLOG_IF(ERROR,
              !MoveFileForSetup(old_file, dest_file, MOVEFILE_REPLACE_EXISTING))
          << "Failed to restore " << old_file.value() << " to "
          << dest_file.value() << " during rollback.";
    }
  }
}

DeleteFilesWorkItem::DeleteFilesWorkItem(
    const base::FilePath& install_dir,
    base::span<const wchar_t* const> file_names)
    : install_dir_(install_dir),
      file_names_(file_names.begin(), file_names.end()) {}

DeleteFilesWorkItem::~DeleteFilesWorkItem() = default;

bool DeleteFilesWorkItem::DoImpl() {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);

  if (!base::DirectoryExists(install_dir_)) {
    return true;
  }

  CleanupOldFiles(install_dir_);

  bool all_deleted = true;
  for (const auto& file_name : file_names_) {
    base::FilePath file_path = install_dir_.Append(file_name);
    if (!base::PathExists(file_path)) {
      continue;
    }

    if (!DeleteFileForSetup(file_path)) {
      // When uninstall is invoked from `<install_dir>\remoting_setup.exe`, the
      // running image cannot be deleted in place. Relocate it into
      // `DIR_SYSTEM_TEMP` (and schedule reboot deletion there) so
      // `install_dir_` can be removed immediately.
      if (base::FilePath::CompareEqualIgnoreCase(file_name, kSetupBinaryName) &&
          MoveRunningSetupOutOfInstallDir(file_path)) {
        continue;
      }

      // If the file is still locked during uninstall, rename to .old and
      // schedule for deletion on reboot.
      base::FilePath old_file;
      if (MoveLockedFileToOldPath(file_path, &old_file)) {
        ScheduleDeleteOnReboot(old_file);
      } else {
        // If the file cannot be renamed to .old (e.g. opened without
        // FILE_SHARE_DELETE), schedule the original file for deletion on reboot
        // so the OS cleans it up and allows `install_dir_` to be removed on
        // reboot.
        ScheduleDeleteOnReboot(file_path);
        PLOG(WARNING) << "Failed to rename locked file " << file_path.value()
                      << " to .old path; scheduled for deletion on reboot.";
        all_deleted = false;
      }
    }
  }

  // Ensure our own working directory does not pin `install_dir_` or any of its
  // runtime subdirectories (such as `crashpad/` or `minidumps/`) open before
  // deleting runtime artifacts and removing `install_dir_`. Prefer `DIR_SYSTEM`
  // (falling back to `DIR_WINDOWS`) since `SetCurrentDirectory` only needs
  // traverse access, unlike `DIR_SYSTEM_TEMP` which requires write access.
  base::FilePath fallback_cwd;
  if ((base::PathService::Get(base::DIR_SYSTEM, &fallback_cwd) &&
       !fallback_cwd.empty()) ||
      (base::PathService::Get(base::DIR_WINDOWS, &fallback_cwd) &&
       !fallback_cwd.empty())) {
    LeaveDirectoryIfCurrentWorkingDirectory(install_dir_, fallback_cwd);
  }

  // Remove host runtime logs and crash dump directories so `install_dir_` can
  // be removed cleanly without leaving runtime leftovers.
  CleanupRuntimeArtifacts(install_dir_);

  // Attempt non-recursive removal of `install_dir_` if it is now empty. If
  // locked `.old` files remain or another process still holds `install_dir_`
  // open, schedule `install_dir_` for reboot removal.
  if (!::RemoveDirectoryW(install_dir_.value().c_str())) {
    DWORD error = ::GetLastError();
    if (error == ERROR_DIR_NOT_EMPTY || error == ERROR_SHARING_VIOLATION) {
      ScheduleDeleteOnReboot(install_dir_);
    } else if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) {
      PLOG(WARNING) << "Failed to remove installation directory: "
                    << install_dir_.value();
    }
  }

  return all_deleted;
}

void DeleteFilesWorkItem::RollbackImpl() {
  // Best-effort uninstall rollback.
}

}  // namespace remoting::installer
