// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SEARCH_PROVIDER_LOGOS_LOGO_CACHE_DIR_H_
#define COMPONENTS_SEARCH_PROVIDER_LOGOS_LOGO_CACHE_DIR_H_

#include <stdint.h>

#include <string>

#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "build/build_config.h"

#if BUILDFLAG(IS_POSIX)
#include "base/files/scoped_file.h"
#endif

namespace search_provider_logos {

// Scoped handle to the logo cache directory that avoids following symbolic
// links or truncating hard-link targets. On POSIX, opens the directory once
// with O_DIRECTORY | O_NOFOLLOW and performs all file operations relative to
// that descriptor to prevent directory-swap TOCTOU races.
class LogoCacheDir {
 public:
  // Opens `cache_directory` without following symbolic links, creating it first
  // when `create_if_missing` is true. Returns an invalid handle if the path is
  // empty, missing (when not creating), or traverses a symlinked cache or
  // parent directory.
  static LogoCacheDir Open(const base::FilePath& cache_directory,
                           bool create_if_missing);

  LogoCacheDir();
  LogoCacheDir(LogoCacheDir&&) noexcept;
  LogoCacheDir& operator=(LogoCacheDir&&) noexcept;
  LogoCacheDir(const LogoCacheDir&) = delete;
  LogoCacheDir& operator=(const LogoCacheDir&) = delete;
  ~LogoCacheDir();

  // Returns whether this handle refers to an opened cache directory.
  bool IsValid() const;

  // Reads the regular file `file_name` (non-null) into `contents` (non-null)
  // without following symbolic links. Returns true on success.
  bool ReadFile(const base::FilePath::CharType* file_name,
                std::string* contents) const;

  // Replaces `file_name` (non-null) with a newly created regular file
  // containing `data` without following symbolic links or truncating hard-link
  // targets. Returns true on success.
  bool WriteFile(const base::FilePath::CharType* file_name,
                 base::span<const uint8_t> data);

  // Unlinks `file_name` (non-null) inside the cache directory. Returns true if
  // the entry was removed or did not exist.
  bool RemoveFile(const base::FilePath::CharType* file_name);

 private:
#if BUILDFLAG(IS_POSIX)
  explicit LogoCacheDir(base::ScopedFD dir_fd);
  base::ScopedFD dir_fd_;
#else
  explicit LogoCacheDir(base::FilePath dir_path);
  base::FilePath dir_path_;
#endif
};

}  // namespace search_provider_logos

#endif  // COMPONENTS_SEARCH_PROVIDER_LOGOS_LOGO_CACHE_DIR_H_
