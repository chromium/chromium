// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "components/password_manager/ios/shared_password_controller.h"

#import <set>
#import <utility>

#import "base/base64.h"
#import "base/functional/callback_helpers.h"
#import "base/memory/raw_ptr.h"
#import "base/strings/sys_string_conversions.h"
#import "base/strings/utf_string_conversions.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/metrics/user_action_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "base/test/test_future.h"
#import "base/types/expected.h"
#import "components/autofill/core/browser/form_structure.h"
#import "components/autofill/core/browser/foundations/autofill_driver_router.h"
#import "components/autofill/core/browser/foundations/autofill_manager_test_api.h"
#import "components/autofill/core/browser/foundations/test_autofill_client.h"
#import "components/autofill/core/browser/foundations/test_browser_autofill_manager.h"
#import "components/autofill/core/browser/suggestions/suggestion_type.h"
#import "components/autofill/core/browser/test_utils/autofill_test_util.h"
#import "components/autofill/core/common/autofill_features.h"
#import "components/autofill/core/common/autofill_test_util.h"
#import "components/autofill/core/common/form_data.h"
#import "components/autofill/core/common/form_data_test_api.h"
#import "components/autofill/core/common/form_field_data.h"
#import "components/autofill/core/common/password_form_generation_data.h"
#import "components/autofill/core/common/password_generation_util.h"
#import "components/autofill/core/common/unique_ids.h"
#import "components/autofill/ios/browser/autofill_driver_ios.h"
#import "components/autofill/ios/browser/autofill_driver_ios_factory.h"
#import "components/autofill/ios/browser/autofill_util.h"
#import "components/autofill/ios/browser/form_suggestion.h"
#import "components/autofill/ios/browser/form_suggestion_provider_query.h"
#import "components/autofill/ios/browser/password_autofill_agent.h"
#import "components/autofill/ios/browser/test_autofill_client_ios.h"
#import "components/autofill/ios/browser/test_autofill_manager_injector.h"
#import "components/autofill/ios/common/features.h"
#import "components/autofill/ios/common/field_data_manager_factory_ios.h"
#import "components/autofill/ios/form_util/child_frame_registrar.h"
#import "components/autofill/ios/form_util/form_activity_params.h"
#import "components/password_manager/core/browser/features/password_features.h"
#import "components/password_manager/core/browser/mock_password_form_cache.h"
#import "components/password_manager/core/browser/mock_password_manager.h"
#import "components/password_manager/core/browser/mock_webauthn_credentials_delegate.h"
#import "components/password_manager/core/browser/password_generation_frame_helper.h"
#import "components/password_manager/core/browser/password_manager_interface.h"
#import "components/password_manager/core/browser/password_manager_metrics_util.h"
#import "components/password_manager/core/browser/password_string.h"
#import "components/password_manager/core/browser/stub_password_manager_client.h"
#import "components/password_manager/core/browser/stub_password_manager_driver.h"
#import "components/password_manager/core/common/password_manager_features.h"
#import "components/password_manager/ios/constants.h"
#import "components/password_manager/ios/features.h"
#import "components/password_manager/ios/ios_password_manager_driver.h"
#import "components/password_manager/ios/ios_password_manager_driver_factory.h"
#import "components/password_manager/ios/password_controller_driver_helper.h"
#import "components/password_manager/ios/password_form_helper.h"
#import "components/password_manager/ios/password_manager_ios_util.h"
#import "components/password_manager/ios/password_manager_java_script_feature.h"
#import "components/password_manager/ios/password_suggestion_helper.h"
#import "components/password_manager/ios/shared_password_controller+private.h"
#import "components/password_manager/ios/test_helpers.h"
#import "components/test/ios/test_utils.h"
#import "components/webauthn/core/browser/test_passkey_model.h"
#import "components/webauthn/ios/fake_ios_passkey_client.h"
#import "components/webauthn/ios/ios_webauthn_credentials_delegate.h"
#import "components/webauthn/ios/ios_webauthn_credentials_delegate_factory.h"
#import "components/webauthn/ios/passkey_tab_helper.h"
#import "ios/web/public/test/fakes/fake_browser_state.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_web_client.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/js_test_util.h"
#import "ios/web/public/test/scoped_testing_web_client.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

@interface FakePasswordFormHelper : PasswordFormHelper
@property(nonatomic, assign) BOOL triggerSubmissionPassed;
@property(nonatomic, assign) autofill::FieldRendererId triggeredOnFieldPassed;
@property(nonatomic, assign) std::u16string passwordFilled;
@end

@implementation FakePasswordFormHelper
- (void)fillPasswordFormWithFillData:(password_manager::FillData)fillData
                             inFrame:(web::WebFrame*)frame
                    triggeredOnField:(autofill::FieldRendererId)fieldRendererID
                   triggerSubmission:(BOOL)triggerSubmission
                   completionHandler:
                       (nullable void (^)(BOOL))completionHandler {
  self.triggerSubmissionPassed = triggerSubmission;
  self.triggeredOnFieldPassed = fieldRendererID;
  self.passwordFilled = fillData.password_value;
  if (completionHandler) {
    completionHandler(YES);
  }
}
@end

@interface FakePasswordSuggestionHelper : PasswordSuggestionHelper
@property(nonatomic, assign) BOOL contextualLookupCalled;
@property(nonatomic, assign) BOOL contextlessLookupCalled;
@property(nonatomic, assign) int contextualLookupCount;
@property(nonatomic, assign) bool lastLikelyRealPasswordField;
@property(nonatomic, assign) BOOL failContextualLookup;
@property(nonatomic, assign) autofill::FieldRendererId lastFieldId;
@property(nonatomic, assign) autofill::FormRendererId lastFormId;
@property(nonatomic, strong) NSNumber* isPasswordFieldOverride;
@property(nonatomic, assign) BOOL isPasswordFieldChecked;
@end

@implementation FakePasswordSuggestionHelper
- (BOOL)isPasswordFieldOnForm:(FormSuggestionProviderQuery*)formQuery
                     webFrame:(web::WebFrame*)webFrame {
  self.isPasswordFieldChecked = YES;
  if (self.isPasswordFieldOverride) {
    return self.isPasswordFieldOverride.boolValue;
  }
  return formQuery.fieldType == FieldType::kObfuscated;
}
- (password_manager::FillDataRetrievalResult)
    passwordFillDataForUsername:(NSString*)username
             isBackupCredential:(BOOL)isBackupCredential
                     forFrameId:(const std::string&)frameId {
  self.contextlessLookupCalled = YES;
  auto fill_data = std::make_unique<password_manager::FillData>();
  password_manager::FillDataRetrievalResult result(std::move(fill_data));
  return result;
}

- (password_manager::FillDataRetrievalResult)
    passwordFillDataForUsername:(NSString*)username
             isBackupCredential:(BOOL)isBackupCredential
        likelyRealPasswordField:(bool)passwordField
                 formIdentifier:(autofill::FormRendererId)formId
                fieldIdentifier:(autofill::FieldRendererId)fieldId
                        frameId:(const std::string&)frameId {
  self.contextualLookupCalled = YES;
  self.contextualLookupCount += 1;
  self.lastLikelyRealPasswordField = passwordField;
  self.lastFieldId = fieldId;
  self.lastFormId = formId;
  if (self.failContextualLookup) {
    return base::unexpected(
        password_manager::FillDataRetrievalStatus::kNoFieldMatch);
  }
  auto fill_data = std::make_unique<password_manager::FillData>();
  password_manager::FillDataRetrievalResult result(std::move(fill_data));
  return result;
}
@end

namespace password_manager {

namespace {

using autofill::AutofillDriverIOS;
using autofill::AutofillDriverIOSFactory;
using autofill::FieldRendererId;
using autofill::FormActivityParams;
using autofill::FormData;
using autofill::FormFieldData;
using autofill::FormRendererId;
using autofill::LocalFrameToken;
using autofill::PasswordFormFillData;
using autofill::RemoteFrameToken;
using autofill::TestAutofillManagerInjectorIOS;
using autofill::TestBrowserAutofillManager;
using autofill::password_generation::PasswordGenerationType;
using autofill::test::CreateTestFormField;
using autofill::test::MakeLocalFrameToken;
using autofill::test::MakeRemoteFrameToken;
using base::SysNSStringToUTF8;
using base::SysUTF16ToNSString;
using password_manager::IsCrossOriginIframe;
using password_manager::PasswordGenerationFrameHelper;
using ::testing::_;
using ::testing::Return;

const std::string kTestURL = "https://www.chromium.org/";
NSString* const kTestFrameID = @"11111111111111111111111111111111";
NSString* const kTestRemoteFrameID = @"22222222222222222222222222222222";
constexpr uint64_t kMaxPasswordLength = 10;
constexpr char16_t kGeneratedPassword[] = u"testpassword";

// Creates renderer FormData tied to a frame that can compose a xframe browser
// form.
FormData CreateFormDataForRenderFrameHost(
    web::WebFrame* frame,
    const GURL& url,
    LocalFrameToken host_frame_token,
    std::vector<autofill::FormFieldData> fields) {
  FormData form;
  form.set_url(url);
  form.set_action(form.url());
  form.set_host_frame(host_frame_token);
  form.set_renderer_id(autofill::test::MakeFormRendererId());
  for (autofill::FormFieldData& field : fields) {
    field.set_host_frame(form.host_frame());
    field.set_host_form_id(form.renderer_id());
  }
  form.set_fields(std::move(fields));
  return form;
}

// Returns a LocalFrameToken that uniquely identifies the `frame`. Returns an
// empty token if it can't be constructed (e.g. because the frame id isn't of
// the right length).
autofill::LocalFrameToken GetLocalFrameToken(web::WebFrame* frame) {
  return std::optional<autofill::LocalFrameToken>(
             autofill::DeserializeJavaScriptFrameId(frame->GetFrameId()))
      .value_or(autofill::LocalFrameToken());
}

// Creates a basic signup form with one username field and one password field.
// Set the optional `host_frame` in the form and fields. Uses the default empty
// frame token if not provided.
FormData CreateSignupForm(
    autofill::LocalFrameToken host_frame = autofill::LocalFrameToken()) {
  FormData form_data = test_helpers::MakeSimpleFormData();
  form_data.set_renderer_id(autofill::test::MakeFormRendererId());
  form_data.set_host_frame(host_frame);
  for (auto& field_data : test_api(form_data).fields()) {
    field_data.set_renderer_id(autofill::test::MakeFieldRendererId());
    field_data.set_host_frame(host_frame);
  }
  test_api(form_data).fields().back().set_max_length(kMaxPasswordLength);
  return form_data;
}

// Creates a passkey credential stored in a vector of credentials.
std::vector<PasskeyCredential> CreateCredential() {
  std::vector<PasskeyCredential> passkeys;
  passkeys.emplace_back(
      PasskeyCredential(PasskeyCredential::Source::kGooglePasswordManager,
                        PasskeyCredential::RpId("example.com"),
                        PasskeyCredential::CredentialId({1, 2, 3, 4}),
                        PasskeyCredential::UserId(),
                        PasskeyCredential::Username("passkey_username")));
  return passkeys;
}

// Creates a `FormSuggestionProviderQuery` for testing.
FormSuggestionProviderQuery* CreateFormSuggestionQuery(
    FieldType field_type,
    ActivityType activity_type,
    NSString* frame_id,
    NSString* form_name = @"form",
    FormRendererId form_renderer_id = FormRendererId(0),
    NSString* field_identifier = @"field",
    FieldRendererId field_renderer_id = FieldRendererId(1),
    NSString* typed_value = @"") {
  return [[FormSuggestionProviderQuery alloc] initWithFormName:form_name
                                                formRendererID:form_renderer_id
                                               fieldIdentifier:field_identifier
                                               fieldRendererID:field_renderer_id
                                                     fieldType:field_type
                                                          type:activity_type
                                                    typedValue:typed_value
                                                       frameID:frame_id
                                                  onlyPassword:NO];
}

// Creates a `FormSuggestionProviderQuery` matching `field` in `form`.
FormSuggestionProviderQuery* CreateFormSuggestionQuery(
    const FormData& form,
    const FormFieldData& field,
    FieldType field_type,
    ActivityType activity_type,
    NSString* frame_id) {
  return CreateFormSuggestionQuery(
      field_type, activity_type, frame_id, SysUTF16ToNSString(form.name()),
      form.renderer_id(), SysUTF16ToNSString(field.name()),
      field.renderer_id());
}

// FakeWebState allowing tests to simulate untrusted committed URLs and
// teardown state.
class ConfigurableTrustFakeWebState : public web::FakeWebState {
 public:
  std::optional<GURL> GetLastCommittedURLIfTrusted() const override {
    return trust_last_committed_url_
               ? web::FakeWebState::GetLastCommittedURLIfTrusted()
               : std::nullopt;
  }

  bool IsBeingDestroyed() const override { return is_being_destroyed_; }

  void set_trust_last_committed_url(bool trust) {
    trust_last_committed_url_ = trust;
  }

  void set_is_being_destroyed(bool is_being_destroyed) {
    is_being_destroyed_ = is_being_destroyed;
  }

 private:
  bool trust_last_committed_url_ = true;
  bool is_being_destroyed_ = false;
};

}  // namespace

class MockPasswordGenerationFrameHelper : public PasswordGenerationFrameHelper {
 public:
  MOCK_METHOD(password_manager::PasswordString,
              GeneratePassword,
              (const GURL&,
               autofill::password_generation::PasswordGenerationType,
               autofill::FormSignature,
               autofill::FieldSignature,
               uint64_t),
              (override));

  MOCK_METHOD(bool, IsGenerationEnabled, (bool), (const));

  explicit MockPasswordGenerationFrameHelper()
      : PasswordGenerationFrameHelper(nullptr, nullptr) {}
};

class SharedPasswordControllerTest : public PlatformTest {
 public:
  SharedPasswordControllerTest()
      : PlatformTest(), web_client_(std::make_unique<web::FakeWebClient>()) {
    delegate_ = OCMProtocolMock(@protocol(SharedPasswordControllerDelegate));
    password_manager::PasswordManagerClient* client_ptr =
        &password_manager_client_;
    [[[delegate_ stub] andReturnValue:OCMOCK_VALUE(client_ptr)]
        passwordManagerClient];
    form_helper_ = OCMStrictClassMock([PasswordFormHelper class]);
    suggestion_helper_ = OCMStrictClassMock([PasswordSuggestionHelper class]);
    driver_helper_ = OCMStrictClassMock([PasswordControllerDriverHelper class]);

    OCMExpect([form_helper_ setDelegate:[OCMArg any]]);
    OCMExpect([suggestion_helper_ setDelegate:[OCMArg any]]);

    // Some tests observe both frame managers. Making sure that both content
    // world have managers set.
    web_state_.SetWebFramesManager(
        web::ContentWorld::kPageContentWorld,
        std::make_unique<web::FakeWebFramesManager>());
    web_state_.SetWebFramesManager(
        web::ContentWorld::kIsolatedWorld,
        std::make_unique<web::FakeWebFramesManager>());

    auto web_frames_manager = std::make_unique<web::FakeWebFramesManager>();
    web_frames_manager_ = web_frames_manager.get();
    web::ContentWorld content_world =
        PasswordManagerJavaScriptFeature::GetInstance()
            ->GetSupportedContentWorld();
    web_state_.SetWebFramesManager(content_world,
                                   std::move(web_frames_manager));

    autofill_client_ = std::make_unique<autofill::TestAutofillClientIOS>(
        &web_state_, /*bridge=*/nil);
    // The manager injector must be created before creating the controller to
    // make sure it can exchange the manager before the controller starts
    // observing it.
    autofill_manager_injector_ =
        std::make_unique<
            TestAutofillManagerInjectorIOS<TestBrowserAutofillManager>>(
            &web_state_);

    controller_ =
        [[SharedPasswordController alloc] initWithWebState:&web_state_
                                                   manager:&password_manager_
                                                formHelper:form_helper_
                                          suggestionHelper:suggestion_helper_
                                              driverHelper:driver_helper_];
    controller_.delegate = delegate_;

    web_state_.SetCurrentURL(GURL(kTestURL));
    web_state_.SetBrowserState(&browser_state_);
    web::test::OverrideJavaScriptFeatures(
        &browser_state_,
        {password_manager::PasswordManagerJavaScriptFeature::GetInstance()});
  }

  ~SharedPasswordControllerTest() override {
    EXPECT_OCMOCK_VERIFY(form_helper_);
    EXPECT_OCMOCK_VERIFY(suggestion_helper_);
    EXPECT_OCMOCK_VERIFY(driver_helper_);
    EXPECT_OCMOCK_VERIFY(delegate_);
    OCMStub([form_helper_ setDelegate:nil]);
    OCMStub([suggestion_helper_ disconnect]);
    [controller_ disconnect];
  }

  void SetUp() override {
    PlatformTest::SetUp();

    PasswordGenerationFrameHelper* password_generation_helper_ptr =
        &password_generation_helper_;
    OCMStub([driver_helper_
                PasswordGenerationHelper:ios::OCM::AnyPointer<web::WebFrame>()])
        .andReturn(password_generation_helper_ptr);

    EXPECT_CALL(password_manager_, GetClient)
        .WillRepeatedly(Return(&password_manager_client_));

    IOSPasswordManagerDriverFactory::CreateForWebState(&web_state_, controller_,
                                                       &password_manager_);

    // It's not possible to mock the driver, and it has to be non-null, so we
    // have the mock DriverHelper return a real driver.
    auto dummy_web_frame =
        web::FakeWebFrame::CreateMainWebFrame(GURL(kTestURL));
    dummy_driver_ = IOSPasswordManagerDriverFactory::GetRetainableDriver(
        &web_state_, dummy_web_frame.get());
    OCMStub([driver_helper_
                PasswordManagerDriver:ios::OCM::AnyPointer<web::WebFrame>()])
        .andReturn(dummy_driver_.get());
  }

 protected:
  void AddWebFrame(std::unique_ptr<web::WebFrame> frame,
                   id completion_handler) {
    OCMExpect([form_helper_ findPasswordFormsInFrame:frame.get()
                                   completionHandler:completion_handler]);

    web_frames_manager_->AddWebFrame(std::move(frame));
  }

  void AddWebFrame(std::unique_ptr<web::WebFrame> frame) {
    AddWebFrame(std::move(frame), [OCMArg any]);
  }

  // Set up the real delegate with a passkey.
  void SetupWebAuthnCredentialsDelegate() {
    passkey_model_ = std::make_unique<webauthn::TestPasskeyModel>();
    webauthn::PasskeyTabHelper::CreateForWebState(
        &web_state_, passkey_model_.get(), /*password_store=*/nullptr,
        std::make_unique<webauthn::FakeIOSPasskeyClient>());

    autofill::ChildFrameRegistrar* registrar =
        autofill::ChildFrameRegistrar::GetOrCreateForWebState(&web_state_);
    autofill::LocalFrameToken local_token(
        *autofill::DeserializeJavaScriptFrameId(
            SysNSStringToUTF8(kTestFrameID)));
    autofill::RemoteFrameToken remote_token(
        *autofill::DeserializeJavaScriptFrameId(
            SysNSStringToUTF8(kTestRemoteFrameID)));
    registrar->RegisterMapping(remote_token, local_token);

    webauthn::IOSWebAuthnCredentialsDelegateFactory* factory =
        webauthn::IOSWebAuthnCredentialsDelegateFactory::GetFactory(
            &web_state_);
    webauthn::IOSWebAuthnCredentialsDelegate* delegate =
        factory->GetDelegateForFrameId(SysNSStringToUTF8(kTestFrameID));
    delegate->OnCredentialsReceived(CreateCredential(), "request-id",
                                    /*is_conditional=*/true);
  }

  // Context returned by `SetUpPasswordSuggestionFillTest()`.
  struct PasswordSuggestionFillTestContext {
    raw_ptr<web::FakeWebFrame> main_frame = nullptr;
    FakePasswordSuggestionHelper* suggestion_helper = nil;
    FakePasswordFormHelper* form_helper = nil;
  };

  // Creates and registers a `FakeWebFrame` and returns a non-owning pointer.
  web::WebFrame* AddFakeWebFrame(const std::string& frame_id,
                                 bool is_main_frame) {
    auto web_frame =
        web::FakeWebFrame::Create(frame_id, is_main_frame, GURL(kTestURL));
    web::WebFrame* frame = web_frame.get();
    AddWebFrame(std::move(web_frame));
    return frame;
  }

  // Creates and registers a `FakeWebFrame` bound to `web_state_`'s browser
  // state and returns a non-owning pointer.
  web::FakeWebFrame* AddFakeWebFrameWithBrowserState(NSString* frame_id,
                                                     bool is_main_frame) {
    auto web_frame = web::FakeWebFrame::Create(
        base::SysNSStringToUTF8(frame_id), is_main_frame, GURL(kTestURL));
    web::FakeWebFrame* frame = web_frame.get();
    frame->set_browser_state(web_state_.GetBrowserState());
    AddWebFrame(std::move(web_frame));
    return frame;
  }

  // Registers the main test frame (and optional remote subframe) and injects
  // fake suggestion and form helpers into `controller_`.
  PasswordSuggestionFillTestContext SetUpPasswordSuggestionFillTest(
      bool add_remote_frame = false) {
    PasswordSuggestionFillTestContext context;
    context.main_frame =
        AddFakeWebFrameWithBrowserState(kTestFrameID, /*is_main_frame=*/true);
    if (add_remote_frame) {
      AddFakeWebFrameWithBrowserState(kTestRemoteFrameID,
                                      /*is_main_frame=*/false);
    }
    context.suggestion_helper = [[FakePasswordSuggestionHelper alloc]
        initWithWebState:&web_state_
         passwordManager:&password_manager_];
    [controller_ setValue:context.suggestion_helper forKey:@"suggestionHelper"];

    context.form_helper =
        [[FakePasswordFormHelper alloc] initWithWebState:&web_state_];
    [controller_ setValue:context.form_helper forKey:@"formHelper"];
    return context;
  }

