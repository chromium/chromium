// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/model/gemini_gateway_manager.h"

#import <memory>
#import <optional>
#import <utility>

#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "base/test/run_until.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_browser_agent.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_service.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_service_factory.h"
#import "ios/chrome/browser/intelligence/actor/test/fake_enterprise_policy_checker.h"
#import "ios/chrome/browser/intelligence/bwg/model/fake_gemini_service.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_actuation_data_types.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_actuation_handler.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_custom_ui_handler.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_page_state_change_handler.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service_factory.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_session_handler.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_task_approval_handler.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/optimization_guide/model/optimization_guide_service_factory.h"
#import "ios/chrome/browser/shared/model/browser/browser_list.h"
#import "ios/chrome/browser/shared/model/browser/browser_list_factory.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/actor_overlay_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/public/provider/chrome/browser/bwg/bwg_gateway_protocol.h"
#import "ios/public/provider/chrome/browser/bwg/gemini_api.h"
#import "ios/web/public/navigation/web_state_policy_decider.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace ios::provider {
void SetNavigationConfirmationCallback(
    void (^callback)(AuthenticationService* authentication_service,
                     NSString* conversation_id,
                     const url::Origin& destination_origin,
                     GeminiNavigationConfirmationCallback completion));
}  // namespace ios::provider

namespace {

NSString* const kTestTitle = @"Foo";
NSString* const kTestConversationID = @"conversation_id";

// Builds a `FakeGeminiService` for testing.
std::unique_ptr<GeminiService> BuildFakeGeminiService() {
  return std::make_unique<FakeGeminiService>();
}

// Returns a null `GeminiService` to simulate an unavailable service.
std::unique_ptr<GeminiService> BuildNullGeminiService() {
  return nullptr;
}

}  // namespace

class GeminiGatewayManagerTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    builder.AddTestingFactory(
        OptimizationGuideServiceFactory::GetInstance(),
        OptimizationGuideServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        feature_engagement::TrackerFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<feature_engagement::test::MockTracker>));
    profile_ = std::move(builder).Build();
    profile_->GetPrefs()->SetBoolean(prefs::kIOSGeminiActorConsent, true);
    browser_ = std::make_unique<TestBrowser>(profile_.get());

    CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
    mock_settings_handler_ = OCMProtocolMock(@protocol(SettingsCommands));
    [dispatcher startDispatchingToTarget:mock_settings_handler_
                             forProtocol:@protocol(SettingsCommands)];
    mock_gemini_handler_ = OCMProtocolMock(@protocol(GeminiCommands));
    [dispatcher startDispatchingToTarget:mock_gemini_handler_
                             forProtocol:@protocol(GeminiCommands)];
  }

  void TearDown() override {
    ios::provider::ResetGemini();
    PlatformTest::TearDown();
  }

  // Rebuilds `profile_` and `browser_` with `gemini_service_factory`,
  // `ActorBrowserAgent`, and an active `FakeWebState` for actuation tests.
  void SetUpActuationBrowser(
      base::OnceCallback<std::unique_ptr<GeminiService>()>
          gemini_service_factory) {
    browser_.reset();
    profile_.reset();

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(actor::ActorServiceFactory::GetInstance(),
                              actor::ActorServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    builder.AddTestingFactory(
        OptimizationGuideServiceFactory::GetInstance(),
        OptimizationGuideServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        feature_engagement::TrackerFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<feature_engagement::test::MockTracker>));
    builder.AddTestingFactory(GeminiServiceFactory::GetInstance(),
                              std::move(gemini_service_factory));
    profile_ = std::move(builder).Build();
    profile_->GetPrefs()->SetBoolean(prefs::kIOSGeminiActorConsent, true);
    browser_ = std::make_unique<TestBrowser>(profile_.get());

    CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
    mock_settings_handler_ = OCMProtocolMock(@protocol(SettingsCommands));
    [dispatcher startDispatchingToTarget:mock_settings_handler_
                             forProtocol:@protocol(SettingsCommands)];
    mock_gemini_handler_ = OCMProtocolMock(@protocol(GeminiCommands));
    [dispatcher startDispatchingToTarget:mock_gemini_handler_
                             forProtocol:@protocol(GeminiCommands)];
    mock_actor_overlay_handler_ =
        OCMProtocolMock(@protocol(ActorOverlayCommands));
    [dispatcher startDispatchingToTarget:mock_actor_overlay_handler_
                             forProtocol:@protocol(ActorOverlayCommands)];

    BrowserListFactory::GetForProfile(profile_.get())
        ->AddBrowser(browser_.get());
    ActorBrowserAgent::CreateForBrowser(browser_.get());

    auto fake_web_state = std::make_unique<web::FakeWebState>();
    fake_web_state->SetBrowserState(profile_.get());
    browser_->GetWebStateList()->InsertWebState(
        std::move(fake_web_state),
        WebStateList::InsertionParams::AtIndex(0).Activate());
  }

  // Sends a chat message and dispatches a create-task request through the
  // handlers of `manager`, returning whether task creation succeeded.
  bool DispatchCreateTask(GeminiGatewayManager* manager) {
    [manager.taskApprovalHandler
        didSendChatMessageWithInputType:gemini::InputType::kText];

    GeminiCreateTaskRequest* create_request =
        [[GeminiCreateTaskRequest alloc] initWithTitle:kTestTitle
                                        conversationID:kTestConversationID];
    base::test::TestFuture<GeminiCreateTaskResponse*> create_future;
    [manager.actuationHandler
        dispatchCreateTaskRequest:create_request
                  completionBlock:base::CallbackToBlock(
                                      create_future.GetCallback())];
    GeminiCreateTaskResponse* response = create_future.Get();
    EXPECT_NE(nil, response);

    return response.success;
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  id mock_settings_handler_;
  id mock_gemini_handler_;
  id mock_actor_overlay_handler_;
};

