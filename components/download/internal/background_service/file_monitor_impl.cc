// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/download/internal/background_service/file_monitor_impl.h"

#include <set>

#include "base/debug/alias.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/stl_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/threading/scoped_blocking_call.h"
#include "build/build_config.h"
#include "components/download/internal/background_service/file_monitor.h"
#include "components/download/internal/background_service/stats.h"

#if BUILDFLAG(IS_POSIX)
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <memory>
#include <string>
#include <string_view>

#include "base/files/scoped_file.h"
#include "base/posix/eintr_wrapper.h"
#if BUILDFLAG(IS_CHROMEOS)
#include <grp.h>

#include <vector>
#endif  // BUILDFLAG(IS_CHROMEOS)
#else
#include "base/files/file_enumerator.h"
#endif  // BUILDFLAG(IS_POSIX)

namespace download {

namespace {

#if BUILDFLAG(IS_POSIX)
struct CloseDir {
  void operator()(DIR* dir) const { IGNORE_EINTR(closedir(dir)); }
};

using DirStream = std::unique_ptr<DIR, CloseDir>;

DirStream OpenDirStreamFromFd(int dir_fd) {
  int dup_fd = HANDLE_EINTR(fcntl(dir_fd, F_DUPFD_CLOEXEC, 0));
  if (dup_fd < 0) {
    return nullptr;
  }
  DIR* raw_dir = fdopendir(dup_fd);
  if (!raw_dir) {
    IGNORE_EINTR(close(dup_fd));
    return nullptr;
  }
  rewinddir(raw_dir);
  return DirStream(raw_dir);
}

base::ScopedFD OpenParentDirNoFollow(const base::FilePath& dir_path) {
  const base::FilePath stripped = dir_path.StripTrailingSeparators();
  if (stripped.empty()) {
    errno = EINVAL;
    return base::ScopedFD();
  }
  const base::FilePath parent = stripped.DirName();
  if (parent.empty() || parent == stripped) {
    errno = EINVAL;
    return base::ScopedFD();
  }
  return base::ScopedFD(
      HANDLE_EINTR(open(parent.value().c_str(),
                        O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)));
}

std::string GetValidatedBaseName(const base::FilePath& dir_path) {
  const std::string base_name = dir_path.BaseName().value();
  if (base_name.empty() || base_name == base::FilePath::kCurrentDirectory ||
      base_name == base::FilePath::kParentDirectory ||
      base_name.find('/') != std::string::npos) {
    return std::string();
  }
  return base_name;
}

base::ScopedFD OpenDownloadDirNoFollow(const base::FilePath& dir_path) {
  base::ScopedFD parent_fd = OpenParentDirNoFollow(dir_path);
  if (!parent_fd.is_valid()) {
    return base::ScopedFD();
  }
  const std::string base_name = GetValidatedBaseName(dir_path);
  if (base_name.empty()) {
    errno = EINVAL;
    return base::ScopedFD();
  }
  return base::ScopedFD(
      HANDLE_EINTR(openat(parent_fd.get(), base_name.c_str(),
                          O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)));
}

bool RemoveChildSymlinksInDirFd(int dir_fd) {
  DirStream dir_stream = OpenDirStreamFromFd(dir_fd);
  if (!dir_stream) {
    return false;
  }
  while (true) {
    errno = 0;
    const dirent* const entry = readdir(dir_stream.get());
    if (!entry) {
      return errno == 0;
    }
    const std::string_view name(entry->d_name);
    if (name == "." || name == "..") {
      continue;
    }
    struct stat child_st;
    if (HANDLE_EINTR(fstatat(dir_fd, entry->d_name, &child_st,
                             AT_SYMLINK_NOFOLLOW)) != 0) {
      if (errno == ENOENT) {
        continue;
      }
      return false;
    }
    if (S_ISLNK(child_st.st_mode) && unlinkat(dir_fd, entry->d_name, 0) != 0 &&
        errno != ENOENT) {
      return false;
    }
  }
}

bool ApplyChromeOsPermissions([[maybe_unused]] int dir_fd) {
#if BUILDFLAG(IS_CHROMEOS)
  // System daemons on ChromeOS may run as a user different than the Chrome
  // process but need to access files under the directory created here.
  // Grant execute permission on the created directory to group and other users,
  // and grant read access to the chronos-access group.
  if (HANDLE_EINTR(fchmod(dir_fd, S_IRWXU | S_IRGRP | S_IXGRP | S_IXOTH)) !=
      0) {
    return false;
  }
  struct group grp;
  struct group* result = nullptr;
  std::vector<char> buffer(16384);
  getgrnam_r("chronos-access", &grp, buffer.data(), buffer.size(), &result);
  // Ignoring as the group might not exist in tests.
  if (result) {
    return HANDLE_EINTR(fchown(dir_fd, -1, grp.gr_gid)) == 0;
  }
#endif  // BUILDFLAG(IS_CHROMEOS)
  return true;
}

base::ScopedFD OpenOrCreateParentDirNoFollow(const base::FilePath& dir_path) {
  base::ScopedFD parent_fd = OpenParentDirNoFollow(dir_path);
  if (parent_fd.is_valid()) {
    return parent_fd;
  }
  if (errno != ENOENT) {
    if (errno != ELOOP && errno != EINVAL) {
      stats::LogsFileDirectoryCreationError(
          base::File::OSErrorToFileError(errno));
    }
    return base::ScopedFD();
  }
  const base::FilePath parent = dir_path.StripTrailingSeparators().DirName();
  if (base::IsLink(parent)) {
    return base::ScopedFD();
  }
  base::File::Error error = base::File::Error::FILE_OK;
  if (!base::CreateDirectoryAndGetError(parent, &error)) {
    stats::LogsFileDirectoryCreationError(error);
    return base::ScopedFD();
  }
  parent_fd = OpenParentDirNoFollow(dir_path);
  if (!parent_fd.is_valid() && errno != ELOOP) {
    stats::LogsFileDirectoryCreationError(
        base::File::OSErrorToFileError(errno));
  }
  return parent_fd;
}

// Creates the download directory if it doesn't exist, replacing any
// non-directory entry (file or symlink) occupying `dir_path` and removing any
// child symlinks directly inside it using FD-relative syscalls.
bool InitializeAndCreateDownloadDirectory(const base::FilePath& dir_path) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  const std::string base_name = GetValidatedBaseName(dir_path);
  if (dir_path.empty() || base_name.empty()) {
    return false;
  }

