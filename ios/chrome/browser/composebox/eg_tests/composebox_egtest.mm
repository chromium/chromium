// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <XCTest/XCTest.h>

#import <vector>

#import "base/i18n/message_formatter.h"
#import "base/strings/string_number_conversions.h"
#import "base/strings/stringprintf.h"
#import "base/strings/sys_string_conversions.h"
#import "base/strings/utf_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "base/values.h"
#import "components/omnibox/browser/aim_eligibility_service_features.h"
#import "components/omnibox/common/composebox_features.h"
#import "ios/chrome/browser/assistant/ui/assistant_container_constants.h"
#import "ios/chrome/browser/composebox/coordinator/composebox_constants.h"
#import "ios/chrome/browser/composebox/eg_tests/composebox_app_interface.h"
#import "ios/chrome/browser/composebox/eg_tests/composebox_egtest_util.h"
#import "ios/chrome/browser/composebox/public/features.h"
#import "ios/chrome/browser/composebox/shared/metrics/composebox_metrics_constants.h"
#import "ios/chrome/browser/composebox/shared/ui/composebox_ui_constants.h"
#import "ios/chrome/browser/content_suggestions/public/ntp_home_constants.h"
#import "ios/chrome/browser/metrics/model/metrics_app_interface.h"
#import "ios/chrome/browser/omnibox/public/omnibox_constants.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/tab_picker/ui/tab_picker_ui_constants.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_constants.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/test/tabs_egtest_util.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey_ui.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_multitasking_test_util.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/chrome/test/earl_grey/chrome_xcui_actions.h"
#import "ios/testing/earl_grey/app_launch_manager.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "third_party/omnibox_proto/tool_mode.pb.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"
#import "url/url_constants.h"

namespace {

// Web page. Used to create different tabs for the test.
const char kPageURL[] = "/page%d.html";
const char kPageTitle[] = "Title %d";
const char kPageContent[] = "Content %d";

// Matcher for the Composebox.
id<GREYMatcher> ComposeboxMatcher() {
  return grey_accessibilityID(kComposeboxAccessibilityIdentifier);
}

// Matcher for the clear button in the Composebox.
id<GREYMatcher> ComposeboxClearButtonMatcher() {
  return grey_allOf(
      grey_accessibilityID(kOmniboxClearButtonAccessibilityIdentifier),
      grey_sufficientlyVisible(), nil);
}

// Closes any extra windows and restores Window 0 to fullscreen mode on iOS 26+
// so subsequent tests start in a clean state.
void RestoreFullscreenMode() {
  [EarlGrey setRootMatcherForSubsequentInteractions:nil];
  [ChromeEarlGrey closeAllExtraWindows];
  if (@available(iOS 26.0, *)) {
    if ([ChromeEarlGrey isWindowedMode]) {
      // Dismiss any open menu or presented modal (such as Composebox if
      // Window 1 was kept) and exit the Tab Grid to a New Tab Page so the top
      // title bar is unobstructed if the fullscreen drag fallback is needed.
      [ChromeEarlGreyUI dismissContextMenuIfPresent];
      [ChromeTestCase removeAnyOpenMenusAndInfoBars];
      [ChromeEarlGrey openNewTab];
      [ChromeMultitaskingTestUtil moveToFullscreenMode];
    }
  }
}

// Opens a second window, positions it on the upper-right half on iOS 26+ so
// Window 0 and Window 1 sit side-by-side without overlapping, and opens the
// Composebox in Window 1.
void OpenSecondWindowWithComposebox() {
  [ChromeEarlGrey openNewWindow];
  [ChromeEarlGrey waitUntilReadyWindowWithNumber:1];
  [ChromeEarlGrey waitForForegroundWindowCount:2];

  if (@available(iOS 26.0, *)) {
    [ChromeMultitaskingTestUtil
        positionWindowWithNumber:1
                          onSide:ChromeMultitaskingWindowSide::kRight];
  }

  [EarlGrey setRootMatcherForSubsequentInteractions:chrome_test_util::
                                                        WindowWithNumber(1)];
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:chrome_test_util::FakeOmnibox()];
  // Use XCUI tap instead of `grey_tap()` because EarlGrey orders windows of
  // different scenes arbitrarily during visibility checks.
  GREYAssertTrue(
      chrome_test_util::TapAtOffsetOf(ntp_home::FakeOmniboxAccessibilityID(), 1,
                                      CGVectorMake(0.5, 0.5)),
      @"Failed to tap fake omnibox in window 1.");
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:ComposeboxMatcher()];
}

// Loads page 1 from `test_server` in the active tab of Window 0, opens the Tab
// Switcher, and returns the page title.
NSString* LoadPageAndShowTabSwitcher(
    net::test_server::EmbeddedTestServer* test_server) {
  const GURL url = test_server->GetURL(base::StringPrintf(kPageURL, 1));
  [ChromeEarlGrey loadURL:url];
  [ChromeEarlGrey
      waitForWebStateContainingText:base::StringPrintf(kPageContent, 1)];
  [ChromeEarlGrey showTabSwitcher];
  return base::SysUTF8ToNSString(base::StringPrintf(kPageTitle, 1));
}

// Drags the first tab cell from Window 0's Tab Grid into the Composebox in
// Window 1.
void DragFirstTabFromWindowZeroToComposeboxInWindowOne() {
  GREYWaitForAppToIdle(@"App failed to idle");
  NSString* first_grid_cell_id =
      [NSString stringWithFormat:@"%@0", kGridCellIdentifierPrefix];
  GREYAssertTrue(chrome_test_util::LongPressCellAndDragToView(
                     first_grid_cell_id, 0, kComposeboxAccessibilityIdentifier,
                     1, CGVectorMake(0.5, 0.5)),
                 @"Failed to drag tab from tab grid to composebox");
  GREYWaitForAppToIdle(@"App failed to idle");
}

// A short prefix that completes autocomplete synchronously to populate the
// initial match before typing a longer query.
NSString* const kShortPrefix = @"foo:bar";

// A long text used to ensure the composebox is expanded when it is on a compact
// mode.
NSString* kLongText =
    @"Lorem ipsum dolor sit amet, consectetur adipiscing elit, sed do eiusmod "
    @"tempor incididunt ut labore et dolore magna aliqua.";

// Creates a simple HTTP response for `request`.
std::unique_ptr<net::test_server::HttpResponse> StandardResponse(
    const net::test_server::HttpRequest& request) {
  std::unique_ptr<net::test_server::BasicHttpResponse> http_response =
      std::make_unique<net::test_server::BasicHttpResponse>();
  http_response->set_code(net::HTTP_OK);

  // Extract page number from URL path (e.g., /page1.html -> 1)
  int page_number = 0;
  std::string url_path = request.relative_url;
  size_t start = url_path.find("page");
  size_t end = url_path.find(".html");
  if (start != std::string::npos && end != std::string::npos) {
    start += strlen("page");
    std::string number_str = url_path.substr(start, end - start);
    base::StringToInt(number_str, &page_number);
  }

  http_response->set_content(base::StringPrintf(
      "<html><head><title>Title "
      "%d</title></head><body class='page-%d'>Content %d</body></html>",
      page_number, page_number, page_number));
  return http_response;
}

id<GREYMatcher> TabCellAttachmentMatcherWithTitle(NSString* title) {
  std::u16string title_u16 = base::SysNSStringToUTF16(title);
  std::u16string pattern = l10n_util::GetStringUTF16(
      IDS_IOS_COMPOSEBOX_ATTACHMENT_TAB_ACCESSIBILITY_LABEL);
  std::u16string message = base::i18n::MessageFormatter::FormatWithNamedArgs(
      pattern, "title", title_u16);
  return grey_allOf(grey_accessibilityLabel(base::SysUTF16ToNSString(message)),
                    grey_hidden(NO), nil);
}

// Verifies that a tab with the given `title` is attached in the composebox
// carousel. `firstTitle` is the title of the first element of the list, used
// to avoid scrolling when we are already at the edge.
void VerifyTabIsAttachedWithTitle(NSString* title) {
  id<GREYMatcher> cellMatcher = TabCellAttachmentMatcherWithTitle(title);
  NSError* error = nil;
  [[EarlGrey selectElementWithMatcher:cellMatcher]
      assertWithMatcher:grey_sufficientlyVisible()
                  error:&error];

  // If not found, first try scrolling. Stop if the scroll failed.
  while (error) {
    NSError* scrollError = nil;
    [[EarlGrey
        selectElementWithMatcher:
            grey_accessibilityID(kComposeboxCarouselAccessibilityIdentifier)]
        performAction:grey_scrollInDirection(kGREYDirectionLeft, 100)
                error:&scrollError];
    if (scrollError) {
      break;
    }

    error = nil;
    [[EarlGrey selectElementWithMatcher:cellMatcher]
        assertWithMatcher:grey_notNil()
                    error:&error];
  }

  // Final assertion to ensure the item is found.
  [[EarlGrey selectElementWithMatcher:cellMatcher]
      assertWithMatcher:grey_notNil()];
}

