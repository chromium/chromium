// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_COMPOSEBOX_COORDINATOR_COMPOSEBOX_DRAG_AND_DROP_HELPER_H_
#define IOS_CHROME_BROWSER_COMPOSEBOX_COORDINATOR_COMPOSEBOX_DRAG_AND_DROP_HELPER_H_

#import <Foundation/Foundation.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#import <string>

#import "base/functional/callback_forward.h"

// Outcome of reading a dropped file inside the `NSItemProvider` completion
// handler.
enum class ComposeboxDroppedFileStatus {
  kFailed,
  kSuccess,
  kTooLarge,
};

// Result of reading a dropped file directly into memory before the system
// deletes the ephemeral representation provided by `NSItemProvider`.
struct ComposeboxDroppedFileResult {
  ComposeboxDroppedFileStatus status = ComposeboxDroppedFileStatus::kFailed;
  NSString* file_name = nil;
  std::string mime_type;
  NSData* data = nil;
};

// Returns the MIME type for a file attachment based on `is_pdf` and its
// resolved `content_type`.
std::string ComposeboxMimeTypeForContentType(UTType* content_type, bool is_pdf);

// Loads a dropped file from `item_provider` into memory on `NSItemProvider`'s
// background queue and invokes `callback` on the caller's sequence.
void LoadComposeboxDroppedFile(
    NSItemProvider* item_provider,
    bool is_pdf,
    base::OnceCallback<void(ComposeboxDroppedFileResult)> callback);

#endif  // IOS_CHROME_BROWSER_COMPOSEBOX_COORDINATOR_COMPOSEBOX_DRAG_AND_DROP_HELPER_H_
