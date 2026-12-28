// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/passwords/bottom_sheet/coordinator/credential_suggestion_bottom_sheet_mediator.h"

#import <memory>
#import <utility>

#import "base/apple/foundation_util.h"
#import "base/base64.h"
#import "base/rand_util.h"
#import "base/run_loop.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/metrics/user_action_tester.h"
#import "base/test/run_until.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "components/autofill/core/common/form_data.h"
#import "components/autofill/core/common/form_field_data.h"
#import "components/autofill/core/common/password_form_fill_data.h"
#import "components/autofill/core/common/unique_ids.h"
#import "components/autofill/ios/browser/autofill_util.h"
#import "components/autofill/ios/browser/form_suggestion.h"
#import "components/autofill/ios/browser/form_suggestion_provider.h"
#import "components/autofill/ios/form_util/child_frame_registrar.h"
#import "components/autofill/ios/form_util/form_activity_params.h"
#import "components/keyed_service/core/service_access_type.h"
#import "components/password_manager/core/browser/features/password_features.h"
#import "components/password_manager/core/browser/passkey_credential.h"
#import "components/password_manager/core/browser/password_form.h"
#import "components/password_manager/core/browser/password_manager.h"
#import "components/password_manager/core/browser/password_manager_test_utils.h"
#import "components/password_manager/core/browser/password_store/password_form_converters.h"
#import "components/password_manager/core/browser/password_store/test_password_store.h"
#import "components/password_manager/core/browser/password_string.h"
#import "components/password_manager/core/browser/ui/credential_ui_entry.h"
#import "components/password_manager/ios/ios_password_manager_driver_factory.h"
#import "components/password_manager/ios/password_manager_java_script_feature.h"
#import "components/password_manager/ios/shared_password_controller.h"
#import "components/password_manager/ios/test_helpers.h"
#import "components/prefs/pref_registry_simple.h"
#import "components/prefs/pref_service.h"
#import "components/strings/grit/components_strings.h"
#import "components/sync/protocol/webauthn_credential_specifics.pb.h"
#import "components/webauthn/core/browser/test_passkey_model.h"
#import "components/webauthn/ios/fake_ios_passkey_client.h"
#import "components/webauthn/ios/features.h"
#import "components/webauthn/ios/ios_webauthn_credentials_delegate.h"
#import "components/webauthn/ios/ios_webauthn_credentials_delegate_factory.h"
#import "components/webauthn/ios/passkey_java_script_feature.h"
#import "components/webauthn/ios/passkey_request_params.h"
#import "components/webauthn/ios/passkey_suggestion_utils.h"
#import "components/webauthn/ios/passkey_tab_helper.h"
#import "components/webauthn/ios/passkey_test_util.h"
#import "device/fido/public/public_key_credential_rp_entity.h"
#import "ios/chrome/browser/autofill/model/form_suggestion_tab_helper.h"
#import "ios/chrome/browser/favicon/model/favicon_service_factory.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_favicon_loader_factory.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_large_icon_service_factory.h"
#import "ios/chrome/browser/history/model/history_service_factory.h"
#import "ios/chrome/browser/passwords/bottom_sheet/coordinator/credential_suggestion_bottom_sheet_mediator_base+Subclassing.h"
#import "ios/chrome/browser/passwords/bottom_sheet/coordinator/password_suggestion_bottom_sheet_exit_reason.h"
#import "ios/chrome/browser/passwords/bottom_sheet/ui/credential_suggestion_bottom_sheet_consumer.h"
#import "ios/chrome/browser/passwords/bottom_sheet/ui/credential_suggestion_bottom_sheet_presenter.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_account_password_store_factory.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_password_check_manager.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_password_check_manager_factory.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_profile_password_store_factory.h"
#import "ios/chrome/browser/passwords/model/password_tab_helper.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/test/fake_web_state_list_delegate.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_opener.h"
#import "ios/chrome/common/ui/reauthentication/reauthentication_protocol.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/js_test_util.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/web_state.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util_mac.h"
#import "ui/base/page_transition_types.h"
#import "url/gurl.h"

namespace {

constexpr char kTestUrl[] = "https://foo.com";
constexpr char kFillDataUsername[] = "donut.guy@gmail.com";
constexpr char kFillDataPassword[] = "super!secret";
constexpr char kMainFrameId[] = "11111111111111111111111111111111";
constexpr char kRemoteFrameId[] = "22222222222222222222222222222222";
constexpr autofill::FormRendererId kFormRendererId(1);
constexpr autofill::FieldRendererId kUsernameFieldRendererId(2);
constexpr autofill::FieldRendererId kPasswordFieldRendererId(3);

constexpr char kTestRpId[] = "foo.com";
constexpr char kTestUsername1[] = "user1@gmail.com";
constexpr char kTestDisplayName1[] = "User One";
constexpr char kTestUsername2[] = "user2@gmail.com";

// Creates suggestion for a single username form.
FormSuggestion* SuggestionForSingleUsernameForm() {
  return [FormSuggestion
             suggestionWithValue:@"foo"
              displayDescription:nil
                            icon:nil
                            type:autofill::SuggestionType::kAutocompleteEntry
                         payload:autofill::Suggestion::Payload()
                  requiresReauth:NO
      acceptanceA11yAnnouncement:nil
                        metadata:{.is_single_username_form = true}];
}

// Gets the primary action label localized string for password fill.
NSString* PrimaryActionLabelForPasswordFill() {
  return l10n_util::GetNSString(IDS_IOS_CREDENTIAL_BOTTOM_SHEET_USE_PASSWORD);
}

// Gets the primary action label localized string for password fill.
NSString* PrimaryActionLabelForUsernameFill() {
  return l10n_util::GetNSString(IDS_IOS_CREDENTIAL_BOTTOM_SHEET_CONTINUE);
}

// Creates PasswordFormFillData to be processed for offering password
// suggestions.
autofill::PasswordFormFillData CreatePasswordFillData(
    autofill::FormRendererId form_renderer_id,
    autofill::FieldRendererId username_renderer_id,
    autofill::FieldRendererId password_renderer_id) {
  autofill::PasswordFormFillData form_fill_data;
  test_helpers::SetPasswordFormFillData(
      kTestUrl, "", form_renderer_id.value(), "", username_renderer_id.value(),
      kFillDataUsername, "", password_renderer_id.value(), kFillDataPassword,
      nullptr, nullptr, &form_fill_data);
  return form_fill_data;
}

}  // namespace

// Expose internal functions for testing purposes.
@interface CredentialSuggestionBottomSheetMediator ()

- (void)disconnect;
- (void)fetchCredentialsForForm:(autofill::FormRendererId)formId
                       webState:(web::WebState*)webState;
- (void)selectSuggestion:(FormSuggestion*)suggestion
                 atIndex:(NSInteger)index
              completion:(ProceduralBlock)completion;

@end

// Test provider that records invocations of its interface methods.
@interface CredentialSuggestionBottomSheetMediatorTestSuggestionProvider
    : NSObject <FormSuggestionProvider>