// Matcher for the close button of an item in the carousel.
id<GREYMatcher> ComposeboxInputItemCellCloseButtonMatcher() {
  return grey_allOf(
      grey_accessibilityID(
          kComposeboxInputItemCellCloseButtonAccessibilityIdentifier),
      grey_sufficientlyVisible(), nil);
}

// Matcher for the "More options" menu item in the plus menu.
id<GREYMatcher> PlusMenuMoreOptionsButtonMatcher() {
  return grey_allOf(grey_accessibilityLabel(l10n_util::GetNSString(
                        IDS_IOS_COMPOSEBOX_MORE_OPTIONS_MENU_TITLE)),
                    grey_accessibilityTrait(UIAccessibilityTraitButton),
                    grey_sufficientlyVisible(), nil);
}

// Removes an attachment with the given `title` from the composebox carousel.
void RemoveAttachmentWithTitle(NSString* title) {
  id<GREYMatcher> cellMatcher = TabCellAttachmentMatcherWithTitle(title);
  id<GREYMatcher> closeButtonMatcher =
      grey_allOf(ComposeboxInputItemCellCloseButtonMatcher(),
                 grey_ancestor(cellMatcher), nil);
  [[EarlGrey selectElementWithMatcher:closeButtonMatcher]
      performAction:grey_tap()];
}

// Text that `kJavaScriptURL` replaces the page content with.
const char kJavaScriptURLExecutedText[] = "EXECUTED";

// The `javascript:` URL typed in the Composebox.
NSString* const kJavaScriptURL =
    @"javascript:document.body.innerText='EXECUTED';";

// Types `kJavaScriptURL` in the Composebox, accepts it and waits for the
// Composebox to be dismissed.
void TypeAndAcceptJavaScriptURL() {
  [ChromeEarlGreyUI replaceTextInOmnibox:kJavaScriptURL];
  // TODO(crbug.com/40916974): Use simulatePhysicalKeyboardEvent until
  // replaceText can properly handle \n.
  [ChromeEarlGrey simulatePhysicalKeyboardEvent:@"\n" flags:0];
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:ComposeboxMatcher()];
}

// Navigates the current tab to about:blank from a script of the current page.
// The about:blank page is an empty document that still has a body, which
// `kJavaScriptURL` can write to.
void NavigateToAboutBlankFromPage() {
  [ChromeEarlGrey
      evaluateJavaScriptForSideEffect:@"window.location.href = 'about:blank';"];
  [ChromeEarlGrey waitForWebStateVisibleURL:GURL(url::kAboutBlankURL)];
  [ChromeEarlGrey waitForPageToFinishLoading];
}

}  // namespace

@interface ComposeboxTestCase : ChromeTestCase
@end

@implementation ComposeboxTestCase

- (AppLaunchConfiguration)appConfigurationForTestCase {
  AppLaunchConfiguration config = [super appConfigurationForTestCase];
  config.features_enabled.push_back(kAssistantContainer);
  config.features_enabled.push_back(kAimCobrowse);
  config.features_enabled.push_back(omnibox::kContextManagementInComposebox);
  // Only rely on local conditions for AIM eligibility, so disable the
  // server-side checks.
  config.features_disabled.push_back(omnibox::kAimServerEligibilityEnabled);

  if ([self isRunningTest:@selector(testPlusMenuFakeboxDirectContextualMenu)]) {
    config.features_enabled.push_back(kPlusButtonInFakebox);
    config.features_enabled.push_back(kPlusButtonMenuInFakebox);

    config.features_disabled.push_back(kComposeboxPlusButtonBottomSheet);
    config.features_disabled.push_back(kComposeboxPlusButtonLargeCarousel);
    config.features_disabled.push_back(kPlusButtonMenuMoreOptionsSubmenu);
    config.features_disabled.push_back(kPlusButtonMenuStringUpdates);
    config.features_disabled.push_back(kPlusButtonMenuVerticalListView);
  } else if ([self
                 isRunningTest:@selector(
                                   testPlusMenuRefreshedContextualMenuArm1)]) {
    config.features_enabled.push_back(kPlusButtonMenuInFakebox);
    config.features_enabled.push_back(kPlusButtonMenuMoreOptionsSubmenu);
    config.features_enabled.push_back(kPlusButtonMenuStringUpdates);

    config.features_disabled.push_back(kComposeboxPlusButtonBottomSheet);
    config.features_disabled.push_back(kComposeboxPlusButtonLargeCarousel);
    config.features_disabled.push_back(kPlusButtonMenuInFakebox);
    config.features_disabled.push_back(kPlusButtonMenuVerticalListView);
  } else if ([self isRunningTest:
                       @selector(
                           testPlusMenuBottomSheetHorizontalCarouselArm2)]) {
    config.features_enabled.push_back(kComposeboxPlusButtonBottomSheet);
    config.features_enabled.push_back(kPlusButtonMenuInFakebox);
    config.features_enabled.push_back(kPlusButtonMenuMoreOptionsSubmenu);
    config.features_enabled.push_back(kPlusButtonMenuStringUpdates);
    config.features_disabled.push_back(kPlusButtonMenuVerticalListView);

    config.features_disabled.push_back(kComposeboxPlusButtonLargeCarousel);
    config.features_disabled.push_back(kPlusButtonMenuVerticalListView);
  } else if ([self
                 isRunningTest:@selector(
                                   testPlusMenuBottomSheetVerticalListArm3)]) {
    config.features_enabled.push_back(kComposeboxPlusButtonBottomSheet);
    config.features_enabled.push_back(kPlusButtonMenuMoreOptionsSubmenu);
    config.features_enabled.push_back(kPlusButtonMenuStringUpdates);
    config.features_enabled.push_back(kPlusButtonMenuVerticalListView);

    config.features_disabled.push_back(kComposeboxPlusButtonLargeCarousel);
  } else if ([self
                 isRunningTest:@selector(
                                   testPlusMenuBottomSheetLargeCarouselArm4)]) {
    config.features_enabled.push_back(kPlusButtonMenuInFakebox);
    config.features_enabled.push_back(kComposeboxPlusButtonBottomSheet);
    config.features_enabled.push_back(kComposeboxPlusButtonLargeCarousel);
    config.features_disabled.push_back(kPlusButtonMenuMoreOptionsSubmenu);
    config.features_disabled.push_back(kPlusButtonMenuStringUpdates);
    config.features_disabled.push_back(kPlusButtonMenuVerticalListView);
  } else if ([self
                 isRunningTest:@selector(
                                   testComposeboxMicVisibleWithAttachments)]) {
    config.features_enabled.push_back(kVoiceSearchEvolutionPhase1);
  }

  return config;
}

- (void)setUp {
  [super setUp];
  [self addTeardownBlock:^{
    [ComposeboxAppInterface setTabUploadAutoSucceed:NO];
  }];
  self.testServer->RegisterRequestHandler(
      base::BindRepeating(&StandardResponse));
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
}

// Tests that the Composebox is visible when tapping the omnibox.
- (void)testComposeboxVisibility {
  [ComposeboxAppInterface setFuseboxEligible:YES];
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  [ChromeEarlGreyUI focusOmnibox];

  // Clear the omnibox.
  [[EarlGrey selectElementWithMatcher:ComposeboxClearButtonMatcher()]
      performAction:grey_tap()];

  // Check for Composebox elements.
  // Plus button is visible.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kComposeboxPlusButtonAccessibilityIdentifier)]
      assertWithMatcher:grey_sufficientlyVisible()];
  // Mic button is visible.
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kComposeboxMicButtonAccessibilityIdentifier)]
      assertWithMatcher:grey_sufficientlyVisible()];
  // Send button is not visible.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kComposeboxSendButtonAccessibilityIdentifier)]
      assertWithMatcher:grey_notVisible()];
}

// Tests that the Composebox is hidden when not eligible.
- (void)testComposeboxHiddenWhenNotEligible {
  [ComposeboxAppInterface setFuseboxEligible:NO];

  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  [ChromeEarlGreyUI focusOmnibox];

  // Check that Composebox elements are NOT visible.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kComposeboxPlusButtonAccessibilityIdentifier)]
      assertWithMatcher:grey_notVisible()];
}

// Tests that typing in the Composebox shows the Send button.
- (void)testComposeboxSendButtonVisibility {
  [ComposeboxAppInterface setFuseboxEligible:YES];
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];

  [ChromeEarlGreyUI focusOmniboxAndReplaceText:kLongText];

  // Send button is visible.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kComposeboxSendButtonAccessibilityIdentifier)]
      assertWithMatcher:grey_sufficientlyVisible()];
  // Plus button is visible.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kComposeboxPlusButtonAccessibilityIdentifier)]
      assertWithMatcher:grey_sufficientlyVisible()];
  // Mic button is not visible.
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kComposeboxMicButtonAccessibilityIdentifier)]
      assertWithMatcher:grey_notVisible()];
}

