// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <algorithm>
#import <cmath>
#import <optional>

#import "base/apple/foundation_util.h"
#import "base/functional/bind.h"
#import "base/ios/ios_util.h"
#import "base/strings/stringprintf.h"
#import "base/strings/sys_string_conversions.h"
#import "base/strings/utf_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "components/omnibox/browser/omnibox_pref_names.h"
#import "components/translate/core/browser/translate_pref_names.h"
#import "ios/chrome/browser/fullscreen/public/fullscreen_metrics.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/test/fullscreen_app_interface.h"
#import "ios/chrome/browser/infobars/ui_bundled/banners/infobar_banner_constants.h"
#import "ios/chrome/browser/infobars/ui_bundled/infobar_earl_grey_ui_test_util.h"
#import "ios/chrome/browser/infobars/ui_bundled/infobar_manager_app_interface.h"
#import "ios/chrome/browser/metrics/model/metrics_app_interface.h"
#import "ios/chrome/browser/popup_menu/public/popup_menu_constants.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/earl_grey/chrome_actions.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey_ui.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/chrome/test/earl_grey/scoped_block_popups_pref.h"
#import "ios/chrome/test/scoped_eg_synchronization_disabler.h"
#import "ios/testing/earl_grey/app_launch_manager.h"
#import "ios/testing/earl_grey/disabled_test_macros.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "ios/web/common/features.h"
#import "ios/web/public/test/element_selector.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "net/test/embedded_test_server/http_response.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"

using base::test::ios::kWaitForJSCompletionTimeout;
using base::test::ios::kWaitForPageLoadTimeout;
using base::test::ios::WaitUntilConditionOrTimeout;

using chrome_test_util::WebStateScrollViewMatcher;

namespace {

// The page height of test pages. This must be big enough to triger fullscreen.
const int kPageHeightEM = 400;

// Tolerance for width increase check.
const CGFloat kViewportFitCoverTolerance = 5.0;

// Rounding tolerance (in points) when comparing `window.visualViewport` bounds
// against the secondary toolbar frame in window coordinates.
constexpr CGFloat kVisualViewportToolbarTolerance = 2.0;

// Rounding tolerance (in points) for `@3x` subpixel alignment checks.
constexpr CGFloat kSubpixelRoundingTolerance = 1.0;

// Identifier for Find in Page Done button in iOS's system Find Navigator.
constexpr char kFindInPageDoneButtonID[] = "find.doneButton";

// Scroll distance (in points of `UIScrollView.contentOffset` change) for a
// partial scroll that stops before fully collapsing/expanding the toolbars.
// Must exceed the 10pt `kFullscreenScrollThreshold` /
// `kFullscreenSnapThreshold` while remaining strictly below the 30pt minimum
// collapsible toolbar height delta.
constexpr CGFloat kHalfwayScrollDragAmount = 18.0;

// Scroll distance (in points of `UIScrollView.contentOffset` change) used to
// scroll further into the document before testing the downward partial-scroll
// exit, avoiding the top boundary.
constexpr CGFloat kPreExitScrollDragAmount = 60.0;

// Scroll distance (in points) used before scrollbar scrubbing so
// `contentOffset.y` starts strictly past the top boundary even on iPad with
// larger top insets.
constexpr CGFloat kScrollbarPreScrubScrollAmount = 200.0;

// Minimum vertical `contentOffset.y` delta (in points) required to confirm a
// scrollbar scrub moved the page.
constexpr CGFloat kMinScrollbarScrubOffsetDelta = 500.0;

// Returns the expected initial `contentOffset.y` to make room for the toolbar.
// Starting from iOS 26, `CRWWebViewContentView` uses
// `WebViewResizingType::kContentInset`, so the content offset starts at the
// negative top viewport inset. Below iOS 26, it uses `kFrame` and places the
// web view frame below the toolbar, so the content offset starts at 0.
CGFloat ExpectedInitialYOffset() {
  if (@available(iOS 26, *)) {
    CGFloat expected_y_offset =
        -[FullscreenAppInterface currentViewportInsets].top;
    // On iPhone Duo folded, there is no top safe area inset and the vertical
    // sidebar hosts the toolbar buttons, so with the bottom omnibox, the top
    // toolbar is empty and the top viewport inset is zero.
    bool has_empty_top_toolbar =
        [ChromeEarlGrey isDuoFoldedLayout] &&
        [ChromeEarlGrey
            localStateBooleanPref:omnibox::kIsOmniboxInBottomPosition];
    if (has_empty_top_toolbar) {
      GREYAssert(expected_y_offset == 0, @"Top viewport inset should be zero");
    } else {
      GREYAssert(expected_y_offset < 0,
                 @"Top viewport inset should be non-zero");
    }
    return expected_y_offset;
  }
  return 0;
}

// Hides the toolbar by scrolling down.
void HideToolbarUsingUI() {
  [[EarlGrey selectElementWithMatcher:WebStateScrollViewMatcher()]
      performAction:grey_swipeSlowInDirectionWithStartPoint(kGREYDirectionUp,
                                                            0.5, 0.75)];
}

// A PDF itself can take a little longer to appear even after the page is
// loaded. Instead, do an additional wait for the internal PDF class to appear
// in the view hierarchy.
void WaitforPDFExtensionView() {
  if (@available(iOS 26, *)) {
    [ChromeEarlGrey waitForPageToFinishLoading];
    return;
  }
  ConditionBlock condition = ^{
    NSError* error = nil;
    [[EarlGrey selectElementWithMatcher:grey_kindOfClass(NSClassFromString(
                                            @"PDFExtensionTopView"))]
        assertWithMatcher:grey_notNil()
                    error:&error];
    return error == nil;
  };

  NSString* errorMessage = @"PDFExtensionTopView was not visible";
  GREYAssert(WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, condition),
             errorMessage);
}

// Helper function to create HTML responses.
std::unique_ptr<net::test_server::HttpResponse> CreateHttpResponse(
    const std::string& content) {
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(net::HTTP_OK);
  response->set_content_type("text/html");
  response->set_content(content);
  return response;
}

int GetWidth(const base::Value& value) {
  if (value.is_double()) {
    return static_cast<int>(value.GetDouble());
  }
  return value.GetInt();
}

// Helper function to return the HTML string for the fixed bottom element test.
// Uses a viewport-relative height (`500vh`) so scrolling into fullscreen on any
// viewport size does not hit the bottom of the document and scroll into
// `adjustedContentInset.bottom` on iOS 18.5 (`WebViewResizingType::kFrame`).
std::string GetFixedBottomHtml() {
  return "<!DOCTYPE html>\n"
         "<html>\n"
         "<head>\n"
         "  <meta name='viewport' content='width=device-width, "
         "initial-scale=1.0'>\n"
         "  <style>\n"
         "    body { margin: 0; height: 500vh; }\n"
         "    #fixed { \n"
         "      position: fixed; \n"
         "      bottom: 0; \n"
         "      left: 0; \n"
         "      right: 0; \n"
         "      height: 50px; \n"
         "      background-color: red; \n"
         "    }\n"
         "  </style>\n"
         "</head>\n"
         "<body>\n"
         "  <div id='fixed'>Fixed</div>\n"
         "</body>\n"
         "</html>";
}

// Helper function to create 404 Not Found responses.
std::unique_ptr<net::test_server::HttpResponse> NotFoundResponse() {
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(net::HTTP_NOT_FOUND);
  return response;
}

}  // namespace

#pragma mark - Tests

// Fullscreens tests for Chrome.
// TODO(crbug.com/40849153): Remove the "ZZZ" when the bug is fixed.
@interface ZZZFullscreenTestCase : ChromeTestCase
@end

@interface ZZZFullscreenTestCase () {
  // A map of request URLs to HTML responses.
  std::map<std::string, std::string> _responses;
}
@end

@implementation ZZZFullscreenTestCase

- (AppLaunchConfiguration)appConfigurationForTestCase {
  AppLaunchConfiguration config;
  config.features_disabled.push_back(web::features::kSmoothScrollingDefault);
  config.features_enabled.push_back(kHideToolbar);
  return config;
}

- (void)setUp {
  [super setUp];

  // Disable translate to avoid the info bar that block the top toolbar.
  [ChromeEarlGrey setBoolValue:NO
                   forUserPref:translate::prefs::kOfferTranslateEnabled];

  [ChromeEarlGrey setBoolValue:NO
             forLocalStatePref:omnibox::kIsOmniboxInBottomPosition];

  if ([ChromeEarlGrey mainTabCount] == 0) {
    [ChromeEarlGrey openNewTab];
  } else {
    [ChromeEarlGrey selectTabAtIndex:0];
  }

  auto* responses = &_responses;
  self.testServer->RegisterRequestHandler(base::BindRepeating(
      [](std::map<std::string, std::string>* responses,
         const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.relative_url == "/two_pages.pdf" ||
            request.relative_url == "/single_page_wide.pdf") {
          return nullptr;
        }
        auto it = responses->find(request.relative_url);
        if (it != responses->end()) {
          return CreateHttpResponse(it->second);
        }
        return NotFoundResponse();
      },
      responses));

  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
}

- (void)tearDownHelper {
  // Reactivate translation.
  [ChromeEarlGrey setBoolValue:YES
                   forUserPref:translate::prefs::kOfferTranslateEnabled];
  [super tearDownHelper];
}

// Verifies that the content offset of the web view is set up at the correct
// initial value when initially displaying a PDF.
- (void)testLongPDFInitialState {
  GURL URL = self.testServer->GetURL("/two_pages.pdf");
  [ChromeEarlGrey loadURL:URL];
  WaitforPDFExtensionView();
  [ChromeEarlGreyUI waitForToolbarVisible:YES];

  [[EarlGrey selectElementWithMatcher:WebStateScrollViewMatcher()]
      assertWithMatcher:grey_scrollViewContentOffset(
                            CGPointMake(0, ExpectedInitialYOffset()))];
}

// Verifies that the toolbar is not hidden when scrolling a short pdf, as the
// entire document is visible without hiding the toolbar.
- (void)testSmallWidePDFScroll {
  GURL URL = self.testServer->GetURL("/single_page_wide.pdf");
  [ChromeEarlGrey loadURL:URL];
  WaitforPDFExtensionView();

  // Test that the toolbar is still visible after a user swipes down.
  // Use a slow swipe here because in this combination of conditions (one
  // page PDF, overscroll actions enabled, fast swipe), the
  // `UIScrollViewDelegate scrollViewDidEndDecelerating:` is not called leading
  // to an EarlGrey infinite wait.
  [[EarlGrey selectElementWithMatcher:WebStateScrollViewMatcher()]
      performAction:grey_swipeSlowInDirection(kGREYDirectionDown)];
  [ChromeEarlGreyUI waitForToolbarVisible:YES];
}

