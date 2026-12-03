// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_HOST_INSTALLER_WIN_SETUP_CONFIG_DIR_SECURITY_H_
#define REMOTING_HOST_INSTALLER_WIN_SETUP_CONFIG_DIR_SECURITY_H_

#include <vector>

#include "base/files/file_path.h"

namespace remoting::installer {

// Creates and hardens the host configuration directory `config_dir`, which
// must be below `%ProgramData%` (`DIR_COMMON_APP_DATA`); any other path fails.
//
// Resulting permissions:
// - `config_dir` is owned by Administrators and has a protected DACL (no ACEs
//   inherited from `%ProgramData%`) that grants LocalSystem and Administrators
//   full control (inherited by children) and Users traverse-only access (not
//   inherited, no directory listing).
// - Intermediate directories that this creates or has to harden (such as
//   `%ProgramData%\Google`) are owned by Administrators with a protected DACL
//   granting LocalSystem and Administrators full control and Users read and
//   execute access, since they may be shared with other products.
//
// `%ProgramData%` itself may be a junction/symlink or a folder-mounted volume,
// but a reparse point at any component below it is rejected. Intermediate
// directories are hardened in place if their owner is untrusted or their DACL
// grants non-admins delete/rename/ACL-write permissions. A pre-existing
// `config_dir` has its security descriptor replaced without propagating ACEs to
// children, and child entries are remediated via
// `PurgeAndHardenConfigDirEntries()`.
//
// TODO(crbug.com/551615326): Pre-existing directories are hardened in place
// here; a follow-up CL replaces pre-existing `config_dir` (and empty
// intermediate directories) with freshly created directory objects so stale
// metadata handles (`FILE_WRITE_ATTRIBUTES`, `WRITE_DAC`, `WRITE_OWNER`)
// opened before hardening cannot subvert the directory afterwards.
//
// Fails closed (returns false) if an untrusted entry cannot be safely removed
// or hardened, or if another handle with delete access to `config_dir` or an
// intermediate directory is open, since such a handle could be used to rename
// the directory after it has been hardened.
//
// If `out_created_dirs` is non-null, populates it in creation order with the
// directories that did not exist before a successful call.
bool SecureConfigDirectory(
    const base::FilePath& config_dir,
    std::vector<base::FilePath>* out_created_dirs = nullptr);

}  // namespace remoting::installer

#endif  // REMOTING_HOST_INSTALLER_WIN_SETUP_CONFIG_DIR_SECURITY_H_
