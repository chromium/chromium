// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/share_extension/share_extension_image_loader.h"

#import <UIKit/UIKit.h>

#import <algorithm>

#import "base/apple/foundation_util.h"
#import "base/files/scoped_temp_dir.h"
#import "base/test/ios/wait_util.h"
#import "base/time/time.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

using base::test::ios::kWaitForDownloadTimeout;
using base::test::ios::SpinRunLoopWithMinDelay;
using base::test::ios::WaitUntilConditionOrTimeout;

// A canned PNG image response served by
// `ShareExtensionImageLoaderTestURLProtocol`.
@interface ShareExtensionImageLoaderTestResponse : NSObject

// The `Content-Length` header value, or nil to omit the header.
@property(nonatomic, copy) NSString* contentLength;

// The response body.
@property(nonatomic, copy) NSData* body;

// Whether the server never responds.
@property(nonatomic, assign) BOOL stalls;

@end

@implementation ShareExtensionImageLoaderTestResponse
@end

namespace {

// The host of the URLs served by `ShareExtensionImageLoaderTestURLProtocol`.
NSString* const kTestHost = @"share-extension-image-loader.test";

// The responses served by `ShareExtensionImageLoaderTestURLProtocol`, by URL.
NSMutableDictionary<NSString*, ShareExtensionImageLoaderTestResponse*>*
    g_test_responses = nil;

// The requests received by `ShareExtensionImageLoaderTestURLProtocol`.
NSMutableArray<NSURLRequest*>* g_test_requests = nil;

}  // namespace

// Serves the responses registered with `+setResponse:forURL:`. Requests are
// handled on a background thread, hence the synchronization.
@interface ShareExtensionImageLoaderTestURLProtocol : NSURLProtocol

// Serves `response` to the requests for `URL`.
+ (void)setResponse:(ShareExtensionImageLoaderTestResponse*)response
             forURL:(NSURL*)URL;

// Returns the requests received so far.
+ (NSArray<NSURLRequest*>*)requests;

// Forgets the registered responses and the received requests.
+ (void)reset;

@end

@implementation ShareExtensionImageLoaderTestURLProtocol

+ (void)setResponse:(ShareExtensionImageLoaderTestResponse*)response
             forURL:(NSURL*)URL {
  @synchronized(self) {
    if (!g_test_responses) {
      g_test_responses = [NSMutableDictionary dictionary];
    }
    g_test_responses[URL.absoluteString] = response;
  }
}

+ (NSArray<NSURLRequest*>*)requests {
  @synchronized(self) {
    return g_test_requests ? [g_test_requests copy] : @[];
  }
}

+ (void)reset {
  @synchronized(self) {
    g_test_responses = nil;
    g_test_requests = nil;
  }
}

// Records `request` and returns the response registered for its URL.
+ (ShareExtensionImageLoaderTestResponse*)responseForRequest:
    (NSURLRequest*)request {
  @synchronized(self) {
    if (!g_test_requests) {
      g_test_requests = [NSMutableArray array];
    }
    [g_test_requests addObject:request];
    return g_test_responses[request.URL.absoluteString];
  }
}

#pragma mark - NSURLProtocol

+ (BOOL)canInitWithRequest:(NSURLRequest*)request {
  return [request.URL.host isEqualToString:kTestHost];
}

+ (NSURLRequest*)canonicalRequestForRequest:(NSURLRequest*)request {
  return request;
}

