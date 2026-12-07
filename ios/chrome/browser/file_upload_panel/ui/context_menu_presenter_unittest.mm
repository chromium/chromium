// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/file_upload_panel/ui/context_menu_presenter.h"

#import <UIKit/UIKit.h>

#import <limits>

#import "ios/chrome/test/app/uikit_test_util.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

class ContextMenuPresenterTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    window_ = [[UIWindow alloc]
        initWithWindowScene:chrome_test_util::GetAnyWindowScene()];
    window_.frame = CGRectMake(0, 0, 300, 600);
    root_view_ = [[UIView alloc] initWithFrame:window_.bounds];
    [window_ addSubview:root_view_];
    presenter_ = [[ContextMenuPresenter alloc] initWithRootView:root_view_];
  }

  void TearDown() override {
    [presenter_ dismiss];
    [root_view_ removeFromSuperview];
    PlatformTest::TearDown();
  }

  void ExpectAnchorOrigin(CGPoint input, CGPoint expected) {
    [presenter_ presentAtLocationInRootView:input];
    UIButton* button = chrome_test_util::FindViewByClass<UIButton>(
        root_view_, /*expect_uniqueness=*/true);
    ASSERT_NE(button, nil);
    EXPECT_TRUE(CGPointEqualToPoint(expected, button.frame.origin));
  }

  UIWindow* window_;
  UIView* root_view_;
  ContextMenuPresenter* presenter_;
};

// Tests clamping finite points (including out-of-bounds, DBL_MAX, and
// non-standardized bounds) and bounds-center fallback for non-finite points,
// plus ignoring presentation without a window.
TEST_F(ContextMenuPresenterTest, ClampsFiniteAndFallsBackNonFinitePoints) {
  const CGFloat max_val = std::numeric_limits<CGFloat>::max();
  const CGFloat nan = std::numeric_limits<CGFloat>::quiet_NaN();
  const CGFloat inf = std::numeric_limits<CGFloat>::infinity();

  ExpectAnchorOrigin(CGPointMake(120, 240), CGPointMake(120, 240));
  ExpectAnchorOrigin(CGPointMake(-50, -10), CGPointMake(0, 0));
  ExpectAnchorOrigin(CGPointMake(500, 900), CGPointMake(300, 600));
  ExpectAnchorOrigin(CGPointMake(max_val, -max_val), CGPointMake(300, 0));
  ExpectAnchorOrigin(CGPointMake(nan, 100), CGPointMake(150, 300));
  ExpectAnchorOrigin(CGPointMake(100, inf), CGPointMake(150, 300));
  ExpectAnchorOrigin(CGPointMake(-inf, nan), CGPointMake(150, 300));

  root_view_.bounds = CGRectMake(300, 600, -300, -600);
  ExpectAnchorOrigin(CGPointMake(-10, 700), CGPointMake(0, 600));

  UIView* detached = [[UIView alloc] initWithFrame:CGRectMake(0, 0, 100, 100)];
  ContextMenuPresenter* detached_presenter =
      [[ContextMenuPresenter alloc] initWithRootView:detached];
  [detached_presenter presentAtLocationInRootView:CGPointMake(50, 50)];
  chrome_test_util::ExpectNoSubview<UIButton>(detached);
}