// Tests that with Voice Plate Phase 1 enabled, the mic button remains visible
// alongside the send button when an attachment is added without typed text, and
// hides once the user starts typing.
- (void)testComposeboxMicVisibleWithAttachments {
  [ComposeboxAppInterface setFuseboxEligible:YES];
  [ComposeboxAppInterface setTabUploadAutoSucceed:YES];

  [ChromeEarlGrey
      loadURL:self.testServer->GetURL(base::StringPrintf(kPageURL, 1))];
  [ChromeEarlGreyUI focusOmnibox];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:ComposeboxMatcher()];

  // Clear the omnibox so there is no typed text.
  [[EarlGrey selectElementWithMatcher:ComposeboxClearButtonMatcher()]
      performAction:grey_tap()];

  // Attach the current tab.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kComposeboxPlusButtonAccessibilityIdentifier)]
      performAction:grey_tap()];
  [[EarlGrey selectElementWithMatcher:
                 grey_accessibilityID(
                     kComposeboxAttachCurrentTabActionAccessibilityIdentifier)]
      performAction:grey_tap()];

  VerifyTabIsAttachedWithTitle(
      base::SysUTF8ToNSString(base::StringPrintf(kPageTitle, 1)));

  // Both Send and Mic buttons are visible, while Lens / QR scanner are hidden.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:
          grey_allOf(grey_accessibilityID(
                         kComposeboxSendButtonAccessibilityIdentifier),
                     grey_sufficientlyVisible(), nil)];
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kComposeboxMicButtonAccessibilityIdentifier)]
      assertWithMatcher:grey_sufficientlyVisible()];
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kComposeboxLensButtonAccessibilityIdentifier)]
      assertWithMatcher:grey_notVisible()];
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kComposeboxQRCodeButtonAccessibilityIdentifier)]
      assertWithMatcher:grey_notVisible()];

  // Typing text hides the Mic button while keeping Send visible.
  [ChromeEarlGreyUI replaceTextInOmnibox:@"hello"];
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kComposeboxMicButtonAccessibilityIdentifier)]
      assertWithMatcher:grey_notVisible()];
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kComposeboxSendButtonAccessibilityIdentifier)]
      assertWithMatcher:grey_sufficientlyVisible()];
}

// Tests that empty text with attached tab and AI mode launches Assistant.
- (void)testComposeboxAIModeEmptyTextStartsCobrowse {
  [ComposeboxAppInterface setFuseboxEligible:YES];
  [ComposeboxAppInterface setTabUploadAutoSucceed:YES];

  [ChromeEarlGrey
      loadURL:self.testServer->GetURL(base::StringPrintf(kPageURL, 1))];
  [ChromeEarlGreyUI focusOmnibox];

  // Wait for the composebox to be visible.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:ComposeboxMatcher()];

  // Tap the plus button.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kComposeboxPlusButtonAccessibilityIdentifier)]
      performAction:grey_tap()];

  // Tap the "Add Current Tab" action.
  [[EarlGrey selectElementWithMatcher:
                 grey_accessibilityID(
                     kComposeboxAttachCurrentTabActionAccessibilityIdentifier)]
      performAction:grey_tap()];

  // Verify that the AI mode button is visible.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:
          grey_accessibilityID(kComposeboxAIMButtonAccessibilityIdentifier)];

  VerifyTabIsAttachedWithTitle(
      base::SysUTF8ToNSString(base::StringPrintf(kPageTitle, 1)));

  // Wait for the Send button to be enabled (which implies tab upload finished)
  // and tap it.
  id<GREYMatcher> sendButtonMatcher = grey_allOf(
      grey_accessibilityID(kComposeboxSendButtonAccessibilityIdentifier),
      grey_enabled(), grey_sufficientlyVisible(), nil);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:sendButtonMatcher];
  [[EarlGrey selectElementWithMatcher:sendButtonMatcher]
      performAction:grey_tap()];

  // Verify that the Assistant container is shown.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:
          grey_accessibilityID(kAssistantContainerAccessibilityIdentifier)];
}

// Tests that the AI mode action works as expected.
- (void)testComposeboxAIModeAction {
  [ComposeboxAppInterface setFuseboxEligible:YES];

  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  [ChromeEarlGreyUI focusOmnibox];

  // Wait for the composebox to be visible.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:ComposeboxMatcher()];

  // Tap the plus button.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kComposeboxPlusButtonAccessibilityIdentifier)]
      performAction:grey_tap()];

  // Tap the "AI Mode" action.
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kComposeboxAIMActionAccessibilityIdentifier)]
      performAction:grey_tap()];

  // Verify that the AI mode button is visible.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:
          grey_accessibilityID(kComposeboxAIMButtonAccessibilityIdentifier)];

  // Tap the AI mode button to disable AI mode.
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kComposeboxAIMButtonAccessibilityIdentifier)]
      performAction:grey_tap()];

  // Verify that the AI mode button disappears.
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kComposeboxAIMButtonAccessibilityIdentifier)]
      assertWithMatcher:grey_notVisible()];
}

// Tests that typing a long text and tapping the Send button in AI mode accepts
// the full text without truncation.
- (void)testComposeboxAIModeSendLongText {
  [ComposeboxAppInterface setFuseboxEligible:YES];

  [ChromeEarlGrey
      loadURL:self.testServer->GetURL(base::StringPrintf(kPageURL, 1))];
  [ChromeEarlGreyUI focusOmnibox];

  // Wait for the composebox to be visible and clear the omnibox.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:ComposeboxMatcher()];
  [[EarlGrey selectElementWithMatcher:ComposeboxClearButtonMatcher()]
      performAction:grey_tap()];

  // Enable AI mode from the plus menu.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kComposeboxPlusButtonAccessibilityIdentifier)]
      performAction:grey_tap()];
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kComposeboxAIMActionAccessibilityIdentifier)]
      performAction:grey_tap()];
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:
          grey_accessibilityID(kComposeboxAIMButtonAccessibilityIdentifier)];

  // Enter a short prefix that completes synchronously to populate
  // `current_match`, then update to a long query while `SearchProvider` is
  // pending.
  [ChromeEarlGreyUI replaceTextInOmnibox:kShortPrefix];
  [ChromeEarlGreyUI replaceTextInOmnibox:kLongText];

  // Tap the Send button.
  id<GREYMatcher> sendButtonMatcher = grey_allOf(
      grey_accessibilityID(kComposeboxSendButtonAccessibilityIdentifier),
      grey_enabled(), grey_sufficientlyVisible(), nil);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:sendButtonMatcher];
  [[EarlGrey selectElementWithMatcher:sendButtonMatcher]
      performAction:grey_tap()];

  // Verify that the full long text was accepted and sent for the AIM query.
  ConditionBlock querySentCondition = ^{
    return [[ComposeboxAppInterface lastSentAIMQueryText]
        isEqualToString:kLongText];
  };
  GREYAssert(base::test::ios::WaitUntilConditionOrTimeout(
                 base::test::ios::kWaitForUIElementTimeout, querySentCondition),
             @"Expected full long text '%@' to be sent, but got '%@'.",
             kLongText, [ComposeboxAppInterface lastSentAIMQueryText]);
}

// Tests that all buttons in the plus menu are enabled.
- (void)testPlusMenuButtonsEnabled {
  [ComposeboxAppInterface setFuseboxEligible:YES];
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  [ChromeEarlGreyUI focusOmnibox];

  // Wait for the composebox to be visible.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:ComposeboxMatcher()];

  // Tap the plus button.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kComposeboxPlusButtonAccessibilityIdentifier)]
      performAction:grey_tap()];

  // Check that the buttons are enabled.
  [[EarlGrey selectElementWithMatcher:
                 grey_accessibilityID(
                     kComposeboxImageGenerationActionAccessibilityIdentifier)]
      assertWithMatcher:grey_enabled()];
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kComposeboxAIMActionAccessibilityIdentifier)]
      assertWithMatcher:grey_enabled()];
  [[EarlGrey selectElementWithMatcher:
                 grey_accessibilityID(
                     kComposeboxSelectTabsActionAccessibilityIdentifier)]
      assertWithMatcher:grey_enabled()];
  [[EarlGrey selectElementWithMatcher:
                 grey_accessibilityID(
                     kComposeboxAttachFileActionAccessibilityIdentifier)]
      assertWithMatcher:grey_enabled()];
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kComposeboxGalleryActionAccessibilityIdentifier)]
      assertWithMatcher:grey_enabled()];
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kComposeboxCameraActionAccessibilityIdentifier)]
      assertWithMatcher:grey_enabled()];
  [[EarlGrey selectElementWithMatcher:
                 grey_accessibilityID(
                     kComposeboxAttachCurrentTabActionAccessibilityIdentifier)]
      assertWithMatcher:grey_enabled()];
}

