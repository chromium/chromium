// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/form_input_accessory/coordinator/form_input_accessory_mediator.h"

#import <UIKit/UIKit.h>

#import <optional>

#import "base/test/scoped_feature_list.h"
#import "components/autofill/core/browser/data_manager/test_personal_data_manager.h"
#import "components/autofill/core/browser/filling/filling_product.h"
#import "components/autofill/core/browser/test_utils/autofill_test_util.h"
#import "components/autofill/ios/browser/form_suggestion.h"
#import "components/autofill/ios/browser/form_suggestion_provider.h"
#import "components/autofill/ios/common/javascript_feature_util.h"
#import "components/autofill/ios/form_util/form_activity_params.h"
#import "components/autofill/ios/form_util/test_form_activity_tab_helper.h"
#import "components/password_manager/core/browser/password_string.h"
#import "components/password_manager/core/browser/ui/credential_ui_entry.h"
#import "components/test/ios/test_utils.h"
#import "ios/chrome/browser/autofill/form_input_accessory/coordinator/form_input_accessory_mediator_handler.h"
#import "ios/chrome/browser/autofill/form_input_accessory/ui/form_input_accessory_consumer.h"
#import "ios/chrome/browser/autofill/model/bottom_sheet/autofill_bottom_sheet_tab_helper.h"
#import "ios/chrome/browser/autofill/model/features.h"
#import "ios/chrome/browser/autofill/model/form_input_suggestions_provider.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/passwords/model/password_tab_helper.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/test/fake_web_state_list_delegate.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/common/ui/elements/form_input_accessory_view.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/device_form_factor.h"

using autofill::FormActivityParams;

namespace {

FormActivityParams CreateFormActivityParams(
    FormActivityParams::FieldType field_type) {
  FormActivityParams params;
  params.form_name = "form";
  params.field_identifier = "field_id";
  params.field_type = field_type;
  params.type = FormActivityParams::ActivityType::kFocus;
  params.value = "value";
  params.input_missing = false;
  return params;
}

FormSuggestion* CreateFormSuggestion(NSString* value) {
  return [FormSuggestion
      suggestionWithValue:value
       displayDescription:nil
                     icon:nil
                     type:autofill::SuggestionType::kAutocompleteEntry
                  payload:autofill::Suggestion::Payload()
           requiresReauth:NO];
}

NSString* const kTestSuggestionValue = @"value";

}  // namespace

// Test implementation of FormSuggestionProvider.
@interface TestFormSuggestionProvider : NSObject <FormSuggestionProvider>
@end

@implementation TestFormSuggestionProvider

#pragma mark - Public

// Sets the SuggestionProviderType returned when using the -type getter.
- (void)setType:(SuggestionProviderType)type {
  _type = type;
}

// Sets the FillingProduct returned when using the -mainFillingProduct getter.
- (void)setMainFillingProduct:(autofill::FillingProduct)mainFillingProduct {
  _mainFillingProduct = mainFillingProduct;
}

#pragma mark - FormSuggestionProvider

@synthesize type = _type;
@synthesize mainFillingProduct = _mainFillingProduct;

- (void)checkIfSuggestionsAvailableForForm:
            (FormSuggestionProviderQuery*)formQuery
                            hasUserGesture:(BOOL)hasUserGesture
                                  webState:(web::WebState*)webState
                         completionHandler:
                             (SuggestionsAvailableCompletion)completion {
}

- (void)retrieveSuggestionsForForm:(FormSuggestionProviderQuery*)formQuery
                          webState:(web::WebState*)webState
                 completionHandler:(SuggestionsReadyCompletion)completion {
}

- (void)didSelectSuggestion:(FormSuggestion*)suggestion
                    atIndex:(NSInteger)index
                       form:(NSString*)formName
             formRendererID:(autofill::FormRendererId)formRendererID
            fieldIdentifier:(NSString*)fieldIdentifier
            fieldRendererID:(autofill::FieldRendererId)fieldRendererID
                    frameID:(NSString*)frameID
          completionHandler:(SuggestionHandledCompletion)completion {
}

@end

class FormInputAccessoryMediatorTest : public PlatformTest {
 protected:
  FormInputAccessoryMediatorTest()
      : test_web_state_(std::make_unique<web::FakeWebState>()),
        web_state_list_(&web_state_list_delegate_) {
    test_form_activity_tab_helper_.emplace(test_web_state_.get());
    profile_ = TestProfileIOS::Builder().Build();
    test_web_state_->SetBrowserState(profile_.get());
  }

