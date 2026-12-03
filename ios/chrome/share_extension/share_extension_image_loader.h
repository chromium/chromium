// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_SHARE_EXTENSION_SHARE_EXTENSION_IMAGE_LOADER_H_
#define IOS_CHROME_SHARE_EXTENSION_SHARE_EXTENSION_IMAGE_LOADER_H_

#import <UIKit/UIKit.h>

#import <cstdint>

// The maximum size, in bytes, of an image file or download accepted by the
// share extension. Larger images risk exceeding the extension's memory limit.
inline constexpr int64_t kShareExtensionMaxImageBytes = 20 * 1024 * 1024;

// Called on the main thread with an image downsampled for sharing and its JPEG
// representation, or with both nil if the image couldn't be loaded.
using ShareExtensionImageLoaderCompletion = void (^)(UIImage* image,
                                                     NSData* JPEGData);

// Loads images shared with the share extension within bounded memory and time:
// files and downloads larger than a byte limit are rejected, downloads are
// streamed with timeouts, and images are decoded directly at thumbnail size,
// off the main thread. Must be used on the main thread.
@interface ShareExtensionImageLoader : NSObject

// Initializes a loader with the production limits.
- (instancetype)init;

// Initializes a loader that rejects images larger than `maxBytes` and that
// downloads images using `configuration`.
- (instancetype)initWithMaxBytes:(int64_t)maxBytes
            sessionConfiguration:(NSURLSessionConfiguration*)configuration
    NS_DESIGNATED_INITIALIZER;

// Loads the image at `URL`, which must be a file URL or an HTTP(S) URL for the
// load to succeed. `completion` must not be nil. A pending download, started by
// a previous call, is cancelled, and so is a pending download when the loader
// is deallocated. The completion of a cancelled download is called with nil.
- (void)loadImageAtURL:(NSURL*)URL
            completion:(ShareExtensionImageLoaderCompletion)completion;

// Scales `image` down to the thumbnail size, if it's larger, and encodes it as
// JPEG. `completion` must not be nil.
- (void)prepareImage:(UIImage*)image
          completion:(ShareExtensionImageLoaderCompletion)completion;

@end

#endif  // IOS_CHROME_SHARE_EXTENSION_SHARE_EXTENSION_IMAGE_LOADER_H_
