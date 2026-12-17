// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/form_input_accessory/ui/form_input_accessory_view_controller.h"

#import <UIKit/UIKit.h>

#import "base/apple/foundation_util.h"
#import "base/location.h"
#import "base/strings/string_number_conversions.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/metrics/user_action_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/scoped_mock_clock_override.h"
#import "base/time/time.h"
#import "components/autofill/core/browser/suggestions/suggestion_type.h"
#import "components/autofill/core/common/autofill_features.h"
#import "components/autofill/ios/browser/form_suggestion.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/autofill/branding/ui/branding_view_controller.h"
#import "ios/chrome/browser/autofill/form_input_accessory/public/autofill_suggestion_context_menu_handler.h"
#import "ios/chrome/browser/autofill/form_input_accessory/ui/form_input_accessory_mutator.h"
#import "ios/chrome/browser/autofill/form_input_accessory/ui/form_input_accessory_view_controller+testing.h"
#import "ios/chrome/browser/autofill/form_input_accessory/ui/form_input_accessory_view_controller_delegate.h"
#import "ios/chrome/browser/autofill/form_input_accessory/ui/form_suggestion_label.h"
#import "ios/chrome/browser/autofill/form_input_accessory/ui/form_suggestion_view.h"
#import "ios/chrome/browser/autofill/model/features.h"
#import "ios/chrome/browser/autofill/model/form_suggestion_client.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/public/toolbar_utils.h"
#import "ios/chrome/browser/toolbar/ui/toolbar_constants.h"
#import "ios/chrome/common/ui/elements/form_input_accessory_view.h"
#import "ios/chrome/common/ui/elements/form_input_accessory_view_text_data.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"

using autofill::SuggestionType;

namespace {

// Test constants.
NSString* const kPasskeyLabel = @"Passkey";
NSString* const kDefaultRPId = @"google.com";

NSString* const kUsernameBob1 = @"bob1";
NSString* const kUsernameBob2 = @"bob2";
NSString* const kUsernameBob = @"bob";
NSString* const kUsernameAlice = @"alice";

NSString* const kDisplayNameBob = @"Bob";
NSString* const kDisplayNameBobSmith = @"Bob Smith";
NSString* const kDisplayNameAliceJones = @"Alice Jones";

NSString* const kDescriptionBob1 = @"Passkey • bob1";
NSString* const kDescriptionBob2 = @"Passkey • bob2";

NSString* const kDescriptionBob1WithRPId = @"Passkey • bob1 • google.com";
NSString* const kDescriptionBob2WithRPId = @"Passkey • bob2 • google.com";

NSString* const kDelegateKey = @"formInputAccessoryViewControllerDelegate";

// Returns whether the filling product exists on iOS.
bool IsAvailableOnIos(autofill::FillingProduct filling_product) {
  switch (filling_product) {
    case autofill::FillingProduct::kAddress:
    case autofill::FillingProduct::kCreditCard:
    case autofill::FillingProduct::kIban:
    case autofill::FillingProduct::kPassword:
    case autofill::FillingProduct::kAutocomplete:
    case autofill::FillingProduct::kAutofillAi:
    // Note: There shouldn't be any suggestion of these 3 types below on iOS,
    // but they technically exist on iOS.
    case autofill::FillingProduct::kDataList:
    case autofill::FillingProduct::kPasskey:
    case autofill::FillingProduct::kNone:
      return true;
    case autofill::FillingProduct::kCompose:
    case autofill::FillingProduct::kMerchantPromoCode:
    case autofill::FillingProduct::kLoyaltyCard:
    case autofill::FillingProduct::kIdentityCredential:
    case autofill::FillingProduct::kOneTimePassword:
      return false;
  }
}

// Returns a simple form suggestion that only consists of a `value` and a
// `type`.
FormSuggestion* SimpleFormSuggestion(std::u16string value,
                                     autofill::SuggestionType type) {
  return [FormSuggestion suggestionWithValue:base::SysUTF16ToNSString(value)
                          displayDescription:@""
                                        icon:nil
                                        type:type
                                     payload:autofill::Suggestion::Payload()
                              requiresReauth:NO];
}

// Returns an array of `count` simple form suggestions.
NSArray<FormSuggestion*>* SimpleFormSuggestions(int count) {
  NSMutableArray<FormSuggestion*>* suggestions = [NSMutableArray array];
  for (int i = 0; i < count; i++) {
    [suggestions addObject:SimpleFormSuggestion(
                               base::NumberToString16(i),
                               autofill::SuggestionType::kAutocompleteEntry)];
  }
  return suggestions;
}

// Returns a passkey form suggestion.
FormSuggestion* PasskeyFormSuggestion(NSString* username,
                                      NSString* displayName,
                                      NSString* rpId) {
  NSString* value = displayName.length ? displayName : username;
  NSString* displayDescription = kPasskeyLabel;
  if (displayName.length && ![displayName isEqualToString:username]) {
    displayDescription =
        [NSString stringWithFormat:@"%@ • %@", kPasskeyLabel, username];
  }
  return [FormSuggestion
              suggestionWithValue:value
                       minorValue:rpId
               displayDescription:displayDescription
                             icon:nil
                             type:autofill::SuggestionType::kWebauthnCredential
                          payload:autofill::Suggestion::Payload()
      fieldByFieldFillingTypeUsed:autofill::FieldType::EMPTY_TYPE
                   requiresReauth:YES
       acceptanceA11yAnnouncement:nil];
}

// Returns the height constraint constant of `_omniboxTypingShield` inside
// `accessory_view`.
CGFloat OmniboxTypingShieldHeightConstant(UIView* accessory_view) {
  UIView* shield = chrome_test_util::FindViewById(
      accessory_view,
      kFormInputAccessoryViewOmniboxTypingShieldAccessibilityID);
  if (!shield) {
    ADD_FAILURE() << "Missing omnibox typing shield subview.";
    return -1.0;
  }
  for (NSLayoutConstraint* constraint in shield.constraints) {
    if (constraint.firstItem == shield &&
        constraint.firstAttribute == NSLayoutAttributeHeight &&
        constraint.secondItem == nil) {
      return constraint.constant;
    }
  }
  ADD_FAILURE() << "Missing height constraint on omnibox typing shield.";
  return -1.0;
}

// Updates `controller`'s size-class traits and omnibox position, then returns
// the resulting omnibox typing shield height constraint constant.
CGFloat TypingShieldHeightForTraits(
    FormInputAccessoryViewController* controller,
    UIUserInterfaceSizeClass horizontal,
    UIUserInterfaceSizeClass vertical,
    BOOL is_bottom_omnibox,
    UIContentSizeCategory content_size_category = UIContentSizeCategoryLarge) {
  controller.traitOverrides.preferredContentSizeCategory =
      content_size_category;
  controller.traitOverrides.horizontalSizeClass = horizontal;
  controller.traitOverrides.verticalSizeClass = vertical;
  [controller newOmniboxPositionIsBottom:is_bottom_omnibox];
  return OmniboxTypingShieldHeightConstant(controller.view);
}

// Creates a `FormInputAccessoryViewController` attached to
// `navigation_delegate` so `FormInputAccessoryView` initializes its full view
// hierarchy (including the omnibox typing shield).
FormInputAccessoryViewController* CreateControllerWithNavigationDelegate(
    id<FormInputAccessoryViewDelegate> navigation_delegate) {
  FormInputAccessoryViewController* controller =
      [[FormInputAccessoryViewController alloc]
          initWithFormInputAccessoryViewControllerDelegate:nil];
  controller.brandingViewController = [[BrandingViewController alloc] init];
  controller.navigationDelegate = navigation_delegate;
  [controller loadView];
  return controller;
}

// Creates a mock `FormInputAccessoryViewDelegate` that returns stubbed text
// data.
id<FormInputAccessoryViewDelegate> CreateNavigationDelegateMock() {
  id<FormInputAccessoryViewDelegate> delegate_mock =
      OCMProtocolMock(@protocol(FormInputAccessoryViewDelegate));
  FormInputAccessoryViewTextData* text_data_mock =
      OCMClassMock([FormInputAccessoryViewTextData class]);
  OCMStub([delegate_mock textDataforFormInputAccessoryView:[OCMArg any]])
      .andReturn(text_data_mock);
  return delegate_mock;
}

}  // namespace

