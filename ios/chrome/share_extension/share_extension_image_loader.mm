// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/share_extension/share_extension_image_loader.h"

#import <ImageIO/ImageIO.h>

#import <algorithm>

#import "base/apple/bridging.h"
#import "base/apple/scoped_cftyperef.h"
#import "base/check.h"
#import "base/time/time.h"
#import "ios/chrome/share_extension/share_extension_image_download.h"

namespace {

// The maximum width and height, in pixels, of a shared image. It is large
// enough for image search while keeping the image data small.
constexpr CGFloat kMaxImagePixelSize = 1024;

// The quality of the JPEG representation of a shared image.
constexpr CGFloat kJPEGCompressionQuality = 1.0;

// The maximum time between two packets of an image download, after which the
// connection is considered stalled.
constexpr base::TimeDelta kDownloadRequestTimeout = base::Seconds(10);

// The maximum duration of an image download, which bounds how long the share
// sheet waits. It's enough to download the largest accepted image on a
// typical connection.
constexpr base::TimeDelta kDownloadResourceTimeout = base::Seconds(20);

// Returns whether `url` uses the HTTP or HTTPS scheme.
bool IsHTTPOrHTTPSURL(NSURL* url) {
  NSString* scheme = url.scheme.lowercaseString;
  return [scheme isEqualToString:@"http"] || [scheme isEqualToString:@"https"];
}

// Returns options to create image sources that don't cache decoded images, so
// that only thumbnails get decoded.
NSDictionary* ImageSourceOptions() {
  return @{base::apple::CFToNSPtrCast(kCGImageSourceShouldCache) : @NO};
}

// Returns a thumbnail of the first image of `source`, at most
// `kMaxImagePixelSize` pixels wide and high and with its orientation applied,
// or nil if it can't be decoded. ImageIO decodes the image directly at
// thumbnail size, without allocating a full-size bitmap for common formats.
UIImage* CreateThumbnail(CGImageSourceRef source) {
  if (!source) {
    return nil;
  }
  NSDictionary* options = @{
    base::apple::CFToNSPtrCast(kCGImageSourceCreateThumbnailFromImageAlways) :
        @YES,
    base::apple::CFToNSPtrCast(kCGImageSourceCreateThumbnailWithTransform) :
        @YES,
    base::apple::CFToNSPtrCast(kCGImageSourceShouldCacheImmediately) : @YES,
    base::apple::CFToNSPtrCast(kCGImageSourceThumbnailMaxPixelSize) :
        @(kMaxImagePixelSize),
  };
  base::apple::ScopedCFTypeRef<CGImageRef> thumbnail(
      CGImageSourceCreateThumbnailAtIndex(source, 0,
                                          base::apple::NSToCFPtrCast(options)));
  if (!thumbnail) {
    return nil;
  }
  return [UIImage imageWithCGImage:thumbnail.get()];
}

// Returns a thumbnail of the image file at `file_url`, or nil if its size is
// unknown or larger than `max_bytes`, or if it can't be decoded. ImageIO reads
// the file as needed instead of loading it in memory.
UIImage* ThumbnailFromFile(NSURL* file_url, int64_t max_bytes) {
  NSNumber* file_size = nil;
  [file_url getResourceValue:&file_size forKey:NSURLFileSizeKey error:nil];
  if (!file_size || file_size.longLongValue > max_bytes) {
    return nil;
  }
  base::apple::ScopedCFTypeRef<CGImageSourceRef> source(
      CGImageSourceCreateWithURL(
          base::apple::NSToCFPtrCast(file_url),
          base::apple::NSToCFPtrCast(ImageSourceOptions())));
  return CreateThumbnail(source.get());
}

// Returns a thumbnail of the image encoded in `data`, or nil if it can't be
// decoded.
UIImage* ThumbnailFromData(NSData* data) {
  if (!data.length) {
    return nil;
  }
  base::apple::ScopedCFTypeRef<CGImageSourceRef> source(
      CGImageSourceCreateWithData(
          base::apple::NSToCFPtrCast(data),
          base::apple::NSToCFPtrCast(ImageSourceOptions())));
  return CreateThumbnail(source.get());
}

// Returns `image` scaled down to at most `kMaxImagePixelSize` pixels wide and
// high, or nil if it's empty or can't be scaled down. Sizes are compared in
// pixels because the size of a `UIImage` is in points.
UIImage* ThumbnailFromImage(UIImage* image) {
  CGSize pixel_size = CGSizeMake(image.size.width * image.scale,
                                 image.size.height * image.scale);
  if (pixel_size.width < 1 || pixel_size.height < 1) {
    return nil;
  }
  CGFloat longest_side = std::max(pixel_size.width, pixel_size.height);
  if (longest_side <= kMaxImagePixelSize) {
    return image;
  }
  CGFloat ratio = kMaxImagePixelSize / longest_side;
  // `imageByPreparingThumbnailOfSize:` takes a size in points, at the scale of
  // `image`. Unlike drawing `image`, it decodes `image` at the thumbnail size
  // when possible, rather than at its full size.
  CGSize thumbnail_size =
      CGSizeMake(image.size.width * ratio, image.size.height * ratio);
  return [image imageByPreparingThumbnailOfSize:thumbnail_size];
}

// Returns the JPEG representation of `image`, or nil if `image` is nil or
// can't be encoded.
NSData* JPEGDataFromImage(UIImage* image) {
  if (!image) {
    return nil;
  }
  NSData* data = UIImageJPEGRepresentation(image, kJPEGCompressionQuality);
  return data.length ? data : nil;
}

// Runs `make_thumbnail` on a background queue, then calls `reply` on the main
// queue with the thumbnail and its JPEG representation, or with nil for both if
// either couldn't be created. Decoding and encoding images can be slow, so it
// is done off the main thread to keep the extension responsive. GCD is used
// because Chromium's task runners aren't available in the extension process.
void PrepareThumbnailInBackground(UIImage* (^make_thumbnail)(),
                                  ShareExtensionImageLoaderCompletion reply) {
  dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
    UIImage* thumbnail = make_thumbnail();
    NSData* jpeg_data = JPEGDataFromImage(thumbnail);
    dispatch_async(dispatch_get_main_queue(), ^{
      reply(jpeg_data ? thumbnail : nil, jpeg_data);
    });
  });
}

}  // namespace