// Tests that all core handlers and gateway are properly initialized by the
// manager.
TEST_F(GeminiGatewayManagerTest, TestHandlersInitialization) {
  GeminiGatewayManager* manager =
      [[GeminiGatewayManager alloc] initWithBrowser:browser_.get()
                                  viewStateDelegate:nil];
  EXPECT_NE(nil, manager.gateway);
  EXPECT_NE(nil, manager.pageStateChangeHandler);
  EXPECT_NE(nil, manager.sessionHandler);
  EXPECT_NE(nil, manager.consentProviderHandler);
  EXPECT_NE(nil, manager.suggestionHandler);

  [manager disconnect];
}

// Tests that the manager creates the custom UI handler and attaches it to the
// gateway.
TEST_F(GeminiGatewayManagerTest, AttachesCustomUIHandlerToGateway) {
  GeminiGatewayManager* manager =
      [[GeminiGatewayManager alloc] initWithBrowser:browser_.get()
                                  viewStateDelegate:nil];
  EXPECT_NE(nil, manager.customUIHandler);
  EXPECT_EQ(manager.customUIHandler, manager.gateway.customUIHandler);

  [manager disconnect];
  EXPECT_EQ(nil, manager.customUIHandler);
}

// Tests that the chat session and `actuationHandler` share the task approval
// handler of the manager, and that `disconnect` dismisses any FRE it presented.
TEST_F(GeminiGatewayManagerTest, SharesAndDisconnectsTaskApprovalHandler) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({kPageActionMenu, kActorTools, kGeminiActor},
                                {});
  if (!IsGeminiActorEnabled()) {
    GTEST_SKIP() << "Gemini actor is not supported on this form factor.";
  }

  SetUpActuationBrowser(base::BindOnce(&BuildFakeGeminiService));
  GeminiGatewayManager* manager =
      [[GeminiGatewayManager alloc] initWithBrowser:browser_.get()
                                  viewStateDelegate:nil];
  GeminiTaskApprovalHandler* approval_handler = manager.taskApprovalHandler;
  ASSERT_NE(nil, approval_handler);
  EXPECT_EQ(approval_handler,
            static_cast<id>(manager.sessionHandler.chatMessageHandler));
  EXPECT_EQ(manager.actuationHandler,
            static_cast<id>(approval_handler.delegate));

  OCMExpect([mock_gemini_handler_ stopGeminiActorFirstRun]);
  [manager disconnect];
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
  EXPECT_EQ(nil, manager.taskApprovalHandler);
}