class FormInputAccessoryViewControllerTest : public PlatformTest {
 public:
  FormInputAccessoryViewControllerTest() {
    view_controller_ = [[FormInputAccessoryViewController alloc]
        initWithFormInputAccessoryViewControllerDelegate:nil];
    view_controller_.brandingViewController =
        [[BrandingViewController alloc] init];
    [view_controller_ loadView];
  }

 protected:
  // Returns the unique `FormSuggestionView` subview inside
  // `view_controller_.view` and expects it to be non-nil (reporting failures
  // at `location`).
  FormSuggestionView* GetFormSuggestionView(
      const base::Location& location = FROM_HERE) {
    FormSuggestionView* suggestion_view =
        chrome_test_util::FindViewByClass<FormSuggestionView>(
            view_controller_.view, /*expect_uniqueness=*/true, location);
    EXPECT_NE(suggestion_view, nil) << location.ToString();
    return suggestion_view;
  }

  FormInputAccessoryViewController* view_controller_;
};

// Tests FormInputAccessoryViewController can press the manual fill button with
// any filling product that's available on iOS when that button is accessible.
TEST_F(FormInputAccessoryViewControllerTest, ManualFillButtonPress) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{autofill::features::kAutofillAiWithDataSchema},
      /*disabled_features=*/{});

  FormInputAccessoryView* accessory_view =
      base::apple::ObjCCastStrict<FormInputAccessoryView>(
          view_controller_.view);

  NSArray<FormSuggestion*>* suggestions = @[ SimpleFormSuggestion(
      u"value", autofill::SuggestionType::kAutocompleteEntry) ];

  for (autofill::FillingProduct filling_product :
       autofill::FillingProductSet::all()) {
    if (IsAvailableOnIos(filling_product)) {
      view_controller_.mainFillingProduct = filling_product;
      [view_controller_ showAccessorySuggestions:suggestions];
      if (accessory_view.currentGroup ==
          FormInputAccessoryViewSubitemGroup::kExpandButton) {
        [view_controller_ manualFillButtonPressed:nil];
      }
    }
  }
}

// Tests that the manual fill button is hidden when the main filling product is
// set to a product that maps to ManualFillDataType::kOther.
TEST_F(FormInputAccessoryViewControllerTest, ManualFillButtonHiddenForOther) {
  id delegate_mock = OCMProtocolMock(@protocol(FormInputAccessoryViewDelegate));
  id text_data_mock = OCMClassMock([FormInputAccessoryViewTextData class]);
  OCMStub([delegate_mock textDataforFormInputAccessoryView:[OCMArg any]])
      .andReturn(text_data_mock);

  FormInputAccessoryViewController* controller =
      [[FormInputAccessoryViewController alloc]
          initWithFormInputAccessoryViewControllerDelegate:nil];
  controller.brandingViewController = [[BrandingViewController alloc] init];
  controller.navigationDelegate = delegate_mock;
  [controller loadView];

  FormInputAccessoryView* accessory_view =
      base::apple::ObjCCastStrict<FormInputAccessoryView>(controller.view);

  NSArray<FormSuggestion*>* suggestions = @[ SimpleFormSuggestion(
      u"value", autofill::SuggestionType::kAutocompleteEntry) ];

  controller.mainFillingProduct = autofill::FillingProduct::kAutocomplete;
  [controller showAccessorySuggestions:suggestions];

  EXPECT_NE(accessory_view.manualFillButton, nil);
  EXPECT_TRUE(accessory_view.manualFillButton.hidden);
}

