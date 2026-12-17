// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/sharing/ui_bundled/activity_services/activities/copy_activity.h"

#import <optional>
#import <vector>

#import "ios/chrome/browser/shared/model/pasteboard/fake_pasteboard.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_service.h"
#import "ios/chrome/browser/sharing/ui_bundled/activity_services/data/share_to_data.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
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
