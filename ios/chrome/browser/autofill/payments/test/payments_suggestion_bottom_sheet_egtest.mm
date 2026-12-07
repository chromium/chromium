// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <UIKit/UIKit.h>
#import <XCTest/XCTest.h>

#import "base/i18n/language_tag.h"
#import "base/i18n/tag_converters.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "base/time/time.h"
#import "components/autofill/core/browser/data_model/payments/credit_card.h"
#import "components/autofill/core/browser/test_utils/autofill_test_util.h"
#import "components/autofill/core/common/autofill_payments_features.h"
#import "components/autofill/ios/common/features.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/authentication/test/signin_earl_grey.h"
#import "ios/chrome/browser/autofill/authentication/test/authentication_egtest_util.h"
#import "ios/chrome/browser/autofill/manual_fill/test/manual_fill_matchers.h"
#import "ios/chrome/browser/autofill/model/features.h"
#import "ios/chrome/browser/autofill/payments/coordinator/payments_suggestion_bottom_sheet_exit_reason.h"
#import "ios/chrome/browser/autofill/payments/ui/credit_card_suggestion_bottom_sheet_constants.h"
#import "ios/chrome/browser/autofill/test/autofill_app_interface.h"
#import "ios/chrome/browser/autofill/ui_bundled/autofill_ui_constants.h"
#import "ios/chrome/browser/device_reauth/test/reauthentication_app_interface.h"
#import "ios/chrome/browser/metrics/model/metrics_app_interface.h"
#import "ios/chrome/browser/settings/ui_bundled/settings_root_table_constants.h"
#import "ios/chrome/browser/shared/ui/bottom_sheet/bottom_sheet_util.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/earl_grey/chrome_actions.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey_ui.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "ios/testing/earl_grey/matchers.h"
#import "ios/web/public/test/element_selector.h"
#import "net/base/url_util.h"
#import "net/test/embedded_test_server/default_handlers.h"
#import "ui/base/l10n/l10n_util_mac.h"

using chrome_test_util::SettingsToolbarEditButton;
using chrome_test_util::TextFieldForCellWithLabelId;

namespace {

const char kCreditCardWithAutofocusUrl[] = "/credit_card_autofocused.html";
const char kDestinationUrl[] = "/destination.html";
const char kDestinationPageText[] = "You've arrived";
const char kCreditCardChildAutofocusUrl[] = "/credit_card_child_autofocus.html";
const char kCreditCardChildFrameUrl[] = "/credit_card_child_frame.html";
// Time to wait to verify that the bottom sheet does not appear. 500 ms provides
// enough margin for any asynchronous bottom-sheet presentation logic to run
// without unnecessarily slowing down the test suite.
constexpr base::TimeDelta kBottomSheetAbsenceCheckDelay =
    base::Milliseconds(500);
const char kFormCardNumber[] = "CCNo";
const char kFormCardExpirationMonth[] = "CCExpiresMonth";
const char kFormCardExpirationYear[] = "CCExpiresYear";

// Matcher for the credit card suggestion chip.
id<GREYMatcher> KeyboardAccessoryCreditCardSuggestionChip() {
  // Represents the masked server card that was saved.
  autofill::CreditCard serverCard = autofill::test::GetMaskedServerCard();

  NSString* username = base::SysUTF16ToNSString(serverCard.GetInfo(
      autofill::CREDIT_CARD_NAME_FULL,
      base::i18n::GetLanguageTagFromString(l10n_util::GetLocaleOverride())
          .value_or(base::i18n::GetKnownLanguageTag("und"))));
  if ([ChromeEarlGrey isIPadIdiom]) {
    // On iPad, the suggestion text is an attributed string containing the
    // obfuscated credit card on the 2nd line.
    NSString* network = base::SysUTF16ToNSString(
        serverCard.NetworkAndLastFourDigits(/*obfuscation_length=*/2));
    return grey_text([NSString stringWithFormat:@"%@\n%@", username, network]);
  } else {
    return grey_text(username);
  }
}

}  // namespace

@interface PaymentsSuggestionBottomSheetEGTest : ChromeTestCase

- (bool)shouldUseNewBlur;

@end

@implementation PaymentsSuggestionBottomSheetEGTest {
  // Last digits of the credit card
  NSString* _lastDigits;
}

- (bool)shouldUseNewBlur {
  return NO;
}

- (void)setUp {
  [super setUp];

  [SigninEarlGrey
      signinWithFakeIdentity:[FakeSystemIdentity fakeIdentityWithMissingNames]];

  // Set up server.
  net::test_server::RegisterDefaultHandlers(self.testServer);
  GREYAssertTrue(self.testServer->Start(), @"Server did not start.");

  [ReauthenticationAppInterface mockReauthenticationModuleCanAttempt:YES];
  [ReauthenticationAppInterface mockReauthenticationModuleExpectedResult:
                                    ReauthenticationResult::kSuccess];

  [AutofillAppInterface clearCreditCardStore];
  _lastDigits = [AutofillAppInterface saveLocalCreditCard];

  chrome_test_util::GREYAssertErrorNil(
      [MetricsAppInterface setupHistogramTester]);

  [MetricsAppInterface overrideMetricsAndCrashReportingForTesting];
}

- (void)tearDownHelper {
  [AutofillAppInterface clearCreditCardStore];

  [MetricsAppInterface stopOverridingMetricsAndCrashReportingForTesting];
  chrome_test_util::GREYAssertErrorNil(
      [MetricsAppInterface releaseHistogramTester]);
  [super tearDownHelper];
}