@property(weak, nonatomic, readonly) FormSuggestion* suggestion;
@property(nonatomic, assign) NSInteger index;
@property(weak, nonatomic, readonly) NSString* formName;
@property(weak, nonatomic, readonly) NSString* fieldIdentifier;
@property(weak, nonatomic, readonly) NSString* frameID;
@property(nonatomic, assign) BOOL selected;
@property(nonatomic, assign) BOOL askedIfSuggestionsAvailable;
@property(nonatomic, assign) BOOL askedForSuggestions;
@property(nonatomic, assign) SuggestionProviderType type;
@property(nonatomic, readonly) autofill::FillingProduct mainFillingProduct;

// YES if the suggestion provider is used to provide suggestions on a single
// username form.
@property(nonatomic, readonly) BOOL forSingleUsernameForm;

// Creates a test provider with default suggestions.
+ (instancetype)providerWithSuggestions;

- (instancetype)initWithSuggestions:(NSArray<FormSuggestion*>*)suggestions;

@end

@implementation CredentialSuggestionBottomSheetMediatorTestSuggestionProvider {
  NSArray<FormSuggestion*>* _suggestions;
  NSString* _formName;
  autofill::FormRendererId _formRendererID;
  NSString* _fieldIdentifier;
  autofill::FieldRendererId _fieldRendererID;
  NSString* _frameID;
  FormSuggestion* _suggestion;
}

@synthesize selected = _selected;
@synthesize askedIfSuggestionsAvailable = _askedIfSuggestionsAvailable;
@synthesize askedForSuggestions = _askedForSuggestions;

+ (instancetype)providerWithSuggestions {
  NSArray<FormSuggestion*>* suggestions = @[
    [FormSuggestion
        suggestionWithValue:@"foo"
         displayDescription:nil
                       icon:nil
                       type:autofill::SuggestionType::kAutocompleteEntry
                    payload:autofill::Suggestion::Payload()
             requiresReauth:NO],
    [FormSuggestion suggestionWithValue:@"bar"
                     displayDescription:nil
                                   icon:nil
                                   type:autofill::SuggestionType::kAddressEntry
                                payload:autofill::Suggestion::Payload()
                         requiresReauth:NO]
  ];
  return [[CredentialSuggestionBottomSheetMediatorTestSuggestionProvider alloc]
      initWithSuggestions:suggestions];
}

- (instancetype)initWithSuggestions:(NSArray<FormSuggestion*>*)suggestions {
  self = [super init];
  if (self) {
    _suggestions = [suggestions copy];
    _type = SuggestionProviderTypeUnknown;
    // Detect whether the suggestions were set up for a single username form,
    // based on the content of the suggestions.
    for (FormSuggestion* suggestion in _suggestions) {
      _forSingleUsernameForm =
          _forSingleUsernameForm || suggestion.metadata.is_single_username_form;
    }
  }
  return self;
}

- (NSString*)formName {
  return _formName;
}

- (NSString*)fieldIdentifier {
  return _fieldIdentifier;
}

- (NSString*)frameID {
  return _frameID;
}

- (FormSuggestion*)suggestion {
  return _suggestion;
}

- (void)checkIfSuggestionsAvailableForForm:
            (FormSuggestionProviderQuery*)formQuery
                            hasUserGesture:(BOOL)hasUserGesture
                                  webState:(web::WebState*)webState
                         completionHandler:
                             (SuggestionsAvailableCompletion)completion {
  self.askedIfSuggestionsAvailable = YES;
  completion([_suggestions count] > 0);
}

- (void)retrieveSuggestionsForForm:(FormSuggestionProviderQuery*)formQuery
                          webState:(web::WebState*)webState
                 completionHandler:(SuggestionsReadyCompletion)completion {
  self.askedForSuggestions = YES;
  completion(_suggestions, self);
}

- (void)didSelectSuggestion:(FormSuggestion*)suggestion
                    atIndex:(NSInteger)index
                       form:(NSString*)formName
             formRendererID:(autofill::FormRendererId)formRendererID
            fieldIdentifier:(NSString*)fieldIdentifier
            fieldRendererID:(autofill::FieldRendererId)fieldRendererID
                    frameID:(NSString*)frameID
          completionHandler:(SuggestionHandledCompletion)completion {
  self.selected = YES;
  _suggestion = suggestion;
  _index = index;
  _formName = [formName copy];
  _formRendererID = formRendererID;
  _fieldIdentifier = [fieldIdentifier copy];
  _fieldRendererID = fieldRendererID;
  _frameID = [frameID copy];
  completion();
}

@end

class CredentialSuggestionBottomSheetMediatorTest : public PlatformTest {
 protected:
  CredentialSuggestionBottomSheetMediatorTest()
      : web_state_(std::make_unique<web::FakeWebState>()),
        web_state_ptr_(web_state_.get()) {
    web_state_list_ = std::make_unique<WebStateList>(&web_state_list_delegate_);
  }

  void SetUp() override {
    webauthn::SetUpNavigationStateForWebState(web_state_.get(), GURL(kTestUrl));

    // Set up the Profile used by the webstate.
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(ios::FaviconServiceFactory::GetInstance(),
                              ios::FaviconServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        IOSChromeLargeIconServiceFactory::GetInstance(),
        IOSChromeLargeIconServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        IOSChromeFaviconLoaderFactory::GetInstance(),
        IOSChromeFaviconLoaderFactory::GetDefaultFactory());
    builder.AddTestingFactory(ios::HistoryServiceFactory::GetInstance(),
                              ios::HistoryServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        IOSChromeProfilePasswordStoreFactory::GetInstance(),
        base::BindOnce(&password_manager::BuildPasswordStore<
                       password_manager::TestPasswordStore>));
    profile_ = std::move(builder).Build();

    web_state_->SetBrowserState(profile_.get());

    // Set up the javascript feature manager for the profile so no-op JS calls
    // can be made on the fake frame.
    web::test::OverrideJavaScriptFeatures(
        profile_.get(),
        {password_manager::PasswordManagerJavaScriptFeature::GetInstance(),
         webauthn::PasskeyJavaScriptFeature::GetInstance()});

    // Set up the frames manager so frames can be used.
    auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
    frames_manager_ptr_ = frames_manager.get();
    web_state_->SetWebFramesManager(web::ContentWorld::kIsolatedWorld,
                                    std::move(frames_manager));
    web_state_->SetWebFramesManager(
        web::ContentWorld::kPageContentWorld,
        std::make_unique<web::FakeWebFramesManager>());

    // Create the PasswordTabHelper so the credential suggestion provider is
    // available.
    PasswordTabHelper::CreateForWebState(web_state_.get());

    consumer_ =
        OCMProtocolMock(@protocol(CredentialSuggestionBottomSheetConsumer));
    presenter_ = OCMStrictProtocolMock(
        @protocol(CredentialSuggestionBottomSheetPresenter));

    params_.frame_id = kMainFrameId;
    params_.form_name = "form";
    params_.form_renderer_id = kFormRendererId;
    params_.field_renderer_id = kUsernameFieldRendererId;
    params_.field_identifier = "field_id";
    params_.field_type = autofill::FormActivityParams::FieldType::kSelectOne;
    params_.type = autofill::FormActivityParams::ActivityType::kFocus;
    // Set the value to be empty so all the suggestions can be offered without
    // doing any filtering based on prefix matching.
    params_.value = "";
    params_.input_missing = false;

    suggestion_providers_ = @[];
  }

