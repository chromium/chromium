// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/test/earl_grey/chrome_earl_grey_ui.h"

#import <XCTest/XCTest.h>

#import <algorithm>

#import "base/ios/ios_util.h"
#import "base/logging.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/browser_content/ui_bundled/edit_menu_app_interface.h"
#import "ios/chrome/browser/infobars/ui_bundled/banners/infobar_banner_constants.h"
#import "ios/chrome/browser/popup_menu/public/popup_menu_constants.h"
#import "ios/chrome/browser/settings/clear_browsing_data/public/quick_delete_constants.h"
#import "ios/chrome/browser/shared/ui/table_view/table_view_constants.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/public/toolbar_constants.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/earl_grey/chrome_actions.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey_app_interface.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/chrome/test/earl_grey/chrome_xcui_actions.h"
#import "ios/chrome/test/earl_grey/scoped_disable_timer_tracking.h"
#import "ios/chrome/test/scoped_eg_synchronization_disabler.h"
#import "ios/testing/earl_grey/app_launch_manager.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "ios/web/public/test/element_selector.h"
#import "ui/base/l10n/l10n_util.h"

// Redefine EarlGrey macro to use line number and file name taken from the place
// of ChromeEarlGreyUI macro instantiation, rather than local line number
// inside test helper method. Original EarlGrey macro definition also expands to
// EarlGreyImpl instantiation. [self earlGrey] is provided by a superclass and
// returns EarlGreyImpl object created with correct line number and filename.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmacro-redefined"
#define EarlGrey [self earlGrey]
#pragma clang diagnostic pop

using base::test::ios::kWaitForClearBrowsingDataTimeout;
using base::test::ios::kWaitForUIElementTimeout;
using base::test::ios::WaitUntilConditionOrTimeout;
using chrome_test_util::BrowsingDataButtonMatcher;
using chrome_test_util::BrowsingDataDoneButtonMatcher;
using chrome_test_util::ButtonWithAccessibilityLabelId;
using chrome_test_util::ClearAutofillButton;
using chrome_test_util::ClearBrowsingDataButton;
using chrome_test_util::ClearBrowsingDataView;
using chrome_test_util::ContextMenuItemWithAccessibilityLabel;
using chrome_test_util::SettingsActionButton;
using chrome_test_util::SettingsDestinationButton;
using chrome_test_util::SettingsMenuBackButton;
using chrome_test_util::ToolsMenuView;

namespace {

// Returns a GREYAction to scroll down (swipe up) for a reasonably small amount.
id<GREYAction> ScrollDown() {
  // 150 is a reasonable value to ensure all menu items are seen, without too
  // much delay. With a larger value, some menu items could be skipped while
  // searching. A smaller value increses the area that is searched, but slows
  // down the scroll.
  CGFloat const kMenuScrollDisplacement = 150;
  return grey_scrollInDirection(kGREYDirectionDown, kMenuScrollDisplacement);
}

// Returns a GREYAction to scroll down (swipe up) for a reasonably small amount.
id<GREYAction> PageSheetScrollDown() {
  // 500 is a reasonable value to ensure all menu items are seen, and cause the
  // page sheet to expand to full screen. With a larger value, some menu items
  // could be skipped while searching. A smaller value increses the area that is
  // searched, but slows down the scroll. It also causes the page sheet to not
  // expand.
  CGFloat menu_scroll_displacement = 500;

  // On iPad we do not need the page sheet to expand to full screen and the
  // current large size may miss items in the middle of the page menu.
  if ([ChromeEarlGrey isIPadIdiom]) {
    menu_scroll_displacement = 250;
  }

  // But for very small devices (like the SE), this is too big.
  UIWindow* currentWindow = [ChromeEarlGreyAppInterface keyWindow];
  if (currentWindow.rootViewController.view.frame.size.height < 600) {
    menu_scroll_displacement = 250;
  }

  // And for iOS 26, the updated table view layout also makes this too big.
  if (@available(iOS 26.0, *)) {
    menu_scroll_displacement = 250;
  }
  return grey_scrollInDirection(kGREYDirectionDown, menu_scroll_displacement);
}

// Returns a GREYAction to scroll right (swipe left) for a reasonably small
// amount.
id<GREYAction> ScrollRight() {
  // 150 is a reasonable value to ensure all menu items are seen, without too
  // much delay. With a larger value, some menu items could be skipped while
  // searching. A smaller value increses the area that is searched, but slows
  // down the scroll.
  CGFloat const kMenuScrollDisplacement = 150;
  return grey_scrollInDirection(kGREYDirectionRight, kMenuScrollDisplacement);
}

// Returns a matcher for the title of the Quick Delete Browsing Data page.
id<GREYMatcher> QuickDeleteBrowsingDataPageTitleMatcher() {
  return chrome_test_util::NavigationBarTitleWithAccessibilityLabelId(
      IDS_IOS_DELETE_BROWSING_DATA_TITLE);
}

bool IsAppCompactWidth() {
  UIUserInterfaceSizeClass sizeClass =
      chrome_test_util::GetAnyKeyWindow().traitCollection.horizontalSizeClass;

  return sizeClass == UIUserInterfaceSizeClassCompact;
}

// Minimum distance in points between the tap point and the excluded view
// (and, since the tap lands at the midpoint of the free band, the safe-area
// edge as well) so UIKit touch slop does not hit the view or system chrome.
constexpr CGFloat kMinimumTapEdgeDistance = 2.0;

// Maximum number of times `typeTextInOmnibox:andPressEnter:` will attempt to
// type the given text in the Omnibox. If it still cannot be typed properly
// after this number of attempts, `GREYAssert` is invoked.
const int kMaxNumberOfAttemptsAtTypingTextInOmnibox = 3;

}  // namespace

