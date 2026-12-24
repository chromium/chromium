// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/form_input_accessory/coordinator/form_input_accessory_mediator.h"

#import <UIKit/UIKit.h>

#import <optional>
#import <string>

#import "base/apple/foundation_util.h"
#import "base/apple/scoped_nsautorelease_pool.h"
#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/ios/block_types.h"
#import "base/memory/stack_allocated.h"
#import "base/strings/string_util.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/time/time.h"
#import "components/autofill/core/browser/data_manager/test_personal_data_manager.h"
#import "components/autofill/core/browser/filling/filling_product.h"
#import "components/autofill/core/browser/metrics/autofill_metrics.h"
#import "components/autofill/core/browser/suggestions/suggestion.h"
#import "components/autofill/core/browser/suggestions/suggestion_hiding_reason.h"
#import "components/autofill/core/browser/test_utils/autofill_test_util.h"
#import "components/autofill/core/browser/ui/mock_autofill_suggestion_delegate.h"
#import "components/autofill/core/common/unique_ids.h"
#import "components/autofill/ios/browser/autofill_agent.h"
#import "components/autofill/ios/browser/autofill_suggestion_controller_ios.h"
#import "components/autofill/ios/browser/autofill_util.h"
#import "components/autofill/ios/browser/form_suggestion.h"
#import "components/autofill/ios/browser/form_suggestion_provider.h"
#import "components/autofill/ios/browser/suggestion_controller_java_script_feature.h"
#import "components/autofill/ios/common/features.h"
#import "components/autofill/ios/common/javascript_feature_util.h"
#import "components/autofill/ios/form_util/form_activity_params.h"
#import "components/autofill/ios/form_util/test_form_activity_tab_helper.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/password_manager/core/browser/password_string.h"
#import "components/password_manager/core/browser/ui/credential_ui_entry.h"
#import "components/test/ios/test_utils.h"
#import "ios/chrome/browser/autofill/form_input_accessory/coordinator/form_input_accessory_mediator_handler.h"
#import "ios/chrome/browser/autofill/form_input_accessory/coordinator/form_suggestion_early_tap_guard.h"
#import "ios/chrome/browser/autofill/form_input_accessory/ui/form_input_accessory_consumer.h"
#import "ios/chrome/browser/autofill/model/autofill_tab_helper.h"
#import "ios/chrome/browser/autofill/model/bottom_sheet/autofill_bottom_sheet_observer_bridge.h"
#import "ios/chrome/browser/autofill/model/bottom_sheet/autofill_bottom_sheet_tab_helper.h"
#import "ios/chrome/browser/autofill/model/features.h"
#import "ios/chrome/browser/autofill/model/form_input_accessory_view_handler.h"
#import "ios/chrome/browser/autofill/model/form_input_suggestions_provider.h"
#import "ios/chrome/browser/autofill/ui_bundled/chrome_autofill_client_ios.h"
#import "ios/chrome/browser/infobars/model/infobar_manager_impl.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/passwords/model/password_tab_helper.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/test/fake_web_state_list_delegate.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/common/ui/elements/form_input_accessory_view.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/testing/scoped_block_swizzler.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/js_test_util.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/device_form_factor.h"

// Category exposing protocol conformance of `FormInputAccessoryMediator` for
// unit tests.
@interface FormInputAccessoryMediator (Testing) <AutofillBottomSheetObserving>
@end

using autofill::FieldGlobalId;
using autofill::FieldRendererId;
using autofill::FormActivityParams;

namespace {

constexpr char kTestUrl[] = "http://foo.com";
constexpr FieldRendererId kFocusedFieldId(1);
constexpr FieldRendererId kOtherFieldId(2);

FormActivityParams CreateFormActivityParams(
    FormActivityParams::FieldType field_type) {
  FormActivityParams params;
  params.form_name = "form";
  params.field_identifier = "field_id";
  params.field_type = field_type;
  params.type = FormActivityParams::ActivityType::kFocus;
  params.value = "value";
  params.input_missing = false;
  params.has_user_gesture = true;
  return params;
}

// Posts a `UIKeyboardWillShowNotification`, which re-renders the accessory.
void PostKeyboardWillShowNotifications() {
  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIKeyboardWillShowNotification
                    object:nil];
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

// Test responder that invokes a callback and counts `reloadInputViews` calls.
@interface TestReloadingResponderView : UIView
@property(nonatomic, copy) ProceduralBlock onReloadInputViews;
@property(nonatomic, assign) int reloadCount;
@end

@implementation TestReloadingResponderView

- (BOOL)canBecomeFirstResponder {
  return YES;
}

- (void)reloadInputViews {
  self.reloadCount++;
  if (self.onReloadInputViews) {
    self.onReloadInputViews();
  }
  [super reloadInputViews];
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
    pool_.emplace();

    web::test::OverrideJavaScriptFeatures(
        profile_.get(),
        {autofill::SuggestionControllerJavaScriptFeature::GetInstance()});

    InsertAndActivateWebState(std::move(test_web_state_));
    main_frame_ = web::FakeWebFrame::CreateMainWebFrame(GURL(kTestUrl));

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
    if (autofill_agent_mock_) {
      EXPECT_OCMOCK_VERIFY(autofill_agent_mock_);
      [autofill_agent_mock_ stopMocking];
      autofill_agent_mock_ = nil;
    }
    if (mock_mediator_) {
      EXPECT_OCMOCK_VERIFY(mock_mediator_);
      [mock_mediator_ stopMocking];
      mock_mediator_ = nil;
    }
    [mediator_ disconnect];
    EXPECT_OCMOCK_VERIFY(consumer_);
    EXPECT_OCMOCK_VERIFY(handler_);
    pool_.reset();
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
    FormActivityParams expected_params = params;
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
        .ignoringNonObjectArgs()
        .andCompareObjectAtIndex(expected_params, 0);
    OCMStub([provider_ mainFillingProduct])
        .andReturn(autofill::FillingProduct::kAutocomplete);
    return completions;
  }

  void SetUpProviderRejectingSuggestionQueries() {
    provider_ = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
    [mediator_ injectProvider:provider_];
    [[[provider_ reject] ignoringNonObjectArgs]
        retrieveSuggestionsForForm:FormActivityParams()
                          webState:nullptr
          accessoryViewUpdateBlock:[OCMArg any]];
  }

  FormSuggestion* CreateAutocompleteSuggestion(
      const FormActivityParams& params) {
    if (!suggestion_provider_) {
      suggestion_provider_ = [[TestFormSuggestionProvider alloc] init];
      [suggestion_provider_
          setType:SuggestionProviderType::SuggestionProviderTypeUnknown];
      [suggestion_provider_
          setMainFillingProduct:autofill::FillingProduct::kAutocomplete];
    }
    return [FormSuggestion copy:CreateFormSuggestion(kTestSuggestionValue)
                   andSetParams:params
                       provider:suggestion_provider_];
  }

  // Configures `web_state` with common test dependencies and marks it visible.
  void ConfigureWebState(web::FakeWebState* web_state) {
    web_state->SetBrowserState(profile_.get());
    web_state->SetCurrentURL(GURL(kTestUrl));
    web::ContentWorld content_world =
        ContentWorldForAutofillJavascriptFeatures();
    web_state->SetWebFramesManager(
        content_world, std::make_unique<web::FakeWebFramesManager>());
    if (content_world != web::ContentWorld::kPageContentWorld) {
      web_state->SetWebFramesManager(
          web::ContentWorld::kPageContentWorld,
          std::make_unique<web::FakeWebFramesManager>());
    }
    if (content_world != web::ContentWorld::kIsolatedWorld) {
      web_state->SetWebFramesManager(
          web::ContentWorld::kIsolatedWorld,
          std::make_unique<web::FakeWebFramesManager>());
    }
    web_state->SetNavigationManager(
        std::make_unique<web::FakeNavigationManager>());
    ActorTabHelper::CreateForWebState(web_state);
    AutofillBottomSheetTabHelper::CreateForWebState(web_state);
    web_state->WasShown();
  }

  // Configures `web_state` with common test dependencies, marks it visible,
  // and activates it in `web_state_list_`.
  void InsertAndActivateWebState(std::unique_ptr<web::FakeWebState> web_state) {
    ConfigureWebState(web_state.get());
    web_state_list_.InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate());
  }

  // Attaches `AutofillTabHelper` (and its required `InfoBarManagerImpl`) to
  // `web_state` and returns its Autofill client.
  autofill::ChromeAutofillClientIOS* AttachAutofillClient(
      web::WebState* web_state) {
    InfoBarManagerImpl::CreateForWebState(web_state);
    AutofillTabHelper::CreateForWebState(web_state);
    return AutofillTabHelper::FromWebState(web_state)->chrome_autofill_client();
  }

  // Enables the BAM suggestion flow (Stage 1) in `scoped_feature_list_`.
  void EnableBAMSuggestionFlow() {
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        kAutofillSuggestionPipelineIOS,
        {{kAutofillSuggestionPipelineStageParamName, "1"}});
  }

  // Creates the `AutofillTabHelper` of the active WebState and binds the
  // mediator to its suggestion controller. Returns the Autofill client.
  autofill::ChromeAutofillClientIOS* SetUpSuggestionController() {
    // Accepting a pushed suggestion closes the keyboard, which the real
    // `FormInputAccessoryViewHandler` can't do without a keyboard view.
    [mediator_
        injectFormNavigationHandler:OCMClassMock(
                                        [FormInputAccessoryViewHandler class])];
    web::FakeWebState* web_state = GetActiveFakeWebState();
    autofill::ChromeAutofillClientIOS* client = AttachAutofillClient(web_state);
    [mediator_ injectWebState:web_state];
    client->suggestion_controller().SetDisableThresholdForTesting(true);
    return client;
  }

  // Captures completions armed on the active WebState's `AutofillAgent` so
  // tests can verify deferred JS fill completion and `nil`-clearing on
  // rejection.
  void CapturePendingSuggestionHandledCompletion() {
    AutofillAgent* autofill_agent = base::apple::ObjCCastStrict<AutofillAgent>(
        AutofillTabHelper::FromWebState(GetActiveFakeWebState())
            ->GetSuggestionProvider());
    autofill_agent_mock_ = OCMPartialMock(autofill_agent);
    OCMStub([autofill_agent_mock_
                setPendingSuggestionHandledCompletion:[OCMArg any]])
        .andDo(^(NSInvocation* invocation) {
          __unsafe_unretained SuggestionHandledCompletion block = nil;
          [invocation getArgument:&block atIndex:2];
          pending_suggestion_handled_completion_ = [block copy];
        });
  }

  // Returns the params of a focus on the text field `field_id` of the main
  // frame.
  FormActivityParams CreateFocusParams(FieldRendererId field_id) {
    FormActivityParams params =
        CreateFormActivityParams(FormActivityParams::FieldType::kText);
    params.frame_id = web::kMainFakeFrameId;
    params.field_renderer_id = field_id;
    return params;
  }

  // Registers a focus on the text field `field_id` of the main frame of the
  // active WebState.
  void FocusField(FieldRendererId field_id) {
    autofill::TestFormActivityTabHelper(GetActiveFakeWebState())
        .FormActivityRegistered(main_frame_.get(), CreateFocusParams(field_id));
  }

  // Pushes `suggestions` to `client` for the main frame field `field_id`, as
  // `BrowserAutofillManager` does.
  void PushSuggestions(autofill::ChromeAutofillClientIOS* client,
                       FieldRendererId field_id,
                       std::vector<autofill::Suggestion> suggestions) {
    autofill::AutofillClient::PopupOpenArgs open_args;
    open_args.field_id = FieldGlobalId(
        autofill::LocalFrameToken(
            *autofill::DeserializeJavaScriptFrameId(web::kMainFakeFrameId)),
        field_id);
    open_args.suggestions = std::move(suggestions);
    client->ShowAutofillSuggestions(open_args,
                                    suggestion_delegate_.GetWeakPtr());
  }

  // Inserts and activates a new visible WebState with an `AutofillTabHelper`.
  web::FakeWebState* InsertAndActivateWebStateWithAutofill() {
    auto web_state = std::make_unique<web::FakeWebState>();
    web::FakeWebState* web_state_ptr = web_state.get();
    ConfigureWebState(web_state_ptr);
    AttachAutofillClient(web_state_ptr);
    web_state_list_.InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate());
    return web_state_ptr;
  }
  web::FakeWebState* GetActiveFakeWebState() {
    return static_cast<web::FakeWebState*>(web_state_list_.GetActiveWebState());
  }

  web::FakeWebFrame* AddWebFrame(std::unique_ptr<web::FakeWebFrame> frame) {
    frame->set_browser_state(profile_.get());
    web::FakeWebFrame* frame_ptr = frame.get();
    static_cast<web::FakeWebFramesManager*>(
        GetActiveFakeWebState()->GetWebFramesManager(
            ContentWorldForAutofillJavascriptFeatures()))
        ->AddWebFrame(std::move(frame));
    return frame_ptr;
  }

  id<FormInputAccessoryViewDelegate> GetNavigationDelegate() {
    EXPECT_TRUE([mediator_
        conformsToProtocol:@protocol(FormInputAccessoryViewDelegate)]);
    return static_cast<id<FormInputAccessoryViewDelegate>>(mediator_);
  }

  id<AutofillBottomSheetObserving> GetBottomSheetObserver() {
    EXPECT_TRUE(
        [mediator_ conformsToProtocol:@protocol(AutofillBottomSheetObserving)]);
    return static_cast<id<AutofillBottomSheetObserving>>(mediator_);
  }

  FormInputAccessoryMediator* PartialMockMediator() {
    if (!mock_mediator_) {
      mock_mediator_ = OCMPartialMock(mediator_);
    }
    return mock_mediator_;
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

  base::test::ScopedFeatureList scoped_feature_list_;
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
  id mock_mediator_ = nil;
  id autofill_agent_mock_ = nil;
  SuggestionHandledCompletion pending_suggestion_handled_completion_ = nil;
  TestFormSuggestionProvider* suggestion_provider_ = nil;
  NSArray<FormSuggestion*>* received_suggestions_ = nil;
  std::optional<autofill::TestFormActivityTabHelper>
      test_form_activity_tab_helper_;
  std::unique_ptr<autofill::TestPersonalDataManager> personal_data_manager_;
  FormInputAccessoryMediator* mediator_;
  testing::NiceMock<autofill::MockAutofillSuggestionDelegate>
      suggestion_delegate_;
  // Drained in `TearDown()` so autoreleased objects are released before the
  // WebStates and profile they reference are destroyed.
  STACK_ALLOCATED_IGNORE("https://crbug.com/1424190")
  std::optional<base::apple::ScopedNSAutoreleasePool> pool_;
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
  EXPECT_OCMOCK_VERIFY(handler_);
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
  EXPECT_OCMOCK_VERIFY(consumer_);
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

// Tests that non-focus events (blur, change, form_changed, unknown) from a
// cross-origin iframe do not overwrite the navigation target frame, mutate
// accessory UI state, or query suggestions.
TEST_F(FormInputAccessoryMediatorTest,
       CrossOriginNonFocusEventsDoNotRedirectNavigation) {
  web::FakeWebFrame* main_frame_ptr = AddWebFrame(
      web::FakeWebFrame::CreateMainWebFrame(GURL("https://victim.example")));
  web::FakeWebFrame* child_frame_ptr = AddWebFrame(
      web::FakeWebFrame::CreateChildWebFrame(GURL("https://attacker.example")));

  provider_ = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectProvider:provider_];

  FormActivityParams focus_params =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  focus_params.frame_id = main_frame_ptr->GetFrameId();
  focus_params.form_renderer_id = autofill::FormRendererId(1);
  focus_params.field_renderer_id = autofill::FieldRendererId(2);
  OCMExpect([provider_ retrieveSuggestionsForForm:focus_params
                                         webState:GetActiveFakeWebState()
                         accessoryViewUpdateBlock:[OCMArg any]]);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_ptr,
                                                         focus_params);
  EXPECT_OCMOCK_VERIFY(provider_);
  ASSERT_TRUE(mediator_.inputAccessoryViewActive);

  [[handler_ reject] resetFormInputView];
  [[consumer_ reject] showNavigationButtons];
  [[consumer_ reject] setContentEditable:YES];
  [[[provider_ reject] ignoringNonObjectArgs]
      retrieveSuggestionsForForm:FormActivityParams()
                        webState:nullptr
        accessoryViewUpdateBlock:[OCMArg any]];

  base::HistogramTester histogram_tester;
  for (FormActivityParams::ActivityType type : {
           FormActivityParams::ActivityType::kBlur,
           FormActivityParams::ActivityType::kChange,
           FormActivityParams::ActivityType::kFormChanged,
           FormActivityParams::ActivityType::kUnknown,
       }) {
    for (bool has_user_gesture : {false, true}) {
      for (FormActivityParams::FieldType field_type : {
               FormActivityParams::FieldType::kText,
               FormActivityParams::FieldType::kSelectOne,
               FormActivityParams::FieldType::kContentEditable,
           }) {
        FormActivityParams attacker_params =
            CreateFormActivityParams(field_type);
        attacker_params.frame_id = child_frame_ptr->GetFrameId();
        attacker_params.type = type;
        attacker_params.has_user_gesture = has_user_gesture;
        test_form_activity_tab_helper_->FormActivityRegistered(child_frame_ptr,
                                                               attacker_params);
      }
    }
  }

  EXPECT_TRUE(mediator_.inputAccessoryViewActive);
  EXPECT_OCMOCK_VERIFY(provider_);
  histogram_tester.ExpectTotalCount(
      autofill::kFormInputAccessoryActivityOutcomeHistogram, 0);

  id<FormInputAccessoryViewDelegate> delegate = GetNavigationDelegate();
  [delegate formInputAccessoryViewDidTapNextButton:nil];
  [delegate formInputAccessoryViewDidTapPreviousButton:nil];

  ASSERT_EQ(2u, main_frame_ptr->GetJavaScriptCallHistory().size());
  EXPECT_NE(
      main_frame_ptr->GetJavaScriptCallHistory()[0].find(u"selectNextElement"),
      std::u16string::npos);
  EXPECT_NE(main_frame_ptr->GetJavaScriptCallHistory()[1].find(
                u"selectPreviousElement"),
            std::u16string::npos);
  EXPECT_TRUE(child_frame_ptr->GetJavaScriptCallHistory().empty());
}

// Tests that synthetic (untrusted) focus events from a cross-origin iframe do
// not overwrite the navigation target frame, mutate UI state, or trigger
// suggestion retrieval.
TEST_F(FormInputAccessoryMediatorTest,
       SyntheticUntrustedFocusDoesNotRedirectNavigation) {
  web::FakeWebFrame* main_frame_ptr = AddWebFrame(
      web::FakeWebFrame::CreateMainWebFrame(GURL("https://victim.example")));
  web::FakeWebFrame* child_frame_ptr = AddWebFrame(
      web::FakeWebFrame::CreateChildWebFrame(GURL("https://attacker.example")));

  provider_ = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectProvider:provider_];

  FormActivityParams focus_params =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  focus_params.frame_id = main_frame_ptr->GetFrameId();
  OCMExpect([provider_ retrieveSuggestionsForForm:focus_params
                                         webState:GetActiveFakeWebState()
                         accessoryViewUpdateBlock:[OCMArg any]]);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_ptr,
                                                         focus_params);
  EXPECT_OCMOCK_VERIFY(provider_);

  [[handler_ reject] resetFormInputView];
  [[consumer_ reject] showNavigationButtons];
  [[consumer_ reject] setContentEditable:YES];
  [[[provider_ reject] ignoringNonObjectArgs]
      retrieveSuggestionsForForm:FormActivityParams()
                        webState:nullptr
        accessoryViewUpdateBlock:[OCMArg any]];

  base::HistogramTester histogram_tester;
  for (FormActivityParams::FieldType field_type : {
           FormActivityParams::FieldType::kText,
           FormActivityParams::FieldType::kSelectOne,
           FormActivityParams::FieldType::kContentEditable,
       }) {
    FormActivityParams synthetic_focus = CreateFormActivityParams(field_type);
    synthetic_focus.frame_id = child_frame_ptr->GetFrameId();
    synthetic_focus.has_user_gesture = false;
    test_form_activity_tab_helper_->FormActivityRegistered(child_frame_ptr,
                                                           synthetic_focus);
  }
  EXPECT_OCMOCK_VERIFY(provider_);
  EXPECT_TRUE(mediator_.inputAccessoryViewActive);
  histogram_tester.ExpectUniqueSample(
      autofill::kFormInputAccessoryActivityOutcomeHistogram,
      autofill::FormInputAccessoryActivityOutcome::kUntrustedFocus, 3);

  [GetNavigationDelegate() formInputAccessoryViewDidTapNextButton:nil];
  EXPECT_EQ(1u, main_frame_ptr->GetJavaScriptCallHistory().size());
  EXPECT_TRUE(child_frame_ptr->GetJavaScriptCallHistory().empty());
}

