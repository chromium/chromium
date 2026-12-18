// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/bubble/ui_bundled/gesture_iph/gesture_in_product_help_view_egtest_utils.h"

#import "base/strings/sys_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "base/time/time.h"
#import "ios/chrome/browser/bubble/ui_bundled/bubble_constants.h"
#import "ios/chrome/browser/bubble/ui_bundled/gesture_iph/gesture_in_product_help_constants.h"
#import "ios/chrome/browser/metrics/model/metrics_app_interface.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/scoped_eg_synchronization_disabler.h"
#import "ios/testing/earl_grey/app_launch_manager.h"
#import "ios/testing/earl_grey/earl_grey_test.h"

namespace {

// FirstRunRecency key, should match the one in `system_flags`.
NSString* const kFirstRunRecencyKey = @"FirstRunRecency";

// Constant for timeout while waiting for a gestural IPH to appear or disappear.
const base::TimeDelta kWaitForGestureIPHTimeOut = base::Seconds(3);

// Constant for wait time for Tab Grid animation to complete.
const base::TimeDelta kWaitForTabGridAnimationTime = base::Seconds(1);

}  // namespace

void MakeFirstRunRecent() {
  [ChromeEarlGrey setUserDefaultsObject:@59 forKey:kFirstRunRecencyKey];
}

void ResetFirstRunRecency() {
  [ChromeEarlGrey removeUserDefaultsObjectForKey:kFirstRunRecencyKey];
  [ChromeEarlGrey
      removeUserDefaultsObjectForKey:@"ForceExperienceForDeviceSwitcher"];
}

void RelaunchWithIPHFeature(NSString* feature, BOOL safari_switcher) {
  RelaunchConfigurationWithIPHFeature(AppLaunchConfiguration(), feature,
                                      safari_switcher);
}

void RelaunchConfigurationWithIPHFeature(AppLaunchConfiguration config,
                                         NSString* feature,
                                         BOOL safari_switcher) {
  // Enable the flag to ensure the IPH triggers.
  config.iph_feature_enabled = base::SysNSStringToUTF8(feature);
  if (safari_switcher) {
    // Force the conditions that allow the iph to show.
    config.additional_args.push_back("-ForceExperienceForDeviceSwitcher");
    config.additional_args.push_back("SyncedAndFirstDevice");
  }
  config.relaunch_policy = ForceRelaunchByCleanShutdown;
  [[AppLaunchManager sharedManager] ensureAppLaunchedWithConfiguration:config];
  chrome_test_util::GREYAssertErrorNil(
      [MetricsAppInterface setupHistogramTester]);
}

void AssertGestureIPHVisibleWithDismissAction(NSString* description,
                                              void (^action)(void)) {
  // Disable scoped synchronization to perform checks with animation running.
  ScopedSynchronizationDisabler sync_disabler;
  BOOL visibility =
      [ChromeEarlGrey
          testUIElementAppearanceWithMatcher:
              grey_allOf(
                  grey_accessibilityID(kGestureInProductHelpViewBackgroundAXId),
                  grey_notNil(), nil)
                                     timeout:kWaitForGestureIPHTimeOut] &&
      [ChromeEarlGrey
          testUIElementAppearanceWithMatcher:
              grey_allOf(
                  grey_accessibilityID(kGestureInProductHelpViewBubbleAXId),
                  grey_sufficientlyVisible(), nil)
                                     timeout:kWaitForGestureIPHTimeOut];
  GREYAssertTrue(visibility, description);
  if (action) {
    action();
  }
}