// Verifies that the toolbar properly appears/disappears when scrolling up/down
// on a PDF that is long in length and wide in width.
- (void)testLongPDFScroll {
  GURL URL = self.testServer->GetURL("/two_pages.pdf");
  [ChromeEarlGrey loadURL:URL];
  WaitforPDFExtensionView();
  [ChromeEarlGreyUI waitForToolbarVisible:YES];
  // On iOS 26+, `WaitforPDFExtensionView()` only waits for page load, which can
  // finish before WebKit lays out the PDF's `contentSize`.
  GREYAssertTrue(
      WaitUntilConditionOrTimeout(
          kWaitForPageLoadTimeout,
          ^bool {
            return [FullscreenAppInterface isWebViewVerticallyScrollable];
          }),
      @"PDF content height was not initialized.");

  // Test that the toolbar is hidden after a user swipes up.
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:grey_swipeFastInDirection(kGREYDirectionUp)];
  [ChromeEarlGreyUI waitForToolbarVisible:NO];

  // Test that the toolbar is visible after a user swipes down.
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:grey_swipeFastInDirection(kGREYDirectionDown)];
  [ChromeEarlGreyUI waitForToolbarVisible:YES];

  // Test that the toolbar is hidden after a user swipes up.
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:grey_swipeFastInDirection(kGREYDirectionUp)];
  [ChromeEarlGreyUI waitForToolbarVisible:NO];
}

// Tests that link clicks from a chrome:// to chrome:// link result in the
// header being shown even if was not previously shown.
- (void)testChromeToChromeURLKeepsHeaderOnScreen {
  const GURL kChromeAboutURL("chrome://chrome-urls");
  [ChromeEarlGrey loadURL:kChromeAboutURL];
  [ChromeEarlGrey waitForWebStateContainingText:"chrome://version"];

  // Hide the toolbar. The page is not long enough to dismiss the toolbar using
  // the UI so we have to zoom in.
  NSString* script = @"(function(){"
                      "var metas = document.getElementsByTagName('meta');"
                      "for (var i=0; i<metas.length; i++) {"
                      "  if (metas[i].getAttribute('name') == 'viewport') {"
                      "    metas[i].setAttribute('content', 'width=10');"
                      "    return;"
                      "  }"
                      "}"
                      "document.body.innerHTML += \"<meta name='viewport' "
                      "content='width=10'>\""
                      "})()";
  [ChromeEarlGrey evaluateJavaScriptForSideEffect:script];

  // Scroll up to be sure the toolbar can be dismissed by scrolling down.
  [[EarlGrey selectElementWithMatcher:WebStateScrollViewMatcher()]
      performAction:grey_swipeFastInDirection(kGREYDirectionDown)];

  // Scroll to hide the UI.
  HideToolbarUsingUI();
  [ChromeEarlGreyUI waitForToolbarVisible:NO];

  // Test that the toolbar is visible when moving from one chrome:// link to
  // another chrome:// link. The script below queries for the
  // "chrome://version" link on the chrome://chrome-urls page, and clicks on
  // it. The link is in the shadow DOM of the chrome-urls-app custom element
  // that contains the page's UI.
  NSString* clickLinkScript =
      @"document.body.querySelector('chrome-urls-app')"
       ".shadowRoot.querySelector('a[href=\"chrome://version\"]').click()";
  [ChromeEarlGrey evaluateJavaScriptForSideEffect:clickLinkScript];
  [ChromeEarlGreyUI waitForToolbarVisible:YES];
}

// Tests hiding and showing of the header with a user scroll on a long page.
- (void)testHideHeaderUserScrollLongPage {
  _responses["/tallpage"] =
      base::StringPrintf("<p style='height:%dem'>a</p><p>b</p>", kPageHeightEM);

  GREYAssertNil([MetricsAppInterface setupHistogramTester],
                @"Failed to set up histogram tester.");

  GURL URL = self.testServer->GetURL("/tallpage");
  [ChromeEarlGrey loadURL:URL withTimeout:kWaitForPageLoadTimeout];
  [ChromeEarlGreyUI waitForToolbarVisible:YES];
  [ChromeEarlGrey waitForPageToFinishLoading];

  // Navigating while toolbars are already expanded should not record a spurious
  // exit transition.
  NSError* initialExitError = [MetricsAppInterface
      expectTotalCount:0
          forHistogram:@"IOS.Fullscreen.TransitionTrigger.Exit"];
  GREYAssertNil(initialExitError, @"Histogram error: %@", initialExitError);

  // Simulate a user scroll down.
  HideToolbarUsingUI();
  [ChromeEarlGreyUI waitForToolbarVisible:NO];
  // Simulate a user scroll up.
  [[EarlGrey selectElementWithMatcher:WebStateScrollViewMatcher()]
      performAction:grey_swipeFastInDirection(kGREYDirectionDown)];
  [ChromeEarlGreyUI waitForToolbarVisible:YES];

  // User scrolling logs kUserControlled.
  NSError* enterError = [MetricsAppInterface
       expectCount:1
         forBucket:static_cast<int>(
                       FullscreenModeTransitionTrigger::kUserControlled)
      forHistogram:@"IOS.Fullscreen.TransitionTrigger.Enter"];
  GREYAssertNil(enterError, @"Histogram error: %@", enterError);

  NSError* exitError = [MetricsAppInterface
       expectCount:1
         forBucket:static_cast<int>(
                       FullscreenModeTransitionTrigger::kUserControlled)
      forHistogram:@"IOS.Fullscreen.TransitionTrigger.Exit"];
  GREYAssertNil(exitError, @"Histogram error: %@", exitError);

  GREYAssertNil([MetricsAppInterface releaseHistogramTester],
                @"Failed to release histogram tester.");
}

// Tests that fullscreen timing histograms are logged as expected.
- (void)testFullscreenTimingHistograms {
  GREYAssertNil([MetricsAppInterface setupHistogramTester],
                @"Failed to set up histogram tester.");

  _responses["/tallpage"] = base::StringPrintf(
      "<p style='height:%dem'>a</p><p id='bottom'>b</p>", kPageHeightEM);

  GURL URL = self.testServer->GetURL("/tallpage");
  // Use the longer page-load timeout for web state appearance. The default 4s
  // is not always enough on a cold-started app on a loaded bot.
  [ChromeEarlGrey loadURL:URL withTimeout:kWaitForPageLoadTimeout];
  [ChromeEarlGreyUI waitForToolbarVisible:YES];
  [ChromeEarlGrey waitForPageToFinishLoading];

  // 1. Enter fullscreen by scrolling down.
  HideToolbarUsingUI();
  [ChromeEarlGreyUI waitForToolbarVisible:NO];

  // Verify IOS.Fullscreen.TimeNotInFullscreen is recorded.
  NSError* notInFullscreenError =
      [MetricsAppInterface expectTotalCount:1
                               forHistogram:@(kTimeNotInFullscreenHistogram)];
  GREYAssertNil(notInFullscreenError, @"Histogram error: %@",
                notInFullscreenError);

  // 2. Exit fullscreen by scrolling up.
  [[EarlGrey selectElementWithMatcher:WebStateScrollViewMatcher()]
      performAction:grey_swipeFastInDirection(kGREYDirectionDown)];
  [ChromeEarlGreyUI waitForToolbarVisible:YES];

  // Verify IOS.Fullscreen.TimeInFullscreen is recorded.
  NSError* inFullscreenError =
      [MetricsAppInterface expectTotalCount:1
                               forHistogram:@(kTimeInFullscreenHistogram)];
  GREYAssertNil(inFullscreenError, @"Histogram error: %@", inFullscreenError);

  // 3. Scroll to the bottom of the page. The number of swipes needed depends on
  // the viewport size, so keep swiping until the bottom is reached.
  bool scrolledToBottom = WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForActionTimeout, ^bool {
        if ([FullscreenAppInterface isScrolledToBottom]) {
          return true;
        }
        [[EarlGrey selectElementWithMatcher:WebStateScrollViewMatcher()]
            performAction:grey_swipeFastInDirection(kGREYDirectionUp)];
        return false;
      });
  GREYAssertTrue(scrolledToBottom,
                 @"Failed to scroll to the bottom of the page.");

  // Verify IOS.Fullscreen.TimeSpentScrollingToTheBottom is recorded.
  NSError* scrollToBottomError = [MetricsAppInterface
      expectTotalCount:1
          forHistogram:@(kFullscreenScrollToTheBottomTime)];
  GREYAssertNil(scrollToBottomError, @"Histogram error: %@",
                scrollToBottomError);

  GREYAssertNil([MetricsAppInterface releaseHistogramTester],
                @"Failed to release histogram tester.");
}

// Tests that swiping halfway and releasing logs kUserInitiatedFinishedByCode
// for both entering and exiting fullscreen.
- (void)testHalfwayScrollFinishedByCode {
  _responses["/tallpage"] =
      base::StringPrintf("<p style='height:%dem'>a</p><p>b</p>", kPageHeightEM);

  GURL URL = self.testServer->GetURL("/tallpage");
  [ChromeEarlGrey loadURL:URL withTimeout:kWaitForPageLoadTimeout];
  [ChromeEarlGreyUI waitForToolbarVisible:YES];
  [ChromeEarlGrey waitForPageToFinishLoading];

  // Wait for WebKit to commit the tall page's content size to the scroll view
  // before starting the partial drag.
  GREYAssertTrue(WaitUntilConditionOrTimeout(
                     kWaitForPageLoadTimeout,
                     ^bool {
                       return ![FullscreenAppInterface isScrolledToBottom];
                     }),
                 @"Page content height was not initialized.");

  GREYAssertNil([MetricsAppInterface setupHistogramTester],
                @"Failed to set up histogram tester.");

  // 1. Drag partially to trigger a code snap without momentum.
  [[EarlGrey selectElementWithMatcher:WebStateScrollViewMatcher()]
      performAction:
          [FullscreenAppInterface
              dragWithoutDecelerationInDirection:kGREYDirectionUp
                                          amount:kHalfwayScrollDragAmount]];

  // Wait for the animation to snap it closed.
  [ChromeEarlGreyUI waitForToolbarVisible:NO];

  // Enter has kUserInitiatedFinishedByCode because it was snapped by code.
  NSError* enterError = [MetricsAppInterface
       expectCount:1
         forBucket:static_cast<int>(FullscreenModeTransitionTrigger::
                                        kUserInitiatedFinishedByCode)
      forHistogram:@"IOS.Fullscreen.TransitionTrigger.Enter"];
  GREYAssertNil(enterError, @"Histogram error for Enter: %@", enterError);

  NSError* enterSnapProgressError = [MetricsAppInterface
      expectTotalCount:1
          forHistogram:@(kFullscreenSnapProgressEnterHistogram)];
  GREYAssertNil(enterSnapProgressError, @"Histogram error: %@",
                enterSnapProgressError);

  // Scroll down further into the document so that the subsequent downward drag
  // does not hit the top boundary of the page (y <= 0), which would immediately
  // expand toolbars via user scroll rather than animating via code.
  [[EarlGrey selectElementWithMatcher:WebStateScrollViewMatcher()]
      performAction:
          [FullscreenAppInterface
              dragWithoutDecelerationInDirection:kGREYDirectionUp
                                          amount:kPreExitScrollDragAmount]];

  // 2. Drag partially down to exit fullscreen without deceleration.
  [[EarlGrey selectElementWithMatcher:WebStateScrollViewMatcher()]
      performAction:
          [FullscreenAppInterface
              dragWithoutDecelerationInDirection:kGREYDirectionDown
                                          amount:kHalfwayScrollDragAmount]];

  // Wait for the animation to snap it open.
  [ChromeEarlGreyUI waitForToolbarVisible:YES];

  // Exit has kUserInitiatedFinishedByCode because it was snapped open by code.
  NSError* exitError = [MetricsAppInterface
       expectCount:1
         forBucket:static_cast<int>(FullscreenModeTransitionTrigger::
                                        kUserInitiatedFinishedByCode)
      forHistogram:@"IOS.Fullscreen.TransitionTrigger.Exit"];
  GREYAssertNil(exitError, @"Histogram error for Exit: %@", exitError);

  NSError* exitSnapProgressError = [MetricsAppInterface
      expectTotalCount:1
          forHistogram:@(kFullscreenSnapProgressExitHistogram)];
  GREYAssertNil(exitSnapProgressError, @"Histogram error: %@",
                exitSnapProgressError);

  GREYAssertNil([MetricsAppInterface releaseHistogramTester],
                @"Failed to release histogram tester.");
}

