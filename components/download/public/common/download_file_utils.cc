// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/download/public/common/download_file_utils.h"

#include "base/files/file.h"
#include "base/files/file_util.h"
#include "build/build_config.h"

#if BUILDFLAG(IS_POSIX)
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "base/feature_list.h"
#include "base/files/scoped_file.h"
#include "base/location.h"
#include "base/numerics/safe_conversions.h"
#include "base/posix/eintr_wrapper.h"
#include "base/strings/string_util.h"
#include "base/threading/scoped_blocking_call.h"
#include "base/unguessable_token.h"
#include "components/download/public/common/download_features.h"
#endif  // BUILDFLAG(IS_POSIX)

namespace download {

#if BUILDFLAG(IS_POSIX)
namespace {

bool IsValidSingleBasename(const base::FilePath& basename) {
  return !basename.empty() && basename.value() != "." &&
         basename.value() != ".." &&
         basename.value().find('/') == std::string::npos &&
         basename.value().find('\0') == std::string::npos;
}

base::ScopedFD OpenParentDir(const base::FilePath& path) {
  base::FilePath dir = path.DirName();
#if BUILDFLAG(IS_MAC)
  // Use `O_SEARCH` instead of `O_RDONLY` on macOS so opening TCC-protected
  // directories such as `~/Downloads` for `*at()` operations does not request
  // directory-read (`FREAD`) access and trigger a blocking TCC prompt.
  constexpr int kOpenFlags = O_SEARCH | O_DIRECTORY | O_CLOEXEC;
#else
  constexpr int kOpenFlags = O_RDONLY | O_DIRECTORY | O_CLOEXEC;
#endif  // BUILDFLAG(IS_MAC)
  return base::ScopedFD(HANDLE_EINTR(open(dir.value().c_str(), kOpenFlags)));
}

base::ScopedFD CreateUniqueTempFileInDir(int dir_fd,
                                         mode_t mode,
                                         std::string* temp_name_out) {
  for (int attempt = 0; attempt < 10; ++attempt) {
    std::string candidate =
        ".crdownload_tmp_" + base::UnguessableToken::Create().ToString();
    base::ScopedFD fd(HANDLE_EINTR(
        openat(dir_fd, candidate.c_str(),
               O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, mode)));
    if (fd.is_valid()) {
      *temp_name_out = std::move(candidate);
      return fd;
    }
    if (errno != EEXIST) {
      return base::ScopedFD();
    }
  }
  return base::ScopedFD();
}

// Resolves the permissions that `to_basename` inside `to_dir_fd` should have
// after replacement. If `to_basename` does not exist (or is a symlink when
// `!reject_existing_symlink`), probes the default umask via a short-lived
// hidden temp file in `to_dir_fd` rather than creating a visible 0-byte file
// at `to_basename`.
bool ResolveTargetPermissionsInDir(int to_dir_fd,
                                   const std::string& to_basename,
                                   bool reject_existing_symlink,
                                   mode_t* mode_out) {
  base::stat_wrapper_t to_st = {};
  if (HANDLE_EINTR(fstatat(to_dir_fd, to_basename.c_str(), &to_st,
                           AT_SYMLINK_NOFOLLOW)) == 0) {
    if (S_ISLNK(to_st.st_mode)) {
      if (reject_existing_symlink) {
        errno = ELOOP;
        return false;
      }
      // Fall through to probe default umask; `renameat()` will atomically
      // replace the symlink without following it or inheriting its target mode.
    } else if (!S_ISREG(to_st.st_mode)) {
      errno = EINVAL;
      return false;
    } else {
      *mode_out = to_st.st_mode & (S_IRWXU | S_IRWXG | S_IRWXO);
      return true;
    }
  } else if (errno != ENOENT) {
    return false;
  }

  std::string probe_name;
  base::ScopedFD probe_fd =
      CreateUniqueTempFileInDir(to_dir_fd, 0666, &probe_name);
  if (!probe_fd.is_valid()) {
    return false;
  }
  base::stat_wrapper_t probe_st = {};
  const bool fstat_ok = (base::File::Fstat(probe_fd.get(), &probe_st) == 0);
  const int fstat_errno = errno;
  probe_fd.reset();
  unlinkat(to_dir_fd, probe_name.c_str(), 0);
  if (!fstat_ok) {
    errno = fstat_errno;
    return false;
  }
  *mode_out = probe_st.st_mode & (S_IRWXU | S_IRWXG | S_IRWXO);
  return true;
}

// Safely copies data across filesystems (`EXDEV`) into a new temporary file in
// `to_dir_fd` using `base::CopyFileContents()`, then atomically renames it over
// `to_basename` so any pre-existing destination file stays intact on error.
bool CopyFileCrossDeviceNoFollowInDir(base::ScopedFD from_fd,
                                      int to_dir_fd,
                                      const std::string& to_basename,
                                      mode_t target_mode,
                                      bool reject_existing_symlink) {
  std::string temp_name;
  base::ScopedFD temp_fd =
      CreateUniqueTempFileInDir(to_dir_fd, 0600, &temp_name);
  if (!temp_fd.is_valid()) {
    return false;
  }

  base::File src_file(std::move(from_fd));
  base::File dst_file(std::move(temp_fd));
  errno = 0;
  if (!base::CopyFileContents(src_file, dst_file)) {
    int copy_errno = errno ? errno : EIO;
    dst_file.Close();
    unlinkat(to_dir_fd, temp_name.c_str(), 0);
    errno = copy_errno;
    return false;
  }

  HANDLE_EINTR(fchmod(dst_file.GetPlatformFile(), target_mode));
  dst_file.Close();

  // Re-check after the potentially slow cross-device copy to narrow the
  // TOCTOU window if a symlink was planted at `to_basename` mid-copy.
  if (reject_existing_symlink) {
    base::stat_wrapper_t cur_st = {};
    if (HANDLE_EINTR(fstatat(to_dir_fd, to_basename.c_str(), &cur_st,
                             AT_SYMLINK_NOFOLLOW)) == 0 &&
        S_ISLNK(cur_st.st_mode)) {
      unlinkat(to_dir_fd, temp_name.c_str(), 0);
      errno = ELOOP;
      return false;
    }
  }

  if (renameat(to_dir_fd, temp_name.c_str(), to_dir_fd, to_basename.c_str()) !=
      0) {
    int rename_errno = errno;
    unlinkat(to_dir_fd, temp_name.c_str(), 0);
    errno = rename_errno;
    return false;
  }
  return true;
}

}  // namespace

base::ScopedFD OpenDirNoFollow(const base::FilePath& dir) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  const base::FilePath normalized = dir.StripTrailingSeparators();
  if (normalized.empty() || !normalized.IsAbsolute() ||
      normalized.ReferencesParent() ||
      std::ranges::contains(normalized.GetComponents(),
                            base::FilePath::kCurrentDirectory)) {
    errno = EINVAL;
    return base::ScopedFD();
  }