- (AppLaunchConfiguration)appConfigurationForTestCase {
  AppLaunchConfiguration config;
  if ([self isRunningTest:
                @selector(
                    testPaymentsBottomSheetNotShownAfterFieldTypeChanges)]) {
    config.features_enabled.push_back(
        kAutofillPaymentsSheetDetachInvalidatedListenersIos);
  }

  if ([self shouldUseNewBlur]) {
    config.features_enabled.push_back(kAutofillBottomSheetNewBlur);
  } else {
    config.features_disabled.push_back(kAutofillBottomSheetNewBlur);
  }

  return config;
}

// Matcher for the bottom sheet's "Continue" button.
id<GREYMatcher> ContinueButton() {
  return chrome_test_util::StaticTextWithAccessibilityLabelId(
      IDS_IOS_PAYMENT_BOTTOM_SHEET_CONTINUE);
}

// Matcher for the bottom sheet's "Use Keyboard" button.
id<GREYMatcher> UseKeyboardButton() {
  return chrome_test_util::ButtonWithAccessibilityLabelId(
      IDS_IOS_PAYMENT_BOTTOM_SHEET_USE_KEYBOARD);
}

// Matcher for the payments bottom sheet.
id<GREYMatcher> PaymentsBottomSheet() {
  return grey_accessibilityID(
      kCreditCardSuggestionBottomSheetAccessibilityIdentifier);
}

// Dismisses the payments bottom sheet by tapping outside of it.
void DismissPaymentsBottomSheetByTappingOutside() {
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:PaymentsBottomSheet()];
  [ChromeEarlGreyUI tapOutsideElementWithMatcher:PaymentsBottomSheet()];
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:PaymentsBottomSheet()];
}

// Matcher for the toolbar's done button.
id<GREYMatcher> SettingToolbarDoneButton() {
  return grey_accessibilityID(kSettingsToolbarEditDoneButtonId);
}

// Matcher for the toolbar's delete button.
id<GREYMatcher> SettingToolbarDeleteButton() {
  return grey_accessibilityID(kSettingsToolbarDeleteButtonId);
}

// Matcher for the card nickname's text field.
id<GREYMatcher> NicknameTextField() {
  return TextFieldForCellWithLabelId(IDS_IOS_AUTOFILL_NICKNAME);
}

id<GREYMatcher> SubtitleString(const GURL& url) {
  return grey_text(
      l10n_util::GetNSStringF(IDS_IOS_PAYMENT_BOTTOM_SHEET_SUBTITLE,
                              FormatUrlForBottomSheetDisplay(url)));
}

id<GREYMatcher> ExpirationDateLabel() {
  return grey_text(ExpirationDateNSString());
}

NSString* ExpirationDateNSString() {
  return base::SysUTF8ToNSString(autofill::test::NextMonth() + "/" +
                                 autofill::test::NextYear().substr(2));
}

// Waits on a responsive Continue button to fill the credit card and returns a
// matcher to that button.
id<GREYMatcher> WaitOnResponsiveContinueButton() {
  id<GREYMatcher> continueButton = ContinueButton();
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:continueButton];
  // Wait enough time so the min delay is past before being allowed to fill
  // credit card information from the sheet.
  base::test::ios::SpinRunLoopWithMinDelay(base::Seconds(1));
  return continueButton;
}

// Verifies that the number of accepted suggestions recorded for the given
// `suggestion_index` is as expected.
void CheckAutofillSuggestionAcceptedIndexMetricsCount(
    NSInteger suggestion_index) {
  GREYAssertNil(
      [MetricsAppInterface
          expectUniqueSampleWithCount:1
                            forBucket:suggestion_index
                         forHistogram:
                             @"Autofill.SuggestionAcceptedIndex.CreditCard"],
      @"Unexpected histogram count for accepted card suggestion index.");

  GREYAssertNil(
      [MetricsAppInterface
          expectUniqueSampleWithCount:1
                            forBucket:suggestion_index
                         forHistogram:@"Autofill.UserAcceptedSuggestionAtIndex."
                                      @"CreditCard.BottomSheet"],
      @"Unexpected histogram count for bottom sheet accepted card suggestion "
      @"index.");
}

#pragma mark - Helper methods

// Loads simple page on localhost.
- (void)loadPaymentsPage {
  // Loads simple page. It is on localhost so it is considered a secure context.
  [ChromeEarlGrey loadURL:self.testServer->GetURL(kCreditCardUrl)];
  [ChromeEarlGrey waitForWebStateContainingText:"Autofill Test"];

  // Localhost is not considered secure, therefore form security needs to be
  // overridden for the tests to work. This will allow us to fill the textfields
  // on the web page.
  [AutofillAppInterface considerCreditCardFormSecureForTesting];

  GREYAssertTrue([AutofillAppInterface waitForFormToBeCachedInMainFrame],
                 @"Forms were not parsed and cached.");
}

// Loads a page on local host to test payment and autofocus.
- (void)loadPaymentsWithAutofocusPage {
  // Load and wait for the page to be loaded.
  [ChromeEarlGrey loadURL:self.testServer->GetURL(kCreditCardWithAutofocusUrl)];
  [ChromeEarlGrey waitForWebStateContainingText:"Autofill Test"];

  // Allow filling credit card information on an unsecured HTTP host.
  [AutofillAppInterface considerCreditCardFormSecureForTesting];
}