// Tests that scrolling to the bottom of the page twice triggers
// `kBottomReached` and keeps the bottom of the page above the expanded App Bar.
- (void)testExitFullscreenOnBottomReached {
  _responses["/tallpage"] =
      base::StringPrintf("<p style='height:%dem'>a</p><p>b</p>", kPageHeightEM);

  GURL URL = self.testServer->GetURL("/tallpage");
  [ChromeEarlGrey loadURL:URL withTimeout:kWaitForPageLoadTimeout];
  [ChromeEarlGreyUI waitForToolbarVisible:YES];
  [ChromeEarlGrey waitForPageToFinishLoading];

  // Wait for WebKit to commit the tall page's content size to the scroll view.
  // Before the content size is updated, `contentSize.height` can be 0, causing
  // `isScrolledToBottom` to spuriously return YES before any scroll occurs.
  GREYAssertTrue(WaitUntilConditionOrTimeout(
                     kWaitForPageLoadTimeout,
                     ^bool {
                       return ![FullscreenAppInterface isScrolledToBottom];
                     }),
                 @"Page content height was not initialized.");

  GREYAssertNil([MetricsAppInterface setupHistogramTester],
                @"Failed to set up histogram tester.");

  // Enter fullscreen first using a slow drag so the toolbar is collapsed
  // before fast-swiping to the bottom of the page.
  HideToolbarUsingUI();
  [ChromeEarlGreyUI waitForToolbarVisible:NO];

  // Scroll to the bottom of the page for the first time. Keep swiping up
  // until FullscreenModel reports the bottom is reached, waiting for the
  // toolbar to remain hidden after each swipe so UIScrollView deceleration
  // finishes before querying `isScrolledToBottom`.
  bool scrolledToBottom = WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForActionTimeout, ^bool {
        [[EarlGrey selectElementWithMatcher:WebStateScrollViewMatcher()]
            performAction:grey_swipeFastInDirection(kGREYDirectionUp)];
        [ChromeEarlGreyUI waitForToolbarVisible:NO];
        return [FullscreenAppInterface isScrolledToBottom];
      });
  GREYAssertTrue(scrolledToBottom,
                 @"Failed to scroll to the bottom of the page.");
  [ChromeEarlGreyUI waitForToolbarVisible:NO];

  // Perform a second swipe up against the bottom edge. Reaching the bottom
  // a second time while in fullscreen triggers kBottomReached, automatically
  // expanding the toolbar (Exit fullscreen).
  [[EarlGrey selectElementWithMatcher:WebStateScrollViewMatcher()]
      performAction:grey_swipeFastInDirection(kGREYDirectionUp)];
  [ChromeEarlGreyUI waitForToolbarVisible:YES];

  // Verify kBottomReached was recorded on Exit.
  NSError* exitError = [MetricsAppInterface
       expectCount:1
         forBucket:static_cast<int>(
                       FullscreenModeTransitionTrigger::kBottomReached)
      forHistogram:@"IOS.Fullscreen.TransitionTrigger.Exit"];
  GREYAssertNil(exitError, @"Histogram error: %@", exitError);

  GREYAssertNil([MetricsAppInterface releaseHistogramTester],
                @"Failed to release histogram tester.");

  GREYAssertTrue([FullscreenAppInterface isScrolledToBottom],
                 @"Bottom of page should remain above the expanded App Bar.");
}

// Tests that reloading of a page shows the header even if it was not shown
// previously.
- (void)testShowHeaderOnReload {
  _responses["/origin"] = base::StringPrintf(
      "<p style='height:%dem'>Tall page</p>"
      "<a onclick='window.location.reload();' id='link'>link</a>",
      kPageHeightEM);

  GURL URL = self.testServer->GetURL("/origin");
  [ChromeEarlGrey loadURL:URL withTimeout:kWaitForPageLoadTimeout];
  [ChromeEarlGrey waitForWebStateContainingText:"Tall page"];
  [ChromeEarlGrey waitForPageToFinishLoading];

  // Set up the histogram tester after initial page load so that only the
  // fullscreen exit transition triggered by the reload is observed.
  GREYAssertNil([MetricsAppInterface setupHistogramTester],
                @"Failed to set up histogram tester.");

  // Hide the toolbar.
  HideToolbarUsingUI();
  [ChromeEarlGreyUI waitForToolbarVisible:NO];
  [ChromeEarlGrey tapWebStateElementWithID:@"link"];
  // Main test is here: Make sure the header is still visible!
  [ChromeEarlGreyUI waitForToolbarVisible:YES];

  // Reloading the page forces exit fullscreen via navigation, logging
  // kPageReload.
  NSError* exitError = [MetricsAppInterface
       expectCount:1
         forBucket:static_cast<int>(
                       FullscreenModeTransitionTrigger::kPageReload)
      forHistogram:@(kExitFullscreenModeTransitionTriggerHistogram)];
  GREYAssertNil(exitError, @"Histogram error: %@", exitError);

  GREYAssertNil([MetricsAppInterface releaseHistogramTester],
                @"Failed to release histogram tester.");
}

// Tests that opening and closing Find in Page forces fullscreen and records
// kForcedByFindInPage on enter and exit.
- (void)testEnterForcedByFindInPage {
  _responses["/tallpage"] =
      base::StringPrintf("<p style='height:%dem'>a</p><p>b</p>", kPageHeightEM);

  const GURL URL = self.testServer->GetURL("/tallpage");
  // Use the longer page-load timeout for web state appearance. The default 4s
  // is not always enough on a cold-started app on a loaded bot.
  [ChromeEarlGrey loadURL:URL withTimeout:kWaitForPageLoadTimeout];
  [ChromeEarlGreyUI waitForToolbarVisible:YES];
  [ChromeEarlGrey waitForPageToFinishLoading];

  // Set up the histogram tester after initial page load so that only the
  // fullscreen transitions triggered by Find in Page are observed.
  GREYAssertNil([MetricsAppInterface setupHistogramTester],
                @"Failed to set up histogram tester.");

  // Open Find in Page from the tools menu using the same robust scroll action
  // as find_in_page_egtest.
  [ChromeEarlGrey waitForKeyboardToDisappear];
  [ChromeEarlGreyUI openToolsMenu];
  id<GREYMatcher> tableViewMatcher =
      grey_accessibilityID(kPopupMenuToolsMenuActionListId);
  [[[EarlGrey
      selectElementWithMatcher:grey_allOf(
                                   grey_accessibilityID(kToolsMenuFindInPageId),
                                   grey_sufficientlyVisible(), nil)]
         usingSearchAction:grey_scrollInDirection(kGREYDirectionDown, 250)
      onElementWithMatcher:tableViewMatcher] performAction:grey_tap()];

  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:grey_allOf(
                                              grey_accessibilityID(
                                                  @(kFindInPageDoneButtonID)),
                                              grey_sufficientlyVisible(), nil)
                                  timeout:kWaitForPageLoadTimeout];
  [ChromeEarlGreyUI waitForAppToIdle];

  // Entering Find in Page forces fullscreen, logging kForcedByFindInPage.
  NSError* enterError = [MetricsAppInterface
       expectCount:1
         forBucket:static_cast<int>(
                       FullscreenModeTransitionTrigger::kForcedByFindInPage)
      forHistogram:@"IOS.Fullscreen.TransitionTrigger.Enter"];
  GREYAssertNil(enterError, @"Histogram error: %@", enterError);

  // Close Find in Page with Done button to reset UI state for subsequent tests.
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(@(kFindInPageDoneButtonID))]
      performAction:grey_tap()];
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:grey_accessibilityID(
                                                 @(kFindInPageDoneButtonID))];
  [ChromeEarlGrey waitForKeyboardToDisappear];
  [ChromeEarlGreyUI waitForToolbarVisible:YES];

  // Closing Find in Page exits forced fullscreen, logging kForcedByFindInPage.
  NSError* exitError = [MetricsAppInterface
       expectCount:1
         forBucket:static_cast<int>(
                       FullscreenModeTransitionTrigger::kForcedByFindInPage)
      forHistogram:@"IOS.Fullscreen.TransitionTrigger.Exit"];
  GREYAssertNil(exitError, @"Histogram error: %@", exitError);

  GREYAssertNil([MetricsAppInterface releaseHistogramTester],
                @"Failed to release histogram tester.");
}

