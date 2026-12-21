// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/incognito/incognito_grid_view_controller.h"

#import <UIKit/UIKit.h>

#import "ios/chrome/browser/incognito_reauth/ui_bundled/incognito_reauth_view.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/root_view_controller_test.h"
#import "testing/gtest/include/gtest/gtest.h"

namespace {

// Width of the safe area inset on the side of a vertical bar column.
constexpr CGFloat kColumnInset = 84;
// Tolerance when comparing horizontal centers, to absorb pixel rounding.
constexpr CGFloat kCenterTolerance = 0.5;

}  // namespace

class IncognitoGridViewControllerTest : public RootViewControllerTest {
 protected:
  IncognitoGridViewControllerTest() {
    view_controller_ = [[IncognitoGridViewController alloc] init];
    SetRootViewController(view_controller_);
  }

  // Returns the horizontal center of `lock_view`'s authenticate button, in
  // `lock_view`'s coordinates.
  CGFloat AuthenticateButtonCenterX(IncognitoReauthView* lock_view) {
    UIButton* button = lock_view.authenticateButton;
    return CGRectGetMidX([button convertRect:button.bounds toView:lock_view]);
  }

  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  IncognitoGridViewController* view_controller_;
};

// Tests that the lock view centers its content between the safe area
// horizontal insets, whether they are set before or after it is shown.
TEST_F(IncognitoGridViewControllerTest,
       LockViewContentFollowsSafeAreaHorizontalInsets) {
  view_controller_.safeAreaHorizontalInsets =
      UIEdgeInsetsMake(0, 0, 0, kColumnInset);
  [view_controller_ setItemsRequireAuthentication:YES];
  [view_controller_.view layoutIfNeeded];

  IncognitoReauthView* lock_view =
      chrome_test_util::FindViewByClass<IncognitoReauthView>(
          view_controller_.view);
  ASSERT_TRUE(lock_view);
  const CGFloat width = CGRectGetWidth(lock_view.bounds);
  ASSERT_GT(width, kColumnInset);
  const CGFloat content_width = width - kColumnInset;
  EXPECT_NEAR(AuthenticateButtonCenterX(lock_view), content_width / 2,
              kCenterTolerance);

  view_controller_.safeAreaHorizontalInsets =
      UIEdgeInsetsMake(0, kColumnInset, 0, 0);
  [view_controller_.view layoutIfNeeded];

  EXPECT_NEAR(AuthenticateButtonCenterX(lock_view),
              kColumnInset + content_width / 2, kCenterTolerance);
}