@implementation ChromeEarlGreyUIImpl

// Helper to open the tools menu using the given `buttonMatcher`.
- (void)openToolsMenuWithMatcher:(id<GREYMatcher>)buttonMatcher {
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:grey_allOf(buttonMatcher,
                                                     grey_sufficientlyVisible(),
                                                     nil)];
  [[[EarlGrey
      selectElementWithMatcher:grey_allOf(buttonMatcher,
                                          grey_sufficientlyVisible(), nil)]
         usingSearchAction:grey_swipeSlowInDirection(kGREYDirectionDown)
      onElementWithMatcher:chrome_test_util::WebStateScrollViewMatcher()]
      performAction:grey_tap()];
}

- (void)openToolsMenu {
  if ([ChromeEarlGrey isChromeNextEnabled]) {
    // Dismiss infobar banner if present, as it might cover the tools menu
    // button.
    NSError* error = nil;
    [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                            kInfobarBannerViewIdentifier)]
        assertWithMatcher:grey_sufficientlyVisible()
                    error:&error];
    if (!error) {
      [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                              kInfobarBannerViewIdentifier)]
          performAction:grey_swipeFastInDirection(kGREYDirectionUp)];
    }
  }

  // TODO(crbug.com/41271107): Add logic to ensure the app is in the correct
  // state, for example DCHECK if no tabs are displayed.
  if ([ChromeEarlGrey isChromeNextEnabled] && ![ChromeEarlGrey isIPadIdiom] &&
      ![ChromeEarlGrey isIncognitoMode] && [ChromeEarlGrey isCurrentTabNTP]) {
    [self openToolsMenuWithMatcher:chrome_test_util::ToolsMenuNTPButton()];
  } else {
    [self openToolsMenuWithMatcher:chrome_test_util::ToolsMenuButton()];
  }
}

- (void)closeToolsMenu {
  if ([ChromeEarlGrey isCompactWidth]) {
    // With the new overflow menu on compact devices, the half sheet covers the
    // bottom half of the screen. Swiping down on the sheet will close the menu.
    [[EarlGrey selectElementWithMatcher:chrome_test_util::ToolsMenuView()]
        performAction:grey_swipeFastInDirection(kGREYDirectionDown)];

    // Sometimes the menu can be expanded to full height, so one swipe isn't
    // enough to dismiss. If the menu is still visible, swipe one more time to
    // guarantee closing.
    NSError* error;
    [[EarlGrey selectElementWithMatcher:chrome_test_util::ToolsMenuView()]
        assertWithMatcher:grey_notVisible()
                    error:&error];
    if (error) {
      [[EarlGrey selectElementWithMatcher:chrome_test_util::ToolsMenuView()]
          performAction:grey_swipeFastInDirection(kGREYDirectionDown)];
    }
    return;
  }
  if (@available(iOS 26.0, *)) {
    // In iOS 26+, tapping `PopoverDismissRegion` via EarlGrey's in-process
    // `grey_tap()` taps the center of the screen, which can pass through to
    // underlying views (e.g. a Most Visited tile on iPad), and in-process taps
    // do not reliably dismiss native popovers on iOS 27. Tap outside the
    // popover container via XCUITest instead.
    [self tapOutsideElementWithMatcher:ToolsMenuView()
           excludingPresentedContainer:YES];
    [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:ToolsMenuView()];
  } else {
    // A scrim covers the whole window and tapping on this scrim dismisses the
    // tools menu.  The "Tools Menu" button happens to be outside of the bounds
    // of the menu and is a convenient place to tap to activate the scrim.
    [[EarlGrey selectElementWithMatcher:chrome_test_util::ToolsMenuButton()]
        performAction:grey_tap()];
  }
}

