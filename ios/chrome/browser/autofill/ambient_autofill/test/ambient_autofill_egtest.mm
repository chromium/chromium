// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <string_view>

#import "base/strings/sys_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "base/time/time.h"
#import "components/autofill/core/common/autofill_debug_features.h"
#import "components/autofill/core/common/autofill_features.h"
#import "components/personal_context/core/personal_context_debug_features.h"
#import "components/personal_context/core/personal_context_prefs.h"
#import "components/signin/internal/identity_manager/account_capabilities_constants.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/authentication/test/signin_earl_grey.h"
#import "ios/chrome/browser/autofill/test/autofill_app_interface.h"
#import "ios/chrome/browser/autofill/test/autofill_egtest_util.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/common/ui/elements/form_input_accessory_view.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/earl_grey/chrome_actions.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "ios/web/public/test/element_selector.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "ui/base/l10n/l10n_util.h"

using autofill::FocusWebElementWithId;
using base::test::ios::kWaitForActionTimeout;
using base::test::ios::WaitUntilConditionOrTimeout;
using chrome_test_util::ButtonWithAccessibilityLabelId;
using chrome_test_util::ContextMenuItemWithAccessibilityLabelId;
using chrome_test_util::SettingsDoneButton;
using chrome_test_util::TapWebElementUnverified;
using chrome_test_util::WebViewMatcher;
using personal_context::prefs::
    kPersonalContextAmbientAutofillNoticeImpressionCount;
using personal_context::prefs::
    kPersonalContextAmbientAutofillNoticeShouldBeShown;

namespace {

constexpr char kFormPassportNumber[] = "passportNumber";
constexpr char kFormPassportOwnerName[] = "passportOwnerName";
constexpr char kFormPassportCountryCode[] = "passportCountryCode";
constexpr char kFormPassportIssueDate[] = "passportIssueDate";
constexpr char kFormPassportExpirationDate[] = "passportExpirationDate";

NSString* const kPassportEntityType = @"Passport";
NSString* const kPassportNumber = @"LR1234567";
NSString* const kPassportOwnerName = @"Pippi Långstrump";
NSString* const kPassportCountry = @"Sweden";
NSString* const kPassportIssueDate = @"2010-09-01";
NSString* const kPassportExpirationDate = @"2019-08-30";

// Form and field signature overrides for `/passport_form.html`, generated via
// `autofill::CalculateFormSignature` and
// `autofill::CalculateFieldSignatureForField`.
constexpr char kPassportOverrideParam[] = "4641858130178050027_57480302_169-"
                                          "4641858130178050027_1260605411_7-"
                                          "4641858130178050027_2806930637_170-"
                                          "4641858130178050027_1520818241_172-"
                                          "4641858130178050027_2813548763_171";

// Returns the expected accessibility label for the Sian (Personal Context)
// passport suggestion chip in the keyboard accessory bar.
NSString* PersonalContextPassportSuggestionAccessibilityLabel() {
  NSString* obfuscated_number =
      [AutofillAppInterface obfuscatedValue:kPassportNumber
                        visibleSuffixLength:4];
  NSString* base_label =
      [NSString stringWithFormat:@"%@, %@ · %@", obfuscated_number,
                                 kPassportEntityType, kPassportOwnerName];
  return l10n_util::GetNSStringF(
      IDS_IOS_AUTOFILL_ACCNAME_SUGGESTION, base::SysNSStringToUTF16(base_label),
      l10n_util::GetStringUTF16(IDS_AUTOFILL_AI_SUGGESTED_BY_GEMINI));
}

// Matcher for the Sian (Personal Context) passport suggestion chip.
id<GREYMatcher> PersonalContextPassportChipMatcher() {
  return grey_allOf(grey_accessibilityLabel(
                        PersonalContextPassportSuggestionAccessibilityLabel()),
                    grey_ancestor(grey_accessibilityID(
                        kFormInputAccessoryViewAccessibilityID)),
                    grey_sufficientlyVisible(), nil);
}

// Signs in an eligible user and enables Ambient Autofill and Gemini consent
// preferences.
void SetUpEligibleUser() {
  FakeSystemIdentity* fake_identity = [FakeSystemIdentity fakeIdentity1];
  [SigninEarlGrey addFakeIdentity:fake_identity
                 withCapabilities:@{
                   @(kCanUseModelExecutionFeaturesName) : @YES,
                   @(kCanUseGeminiInChromeCapabilityName) : @YES,
                 }];
  [SigninEarlGrey signinWithFakeIdentity:fake_identity];
  [ChromeEarlGrey
      setBoolValue:YES
       forUserPref:personal_context::prefs::
                       kPersonalContextInAutofillSettingsToggleStatus];
  [ChromeEarlGrey
      setBoolValue:NO
       forUserPref:kPersonalContextAmbientAutofillNoticeShouldBeShown];
  [ChromeEarlGrey
      setIntegerValue:0
          forUserPref:kPersonalContextAmbientAutofillNoticeImpressionCount];
  [ChromeEarlGrey
      setBoolValue:NO
       forUserPref:prefs::kAmbientAutofillNoticeExplicitlyAcknowledged];
  [ChromeEarlGrey setBoolValue:YES forUserPref:prefs::kIOSBwgConsent];
  [ChromeEarlGrey setIntegerValue:0 forUserPref:prefs::kGeminiEnabledByPolicy];
  [ChromeEarlGrey setBoolValue:NO
                   forUserPref:prefs::kAIHubEligibilityTriggered];
}

}  // namespace