// Tests that typing events (`input` and `keyup`) from another frame, untrusted
// typing for another field in the focused frame, typing with a null
// `field_renderer_id`, or typing with `input_missing` are ignored and do not
// redirect navigation, deactivate the accessory view, or query suggestions.
TEST_F(FormInputAccessoryMediatorTest,
       UnfocusedTypingEventsDoNotRedirectNavigationOrQuerySuggestions) {
  web::FakeWebFrame* main_frame_ptr = AddWebFrame(
      web::FakeWebFrame::CreateMainWebFrame(GURL("https://victim.example")));
  web::FakeWebFrame* child_frame_ptr = AddWebFrame(
      web::FakeWebFrame::CreateChildWebFrame(GURL("https://attacker.example")));

  provider_ = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectProvider:provider_];

  FormActivityParams focus_params =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  focus_params.frame_id = main_frame_ptr->GetFrameId();
  focus_params.form_renderer_id = autofill::FormRendererId(1);
  focus_params.field_renderer_id = autofill::FieldRendererId(2);
  OCMExpect([provider_ retrieveSuggestionsForForm:focus_params
                                         webState:GetActiveFakeWebState()
                         accessoryViewUpdateBlock:[OCMArg any]]);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_ptr,
                                                         focus_params);
  EXPECT_OCMOCK_VERIFY(provider_);

  [[handler_ reject] resetFormInputView];
  [[[provider_ reject] ignoringNonObjectArgs]
      retrieveSuggestionsForForm:FormActivityParams()
                        webState:nullptr
        accessoryViewUpdateBlock:[OCMArg any]];

  base::HistogramTester histogram_tester;
  for (FormActivityParams::ActivityType type : {
           FormActivityParams::ActivityType::kInput,
           FormActivityParams::ActivityType::kKeyUp,
       }) {
    for (bool has_user_gesture : {false, true}) {
      // Typing events from a cross-origin iframe (even with
      // `has_user_gesture`).
      FormActivityParams child_typing = focus_params;
      child_typing.frame_id = child_frame_ptr->GetFrameId();
      child_typing.type = type;
      child_typing.has_user_gesture = has_user_gesture;
      test_form_activity_tab_helper_->FormActivityRegistered(child_frame_ptr,
                                                             child_typing);

      // Typing events targeting a `<form>` carry a null `field_renderer_id`.
      FormActivityParams null_field_typing = focus_params;
      null_field_typing.field_renderer_id = autofill::FieldRendererId();
      null_field_typing.type = type;
      null_field_typing.has_user_gesture = has_user_gesture;
      test_form_activity_tab_helper_->FormActivityRegistered(main_frame_ptr,
                                                             null_field_typing);

      // Incomplete typing events on the focused field must not deactivate the
      // accessory view.
      FormActivityParams missing_input_typing = focus_params;
      missing_input_typing.input_missing = true;
      missing_input_typing.type = type;
      missing_input_typing.has_user_gesture = has_user_gesture;
      test_form_activity_tab_helper_->FormActivityRegistered(
          main_frame_ptr, missing_input_typing);
    }

    // Untrusted typing events from another form/field in the focused frame.
    FormActivityParams other_form_typing = focus_params;
    other_form_typing.form_renderer_id = autofill::FormRendererId(99);
    other_form_typing.field_renderer_id = autofill::FieldRendererId(98);
    other_form_typing.type = type;
    other_form_typing.has_user_gesture = false;
    test_form_activity_tab_helper_->FormActivityRegistered(main_frame_ptr,
                                                           other_form_typing);

    FormActivityParams other_field_typing = focus_params;
    other_field_typing.field_renderer_id = autofill::FieldRendererId(99);
    other_field_typing.type = type;
    other_field_typing.has_user_gesture = false;
    test_form_activity_tab_helper_->FormActivityRegistered(main_frame_ptr,
                                                           other_field_typing);
  }
  EXPECT_TRUE(mediator_.inputAccessoryViewActive);
  EXPECT_OCMOCK_VERIFY(provider_);
  histogram_tester.ExpectBucketCount(
      autofill::kFormInputAccessoryActivityOutcomeHistogram,
      autofill::FormInputAccessoryActivityOutcome::kTypingFromOtherFrame, 4);
  histogram_tester.ExpectBucketCount(
      autofill::kFormInputAccessoryActivityOutcomeHistogram,
      autofill::FormInputAccessoryActivityOutcome::kTypingWithNullFieldId, 4);
  histogram_tester.ExpectBucketCount(
      autofill::kFormInputAccessoryActivityOutcomeHistogram,
      autofill::FormInputAccessoryActivityOutcome::
          kTypingForOtherFieldInFocusedFrame,
      4);
  histogram_tester.ExpectTotalCount(
      autofill::kFormInputAccessoryActivityOutcomeHistogram, 12);

  [GetNavigationDelegate() formInputAccessoryViewDidTapNextButton:nil];
  EXPECT_EQ(1u, main_frame_ptr->GetJavaScriptCallHistory().size());
  EXPECT_TRUE(child_frame_ptr->GetJavaScriptCallHistory().empty());
}

// Tests that trusted typing events (`input` and `keyup`) within the already
// focused frame update `_focusedField` and query suggestions.
TEST_F(FormInputAccessoryMediatorTest,
       TrustedSameFrameTypingUpdatesFocusedField) {
  web::FakeWebFrame* main_frame_ptr = AddWebFrame(
      web::FakeWebFrame::CreateMainWebFrame(GURL("https://victim.example")));
  web::FakeWebFrame* child_frame_ptr = AddWebFrame(
      web::FakeWebFrame::CreateChildWebFrame(GURL("https://child.example")));

  provider_ = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectProvider:provider_];

  base::HistogramTester histogram_tester;

  FormActivityParams main_focus =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  main_focus.frame_id = main_frame_ptr->GetFrameId();
  main_focus.field_renderer_id = autofill::FieldRendererId(2);
  OCMExpect([provider_ retrieveSuggestionsForForm:main_focus
                                         webState:GetActiveFakeWebState()
                         accessoryViewUpdateBlock:[OCMArg any]]);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_ptr,
                                                         main_focus);

  // Trusted `input` on another field in the focused main frame updates
  // `_focusedField`.
  FormActivityParams other_main_input = main_focus;
  other_main_input.field_renderer_id = autofill::FieldRendererId(99);
  other_main_input.type = FormActivityParams::ActivityType::kInput;
  other_main_input.has_user_gesture = true;
  OCMExpect([provider_ retrieveSuggestionsForForm:other_main_input
                                         webState:GetActiveFakeWebState()
                         accessoryViewUpdateBlock:[OCMArg any]]);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_ptr,
                                                         other_main_input);

  // Subsequent untrusted `keyup` on field 99 now matches `_focusedField`.
  FormActivityParams matching_keyup = other_main_input;
  matching_keyup.type = FormActivityParams::ActivityType::kKeyUp;
  matching_keyup.has_user_gesture = false;
  OCMExpect([provider_ retrieveSuggestionsForForm:matching_keyup
                                         webState:GetActiveFakeWebState()
                         accessoryViewUpdateBlock:[OCMArg any]]);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_ptr,
                                                         matching_keyup);

  // Focus a field in a subframe, then verify trusted `input` on another field
  // in that same subframe also updates `_focusedField`.
  FormActivityParams child_focus =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  child_focus.frame_id = child_frame_ptr->GetFrameId();
  child_focus.field_renderer_id = autofill::FieldRendererId(10);
  OCMExpect([provider_ retrieveSuggestionsForForm:child_focus
                                         webState:GetActiveFakeWebState()
                         accessoryViewUpdateBlock:[OCMArg any]]);
  test_form_activity_tab_helper_->FormActivityRegistered(child_frame_ptr,
                                                         child_focus);

  FormActivityParams other_child_input = child_focus;
  other_child_input.field_renderer_id = autofill::FieldRendererId(20);
  other_child_input.type = FormActivityParams::ActivityType::kInput;
  other_child_input.has_user_gesture = true;
  OCMExpect([provider_ retrieveSuggestionsForForm:other_child_input
                                         webState:GetActiveFakeWebState()
                         accessoryViewUpdateBlock:[OCMArg any]]);
  test_form_activity_tab_helper_->FormActivityRegistered(child_frame_ptr,
                                                         other_child_input);

  EXPECT_OCMOCK_VERIFY(provider_);
  histogram_tester.ExpectBucketCount(
      autofill::kFormInputAccessoryActivityOutcomeHistogram,
      autofill::FormInputAccessoryActivityOutcome::kAcceptedFocus, 2);
  histogram_tester.ExpectBucketCount(
      autofill::kFormInputAccessoryActivityOutcomeHistogram,
      autofill::FormInputAccessoryActivityOutcome::kAcceptedTypingMatchedField,
      1);
  histogram_tester.ExpectBucketCount(
      autofill::kFormInputAccessoryActivityOutcomeHistogram,
      autofill::FormInputAccessoryActivityOutcome::kAcceptedTypingUpdatedFocus,
      2);
  histogram_tester.ExpectTotalCount(
      autofill::kFormInputAccessoryActivityOutcomeHistogram, 5);
}

// Tests that after a reset clears `_focusedField`, trusted `keyup` in any
// frame and trusted `input` in the main frame recover suggestions and
// navigation, whereas subframe `input` and untrusted typing cannot claim an
// empty `_focusedField`.
TEST_F(FormInputAccessoryMediatorTest,
       TrustedTypingRecoversAfterResetAndBlocksSubframeInputPreClaim) {
  web::FakeWebFrame* main_frame_ptr = AddWebFrame(
      web::FakeWebFrame::CreateMainWebFrame(GURL("https://victim.example")));
  web::FakeWebFrame* child_frame_ptr = AddWebFrame(
      web::FakeWebFrame::CreateChildWebFrame(GURL("https://attacker.example")));

  // Trigger a reset so `_focusedField` is empty.
  OCMExpect([handler_ resetFormInputView]);
  GetActiveFakeWebState()->WasHidden();
  GetActiveFakeWebState()->WasShown();

  base::HistogramTester histogram_tester;

  // Subframe `input` (even trusted) and untrusted main-frame typing cannot
  // claim an empty `_focusedField`.
  SetUpProviderRejectingSuggestionQueries();
  FormActivityParams child_input =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  child_input.frame_id = child_frame_ptr->GetFrameId();
  child_input.field_renderer_id = autofill::FieldRendererId(10);
  child_input.type = FormActivityParams::ActivityType::kInput;
  child_input.has_user_gesture = true;
  test_form_activity_tab_helper_->FormActivityRegistered(child_frame_ptr,
                                                         child_input);

  FormActivityParams untrusted_main_keyup =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  untrusted_main_keyup.frame_id = main_frame_ptr->GetFrameId();
  untrusted_main_keyup.field_renderer_id = autofill::FieldRendererId(2);
  untrusted_main_keyup.type = FormActivityParams::ActivityType::kKeyUp;
  untrusted_main_keyup.has_user_gesture = false;
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_ptr,
                                                         untrusted_main_keyup);
  EXPECT_OCMOCK_VERIFY(provider_);

  histogram_tester.ExpectUniqueSample(
      autofill::kFormInputAccessoryActivityOutcomeHistogram,
      autofill::FormInputAccessoryActivityOutcome::kTypingWithoutFocusedField,
      2);
  [GetNavigationDelegate() formInputAccessoryViewDidTapNextButton:nil];
  EXPECT_TRUE(main_frame_ptr->GetJavaScriptCallHistory().empty());
  EXPECT_TRUE(child_frame_ptr->GetJavaScriptCallHistory().empty());

  // Trusted `keyup` in a subframe recovers `_focusedField`, suggestions, and
  // navigation.
  provider_ = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectProvider:provider_];
  FormActivityParams child_keyup = child_input;
  child_keyup.type = FormActivityParams::ActivityType::kKeyUp;
  child_keyup.has_user_gesture = true;
  OCMExpect([provider_ retrieveSuggestionsForForm:child_keyup
                                         webState:GetActiveFakeWebState()
                         accessoryViewUpdateBlock:[OCMArg any]]);
  test_form_activity_tab_helper_->FormActivityRegistered(child_frame_ptr,
                                                         child_keyup);
  EXPECT_OCMOCK_VERIFY(provider_);

  [GetNavigationDelegate() formInputAccessoryViewDidTapNextButton:nil];
  EXPECT_EQ(1u, child_frame_ptr->GetJavaScriptCallHistory().size());
  EXPECT_TRUE(main_frame_ptr->GetJavaScriptCallHistory().empty());
  child_frame_ptr->ClearJavaScriptCallHistory();

  // Reset again, then verify trusted `input` in the main frame recovers
  // `_focusedField`, suggestions, and navigation.
  OCMExpect([handler_ resetFormInputView]);
  GetActiveFakeWebState()->WasHidden();
  GetActiveFakeWebState()->WasShown();

  FormActivityParams main_input = untrusted_main_keyup;
  main_input.type = FormActivityParams::ActivityType::kInput;
  main_input.has_user_gesture = true;
  OCMExpect([provider_ retrieveSuggestionsForForm:main_input
                                         webState:GetActiveFakeWebState()
                         accessoryViewUpdateBlock:[OCMArg any]]);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_ptr,
                                                         main_input);
  EXPECT_OCMOCK_VERIFY(provider_);

  [GetNavigationDelegate() formInputAccessoryViewDidTapNextButton:nil];
  EXPECT_EQ(1u, main_frame_ptr->GetJavaScriptCallHistory().size());
  EXPECT_TRUE(child_frame_ptr->GetJavaScriptCallHistory().empty());
  histogram_tester.ExpectBucketCount(
      autofill::kFormInputAccessoryActivityOutcomeHistogram,
      autofill::FormInputAccessoryActivityOutcome::kAcceptedTypingUpdatedFocus,
      2);
  histogram_tester.ExpectTotalCount(
      autofill::kFormInputAccessoryActivityOutcomeHistogram, 4);
}

// Tests that main-frame typing events (even trusted) cannot steal
// `_focusedField` or navigation from a focused iframe.
TEST_F(FormInputAccessoryMediatorTest,
       MainFrameInputCannotStealFocusFromFocusedIframe) {
  web::FakeWebFrame* main_frame_ptr = AddWebFrame(
      web::FakeWebFrame::CreateMainWebFrame(GURL("https://host.example")));
  web::FakeWebFrame* child_frame_ptr = AddWebFrame(
      web::FakeWebFrame::CreateChildWebFrame(GURL("https://pay.example")));

  provider_ = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectProvider:provider_];

  FormActivityParams child_focus =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  child_focus.frame_id = child_frame_ptr->GetFrameId();
  child_focus.field_renderer_id = autofill::FieldRendererId(10);
  OCMExpect([provider_ retrieveSuggestionsForForm:child_focus
                                         webState:GetActiveFakeWebState()
                         accessoryViewUpdateBlock:[OCMArg any]]);
  test_form_activity_tab_helper_->FormActivityRegistered(child_frame_ptr,
                                                         child_focus);
  EXPECT_OCMOCK_VERIFY(provider_);

  [[[provider_ reject] ignoringNonObjectArgs]
      retrieveSuggestionsForForm:FormActivityParams()
                        webState:nullptr
        accessoryViewUpdateBlock:[OCMArg any]];

  base::HistogramTester histogram_tester;
  for (FormActivityParams::ActivityType type : {
           FormActivityParams::ActivityType::kInput,
           FormActivityParams::ActivityType::kKeyUp,
       }) {
    FormActivityParams main_typing =
        CreateFormActivityParams(FormActivityParams::FieldType::kText);
    main_typing.frame_id = main_frame_ptr->GetFrameId();
    main_typing.field_renderer_id = autofill::FieldRendererId(10);
    main_typing.type = type;
    main_typing.has_user_gesture = true;
    test_form_activity_tab_helper_->FormActivityRegistered(main_frame_ptr,
                                                           main_typing);
  }
  EXPECT_OCMOCK_VERIFY(provider_);
  histogram_tester.ExpectUniqueSample(
      autofill::kFormInputAccessoryActivityOutcomeHistogram,
      autofill::FormInputAccessoryActivityOutcome::kTypingFromOtherFrame, 2);

  [GetNavigationDelegate() formInputAccessoryViewDidTapNextButton:nil];
  EXPECT_EQ(1u, child_frame_ptr->GetJavaScriptCallHistory().size());
  EXPECT_TRUE(main_frame_ptr->GetJavaScriptCallHistory().empty());
}

// Tests that typing events (`input` and `keyup`) on the currently focused
// field continue to refresh suggestions.
TEST_F(FormInputAccessoryMediatorTest,
       TypingEventsOnFocusedFieldRefreshSuggestions) {
  web::FakeWebFrame* main_frame_ptr = AddWebFrame(
      web::FakeWebFrame::CreateMainWebFrame(GURL("https://victim.example")));

  provider_ = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectProvider:provider_];

  base::HistogramTester histogram_tester;

  FormActivityParams focus_params =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  focus_params.frame_id = main_frame_ptr->GetFrameId();
  focus_params.form_renderer_id = autofill::FormRendererId(1);
  focus_params.field_renderer_id = autofill::FieldRendererId(2);
  OCMExpect([provider_ retrieveSuggestionsForForm:focus_params
                                         webState:GetActiveFakeWebState()
                         accessoryViewUpdateBlock:[OCMArg any]]);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_ptr,
                                                         focus_params);

  FormActivityParams input_params = focus_params;
  input_params.type = FormActivityParams::ActivityType::kInput;
  input_params.value = "typed";
  OCMExpect([provider_ retrieveSuggestionsForForm:input_params
                                         webState:GetActiveFakeWebState()
                         accessoryViewUpdateBlock:[OCMArg any]]);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_ptr,
                                                         input_params);

  FormActivityParams keyup_params = focus_params;
  keyup_params.type = FormActivityParams::ActivityType::kKeyUp;
  keyup_params.value = "typed";
  keyup_params.has_user_gesture = false;
  OCMExpect([provider_ retrieveSuggestionsForForm:keyup_params
                                         webState:GetActiveFakeWebState()
                         accessoryViewUpdateBlock:[OCMArg any]]);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_ptr,
                                                         keyup_params);

  EXPECT_OCMOCK_VERIFY(provider_);
  histogram_tester.ExpectBucketCount(
      autofill::kFormInputAccessoryActivityOutcomeHistogram,
      autofill::FormInputAccessoryActivityOutcome::kAcceptedFocus, 1);
  histogram_tester.ExpectBucketCount(
      autofill::kFormInputAccessoryActivityOutcomeHistogram,
      autofill::FormInputAccessoryActivityOutcome::kAcceptedTypingMatchedField,
      2);
  histogram_tester.ExpectTotalCount(
      autofill::kFormInputAccessoryActivityOutcomeHistogram, 3);
}

