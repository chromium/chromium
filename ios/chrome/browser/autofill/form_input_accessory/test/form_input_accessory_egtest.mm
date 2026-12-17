// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <UIKit/UIKit.h>
#import <XCTest/XCTest.h>

#import <tuple>

#import "base/i18n/language_tag.h"
#import "base/i18n/tag_converters.h"
#import "base/strings/strcat.h"
#import "base/strings/sys_string_conversions.h"
#import "base/strings/utf_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "base/time/time.h"
#import "components/autofill/core/browser/field_types.h"
#import "components/autofill/core/browser/filling/field_filling_util.h"
#import "components/autofill/core/browser/test_utils/autofill_test_util.h"
#import "components/autofill/core/common/autofill_debug_features.h"
#import "components/autofill/core/common/autofill_features.h"
#import "components/autofill/ios/common/features.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/password_manager/core/browser/password_ui_utils.h"
#import "components/password_manager/core/common/password_manager_features.h"
#import "components/strings/grit/components_strings.h"
#import "components/sync/base/features.h"
#import "components/sync/service/sync_prefs.h"
#import "components/webauthn/ios/features.h"
#import "ios/chrome/browser/authentication/test/signin_earl_grey.h"
#import "ios/chrome/browser/autofill/manual_fill/public/manual_fill_constants.h"
#import "ios/chrome/browser/autofill/manual_fill/test/manual_fill_matchers.h"
#import "ios/chrome/browser/autofill/model/form_suggestion_constants.h"
#import "ios/chrome/browser/autofill/test/autofill_app_interface.h"
#import "ios/chrome/browser/device_reauth/test/reauthentication_app_interface.h"
#import "ios/chrome/browser/metrics/model/metrics_app_interface.h"
#import "ios/chrome/browser/passwords/bottom_sheet/test/credential_suggestion_bottom_sheet_app_interface.h"
#import "ios/chrome/browser/passwords/model/password_manager_app_interface.h"
#import "ios/chrome/browser/passwords/password_suggestion/public/password_suggestion_constants.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/common/ui/elements/form_input_accessory_view.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/earl_grey/chrome_actions.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/chrome/test/earl_grey/test_switches.h"
#import "ios/chrome/test/scoped_eg_synchronization_disabler.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "ios/testing/earl_grey/matchers.h"
#import "ios/testing/test_tag_registry.h"
#import "net/base/apple/url_conversions.h"
#import "net/test/embedded_test_server/default_handlers.h"
#import "ui/base/l10n/l10n_util.h"
#import "ui/base/l10n/l10n_util_mac.h"

namespace {

constexpr char kFormUsername[] = "un";
constexpr char kFormPassword[] = "pw";

constexpr char kSigninUffFormUsername[] = "single_un";
constexpr char kSigninUffFormPassword[] = "single_pw";

constexpr char kFormCardName[] = "CCName";
constexpr char kFormCardNumber[] = "CCNo";
constexpr char kFormCardExpirationMonth[] = "CCExpiresMonth";
constexpr char kFormCardExpirationYear[] = "CCExpiresYear";

constexpr char kFormName[] = "form_name";
constexpr char kFormAddress[] = "form_address";
constexpr char kFormCity[] = "form_city";
constexpr char kFormState[] = "form_state";
constexpr char kFormZip[] = "form_zip";

constexpr NSString* kExampleUsername = @"user";
constexpr NSString* kExamplePassword = @"password";
constexpr NSString* kExampleBackupPassword = @"backup password";

constexpr char kFormPassportNumber[] = "passportNumber";
constexpr char kFormPassportOwnerName[] = "passportOwnerName";
constexpr char kFormPassportCountryCode[] = "passportCountryCode";
constexpr char kFormPassportIssueDate[] = "passportIssueDate";
constexpr char kFormPassportExpirationDate[] = "passportExpirationDate";

constexpr NSString* kPassportEntityType = @"Passport";
constexpr NSString* kPassportNumber = @"LR1234567";
constexpr NSString* kPassportOwnerName = @"Pippi Långstrump";
constexpr NSString* kPassportCountry = @"Sweden";
constexpr NSString* kPassportIssueDate = @"2010-09-01";
constexpr NSString* kPassportExpirationDate = @"2019-08-30";

constexpr char kFormVehicleOwner[] = "vehicleOwner";
constexpr char kFormVehicleMake[] = "vehicleMake";
constexpr char kFormVehicleModel[] = "vehicleModel";
constexpr char kFormVehicleYear[] = "vehicleYear";
constexpr char kFormVehicleLicensePlate[] = "vehicleLicensePlate";
constexpr char kFormVehiclePlateState[] = "vehiclePlateState";
constexpr char kFormVehicleVIN[] = "vehicleVIN";

constexpr NSString* kVehicleOwner = @"Knecht Ruprecht";
constexpr NSString* kVehicleMake = @"BMW";
constexpr NSString* kVehicleModel = @"Series 2";
constexpr NSString* kVehicleYear = @"2025";
constexpr NSString* kVehicleLicensePlate = @"123456";
constexpr NSString* kVehiclePlateState = @"California";
constexpr NSString* kVehicleVIN = @"12312345";
constexpr NSString* kVehicleChipAccessibilityLabel = @"BMW, Vehicle · Series 2";
// Those values are generated by using
// autofill::CalculateFieldSignatureForField and
// autofill::CalculateFormSignature.
constexpr std::string_view kPassportOverrideParam =
    "4641858130178050027_57480302_169-"
    "4641858130178050027_1260605411_7-"
    "4641858130178050027_2806930637_170-"
    "4641858130178050027_1520818241_172-"
    "4641858130178050027_2813548763_171";

// Those values are generated by using
// autofill::CalculateFieldSignatureForField and
// autofill::CalculateFormSignature.
constexpr std::string_view kVehicleOverrideParam =
    "3343056218385819478_1092605073_178-"
    "3343056218385819478_2435123338_179-"
    "3343056218385819478_3040116536_185-"
    "3343056218385819478_1294171443_7-"
    "3343056218385819478_3811017579_176-"
    "3343056218385819478_2296829005_186-"
    "3343056218385819478_3849212670_177";

NSString* PassportSuggestionAccessibilityLabel() {
  std::u16string obfuscated_number =
      autofill::GetObfuscatedValue(base::SysNSStringToUTF16(kPassportNumber),
                                   /*visible_suffix_length=*/4);
  return [NSString stringWithFormat:@"%@, %@ · %@",
                                    base::SysUTF16ToNSString(obfuscated_number),
                                    kPassportEntityType, kPassportOwnerName];
}

// Matcher for the autofill password suggestion chip in the keyboard accessory.
id<GREYMatcher> KeyboardAccessoryPasswordSuggestion(NSString* realm) {
  id<GREYMatcher> text_matcher;
  if ([ChromeEarlGrey isIPadIdiom]) {
    // On iPad, the suggestion text is an attributed string containing the
    // signon realm or "Password" on the 2nd line, depending on whether passkey
    // conditional login is enabled.
    NSString* realm_text =
        [NSString stringWithFormat:@"%@\n%@", kExampleUsername, realm];
    NSString* password_subtext = [NSString
        stringWithFormat:@"%@\n%@", kExampleUsername,
                         l10n_util::GetNSString(IDS_IOS_PASSWORD_SUBTEXT)];
    text_matcher =
        grey_anyOf(grey_text(realm_text), grey_text(password_subtext), nil);
  } else {
    text_matcher = grey_text(kExampleUsername);
  }
  return grey_allOf(text_matcher,
                    grey_ancestor(grey_accessibilityID(
                        kFormInputAccessoryViewAccessibilityID)),
                    nil);
}

// Matcher for the autofill backup password suggestion chip in the keyboard
// accessory.
id<GREYMatcher> KeyboardAccessoryBackupPasswordSuggestion(NSString* realm) {
  NSString* label = l10n_util::GetNSString(
      IDS_IOS_KEYBOARD_ACCESSORY_RECOVERY_PASSWORD_ACCESSIBILITY_LABEL);

  NSString* realm_label =
      [NSString stringWithFormat:@"%@, %@, %@", kExampleUsername, realm, label];
  NSString* password_subtext = l10n_util::GetNSString(IDS_IOS_PASSWORD_SUBTEXT);
  NSString* passkey_label =
      [NSString stringWithFormat:@"%@, %@, %@", kExampleUsername,
                                 password_subtext, label];
  id<GREYMatcher> accessibility_label_matcher =
      grey_anyOf(grey_accessibilityLabel(realm_label),
                 grey_accessibilityLabel(passkey_label), nil);
  id<GREYMatcher> backup_icon = grey_accessibilityID(
      kRecoveryPasswordSuggestionIconAccessibilityIdentifier);
  return grey_allOf(accessibility_label_matcher,
                    grey_descendant(KeyboardAccessoryPasswordSuggestion(realm)),
                    grey_descendant(backup_icon), nullptr);
}

// Matcher for the credit card suggestion chip.
id<GREYMatcher> KeyboardAccessoryCreditCardSuggestion() {
  autofill::CreditCard card = autofill::test::GetCreditCard();

  NSString* username = base::SysUTF16ToNSString(card.GetInfo(
      autofill::CREDIT_CARD_NAME_FULL,
      base::i18n::GetLanguageTagFromString(l10n_util::GetLocaleOverride())
          .value_or(base::i18n::GetKnownLanguageTag("und"))));
  if ([ChromeEarlGrey isIPadIdiom]) {
    // On iPad, the suggestion text is an attributed string containing the
    // obfuscated credit card on the 2nd line.
    NSString* network = base::SysUTF16ToNSString(
        card.NetworkAndLastFourDigits(/*obfuscation_length=*/2));
    return grey_text([NSString stringWithFormat:@"%@\n%@", username, network]);
  } else {
    return grey_text(username);
  }
}

// Matcher for the address suggestion chip.
id<GREYMatcher> KeyboardAccessoryAddressSuggestion(
    autofill::FieldType field_type) {
  autofill::AutofillProfile profile = autofill::test::GetFullProfile();
  NSString* value = base::SysUTF16ToNSString(profile.GetRawInfo(field_type));
  if ([ChromeEarlGrey isIPadIdiom]) {
    // On iPad, the suggestion text is an attributed string containing the
    // street address on the 2nd line.
    NSString* street_address = base::SysUTF16ToNSString(
        profile.GetRawInfo(autofill::ADDRESS_HOME_LINE1));
    return grey_text(
        [NSString stringWithFormat:@"%@\n%@", value, street_address]);
  } else {
    return grey_text(value);
  }
}

// Verifies that the number of accepted address suggestions recorded for the
// given `suggestion_index` is as expected.
void CheckAddressAutofillSuggestionAcceptedIndexMetricsCount(
    NSInteger suggestion_index) {
  GREYAssertNil(
      [MetricsAppInterface
          expectUniqueSampleWithCount:1
                            forBucket:suggestion_index
                         forHistogram:
                             @"Autofill.SuggestionAcceptedIndex.Address"],
      @"Unexpected histogram count for accepted address suggestion index.");

  GREYAssertNil(
      [MetricsAppInterface
          expectUniqueSampleWithCount:1
                            forBucket:suggestion_index
                         forHistogram:@"Autofill.UserAcceptedSuggestionAtIndex."
                                      @"Address.KeyboardAccessory"],
      @"Unexpected histogram count for keyboard accessory accepted address "
      @"suggestion index.");
}

// Verifies that the number of accepted card suggestions recorded for the given
// `suggestion_index` is as expected.
void CheckCardAutofillSuggestionAcceptedIndexMetricsCount(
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
                                      @"CreditCard.KeyboardAccessory"],
      @"Unexpected histogram count for keyboard accessory accepted card "
      @"suggestion index.");
}

