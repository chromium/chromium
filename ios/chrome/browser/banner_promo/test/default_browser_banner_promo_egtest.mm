// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <UIKit/UIKit.h>

#import <memory>
#import <string>

#import "base/functional/bind.h"
#import "base/strings/stringprintf.h"
#import "base/test/ios/wait_util.h"
#import "base/time/time.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/testing/earl_grey/app_launch_configuration.h"
#import "ios/testing/earl_grey/app_launch_manager.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "net/test/embedded_test_server/http_request.h"
#import "net/test/embedded_test_server/http_response.h"
#import "ui/base/l10n/l10n_util_mac.h"

namespace {

// Path serving an HTML page with a link that opens a second tab.
constexpr char kOpenNewTabPagePath[] = "/open_new_tab.html";

// Element ID for the link on `kOpenNewTabPagePath`.
NSString* const kOpenNewTabLinkID = @"open_new_tab_link";

// Number of impressions in a single banner promo session.
constexpr int kSessionImpressionLimit = 5;

// Returns a matcher for the visible Default Browser banner promo text.
id<GREYMatcher> BannerPromoTextMatcher() {
  return grey_allOf(grey_text(l10n_util::GetNSString(
                        IDS_IOS_DEFAULT_BROWSER_BANNER_PROMO_TEXT)),
                    grey_sufficientlyVisible(), nil);
}

// Returns a matcher for the visible Default Browser banner promo close button.
id<GREYMatcher> BannerPromoCloseButtonMatcher() {
  return grey_allOf(chrome_test_util::ButtonWithAccessibilityLabelId(
                        IDS_IOS_BANNER_PROMO_CLOSE_BUTTON_ACCESSIBILITY_LABEL),
                    grey_sufficientlyVisible(), nil);
}

// Waits for the total number of connected windows to match `expectedCount`.
void WaitForWindowCount(NSUInteger expectedCount) {
  GREYCondition* windowCountCheck = [GREYCondition
      conditionWithName:@"Waiting for window count"
                  block:^{
                    return [ChromeEarlGrey windowCount] == expectedCount;
                  }];
  GREYAssertTrue(
      [windowCountCheck
          waitWithTimeout:base::test::ios::kWaitForUIElementTimeout.InSecondsF()
             pollInterval:base::test::ios::kSpinDelaySeconds.InSecondsF()],
      @"Expected %lu connected window(s).",
      static_cast<unsigned long>(expectedCount));
}

// Serves an HTML page containing a link that opens `/echo?tab=2` in a new tab.
std::unique_ptr<net::test_server::HttpResponse> ProvideOpenNewTabResponse(
    const net::test_server::HttpRequest& request) {
  if (request.relative_url != kOpenNewTabPagePath) {
    return nullptr;
  }
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_content_type("text/html");
  response->set_content(
      "<html><body><a id='open_new_tab_link' href='/echo?tab=2' "
      "target='_blank'>Open second tab</a></body></html>");
  return response;
}

}  // namespace

// EarlGrey tests for the Default Browser banner promo.
@interface DefaultBrowserBannerPromoTestCase : ChromeTestCase
@end

@implementation DefaultBrowserBannerPromoTestCase

- (AppLaunchConfiguration)appConfigurationForTestCase {
  AppLaunchConfiguration config;
  config.relaunch_policy = ForceRelaunchByKilling;
  config.iph_feature_enabled =
      feature_engagement::kIPHiOSDefaultBrowserBannerPromoFeature.name;
  return config;
}

- (void)setUp {
  [super setUp];
  self.testServer->RegisterRequestHandler(
      base::BindRepeating(&ProvideOpenNewTabResponse));
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  [ChromeEarlGrey clearDefaultBrowserPromoData];
}

- (void)tearDownHelper {
  [ChromeEarlGrey clearDefaultBrowserPromoData];
  [super tearDownHelper];
}

