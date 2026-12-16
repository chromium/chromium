// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <XCTest/XCTest.h>

#import "base/apple/foundation_util.h"
#import "base/metrics/field_trial.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "components/strings/grit/components_strings.h"
#import "components/version_info/version_info.h"
#import "components/webui/chrome_urls/pref_names.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/browser/webui/ui_bundled/web_ui_test_utils.h"
#import "ios/chrome/common/channel_info.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey_ui.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/components/webui/web_ui_url_constants.h"
#import "ios/testing/earl_grey/app_launch_configuration.h"
#import "ios/testing/earl_grey/app_launch_manager.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "ios/web/public/test/element_selector.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "ui/base/device_form_factor.h"
#import "ui/base/l10n/l10n_util.h"

using chrome_test_util::BackButton;
using chrome_test_util::ForwardButton;

// Test case for chrome://* WebUI pages.
@interface WebUITestCase : ChromeTestCase
@end

@implementation WebUITestCase

- (void)tearDownHelper {
  [ChromeEarlGrey
      resetDataForLocalStatePref:chrome_urls::kInternalOnlyUisEnabled];
  [super tearDownHelper];
}

// Tests that the WebUI pages (chrome://version) have the correct User Agent.
- (void)testUserAgent {
  [ChromeEarlGrey loadURL:WebUIPageUrlWithHost(kChromeUIVersionHost)];

  NSString* userAgent = [ChromeEarlGrey mobileUserAgentString];
  // Verify that JavaScript navigator.userAgent returns the mobile User Agent.
  base::Value result =
      [ChromeEarlGrey evaluateJavaScript:@"navigator.userAgent"];
  GREYAssertTrue(result.is_string(), @"Result is not a string.");
  NSString* navigatorUserAgent = base::SysUTF8ToNSString(result.GetString());
  GREYAssertEqualObjects(userAgent, navigatorUserAgent,
                         @"User-Agent strings did not match");
}

// Tests that chrome://version renders and contains correct version number and
// user agent string.
- (void)testVersion {
  [ChromeEarlGrey loadURL:WebUIPageUrlWithHost(kChromeUIVersionHost)];

  // Verify that app version is present on the page.
  const std::string version(version_info::GetVersionNumber());
  [ChromeEarlGrey waitForWebStateContainingText:version];

  NSString* userAgent = [ChromeEarlGrey mobileUserAgentString];
  std::string userAgentString = base::SysNSStringToUTF8(userAgent);

  // Verify that mobile User Agent string is present on the page. Testing for
  // only a portion of the string is sufficient to ensure the value has been
  // populated in the UI and it is not blank. However, the exact string value is
  // not validated as this test does not have access to get the full User Agent
  // string from the WebClient.
  [ChromeEarlGrey waitForWebStateContainingText:userAgentString];
}

// Tests that clicking on a chrome://terms link from chrome://chrome-urls
// navigates to terms page.
- (void)testChromeURLNavigateToTerms {
  [ChromeEarlGrey loadURL:WebUIPageUrlWithHost(kChromeUIChromeURLsHost)];
  [ChromeEarlGrey waitForWebStateContainingText:"chrome://terms"];

  // Tap on chrome://terms link on the page.
  NSString* clickLinkScript =
      @"document.body.querySelector('chrome-urls-app')"
       ".shadowRoot.querySelector('a[href=\"chrome://terms\"]').click()";
  [ChromeEarlGrey evaluateJavaScriptForSideEffect:clickLinkScript];

  // Verify that the resulting page is chrome://terms.
  [ChromeEarlGrey waitForWebStateVisibleURL:GURL(kChromeUITermsURL)];
  const std::string kTermsText = "Terms of Service";
  [ChromeEarlGrey waitForWebStateContainingText:kTermsText];
}

