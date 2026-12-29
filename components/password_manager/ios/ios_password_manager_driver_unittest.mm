// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "components/password_manager/ios/ios_password_manager_driver.h"

#import <string_view>

#import "base/functional/callback_helpers.h"
#import "base/i18n/rtl.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/scoped_refptr.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "base/test/test_future.h"
#import "components/autofill/ios/browser/autofill_java_script_feature.h"
#import "components/autofill/ios/browser/test_autofill_client_ios.h"
#import "components/autofill/ios/common/features.h"
#import "components/password_manager/core/browser/password_autofill_manager.h"
#import "components/password_manager/core/browser/password_manager.h"
#import "components/password_manager/core/browser/password_manager_client.h"
#import "components/password_manager/core/browser/password_store/mock_password_store_interface.h"
#import "components/password_manager/core/browser/stub_password_manager_client.h"
#import "components/password_manager/ios/ios_password_manager_driver_factory.h"
#import "components/password_manager/ios/shared_password_controller.h"
#import "components/test/ios/test_utils.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/gfx/geometry/rect_f.h"
#import "url/gurl.h"
#import "url/origin.h"

using ::autofill::AutofillJavaScriptFeature;
using ::base::SysNSStringToUTF8;
using ::password_manager::PasswordManager;
using ::testing::_;
using ::testing::Return;

namespace {

// URLs used by frames across multiple tests.
constexpr std::string_view kMainFrameUrl = "https://example.com/login";
constexpr std::string_view kMainFrameOriginUrl = "https://example.com/";
constexpr std::string_view kSubframeUrl = "https://subframe.example.com/iframe";
constexpr std::string_view kSubframeOriginUrl = "https://subframe.example.com/";

class MockPasswordManagerClient
    : public password_manager::StubPasswordManagerClient {
 public:
  MOCK_METHOD(bool,
              IsSavingAndFillingEnabled,
              (const url::Origin&),
              (const, override));
  MOCK_METHOD(password_manager::PasswordStoreInterface*,
              GetProfilePasswordStore,
              (),
              (const, override));
};

class NullUndoControllerPasswordManagerClient
    : public MockPasswordManagerClient {
 public:
  password_manager::UndoPasswordChangeController*
  GetUndoPasswordChangeController() override {
    return nullptr;
  }
};

}  // namespace

class IOSPasswordManagerDriverTest : public PlatformTest {
 public:
  IOSPasswordManagerDriverTest() : PlatformTest() {
    auto web_frames_manager = std::make_unique<web::FakeWebFramesManager>();
    web_frames_manager_ = web_frames_manager.get();
    web::ContentWorld content_world =
        AutofillJavaScriptFeature::GetInstance()->GetSupportedContentWorld();
    web_state_.SetWebFramesManager(content_world,
                                   std::move(web_frames_manager));

    auto main_frame = web::FakeWebFrame::Create(
        "main-frame",
        /*is_main_frame=*/true, url::Origin::Create(GURL(kMainFrameOriginUrl)));
    main_frame->set_url(GURL(kMainFrameUrl));
    auto sub_frame = web::FakeWebFrame::Create(
        "frame",
        /*is_main_frame=*/false, url::Origin::Create(GURL(kSubframeOriginUrl)));
    sub_frame->set_url(GURL(kSubframeUrl));
    web_state_.SetCurrentURL(GURL(kMainFrameUrl));
    web::WebFrame* main_frame_ptr = main_frame.get();
    web::WebFrame* sub_frame_ptr = sub_frame.get();
    web_frames_manager_->AddWebFrame(std::move(main_frame));
    web_frames_manager_->AddWebFrame(std::move(sub_frame));

    password_controller_ = OCMStrictClassMock([SharedPasswordController class]);

    EXPECT_CALL(password_manager_client_, GetProfilePasswordStore)
        .WillRepeatedly(testing::Return(nullptr));
    password_manager_ =
        std::make_unique<PasswordManager>(&password_manager_client_);

    IOSPasswordManagerDriverFactory::CreateForWebState(
        &web_state_, password_controller_, password_manager_.get());

    main_frame_driver_ =
        IOSPasswordManagerDriverFactory::FromWebStateAndWebFrame(
            &web_state_, main_frame_ptr);
    subframe_driver_ = IOSPasswordManagerDriverFactory::FromWebStateAndWebFrame(
        &web_state_, sub_frame_ptr);
  }