  base::ScopedFD parent_fd = OpenOrCreateParentDirNoFollow(dir_path);
  if (!parent_fd.is_valid()) {
    return false;
  }

  struct stat st;
  if (HANDLE_EINTR(fstatat(parent_fd.get(), base_name.c_str(), &st,
                           AT_SYMLINK_NOFOLLOW)) == 0) {
    // Match the non-POSIX path by replacing any blocking file or symlink at
    // `dir_path` with the download directory.
    if (!S_ISDIR(st.st_mode) &&
        unlinkat(parent_fd.get(), base_name.c_str(), 0) != 0 &&
        errno != ENOENT) {
      return false;
    }
  } else if (errno != ENOENT) {
    return false;
  }

  if (mkdirat(parent_fd.get(), base_name.c_str(), 0700) != 0 &&
      errno != EEXIST) {
    stats::LogsFileDirectoryCreationError(
        base::File::OSErrorToFileError(errno));
    return false;
  }

  base::ScopedFD dir_fd(
      HANDLE_EINTR(openat(parent_fd.get(), base_name.c_str(),
                          O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)));
  if (!dir_fd.is_valid()) {
    stats::LogsFileDirectoryCreationError(
        base::File::OSErrorToFileError(errno));
    return false;
  }

  if (!RemoveChildSymlinksInDirFd(dir_fd.get())) {
    return false;
  }