  // Determine how many trailing components to pin with `O_NOFOLLOW`:
  // - `.../Download Service/Files`: pin `<profile>`, `Download Service`,
  // `Files`
  // - `.../<parent>/Files`: pin `<parent>` and `Files`
  // - otherwise: pin `dir.BaseName()`
  size_t components_to_pin = 1;
  if (base::EqualsCaseInsensitiveASCII(normalized.BaseName().value(),
                                       "Files")) {
    const base::FilePath parent = normalized.DirName();
    if (!parent.empty() && parent != normalized) {
      components_to_pin = 2;
      if (base::EqualsCaseInsensitiveASCII(parent.BaseName().value(),
                                           "Download Service")) {
        const base::FilePath grandparent = parent.DirName();
        if (!grandparent.empty() && grandparent != parent) {
          components_to_pin = 3;
        }
      }
    }
  }

  std::vector<base::FilePath::StringType> trailing;
  base::FilePath anchor = normalized;
  for (size_t i = 0; i < components_to_pin; ++i) {
    const base::FilePath next = anchor.DirName();
    if (next.empty() || next == anchor) {
      break;
    }
    trailing.push_back(anchor.BaseName().value());
    anchor = next;
  }
  if (trailing.empty()) {
    errno = EINVAL;
    return base::ScopedFD();
  }

#if BUILDFLAG(IS_MAC)
  constexpr int kAnchorFlags = O_SEARCH | O_DIRECTORY | O_CLOEXEC;
  constexpr int kStepFlags = O_SEARCH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC;
#else
  constexpr int kAnchorFlags = O_RDONLY | O_DIRECTORY | O_CLOEXEC;
  constexpr int kStepFlags = O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC;
#endif  // BUILDFLAG(IS_MAC)
  base::ScopedFD cur_fd(
      HANDLE_EINTR(open(anchor.value().c_str(), kAnchorFlags)));
  if (!cur_fd.is_valid()) {
    return base::ScopedFD();
  }
  for (auto it = trailing.rbegin(); it != trailing.rend(); ++it) {
    base::ScopedFD next_fd(
        HANDLE_EINTR(openat(cur_fd.get(), it->c_str(), kStepFlags)));
    if (!next_fd.is_valid()) {
      return base::ScopedFD();
    }
    cur_fd = std::move(next_fd);
  }
  return cur_fd;
}

