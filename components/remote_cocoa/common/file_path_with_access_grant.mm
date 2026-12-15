// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/remote_cocoa/common/file_path_with_access_grant.h"

#import <Foundation/Foundation.h>
#include <stdint.h>

#include <utility>
#include <vector>

#include "base/apple/foundation_util.h"
#include "base/byte_size.h"
#include "base/check_is_test.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/logging.h"
#include "base/no_destructor.h"
#include "base/strings/sys_string_conversions.h"

namespace remote_cocoa {

namespace {

base::RepeatingCallback<void(const base::FilePath&)>&
GetAcquireAccessCallbackForTesting() {
  static base::NoDestructor<
      base::RepeatingCallback<void(const base::FilePath&)>>
      callback;
  return *callback;
}

}  // namespace

BASE_FEATURE(kMacAppShimFileAccessGrants, base::FEATURE_ENABLED_BY_DEFAULT);

FilePathWithAccessGrant::FilePathWithAccessGrant() = default;

FilePathWithAccessGrant::FilePathWithAccessGrant(base::FilePath path)
    : path_(std::move(path)) {}

FilePathWithAccessGrant::FilePathWithAccessGrant(
    base::FilePath path,
    std::vector<uint8_t> access_grant)
    : path_(std::move(path)), access_grant_(std::move(access_grant)) {}

FilePathWithAccessGrant::FilePathWithAccessGrant(
    const FilePathWithAccessGrant&) = default;
FilePathWithAccessGrant& FilePathWithAccessGrant::operator=(
    const FilePathWithAccessGrant&) = default;
FilePathWithAccessGrant::FilePathWithAccessGrant(
    FilePathWithAccessGrant&&) noexcept = default;
FilePathWithAccessGrant& FilePathWithAccessGrant::operator=(
    FilePathWithAccessGrant&&) noexcept = default;
FilePathWithAccessGrant::~FilePathWithAccessGrant() = default;

// static
FilePathWithAccessGrant FilePathWithAccessGrant::CreateWithAccessGrant(
    base::FilePath path) {
  if (!base::FeatureList::IsEnabled(kMacAppShimFileAccessGrants) ||
      path.empty() || !path.IsAbsolute()) {
    return FilePathWithAccessGrant(std::move(path));
  }

  @autoreleasepool {
    NSURL* url = base::apple::FilePathToNSURL(path);
    if (!url) {
      return FilePathWithAccessGrant(std::move(path));
    }

    NSError* error = nil;
    // Plain (non-security-scoped) NSURL bookmarks embed a kernel-signed
    // `com.apple.app-sandbox.read-write` token that resolves across distinct
    // unsandboxed `.app` bundles (app shim -> Chrome browser) and stamps the
    // receiver into `com.apple.macl`. Security-scoped bookmarks
    // (`NSURLBookmarkCreationWithSecurityScope`) are bound to the creating
    // app's code identity and fail to resolve cross-app.
    NSData* data = [url bookmarkDataWithOptions:0
                 includingResourceValuesForKeys:nil
                                  relativeToURL:nil
                                          error:&error];
    if (!data || data.length == 0 ||
        data.length > kMaxFileAccessGrantSize.InBytes()) {
      DVLOG(1) << "Failed to create macOS file access grant for " << path
               << ": " << base::SysNSStringToUTF8(error.localizedDescription);
      return FilePathWithAccessGrant(std::move(path));
    }

    return FilePathWithAccessGrant(
        std::move(path), base::ToVector(base::apple::NSDataToSpan(data)));
  }
}

// static
FilePathWithAccessGrant
FilePathWithAccessGrant::CreateWithRawAccessGrantForTesting(
    base::FilePath path,
    std::vector<uint8_t> access_grant) {
  return FilePathWithAccessGrant(std::move(path), std::move(access_grant));
}

// static
void FilePathWithAccessGrant::SetAcquireAccessCallbackForTesting(  // IN-TEST
    base::RepeatingCallback<void(const base::FilePath&)> callback) {
  GetAcquireAccessCallbackForTesting() = std::move(callback);  // IN-TEST
}

bool FilePathWithAccessGrant::AcquireAccess() const {
  if (access_grant_.empty() ||
      !base::FeatureList::IsEnabled(kMacAppShimFileAccessGrants)) {
    return false;
  }

  if (auto& callback = GetAcquireAccessCallbackForTesting()) {  // IN-TEST
    CHECK_IS_TEST();
    callback.Run(path_);
  }

  @autoreleasepool {
    NSData* data = [NSData dataWithBytes:access_grant_.data()
                                  length:access_grant_.size()];
    NSError* error = nil;
    // `WithoutUI | WithoutMounting` prevents volume mounts or UI prompts, and
    // `WithoutImplicitStartAccessing` avoids retaining an implicit security-
    // scoped resource reference while still stamping this process into
    // `com.apple.macl`. Discard the resolved `NSURL` so `path_` is never
    // rewritten (e.g., for symlinks).
    constexpr NSURLBookmarkResolutionOptions kOptions =
        NSURLBookmarkResolutionWithoutUI |
        NSURLBookmarkResolutionWithoutMounting |
        NSURLBookmarkResolutionWithoutImplicitStartAccessing;
    NSURL* resolved = [NSURL URLByResolvingBookmarkData:data
                                                options:kOptions
                                          relativeToURL:nil
                                    bookmarkDataIsStale:nil
                                                  error:&error];
    if (!resolved) {
      DVLOG(1) << "Failed to acquire macOS file access grant for " << path_
               << ": " << base::SysNSStringToUTF8(error.localizedDescription);
      return false;
    }
    return true;
  }
}

std::vector<FilePathWithAccessGrant> CreateFilePathsWithAccessGrants(
    base::span<const base::FilePath> paths) {
  std::vector<FilePathWithAccessGrant> result;
  result.reserve(paths.size());
  for (const base::FilePath& path : paths) {
    result.push_back(FilePathWithAccessGrant::CreateWithAccessGrant(path));
  }
  return result;
}

std::vector<FilePathWithAccessGrant> WrapFilePathsWithoutAccessGrants(
    base::span<const base::FilePath> paths) {
  std::vector<FilePathWithAccessGrant> result;
  result.reserve(paths.size());
  for (const base::FilePath& path : paths) {
    result.emplace_back(path);
  }
  return result;
}

std::vector<base::FilePath> AcquireAccessAndExtractFilePaths(
    base::span<const FilePathWithAccessGrant> files) {
  std::vector<base::FilePath> result;
  result.reserve(files.size());
  for (const FilePathWithAccessGrant& file : files) {
    file.AcquireAccess();
    result.push_back(file.path_without_acquiring_access());
  }
  return result;
}

}  // namespace remote_cocoa