  void SetUp() override {
    PlatformTest::SetUp();

    GURL url("http://foo.com");
    test_web_state_->SetCurrentURL(url);

    web::ContentWorld content_world =
        ContentWorldForAutofillJavascriptFeatures();
    test_web_state_->SetWebFramesManager(
        content_world, std::make_unique<web::FakeWebFramesManager>());
    main_frame_ = web::FakeWebFrame::CreateMainWebFrame(url);

    test_web_state_->SetNavigationManager(
        std::make_unique<web::FakeNavigationManager>());

    ActorTabHelper::CreateForWebState(test_web_state_.get());
    AutofillBottomSheetTabHelper::CreateForWebState(test_web_state_.get());

    test_web_state_->WasShown();

    web_state_list_.InsertWebState(
        std::move(test_web_state_),
        WebStateList::InsertionParams::Automatic().Activate());

    consumer_ = OCMProtocolMock(@protocol(FormInputAccessoryConsumer));
    handler_ = OCMProtocolMock(@protocol(FormInputAccessoryMediatorHandler));

    personal_data_manager_ =
        std::make_unique<autofill::TestPersonalDataManager>();
    personal_data_manager_->SetPrefService(profile_->GetPrefs());

    mediator_ = [[FormInputAccessoryMediator alloc]
              initWithConsumer:consumer_
                       handler:handler_
                  webStateList:&web_state_list_
           personalDataManager:personal_data_manager_.get()
          profilePasswordStore:nullptr
          accountPasswordStore:nullptr
          securityAlertHandler:nil
        reauthenticationModule:nil
             engagementTracker:nullptr];
  }

  void TearDown() override {
    [mediator_ disconnect];
    EXPECT_OCMOCK_VERIFY(consumer_);
    EXPECT_OCMOCK_VERIFY(handler_);
    PlatformTest::TearDown();
  }

  void CaptureAccessorySuggestions() {
    OCMStub(
        [consumer_ showAccessorySuggestions:[OCMArg checkWithBlock:^BOOL(
                                                        NSArray* suggestions) {
                     received_suggestions_ = suggestions;
                     return YES;
                   }]]);
  }

  void SetUpProviderWithSuggestions(const FormActivityParams& params,
                                    NSArray<FormSuggestion*>* suggestions) {
    provider_ = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
    [mediator_ injectProvider:provider_];

    OCMStub(
        [provider_
            retrieveSuggestionsForForm:params
                              webState:web_state_list_.GetActiveWebState()
              accessoryViewUpdateBlock:[OCMArg
                                           checkWithBlock:^BOOL(
                                               FormSuggestionsReadyCompletion
                                                   completion) {
                                             completion(suggestions, provider_);
                                             return YES;
                                           }]])
        .ignoringNonObjectArgs();
    OCMStub([provider_ mainFillingProduct])
        .andReturn(autofill::FillingProduct::kAutocomplete);
  }

  NSMutableArray<FormSuggestionsReadyCompletion>*
  SetUpProviderWithPendingSuggestionQueries(const FormActivityParams& params) {
    provider_ = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
    [mediator_ injectProvider:provider_];

    NSMutableArray<FormSuggestionsReadyCompletion>* completions =
        [NSMutableArray array];
    OCMStub(
        [provider_
            retrieveSuggestionsForForm:params
                              webState:web_state_list_.GetActiveWebState()
              accessoryViewUpdateBlock:[OCMArg
                                           checkWithBlock:^BOOL(
                                               FormSuggestionsReadyCompletion
                                                   completion) {
                                             [completions
                                                 addObject:[completion copy]];
                                             return YES;
                                           }]])
        .ignoringNonObjectArgs();
    OCMStub([provider_ mainFillingProduct])
        .andReturn(autofill::FillingProduct::kAutocomplete);
    return completions;
  }

  web::FakeWebState* GetActiveFakeWebState() {
    return static_cast<web::FakeWebState*>(web_state_list_.GetActiveWebState());
  }

  id<FormInputAccessoryViewDelegate> GetNavigationDelegate() {
    EXPECT_TRUE([mediator_
        conformsToProtocol:@protocol(FormInputAccessoryViewDelegate)]);
    return static_cast<id<FormInputAccessoryViewDelegate>>(mediator_);
  }

  void CloseActiveWebState() {
    // Reset before closing so `TestFormActivityTabHelper`'s `raw_ptr` does not
    // dangle when the active `WebState` is destroyed.
    test_form_activity_tab_helper_.reset();
    web_state_list_.CloseWebStateAt(0, WebStateList::ClosingReason::kDefault);
  }

  std::unique_ptr<web::WebState> DetachActiveWebState() {
    test_form_activity_tab_helper_.reset();
    return web_state_list_.DetachWebStateAt(0);
  }

  web::WebTaskEnvironment task_environment_{
      web::WebTaskEnvironment::TimeSource::MOCK_TIME};
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<web::FakeWebState> test_web_state_;
  std::unique_ptr<web::FakeWebFrame> main_frame_;
  FakeWebStateListDelegate web_state_list_delegate_;
  WebStateList web_state_list_;
  id consumer_;
  id handler_;
  id provider_;
  NSArray* received_suggestions_ = nil;
  std::optional<autofill::TestFormActivityTabHelper>
      test_form_activity_tab_helper_;
  std::unique_ptr<autofill::TestPersonalDataManager> personal_data_manager_;
  FormInputAccessoryMediator* mediator_;
};

// Tests FormInputAccessoryMediator can be initialized.
TEST_F(FormInputAccessoryMediatorTest, Init) {
  EXPECT_TRUE(mediator_);
}

// Tests consumer and handler are reset when a field is a picker on iPad.
TEST_F(FormInputAccessoryMediatorTest, PickerReset) {
  // On iPhone, a default input view with navigation buttons is shown for a
  // picker instead of resetting. Therefore, the test should be skipped if the
  // device is not an iPad.
  if (ui::GetDeviceFormFactor() != ui::DEVICE_FORM_FACTOR_TABLET) {
    GTEST_SKIP() << "Skipping FormInputAccessoryMediatorTest.PickerReset: The "
                    "test is for iPad.";
  }

  FormActivityParams params =
      CreateFormActivityParams(FormActivityParams::FieldType::kSelectOne);

  OCMExpect([handler_ resetFormInputView]);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         params);
  [handler_ verify];
}

