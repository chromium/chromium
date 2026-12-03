// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/reader_mode/coordinator/reader_mode_blur_overlay_coordinator.h"

#import "ios/chrome/browser/reader_mode/ui/reader_mode_blur_overlay_view_controller.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

using ReaderModeBlurOverlayCoordinatorTest = PlatformTest;

// Tests that invoking start and stop on the coordinator exposes and clears
// `viewController` without mutating `baseViewController`.
TEST_F(ReaderModeBlurOverlayCoordinatorTest, StartAndStop) {
  web::WebTaskEnvironment task_environment_;
  __weak UIView* overlay_view;
  @autoreleasepool {
    UIViewController* base_view_controller = [[UIViewController alloc] init];
    std::unique_ptr<TestProfileIOS> profile = TestProfileIOS::Builder().Build();
    std::unique_ptr<Browser> browser =
        std::make_unique<TestBrowser>(profile.get());
    ReaderModeBlurOverlayCoordinator* coordinator =
        [[ReaderModeBlurOverlayCoordinator alloc]
            initWithBaseViewController:base_view_controller
                               browser:browser.get()];

    EXPECT_FALSE(coordinator.viewController);

    [coordinator start];
    ASSERT_TRUE(coordinator.viewController);
    overlay_view = coordinator.viewController.view;
    EXPECT_EQ(0u, base_view_controller.childViewControllers.count);
    EXPECT_FALSE(
        [[base_view_controller.view subviews] containsObject:overlay_view]);

    [coordinator stop];
    EXPECT_FALSE(coordinator.viewController);
  }
  EXPECT_FALSE(overlay_view);
}