// Tests that focusing a `<select>` picker on iPhone clears previous field
// params, invalidates in-flight suggestion queries, and targets the picker's
// frame for form navigation.
TEST_F(FormInputAccessoryMediatorTest,
       SelectOneClearsPreviousParamsAndInvalidatesPendingSuggestions) {
  if (ui::GetDeviceFormFactor() != ui::DEVICE_FORM_FACTOR_PHONE) {
    GTEST_SKIP() << "The test is for iPhone.";
  }

  web::FakeWebFrame* main_frame_ptr = AddWebFrame(
      web::FakeWebFrame::CreateMainWebFrame(GURL("https://victim.example")));
  web::FakeWebFrame* child_frame_ptr = AddWebFrame(
      web::FakeWebFrame::CreateChildWebFrame(GURL("https://child.example")));

  FormActivityParams password_params =
      CreateFormActivityParams(FormActivityParams::FieldType::kObfuscated);
  password_params.frame_id = main_frame_ptr->GetFrameId();
  password_params.form_renderer_id = autofill::FormRendererId(1);
  password_params.field_renderer_id = autofill::FieldRendererId(2);
  NSMutableArray<FormSuggestionsReadyCompletion>* pending_completions =
      SetUpProviderWithPendingSuggestionQueries(password_params);

  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_ptr,
                                                         password_params);
  ASSERT_EQ(pending_completions.count, 1ul);
  ASSERT_TRUE([mediator_ lastFocusedFieldWasObfuscated]);

  // Resolve the first query so `currentProviderMainFillingProduct` is
  // populated, then issue a second in-flight query before focusing `<select>`.
  FormSuggestion* resolved_suggestion =
      CreateAutocompleteSuggestion(password_params);
  pending_completions[0](@[ resolved_suggestion ], provider_);
  ASSERT_EQ(autofill::FillingProduct::kAutocomplete,
            [mediator_ currentProviderMainFillingProduct]);

  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_ptr,
                                                         password_params);
  ASSERT_EQ(pending_completions.count, 2ul);

  // Focusing a `<select>` picker in a second frame should clear previous params
  // and provider state, show navigation buttons, invalidate the in-flight
  // suggestion query, and retarget navigation to the picker's frame.
  OCMExpect([consumer_ showNavigationButtons]);
  OCMReject([consumer_ showAccessorySuggestions:[OCMArg any]]);
  FormActivityParams select_params =
      CreateFormActivityParams(FormActivityParams::FieldType::kSelectOne);
  select_params.frame_id = child_frame_ptr->GetFrameId();
  select_params.form_renderer_id = autofill::FormRendererId(1);
  select_params.field_renderer_id = autofill::FieldRendererId(3);
  test_form_activity_tab_helper_->FormActivityRegistered(child_frame_ptr,
                                                         select_params);
  EXPECT_FALSE([mediator_ lastFocusedFieldWasObfuscated]);
  EXPECT_EQ(autofill::FillingProduct::kNone,
            [mediator_ currentProviderMainFillingProduct]);

  // Completing the stale suggestion query must not overwrite the navigation
  // buttons.
  pending_completions[1](@[ resolved_suggestion ], provider_);

  // Triggering a suggestion refresh must not re-query for the old field.
  mediator_.suggestionsEnabled = NO;
  mediator_.suggestionsEnabled = YES;
  EXPECT_EQ(pending_completions.count, 2ul);

  // Typing on the old field must not re-query suggestions.
  FormActivityParams stale_input = password_params;
  stale_input.type = FormActivityParams::ActivityType::kInput;
  stale_input.has_user_gesture = false;
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_ptr,
                                                         stale_input);
  EXPECT_EQ(pending_completions.count, 2ul);

  [GetNavigationDelegate() formInputAccessoryViewDidTapNextButton:nil];
  EXPECT_TRUE(main_frame_ptr->GetJavaScriptCallHistory().empty());
  ASSERT_EQ(1u, child_frame_ptr->GetJavaScriptCallHistory().size());
  EXPECT_NE(
      child_frame_ptr->GetJavaScriptCallHistory()[0].find(u"selectNextElement"),
      std::u16string::npos);
}

// Tests that uppercase `frame_id` values in form activity or payments bottom
// sheet params are normalized case-insensitively without tripping
// focused-field invariants or breaking subsequent typing on the same frame.
TEST_F(FormInputAccessoryMediatorTest,
       UppercaseFrameIdNormalizedForFocusedFieldAndBottomSheet) {
  web::FakeWebFrame* main_frame_ptr = AddWebFrame(
      web::FakeWebFrame::CreateMainWebFrame(GURL("https://shop.example")));
  web::FakeWebFrame* payment_frame_ptr = AddWebFrame(
      web::FakeWebFrame::CreateChildWebFrame(GURL("https://pay.example")));

  // Uppercase `params.frame_id` on focus must not trip the focused-field CHECK
  // against lowercase `frame->GetFrameId()`, and subsequent untrusted typing in
  // `main_frame_ptr` must still match `_focusedField`.
  FormActivityParams uppercase_focus =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  uppercase_focus.frame_id = base::ToUpperASCII(main_frame_ptr->GetFrameId());
  uppercase_focus.field_renderer_id = autofill::FieldRendererId(2);
  NSMutableArray<FormSuggestionsReadyCompletion>* focus_completions =
      SetUpProviderWithPendingSuggestionQueries(uppercase_focus);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_ptr,
                                                         uppercase_focus);
  EXPECT_EQ(focus_completions.count, 1ul);

  FormActivityParams lowercase_input = uppercase_focus;
  lowercase_input.frame_id = main_frame_ptr->GetFrameId();
  lowercase_input.type = FormActivityParams::ActivityType::kInput;
  lowercase_input.has_user_gesture = false;
  NSMutableArray<FormSuggestionsReadyCompletion>* input_completions =
      SetUpProviderWithPendingSuggestionQueries(lowercase_input);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_ptr,
                                                         lowercase_input);
  EXPECT_EQ(input_completions.count, 1ul);

  // Uppercase `params.frame_id` passed to
  // `willShowPaymentsBottomSheetWithParams:` must normalize `_focusedField` so
  // subsequent untrusted typing on `payment_frame_ptr` matches it.
  id<AutofillBottomSheetObserving> bottom_sheet_observer =
      GetBottomSheetObserver();

  FormActivityParams uppercase_payment_params =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  uppercase_payment_params.frame_id =
      base::ToUpperASCII(payment_frame_ptr->GetFrameId());
  uppercase_payment_params.field_renderer_id = autofill::FieldRendererId(20);
  NSMutableArray<FormSuggestionsReadyCompletion>* bottom_sheet_completions =
      SetUpProviderWithPendingSuggestionQueries(uppercase_payment_params);
  OCMExpect([consumer_ showAccessorySuggestions:@[]]);
  [bottom_sheet_observer
      willShowPaymentsBottomSheetWithParams:uppercase_payment_params];
  EXPECT_OCMOCK_VERIFY(consumer_);
  EXPECT_EQ(bottom_sheet_completions.count, 1ul);

  FormActivityParams payment_input = uppercase_payment_params;
  payment_input.frame_id = payment_frame_ptr->GetFrameId();
  payment_input.type = FormActivityParams::ActivityType::kInput;
  payment_input.has_user_gesture = false;
  NSMutableArray<FormSuggestionsReadyCompletion>* payment_input_completions =
      SetUpProviderWithPendingSuggestionQueries(payment_input);
  test_form_activity_tab_helper_->FormActivityRegistered(payment_frame_ptr,
                                                         payment_input);
  EXPECT_EQ(payment_input_completions.count, 1ul);
}

// Tests that resetting the mediator clears the stored navigation target frame
// and invalidates in-flight suggestion queries.
TEST_F(FormInputAccessoryMediatorTest,
       ResetClearsNavigationTargetFrameAndInvalidatesPendingSuggestions) {
  web::FakeWebFrame* main_frame_ptr = AddWebFrame(
      web::FakeWebFrame::CreateMainWebFrame(GURL("https://victim.example")));

  FormActivityParams focus_params =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  focus_params.frame_id = main_frame_ptr->GetFrameId();
  NSMutableArray<FormSuggestionsReadyCompletion>* pending_completions =
      SetUpProviderWithPendingSuggestionQueries(focus_params);

  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_ptr,
                                                         focus_params);
  ASSERT_EQ(pending_completions.count, 1ul);

  // Confirm navigation targets `main_frame_ptr` before resetting.
  [GetNavigationDelegate() formInputAccessoryViewDidTapNextButton:nil];
  ASSERT_EQ(1u, main_frame_ptr->GetJavaScriptCallHistory().size());
  main_frame_ptr->ClearJavaScriptCallHistory();

  OCMExpect([handler_ resetFormInputView]);
  OCMExpect([consumer_ showAccessorySuggestions:@[]]);
  web::FakeNavigationContext navigation_context;
  navigation_context.SetHasCommitted(true);
  GetActiveFakeWebState()->OnNavigationFinished(&navigation_context);

  // Completing the stale suggestion query after reset must be ignored.
  OCMReject([consumer_ showAccessorySuggestions:[OCMArg any]]);
  pending_completions[0](@[ CreateFormSuggestion(kTestSuggestionValue) ],
                         provider_);

  [GetNavigationDelegate() formInputAccessoryViewDidTapNextButton:nil];
  EXPECT_TRUE(main_frame_ptr->GetJavaScriptCallHistory().empty());
}

// Tests that `willShowPaymentsBottomSheetWithParams:` keeps the navigation
// target frame and focused field in sync with the bottom sheet's params.
TEST_F(FormInputAccessoryMediatorTest,
       PaymentsBottomSheetUpdatesNavigationTargetFrame) {
  web::FakeWebFrame* main_frame_ptr = AddWebFrame(
      web::FakeWebFrame::CreateMainWebFrame(GURL("https://shop.example")));
  web::FakeWebFrame* payment_frame_ptr = AddWebFrame(
      web::FakeWebFrame::CreateChildWebFrame(GURL("https://pay.example")));

  FormActivityParams main_focus =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  main_focus.frame_id = main_frame_ptr->GetFrameId();
  main_focus.form_renderer_id = autofill::FormRendererId(1);
  main_focus.field_renderer_id = autofill::FieldRendererId(2);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_ptr,
                                                         main_focus);

  id<AutofillBottomSheetObserving> bottom_sheet_observer =
      GetBottomSheetObserver();

  // Switching to a payments bottom sheet in `payment_frame_ptr` must clear
  // stale chips and retarget navigation and focused-field typing to
  // `payment_frame_ptr`.
  OCMExpect([consumer_ showAccessorySuggestions:@[]]);
  FormActivityParams payment_params =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  payment_params.frame_id = payment_frame_ptr->GetFrameId();
  payment_params.form_renderer_id = autofill::FormRendererId(10);
  payment_params.field_renderer_id = autofill::FieldRendererId(20);
  [bottom_sheet_observer willShowPaymentsBottomSheetWithParams:payment_params];
  EXPECT_OCMOCK_VERIFY(consumer_);

  [GetNavigationDelegate() formInputAccessoryViewDidTapNextButton:nil];
  EXPECT_TRUE(main_frame_ptr->GetJavaScriptCallHistory().empty());
  EXPECT_EQ(1u, payment_frame_ptr->GetJavaScriptCallHistory().size());
  payment_frame_ptr->ClearJavaScriptCallHistory();

  FormSuggestion* resolved_suggestion =
      CreateAutocompleteSuggestion(payment_params);
  FormActivityParams matching_input = payment_params;
  matching_input.type = FormActivityParams::ActivityType::kInput;
  matching_input.has_user_gesture = false;
  SetUpProviderWithSuggestions(matching_input, @[ resolved_suggestion ]);
  test_form_activity_tab_helper_->FormActivityRegistered(payment_frame_ptr,
                                                         matching_input);
  ASSERT_EQ(autofill::FillingProduct::kAutocomplete,
            [mediator_ currentProviderMainFillingProduct]);

  // An empty `frame_id` clears `inputAccessoryViewActive`, visible chips, the
  // focused field, cached params, provider state, and navigation target frame
  // without querying suggestions.
  OCMExpect([consumer_ showAccessorySuggestions:@[]]);
  SetUpProviderRejectingSuggestionQueries();
  FormActivityParams empty_frame_params = payment_params;
  empty_frame_params.frame_id.clear();
  [bottom_sheet_observer
      willShowPaymentsBottomSheetWithParams:empty_frame_params];

  EXPECT_FALSE(mediator_.inputAccessoryViewActive);
  EXPECT_EQ(autofill::FillingProduct::kNone,
            [mediator_ currentProviderMainFillingProduct]);
  test_form_activity_tab_helper_->FormActivityRegistered(payment_frame_ptr,
                                                         matching_input);
  mediator_.suggestionsEnabled = NO;
  mediator_.suggestionsEnabled = YES;
  EXPECT_OCMOCK_VERIFY(provider_);

  [GetNavigationDelegate() formInputAccessoryViewDidTapNextButton:nil];
  EXPECT_TRUE(main_frame_ptr->GetJavaScriptCallHistory().empty());
  EXPECT_TRUE(payment_frame_ptr->GetJavaScriptCallHistory().empty());
}

// Tests that a non-empty `willShowPaymentsBottomSheetWithParams:` clears stale
// visible chips, provider state, and `_suggestionsHaveBeenShown`, and cancels
// earlier in-flight suggestion queries even when `updateSuggestionsIfNeeded`
// returns early without issuing a new query.
TEST_F(FormInputAccessoryMediatorTest,
       PaymentsBottomSheetCancelsInFlightQueryWhenRefreshSkipped) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      kThrottleFormInputAccessorySuggestionRefresh);

  web::FakeWebFrame* main_frame_ptr = AddWebFrame(
      web::FakeWebFrame::CreateMainWebFrame(GURL("https://shop.example")));
  web::FakeWebFrame* payment_frame_ptr = AddWebFrame(
      web::FakeWebFrame::CreateChildWebFrame(GURL("https://pay.example")));

  FormActivityParams main_focus =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  main_focus.frame_id = main_frame_ptr->GetFrameId();
  main_focus.field_renderer_id = autofill::FieldRendererId(2);
  NSMutableArray<FormSuggestionsReadyCompletion>* pending_completions =
      SetUpProviderWithPendingSuggestionQueries(main_focus);

  // Deliver suggestions for `main_focus` so stale chips, provider state, and
  // `_suggestionsHaveBeenShown` are populated, then start a second in-flight
  // query.
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_ptr,
                                                         main_focus);
  ASSERT_EQ(pending_completions.count, 1ul);
  pending_completions[0](@[ CreateAutocompleteSuggestion(main_focus) ],
                         provider_);
  ASSERT_EQ(autofill::FillingProduct::kAutocomplete,
            [mediator_ currentProviderMainFillingProduct]);

  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_ptr,
                                                         main_focus);
  ASSERT_EQ(pending_completions.count, 2ul);

  id<AutofillBottomSheetObserving> bottom_sheet_observer =
      GetBottomSheetObserver();

  // Force `IsSuggestionRefreshAllowed()` to return false so
  // `updateSuggestionsIfNeeded` returns early without starting a new query.
  __block UIApplicationState application_state = UIApplicationStateBackground;
  id application_mock = OCMPartialMock(UIApplication.sharedApplication);
  base::ScopedClosureRunner stop_mocking(
      base::BindOnce([](id mock) { [mock stopMocking]; }, application_mock));
  OCMStub([application_mock applicationState])
      .andDo(^(NSInvocation* invocation) {
        [invocation setReturnValue:&application_state];
      });

  OCMExpect([consumer_ showAccessorySuggestions:@[]]);
  FormActivityParams payment_params =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  payment_params.frame_id = payment_frame_ptr->GetFrameId();
  payment_params.field_renderer_id = autofill::FieldRendererId(20);
  [bottom_sheet_observer willShowPaymentsBottomSheetWithParams:payment_params];
  EXPECT_OCMOCK_VERIFY(consumer_);
  ASSERT_EQ(pending_completions.count, 2ul);
  EXPECT_EQ(autofill::FillingProduct::kNone,
            [mediator_ currentProviderMainFillingProduct]);

  OCMReject([consumer_ showAccessorySuggestions:[OCMArg any]]);
  pending_completions[1](@[ CreateFormSuggestion(kTestSuggestionValue) ],
                         provider_);

  // Re-enabling suggestions when foregrounded must not be throttled by the
  // prior field's `_suggestionsHaveBeenShown` state and must query with
  // `payment_params`.
  application_state = UIApplicationStateActive;
  NSMutableArray<FormSuggestionsReadyCompletion>* payment_completions =
      SetUpProviderWithPendingSuggestionQueries(payment_params);
  mediator_.suggestionsEnabled = YES;
  EXPECT_EQ(payment_completions.count, 1ul);
}

// Tests that registering form activity for a frame with an empty ID resets the
// mediator, clears the navigation target frame, and invalidates in-flight
// suggestion queries.
TEST_F(FormInputAccessoryMediatorTest, EmptyFrameIdResetsMediator) {
  web::FakeWebFrame* main_frame_ptr = AddWebFrame(
      web::FakeWebFrame::CreateMainWebFrame(GURL("https://victim.example")));

  FormActivityParams focus_params =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  focus_params.frame_id = main_frame_ptr->GetFrameId();
  NSMutableArray<FormSuggestionsReadyCompletion>* pending_completions =
      SetUpProviderWithPendingSuggestionQueries(focus_params);

  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_ptr,
                                                         focus_params);
  ASSERT_TRUE(mediator_.inputAccessoryViewActive);
  ASSERT_EQ(pending_completions.count, 1ul);

  [GetNavigationDelegate() formInputAccessoryViewDidTapNextButton:nil];
  ASSERT_EQ(1u, main_frame_ptr->GetJavaScriptCallHistory().size());
  main_frame_ptr->ClearJavaScriptCallHistory();

  std::unique_ptr<web::FakeWebFrame> empty_id_frame = web::FakeWebFrame::Create(
      "", /*is_main_frame=*/false, GURL("https://example.test"));
  OCMExpect([handler_ resetFormInputView]);
  OCMExpect([consumer_ showAccessorySuggestions:@[]]);
  test_form_activity_tab_helper_->FormActivityRegistered(empty_id_frame.get(),
                                                         focus_params);
  EXPECT_OCMOCK_VERIFY(handler_);
  EXPECT_OCMOCK_VERIFY(consumer_);

  EXPECT_FALSE(mediator_.inputAccessoryViewActive);

  OCMReject([consumer_ showAccessorySuggestions:[OCMArg any]]);
  pending_completions[0](@[ CreateFormSuggestion(kTestSuggestionValue) ],
                         provider_);

  [GetNavigationDelegate() formInputAccessoryViewDidTapNextButton:nil];
  EXPECT_TRUE(main_frame_ptr->GetJavaScriptCallHistory().empty());
}

// Tests that disabling `kAutofillScopeFormActivityToFocusedFieldIos` restores
// legacy behavior for untrusted focus and blur/change events without hitting
// scoping invariants.
TEST_F(FormInputAccessoryMediatorTest,
       DisabledScopingFlagRestoresLegacyBehavior) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      kAutofillScopeFormActivityToFocusedFieldIos);

  web::FakeWebFrame* main_frame_ptr = AddWebFrame(
      web::FakeWebFrame::CreateMainWebFrame(GURL("https://victim.example")));
  web::FakeWebFrame* child_frame_ptr = AddWebFrame(
      web::FakeWebFrame::CreateChildWebFrame(GURL("https://child.example")));

  FormActivityParams untrusted_focus =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  untrusted_focus.frame_id = main_frame_ptr->GetFrameId();
  untrusted_focus.field_renderer_id = autofill::FieldRendererId(2);
  untrusted_focus.has_user_gesture = false;
  NSMutableArray<FormSuggestionsReadyCompletion>* pending_completions =
      SetUpProviderWithPendingSuggestionQueries(untrusted_focus);

  base::HistogramTester histogram_tester;
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_ptr,
                                                         untrusted_focus);
  ASSERT_EQ(pending_completions.count, 1ul);

  // A subsequent `blur` or `change` on another field/frame skips suggestion
  // retrieval without breaking a later suggestion refresh for
  // `_lastSeenParams`.
  FormActivityParams other_field_blur = untrusted_focus;
  other_field_blur.frame_id = child_frame_ptr->GetFrameId();
  other_field_blur.field_renderer_id = autofill::FieldRendererId(99);
  other_field_blur.type = FormActivityParams::ActivityType::kBlur;
  test_form_activity_tab_helper_->FormActivityRegistered(child_frame_ptr,
                                                         other_field_blur);
  EXPECT_EQ(pending_completions.count, 1ul);

  if (ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_PHONE) {
    // On iPhone, a `<select>` `change` event still shows navigation buttons
    // without clearing `_lastSeenParams` when scoping is disabled.
    OCMExpect([consumer_ showNavigationButtons]);
    FormActivityParams select_change = untrusted_focus;
    select_change.field_type = FormActivityParams::FieldType::kSelectOne;
    select_change.field_renderer_id = autofill::FieldRendererId(100);
    select_change.type = FormActivityParams::ActivityType::kChange;
    test_form_activity_tab_helper_->FormActivityRegistered(main_frame_ptr,
                                                           select_change);
    EXPECT_EQ(pending_completions.count, 1ul);
  }

  [mediator_ resetSuggestions];
  EXPECT_EQ(pending_completions.count, 2ul);

  histogram_tester.ExpectTotalCount(
      autofill::kFormInputAccessoryActivityOutcomeHistogram, 0);
}

// Tests that a synchronous `UIKeyboardWillShowNotification` posted during
// `-reloadFirstResponderInputViews` sees the updated `_lastSeenParams` (without
// triggering an invariant failure) and avoids issuing a duplicate query.
TEST_F(FormInputAccessoryMediatorTest,
       SynchronousKeyboardWillShowDuringReloadDoesNotCrashOrDuplicateQuery) {
  web::FakeWebFrame* main_frame_ptr = AddWebFrame(
      web::FakeWebFrame::CreateMainWebFrame(GURL("https://victim.example")));

  FormActivityParams date_params =
      CreateFormActivityParams(FormActivityParams::FieldType::kDate);
  date_params.frame_id = main_frame_ptr->GetFrameId();
  date_params.field_renderer_id = autofill::FieldRendererId(1);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_ptr,
                                                         date_params);

  FormActivityParams text_params =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  text_params.frame_id = main_frame_ptr->GetFrameId();
  text_params.field_renderer_id = autofill::FieldRendererId(2);
  NSMutableArray<FormSuggestionsReadyCompletion>* pending_completions =
      SetUpProviderWithPendingSuggestionQueries(text_params);

  FormInputAccessoryMediator* mock_mediator = PartialMockMediator();
  OCMExpect([mock_mediator reloadFirstResponderInputViews])
      .andDo(^(NSInvocation*) {
        [NSNotificationCenter.defaultCenter
            postNotificationName:UIKeyboardWillShowNotification
                          object:nil];
        EXPECT_EQ(pending_completions.count, 1ul);
      });

  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_ptr,
                                                         text_params);

  EXPECT_OCMOCK_VERIFY((id)mock_mediator);
  EXPECT_EQ(pending_completions.count, 1ul);
}