// Tests that the banner promo does not appear on the NTP and appears after
// navigating to a web page.
- (void)testPromoAppears {
  [[EarlGrey selectElementWithMatcher:BannerPromoTextMatcher()]
      assertWithMatcher:grey_nil()];

  [ChromeEarlGrey loadURL:self.testServer->GetURL("/echo")];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:BannerPromoTextMatcher()];
}

// Tests that tapping the close button dismisses the banner promo and prevents
// it from reappearing on subsequent navigations.
- (void)testPromoDismissedByCloseButton {
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/echo")];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:BannerPromoTextMatcher()];

  [[EarlGrey selectElementWithMatcher:BannerPromoCloseButtonMatcher()]
      performAction:grey_tap()];
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:BannerPromoTextMatcher()];

  // Navigating again should not re-display the dismissed promo.
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/echo?after_close=1")];
  [[EarlGrey selectElementWithMatcher:BannerPromoTextMatcher()]
      assertWithMatcher:grey_nil()];
}

// Tests that tapping the banner promo opens Default Browser settings and
// dismisses the banner promo once settings is closed.
- (void)testPromoDismissedByTap {
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/echo")];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:BannerPromoTextMatcher()];

  [[EarlGrey selectElementWithMatcher:BannerPromoTextMatcher()]
      performAction:grey_tap()];
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:
          chrome_test_util::DefaultBrowserSettingsTableViewMatcher()];

  // Close Default Browser settings and verify the underlying banner promo was
  // dismissed and stays hidden on subsequent navigations.
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::NavigationBarCancelButton()]
      performAction:grey_tap()];
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:
          chrome_test_util::DefaultBrowserSettingsTableViewMatcher()];
  [[EarlGrey selectElementWithMatcher:BannerPromoTextMatcher()]
      assertWithMatcher:grey_nil()];

  [ChromeEarlGrey loadURL:self.testServer->GetURL("/echo?after_tap=1")];
  [[EarlGrey selectElementWithMatcher:BannerPromoTextMatcher()]
      assertWithMatcher:grey_nil()];
}

// Tests that the banner promo stays visible across 5 navigations and hides on
// the 6th navigation.
- (void)testPromoShowsForImpressionLimit {
  for (int i = 1; i <= kSessionImpressionLimit; ++i) {
    [ChromeEarlGrey loadURL:self.testServer->GetURL(
                                base::StringPrintf("/echo?page=%d", i))];
    [ChromeEarlGrey
        waitForUIElementToAppearWithMatcher:BannerPromoTextMatcher()];
  }

  // The next navigation exceeds the session impression limit and hides the
  // promo.
  [ChromeEarlGrey loadURL:self.testServer->GetURL(base::StringPrintf(
                              "/echo?page=%d", kSessionImpressionLimit + 1))];
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:BannerPromoTextMatcher()];
}

// Tests that the banner promo stays visible when switching between non-NTP
// tabs and hides when opening an NTP tab.
- (void)testPromoShowsWhenSwitchingTabs {
  // Display 1: load a web page with a link that opens a second tab.
  [ChromeEarlGrey loadURL:self.testServer->GetURL(kOpenNewTabPagePath)];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:BannerPromoTextMatcher()];

  // Display 2: open a second non-NTP tab via a `target=_blank` link and wait
  // for `/echo?tab=2` to finish loading before switching tabs.
  [ChromeEarlGrey tapWebStateElementWithID:kOpenNewTabLinkID];
  [ChromeEarlGrey waitForMainTabCount:2];
  [ChromeEarlGrey waitForWebStateContainingText:"Echo"];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:BannerPromoTextMatcher()];

  // Display 3: switch back to the first non-NTP tab.
  [ChromeEarlGrey selectTabAtIndex:0];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:BannerPromoTextMatcher()];

  // Display 4: switch back to the second non-NTP tab.
  [ChromeEarlGrey selectTabAtIndex:1];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:BannerPromoTextMatcher()];

  // Opening a new NTP tab suppresses and ends the promo session.
  [ChromeEarlGrey openNewTab];
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:BannerPromoTextMatcher()];
}