// Verifies that the number of accepted password suggestions recorded for the
// given `suggestion_index` is as expected.
void CheckPasswordAutofillSuggestionAcceptedIndexMetricsCount(
    NSInteger suggestion_index) {
  GREYAssertNil(
      [MetricsAppInterface
          expectUniqueSampleWithCount:1
                            forBucket:suggestion_index
                         forHistogram:@"Autofill.UserAcceptedSuggestionAtIndex."
                                      @"Password.KeyboardAccessory"],
      @"Unexpected histogram count for keyboard accessory accepted password "
      @"suggestion index.");
}

// Slowly type characters using the keyboard by waiting between each tap.
void SlowlyTypeText(NSString* text) {
  for (NSUInteger i = 0; i < [text length]; ++i) {
    // Wait some time before typing the character.
    base::test::ios::SpinRunLoopWithMinDelay(base::Milliseconds(200));
    // Type a single character so the user input can be effective.
    [ChromeEarlGrey
        simulatePhysicalKeyboardEvent:[text
                                          substringWithRange:NSMakeRange(i, 1)]
                                flags:0];
  }
}

}  // namespace

@interface FormInputAccessoryEGTest : ChromeTestCase
@end

@implementation FormInputAccessoryEGTest


- (void)setUp {
  [super setUp];

  // Set up server.
  net::test_server::RegisterDefaultHandlers(self.testServer);
  GREYAssertTrue(self.testServer->Start(), @"Server did not start.");

  // Make sure a credit card suggestion is available.
  [AutofillAppInterface clearCreditCardStore];
  [AutofillAppInterface saveLocalCreditCard];
  // Make sure an address suggestion is available.
  [AutofillAppInterface clearProfilesStore];
  [AutofillAppInterface saveExampleProfile];

  // Set up histogram tester.
  chrome_test_util::GREYAssertErrorNil(
      [MetricsAppInterface setupHistogramTester]);
  [MetricsAppInterface overrideMetricsAndCrashReportingForTesting];
}

- (void)tearDownHelper {
  // Close tabs  before clearing the stores in the case the
  // stores are needed when the tabs are closing (e.g. to upload votes).
  [[self class] closeAllTabs];

  GREYAssertTrue([PasswordManagerAppInterface clearCredentials],
                 @"Clearing credentials wasn't done.");
  [AutofillAppInterface clearCreditCardStore];
  [AutofillAppInterface clearProfilesStore];

  // Clean up histogram tester.
  [MetricsAppInterface stopOverridingMetricsAndCrashReportingForTesting];
  chrome_test_util::GREYAssertErrorNil(
      [MetricsAppInterface releaseHistogramTester]);
  [super tearDownHelper];
}

// Helper function for setting up the configs for Autofill AI.
- (void)configureAutofillAiWithConfig:(AppLaunchConfiguration&)config
                        overrideParam:(std::string_view)overrideParam {
  config.features_enabled.push_back(
      autofill::features::kAutofillAiWithDataSchema);
  config.features_enabled.push_back(
      autofill::features::debug::kAutofillAiForceOptIn);

  config.features_enabled_and_params.push_back(
      {autofill::features::debug::kAutofillOverridePredictions,
       {{"spec", std::string(overrideParam)}}});

  config.features_enabled.push_back(
      autofill::features::kAutofillAiAlwaysTriggerServerModel);
}

