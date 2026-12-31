// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/ui/elements/blue_dot_util.h"

#import <UIKit/UIKit.h>

#import "base/apple/foundation_util.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

namespace {

// Corner radius of the blue dot, i.e. half its 6pt size.
constexpr CGFloat kBlueDotCornerRadius = 3.0;

}  // namespace

using BlueDotUtilTest = PlatformTest;

TEST_F(BlueDotUtilTest, ConfigureAndAddBlueDotView_InsertedBelowView) {
  UIButton* container_view = [[UIButton alloc] init];
  [container_view setImage:[[UIImage alloc] init]
                  forState:UIControlStateNormal];

  UIView* blue_dot = ConfigureAndAddBlueDotView(container_view);

  ASSERT_TRUE(blue_dot != nil);
  EXPECT_EQ(blue_dot.superview, container_view);
  EXPECT_FALSE(blue_dot.userInteractionEnabled);
  EXPECT_FALSE(blue_dot.translatesAutoresizingMaskIntoConstraints);
  EXPECT_EQ(blue_dot.layer.cornerRadius, kBlueDotCornerRadius);

  // Verify order: it should be inserted below the imageView.
  NSUInteger blue_dot_index = [container_view.subviews indexOfObject:blue_dot];
  NSUInteger insert_below_index =
      [container_view.subviews indexOfObject:container_view.imageView];
  EXPECT_LT(blue_dot_index, insert_below_index);
}

TEST_F(BlueDotUtilTest, ConfigureAndAddBlueDotView_ModernButton) {
  UIButton* container_view = [[UIButton alloc] init];
  container_view.configuration =
      [UIButtonConfiguration plainButtonConfiguration];

  UIView* blue_dot = ConfigureAndAddBlueDotView(container_view);

  ASSERT_TRUE(blue_dot != nil);
  EXPECT_EQ(blue_dot.superview, container_view);
  EXPECT_FALSE(blue_dot.userInteractionEnabled);
  // For modern configured buttons, it should be the top-most subview.
  EXPECT_EQ([container_view.subviews lastObject], blue_dot);
}

TEST_F(BlueDotUtilTest, UpdateBlueDotMaskForView) {
  UIView* view = [[UIView alloc] initWithFrame:CGRectMake(0, 0, 50, 50)];

  // Test adding mask
  UpdateBlueDotMaskForView(view, true);
  CAShapeLayer* shape_layer =
      base::apple::ObjCCast<CAShapeLayer>(view.layer.mask);
  ASSERT_TRUE(shape_layer);
  EXPECT_NSEQ(shape_layer.fillRule, kCAFillRuleEvenOdd);

  // Test removing mask
  UpdateBlueDotMaskForView(view, false);
  EXPECT_TRUE(view.layer.mask == nil);
}