  // Dispatches a focus `FormActivityParams` event to `controller_` for `frame`.
  void FocusFieldInFrame(web::WebFrame* frame,
                         FormRendererId form_id,
                         FieldRendererId field_id,
                         FieldType field_type = FieldType::kUnknown) {
    FormActivityParams params;
    params.form_renderer_id = form_id;
    params.field_renderer_id = field_id;
    params.field_type = field_type;
    params.type = ActivityType::kFocus;
    [controller_ webState:&web_state_
        didRegisterFormActivity:params
                        inFrame:frame];
  }

  // Returns whether password generation is offered for an obfuscated field in
  // `frame`, mocking empty saved suggestions and enabled password generation.
  bool HasGenerationSuggestion(web::WebFrame* frame,
                               FormRendererId form_id,
                               FieldRendererId field_id) {
    FormSuggestionProviderQuery* query =
        CreateFormSuggestionQuery(FieldType::kObfuscated, ActivityType::kFocus,
                                  base::SysUTF8ToNSString(frame->GetFrameId()),
                                  @"form", form_id, @"field", field_id);
    OCMExpect([suggestion_helper_ retrieveSuggestionsWithForm:query])
        .andReturn(@[]);
    OCMExpect([[suggestion_helper_ ignoringNonObjectArgs]
        isPasswordFieldOnForm:query
                     webFrame:frame]);
    EXPECT_CALL(password_generation_helper_, IsGenerationEnabled(true))
        .WillOnce(Return(true));
    __block NSArray<FormSuggestion*>* result = nil;
    [controller_
        retrieveSuggestionsForForm:query
                          webState:&web_state_
                 completionHandler:^(NSArray<FormSuggestion*>* suggestions,
                                     id<FormSuggestionProvider> delegate) {
                   result = suggestions;
                 }];
    EXPECT_NE(result, nil);
    return result.count == 1 &&
           result.firstObject.type ==
               autofill::SuggestionType::kGeneratePasswordEntry;
  }

  // Triggers generated password injection for `form_id` in `frame` using
  // `kGeneratedPassword` and a nil `completionHandler`.
  void InjectGeneratedPassword(web::WebFrame* frame, FormRendererId form_id) {
    [controller_
        injectGeneratedPasswordForFormId:form_id
                                 inFrame:frame
                       generatedPassword:SysUTF16ToNSString(kGeneratedPassword)
                       completionHandler:nil];
  }

  // Completes password generation for a signup form in `frame` so
  // `isPasswordGenerated` and `passwordGeneratedIdentifier` are populated, and
  // returns the generated `FormData`.
  FormData CompletePasswordGenerationInFrame(web::WebFrame* frame) {
    FormData form_data = CreateSignupForm(GetLocalFrameToken(frame));
    const FormRendererId form_id = form_data.renderer_id();
    const FieldRendererId password_field_id =
        form_data.fields()[1].renderer_id();
    [controller_ formEligibleForGenerationFound:{form_id, password_field_id,
                                                 FieldRendererId()}
                                     forFrameId:frame->GetFrameId()];
    OCMExpect(
        [form_helper_ fillPasswordForm:form_id
                               inFrame:frame
                 newPasswordIdentifier:password_field_id
             confirmPasswordIdentifier:FieldRendererId()
                     generatedPassword:SysUTF16ToNSString(kGeneratedPassword)
                     completionHandler:[OCMArg any]])
        .andDo(^(NSInvocation* invocation) {
          __unsafe_unretained void (^handler)(BOOL) = nil;
          [invocation getArgument:&handler atIndex:7];
          handler(/*success=*/YES);
        });
    OCMExpect([form_helper_ extractPasswordFormData:form_id
                                            inFrame:frame
                                  completionHandler:[OCMArg any]])
        .andDo(^(NSInvocation* invocation) {
          __unsafe_unretained void (^handler)(BOOL, const FormData&) = nil;
          [invocation getArgument:&handler atIndex:4];
          handler(/*found=*/YES, form_data);
        });
    EXPECT_CALL(password_manager_, OnPresaveGeneratedPassword);
    InjectGeneratedPassword(frame, form_id);
    EXPECT_TRUE(controller_.isPasswordGenerated);
    return form_data;
  }

  web::ScopedTestingWebClient web_client_;
  web::WebTaskEnvironment task_environment_;
  autofill::test::AutofillUnitTestEnvironment autofill_test_environment_;
  web::FakeBrowserState browser_state_;
  std::unique_ptr<webauthn::TestPasskeyModel> passkey_model_;
  ConfigurableTrustFakeWebState web_state_;
  raw_ptr<web::FakeWebFramesManager> web_frames_manager_;
  testing::StrictMock<MockPasswordManager> password_manager_;
  testing::StrictMock<MockPasswordGenerationFrameHelper>
      password_generation_helper_;

  StubPasswordManagerClient password_manager_client_;
  id form_helper_;
  id suggestion_helper_;
  id driver_helper_;
  scoped_refptr<IOSPasswordManagerDriver> dummy_driver_;
  id delegate_;
  SharedPasswordController* controller_;
  std::unique_ptr<autofill::TestAutofillClientIOS> autofill_client_;
  std::unique_ptr<TestAutofillManagerInjectorIOS<TestBrowserAutofillManager>>
      autofill_manager_injector_;
};

// TODO(crbug.com/566740556): Refactor to avoid invoking completion handlers
// inside `[OCMArg checkWithBlock:]` in test body.

TEST_F(SharedPasswordControllerTest,
       PasswordManagerIsNotNotifiedAboutHeuristicsPredictions) {
  auto web_frame =
      web::FakeWebFrame::Create(SysNSStringToUTF8(kTestFrameID),
                                /*is_main_frame=*/true, GURL(kTestURL));
  web::WebFrame* frame = web_frame.get();
  AddWebFrame(std::move(web_frame));

  EXPECT_CALL(password_manager_, ProcessAutofillPredictions).Times(0);

  // Simulate seeing a form.
  TestBrowserAutofillManager* manager =
      autofill_manager_injector_->GetForFrame(frame);
  ASSERT_TRUE(manager);
  FormData test_form = autofill::test::CreateTestPersonalInformationFormData();
  test_form.set_host_frame(
      AutofillDriverIOS::FromWebStateAndWebFrame(&web_state_, frame)
          ->GetFrameToken());
  // `OnFormsSeen` emits a `OnFieldTypesDetermined` event, but with source
  // heuristics - this should be ignored by the `SharedPasswordController`.
  manager->OnFormsSeen(/*updated_forms=*/{test_form}, /*removed_forms=*/{},
                       autofill::AutofillManagerTestApi::pass_key());
}

// Tests that the password manager of each frame is notified about server
// predictions when a form streches across multiple frames.
TEST_F(SharedPasswordControllerTest,
       PasswordManagerIsNotifiedAboutServerPredictions_AcrossFrames) {
  const LocalFrameToken main_frame_local_frame_token(MakeLocalFrameToken());
  const LocalFrameToken child_frame_local_token(MakeLocalFrameToken());
  const RemoteFrameToken child_frame_remote_token(MakeRemoteFrameToken());

  GURL url(kTestURL);

  auto main_frame =
      web::FakeWebFrame::Create(main_frame_local_frame_token.ToString(),
                                /*is_main_frame=*/true, url);
  web::WebFrame* main_frame_ptr = main_frame.get();
  AddWebFrame(std::move(main_frame));

  auto child_frame =
      web::FakeWebFrame::Create(child_frame_local_token.ToString(),
                                /*is_main_frame=*/true, url);
  web::WebFrame* child_frame_ptr = child_frame.get();
  AddWebFrame(std::move(child_frame));

  FormData main_form = CreateFormDataForRenderFrameHost(
      main_frame_ptr, url, main_frame_local_frame_token,
      {CreateTestFormField("Search", "search", "",
                           autofill::FormControlType::kInputText)});
  {
    autofill::FrameTokenWithPredecessor child_token;
    child_token.token = child_frame_remote_token;
    child_token.predecessor = 64;
    main_form.set_child_frames({child_token});
  }

  FormData child_form = CreateFormDataForRenderFrameHost(
      child_frame_ptr, url, child_frame_local_token,
      {CreateTestFormField("Username", "username", "",
                           autofill::FormControlType::kInputText),
       CreateTestFormField("Password", "password", "",
                           autofill::FormControlType::kInputPassword)});

  // Simulate seeing a form in the main frame.
  {
    auto* driver =
        AutofillDriverIOS::FromWebStateAndWebFrame(&web_state_, main_frame_ptr);
    driver->FormsSeen(/*updated_forms=*/{main_form},
                      /*removed_forms=*/{});
  }

  // Simulate seeing a form in the child frame.
  {
    auto* driver = AutofillDriverIOS::FromWebStateAndWebFrame(&web_state_,
                                                              child_frame_ptr);
    driver->FormsSeen(/*updated_forms=*/{child_form},
                      /*removed_forms=*/{});
  }

  // Complete registration of the child frame so it can be included in the
  // browser form.
  {
    auto* registrar =
        autofill::ChildFrameRegistrar::GetOrCreateForWebState(&web_state_);
    registrar->RegisterMapping(child_frame_remote_token,
                               child_frame_local_token);
  }

  // Verify that the browser form is correctly constructed, composed of the main
  // frame form and child frame form, having 3 fields in total.
  const autofill::FormStructure* browser_form =
      autofill_manager_injector_->GetForFrame(main_frame_ptr)
          ->FindCachedFormById(main_form.global_id());
  ASSERT_TRUE(browser_form);
  ASSERT_EQ(3u, browser_form->field_count());

  // Expect to process predictions for each renderer form that composes the
  // browser form. Validate that the arguments are correct.
  {
    auto* password_driver =
        IOSPasswordManagerDriverFactory::FromWebStateAndWebFrame(
            &web_state_, main_frame_ptr);
    EXPECT_CALL(
        password_manager_,
        ProcessAutofillPredictions(::testing::Ref(*password_driver),
                                   ::testing::Property(&FormData::renderer_id,
                                                       main_form.renderer_id()),
                                   ::testing::SizeIs(1)));
  }
  {
    auto* password_driver =
        IOSPasswordManagerDriverFactory::FromWebStateAndWebFrame(
            &web_state_, child_frame_ptr);
    EXPECT_CALL(password_manager_,
                ProcessAutofillPredictions(
                    ::testing::Ref(*password_driver),
                    ::testing::Property(&FormData::renderer_id,
                                        child_form.renderer_id()),
                    ::testing::SizeIs(2)));
  }

  // Trigger `OnFieldTypesDetetermined` with source `kAutofillServer` explicitly
  // to simulate receiving server predictions.
  // using Observer = autofill::AutofillManager::Observer;
  TestBrowserAutofillManager* manager =
      autofill_manager_injector_->GetForFrame(main_frame_ptr);
  using Observer = autofill::AutofillManager::Observer;
  manager->NotifyObservers(&Observer::OnFieldTypesDetermined,
                           main_form.global_id(),
                           Observer::FieldTypeSource::kAutofillServer);
}

// Tests that the password manager is notified about model predictions for a
// form.
TEST_F(SharedPasswordControllerTest,
       PasswordManagerIsNotifiedAboutModelPredictions) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      {password_manager::features::kPasswordFormClientsideClassifier,
       password_manager::features::
           kApplyClientsideModelPredictionsForPasswordTypes},
      /*disabled_features=*/{});

  const LocalFrameToken main_frame_local_frame_token(MakeLocalFrameToken());

  GURL url(kTestURL);

  auto main_frame =
      web::FakeWebFrame::Create(main_frame_local_frame_token.ToString(),
                                /*is_main_frame=*/true, url);
  web::WebFrame* main_frame_ptr = main_frame.get();
  AddWebFrame(std::move(main_frame));

  FormData main_form = CreateFormDataForRenderFrameHost(
      main_frame_ptr, url, main_frame_local_frame_token,
      {CreateTestFormField("Search", "search", "",
                           autofill::FormControlType::kInputText)});

  auto* password_driver =
      IOSPasswordManagerDriverFactory::FromWebStateAndWebFrame(&web_state_,
                                                               main_frame_ptr);
  EXPECT_CALL(password_manager_,
              ProcessClassificationModelPredictions(
                  password_driver, main_form,
                  ::testing::SizeIs(main_form.fields().size())));

  auto* driver =
      AutofillDriverIOS::FromWebStateAndWebFrame(&web_state_, main_frame_ptr);
  driver->FormsSeen(/*updated_forms=*/{main_form},
                    /*removed_forms=*/{});
}

// Test that PasswordManager is notified of main frame navigation.
TEST_F(SharedPasswordControllerTest,
       PasswordManagerDidNavigationMainFrameOnNavigationFinished) {
  web::FakeNavigationContext navigation_context;
  navigation_context.SetHasCommitted(true);
  navigation_context.SetIsSameDocument(false);
  navigation_context.SetIsRendererInitiated(true);

  auto web_frame =
      web::FakeWebFrame::Create(SysNSStringToUTF8(kTestFrameID),
                                /*is_main_frame=*/true, GURL(kTestURL));
  AddWebFrame(std::move(web_frame));

  EXPECT_CALL(password_manager_, DidNavigateMainFrame(true));
  OCMExpect([suggestion_helper_ resetForNewPage]);
  web_state_.OnNavigationFinished(&navigation_context);
}

// Tests that forms are found, parsed, and sent to PasswordManager.
TEST_F(SharedPasswordControllerTest, FormsArePropagatedOnHTMLPageLoad) {
  web_state_.SetCurrentURL(GURL(kTestURL));
  web_state_.SetContentIsHTML(true);

  auto web_frame =
      web::FakeWebFrame::Create("dummy-frame-id",
                                /*is_main_frame=*/true, GURL(kTestURL));

  id mock_completion_handler = [OCMArg checkWithBlock:^(void (
      ^completionHandler)(const std::vector<FormData>& forms, uint32_t maxID)) {
    EXPECT_CALL(password_manager_, OnPasswordFormsParsed);
    EXPECT_CALL(password_manager_, OnPasswordFormsRendered);
    FormData form_data = test_helpers::MakeSimpleFormData();
    completionHandler({form_data}, 1);
    return YES;
  }];
  AddWebFrame(std::move(web_frame), mock_completion_handler);

  web_state_.OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
}

// Tests form finding and parsing is not triggered for non HTML pages.
TEST_F(SharedPasswordControllerTest, NoFormsArePropagatedOnNonHTMLPageLoad) {
  web_state_.SetCurrentURL(GURL(kTestURL));
  web_state_.SetContentIsHTML(false);

  const std::string web_frame_id = SysNSStringToUTF8(kTestFrameID);
  auto web_frame = web::FakeWebFrame::Create(
      web_frame_id, /*is_main_frame=*/true, GURL(kTestURL));
  web::WebFrame* frame = web_frame.get();

  web_frames_manager_->AddWebFrame(std::move(web_frame));

  [[form_helper_ reject] findPasswordFormsInFrame:frame
                                completionHandler:[OCMArg any]];
  OCMExpect([[suggestion_helper_ ignoringNonObjectArgs]
                processWithNoSavedCredentialsWithFrameId:""])
      .andCompareObjectAtIndex(web_frame_id, 0);
  EXPECT_CALL(password_manager_, OnPasswordFormsRendered);
  web_state_.OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
}

// Tests that suggestions are reported as unavailable for nonpassword forms.
TEST_F(SharedPasswordControllerTest,
       CheckNoSuggestionsAreAvailableForNonPasswordForm) {
  FormSuggestionProviderQuery* form_query = CreateFormSuggestionQuery(
      FieldType::kText, ActivityType::kFocus, kTestFrameID);

  auto web_frame =
      web::FakeWebFrame::Create(SysNSStringToUTF8(kTestFrameID),
                                /*is_main_frame=*/false, GURL(kTestURL));
  web::WebFrame* frame = web_frame.get();
  AddWebFrame(std::move(web_frame));

  id mock_completion_handler =
      [OCMArg checkWithBlock:^BOOL(void (^completionHandler)(BOOL)) {
        // Ensure |suggestion_helper_| reports no suggestions.
        completionHandler(NO);
        return YES;
      }];
  [[suggestion_helper_ expect]
      checkIfSuggestionsAvailableForForm:form_query
                       completionHandler:mock_completion_handler];
  [[suggestion_helper_ expect] isPasswordFieldOnForm:form_query webFrame:frame];

  __block BOOL completion_was_called = NO;
  [controller_ checkIfSuggestionsAvailableForForm:form_query
                                   hasUserGesture:NO
                                         webState:&web_state_
                                completionHandler:^(BOOL suggestionsAvailable) {
                                  EXPECT_FALSE(suggestionsAvailable);
                                  completion_was_called = YES;
                                }];
  EXPECT_TRUE(completion_was_called);
}

// Tests that no suggestions are returned if PasswordSuggestionHelper has none.
TEST_F(SharedPasswordControllerTest, ReturnsNoSuggestionsIfNoneAreAvailable) {
  // `FieldType::kObfuscated` ensures this is a password form.
  FormSuggestionProviderQuery* form_query = CreateFormSuggestionQuery(
      FieldType::kObfuscated, ActivityType::kFocus, kTestFrameID);
  const std::string web_frame_id = SysNSStringToUTF8(kTestFrameID);
  auto web_frame =
      web::FakeWebFrame::Create(web_frame_id,
                                /*is_main_frame=*/false, GURL(kTestURL));
  web::WebFrame* frame = web_frame.get();
  AddWebFrame(std::move(web_frame));

  OCMExpect([suggestion_helper_ retrieveSuggestionsWithForm:form_query])
      .andReturn(@[]);
  OCMExpect([[suggestion_helper_ ignoringNonObjectArgs]
      isPasswordFieldOnForm:form_query
                   webFrame:frame]);

  EXPECT_CALL(password_generation_helper_, IsGenerationEnabled(true))
      .WillOnce(Return(true));

  __block BOOL completion_was_called = NO;
  [controller_
      retrieveSuggestionsForForm:form_query
                        webState:&web_state_
               completionHandler:^(NSArray<FormSuggestion*>* suggestions,
                                   id<FormSuggestionProvider> delegate) {
                 EXPECT_EQ(0UL, suggestions.count);
                 EXPECT_EQ(delegate, controller_);
                 completion_was_called = YES;
               }];
  EXPECT_TRUE(completion_was_called);
}

// Tests that no suggestions are returned if the frame was destroyed.
TEST_F(SharedPasswordControllerTest, ReturnsNoSuggestionsIfFrameDestroyed) {
  // `FieldType::kObfuscated` ensures this is a password form.
  FormSuggestionProviderQuery* form_query = CreateFormSuggestionQuery(
      FieldType::kObfuscated, ActivityType::kFocus, kTestFrameID);

  const std::string frame_id = "";

  __block BOOL completion_was_called = NO;
  [controller_
      retrieveSuggestionsForForm:form_query
                        webState:&web_state_
               completionHandler:^(NSArray<FormSuggestion*>* suggestions,
                                   id<FormSuggestionProvider> delegate) {
                 EXPECT_EQ(0UL, suggestions.count);
                 EXPECT_EQ(delegate, controller_);
                 completion_was_called = YES;
               }];
  EXPECT_TRUE(completion_was_called);
}

// Tests that suggestions are returned if PasswordSuggestionHelper has some.
TEST_F(SharedPasswordControllerTest, ReturnsSuggestionsIfAvailable) {
  // `FieldType::kObfuscated` ensures this is a password form.
  FormSuggestionProviderQuery* form_query = CreateFormSuggestionQuery(
      FieldType::kObfuscated, ActivityType::kFocus, kTestFrameID);
  FormSuggestion* suggestion = [FormSuggestion
             suggestionWithValue:@"value"
              displayDescription:@"display-description"
                            icon:nil
                            type:autofill::SuggestionType::kAutocompleteEntry
                         payload:autofill::Suggestion::Payload()
                  requiresReauth:NO
      acceptanceA11yAnnouncement:nil
                        metadata:{.is_single_username_form = true}];

  const std::string web_frame_id = SysNSStringToUTF8(kTestFrameID);
  auto web_frame =
      web::FakeWebFrame::Create(web_frame_id,
                                /*is_main_frame=*/false, GURL(kTestURL));
  web::WebFrame* frame = web_frame.get();
  AddWebFrame(std::move(web_frame));

  OCMExpect([suggestion_helper_ retrieveSuggestionsWithForm:form_query])
      .andReturn(@[ suggestion ]);
  OCMExpect([[suggestion_helper_ ignoringNonObjectArgs]
      isPasswordFieldOnForm:form_query
                   webFrame:frame]);

  EXPECT_CALL(password_generation_helper_, IsGenerationEnabled(true))
      .WillOnce(Return(true));

  __block BOOL completion_was_called = NO;
  [controller_
      retrieveSuggestionsForForm:form_query
                        webState:&web_state_
               completionHandler:^(NSArray<FormSuggestion*>* suggestions,
                                   id<FormSuggestionProvider> delegate) {
                 EXPECT_EQ(1UL, suggestions.count);
                 // Verify that the metadata is correctly copied over.
                 EXPECT_TRUE([suggestions firstObject]
                                 .metadata.is_single_username_form);
                 EXPECT_EQ(delegate, controller_);
                 completion_was_called = YES;
               }];
  EXPECT_TRUE(completion_was_called);
}