// Tests that tapping the plus button in the NTP Fakebox directly opens the
// contextual UIMenu without first focusing the Composebox, and selecting an
// action transitions to the focused Composebox with the selection applied.
- (void)testPlusMenuFakeboxDirectContextualMenu {
  [ComposeboxAppInterface setFuseboxEligible:YES];
  [ChromeEarlGrey openNewTab];

  // Tap the plus button inside the NTP Fakebox.
  id<GREYMatcher> fakeboxPlusButtonMatcher = grey_allOf(
      grey_accessibilityLabel(l10n_util::GetNSString(
          IDS_IOS_COMPOSEBOX_ADD_ATTACHMENT_BUTTON_ACCESSIBILITY_LABEL)),
      grey_ancestor(chrome_test_util::FakeOmnibox()),
      grey_sufficientlyVisible(), nil);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:fakeboxPlusButtonMatcher];
  [[EarlGrey selectElementWithMatcher:fakeboxPlusButtonMatcher]
      performAction:grey_tap()];

  // Verify that the contextual menu is presented directly on the NTP without
  // transitioning to the focused Composebox.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:
          grey_accessibilityID(kComposeboxAIMActionAccessibilityIdentifier)];
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kComposeboxGalleryActionAccessibilityIdentifier)]
      assertWithMatcher:grey_sufficientlyVisible()];
  [[EarlGrey selectElementWithMatcher:ComposeboxMatcher()]
      assertWithMatcher:grey_notVisible()];

  // Select AI Mode from the contextual menu and verify it transitions into the
  // focused Composebox with the AI Mode tool active.
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kComposeboxAIMActionAccessibilityIdentifier)]
      performAction:grey_tap()];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:ComposeboxMatcher()];
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:
          grey_accessibilityID(kComposeboxAIMButtonAccessibilityIdentifier)];
}

// Tests the Arm 1 refreshed contextual UIMenu structure, updated strings, and
// expanding the "More options" submenu to select a secondary tool.
- (void)testPlusMenuRefreshedContextualMenuArm1 {
  [ComposeboxAppInterface setFuseboxEligible:YES];
  [ChromeEarlGrey
      loadURL:self.testServer->GetURL(base::StringPrintf(kPageURL, 1))];
  [ChromeEarlGreyUI focusOmnibox];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:ComposeboxMatcher()];

  // Tap the plus button to open the contextual menu.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kComposeboxPlusButtonAccessibilityIdentifier)]
      performAction:grey_tap()];

  // Verify the primary attachments ("Ask about this page", Gallery, Camera,
  // Tabs), AI Mode, and "More options" submenu are visible.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:
          grey_allOf(
              grey_accessibilityID(
                  kComposeboxAttachCurrentTabActionAccessibilityIdentifier),
              grey_accessibilityLabel(l10n_util::GetNSString(
                  IDS_IOS_COMPOSEBOX_ASK_ABOUT_THIS_PAGE_ACTION)),
              nil)];
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kComposeboxGalleryActionAccessibilityIdentifier)]
      assertWithMatcher:grey_sufficientlyVisible()];
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kComposeboxCameraActionAccessibilityIdentifier)]
      assertWithMatcher:grey_sufficientlyVisible()];
  [[EarlGrey selectElementWithMatcher:
                 grey_accessibilityID(
                     kComposeboxSelectTabsActionAccessibilityIdentifier)]
      assertWithMatcher:grey_sufficientlyVisible()];
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kComposeboxAIMActionAccessibilityIdentifier)]
      assertWithMatcher:grey_sufficientlyVisible()];
  [[EarlGrey selectElementWithMatcher:PlusMenuMoreOptionsButtonMatcher()]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Secondary items should be grouped inside "More options" and not visible
  // yet.
  [[EarlGrey selectElementWithMatcher:
                 grey_accessibilityID(
                     kComposeboxAttachFileActionAccessibilityIdentifier)]
      assertWithMatcher:grey_notVisible()];
  [[EarlGrey selectElementWithMatcher:
                 grey_accessibilityID(
                     kComposeboxImageGenerationActionAccessibilityIdentifier)]
      assertWithMatcher:grey_notVisible()];

  // Tap "More options" to expand the nested submenu.
  [[EarlGrey selectElementWithMatcher:PlusMenuMoreOptionsButtonMatcher()]
      performAction:grey_tap()];

  // Verify secondary attachments and tools appear in the submenu, and select
  // "Create images".
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:
                      grey_accessibilityID(
                          kComposeboxAttachFileActionAccessibilityIdentifier)];
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:
          grey_accessibilityID(
              kComposeboxImageGenerationActionAccessibilityIdentifier)];
  [[EarlGrey selectElementWithMatcher:
                 grey_accessibilityID(
                     kComposeboxImageGenerationActionAccessibilityIdentifier)]
      performAction:grey_tap()];

  // Verify that the image generation tool chip is active in the Composebox.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:
          grey_accessibilityID(
              kComposeboxImageGenerationButtonAccessibilityIdentifier)];
}

// Tests the Arm 2 bottom sheet main page with horizontal attachment carousel
// and navigating to the "More options" secondary page.
- (void)testPlusMenuBottomSheetHorizontalCarouselArm2 {
  [ComposeboxAppInterface setFuseboxEligible:YES];
  [ChromeEarlGrey
      loadURL:self.testServer->GetURL(base::StringPrintf(kPageURL, 1))];
  [ChromeEarlGreyUI focusOmnibox];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:ComposeboxMatcher()];

  // Tap the plus button to open the bottom sheet menu.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kComposeboxPlusButtonAccessibilityIdentifier)]
      performAction:grey_tap()];

  // Verify the "Add to your search" section header and horizontal carousel
  // attachment cells (Gallery, Camera, Tabs).
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:
                      grey_text(l10n_util::GetNSString(
                          IDS_IOS_COMPOSEBOX_MENU_ATTACHMENTS_SECTION_TITLE))];
  [[EarlGrey
      selectElementWithMatcher:
          grey_allOf(grey_accessibilityID(
                         kComposeboxGalleryActionAccessibilityIdentifier),
                     grey_kindOfClassName(@"ComposeboxMenuAttachmentCell"),
                     nil)] assertWithMatcher:grey_sufficientlyVisible()];
  [[EarlGrey
      selectElementWithMatcher:
          grey_allOf(grey_accessibilityID(
                         kComposeboxCameraActionAccessibilityIdentifier),
                     grey_kindOfClassName(@"ComposeboxMenuAttachmentCell"),
                     nil)] assertWithMatcher:grey_sufficientlyVisible()];
  [[EarlGrey
      selectElementWithMatcher:
          grey_allOf(grey_accessibilityID(
                         kComposeboxSelectTabsActionAccessibilityIdentifier),
                     grey_kindOfClassName(@"ComposeboxMenuAttachmentCell"),
                     nil)] assertWithMatcher:grey_sufficientlyVisible()];

  // Verify the bottom grouped list section ("Ask about this page", AI Mode, and
  // "More options").
  [[EarlGrey
      selectElementWithMatcher:
          grey_allOf(
              grey_accessibilityID(
                  kComposeboxAttachCurrentTabActionAccessibilityIdentifier),
              grey_accessibilityLabel(l10n_util::GetNSString(
                  IDS_IOS_COMPOSEBOX_ASK_ABOUT_THIS_PAGE_ACTION)),
              grey_kindOfClassName(@"ComposeboxMenuListCell"), nil)]
      assertWithMatcher:grey_sufficientlyVisible()];
  [[EarlGrey selectElementWithMatcher:
                 grey_allOf(grey_accessibilityID(
                                kComposeboxAIMActionAccessibilityIdentifier),
                            grey_kindOfClassName(@"ComposeboxMenuListCell"),
                            nil)] assertWithMatcher:grey_sufficientlyVisible()];
  [[EarlGrey selectElementWithMatcher:PlusMenuMoreOptionsButtonMatcher()]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Tap "More options" to push the secondary menu page.
  [[EarlGrey selectElementWithMatcher:PlusMenuMoreOptionsButtonMatcher()]
      performAction:grey_tap()];

  // Verify the secondary page displays Files and Create images as vertical list
  // cells, and select "Create images".
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:
          grey_allOf(grey_accessibilityID(
                         kComposeboxAttachFileActionAccessibilityIdentifier),
                     grey_kindOfClassName(@"ComposeboxMenuListCell"), nil)];
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:
          grey_allOf(
              grey_accessibilityID(
                  kComposeboxImageGenerationActionAccessibilityIdentifier),
              grey_kindOfClassName(@"ComposeboxMenuListCell"), nil)];
  [[EarlGrey selectElementWithMatcher:
                 grey_accessibilityID(
                     kComposeboxImageGenerationActionAccessibilityIdentifier)]
      performAction:grey_tap()];

  // Verify that the bottom sheet dismisses and the image generation tool chip
  // is active in the Composebox.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:
          grey_accessibilityID(
              kComposeboxImageGenerationButtonAccessibilityIdentifier)];
}