// Tests that back navigation functions properly after navigation via anchor
// click.
- (void)testChromeURLBackNavigationFromAnchorClick {
  [ChromeEarlGrey loadURL:GURL(kChromeUIChromeURLsURL)];
  [ChromeEarlGrey waitForWebStateContainingText:"chrome://version"];

  // Tap on chrome://version link on the page.
  NSString* clickLinkScript =
      @"document.body.querySelector('chrome-urls-app')"
       ".shadowRoot.querySelector('a[href=\"chrome://version\"]').click()";
  [ChromeEarlGrey evaluateJavaScriptForSideEffect:clickLinkScript];

  // Verify that the resulting page is chrome://version.
  [ChromeEarlGrey waitForWebStateVisibleURL:GURL(kChromeUIVersionURL)];
  [ChromeEarlGrey
      waitForWebStateContainingText:l10n_util::GetStringUTF8(
                                        IDS_IOS_ABOUT_VERSION_COMPANY_NAME)];

  // Tap the back button in the toolbar and verify that the resulting page is
  // the previously visited page chrome://chrome-urls.
  [[EarlGrey selectElementWithMatcher:BackButton()] performAction:grey_tap()];
  [ChromeEarlGrey waitForWebStateVisibleURL:GURL(kChromeUIChromeURLsURL)];
  [ChromeEarlGrey waitForWebStateContainingText:"List of Chrome URLs"];
}

// Tests that back and forward navigation between chrome URLs functions
// properly.
- (void)testChromeURLBackAndForwardAndReloadNavigation {
  // Navigate to the first URL chrome://version.
  [ChromeEarlGrey loadURL:GURL(kChromeUIVersionURL)];

  // Navigate to the second URL chrome://chrome-urls.
  [ChromeEarlGrey loadURL:GURL(kChromeUIChromeURLsURL)];

  // Tap the back button in the toolbar and verify that the resulting page's URL
  // corresponds to the first URL chrome://version that was loaded.
  [[EarlGrey selectElementWithMatcher:BackButton()] performAction:grey_tap()];
  [ChromeEarlGrey waitForWebStateVisibleURL:GURL(kChromeUIVersionURL)];

  // Tap the forward button in the toolbar and verify that the resulting page's
  // URL corresponds the second URL chrome://chrome-urls that was loaded.
  [[EarlGrey selectElementWithMatcher:ForwardButton()]
      performAction:grey_tap()];
  [ChromeEarlGrey waitForWebStateVisibleURL:GURL(kChromeUIChromeURLsURL)];

  // Tap the back button in the toolbar then reload, and verify that the
  // resulting page corresponds to the first URL.
  [[EarlGrey selectElementWithMatcher:BackButton()] performAction:grey_tap()];
  [ChromeEarlGrey waitForPageToFinishLoading];
  [ChromeEarlGrey reload];
  [ChromeEarlGrey waitForWebStateVisibleURL:GURL(kChromeUIVersionURL)];

  // Make sure forward navigation is still possible.
  [[EarlGrey selectElementWithMatcher:ForwardButton()]
      performAction:grey_tap()];
  [ChromeEarlGrey waitForWebStateVisibleURL:GURL(kChromeUIChromeURLsURL)];
}

// Tests that all URLs on chrome://chrome-urls page load without error.
- (void)testChromeURLsLoadWithoutError {
  // Load WebUI pages and verify they load without any error.
  for (const std::string_view host : kChromeHostURLs) {
    // Exclude non-WebUI pages, as they do not go through a "loading" phase.
    if (host == kChromeUINewTabHost) {
      continue;
    }
    GURL URL = WebUIPageUrlWithHost(host);
    [ChromeEarlGrey loadURL:URL];

    [ChromeEarlGrey waitForWebStateVisibleURL:URL];
  }
}

// Tests that loading an invalid Chrome URL results in an error page.
- (void)testChromeURLInvalid {
  // Navigate to the native error page chrome://invalidchromeurl.
  GURL kChromeInvalidURL = WebUIPageUrlWithHost("invalidchromeurl");
  [ChromeEarlGrey loadURL:kChromeInvalidURL];

  // Verify that the resulting page is an error page.
  [ChromeEarlGrey waitForWebStateVisibleURL:kChromeInvalidURL];
  std::string errorMessage = net::ErrorToShortString(net::ERR_INVALID_URL);
  [ChromeEarlGrey waitForWebStateContainingText:errorMessage];
}