// Test to make sure the header is shown when a Tab opened by the current Tab is
// closed even if the toolbar was not present previously.
- (void)testShowHeaderWhenChildTabCloses {
  const GURL URL = self.testServer->GetURL("/origin");
  const GURL destinationURL = self.testServer->GetURL("/destination");
  // JavaScript to open a window using window.open.
  std::string javaScript =
      base::StringPrintf("window.open(\"%s\");", destinationURL.spec().c_str());

  // A long page with a link to execute JavaScript.
  _responses["/origin"] =
      base::StringPrintf("<p style='height:%dem'>whatever</p>"
                         "<a onclick='%s' id='link1'>link1</a>",
                         kPageHeightEM, javaScript.c_str());
  // A long page with some simple text and link to close itself using
  // window.close.
  javaScript = "window.close()";
  _responses["/destination"] =
      base::StringPrintf("<p style='height:%dem'>whatever</p><a onclick='%s' "
                         "id='link2'>link2</a>",
                         kPageHeightEM, javaScript.c_str());

  ScopedBlockPopupsPref prefSetter(CONTENT_SETTING_ALLOW);

  [ChromeEarlGrey loadURL:URL];
  [ChromeEarlGrey waitForWebStateContainingText:"link1"];
  [ChromeEarlGrey waitForMainTabCount:1];
  [ChromeEarlGrey waitForPageToFinishLoading];

  // Hide the toolbar.
  HideToolbarUsingUI();
  [ChromeEarlGreyUI waitForToolbarVisible:NO];

  // Open new window.
  [ChromeEarlGrey tapWebStateElementWithID:@"link1"];

  // Check that a new Tab was created.
  [ChromeEarlGrey waitForWebStateContainingText:"link2"];
  [ChromeEarlGrey waitForMainTabCount:2];

  [ChromeEarlGrey waitForWebStateVisibleURL:destinationURL];
  [ChromeEarlGrey waitForPageToFinishLoading];

  // Hide the toolbar.
  HideToolbarUsingUI();
  [ChromeEarlGreyUI waitForToolbarVisible:NO];

  GREYAssertNil([MetricsAppInterface setupHistogramTester],
                @"Failed to set up histogram tester.");
  [self addTeardownBlock:^{
    GREYAssertNil([MetricsAppInterface releaseHistogramTester],
                  @"Failed to release histogram tester.");
  }];

  // Close the tab by tapping link2.
  [ChromeEarlGrey tapWebStateElementWithID:@"link2"];

  [ChromeEarlGrey waitForWebStateContainingText:"link1"];

  // Make sure the toolbar is on the screen.
  [ChromeEarlGrey waitForMainTabCount:1];
  [ChromeEarlGreyUI waitForToolbarVisible:YES];

  NSError* exitError = [MetricsAppInterface
      expectUniqueSampleWithCount:1
                        forBucket:
                            static_cast<int>(
                                FullscreenModeTransitionTrigger::kTabSwitch)
                     forHistogram:
                         @(kExitFullscreenModeTransitionTriggerHistogram)];
  GREYAssertNil(exitError, @"Histogram error: %@", exitError);
}

// Tests that the header is shown when a regular page (non-native page) is
// loaded from a page where the header was not see before.
// Also tests that auto-hide works correctly on new page loads.
- (void)testShowHeaderOnRegularPageLoad {
  const std::string manyLines = base::StringPrintf(
      "<p style='height:%dem'>a</p><p>End of lines</p>", kPageHeightEM);

  _responses["/origin"] =
      manyLines + "<a href='/destination' id='link1'>link1</a>";
  _responses["/destination"] = manyLines + "<a href='javascript:void(0)' "
                                           "onclick='window.history.back()' "
                                           "id='link2'>link2</a>";

  GURL originURL = self.testServer->GetURL("/origin");
  [ChromeEarlGrey loadURL:originURL];

  [ChromeEarlGrey waitForWebStateContainingText:"link1"];
  [ChromeEarlGrey waitForPageToFinishLoading];
  GREYAssertNil([MetricsAppInterface setupHistogramTester],
                @"Failed to set up histogram tester.");
  [self addTeardownBlock:^{
    GREYAssertNil([MetricsAppInterface releaseHistogramTester],
                  @"Failed to release histogram tester.");
  }];
  // Dismiss the toolbar.
  HideToolbarUsingUI();
  [ChromeEarlGreyUI waitForToolbarVisible:NO];

  // Navigate to the other page.
  [ChromeEarlGrey tapWebStateElementWithID:@"link1"];
  [ChromeEarlGrey waitForWebStateContainingText:"link2"];
  [ChromeEarlGrey waitForPageToFinishLoading];

  // Make sure toolbar is shown since a new load has started.
  [ChromeEarlGreyUI waitForToolbarVisible:YES];
  NSError* exitError = [MetricsAppInterface
       expectCount:1
         forBucket:static_cast<int>(
                       FullscreenModeTransitionTrigger::kNavigation)
      forHistogram:@(kExitFullscreenModeTransitionTriggerHistogram)];
  GREYAssertNil(exitError, @"Histogram error: %@", exitError);

  // Dismiss the toolbar.
  HideToolbarUsingUI();
  [ChromeEarlGreyUI waitForToolbarVisible:NO];

  // Go back.
  [ChromeEarlGrey tapWebStateElementWithID:@"link2"];

  // Make sure the toolbar has loaded now that a new page has loaded.
  [ChromeEarlGreyUI waitForToolbarVisible:YES];
  exitError = [MetricsAppInterface
       expectCount:2
         forBucket:static_cast<int>(
                       FullscreenModeTransitionTrigger::kNavigation)
      forHistogram:@(kExitFullscreenModeTransitionTriggerHistogram)];
  GREYAssertNil(exitError, @"Histogram error: %@", exitError);
}

// Tests that the header is shown when a native page is loaded from a page where
// the header was not seen before.
- (void)testShowHeaderOnNativePageLoad {
  _responses["/origin"] = base::StringPrintf(
      "<p style='height:%dem'>a</p>"
      "<a onclick='window.history.back()' id='link'>link</a>",
      kPageHeightEM);

  GURL URL = self.testServer->GetURL("/origin");

  [ChromeEarlGrey loadURL:URL];
  [ChromeEarlGrey waitForWebStateContainingText:"link"];
  [ChromeEarlGrey waitForPageToFinishLoading];

  // Dismiss the toolbar.
  HideToolbarUsingUI();
  [ChromeEarlGreyUI waitForToolbarVisible:NO];

  // Go back to NTP, which is a native view.
  [ChromeEarlGrey tapWebStateElementWithID:@"link"];

  // Make sure the toolbar is visible now that a new page has loaded.
  [ChromeEarlGreyUI waitForToolbarVisible:YES];
}

// Tests that the header is shown when loading an error page in a native view
// even if fullscreen was enabled previously.
- (void)testShowHeaderOnErrorPage {
  GURL errorURL = self.testServer->GetURL("/mock/bad/");

  _responses["/origin"] =
      base::StringPrintf("<p style='height:%dem'>a</p>"
                         "<a href=\"%s\" id=\"link\">bad link</a>",
                         kPageHeightEM, errorURL.spec().c_str());

  GURL URL = self.testServer->GetURL("/origin");
  [ChromeEarlGrey loadURL:URL];
  HideToolbarUsingUI();
  [ChromeEarlGreyUI waitForToolbarVisible:NO];

  [ChromeEarlGrey tapWebStateElementWithID:@"link"];
  [ChromeEarlGrey
      waitForWebStateVisibleURL:self.testServer->GetURL("/mock/bad/")];
  [ChromeEarlGreyUI waitForToolbarVisible:YES];
}

// Tests collapsing of toolbar when a user scroll on a long page and rotate.
- (void)testCollapseToolbarOnScrollAndRotate {
  _responses["/tallpage"] =
      base::StringPrintf("<p style='height:%dem'>a</p><p>b</p>", kPageHeightEM);

  GURL URL = self.testServer->GetURL("/tallpage");

  [ChromeEarlGrey loadURL:URL];
  [ChromeEarlGreyUI waitForToolbarVisible:YES];
  [ChromeEarlGrey waitForPageToFinishLoading];

  // Scroll and check that toolbar is collapsed.
  HideToolbarUsingUI();
  [ChromeEarlGreyUI waitForToolbarVisible:NO];

  // Rotate and check that toolbar is still collapsed.
  [EarlGrey rotateInterfaceToOrientation:UIInterfaceOrientationLandscapeLeft
                                   error:nil];
  [ChromeEarlGreyUI waitForToolbarVisible:NO];

  // Cancel the rotation.
  [EarlGrey rotateInterfaceToOrientation:UIInterfaceOrientationPortrait
                                   error:nil];
}

// Tests that the toolbar reappears after backgrounding and foregrounding the
// app during or after a fast scroll.
- (void)testShowFullToolbarAfterBackgroundDuringFastScroll {
  _responses["/tallpage"] =
      base::StringPrintf("<p style='height:%dem'>a</p><p>b</p>", kPageHeightEM);

  const GURL URL = self.testServer->GetURL("/tallpage");

  [ChromeEarlGrey loadURL:URL];
  [ChromeEarlGreyUI waitForToolbarVisible:YES];

  [[EarlGrey selectElementWithMatcher:WebStateScrollViewMatcher()]
      performAction:grey_swipeFastInDirection(kGREYDirectionUp)];

  [[AppLaunchManager sharedManager] backgroundAndForegroundApp];

  [ChromeEarlGreyUI waitForToolbarVisible:YES];
}

// Tests that opening a link in a new background tab while in fullscreen exits
// fullscreen for the background tab animation and records `kNewTabAnimation`.
- (void)testOpenLinkInNewTabExitsFullscreen {
  if ([ChromeEarlGrey isIPadIdiom]) {
    EARL_GREY_TEST_SKIPPED(
        @"Background tab animation only runs when tab strip is not shown.");
  }

  _responses["/tallpage"] = base::StringPrintf(
      "<a href='/destination' id='link' "
      "style='position:fixed;top:50%%;left:40%%'>Open link</a>"
      "<p style='height:%dem'>Tall page</p>",
      kPageHeightEM);
  _responses["/destination"] = "<p>Destination</p>";

  const GURL URL = self.testServer->GetURL("/tallpage");
  [ChromeEarlGrey loadURL:URL withTimeout:kWaitForPageLoadTimeout];
  [ChromeEarlGreyUI waitForToolbarVisible:YES];
  [ChromeEarlGrey waitForPageToFinishLoading];

  HideToolbarUsingUI();
  [ChromeEarlGreyUI waitForToolbarVisible:NO];

  GREYAssertNil([MetricsAppInterface setupHistogramTester],
                @"Failed to set up histogram tester.");

  [ChromeEarlGreyUI
      longPressElementOnWebView:[ElementSelector selectorWithElementID:"link"]];
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::OpenLinkInNewTabButton()]
      performAction:grey_tap()];
  [ChromeEarlGrey waitForMainTabCount:2];
  [ChromeEarlGreyUI waitForToolbarVisible:YES];

  NSError* exitError = [MetricsAppInterface
       expectCount:1
         forBucket:static_cast<int>(
                       FullscreenModeTransitionTrigger::kNewTabAnimation)
      forHistogram:@(kExitFullscreenModeTransitionTriggerHistogram)];
  GREYAssertNil(exitError, @"Histogram error: %@", exitError);

  GREYAssertNil([MetricsAppInterface releaseHistogramTester],
                @"Failed to release histogram tester.");
}

