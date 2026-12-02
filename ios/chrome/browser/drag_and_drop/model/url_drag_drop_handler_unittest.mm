// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/drag_and_drop/model/url_drag_drop_handler.h"

#import <UIKit/UIKit.h>

#import <memory>

#import "base/strings/sys_string_conversions.h"
#import "ios/chrome/browser/drag_and_drop/model/drag_item_util.h"
#import "ios/chrome/browser/drag_and_drop/model/fake_url_drop_session.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/web_state_id.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

// Fake `URLDropDelegate` that records drop callbacks for testing.
@interface URLDragDropHandlerTestFakeDropDelegate : NSObject <URLDropDelegate>
// Value returned by `canHandleURLDropInView:`. Defaults to `YES`.
@property(nonatomic, assign) BOOL canHandleDrop;
// Number of times `view:didDropURL:atPoint:` was called.
@property(nonatomic, assign) NSInteger didDropCount;
// Last URL passed to `view:didDropURL:atPoint:`.
@property(nonatomic, assign) GURL lastDroppedURL;
// Last point passed to `view:didDropURL:atPoint:`.
@property(nonatomic, assign) CGPoint lastDropPoint;
@end

@implementation URLDragDropHandlerTestFakeDropDelegate

- (instancetype)init {
  self = [super init];
  if (self) {
    _canHandleDrop = YES;
  }
  return self;
}

#pragma mark - URLDropDelegate

- (BOOL)canHandleURLDropInView:(UIView*)view {
  return self.canHandleDrop;
}

- (void)view:(UIView*)view didDropURL:(const GURL&)URL atPoint:(CGPoint)point {
  self.didDropCount++;
  self.lastDroppedURL = URL;
  self.lastDropPoint = point;
}

@end

namespace {

constexpr CGPoint kDropPoint = {12.0, 34.0};

class URLDragDropHandlerTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    profile_ = TestProfileIOS::Builder().Build();
    delegate_ = [[URLDragDropHandlerTestFakeDropDelegate alloc] init];
    handler_ = [[URLDragDropHandler alloc] init];
    handler_.dropDelegate = delegate_;
    view_ = [[UIView alloc] init];
    interaction_ = [[UIDropInteraction alloc] initWithDelegate:handler_];
    [view_ addInteraction:interaction_];
  }

  // Drops a single `UIDragItem` initialized with `url_string` and
  // `local_object` onto `interaction_` (`local_object` may be `nil` to
  // simulate an external drop).
  void PerformDropWithURLString(NSString* url_string, id local_object) {
    NSURL* ns_url = [NSURL URLWithString:url_string];
    ASSERT_TRUE(ns_url);
    UIDragItem* drag_item = [[UIDragItem alloc]
        initWithItemProvider:[[NSItemProvider alloc] initWithObject:ns_url]];
    drag_item.localObject = local_object;
    FakeURLDropSession* session =
        [[FakeURLDropSession alloc] initWithItems:@[ drag_item ]
                                        loadedURL:ns_url];
    session.dropLocation = kDropPoint;
    [handler_ dropInteraction:interaction_ performDrop:session];
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  URLDragDropHandlerTestFakeDropDelegate* delegate_;
  URLDragDropHandler* handler_;
  UIView* view_;
  UIDropInteraction* interaction_;
};

// Tests that external HTTP and HTTPS URL drops are forwarded to the delegate.
TEST_F(URLDragDropHandlerTest, AllowsExternalHTTPAndHTTPSDrops) {
  ASSERT_NO_FATAL_FAILURE(
      PerformDropWithURLString(@"https://example.com/path", nil));
  EXPECT_EQ(1, delegate_.didDropCount);
  EXPECT_EQ(GURL("https://example.com/path"), delegate_.lastDroppedURL);
  EXPECT_TRUE(CGPointEqualToPoint(kDropPoint, delegate_.lastDropPoint));

  ASSERT_NO_FATAL_FAILURE(PerformDropWithURLString(@"http://example.com", nil));
  EXPECT_EQ(2, delegate_.didDropCount);
  EXPECT_EQ(GURL("http://example.com"), delegate_.lastDroppedURL);
}

// Tests that external non-HTTP/HTTPS URL drops are rejected.
TEST_F(URLDragDropHandlerTest, RejectsExternalDisallowedSchemeDrops) {
  NSArray<NSString*>* disallowed_urls = @[
    @"javascript:alert(1)",
    @"chrome://settings",
    @"file:///etc/passwd",
    @"data:text/html,<h1>test</h1>",
  ];

  for (NSString* url_string in disallowed_urls) {
    ASSERT_NO_FATAL_FAILURE(PerformDropWithURLString(url_string, nil));
    EXPECT_EQ(0, delegate_.didDropCount) << base::SysNSStringToUTF8(url_string);
  }
}