// Tests that if `-reloadFirstResponderInputViews` synchronously triggers a
// reset, suggestion retrieval is skipped instead of querying with cleared
// state.
TEST_F(FormInputAccessoryMediatorTest,
       SynchronousResetDuringReloadSkipsSuggestionRetrieval) {
  web::FakeWebFrame* main_frame_ptr = AddWebFrame(
      web::FakeWebFrame::CreateMainWebFrame(GURL("https://victim.example")));

  FormActivityParams date_params =
      CreateFormActivityParams(FormActivityParams::FieldType::kDate);
  date_params.frame_id = main_frame_ptr->GetFrameId();
  date_params.field_renderer_id = autofill::FieldRendererId(1);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_ptr,
                                                         date_params);

  SetUpProviderRejectingSuggestionQueries();

  OCMExpect([handler_ resetFormInputView]);
  OCMExpect([consumer_ showAccessorySuggestions:@[]]);

  FormInputAccessoryMediator* mock_mediator = PartialMockMediator();
  web::FakeWebState* active_web_state = GetActiveFakeWebState();
  OCMExpect([mock_mediator reloadFirstResponderInputViews])
      .andDo(^(NSInvocation*) {
        web::FakeNavigationContext navigation_context;
        navigation_context.SetHasCommitted(true);
        active_web_state->OnNavigationFinished(&navigation_context);
      });

  FormActivityParams text_params =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  text_params.frame_id = main_frame_ptr->GetFrameId();
  text_params.field_renderer_id = autofill::FieldRendererId(2);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_ptr,
                                                         text_params);

  EXPECT_OCMOCK_VERIFY((id)mock_mediator);
  EXPECT_OCMOCK_VERIFY(provider_);
}

// Tests that if `-reloadFirstResponderInputViews` synchronously triggers a
// re-entrant `input_missing` form activity that invalidates the accessory view,
// suggestion retrieval is skipped.
TEST_F(FormInputAccessoryMediatorTest,
       SynchronousInvalidActivityDuringReloadSkipsSuggestionRetrieval) {
  web::FakeWebFrame* main_frame_ptr = AddWebFrame(
      web::FakeWebFrame::CreateMainWebFrame(GURL("https://victim.example")));

  FormActivityParams date_params =
      CreateFormActivityParams(FormActivityParams::FieldType::kDate);
  date_params.frame_id = main_frame_ptr->GetFrameId();
  date_params.field_renderer_id = autofill::FieldRendererId(1);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_ptr,
                                                         date_params);

  SetUpProviderRejectingSuggestionQueries();

  FormInputAccessoryMediator* mock_mediator = PartialMockMediator();
  autofill::TestFormActivityTabHelper* tab_helper =
      &test_form_activity_tab_helper_.value();
  OCMExpect([mock_mediator reloadFirstResponderInputViews])
      .andDo(^(NSInvocation*) {
        FormActivityParams missing_params =
            CreateFormActivityParams(FormActivityParams::FieldType::kText);
        missing_params.frame_id = main_frame_ptr->GetFrameId();
        missing_params.input_missing = true;
        tab_helper->FormActivityRegistered(main_frame_ptr, missing_params);
      });

  FormActivityParams text_params =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  text_params.frame_id = main_frame_ptr->GetFrameId();
  text_params.field_renderer_id = autofill::FieldRendererId(2);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_ptr,
                                                         text_params);

  EXPECT_FALSE(mediator_.inputAccessoryViewActive);
  EXPECT_OCMOCK_VERIFY((id)mock_mediator);
  EXPECT_OCMOCK_VERIFY(provider_);
}

// Tests that selecting a pushed suggestion routes through `AcceptSuggestion`
// and defers `completion` until `AutofillAgent` finishes filling.
TEST_F(FormInputAccessoryMediatorTest,
       DidSelectSuggestion_RoutesToControllerInBAMFlow) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  CapturePendingSuggestionHandledCompletion();
  FocusField(kFocusedFieldId);
  PushSuggestions(client, kFocusedFieldId,
                  {autofill::Suggestion(
                      u"John Doe", autofill::SuggestionType::kAddressEntry)});
  ASSERT_TRUE(client->suggestion_controller().is_showing());

  id formInputSuggestionProviderMock =
      OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectCurrentProvider:formInputSuggestionProviderMock];
  [[formInputSuggestionProviderMock reject] didSelectSuggestion:[OCMArg any]
                                                        atIndex:0
                                                     completion:[OCMArg any]];

  FormSuggestionMetadata metadata;
  metadata.popup_suggestion_index = 0;
  metadata.ui_session_id = client->suggestion_controller().GetUiSessionId();
  FormSuggestion* suggestion = [FormSuggestion
             suggestionWithValue:@"John Doe"
              displayDescription:nil
                            icon:nil
                            type:autofill::SuggestionType::kAddressEntry
                         payload:autofill::Suggestion::Payload()
                  requiresReauth:NO
      acceptanceA11yAnnouncement:nil
                        metadata:metadata];

  EXPECT_CALL(
      suggestion_delegate_,
      DidAcceptSuggestion(testing::_, testing::_, testing::_, testing::_));

  __block BOOL completion_called = NO;
  [mediator_ didSelectSuggestion:suggestion
                         atIndex:0
                      completion:^{
                        completion_called = YES;
                      }];
  EXPECT_FALSE(completion_called);
  ASSERT_NE(nil, pending_suggestion_handled_completion_);
  pending_suggestion_handled_completion_();
  EXPECT_TRUE(completion_called);
  EXPECT_OCMOCK_VERIFY(formInputSuggestionProviderMock);
}

// Tests that selecting a suggestion maps via `popup_suggestion_index`.
TEST_F(FormInputAccessoryMediatorTest,
       DidSelectSuggestion_UsesPopupSuggestionIndexWhenPresent) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  CapturePendingSuggestionHandledCompletion();
  FocusField(kFocusedFieldId);
  // Prepend non-acceptable items so the fillable index (2) differs from UI (0).
  PushSuggestions(
      client, kFocusedFieldId,
      {
          autofill::Suggestion(u"Manage Addresses",
                               autofill::SuggestionType::kTitle),
          autofill::Suggestion(autofill::SuggestionType::kSeparator),
          autofill::Suggestion(u"John Doe",
                               autofill::SuggestionType::kAddressEntry),
      });
  ASSERT_TRUE(client->suggestion_controller().is_showing());

  id formInputSuggestionProviderMock =
      OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectCurrentProvider:formInputSuggestionProviderMock];
  [[formInputSuggestionProviderMock reject] didSelectSuggestion:[OCMArg any]
                                                        atIndex:0
                                                     completion:[OCMArg any]];

  FormSuggestionMetadata metadata;
  metadata.popup_suggestion_index = 2;
  metadata.ui_session_id = client->suggestion_controller().GetUiSessionId();
  FormSuggestion* suggestion = [FormSuggestion
             suggestionWithValue:@"John Doe"
              displayDescription:nil
                            icon:nil
                            type:autofill::SuggestionType::kAddressEntry
                         payload:autofill::Suggestion::Payload()
                  requiresReauth:NO
      acceptanceA11yAnnouncement:nil
                        metadata:metadata];

  EXPECT_CALL(suggestion_delegate_,
              DidAcceptSuggestion(
                  testing::Field(&autofill::Suggestion::type,
                                 autofill::SuggestionType::kAddressEntry),
                  testing::Field(&autofill::AutofillSuggestionDelegate::
                                     SuggestionMetadata::multi_index,
                                 testing::ElementsAre(2)),
                  testing::_, testing::_));

  __block BOOL completion_called = NO;
  [mediator_ didSelectSuggestion:suggestion
                         atIndex:0
                      completion:^{
                        completion_called = YES;
                      }];
  EXPECT_FALSE(completion_called);
  ASSERT_NE(nil, pending_suggestion_handled_completion_);
  pending_suggestion_handled_completion_();
  EXPECT_TRUE(completion_called);
  EXPECT_OCMOCK_VERIFY(formInputSuggestionProviderMock);
}

// Tests that password suggestions bypass the suggestion controller.
TEST_F(FormInputAccessoryMediatorTest,
       DidSelectSuggestion_BypassesSuggestionControllerForPasswordProvider) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  FocusField(kFocusedFieldId);
  PushSuggestions(client, kFocusedFieldId,
                  {autofill::Suggestion(
                      u"John Doe", autofill::SuggestionType::kAddressEntry)});
  ASSERT_TRUE(client->suggestion_controller().is_showing());

  id<FormInputSuggestionsProvider> formInputSuggestionProviderMock =
      OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  OCMStub([formInputSuggestionProviderMock type])
      .andReturn(SuggestionProviderTypePassword);
  [mediator_ injectCurrentProvider:formInputSuggestionProviderMock];

  id<FormSuggestionProvider> suggestionProviderMock =
      OCMProtocolMock(@protocol(FormSuggestionProvider));
  OCMStub([suggestionProviderMock type])
      .andReturn(SuggestionProviderTypePassword);

  FormSuggestionMetadata metadata;
  metadata.popup_suggestion_index = 0;
  metadata.ui_session_id = client->suggestion_controller().GetUiSessionId();
  FormSuggestion* suggestion = [FormSuggestion
             suggestionWithValue:@"password_user"
              displayDescription:nil
                            icon:nil
                            type:autofill::SuggestionType::kPasswordEntry
                         payload:autofill::Suggestion::Payload()
                  requiresReauth:NO
      acceptanceA11yAnnouncement:nil
                        metadata:metadata];
  suggestion.provider = suggestionProviderMock;

  EXPECT_CALL(suggestion_delegate_, DidAcceptSuggestion(testing::_, testing::_,
                                                        testing::_, testing::_))
      .Times(0);

  OCMExpect([formInputSuggestionProviderMock didSelectSuggestion:[OCMArg any]
                                                         atIndex:0
                                                      completion:[OCMArg any]]);

  [mediator_ didSelectSuggestion:suggestion atIndex:0 completion:nil];

  EXPECT_OCMOCK_VERIFY(formInputSuggestionProviderMock);
}

// Tests that suggestions pushed to the suggestion controller for the focused
// field are converted and shown.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_PushedSuggestionsAreShown) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  FocusField(kFocusedFieldId);
  CaptureAccessorySuggestions();

  PushSuggestions(client, kFocusedFieldId,
                  {autofill::Suggestion(
                      u"John Doe", autofill::SuggestionType::kAddressEntry)});

  ASSERT_EQ(1U, received_suggestions_.count);
  FormSuggestion* suggestion = received_suggestions_[0];
  EXPECT_NSEQ(@"John Doe", suggestion.value);
  EXPECT_EQ(autofill::SuggestionType::kAddressEntry, suggestion.type);
  EXPECT_EQ(std::optional<size_t>(0),
            suggestion.metadata.popup_suggestion_index);
  EXPECT_EQ(client->suggestion_controller().GetUiSessionId(),
            suggestion.metadata.ui_session_id);
  EXPECT_EQ(AutofillTabHelper::FromWebState(GetActiveFakeWebState())
                ->GetSuggestionProvider(),
            suggestion.provider);
  EXPECT_EQ(CreateFocusParams(kFocusedFieldId), suggestion.params);
}

// Tests that UI events re-render pushed suggestions without querying.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_UIEventsRenderWithoutQuery) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  FocusField(kFocusedFieldId);
  PushSuggestions(client, kFocusedFieldId,
                  {autofill::Suggestion(
                      u"John Doe", autofill::SuggestionType::kAddressEntry)});

  id providerMock = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [[[providerMock reject] ignoringNonObjectArgs]
      retrieveSuggestionsForForm:CreateFocusParams(kFocusedFieldId)
                        webState:nullptr
        accessoryViewUpdateBlock:[OCMArg any]];
  [mediator_ injectProvider:providerMock];
  CaptureAccessorySuggestions();

  received_suggestions_ = nil;
  PostKeyboardWillShowNotifications();
  EXPECT_EQ(1U, received_suggestions_.count);

  received_suggestions_ = nil;
  GetActiveFakeWebState()->WasShown();
  EXPECT_EQ(1U, received_suggestions_.count);

  received_suggestions_ = nil;
  [mediator_ resetSuggestions];
  EXPECT_EQ(1U, received_suggestions_.count);

  received_suggestions_ = nil;
  [mediator_
      willShowPaymentsBottomSheetWithParams:CreateFocusParams(kFocusedFieldId)];
  EXPECT_EQ(1U, received_suggestions_.count);

  EXPECT_OCMOCK_VERIFY(providerMock);
}

// Tests that disabling then re-enabling suggestions keeps the controller data
// and re-shows it without querying the provider.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_ReenablingSuggestionsReshowsData) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  FocusField(kFocusedFieldId);
  PushSuggestions(client, kFocusedFieldId,
                  {autofill::Suggestion(
                      u"John Doe", autofill::SuggestionType::kAddressEntry)});

  id providerMock = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [[[providerMock reject] ignoringNonObjectArgs]
      retrieveSuggestionsForForm:CreateFocusParams(kFocusedFieldId)
                        webState:nullptr
        accessoryViewUpdateBlock:[OCMArg any]];
  [mediator_ injectProvider:providerMock];
  CaptureAccessorySuggestions();

  mediator_.suggestionsEnabled = NO;
  received_suggestions_ = nil;
  PostKeyboardWillShowNotifications();
  EXPECT_EQ(nil, received_suggestions_);
  EXPECT_TRUE(client->suggestion_controller().is_showing());

  mediator_.suggestionsEnabled = YES;
  EXPECT_EQ(1U, received_suggestions_.count);
  EXPECT_OCMOCK_VERIFY(providerMock);
}

// Tests that suggestions pushed for another field are not shown.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_SuggestionsForOtherFieldAreNotShown) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  FocusField(kFocusedFieldId);
  CaptureAccessorySuggestions();

  PushSuggestions(client, kOtherFieldId,
                  {autofill::Suggestion(
                      u"John Doe", autofill::SuggestionType::kAddressEntry)});

  ASSERT_TRUE(client->suggestion_controller().is_showing());
  ASSERT_NE(nil, received_suggestions_);
  EXPECT_EQ(0U, received_suggestions_.count);
}

// Tests that hiding the controller's suggestions clears the accessory.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_HidingSuggestionsClearsAccessory) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  FocusField(kFocusedFieldId);
  CaptureAccessorySuggestions();
  PushSuggestions(client, kFocusedFieldId,
                  {autofill::Suggestion(
                      u"John Doe", autofill::SuggestionType::kAddressEntry)});
  ASSERT_EQ(1U, received_suggestions_.count);

  client->HideSuggestions(autofill::SuggestionHidingReason::kUserAborted,
                          /*product=*/std::nullopt);

  EXPECT_EQ(0U, received_suggestions_.count);
}

// Tests that accepting a pushed suggestion goes through the controller with the
// index from the metadata, and closes the keyboard and runs `completion` only
// once `AutofillAgent` finishes filling.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_AcceptPushedSuggestionClosesKeyboard) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  CapturePendingSuggestionHandledCompletion();
  id navigationHandlerMock =
      OCMClassMock([FormInputAccessoryViewHandler class]);
  __block BOOL keyboard_closed = NO;
  OCMStub([navigationHandlerMock closeKeyboardWithoutButtonPress])
      .andDo(^(NSInvocation*) {
        keyboard_closed = YES;
      });
  [mediator_ injectFormNavigationHandler:navigationHandlerMock];
  id providerMock = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectProvider:providerMock];
  [[providerMock reject] didSelectSuggestion:[OCMArg any]
                                     atIndex:1
                                  completion:[OCMArg any]];
  FocusField(kFocusedFieldId);
  CaptureAccessorySuggestions();
  PushSuggestions(client, kFocusedFieldId,
                  {autofill::Suggestion(
                       u"John Doe", autofill::SuggestionType::kAddressEntry),
                   autofill::Suggestion(
                       u"Jane Doe", autofill::SuggestionType::kAddressEntry)});
  ASSERT_EQ(2U, received_suggestions_.count);

  EXPECT_CALL(suggestion_delegate_,
              DidAcceptSuggestion(
                  testing::Field(&autofill::Suggestion::type,
                                 autofill::SuggestionType::kAddressEntry),
                  testing::Field(&autofill::AutofillSuggestionDelegate::
                                     SuggestionMetadata::multi_index,
                                 testing::ElementsAre(1)),
                  testing::_, testing::_));

  __block BOOL completion_called = NO;
  [mediator_ didSelectSuggestion:received_suggestions_[1]
                         atIndex:1
                      completion:^{
                        completion_called = YES;
                      }];

  EXPECT_FALSE(keyboard_closed);
  EXPECT_FALSE(completion_called);
  ASSERT_NE(nil, pending_suggestion_handled_completion_);

  pending_suggestion_handled_completion_();
  EXPECT_TRUE(keyboard_closed);
  EXPECT_TRUE(completion_called);
  EXPECT_OCMOCK_VERIFY(navigationHandlerMock);
  EXPECT_OCMOCK_VERIFY(providerMock);
}

// Tests that non-controller selections (e.g. suggestions without a
// controller session/index) route to the current provider.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_SuggestionWithoutIndexRoutesToCurrentProvider) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  id providerMock = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectProvider:providerMock];
  FocusField(kFocusedFieldId);
  PushSuggestions(client, kFocusedFieldId,
                  {autofill::Suggestion(
                      u"John Doe", autofill::SuggestionType::kAddressEntry)});

  FormSuggestion* suggestion = CreateFormSuggestion(@"AtMemory");
  EXPECT_CALL(suggestion_delegate_, DidAcceptSuggestion).Times(0);
  // The mediator forwards a copy of the suggestion with its params.
  OCMExpect([providerMock
      didSelectSuggestion:[OCMArg checkWithBlock:^BOOL(FormSuggestion* arg) {
        return [arg.value isEqualToString:suggestion.value];
      }]
                  atIndex:0
               completion:[OCMArg any]]);

  [mediator_ didSelectSuggestion:suggestion atIndex:0 completion:nil];

  EXPECT_OCMOCK_VERIFY(providerMock);
}

// Test that pulled password suggestions are shown.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_PulledPasswordSuggestionsAreShown) {
  EnableBAMSuggestionFlow();
  SetUpSuggestionController();
  TestFormSuggestionProvider* passwordProvider =
      [[TestFormSuggestionProvider alloc] init];
  [passwordProvider setType:SuggestionProviderTypePassword];
  FormSuggestion* suggestion =
      [FormSuggestion copy:CreateFormSuggestion(@"password_user")
              andSetParams:CreateFocusParams(kFocusedFieldId)
                  provider:passwordProvider];
  SetUpProviderWithSuggestions(CreateFocusParams(kFocusedFieldId),
                               @[ suggestion ]);
  id<FormInputSuggestionsProvider> typedProvider = provider_;
  OCMStub([typedProvider type]).andReturn(SuggestionProviderTypePassword);
  CaptureAccessorySuggestions();

  FocusField(kFocusedFieldId);

  EXPECT_NSEQ(@[ suggestion ], received_suggestions_);
}

// Tests that pulled Autofill suggestions are ignored in favor of pushed ones.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_PulledAutofillSuggestionsAreIgnored) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  TestFormSuggestionProvider* autofillProvider =
      [[TestFormSuggestionProvider alloc] init];
  [autofillProvider setType:SuggestionProviderTypeAutofill];
  FormSuggestion* pulledSuggestion =
      [FormSuggestion copy:CreateFormSuggestion(@"pulled")
              andSetParams:CreateFocusParams(kFocusedFieldId)
                  provider:autofillProvider];
  SetUpProviderWithSuggestions(CreateFocusParams(kFocusedFieldId),
                               @[ pulledSuggestion ]);
  id<FormInputSuggestionsProvider> typedProvider = provider_;
  OCMStub([typedProvider type]).andReturn(SuggestionProviderTypeAutofill);
  CaptureAccessorySuggestions();

  FocusField(kFocusedFieldId);
  ASSERT_NE(nil, received_suggestions_);
  EXPECT_EQ(0U, received_suggestions_.count);

  PushSuggestions(client, kFocusedFieldId,
                  {autofill::Suggestion(
                      u"John Doe", autofill::SuggestionType::kAddressEntry)});
  ASSERT_EQ(1U, received_suggestions_.count);
  EXPECT_NSEQ(@"John Doe", received_suggestions_[0].value);
}