// Tests that repeated back/forward navigation from web URL is allowed.
- (void)testBackForwardFromWebURL {
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");

  std::string chromeVersionWebText =
      l10n_util::GetStringUTF8(IDS_IOS_ABOUT_VERSION_COMPANY_NAME);
  const char kWebPageText[] = "pony";

  GURL chromeUIVersionGURL = GURL(kChromeUIVersionURL);
  [ChromeEarlGrey loadURL:chromeUIVersionGURL];
  [ChromeEarlGrey waitForWebStateVisibleURL:chromeUIVersionGURL];
  [ChromeEarlGrey waitForWebStateContainingText:chromeVersionWebText];

  GURL webURL = self.testServer->GetURL("/pony.html");
  [ChromeEarlGrey loadURL:webURL];
  [ChromeEarlGrey waitForWebStateContainingText:kWebPageText];

  [ChromeEarlGrey goBack];
  [ChromeEarlGrey waitForWebStateVisibleURL:chromeUIVersionGURL];
  [ChromeEarlGrey waitForWebStateContainingText:chromeVersionWebText];

  [ChromeEarlGrey goForward];
  [ChromeEarlGrey waitForWebStateContainingText:kWebPageText];

  [ChromeEarlGrey goBack];
  [ChromeEarlGrey waitForWebStateVisibleURL:chromeUIVersionGURL];
  [ChromeEarlGrey waitForWebStateContainingText:chromeVersionWebText];
}

- (void)testChromeFlagsOnNTP {
  // Start with NTP and load chrome://flags.
  [ChromeEarlGrey loadURL:GURL(kChromeUIFlagsURL)];

  [ChromeEarlGrey waitForWebStateVisibleURL:GURL(kChromeUIFlagsURL)];

  // Validates that some of the expected text on the page exists.
  [ChromeEarlGrey waitForWebStateContainingText:"Experiments"];
  NSString* selector =
      @"(function() {"
       "  var app = document.body.querySelector('flags-app');"
       "  var crTabs = app.shadowRoot.querySelector('cr-tabs');"
       "  return crTabs.tabNames.includes('Available');"
       "})()";
  NSString* description = @"'Available' tab exists.";
  ElementSelector* tabTextSelector =
      [ElementSelector selectorWithScript:selector
                      selectorDescription:description];
  [ChromeEarlGrey waitForWebStateContainingElement:tabTextSelector];

  // Validates that the experimental flags container is visible.
  NSString* flags_page_warning =
      l10n_util::GetNSString(IDS_FLAGS_UI_PAGE_WARNING);
  [ChromeEarlGrey waitForWebStateContainingText:base::SysNSStringToUTF8(
                                                    flags_page_warning)];
}

- (void)testChromeFlagsOnWebsite {
  // Starts with loading a website.
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");

  const char kWebPageText[] = "pony";
  GURL webURL = self.testServer->GetURL("/pony.html");
  [ChromeEarlGrey loadURL:webURL];
  [ChromeEarlGrey waitForWebStateContainingText:kWebPageText];

  // Then load chrome://flags in the same tab that has loaded a website.
  [ChromeEarlGrey loadURL:WebUIPageUrlWithHost(kChromeUIFlagsHost)];

  [ChromeEarlGrey waitForWebStateVisibleURL:GURL(kChromeUIFlagsURL)];

  // Validates that some of the expected text on the page exists.
  [ChromeEarlGrey waitForWebStateContainingText:"Experiments"];
  NSString* selector =
      @"(function() {"
       "  var app = document.body.querySelector('flags-app');"
       "  var crTabs = app.shadowRoot.querySelector('cr-tabs');"
       "  return crTabs.tabNames.includes('Available');"
       "})()";
  NSString* description = @"'Available' tab exists.";
  ElementSelector* tabTextSelector =
      [ElementSelector selectorWithScript:selector
                      selectorDescription:description];
  [ChromeEarlGrey waitForWebStateContainingElement:tabTextSelector];

  NSString* flags_page_warning =
      l10n_util::GetNSString(IDS_FLAGS_UI_PAGE_WARNING);
  [ChromeEarlGrey waitForWebStateContainingText:base::SysNSStringToUTF8(
                                                    flags_page_warning)];
}

