// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SHARED_MODEL_PASTEBOARD_PASTEBOARD_WRITER_H_
#define IOS_CHROME_BROWSER_SHARED_MODEL_PASTEBOARD_PASTEBOARD_WRITER_H_

#import <UIKit/UIKit.h>

#import "base/functional/callback_forward.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_write_options.h"

// Converts `options` into the options dictionary expected by `UIPasteboard`.
NSDictionary<UIPasteboardOption, id>* BuildUIPasteboardOptions(
    const PasteboardWriteOptions& options);

// Synchronously writes non-nil `items` to non-nil `pasteboard` using `options`.
void WriteItemsToPasteboard(NSArray<NSDictionary<NSString*, id>*>* items,
                            PasteboardWriteOptions options,
                            UIPasteboard* pasteboard);

// Asynchronously writes non-nil `items` to the general pasteboard using
// `options` and runs `completion` on the calling sequence after the write.
void WriteItemsToGeneralPasteboard(NSArray<NSDictionary<NSString*, id>*>* items,
                                   PasteboardWriteOptions options,
                                   base::OnceClosure completion);

#endif  // IOS_CHROME_BROWSER_SHARED_MODEL_PASTEBOARD_PASTEBOARD_WRITER_H_