// Tests that the number of suggestions to show is capped at
// kKeyboardAccessorySuggestionsLimit.
TEST_F(FormInputAccessoryViewControllerTest,
       ShowAccessorySuggestions_CappedAtLimit) {
  id mock_view_controller = OCMPartialMock(view_controller_);

  NSArray<FormSuggestion*>* manySuggestions =
      SimpleFormSuggestions(kKeyboardAccessorySuggestionsLimit + 1);

  OCMExpect([mock_view_controller
      updateFormSuggestionView:[OCMArg checkWithBlock:^BOOL(
                                           NSArray* suggestions) {
        return suggestions.count == kKeyboardAccessorySuggestionsLimit;
      }]]);

  [mock_view_controller showAccessorySuggestions:manySuggestions];

  EXPECT_OCMOCK_VERIFY(mock_view_controller);
}

// Tests that empty suggestions with no value, no display description, and no
// icon are filtered out.
TEST_F(FormInputAccessoryViewControllerTest,
       ShowAccessorySuggestions_FiltersEmptySuggestions) {
  id mock_view_controller = OCMPartialMock(view_controller_);

  FormSuggestion* emptySuggestion = [FormSuggestion
      suggestionWithValue:@""
       displayDescription:@""
                     icon:nil
                     type:autofill::SuggestionType::kSaveAndFillCreditCardEntry
                  payload:autofill::Suggestion::Payload()
           requiresReauth:NO];

  FormSuggestion* validSuggestion = SimpleFormSuggestion(
      u"Valid", autofill::SuggestionType::kAutocompleteEntry);

  OCMExpect([mock_view_controller
      updateFormSuggestionView:[OCMArg checkWithBlock:^BOOL(
                                           NSArray* suggestions) {
        return suggestions.count == 1 &&
               [suggestions containsObject:validSuggestion];
      }]]);

  [mock_view_controller
      showAccessorySuggestions:@[ emptySuggestion, validSuggestion ]];

  EXPECT_OCMOCK_VERIFY(mock_view_controller);
}

// Tests that suggestions with an empty value but a non-empty display
// description are not filtered out.
TEST_F(FormInputAccessoryViewControllerTest,
       ShowAccessorySuggestions_KeepsSuggestionsWithDisplayDescription) {
  id mock_view_controller = OCMPartialMock(view_controller_);

  FormSuggestion* suggestionWithDescription = [FormSuggestion
      suggestionWithValue:@""
       displayDescription:@"Description"
                     icon:nil
                     type:autofill::SuggestionType::kAddressEntry
                  payload:autofill::Suggestion::Payload()
           requiresReauth:NO];

  OCMExpect([mock_view_controller
      updateFormSuggestionView:[OCMArg checkWithBlock:^BOOL(
                                           NSArray* suggestions) {
        return suggestions.count == 1 &&
               [suggestions containsObject:suggestionWithDescription];
      }]]);

  [mock_view_controller
      showAccessorySuggestions:@[ suggestionWithDescription ]];

  EXPECT_OCMOCK_VERIFY(mock_view_controller);
}

// Tests that special suggestions (Ambient) are preserved when suggestions
// exceed the limit.
TEST_F(FormInputAccessoryViewControllerTest,
       ShowAccessorySuggestions_SpecialSuggestionsPreservedWhenTruncated) {
  id mock_view_controller = OCMPartialMock(view_controller_);

  NSMutableArray<FormSuggestion*>* suggestions =
      [SimpleFormSuggestions(kKeyboardAccessorySuggestionsLimit + 5)
          mutableCopy];

  FormSuggestion* ambientSuggestion = SimpleFormSuggestion(
      u"Ambient", autofill::SuggestionType::kFetchingAmbientData);

  [suggestions addObject:ambientSuggestion];

  OCMExpect([mock_view_controller
      updateFormSuggestionView:[OCMArg checkWithBlock:^BOOL(
                                           NSArray* resultSuggestions) {
        return resultSuggestions.count ==
                   kKeyboardAccessorySuggestionsLimit + 1 &&
               [resultSuggestions containsObject:ambientSuggestion];
      }]]);

  [mock_view_controller showAccessorySuggestions:suggestions];

  EXPECT_OCMOCK_VERIFY(mock_view_controller);
}

// Tests that updateFormSuggestionView takes less than a threshold with the
// amount of suggestions we intend to support. Updating suggestions should be
// done within this threshold to maintain smooth UI animations.
TEST_F(FormInputAccessoryViewControllerTest,
       UpdateFormSuggestionViewPerformance) {
  // 20ms is 1/60 of a second rounding up to the nearest tenth of a second.
  // 5ms is added to account for slower testing computers.
  base::TimeDelta threshold = base::Milliseconds(25);

  NSArray<FormSuggestion*>* suggestions =
      SimpleFormSuggestions(kKeyboardAccessorySuggestionsLimit);

  base::TimeTicks start = base::TimeTicks::Now();
  [view_controller_ updateFormSuggestionView:suggestions];
  base::TimeDelta duration = base::TimeTicks::Now() - start;

  EXPECT_LT(duration, threshold);
}

// Tests that duplicate passkey suggestions have their username appended to
// their display descriptions.
TEST_F(FormInputAccessoryViewControllerTest,
       PasskeySuggestionDisplayDescriptionDuplicateHandling) {
  FormSuggestion* suggestion1 =
      PasskeyFormSuggestion(kUsernameBob1, kDisplayNameBob, kDefaultRPId);
  FormSuggestion* suggestion2 =
      PasskeyFormSuggestion(kUsernameBob2, kDisplayNameBob, kDefaultRPId);

  id delegate_mock =
      OCMProtocolMock(@protocol(FormInputAccessoryViewControllerDelegate));
  [view_controller_ setValue:delegate_mock forKey:kDelegateKey];

  OCMStub([delegate_mock formInputAccessoryViewController:view_controller_
                                    usernameForSuggestion:suggestion1])
      .andReturn(kUsernameBob1);
  OCMStub([delegate_mock formInputAccessoryViewController:view_controller_
                                    usernameForSuggestion:suggestion2])
      .andReturn(kUsernameBob2);

  NSArray<FormSuggestion*>* suggestions = @[ suggestion1, suggestion2 ];
  [view_controller_ showAccessorySuggestions:suggestions];

  FormSuggestionView* suggestion_view = GetFormSuggestionView();

  NSString* desc1 = [(id<FormSuggestionLabelDelegate>)suggestion_view
      displayDescriptionForSuggestion:suggestion1];
  NSString* desc2 = [(id<FormSuggestionLabelDelegate>)suggestion_view
      displayDescriptionForSuggestion:suggestion2];

  EXPECT_NSEQ(desc1, kDescriptionBob1);
  EXPECT_NSEQ(desc2, kDescriptionBob2);
}

