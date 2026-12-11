// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/manual_fill/model/manual_fill_injection_handler.h"

#import <memory>
#import <optional>
#import <utility>

#import "base/functional/callback_helpers.h"
#import "base/memory/raw_ptr.h"
#import "components/autofill/core/common/form_data.h"
#import "components/autofill/core/common/form_field_data.h"
#import "components/autofill/core/common/unique_ids.h"
#import "components/autofill/ios/browser/form_suggestion.h"
#import "components/autofill/ios/common/javascript_feature_util.h"
#import "components/autofill/ios/form_util/form_activity_params.h"
#import "components/autofill/ios/form_util/test_form_activity_tab_helper.h"
#import "components/password_manager/core/browser/password_manager.h"
#import "components/password_manager/ios/account_select_fill_data.h"
#import "components/password_manager/ios/ios_password_manager_driver_factory.h"
#import "components/password_manager/ios/shared_password_controller.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/autofill/manual_fill/model/manual_fill_credential.h"
#import "ios/chrome/browser/autofill/model/form_suggestion_client.h"
#import "ios/chrome/browser/level_up/model/level_up_service.h"
#import "ios/chrome/browser/level_up/model/level_up_service_factory.h"
#import "ios/chrome/browser/passwords/model/password_tab_helper.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/test/fake_web_state_list_delegate.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/security_alert_commands.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/web_state.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/page_transition_types.h"
#import "url/gurl.h"
#import "url/origin.h"

using PasswordFillCompletionHandler = void (^)(BOOL success);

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

namespace {

constexpr char kTestUrl[] = "https://localhost/";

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

class ManualFillInjectionHandlerTest : public PlatformTest {
 public:
  ManualFillInjectionHandlerTest()
      : web_state_list_(&web_state_list_delegate_) {
    profile_ = TestProfileIOS::Builder().Build();
  }

  void SetUp() override {
    PlatformTest::SetUp();

    profile_->GetPrefs()->SetBoolean(prefs::kLevelUpOptIn, true);

    const GURL test_url(kTestUrl);
    std::unique_ptr<DestroyingFakeWebState> web_state =
        std::make_unique<DestroyingFakeWebState>();
    web_state_ = web_state.get();
    web_state->SetBrowserState(profile_.get());
    web_state->SetCurrentURL(test_url);

    std::unique_ptr<web::FakeNavigationManager> navigation_manager =
        std::make_unique<web::FakeNavigationManager>();
    navigation_manager->SetBrowserState(profile_.get());
    navigation_manager->AddItem(test_url, ui::PAGE_TRANSITION_TYPED);
    navigation_manager->SetLastCommittedItem(
        navigation_manager->GetItemAtIndex(0));
    web_state->SetNavigationManager(std::move(navigation_manager));

    std::unique_ptr<web::FakeWebFramesManager> frames_manager =
        std::make_unique<web::FakeWebFramesManager>();
    std::unique_ptr<web::FakeWebFrame> main_frame =
        web::FakeWebFrame::CreateMainWebFrame(url::Origin::Create(test_url));
    main_frame_ = main_frame.get();
    frames_manager->AddWebFrame(std::move(main_frame));
    web_state->SetWebFramesManager(ContentWorldForAutofillJavascriptFeatures(),
                                   std::move(frames_manager));

    PasswordTabHelper::CreateForWebState(web_state.get());

    web_state_list_.InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::AtIndex(0).Activate());

    test_form_activity_tab_helper_.emplace(web_state_list_.GetActiveWebState());

    mock_security_alert_handler_ =
        OCMProtocolMock(@protocol(SecurityAlertCommands));
    injection_handler_ = [[ManualFillInjectionHandler alloc]
          initWithWebStateList:&web_state_list_
          securityAlertHandler:mock_security_alert_handler_
        reauthenticationModule:nil
          formSuggestionClient:nil
        autofillProviderGetter:base::NullCallback()];
  }

  void TearDown() override {
    test_form_activity_tab_helper_.reset();
    main_frame_ = nullptr;
    web_state_ = nullptr;
    injection_handler_ = nil;
    mock_security_alert_handler_ = nil;
    PlatformTest::TearDown();
  }

