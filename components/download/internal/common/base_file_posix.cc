// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/download/public/common/base_file.h"

#include "base/files/file.h"
#include "build/build_config.h"
#include "components/download/public/common/download_file_utils.h"
#include "components/download/public/common/download_interrupt_reasons_utils.h"

#if BUILDFLAG(IS_POSIX)
#include "base/files/scoped_file.h"
#endif  // BUILDFLAG(IS_POSIX)

namespace download {

DownloadInterruptReason BaseFile::MoveFileAndAdjustPermissions(
    const base::FilePath& new_path) {
  bool moved = false;
#if BUILDFLAG(IS_POSIX)
  if (ShouldDisallowParentSymlinks()) {
    base::ScopedFD from_dir_fd = OpenDirNoFollow(full_path_.DirName());
    if (from_dir_fd.is_valid()) {
      base::ScopedFD to_dir_fd = OpenDirNoFollow(new_path.DirName());
      if (to_dir_fd.is_valid()) {
        moved = ReplaceFileWithPermissionsInDirs(
            from_dir_fd.get(), full_path_.BaseName(), to_dir_fd.get(),
            new_path.BaseName());
      }
    }
  } else {
    moved = ReplaceFileWithPermissions(full_path_, new_path);
  }
#else
  moved = ReplaceFileWithPermissions(full_path_, new_path);
#endif  // BUILDFLAG(IS_POSIX)
  if (!moved) {
    base::File::Error file_error = base::File::GetLastFileError();
    return ConvertFileErrorToInterruptReason(file_error);
  }
  return DOWNLOAD_INTERRUPT_REASON_NONE;
}

}  // namespace download
