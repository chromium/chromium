// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/manual_fill/model/manual_fill_injection_handler.h"

#import <cstdint>
#import <memory>
#import <optional>
#import <string>
#import <string_view>
#import <utility>
#import <vector>

#import "base/base64.h"
#import "base/functional/bind.h"
#import "base/memory/raw_ptr.h"
#import "base/strings/string_number_conversions.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/run_until.h"
#import "components/autofill/core/common/form_data.h"
#import "components/autofill/core/common/form_field_data.h"
#import "components/autofill/core/common/unique_ids.h"
#import "components/autofill/ios/browser/autofill_java_script_feature.h"
#import "components/autofill/ios/browser/form_suggestion.h"
#import "components/autofill/ios/common/javascript_feature_util.h"
#import "components/autofill/ios/form_util/form_activity_params.h"
#import "components/autofill/ios/form_util/test_form_activity_tab_helper.h"
#import "components/password_manager/core/browser/passkey_credential.h"
#import "components/password_manager/core/browser/password_manager.h"
#import "components/password_manager/core/browser/password_manager_test_utils.h"
#import "components/password_manager/core/browser/password_store/test_password_store.h"
#import "components/password_manager/ios/account_select_fill_data.h"
#import "components/password_manager/ios/ios_password_manager_driver_factory.h"
#import "components/password_manager/ios/password_manager_java_script_feature.h"
#import "components/password_manager/ios/shared_password_controller.h"
#import "components/prefs/pref_service.h"
#import "components/webauthn/core/browser/test_passkey_model.h"
#import "components/webauthn/ios/fake_ios_passkey_client.h"
#import "components/webauthn/ios/ios_webauthn_credentials_delegate.h"
#import "components/webauthn/ios/ios_webauthn_credentials_delegate_factory.h"
#import "components/webauthn/ios/passkey_java_script_feature.h"
#import "components/webauthn/ios/passkey_tab_helper.h"
#import "ios/chrome/browser/autofill/manual_fill/model/manual_fill_credential.h"
#import "ios/chrome/browser/autofill/model/form_suggestion_client.h"
#import "ios/chrome/browser/level_up/model/level_up_service.h"
#import "ios/chrome/browser/level_up/model/level_up_service_factory.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_profile_password_store_factory.h"
#import "ios/chrome/browser/passwords/model/password_tab_helper.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/test/fake_web_state_list_delegate.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/common/ui/reauthentication/reauthentication_protocol.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/security/security_style.h"
#import "ios/web/public/security/ssl_status.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_client.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/js_test_util.h"
#import "ios/web/public/test/scoped_testing_web_client.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/web_state.h"
#import "net/test/cert_test_util.h"
#import "net/test/test_data_directory.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "url/gurl.h"
#import "url/origin.h"

using PasswordFillCompletionHandler = void (^)(BOOL success);
using url::Origin;
using web::FakeWebFrame;

namespace {

constexpr std::string_view kMainFrameUrl = "https://example.com/";
constexpr std::string_view kCrossOriginFrameUrl = "https://other.test/";
constexpr std::string_view kTestPasskeyCredentialId = "cred-id";
constexpr char16_t kTestPassword[] = u"secret-password";

constexpr autofill::FormRendererId kFormRendererId(1);
constexpr autofill::FieldRendererId kUsernameFieldRendererId(2);
constexpr autofill::FieldRendererId kPasswordFieldRendererId(3);

// `FakeWebState` subclass that allows simulating `IsBeingDestroyed()` returning
// true during teardown while `base::WeakPtr<web::WebState>` is still valid.
class DestroyingFakeWebState : public web::FakeWebState {
 public:
  bool IsBeingDestroyed() const override { return is_being_destroyed_; }

  void set_is_being_destroyed(bool is_being_destroyed) {
    is_being_destroyed_ = is_being_destroyed;
  }

 private:
  bool is_being_destroyed_ = false;
};

// Creates a password credential for `kMainFrameUrl`.
ManualFillCredential* CreatePasswordCredential() {
  return [[ManualFillCredential alloc]
        initWithUsername:@"user@example.com"
                password:base::SysUTF16ToNSString(kTestPassword)
             displayName:nil
                siteName:@"example.com"
                    host:@"example.com"
                     URL:GURL(kMainFrameUrl)
      isBackupCredential:NO];
}

// Creates a passkey credential for `kMainFrameUrl`.
ManualFillCredential* CreatePasskeyCredential() {
  return [[ManualFillCredential alloc]
         initWithUsername:@"user@example.com"
              displayName:@"Test User"
                 siteName:@"example.com"
                     host:@"example.com"
                      URL:GURL(kMainFrameUrl)
      passkeyCredentialId:base::SysUTF8ToNSString(
                              base::Base64Encode(kTestPasskeyCredentialId))];
}

}  // namespace