// Integration tests for Ambient Autofill with Personal Context (Sian) entities.
@interface AmbientAutofillTestCase : ChromeTestCase
@end

@implementation AmbientAutofillTestCase

- (AppLaunchConfiguration)appConfigurationForTestCase {
  AppLaunchConfiguration config;
  config.features_enabled.push_back(
      autofill::features::kAutofillAmbientAutofill);
  config.features_enabled.push_back(
      autofill::features::kAutofillAmbientAutofillSuppression);
  config.features_enabled.push_back(
      autofill::features::kAutofillAiWithDataSchema);
  config.features_enabled.push_back(
      autofill::features::debug::kAutofillAiForceOptIn);
  config.features_enabled.push_back(
      autofill::features::kAutofillAiAlwaysTriggerServerModel);
  config.features_enabled_and_params.push_back(
      {autofill::features::debug::kAutofillOverridePredictions,
       {{"spec", kPassportOverrideParam}}});
  config.features_enabled.push_back(
      personal_context::features::debug::
          kAutofillAmbientAutofillSkipEligibilityChecks);
  return config;
}

- (void)setUp {
  [super setUp];

  if (!self.testServer->Started()) {
    GREYAssertTrue(self.testServer->Start(), @"Test server failed to start.");
  }

  SetUpEligibleUser();

  [self addTeardownBlock:^{
    [AutofillAppInterface clearPersonalContextPassportEntity];
  }];
}

#pragma mark - Tests

// Tests the full Sian passport flow: showing the Sian passport suggestion chip
// when focusing a passport field and filling all passport form fields with the
// unmasked Sian passport when tapped.
- (void)testFillPersonalContextPassportForm {
  GREYAssertTrue([AutofillAppInterface savePersonalContextPassportEntity],
                 @"Failed to save Personal Context passport entity.");
  [self loadPassportPage];
  [self focusPassportNumberField];

  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:PersonalContextPassportChipMatcher()];

  // Tap the Sian passport suggestion chip and verify all passport fields are
  // filled with the unmasked values.
  [[EarlGrey selectElementWithMatcher:PersonalContextPassportChipMatcher()]
      performAction:grey_tap()];

  [self verifyFieldWithIDHasBeenFilled:kFormPassportNumber
                                 value:kPassportNumber];
  [self verifyFieldWithIDHasBeenFilled:kFormPassportOwnerName
                                 value:kPassportOwnerName];
  [self verifyFieldWithIDHasBeenFilled:kFormPassportCountryCode
                                 value:kPassportCountry];
  [self verifyFieldWithIDHasBeenFilled:kFormPassportIssueDate
                                 value:kPassportIssueDate];
  [self verifyFieldWithIDHasBeenFilled:kFormPassportExpirationDate
                                 value:kPassportExpirationDate];
}

// Tests that long-pressing a Sian passport suggestion chip displays the
// Personal Context context menu with "Open settings", "View sources", and
// "Remove" actions.
- (void)testPersonalContextPassportContextMenu {
  GREYAssertTrue([AutofillAppInterface savePersonalContextPassportEntity],
                 @"Failed to save Personal Context passport entity.");
  [self loadPassportPage];
  [self focusPassportNumberField];

  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:PersonalContextPassportChipMatcher()];
  [[EarlGrey selectElementWithMatcher:PersonalContextPassportChipMatcher()]
      performAction:grey_longPress()];

  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:
                      ContextMenuItemWithAccessibilityLabelId(
                          IDS_IOS_CONTEXT_MENU_OPEN_SETTINGS)];
  [[EarlGrey selectElementWithMatcher:ContextMenuItemWithAccessibilityLabelId(
                                          IDS_IOS_AUTOFILL_AI_VIEW_SOURCES)]
      assertWithMatcher:grey_sufficientlyVisible()];
  [[EarlGrey selectElementWithMatcher:ContextMenuItemWithAccessibilityLabelId(
                                          IDS_IOS_AUTOFILL_AI_REMOVE_ACTION)]
      assertWithMatcher:grey_sufficientlyVisible()];
}

