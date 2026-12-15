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

#if BUILDFLAG(IS_POSIX)
#include "base/files/scoped_file.h"
#endif  // BUILDFLAG(IS_POSIX)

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
// Opens `dir` without following symbolic links on its trailing managed
// components (`Files`, `Download Service/Files`, or
// `<profile>/Download Service/Files`). Returns an invalid `ScopedFD` on error.
COMPONENTS_DOWNLOAD_EXPORT base::ScopedFD OpenDirNoFollow(
    const base::FilePath& dir);

// Atomically replaces `to_basename` inside `to_dir_fd` with `from_basename`
// inside `from_dir_fd`, using descriptor-relative operations
// (`openat()`/`fstatat()`/`renameat()`) without following symlinks. When
// `reject_existing_symlink` is true, fails with `ELOOP` instead of replacing an
// existing symlink at `to_basename`. Callers are expected to check
// `features::kPreventDownloadSymlinkTraversal` before calling this function.
COMPONENTS_DOWNLOAD_EXPORT bool ReplaceFileWithPermissionsInDirs(
    int from_dir_fd,
    const base::FilePath& from_basename,
    int to_dir_fd,
    const base::FilePath& to_basename,
    bool reject_existing_symlink = false);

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
