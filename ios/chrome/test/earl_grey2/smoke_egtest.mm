// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <UIKit/UIKit.h>

#import "base/ios/ios_util.h"
#import "ios/chrome/browser/bookmarks/test/bookmark_earl_grey.h"
#import "ios/chrome/browser/device_reauth/test/reauthentication_app_interface.h"
#import "ios/chrome/browser/settings/password/public/passwords_table_view_constants.h"
#import "ios/chrome/browser/settings/ui_bundled/password/password_settings/password_settings_constants.h"
#import "ios/chrome/browser/settings/ui_bundled/settings_root_table_constants.h"
#import "ios/chrome/browser/settings/ui_bundled/settings_table_view_controller_constants.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/earl_grey/chrome_actions.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey_ui.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/testing/earl_grey/app_launch_manager.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "ios/web/common/features.h"
#import "ui/base/l10n/l10n_util_mac.h"

// Test case to verify that EarlGrey tests can be launched and perform basic
// UI interactions.
@interface SmokeTestCase : ChromeTestCase
@end

@implementation SmokeTestCase

// Tests that a tab can be opened.
- (void)testOpenTab {
  // Open tools menu.
  [ChromeEarlGreyUI openToolsMenu];

  // Open new tab.
  // TODO(crbug.com/41432876): Calling the string directly is temporary while we
  // roll out a solution to access constants across the code base for EG2.
  id<GREYMatcher> newTabButtonMatcher =
      grey_accessibilityID(@"kToolsMenuNewTabId");
  [ChromeEarlGreyUI tapToolsMenuButton:newTabButtonMatcher];

  // Wait until tab opened and test if there're 2 tabs in total.
  [ChromeEarlGrey waitForMainTabCount:2];
}

// Tests that helpers from chrome_matchers.h are available for use in tests.
- (void)testTapToolsMenu {
  [[EarlGrey selectElementWithMatcher:chrome_test_util::ToolsMenuButton()]
      performAction:grey_tap()];

  [ChromeEarlGreyUI closeToolsMenu];
}

// Tests that app works correctly when using a gendered language for the UI.
- (void)testGenderedLanguage {
  AppLaunchConfiguration config = [self appConfigurationForTestCase];
  config.language = "de-DE";
  [[AppLaunchManager sharedManager] ensureAppLaunchedWithConfiguration:config];
  // Open the tools menu to display a bunch of localized strings.
  // Test passes by not crashing.
  [ChromeEarlGreyUI openToolsMenu];
  [ChromeEarlGreyUI closeToolsMenu];
}

// Tests that helpers from chrome_actions.h are available for use in tests.
- (void)testToggleSettingsSwitch {
  AppLaunchConfiguration config = [self appConfigurationForTestCase];
  config.relaunch_policy = ForceRelaunchByCleanShutdown;
  [[AppLaunchManager sharedManager] ensureAppLaunchedWithConfiguration:config];

  [ChromeEarlGreyUI openSettingsMenu];

  // Mock successful reauth when opening the Password Manager.
  [ReauthenticationAppInterface mockReauthenticationModuleExpectedResult:
                                    ReauthenticationResult::kSuccess];
  [ChromeEarlGreyUI
      tapSettingsMenuButton:grey_accessibilityID(
                                kSettingsAutofillAndPasswordsCellId)];
  [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:
                      chrome_test_util::SettingsMenuPasswordsButton()];
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::SettingsMenuPasswordsButton()]
      performAction:grey_tap()];

  // Open password settings.
  [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:
                      grey_accessibilityID(kSettingsToolbarSettingsButtonId)];
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kSettingsToolbarSettingsButtonId)]
      performAction:grey_tap()];

  // Toggle the passwords switch off and on.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kPasswordSettingsSavePasswordSwitchTableViewId)]
      performAction:chrome_test_util::TurnTableViewSwitchOn(NO)];
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kPasswordSettingsSavePasswordSwitchTableViewId)]
      performAction:chrome_test_util::TurnTableViewSwitchOn(YES)];

  // Close the settings menu.
  [[EarlGrey
      selectElementWithMatcher:grey_allOf(
                                   chrome_test_util::SettingsDoneButton(),
                                   grey_sufficientlyVisible(), nil)]
      performAction:grey_tap()];

  // Close Password Manager.
  [[EarlGrey selectElementWithMatcher:chrome_test_util::SettingsDoneButton()]
      performAction:grey_tap()];
}