// Tests that duplicate passkey suggestions with RP ID shown append both their
// username and RP ID to their display descriptions.
TEST_F(FormInputAccessoryViewControllerTest,
       PasskeySuggestionDisplayDescriptionDuplicateHandlingAndRPId) {
  FormSuggestion* suggestion1 =
      PasskeyFormSuggestion(kUsernameBob1, kDisplayNameBob, kDefaultRPId);
  FormSuggestion* suggestion2 =
      PasskeyFormSuggestion(kUsernameBob2, kDisplayNameBob, kDefaultRPId);

  id delegate_mock =
      OCMProtocolMock(@protocol(FormInputAccessoryViewControllerDelegate));
  [view_controller_ setValue:delegate_mock forKey:kDelegateKey];

  OCMStub([delegate_mock formInputAccessoryViewController:view_controller_
                                    usernameForSuggestion:suggestion1])
      .andReturn(kUsernameBob1);
  OCMStub([delegate_mock formInputAccessoryViewController:view_controller_
                                    usernameForSuggestion:suggestion2])
      .andReturn(kUsernameBob2);
  OCMStub([delegate_mock formInputAccessoryViewController:view_controller_
                                           shouldShowRPId:kDefaultRPId])
      .andReturn(YES);

  NSArray<FormSuggestion*>* suggestions = @[ suggestion1, suggestion2 ];
  [view_controller_ showAccessorySuggestions:suggestions];

  FormSuggestionView* suggestion_view = GetFormSuggestionView();

  NSString* desc1 = [(id<FormSuggestionLabelDelegate>)suggestion_view
      displayDescriptionForSuggestion:suggestion1];
  NSString* desc2 = [(id<FormSuggestionLabelDelegate>)suggestion_view
      displayDescriptionForSuggestion:suggestion2];

  EXPECT_NSEQ(desc1, kDescriptionBob1WithRPId);
  EXPECT_NSEQ(desc2, kDescriptionBob2WithRPId);
}

// Tests that duplicate passkey suggestions with no display name append their
// usernames to distinguish themselves.
TEST_F(FormInputAccessoryViewControllerTest,
       PasskeySuggestionDisplayDescriptionDuplicateHandling_NoDisplayName) {
  FormSuggestion* suggestion1 =
      PasskeyFormSuggestion(kUsernameBob1, @"", kDefaultRPId);
  FormSuggestion* suggestion2 =
      PasskeyFormSuggestion(kUsernameBob2, @"", kDefaultRPId);

  id delegate_mock =
      OCMProtocolMock(@protocol(FormInputAccessoryViewControllerDelegate));
  [view_controller_ setValue:delegate_mock forKey:kDelegateKey];

  OCMStub([delegate_mock formInputAccessoryViewController:view_controller_
                                    usernameForSuggestion:suggestion1])
      .andReturn(kUsernameBob1);
  OCMStub([delegate_mock formInputAccessoryViewController:view_controller_
                                    usernameForSuggestion:suggestion2])
      .andReturn(kUsernameBob2);

  NSArray<FormSuggestion*>* suggestions = @[ suggestion1, suggestion2 ];
  [view_controller_ showAccessorySuggestions:suggestions];

  FormSuggestionView* suggestion_view = GetFormSuggestionView();

  NSString* desc1 = [(id<FormSuggestionLabelDelegate>)suggestion_view
      displayDescriptionForSuggestion:suggestion1];
  NSString* desc2 = [(id<FormSuggestionLabelDelegate>)suggestion_view
      displayDescriptionForSuggestion:suggestion2];

  EXPECT_NSEQ(desc1, kPasskeyLabel);
  EXPECT_NSEQ(desc2, kPasskeyLabel);
}

// Tests that non-duplicate passkey suggestions (suggestions with different
// values but the same default description "Passkey") do not have their
// usernames appended.
TEST_F(FormInputAccessoryViewControllerTest,
       PasskeySuggestionDisplayDescriptionNoDuplicates) {
  FormSuggestion* suggestion1 =
      PasskeyFormSuggestion(kUsernameBob, kDisplayNameBobSmith, kDefaultRPId);
  FormSuggestion* suggestion2 = PasskeyFormSuggestion(
      kUsernameAlice, kDisplayNameAliceJones, kDefaultRPId);

  id delegate_mock =
      OCMProtocolMock(@protocol(FormInputAccessoryViewControllerDelegate));
  [view_controller_ setValue:delegate_mock forKey:kDelegateKey];

  OCMStub([delegate_mock formInputAccessoryViewController:view_controller_
                                    usernameForSuggestion:suggestion1])
      .andReturn(kUsernameBob);
  OCMStub([delegate_mock formInputAccessoryViewController:view_controller_
                                    usernameForSuggestion:suggestion2])
      .andReturn(kUsernameAlice);

  NSArray<FormSuggestion*>* suggestions = @[ suggestion1, suggestion2 ];
  [view_controller_ showAccessorySuggestions:suggestions];

  FormSuggestionView* suggestion_view = GetFormSuggestionView();

  NSString* desc1 = [(id<FormSuggestionLabelDelegate>)suggestion_view
      displayDescriptionForSuggestion:suggestion1];
  NSString* desc2 = [(id<FormSuggestionLabelDelegate>)suggestion_view
      displayDescriptionForSuggestion:suggestion2];

  // Since they have different values, they are not duplicates, so they keep
  // their default description "Passkey".
  EXPECT_NSEQ(desc1, kPasskeyLabel);
  EXPECT_NSEQ(desc2, kPasskeyLabel);
}