// Tests the Arm 3 bottom sheet with vertical list view for primary attachments
// and navigating to the "More options" secondary page.
- (void)testPlusMenuBottomSheetVerticalListArm3 {
  [ComposeboxAppInterface setFuseboxEligible:YES];
  [ChromeEarlGrey
      loadURL:self.testServer->GetURL(base::StringPrintf(kPageURL, 1))];
  [ChromeEarlGreyUI focusOmnibox];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:ComposeboxMatcher()];

  // Tap the plus button to open the bottom sheet menu.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kComposeboxPlusButtonAccessibilityIdentifier)]
      performAction:grey_tap()];

  // Verify the standalone top "Ask about this page" row, the "Add to your
  // search" section header, and that Gallery, Camera, and Tabs are rendered as
  // vertical list cells rather than carousel cells.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:
          grey_allOf(
              grey_accessibilityID(
                  kComposeboxAttachCurrentTabActionAccessibilityIdentifier),
              grey_accessibilityLabel(l10n_util::GetNSString(
                  IDS_IOS_COMPOSEBOX_ASK_ABOUT_THIS_PAGE_ACTION)),
              grey_kindOfClassName(@"ComposeboxMenuListCell"), nil)];
  [[EarlGrey selectElementWithMatcher:
                 grey_text(l10n_util::GetNSString(
                     IDS_IOS_COMPOSEBOX_MENU_ATTACHMENTS_SECTION_TITLE))]
      assertWithMatcher:grey_sufficientlyVisible()];
  [[EarlGrey
      selectElementWithMatcher:
          grey_allOf(grey_accessibilityID(
                         kComposeboxGalleryActionAccessibilityIdentifier),
                     grey_kindOfClassName(@"ComposeboxMenuListCell"), nil)]
      assertWithMatcher:grey_sufficientlyVisible()];
  [[EarlGrey selectElementWithMatcher:
                 grey_allOf(grey_accessibilityID(
                                kComposeboxCameraActionAccessibilityIdentifier),
                            grey_kindOfClassName(@"ComposeboxMenuListCell"),
                            nil)] assertWithMatcher:grey_sufficientlyVisible()];
  [[EarlGrey
      selectElementWithMatcher:
          grey_allOf(grey_accessibilityID(
                         kComposeboxSelectTabsActionAccessibilityIdentifier),
                     grey_kindOfClassName(@"ComposeboxMenuListCell"), nil)]
      assertWithMatcher:grey_sufficientlyVisible()];
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kComposeboxAIMActionAccessibilityIdentifier)]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Tap "More options" to navigate to the secondary page and select "Create
  // images".
  [[EarlGrey selectElementWithMatcher:PlusMenuMoreOptionsButtonMatcher()]
      performAction:grey_tap()];
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:
          grey_accessibilityID(
              kComposeboxImageGenerationActionAccessibilityIdentifier)];
  [[EarlGrey selectElementWithMatcher:
                 grey_accessibilityID(
                     kComposeboxImageGenerationActionAccessibilityIdentifier)]
      performAction:grey_tap()];

  // Verify that the image generation tool chip is active in the Composebox.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:
          grey_accessibilityID(
              kComposeboxImageGenerationButtonAccessibilityIdentifier)];
}

// Tests the Arm 4 bottom sheet with the large horizontal attachment carousel.
- (void)testPlusMenuBottomSheetLargeCarouselArm4 {
  [ComposeboxAppInterface setFuseboxEligible:YES];
  [ChromeEarlGrey
      loadURL:self.testServer->GetURL(base::StringPrintf(kPageURL, 1))];
  [ChromeEarlGreyUI focusOmnibox];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:ComposeboxMatcher()];

  // Tap the plus button to open the bottom sheet menu.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kComposeboxPlusButtonAccessibilityIdentifier)]
      performAction:grey_tap()];

  // Verify that the attachment items are rendered as carousel cells on the
  // full-menu bottom sheet.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:
          grey_allOf(
              grey_accessibilityID(
                  kComposeboxAttachCurrentTabActionAccessibilityIdentifier),
              grey_kindOfClassName(@"ComposeboxMenuAttachmentCell"), nil)];
  [[EarlGrey
      selectElementWithMatcher:
          grey_allOf(grey_accessibilityID(
                         kComposeboxSelectTabsActionAccessibilityIdentifier),
                     grey_kindOfClassName(@"ComposeboxMenuAttachmentCell"),
                     nil)] assertWithMatcher:grey_sufficientlyVisible()];
  [[EarlGrey
      selectElementWithMatcher:
          grey_allOf(grey_accessibilityID(
                         kComposeboxGalleryActionAccessibilityIdentifier),
                     grey_kindOfClassName(@"ComposeboxMenuAttachmentCell"),
                     nil)] assertWithMatcher:grey_sufficientlyVisible()];

  // Scroll the large horizontal carousel if the trailing Files item is not yet
  // visible on narrower screens.
  id<GREYMatcher> filesCarouselCellMatcher = grey_allOf(
      grey_accessibilityID(kComposeboxAttachFileActionAccessibilityIdentifier),
      grey_kindOfClassName(@"ComposeboxMenuAttachmentCell"), nil);
  NSError* error = nil;
  [[EarlGrey selectElementWithMatcher:filesCarouselCellMatcher]
      assertWithMatcher:grey_sufficientlyVisible()
                  error:&error];
  if (error) {
    [[EarlGrey selectElementWithMatcher:
                   grey_accessibilityID(
                       kComposeboxGalleryActionAccessibilityIdentifier)]
        performAction:grey_swipeFastInDirection(kGREYDirectionLeft)];
    [[EarlGrey selectElementWithMatcher:filesCarouselCellMatcher]
        assertWithMatcher:grey_sufficientlyVisible()];
  }

  // Select AI Mode from the tools section and verify it activates in the
  // Composebox.
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kComposeboxAIMActionAccessibilityIdentifier)]
      performAction:grey_tap()];
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:
          grey_accessibilityID(kComposeboxAIMButtonAccessibilityIdentifier)];
}

// Tests that tapping the attach tabs button opens the tab picker. Ensures that
// the title is set correctly and buttons are correctly enabled or disabled.
- (void)testTabPickerUI {
  [ComposeboxAppInterface setFuseboxEligible:YES];
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  OpenComposeboxTabPicker();

  // Check that the tab picker is visible.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kTabPickerCollectionViewAccessibilityIdentifier)]
      assertWithMatcher:grey_sufficientlyVisible()];
  [[EarlGrey selectElementWithMatcher:
                 grey_text(l10n_util::GetNSString(
                     IDS_IOS_COMPOSEBOX_TAB_PICKER_ADD_TABS_TITLE))]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Check that the current tab cell is visible.
  NSString* pageTitle = [ChromeEarlGrey currentTabTitle];
  id<GREYMatcher> tabMatcher = TabWithTitle(pageTitle);
  [[EarlGrey selectElementWithMatcher:tabMatcher]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Check that the Done button is disabled.
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::NavigationBarDoneButton()]
      assertWithMatcher:grey_allOf(grey_notNil(),
                                   grey_accessibilityTrait(
                                       UIAccessibilityTraitNotEnabled),
                                   nil)];

  // Tap the tab to select it.
  [[EarlGrey selectElementWithMatcher:tabMatcher] performAction:grey_tap()];

  // Check that the Done button is enabled.
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::NavigationBarDoneButton()]
      assertWithMatcher:grey_enabled()];

  // Ensure the tab picker title is updated correctly.
  [[EarlGrey
      selectElementWithMatcher:grey_text(l10n_util::GetPluralNSStringF(
                                   IDS_IOS_TAB_GRID_SELECTED_TABS_TITLE, 1))]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Tap the tab again to deselect it.
  [[EarlGrey selectElementWithMatcher:tabMatcher] performAction:grey_tap()];

  // Check that the Done button is disabled again and the tab picker's title is
  // back to its initial state.
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::NavigationBarDoneButton()]
      assertWithMatcher:grey_allOf(grey_notNil(),
                                   grey_accessibilityTrait(
                                       UIAccessibilityTraitNotEnabled),
                                   nil)];
  [[EarlGrey selectElementWithMatcher:
                 grey_text(l10n_util::GetNSString(
                     IDS_IOS_COMPOSEBOX_TAB_PICKER_ADD_TABS_TITLE))]
      assertWithMatcher:grey_sufficientlyVisible()];
}

// Tests that the empty state view is displayed when only NTPs are available
// (User should not be able to attach NTPs to the composebox). It also ensure
// that the user can dismiss the view.
- (void)testTabPickerEmptyStateView {
  [ComposeboxAppInterface setFuseboxEligible:YES];
  [ChromeEarlGrey closeAllNormalTabs];
  [ChromeEarlGrey openNewTab];
  [ChromeEarlGrey waitForMainTabCount:1];
  [ChromeEarlGrey openNewTab];
  [ChromeEarlGrey waitForMainTabCount:2];

  OpenComposeboxTabPicker();

  // Check that the empty state view is visible.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kTabPickerEmptyStateViewAccessibilityIdentifier)]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Check that the Done button is disabled and Cancel is enabled.
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::NavigationBarDoneButton()]
      assertWithMatcher:grey_allOf(grey_notNil(),
                                   grey_accessibilityTrait(
                                       UIAccessibilityTraitNotEnabled),
                                   nil)];
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::NavigationBarCancelButton()]
      performAction:grey_tap()];

  // Check that the tab picker is not visible anymore.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kTabPickerCollectionViewAccessibilityIdentifier)]
      assertWithMatcher:grey_notVisible()];
}