// Fake `PasswordFormHelper` that captures the completion handler passed to
// `fillPasswordFormWithFillData:...` without invoking JavaScript.
@interface ManualFillTestPasswordFormHelper : NSObject

// Completion handler captured from the latest password fill call. Cleared by
// tests once invoked or discarded.
@property(nonatomic, copy)
    PasswordFillCompletionHandler capturedCompletionHandler;

// Captures `completionHandler` in `capturedCompletionHandler` without invoking
// JavaScript.
- (void)fillPasswordFormWithFillData:(password_manager::FillData)fillData
                             inFrame:(web::WebFrame*)frame
                    triggeredOnField:(autofill::FieldRendererId)fieldRendererID
                   triggerSubmission:(BOOL)triggerSubmission
                   completionHandler:
                       (PasswordFillCompletionHandler)completionHandler;

@end

@implementation ManualFillTestPasswordFormHelper

- (void)fillPasswordFormWithFillData:(password_manager::FillData)fillData
                             inFrame:(web::WebFrame*)frame
                    triggeredOnField:(autofill::FieldRendererId)fieldRendererID
                   triggerSubmission:(BOOL)triggerSubmission
                   completionHandler:
                       (PasswordFillCompletionHandler)completionHandler {
  self.capturedCompletionHandler = completionHandler;
}

@end

// Reauthentication module that defers completion until invoked by the test.
@interface DeferredReauthenticationModule : NSObject <ReauthenticationProtocol>
// Pending completion handler captured by `attemptReauthWithLocalizedReason:`.
@property(nonatomic, copy) ReauthenticationResultBlock pendingHandler;
@end

@implementation DeferredReauthenticationModule

#pragma mark - ReauthenticationProtocol

- (BOOL)canAttemptReauthWithBiometrics {
  return YES;
}

- (BOOL)canAttemptReauth {
  return YES;
}

- (void)attemptReauthWithLocalizedReason:(NSString*)localizedReason
                    canReusePreviousAuth:(BOOL)canReusePreviousAuth
                                 handler:(ReauthenticationResultBlock)handler {
  self.pendingHandler = handler;
}

- (void)clearAuthValidity {
  // No-op.
}

@end

// Test fixture for `ManualFillInjectionHandler`.
class ManualFillInjectionHandlerTest : public PlatformTest {
 protected:
  ManualFillInjectionHandlerTest()
      : web_client_(std::make_unique<web::FakeWebClient>()),
        web_state_list_(&web_state_list_delegate_) {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        IOSChromeProfilePasswordStoreFactory::GetInstance(),
        base::BindOnce(&password_manager::BuildPasswordStore<
                       password_manager::TestPasswordStore>));
    profile_ = std::move(builder).Build();
    profile_->GetPrefs()->SetBoolean(prefs::kLevelUpOptIn, true);
    web::test::OverrideJavaScriptFeatures(
        profile_.get(),
        {autofill::AutofillJavaScriptFeature::GetInstance(),
         password_manager::PasswordManagerJavaScriptFeature::GetInstance(),
         webauthn::PasskeyJavaScriptFeature::GetInstance()});

    auto web_state = std::make_unique<DestroyingFakeWebState>();
    web_state_ = web_state.get();
    web_state_->SetBrowserState(profile_.get());
    web_state_->SetCurrentURL(GURL(kMainFrameUrl));

    auto navigation_manager = std::make_unique<web::FakeNavigationManager>();
    navigation_item_ = web::NavigationItem::Create();
    navigation_item_->SetURL(GURL(kMainFrameUrl));
    navigation_item_->GetSSL().certificate =
        net::ImportCertFromFile(net::GetTestCertsDirectory(), "ok_cert.pem");
    navigation_item_->GetSSL().security_style =
        web::SECURITY_STYLE_AUTHENTICATED;
    navigation_manager->SetVisibleItem(navigation_item_.get());
    navigation_manager->SetLastCommittedItem(navigation_item_.get());
    web_state_->SetNavigationManager(std::move(navigation_manager));

    const web::ContentWorld autofill_world =
        ContentWorldForAutofillJavascriptFeatures();
    auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
    frames_manager_ = frames_manager.get();
    web_state_->SetWebFramesManager(autofill_world, std::move(frames_manager));

    const web::ContentWorld passkey_world =
        webauthn::PasskeyJavaScriptFeature::GetInstance()
            ->GetSupportedContentWorld();
    if (passkey_world != autofill_world) {
      auto passkey_frames_manager =
          std::make_unique<web::FakeWebFramesManager>();
      passkey_frames_manager_ = passkey_frames_manager.get();
      web_state_->SetWebFramesManager(passkey_world,
                                      std::move(passkey_frames_manager));
    }