// Tests consumer is set to show navigation buttons when a field is a picker on
// iPhone
TEST_F(FormInputAccessoryMediatorTest, PickerDoesNotReset) {
  // Showing navigation buttons is enabled on iPhone, not on iPad.
  // This test should be skipped if it is not running on an iPhone.
  if (ui::GetDeviceFormFactor() != ui::DEVICE_FORM_FACTOR_PHONE) {
    GTEST_SKIP() << "Skipping FormInputAccessoryMediatorTest.PickerReset: The "
                    "test is for iPhone.";
  }

  FormActivityParams params =
      CreateFormActivityParams(FormActivityParams::FieldType::kSelectOne);

  OCMExpect([consumer_ showNavigationButtons]);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         params);
  [consumer_ verify];
}

// Tests consumer and handler are not reset when a field is text.
TEST_F(FormInputAccessoryMediatorTest, TextDoesNotReset) {
  FormActivityParams params =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);

  [[handler_ reject] resetFormInputView];
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         params);
}

// Tests that form activities on pages whose URLs don't have a web scheme are
// ignored and reset the accessory.
TEST_F(FormInputAccessoryMediatorTest,
       FormActivityShouldBeIgnoredWhenNotWebScheme) {
  CaptureAccessorySuggestions();
  GetActiveFakeWebState()->SetCurrentURL(GURL("about:blank"));

  OCMExpect([handler_ resetFormInputView]);
  test_form_activity_tab_helper_->FormActivityRegistered(
      main_frame_.get(),
      CreateFormActivityParams(FormActivityParams::FieldType::kText));

  EXPECT_FALSE(received_suggestions_.count);
}

// Tests that form activities on non-HTML pages are ignored and reset the
// accessory.
TEST_F(FormInputAccessoryMediatorTest, FormActivityShouldBeIgnoredWhenNotHtml) {
  CaptureAccessorySuggestions();
  GetActiveFakeWebState()->SetContentIsHTML(false);

  OCMExpect([handler_ resetFormInputView]);
  test_form_activity_tab_helper_->FormActivityRegistered(
      main_frame_.get(),
      CreateFormActivityParams(FormActivityParams::FieldType::kText));

  EXPECT_FALSE(received_suggestions_.count);
}

// Tests that the suggestions are reset when a navigation is finished.
TEST_F(FormInputAccessoryMediatorTest,
       NavigationShouldRestoreKeyboardAccessoryView) {
  CaptureAccessorySuggestions();
  FormActivityParams params =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  SetUpProviderWithSuggestions(params, @[ CreateFormSuggestion(@"foo") ]);

  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         params);
  ASSERT_TRUE(received_suggestions_.count);

  OCMExpect([handler_ resetFormInputView]);
  web::FakeNavigationContext navigation_context;
  navigation_context.SetHasCommitted(true);
  GetActiveFakeWebState()->OnNavigationFinished(&navigation_context);

  EXPECT_FALSE(received_suggestions_.count);
}

// Tests that the suggestions are not reset when a finished navigation happened
// within the same document.
TEST_F(FormInputAccessoryMediatorTest,
       SameDocumentNavigationShouldNotResetKeyboardAccessorySuggestions) {
  CaptureAccessorySuggestions();
  FormActivityParams params =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  SetUpProviderWithSuggestions(params, @[ CreateFormSuggestion(@"foo") ]);

  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         params);
  NSUInteger initial_suggestion_count = received_suggestions_.count;
  ASSERT_TRUE(initial_suggestion_count);

  [[handler_ reject] resetFormInputView];
  web::FakeNavigationContext navigation_context;
  navigation_context.SetHasCommitted(true);
  navigation_context.SetIsSameDocument(true);
  GetActiveFakeWebState()->OnNavigationFinished(&navigation_context);

  EXPECT_EQ(received_suggestions_.count, initial_suggestion_count);
}

// Tests that the suggestions are not reset when a finished navigation did not
// commit.
TEST_F(FormInputAccessoryMediatorTest,
       UncommittedNavigationShouldNotResetKeyboardAccessorySuggestions) {
  CaptureAccessorySuggestions();
  FormActivityParams params =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  SetUpProviderWithSuggestions(params, @[ CreateFormSuggestion(@"foo") ]);

  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         params);
  NSUInteger initial_suggestion_count = received_suggestions_.count;
  ASSERT_TRUE(initial_suggestion_count);

  [[handler_ reject] resetFormInputView];
  web::FakeNavigationContext navigation_context;
  navigation_context.SetHasCommitted(false);
  navigation_context.SetIsSameDocument(false);
  GetActiveFakeWebState()->OnNavigationFinished(&navigation_context);

  EXPECT_EQ(received_suggestions_.count, initial_suggestion_count);
}