// Tests that both passkey and password suggestions can be retrieved at once.
TEST_F(SharedPasswordControllerTest,
       ReturnsPasskeyAndPasswordSuggestionsWhenAvailable) {
  SetupWebAuthnCredentialsDelegate();

  // Set up the `suggestion_helper_` with a password suggestion.
  FormSuggestion* suggestion = [FormSuggestion
             suggestionWithValue:@"password_username"
              displayDescription:@"description"
                            icon:nil
                            type:autofill::SuggestionType::kPasswordEntry
                         payload:autofill::Suggestion::Payload()
                  requiresReauth:NO
      acceptanceA11yAnnouncement:nil
                        metadata:{.is_single_username_form = true}];

  FormSuggestionProviderQuery* form_query = CreateFormSuggestionQuery(
      FieldType::kObfuscated, ActivityType::kFocus, kTestFrameID);

  const std::string web_frame_id = SysNSStringToUTF8(kTestFrameID);
  auto web_frame =
      web::FakeWebFrame::Create(web_frame_id,
                                /*is_main_frame=*/false, GURL(kTestURL));
  web::WebFrame* frame = web_frame.get();
  AddWebFrame(std::move(web_frame));

  OCMExpect([suggestion_helper_ retrieveSuggestionsWithForm:form_query])
      .andReturn(@[ suggestion ]);
  OCMExpect([[suggestion_helper_ ignoringNonObjectArgs]
      isPasswordFieldOnForm:form_query
                   webFrame:frame]);

  // Set up the `password_generation_helper_`.
  EXPECT_CALL(password_generation_helper_, IsGenerationEnabled(true))
      .WillOnce(Return(false));

  // Retrieve the suggestions and verify that they are as expected.
  base::test::TestFuture<NSArray<FormSuggestion*>*, id<FormSuggestionProvider>>
      future;
  [controller_
      retrieveSuggestionsForForm:form_query
                        webState:&web_state_
               completionHandler:base::CallbackToBlock(future.GetCallback())];
  NSArray<FormSuggestion*>* suggestions = future.Get<0>();

  ASSERT_EQ(2UL, suggestions.count);

  // Verify the passkey suggestion.
  FormSuggestion* passkeySuggestion = suggestions[0];
  EXPECT_EQ(autofill::SuggestionType::kWebauthnCredential,
            passkeySuggestion.type);
  EXPECT_NSEQ(passkeySuggestion.value,
              base::SysUTF8ToNSString("passkey_username"));

  // Verify the password suggestion.
  FormSuggestion* passwordSuggestion = suggestions[1];
  EXPECT_EQ(autofill::SuggestionType::kPasswordEntry, passwordSuggestion.type);
  EXPECT_NSEQ(passwordSuggestion.value,
              base::SysUTF8ToNSString("password_username"));
}

// Tests that the "Suggest a password" suggestion is returned if the form is
// eligible for generation.
TEST_F(SharedPasswordControllerTest,
       ReturnsGenerateSuggestionIfFormIsEligibleForGeneration) {
  // `FieldType::kObfuscated` ensures this is a password form.
  FormSuggestionProviderQuery* form_query = CreateFormSuggestionQuery(
      FieldType::kObfuscated, ActivityType::kFocus, kTestFrameID);

  const std::string web_frame_id = SysNSStringToUTF8(kTestFrameID);
  auto web_frame =
      web::FakeWebFrame::Create(web_frame_id,
                                /*is_main_frame=*/false, GURL(kTestURL));
  web::WebFrame* frame = web_frame.get();
  AddWebFrame(std::move(web_frame));

  OCMExpect([suggestion_helper_ retrieveSuggestionsWithForm:form_query])
      .andReturn(@[]);
  OCMExpect([[suggestion_helper_ ignoringNonObjectArgs]
      isPasswordFieldOnForm:form_query
                   webFrame:frame]);

  autofill::PasswordFormGenerationData form_generation_data = {
      form_query.formRendererID, form_query.fieldRendererID,
      form_query.fieldRendererID};
  [controller_ formEligibleForGenerationFound:form_generation_data
                                   forFrameId:web_frame_id];
  __block BOOL completion_was_called = NO;

  EXPECT_CALL(password_generation_helper_, IsGenerationEnabled(true))
      .WillOnce(Return(true));
  [controller_
      retrieveSuggestionsForForm:form_query
                        webState:&web_state_
               completionHandler:^(NSArray<FormSuggestion*>* suggestions,
                                   id<FormSuggestionProvider> delegate) {
                 ASSERT_EQ(1UL, suggestions.count);
                 FormSuggestion* suggestion = suggestions.firstObject;
                 EXPECT_EQ(autofill::SuggestionType::kGeneratePasswordEntry,
                           suggestion.type);
                 EXPECT_EQ(delegate, controller_);
                 completion_was_called = YES;
               }];
  EXPECT_TRUE(completion_was_called);
}

// Tests that accepting a "Suggest a password" suggestion will give a suggested
// password to the delegate.
TEST_F(SharedPasswordControllerTest, SuggestsGeneratedPassword) {
  FormData form_data = CreateSignupForm();

  const autofill::FormRendererId form_id = form_data.renderer_id();
  autofill::FormFieldData password_field_data = form_data.fields().back();
  const autofill::FieldRendererId field_id = password_field_data.renderer_id();

  // Set up the frame that hosts the new password form.
  auto web_frame =
      web::FakeWebFrame::Create(SysNSStringToUTF8(kTestFrameID),
                                /*is_main_frame=*/false, GURL(kTestURL));
  web::FakeWebFrame* frame = web_frame.get();
  AddWebFrame(std::move(web_frame));

  // Register the form as eligible for password generation while specifying that
  // the form has no confirmation password field. This is to allow generating a
  // password on that form.
  autofill::PasswordFormGenerationData form_generation_data = {
      form_id, field_id,
      /*confirmation_field=*/autofill::FieldRendererId(0)};
  [controller_ formEligibleForGenerationFound:form_generation_data
                                   forFrameId:SysNSStringToUTF8(kTestFrameID)];

  OCMExpect([[delegate_ ignoringNonObjectArgs]
            sharedPasswordController:controller_
      showGeneratedPotentialPassword:SysUTF16ToNSString(kGeneratedPassword)
                           proactive:NO
                               frame:frame->AsWeakPtr()
                     decisionHandler:[OCMArg isNotNil]]);
  EXPECT_CALL(password_manager_, SetGenerationElementAndTypeForForm);

  // Emulate completing the extraction.
  id extract_completion_handler_arg =
      [OCMArg checkWithBlock:^(void (^completion_handler)(BOOL, FormData)) {
        completion_handler(/*found=*/YES, form_data);
        return YES;
      }];
  OCMExpect([form_helper_
      extractPasswordFormData:form_id
                      inFrame:frame
            completionHandler:extract_completion_handler_arg]);

  // Mock generating a valid password and verify that GeneratePassword() is
  // correctly called.
  autofill::FormSignature form_signature =
      autofill::CalculateFormSignature(form_data);
  autofill::FieldSignature field_signature =
      autofill::CalculateFieldSignatureForField(password_field_data);
  EXPECT_CALL(
      password_generation_helper_,
      GeneratePassword(web_state_.GetLastCommittedURL(),
                       PasswordGenerationType::kAutomatic, form_signature,
                       field_signature, kMaxPasswordLength))
      .WillOnce(Return(PasswordString(kGeneratedPassword)));

  // Select suggestion to start the password generation flow which will stop at
  // showing the generated pasword.
  FormSuggestion* suggestion = [FormSuggestion
      suggestionWithValue:@"test-value"
       displayDescription:@"test-description"
                     icon:nil
                     type:autofill::SuggestionType::kGeneratePasswordEntry
                  payload:autofill::Suggestion::Payload()
           requiresReauth:NO];
  [controller_ didSelectSuggestion:suggestion
                           atIndex:0
                              form:@"test-form-name"
                    formRendererID:form_id
                   fieldIdentifier:@"test-field-id"
                   fieldRendererID:field_id
                           frameID:kTestFrameID
                 completionHandler:nil];
}

// Tests that generated passwords are presaved.
TEST_F(SharedPasswordControllerTest, PresavesGeneratedPassword) {
  base::HistogramTester histogram_tester;

  web_state_.SetCurrentURL(GURL(kTestURL));
  web_state_.SetContentIsHTML(true);

  // Set up the frame that hosts the new password form.
  auto web_frame =
      web::FakeWebFrame::Create(SysNSStringToUTF8(kTestFrameID),
                                /*is_main_frame=*/true, GURL(kTestURL));
  web::FakeWebFrame* frame = web_frame.get();
  AddWebFrame(std::move(web_frame));

  FormData form_data = CreateSignupForm(GetLocalFrameToken(frame));
  autofill::FormRendererId form_id = form_data.renderer_id();
  autofill::FieldRendererId password_field_id =
      form_data.fields()[1].renderer_id();

  // Register the form as eligible for password generation while specifying that
  // the form has no confirmation password field. This is to allow generating a
  // password on that form.
  autofill::PasswordFormGenerationData form_generation_data = {
      form_id, password_field_id, password_field_id};
  [controller_ formEligibleForGenerationFound:form_generation_data
                                   forFrameId:SysNSStringToUTF8(kTestFrameID)];

  // Show and accept password in the same loop.
  id decision_handler_arg =
      [OCMArg checkWithBlock:^(void (^decision_handler)(BOOL)) {
        decision_handler(/*accept=*/YES);
        return YES;
      }];
  OCMExpect([[delegate_ ignoringNonObjectArgs]
            sharedPasswordController:controller_
      showGeneratedPotentialPassword:[OCMArg isNotNil]
                           proactive:NO
                               frame:frame->AsWeakPtr()
                     decisionHandler:decision_handler_arg]);

  // Emulating completing filling of the generated password in the renderer.
  id fill_completion_handler_arg =
      [OCMArg checkWithBlock:^(void (^completion_handler)(BOOL)) {
        completion_handler(/*success=*/YES);
        return YES;
      }];
  OCMExpect([form_helper_
               fillPasswordForm:form_id
                        inFrame:frame
          newPasswordIdentifier:password_field_id
      confirmPasswordIdentifier:password_field_id
              generatedPassword:SysUTF16ToNSString(kGeneratedPassword)
              completionHandler:fill_completion_handler_arg]);

  // Complete form extraction before generating the password.
  id extract_completion_handler_arg =
      [OCMArg checkWithBlock:^(void (^completion_handler)(BOOL, FormData)) {
        completion_handler(/*found=*/YES, form_data);
        return YES;
      }];
  OCMExpect([form_helper_
      extractPasswordFormData:form_id
                      inFrame:frame
            completionHandler:extract_completion_handler_arg]);
  OCMStub([driver_helper_ PasswordManagerDriver:frame]);

  // Mock generating a valid password.
  EXPECT_CALL(password_generation_helper_, GeneratePassword)
      .WillOnce(::testing::Return(PasswordString(kGeneratedPassword)));

  EXPECT_CALL(password_manager_, OnPresaveGeneratedPassword);

  // Start the password generation flow by selecting the corresponding
  // suggestion which will end up presaving the generated password.
  EXPECT_CALL(password_manager_, SetGenerationElementAndTypeForForm);
  FormSuggestion* suggestion = [FormSuggestion
      suggestionWithValue:@"test-value"
       displayDescription:@"test-description"
                     icon:nil
                     type:autofill::SuggestionType::kGeneratePasswordEntry
                  payload:autofill::Suggestion::Payload()
           requiresReauth:NO];
  [controller_ didSelectSuggestion:suggestion
                           atIndex:0
                              form:@"test-form-name"
                    formRendererID:form_id
                   fieldIdentifier:@"test-field-id"
                   fieldRendererID:password_field_id
                           frameID:kTestFrameID
                 completionHandler:nil];

  histogram_tester.ExpectUniqueSample(
      "PasswordGeneration.Event",
      autofill::password_generation::PASSWORD_ACCEPTED, 1);
  histogram_tester.ExpectUniqueSample(
      "PasswordGeneration.iOS.AcceptedGeneratedPasswordSource",
      AcceptedGeneratedPasswordSourceType::kSuggestion, 1);
  // Verify that the non-empty generated password occurence is recorded.
  histogram_tester.ExpectUniqueSample(
      "PasswordGeneration.iOS.GeneratedPasswordIsEmpty.BeforeParsing", 0, 1);
  histogram_tester.ExpectUniqueSample(
      "PasswordGeneration.iOS.AcceptedGeneratedPasswordIsEmpty", 0, 1);
  // No metric for the bottom sheet should be recorded since an another
  // entrypoint was used.
  histogram_tester.ExpectTotalCount(
      "PasswordManager.TouchToFill.PasswordGeneration.UserChoice", 0);
}

// Tests that selecting a passkey suggestion invokes the
// `WebAuthnCredentialsDelegate` and logs dropdown selection metrics.
TEST_F(SharedPasswordControllerTest, SelectPasskeySuggestion) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  // Set up the frame.
  auto web_frame =
      web::FakeWebFrame::Create(SysNSStringToUTF8(kTestFrameID),
                                /*is_main_frame=*/true, GURL(kTestURL));
  AddWebFrame(std::move(web_frame));
  SetupWebAuthnCredentialsDelegate();

  // Create and select a passkey suggestion.
  std::string credential_id = base::Base64Encode("credential_id");
  FormSuggestion* suggestion = [FormSuggestion
      suggestionWithValue:@"passkey"
       displayDescription:@"description"
                     icon:nil
                     type:autofill::SuggestionType::kWebauthnCredential
                  payload:autofill::Suggestion::Guid(credential_id)
           requiresReauth:NO];
  [controller_ didSelectSuggestion:suggestion
                           atIndex:0
                              form:@"form-name"
                    formRendererID:autofill::FormRendererId(1)
                   fieldIdentifier:@"field-id"
                   fieldRendererID:autofill::FieldRendererId(2)
                           frameID:kTestFrameID
                 completionHandler:^{
                 }];

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.PasswordDropdownItemSelected",
      password_manager::metrics_util::PasswordDropdownSelectedOption::kWebAuthn,
      1);
  histogram_tester.ExpectUniqueSample(
      "PasswordManager.ItemSelected.OffTheRecord", false, 1);
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "PasswordManager.PasswordDropdownSelected.Passkey"));
}

// Tests that retrieving suggestions notifies the `WebAuthnCredentialsDelegate`
// that autofill display has occurred so late-arriving conditional passkeys are
// recorded accurately.
TEST_F(SharedPasswordControllerTest,
       RetrieveSuggestionsNotifiesPasskeyDisplay) {
  base::HistogramTester histogram_tester;

  const std::string web_frame_id = SysNSStringToUTF8(kTestFrameID);
  auto web_frame =
      web::FakeWebFrame::Create(web_frame_id,
                                /*is_main_frame=*/true, GURL(kTestURL));
  web::WebFrame* frame = web_frame.get();
  AddWebFrame(std::move(web_frame));

  FormSuggestionProviderQuery* form_query = [[FormSuggestionProviderQuery alloc]
      initWithFormName:@"form"
        formRendererID:autofill::FormRendererId(1)
       fieldIdentifier:@"field"
       fieldRendererID:autofill::FieldRendererId(2)
             fieldType:FieldType::kObfuscated
                  type:ActivityType::kFocus
            typedValue:@""
               frameID:kTestFrameID
          onlyPassword:NO];

  OCMExpect([suggestion_helper_ retrieveSuggestionsWithForm:form_query])
      .andReturn(@[]);
  OCMExpect([[suggestion_helper_ ignoringNonObjectArgs]
      isPasswordFieldOnForm:form_query
                   webFrame:frame]);
  EXPECT_CALL(password_generation_helper_, IsGenerationEnabled(true))
      .WillOnce(Return(false));

  base::test::TestFuture<NSArray<FormSuggestion*>*, id<FormSuggestionProvider>>
      future;
  [controller_
      retrieveSuggestionsForForm:form_query
                        webState:&web_state_
               completionHandler:base::CallbackToBlock(future.GetCallback())];
  EXPECT_TRUE(future.Wait());

  // Conditional passkeys arriving after autofill display should record true.
  webauthn::IOSWebAuthnCredentialsDelegateFactory* factory =
      webauthn::IOSWebAuthnCredentialsDelegateFactory::GetFactory(&web_state_);
  webauthn::IOSWebAuthnCredentialsDelegate* delegate =
      factory->GetDelegateForFrameId(web_frame_id);
  delegate->OnCredentialsReceived(CreateCredential(), "request-id",
                                  /*is_conditional=*/true);

  histogram_tester.ExpectUniqueSample(
      "PasswordManager.PasskeysArrivedAfterAutofillDisplay", true, 1);
}

// Tests that selecting a password suggestion with auto submission set to true
// passes that setting to the form helper.
TEST_F(SharedPasswordControllerTest,
       SelectPasswordSuggestionWithAutoSubmission) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      password_manager::features::kIOSPasswordAutoSubmission,
      {{"auto-submission-type", "ScriptSubmit"}});

  base::HistogramTester histogram_tester;

  // Set up the frame.
  auto web_frame =
      web::FakeWebFrame::Create(SysNSStringToUTF8(kTestFrameID),
                                /*is_main_frame=*/true, GURL(kTestURL));
  AddWebFrame(std::move(web_frame));

  autofill::FormRendererId form_id(1);
  autofill::FieldRendererId field_id(2);

  FakePasswordSuggestionHelper* fake_suggestion_helper =
      [[FakePasswordSuggestionHelper alloc]
          initWithWebState:&web_state_
           passwordManager:&password_manager_];
  [controller_ setValue:fake_suggestion_helper forKey:@"suggestionHelper"];

  FakePasswordFormHelper* fake_form_helper =
      [[FakePasswordFormHelper alloc] initWithWebState:&web_state_];
  [controller_ setValue:fake_form_helper forKey:@"formHelper"];

  FormSuggestion* suggestion = [FormSuggestion
             suggestionWithValue:@"username"
              displayDescription:@"password"
                            icon:nil
                            type:autofill::SuggestionType::kPasswordEntry
                         payload:autofill::Suggestion::Payload()
                  requiresReauth:NO
      acceptanceA11yAnnouncement:nil
                        metadata:{.should_trigger_submission = YES,
                                  .accepts_auto_submit = YES}];

  [controller_ didSelectSuggestion:suggestion
                           atIndex:0
                              form:@"form-name"
                    formRendererID:form_id
                   fieldIdentifier:@"field-id"
                   fieldRendererID:field_id
                           frameID:kTestFrameID
                 completionHandler:^{
                 }];

  EXPECT_TRUE(fake_form_helper.triggerSubmissionPassed);
}

// Tests that generated passwords that are empty aren't presaved.
TEST_F(SharedPasswordControllerTest, PresavesGeneratedPassword_Empty) {
  base::HistogramTester histogram_tester;

  FormData form_data = CreateSignupForm();
  const autofill::FormRendererId form_id = form_data.renderer_id();
  const autofill::FieldRendererId password_field_id =
      form_data.fields()[1].renderer_id();

  web_state_.SetCurrentURL(GURL(kTestURL));
  web_state_.SetContentIsHTML(true);

  // Set up the frame that hosts the sign up form.
  auto web_frame =
      web::FakeWebFrame::Create(SysNSStringToUTF8(kTestFrameID),
                                /*is_main_frame=*/true, GURL(kTestURL));
  web::FakeWebFrame* frame = web_frame.get();
  AddWebFrame(std::move(web_frame));

  // Register the form as eligible for password generation to allow password
  // generation on that form.
  autofill::PasswordFormGenerationData form_generation_data = {
      form_id, password_field_id, password_field_id};
  [controller_ formEligibleForGenerationFound:form_generation_data
                                   forFrameId:SysNSStringToUTF8(kTestFrameID)];

  // Show and accept password in the same loop.
  id decision_handler_arg =
      [OCMArg checkWithBlock:^(void (^decision_handler)(BOOL)) {
        decision_handler(/*accept=*/YES);
        return YES;
      }];
  OCMExpect([[delegate_ ignoringNonObjectArgs]
            sharedPasswordController:controller_
      showGeneratedPotentialPassword:[OCMArg isNotNil]
                           proactive:NO
                               frame:frame->AsWeakPtr()
                     decisionHandler:decision_handler_arg]);

  // Emulate completing the extraction before generating the password.
  id extract_completion_handler_arg =
      [OCMArg checkWithBlock:^(void (^completion_handler)(BOOL, FormData)) {
        completion_handler(/*found=*/YES, form_data);
        return YES;
      }];
  [[form_helper_ expect]
      extractPasswordFormData:form_id
                      inFrame:frame
            completionHandler:extract_completion_handler_arg];
  OCMStub([driver_helper_ PasswordManagerDriver:frame]);

  // Emulate generating an empty password.
  EXPECT_CALL(password_generation_helper_, GeneratePassword)
      .WillOnce(::testing::Return(PasswordString()));

  // Verify that presaving is never done because the generated password is empty
  // hence invalid for presaving. The
  EXPECT_CALL(password_manager_, OnPresaveGeneratedPassword).Times(0);
  EXPECT_CALL(password_manager_, OnPasswordNoLongerGenerated);

  // Start the password generation flow by selecting the corresponding
  // suggestion which will be interrupted at the presaving stage because the
  // generated password is invalid.
  EXPECT_CALL(password_manager_, SetGenerationElementAndTypeForForm);
  FormSuggestion* suggestion = [FormSuggestion
      suggestionWithValue:@"test-value"
       displayDescription:@"test-description"
                     icon:nil
                     type:autofill::SuggestionType::kGeneratePasswordEntry
                  payload:autofill::Suggestion::Payload()
           requiresReauth:NO];
  [controller_ didSelectSuggestion:suggestion
                           atIndex:0
                              form:@"test-form-name"
                    formRendererID:form_id
                   fieldIdentifier:@"test-field-id"
                   fieldRendererID:password_field_id
                           frameID:kTestFrameID
                 completionHandler:nil];

  histogram_tester.ExpectUniqueSample(
      "PasswordGeneration.Event",
      autofill::password_generation::PASSWORD_ACCEPTED, 1);
  histogram_tester.ExpectUniqueSample(
      "PasswordGeneration.iOS.AcceptedGeneratedPasswordSource",
      AcceptedGeneratedPasswordSourceType::kSuggestion, 1);

  // Verify that the empty generated password occurence is recorded at each
  // stage of the flow.
  histogram_tester.ExpectUniqueSample(
      "PasswordGeneration.iOS.GeneratedPasswordIsEmpty.BeforeParsing", 1, 1);
  histogram_tester.ExpectUniqueSample(
      "PasswordGeneration.iOS.AcceptedGeneratedPasswordIsEmpty", 1, 1);
  // No metric for the bottom sheet should be recorded since an another
  // entrypoint was used.
  histogram_tester.ExpectTotalCount(
      "PasswordManager.TouchToFill.PasswordGeneration.UserChoice", 0);
}

