// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <XCTest/XCTest.h>

#import "base/test/ios/wait_util.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/testing/earl_grey/app_launch_configuration.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "ui/base/l10n/l10n_util_mac.h"

namespace {

// Bundle identifier for the iOS Settings app.
NSString* const kIOSSettingsBundleIdentifier = @"com.apple.Preferences";

// Returns a matcher for the visible Default Browser banner promo text.
id<GREYMatcher> BannerPromoTextMatcher() {
  return grey_allOf(grey_text(l10n_util::GetNSString(
                        IDS_IOS_DEFAULT_BROWSER_BANNER_PROMO_TEXT)),
                    grey_sufficientlyVisible(), nil);
}

}  // namespace

// Tests the Default Browser settings screen launched from promos.
@interface DefaultBrowserSettingsTestCase : ChromeTestCase
@end

@implementation DefaultBrowserSettingsTestCase

- (AppLaunchConfiguration)appConfigurationForTestCase {
  AppLaunchConfiguration config;
  config.relaunch_policy = ForceRelaunchByCleanShutdown;
  config.iph_feature_enabled =
      feature_engagement::kIPHiOSDefaultBrowserBannerPromoFeature.name;
  return config;
}

- (void)setUp {
  [super setUp];
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  [ChromeEarlGrey clearDefaultBrowserPromoData];
}

- (void)tearDownHelper {
  [ChromeEarlGrey clearDefaultBrowserPromoData];
  [super tearDownHelper];
}

// Tests that tapping the primary CTA ("Go to Settings") on the Default Browser
// settings sheet opened from the banner promo dismisses the sheet and the
// banner promo upon returning to Chrome.
- (void)testBannerPromoDismissesOnPrimaryCTA {
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/echo")];

  // Wait for the banner promo to appear and tap it to open Default Browser
  // settings.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:BannerPromoTextMatcher()];
  [[EarlGrey selectElementWithMatcher:BannerPromoTextMatcher()]
      performAction:grey_tap()];

  // Verify the Default Browser settings screen is presented and the banner
  // promo is hidden.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:
          chrome_test_util::DefaultBrowserSettingsTableViewMatcher()];
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:BannerPromoTextMatcher()];

  // Tap the primary CTA ("Go to Settings...").
  id<GREYMatcher> primaryButton = chrome_test_util::ButtonStackPrimaryButton();
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:primaryButton];
  [[EarlGrey selectElementWithMatcher:primaryButton] performAction:grey_tap()];

  // Close iOS Settings and return to Chrome if tapping the CTA opened it.
  // On physical iOS 18.3+ devices, `OpenIOSDefaultBrowserSettingsPage` routes
  // through `PictureInPictureCoordinator`, which may keep the PiP view
  // controller in-app instead of opening `com.apple.Preferences`. Only require
  // `com.apple.Preferences` on simulators while still asserting below that the
  // Default Browser settings sheet and banner promo dismissed.
  XCUIApplication* settingsApp = [[XCUIApplication alloc]
      initWithBundleIdentifier:kIOSSettingsBundleIdentifier];
  BOOL settingsOpened = [settingsApp
      waitForState:XCUIApplicationStateRunningForeground
           timeout:base::test::ios::kWaitForUIElementTimeout.InSecondsF()];
#if TARGET_OS_SIMULATOR
  GREYAssertTrue(settingsOpened, @"The iOS Settings app should have opened.");
#endif
  if (settingsOpened) {
    [settingsApp terminate];
    [[[XCUIApplication alloc] init] activate];
  }

  // Both the Default Browser settings sheet and the banner promo should be
  // dismissed.
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:
          chrome_test_util::DefaultBrowserSettingsTableViewMatcher()];
  [[EarlGrey selectElementWithMatcher:BannerPromoTextMatcher()]
      assertWithMatcher:grey_nil()];
}

@end