// Tests that "blur" events are ignored.
TEST_F(FormInputAccessoryMediatorTest, FormActivityBlurShouldBeIgnored) {
  CaptureAccessorySuggestions();
  provider_ = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectProvider:provider_];

  FormActivityParams params =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  params.type = FormActivityParams::ActivityType::kBlur;
  [[handler_ reject] resetFormInputView];
  [[provider_ reject] retrieveSuggestionsForForm:params
                                        webState:static_cast<web::WebState*>(
                                                     [OCMArg anyPointer])
                        accessoryViewUpdateBlock:[OCMArg any]];
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         params);

  EXPECT_FALSE(received_suggestions_.count);
  EXPECT_OCMOCK_VERIFY(provider_);
}

// Tests showing suggestions.
TEST_F(FormInputAccessoryMediatorTest, ShowSuggestions) {
  id providerMock = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectProvider:providerMock];

  TestFormSuggestionProvider* testSuggestionProvider =
      [[TestFormSuggestionProvider alloc] init];
  // Set a provider type that doesn't reach a code path that can't be handled in
  // test.
  [testSuggestionProvider
      setType:SuggestionProviderType::SuggestionProviderTypeUnknown];
  [testSuggestionProvider
      setMainFillingProduct:autofill::FillingProduct::kAutocomplete];

  FormActivityParams params =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);

  __block FormSuggestionsReadyCompletion suggestionsQueryCompletion;

  OCMStub([providerMock
      retrieveSuggestionsForForm:params
                        webState:web_state_list_.GetActiveWebState()
        accessoryViewUpdateBlock:CopyValueToVariable(
                                     suggestionsQueryCompletion)]);

  // Emit a form registration event to trigger the show suggestions code path.
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         params);

  FormSuggestion* suggestion = [FormSuggestion
      suggestionWithValue:@"value"
       displayDescription:@"display-description"
                     icon:nil
                     type:autofill::SuggestionType::kAutocompleteEntry
                  payload:autofill::Suggestion::Payload()
           requiresReauth:NO];
  suggestion = [FormSuggestion copy:suggestion
                       andSetParams:params
                           provider:testSuggestionProvider];
  NSArray<FormSuggestion*>* suggestions = [NSArray arrayWithObject:suggestion];

  // Expect to update the view model with the suggestions from the query.
  OCMExpect([consumer_ showAccessorySuggestions:suggestions]);

  // Run the completion block to trigger the code path that updates suggestion
  // in the view model.
  suggestionsQueryCompletion(suggestions, providerMock);

  EXPECT_EQ(autofill::FillingProduct::kAutocomplete,
            mediator_.currentProviderMainFillingProduct);

  EXPECT_OCMOCK_VERIFY(providerMock);
}

// Tests that the autofill suggestion IPH is triggered when suggesting an
// address if the suggestion's `featureForiPH` property is set.
TEST_F(FormInputAccessoryMediatorTest, AutofillSuggestionIPH) {
  TestFormSuggestionProvider* testSuggestionProvider =
      [[TestFormSuggestionProvider alloc] init];
  [testSuggestionProvider
      setType:SuggestionProviderType::SuggestionProviderTypeAutofill];

  FormActivityParams params =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  FormSuggestion* suggestion = CreateFormSuggestion(@"foo");
  suggestion.featureForIPH =
      SuggestionFeatureForIPH::kAutofillExternalAccountProfile;
  suggestion = [FormSuggestion copy:suggestion
                       andSetParams:params
                           provider:testSuggestionProvider];
  SetUpProviderWithSuggestions(params, @[ suggestion ]);
  id<FormInputSuggestionsProvider> typed_provider = provider_;
  OCMStub([typed_provider type]).andReturn(SuggestionProviderTypeAutofill);

  OCMExpect(
      [handler_ showAutofillSuggestionIPHIfNeededFor:suggestion.featureForIPH]);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         params);
  EXPECT_OCMOCK_VERIFY(handler_);
}

// Tests that only the suggestions from the latest query in concurrent queries
// are updated and shown.
TEST_F(FormInputAccessoryMediatorTest, ShowSuggestions_WithConcurrentQueries) {
  FormActivityParams params =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  NSMutableArray<FormSuggestionsReadyCompletion>* suggestionsCompletionsQueue =
      SetUpProviderWithPendingSuggestionQueries(params);

  // Emit a form registration event to trigger the suggestions update code path.
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         params);
  // Emit another form registration event immediatly to trigger a concurrent
  // suggestions query.
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         params);

  ASSERT_EQ([suggestionsCompletionsQueue count], 2ul);

  FormSuggestion* suggestion1 = [FormSuggestion
      suggestionWithValue:@"value"
       displayDescription:@"display-description"
                     icon:nil
                     type:autofill::SuggestionType::kAutocompleteEntry
                  payload:autofill::Suggestion::Payload()
           requiresReauth:NO];
  NSArray<FormSuggestion*>* suggestions_from_first_query =
      [NSArray arrayWithObject:suggestion1];

  FormSuggestion* suggestion2 = [FormSuggestion
      suggestionWithValue:@"value2"
       displayDescription:@"display-description"
                     icon:nil
                     type:autofill::SuggestionType::kAutocompleteEntry
                  payload:autofill::Suggestion::Payload()
           requiresReauth:NO];
  NSArray<FormSuggestion*>* suggestions_from_second_query =
      [NSArray arrayWithObject:suggestion2];

  // Expect to update the view model only with the suggestions from the latest
  // query of the 2 concurrent queries.
  OCMReject([consumer_ showAccessorySuggestions:suggestions_from_first_query]);
  OCMExpect([consumer_ showAccessorySuggestions:suggestions_from_second_query]);

  // Run the completion block to trigger the code path that updates suggestions
  // in the view model.
  [suggestionsCompletionsQueue
   objectAtIndex:0](suggestions_from_first_query, provider_);
  [suggestionsCompletionsQueue
   objectAtIndex:1](suggestions_from_second_query, provider_);

  EXPECT_OCMOCK_VERIFY(provider_);
}