 protected:
  base::test::TaskEnvironment task_environment_;
  raw_ptr<web::FakeWebFramesManager, DanglingUntriaged> web_frames_manager_;
  web::FakeWebState web_state_;
  raw_ptr<IOSPasswordManagerDriver> main_frame_driver_;
  raw_ptr<IOSPasswordManagerDriver> subframe_driver_;
  id password_controller_;
  testing::StrictMock<MockPasswordManagerClient> password_manager_client_;
  std::unique_ptr<PasswordManager> password_manager_;
};

// Tests that the drivers have the correct ids.
TEST_F(IOSPasswordManagerDriverTest, GetId) {
  ASSERT_EQ(main_frame_driver_->GetId(), password_manager::DriverId(1));
  ASSERT_EQ(subframe_driver_->GetId(), password_manager::DriverId(2));
}

// Tests the IsInPrimaryMainFrame method.
TEST_F(IOSPasswordManagerDriverTest, IsInPrimaryMainFrame) {
  ASSERT_TRUE(main_frame_driver_->IsInPrimaryMainFrame());
  ASSERT_FALSE(subframe_driver_->IsInPrimaryMainFrame());
}

// Tests the GetLastCommittedURL and GetLastCommittedOrigin methods.
TEST_F(IOSPasswordManagerDriverTest, GetLastCommittedURLAndOrigin) {
  EXPECT_EQ(main_frame_driver_->GetLastCommittedURL(), GURL(kMainFrameUrl));
  EXPECT_EQ(main_frame_driver_->GetLastCommittedOrigin(),
            url::Origin::Create(GURL(kMainFrameOriginUrl)));
  EXPECT_EQ(subframe_driver_->GetLastCommittedURL(), GURL(kSubframeUrl));
  EXPECT_EQ(subframe_driver_->GetLastCommittedOrigin(),
            url::Origin::Create(GURL(kSubframeOriginUrl)));
}

// Tests that GetLastCommittedURL falls back to the origin URL when the frame
// URL is empty and the origin is not opaque.
TEST_F(IOSPasswordManagerDriverTest, GetLastCommittedURLFallbackToOrigin) {
  static constexpr std::string_view kFallbackOriginUrl =
      "https://fallback.example.com/";
  auto empty_url_frame = web::FakeWebFrame::Create(
      "empty-url-frame",
      /*is_main_frame=*/false, url::Origin::Create(GURL(kFallbackOriginUrl)));
  empty_url_frame->set_url(GURL());
  web::WebFrame* frame_ptr = empty_url_frame.get();
  web_frames_manager_->AddWebFrame(std::move(empty_url_frame));

  auto* driver = IOSPasswordManagerDriverFactory::FromWebStateAndWebFrame(
      &web_state_, frame_ptr);
  ASSERT_TRUE(driver);
  EXPECT_EQ(driver->GetLastCommittedURL(), GURL(kFallbackOriginUrl));
}

// Tests that GetLastCommittedURL does not fall back to the origin when the
// frame URL is empty and the origin is opaque.
TEST_F(IOSPasswordManagerDriverTest, GetLastCommittedURLOpaqueOrigin) {
  auto opaque_frame =
      web::FakeWebFrame::Create("opaque-frame",
                                /*is_main_frame=*/false, url::Origin());
  opaque_frame->set_url(GURL());
  web::WebFrame* frame_ptr = opaque_frame.get();
  web_frames_manager_->AddWebFrame(std::move(opaque_frame));

  auto* driver = IOSPasswordManagerDriverFactory::FromWebStateAndWebFrame(
      &web_state_, frame_ptr);
  ASSERT_TRUE(driver);
  EXPECT_EQ(driver->GetLastCommittedURL(), GURL::EmptyGURL());
}

// Tests that GetLastCommittedURL falls back to the cached URL for the main
// frame when WebState's last committed URL is empty.
TEST_F(IOSPasswordManagerDriverTest, GetLastCommittedURLMainFrameFallback) {
  // Set empty URL to the webstate to force fallback to the frame URL.
  web_state_.SetCurrentURL(GURL());
  EXPECT_EQ(main_frame_driver_->GetLastCommittedURL(), GURL(kMainFrameUrl));
}

