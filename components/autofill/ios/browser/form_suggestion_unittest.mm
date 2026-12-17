// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "components/autofill/ios/browser/form_suggestion.h"

#import <UIKit/UIKit.h>

#import <memory>

#import "components/autofill/core/browser/field_types.h"
#import "components/autofill/core/browser/suggestions/suggestion.h"
#import "components/autofill/core/browser/suggestions/suggestion_type.h"
#import "components/autofill/core/browser/ui/mock_autofill_suggestion_delegate.h"
#import "components/autofill/core/common/unique_ids.h"
#import "components/autofill/ios/form_util/form_activity_params.h"
#import "components/password_manager/core/browser/password_ui_utils.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {

using autofill::FieldGlobalId;
using autofill::FieldRendererId;
using autofill::FieldType;
using autofill::FormActivityParams;
using autofill::FormGlobalId;
using autofill::FormRendererId;
using autofill::LocalFrameToken;
using autofill::Suggestion;
using autofill::SuggestionType;

using FormSuggestionTest = PlatformTest;

FormSuggestion* CreateBaselineSuggestion() {
  FormSuggestionMetadata metadata;
  metadata.is_single_username_form = true;
  metadata.likely_from_real_password_field = false;
  metadata.should_trigger_submission = true;
  metadata.submission_readiness =
      password_manager::SubmissionReadinessState::kTwoFields;
  metadata.accepts_auto_submit = true;
  metadata.form_id = FormGlobalId(LocalFrameToken(), FormRendererId(1));
  metadata.field_id = FieldGlobalId(LocalFrameToken(), FieldRendererId(2));
  metadata.popup_suggestion_index = 0;

  FormSuggestion* suggestion =
      [FormSuggestion suggestionWithValue:@"Alice"
                               minorValue:@"123 Main St"
                       displayDescription:@"Home"
                                     icon:nil
                                     type:SuggestionType::kAddressEntry
                                  payload:Suggestion::Guid("guid-1")
              fieldByFieldFillingTypeUsed:FieldType::NAME_FULL
                           requiresReauth:NO
               acceptanceA11yAnnouncement:@"Filled Alice"
                                 metadata:metadata];
  suggestion.featureForIPH = SuggestionFeatureForIPH::kUnknown;
  suggestion.suggestionIconType = SuggestionIconType::kAccountHome;
  return suggestion;
}

// Tests identity, nil, and unrelated object handling in
// `-isEquivalentToSuggestion:`.
TEST_F(FormSuggestionTest, IsEquivalentHandlesIdentityNilAndWrongClass) {
  FormSuggestion* suggestion = CreateBaselineSuggestion();
  EXPECT_TRUE([suggestion isEquivalentToSuggestion:suggestion]);
  EXPECT_FALSE([suggestion isEquivalentToSuggestion:nil]);
  EXPECT_FALSE([suggestion
      isEquivalentToSuggestion:static_cast<FormSuggestion*>(
                                   static_cast<id>(@"not-a-sugg"))]);
}