- (void)startLoading {
  ShareExtensionImageLoaderTestResponse* testResponse =
      [[self class] responseForRequest:self.request];
  if (testResponse.stalls) {
    return;
  }
  // Fails requests for unregistered URLs instead of letting them hang.
  if (!testResponse) {
    [self.client URLProtocol:self
            didFailWithError:[NSError errorWithDomain:NSURLErrorDomain
                                                 code:NSURLErrorCannotFindHost
                                             userInfo:nil]];
    return;
  }

  NSMutableDictionary<NSString*, NSString*>* headers =
      [NSMutableDictionary dictionaryWithObject:@"image/png"
                                         forKey:@"Content-Type"];
  if (testResponse.contentLength) {
    headers[@"Content-Length"] = testResponse.contentLength;
  }
  NSHTTPURLResponse* response =
      [[NSHTTPURLResponse alloc] initWithURL:self.request.URL
                                  statusCode:200
                                 HTTPVersion:@"HTTP/1.1"
                                headerFields:headers];
  [self.client URLProtocol:self
        didReceiveResponse:response
        cacheStoragePolicy:NSURLCacheStorageNotAllowed];

  // Sends the body in chunks, like a network connection.
  constexpr NSUInteger kChunkSize = 256;
  NSData* body = testResponse.body;
  for (NSUInteger offset = 0; offset < body.length; offset += kChunkSize) {
    NSUInteger length = std::min(kChunkSize, body.length - offset);
    [self.client
        URLProtocol:self
        didLoadData:[body subdataWithRange:NSMakeRange(offset, length)]];
  }
  [self.client URLProtocolDidFinishLoading:self];
}

- (void)stopLoading {
}

@end

namespace {

// Returns a black image of `size` points at `scale`.
UIImage* CreateImage(CGSize size, CGFloat scale) {
  UIGraphicsImageRendererFormat* format =
      [UIGraphicsImageRendererFormat preferredFormat];
  format.scale = scale;
  UIGraphicsImageRenderer* renderer =
      [[UIGraphicsImageRenderer alloc] initWithSize:size format:format];
  return [renderer imageWithActions:^(UIGraphicsImageRendererContext* context) {
    [[UIColor blackColor] setFill];
    [context fillRect:CGRectMake(0, 0, size.width, size.height)];
  }];
}

// Returns the PNG representation of a black image of `size` pixels.
NSData* CreatePNGData(CGSize size) {
  return UIImagePNGRepresentation(CreateImage(size, /*scale=*/1));
}

// Returns the size of `image` in pixels.
CGSize PixelSize(UIImage* image) {
  return CGSizeMake(image.size.width * image.scale,
                    image.size.height * image.scale);
}

// Returns the URL of `path` on the test host.
NSURL* TestURL(NSString* path) {
  return [NSURL URLWithString:[NSString stringWithFormat:@"https://%@/%@",
                                                         kTestHost, path]];
}

// Returns `length` as a `Content-Length` header value.
NSString* ContentLength(NSUInteger length) {
  return [NSString stringWithFormat:@"%lu", static_cast<unsigned long>(length)];
}

// Returns an image response with `body`, and with the `content_length` header
// value unless it's nil.
ShareExtensionImageLoaderTestResponse* ImageResponse(NSData* body,
                                                     NSString* content_length) {
  ShareExtensionImageLoaderTestResponse* response =
      [[ShareExtensionImageLoaderTestResponse alloc] init];
  response.body = body;
  response.contentLength = content_length;
  return response;
}

// Returns a response that never comes.
ShareExtensionImageLoaderTestResponse* StalledResponse() {
  ShareExtensionImageLoaderTestResponse* response =
      [[ShareExtensionImageLoaderTestResponse alloc] init];
  response.stalls = YES;
  return response;
}

}  // namespace

class ShareExtensionImageLoaderTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
  }

  void TearDown() override {
    [ShareExtensionImageLoaderTestURLProtocol reset];
    PlatformTest::TearDown();
  }

  // Returns a loader that rejects images larger than `max_bytes` and whose
  // downloads are served by `ShareExtensionImageLoaderTestURLProtocol`.
  ShareExtensionImageLoader* CreateLoader(int64_t max_bytes) {
    NSURLSessionConfiguration* configuration =
        [NSURLSessionConfiguration ephemeralSessionConfiguration];
    configuration.protocolClasses =
        @[ [ShareExtensionImageLoaderTestURLProtocol class] ];
    return [[ShareExtensionImageLoader alloc] initWithMaxBytes:max_bytes
                                          sessionConfiguration:configuration];
  }

  // Returns the URL of a new file named `name` containing `contents` in the
  // temporary directory.
  NSURL* CreateFile(NSString* name, NSData* contents) {
    NSURL* url = [base::apple::FilePathToNSURL(temp_dir_.GetPath())
        URLByAppendingPathComponent:name];
    EXPECT_TRUE([contents writeToURL:url atomically:YES]);
    return url;
  }

  // Loads the image at `url` with `loader` and stores the result in `image_`
  // and `jpeg_data_`. Returns whether the load completed in time.
  [[nodiscard]] bool LoadImage(ShareExtensionImageLoader* loader, NSURL* url) {
    return WaitForResult(^(ShareExtensionImageLoaderCompletion completion) {
      [loader loadImageAtURL:url completion:completion];
    });
  }

  // Prepares `input` with `loader` and stores the result in `image_` and
  // `jpeg_data_`. Returns whether the preparation completed in time.
  [[nodiscard]] bool PrepareImage(ShareExtensionImageLoader* loader,
                                  UIImage* input) {
    return WaitForResult(^(ShareExtensionImageLoaderCompletion completion) {
      [loader prepareImage:input completion:completion];
    });
  }

  // Expects the result to be an image of `pixel_size`, give or take a pixel of
  // rounding, along with its JPEG representation.
  void ExpectImageOfPixelSize(CGSize pixel_size) {
    ASSERT_TRUE(image_);
    EXPECT_NEAR(pixel_size.width, PixelSize(image_).width, 1);
    EXPECT_NEAR(pixel_size.height, PixelSize(image_).height, 1);
    UIImage* decoded_jpeg = [UIImage imageWithData:jpeg_data_];
    ASSERT_TRUE(decoded_jpeg);
    EXPECT_NEAR(pixel_size.width, PixelSize(decoded_jpeg).width, 1);
    EXPECT_NEAR(pixel_size.height, PixelSize(decoded_jpeg).height, 1);
  }

  // Expects the result to be a failure.
  void ExpectFailure() {
    EXPECT_FALSE(image_);
    EXPECT_FALSE(jpeg_data_);
  }

  base::ScopedTempDir temp_dir_;
  UIImage* image_ = nil;
  NSData* jpeg_data_ = nil;

 private:
  // Calls `start` with a completion that stores the result in `image_` and
  // `jpeg_data_`, then waits for it. Returns whether it completed in time.
  [[nodiscard]] bool WaitForResult(
      void (^start)(ShareExtensionImageLoaderCompletion completion)) {
    __block bool completed = false;
    __block UIImage* image = nil;
    __block NSData* jpeg_data = nil;
    start(^(UIImage* result_image, NSData* result_jpeg_data) {
      EXPECT_TRUE([NSThread isMainThread]);
      image = result_image;
      jpeg_data = result_jpeg_data;
      completed = true;
    });
    bool completed_in_time =
        WaitUntilConditionOrTimeout(kWaitForDownloadTimeout, ^bool {
          return completed;
        });
    image_ = image;
    jpeg_data_ = jpeg_data;
    return completed_in_time;
  }
};

// Tests that a file image is downsampled to at most 1024 pixels wide and high,
// keeping its aspect ratio, if it's within the byte limit, and rejected
// otherwise.
TEST_F(ShareExtensionImageLoaderTest, EnforcesByteLimitOnFileImage) {
  NSData* data = CreatePNGData(CGSizeMake(2048, 1024));
  NSURL* url = CreateFile(@"image.png", data);

  ASSERT_TRUE(LoadImage(CreateLoader(data.length), url));
  ExpectImageOfPixelSize(CGSizeMake(1024, 512));

  ASSERT_TRUE(LoadImage(CreateLoader(data.length - 1), url));
  ExpectFailure();
}

// Tests that a remote image announcing its length is downloaded with a single
// GET request and downsampled if it's within the byte limit, and rejected
// without being downloaded if it announces more.
TEST_F(ShareExtensionImageLoaderTest, EnforcesByteLimitOnRemoteImage) {
  NSData* body = CreatePNGData(CGSizeMake(2048, 1024));
  NSURL* url = TestURL(@"image.png");
  [ShareExtensionImageLoaderTestURLProtocol
      setResponse:ImageResponse(body, ContentLength(body.length))
           forURL:url];

  ASSERT_TRUE(LoadImage(CreateLoader(body.length), url));
  ExpectImageOfPixelSize(CGSizeMake(1024, 512));
  NSArray<NSURLRequest*>* requests =
      [ShareExtensionImageLoaderTestURLProtocol requests];
  ASSERT_EQ(1u, requests.count);
  EXPECT_NSEQ(@"GET", requests[0].HTTPMethod);

  // Announces more bytes than the limit while sending fewer, so that only the
  // announced length can get the image rejected.
  [ShareExtensionImageLoaderTestURLProtocol
      setResponse:ImageResponse(body, ContentLength(body.length + 1))
           forURL:url];
  ASSERT_TRUE(LoadImage(CreateLoader(body.length), url));
  ExpectFailure();
}