- (void)openToolsMenuInWindowWithNumber:(int)windowNumber {
  [EarlGrey setRootMatcherForSubsequentInteractions:
                chrome_test_util::WindowWithNumber(windowNumber)];
  // TODO(crbug.com/41271107): Add logic to ensure the app is in the correct
  // state, for example DCHECK if no tabs are displayed.
  chrome_test_util::TapAtOffsetOf(kLegacyToolbarToolsMenuButtonIdentifier,
                                  windowNumber, CGVectorMake(0.5, 0.5));
}

- (void)openSettingsMenu {
  [self openToolsMenu];
  [self tapToolsMenuButton:SettingsDestinationButton()];
}

- (void)openNewTabMenu {
  // TODO(crbug.com/41271107): Add logic to ensure the app is in the correct
  // state, for example DCHECK if no tabs are displayed.
  [[[EarlGrey
      selectElementWithMatcher:grey_allOf(chrome_test_util::NewTabButton(),
                                          grey_sufficientlyVisible(), nil)]
         usingSearchAction:grey_swipeSlowInDirection(kGREYDirectionDown)
      onElementWithMatcher:chrome_test_util::WebStateScrollViewMatcher()]
      performAction:grey_longPress()];
  // TODO(crbug.com/41271101): Add webViewScrollView matcher so we don't have
  // to always find it.
}

- (void)tapToolsMenuButton:(id<GREYMatcher>)buttonMatcher {
  ScopedDisableTimerTracking disabler;
  id<GREYMatcher> interactableSettingsButton =
      grey_allOf(buttonMatcher, grey_interactable(), nil);
  id<GREYAction> scrollAction = ScrollRight();
  [[[EarlGrey selectElementWithMatcher:interactableSettingsButton]
         usingSearchAction:scrollAction
      onElementWithMatcher:ToolsMenuView()] performAction:grey_tap()];
}

- (void)tapToolsMenuAction:(id<GREYMatcher>)buttonMatcher {
  ScopedDisableTimerTracking disabler;
  id<GREYMatcher> interactableSettingsButton =
      grey_allOf(buttonMatcher, grey_interactable(), nil);
  [[[EarlGrey selectElementWithMatcher:interactableSettingsButton]
         usingSearchAction:PageSheetScrollDown()
      onElementWithMatcher:grey_accessibilityID(
                               kPopupMenuToolsMenuActionListId)]
      performAction:grey_tap()];
}

- (void)tapSettingsMenuButton:(id<GREYMatcher>)buttonMatcher {
  ScopedDisableTimerTracking disabler;
  id<GREYMatcher> interactableButtonMatcher =
      grey_allOf(buttonMatcher, grey_interactable(), nil);
  [[[EarlGrey selectElementWithMatcher:interactableButtonMatcher]
         usingSearchAction:ScrollDown()
      onElementWithMatcher:chrome_test_util::SettingsCollectionView()]
      performAction:grey_tap()];
}

- (void)tapClearBrowsingDataMenuButton:(id<GREYMatcher>)buttonMatcher {
  ScopedDisableTimerTracking disabler;
  id<GREYMatcher> interactableButtonMatcher =
      grey_allOf(buttonMatcher, grey_interactable(), nil);
  [[EarlGrey selectElementWithMatcher:interactableButtonMatcher]
      performAction:grey_tap()];
}

- (void)clearBrowsingDataFromHistory {
  // Open Clear Browsing Data Button.
  [[EarlGrey selectElementWithMatcher:chrome_test_util::
                                          HistoryClearBrowsingDataButton()]
      performAction:grey_tap()];
  [self waitForClearBrowsingDataViewVisible:YES];
  [self deleteAllBrowsingData];
}

