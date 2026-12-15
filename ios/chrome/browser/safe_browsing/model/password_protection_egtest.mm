// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <Foundation/Foundation.h>

#import <string>

#import "base/ios/ios_util.h"
#import "base/strings/strcat.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "base/time/time.h"
#import "components/policy/policy_constants.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/passwords/model/password_manager_app_interface.h"
#import "ios/chrome/browser/passwords/password_breach/public/password_breach_constants.h"
#import "ios/chrome/browser/policy/model/policy_earl_grey_utils.h"
#import "ios/chrome/browser/safe_browsing/model/safe_browsing_app_interface.h"
#import "ios/chrome/common/ui/elements/form_input_accessory_view.h"
#import "ios/chrome/test/earl_grey/chrome_actions.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/chrome/test/scoped_eg_synchronization_disabler.h"
#import "ios/testing/earl_grey/app_launch_configuration.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "ios/web/public/test/element_selector.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "net/test/embedded_test_server/http_request.h"
#import "net/test/embedded_test_server/http_response.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"

namespace {

constexpr char kInputPage[] = "Input";
constexpr char kInputElement[] = "input";
constexpr char kChangePasswordPath[] = "/change_password.html";

id<GREYMatcher> PasswordProtectionMatcher() {
  return grey_accessibilityID(kPasswordProtectionViewAccessibilityIdentifier);
}

// Request handler for net::EmbeddedTestServer that serves a simple input
// textfield.
std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
    const net::test_server::HttpRequest& request) {
  constexpr char kSubmittedPath[] = "/submitted.html";
  auto http_response = std::make_unique<net::test_server::BasicHttpResponse>();
  if (request.relative_url.find(kChangePasswordPath) != std::string::npos) {
    http_response->set_content(base::StrCat(
        {"<!DOCTYPE html><html><body>Change password form."
         "<form name='login_form' id='signup_form' action='",
         kSubmittedPath,
         "'>"
         "<input type='text' name='username' id='un' "
         "value='enterprise@example.com'><br/>"
         "<input type='password' name='password' id='pw' "
         "value='Secretpass'><br/>"
         "<button id='submit_button' value='Submit'>Submit</button>"
         "</form></body></html>"}));
  } else if (request.relative_url.find(kSubmittedPath) != std::string::npos) {
    http_response->set_content(
        "<!DOCTYPE html><html><body>Submitted</body></html>");
  } else if (request.relative_url.find("bypass=true") != std::string::npos) {
    http_response->set_content(
        "Input: <input type='text' id='input'>"
        "<script>"
        "  document.getElementById('input').addEventListener('keydown', "
        "function(e) {"
        "    if ((e.metaKey || e.ctrlKey) && e.key.toLowerCase() === 'v') {"
        "      e.preventDefault();"
        "      navigator.clipboard.readText().then(text => {"
        "        document.getElementById('input').value = text;"
        "      });"
        "    }"
        "  });"
        "</script>");
  } else if (request.relative_url.find("overwrite=true") != std::string::npos) {
    http_response->set_content(
        "Input: <input type='text' id='input'>"
        "<script>"
        "  window.addEventListener('keydown', function(e) {"
        "    if ((e.metaKey || e.ctrlKey) && e.key.toLowerCase() === 'v') {"
        "      e.preventDefault();"
        "      navigator.clipboard.writeText('overwritten_text');"
        "    }"
        "  }, true);"
        "</script>");
  } else if (request.relative_url.find("preventDefault=true") !=
             std::string::npos) {
    http_response->set_content(
        "Input: <input type='text' id='input'>"
        "<script>"
        "  document.getElementById('input').addEventListener('keydown', "
        "function(e) {"
        "    e.preventDefault();"
        "    if (e.key.length === 1) {"
        "      document.getElementById('input').value += e.key;"
        "    }"
        "  });"
        "</script>");
  } else {
    http_response->set_content("Input: <input type='text' id='input'>");
  }
  http_response->set_content_type("text/html");
  return http_response;
}
}  // namespace

// Tests PhishGuard saved password reuse protection.
@interface PasswordProtectionTestCase : ChromeTestCase {
  // A URL that is treated as an unsafe phishing page by PhishGuard.
  GURL _phishingURL;
  // A URL that is allow listed by PhishGuard.
  GURL _allowlistedURL;
  // The configured enterprise change password URL.
  GURL _changePasswordURL;
}
@end

@implementation PasswordProtectionTestCase