// Tests that helpers from chrome_earl_grey.h are available for use in tests.
- (void)testClearBrowsingHistory {
  [ChromeEarlGrey clearBrowsingHistory];
}

// Tests that string resources are loaded into the ResourceBundle and available
// for use in tests.
- (void)testAppResourcesArePresent {
  [[EarlGrey selectElementWithMatcher:chrome_test_util::ToolsMenuButton()]
      assertWithMatcher:grey_sufficientlyVisible()];
}

// Tests that helpers in chrome_earl_grey_ui.h are available for use in tests.
- (void)testReload {
  [ChromeEarlGreyUI reload];
}

// Tests navigation-related converted helpers in chrome_earl_grey.h.
- (void)testURLNavigation {
  [ChromeEarlGrey loadURL:GURL("chrome://terms")];
  [ChromeEarlGrey reload];
  [ChromeEarlGrey loadURL:GURL("chrome://version")];
  [ChromeEarlGrey goBack];
  [ChromeEarlGrey goForward];
}

// Tests tab open/close-related converted helpers in chrome_earl_grey.h.
- (void)testTabOpeningAndClosing {
  [ChromeEarlGrey closeAllTabsInCurrentMode];
  [ChromeEarlGrey closeAllIncognitoTabs];

  [ChromeEarlGrey openNewTab];
  [ChromeEarlGrey openNewIncognitoTab];
  [ChromeEarlGrey openNewTab];
  [ChromeEarlGrey waitForMainTabCount:2];
  [ChromeEarlGrey waitForIncognitoTabCount:1];

  [ChromeEarlGrey closeAllTabsInCurrentMode];
  [ChromeEarlGrey closeAllIncognitoTabs];
  [ChromeEarlGrey waitForMainTabCount:0];
  [ChromeEarlGrey waitForIncognitoTabCount:0];

  [ChromeEarlGrey openNewTab];
}

// Tests bookmark converted helpers in chrome_earl_grey.h.
- (void)testBookmarkHelpers {
  [BookmarkEarlGrey waitForBookmarkModelLoaded];
  [BookmarkEarlGrey clearBookmarks];
}

// Tests helpers involving fake sync servers and autofill profiles in
// chrome_earl_grey.h
- (void)testAutofillProfileSyncToFakeServer {
  std::string fakeGUID = "b67e5ca1e09345d0aecfc2155c1f6b11";
  std::string profileName = "testAutofillProfileSyncToFakeServer";

  [ChromeEarlGrey clearAutofillProfileWithGUID:fakeGUID];
  GREYAssertTrue(![ChromeEarlGrey isAutofillProfilePresentWithGUID:fakeGUID
                                               autofillProfileName:profileName],
                 @"Autofill profile should not be present.");
  [ChromeEarlGrey addAutofillProfileToFakeSyncServerWithGUID:fakeGUID
                                         autofillProfileName:profileName];
}

// Tests waitForSufficientlyVisibleElementWithMatcher in chrome_earl_grey.h
- (void)testWaitForSufficientlyVisibleElementWithMatcher {
  [[EarlGrey selectElementWithMatcher:chrome_test_util::FakeOmnibox()]
      performAction:grey_tap()];
  [ChromeEarlGrey
      waitForSufficientlyVisibleElementWithMatcher:chrome_test_util::Omnibox()];
}

// Tests executeJavaScript:error: in chrome_earl_grey.h
- (void)testExecuteJavaScript {
  base::Value result = [ChromeEarlGrey evaluateJavaScript:@"0"];
  NSNumber* actualResult = [NSNumber numberWithInt:result.GetDouble()];
  GREYAssertEqualObjects(@0, actualResult,
                         @"Actual JavaScript execution result: %@",
                         actualResult);
}

