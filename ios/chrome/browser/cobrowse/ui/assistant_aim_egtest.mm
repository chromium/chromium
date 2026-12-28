// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <XCTest/XCTest.h>

#import <string>
#import <string_view>
#import <vector>

#import "base/files/file_path.h"
#import "base/functional/bind.h"
#import "base/strings/string_number_conversions.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "base/time/time.h"
#import "components/omnibox/browser/aim_eligibility_service_features.h"
#import "components/omnibox/browser/omnibox_pref_names.h"
#import "components/omnibox/common/composebox_features.h"
#import "ios/chrome/browser/assistant/ui/assistant_container_constants.h"
#import "ios/chrome/browser/assistant/ui/assistant_container_detent.h"
#import "ios/chrome/browser/cobrowse/shared/metrics/assistant_aim_metrics_constants.h"
#import "ios/chrome/browser/cobrowse/ui/assistant_aim_ui_constants.h"
#import "ios/chrome/browser/composebox/eg_tests/composebox_app_interface.h"
#import "ios/chrome/browser/composebox/eg_tests/composebox_egtest_util.h"
#import "ios/chrome/browser/composebox/shared/ui/composebox_ui_constants.h"
#import "ios/chrome/browser/metrics/model/metrics_app_interface.h"
#import "ios/chrome/browser/scene/ui/scene_ui_constants.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_constants.h"
#import "ios/chrome/browser/start_surface/ui_bundled/home_surface_egtest_utils.h"
#import "ios/chrome/browser/tab_picker/ui/tab_picker_ui_constants.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_constants.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/test/tabs_egtest_util.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/earl_grey/chrome_actions.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey_ui.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/chrome/test/scoped_eg_synchronization_disabler.h"
#import "ios/testing/earl_grey/app_launch_manager.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "ios/web/public/test/element_selector.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "net/test/embedded_test_server/http_request.h"
#import "net/test/embedded_test_server/http_response.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"

using chrome_test_util::OmniboxText;

namespace {

constexpr char kPonyPagePath[] = "/pony.html";
constexpr char kChromiumLogoPagePath[] = "/chromium_logo_page.html";
constexpr char kSegmentationLastDBCompactionTimePref[] =
    "segmentation_platform.last_db_compaction_time";
NSString* const kPonyPageTitle = @"ponies";
NSString* const kChromiumLogoPageTitle = @"chromium logo";

// Extended timeout for loading web content in a newly created `WKWebView` (a
// new tab or the standalone Co-browse sheet). Launching a fresh WebContent
// process on parallel simulators with coverage instrumentation can take ~7s
// alone, pushing total load time past the default 10s
// `kWaitForPageLoadTimeout`.
constexpr base::TimeDelta kWaitForNewWebContentTimeout =
    2 * base::test::ios::kWaitForPageLoadTimeout;

// Handles simulated search and Co-browse test requests, including AIM-eligible
// pages with links and subframes.
std::unique_ptr<net::test_server::HttpResponse> HandleSearchRequest(
    const net::test_server::HttpRequest& request) {
  if (request.relative_url.find("/page") == 0) {
    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->set_code(net::HTTP_OK);
    response->set_content_type("text/html");
    std::string page_id = request.relative_url.substr(1);
    response->set_content("<html><head><title>Title " + page_id +
                          "</title></head><body>Content " + page_id +
                          "</body></html>");
    return response;
  }
  if (request.relative_url.find("/cobrowse_blocked_popup") == 0) {
    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->set_code(net::HTTP_OK);
    response->set_content_type("text/html");
    response->set_content(
        "<html><head><meta name=\"viewport\" "
        "content=\"width=device-width, initial-scale=1\"></head>"
        "<body><h1>Blocked Popup</h1>"
        "<p>Opened by Co-browse subframe without user tap.</p>"
        "</body></html>");
    return response;
  }
  if (request.relative_url.find("/cobrowse_popup_subframe") == 0) {
    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->set_code(net::HTTP_OK);
    response->set_content_type("text/html");
    response->set_content(
        "<html><body>"
        "<script>"
        "  window.open('/cobrowse_blocked_popup', '_blank');"
        "  window.parent.postMessage('subframe_popup_attempted', '*');"
        "</script>"
        "</body></html>");
    return response;
  }
  if (request.relative_url.find("/cobrowse_referer_check") == 0) {
    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->set_code(net::HTTP_OK);
    response->set_content_type("text/html");
    auto it = request.headers.find("Referer");
    std::string referer = (it != request.headers.end()) ? it->second : "none";
    response->set_content(
        "<html><head><meta name=\"viewport\" "
        "content=\"width=device-width, initial-scale=1\"></head>"
        "<body><h1>Referer Check</h1><p>Referer: " +
        referer + "</p></body></html>");
    return response;
  }
  if (request.relative_url.find("/search") != 0) {
    return nullptr;
  }
  // Return 204 No Content when `no_content=1` is requested without `csuir=1`
  // so a main-browser navigation starts without committing, while the
  // assistant sheet (which appends `csuir=1`) still loads normally.
  if (request.relative_url.find("no_content=1") != std::string::npos &&
      request.relative_url.find("csuir=1") == std::string::npos) {
    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->set_code(net::HTTP_NO_CONTENT);
    return response;
  }
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(net::HTTP_OK);
  response->set_content_type("text/html");
  if (request.relative_url.find("csuir=1") != std::string::npos &&
      request.relative_url.find("q=subframe_popup") != std::string::npos) {
    response->set_content(
        "<html><head><meta name=\"viewport\" "
        "content=\"width=device-width, initial-scale=1\"></head>"
        "<body>"
        "<h1>Fake AIM Page</h1>"
        "<p><a href=\"/cobrowse_referer_check\" target=\"_blank\">"
        "Safe link</a></p>"
        "<script>"
        "  window.webkit.messageHandlers.AimCobrowseMessageHandler"
        "    .postMessage({'message': 'CgA='});"
        "  window.addEventListener('message', function(event) {"
        "    if (event.data === 'subframe_popup_attempted') {"
        "      var status = document.createElement('p');"
        "      status.textContent = 'Subframe popup attempted';"
        "      document.body.appendChild(status);"
        "    }"
        "  });"
        "</script>"
        "<iframe src=\"/cobrowse_popup_subframe\" width=\"1\" height=\"1\" "
        "style=\"border:0;\"></iframe>"
        "</body></html>");
    return response;
  }
  if (request.relative_url.find("csuir=1") != std::string::npos &&
      request.relative_url.find("q=disallowed_scheme") != std::string::npos) {
    response->set_content(
        "<html><head><meta name=\"viewport\" "
        "content=\"width=device-width, initial-scale=1\"></head>"
        "<body>"
        "<h1>Fake AIM Page</h1>"
        "<script>"
        "  window.webkit.messageHandlers.AimCobrowseMessageHandler"
        "    .postMessage({'message': 'CgA='});"
        "  function openInternalPage() {"
        "    window.open('chrome://version', '_blank');"
        "    var status = document.createElement('p');"
        "    status.textContent = 'Internal page attempted';"
        "    document.body.appendChild(status);"
        "  }"
        "</script>"
        "<p><button type=\"button\" onclick=\"openInternalPage()\">"
        "Open internal page</button></p>"
        "<p><a href=\"/chromium_logo_page.html\" target=\"_blank\">"
        "Safe link</a></p>"
        "</body></html>");
    return response;
  }
  response->set_content(
      "<html><head>"
      "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
      "</head><body>"
      "<h1>Fake AIM Page</h1>"
      "<p>This is a simulated AIM search results page.</p>"
      "<script>"
      "  "
      "window.webkit.messageHandlers.AimCobrowseMessageHandler.postMessage({'"
      "message': 'CgA='});"
      "</script>"
      "<a href=\"/pony.html\" id=\"my_link\" "
      "target=\"_blank\">link</a></body></html>");
  return response;
}

// Returns the accessibility identifier for `detent`.
NSString* DetentIdentifier(AssistantContainerDetent detent) {
  switch (detent) {
    case AssistantContainerDetent::kMinimized:
      return kAssistantContainerDetentMinimizedIdentifier;
    case AssistantContainerDetent::kMedium:
      return kAssistantContainerDetentMediumIdentifier;
    case AssistantContainerDetent::kLarge:
      return kAssistantContainerDetentLargeIdentifier;
  }
}

// Waits for the assistant container to reach a specific detent.
void WaitForDetent(AssistantContainerDetent detent) {
  id<GREYMatcher> matcher = grey_accessibilityID(DetentIdentifier(detent));
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:matcher];
}

// Taps the grabber, which moves the assistant to the next taller detent, or
// from the tallest detent back to the smallest one, then waits for the
// assistant to reach `detent`.
void TapGrabberAndWaitForDetent(AssistantContainerDetent detent) {
  [[EarlGrey selectElementWithMatcher:
                 grey_accessibilityID(
                     kAssistantContainerGrabberAccessibilityIdentifier)]
      performAction:grey_tap()];
  WaitForDetent(detent);
}

// Opens the composebox, attaches the current tab, and waits for the send button
// to be enabled.
void OpenCoBrowse(const GURL& url) {
  [ComposeboxAppInterface setFuseboxEligible:YES];
  [ComposeboxAppInterface setTabUploadAutoSucceed:YES];
  [ChromeEarlGrey setBoolValue:YES
                   forUserPref:prefs::kCobrowseTabSharingConsentAccepted];

  [ChromeEarlGrey loadURL:url
              withTimeout:base::test::ios::kWaitForPageLoadTimeout];
  [ChromeEarlGrey waitForPageToFinishLoading];

  // Focus the omnibox. Tapping fake omnibox might not be enough on all pages.
  [ChromeEarlGreyUI focusOmnibox];

  // Wait for the composebox to be visible.
  id<GREYMatcher> composeboxMatcher =
      grey_accessibilityID(kComposeboxAccessibilityIdentifier);
  if (![ChromeEarlGrey testUIElementAppearanceWithMatcher:composeboxMatcher]) {
    [ChromeEarlGreyUI focusOmnibox];
    [ChromeEarlGrey waitForUIElementToAppearWithMatcher:composeboxMatcher];
  }

  // Tap on the plus button to open the menu.
  [ChromeEarlGrey
      waitForAndTapButton:grey_accessibilityID(
                              kComposeboxPlusButtonAccessibilityIdentifier)];

  // Tap "Attach current tab" to trigger Co-browse.
  [ChromeEarlGrey
      waitForAndTapButton:
          grey_accessibilityID(
              kComposeboxAttachCurrentTabActionAccessibilityIdentifier)];

  // Wait for the send button to be enabled. Attaching a tab extracts page
  // context and encodes a full-screen snapshot, which can exceed the default
  // 10s UI element timeout when multiple tabs are open on iPad.
  id<GREYMatcher> sendButtonMatcher = grey_allOf(
      grey_accessibilityID(kComposeboxSendButtonAccessibilityIdentifier),
      grey_enabled(), nil);
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:sendButtonMatcher
                                  timeout:base::test::ios::
                                              kWaitForPageLoadTimeout];

  [[EarlGrey selectElementWithMatcher:sendButtonMatcher]
      performAction:grey_tap()];
}

// Returns the matcher for the Main WebState scroll view, ignoring Co-browse's.
id<GREYMatcher> MainWebStateScrollView() {
  return grey_allOf(chrome_test_util::WebStateScrollViewMatcher(),
                    grey_not(grey_ancestor(grey_accessibilityID(
                        kAssistantContainerAccessibilityIdentifier))),
                    nil);
}

// Returns the matcher for the Assistant AIM close button.
id<GREYMatcher> CloseButton() {
  return grey_accessibilityID(kAssistantAIMCloseButtonAccessibilityIdentifier);
}

// Taps the `my_link` `target="_blank"` link. Intentionally avoids
// `[ChromeEarlGrey tapWebStateElementWithID:]`, which executes JS `.click()`
// and waits for a JS callback from the opener `WKWebView` that can time out
// once opening the new tab backgrounds it.
void TapAimLink() {
  ElementSelector* selector = [ElementSelector selectorWithElementID:"my_link"];
  [ChromeEarlGrey waitForWebStateContainingElement:selector];
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementUnverified(selector)];
}

// Verifies that the Shared Tabs sheet displays the expected tabs (by title)
// and does not contain the absent tabs. Note that this helper requires
// `kComposeboxPlusButtonBottomSheet` to be enabled to display the Shared Tabs
// menu item under the plus button. If `dismissAfterVerification` is YES,
// dismisses the Shared Tabs sheet and the plus menu.
void VerifySharedTabs(NSArray<NSString*>* expectedTitles,
                      NSArray<NSString*>* absentTitles,
                      BOOL dismissAfterVerification) {
  [ChromeEarlGrey
      waitForAndTapButton:grey_accessibilityID(
                              kComposeboxPlusButtonAccessibilityIdentifier)];

  id<GREYMatcher> sharedTabsMenuItem = grey_allOf(
      grey_text(l10n_util::GetNSString(IDS_IOS_COMPOSEBOX_MENU_SHARED_TABS)),
      grey_sufficientlyVisible(), nil);

  if (expectedTitles.count == 0) {
    id<GREYMatcher> selectTabsMenuItem =
        grey_allOf(grey_accessibilityID(
                       kComposeboxSelectTabsActionAccessibilityIdentifier),
                   grey_sufficientlyVisible(), nil);
    [ChromeEarlGrey waitForUIElementToAppearWithMatcher:selectTabsMenuItem];
    [[EarlGrey selectElementWithMatcher:sharedTabsMenuItem]
        assertWithMatcher:grey_nil()];
    if (dismissAfterVerification) {
      [[EarlGrey selectElementWithMatcher:selectTabsMenuItem]
          performAction:grey_swipeFastInDirection(kGREYDirectionDown)];
      [ChromeEarlGrey
          waitForUIElementToDisappearWithMatcher:selectTabsMenuItem];
    }
    return;
  }

  [ChromeEarlGrey waitForAndTapButton:sharedTabsMenuItem];

  auto cellMatcher = [](NSString* title) {
    return grey_allOf(
        grey_text(title),
        grey_ancestor(grey_kindOfClassName(@"UICollectionViewListCell")),
        grey_sufficientlyVisible(), nil);
  };

  id<GREYMatcher> sharedTabsCollectionView = grey_allOf(
      grey_kindOfClassName(@"UICollectionView"),
      grey_descendant(grey_kindOfClassName(@"UICollectionViewListCell")),
      grey_sufficientlyVisible(), nil);

  {
    ScopedSynchronizationDisabler disabler;
    for (NSString* title in expectedTitles) {
      NSError* error = nil;
      [[EarlGrey selectElementWithMatcher:cellMatcher(title)]
          assertWithMatcher:grey_sufficientlyVisible()
                      error:&error];
      while (error) {
        NSError* scrollError = nil;
        [[EarlGrey selectElementWithMatcher:sharedTabsCollectionView]
            performAction:grey_scrollInDirection(kGREYDirectionDown, 150)
                    error:&scrollError];
        if (scrollError) {
          break;
        }
        error = nil;
        [[EarlGrey selectElementWithMatcher:cellMatcher(title)]
            assertWithMatcher:grey_sufficientlyVisible()
                        error:&error];
      }
      [ChromeEarlGrey waitForUIElementToAppearWithMatcher:cellMatcher(title)];
    }
    for (NSString* title in absentTitles) {
      [[EarlGrey selectElementWithMatcher:cellMatcher(title)]
          assertWithMatcher:grey_nil()];
    }

    if (dismissAfterVerification) {
      id<GREYMatcher> sharedTabsCloseButton = grey_allOf(
          grey_accessibilityID(
              kComposeboxSharedTabsCloseButtonAccessibilityIdentifier),
          grey_sufficientlyVisible(), nil);
      [ChromeEarlGrey
          waitForUIElementToAppearWithMatcher:sharedTabsCloseButton];
      [[EarlGrey selectElementWithMatcher:sharedTabsCloseButton]
          performAction:grey_tap()];
      [ChromeEarlGrey
          waitForUIElementToDisappearWithMatcher:sharedTabsCloseButton];
    }
  }

  if (dismissAfterVerification) {
    id<GREYMatcher> selectTabsMenuItem =
        grey_allOf(grey_accessibilityID(
                       kComposeboxSelectTabsActionAccessibilityIdentifier),
                   grey_sufficientlyVisible(), nil);
    [ChromeEarlGrey waitForUIElementToAppearWithMatcher:selectTabsMenuItem];
    [[EarlGrey selectElementWithMatcher:selectTabsMenuItem]
        performAction:grey_swipeFastInDirection(kGREYDirectionDown)];
    [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:selectTabsMenuItem];
  }
}

