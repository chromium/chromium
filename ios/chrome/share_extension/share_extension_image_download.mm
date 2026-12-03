// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/share_extension/share_extension_image_download.h"

#import "base/apple/foundation_util.h"
#import "base/check.h"

@interface ShareExtensionImageDownload () <NSURLSessionDataDelegate>
@end

@implementation ShareExtensionImageDownload {
  // The URL of the image to download.
  NSURL* _URL;
  // The maximum number of bytes to download.
  int64_t _maxBytes;
  // The configuration of the download's session.
  NSURLSessionConfiguration* _configuration;
  // The download's task, once started.
  NSURLSessionDataTask* _task;
  // The data received so far. Once the download has started, it is only
  // accessed on the session's delegate queue, like `_completion`.
  NSMutableData* _data;
  // Called with the downloaded data, then reset so that it's only called once.
  void (^_completion)(NSData* data);
}

- (instancetype)initWithURL:(NSURL*)URL
                   maxBytes:(int64_t)maxBytes
              configuration:(NSURLSessionConfiguration*)configuration
                 completion:(void (^)(NSData* data))completion {
  CHECK(completion);
  self = [super init];
  if (self) {
    _URL = URL;
    _maxBytes = maxBytes;
    _configuration = configuration;
    _completion = completion;
  }
  return self;
}

- (void)start {
  // The session retains its delegate, `self`, until it is invalidated.
  // `finishTasksAndInvalidate` makes it release `self` as soon as the download
  // completes, so that neither leaks.
  NSURLSession* session = [NSURLSession sessionWithConfiguration:_configuration
                                                        delegate:self
                                                   delegateQueue:nil];
  _task = [session dataTaskWithURL:_URL];
  [_task resume];
  [session finishTasksAndInvalidate];
}

- (void)cancel {
  [_task cancel];
}

#pragma mark - NSURLSessionDataDelegate

- (void)URLSession:(NSURLSession*)session
              dataTask:(NSURLSessionDataTask*)dataTask
    didReceiveResponse:(NSURLResponse*)response
     completionHandler:(void (^)(NSURLSessionResponseDisposition disposition))
                           completionHandler {
  if (![self isAcceptableResponse:response]) {
    completionHandler(NSURLSessionResponseCancel);
    [self finishWithData:nil];
    return;
  }
  // Reserves the announced length, already checked against `_maxBytes`, to
  // avoid copying the data while it grows.
  int64_t contentLength = response.expectedContentLength;
  _data = [NSMutableData
      dataWithCapacity:contentLength > 0
                           ? static_cast<NSUInteger>(contentLength)
                           : 0];
  completionHandler(NSURLSessionResponseAllow);
}

- (void)URLSession:(NSURLSession*)session
          dataTask:(NSURLSessionDataTask*)dataTask
    didReceiveData:(NSData*)data {
  if (!_data) {
    return;
  }
  // Checked before appending, so that `_data` never exceeds `_maxBytes`, even
  // if the response has no or a wrong `Content-Length` header.
  int64_t remainingBytes = _maxBytes - static_cast<int64_t>(_data.length);
  if (static_cast<int64_t>(data.length) > remainingBytes) {
    [dataTask cancel];
    [self finishWithData:nil];
    return;
  }
  [_data appendData:data];
}

- (void)URLSession:(NSURLSession*)session
                    task:(NSURLSessionTask*)task
    didCompleteWithError:(NSError*)error {
  [self finishWithData:error ? nil : _data];
}

#pragma mark - Private

// Returns whether `response` is a successful image response that doesn't
// announce more than `_maxBytes` bytes.
- (BOOL)isAcceptableResponse:(NSURLResponse*)response {
  NSHTTPURLResponse* HTTPResponse =
      base::apple::ObjCCast<NSHTTPURLResponse>(response);
  if (HTTPResponse.statusCode < 200 || HTTPResponse.statusCode >= 300) {
    return NO;
  }
  if (![HTTPResponse.MIMEType.lowercaseString hasPrefix:@"image/"]) {
    return NO;
  }
  int64_t contentLength = HTTPResponse.expectedContentLength;
  return contentLength == NSURLResponseUnknownLength ||
         contentLength <= _maxBytes;
}

// Calls the completion with `data`, unless it was already called.
- (void)finishWithData:(NSData*)data {
  // Releases the data, which can be large, as soon as the download is over,
  // and makes data received afterwards be ignored.
  _data = nil;
  // `_completion` can't be nil initially. It's reset once called, for example
  // when a cancelled download completes after a failure was reported.
  if (!_completion) {
    return;
  }
  void (^completion)(NSData*) = _completion;
  _completion = nil;
  completion(data.length ? data : nil);
}

@end