// Verify credit card infos are filled.
- (void)verifyCreditCardInfosHaveBeenFilled:(autofill::CreditCard)card {
  base::i18n::LanguageTag locale =
      base::i18n::GetLanguageTagFromString(l10n_util::GetLocaleOverride())
          .value_or(base::i18n::GetKnownLanguageTag("und"));

  // Credit card name.
  NSString* name = base::SysUTF16ToNSString(
      card.GetInfo(autofill::CREDIT_CARD_NAME_FULL, locale));
  NSString* condition = [NSString
      stringWithFormat:@"window.document.getElementById('%s').value === '%@'",
                       kFormCardName, name];
  [ChromeEarlGrey waitForJavaScriptCondition:condition];

  // Credit card number.
  NSString* number = base::SysUTF16ToNSString(
      card.GetInfo(autofill::CREDIT_CARD_NUMBER, locale));
  condition = [NSString
      stringWithFormat:@"window.document.getElementById('%s').value === '%@'",
                       kFormCardNumber, number];
  [ChromeEarlGrey waitForJavaScriptCondition:condition];

  // Credit card expiration month.
  NSString* expMonth = base::SysUTF16ToNSString(
      card.GetInfo(autofill::CREDIT_CARD_EXP_MONTH, locale));
  condition = [NSString
      stringWithFormat:@"window.document.getElementById('%s').value === '%@'",
                       kFormCardExpirationMonth, expMonth];
  [ChromeEarlGrey waitForJavaScriptCondition:condition];

  // Credit card expiration year.
  NSString* expYear = base::SysUTF16ToNSString(
      card.GetInfo(autofill::CREDIT_CARD_EXP_4_DIGIT_YEAR, locale));
  condition = [NSString
      stringWithFormat:@"window.document.getElementById('%s').value === '%@'",
                       kFormCardExpirationYear, expYear];
  [ChromeEarlGrey waitForJavaScriptCondition:condition];
}

// Triggers a form rescan by appending a dummy element to the DOM.
// This triggers the MutationObserver in form_handlers.ts which sends
// a form.activity message with type 'form_changed', forcing a rescan.
- (void)triggerFormRescan {
  [ChromeEarlGrey
      evaluateJavaScriptForSideEffect:
          @"var dummy = document.createElement('form');"
           "document.body.appendChild(dummy);"
           "setTimeout(function() { document.body.removeChild(dummy); }, 0);"];
}

#pragma mark - Tests

// Tests that the Payments Bottom Sheet appears when tapping on a credit card
// related field.
- (void)testOpenPaymentsBottomSheetUseCreditCard {
  [self loadPaymentsPage];

  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId(kFormCardName)];

  id<GREYMatcher> continueButton = WaitOnResponsiveContinueButton();

  // Verify that the credit card is visible to the user.
  [[EarlGrey selectElementWithMatcher:grey_text(_lastDigits)]
      assertWithMatcher:grey_notNil()];

  // Make sure the user is seeing 1 card on the bottom sheet.
  GREYAssertEqual(1, [AutofillAppInterface localCreditCount],
                  @"Wrong number of stored credit cards.");

  [[EarlGrey selectElementWithMatcher:continueButton] performAction:grey_tap()];

  // No histogram logged because there is only 1 credential shown to the user.
  GREYAssertNil(
      [MetricsAppInterface
          expectTotalCount:0
              forHistogram:@"Autofill.TouchToFill.CreditCard.SelectedIndex"],
      @"Unexpected histogram error for touch to fill credit card selected");

  // Verify that the acceptance of the card suggestion at index 0 was correctly
  // recorded.
  CheckAutofillSuggestionAcceptedIndexMetricsCount(/*suggestion_index=*/0);

  // Verify that the page is filled properly.
  [self verifyCreditCardInfosHaveBeenFilled:autofill::test::GetCreditCard()];
}

// Tests that the Payments Bottom Sheet appears when tapping on a credit card
// related field with the new blur logic.
- (void)testOpenPaymentsBottomSheetUseCreditCardWithNewBlur {
  [self loadPaymentsPage];

  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId(kFormCardName)];

  id<GREYMatcher> continueButton = WaitOnResponsiveContinueButton();

  // Verify that the credit card is visible to the user.
  [[EarlGrey selectElementWithMatcher:grey_text(_lastDigits)]
      assertWithMatcher:grey_notNil()];

  // Make sure the user is seeing 1 card on the bottom sheet.
  GREYAssertEqual(1, [AutofillAppInterface localCreditCount],
                  @"Wrong number of stored credit cards.");

  [[EarlGrey selectElementWithMatcher:continueButton] performAction:grey_tap()];

  // Verify that the page is filled properly.
  [self verifyCreditCardInfosHaveBeenFilled:autofill::test::GetCreditCard()];
}

// Tests that the sheet isn't displayed when there are no credit card
// suggestions for the credit card form.
- (void)testAttemptToOpenPaymentsBottomSheetWithoutCreditCard {
  [self loadPaymentsPage];

  // Clear the credit cards after the listeners are attached to be able to test
  // the sheet trigger.
  [AutofillAppInterface clearCreditCardStore];

  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId(kFormCardName)];

  // Wait enough time to hypothetically show the sheet if there were
  // suggestions.
  base::test::ios::SpinRunLoopWithMinDelay(base::Seconds(2));

  // Verify that the sheet wasn't shown because there were no CC suggestions
  // when attempting to trigger the sheet.
  id<GREYMatcher> continueButton = ContinueButton();
  [[EarlGrey selectElementWithMatcher:continueButton]
      assertWithMatcher:grey_nil()];
}