- (AppLaunchConfiguration)appConfigurationForTestCase {
  AppLaunchConfiguration config;
  // Use `ForceRelaunchByCleanShutdown` to ensure a clean app state for each
  // test. Some tests show a modal warning which cannot be reliably dismissed
  // programmatically.
  config.relaunch_policy = ForceRelaunchByCleanShutdown;

  // Use commandline args to save a fake allowlisted URL.
  config.additional_args.push_back(
      std::string("--mark_as_allowlisted_for_phish_guard=") +
      _allowlistedURL.spec());

  if ([self isRunningTest:@selector(testPasswordReuseDetectionWarning)] ||
      [self
          isRunningTest:@selector(
                            testPasswordReuseDetectionKeydownPreventDefault)] ||
      [self isRunningTest:@selector(testPasswordReuseDetectionPaste)] ||
      [self isRunningTest:@selector(testPasswordReuseDetectionPasteBypass)] ||
      [self isRunningTest:
                @selector(testPasswordReuseDetectionPasteClipboardOverwrite)] ||
      [self
          isRunningTest:
              @selector(testPasswordReuseDetectionPasteWithKeyboardShortcut)] ||
      [self isRunningTest:@selector(
                              testEnterprisePasswordReuseDetectionWarning)]) {
    // Use commandline args to save a fake phishing cached verdict.
    config.additional_args.push_back(
        std::string("--mark_as_phish_guard_phishing=") + _phishingURL.spec());
  }

  return config;
}

- (void)setUp {
  net::test_server::EmbeddedTestServer* testServer = self.testServer;
  testServer->RegisterRequestHandler(base::BindRepeating(&HandleRequest));
  bool started = testServer->Start();
  _phishingURL = testServer->GetURL("/phishingURL");
  _allowlistedURL = testServer->GetURL("/allowlistedURL");
  _changePasswordURL = testServer->GetURL(kChangePasswordPath);
  [super setUp];
  GREYAssertTrue(started, @"Server did not start.");
  NSURL* URL = [NSURL URLWithString:@"http://www.example.com"];
  [PasswordManagerAppInterface storeCredentialWithUsername:@"Username"
                                                  password:@"Password"
                                                       URL:URL];
  int credentialsCount = [PasswordManagerAppInterface storedCredentialsCount];
  GREYAssertEqual(1, credentialsCount, @"There should be one credential.");
}

- (void)tearDownHelper {
  policy_test_utils::ClearPolicies();
  GREYAssertTrue([PasswordManagerAppInterface clearCredentials],
                 @"Clearing credentials wasn't done.");
  [super tearDownHelper];
}

- (void)customWaitForKeyboardToAppear {
  ScopedSynchronizationDisabler disabler;

  GREYCondition* waitForKeyboard = [GREYCondition
      conditionWithName:@"Wait for keyboard or accessory bar to appear"
                  block:^BOOL {
                    if ([EarlGrey isKeyboardShownWithError:nil]) {
                      return YES;
                    }
                    NSError* error = nil;
                    [[EarlGrey selectElementWithMatcher:
                                   grey_accessibilityID(
                                       kFormInputAccessoryViewAccessibilityID)]
                        assertWithMatcher:grey_sufficientlyVisible()
                                    error:&error];
                    return error == nil;
                  }];
  bool success = [waitForKeyboard
      waitWithTimeout:base::test::ios::kWaitForActionTimeout.InSecondsF()];
  GREYAssertTrue(success, @"Keyboard or accessory bar didn't appear");
}

- (void)tapWebInput {
  GREYCondition* interactableCondition = [GREYCondition
      conditionWithName:@"Wait for web view to be interactable."
                  block:^BOOL {
                    NSError* error = nil;
                    [[EarlGrey selectElementWithMatcher:chrome_test_util::
                                                            WebViewMatcher()]
                        assertWithMatcher:grey_interactable()
                                    error:&error];
                    return !error;
                  }];
  GREYAssertTrue([interactableCondition
                     waitWithTimeout:base::test::ios::kWaitForUIElementTimeout
                                         .InSecondsF()],
                 @"Web view did not become interactable.");

  [ChromeEarlGrey waitForWebStateContainingElement:
                      [ElementSelector selectorWithElementID:kInputElement]];

  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId(kInputElement)];
}

- (void)tapWebInputAndWaitForKeyboard {
  [self tapWebInput];
  [self customWaitForKeyboardToAppear];
}

- (void)typePasswordIntoWebInput {
  [self tapWebInputAndWaitForKeyboard];

  [ChromeEarlGrey simulatePhysicalKeyboardEvent:@"P" flags:UIKeyModifierShift];
  for (NSString* character in @[ @"a", @"s", @"s", @"w", @"o", @"r", @"d" ]) {
    // Keydown events are rate-limited. Without a sufficient delay,
    // Safe Browsing's Password Protection drops the keydown event.
    base::PlatformThread::Sleep(base::Milliseconds(100));
    [ChromeEarlGrey simulatePhysicalKeyboardEvent:character flags:0];
  }
}