    web_state_list_.InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate());

    reauth_module_ = [[DeferredReauthenticationModule alloc] init];
    handler_ = [[ManualFillInjectionHandler alloc]
          initWithWebStateList:&web_state_list_
          securityAlertHandler:nil
        reauthenticationModule:reauth_module_
          formSuggestionClient:nil
        autofillProviderGetter:base::BindRepeating(
                                   [](web::WebState* web_state)
                                       -> id<FormSuggestionProvider> {
                                     return nil;
                                   })];
  }

  void TearDown() override {
    passkey_frames_manager_ = nullptr;
    frames_manager_ = nullptr;
    web_state_ = nullptr;
    handler_ = nil;
    reauth_module_ = nil;
    PlatformTest::TearDown();
  }

  // Adds a frame with the given `frame_id`, main-frame flag, and security
  // origin to the active web state.
  FakeWebFrame* AddFrame(const std::string& frame_id,
                         bool is_main_frame,
                         const GURL& security_origin) {
    auto frame = FakeWebFrame::Create(frame_id, is_main_frame, security_origin);
    frame->set_browser_state(web_state_->GetBrowserState());
    FakeWebFrame* frame_ptr = frame.get();
    frames_manager_->AddWebFrame(std::move(frame));
    if (passkey_frames_manager_) {
      auto passkey_frame =
          FakeWebFrame::Create(frame_id, is_main_frame, security_origin);
      passkey_frame->set_browser_state(web_state_->GetBrowserState());
      passkey_frames_manager_->AddWebFrame(std::move(passkey_frame));
    }
    return frame_ptr;
  }

  // Adds a main frame with `url` under `web::kMainFakeFrameId`.
  FakeWebFrame* AddMainFrame(const GURL& url = GURL(kMainFrameUrl)) {
    return AddFrame(web::kMainFakeFrameId, /*is_main_frame=*/true, url);
  }

  // Adds a main frame at `kMainFrameUrl`, simulates user-gesture focus on it,
  // and records it as the active manual fill frame.
  FakeWebFrame* AddAndFocusMainFrame(bool obfuscated_field = false) {
    FakeWebFrame* frame = AddMainFrame();
    SimulateFocusOnFrame(frame, obfuscated_field, /*has_user_gesture=*/true);
    [handler_ recordFocusedFrame];
    return frame;
  }

  // Simulates a focus event on a field in `frame`.
  void SimulateFocusOnFrame(FakeWebFrame* frame,
                            bool obfuscated_field,
                            bool has_user_gesture) {
    autofill::FormActivityParams params;
    params.frame_id = frame->GetFrameId();
    params.is_main_frame = frame->IsMainFrame();
    params.form_name = "form";
    params.form_renderer_id = kFormRendererId;
    params.field_identifier = "field";
    params.field_renderer_id = kUsernameFieldRendererId;
    params.field_type =
        obfuscated_field ? autofill::FormActivityParams::FieldType::kObfuscated
                         : autofill::FormActivityParams::FieldType::kText;
    params.type = autofill::FormActivityParams::ActivityType::kFocus;
    params.has_user_gesture = has_user_gesture;

    autofill::TestFormActivityTabHelper test_form_activity_tab_helper(
        web_state_);
    test_form_activity_tab_helper.FormActivityRegistered(frame, params);
  }

  // Triggers password injection for `password` into the currently focused
  // password field.
  void StartPasswordInjection(NSString* password) {
    [handler_ userDidPickContent:password
                   passwordField:YES
                   requiresHTTPS:YES
                 jumpToNextField:NO
               requiresSameFrame:YES];
  }

  // Triggers form autofill for `credential` with reauthentication enabled.
  void StartFormAutofill(ManualFillCredential* credential,
                         bool requires_same_frame = true) {
    [handler_ autofillFormWithCredential:credential
                            shouldReauth:YES
                       requiresSameFrame:requires_same_frame];
  }

  // Returns whether `frame`'s last JS call invoked `function_name` with
  // `expected_arg`.
  bool FrameReceivedJavaScriptCall(FakeWebFrame* frame,
                                   std::u16string_view function_name,
                                   std::u16string_view expected_arg) {
    const std::u16string last_call = frame->GetLastJavaScriptCall();
    return last_call.find(function_name) != std::u16string::npos &&
           last_call.find(expected_arg) != std::u16string::npos;
  }

  // Replaces the main frame under `web::kMainFakeFrameId` with a cross-origin
  // frame at `kCrossOriginFrameUrl`.
  FakeWebFrame* ReplaceMainFrameWithCrossOriginFrame() {
    frames_manager_->RemoveWebFrame(web::kMainFakeFrameId);
    if (passkey_frames_manager_) {
      passkey_frames_manager_->RemoveWebFrame(web::kMainFakeFrameId);
    }
    return AddMainFrame(GURL(kCrossOriginFrameUrl));
  }

  // Asserts that reauthentication is pending and invokes its completion
  // handler with `ReauthenticationResult::kSuccess`.
  void CompletePendingReauth() {
    ReauthenticationResultBlock handler = reauth_module_.pendingHandler;
    ASSERT_TRUE(handler);
    reauth_module_.pendingHandler = nil;
    handler(ReauthenticationResult::kSuccess);
  }

  // Registers a parsed login form with `PasswordManager` for `frame` matching
  // the form and field renderer IDs used by `SimulateFocusOnFrame`.
  void RegisterParsedPasswordForm(FakeWebFrame* frame) {
    if (!PasswordTabHelper::FromWebState(web_state_)) {
      PasswordTabHelper::CreateForWebState(web_state_);
    }
    PasswordTabHelper* tab_helper = PasswordTabHelper::FromWebState(web_state_);
    ASSERT_TRUE(tab_helper);

    const GURL url = frame->GetSecurityOrigin().GetURL();
    autofill::FormData form;
    form.set_url(url);
    form.set_action(url);
    form.set_renderer_id(kFormRendererId);

    autofill::FormFieldData username_field;
    username_field.set_name(u"username");
    username_field.set_form_control_type(autofill::FormControlType::kInputText);
    username_field.set_renderer_id(kUsernameFieldRendererId);
    username_field.set_is_focusable(true);

    autofill::FormFieldData password_field;
    password_field.set_name(u"password");
    password_field.set_form_control_type(
        autofill::FormControlType::kInputPassword);
    password_field.set_renderer_id(kPasswordFieldRendererId);
    password_field.set_is_focusable(true);

    form.set_fields({username_field, password_field});

    password_manager::PasswordManagerDriver* driver =
        IOSPasswordManagerDriverFactory::FromWebStateAndWebFrame(web_state_,
                                                                 frame);
    ASSERT_TRUE(driver);
    tab_helper->GetPasswordManager()->OnPasswordFormsParsed(driver, {form});
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return tab_helper->GetPasswordManager()->GetParsedObservedForm(
                 driver, kUsernameFieldRendererId) != nullptr;
    }));
    frame->ClearJavaScriptCallHistory();
  }

  // Registers a parsed login form, simulates focus on its username field,
  // triggers manual password credential filling, and returns the captured
  // asynchronous completion handler.
  PasswordFillCompletionHandler TriggerPasswordFill() {
    FakeWebFrame* frame = AddAndFocusMainFrame();
    RegisterParsedPasswordForm(frame);
    if (HasFatalFailure()) {
      return nil;
    }

    PasswordTabHelper* password_tab_helper =
        PasswordTabHelper::FromWebState(web_state_);
    SharedPasswordController* shared_password_controller =
        password_tab_helper->GetSharedPasswordController();
    if (!shared_password_controller) {
      return nil;
    }
    ManualFillTestPasswordFormHelper* fake_form_helper =
        [[ManualFillTestPasswordFormHelper alloc] init];
    id mock_shared_password_controller =
        OCMPartialMock(shared_password_controller);
    OCMStub([mock_shared_password_controller formHelper])
        .andReturn(fake_form_helper);

    [handler_ autofillFormWithCredential:CreatePasswordCredential()
                            shouldReauth:NO
                       requiresSameFrame:YES];

    PasswordFillCompletionHandler captured_completion =
        fake_form_helper.capturedCompletionHandler;
    fake_form_helper.capturedCompletionHandler = nil;
    [mock_shared_password_controller stopMocking];
    mock_shared_password_controller = nil;

    return captured_completion;
  }

  // Returns the current Level Up passwords autofilled stat count.
  int PasswordsAutofilledStatCount() const {
    LevelUpService* level_up_service =
        LevelUpServiceFactory::GetForProfile(profile_.get());
    return level_up_service->GetStatValue(
        LevelUpTaskStatType::kPasswordsAutofilled);
  }

  // Configures `PasskeyTabHelper` and primes `IOSWebAuthnCredentialsDelegate`
  // for `frame` directly via `OnCredentialsReceived`.
  webauthn::IOSWebAuthnCredentialsDelegate* SetUpPasskeyDelegateForFrame(
      FakeWebFrame* frame) {
    if (!passkey_model_) {
      passkey_model_.emplace();
      webauthn::PasskeyTabHelper::CreateForWebState(
          web_state_, &*passkey_model_, /*password_store=*/nullptr,
          std::make_unique<webauthn::FakeIOSPasskeyClient>());
    }

    const std::string rp_id = frame->GetSecurityOrigin().host();
    const std::vector<uint8_t> credential_id(kTestPasskeyCredentialId.begin(),
                                             kTestPasskeyCredentialId.end());
    password_manager::PasskeyCredential passkey(
        password_manager::PasskeyCredential::Source::kGooglePasswordManager,
        password_manager::PasskeyCredential::RpId(rp_id),
        password_manager::PasskeyCredential::CredentialId(credential_id),
        password_manager::PasskeyCredential::UserId({1, 2, 3}),
        password_manager::PasskeyCredential::Username("user"));

    const std::string request_id =
        "request-id-" + base::NumberToString(++next_passkey_request_id_);
    webauthn::IOSWebAuthnCredentialsDelegateFactory* factory =
        webauthn::IOSWebAuthnCredentialsDelegateFactory::GetFactory(web_state_);
    webauthn::IOSWebAuthnCredentialsDelegate* delegate =
        factory->GetDelegateForFrameId(frame->GetFrameId());
    if (delegate) {
      delegate->OnCredentialsReceived({std::move(passkey)}, request_id,
                                      /*is_conditional=*/true);
    }
    return delegate;
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  web::ScopedTestingWebClient web_client_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::optional<webauthn::TestPasskeyModel> passkey_model_;
  std::unique_ptr<web::NavigationItem> navigation_item_;
  FakeWebStateListDelegate web_state_list_delegate_;
  WebStateList web_state_list_;
  raw_ptr<DestroyingFakeWebState> web_state_ = nullptr;
  raw_ptr<web::FakeWebFramesManager> frames_manager_ = nullptr;
  raw_ptr<web::FakeWebFramesManager> passkey_frames_manager_ = nullptr;
  int next_passkey_request_id_ = 0;
  DeferredReauthenticationModule* reauth_module_ = nil;
  ManualFillInjectionHandler* handler_ = nil;
};