// Tests that the expected metric is logged when accepting a suggestion from
// the bottom sheet that is not the first one in the list.
- (void)testAcceptedSuggestionIndexLogged {
  // Add a credit card to the Personal Data Manager.
  [AutofillAppInterface saveMaskedCreditCard];

  [self loadPaymentsPage];

  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId(kFormCardName)];

  id<GREYMatcher> continueButton = WaitOnResponsiveContinueButton();

  // Make sure the user is seeing 2 cards on the bottom sheet.
  GREYAssertEqual(2, [AutofillAppInterface localCreditCount],
                  @"Wrong number of stored credit cards.");

  // Select and use the second credit card.
  [[EarlGrey selectElementWithMatcher:grey_text(_lastDigits)]
      performAction:grey_tap()];
  [[EarlGrey selectElementWithMatcher:continueButton] performAction:grey_tap()];

  // Verify that the acceptance of the card suggestion at index 1 was correctly
  // recorded.
  CheckAutofillSuggestionAcceptedIndexMetricsCount(/*suggestion_index=*/1);

  // Verify that the page is filled properly.
  [self verifyCreditCardInfosHaveBeenFilled:autofill::test::GetCreditCard()];
}

// Tests that the Payments Bottom Sheet updates its contents when a new credit
// card becomes available in the personal data manager.
- (void)testUpdateBottomSheetOnAddServerCreditCard {
  [self loadPaymentsPage];

  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId(kFormCardName)];

  id<GREYMatcher> continueButton = WaitOnResponsiveContinueButton();

  [AutofillAppInterface setUpFakeCreditCardServer];

  // Add a credit card to the Personal Data Manager.
  id<GREYMatcher> serverCreditCardEntry =
      grey_text([AutofillAppInterface saveMaskedCreditCard]);

  // Make sure the Bottom Sheet has been updated with the new credit card.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:serverCreditCardEntry];

  // Make sure the initial credit card is still there.
  id<GREYMatcher> localCreditCardEntry = grey_text(_lastDigits);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:localCreditCardEntry];

  // Make sure the user is seeing 2 cards on the bottom sheet.
  GREYAssertEqual(2, [AutofillAppInterface localCreditCount],
                  @"Wrong number of stored credit cards.");

  // Select and use the new credit card.
  [[EarlGrey selectElementWithMatcher:serverCreditCardEntry]
      performAction:grey_tap()];

  // Verify that the accessory view (checkmark) is visible.
  id<GREYMatcher> accessoryView = grey_allOf(
      grey_kindOfClassName(@"UIImageView"),
      grey_ancestor(grey_kindOfClassName(@"_UITableCellAccessoryButton")),
      grey_sufficientlyVisible(), nil);
  [[EarlGrey selectElementWithMatcher:accessoryView]
      assertWithMatcher:grey_notNil()];

  [[EarlGrey selectElementWithMatcher:continueButton] performAction:grey_tap()];

  // Wait for the progress dialog to appear.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:
                      chrome_test_util::StaticTextWithAccessibilityLabelId(
                          IDS_AUTOFILL_CARD_UNMASK_PROGRESS_DIALOG_TITLE)];
  // Fake the successful server response that triggers Dismiss.
  [AutofillAppInterface
      setPaymentsResponse:kUnmaskCardSuccessResponseNoAuthNeeded
               forRequest:kUnmaskCardRequestUrl
            withErrorCode:net::HTTP_OK];
  // This delay is the autodismiss delay (1 second) + extra time to avoid
  // flakiness on the simulators (2 seconds).
  const base::TimeDelta total_delay_for_dismiss =
      autofill_ui_constants::kProgressDialogConfirmationDismissDelay +
      base::Seconds(2);

  // Wait for the dialog to disappear after the delay.
  [ChromeEarlGrey
      waitForUIElementToDisappearWithMatcher:
          chrome_test_util::StaticTextWithAccessibilityLabelId(
              IDS_AUTOFILL_CARD_UNMASK_PROGRESS_DIALOG_TITLE)
                                     timeout:total_delay_for_dismiss];

  GREYAssertNil(
      [MetricsAppInterface
          expectUniqueSampleWithCount:1
                            forBucket:0
                         forHistogram:
                             @"Autofill.TouchToFill.CreditCard.SelectedIndex"],
      @"Unexpected histogram error for touch to fill credit card selected "
      @"index");
}

// Verify that the Payments Bottom Sheet works in incognito mode.
- (void)testOpenPaymentsBottomSheetIncognito {
  [ChromeEarlGrey openNewIncognitoTab];
  [self loadPaymentsPage];

  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId(kFormCardName)];

  id<GREYMatcher> continueButton = WaitOnResponsiveContinueButton();

  [[EarlGrey selectElementWithMatcher:continueButton] performAction:grey_tap()];
}

// Verify that the Payments Bottom Sheet "Use Keyboard" button opens the
// keyboard. Also checks that the bottom sheet's subtitle and the credit card's
// expiration appear as expected before dismissing the bottom sheet.
- (void)testOpenPaymentsBottomSheetTapUseKeyboardShowKeyboard {
  [self loadPaymentsPage];

  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId(kFormCardName)];

  id<GREYMatcher> useKeyboardButton = UseKeyboardButton();

  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:useKeyboardButton];

  // Verify that the subtitle string appears.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:SubtitleString(
                                              self.testServer->GetURL(
                                                  kCreditCardUrl))];

  // Verify that the credit card's expiration date appears.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:ExpirationDateLabel()];

  // Dismiss the bottom sheet.
  [[EarlGrey selectElementWithMatcher:useKeyboardButton]
      performAction:grey_tap()];

  [ChromeEarlGrey waitForKeyboardToAppear];
}

