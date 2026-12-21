// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <memory>
#import <string>

#import "base/functional/bind.h"
#import "base/strings/stringprintf.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_control_state.h"
#import "ios/chrome/browser/intelligence/actor/tools/test/actor_app_interface.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey_ui.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "net/test/embedded_test_server/http_request.h"
#import "net/test/embedded_test_server/http_response.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"

namespace {

constexpr char kPage1Path[] = "/firstURL";
constexpr char kPage2Path[] = "/secondURL";
constexpr char kPage1Title[] = "Page 1";
constexpr char kPage2Title[] = "Page 2";
constexpr char kPage1Content[] = "Test Page 1 content";
constexpr char kPage2Content[] = "Test Page 2 content";

// Provides HTML responses for test pages.
std::unique_ptr<net::test_server::HttpResponse> HandleHistoryTestRequest(
    const net::test_server::HttpRequest& request) {
  auto http_response = std::make_unique<net::test_server::BasicHttpResponse>();
  http_response->set_code(net::HTTP_OK);
  http_response->set_content_type("text/html");

  constexpr char kPageFormat[] =
      "<html><head><title>%s</title></head><body>%s</body></html>";
  if (request.relative_url == kPage1Path) {
    http_response->set_content(
        base::StringPrintf(kPageFormat, kPage1Title, kPage1Content));
    return http_response;
  }
  if (request.relative_url == kPage2Path) {
    http_response->set_content(
        base::StringPrintf(kPageFormat, kPage2Title, kPage2Content));
    return http_response;
  }
  return nullptr;
}

// Matcher for an actor-initiated history entry, whose accessibility label
// includes the localized action subtitle between the title and URL.
id<GREYMatcher> ActorHistoryEntry(const GURL& url, const std::string& title) {
  std::string title_with_actor_label =
      title + ", " +
      l10n_util::GetStringUTF8(IDS_IOS_HISTORY_ACTOR_VISIT_LABEL);
  return chrome_test_util::HistoryEntry(url, title_with_actor_label);
}

// Opens the browsing history panel from the tools menu.
void OpenHistoryPanel() {
  [ChromeEarlGreyUI openToolsMenu];
  [ChromeEarlGreyUI
      tapToolsMenuButton:chrome_test_util::HistoryDestinationButton()];
}

}  // namespace

// Tests for actor-initiated visits in the History UI.
@interface ActorHistoryTestCase : ChromeTestCase
@end

@implementation ActorHistoryTestCase {
  GURL _URL1;
  GURL _URL2;
}

#pragma mark - ChromeTestCase

- (AppLaunchConfiguration)appConfigurationForTestCase {
  AppLaunchConfiguration config = [super appConfigurationForTestCase];
  config.features_enabled.push_back(kActorTools);
  return config;
}

- (void)setUp {
  [super setUp];
  self.testServer->RegisterRequestHandler(
      base::BindRepeating(&HandleHistoryTestRequest));
  GREYAssertTrue(self.testServer->Start(), @"Server did not start.");

  _URL1 = self.testServer->GetURL(kPage1Path);
  _URL2 = self.testServer->GetURL(kPage2Path);

  if (![ChromeTestCase forceRestartAndWipe]) {
    [ChromeEarlGrey clearBrowsingHistory];
  }
}

- (void)tearDownHelper {
  [ActorAppInterface setControlState:actor::ActorControlState::kInactive
                  forWebStateAtIndex:0];

  NSError* error = nil;
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::NavigationBarDoneButton()]
      performAction:grey_tap()
              error:&error];

  [ChromeEarlGrey killWebKitNetworkProcess];
  [super tearDownHelper];
}

#pragma mark - Tests

// Tests that visits made while a tab is actor-controlled appear in History with
// the "Gemini action" subtitle, while normal browsed visits do not.
- (void)testActorVisitDisplayedWithActorLabel {
  if ([ChromeEarlGrey isIPadIdiom]) {
    // TODO(crbug.com/590877582): Enable on iPad once tablet form factor is
    // supported.
    EARL_GREY_TEST_SKIPPED(@"Actor is not yet supported on iPad.");
  }

  [ChromeEarlGrey loadURL:_URL1];
  [ChromeEarlGrey waitForWebStateContainingText:kPage1Content];

  [ActorAppInterface setControlState:actor::ActorControlState::kActorControlled
                  forWebStateAtIndex:0];
  [ChromeEarlGrey loadURL:_URL2];
  [ChromeEarlGrey waitForWebStateContainingText:kPage2Content];
  [ActorAppInterface setControlState:actor::ActorControlState::kInactive
                  forWebStateAtIndex:0];

  OpenHistoryPanel();

  [[EarlGrey selectElementWithMatcher:chrome_test_util::HistoryEntry(
                                          _URL1, kPage1Title)]
      assertWithMatcher:grey_notNil()];
  [[EarlGrey selectElementWithMatcher:ActorHistoryEntry(_URL1, kPage1Title)]
      assertWithMatcher:grey_nil()];
  [[EarlGrey selectElementWithMatcher:ActorHistoryEntry(_URL2, kPage2Title)]
      assertWithMatcher:grey_notNil()];
  [[EarlGrey selectElementWithMatcher:chrome_test_util::HistoryEntry(
                                          _URL2, kPage2Title)]
      assertWithMatcher:grey_nil()];
}

// Tests that a user visit and an actor visit to the same page on the same day
// are displayed as separate entries in History.
- (void)testActorAndUserVisitsToSamePageDisplayedSeparately {
  if ([ChromeEarlGrey isIPadIdiom]) {
    // TODO(crbug.com/590877582): Enable on iPad once tablet form factor is
    // supported.
    EARL_GREY_TEST_SKIPPED(@"Actor is not yet supported on iPad.");
  }

  [ChromeEarlGrey loadURL:_URL1];
  [ChromeEarlGrey waitForWebStateContainingText:kPage1Content];

  [ActorAppInterface setControlState:actor::ActorControlState::kActorControlled
                  forWebStateAtIndex:0];
  [ChromeEarlGrey loadURL:_URL1];
  [ChromeEarlGrey waitForWebStateContainingText:kPage1Content];
  [ActorAppInterface setControlState:actor::ActorControlState::kInactive
                  forWebStateAtIndex:0];

  OpenHistoryPanel();

  [[EarlGrey selectElementWithMatcher:chrome_test_util::HistoryEntry(
                                          _URL1, kPage1Title)]
      assertWithMatcher:grey_notNil()];
  [[EarlGrey selectElementWithMatcher:ActorHistoryEntry(_URL1, kPage1Title)]
      assertWithMatcher:grey_notNil()];
}

@end
