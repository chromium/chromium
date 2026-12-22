// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <memory>
#import <string>

#import "base/functional/bind.h"
#import "base/test/ios/wait_util.h"
#import "ios/chrome/browser/download/model/download_mimetype_util.h"
#import "ios/chrome/browser/download/model/download_test_util.h"
#import "ios/chrome/browser/download/ui/download_manager_constants.h"
#import "ios/chrome/browser/metrics/model/metrics_app_interface.h"
#import "ios/chrome/browser/shared/model/utils/mime_type_util.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey_ui.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "net/test/embedded_test_server/http_request.h"
#import "net/test/embedded_test_server/http_response.h"

using base::test::ios::kWaitForDownloadTimeout;
using base::test::ios::WaitUntilConditionOrTimeout;

namespace {

// Histogram recorded when a download task is created.
NSString* const kDownloadMimeTypeHistogram = @"Download.IOSDownloadMimeType";

// vCard landing page and download request handler.
std::unique_ptr<net::test_server::HttpResponse> GetResponse(
    const net::test_server::HttpRequest& request) {
  auto result = std::make_unique<net::test_server::BasicHttpResponse>();
  result->set_code(net::HTTP_OK);
  const std::string path = request.GetURL().GetPath();

  if (path == "/") {
    result->set_content_type("text/html");
    result->set_content(
        "<a id='vcard' href='/vcard.vcf'>vCard</a><br>"
        "<button id='trigger-iframe-vcard' onclick=\""
        "const f = document.createElement('iframe');"
        "f.src = '/vcard.vcf';"
        "document.body.appendChild(f);\">"
        "Trigger Iframe vCard</button><br>"
        "<button id='open-popup' onclick=\"window.open('/popup')\">"
        "Open Popup</button>");
    return result;
  }

  if (path == "/popup") {
    result->set_content_type("text/html");
    result->set_content("<button id='trigger-opener-vcard' "
                        "onclick=\"window.opener.location.href='/vcard.vcf'\">"
                        "Trigger Opener vCard</button>");
    return result;
  }

  if (path == "/vcard.vcf") {
    result->set_code(net::HTTP_OK);
    result->AddCustomHeader("Content-Type", kVcardMimeType);
    result->set_content(testing::GetTestFileContents(testing::kVcardFilePath));
    return result;
  }

  return nullptr;
}

// Waits until `count` vCard downloads have been recorded in
// `Download.IOSDownloadMimeType`.
void WaitForVcardDownloadCount(int count) {
  GREYAssert(
      WaitUntilConditionOrTimeout(
          kWaitForDownloadTimeout,
          ^{
            return
                [MetricsAppInterface
                    expectUniqueSampleWithCount:count
                                      forBucket:static_cast<int>(
                                                    DownloadMimeTypeResult::
                                                        VirtualContactFile)
                                   forHistogram:kDownloadMimeTypeHistogram] ==
                nil;
          }),
      @"Expected %d vCard download(s) to be created.", count);
}

// Waits for the contact view Done button to be visible.
void WaitForVcardDoneButton() {
  ConditionBlock condition = ^{
    NSError* error = nil;
    [[EarlGrey
        selectElementWithMatcher:chrome_test_util::NavigationBarDoneButton()]
        assertWithMatcher:grey_sufficientlyVisible()
                    error:&error];
    return (BOOL)(error == nil);
  };
  GREYAssert(WaitUntilConditionOrTimeout(kWaitForDownloadTimeout, condition),
             @"vCard Done button was not visible.");
}

}  // namespace

// Tests downloading and presenting vCard files.
@interface VcardEGTest : ChromeTestCase
@end

@implementation VcardEGTest

- (void)setUp {
  [super setUp];

  GREYAssertNil([MetricsAppInterface setupHistogramTester],
                @"Cannot setup histogram tester.");
  self.testServer->RegisterRequestHandler(base::BindRepeating(&GetResponse));
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
}

- (void)tearDownHelper {
  GREYAssertNil([MetricsAppInterface releaseHistogramTester],
                @"Cannot reset histogram tester.");
  [super tearDownHelper];
}

// Tests that vCard contact view is shown for successfully downloaded vCard
// file.
- (void)testDownloadVcard {
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  [ChromeEarlGrey waitForWebStateContainingText:"vCard"];
  [ChromeEarlGrey tapWebStateElementWithID:@"vcard"];

  // Verify contact view Done button is presented.
  WaitForVcardDoneButton();
}