// Tests that GetLastCommittedURL returns the cached URL when WebState is
// destroyed while the driver outlives it.
TEST_F(IOSPasswordManagerDriverTest, GetLastCommittedURLWhenWebStateDestroyed) {
  static constexpr std::string_view kWebStateUrl =
      "https://example.com/current";
  auto web_state = std::make_unique<web::FakeWebState>();
  auto web_frames_manager = std::make_unique<web::FakeWebFramesManager>();
  auto web_frame = web::FakeWebFrame::Create(
      "main-frame",
      /*is_main_frame=*/true, url::Origin::Create(GURL(kMainFrameOriginUrl)));
  web_frame->set_url(GURL(kMainFrameUrl));
  web::WebFrame* frame_ptr = web_frame.get();
  web_frames_manager->AddWebFrame(std::move(web_frame));
  web::ContentWorld content_world =
      AutofillJavaScriptFeature::GetInstance()->GetSupportedContentWorld();
  web_state->SetWebFramesManager(content_world, std::move(web_frames_manager));
  web_state->SetCurrentURL(GURL(kWebStateUrl));

  IOSPasswordManagerDriverFactory::CreateForWebState(
      web_state.get(), password_controller_, password_manager_.get());

  scoped_refptr<IOSPasswordManagerDriver> retainable_driver =
      IOSPasswordManagerDriverFactory::GetRetainableDriver(web_state.get(),
                                                           frame_ptr);

  // Returns the WebState URL while it is alive.
  ASSERT_TRUE(retainable_driver);
  EXPECT_EQ(retainable_driver->GetLastCommittedURL(), GURL(kWebStateUrl));

  // Destroy the WebState.
  base::WeakPtr<web::WebState> weak_web_state = web_state->GetWeakPtr();
  ASSERT_TRUE(weak_web_state);
  web_state.reset();
  ASSERT_FALSE(weak_web_state);

  // Verify that the driver returns the WebFrame URL after the WebState is
  // destroyed.
  ASSERT_TRUE(retainable_driver);
  EXPECT_EQ(retainable_driver->GetLastCommittedURL(), GURL(kMainFrameUrl));
}

// Tests the PropagateFillDataOnParsingCompletion method.
TEST_F(IOSPasswordManagerDriverTest, PropagateFillDataOnParsingCompletion) {
  autofill::PasswordFormFillData form_data;

  OCMExpect(
      [[password_controller_ ignoringNonObjectArgs]
          processPasswordFormFillData:form_data
                           forFrameId:""
                          isMainFrame:main_frame_driver_->IsInPrimaryMainFrame()
                    forSecurityOrigin:main_frame_driver_->security_origin()])
      .andCompareObjectAtIndex(main_frame_driver_->web_frame_id(), 1);
  main_frame_driver_->PropagateFillDataOnParsingCompletion(form_data);

  EXPECT_OCMOCK_VERIFY(password_controller_);
}

// Tests the InformNoSavedCredentials method.
TEST_F(IOSPasswordManagerDriverTest, InformNoSavedCredentials) {
  const std::string main_frame_id = SysNSStringToUTF8(@"main-frame");
  OCMExpect([[password_controller_ ignoringNonObjectArgs]
                onNoSavedCredentialsWithFrameId:""])
      .andCompareObjectAtIndex(main_frame_id, 0);
  main_frame_driver_->InformNoSavedCredentials(
      /*should_show_popup_without_passwords=*/false);

  EXPECT_OCMOCK_VERIFY(password_controller_);
}