// Removes a shared tab with `title` from the Shared Tabs sheet and dismisses
// the sheet.
void RemoveSharedTab(NSString* title) {
  [ChromeEarlGrey
      waitForAndTapButton:grey_accessibilityID(
                              kComposeboxPlusButtonAccessibilityIdentifier)];

  [ChromeEarlGrey
      waitForAndTapButton:grey_text(l10n_util::GetNSString(
                              IDS_IOS_COMPOSEBOX_MENU_SHARED_TABS))];

  id<GREYMatcher> cellMatcher = grey_allOf(
      grey_text(title),
      grey_ancestor(grey_kindOfClassName(@"UICollectionViewListCell")),
      grey_sufficientlyVisible(), nil);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:cellMatcher];
  [[EarlGrey selectElementWithMatcher:cellMatcher]
      performAction:grey_longPress()];

  id<GREYMatcher> removeActionMatcher = grey_allOf(
      grey_text(l10n_util::GetNSString(IDS_IOS_COMPOSEBOX_MENU_REMOVE_TAB)),
      grey_sufficientlyVisible(), nil);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:removeActionMatcher];
  [[EarlGrey selectElementWithMatcher:removeActionMatcher]
      performAction:grey_tap()];

  {
    ScopedSynchronizationDisabler disabler;
    [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:removeActionMatcher];
    [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:cellMatcher];
    id<GREYMatcher> sharedTabsCloseButton =
        grey_allOf(grey_accessibilityID(
                       kComposeboxSharedTabsCloseButtonAccessibilityIdentifier),
                   grey_sufficientlyVisible(), nil);
    [ChromeEarlGrey waitForUIElementToAppearWithMatcher:sharedTabsCloseButton];
    [[EarlGrey selectElementWithMatcher:sharedTabsCloseButton]
        performAction:grey_tap()];
    [ChromeEarlGrey
        waitForUIElementToDisappearWithMatcher:sharedTabsCloseButton];
  }

  // Dismiss the "Tab removed" snackbar first so it doesn't obscure the
  // Composebox menu on iPhone or elements on the input plate.
  id<GREYMatcher> snackbarMatcher = chrome_test_util::SnackbarViewMatcher();
  [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:snackbarMatcher];
  [[EarlGrey selectElementWithMatcher:snackbarMatcher]
      performAction:grey_tap()];
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:snackbarMatcher];

  id<GREYMatcher> selectTabsMenuItem = grey_allOf(
      grey_accessibilityID(kComposeboxSelectTabsActionAccessibilityIdentifier),
      grey_sufficientlyVisible(), nil);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:selectTabsMenuItem];
  [[EarlGrey selectElementWithMatcher:selectTabsMenuItem]
      performAction:grey_swipeFastInDirection(kGREYDirectionDown)];
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:selectTabsMenuItem];
}

// Maps `AssistantContainerDetent` to the corresponding `AssistantAimDetent`
// histogram bucket value.
int DetentHistogramBucket(AssistantContainerDetent detent) {
  switch (detent) {
    case AssistantContainerDetent::kMinimized:
      return static_cast<int>(AssistantAimDetent::kMinimized);
    case AssistantContainerDetent::kMedium:
      return static_cast<int>(AssistantAimDetent::kMedium);
    case AssistantContainerDetent::kLarge:
      return static_cast<int>(AssistantAimDetent::kLarge);
  }
}

// Asserts that `histogram` recorded `expectedCount` unique samples in `bucket`.
void ExpectUniqueHistogramSample(std::string_view histogram,
                                 int bucket,
                                 int expectedCount) {
  NSError* error = [MetricsAppInterface
      expectUniqueSampleWithCount:expectedCount
                        forBucket:bucket
                     forHistogram:base::SysUTF8ToNSString(histogram)];
  GREYAssertNil(error, @"Unexpected histogram sample for %s: %@",
                std::string(histogram).c_str(), error.localizedDescription);
}

// Asserts that `histogram` recorded `expectedCount` total samples.
void ExpectTotalHistogramCount(std::string_view histogram, int expectedCount) {
  NSError* error =
      [MetricsAppInterface expectTotalCount:expectedCount
                               forHistogram:base::SysUTF8ToNSString(histogram)];
  GREYAssertNil(error, @"Unexpected histogram count for %s: %@",
                std::string(histogram).c_str(), error.localizedDescription);
}

}  // namespace

@interface AssistantAIMTestCase : ChromeTestCase

// Default URL used to open Co-browse in tests.
@property(nonatomic, assign) GURL defaultURL;

// Returns a simulated AIM search URL for `query`.
- (GURL)simulatedAimURLForQuery:(const std::string&)query;

// Returns the initial expanded detent when the assistant is opened.
- (AssistantContainerDetent)defaultExpandedDetent;

// Relaunches the app via a clean shutdown to simulate a cold start.
- (void)coldStartApp;

@end

@implementation AssistantAIMTestCase

- (GURL)simulatedAimURLForQuery:(const std::string&)query {
  std::string relativeURL =
      "/search?udm=50&mtid=dummy_server_id&mstk=dummy_turn_id&q=" + query;
  return self.testServer->GetURL("localhost", relativeURL);
}

- (AssistantContainerDetent)defaultExpandedDetent {
  return AssistantContainerDetent::kMedium;
}

- (void)coldStartApp {
  [ChromeEarlGrey saveSessionImmediately];
  [ChromeEarlGrey commitPendingUserPrefsWrite];
  AppLaunchConfiguration config = [self appConfigurationForTestCase];
  net::test_server::EmbeddedTestServer* testServer = self.testServer;
  if (testServer->Started()) {
    std::erase_if(config.additional_args, [](const std::string& arg) {
      return arg.starts_with("--google-base-url=");
    });
    config.additional_args.push_back(
        "--google-base-url=" + testServer->GetURL("localhost", "/").spec());
  }
  config.relaunch_policy = ForceRelaunchByCleanShutdown;
  [[AppLaunchManager sharedManager] ensureAppLaunchedWithConfiguration:config];
}

- (AppLaunchConfiguration)appConfigurationForTestCase {
  AppLaunchConfiguration config = [super appConfigurationForTestCase];
  config.features_enabled.push_back(kAimCobrowse);
  config.features_enabled.push_back(kAssistantContainer);
  config.features_enabled.push_back(omnibox::kContextManagementInComposebox);
  config.features_disabled.push_back(omnibox::kAimServerEligibilityEnabled);

  if ([self isRunningTest:@selector(testMinimizedStateWhenFlagEnabled)]) {
    config.features_enabled.push_back(kAssistantAimMinimizedState);
  } else {
    config.features_disabled.push_back(kAssistantAimMinimizedState);
  }

  if ([self isRunningTest:@selector(testLargeStateWhenFlagEnabled)]) {
    config.features_enabled.push_back(kAssistantAimLargeState);
  } else {
    config.features_disabled.push_back(kAssistantAimLargeState);
  }

  if ([self isRunningTest:
                @selector(testCobrowseAutoAttachesCurrentTabAfterNavigation)] ||
      [self
          isRunningTest:
              @selector(
                  testCobrowsePreservesAutoAttachedTabAfterSendingQueryAndNavigation)] ||
      [self isRunningTest:@selector(
                              testCobrowseFollowUpAfterSameTabNavigation)] ||
      [self
          isRunningTest:
              @selector(
                  testCobrowseRemovedTabStaysRemovedAfterRefocusingOrQuery)] ||
      [self
          isRunningTest:
              @selector(testCobrowseNavigatingToChromeURLDoesNotAutoAttach)] ||
      [self isRunningTest:@selector(testScrollSharedTabsSheetWithManyTabs)]) {
    config.features_enabled.push_back(kComposeboxPlusButtonBottomSheet);
  }

  if ([self
          isRunningTest:@selector(
                            testNavigateInMainBrowserUpdatesCobrowseContext)] ||
      [self
          isRunningTest:
              @selector(
                  testUncommittedAimNavigationDoesNotUpdateCobrowseContext)] ||
      [self isRunningTest:@selector(testAssistantPersistsOnColdStart)] ||
      [self isRunningTest:@selector(
                              testEphemeralAssistantClosesOnSheetLinkClick)] ||
      [self
          isRunningTest:@selector(
                            testCobrowseSheetBlocksUnrequestedSubframePopup)] ||
      [self
          isRunningTest:
              @selector(testCobrowseSheetDropsDisallowedSchemeNewTabRequest)]) {
    config.features_enabled.push_back(kEnableCobrowseOnAimSrpTap);
  }

  if ([self
          isRunningTest:@selector(testEphemeralAssistantClosesOnNavigation)] ||
      [self isRunningTest:@selector(testEphemeralAssistantClosesOnReload)] ||
      [self isRunningTest:@selector(
                              testEphemeralAssistantStaysOpenOnBackground)] ||
      [self isRunningTest:
                @selector(
                    testEphemeralAssistantStaysOpenOnSameDocumentNavigation)] ||
      [self isRunningTest:@selector(
                              testEphemeralAssistantStaysOpenOnPushState)] ||
      [self isRunningTest:@selector(
                              testEphemeralAssistantStaysOpenOnReplaceState)] ||
      [self isRunningTest:@selector(
                              testEphemeralAssistantClosesOnSheetLinkClick)] ||
      [self isRunningTest:@selector(
                              testEphemeralAssistantClosesOnHelpMenuLink)] ||
      [self isRunningTest:@selector(testEphemeralAssistantClosesOnNewTab)] ||
      [self isRunningTest:@selector(testEphemeralAssistantClosesOnTabSwitch)] ||
      [self
          isRunningTest:@selector(
                            testEphemeralAssistantStaysOpenOnWebpageScroll)] ||
      [self isRunningTest:@selector(
                              testEphemeralAssistantClosesOnEnterTabGrid)]) {
    config.features_enabled.push_back(kEphemeralBottomSheet);
  }

  // Enable omnibox debugging flags.
  config.additional_args.push_back("-EnableOmniboxDebugging");
  config.additional_args.push_back("YES");

  // Map localhost to 127.0.0.1 and set it as the google base URL
  // to satisfy IsAimURL check while avoiding HSTS upgrades/SSL hangs on
  // google.com.
  config.additional_args.push_back(
      "--host-resolver-rules=MAP localhost 127.0.0.1");
  config.additional_args.push_back("--google-base-url=http://localhost");
  config.additional_args.push_back("--ignore-google-port-numbers");

  return config;
}

- (void)tearDownHelper {
  [ChromeEarlGrey removeUserDefaultsObjectForKey:@"EnableOmniboxDebugging"];
  [super tearDownHelper];
}

- (void)setUp {
  [self addTeardownBlock:^{
    // Explicitly close the Co-browse assistant sheet if it remains open.
    // This acts as a safety net to ensure that an open sheet does not bleed
    // into subsequent tests, even if a test case errors or fails prematurely.
    NSError* error = nil;
    [[EarlGrey selectElementWithMatcher:CloseButton()]
        assertWithMatcher:grey_sufficientlyVisible()
                    error:&error];
    if (!error) {
      [[EarlGrey selectElementWithMatcher:CloseButton()]
          performAction:grey_tap()];
    }
    // Also explicitly clear the session active map preference in case the
    // UI tap failed or the async preference write didn't complete.
    [ChromeEarlGrey clearUserPrefWithName:prefs::kCobrowseSessionActiveMap];
    [ChromeEarlGrey
        clearUserPrefWithName:prefs::kCobrowseTabSharingConsentAccepted];
    [ChromeEarlGrey
        clearUserPrefWithName:kSegmentationLastDBCompactionTimePref];
    [ChromeEarlGrey commitPendingUserPrefsWrite];
    [ComposeboxAppInterface setFuseboxEligible:NO];
    [ComposeboxAppInterface setTabUploadAutoSucceed:NO];
    ResetMakeHomeSurfaceOpenImmediately();
  }];
  [super setUp];
  // Clear the pref at the beginning of the test as well to ensure a clean
  // slate, especially for tests that immediately relaunch the app.
  [ChromeEarlGrey clearUserPrefWithName:prefs::kCobrowseSessionActiveMap];
  [ChromeEarlGrey setBoolValue:YES
                   forUserPref:prefs::kCobrowseTabSharingConsentAccepted];
  // TODO(crbug.com/595143910): Remove once SegmentationPlatform DB compaction
  // is handled generically for fresh EG2 profiles.
  // Mark SegmentationPlatform DB compaction as up to date so its 30s
  // post-startup maintenance task (`DatabaseMaintenanceImpl::CompactSamples`)
  // does not synchronously loop over 59 historical days on fresh profiles,
  // which freezes `CrWebMain` for ~10s on iOS simulator bots and flakes long
  // tests.
  [ChromeEarlGrey setTimeValue:base::Time::Now()
                   forUserPref:kSegmentationLastDBCompactionTimePref];
  [ChromeEarlGrey commitPendingUserPrefsWrite];

  ResetMakeHomeSurfaceOpenImmediately();
  self.testServer->ServeFilesFromSourceDirectory(
      base::FilePath("ios/testing/data/http_server_files"));
  self.testServer->RegisterRequestHandler(
      base::BindRepeating(&HandleSearchRequest));
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  _defaultURL = self.testServer->GetURL("/echo");
}

- (void)testCloseButtonDismissesAssistant {
  OpenCoBrowse(_defaultURL);

  // Wait for the assistant to appear.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];

  // Tap the close button.
  [[EarlGrey selectElementWithMatcher:CloseButton()] performAction:grey_tap()];

  // Verify the assistant is dismissed.
  [[EarlGrey selectElementWithMatcher:CloseButton()]
      assertWithMatcher:grey_nil()];
}