// Tests that IPH is triggered once per pushed session, not on re-render.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_IPHTriggeredOncePerSession) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  FocusField(kFocusedFieldId);
  autofill::Suggestion suggestion(u"John Doe",
                                  autofill::SuggestionType::kAddressEntry);
  suggestion.iph_metadata = autofill::Suggestion::IPHMetadata(
      &feature_engagement::kIPHAutofillExternalAccountProfileSuggestionFeature);

  OCMExpect(
      [handler_ showAutofillSuggestionIPHIfNeededFor:
                    SuggestionFeatureForIPH::kAutofillExternalAccountProfile]);
  PushSuggestions(client, kFocusedFieldId, {suggestion});
  EXPECT_OCMOCK_VERIFY(handler_);

  [[handler_ reject]
      showAutofillSuggestionIPHIfNeededFor:SuggestionFeatureForIPH::
                                               kAutofillExternalAccountProfile];
  PostKeyboardWillShowNotifications();
  EXPECT_OCMOCK_VERIFY(handler_);
}

// Tests that switching tabs re-binds the observation to the suggestion
// controller of the new active WebState.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_TabSwitchRebindsSuggestionController) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* old_client = SetUpSuggestionController();
  web::FakeWebState* new_web_state = InsertAndActivateWebStateWithAutofill();
  autofill::ChromeAutofillClientIOS* new_client =
      AutofillTabHelper::FromWebState(new_web_state)->chrome_autofill_client();
  FocusField(kFocusedFieldId);
  CaptureAccessorySuggestions();

  received_suggestions_ = nil;
  PushSuggestions(old_client, kFocusedFieldId,
                  {autofill::Suggestion(
                      u"John Doe", autofill::SuggestionType::kAddressEntry)});
  EXPECT_EQ(nil, received_suggestions_);

  PushSuggestions(new_client, kFocusedFieldId,
                  {autofill::Suggestion(
                      u"Jane Doe", autofill::SuggestionType::kAddressEntry)});
  ASSERT_EQ(1U, received_suggestions_.count);
  EXPECT_NSEQ(@"Jane Doe", received_suggestions_[0].value);
}

// Tests that blurring the showing field while the keyboard accessory is the
// active surface hides the suggestion controller and clears the accessory.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_BlurWhileAccessoryActiveHidesSuggestions) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  FocusField(kFocusedFieldId);
  CaptureAccessorySuggestions();
  PushSuggestions(client, kFocusedFieldId,
                  {autofill::Suggestion(
                      u"John Doe", autofill::SuggestionType::kAddressEntry)});
  ASSERT_EQ(1U, received_suggestions_.count);

  EXPECT_CALL(
      suggestion_delegate_,
      OnSuggestionsHidden(autofill::SuggestionHidingReason::kEndEditing));
  FormActivityParams blur_params = CreateFocusParams(kFocusedFieldId);
  blur_params.type = FormActivityParams::ActivityType::kBlur;
  autofill::TestFormActivityTabHelper(GetActiveFakeWebState())
      .FormActivityRegistered(main_frame_.get(), blur_params);

  EXPECT_FALSE(client->suggestion_controller().is_showing());
  EXPECT_EQ(0U, received_suggestions_.count);
}

// Tests that blurring the showing field while the keyboard accessory is active
// clears cached pulled password suggestions and prevents re-querying on
// subsequent keyboard-show notifications.
TEST_F(
    FormInputAccessoryMediatorTest,
    BAMSuggestionFlow_BlurWhileAccessoryActiveHidesCachedPasswordSuggestions) {
  EnableBAMSuggestionFlow();
  SetUpSuggestionController();
  TestFormSuggestionProvider* passwordProvider =
      [[TestFormSuggestionProvider alloc] init];
  [passwordProvider setType:SuggestionProviderTypePassword];
  FormSuggestion* suggestion =
      [FormSuggestion copy:CreateFormSuggestion(@"password_user")
              andSetParams:CreateFocusParams(kFocusedFieldId)
                  provider:passwordProvider];
  SetUpProviderWithSuggestions(CreateFocusParams(kFocusedFieldId),
                               @[ suggestion ]);
  id<FormInputSuggestionsProvider> typedProvider = provider_;
  OCMStub([typedProvider type]).andReturn(SuggestionProviderTypePassword);
  CaptureAccessorySuggestions();

  FocusField(kFocusedFieldId);
  ASSERT_NSEQ(@[ suggestion ], received_suggestions_);

  received_suggestions_ = nil;
  ASSERT_TRUE(mediator_.suggestionsEnabled);
  FormActivityParams blur_params = CreateFocusParams(kFocusedFieldId);
  blur_params.type = FormActivityParams::ActivityType::kBlur;
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         blur_params);
  ASSERT_NE(nil, received_suggestions_);
  EXPECT_EQ(0U, received_suggestions_.count);

  id providerMock = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectProvider:providerMock];
  OCMReject([providerMock
                retrieveSuggestionsForForm:CreateFocusParams(kFocusedFieldId)
                                  webState:nullptr
                  accessoryViewUpdateBlock:[OCMArg any]])
      .ignoringNonObjectArgs();

  received_suggestions_ = nil;
  PostKeyboardWillShowNotifications();
  ASSERT_NE(nil, received_suggestions_);
  EXPECT_EQ(0U, received_suggestions_.count);
  EXPECT_OCMOCK_VERIFY(providerMock);
}

// Tests that suppressed suggestions survive a synthetic blur and display on
// re-enable and gestureless refocus without a new push.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_PaymentsBottomSheetDismissToKeyboardShowsSuggestions) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  FormActivityParams focus_params = CreateFocusParams(kFocusedFieldId);
  focus_params.has_user_gesture = true;
  CaptureAccessorySuggestions();

  mediator_.suggestionsEnabled = NO;
  [mediator_ willShowPaymentsBottomSheetWithParams:focus_params];
  PushSuggestions(
      client, kFocusedFieldId,
      {autofill::Suggestion(u"Visa •••• 1111",
                            autofill::SuggestionType::kCreditCardEntry)});
  EXPECT_TRUE(client->suggestion_controller().is_showing());

  EXPECT_CALL(suggestion_delegate_, OnSuggestionsHidden).Times(0);
  FormActivityParams blur_params = focus_params;
  blur_params.type = FormActivityParams::ActivityType::kBlur;
  blur_params.has_user_gesture = false;
  autofill::TestFormActivityTabHelper(GetActiveFakeWebState())
      .FormActivityRegistered(main_frame_.get(), blur_params);
  EXPECT_TRUE(client->suggestion_controller().is_showing());

  received_suggestions_ = nil;
  mediator_.suggestionsEnabled = YES;
  ASSERT_EQ(1U, received_suggestions_.count);
  EXPECT_NSEQ(@"Visa •••• 1111", received_suggestions_[0].value);

  received_suggestions_ = nil;
  FormActivityParams refocus_params = focus_params;
  refocus_params.has_user_gesture = false;
  SetUpProviderWithSuggestions(refocus_params, @[]);
  autofill::TestFormActivityTabHelper(GetActiveFakeWebState())
      .FormActivityRegistered(main_frame_.get(), refocus_params);
  ASSERT_EQ(1U, received_suggestions_.count);
  EXPECT_NSEQ(@"Visa •••• 1111", received_suggestions_[0].value);
}

// Tests that when `-willShowPaymentsBottomSheetWithParams:` is called while
// `suggestionsEnabled` remains `YES`, the first deferred synthetic `kBlur`
// from `bottom_sheet.ts` is ignored and preserves suggestions and refocus
// eligibility, whereas a subsequent real blur hides them.
TEST_F(
    FormInputAccessoryMediatorTest,
    BAMSuggestionFlow_SyntheticBlurAfterWillShowPaymentsBottomSheetKeepsSuggestions) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  FormActivityParams focus_params = CreateFocusParams(kFocusedFieldId);
  focus_params.has_user_gesture = true;
  CaptureAccessorySuggestions();

  ASSERT_TRUE(mediator_.suggestionsEnabled);
  [mediator_ willShowPaymentsBottomSheetWithParams:focus_params];
  PushSuggestions(
      client, kFocusedFieldId,
      {autofill::Suggestion(u"Visa •••• 1111",
                            autofill::SuggestionType::kCreditCardEntry)});
  ASSERT_TRUE(client->suggestion_controller().is_showing());
  ASSERT_EQ(1U, received_suggestions_.count);

  EXPECT_CALL(suggestion_delegate_, OnSuggestionsHidden).Times(0);
  FormActivityParams blur_params = focus_params;
  blur_params.type = FormActivityParams::ActivityType::kBlur;
  blur_params.has_user_gesture = false;
  autofill::TestFormActivityTabHelper(GetActiveFakeWebState())
      .FormActivityRegistered(main_frame_.get(), blur_params);
  EXPECT_TRUE(client->suggestion_controller().is_showing());
  EXPECT_EQ(1U, received_suggestions_.count);

  received_suggestions_ = nil;
  FormActivityParams refocus_params = focus_params;
  refocus_params.has_user_gesture = false;
  SetUpProviderWithSuggestions(refocus_params, @[]);
  autofill::TestFormActivityTabHelper(GetActiveFakeWebState())
      .FormActivityRegistered(main_frame_.get(), refocus_params);
  ASSERT_EQ(1U, received_suggestions_.count);
  EXPECT_NSEQ(@"Visa •••• 1111", received_suggestions_[0].value);

  EXPECT_CALL(
      suggestion_delegate_,
      OnSuggestionsHidden(autofill::SuggestionHidingReason::kEndEditing));
  autofill::TestFormActivityTabHelper(GetActiveFakeWebState())
      .FormActivityRegistered(main_frame_.get(), blur_params);
  EXPECT_FALSE(client->suggestion_controller().is_showing());
  EXPECT_EQ(0U, received_suggestions_.count);

  // Verify the pending bottom-sheet blur is consumed as a one-shot even
  // without an intervening refocus.
  [mediator_ willShowPaymentsBottomSheetWithParams:focus_params];
  PushSuggestions(
      client, kFocusedFieldId,
      {autofill::Suggestion(u"Visa •••• 1111",
                            autofill::SuggestionType::kCreditCardEntry)});
  ASSERT_TRUE(client->suggestion_controller().is_showing());

  EXPECT_CALL(suggestion_delegate_, OnSuggestionsHidden).Times(0);
  autofill::TestFormActivityTabHelper(GetActiveFakeWebState())
      .FormActivityRegistered(main_frame_.get(), blur_params);
  EXPECT_TRUE(client->suggestion_controller().is_showing());

  EXPECT_CALL(
      suggestion_delegate_,
      OnSuggestionsHidden(autofill::SuggestionHidingReason::kEndEditing));
  autofill::TestFormActivityTabHelper(GetActiveFakeWebState())
      .FormActivityRegistered(main_frame_.get(), blur_params);
  EXPECT_FALSE(client->suggestion_controller().is_showing());
}

// Tests that blurring a field invalidates an in-flight async password pull
// query so stale pre-blur suggestions are neither shown nor cached across a
// later refocus.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_BlurInvalidatesPendingPasswordPullQuery) {
  EnableBAMSuggestionFlow();
  SetUpSuggestionController();
  CaptureAccessorySuggestions();

  FormActivityParams focus_params = CreateFocusParams(kFocusedFieldId);
  NSMutableArray<FormSuggestionsReadyCompletion>* pending_completions =
      SetUpProviderWithPendingSuggestionQueries(focus_params);
  id<FormInputSuggestionsProvider> typed_provider = provider_;
  OCMStub([typed_provider type]).andReturn(SuggestionProviderTypePassword);

  TestFormSuggestionProvider* password_provider =
      [[TestFormSuggestionProvider alloc] init];
  [password_provider setType:SuggestionProviderTypePassword];
  FormSuggestion* password_suggestion =
      [FormSuggestion copy:CreateFormSuggestion(@"password_user")
              andSetParams:focus_params
                  provider:password_provider];

  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         focus_params);
  ASSERT_EQ(1U, pending_completions.count);

  FormActivityParams blur_params = focus_params;
  blur_params.type = FormActivityParams::ActivityType::kBlur;
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         blur_params);

  received_suggestions_ = nil;
  pending_completions[0](@[ password_suggestion ], provider_);
  EXPECT_EQ(nil, received_suggestions_);

  NSMutableArray<FormSuggestionsReadyCompletion>* refocus_completions =
      SetUpProviderWithPendingSuggestionQueries(focus_params);
  received_suggestions_ = nil;
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         focus_params);
  ASSERT_EQ(1U, refocus_completions.count);
  ASSERT_NE(nil, received_suggestions_);
  EXPECT_EQ(0U, received_suggestions_.count);
}

// Tests that mixed-case JavaScript frame IDs match across bottom-sheet blurs,
// programmatic refocus gesture inheritance, real blurs, and cached password
// lookups.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_MatchesMixedCaseFrameIds) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  CaptureAccessorySuggestions();

  constexpr char kLowerFrameId[] = "0123456789abcdef0123456789abcdef";
  constexpr char kUpperFrameId[] = "0123456789ABCDEF0123456789ABCDEF";
  std::unique_ptr<web::FakeWebFrame> frame = web::FakeWebFrame::Create(
      kLowerFrameId, /*is_main_frame=*/true, GURL(kTestUrl));

  FormActivityParams upper_focus_params = CreateFocusParams(kFocusedFieldId);
  upper_focus_params.frame_id = kUpperFrameId;
  upper_focus_params.has_user_gesture = true;

  [mediator_ willShowPaymentsBottomSheetWithParams:upper_focus_params];
  autofill::AutofillClient::PopupOpenArgs open_args;
  open_args.field_id =
      FieldGlobalId(autofill::LocalFrameToken(
                        *autofill::DeserializeJavaScriptFrameId(kLowerFrameId)),
                    kFocusedFieldId);
  open_args.suggestions = {autofill::Suggestion(
      u"Visa •••• 1111", autofill::SuggestionType::kCreditCardEntry)};
  client->ShowAutofillSuggestions(open_args, suggestion_delegate_.GetWeakPtr());
  ASSERT_TRUE(client->suggestion_controller().is_showing());
  ASSERT_EQ(1U, received_suggestions_.count);

  // Synthetic blur using lowercase frame ID consumes the pending bottom-sheet
  // blur recorded with uppercase frame ID.
  EXPECT_CALL(suggestion_delegate_, OnSuggestionsHidden).Times(0);
  FormActivityParams lower_blur_params = upper_focus_params;
  lower_blur_params.frame_id = kLowerFrameId;
  lower_blur_params.type = FormActivityParams::ActivityType::kBlur;
  lower_blur_params.has_user_gesture = false;
  test_form_activity_tab_helper_->FormActivityRegistered(frame.get(),
                                                         lower_blur_params);
  EXPECT_TRUE(client->suggestion_controller().is_showing());

  // Gestureless refocus using lowercase frame ID inherits `has_user_gesture`
  // from `_lastSeenParams` recorded with uppercase frame ID.
  provider_ = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectProvider:provider_];
  __block std::vector<bool> observed_user_gestures;
  OCMStub([provider_ retrieveSuggestionsForForm:upper_focus_params
                                       webState:GetActiveFakeWebState()
                       accessoryViewUpdateBlock:[OCMArg any]])
      .ignoringNonObjectArgs()
      .andDo(^(NSInvocation* invocation) {
        const FormActivityParams* params = nullptr;
        [invocation getArgument:&params atIndex:2];
        ASSERT_TRUE(params);
        observed_user_gestures.push_back(params->has_user_gesture);
      });
  FormActivityParams lower_refocus_params = upper_focus_params;
  lower_refocus_params.frame_id = kLowerFrameId;
  lower_refocus_params.has_user_gesture = false;
  test_form_activity_tab_helper_->FormActivityRegistered(frame.get(),
                                                         lower_refocus_params);
  ASSERT_EQ(1u, observed_user_gestures.size());
  EXPECT_TRUE(observed_user_gestures[0]);

  // Real blur using uppercase frame ID hides suggestions and blurs
  // `_lastSeenParams` recorded with lowercase frame ID.
  EXPECT_CALL(
      suggestion_delegate_,
      OnSuggestionsHidden(autofill::SuggestionHidingReason::kEndEditing));
  FormActivityParams upper_blur_params = upper_focus_params;
  upper_blur_params.type = FormActivityParams::ActivityType::kBlur;
  test_form_activity_tab_helper_->FormActivityRegistered(frame.get(),
                                                         upper_blur_params);
  EXPECT_FALSE(client->suggestion_controller().is_showing());

  // Cached pulled password suggestions stored with uppercase frame ID match
  // `_lastSeenParams` recorded with lowercase frame ID, and are cleared by an
  // uppercase blur.
  TestFormSuggestionProvider* password_provider =
      [[TestFormSuggestionProvider alloc] init];
  [password_provider setType:SuggestionProviderTypePassword];
  FormSuggestion* password_suggestion =
      [FormSuggestion copy:CreateFormSuggestion(@"password_user")
              andSetParams:upper_focus_params
                  provider:password_provider];
  FormActivityParams lower_focus_params = upper_focus_params;
  lower_focus_params.frame_id = kLowerFrameId;
  SetUpProviderWithSuggestions(lower_focus_params, @[ password_suggestion ]);
  id<FormInputSuggestionsProvider> typed_provider = provider_;
  OCMStub([typed_provider type]).andReturn(SuggestionProviderTypePassword);

  received_suggestions_ = nil;
  test_form_activity_tab_helper_->FormActivityRegistered(frame.get(),
                                                         lower_focus_params);
  EXPECT_NSEQ(@[ password_suggestion ], received_suggestions_);

  received_suggestions_ = nil;
  test_form_activity_tab_helper_->FormActivityRegistered(frame.get(),
                                                         upper_blur_params);
  ASSERT_NE(nil, received_suggestions_);
  EXPECT_EQ(0U, received_suggestions_.count);
}

// Tests that `kBlur` under BAM hides suggestions cleanly when
// `kAutofillScopeFormActivityToFocusedFieldIos` is disabled without mutating
// `validActivityForAccessoryView`, `contentEditable`, or navigation UI.
TEST_F(
    FormInputAccessoryMediatorTest,
    BAMSuggestionFlow_BlurWithoutScopingHidesSuggestionsWithoutStateMutation) {
  scoped_feature_list_.InitWithFeaturesAndParameters(
      {{kAutofillSuggestionPipelineIOS,
        {{kAutofillSuggestionPipelineStageParamName, "1"}}}},
      {kAutofillScopeFormActivityToFocusedFieldIos});
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  ASSERT_FALSE(base::FeatureList::IsEnabled(
      kAutofillScopeFormActivityToFocusedFieldIos));
  FocusField(kFocusedFieldId);
  CaptureAccessorySuggestions();
  PushSuggestions(client, kFocusedFieldId,
                  {autofill::Suggestion(
                      u"John Doe", autofill::SuggestionType::kAddressEntry)});
  ASSERT_TRUE(client->suggestion_controller().is_showing());
  ASSERT_EQ(1U, received_suggestions_.count);
  ASSERT_TRUE(mediator_.inputAccessoryViewActive);

  [[handler_ reject] resetFormInputView];
  [[consumer_ reject] showNavigationButtons];
  [[consumer_ reject] setContentEditable:YES];

  // Blur with `input_missing` leaves accessory activity and suggestions intact.
  FormActivityParams missing_input_blur = CreateFocusParams(kFocusedFieldId);
  missing_input_blur.type = FormActivityParams::ActivityType::kBlur;
  missing_input_blur.input_missing = true;
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         missing_input_blur);
  EXPECT_TRUE(mediator_.inputAccessoryViewActive);
  EXPECT_TRUE(client->suggestion_controller().is_showing());

  // Blur on another contentEditable field does not mutate `contentEditable`.
  FormActivityParams other_content_editable_blur =
      CreateFocusParams(kOtherFieldId);
  other_content_editable_blur.type = FormActivityParams::ActivityType::kBlur;
  other_content_editable_blur.field_type =
      FormActivityParams::FieldType::kContentEditable;
  test_form_activity_tab_helper_->FormActivityRegistered(
      main_frame_.get(), other_content_editable_blur);
  EXPECT_TRUE(mediator_.inputAccessoryViewActive);
  EXPECT_TRUE(client->suggestion_controller().is_showing());

  // Blur on the active field (even with `kSelectOne` field type) still routes
  // to `handleBlurFormActivity:` without resetting or showing nav buttons.
  EXPECT_CALL(
      suggestion_delegate_,
      OnSuggestionsHidden(autofill::SuggestionHidingReason::kEndEditing));
  FormActivityParams select_blur = CreateFocusParams(kFocusedFieldId);
  select_blur.type = FormActivityParams::ActivityType::kBlur;
  select_blur.field_type = FormActivityParams::FieldType::kSelectOne;
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         select_blur);
  EXPECT_TRUE(mediator_.inputAccessoryViewActive);
  EXPECT_FALSE(client->suggestion_controller().is_showing());
  EXPECT_EQ(0U, received_suggestions_.count);
}