- (AppLaunchConfiguration)appConfigurationForTestCase {
  AppLaunchConfiguration config;
  if ([self isRunningTest:@selector(testFillPassportForm)] ||
      [self isRunningTest:@selector(testReauthPriorToFillPassportForm)]) {
    [self configureAutofillAiWithConfig:config
                          overrideParam:kPassportOverrideParam];
  } else if ([self isRunningTest:@selector(testFillAndUndoVehicleForm)]) {
    [self configureAutofillAiWithConfig:config
                          overrideParam:kVehicleOverrideParam];
  } else {
    config.features_disabled.push_back(
        autofill::features::debug::kAutofillServerCommunication);
  }
  if ([self isRunningTest:@selector(testReauthPriorToFillPassportForm)]) {
    config.features_enabled.push_back(
        autofill::features::kAutofillAiReauthRequired);
  }
  if ([self isRunningTest:@selector(testAddressHomeAndWorkIPH)]) {
    config.iph_feature_enabled =
        feature_engagement::kIPHAutofillHomeWorkProfileSuggestionFeature.name;
  }

  if ([self isRunningTest:@selector(testAccountNameEmailIPH)]) {
    config.iph_feature_enabled =
        feature_engagement::kIPHAutofillAccountNameEmailSuggestionFeature.name;
  }

  if ([self isRunningTest:@selector
            (testPasswordSuggestionsSubtext_ConditionalPasskeyLoginEnabled)]) {
    config.features_enabled.push_back(kIOSPasskeyShim);
    config.features_enabled.push_back(kIOSPasskeyConditionalLoginWithShim);
  }

  if ([self isRunningTest:@selector(testIgnoresEarlyTapOnAddressSuggestion)]) {
    config.additional_args.push_back(base::StrCat(
        {"--", test_switches::kOverrideIgnoreEarlyTapsOnSuggestionsDurationMs,
         "=60000"}));
  }

  return config;
}

#pragma mark - Helper methods

// Returns the signon realm.
- (NSString*)realm {
  return base::SysUTF8ToNSString(password_manager::GetShownOrigin(
      url::Origin::Create(self.testServer->base_url())));
}

// Returns the GURL for the simple login page.
- (GURL)loginPageURL {
  return self.testServer->GetURL("/simple_login_form.html");
}

// Loads simple login page on localhost.
- (void)loadLoginPage {
  // Loads simple page.
  [ChromeEarlGrey loadURL:[self loginPageURL]];
  [ChromeEarlGrey waitForWebStateContainingText:"Login form."];
}

// Load page on localhost to test username first flows.
- (void)loadUffLoginPage {
  // Loads simple page. It is on localhost so it is considered a secure context.
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/uff_login_forms.html")];
  [ChromeEarlGrey waitForWebStateContainingText:"Single username form."];
}

// Loads a page with a xframe credit card form hosted on localhost.
- (void)loadXframePaymentPage {
  // Loads page with xframe credit card from.
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/xframe_credit_card.html")];
  [ChromeEarlGrey
      waitForWebStateContainingText:"Autofill Test - Xframe Credit Card"];

  // Allow filling credit card data on the non-https localhost.
  [AutofillAppInterface considerCreditCardFormSecureForTesting];
}

// Loads a page with a xframe credit card that busts the limit of frames.
- (void)loadThrottledXframePaymentPage {
  // Loads page with xframe credit card from.
  [ChromeEarlGrey
      loadURL:self.testServer->GetURL("/xframe_credit_card_throttled.html")];
  [ChromeEarlGrey
      waitForWebStateContainingText:
          "Autofill Test - Xframe Credit Card - Frame Limit Exceeded"];

  // Allow filling credit card data on the non-https localhost.
  [AutofillAppInterface considerCreditCardFormSecureForTesting];
}

// Loads simple credit card page on localhost.
- (void)loadPaymentsPage {
  // Loads simple page.
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/credit_card.html")];
  [ChromeEarlGrey waitForWebStateContainingText:"Autofill Test"];

  // Localhost is not considered secure, therefore form security needs to be
  // overridden for the tests to work. This will allow us to fill the textfields
  // on the web page.
  [AutofillAppInterface considerCreditCardFormSecureForTesting];
}

// Loads simple address page on localhost.
- (void)loadAddressPage {
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/autofill_smoke_test.html")];
  [ChromeEarlGrey waitForWebStateContainingText:"Profile Autofill"];
}

// Loads simple address page with refill on localhost.
- (void)loadRefillAddressPage {
  [ChromeEarlGrey
      loadURL:self.testServer->GetURL("/autofill_refill_test.html")];
  [ChromeEarlGrey waitForWebStateContainingText:"Refill Profile Autofill"];
}

// Verifies that html field with the `id_attr` attribute has been filled with
// `value`.
- (void)verifyFieldWithIdHasBeenFilled:(std::string)id_attr
                                 value:(NSString*)value {
  [self verifyFieldWithIdHasBeenFilled:id_attr iframeId:"" value:value];
}

// Verifies that the field with the `id_attr` attribute in the frame with the
// `frameId` attribute is filled with `value`. `id_attr` correspond to the HTML
// element id attribute. Verifies the main frame when `frameId` is empty.
// Verifies child frames of the main frame when `frameId` is not empty.
- (void)verifyFieldWithIdHasBeenFilled:(std::string)id_attr
                              iframeId:(std::string)frameId
                                 value:(NSString*)value {
  NSString* condition =
      frameId.empty()
          ? [NSString
                stringWithFormat:
                    @"window.document.getElementById('%s').value === '%@'",
                    id_attr.c_str(), value]
          : [NSString stringWithFormat:
                          @"document.getElementById('%s').contentDocument."
                          @"getElementById('%s').value === '%@'",
                          frameId.c_str(), id_attr.c_str(), value];
  [ChromeEarlGrey waitForJavaScriptCondition:condition];
}

// Verifies that the username and password fields are filled.
- (void)verifyFieldsHaveBeenFilledWithUsername:(NSString*)username
                                      password:(NSString*)password {
  // Verify that the username field has been filled.
  [self verifyFieldWithIdHasBeenFilled:kFormUsername value:username];

  // Verify that the password field has been filled.
  [self verifyFieldWithIdHasBeenFilled:kFormPassword value:password];
}

// Verify credit card infos are filled.
- (void)verifyCreditCardInfosHaveBeenFilled:(autofill::CreditCard)card {
  base::i18n::LanguageTag locale =
      base::i18n::GetLanguageTagFromString(l10n_util::GetLocaleOverride())
          .value_or(base::i18n::GetKnownLanguageTag("und"));
  // Credit card name.
  NSString* name = base::SysUTF16ToNSString(
      card.GetInfo(autofill::CREDIT_CARD_NAME_FULL, locale));
  [self verifyFieldWithIdHasBeenFilled:kFormCardName value:name];

  // Credit card number.
  NSString* number = base::SysUTF16ToNSString(
      card.GetInfo(autofill::CREDIT_CARD_NUMBER, locale));
  [self verifyFieldWithIdHasBeenFilled:kFormCardNumber value:number];

  // Credit card expiration month.
  NSString* expMonth = base::SysUTF16ToNSString(
      card.GetInfo(autofill::CREDIT_CARD_EXP_MONTH, locale));
  [self verifyFieldWithIdHasBeenFilled:kFormCardExpirationMonth value:expMonth];

  // Credit card expiration year.
  NSString* expYear = base::SysUTF16ToNSString(
      card.GetInfo(autofill::CREDIT_CARD_EXP_4_DIGIT_YEAR, locale));
  [self verifyFieldWithIdHasBeenFilled:kFormCardExpirationYear value:expYear];
}