- (void)assertHistoryHasNoEntries {
  // Make sure the empty state illustration, title and subtitle are present.
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kTableViewIllustratedEmptyViewID)]
      assertWithMatcher:grey_notNil()];

  id<GREYMatcher> noHistoryTitleMatcher =
      grey_allOf(grey_text(l10n_util::GetNSString(IDS_IOS_HISTORY_EMPTY_TITLE)),
                 grey_sufficientlyVisible(), nil);
  [[EarlGrey selectElementWithMatcher:noHistoryTitleMatcher]
      assertWithMatcher:grey_notNil()];

  id<GREYMatcher> noHistoryMessageMatcher = grey_allOf(
      grey_text(l10n_util::GetNSString(IDS_IOS_HISTORY_EMPTY_MESSAGE)),
      grey_sufficientlyVisible(), nil);
  [[EarlGrey selectElementWithMatcher:noHistoryMessageMatcher]
      assertWithMatcher:grey_notNil()];

  // Make sure there are no history entry cells.
  id<GREYMatcher> historyEntryMatcher =
      grey_allOf(grey_kindOfClassName(@"UITableViewCell"),
                 grey_sufficientlyVisible(), nil);
  [[EarlGrey selectElementWithMatcher:historyEntryMatcher]
      assertWithMatcher:grey_nil()];
}

- (void)tapPrivacyMenuButton:(id<GREYMatcher>)buttonMatcher {
  ScopedDisableTimerTracking disabler;
  id<GREYMatcher> interactableButtonMatcher =
      grey_allOf(buttonMatcher, grey_interactable(), nil);
  [[[EarlGrey selectElementWithMatcher:interactableButtonMatcher]
         usingSearchAction:ScrollDown()
      onElementWithMatcher:chrome_test_util::SettingsPrivacyTableView()]
      performAction:grey_tap()];
}

- (void)tapPrivacySafeBrowsingMenuButton:(id<GREYMatcher>)buttonMatcher {
  ScopedDisableTimerTracking disabler;
  id<GREYMatcher> interactableButtonMatcher =
      grey_allOf(buttonMatcher, grey_interactable(), nil);
  [[[EarlGrey selectElementWithMatcher:interactableButtonMatcher]
         usingSearchAction:ScrollDown()
      onElementWithMatcher:chrome_test_util::
                               SettingsPrivacySafeBrowsingTableView()]
      performAction:grey_tap()];
}

- (void)tapPriceNotificationsMenuButton:(id<GREYMatcher>)buttonMatcher {
  ScopedDisableTimerTracking disabler;
  id<GREYMatcher> interactableButtonMatcher =
      grey_allOf(buttonMatcher, grey_interactable(), nil);
  [[[EarlGrey selectElementWithMatcher:interactableButtonMatcher]
         usingSearchAction:ScrollDown()
      onElementWithMatcher:chrome_test_util::SettingsNotificationsTableView()]
      performAction:grey_tap()];
}

- (void)focusOmniboxAndType:(NSString*)text {
  [self focusOmnibox];

  if (text.length) {
    [[EarlGrey selectElementWithMatcher:chrome_test_util::Omnibox()]
        performAction:grey_typeText(text)];
  }
}

- (void)pressEnter {
  // Press enter to navigate.
  // TODO(crbug.com/40916974): Use simulatePhysicalKeyboardEvent until
  // replaceText can properly handle \n.
  [ChromeEarlGrey simulatePhysicalKeyboardEvent:@"\n" flags:0];
}

- (void)replaceTextInOmnibox:(NSString*)text {
  if (text.length) {
    [[EarlGrey selectElementWithMatcher:chrome_test_util::Omnibox()]
        performAction:chrome_test_util::NotifyChangeTextInRange(text)];
    [[EarlGrey selectElementWithMatcher:chrome_test_util::Omnibox()]
        performAction:grey_replaceText(text)];
  }
}

- (void)focusOmniboxAndReplaceText:(NSString*)text {
  [self focusOmnibox];
  [self replaceTextInOmnibox:text];
}

- (void)focusOmnibox {
  [[EarlGrey selectElementWithMatcher:chrome_test_util::DefocusedLocationView()]
      performAction:grey_tap()];
}

- (void)openNewTab {
  if ([ChromeEarlGrey isChromeNextEnabled]) {
    [[EarlGrey selectElementWithMatcher:chrome_test_util::NewTabButton()]
        performAction:grey_tap()];
  } else {
    [self openToolsMenu];
    [self tapToolsMenuAction:grey_accessibilityID(kToolsMenuNewTabId)];
  }
  [self waitForAppToIdle];
}

- (void)openNewIncognitoTab {
  [self openToolsMenu];
  [self tapToolsMenuAction:grey_accessibilityID(kToolsMenuNewIncognitoTabId)];
  [self waitForAppToIdle];
}