bool ReplaceFileWithPermissionsInDirs(int from_dir_fd,
                                      const base::FilePath& from_basename,
                                      int to_dir_fd,
                                      const base::FilePath& to_basename,
                                      bool reject_existing_symlink) {
  if (from_dir_fd < 0 || to_dir_fd < 0 || !IsValidSingleBasename(to_basename) ||
      !IsValidSingleBasename(from_basename)) {
    errno = EINVAL;
    return false;
  }

  // Open `from_basename` relative to `from_dir_fd` with
  // `O_NOFOLLOW | O_NONBLOCK` so symlinks fail with `ELOOP` and FIFOs do not
  // block the shared download task runner.
  base::ScopedFD from_fd(
      HANDLE_EINTR(openat(from_dir_fd, from_basename.value().c_str(),
                          O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC)));
  if (!from_fd.is_valid()) {
    return false;
  }
  base::stat_wrapper_t from_st = {};
  if (base::File::Fstat(from_fd.get(), &from_st) != 0) {
    return false;
  }
  if (!S_ISREG(from_st.st_mode)) {
    errno = EINVAL;
    return false;
  }

  mode_t target_mode = 0600;
  if (!ResolveTargetPermissionsInDir(to_dir_fd, to_basename.value(),
                                     reject_existing_symlink, &target_mode)) {
    return false;
  }

  if (renameat(from_dir_fd, from_basename.value().c_str(), to_dir_fd,
               to_basename.value().c_str()) == 0) {
    // Guard against source-path TOCTOU swaps between `openat()` and
    // `renameat()` to a symlink or non-regular file. Avoid requiring `st_ino`
    // equality so FUSE/network mounts that regenerate inodes on rename still
    // succeed; `fchmod()` below operates directly on the verified `from_fd`.
    base::stat_wrapper_t after_st = {};
    const bool fstat_ok =
        (HANDLE_EINTR(fstatat(to_dir_fd, to_basename.value().c_str(), &after_st,
                              AT_SYMLINK_NOFOLLOW)) == 0);
    const int fstat_errno = errno;
    if (!fstat_ok || !S_ISREG(after_st.st_mode)) {
      if (fstat_ok && !S_ISDIR(after_st.st_mode)) {
        unlinkat(to_dir_fd, to_basename.value().c_str(), 0);
      }
      errno =
          fstat_ok ? (S_ISLNK(after_st.st_mode) ? ELOOP : EINVAL) : fstat_errno;
      return false;
    }
    // Apply target permissions directly via `from_fd` after `renameat()` so
    // temp files in shared `/tmp` are never widened before the move, and the
    // destination never needs to be reopened by path. On filesystems that do
    // not support POSIX permissions (e.g. FAT/NTFS mounted on POSIX),
    // `fchmod()` fails; this is expected and safe to ignore.
    HANDLE_EINTR(fchmod(from_fd.get(), target_mode));
    return true;
  }

  int rename_errno = errno;
  if (rename_errno == EXDEV) {
    if (CopyFileCrossDeviceNoFollowInDir(std::move(from_fd), to_dir_fd,
                                         to_basename.value(), target_mode,
                                         reject_existing_symlink)) {
      base::stat_wrapper_t cur_from_st = {};
      if (HANDLE_EINTR(fstatat(from_dir_fd, from_basename.value().c_str(),
                               &cur_from_st, AT_SYMLINK_NOFOLLOW)) == 0 &&
          cur_from_st.st_dev == from_st.st_dev &&
          cur_from_st.st_ino == from_st.st_ino) {
        unlinkat(from_dir_fd, from_basename.value().c_str(), 0);
      }
      return true;
    }
    rename_errno = errno;
  }

  errno = rename_errno;
  return false;
}