 protected:
  // Registers a parsed login form and simulates user focus on its username
  // field. Returns false if setup prerequisites are unavailable.
  bool PrepareFocusedLoginForm() {
    const GURL test_url(kTestUrl);
    web::WebState* web_state = web_state_list_.GetActiveWebState();
    PasswordTabHelper* password_tab_helper =
        PasswordTabHelper::FromWebState(web_state);
    if (!web_state || !password_tab_helper) {
      return false;
    }

    constexpr autofill::FormRendererId kFormRendererId(1);
    constexpr autofill::FieldRendererId kUsernameFieldRendererId(2);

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
    password_field.set_renderer_id(autofill::FieldRendererId(3));

    form_data.set_fields({username_field, password_field});

    password_manager::PasswordManagerDriver* driver =
        IOSPasswordManagerDriverFactory::FromWebStateAndWebFrame(web_state,
                                                                 main_frame_);
    if (!driver) {
      return false;
    }
    password_tab_helper->GetPasswordManager()->OnPasswordFormsParsed(
        driver, {form_data});

    autofill::FormActivityParams focus_params;
    focus_params.form_name = "login_form";
    focus_params.form_renderer_id = kFormRendererId;
    focus_params.field_identifier = "username";
    focus_params.field_renderer_id = kUsernameFieldRendererId;
    focus_params.field_type = autofill::FormActivityParams::FieldType::kText;
    focus_params.type = autofill::FormActivityParams::ActivityType::kFocus;
    focus_params.frame_id = main_frame_->GetFrameId();
    focus_params.has_user_gesture = true;
    test_form_activity_tab_helper_->FormActivityRegistered(main_frame_,
                                                           focus_params);
    // The user opens manual fill.
    [injection_handler_ recordFocusedFrame];
    return true;
  }

  // Registers a parsed login form, simulates focus on its username field,
  // triggers manual password credential filling, and returns the captured
  // asynchronous completion handler.
  PasswordFillCompletionHandler TriggerPasswordFill() {
    if (!PrepareFocusedLoginForm()) {
      return nil;
    }
    const GURL test_url(kTestUrl);
    PasswordTabHelper* password_tab_helper =
        PasswordTabHelper::FromWebState(web_state_list_.GetActiveWebState());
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

    ManualFillCredential* credential =
        [[ManualFillCredential alloc] initWithUsername:@"test_user"
                                              password:@"test_password"
                                           displayName:@"Test User"
                                              siteName:@"localhost"
                                                  host:@"localhost"
                                                   URL:test_url
                                    isBackupCredential:NO];
    [injection_handler_ autofillFormWithCredential:credential shouldReauth:NO];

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

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  FakeWebStateListDelegate web_state_list_delegate_;
  WebStateList web_state_list_;
  raw_ptr<DestroyingFakeWebState> web_state_ = nullptr;
  raw_ptr<web::FakeWebFrame> main_frame_ = nullptr;
  std::optional<autofill::TestFormActivityTabHelper>
      test_form_activity_tab_helper_;
  id<SecurityAlertCommands> mock_security_alert_handler_ = nil;
  ManualFillInjectionHandler* injection_handler_ = nil;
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
  test_form_activity_tab_helper_.reset();
  main_frame_ = nullptr;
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
  ASSERT_TRUE(PrepareFocusedLoginForm());
  ASSERT_TRUE([injection_handler_ isActiveFormAPasswordForm]);

  web_state_->set_is_being_destroyed(true);
  EXPECT_FALSE([injection_handler_ isActiveFormAPasswordForm]);

  web_state_->set_is_being_destroyed(false);
  ASSERT_TRUE([injection_handler_ isActiveFormAPasswordForm]);

  IOSPasswordManagerDriverFactory::RemoveFromWebState(web_state_);
  EXPECT_FALSE([injection_handler_ isActiveFormAPasswordForm]);
}

// Tests that a card or address form fill is dropped after focus moves to
// another frame.
TEST_F(ManualFillInjectionHandlerTest,
       DropsFormFillAfterFocusMovesToAnotherFrame) {
  id client = OCMProtocolMock(@protocol(FormSuggestionClient));
  injection_handler_ = [[ManualFillInjectionHandler alloc]
        initWithWebStateList:&web_state_list_
        securityAlertHandler:mock_security_alert_handler_
      reauthenticationModule:nil
        formSuggestionClient:client
      autofillProviderGetter:base::BindRepeating(
                                 [](web::WebState*)
                                     -> id<FormSuggestionProvider> {
                                   return nil;
                                 })];
  ASSERT_TRUE(PrepareFocusedLoginForm());
  EXPECT_TRUE([injection_handler_ isFocusInRecordedFrame]);

  auto child = web::FakeWebFrame::CreateChildWebFrame(
      url::Origin::Create(GURL("https://other.test")));
  autofill::FormActivityParams focus_params;
  focus_params.type = autofill::FormActivityParams::ActivityType::kFocus;
  focus_params.frame_id = child->GetFrameId();
  focus_params.has_user_gesture = true;
  test_form_activity_tab_helper_->FormActivityRegistered(child.get(),
                                                         focus_params);
  EXPECT_FALSE([injection_handler_ isFocusInRecordedFrame]);

  OCMReject([client didSelectSuggestion:[OCMArg any]
                                atIndex:0
                             completion:[OCMArg any]])
      .ignoringNonObjectArgs();
  [injection_handler_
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

}  // namespace