// Tests the driver when forms eligible for password generation are found.
// Verifies that the proactive generation can only be used once that it is known
// that there are no passwords for the site.
TEST_F(IOSPasswordManagerDriverTest, FormEligibleForGenerationFound) {
  // Set objects needed to handle 3 forms eligible for password generation.

  // Set store for the client that is able to save passwords.
  auto store =
      base::MakeRefCounted<password_manager::MockPasswordStoreInterface>();
  EXPECT_CALL(password_manager_client_, GetProfilePasswordStore)
      .WillRepeatedly(testing::Return(store.get()));
  EXPECT_CALL(*store, GetError)
      .Times(3)
      .WillRepeatedly(Return(password_manager::ActionableError::kNoError));

  // Enable password saving and generation in the client.
  EXPECT_CALL(password_manager_client_, IsSavingAndFillingEnabled)
      .Times(3)
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*password_manager_client_.GetPasswordFeatureManager(),
              IsGenerationEnabled())
      .Times(3)
      .WillRepeatedly(Return(true));

  // Set other expected calls on the controller when an eligible form for
  // generation is found.
  autofill::PasswordFormGenerationData form;
  for (int i = 0; i < 3; ++i) {
    OCMExpect([[password_controller_ ignoringNonObjectArgs]
                  formEligibleForGenerationFound:form
                                      forFrameId:""])
        .andCompareObjectAtIndex(main_frame_driver_->web_frame_id(), 1);
  }

  // Inform the driver that 2 forms eligible for generation were found. The
  // driver doesn't know yet at this point whether proactive generation can also
  // be used.
  main_frame_driver_->FormEligibleForGenerationFound(form);
  main_frame_driver_->FormEligibleForGenerationFound(form);

  // Inform that there are no saved credentials for the site so proactive
  // generation is set up on the forms eligible for generation.
  // Verify that the listeners for proactive generation are attached for the
  // 2 forms.
  OCMExpect([[password_controller_ ignoringNonObjectArgs]
      attachListenersForPasswordGenerationFields:form
                                      forFrameId:""]);
  OCMExpect([[password_controller_ ignoringNonObjectArgs]
      attachListenersForPasswordGenerationFields:form
                                      forFrameId:""]);
  OCMExpect([[password_controller_ ignoringNonObjectArgs]
      onNoSavedCredentialsWithFrameId:""]);
  main_frame_driver_->InformNoSavedCredentials(
      /*should_show_popup_without_passwords=*/false);

  // Inform the driver again that an eligible form for generation was found.
  // Verify that the listeners for proactive generation are immediately attached
  // since it is already known that there are no saved credentials for the site.
  OCMExpect([[password_controller_ ignoringNonObjectArgs]
      attachListenersForPasswordGenerationFields:form
                                      forFrameId:""]);
  main_frame_driver_->FormEligibleForGenerationFound(form);

  EXPECT_OCMOCK_VERIFY(password_controller_);
}

// Tests that the queue of pending forms for proactive generation
// doesn't grow more than its max capacity.
TEST_F(IOSPasswordManagerDriverTest,
       FormEligibleForGenerationFound_MaxProactiveQueueCapacity) {
  // Set objects needed to handle 3 forms eligible for password generation.

  // Set store for the client that is able to save passwords.
  auto store =
      base::MakeRefCounted<password_manager::MockPasswordStoreInterface>();
  EXPECT_CALL(password_manager_client_, GetProfilePasswordStore)
      .WillRepeatedly(testing::Return(store.get()));
  EXPECT_CALL(*store, GetError)
      .Times(21)
      .WillRepeatedly(Return(password_manager::ActionableError::kNoError));

  // Enable password saving and generation in the client.
  EXPECT_CALL(password_manager_client_, IsSavingAndFillingEnabled)
      .Times(21)
      .WillRepeatedly(Return(true));
  EXPECT_CALL(*password_manager_client_.GetPasswordFeatureManager(),
              IsGenerationEnabled())
      .Times(21)
      .WillRepeatedly(Return(true));

  // Set other expected calls on the controller when an eligible form for
  // generation is found.
  autofill::PasswordFormGenerationData form;
  for (int i = 0; i < 21; ++i) {
    OCMExpect([[password_controller_ ignoringNonObjectArgs]
                  formEligibleForGenerationFound:form
                                      forFrameId:""])
        .andCompareObjectAtIndex(main_frame_driver_->web_frame_id(), 1);
  }

  // Inform the driver that 20 forms eligible for generation were found. The
  // driver doesn't know yet at this point whether proactive generation can also
  // be used.
  for (int i = 0; i < 20; ++i) {
    main_frame_driver_->FormEligibleForGenerationFound(form);
  }

  // Inform that there are no saved credentials for the site so proactive
  // generation is set up on the forms eligible for generation.
  // Verify that the listeners for proactive generation are only attached for
  // the first 10 forms which corresponds to the max capacity of the queue.
  for (int i = 0; i < 10; ++i) {
    OCMExpect([[password_controller_ ignoringNonObjectArgs]
        attachListenersForPasswordGenerationFields:form
                                        forFrameId:""]);
  }
  OCMExpect([[password_controller_ ignoringNonObjectArgs]
      onNoSavedCredentialsWithFrameId:""]);
  main_frame_driver_->InformNoSavedCredentials(
      /*should_show_popup_without_passwords=*/false);

  // Inform the driver again that an eligible form for generation was found.
  // Since the queue is now cleared, verify that the listeners for proactive
  // generation are immediately attached since it is already known that there
  // are no saved credentials for the site.
  OCMExpect([[password_controller_ ignoringNonObjectArgs]
      attachListenersForPasswordGenerationFields:form
                                      forFrameId:""]);

  main_frame_driver_->FormEligibleForGenerationFound(form);

  EXPECT_OCMOCK_VERIFY(password_controller_);
}