  void TearDown() override {
    [mediator_ disconnect];
    EXPECT_OCMOCK_VERIFY(consumer_);
    EXPECT_OCMOCK_VERIFY(presenter_);

    // Reset to avoid dangling pointer issues during teardown.
    task_environment_.RunUntilIdle();
    mediator_ = nil;
    ResetWebStateList();
    passkey_model_.reset();
  }

  void ResetWebStateList() {
    web_state_ptr_ = nullptr;
    main_frame_ptr_ = nullptr;
    frames_manager_ptr_ = nullptr;
    web_state_list_.reset();
  }

  void CreateMediator() {
    // Create the FormSuggestionTabHelper with test providers used by the
    // credential bottom sheet v1.
    FormSuggestionTabHelper::CreateForWebState(web_state_.get(),
                                               suggestion_providers_);

    web_state_list_->InsertWebState(
        std::move(web_state_),
        WebStateList::InsertionParams::Automatic().Activate());

    // Create a frame so credential suggestions can be provided for that frame.
    auto main_frame = web::FakeWebFrame::Create(
        kMainFrameId, /*is_main_frame=*/true, GURL(kTestUrl));
    main_frame_ptr_ = main_frame.get();
    main_frame_ptr_->set_browser_state(profile_.get());
    frames_manager_ptr_->AddWebFrame(std::move(main_frame));

    store_ =
        base::WrapRefCounted(static_cast<password_manager::TestPasswordStore*>(
            IOSChromeProfilePasswordStoreFactory::GetForProfile(
                profile_.get(), ServiceAccessType::EXPLICIT_ACCESS)
                .get()));

    // Set up the fill data for the real credential suggestion provider.
    if ([suggestion_providers_ count] > 0) {
      ASSERT_EQ(1u, [suggestion_providers_ count]);
      CredentialSuggestionBottomSheetMediatorTestSuggestionProvider* provider =
          base::apple::ObjCCastStrict<
              CredentialSuggestionBottomSheetMediatorTestSuggestionProvider>(
              [suggestion_providers_ objectAtIndex:0]);
      SetUpFillDataInPasswordManager(provider.forSingleUsernameForm);
    }

    mediator_ = [[CredentialSuggestionBottomSheetMediator alloc]
          initWithWebStateList:web_state_list_.get()
                 faviconLoader:IOSChromeFaviconLoaderFactory::GetForProfile(
                                   profile_.get())
                   prefService:profile_->GetPrefs()
                        params:params_
                  reauthModule:nil
          profilePasswordStore:store_
          accountPasswordStore:nullptr
        sharedURLLoaderFactory:nullptr
             engagementTracker:nil];

    // Run the queued JS feature callback.
    base::RunLoop().RunUntilIdle();
  }

  // Creates the bottom sheet mediator with custom suggestions `providers`.
  void CreateMediatorWithSuggestions(
      NSArray<id<FormSuggestionProvider>>* providers) {
    suggestion_providers_ = providers;
    CreateMediator();
  }

  // Creates the bottom sheet mediator with the default suggestions providers.
  void CreateMediatorWithDefaultSuggestions() {
    CreateMediatorWithSuggestions(
        @[ [CredentialSuggestionBottomSheetMediatorTestSuggestionProvider
            providerWithSuggestions] ]);
  }

  void SetUpFillDataInPasswordManager(bool for_single_username_form) {
    SharedPasswordController* shared_password_controller =
        PasswordTabHelper::FromWebState(web_state_ptr_)
            ->GetSharedPasswordController();

    // Set up the fill data based on whether or not the form is a single
    // username form. Single username forms do not have a renderer id for their
    // password field.
    autofill::PasswordFormFillData fill_data =
        for_single_username_form
            ? CreatePasswordFillData(kFormRendererId, kUsernameFieldRendererId,
                                     autofill::FieldRendererId(0))
            : CreatePasswordFillData(kFormRendererId, kUsernameFieldRendererId,
                                     kPasswordFieldRendererId);

    [shared_password_controller
        processPasswordFormFillData:fill_data
                         forFrameId:kMainFrameId
                        isMainFrame:YES
                  forSecurityOrigin:main_frame_ptr_->GetSecurityOrigin()];
  }

  // Configures passkeys in the WebState's mock credentials delegate.
  void SetUpMockPasskeyDelegate(const std::vector<uint8_t>& credential_id,
                                const std::vector<uint8_t>& user_id,
                                const std::string& username,
                                const std::string& display_name) {
    web_state_list_->InsertWebState(
        std::move(web_state_),
        WebStateList::InsertionParams::Automatic().Activate());

    webauthn::IOSWebAuthnCredentialsDelegateFactory* delegateFactory =
        webauthn::IOSWebAuthnCredentialsDelegateFactory::GetFactory(
            web_state_ptr_);
    webauthn::IOSWebAuthnCredentialsDelegate* delegate =
        delegateFactory->GetDelegateForFrameId(kMainFrameId);
    ASSERT_TRUE(delegate);

    std::vector<password_manager::PasskeyCredential> passkeys = {
        password_manager::PasskeyCredential(
            password_manager::PasskeyCredential::Source::kICloudKeychain,
            password_manager::PasskeyCredential::RpId(kTestRpId),
            password_manager::PasskeyCredential::CredentialId(credential_id),
            password_manager::PasskeyCredential::UserId(user_id),
            password_manager::PasskeyCredential::Username(username),
            password_manager::PasskeyCredential::DisplayName(display_name))};
    delegate->OnCredentialsReceived(std::move(passkeys), "request_id",
                                    /*is_conditional=*/true);
  }