// Tests that the tapjacking barrier starts when suppressed suggestions
// render, not when they were pushed.
TEST_F(
    FormInputAccessoryMediatorTest,
    BAMSuggestionFlow_TapjackingBarrierStartsWhenSuppressedSuggestionsRender) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  CapturePendingSuggestionHandledCompletion();
  client->suggestion_controller().SetDisableThresholdForTesting(false);
  id providerMock = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectProvider:providerMock];
  OCMReject([providerMock didSelectSuggestion:[OCMArg any]
                                      atIndex:0
                                   completion:[OCMArg any]]);
  id rejectedNavigationHandlerMock =
      OCMClassMock([FormInputAccessoryViewHandler class]);
  OCMReject([rejectedNavigationHandlerMock closeKeyboardWithoutButtonPress]);
  [mediator_ injectFormNavigationHandler:rejectedNavigationHandlerMock];

  __block int iph_selected_count = 0;
  OCMStub(
      [handler_ notifyAutofillSuggestionWithIPHSelectedFor:
                    SuggestionFeatureForIPH::kAutofillExternalAccountProfile])
      .andDo(^(NSInvocation*) {
        ++iph_selected_count;
      });

  constexpr base::TimeDelta kBarrier = autofill::
      AutofillSuggestionControllerIOS::kIgnoreEarlyClicksOnSuggestionsDuration;
  constexpr base::TimeDelta kEarlyTapDelay = base::Milliseconds(100);
  FocusField(kFocusedFieldId);
  CaptureAccessorySuggestions();

  autofill::Suggestion suggestion(u"John Doe",
                                  autofill::SuggestionType::kAddressEntry);
  suggestion.iph_metadata = autofill::Suggestion::IPHMetadata(
      &feature_engagement::kIPHAutofillExternalAccountProfileSuggestionFeature);

  mediator_.suggestionsEnabled = NO;
  received_suggestions_ = nil;
  PushSuggestions(client, kFocusedFieldId, {suggestion});
  EXPECT_EQ(nil, received_suggestions_);
  task_environment_.FastForwardBy(kBarrier + kEarlyTapDelay);

  mediator_.suggestionsEnabled = YES;
  ASSERT_EQ(1U, received_suggestions_.count);

  task_environment_.FastForwardBy(kEarlyTapDelay);
  EXPECT_CALL(suggestion_delegate_, DidAcceptSuggestion).Times(0);
  __block BOOL rejected_completion_called = NO;
  [mediator_ didSelectSuggestion:received_suggestions_[0]
                         atIndex:0
                      completion:^{
                        rejected_completion_called = YES;
                      }];
  EXPECT_TRUE(rejected_completion_called);
  EXPECT_EQ(nil, pending_suggestion_handled_completion_);
  EXPECT_EQ(0, iph_selected_count);
  EXPECT_OCMOCK_VERIFY(rejectedNavigationHandlerMock);
  testing::Mock::VerifyAndClearExpectations(&suggestion_delegate_);

  id acceptedNavigationHandlerMock =
      OCMClassMock([FormInputAccessoryViewHandler class]);
  OCMExpect([acceptedNavigationHandlerMock closeKeyboardWithoutButtonPress]);
  [mediator_ injectFormNavigationHandler:acceptedNavigationHandlerMock];

  task_environment_.FastForwardBy(kBarrier - kEarlyTapDelay);
  EXPECT_CALL(suggestion_delegate_, DidAcceptSuggestion);
  __block BOOL accepted_completion_called = NO;
  [mediator_ didSelectSuggestion:received_suggestions_[0]
                         atIndex:0
                      completion:^{
                        accepted_completion_called = YES;
                      }];
  EXPECT_EQ(1, iph_selected_count);
  EXPECT_FALSE(accepted_completion_called);
  ASSERT_NE(nil, pending_suggestion_handled_completion_);
  pending_suggestion_handled_completion_();
  EXPECT_TRUE(accepted_completion_called);
  EXPECT_OCMOCK_VERIFY(acceptedNavigationHandlerMock);
  EXPECT_OCMOCK_VERIFY(providerMock);
}

// Tests that `reloadFirstResponderInputViews` runs on `kFocus`, not `kInput`.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_ReloadsInputViewsOnFocusButNotOnInput) {
  EnableBAMSuggestionFlow();
  FormInputAccessoryMediator* mock_mediator = PartialMockMediator();

  FormActivityParams focus_params = CreateFocusParams(kFocusedFieldId);
  OCMExpect([mock_mediator reloadFirstResponderInputViews]);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         focus_params);
  EXPECT_OCMOCK_VERIFY((id)mock_mediator);

  FormActivityParams input_params = focus_params;
  input_params.type = FormActivityParams::ActivityType::kInput;
  input_params.value = "a";
  OCMReject([mock_mediator reloadFirstResponderInputViews]);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         input_params);
  EXPECT_OCMOCK_VERIFY((id)mock_mediator);
}

// Tests that `NotifyShown` and `OnSurfaceHidden` track surface visibility and
// notify `formInputInteractionDelegate` when suggestions are suppressed.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_SurfaceTrackingUpdatesNotifyShownAndHidden) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  ON_CALL(suggestion_delegate_, GetMainFillingProduct())
      .WillByDefault(testing::Return(autofill::FillingProduct::kAddress));
  id interactionDelegateMock =
      OCMProtocolMock(@protocol(FormInputInteractionDelegate));
  mediator_.formInputInteractionDelegate = interactionDelegateMock;
  FocusField(kFocusedFieldId);
  CaptureAccessorySuggestions();

  PushSuggestions(client, kFocusedFieldId,
                  {autofill::Suggestion(
                      u"John Doe", autofill::SuggestionType::kAddressEntry)});
  ASSERT_EQ(1U, received_suggestions_.count);

  // Verify `renderAccessory` called `NotifyShown`.
  EXPECT_CALL(suggestion_delegate_, DidAcceptSuggestion);
  EXPECT_TRUE(client->suggestion_controller().AcceptSuggestion(
      0, autofill::AutofillMetrics::SuggestionAcceptedMethod::kTap));
  testing::Mock::VerifyAndClearExpectations(&suggestion_delegate_);

  // Disabling suggestions calls `OnSurfaceHidden`, clearing `shown_timer_`.
  mediator_.suggestionsEnabled = NO;
  EXPECT_FALSE(client->suggestion_controller().AcceptSuggestion(
      0, autofill::AutofillMetrics::SuggestionAcceptedMethod::kTap));

  // Rendering while suppressed notifies `formInputInteractionDelegate`.
  OCMExpect([interactionDelegateMock
      focusDidChangeWithFillingProduct:autofill::FillingProduct::kAddress]);
  PostKeyboardWillShowNotifications();
  EXPECT_OCMOCK_VERIFY(interactionDelegateMock);

  // Re-enabling suggestions re-renders and calls `NotifyShown` again.
  received_suggestions_ = nil;
  mediator_.suggestionsEnabled = YES;
  ASSERT_EQ(1U, received_suggestions_.count);
  EXPECT_CALL(suggestion_delegate_, DidAcceptSuggestion);
  EXPECT_TRUE(client->suggestion_controller().AcceptSuggestion(
      0, autofill::AutofillMetrics::SuggestionAcceptedMethod::kTap));
}

// Tests that `renderAccessory` clears `consumer_.currentFieldId` when empty so
// `lastAnnouncedFieldId` is not recorded before pushed suggestions arrive.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_ClearsConsumerFieldIdWhenRenderingEmptySuggestions) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();

  struct RenderedCall {
    FieldRendererId field_id;
    NSUInteger suggestion_count;
  };
  __block FieldRendererId current_field_id(999);
  __block std::vector<RenderedCall> rendered_calls;
  OCMStub([consumer_ setCurrentFieldId:FieldRendererId()])
      .ignoringNonObjectArgs()
      .andDo(^(NSInvocation* invocation) {
        FieldRendererId field_id;
        [invocation getArgument:&field_id atIndex:2];
        current_field_id = field_id;
      });
  OCMStub([consumer_ showAccessorySuggestions:[OCMArg any]])
      .andDo(^(NSInvocation* invocation) {
        __unsafe_unretained NSArray* suggestions = nil;
        [invocation getArgument:&suggestions atIndex:2];
        rendered_calls.push_back({current_field_id, suggestions.count});
      });

  FocusField(kFocusedFieldId);
  ASSERT_EQ(1U, rendered_calls.size());
  EXPECT_EQ(FieldRendererId(), rendered_calls[0].field_id);
  EXPECT_EQ(0U, rendered_calls[0].suggestion_count);

  PushSuggestions(client, kFocusedFieldId,
                  {autofill::Suggestion(
                      u"John Doe", autofill::SuggestionType::kAddressEntry)});
  ASSERT_EQ(2U, rendered_calls.size());
  EXPECT_EQ(kFocusedFieldId, rendered_calls[1].field_id);
  EXPECT_EQ(1U, rendered_calls[1].suggestion_count);
}

// Tests that `_reloadingInputViews` guards against re-entrant
// `reloadFirstResponderInputViews` and synchronous
// `UIKeyboardWillShowNotification` re-renders, and resets once reloading
// finishes.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_ReloadInputViewsGuardsReentrancyAndSyncKeyboardShow) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  FocusField(kFocusedFieldId);
  PushSuggestions(client, kFocusedFieldId,
                  {autofill::Suggestion(
                      u"John Doe", autofill::SuggestionType::kAddressEntry)});
  CaptureAccessorySuggestions();

  // Swizzle `applicationState` to active so `reloadFirstResponderInputViews`
  // does not return early on bots where XCTest runs inactive.
  ScopedBlockSwizzler app_state_swizzler([UIApplication class],
                                         @selector(applicationState), ^{
                                           return UIApplicationStateActive;
                                         });

  ScopedKeyWindow scoped_window;
  TestReloadingResponderView* responder = [[TestReloadingResponderView alloc]
      initWithFrame:CGRectMake(0, 0, 10, 10)];
  [scoped_window.Get() addSubview:responder];
  ASSERT_TRUE([responder becomeFirstResponder]);
  ASSERT_EQ(responder, GetFirstResponderView());

  __weak FormInputAccessoryMediator* weak_mediator = mediator_;
  responder.onReloadInputViews = ^{
    [weak_mediator reloadFirstResponderInputViews];
    PostKeyboardWillShowNotifications();
  };

  received_suggestions_ = nil;
  [mediator_ reloadFirstResponderInputViews];
  EXPECT_EQ(1, responder.reloadCount);
  EXPECT_EQ(nil, received_suggestions_);

  PostKeyboardWillShowNotifications();
  ASSERT_EQ(1U, received_suggestions_.count);

  [responder resignFirstResponder];
  [responder removeFromSuperview];
}

// Tests that early taps on newly shown suggestions are ignored until the
// protection delay elapses, and metrics record both ignored and accepted taps.
TEST_F(FormInputAccessoryMediatorTest, IgnoresEarlyTapAndAcceptsTapAfterDelay) {
  base::HistogramTester histogram_tester;
  FormActivityParams params =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  params.frame_id = main_frame_->GetFrameId();
  params.form_renderer_id = autofill::FormRendererId(1);
  params.field_renderer_id = autofill::FieldRendererId(10);
  SetUpProviderWithSuggestions(params, @[ CreateFormSuggestion(@"Alice") ]);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         params);
  [mediator_ suggestionsVisibilityDidChange:YES];

  EXPECT_TRUE([mediator_ shouldIgnoreTapOnSuggestionAtIndex:0]);
  EXPECT_TRUE([mediator_ shouldIgnoreCompletedTapOnSuggestionAtIndex:0
                                               wasIgnoredAtTouchDown:YES]);
  histogram_tester.ExpectUniqueSample(
      "Autofill.iOS.KeyboardAccessory.EarlyTapIgnored", true, 1);
  histogram_tester.ExpectUniqueTimeSample(
      "Autofill.iOS.KeyboardAccessory.TimeSinceSuggestionsShownOnTap",
      base::Milliseconds(0), 1);

  task_environment_.FastForwardBy(kIgnoreEarlyTapsOnSuggestionsDuration);
  EXPECT_FALSE([mediator_ shouldIgnoreTapOnSuggestionAtIndex:0]);
  EXPECT_FALSE([mediator_ shouldIgnoreCompletedTapOnSuggestionAtIndex:0
                                                wasIgnoredAtTouchDown:NO]);
  histogram_tester.ExpectBucketCount(
      "Autofill.iOS.KeyboardAccessory.EarlyTapIgnored", false, 1);
  histogram_tester.ExpectTimeBucketCount(
      "Autofill.iOS.KeyboardAccessory.TimeSinceSuggestionsShownOnTap",
      kIgnoreEarlyTapsOnSuggestionsDuration, 1);
}

// Tests that a keystroke refresh returning equivalent suggestions for the same
// field keeps taps accepted, while focusing a different field with identical
// suggestions restarts early-tap protection.
TEST_F(FormInputAccessoryMediatorTest,
       PreservesEarlyTapWindowOnSameFieldRefreshAndRestartsOnFieldChange) {
  FormActivityParams focus_params =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  focus_params.frame_id = main_frame_->GetFrameId();
  focus_params.form_renderer_id = autofill::FormRendererId(1);
  focus_params.field_renderer_id = autofill::FieldRendererId(10);
  NSMutableArray<FormSuggestionsReadyCompletion>* focus_completions =
      SetUpProviderWithPendingSuggestionQueries(focus_params);

  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         focus_params);
  ASSERT_EQ(focus_completions.count, 1ul);
  focus_completions[0](@[ CreateFormSuggestion(@"Alice") ], provider_);
  [mediator_ suggestionsVisibilityDidChange:YES];
  task_environment_.FastForwardBy(kIgnoreEarlyTapsOnSuggestionsDuration);
  EXPECT_FALSE([mediator_ shouldIgnoreTapOnSuggestionAtIndex:0]);

  // Same field, keystroke refresh with identical suggestions.
  FormActivityParams input_params = focus_params;
  input_params.type = FormActivityParams::ActivityType::kInput;
  input_params.value = "A";
  NSMutableArray<FormSuggestionsReadyCompletion>* input_completions =
      SetUpProviderWithPendingSuggestionQueries(input_params);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         input_params);
  ASSERT_EQ(input_completions.count, 1ul);
  input_completions[0](@[ CreateFormSuggestion(@"Alice") ], provider_);
  EXPECT_FALSE([mediator_ shouldIgnoreTapOnSuggestionAtIndex:0]);

  // Different field with identical suggestions restarts the lockout.
  FormActivityParams other_field_params = focus_params;
  other_field_params.field_renderer_id = autofill::FieldRendererId(11);
  NSMutableArray<FormSuggestionsReadyCompletion>* other_field_completions =
      SetUpProviderWithPendingSuggestionQueries(other_field_params);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         other_field_params);
  ASSERT_EQ(other_field_completions.count, 1ul);
  other_field_completions[0](@[ CreateFormSuggestion(@"Alice") ], provider_);
  EXPECT_TRUE([mediator_ shouldIgnoreTapOnSuggestionAtIndex:0]);
}

// Tests that hiding and re-showing the suggestions surface restarts early-tap
// protection.
TEST_F(FormInputAccessoryMediatorTest,
       RestartsEarlyTapGuardWhenSurfaceHidesAndReappears) {
  FormActivityParams params =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  SetUpProviderWithSuggestions(params, @[ CreateFormSuggestion(@"Alice") ]);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         params);
  [mediator_ suggestionsVisibilityDidChange:YES];
  task_environment_.FastForwardBy(kIgnoreEarlyTapsOnSuggestionsDuration);

  [mediator_ suggestionsVisibilityDidChange:NO];
  task_environment_.FastForwardBy(kIgnoreEarlyTapsOnSuggestionsDuration);
  EXPECT_TRUE([mediator_ shouldIgnoreTapOnSuggestionAtIndex:0]);

  [mediator_ suggestionsVisibilityDidChange:YES];
  EXPECT_TRUE([mediator_ shouldIgnoreTapOnSuggestionAtIndex:0]);

  task_environment_.FastForwardBy(kIgnoreEarlyTapsOnSuggestionsDuration);
  EXPECT_FALSE([mediator_ shouldIgnoreTapOnSuggestionAtIndex:0]);
}

// Tests that disabling the kill switch bypasses the early-tap guard and emits
// no early-tap histograms.
TEST_F(FormInputAccessoryMediatorTest,
       AllowsImmediateTapWhenKillSwitchIsDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kFormInputAccessoryIgnoreEarlyTaps);
  base::HistogramTester histogram_tester;

  FormInputAccessoryMediator* disabled_mediator =
      [[FormInputAccessoryMediator alloc] initWithConsumer:consumer_
                                                   handler:handler_
                                              webStateList:nullptr
                                       personalDataManager:nullptr
                                      profilePasswordStore:nullptr
                                      accountPasswordStore:nullptr
                                      securityAlertHandler:nil
                                    reauthenticationModule:nil
                                         engagementTracker:nullptr];
  [disabled_mediator suggestionsVisibilityDidChange:YES];
  EXPECT_FALSE([disabled_mediator shouldIgnoreTapOnSuggestionAtIndex:0]);
  EXPECT_FALSE([disabled_mediator
      shouldIgnoreCompletedTapOnSuggestionAtIndex:0
                            wasIgnoredAtTouchDown:NO]);
  histogram_tester.ExpectTotalCount(
      "Autofill.iOS.KeyboardAccessory.EarlyTapIgnored", 0);
  histogram_tester.ExpectTotalCount(
      "Autofill.iOS.KeyboardAccessory.TimeSinceSuggestionsShownOnTap", 0);
  [disabled_mediator disconnect];
}

// Tests that completing a tap without a recorded touch-down timestamp (e.g.,
// after hiding cleared pending touch timestamps) fails closed without emitting
// an elapsed-time sample.
TEST_F(FormInputAccessoryMediatorTest,
       FailsClosedWhenTouchBeganTimestampWasCleared) {
  base::HistogramTester histogram_tester;
  FormActivityParams params =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  SetUpProviderWithSuggestions(params, @[ CreateFormSuggestion(@"Alice") ]);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         params);
  [mediator_ suggestionsVisibilityDidChange:YES];
  task_environment_.FastForwardBy(kIgnoreEarlyTapsOnSuggestionsDuration);

  // Start a touch after the delay, then hide and re-show (clearing pending
  // touch timestamps) and advance past the new delay before lifting.
  EXPECT_FALSE([mediator_ shouldIgnoreTapOnSuggestionAtIndex:0]);
  [mediator_ suggestionsVisibilityDidChange:NO];
  [mediator_ suggestionsVisibilityDidChange:YES];
  task_environment_.FastForwardBy(kIgnoreEarlyTapsOnSuggestionsDuration);

  EXPECT_TRUE([mediator_ shouldIgnoreCompletedTapOnSuggestionAtIndex:0
                                               wasIgnoredAtTouchDown:NO]);
  histogram_tester.ExpectUniqueSample(
      "Autofill.iOS.KeyboardAccessory.EarlyTapIgnored", true, 1);
  histogram_tester.ExpectTotalCount(
      "Autofill.iOS.KeyboardAccessory.TimeSinceSuggestionsShownOnTap", 0);
}

// Tests that after `-disconnect`, mutator callbacks ignore taps without
// re-arming visibility or recording early-tap histograms.
TEST_F(FormInputAccessoryMediatorTest,
       MutatorIgnoresTapsAndSkipsHistogramsAfterDisconnect) {
  base::HistogramTester histogram_tester;
  FormActivityParams params =
      CreateFormActivityParams(FormActivityParams::FieldType::kText);
  SetUpProviderWithSuggestions(params, @[ CreateFormSuggestion(@"Alice") ]);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         params);
  [mediator_ suggestionsVisibilityDidChange:YES];
  task_environment_.FastForwardBy(kIgnoreEarlyTapsOnSuggestionsDuration);

  [mediator_ disconnect];

  [mediator_ suggestionsVisibilityDidChange:YES];
  task_environment_.FastForwardBy(kIgnoreEarlyTapsOnSuggestionsDuration);
  EXPECT_TRUE([mediator_ shouldIgnoreTapOnSuggestionAtIndex:0]);
  EXPECT_TRUE([mediator_ shouldIgnoreCompletedTapOnSuggestionAtIndex:0
                                               wasIgnoredAtTouchDown:NO]);
  histogram_tester.ExpectTotalCount(
      "Autofill.iOS.KeyboardAccessory.EarlyTapIgnored", 0);
  histogram_tester.ExpectTotalCount(
      "Autofill.iOS.KeyboardAccessory.TimeSinceSuggestionsShownOnTap", 0);
}