// Tests that FormInputAccessoryViewController forwards
// hasSourcesForSuggestion: to the context menu handler.
TEST_F(FormInputAccessoryViewControllerTest, HasSourcesForSuggestion) {
  id context_menu_handler =
      OCMProtocolMock(@protocol(AutofillSuggestionContextMenuHandler));
  view_controller_.contextMenuHandler = context_menu_handler;

  FormSuggestion* suggestion = SimpleFormSuggestion(
      u"Test Suggestion", autofill::SuggestionType::kFillAutofillAi);

  OCMStub([context_menu_handler hasSourcesForSuggestion:suggestion])
      .andReturn(YES);

  EXPECT_TRUE([(id<FormSuggestionViewDelegate>)view_controller_
      hasSourcesForSuggestion:suggestion]);
}

// Tests that FormInputAccessoryViewController forwards
// openSourcesForSuggestion: to the context menu handler.
TEST_F(FormInputAccessoryViewControllerTest, OpenSourcesForSuggestion) {
  id context_menu_handler =
      OCMProtocolMock(@protocol(AutofillSuggestionContextMenuHandler));
  view_controller_.contextMenuHandler = context_menu_handler;

  FormSuggestion* suggestion = SimpleFormSuggestion(
      u"Test Suggestion", autofill::SuggestionType::kFillAutofillAi);

  OCMExpect([context_menu_handler openSourcesForSuggestion:suggestion]);

  [(id<FormSuggestionViewDelegate>)view_controller_
      openSourcesForSuggestion:suggestion];

  EXPECT_OCMOCK_VERIFY(context_menu_handler);
}

// Tests that FormInputAccessoryViewController forwards
// canSuppressPersonalContextSuggestion: to the context menu handler.
TEST_F(FormInputAccessoryViewControllerTest,
       CanSuppressPersonalContextSuggestion) {
  id context_menu_handler =
      OCMProtocolMock(@protocol(AutofillSuggestionContextMenuHandler));
  view_controller_.contextMenuHandler = context_menu_handler;

  FormSuggestion* suggestion = SimpleFormSuggestion(
      u"Test Suggestion", autofill::SuggestionType::kFillAutofillAi);

  OCMStub(
      [context_menu_handler canSuppressPersonalContextSuggestion:suggestion])
      .andReturn(YES);

  EXPECT_TRUE([(id<FormSuggestionViewDelegate>)view_controller_
      canSuppressPersonalContextSuggestion:suggestion]);
}

// Tests that FormInputAccessoryViewController forwards
// suppressPersonalContextSuggestion: to the context menu handler.
TEST_F(FormInputAccessoryViewControllerTest,
       SuppressPersonalContextSuggestion) {
  id context_menu_handler =
      OCMProtocolMock(@protocol(AutofillSuggestionContextMenuHandler));
  view_controller_.contextMenuHandler = context_menu_handler;

  FormSuggestion* suggestion = SimpleFormSuggestion(
      u"Test Suggestion", autofill::SuggestionType::kFillAutofillAi);

  OCMExpect(
      [context_menu_handler suppressPersonalContextSuggestion:suggestion]);

  [(id<FormSuggestionViewDelegate>)view_controller_
      suppressPersonalContextSuggestion:suggestion];

  EXPECT_OCMOCK_VERIFY(context_menu_handler);
}

// Tests that `FormInputAccessoryViewController` forwards
// `openSettingsForSuggestion:` to the context menu handler.
TEST_F(FormInputAccessoryViewControllerTest, OpenSettingsForSuggestion) {
  id context_menu_handler =
      OCMProtocolMock(@protocol(AutofillSuggestionContextMenuHandler));
  view_controller_.contextMenuHandler = context_menu_handler;

  FormSuggestion* suggestion = SimpleFormSuggestion(
      u"Test Suggestion", autofill::SuggestionType::kFillAutofillAi);

  OCMExpect([context_menu_handler openSettingsForSuggestion:suggestion]);

  [(id<FormSuggestionViewDelegate>)view_controller_
      openSettingsForSuggestion:suggestion];

  EXPECT_OCMOCK_VERIFY(context_menu_handler);
}

// Tests that `FormInputAccessoryViewController` forwards
// `isPersonalContextSuggestion:` to the context menu handler.
TEST_F(FormInputAccessoryViewControllerTest, IsPersonalContextSuggestion) {
  id context_menu_handler =
      OCMProtocolMock(@protocol(AutofillSuggestionContextMenuHandler));
  view_controller_.contextMenuHandler = context_menu_handler;

  FormSuggestion* suggestion = SimpleFormSuggestion(
      u"Test Suggestion", autofill::SuggestionType::kFillAutofillAi);

  OCMStub([context_menu_handler isPersonalContextSuggestion:suggestion])
      .andReturn(YES);

  EXPECT_TRUE([(id<FormSuggestionViewDelegate>)view_controller_
      isPersonalContextSuggestion:suggestion]);
}

// Tests that showing a personal context Autofill AI suggestion populates the
// suggestion label's accessibility label with "Suggested by Gemini".
TEST_F(FormInputAccessoryViewControllerTest,
       PersonalContextSuggestionAccessibilityLabel) {
  id context_menu_handler =
      OCMProtocolMock(@protocol(AutofillSuggestionContextMenuHandler));
  view_controller_.contextMenuHandler = context_menu_handler;

  FormSuggestion* suggestion = [FormSuggestion
      suggestionWithValue:@"BMW"
       displayDescription:@"Vehicle · Series 2"
                     icon:nil
                     type:autofill::SuggestionType::kFillAutofillAi
                  payload:autofill::Suggestion::Payload()
           requiresReauth:NO];

  OCMStub([context_menu_handler isPersonalContextSuggestion:suggestion])
      .andReturn(YES);

  [view_controller_ showAccessorySuggestions:@[ suggestion ]];

  FormSuggestionLabel* label =
      chrome_test_util::FindViewByClass<FormSuggestionLabel>(
          view_controller_.view);
  ASSERT_NE(label, nil);

  std::u16string base_label = l10n_util::GetStringFUTF16(
      IDS_IOS_AUTOFILL_ACCNAME_SUGGESTION, u"BMW", u"Vehicle · Series 2");
  NSString* expected_label = l10n_util::GetNSStringF(
      IDS_IOS_AUTOFILL_ACCNAME_SUGGESTION, base_label,
      l10n_util::GetStringUTF16(IDS_AUTOFILL_AI_SUGGESTED_BY_GEMINI));
  EXPECT_NSEQ(expected_label, label.accessibilityLabel);
}

