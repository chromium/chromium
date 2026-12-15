// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/home_customization/ui/home_customization_background_photo_framing_view_controller.h"

#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

// Tests for `HomeCustomizationImageFramingViewController`.
class HomeCustomizationImageFramingViewControllerTest : public PlatformTest {};

// Tests that loading the view when `searchEngineLogoMediatorProvider` is nil
// does not crash in `-setupTopSection` (b/585428350).
TEST_F(HomeCustomizationImageFramingViewControllerTest,
       TestLoadViewWithoutLogoMediatorProvider) {
  UIGraphicsImageRenderer* renderer =
      [[UIGraphicsImageRenderer alloc] initWithSize:CGSizeMake(10, 10)];
  UIImage* test_image =
      [renderer imageWithActions:^(UIGraphicsImageRendererContext* context){
      }];
  ASSERT_TRUE(test_image);

  HomeCustomizationImageFramingViewController* view_controller =
      [[HomeCustomizationImageFramingViewController alloc]
          initWithImage:test_image];
  ASSERT_EQ(nil, view_controller.searchEngineLogoMediatorProvider);

  // Triggers `-viewDidLoad` -> `-setupTopSection`.
  [view_controller loadViewIfNeeded];
  EXPECT_NE(nil, view_controller.view);
}