// Tests that FillField on the driver correctly forwards to the bridge.
TEST_F(IOSPasswordManagerDriverTest, FillField) {
  autofill::FieldRendererId field_id(42);
  std::u16string value = u"test_password";
  std::string frame_id = main_frame_driver_->web_frame_id();

  OCMExpect([password_controller_ fillField:field_id
                                  withValue:value
                                 forFrameId:frame_id
                          completionHandler:[OCMArg any]])
      .ignoringNonObjectArgs()
      .andDo(^(NSInvocation* invocation) {
        std::remove_reference_t<decltype(field_id)> param;
        [invocation getArgument:&param atIndex:2];
        EXPECT_EQ(param, field_id);
      })
      .andCompareObjectAtIndex(value, 1)
      .andCompareObjectAtIndex(frame_id, 2);

  main_frame_driver_->FillField(
      field_id, value, autofill::FieldPropertiesFlags::kNoFlags,
      autofill::IsSensitiveValue(true), base::DoNothing());

  EXPECT_OCMOCK_VERIFY(password_controller_);
}

// Tests that CheckViewAreaVisible on the driver correctly forwards to the
// bridge.
TEST_F(IOSPasswordManagerDriverTest, CheckViewAreaVisible) {
  autofill::FieldRendererId field_id(42);
  std::string frame_id = main_frame_driver_->web_frame_id();

  OCMExpect([password_controller_ scrollAndCheckViewAreaVisible:field_id
                                                     forFrameId:frame_id
                                              completionHandler:[OCMArg any]])
      .ignoringNonObjectArgs()
      .andDo(^(NSInvocation* invocation) {
        std::remove_reference_t<decltype(field_id)> param;
        [invocation getArgument:&param atIndex:2];
        EXPECT_EQ(param, field_id);
      })
      .andCompareObjectAtIndex(frame_id, 1);

  main_frame_driver_->CheckViewAreaVisible(field_id, base::DoNothing());

  EXPECT_OCMOCK_VERIFY(password_controller_);
}