// Verify address infos are filled.
- (void)verifyAddressInfosHaveBeenFilled:(autofill::AutofillProfile)profile {
  base::i18n::LanguageTag locale =
      base::i18n::GetLanguageTagFromString(l10n_util::GetLocaleOverride())
          .value_or(base::i18n::GetKnownLanguageTag("und"));
  // Address name.
  NSString* name =
      base::SysUTF16ToNSString(profile.GetInfo(autofill::NAME_FULL, locale));
  [self verifyFieldWithIdHasBeenFilled:kFormName value:name];

  // Street address.
  NSString* address = base::SysUTF16ToNSString(
      profile.GetInfo(autofill::ADDRESS_HOME_LINE1, locale));
  [self verifyFieldWithIdHasBeenFilled:kFormAddress value:address];

  // Address City.
  NSString* city = base::SysUTF16ToNSString(
      profile.GetInfo(autofill::ADDRESS_HOME_CITY, locale));
  [self verifyFieldWithIdHasBeenFilled:kFormCity value:city];

  // Address State.
  NSString* state = base::SysUTF16ToNSString(
      profile.GetInfo(autofill::ADDRESS_HOME_STATE, locale));
  [self verifyFieldWithIdHasBeenFilled:kFormState value:state];

  // Address Zip
  NSString* zip = base::SysUTF16ToNSString(
      profile.GetInfo(autofill::ADDRESS_HOME_ZIP, locale));
  [self verifyFieldWithIdHasBeenFilled:kFormZip value:zip];
}

// Matcher for the bottom sheet's "Use Keyboard" button.
id<GREYMatcher> PaymentsBottomSheetUseKeyboardButton() {
  return chrome_test_util::ButtonWithAccessibilityLabelId(
      IDS_IOS_PAYMENT_BOTTOM_SHEET_USE_KEYBOARD);
}

// Save a passport entity into the local database so the suggestion is
// available.
- (void)savePassportEntity {
  GREYAssertTrue([AutofillAppInterface savePassportEntity],
                 @"Failed to save passport entity.");
}

// Save a vehicle entity into the local database so the suggestion is available.
- (void)saveVehicleEntity {
  GREYAssertTrue([AutofillAppInterface saveVehicleEntity],
                 @"Failed to save vehicle entity.");
}

// Loads simple passport page on localhost.
- (void)loadPassportPage {
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/passport_form.html")];
  [ChromeEarlGrey waitForWebStateContainingText:"Passport"];
}

// Loads simple vehicle page on localhost.
- (void)loadVehiclePage {
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/vehicle_form.html")];
  [ChromeEarlGrey waitForWebStateContainingText:"Vehicle"];
}

// Loads simple contenteditable page on localhost.
- (void)loadContentEditablePage {
  [ChromeEarlGrey loadURL:self.testServer->GetURL("/contenteditable.html")];
  [ChromeEarlGrey waitForWebStateContainingText:"contenteditable"];
}

#pragma mark - Tests

// Tests that tapping on a password related field opens the keyboard accessory
// with the proper suggestion visible and that tapping on that suggestion
// properly fills the related fields on the form.
TAG_SMOKE_TEST(FormInputAccessoryEGTest, testFillPasswordFieldsOnForm);
- (void)testFillPasswordFieldsOnForm {
  // Disable the credential bottom sheet.
  [CredentialSuggestionBottomSheetAppInterface disableBottomSheet];

  [ReauthenticationAppInterface mockReauthenticationModuleExpectedResult:
                                    ReauthenticationResult::kSuccess];

  NSString* username = kExampleUsername;
  NSString* password = kExamplePassword;
  [PasswordManagerAppInterface
      storeCredentialWithUsername:username
                         password:password
                              URL:net::NSURLWithGURL([self loginPageURL])];
  [self loadLoginPage];
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId(kFormPassword)];

  id<GREYMatcher> user_chip = KeyboardAccessoryPasswordSuggestion([self realm]);

  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:user_chip];

  [[EarlGrey selectElementWithMatcher:user_chip] performAction:grey_tap()];

  [self verifyFieldsHaveBeenFilledWithUsername:username password:password];

  // Verify that the acceptance of the password suggestion at index 0 was
  // correctly recorded.
  CheckPasswordAutofillSuggestionAcceptedIndexMetricsCount(
      /*suggestion_index=*/0);
}

// Tests that the username field is filled when it is the only field in the
// sign-in form.
- (void)testFillFieldOnFormWithSingleUsername {
  // Disable the credential bottom sheet.
  [CredentialSuggestionBottomSheetAppInterface disableBottomSheet];

  [ReauthenticationAppInterface mockReauthenticationModuleExpectedResult:
                                    ReauthenticationResult::kSuccess];

  NSString* username = kExampleUsername;
  NSString* password = kExamplePassword;
  [PasswordManagerAppInterface
      storeCredentialWithUsername:username
                         password:password
                              URL:net::NSURLWithGURL(self.testServer->GetURL(
                                      "/uff_login_forms.html"))];
  [self loadUffLoginPage];
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId(
                        kSigninUffFormUsername)];

  id<GREYMatcher> user_chip = KeyboardAccessoryPasswordSuggestion([self realm]);

  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:user_chip];

  [[EarlGrey selectElementWithMatcher:user_chip] performAction:grey_tap()];

  [self verifyFieldWithIdHasBeenFilled:kSigninUffFormUsername value:username];
}

// Tests that the password field is filled when it is the only field in the
// sign-in form.
- (void)testFillFieldOnFormWithSinglePassword {
  // Disable the credential bottom sheet.
  [CredentialSuggestionBottomSheetAppInterface disableBottomSheet];

  [ReauthenticationAppInterface mockReauthenticationModuleExpectedResult:
                                    ReauthenticationResult::kSuccess];

  NSString* username = kExampleUsername;
  NSString* password = kExamplePassword;
  [PasswordManagerAppInterface
      storeCredentialWithUsername:username
                         password:password
                              URL:net::NSURLWithGURL(self.testServer->GetURL(
                                      "/uff_login_forms.html"))];
  [self loadUffLoginPage];
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId(
                        kSigninUffFormPassword)];

  id<GREYMatcher> user_chip = KeyboardAccessoryPasswordSuggestion([self realm]);

  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:user_chip];

  [[EarlGrey selectElementWithMatcher:user_chip] performAction:grey_tap()];

  [self verifyFieldWithIdHasBeenFilled:kSigninUffFormPassword value:password];
}

// Tests that tapping on a credit card related field opens the keyboard
// accessory with the proper suggestions visible and that tapping on a
// suggestion properly fills the related fields on the form.
TAG_SMOKE_TEST(FormInputAccessoryEGTest, testFillCreditCardFieldsOnForm);
- (void)testFillCreditCardFieldsOnForm {
  [ReauthenticationAppInterface mockReauthenticationModuleCanAttempt:YES];
  [ReauthenticationAppInterface mockReauthenticationModuleExpectedResult:
                                    ReauthenticationResult::kSuccess];

  [AutofillAppInterface saveMaskedCreditCard];

  [self loadPaymentsPage];

  // Tap a credit card field to open the bottom sheet.
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId(kFormCardName)];

  id<GREYMatcher> useKeyboardButton = PaymentsBottomSheetUseKeyboardButton();

  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:useKeyboardButton];

  // Dismiss the bottom sheet and open the keyboard.
  [[EarlGrey selectElementWithMatcher:useKeyboardButton]
      performAction:grey_tap()];

  // Wait for the keyboard accessory to appear.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:
                      manual_fill::FormSuggestionViewMatcher()];

  // Scroll to the right of the keyboard accessory so that the second card
  // suggestion is visible.
  [[EarlGrey selectElementWithMatcher:manual_fill::FormSuggestionViewMatcher()]
      performAction:grey_scrollToContentEdge(kGREYContentEdgeRight)];

  id<GREYMatcher> cc_chip = KeyboardAccessoryCreditCardSuggestion();
  [[EarlGrey selectElementWithMatcher:cc_chip] performAction:grey_tap()];

  // Verify that the page is filled properly.
  [self verifyCreditCardInfosHaveBeenFilled:autofill::test::GetCreditCard()];

  // Verify that the acceptance of the card suggestion at index 1 was correctly
  // recorded.
  CheckCardAutofillSuggestionAcceptedIndexMetricsCount(/*suggestion_index=*/1);
}

