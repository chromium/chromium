// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_HOST_WIN_CONFIG_DIR_SECURITY_H_
#define REMOTING_HOST_WIN_CONFIG_DIR_SECURITY_H_

#include <vector>

#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/win/windows_types.h"

namespace remoting {

// Function signature for intercepting `::MoveFileExW` calls during unit tests.
using ConfigDirMoveFileExCallback =
    base::RepeatingCallback<BOOL(const wchar_t*, const wchar_t*, DWORD)>;

// Function signature for running test hooks immediately after a successful
// `::CreateDirectoryW` call in `SecureConfigDirectory()`.
using ConfigDirAfterCreateDirectoryCallback =
    base::RepeatingCallback<void(const base::FilePath&)>;

// Sets a callback invoked instead of `::MoveFileExW` during unit tests to
// simulate rename failures and sharing violations deterministically. Passing a
// null callback restores `::MoveFileExW`.
void SetConfigDirMoveFileExCallbackForTesting(
    ConfigDirMoveFileExCallback callback);

// Sets a callback invoked immediately after `::CreateDirectoryW` succeeds
// during unit tests to simulate concurrent directory-swap races
// deterministically. Passing a null callback clears the hook.
void SetConfigDirAfterCreateDirectoryCallbackForTesting(
    ConfigDirAfterCreateDirectoryCallback callback);

// Policy for handling pre-existing files inside a `config_dir` that is not
// recorded in `HKLM\SOFTWARE\<kChromotingRegistryKeyPath>`.
enum class UnrecordedConfigDirPolicy {
  // Discard every pre-existing entry regardless of file owner or DACL. Used for
  // fresh installs and provisioning flows that overwrite the configuration.
  kDiscardEntries,
  // Retain verified admin/system-owned files (moving them into the freshly
  // created directory) only when the pre-existing directory itself already has
  // a trusted owner (`SY`/`BA`) and a DACL granting non-admins at most
  // read/execute access. Directories with an untrusted owner or permissive DACL
  // (including legacy installs whose config directory still inherits permissive
  // `%ProgramData%` write ACEs) have all entries discarded. Used for upgrades
  // from legacy installs that predate `SecuredConfigDirId`.
  //
  // Rollout prerequisite: legacy MSI installations must first receive the MSI
  // 5.0 `PermissionEx` ACL fix (https://crrev.com/c/9038898) before upgrading
  // to the native installer; otherwise permissive `%ProgramData%` inheritance
  // causes valid `host.json` files to be discarded. Note also that a safe
  // directory ACL only prevents new tampering after hardening and does not
  // prove the provenance of files that already existed before the MSI reset it.
  kRetainVerifiedIfSafe,
};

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
// directories are hardened if their owner is untrusted or their DACL grants
// non-admins delete/rename/ACL-write permissions, and any empty pre-existing
// intermediate directory is atomically unlinked (non-recursively) and recreated
// so stale handles refer to the deleted object. A non-empty pre-existing
// intermediate directory (for example `%ProgramData%\Google` when other
// products are already installed under it) is hardened in place so sibling
// products are not disrupted; note the residual risk that an unprivileged
// process which pre-created that intermediate directory and continuously kept
// a metadata handle (`WRITE_DAC` / `WRITE_OWNER`) open from before hardening
// retains that handle until the process exits or the machine reboots.
//
// When `config_dir` is newly created or replaced by `SecureConfigDirectory()`,
// its volume serial and NTFS file index are recorded under
// `HKLM\SOFTWARE\<kChromotingRegistryKeyPath>`.
// On subsequent runs, if `config_dir` still matches that recorded file object,
// is owned by `SY`/`BA`, and has a DACL granting non-admins at most read and
// execute rights, it is hardened in place without replacing the directory
// object (avoiding unnecessary `FilePathWatcher` disruption during
// update-pending runs and preventing local users holding
// `host_unprivileged.json` from blocking routine updates).
//
// Otherwise (for any unrecorded pre-existing `config_dir`, or one whose owner
// or DACL was weakened), `config_dir` is replaced with a freshly created
// directory object so stale handles opened before hardening (including
// `FILE_WRITE_ATTRIBUTES`, `WRITE_DAC`, and `WRITE_OWNER` handles, which are
// neither blocked by share-mode checks nor revoked by DACL rewrites) refer to
// the deleted directory: its security descriptor is replaced without
// propagating ACEs to children, child entries are remediated via
// `PurgeAndHardenConfigDirEntries()` (discarding all entries whenever the
// directory had an untrusted owner or permissive DACL, or is unrecorded under
// `UnrecordedConfigDirPolicy::kDiscardEntries`), and then either the empty
// directory is deleted and recreated directly, or retained trusted files are
// moved into a freshly created sibling staging directory
// (`<name>.new.<token>`), re-verified via `PurgeAndHardenConfigDirEntries()`,
// swapped into place via rename-aside (`<name>` -> `<name>.old.<token>`,
// `<name>.new.<token>` -> `<name>`), and the old directory is removed. Verified
// admin-owned leftover staging directories from an interrupted prior run are
// recovered/cleaned up on entry.
//
// Fails closed (returns false) if an untrusted entry or pre-existing directory
// cannot be safely replaced, if a retained file is held open without
// `FILE_SHARE_DELETE` during the one-time replacement (after brief sharing
// retries) or fails verification, or if another handle with delete access to
// `config_dir` or an intermediate directory is open, since such a handle could
// be used to rename the directory after it has been hardened.
//
// If `out_created_dirs` is non-null, populates it in creation order with the
// directories that did not exist before a successful call. Pre-existing or
// recovered directories that were replaced are not included.
// TODO(crbug.com/599882892): Flip the default `unrecorded_policy` to
// `kDiscardEntries` once callers pass prior-install provenance explicitly.
bool SecureConfigDirectory(
    const base::FilePath& config_dir,
    std::vector<base::FilePath>* out_created_dirs = nullptr,
    UnrecordedConfigDirPolicy unrecorded_policy =
        UnrecordedConfigDirPolicy::kRetainVerifiedIfSafe);

}  // namespace remoting

#endif  // REMOTING_HOST_WIN_CONFIG_DIR_SECURITY_H_