- (void)testShowsUndoSnackbarAfterClosing {
  OpenCoBrowse(_defaultURL);

  // Wait for the assistant to appear.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];

  // Tap the close button.
  [[EarlGrey selectElementWithMatcher:CloseButton()] performAction:grey_tap()];

  // Verify the assistant is dismissed.
  [[EarlGrey selectElementWithMatcher:CloseButton()]
      assertWithMatcher:grey_nil()];

  NSString* snackbarTitle =
      l10n_util::GetNSString(IDS_IOS_AIM_CLOSE_SNACKBAR_TITLE);
  id<GREYMatcher> snackbarMatcher =
      grey_allOf(chrome_test_util::SnackbarViewMatcher(),
                 grey_descendant(grey_accessibilityLabel(snackbarTitle)), nil);
  // Verify the undo snackbar is shown.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:snackbarMatcher];

  // Press undo.
  [[EarlGrey
      selectElementWithMatcher:grey_allOf(
                                   grey_accessibilityID(
                                       kSnackbarButtonAccessibilityId),
                                   grey_accessibilityLabel(
                                       l10n_util::GetNSString(
                                           IDS_IOS_AIM_SNACKBAR_UNDO_BUTTON)),
                                   nil)] performAction:grey_tap()];

  // Verify it's back.
  id<GREYMatcher> composeboxMatcher =
      grey_accessibilityID(kComposeboxAccessibilityIdentifier);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:composeboxMatcher];
}

// Tests that allowing the undo snackbar to dismiss naturally does not crash the
// app. This is a regression test for crbug.com/539891492.
- (void)testCloseAssistantAndLetUndoSnackbarDismissDoesNotCrash {
  OpenCoBrowse(_defaultURL);

  // Wait for the assistant to appear.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];

  // Tap the close button.
  [[EarlGrey selectElementWithMatcher:CloseButton()] performAction:grey_tap()];

  // Verify the assistant is dismissed.
  [[EarlGrey selectElementWithMatcher:CloseButton()]
      assertWithMatcher:grey_nil()];

  NSString* snackbarTitle =
      l10n_util::GetNSString(IDS_IOS_AIM_CLOSE_SNACKBAR_TITLE);
  id<GREYMatcher> snackbarMatcher =
      grey_allOf(chrome_test_util::SnackbarViewMatcher(),
                 grey_descendant(grey_accessibilityLabel(snackbarTitle)), nil);
  // Verify the undo snackbar is shown.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:snackbarMatcher];

  // Trigger a full dismissal of all snackbars by showing a new snackbar.
  // We use the "Added to Bookmarks" snackbar to overwrite the current one.
  // Without the fix, dismissing the Undo snackbar triggers `closeAssistant`,
  // which transitively calls `dismissAllSnackbars` again, causing an infinite
  // recursion stack overflow.
  [ChromeEarlGreyUI openToolsMenu];
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          @"kToolsMenuAddToBookmarks")]
      performAction:grey_tap()];

  // The snackbar dismissal is animated, so the completion handler (and crash)
  // occurs slightly after the UI action. Wait a moment to ensure the
  // crash happens during the test execution, causing the test to fail.
  base::test::ios::SpinRunLoopWithMinDelay(base::Seconds(2));
}

// Tests that opening an external URL from the launcher while the app is in the
// background dismisses an active Co-browse session that is in minimized state.
- (void)testOpenExternalURLWithActiveCoBrowse {

  // Open Co-browse session on an eligible search page.
  OpenCoBrowse(_defaultURL);

  // Wait for the assistant container to appear in Medium state.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];

  // Background the app.
  [[AppLaunchManager sharedManager] backgroundApplication];

  // Trigger opening an external URL via user activity (e.g. Universal Link /
  // Handoff) while backgrounded.
  GURL destinationURL = self.testServer->GetURL("/pony.html");
  [ChromeEarlGrey
      sceneContinueUserActivityWithType:NSUserActivityTypeBrowsingWeb
                                    url:base::SysUTF8ToNSString(
                                            destinationURL.spec())];

  // Re-activate the application to bring it back to the foreground so the scene
  // processes the user activity.
  [[[XCUIApplication alloc] init] activate];

  // Verify the assistant is dismissed after handling the external URL.
  [[EarlGrey selectElementWithMatcher:CloseButton()]
      assertWithMatcher:grey_nil()];
}

// Tests that opening a WidgetKit URL scheme while the app is in the background
// dismisses an active Co-browse session that is in minimized state.
- (void)testWidgetKitInvocationWithActiveCoBrowse {
  // Open Co-browse session on an eligible search page.
  OpenCoBrowse(_defaultURL);

  // Wait for the assistant container to appear in its default expanded state.
  AssistantContainerDetent initialDetent = [self defaultExpandedDetent];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
  WaitForDetent(initialDetent);

  // Swipe down to transition to Minimized state.
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          DetentIdentifier(initialDetent))]
      performAction:grey_swipeFastInDirection(kGREYDirectionDown)];
  WaitForDetent(AssistantContainerDetent::kMinimized);

  // Background the app.
  [[AppLaunchManager sharedManager] backgroundApplication];

  // Trigger opening a WidgetKit URL scheme (e.g. Search Widget).
  [ChromeEarlGrey sceneOpenURL:GURL("chromewidgetkit://search-widget/search")];

  // Re-activate the application to bring it back to the foreground.
  [[[XCUIApplication alloc] init] activate];

  // Verify the assistant is dismissed after handling the WidgetKit invocation.
  [[EarlGrey selectElementWithMatcher:CloseButton()]
      assertWithMatcher:grey_nil()];
}

// Tests that the assistant can be dismissed and reopened multiple times.
- (void)testOpenCloseAndReopenAssistant {

  // First presentation & dismissal.
  OpenCoBrowse(_defaultURL);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
  [[EarlGrey selectElementWithMatcher:CloseButton()] performAction:grey_tap()];
  [[EarlGrey selectElementWithMatcher:CloseButton()]
      assertWithMatcher:grey_nil()];

  // Second presentation & dismissal.
  OpenCoBrowse(_defaultURL);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
  [[EarlGrey selectElementWithMatcher:CloseButton()] performAction:grey_tap()];
  [[EarlGrey selectElementWithMatcher:CloseButton()]
      assertWithMatcher:grey_nil()];
}

- (void)testAssistantPersistsThroughTabGrid {
  // In the iPhone Duo folded layout, the Tab Grid button is in the vertical
  // sidebar. In landscape, where the sheet defaults to Large, the expanded
  // sheet's dimming scrim spans the whole window and covers it, so tapping it
  // collapses the sheet instead of opening the Tab Grid.
  if ([ChromeEarlGrey isDuoFoldedLayout] &&
      [self defaultExpandedDetent] == AssistantContainerDetent::kLarge) {
    // TODO(crbug.com/599802339): Decide whether the Duo vertical sidebar should
    // stay interactive while the Assistant sheet is expanded.
    EARL_GREY_TEST_SKIPPED(
        @"Assistant sheet scrim covers the Duo vertical sidebar.");
  }
  OpenCoBrowse(_defaultURL);

  // Wait for the assistant to appear.
  AssistantContainerDetent initialDetent = [self defaultExpandedDetent];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
  WaitForDetent(initialDetent);

  // Enter Tab Grid.
  [ChromeEarlGreyUI openTabGrid];

  // Wait for Tab Grid to appear.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:grey_accessibilityID(
                                              kTabGridScrollViewIdentifier)];

  // Verify the assistant is NOT visible in Tab Grid.
  [[EarlGrey selectElementWithMatcher:CloseButton()]
      assertWithMatcher:grey_nil()];

  // Exit Tab Grid.
  [[EarlGrey selectElementWithMatcher:chrome_test_util::TabGridDoneButton()]
      performAction:grey_tap()];

  // Verify the assistant is visible again.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
}

// Tests that tapping the new tab button in the toolbar opens a new tab, hides
// the assistant, and navigating on the new tab shows the assistant again.
- (void)testNewTabButtonHidesAssistant {
  if (![ChromeEarlGrey isSplitToolbarMode]) {
    EARL_GREY_TEST_SKIPPED(
        @"Secondary toolbar is only present in split toolbar mode.");
  }

  OpenCoBrowse(_defaultURL);

  // Wait for the assistant to appear.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];

  // Tap the new tab button.
  [[EarlGrey selectElementWithMatcher:chrome_test_util::NewTabButton()]
      performAction:grey_tap()];

  // Verify the assistant is dismissed (hidden).
  [[EarlGrey selectElementWithMatcher:CloseButton()]
      assertWithMatcher:grey_nil()];

  // Verify that a new tab was opened (we should be on NTP).
  [ChromeEarlGrey waitForMainTabCount:2];

  // Navigate to a URL on the new tab.
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/echo")];
  [ChromeEarlGrey waitForPageToFinishLoading];

  // Verify the assistant is visible again.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
}

// Tests that when a new tab is opened from an eligible AIM page while a session
// is already active, the assistant updates to the new tab's context.
- (void)testNewTabTriggersCobrowseUpdatesContext {

  // 1. Start Co-browse on a normal URL.
  OpenCoBrowse(_defaultURL);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];

  // 2. Navigate the main browser to a simulated AIM URL.
  // The assistant will hide because AIM URLs themselves cannot show the
  // assistant.
  [ChromeEarlGrey loadURL:[self simulatedAimURLForQuery:"HelloWorld"]];
  [ChromeEarlGrey waitForPageToFinishLoading];

  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:CloseButton()];

  // 3. Tap a link on the simulated AIM page that opens in a new tab.
  // This correctly simulates the user tapping a link in the Assistant AIM
  // sheet, because in both cases the new tab's opener is an AIM URL.
  TapAimLink();

  // Wait for the new tab to open.
  [ChromeEarlGrey waitForMainTabCount:2];

  // 4. Because the new tab's opener is an AIM URL and the session is active,
  // CobrowseTabHelper automatically configures the context and triggers the UI.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];

  // Verify the context was successfully updated to the opener's query!
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:grey_accessibilityLabel(
                                                          @"HelloWorld")];
}

// Tests that the assistant can transition between its expanded and minimized
// detents.
- (void)testDetentTransitions {
  OpenCoBrowse(_defaultURL);

  // Wait for the assistant to appear in its default expanded state.
  AssistantContainerDetent initialDetent = [self defaultExpandedDetent];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
  WaitForDetent(initialDetent);

  if (initialDetent != AssistantContainerDetent::kLarge) {
    // Expand the assistant to Large state by swiping up.
    [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                            DetentIdentifier(initialDetent))]
        performAction:grey_swipeFastInDirection(kGREYDirectionUp)];
    WaitForDetent(AssistantContainerDetent::kLarge);
  }

  // Collapse the assistant to Minimized state by swiping down.
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kAssistantContainerDetentLargeIdentifier)]
      performAction:grey_swipeFastInDirection(kGREYDirectionDown)];
  WaitForDetent(AssistantContainerDetent::kMinimized);

  // Expand the assistant back to Large state by swiping up.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kAssistantContainerDetentMinimizedIdentifier)]
      performAction:grey_swipeFastInDirection(kGREYDirectionUp)];
  WaitForDetent(AssistantContainerDetent::kLarge);
}

// Tests that tapping the grabber cycles the assistant through all its active
// detents. EarlGrey swipes always run to the window edge, so they can't
// reliably stop at the Medium detent.
- (void)testGrabberCyclesDetents {
  OpenCoBrowse(_defaultURL);

  // Wait for the assistant to appear in its default expanded detent.
  AssistantContainerDetent initialDetent = [self defaultExpandedDetent];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
  WaitForDetent(initialDetent);

  if (initialDetent != AssistantContainerDetent::kLarge) {
    TapGrabberAndWaitForDetent(AssistantContainerDetent::kLarge);
  }
  TapGrabberAndWaitForDetent(AssistantContainerDetent::kMinimized);
  TapGrabberAndWaitForDetent(initialDetent);
}

// Tests that the Loaded AIM URL debugger view controller is presented
// correctly when tapping the "AIM Loaded URL" action in the context menu
// under omnibox debugging, and that it can be closed by tapping the Close
// button.
- (void)testLoadedURLDebuggerView {
  OpenCoBrowse(_defaultURL);

  // Wait for the assistant to appear.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];

  // Tap context menu button.
  [[EarlGrey selectElementWithMatcher:
                 grey_accessibilityID(
                     kAssistantAIMContextMenuButtonAccessibilityIdentifier)]
      performAction:grey_tap()];

  // Tap "AIM Loaded URL" from the menu.
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ContextMenuItemWithAccessibilityLabel(
                     @"AIM Loaded URL")] performAction:grey_tap()];

  // Verify that the AIMSRPDebuggerURLViewController view is presented.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:
          grey_accessibilityID(
              kAIMSRPDebuggerURLViewControllerAccessibilityIdentifier)];

  // Verify that the text view is visible and displays some URL.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(
              kAIMSRPDebuggerURLViewControllerTextViewAccessibilityIdentifier)]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Tap the Close button to dismiss it.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(
              kAIMSRPDebuggerURLViewControllerCloseButtonAccessibilityIdentifier)]
      performAction:grey_tap()];

  // Verify that the debugger view is dismissed.
  [[EarlGrey selectElementWithMatcher:
                 grey_accessibilityID(
                     kAIMSRPDebuggerURLViewControllerAccessibilityIdentifier)]
      assertWithMatcher:grey_nil()];
}

// Tests that the loaded AIM URL can be edited in the debugger, and that saving
// the changes updates the URL and triggers a navigation.
- (void)testLoadedURLDebuggerEditing {
  OpenCoBrowse(_defaultURL);

  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];

  // Open the debugger.
  [[EarlGrey selectElementWithMatcher:
                 grey_accessibilityID(
                     kAssistantAIMContextMenuButtonAccessibilityIdentifier)]
      performAction:grey_tap()];
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ContextMenuItemWithAccessibilityLabel(
                     @"AIM Loaded URL")] performAction:grey_tap()];

  // Verify debugger presented.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:
          grey_accessibilityID(
              kAIMSRPDebuggerURLViewControllerAccessibilityIdentifier)];

  // Tap "Edit".
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(
              kAIMSRPDebuggerURLViewControllerEditButtonAccessibilityIdentifier)]
      performAction:grey_tap()];

  // Edit full URL using the test server with localhost hostname to satisfy
  // the IsAimURL check and allow it to load locally.
  GURL editedURL = [self simulatedAimURLForQuery:"editedquery"];
  NSString* editedURLString = base::SysUTF8ToNSString(editedURL.spec());
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(
              kAIMSRPDebuggerURLViewControllerTextViewAccessibilityIdentifier)]
      performAction:grey_replaceText(editedURLString)];

  // Tap "Done".
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(
              kAIMSRPDebuggerURLViewControllerDoneButtonAccessibilityIdentifier)]
      performAction:grey_tap()];

  // Verify debugger dismissed.
  [[EarlGrey selectElementWithMatcher:
                 grey_accessibilityID(
                     kAIMSRPDebuggerURLViewControllerAccessibilityIdentifier)]
      assertWithMatcher:grey_nil()];

  // Open the debugger again to verify the loaded URL was updated.
  [[EarlGrey selectElementWithMatcher:
                 grey_accessibilityID(
                     kAssistantAIMContextMenuButtonAccessibilityIdentifier)]
      performAction:grey_tap()];
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ContextMenuItemWithAccessibilityLabel(
                     @"AIM Loaded URL")] performAction:grey_tap()];

  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:
          grey_accessibilityID(
              kAIMSRPDebuggerURLViewControllerAccessibilityIdentifier)];

  // Verify the full URL displays the updated URL.
  [[EarlGrey
      selectElementWithMatcher:
          grey_allOf(
              grey_accessibilityID(
                  kAIMSRPDebuggerURLViewControllerTextViewAccessibilityIdentifier),
              grey_text(editedURLString), nil)]
      assertWithMatcher:grey_notNil()];

  // Close debugger.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(
              kAIMSRPDebuggerURLViewControllerCloseButtonAccessibilityIdentifier)]
      performAction:grey_tap()];
}

