// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_service.h"

#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#import <array>
#import <optional>
#import <string_view>

#import "base/functional/bind.h"
#import "base/memory/weak_ptr.h"
#import "ios/chrome/browser/shared/model/pasteboard/fake_pasteboard.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_write_options.h"
#import "net/base/apple/url_conversions.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "ui/base/test/ios/ui_image_test_utils.h"
#import "url/gurl.h"

namespace {

// Returns a closure that flips `called` to true when executed.
base::OnceClosure MakeCompletion(bool* called) {
  return base::BindOnce([](bool* out_called) { *out_called = true; }, called);
}

// Returns UTF-8 plain text bytes encoded as `NSData` for `text`.
NSData* Utf8Data(std::string_view text) {
  return [NSData dataWithBytes:text.data() length:text.size()];
}

class PasteboardServiceTest : public PlatformTest {
 protected:
  // Populates the fake pasteboard with baseline content.
  void SeedExistingContent() {
    bool seeded = false;
    regular_service_.StoreText(@"existing", MakeCompletion(&seeded));
    ASSERT_TRUE(seeded);
    ASSERT_EQ(1u, fake_pasteboard_.items().count);
  }

  // Verifies that the seeded baseline content is still intact.
  void ExpectExistingContentUnchanged() {
    ASSERT_EQ(1u, fake_pasteboard_.items().count);
    EXPECT_NSEQ(@{UTTypeUTF8PlainText.identifier : @"existing"},
                fake_pasteboard_.items()[0]);
  }

  // Verifies that `options` enforces local-only and expiration restrictions.
  void ExpectRestricted(const std::optional<PasteboardWriteOptions>& options) {
    ASSERT_TRUE(options.has_value());
    EXPECT_TRUE(options->local_only);
    EXPECT_EQ(kRestrictedPasteboardExpiration, options->expiration);
  }

  // Verifies that `options` has no local-only or expiration restrictions.
  void ExpectUnrestricted(
      const std::optional<PasteboardWriteOptions>& options) {
    ASSERT_TRUE(options.has_value());
    EXPECT_FALSE(options->local_only);
    EXPECT_EQ(std::nullopt, options->expiration);
  }