// Tests that triggering password generation on the last focused field triggers
// the generation flow.
TEST_F(SharedPasswordControllerTest, TriggerPasswordGeneration) {
  base::HistogramTester histogram_tester;
  autofill::FormActivityParams params;
  params.form_renderer_id = autofill::FormRendererId(0);
  params.field_type = autofill::FormActivityParams::FieldType::kObfuscated;
  params.field_renderer_id = autofill::FieldRendererId(1);
  params.type = ActivityType::kFocus;
  params.input_missing = false;

  auto web_frame =
      web::FakeWebFrame::Create(SysNSStringToUTF8(kTestFrameID),
                                /*is_main_frame=*/true, GURL(kTestURL));
  web::FakeWebFrame* frame = web_frame.get();
  AddWebFrame(std::move(web_frame));

  [controller_ webState:&web_state_
      didRegisterFormActivity:params
                      inFrame:frame];

  OCMExpect([[delegate_ ignoringNonObjectArgs]
            sharedPasswordController:controller_
      showGeneratedPotentialPassword:[OCMArg isNotNil]
                           proactive:NO
                               frame:frame->AsWeakPtr()
                     decisionHandler:[OCMArg any]]);
  EXPECT_CALL(password_manager_, SetGenerationElementAndTypeForForm);

  FormData form_data = test_helpers::MakeSimpleFormData();
  id extract_completion_handler_arg =
      [OCMArg checkWithBlock:^(void (^completion_handler)(BOOL, FormData)) {
        completion_handler(/*found=*/YES, form_data);
        return YES;
      }];
  OCMExpect([form_helper_
      extractPasswordFormData:params.form_renderer_id
                      inFrame:frame
            completionHandler:extract_completion_handler_arg]);
  EXPECT_CALL(password_generation_helper_, GeneratePassword)
      .WillOnce(Return(PasswordString(u"testpass")));

  [controller_ triggerPasswordGeneration];

  // Verify that the metrics that verify the emptyness of the generated password
  // are recorded.
  histogram_tester.ExpectUniqueSample(
      "PasswordGeneration.iOS.GeneratedPasswordIsEmpty.BeforeParsing", 0, 1);

  histogram_tester.ExpectUniqueSample(
      "PasswordGeneration.Event",
      autofill::password_generation::PASSWORD_GENERATION_CONTEXT_MENU_PRESSED,
      1);
}

// Tests that triggering password generation proactively (aka the proactive
// password generation bottom sheet).
TEST_F(SharedPasswordControllerTest, TriggerPasswordGeneration_Proactively) {
  base::HistogramTester histogram_tester;

  FormData form_data = CreateSignupForm();
  const autofill::FormRendererId form_id = form_data.renderer_id();
  const autofill::FieldRendererId password_field_id =
      form_data.fields()[1].renderer_id();

  // Set up the frame that hosts the sign up form.
  auto web_frame =
      web::FakeWebFrame::Create(SysNSStringToUTF8(kTestFrameID),
                                /*is_main_frame=*/true, GURL(kTestURL));
  web::FakeWebFrame* frame = web_frame.get();
  AddWebFrame(std::move(web_frame));

  // Register the form as eligible for password generation to allow password
  // generation on that form.
  autofill::PasswordFormGenerationData form_generation_data = {
      form_id, password_field_id, password_field_id};
  [controller_ formEligibleForGenerationFound:form_generation_data
                                   forFrameId:SysNSStringToUTF8(kTestFrameID)];

  // Verify that the potential password is shown as the proactive variant.
  OCMExpect([[delegate_ ignoringNonObjectArgs]
            sharedPasswordController:controller_
      showGeneratedPotentialPassword:[OCMArg isNotNil]
                           proactive:YES
                               frame:frame->AsWeakPtr()
                     decisionHandler:[OCMArg any]]);

  EXPECT_CALL(password_manager_, SetGenerationElementAndTypeForForm);

  // Emulate completing form extraction before generating the password.
  id extract_completion_handler_arg =
      [OCMArg checkWithBlock:^(void (^completion_handler)(BOOL, FormData)) {
        completion_handler(/*found=*/YES, form_data);
        return YES;
      }];
  OCMExpect([form_helper_
      extractPasswordFormData:form_id
                      inFrame:frame
            completionHandler:extract_completion_handler_arg]);

  // Emulate generating a non-empty password.
  EXPECT_CALL(password_generation_helper_, GeneratePassword)
      .WillOnce(Return(PasswordString(u"testpass")));

  // Trigger password generation proactively to start the password generation
  // flow which will stop at the stage where it is shown to the user through the
  // bottom sheet.
  [controller_ triggerPasswordGenerationForFormId:form_id
                                  fieldIdentifier:password_field_id
                                          inFrame:frame->AsWeakPtr()
                                        proactive:YES];

  // Verify that the metrics that verify the emptyness of the generated password
  // are recorded.
  histogram_tester.ExpectUniqueSample(
      "PasswordGeneration.iOS.GeneratedPasswordIsEmpty.BeforeParsing", 0, 1);
  // Verify that the proactive trigger isn't wrongly recorded as the manual
  // fallback trigger.
  histogram_tester.ExpectBucketCount(
      "PasswordGeneration.Event",
      autofill::password_generation::PASSWORD_GENERATION_CONTEXT_MENU_PRESSED,
      0);
}

// Tests that triggering password generation on the last focused field does not
// trigger the generation flow if the last reported form activity did not
// provide valid form and field identifiers.
TEST_F(SharedPasswordControllerTest, LastFocusedFieldData) {
  autofill::FormActivityParams params;
  params.form_renderer_id = autofill::FormRendererId(0);
  params.field_type = autofill::FormActivityParams::FieldType::kObfuscated;
  params.field_renderer_id = autofill::FieldRendererId(1);
  params.type = ActivityType::kFocus;
  params.input_missing = true;

  auto web_frame =
      web::FakeWebFrame::Create(SysNSStringToUTF8(kTestFrameID),
                                /*is_main_frame=*/true, GURL(kTestURL));

  [controller_ webState:&web_state_
      didRegisterFormActivity:params
                      inFrame:web_frame.get()];

  OCMReject([[delegate_ ignoringNonObjectArgs]
            sharedPasswordController:controller_
      showGeneratedPotentialPassword:[OCMArg isNotNil]
                           proactive:NO
                               frame:web_frame->AsWeakPtr()
                     decisionHandler:[OCMArg any]]);

  [controller_ triggerPasswordGeneration];
}

// Tests that detecting element additions (form_changed events) is not
// interpreted as form submissions.
TEST_F(SharedPasswordControllerTest,
       DoesntInterpretElementAdditionsAsFormSubmission) {
  id mock_completion_handler = [OCMArg checkWithBlock:^(void (
      ^completionHandler)(const std::vector<FormData>& forms, uint32_t maxID)) {
    EXPECT_CALL(password_manager_, OnPasswordFormsParsed);
    // OnPasswordFormsRendered is responsible for detecting submissions.
    // Making sure it's not called after element additions.
    EXPECT_CALL(password_manager_, OnPasswordFormsRendered).Times(0);
    FormData form_data = test_helpers::MakeSimpleFormData();
    completionHandler({form_data}, 1);
    return YES;
  }];

  auto web_frame = web::FakeWebFrame::Create("frame-id", /*is_main_frame=*/true,
                                             GURL(kTestURL));
  web::FakeWebFrame* frame = web_frame.get();

  AddWebFrame(std::move(web_frame));

  OCMExpect([form_helper_ findPasswordFormsInFrame:frame
                                 completionHandler:mock_completion_handler]);

  autofill::FormActivityParams params;
  params.type = ActivityType::kFormChanged;
  [controller_ webState:&web_state_
      didRegisterFormActivity:params
                      inFrame:frame];
}

class SharedPasswordControllerTestWithRealSuggestionHelper
    : public PlatformTest {
 public:
  SharedPasswordControllerTestWithRealSuggestionHelper() : PlatformTest() {
    delegate_ = OCMProtocolMock(@protocol(SharedPasswordControllerDelegate));
    password_manager::PasswordManagerClient* client_ptr =
        &password_manager_client_;
    [[[delegate_ stub] andReturnValue:OCMOCK_VALUE(client_ptr)]
        passwordManagerClient];

    suggestion_helper_ =
        [[PasswordSuggestionHelper alloc] initWithWebState:&web_state_
                                           passwordManager:&password_manager_];

    form_helper_ = OCMStrictClassMock([PasswordFormHelper class]);
    OCMExpect([form_helper_ setDelegate:[OCMArg any]]);

    auto web_frames_manager = std::make_unique<web::FakeWebFramesManager>();
    web_frames_manager_ = web_frames_manager.get();
    web::ContentWorld content_world =
        PasswordManagerJavaScriptFeature::GetInstance()
            ->GetSupportedContentWorld();
    web_state_.SetWebFramesManager(content_world,
                                   std::move(web_frames_manager));

    PasswordControllerDriverHelper* driver_helper =
        [[PasswordControllerDriverHelper alloc] initWithWebState:&web_state_];
    controller_ =
        [[SharedPasswordController alloc] initWithWebState:&web_state_
                                                   manager:&password_manager_
                                                formHelper:form_helper_
                                          suggestionHelper:suggestion_helper_
                                              driverHelper:driver_helper];

    controller_.delegate = delegate_;

    autofill_client_ = std::make_unique<autofill::TestAutofillClientIOS>(
        &web_state_, /*bridge=*/nil);

    web_state_.SetCurrentURL(GURL(kTestURL));

    EXPECT_CALL(password_manager_, GetPasswordFormCache)
        .WillRepeatedly(Return(&password_form_cache_));
  }

  ~SharedPasswordControllerTestWithRealSuggestionHelper() override {
    EXPECT_OCMOCK_VERIFY(form_helper_);
    EXPECT_OCMOCK_VERIFY(delegate_);
    OCMStub([form_helper_ setDelegate:nil]);
    [controller_ disconnect];
  }

  void SetUp() override {
    PlatformTest::SetUp();

    EXPECT_CALL(password_manager_, GetClient)
        .WillRepeatedly(Return(&password_manager_client_));
  }

  void AddWebFrame(std::unique_ptr<web::WebFrame> frame) {
    web_frames_manager_->AddWebFrame(std::move(frame));
  }

  // Creates and registers a `FakeWebFrame` with the expected initial password
  // form extraction call, returning a non-owning pointer.
  web::FakeWebFrame* AddFakeWebFrame(const std::string& frame_id,
                                     bool is_main_frame) {
    auto web_frame =
        web::FakeWebFrame::Create(frame_id, is_main_frame, GURL(kTestURL));
    web::FakeWebFrame* frame = web_frame.get();
    [[form_helper_ expect] findPasswordFormsInFrame:frame
                                  completionHandler:[OCMArg any]];
    AddWebFrame(std::move(web_frame));
    return frame;
  }

  // Returns a `FormSuggestion` representing password generation entry.
  FormSuggestion* CreateGeneratePasswordSuggestion() {
    return [FormSuggestion
        suggestionWithValue:@"test-value"
         displayDescription:@"test-description"
                       icon:nil
                       type:autofill::SuggestionType::kGeneratePasswordEntry
                    payload:autofill::Suggestion::Payload()
             requiresReauth:NO];
  }

 protected:
  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<autofill::TestAutofillClientIOS> autofill_client_;
  web::FakeWebState web_state_;
  raw_ptr<web::FakeWebFramesManager> web_frames_manager_;
  testing::StrictMock<MockPasswordManager> password_manager_;
  PasswordSuggestionHelper* suggestion_helper_;
  id form_helper_;
  id delegate_;
  password_manager::StubPasswordManagerClient password_manager_client_;
  SharedPasswordController* controller_;
  password_manager::MockPasswordFormCache password_form_cache_;
  base::test::ScopedFeatureList feature_list_;
};

// Tests the completion handler for suggestions availability is not called
// until password manager replies with suggestions.
TEST_F(SharedPasswordControllerTestWithRealSuggestionHelper,
       WaitForPasswordmanagerResponseToShowSuggestions) {
  // Simulate that the form is parsed and sent to PasswordManager.
  FormData form = test_helpers::MakeSimpleFormData();

  const std::string web_frame_id = SysNSStringToUTF8(kTestFrameID);
  auto web_frame =
      web::FakeWebFrame::Create(web_frame_id,
                                /*is_main_frame=*/true, GURL(kTestURL));
  web::WebFrame* frame = web_frame.get();

  [[form_helper_ expect] findPasswordFormsInFrame:frame
                                completionHandler:[OCMArg any]];

  AddWebFrame(std::move(web_frame));

  EXPECT_CALL(password_manager_, OnPasswordFormsParsed);
  EXPECT_CALL(password_manager_, OnPasswordFormsRendered);

  [controller_ didFinishPasswordFormExtraction:{form}
                         triggeredByFormChange:false
                                       inFrame:frame];

  // Simulate user focusing the field in a form before the password store
  // response is received.
  FormSuggestionProviderQuery* form_query =
      CreateFormSuggestionQuery(form, form.fields()[0], FieldType::kText,
                                ActivityType::kFocus, kTestFrameID);

  [[form_helper_ expect] findPasswordFormsInFrame:frame
                                completionHandler:[OCMArg any]];

  __block BOOL completion_was_called = NO;

  [controller_ checkIfSuggestionsAvailableForForm:form_query
                                   hasUserGesture:NO
                                         webState:&web_state_
                                completionHandler:^(BOOL suggestionsAvailable) {
                                  completion_was_called = YES;
                                }];

  // Check that completion handler wasn't called.
  EXPECT_FALSE(completion_was_called);

  // Receive suggestions from PasswordManager.
  PasswordFormFillData form_fill_data;
  test_helpers::SetPasswordFormFillData(
      form.url().spec(), "", form.renderer_id().value(), "",
      form.fields()[0].renderer_id().value(), "john.doe@gmail.com", "",
      form.fields()[1].renderer_id().value(), "super!secret", nullptr, nullptr,
      &form_fill_data);

  [controller_ processPasswordFormFillData:form_fill_data
                                forFrameId:web_frame_id
                               isMainFrame:frame->IsMainFrame()
                         forSecurityOrigin:frame->GetSecurityOrigin()];

  // Check that completion handler was called.
  EXPECT_TRUE(completion_was_called);
}

// Tests the completion handler for suggestions availability is not called
// until password manager replies with suggestions.
TEST_F(SharedPasswordControllerTestWithRealSuggestionHelper,
       WaitForPasswordManagerResponseToShowSuggestionsTwoFields) {
  // Simulate that the form is parsed and sent to PasswordManager.
  FormData form = test_helpers::MakeSimpleFormData();

  const std::string web_frame_id = SysNSStringToUTF8(kTestFrameID);
  auto web_frame =
      web::FakeWebFrame::Create(web_frame_id,
                                /*is_main_frame=*/true, GURL(kTestURL));
  web::WebFrame* frame = web_frame.get();

  [[form_helper_ expect] findPasswordFormsInFrame:frame
                                completionHandler:[OCMArg any]];

  AddWebFrame(std::move(web_frame));

  EXPECT_CALL(password_manager_, OnPasswordFormsParsed);
  EXPECT_CALL(password_manager_, OnPasswordFormsRendered);

  [controller_ didFinishPasswordFormExtraction:{form}
                         triggeredByFormChange:false
                                       inFrame:frame];

  // Simulate user focusing the field in a form before the password store
  // response is received.
  FormSuggestionProviderQuery* form_query1 =
      CreateFormSuggestionQuery(form, form.fields()[0], FieldType::kText,
                                ActivityType::kFocus, kTestFrameID);

  [[form_helper_ expect] findPasswordFormsInFrame:frame
                                completionHandler:[OCMArg any]];

  __block BOOL completion_was_called1 = NO;
  [controller_ checkIfSuggestionsAvailableForForm:form_query1
                                   hasUserGesture:NO
                                         webState:&web_state_
                                completionHandler:^(BOOL suggestionsAvailable) {
                                  completion_was_called1 = YES;
                                }];

  // Check that completion handler wasn't called.
  EXPECT_FALSE(completion_was_called1);

  // Simulate user focusing another field in a form before the password store
  // response is received.
  FormSuggestionProviderQuery* form_query2 =
      CreateFormSuggestionQuery(form, form.fields()[1], FieldType::kObfuscated,
                                ActivityType::kFocus, kTestFrameID);

  [[form_helper_ expect] findPasswordFormsInFrame:frame
                                completionHandler:[OCMArg any]];

  __block BOOL completion_was_called2 = NO;
  [controller_ checkIfSuggestionsAvailableForForm:form_query2
                                   hasUserGesture:NO
                                         webState:&web_state_
                                completionHandler:^(BOOL suggestionsAvailable) {
                                  completion_was_called2 = YES;
                                }];

  // Check that completion handler wasn't called yet, not until processing fill
  // data.
  EXPECT_FALSE(completion_was_called1);
  EXPECT_FALSE(completion_was_called2);

  // Receive suggestions from PasswordManager.
  PasswordFormFillData form_fill_data;
  test_helpers::SetPasswordFormFillData(
      form.url().spec(), "", form.renderer_id().value(), "",
      form.fields()[0].renderer_id().value(), "john.doe@gmail.com", "",
      form.fields()[1].renderer_id().value(), "super!secret", nullptr, nullptr,
      &form_fill_data);

  [controller_ processPasswordFormFillData:form_fill_data
                                forFrameId:web_frame_id
                               isMainFrame:frame->IsMainFrame()
                         forSecurityOrigin:frame->GetSecurityOrigin()];

  // Check that completion handlers were called.
  EXPECT_TRUE(completion_was_called1);
  EXPECT_TRUE(completion_was_called2);
}

// Test that the password suggestions for cross-origin iframes have the origin
// as their description.
TEST_F(SharedPasswordControllerTestWithRealSuggestionHelper,
       CrossOriginIframeSugesstionHasOriginAsDescription) {
  // Simulate that the form is parsed and sent to PasswordManager.
  FormData form = test_helpers::MakeSimpleFormData();

  web_state_.SetCurrentURL(GURL());
  web_state_.SetContentIsHTML(true);

  const std::string web_frame_id = SysNSStringToUTF8(kTestFrameID);
  auto web_frame =
      web::FakeWebFrame::Create(web_frame_id,
                                /*is_main_frame=*/false, GURL(kTestURL));
  web::WebFrame* frame = web_frame.get();
  [[form_helper_ expect] findPasswordFormsInFrame:frame
                                completionHandler:[OCMArg any]];
  AddWebFrame(std::move(web_frame));

  ASSERT_TRUE(IsCrossOriginIframe(&web_state_, frame->IsMainFrame(),
                                  frame->GetSecurityOrigin()));

  PasswordFormFillData form_fill_data;
  test_helpers::SetPasswordFormFillData(
      kTestURL, "", form.renderer_id().value(), "",
      form.fields()[0].renderer_id().value(), "john.doe@gmail.com", "",
      form.fields()[1].renderer_id().value(), "super!secret", nullptr, nullptr,
      &form_fill_data);

  [controller_ processPasswordFormFillData:form_fill_data
                                forFrameId:web_frame_id
                               isMainFrame:frame->IsMainFrame()
                         forSecurityOrigin:frame->GetSecurityOrigin()];

  FormSuggestionProviderQuery* form_query = CreateFormSuggestionQuery(
      FieldType::kObfuscated, ActivityType::kFocus, kTestFrameID);

  [controller_
      retrieveSuggestionsForForm:form_query
                        webState:&web_state_
               completionHandler:^(NSArray<FormSuggestion*>* suggestions,
                                   id<FormSuggestionProvider> delegate) {
                 // Assert that kTestURL contains [suggestions[0]
                 // displayDescription].
                 ASSERT_NE(kTestURL.find(SysNSStringToUTF8(
                               [suggestions[0] displayDescription])),
                           std::string::npos);
               }];
}

// Tests that attachListenersForBottomSheet, from the
// PasswordSuggestionHelperDelegate protocol, is properly used by the
// PasswordSuggestionHelper object.
TEST_F(SharedPasswordControllerTestWithRealSuggestionHelper,
       AttachListenersForBottomSheet) {
  // Simulate that the form is parsed and sent to PasswordManager.
  FormData form = test_helpers::MakeSimpleFormData();

  const std::string web_frame_id = SysNSStringToUTF8(kTestFrameID);
  auto web_frame = web::FakeWebFrame::Create(
      web_frame_id, /*is_main_frame=*/true, GURL(kTestURL));
  web::WebFrame* frame = web_frame.get();

  [[form_helper_ expect] findPasswordFormsInFrame:frame
                                completionHandler:[OCMArg any]];
  AddWebFrame(std::move(web_frame));

  EXPECT_CALL(password_manager_, OnPasswordFormsParsed);
  EXPECT_CALL(password_manager_, OnPasswordFormsRendered);

  [controller_ didFinishPasswordFormExtraction:{form}
                         triggeredByFormChange:false
                                       inFrame:frame];

  // Receive suggestions from PasswordManager.
  PasswordFormFillData form_fill_data;
  test_helpers::SetPasswordFormFillData(
      form.url().spec(), "", form.renderer_id().value(), "",
      form.fields()[0].renderer_id().value(), "john.doe@gmail.com", "",
      form.fields()[1].renderer_id().value(), "super!secret", nullptr, nullptr,
      &form_fill_data);

  std::vector<autofill::FieldRendererId> rendererIds;

  OCMExpect([[delegate_ ignoringNonObjectArgs]
                attachListenersForBottomSheet:rendererIds
                                   forFrameId:""])
      .andCompareObjectAtIndex(web_frame_id, 1);

  [controller_ processPasswordFormFillData:form_fill_data
                                forFrameId:web_frame_id
                               isMainFrame:frame->IsMainFrame()
                         forSecurityOrigin:frame->GetSecurityOrigin()];
}