// Tests that pushed BAM suggestions update the early-tap guard so early taps
// are ignored, taps after the protection delay are accepted (including after a
// same-field refresh with a new UI session ID), and hiding clears the guard.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_UpdatesEarlyTapGuardForPushedSuggestions) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  FocusField(kFocusedFieldId);

  PushSuggestions(client, kFocusedFieldId,
                  {autofill::Suggestion(
                      u"John Doe", autofill::SuggestionType::kAddressEntry)});
  [mediator_ suggestionsVisibilityDidChange:YES];

  EXPECT_TRUE([mediator_ shouldIgnoreTapOnSuggestionAtIndex:0]);
  task_environment_.FastForwardBy(kIgnoreEarlyTapsOnSuggestionsDuration);
  EXPECT_FALSE([mediator_ shouldIgnoreTapOnSuggestionAtIndex:0]);

  // Re-pushing identical suggestions for the same field allocates a fresh
  // `SuggestionUiSessionId`; the active window must stay open.
  PushSuggestions(client, kFocusedFieldId,
                  {autofill::Suggestion(
                      u"John Doe", autofill::SuggestionType::kAddressEntry)});
  EXPECT_FALSE([mediator_ shouldIgnoreTapOnSuggestionAtIndex:0]);

  client->HideSuggestions(autofill::SuggestionHidingReason::kUserAborted,
                          /*product=*/std::nullopt);
  EXPECT_TRUE([mediator_ shouldIgnoreTapOnSuggestionAtIndex:0]);
}

// Tests that programmatic refocus preserves `has_user_gesture` once for the
// same field, without chaining across further gestureless refocuses.
TEST_F(FormInputAccessoryMediatorTest,
       PreservesUserGestureOnProgrammaticRefocusOfSameField) {
  EnableBAMSuggestionFlow();
  provider_ = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectProvider:provider_];

  __block std::vector<bool> observed_user_gestures;
  OCMStub([provider_
              retrieveSuggestionsForForm:CreateFocusParams(kFocusedFieldId)
                                webState:web_state_list_.GetActiveWebState()
                accessoryViewUpdateBlock:[OCMArg any]])
      .ignoringNonObjectArgs()
      .andDo(^(NSInvocation* invocation) {
        const FormActivityParams* params = nullptr;
        [invocation getArgument:&params atIndex:2];
        ASSERT_TRUE(params);
        observed_user_gestures.push_back(params->has_user_gesture);
      });

  FormActivityParams initial_params = CreateFocusParams(kFocusedFieldId);
  initial_params.has_user_gesture = true;
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         initial_params);
  ASSERT_EQ(1u, observed_user_gestures.size());
  EXPECT_TRUE(observed_user_gestures[0]);

  FormActivityParams programmatic_refocus_params =
      CreateFocusParams(kFocusedFieldId);
  programmatic_refocus_params.has_user_gesture = false;
  test_form_activity_tab_helper_->FormActivityRegistered(
      main_frame_.get(), programmatic_refocus_params);
  ASSERT_EQ(2u, observed_user_gestures.size());
  EXPECT_TRUE(observed_user_gestures[1]);

  test_form_activity_tab_helper_->FormActivityRegistered(
      main_frame_.get(), programmatic_refocus_params);
  EXPECT_EQ(2u, observed_user_gestures.size());
}

// Tests that after a programmatic refocus inherits `has_user_gesture`,
// `_lastSeenParams` preserves `has_user_gesture` for subsequent refreshes
// (e.g. `onPersonalDataChanged`), while a second consecutive gestureless
// refocus is rejected as `kUntrustedFocus`.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_RefocusPreservesUserGestureForRefreshWithoutChaining) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  ON_CALL(suggestion_delegate_, GetMainFillingProduct)
      .WillByDefault(testing::Return(autofill::FillingProduct::kAddress));
  provider_ = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectProvider:provider_];

  __block std::vector<bool> observed_user_gestures;
  OCMStub([provider_
              retrieveSuggestionsForForm:CreateFocusParams(kFocusedFieldId)
                                webState:web_state_list_.GetActiveWebState()
                accessoryViewUpdateBlock:[OCMArg any]])
      .ignoringNonObjectArgs()
      .andDo(^(NSInvocation* invocation) {
        const FormActivityParams* params = nullptr;
        [invocation getArgument:&params atIndex:2];
        ASSERT_TRUE(params);
        observed_user_gestures.push_back(params->has_user_gesture);
      });

  FormActivityParams initial_params = CreateFocusParams(kFocusedFieldId);
  initial_params.has_user_gesture = true;
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         initial_params);
  ASSERT_EQ(1u, observed_user_gestures.size());
  EXPECT_TRUE(observed_user_gestures[0]);

  FormActivityParams programmatic_refocus_params =
      CreateFocusParams(kFocusedFieldId);
  programmatic_refocus_params.has_user_gesture = false;
  test_form_activity_tab_helper_->FormActivityRegistered(
      main_frame_.get(), programmatic_refocus_params);
  ASSERT_EQ(2u, observed_user_gestures.size());
  EXPECT_TRUE(observed_user_gestures[1]);

  PushSuggestions(client, kFocusedFieldId,
                  {autofill::Suggestion(
                      u"John Doe", autofill::SuggestionType::kAddressEntry)});
  ASSERT_TRUE(mediator_.suggestionsEnabled);
  EXPECT_CALL(
      suggestion_delegate_,
      OnSuggestionsHidden(autofill::SuggestionHidingReason::kStaleData));
  personal_data_manager_->NotifyPersonalDataObserver();
  ASSERT_EQ(3u, observed_user_gestures.size());
  EXPECT_TRUE(observed_user_gestures[2]);

  base::HistogramTester histogram_tester;
  test_form_activity_tab_helper_->FormActivityRegistered(
      main_frame_.get(), programmatic_refocus_params);
  EXPECT_EQ(3u, observed_user_gestures.size());
  histogram_tester.ExpectUniqueSample(
      autofill::kFormInputAccessoryActivityOutcomeHistogram,
      autofill::FormInputAccessoryActivityOutcome::kUntrustedFocus, 1);
}

// Tests that blurring a field clears user-gesture inheritance for a subsequent
// programmatic refocus when `kAutofillScopeFormActivityToFocusedFieldIos` is
// enabled.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_DoesNotOverrideUserGestureAfterBlur) {
  EnableBAMSuggestionFlow();
  ASSERT_TRUE(base::FeatureList::IsEnabled(
      kAutofillScopeFormActivityToFocusedFieldIos));

  provider_ = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectProvider:provider_];

  FormActivityParams initial_params = CreateFocusParams(kFocusedFieldId);
  initial_params.has_user_gesture = true;
  OCMExpect([provider_ retrieveSuggestionsForForm:initial_params
                                         webState:GetActiveFakeWebState()
                         accessoryViewUpdateBlock:[OCMArg any]]);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         initial_params);
  EXPECT_OCMOCK_VERIFY(provider_);

  ASSERT_TRUE(mediator_.suggestionsEnabled);
  FormActivityParams blur_params = CreateFocusParams(kFocusedFieldId);
  blur_params.type = FormActivityParams::ActivityType::kBlur;
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         blur_params);

  provider_ = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectProvider:provider_];
  OCMReject([provider_
                retrieveSuggestionsForForm:CreateFocusParams(kFocusedFieldId)
                                  webState:nullptr
                  accessoryViewUpdateBlock:[OCMArg any]])
      .ignoringNonObjectArgs();

  base::HistogramTester histogram_tester;
  FormActivityParams programmatic_refocus_params =
      CreateFocusParams(kFocusedFieldId);
  programmatic_refocus_params.has_user_gesture = false;
  test_form_activity_tab_helper_->FormActivityRegistered(
      main_frame_.get(), programmatic_refocus_params);

  EXPECT_OCMOCK_VERIFY(provider_);
  histogram_tester.ExpectUniqueSample(
      autofill::kFormInputAccessoryActivityOutcomeHistogram,
      autofill::FormInputAccessoryActivityOutcome::kUntrustedFocus, 1);
}

// Tests that `onPersonalDataChanged` evicts stale suggestions with
// `kStaleData` while `suggestionsEnabled` is `NO`, and refreshes once
// re-enabled.
TEST_F(
    FormInputAccessoryMediatorTest,
    BAMSuggestionFlow_PersonalDataChangedEvictsStaleSuggestionsAndRefreshes) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  ON_CALL(suggestion_delegate_, GetMainFillingProduct)
      .WillByDefault(testing::Return(autofill::FillingProduct::kAddress));
  FocusField(kFocusedFieldId);
  CaptureAccessorySuggestions();

  PushSuggestions(client, kFocusedFieldId,
                  {autofill::Suggestion(
                      u"John Doe", autofill::SuggestionType::kAddressEntry)});
  ASSERT_TRUE(client->suggestion_controller().is_showing());
  ASSERT_EQ(1U, received_suggestions_.count);

  provider_ = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectProvider:provider_];
  OCMReject([provider_
                retrieveSuggestionsForForm:CreateFocusParams(kFocusedFieldId)
                                  webState:nullptr
                  accessoryViewUpdateBlock:[OCMArg any]])
      .ignoringNonObjectArgs();

  mediator_.suggestionsEnabled = NO;
  EXPECT_CALL(
      suggestion_delegate_,
      OnSuggestionsHidden(autofill::SuggestionHidingReason::kStaleData));
  personal_data_manager_->NotifyPersonalDataObserver();
  EXPECT_FALSE(client->suggestion_controller().is_showing());
  EXPECT_OCMOCK_VERIFY(provider_);

  FormActivityParams expected_params = CreateFocusParams(kFocusedFieldId);
  provider_ = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectProvider:provider_];
  OCMExpect([provider_ retrieveSuggestionsForForm:expected_params
                                         webState:GetActiveFakeWebState()
                         accessoryViewUpdateBlock:[OCMArg any]])
      .ignoringNonObjectArgs()
      .andCompareObjectAtIndex(expected_params, 0);

  received_suggestions_ = nil;
  mediator_.suggestionsEnabled = YES;
  ASSERT_NE(nil, received_suggestions_);
  EXPECT_EQ(0U, received_suggestions_.count);
  EXPECT_OCMOCK_VERIFY(provider_);
}

// Tests that `onPersonalDataChanged` evicts stale suggestions with
// `kStaleData` and immediately refreshes when the accessory is active.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_PersonalDataChangedRefreshesWhenAccessoryActive) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  ON_CALL(suggestion_delegate_, GetMainFillingProduct)
      .WillByDefault(testing::Return(autofill::FillingProduct::kAddress));
  FocusField(kFocusedFieldId);
  CaptureAccessorySuggestions();

  PushSuggestions(client, kFocusedFieldId,
                  {autofill::Suggestion(
                      u"John Doe", autofill::SuggestionType::kAddressEntry)});
  ASSERT_TRUE(client->suggestion_controller().is_showing());
  ASSERT_EQ(1U, received_suggestions_.count);
  ASSERT_TRUE(mediator_.suggestionsEnabled);

  FormActivityParams expected_params = CreateFocusParams(kFocusedFieldId);
  provider_ = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectProvider:provider_];
  OCMExpect([provider_ retrieveSuggestionsForForm:expected_params
                                         webState:GetActiveFakeWebState()
                         accessoryViewUpdateBlock:[OCMArg any]])
      .ignoringNonObjectArgs()
      .andCompareObjectAtIndex(expected_params, 0);

  received_suggestions_ = nil;
  EXPECT_CALL(
      suggestion_delegate_,
      OnSuggestionsHidden(autofill::SuggestionHidingReason::kStaleData));
  personal_data_manager_->NotifyPersonalDataObserver();
  EXPECT_FALSE(client->suggestion_controller().is_showing());
  ASSERT_NE(nil, received_suggestions_);
  EXPECT_EQ(0U, received_suggestions_.count);
  EXPECT_OCMOCK_VERIFY(provider_);
}

// Tests that `acceptPushedSuggestion:completion:` rejects mismatched session
// IDs without falling back, closing the keyboard, or firing IPH.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_RejectsPushedSuggestionWithMismatchedUiSessionId) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  CapturePendingSuggestionHandledCompletion();
  provider_ = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectProvider:provider_];
  id navigationHandlerMock =
      OCMClassMock([FormInputAccessoryViewHandler class]);
  OCMReject([navigationHandlerMock closeKeyboardWithoutButtonPress]);
  [mediator_ injectFormNavigationHandler:navigationHandlerMock];
  FocusField(kFocusedFieldId);
  CaptureAccessorySuggestions();

  autofill::Suggestion suggestion(u"John Doe",
                                  autofill::SuggestionType::kAddressEntry);
  suggestion.iph_metadata = autofill::Suggestion::IPHMetadata(
      &feature_engagement::kIPHAutofillExternalAccountProfileSuggestionFeature);
  PushSuggestions(client, kFocusedFieldId, {suggestion});
  ASSERT_EQ(1U, received_suggestions_.count);
  FormSuggestion* stale_suggestion = received_suggestions_[0];

  // Rotate the active `UiSessionId` via another field.
  PushSuggestions(client, kOtherFieldId,
                  {autofill::Suggestion(
                      u"Other", autofill::SuggestionType::kAddressEntry)});
  PushSuggestions(client, kFocusedFieldId,
                  {autofill::Suggestion(
                      u"Jane Doe", autofill::SuggestionType::kAddressEntry)});
  ASSERT_NE(stale_suggestion.metadata.ui_session_id,
            client->suggestion_controller().GetUiSessionId());

  OCMReject([provider_ didSelectSuggestion:[OCMArg any]
                                   atIndex:0
                                completion:[OCMArg any]]);
  [[handler_ reject]
      notifyAutofillSuggestionWithIPHSelectedFor:
          SuggestionFeatureForIPH::kAutofillExternalAccountProfile];
  EXPECT_CALL(suggestion_delegate_, DidAcceptSuggestion).Times(0);
  __block BOOL completion_called = NO;
  [mediator_ didSelectSuggestion:stale_suggestion
                         atIndex:0
                      completion:^{
                        completion_called = YES;
                      }];
  EXPECT_TRUE(completion_called);
  EXPECT_EQ(nil, pending_suggestion_handled_completion_);
  EXPECT_OCMOCK_VERIFY(navigationHandlerMock);
  EXPECT_OCMOCK_VERIFY(provider_);
}

// Tests that `acceptPushedSuggestion:completion:` rejects pushed suggestions
// when the focused field does not match or the controller is hidden.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_RejectsPushedSuggestionWhenHiddenOrFieldMismatched) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  CapturePendingSuggestionHandledCompletion();
  provider_ = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectProvider:provider_];
  id navigationHandlerMock =
      OCMClassMock([FormInputAccessoryViewHandler class]);
  OCMReject([navigationHandlerMock closeKeyboardWithoutButtonPress]);
  [mediator_ injectFormNavigationHandler:navigationHandlerMock];
  FocusField(kFocusedFieldId);
  CaptureAccessorySuggestions();

  autofill::Suggestion suggestion(u"John Doe",
                                  autofill::SuggestionType::kAddressEntry);
  suggestion.iph_metadata = autofill::Suggestion::IPHMetadata(
      &feature_engagement::kIPHAutofillExternalAccountProfileSuggestionFeature);
  PushSuggestions(client, kFocusedFieldId, {suggestion});
  ASSERT_EQ(1U, received_suggestions_.count);
  FormSuggestion* pushed_suggestion = received_suggestions_[0];

  OCMReject([provider_ didSelectSuggestion:[OCMArg any]
                                   atIndex:0
                                completion:[OCMArg any]]);
  [[handler_ reject]
      notifyAutofillSuggestionWithIPHSelectedFor:
          SuggestionFeatureForIPH::kAutofillExternalAccountProfile];
  EXPECT_CALL(suggestion_delegate_, DidAcceptSuggestion).Times(0);

  // Field mismatch: focus moves to another field while suggestions belong to
  // `kFocusedFieldId`.
  FocusField(kOtherFieldId);
  __block BOOL mismatch_completion_called = NO;
  [mediator_ didSelectSuggestion:pushed_suggestion
                         atIndex:0
                      completion:^{
                        mismatch_completion_called = YES;
                      }];
  EXPECT_TRUE(mismatch_completion_called);
  EXPECT_EQ(nil, pending_suggestion_handled_completion_);

  // Hidden controller: focus returns to `kFocusedFieldId`, but controller is
  // hidden.
  FocusField(kFocusedFieldId);
  client->HideSuggestions(autofill::SuggestionHidingReason::kUserAborted,
                          /*product=*/std::nullopt);
  ASSERT_FALSE(client->suggestion_controller().is_showing());
  __block BOOL hidden_completion_called = NO;
  [mediator_ didSelectSuggestion:pushed_suggestion
                         atIndex:0
                      completion:^{
                        hidden_completion_called = YES;
                      }];
  EXPECT_TRUE(hidden_completion_called);
  EXPECT_EQ(nil, pending_suggestion_handled_completion_);
  EXPECT_OCMOCK_VERIFY(navigationHandlerMock);
  EXPECT_OCMOCK_VERIFY(provider_);
}

// Tests that re-enabling the accessory restarts the 500ms tapjacking barrier.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_TapjackingBarrierRestartsWhenManualFillCloses) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  CapturePendingSuggestionHandledCompletion();
  client->suggestion_controller().SetDisableThresholdForTesting(false);
  id providerMock = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectProvider:providerMock];
  OCMReject([providerMock didSelectSuggestion:[OCMArg any]
                                      atIndex:0
                                   completion:[OCMArg any]]);
  id rejectedNavigationHandlerMock =
      OCMClassMock([FormInputAccessoryViewHandler class]);
  OCMReject([rejectedNavigationHandlerMock closeKeyboardWithoutButtonPress]);
  [mediator_ injectFormNavigationHandler:rejectedNavigationHandlerMock];

  __block int iph_selected_count = 0;
  OCMStub(
      [handler_ notifyAutofillSuggestionWithIPHSelectedFor:
                    SuggestionFeatureForIPH::kAutofillExternalAccountProfile])
      .andDo(^(NSInvocation*) {
        ++iph_selected_count;
      });

  constexpr base::TimeDelta kBarrier = autofill::
      AutofillSuggestionControllerIOS::kIgnoreEarlyClicksOnSuggestionsDuration;
  constexpr base::TimeDelta kEarlyTapDelay = base::Milliseconds(100);
  FocusField(kFocusedFieldId);
  CaptureAccessorySuggestions();

  autofill::Suggestion suggestion(u"John Doe",
                                  autofill::SuggestionType::kAddressEntry);
  suggestion.iph_metadata = autofill::Suggestion::IPHMetadata(
      &feature_engagement::kIPHAutofillExternalAccountProfileSuggestionFeature);
  PushSuggestions(client, kFocusedFieldId, {suggestion});
  ASSERT_EQ(1U, received_suggestions_.count);
  task_environment_.FastForwardBy(kBarrier + kEarlyTapDelay);

  mediator_.suggestionsEnabled = NO;
  task_environment_.FastForwardBy(kBarrier + kEarlyTapDelay);
  received_suggestions_ = nil;
  mediator_.suggestionsEnabled = YES;
  ASSERT_EQ(1U, received_suggestions_.count);

  task_environment_.FastForwardBy(kEarlyTapDelay);
  EXPECT_CALL(suggestion_delegate_, DidAcceptSuggestion).Times(0);
  __block BOOL rejected_completion_called = NO;
  [mediator_ didSelectSuggestion:received_suggestions_[0]
                         atIndex:0
                      completion:^{
                        rejected_completion_called = YES;
                      }];
  EXPECT_TRUE(rejected_completion_called);
  EXPECT_EQ(nil, pending_suggestion_handled_completion_);
  EXPECT_EQ(0, iph_selected_count);
  EXPECT_OCMOCK_VERIFY(rejectedNavigationHandlerMock);
  testing::Mock::VerifyAndClearExpectations(&suggestion_delegate_);

  id acceptedNavigationHandlerMock =
      OCMClassMock([FormInputAccessoryViewHandler class]);
  OCMExpect([acceptedNavigationHandlerMock closeKeyboardWithoutButtonPress]);
  [mediator_ injectFormNavigationHandler:acceptedNavigationHandlerMock];

  task_environment_.FastForwardBy(kBarrier - kEarlyTapDelay);
  EXPECT_CALL(suggestion_delegate_, DidAcceptSuggestion);
  __block BOOL accepted_completion_called = NO;
  [mediator_ didSelectSuggestion:received_suggestions_[0]
                         atIndex:0
                      completion:^{
                        accepted_completion_called = YES;
                      }];
  EXPECT_EQ(1, iph_selected_count);
  EXPECT_FALSE(accepted_completion_called);
  ASSERT_NE(nil, pending_suggestion_handled_completion_);
  pending_suggestion_handled_completion_();
  EXPECT_TRUE(accepted_completion_called);
  EXPECT_OCMOCK_VERIFY(acceptedNavigationHandlerMock);
  EXPECT_OCMOCK_VERIFY(providerMock);
}