// Tests that invoking the password fill completion handler while the `WebState`
// is alive records the Level Up password autofilled stat.
TEST_F(ManualFillInjectionHandlerTest,
       RecordsStatOnPasswordFillCompletionWhenWebStateAlive) {
  ASSERT_EQ(PasswordsAutofilledStatCount(), 0);
  PasswordFillCompletionHandler captured_completion = TriggerPasswordFill();
  ASSERT_TRUE(captured_completion);

  captured_completion(YES);

  EXPECT_EQ(PasswordsAutofilledStatCount(), 1);
}

// Tests that invoking the password fill completion handler after the `WebState`
// has been destroyed does not dereference a dangling `WebState` pointer or
// record the stat.
TEST_F(ManualFillInjectionHandlerTest,
       DoesNotUseWebStateAfterDestructionInPasswordFillCompletion) {
  ASSERT_EQ(PasswordsAutofilledStatCount(), 0);
  PasswordFillCompletionHandler captured_completion = TriggerPasswordFill();
  ASSERT_TRUE(captured_completion);

  // Clear test handles referencing the `WebState` before closing it.
  passkey_frames_manager_ = nullptr;
  frames_manager_ = nullptr;
  web_state_ = nullptr;

  web_state_list_.CloseWebStateAt(0, WebStateList::ClosingReason::kDefault);

  // Invoking the fill completion after `WebState` destruction must not crash
  // or increment the stat.
  captured_completion(YES);

  EXPECT_EQ(PasswordsAutofilledStatCount(), 0);
}