// Tests frameDidBecomeAvailable supports cross-origin iframes.
TEST_F(SharedPasswordControllerTest,
       FrameDidBecomeAvailableCrossOriginIframe) {
  web_state_.SetCurrentURL(GURL());
  web_state_.SetContentIsHTML(true);

  auto web_frame =
      web::FakeWebFrame::Create(SysNSStringToUTF8(kTestFrameID),
                                /*is_main_frame=*/false, GURL(kTestURL));
  web::WebFrame* frame = web_frame.get();

  [[form_helper_ expect] findPasswordFormsInFrame:frame
                                completionHandler:[OCMArg any]];

  web_frames_manager_->AddWebFrame(std::move(web_frame));

  ASSERT_TRUE(IsCrossOriginIframe(&web_state_, frame->IsMainFrame(),
                                  frame->GetSecurityOrigin()));
}

// Tests frameWillBecomeUnavailable supports cross-origin iframes.
TEST_F(SharedPasswordControllerTest,
       FrameWillBecomeUnavailableCrossOriginIframe) {
  web_state_.SetCurrentURL(GURL());
  web_state_.SetContentIsHTML(true);

  auto web_frame =
      web::FakeWebFrame::Create(SysNSStringToUTF8(kTestFrameID),
                                /*is_main_frame=*/false, GURL(kTestURL));
  web::WebFrame* frame = web_frame.get();
  AddWebFrame(std::move(web_frame));

  ASSERT_TRUE(IsCrossOriginIframe(&web_state_, frame->IsMainFrame(),
                                  frame->GetSecurityOrigin()));

  // Expect PasswordSuggestionHelper cleanup to be called.
  OCMExpect([[suggestion_helper_ ignoringNonObjectArgs] cleanupForFrameId:""]);

  //  OCMExpect([driver_helper_ PasswordManagerDriver:frame]);
  EXPECT_CALL(password_manager_, OnIframeDetach).Times(1);
  web_frames_manager_->RemoveWebFrame(frame->GetFrameId());
}

// Tests checkIfSuggestionsAvailableForForm supports cross-origin iframes.
TEST_F(SharedPasswordControllerTest,
       CheckIfSuggestionsAvailableForFormCrossOriginIframe) {
  web_state_.SetCurrentURL(GURL());
  web_state_.SetContentIsHTML(true);

  auto web_frame =
      web::FakeWebFrame::Create(SysNSStringToUTF8(kTestFrameID),
                                /*is_main_frame=*/false, GURL(kTestURL));
  web::WebFrame* frame = web_frame.get();
  AddWebFrame(std::move(web_frame));

  ASSERT_TRUE(IsCrossOriginIframe(&web_state_, frame->IsMainFrame(),
                                  frame->GetSecurityOrigin()));

  FormSuggestionProviderQuery* form_query = CreateFormSuggestionQuery(
      FieldType::kText, ActivityType::kFocus, kTestFrameID);

  id mock_completion_handler =
      [OCMArg checkWithBlock:^BOOL(void (^completionHandler)(BOOL)) {
        completionHandler(YES);
        return YES;
      }];

  [[suggestion_helper_ expect]
      checkIfSuggestionsAvailableForForm:form_query
                       completionHandler:mock_completion_handler];
  [[suggestion_helper_ expect] isPasswordFieldOnForm:form_query webFrame:frame];

  [controller_ checkIfSuggestionsAvailableForForm:form_query
                                   hasUserGesture:NO
                                         webState:&web_state_
                                completionHandler:^(BOOL suggestionsAvailable) {
                                  EXPECT_TRUE(suggestionsAvailable);
                                }];
}

// Tests retrieveSuggestionsForForm supports cross-origin iframes.
TEST_F(SharedPasswordControllerTest,
       RetrieveSuggestionsForFormCrossOriginIframe) {
  web_state_.SetCurrentURL(GURL());
  web_state_.SetContentIsHTML(true);

  const std::string web_frame_id = SysNSStringToUTF8(kTestFrameID);
  auto web_frame =
      web::FakeWebFrame::Create(web_frame_id,
                                /*is_main_frame=*/false, GURL(kTestURL));
  web::WebFrame* frame = web_frame.get();
  AddWebFrame(std::move(web_frame));

  ASSERT_TRUE(IsCrossOriginIframe(&web_state_, frame->IsMainFrame(),
                                  frame->GetSecurityOrigin()));

  FormSuggestionProviderQuery* form_query = CreateFormSuggestionQuery(
      FieldType::kText, ActivityType::kFocus, kTestFrameID);

  OCMExpect([suggestion_helper_ retrieveSuggestionsWithForm:form_query])
      .andReturn(@[]);
  OCMExpect([[suggestion_helper_ ignoringNonObjectArgs]
      isPasswordFieldOnForm:form_query
                   webFrame:frame]);

  EXPECT_CALL(password_generation_helper_, IsGenerationEnabled(true))
      .WillOnce(Return(false));

  [controller_
      retrieveSuggestionsForForm:form_query
                        webState:&web_state_
               completionHandler:^(NSArray<FormSuggestion*>* suggestions,
                                   id<FormSuggestionProvider> delegate){
               }];
}

// Tests formHelper didSubmitForm supports cross-origin iframes.
TEST_F(SharedPasswordControllerTest,
       FormHelperDidSubmitFormForFormCrossOriginIframe) {
  web_state_.SetCurrentURL(GURL());
  web_state_.SetContentIsHTML(true);

  auto web_frame =
      web::FakeWebFrame::Create(SysNSStringToUTF8(kTestFrameID),
                                /*is_main_frame=*/false, GURL(kTestURL));
  web::WebFrame* frame = web_frame.get();
  AddWebFrame(std::move(web_frame));

  ASSERT_TRUE(IsCrossOriginIframe(&web_state_, frame->IsMainFrame(),
                                  frame->GetSecurityOrigin()));

  EXPECT_CALL(password_manager_, OnSubframeFormSubmission).Times(1);

  FormData form_data;
  [controller_ formHelper:form_helper_ didSubmitForm:form_data inFrame:frame];
}

// Tests didRegisterFormActivity supports cross-origin iframes.
TEST_F(SharedPasswordControllerTest,
       DidRegisterFormActivityForFormCrossOriginIframe) {
  web_state_.SetCurrentURL(GURL());
  web_state_.SetContentIsHTML(true);

  auto web_frame =
      web::FakeWebFrame::Create(SysNSStringToUTF8(kTestFrameID),
                                /*is_main_frame=*/false, GURL(kTestURL));
  web::WebFrame* frame = web_frame.get();

  ASSERT_TRUE(IsCrossOriginIframe(&web_state_, frame->IsMainFrame(),
                                  frame->GetSecurityOrigin()));

  OCMExpect([form_helper_ findPasswordFormsInFrame:frame
                                 completionHandler:[OCMArg any]]);

  web_frames_manager_->AddWebFrame(std::move(web_frame));

  autofill::FormActivityParams params;
  params.type = ActivityType::kFormChanged;

  OCMExpect([form_helper_ findPasswordFormsInFrame:frame
                                  completionHandler:[OCMArg any]]);

  [controller_ webState:&web_state_
      didRegisterFormActivity:params
                      inFrame:frame];
}

// Tests didRegisterFormRemoval supports cross-origin iframes.
TEST_F(SharedPasswordControllerTest,
       DidRegisterFormRemovalForFormCrossOriginIframe) {
  web_state_.SetCurrentURL(GURL());
  web_state_.SetContentIsHTML(true);

  auto web_frame =
      web::FakeWebFrame::Create(SysNSStringToUTF8(kTestFrameID),
                                /*is_main_frame=*/false, GURL(kTestURL));
  web::WebFrame* frame = web_frame.get();
  AddWebFrame(std::move(web_frame));

  ASSERT_TRUE(IsCrossOriginIframe(&web_state_, frame->IsMainFrame(),
                                  frame->GetSecurityOrigin()));

  EXPECT_CALL(password_manager_, OnPasswordFormsRemoved).Times(1);

  autofill::FormRemovalParams params;
  params.removed_forms = {autofill::FormRendererId()};

  [controller_ webState:&web_state_
      didRegisterFormRemoval:params
                     inFrame:frame];
}

// Tests that didRegisterFormRemoval ignores the hidden forms and fields, which
// only Autofill uses, and only passes the removed ones to the password manager.
TEST_F(SharedPasswordControllerTest, DidRegisterFormRemovalIgnoresHiddenForms) {
  web_state_.SetCurrentURL(GURL());
  web_state_.SetContentIsHTML(true);

  auto web_frame =
      web::FakeWebFrame::Create(SysNSStringToUTF8(kTestFrameID),
                                /*is_main_frame=*/false, GURL(kTestURL));
  web::WebFrame* frame = web_frame.get();
  AddWebFrame(std::move(web_frame));

  // A report of hidden forms and fields only is ignored.
  autofill::FormRemovalParams params;
  params.hidden_forms = {FormRendererId(1)};
  params.hidden_unowned_fields = {FieldRendererId(2)};
  EXPECT_CALL(password_manager_, OnPasswordFormsRemoved).Times(0);
  [controller_ webState:&web_state_
      didRegisterFormRemoval:params
                     inFrame:frame];
  testing::Mock::VerifyAndClearExpectations(&password_manager_);

  // A report of removed forms also reporting hidden ones only passes the
  // removed forms.
  params.removed_forms = {FormRendererId(3)};
  EXPECT_CALL(password_manager_,
              OnPasswordFormsRemoved(_, _, std::set{FormRendererId(3)},
                                     std::set<FieldRendererId>()));
  [controller_ webState:&web_state_
      didRegisterFormRemoval:params
                     inFrame:frame];
}

// Tests that password generation is terminated correctly when the
// user declines the dialog.
TEST_F(SharedPasswordControllerTest, DeclinePasswordGenerationDialog) {
  base::HistogramTester histogram_tester;

  web_state_.SetCurrentURL(GURL(kTestURL));
  web_state_.SetContentIsHTML(true);

  auto web_frame =
      web::FakeWebFrame::Create(SysNSStringToUTF8(kTestFrameID),
                                /*is_main_frame=*/true, GURL(kTestURL));
  web::FakeWebFrame* frame = web_frame.get();
  AddWebFrame(std::move(web_frame));

  autofill::FormRendererId form_id(0);
  autofill::FieldRendererId field_id(1);
  autofill::PasswordFormGenerationData form_generation_data = {
      form_id, field_id, field_id};
  [controller_ formEligibleForGenerationFound:form_generation_data
                                   forFrameId:SysNSStringToUTF8(kTestFrameID)];

  // Create a password generation suggestion.
  FormSuggestion* suggestion = [FormSuggestion
      suggestionWithValue:@"test-value"
       displayDescription:@"test-description"
                     icon:nil
                     type:autofill::SuggestionType::kGeneratePasswordEntry
                  payload:autofill::Suggestion::Payload()
           requiresReauth:NO];

  // Triggering password generation will trigger a new form extraction.
  // Simulate it completes successfully.
  FormData form_data = test_helpers::MakeSimpleFormData();
  id extract_completion_handler_arg =
      [OCMArg checkWithBlock:^(void (^completion_handler)(BOOL, FormData)) {
        completion_handler(/*found=*/YES, form_data);
        return YES;
      }];
  [[form_helper_ expect]
      extractPasswordFormData:form_id
                      inFrame:frame
            completionHandler:extract_completion_handler_arg];

  // Simulate the user declining the generated password in the dialog.
  id decision_handler_arg =
      [OCMArg checkWithBlock:^(void (^decision_handler)(BOOL)) {
        decision_handler(/*accept=*/NO);
        return YES;
      }];
  OCMExpect([[delegate_ ignoringNonObjectArgs]
            sharedPasswordController:controller_
      showGeneratedPotentialPassword:[OCMArg isNotNil]
                           proactive:NO
                               frame:frame->AsWeakPtr()
                     decisionHandler:decision_handler_arg]);

  OCMStub([driver_helper_ PasswordManagerDriver:frame]);
  EXPECT_CALL(password_generation_helper_, GeneratePassword)
      .WillOnce(Return(PasswordString(u"testpass")));
  EXPECT_CALL(password_manager_, SetGenerationElementAndTypeForForm);

  // Check that the generation is terminated.
  EXPECT_CALL(password_manager_, OnPasswordNoLongerGenerated);

  // Start the password generation flow by selecting the password generation
  // suggestion. The flow will complete itself by declining the generated
  // password.
  [controller_ didSelectSuggestion:suggestion
                           atIndex:0
                              form:@"test-form-name"
                    formRendererID:form_id
                   fieldIdentifier:@"test-field-id"
                   fieldRendererID:field_id
                           frameID:kTestFrameID
                 completionHandler:nil];

  // Verify that the metric is only recorded iff the generated password is
  // accepted.
  histogram_tester.ExpectTotalCount(
      "PasswordGeneration.iOS.AcceptedGeneratedPasswordIsEmpty", 0);
}

// Tests that upon calling DidFillField() on the agent, the delegate implemented
// and owned by the SharedPasswordController correctly calls the password
// manager to update its state.
TEST_F(SharedPasswordControllerTest, DidFillField) {
  GURL url("https://example.com");
  auto frame = web::FakeWebFrame::Create("frameID", true, url);
  autofill::FormRendererId form_id(1);
  autofill::FieldRendererId field_id(2);
  const std::u16string value(u"value");
  auto* driver = IOSPasswordManagerDriverFactory::FromWebStateAndWebFrame(
      &web_state_, frame.get());
  auto* field_data_manager =
      autofill::FieldDataManagerFactoryIOS::FromWebFrame(frame.get());

  EXPECT_CALL(
      password_manager_,
      UpdateStateOnUserInput(driver, ::testing::Ref(*field_data_manager),
                             std::make_optional<FormRendererId>(form_id),
                             field_id, value));

  auto* agent = autofill::PasswordAutofillAgent::FromWebState(&web_state_);
  agent->DidFillField(frame.get(), form_id, field_id, value);
}

// Tests that cleanup is done on deleted frames.
TEST_F(SharedPasswordControllerTestWithRealSuggestionHelper,
       CleanUpOnFrameDeletion) {
  const std::string frame_id = "frame_123";
  web_state_.SetContentIsHTML(true);

  auto web_frame = web::FakeWebFrame::Create(frame_id, /*is_main_frame=*/false,
                                             GURL(kTestURL));
  web::WebFrame* frame = web_frame.get();

  [[form_helper_ expect] findPasswordFormsInFrame:frame
                                completionHandler:[OCMArg any]];
  AddWebFrame(std::move(web_frame));

  // Create a query.
  FormSuggestionProviderQuery* query =
      CreateFormSuggestionQuery(FieldType::kText, ActivityType::kFocus,
                                base::SysUTF8ToNSString(frame_id));

  // Expect extraction to be triggered again by
  // checkIfSuggestionsAvailableForForm.
  [[form_helper_ expect] findPasswordFormsInFrame:frame
                                completionHandler:[OCMArg any]];

  __block BOOL completion_called = NO;
  [controller_ checkIfSuggestionsAvailableForForm:query
                                   hasUserGesture:NO
                                         webState:&web_state_
                                completionHandler:^(BOOL available) {
                                  completion_called = YES;
                                }];

  // Verify completion not called yet (pending).
  EXPECT_FALSE(completion_called);

  // Expect PasswordManager::OnIframeDetach to be called.
  EXPECT_CALL(password_manager_,
              OnIframeDetach(frame_id, testing::_, testing::_));

  [controller_ webFramesManager:web_frames_manager_
         frameBecameUnavailable:frame_id];

  // Verify completion called.
  EXPECT_TRUE(completion_called);
}

// Tests that `scrollAndCheckViewAreaVisible:forFrameId:completionHandler:`
// executes the correct JavaScript and returns the correct result.
TEST_F(SharedPasswordControllerTest, ScrollAndCheckViewAreaVisible) {
  GURL url("https://example.com");
  auto frame = web::FakeWebFrame::Create(base::SysNSStringToUTF8(kTestFrameID),
                                         /*is_main_frame=*/true, url);
  web::FakeWebFrame* fake_frame = frame.get();
  fake_frame->set_browser_state(web_state_.GetBrowserState());
  AddWebFrame(std::move(frame));

  base::Value visible_val(true);
  fake_frame->AddJsResultForFunctionCall(
      &visible_val, "passwords.scrollAndCheckViewAreaVisible");

  base::test::TestFuture<BOOL> future;
  [controller_
      scrollAndCheckViewAreaVisible:autofill::FieldRendererId(1)
                         forFrameId:base::SysNSStringToUTF8(kTestFrameID)
                  completionHandler:base::CallbackToBlock(
                                        future.GetCallback())];
  EXPECT_TRUE(future.Get());
}

// Tests that `fillField:withValue:forFrameId:completionHandler:` executes the
// correct JavaScript and returns the correct result.
TEST_F(SharedPasswordControllerTest, FillField) {
  GURL url("https://example.com");
  auto frame = web::FakeWebFrame::Create(base::SysNSStringToUTF8(kTestFrameID),
                                         /*is_main_frame=*/true, url);
  web::FakeWebFrame* fake_frame = frame.get();
  fake_frame->set_browser_state(web_state_.GetBrowserState());
  AddWebFrame(std::move(frame));

  base::Value success_val(true);
  fake_frame->AddJsResultForFunctionCall(&success_val, "passwords.fillField");

  base::test::TestFuture<BOOL> future;
  [controller_ fillField:autofill::FieldRendererId(1)
               withValue:u"secret"
              forFrameId:base::SysNSStringToUTF8(kTestFrameID)
       completionHandler:base::CallbackToBlock(future.GetCallback())];
  EXPECT_TRUE(future.Get());
}

// Tests that `actorLoginToolRescansFormsInWebState:noFormsFoundHandler:`
// reports no forms found when the web page content is not HTML.
TEST_F(SharedPasswordControllerTest, ActorLoginToolRescansForms_NonHTML) {
  auto web_frame =
      web::FakeWebFrame::Create(base::SysNSStringToUTF8(kTestFrameID),
                                /*is_main_frame=*/true, GURL(kTestURL));
  AddWebFrame(std::move(web_frame));
  web_state_.SetContentIsHTML(false);

  base::test::TestFuture<void> future;
  [controller_ actorLoginToolRescansFormsInWebState:&web_state_
                                noFormsFoundHandler:base::CallbackToBlock(
                                                        future.GetCallback())];
  EXPECT_TRUE(future.Wait());
}

// Tests that `actorLoginToolRescansFormsInWebState:noFormsFoundHandler:`
// reports no forms found when there are no web frames.
TEST_F(SharedPasswordControllerTest, ActorLoginToolRescansForms_NoFrames) {
  base::test::TestFuture<void> future;
  [controller_ actorLoginToolRescansFormsInWebState:&web_state_
                                noFormsFoundHandler:base::CallbackToBlock(
                                                        future.GetCallback())];
  EXPECT_TRUE(future.Wait());
}

// Tests that `actorLoginToolRescansFormsInWebState:noFormsFoundHandler:`
// reports no forms found when the frame contains no password forms.
TEST_F(SharedPasswordControllerTest,
       ActorLoginToolRescansForms_SingleFrame_NoFormsFound) {
  auto web_frame =
      web::FakeWebFrame::Create(base::SysNSStringToUTF8(kTestFrameID),
                                /*is_main_frame=*/true, GURL(kTestURL));
  web::WebFrame* frame = web_frame.get();
  AddWebFrame(std::move(web_frame));

  OCMExpect([[suggestion_helper_ ignoringNonObjectArgs]
                processWithNoSavedCredentialsWithFrameId:""])
      .andCompareObjectAtIndex(SysNSStringToUTF8(kTestFrameID), 0);
  EXPECT_CALL(password_manager_, OnPasswordFormsRendered);

  id mock_handler =
      [OCMArg checkWithBlock:^(void (^handler)(const std::vector<FormData>&)) {
        handler({});
        return YES;
      }];
  OCMExpect([form_helper_ findPasswordFormsInFrame:frame
                                 completionHandler:mock_handler]);

  base::test::TestFuture<void> future;
  [controller_ actorLoginToolRescansFormsInWebState:&web_state_
                                noFormsFoundHandler:base::CallbackToBlock(
                                                        future.GetCallback())];
  EXPECT_TRUE(future.Wait());
}

// Tests that `actorLoginToolRescansFormsInWebState:noFormsFoundHandler:`
// processes forms and stays silent when the main frame contains a password
// form, since that result is surfaced via `PasswordFormCache` observers.
TEST_F(SharedPasswordControllerTest,
       ActorLoginToolRescansForms_SingleFrame_FormsFound) {
  auto web_frame =
      web::FakeWebFrame::Create(base::SysNSStringToUTF8(kTestFrameID),
                                /*is_main_frame=*/true, GURL(kTestURL));
  web::WebFrame* frame = web_frame.get();
  AddWebFrame(std::move(web_frame));

  EXPECT_CALL(password_manager_, OnPasswordFormsParsed);
  EXPECT_CALL(password_manager_, OnPasswordFormsRendered);

  id mock_handler =
      [OCMArg checkWithBlock:^(void (^handler)(const std::vector<FormData>&)) {
        handler({CreateSignupForm()});
        return YES;
      }];
  OCMExpect([form_helper_ findPasswordFormsInFrame:frame
                                 completionHandler:mock_handler]);

  base::test::TestFuture<void> future;
  [controller_ actorLoginToolRescansFormsInWebState:&web_state_
                                noFormsFoundHandler:base::CallbackToBlock(
                                                        future.GetCallback())];
  EXPECT_FALSE(future.IsReady());
}

