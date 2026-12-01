// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/omnibox/model/omnibox_image_fetcher.h"

#import <UIKit/UIKit.h>

#import <memory>
#import <string>
#import <utility>

#import "base/base64.h"
#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "base/memory/ref_counted_memory.h"
#import "base/memory/scoped_refptr.h"
#import "base/strings/string_view_util.h"
#import "base/test/task_environment.h"
#import "base/test/test_future.h"
#import "components/image_fetcher/core/image_data_fetcher.h"
#import "net/http/http_status_code.h"
#import "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#import "services/network/test/test_url_loader_factory.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "ui/gfx/image/image_unittest_util.h"
#import "url/gurl.h"

namespace {

// Returns raw bytes of a valid 16x16 PNG image.
std::string CreateValidPNGData() {
  scoped_refptr<base::RefCountedMemory> png_bytes =
      gfx::test::CreatePNGBytes(/*edge_size=*/16);
  return std::string(base::as_string_view(*png_bytes));
}

class OmniboxImageFetcherTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    auto image_data_fetcher = std::make_unique<image_fetcher::ImageDataFetcher>(
        test_url_loader_factory_.GetSafeWeakWrapper());
    fetcher_ = [[OmniboxImageFetcher alloc]
        initWithFaviconLoader:nullptr
                 imageFetcher:std::move(image_data_fetcher)];
  }

  void TearDown() override {
    fetcher_ = nil;
    PlatformTest::TearDown();
  }

  // Fetches an image for `url` and waits for the completion block to return it.
  UIImage* FetchImage(const GURL& url) {
    base::test::TestFuture<UIImage*> future;
    [fetcher_ fetchImage:url
              completion:base::CallbackToBlock(future.GetCallback())];
    return future.Get();
  }

  // Verifies that `fetchImage:` rejects `url` by invoking completion once with
  // `nil` and issuing no network requests.
  void ExpectFetchImageRejected(const GURL& url) {
    base::test::TestFuture<UIImage*> future;
    base::RepeatingCallback<void(UIImage*)> set_value =
        future.GetRepeatingCallback();
    __block int call_count = 0;
    [fetcher_ fetchImage:url
              completion:^(UIImage* image) {
                call_count++;
                set_value.Run(image);
              }];

    EXPECT_EQ(future.Get(), nil);
    EXPECT_EQ(call_count, 1);
    EXPECT_EQ(test_url_loader_factory_.total_requests(), 0u);
  }

  base::test::SingleThreadTaskEnvironment task_environment_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  OmniboxImageFetcher* fetcher_;
};

// Tests that `fetchImage:` invokes completion once with `nil` and does not
// start a network request for non-HTTP/HTTPS URLs.
TEST_F(OmniboxImageFetcherTest, FetchImageIgnoresNonHTTPOrHTTPSSchemes) {
  const std::string png_data = CreateValidPNGData();
  const GURL non_http_urls[] = {
      GURL("file:///tmp/image.png"),
      GURL("ftp://example.com/image.png"),
      GURL("chrome://favicon/https://example.com"),
      GURL("javascript:void(0)"),
  };

  for (const GURL& url : non_http_urls) {
    SCOPED_TRACE(url.spec());
    test_url_loader_factory_.AddResponse(url.spec(), png_data);
    ExpectFetchImageRejected(url);
  }
}

// Tests that `fetchImage:` invokes completion once with `nil` and does not
// start a network request for empty or malformed HTTP/HTTPS URLs.
TEST_F(OmniboxImageFetcherTest, FetchImageIgnoresInvalidURLs) {
  ExpectFetchImageRejected(GURL());
  ExpectFetchImageRejected(GURL("https://example.com:9999999/image.png"));
}

// Tests that `fetchImage:` invokes completion once with `nil` and does not
// decode `data:` URLs containing valid image bytes.
TEST_F(OmniboxImageFetcherTest, FetchImageIgnoresDataURL) {
  const GURL data_url("data:image/png;base64," +
                      base::Base64Encode(CreateValidPNGData()));
  ExpectFetchImageRejected(data_url);
}

// Tests that `fetchImage:` fetches and decodes valid PNG images for HTTP and
// HTTPS URLs.
TEST_F(OmniboxImageFetcherTest, FetchImageSucceedsForHTTPAndHTTPS) {
  const std::string png_data = CreateValidPNGData();
  const GURL valid_urls[] = {
      GURL("http://example.com/image.png"),
      GURL("https://example.com/image.png"),
  };

  for (const GURL& url : valid_urls) {
    SCOPED_TRACE(url.spec());
    test_url_loader_factory_.AddResponse(url.spec(), png_data);
    EXPECT_NE(FetchImage(url), nil);
  }
  EXPECT_EQ(test_url_loader_factory_.total_requests(), 2u);
}

// Tests that `fetchImage:` caches fetched images and `clearCache` evicts them.
TEST_F(OmniboxImageFetcherTest, FetchImageCachesResultAndClearCacheEvictsIt) {
  const GURL image_url("https://example.com/cached.png");
  test_url_loader_factory_.AddResponse(image_url.spec(), CreateValidPNGData());

  UIImage* first_image = FetchImage(image_url);
  ASSERT_NE(first_image, nil);
  EXPECT_EQ(test_url_loader_factory_.total_requests(), 1u);

  EXPECT_EQ(FetchImage(image_url), first_image);
  EXPECT_EQ(test_url_loader_factory_.total_requests(), 1u);

  [fetcher_ clearCache];

  EXPECT_NE(FetchImage(image_url), nil);
  EXPECT_EQ(test_url_loader_factory_.total_requests(), 2u);
}

// Tests that `fetchImage:` invokes completion with `nil` and does not cache the
// result when the fetch fails or returns invalid image data.
TEST_F(OmniboxImageFetcherTest, FetchImageReturnsNilOnError) {
  const GURL error_url("https://example.com/missing.png");
  test_url_loader_factory_.AddResponse(error_url.spec(), "",
                                       net::HTTP_NOT_FOUND);
  EXPECT_EQ(FetchImage(error_url), nil);

  const GURL invalid_data_url("https://example.com/corrupt.png");
  test_url_loader_factory_.AddResponse(invalid_data_url.spec(),
                                       "not-valid-image-bytes");
  EXPECT_EQ(FetchImage(invalid_data_url), nil);

  // Subsequent fetch after a failure should still hit the network rather than
  // serving a cached result.
  test_url_loader_factory_.AddResponse(invalid_data_url.spec(),
                                       CreateValidPNGData());
  EXPECT_NE(FetchImage(invalid_data_url), nil);
  EXPECT_EQ(test_url_loader_factory_.total_requests(), 3u);
}

}  // namespace
