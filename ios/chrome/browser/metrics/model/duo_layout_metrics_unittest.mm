// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/metrics/model/duo_layout_metrics.h"

#import <UIKit/UIKit.h>

#import "base/test/metrics/histogram_tester.h"
#import "ios/chrome/browser/shared/ui/util/vertical_bar_util.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"

// View controller that can pretend to be in a size transition, to test that
// the iPhone Duo layout isn't recorded while the window's layout is transient.
@interface DuoLayoutFakeTransitioningViewController : UIViewController

// Whether `transitionCoordinator` returns a transition coordinator.
@property(nonatomic, assign, getter=isInTransition) BOOL inTransition;

@end

@implementation DuoLayoutFakeTransitioningViewController {
  // Transition coordinator returned while in a transition.
  id<UIViewControllerTransitionCoordinator> _transitionCoordinator;
}

- (id<UIViewControllerTransitionCoordinator>)transitionCoordinator {
  if (!self.inTransition) {
    return nil;
  }
  if (!_transitionCoordinator) {
    _transitionCoordinator =
        OCMProtocolMock(@protocol(UIViewControllerTransitionCoordinator));
  }
  return _transitionCoordinator;
}

@end

using DuoLayoutMetricsTest = PlatformTest;

// Tests that `GetDuoLayout` maps each window state to its layout.
TEST_F(DuoLayoutMetricsTest, GetDuoLayout) {
  EXPECT_EQ(DuoLayout::kFoldedPortrait,
            GetDuoLayout(/*windowed=*/false, /*folded_layout=*/true,
                         /*landscape=*/false));
  EXPECT_EQ(DuoLayout::kFoldedLandscape,
            GetDuoLayout(/*windowed=*/false, /*folded_layout=*/true,
                         /*landscape=*/true));
  EXPECT_EQ(DuoLayout::kUnfoldedPortrait,
            GetDuoLayout(/*windowed=*/false, /*folded_layout=*/false,
                         /*landscape=*/false));
  EXPECT_EQ(DuoLayout::kUnfoldedLandscape,
            GetDuoLayout(/*windowed=*/false, /*folded_layout=*/false,
                         /*landscape=*/true));
  // A window smaller than its screen is reported as multitasking whatever its
  // size class and orientation.
  EXPECT_EQ(DuoLayout::kMultitasking,
            GetDuoLayout(/*windowed=*/true, /*folded_layout=*/true,
                         /*landscape=*/false));
  EXPECT_EQ(DuoLayout::kMultitasking,
            GetDuoLayout(/*windowed=*/true, /*folded_layout=*/false,
                         /*landscape=*/true));
}

// Tests that `GetCurrentDuoLayout` returns the window's layout, and nothing
// without a window or during a size transition.
TEST_F(DuoLayoutMetricsTest, GetCurrentDuoLayout) {
  ScopedDuoVerticalBarSupportedForTesting duo_vertical_bar_supported;
  EXPECT_FALSE(GetCurrentDuoLayout(nil));

  // Without a window scene, the window is neither windowed nor landscape.
  UIWindow* window =
      [[UIWindow alloc] initWithFrame:CGRectMake(0, 0, 400, 800)];
  DuoLayoutFakeTransitioningViewController* root_view_controller =
      [[DuoLayoutFakeTransitioningViewController alloc] init];
  window.rootViewController = root_view_controller;
  window.traitOverrides.horizontalSizeClass = UIUserInterfaceSizeClassCompact;
  [window updateTraitsIfNeeded];
  EXPECT_EQ(DuoLayout::kFoldedPortrait, GetCurrentDuoLayout(window));

  window.traitOverrides.horizontalSizeClass = UIUserInterfaceSizeClassRegular;
  [window updateTraitsIfNeeded];
  EXPECT_EQ(DuoLayout::kUnfoldedPortrait, GetCurrentDuoLayout(window));

  root_view_controller.inTransition = YES;
  EXPECT_FALSE(GetCurrentDuoLayout(window));
}

// Tests that `RecordDuoLayoutOnPageLoad` records the window's layout, but not
// during a size transition.
TEST_F(DuoLayoutMetricsTest, RecordDuoLayoutOnPageLoad) {
  ScopedDuoVerticalBarSupportedForTesting duo_vertical_bar_supported;
  base::HistogramTester histogram_tester;
  UIWindow* window =
      [[UIWindow alloc] initWithFrame:CGRectMake(0, 0, 400, 800)];
  DuoLayoutFakeTransitioningViewController* root_view_controller =
      [[DuoLayoutFakeTransitioningViewController alloc] init];
  window.rootViewController = root_view_controller;
  window.traitOverrides.horizontalSizeClass = UIUserInterfaceSizeClassRegular;
  [window updateTraitsIfNeeded];

  RecordDuoLayoutOnPageLoad(window);
  histogram_tester.ExpectUniqueSample("IOS.Duo.Layout.OnPageLoad",
                                      DuoLayout::kUnfoldedPortrait, 1);

  root_view_controller.inTransition = YES;
  RecordDuoLayoutOnPageLoad(window);
  histogram_tester.ExpectTotalCount("IOS.Duo.Layout.OnPageLoad", 1);
}

// Tests that `RecordDuoLayoutOnActivation` records the window's layout, but not
// during a size transition.
TEST_F(DuoLayoutMetricsTest, RecordDuoLayoutOnActivation) {
  ScopedDuoVerticalBarSupportedForTesting duo_vertical_bar_supported;
  base::HistogramTester histogram_tester;
  UIWindow* window =
      [[UIWindow alloc] initWithFrame:CGRectMake(0, 0, 400, 800)];
  DuoLayoutFakeTransitioningViewController* root_view_controller =
      [[DuoLayoutFakeTransitioningViewController alloc] init];
  window.rootViewController = root_view_controller;
  window.traitOverrides.horizontalSizeClass = UIUserInterfaceSizeClassCompact;
  [window updateTraitsIfNeeded];

  RecordDuoLayoutOnActivation(window);
  histogram_tester.ExpectUniqueSample("IOS.Duo.Layout.OnActivation",
                                      DuoLayout::kFoldedPortrait, 1);

  root_view_controller.inTransition = YES;
  RecordDuoLayoutOnActivation(window);
  histogram_tester.ExpectTotalCount("IOS.Duo.Layout.OnActivation", 1);
}
