// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/search_provider_logos/logo_cache_dir.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <utility>

#include "base/check.h"
#include "base/files/file.h"
#include "base/files/file_util.h"
#include "base/files/scoped_file.h"
#include "base/posix/eintr_wrapper.h"
#include "base/threading/scoped_blocking_call.h"

namespace search_provider_logos {

namespace {

bool IsCacheDirectoryOrParentLink(const base::FilePath& cache_directory) {
  return cache_directory.empty() || base::IsLink(cache_directory) ||
         base::IsLink(cache_directory.DirName());
}

}  // namespace

// static
LogoCacheDir LogoCacheDir::Open(const base::FilePath& cache_directory,
                                bool create_if_missing) {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  const base::FilePath dir_path = cache_directory.StripTrailingSeparators();
  if (IsCacheDirectoryOrParentLink(dir_path)) {
    return LogoCacheDir();
  }

  constexpr int kOpenDirFlags = O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC;
  base::ScopedFD dir_fd(
      HANDLE_EINTR(open(dir_path.value().c_str(), kOpenDirFlags)));
  if (dir_fd.is_valid()) {
    return LogoCacheDir(std::move(dir_fd));
  }

  if (!create_if_missing || errno != ENOENT) {
    return LogoCacheDir();
  }

  // `base::CreateDirectory()` succeeds if `dir_path` was replaced with a
  // symlink to an existing directory, so re-verify and open with O_NOFOLLOW.
  if (!base::CreateDirectory(dir_path) ||
      IsCacheDirectoryOrParentLink(dir_path)) {
    return LogoCacheDir();
  }

  return LogoCacheDir(base::ScopedFD(
      HANDLE_EINTR(open(dir_path.value().c_str(), kOpenDirFlags))));
}

LogoCacheDir::LogoCacheDir() = default;
LogoCacheDir::LogoCacheDir(base::ScopedFD dir_fd)
    : dir_fd_(std::move(dir_fd)) {}
LogoCacheDir::LogoCacheDir(LogoCacheDir&&) noexcept = default;
LogoCacheDir& LogoCacheDir::operator=(LogoCacheDir&&) noexcept = default;
LogoCacheDir::~LogoCacheDir() = default;

bool LogoCacheDir::IsValid() const {
  return dir_fd_.is_valid();
}

bool LogoCacheDir::ReadFile(const base::FilePath::CharType* file_name,
                            std::string* contents) const {
  CHECK(IsValid());
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  // O_NONBLOCK prevents blocking if a FIFO was planted at `file_name`.
  base::ScopedFD fd(
      HANDLE_EINTR(openat(dir_fd_.get(), file_name,
                          O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC)));
  if (!fd.is_valid()) {
    return false;
  }

  base::stat_wrapper_t st;
  if (base::File::Fstat(fd.get(), &st) != 0 || !S_ISREG(st.st_mode)) {
    return false;
  }

  base::File file(std::move(fd));
  base::ScopedFILE stream(base::FileToFILE(std::move(file), "rb"));
  return stream && base::ReadStreamToString(stream.get(), contents);
}

bool LogoCacheDir::WriteFile(const base::FilePath::CharType* file_name,
                             base::span<const uint8_t> data) {
  CHECK(IsValid());
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  // Unlink any existing entry first so neither a symlink nor a hard link at
  // `file_name` can be followed or have its target truncated.
  if (!RemoveFile(file_name)) {
    return false;
  }

  base::ScopedFD fd(
      HANDLE_EINTR(openat(dir_fd_.get(), file_name,
                          O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC,
                          S_IRUSR | S_IWUSR)));
  if (!fd.is_valid()) {
    return false;
  }

  base::File file(std::move(fd));
  if (!file.WriteAndCheck(0, data)) {
    file.Close();
    RemoveFile(file_name);
    return false;
  }
  return true;
}

bool LogoCacheDir::RemoveFile(const base::FilePath::CharType* file_name) {
  CHECK(IsValid());
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::MAY_BLOCK);
  return unlinkat(dir_fd_.get(), file_name, 0) == 0 || errno == ENOENT;
}

}  // namespace search_provider_logos
