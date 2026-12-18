// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SHARING_UI_BUNDLED_ACTIVITY_SERVICES_ACTIVITIES_COPY_ACTIVITY_H_
#define IOS_CHROME_BROWSER_SHARING_UI_BUNDLED_ACTIVITY_SERVICES_ACTIVITIES_COPY_ACTIVITY_H_

#import "ios/chrome/browser/sharing/ui_bundled/activity_services/activities/chrome_activity.h"

class PasteboardService;
@class ShareImageData;
@class ShareToData;

// Activity that copies URLs, text, or an image to the pasteboard.
@interface CopyActivity : ChromeActivity

// Initializes the copy activity with `dataItems` and `pasteboardService`.
// `dataItems` must be non-null and non-empty. `ShareToData.additionalText` is
// copied only when `dataItems` has a single item.
- (instancetype)initWithDataItems:(NSArray<ShareToData*>*)dataItems
                pasteboardService:(PasteboardService*)pasteboardService
    NS_DESIGNATED_INITIALIZER;

// Initializes the copy activity with `imageData` and `pasteboardService`.
// `imageData` and `pasteboardService` must be non-null.
- (instancetype)initWithImageData:(ShareImageData*)imageData
                pasteboardService:(PasteboardService*)pasteboardService
    NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;

@end

#endif  // IOS_CHROME_BROWSER_SHARING_UI_BUNDLED_ACTIVITY_SERVICES_ACTIVITIES_COPY_ACTIVITY_H_