// Verify that the Payments Bottom Sheet "Show Details" button opens the proper
// menu and allows the nickname to be edited. For any version of the sheet.
- (void)testOpenPaymentsBottomSheetShowDetailsEditNicknameOnAnyVersion {
  [self loadPaymentsPage];

  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId(kFormCardName)];

  WaitOnResponsiveContinueButton();

  // Long press to open context menu.
  id<GREYMatcher> creditCardEntry = grey_text(_lastDigits);

  [[EarlGrey selectElementWithMatcher:creditCardEntry]
      performAction:grey_longPress()];

  [ChromeEarlGreyUI waitForAppToIdle];

  [[EarlGrey
      selectElementWithMatcher:
          grey_allOf(chrome_test_util::ContextMenuItemWithAccessibilityLabelId(
                         IDS_IOS_PAYMENT_BOTTOM_SHEET_SHOW_DETAILS),
                     grey_interactable(), nullptr)] performAction:grey_tap()];

  [ChromeEarlGreyUI waitForAppToIdle];

  // Edit the card's nickname.
  [[EarlGrey selectElementWithMatcher:SettingsToolbarEditButton()]
      performAction:grey_tap()];

  NSString* nickname = @"Card Nickname";
  [[EarlGrey selectElementWithMatcher:NicknameTextField()]
      performAction:grey_replaceText(nickname)];

  [[EarlGrey selectElementWithMatcher:SettingToolbarDoneButton()]
      performAction:grey_tap()];

  // Close the context menu.
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::NavigationBarDoneButton()]
      performAction:grey_tap()];
}

// Verify that the Payments Bottom Sheet "Manage Payments Methods" button opens
// the proper menu and allows a credit card to be deleted.
- (void)testOpenPaymentsBottomSheetPaymentsMethodsDelete {
  [self loadPaymentsPage];

  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId(kFormCardName)];

  id<GREYMatcher> continueButton = WaitOnResponsiveContinueButton();

  // Long press to open context menu.
  id<GREYMatcher> creditCardEntry = grey_text(_lastDigits);

  [[EarlGrey selectElementWithMatcher:creditCardEntry]
      performAction:grey_longPress()];

  [ChromeEarlGreyUI waitForAppToIdle];

  [[EarlGrey
      selectElementWithMatcher:
          grey_allOf(
              chrome_test_util::ButtonWithAccessibilityLabel(
                  l10n_util::GetNSString(
                      IDS_IOS_PAYMENT_BOTTOM_SHEET_MANAGE_PAYMENT_METHODS)),
              grey_interactable(), nullptr)] performAction:grey_tap()];

  [ChromeEarlGreyUI waitForAppToIdle];

  // Delete the credit card
  [[EarlGrey selectElementWithMatcher:SettingsToolbarEditButton()]
      performAction:grey_tap()];

  [[EarlGrey selectElementWithMatcher:creditCardEntry]
      performAction:grey_tap()];

  [[EarlGrey selectElementWithMatcher:SettingToolbarDeleteButton()]
      performAction:grey_tap()];

  // Close the context menu.
  [[EarlGrey
      selectElementWithMatcher:chrome_test_util::NavigationBarDoneButton()]
      performAction:grey_tap()];

  // Try to reopen the bottom sheet.
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId(kFormCardName)];

  // With no suggestions left, the keyboard should open instead.
  [ChromeEarlGrey waitForKeyboardToAppear];

  // Make sure the bottom sheet isn't there.
  [[EarlGrey selectElementWithMatcher:continueButton]
      assertWithMatcher:grey_nil()];
}

// Verify that tapping outside the Payments Bottom Sheet opens the keyboard.
- (void)testTapOutsideThePaymentsBottomSheetShowsKeyboard {
  [self loadPaymentsPage];

  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId(kFormCardName)];

  // Dismiss the bottom sheet by tapping outside.
  DismissPaymentsBottomSheetByTappingOutside();

  [ChromeEarlGrey waitForKeyboardToAppear];
}

// Tests that both the virtual card and the original card are shown
// in the Payments Bottom Sheet.
- (void)testPaymentsBottomSheetShowsVirtualCard {
  // Add a credit card enrolled in VCN to the Personal Data Manager.
  NSString* enrolledCardNameAndLastFour =
      [AutofillAppInterface saveMaskedCreditCardEnrolledInVirtualCard];

  [self loadPaymentsPage];

  // Trigger autofill.
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId(kFormCardName)];

  // Confirm virtual card is displayed.
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID([NSString
                                   stringWithFormat:@"%@ %@",
                                                    enrolledCardNameAndLastFour,
                                                    @"Virtual card"])]
      assertWithMatcher:grey_sufficientlyVisible()];
  // Confirm original card is displayed.
  [[EarlGrey
      selectElementWithMatcher:grey_accessibilityID([NSString
                                   stringWithFormat:@"%@ %@",
                                                    enrolledCardNameAndLastFour,
                                                    ExpirationDateNSString()])]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Dismiss the bottom sheet by tapping outside.
  DismissPaymentsBottomSheetByTappingOutside();
}

