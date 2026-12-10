// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_writer.h"

#import <UIKit/UIKit.h>

#import <utility>

#import "base/check.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "components/open_from_clipboard/clipboard_async_wrapper_ios.h"

NSDictionary<UIPasteboardOption, id>* BuildUIPasteboardOptions(
    const PasteboardWriteOptions& options) {
  NSMutableDictionary<UIPasteboardOption, id>* result =
      [[NSMutableDictionary alloc] init];
  if (options.local_only) {
    result[UIPasteboardOptionLocalOnly] = @YES;
  }
  if (options.expiration.has_value()) {
    // Use `NSDate` directly rather than `base::Time::Now()` because
    // `UIPasteboardOptionExpirationDate` is evaluated out-of-process by
    // `pboardd` against real OS wall-clock time (not in-process mock time).
    result[UIPasteboardOptionExpirationDate] =
        [NSDate dateWithTimeIntervalSinceNow:options.expiration->InSecondsF()];
  }
  return result;
}

void WriteItemsToPasteboard(NSArray<NSDictionary<NSString*, id>*>* items,
                            PasteboardWriteOptions options,
                            UIPasteboard* pasteboard) {
  CHECK(pasteboard);
  CHECK(items);
  [pasteboard setItems:items options:BuildUIPasteboardOptions(options)];
}

void WriteItemsToGeneralPasteboard(NSArray<NSDictionary<NSString*, id>*>* items,
                                   PasteboardWriteOptions options,
                                   base::OnceClosure completion) {
  CHECK(items);
  GetGeneralPasteboard(
      base::BindOnce(&WriteItemsToPasteboard, [items copy], options)
          .Then(std::move(completion)));
}