// Tests that backgrounding and foregrounding the app while in fullscreen exits
// fullscreen, records `kAppBackgrounded` without double-counting on foreground,
// and records `IOS.Fullscreen.BackgroundDurationFromFullscreen` once.
- (void)testBackgroundAndForegroundExitsFullscreen {
  _responses["/tallpage"] =
      base::StringPrintf("<p style='height:%dem'>a</p><p>b</p>", kPageHeightEM);

  const GURL URL = self.testServer->GetURL("/tallpage");
  [ChromeEarlGrey loadURL:URL withTimeout:kWaitForPageLoadTimeout];
  [ChromeEarlGreyUI waitForToolbarVisible:YES];
  [ChromeEarlGrey waitForPageToFinishLoading];

  HideToolbarUsingUI();
  [ChromeEarlGreyUI waitForToolbarVisible:NO];

  GREYAssertNil([MetricsAppInterface setupHistogramTester],
                @"Failed to set up histogram tester.");
  [self addTeardownBlock:^{
    GREYAssertNil([MetricsAppInterface releaseHistogramTester],
                  @"Failed to release histogram tester.");
  }];

  [self backgroundAndForegroundApp];
  [ChromeEarlGreyUI waitForToolbarVisible:YES];

  NSError* backgroundError = [MetricsAppInterface
       expectCount:1
         forBucket:static_cast<int>(
                       FullscreenModeTransitionTrigger::kAppBackgrounded)
      forHistogram:@(kExitFullscreenModeTransitionTriggerHistogram)];
  GREYAssertNil(backgroundError, @"Histogram error: %@", backgroundError);

  NSError* foregroundError = [MetricsAppInterface
       expectCount:0
         forBucket:static_cast<int>(
                       FullscreenModeTransitionTrigger::kAppForegrounded)
      forHistogram:@(kExitFullscreenModeTransitionTriggerHistogram)];
  GREYAssertNil(foregroundError, @"Histogram error: %@", foregroundError);

  NSError* durationError = [MetricsAppInterface
      expectTotalCount:1
          forHistogram:@(kFullscreenBackgroundDurationHistogram)];
  GREYAssertNil(durationError, @"Histogram error: %@", durationError);

  // Backgrounding and foregrounding again while toolbars are expanded must not
  // record an additional sample.
  [self backgroundAndForegroundApp];
  [ChromeEarlGreyUI waitForToolbarVisible:YES];
  durationError = [MetricsAppInterface
      expectTotalCount:1
          forHistogram:@(kFullscreenBackgroundDurationHistogram)];
  GREYAssertNil(durationError, @"Histogram error: %@", durationError);
}

// Tests that presenting a JavaScript dialog overlay while in fullscreen exits
// fullscreen and records `kDisabledByOverlay`.
- (void)testOverlayExitsFullscreen {
  [self enterFullscreenOnTallPageWithHistogramTester];

  // Defer `alert()` to the next macrotask so `evaluateJavaScriptForSideEffect:`
  // returns instead of blocking on the modal JavaScript dialog.
  [ChromeEarlGrey evaluateJavaScriptForSideEffect:
                      @"setTimeout(() => alert('overlay'), 0);"];
  [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:
                      chrome_test_util::OKButton()];
  [ChromeEarlGreyUI waitForToolbarVisible:YES];

  NSError* exitError = [MetricsAppInterface
      expectUniqueSampleWithCount:1
                        forBucket:static_cast<int>(
                                      FullscreenModeTransitionTrigger::
                                          kDisabledByOverlay)
                     forHistogram:
                         @(kExitFullscreenModeTransitionTriggerHistogram)];
  GREYAssertNil(exitError, @"Histogram error: %@", exitError);

  [[EarlGrey selectElementWithMatcher:chrome_test_util::OKButton()]
      performAction:grey_tap()];
}

// Tests that presenting an infobar banner while in fullscreen exits fullscreen
// and records `kDisabledByInfobar`.
- (void)testInfobarExitsFullscreen {
  [self enterFullscreenOnTallPageWithHistogramTester];

  GREYAssertTrue([InfobarManagerAppInterface
                     addTestInfoBarToCurrentTabWithMessage:@"TestInfoBar"],
                 @"Failed to add infobar to test tab.");
  [InfobarEarlGreyUI waitUntilInfobarBannerVisibleOrTimeout:YES];
  [ChromeEarlGreyUI waitForToolbarVisible:YES];

  NSError* exitError = [MetricsAppInterface
      expectUniqueSampleWithCount:1
                        forBucket:static_cast<int>(
                                      FullscreenModeTransitionTrigger::
                                          kDisabledByInfobar)
                     forHistogram:
                         @(kExitFullscreenModeTransitionTriggerHistogram)];
  GREYAssertNil(exitError, @"Histogram error: %@", exitError);

  [[EarlGrey
      selectElementWithMatcher:grey_allOf(grey_buttonTitle(@"OK"),
                                          grey_sufficientlyVisible(), nil)]
      performAction:grey_tap()];
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:grey_accessibilityID(
                                                 kInfobarBannerViewIdentifier)];
}

// Tests that a side-swipe back navigation gesture from a webpage back to the
// NTP disables fullscreen and records `kDisabledBySideSwipe`.
- (void)testSideSwipeExitsFullscreen {
  [self enterFullscreenOnTallPageWithHistogramTester];

  // Edge swipe back to the NTP (uses SideSwipeUIController's custom gesture).
  // Wait for the NTP fake omnibox rather than `waitForToolbarVisible:YES`
  // because the NTP hides the regular toolbars.
  [[EarlGrey selectElementWithMatcher:WebStateScrollViewMatcher()]
      performAction:grey_swipeFastInDirectionWithStartPoint(kGREYDirectionRight,
                                                            0.01, 0.5)];
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:chrome_test_util::FakeOmnibox()];

  NSError* exitError = [MetricsAppInterface
      expectUniqueSampleWithCount:1
                        forBucket:static_cast<int>(
                                      FullscreenModeTransitionTrigger::
                                          kDisabledBySideSwipe)
                     forHistogram:
                         @(kExitFullscreenModeTransitionTriggerHistogram)];
  GREYAssertNil(exitError, @"Histogram error: %@", exitError);
}

// Tests that tapping on the collapsed primary toolbar exits force fullscreen
// mode.
- (void)testTapOnCollapsedToolbarExitsForceFullscreenMode {
  GREYAssertNil([MetricsAppInterface setupUserActionTester],
                @"Failed to set up user action tester.");
  GREYAssertNil([MetricsAppInterface setupHistogramTester],
                @"Failed to set up histogram tester.");

  _responses["/tallpage"] =
      base::StringPrintf("<p style='height:%dem'>a</p><p>b</p>", kPageHeightEM);

  GURL URL = self.testServer->GetURL("/tallpage");
  [ChromeEarlGrey loadURL:URL withTimeout:kWaitForPageLoadTimeout];
  [ChromeEarlGreyUI waitForToolbarVisible:YES];

  // Long press on the omnibox to show the context menu.
  [[EarlGrey
      selectElementWithMatcher:grey_allOf(
                                   chrome_test_util::DefocusedLocationView(),
                                   grey_sufficientlyVisible(), nil)]
      performAction:grey_longPress()];

  // Tap on "Hide Toolbars" in the context menu.
  id<GREYMatcher> hideToolbarsButton =
      grey_allOf(grey_accessibilityLabel(
                     l10n_util::GetNSString(IDS_IOS_TOOLBAR_MENU_HIDE_TOOLBAR)),
                 grey_not(grey_kindOfClass([UILabel class])),
                 grey_sufficientlyVisible(), nil);
  [[EarlGrey selectElementWithMatcher:hideToolbarsButton]
      performAction:grey_tap()];

  [ChromeEarlGreyUI waitForToolbarVisible:NO];

  GREYAssertNil([MetricsAppInterface
                      expectCount:1
                    forUserAction:@"Mobile.OmniboxContextMenu.HideToolbar"],
                @"Mobile.OmniboxContextMenu.HideToolbar was not recorded");

  // Verify kForcedByHideToolbars was recorded for Enter.
  NSError* enterError = [MetricsAppInterface
       expectCount:1
         forBucket:static_cast<int>(
                       FullscreenModeTransitionTrigger::kForcedByHideToolbars)
      forHistogram:@"IOS.Fullscreen.TransitionTrigger.Enter"];
  GREYAssertNil(enterError, @"Histogram error for Enter: %@", enterError);

  // Scroll down and up to ensure we are in forced fullscreen mode and the
  // toolbars stay hidden.
  [[EarlGrey selectElementWithMatcher:WebStateScrollViewMatcher()]
      performAction:grey_scrollInDirection(kGREYDirectionDown, 250)];
  [ChromeEarlGreyUI waitForToolbarVisible:NO];
  [[EarlGrey selectElementWithMatcher:WebStateScrollViewMatcher()]
      performAction:grey_scrollInDirection(kGREYDirectionUp, 250)];
  [ChromeEarlGreyUI waitForToolbarVisible:NO];

  // Tap on the collapsed toolbar hosting the omnibox.
  BOOL isBottomOmnibox =
      [ChromeEarlGrey isSplitToolbarMode] &&
      [ChromeEarlGrey
          localStateBooleanPref:omnibox::kIsOmniboxInBottomPosition];
  id<GREYMatcher> collapsedToolbarMatcher =
      isBottomOmnibox ? chrome_test_util::SecondaryToolbar()
                      : chrome_test_util::PrimaryToolbar();
  [[EarlGrey selectElementWithMatcher:collapsedToolbarMatcher]
      performAction:grey_tap()];

  // Verify that it exits force fullscreen mode and the toolbar is visible.
  [ChromeEarlGreyUI waitForToolbarVisible:YES];

  // Verify `kUserTappedCollapsedToolbar` was recorded for Exit.
  NSError* exitError = [MetricsAppInterface
       expectCount:1
         forBucket:static_cast<int>(FullscreenModeTransitionTrigger::
                                        kUserTappedCollapsedToolbar)
      forHistogram:@"IOS.Fullscreen.TransitionTrigger.Exit"];
  GREYAssertNil(exitError, @"Histogram error for Exit: %@", exitError);

  GREYAssertNil([MetricsAppInterface releaseUserActionTester],
                @"Failed to release user action tester.");
  GREYAssertNil([MetricsAppInterface releaseHistogramTester],
                @"Failed to release histogram tester.");
}