// Tests that the payment sheet doesn't spam after filling from the KA on an
// autofocused field This ensures that crbug.com/389077460 doesn't happen.
- (void)testFillingFromKeyboardOnAutofocus {
  // TODO(crbug.com/443234028): Test is flaky on iPad.
  if ([ChromeEarlGrey isIPadIdiom]) {
    EARL_GREY_TEST_SKIPPED(@"Test skipped on iPad.");
  }

  // Clear the credit cards to remove the default local cards that aren't needed
  // for this test case.
  [AutofillAppInterface clearCreditCardStore];

  [AutofillAppInterface setUpFakeCreditCardServer];

  // Add the server credit card. Before loading the page so it can be in the
  // autofill suggestion upon autofocusing the credit card field.
  [AutofillAppInterface saveMaskedCreditCard];

  // Load page for testing autofocus.
  [self loadPaymentsWithAutofocusPage];

  // Create the payment form dynamically with a field programmatically
  // focused right after creation which will emulate an autofocus from the
  // perspective of the bottom sheet (because the element will be already
  // focused when the form is detected by Autofill which is when the sheet
  // listeners are attached). The keyboard will automatically pop up.
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId("create-form-btn")];

  // Wait for the keyboard accessory to appear.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:
                      manual_fill::FormSuggestionViewMatcher()];

  // Tap on the card chip in the KA.
  id<GREYMatcher> serverCardChip = KeyboardAccessoryCreditCardSuggestionChip();
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:serverCardChip];
  [[EarlGrey selectElementWithMatcher:serverCardChip] performAction:grey_tap()];

  // Tap on the "Cancel" button on the card unmask dialog to dismiss the dialog.
  id<GREYMatcher> cancelBtnMatcher =
      grey_allOf(grey_buttonTitle(l10n_util::GetNSString(IDS_CANCEL)),
                 grey_sufficientlyVisible(), nil);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:cancelBtnMatcher];
  [[EarlGrey selectElementWithMatcher:cancelBtnMatcher]
      performAction:grey_tap()];
  // Give enough time so the sheet would have shown if it was wrongly
  // triggered after dismissing the card unmask dialog (can be from any action,
  // it doesn't matter).
  base::test::ios::SpinRunLoopWithMinDelay(kBottomSheetAbsenceCheckDelay);

  // Verify that the sheet didn't pop up after filling from the KA on the
  // autofocused field. Use the continue button of the sheet as a proxy.
  [[EarlGrey selectElementWithMatcher:ContinueButton()]
      assertWithMatcher:grey_nil()];
}

// Tests that the sheet is NOT shown if a field that was previously recognized
// as a credit card field dynamically changes to a non-credit card field type
// (e.g. password) before it is tapped, verifying that listeners are correctly
// detached during re-evaluations.
- (void)testPaymentsBottomSheetNotShownAfterFieldTypeChanges {
  [self loadPaymentsPage];

  // At this point, the page is loaded and listeners are attached.
  // Execute JS to mutate the field so it is no longer recognized as a credit
  // card field. We change its type to 'password' which forces Autofill to
  // classify it as a password field.
  [ChromeEarlGrey
      evaluateJavaScriptForSideEffect:
          @"document.getElementById('CCName').type = 'password';"
          @"document.getElementById('CCName').autocomplete = 'new-password';"];

  // Trigger a form rescan so that the new field type is picked up by Autofill.
  // Reset the histogram tester to capture only new metrics from this point.
  chrome_test_util::GREYAssertErrorNil(
      [MetricsAppInterface releaseHistogramTester]);
  chrome_test_util::GREYAssertErrorNil(
      [MetricsAppInterface setupHistogramTester]);
  [self triggerFormRescan];

  // Wait for the form rescan to be processed by Autofill.
  bool metricLogged =
      base::test::ios::WaitUntilConditionOrTimeout(base::Seconds(2), ^bool {
        return [MetricsAppInterface
                   expectTotalCount:1
                       forHistogram:@"Autofill.Timing.ParseFormsAsync."
                                    @"UpdateCache"] == nil;
      });
  GREYAssertTrue(metricLogged, @"Autofill did not update its cache.");

  // Tap on the field.
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId("CCName")];

  // Wait enough time to hypothetically show the sheet if it was still
  // listening.
  base::test::ios::SpinRunLoopWithMinDelay(base::Seconds(1));

  // Verify that the sheet wasn't shown because the listener should be detached.
  // We check for the absence of the 'Continue' button which only appears on the
  // sheet.
  [[EarlGrey selectElementWithMatcher:ContinueButton()]
      assertWithMatcher:grey_nil()];

  // Since the trigger (tap) was completely ignored by the iOS bottom sheet
  // logic (because the JS listener was removed), no trigger metrics for
  // Payments Bottom Sheet should be recorded at all.
  GREYAssertNil(
      [MetricsAppInterface
          expectTotalCount:0
              forHistogram:@"IOS.PaymentsBottomSheet.ExitReason"],
      @"IOS.PaymentsBottomSheet.ExitReason was recorded when the sheet "
      @"should not have been triggered");

  // The keyboard should instead appear because it's a standard password field
  // tap.
  [ChromeEarlGrey waitForKeyboardToAppear];
}