// Tests that `actuationHandler` forwards `GeminiService`'s policy checker when
// actuation is allowed and stops active tasks if that checker flips to
// disabled.
TEST_F(GeminiGatewayManagerTest,
       ActuationHandlerForwardsAllowingPolicyCheckerFromGeminiService) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({kPageActionMenu, kActorTools, kGeminiActor},
                                {});
  if (!IsGeminiActorEnabled()) {
    GTEST_SKIP() << "Gemini actor is not supported on this form factor.";
  }

  SetUpActuationBrowser(base::BindOnce(&BuildFakeGeminiService));
  actor::FakeEnterprisePolicyChecker policy_checker(/*can_act_on_web=*/true);
  FakeGeminiService* fake_gemini_service = static_cast<FakeGeminiService*>(
      GeminiServiceFactory::GetForProfile(profile_.get()));
  ASSERT_NE(nullptr, fake_gemini_service);
  fake_gemini_service->SetActuationPolicyChecker(&policy_checker);

  GeminiGatewayManager* manager =
      [[GeminiGatewayManager alloc] initWithBrowser:browser_.get()
                                  viewStateDelegate:nil];
  ASSERT_NE(nil, manager.actuationHandler);
  EXPECT_EQ(manager.actuationHandler, manager.gateway.actuationHandler);

  actor::ActorService* actor_service =
      actor::ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, actor_service);

  EXPECT_TRUE(DispatchCreateTask(manager));
  EXPECT_NE(std::nullopt, actor_service->GetActiveTaskState());

  policy_checker.SetCanActOnWeb(false);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return actor_service->GetActiveTaskState() == std::nullopt; }));

  [manager disconnect];
}

// Tests that `actuationHandler` rejects task creation when `GeminiService`'s
// policy checker disallows actuation.
TEST_F(GeminiGatewayManagerTest,
       ActuationHandlerRejectsCreateTaskWhenGeminiPolicyCheckerDisallows) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({kPageActionMenu, kActorTools, kGeminiActor},
                                {});
  if (!IsGeminiActorEnabled()) {
    GTEST_SKIP() << "Gemini actor is not supported on this form factor.";
  }

  SetUpActuationBrowser(base::BindOnce(&BuildFakeGeminiService));
  actor::FakeEnterprisePolicyChecker policy_checker(/*can_act_on_web=*/false);
  FakeGeminiService* fake_gemini_service = static_cast<FakeGeminiService*>(
      GeminiServiceFactory::GetForProfile(profile_.get()));
  ASSERT_NE(nullptr, fake_gemini_service);
  fake_gemini_service->SetActuationPolicyChecker(&policy_checker);

  GeminiGatewayManager* manager =
      [[GeminiGatewayManager alloc] initWithBrowser:browser_.get()
                                  viewStateDelegate:nil];
  ASSERT_NE(nil, manager.actuationHandler);

  actor::ActorService* actor_service =
      actor::ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, actor_service);

  EXPECT_FALSE(DispatchCreateTask(manager));
  EXPECT_EQ(std::nullopt, actor_service->GetActiveTaskState());

  [manager disconnect];
}

// Tests that `actuationHandler` fails closed when `GeminiService` returns a
// null actuation policy checker.
TEST_F(GeminiGatewayManagerTest,
       ActuationHandlerFailsClosedWhenGeminiPolicyCheckerIsNull) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({kPageActionMenu, kActorTools, kGeminiActor},
                                {});
  if (!IsGeminiActorEnabled()) {
    GTEST_SKIP() << "Gemini actor is not supported on this form factor.";
  }

  SetUpActuationBrowser(base::BindOnce(&BuildFakeGeminiService));

  GeminiGatewayManager* manager =
      [[GeminiGatewayManager alloc] initWithBrowser:browser_.get()
                                  viewStateDelegate:nil];
  ASSERT_NE(nil, manager.actuationHandler);

  actor::ActorService* actor_service =
      actor::ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, actor_service);

  EXPECT_FALSE(DispatchCreateTask(manager));
  EXPECT_EQ(std::nullopt, actor_service->GetActiveTaskState());

  [manager disconnect];
}