// Tests that only the latest query can update the consumer when concurrent
// queries return no suggestions.
TEST_F(FormInputAccessoryMediatorTest,
       ShowEmptySuggestions_WithConcurrentQueries) {
  CaptureAccessorySuggestions();
  FormActivityParams params =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  NSMutableArray<FormSuggestionsReadyCompletion>* suggestionsCompletionsQueue =
      SetUpProviderWithPendingSuggestionQueries(params);

  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         params);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         params);

  ASSERT_EQ([suggestionsCompletionsQueue count], 2ul);

  [suggestionsCompletionsQueue objectAtIndex:0](@[], provider_);
  EXPECT_FALSE(received_suggestions_);

  [suggestionsCompletionsQueue objectAtIndex:1](@[], provider_);
  ASSERT_TRUE(received_suggestions_);
  EXPECT_EQ(0U, received_suggestions_.count);

  EXPECT_OCMOCK_VERIFY(provider_);
}

// Tests that selecting a suggestion is correctly handled when no
// reauthentication is needed.
TEST_F(FormInputAccessoryMediatorTest, DidSelectSuggestion_NoReauth) {
  id formInputSuggestionProviderMock =
      OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectCurrentProvider:formInputSuggestionProviderMock];

  // Make a credit card suggestion with its form params and provider attached.
  FormActivityParams params =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  TestFormSuggestionProvider* testSuggestionProvider =
      [[TestFormSuggestionProvider alloc] init];
  [testSuggestionProvider
      setType:SuggestionProviderType::SuggestionProviderTypeAutofill];
  FormSuggestion* suggestion = [FormSuggestion
      suggestionWithValue:@"value"
       displayDescription:@"display-description"
                     icon:nil
                     type:autofill::SuggestionType::kCreditCardEntry
                  payload:autofill::Suggestion::Payload()
           requiresReauth:NO];
  suggestion = [FormSuggestion copy:suggestion
                       andSetParams:params
                           provider:testSuggestionProvider];

  const NSInteger suggestionIndex = 0;

  OCMExpect([formInputSuggestionProviderMock didSelectSuggestion:[OCMArg any]
                                                         atIndex:suggestionIndex
                                                      completion:[OCMArg any]]);

  [mediator_ didSelectSuggestion:suggestion
                         atIndex:suggestionIndex
                      completion:nil];

  EXPECT_OCMOCK_VERIFY(formInputSuggestionProviderMock);
}

// Tests that selecting a suggestion after disconnect does not trigger anything
// and does not forward to the provider.
TEST_F(FormInputAccessoryMediatorTest, DidSelectSuggestion_AfterDisconnect) {
  id formInputSuggestionProviderMock =
      OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectCurrentProvider:formInputSuggestionProviderMock];

  FormActivityParams params =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  TestFormSuggestionProvider* testSuggestionProvider =
      [[TestFormSuggestionProvider alloc] init];
  [testSuggestionProvider
      setType:SuggestionProviderType::SuggestionProviderTypeAutofill];
  FormSuggestion* suggestion = [FormSuggestion
      suggestionWithValue:@"value"
       displayDescription:@"display-description"
                     icon:nil
                     type:autofill::SuggestionType::kCreditCardEntry
                  payload:autofill::Suggestion::Payload()
           requiresReauth:NO];
  suggestion = [FormSuggestion copy:suggestion
                       andSetParams:params
                           provider:testSuggestionProvider];

  const NSInteger suggestionIndex = 0;

  // Disconnect the mediator first.
  [mediator_ disconnect];

  // We reject any calls to didSelectSuggestion on the provider.
  [[formInputSuggestionProviderMock reject] didSelectSuggestion:[OCMArg any]
                                                        atIndex:suggestionIndex
                                                     completion:[OCMArg any]];

  [mediator_ didSelectSuggestion:suggestion
                         atIndex:suggestionIndex
                      completion:nil];

  EXPECT_OCMOCK_VERIFY(formInputSuggestionProviderMock);
}

