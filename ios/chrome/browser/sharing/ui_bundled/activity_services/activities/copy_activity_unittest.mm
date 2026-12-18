// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/sharing/ui_bundled/activity_services/activities/copy_activity.h"

#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#import <optional>
#import <vector>

#import "ios/chrome/browser/shared/model/pasteboard/fake_pasteboard.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_service.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_write_options.h"
#import "ios/chrome/browser/sharing/ui_bundled/activity_services/data/share_image_data.h"
#import "ios/chrome/browser/sharing/ui_bundled/activity_services/data/share_to_data.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "ui/base/test/ios/ui_image_test_utils.h"
#import "url/gurl.h"

// CopyActivity subclass recording completion notifications without OCMock.
@interface TestCopyActivity : CopyActivity

// Whether `-activityDidFinish:` was called.
@property(nonatomic, readonly, getter=isFinished) BOOL finished;

// Value passed to the last `-activityDidFinish:` call.
@property(nonatomic, readonly, getter=isCompleted) BOOL completed;

@end

@implementation TestCopyActivity

#pragma mark - UIActivity

- (void)activityDidFinish:(BOOL)completed {
  _finished = YES;
  _completed = completed;
  [super activityDidFinish:completed];
}

@end

namespace {
const char kTestShareURL[] = "https://www.google.com/";
const char kTestVisibleURL[] = "https://google.com/";
const char kSecondaryTestShareURL[] = "https://www.example.com/";
const char kSecondaryTestVisibleURL[] = "https://example.com/";
NSString* const kTestAdditionaText = @"Foo Bar";
NSString* const kTestImageTitle = @"QR Code";
}  // namespace

// Test fixture for covering the CopyActivity class.
class CopyActivityTest : public PlatformTest {
 protected:
  // Creates a ShareToData instance with the given `additional_text`.
  ShareToData* CreateData(NSString* additional_text) {
    return CreateData(kTestShareURL, kTestVisibleURL, additional_text);
  }

  ShareToData* CreateSecondaryData() {
    return CreateData(kSecondaryTestShareURL, kSecondaryTestVisibleURL,
                      /*additional_text=*/nil);
  }

  ShareToData* CreateData(std::string share_url,
                          std::string visible_url,
                          NSString* additional_text) {
    return [[ShareToData alloc] initWithShareURL:GURL(share_url)
                                      visibleURL:GURL(visible_url)
                                           title:@"Some Title"
                                  additionalText:additional_text
                                 isOriginalTitle:YES
                                 isPagePrintable:YES
                                isPageSearchable:YES
                                canSendTabToSelf:YES
                                       userAgent:web::UserAgentType::MOBILE
                                       thumbnail:nil
                                    linkMetadata:nil];
  }

  FakePasteboard fake_pasteboard_;
  PasteboardService pasteboard_service_ = fake_pasteboard_.CreateService();
};

// Tests that the activity can be performed while connected.
TEST_F(CopyActivityTest, ActivityEnabled) {
  ShareToData* data = CreateData(nil);
  CopyActivity* activity =
      [[CopyActivity alloc] initWithDataItems:@[ data ]
                            pasteboardService:&pasteboard_service_];

  EXPECT_TRUE([activity canPerformWithActivityItems:@[]]);
  [activity disconnect];
}

// Tests that the activity becomes disabled after disconnect.
TEST_F(CopyActivityTest, ActivityDisabledAfterDisconnect) {
  ShareToData* data = CreateData(nil);
  CopyActivity* activity =
      [[CopyActivity alloc] initWithDataItems:@[ data ]
                            pasteboardService:&pasteboard_service_];

  [activity disconnect];
  EXPECT_FALSE([activity canPerformWithActivityItems:@[]]);
}

// Tests that performing the activity after `-disconnect` finishes with `NO`
// and does not write to the pasteboard.
TEST_F(CopyActivityTest, PerformActivityAfterDisconnectDoesNotWrite) {
  ShareToData* data = CreateData(nil);
  TestCopyActivity* activity =
      [[TestCopyActivity alloc] initWithDataItems:@[ data ]
                                pasteboardService:&pasteboard_service_];

  [activity disconnect];
  [activity performActivity];

  EXPECT_TRUE(activity.finished);
  EXPECT_FALSE(activity.completed);
  EXPECT_EQ(0u, fake_pasteboard_.write_count());
}