  return ApplyChromeOsPermissions(dir_fd.get());
}

void GetFilesInDirectory(const base::FilePath& directory,
                         std::set<base::FilePath>& paths_out) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  base::ScopedFD dir_fd = OpenDownloadDirNoFollow(directory);
  if (!dir_fd.is_valid()) {
    return;
  }
  DirStream dir_stream = OpenDirStreamFromFd(dir_fd.get());
  if (!dir_stream) {
    return;
  }

  while (true) {
    errno = 0;
    const dirent* const entry = readdir(dir_stream.get());
    if (!entry) {
      break;
    }
    const std::string_view name(entry->d_name);
    if (name == "." || name == "..") {
      continue;
    }
    struct stat st;
    if (HANDLE_EINTR(fstatat(dir_fd.get(), entry->d_name, &st,
                             AT_SYMLINK_NOFOLLOW)) != 0 ||
        S_ISDIR(st.st_mode)) {
      continue;
    }
    paths_out.insert(directory.Append(name));
  }
}
#else

bool HasValidNonLinkParent(const base::FilePath& dir_path) {
  if (dir_path.empty()) {
    return false;
  }
  const base::FilePath parent = dir_path.DirName();
  return !parent.empty() && parent != dir_path && !base::IsLink(parent);
}

// Creates the download directory if it doesn't exist and removes any symbolic
// links or reparse points on or directly inside the directory.
bool InitializeAndCreateDownloadDirectory(const base::FilePath& dir_path) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  if (!HasValidNonLinkParent(dir_path)) {
    return false;
  }
  if ((base::IsLink(dir_path) ||
       (base::PathExists(dir_path) && !base::DirectoryExists(dir_path))) &&
      !base::DeleteFile(dir_path)) {
    return false;
  }

  // Create the download directory.
  bool success = base::DirectoryExists(dir_path);
  if (!success) {
    base::File::Error error = base::File::Error::FILE_OK;
    success = base::CreateDirectoryAndGetError(dir_path, &error);
    if (!success) {
      stats::LogsFileDirectoryCreationError(error);
    }
  }
  if (success) {
    if (!HasValidNonLinkParent(dir_path) || base::IsLink(dir_path)) {
      return false;
    }
    base::FileEnumerator enumerator(
        dir_path, /*recursive=*/false, base::FileEnumerator::NAMES_ONLY, {},
        base::FileEnumerator::FolderSearchPolicy::ALL,
        base::FileEnumerator::ErrorPolicy::STOP_ENUMERATION);
    for (base::FilePath entry_path = enumerator.Next();
         !entry_path.value().empty(); entry_path = enumerator.Next()) {
      if (base::IsLink(entry_path) && !base::DeleteFile(entry_path)) {
        return false;
      }
    }
    success = enumerator.GetError() == base::File::FILE_OK;
  }
  return success;
}

void GetFilesInDirectory(const base::FilePath& directory,
                         std::set<base::FilePath>& paths_out) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  if (!HasValidNonLinkParent(directory) || base::IsLink(directory)) {
    return;
  }
  base::FileEnumerator file_enumerator(directory, /*recursive=*/false,
                                       base::FileEnumerator::NAMES_ONLY);

  for (base::FilePath path = file_enumerator.Next(); !path.value().empty();
       path = file_enumerator.Next()) {
    if (!base::IsLink(path) && base::DirectoryExists(path)) {
      continue;
    }
    paths_out.insert(path);
  }
}
#endif  // BUILDFLAG(IS_POSIX)

void DeleteFilesOnFileThread(const base::FilePath& directory,
                             const std::set<base::FilePath>& paths,
                             stats::FileCleanupReason reason) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  int num_delete_attempted = 0;
  int num_delete_failed = 0;
  int num_delete_by_external = 0;
  int num_files = paths.size();
  // Lock variables on the stack for investigating https://crbug.com/1428815
  base::debug::Alias(&num_files);
  base::debug::Alias(&num_delete_attempted);