// Tests that switching to a `WebState` without a `FormSuggestionTabHelper`
// clears the previous `WebState`'s provider so form activity on the new tab
// does not query the old tab's provider.
TEST_F(FormInputAccessoryMediatorTest,
       ClearsProviderWhenSwitchingToWebStateWithoutSuggestionTabHelper) {
  OCMockObject<FormInputSuggestionsProvider>* old_provider =
      OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectProvider:old_provider];

  std::unique_ptr<web::FakeWebState> second_web_state =
      std::make_unique<web::FakeWebState>();
  web::FakeWebState* second_web_state_ptr = second_web_state.get();
  second_web_state->SetBrowserState(profile_.get());
  second_web_state->SetCurrentURL(GURL("https://example.com"));
  second_web_state->SetWebFramesManager(
      ContentWorldForAutofillJavascriptFeatures(),
      std::make_unique<web::FakeWebFramesManager>());
  second_web_state->SetNavigationManager(
      std::make_unique<web::FakeNavigationManager>());
  AutofillBottomSheetTabHelper::CreateForWebState(second_web_state_ptr);
  second_web_state->WasShown();

  web_state_list_.InsertWebState(
      std::move(second_web_state),
      WebStateList::InsertionParams::Automatic().Activate());

  autofill::TestFormActivityTabHelper second_form_activity_tab_helper(
      second_web_state_ptr);
  FormActivityParams params =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  [[[old_provider reject] ignoringNonObjectArgs]
      retrieveSuggestionsForForm:params
                        webState:second_web_state_ptr
        accessoryViewUpdateBlock:[OCMArg any]];
  second_form_activity_tab_helper.FormActivityRegistered(main_frame_.get(),
                                                         params);

  EXPECT_TRUE(mediator_.inputAccessoryViewActive);
  EXPECT_OCMOCK_VERIFY(old_provider);
}

// Tests that shouldShowRPId returns YES if and only if the suggestion RP ID
// does not match the active WebState's host.
TEST_F(FormInputAccessoryMediatorTest, ShouldShowRPId) {
  FormInputAccessoryMediator* mediator =
      [[FormInputAccessoryMediator alloc] initWithConsumer:consumer_
                                                   handler:handler_
                                              webStateList:&web_state_list_
                                       personalDataManager:nullptr
                                      profilePasswordStore:nullptr
                                      accountPasswordStore:nullptr
                                      securityAlertHandler:nil
                                    reauthenticationModule:nil
                                         engagementTracker:nullptr];
  [mediator injectWebState:GetActiveFakeWebState()];

  // Set active web state host.
  GetActiveFakeWebState()->SetCurrentURL(GURL("https://foo.com/login"));

  // Same origin should return NO.
  EXPECT_FALSE([mediator shouldShowRPId:@"foo.com"]);

  // Different origin should return YES.
  EXPECT_TRUE([mediator shouldShowRPId:@"bar.com"]);

  // Empty or nil cases should return NO.
  EXPECT_FALSE([mediator shouldShowRPId:@""]);
  EXPECT_FALSE([mediator shouldShowRPId:nil]);

  [mediator disconnect];
}

// Tests that `openEditForSuggestion:` calls the handler with correct password
// details.
TEST_F(FormInputAccessoryMediatorTest, OpenPasswordEditTriggered) {
  // Setup PasswordTabHelper.
  PasswordTabHelper::CreateForWebState(web_state_list_.GetActiveWebState());

  // Setup a password suggestion.
  autofill::Suggestion::PasswordSuggestionDetails details;
  details.username = u"test_user";
  details.password = password_manager::PasswordString(u"test_password");
  details.signon_realm = "https://example.com";

  autofill::Suggestion::Payload payload(details);
  FormSuggestion* suggestion = [FormSuggestion
      suggestionWithValue:@"test_user"
       displayDescription:@"example.com"
                     icon:nil
                     type:autofill::SuggestionType::kPasswordEntry
                  payload:payload
           requiresReauth:NO];

  // Set expectations on the mock handler.
  OCMExpect(
      [handler_
          openPasswordDetailsInEditMode:password_manager::CredentialUIEntry()])
      .ignoringNonObjectArgs();

  // Trigger the mediator edit action.
  [mediator_ openEditForSuggestion:suggestion];

  // Verify expectations.
  EXPECT_OCMOCK_VERIFY(handler_);
}

// Tests that `openEditForSuggestion:` calls the handler with correct credit
// card details.
TEST_F(FormInputAccessoryMediatorTest, OpenCreditCardEditTriggered) {
  autofill::CreditCard card = autofill::test::GetCreditCard();
  personal_data_manager_->payments_data_manager().AddCreditCard(card);

  autofill::Suggestion::Payload payload(
      autofill::Suggestion::Guid(card.guid()));
  FormSuggestion* suggestion = [FormSuggestion
      suggestionWithValue:@"Visa"
       displayDescription:@"1111"
                     icon:nil
                     type:autofill::SuggestionType::kCreditCardEntry
                  payload:payload
           requiresReauth:NO];

  OCMExpect([handler_ openCreditCardDetails:card inEditMode:YES])
      .ignoringNonObjectArgs();

  [mediator_ openEditForSuggestion:suggestion];

  EXPECT_OCMOCK_VERIFY(handler_);
}

// Tests that `openEditForSuggestion:` calls the handler with correct address
// details.
TEST_F(FormInputAccessoryMediatorTest, OpenAddressEditTriggered) {
  autofill::AutofillProfile profile = autofill::test::GetFullProfile();
  personal_data_manager_->address_data_manager().AddProfile(profile);

  autofill::Suggestion::AutofillProfilePayload profile_payload(
      autofill::Suggestion::Guid(profile.guid()));
  autofill::Suggestion::Payload payload(profile_payload);

  FormSuggestion* suggestion = [FormSuggestion
      suggestionWithValue:@"John Doe"
       displayDescription:@"123 Main St"
                     icon:nil
                     type:autofill::SuggestionType::kAddressEntry
                  payload:payload
           requiresReauth:NO];

  OCMExpect([handler_ openAddressDetailsInEditModeForSuggestion:profile])
      .ignoringNonObjectArgs();

  [mediator_ openEditForSuggestion:suggestion];

  EXPECT_OCMOCK_VERIFY(handler_);
}