// Tests that `formSuggestionContainerView`'s layer mask frame matches its
// bounds after layout changes.
TEST_F(FormInputAccessoryViewControllerTest,
       SuggestionContainerMaskFrameMatchesBoundsAfterLayout) {
  NSArray<FormSuggestion*>* suggestions = @[ SimpleFormSuggestion(
      u"value", autofill::SuggestionType::kAutocompleteEntry) ];
  [view_controller_ showAccessorySuggestions:suggestions];

  FormSuggestionView* suggestion_view = GetFormSuggestionView();
  UIStackView* container_view =
      base::apple::ObjCCastStrict<UIStackView>(suggestion_view.superview);
  ASSERT_NE(container_view, nil);
  ASSERT_NE(container_view.layer.mask, nil);

  container_view.frame = CGRectMake(0, 0, 200, 44);
  container_view.layer.mask.frame = CGRectZero;
  [container_view setNeedsLayout];
  [container_view layoutIfNeeded];
  EXPECT_TRUE(CGRectEqualToRect(container_view.layer.mask.frame,
                                container_view.bounds));

  container_view.frame = CGRectMake(0, 0, 350, 44);
  container_view.layer.mask.frame = CGRectZero;
  [container_view setNeedsLayout];
  [container_view layoutIfNeeded];
  EXPECT_TRUE(CGRectEqualToRect(container_view.layer.mask.frame,
                                container_view.bounds));
}

// Tests that the duration `SuggestionType::kFetchingAmbientData` stays on the
// keyboard accessory bar is recorded once a subsequent batch of suggestions
// without it is shown or when the view disappears.
TEST_F(FormInputAccessoryViewControllerTest,
       RecordsFetchingAmbientDataShownToRemovedDuration) {
  constexpr base::TimeDelta kFetchingAmbientDataStepDuration = base::Seconds(2);
  base::ScopedMockClockOverride mock_clock;
  base::HistogramTester histogram_tester;

  FormSuggestion* fetching_suggestion = SimpleFormSuggestion(
      l10n_util::GetStringUTF16(IDS_AUTOFILL_AI_FETCHING_AMBIENT_DATA),
      SuggestionType::kFetchingAmbientData);
  FormSuggestion* standard_suggestion =
      SimpleFormSuggestion(u"John Doe", SuggestionType::kAddressEntry);

  // Showing `kFetchingAmbientData` starts the timer without emitting a sample.
  [view_controller_ showAccessorySuggestions:@[ fetching_suggestion ]];
  histogram_tester.ExpectTotalCount(kFetchingAmbientDataShownToRemovedHistogram,
                                    0);

  // Refreshing suggestions while `kFetchingAmbientData` is still present keeps
  // the original start timestamp and does not emit a sample yet.
  mock_clock.Advance(kFetchingAmbientDataStepDuration);
  [view_controller_
      showAccessorySuggestions:@[ standard_suggestion, fetching_suggestion ]];
  histogram_tester.ExpectTotalCount(kFetchingAmbientDataShownToRemovedHistogram,
                                    0);

  // Showing the next batch of suggestions without `kFetchingAmbientData` emits
  // the total elapsed duration.
  mock_clock.Advance(kFetchingAmbientDataStepDuration);
  [view_controller_ showAccessorySuggestions:@[ standard_suggestion ]];
  histogram_tester.ExpectUniqueTimeSample(
      kFetchingAmbientDataShownToRemovedHistogram,
      2 * kFetchingAmbientDataStepDuration, 1);

  // Subsequent updates without `kFetchingAmbientData` do not emit again.
  mock_clock.Advance(kFetchingAmbientDataStepDuration);
  [view_controller_ showAccessorySuggestions:@[]];
  histogram_tester.ExpectTotalCount(kFetchingAmbientDataShownToRemovedHistogram,
                                    1);

  // If the keyboard accessory view disappears while `kFetchingAmbientData` is
  // shown, the duration until disappearance is recorded and the timer resets.
  [view_controller_ showAccessorySuggestions:@[ fetching_suggestion ]];
  mock_clock.Advance(kFetchingAmbientDataStepDuration);
  [view_controller_ viewDidDisappear:NO];
  histogram_tester.ExpectTimeBucketCount(
      kFetchingAmbientDataShownToRemovedHistogram,
      kFetchingAmbientDataStepDuration, 1);
  histogram_tester.ExpectTotalCount(kFetchingAmbientDataShownToRemovedHistogram,
                                    2);
}