// Tests that the field is recognized as modified by the user in the parsed form
// fields is effective in the case the user has edited the input field for real.
- (void)testFillCreditCardFieldsOnForm_UserEdited {
  // Fill using another test. The CVC number won't be filled because a local
  // card is used.
  [self testFillCreditCardFieldsOnForm];

  // Focus on the cvc field to fill it.
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId("cvc")];
  // Wait some time so the keyboard has time to show up then slowly type the CVC
  // number.
  base::test::ios::SpinRunLoopWithMinDelay(base::Milliseconds(200));
  SlowlyTypeText(@"123");

  // Submit so the perfect fill metric is recorded.
  [ChromeEarlGrey tapWebStateElementWithID:@"Submit"];

  // Verify the perfect fill metric in a wait loop to let the time to the submit
  // event to be propagated down to the browser. A not perfect fill should be
  // recorded because the user has manually edited the CVC field which wasn't
  // filled.
  GREYAssertTrue(
      base::test::ios::WaitUntilConditionOrTimeout(
          base::Seconds(2),
          ^() {
            return [MetricsAppInterface
                       expectUniqueSampleWithCount:1
                                         forBucket:0
                                      forHistogram:@"Autofill.PerfectFilling."
                                                   @"CreditCards"] == nil;
          }),
      @"Autofill.PerfectFilling.CreditCards verification failed");
}

// Tests that the field is recognized as unmodified by the user in the parsed
// form fields in the case the user didn't edit the fields that weren't filled.
- (void)testFillCreditCardFieldsOnForm_NotUserEdited {
  // Fill using another test. The CVC number won't be filled because a local
  // card is used.
  [self testFillCreditCardFieldsOnForm];

  // Submit so the perfect fill metric is recorded.
  [ChromeEarlGrey tapWebStateElementWithID:@"Submit"];

  // Verify the perfect fill metric in a wait loop to let the time to the submit
  // event to be propagated down to the browser. A perfect fill should be
  // recorded because the user didn't edit the unfilled CVC field.
  GREYAssertTrue(
      base::test::ios::WaitUntilConditionOrTimeout(
          base::Seconds(2),
          ^() {
            return [MetricsAppInterface
                       expectUniqueSampleWithCount:1
                                         forBucket:1
                                      forHistogram:@"Autofill.PerfectFilling."
                                                   @"CreditCards"] == nil;
          }),
      @"Autofill.PerfectFilling.CreditCards verification failed");
}

// Tests that a xframe credit card form can be filled from the keyboard
// accessory.
- (void)testFillXframeCreditCardForm {
  // Mock reauth so it allows filling sensitive information without the need for
  // real authentication.
  [ReauthenticationAppInterface mockReauthenticationModuleCanAttempt:YES];
  [ReauthenticationAppInterface mockReauthenticationModuleExpectedResult:
                                    ReauthenticationResult::kSuccess];

  // Load the xframe payment page.
  [self loadXframePaymentPage];

  // Tap a credit card field to open the bottom sheet.
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId(kFormCardName)];
  id<GREYMatcher> useKeyboardButton = PaymentsBottomSheetUseKeyboardButton();
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:useKeyboardButton];

  // Dismiss the bottom sheet and open the keyboard.
  [[EarlGrey selectElementWithMatcher:useKeyboardButton]
      performAction:grey_tap()];

  // Tap on the credit card chip.
  id<GREYMatcher> cc_chip = KeyboardAccessoryCreditCardSuggestion();
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:cc_chip];
  [[EarlGrey selectElementWithMatcher:cc_chip] performAction:grey_tap()];

  // Verify that the credit card fields were filled correctly across frames.
  base::i18n::LanguageTag locale =
      base::i18n::GetLanguageTagFromString(l10n_util::GetLocaleOverride())
          .value_or(base::i18n::GetKnownLanguageTag("und"));
  std::vector<std::tuple<autofill::FieldType, std::string, std::string>>
      fields_to_verify = {
          std::make_tuple(autofill::CREDIT_CARD_NAME_FULL, "", kFormCardName),
          std::make_tuple(autofill::CREDIT_CARD_NUMBER, "cc-number-frame",
                          kFormCardNumber),
          std::make_tuple(autofill::CREDIT_CARD_EXP_MONTH, "cc-exp-frame",
                          kFormCardExpirationMonth),
          std::make_tuple(autofill::CREDIT_CARD_EXP_4_DIGIT_YEAR,
                          "cc-exp-frame", kFormCardExpirationYear),
  };

  autofill::CreditCard card = autofill::test::GetCreditCard();
  for (const auto& [field_type, frame_id_attr, field_id_attr] :
       fields_to_verify) {
    NSString* value =
        base::SysUTF16ToNSString(card.GetInfo(field_type, locale));
    [self verifyFieldWithIdHasBeenFilled:field_id_attr
                                iframeId:frame_id_attr
                                   value:value];
  }
}

// Tests that child frame throttling can be enforced for xframe credit card
// form.
- (void)testFillXframeCreditCardFormThrottled {
  // Mock reauth so it allows filling sensitive information without the need for
  // real authentication.
  [ReauthenticationAppInterface mockReauthenticationModuleCanAttempt:YES];
  [ReauthenticationAppInterface mockReauthenticationModuleExpectedResult:
                                    ReauthenticationResult::kSuccess];

  // Load the xframe payment page.
  [self loadThrottledXframePaymentPage];

  // Tap a credit card field to open the KA. The bottom sheet isn't triggered
  // where there is only a name field in the credit card form.
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId(kFormCardName)];

  // Tap on the credit card chip.
  id<GREYMatcher> cc_chip = KeyboardAccessoryCreditCardSuggestion();
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:cc_chip];
  [[EarlGrey selectElementWithMatcher:cc_chip] performAction:grey_tap()];

  // Verify that the credit card fields were filled correctly across frames,
  // where the name field should be filled but the other fields should remain
  // unfilled because the limit of child frames was busted which results in not
  // building the frame tree for the form.

  base::i18n::LanguageTag locale =
      base::i18n::GetLanguageTagFromString(l10n_util::GetLocaleOverride())
          .value_or(base::i18n::GetKnownLanguageTag("und"));

  // Verify that the cardholder name field on the main frame was filled which
  // doesn't require the frame tree.
  autofill::CreditCard card = autofill::test::GetCreditCard();
  [self verifyFieldWithIdHasBeenFilled:kFormCardName
                              iframeId:""
                                 value:base::SysUTF16ToNSString(card.GetInfo(
                                           autofill::CREDIT_CARD_NAME_FULL,
                                           locale))];

  // Verify that the fields on other frames weren't filled as they require the
  // frame tree which wasn't constructed because the limit of frames was busted.
  std::vector<std::tuple<autofill::FieldType, std::string, std::string>>
      empty_fields_to_verify = {
          std::make_tuple(autofill::CREDIT_CARD_NUMBER, "cc-number-frame",
                          kFormCardNumber),
          std::make_tuple(autofill::CREDIT_CARD_EXP_MONTH, "cc-exp-frame",
                          kFormCardExpirationMonth),
          std::make_tuple(autofill::CREDIT_CARD_EXP_4_DIGIT_YEAR,
                          "cc-exp-frame", kFormCardExpirationYear),
  };
  for (const auto& [field_type, frame_id_attr, field_id_attr] :
       empty_fields_to_verify) {
    [self verifyFieldWithIdHasBeenFilled:field_id_attr
                                iframeId:frame_id_attr
                                   value:@""];
  }
}