- (void)openTabGrid {
  // Wait until the button is visible because other UI may still be animating
  // and EarlGrey synchronization is disabled below which would prevent waiting.
  ConditionBlock condition = ^{
    NSError* error = nil;
    [[EarlGrey selectElementWithMatcher:chrome_test_util::ShowTabsButton()]
        assertWithMatcher:grey_sufficientlyVisible()
                    error:&error];
    return error == nil;
  };
  bool tabGridButtonVisible = base::test::ios::WaitUntilConditionOrTimeout(
      kWaitForUIElementTimeout, condition);
  EG_TEST_HELPER_ASSERT_TRUE(tabGridButtonVisible,
                             @"Show tab grid button was not visible.");

  // TODO(crbug.com/41442441) For an unknown reason synchronization doesn't work
  // well with tapping on the tabgrid button, and instead triggers the long
  // press gesture recognizer.  Disable this here so the test can be re-enabled.
  ScopedSynchronizationDisabler disabler;
  [[EarlGrey selectElementWithMatcher:chrome_test_util::ShowTabsButton()]
      performAction:grey_longPressWithDuration(base::Milliseconds(50))];
}

- (void)reload {
  // On iPhone Reload button is a part of tools menu, so open it.
  if (IsAppCompactWidth()) {
    [self openToolsMenu];
  }
  [[EarlGrey selectElementWithMatcher:chrome_test_util::ReloadButton()]
      performAction:grey_tap()];
}

- (void)openShareMenu {
  [[EarlGrey selectElementWithMatcher:chrome_test_util::TabShareButton()]
      performAction:grey_tap()];
}

- (void)shareCurrentPage {
  [[EarlGrey selectElementWithMatcher:chrome_test_util::TabShareButton()]
      performAction:grey_tap()];
}

- (void)waitForToolbarVisible:(BOOL)isVisible {
  // In the iPhone Duo folded layout, the tools menu button is in the vertical
  // sidebar, which doesn't collapse in fullscreen. Use the share button
  // instead: it's the only toolbar button left in that layout (in the omnibox,
  // or the toolbar in the five button layout) and fades out with the toolbar.
  // The NTP hides the share button, and has no fullscreen.
  id<GREYMatcher> toolbarButtonMatcher =
      [ChromeEarlGrey isDuoFoldedLayout] && ![ChromeEarlGrey isCurrentTabNTP]
          ? chrome_test_util::TabShareButton()
          : chrome_test_util::ToolsMenuButton();
  ConditionBlock condition = ^{
    NSError* error = nil;
    id<GREYMatcher> visibleMatcher = isVisible ? grey_notNil() : grey_nil();
    [[EarlGrey selectElementWithMatcher:toolbarButtonMatcher]
        assertWithMatcher:visibleMatcher
                    error:&error];
    return error == nil;
  };
  NSString* errorMessage =
      isVisible ? @"Toolbar was not visible" : @"Toolbar was visible";

  bool toolbarVisibility = base::test::ios::WaitUntilConditionOrTimeout(
      kWaitForUIElementTimeout, condition);
  EG_TEST_HELPER_ASSERT_TRUE(toolbarVisibility, errorMessage);
}

- (void)waitForAppToIdle {
  GREYWaitForAppToIdle(@"App failed to idle");
}

- (void)openPageInfo {
  [self openToolsMenu];
  [self tapToolsMenuButton:chrome_test_util::SiteInfoDestinationButton()];
}

- (BOOL)dismissContextMenuIfPresent {
  id<GREYMatcher> containerMatcher =
      grey_allOf(grey_kindOfClassName(@"_UIContextMenuContainerView"),
                 grey_sufficientlyVisible(), nil);
  NSError* err = nil;
  [[EarlGrey selectElementWithMatcher:containerMatcher]
      performAction:[ChromeEarlGreyAppInterface actionToDismissContextMenu]
              error:&err];
  if (err) {
    if (!([err.domain isEqualToString:kGREYInteractionErrorDomain] &&
          err.code == kGREYInteractionElementNotFoundErrorCode)) {
      LOG(WARNING) << "dismissContextMenuIfPresent failed: "
                   << base::SysNSStringToUTF8(err.localizedDescription);
    }
    return NO;
  }
  return YES;
}

- (void)tapOutsideElementWithMatcher:(id<GREYMatcher>)matcher {
  [self tapOutsideElementWithMatcher:matcher excludingPresentedContainer:NO];
}