#if BUILDFLAG(IS_POSIX)
  if (!paths.empty()) {
    if (base::ScopedFD dir_fd = OpenDownloadDirNoFollow(directory);
        dir_fd.is_valid()) {
      for (const base::FilePath& path : paths) {
        if (!IsPathInDownloadDirectory(
                directory, path, /*enforce_windows_filename_rules=*/false)) {
          continue;
        }

        const std::string name = path.BaseName().value();
        struct stat st;
        if (HANDLE_EINTR(fstatat(dir_fd.get(), name.c_str(), &st,
                                 AT_SYMLINK_NOFOLLOW)) != 0) {
          if (errno == ENOENT) {
            num_delete_by_external++;
          } else {
            num_delete_attempted++;
            num_delete_failed++;
          }
          continue;
        }
        if (S_ISDIR(st.st_mode)) {
          continue;
        }

        if (unlinkat(dir_fd.get(), name.c_str(), 0) != 0) {
          if (errno == ENOENT) {
            num_delete_by_external++;
          } else {
            num_delete_attempted++;
            num_delete_failed++;
          }
        } else {
          num_delete_attempted++;
        }
      }
    }
  }
#else
  base::FilePath canonical_dir;
  if (!paths.empty() && HasValidNonLinkParent(directory) &&
      !base::IsLink(directory) &&
      base::NormalizeFilePath(directory, &canonical_dir)) {
    for (const base::FilePath& path : paths) {
      if (!IsPathInDownloadDirectory(
              directory, path, /*enforce_windows_filename_rules=*/false)) {
        continue;
      }

      const bool is_link = base::IsLink(path);
      if (!is_link && !base::PathExists(path)) {
        num_delete_by_external++;
        continue;
      }
      if (!is_link && base::DirectoryExists(path)) {
        continue;
      }

      // Narrow directory-swap TOCTOU before `base::DeleteFile()`.
      base::FilePath canonical_parent;
      if (!base::NormalizeFilePath(path.DirName(), &canonical_parent) ||
          canonical_parent != canonical_dir) {
        continue;
      }

      num_delete_attempted++;
      if (!base::DeleteFile(path)) {
        num_delete_failed++;
      }
    }
  }
#endif  // BUILDFLAG(IS_POSIX)

  stats::LogFileCleanupStatus(reason, num_delete_attempted - num_delete_failed,
                              num_delete_failed, num_delete_by_external);
}

void DeleteUnknownFilesOnFileThread(
    const base::FilePath& directory,
    const std::set<base::FilePath>& download_file_paths) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  std::set<base::FilePath> files_in_dir;
  GetFilesInDirectory(directory, files_in_dir);

  std::set<base::FilePath> files_to_remove =
      base::STLSetDifference<std::set<base::FilePath>>(files_in_dir,
                                                       download_file_paths);
  DeleteFilesOnFileThread(directory, files_to_remove,
                          stats::FileCleanupReason::UNKNOWN);
}

bool HardRecoverOnFileThread(const base::FilePath& directory) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  std::set<base::FilePath> files_in_dir;
  GetFilesInDirectory(directory, files_in_dir);
  DeleteFilesOnFileThread(directory, files_in_dir,
                          stats::FileCleanupReason::HARD_RECOVERY);
  return InitializeAndCreateDownloadDirectory(directory);
}

}  // namespace