// Tests typed URL converted helpers in chrome_earl_grey.h.
- (void)testTypedURLHelpers {
  const GURL mockURL("http://not-a-real-site.test/");

  [ChromeEarlGrey addHistoryServiceTypedURL:mockURL];
  [ChromeEarlGrey deleteHistoryServiceTypedURL:mockURL];
}

// Tests accessibility util converted helper in chrome_earl_grey.h.
- (void)testAccessibilityUtil {
  [ChromeEarlGrey loadURL:GURL("chrome://version")];
  [ChromeEarlGrey verifyAccessibilityForCurrentScreen];
}

// Tests enabling/disabling features through [AppLaunchManager
// ensureAppLaunchedWithFeaturesEnabled]
- (void)testAppLaunchManagerLaunchWithFeatures {
  if ([ChromeTestCase forceRestartAndWipe]) {
    EARL_GREY_TEST_SKIPPED(@"NoForceRelaunchAndResetState being removed.");
  }
  [[AppLaunchManager sharedManager]
      ensureAppLaunchedWithFeaturesEnabled:{kTestFeature}
                                  disabled:{}
                            relaunchPolicy:NoForceRelaunchAndResetState];

  GREYAssertTrue([ChromeEarlGrey isTestFeatureEnabled],
                 @"kTestFeature should be enabled");

  GREYAssertEqual([ChromeEarlGrey mainTabCount], 1U,
                  @"Exactly one new tab should be opened.");
}

// Tests enabling variations and trigger variations through [AppLaunchManager
// ensureAppLaunchedWithLaunchConfiguration:]
- (void)testAppLaunchManagerLaunchWithVariations {
  AppLaunchConfiguration config;
  config.variations_enabled = {111111, 222222};
  config.trigger_variations_enabled = {999999, 777777};
  [[AppLaunchManager sharedManager] ensureAppLaunchedWithConfiguration:config];

  GREYAssertTrue([ChromeEarlGrey isTriggerVariationEnabled:999999],
                 @"Trigger variation 123456 should be enabled");
  GREYAssertTrue([ChromeEarlGrey isTriggerVariationEnabled:777777],
                 @"Trigger variation 123456 should be enabled");
  GREYAssertTrue([ChromeEarlGrey isVariationEnabled:111111],
                 @"Variation 987654 should be enabled");
  GREYAssertTrue([ChromeEarlGrey isVariationEnabled:222222],
                 @"Variation 987654 should be enabled");

  GREYAssertEqual([ChromeEarlGrey mainTabCount], 1U,
                  @"Exactly one new tab should be opened.");
}

// Tests AppLaunchManager can pass an arbitrary arg to host app.
- (void)testAppLaunchManagerLaunchWithArbitraryArgs {
  AppLaunchConfiguration config;
  config.additional_args = {"-switch1", "--switch2", "--switch3=somevalue"};
  config.relaunch_policy = ForceRelaunchByKilling;

  [[AppLaunchManager sharedManager] ensureAppLaunchedWithConfiguration:config];

  GREYAssertTrue([ChromeEarlGrey appHasLaunchSwitch:"switch1"],
                 @"switch1 should be in app launch switches.");
  GREYAssertTrue([ChromeEarlGrey appHasLaunchSwitch:"switch2"],
                 @"switch2 should be in app launch switches.");
  GREYAssertTrue([ChromeEarlGrey appHasLaunchSwitch:"switch3"],
                 @"switch3 should be in app launch switches.");

  GREYAssertFalse([ChromeEarlGrey appHasLaunchSwitch:"switch4"],
                  @"switch4 should not be in app launch switches.");
}

// Tests gracefully kill through AppLaunchManager.
- (void)testAppLaunchManagerForceRelaunchByCleanShutdown {
  [ChromeEarlGrey openNewTab];
  [[AppLaunchManager sharedManager] ensureAppLaunchedWithFeaturesEnabled:{}
      disabled:{}
      relaunchPolicy:ForceRelaunchByCleanShutdown];
  [ChromeEarlGrey waitForMainTabCount:1];
}