// Tests that the bottom sheet cohabitates well with other non-credit card forms
// when the fix for the payment sheet across iframes is enabled. This makes sure
// that crbug.com/417449733 doesn't occur.
- (void)testFillXframeCreditCardForm_WithPaymentSheetFix {
  // Mock reauth so it allows filling sensitive information without the need for
  // real authentication.
  [ReauthenticationAppInterface mockReauthenticationModuleCanAttempt:YES];
  [ReauthenticationAppInterface mockReauthenticationModuleExpectedResult:
                                    ReauthenticationResult::kSuccess];

  // Load the xframe payment page.
  [self loadXframePaymentPage];

  // Give time for the page to settle even if at this point we could read
  // content in the DOM. This is to prevent flakes.
  base::test::ios::SpinRunLoopWithMinDelay(base::Seconds(1));

  // Tap on the first address field and verify that the keyboard pops up and
  // offers address suggestions. name_address
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId("name_address")];
  id<GREYMatcher> name_chip =
      KeyboardAccessoryAddressSuggestion(autofill::NAME_FULL);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:name_chip];

  // Tap on another address field, below the first address field, and verify
  // that the keyboard pops up and offers address suggestions.
  [ChromeEarlGrey scrollWebStateElementIntoViewWithID:"city"];
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId("city")];
  id<GREYMatcher> address_chip =
      KeyboardAccessoryAddressSuggestion(autofill::ADDRESS_HOME_CITY);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:address_chip];

  // Verify that the payment bottom sheet is still displayed when tapping on
  // credit card fields.

  // Tap a credit card field to open the bottom sheet.
  [ChromeEarlGrey scrollWebStateElementIntoViewWithID:kFormCardName];
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId(kFormCardName)];
  id<GREYMatcher> useKeyboardButton = PaymentsBottomSheetUseKeyboardButton();
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:useKeyboardButton];

  // Dismiss the bottom sheet and open the keyboard.
  [[EarlGrey selectElementWithMatcher:useKeyboardButton]
      performAction:grey_tap()];

  // Verify that filling the payment form still works correctly.

  // Tap on the credit card chip.
  id<GREYMatcher> cc_chip = KeyboardAccessoryCreditCardSuggestion();
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:cc_chip];
  [[EarlGrey selectElementWithMatcher:cc_chip] performAction:grey_tap()];

  // Verify that the credit card fields were filled correctly across frames.
  base::i18n::LanguageTag locale =
      base::i18n::GetLanguageTagFromString(l10n_util::GetLocaleOverride())
          .value_or(base::i18n::GetKnownLanguageTag("und"));
  std::vector<std::tuple<autofill::FieldType, std::string, std::string>>
      fields_to_verify = {
          std::make_tuple(autofill::CREDIT_CARD_NAME_FULL, "", kFormCardName),
          std::make_tuple(autofill::CREDIT_CARD_NUMBER, "cc-number-frame",
                          kFormCardNumber),
          std::make_tuple(autofill::CREDIT_CARD_EXP_MONTH, "cc-exp-frame",
                          kFormCardExpirationMonth),
          std::make_tuple(autofill::CREDIT_CARD_EXP_4_DIGIT_YEAR,
                          "cc-exp-frame", kFormCardExpirationYear),
  };

  autofill::CreditCard card = autofill::test::GetCreditCard();
  for (const auto& [field_type, frame_id_attr, field_id_attr] :
       fields_to_verify) {
    NSString* value =
        base::SysUTF16ToNSString(card.GetInfo(field_type, locale));
    [self verifyFieldWithIdHasBeenFilled:field_id_attr
                                iframeId:frame_id_attr
                                   value:value];
  }
}

// Tests that tapping on an address related field opens the keyboard
// accessory with the proper suggestion visible and that tapping on that
// suggestion properly fills the related fields on the form.
TAG_SMOKE_TEST(FormInputAccessoryEGTest, testFillAddressFieldsOnForm);
- (void)testFillAddressFieldsOnForm {
  [self loadAddressPage];

  [ChromeEarlGrey scrollWebStateElementIntoViewWithID:kFormZip];

  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId(kFormZip)];

  id<GREYMatcher> address_chip =
      KeyboardAccessoryAddressSuggestion(autofill::ADDRESS_HOME_ZIP);

  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:address_chip];

  [[EarlGrey selectElementWithMatcher:address_chip] performAction:grey_tap()];

  // Verify that the page is filled properly.
  [self verifyAddressInfosHaveBeenFilled:autofill::test::GetFullProfile()];

  // Verify that the acceptance of the address suggestion at index 0 was
  // correctly recorded.
  CheckAddressAutofillSuggestionAcceptedIndexMetricsCount(
      /*suggestion_index=*/0);
  GREYAssertNil(
      [MetricsAppInterface
          expectUniqueSampleWithCount:1
                            forBucket:0
                         forHistogram:@"Autofill.iOS.KeyboardAccessory."
                                      @"EarlyTapIgnored"],
      @"Expected EarlyTapIgnored=false for accepted address suggestion.");
  GREYAssertNil(
      [MetricsAppInterface expectTotalCount:1
                               forHistogram:@"Autofill.iOS.KeyboardAccessory."
                                            @"TimeSinceSuggestionsShownOnTap"],
      @"Expected elapsed-time sample for accepted address suggestion.");
}

// Tests that tapping an address suggestion before the early-tap acceptance
// delay elapses does not fill the form or record acceptance metrics.
- (void)testIgnoresEarlyTapOnAddressSuggestion {
  [self loadAddressPage];

  [ChromeEarlGrey scrollWebStateElementIntoViewWithID:kFormZip];

  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId(kFormZip)];

  id<GREYMatcher> addressChip =
      KeyboardAccessoryAddressSuggestion(autofill::ADDRESS_HOME_ZIP);

  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:addressChip];

  [[EarlGrey selectElementWithMatcher:addressChip] performAction:grey_tap()];

  // Acceptance and early-tap metrics are recorded synchronously on tap, so
  // checking them immediately reliably catches any unintended acceptance.
  GREYAssertNil(
      [MetricsAppInterface
          expectUniqueSampleWithCount:1
                            forBucket:1
                         forHistogram:@"Autofill.iOS.KeyboardAccessory."
                                      @"EarlyTapIgnored"],
      @"Expected EarlyTapIgnored=true for early address suggestion tap.");
  GREYAssertNil(
      [MetricsAppInterface expectTotalCount:1
                               forHistogram:@"Autofill.iOS.KeyboardAccessory."
                                            @"TimeSinceSuggestionsShownOnTap"],
      @"Expected elapsed-time sample for early address suggestion tap.");
  GREYAssertNil(
      [MetricsAppInterface
          expectTotalCount:0
              forHistogram:@"Autofill.SuggestionAcceptedIndex.Address"],
      @"Expected no accepted address suggestion metric.");
  GREYAssertNil(
      [MetricsAppInterface
          expectTotalCount:0
              forHistogram:@"Autofill.UserAcceptedSuggestionAtIndex."
                           @"Address.KeyboardAccessory"],
      @"Expected no keyboard accessory accepted address suggestion metric.");

  [[EarlGrey selectElementWithMatcher:addressChip]
      assertWithMatcher:grey_sufficientlyVisible()];
  [self verifyFieldWithIdHasBeenFilled:kFormName value:@""];
  [self verifyFieldWithIdHasBeenFilled:kFormAddress value:@""];
  [self verifyFieldWithIdHasBeenFilled:kFormCity value:@""];
  [self verifyFieldWithIdHasBeenFilled:kFormZip value:@""];
}

// Tests that tapping on a name field of a dinamically expanding address form
// and accepting the keyboard accessory suggestion automatically autofills the
// whole address.
- (void)testReFillAddressFieldsOnForm {
  [self loadRefillAddressPage];

  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId(kFormName)];

  id<GREYMatcher> name_chip =
      KeyboardAccessoryAddressSuggestion(autofill::NAME_FULL);

  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:name_chip];

  // Autofill the name field to uncover the rest of the address form.
  [[EarlGrey selectElementWithMatcher:name_chip] performAction:grey_tap()];

  // Verify that the whole address was filled properly.
  [self verifyAddressInfosHaveBeenFilled:autofill::test::GetFullProfile()];
}