// Taps outside the view matching `matcher`, or outside the presented view
// (e.g. popover) containing it if `excludingPresentedContainer` is YES.
- (void)tapOutsideElementWithMatcher:(id<GREYMatcher>)matcher
         excludingPresentedContainer:(BOOL)excludingPresentedContainer {
  // On iOS 27, EarlGrey's in-process taps do not reliably dismiss native UIKit
  // sheets or popovers, and tapping outside the safe area can hit the status
  // bar, Dynamic Island, or home indicator instead of the dismissing backdrop.
  // Tap via XCUITest inside the owning window's safe area outside `matcher`.
  EDORemoteVariable<NSValue*>* elementFrame = [[EDORemoteVariable alloc] init];
  EDORemoteVariable<NSValue*>* safeArea = [[EDORemoteVariable alloc] init];
  [[EarlGrey selectElementWithMatcher:matcher]
      performAction:[ChromeEarlGreyAppInterface
                        actionToReadScreenFrame:elementFrame
                                       safeArea:safeArea
                             presentedContainer:excludingPresentedContainer]];
  EG_TEST_HELPER_ASSERT_TRUE(
      elementFrame.object && safeArea.object,
      ([NSString stringWithFormat:@"Missing screen bounds (frame=%@, "
                                  @"safeArea=%@, matcher=%@).",
                                  elementFrame.object, safeArea.object,
                                  matcher]));
  const CGRect excludedRect = elementFrame.object.CGRectValue;
  const CGRect windowSafeArea = safeArea.object.CGRectValue;
  XCUIApplication* app = [[XCUIApplication alloc] init];
  const CGRect appFrame = app.frame;
  CGRect tapRegion = CGRectIntersection(windowSafeArea, appFrame);
  // The keyboard window is above the popovers anchored to the keyboard, so a
  // tap over the keyboard never reaches their dismissing backdrop.
  XCUIElement* keyboard = app.keyboards.firstMatch;
  if (keyboard.exists) {
    const CGFloat keyboardTop = CGRectGetMinY(keyboard.frame);
    if (keyboardTop > CGRectGetMinY(tapRegion)) {
      tapRegion.size.height = std::min(CGRectGetHeight(tapRegion),
                                       keyboardTop - CGRectGetMinY(tapRegion));
    }
  }
  EG_TEST_HELPER_ASSERT_TRUE(
      !CGRectIsNull(tapRegion) && !CGRectIsEmpty(tapRegion),
      ([NSString stringWithFormat:@"Safe tap region is empty (safeArea=%@, "
                                  @"appFrame=%@, matcher=%@).",
                                  NSStringFromCGRect(windowSafeArea),
                                  NSStringFromCGRect(appFrame), matcher]));
  const CGPoint tapPoint =
      chrome_test_util::PointInRegionOutsideOfRect(tapRegion, excludedRect);
  EG_TEST_HELPER_ASSERT_TRUE(
      !CGRectContainsPoint(CGRectInset(excludedRect, -kMinimumTapEdgeDistance,
                                       -kMinimumTapEdgeDistance),
                           tapPoint),
      ([NSString stringWithFormat:@"No tappable space outside frame %@ within "
                                  @"safe area %@ (matcher: %@).",
                                  NSStringFromCGRect(excludedRect),
                                  NSStringFromCGRect(tapRegion), matcher]));
  XCUICoordinate* origin =
      [app coordinateWithNormalizedOffset:CGVectorMake(0, 0)];
  [[origin coordinateWithOffset:CGVectorMake(
                                    tapPoint.x - CGRectGetMinX(appFrame),
                                    tapPoint.y - CGRectGetMinY(appFrame))] tap];
}

- (void)dismissByTappingOnTheWindowOfPopover:(id<GREYMatcher>)matcher {
  id<GREYMatcher> classMatcher = grey_kindOfClass([UIWindow class]);
  id<GREYMatcher> parentMatcher = grey_descendant(matcher);
  id<GREYMatcher> windowMatcher = grey_allOf(classMatcher, parentMatcher, nil);

  [self tapOutsideElementWithMatcher:matcher excludingPresentedContainer:YES];

  // Verify the window is not visible.
  ConditionBlock condition = ^{
    NSError* error = nil;
    [[EarlGrey selectElementWithMatcher:windowMatcher]
        assertWithMatcher:grey_notVisible()
                    error:&error];
    return !error;
  };
  GREYAssert(base::test::ios::WaitUntilConditionOrTimeout(
                 kWaitForUIElementTimeout, condition),
             @"Popover was not dismissed.");
}