// Tests that the banner promo displays across multiple windows on iPad.
- (void)testPromoShowsInMultipleWindows {
  if (![ChromeEarlGrey areMultipleWindowsSupported]) {
    EARL_GREY_TEST_SKIPPED(@"Multiple windows are not supported.");
  }

  // Open a second window and navigate both windows off the NTP so neither
  // window suppresses the promo.
  [ChromeEarlGrey openNewWindow];
  [ChromeEarlGrey waitUntilReadyWindowWithNumber:1];
  [ChromeEarlGrey waitForForegroundWindowCount:2];

  [ChromeEarlGrey loadURL:self.testServer->GetURL("/echo?window=0")
       inWindowWithNumber:0];
  [ChromeEarlGrey waitForWebStateContainingText:"Echo" inWindowWithNumber:0];
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/echo?window=1")
       inWindowWithNumber:1];
  [ChromeEarlGrey waitForWebStateContainingText:"Echo" inWindowWithNumber:1];

  // On iPadOS 26+, overlapping windows share screen coordinates and EarlGrey's
  // visibility checker orders scenes arbitrarily, so either window can appear
  // occluded while both are open. Closing the peer window does not alter
  // `DefaultBrowserBannerPromoAppAgent`'s shown state, allowing
  // `grey_sufficientlyVisible()` to verify each window unobscured.
  [ChromeEarlGrey closeWindowWithNumber:1];
  [ChromeEarlGrey waitForForegroundWindowCount:1];
  WaitForWindowCount(1);
  [EarlGrey setRootMatcherForSubsequentInteractions:nil];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:BannerPromoTextMatcher()];

  // Close tabs and persist the clean session before relaunching so the
  // relaunched app starts on the NTP and the FET demo-mode
  // `OnceConditionValidator` does not fire before the second window opens.
  [ChromeEarlGrey closeAllTabs];
  [ChromeEarlGrey saveSessionImmediately];
  [[AppLaunchManager sharedManager]
      ensureAppLaunchedWithConfiguration:[self appConfigurationForTestCase]];
  [ChromeEarlGrey clearDefaultBrowserPromoData];

  [ChromeEarlGrey openNewWindow];
  [ChromeEarlGrey waitUntilReadyWindowWithNumber:1];
  [ChromeEarlGrey waitForForegroundWindowCount:2];

  [ChromeEarlGrey loadURL:self.testServer->GetURL("/echo?window=0b")
       inWindowWithNumber:0];
  [ChromeEarlGrey waitForWebStateContainingText:"Echo" inWindowWithNumber:0];
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/echo?window=1b")
       inWindowWithNumber:1];
  [ChromeEarlGrey waitForWebStateContainingText:"Echo" inWindowWithNumber:1];

  [ChromeEarlGrey closeWindowWithNumber:0];
  [ChromeEarlGrey waitForForegroundWindowCount:1];
  WaitForWindowCount(1);
  [ChromeEarlGrey changeWindowWithNumber:1 toNewNumber:0];
  [EarlGrey setRootMatcherForSubsequentInteractions:nil];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:BannerPromoTextMatcher()];
}

// Tests that rotating to landscape on iPhone keeps the banner promo visible
// per the orientation accessibility requirement (crrev.com/c/6311349).
- (void)testPromoRemainsVisibleInLandscapeOnIPhone {
  if ([ChromeEarlGrey isIPadIdiom]) {
    EARL_GREY_TEST_SKIPPED(@"iPhone-only orientation test.");
  }

  [ChromeEarlGrey loadURL:self.testServer->GetURL("/echo")];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:BannerPromoTextMatcher()];

  [EarlGrey rotateInterfaceToOrientation:UIInterfaceOrientationLandscapeLeft
                                   error:nil];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:BannerPromoTextMatcher()];

  [EarlGrey rotateInterfaceToOrientation:UIInterfaceOrientationPortrait
                                   error:nil];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:BannerPromoTextMatcher()];
}

@end
