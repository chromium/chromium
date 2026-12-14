// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/ui/elements/self_sizing_form_sheet_navigation_controller.h"

#import <UIKit/UIKit.h>

#import "base/apple/foundation_util.h"
#import "base/test/ios/wait_util.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

// Stub child view controller returning a configurable fitting height.
@interface FakeSelfSizingFormSheetChildViewController
    : UIViewController <SelfSizingFormSheetChildViewController>
@property(nonatomic, assign) CGFloat fittingHeight;
@end

@implementation FakeSelfSizingFormSheetChildViewController

- (CGFloat)layoutFittingHeightForWidth:(CGFloat)width {
  return self.fittingHeight;
}

@end

namespace {

constexpr CGFloat kRegularFormSheetWidth = 480.0;
constexpr CGFloat kCompactWindowWidth = 390.0;
constexpr CGFloat kCompactWindowHeight = 844.0;

class SelfSizingFormSheetNavigationControllerTest : public PlatformTest {
 protected:
  void TearDown() override {
    UIWindow* window = scoped_key_window_.Get();
    if (window.rootViewController.presentedViewController) {
      __block bool dismissed = false;
      [window.rootViewController dismissViewControllerAnimated:NO
                                                    completion:^{
                                                      dismissed = true;
                                                    }];
      EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
          base::test::ios::kWaitForUIElementTimeout, ^{
            return dismissed;
          }));
    }
    window.rootViewController = nil;
    PlatformTest::TearDown();
  }

  // Configures the key window with a root `UIViewController`, regular vertical
  // size class, and the given `horizontal_size_class`.
  void ConfigureWindowWithSize(CGSize size,
                               UIUserInterfaceSizeClass horizontal_size_class) {
    UIWindow* window = scoped_key_window_.Get();
    window.frame = CGRectMake(0, 0, size.width, size.height);
    window.traitOverrides.horizontalSizeClass = horizontal_size_class;
    window.traitOverrides.verticalSizeClass = UIUserInterfaceSizeClassRegular;
    window.rootViewController = [[UIViewController alloc] init];
  }

  // Presents a `SelfSizingFormSheetNavigationController` in the key window with
  // a single stub child reporting `fitting_height` and triggers initial sizing.
  SelfSizingFormSheetNavigationController* PresentFormSheetWithChildHeight(
      CGFloat fitting_height) {
    FakeSelfSizingFormSheetChildViewController* child =
        [[FakeSelfSizingFormSheetChildViewController alloc] init];
    child.fittingHeight = fitting_height;
    SelfSizingFormSheetNavigationController* navigation_controller =
        [[SelfSizingFormSheetNavigationController alloc]
            initWithRootViewController:child];
    [scoped_key_window_.Get().rootViewController
        presentViewController:navigation_controller
                     animated:NO
                   completion:nil];
    [navigation_controller willShowViewControllerAnimated:NO];
    return navigation_controller;
  }

  ScopedKeyWindow scoped_key_window_;
};

// Tests that `SelfSizingFormSheetNavigationController` defaults to
// `UIModalPresentationFormSheet`.
TEST_F(SelfSizingFormSheetNavigationControllerTest,
       DefaultsToFormSheetPresentationStyle) {
  SelfSizingFormSheetNavigationController* navigation_controller =
      [[SelfSizingFormSheetNavigationController alloc] initWithNibName:nil
                                                                bundle:nil];
  EXPECT_EQ(navigation_controller.modalPresentationStyle,
            UIModalPresentationFormSheet);
}