bool IsPathInDownloadDirectory(
    const base::FilePath& download_dir,
    const base::FilePath& path,
    [[maybe_unused]] bool enforce_windows_filename_rules) {
  if (download_dir.empty() || path.empty() || path.EndsWithSeparator()) {
    return false;
  }
  base::FilePath normalized_dir =
      download_dir.NormalizePathSeparators().StripTrailingSeparators();
  base::FilePath normalized_path = path.NormalizePathSeparators();
  if (normalized_dir.empty() || normalized_dir.ReferencesParent() ||
      normalized_path.ReferencesParent()) {
    return false;
  }
  base::FilePath relative;
  if (!normalized_dir.AppendRelativePath(normalized_path, &relative)) {
    return false;
  }
  const base::FilePath::StringType& name = relative.value();
  // Reject `/dir/./file` segments that `AppendRelativePath()` normalizes away.
  if (name.empty() || relative.BaseName() != relative ||
      name == base::FilePath::kCurrentDirectory ||
      normalized_path.DirName().BaseName().value() ==
          base::FilePath::kCurrentDirectory) {
    return false;
  }
#if !BUILDFLAG(IS_WIN)
  if (!enforce_windows_filename_rules) {
    return true;
  }
#endif  // !BUILDFLAG(IS_WIN)
  return name.back() != FILE_PATH_LITERAL('.') &&
         name.back() != FILE_PATH_LITERAL(' ') &&
         name.find_first_of(FILE_PATH_LITERAL("*?:")) ==
             base::FilePath::StringType::npos &&
         !base::IsReservedNameOnWindows(name);
}

FileMonitorImpl::FileMonitorImpl(
    const base::FilePath& download_file_dir,
    const scoped_refptr<base::SequencedTaskRunner>& file_thread_task_runner)
    : download_file_dir_(download_file_dir.StripTrailingSeparators()),
      file_thread_task_runner_(file_thread_task_runner) {}

FileMonitorImpl::~FileMonitorImpl() = default;

void FileMonitorImpl::Initialize(InitCallback callback) {
  file_thread_task_runner_->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(&InitializeAndCreateDownloadDirectory, download_file_dir_),
      std::move(callback));
}

void FileMonitorImpl::DeleteUnknownFiles(
    const Model::EntryList& known_entries,
    const std::vector<DriverEntry>& known_driver_entries,
    base::OnceClosure completion_callback) {
  std::set<base::FilePath> download_file_paths;
  for (Entry* entry : known_entries) {
    download_file_paths.insert(entry->target_file_path);
  }

  for (const DriverEntry& driver_entry : known_driver_entries) {
    download_file_paths.insert(driver_entry.current_file_path);
  }

  file_thread_task_runner_->PostTaskAndReply(
      FROM_HERE,
      base::BindOnce(&DeleteUnknownFilesOnFileThread, download_file_dir_,
                     download_file_paths),
      std::move(completion_callback));
}

void FileMonitorImpl::CleanupFilesForCompletedEntries(
    const Model::EntryList& entries,
    base::OnceClosure completion_callback) {
  std::set<base::FilePath> files_to_remove;
  for (auto* entry : entries) {
    files_to_remove.insert(entry->target_file_path);

    // TODO(xingliu): Consider logs life time after the file being deleted on
    // the file thread.
    stats::LogFileLifeTime(base::Time::Now() - entry->completion_time);
  }

  file_thread_task_runner_->PostTaskAndReply(
      FROM_HERE,
      base::BindOnce(&DeleteFilesOnFileThread, download_file_dir_,
                     files_to_remove, stats::FileCleanupReason::TIMEOUT),
      std::move(completion_callback));
}

void FileMonitorImpl::DeleteFiles(
    const std::set<base::FilePath>& files_to_remove,
    stats::FileCleanupReason reason) {
  file_thread_task_runner_->PostTask(
      FROM_HERE, base::BindOnce(&DeleteFilesOnFileThread, download_file_dir_,
                                files_to_remove, reason));
}

void FileMonitorImpl::HardRecover(InitCallback callback) {
  file_thread_task_runner_->PostTaskAndReplyWithResult(
      FROM_HERE, base::BindOnce(&HardRecoverOnFileThread, download_file_dir_),
      std::move(callback));
}

}  // namespace download