// Tests that two distinct `FormSuggestion` instances with matching content are
// equivalent even when transient `params`, `metadata.ui_session_id`, or
// distinct `UIImage` instances differ.
TEST_F(FormSuggestionTest, IsEquivalentIgnoresTransientParamsAndImageIdentity) {
  FormSuggestion* first = CreateBaselineSuggestion();
  FormSuggestion* second = CreateBaselineSuggestion();
  EXPECT_TRUE([first isEquivalentToSuggestion:second]);

  FormActivityParams focus_params;
  focus_params.type = FormActivityParams::ActivityType::kFocus;
  first = [FormSuggestion copy:first andSetParams:focus_params provider:nil];

  FormActivityParams input_params;
  input_params.type = FormActivityParams::ActivityType::kInput;
  input_params.value = "A";
  second = [FormSuggestion copy:second andSetParams:input_params provider:nil];
  EXPECT_TRUE([first isEquivalentToSuggestion:second]);

  FormSuggestionMetadata session_one = first.metadata;
  session_one.ui_session_id =
      autofill::AutofillClient::SuggestionUiSessionId(1);
  FormSuggestion* with_session_one = [FormSuggestion copy:first
                                             withMetadata:session_one];
  FormSuggestionMetadata session_two = first.metadata;
  session_two.ui_session_id =
      autofill::AutofillClient::SuggestionUiSessionId(2);
  FormSuggestion* with_session_two = [FormSuggestion copy:first
                                             withMetadata:session_two];
  EXPECT_TRUE([first isEquivalentToSuggestion:with_session_one]);
  EXPECT_TRUE([with_session_one isEquivalentToSuggestion:with_session_two]);

  // Distinct non-nil `UIImage` instances both indicate an icon is present.
  UIImage* icon_one = [[UIImage alloc] init];
  UIImage* icon_two = [[UIImage alloc] init];
  FormSuggestion* with_icon_one =
      [FormSuggestion suggestionWithValue:@"Alice"
                       displayDescription:nil
                                     icon:icon_one
                                     type:SuggestionType::kAddressEntry
                                  payload:Suggestion::Payload()
                           requiresReauth:NO];
  FormSuggestion* with_icon_two =
      [FormSuggestion suggestionWithValue:@"Alice"
                       displayDescription:nil
                                     icon:icon_two
                                     type:SuggestionType::kAddressEntry
                                  payload:Suggestion::Payload()
                           requiresReauth:NO];
  FormSuggestion* without_icon =
      [FormSuggestion suggestionWithValue:@"Alice"
                       displayDescription:nil
                                     icon:nil
                                     type:SuggestionType::kAddressEntry
                                  payload:Suggestion::Payload()
                           requiresReauth:NO];
  EXPECT_TRUE([with_icon_one isEquivalentToSuggestion:with_icon_two]);
  EXPECT_FALSE([with_icon_one isEquivalentToSuggestion:without_icon]);
}

// Tests that differing content or metadata fields break equivalence.
TEST_F(FormSuggestionTest, IsEquivalentDetectsContentAndMetadataDifferences) {
  FormSuggestion* base = CreateBaselineSuggestion();

  EXPECT_FALSE([base
      isEquivalentToSuggestion:
          [FormSuggestion suggestionWithValue:@"Bob"
                                   minorValue:base.minorValue
                           displayDescription:base.displayDescription
                                         icon:nil
                                         type:base.type
                                      payload:base.payload
                  fieldByFieldFillingTypeUsed:base.fieldByFieldFillingTypeUsed
                               requiresReauth:base.requiresReauth
                   acceptanceA11yAnnouncement:base.acceptanceA11yAnnouncement
                                     metadata:base.metadata]]);

  EXPECT_FALSE([base
      isEquivalentToSuggestion:
          [FormSuggestion suggestionWithValue:base.value
                                   minorValue:@"456 Oak Ave"
                           displayDescription:base.displayDescription
                                         icon:nil
                                         type:base.type
                                      payload:base.payload
                  fieldByFieldFillingTypeUsed:base.fieldByFieldFillingTypeUsed
                               requiresReauth:base.requiresReauth
                   acceptanceA11yAnnouncement:base.acceptanceA11yAnnouncement
                                     metadata:base.metadata]]);

  EXPECT_FALSE([base
      isEquivalentToSuggestion:
          [FormSuggestion suggestionWithValue:base.value
                                   minorValue:base.minorValue
                           displayDescription:@"Work"
                                         icon:nil
                                         type:base.type
                                      payload:base.payload
                  fieldByFieldFillingTypeUsed:base.fieldByFieldFillingTypeUsed
                               requiresReauth:base.requiresReauth
                   acceptanceA11yAnnouncement:base.acceptanceA11yAnnouncement
                                     metadata:base.metadata]]);

  EXPECT_FALSE([base
      isEquivalentToSuggestion:
          [FormSuggestion suggestionWithValue:base.value
                                   minorValue:base.minorValue
                           displayDescription:base.displayDescription
                                         icon:nil
                                         type:SuggestionType::kCreditCardEntry
                                      payload:base.payload
                  fieldByFieldFillingTypeUsed:base.fieldByFieldFillingTypeUsed
                               requiresReauth:base.requiresReauth
                   acceptanceA11yAnnouncement:base.acceptanceA11yAnnouncement
                                     metadata:base.metadata]]);

  EXPECT_FALSE([base
      isEquivalentToSuggestion:
          [FormSuggestion suggestionWithValue:base.value
                                   minorValue:base.minorValue
                           displayDescription:base.displayDescription
                                         icon:nil
                                         type:base.type
                                      payload:Suggestion::Guid("guid-2")
                  fieldByFieldFillingTypeUsed:base.fieldByFieldFillingTypeUsed
                               requiresReauth:base.requiresReauth
                   acceptanceA11yAnnouncement:base.acceptanceA11yAnnouncement
                                     metadata:base.metadata]]);

  EXPECT_FALSE([base
      isEquivalentToSuggestion:
          [FormSuggestion suggestionWithValue:base.value
                                   minorValue:base.minorValue
                           displayDescription:base.displayDescription
                                         icon:nil
                                         type:base.type
                                      payload:base.payload
                  fieldByFieldFillingTypeUsed:base.fieldByFieldFillingTypeUsed
                               requiresReauth:YES
                   acceptanceA11yAnnouncement:base.acceptanceA11yAnnouncement
                                     metadata:base.metadata]]);

  FormSuggestion* different_icon_type = CreateBaselineSuggestion();
  different_icon_type.suggestionIconType = SuggestionIconType::kAccountWork;
  EXPECT_FALSE([base isEquivalentToSuggestion:different_icon_type]);

  FormSuggestion* different_iph = CreateBaselineSuggestion();
  different_iph.featureForIPH =
      SuggestionFeatureForIPH::kHomeAndWorkAddressSuggestion;
  EXPECT_FALSE([base isEquivalentToSuggestion:different_iph]);

  FormSuggestionMetadata different_metadata = base.metadata;
  different_metadata.field_id =
      FieldGlobalId(LocalFrameToken(), FieldRendererId(99));
  EXPECT_FALSE(
      [base isEquivalentToSuggestion:[FormSuggestion copy:base
                                             withMetadata:different_metadata]]);

  FormSuggestionMetadata different_index = base.metadata;
  different_index.popup_suggestion_index = 1;
  EXPECT_FALSE(
      [base isEquivalentToSuggestion:[FormSuggestion copy:base
                                             withMetadata:different_index]]);
}