// Tests the IPH feature for a Home and Work account profile.
- (void)testAddressHomeAndWorkIPH {
  // Delete the profile that is added on `-setUp`.
  [AutofillAppInterface clearProfilesStore];
  // Store one address.
  [AutofillAppInterface saveExampleHomeAndWorkAccountProfile];

  [self loadAddressPage];

  // Synchronization off because the tap on element 'kFormZip' completes only
  // after the IPH has already disappeared. This leads to a subsequent error
  // when trying to verify that the IPH appeared.
  ScopedSynchronizationDisabler disabler;

  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId(kFormZip)];

  id<GREYMatcher> iph_chip = grey_text(l10n_util::GetNSString(
      IDS_AUTOFILL_IPH_HOME_AND_WORK_ACCOUNT_PROFILE_SUGGESTION));

  // Ensure the Home and Work suggestion IPH appears.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:iph_chip];
}

// Tests the IPH feature for account name and email profile.
- (void)testAccountNameEmailIPH {
  // Delete the profile that is added on `-setUp`.
  [AutofillAppInterface clearProfilesStore];
  // Store one address.
  [AutofillAppInterface saveExampleAccountNameEmailProfile];

  [self loadAddressPage];

  // Synchronization off because the tap on element 'kFormZip' completes only
  // after the IPH has already disappeared. This leads to a subsequent error
  // when trying to verify that the IPH appeared.
  ScopedSynchronizationDisabler disabler;

  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId(kFormZip)];

  id<GREYMatcher> iph_chip = grey_text(
      l10n_util::GetNSString(IDS_AUTOFILL_IPH_ACCOUNT_NAME_EMAIL_SUGGESTION));

  // Ensure the Name and Email suggestion IPH appears.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:iph_chip];
}

// Tests that the manual fill button opens the expanded manual fill view.
- (void)testOpenExpandedManualFillView {
  [self loadLoginPage];

  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId(kFormPassword)];

  id<GREYMatcher> manual_fill_button = grey_allOf(
      grey_accessibilityLabel(
          l10n_util::GetNSString(IDS_IOS_AUTOFILL_PASSWORD_AUTOFILL_DATA)),
      grey_ancestor(
          grey_accessibilityID(kFormInputAccessoryViewAccessibilityID)),
      nil);

  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:manual_fill_button];

  [[EarlGrey selectElementWithMatcher:manual_fill_button]
      performAction:grey_tap()];

  id<GREYMatcher> expanded_manual_fill_view =
      grey_accessibilityID(manual_fill::kExpandedManualFillViewID);

  [[EarlGrey selectElementWithMatcher:expanded_manual_fill_view]
      assertWithMatcher:grey_sufficientlyVisible()];
}

// Tests that the manual fill button title is hidden in compact mode (tablets
// only).
- (void)testManualFillButtonTitleIsHiddenInCompactMode {
  if (![ChromeEarlGrey areMultipleWindowsSupported]) {
    EARL_GREY_TEST_SKIPPED(
        @"Skipped for iPhone (the manual fill button has no title on iPhone)");
  }

  [self loadAddressPage];

  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId(kFormZip)];

  id<GREYMatcher> manual_fill_button = grey_accessibilityLabel(
      l10n_util::GetNSString(IDS_IOS_AUTOFILL_ACCNAME_AUTOFILL_DATA));
  id<GREYMatcher> manual_fill_button_title = grey_text(
      l10n_util::GetNSString(IDS_IOS_AUTOFILL_ACCNAME_ALL_AUTOFILL_DATA));

  // Verify that the manual fill button is visible.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:manual_fill_button];

  // Verify that the manual fill button title is visible.
  [[EarlGrey selectElementWithMatcher:manual_fill_button_title]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Make the window compact by using split screen.
  [ChromeEarlGrey openNewWindow];
  [ChromeEarlGrey waitForForegroundWindowCount:2];

  // Verify that the manual fill button is still visible.
  [[EarlGrey selectElementWithMatcher:manual_fill_button]
      assertWithMatcher:grey_sufficientlyVisible()];

  // Verify that the manual fill button has no title.
  [[EarlGrey selectElementWithMatcher:manual_fill_button_title]
      assertWithMatcher:grey_notVisible()];

  // Exit split screen.
  [ChromeEarlGrey closeWindowWithNumber:1];
  [ChromeEarlGrey waitForForegroundWindowCount:1];
}

// Tests that a backup password appears as expected in the keyboard accessory
// and that it can be used to fill the form.
- (void)testUseBackupPassword {
  // Disable the credential bottom sheet.
  [CredentialSuggestionBottomSheetAppInterface disableBottomSheet];

  // Set up the reauthentication module.
  [ReauthenticationAppInterface mockReauthenticationModuleExpectedResult:
                                    ReauthenticationResult::kSuccess];

  // Save a credential with a backup password.
  NSString* username = kExampleUsername;
  NSString* backupPassword = kExampleBackupPassword;
  [PasswordManagerAppInterface
      storeCredentialWithUsername:username
                         password:kExamplePassword
                              URL:net::NSURLWithGURL([self loginPageURL])
                           shared:NO
                   backupPassword:kExampleBackupPassword];

  // Load the page and tap on a field to trigger the keyboard accessory.
  [self loadLoginPage];
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId(kFormPassword)];

  // Tap on the backup password suggestion once visible.
  id<GREYMatcher> backup_password_suggestion =
      KeyboardAccessoryBackupPasswordSuggestion([self realm]);
  [ChromeEarlGrey
      waitForUIElementToAppearWithMatcher:backup_password_suggestion];
  [[EarlGrey selectElementWithMatcher:backup_password_suggestion]
      performAction:grey_tap()];

  [self verifyFieldsHaveBeenFilledWithUsername:username
                                      password:backupPassword];
}

// Tests that an Autofill AI passport suggestion successfully fills a passport
// form.
- (void)testFillPassportForm {
  [self savePassportEntity];
  [self loadPassportPage];

  // Enhanced Autofill only works for signed in users.
  [SigninEarlGrey signinWithFakeIdentity:[FakeSystemIdentity fakeIdentity1]];

  // Tap the passport number field to trigger suggestions.
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId(kFormPassportNumber)];

  // Verify the suggestion chip is shown and tap it.
  id<GREYMatcher> passport_chip = grey_allOf(
      grey_accessibilityLabel(PassportSuggestionAccessibilityLabel()),
      grey_ancestor(
          grey_accessibilityID(kFormInputAccessoryViewAccessibilityID)),
      nil);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:passport_chip];
  [[EarlGrey selectElementWithMatcher:passport_chip] performAction:grey_tap()];

  // Verify that the page is filled properly.
  [self verifyFieldWithIdHasBeenFilled:kFormPassportNumber
                                 value:kPassportNumber];
  [self verifyFieldWithIdHasBeenFilled:kFormPassportOwnerName
                                 value:kPassportOwnerName];
  [self verifyFieldWithIdHasBeenFilled:kFormPassportCountryCode
                                 value:kPassportCountry];
  [self verifyFieldWithIdHasBeenFilled:kFormPassportIssueDate
                                 value:kPassportIssueDate];
  [self verifyFieldWithIdHasBeenFilled:kFormPassportExpirationDate
                                 value:kPassportExpirationDate];
}