// Tests that `actorLoginToolRescansFormsInWebState:noFormsFoundHandler:`
// queries same-origin subframes (and not cross-origin subframes), and stays
// silent when a same-origin subframe contains a form.
TEST_F(SharedPasswordControllerTest,
       ActorLoginToolRescansForms_MultipleFrames_QueriesSameOriginOnly) {
  auto main_web_frame =
      web::FakeWebFrame::Create(base::SysNSStringToUTF8(kTestFrameID),
                                /*is_main_frame=*/true, GURL(kTestURL));
  web::WebFrame* main_frame = main_web_frame.get();
  AddWebFrame(std::move(main_web_frame));

  auto same_origin_subframe = web::FakeWebFrame::Create(
      "same_origin_subframe_id",
      /*is_main_frame=*/false, GURL("https://www.chromium.org/subframe"));
  web::WebFrame* same_origin_frame = same_origin_subframe.get();
  AddWebFrame(std::move(same_origin_subframe));

  auto cross_origin_subframe = web::FakeWebFrame::Create(
      "cross_origin_subframe_id",
      /*is_main_frame=*/false, GURL("https://www.google.com/"));
  AddWebFrame(std::move(cross_origin_subframe));

  // Main frame has no forms.
  OCMExpect([[suggestion_helper_ ignoringNonObjectArgs]
                processWithNoSavedCredentialsWithFrameId:""])
      .andCompareObjectAtIndex(SysNSStringToUTF8(kTestFrameID), 0);

  id main_frame_handler =
      [OCMArg checkWithBlock:^(void (^handler)(const std::vector<FormData>&)) {
        handler({});
        return YES;
      }];
  OCMExpect([form_helper_ findPasswordFormsInFrame:main_frame
                                 completionHandler:main_frame_handler]);

  // Same-origin subframe has forms.
  EXPECT_CALL(password_manager_, OnPasswordFormsParsed);
  EXPECT_CALL(password_manager_, OnPasswordFormsRendered).Times(2);

  id subframe_handler =
      [OCMArg checkWithBlock:^(void (^handler)(const std::vector<FormData>&)) {
        handler({CreateSignupForm()});
        return YES;
      }];
  OCMExpect([form_helper_ findPasswordFormsInFrame:same_origin_frame
                                 completionHandler:subframe_handler]);

  base::test::TestFuture<void> future;
  [controller_ actorLoginToolRescansFormsInWebState:&web_state_
                                noFormsFoundHandler:base::CallbackToBlock(
                                                        future.GetCallback())];
  EXPECT_FALSE(future.IsReady());
}

// Tests that `actorLoginToolRescansFormsInWebState:noFormsFoundHandler:` does
// not crash when called with a nil handler.
TEST_F(SharedPasswordControllerTest,
       ActorLoginToolRescansForms_NilNoFormsFoundHandler) {
  auto web_frame =
      web::FakeWebFrame::Create(base::SysNSStringToUTF8(kTestFrameID),
                                /*is_main_frame=*/true, GURL(kTestURL));
  web::WebFrame* frame = web_frame.get();
  AddWebFrame(std::move(web_frame));

  OCMExpect([[suggestion_helper_ ignoringNonObjectArgs]
                processWithNoSavedCredentialsWithFrameId:""])
      .andCompareObjectAtIndex(SysNSStringToUTF8(kTestFrameID), 0);
  EXPECT_CALL(password_manager_, OnPasswordFormsRendered);

  // Returns no forms so the nil handler is on the path that would be invoked.
  id mock_handler =
      [OCMArg checkWithBlock:^(void (^handler)(const std::vector<FormData>&)) {
        handler({});
        return YES;
      }];
  OCMExpect([form_helper_ findPasswordFormsInFrame:frame
                                 completionHandler:mock_handler]);

  // Calling with nil should not crash.
  [controller_ actorLoginToolRescansFormsInWebState:&web_state_
                                noFormsFoundHandler:nil];
}

// Tests that `actorLoginToolRescansFormsInWebState:noFormsFoundHandler:`
// reports no forms found when multiple same-origin frames are queried and none
// contain password forms.
TEST_F(SharedPasswordControllerTest,
       ActorLoginToolRescansForms_MultipleSameOriginFrames_NoFormsFound) {
  auto main_web_frame =
      web::FakeWebFrame::Create(base::SysNSStringToUTF8(kTestFrameID),
                                /*is_main_frame=*/true, GURL(kTestURL));
  web::WebFrame* main_frame = main_web_frame.get();
  AddWebFrame(std::move(main_web_frame));

  auto same_origin_subframe = web::FakeWebFrame::Create(
      "same_origin_subframe_id",
      /*is_main_frame=*/false, GURL("https://www.chromium.org/subframe"));
  web::WebFrame* same_origin_frame = same_origin_subframe.get();
  AddWebFrame(std::move(same_origin_subframe));

  // Frames are iterated in an unspecified order, so record the notified frame
  // IDs and compare them as an unordered collection.
  __block std::vector<std::string> no_credentials_frame_ids;
  OCMStub([[suggestion_helper_ ignoringNonObjectArgs]
              processWithNoSavedCredentialsWithFrameId:""])
      .andCallBlockWithParameterAtIndex(
          const std::string&, 0, ^(const std::string* frame_id) {
            no_credentials_frame_ids.push_back(*frame_id);
          });
  EXPECT_CALL(password_manager_, OnPasswordFormsRendered).Times(2);

  id main_frame_handler =
      [OCMArg checkWithBlock:^(void (^handler)(const std::vector<FormData>&)) {
        handler({});
        return YES;
      }];
  OCMExpect([form_helper_ findPasswordFormsInFrame:main_frame
                                 completionHandler:main_frame_handler]);

  id subframe_handler =
      [OCMArg checkWithBlock:^(void (^handler)(const std::vector<FormData>&)) {
        handler({});
        return YES;
      }];
  OCMExpect([form_helper_ findPasswordFormsInFrame:same_origin_frame
                                 completionHandler:subframe_handler]);

  base::test::TestFuture<void> future;
  [controller_ actorLoginToolRescansFormsInWebState:&web_state_
                                noFormsFoundHandler:base::CallbackToBlock(
                                                        future.GetCallback())];
  EXPECT_TRUE(future.Wait());
  EXPECT_THAT(no_credentials_frame_ids,
              testing::UnorderedElementsAre(SysNSStringToUTF8(kTestFrameID),
                                            "same_origin_subframe_id"));
}

// Tests that `actorLoginToolRescansFormsInWebState:noFormsFoundHandler:`
// handles a frame being detached/destroyed while extraction is pending, without
// crashing and without treating the detached frame as a success.
TEST_F(SharedPasswordControllerTest,
       ActorLoginToolRescansForms_FrameDestroyedDuringExtraction) {
  auto web_frame =
      web::FakeWebFrame::Create(base::SysNSStringToUTF8(kTestFrameID),
                                /*is_main_frame=*/true, GURL(kTestURL));
  web::WebFrame* frame = web_frame.get();
  AddWebFrame(std::move(web_frame));

  __block void (^extracted_handler)(const std::vector<FormData>&) = nil;
  id mock_handler =
      [OCMArg checkWithBlock:^(void (^handler)(const std::vector<FormData>&)) {
        extracted_handler = [handler copy];
        return YES;
      }];
  OCMExpect([form_helper_ findPasswordFormsInFrame:frame
                                 completionHandler:mock_handler]);

  base::test::TestFuture<void> future;
  [controller_ actorLoginToolRescansFormsInWebState:&web_state_
                                noFormsFoundHandler:base::CallbackToBlock(
                                                        future.GetCallback())];

  ASSERT_TRUE(extracted_handler);

  OCMExpect([[suggestion_helper_ ignoringNonObjectArgs] cleanupForFrameId:""]);
  web_frames_manager_->RemoveWebFrame(base::SysNSStringToUTF8(kTestFrameID));

  extracted_handler({CreateSignupForm()});

  EXPECT_TRUE(future.Wait());
}

// Tests that `checkIfSuggestionsAvailableForForm:...` synchronously returns
// `NO` for `FieldType::kContentEditable` without querying
// `suggestion_helper_` or updating user input state.
TEST_F(SharedPasswordControllerTest,
       CheckSuggestionsUnavailableForContentEditable) {
  AddWebFrame(web::FakeWebFrame::Create(SysNSStringToUTF8(kTestFrameID),
                                        /*is_main_frame=*/true,
                                        GURL(kTestURL)));

  for (ActivityType activity_type :
       {ActivityType::kFocus, ActivityType::kInput}) {
    FormSuggestionProviderQuery* form_query = CreateFormSuggestionQuery(
        FieldType::kContentEditable, activity_type, kTestFrameID);

    base::test::TestFuture<BOOL> future;
    [controller_ checkIfSuggestionsAvailableForForm:form_query
                                     hasUserGesture:YES
                                           webState:&web_state_
                                  completionHandler:base::CallbackToBlock(
                                                        future.GetCallback())];
    ASSERT_TRUE(future.IsReady());
    EXPECT_FALSE(future.Get());
  }
}

// Tests that `checkIfSuggestionsAvailableForForm:...` synchronously returns
// `NO` for `FieldType::kContentEditable` without triggering password form
// extraction through the real `PasswordSuggestionHelper`.
TEST_F(SharedPasswordControllerTestWithRealSuggestionHelper,
       CheckSuggestionsUnavailableForContentEditableSkipsExtraction) {
  web_state_.SetContentIsHTML(true);
  auto web_frame =
      web::FakeWebFrame::Create(SysNSStringToUTF8(kTestFrameID),
                                /*is_main_frame=*/true, GURL(kTestURL));
  [[form_helper_ expect] findPasswordFormsInFrame:web_frame.get()
                                completionHandler:[OCMArg any]];
  AddWebFrame(std::move(web_frame));

  FormSuggestionProviderQuery* form_query = CreateFormSuggestionQuery(
      FieldType::kContentEditable, ActivityType::kFocus, kTestFrameID);

  base::test::TestFuture<BOOL> future;
  [controller_ checkIfSuggestionsAvailableForForm:form_query
                                   hasUserGesture:YES
                                         webState:&web_state_
                                completionHandler:base::CallbackToBlock(
                                                      future.GetCallback())];
  ASSERT_TRUE(future.IsReady());
  EXPECT_FALSE(future.Get());
}

// Tests that `retrieveSuggestionsForForm:webState:completionHandler:`
// synchronously returns no suggestions for `FieldType::kContentEditable`, even
// when passkeys are available.
TEST_F(SharedPasswordControllerTest,
       RetrieveSuggestionsReturnsEmptyForContentEditable) {
  SetupWebAuthnCredentialsDelegate();
  AddWebFrame(web::FakeWebFrame::Create(SysNSStringToUTF8(kTestFrameID),
                                        /*is_main_frame=*/true,
                                        GURL(kTestURL)));

  FormSuggestionProviderQuery* form_query = CreateFormSuggestionQuery(
      FieldType::kContentEditable, ActivityType::kFocus, kTestFrameID);

  base::test::TestFuture<NSArray<FormSuggestion*>*, id<FormSuggestionProvider>>
      future;
  [controller_
      retrieveSuggestionsForForm:form_query
                        webState:&web_state_
               completionHandler:base::CallbackToBlock(future.GetCallback())];
  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(0UL, future.Get<0>().count);
  EXPECT_EQ(controller_, future.Get<1>());
}

// Tests that `webState:didRegisterFormActivity:inFrame:` ignores
// `FieldType::kContentEditable` without recording a focused field or submitted
// driver.
TEST_F(SharedPasswordControllerTest,
       DidRegisterFormActivityIgnoresContentEditable) {
  auto web_frame =
      web::FakeWebFrame::Create(SysNSStringToUTF8(kTestFrameID),
                                /*is_main_frame=*/true, GURL(kTestURL));
  web::FakeWebFrame* frame = web_frame.get();
  AddWebFrame(std::move(web_frame));

  FormActivityParams params;
  params.form_renderer_id = FormRendererId(0);
  params.field_renderer_id = FieldRendererId(1);
  params.field_type = FieldType::kContentEditable;
  for (ActivityType activity_type :
       {ActivityType::kFocus, ActivityType::kInput, ActivityType::kKeyUp,
        ActivityType::kChange, ActivityType::kBlur}) {
    params.type = activity_type;
    [controller_ webState:&web_state_
        didRegisterFormActivity:params
                        inFrame:frame];
  }

  // Verify `_lastFocused*` was not populated (`form_helper_` and
  // `password_manager_` are strict mocks, so `extractPasswordFormData:` or
  // `SetGenerationElementAndTypeForForm` would fail if generation proceeded).
  EXPECT_CALL(password_manager_, SetGenerationElementAndTypeForForm).Times(0);
  [controller_ triggerPasswordGeneration];

  // Verify `_lastSubmittedPasswordManagerDriver` was not populated.
  web::FakeNavigationContext navigation_context;
  navigation_context.SetHasCommitted(true);
  navigation_context.SetIsSameDocument(false);
  navigation_context.SetIsRendererInitiated(true);
  EXPECT_CALL(password_manager_, DidNavigateMainFrame(true));
  OCMExpect([suggestion_helper_ resetForNewPage]);
  web_state_.OnNavigationFinished(&navigation_context);
}

// Tests that `webState:didRegisterFormActivity:inFrame:` on a
// `FieldType::kContentEditable` element clears the previously focused form and
// field identifiers so password generation is no longer triggered on them.
TEST_F(SharedPasswordControllerTest,
       DidRegisterFormActivityResetsFocusedFieldOnContentEditable) {
  auto web_frame =
      web::FakeWebFrame::Create(SysNSStringToUTF8(kTestFrameID),
                                /*is_main_frame=*/true, GURL(kTestURL));
  web::FakeWebFrame* frame = web_frame.get();
  AddWebFrame(std::move(web_frame));

  struct FocusCase {
    FieldType focused_field_type;
    ActivityType editable_activity;
  };
  const FocusCase cases[] = {
      {FieldType::kObfuscated, ActivityType::kFocus},
      {FieldType::kText, ActivityType::kFocus},
      {FieldType::kText, ActivityType::kBlur},
  };

  FormActivityParams field_focus;
  field_focus.form_renderer_id = FormRendererId(10);
  field_focus.field_renderer_id = FieldRendererId(20);
  field_focus.type = ActivityType::kFocus;

  FormActivityParams editable_params;
  editable_params.form_renderer_id = FormRendererId(30);
  editable_params.field_renderer_id = FieldRendererId(40);
  editable_params.field_type = FieldType::kContentEditable;

  for (const FocusCase& test_case : cases) {
    field_focus.field_type = test_case.focused_field_type;
    [controller_ webState:&web_state_
        didRegisterFormActivity:field_focus
                        inFrame:frame];

    // Confirm `_lastFocused*` is populated before the contenteditable event.
    OCMExpect([form_helper_ extractPasswordFormData:FormRendererId(10)
                                            inFrame:frame
                                  completionHandler:[OCMArg any]]);
    EXPECT_CALL(password_manager_,
                SetGenerationElementAndTypeForForm(
                    dummy_driver_.get(), FormRendererId(10),
                    FieldRendererId(20), PasswordGenerationType::kManual));
    [controller_ triggerPasswordGeneration];
    EXPECT_OCMOCK_VERIFY(form_helper_);

    // Register activity on a `FieldType::kContentEditable` element and verify
    // the previously focused field is cleared (`form_helper_` and
    // `password_manager_` are strict mocks, so a second extraction or
    // generation call would fail).
    editable_params.type = test_case.editable_activity;
    [controller_ webState:&web_state_
        didRegisterFormActivity:editable_params
                        inFrame:frame];

    [controller_ triggerPasswordGeneration];
  }
}

// Verifies that `-disconnect` stops observing the web state, tears down helper
// links, removes the driver factory, clears the delegate, and is safe to call
// multiple times or before `-webStateDestroyed:`.
TEST_F(SharedPasswordControllerTest, DisconnectStopsObservingAndIsIdempotent) {
  OCMExpect([form_helper_ setDelegate:nil]);
  OCMExpect([suggestion_helper_ disconnect]);

  [controller_ disconnect];
  EXPECT_OCMOCK_VERIFY(form_helper_);
  EXPECT_OCMOCK_VERIFY(suggestion_helper_);
  EXPECT_EQ(IOSPasswordManagerDriverFactory::FromWebState(&web_state_),
            nullptr);
  EXPECT_EQ(controller_.delegate, nil);

  // Subsequent `-disconnect` and `-webStateDestroyed:` calls must be no-ops
  // (strict helper mocks would fail if called again).
  [controller_ disconnect];
  [controller_ webStateDestroyed:&web_state_];

  // WebState notifications after disconnect must not reach `password_manager_`
  // (which is a strict mock).
  web::FakeNavigationContext navigation_context;
  navigation_context.SetHasCommitted(true);
  navigation_context.SetIsSameDocument(false);
  navigation_context.SetIsRendererInitiated(true);
  web_state_.OnNavigationFinished(&navigation_context);
}

// Tests that password generation data is tracked independently per frame when
// multiple frames have forms with the same `FormRendererId`.
TEST_F(SharedPasswordControllerTest, FormGenerationDataScopedByFrame) {
  web::WebFrame* main_frame =
      AddFakeWebFrame(SysNSStringToUTF8(kTestFrameID), /*is_main_frame=*/true);
  web::WebFrame* child_frame = AddFakeWebFrame(
      SysNSStringToUTF8(kTestRemoteFrameID), /*is_main_frame=*/false);

  // Register forms with the same `FormRendererId` in both frames with distinct
  // field IDs.
  [controller_
      formEligibleForGenerationFound:{FormRendererId(1), FieldRendererId(2),
                                      FieldRendererId(3)}
                          forFrameId:main_frame->GetFrameId()];
  [controller_
      formEligibleForGenerationFound:{FormRendererId(1), FieldRendererId(10),
                                      FieldRendererId(11)}
                          forFrameId:child_frame->GetFrameId()];

  // Main frame offers generation on its own field (2), not the child frame's
  // field (10).
  EXPECT_TRUE(HasGenerationSuggestion(main_frame, FormRendererId(1),
                                      FieldRendererId(2)));
  EXPECT_FALSE(HasGenerationSuggestion(main_frame, FormRendererId(1),
                                       FieldRendererId(10)));

  // Child frame offers generation on its own field (10), not the main frame's
  // field (2).
  EXPECT_TRUE(HasGenerationSuggestion(child_frame, FormRendererId(1),
                                      FieldRendererId(10)));
  EXPECT_FALSE(HasGenerationSuggestion(child_frame, FormRendererId(1),
                                       FieldRendererId(2)));

  // Injecting into the main frame uses the main frame's field IDs (2, 3).
  OCMExpect([form_helper_
               fillPasswordForm:FormRendererId(1)
                        inFrame:main_frame
          newPasswordIdentifier:FieldRendererId(2)
      confirmPasswordIdentifier:FieldRendererId(3)
              generatedPassword:SysUTF16ToNSString(kGeneratedPassword)
              completionHandler:[OCMArg any]]);
  InjectGeneratedPassword(main_frame, FormRendererId(1));
  EXPECT_OCMOCK_VERIFY(form_helper_);

  // Injecting into the child frame uses the child frame's field IDs (10, 11).
  OCMExpect([form_helper_
               fillPasswordForm:FormRendererId(1)
                        inFrame:child_frame
          newPasswordIdentifier:FieldRendererId(10)
      confirmPasswordIdentifier:FieldRendererId(11)
              generatedPassword:SysUTF16ToNSString(kGeneratedPassword)
              completionHandler:[OCMArg any]]);
  InjectGeneratedPassword(child_frame, FormRendererId(1));
}

// Tests that password generation data survives same-document navigations, and
// is cleared on committed cross-document main-frame navigations (including to
// untrusted URLs).
TEST_F(SharedPasswordControllerTest,
       ClearsFormGenerationDataOnMainFrameNavigation) {
  web::WebFrame* main_frame =
      AddFakeWebFrame(SysNSStringToUTF8(kTestFrameID), /*is_main_frame=*/true);
  const autofill::PasswordFormGenerationData generation_data = {
      FormRendererId(1), FieldRendererId(2), FieldRendererId(3)};
  [controller_ formEligibleForGenerationFound:generation_data
                                   forFrameId:main_frame->GetFrameId()];
  controller_.isPasswordGenerated = YES;

  // Same-document navigation preserves generation data.
  web::FakeNavigationContext same_doc_nav;
  same_doc_nav.SetHasCommitted(true);
  same_doc_nav.SetIsSameDocument(true);
  web_state_.OnNavigationFinished(&same_doc_nav);
  EXPECT_TRUE(controller_.isPasswordGenerated);
  EXPECT_TRUE(HasGenerationSuggestion(main_frame, FormRendererId(1),
                                      FieldRendererId(2)));

  // Cross-document main-frame navigation clears generation data regardless of
  // whether the committed URL is trusted.
  web::FakeNavigationContext cross_doc_nav;
  cross_doc_nav.SetHasCommitted(true);
  cross_doc_nav.SetIsSameDocument(false);
  cross_doc_nav.SetIsRendererInitiated(false);
  for (bool trusted : {true, false}) {
    SCOPED_TRACE(trusted);
    [controller_ formEligibleForGenerationFound:generation_data
                                     forFrameId:main_frame->GetFrameId()];
    controller_.isPasswordGenerated = YES;
    if (trusted) {
      OCMExpect([suggestion_helper_ resetForNewPage]);
      EXPECT_CALL(password_manager_,
                  DidNavigateMainFrame(/*form_may_be_submitted=*/false));
    }
    web_state_.set_trust_last_committed_url(trusted);
    web_state_.OnNavigationFinished(&cross_doc_nav);
    web_state_.set_trust_last_committed_url(true);

    EXPECT_FALSE(controller_.isPasswordGenerated);
    EXPECT_FALSE(HasGenerationSuggestion(main_frame, FormRendererId(1),
                                         FieldRendererId(2)));
    // `form_helper_` is a strict mock; injection must be a no-op.
    InjectGeneratedPassword(main_frame, FormRendererId(1));
  }
}

