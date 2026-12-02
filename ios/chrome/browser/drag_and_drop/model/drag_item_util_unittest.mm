// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/drag_and_drop/model/drag_item_util.h"

#import <UIKit/UIKit.h>

#import <memory>

#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/web_state_id.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

namespace {

class DragItemUtilTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    profile_ = TestProfileIOS::Builder().Build();
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
};

// Tests that `IsChromeDragItem` returns true only for `URLInfo` and `TabInfo`.
TEST_F(DragItemUtilTest, IsChromeDragItem) {
  EXPECT_FALSE(IsChromeDragItem(nil));

  NSURL* external_url = [NSURL URLWithString:@"https://example.com"];
  UIDragItem* external_item = [[UIDragItem alloc]
      initWithItemProvider:[[NSItemProvider alloc]
                               initWithObject:external_url]];
  EXPECT_FALSE(IsChromeDragItem(external_item));

  UIDragItem* unknown_local_object_item =
      [[UIDragItem alloc] initWithItemProvider:[[NSItemProvider alloc] init]];
  unknown_local_object_item.localObject = [[NSObject alloc] init];
  EXPECT_FALSE(IsChromeDragItem(unknown_local_object_item));

  UIDragItem* nsurl_local_object_item =
      [[UIDragItem alloc] initWithItemProvider:[[NSItemProvider alloc] init]];
  nsurl_local_object_item.localObject =
      [NSURL URLWithString:@"https://example.com"];
  EXPECT_FALSE(IsChromeDragItem(nsurl_local_object_item));

  UIDragItem* url_info_item =
      [[UIDragItem alloc] initWithItemProvider:[[NSItemProvider alloc] init]];
  url_info_item.localObject =
      [[URLInfo alloc] initWithURL:GURL("chrome://settings") title:@"Settings"];
  EXPECT_TRUE(IsChromeDragItem(url_info_item));

  UIDragItem* tab_info_item =
      [[UIDragItem alloc] initWithItemProvider:[[NSItemProvider alloc] init]];
  tab_info_item.localObject =
      [[TabInfo alloc] initWithTabID:web::WebStateID::NewUnique()
                             profile:profile_.get()];
  EXPECT_TRUE(IsChromeDragItem(tab_info_item));
}

// Tests that `IsAllowedDropURL` enforces HTTP/HTTPS for non-Chrome drag items
// and accepts valid Chrome-originated drag items.
TEST_F(DragItemUtilTest, IsAllowedDropURL) {
  // Non-Chrome drops only allow valid HTTP/HTTPS URLs.
  EXPECT_TRUE(IsAllowedDropURL(GURL("http://example.com"),
                               /*is_chrome_drag_item=*/false));
  EXPECT_TRUE(IsAllowedDropURL(GURL("https://example.com/path?q=1"),
                               /*is_chrome_drag_item=*/false));

  EXPECT_FALSE(IsAllowedDropURL(GURL(), /*is_chrome_drag_item=*/false));
  EXPECT_FALSE(
      IsAllowedDropURL(GURL("not a url"), /*is_chrome_drag_item=*/false));
  EXPECT_FALSE(IsAllowedDropURL(GURL("javascript:alert(1)"),
                                /*is_chrome_drag_item=*/false));
  EXPECT_FALSE(IsAllowedDropURL(GURL("chrome://settings"),
                                /*is_chrome_drag_item=*/false));
  EXPECT_FALSE(IsAllowedDropURL(GURL("chrome://crash"),
                                /*is_chrome_drag_item=*/false));
  EXPECT_FALSE(IsAllowedDropURL(GURL("file:///etc/passwd"),
                                /*is_chrome_drag_item=*/false));
  EXPECT_FALSE(IsAllowedDropURL(GURL("data:text/html,<h1>test</h1>"),
                                /*is_chrome_drag_item=*/false));
  EXPECT_FALSE(
      IsAllowedDropURL(GURL("about:blank"), /*is_chrome_drag_item=*/false));
  EXPECT_FALSE(
      IsAllowedDropURL(GURL("tel:123456"), /*is_chrome_drag_item=*/false));

  // Chrome-originated drag items allow any valid URL.
  EXPECT_TRUE(IsAllowedDropURL(GURL("http://example.com"),
                               /*is_chrome_drag_item=*/true));
  EXPECT_TRUE(IsAllowedDropURL(GURL("https://example.com"),
                               /*is_chrome_drag_item=*/true));
  EXPECT_TRUE(IsAllowedDropURL(GURL("javascript:alert(1)"),
                               /*is_chrome_drag_item=*/true));
  EXPECT_TRUE(IsAllowedDropURL(GURL("chrome://settings"),
                               /*is_chrome_drag_item=*/true));
  EXPECT_TRUE(IsAllowedDropURL(GURL("file:///tmp/test.html"),
                               /*is_chrome_drag_item=*/true));
  EXPECT_TRUE(IsAllowedDropURL(GURL("data:text/html,test"),
                               /*is_chrome_drag_item=*/true));

  EXPECT_FALSE(IsAllowedDropURL(GURL(), /*is_chrome_drag_item=*/true));
  EXPECT_FALSE(
      IsAllowedDropURL(GURL("not a url"), /*is_chrome_drag_item=*/true));
}

}  // namespace