// Tests that invoking the password fill completion handler while
// `WebState::IsBeingDestroyed()` is true does not record the stat.
TEST_F(ManualFillInjectionHandlerTest,
       DoesNotRecordStatWhileWebStateIsBeingDestroyed) {
  ASSERT_EQ(PasswordsAutofilledStatCount(), 0);
  PasswordFillCompletionHandler captured_completion = TriggerPasswordFill();
  ASSERT_TRUE(captured_completion);

  web_state_->set_is_being_destroyed(true);
  captured_completion(YES);

  EXPECT_EQ(PasswordsAutofilledStatCount(), 0);
}

// Tests that `isActiveFormAPasswordForm` returns NO when the driver is
// unavailable due to WebState teardown or factory removal.
TEST_F(ManualFillInjectionHandlerTest,
       IsActiveFormAPasswordFormReturnsFalseWhenDriverUnavailable) {
  FakeWebFrame* frame = AddAndFocusMainFrame();
  ASSERT_NO_FATAL_FAILURE(RegisterParsedPasswordForm(frame));
  ASSERT_TRUE([handler_ isActiveFormAPasswordForm]);

  web_state_->set_is_being_destroyed(true);
  EXPECT_FALSE([handler_ isActiveFormAPasswordForm]);

  web_state_->set_is_being_destroyed(false);
  ASSERT_TRUE([handler_ isActiveFormAPasswordForm]);

  IOSPasswordManagerDriverFactory::RemoveFromWebState(web_state_);
  EXPECT_FALSE([handler_ isActiveFormAPasswordForm]);
}