// Tests hard kill(crash) through AppLaunchManager.
- (void)testAppLaunchManagerForceRelaunchByKilling {
  [ChromeEarlGrey loadURL:GURL("chrome://version")];
  [ChromeEarlGrey openNewIncognitoTab];
  [ChromeEarlGrey openNewTab];
  [ChromeEarlGrey loadURL:GURL("chrome://about")];
  [ChromeEarlGrey saveSessionImmediately];
  [[AppLaunchManager sharedManager] ensureAppLaunchedWithFeaturesEnabled:{}
      disabled:{}
      relaunchPolicy:ForceRelaunchByKilling];
  [ChromeEarlGrey waitForMainTabCount:2];
  [ChromeEarlGrey waitForIncognitoTabCount:1];
}

// Tests running resets after relaunch through AppLaunchManager.
- (void)testAppLaunchManagerNoForceRelaunchAndResetState {
  if ([ChromeTestCase forceRestartAndWipe]) {
    EARL_GREY_TEST_SKIPPED(@"NoForceRelaunchAndResetState being removed.");
  }
  [self disableMockAuthentication];
  [ChromeEarlGrey openNewTab];
  [[AppLaunchManager sharedManager]
      ensureAppLaunchedWithFeaturesEnabled:{kTestFeature}
                                  disabled:{}
                            relaunchPolicy:NoForceRelaunchAndResetState];
  [ChromeEarlGrey waitForMainTabCount:1];
  DCHECK([ChromeEarlGrey isFakeSyncServerSetUp]);
}

// Tests no force relaunch.
- (void)testAppLaunchManagerNoForceRelaunchAndKeepState {
  if ([ChromeTestCase forceRestartAndWipe]) {
    EARL_GREY_TEST_SKIPPED(@"NoForceRelaunchAndKeepState being removed.");
  }
  [self disableMockAuthentication];
  [ChromeEarlGrey openNewTab];
  // No relauch when feature list isn't changed.
  AppLaunchConfiguration config = [super appConfigurationForTestCase];
  [[AppLaunchManager sharedManager]
      ensureAppLaunchedWithFeaturesEnabled:config.features_enabled
                                  disabled:config.features_disabled
                            relaunchPolicy:NoForceRelaunchAndKeepState];
  [ChromeEarlGrey waitForMainTabCount:2];
}

// Tests backgrounding app and moving app back through AppLaunchManager.
- (void)testAppLaunchManagerBackgroundAndForegroundApp {
  [ChromeEarlGrey openNewTab];
  [ChromeEarlGrey loadURL:GURL("chrome://version")];
  [[AppLaunchManager sharedManager] backgroundAndForegroundApp];
  [ChromeEarlGrey waitForMainTabCount:2];
}

// Tests isCompactWidth method in chrome_earl_grey.h.
- (void)testisCompactWidth {
  BOOL expectedIsCompactWidth =
      [[chrome_test_util::GetAnyKeyWindow() traitCollection]
          horizontalSizeClass] == UIUserInterfaceSizeClassCompact;
  GREYAssertTrue([ChromeEarlGrey isCompactWidth] == expectedIsCompactWidth,
                 @"isCompactWidth should return %@",
                 expectedIsCompactWidth ? @"YES" : @"NO");
}

// Tests helpers that retrieve prefs and local state values.
- (void)testGetPrefs {
  // The actual pref names and values below are irrelevant, but the calls
  // themselves should return data without crashing or asserting.
  [ChromeEarlGrey localStateBooleanPref:prefs::kAppStoreRatingPolicyEnabled];

  [ChromeEarlGrey userBooleanPref:prefs::kIosBookmarkPromoAlreadySeen];
  [ChromeEarlGrey userIntegerPref:prefs::kIosBookmarkCachedTopMostRow];
  [ChromeEarlGrey userStringPref:prefs::kDefaultCharset];
}