// Tests that tapping the status bar while in fullscreen expands the toolbars
// (`kUserTappedStatusBar`) and suppresses scrolling to the top on the first
// tap.
- (void)testStatusBarTapExitsFullscreen {
  _responses["/tallpage"] =
      base::StringPrintf("<p style='height:%dem'>a</p><p>b</p>", kPageHeightEM);

  GURL URL = self.testServer->GetURL("/tallpage");
  [ChromeEarlGrey loadURL:URL withTimeout:kWaitForPageLoadTimeout];
  [ChromeEarlGreyUI waitForToolbarVisible:YES];
  [ChromeEarlGrey waitForPageToFinishLoading];

  HideToolbarUsingUI();
  [ChromeEarlGreyUI waitForToolbarVisible:NO];

  GREYAssertNil([MetricsAppInterface setupHistogramTester],
                @"Failed to set up histogram tester.");

  // First status bar tap while toolbars are collapsed should return NO and
  // expand the toolbars with `kUserTappedStatusBar`.
  GREYAssertFalse([FullscreenAppInterface shouldScrollToTopOnStatusBarTap],
                  @"Scroll to top should be suppressed while in fullscreen.");
  [ChromeEarlGreyUI waitForToolbarVisible:YES];

  NSError* exitError = [MetricsAppInterface
       expectCount:1
         forBucket:static_cast<int>(
                       FullscreenModeTransitionTrigger::kUserTappedStatusBar)
      forHistogram:@"IOS.Fullscreen.TransitionTrigger.Exit"];
  GREYAssertNil(exitError, @"Histogram error for Exit: %@", exitError);

  // Second status bar tap once toolbars are expanded should allow scrolling to
  // top.
  GREYAssertTrue([FullscreenAppInterface shouldScrollToTopOnStatusBarTap],
                 @"Scroll to top should be allowed when toolbars are visible.");

  GREYAssertNil([MetricsAppInterface releaseHistogramTester],
                @"Failed to release histogram tester.");
}

// Tests that viewport-fit=cover works as intended in landscape mode.
// The test loads a page with a lime green content div and a button to toggle
// the viewport-fit meta tag.
// 1. In landscape, without viewport-fit=cover, the side gutters (safe area)
//    should be white (background color).
// 2. Tapping the button adds viewport-fit=cover to the viewport meta tag.
// 3. The content should then expand into the safe area, making the gutters
//    lime green.
- (void)testViewportFitCover {
  _responses["/viewport-fit"] =
      "<!DOCTYPE html>"
      "<html>"
      "<head>"
      "  <meta id='viewport' name='viewport' "
      "content='width=device-width, initial-scale=1.0'>"
      "  <style>"
      "    html { background-color: white; }"
      "    body { background-color: white; margin: 0; }"
      "    #content { "
      "      background-color: lime; "
      "      position: absolute; "
      "      top: 0; left: 0; right: 0; bottom: 0; "
      "    }"
      "    #toggle { "
      "              position: absolute; top: 50%; left: 50%; "
      "              transform: translate(-50%, -50%); "
      "              width: 200px; height: 100px; font-size: 20px; "
      "z-index: 100; "
      "              background-color: black; color: white; border: "
      "none; }"
      "  </style>"
      "  <script>"
      "    function toggle() {"
      "      var oldMeta = document.getElementById('viewport');"
      "      var newMeta = document.createElement('meta');"
      "      newMeta.id = 'viewport';"
      "      newMeta.name = 'viewport';"
      "      if "
      "(oldMeta.getAttribute('content').includes('viewport-fit=cover'))"
      " {"
      "        newMeta.setAttribute('content', 'width=device-width, "
      "initial-scale=1.0');"
      "        document.getElementById('toggle').innerText = 'Toggle "
      "(now auto)';"
      "      } else {"
      "        newMeta.setAttribute('content', 'width=device-width, "
      "initial-scale=1.0, viewport-fit=cover');"
      "        document.getElementById('toggle').innerText = 'Toggle "
      "(now cover)';"
      "      }"
      "      oldMeta.parentNode.replaceChild(newMeta, oldMeta);"
      "    }"
      "  </script>"
      "</head>"
      "<body>"
      "  <div id='content'>"
      "    <button id='toggle' onclick='toggle()'>Toggle (now "
      "auto)</button>"
      "  </div>"
      "</body>"
      "</html>";

  GURL URL = self.testServer->GetURL("/viewport-fit");
  [ChromeEarlGrey loadURL:URL];
  [ChromeEarlGrey waitForWebStateContainingText:"Toggle (now auto)"];

  BOOL hasAppBarInPortrait = [ChromeEarlGrey isAppBarLayout];
  UIEdgeInsets portraitInsets = [FullscreenAppInterface currentViewportInsets];

  // Rotate to landscape.
  [EarlGrey rotateInterfaceToOrientation:UIInterfaceOrientationLandscapeLeft
                                   error:nil];

  if (hasAppBarInPortrait && [ChromeEarlGrey isAppBarLayout]) {
    ConditionBlock landscapeInsetsUpdated = ^{
      UIEdgeInsets insets = [FullscreenAppInterface currentViewportInsets];
      return insets.left > 0.0 && insets.bottom < portraitInsets.bottom;
    };
    GREYAssert(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout,
                                           landscapeInsetsUpdated),
               @"Landscape viewport insets did not update (portrait=%@, "
               @"landscape=%@).",
               NSStringFromUIEdgeInsets(portraitInsets),
               NSStringFromUIEdgeInsets(
                   [FullscreenAppInterface currentViewportInsets]));
  }

  // Measure the visible web-view width (`webView.frame` inset by
  // `scrollView.contentInset`) rather than DOM `offsetWidth`: public Chromium
  // builds omit the internal iOS 26+ layout-parameter override, so `WKWebView`
  // does not shrink DOM layout for horizontal `safeAreaInsets` alone.
  __block CGFloat widthBefore = 0;
  __block CGFloat windowWidth = 0;
  __block UIEdgeInsets safeArea = UIEdgeInsetsZero;
  __block UIEdgeInsets obscuredInsets = UIEdgeInsetsZero;
  __block CGFloat expectedWidthBefore = 0;
  ConditionBlock beforeCondition = ^{
    windowWidth = [FullscreenAppInterface currentWindowWidth];
    safeArea = [FullscreenAppInterface currentWindowSafeArea];
    obscuredInsets = [FullscreenAppInterface currentViewportInsets];
    expectedWidthBefore = windowWidth -
                          std::max(safeArea.left, obscuredInsets.left) -
                          std::max(safeArea.right, obscuredInsets.right);
    widthBefore = [FullscreenAppInterface currentWebViewVisibleWidth];
    return std::fabs(widthBefore - expectedWidthBefore) <=
           kViewportFitCoverTolerance;
  };
  GREYAssert(
      WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, beforeCondition),
      @"Pre-toggle width did not settle (width=%.1f expected=%.1f window=%.1f "
      @"safeArea=%@ obscured=%@)",
      widthBefore, expectedWidthBefore, windowWidth,
      NSStringFromUIEdgeInsets(safeArea),
      NSStringFromUIEdgeInsets(obscuredInsets));

  // Exclude safe area already covered by horizontal browser chrome (such as the
  // landscape side app bar), which remains inset under `viewport-fit=cover`.
  CGFloat inset = std::max<CGFloat>(0, safeArea.left - obscuredInsets.left) +
                  std::max<CGFloat>(0, safeArea.right - obscuredInsets.right);

  // Toggle viewport-fit=cover.
  [ChromeEarlGrey tapWebStateElementWithID:@"toggle"];

  if (inset > 0) {
    // Wait for the visible width to increase.
    __block CGFloat lastWidthAfter = 0;
    ConditionBlock condition = ^{
      lastWidthAfter = [FullscreenAppInterface currentWebViewVisibleWidth];
      return lastWidthAfter - widthBefore >= inset - kViewportFitCoverTolerance;
    };
    GREYAssert(
        WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, condition),
        @"Width did not increase after enabling viewport-fit=cover "
        @"(before=%.1f after=%.1f inset=%.1f window=%.1f safeArea=%@ "
        @"obscured=%@)",
        widthBefore, lastWidthAfter, inset, windowWidth,
        NSStringFromUIEdgeInsets(safeArea),
        NSStringFromUIEdgeInsets(obscuredInsets));
  } else {
    // If no insets, wait for the text to update to confirm action completed.
    [ChromeEarlGrey waitForWebStateContainingText:"Toggle (now cover)"
                                          timeout:kWaitForJSCompletionTimeout];

    CGFloat widthAfter = [FullscreenAppInterface currentWebViewVisibleWidth];
    GREYAssertEqual(widthBefore, widthAfter,
                    @"Width changed even without safe area insets");
  }

  // Rotate back to portrait.
  [EarlGrey rotateInterfaceToOrientation:UIInterfaceOrientationPortrait
                                   error:nil];
}

- (void)testFixedElementBottom {
  _responses["/fixed-bottom"] = GetFixedBottomHtml();

  GURL URL = self.testServer->GetURL("/fixed-bottom");
  [ChromeEarlGrey loadURL:URL];
  [ChromeEarlGrey waitForWebStateContainingText:"Fixed"];

  [self verifyFixedElementBottomAlignment:@"initially"];
}

// Waits for `#fixed` element's screen bottom to align with the bottom toolbar
// or safe area, allowing 1pt for `@3x` subpixel rounding.
- (void)verifyFixedElementBottomAlignment:(NSString*)failureContext {
  __block CGFloat lastScreenBottom = 0.0;
  __block CGFloat lastExpectedScreenBottom = 0.0;
  __block CGFloat lastWindowHeight = 0.0;
  __block UIEdgeInsets lastInsets = UIEdgeInsetsZero;
  ConditionBlock aligned = ^{
    CGFloat windowHeight = [FullscreenAppInterface currentWindowHeight];
    if (windowHeight <= 0.0) {
      return NO;
    }
    lastWindowHeight = windowHeight;
    std::optional<double> elementBottom =
        [ChromeEarlGrey
            evaluateJavaScript:
                @"document.getElementById('fixed').getBoundingClientRect()."
                @"bottom"]
            .GetIfDouble();
    if (!elementBottom.has_value()) {
      return NO;
    }
    UIEdgeInsets insets = [FullscreenAppInterface currentViewportInsets];

    lastInsets = insets;
    lastScreenBottom = insets.top + *elementBottom;
    lastExpectedScreenBottom = windowHeight - insets.bottom;
    return std::abs(lastScreenBottom - lastExpectedScreenBottom) <=
           kSubpixelRoundingTolerance;
  };
  GREYAssert(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, aligned),
             @"Fixed element bottom (%.1f) should align with expected "
             @"position (%.1f) %@ (windowHeight=%.1f, insets=%@).",
             lastScreenBottom, lastExpectedScreenBottom, failureContext,
             lastWindowHeight, NSStringFromUIEdgeInsets(lastInsets));
}