// Tests that when navigating the main browser to a new AIM URL while a session
// is active, the context is updated, so that when returning to a non-AIM tab,
// the updated context is displayed.
- (void)testNavigateInMainBrowserUpdatesCobrowseContext {

  // 1. Navigate to fake aim page A.
  [ChromeEarlGrey loadURL:[self simulatedAimURLForQuery:"pageA"]];
  [ChromeEarlGrey waitForPageToFinishLoading];

  // 2. Open a new tab and navigate to a fake aim page B.
  [ChromeEarlGrey openNewTab];
  [ChromeEarlGrey loadURL:[self simulatedAimURLForQuery:"pageB"]];
  [ChromeEarlGrey waitForPageToFinishLoading];

  // 3. Open cobrowse by tapping on a link in fake aim page B.
  // Context becomes aim page B.
  TapAimLink();
  [ChromeEarlGrey waitForMainTabCount:3];

  // Wait for cobrowse to appear on the new non-AIM tab.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:grey_accessibilityLabel(@"pageB")];

  // 4. Navigate back to fake aim page A.
  // Tab 0 is page A.
  [ChromeEarlGrey selectTabAtIndex:0];
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:CloseButton()];

  // 5. Query a new thing in this fake AIM webpage A.
  [ChromeEarlGrey loadURL:[self simulatedAimURLForQuery:"pageA_updated"]];
  [ChromeEarlGrey waitForPageToFinishLoading];

  // 6. Go back to a tab that is not an AIM page.
  // Tab 2 is the non-AIM page we opened from page B.
  [ChromeEarlGrey selectTabAtIndex:2];

  // 7. Observe that cobrowse is now displaying the context of AIM page A.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:grey_accessibilityLabel(
                                                          @"pageA_updated")];
}

// Tests that an uncommitted JavaScript navigation to an AIM URL from a non-AIM
// page does not overwrite the active Co-browse context.
- (void)testUncommittedAimNavigationDoesNotUpdateCobrowseContext {
  // 1. Open a simulated AIM page and tap a link to start Co-browse with
  // `LegitimateQuery`.
  [ChromeEarlGrey loadURL:[self simulatedAimURLForQuery:"LegitimateQuery"]
              withTimeout:kWaitForNewWebContentTimeout];
  [ChromeEarlGrey waitForPageToFinishLoading];
  TapAimLink();
  [ChromeEarlGrey waitForMainTabCount:2];

  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:grey_accessibilityLabel(
                                                          @"LegitimateQuery")];

  // 2. Open a separate non-AIM tab without an AIM opener and re-show the
  // assistant on it.
  [ChromeEarlGrey openNewTab];
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/page1")
              withTimeout:kWaitForNewWebContentTimeout];
  [ChromeEarlGrey waitForWebStateContainingText:"Content page1"];
  [ChromeEarlGrey selectTabAtIndex:1];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
  [ChromeEarlGrey selectTabAtIndex:2];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:grey_accessibilityLabel(
                                                          @"LegitimateQuery")];

  // 3. Trigger an uncommitted renderer-initiated navigation to an AIM URL
  // (HTTP 204) so the tab stays on `/page1`.
  GURL uncommittedAimURL = self.testServer->GetURL(
      "localhost", "/search?udm=50&q=UnexpectedQuery&mtid=unexpected_mtid&"
                   "mstk=unexpected_mstk&no_content=1");
  NSString* script =
      [NSString stringWithFormat:@"window.location.assign('%s');",
                                 uncommittedAimURL.spec().c_str()];
  [ChromeEarlGrey evaluateJavaScriptForSideEffect:script];

  // `DidStartNavigation` hides the sheet for the provisional AIM navigation,
  // while the HTTP 204 response leaves the tab on `/page1`.
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:CloseButton()];
  [ChromeEarlGrey waitForPageToFinishLoading];
  [ChromeEarlGrey waitForWebStateContainingText:"Content page1"];

  // 4. Navigate to another non-AIM page (no AIM opener) to commit a clean page
  // state, then cold-start the app so a freshly created assistant sheet
  // restores its persisted context from prefs without a fixed delay.
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/page2")
              withTimeout:kWaitForNewWebContentTimeout];
  [ChromeEarlGrey waitForWebStateContainingText:"Content page2"];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];

  [self coldStartApp];

  // If the tab grid is showing, tap the active tab to display it.
  NSError* error = nil;
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          @"GridCellIdentifierPrefix2")]
      assertWithMatcher:grey_sufficientlyVisible()
                  error:&error];
  if (!error) {
    [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                            @"GridCellIdentifierPrefix2")]
        performAction:grey_tap()];
  }

  [ChromeEarlGrey waitForWebStateContainingText:"Content page2"
                                        timeout:kWaitForNewWebContentTimeout];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:grey_accessibilityLabel(
                                                          @"LegitimateQuery")];
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityLabel(@"UnexpectedQuery")]
      assertWithMatcher:grey_nil()];
}

// Tests that the assistant starts in minimized state when the flag is enabled.
// All 3 detents are available in this mode. This test verifies that we start
// in minimized and are not stuck in it.
- (void)testMinimizedStateWhenFlagEnabled {
  OpenCoBrowse(_defaultURL);

  // Wait for the assistant to appear and be visible.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:grey_allOf(CloseButton(),
                                                     grey_sufficientlyVisible(),
                                                     nil)];

  // Verify the assistant is in minimized state.
  WaitForDetent(AssistantContainerDetent::kMinimized);

  // Expand the assistant by swiping up.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kAssistantContainerDetentMinimizedIdentifier)]
      performAction:grey_swipeFastInDirection(kGREYDirectionUp)];

  // Verify the assistant expanded.
  WaitForDetent(AssistantContainerDetent::kLarge);
}

// Tests that the assistant starts in large state when `kAssistantAimLargeState`
// is enabled, while keeping medium available and preserved across re-show.
- (void)testLargeStateWhenFlagEnabled {
  if ([self defaultExpandedDetent] == AssistantContainerDetent::kLarge) {
    EARL_GREY_TEST_SKIPPED(
        @"Assistant already defaults to Large detent in compact height.");
  }

  OpenCoBrowse(_defaultURL);

  // Wait for the assistant to appear and verify it starts in large state.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:grey_allOf(CloseButton(),
                                                     grey_sufficientlyVisible(),
                                                     nil)];
  WaitForDetent(AssistantContainerDetent::kLarge);

  // Cycle via the grabber to verify minimized and medium detents are still
  // available.
  TapGrabberAndWaitForDetent(AssistantContainerDetent::kMinimized);
  TapGrabberAndWaitForDetent(AssistantContainerDetent::kMedium);

  // Hide and re-show the assistant via the Tab Grid and verify `kMedium` is
  // preserved.
  [ChromeEarlGreyUI openTabGrid];
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:grey_accessibilityID(
                                              kTabGridScrollViewIdentifier)];
  [[EarlGrey selectElementWithMatcher:chrome_test_util::TabGridDoneButton()]
      performAction:grey_tap()];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
  WaitForDetent(AssistantContainerDetent::kMedium);
}

- (void)testAssistantPersistsOnBackground {
  OpenCoBrowse(_defaultURL);

  // Wait for the assistant to appear.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];

  // Background and foreground the app.
  [[AppLaunchManager sharedManager] backgroundAndForegroundApp];

  // Verify the assistant is still visible.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
}

- (void)testAssistantDoesNotReappearAfterExplicitClose {
  OpenCoBrowse(_defaultURL);

  // Wait for the assistant to appear.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];

  // Tap the close button.
  [[EarlGrey selectElementWithMatcher:CloseButton()] performAction:grey_tap()];

  // Verify the assistant is dismissed.
  [[EarlGrey selectElementWithMatcher:CloseButton()]
      assertWithMatcher:grey_nil()];

  // Reload the page.
  [ChromeEarlGrey reload];
  [ChromeEarlGrey waitForPageToFinishLoading];

  // Verify the assistant does NOT reappear.
  [[EarlGrey selectElementWithMatcher:CloseButton()]
      assertWithMatcher:grey_nil()];

  // Background and foreground the app.
  [[AppLaunchManager sharedManager] backgroundAndForegroundApp];

  // Verify the assistant does NOT reappear.
  [[EarlGrey selectElementWithMatcher:CloseButton()]
      assertWithMatcher:grey_nil()];
}

// Tests that the Co-browse session (including its specific context and thread
// ID) is persisted across cold starts.
- (void)testAssistantPersistsOnColdStart {

  // 1. Setup a specific context by navigating to a simulated AIM URL.
  [ChromeEarlGrey loadURL:[self simulatedAimURLForQuery:"persisted_query"]
              withTimeout:kWaitForNewWebContentTimeout];
  [ChromeEarlGrey waitForPageToFinishLoading];

  // 2. Open cobrowse by tapping on a link in the fake aim page.
  // This opens a new non-AIM tab (pony.html), which will display the sheet.
  TapAimLink();
  [ChromeEarlGrey waitForMainTabCount:2];

  // Wait for cobrowse to appear and verify the specific query context.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:grey_accessibilityLabel(
                                                          @"persisted_query")];

  // 3. Relaunch the app via clean shutdown so the saved session is restored
  // rather than triggering post-crash safe mode on repeated runs.
  [self coldStartApp];

  // If the tab grid is showing, tap the active tab to display it.
  NSError* error = nil;
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          @"GridCellIdentifierPrefix0")]
      assertWithMatcher:grey_sufficientlyVisible()
                  error:&error];
  if (!error) {
    [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                            @"GridCellIdentifierPrefix0")]
        performAction:grey_tap()];
  }

  // 5. Verify the active non-AIM tab (pony.html) is properly restored.
  [ChromeEarlGrey waitForWebStateContainingText:"pony jokes"];

  // 6. Verify the assistant is still visible AND the context was successfully
  // restored on the active non-AIM tab.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:grey_accessibilityLabel(
                                                          @"persisted_query")];
}

// Tests that the Co-browse assistant is closed when the Start Surface (NTP)
// is opened after the app restarts with an active session.
- (void)testAssistantHiddenOnNTPAfterColdStart {
  if ([ChromeEarlGrey isIPadIdiom]) {
    EARL_GREY_TEST_SKIPPED(
        @"Start surface NTP on cold start is not supported on iPad.");
  }

  // 1. Open Co-browse on a normal URL.
  OpenCoBrowse(_defaultURL);

  // Wait for the assistant to appear.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];

  MakeHomeSurfaceOpenImmediately();

  // 2. Cold start the app. This simulates returning to the app after it was
  // force-closed, which natively triggers the Start Surface NTP to open,
  // terminating the cobrowse session.
  [self coldStartApp];

  [ChromeTestCase removeAnyOpenMenusAndInfoBars];

  // The app will automatically open a Start Surface NTP upon cold start.
  // Wait for the new NTP tab and fake omnibox to appear.
  [ChromeEarlGrey waitForMainTabCount:2];
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:chrome_test_util::FakeOmnibox()];

  // Verify the assistant is NOT visible on the Start Surface NTP.
  [[EarlGrey selectElementWithMatcher:CloseButton()]
      assertWithMatcher:grey_nil()];

  // Switch back to the previous tab to ensure the assistant does NOT reappear
  // because the cobrowse session was terminated.
  [ChromeEarlGrey selectTabAtIndex:0];
  [ChromeEarlGrey waitForPageToFinishLoading];
  [[EarlGrey selectElementWithMatcher:CloseButton()]
      assertWithMatcher:grey_nil()];

  ResetMakeHomeSurfaceOpenImmediately();
}

// Tests that the Co-browse assistant is closed when the Start Surface (NTP)
// is opened after the app is backgrounded and foregrounded after the inactivity
// threshold.
- (void)testAssistantClosedOnStartSurfaceAfterWarmStart {
  if ([ChromeEarlGrey isIPadIdiom]) {
    EARL_GREY_TEST_SKIPPED(
        @"Start surface NTP on warm start is not supported on iPad.");
  }

  OpenCoBrowse(_defaultURL);

  // Wait for the assistant to appear.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];

  MakeHomeSurfaceOpenImmediately();

  // Background and foreground the app. With MakeHomeSurfaceOpenImmediately(),
  // the Start Surface NTP is opened and the cobrowse session is terminated.
  [[AppLaunchManager sharedManager] backgroundAndForegroundApp];

  // Wait for the new NTP tab and fake omnibox to appear.
  [ChromeEarlGrey waitForMainTabCount:2];
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:chrome_test_util::FakeOmnibox()];

  // Verify the assistant is NOT visible on the Start Surface NTP.
  [[EarlGrey selectElementWithMatcher:CloseButton()]
      assertWithMatcher:grey_nil()];

  // Navigate to a normal URL to ensure the assistant does NOT reappear because
  // the cobrowse session was terminated.
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/pony.html")];
  [ChromeEarlGrey waitForPageToFinishLoading];
  [[EarlGrey selectElementWithMatcher:CloseButton()]
      assertWithMatcher:grey_nil()];

  ResetMakeHomeSurfaceOpenImmediately();
}

// Tests that the CoBrowse assistant is only shown in the window where it was
// triggered and not in other windows on iPad.
- (void)testAssistantOnlyInTriggeringWindowOniPad {
  if (![ChromeEarlGrey areMultipleWindowsSupported]) {
    EARL_GREY_TEST_SKIPPED(@"Multiple windows can't be opened.");
  }

  OpenCoBrowse(_defaultURL);

  // Wait for the assistant to appear in the first window.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];

  // Open a second window.
  [ChromeEarlGrey openNewWindow];
  [ChromeEarlGrey waitUntilReadyWindowWithNumber:1];
  [ChromeEarlGrey waitForForegroundWindowCount:2];

  // Scope interactions to the second window.
  [EarlGrey setRootMatcherForSubsequentInteractions:chrome_test_util::
                                                        WindowWithNumber(1)];

  // Load a non-NTP URL in the second window. Use a different URL to make it
  // easier to distinguish windows in screenshots if the test fails.
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/pony.html")
       inWindowWithNumber:1];

  // Verify the assistant is NOT visible in the new window. Disable
  // synchronization to prevent EarlGrey from timing out if continuous web or
  // layout animations are running.
  [[GREYConfiguration sharedConfiguration]
          setValue:@NO
      forConfigKey:kGREYConfigKeySynchronizationEnabled];

  [[EarlGrey selectElementWithMatcher:CloseButton()]
      assertWithMatcher:grey_nil()];

  [[GREYConfiguration sharedConfiguration]
          setValue:@YES
      forConfigKey:kGREYConfigKeySynchronizationEnabled];

  // Reset scope to the first window.
  [EarlGrey setRootMatcherForSubsequentInteractions:chrome_test_util::
                                                        WindowWithNumber(0)];

  // Close the second window.
  [ChromeEarlGrey closeWindowWithNumber:1];
  [ChromeEarlGrey waitForForegroundWindowCount:1];

  // Verify the assistant is still visible in the first window.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
}

