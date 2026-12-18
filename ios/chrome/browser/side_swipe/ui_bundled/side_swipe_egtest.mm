// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "components/omnibox/browser/omnibox_pref_names.h"
#import "ios/chrome/browser/metrics/model/metrics_app_interface.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey_ui.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/testing/earl_grey/app_launch_configuration.h"
#import "ios/testing/earl_grey/disabled_test_macros.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "net/test/embedded_test_server/default_handlers.h"

namespace {
using ::chrome_test_util::NTPCollectionView;
using ::chrome_test_util::PrimaryToolbar;
using ::chrome_test_util::SecondaryToolbar;
using ::chrome_test_util::WebStateScrollViewMatcher;

// User action names for back/forward edge swipe navigations.
NSString* const kBackUserAction = @"Back";
NSString* const kForwardUserAction = @"Forward";
NSString* const kEdgeSwipeBackUserAction = @"MobileEdgeSwipeBack";
NSString* const kEdgeSwipeForwardUserAction = @"MobileEdgeSwipeForward";

// Normalized X start positions for left and right edge swipes.
const CGFloat kLeftEdgeSwipeStartX = 0.01;
const CGFloat kRightEdgeSwipeStartX = 0.99;
const CGFloat kEdgeSwipeStartY = 0.5;
}  // namespace

// Integration tests for side swipe.
@interface SideSwipeTestCase : ChromeTestCase
@end

@implementation SideSwipeTestCase

- (AppLaunchConfiguration)appConfigurationForTestCase {
  AppLaunchConfiguration config = [super appConfigurationForTestCase];
  if (!IsDuoDevice()) {
    return config;
  }
  if ([self isRunningTest:@selector(
                              testEdgeSwipeNavigationWithSidebarPageColor)]) {
    config.features_enabled.push_back(kDuoVerticalSidebarPageColor);
  } else if ([self isRunningTest:@selector(testEdgeSwipeNavigation)]) {
    config.features_disabled.push_back(kDuoVerticalSidebarPageColor);
  }
  return config;
}

- (void)setUp {
  [super setUp];
  [ChromeEarlGrey setBoolValue:NO
             forLocalStatePref:omnibox::kIsOmniboxInBottomPosition];
}

#pragma mark - Tests

// Tests that swiping horizontally on the bottom toolbar is changing tab.
- (void)testSideSwipeBottomToolbar {
  if (![ChromeEarlGrey isSplitToolbarMode]) {
    EARL_GREY_TEST_SKIPPED(
        @"This tests should only be tested if the secondary toolbar is "
        @"present");
  }

  [ChromeEarlGrey setBoolValue:YES
             forLocalStatePref:omnibox::kIsOmniboxInBottomPosition];

  [self checkSideSwipeOnToolbarMatcher:SecondaryToolbar()];
}

// Tests that swiping horizontally on the top toolbar is changing tab.
- (void)testSideSwipeTopToolbar {
  if ([ChromeEarlGrey isDuoFoldedLayout] &&
      [ChromeEarlGrey isUnfocusedOmniboxAtBottom]) {
    EARL_GREY_TEST_SKIPPED(
        @"The primary toolbar has zero height with bottom omnibox in the "
        @"iPhone Duo folded layout.");
  }
  [self checkSideSwipeOnToolbarMatcher:PrimaryToolbar()];
}

// Tests that edge swiping back and forward records the expected user actions.
- (void)testEdgeSwipeNavigation {
  [self checkEdgeSwipeNavigation];
}

// Tests that edge swiping back and forward still works with
// `kDuoVerticalSidebarPageColor` on a folded iPhone Duo, where the clear
// sidebar passes touches outside its pills through to the content.
- (void)testEdgeSwipeNavigationWithSidebarPageColor {
  if (![ChromeEarlGrey isDuoFoldedLayout]) {
    EARL_GREY_TEST_SKIPPED(@"Only applies to the folded iPhone Duo layout.");
  }
  [self checkEdgeSwipeNavigation];
}