// Tests that the omnibox typing shield includes the keyboard-attached padding
// in portrait and landscape.
TEST_F(FormInputAccessoryViewControllerTest, OmniboxTypingShieldHeight) {
  id<FormInputAccessoryViewDelegate> delegate_mock =
      CreateNavigationDelegateMock();
  FormInputAccessoryViewController* controller =
      CreateControllerWithNavigationDelegate(delegate_mock);

  // Unspecified size classes should not produce a non-zero typing shield.
  EXPECT_EQ(TypingShieldHeightForTraits(controller,
                                        UIUserInterfaceSizeClassUnspecified,
                                        UIUserInterfaceSizeClassUnspecified,
                                        /*is_bottom_omnibox=*/YES),
            0.0);

  // Portrait (Compact x Regular): collapsed height + portrait padding.
  EXPECT_EQ(
      TypingShieldHeightForTraits(controller, UIUserInterfaceSizeClassCompact,
                                  UIUserInterfaceSizeClassRegular,
                                  /*is_bottom_omnibox=*/YES),
      ToolbarCollapsedHeight(UIContentSizeCategoryLarge) +
          kKeyboardAttachedOmniboxBottomPadding);

  // Portrait with larger Dynamic Type scales with `ToolbarCollapsedHeight`.
  EXPECT_EQ(
      TypingShieldHeightForTraits(controller, UIUserInterfaceSizeClassCompact,
                                  UIUserInterfaceSizeClassRegular,
                                  /*is_bottom_omnibox=*/YES,
                                  UIContentSizeCategoryAccessibilityExtraLarge),
      ToolbarCollapsedHeight(UIContentSizeCategoryAccessibilityExtraLarge) +
          kKeyboardAttachedOmniboxBottomPadding);

  // Landscape (Compact x Compact): full landscape height.
  EXPECT_EQ(
      TypingShieldHeightForTraits(controller, UIUserInterfaceSizeClassCompact,
                                  UIUserInterfaceSizeClassCompact,
                                  /*is_bottom_omnibox=*/YES),
      kKeyboardAttachedOmniboxBottomPaddingLandscape);

  // Landscape on larger phones (Regular x Compact): full landscape height.
  EXPECT_EQ(
      TypingShieldHeightForTraits(controller, UIUserInterfaceSizeClassRegular,
                                  UIUserInterfaceSizeClassCompact,
                                  /*is_bottom_omnibox=*/YES),
      kKeyboardAttachedOmniboxBottomPaddingLandscape);

  // Regular x Regular (tablet): no typing shield.
  EXPECT_EQ(
      TypingShieldHeightForTraits(controller, UIUserInterfaceSizeClassRegular,
                                  UIUserInterfaceSizeClassRegular,
                                  /*is_bottom_omnibox=*/YES),
      0.0);

  // Top omnibox in portrait: no typing shield.
  EXPECT_EQ(
      TypingShieldHeightForTraits(controller, UIUserInterfaceSizeClassCompact,
                                  UIUserInterfaceSizeClassRegular,
                                  /*is_bottom_omnibox=*/NO),
      0.0);
}

// Fake `FormSuggestionClient` recording accepted suggestions emitted by
// `FormInputAccessoryViewController`.
@interface FakeFormSuggestionClient : NSObject <FormSuggestionClient>
@property(nonatomic, readonly)
    NSMutableArray<FormSuggestion*>* acceptedSuggestions;
@end

@implementation FakeFormSuggestionClient

#pragma mark - NSObject

- (instancetype)init {
  self = [super init];
  if (self) {
    _acceptedSuggestions = [NSMutableArray array];
  }
  return self;
}

#pragma mark - FormSuggestionClient

- (void)didSelectSuggestion:(FormSuggestion*)suggestion
                    atIndex:(NSInteger)index
                 completion:(ProceduralBlock)completion {
  [_acceptedSuggestions addObject:suggestion];
  if (completion) {
    completion();
  }
}

- (void)didSelectSuggestion:(FormSuggestion*)suggestion
                    atIndex:(NSInteger)index
                     params:(const autofill::FormActivityParams&)params
                 completion:(ProceduralBlock)completion {
  [self didSelectSuggestion:suggestion atIndex:index completion:completion];
}

@end

// Fake `FormInputAccessoryMutator` recording visibility transitions and
// controlling whether suggestion taps are ignored.
@interface FakeFormInputAccessoryMutator : NSObject <FormInputAccessoryMutator>
@property(nonatomic, assign) BOOL shouldIgnoreTap;
@property(nonatomic, assign) BOOL shouldIgnoreCompletedTap;
@property(nonatomic, readonly) NSMutableArray<NSNumber*>* visibilityChanges;
@property(nonatomic, assign) int ignoredCompletedTapCount;
@property(nonatomic, assign) int acceptedCompletedTapCount;
@end

@implementation FakeFormInputAccessoryMutator

#pragma mark - NSObject

- (instancetype)init {
  self = [super init];
  if (self) {
    _visibilityChanges = [NSMutableArray array];
  }
  return self;
}

#pragma mark - FormInputAccessoryMutator

- (void)suggestionsVisibilityDidChange:(BOOL)visible {
  [_visibilityChanges addObject:@(visible)];
}

- (BOOL)shouldIgnoreTapOnSuggestionAtIndex:(NSInteger)index {
  return _shouldIgnoreTap;
}

- (BOOL)shouldIgnoreCompletedTapOnSuggestionAtIndex:(NSInteger)index
                              wasIgnoredAtTouchDown:
                                  (BOOL)wasIgnoredAtTouchDown {
  BOOL ignored =
      wasIgnoredAtTouchDown || _shouldIgnoreTap || _shouldIgnoreCompletedTap;
  if (ignored) {
    ++_ignoredCompletedTapCount;
  } else {
    ++_acceptedCompletedTapCount;
  }
  return ignored;
}

@end

// Test fixture verifying visibility reporting and tap routing through
// `FormInputAccessoryViewController`, `FormSuggestionView`, and
// `FormSuggestionLabel`.
class FormInputAccessoryViewControllerSuggestionAcceptanceTest
    : public FormInputAccessoryViewControllerTest {
 public:
  FormInputAccessoryViewControllerSuggestionAcceptanceTest() {
    fake_client_ = [[FakeFormSuggestionClient alloc] init];
    fake_mutator_ = [[FakeFormInputAccessoryMutator alloc] init];
    view_controller_.formSuggestionClient = fake_client_;
    view_controller_.mutator = fake_mutator_;
  }

 protected:
  // Synthesizes a touch-down and touch-up inside the first
  // `FormSuggestionLabel` subview.
  void TapFirstSuggestionLabel() {
    FormSuggestionLabel* label =
        chrome_test_util::FindViewByClass<FormSuggestionLabel>(
            GetFormSuggestionView());
    ASSERT_NE(label, nil);
    label.frame = CGRectMake(0, 0, 100, 40);
    UITouch* touch = OCMClassMock([UITouch class]);
    OCMStub([touch locationInView:label])
        .andReturn(CGPointMake(CGRectGetMidX(label.bounds),
                               CGRectGetMidY(label.bounds)));
    NSSet<UITouch*>* touches = [NSSet setWithObject:touch];
    [label touchesBegan:touches withEvent:nil];
    [label touchesEnded:touches withEvent:nil];
  }

  ScopedKeyWindow scoped_key_window_;
  FakeFormSuggestionClient* fake_client_;
  FakeFormInputAccessoryMutator* fake_mutator_;
};