// Tests that `-isEquivalentToSuggestion:` compares live suggestion delegates
// and never treats invalidated delegates as equivalent to unbound null or to
// other invalidated delegates.
TEST_F(FormSuggestionTest, IsEquivalentDistinguishesSuggestionDelegateStates) {
  FormSuggestion* base = CreateBaselineSuggestion();

  auto delegate_one =
      std::make_unique<autofill::MockAutofillSuggestionDelegate>();
  auto delegate_two =
      std::make_unique<autofill::MockAutofillSuggestionDelegate>();

  FormSuggestionMetadata metadata_one = base.metadata;
  metadata_one.suggestion_delegate = delegate_one->GetWeakPtr();
  FormSuggestion* with_delegate_one_a = [FormSuggestion copy:base
                                                withMetadata:metadata_one];
  FormSuggestion* with_delegate_one_b = [FormSuggestion copy:base
                                                withMetadata:metadata_one];

  FormSuggestionMetadata metadata_two = base.metadata;
  metadata_two.suggestion_delegate = delegate_two->GetWeakPtr();
  FormSuggestion* with_delegate_two = [FormSuggestion copy:base
                                              withMetadata:metadata_two];

  EXPECT_TRUE(
      [with_delegate_one_a isEquivalentToSuggestion:with_delegate_one_b]);
  EXPECT_FALSE(
      [with_delegate_one_a isEquivalentToSuggestion:with_delegate_two]);
  EXPECT_FALSE([with_delegate_one_a isEquivalentToSuggestion:base]);
  EXPECT_FALSE([base isEquivalentToSuggestion:with_delegate_one_a]);

  // Destroy both delegates so their weak pointers become invalidated while
  // `.get()` becomes `nullptr`.
  delegate_one.reset();
  delegate_two.reset();

  EXPECT_FALSE([with_delegate_one_a isEquivalentToSuggestion:base]);
  EXPECT_FALSE([base isEquivalentToSuggestion:with_delegate_one_a]);
  EXPECT_FALSE(
      [with_delegate_one_a isEquivalentToSuggestion:with_delegate_one_b]);
  EXPECT_FALSE(
      [with_delegate_one_a isEquivalentToSuggestion:with_delegate_two]);
}

}  // namespace