  FakePasteboard fake_pasteboard_;
  PasteboardService regular_service_{false, fake_pasteboard_.Callback()};
  PasteboardService otr_service_{true, fake_pasteboard_.Callback()};
};

// Tests that `StoreURL` on a regular profile writes both URL and plain text
// representations without restrictions.
TEST_F(PasteboardServiceTest,
       StoreURLRegularStoresURLAndPlainTextUnrestricted) {
  const GURL url("https://example.com/");
  bool completion_called = false;

  regular_service_.StoreURL(url, MakeCompletion(&completion_called));

  EXPECT_TRUE(completion_called);
  ExpectUnrestricted(fake_pasteboard_.last_options());
  ASSERT_EQ(1u, fake_pasteboard_.items().count);
  NSDictionary<NSString*, id>* expected_item = @{
    UTTypeURL.identifier : net::NSURLWithGURL(url),
    UTTypeUTF8PlainText.identifier : Utf8Data("https://example.com/"),
  };
  EXPECT_NSEQ(expected_item, fake_pasteboard_.items()[0]);
}

// Tests that `StoreURL` on an off-the-record profile writes with local-only
// and expiration options.
TEST_F(PasteboardServiceTest, StoreURLOffTheRecordIsLocalOnlyAndExpires) {
  const GURL url("https://example.com/");
  bool completion_called = false;

  otr_service_.StoreURL(url, MakeCompletion(&completion_called));

  EXPECT_TRUE(completion_called);
  ExpectRestricted(fake_pasteboard_.last_options());
  ASSERT_EQ(1u, fake_pasteboard_.items().count);
  NSDictionary<NSString*, id>* expected_item = @{
    UTTypeURL.identifier : net::NSURLWithGURL(url),
    UTTypeUTF8PlainText.identifier : Utf8Data("https://example.com/"),
  };
  EXPECT_NSEQ(expected_item, fake_pasteboard_.items()[0]);
}

// Tests that `StoreURL` with an invalid URL leaves existing pasteboard content
// unchanged while running completion.
TEST_F(PasteboardServiceTest, StoreURLWithInvalidURLLeavesPasteboardUnchanged) {
  SeedExistingContent();
  bool completion_called = false;

  regular_service_.StoreURL(GURL("not a url"),
                            MakeCompletion(&completion_called));

  EXPECT_TRUE(completion_called);
  ExpectExistingContentUnchanged();
}

// Tests that `StoreURLs` on a regular profile stores all valid URLs without
// restrictions.
TEST_F(PasteboardServiceTest, StoreURLsRegularStoresAllValidURLsUnrestricted) {
  const std::array<GURL, 2> urls = {
      GURL("https://example.com/first"),
      GURL("https://example.com/second"),
  };
  bool completion_called = false;

  regular_service_.StoreURLs(urls, MakeCompletion(&completion_called));

  EXPECT_TRUE(completion_called);
  ExpectUnrestricted(fake_pasteboard_.last_options());
  ASSERT_EQ(2u, fake_pasteboard_.items().count);
  NSDictionary<NSString*, id>* expected_first_item = @{
    UTTypeURL.identifier : net::NSURLWithGURL(urls[0]),
    UTTypeUTF8PlainText.identifier : Utf8Data("https://example.com/first"),
  };
  NSDictionary<NSString*, id>* expected_second_item = @{
    UTTypeURL.identifier : net::NSURLWithGURL(urls[1]),
    UTTypeUTF8PlainText.identifier : Utf8Data("https://example.com/second"),
  };
  EXPECT_NSEQ(expected_first_item, fake_pasteboard_.items()[0]);
  EXPECT_NSEQ(expected_second_item, fake_pasteboard_.items()[1]);
}

// Tests that `StoreURLs` on an off-the-record profile writes with local-only
// and expiration options.
TEST_F(PasteboardServiceTest, StoreURLsOffTheRecordIsLocalOnlyAndExpires) {
  const std::array<GURL, 2> urls = {
      GURL("https://example.com/first"),
      GURL("https://example.com/second"),
  };
  bool completion_called = false;

  otr_service_.StoreURLs(urls, MakeCompletion(&completion_called));

  EXPECT_TRUE(completion_called);
  ExpectRestricted(fake_pasteboard_.last_options());
  EXPECT_EQ(2u, fake_pasteboard_.items().count);
}

// Tests that `StoreURLs` skips invalid entries and writes only valid URLs.
TEST_F(PasteboardServiceTest,
       StoreURLsWithMixedValidAndInvalidStoresOnlyValid) {
  const std::array<GURL, 2> urls = {
      GURL("not a url"),
      GURL("https://example.com/valid"),
  };
  bool completion_called = false;

  regular_service_.StoreURLs(urls, MakeCompletion(&completion_called));

  EXPECT_TRUE(completion_called);
  ASSERT_EQ(1u, fake_pasteboard_.items().count);
  NSDictionary<NSString*, id>* expected_item = @{
    UTTypeURL.identifier : net::NSURLWithGURL(urls[1]),
    UTTypeUTF8PlainText.identifier : Utf8Data("https://example.com/valid"),
  };
  EXPECT_NSEQ(expected_item, fake_pasteboard_.items()[0]);
}

// Tests that `StoreURLs` with only invalid URLs leaves existing pasteboard
// content unchanged while running completion.
TEST_F(PasteboardServiceTest,
       StoreURLsWithOnlyInvalidLeavesPasteboardUnchanged) {
  SeedExistingContent();
  const std::array<GURL, 2> urls = {GURL(), GURL("not a url")};
  bool completion_called = false;

  regular_service_.StoreURLs(urls, MakeCompletion(&completion_called));

  EXPECT_TRUE(completion_called);
  ExpectExistingContentUnchanged();
}

// Tests that `StoreTextAndURL` on a regular profile writes both items without
// restrictions.
TEST_F(PasteboardServiceTest,
       StoreTextAndURLRegularStoresURLAndTextUnrestricted) {
  const GURL url("https://example.com/page");
  bool completion_called = false;

  regular_service_.StoreTextAndURL(@"Hello", url,
                                   MakeCompletion(&completion_called));

  EXPECT_TRUE(completion_called);
  ExpectUnrestricted(fake_pasteboard_.last_options());
  ASSERT_EQ(2u, fake_pasteboard_.items().count);
  NSDictionary<NSString*, id>* expected_url_item = @{
    UTTypeURL.identifier : net::NSURLWithGURL(url),
    UTTypeUTF8PlainText.identifier : Utf8Data("https://example.com/page"),
  };
  NSDictionary<NSString*, id>* expected_text_item = @{
    UTTypeText.identifier : @"Hello",
    UTTypeUTF8PlainText.identifier : Utf8Data("Hello"),
  };
  EXPECT_NSEQ(expected_url_item, fake_pasteboard_.items()[0]);
  EXPECT_NSEQ(expected_text_item, fake_pasteboard_.items()[1]);
}

// Tests that `StoreTextAndURL` on an off-the-record profile writes both items
// with local-only and expiration options.
TEST_F(PasteboardServiceTest,
       StoreTextAndURLOffTheRecordIsLocalOnlyAndExpires) {
  const GURL url("https://example.com/page");
  bool completion_called = false;

  otr_service_.StoreTextAndURL(@"Hello", url,
                               MakeCompletion(&completion_called));

  EXPECT_TRUE(completion_called);
  ExpectRestricted(fake_pasteboard_.last_options());
  EXPECT_EQ(2u, fake_pasteboard_.items().count);
}

// Tests that `StoreTextAndURL` with nil text leaves existing content unchanged
// while running completion.
TEST_F(PasteboardServiceTest,
       StoreTextAndURLWithNilTextLeavesPasteboardUnchanged) {
  SeedExistingContent();
  bool completion_called = false;

  regular_service_.StoreTextAndURL(nil, GURL("https://example.com/"),
                                   MakeCompletion(&completion_called));

  EXPECT_TRUE(completion_called);
  ExpectExistingContentUnchanged();
}

// Tests that `StoreTextAndURL` with an invalid GURL leaves existing content
// unchanged while running completion.
TEST_F(PasteboardServiceTest,
       StoreTextAndURLWithInvalidGURLLeavesPasteboardUnchanged) {
  SeedExistingContent();
  bool completion_called = false;

  regular_service_.StoreTextAndURL(@"Hello", GURL("not a url"),
                                   MakeCompletion(&completion_called));

  EXPECT_TRUE(completion_called);
  ExpectExistingContentUnchanged();
}

// Tests that `StoreTextAndURL` with a valid GURL that fails `NSURL` conversion
// leaves existing content unchanged while running completion.
TEST_F(PasteboardServiceTest,
       StoreTextAndURLWithNilNSURLLeavesPasteboardUnchanged) {
  SeedExistingContent();
  const GURL url("http://{domain}/");
  ASSERT_TRUE(url.is_valid());
  ASSERT_EQ(nil, net::NSURLWithGURL(url));
  bool completion_called = false;

  regular_service_.StoreTextAndURL(@"Hello", url,
                                   MakeCompletion(&completion_called));

  EXPECT_TRUE(completion_called);
  ExpectExistingContentUnchanged();
}

// Tests that `StoreImage` on a regular profile writes PNG data without
// restrictions.
TEST_F(PasteboardServiceTest, StoreImageRegularStoresPNGUnrestricted) {
  UIImage* image = ui::test::uiimage_utils::UIImageWithSizeAndSolidColor(
      CGSizeMake(1, 1), UIColor.blackColor);
  NSData* expected_png = UIImagePNGRepresentation(image);
  ASSERT_TRUE(expected_png);
  bool completion_called = false;

  regular_service_.StoreImage(image, MakeCompletion(&completion_called));

  EXPECT_TRUE(completion_called);
  ExpectUnrestricted(fake_pasteboard_.last_options());
  ASSERT_EQ(1u, fake_pasteboard_.items().count);
  EXPECT_NSEQ(@{UTTypePNG.identifier : expected_png},
              fake_pasteboard_.items()[0]);
}

// Tests that `StoreImage` on an off-the-record profile writes PNG data with
// local-only and expiration options.
TEST_F(PasteboardServiceTest, StoreImageOffTheRecordIsLocalOnlyAndExpires) {
  UIImage* image = ui::test::uiimage_utils::UIImageWithSizeAndSolidColor(
      CGSizeMake(1, 1), UIColor.blackColor);
  NSData* expected_png = UIImagePNGRepresentation(image);
  ASSERT_TRUE(expected_png);
  bool completion_called = false;

  otr_service_.StoreImage(image, MakeCompletion(&completion_called));

  EXPECT_TRUE(completion_called);
  ExpectRestricted(fake_pasteboard_.last_options());
  ASSERT_EQ(1u, fake_pasteboard_.items().count);
  EXPECT_NSEQ(@{UTTypePNG.identifier : expected_png},
              fake_pasteboard_.items()[0]);
}

// Tests that `StoreImage` with nil leaves existing pasteboard content unchanged
// while running completion.
TEST_F(PasteboardServiceTest, StoreImageWithNilLeavesPasteboardUnchanged) {
  SeedExistingContent();
  bool completion_called = false;

  regular_service_.StoreImage(nil, MakeCompletion(&completion_called));

  EXPECT_TRUE(completion_called);
  ExpectExistingContentUnchanged();
}

// Tests that `StoreImage` with an unencodable image leaves existing pasteboard
// content unchanged while running completion.
TEST_F(PasteboardServiceTest,
       StoreImageWithUnencodableImageLeavesPasteboardUnchanged) {
  SeedExistingContent();
  bool completion_called = false;

  regular_service_.StoreImage([[UIImage alloc] init],
                              MakeCompletion(&completion_called));

  EXPECT_TRUE(completion_called);
  ExpectExistingContentUnchanged();
}

// Tests that `StoreText` on a regular profile writes plain text without
// restrictions.
TEST_F(PasteboardServiceTest, StoreTextRegularStoresPlainTextUnrestricted) {
  bool completion_called = false;

  regular_service_.StoreText(@"hello", MakeCompletion(&completion_called));

  EXPECT_TRUE(completion_called);
  ExpectUnrestricted(fake_pasteboard_.last_options());
  ASSERT_EQ(1u, fake_pasteboard_.items().count);
  EXPECT_NSEQ(@{UTTypeUTF8PlainText.identifier : @"hello"},
              fake_pasteboard_.items()[0]);
}

// Tests that `StoreText` on an off-the-record profile writes plain text with
// local-only and expiration options.
TEST_F(PasteboardServiceTest, StoreTextOffTheRecordIsLocalOnlyAndExpires) {
  bool completion_called = false;

  otr_service_.StoreText(@"secret-tab", MakeCompletion(&completion_called));

  EXPECT_TRUE(completion_called);
  ExpectRestricted(fake_pasteboard_.last_options());
  ASSERT_EQ(1u, fake_pasteboard_.items().count);
  EXPECT_NSEQ(@{UTTypeUTF8PlainText.identifier : @"secret-tab"},
              fake_pasteboard_.items()[0]);
}

// Tests that `StoreText` with nil text clears the pasteboard on a regular
// profile.
TEST_F(PasteboardServiceTest, StoreTextRegularWithNilClearsPasteboard) {
  SeedExistingContent();
  bool completion_called = false;

  regular_service_.StoreText(nil, MakeCompletion(&completion_called));

  EXPECT_TRUE(completion_called);
  EXPECT_EQ(0u, fake_pasteboard_.items().count);
}

// Tests that `StoreText` with nil text clears the pasteboard on an
// off-the-record profile.
TEST_F(PasteboardServiceTest, StoreTextOffTheRecordWithNilClearsPasteboard) {
  SeedExistingContent();
  bool completion_called = false;

  otr_service_.StoreText(nil, MakeCompletion(&completion_called));

  EXPECT_TRUE(completion_called);
  EXPECT_EQ(0u, fake_pasteboard_.items().count);
}

// Tests that `StoreSensitiveText` on a regular profile writes with local-only
// and expiration options.
TEST_F(PasteboardServiceTest, StoreSensitiveTextRegularIsLocalOnlyAndExpires) {
  bool completion_called = false;

  regular_service_.StoreSensitiveText(@"hunter2",
                                      MakeCompletion(&completion_called));

  EXPECT_TRUE(completion_called);
  ExpectRestricted(fake_pasteboard_.last_options());
  ASSERT_EQ(1u, fake_pasteboard_.items().count);
  EXPECT_NSEQ(@{UTTypeUTF8PlainText.identifier : @"hunter2"},
              fake_pasteboard_.items()[0]);
}

// Tests that `StoreSensitiveText` on an off-the-record profile writes with
// local-only and expiration options.
TEST_F(PasteboardServiceTest,
       StoreSensitiveTextOffTheRecordIsLocalOnlyAndExpires) {
  bool completion_called = false;

  otr_service_.StoreSensitiveText(@"hunter2",
                                  MakeCompletion(&completion_called));

  EXPECT_TRUE(completion_called);
  ExpectRestricted(fake_pasteboard_.last_options());
  ASSERT_EQ(1u, fake_pasteboard_.items().count);
  EXPECT_NSEQ(@{UTTypeUTF8PlainText.identifier : @"hunter2"},
              fake_pasteboard_.items()[0]);
}

// Tests that `StoreSensitiveText` with nil text clears the pasteboard.
TEST_F(PasteboardServiceTest, StoreSensitiveTextWithNilClearsPasteboard) {
  SeedExistingContent();
  bool completion_called = false;

  regular_service_.StoreSensitiveText(nil, MakeCompletion(&completion_called));

  EXPECT_TRUE(completion_called);
  EXPECT_EQ(0u, fake_pasteboard_.items().count);
}

// Tests that `StoreItem` on a regular profile stores the item without
// restrictions.
TEST_F(PasteboardServiceTest, StoreItemRegularStoresItemUnrestricted) {
  bool completion_called = false;

  regular_service_.StoreItem(@{@"custom.uti" : @"value"},
                             MakeCompletion(&completion_called));

  EXPECT_TRUE(completion_called);
  ExpectUnrestricted(fake_pasteboard_.last_options());
  ASSERT_EQ(1u, fake_pasteboard_.items().count);
  EXPECT_NSEQ(@{@"custom.uti" : @"value"}, fake_pasteboard_.items()[0]);
}

// Tests that `StoreItem` on an off-the-record profile writes with local-only
// and expiration options.
TEST_F(PasteboardServiceTest, StoreItemOffTheRecordIsLocalOnlyAndExpires) {
  bool completion_called = false;

  otr_service_.StoreItem(@{@"custom.uti" : @"value"},
                         MakeCompletion(&completion_called));

  EXPECT_TRUE(completion_called);
  ExpectRestricted(fake_pasteboard_.last_options());
  ASSERT_EQ(1u, fake_pasteboard_.items().count);
  EXPECT_NSEQ(@{@"custom.uti" : @"value"}, fake_pasteboard_.items()[0]);
}

// Tests that `StoreItem` with a nil dictionary leaves existing content
// unchanged while running completion.
TEST_F(PasteboardServiceTest, StoreItemWithNilLeavesPasteboardUnchanged) {
  SeedExistingContent();
  bool completion_called = false;

  regular_service_.StoreItem(nil, MakeCompletion(&completion_called));

  EXPECT_TRUE(completion_called);
  ExpectExistingContentUnchanged();
}

// Tests that `Clear` removes existing pasteboard content and runs completion.
TEST_F(PasteboardServiceTest, ClearRemovesExistingContent) {
  SeedExistingContent();
  bool completion_called = false;

  regular_service_.Clear(MakeCompletion(&completion_called));

  EXPECT_TRUE(completion_called);
  EXPECT_EQ(0u, fake_pasteboard_.items().count);
}

// Tests that `Shutdown` invalidates weak pointers returned by `AsWeakPtr`.
TEST_F(PasteboardServiceTest, ShutdownInvalidatesWeakPtr) {
  base::WeakPtr<PasteboardService> weak_service = regular_service_.AsWeakPtr();
  ASSERT_TRUE(weak_service);

  regular_service_.Shutdown();

  EXPECT_FALSE(weak_service);
}

}  // namespace