bool ReplaceFileWithPermissionsInDir(const base::FilePath& from_path,
                                     int to_dir_fd,
                                     const base::FilePath& to_basename,
                                     bool reject_existing_symlink) {
  base::FilePath from_basename = from_path.BaseName();
  if (to_dir_fd < 0 || from_path.EndsWithSeparator() ||
      from_path.ReferencesParent() || !IsValidSingleBasename(to_basename) ||
      !IsValidSingleBasename(from_basename)) {
    errno = EINVAL;
    return false;
  }

  base::ScopedFD from_dir_fd = OpenParentDir(from_path);
  if (!from_dir_fd.is_valid()) {
    return false;
  }

  return ReplaceFileWithPermissionsInDirs(from_dir_fd.get(), from_basename,
                                          to_dir_fd, to_basename,
                                          reject_existing_symlink);
}

bool CopyFileCrossDeviceNoFollowForTesting(const base::FilePath& from_path,
                                           const base::FilePath& to_path,
                                           int target_mode,
                                           bool reject_existing_symlink) {
  base::ScopedFD from_fd(
      HANDLE_EINTR(open(from_path.value().c_str(),
                        O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC)));
  if (!from_fd.is_valid()) {
    return false;
  }
  base::ScopedFD to_dir_fd = OpenParentDir(to_path);
  if (!to_dir_fd.is_valid()) {
    return false;
  }
  return CopyFileCrossDeviceNoFollowInDir(
      std::move(from_fd), to_dir_fd.get(), to_path.BaseName().value(),
      base::checked_cast<mode_t>(target_mode), reject_existing_symlink);
}
#endif  // BUILDFLAG(IS_POSIX)

bool ReplaceFileWithPermissions(const base::FilePath& from_path,
                                const base::FilePath& to_path,
                                bool reject_existing_symlink) {
#if BUILDFLAG(IS_POSIX)
  if (!base::FeatureList::IsEnabled(
          features::kPreventDownloadSymlinkTraversal)) {
    // TODO(crbug.com/533127987): Remove legacy fallback once
    // `kPreventDownloadSymlinkTraversal` is launched.
    // Create an empty file if none exists at `to_path` to ensure that the file
    // permissions are preserved when moving the file.
    if (!base::PathExists(to_path)) {
      if (!base::WriteFile(to_path, "")) {
        return false;
      }
    }

    struct stat st;
    int stat_error = base::File::Stat(to_path, &st);
    bool stat_succeeded = (stat_error == 0);
    if (!base::Move(from_path, to_path)) {
      return false;
    }

    if (stat_succeeded) {
      // On Windows file systems (FAT, NTFS), chmod fails. This is OK.
      chmod(to_path.value().c_str(), st.st_mode);
    }
    return true;
  }

  base::FilePath to_basename = to_path.BaseName();
  if (to_path.EndsWithSeparator() || to_path.ReferencesParent() ||
      !IsValidSingleBasename(to_basename)) {
    errno = EINVAL;
    return false;
  }
  base::ScopedFD to_dir_fd = OpenParentDir(to_path);
  if (!to_dir_fd.is_valid()) {
    return false;
  }
  return ReplaceFileWithPermissionsInDir(from_path, to_dir_fd.get(),
                                         to_basename, reject_existing_symlink);
#else
  // On Windows, base::ReplaceFile preserves ACLs and file attributes. On
  // Fuchsia, file permissions are not supported, so a simple atomic rename
  // via base::ReplaceFile is sufficient.
  return base::ReplaceFile(from_path, to_path, nullptr);
#endif  // BUILDFLAG(IS_POSIX)
}

bool WriteFileAtomicallyWithPermissions(const base::FilePath& path,
                                        base::span<const uint8_t> data) {
  base::FilePath temp_path;
  base::File temp_file =
      base::CreateAndOpenTemporaryFileInDir(path.DirName(), &temp_path);
  if (!temp_file.IsValid()) {
    return false;
  }

  if (!temp_file.WriteAndCheck(0, data)) {
    temp_file.Close();
    base::DeleteFile(temp_path);
    return false;
  }
  temp_file.Close();

  if (!ReplaceFileWithPermissions(temp_path, path)) {
    base::DeleteFile(temp_path);
    return false;
  }

  return true;
}

}  // namespace download