// Tests that non-Chrome `localObject` items still enforce HTTP/HTTPS checks.
TEST_F(URLDragDropHandlerTest, RejectsUnknownLocalObjectDisallowedSchemeDrops) {
  ASSERT_NO_FATAL_FAILURE(PerformDropWithURLString(
      @"chrome://settings", [NSURL URLWithString:@"chrome://settings"]));
  EXPECT_EQ(0, delegate_.didDropCount);

  ASSERT_NO_FATAL_FAILURE(PerformDropWithURLString(@"javascript:alert(1)",
                                                   [[NSObject alloc] init]));
  EXPECT_EQ(0, delegate_.didDropCount);
}

// Tests that Chrome-originated `URLInfo` and `TabInfo` drag items are allowed.
TEST_F(URLDragDropHandlerTest, AllowsChromeDragItems) {
  URLInfo* url_info = [[URLInfo alloc] initWithURL:GURL("chrome://settings")
                                             title:@"Settings"];
  ASSERT_NO_FATAL_FAILURE(
      PerformDropWithURLString(@"chrome://settings", url_info));
  EXPECT_EQ(1, delegate_.didDropCount);
  EXPECT_EQ(GURL("chrome://settings"), delegate_.lastDroppedURL);

  TabInfo* tab_info =
      [[TabInfo alloc] initWithTabID:web::WebStateID::NewUnique()
                             profile:profile_.get()];
  ASSERT_NO_FATAL_FAILURE(
      PerformDropWithURLString(@"chrome://version", tab_info));
  EXPECT_EQ(2, delegate_.didDropCount);
  EXPECT_EQ(GURL("chrome://version"), delegate_.lastDroppedURL);
}

// Tests that an empty loaded URL list is safely ignored without crashing.
TEST_F(URLDragDropHandlerTest, RejectsEmptyLoadedURLs) {
  UIDragItem* drag_item =
      [[UIDragItem alloc] initWithItemProvider:[[NSItemProvider alloc] init]];
  FakeURLDropSession* session =
      [[FakeURLDropSession alloc] initWithItems:@[ drag_item ] loadedURL:nil];
  [handler_ dropInteraction:interaction_ performDrop:session];
  EXPECT_EQ(0, delegate_.didDropCount);
}

// Tests that multi-item drop sessions are not treated as single Chrome items
// and reject non-HTTP/HTTPS URLs.
TEST_F(URLDragDropHandlerTest, RejectsMultiItemDisallowedSchemeDrops) {
  NSURL* disallowed_url = [NSURL URLWithString:@"chrome://settings"];
  UIDragItem* chrome_item = [[UIDragItem alloc]
      initWithItemProvider:[[NSItemProvider alloc]
                               initWithObject:disallowed_url]];
  chrome_item.localObject =
      [[URLInfo alloc] initWithURL:GURL("chrome://settings") title:@"Settings"];

  UIDragItem* external_item = [[UIDragItem alloc]
      initWithItemProvider:[[NSItemProvider alloc]
                               initWithObject:disallowed_url]];

  FakeURLDropSession* session =
      [[FakeURLDropSession alloc] initWithItems:@[ chrome_item, external_item ]
                                      loadedURL:disallowed_url];
  [handler_ dropInteraction:interaction_ performDrop:session];
  EXPECT_EQ(0, delegate_.didDropCount);
}

// Tests that a drop is ignored without calling the delegate if the target
// `UIView` is deallocated before the asynchronous URL load completes.
TEST_F(URLDragDropHandlerTest, IgnoresDropWhenViewIsDeallocated) {
  NSURL* ns_url = [NSURL URLWithString:@"https://example.com/path"];
  UIDragItem* drag_item = [[UIDragItem alloc]
      initWithItemProvider:[[NSItemProvider alloc] initWithObject:ns_url]];
  FakeURLDropSession* session =
      [[FakeURLDropSession alloc] initWithItems:@[ drag_item ]
                                      loadedURL:ns_url];
  session.shouldDeferCompletion = YES;

  __weak UIView* weak_view = nil;
  @autoreleasepool {
    UIView* transient_view = [[UIView alloc] init];
    UIDropInteraction* transient_interaction =
        [[UIDropInteraction alloc] initWithDelegate:handler_];
    [transient_view addInteraction:transient_interaction];
    weak_view = transient_view;

    [handler_ dropInteraction:transient_interaction performDrop:session];
  }

  ASSERT_FALSE(weak_view);
  [session completeDeferredLoad];
  EXPECT_EQ(0, delegate_.didDropCount);
}

}  // namespace