- (void)longPressElementOnWebView:(ElementSelector*)selector {
  // Use triggers_context_menu = true as this is really "triggers_browser_menu".
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::LongPressElementForContextMenu(
                        selector, true /* menu should appear */)];
}

- (void)triggerEditMenu:(ElementSelector*)selector {
  [[EarlGrey selectElementWithMatcher:[EditMenuAppInterface editMenuMatcher]]
      assertWithMatcher:grey_notVisible()];
  [self longPressElementOnWebView:selector];

  NSError* error = nil;
  [[EarlGrey selectElementWithMatcher:[EditMenuAppInterface editMenuMatcher]]
      assertWithMatcher:grey_sufficientlyVisible()
                  error:&error];
  if (error) {
    // If edit is not visible, try to tap the element again.
    // This is possible on inputs when the first long press just selects the
    // input.
    [self longPressElementOnWebView:selector];
    [[EarlGrey selectElementWithMatcher:[EditMenuAppInterface editMenuMatcher]]
        assertWithMatcher:grey_sufficientlyVisible()];
  }
}

- (void)focusSearchBar {
  // On iOS 26+, UIKit can collapse a navigation item's search bar into a
  // search button in the floating toolbar, which covers the search field. The
  // floating toolbar class doesn't exist on older iOS versions.
  Class floatingBarClass = NSClassFromString(@"_UIFloatingBarContainerView");
  if (floatingBarClass) {
    id<GREYMatcher> collapsedSearchButton =
        grey_allOf(grey_kindOfClassName(@"_UIButtonBarButton"),
                   grey_accessibilityLabel(@"Search"),
                   grey_ancestor(grey_kindOfClass(floatingBarClass)),
                   grey_sufficientlyVisible(), nil);
    NSError* error = nil;
    [[EarlGrey selectElementWithMatcher:collapsedSearchButton]
        assertWithMatcher:grey_notNil()
                    error:&error];
    if (!error) {
      [[EarlGrey selectElementWithMatcher:collapsedSearchButton]
          performAction:grey_tap()];
    }
  }

  [[EarlGrey selectElementWithMatcher:chrome_test_util::SearchBar()]
      performAction:grey_tap()];
}

- (void)clearAndDismissSearchBar {
  if ([ChromeEarlGrey isIPadIdiom]) {
    // On iPad, when running on iOS 26+ and building with the iOS 26+ SDK, the
    // search bar is dismissed after clearing the text. The button for clearing
    // text is always displayed.
    if (@available(iOS 26, *)) {
      [[EarlGrey
          selectElementWithMatcher:chrome_test_util::SearchBarClearTextButton()]
          performAction:grey_tap()];
      return;
    }

    // On iPad, when running on iOS < 26 or building with an SDK older than
    // iOS 26, the search bar is cleared and dismissed via the "Cancel" button.
    [[EarlGrey selectElementWithMatcher:chrome_test_util::CancelButton()]
        performAction:grey_tap()];
  } else {
    // On iPhone, the search text is cleared and the search bar is dismissed via
    // a single button press.

    // When running on iOS 26+ and building with the iOS 26+ SDK, tap the
    // "Close" button of the search bar. The Settings close button is excluded
    // because it can be visible at the same time (e.g. in the vertical sidebar
    // on the folded iPhone Duo). The search bar's close button is not scoped to
    // the search bar, because it can be in the floating toolbar instead.
    if (@available(iOS 26, *)) {
      [[EarlGrey
          selectElementWithMatcher:
              grey_allOf(chrome_test_util::CloseButton(),
                         grey_not(chrome_test_util::SettingsDoneButton()), nil)]
          performAction:grey_tap()];
      return;
    }

    // When running on iOS < 26 or building with an SDK older than iOS 26, tap
    // the "Cancel" button.
    [[EarlGrey selectElementWithMatcher:chrome_test_util::CancelButton()]
        performAction:grey_tap()];
  }
}

#pragma mark - Private

