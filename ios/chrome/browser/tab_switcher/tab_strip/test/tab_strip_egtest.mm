// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <XCTest/XCTest.h>

#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey_ui.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/testing/earl_grey/app_launch_configuration.h"
#import "ios/testing/earl_grey/app_launch_manager.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "url/gurl.h"

using chrome_test_util::TabStripCellAtIndex;

namespace {

// Enough tabs to overflow the tab strip even on a 13" iPad in landscape.
constexpr NSUInteger kOverflowTabCount = 20;
constexpr NSUInteger kLastOverflowTabIndex = kOverflowTabCount - 1;

// Waits for the tab strip cell at `index` to become visible.
void WaitForTabCellVisible(NSUInteger index) {
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:TabStripCellAtIndex(
                                              static_cast<unsigned int>(
                                                  index))];
}

// Waits for the tab strip cell at `index` to disappear from the visible strip.
void WaitForTabCellNotVisible(NSUInteger index) {
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:TabStripCellAtIndex(
                                                 static_cast<unsigned int>(
                                                     index))];
}

// Verifies the strip scrolled to the trailing end (checking the neighbor proves
// the strip scrolled rather than only pinning the active cell at offset 0).
void VerifyTrailingEndVisible() {
  WaitForTabCellVisible(kLastOverflowTabIndex);
  WaitForTabCellVisible(kLastOverflowTabIndex - 1);
  WaitForTabCellNotVisible(0);
}

}  // namespace

// Tests for the tab strip shown on iPad and unfolded iPhone Duo.
@interface TabStripTestCase : ChromeTestCase
@end

@implementation TabStripTestCase

- (void)setUp {
  [super setUp];
  [ChromeEarlGrey unfoldDuoIfNeeded];
}

// Starts the embedded test server and opens `kOverflowTabCount` non-NTP tabs
// on `/echo`, with the last one active. Only the first and the last tabs are
// loaded: the others are inserted unrealized, which is how non-active tabs are
// restored after a cold relaunch anyway, and avoids creating a web view for
// each of them.
- (void)startTestServerAndOpenOverflowTabs {
  net::EmbeddedTestServer* testServer = self.testServer;
  GREYAssertTrue(testServer->Start(), @"Test server failed to start.");
  const GURL tabURL = testServer->GetURL("/echo");
  GREYAssertTrue(tabURL.is_valid(), @"Tab URL must be valid.");
  [ChromeEarlGrey loadURL:tabURL];
  [ChromeEarlGrey insertUnrealizedTabsWithURL:tabURL
                                        count:kOverflowTabCount - 1];
  [ChromeEarlGrey waitForMainTabCount:kOverflowTabCount];
  [ChromeEarlGrey selectTabAtIndex:kLastOverflowTabIndex];
  [ChromeEarlGrey waitForPageToFinishLoading];
}

// Tests opening new tabs using the new tab button.
- (void)testTabStripNewTabButton {
  if ([ChromeEarlGrey isCompactWidth]) {
    EARL_GREY_TEST_SKIPPED(@"No tab strip on this device.");
  }
  GREYAssertTrue([ChromeEarlGrey mainTabCount] == 1,
                 @"Wrong number of opened tabs");

  // Open a second tab.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(@"TabStripNewTabButtonAccessibilityIdentifier")]
      performAction:grey_tap()];
  GREYAssertTrue([ChromeEarlGrey mainTabCount] == 2,
                 @"Wrong number of opened tabs");

  // Open a third tab.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(@"TabStripNewTabButtonAccessibilityIdentifier")]
      performAction:grey_tap()];
  GREYAssertTrue([ChromeEarlGrey mainTabCount] == 3,
                 @"Wrong number of opened tabs");
}

// Tests switching tabs using the tab strip.
- (void)testTabStripSwitchTabs {
  if ([ChromeEarlGrey isCompactWidth]) {
    EARL_GREY_TEST_SKIPPED(@"No tab strip on this device.");
  }

  // TODO(crbug.com/41010830):  Make this test also handle the 'collapsed' tab
  // case.
  const int kNumberOfTabs = 3;
  [ChromeEarlGrey openNewTab];
  [ChromeEarlGrey loadURL:GURL("chrome://about")];
  [ChromeEarlGrey openNewTab];
  [ChromeEarlGrey loadURL:GURL("chrome://version")];

  // Note that the tab ordering wraps.  E.g. if A, B, and C are open,
  // and C is the current tab, the 'next' tab is 'A'.
  for (int i = 0; i < kNumberOfTabs + 1; i++) {
    GREYAssertTrue([ChromeEarlGrey mainTabCount] > 1,
                   [ChromeEarlGrey mainTabCount] ? @"Only one tab open."
                                                 : @"No more tabs.");
    NSString* nextTabTitle = [ChromeEarlGrey nextTabTitle];

    [[EarlGrey
        selectElementWithMatcher:grey_allOf(grey_text(nextTabTitle),
                                            grey_sufficientlyVisible(), nil)]
        performAction:grey_tap()];

    GREYAssertEqualObjects([ChromeEarlGrey currentTabTitle], nextTabTitle,
                           @"The selected tab did not change to the next tab.");
  }
}