- (void)waitForPasswordProtectionWarningWithoutSync {
  // Disable synchronization to instruct EarlGrey to inspect the view
  // hierarchy immediately instead of waiting for the app to become idle,
  // which can block the test and cause a timeout during the modal's
  // presentation animation on slow bots.
  ScopedSynchronizationDisabler disabler;
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:PasswordProtectionMatcher()
                                  timeout:base::test::ios::
                                              kWaitForUIElementTimeout];
}

// Loads `_phishingURL`, focuses the input, pastes `password` with Cmd+V, and
// waits for the password protection warning modal.
- (void)pastePasswordOnPhishingPageAndWaitForWarning:(NSString*)password {
  [ChromeEarlGrey loadURL:_phishingURL];
  [ChromeEarlGrey waitForWebStateContainingText:kInputPage];

  // Tap input to focus it.
  [self tapWebInputAndWaitForKeyboard];

  // Copy password to clipboard and simulate Cmd+V paste.
  [ChromeEarlGrey copyTextToPasteboard:password];
  [ChromeEarlGrey simulatePhysicalKeyboardEvent:@"v"
                                          flags:UIKeyModifierCommand];

  [ChromeEarlGrey
      waitForJavaScriptCondition:
          [NSString stringWithFormat:
                        @"document.getElementById('%s').value.includes('%@');",
                        kInputElement, password]];

  [self waitForPasswordProtectionWarningWithoutSync];
}

// Tests that password protection UI is shown when saved password is reused on
// phishing site.
- (void)testPasswordReuseDetectionWarning {
  // PhishGuard is only available on iOS 14.0 or above.

  [ChromeEarlGrey loadURL:_phishingURL];
  [ChromeEarlGrey waitForWebStateContainingText:kInputPage];

  [self typePasswordIntoWebInput];
  [self waitForPasswordProtectionWarningWithoutSync];
}

// Tests that password protection UI is shown even when the webpage cancels
// keydown events.
- (void)testPasswordReuseDetectionKeydownPreventDefault {
  [ChromeEarlGrey loadURL:GURL(_phishingURL.spec() + "?preventDefault=true")];
  [ChromeEarlGrey waitForWebStateContainingText:kInputPage];

  [self typePasswordIntoWebInput];
  [self waitForPasswordProtectionWarningWithoutSync];
}

// Tests that password protection UI is shown even when the webpage intercepts
// Cmd+V/Ctrl+V and cancels the keydown and paste events.
- (void)testPasswordReuseDetectionPasteBypass {
  [ChromeEarlGrey
      loadURL:GURL(base::StrCat({_phishingURL.spec(), "?bypass=true"}))];
  [ChromeEarlGrey waitForWebStateContainingText:kInputPage];

  [self tapWebInput];

  ScopedSynchronizationDisabler disabler;

  // Copy password to clipboard and simulate Cmd+V paste.
  [ChromeEarlGrey copyTextToPasteboard:@"Password"];
  [ChromeEarlGrey simulatePhysicalKeyboardEvent:@"v"
                                          flags:UIKeyModifierCommand];

  [self waitForPasswordProtectionWarningWithoutSync];
}

// Tests that password protection UI is shown when the webpage cancels the
// Cmd+V keydown event and overwrites the clipboard before the fallback timer
// expires.
- (void)testPasswordReuseDetectionPasteClipboardOverwrite {
  [ChromeEarlGrey
      loadURL:GURL(base::StrCat({_phishingURL.spec(), "?overwrite=true"}))];
  [ChromeEarlGrey waitForWebStateContainingText:kInputPage];

  [self tapWebInput];

  ScopedSynchronizationDisabler disabler;

  // Copy password to clipboard and simulate Cmd+V paste.
  [ChromeEarlGrey copyTextToPasteboard:@"Password"];
  [ChromeEarlGrey simulatePhysicalKeyboardEvent:@"v"
                                          flags:UIKeyModifierCommand];

  // Confirm the page replaced the clipboard so the test does not pass
  // vacuously.
  [ChromeEarlGrey verifyStringCopied:@"overwritten_text"];

  // PhishGuard used the initial clipboard value, instead of the new one.
  [self waitForPasswordProtectionWarningWithoutSync];
}

// Tests that password protection UI is not shown when saved password is reused
// on safe site.
- (void)testPasswordProtectionNotShownForAllowListedURL {
  // PhishGuard is only available on iOS 14.0 or above.

  [ChromeEarlGrey loadURL:_allowlistedURL];
  [ChromeEarlGrey waitForWebStateContainingText:kInputPage];

  [self typePasswordIntoWebInput];

  [[EarlGrey selectElementWithMatcher:PasswordProtectionMatcher()]
      assertWithMatcher:grey_nil()];
}