// Test that `setSuggestionsEnabled:YES` with
// `kThrottleFormInputAccessorySuggestionRefresh` enabled refreshes suggestions
// when suggestions have not yet been shown (even though `suggestionsEnabled` is
// `YES` by default), and throttles redundant refreshes once suggestions have
// been shown.
TEST_F(FormInputAccessoryMediatorTest,
       SetSuggestionsEnabledThrottlesOnlyAfterSuggestionsShown) {
  base::test::ScopedFeatureList scoped_feature_list(
      kThrottleFormInputAccessorySuggestionRefresh);

  CaptureAccessorySuggestions();
  FormActivityParams params =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  NSMutableArray<FormSuggestionsReadyCompletion>* suggestions_completions =
      SetUpProviderWithPendingSuggestionQueries(params);

  // Register a form activity so `_hasLastSeenParams` is set, and return empty
  // suggestions initially so `_suggestionsHaveBeenShown` remains `NO`.
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         params);
  ASSERT_EQ(suggestions_completions.count, 1ul);
  suggestions_completions[0](@[], provider_);
  EXPECT_EQ(received_suggestions_.count, 0u);

  // Even though `suggestionsEnabled` is `YES` by default, calling
  // `setSuggestionsEnabled:YES` must refresh suggestions because no
  // suggestions have been shown yet.
  [mediator_ setSuggestionsEnabled:YES];
  ASSERT_EQ(suggestions_completions.count, 2ul);

  // Deliver non-empty suggestions so `_suggestionsHaveBeenShown` becomes `YES`.
  NSArray<FormSuggestion*>* suggestions =
      @[ CreateFormSuggestion(kTestSuggestionValue) ];
  suggestions_completions[1](suggestions, provider_);
  EXPECT_EQ(received_suggestions_.count, 1u);

  // Calling `setSuggestionsEnabled:YES` again while `suggestionsEnabled` is
  // already `YES` and suggestions have been shown should now be throttled.
  [mediator_ setSuggestionsEnabled:YES];
  EXPECT_EQ(suggestions_completions.count, 2ul);

  // Disabling and re-enabling suggestions should still trigger a refresh.
  [mediator_ setSuggestionsEnabled:NO];
  [mediator_ setSuggestionsEnabled:YES];
  EXPECT_EQ(suggestions_completions.count, 3ul);
}

// Tests that `form_changed` events do not deactivate the input accessory view.
TEST_F(FormInputAccessoryMediatorTest,
       FormActivityFormChangedDoesNotDeactivateAccessoryView) {
  FormActivityParams focus_params =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         focus_params);
  EXPECT_TRUE(mediator_.inputAccessoryViewActive);

  FormActivityParams form_changed_params;
  form_changed_params.type = FormActivityParams::ActivityType::kFormChanged;
  form_changed_params.field_type = FormActivityParams::FieldType::kUnknown;
  form_changed_params.input_missing = false;
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         form_changed_params);

  EXPECT_TRUE(mediator_.inputAccessoryViewActive);
}

// Tests that focusing a text field reloads first responder input views if the
// accessory view was previously deactivated (even when `_lastSeenParams`
// already had a keyboard-triggering field type).
TEST_F(FormInputAccessoryMediatorTest,
       SubsequentFocusAfterInactiveAccessoryViewReloadsInputViews) {
  FormActivityParams focus_params =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         focus_params);
  EXPECT_TRUE(mediator_.inputAccessoryViewActive);

  // Register an incomplete activity that deactivates the accessory view without
  // resetting `_lastSeenParams`.
  FormActivityParams missing_input_params = focus_params;
  missing_input_params.input_missing = true;
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         missing_input_params);
  EXPECT_FALSE(mediator_.inputAccessoryViewActive);

  // Focusing another text field should reactivate the accessory view and reload
  // the first responder's input views.
  FormInputAccessoryMediator* mock_mediator = OCMPartialMock(mediator_);
  OCMExpect([mock_mediator reloadFirstResponderInputViews]);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         focus_params);
  EXPECT_TRUE(mediator_.inputAccessoryViewActive);
  EXPECT_OCMOCK_VERIFY((id)mock_mediator);
}

// Tests that accessory navigation actions safely no-op after the sole active
// `WebState` is closed and destroyed.
TEST_F(FormInputAccessoryMediatorTest,
       NavigationActionsAfterClosingActiveWebState) {
  id<FormInputAccessoryViewDelegate> delegate = GetNavigationDelegate();

  test_form_activity_tab_helper_->FormActivityRegistered(
      main_frame_.get(),
      CreateFormActivityParams(FormActivityParams::FieldType::kText));

  // Closing the sole active WebState triggers `updateWithNewWebState:nullptr`
  // and frees the WebState.
  CloseActiveWebState();

  [delegate fromInputAccessoryViewDidTapOmniboxTypingShield:nil];
  [delegate formInputAccessoryViewDidTapCloseButton:nil];
  [delegate formInputAccessoryViewDidTapNextButton:nil];
  [delegate formInputAccessoryViewDidTapPreviousButton:nil];
}