// Tests that executing the activity with just a URL copies it.
TEST_F(CopyActivityTest, ExecuteActivityJustURL) {
  ShareToData* data = CreateData(nil);
  TestCopyActivity* activity =
      [[TestCopyActivity alloc] initWithDataItems:@[ data ]
                                pasteboardService:&pasteboard_service_];

  [activity performActivity];

  EXPECT_TRUE(activity.finished);
  EXPECT_TRUE(activity.completed);
  EXPECT_EQ((std::vector<GURL>{GURL(kTestShareURL)}),
            fake_pasteboard_.StoredURLs());
  [activity disconnect];
}

// Tests that executing the activity with two URLs copies them.
TEST_F(CopyActivityTest, ExecuteActivityMultipleURLs) {
  ShareToData* data = CreateData(nil);
  TestCopyActivity* activity = [[TestCopyActivity alloc]
      initWithDataItems:@[ data, CreateSecondaryData() ]
      pasteboardService:&pasteboard_service_];

  [activity performActivity];

  EXPECT_TRUE(activity.finished);
  EXPECT_TRUE(activity.completed);
  EXPECT_EQ(
      (std::vector<GURL>{GURL(kTestShareURL), GURL(kSecondaryTestShareURL)}),
      fake_pasteboard_.StoredURLs());
  [activity disconnect];
}

// Tests that executing the activity with a URL and additional text copies them.
TEST_F(CopyActivityTest, ExecuteActivityURLAndAdditionalText) {
  ShareToData* data = CreateData(kTestAdditionaText);
  TestCopyActivity* activity =
      [[TestCopyActivity alloc] initWithDataItems:@[ data ]
                                pasteboardService:&pasteboard_service_];

  [activity performActivity];

  EXPECT_TRUE(activity.finished);
  EXPECT_TRUE(activity.completed);
  std::optional<FakePasteboard::TextAndURL> stored =
      fake_pasteboard_.StoredTextAndURL();
  ASSERT_TRUE(stored.has_value());
  EXPECT_EQ(GURL(kTestShareURL), stored->url);
  EXPECT_NSEQ(kTestAdditionaText, stored->text);
  [activity disconnect];
}

// Tests that an image copy activity is enabled when `image` is non-nil.
TEST_F(CopyActivityTest, ImageActivityEnabledWhenImageNonNil) {
  UIImage* image = ui::test::uiimage_utils::UIImageWithSizeAndSolidColor(
      CGSizeMake(1, 1), UIColor.blackColor);
  ShareImageData* valid_data =
      [[ShareImageData alloc] initWithImage:image title:kTestImageTitle];
  CopyActivity* valid_activity =
      [[CopyActivity alloc] initWithImageData:valid_data
                            pasteboardService:&pasteboard_service_];
  EXPECT_TRUE([valid_activity canPerformWithActivityItems:@[]]);
  [valid_activity disconnect];
}

// Tests that an image copy activity is disabled when `image` is nil or after
// `-disconnect`.
TEST_F(CopyActivityTest, ImageActivityDisabledWhenImageNilOrDisconnected) {
  UIImage* image = ui::test::uiimage_utils::UIImageWithSizeAndSolidColor(
      CGSizeMake(1, 1), UIColor.blackColor);
  ShareImageData* valid_data =
      [[ShareImageData alloc] initWithImage:image title:kTestImageTitle];
  CopyActivity* disconnected_activity =
      [[CopyActivity alloc] initWithImageData:valid_data
                            pasteboardService:&pasteboard_service_];
  [disconnected_activity disconnect];
  EXPECT_FALSE([disconnected_activity canPerformWithActivityItems:@[]]);

  ShareImageData* nil_data =
      [[ShareImageData alloc] initWithImage:nil title:kTestImageTitle];
  CopyActivity* nil_activity =
      [[CopyActivity alloc] initWithImageData:nil_data
                            pasteboardService:&pasteboard_service_];
  EXPECT_FALSE([nil_activity canPerformWithActivityItems:@[]]);
  [nil_activity disconnect];
}