// Tests that password protection UI is shown when a saved password is pasted
// on a phishing site (using the callout menu).
- (void)testPasswordReuseDetectionPaste {
  [ChromeEarlGrey loadURL:_phishingURL];
  [ChromeEarlGrey waitForWebStateContainingText:kInputPage];

  // Tap input once to focus it.
  [self tapWebInputAndWaitForKeyboard];

  // Add password to the pasteboard.
  [ChromeEarlGrey copyTextToPasteboard:@"Password"];

  // Tap input a second time to bring up the iOS edit menu / callout bar.
  [self tapWebInput];

  // Tap the "Paste" button in the system callout bar.
  id<GREYMatcher> pasteButton =
      chrome_test_util::SystemSelectionCalloutPasteButton();
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:pasteButton];
  [[EarlGrey selectElementWithMatcher:pasteButton] performAction:grey_tap()];

  [self waitForPasswordProtectionWarningWithoutSync];
}

// Tests that password protection UI is shown when saved password is pasted on a
// phishing site using a keyboard shortcut (Cmd+V).
- (void)testPasswordReuseDetectionPasteWithKeyboardShortcut {
  [self pastePasswordOnPhishingPageAndWaitForWarning:@"Password"];
}

// Tests that enterprise password protection UI is shown when an enterprise
// password is reused on a phishing site and that tapping Change Password opens
// the configured `PasswordProtectionChangePasswordURL` in a new foreground tab.
- (void)testEnterprisePasswordReuseDetectionWarning {
  constexpr char kChangePasswordPageText[] = "Change password form.";
  constexpr char kSubmittedPageText[] = "Submitted";

  policy_test_utils::SetPolicyWithStringValue(
      _changePasswordURL.spec(),
      policy::key::kPasswordProtectionChangePasswordURL);

  // Submit the form on the configured change password page so `PasswordManager`
  // captures the enterprise password hash.
  [ChromeEarlGrey loadURL:_changePasswordURL];
  [ChromeEarlGrey waitForWebStateContainingText:kChangePasswordPageText];
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId("un")];
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId("pw")];
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId("submit_button")];
  [ChromeEarlGrey waitForWebStateContainingText:kSubmittedPageText];

  [SafeBrowsingAppInterface
      cacheEnterprisePhishGuardVerdictForURL:base::SysUTF8ToNSString(
                                                 _phishingURL.spec())];

  [self pastePasswordOnPhishingPageAndWaitForWarning:@"Secretpass"];

  // Verify enterprise modal title, body, and primary button strings.
  [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:
                      grey_text(l10n_util::GetNSString(
                          IDS_PAGE_INFO_CHANGE_PASSWORD_SUMMARY))];
  [ChromeEarlGrey waitForSufficientlyVisibleElementWithMatcher:
                      grey_text(l10n_util::GetNSString(
                          IDS_PAGE_INFO_CHANGE_PASSWORD_DETAILS_ENTERPRISE))];
  id<GREYMatcher> changePasswordButton =
      grey_allOf(chrome_test_util::ButtonWithAccessibilityLabelId(
                     IDS_PAGE_INFO_CHANGE_PASSWORD_BUTTON),
                 grey_interactable(), nil);
  // Disable synchronization while tapping and verifying navigation because
  // simulating Cmd+V before presenting the modal can leave UIKit's
  // `_UIKeyboardStateManager` repeat timer and backdrop animations active.
  ScopedSynchronizationDisabler disabler;
  [ChromeEarlGrey waitForAndTapButton:changePasswordButton];

  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:PasswordProtectionMatcher()];
  [ChromeEarlGrey waitForMainTabCount:2];

  // Verify the visible URL rather than the page content: the page load in the
  // freshly created tab can take longer than `kWaitForPageLoadTimeout` on slow
  // simulators, and the test only needs to verify which URL was opened.
  GURL changePasswordURL = _changePasswordURL;
  GREYCondition* changePasswordURLVisible = [GREYCondition
      conditionWithName:@"Wait for the change password URL to be visible."
                  block:^BOOL {
                    return [ChromeEarlGrey webStateVisibleURL] ==
                           changePasswordURL;
                  }];
  GREYAssertTrue(
      [changePasswordURLVisible
          waitWithTimeout:base::test::ios::kWaitForPageLoadTimeout
                              .InSecondsF()],
      @"Active tab should navigate to PasswordProtectionChangePasswordURL.");
}

@end