// Tests that tapping "Settings" on the Ambient Autofill notice bottom sheet
// dismisses the notice and opens the "Suggestions from Gemini" settings page.
- (void)testAmbientAutofillNoticeTapSettingsOpensSuggestionsFromGemini {
  [ChromeEarlGrey
      setBoolValue:YES
       forUserPref:kPersonalContextAmbientAutofillNoticeShouldBeShown];
  GREYAssertTrue([AutofillAppInterface savePersonalContextPassportEntity],
                 @"Failed to save Personal Context passport entity.");
  [self loadPassportPage];
  [self triggerAmbientAutofillNotice];

  id<GREYMatcher> settingsButton =
      ButtonWithAccessibilityLabelId(IDS_IOS_AMBIENT_AUTOFILL_NOTICE_SETTINGS);
  [[EarlGrey selectElementWithMatcher:settingsButton] performAction:grey_tap()];
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:settingsButton];
  GREYAssertFalse(
      [ChromeEarlGrey
          userBooleanPref:kPersonalContextAmbientAutofillNoticeShouldBeShown],
      @"Ambient Autofill notice should be marked as acknowledged.");
  GREYAssertTrue(
      [ChromeEarlGrey
          userBooleanPref:prefs::kAmbientAutofillNoticeExplicitlyAcknowledged],
      @"Tapping Settings should record explicit Ambient Autofill notice "
      @"acknowledgment.");

  id<GREYMatcher> settingsTitle =
      grey_allOf(grey_text(l10n_util::GetNSString(
                     IDS_IOS_PERSONAL_CONTEXT_AUTOFILL_SETTINGS_TITLE)),
                 grey_ancestor(grey_kindOfClass([UINavigationBar class])), nil);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:settingsTitle];
  [ChromeEarlGrey
      waitForSufficientlyVisibleElementWithMatcher:
          grey_text(l10n_util::GetNSString(
              IDS_IOS_PERSONAL_CONTEXT_AUTOFILL_SETTINGS_SWITCH_TITLE))];

  [[EarlGrey selectElementWithMatcher:SettingsDoneButton()]
      performAction:grey_tap()];
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:settingsTitle];
}

// Tests that swiping down to dismiss the Ambient Autofill notice does not mark
// it as acknowledged, so it is shown again on subsequent visits until
// explicitly acknowledged.
- (void)testAmbientAutofillNoticeSwipeDownDoesNotAcknowledge {
  [ChromeEarlGrey
      setBoolValue:YES
       forUserPref:kPersonalContextAmbientAutofillNoticeShouldBeShown];
  GREYAssertTrue([AutofillAppInterface savePersonalContextPassportEntity],
                 @"Failed to save Personal Context passport entity.");
  [self loadPassportPage];
  [self triggerAmbientAutofillNotice];

  id<GREYMatcher> noticeTitle =
      grey_text(l10n_util::GetNSString(IDS_IOS_AMBIENT_AUTOFILL_NOTICE_TITLE));
  [[EarlGrey selectElementWithMatcher:noticeTitle]
      performAction:grey_swipeFastInDirection(kGREYDirectionDown)];
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:noticeTitle];
  GREYAssertTrue(
      [ChromeEarlGrey
          userBooleanPref:kPersonalContextAmbientAutofillNoticeShouldBeShown],
      @"Swiping down should not mark Ambient Autofill notice as acknowledged.");
  GREYAssertEqual(
      [ChromeEarlGrey
          userIntegerPref:kPersonalContextAmbientAutofillNoticeImpressionCount],
      1, @"First notice impression should be recorded.");
  GREYAssertFalse(
      [ChromeEarlGrey
          userBooleanPref:prefs::kAmbientAutofillNoticeExplicitlyAcknowledged],
      @"Swiping down should not set explicit acknowledgment marker.");

  // `AutofillBottomSheetTabHelper::ShowAmbientAutofillNotice` detaches notice
  // listeners for the current page load so subsequent taps on the same page
  // are not blocked. Reloading re-attaches listeners because the notice was
  // not acknowledged, so tapping the field again re-shows the notice.
  [self loadPassportPage];
  [self triggerAmbientAutofillNotice];
  GREYAssertEqual(
      [ChromeEarlGrey
          userIntegerPref:kPersonalContextAmbientAutofillNoticeImpressionCount],
      2, @"Second notice impression should be recorded.");

  id<GREYMatcher> okButton =
      ButtonWithAccessibilityLabelId(IDS_IOS_AMBIENT_AUTOFILL_NOTICE_OK);
  [[EarlGrey selectElementWithMatcher:okButton] performAction:grey_tap()];
  [ChromeEarlGrey waitForUIElementToDisappearWithMatcher:noticeTitle];
  GREYAssertFalse(
      [ChromeEarlGrey
          userBooleanPref:kPersonalContextAmbientAutofillNoticeShouldBeShown],
      @"Tapping OK should mark Ambient Autofill notice as acknowledged.");
  GREYAssertEqual(
      [ChromeEarlGrey
          userIntegerPref:kPersonalContextAmbientAutofillNoticeImpressionCount],
      0, @"Acknowledging should reset the notice impression count.");
  GREYAssertTrue(
      [ChromeEarlGrey
          userBooleanPref:prefs::kAmbientAutofillNoticeExplicitlyAcknowledged],
      @"Tapping OK should set explicit acknowledgment marker.");
}

