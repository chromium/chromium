// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SHARED_MODEL_UTILS_RUST_UNZIPPER_H_
#define IOS_CHROME_BROWSER_SHARED_MODEL_UTILS_RUST_UNZIPPER_H_

#import <Foundation/Foundation.h>

#import <cstdint>
#import <optional>

#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"

extern const NSErrorDomain kRustUnzipperErrorDomain;

// Error codes for `kRustUnzipperErrorDomain`.
enum class RustUnzipperErrorCode : NSInteger {
  kEmptyData = -1,
  kOpenArchive = 1,
  kReadFile = 2,
  kLimitExceeded = 3,
};

// A struct to hold the result of the unzip operation.
struct UnzipResultData {
  /// On success, this will be an array of `NSData` objects, with each object
  /// representing the contents of an unzipped file.
  /// On failure, this will be `nil`.
  NSArray<NSData*>* unzipped_files = nil;
  /// On failure, this will contain an `NSError` object with details about why
  /// the operation failed.
  /// On success, this will be `nil`.
  NSError* error = nil;
};

// Unzips `data` asynchronously, invoking `callback` on the calling sequence.
// When `max_bytes` is set (must be greater than 0), caps compressed archive
// bytes, cumulative inflated bytes, and archive entry/file counts; pass
// `std::nullopt` to disable limits.
void UnzipData(NSData* data,
               std::optional<uint64_t> max_bytes,
               base::OnceCallback<void(UnzipResultData)> callback);

#endif  // IOS_CHROME_BROWSER_SHARED_MODEL_UTILS_RUST_UNZIPPER_H_