#pragma mark - Helpers

// Checks that edge swiping back to the NTP and forward to the web page records
// the expected user actions.
- (void)checkEdgeSwipeNavigation {
  net::test_server::RegisterDefaultHandlers(self.testServer);
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  chrome_test_util::GREYAssertErrorNil(
      [MetricsAppInterface setupUserActionTester]);

  [ChromeEarlGrey loadURL:self.testServer->GetURL("/echo")];
  [ChromeEarlGrey waitForWebStateContainingText:"Echo"];

  // Edge swipe back to the NTP.
  [[EarlGrey selectElementWithMatcher:WebStateScrollViewMatcher()]
      performAction:grey_swipeFastInDirectionWithStartPoint(
                        kGREYDirectionRight, kLeftEdgeSwipeStartX,
                        kEdgeSwipeStartY)];
  [ChromeEarlGrey waitForPageToFinishLoading];
  [[EarlGrey selectElementWithMatcher:NTPCollectionView()]
      assertWithMatcher:grey_notNil()];

  chrome_test_util::GREYAssertErrorNil([MetricsAppInterface
        expectCount:1
      forUserAction:kEdgeSwipeBackUserAction]);
  chrome_test_util::GREYAssertErrorNil(
      [MetricsAppInterface expectCount:1 forUserAction:kBackUserAction]);

  // Edge swipe forward to the web page. Swipe on the key window rather than
  // `NTPCollectionView()` so the gesture starts at the trailing screen edge
  // even when the NTP is horizontally inset (e.g. next to the iPhone Duo
  // vertical sidebar).
  [[EarlGrey selectElementWithMatcher:grey_keyWindow()]
      performAction:grey_swipeFastInDirectionWithStartPoint(
                        kGREYDirectionLeft, kRightEdgeSwipeStartX,
                        kEdgeSwipeStartY)];
  [ChromeEarlGrey waitForWebStateContainingText:"Echo"];

  chrome_test_util::GREYAssertErrorNil([MetricsAppInterface
        expectCount:1
      forUserAction:kEdgeSwipeForwardUserAction]);
  chrome_test_util::GREYAssertErrorNil(
      [MetricsAppInterface expectCount:1 forUserAction:kForwardUserAction]);

  chrome_test_util::GREYAssertErrorNil(
      [MetricsAppInterface releaseUserActionTester]);
}

// Checks that side swipe on `matcher` is working to change tab.
- (void)checkSideSwipeOnToolbarMatcher:(id<GREYMatcher>)matcher {
  // Setup the server.
  net::test_server::RegisterDefaultHandlers(self.testServer);
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");

  // Load the first page.
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/echo")];
  [ChromeEarlGrey waitForWebStateContainingText:"Echo"];

  // Open a new Tab to have a tab to switch to.
  [ChromeEarlGreyUI openNewTab];

  // Load the second page in the new tab.
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/defaultresponse")];
  [ChromeEarlGrey waitForWebStateContainingText:"Default response"];

  // Side swipe on the toolbar.
  [[EarlGrey selectElementWithMatcher:matcher]
      performAction:grey_swipeSlowInDirection(kGREYDirectionRight)];

  // Check that we swiped back to our web page.
  [ChromeEarlGrey waitForWebStateContainingText:"Echo"];
}

@end

#pragma mark - Bottom omnibox tests

// SideSwipeTestCase with a bottom default omnibox position.
@interface SideSwipeBottomOmniboxTestCase : SideSwipeTestCase
@end

@implementation SideSwipeBottomOmniboxTestCase

- (void)setUp {
  [super setUp];
  [ChromeEarlGrey setBoolValue:YES
             forLocalStatePref:omnibox::kIsOmniboxInBottomPosition];
}

// This is currently needed to prevent this test case from being ignored.
- (void)testEmpty {
}

@end