// Tests that multiple tabs selected from the tab picker are displayed in the
// carousel, the attachment limit is respected, and the AIM button is visible.

- (void)testAttachMultipleTabsAndLimit {
  [ComposeboxAppInterface setFuseboxEligible:YES];
  [ComposeboxAppInterface setTabUploadAutoSucceed:YES];
  std::vector<GURL> URLS;
  NSUInteger totalNumberOfTabs = kAttachmentLimit + 1;
  [ChromeEarlGrey closeAllNormalTabs];
  for (NSUInteger i = 0; i < totalNumberOfTabs; ++i) {
    URLS.push_back(
        self.testServer->GetURL(base::StringPrintf(kPageURL, i + 1)));
    [ChromeEarlGrey openNewTab];
    [ChromeEarlGrey loadURL:URLS[i]];
    [ChromeEarlGrey
        waitForWebStateContainingText:base::StringPrintf(kPageContent, i + 1)];
    // Ensure title is also updated.
    ConditionBlock titleCondition = ^{
      return [[ChromeEarlGrey currentTabTitle]
          containsString:base::SysUTF8ToNSString(
                             base::StringPrintf(kPageTitle, i + 1))];
    };
    GREYAssert(base::test::ios::WaitUntilConditionOrTimeout(
                   base::test::ios::kWaitForPageLoadTimeout, titleCondition),
               @"Page title failed to update.");
  }
  [ChromeEarlGrey waitForMainTabCount:totalNumberOfTabs];
  OpenComposeboxTabPicker();

  // Ensure the current selected tab is visible as the tab picker requires to
  // scroll to the bottom to see the current tab.
  NSString* currentPageTitle = base::SysUTF8ToNSString(
      base::StringPrintf(kPageTitle, totalNumberOfTabs));
  NSError* error = nil;
  [[EarlGrey selectElementWithMatcher:TabWithTitle(currentPageTitle)]
      assertWithMatcher:grey_sufficientlyVisible()
                  error:&error];
  if (error) {
    [[EarlGrey selectElementWithMatcher:
                   grey_accessibilityID(
                       kTabPickerCollectionViewAccessibilityIdentifier)]
        performAction:grey_scrollToContentEdge(kGREYContentEdgeBottom)];
    [[EarlGrey selectElementWithMatcher:TabWithTitle(currentPageTitle)]
        assertWithMatcher:grey_sufficientlyVisible()];
  }

  // Select all tabs up to the limit (aka from tab 11 to tab 2 included).
  for (NSUInteger i = totalNumberOfTabs; i > 1; --i) {
    NSString* pageTitle =
        base::SysUTF8ToNSString(base::StringPrintf(kPageTitle, i));
    SelectTabInTabPickerWithTitle(pageTitle);
    [[EarlGrey
        selectElementWithMatcher:grey_text(l10n_util::GetPluralNSStringF(
                                     IDS_IOS_TAB_GRID_SELECTED_TABS_TITLE,
                                     totalNumberOfTabs - i + 1))]
        assertWithMatcher:grey_sufficientlyVisible()];
  }

  // Attempt to select one more tab than the limit and verify the error snackbar
  // is displayed.
  NSString* firstPageTitle =
      base::SysUTF8ToNSString(base::StringPrintf(kPageTitle, 1));
  SelectTabInTabPickerWithTitle(firstPageTitle);
  [[EarlGrey selectElementWithMatcher:chrome_test_util::SnackbarViewMatcher()]
      assertWithMatcher:grey_sufficientlyVisible()];
  [[EarlGrey
      selectElementWithMatcher:grey_text(l10n_util::GetPluralNSStringF(
                                   IDS_IOS_COMPOSEBOX_MAXIMUM_TABS_REACHED,
                                   kAttachmentLimit))]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Verify that kAttachmentLimit tabs are selected.
  [[EarlGrey selectElementWithMatcher:grey_text(l10n_util::GetPluralNSStringF(
                                          IDS_IOS_TAB_GRID_SELECTED_TABS_TITLE,
                                          kAttachmentLimit))]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Attach the selected tabs.
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::NavigationBarDoneButton()]
      performAction:grey_tap()];

  // Verify the AIM button is visible in the composebox.
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID(
                                   kComposeboxAIMButtonAccessibilityIdentifier)]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Check all attachments.
  for (NSUInteger i = totalNumberOfTabs; i > 1; --i) {
    NSString* pageTitle =
        base::SysUTF8ToNSString(base::StringPrintf(kPageTitle, i));
    VerifyTabIsAttachedWithTitle(pageTitle);
  }

  // Ensure there is not another item attached.
  [[EarlGrey selectElementWithMatcher:TabCellAttachmentMatcherWithTitle(
                                          firstPageTitle)]
      assertWithMatcher:grey_nil()];
}

// Tests that an unrealized tab (e.g., after an app restart) can be successfully
// attached without timing out. (Regression test for crbug.com/525358986).
- (void)testAttachUnrealizedTab {
  [ComposeboxAppInterface setFuseboxEligible:YES];
  [ComposeboxAppInterface setTabUploadAutoSucceed:YES];

  [ChromeEarlGrey closeAllNormalTabs];

  // Open the first tab and load a page.
  [ChromeEarlGrey openNewTab];
  GURL firstURL = self.testServer->GetURL(base::StringPrintf(kPageURL, 1));
  [ChromeEarlGrey loadURL:firstURL];
  [ChromeEarlGrey
      waitForWebStateContainingText:base::StringPrintf(kPageContent, 1)];

  // Open a second tab and load a page. The first tab will be in the background.
  GURL secondURL = self.testServer->GetURL(base::StringPrintf(kPageURL, 2));
  [ChromeEarlGrey openNewTab];
  [ChromeEarlGrey loadURL:secondURL];
  [ChromeEarlGrey
      waitForWebStateContainingText:base::StringPrintf(kPageContent, 2)];

  // Restart the application to trigger session restoration.
  // After restart, the first tab will be restored in an unrealized state.
  // Note: Using ForceRelaunchByKilling instead of
  // triggerRestoreByRestartingApplication to prevent the test from crashing
  // during graceful termination on iOS 18. See crbug.com/527964556.
  [ChromeEarlGrey saveSessionImmediately];

  AppLaunchConfiguration config = [self appConfigurationForTestCase];
  config.relaunch_policy = ForceRelaunchByKilling;
  [[AppLaunchManager sharedManager] ensureAppLaunchedWithConfiguration:config];

  [ComposeboxAppInterface setFuseboxEligible:YES];
  [ComposeboxAppInterface setTabUploadAutoSucceed:YES];

  // Ensure the second tab is fully loaded after restart.
  [ChromeEarlGrey
      waitForWebStateContainingText:base::StringPrintf(kPageContent, 2)];

  // Open the Tab Picker from the Composebox.
  OpenComposeboxTabPicker();

  // Select the first tab (which is currently unrealized).
  NSString* firstPageTitle =
      base::SysUTF8ToNSString(base::StringPrintf(kPageTitle, 1));
  SelectTabInTabPickerWithTitle(firstPageTitle);

  // Attach the selected tab.
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::NavigationBarDoneButton()]
      performAction:grey_tap()];

  // Verify that the tab was successfully attached.
  // If the bug is present, this will fail/timeout because the tab never loads.
  VerifyTabIsAttachedWithTitle(firstPageTitle);
}

// Tests that cancelling the tab picker records the manual user exit outcome
// metric.
- (void)testTabPickerCancelOutcomeMetric {
  GREYAssertNil([MetricsAppInterface setupHistogramTester],
                @"Failed to setup histogram tester.");
  [self addTeardownBlock:^{
    GREYAssertNil([MetricsAppInterface releaseHistogramTester],
                  @"Failed to release histogram tester.");
  }];

  [ComposeboxAppInterface setFuseboxEligible:YES];
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  OpenComposeboxTabPicker();

  // Tap the cancel button in the navigation bar.
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::NavigationBarCancelButton()]
      performAction:grey_tap()];

  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:ComposeboxMatcher()];

  GREYAssertNil(
      [MetricsAppInterface
          expectUniqueSampleWithCount:1
                            forBucket:
                                static_cast<int>(
                                    MobileFuseboxPickerOutcome::kManualUserExit)
                         forHistogram:
                             @"Omnibox.MobileFusebox.PickerOutcome.Tabs"],
      @"Failed to record manual user exit metric for tab picker cancellation.");
}

// Tests that a `javascript:` URL accepted in the Composebox runs on the current
// page when the page didn't change while the Composebox was open.
- (void)testJavaScriptURLRunsOnUnchangedPage {
  [ChromeEarlGrey
      loadURL:self.testServer->GetURL(base::StringPrintf(kPageURL, 1))];
  [ChromeEarlGrey
      waitForWebStateContainingText:base::StringPrintf(kPageContent, 1)];

  [ChromeEarlGreyUI focusOmnibox];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:ComposeboxMatcher()];
  TypeAndAcceptJavaScriptURL();

  [ChromeEarlGrey waitForWebStateContainingText:kJavaScriptURLExecutedText];
}

