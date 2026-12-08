// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "base/functional/bind.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "ios/testing/embedded_test_server_handlers.h"
#import "ios/testing/test_tag_registry.h"
#import "ios/web/common/features.h"
#import "net/test/embedded_test_server/default_handlers.h"
#import "net/test/embedded_test_server/http_request.h"
#import "net/test/embedded_test_server/http_response.h"
#import "net/test/embedded_test_server/request_handler_util.h"
#import "ui/base/l10n/l10n_util.h"

@interface SSLTestCase : ChromeTestCase {
  std::unique_ptr<net::test_server::EmbeddedTestServer> _HTTPSServer;
}

@end

@implementation SSLTestCase

- (AppLaunchConfiguration)appConfigurationForTestCase {
  AppLaunchConfiguration config;
  config.relaunch_policy = NoForceRelaunchAndResetState;
  return config;
}

- (void)setUp {
  [super setUp];
  _HTTPSServer = std::make_unique<net::test_server::EmbeddedTestServer>(
      net::test_server::EmbeddedTestServer::TYPE_HTTPS);
  RegisterDefaultHandlers(_HTTPSServer.get());

  GREYAssertTrue(_HTTPSServer->Start(), @"Test server failed to start.");

  const GURL pageURL = _HTTPSServer->GetURL("/echo");
  [ChromeEarlGrey loadURL:pageURL];

  [ChromeEarlGrey waitForWebStateContainingText:l10n_util::GetStringUTF8(
                                                    IDS_SSL_V2_HEADING)];
}

// Tests loading a bad ssl page and tapping "proceed".
- (void)testProceedToBadSSL {
  // Tap on the "Proceed" link and verify that we go to the unsafe page.
  [ChromeEarlGrey tapWebStateElementWithID:@"details-button"];
  [ChromeEarlGrey tapWebStateElementWithID:@"proceed-link"];
  [ChromeEarlGrey waitForWebStateContainingText:"Echo"];
}

// Tests reloading a bad SSL interstitial (which commits via
// `loadHTMLString:baseURL:` without `dontLoad`) and proceeding without a UIKit
// touch, matching VoiceOver and keyboard activations where
// `is_user_interacting()` is false.
- (void)testReloadBadSSLAndProceedWithoutTouch {
  // Clear the initial interstitial DOM so the subsequent text wait confirms
  // the reloaded error page committed and injected its HTML.
  [ChromeEarlGrey
      evaluateJavaScriptForSideEffect:@"document.body.textContent = '';"];
  [ChromeEarlGrey reload];
  [ChromeEarlGrey waitForWebStateContainingText:l10n_util::GetStringUTF8(
                                                    IDS_SSL_V2_HEADING)];

  // Trigger "Details" and "Proceed" via JavaScript without touching the
  // WebView.
  [ChromeEarlGrey evaluateJavaScriptForSideEffect:
                      @"document.getElementById('details-button').click();"
                       "document.getElementById('proceed-link').click();"];
  [ChromeEarlGrey waitForWebStateContainingText:"Echo"];
}

// Tests loading a bad ssl page and tapping "Back to safety". The bad ssl page
// is loaded from the NTP to prevent https://crbug.com/1067250 from regressing.
TAG_SMOKE_TEST(SSLTestCase, testBackToSafetyFromBadSSL);
- (void)testBackToSafetyFromBadSSL {
  // Tap on the "Back to safety" link and verify that we go to the NTP.
  [ChromeEarlGrey tapWebStateElementWithID:@"primary-button"];
  [[EarlGrey selectElementWithMatcher:chrome_test_util::FakeOmnibox()]
      assertWithMatcher:grey_sufficientlyVisible()];
}

// Tests loading a BadSSL URL then a good URL then pressing back to navigates
// back to the BadSSL URL is showing the warning.
- (void)testNavigateBackToBadSSL {
  // Load a server without SSL issues.
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");

  const GURL pageURL = self.testServer->GetURL("/echo");
  [ChromeEarlGrey loadURL:pageURL];

  [ChromeEarlGrey waitForWebStateContainingText:"Echo"];

  // Navigate back to the bad SSL page.
  [ChromeEarlGrey goBack];
  [ChromeEarlGrey waitForWebStateContainingText:l10n_util::GetStringUTF8(
                                                    IDS_SSL_V2_HEADING)];
}

// Test loading a page with a bad SSL certificate during session restore, to
// avoid regressing https://crbug.com/1050808.
- (void)testBadSSLInSessionRestore {
  [self triggerRestoreByRestartingApplication];
  [ChromeEarlGrey waitForWebStateContainingText:l10n_util::GetStringUTF8(
                                                    IDS_SSL_V2_HEADING)];
}

@end
