// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Windows-specific symlink- and junction-safe file helpers for
// `SaveFileManager`. These helpers pin leaf `<basename>_files` directories and
// perform handle-relative (`RootDirectory`) file replacement and rollback
// deletion without following leaf symlinks or NTFS junctions.

#ifndef CONTENT_BROWSER_DOWNLOAD_SAVE_FILE_MANAGER_WIN_H_
#define CONTENT_BROWSER_DOWNLOAD_SAVE_FILE_MANAGER_WIN_H_

#include "base/types/expected.h"
#include "base/win/scoped_handle.h"
#include "base/win/windows_types.h"

namespace base {
class FilePath;
}

namespace content {

enum class WinPinDirectoryError {
  kNotFound,
  kFailed,
};

// Opens a non-delete-shared handle to `dir` on Windows without following a leaf
// symlink or NTFS junction. Returns the pinned directory handle on success, or
// `WinPinDirectoryError::kNotFound` / `kFailed` on failure.
base::expected<base::win::ScopedHandle, WinPinDirectoryError>
TryPinSaveResourceDirectoryWin(const base::FilePath& dir);

// Fail-closed check for whether `path` is a name-surrogate reparse point
// (symlink or NTFS junction) or an unverifiable reparse point / non-disk object
// on Windows. Allows non-surrogate cloud placeholders (e.g. OneDrive).
bool IsUnsafeSaveDestinationWin(const base::FilePath& path);

// Validates `staged_path` with `FILE_FLAG_OPEN_REPARSE_POINT` (regular
// non-surrogate disk file) and moves/replaces it at `to_basename` relative to
// `dest_dir_handle` via NT `RootDirectory` operations without following leaf
// symlinks or NTFS junctions.
bool ReplaceSaveFileInDirWin(const base::FilePath& staged_path,
                             HANDLE dest_dir_handle,
                             const base::FilePath& to_basename);

// Validates `staged_path` and replaces `final_name` without following leaf
// symlinks on Windows.
bool ReplaceSaveFileWin(const base::FilePath& staged_path,
                        const base::FilePath& final_name);

// Deletes `basename` relative to `dir_handle` via NT `RootDirectory` with
// `FILE_OPEN_REPARSE_POINT` without following leaf symlinks or junctions.
void DeleteSaveFileInDirNoFollowWin(HANDLE dir_handle,
                                    const base::FilePath& basename);

}  // namespace content

#endif  // CONTENT_BROWSER_DOWNLOAD_SAVE_FILE_MANAGER_WIN_H_