// Tests that when the assistant detent is changed (e.g., to minimized),
// this detent persists when switching to the tab grid and selecting another
// tab.
- (void)testAssistantDetentPersistsAcrossTabs {
  // 1. Load a page in the first tab.
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/pony.html")];
  [ChromeEarlGrey waitForPageToFinishLoading];

  // 2. Open a second tab and start Co-browse.
  [ChromeEarlGrey openNewTab];
  OpenCoBrowse(_defaultURL);

  // Wait for Assistant to appear in its default expanded state.
  AssistantContainerDetent initialDetent = [self defaultExpandedDetent];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
  WaitForDetent(initialDetent);

  // 3. Switch to minimized.
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          DetentIdentifier(initialDetent))]
      performAction:grey_swipeFastInDirection(kGREYDirectionDown)];
  WaitForDetent(AssistantContainerDetent::kMinimized);

  // 4. Go to tab grid, check no cobrowse.
  [ChromeEarlGreyUI openTabGrid];
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:grey_accessibilityID(
                                              kTabGridScrollViewIdentifier)];
  [[EarlGrey selectElementWithMatcher:CloseButton()]
      assertWithMatcher:grey_nil()];

  // 5. Go to another tab (the first tab at index 0).
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          @"GridCellIdentifierPrefix0")]
      performAction:grey_tap()];
  [ChromeEarlGrey waitForWebStateContainingText:"pony"];

  // 6. Check cobrowse is here and minimized.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
  WaitForDetent(AssistantContainerDetent::kMinimized);
}

// Tests that when the assistant is closed (killed) and reopened,
// it starts in the default detent rather than the last used detent.
- (void)testReopenAssistantStartsInDefaultDetent {
  // 1. Open Co-browse.
  OpenCoBrowse(_defaultURL);

  // Wait for Assistant to appear in its default expanded state.
  AssistantContainerDetent defaultDetent = [self defaultExpandedDetent];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
  WaitForDetent(defaultDetent);

  // 2. Collapse to Minimized state.
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          DetentIdentifier(defaultDetent))]
      performAction:grey_swipeFastInDirection(kGREYDirectionDown)];
  WaitForDetent(AssistantContainerDetent::kMinimized);

  // 3. Close the assistant explicitly (killing it).
  [[EarlGrey selectElementWithMatcher:CloseButton()] performAction:grey_tap()];
  [[EarlGrey selectElementWithMatcher:CloseButton()]
      assertWithMatcher:grey_nil()];

  // Wait for the snackbar to appear.
  id<GREYMatcher> snackbarMatcher = chrome_test_util::SnackbarViewMatcher();
  [ChromeEarlGrey testUIElementAppearanceWithMatcher:snackbarMatcher];
  // Tap the snackbar to make it disappear.
  [[EarlGrey selectElementWithMatcher:snackbarMatcher]
      performAction:grey_tap()];

  // 4. Reopen Co-browse.
  OpenCoBrowse(_defaultURL);

  // 5. Verify it starts in the default detent rather than the last used detent.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
  WaitForDetent(defaultDetent);
}

// Tests that Co-browse Assistant is hidden when toolbars are hidden.
- (void)testCobrowseHidesWhenToolbarsHide {
  OpenCoBrowse(self.testServer->GetURL("/tall_page.html"));

  // Wait for the assistant to appear.
  AssistantContainerDetent initialDetent = [self defaultExpandedDetent];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
  WaitForDetent(initialDetent);

  // Minimize the Assistant so the Main page is exposed and can be scrolled.
  [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                          DetentIdentifier(initialDetent))]
      performAction:grey_swipeFastInDirection(kGREYDirectionDown)];
  // Wait for the minimized detent.
  WaitForDetent(AssistantContainerDetent::kMinimized);

  // Scroll down on the Main page to hide the toolbar. We start the swipe from
  // the middle of the screen to avoid accidentally swiping up on the bottom
  // toolbar, which would open the Tab Grid.
  [[EarlGrey selectElementWithMatcher:MainWebStateScrollView()]
      performAction:grey_swipeSlowInDirectionWithStartPoint(kGREYDirectionUp,
                                                            0.5, 0.5)];

  // Verify that the toolbar is hidden.
  [ChromeEarlGreyUI waitForToolbarVisible:NO];

  // Verify that Co-browse is no longer visible.
  [[EarlGrey selectElementWithMatcher:CloseButton()]
      assertWithMatcher:grey_not(grey_sufficientlyVisible())];

  // Scroll up on the Main page to show the toolbar again.
  [[EarlGrey selectElementWithMatcher:MainWebStateScrollView()]
      performAction:grey_swipeFastInDirection(kGREYDirectionDown)];

  // Verify that the toolbar is visible.
  [ChromeEarlGreyUI waitForToolbarVisible:YES];

  // Verify that Co-browse is visible again.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:grey_allOf(CloseButton(),
                                                     grey_sufficientlyVisible(),
                                                     nil)];
}

// Tests that pressing Return in the composebox text view does not send the
// query and Shift+Return adds a newline.
- (void)testComposeboxReturnKeys {

  OpenCoBrowse(_defaultURL);

  // Wait for the assistant to appear.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];

  // Locate the composebox text input and focus it.
  id<GREYMatcher> composeboxInput = chrome_test_util::Omnibox();
  [[EarlGrey selectElementWithMatcher:composeboxInput]
      performAction:grey_tap()];

  // Type some text using simulated physical keyboard events.
  [ChromeEarlGrey simulatePhysicalKeyboardEvent:@"line 1" flags:0];

  // Spin the run loop to allow the async keyboard events to process.
  base::test::ios::SpinRunLoopWithMinDelay(base::Seconds(1));

  // Press Shift+Return.
  [ChromeEarlGrey simulatePhysicalKeyboardEvent:@"\r" flags:UIKeyModifierShift];

  // Type more text.
  [ChromeEarlGrey simulatePhysicalKeyboardEvent:@"line 2" flags:0];

  // Spin the run loop to allow the async keyboard events to process.
  base::test::ios::SpinRunLoopWithMinDelay(base::Seconds(1));

  // Verify that the text now contains a newline.
  [[EarlGrey selectElementWithMatcher:composeboxInput]
      assertWithMatcher:OmniboxText("line 1\nline 2")];

  // Press Cmd+Return.
  [ChromeEarlGrey simulatePhysicalKeyboardEvent:@"\r"
                                          flags:UIKeyModifierCommand];

  // Verify that the text is still the same (Cmd+Return did nothing).
  [[EarlGrey selectElementWithMatcher:composeboxInput]
      assertWithMatcher:OmniboxText("line 1\nline 2")];

  // Now press Return (without shift) to send the query.
  [ChromeEarlGrey simulatePhysicalKeyboardEvent:@"\r" flags:0];

  // Verify that the query is not sending (e.g. the text not is cleared).
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:grey_allOf(
                                              composeboxInput,
                                              OmniboxText("line 1\nline 2\n"),
                                              nil)];
}

// Tests that the cobrowse input plate is hidden when the plus menu bottom sheet
// is opened, and reshown after it is dismissed.
- (void)testInputPlateHiddenOnPlusMenu {

  OpenCoBrowse(_defaultURL);

  // Wait for the assistant to appear.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
  WaitForDetent([self defaultExpandedDetent]);

  // Verify that the cobrowse input plate is visible.
  id<GREYMatcher> inputPlate =
      grey_accessibilityID(kComposeboxAccessibilityIdentifier);
  [[EarlGrey selectElementWithMatcher:inputPlate]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Focus the cobrowse input plate by tapping it.
  [[EarlGrey selectElementWithMatcher:inputPlate] performAction:grey_tap()];
  WaitForDetent(AssistantContainerDetent::kLarge);

  // Wait for the plus button to appear.
  id<GREYMatcher> plusButton =
      grey_accessibilityID(kComposeboxPlusButtonAccessibilityIdentifier);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:plusButton];

  // Tap on the plus button to open the menu.
  [[EarlGrey selectElementWithMatcher:plusButton] performAction:grey_tap()];

  // Wait for the plus menu to appear.
  id<GREYMatcher> menuOption =
      grey_accessibilityID(kComposeboxSelectTabsActionAccessibilityIdentifier);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:menuOption];

  // Verify that the cobrowse input plate is hidden.
  [[EarlGrey selectElementWithMatcher:inputPlate]
      assertWithMatcher:grey_notVisible()];

  // Dismiss the bottom sheet menu by swiping it down.
  [[EarlGrey selectElementWithMatcher:menuOption]
      performAction:grey_swipeFastInDirection(kGREYDirectionDown)];

  // Wait for the menu to disappear.
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:menuOption];

  // Verify that the cobrowse input plate is visible again.
  [[EarlGrey selectElementWithMatcher:inputPlate]
      assertWithMatcher:grey_sufficientlyVisible()];
}

// Tests that focusing the Cobrowse input plate automatically attaches the
// active tab.
- (void)testCobrowseAutoAttachesActiveTabWhenTyping {
  // 1. Open Co-browse. This loads /echo and opens the Assistant.
  OpenCoBrowse(_defaultURL);

  // Wait for the assistant to appear.
  AssistantContainerDetent initialDetent = [self defaultExpandedDetent];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
  WaitForDetent(initialDetent);

  // Opening Co-browse submits from the main composebox. Wait for its keyboard
  // to be dismissed before focusing the Cobrowse omnibox.
  [ChromeEarlGrey waitForKeyboardToDisappear];

  // 2. Focus the input plate inside the Cobrowse assistant.
  // We match the omnibox inside the Assistant container.
  id<GREYMatcher> cobrowseOmnibox = grey_allOf(
      chrome_test_util::Omnibox(),
      grey_ancestor(grey_accessibilityID(DetentIdentifier(initialDetent))),
      nil);

  [[EarlGrey selectElementWithMatcher:cobrowseOmnibox]
      performAction:grey_tap()];

  // 3. Verify that the auto-attached tab appears in the Cobrowse tabs
  // accordion. Don't wait for the large detent: the sheet only expands when the
  // software keyboard shows, and simulated physical keyboard events from
  // earlier tests on the same simulator can keep it hidden.
  id<GREYMatcher> cobrowseTabsAccordion = grey_allOf(
      grey_accessibilityID(kComposeboxTabsAccordionAccessibilityIdentifier),
      grey_ancestor(grey_kindOfClassName(@"AssistantContainerView")),
      grey_sufficientlyVisible(), nil);

  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:cobrowseTabsAccordion];
}

- (void)testAssistantVisibleAfterOpeningLinkInNewTab {

  OpenCoBrowse(_defaultURL);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];

  // Inject a link with target="_blank" and tap it to bypass the popup blocker
  // and trigger the New Tab + Navigation sequentially on the main thread,
  // bypassing EarlGrey's manual openNewTab synchronization.
  NSString* linkHTML =
      [NSString stringWithFormat:
                    @"<a id='test_link' href='%s' target='_blank'>Click Me</a>",
                    self.testServer->GetURL("/pony.html").spec().c_str()];
  NSString* injectScript = [NSString
      stringWithFormat:@"document.body.innerHTML += \"%@\";", linkHTML];
  [ChromeEarlGrey evaluateJavaScriptForSideEffect:injectScript];

  // Tap the link to open the new tab.
  [ChromeEarlGrey tapWebStateElementWithID:@"test_link"];

  // Wait for the new tab to become active.
  [ChromeEarlGrey waitForMainTabCount:2];
  [ChromeEarlGrey waitForPageToFinishLoading];

  [[EarlGrey selectElementWithMatcher:CloseButton()]
      assertWithMatcher:grey_sufficientlyVisible()];
}

// Tests that when a new tab is opened from an eligible AIM page while no
// session is active, and the enable flag is disabled (default), the assistant
// is NOT shown.
- (void)testNewTabFromAimSRPDoesNotTriggerCobrowseWhenFlagDisabled {

  // Navigate the main browser to a simulated AIM URL.
  [ChromeEarlGrey loadURL:self.testServer->GetURL(
                              "localhost", "/search?udm=50&q=HelloWorld")];
  [ChromeEarlGrey waitForPageToFinishLoading];

  // Tap a link on the simulated AIM page that opens in a new tab.
  TapAimLink();

  // Wait for the new tab to open.
  [ChromeEarlGrey waitForMainTabCount:2];
  [ChromeEarlGrey waitForPageToFinishLoading];

  // Verify the assistant is NOT visible.
  [[EarlGrey selectElementWithMatcher:CloseButton()]
      assertWithMatcher:grey_nil()];
}

// Tests that Co-browse cannot be opened in incognito tabs.
- (void)testIncognitoDoesNotOpenCobrowse {

  [ChromeEarlGrey openNewIncognitoTab];

  OpenCoBrowse(_defaultURL);

  // Verify the assistant is NOT visible.
  [[EarlGrey selectElementWithMatcher:CloseButton()]
      assertWithMatcher:grey_nil()];

  // Verify the tab navigated away from the current page.
  [ChromeEarlGrey waitForPageToFinishLoading];
  GREYAssertNotEqual(
      [ChromeEarlGrey webStateVisibleURL], _defaultURL,
      @"Tab should have navigated away instead of staying on the current page");
}

// Tests that focusing the Co-browse input plate auto-attaches the current tab,
// and when navigating to a new URL while minimized, re-expanding and focusing
// the input plate updates the auto-attached tab to the new page.
- (void)testCobrowseAutoAttachesCurrentTabAfterNavigation {
  // 1. Open Co-browse on Tab A (/pony.html).
  OpenCoBrowse(self.testServer->GetURL(kPonyPagePath));

  // Wait for the assistant to appear in its default expanded detent.
  AssistantContainerDetent initialDetent = [self defaultExpandedDetent];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
  WaitForDetent(initialDetent);

  // 2. Focus the input plate inside the Cobrowse assistant to expand to Large
  // and trigger auto-attachment of the active tab.
  id<GREYMatcher> cobrowseOmniboxInitial = grey_allOf(
      chrome_test_util::Omnibox(),
      grey_ancestor(grey_accessibilityID(DetentIdentifier(initialDetent))),
      nil);
  [[EarlGrey selectElementWithMatcher:cobrowseOmniboxInitial]
      performAction:grey_tap()];
  WaitForDetent(AssistantContainerDetent::kLarge);

  // Verify that pony.html is auto-attached.
  VerifySharedTabs(@[ kPonyPageTitle ], @[],
                   /*dismissAfterVerification=*/YES);

  // 3. Minimize the assistant container.
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kAssistantContainerDetentLargeIdentifier)]
      performAction:grey_swipeFastInDirection(kGREYDirectionDown)];
  WaitForDetent(AssistantContainerDetent::kMinimized);

  // 4. Navigate the main browser to Tab B (/chromium_logo_page.html).
  [ChromeEarlGrey loadURL:self.testServer->GetURL(kChromiumLogoPagePath)];
  [ChromeEarlGrey waitForPageToFinishLoading];

  // 5. Re-expand the assistant container to Large.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kAssistantContainerDetentMinimizedIdentifier)]
      performAction:grey_swipeFastInDirection(kGREYDirectionUp)];
  WaitForDetent(AssistantContainerDetent::kLarge);

  // Focus the input plate in Large to ensure it's active and unhides the plus
  // button.
  id<GREYMatcher> cobrowseOmniboxLarge = grey_allOf(
      chrome_test_util::Omnibox(),
      grey_ancestor(
          grey_accessibilityID(kAssistantContainerDetentLargeIdentifier)),
      nil);
  [[EarlGrey selectElementWithMatcher:cobrowseOmniboxLarge]
      performAction:grey_tap()];

  // 6. Verify that only chromium_logo_page.html is shared and pony.html was
  // replaced.
  VerifySharedTabs(@[ kChromiumLogoPageTitle ], @[ kPonyPageTitle ],
                   /*dismissAfterVerification=*/YES);
}