// Tests that a card or address form fill is dropped after focus moves to
// another frame.
TEST_F(ManualFillInjectionHandlerTest,
       DropsFormFillAfterFocusMovesToAnotherFrame) {
  id client = OCMProtocolMock(@protocol(FormSuggestionClient));
  handler_ = [[ManualFillInjectionHandler alloc]
        initWithWebStateList:&web_state_list_
        securityAlertHandler:nil
      reauthenticationModule:nil
        formSuggestionClient:client
      autofillProviderGetter:base::BindRepeating(
                                 [](web::WebState*)
                                     -> id<FormSuggestionProvider> {
                                   return nil;
                                 })];
  AddAndFocusMainFrame();
  EXPECT_TRUE([handler_ isFocusInRecordedFrame]);

  FakeWebFrame* child =
      AddFrame(web::kChildFakeFrameId, /*is_main_frame=*/false,
               GURL(kCrossOriginFrameUrl));
  SimulateFocusOnFrame(child, /*obfuscated_field=*/false,
                       /*has_user_gesture=*/true);
  EXPECT_FALSE([handler_ isFocusInRecordedFrame]);

  OCMReject([client didSelectSuggestion:[OCMArg any]
                                atIndex:0
                             completion:[OCMArg any]])
      .ignoringNonObjectArgs();
  [handler_
      autofillFormWithSuggestion:
          [FormSuggestion
              suggestionWithValue:nil
               displayDescription:nil
                             icon:nil
                             type:autofill::SuggestionType::kCreditCardEntry
                          payload:autofill::Suggestion::Payload()
                   requiresReauth:NO]
                         atIndex:0];
  EXPECT_OCMOCK_VERIFY(client);
}

// Tests that `activeWebFrameOrigin` and `activeWebFrameID` reflect the
// user-focused frame and ignore focus events without a user gesture.
TEST_F(ManualFillInjectionHandlerTest, ActiveWebFrameOriginTracksUserFocus) {
  EXPECT_TRUE([handler_ activeWebFrameOrigin].opaque());
  EXPECT_TRUE([handler_ activeWebFrameID].empty());

  FakeWebFrame* main_frame = AddMainFrame();
  FakeWebFrame* child_frame =
      AddFrame(web::kChildFakeFrameId, /*is_main_frame=*/false,
               GURL(kCrossOriginFrameUrl));

  SimulateFocusOnFrame(main_frame, /*obfuscated_field=*/false,
                       /*has_user_gesture=*/true);
  EXPECT_EQ([handler_ activeWebFrameOrigin],
            Origin::Create(GURL(kMainFrameUrl)));
  EXPECT_EQ([handler_ activeWebFrameID], web::kMainFakeFrameId);

  // Programmatic focus without a user gesture must not alter the active frame.
  SimulateFocusOnFrame(child_frame, /*obfuscated_field=*/false,
                       /*has_user_gesture=*/false);
  EXPECT_EQ([handler_ activeWebFrameOrigin],
            Origin::Create(GURL(kMainFrameUrl)));
  EXPECT_EQ([handler_ activeWebFrameID], web::kMainFakeFrameId);

  // User-gesture focus in the cross-origin child updates the active frame.
  SimulateFocusOnFrame(child_frame, /*obfuscated_field=*/false,
                       /*has_user_gesture=*/true);
  EXPECT_EQ([handler_ activeWebFrameOrigin],
            Origin::Create(GURL(kCrossOriginFrameUrl)));
  EXPECT_EQ([handler_ activeWebFrameID], web::kChildFakeFrameId);

  // Removing the focused frame causes `activeWebFrameOrigin` to return an
  // opaque origin and `activeWebFrameID` to return an empty string.
  frames_manager_->RemoveWebFrame(web::kChildFakeFrameId);
  EXPECT_TRUE([handler_ activeWebFrameOrigin].opaque());
  EXPECT_TRUE([handler_ activeWebFrameID].empty());
}

// Tests that password injection succeeds after async reauthentication.
TEST_F(ManualFillInjectionHandlerTest, FillsPasswordAfterReauth) {
  FakeWebFrame* frame = AddAndFocusMainFrame(/*obfuscated_field=*/true);

  StartPasswordInjection(base::SysUTF16ToNSString(kTestPassword));
  ASSERT_NO_FATAL_FAILURE(CompletePendingReauth());

  EXPECT_TRUE(FrameReceivedJavaScriptCall(frame, u"fillActiveFormField",
                                          kTestPassword));
}

// Tests that password injection is dropped after async reauthentication if the
// target frame's security origin changed while authentication was pending.
TEST_F(ManualFillInjectionHandlerTest,
       DropsPasswordWhenOriginChangesDuringReauth) {
  AddAndFocusMainFrame(/*obfuscated_field=*/true);

  StartPasswordInjection(base::SysUTF16ToNSString(kTestPassword));
  FakeWebFrame* cross_origin_frame = ReplaceMainFrameWithCrossOriginFrame();
  ASSERT_NO_FATAL_FAILURE(CompletePendingReauth());

  EXPECT_TRUE(cross_origin_frame->GetJavaScriptCallHistory().empty());
}

