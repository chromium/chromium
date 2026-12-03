// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/composebox/coordinator/composebox_drag_and_drop_helper.h"

#import <utility>

#import "base/apple/foundation_util.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "base/logging.h"
#import "base/strings/sys_string_conversions.h"
#import "base/task/bind_post_task.h"
#import "ios/chrome/browser/composebox/coordinator/composebox_constants.h"
#import "ios/chrome/browser/shared/model/utils/mime_type_util.h"

namespace {

// Reads a dropped file into memory inside the `NSItemProvider` background
// completion handler so no temporary copy needs to be persisted on disk.
ComposeboxDroppedFileResult ReadDroppedFile(bool is_pdf,
                                            NSURL* url,
                                            NSError* error) {
  ComposeboxDroppedFileResult result;
  if (error || !url || !url.isFileURL) {
    return result;
  }

  NSDictionary<NSURLResourceKey, id>* values = [url resourceValuesForKeys:@[
    NSURLIsRegularFileKey,
    NSURLFileSizeKey,
    NSURLContentTypeKey,
  ]
                                                                    error:nil];
  NSNumber* is_regular_file =
      base::apple::ObjCCast<NSNumber>(values[NSURLIsRegularFileKey]);
  if (!is_regular_file.boolValue) {
    return result;
  }

  NSNumber* file_size =
      base::apple::ObjCCast<NSNumber>(values[NSURLFileSizeKey]);
  if (file_size && file_size.unsignedLongLongValue > kMaxFileAttachmentSize) {
    result.status = ComposeboxDroppedFileStatus::kTooLarge;
    return result;
  }

  NSError* read_error = nil;
  NSFileHandle* file_handle =
      [NSFileHandle fileHandleForReadingFromURL:url error:&read_error];
  if (!file_handle) {
    DLOG(WARNING) << "Failed to open dropped file: "
                  << base::SysNSStringToUTF8(read_error.localizedDescription);
    return result;
  }

  // Cap the read at `kMaxFileAttachmentSize + 1` in case `NSURLFileSizeKey` is
  // absent or the file grows after the metadata check.
  read_error = nil;
  NSData* data = [file_handle readDataUpToLength:kMaxFileAttachmentSize + 1
                                           error:&read_error];
  NSError* close_error = nil;
  if (![file_handle closeAndReturnError:&close_error]) {
    DLOG(WARNING) << "Failed to close dropped file handle: "
                  << base::SysNSStringToUTF8(close_error.localizedDescription);
  }
  if (!data) {
    DLOG(WARNING) << "Failed to read dropped file: "
                  << base::SysNSStringToUTF8(read_error.localizedDescription);
    return result;
  }
  if (data.length > kMaxFileAttachmentSize) {
    result.status = ComposeboxDroppedFileStatus::kTooLarge;
    return result;
  }

  result.file_name = url.lastPathComponent;

  UTType* content_type =
      base::apple::ObjCCast<UTType>(values[NSURLContentTypeKey]);
  result.mime_type = ComposeboxMimeTypeForContentType(content_type, is_pdf);
  result.data = data;
  result.status = ComposeboxDroppedFileStatus::kSuccess;
  return result;
}

}  // namespace

std::string ComposeboxMimeTypeForContentType(UTType* content_type,
                                             bool is_pdf) {
  if (is_pdf) {
    return kAdobePortableDocumentFormatMimeType;
  }
  if (content_type.preferredMIMEType.length > 0) {
    return base::SysNSStringToUTF8(content_type.preferredMIMEType);
  }
  return kBinaryDataMimeType;
}

void LoadComposeboxDroppedFile(
    NSItemProvider* item_provider,
    bool is_pdf,
    base::OnceCallback<void(ComposeboxDroppedFileResult)> callback) {
  UTType* required_type = is_pdf ? UTTypePDF : UTTypeData;
  if (![item_provider
          hasItemConformingToTypeIdentifier:required_type.identifier]) {
    return;
  }

  base::OnceCallback<void(NSURL*, NSError*)> completion =
      base::BindOnce(&ReadDroppedFile, is_pdf)
          .Then(base::BindPostTaskToCurrentDefault(std::move(callback)));
  [item_provider
      loadFileRepresentationForTypeIdentifier:required_type.identifier
                            completionHandler:base::CallbackToBlock(
                                                  std::move(completion))];
}