// Tests sharing a tab from the Context Menu.
- (void)testContextMenuShare {
  if ([ChromeEarlGrey isCompactWidth]) {
    EARL_GREY_TEST_SKIPPED(@"No tab strip on this device.");
  }

  [ChromeEarlGrey loadURL:GURL("chrome://version")];
  NSString* tabTitle = [ChromeEarlGrey currentTabTitle];
  [[EarlGrey
      selectElementWithMatcher:grey_allOf(grey_text(tabTitle),
                                          grey_sufficientlyVisible(), nil)]
      performAction:grey_longPress()];

  [[EarlGrey selectElementWithMatcher:
                 grey_allOf(chrome_test_util::ButtonWithAccessibilityLabelId(
                                IDS_IOS_SHARE_BUTTON_LABEL),
                            grey_not(grey_accessibilityTrait(
                                UIAccessibilityTraitNotEnabled)),
                            nil)] performAction:grey_tap()];

  [ChromeEarlGrey verifyActivitySheetVisible];
}

// Tests that after a cold relaunch with many open tabs, the tab strip scrolls
// to reveal the restored active tab instead of staying at the first tab, and
// that activating offscreen tabs externally (such as from the Tab Grid or
// keyboard shortcuts) scrolls the strip to reveal them.
- (void)testTabStripScrollsToActiveTabAfterRelaunchAndSelection {
  if ([ChromeEarlGrey isCompactWidth]) {
    EARL_GREY_TEST_SKIPPED(@"No tab strip on this device.");
  }

  [self startTestServerAndOpenOverflowTabs];

  [ChromeEarlGrey saveSessionImmediately];
  AppLaunchConfiguration config = [self appConfigurationForTestCase];
  config.relaunch_policy = ForceRelaunchByKilling;
  [[AppLaunchManager sharedManager] ensureAppLaunchedWithConfiguration:config];

  GREYAssertFalse([ChromeEarlGrey isCompactWidth],
                  @"Tab strip should remain visible after relaunch.");
  [ChromeEarlGrey waitForMainTabCount:kOverflowTabCount];
  GREYAssertEqual([ChromeEarlGrey indexOfActiveNormalTab],
                  kLastOverflowTabIndex,
                  @"The last tab should remain active after relaunch.");
  VerifyTrailingEndVisible();

  // Jump to the first tab, then back to the last tab.
  [ChromeEarlGrey selectTabAtIndex:0];
  WaitForTabCellVisible(0);
  WaitForTabCellNotVisible(kLastOverflowTabIndex);
  [ChromeEarlGrey selectTabAtIndex:kLastOverflowTabIndex];
  VerifyTrailingEndVisible();

  // Jump to a middle tab offscreen from the trailing offset.
  constexpr NSUInteger kMiddleTabIndex = 9;
  [ChromeEarlGrey selectTabAtIndex:kMiddleTabIndex];
  WaitForTabCellVisible(kMiddleTabIndex);
  WaitForTabCellVisible(kMiddleTabIndex + 1);
  WaitForTabCellNotVisible(0);
  WaitForTabCellNotVisible(kLastOverflowTabIndex);
}

// Tests that switching to an offscreen tab while an iPhone Duo is folded
// scrolls the tab strip to that tab when unfolded, and folding/unfolding
// without switching tabs keeps it visible.
- (void)testTabStripScrollsToActiveTabAfterDuoFoldAndUnfold {
  if (![ChromeEarlGrey isDuoSimulator]) {
    EARL_GREY_TEST_SKIPPED(@"Test only supported on iPhone Duo simulator.");
  }
  if (@available(iOS 27.1, *)) {
    [self startTestServerAndOpenOverflowTabs];

    // Scroll to tab 0, fold, activate the last tab while hidden, then unfold.
    [ChromeEarlGrey selectTabAtIndex:0];
    WaitForTabCellVisible(0);
    WaitForTabCellNotVisible(kLastOverflowTabIndex);
    [ChromeEarlGrey setSimulatedDuoHingeStatus:UIHingeStatusClosed];
    [ChromeEarlGrey selectTabAtIndex:kLastOverflowTabIndex];
    [ChromeEarlGrey setSimulatedDuoHingeStatus:UIHingeStatusFullyOpen];
    VerifyTrailingEndVisible();

    // Fold and unfold again without switching tabs; the trailing active tab
    // should remain visible after cell widths grow back from compact.
    [ChromeEarlGrey setSimulatedDuoHingeStatus:UIHingeStatusClosed];
    [ChromeEarlGrey setSimulatedDuoHingeStatus:UIHingeStatusFullyOpen];
    VerifyTrailingEndVisible();
  } else {
    EARL_GREY_TEST_SKIPPED(@"Duo hinge simulation requires iOS 27.1+.");
  }
}

@end