// Tests that vCard contact view is dismissed when web state navigation occurs.
- (void)testDismissVcardOnNavigation {
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  [ChromeEarlGrey waitForWebStateContainingText:"vCard"];
  [ChromeEarlGrey tapWebStateElementWithID:@"vcard"];

  // Verify contact view Done button is presented.
  WaitForVcardDoneButton();

  // Navigate away in the same tab.
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];

  // Verify contact view is dismissed.
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::NavigationBarDoneButton()]
      assertWithMatcher:grey_nil()];
}

// Tests that a vCard download triggered in a realized hidden tab (via
// `window.opener.location`) is dropped and not replayed when the user returns
// to that tab.
- (void)testHiddenTabVcardDownloadIsDropped {
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  [ChromeEarlGrey waitForWebStateContainingText:"Open Popup"];

  // Open a popup tab so the opener tab remains realized while hidden.
  [ChromeEarlGrey tapWebStateElementWithID:@"open-popup"];
  [ChromeEarlGrey waitForMainTabCount:2];
  [ChromeEarlGrey waitForWebStateContainingText:"Trigger Opener vCard"];

  // Navigate the hidden opener tab to a vCard download and wait until
  // `BrowserDownloadService::OnDownloadCreated` has processed it on the main
  // thread (which synchronously routes to `VcardTabHelper::Download` while the
  // opener tab is still hidden).
  [ChromeEarlGrey tapWebStateElementWithID:@"trigger-opener-vcard"];
  WaitForVcardDownloadCount(1);

  // Verify that the vCard UI is not shown on the foreground popup tab.
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::NavigationBarDoneButton()]
      assertWithMatcher:grey_nil()];

  // Switch back to the opener tab and verify the dropped vCard UI is not
  // replayed when the tab becomes visible.
  [ChromeEarlGrey selectTabAtIndex:0U];
  [ChromeEarlGrey waitForWebStateContainingText:"Open Popup"];
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::NavigationBarDoneButton()]
      assertWithMatcher:grey_nil()];
}

// Tests that an overlapping vCard download triggered while the vCard sheet is
// already presented is ignored without orphaning the open sheet from
// navigation-triggered dismissal.
- (void)testIgnoresOverlappingVcardAndDismissesOnNavigation {
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  [ChromeEarlGrey waitForWebStateContainingText:"vCard"];
  [ChromeEarlGrey tapWebStateElementWithID:@"vcard"];
  WaitForVcardDoneButton();
  WaitForVcardDownloadCount(1);

  // Trigger a second vCard download via an iframe (avoiding main-frame
  // navigation dismissal) while the contact sheet is still open.
  [ChromeEarlGrey tapWebStateElementWithID:@"trigger-iframe-vcard"];
  WaitForVcardDownloadCount(2);
  [ChromeEarlGreyUI waitForAppToIdle];
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::NavigationBarDoneButton()]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Navigating away must still dismiss the original sheet.
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:
                      chrome_test_util::NavigationBarDoneButton()];
}

// Tests that swiping down to dismiss the vCard sheet clears presentation state
// so a subsequent vCard download presents normally.
- (void)testSwipeToDismissAllowsSubsequentVcard {
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  [ChromeEarlGrey waitForWebStateContainingText:"vCard"];
  [ChromeEarlGrey tapWebStateElementWithID:@"vcard"];
  WaitForVcardDoneButton();

  // Swipe down from the top of the presented sheet to trigger interactive
  // dismissal. The sheet is used instead of its navigation bar because UIKit's
  // floating vertical bar (iPhone Duo folded layout, 27.1+ SDK) collapses the
  // navigation bar and moves the Done button out of it.
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          kVcardSheetAccessibilityIdentifier)]
      performAction:grey_swipeFastInDirectionWithStartPoint(kGREYDirectionDown,
                                                            0.5, 0.05)];
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:
                      chrome_test_util::NavigationBarDoneButton()];
  [ChromeEarlGreyUI waitForAppToIdle];

  // Triggering another vCard download must present the sheet again.
  [ChromeEarlGrey tapWebStateElementWithID:@"vcard"];
  WaitForVcardDoneButton();
}

@end