// Clears all browsing data from the device. This method needs to be called when
// the "Delete Browsing Data" panel is opened.
- (void)deleteAllBrowsingData {
  // Set 'Time Range' to 'All Time'.
  [[EarlGrey selectElementWithMatcher:
                 grey_text(l10n_util::GetNSString(
                     IDS_IOS_CLEAR_BROWSING_DATA_TIME_RANGE_SELECTOR_TITLE))]
      performAction:grey_tap()];

  NSString* timeRange = l10n_util::GetNSString(
      IDS_IOS_CLEAR_BROWSING_DATA_TIME_RANGE_OPTION_BEGINNING_OF_TIME);
  id<GREYMatcher> popupCellMenuItem = grey_allOf(
      grey_not(grey_accessibilityID(kQuickDeletePopUpButtonIdentifier)),
      ContextMenuItemWithAccessibilityLabel(timeRange), nil);
  [[EarlGrey selectElementWithMatcher:popupCellMenuItem]
      performAction:grey_tap()];

  // Tap on the browsing data subpage.
  [ChromeEarlGreyUI tapPrivacyMenuButton:BrowsingDataButtonMatcher()];

  // Wait for the "Browsing data" page to appear.
  [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:
                      QuickDeleteBrowsingDataPageTitleMatcher()];

  // Check "Autofill Data" which is unchecked by default.
  [[[EarlGrey
      selectElementWithMatcher:grey_allOf(ClearAutofillButton(),
                                          grey_sufficientlyVisible(), nil)]
         usingSearchAction:grey_swipeSlowInDirection(kGREYDirectionUp)
      onElementWithMatcher:ClearBrowsingDataView()] performAction:grey_tap()];

  // Tap the done button to save the prefs.
  [[EarlGrey selectElementWithMatcher:BrowsingDataDoneButtonMatcher()]
      performAction:grey_tap()];

  // Clear data, and confirm.
  [[EarlGrey selectElementWithMatcher:ClearBrowsingDataButton()]
      performAction:grey_tap()];

  // Wait until the spinner is cleared, meaning that clear browsing data has
  // finished.
  [self waitForAppToIdle];

  // Reset selection.
  [ChromeEarlGrey resetBrowsingDataPrefs];
}

// Waits for the clear browsing data view to become visible if `isVisible` is
// YES, otherwise waits for it to disappear. If the condition is not met within
// a timeout, a GREYAssert is induced.
- (void)waitForClearBrowsingDataViewVisible:(BOOL)isVisible {
  ConditionBlock condition = ^{
    NSError* error = nil;
    id<GREYMatcher> visibleMatcher =
        isVisible ? grey_sufficientlyVisible() : grey_nil();
    [[EarlGrey selectElementWithMatcher:ClearBrowsingDataView()]
        assertWithMatcher:visibleMatcher
                    error:&error];
    return error == nil;
  };
  NSString* errorMessage = isVisible
                               ? @"Clear browsing data view was not visible"
                               : @"Clear browsing data view was visible";
  bool clearBrowsingDataViewVisibility =
      base::test::ios::WaitUntilConditionOrTimeout(
          kWaitForClearBrowsingDataTimeout, condition);
  EG_TEST_HELPER_ASSERT_TRUE(clearBrowsingDataViewVisibility, errorMessage);
}

- (void)typeTextInOmnibox:(std::string const&)text
            andPressEnter:(BOOL)shouldPressEnter {
  BOOL textHasBeenTypedProperly = NO;
  int numberOfAttemptsPerformed = 0;
  while (!textHasBeenTypedProperly &&
         numberOfAttemptsPerformed <
             kMaxNumberOfAttemptsAtTypingTextInOmnibox) {
    [self focusOmniboxAndReplaceText:base::SysUTF8ToNSString(text)];
    numberOfAttemptsPerformed++;

    // Check that the omnibox contains the typed text.
    NSError* error = nil;
    [[EarlGrey selectElementWithMatcher:chrome_test_util::OmniboxText(text)]
        assertWithMatcher:grey_notNil()
                    error:&error];
    textHasBeenTypedProperly = error == nil;

    if (!textHasBeenTypedProperly &&
        numberOfAttemptsPerformed < kMaxNumberOfAttemptsAtTypingTextInOmnibox) {
      // Text has not been typed properly. Defocusing the omnibox so a new
      // attempt is possible next round of loop.
      if ([ChromeEarlGrey isIPadIdiom]) {
        id<GREYMatcher> typingShield = grey_accessibilityID(@"Typing Shield");
        [[EarlGrey selectElementWithMatcher:typingShield]
            performAction:grey_tap()];
      } else {
        [[EarlGrey selectElementWithMatcher:grey_buttonTitle(@"Cancel")]
            performAction:grey_tap()];
      }
    }
  }

  if (textHasBeenTypedProperly && shouldPressEnter) {
    [self pressEnter];
  }

  // Assert the text has been typed properly.
  GREYAssert(textHasBeenTypedProperly,
             @"Failed to type '%s' in the Omnibox after %d attempts.",
             text.c_str(), numberOfAttemptsPerformed);
}

@end