void AssertGestureIPHInvisible(NSString* description) {
  // Disable scoped synchronization to perform checks with animation running.
  ScopedSynchronizationDisabler sync_disabler;
  id<GREYMatcher> bubble_matcher =
      grey_allOf(grey_accessibilityID(kGestureInProductHelpViewBubbleAXId),
                 grey_sufficientlyVisible(), nil);

  ConditionBlock iphInvisible = ^{
    NSError* error = nil;
    [[EarlGrey
        selectElementWithMatcher:grey_accessibilityID(
                                     kGestureInProductHelpViewBackgroundAXId)]
        assertWithMatcher:grey_nil()
                    error:&error];
    if (error) {
      return NO;
    }

    [[EarlGrey selectElementWithMatcher:bubble_matcher]
        assertWithMatcher:grey_nil()
                    error:&error];
    return error == nil;
  };

  bool matched = base::test::ios::WaitUntilConditionOrTimeout(
      kWaitForGestureIPHTimeOut, iphInvisible);
  GREYAssertTrue(matched, description);

  // Also make sure it doesn't re-appear.
  ConditionBlock iphVisible = ^{
    NSError* error = nil;
    [[EarlGrey
        selectElementWithMatcher:grey_accessibilityID(
                                     kGestureInProductHelpViewBackgroundAXId)]
        assertWithMatcher:grey_notNil()
                    error:&error];
    if (error) {
      return NO;
    }

    [[EarlGrey selectElementWithMatcher:bubble_matcher]
        assertWithMatcher:grey_notNil()
                    error:&error];
    return error == nil;
  };
  matched = base::test::ios::WaitUntilConditionOrTimeout(
      kWaitForGestureIPHTimeOut, iphVisible);
  GREYAssertFalse(matched, description);
}

void WaitForTabGridDisappearance() {
  // TODO(crbug.com/595152776): Replace this sleep once tab grid transition
  // completion (`TabGridCoordinator.transitionInProgress` or
  // `SceneController.activatingBrowser`) is exposed to EG2. A visibility wait
  // cannot be used today because `GridToTabAnimation` updates
  // `animatedView.frame` in the model tree on frame 0 and runs a 0.5s spring
  // animation without `UIViewAnimationOptionAllowUserInteraction`, so
  // visibility matchers return early while taps are still swallowed, and
  // leaving EarlGrey sync enabled conflicts with the animating gestural IPH.
  base::PlatformThread::Sleep(kWaitForTabGridAnimationTime);
}

void TapDismissButton() {
  ScopedSynchronizationDisabler sync_disabler;
  id<GREYMatcher> dismissButton = grey_allOf(
      grey_accessibilityID(kGestureInProductHelpViewDismissButtonAXId),
      grey_interactable(), nil);
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:dismissButton
                                  timeout:kWaitForGestureIPHTimeOut];
  [[EarlGrey selectElementWithMatcher:dismissButton] performAction:grey_tap()];
}

void SwipeIPHInDirection(GREYDirection direction, BOOL edge_swipe) {
  ScopedSynchronizationDisabler sync_disabler;

  CGFloat xOriginStartPercentage = 0.5f;
  CGFloat yOriginStartPercentage = 0.5f;
  if (edge_swipe) {
    switch (direction) {
      case kGREYDirectionUp:
        yOriginStartPercentage = 0.99f;
        break;
      case kGREYDirectionDown:
        yOriginStartPercentage = 0;
        break;
      case kGREYDirectionLeft:
        xOriginStartPercentage = 0.99f;
        break;
      case kGREYDirectionRight:
        xOriginStartPercentage = 0;
        break;
    }
  }
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kGestureInProductHelpViewBackgroundAXId)]
      performAction:grey_swipeFastInDirectionWithStartPoint(
                        direction, xOriginStartPercentage,
                        yOriginStartPercentage)];
}

void ExpectHistogramEmittedForIPHDismissal(IPHDismissalReasonType reason) {
  NSString* dismissalHistogramName =
      base::SysUTF8ToNSString(kUMAGesturalIPHDismissalReason);
  NSError* error = [MetricsAppInterface expectCount:1
                                          forBucket:static_cast<int>(reason)
                                       forHistogram:dismissalHistogramName];
  if (!error) {
    error = [MetricsAppInterface expectTotalCount:1
                                     forHistogram:dismissalHistogramName];
  }
  chrome_test_util::GREYAssertErrorNil(error);
}