// Tests that `GetPasswordAutofillManager` and `GetPasswordManagerDelegate`
// return `nullptr` when `AutofillClientIOS` is missing or when Stage 2
// (`kAutofillSuggestionPipelineIOS` `stage="2"`) is disabled (including in
// Stage 1 BAM-only), return the driver's `PasswordAutofillManager` instance
// when Stage 2 is enabled with a client, and return `nullptr` after `Detach()`.
TEST_F(IOSPasswordManagerDriverTest, GetPasswordAutofillManagerAndDelegate) {
  // Without an `AutofillClientIOS` attached to `web_state_`,
  // `PasswordAutofillManager` is not constructed even in Stage 2.
  {
    base::test::ScopedFeatureList stage2_feature_list;
    stage2_feature_list.InitAndEnableFeatureWithParameters(
        kAutofillSuggestionPipelineIOS,
        {{kAutofillSuggestionPipelineStageParamName, "2"}});
    auto clientless_frame = web::FakeWebFrame::Create(
        "clientless-frame",
        /*is_main_frame=*/false,
        url::Origin::Create(GURL(kMainFrameOriginUrl)));
    web::WebFrame* clientless_frame_ptr = clientless_frame.get();
    web_frames_manager_->AddWebFrame(std::move(clientless_frame));
    IOSPasswordManagerDriver* clientless_driver =
        IOSPasswordManagerDriverFactory::FromWebStateAndWebFrame(
            &web_state_, clientless_frame_ptr);
    ASSERT_TRUE(clientless_driver);
    EXPECT_EQ(clientless_driver->GetPasswordAutofillManager(), nullptr);
    EXPECT_EQ(clientless_driver->GetPasswordManagerDelegate(), nullptr);
  }

  autofill::TestAutofillClientIOS autofill_client(&web_state_, /*bridge=*/nil);

  // With the feature disabled, `PasswordAutofillManager` is not constructed
  // even when `AutofillClientIOS` is attached.
  {
    auto disabled_frame = web::FakeWebFrame::Create(
        "disabled-frame",
        /*is_main_frame=*/false,
        url::Origin::Create(GURL(kMainFrameOriginUrl)));
    web::WebFrame* disabled_frame_ptr = disabled_frame.get();
    web_frames_manager_->AddWebFrame(std::move(disabled_frame));
    IOSPasswordManagerDriver* disabled_driver =
        IOSPasswordManagerDriverFactory::FromWebStateAndWebFrame(
            &web_state_, disabled_frame_ptr);
    ASSERT_TRUE(disabled_driver);
    EXPECT_EQ(disabled_driver->GetPasswordAutofillManager(), nullptr);
    EXPECT_EQ(disabled_driver->GetPasswordManagerDelegate(), nullptr);
  }

  // With Stage 1 (BAM-only) enabled, `PasswordAutofillManager` is still not
  // constructed.
  {
    base::test::ScopedFeatureList stage1_feature_list;
    stage1_feature_list.InitAndEnableFeatureWithParameters(
        kAutofillSuggestionPipelineIOS,
        {{kAutofillSuggestionPipelineStageParamName, "1"}});
    auto stage1_frame = web::FakeWebFrame::Create(
        "stage1-frame",
        /*is_main_frame=*/false,
        url::Origin::Create(GURL(kMainFrameOriginUrl)));
    web::WebFrame* stage1_frame_ptr = stage1_frame.get();
    web_frames_manager_->AddWebFrame(std::move(stage1_frame));
    IOSPasswordManagerDriver* stage1_driver =
        IOSPasswordManagerDriverFactory::FromWebStateAndWebFrame(
            &web_state_, stage1_frame_ptr);
    ASSERT_TRUE(stage1_driver);
    EXPECT_EQ(stage1_driver->GetPasswordAutofillManager(), nullptr);
    EXPECT_EQ(stage1_driver->GetPasswordManagerDelegate(), nullptr);
  }

  base::test::ScopedFeatureList stage2_feature_list;
  stage2_feature_list.InitAndEnableFeatureWithParameters(
      kAutofillSuggestionPipelineIOS,
      {{kAutofillSuggestionPipelineStageParamName, "2"}});

  auto enabled_frame = web::FakeWebFrame::Create(
      "enabled-frame",
      /*is_main_frame=*/false, url::Origin::Create(GURL(kMainFrameOriginUrl)));
  web::WebFrame* frame_ptr = enabled_frame.get();
  web_frames_manager_->AddWebFrame(std::move(enabled_frame));

  IOSPasswordManagerDriver* driver =
      IOSPasswordManagerDriverFactory::FromWebStateAndWebFrame(&web_state_,
                                                               frame_ptr);
  ASSERT_TRUE(driver);
  EXPECT_NE(driver->GetPasswordAutofillManager(), nullptr);
  EXPECT_EQ(driver->GetPasswordManagerDelegate(),
            static_cast<autofill::PasswordManagerDelegate*>(
                driver->GetPasswordAutofillManager()));

  // Release `PasswordAutofillManager` before the stack-allocated
  // `autofill_client` goes out of scope.
  driver->Detach();
  EXPECT_EQ(driver->GetPasswordAutofillManager(), nullptr);
  EXPECT_EQ(driver->GetPasswordManagerDelegate(), nullptr);
}