// Tests that a deferred fill completion does not dismiss the keyboard after
// switching to a different active tab, while still running `completion`.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_DeferredCompletionDoesNotCloseKeyboardAfterTabSwitch) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  CapturePendingSuggestionHandledCompletion();
  id navigationHandlerMock =
      OCMClassMock([FormInputAccessoryViewHandler class]);
  OCMReject([navigationHandlerMock closeKeyboardWithoutButtonPress]);
  [mediator_ injectFormNavigationHandler:navigationHandlerMock];
  FocusField(kFocusedFieldId);
  CaptureAccessorySuggestions();
  PushSuggestions(client, kFocusedFieldId,
                  {autofill::Suggestion(
                      u"John Doe", autofill::SuggestionType::kAddressEntry)});
  ASSERT_EQ(1U, received_suggestions_.count);

  __block BOOL completion_called = NO;
  [mediator_ didSelectSuggestion:received_suggestions_[0]
                         atIndex:0
                      completion:^{
                        completion_called = YES;
                      }];
  ASSERT_NE(nil, pending_suggestion_handled_completion_);

  InsertAndActivateWebStateWithAutofill();
  pending_suggestion_handled_completion_();

  EXPECT_TRUE(completion_called);
  EXPECT_OCMOCK_VERIFY(navigationHandlerMock);
}

// Tests that a deferred fill completion does not dismiss the keyboard after
// the originating WebState is hidden, while still running `completion`.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_DeferredCompletionDoesNotCloseKeyboardWhenHidden) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  CapturePendingSuggestionHandledCompletion();
  id navigationHandlerMock =
      OCMClassMock([FormInputAccessoryViewHandler class]);
  OCMReject([navigationHandlerMock closeKeyboardWithoutButtonPress]);
  [mediator_ injectFormNavigationHandler:navigationHandlerMock];
  FocusField(kFocusedFieldId);
  CaptureAccessorySuggestions();
  PushSuggestions(client, kFocusedFieldId,
                  {autofill::Suggestion(
                      u"John Doe", autofill::SuggestionType::kAddressEntry)});
  ASSERT_EQ(1U, received_suggestions_.count);

  __block BOOL completion_called = NO;
  [mediator_ didSelectSuggestion:received_suggestions_[0]
                         atIndex:0
                      completion:^{
                        completion_called = YES;
                      }];
  ASSERT_NE(nil, pending_suggestion_handled_completion_);

  GetActiveFakeWebState()->WasHidden();
  pending_suggestion_handled_completion_();

  EXPECT_TRUE(completion_called);
  EXPECT_OCMOCK_VERIFY(navigationHandlerMock);
}

// Tests that a deferred fill completion invoked on WebState destruction does
// not dismiss the keyboard while still running `completion`.
TEST_F(
    FormInputAccessoryMediatorTest,
    BAMSuggestionFlow_DeferredCompletionDoesNotCloseKeyboardWhenWebStateDestroyed) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  id navigationHandlerMock =
      OCMClassMock([FormInputAccessoryViewHandler class]);
  OCMReject([navigationHandlerMock closeKeyboardWithoutButtonPress]);
  [mediator_ injectFormNavigationHandler:navigationHandlerMock];
  FocusField(kFocusedFieldId);
  CaptureAccessorySuggestions();
  PushSuggestions(client, kFocusedFieldId,
                  {autofill::Suggestion(
                      u"John Doe", autofill::SuggestionType::kAddressEntry)});
  ASSERT_EQ(1U, received_suggestions_.count);

  __block BOOL completion_called = NO;
  [mediator_ didSelectSuggestion:received_suggestions_[0]
                         atIndex:0
                      completion:^{
                        completion_called = YES;
                      }];
  EXPECT_FALSE(completion_called);

  CloseActiveWebState();

  EXPECT_TRUE(completion_called);
  EXPECT_OCMOCK_VERIFY(navigationHandlerMock);
}

// Tests that a deferred fill completion does not dismiss the keyboard after
// the mediator is disconnected, while still running `completion`.
TEST_F(
    FormInputAccessoryMediatorTest,
    BAMSuggestionFlow_DeferredCompletionDoesNotCloseKeyboardWhenDisconnected) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  CapturePendingSuggestionHandledCompletion();
  id navigationHandlerMock =
      OCMClassMock([FormInputAccessoryViewHandler class]);
  OCMReject([navigationHandlerMock closeKeyboardWithoutButtonPress]);
  [mediator_ injectFormNavigationHandler:navigationHandlerMock];
  FocusField(kFocusedFieldId);
  CaptureAccessorySuggestions();
  PushSuggestions(client, kFocusedFieldId,
                  {autofill::Suggestion(
                      u"John Doe", autofill::SuggestionType::kAddressEntry)});
  ASSERT_EQ(1U, received_suggestions_.count);

  __block BOOL completion_called = NO;
  [mediator_ didSelectSuggestion:received_suggestions_[0]
                         atIndex:0
                      completion:^{
                        completion_called = YES;
                      }];
  ASSERT_NE(nil, pending_suggestion_handled_completion_);

  [mediator_ disconnect];
  pending_suggestion_handled_completion_();

  EXPECT_TRUE(completion_called);
  EXPECT_OCMOCK_VERIFY(navigationHandlerMock);
}

// Tests that a rejected tap (e.g. on an unacceptable loading chip) does not
// clobber an already-armed fill completion on `AutofillAgent`.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_RejectedTapDoesNotClobberInFlightCompletion) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  CapturePendingSuggestionHandledCompletion();
  id navigationHandlerMock =
      OCMClassMock([FormInputAccessoryViewHandler class]);
  OCMExpect([navigationHandlerMock closeKeyboardWithoutButtonPress]);
  [mediator_ injectFormNavigationHandler:navigationHandlerMock];
  FocusField(kFocusedFieldId);
  CaptureAccessorySuggestions();

  autofill::Suggestion loading_suggestion(
      u"Loading", autofill::SuggestionType::kAddressEntry);
  loading_suggestion.acceptability =
      autofill::Suggestion::Acceptability::kUnselectableAndUnacceptable;
  PushSuggestions(client, kFocusedFieldId,
                  {autofill::Suggestion(
                       u"John Doe", autofill::SuggestionType::kAddressEntry),
                   std::move(loading_suggestion)});
  ASSERT_EQ(2U, received_suggestions_.count);

  EXPECT_CALL(suggestion_delegate_, DidAcceptSuggestion).Times(1);
  __block BOOL first_completion_called = NO;
  [mediator_ didSelectSuggestion:received_suggestions_[0]
                         atIndex:0
                      completion:^{
                        first_completion_called = YES;
                      }];
  EXPECT_FALSE(first_completion_called);
  ASSERT_NE(nil, pending_suggestion_handled_completion_);

  __block BOOL rejected_completion_called = NO;
  [mediator_ didSelectSuggestion:received_suggestions_[1]
                         atIndex:1
                      completion:^{
                        rejected_completion_called = YES;
                      }];
  EXPECT_TRUE(rejected_completion_called);
  EXPECT_FALSE(first_completion_called);
  ASSERT_NE(nil, pending_suggestion_handled_completion_);

  pending_suggestion_handled_completion_();
  EXPECT_TRUE(first_completion_called);
  EXPECT_OCMOCK_VERIFY(navigationHandlerMock);
}

// Tests that accepting a pushed suggestion with an `acceptanceA11yAnnouncement`
// posts a queued `UIAccessibilityAnnouncementNotification` after a 1s delay.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_PostsDelayedAcceptanceA11yAnnouncement) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  CapturePendingSuggestionHandledCompletion();
  FocusField(kFocusedFieldId);
  CaptureAccessorySuggestions();

  __block int posted_count = 0;
  __block UIAccessibilityNotifications posted_notification = 0;
  __block id posted_argument = nil;
  [mediator_ injectAccessibilityNotificationPoster:^(
                 UIAccessibilityNotifications notification, id argument) {
    ++posted_count;
    posted_notification = notification;
    posted_argument = argument;
  }];

  autofill::Suggestion suggestion(u"John Doe",
                                  autofill::SuggestionType::kAddressEntry);
  suggestion.acceptance_a11y_announcement = u"Address filled";
  PushSuggestions(client, kFocusedFieldId, {std::move(suggestion)});
  ASSERT_EQ(1U, received_suggestions_.count);

  EXPECT_CALL(suggestion_delegate_, DidAcceptSuggestion).Times(1);
  [mediator_ didSelectSuggestion:received_suggestions_[0]
                         atIndex:0
                      completion:nil];

  // Announcement must not fire before the 1s queue delay elapses.
  EXPECT_EQ(0, posted_count);
  task_environment_.FastForwardBy(base::Milliseconds(999));
  EXPECT_EQ(0, posted_count);

  task_environment_.FastForwardBy(base::Milliseconds(1));
  ASSERT_EQ(1, posted_count);
  EXPECT_EQ(UIAccessibilityAnnouncementNotification, posted_notification);
  ASSERT_TRUE([posted_argument isKindOfClass:[NSAttributedString class]]);
  NSAttributedString* message =
      base::apple::ObjCCastStrict<NSAttributedString>(posted_argument);
  EXPECT_NSEQ(@"Address filled", message.string);
  EXPECT_NSEQ(@YES,
              [message attribute:UIAccessibilitySpeechAttributeQueueAnnouncement
                         atIndex:0
                  effectiveRange:nullptr]);
}

// Tests that `onPersonalDataChanged` skips re-querying a blurred field.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_PersonalDataChangeDoesNotRequeryBlurredField) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  FocusField(kFocusedFieldId);
  PushSuggestions(client, kFocusedFieldId,
                  {autofill::Suggestion(
                      u"John Doe", autofill::SuggestionType::kAddressEntry)});

  FormActivityParams blur_params = CreateFocusParams(kFocusedFieldId);
  blur_params.type = FormActivityParams::ActivityType::kBlur;
  autofill::TestFormActivityTabHelper(GetActiveFakeWebState())
      .FormActivityRegistered(main_frame_.get(), blur_params);

  provider_ = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectProvider:provider_];
  OCMReject([provider_ retrieveSuggestionsForForm:blur_params
                                         webState:static_cast<web::WebState*>(
                                                      [OCMArg anyPointer])
                         accessoryViewUpdateBlock:[OCMArg any]])
      .ignoringNonObjectArgs();

  personal_data_manager_->NotifyPersonalDataObserver();
  EXPECT_OCMOCK_VERIFY(provider_);
}

// Tests that `keyboardWillShow:` skips re-querying a blurred field.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_KeyboardWillShowDoesNotRequeryBlurredField) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  FocusField(kFocusedFieldId);
  PushSuggestions(client, kFocusedFieldId,
                  {autofill::Suggestion(
                      u"John Doe", autofill::SuggestionType::kAddressEntry)});

  FormActivityParams blur_params = CreateFocusParams(kFocusedFieldId);
  blur_params.type = FormActivityParams::ActivityType::kBlur;
  autofill::TestFormActivityTabHelper(GetActiveFakeWebState())
      .FormActivityRegistered(main_frame_.get(), blur_params);

  provider_ = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectProvider:provider_];
  OCMReject([provider_ retrieveSuggestionsForForm:blur_params
                                         webState:static_cast<web::WebState*>(
                                                      [OCMArg anyPointer])
                         accessoryViewUpdateBlock:[OCMArg any]])
      .ignoringNonObjectArgs();

  PostKeyboardWillShowNotifications();
  EXPECT_OCMOCK_VERIFY(provider_);
}

// Tests that non-password pulls do not redundantly re-render pushed Autofill
// suggestions when no cached password suggestions existed, while clearing an
// earlier password cache still re-renders.
TEST_F(
    FormInputAccessoryMediatorTest,
    BAMSuggestionFlow_NonPasswordPullReRendersOnlyWhenClearingPasswordCache) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  TestFormSuggestionProvider* passwordProvider =
      [[TestFormSuggestionProvider alloc] init];
  [passwordProvider setType:SuggestionProviderTypePassword];
  FormSuggestion* passwordSuggestion =
      [FormSuggestion copy:CreateFormSuggestion(@"password_user")
              andSetParams:CreateFocusParams(kFocusedFieldId)
                  provider:passwordProvider];
  SetUpProviderWithSuggestions(CreateFocusParams(kFocusedFieldId),
                               @[ passwordSuggestion ]);
  id<FormInputSuggestionsProvider> typedProvider = provider_;
  OCMStub([typedProvider type]).andReturn(SuggestionProviderTypePassword);
  __block int render_calls = 0;
  OCMStub([consumer_
      showAccessorySuggestions:[OCMArg
                                   checkWithBlock:^BOOL(NSArray* suggestions) {
                                     ++render_calls;
                                     received_suggestions_ = suggestions;
                                     return YES;
                                   }]]);

  FocusField(kFocusedFieldId);
  ASSERT_NSEQ(@[ passwordSuggestion ], received_suggestions_);

  // Push Autofill suggestions for the same field, then replace the pull result
  // with `@[]`; clearing `_cachedPasswordSuggestions` must re-render so the
  // pushed chip appears.
  PushSuggestions(client, kFocusedFieldId,
                  {autofill::Suggestion(
                      u"John Doe", autofill::SuggestionType::kAddressEntry)});
  received_suggestions_ = nil;
  SetUpProviderWithSuggestions(CreateFocusParams(kFocusedFieldId), @[]);
  FocusField(kFocusedFieldId);
  ASSERT_EQ(1U, received_suggestions_.count);
  EXPECT_NSEQ(@"John Doe", received_suggestions_[0].value);

  // Subsequent non-password pulls when `_cachedPasswordSuggestions` stays empty
  // must not re-render pushed Autofill suggestions.
  NSMutableArray<FormSuggestionsReadyCompletion>* pending_completions =
      SetUpProviderWithPendingSuggestionQueries(
          CreateFocusParams(kFocusedFieldId));
  FocusField(kFocusedFieldId);
  ASSERT_EQ(1U, pending_completions.count);

  render_calls = 0;
  pending_completions[0](@[], provider_);
  EXPECT_EQ(0, render_calls);
}

// Tests that pushed Autofill suggestions arriving after a field blur are hidden
// with `kEndEditing` instead of rendering on the blurred field.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_LatePushedSuggestionsAfterBlurAreHidden) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  FocusField(kFocusedFieldId);

  FormActivityParams blur_params = CreateFocusParams(kFocusedFieldId);
  blur_params.type = FormActivityParams::ActivityType::kBlur;
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         blur_params);

  CaptureAccessorySuggestions();
  EXPECT_CALL(
      suggestion_delegate_,
      OnSuggestionsHidden(autofill::SuggestionHidingReason::kEndEditing));
  PushSuggestions(client, kFocusedFieldId,
                  {autofill::Suggestion(
                      u"John Doe", autofill::SuggestionType::kAddressEntry)});

  EXPECT_FALSE(client->suggestion_controller().is_showing());
  ASSERT_NE(nil, received_suggestions_);
  EXPECT_EQ(0U, received_suggestions_.count);
}

// Tests that `kBlur` while `suggestionsEnabled` is `NO` (e.g. Manual Fill)
// leaves pushed suggestions intact until `suggestionsEnabled` is restored, and
// a subsequent blur while enabled hides them.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_BlurWhileSuggestionsDisabledKeepsSuggestions) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  FocusField(kFocusedFieldId);
  CaptureAccessorySuggestions();
  PushSuggestions(client, kFocusedFieldId,
                  {autofill::Suggestion(
                      u"John Doe", autofill::SuggestionType::kAddressEntry)});
  ASSERT_EQ(1U, received_suggestions_.count);

  mediator_.suggestionsEnabled = NO;
  EXPECT_CALL(suggestion_delegate_, OnSuggestionsHidden).Times(0);
  FormActivityParams blur_params = CreateFocusParams(kFocusedFieldId);
  blur_params.type = FormActivityParams::ActivityType::kBlur;
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         blur_params);
  EXPECT_TRUE(client->suggestion_controller().is_showing());

  received_suggestions_ = nil;
  mediator_.suggestionsEnabled = YES;
  ASSERT_EQ(1U, received_suggestions_.count);
  EXPECT_NSEQ(@"John Doe", received_suggestions_[0].value);

  EXPECT_CALL(
      suggestion_delegate_,
      OnSuggestionsHidden(autofill::SuggestionHidingReason::kEndEditing));
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         blur_params);
  EXPECT_FALSE(client->suggestion_controller().is_showing());
}

// Tests that `shouldOverrideUserGestureForFocusParams:` ignores incomplete
// (`input_missing`) focuses and null `FieldRendererId()` values.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_NullFieldIdAndMissingInputRefocusNotOverridden) {
  EnableBAMSuggestionFlow();
  provider_ = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectProvider:provider_];

  FormActivityParams valid_params = CreateFocusParams(kFocusedFieldId);
  valid_params.has_user_gesture = true;
  OCMExpect([provider_ retrieveSuggestionsForForm:valid_params
                                         webState:GetActiveFakeWebState()
                         accessoryViewUpdateBlock:[OCMArg any]]);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         valid_params);
  EXPECT_OCMOCK_VERIFY(provider_);

  provider_ = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectProvider:provider_];
  OCMReject([provider_
                retrieveSuggestionsForForm:CreateFocusParams(kFocusedFieldId)
                                  webState:nullptr
                  accessoryViewUpdateBlock:[OCMArg any]])
      .ignoringNonObjectArgs();

  base::HistogramTester histogram_tester;
  FormActivityParams missing_input_refocus = CreateFocusParams(kFocusedFieldId);
  missing_input_refocus.has_user_gesture = false;
  missing_input_refocus.input_missing = true;
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         missing_input_refocus);
  histogram_tester.ExpectUniqueSample(
      autofill::kFormInputAccessoryActivityOutcomeHistogram,
      autofill::FormInputAccessoryActivityOutcome::kUntrustedFocus, 1);
  EXPECT_OCMOCK_VERIFY(provider_);

  provider_ = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectProvider:provider_];
  FormActivityParams null_field_focus = CreateFocusParams(FieldRendererId());
  null_field_focus.has_user_gesture = true;
  OCMExpect([provider_ retrieveSuggestionsForForm:null_field_focus
                                         webState:GetActiveFakeWebState()
                         accessoryViewUpdateBlock:[OCMArg any]]);
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         null_field_focus);
  EXPECT_OCMOCK_VERIFY(provider_);

  provider_ = OCMProtocolMock(@protocol(FormInputSuggestionsProvider));
  [mediator_ injectProvider:provider_];
  OCMReject([provider_
                retrieveSuggestionsForForm:CreateFocusParams(FieldRendererId())
                                  webState:nullptr
                  accessoryViewUpdateBlock:[OCMArg any]])
      .ignoringNonObjectArgs();
  FormActivityParams null_field_refocus = CreateFocusParams(FieldRendererId());
  null_field_refocus.has_user_gesture = false;
  test_form_activity_tab_helper_->FormActivityRegistered(main_frame_.get(),
                                                         null_field_refocus);
  EXPECT_OCMOCK_VERIFY(provider_);
}

// Tests that `onPersonalDataChanged` evicts `kIban` suggestions with
// `kStaleData` and leaves non-`PersonalDataManager` products untouched.
TEST_F(FormInputAccessoryMediatorTest,
       BAMSuggestionFlow_PersonalDataChangedEvictsIbanOnly) {
  EnableBAMSuggestionFlow();
  autofill::ChromeAutofillClientIOS* client = SetUpSuggestionController();
  FocusField(kFocusedFieldId);

  ON_CALL(suggestion_delegate_, GetMainFillingProduct)
      .WillByDefault(testing::Return(autofill::FillingProduct::kIban));
  PushSuggestions(
      client, kFocusedFieldId,
      {autofill::Suggestion(u"IBAN", autofill::SuggestionType::kIbanEntry)});
  ASSERT_TRUE(client->suggestion_controller().is_showing());

  EXPECT_CALL(
      suggestion_delegate_,
      OnSuggestionsHidden(autofill::SuggestionHidingReason::kStaleData));
  personal_data_manager_->NotifyPersonalDataObserver();
  EXPECT_FALSE(client->suggestion_controller().is_showing());

  ON_CALL(suggestion_delegate_, GetMainFillingProduct)
      .WillByDefault(testing::Return(autofill::FillingProduct::kAutofillAi));
  PushSuggestions(client, kFocusedFieldId,
                  {autofill::Suggestion(
                      u"Passport", autofill::SuggestionType::kFillAutofillAi)});
  ASSERT_TRUE(client->suggestion_controller().is_showing());

  EXPECT_CALL(suggestion_delegate_, OnSuggestionsHidden).Times(0);
  personal_data_manager_->NotifyPersonalDataObserver();
  EXPECT_TRUE(client->suggestion_controller().is_showing());
}