// Tests that a remote image without `Content-Length` header is downloaded if
// it's within the byte limit, and rejected once more bytes than the limit are
// received, with its completion called once.
TEST_F(ShareExtensionImageLoaderTest,
       EnforcesByteLimitOnRemoteImageOfUnknownLength) {
  NSData* body = CreatePNGData(CGSizeMake(200, 100));
  NSURL* url = TestURL(@"image.png");
  [ShareExtensionImageLoaderTestURLProtocol
      setResponse:ImageResponse(body, /*content_length=*/nil)
           forURL:url];

  ASSERT_TRUE(LoadImage(CreateLoader(body.length), url));
  ExpectImageOfPixelSize(CGSizeMake(200, 100));

  __block int completion_count = 0;
  __block UIImage* image = nil;
  NS_VALID_UNTIL_END_OF_SCOPE ShareExtensionImageLoader* loader =
      CreateLoader(body.length - 1);
  [loader loadImageAtURL:url
              completion:^(UIImage* loaded_image, NSData* loaded_data) {
                image = loaded_image;
                ++completion_count;
              }];
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForDownloadTimeout, ^bool {
    return completion_count > 0;
  }));
  // Leaves time for an erroneous second call, e.g. when the download completes
  // after being cancelled at the limit.
  SpinRunLoopWithMinDelay(base::Milliseconds(200));
  EXPECT_EQ(1, completion_count);
  EXPECT_FALSE(image);
}

// Tests that a pending download doesn't retain the loader, so that its owner
// isn't leaked, and that it is cancelled once the loader is deallocated.
TEST_F(ShareExtensionImageLoaderTest, PendingDownloadDoesNotRetainLoader) {
  NSURL* url = TestURL(@"image.png");
  [ShareExtensionImageLoaderTestURLProtocol setResponse:StalledResponse()
                                                 forURL:url];

  __block bool completed = false;
  __block UIImage* image = nil;
  __weak ShareExtensionImageLoader* weak_loader = nil;
  @autoreleasepool {
    NS_VALID_UNTIL_END_OF_SCOPE ShareExtensionImageLoader* loader =
        CreateLoader(kShareExtensionMaxImageBytes);
    weak_loader = loader;
    [loader loadImageAtURL:url
                completion:^(UIImage* loaded_image, NSData* loaded_data) {
                  image = loaded_image;
                  completed = true;
                }];
    ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForDownloadTimeout, ^bool {
      return [ShareExtensionImageLoaderTestURLProtocol requests].count > 0;
    }));
  }
  EXPECT_FALSE(weak_loader);

  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForDownloadTimeout, ^bool {
    return completed;
  }));
  EXPECT_FALSE(image);
}

// Tests that a `UIImage` is scaled down to at most 1024 pixels wide and high,
// and left as is if it's smaller. Images at 1x and 3x are tested because
// thumbnail sizes are in points, at the scale of the image rather than of the
// screen.
TEST_F(ShareExtensionImageLoaderTest, PreparesImage) {
  ShareExtensionImageLoader* loader =
      CreateLoader(kShareExtensionMaxImageBytes);

  ASSERT_TRUE(
      PrepareImage(loader, CreateImage(CGSizeMake(3000, 1500), /*scale=*/1)));
  ExpectImageOfPixelSize(CGSizeMake(1024, 512));

  ASSERT_TRUE(
      PrepareImage(loader, CreateImage(CGSizeMake(400, 200), /*scale=*/3)));
  ExpectImageOfPixelSize(CGSizeMake(1024, 512));

  ASSERT_TRUE(
      PrepareImage(loader, CreateImage(CGSizeMake(100, 50), /*scale=*/1)));
  ExpectImageOfPixelSize(CGSizeMake(100, 50));
}