// Tests that focusing the Co-browse input plate auto-attaches the current tab,
// and after sending a query (interacting with the page), navigating to a new
// URL preserves the previously shared tab while auto-attaching the new page.
- (void)testCobrowsePreservesAutoAttachedTabAfterSendingQueryAndNavigation {
  // 1. Open Co-browse on Tab A (/pony.html).
  OpenCoBrowse(self.testServer->GetURL(kPonyPagePath));

  // Wait for the assistant to appear in its default expanded detent.
  AssistantContainerDetent initialDetent = [self defaultExpandedDetent];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
  WaitForDetent(initialDetent);

  // 2. Focus the input plate inside the Cobrowse assistant to expand to Large
  // and trigger auto-attachment of the active tab.
  id<GREYMatcher> cobrowseOmniboxInitial = grey_allOf(
      chrome_test_util::Omnibox(),
      grey_ancestor(grey_accessibilityID(DetentIdentifier(initialDetent))),
      nil);
  [[EarlGrey selectElementWithMatcher:cobrowseOmniboxInitial]
      performAction:grey_tap()];
  WaitForDetent(AssistantContainerDetent::kLarge);

  // Verify that pony.html is auto-attached.
  VerifySharedTabs(@[ kPonyPageTitle ], @[],
                   /*dismissAfterVerification=*/YES);

  // 3. Send a followup query in Large detent to interact with Tab A.
  id<GREYMatcher> cobrowseOmniboxLarge = grey_allOf(
      chrome_test_util::Omnibox(),
      grey_ancestor(
          grey_accessibilityID(kAssistantContainerDetentLargeIdentifier)),
      nil);
  [[EarlGrey selectElementWithMatcher:cobrowseOmniboxLarge]
      performAction:grey_tap()];
  [ChromeEarlGreyUI replaceTextInOmnibox:@"Explain this page"];

  id<GREYMatcher> sendButton = grey_allOf(
      grey_accessibilityID(kComposeboxSendButtonAccessibilityIdentifier),
      grey_ancestor(
          grey_accessibilityID(kAssistantContainerDetentLargeIdentifier)),
      grey_sufficientlyVisible(), nil);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:sendButton];
  [[EarlGrey selectElementWithMatcher:sendButton] performAction:grey_tap()];

  // 4. Minimize the assistant container.
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kAssistantContainerDetentLargeIdentifier)]
      performAction:grey_swipeFastInDirection(kGREYDirectionDown)];
  WaitForDetent(AssistantContainerDetent::kMinimized);

  // 5. Open a new tab (Tab B) and navigate to /chromium_logo_page.html.
  [ChromeEarlGrey openNewTab];
  [ChromeEarlGrey loadURL:self.testServer->GetURL(kChromiumLogoPagePath)];
  [ChromeEarlGrey waitForPageToFinishLoading];

  // 6. Re-expand the assistant container to Large.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kAssistantContainerDetentMinimizedIdentifier)]
      performAction:grey_swipeFastInDirection(kGREYDirectionUp)];
  WaitForDetent(AssistantContainerDetent::kLarge);

  // Focus the input plate in Large to ensure it's active and unhides the plus
  // button.
  [[EarlGrey selectElementWithMatcher:cobrowseOmniboxLarge]
      performAction:grey_tap()];

  // 7. Verify that BOTH pony.html (preserved from previous turn) and
  // chromium_logo_page.html (newly auto-attached) are shared.
  VerifySharedTabs(@[ kPonyPageTitle, kChromiumLogoPageTitle ], @[],
                   /*dismissAfterVerification=*/YES);
}

// Tests that after sending a follow-up query in Co-browse, navigating to a new
// URL in the SAME tab removes the previous page from Shared Tabs and
// re-focusing the Co-browse omnibox auto-attaches only the new page.
- (void)testCobrowseFollowUpAfterSameTabNavigation {
  // 1. Open Co-browse on Tab A (/pony.html).
  OpenCoBrowse(self.testServer->GetURL(kPonyPagePath));

  // Wait for the assistant to appear in its default expanded detent.
  AssistantContainerDetent initialDetent = [self defaultExpandedDetent];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
  WaitForDetent(initialDetent);

  // 2. Focus the input plate inside the Cobrowse assistant to expand to Large
  // and trigger auto-attachment of the active tab.
  id<GREYMatcher> cobrowseOmniboxInitial = grey_allOf(
      chrome_test_util::Omnibox(),
      grey_ancestor(grey_accessibilityID(DetentIdentifier(initialDetent))),
      nil);
  [[EarlGrey selectElementWithMatcher:cobrowseOmniboxInitial]
      performAction:grey_tap()];
  WaitForDetent(AssistantContainerDetent::kLarge);

  // Verify that pony.html is auto-attached.
  VerifySharedTabs(@[ kPonyPageTitle ], @[],
                   /*dismissAfterVerification=*/YES);

  // 3. Send a followup query in Large detent to interact with Tab A.
  id<GREYMatcher> cobrowseOmniboxLarge = grey_allOf(
      chrome_test_util::Omnibox(),
      grey_ancestor(
          grey_accessibilityID(kAssistantContainerDetentLargeIdentifier)),
      nil);
  [[EarlGrey selectElementWithMatcher:cobrowseOmniboxLarge]
      performAction:grey_tap()];
  [ChromeEarlGreyUI replaceTextInOmnibox:@"Explain this page"];

  id<GREYMatcher> sendButton = grey_allOf(
      grey_accessibilityID(kComposeboxSendButtonAccessibilityIdentifier),
      grey_ancestor(
          grey_accessibilityID(kAssistantContainerDetentLargeIdentifier)),
      grey_sufficientlyVisible(), nil);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:sendButton];
  [[EarlGrey selectElementWithMatcher:sendButton] performAction:grey_tap()];

  // 4. Minimize the assistant container.
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kAssistantContainerDetentLargeIdentifier)]
      performAction:grey_swipeFastInDirection(kGREYDirectionDown)];
  WaitForDetent(AssistantContainerDetent::kMinimized);

  // 5. Navigate to a new URL (/chromium_logo_page.html) in the SAME tab.
  [ChromeEarlGrey loadURL:self.testServer->GetURL(kChromiumLogoPagePath)];
  [ChromeEarlGrey waitForPageToFinishLoading];

  // 6. Re-expand the assistant container to Large and focus the input plate.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kAssistantContainerDetentMinimizedIdentifier)]
      performAction:grey_swipeFastInDirection(kGREYDirectionUp)];
  WaitForDetent(AssistantContainerDetent::kLarge);

  [[EarlGrey selectElementWithMatcher:cobrowseOmniboxLarge]
      performAction:grey_tap()];

  // 7. Verify that pony.html (navigated away) was removed and only
  // chromium_logo_page.html (newly auto-attached from the same tab) is shared.
  VerifySharedTabs(@[ kChromiumLogoPageTitle ], @[ kPonyPageTitle ],
                   /*dismissAfterVerification=*/YES);
}

// Tests that removing an auto-attached tab prevents it from being automatically
// re-added when refocusing the Co-browse omnibox, and that navigating to a new
// URL allows the new page to be auto-attached.
- (void)testCobrowseRemovedTabStaysRemovedAfterRefocusingOrQuery {
  // 1. Open Co-browse on Tab A (/pony.html).
  OpenCoBrowse(self.testServer->GetURL(kPonyPagePath));

  // Wait for the assistant to appear in its default expanded detent.
  AssistantContainerDetent initialDetent = [self defaultExpandedDetent];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
  WaitForDetent(initialDetent);

  // 2. Focus the input plate inside the Cobrowse assistant to expand to Large
  // and trigger auto-attachment of the active tab.
  id<GREYMatcher> cobrowseOmniboxInitial = grey_allOf(
      chrome_test_util::Omnibox(),
      grey_ancestor(grey_accessibilityID(DetentIdentifier(initialDetent))),
      nil);
  [[EarlGrey selectElementWithMatcher:cobrowseOmniboxInitial]
      performAction:grey_tap()];
  WaitForDetent(AssistantContainerDetent::kLarge);

  // 3. Verify that pony.html was auto-attached by removing it from the Shared
  // Tabs sheet (which asserts its presence before removal).
  RemoveSharedTab(kPonyPageTitle);

  // 4. Focus the input plate again in Large detent.
  id<GREYMatcher> cobrowseOmniboxLarge = grey_allOf(
      chrome_test_util::Omnibox(),
      grey_ancestor(
          grey_accessibilityID(kAssistantContainerDetentLargeIdentifier)),
      nil);
  [[EarlGrey selectElementWithMatcher:cobrowseOmniboxLarge]
      performAction:grey_tap()];

  // 5. Verify that pony.html was NOT automatically re-added.
  VerifySharedTabs(@[], @[ kPonyPageTitle ],
                   /*dismissAfterVerification=*/YES);

  // 6. Explicitly re-add pony.html manually via the Tab Picker. Refocus the
  // input plate first so the plus button is unhidden if dismissing the plus
  // menu resigned first responder.
  [[EarlGrey selectElementWithMatcher:cobrowseOmniboxLarge]
      performAction:grey_tap()];
  OpenComposeboxTabPicker();
  SelectTabInTabPickerWithTitle(kPonyPageTitle);
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::NavigationBarDoneButton()]
      performAction:grey_tap()];
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:
                      grey_accessibilityID(
                          kTabPickerCollectionViewAccessibilityIdentifier)];

  // 7. Verify that pony.html IS attached now that it was manually selected.
  VerifySharedTabs(@[ kPonyPageTitle ], @[],
                   /*dismissAfterVerification=*/YES);

  // 8. Remove pony.html again to verify navigation behavior.
  RemoveSharedTab(kPonyPageTitle);

  // 9. Minimize the assistant container.
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kAssistantContainerDetentLargeIdentifier)]
      performAction:grey_swipeFastInDirection(kGREYDirectionDown)];
  WaitForDetent(AssistantContainerDetent::kMinimized);

  // 10. Navigate the main browser to Tab B (/chromium_logo_page.html).
  [ChromeEarlGrey loadURL:self.testServer->GetURL(kChromiumLogoPagePath)];
  [ChromeEarlGrey waitForPageToFinishLoading];

  // 11. Re-expand the assistant container to Large and focus the input plate.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kAssistantContainerDetentMinimizedIdentifier)]
      performAction:grey_swipeFastInDirection(kGREYDirectionUp)];
  WaitForDetent(AssistantContainerDetent::kLarge);

  [[EarlGrey selectElementWithMatcher:cobrowseOmniboxLarge]
      performAction:grey_tap()];

  // 12. Verify that chromium_logo_page.html IS auto-attached and pony.html is
  // still absent.
  VerifySharedTabs(@[ kChromiumLogoPageTitle ], @[ kPonyPageTitle ],
                   /*dismissAfterVerification=*/YES);
}

// Tests that navigating to an ineligible chrome:// URL in the main browser
// does not auto-attach the tab and removes any previously auto-attached item
// without showing an error snackbar.
- (void)testCobrowseNavigatingToChromeURLDoesNotAutoAttach {
  // 1. Open Co-browse on Tab A (/pony.html).
  OpenCoBrowse(self.testServer->GetURL(kPonyPagePath));

  // Wait for the assistant to appear in its default expanded detent.
  AssistantContainerDetent initialDetent = [self defaultExpandedDetent];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
  WaitForDetent(initialDetent);

  // 2. Focus the input plate inside the Cobrowse assistant to expand to Large
  // and trigger auto-attachment of the active tab.
  id<GREYMatcher> cobrowseOmniboxInitial = grey_allOf(
      chrome_test_util::Omnibox(),
      grey_ancestor(grey_accessibilityID(DetentIdentifier(initialDetent))),
      nil);
  [[EarlGrey selectElementWithMatcher:cobrowseOmniboxInitial]
      performAction:grey_tap()];
  WaitForDetent(AssistantContainerDetent::kLarge);

  // 3. Verify that pony.html was auto-attached.
  VerifySharedTabs(@[ kPonyPageTitle ], @[],
                   /*dismissAfterVerification=*/YES);

  // 4. Minimize the assistant container.
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kAssistantContainerDetentLargeIdentifier)]
      performAction:grey_swipeFastInDirection(kGREYDirectionDown)];
  WaitForDetent(AssistantContainerDetent::kMinimized);

  // 5. Navigate the main browser to chrome://version (an ineligible URL).
  [ChromeEarlGrey loadURL:GURL("chrome://version")];
  [ChromeEarlGrey waitForPageToFinishLoading];

  // 6. Re-expand the assistant container to Large and focus the input plate.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kAssistantContainerDetentMinimizedIdentifier)]
      performAction:grey_swipeFastInDirection(kGREYDirectionUp)];
  WaitForDetent(AssistantContainerDetent::kLarge);

  id<GREYMatcher> cobrowseOmniboxLarge = grey_allOf(
      chrome_test_util::Omnibox(),
      grey_ancestor(
          grey_accessibilityID(kAssistantContainerDetentLargeIdentifier)),
      nil);
  [[EarlGrey selectElementWithMatcher:cobrowseOmniboxLarge]
      performAction:grey_tap()];

  // 7. Assert that no error snackbar is visible upon focusing the input plate.
  [[EarlGrey selectElementWithMatcher:chrome_test_util::SnackbarViewMatcher()]
      assertWithMatcher:grey_nil()];

  // 8. Verify that no tabs are auto-attached (pony.html was removed and
  // chrome://version was not attached).
  VerifySharedTabs(@[], @[ kPonyPageTitle ],
                   /*dismissAfterVerification=*/YES);
}

// Sets up `MetricsAppInterface`'s histogram tester and registers a teardown
// block to release it even if the test fails early.
- (void)setupHistogramTester {
  GREYAssertNil([MetricsAppInterface setupHistogramTester],
                @"Cannot setup histogram tester.");
  [self addTeardownBlock:^{
    GREYAssertNil([MetricsAppInterface releaseHistogramTester],
                  @"Cannot release histogram tester.");
  }];
}

// Tests that navigating to a new webpage closes the assistant and records
// dismissal and reopen metrics when `kEphemeralBottomSheet` is enabled.
- (void)testEphemeralAssistantClosesOnNavigation {
  [self setupHistogramTester];
  OpenCoBrowse(_defaultURL);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];

  [ChromeEarlGrey loadURL:self.testServer->GetURL(kPonyPagePath)];
  [ChromeEarlGrey waitForPageToFinishLoading];

  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:CloseButton()];
  ExpectUniqueHistogramSample(
      kAssistantAimDismissalReasonHistogram,
      static_cast<int>(AssistantAimDismissalReason::kWebpageNavigation), 1);
  ExpectUniqueHistogramSample(
      kAssistantAimDetentAtDismissalHistogram,
      DetentHistogramBucket([self defaultExpandedDetent]), 1);
  ExpectTotalHistogramCount(
      kAssistantAimTimeToReopenAfterAutoDismissalHistogram, 0);

  // Reopening the assistant immediately after an automatic dismissal records
  // both overall and `.Navigation` `TimeToReopenAfterAutoDismissal`.
  OpenCoBrowse(self.testServer->GetURL(kPonyPagePath));
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
  ExpectTotalHistogramCount(
      kAssistantAimTimeToReopenAfterAutoDismissalHistogram, 1);
  ExpectTotalHistogramCount(
      kAssistantAimTimeToReopenAfterAutoDismissalNavigationHistogram, 1);
}