// Tests that `PropagateFillDataOnParsingCompletion` forwards fill data to
// `PasswordAutofillManager` when Stage 2 is enabled.
TEST_F(IOSPasswordManagerDriverTest,
       PropagateFillDataForwardsToPasswordAutofillManager) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kAutofillSuggestionPipelineIOS,
      {{kAutofillSuggestionPipelineStageParamName, "2"}});

  autofill::TestAutofillClientIOS autofill_client(&web_state_, /*bridge=*/nil);
  auto web_frame = web::FakeWebFrame::Create(
      "pam-fill-frame",
      /*is_main_frame=*/false, url::Origin::Create(GURL(kMainFrameOriginUrl)));
  web::WebFrame* frame_ptr = web_frame.get();
  web_frames_manager_->AddWebFrame(std::move(web_frame));

  IOSPasswordManagerDriver* driver =
      IOSPasswordManagerDriverFactory::FromWebStateAndWebFrame(&web_state_,
                                                               frame_ptr);
  ASSERT_TRUE(driver);
  password_manager::PasswordAutofillManager* pam =
      driver->GetPasswordAutofillManager();
  ASSERT_TRUE(pam);

  EXPECT_FALSE(pam->MaybeShowPasswordSuggestions(
      autofill::FieldGlobalId(), gfx::RectF(), base::i18n::LEFT_TO_RIGHT));

  autofill::PasswordFormFillData form_data;
  form_data.url = GURL(kMainFrameUrl);
  form_data.preferred_login.username_value = u"user";
  form_data.preferred_login.password_value = u"pass";
  form_data.wait_for_username = true;

  OCMExpect([[password_controller_ ignoringNonObjectArgs]
                processPasswordFormFillData:form_data
                                 forFrameId:""
                                isMainFrame:driver->IsInPrimaryMainFrame()
                          forSecurityOrigin:driver->security_origin()])
      .andCompareObjectAtIndex(driver->web_frame_id(), 1);
  driver->PropagateFillDataOnParsingCompletion(form_data);
  EXPECT_OCMOCK_VERIFY(password_controller_);

  EXPECT_TRUE(pam->MaybeShowPasswordSuggestions(
      autofill::FieldGlobalId(), gfx::RectF(), base::i18n::LEFT_TO_RIGHT));

  driver->Detach();
}

// Tests that removing a `WebFrame` automatically detaches
// `PasswordAutofillManager` even when a caller retains the driver.
TEST_F(IOSPasswordManagerDriverTest,
       FrameRemovalDetachesRetainedDriverPasswordAutofillManager) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kAutofillSuggestionPipelineIOS,
      {{kAutofillSuggestionPipelineStageParamName, "2"}});

  autofill::TestAutofillClientIOS autofill_client(&web_state_, /*bridge=*/nil);
  auto web_frame = web::FakeWebFrame::Create(
      "retained-frame",
      /*is_main_frame=*/false, url::Origin::Create(GURL(kMainFrameOriginUrl)));
  const std::string frame_id = web_frame->GetFrameId();
  web::WebFrame* frame_ptr = web_frame.get();
  web_frames_manager_->AddWebFrame(std::move(web_frame));

  scoped_refptr<IOSPasswordManagerDriver> retained_driver =
      IOSPasswordManagerDriverFactory::GetRetainableDriver(&web_state_,
                                                           frame_ptr);
  ASSERT_TRUE(retained_driver);
  EXPECT_NE(retained_driver->GetPasswordAutofillManager(), nullptr);
  EXPECT_NE(retained_driver->GetPasswordManagerDelegate(), nullptr);

  web_frames_manager_->RemoveWebFrame(frame_id);

  EXPECT_EQ(retained_driver->GetPasswordAutofillManager(), nullptr);
  EXPECT_EQ(retained_driver->GetPasswordManagerDelegate(), nullptr);
}

