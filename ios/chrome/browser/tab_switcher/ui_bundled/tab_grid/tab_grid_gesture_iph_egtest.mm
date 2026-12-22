// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "base/test/ios/wait_util.h"
#import "base/time/time.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "ios/chrome/browser/bubble/ui_bundled/bubble_constants.h"
#import "ios/chrome/browser/bubble/ui_bundled/gesture_iph/gesture_in_product_help_constants.h"
#import "ios/chrome/browser/bubble/ui_bundled/gesture_iph/gesture_in_product_help_view_egtest_utils.h"
#import "ios/chrome/browser/metrics/model/metrics_app_interface.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey_ui.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/chrome/test/scoped_eg_synchronization_disabler.h"
#import "ios/testing/earl_grey/base_earl_grey_test_case_app_interface.h"
#import "ios/testing/earl_grey/earl_grey_test.h"

namespace {

using ::chrome_test_util::IncognitoTabGrid;
using ::chrome_test_util::TabGridIncognitoTabsPanelButton;
using ::chrome_test_util::TabGridNormalModePageControl;
using ::chrome_test_util::TabGridSearchTabsButton;

// Tolerance, in points, when comparing the gesture IPH's top edge with the top
// of the window.
constexpr CGFloat kGestureIPHTopEdgeTolerance = 0.5;

// Waits until the top edge of the gesture IPH is at the top of the window if
// `at_window_top`, or below it otherwise. `posture` describes the Duo posture
// for the failure message.
void WaitForGestureIPHTopEdge(BOOL at_window_top, NSString* posture) {
  __block CGFloat last_min_y = -1;
  __block NSError* last_error = nil;
  ConditionBlock condition = ^{
    GREYAssertionBlock* check_top = [GREYAssertionBlock
              assertionWithName:@"CheckGestureIPHTop"
        assertionBlockWithError:^BOOL(UIView* view, NSError* __strong* error) {
          last_min_y = CGRectGetMinY([view convertRect:view.bounds toView:nil]);
          return YES;
        }];
    NSError* error = nil;
    [[EarlGrey
        selectElementWithMatcher:grey_accessibilityID(
                                     kGestureInProductHelpViewBackgroundAXId)]
        assert:check_top
         error:&error];
    last_error = error;
    if (error) {
      return NO;
    }
    return at_window_top ? last_min_y < kGestureIPHTopEdgeTolerance
                         : last_min_y > kGestureIPHTopEdgeTolerance;
  };
  GREYAssertTrue(base::test::ios::WaitUntilConditionOrTimeout(
                     base::test::ios::kWaitForUIElementTimeout, condition),
                 @"Expected the gesture IPH top edge %@ the window top when "
                 @"%@, got %.1f (error: %@).",
                 at_window_top ? @"at" : @"below", posture, last_min_y,
                 last_error);
}

}  // namespace

// Test cases for gesture in-product help views on the tab grid.
@interface TabGridGestureInProductHelpTestCase : ChromeTestCase

@end

@implementation TabGridGestureInProductHelpTestCase

- (AppLaunchConfiguration)appConfigurationForTestCase {
  AppLaunchConfiguration config;
  config.iph_feature_enabled =
      feature_engagement::kIPHiOSTabGridSwipeRightForIncognito.name;
  // Users with first run recency of less than 60 are considered new users.
  config.additional_args.push_back("-FirstRunRecency");
  config.additional_args.push_back("59");
  config.relaunch_policy = ForceRelaunchByCleanShutdown;
  return config;
}

- (void)setUp {
  [super setUp];
  MakeFirstRunRecent();
  chrome_test_util::GREYAssertErrorNil(
      [MetricsAppInterface setupHistogramTester]);
  [[self class] removeAnyOpenMenusAndInfoBars];
  [BaseEarlGreyTestCaseAppInterface disableFastAnimation];
  [ChromeEarlGreyUI openTabGrid];
  // Wait for tab grid animation to complete; value is the animation duration
  // for `PointZoomTransitionAnimation`.
  base::test::ios::SpinRunLoopWithMinDelay(base::Seconds(0.2));
}

- (void)tearDownHelper {
  [BaseEarlGreyTestCaseAppInterface enableFastAnimation];
  ResetFirstRunRecency();
  [super tearDownHelper];
}

// Tests that the swipe IPH can be shown and dismissed on timeout.
- (void)testSwipeForIncognitoGesturalIPHAndTimeout {
  AssertGestureIPHVisibleWithDismissAction(
      @"IPH doesn't show after the user taps to go to incognito twice.", ^{
        // Wait while animation runs until timeout (Timeout value is 9s.)
        base::test::ios::SpinRunLoopWithMinDelay(base::Seconds(9.5));
      });
  // Should NOT show IPH after timeout.
  AssertGestureIPHInvisible(@"IPH still displaying after the timeout.");
  ExpectHistogramEmittedForIPHDismissal(IPHDismissalReasonType::kTimedOut);
}