// Tests that flags enabled in chrome://flags persist across relaunch and are
// converted to command-line switches visible on chrome://version.
- (void)testChromeFlagsPersistAcrossRelaunch {
  [ChromeEarlGrey loadURL:GURL(kChromeUIFlagsURL)];
  [ChromeEarlGrey waitForWebStateVisibleURL:GURL(kChromeUIFlagsURL)];
  [ChromeEarlGrey waitForWebStateContainingText:"Experiments"];

  // Enable a flag via WebUI message.
  [ChromeEarlGrey
      evaluateJavaScriptForSideEffect:@"chrome.send('enableExperimentalFeature'"
                                      @", ['use-sync-sandbox', 'true']);"];

  // Relaunch the app cleanly to preserve local state preferences.
  AppLaunchConfiguration config;
  config.relaunch_policy = ForceRelaunchByCleanShutdown;
  [[AppLaunchManager sharedManager] ensureAppLaunchedWithConfiguration:config];

  // Verify that the flag was converted to command line switches on
  // chrome://version.
  [ChromeEarlGrey loadURL:GURL(kChromeUIVersionURL)];
  [ChromeEarlGrey waitForWebStateVisibleURL:GURL(kChromeUIVersionURL)];
  [ChromeEarlGrey waitForWebStateContainingText:"--flag-switches-begin"];
  [ChromeEarlGrey waitForWebStateContainingText:"--sync-url"];
  [ChromeEarlGrey waitForWebStateContainingText:"--flag-switches-end"];
}

- (void)testChromePasswordManagerInternalsSite {
  GURL URL = WebUIPageUrlWithHost(kChromeUIPasswordManagerInternalsHost);
  [ChromeEarlGrey loadURL:URL];

  [ChromeEarlGrey waitForWebStateVisibleURL:URL];

  // Validates that some of the expected text on the page exists.
  [ChromeEarlGrey waitForWebStateContainingText:"Variations"];
  [ChromeEarlGrey waitForWebStateContainingText:"Password Manager Internals"];
}

- (void)testChromeAutofillInternalsSite {
  GURL URL = WebUIPageUrlWithHost(kChromeUIAutofillInternalsHost);
  [ChromeEarlGrey loadURL:URL];

  // Autofill-Internals stores the log filter configuration in the URL's
  // fragment identifier (after the hash).
  [ChromeEarlGrey waitForWebStateVisibleURL:URL];

  // Validates that some of the expected text on the page exists.
  [ChromeEarlGrey waitForWebStateContainingText:"Variations"];
  [ChromeEarlGrey waitForWebStateContainingText:"Autofill Internals"];
}

// Test chrome://userdefaults-internals page.
- (void)testChromeUserdefaultsInternalSite {
  if (GetChannel() == version_info::Channel::STABLE) {
    // This page is not supported on STABLE build.
    return;
  }

  // Start with NTP and load chrome://userdefaults-internals.
  GURL URL = WebUIPageUrlWithHost(kChromeUIUserDefaultsInternalsHost);
  [ChromeEarlGrey loadURL:URL];

  // Autofill-Internals stores the log filter configuration in the URL's
  // fragment identifier (after the hash).
  [ChromeEarlGrey waitForWebStateVisibleURL:URL];

  // Validates that some of the expected text on the page exists.
  [ChromeEarlGrey waitForWebStateContainingText:"List of user defaults:"];
}

// Test chrome://userdefaults-internals page in incognito.
- (void)testChromeUserdefaultsInternalIncognitoSite {
  if (GetChannel() == version_info::Channel::STABLE) {
    // This page is not supported on STABLE build.
    return;
  }

  // Start with incognito NTP and load chrome://userdefaults-internals.
  GURL URL = WebUIPageUrlWithHost(kChromeUIUserDefaultsInternalsHost);
  [ChromeEarlGrey openNewIncognitoTab];
  [ChromeEarlGrey loadURL:URL];

  // Autofill-Internals stores the log filter configuration in the URL's
  // fragment identifier (after the hash).
  [ChromeEarlGrey waitForWebStateVisibleURL:URL];

  // Validates that some of the expected text on the page exists.
  [ChromeEarlGrey waitForWebStateContainingText:
                      "This page is not available in incognito mode."];
}

