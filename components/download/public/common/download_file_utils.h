// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_DOWNLOAD_PUBLIC_COMMON_DOWNLOAD_FILE_UTILS_H_
#define COMPONENTS_DOWNLOAD_PUBLIC_COMMON_DOWNLOAD_FILE_UTILS_H_

#include <stdint.h>

#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "build/build_config.h"
#include "components/download/public/common/download_export.h"

namespace download {

// Atomically replaces `to_path` with `from_path`, attempting to preserve
// `to_path`'s permissions (or default permissions if `to_path` does not exist).
// On POSIX, when `reject_existing_symlink` is true, fails with `ELOOP` instead
// of replacing an existing symlink at `to_path`.
COMPONENTS_DOWNLOAD_EXPORT bool ReplaceFileWithPermissions(
    const base::FilePath& from_path,
    const base::FilePath& to_path,
    bool reject_existing_symlink = false);

#if BUILDFLAG(IS_POSIX)
// Atomically replaces `to_basename` inside the already-opened directory
// descriptor `to_dir_fd` with `from_path`, using descriptor-relative operations
// (`openat()`/`fstatat()`/`renameat()`) without following symlinks. When
// `reject_existing_symlink` is true, fails with `ELOOP` instead of replacing an
// existing symlink at `to_basename`. Callers are expected to check
// `features::kPreventDownloadSymlinkTraversal` before calling this function.
COMPONENTS_DOWNLOAD_EXPORT bool ReplaceFileWithPermissionsInDir(
    const base::FilePath& from_path,
    int to_dir_fd,
    const base::FilePath& to_basename,
    bool reject_existing_symlink = false);

// Exercises the cross-device copy-and-rename path without following symlinks
// at `from_path`, applying `target_mode` to `to_path` without unlinking
// `from_path`.
COMPONENTS_DOWNLOAD_EXPORT bool CopyFileCrossDeviceNoFollowForTesting(
    const base::FilePath& from_path,
    const base::FilePath& to_path,
    int target_mode,
    bool reject_existing_symlink = false);
#endif  // BUILDFLAG(IS_POSIX)

// Atomically writes `data` to `filename` by first writing to a temporary file
// in the same directory and replacing `filename` while preserving existing
// permissions.
COMPONENTS_DOWNLOAD_EXPORT bool WriteFileAtomicallyWithPermissions(
    const base::FilePath& path,
    base::span<const uint8_t> data);

}  // namespace download

#endif  // COMPONENTS_DOWNLOAD_PUBLIC_COMMON_DOWNLOAD_FILE_UTILS_H_