// Test that payments bottom sheet is dismissed upon cross-document navigation.
- (void)testPaymentsBottomSheetDismissesOnCrossDocumentNavigation {
  [self loadPaymentsPage];

  // Tap on the credit card field to trigger the Payments Bottom Sheet. Use the
  // unverified tap because the tap's effect is browser-side (presenting the
  // bottom sheet), which `WaitOnResponsiveContinueButton()` verifies directly
  // without the flaky JS mousedown round-trip.
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementUnverified(
                        [ElementSelector selectorWithElementID:kFormCardName])];

  id<GREYMatcher> continueButton = WaitOnResponsiveContinueButton();

  // Navigate to a form-free document so the new page cannot re-arm the bottom
  // sheet while the dismissal is being asserted.
  [ChromeEarlGrey loadURL:self.testServer->GetURL(kDestinationUrl)];
  [ChromeEarlGrey waitForWebStateContainingText:kDestinationPageText];

  // Verify that the bottom sheet is automatically dismissed upon navigation.
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:continueButton];

  // Verify that the bottom sheet dismissal is recorded with
  // kNavigationOrTabChange, and not as a bad provider failure or generic
  // dismissal.
  const int expectedBucket = static_cast<int>(
      PaymentsSuggestionBottomSheetExitReason::kNavigationOrTabChange);
  bool metricLogged = base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForActionTimeout, ^bool {
        return [MetricsAppInterface
                   expectUniqueSampleWithCount:1
                                     forBucket:expectedBucket
                                  forHistogram:
                                      @"IOS.PaymentsBottomSheet.ExitReason"] ==
               nil;
      });
  GREYAssertTrue(metricLogged,
                 @"IOS.PaymentsBottomSheet.ExitReason should record "
                 @"kNavigationOrTabChange upon navigation dismissal.");
}

// Loads a page hosted on `self.testServer` containing a cross-origin child
// credit card iframe served from `secondTestServer`, and waits for Autofill to
// parse the child frame form.
- (void)loadCrossOriginChildFrameWithServer:
    (net::test_server::EmbeddedTestServer&)secondTestServer {
  secondTestServer.ServeFilesFromSourceDirectory(
      "ios/testing/data/http_server_files");
  GREYAssertTrue(secondTestServer.Start(),
                 @"Second test server did not start.");

  const GURL childFrameURL = secondTestServer.GetURL(kCreditCardChildFrameUrl);
  const GURL parentURL = net::AppendQueryParameter(
      self.testServer->GetURL(kCreditCardChildAutofocusUrl), "child_src",
      childFrameURL.spec());
  [ChromeEarlGrey loadURL:parentURL];
  [ChromeEarlGrey
      waitForWebStateContainingText:"Autofill Test - Child Frame Autofocus"];
  [ChromeEarlGrey
      waitForJavaScriptCondition:@"window.childFrameLoaded === true"];
  [AutofillAppInterface considerCreditCardFormSecureForTesting];

  // Wait for Autofill to parse the child frame credit card form so that
  // bottom-sheet listeners are attached before interacting with the input.
  bool formParsed = base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForActionTimeout, ^bool {
        return [MetricsAppInterface
                   expectTotalCount:0
                       forHistogram:@"Autofill.FormEvents.CreditCard"] != nil;
      });
  GREYAssertTrue(formParsed, @"Autofill did not parse the child frame form.");
}

// Taps the credit card input inside the cross-origin child frame and returns a
// matcher for the Payments Bottom Sheet's Continue button once visible.
- (id<GREYMatcher>)openPaymentsBottomSheetFromCrossOriginChildFrame {
  XCUIApplication* app = [[XCUIApplication alloc] init];
  XCUIElement* childCardField = app.webViews.textFields.firstMatch;
  GREYAssertTrue(
      [childCardField
          waitForExistenceWithTimeout:base::test::ios::kWaitForUIElementTimeout
                                          .InSecondsF()],
      @"Credit card input in cross-origin child frame did not appear.");
  [childCardField tap];
  return WaitOnResponsiveContinueButton();
}

// Tests that the Payments Bottom Sheet is not shown when a credit card field
// in a child frame is autofocused without user interaction.
- (void)testPaymentsBottomSheetNotShownOnChildFrameAutofocus {
  net::test_server::EmbeddedTestServer secondTestServer;
  [self loadCrossOriginChildFrameWithServer:secondTestServer];

  // Trigger programmatic focus in the child frame after listeners attach.
  [ChromeEarlGrey evaluateJavaScriptForSideEffect:
                      @"document.getElementById('child_frame').contentWindow."
                      @"postMessage({type: 'triggerAutofocus'}, '*');"];
  [ChromeEarlGrey
      waitForJavaScriptCondition:@"window.childAutofocusTriggered === true"];

  // Verify that the focus event reached the browser and was rejected due to
  // lacking user interaction.
  constexpr int kUserNotInteractingBucket =
      2;  // PaymentsBottomSheetUserGestureStatus::kUserNotInteracting
  bool rejectionLogged = base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForActionTimeout, ^bool {
        return [MetricsAppInterface
                   expectUniqueSampleWithCount:1
                                     forBucket:kUserNotInteractingBucket
                                  forHistogram:@"IOS.PaymentsBottomSheet."
                                               @"UserGestureStatus"] == nil;
      });
  GREYAssertTrue(rejectionLogged,
                 @"Expected kUserNotInteracting to be recorded.");

  // Wait minimum time to ensure the sheet does not appear.
  base::test::ios::SpinRunLoopWithMinDelay(kBottomSheetAbsenceCheckDelay);

  // Verify that the sheet was not shown.
  [[EarlGrey selectElementWithMatcher:ContinueButton()]
      assertWithMatcher:grey_nil()];
}