// Tests that a bottom-fixed element stays aligned with the bottom toolbar
// or safe area before and after scrolling into fullscreen.
- (void)testFixedElementBottomAfterScroll {
  _responses["/fixed-bottom"] = GetFixedBottomHtml();

  GURL URL = self.testServer->GetURL("/fixed-bottom");
  [ChromeEarlGrey loadURL:URL];
  [ChromeEarlGrey waitForWebStateContainingText:"Fixed"];

  [self verifyFixedElementBottomAlignment:@"initially"];

  // Hide the toolbar by scrolling.
  HideToolbarUsingUI();
  [ChromeEarlGreyUI waitForToolbarVisible:NO];

  [self verifyFixedElementBottomAlignment:@"after scroll"];
}

// Tests that a bottom-fixed element stays aligned with the bottom toolbar
// or safe area before and after device rotation.
- (void)testFixedElementBottomAfterRotation {
  _responses["/fixed-bottom"] = GetFixedBottomHtml();

  GURL URL = self.testServer->GetURL("/fixed-bottom");
  [ChromeEarlGrey loadURL:URL];
  [ChromeEarlGrey waitForWebStateContainingText:"Fixed"];

  [self verifyFixedElementBottomAlignment:@"in portrait"];
  BOOL hasAppBarInPortrait = [ChromeEarlGrey isAppBarLayout];
  UIEdgeInsets portraitInsets = [FullscreenAppInterface currentViewportInsets];

  [EarlGrey rotateInterfaceToOrientation:UIInterfaceOrientationLandscapeLeft
                                   error:nil];
  GREYAssertTrue(
      UIInterfaceOrientationIsLandscape([ChromeEarlGrey interfaceOrientation]),
      @"Interface should be in landscape.");

  if (hasAppBarInPortrait && [ChromeEarlGrey isAppBarLayout]) {
    ConditionBlock landscapeInsetsUpdated = ^{
      UIEdgeInsets insets = [FullscreenAppInterface currentViewportInsets];
      return insets.left > 0.0 && insets.bottom < portraitInsets.bottom;
    };
    GREYAssert(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout,
                                           landscapeInsetsUpdated),
               @"Landscape viewport insets should move the App Bar off the "
               @"bottom edge (portrait=%@, landscape=%@).",
               NSStringFromUIEdgeInsets(portraitInsets),
               NSStringFromUIEdgeInsets(
                   [FullscreenAppInterface currentViewportInsets]));
  }
  [self verifyFixedElementBottomAlignment:@"in landscape"];

  [EarlGrey rotateInterfaceToOrientation:UIInterfaceOrientationPortrait
                                   error:nil];
  GREYAssertTrue(
      UIInterfaceOrientationIsPortrait([ChromeEarlGrey interfaceOrientation]),
      @"Interface should be back in portrait.");

  if (hasAppBarInPortrait) {
    ConditionBlock portraitInsetsRestored = ^{
      UIEdgeInsets insets = [FullscreenAppInterface currentViewportInsets];
      return insets.left == 0.0 &&
             std::abs(insets.bottom - portraitInsets.bottom) <=
                 kSubpixelRoundingTolerance;
    };
    GREYAssert(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout,
                                           portraitInsetsRestored),
               @"Portrait viewport insets should be restored after rotating "
               @"back (initial=%@, restored=%@).",
               NSStringFromUIEdgeInsets(portraitInsets),
               NSStringFromUIEdgeInsets(
                   [FullscreenAppInterface currentViewportInsets]));
  }
  [self verifyFixedElementBottomAlignment:@"after rotating back to portrait"];
}

// Tests that focusing an input does not cause a fixed bottom bar to obscure the
// input or cause the layout viewport (window.innerHeight) to shrink by the
// keyboard height (regression test for crbug.com/573722083).
- (void)testFixedBottomElementWithFocusedInput {
  _responses["/focus-repro"] =
      "<!DOCTYPE html>"
      "<html>"
      "<head>"
      "  <meta name='viewport' content='width=device-width, "
      "initial-scale=1.0'>"
      "  <style>"
      "    body { margin: 0; padding: 16px; box-sizing: border-box; }"
      "    .filler { height: 210px; background: #eee; margin-bottom: 12px; }"
      "    .bottom-filler { height: 600px; background: #eee; }"
      "    input { width: 100%; height: 44px; font-size: 16px; "
      "box-sizing: border-box; }"
      "    #bar { position: fixed; bottom: 0; left: 0; right: 0; "
      "height: 56px; background: red; z-index: 10; }"
      "  </style>"
      "</head>"
      "<body>"
      "  <div class='filler'>Filler 1</div>"
      "  <div class='filler'>Filler 2</div>"
      "  <input id='target' type='text' placeholder='Focus target'>"
      "  <div class='bottom-filler'>Filler 3</div>"
      "  <div id='bar'>Fixed Bar</div>"
      "</body>"
      "</html>";

  GURL URL = self.testServer->GetURL("/focus-repro");
  [ChromeEarlGrey loadURL:URL];
  [ChromeEarlGrey waitForWebStateContainingText:"Fixed Bar"];
  // Wait for WebKit to commit `<meta name="viewport" initial-scale=1.0>` to the
  // UI-process `UIScrollView.zoomScale` before `TapWebElementWithId` computes
  // its tap coordinates; otherwise `zoomScale` can still reflect the initial
  // 980px default viewport and transition to 1.0 mid-tap, cancelling the click.
  [ChromeEarlGrey waitForWebStateZoomScale:1.0];

  int initialInnerHeight =
      GetWidth([ChromeEarlGrey evaluateJavaScript:@"window.innerHeight"]);
  [ChromeEarlGrey
      evaluateJavaScriptForSideEffect:
          @"window.__resizeCount = 0;"
          @"window.addEventListener('resize', () => { window.__resizeCount++; "
          @"});"];

  // Focus the input element.
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId("target")];
  [ChromeEarlGrey waitForKeyboardToAppear];

  // The WebKit layout viewport (window.innerHeight) should not resize when the
  // keyboard appears (neither shrinking for the keyboard nor growing when the
  // bottom toolbar collapses above the keyboard).
  int innerHeightWithKeyboard =
      GetWidth([ChromeEarlGrey evaluateJavaScript:@"window.innerHeight"]);
  GREYAssertEqual(
      initialInnerHeight, innerHeightWithKeyboard,
      @"Layout viewport window.innerHeight should not change when the "
      @"keyboard appears.");
  int resizeCountWithKeyboard =
      GetWidth([ChromeEarlGrey evaluateJavaScript:@"window.__resizeCount"]);
  GREYAssertEqual(0, resizeCountWithKeyboard,
                  @"Focusing an input should not fire window resize events.");

  // Check that the target input element is not covered by the fixed bottom bar.
  // Wait for WebKit's scroll-to-focus animation to settle and verify the bottom
  // of the input rect is above or at the top of the bar rect.
  ConditionBlock inputNotObscured = ^{
    int inputBottom = GetWidth(
        [ChromeEarlGrey evaluateJavaScript:@"document.getElementById('target')."
                                           @"getBoundingClientRect().bottom"]);
    int barTop = GetWidth([ChromeEarlGrey
        evaluateJavaScript:
            @"document.getElementById('bar').getBoundingClientRect().top"]);
    return inputBottom <= barTop;
  };
  GREYAssert(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout,
                                         inputNotObscured),
             @"Input element should not be obscured by fixed bottom bar.");

  // Blur the input to hide the keyboard.
  [ChromeEarlGrey evaluateJavaScriptForSideEffect:
                      @"document.getElementById('target').blur()"];
  [ChromeEarlGrey waitForKeyboardToDisappear];

  int resizeCountAfterDismiss =
      GetWidth([ChromeEarlGrey evaluateJavaScript:@"window.__resizeCount"]);
  GREYAssertEqual(
      0, resizeCountAfterDismiss,
      @"Dismissing the keyboard should not fire window resize events.");

  // Repeat focus to verify consistency across repeat focuses.
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId("target")];
  [ChromeEarlGrey waitForKeyboardToAppear];

  GREYAssert(
      WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout,
                                  inputNotObscured),
      @"Input element should not be obscured by fixed bottom bar on repeat "
      @"focus.");

  [ChromeEarlGrey evaluateJavaScriptForSideEffect:
                      @"document.getElementById('target').blur()"];
  [ChromeEarlGrey waitForKeyboardToDisappear];
}

// Tests that when the keyboard is open with the bottom omnibox enabled,
// `window.visualViewport` does not extend behind the collapsed bottom address
// bar above the keyboard.
- (void)testVisualViewportAboveKeyboardBottomOmnibox {
  if ([ChromeEarlGrey isIPadIdiom]) {
    EARL_GREY_TEST_SKIPPED(@"Bottom omnibox is only available on iPhone.");
  }

  BOOL originalBottomOmnibox = [ChromeEarlGrey
      localStateBooleanPref:omnibox::kIsOmniboxInBottomPosition];
  [ChromeEarlGrey setBoolValue:YES
             forLocalStatePref:omnibox::kIsOmniboxInBottomPosition];

  @try {
    _responses["/visual-viewport"] =
        "<!DOCTYPE html>"
        "<html>"
        "<head>"
        "  <meta name='viewport' content='width=device-width, "
        "initial-scale=1.0'>"
        "</head>"
        "<body style='margin:0; padding:16px;'>"
        "  <input id='target' type='text' style='width:100%; height:44px; "
        "font-size:16px;'>"
        "</body>"
        "</html>";

    GURL URL = self.testServer->GetURL("/visual-viewport");
    [ChromeEarlGrey loadURL:URL];
    [ChromeEarlGrey waitForWebStateZoomScale:1.0];

    CGFloat initialToolbarTop =
        [FullscreenAppInterface secondaryToolbarTopInWindow];
    GREYAssertTrue(initialToolbarTop > 0.0,
                   @"Secondary toolbar should be laid out.");

    [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
        performAction:chrome_test_util::TapWebElementWithId("target")];
    [ChromeEarlGrey waitForKeyboardToAppear];

    // Wait for the collapsed bottom toolbar to move above the keyboard and for
    // `window.visualViewport` to align with the top edge of the toolbar.
    __block CGFloat lastVisualViewportBottom = 0.0;
    __block CGFloat lastToolbarTop = 0.0;
    ConditionBlock visualViewportAlignedWithToolbar = ^{
      CGFloat toolbarTop = [FullscreenAppInterface secondaryToolbarTopInWindow];
      if (toolbarTop <= 0.0 || toolbarTop >= initialToolbarTop) {
        return NO;
      }
      UIEdgeInsets safeArea = [FullscreenAppInterface currentWindowSafeArea];
      UIEdgeInsets insets = [FullscreenAppInterface currentViewportInsets];
      CGFloat viewportTop = std::max(safeArea.top, insets.top);
      std::optional<double> visualViewportHeight =
          [ChromeEarlGrey evaluateJavaScript:@"window.visualViewport.height"]
              .GetIfDouble();
      if (!visualViewportHeight || *visualViewportHeight <= 0.0) {
        return NO;
      }
      lastVisualViewportBottom = viewportTop + *visualViewportHeight;
      lastToolbarTop = toolbarTop;
      return std::abs(lastVisualViewportBottom - lastToolbarTop) <=
             kVisualViewportToolbarTolerance;
    };
    GREYAssert(
        WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout,
                                    visualViewportAlignedWithToolbar),
        @"visualViewport bottom (%.1f) does not align with secondary toolbar "
        @"top (%.1f).",
        lastVisualViewportBottom, lastToolbarTop);
  } @finally {
    [ChromeEarlGrey evaluateJavaScriptForSideEffect:
                        @"document.getElementById('target')?.blur()"];
    [ChromeEarlGrey waitForKeyboardToDisappear];
    [ChromeEarlGrey setBoolValue:originalBottomOmnibox
               forLocalStatePref:omnibox::kIsOmniboxInBottomPosition];
  }
}