  // Stubs `-retrieveSuggestionsForForm:` on the `SharedPasswordController` to
  // return the specified `suggestions` and initializes the bottom sheet
  // mediator. Returns the mock controller object.
  OCMockObject* SetupSuggestionsMockAndInitialize(
      NSArray<FormSuggestion*>* suggestions) {
    SharedPasswordController* controller =
        PasswordTabHelper::FromWebState(web_state_ptr_)
            ->GetSharedPasswordController();
    EXPECT_TRUE(controller);
    if (!controller) {
      return nil;
    }
    id mockController = OCMPartialMock(controller);

    OCMStub([mockController
                retrieveSuggestionsForForm:[OCMArg any]
                                  webState:static_cast<web::WebState*>(
                                               [OCMArg anyPointer])
                         completionHandler:[OCMArg any]])
        .andDo(^(NSInvocation* invocation) {
          void* raw_handler = nullptr;
          [invocation getArgument:&raw_handler atIndex:4];
          SuggestionsReadyCompletion completionHandler =
              (__bridge SuggestionsReadyCompletion)raw_handler;
          completionHandler(suggestions, mockController);
        });

    store_ =
        base::WrapRefCounted(static_cast<password_manager::TestPasswordStore*>(
            IOSChromeProfilePasswordStoreFactory::GetForProfile(
                profile_.get(), ServiceAccessType::EXPLICIT_ACCESS)
                .get()));

    mediator_ = [[CredentialSuggestionBottomSheetMediator alloc]
          initWithWebStateList:web_state_list_.get()
                 faviconLoader:IOSChromeFaviconLoaderFactory::GetForProfile(
                                   profile_.get())
                   prefService:profile_->GetPrefs()
                        params:params_
                  reauthModule:nil
          profilePasswordStore:store_
          accountPasswordStore:nullptr
        sharedURLLoaderFactory:nullptr
             engagementTracker:nil];

    return mockController;
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  FakeWebStateListDelegate web_state_list_delegate_;
  std::unique_ptr<webauthn::TestPasskeyModel> passkey_model_;
  std::unique_ptr<WebStateList> web_state_list_;
  std::unique_ptr<web::FakeWebState> web_state_;
  raw_ptr<web::WebState> web_state_ptr_ = nullptr;
  raw_ptr<web::FakeWebFramesManager> frames_manager_ptr_ = nullptr;
  raw_ptr<web::FakeWebFrame> main_frame_ptr_ = nullptr;
  scoped_refptr<password_manager::TestPasswordStore> store_;
  id consumer_;
  NSArray<id<FormSuggestionProvider>>* suggestion_providers_;
  autofill::FormActivityParams params_;
  CredentialSuggestionBottomSheetMediator* mediator_;
  id presenter_;
};

// Tests CredentialSuggestionBottomSheetMediator can be initialized.
TEST_F(CredentialSuggestionBottomSheetMediatorTest, Init) {
  CreateMediator();
  EXPECT_TRUE(mediator_);
}

// Tests consumer when suggestions are available.
TEST_F(CredentialSuggestionBottomSheetMediatorTest, WithSuggestions) {
  CreateMediatorWithDefaultSuggestions();
  ASSERT_TRUE(mediator_);

  OCMExpect([consumer_ setSuggestions:[OCMArg isNotNil]
                            andDomain:[OCMArg isNotNil]]);
  OCMExpect([consumer_
      setPrimaryActionString:PrimaryActionLabelForPasswordFill()
       secondaryActionString:l10n_util::GetNSString(
                                 IDS_IOS_CREDENTIAL_BOTTOM_SHEET_USE_KEYBOARD)
        secondaryActionImage:[OCMArg any]]);

  [mediator_ setConsumer:consumer_];
  EXPECT_OCMOCK_VERIFY(consumer_);
}

// Tests setting the consumer when suggestions are available for a single
// username form and the feature is enabled.
TEST_F(CredentialSuggestionBottomSheetMediatorTest,
       WithSuggestions_ForSingleUsernameForm) {
  id<FormSuggestionProvider> provider =
      [[CredentialSuggestionBottomSheetMediatorTestSuggestionProvider alloc]
          initWithSuggestions:@[ SuggestionForSingleUsernameForm() ]];

  CreateMediatorWithSuggestions(@[ provider ]);
  ASSERT_TRUE(mediator_);

  OCMExpect([consumer_ setSuggestions:[OCMArg isNotNil]
                            andDomain:[OCMArg isNotNil]]);
  [[consumer_ expect]
      setPrimaryActionString:PrimaryActionLabelForUsernameFill()
       secondaryActionString:l10n_util::GetNSString(
                                 IDS_IOS_CREDENTIAL_BOTTOM_SHEET_USE_KEYBOARD)
        secondaryActionImage:[OCMArg any]];

  [mediator_ setConsumer:consumer_];
  EXPECT_OCMOCK_VERIFY(consumer_);
}

TEST_F(CredentialSuggestionBottomSheetMediatorTest,
       WithSuggestionsForConditionalPasskeyLogin) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{kIOSPasskeyShim,
                            kIOSPasskeyConditionalLoginWithShim},
      /*disabled_features=*/{});

  CreateMediatorWithDefaultSuggestions();
  ASSERT_TRUE(mediator_);

  OCMExpect([consumer_ setSuggestions:[OCMArg isNotNil]
                            andDomain:[OCMArg isNotNil]]);
  OCMExpect([consumer_
      setPrimaryActionString:PrimaryActionLabelForUsernameFill()
       secondaryActionString:l10n_util::GetNSString(
                                 IDS_IOS_CREDENTIAL_BOTTOM_SHEET_USE_KEYBOARD)
        secondaryActionImage:[OCMArg any]]);

  [mediator_ setConsumer:consumer_];
  EXPECT_OCMOCK_VERIFY(consumer_);
}

TEST_F(CredentialSuggestionBottomSheetMediatorTest, IncrementDismissCount) {
  CreateMediatorWithDefaultSuggestions();
  ASSERT_TRUE(mediator_);

  EXPECT_EQ(profile_->GetPrefs()->GetInteger(
                prefs::kIosPasswordBottomSheetDismissCount),
            0);
  [mediator_ onDismissWithoutAnyCredentialAction];
  EXPECT_EQ(profile_->GetPrefs()->GetInteger(
                prefs::kIosPasswordBottomSheetDismissCount),
            1);
  [mediator_ onDismissWithoutAnyCredentialAction];
  EXPECT_EQ(profile_->GetPrefs()->GetInteger(
                prefs::kIosPasswordBottomSheetDismissCount),
            2);
  [mediator_ onDismissWithoutAnyCredentialAction];
  EXPECT_EQ(profile_->GetPrefs()->GetInteger(
                prefs::kIosPasswordBottomSheetDismissCount),
            3);

  // Expect the count to stay at 3 after 3 times.
  [mediator_ onDismissWithoutAnyCredentialAction];
  EXPECT_EQ(profile_->GetPrefs()->GetInteger(
                prefs::kIosPasswordBottomSheetDismissCount),
            3);
}

TEST_F(CredentialSuggestionBottomSheetMediatorTest,
       SuggestionUsernameHasSuffix) {
  CreateMediatorWithDefaultSuggestions();
  ASSERT_TRUE(mediator_);

  password_manager::CredentialUIEntry expectedCredential;
  expectedCredential.username = u"test1";
  expectedCredential.password =
      password_manager::PasswordString(u"test1password");
  password_manager::CredentialFacet facet;
  GURL URL(u"http://www.example.com/");
  facet.signon_realm = URL.spec();
  expectedCredential.facets = {facet};
  [mediator_ setCredentialsForTesting:{expectedCredential}];

  FormSuggestion* suggestion = [FormSuggestion
      suggestionWithValue:@"test1"
       displayDescription:nil
                     icon:nil
                     type:autofill::SuggestionType::kAutocompleteEntry
                  payload:autofill::Suggestion::Payload()
           requiresReauth:NO];
  std::optional<password_manager::CredentialUIEntry> credential =
      [mediator_ getCredentialForFormSuggestion:suggestion];
  EXPECT_TRUE(credential.has_value());
  EXPECT_EQ(credential.value(), expectedCredential);
}