// Tests that detaching a frame removes its password generation entries without
// affecting other frames.
TEST_F(SharedPasswordControllerTest, ClearsFormGenerationDataOnFrameDetach) {
  web::WebFrame* main_frame =
      AddFakeWebFrame(SysNSStringToUTF8(kTestFrameID), /*is_main_frame=*/true);
  const std::string iframe_id = SysNSStringToUTF8(kTestRemoteFrameID);
  AddFakeWebFrame(iframe_id, /*is_main_frame=*/false);

  [controller_
      formEligibleForGenerationFound:{FormRendererId(1), FieldRendererId(2),
                                      FieldRendererId(3)}
                          forFrameId:main_frame->GetFrameId()];
  [controller_
      formEligibleForGenerationFound:{FormRendererId(1), FieldRendererId(10),
                                      FieldRendererId(11)}
                          forFrameId:iframe_id];

  OCMExpect([[suggestion_helper_ ignoringNonObjectArgs] cleanupForFrameId:""]);
  EXPECT_CALL(password_manager_, OnIframeDetach).Times(1);
  web_frames_manager_->RemoveWebFrame(iframe_id);

  // Main frame generation entry remains intact.
  EXPECT_TRUE(HasGenerationSuggestion(main_frame, FormRendererId(1),
                                      FieldRendererId(2)));

  // Late registration for an already-detached frame is ignored.
  [controller_
      formEligibleForGenerationFound:{FormRendererId(1), FieldRendererId(10),
                                      FieldRendererId(11)}
                          forFrameId:iframe_id];

  // Re-adding a frame with the same frame ID does not reuse removed or ignored
  // data, and injection invokes its completion handler on early return.
  web::WebFrame* new_iframe =
      AddFakeWebFrame(iframe_id, /*is_main_frame=*/false);
  EXPECT_FALSE(HasGenerationSuggestion(new_iframe, FormRendererId(1),
                                       FieldRendererId(10)));
  __block bool completion_called = false;
  [controller_
      injectGeneratedPasswordForFormId:FormRendererId(1)
                               inFrame:new_iframe
                     generatedPassword:SysUTF16ToNSString(kGeneratedPassword)
                     completionHandler:^{
                       completion_called = true;
                     }];
  EXPECT_TRUE(completion_called);

  // Registration after WebState destruction is a safe no-op.
  OCMExpect([form_helper_ setDelegate:nil]);
  OCMExpect([suggestion_helper_ disconnect]);
  [controller_ webStateDestroyed:&web_state_];
  [controller_
      formEligibleForGenerationFound:{FormRendererId(1), FieldRendererId(2),
                                      FieldRendererId(3)}
                          forFrameId:main_frame->GetFrameId()];
  InjectGeneratedPassword(main_frame, FormRendererId(1));
}

// Tests that detaching a frame clears `isPasswordGenerated` only when the
// detached frame owns the generated password.
TEST_F(SharedPasswordControllerTest,
       ClearsGeneratedPasswordStateOnlyWhenOwningFrameDetaches) {
  const std::string main_frame_id = SysNSStringToUTF8(kTestFrameID);
  web::WebFrame* main_frame =
      AddFakeWebFrame(main_frame_id, /*is_main_frame=*/true);
  const std::string iframe_id = SysNSStringToUTF8(kTestRemoteFrameID);
  AddFakeWebFrame(iframe_id, /*is_main_frame=*/false);

  // Complete password generation in `main_frame` so `isPasswordGenerated` and
  // `passwordGeneratedIdentifier` are populated.
  CompletePasswordGenerationInFrame(main_frame);
  ASSERT_TRUE(controller_.isPasswordGenerated);

  // Detaching an unrelated iframe preserves main-frame generated-password
  // state.
  OCMExpect([[suggestion_helper_ ignoringNonObjectArgs] cleanupForFrameId:""]);
  EXPECT_CALL(password_manager_, OnIframeDetach).Times(1);
  web_frames_manager_->RemoveWebFrame(iframe_id);
  EXPECT_TRUE(controller_.isPasswordGenerated);

  // Detaching the owning frame clears generated-password state.
  OCMExpect([[suggestion_helper_ ignoringNonObjectArgs] cleanupForFrameId:""]);
  web_frames_manager_->RemoveWebFrame(main_frame_id);
  EXPECT_FALSE(controller_.isPasswordGenerated);
}

// Tests editing a generated password when multiple frames are present.
TEST_F(SharedPasswordControllerTest, EditGeneratedPasswordWithMultipleFrames) {
  const std::string main_frame_id = SysNSStringToUTF8(kTestFrameID);
  web::WebFrame* main_frame =
      AddFakeWebFrame(main_frame_id, /*is_main_frame=*/true);
  const std::string child_frame_id = SysNSStringToUTF8(kTestRemoteFrameID);
  web::WebFrame* child_frame =
      AddFakeWebFrame(child_frame_id, /*is_main_frame=*/false);

  FormData form_data = CompletePasswordGenerationInFrame(main_frame);
  ASSERT_TRUE(controller_.isPasswordGenerated);
  const FormRendererId form_id = form_data.renderer_id();
  const FieldRendererId password_field_id = form_data.fields()[1].renderer_id();

  [controller_
      formEligibleForGenerationFound:{form_id,
                                      autofill::test::MakeFieldRendererId(),
                                      autofill::test::MakeFieldRendererId()}
                          forFrameId:child_frame_id];

  auto send_input = [&](web::WebFrame* frame, NSString* typed_value) {
    FormSuggestionProviderQuery* query = CreateFormSuggestionQuery(
        FieldType::kObfuscated, ActivityType::kInput,
        base::SysUTF8ToNSString(frame->GetFrameId()), @"form", form_id,
        @"field", password_field_id, typed_value);
    OCMExpect([[suggestion_helper_ ignoringNonObjectArgs]
        isPasswordFieldOnForm:query
                     webFrame:frame]);
    OCMExpect([suggestion_helper_
        checkIfSuggestionsAvailableForForm:query
                         completionHandler:[OCMArg any]]);
    OCMExpect([form_helper_ updateFieldDataOnUserInput:password_field_id
                                               inFrame:frame
                                            inputValue:typed_value]);
    EXPECT_CALL(password_manager_,
                UpdateStateOnUserInput(_, _, testing::Optional(form_id),
                                       password_field_id,
                                       base::SysNSStringToUTF16(typed_value)));
    [controller_ checkIfSuggestionsAvailableForForm:query
                                     hasUserGesture:YES
                                           webState:&web_state_
                                  completionHandler:^(BOOL){
                                  }];
  };

  // Input in `child_frame` does not affect the generated password state.
  send_input(child_frame, @"other_password");
  EXPECT_TRUE(controller_.isPasswordGenerated);
  send_input(child_frame, @"ab");
  EXPECT_TRUE(controller_.isPasswordGenerated);

  // Editing the field in `main_frame` updates the generated password.
  OCMExpect([form_helper_ fillPasswordForm:form_id
                                   inFrame:main_frame
                     newPasswordIdentifier:password_field_id
                 confirmPasswordIdentifier:FieldRendererId()
                         generatedPassword:@"edited_password"
                         completionHandler:[OCMArg any]]);
  send_input(main_frame, @"edited_password");
  EXPECT_TRUE(controller_.isPasswordGenerated);
  EXPECT_OCMOCK_VERIFY(form_helper_);

  // Shortening the field in `main_frame` clears the generated password.
  EXPECT_CALL(password_manager_, OnPasswordNoLongerGenerated);
  send_input(main_frame, @"x");
  EXPECT_FALSE(controller_.isPasswordGenerated);
}

// Tests that password generation data registered with an invalid frame ID is
// ignored and never matched, including for manually triggered generation.
TEST_F(SharedPasswordControllerTest, IgnoresGenerationDataWithInvalidFrameId) {
  web::WebFrame* invalid_frame =
      AddFakeWebFrame("invalid-frame-id", /*is_main_frame=*/true);
  [controller_
      formEligibleForGenerationFound:{FormRendererId(1), FieldRendererId(2),
                                      FieldRendererId(3)}
                          forFrameId:"invalid-frame-id"];

  EXPECT_FALSE(HasGenerationSuggestion(invalid_frame, FormRendererId(1),
                                       FieldRendererId(2)));
  InjectGeneratedPassword(invalid_frame, FormRendererId(1));
  [controller_ triggerPasswordGenerationForFormId:FormRendererId(1)
                                  fieldIdentifier:FieldRendererId(2)
                                          inFrame:invalid_frame->AsWeakPtr()
                                        proactive:NO];
}

// Tests that retrieving suggestions skips password generation when the driver
// factory has been removed from the WebState.
TEST_F(SharedPasswordControllerTestWithRealSuggestionHelper,
       RetrieveSuggestionsSkipsGenerationWhenDriverFactoryMissing) {
  FormSuggestionProviderQuery* form_query = CreateFormSuggestionQuery(
      FieldType::kObfuscated, ActivityType::kFocus, kTestFrameID);

  web::FakeWebFrame* frame = AddFakeWebFrame(SysNSStringToUTF8(kTestFrameID),
                                             /*is_main_frame=*/true);

  autofill::PasswordFormGenerationData form_generation_data = {
      form_query.formRendererID, form_query.fieldRendererID,
      form_query.fieldRendererID};
  [controller_ formEligibleForGenerationFound:form_generation_data
                                   forFrameId:frame->GetFrameId()];

  IOSPasswordManagerDriverFactory::RemoveFromWebState(&web_state_);

  base::test::TestFuture<NSArray<FormSuggestion*>*, id<FormSuggestionProvider>>
      future;
  [controller_
      retrieveSuggestionsForForm:form_query
                        webState:&web_state_
               completionHandler:base::CallbackToBlock(future.GetCallback())];
  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(0UL, future.Get<0>().count);
  EXPECT_EQ(controller_, future.Get<1>());
}

// Tests that password generation aborts before extraction or notifying the
// password manager when the driver factory is already missing.
TEST_F(SharedPasswordControllerTestWithRealSuggestionHelper,
       GeneratePasswordStopsWhenDriverFactoryMissing) {
  FormData form_data = test_helpers::MakeSimpleFormData();
  form_data.set_renderer_id(FormRendererId(1));
  test_api(form_data).field(1).set_renderer_id(FieldRendererId(2));
  const autofill::FormRendererId form_id = form_data.renderer_id();
  const autofill::FieldRendererId field_id =
      form_data.fields().back().renderer_id();

  web::FakeWebFrame* frame = AddFakeWebFrame(SysNSStringToUTF8(kTestFrameID),
                                             /*is_main_frame=*/true);

  autofill::PasswordFormGenerationData form_generation_data = {
      form_id, field_id, autofill::FieldRendererId(0)};
  [controller_ formEligibleForGenerationFound:form_generation_data
                                   forFrameId:frame->GetFrameId()];

  IOSPasswordManagerDriverFactory::RemoveFromWebState(&web_state_);

  OCMReject([[delegate_ ignoringNonObjectArgs]
            sharedPasswordController:controller_
      showGeneratedPotentialPassword:[OCMArg any]
                           proactive:NO
                               frame:frame->AsWeakPtr()
                     decisionHandler:[OCMArg any]]);
  // `form_helper_` and `password_manager_` are strict mocks, so neither form
  // extraction nor `SetGenerationElementAndTypeForForm` may run.
  [controller_ didSelectSuggestion:CreateGeneratePasswordSuggestion()
                           atIndex:0
                              form:@"test-form-name"
                    formRendererID:form_id
                   fieldIdentifier:@"test-field-id"
                   fieldRendererID:field_id
                           frameID:kTestFrameID
                 completionHandler:nil];
}

// Tests that password generation stops without calling
// `OnPasswordNoLongerGenerated` if the driver factory is removed while form
// data extraction is in flight.
TEST_F(SharedPasswordControllerTestWithRealSuggestionHelper,
       GeneratePasswordStopsWhenDriverFactoryRemovedMidExtraction) {
  FormData form_data = test_helpers::MakeSimpleFormData();
  form_data.set_renderer_id(FormRendererId(1));
  test_api(form_data).field(1).set_renderer_id(FieldRendererId(2));
  const autofill::FormRendererId form_id = form_data.renderer_id();
  const autofill::FieldRendererId field_id =
      form_data.fields().back().renderer_id();

  web::FakeWebFrame* frame = AddFakeWebFrame(SysNSStringToUTF8(kTestFrameID),
                                             /*is_main_frame=*/true);

  autofill::PasswordFormGenerationData form_generation_data = {
      form_id, field_id, autofill::FieldRendererId(0)};
  [controller_ formEligibleForGenerationFound:form_generation_data
                                   forFrameId:frame->GetFrameId()];

  __block void (^captured_extract_handler)(BOOL, const FormData&) = nil;
  OCMExpect([form_helper_ extractPasswordFormData:form_id
                                          inFrame:frame
                                completionHandler:[OCMArg any]])
      .andDo(^(NSInvocation* invocation) {
        __unsafe_unretained void (^handler)(BOOL, const FormData&) = nil;
        [invocation getArgument:&handler atIndex:4];
        captured_extract_handler = [handler copy];
      });
  EXPECT_CALL(password_manager_, SetGenerationElementAndTypeForForm);

  [controller_ didSelectSuggestion:CreateGeneratePasswordSuggestion()
                           atIndex:0
                              form:@"test-form-name"
                    formRendererID:form_id
                   fieldIdentifier:@"test-field-id"
                   fieldRendererID:field_id
                           frameID:kTestFrameID
                 completionHandler:nil];
  ASSERT_TRUE(captured_extract_handler);

  IOSPasswordManagerDriverFactory::RemoveFromWebState(&web_state_);

  OCMReject([[delegate_ ignoringNonObjectArgs]
            sharedPasswordController:controller_
      showGeneratedPotentialPassword:[OCMArg any]
                           proactive:NO
                               frame:frame->AsWeakPtr()
                     decisionHandler:[OCMArg any]]);
  // `password_manager_` is a strict mock, so `OnPasswordNoLongerGenerated`
  // must not be called.
  captured_extract_handler(/*found=*/YES, form_data);
}

// Tests that main-frame and subframe submissions are skipped when the driver
// factory is missing.
TEST_F(SharedPasswordControllerTestWithRealSuggestionHelper,
       MissingDriverSkipsSubmission) {
  web::FakeWebFrame* main_frame =
      AddFakeWebFrame(SysNSStringToUTF8(kTestFrameID), /*is_main_frame=*/true);
  web::FakeWebFrame* subframe = AddFakeWebFrame(
      SysNSStringToUTF8(kTestRemoteFrameID), /*is_main_frame=*/false);
  FormData form = test_helpers::MakeSimpleFormData();

  IOSPasswordManagerDriverFactory::RemoveFromWebState(&web_state_);

  [controller_ formHelper:form_helper_ didSubmitForm:form inFrame:main_frame];
  [controller_ formHelper:form_helper_ didSubmitForm:form inFrame:subframe];
}

// Tests that form extraction with a missing driver skips `password_manager_`
// callbacks, completes pending suggestion queries even when forms are
// non-empty, and preserves the frameless non-HTML `OnPasswordFormsRendered`
// path.
TEST_F(SharedPasswordControllerTestWithRealSuggestionHelper,
       MissingDriverSkipsExtractionAndCompletesPendingQuery) {
  web::FakeWebFrame* main_frame =
      AddFakeWebFrame(SysNSStringToUTF8(kTestFrameID), /*is_main_frame=*/true);
  web::FakeWebFrame* subframe = AddFakeWebFrame(
      SysNSStringToUTF8(kTestRemoteFrameID), /*is_main_frame=*/false);
  FormData form = test_helpers::MakeSimpleFormData();

  // Queue a pending focus query on `main_frame`.
  FormSuggestionProviderQuery* focus_query = CreateFormSuggestionQuery(
      FieldType::kText, ActivityType::kFocus, kTestFrameID);
  [[form_helper_ expect] findPasswordFormsInFrame:main_frame
                                completionHandler:[OCMArg any]];
  base::test::TestFuture<BOOL> available_future;
  [controller_
      checkIfSuggestionsAvailableForForm:focus_query
                          hasUserGesture:NO
                                webState:&web_state_
                       completionHandler:base::CallbackToBlock(
                                             available_future.GetCallback())];
  ASSERT_FALSE(available_future.IsReady());

  IOSPasswordManagerDriverFactory::RemoveFromWebState(&web_state_);

  // Non-empty extraction on a real frame with a missing driver completes the
  // pending query with NO without notifying `password_manager_`.
  [controller_ didFinishPasswordFormExtraction:{form}
                         triggeredByFormChange:NO
                                       inFrame:main_frame];
  ASSERT_TRUE(available_future.IsReady());
  EXPECT_FALSE(available_future.Get());

  // Empty extraction on a subframe with a missing driver must not call
  // `password_manager_` (so subframe filtering in `OnPasswordFormsRendered()`
  // is not skipped).
  [controller_ didFinishPasswordFormExtraction:{}
                         triggeredByFormChange:NO
                                       inFrame:subframe];

  // Frameless empty extraction (non-HTML page) still notifies
  // `OnPasswordFormsRendered(nullptr, {})`.
  EXPECT_CALL(password_manager_,
              OnPasswordFormsRendered(nullptr, testing::IsEmpty()));
  [controller_ didFinishPasswordFormExtraction:{}
                         triggeredByFormChange:NO
                                       inFrame:nullptr];
}

// Tests that user input updates skip `UpdateStateOnUserInput` when the driver
// factory is missing.
TEST_F(SharedPasswordControllerTestWithRealSuggestionHelper,
       MissingDriverSkipsUserInputUpdate) {
  web::FakeWebFrame* main_frame =
      AddFakeWebFrame(SysNSStringToUTF8(kTestFrameID), /*is_main_frame=*/true);

  IOSPasswordManagerDriverFactory::RemoveFromWebState(&web_state_);

  FormSuggestionProviderQuery* input_query = CreateFormSuggestionQuery(
      FieldType::kText, ActivityType::kInput, kTestFrameID);
  [[form_helper_ expect] updateFieldDataOnUserInput:input_query.fieldRendererID
                                            inFrame:main_frame
                                         inputValue:input_query.typedValue];
  base::test::TestFuture<BOOL> available_future;
  [controller_
      checkIfSuggestionsAvailableForForm:input_query
                          hasUserGesture:YES
                                webState:&web_state_
                       completionHandler:base::CallbackToBlock(
                                             available_future.GetCallback())];
  ASSERT_TRUE(available_future.IsReady());
}

// Tests that generated password presaving skips `OnPresaveGeneratedPassword`
// and leaves `isPasswordGenerated` false when the driver factory is missing.
TEST_F(SharedPasswordControllerTestWithRealSuggestionHelper,
       MissingDriverSkipsPresave) {
  web::FakeWebFrame* main_frame =
      AddFakeWebFrame(SysNSStringToUTF8(kTestFrameID), /*is_main_frame=*/true);

  FormData form = test_helpers::MakeSimpleFormData();
  form.set_renderer_id(FormRendererId(1));
  test_api(form).field(0).set_renderer_id(FieldRendererId(2));
  test_api(form).field(1).set_renderer_id(FieldRendererId(3));
  const autofill::FormRendererId form_id = form.renderer_id();
  const autofill::FieldRendererId password_field_id =
      form.fields()[1].renderer_id();
  const LocalFrameToken frame_token = GetLocalFrameToken(main_frame);
  form.set_host_frame(frame_token);
  for (auto& field : test_api(form).fields()) {
    field.set_host_frame(frame_token);
  }
  [controller_ formEligibleForGenerationFound:{form_id, password_field_id,
                                               password_field_id}
                                   forFrameId:main_frame->GetFrameId()];

  IOSPasswordManagerDriverFactory::RemoveFromWebState(&web_state_);

  OCMExpect([form_helper_ fillPasswordForm:form_id
                                   inFrame:main_frame
                     newPasswordIdentifier:password_field_id
                 confirmPasswordIdentifier:password_field_id
                         generatedPassword:@"generated"
                         completionHandler:[OCMArg any]])
      .andDo(^(NSInvocation* invocation) {
        __unsafe_unretained void (^handler)(BOOL) = nil;
        [invocation getArgument:&handler atIndex:7];
        handler(/*success=*/YES);
      });
  OCMExpect([form_helper_ extractPasswordFormData:form_id
                                          inFrame:main_frame
                                completionHandler:[OCMArg any]])
      .andDo(^(NSInvocation* invocation) {
        __unsafe_unretained void (^handler)(BOOL, const FormData&) = nil;
        [invocation getArgument:&handler atIndex:4];
        handler(/*found=*/YES, form);
      });
  [controller_ injectGeneratedPasswordForFormId:form_id
                                        inFrame:main_frame
                              generatedPassword:@"generated"
                              completionHandler:nil];
  EXPECT_FALSE(controller_.isPasswordGenerated);
}