// Tests that `actuationHandler` fails closed when `GeminiService` is null.
TEST_F(GeminiGatewayManagerTest,
       ActuationHandlerFailsClosedWhenGeminiServiceIsNull) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({kPageActionMenu, kActorTools, kGeminiActor},
                                {});
  if (!IsGeminiActorEnabled()) {
    GTEST_SKIP() << "Gemini actor is not supported on this form factor.";
  }

  SetUpActuationBrowser(base::BindOnce(&BuildNullGeminiService));

  GeminiGatewayManager* manager =
      [[GeminiGatewayManager alloc] initWithBrowser:browser_.get()
                                  viewStateDelegate:nil];
  ASSERT_NE(nil, manager.actuationHandler);

  actor::ActorService* actor_service =
      actor::ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, actor_service);

  EXPECT_FALSE(DispatchCreateTask(manager));
  EXPECT_EQ(std::nullopt, actor_service->GetActiveTaskState());

  [manager disconnect];
}

// Tests that `GeminiGatewayManager` forwards the profile's
// `AuthenticationService` to `actuationHandler`, allowing cross-origin
// navigation confirmation to reach `ios::provider::ConfirmNavigationToOrigin`.
TEST_F(GeminiGatewayManagerTest,
       ActuationHandlerForwardsAuthenticationServiceForNavigationConfirmation) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({kPageActionMenu, kActorTools, kGeminiActor},
                                {});
  if (!IsGeminiActorEnabled()) {
    GTEST_SKIP() << "Gemini actor is not supported on this form factor.";
  }

  SetUpActuationBrowser(base::BindOnce(&BuildFakeGeminiService));
  actor::FakeEnterprisePolicyChecker policy_checker(/*can_act_on_web=*/true);
  FakeGeminiService* fake_gemini_service = static_cast<FakeGeminiService*>(
      GeminiServiceFactory::GetForProfile(profile_.get()));
  ASSERT_NE(nullptr, fake_gemini_service);
  fake_gemini_service->SetActuationPolicyChecker(&policy_checker);

  web::FakeWebState* fake_web_state = static_cast<web::FakeWebState*>(
      browser_->GetWebStateList()->GetActiveWebState());
  ASSERT_NE(nullptr, fake_web_state);
  fake_web_state->SetCurrentURL(GURL("https://www.google.com"));

  GeminiGatewayManager* manager =
      [[GeminiGatewayManager alloc] initWithBrowser:browser_.get()
                                  viewStateDelegate:nil];
  ASSERT_NE(nil, manager.actuationHandler);
  ASSERT_TRUE(DispatchCreateTask(manager));

  __block bool provider_called = false;
  __block AuthenticationService* received_authentication_service = nullptr;
  __block NSString* received_conversation_id = nil;
  __block url::Origin received_origin;
  ios::provider::SetNavigationConfirmationCallback(
      ^(AuthenticationService* authentication_service,
        NSString* conversation_id, const url::Origin& destination_origin,
        GeminiNavigationConfirmationCallback completion) {
        provider_called = true;
        received_authentication_service = authentication_service;
        received_conversation_id = [conversation_id copy];
        received_origin = destination_origin;
        completion(YES);
      });

  NSURLResponse* response = [[NSURLResponse alloc]
                initWithURL:[NSURL URLWithString:@"https://www.airline.com/a"]
                   MIMEType:@"text/html"
      expectedContentLength:0
           textEncodingName:nil];
  web::WebStatePolicyDecider::ResponseInfo response_info(
      /*for_main_frame=*/true);
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      decision_future;
  fake_web_state->ShouldAllowResponse(response, response_info,
                                      decision_future.GetCallback());

  EXPECT_TRUE(decision_future.Get().ShouldAllowNavigation());
  EXPECT_TRUE(provider_called);
  EXPECT_EQ(AuthenticationServiceFactory::GetForProfile(profile_.get()),
            received_authentication_service);
  EXPECT_NSEQ(kTestConversationID, received_conversation_id);
  EXPECT_EQ(url::Origin::Create(GURL("https://www.airline.com")),
            received_origin);

  [manager disconnect];
}