// Exercises posture and orientation states on the iPhone Duo simulator.
- (void)testDuoHingeAndOrientation {
  if (![ChromeEarlGrey isDuoSimulator]) {
    EARL_GREY_TEST_SKIPPED(@"Test only supported on iPhone Duo simulator.");
  }

  if (@available(iOS 27.1, *)) {
    const UIHingeStatus kHingeStatuses[] = {
        UIHingeStatusClosed,         // Cover display, compact width
        UIHingeStatusPartiallyOpen,  // Book (inner display, regular width)
        UIHingeStatusFullyOpen,      // Open (inner display, regular width)
    };
    const UIDeviceOrientation kOrientations[] = {
        UIDeviceOrientationPortrait,
        UIDeviceOrientationLandscapeLeft,
    };

    for (UIHingeStatus status : kHingeStatuses) {
      [ChromeEarlGrey setSimulatedDuoHingeStatus:status];
      BOOL isCoverDisplay = (status == UIHingeStatusClosed);
      for (UIDeviceOrientation orientation : kOrientations) {
        [ChromeEarlGrey setSimulatedDuoOrientation:orientation];
        UIInterfaceOrientation interfaceOrientation =
            [ChromeEarlGrey interfaceOrientation];
        BOOL deviceIsPortrait = (orientation == UIDeviceOrientationPortrait);
        // Unfolding the inner display (951x669) makes the screen wider than
        // tall when held in portrait, inverting the interface orientation
        // relative to the device orientation.
        BOOL expectPortraitInterface =
            isCoverDisplay ? deviceIsPortrait : !deviceIsPortrait;
        if (expectPortraitInterface) {
          GREYAssertTrue(
              UIInterfaceOrientationIsPortrait(interfaceOrientation),
              @"Expected portrait interface orientation for status %ld",
              static_cast<long>(status));
        } else {
          GREYAssertTrue(
              UIInterfaceOrientationIsLandscape(interfaceOrientation),
              @"Expected landscape interface orientation for status %ld",
              static_cast<long>(status));
        }
        GREYAssertEqual(
            [ChromeEarlGrey isCompactWidth], isCoverDisplay,
            @"Unexpected horizontal size class for hinge status %ld",
            static_cast<long>(status));
        [ChromeEarlGrey waitForUIElementToAppearWithMatcher:
                            chrome_test_util::ToolsMenuButton()];
      }
    }

    // Also verify EarlGrey's interface-orientation rotation API while unfolded.
    GREYAssertTrue(
        [EarlGrey
            rotateInterfaceToOrientation:UIInterfaceOrientationLandscapeLeft
                                   error:nil],
        @"Failed to rotate unfolded Duo to landscape interface.");
    GREYAssertTrue(
        UIInterfaceOrientationIsLandscape(
            [ChromeEarlGrey interfaceOrientation]),
        @"Expected landscape interface orientation after EarlGrey rotation.");
    GREYAssertTrue(
        [EarlGrey rotateInterfaceToOrientation:UIInterfaceOrientationPortrait
                                         error:nil],
        @"Failed to rotate unfolded Duo to portrait interface.");
    GREYAssertTrue(
        UIInterfaceOrientationIsPortrait([ChromeEarlGrey interfaceOrientation]),
        @"Expected portrait interface orientation after EarlGrey rotation.");
  }
}

// A test designed to fail, to verify test expectations.
// TODO(crbug.com/568719330): This test is currently crashing instead of failing.
- (void)testFailingMethod {
  GREYAssertTrue(NO, @"This test is expected to fail.");
}

// A test designed to crash, to verify test expectations.
- (void)testCrashingMethod {
  [NSException raise:@"SmokeTestCrashException"
              format:@"Expected smoke test crash"];
}

// A test designed to fail (or pass), to verify flaky expectations.
// TODO(crbug.com/568719330): This test is currently crashing instead of failing.
- (void)testFlakyFailureMethod {
  GREYAssertTrue(NO, @"This test is expected to fail flakily.");
}

// A test designed to crash (or pass), to verify flaky crash expectations.
- (void)testFlakyCrashMethod {
  [NSException raise:@"SmokeTestFlakyCrashException"
              format:@"Expected smoke test flaky crash"];
}

// A test designed to pass, to verify flaky expectations allow passing runs.
- (void)testFlakyPassingMethod {
  GREYAssertTrue(YES, @"This test is expected to pass.");
}

// A test designed to pass, to verify flaky crash expectations allow passing
// runs.
- (void)testFlakyCrashPassingMethod {
  GREYAssertTrue(
      YES, @"This test is expected to pass under flaky crash expectations.");
}

@end