// Tests that reloading the webpage closes the assistant and records dismissal
// metrics when `kEphemeralBottomSheet` is enabled.
- (void)testEphemeralAssistantClosesOnReload {
  [self setupHistogramTester];
  OpenCoBrowse(_defaultURL);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];

  [ChromeEarlGrey reload];
  [ChromeEarlGrey waitForPageToFinishLoading];

  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:CloseButton()];
  ExpectUniqueHistogramSample(
      kAssistantAimDismissalReasonHistogram,
      static_cast<int>(AssistantAimDismissalReason::kWebpageReload), 1);
  ExpectUniqueHistogramSample(
      kAssistantAimDetentAtDismissalHistogram,
      DetentHistogramBucket([self defaultExpandedDetent]), 1);
}

// Tests that a same-document navigation (e.g., an anchor jump) keeps the
// assistant open and records a preserved-event metric when
// `kEphemeralBottomSheet` is enabled.
- (void)testEphemeralAssistantStaysOpenOnSameDocumentNavigation {
  [self setupHistogramTester];
  OpenCoBrowse(_defaultURL);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];

  [ChromeEarlGrey
      evaluateJavaScriptForSideEffect:@"window.location.hash = 'section1';"];
  [ChromeEarlGrey
      waitForWebStateVisibleURL:self.testServer->GetURL("/echo#section1")];

  [[EarlGrey selectElementWithMatcher:CloseButton()]
      assertWithMatcher:grey_sufficientlyVisible()];
  ExpectUniqueHistogramSample(
      kAssistantAimEphemeralPreservedEventHistogram,
      static_cast<int>(
          AssistantAimEphemeralPreservedEvent::kSameDocumentNavigation),
      1);
  ExpectTotalHistogramCount(kAssistantAimDismissalReasonHistogram, 0);
}

// Tests that a `history.pushState` same-document navigation keeps the assistant
// open and records a preserved-event metric when `kEphemeralBottomSheet` is
// enabled.
- (void)testEphemeralAssistantStaysOpenOnPushState {
  [self setupHistogramTester];
  OpenCoBrowse(_defaultURL);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];

  [ChromeEarlGrey evaluateJavaScriptForSideEffect:
                      @"history.pushState({}, '', '/echo?pushed');"];
  [ChromeEarlGrey
      waitForWebStateVisibleURL:self.testServer->GetURL("/echo?pushed")];

  [[EarlGrey selectElementWithMatcher:CloseButton()]
      assertWithMatcher:grey_sufficientlyVisible()];
  ExpectUniqueHistogramSample(
      kAssistantAimEphemeralPreservedEventHistogram,
      static_cast<int>(
          AssistantAimEphemeralPreservedEvent::kSameDocumentNavigation),
      1);
  ExpectTotalHistogramCount(kAssistantAimDismissalReasonHistogram, 0);
}

// Tests that a `history.replaceState` same-document navigation keeps the
// assistant open and records a preserved-event metric when
// `kEphemeralBottomSheet` is enabled.
- (void)testEphemeralAssistantStaysOpenOnReplaceState {
  [self setupHistogramTester];
  OpenCoBrowse(_defaultURL);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];

  [ChromeEarlGrey evaluateJavaScriptForSideEffect:
                      @"history.replaceState({}, '', '/echo?replaced');"];
  [ChromeEarlGrey
      waitForWebStateVisibleURL:self.testServer->GetURL("/echo?replaced")];

  [[EarlGrey selectElementWithMatcher:CloseButton()]
      assertWithMatcher:grey_sufficientlyVisible()];
  ExpectUniqueHistogramSample(
      kAssistantAimEphemeralPreservedEventHistogram,
      static_cast<int>(
          AssistantAimEphemeralPreservedEvent::kSameDocumentNavigation),
      1);
  ExpectTotalHistogramCount(kAssistantAimDismissalReasonHistogram, 0);
}

// Tests that backgrounding and foregrounding the app keeps the assistant open
// and records `kAppBackgrounded` without terminating the session when
// `kEphemeralBottomSheet` is enabled.
- (void)testEphemeralAssistantStaysOpenOnBackground {
  [self setupHistogramTester];
  OpenCoBrowse(self.defaultURL);
  AssistantContainerDetent initialDetent = [self defaultExpandedDetent];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
  WaitForDetent(initialDetent);

  [[AppLaunchManager sharedManager] backgroundAndForegroundApp];

  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:grey_allOf(CloseButton(),
                                                     grey_sufficientlyVisible(),
                                                     nil)];
  WaitForDetent(initialDetent);
  ExpectUniqueHistogramSample(
      kAssistantAimEphemeralPreservedEventHistogram,
      static_cast<int>(AssistantAimEphemeralPreservedEvent::kAppBackgrounded),
      1);
  ExpectTotalHistogramCount(kAssistantAimDismissalReasonHistogram, 0);
}

// Tests that clicking a link inside the bottom sheet opens the link in a new
// tab, closes the assistant, and records `kSheetLinkClick` without logging
// `ReturnedAfterLinkClick` when `kEphemeralBottomSheet` is enabled.
- (void)testEphemeralAssistantClosesOnSheetLinkClick {
  [self setupHistogramTester];
  [ChromeEarlGrey loadURL:[self simulatedAimURLForQuery:"sheet_link"]];
  [ChromeEarlGrey waitForPageToFinishLoading];

  // Open the assistant by tapping a link on the simulated AIM page. The sheet
  // starts minimized and loads the simulated AIM page containing a link to
  // `/pony.html`.
  TapAimLink();
  [ChromeEarlGrey waitForMainTabCount:2];
  WaitForDetent(AssistantContainerDetent::kMinimized);
  TapGrabberAndWaitForDetent([self defaultExpandedDetent]);

  // Tap the link inside the bottom sheet's web view via XCUITest (EarlGrey
  // cannot match HTML DOM elements inside a secondary WKWebView directly).
  XCUIApplication* app = [[XCUIApplication alloc] init];
  XCUIElement* sheetLink =
      app.otherElements[kAssistantContainerAccessibilityIdentifier]
          .links[@"link"];
  GREYAssertTrue(
      [sheetLink
          waitForExistenceWithTimeout:base::test::ios::kWaitForUIElementTimeout
                                          .InSecondsF()],
      @"Expected link inside bottom sheet to appear.");
  [sheetLink tap];

  // Verify the link opens in a new tab and the assistant closes.
  [ChromeEarlGrey waitForMainTabCount:3];
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:CloseButton()];
  ExpectUniqueHistogramSample(
      kAssistantAimDismissalReasonHistogram,
      static_cast<int>(AssistantAimDismissalReason::kSheetLinkClick), 1);
  ExpectUniqueHistogramSample(
      kAssistantAimDetentAtDismissalHistogram,
      DetentHistogramBucket([self defaultExpandedDetent]), 1);
  ExpectTotalHistogramCount(kAssistantAimReturnedAfterLinkClickHistogram, 0);
}

// Tests that tapping the Help menu item inside the bottom sheet closes the
// assistant and records `kSheetMenuLinkClick` when `kEphemeralBottomSheet` is
// enabled.
- (void)testEphemeralAssistantClosesOnHelpMenuLink {
  [self setupHistogramTester];
  OpenCoBrowse(_defaultURL);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];

  [[EarlGrey selectElementWithMatcher:
                 grey_accessibilityID(
                     kAssistantAIMContextMenuButtonAccessibilityIdentifier)]
      performAction:grey_tap()];
  [[EarlGrey selectElementWithMatcher:
                 chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
                     IDS_IOS_TOOLS_MENU_HELP_MOBILE)] performAction:grey_tap()];

  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:CloseButton()];
  ExpectUniqueHistogramSample(
      kAssistantAimDismissalReasonHistogram,
      static_cast<int>(AssistantAimDismissalReason::kSheetMenuLinkClick), 1);
  ExpectUniqueHistogramSample(
      kAssistantAimDetentAtDismissalHistogram,
      DetentHistogramBucket([self defaultExpandedDetent]), 1);
}

// Tests that opening a new tab closes the assistant and records `kNewTab` when
// `kEphemeralBottomSheet` is enabled.
- (void)testEphemeralAssistantClosesOnNewTab {
  [self setupHistogramTester];
  OpenCoBrowse(_defaultURL);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];

  [ChromeEarlGrey openNewTab];
  [ChromeEarlGrey waitForMainTabCount:2];
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:CloseButton()];
  ExpectUniqueHistogramSample(
      kAssistantAimDismissalReasonHistogram,
      static_cast<int>(AssistantAimDismissalReason::kNewTab), 1);
  ExpectUniqueHistogramSample(
      kAssistantAimDetentAtDismissalHistogram,
      DetentHistogramBucket([self defaultExpandedDetent]), 1);

  // Navigating on the new tab should not re-open the terminated session.
  [ChromeEarlGrey loadURL:_defaultURL];
  [ChromeEarlGrey waitForPageToFinishLoading];
  [[EarlGrey selectElementWithMatcher:CloseButton()]
      assertWithMatcher:grey_nil()];
}

// Tests that switching to another tab closes the assistant and records
// `kTabSwitch` when `kEphemeralBottomSheet` is enabled.
- (void)testEphemeralAssistantClosesOnTabSwitch {
  [self setupHistogramTester];
  [ChromeEarlGrey loadURL:_defaultURL];
  [ChromeEarlGrey openNewTab];
  [ChromeEarlGrey waitForMainTabCount:2];

  OpenCoBrowse(_defaultURL);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];

  [ChromeEarlGrey selectTabAtIndex:0];
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:CloseButton()];
  ExpectUniqueHistogramSample(
      kAssistantAimDismissalReasonHistogram,
      static_cast<int>(AssistantAimDismissalReason::kTabSwitch), 1);
  ExpectUniqueHistogramSample(
      kAssistantAimDetentAtDismissalHistogram,
      DetentHistogramBucket([self defaultExpandedDetent]), 1);
}

// Tests that entering the Tab Grid closes the assistant, records `kTabGrid`,
// and does not restore it when returning to the tab when
// `kEphemeralBottomSheet` is enabled.
- (void)testEphemeralAssistantClosesOnEnterTabGrid {
  // See `testAssistantPersistsThroughTabGrid`.
  if ([ChromeEarlGrey isDuoFoldedLayout] &&
      [self defaultExpandedDetent] == AssistantContainerDetent::kLarge) {
    // TODO(crbug.com/599802339): Decide whether the Duo vertical sidebar should
    // stay interactive while the Assistant sheet is expanded.
    EARL_GREY_TEST_SKIPPED(
        @"Assistant sheet scrim covers the Duo vertical sidebar.");
  }
  [self setupHistogramTester];
  OpenCoBrowse(_defaultURL);
  AssistantContainerDetent initialDetent = [self defaultExpandedDetent];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
  WaitForDetent(initialDetent);

  [ChromeEarlGreyUI openTabGrid];
  [[EarlGrey selectElementWithMatcher:chrome_test_util::RegularTabGrid()]
      assertWithMatcher:grey_sufficientlyVisible()];
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:CloseButton()];
  ExpectUniqueHistogramSample(
      kAssistantAimDismissalReasonHistogram,
      static_cast<int>(AssistantAimDismissalReason::kTabGrid), 1);
  ExpectUniqueHistogramSample(
      kAssistantAimDetentAtDismissalHistogram,
      DetentHistogramBucket([self defaultExpandedDetent]), 1);

  [[EarlGrey selectElementWithMatcher:chrome_test_util::TabGridDoneButton()]
      performAction:grey_tap()];
  [[EarlGrey selectElementWithMatcher:chrome_test_util::RegularTabGrid()]
      assertWithMatcher:grey_notVisible()];
  [ChromeEarlGrey waitForWebStateContainingText:"Echo"];

  [[EarlGrey selectElementWithMatcher:CloseButton()]
      assertWithMatcher:grey_nil()];
}

// Tests that scrolling the underlying webpage hides and minimizes the
// assistant without closing the session and shows it again in minimized state
// when scrolling back up with `kEphemeralBottomSheet` enabled.
- (void)testEphemeralAssistantStaysOpenOnWebpageScroll {
  [self setupHistogramTester];
  OpenCoBrowse(self.testServer->GetURL("/tall_page.html"));

  AssistantContainerDetent initialDetent = [self defaultExpandedDetent];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
  WaitForDetent(initialDetent);

  // In compact height (iPhone landscape), the assistant starts in `kLarge` and
  // covers the webpage with a dimming view; minimize it first so the webpage is
  // exposed and can be scrolled.
  if (initialDetent == AssistantContainerDetent::kLarge) {
    [[EarlGrey selectElementWithMatcher:grey_accessibilityID(
                                            DetentIdentifier(initialDetent))]
        performAction:grey_swipeFastInDirection(kGREYDirectionDown)];
    WaitForDetent(AssistantContainerDetent::kMinimized);
  }

  // Scroll down on the Main page from the exposed upper region above the sheet
  // to trigger fullscreen toolbar hiding.
  [[EarlGrey selectElementWithMatcher:MainWebStateScrollView()]
      performAction:grey_swipeSlowInDirectionWithStartPoint(kGREYDirectionUp,
                                                            0.5, 0.25)];

  // Verify that the toolbar is hidden and the sheet slid offscreen without
  // terminating the session.
  [ChromeEarlGreyUI waitForToolbarVisible:NO];
  [[EarlGrey selectElementWithMatcher:CloseButton()]
      assertWithMatcher:grey_not(grey_sufficientlyVisible())];
  ExpectTotalHistogramCount(kAssistantAimDismissalReasonHistogram, 0);
  ExpectTotalHistogramCount(kAssistantAimDetentAtDismissalHistogram, 0);

  // Scroll up on the Main page to show the toolbar again.
  [[EarlGrey selectElementWithMatcher:MainWebStateScrollView()]
      performAction:grey_swipeFastInDirection(kGREYDirectionDown)];

  // Verify that the toolbar and minimized assistant are visible again and the
  // session remains open without recording any dismissal. The single
  // `kMinimizedSheet` sample reflects the initial expanded-to-minimized
  // transition (from scrolling down in `kMedium`, or from the swipe down in
  // `kLarge` above).
  [ChromeEarlGreyUI waitForToolbarVisible:YES];
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:grey_allOf(CloseButton(),
                                                     grey_sufficientlyVisible(),
                                                     nil)];
  WaitForDetent(AssistantContainerDetent::kMinimized);
  ExpectUniqueHistogramSample(
      kAssistantAimStateTransitionHistogram,
      static_cast<int>(AssistantAimStateTransition::kMinimizedSheet), 1);
  ExpectTotalHistogramCount(kAssistantAimDismissalReasonHistogram, 0);
  ExpectTotalHistogramCount(kAssistantAimDetentAtDismissalHistogram, 0);

  // Entering and exiting fullscreen again while the sheet is already minimized
  // should keep the session open and record no additional detent state
  // transitions.
  [[EarlGrey selectElementWithMatcher:MainWebStateScrollView()]
      performAction:grey_swipeSlowInDirectionWithStartPoint(kGREYDirectionUp,
                                                            0.5, 0.5)];
  [ChromeEarlGreyUI waitForToolbarVisible:NO];
  [[EarlGrey selectElementWithMatcher:CloseButton()]
      assertWithMatcher:grey_not(grey_sufficientlyVisible())];

  [[EarlGrey selectElementWithMatcher:MainWebStateScrollView()]
      performAction:grey_swipeFastInDirection(kGREYDirectionDown)];
  [ChromeEarlGreyUI waitForToolbarVisible:YES];
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:grey_allOf(CloseButton(),
                                                     grey_sufficientlyVisible(),
                                                     nil)];
  WaitForDetent(AssistantContainerDetent::kMinimized);
  ExpectUniqueHistogramSample(
      kAssistantAimStateTransitionHistogram,
      static_cast<int>(AssistantAimStateTransition::kMinimizedSheet), 1);
  ExpectTotalHistogramCount(kAssistantAimDismissalReasonHistogram, 0);
  ExpectTotalHistogramCount(kAssistantAimDetentAtDismissalHistogram, 0);

  // Verify the preserved session can still be expanded back to its default
  // expanded detent.
  TapGrabberAndWaitForDetent(initialDetent);
  ExpectTotalHistogramCount(kAssistantAimDismissalReasonHistogram, 0);
}