// Tests that when an originating cross-origin child frame is replaced while the
// Payments Bottom Sheet is visible, accepting the sheet fails closed and does
// not fill any credit card data into the replacement frame.
- (void)testPaymentsBottomSheetDoesNotFillReplacedCrossOriginChildFrame {
  net::test_server::EmbeddedTestServer secondTestServer;
  [self loadCrossOriginChildFrameWithServer:secondTestServer];

  id<GREYMatcher> continueButton =
      [self openPaymentsBottomSheetFromCrossOriginChildFrame];

  // While the bottom sheet is open, replace the originating cross-origin child
  // frame with a different-origin credit card form (hosted on self.testServer)
  // and trigger focus in the replacement frame to simulate the frame-hijack
  // repro from b/579075257.
  const GURL replacementFrameURL =
      self.testServer->GetURL(kCreditCardChildFrameUrl);
  [ChromeEarlGrey
      evaluateJavaScriptForSideEffect:
          [NSString stringWithFormat:
                        @"window.childFrameLoaded = false;"
                        @"window.childAutofocusTriggered = false;"
                        @"document.getElementById('child_frame').src = '%s';",
                        replacementFrameURL.spec().c_str()]];
  [ChromeEarlGrey
      waitForJavaScriptCondition:@"window.childFrameLoaded === true"];
  [ChromeEarlGrey evaluateJavaScriptForSideEffect:
                      @"document.getElementById('child_frame').contentWindow."
                      @"postMessage({type: 'triggerAutofocus'}, '*');"];
  [ChromeEarlGrey
      waitForJavaScriptCondition:@"window.childAutofocusTriggered === true"];

  // Accept the card on the sheet; AutofillAgent must fail closed because the
  // originating frame is no longer live.
  [[EarlGrey selectElementWithMatcher:continueButton] performAction:grey_tap()];
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:continueButton];

  // Wait before checking so a late asynchronous fill would be caught.
  base::test::ios::SpinRunLoopWithMinDelay(kBottomSheetAbsenceCheckDelay);

  // Verify no credit card data was filled into the replacement frame.
  [ChromeEarlGrey waitForJavaScriptCondition:
                      @"document.getElementById('child_frame').contentDocument."
                      @"getElementById('CCNo').value === '' && "
                      @"document.getElementById('child_frame').contentDocument."
                      @"getElementById('CCName').value === ''"];
}

// Tests end-to-end resilience when the originating cross-origin child frame
// stays alive while a different-origin sibling iframe is inserted and
// programmatically focuses its own credit card field: depending on async focus
// timing, accepting the Payments Bottom Sheet either fills Frame A or fails
// closed, and never fills sibling Frame B.
- (void)testPaymentsBottomSheetDoesNotFillSiblingFrameAfterFocusShift {
  net::test_server::EmbeddedTestServer secondTestServer;
  [self loadCrossOriginChildFrameWithServer:secondTestServer];

  id<GREYMatcher> continueButton =
      [self openPaymentsBottomSheetFromCrossOriginChildFrame];

  // Keep Frame A alive and insert a different-origin sibling Frame B (hosted on
  // self.testServer) that programmatically focuses its own credit card field
  // (gestureless focus shift; `_lastReceived*` frame mismatch is also covered
  // directly in `AutofillAgentTest`).
  const GURL siblingFrameURL =
      self.testServer->GetURL(kCreditCardChildFrameUrl);
  [ChromeEarlGrey
      evaluateJavaScriptForSideEffect:
          [NSString stringWithFormat:
                        @"(function() {"
                        @"  window.siblingFrameLoaded = false;"
                        @"  window.childAutofocusTriggered = false;"
                        @"  const sibling = document.createElement('iframe');"
                        @"  sibling.id = 'sibling_frame';"
                        @"  sibling.addEventListener('load', function() {"
                        @"    window.siblingFrameLoaded = true;"
                        @"  });"
                        @"  sibling.src = '%s';"
                        @"  document.body.appendChild(sibling);"
                        @"})();",
                        siblingFrameURL.spec().c_str()]];
  [ChromeEarlGrey
      waitForJavaScriptCondition:@"window.siblingFrameLoaded === true"];
  [ChromeEarlGrey
      waitForJavaScriptCondition:
          @"document.getElementById('sibling_frame').contentDocument."
          @"getElementById('CCName') !== null"];
  [ChromeEarlGrey evaluateJavaScriptForSideEffect:
                      @"document.getElementById('sibling_frame').contentWindow."
                      @"postMessage({type: 'triggerAutofocus'}, '*');"];
  [ChromeEarlGrey
      waitForJavaScriptCondition:@"window.childAutofocusTriggered === true"];

  // Accept the card on Frame A's Payments Bottom Sheet.
  [[EarlGrey selectElementWithMatcher:continueButton] performAction:grey_tap()];
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:continueButton];

  // Wait before checking so a late asynchronous fill would be caught.
  base::test::ios::SpinRunLoopWithMinDelay(kBottomSheetAbsenceCheckDelay);

  // Depending on async focus/listener timing, Frame B's programmatic focus may
  // or may not overwrite `AutofillAgent`'s `_lastReceived*` before the tap, so
  // either Frame A is filled or `AutofillAgent` fails closed; in both cases
  // sibling Frame B must receive zero card data.
  [ChromeEarlGrey
      waitForJavaScriptCondition:
          @"document.getElementById('sibling_frame').contentDocument."
          @"getElementById('CCNo').value === '' && "
          @"document.getElementById('sibling_frame').contentDocument."
          @"getElementById('CCName').value === ''"];
}

@end

// Test suite for testing the new blur approach.
@interface PaymentsSuggestionBottomSheetWithNewBlurEGTest
    : PaymentsSuggestionBottomSheetEGTest

@end

@implementation PaymentsSuggestionBottomSheetWithNewBlurEGTest

- (bool)shouldUseNewBlur {
  return YES;
}

- (void)testPaymentsBottomSheetNotShownOnChildFrameAutofocus {
  EARL_GREY_TEST_SKIPPED(
      @"Programmatic focus does not emit mousedown under NewBlur.");
}

// No op test to have the test fixture visible.
- (void)testVoid {
}

@end
