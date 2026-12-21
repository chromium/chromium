// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "components/omnibox/browser/omnibox_pref_names.h"
#import "ios/chrome/browser/app_bar/ui/app_bar_constants.h"
#import "ios/chrome/browser/toolbar/ui/toolbar_constants.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey_ui.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

// Returns a matcher for a button with `identifier` inside the primary toolbar.
id<GREYMatcher> PrimaryToolbarButton(NSString* identifier) {
  return grey_allOf(grey_accessibilityID(identifier),
                    grey_ancestor(chrome_test_util::PrimaryToolbar()), nil);
}

// Returns a matcher for a `UIView` whose `CALayer` is hidden.
id<GREYMatcher> LayerHidden() {
  return [GREYElementMatcherBlock
      matcherWithMatchesBlock:^BOOL(id element) {
        return [element respondsToSelector:@selector(layer)] &&
               [element layer].hidden;
      }
      descriptionBlock:^(id<GREYDescription> description) {
        [description appendText:@"layer hidden"];
      }];
}

}  // namespace

@interface ToolbarTestCase : ChromeTestCase
@end

@implementation ToolbarTestCase

- (AppLaunchConfiguration)appConfigurationForTestCase {
  AppLaunchConfiguration config = [super appConfigurationForTestCase];
  if ([self isRunningTest:@selector(testLandscapeBackButtonInRTL)]) {
    // Launch the app in Arabic to enable an RTL layout.
    config.language = "ar";
  }
  return config;
}

// Tests loading a page and checking that the URL is displayed in the location
// bar.
- (void)testLoadPage {
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  const GURL pageURL = self.testServer->GetURL("/echo");

  [ChromeEarlGrey loadURL:pageURL];
  [ChromeEarlGrey waitForWebStateContainingText:"Echo"];

  [[EarlGrey
      selectElementWithMatcher:grey_allOf(
                                   chrome_test_util::DefocusedLocationView(),
                                   grey_sufficientlyVisible(), nil)]
      assertWithMatcher:chrome_test_util::LocationViewContainingText(
                            self.testServer->base_url().GetHost())];
}

// Tests that long-pressing the Tab Grid button displays the context menu with
// expected actions.
- (void)testTabGridButtonLongPress {
  if (![ChromeEarlGrey isIPadIdiom]) {
    EARL_GREY_TEST_SKIPPED(@"This test is only supported on iPad as the tab "
                           @"grid button is iPad-only.");
  }

  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  const GURL pageURL = self.testServer->GetURL("/echo");

  [ChromeEarlGrey loadURL:pageURL];
  [ChromeEarlGrey waitForWebStateContainingText:"Echo"];

  // Long press the tab grid button.
  id<GREYMatcher> tabGridButton =
      grey_allOf(grey_accessibilityID(kToolbarTabGridButtonIdentifier),
                 grey_sufficientlyVisible(), nil);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:tabGridButton];
  [[EarlGrey selectElementWithMatcher:tabGridButton]
      performAction:grey_longPress()];

  // Verify that the context menu is displayed with expected actions.
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
                     IDS_IOS_TOOLS_MENU_NEW_INCOGNITO_TAB)]
      assertWithMatcher:grey_sufficientlyVisible()];

  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
                     IDS_IOS_TOOLS_MENU_NEW_TAB)]
      assertWithMatcher:grey_sufficientlyVisible()];

  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
                     IDS_IOS_TOOLS_MENU_CLOSE_TAB)]
      assertWithMatcher:grey_sufficientlyVisible()];
}