// Verifies that after `history.pushState()` with a hash and reloading by
// focusing the omnibox and pressing Enter, the page reloads and the scroll view
// `contentOffset` keeps the viewport positioned below the top toolbar.
- (void)testPushStateAndOmniboxReloadKeepsViewportBelowToolbar {
  _responses["/pushstate"] =
      "<!DOCTYPE html>"
      "<html style='margin:0; height:100%; overflow:hidden;'>"
      "<head><meta name='viewport' content='width=device-width, "
      "initial-scale=1.0'></head>"
      "<body style='margin:0; height:100%; overflow:hidden;'>"
      "  <div id='top' style='height:40px; background:red;'>Top</div>"
      "</body>"
      "</html>";

  GURL URL = self.testServer->GetURL("/pushstate");
  [ChromeEarlGrey loadURL:URL];
  [ChromeEarlGrey waitForWebStateContainingText:"Top"];
  [ChromeEarlGreyUI waitForToolbarVisible:YES];

  const CGFloat expectedYOffset = ExpectedInitialYOffset();
  [[EarlGrey selectElementWithMatcher:WebStateScrollViewMatcher()]
      assertWithMatcher:grey_scrollViewContentOffset(
                            CGPointMake(0, expectedYOffset))];

  [ChromeEarlGrey
      evaluateJavaScriptForSideEffect:
          @"document.getElementById('top').textContent = 'Pushed';"
          @"history.pushState(null, '', location.pathname + '#pushed')"];
  [ChromeEarlGrey waitForWebStateContainingText:"Pushed"];
  [ChromeEarlGrey
      waitForWebStateVisibleURL:self.testServer->GetURL("/pushstate#pushed")];

  [ChromeEarlGreyUI focusOmnibox];
  [ChromeEarlGreyUI pressEnter];
  [ChromeEarlGrey waitForWebStateContainingText:"Top"];
  [ChromeEarlGrey waitForPageToFinishLoading];
  [ChromeEarlGreyUI waitForToolbarVisible:YES];

  [[EarlGrey selectElementWithMatcher:WebStateScrollViewMatcher()]
      assertWithMatcher:grey_scrollViewContentOffset(
                            CGPointMake(0, expectedYOffset))];
}

// Tests that pressing and dragging the native vertical scrollbar indicator
// scrubs the page both down and back up (regression test for
// crbug.com/589779563).
- (void)testNativeScrollbarScrubbing {
  _responses["/scrollbar"] =
      "<!DOCTYPE html>"
      "<html>"
      "<head>"
      "  <meta name='viewport' content='width=device-width, "
      "initial-scale=1.0'>"
      "  <style>body { margin: 0; height: 3500px; }</style>"
      "</head>"
      "<body>Top</body>"
      "</html>";

  GURL URL = self.testServer->GetURL("/scrollbar");
  [ChromeEarlGrey loadURL:URL withTimeout:kWaitForPageLoadTimeout];
  [ChromeEarlGrey waitForWebStateContainingText:"Top"];
  [ChromeEarlGrey waitForWebStateZoomScale:1.0];
  [ChromeEarlGreyUI waitForToolbarVisible:YES];

  GREYAssertTrue(WaitUntilConditionOrTimeout(
                     kWaitForPageLoadTimeout,
                     ^bool {
                       return ![FullscreenAppInterface isScrolledToBottom];
                     }),
                 @"Page content height was not initialized.");

  // Scroll slightly past the top boundary so `contentOffset.y` is strictly
  // inside the scrollable bounds before scrubbing.
  [[EarlGrey selectElementWithMatcher:WebStateScrollViewMatcher()]
      performAction:
          [FullscreenAppInterface
              dragWithoutDecelerationInDirection:kGREYDirectionUp
                                          amount:
                                              kScrollbarPreScrubScrollAmount]];

  // Scrubbing the scrollbar down must scroll the page downward (increasing
  // `contentOffset.y`), unlike a normal downward drag on page content.
  CGFloat offsetBeforeScrubDown =
      [FullscreenAppInterface webViewContentOffsetY];
  [[EarlGrey selectElementWithMatcher:WebStateScrollViewMatcher()]
      performAction:[FullscreenAppInterface scrubVerticalScrollbarDown:YES]];

  CGFloat offsetAfterScrubDown = [FullscreenAppInterface webViewContentOffsetY];
  GREYAssertTrue(offsetAfterScrubDown >
                     offsetBeforeScrubDown + kMinScrollbarScrubOffsetDelta,
                 @"Scrubbing scrollbar down should increase contentOffset.y "
                 @"(before: %.1f, after: %.1f).",
                 offsetBeforeScrubDown, offsetAfterScrubDown);

  // Scrubbing the scrollbar back up must scroll the page upward (decreasing
  // `contentOffset.y`).
  [[EarlGrey selectElementWithMatcher:WebStateScrollViewMatcher()]
      performAction:[FullscreenAppInterface scrubVerticalScrollbarDown:NO]];

  CGFloat offsetAfterScrubUp = [FullscreenAppInterface webViewContentOffsetY];
  GREYAssertTrue(
      offsetAfterScrubUp < offsetAfterScrubDown - kMinScrollbarScrubOffsetDelta,
      @"Scrubbing scrollbar up should decrease contentOffset.y "
      @"(before: %.1f, after: %.1f).",
      offsetAfterScrubDown, offsetAfterScrubUp);
}

// Tests that starting the app in landscape mode does not cause a crash.
- (void)testStartInLandscape {
  // Load a webpage first, so that it is restored on relaunch.
  [ChromeEarlGrey loadURL:GURL("chrome://version")];
  [ChromeEarlGrey waitForWebStateVisible];

  // Rotate the simulator to landscape orientation.
  [EarlGrey rotateInterfaceToOrientation:UIInterfaceOrientationLandscapeLeft
                                   error:nil];

  AppLaunchConfiguration config = [self appConfigurationForTestCase];
  config.relaunch_policy = ForceRelaunchByCleanShutdown;
  [[AppLaunchManager sharedManager] ensureAppLaunchedWithConfiguration:config];

  // Verify the app successfully started in landscape mode.
  UIInterfaceOrientation orientation = [ChromeEarlGrey interfaceOrientation];
  GREYAssertTrue(UIInterfaceOrientationIsLandscape(orientation),
                 @"App should start in landscape mode");

  // Wait for the restored web page to become visible after startup.
  [ChromeEarlGrey waitForWebStateVisible];
}

// Tests that opening the Tab Grid while in fullscreen exits fullscreen and
// records `kTabGrid`.
- (void)testOpenTabGridExitsFullscreen {
  [self enterFullscreenOnTallPageWithHistogramTester];

  [ChromeEarlGrey showTabSwitcherInWindowWithNumber:0];
  [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:
                      chrome_test_util::RegularTabGrid()];

  NSError* exitError = [MetricsAppInterface
      expectUniqueSampleWithCount:1
                        forBucket:static_cast<int>(
                                      FullscreenModeTransitionTrigger::kTabGrid)
                     forHistogram:
                         @(kExitFullscreenModeTransitionTriggerHistogram)];
  GREYAssertNil(exitError, @"Histogram error: %@", exitError);

  [ChromeEarlGrey hideTabSwitcher];
  [ChromeEarlGreyUI waitForToolbarVisible:YES];
}

#pragma mark - Private

// Loads a tall page, waits for its scrollable content height to initialize,
// collapses the toolbars into fullscreen, and sets up the histogram tester
// (with automatic teardown).
- (void)enterFullscreenOnTallPageWithHistogramTester {
  _responses["/tallpage"] =
      base::StringPrintf("<p style='height:%dem'>Tall page</p>", kPageHeightEM);

  const GURL URL = self.testServer->GetURL("/tallpage");
  [ChromeEarlGrey loadURL:URL withTimeout:kWaitForPageLoadTimeout];
  [ChromeEarlGreyUI waitForToolbarVisible:YES];
  [ChromeEarlGrey waitForPageToFinishLoading];
  [ChromeEarlGrey waitForWebStateContainingText:"Tall page"];

  // Wait for WebKit to commit the tall page's content size to the scroll view
  // before swiping to enter fullscreen.
  GREYAssertTrue(WaitUntilConditionOrTimeout(
                     kWaitForPageLoadTimeout,
                     ^bool {
                       return ![FullscreenAppInterface isScrolledToBottom];
                     }),
                 @"Page content height was not initialized.");

  HideToolbarUsingUI();
  [ChromeEarlGreyUI waitForToolbarVisible:NO];

  GREYAssertNil([MetricsAppInterface setupHistogramTester],
                @"Failed to set up histogram tester.");
  [self addTeardownBlock:^{
    GREYAssertNil([MetricsAppInterface releaseHistogramTester],
                  @"Failed to release histogram tester.");
  }];
}

@end

#pragma mark - Bottom omnibox Tests

// Fullscreen tests for Chrome with bottom omnibox enabled by default.
@interface FullscreenBottomOmniboxTestCase : ZZZFullscreenTestCase
@end

@implementation FullscreenBottomOmniboxTestCase

- (void)setUp {
  [super setUp];
  [ChromeEarlGrey setBoolValue:YES
             forLocalStatePref:omnibox::kIsOmniboxInBottomPosition];
}

// This is currently needed to prevent this test case from being ignored.
- (void)testEmpty {
}

@end