// Tests that password form autofill succeeds after async reauthentication when
// the target frame retains its security origin.
TEST_F(ManualFillInjectionHandlerTest, AutofillsPasswordFormAfterReauth) {
  FakeWebFrame* frame = AddAndFocusMainFrame();
  ASSERT_NO_FATAL_FAILURE(RegisterParsedPasswordForm(frame));

  StartFormAutofill(CreatePasswordCredential());
  ASSERT_NO_FATAL_FAILURE(CompletePendingReauth());

  EXPECT_TRUE(
      FrameReceivedJavaScriptCall(frame, u"fillPasswordForm", kTestPassword));
}

// Tests that password form autofill is dropped after async reauthentication if
// the target frame's security origin changed while authentication was pending.
TEST_F(ManualFillInjectionHandlerTest,
       DropsPasswordFormFillWhenOriginChangesDuringReauth) {
  FakeWebFrame* frame = AddAndFocusMainFrame();
  ASSERT_NO_FATAL_FAILURE(RegisterParsedPasswordForm(frame));

  StartFormAutofill(CreatePasswordCredential());

  // Replace the frame under the same frame ID with a cross-origin frame that
  // also has an observed password form before reauthentication completes.
  FakeWebFrame* cross_origin_frame = ReplaceMainFrameWithCrossOriginFrame();
  ASSERT_NO_FATAL_FAILURE(RegisterParsedPasswordForm(cross_origin_frame));
  ASSERT_NO_FATAL_FAILURE(CompletePendingReauth());

  EXPECT_TRUE(cross_origin_frame->GetJavaScriptCallHistory().empty());
}

// Tests that passkey selection succeeds after async reauthentication when the
// target frame retains its security origin.
TEST_F(ManualFillInjectionHandlerTest, SelectsPasskeyAfterReauth) {
  FakeWebFrame* frame = AddAndFocusMainFrame();
  webauthn::IOSWebAuthnCredentialsDelegate* delegate =
      SetUpPasskeyDelegateForFrame(frame);
  ASSERT_TRUE(delegate);
  ASSERT_TRUE(delegate->GetPasskeys().has_value());

  StartFormAutofill(CreatePasskeyCredential());
  ASSERT_NO_FATAL_FAILURE(CompletePendingReauth());

  EXPECT_TRUE(delegate->HasPendingPasskeySelection());
}

// Tests that passkey selection is dropped after async reauthentication if the
// target frame's security origin changed while authentication was pending.
TEST_F(ManualFillInjectionHandlerTest,
       DropsPasskeySelectionWhenOriginChangesDuringReauth) {
  FakeWebFrame* frame = AddAndFocusMainFrame();
  webauthn::IOSWebAuthnCredentialsDelegate* delegate =
      SetUpPasskeyDelegateForFrame(frame);
  ASSERT_TRUE(delegate);
  ASSERT_TRUE(delegate->GetPasskeys().has_value());

  StartFormAutofill(CreatePasskeyCredential());

  // Replace the frame under the same frame ID with a cross-origin frame that
  // also has a pending passkey request before reauthentication completes.
  FakeWebFrame* cross_origin_frame = ReplaceMainFrameWithCrossOriginFrame();
  webauthn::IOSWebAuthnCredentialsDelegate* cross_origin_delegate =
      SetUpPasskeyDelegateForFrame(cross_origin_frame);
  ASSERT_TRUE(cross_origin_delegate);
  ASSERT_TRUE(cross_origin_delegate->GetPasskeys().has_value());
  ASSERT_NO_FATAL_FAILURE(CompletePendingReauth());

  EXPECT_FALSE(cross_origin_delegate->HasPendingPasskeySelection());
}

// Tests that `autofillFormWithCredential:shouldReauth:requiresSameFrame:` drops
// fills after focus moves to another frame when `requiresSameFrame` is YES, and
// fills the newly focused frame when `requiresSameFrame` is NO.
TEST_F(ManualFillInjectionHandlerTest,
       AutofillFormWithCredentialRespectsRequiresSameFrame) {
  AddAndFocusMainFrame();

  FakeWebFrame* child_frame =
      AddFrame(web::kChildFakeFrameId, /*is_main_frame=*/false,
               GURL(kCrossOriginFrameUrl));
  ASSERT_NO_FATAL_FAILURE(RegisterParsedPasswordForm(child_frame));
  SimulateFocusOnFrame(child_frame, /*obfuscated_field=*/false,
                       /*has_user_gesture=*/true);
  EXPECT_FALSE([handler_ isFocusInRecordedFrame]);

  // Pinned fills (`requiresSameFrame:YES`) must be dropped before reauth.
  StartFormAutofill(CreatePasswordCredential(), /*requires_same_frame=*/true);
  EXPECT_EQ(reauth_module_.pendingHandler, nil);
  EXPECT_TRUE(child_frame->GetJavaScriptCallHistory().empty());

  // Focus-following fills (`requiresSameFrame:NO`) proceed for the newly
  // focused frame.
  StartFormAutofill(CreatePasswordCredential(), /*requires_same_frame=*/false);
  ASSERT_NO_FATAL_FAILURE(CompletePendingReauth());
  EXPECT_TRUE(FrameReceivedJavaScriptCall(child_frame, u"fillPasswordForm",
                                          kTestPassword));
}