// Tests that the toolbar Back button remains visible and tappable (not obscured
// by the App Bar) in both landscape orientations when using an RTL language.
// Regression test for crbug.com/535516021.
- (void)testLandscapeBackButtonInRTL {
  if ([ChromeEarlGrey isDuoFoldedLayout]) {
    // TODO(crbug.com/585252907): Run in the iPhone Duo folded layout.
    EARL_GREY_TEST_SKIPPED(@"No App Bar in the iPhone Duo folded layout.");
  }
  if ([ChromeEarlGrey isIPadIdiom]) {
    EARL_GREY_TEST_SKIPPED(
        @"Side App Bar in landscape is only shown on iPhone.");
  }

  GREYAssertTrue([ChromeEarlGrey isRTL],
                 @"App should be running with an RTL layout.");
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");

  const GURL firstURL = self.testServer->GetURL("/destination.html");
  const GURL secondURL = self.testServer->GetURL("/echo");

  [self setTearDownHandler:^{
    [EarlGrey rotateInterfaceToOrientation:UIInterfaceOrientationPortrait
                                     error:nil];
  }];

  const UIInterfaceOrientation landscapeOrientations[] = {
      UIInterfaceOrientationLandscapeLeft,
      UIInterfaceOrientationLandscapeRight,
  };

  for (UIInterfaceOrientation orientation : landscapeOrientations) {
    [ChromeEarlGrey loadURL:firstURL];
    [ChromeEarlGrey waitForWebStateContainingText:"You've arrived"];
    [ChromeEarlGrey loadURL:secondURL];
    [ChromeEarlGrey waitForWebStateContainingText:"Echo"];

    GREYAssertTrue([EarlGrey rotateInterfaceToOrientation:orientation
                                                    error:nil],
                   @"Failed to rotate to landscape orientation.");
    [ChromeEarlGreyUI waitForAppToIdle];

    // Verify the App Bar is visible and does not obscure either edge of the
    // toolbar (Tools Menu on the left, Back button on the right in RTL).
    [[EarlGrey
        selectElementWithMatcher:grey_allOf(grey_accessibilityID(
                                                kAppBarTabGridButtonIdentifier),
                                            grey_ancestor(grey_kindOfClassName(
                                                @"AppBarView")),
                                            nil)]
        assertWithMatcher:grey_sufficientlyVisible()];
    [[EarlGrey
        selectElementWithMatcher:grey_allOf(grey_accessibilityID(
                                                kAppBarNewTabButtonIdentifier),
                                            grey_ancestor(grey_kindOfClassName(
                                                @"AppBarView")),
                                            nil)]
        assertWithMatcher:grey_sufficientlyVisible()];

    [[EarlGrey selectElementWithMatcher:chrome_test_util::ToolsMenuButton()]
        assertWithMatcher:grey_interactable()];

    id<GREYMatcher> backButton = chrome_test_util::BackButton();
    [ChromeEarlGrey waitForUIElementToAppearWithMatcher:backButton];
    [[EarlGrey selectElementWithMatcher:backButton]
        assertWithMatcher:grey_interactable()];
    [[EarlGrey selectElementWithMatcher:backButton] performAction:grey_tap()];
    [ChromeEarlGrey waitForWebStateVisibleURL:firstURL];
  }
}