// Tests that `FormInputAccessoryViewController` reports suggestion visibility
// transitions across window attachment, hiding/unhiding, and empty updates.
TEST_F(FormInputAccessoryViewControllerSuggestionAcceptanceTest,
       ReportsVisibilityTransitionsToMutator) {
  FormSuggestion* suggestion =
      SimpleFormSuggestion(u"Alice", autofill::SuggestionType::kAddressEntry);

  // Off-window suggestions are not visible.
  [view_controller_ showAccessorySuggestions:@[ suggestion ]];
  EXPECT_EQ(0u, fake_mutator_.visibilityChanges.count);

  // Attaching to a window makes suggestions visible.
  [scoped_key_window_.Get() addSubview:view_controller_.view];
  EXPECT_NSEQ((@[ @YES ]), fake_mutator_.visibilityChanges);

  // Hiding the accessory view reports hidden; `-reset` unhides and reports
  // visible again.
  view_controller_.view.hidden = YES;
  EXPECT_NSEQ((@[ @YES, @NO ]), fake_mutator_.visibilityChanges);
  [view_controller_ reset];
  EXPECT_NSEQ((@[ @YES, @NO, @YES ]), fake_mutator_.visibilityChanges);

  // Clearing suggestions reports hidden; showing again reports visible.
  [view_controller_ showAccessorySuggestions:@[]];
  EXPECT_NSEQ((@[ @YES, @NO, @YES, @NO ]), fake_mutator_.visibilityChanges);
  [view_controller_ showAccessorySuggestions:@[ suggestion ]];
  EXPECT_NSEQ((@[ @YES, @NO, @YES, @NO, @YES ]),
              fake_mutator_.visibilityChanges);

  // Detaching from the window reports hidden.
  [view_controller_.view removeFromSuperview];
  EXPECT_NSEQ((@[ @YES, @NO, @YES, @NO, @YES, @NO ]),
              fake_mutator_.visibilityChanges);
}

// Tests that a chip tap rejected by the mutator does not record acceptance
// metrics or forward to `formSuggestionClient`, while an allowed tap does.
TEST_F(FormInputAccessoryViewControllerSuggestionAcceptanceTest,
       RoutesIgnoredAndAcceptedChipTapsThroughMutator) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  [scoped_key_window_.Get() addSubview:view_controller_.view];
  FormSuggestion* suggestion =
      SimpleFormSuggestion(u"Alice", autofill::SuggestionType::kAddressEntry);
  [view_controller_ showAccessorySuggestions:@[ suggestion ]];

  fake_mutator_.shouldIgnoreTap = YES;
  TapFirstSuggestionLabel();
  EXPECT_EQ(0u, fake_client_.acceptedSuggestions.count);
  EXPECT_EQ(1, fake_mutator_.ignoredCompletedTapCount);
  EXPECT_EQ(0, fake_mutator_.acceptedCompletedTapCount);
  histogram_tester.ExpectTotalCount(
      "Autofill.UserAcceptedSuggestionAtIndex.Address.KeyboardAccessory", 0);
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "KeyboardAccessory_SuggestionAccepted"));

  fake_mutator_.shouldIgnoreTap = NO;
  TapFirstSuggestionLabel();
  ASSERT_EQ(1u, fake_client_.acceptedSuggestions.count);
  EXPECT_NSEQ(suggestion, fake_client_.acceptedSuggestions[0]);
  EXPECT_EQ(1, fake_mutator_.ignoredCompletedTapCount);
  EXPECT_EQ(1, fake_mutator_.acceptedCompletedTapCount);
  histogram_tester.ExpectUniqueSample(
      "Autofill.UserAcceptedSuggestionAtIndex.Address.KeyboardAccessory", 0, 1);
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "KeyboardAccessory_SuggestionAccepted"));

  // A touch allowed at touch-down but rejected at touch-up is not accepted and
  // does not emit additional acceptance metrics.
  fake_mutator_.shouldIgnoreCompletedTap = YES;
  TapFirstSuggestionLabel();
  EXPECT_EQ(1u, fake_client_.acceptedSuggestions.count);
  EXPECT_EQ(2, fake_mutator_.ignoredCompletedTapCount);
  EXPECT_EQ(1, fake_mutator_.acceptedCompletedTapCount);
  histogram_tester.ExpectUniqueSample(
      "Autofill.UserAcceptedSuggestionAtIndex.Address.KeyboardAccessory", 0, 1);
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "KeyboardAccessory_SuggestionAccepted"));
}

// Tests that swapping, re-assigning, or clearing `mutator` while suggestions
// are visible notifies the outgoing mutator `NO`, notifies the incoming mutator
// `YES`, and avoids duplicate notifications on same-mutator assignment.
TEST_F(FormInputAccessoryViewControllerSuggestionAcceptanceTest,
       SettingMutatorWhileVisibleNotifiesVisibilityImmediately) {
  [scoped_key_window_.Get() addSubview:view_controller_.view];
  FormSuggestion* suggestion =
      SimpleFormSuggestion(u"Alice", autofill::SuggestionType::kAddressEntry);
  [view_controller_ showAccessorySuggestions:@[ suggestion ]];
  EXPECT_NSEQ((@[ @YES ]), fake_mutator_.visibilityChanges);

  FakeFormInputAccessoryMutator* late_mutator =
      [[FakeFormInputAccessoryMutator alloc] init];
  view_controller_.mutator = late_mutator;
  EXPECT_NSEQ((@[ @YES, @NO ]), fake_mutator_.visibilityChanges);
  EXPECT_NSEQ((@[ @YES ]), late_mutator.visibilityChanges);

  // Re-assigning the same mutator does not emit a duplicate notification.
  view_controller_.mutator = late_mutator;
  EXPECT_NSEQ((@[ @YES ]), late_mutator.visibilityChanges);

  // Clearing the mutator notifies it that visibility ended.
  view_controller_.mutator = nil;
  EXPECT_NSEQ((@[ @YES, @NO ]), late_mutator.visibilityChanges);
}