@implementation ShareExtensionImageLoader {
  // The maximum size, in bytes, of the image files and downloads to load.
  int64_t _maxBytes;
  // The configuration of the download sessions.
  NSURLSessionConfiguration* _sessionConfiguration;
  // The latest download, kept to be cancelled by the next load or when the
  // loader is deallocated.
  ShareExtensionImageDownload* _download;
}

- (instancetype)init {
  // Ephemeral, so that nothing from the shared site, such as cookies, is
  // stored.
  NSURLSessionConfiguration* configuration =
      [NSURLSessionConfiguration ephemeralSessionConfiguration];
  configuration.timeoutIntervalForRequest =
      kDownloadRequestTimeout.InSecondsF();
  configuration.timeoutIntervalForResource =
      kDownloadResourceTimeout.InSecondsF();
  // Avoids keeping a second copy of the downloaded image in memory.
  configuration.URLCache = nil;
  return [self initWithMaxBytes:kShareExtensionMaxImageBytes
           sessionConfiguration:configuration];
}

- (instancetype)initWithMaxBytes:(int64_t)maxBytes
            sessionConfiguration:(NSURLSessionConfiguration*)configuration {
  self = [super init];
  if (self) {
    _maxBytes = maxBytes;
    _sessionConfiguration = [configuration copy];
  }
  return self;
}

- (void)dealloc {
  // Stops downloading once the image is no longer needed.
  [_download cancel];
}

- (void)loadImageAtURL:(NSURL*)URL
            completion:(ShareExtensionImageLoaderCompletion)completion {
  CHECK(completion);
  // Only the latest load is needed, so a pending download is cancelled.
  [_download cancel];
  _download = nil;

  if (URL.isFileURL) {
    int64_t maxBytes = _maxBytes;
    PrepareThumbnailInBackground(
        ^{
          return ThumbnailFromFile(URL, maxBytes);
        },
        completion);
    return;
  }

  if (!IsHTTPOrHTTPSURL(URL)) {
    // Called asynchronously, as for supported URLs, so that the completion is
    // never called before this method returns.
    dispatch_async(dispatch_get_main_queue(), ^{
      completion(nil, nil);
    });
    return;
  }

  _download = [[ShareExtensionImageDownload alloc]
        initWithURL:URL
           maxBytes:_maxBytes
      configuration:_sessionConfiguration
         completion:^(NSData* data) {
           PrepareThumbnailInBackground(
               ^{
                 return ThumbnailFromData(data);
               },
               completion);
         }];
  [_download start];
}

- (void)prepareImage:(UIImage*)image
          completion:(ShareExtensionImageLoaderCompletion)completion {
  CHECK(completion);
  PrepareThumbnailInBackground(
      ^{
        return ThumbnailFromImage(image);
      },
      completion);
}

@end