// Tests that scrolling the Shared Tabs sheet with more than 7 shared tabs does
// not crash and displays all selected tabs. Regression test for
// crbug.com/585069126.
- (void)testScrollSharedTabsSheetWithManyTabs {
  constexpr int kExtraTabCount = 8;
  NSMutableArray<NSString*>* expectedTitles = [NSMutableArray array];
  for (int i = 1; i <= kExtraTabCount; ++i) {
    if (i > 1) {
      [ChromeEarlGrey openNewTab];
    }
    std::string path = "/page" + base::NumberToString(i);
    [ChromeEarlGrey loadURL:self.testServer->GetURL(path)
                withTimeout:base::test::ios::kWaitForPageLoadTimeout];
    [ChromeEarlGrey
        waitForWebStateContainingText:"Content page" + base::NumberToString(i)];
    NSString* pageTitle = [NSString stringWithFormat:@"Title page%d", i];
    [ChromeEarlGrey waitForCurrentTabTitle:pageTitle];
    [expectedTitles addObject:pageTitle];
  }

  [ChromeEarlGrey openNewTab];
  [ChromeEarlGrey waitForMainTabCount:kExtraTabCount + 1];
  OpenCoBrowse(self.testServer->GetURL(kPonyPagePath));
  [expectedTitles addObject:kPonyPageTitle];

  // Wait for the assistant to appear in its default expanded detent.
  AssistantContainerDetent initialDetent = [self defaultExpandedDetent];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
  WaitForDetent(initialDetent);

  // Focus the input plate inside the Cobrowse assistant to expand to Large
  // and trigger auto-attachment of the active tab.
  id<GREYMatcher> cobrowseOmniboxInitial = grey_allOf(
      chrome_test_util::Omnibox(),
      grey_ancestor(grey_accessibilityID(DetentIdentifier(initialDetent))),
      nil);
  [[EarlGrey selectElementWithMatcher:cobrowseOmniboxInitial]
      performAction:grey_tap()];
  WaitForDetent(AssistantContainerDetent::kLarge);

  // Wait for the auto-attached tab accordion animation to finish before
  // tapping the plus button so the delayed slide animation does not intercept
  // the tap.
  id<GREYMatcher> cobrowseTabsAccordion = grey_allOf(
      grey_accessibilityID(kComposeboxTabsAccordionAccessibilityIdentifier),
      grey_ancestor(
          grey_accessibilityID(kAssistantContainerDetentLargeIdentifier)),
      grey_sufficientlyVisible(), nil);
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:cobrowseTabsAccordion
                                  timeout:base::test::ios::
                                              kWaitForPageLoadTimeout];
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:cobrowseTabsAccordion
                                     timeout:base::test::ios::
                                                 kWaitForPageLoadTimeout];

  // Open the Tab Picker and select all 8 extra tabs (9 tabs total including
  // pony).
  OpenComposeboxTabPicker();

  // Ensure the current selected tab is visible as the tab picker requires to
  // scroll to the bottom on iPad to see the current tab.
  NSError* error = nil;
  [[EarlGrey selectElementWithMatcher:TabWithTitle(kPonyPageTitle)]
      assertWithMatcher:grey_sufficientlyVisible()
                  error:&error];
  if (error) {
    [[EarlGrey selectElementWithMatcher:
                   grey_accessibilityID(
                       kTabPickerCollectionViewAccessibilityIdentifier)]
        performAction:grey_scrollToContentEdge(kGREYContentEdgeBottom)];
    [[EarlGrey selectElementWithMatcher:TabWithTitle(kPonyPageTitle)]
        assertWithMatcher:grey_sufficientlyVisible()];
  }

  for (int i = kExtraTabCount; i >= 1; --i) {
    SelectTabInTabPickerWithTitle(
        [NSString stringWithFormat:@"Title page%d", i]);
  }
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::NavigationBarDoneButton()]
      performAction:grey_tap()];
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:
                      grey_accessibilityID(
                          kTabPickerCollectionViewAccessibilityIdentifier)];
  // Extracting Rich APC and encoding full-screen snapshots across 8 tabs can
  // exceed the single-page 20s timeout on 13-inch iPad simulators under load.
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:cobrowseTabsAccordion
                                                 timeout:base::Seconds(60)];

  // Verify that all 9 shared tabs appear in the Shared Tabs sheet when
  // scrolling.
  VerifySharedTabs(expectedTitles, @[],
                   /*dismissAfterVerification=*/YES);
}

// Tests that an allowed subframe inside the Co-browse sheet cannot open a new
// tab without a user tap, while a subsequent user tap on an HTTP link opens a
// new tab without leaking the AIM query URL in the Referer header.
- (void)testCobrowseSheetBlocksUnrequestedSubframePopup {
  [ChromeEarlGrey loadURL:[self simulatedAimURLForQuery:"subframe_popup"]];
  [ChromeEarlGrey waitForPageToFinishLoading];
  [ChromeEarlGrey waitForWebStateContainingText:"Fake AIM Page"];

  // Tap a search result link to open `/pony.html` in a second tab and launch
  // the Co-browse sheet. Inside the sheet, an embedded subframe immediately
  // calls `window.open('/cobrowse_blocked_popup', '_blank')` without any user
  // tap.
  TapAimLink();
  GREYAssertTrue(base::test::ios::WaitUntilConditionOrTimeout(
                     base::test::ios::kWaitForActionTimeout,
                     ^{
                       return [ChromeEarlGrey mainTabCount] >= 2UL;
                     }),
                 @"Expected tapping search result link to open a new tab.");
  WaitForDetent(AssistantContainerDetent::kMinimized);
  TapGrabberAndWaitForDetent([self defaultExpandedDetent]);

  // Wait for the subframe's marker text to appear in the sheet so we know the
  // unrequested `window.open()` call has actually executed.
  XCUIApplication* app = [[XCUIApplication alloc] init];
  XCUIElement* sheet =
      app.otherElements[kAssistantContainerAccessibilityIdentifier];
  XCUIElement* popupMarker = sheet.staticTexts[@"Subframe popup attempted"];
  GREYAssertTrue(
      [popupMarker waitForExistenceWithTimeout:kWaitForNewWebContentTimeout
                                                   .InSecondsF()],
      @"Expected subframe popup script to finish running inside the sheet.");

  // Verify the unrequested popup was blocked: no third tab opened and the
  // active tab is still `/pony.html`.
  GREYAssertEqual(2UL, [ChromeEarlGrey mainTabCount],
                  @"Unrequested popup from Co-browse subframe should not open "
                  @"a new tab.");
  [ChromeEarlGrey waitForWebStateContainingText:"pony jokes"
                                        timeout:kWaitForNewWebContentTimeout];

  // Verify a genuine user tap on an HTTP link in the same sheet still opens in
  // a new tab, and does not send the AIM query URL as a Referer header.
  XCUIElement* safeLink = sheet.links[@"Safe link"];
  GREYAssertTrue(
      [safeLink
          waitForExistenceWithTimeout:base::test::ios::kWaitForUIElementTimeout
                                          .InSecondsF()],
      @"Expected safe link inside Co-browse sheet.");
  [safeLink tap];

  [ChromeEarlGrey waitForMainTabCount:3];
  GREYAssertNil(
      [ChromeEarlGrey
          waitForPageToFinishLoadingWithTimeout:kWaitForNewWebContentTimeout],
      @"Timed out waiting for new tab to finish loading.");
  [ChromeEarlGrey waitForWebStateContainingText:"Referer: none"
                                        timeout:kWaitForNewWebContentTimeout];
}

// Tests that calling `window.open('chrome://version', '_blank')` from a user
// tap inside the Co-browse sheet does not open a new tab, while a subsequent
// user tap on an HTTP link opens in a new tab.
- (void)testCobrowseSheetDropsDisallowedSchemeNewTabRequest {
  [ChromeEarlGrey loadURL:[self simulatedAimURLForQuery:"disallowed_scheme"]];
  [ChromeEarlGrey waitForPageToFinishLoading];
  [ChromeEarlGrey waitForWebStateContainingText:"Fake AIM Page"];

  TapAimLink();
  [ChromeEarlGrey waitForMainTabCount:2];
  GREYAssertNil(
      [ChromeEarlGrey
          waitForPageToFinishLoadingWithTimeout:kWaitForNewWebContentTimeout],
      @"Timed out waiting for second tab to finish loading.");
  [ChromeEarlGrey waitForWebStateContainingText:"pony jokes"
                                        timeout:kWaitForNewWebContentTimeout];
  WaitForDetent(AssistantContainerDetent::kMinimized);
  TapGrabberAndWaitForDetent([self defaultExpandedDetent]);

  XCUIApplication* app = [[XCUIApplication alloc] init];
  XCUIElement* sheet =
      app.otherElements[kAssistantContainerAccessibilityIdentifier];
  XCUIElement* internalButton = sheet.buttons[@"Open internal page"];
  GREYAssertTrue(
      [internalButton waitForExistenceWithTimeout:kWaitForNewWebContentTimeout
                                                      .InSecondsF()],
      @"Expected chrome:// button inside Co-browse sheet.");
  [internalButton tap];

  // Wait for the button's click handler to finish running `window.open()`, then
  // verify that `chrome://version` did not open in a new tab and the sheet
  // remained expanded.
  XCUIElement* attemptMarker = sheet.staticTexts[@"Internal page attempted"];
  GREYAssertTrue(
      [attemptMarker
          waitForExistenceWithTimeout:base::test::ios::kWaitForUIElementTimeout
                                          .InSecondsF()],
      @"Expected chrome:// window.open handler to finish running.");
  GREYAssertEqual(2UL, [ChromeEarlGrey mainTabCount],
                  @"Disallowed chrome:// window.open in Co-browse sheet should "
                  @"not open a new tab.");
  [ChromeEarlGrey waitForWebStateContainingText:"pony jokes"];
  WaitForDetent([self defaultExpandedDetent]);

  // Verify tapping a legitimate HTTP link in the same sheet still opens a new
  // tab, confirming the sheet was interactive.
  XCUIElement* safeLink = sheet.links[@"Safe link"];
  GREYAssertTrue(
      [safeLink
          waitForExistenceWithTimeout:base::test::ios::kWaitForUIElementTimeout
                                          .InSecondsF()],
      @"Expected safe link inside Co-browse sheet.");
  [safeLink tap];

  [ChromeEarlGrey waitForMainTabCount:3];
  GREYAssertNil(
      [ChromeEarlGrey
          waitForPageToFinishLoadingWithTimeout:kWaitForNewWebContentTimeout],
      @"Timed out waiting for new tab to finish loading.");
  [ChromeEarlGrey waitForWebStateContainingText:"chromium logo"
                                        timeout:kWaitForNewWebContentTimeout];
}

@end

#pragma mark - Bottom Omnibox Tests

// Test suite for Assistant AIM with bottom omnibox enabled. Inherits all tests
// from `AssistantAIMTestCase`.
@interface AssistantAIMBottomOmniboxTestCase : AssistantAIMTestCase
@end

@implementation AssistantAIMBottomOmniboxTestCase

+ (NSArray*)testInvocations {
  if (![ChromeEarlGrey isBottomOmniboxAvailable]) {
    return @[];
  }
  return [super testInvocations];
}

- (void)setUp {
  [super setUp];
  [ChromeEarlGrey setBoolValue:YES
             forLocalStatePref:omnibox::kIsOmniboxInBottomPosition];
  GREYWaitForAppToIdle(@"App failed to idle");
  [self addTeardownBlock:^{
    [ChromeEarlGrey
        resetDataForLocalStatePref:omnibox::kIsOmniboxInBottomPosition];
  }];
}

@end

#pragma mark - Landscape Tests

// Test suite for Assistant AIM in landscape orientation. Inherits all tests
// from `AssistantAIMTestCase`.
@interface AssistantAIMLandscapeTestCase : AssistantAIMTestCase
@end

@implementation AssistantAIMLandscapeTestCase

- (AssistantContainerDetent)defaultExpandedDetent {
  return [ChromeEarlGrey isIPadIdiom] ? AssistantContainerDetent::kMedium
                                      : AssistantContainerDetent::kLarge;
}

- (void)setUp {
  [super setUp];
  [self addTeardownBlock:^{
    [EarlGrey rotateInterfaceToOrientation:UIInterfaceOrientationPortrait
                                     error:nil];
  }];
  [EarlGrey rotateInterfaceToOrientation:UIInterfaceOrientationLandscapeLeft
                                   error:nil];
}

- (void)coldStartApp {
  // Clean shutdown backgrounds the app to portrait-only `SpringBoard` first.
  // Without rotating beforehand, that orientation change causes
  // `gracefulTerminate` to time out and hard-kill the app before background
  // prefs are saved.
  [EarlGrey rotateInterfaceToOrientation:UIInterfaceOrientationPortrait
                                   error:nil];
  [super coldStartApp];
  [EarlGrey rotateInterfaceToOrientation:UIInterfaceOrientationLandscapeLeft
                                   error:nil];
}

// Tests that opening the assistant in portrait, rotating to landscape, and
// rotating back to portrait transitions the assistant from Medium to Large
// detent and preserves the Large detent on iPhone.
- (void)testRotateFromPortraitToLandscape {
  if ([ChromeEarlGrey isIPadIdiom]) {
    EARL_GREY_TEST_SKIPPED(
        @"Compact-height landscape detent change applies to iPhone.");
  }

  [EarlGrey rotateInterfaceToOrientation:UIInterfaceOrientationPortrait
                                   error:nil];

  OpenCoBrowse(self.defaultURL);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:CloseButton()];
  WaitForDetent(AssistantContainerDetent::kMedium);

  [EarlGrey rotateInterfaceToOrientation:UIInterfaceOrientationLandscapeLeft
                                   error:nil];
  WaitForDetent(AssistantContainerDetent::kLarge);

  [EarlGrey rotateInterfaceToOrientation:UIInterfaceOrientationPortrait
                                   error:nil];
  WaitForDetent(AssistantContainerDetent::kLarge);
}

@end