TEST_F(CredentialSuggestionBottomSheetMediatorTest,
       SuggestionUsernameWithoutSuffix) {
  CreateMediatorWithDefaultSuggestions();
  ASSERT_TRUE(mediator_);

  password_manager::CredentialUIEntry expectedCredential;
  expectedCredential.username = u"test1";
  expectedCredential.password =
      password_manager::PasswordString(u"test1password");
  password_manager::CredentialFacet facet;
  GURL URL(u"http://www.example.com/");
  facet.signon_realm = URL.spec();
  expectedCredential.facets = {facet};
  [mediator_ setCredentialsForTesting:{expectedCredential}];

  FormSuggestion* suggestion = [FormSuggestion
      suggestionWithValue:@"test1"
       displayDescription:nil
                     icon:nil
                     type:autofill::SuggestionType::kAutocompleteEntry
                  payload:autofill::Suggestion::Payload()
           requiresReauth:NO];
  std::optional<password_manager::CredentialUIEntry> credential =
      [mediator_ getCredentialForFormSuggestion:suggestion];
  EXPECT_TRUE(credential.has_value());
  EXPECT_EQ(credential.value(), expectedCredential);
}

// Tests that the mediator is correctly cleaned up when the WebStateList is
// destroyed. There are a lot of checked observer lists that could potentially
// cause a crash in the process, so this test ensures they're executed.
TEST_F(CredentialSuggestionBottomSheetMediatorTest,
       CleansUpWhenWebStateListDestroyed) {
  CreateMediatorWithDefaultSuggestions();
  ASSERT_TRUE(mediator_);
  [mediator_ setConsumer:consumer_];

  task_environment_.RunUntilIdle();
  ResetWebStateList();
}

// Tests that when there is both a password suggestion and a passkey suggestion
// for the same account (username), only the passkey suggestion is displayed.
TEST_F(CredentialSuggestionBottomSheetMediatorTest,
       FiltersDuplicatePasswordSuggestions) {
  NSString* username1 = base::SysUTF8ToNSString(kTestUsername1);
  NSString* displayName1 = base::SysUTF8ToNSString(kTestDisplayName1);
  NSString* username2 = base::SysUTF8ToNSString(kTestUsername2);
  std::vector<uint8_t> credentialId = {1, 2, 3, 4};

  FormSuggestion* passkeySuggestion1 = [FormSuggestion
      suggestionWithValue:displayName1
       displayDescription:
           [NSString stringWithFormat:@"%@ • %@",
                                      l10n_util::GetNSString(
                                          IDS_IOS_PASSKEY_SUGGESTION_LABEL),
                                      username1]
                     icon:nil
                     type:autofill::SuggestionType::kWebauthnCredential
                  payload:autofill::Suggestion::Payload(
                              autofill::Suggestion::Guid(
                                  base::Base64Encode(credentialId)))
           requiresReauth:YES];

  FormSuggestion* passwordSuggestion1 = [FormSuggestion
      suggestionWithValue:username1
       displayDescription:nil
                     icon:nil
                     type:autofill::SuggestionType::kPasswordEntry
                  payload:autofill::Suggestion::Payload()
           requiresReauth:YES];

  FormSuggestion* passwordSuggestion2 = [FormSuggestion
      suggestionWithValue:username2
       displayDescription:nil
                     icon:nil
                     type:autofill::SuggestionType::kPasswordEntry
                  payload:autofill::Suggestion::Payload()
           requiresReauth:YES];

  SetUpMockPasskeyDelegate(credentialId, {5, 6, 7, 8}, kTestUsername1,
                           kTestDisplayName1);
  OCMockObject* mockController = SetupSuggestionsMockAndInitialize(
      @[ passkeySuggestion1, passwordSuggestion1, passwordSuggestion2 ]);

  OCMExpect([consumer_
      setSuggestions:[OCMArg checkWithBlock:^BOOL(
                                 NSArray<FormSuggestion*>* suggestions) {
        EXPECT_EQ(suggestions.count, 2U);
        // Verify the passkey is preserved.
        EXPECT_EQ(suggestions[0].type,
                  autofill::SuggestionType::kWebauthnCredential);
        EXPECT_NSEQ(suggestions[0].value, displayName1);

        // Verify the password for user1 is removed, but the password for user2
        // is preserved.
        EXPECT_EQ(suggestions[1].type,
                  autofill::SuggestionType::kPasswordEntry);
        EXPECT_NSEQ(suggestions[1].value, username2);
        return YES;
      }]
           andDomain:[OCMArg isNotNil]]);

  OCMExpect([consumer_
      setPrimaryActionString:PrimaryActionLabelForPasswordFill()
       secondaryActionString:l10n_util::GetNSString(
                                 IDS_IOS_CREDENTIAL_BOTTOM_SHEET_USE_KEYBOARD)
        secondaryActionImage:[OCMArg any]]);

  [mediator_ setConsumer:consumer_];
  EXPECT_OCMOCK_VERIFY(consumer_);

  [mockController stopMocking];
}

// Tests that selecting a suggestion and synchronously deallocating the mediator
// inside the completion block does not cause a use-after-free crash.
TEST_F(CredentialSuggestionBottomSheetMediatorTest,
       SelectSuggestionDeallocatesMediatorSynchronously) {
  suggestion_providers_ =
      @[ [CredentialSuggestionBottomSheetMediatorTestSuggestionProvider
          providerWithSuggestions] ];
  CreateMediator();

  ASSERT_TRUE(mediator_);

  FormSuggestion* suggestion = [FormSuggestion
      suggestionWithValue:@"foo"
       displayDescription:nil
                     icon:nil
                     type:autofill::SuggestionType::kPasswordEntry
                  payload:autofill::Suggestion::Payload()
           requiresReauth:NO];

  __block CredentialSuggestionBottomSheetMediator* localMediator = mediator_;
  mediator_ = nil;

  __block BOOL completionCalled = NO;
  ProceduralBlock completion = ^{
    completionCalled = YES;
    localMediator = nil;
  };

  [localMediator selectSuggestion:suggestion atIndex:0 completion:completion];

  EXPECT_TRUE(completionCalled);
  EXPECT_EQ(localMediator, nil);
}

