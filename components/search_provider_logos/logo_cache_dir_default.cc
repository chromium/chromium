// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <utility>

#include "base/check.h"
#include "base/files/file.h"
#include "base/files/file_util.h"
#include "base/files/scoped_file.h"
#include "components/search_provider_logos/logo_cache_dir.h"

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
  const base::FilePath dir_path = cache_directory.StripTrailingSeparators();
  if (IsCacheDirectoryOrParentLink(dir_path)) {
    return LogoCacheDir();
  }
  if (!base::DirectoryExists(dir_path)) {
    // `base::CreateDirectory()` succeeds if `dir_path` is a link to an existing
    // directory, so re-check after it runs.
    if (!create_if_missing || !base::CreateDirectory(dir_path) ||
        IsCacheDirectoryOrParentLink(dir_path)) {
      return LogoCacheDir();
    }
  }
  return LogoCacheDir(dir_path);
}

LogoCacheDir::LogoCacheDir() = default;
LogoCacheDir::LogoCacheDir(base::FilePath dir_path)
    : dir_path_(std::move(dir_path)) {}
LogoCacheDir::LogoCacheDir(LogoCacheDir&&) noexcept = default;
LogoCacheDir& LogoCacheDir::operator=(LogoCacheDir&&) noexcept = default;
LogoCacheDir::~LogoCacheDir() = default;

bool LogoCacheDir::IsValid() const {
  return !dir_path_.empty();
}

bool LogoCacheDir::ReadFile(const base::FilePath::CharType* file_name,
                            std::string* contents) const {
  CHECK(IsValid());
  base::FilePath file_path = dir_path_.Append(file_name);
  // Best-effort pre-check: FLAG_NO_FOLLOW is ignored on Windows.
  if (base::IsLink(file_path)) {
    return false;
  }
  base::File file(file_path, base::File::FLAG_OPEN | base::File::FLAG_READ |
                                 base::File::FLAG_NO_FOLLOW);
  if (!file.IsValid()) {
    return false;
  }
  base::File::Info info;
  if (!file.GetInfo(&info) || info.is_directory || info.is_symbolic_link) {
    return false;
  }
  base::ScopedFILE stream(base::FileToFILE(std::move(file), "rb"));
  return stream && base::ReadStreamToString(stream.get(), contents);
}

bool LogoCacheDir::WriteFile(const base::FilePath::CharType* file_name,
                             base::span<const uint8_t> data) {
  CHECK(IsValid());
  // Delete any existing entry first so neither a symlink nor a hard link at
  // `file_name` can be followed or have its target truncated, then create a
  // fresh file exclusively.
  if (!RemoveFile(file_name)) {
    return false;
  }
  base::FilePath file_path = dir_path_.Append(file_name);
  base::File file(file_path, base::File::FLAG_CREATE | base::File::FLAG_WRITE |
                                 base::File::FLAG_NO_FOLLOW);
  if (!file.IsValid()) {
    return false;
  }
  if (!file.WriteAndCheck(0, data)) {
    file.Close();
    base::DeleteFile(file_path);
    return false;
  }
  return true;
}

bool LogoCacheDir::RemoveFile(const base::FilePath::CharType* file_name) {
  CHECK(IsValid());
  return base::DeleteFile(dir_path_.Append(file_name));
}

}  // namespace search_provider_logos