// Tests that a `javascript:` URL accepted in the Composebox doesn't run if the
// tab navigated to another page while the Composebox was covering it.
- (void)testJavaScriptURLBlockedAfterBackgroundNavigation {
  [ChromeEarlGrey
      loadURL:self.testServer->GetURL(base::StringPrintf(kPageURL, 1))];
  [ChromeEarlGreyUI focusOmnibox];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:ComposeboxMatcher()];

  // Navigate the tab from a page script while the Composebox covers it.
  NSString* otherPagePath =
      base::SysUTF8ToNSString(base::StringPrintf(kPageURL, 2));
  [ChromeEarlGrey
      evaluateJavaScriptForSideEffect:
          [NSString
              stringWithFormat:@"window.location.href = '%@';", otherPagePath]];
  const std::string otherPageContent = base::StringPrintf(kPageContent, 2);
  [ChromeEarlGrey waitForWebStateContainingText:otherPageContent];
  [ChromeEarlGrey waitForPageToFinishLoading];
  [[EarlGrey selectElementWithMatcher:ComposeboxMatcher()]
      assertWithMatcher:grey_notNil()];

  TypeAndAcceptJavaScriptURL();

  // Waiting for `otherPageContent` would pass vacuously, as the page already
  // shows it. Instead, read the page content once the Composebox is dismissed:
  // the typed script, if not blocked, was sent to the page before the
  // dismissal, and scripts run in order, so it would have run before this read.
  base::Value result =
      [ChromeEarlGrey evaluateJavaScript:@"document.body.innerText"];
  GREYAssertTrue(result.is_string(), @"Unexpected result type.");
  GREYAssertEqualObjects(base::SysUTF8ToNSString(otherPageContent),
                         base::SysUTF8ToNSString(result.GetString()),
                         @"The `javascript:` URL ran on the new page.");
}

// Tests that a `javascript:` URL accepted in the Composebox runs on an
// about:blank page that didn't change while the Composebox was open.
- (void)testJavaScriptURLRunsOnUnchangedAboutBlankPage {
  [ChromeEarlGrey
      loadURL:self.testServer->GetURL(base::StringPrintf(kPageURL, 1))];
  NavigateToAboutBlankFromPage();

  [ChromeEarlGreyUI focusOmnibox];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:ComposeboxMatcher()];
  TypeAndAcceptJavaScriptURL();

  [ChromeEarlGrey waitForWebStateContainingText:kJavaScriptURLExecutedText];
}

// Tests that a `javascript:` URL accepted in the Composebox doesn't run on
// another about:blank page than the one the tab was on when the Composebox was
// opened. Both pages have the same URL, but about:blank pages can have
// different origins.
- (void)testJavaScriptURLBlockedOnReplacedAboutBlankPage {
  [ChromeEarlGrey
      loadURL:self.testServer->GetURL(base::StringPrintf(kPageURL, 1))];
  NavigateToAboutBlankFromPage();
  [ChromeEarlGrey
      evaluateJavaScriptForSideEffect:@"window.isInitialPage = true;"];
  [ChromeEarlGreyUI focusOmnibox];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:ComposeboxMatcher()];

  // Replace the about:blank page while the Composebox covers it, by going to
  // another page, which then goes to about:blank.
  const GURL otherPageURL =
      self.testServer->GetURL(base::StringPrintf(kPageURL, 2));
  [ChromeEarlGrey
      evaluateJavaScriptForSideEffect:
          [NSString
              stringWithFormat:@"window.location.href = '%@';",
                               base::SysUTF8ToNSString(otherPageURL.spec())]];
  [ChromeEarlGrey
      waitForWebStateContainingText:base::StringPrintf(kPageContent, 2)];
  NavigateToAboutBlankFromPage();
  base::Value isInitialPage =
      [ChromeEarlGrey evaluateJavaScript:@"window.isInitialPage === true"];
  GREYAssertTrue(isInitialPage.is_bool() && !isInitialPage.GetBool(),
                 @"The about:blank page wasn't replaced.");
  [[EarlGrey selectElementWithMatcher:ComposeboxMatcher()]
      assertWithMatcher:grey_notNil()];

  TypeAndAcceptJavaScriptURL();

  // As above, read the page content once the Composebox is dismissed.
  base::Value result =
      [ChromeEarlGrey evaluateJavaScript:@"document.body.innerText"];
  GREYAssertTrue(result.is_string(), @"Unexpected result type.");
  GREYAssertEqualObjects(@"", base::SysUTF8ToNSString(result.GetString()),
                         @"The `javascript:` URL ran on the new page.");
}

// Tests that dragging a tab from another window's Tab Grid into the Composebox
// attaches it to the Composebox carousel.
- (void)testTabDragAndDropMultiWindowAttachesTab {
  if (![ChromeEarlGrey areMultipleWindowsSupported]) {
    EARL_GREY_TEST_SKIPPED(@"Multiple windows can't be opened.");
  }

  [self setUpMultiWindow];
  [ComposeboxAppInterface setTabUploadAutoSucceed:YES];

  // Load an eligible URL for the Composebox context (New Tab Page is not
  // eligible).
  NSString* pageTitle = LoadPageAndShowTabSwitcher(self.testServer);

  OpenSecondWindowWithComposebox();
  DragFirstTabFromWindowZeroToComposeboxInWindowOne();

  // Verify that the dropped tab appears in the Composebox carousel.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:TabCellAttachmentMatcherWithTitle(
                                              pageTitle)];
  VerifyTabIsAttachedWithTitle(pageTitle);
}

// Tests that dragging an incognito tab from another window's Tab Grid into a
// regular Composebox does not attach it.
- (void)testDragAndDropForbiddenBetweenRegularAndIncognito {
  if (![ChromeEarlGrey areMultipleWindowsSupported]) {
    EARL_GREY_TEST_SKIPPED(@"Multiple windows can't be opened.");
  }

  [self setUpMultiWindow];

  // Load an eligible URL in an incognito tab (close normal tabs so GridCell0 in
  // Window 0 unambiguously matches the incognito tab).
  [ChromeEarlGrey closeAllNormalTabs];
  [ChromeEarlGrey openNewIncognitoTab];
  NSString* pageTitle = LoadPageAndShowTabSwitcher(self.testServer);

  OpenSecondWindowWithComposebox();
  DragFirstTabFromWindowZeroToComposeboxInWindowOne();

  // Verify that the dropped tab does not appear in the Composebox carousel.
  [[EarlGrey
      selectElementWithMatcher:TabCellAttachmentMatcherWithTitle(pageTitle)]
      assertWithMatcher:grey_nil()];
}

// Tests that dragging a tab from another window's Tab Grid into the Composebox
// does not attach it when image generation mode is active.
- (void)testTabDragAndDropRejectedInImageGenerationMode {
  if (![ChromeEarlGrey areMultipleWindowsSupported]) {
    EARL_GREY_TEST_SKIPPED(@"Multiple windows can't be opened.");
  }

  [self setUpMultiWindow];
  [self addTeardownBlock:^{
    [ComposeboxAppInterface resetDefaultTools];
  }];
  [ComposeboxAppInterface
      setToolEnabled:YES
         forToolMode:omnibox::ToolMode::TOOL_MODE_IMAGE_GEN];

  NSString* pageTitle = LoadPageAndShowTabSwitcher(self.testServer);

  OpenSecondWindowWithComposebox();

  // Use XCUI tap for the plus button in Window 1 because EarlGrey orders
  // windows of different scenes arbitrarily during visibility checks.
  GREYAssertTrue(chrome_test_util::TapAtOffsetOf(
                     kComposeboxPlusButtonAccessibilityIdentifier, 1,
                     CGVectorMake(0.5, 0.5)),
                 @"Failed to tap plus button in window 1.");
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:
          grey_accessibilityID(
              kComposeboxImageGenerationActionAccessibilityIdentifier)];
  [[EarlGrey selectElementWithMatcher:
                 grey_accessibilityID(
                     kComposeboxImageGenerationActionAccessibilityIdentifier)]
      performAction:grey_tap()];
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:
          grey_accessibilityID(
              kComposeboxImageGenerationButtonAccessibilityIdentifier)];

  DragFirstTabFromWindowZeroToComposeboxInWindowOne();

  // Verify that the dropped tab does not appear in the Composebox carousel.
  [[EarlGrey
      selectElementWithMatcher:TabCellAttachmentMatcherWithTitle(pageTitle)]
      assertWithMatcher:grey_nil()];
}

#pragma mark - Private

// Registers fullscreen teardown, positions Window 0 on the left on iOS 26+ so a
// second window can sit beside it without overlapping, and enables Composebox
// eligibility. Call while Window 0 is on the New Tab Page.
- (void)setUpMultiWindow {
  [self addTeardownBlock:^{
    RestoreFullscreenMode();
  }];
  if (@available(iOS 26.0, *)) {
    [ChromeMultitaskingTestUtil
        positionWindowWithNumber:0
                          onSide:ChromeMultitaskingWindowSide::kLeft];
  }
  [ComposeboxAppInterface setFuseboxEligible:YES];
}

@end