// Tests that folding an iPhone Duo on the NTP, rotating, scrolling to reveal
// the toolbar, and unfolding keeps toolbar buttons visible and their layers in
// sync (workaround for a UIKit `UIStackView` bug).
- (void)testDuoToolbarButtonsStayInSyncAfterFoldedRotationAndUnfold {
  if (![ChromeEarlGrey isDuoSimulator]) {
    EARL_GREY_TEST_SKIPPED(@"Test only supported on iPhone Duo simulator.");
  }

  if (@available(iOS 27.1, *)) {
    [ChromeEarlGrey setSimulatedDuoHingeStatus:UIHingeStatusFullyOpen];
    [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:
                        PrimaryToolbarButton(kToolbarTabGridButtonIdentifier)];

    // Fold on the NTP (hiding the toolbar), then rotate landscape and back.
    [ChromeEarlGrey setSimulatedDuoHingeStatus:UIHingeStatusClosed];
    [ChromeEarlGrey
        setSimulatedDuoOrientation:UIDeviceOrientationLandscapeLeft];
    [ChromeEarlGrey setSimulatedDuoOrientation:UIDeviceOrientationPortrait];

    // Scroll the NTP to reveal the folded toolbar and verify hidden wide-layout
    // buttons do not leave ghost layers visible.
    [[EarlGrey selectElementWithMatcher:chrome_test_util::NTPCollectionView()]
        performAction:grey_swipeFastInDirection(kGREYDirectionUp)];
    [ChromeEarlGreyUI waitForAppToIdle];
    [ChromeEarlGrey
        waitForSufficientlyVisibleElementWithMatcher:
            grey_allOf(PrimaryToolbarButton(kToolbarShareButtonIdentifier),
                       grey_sufficientlyVisible(), nil)];
    [[EarlGrey
        selectElementWithMatcher:grey_allOf(PrimaryToolbarButton(
                                                kToolbarShareButtonIdentifier),
                                            grey_hidden(YES), nil)]
        assertWithMatcher:LayerHidden()];
    [[EarlGrey selectElementWithMatcher:PrimaryToolbarButton(
                                            kToolbarReloadButtonIdentifier)]
        assertWithMatcher:grey_allOf(grey_hidden(YES), LayerHidden(), nil)];

    // Unfold and verify regular-regular toolbar buttons unhide cleanly.
    [ChromeEarlGrey setSimulatedDuoHingeStatus:UIHingeStatusFullyOpen];
    for (NSString* identifier in @[
           kToolbarBackButtonIdentifier,
           kToolbarForwardButtonIdentifier,
           kToolbarReloadButtonIdentifier,
           kToolbarTabGridButtonIdentifier,
           kToolbarToolsMenuButtonIdentifier,
         ]) {
      [ChromeEarlGrey
          waitForSufficientlyVisibleElementWithMatcher:PrimaryToolbarButton(
                                                           identifier)];
    }
  } else {
    EARL_GREY_TEST_SKIPPED(@"Duo hinge simulation requires iOS 27.1+.");
  }
}

// Tests that moving the address bar to the bottom on a scrolled NTP keeps the
// bottom toolbar visible, and switching to an unscrolled NTP hides it.
- (void)testMoveAddressBarToBottomOnScrolledNTP {
  if ([ChromeEarlGrey isIPadIdiom] || ![ChromeEarlGrey isCompactWidth]) {
    EARL_GREY_TEST_SKIPPED(
        @"Bottom address bar is only available in compact width on iPhone.");
  }

  [ChromeEarlGrey setBoolValue:NO
             forLocalStatePref:omnibox::kIsOmniboxInBottomPosition];
  [self setTearDownHandler:^{
    [ChromeEarlGrey
        resetDataForLocalStatePref:omnibox::kIsOmniboxInBottomPosition];
  }];

  id<GREYMatcher> topLocationView = chrome_test_util::OmniboxOnTop();
  id<GREYMatcher> bottomLocationView = chrome_test_util::OmniboxAtBottom();

  // Open a second NTP and scroll it to reveal the top toolbar.
  [ChromeEarlGrey openNewTab];
  [[EarlGrey selectElementWithMatcher:chrome_test_util::NTPCollectionView()]
      performAction:grey_swipeFastInDirection(kGREYDirectionUp)];
  [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:topLocationView];

  // Move the address bar to the bottom and verify the bottom toolbar appears.
  [[EarlGrey selectElementWithMatcher:topLocationView]
      performAction:grey_longPress()];
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
                     IDS_IOS_TOOLBAR_MENU_BOTTOM_OMNIBOX)]
      performAction:grey_tap()];
  [ChromeEarlGrey
      waitForSufficientlyVisibleElementWithMatcher:bottomLocationView];
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:topLocationView];

  // Switch back to the unscrolled NTP and verify the bottom toolbar hides.
  [ChromeEarlGrey selectTabAtIndex:0];
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:bottomLocationView];
}

@end