TEST_F(CredentialSuggestionBottomSheetMediatorTest,
       ReauthMarksPasskeyAsUserVerified) {
  // 1. Create a FakeIOSPasskeyClient and PasskeyTabHelper for the web state.
  auto client = std::make_unique<webauthn::FakeIOSPasskeyClient>();
  webauthn::FakeIOSPasskeyClient* fake_client = client.get();

  passkey_model_ = std::make_unique<webauthn::TestPasskeyModel>();

  webauthn::PasskeyTabHelper::CreateForWebState(
      web_state_ptr_, passkey_model_.get(), /*password_store=*/nullptr,
      std::move(client));

  // 2. Set up the passkey credential in the delegate and insert the WebState.
  std::vector<uint8_t> credential_id = {1, 2, 3, 4};
  std::vector<uint8_t> user_id = {5, 6, 7, 8};
  std::string username = "user1";
  std::string display_name = "User 1";
  SetUpMockPasskeyDelegate(credential_id, user_id, username, display_name);

  // Create a frame so credential suggestions can be provided for that frame.
  auto main_frame = web::FakeWebFrame::Create(
      kMainFrameId, /*is_main_frame=*/true, GURL(kTestUrl));
  main_frame_ptr_ = main_frame.get();
  main_frame_ptr_->set_browser_state(profile_.get());
  frames_manager_ptr_->AddWebFrame(std::move(main_frame));

  // Add the frame to the PageContentWorld frames manager as well for passkey
  // flows.
  auto page_world_main_frame = web::FakeWebFrame::Create(
      kMainFrameId, /*is_main_frame=*/true, GURL(kTestUrl));
  page_world_main_frame->set_browser_state(profile_.get());
  web::FakeWebFramesManager* page_world_frames_manager =
      static_cast<web::FakeWebFramesManager*>(
          web_state_ptr_->GetWebFramesManager(
              web::ContentWorld::kPageContentWorld));
  page_world_frames_manager->AddWebFrame(std::move(page_world_main_frame));

  sync_pb::WebauthnCredentialSpecifics passkey;
  passkey.set_rp_id(kTestRpId);
  passkey.set_credential_id(
      std::string(credential_id.begin(), credential_id.end()));
  passkey.set_sync_id(base::RandBytesAsString(16));
  passkey.set_user_id(std::string(user_id.begin(), user_id.end()));
  passkey.set_user_name(username);
  passkey.set_user_display_name(display_name);
  passkey_model_->AddNewPasskeyForTesting(std::move(passkey));

  // Retrieve the delegate from the factory.
  webauthn::IOSWebAuthnCredentialsDelegateFactory* delegateFactory =
      webauthn::IOSWebAuthnCredentialsDelegateFactory::GetFactory(
          web_state_ptr_);
  webauthn::IOSWebAuthnCredentialsDelegate* delegate =
      delegateFactory->GetDelegateForFrameId(kMainFrameId);
  ASSERT_TRUE(delegate);

  // 3. Set up the mock reauth module to succeed.
  id mock_reauth_module = OCMProtocolMock(@protocol(ReauthenticationProtocol));
  OCMStub([mock_reauth_module canAttemptReauth]).andReturn(YES);

  __block void (^completionHandler)(ReauthenticationResult);
  OCMExpect([mock_reauth_module
      attemptReauthWithLocalizedReason:[OCMArg any]
                  canReusePreviousAuth:NO
                               handler:[OCMArg checkWithBlock:^BOOL(id obj) {
                                 completionHandler = [obj copy];
                                 return YES;
                               }]]);

  // 4. Create an assertion request in PasskeyTabHelper so SelectPasskey can
  // find it.
  autofill::ChildFrameRegistrar* registrar =
      autofill::ChildFrameRegistrar::GetOrCreateForWebState(web_state_ptr_);
  autofill::LocalFrameToken local_token(
      *autofill::DeserializeJavaScriptFrameId(kMainFrameId));
  autofill::RemoteFrameToken remote_token(
      *autofill::DeserializeJavaScriptFrameId(kRemoteFrameId));
  registrar->RegisterMapping(remote_token, local_token);

  webauthn::IOSPasskeyClient::RequestInfo request_info(
      kMainFrameId, "request_id", remote_token);
  device::PublicKeyCredentialRpEntity rp_entity(kTestRpId);
  std::vector<uint8_t> challenge;
  webauthn::PasskeyRequestParams request_params(
      std::move(request_info), std::move(rp_entity), std::move(challenge),
      device::UserVerificationRequirement::kPreferred,
      webauthn::PasskeyRequestParams::RequestType::kModal,
      webauthn::PasskeyExtensionData());
  webauthn::AssertionRequestParams params(std::move(request_params), {});
  webauthn::PasskeyTabHelper::FromWebState(web_state_ptr_)
      ->HandleGetRequestedEvent(std::move(params));

  // 5. Initialize the mediator (active WebState is now valid in the list!).
  mediator_ = [[CredentialSuggestionBottomSheetMediator alloc]
        initWithWebStateList:web_state_list_.get()
               faviconLoader:IOSChromeFaviconLoaderFactory::GetForProfile(
                                 profile_.get())
                 prefService:profile_->GetPrefs()
                      params:params_
                reauthModule:mock_reauth_module
        profilePasswordStore:store_
        accountPasswordStore:nullptr
      sharedURLLoaderFactory:nullptr
           engagementTracker:nil];

  EXPECT_EQ(mediator_.webAuthnCredentialsDelegate.get(), delegate);
  auto passkeys_result = delegate->GetPasskeys();
  ASSERT_TRUE(passkeys_result.has_value() && *passkeys_result);
  EXPECT_EQ((*passkeys_result)->size(), 1u);

  // 6. Select the suggestion requiring reauth.
  FormSuggestion* passkeySuggestion = [FormSuggestion
      suggestionWithValue:base::SysUTF8ToNSString(display_name)
       displayDescription:nil
                     icon:nil
                     type:autofill::SuggestionType::kWebauthnCredential
                  payload:autofill::Suggestion::Guid(
                              base::Base64Encode(credential_id))
           requiresReauth:YES];

  // We need to set the suggestions on the mediator to allow
  // didSelectSuggestion.
  mediator_.suggestions = @[ passkeySuggestion ];

  [mediator_ didSelectSuggestion:passkeySuggestion
                         atIndex:0
                      completion:^{
                      }];

  // 7. Verify reauth was attempted.
  ASSERT_OCMOCK_VERIFY(mock_reauth_module);

  // 8. Complete the reauth with success.
  completionHandler(ReauthenticationResult::kSuccess);

  // Verify that FetchKeys was called with kCompleted!
  EXPECT_EQ(fake_client->last_user_verification_status(),
            webauthn::PasskeyUserVerificationStatus::kCompleted);
}

// Tests that passkey credentials are fetched for the form and can be retrieved
// for a passkey suggestion.
TEST_F(CredentialSuggestionBottomSheetMediatorTest, FetchesPasskeyCredentials) {
  NSString* displayName = base::SysUTF8ToNSString(kTestDisplayName1);
  std::vector<uint8_t> credentialId = {1, 2, 3, 4};
  std::vector<uint8_t> userId = {5, 6, 7, 8};

  FormSuggestion* passkeySuggestion = [FormSuggestion
      suggestionWithValue:displayName
       displayDescription:nil
                     icon:nil
                     type:autofill::SuggestionType::kWebauthnCredential
                  payload:autofill::Suggestion::Payload(
                              autofill::Suggestion::Guid(
                                  base::Base64Encode(credentialId)))
           requiresReauth:YES];

  SetUpMockPasskeyDelegate(credentialId, userId, kTestUsername1,
                           kTestDisplayName1);
  OCMockObject* mockController =
      SetupSuggestionsMockAndInitialize(@[ passkeySuggestion ]);

  password_manager::CredentialUIEntry expectedCredential(
      password_manager::PasskeyCredential(
          password_manager::PasskeyCredential::Source::kICloudKeychain,
          password_manager::PasskeyCredential::RpId(kTestRpId),
          password_manager::PasskeyCredential::CredentialId(credentialId),
          password_manager::PasskeyCredential::UserId(userId),
          password_manager::PasskeyCredential::Username(kTestUsername1),
          password_manager::PasskeyCredential::DisplayName(kTestDisplayName1)));

  std::optional<password_manager::CredentialUIEntry> credential =
      [mediator_ getCredentialForFormSuggestion:passkeySuggestion];
  ASSERT_TRUE(credential.has_value());
  EXPECT_EQ(credential.value(), expectedCredential);

  [mockController stopMocking];
}