#pragma mark - ComposeboxEligiblityTestCase

@interface ComposeboxEligiblityTestCase : ChromeTestCase
@end

@implementation ComposeboxEligiblityTestCase

- (void)setUp {
  [super setUp];
  [self addTeardownBlock:^{
    [ComposeboxAppInterface resetDefaultTools];
    [ComposeboxAppInterface setTabUploadAutoSucceed:NO];
  }];
  self.testServer->RegisterRequestHandler(
      base::BindRepeating(&StandardResponse));
  GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
}

- (AppLaunchConfiguration)appConfigurationForTestCase {
  AppLaunchConfiguration config = [super appConfigurationForTestCase];
  config.features_enabled.push_back(kAssistantContainer);
  config.features_enabled.push_back(kAimCobrowse);
  config.features_enabled.push_back(omnibox::kContextManagementInComposebox);
  // Only rely on local conditions for AIM eligibility, so disable the
  // server-side checks.
  config.features_disabled.push_back(omnibox::kAimServerEligibilityEnabled);
  return config;
}

// Tests that the image generation action is not available when not eligible.
- (void)testComposeboxCreateImageNotEligible {
  [ComposeboxAppInterface setFuseboxEligible:YES];
  [ComposeboxAppInterface
      setToolEnabled:NO
         forToolMode:omnibox::ToolMode::TOOL_MODE_IMAGE_GEN];

  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  [ChromeEarlGreyUI focusOmnibox];

  // Wait for the composebox to be visible.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:ComposeboxMatcher()];

  // Tap the plus button.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kComposeboxPlusButtonAccessibilityIdentifier)]
      performAction:grey_tap()];

  // Verify that the "Create image" action is NOT visible.
  [[EarlGrey selectElementWithMatcher:
                 grey_accessibilityID(
                     kComposeboxImageGenerationActionAccessibilityIdentifier)]
      assertWithMatcher:grey_notVisible()];
}

// Tests that a tab cannot be attached when in image generation mode, and that
// image generation mode can be entered after attachments are removed.
- (void)testNoTabAttachmentsInImageGeneration {
  [ComposeboxAppInterface setFuseboxEligible:YES];
  [ComposeboxAppInterface setTabUploadAutoSucceed:YES];
  [ComposeboxAppInterface
      setToolEnabled:YES
         forToolMode:omnibox::ToolMode::TOOL_MODE_IMAGE_GEN];

  // Add a tab and attach it.
  [ChromeEarlGrey closeAllNormalTabs];
  GURL URL = self.testServer->GetURL(base::StringPrintf(kPageURL, 1));
  [ChromeEarlGrey openNewTab];
  [ChromeEarlGrey loadURL:URL];
  [ChromeEarlGrey
      waitForWebStateContainingText:base::StringPrintf(kPageContent, 1)];
  OpenComposeboxTabPicker();
  NSString* pageTitle =
      base::SysUTF8ToNSString(base::StringPrintf(kPageTitle, 1));
  SelectTabInTabPickerWithTitle(pageTitle);
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::NavigationBarDoneButton()]
      performAction:grey_tap()];
  VerifyTabIsAttachedWithTitle(pageTitle);

  // Wait for the Send button to be enabled so that the asynchronous tab upload
  // and `InputStateModel` tool-disabling update have completed before checking
  // the `+` menu.
  id<GREYMatcher> sendButtonMatcher = grey_allOf(
      grey_accessibilityID(kComposeboxSendButtonAccessibilityIdentifier),
      grey_enabled(), grey_sufficientlyVisible(), nil);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:sendButtonMatcher];

  // Display the plus menu to verify that the image generation action is
  // disabled. This mode only supports a single image attachment, making it
  // incompatible with the currently attached tab.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kComposeboxPlusButtonAccessibilityIdentifier)]
      performAction:grey_tap()];
  [[EarlGrey selectElementWithMatcher:
                 grey_accessibilityID(
                     kComposeboxImageGenerationActionAccessibilityIdentifier)]
      assertWithMatcher:grey_allOf(grey_notNil(),
                                   grey_accessibilityTrait(
                                       UIAccessibilityTraitNotEnabled),
                                   nil)];

  // Tap somewhere to dismiss the plus button menu.
  [[EarlGrey selectElementWithMatcher:ComposeboxMatcher()]
      performAction:grey_tap()];

  // Remove the attachment and switch to image generation mode.
  RemoveAttachmentWithTitle(pageTitle);
  [[EarlGrey
      selectElementWithMatcher:TabCellAttachmentMatcherWithTitle(pageTitle)]
      assertWithMatcher:grey_notVisible()];
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kComposeboxPlusButtonAccessibilityIdentifier)]
      performAction:grey_tap()];
  [[EarlGrey selectElementWithMatcher:
                 grey_accessibilityID(
                     kComposeboxImageGenerationActionAccessibilityIdentifier)]
      performAction:grey_tap()];

  // Verify that the image generation button is visible in the composebox.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:
          grey_accessibilityID(
              kComposeboxImageGenerationButtonAccessibilityIdentifier)];

  // Verify that the "Select tabs" action is disabled and the "Create Image"
  // action is selected.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kComposeboxPlusButtonAccessibilityIdentifier)]
      performAction:grey_tap()];
  [[EarlGrey
      selectElementWithMatcher:
          grey_allOf(grey_accessibilityID(
                         kComposeboxSelectTabsActionAccessibilityIdentifier),
                     grey_sufficientlyVisible(), nil)]
      assertWithMatcher:grey_allOf(grey_notNil(),
                                   grey_accessibilityTrait(
                                       UIAccessibilityTraitNotEnabled),
                                   nil)];
  [[EarlGrey
      selectElementWithMatcher:
          grey_allOf(
              grey_accessibilityID(
                  kComposeboxImageGenerationActionAccessibilityIdentifier),
              grey_sufficientlyVisible(), nil)]
      assertWithMatcher:grey_allOf(grey_notNil(),
                                   grey_accessibilityTrait(
                                       UIAccessibilityTraitSelected),
                                   nil)];
}

// Tests that image generation action is present when eligible.
- (void)testComposeboxCreateImageEligible {
  [ComposeboxAppInterface setFuseboxEligible:YES];
  [ComposeboxAppInterface
      setToolEnabled:YES
         forToolMode:omnibox::ToolMode::TOOL_MODE_IMAGE_GEN];

  [ChromeEarlGrey loadURL:self.testServer->GetURL("/")];
  [ChromeEarlGreyUI focusOmnibox];

  // Wait for the composebox to be visible.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:ComposeboxMatcher()];

  // Tap the plus button.
  [[EarlGrey
      selectElementWithMatcher:
          grey_accessibilityID(kComposeboxPlusButtonAccessibilityIdentifier)]
      performAction:grey_tap()];

  // Tap the "Create image" button.
  [[EarlGrey selectElementWithMatcher:
                 grey_accessibilityID(
                     kComposeboxImageGenerationActionAccessibilityIdentifier)]
      performAction:grey_tap()];

  // Verify that the image generation button is visible.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:
          grey_accessibilityID(
              kComposeboxImageGenerationButtonAccessibilityIdentifier)];
}

// Tests that the tab picker scrolls to the active tab when opened with many
// tabs.
- (void)testTabPickerScrollsToActiveTab {
  [ComposeboxAppInterface setFuseboxEligible:YES];

  // Close all normal tabs and open 10 tabs.
  [ChromeEarlGrey closeAllNormalTabs];
  NSUInteger totalNumberOfTabs = 10;
  std::vector<GURL> URLS;

  for (NSUInteger i = 0; i < totalNumberOfTabs; ++i) {
    URLS.push_back(
        self.testServer->GetURL(base::StringPrintf(kPageURL, i + 1)));
    [ChromeEarlGrey openNewTab];
    [ChromeEarlGrey loadURL:URLS[i]];
    [ChromeEarlGrey waitForPageToFinishLoading];
  }

  // Wait for the last tab to load to ensure it has the correct title and the
  // grid is populated.
  [ChromeEarlGrey
      waitForWebStateContainingText:base::StringPrintf(kPageContent,
                                                       totalNumberOfTabs)];
  ConditionBlock titleCondition = ^{
    return [[ChromeEarlGrey currentTabTitle]
        containsString:base::SysUTF8ToNSString(
                           base::StringPrintf(kPageTitle, totalNumberOfTabs))];
  };
  GREYAssert(base::test::ios::WaitUntilConditionOrTimeout(
                 base::test::ios::kWaitForPageLoadTimeout, titleCondition),
             @"Page title failed to update.");

  [ChromeEarlGrey waitForMainTabCount:totalNumberOfTabs];

  OpenComposeboxTabPicker();

  // The last tab opened is the active one.
  NSString* currentPageTitle = base::SysUTF8ToNSString(
      base::StringPrintf(kPageTitle, totalNumberOfTabs));

  // Check that the last tab is visible.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:grey_allOf(
                                              TabWithTitle(currentPageTitle),
                                              grey_sufficientlyVisible(), nil)
                                  timeout:base::Seconds(10)];
}

@end