// Tests that executing an image copy activity in a regular profile stores PNG
// data without local-only or expiration options.
TEST_F(CopyActivityTest, ExecuteActivityImageRegular) {
  UIImage* image = ui::test::uiimage_utils::UIImageWithSizeAndSolidColor(
      CGSizeMake(1, 1), UIColor.blackColor);
  NSData* expected_png = UIImagePNGRepresentation(image);
  ASSERT_TRUE(expected_png);
  ShareImageData* data = [[ShareImageData alloc] initWithImage:image
                                                         title:kTestImageTitle];
  TestCopyActivity* activity =
      [[TestCopyActivity alloc] initWithImageData:data
                                pasteboardService:&pasteboard_service_];

  [activity performActivity];

  EXPECT_TRUE(activity.finished);
  EXPECT_TRUE(activity.completed);
  ASSERT_TRUE(fake_pasteboard_.last_options().has_value());
  EXPECT_FALSE(fake_pasteboard_.last_options()->local_only);
  EXPECT_EQ(std::nullopt, fake_pasteboard_.last_options()->expiration);
  ASSERT_EQ(1u, fake_pasteboard_.items().count);
  EXPECT_NSEQ(@{UTTypePNG.identifier : expected_png},
              fake_pasteboard_.items()[0]);
  [activity disconnect];
}

// Tests that executing an image copy activity in an off-the-record profile
// stores PNG data with local-only and expiration options.
TEST_F(CopyActivityTest, ExecuteActivityImageOffTheRecord) {
  PasteboardService otr_service(/*is_off_the_record=*/true,
                                fake_pasteboard_.Callback());
  UIImage* image = ui::test::uiimage_utils::UIImageWithSizeAndSolidColor(
      CGSizeMake(1, 1), UIColor.blackColor);
  NSData* expected_png = UIImagePNGRepresentation(image);
  ASSERT_TRUE(expected_png);
  ShareImageData* data = [[ShareImageData alloc] initWithImage:image
                                                         title:kTestImageTitle];
  TestCopyActivity* activity =
      [[TestCopyActivity alloc] initWithImageData:data
                                pasteboardService:&otr_service];

  [activity performActivity];

  EXPECT_TRUE(activity.finished);
  EXPECT_TRUE(activity.completed);
  ASSERT_TRUE(fake_pasteboard_.last_options().has_value());
  EXPECT_TRUE(fake_pasteboard_.last_options()->local_only);
  EXPECT_EQ(kRestrictedPasteboardExpiration,
            fake_pasteboard_.last_options()->expiration);
  ASSERT_EQ(1u, fake_pasteboard_.items().count);
  EXPECT_NSEQ(@{UTTypePNG.identifier : expected_png},
              fake_pasteboard_.items()[0]);
  [activity disconnect];
}

// Tests that executing an image copy activity with nil image or after
// `-disconnect` finishes with `NO` and does not write to the pasteboard.
TEST_F(CopyActivityTest, ExecuteActivityImageFailurePaths) {
  ShareImageData* nil_data =
      [[ShareImageData alloc] initWithImage:nil title:kTestImageTitle];
  TestCopyActivity* nil_activity =
      [[TestCopyActivity alloc] initWithImageData:nil_data
                                pasteboardService:&pasteboard_service_];
  [nil_activity performActivity];
  EXPECT_TRUE(nil_activity.finished);
  EXPECT_FALSE(nil_activity.completed);
  EXPECT_EQ(0u, fake_pasteboard_.write_count());
  [nil_activity disconnect];

  UIImage* image = ui::test::uiimage_utils::UIImageWithSizeAndSolidColor(
      CGSizeMake(1, 1), UIColor.blackColor);
  ShareImageData* valid_data =
      [[ShareImageData alloc] initWithImage:image title:kTestImageTitle];
  TestCopyActivity* disconnected_activity =
      [[TestCopyActivity alloc] initWithImageData:valid_data
                                pasteboardService:&pasteboard_service_];
  [disconnected_activity disconnect];
  [disconnected_activity performActivity];
  EXPECT_TRUE(disconnected_activity.finished);
  EXPECT_FALSE(disconnected_activity.completed);
  EXPECT_EQ(0u, fake_pasteboard_.write_count());
}