#pragma mark - Private

// Taps `#passportNumber` until the Ambient Autofill notice bottom sheet
// appears.
- (void)triggerAmbientAutofillNotice {
  id<GREYMatcher> settingsButton =
      ButtonWithAccessibilityLabelId(IDS_IOS_AMBIENT_AUTOFILL_NOTICE_SETTINGS);
  // `/passport_form.html` has no `<meta name="viewport">`, so retry centering
  // and tapping `#passportNumber` until the notice sheet appears (since the
  // bottom-sheet listener blurs the input, `FocusWebElementWithId` cannot wait
  // on `document.activeElement`).
  auto isNoticeShown = ^bool {
    NSError* error = nil;
    [[EarlGrey selectElementWithMatcher:settingsButton]
        assertWithMatcher:grey_sufficientlyVisible()
                    error:&error];
    return error == nil;
  };
  NSString* scrollScript = [NSString
      stringWithFormat:
          @"document.getElementById('%s').scrollIntoView({block: 'center'});",
          kFormPassportNumber];
  ElementSelector* selector =
      [ElementSelector selectorWithElementID:kFormPassportNumber];
  GREYCondition* noticeShown = [GREYCondition
      conditionWithName:@"Ambient Autofill notice shown"
                  block:^BOOL {
                    if (isNoticeShown()) {
                      return YES;
                    }
                    [ChromeEarlGrey
                        evaluateJavaScriptForSideEffect:scrollScript];
                    NSError* error = nil;
                    [[EarlGrey selectElementWithMatcher:WebViewMatcher()]
                        performAction:TapWebElementUnverified(selector)
                                error:&error];
                    if (error != nil) {
                      return NO;
                    }
                    return WaitUntilConditionOrTimeout(base::Seconds(1),
                                                       isNoticeShown);
                  }];
  GREYAssertTrue(
      [noticeShown waitWithTimeout:kWaitForActionTimeout.InSecondsF()],
      @"Ambient Autofill notice sheet did not appear.");
}

// Loads the passport form test page and waits for server prediction overrides
// to be applied to the cached form.
- (void)loadPassportPage {
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/passport_form.html")];
  [ChromeEarlGrey waitForWebStateContainingText:"Passport"];
  // Local heuristics classify `/passport_form.html` fields as `UNKNOWN_TYPE`;
  // `PASSPORT_*` types are only applied asynchronously via
  // `kAutofillOverridePredictions` in
  // `AutofillManager::OnLoadedServerPredictions`. Focusing the field before
  // predictions arrive causes `AutofillAiManager` to produce no suggestions.
  GREYAssertTrue([AutofillAppInterface waitForServerPredictionsInMainFrame],
                 @"Server predictions were not applied to cached forms.");
}

// Scrolls to and focuses the passport number input field, then waits for the
// keyboard accessory view to appear.
- (void)focusPassportNumberField {
  // `/passport_form.html` has no `<meta name="viewport">`, so on iOS 27
  // `WKWebView` may still be settling its initial zoom scale and `contentInset`
  // right after page load (especially following a Tab Grid-to-BVC transition),
  // causing a single coordinate tap to miss `#passportNumber`.
  // `FocusWebElementWithId` centers the element and retries with freshly
  // computed coordinates until `document.activeElement` matches.
  FocusWebElementWithId(kFormPassportNumber);
  // Wait for the keyboard accessory bar rather than `-waitForKeyboardToAppear`,
  // since these tests interact with accessory suggestions and the accessory
  // view can be shown even when the software keyboard stays hidden.
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:
          grey_accessibilityID(kFormInputAccessoryViewAccessibilityID)
                                  timeout:kWaitForActionTimeout];
}

// Verifies that the HTML input field with `fieldID` has been filled with
// `value`.
- (void)verifyFieldWithIDHasBeenFilled:(std::string_view)fieldID
                                 value:(NSString*)value {
  NSString* condition = [NSString
      stringWithFormat:@"window.document.getElementById('%@').value === '%@'",
                       base::SysUTF8ToNSString(fieldID), value];
  [ChromeEarlGrey waitForJavaScriptCondition:condition];
}

@end
