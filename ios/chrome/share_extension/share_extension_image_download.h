// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_SHARE_EXTENSION_SHARE_EXTENSION_IMAGE_DOWNLOAD_H_
#define IOS_CHROME_SHARE_EXTENSION_SHARE_EXTENSION_IMAGE_DOWNLOAD_H_

#import <Foundation/Foundation.h>

#import <cstdint>

// Downloads an image from an HTTP(S) URL, stopping as soon as the response
// isn't a successful image response or exceeds a maximum size. The download's
// session retains it while the download runs, so it is a separate object from
// its owner, which isn't retained.
@interface ShareExtensionImageDownload : NSObject

// Initializes a download of `URL`, using `configuration`, that fails if it
// exceeds `maxBytes` bytes. `completion` must not be nil. It is called once, on
// a background thread, with the downloaded data, or with nil if the download
// failed.
- (instancetype)initWithURL:(NSURL*)URL
                   maxBytes:(int64_t)maxBytes
              configuration:(NSURLSessionConfiguration*)configuration
                 completion:(void (^)(NSData* data))completion
    NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;

// Starts the download.
- (void)start;

// Cancels the download. Its completion is called with nil.
- (void)cancel;

@end

#endif  // IOS_CHROME_SHARE_EXTENSION_SHARE_EXTENSION_IMAGE_DOWNLOAD_H_