// Tests that the swipe IPH can be shown and the user could tap the "dismiss"
// button to remove it.
- (void)testSwipeForIncognitoGesturalIPHAndTapDismissButton {
  AssertGestureIPHVisibleWithDismissAction(
      @"IPH doesn't show after the user taps to go to incognito twice.", nil);
  base::test::ios::SpinRunLoopWithMinDelay(base::Seconds(0.5));
  TapDismissButton();
  // Should NOT show IPH after dismissal.
  AssertGestureIPHInvisible(
      @"IPH still displaying after the user taps the \"dismiss\" button.");
  ExpectHistogramEmittedForIPHDismissal(IPHDismissalReasonType::kTappedClose);
}

// Tests that the swipe IPH can be shown and dismissed on mode change.
- (void)testSwipeForIncognitoGesturalIPHAndChangeMode {
  AssertGestureIPHVisibleWithDismissAction(
      @"IPH doesn't show after the user taps to go to incognito twice.", nil);

  // Wait for the IPH presentation layout and animations to settle.
  base::test::ios::SpinRunLoopWithMinDelay(base::Seconds(0.5));

  {
    ScopedSynchronizationDisabler sync_disabler;
    [[EarlGrey selectElementWithMatcher:TabGridSearchTabsButton()]
        performAction:grey_tap()];
  }

  // Wait for the search transition and IPH dismissal animations to complete.
  base::test::ios::SpinRunLoopWithMinDelay(base::Seconds(1.0));

  // Should NOT show IPH after mode change.
  AssertGestureIPHInvisible(
      @"IPH still displaying after the user changes mode.");
  ExpectHistogramEmittedForIPHDismissal(
      IPHDismissalReasonType::kTappedOutsideIPHAndAnchorView);
}

// Tests that the swipe IPH can be shown and dismissed on tab grid page change.
- (void)testSwipeForIncognitoGesturalIPHAndChangePage {
  AssertGestureIPHVisibleWithDismissAction(
      @"IPH doesn't show after the user taps to go to incognito twice.", ^{
        [[EarlGrey selectElementWithMatcher:TabGridIncognitoTabsPanelButton()]
            performAction:grey_tap()];
      });
  // Go back to regular page.
  [[EarlGrey selectElementWithMatcher:TabGridNormalModePageControl()]
      performAction:grey_tap()];
  AssertGestureIPHInvisible(@"IPH still displaying after the user goes to "
                            @"incognito mode and comes back.");
  ExpectHistogramEmittedForIPHDismissal(
      IPHDismissalReasonType::kTappedOutsideIPHAndAnchorView);
}

// Tests that swiping in the right direction dismisses the IPH and scrolls the
// tab grid to incognito.
- (void)testSwipeRightToDismissIPHAndGoToIncognito {
  AssertGestureIPHVisibleWithDismissAction(
      @"IPH doesn't show after the user taps to go to incognito twice.", ^{
        SwipeIPHInDirection(kGREYDirectionRight, /*edge_swipe=*/NO);
      });
  [[EarlGrey selectElementWithMatcher:IncognitoTabGrid()]
      assertWithMatcher:grey_sufficientlyVisible()];
  ExpectHistogramEmittedForIPHDismissal(
      IPHDismissalReasonType::kSwipedAsInstructedByGestureIPH);
}

// Tests that swiping in the wrong direction does nothing.
- (void)testSwipeLeftDoesNotDismissIPHAndGoToIncognito {
  AssertGestureIPHVisibleWithDismissAction(
      @"IPH doesn't show after the user taps to go to incognito twice.", ^{
        SwipeIPHInDirection(kGREYDirectionLeft, /*edge_swipe=*/NO);
      });
  // The IPH should have auto-dismissed by now; verify that the user is NOT
  // viewing in incognito.
  [[EarlGrey selectElementWithMatcher:IncognitoTabGrid()]
      assertWithMatcher:grey_notVisible()];
}

// Tests that the swipe IPH blurs the tab grid from the top of the window in
// the iPhone Duo folded layout, where the top toolbar is hidden, and from below
// the top toolbar once unfolded, including when folding while it's shown.
- (void)testSwipeForIncognitoGesturalIPHTopEdgeOnDuoFoldAndUnfold {
  if (![ChromeEarlGrey isDuoSimulator]) {
    EARL_GREY_TEST_SKIPPED(@"Test only supported on iPhone Duo simulator.");
  }
  if (@available(iOS 27.1, *)) {
    AssertGestureIPHVisibleWithDismissAction(
        @"IPH doesn't show after the user opens the tab grid.", ^{
          // Makes sure the test starts folded. A no-op if it already is, which
          // keeps the transitions within the IPH's timeout.
          [ChromeEarlGrey setSimulatedDuoHingeStatus:UIHingeStatusClosed];
          WaitForGestureIPHTopEdge(/*at_window_top=*/YES, @"folded");
          [ChromeEarlGrey setSimulatedDuoHingeStatus:UIHingeStatusFullyOpen];
          WaitForGestureIPHTopEdge(/*at_window_top=*/NO, @"unfolded");
          [ChromeEarlGrey setSimulatedDuoHingeStatus:UIHingeStatusClosed];
          WaitForGestureIPHTopEdge(/*at_window_top=*/YES, @"folded again");
        });
  } else {
    EARL_GREY_TEST_SKIPPED(@"Duo hinge simulation requires iOS 27.1+.");
  }
}

@end