// Tests that reauthentication happens prior to Autofill AI passport suggestion
// filling a passport form.
- (void)testReauthPriorToFillPassportForm {
  [ReauthenticationAppInterface mockReauthenticationModuleCanAttempt:YES];
  [ReauthenticationAppInterface mockReauthenticationModuleExpectedResult:
                                    ReauthenticationResult::kSuccess];
  // Disable skipping the reauthentication.
  [ReauthenticationAppInterface mockReauthenticationModuleShouldSkipReAuth:NO];

  [self savePassportEntity];
  [self loadPassportPage];

  // Enhanced Autofill only works for signed in users.
  [SigninEarlGrey signinWithFakeIdentity:[FakeSystemIdentity fakeIdentity1]];

  // Tap the passport number field to trigger suggestions.
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId(kFormPassportNumber)];

  // Verify the suggestion chip is shown and tap it.
  id<GREYMatcher> passport_chip = grey_allOf(
      grey_accessibilityLabel(PassportSuggestionAccessibilityLabel()),
      grey_ancestor(
          grey_accessibilityID(kFormInputAccessoryViewAccessibilityID)),
      nil);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:passport_chip];
  [[EarlGrey selectElementWithMatcher:passport_chip] performAction:grey_tap()];

  // Verify that the field has not been filled before reauthentication.
  [self verifyFieldWithIdHasBeenFilled:kFormPassportNumber value:@""];

  // Manually trigger the successful re-authentication result.
  [ReauthenticationAppInterface mockReauthenticationModuleReturnMockedResult];

  // Verify that the page is filled properly.
  [self verifyFieldWithIdHasBeenFilled:kFormPassportNumber
                                 value:kPassportNumber];
  [self verifyFieldWithIdHasBeenFilled:kFormPassportOwnerName
                                 value:kPassportOwnerName];
  [self verifyFieldWithIdHasBeenFilled:kFormPassportCountryCode
                                 value:kPassportCountry];
  [self verifyFieldWithIdHasBeenFilled:kFormPassportIssueDate
                                 value:kPassportIssueDate];
  [self verifyFieldWithIdHasBeenFilled:kFormPassportExpirationDate
                                 value:kPassportExpirationDate];
}

// Tests that an Autofill AI vehicle suggestion successfully fills a vehicle
// form and can be undone.
- (void)testFillAndUndoVehicleForm {
  [self saveVehicleEntity];
  [self loadVehiclePage];

  // Enhanced Autofill only works for signed in users.
  [SigninEarlGrey signinWithFakeIdentity:[FakeSystemIdentity fakeIdentity1]];

  // Tap the vehicle make field to trigger suggestions.
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId(kFormVehicleMake)];

  id<GREYMatcher> vehicle_chip =
      grey_accessibilityLabel(kVehicleChipAccessibilityLabel);

  // Wait for the suggestion form to appear.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:vehicle_chip];

  [[EarlGrey selectElementWithMatcher:vehicle_chip] performAction:grey_tap()];

  // Verify that the page is filled properly.
  [self verifyFieldWithIdHasBeenFilled:kFormVehicleOwner value:kVehicleOwner];
  [self verifyFieldWithIdHasBeenFilled:kFormVehicleMake value:kVehicleMake];
  [self verifyFieldWithIdHasBeenFilled:kFormVehicleModel value:kVehicleModel];
  [self verifyFieldWithIdHasBeenFilled:kFormVehicleYear value:kVehicleYear];
  [self verifyFieldWithIdHasBeenFilled:kFormVehicleLicensePlate
                                 value:kVehicleLicensePlate];
  [self verifyFieldWithIdHasBeenFilled:kFormVehiclePlateState
                                 value:kVehiclePlateState];
  [self verifyFieldWithIdHasBeenFilled:kFormVehicleVIN value:kVehicleVIN];

  // Tap the vehicle make field to see the undo option.
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId(kFormVehicleMake)];

  // Define the matcher for the undo autofill.
  NSString* undoLabel = l10n_util::GetNSStringF(
      IDS_IOS_AUTOFILL_ACCNAME_SUGGESTION,
      l10n_util::GetStringUTF16(IDS_AUTOFILL_UNDO_MENU_ITEM), u"");
  id<GREYMatcher> undoChipMatcher = grey_accessibilityLabel(undoLabel);

  // Wait for the chip to appear.
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:undoChipMatcher];

  // Tap on the undo autofill chip.
  [[EarlGrey selectElementWithMatcher:undoChipMatcher]
      performAction:grey_tap()];

  // Verify that all the fields are empty.
  [self verifyFieldWithIdHasBeenFilled:kFormVehicleOwner value:@""];
  [self verifyFieldWithIdHasBeenFilled:kFormVehicleMake value:@""];
  [self verifyFieldWithIdHasBeenFilled:kFormVehicleModel value:@""];
  [self verifyFieldWithIdHasBeenFilled:kFormVehicleYear value:@""];
  [self verifyFieldWithIdHasBeenFilled:kFormVehicleLicensePlate value:@""];
  [self verifyFieldWithIdHasBeenFilled:kFormVehiclePlateState value:@""];
  [self verifyFieldWithIdHasBeenFilled:kFormVehicleVIN value:@""];
}

// Tests that password suggestions shown on the Keyboard Accessory get their
// subtext overridden to "Password" when Conditional Passkey Login is enabled.
- (void)testPasswordSuggestionsSubtext_ConditionalPasskeyLoginEnabled {
  // Disable the credential bottom sheet.
  [CredentialSuggestionBottomSheetAppInterface disableBottomSheet];

  [ReauthenticationAppInterface mockReauthenticationModuleExpectedResult:
                                    ReauthenticationResult::kSuccess];

  NSString* username = kExampleUsername;
  NSString* password = kExamplePassword;
  [PasswordManagerAppInterface
      storeCredentialWithUsername:username
                         password:password
                              URL:net::NSURLWithGURL([self loginPageURL])];
  [self loadLoginPage];
  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId(kFormPassword)];

  // The suggestion chip's accessibility label should mention "user, Password"
  // instead of "user, localhost" (or signon realm).
  NSString* passwordSubtext = l10n_util::GetNSString(IDS_IOS_PASSWORD_SUBTEXT);
  NSString* expectedAccessibilityLabel =
      [NSString stringWithFormat:@"%@, %@", username, passwordSubtext];
  id<GREYMatcher> userChip = grey_allOf(
      grey_accessibilityLabel(expectedAccessibilityLabel),
      grey_ancestor(
          grey_accessibilityID(kFormInputAccessoryViewAccessibilityID)),
      nil);

  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:userChip];

  [[EarlGrey selectElementWithMatcher:userChip] performAction:grey_tap()];

  [self verifyFieldsHaveBeenFilledWithUsername:username password:password];
}

// Tests navigation buttons are available for a `contenteditable` element.
- (void)testDefaultInputViewEnabled {
  if ([ChromeEarlGrey isIPadIdiom]) {
    EARL_GREY_TEST_SKIPPED(
        @"Skipped for iPad since this feature is iPhone only.");
  }
  [self loadContentEditablePage];

  [[EarlGrey selectElementWithMatcher:chrome_test_util::WebViewMatcher()]
      performAction:chrome_test_util::TapWebElementWithId("editor")];
  id<GREYMatcher> previousButton = grey_allOf(
      grey_accessibilityLabel(
          l10n_util::GetNSString(IDS_IOS_AUTOFILL_ACCNAME_PREVIOUS_FIELD)),
      grey_ancestor(
          grey_accessibilityID(kFormInputAccessoryViewAccessibilityID)),
      nil);
  id<GREYMatcher> nextButton = grey_allOf(
      grey_accessibilityLabel(
          l10n_util::GetNSString(IDS_IOS_AUTOFILL_ACCNAME_NEXT_FIELD)),
      grey_ancestor(
          grey_accessibilityID(kFormInputAccessoryViewAccessibilityID)),
      nil);
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:previousButton];
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:nextButton];
}

@end