// Tests that injection bails out before prompting for reauthentication if the
// focused frame changes origin or is removed between focus and tap.
TEST_F(ManualFillInjectionHandlerTest,
       DropsInjectionBeforeReauthWhenFrameChangesOriginOrIsRemoved) {
  AddAndFocusMainFrame(/*obfuscated_field=*/true);

  // Replace the focused frame with a cross-origin frame under the same ID
  // without a new user-gesture focus event.
  FakeWebFrame* cross_origin_frame = ReplaceMainFrameWithCrossOriginFrame();
  EXPECT_TRUE([handler_ activeWebFrameOrigin].opaque());
  EXPECT_TRUE([handler_ activeWebFrameID].empty());

  StartPasswordInjection(base::SysUTF16ToNSString(kTestPassword));
  EXPECT_EQ(reauth_module_.pendingHandler, nil);
  EXPECT_TRUE(cross_origin_frame->GetJavaScriptCallHistory().empty());

  StartFormAutofill(CreatePasswordCredential());
  EXPECT_EQ(reauth_module_.pendingHandler, nil);
  EXPECT_TRUE(cross_origin_frame->GetJavaScriptCallHistory().empty());

  // Re-focus a valid frame and then remove it before tap.
  frames_manager_->RemoveWebFrame(web::kMainFakeFrameId);
  if (passkey_frames_manager_) {
    passkey_frames_manager_->RemoveWebFrame(web::kMainFakeFrameId);
  }
  AddAndFocusMainFrame(/*obfuscated_field=*/true);
  frames_manager_->RemoveWebFrame(web::kMainFakeFrameId);
  StartPasswordInjection(base::SysUTF16ToNSString(kTestPassword));
  EXPECT_EQ(reauth_module_.pendingHandler, nil);

  StartFormAutofill(CreatePasswordCredential());
  EXPECT_EQ(reauth_module_.pendingHandler, nil);
}

// Tests that password injection is dropped after async reauthentication if the
// active tab changes while authentication is pending, even when the new tab
// reuses the same frame ID and security origin.
TEST_F(ManualFillInjectionHandlerTest,
       DropsPasswordWhenActiveTabChangesDuringReauth) {
  AddAndFocusMainFrame(/*obfuscated_field=*/true);
  StartPasswordInjection(base::SysUTF16ToNSString(kTestPassword));

  auto other_web_state = std::make_unique<web::FakeWebState>();
  other_web_state->SetBrowserState(profile_.get());
  other_web_state->SetCurrentURL(GURL(kMainFrameUrl));
  auto other_frames_manager = std::make_unique<web::FakeWebFramesManager>();
  auto other_main_frame = FakeWebFrame::Create(
      web::kMainFakeFrameId, /*is_main_frame=*/true, GURL(kMainFrameUrl));
  other_main_frame->set_browser_state(profile_.get());
  FakeWebFrame* other_main_frame_ptr = other_main_frame.get();
  other_frames_manager->AddWebFrame(std::move(other_main_frame));
  other_web_state->SetWebFramesManager(
      ContentWorldForAutofillJavascriptFeatures(),
      std::move(other_frames_manager));
  web_state_list_.InsertWebState(
      std::move(other_web_state),
      WebStateList::InsertionParams::Automatic().Activate());

  ASSERT_NO_FATAL_FAILURE(CompletePendingReauth());
  EXPECT_TRUE(other_main_frame_ptr->GetJavaScriptCallHistory().empty());
}

// Tests that password injection is dropped after async reauthentication if the
// active `WebState` is being destroyed when authentication completes.
TEST_F(ManualFillInjectionHandlerTest,
       DropsPasswordWhenWebStateIsBeingDestroyedDuringReauth) {
  ASSERT_EQ(PasswordsAutofilledStatCount(), 0);
  FakeWebFrame* frame = AddAndFocusMainFrame(/*obfuscated_field=*/true);
  StartPasswordInjection(base::SysUTF16ToNSString(kTestPassword));

  web_state_->set_is_being_destroyed(true);
  ASSERT_NO_FATAL_FAILURE(CompletePendingReauth());

  EXPECT_TRUE(frame->GetJavaScriptCallHistory().empty());
  EXPECT_EQ(PasswordsAutofilledStatCount(), 0);
}