// Tests that cross-origin requests between different WebUI pages are blocked.
- (void)testWebUICrossOriginAccess {
  // WebUI page must already exist before any request to it will succeed.
  [ChromeEarlGrey loadURL:GURL(kChromeUIChromeURLsURL)];
  [ChromeEarlGrey waitForWebStateVisibleURL:GURL(kChromeUIChromeURLsURL)];

  [ChromeEarlGrey openNewTab];
  [ChromeEarlGrey loadURL:GURL(kChromeUIVersionURL)];
  [ChromeEarlGrey waitForWebStateVisibleURL:GURL(kChromeUIVersionURL)];

  NSString* fetchChromeUrlsScript =
      @"(function() {"
       "  var xhr = new XMLHttpRequest();"
       "  xhr.open('GET', 'chrome://chrome-urls/', false);"
       "  try {"
       "    xhr.send(null);"
       "    return xhr.status == 200;"
       "  } catch (e) {"
       "    return false;"
       "  }"
       "})()";
  std::optional<bool> chromeUrlsResult =
      [ChromeEarlGrey evaluateJavaScript:fetchChromeUrlsScript].GetIfBool();
  GREYAssertTrue(chromeUrlsResult, @"Result type is not a boolean.");
  GREYAssertFalse(chromeUrlsResult.value(),
                  @"Should not be able to fetch chrome://chrome-urls/ from "
                  @"chrome://version");
}

// Tests that chrome://metrics-internals requires internal debug pages to be
// enabled, is unlinked on chrome://chrome-urls, and is empty in incognito mode.
- (void)testChromeMetricsInternalsRestrictions {
  const GURL metricsInternalsURL =
      WebUIPageUrlWithHost(kChromeUIMetricsInternalsHost);
  const GURL chromeURLsURL = WebUIPageUrlWithHost(kChromeUIChromeURLsHost);

  // Verify chrome://metrics-internals shows the disabled page when internal
  // debug pages are disabled.
  [ChromeEarlGrey setBoolValue:NO
             forLocalStatePref:chrome_urls::kInternalOnlyUisEnabled];
  [ChromeEarlGrey loadURL:metricsInternalsURL];
  [ChromeEarlGrey waitForWebStateVisibleURL:metricsInternalsURL];
  [ChromeEarlGrey
      waitForWebStateContainingText:
          l10n_util::GetStringUTF8(IDS_INTERNAL_DEBUG_PAGES_DISABLED_HEADING)];

  // Enable internal debug pages and verify chrome://metrics-internals loads
  // and is linked on chrome://chrome-urls in a regular tab.
  [ChromeEarlGrey setBoolValue:YES
             forLocalStatePref:chrome_urls::kInternalOnlyUisEnabled];
  [ChromeEarlGrey loadURL:chromeURLsURL];
  [ChromeEarlGrey waitForWebStateContainingText:"chrome://metrics-internals"];
  NSString* hasMetricsInternalsLinkScript =
      @"Boolean(document.body.querySelector('chrome-urls-app')"
       ".shadowRoot.querySelector('a[href=\"chrome://metrics-internals\"]'))";
  [ChromeEarlGrey waitForJavaScriptCondition:hasMetricsInternalsLinkScript];

  [ChromeEarlGrey loadURL:metricsInternalsURL];
  [ChromeEarlGrey waitForWebStateVisibleURL:metricsInternalsURL];
  [ChromeEarlGrey waitForWebStateContainingText:"UMA Summary"];

  // Verify chrome://metrics-internals is unlinked on chrome://chrome-urls and
  // empty in an incognito tab even when internal debug pages are enabled.
  [ChromeEarlGrey openNewIncognitoTab];
  [ChromeEarlGrey loadURL:chromeURLsURL];
  [ChromeEarlGrey waitForWebStateContainingText:"chrome://metrics-internals"];
  base::Value hasIncognitoLink =
      [ChromeEarlGrey evaluateJavaScript:hasMetricsInternalsLinkScript];
  GREYAssertTrue(hasIncognitoLink.is_bool(), @"Expected boolean result.");
  GREYAssertFalse(
      hasIncognitoLink.GetBool(),
      @"chrome://metrics-internals should not be linked in incognito");

  [ChromeEarlGrey loadURL:metricsInternalsURL];
  [ChromeEarlGrey waitForWebStateVisibleURL:metricsInternalsURL];
  base::Value bodyText = [ChromeEarlGrey
      evaluateJavaScript:@"document.body ? document.body.innerText : ''"];
  GREYAssertTrue(bodyText.is_string(), @"Expected string result.");
  GREYAssertEqualObjects(
      @"", base::SysUTF8ToNSString(bodyText.GetString()),
      @"chrome://metrics-internals should render empty in incognito");
}

@end