// Tests that regular size class sets a 480pt `preferredContentSize` matching
// the child's fitting height, updates on navigation transitions and child
// `preferredContentSize` changes, and caps height at 75% of the window height.
TEST_F(SelfSizingFormSheetNavigationControllerTest,
       RegularSizeClassPreferredContentSizeAndCap) {
  ConfigureWindowWithSize(CGSizeMake(1024.0, 1000.0),
                          UIUserInterfaceSizeClassRegular);

  SelfSizingFormSheetNavigationController* navigation_controller =
      PresentFormSheetWithChildHeight(300.0);

  // `UINavigationController.preferredContentSize.height` includes the
  // navigation bar height automatically on top of the assigned value.
  CGFloat navigation_bar_height =
      navigation_controller.navigationBar.frame.size.height;
  EXPECT_FLOAT_EQ(navigation_controller.preferredContentSize.width,
                  kRegularFormSheetWidth);
  EXPECT_FLOAT_EQ(navigation_controller.preferredContentSize.height,
                  300.0 + navigation_bar_height);

  // Updating the child's fitting height and signaling via
  // `preferredContentSize` updates the sheet height.
  FakeSelfSizingFormSheetChildViewController* child1 =
      base::apple::ObjCCastStrict<FakeSelfSizingFormSheetChildViewController>(
          navigation_controller.topViewController);
  child1.fittingHeight = 420.0;
  child1.preferredContentSize = CGSizeMake(kRegularFormSheetWidth, 420.0);
  EXPECT_FLOAT_EQ(navigation_controller.preferredContentSize.height,
                  420.0 + navigation_bar_height);

  // Pushing a taller child updates `preferredContentSize` and caps at 75% of
  // the 1000pt window height (750pt) plus the navigation bar height.
  FakeSelfSizingFormSheetChildViewController* child2 =
      [[FakeSelfSizingFormSheetChildViewController alloc] init];
  child2.fittingHeight = 900.0;
  [navigation_controller pushViewController:child2 animated:NO];
  [navigation_controller willShowViewControllerAnimated:NO];

  navigation_bar_height = navigation_controller.navigationBar.frame.size.height;
  EXPECT_FLOAT_EQ(navigation_controller.preferredContentSize.width,
                  kRegularFormSheetWidth);
  EXPECT_FLOAT_EQ(navigation_controller.preferredContentSize.height,
                  750.0 + navigation_bar_height);
}

// Tests that compact size class configures a custom content-fitting detent
// and clears `preferredContentSize`.
TEST_F(SelfSizingFormSheetNavigationControllerTest,
       CompactSizeClassUsesCustomDetent) {
  ConfigureWindowWithSize(CGSizeMake(kCompactWindowWidth, kCompactWindowHeight),
                          UIUserInterfaceSizeClassCompact);

  SelfSizingFormSheetNavigationController* navigation_controller =
      PresentFormSheetWithChildHeight(250.0);

  UISheetPresentationController* sheet =
      navigation_controller.sheetPresentationController;
  ASSERT_TRUE(sheet != nil);
  EXPECT_TRUE(sheet.prefersEdgeAttachedInCompactHeight);
  EXPECT_TRUE(CGSizeEqualToSize(navigation_controller.preferredContentSize,
                                CGSizeZero));
  ASSERT_EQ(sheet.detents.count, 1u);
  EXPECT_TRUE([sheet.selectedDetentIdentifier
      isEqualToString:sheet.detents.firstObject.identifier]);
}

// Tests that a compact sheet child reporting a `0` fitting height (e.g., before
// a table view lays out) keeps a valid active detent rather than returning
// `UISheetPresentationControllerDetentInactive`.
TEST_F(SelfSizingFormSheetNavigationControllerTest,
       CompactSizeClassZeroFittingHeightKeepsActiveDetent) {
  ConfigureWindowWithSize(CGSizeMake(kCompactWindowWidth, kCompactWindowHeight),
                          UIUserInterfaceSizeClassCompact);

  SelfSizingFormSheetNavigationController* navigation_controller =
      PresentFormSheetWithChildHeight(0.0);

  UISheetPresentationController* sheet =
      navigation_controller.sheetPresentationController;
  ASSERT_TRUE(sheet != nil);
  ASSERT_EQ(sheet.detents.count, 1u);
  EXPECT_TRUE([sheet.selectedDetentIdentifier
      isEqualToString:sheet.detents.firstObject.identifier]);
}

}  // namespace