// Tests that `PasswordAutofillManager` is not constructed when the client
// provides a null `UndoPasswordChangeController` (e.g., `//ios/web_view`).
TEST_F(IOSPasswordManagerDriverTest,
       NoPasswordAutofillManagerWithoutUndoPasswordChangeController) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kAutofillSuggestionPipelineIOS,
      {{kAutofillSuggestionPipelineStageParamName, "2"}});

  NullUndoControllerPasswordManagerClient null_undo_client;
  EXPECT_CALL(null_undo_client, GetProfilePasswordStore)
      .WillRepeatedly(testing::Return(nullptr));
  PasswordManager password_manager(&null_undo_client);

  web::FakeWebState web_state;
  auto web_frames_manager = std::make_unique<web::FakeWebFramesManager>();
  auto web_frame = web::FakeWebFrame::Create(
      "main-frame",
      /*is_main_frame=*/true, url::Origin::Create(GURL(kMainFrameOriginUrl)));
  web::WebFrame* frame_ptr = web_frame.get();
  web_frames_manager->AddWebFrame(std::move(web_frame));
  web_state.SetWebFramesManager(
      AutofillJavaScriptFeature::GetInstance()->GetSupportedContentWorld(),
      std::move(web_frames_manager));

  autofill::TestAutofillClientIOS autofill_client(&web_state, /*bridge=*/nil);
  IOSPasswordManagerDriverFactory::CreateForWebState(
      &web_state, password_controller_, &password_manager);

  IOSPasswordManagerDriver* driver =
      IOSPasswordManagerDriverFactory::FromWebStateAndWebFrame(&web_state,
                                                               frame_ptr);
  ASSERT_TRUE(driver);
  EXPECT_EQ(driver->GetPasswordAutofillManager(), nullptr);
  EXPECT_EQ(driver->GetPasswordManagerDelegate(), nullptr);
}

// Tests that `FillSuggestion` on the driver correctly forwards to the bridge.
TEST_F(IOSPasswordManagerDriverTest, FillSuggestion) {
  std::u16string username = u"test_user";
  std::u16string password = u"test_password";
  std::string frame_id = main_frame_driver_->web_frame_id();

  OCMExpect([password_controller_
                fillPasswordSuggestion:username
                              password:password
                            forFrameId:frame_id
                     completionHandler:[OCMArg checkWithBlock:^BOOL(void (
                                           ^completion_handler)(BOOL)) {
                       completion_handler(YES);
                       return YES;
                     }]])
      .ignoringNonObjectArgs()
      .andCompareObjectAtIndex(username, 0)
      .andCompareObjectAtIndex(password, 1)
      .andCompareObjectAtIndex(frame_id, 2);

  base::test::TestFuture<bool> future;
  main_frame_driver_->FillSuggestion(
      username, password_manager::PasswordString(std::u16string(password)),
      future.GetCallback());

  EXPECT_TRUE(future.Get());
  EXPECT_OCMOCK_VERIFY(password_controller_);
}

// Tests that `FillSuggestion` executes the completion callback with `false`
// when `bridge` is `nil`.
TEST_F(IOSPasswordManagerDriverTest, FillSuggestionFailureOnNullBridge) {
  web::FakeWebState web_state_null_bridge;
  auto web_frames_manager = std::make_unique<web::FakeWebFramesManager>();
  auto web_frame = web::FakeWebFrame::Create(SysNSStringToUTF8(@"main-frame"),
                                             /*is_main_frame=*/true);
  web::WebFrame* frame = web_frame.get();
  web_frames_manager->AddWebFrame(std::move(web_frame));
  web::ContentWorld content_world =
      AutofillJavaScriptFeature::GetInstance()->GetSupportedContentWorld();
  web_state_null_bridge.SetWebFramesManager(content_world,
                                            std::move(web_frames_manager));
  IOSPasswordManagerDriverFactory::CreateForWebState(
      &web_state_null_bridge, /*bridge=*/nil, password_manager_.get());
  IOSPasswordManagerDriver* detached_driver =
      IOSPasswordManagerDriverFactory::FromWebStateAndWebFrame(
          &web_state_null_bridge, frame);
  ASSERT_TRUE(detached_driver);

  base::test::TestFuture<bool> future;
  detached_driver->FillSuggestion(
      u"user", password_manager::PasswordString(u"pass"), future.GetCallback());
  EXPECT_FALSE(future.Get());
}