// Tests that `getCredentialForFormSuggestion:` resolves the matching credential
// type when the mediator holds both a password and a passkey with the same
// username.
TEST_F(CredentialSuggestionBottomSheetMediatorTest,
       GetCredentialForFormSuggestionMixedCredentials) {
  CreateMediatorWithDefaultSuggestions();
  ASSERT_TRUE(mediator_);

  password_manager::CredentialUIEntry passwordCredential;
  passwordCredential.username = u"test1";
  passwordCredential.password = password_manager::PasswordString(u"secret");
  password_manager::CredentialFacet facet;
  facet.url = GURL(kTestUrl);
  facet.signon_realm = facet.url.spec();
  passwordCredential.facets = {facet};

  std::vector<uint8_t> credentialId = {1, 2, 3, 4};
  std::vector<uint8_t> userId = {5, 6, 7, 8};
  password_manager::CredentialUIEntry passkeyCredential(
      password_manager::PasskeyCredential(
          password_manager::PasskeyCredential::Source::kICloudKeychain,
          password_manager::PasskeyCredential::RpId(kTestRpId),
          password_manager::PasskeyCredential::CredentialId(credentialId),
          password_manager::PasskeyCredential::UserId(userId),
          password_manager::PasskeyCredential::Username("test1"),
          password_manager::PasskeyCredential::DisplayName(kTestDisplayName1)));

  FormSuggestion* passkeySuggestion = [FormSuggestion
      suggestionWithValue:base::SysUTF8ToNSString(kTestDisplayName1)
       displayDescription:nil
                     icon:nil
                     type:autofill::SuggestionType::kWebauthnCredential
                  payload:autofill::Suggestion::Payload(
                              autofill::Suggestion::Guid(
                                  base::Base64Encode(credentialId)))
           requiresReauth:YES];
  FormSuggestion* passwordSuggestion = [FormSuggestion
      suggestionWithValue:@"test1"
       displayDescription:nil
                     icon:nil
                     type:autofill::SuggestionType::kAutocompleteEntry
                  payload:autofill::Suggestion::Payload()
           requiresReauth:NO];

  // Password precedes passkey: passkey lookup skips password without crashing.
  [mediator_ setCredentialsForTesting:{passwordCredential, passkeyCredential}];
  std::optional<password_manager::CredentialUIEntry> matchedPasskey =
      [mediator_ getCredentialForFormSuggestion:passkeySuggestion];
  ASSERT_TRUE(matchedPasskey.has_value());
  EXPECT_EQ(*matchedPasskey, passkeyCredential);

  // Passkey precedes password: password lookup skips passkey with same
  // username.
  [mediator_ setCredentialsForTesting:{passkeyCredential, passwordCredential}];
  std::optional<password_manager::CredentialUIEntry> matchedPassword =
      [mediator_ getCredentialForFormSuggestion:passwordSuggestion];
  ASSERT_TRUE(matchedPassword.has_value());
  EXPECT_EQ(*matchedPassword, passwordCredential);
}

// Tests that `PasswordManager.TouchToFill.SubmissionReadiness` uses the first
// password suggestion's readiness rather than a prepended passkey suggestion's
// default `kNoInformation`.
TEST_F(CredentialSuggestionBottomSheetMediatorTest,
       SubmissionReadinessSkipsPrependedPasskeys) {
  std::vector<uint8_t> credential_id = {1, 2, 3, 4};
  FormSuggestion* passkey_suggestion = [FormSuggestion
      suggestionWithValue:base::SysUTF8ToNSString(kTestDisplayName1)
       displayDescription:nil
                     icon:nil
                     type:autofill::SuggestionType::kWebauthnCredential
                  payload:autofill::Suggestion::Guid(
                              base::Base64Encode(credential_id))
           requiresReauth:YES];

  FormSuggestionMetadata password_metadata;
  password_metadata.submission_readiness =
      password_manager::SubmissionReadinessState::kTwoFields;
  FormSuggestion* password_suggestion = [FormSuggestion
             suggestionWithValue:base::SysUTF8ToNSString(kTestUsername2)
              displayDescription:nil
                            icon:nil
                            type:autofill::SuggestionType::kPasswordEntry
                         payload:autofill::Suggestion::Payload()
                  requiresReauth:NO
      acceptanceA11yAnnouncement:nil
                        metadata:password_metadata];

  SetUpMockPasskeyDelegate(credential_id, {5, 6, 7, 8}, kTestUsername1,
                           kTestDisplayName1);

  base::HistogramTester histogram_tester;
  OCMockObject* mock_controller = SetupSuggestionsMockAndInitialize(
      @[ passkey_suggestion, password_suggestion ]);

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.TouchToFill.SubmissionReadiness",
      password_manager::SubmissionReadinessState::kTwoFields, 1);

  [mock_controller stopMocking];
}

// Tests that `PasswordManager.TouchToFill.SubmissionReadiness` is not recorded
// when the conditional sheet contains only passkey suggestions.
TEST_F(CredentialSuggestionBottomSheetMediatorTest,
       SubmissionReadinessSkippedForPasskeyOnlySuggestions) {
  std::vector<uint8_t> credential_id = {1, 2, 3, 4};
  FormSuggestion* passkey_suggestion = [FormSuggestion
      suggestionWithValue:base::SysUTF8ToNSString(kTestDisplayName1)
       displayDescription:nil
                     icon:nil
                     type:autofill::SuggestionType::kWebauthnCredential
                  payload:autofill::Suggestion::Guid(
                              base::Base64Encode(credential_id))
           requiresReauth:YES];

  SetUpMockPasskeyDelegate(credential_id, {5, 6, 7, 8}, kTestUsername1,
                           kTestDisplayName1);

  base::HistogramTester histogram_tester;
  OCMockObject* mock_controller =
      SetupSuggestionsMockAndInitialize(@[ passkey_suggestion ]);

  histogram_tester.ExpectTotalCount(
      "PasswordManager.TouchToFill.SubmissionReadiness", 0);

  [mock_controller stopMocking];
}

