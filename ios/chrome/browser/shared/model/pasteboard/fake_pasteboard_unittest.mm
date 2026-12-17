// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/model/pasteboard/fake_pasteboard.h"

#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#import <memory>
#import <optional>
#import <string>
#import <vector>

#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "components/keyed_service/core/keyed_service.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_service.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_write_options.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/web/public/test/web_task_environment.h"
#import "net/base/apple/url_conversions.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

namespace {

constexpr char kTestURL[] = "https://example.com/";
constexpr char kSecondaryTestURL[] = "https://chromium.org/";

// Returns valid `NSData` UTF-8 bytes for `value`.
NSData* UTF8Data(const std::string& value) {
  return [NSData dataWithBytes:value.data() length:value.size()];
}

class FakePasteboardTest : public PlatformTest {
 protected:
  web::WebTaskEnvironment task_environment_;
};

// Tests that a new `FakePasteboard` starts empty with zero writes.
TEST_F(FakePasteboardTest, InitialState) {
  FakePasteboard fake_pasteboard;

  EXPECT_EQ(0u, fake_pasteboard.write_count());
  EXPECT_EQ(0u, fake_pasteboard.items().count);
  EXPECT_EQ(std::nullopt, fake_pasteboard.StoredURL());
  EXPECT_EQ(std::nullopt, fake_pasteboard.StoredURLs());
  EXPECT_EQ(nil, fake_pasteboard.StoredText());
  EXPECT_FALSE(fake_pasteboard.StoredTextAndURL().has_value());
  EXPECT_EQ(std::nullopt, fake_pasteboard.last_options());
  EXPECT_EQ(std::nullopt, fake_pasteboard.last_is_off_the_record());
}

// Tests `StoreURL`, `StoreURLs`, `StoreText`, `StoreSensitiveText`,
// `StoreTextAndURL`, `Clear`, overwrite, and `Reset()`.
TEST_F(FakePasteboardTest, RecordsPayloadsAndResets) {
  FakePasteboard fake_pasteboard;
  PasteboardService service = fake_pasteboard.CreateService();

  service.StoreURL(GURL(kTestURL));
  EXPECT_EQ(1u, fake_pasteboard.write_count());
  EXPECT_EQ(GURL(kTestURL), fake_pasteboard.StoredURL());
  EXPECT_EQ((std::vector<GURL>{GURL(kTestURL)}), fake_pasteboard.StoredURLs());
  EXPECT_EQ(nil, fake_pasteboard.StoredText());
  EXPECT_FALSE(fake_pasteboard.StoredTextAndURL().has_value());
  ASSERT_TRUE(fake_pasteboard.last_is_off_the_record().has_value());
  EXPECT_FALSE(*fake_pasteboard.last_is_off_the_record());

  const std::vector<GURL> urls = {GURL(kTestURL), GURL(kSecondaryTestURL)};
  service.StoreURLs(urls);
  EXPECT_EQ(2u, fake_pasteboard.write_count());
  EXPECT_EQ(std::nullopt, fake_pasteboard.StoredURL());
  EXPECT_EQ(urls, fake_pasteboard.StoredURLs());

  service.StoreSensitiveText(@"secret");
  EXPECT_EQ(3u, fake_pasteboard.write_count());
  EXPECT_NSEQ(@"secret", fake_pasteboard.StoredText());
  EXPECT_EQ(std::nullopt, fake_pasteboard.StoredURL());
  ASSERT_TRUE(fake_pasteboard.last_options().has_value());
  EXPECT_TRUE(fake_pasteboard.last_options()->local_only);
  EXPECT_EQ(kRestrictedPasteboardExpiration,
            fake_pasteboard.last_options()->expiration);

  service.StoreTextAndURL(@"Example", GURL(kTestURL));
  EXPECT_EQ(4u, fake_pasteboard.write_count());
  std::optional<FakePasteboard::TextAndURL> text_and_url =
      fake_pasteboard.StoredTextAndURL();
  ASSERT_TRUE(text_and_url.has_value());
  EXPECT_NSEQ(@"Example", text_and_url->text);
  EXPECT_EQ(GURL(kTestURL), text_and_url->url);
  EXPECT_EQ(std::nullopt, fake_pasteboard.StoredURL());
  EXPECT_EQ(std::nullopt, fake_pasteboard.StoredURLs());
  EXPECT_EQ(nil, fake_pasteboard.StoredText());

  service.Clear();
  EXPECT_EQ(5u, fake_pasteboard.write_count());
  EXPECT_EQ(0u, fake_pasteboard.items().count);
  EXPECT_EQ(std::nullopt, fake_pasteboard.StoredURL());
  EXPECT_EQ(std::nullopt, fake_pasteboard.StoredURLs());

  fake_pasteboard.Reset();
  EXPECT_EQ(0u, fake_pasteboard.write_count());
  EXPECT_EQ(0u, fake_pasteboard.items().count);
  EXPECT_EQ(std::nullopt, fake_pasteboard.last_options());
  EXPECT_EQ(std::nullopt, fake_pasteboard.last_is_off_the_record());
}

// Tests that `StoredURL()` and `StoredURLs()` reject malformed or mixed items.
TEST_F(FakePasteboardTest, StoredURLRejectsMalformedItems) {
  FakePasteboard fake_pasteboard;
  PasteboardService service = fake_pasteboard.CreateService();
  NSURL* valid_ns_url = net::NSURLWithGURL(GURL(kTestURL));
  NSData* valid_data = UTF8Data(kTestURL);

  // Wrong UTTypeURL value type.
  service.StoreItem(@{
    UTTypeURL.identifier : @"https://example.com/",
    UTTypeUTF8PlainText.identifier : valid_data,
  });
  EXPECT_EQ(std::nullopt, fake_pasteboard.StoredURL());
  EXPECT_EQ(std::nullopt, fake_pasteboard.StoredURLs());

  // UTTypeUTF8PlainText stored as NSString instead of NSData.
  service.StoreItem(@{
    UTTypeURL.identifier : valid_ns_url,
    UTTypeUTF8PlainText.identifier : @"https://example.com/",
  });
  EXPECT_EQ(std::nullopt, fake_pasteboard.StoredURL());

  // Mismatched UTTypeUTF8PlainText NSData.
  service.StoreItem(@{
    UTTypeURL.identifier : valid_ns_url,
    UTTypeUTF8PlainText.identifier : UTF8Data(kSecondaryTestURL),
  });
  EXPECT_EQ(std::nullopt, fake_pasteboard.StoredURL());

  // Extra unexpected key.
  service.StoreItem(@{
    UTTypeURL.identifier : valid_ns_url,
    UTTypeUTF8PlainText.identifier : valid_data,
    UTTypeText.identifier : @"extra",
  });
  EXPECT_EQ(std::nullopt, fake_pasteboard.StoredURL());

  // Direct Callback() mixed valid and malformed items rejected by StoredURLs().
  bool completion_called = false;
  fake_pasteboard.Callback().Run(
      @[
        @{
          UTTypeURL.identifier : valid_ns_url,
          UTTypeUTF8PlainText.identifier : valid_data,
        },
        @{UTTypeUTF8PlainText.identifier : @"non-url"},
      ],
      PasteboardWriteOptions{},
      base::BindOnce([](bool* called) { *called = true; },
                     &completion_called));
  EXPECT_TRUE(completion_called);
  EXPECT_EQ(std::nullopt, fake_pasteboard.StoredURLs());
}

// Tests that `StoredText()` and `StoredTextAndURL()` reject wrong UTIs, wrong
// types, extra keys, and wrong item order.
TEST_F(FakePasteboardTest, StoredTextAndStoredTextAndURLRejectMalformedItems) {
  FakePasteboard fake_pasteboard;
  PasteboardService service = fake_pasteboard.CreateService();
  NSURL* valid_ns_url = net::NSURLWithGURL(GURL(kTestURL));
  NSData* valid_url_data = UTF8Data(kTestURL);

  // StoredText() rejects UTTypePlainText, UTTypeText, NSData, and extra keys.
  service.StoreItem(@{UTTypePlainText.identifier : @"plain"});
  EXPECT_EQ(nil, fake_pasteboard.StoredText());

  service.StoreItem(@{UTTypeText.identifier : @"text"});
  EXPECT_EQ(nil, fake_pasteboard.StoredText());

  service.StoreItem(@{UTTypeUTF8PlainText.identifier : UTF8Data("bytes")});
  EXPECT_EQ(nil, fake_pasteboard.StoredText());

  service.StoreItem(@{
    UTTypeUTF8PlainText.identifier : @"text",
    UTTypeText.identifier : @"extra",
  });
  EXPECT_EQ(nil, fake_pasteboard.StoredText());

  // Reversed item order rejected by StoredTextAndURL().
  fake_pasteboard.Callback().Run(
      @[
        @{
          UTTypeText.identifier : @"Example",
          UTTypeUTF8PlainText.identifier : UTF8Data("Example"),
        },
        @{
          UTTypeURL.identifier : valid_ns_url,
          UTTypeUTF8PlainText.identifier : valid_url_data,
        },
      ],
      PasteboardWriteOptions{}, base::DoNothing());
  EXPECT_FALSE(fake_pasteboard.StoredTextAndURL().has_value());

  // Wrong text UTI (UTTypePlainText instead of UTTypeText) rejected.
  fake_pasteboard.Callback().Run(
      @[
        @{
          UTTypeURL.identifier : valid_ns_url,
          UTTypeUTF8PlainText.identifier : valid_url_data,
        },
        @{
          UTTypePlainText.identifier : @"Example",
          UTTypeUTF8PlainText.identifier : UTF8Data("Example"),
        },
      ],
      PasteboardWriteOptions{}, base::DoNothing());
  EXPECT_FALSE(fake_pasteboard.StoredTextAndURL().has_value());
}

// Tests `GetTestingFactory()` metadata for regular vs off-the-record profiles
// and `Callback()` clearing `last_is_off_the_record()` to `std::nullopt`.
TEST_F(FakePasteboardTest, FactoryAndCallbackMetadata) {
  FakePasteboard fake_pasteboard;
  std::unique_ptr<TestProfileIOS> regular_profile =
      TestProfileIOS::Builder().Build();
  TestProfileIOS* otr_profile =
      regular_profile->CreateOffTheRecordProfileWithTestingFactories({});

  std::unique_ptr<KeyedService> regular_service =
      fake_pasteboard.GetTestingFactory().Run(*regular_profile);
  static_cast<PasteboardService*>(regular_service.get())->StoreText(@"reg");
  ASSERT_TRUE(fake_pasteboard.last_is_off_the_record().has_value());
  EXPECT_FALSE(*fake_pasteboard.last_is_off_the_record());
  EXPECT_NSEQ(@"reg", fake_pasteboard.StoredText());

  std::unique_ptr<KeyedService> otr_service =
      fake_pasteboard.GetTestingFactory().Run(*otr_profile);
  static_cast<PasteboardService*>(otr_service.get())->StoreText(@"otr");
  ASSERT_TRUE(fake_pasteboard.last_is_off_the_record().has_value());
  EXPECT_TRUE(*fake_pasteboard.last_is_off_the_record());
  EXPECT_NSEQ(@"otr", fake_pasteboard.StoredText());

  PasteboardService callback_service(/*is_off_the_record=*/false,
                                     fake_pasteboard.Callback());
  callback_service.StoreText(@"cb");
  EXPECT_EQ(3u, fake_pasteboard.write_count());
  EXPECT_EQ(std::nullopt, fake_pasteboard.last_is_off_the_record());
  EXPECT_NSEQ(@"cb", fake_pasteboard.StoredText());
}

// Tests that writes after `FakePasteboard` is destroyed do not crash and still
// run their completion closures.
TEST_F(FakePasteboardTest, PostDestructionWritesRunCompletion) {
  std::unique_ptr<TestProfileIOS> profile = TestProfileIOS::Builder().Build();
  auto fake_pasteboard = std::make_unique<FakePasteboard>();

  PasteboardService::WriteItemsCallback callback = fake_pasteboard->Callback();
  PasteboardService service = fake_pasteboard->CreateService();
  KeyedServiceTestingFactoryIOS factory = fake_pasteboard->GetTestingFactory();
  fake_pasteboard.reset();

  bool callback_completed = false;
  callback.Run(
      @ [], PasteboardWriteOptions {},
      base::BindOnce([](bool* called) { *called = true; },
                     &callback_completed));
  EXPECT_TRUE(callback_completed);

  bool service_completed = false;
  service.StoreText(
      @"after",
      base::BindOnce([](bool* called) { *called = true; }, &service_completed));
  EXPECT_TRUE(service_completed);

  std::unique_ptr<KeyedService> built_service =
      std::move(factory).Run(*profile);
  bool factory_service_completed = false;
  static_cast<PasteboardService*>(built_service.get())
      ->StoreText(@"after", base::BindOnce([](bool* called) { *called = true; },
                                           &factory_service_completed));
  EXPECT_TRUE(factory_service_completed);
}

}  // namespace