// Tests that `webState:didRegisterFormRemoval:inFrame:` ignores a null frame
// and a missing driver without notifying `password_manager_`.
TEST_F(SharedPasswordControllerTestWithRealSuggestionHelper,
       DidRegisterFormRemovalIgnoresNullFrameAndMissingDriver) {
  web::FakeWebFrame* frame = AddFakeWebFrame(SysNSStringToUTF8(kTestFrameID),
                                             /*is_main_frame=*/true);

  autofill::FormRemovalParams params;
  params.removed_forms = {autofill::FormRendererId(1)};

  // Null frame must be ignored.
  [controller_ webState:&web_state_
      didRegisterFormRemoval:params
                     inFrame:nullptr];

  // Missing driver factory must also be ignored.
  IOSPasswordManagerDriverFactory::RemoveFromWebState(&web_state_);
  [controller_ webState:&web_state_
      didRegisterFormRemoval:params
                     inFrame:frame];
}

// Tests that iframe detachment ignores a missing driver without notifying
// `password_manager_`.
TEST_F(SharedPasswordControllerTestWithRealSuggestionHelper,
       FrameBecameUnavailableIgnoresMissingDriver) {
  web::FakeWebFrame* frame = AddFakeWebFrame(SysNSStringToUTF8(kTestFrameID),
                                             /*is_main_frame=*/false);
  const std::string frame_id = frame->GetFrameId();

  IOSPasswordManagerDriverFactory::RemoveFromWebState(&web_state_);
  web_frames_manager_->RemoveWebFrame(frame_id);
}

// Tests that `PasswordAutofillAgent::DidFillField()` is a no-op when the
// driver factory has been removed from the WebState.
TEST_F(SharedPasswordControllerTest, DidFillFieldIgnoresMissingDriver) {
  auto frame = web::FakeWebFrame::Create("frameID", /*is_main_frame=*/true,
                                         GURL(kTestURL));
  IOSPasswordManagerDriverFactory::RemoveFromWebState(&web_state_);

  auto* agent = autofill::PasswordAutofillAgent::FromWebState(&web_state_);
  ASSERT_TRUE(agent);
  agent->DidFillField(frame.get(), autofill::FormRendererId(1),
                      autofill::FieldRendererId(2), u"value");
}

// Tests that `didFinishPasswordFormExtraction:` is ignored while the WebState
// is being destroyed, including on the frameless non-HTML path.
TEST_F(SharedPasswordControllerTest,
       ExtractionIgnoredWhileWebStateIsBeingDestroyed) {
  web_state_.set_is_being_destroyed(true);
  [controller_ didFinishPasswordFormExtraction:{}
                         triggeredByFormChange:NO
                                       inFrame:nullptr];
  web_state_.set_is_being_destroyed(false);
}

// Tests that server autofill predictions are skipped when the driver factory
// has been removed from the WebState.
TEST_F(SharedPasswordControllerTest,
       ServerPredictionsSkippedWhenDriverFactoryMissing) {
  const LocalFrameToken frame_token(MakeLocalFrameToken());
  const GURL url(kTestURL);

  auto main_frame = web::FakeWebFrame::Create(frame_token.ToString(),
                                              /*is_main_frame=*/true, url);
  web::WebFrame* main_frame_ptr = main_frame.get();
  AddWebFrame(std::move(main_frame));

  FormData main_form = CreateFormDataForRenderFrameHost(
      main_frame_ptr, url, frame_token,
      {CreateTestFormField("Username", "username", "",
                           autofill::FormControlType::kInputText)});
  AutofillDriverIOS::FromWebStateAndWebFrame(&web_state_, main_frame_ptr)
      ->FormsSeen(/*updated_forms=*/{main_form}, /*removed_forms=*/{});
  TestBrowserAutofillManager* manager =
      autofill_manager_injector_->GetForFrame(main_frame_ptr);
  ASSERT_TRUE(manager);
  ASSERT_TRUE(manager->FindCachedFormById(main_form.global_id()));

  IOSPasswordManagerDriverFactory::RemoveFromWebState(&web_state_);

  using Observer = autofill::AutofillManager::Observer;
  manager->NotifyObservers(&Observer::OnFieldTypesDetermined,
                           main_form.global_id(),
                           Observer::FieldTypeSource::kAutofillServer);
}

// Tests that public, bridge, observer, and async generation entry points are
// safe no-ops after `-disconnect` has cleared the controller's references.
TEST_F(SharedPasswordControllerTest, PostDisconnectCallsAreSafeNoOps) {
  auto web_frame =
      web::FakeWebFrame::Create(SysNSStringToUTF8(kTestFrameID),
                                /*is_main_frame=*/true, GURL(kTestURL));
  web::FakeWebFrame* frame = web_frame.get();
  AddWebFrame(std::move(web_frame));

  // Prepare in-flight fill and extraction callbacks to fire after disconnect.
  FormData form_data = CreateSignupForm(GetLocalFrameToken(frame));
  const autofill::FormRendererId form_id = form_data.renderer_id();
  const autofill::FieldRendererId password_field_id =
      form_data.fields()[1].renderer_id();
  [controller_ formEligibleForGenerationFound:{form_id, password_field_id,
                                               password_field_id}
                                   forFrameId:frame->GetFrameId()];

  __block void (^captured_fill_handler)(BOOL) = nil;
  OCMExpect([form_helper_ fillPasswordForm:form_id
                                   inFrame:frame
                     newPasswordIdentifier:password_field_id
                 confirmPasswordIdentifier:password_field_id
                         generatedPassword:@"generated"
                         completionHandler:[OCMArg any]])
      .andDo(^(NSInvocation* invocation) {
        __unsafe_unretained void (^handler)(BOOL) = nil;
        [invocation getArgument:&handler atIndex:7];
        captured_fill_handler = [handler copy];
      });
  [controller_ injectGeneratedPasswordForFormId:form_id
                                        inFrame:frame
                              generatedPassword:@"generated"
                              completionHandler:nil];
  ASSERT_TRUE(captured_fill_handler);

  __block void (^captured_extract_handler)(BOOL, const FormData&) = nil;
  OCMExpect([form_helper_ extractPasswordFormData:form_id
                                          inFrame:frame
                                completionHandler:[OCMArg any]])
      .andDo(^(NSInvocation* invocation) {
        __unsafe_unretained void (^handler)(BOOL, const FormData&) = nil;
        [invocation getArgument:&handler atIndex:4];
        captured_extract_handler = [handler copy];
      });
  captured_fill_handler(/*success=*/YES);
  ASSERT_TRUE(captured_extract_handler);

  OCMExpect([form_helper_ setDelegate:nil]);
  OCMExpect([suggestion_helper_ disconnect]);
  [controller_ disconnect];
  EXPECT_OCMOCK_VERIFY(form_helper_);
  EXPECT_OCMOCK_VERIFY(suggestion_helper_);

  std::vector<autofill::FieldRendererId> empty_renderer_ids;
  OCMReject([[delegate_ ignoringNonObjectArgs]
      attachListenersForPasswordGenerationBottomSheet:empty_renderer_ids
                                           forFrameId:""]);

  // Late async generation callbacks firing after disconnect must not trigger
  // extraction, presaving, or state mutation.
  captured_fill_handler(/*success=*/YES);
  captured_extract_handler(/*found=*/YES, form_data);
  EXPECT_FALSE(controller_.isPasswordGenerated);

  base::test::TestFuture<void> inject_future;
  [controller_
      injectGeneratedPasswordForFormId:form_id
                               inFrame:frame
                     generatedPassword:@"generated"
                     completionHandler:base::CallbackToBlock(
                                           inject_future.GetCallback())];
  EXPECT_TRUE(inject_future.IsReady());

  base::test::TestFuture<void> rescan_future;
  [controller_
      actorLoginToolRescansFormsInWebState:&web_state_
                       noFormsFoundHandler:base::CallbackToBlock(
                                               rescan_future.GetCallback())];
  EXPECT_TRUE(rescan_future.IsReady());

  autofill::FormActivityParams activity_params;
  activity_params.type = ActivityType::kFocus;
  [controller_ webState:&web_state_
      didRegisterFormActivity:activity_params
                      inFrame:frame];

  autofill::FormRemovalParams removal_params;
  removal_params.removed_forms = {autofill::FormRendererId(1)};
  [controller_ webState:&web_state_
      didRegisterFormRemoval:removal_params
                     inFrame:frame];

  PasswordFormFillData fill_data;
  fill_data.wait_for_username = true;
  [controller_ processPasswordFormFillData:fill_data
                                forFrameId:frame->GetFrameId()
                               isMainFrame:YES
                         forSecurityOrigin:frame->GetSecurityOrigin()];
  [controller_ onNoSavedCredentialsWithFrameId:frame->GetFrameId()];
  [controller_ formEligibleForGenerationFound:{form_id, password_field_id,
                                               password_field_id}
                                   forFrameId:frame->GetFrameId()];
  [controller_
      attachListenersForPasswordGenerationFields:{form_id, password_field_id,
                                                  password_field_id}
                                      forFrameId:frame->GetFrameId()];

  base::test::TestFuture<BOOL> scroll_future;
  [controller_ scrollAndCheckViewAreaVisible:autofill::FieldRendererId(1)
                                  forFrameId:frame->GetFrameId()
                           completionHandler:base::CallbackToBlock(
                                                 scroll_future.GetCallback())];
  ASSERT_TRUE(scroll_future.IsReady());
  EXPECT_FALSE(scroll_future.Get());

  base::test::TestFuture<BOOL> fill_field_future;
  [controller_
              fillField:autofill::FieldRendererId(1)
              withValue:u"secret"
             forFrameId:frame->GetFrameId()
      completionHandler:base::CallbackToBlock(fill_field_future.GetCallback())];
  ASSERT_TRUE(fill_field_future.IsReady());
  EXPECT_FALSE(fill_field_future.Get());

  FormSuggestion* suggestion = [FormSuggestion
      suggestionWithValue:@"test-value"
       displayDescription:nil
                     icon:nil
                     type:autofill::SuggestionType::kPasswordEntry
                  payload:autofill::Suggestion::Payload()
           requiresReauth:NO];
  base::test::TestFuture<void> select_future;
  [controller_
      didSelectSuggestion:suggestion
                  atIndex:0
                     form:@"test-form"
           formRendererID:form_id
          fieldIdentifier:@"test-field"
          fieldRendererID:password_field_id
                  frameID:kTestFrameID
        completionHandler:base::CallbackToBlock(select_future.GetCallback())];
  EXPECT_TRUE(select_future.IsReady());

  [controller_ didSelectSuggestion:suggestion
                           atIndex:0
                              form:@"test-form"
                    formRendererID:form_id
                   fieldIdentifier:@"test-field"
                   fieldRendererID:password_field_id
                           frameID:kTestFrameID
                 completionHandler:nil];

  FormSuggestionProviderQuery* form_query = CreateFormSuggestionQuery(
      FieldType::kObfuscated, ActivityType::kFocus, kTestFrameID);
  base::test::TestFuture<BOOL> available_future;
  [controller_
      checkIfSuggestionsAvailableForForm:form_query
                          hasUserGesture:YES
                                webState:&web_state_
                       completionHandler:base::CallbackToBlock(
                                             available_future.GetCallback())];
  ASSERT_TRUE(available_future.IsReady());
  EXPECT_FALSE(available_future.Get());

  base::test::TestFuture<NSArray<FormSuggestion*>*, id<FormSuggestionProvider>>
      retrieve_future;
  [controller_ retrieveSuggestionsForForm:form_query
                                 webState:&web_state_
                        completionHandler:base::CallbackToBlock(
                                              retrieve_future.GetCallback())];
  ASSERT_TRUE(retrieve_future.IsReady());
  EXPECT_EQ(0UL, retrieve_future.Get<0>().count);
  EXPECT_EQ(controller_, retrieve_future.Get<1>());

  [controller_ triggerPasswordGenerationForFormId:FormRendererId(1)
                                  fieldIdentifier:FieldRendererId(2)
                                          inFrame:frame->AsWeakPtr()
                                        proactive:YES];

  [controller_ formHelper:form_helper_ didSubmitForm:form_data inFrame:frame];

  [controller_ webFramesManager:web_frames_manager_
         frameBecameUnavailable:frame->GetFrameId()];
  EXPECT_OCMOCK_VERIFY(delegate_);
}

// Tests that `fillPasswordSuggestion:` uses contextual fill data and sets
// `triggeredOnField` when a field was focused.
TEST_F(SharedPasswordControllerTest, FillPasswordSuggestionWithFocusedField) {
  PasswordSuggestionFillTestContext context = SetUpPasswordSuggestionFillTest();

  autofill::FormRendererId form_id(1);
  autofill::FieldRendererId field_id(2);
  FocusFieldInFrame(context.main_frame, form_id, field_id);

  base::test::TestFuture<BOOL> future;
  [controller_
      fillPasswordSuggestion:u"user"
                    password:u"pass"
                  forFrameId:base::SysNSStringToUTF8(kTestFrameID)
           completionHandler:base::CallbackToBlock(future.GetCallback())];
  EXPECT_TRUE(future.Get());
  EXPECT_TRUE(context.suggestion_helper.contextualLookupCalled);
  EXPECT_FALSE(context.suggestion_helper.contextlessLookupCalled);
  EXPECT_FALSE(context.suggestion_helper.lastLikelyRealPasswordField);
  EXPECT_EQ(form_id, context.suggestion_helper.lastFormId);
  EXPECT_EQ(field_id, context.suggestion_helper.lastFieldId);
  EXPECT_EQ(field_id, context.form_helper.triggeredOnFieldPassed);
  EXPECT_EQ(u"pass", context.form_helper.passwordFilled);
}

// Tests that `fillPasswordSuggestion:` fails cleanly without calling
// contextless `FillData` lookup when no field was focused.
TEST_F(SharedPasswordControllerTest,
       FillPasswordSuggestionWithoutFocusedField) {
  PasswordSuggestionFillTestContext context = SetUpPasswordSuggestionFillTest();

  base::test::TestFuture<BOOL> future;
  [controller_
      fillPasswordSuggestion:u"user"
                    password:u"pass"
                  forFrameId:base::SysNSStringToUTF8(kTestFrameID)
           completionHandler:base::CallbackToBlock(future.GetCallback())];
  EXPECT_FALSE(future.Get());
  EXPECT_FALSE(context.suggestion_helper.contextualLookupCalled);
  EXPECT_FALSE(context.suggestion_helper.contextlessLookupCalled);
  EXPECT_EQ(autofill::FieldRendererId(),
            context.form_helper.triggeredOnFieldPassed);
}

// Tests that `fillPasswordSuggestion:` rejects filling in a different frame or
// after the focused frame becomes unavailable.
TEST_F(SharedPasswordControllerTest,
       FillPasswordSuggestionRejectsCrossFrameAndUnavailableFrame) {
  PasswordSuggestionFillTestContext context =
      SetUpPasswordSuggestionFillTest(/*add_remote_frame=*/true);

  FocusFieldInFrame(context.main_frame, autofill::FormRendererId(1),
                    autofill::FieldRendererId(2), FieldType::kObfuscated);

  // Reject fill targeting another frame.
  {
    base::test::TestFuture<BOOL> future;
    [controller_
        fillPasswordSuggestion:u"user"
                      password:u"pass"
                    forFrameId:base::SysNSStringToUTF8(kTestRemoteFrameID)
             completionHandler:base::CallbackToBlock(future.GetCallback())];
    EXPECT_FALSE(future.Get());
  }

  // Simulate focused frame destruction clearing cached focus identifiers.
  EXPECT_CALL(password_manager_, OnIframeDetach).Times(0);
  [controller_ webFramesManager:web_frames_manager_
         frameBecameUnavailable:context.main_frame->GetFrameId()];
  {
    base::test::TestFuture<BOOL> future;
    [controller_
        fillPasswordSuggestion:u"user"
                      password:u"pass"
                    forFrameId:base::SysNSStringToUTF8(kTestFrameID)
             completionHandler:base::CallbackToBlock(future.GetCallback())];
    EXPECT_FALSE(future.Get());
  }

  EXPECT_FALSE(context.suggestion_helper.contextualLookupCalled);
  EXPECT_FALSE(context.suggestion_helper.contextlessLookupCalled);
}

// Tests that `fillPasswordSuggestion:` delegates password-field classification
// to `PasswordSuggestionHelper`, rejects obfuscated non-password fields (e.g.,
// masked CVCs/OTPs), and never retries with `YES` on failure.
TEST_F(SharedPasswordControllerTest,
       FillPasswordSuggestionDoesNotCoerceNonPasswordFieldToPassword) {
  PasswordSuggestionFillTestContext context = SetUpPasswordSuggestionFillTest();

  FocusFieldInFrame(context.main_frame, autofill::FormRendererId(1),
                    autofill::FieldRendererId(2), FieldType::kText);

  context.suggestion_helper.failContextualLookup = YES;
  {
    base::test::TestFuture<BOOL> future;
    [controller_
        fillPasswordSuggestion:u"user"
                      password:u"pass"
                    forFrameId:base::SysNSStringToUTF8(kTestFrameID)
             completionHandler:base::CallbackToBlock(future.GetCallback())];
    EXPECT_FALSE(future.Get());
  }
  EXPECT_TRUE(context.suggestion_helper.isPasswordFieldChecked);
  EXPECT_EQ(1, context.suggestion_helper.contextualLookupCount);
  EXPECT_FALSE(context.suggestion_helper.lastLikelyRealPasswordField);
  EXPECT_FALSE(context.suggestion_helper.contextlessLookupCalled);

  // An obfuscated field that `PasswordSuggestionHelper` classifies as a
  // non-password field must not be treated as `likelyRealPasswordField`.
  FocusFieldInFrame(context.main_frame, autofill::FormRendererId(1),
                    autofill::FieldRendererId(3), FieldType::kObfuscated);
  context.suggestion_helper.isPasswordFieldOverride = @NO;
  context.suggestion_helper.failContextualLookup = NO;
  {
    base::test::TestFuture<BOOL> future;
    [controller_
        fillPasswordSuggestion:u"user"
                      password:u"pass"
                    forFrameId:base::SysNSStringToUTF8(kTestFrameID)
             completionHandler:base::CallbackToBlock(future.GetCallback())];
    EXPECT_TRUE(future.Get());
  }
  EXPECT_EQ(2, context.suggestion_helper.contextualLookupCount);
  EXPECT_FALSE(context.suggestion_helper.lastLikelyRealPasswordField);

  context.suggestion_helper.isPasswordFieldOverride = @YES;
  {
    base::test::TestFuture<BOOL> future;
    [controller_
        fillPasswordSuggestion:u"user"
                      password:u"pass"
                    forFrameId:base::SysNSStringToUTF8(kTestFrameID)
             completionHandler:base::CallbackToBlock(future.GetCallback())];
    EXPECT_TRUE(future.Get());
  }
  EXPECT_EQ(3, context.suggestion_helper.contextualLookupCount);
  EXPECT_TRUE(context.suggestion_helper.lastLikelyRealPasswordField);
}

// Tests that `fillPasswordSuggestion:` rejects untrusted pages and that
// committed main-frame navigations reset cached focus state even when
// navigating to an untrusted URL.
TEST_F(SharedPasswordControllerTest,
       FillPasswordSuggestionRejectsUntrustedUrlAndNavigationReset) {
  PasswordSuggestionFillTestContext context = SetUpPasswordSuggestionFillTest();

  FocusFieldInFrame(context.main_frame, autofill::FormRendererId(1),
                    autofill::FieldRendererId(2), FieldType::kObfuscated);

  // Untrusted committed URL rejects filling even if focus state is populated.
  web_state_.set_trust_last_committed_url(false);
  {
    base::test::TestFuture<BOOL> future;
    [controller_
        fillPasswordSuggestion:u"user"
                      password:u"pass"
                    forFrameId:base::SysNSStringToUTF8(kTestFrameID)
             completionHandler:base::CallbackToBlock(future.GetCallback())];
    EXPECT_FALSE(future.Get());
  }

  // Committed main-frame navigation to an untrusted URL still clears focus
  // state so restoring trust cannot fill the stale pre-navigation field.
  web::FakeNavigationContext nav_context;
  nav_context.SetHasCommitted(true);
  nav_context.SetIsSameDocument(false);
  [controller_ webState:&web_state_ didFinishNavigation:&nav_context];

  web_state_.set_trust_last_committed_url(true);
  {
    base::test::TestFuture<BOOL> future;
    [controller_
        fillPasswordSuggestion:u"user"
                      password:u"pass"
                    forFrameId:base::SysNSStringToUTF8(kTestFrameID)
             completionHandler:base::CallbackToBlock(future.GetCallback())];
    EXPECT_FALSE(future.Get());
  }

  EXPECT_FALSE(context.suggestion_helper.contextualLookupCalled);
  EXPECT_FALSE(context.suggestion_helper.contextlessLookupCalled);
}

// Tests that `SharedPasswordController -disconnect` detaches
// `PasswordAutofillManager` on active frame drivers even when retained.
TEST_F(SharedPasswordControllerTest,
       DisconnectDetachesPasswordAutofillManager) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kAutofillSuggestionPipelineIOS,
      {{kAutofillSuggestionPipelineStageParamName, "2"}});

  web::WebFrame* frame = AddFakeWebFrame(base::SysNSStringToUTF8(kTestFrameID),
                                         /*is_main_frame=*/true);
  scoped_refptr<IOSPasswordManagerDriver> retained_driver =
      IOSPasswordManagerDriverFactory::GetRetainableDriver(&web_state_, frame);
  ASSERT_TRUE(retained_driver);
  EXPECT_NE(retained_driver->GetPasswordAutofillManager(), nullptr);
  EXPECT_NE(retained_driver->GetPasswordManagerDelegate(), nullptr);

  OCMExpect([form_helper_ setDelegate:nil]);
  OCMExpect([suggestion_helper_ disconnect]);
  [controller_ disconnect];

  EXPECT_EQ(retained_driver->GetPasswordAutofillManager(), nullptr);
  EXPECT_EQ(retained_driver->GetPasswordManagerDelegate(), nullptr);
}

// TODO(crbug.com/40701292): Finish unit testing the rest of the public API.
}  // namespace password_manager
