// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_HOST_INSTALLER_WIN_SETUP_FILE_WORK_ITEMS_H_
#define REMOTING_HOST_INSTALLER_WIN_SETUP_FILE_WORK_ITEMS_H_

// Chrome Remote Desktop product-specific filesystem `WorkItem`s for the Windows
// host installer.
//
// What belongs here:
// - Transactional `WorkItem` implementations that manage CRD-specific
//   directories and payload files (such as securing the host configuration
//   directory or deploying and removing the CRD payload file set) using the
//   generic file primitives in `file_util.{h,cc}`.
//
// What does NOT belong here:
// - Generic, product-agnostic file operation primitives or test injection
//   callbacks. Put those in `file_util.{h,cc}`.

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/win/security_descriptor.h"
#include "chrome/installer/util/work_item.h"
#include "remoting/host/installer/win/setup/installer_constants.h"

namespace remoting::installer {

// A WorkItem that creates (if missing) and hardens the host configuration
// directory in `%ProgramData%` (as well as any intermediate parent directories
// below `%ProgramData%`, such as `%ProgramData%\Google`), rejecting reparse
// points below `%ProgramData%`, setting Owner/Group to Built-in Administrators
// with a protected DACL, tightening permissive DACLs on existing admin/system
// files, and removing any untrusted pre-planted entries. On rollback, removes
// any newly created directories in reverse creation order if still empty.
class SecureConfigDirWorkItem : public WorkItem {
 public:
  explicit SecureConfigDirWorkItem(const base::FilePath& config_dir);
  SecureConfigDirWorkItem(const SecureConfigDirWorkItem&) = delete;
  SecureConfigDirWorkItem& operator=(const SecureConfigDirWorkItem&) = delete;
  ~SecureConfigDirWorkItem() override;

 private:
  bool DoImpl() override;
  void RollbackImpl() override;

  base::FilePath config_dir_;
  std::vector<base::FilePath> created_dirs_;
};

// Grants `ALL APPLICATION PACKAGES` (`S-1-15-2-1`) inheritable Read & Execute
// access (`(OI)(CI)(RX)`) on `install_dir` so the AppContainer network and
// peer-connection workers can load `remoting_core.dll` even when parent
// directory inheritance is broken.
//
// The DACL update is directory-only (non-propagating) so restrictive runtime
// children cannot abort upgrades; newly deployed payload files inherit the ACE
// automatically (as do runtime files created under `install_dir`, matching the
// legacy MSI). Rejects missing paths, non-directories, missing/NULL DACLs, and
// reparse points at `install_dir` itself (ancestors under Program Files are
// admin-only). On rollback, restores the previous DACL if `install_dir` still
// exists.
class GrantInstallDirAppContainerAccessWorkItem : public WorkItem {
 public:
  explicit GrantInstallDirAppContainerAccessWorkItem(
      const base::FilePath& install_dir);
  GrantInstallDirAppContainerAccessWorkItem(
      const GrantInstallDirAppContainerAccessWorkItem&) = delete;
  GrantInstallDirAppContainerAccessWorkItem& operator=(
      const GrantInstallDirAppContainerAccessWorkItem&) = delete;
  ~GrantInstallDirAppContainerAccessWorkItem() override;

 private:
  // WorkItem:
  bool DoImpl() override;
  void RollbackImpl() override;

  base::FilePath install_dir_;
  std::optional<base::win::SecurityDescriptor> previous_sd_;
};

// A WorkItem that deploys payload files from `source_dir` into `install_dir`.
// If destination files are in use, they are staged with staged renaming (.old)
// and scheduled for deletion on reboot. On rollback, newly installed files are
// deleted and previous in-use files are restored from .old.
class DeployFilesWorkItem : public WorkItem {
 public:
  DeployFilesWorkItem(
      const base::FilePath& source_dir,
      const base::FilePath& install_dir,
      base::span<const wchar_t* const> file_names = kPayloadFiles);
  DeployFilesWorkItem(const DeployFilesWorkItem&) = delete;
  DeployFilesWorkItem& operator=(const DeployFilesWorkItem&) = delete;
  ~DeployFilesWorkItem() override;

 private:
  bool DoImpl() override;
  void RollbackImpl() override;

  base::FilePath source_dir_;
  base::FilePath install_dir_;
  std::vector<std::wstring> file_names_;

  std::vector<base::FilePath> created_files_;
  std::vector<std::pair<base::FilePath, base::FilePath>> renamed_files_;
};

// A WorkItem that deletes all installed Chrome Remote Desktop files and known
// runtime artifacts (`*.log`, `minidumps/`, `crashpad/`) from `install_dir`.
class DeleteFilesWorkItem : public WorkItem {
 public:
  explicit DeleteFilesWorkItem(
      const base::FilePath& install_dir,
      base::span<const wchar_t* const> file_names = kPayloadFiles);
  DeleteFilesWorkItem(const DeleteFilesWorkItem&) = delete;
  DeleteFilesWorkItem& operator=(const DeleteFilesWorkItem&) = delete;
  ~DeleteFilesWorkItem() override;

 private:
  bool DoImpl() override;
  void RollbackImpl() override;

  base::FilePath install_dir_;
  std::vector<std::wstring> file_names_;
};

}  // namespace remoting::installer

#endif  // REMOTING_HOST_INSTALLER_WIN_SETUP_FILE_WORK_ITEMS_H_