// Tests that detaching the active `WebState` clears the navigation handler's
// reference even while the `WebState` remains alive.
TEST_F(FormInputAccessoryMediatorTest,
       NavigationActionsAfterDetachingActiveWebState) {
  id<FormInputAccessoryViewDelegate> delegate = GetNavigationDelegate();

  id mock_view = OCMClassMock([UIView class]);
  GetActiveFakeWebState()->SetView(mock_view);

  std::unique_ptr<web::WebState> detached_web_state = DetachActiveWebState();
  ASSERT_TRUE(detached_web_state);

  [[mock_view reject] endEditing:YES];
  [delegate fromInputAccessoryViewDidTapOmniboxTypingShield:nil];
  [delegate formInputAccessoryViewDidTapCloseButton:nil];
  EXPECT_OCMOCK_VERIFY(mock_view);
}

// Tests that `disconnect` clears the navigation handler's `WebState` reference.
TEST_F(FormInputAccessoryMediatorTest, NavigationActionsAfterDisconnect) {
  id<FormInputAccessoryViewDelegate> delegate = GetNavigationDelegate();

  id mock_view = OCMClassMock([UIView class]);
  GetActiveFakeWebState()->SetView(mock_view);

  [mediator_ disconnect];

  [[mock_view reject] endEditing:YES];
  [delegate fromInputAccessoryViewDidTapOmniboxTypingShield:nil];
  [delegate formInputAccessoryViewDidTapCloseButton:nil];
  EXPECT_OCMOCK_VERIFY(mock_view);

  // Also verify no use-after-free once the WebState is destroyed after
  // disconnect.
  CloseActiveWebState();
  [delegate fromInputAccessoryViewDidTapOmniboxTypingShield:nil];
  [delegate formInputAccessoryViewDidTapCloseButton:nil];
  [delegate formInputAccessoryViewDidTapNextButton:nil];
  [delegate formInputAccessoryViewDidTapPreviousButton:nil];
}

// Tests that accessory navigation actions safely no-op after the observed
// `WebState` is destroyed directly via `webStateDestroyed:`.
TEST_F(FormInputAccessoryMediatorTest,
       NavigationActionsAfterWebStateDestroyed) {
  id<FormInputAccessoryViewDelegate> delegate = GetNavigationDelegate();

  auto standalone_web_state = std::make_unique<web::FakeWebState>();
  id mock_view = OCMClassMock([UIView class]);
  standalone_web_state->SetView(mock_view);
  [mediator_ injectWebState:standalone_web_state.get()];

  // Confirm the injected WebState is wired into the navigation handler before
  // destroying it.
  OCMExpect([mock_view endEditing:YES]);
  [delegate fromInputAccessoryViewDidTapOmniboxTypingShield:nil];
  EXPECT_OCMOCK_VERIFY(mock_view);

  // Destroying the injected WebState triggers `webStateDestroyed:` ->
  // `detachFromWebState`.
  standalone_web_state.reset();

  [delegate fromInputAccessoryViewDidTapOmniboxTypingShield:nil];
  [delegate formInputAccessoryViewDidTapCloseButton:nil];
  [delegate formInputAccessoryViewDidTapNextButton:nil];
  [delegate formInputAccessoryViewDidTapPreviousButton:nil];
}

// Tests that switching to another active `WebState` updates the navigation
// handler to target the newly active `WebState` instead of the previous one.
TEST_F(FormInputAccessoryMediatorTest,
       NavigationActionsAfterSwitchingActiveWebState) {
  id<FormInputAccessoryViewDelegate> delegate = GetNavigationDelegate();

  id previous_mock_view = OCMClassMock([UIView class]);
  GetActiveFakeWebState()->SetView(previous_mock_view);

  auto new_web_state = std::make_unique<web::FakeWebState>();
  new_web_state->SetBrowserState(profile_.get());
  new_web_state->SetWebFramesManager(
      ContentWorldForAutofillJavascriptFeatures(),
      std::make_unique<web::FakeWebFramesManager>());
  AutofillBottomSheetTabHelper::CreateForWebState(new_web_state.get());
  id new_mock_view = OCMClassMock([UIView class]);
  new_web_state->SetView(new_mock_view);

  // Inserting and activating a second WebState triggers
  // `updateWithNewWebState:`, which detaches from the previous WebState and
  // re-points `formNavigationHandler` to the new one.
  web_state_list_.InsertWebState(
      std::move(new_web_state),
      WebStateList::InsertionParams::Automatic().Activate());

  [[previous_mock_view reject] endEditing:YES];
  OCMExpect([new_mock_view endEditing:YES]);
  [delegate fromInputAccessoryViewDidTapOmniboxTypingShield:nil];
  EXPECT_OCMOCK_VERIFY(previous_mock_view);
  EXPECT_OCMOCK_VERIFY(new_mock_view);

  OCMExpect([new_mock_view endEditing:YES]);
  [delegate formInputAccessoryViewDidTapCloseButton:nil];
  EXPECT_OCMOCK_VERIFY(previous_mock_view);
  EXPECT_OCMOCK_VERIFY(new_mock_view);
}