// Tests that suggestion acceptance and exit reason metrics are recorded by the
// conditional/password bottom sheet mediator, distinguishing passkey, password,
// and backup password suggestions.
TEST_F(CredentialSuggestionBottomSheetMediatorTest,
       LogSuggestionAcceptedAndExitReasonMetrics) {
  CreateMediatorWithDefaultSuggestions();
  ASSERT_TRUE(mediator_);

  FormSuggestion* passkey_suggestion = [FormSuggestion
      suggestionWithValue:@"passkey_user"
       displayDescription:nil
                     icon:nil
                     type:autofill::SuggestionType::kWebauthnCredential
                  payload:autofill::Suggestion::Guid("cred_id")
           requiresReauth:YES];
  FormSuggestion* password_suggestion = [FormSuggestion
      suggestionWithValue:@"user1"
       displayDescription:nil
                     icon:nil
                     type:autofill::SuggestionType::kPasswordEntry
                  payload:autofill::Suggestion::Payload()
           requiresReauth:NO];
  FormSuggestion* backup_suggestion = [FormSuggestion
      suggestionWithValue:@"user1"
       displayDescription:nil
                     icon:nil
                     type:autofill::SuggestionType::kBackupPasswordEntry
                  payload:autofill::Suggestion::Payload()
           requiresReauth:NO];
  mediator_.suggestions =
      @[ passkey_suggestion, password_suggestion, backup_suggestion ];

  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  [mediator_ logSuggestionAccepted:passkey_suggestion atIndex:0];
  [mediator_ logSuggestionAccepted:password_suggestion atIndex:1];
  [mediator_ logSuggestionAccepted:backup_suggestion atIndex:2];
  [mediator_ logExitReason:PasswordSuggestionBottomSheetExitReason::
                               kUsePasskeySuggestion];
  [mediator_ logSecondaryAction];
  [mediator_ logDetailsValidCredential:YES];
  [mediator_ logDetailsValidCredential:NO];

  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "BottomSheet_Passkey_SuggestionAccepted"));
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "BottomSheet_Password_SuggestionAccepted"));
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "BottomSheet_Password_SuggestionAccepted_Backup"));
  histogram_tester.ExpectUniqueSample(
      "Autofill.UserAcceptedSuggestionAtIndex.Passkey.BottomSheet", 0, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.UserAcceptedSuggestionAtIndex.Password.BottomSheet", 1, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.UserAcceptedSuggestionAtIndex.Password.BottomSheet", 2, 1);
  histogram_tester.ExpectTotalCount(
      "Autofill.UserAcceptedSuggestionAtIndex.Password.BottomSheet", 2);
  histogram_tester.ExpectBucketCount(
      "PasswordManager.TouchToFill.CredentialIndex", 0, 1);
  histogram_tester.ExpectBucketCount(
      "PasswordManager.TouchToFill.CredentialIndex", 1, 1);
  histogram_tester.ExpectBucketCount(
      "PasswordManager.TouchToFill.CredentialIndex", 2, 1);
  histogram_tester.ExpectBucketCount(
      "IOS.PasswordBottomSheet.ExitReason",
      PasswordSuggestionBottomSheetExitReason::kUsePasskeySuggestion, 1);
  histogram_tester.ExpectBucketCount(
      "IOS.PasswordBottomSheet.ExitReason",
      PasswordSuggestionBottomSheetExitReason::kDismissal, 1);
  histogram_tester.ExpectBucketCount(
      "IOS.PasswordBottomSheet.Details.ValidCredential", true, 1);
  histogram_tester.ExpectBucketCount(
      "IOS.PasswordBottomSheet.Details.ValidCredential", false, 1);
}

// Tests that `fetchCredentialsForForm:webState:` skips querying
// `PasswordManager::GetBestMatches()` when no driver is available, instead of
// passing a null driver that could match a cached form manager whose driver
// expired.
TEST_F(CredentialSuggestionBottomSheetMediatorTest,
       FetchCredentialsSkipsWhenDriverUnavailable) {
  const GURL test_url(kTestUrl);
  auto navigation_manager = std::make_unique<web::FakeNavigationManager>();
  navigation_manager->SetBrowserState(profile_.get());
  navigation_manager->AddItem(test_url, ui::PAGE_TRANSITION_TYPED);
  navigation_manager->SetLastCommittedItem(
      navigation_manager->GetItemAtIndex(0));
  web_state_->SetNavigationManager(std::move(navigation_manager));

  CreateMediatorWithDefaultSuggestions();
  ASSERT_TRUE(mediator_);

  password_manager::PasswordForm saved_form;
  saved_form.url = test_url;
  saved_form.signon_realm = test_url.spec();
  saved_form.username_value = u"foo";
  saved_form.password_value = password_manager::PasswordString(u"secret");
  saved_form.in_store = password_manager::PasswordForm::Store::kProfileStore;

  base::test::TestFuture<void> added_future;
  store_->AddLogin(password_manager::FromPasswordForm(saved_form),
                   added_future.GetCallback());
  ASSERT_TRUE(added_future.Wait());

  autofill::FormData form_data;
  form_data.set_url(test_url);
  form_data.set_action(test_url);
  form_data.set_renderer_id(kFormRendererId);

  autofill::FormFieldData username_field;
  username_field.set_name(u"username");
  username_field.set_form_control_type(autofill::FormControlType::kInputText);
  username_field.set_renderer_id(kUsernameFieldRendererId);

  autofill::FormFieldData password_field;
  password_field.set_name(u"password");
  password_field.set_form_control_type(
      autofill::FormControlType::kInputPassword);
  password_field.set_renderer_id(kPasswordFieldRendererId);

  form_data.set_fields({username_field, password_field});

  // Parse the form on an ephemeral frame so a `PasswordFormManager` is cached,
  // then destroy that frame so its weak driver pointer becomes null.
  password_manager::PasswordManager* password_manager =
      PasswordTabHelper::FromWebState(web_state_ptr_)->GetPasswordManager();
  ASSERT_TRUE(password_manager);

  auto ephemeral_frame = web::FakeWebFrame::Create(
      kRemoteFrameId, /*is_main_frame=*/true, test_url);
  password_manager::PasswordManagerDriver* ephemeral_driver =
      IOSPasswordManagerDriverFactory::FromWebStateAndWebFrame(
          web_state_ptr_, ephemeral_frame.get());
  ASSERT_TRUE(ephemeral_driver);
  password_manager->OnPasswordFormsParsed(ephemeral_driver, {form_data});
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !password_manager->GetBestMatches(ephemeral_driver, kFormRendererId)
                .empty();
  }));
  ephemeral_frame.reset();

  // Confirm the cached form manager now matches a null driver lookup.
  ASSERT_FALSE(
      password_manager->GetBestMatches(/*driver=*/nullptr, kFormRendererId)
          .empty());

  // Detach the factory so `FromWebStateAndWebFrame()` returns nullptr for
  // `main_frame_ptr_`, then fetch credentials.
  IOSPasswordManagerDriverFactory::RemoveFromWebState(web_state_ptr_);
  [mediator_ fetchCredentialsForForm:kFormRendererId webState:web_state_ptr_];

  FormSuggestion* suggestion = [FormSuggestion
      suggestionWithValue:@"foo"
       displayDescription:nil
                     icon:nil
                     type:autofill::SuggestionType::kPasswordEntry
                  payload:autofill::Suggestion::Payload()
           requiresReauth:NO];
  EXPECT_FALSE(
      [mediator_ getCredentialForFormSuggestion:suggestion].has_value());
}
