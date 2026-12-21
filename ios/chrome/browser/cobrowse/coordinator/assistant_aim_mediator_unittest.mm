// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/cobrowse/coordinator/assistant_aim_mediator.h"

#import <optional>

#import "base/functional/callback_helpers.h"
#import "base/location.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/scoped_refptr.h"
#import "base/memory/weak_ptr.h"
#import "base/run_loop.h"
#import "base/strings/sys_string_conversions.h"
#import "base/task/sequenced_task_runner.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "components/content_settings/core/browser/host_content_settings_map.h"
#import "components/content_settings/core/common/content_settings.h"
#import "components/content_settings/core/common/content_settings_types.h"
#import "components/contextual_tasks/public/features.h"
#import "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#import "components/signin/public/identity_manager/account_info.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/signin/public/identity_manager/identity_test_utils.h"
#import "components/strings/grit/components_strings.h"
#import "google_apis/gaia/gaia_id.h"
#import "ios/chrome/browser/aim/model/ios_chrome_aim_eligibility_service_factory.h"
#import "ios/chrome/browser/aim/model/mock_ios_chrome_aim_eligibility_service.h"
#import "ios/chrome/browser/assistant/coordinator/assistant_container_commands.h"
#import "ios/chrome/browser/assistant/ui/assistant_container_detent.h"
#import "ios/chrome/browser/cobrowse/model/aim_cobrowse_java_script_feature.h"
#import "ios/chrome/browser/cobrowse/model/assistant_aim_tab_helper.h"
#import "ios/chrome/browser/cobrowse/model/cobrowse_browser_agent.h"
#import "ios/chrome/browser/cobrowse/model/cobrowse_context.h"
#import "ios/chrome/browser/cobrowse/shared/metrics/assistant_aim_metrics_constants.h"
#import "ios/chrome/browser/cobrowse/shared/metrics/assistant_aim_metrics_recorder.h"
#import "ios/chrome/browser/cobrowse/ui/assistant_aim_consumer.h"
#import "ios/chrome/browser/cobrowse/ui/assistant_aim_ui_constants.h"
#import "ios/chrome/browser/content_settings/model/host_content_settings_map_factory.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/browser/url_loading/model/fake_url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_notifier_browser_agent.h"
#import "ios/chrome/browser/web/model/blocked_popup_tab_helper.h"
#import "ios/chrome/browser/web/model/chrome_web_client.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/navigation/web_state_policy_decider_bridge.h"
#import "ios/web/public/permissions/permissions.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/fakes/fake_web_state_delegate.h"
#import "ios/web/public/test/js_test_util.h"
#import "ios/web/public/test/scoped_testing_web_client.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/web_state_delegate_bridge.h"
#import "ios/web/public/web_state_observer_bridge.h"
#import "net/base/apple/url_conversions.h"
#import "net/base/mock_network_change_notifier.h"
#import "net/base/network_change_notifier.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/lens_server_proto/aim_communication.pb.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"
#import "ui/base/mojom/window_open_disposition.mojom-shared.h"
#import "ui/base/page_transition_types.h"
#import "url/gurl.h"
#import "url/origin.h"

@interface AssistantAIMMediator (Testing)
- (void)didGetSelectedThreadURL:(GURL)url;
@end

namespace {

// The default AIM zero-state URL, as loaded in light mode.
constexpr char kAimZeroStateURL[] =
    "https://www.google.com/"
    "search?udm=50&sourceid=chrome-mobile&gsas=4&csuir=1&cs=0";

}  // namespace

class AssistantAIMMediatorTest : public PlatformTest {
 protected:
  AssistantAIMMediatorTest()
      : web_client_(std::make_unique<ChromeWebClient>()) {
    scoped_feature_list_.InitWithFeatures(
        {contextual_tasks::kContextualTasks, kAimCobrowse}, {});
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        IOSChromeAimEligibilityServiceFactory::GetInstance(),
        base::BindOnce(
            &MockIOSChromeAimEligibilityService::CreateTestingProfileService));
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    profile_ = profile_manager_.AddProfileWithBuilder(std::move(builder));
    browser_ = std::make_unique<TestBrowser>(profile_);
    UrlLoadingNotifierBrowserAgent::CreateForBrowser(browser_.get());
    FakeUrlLoadingBrowserAgent::InjectForBrowser(browser_.get());
    url_loader_ = FakeUrlLoadingBrowserAgent::FromUrlLoadingBrowserAgent(
        UrlLoadingBrowserAgent::FromBrowser(browser_.get()));
  }

  void SetUp() override {
    PlatformTest::SetUp();
    std::unique_ptr<web::FakeWebState> fake_web_state =
        CreateConfiguredFakeWebState();
    fake_web_state_ = fake_web_state.get();
    web::test::OverrideJavaScriptFeatures(
        profile_, {AimCobrowseJavaScriptFeature::GetInstance()});

    mock_container_handler_ =
        OCMProtocolMock(@protocol(AssistantContainerCommands));
    mock_scene_handler_ = OCMProtocolMock(@protocol(SceneCommands));

    CobrowseBrowserAgent::CreateForBrowser(browser_.get());
    CobrowseBrowserAgent* agent =
        CobrowseBrowserAgent::FromBrowser(browser_.get());

    mediator_ = [[AssistantAIMMediator alloc]
               initWithWebState:std::move(fake_web_state)
        browserWebStateDelegate:&browser_web_state_delegate_
           cobrowseBrowserAgent:agent
               containerHandler:mock_container_handler_
         contextualTasksService:nullptr
                      URLLoader:url_loader_
          authenticationService:AuthenticationServiceFactory::GetForProfile(
                                    profile_)
         hostContentSettingsMap:
             ios::HostContentSettingsMapFactory::GetForProfile(profile_).get()
                identityManager:IdentityManagerFactory::GetForProfile(
                                    profile_)];

    mock_delegate_ = OCMProtocolMock(@protocol(AssistantAIMMediatorDelegate));
    mediator_.delegate = mock_delegate_;

    mock_consumer_ = OCMProtocolMock(@protocol(AssistantAIMConsumer));
    mediator_.consumer = mock_consumer_;
  }

  // Creates a configured `FakeWebState` with navigation and web frames
  // managers, `AssistantAimTabHelper`, and `BlockedPopupTabHelper` attached.
  std::unique_ptr<web::FakeWebState> CreateConfiguredFakeWebState() {
    auto fake_web_state = std::make_unique<web::FakeWebState>();
    fake_web_state->SetNavigationManager(
        std::make_unique<web::FakeNavigationManager>());
    fake_web_state->SetBrowserState(profile_);
    auto manager = std::make_unique<web::FakeWebFramesManager>();
    fake_web_state->SetWebFramesManager(web::ContentWorld::kPageContentWorld,
                                        std::move(manager));
    AssistantAimTabHelper::CreateForWebState(
        fake_web_state.get(),
        IOSChromeAimEligibilityServiceFactory::GetForProfile(profile_),
        profile_->GetPrefs());
    BlockedPopupTabHelper::CreateForWebState(fake_web_state.get());
    return fake_web_state;
  }

  void TearDown() override {
    browser_web_state_delegate_.ClearLastProxyAuthenticationRequest();
    fake_web_state_ = nullptr;
    [mediator_ disconnect];
    mediator_ = nil;
    url_loader_ = nullptr;
    browser_.reset();
    profile_ = nullptr;
    PlatformTest::TearDown();
  }

  // Sets a default `CobrowseContext` on the browser agent, loads it in the
  // mediator, and resets the navigation manager so subsequent reloads can be
  // observed cleanly.
  void SetDefaultContextAndResetNavigationManager() {
    CobrowseBrowserAgent* agent =
        CobrowseBrowserAgent::FromBrowser(browser_.get());
    agent->SetCobrowseContext([CobrowseContext defaultContext]);
    [mediator_ updateContext];
    fake_web_state_->SetNavigationManager(
        std::make_unique<web::FakeNavigationManager>());
  }

  // Simulates a network change and waits until it has been delivered to the
  // mediator. `NetworkChangeNotifier` notifies each observer by posting a task
  // to the sequence the observer was added on (the main thread here). All those
  // tasks are posted synchronously by `NotifyObserversOfNetworkChangeForTests`,
  // so a task posted to the same sequence afterwards only runs once the
  // mediator has been notified.
  void NotifyNetworkChangeAndWait(
      net::NetworkChangeNotifier::ConnectionType type) {
    net::NetworkChangeNotifier::NotifyObserversOfNetworkChangeForTests(type);
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  // Expects `closeAssistantWithReason:` with `reason`, verifying that no new
  // tab has been loaded yet before simulating synchronous mediator disconnect.
  void ExpectCloseAssistantWithSynchronousDisconnect(
      AssistantAimDismissalReason reason) {
    OCMExpect([mock_scene_handler_ closeAssistantWithReason:reason])
        .andDo(^(NSInvocation* invocation) {
          EXPECT_EQ(url_loader_->load_new_tab_call_count, 0);
          fake_web_state_ = nullptr;
          [mediator_ disconnect];
        });
  }

  // Adds and signs in `FakeSystemIdentity`'s `fakeIdentity1`, returning it.
  FakeSystemIdentity* SignInFakeIdentity() {
    FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
    FakeSystemIdentityManager* system_identity_manager =
        FakeSystemIdentityManager::FromSystemIdentityManager(
            GetApplicationContext()->GetSystemIdentityManager());
    system_identity_manager->AddIdentity(identity);
    AuthenticationServiceFactory::GetForProfile(profile_)->SignIn(
        identity, signin_metrics::AccessPoint::kStartPage);
    return identity;
  }

  // Requests `permissions` for `origin_url` on `fake_web_state_` via
  // `mediator_`'s `CRWWebStateDelegate` conformance and returns the decision.
  web::PermissionDecision RequestMediaPermissions(
      NSArray<NSNumber*>* permissions,
      const GURL& origin_url) {
    id<CRWWebStateDelegate> delegate =
        static_cast<id<CRWWebStateDelegate>>(mediator_);
    base::test::TestFuture<web::PermissionDecision> decision_future;
    [delegate webState:fake_web_state_
        handlePermissions:permissions
                forOrigin:url::Origin::Create(origin_url)
          decisionHandler:base::CallbackToBlock(decision_future.GetCallback())];
    return decision_future.Get();
  }

  web::WebTaskEnvironment task_environment_{
      web::WebTaskEnvironment::TimeSource::MOCK_TIME};
  net::test::ScopedMockNetworkChangeNotifier scoped_network_change_notifier_;
  web::ScopedTestingWebClient web_client_;
  base::test::ScopedFeatureList scoped_feature_list_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  raw_ptr<FakeUrlLoadingBrowserAgent> url_loader_;
  raw_ptr<web::FakeWebState> fake_web_state_ = nullptr;
  web::FakeWebStateDelegate browser_web_state_delegate_;
  AssistantAIMMediator* mediator_;
  id mock_delegate_;
  id mock_consumer_;
  id mock_container_handler_;
  id mock_scene_handler_;
};

// Tests that prepareLoadForQueryText correctly aborts if the message is empty.
TEST_F(AssistantAIMMediatorTest, AbortsWhenMessageEmpty) {
  // Empty message (size 0).
  lens::ClientToAimMessage message;

  [[mock_delegate_ reject] assistantAIMMediatorDidLoadQuery:[OCMArg any]];

  [mediator_ prepareLoadWithClientToAimMessage:message];

  EXPECT_OCMOCK_VERIFY(mock_delegate_);
}

// Tests that prepareLoadForQueryText correctly aborts if the WebState is null.
TEST_F(AssistantAIMMediatorTest, AbortsWhenWebStateNull) {
  lens::ClientToAimMessage message;
  // Non-empty message.
  message.mutable_submit_query()->mutable_payload()->set_query_text("test");

  fake_web_state_ = nullptr;
  [mediator_ disconnect];

  [[mock_delegate_ reject] assistantAIMMediatorDidLoadQuery:[OCMArg any]];

  [mediator_ prepareLoadWithClientToAimMessage:message];

  EXPECT_OCMOCK_VERIFY(mock_delegate_);
}

// Tests that prepareLoadForQueryText successfully loads the query and notifies
// the delegate when valid parameters are provided.
TEST_F(AssistantAIMMediatorTest, LoadsSuccessfully) {
  lens::ClientToAimMessage message;
  // Non-empty message.
  message.mutable_submit_query()->mutable_payload()->set_query_text("test");

  [[mock_delegate_ expect] assistantAIMMediatorDidLoadQuery:mediator_];

  [mediator_ prepareLoadWithClientToAimMessage:message];

  EXPECT_OCMOCK_VERIFY(mock_delegate_);
}

// Tests that the navigation policy decider allows standard Google AIM search
// result pages to navigate in-place.
TEST_F(AssistantAIMMediatorTest, AllowsGoogleAIMSearchURL) {
  id<CRWWebStatePolicyDecider> policy_decider =
      static_cast<id<CRWWebStatePolicyDecider>>(mediator_);

  GURL google_aim_url("https://www.google.com/search?udm=50&q=test");
  __block web::WebStatePolicyDecider::PolicyDecision allowed_decision =
      web::WebStatePolicyDecider::PolicyDecision::Cancel();
  [policy_decider
      shouldAllowRequest:[NSURLRequest
                             requestWithURL:net::NSURLWithGURL(google_aim_url)]
             requestInfo:web::WebStatePolicyDecider::RequestInfo(
                             ui::PageTransition::PAGE_TRANSITION_LINK,
                             /*target_frame_is_main=*/true,
                             /*target_frame_is_cross_origin=*/false,
                             /*target_window_is_cross_origin=*/false,
                             /*is_user_initiated=*/true,
                             /*user_tapped_recently=*/true,
                             /*source_frame_origin=*/std::nullopt)
         decisionHandler:^(
             web::WebStatePolicyDecider::PolicyDecision decision) {
           allowed_decision = decision;
         }];
  EXPECT_TRUE(allowed_decision.ShouldAllowNavigation());
  EXPECT_EQ(url_loader_->load_new_tab_call_count, 0);
  EXPECT_EQ(url_loader_->load_current_tab_call_count, 0);
}

// Tests that the navigation policy decider intercepts and cancels third-party
// links, dispatching them to open in a new tab.
TEST_F(AssistantAIMMediatorTest,
       InterceptsSameWindowThirdPartyURLAndOpensInNewTab) {
  id<CRWWebStatePolicyDecider> policy_decider =
      static_cast<id<CRWWebStatePolicyDecider>>(mediator_);

  GURL third_party_url("https://attacker.com");
  __block web::WebStatePolicyDecider::PolicyDecision blocked_decision =
      web::WebStatePolicyDecider::PolicyDecision::Allow();

  [policy_decider
      shouldAllowRequest:[NSURLRequest
                             requestWithURL:net::NSURLWithGURL(third_party_url)]
             requestInfo:web::WebStatePolicyDecider::RequestInfo(
                             ui::PageTransition::PAGE_TRANSITION_LINK,
                             /*target_frame_is_main=*/true,
                             /*target_frame_is_cross_origin=*/true,
                             /*target_window_is_cross_origin=*/false,
                             /*is_user_initiated=*/true,
                             /*user_tapped_recently=*/true,
                             /*source_frame_origin=*/std::nullopt)
         decisionHandler:^(
             web::WebStatePolicyDecider::PolicyDecision decision) {
           blocked_decision = decision;
         }];
  EXPECT_TRUE(blocked_decision.ShouldCancelNavigation());
  EXPECT_EQ(url_loader_->load_new_tab_call_count, 1);
  EXPECT_EQ(url_loader_->last_params.web_params.url, third_party_url);
  EXPECT_TRUE(url_loader_->last_params.web_params.is_renderer_initiated);
  EXPECT_TRUE(ui::PageTransitionTypeIncludingQualifiersIs(
      url_loader_->last_params.web_params.transition_type,
      ui::PAGE_TRANSITION_LINK));
}

// Tests that the navigation policy decider intercepts and cancels
// target="_blank" third-party links, dispatching them to open in a new tab.
TEST_F(AssistantAIMMediatorTest, InterceptsThirdPartyURLAndOpensInNewTab) {
  id<CRWWebStatePolicyDecider> policy_decider =
      static_cast<id<CRWWebStatePolicyDecider>>(mediator_);

  GURL third_party_url("https://attacker.com");
  __block web::WebStatePolicyDecider::PolicyDecision blocked_decision =
      web::WebStatePolicyDecider::PolicyDecision::Allow();

  [policy_decider
      shouldAllowRequest:[NSURLRequest
                             requestWithURL:net::NSURLWithGURL(third_party_url)]
             requestInfo:web::WebStatePolicyDecider::RequestInfo(
                             ui::PageTransition::PAGE_TRANSITION_LINK,
                             /*target_frame_is_main=*/true,
                             /*target_frame_is_cross_origin=*/true,
                             /*target_window_is_cross_origin=*/true,
                             /*is_user_initiated=*/true,
                             /*user_tapped_recently=*/true,
                             /*source_frame_origin=*/std::nullopt)
         decisionHandler:^(
             web::WebStatePolicyDecider::PolicyDecision decision) {
           blocked_decision = decision;
         }];
  EXPECT_TRUE(blocked_decision.ShouldCancelNavigation());
  EXPECT_EQ(url_loader_->load_new_tab_call_count, 1);
  EXPECT_EQ(url_loader_->last_params.web_params.url, third_party_url);
  EXPECT_TRUE(url_loader_->last_params.web_params.is_renderer_initiated);
  EXPECT_TRUE(ui::PageTransitionTypeIncludingQualifiersIs(
      url_loader_->last_params.web_params.transition_type,
      ui::PAGE_TRANSITION_LINK));
}

// Tests that the navigation policy decider cancels navigation to non-HTTP/HTTPS
// URLs (such as about: or chrome://) without opening a new tab.
TEST_F(AssistantAIMMediatorTest, CancelsNonHttpOrHttpsURLWithoutOpeningNewTab) {
  id<CRWWebStatePolicyDecider> policy_decider =
      static_cast<id<CRWWebStatePolicyDecider>>(mediator_);

  [[mock_container_handler_ reject]
      animateAssistantContainerToDetent:AssistantContainerDetent::kMinimized
                               duration:kSheetDetentAnimationDuration
                                  curve:UIViewAnimationCurveEaseInOut];

  const GURL test_urls[] = {
      GURL("about:version"),
      GURL("chrome://flags"),
      GURL("javascript:alert(1)"),
      GURL("file:///etc/passwd"),
  };

  for (const GURL& test_url : test_urls) {
    base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision> future;

    [policy_decider
        shouldAllowRequest:[NSURLRequest
                               requestWithURL:net::NSURLWithGURL(test_url)]
               requestInfo:web::WebStatePolicyDecider::RequestInfo(
                               ui::PageTransition::PAGE_TRANSITION_LINK,
                               /*target_frame_is_main=*/true,
                               /*target_frame_is_cross_origin=*/true,
                               /*target_window_is_cross_origin=*/false,
                               /*is_user_initiated=*/true,
                               /*user_tapped_recently=*/true,
                               /*source_frame_origin=*/std::nullopt)
           decisionHandler:base::CallbackToBlock(future.GetCallback())];
    EXPECT_TRUE(future.Get().ShouldCancelNavigation());
    EXPECT_EQ(url_loader_->load_new_tab_call_count, 0);
  }

  EXPECT_OCMOCK_VERIFY(mock_container_handler_);
}

// Tests that the navigation policy decider allows authorized Google
// redirections.
TEST_F(AssistantAIMMediatorTest, AllowsAuthorizedGoogleRedirection) {
  id<CRWWebStatePolicyDecider> policy_decider =
      static_cast<id<CRWWebStatePolicyDecider>>(mediator_);

  GURL google_redirect_url("https://www.google.com/search?q=test");
  __block web::WebStatePolicyDecider::PolicyDecision allowed_decision =
      web::WebStatePolicyDecider::PolicyDecision::Cancel();

  [policy_decider
      shouldAllowRequest:[NSURLRequest requestWithURL:net::NSURLWithGURL(
                                                          google_redirect_url)]
             requestInfo:
                 web::WebStatePolicyDecider::RequestInfo(
                     ui::PageTransition::PAGE_TRANSITION_CLIENT_REDIRECT,
                     /*target_frame_is_main=*/true,
                     /*target_frame_is_cross_origin=*/false,
                     /*target_window_is_cross_origin=*/false,
                     /*is_user_initiated=*/true,
                     /*user_tapped_recently=*/true,
                     /*source_frame_origin=*/std::nullopt)
         decisionHandler:^(
             web::WebStatePolicyDecider::PolicyDecision decision) {
           allowed_decision = decision;
         }];
  EXPECT_TRUE(allowed_decision.ShouldAllowNavigation());
  EXPECT_EQ(url_loader_->load_new_tab_call_count, 0);
  EXPECT_EQ(url_loader_->load_current_tab_call_count, 0);
}

// Tests that the navigation policy decider intercepts and cancels unauthorized
// Google redirections (e.g. to AMP viewer or arbitrary paths).
TEST_F(AssistantAIMMediatorTest, CancelsUnauthorizedGoogleRedirection) {
  id<CRWWebStatePolicyDecider> policy_decider =
      static_cast<id<CRWWebStatePolicyDecider>>(mediator_);

  GURL unauthorized_google_url("https://www.google.com/amp/s/attacker.com");
  __block web::WebStatePolicyDecider::PolicyDecision blocked_decision =
      web::WebStatePolicyDecider::PolicyDecision::Allow();

  [policy_decider
      shouldAllowRequest:[NSURLRequest
                             requestWithURL:net::NSURLWithGURL(
                                                unauthorized_google_url)]
             requestInfo:
                 web::WebStatePolicyDecider::RequestInfo(
                     ui::PageTransition::PAGE_TRANSITION_CLIENT_REDIRECT,
                     /*target_frame_is_main=*/true,
                     /*target_frame_is_cross_origin=*/false,
                     /*target_window_is_cross_origin=*/false,
                     /*is_user_initiated=*/true,
                     /*user_tapped_recently=*/true,
                     /*source_frame_origin=*/std::nullopt)
         decisionHandler:^(
             web::WebStatePolicyDecider::PolicyDecision decision) {
           blocked_decision = decision;
         }];
  EXPECT_TRUE(blocked_decision.ShouldCancelNavigation());
  EXPECT_EQ(url_loader_->load_new_tab_call_count, 1);
  EXPECT_EQ(url_loader_->last_params.web_params.url, unauthorized_google_url);
}

// Tests that the handshake timer is NOT started on a non-AimURL page.
TEST_F(AssistantAIMMediatorTest, HandshakeTimerNotStartedOnNonAimURL) {
  fake_web_state_->SetCurrentURL(GURL("https://www.google.com/"));

  auto main_frame = web::FakeWebFrame::CreateMainWebFrame(
      url::Origin::Create(GURL("https://www.google.com/")));
  auto* main_frame_ptr = main_frame.get();
  main_frame_ptr->set_browser_state(profile_);

  web::FakeWebFramesManager* frames_manager =
      static_cast<web::FakeWebFramesManager*>(
          fake_web_state_->GetWebFramesManager(
              web::ContentWorld::kPageContentWorld));
  frames_manager->AddWebFrame(std::move(main_frame));

  // Handshake ping should NOT be sent since it is not an AimURL.
  EXPECT_TRUE(main_frame_ptr->GetJavaScriptCallHistory().empty());
}

// Tests that the handshake timer IS started when the main frame becomes
// available on an AimURL page.
TEST_F(AssistantAIMMediatorTest, HandshakeTimerStartedOnAimURL) {
  fake_web_state_->SetCurrentURL(
      GURL("https://www.google.com/search?q=test&udm=50"));

  auto main_frame = web::FakeWebFrame::CreateMainWebFrame(
      url::Origin::Create(GURL("https://www.google.com/")));
  auto* main_frame_ptr = main_frame.get();
  main_frame_ptr->set_browser_state(profile_);

  web::FakeWebFramesManager* frames_manager =
      static_cast<web::FakeWebFramesManager*>(
          fake_web_state_->GetWebFramesManager(
              web::ContentWorld::kPageContentWorld));
  frames_manager->AddWebFrame(std::move(main_frame));

  // Handshake ping should be sent immediately.
  EXPECT_FALSE(main_frame_ptr->GetJavaScriptCallHistory().empty());
  std::u16string last_call = main_frame_ptr->GetLastJavaScriptCall();
  EXPECT_TRUE(
      last_call.find(
          u"__gCrWeb.callFunctionInGcrWeb('aimCobrowse', 'sendNativeToWeb',") !=
      std::u16string::npos);
}

// Tests that the handshake timer is NOT started when a non-main frame (child
// frame) becomes available on an AimURL page.
TEST_F(AssistantAIMMediatorTest, HandshakeTimerNotStartedOnNonMainFrame) {
  fake_web_state_->SetCurrentURL(
      GURL("https://www.google.com/search?q=test&udm=50"));

  auto child_frame = web::FakeWebFrame::CreateChildWebFrame(
      url::Origin::Create(GURL("https://www.google.com/")));
  auto* child_frame_ptr = child_frame.get();
  child_frame_ptr->set_browser_state(profile_);

  web::FakeWebFramesManager* frames_manager =
      static_cast<web::FakeWebFramesManager*>(
          fake_web_state_->GetWebFramesManager(
              web::ContentWorld::kPageContentWorld));
  frames_manager->AddWebFrame(std::move(child_frame));

  // Handshake ping should NOT be sent since this is a non-main frame.
  EXPECT_TRUE(child_frame_ptr->GetJavaScriptCallHistory().empty());
}

// Tests that navigating away from an AimURL stops the handshake timer.
TEST_F(AssistantAIMMediatorTest, HandshakeTimerStoppedOnNavigationToNonAimURL) {
  fake_web_state_->SetCurrentURL(
      GURL("https://www.google.com/search?q=test&udm=50"));

  auto main_frame = web::FakeWebFrame::CreateMainWebFrame(
      url::Origin::Create(GURL("https://www.google.com/")));
  auto* main_frame_ptr = main_frame.get();
  main_frame_ptr->set_browser_state(profile_);

  web::FakeWebFramesManager* frames_manager =
      static_cast<web::FakeWebFramesManager*>(
          fake_web_state_->GetWebFramesManager(
              web::ContentWorld::kPageContentWorld));
  frames_manager->AddWebFrame(std::move(main_frame));

  // Ping 1 sent immediately.
  ASSERT_EQ(main_frame_ptr->GetJavaScriptCallHistory().size(), 1u);

  // Fast forward 1 second. The repeating timer should fire once.
  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_EQ(main_frame_ptr->GetJavaScriptCallHistory().size(), 2u);

  // Simulate navigating to a non-AimURL.
  fake_web_state_->SetCurrentURL(GURL("https://www.google.com/"));
  auto non_aim_main_frame = web::FakeWebFrame::CreateMainWebFrame(
      url::Origin::Create(GURL("https://www.google.com/")));
  auto* non_aim_main_frame_ptr = non_aim_main_frame.get();
  non_aim_main_frame_ptr->set_browser_state(profile_);

  frames_manager->RemoveWebFrame(main_frame_ptr->GetFrameId());
  frames_manager->AddWebFrame(std::move(non_aim_main_frame));

  // Fast forward another 5 seconds. No new pings should be sent.
  task_environment_.FastForwardBy(base::Seconds(5));
  EXPECT_TRUE(non_aim_main_frame_ptr->GetJavaScriptCallHistory().empty());
}

// Tests that navigating from one AimURL to another AimURL resets and restarts
// the handshake.
TEST_F(AssistantAIMMediatorTest,
       HandshakeTimerRestartsOnNavigationToAnotherAimURL) {
  fake_web_state_->SetCurrentURL(
      GURL("https://www.google.com/search?q=page1&udm=50"));

  auto main_frame = web::FakeWebFrame::CreateMainWebFrame(
      url::Origin::Create(GURL("https://www.google.com/")));
  auto* main_frame_ptr = main_frame.get();
  main_frame_ptr->set_browser_state(profile_);

  web::FakeWebFramesManager* frames_manager =
      static_cast<web::FakeWebFramesManager*>(
          fake_web_state_->GetWebFramesManager(
              web::ContentWorld::kPageContentWorld));
  frames_manager->AddWebFrame(std::move(main_frame));

  // Ping 1 sent immediately.
  ASSERT_EQ(main_frame_ptr->GetJavaScriptCallHistory().size(), 1u);

  // Simulate handshake response received on Page 1 (stops the timer).
  AssistantAimTabHelper* tab_helper =
      AssistantAimTabHelper::FromWebState(fake_web_state_);
  lens::AimToClientMessage handshake_response;
  handshake_response.mutable_handshake_response();
  tab_helper->OnMessageReceived(handshake_response);
  ASSERT_TRUE(tab_helper->IsHandshakeReceived());

  // Fast forward 5 seconds. No new pings should be sent because the timer was
  // stopped.
  task_environment_.FastForwardBy(base::Seconds(5));
  EXPECT_EQ(main_frame_ptr->GetJavaScriptCallHistory().size(), 1u);

  // Simulate navigating to AimURL 2.
  fake_web_state_->SetCurrentURL(
      GURL("https://www.google.com/search?q=page2&udm=50"));
  web::FakeNavigationContext context;
  context.SetIsSameDocument(false);
  tab_helper->DidStartNavigation(fake_web_state_, &context);

  // Verify handshake is now reset.
  EXPECT_FALSE(tab_helper->IsHandshakeReceived());

  // Register the new main frame for Page 2.
  auto next_main_frame = web::FakeWebFrame::CreateMainWebFrame(
      url::Origin::Create(GURL("https://www.google.com/")));
  auto* next_main_frame_ptr = next_main_frame.get();
  next_main_frame_ptr->set_browser_state(profile_);

  frames_manager->RemoveWebFrame(main_frame_ptr->GetFrameId());
  frames_manager->AddWebFrame(std::move(next_main_frame));

  // A new handshake ping should be sent immediately on Page 2!
  EXPECT_EQ(next_main_frame_ptr->GetJavaScriptCallHistory().size(), 1u);
  std::u16string last_call = next_main_frame_ptr->GetLastJavaScriptCall();
  EXPECT_TRUE(
      last_call.find(
          u"__gCrWeb.callFunctionInGcrWeb('aimCobrowse', 'sendNativeToWeb',") !=
      std::u16string::npos);
}

// Tests that receiving a handshake response stores capabilities correctly in
// the mediator.
TEST_F(AssistantAIMMediatorTest, HandshakeCapabilitiesStored) {
  EXPECT_FALSE(mediator_.capabilities.has_value());

  AssistantAimTabHelper* tab_helper =
      AssistantAimTabHelper::FromWebState(fake_web_state_);
  lens::AimToClientMessage message;
  message.mutable_handshake_response()->add_capabilities(
      lens::FeatureCapability::DEFAULT);
  message.mutable_handshake_response()->add_capabilities(
      lens::FeatureCapability::OPEN_THREADS_VIEW);

  tab_helper->OnMessageReceived(message);

  // Capabilities should now be stored.
  ASSERT_TRUE(mediator_.capabilities.has_value());
  EXPECT_EQ(mediator_.capabilities->size(), 2u);
  EXPECT_TRUE([mediator_ supportsCapability:lens::FeatureCapability::DEFAULT]);
  EXPECT_TRUE([mediator_
      supportsCapability:lens::FeatureCapability::OPEN_THREADS_VIEW]);
  EXPECT_FALSE(
      [mediator_ supportsCapability:lens::FeatureCapability::LOCK_INPUT]);
}

// Tests that stored capabilities are cleared when navigating to a new page.
TEST_F(AssistantAIMMediatorTest, HandshakeCapabilitiesResetOnNavigation) {
  fake_web_state_->SetCurrentURL(
      GURL("https://www.google.com/search?q=test&udm=50"));

  AssistantAimTabHelper* tab_helper =
      AssistantAimTabHelper::FromWebState(fake_web_state_);
  lens::AimToClientMessage message;
  message.mutable_handshake_response()->add_capabilities(
      lens::FeatureCapability::DEFAULT);

  tab_helper->OnMessageReceived(message);
  ASSERT_TRUE(mediator_.capabilities.has_value());

  // Simulate navigating to a new AIM page.
  fake_web_state_->SetCurrentURL(
      GURL("https://www.google.com/search?q=test2&udm=50"));
  web::FakeNavigationContext context;
  context.SetIsSameDocument(false);
  tab_helper->DidStartNavigation(fake_web_state_, &context);

  // Simulate main frame becoming available.
  auto main_frame = web::FakeWebFrame::CreateMainWebFrame(
      url::Origin::Create(GURL("https://www.google.com/")));
  main_frame->set_browser_state(profile_);
  web::FakeWebFramesManager* frames_manager =
      static_cast<web::FakeWebFramesManager*>(
          fake_web_state_->GetWebFramesManager(
              web::ContentWorld::kPageContentWorld));
  frames_manager->AddWebFrame(std::move(main_frame));

  // Verify capabilities are reset to std::nullopt.
  EXPECT_FALSE(mediator_.capabilities.has_value());
}

// Tests that `createNewWebStateForURL:` opens a user-initiated HTTP(S) URL in a
// new regular tab as a renderer-initiated link navigation with an empty
// referrer, and minimizes the assistant container.
TEST_F(AssistantAIMMediatorTest, OpensWebStateInNewTabViaDelegate) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kEphemeralBottomSheet);

  GURL url("https://example.com");
  GURL opener_url("https://www.google.com/search?udm=50&q=private_query");

  // Expect the container to be animated to minimized detent.
  OCMExpect([mock_container_handler_
      animateAssistantContainerToDetent:AssistantContainerDetent::kMinimized
                               duration:kSheetDetentAnimationDuration
                                  curve:UIViewAnimationCurveEaseInOut]);

  id<CRWWebStateDelegate> delegate =
      static_cast<id<CRWWebStateDelegate>>(mediator_);
  web::WebState* result = [delegate webState:fake_web_state_
                     createNewWebStateForURL:url
                                   openerURL:opener_url
                             initiatedByUser:YES];

  EXPECT_EQ(result, nullptr);
  EXPECT_EQ(url_loader_->load_new_tab_call_count, 1);
  EXPECT_EQ(url_loader_->last_params.web_params.url, url);
  EXPECT_TRUE(url_loader_->last_params.web_params.is_renderer_initiated);
  EXPECT_TRUE(ui::PageTransitionTypeIncludingQualifiersIs(
      url_loader_->last_params.web_params.transition_type,
      ui::PAGE_TRANSITION_LINK));
  EXPECT_TRUE(url_loader_->last_params.web_params.referrer.url.is_empty());
  EXPECT_TRUE(url_loader_->last_params.user_initiated);
  EXPECT_FALSE(url_loader_->last_params.in_incognito);
  EXPECT_FALSE(url_loader_->last_params.from_chrome);
  EXPECT_EQ(url_loader_->last_params.disposition,
            ui::mojom::WindowOpenDisposition::kNewForegroundTab);
  EXPECT_OCMOCK_VERIFY(mock_container_handler_);
}

// Tests that `createNewWebStateForURL:` blocks non-user-initiated popups when
// popup blocking is active, without opening a tab, recording a link click, or
// minimizing the assistant.
TEST_F(AssistantAIMMediatorTest, CreateNewWebStateForURL_BlocksPopup) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kEphemeralBottomSheet);

  id mock_recorder = OCMClassMock([AssistantAIMMetricsRecorder class]);
  mediator_.metricsRecorder = mock_recorder;
  OCMReject([mock_recorder recordLinkClicked]);
  [[mock_container_handler_ reject]
      animateAssistantContainerToDetent:AssistantContainerDetent::kMinimized
                               duration:kSheetDetentAnimationDuration
                                  curve:UIViewAnimationCurveEaseInOut];

  GURL popup_url("https://popup.example.com");
  GURL opener_url("https://www.google.com/search?udm=50&q=test");

  id<CRWWebStateDelegate> delegate =
      static_cast<id<CRWWebStateDelegate>>(mediator_);
  web::WebState* result = [delegate webState:fake_web_state_
                     createNewWebStateForURL:popup_url
                                   openerURL:opener_url
                             initiatedByUser:NO];

  EXPECT_EQ(result, nullptr);
  EXPECT_EQ(url_loader_->load_new_tab_call_count, 0);
  EXPECT_EQ(url_loader_->load_current_tab_call_count, 0);
  EXPECT_EQ(BlockedPopupTabHelper::FromWebState(fake_web_state_)
                ->GetBlockedPopupCount(),
            0u);

  EXPECT_OCMOCK_VERIFY(mock_container_handler_);
  EXPECT_OCMOCK_VERIFY(mock_recorder);
  mediator_.metricsRecorder = nil;
  [mock_recorder stopMocking];
}

// Tests that `createNewWebStateForURL:` allows a non-user-initiated popup when
// popups are explicitly permitted for the opener URL in content settings, and
// loads it as a renderer-initiated link with an empty referrer.
TEST_F(AssistantAIMMediatorTest,
       CreateNewWebStateForURL_AllowsPopupWhenPermittedByContentSettings) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kEphemeralBottomSheet);

  id mock_recorder = OCMClassMock([AssistantAIMMetricsRecorder class]);
  mediator_.metricsRecorder = mock_recorder;
  OCMReject([mock_recorder recordLinkClicked]);

  GURL popup_url("http://popup.example.com");
  GURL opener_url("https://www.google.com/search?udm=50&q=private_query");

  scoped_refptr<HostContentSettingsMap> settings_map =
      ios::HostContentSettingsMapFactory::GetForProfile(profile_);
  settings_map->SetContentSettingCustomScope(
      ContentSettingsPattern::FromURL(opener_url),
      ContentSettingsPattern::Wildcard(), ContentSettingsType::POPUPS,
      CONTENT_SETTING_ALLOW);

  OCMExpect([mock_container_handler_
      animateAssistantContainerToDetent:AssistantContainerDetent::kMinimized
                               duration:kSheetDetentAnimationDuration
                                  curve:UIViewAnimationCurveEaseInOut]);

  id<CRWWebStateDelegate> delegate =
      static_cast<id<CRWWebStateDelegate>>(mediator_);
  web::WebState* result = [delegate webState:fake_web_state_
                     createNewWebStateForURL:popup_url
                                   openerURL:opener_url
                             initiatedByUser:NO];

  EXPECT_EQ(result, nullptr);
  EXPECT_EQ(url_loader_->load_new_tab_call_count, 1);
  EXPECT_EQ(url_loader_->last_params.web_params.url, popup_url);
  EXPECT_TRUE(url_loader_->last_params.web_params.is_renderer_initiated);
  EXPECT_TRUE(ui::PageTransitionTypeIncludingQualifiersIs(
      url_loader_->last_params.web_params.transition_type,
      ui::PAGE_TRANSITION_LINK));
  EXPECT_TRUE(url_loader_->last_params.web_params.referrer.url.is_empty());
  EXPECT_FALSE(url_loader_->last_params.user_initiated);
  EXPECT_FALSE(url_loader_->last_params.in_incognito);
  EXPECT_FALSE(url_loader_->last_params.from_chrome);
  EXPECT_EQ(url_loader_->last_params.disposition,
            ui::mojom::WindowOpenDisposition::kNewForegroundTab);
  EXPECT_EQ(BlockedPopupTabHelper::FromWebState(fake_web_state_)
                ->GetBlockedPopupCount(),
            0u);
  EXPECT_OCMOCK_VERIFY(mock_container_handler_);
  EXPECT_OCMOCK_VERIFY(mock_recorder);
  mediator_.metricsRecorder = nil;
  [mock_recorder stopMocking];
}

// Tests that `createNewWebStateForURL:` drops non-user-initiated popups when
// `BlockedPopupTabHelper` is not attached or `webState` is null.
TEST_F(AssistantAIMMediatorTest,
       CreateNewWebStateForURL_DropsPopupWhenTabHelperOrWebStateMissing) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kEphemeralBottomSheet);

  fake_web_state_->RemoveUserData(BlockedPopupTabHelper::UserDataKey());

  id mock_recorder = OCMClassMock([AssistantAIMMetricsRecorder class]);
  mediator_.metricsRecorder = mock_recorder;
  OCMReject([mock_recorder recordLinkClicked]);
  [[mock_container_handler_ reject]
      animateAssistantContainerToDetent:AssistantContainerDetent::kMinimized
                               duration:kSheetDetentAnimationDuration
                                  curve:UIViewAnimationCurveEaseInOut];

  id<CRWWebStateDelegate> delegate =
      static_cast<id<CRWWebStateDelegate>>(mediator_);
  web::WebState* result = [delegate webState:fake_web_state_
                     createNewWebStateForURL:GURL("https://popup.example.com")
                                   openerURL:GURL("https://www.google.com")
                             initiatedByUser:NO];
  EXPECT_EQ(result, nullptr);

  result = [delegate webState:nullptr
      createNewWebStateForURL:GURL("https://popup.example.com")
                    openerURL:GURL("https://www.google.com")
              initiatedByUser:NO];
  EXPECT_EQ(result, nullptr);
  EXPECT_EQ(url_loader_->load_new_tab_call_count, 0);

  EXPECT_OCMOCK_VERIFY(mock_container_handler_);
  EXPECT_OCMOCK_VERIFY(mock_recorder);
  mediator_.metricsRecorder = nil;
  [mock_recorder stopMocking];
}

// Tests that `createNewWebStateForURL:` safely no-ops after `disconnect`.
TEST_F(AssistantAIMMediatorTest, CreateNewWebStateForURL_NoOpsAfterDisconnect) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kEphemeralBottomSheet);

  id mock_recorder = OCMClassMock([AssistantAIMMetricsRecorder class]);
  mediator_.metricsRecorder = mock_recorder;
  OCMReject([mock_recorder recordLinkClicked]);
  [[mock_container_handler_ reject]
      animateAssistantContainerToDetent:AssistantContainerDetent::kMinimized
                               duration:kSheetDetentAnimationDuration
                                  curve:UIViewAnimationCurveEaseInOut];

  fake_web_state_ = nullptr;
  [mediator_ disconnect];

  id<CRWWebStateDelegate> delegate =
      static_cast<id<CRWWebStateDelegate>>(mediator_);
  web::WebState* result = [delegate webState:nullptr
                     createNewWebStateForURL:GURL("https://example.com")
                                   openerURL:GURL("https://www.google.com")
                             initiatedByUser:YES];
  EXPECT_EQ(result, nullptr);
  EXPECT_EQ(url_loader_->load_new_tab_call_count, 0);

  EXPECT_OCMOCK_VERIFY(mock_container_handler_);
  EXPECT_OCMOCK_VERIFY(mock_recorder);
  mediator_.metricsRecorder = nil;
  [mock_recorder stopMocking];
}

// Tests that `createNewWebStateForURL:` drops invalid and non-HTTP/HTTPS URLs
// without opening a tab, recording a link click, or minimizing the assistant.
TEST_F(AssistantAIMMediatorTest,
       CreateNewWebStateForURL_DropsNonHttpOrHttpsURLs) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kEphemeralBottomSheet);

  id mock_recorder = OCMClassMock([AssistantAIMMetricsRecorder class]);
  mediator_.metricsRecorder = mock_recorder;
  OCMReject([mock_recorder recordLinkClicked]);
  [[mock_container_handler_ reject]
      animateAssistantContainerToDetent:AssistantContainerDetent::kMinimized
                               duration:kSheetDetentAnimationDuration
                                  curve:UIViewAnimationCurveEaseInOut];

  const GURL test_urls[] = {
      GURL(),
      GURL("about:blank"),
      GURL("about:version"),
      GURL("chrome://flags"),
      GURL("javascript:alert(1)"),
      GURL("file:///etc/passwd"),
      GURL("data:text/html,hello"),
  };

  id<CRWWebStateDelegate> delegate =
      static_cast<id<CRWWebStateDelegate>>(mediator_);
  for (const GURL& test_url : test_urls) {
    for (BOOL initiated_by_user : {YES, NO}) {
      SCOPED_TRACE(test_url.spec() +
                   (initiated_by_user ? " (user)" : " (script)"));
      web::WebState* result = [delegate webState:fake_web_state_
                         createNewWebStateForURL:test_url
                                       openerURL:GURL("https://www.google.com")
                                 initiatedByUser:initiated_by_user];
      EXPECT_EQ(result, nullptr);
      EXPECT_EQ(url_loader_->load_new_tab_call_count, 0);
      EXPECT_EQ(BlockedPopupTabHelper::FromWebState(fake_web_state_)
                    ->GetBlockedPopupCount(),
                0u);
    }
  }

  EXPECT_OCMOCK_VERIFY(mock_container_handler_);
  EXPECT_OCMOCK_VERIFY(mock_recorder);
  mediator_.metricsRecorder = nil;
  [mock_recorder stopMocking];
}

// Tests that the navigation policy decider allows the zero-state URL.
TEST_F(AssistantAIMMediatorTest, AllowsGoogleAIMZeroStateURL) {
  id<CRWWebStatePolicyDecider> policy_decider =
      static_cast<id<CRWWebStatePolicyDecider>>(mediator_);

  GURL zero_state_url("https://www.google.com/"
                      "search?udm=50&sourceid=chrome-mobile&gsas=4");
  __block web::WebStatePolicyDecider::PolicyDecision allowed_decision =
      web::WebStatePolicyDecider::PolicyDecision::Cancel();
  [policy_decider
      shouldAllowRequest:[NSURLRequest
                             requestWithURL:net::NSURLWithGURL(zero_state_url)]
             requestInfo:web::WebStatePolicyDecider::RequestInfo(
                             ui::PageTransition::PAGE_TRANSITION_LINK,
                             /*target_frame_is_main=*/true,
                             /*target_frame_is_cross_origin=*/false,
                             /*target_window_is_cross_origin=*/false,
                             /*is_user_initiated=*/true,
                             /*user_tapped_recently=*/true,
                             /*source_frame_origin=*/std::nullopt)
         decisionHandler:^(
             web::WebStatePolicyDecider::PolicyDecision decision) {
           allowed_decision = decision;
         }];
  EXPECT_TRUE(allowed_decision.ShouldAllowNavigation());
}

// Tests that didTapStartNewThread loads the zero-state URL, sets the default
// greeting message when not signed in, and notifies the delegate.
TEST_F(AssistantAIMMediatorTest,
       StartsNewThreadLoadsZeroStateWithDefaultGreetingWhenNotSignedIn) {
  [[mock_delegate_ expect] assistantAIMMediatorDidStartNewThread:mediator_];

  NSString* default_greeting = l10n_util::GetNSString(
      IDS_AI_MODE_FRIENDLY_ZERO_STATE_TITLE_WITHOUT_NAME);
  [[mock_consumer_ expect] setGreetingMessage:default_greeting];

  [mediator_ didTapStartNewThread];

  EXPECT_OCMOCK_VERIFY(mock_delegate_);
  EXPECT_OCMOCK_VERIFY(mock_consumer_);

  // Verify that the default search URL was loaded.
  web::FakeNavigationManager* navigation_manager =
      static_cast<web::FakeNavigationManager*>(
          fake_web_state_->GetNavigationManager());
  ASSERT_TRUE(navigation_manager->LoadURLWithParamsWasCalled());
  EXPECT_EQ(navigation_manager->GetLastLoadURLWithParams()->url,
            GURL(kAimZeroStateURL));
}

// Tests that didTapStartNewThread loads the zero-state URL, sets a personalized
// greeting message when signed in, and notifies the delegate.
TEST_F(AssistantAIMMediatorTest,
       StartsNewThreadLoadsZeroStateWithPersonalizedGreetingWhenSignedIn) {
  FakeSystemIdentity* identity = SignInFakeIdentity();

  [[mock_delegate_ expect] assistantAIMMediatorDidStartNewThread:mediator_];

  std::u16string userName = base::SysNSStringToUTF16(identity.userGivenName);
  std::u16string expected_message = l10n_util::GetStringFUTF16(
      IDS_AI_MODE_FRIENDLY_ZERO_STATE_TITLE, {userName});
  NSString* personalized_greeting = base::SysUTF16ToNSString(expected_message);

  [[mock_consumer_ expect] setGreetingMessage:personalized_greeting];

  [mediator_ didTapStartNewThread];

  EXPECT_OCMOCK_VERIFY(mock_delegate_);
  EXPECT_OCMOCK_VERIFY(mock_consumer_);

  // Verify that the default search URL was loaded.
  web::FakeNavigationManager* navigation_manager =
      static_cast<web::FakeNavigationManager*>(
          fake_web_state_->GetNavigationManager());
  ASSERT_TRUE(navigation_manager->LoadURLWithParamsWasCalled());
  EXPECT_EQ(navigation_manager->GetLastLoadURLWithParams()->url,
            GURL(kAimZeroStateURL));
}

// Tests that loadedURL returns the URL of the current WebState, and returns
// GURL() if the WebState is null.
TEST_F(AssistantAIMMediatorTest, LoadedURL) {
  GURL expected_url("https://www.example.com");
  fake_web_state_->SetCurrentURL(expected_url);
  EXPECT_EQ(mediator_.loadedURL, expected_url);

  fake_web_state_ = nullptr;
  [mediator_ disconnect];
  EXPECT_EQ(mediator_.loadedURL, GURL());
}

// Tests that didFinishNavigation updates the context.
TEST_F(AssistantAIMMediatorTest, UpdatesContextOnNavigation) {
  GURL aim_url("https://www.google.com/search?q=test_query&udm=50");
  fake_web_state_->SetCurrentURL(aim_url);

  id<CRWWebStateObserver> web_state_observer =
      static_cast<id<CRWWebStateObserver>>(mediator_);

  web::FakeNavigationContext context;
  context.SetIsSameDocument(false);

  CobrowseBrowserAgent* agent =
      CobrowseBrowserAgent::FromBrowser(browser_.get());

  [web_state_observer webState:fake_web_state_ didFinishNavigation:&context];

  CobrowseContext* cobrowse_context = agent->GetCobrowseContext();
  EXPECT_TRUE(cobrowse_context);
  EXPECT_TRUE([cobrowse_context.searchQuery isEqualToString:@"test_query"]);
}

// Tests that didFinishNavigation does not update the context for non-AIM URLs.
TEST_F(AssistantAIMMediatorTest, DoesNotUpdateContextOnNonAimNavigation) {
  CobrowseBrowserAgent* agent =
      CobrowseBrowserAgent::FromBrowser(browser_.get());

  // Set an initial context.
  GURL initial_url("https://www.google.com/search?q=initial_query&udm=50");
  CobrowseContext* initial_context =
      [[CobrowseContext alloc] initWithURL:initial_url];
  agent->SetCobrowseContext(initial_context);

  GURL non_aim_url("https://www.example.com/");
  fake_web_state_->SetCurrentURL(non_aim_url);

  id<CRWWebStateObserver> web_state_observer =
      static_cast<id<CRWWebStateObserver>>(mediator_);

  web::FakeNavigationContext context;
  context.SetIsSameDocument(false);

  [web_state_observer webState:fake_web_state_ didFinishNavigation:&context];

  CobrowseContext* cobrowse_context = agent->GetCobrowseContext();
  EXPECT_TRUE(cobrowse_context);
  EXPECT_TRUE([cobrowse_context.searchQuery isEqualToString:@"initial_query"]);
}

// Tests that loading a selected history thread updates the context URL and
// loads it without animating the container detent.
TEST_F(AssistantAIMMediatorTest, DidGetSelectedThreadURLDoesNotAnimateDetent) {
  GURL thread_url("https://www.google.com/search?q=history_query&udm=50");

  [[mock_container_handler_ reject]
      animateAssistantContainerToDetent:AssistantContainerDetent::kMedium
                               duration:kSheetDetentAnimationDuration
                                  curve:UIViewAnimationCurveEaseInOut];
  [[mock_container_handler_ reject]
      animateAssistantContainerToDetent:AssistantContainerDetent::kMinimized
                               duration:kSheetDetentAnimationDuration
                                  curve:UIViewAnimationCurveEaseInOut];
  [[mock_container_handler_ reject]
      animateAssistantContainerToDetent:AssistantContainerDetent::kLarge
                               duration:kSheetDetentAnimationDuration
                                  curve:UIViewAnimationCurveEaseInOut];

  [mediator_ didGetSelectedThreadURL:thread_url];

  CobrowseBrowserAgent* agent =
      CobrowseBrowserAgent::FromBrowser(browser_.get());
  CobrowseContext* cobrowse_context = agent->GetCobrowseContext();
  ASSERT_TRUE(cobrowse_context);
  web::FakeNavigationManager* navigation_manager =
      static_cast<web::FakeNavigationManager*>(
          fake_web_state_->GetNavigationManager());
  ASSERT_TRUE(navigation_manager->LoadURLWithParamsWasCalled());
  EXPECT_EQ(navigation_manager->GetLastLoadURLWithParams()->url,
            GURL("https://www.google.com/"
                 "search?q=history_query&udm=50&sourceid=chrome-mobile&gsas=4&"
                 "csuir=1&cs=0"));
  EXPECT_OCMOCK_VERIFY(mock_container_handler_);
}

// Tests that the AIM URL is reloaded when the network reconnects after a page
// load failure.
TEST_F(AssistantAIMMediatorTest, ReloadsOnReconnectAfterPageLoadFailure) {
  SetDefaultContextAndResetNavigationManager();
  fake_web_state_->OnPageLoaded(web::PageLoadCompletionStatus::FAILURE);

  // Simulate the error-page placeholder navigation starting with an error; this
  // must not clear the failed state.
  web::FakeNavigationContext error_context;
  error_context.SetIsSameDocument(false);
  error_context.SetError([NSError
      errorWithDomain:NSURLErrorDomain
                 code:NSURLErrorNotConnectedToInternet
             userInfo:nil]);
  fake_web_state_->OnNavigationStarted(&error_context);

  NotifyNetworkChangeAndWait(net::NetworkChangeNotifier::CONNECTION_WIFI);

  web::FakeNavigationManager* navigation_manager =
      static_cast<web::FakeNavigationManager*>(
          fake_web_state_->GetNavigationManager());
  ASSERT_TRUE(navigation_manager->LoadURLWithParamsWasCalled());
  EXPECT_EQ(navigation_manager->GetLastLoadURLWithParams()->url,
            GURL(kAimZeroStateURL));

  // A subsequent reconnection must not trigger another reload.
  fake_web_state_->SetNavigationManager(
      std::make_unique<web::FakeNavigationManager>());
  NotifyNetworkChangeAndWait(net::NetworkChangeNotifier::CONNECTION_WIFI);

  navigation_manager = static_cast<web::FakeNavigationManager*>(
      fake_web_state_->GetNavigationManager());
  EXPECT_FALSE(navigation_manager->LoadURLWithParamsWasCalled());
}

// Tests that the AIM URL is not reloaded when the network changes to
// `CONNECTION_NONE` after a page load failure.
TEST_F(AssistantAIMMediatorTest,
       DoesNotReloadWhenDisconnectedAfterPageLoadFailure) {
  SetDefaultContextAndResetNavigationManager();
  fake_web_state_->OnPageLoaded(web::PageLoadCompletionStatus::FAILURE);

  NotifyNetworkChangeAndWait(net::NetworkChangeNotifier::CONNECTION_NONE);

  web::FakeNavigationManager* navigation_manager =
      static_cast<web::FakeNavigationManager*>(
          fake_web_state_->GetNavigationManager());
  EXPECT_FALSE(navigation_manager->LoadURLWithParamsWasCalled());
}

// Tests that when the AIM page loads successfully while online, a subsequent
// network disconnection and reconnection does not reload the page.
TEST_F(AssistantAIMMediatorTest, DoesNotReloadOnReconnectAfterPageLoadSuccess) {
  SetDefaultContextAndResetNavigationManager();
  fake_web_state_->OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);

  NotifyNetworkChangeAndWait(net::NetworkChangeNotifier::CONNECTION_NONE);

  NotifyNetworkChangeAndWait(net::NetworkChangeNotifier::CONNECTION_WIFI);

  web::FakeNavigationManager* navigation_manager =
      static_cast<web::FakeNavigationManager*>(
          fake_web_state_->GetNavigationManager());
  EXPECT_FALSE(navigation_manager->LoadURLWithParamsWasCalled());
}

// Tests that the AIM URL is not reloaded on network reconnect if a new
// non-error navigation has already started after a page load failure.
TEST_F(AssistantAIMMediatorTest,
       DoesNotReloadOnReconnectAfterNewNavigationStarts) {
  SetDefaultContextAndResetNavigationManager();
  fake_web_state_->OnPageLoaded(web::PageLoadCompletionStatus::FAILURE);

  web::FakeNavigationContext context;
  context.SetIsSameDocument(false);
  fake_web_state_->OnNavigationStarted(&context);

  NotifyNetworkChangeAndWait(net::NetworkChangeNotifier::CONNECTION_WIFI);

  web::FakeNavigationManager* navigation_manager =
      static_cast<web::FakeNavigationManager*>(
          fake_web_state_->GetNavigationManager());
  EXPECT_FALSE(navigation_manager->LoadURLWithParamsWasCalled());
}

// Test that proxy auth challenges are forwarded to the browser
// `WebStateDelegate`.
TEST_F(AssistantAIMMediatorTest, ForwardsProxyAuthToBrowserWebStateDelegate) {
  if (@available(iOS 18.1, *)) {
    static constexpr int kProxyPort = 8080;
    NSString* const kProxyHost = @"proxy.example.com";
    NSString* const kProxyRealm = @"proxy_realm";
    NSString* const kProposedUser = @"proxy_user";
    NSString* const kProposedPassword = @"proxy_pass";
    NSString* const kResponseURL = @"https://www.google.com";
    NSString* const kMimeType = @"text/html";
    NSString* const kOAuthUser = @"oauth_user";
    NSString* const kOAuthToken = @"oauth_token";

    id<CRWWebStateDelegate> delegate = (id<CRWWebStateDelegate>)mediator_;
    NSURLProtectionSpace* protection_space = [[NSURLProtectionSpace alloc]
           initWithProxyHost:kProxyHost
                        port:kProxyPort
                        type:NSURLProtectionSpaceHTTPSProxy
                       realm:kProxyRealm
        authenticationMethod:NSURLAuthenticationMethodDefault];
    NSURLCredential* credential =
        [NSURLCredential credentialWithUser:kProposedUser
                                   password:kProposedPassword
                                persistence:NSURLCredentialPersistenceNone];
    NSURLResponse* failure_response =
        [[NSURLResponse alloc] initWithURL:[NSURL URLWithString:kResponseURL]
                                  MIMEType:kMimeType
                     expectedContentLength:0
                          textEncodingName:nil];

    base::test::TestFuture<NSString*, NSString*, NSError*> future;
    [delegate webState:fake_web_state_
        didRequestProxyAuthForProtectionSpace:protection_space
                           proposedCredential:credential
                              failureResponse:failure_response
                            completionHandler:base::CallbackToBlock(
                                                  future.GetCallback())];

    web::FakeProxyAuthenticationRequest* proxy_request =
        browser_web_state_delegate_.last_proxy_authentication_request();
    ASSERT_TRUE(proxy_request);
    EXPECT_EQ(proxy_request->web_state, fake_web_state_);
    EXPECT_NSEQ(proxy_request->protection_space, protection_space);
    EXPECT_NSEQ(proxy_request->proposed_credential, credential);
    EXPECT_NSEQ(proxy_request->failure_response, failure_response);
    ASSERT_TRUE(proxy_request->proxy_auth_callback);

    std::move(proxy_request->proxy_auth_callback)
        .Run(kOAuthUser, kOAuthToken, nil);
    EXPECT_NSEQ(future.Get<0>(), kOAuthUser);
    EXPECT_NSEQ(future.Get<1>(), kOAuthToken);
    EXPECT_EQ(future.Get<2>(), nil);
  } else {
    GTEST_SKIP() << "Requires iOS 18.1+";
  }
}
// Tests that intercepting a third-party HTTP/HTTPS link in the main frame
// records a link click on the metrics recorder.
TEST_F(AssistantAIMMediatorTest, InterceptedThirdPartyLinkRecordsLinkClick) {
  id mock_recorder = OCMClassMock([AssistantAIMMetricsRecorder class]);
  mediator_.metricsRecorder = mock_recorder;

  OCMExpect([mock_recorder recordLinkClicked]);

  id<CRWWebStatePolicyDecider> policy_decider =
      static_cast<id<CRWWebStatePolicyDecider>>(mediator_);
  GURL third_party_url("https://example.com");
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision> future;
  [policy_decider
      shouldAllowRequest:[NSURLRequest
                             requestWithURL:net::NSURLWithGURL(third_party_url)]
             requestInfo:web::WebStatePolicyDecider::RequestInfo(
                             ui::PageTransition::PAGE_TRANSITION_LINK,
                             /*target_frame_is_main=*/true,
                             /*target_frame_is_cross_origin=*/true,
                             /*target_window_is_cross_origin=*/false,
                             /*is_user_initiated=*/true,
                             /*user_tapped_recently=*/true,
                             /*source_frame_origin=*/std::nullopt)
         decisionHandler:base::CallbackToBlock(future.GetCallback())];

  EXPECT_TRUE(future.Get().ShouldCancelNavigation());
  EXPECT_OCMOCK_VERIFY(mock_recorder);
  [mock_recorder stopMocking];
}

// Tests that a media permission request from a profile that is not subject to
// parental controls is answered with the default prompt, without being
// forwarded to the browser's `WebStateDelegate`.
TEST_F(AssistantAIMMediatorTest, MediaPermissionRequestShowsDefaultPrompt) {
  GURL url("https://www.google.com");
  fake_web_state_->SetCurrentURL(url);

  EXPECT_EQ(
      web::PermissionDecisionShowDefaultPrompt,
      RequestMediaPermissions(
          @[ @(web::PermissionCamera), @(web::PermissionMicrophone) ], url));
  EXPECT_FALSE(browser_web_state_delegate_.last_requested_permissions());
}

// Tests that a media permission request from a supervised user with camera
// blocked by default is denied without being forwarded to the browser's
// `WebStateDelegate`, even when domain-level site permissions are enabled with
// a per-site allow exception.
TEST_F(AssistantAIMMediatorTest,
       MediaPermissionRequestDeniedForSupervisedUserWithBlockedCamera) {
  base::test::ScopedFeatureList feature_list(kDomainLevelSitePermissions);
  FakeSystemIdentity* identity = SignInFakeIdentity();

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile_);
  AccountInfo account =
      identity_manager->FindExtendedAccountInfoByGaiaId(identity.gaiaId);
  AccountCapabilitiesTestMutator mutator(&account);
  mutator.set_is_subject_to_parental_controls(true);
  signin::UpdateAccountInfoForAccount(identity_manager, account);

  GURL url("https://www.google.com");
  scoped_refptr<HostContentSettingsMap> settings_map =
      ios::HostContentSettingsMapFactory::GetForProfile(profile_);
  settings_map->SetDefaultContentSetting(
      ContentSettingsType::MEDIASTREAM_CAMERA, CONTENT_SETTING_BLOCK);
  settings_map->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::MEDIASTREAM_CAMERA, CONTENT_SETTING_ALLOW);
  fake_web_state_->SetCurrentURL(url);

  EXPECT_EQ(web::PermissionDecisionDeny,
            RequestMediaPermissions(@[ @(web::PermissionCamera) ], url));
  EXPECT_FALSE(browser_web_state_delegate_.last_requested_permissions());
}

// Tests that a media permission request whose `origin` does not match the
// `WebState`'s last committed URL is denied.
TEST_F(AssistantAIMMediatorTest, MediaPermissionRequestDeniedOnOriginMismatch) {
  fake_web_state_->SetCurrentURL(GURL("https://www.google.com"));

  EXPECT_EQ(web::PermissionDecisionDeny,
            RequestMediaPermissions(@[ @(web::PermissionCamera) ],
                                    GURL("https://example.com")));
  EXPECT_FALSE(browser_web_state_delegate_.last_requested_permissions());
}

// Tests that a media permission request ignores a saved domain-level setting
// and falls back to the default prompt when domain-level site permissions are
// disabled.
TEST_F(AssistantAIMMediatorTest,
       MediaPermissionRequestIgnoresSavedDomainSettingWhenDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kDomainLevelSitePermissions);
  GURL url("https://www.google.com");
  fake_web_state_->SetCurrentURL(url);
  ios::HostContentSettingsMapFactory::GetForProfile(profile_)
      ->SetContentSettingDefaultScope(url, url,
                                      ContentSettingsType::MEDIASTREAM_CAMERA,
                                      CONTENT_SETTING_BLOCK);

  EXPECT_EQ(web::PermissionDecisionShowDefaultPrompt,
            RequestMediaPermissions(@[ @(web::PermissionCamera) ], url));
  EXPECT_FALSE(browser_web_state_delegate_.last_requested_permissions());
}

// Tests that a media permission request honors an explicit domain-level block
// when domain-level site permissions are enabled.
TEST_F(AssistantAIMMediatorTest, MediaPermissionRequestHonorsSavedDomainBlock) {
  base::test::ScopedFeatureList feature_list(kDomainLevelSitePermissions);
  GURL url("https://www.google.com");
  fake_web_state_->SetCurrentURL(url);
  ios::HostContentSettingsMapFactory::GetForProfile(profile_)
      ->SetContentSettingDefaultScope(url, url,
                                      ContentSettingsType::MEDIASTREAM_CAMERA,
                                      CONTENT_SETTING_BLOCK);

  EXPECT_EQ(web::PermissionDecisionDeny,
            RequestMediaPermissions(@[ @(web::PermissionCamera) ], url));
  EXPECT_FALSE(browser_web_state_delegate_.last_requested_permissions());
}

// Tests that a media permission request honors an explicit domain-level allow
// when domain-level site permissions are enabled.
TEST_F(AssistantAIMMediatorTest, MediaPermissionRequestHonorsSavedDomainAllow) {
  base::test::ScopedFeatureList feature_list(kDomainLevelSitePermissions);
  GURL url("https://www.google.com");
  fake_web_state_->SetCurrentURL(url);
  ios::HostContentSettingsMapFactory::GetForProfile(profile_)
      ->SetContentSettingDefaultScope(url, url,
                                      ContentSettingsType::MEDIASTREAM_CAMERA,
                                      CONTENT_SETTING_ALLOW);

  EXPECT_EQ(web::PermissionDecisionGrant,
            RequestMediaPermissions(@[ @(web::PermissionCamera) ], url));
  EXPECT_FALSE(browser_web_state_delegate_.last_requested_permissions());
}

// Tests that opening a new WebState via `CRWWebStateDelegate` records a link
// click on the metrics recorder.
TEST_F(AssistantAIMMediatorTest, CreateNewWebStateRecordsLinkClick) {
  id mock_recorder = OCMClassMock([AssistantAIMMetricsRecorder class]);
  mediator_.metricsRecorder = mock_recorder;

  OCMExpect([mock_recorder recordLinkClicked]);

  id<CRWWebStateDelegate> delegate =
      static_cast<id<CRWWebStateDelegate>>(mediator_);
  [delegate webState:fake_web_state_
      createNewWebStateForURL:GURL("https://example.com")
                    openerURL:GURL()
              initiatedByUser:YES];

  EXPECT_OCMOCK_VERIFY(mock_recorder);
  [mock_recorder stopMocking];
}

// Tests that allowed inbound navigations (AIM search, AIM zero-state) do not
// record a link click on the metrics recorder.
TEST_F(AssistantAIMMediatorTest,
       AllowedInboundNavigationsDoNotRecordLinkClick) {
  id mock_recorder = OCMClassMock([AssistantAIMMetricsRecorder class]);
  mediator_.metricsRecorder = mock_recorder;

  OCMReject([mock_recorder recordLinkClicked]);

  id<CRWWebStatePolicyDecider> policy_decider =
      static_cast<id<CRWWebStatePolicyDecider>>(mediator_);

  struct NavigationTestCase {
    GURL url;
    ui::PageTransition transition;
    bool target_frame_is_main;
  };

  const NavigationTestCase test_cases[] = {
      // 1. Standard AIM search URL in main frame.
      {GURL("https://www.google.com/search?udm=50&q=test"),
       ui::PageTransition::PAGE_TRANSITION_LINK,
       /*target_frame_is_main=*/true},
      // 2. AIM zero-state URL in main frame.
      {GURL("https://www.google.com/search?udm=50&sourceid=chrome-mobile&"
            "gsas=4"),
       ui::PageTransition::PAGE_TRANSITION_LINK,
       /*target_frame_is_main=*/true},
  };

  for (const NavigationTestCase& test_case : test_cases) {
    SCOPED_TRACE(test_case.url.spec());
    base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision> future;
    [policy_decider
        shouldAllowRequest:[NSURLRequest
                               requestWithURL:net::NSURLWithGURL(test_case.url)]
               requestInfo:web::WebStatePolicyDecider::RequestInfo(
                               test_case.transition,
                               test_case.target_frame_is_main,
                               /*target_frame_is_cross_origin=*/false,
                               /*target_window_is_cross_origin=*/false,
                               /*is_user_initiated=*/true,
                               /*user_tapped_recently=*/true,
                               /*source_frame_origin=*/std::nullopt)
           decisionHandler:base::CallbackToBlock(future.GetCallback())];
    EXPECT_TRUE(future.Get().ShouldAllowNavigation());
  }

  EXPECT_OCMOCK_VERIFY(mock_recorder);
  [mock_recorder stopMocking];
}

// Tests that initializing the mediator when `CobrowseBrowserAgent` has no
// context leaves the agent's context nil and does not load a URL.
TEST_F(AssistantAIMMediatorTest,
       KeepsContextNilAndDoesNotLoadURLWhenAgentContextIsNil) {
  CobrowseBrowserAgent* agent =
      CobrowseBrowserAgent::FromBrowser(browser_.get());
  agent->SetCobrowseContext(nil);

  std::unique_ptr<web::FakeWebState> fake_web_state =
      CreateConfiguredFakeWebState();
  web::FakeWebState* web_state_ptr = fake_web_state.get();

  AssistantAIMMediator* mediator = [[AssistantAIMMediator alloc]
             initWithWebState:std::move(fake_web_state)
      browserWebStateDelegate:&browser_web_state_delegate_
         cobrowseBrowserAgent:agent
             containerHandler:mock_container_handler_
       contextualTasksService:nullptr
                    URLLoader:url_loader_
        authenticationService:AuthenticationServiceFactory::GetForProfile(
                                  profile_)
       hostContentSettingsMap:ios::HostContentSettingsMapFactory::GetForProfile(
                                  profile_)
                                  .get()
              identityManager:IdentityManagerFactory::GetForProfile(profile_)];
  id consumer = OCMProtocolMock(@protocol(AssistantAIMConsumer));

  mediator.consumer = consumer;

  EXPECT_EQ(agent->GetCobrowseContext(), nil);
  web::FakeNavigationManager* navigation_manager =
      static_cast<web::FakeNavigationManager*>(
          web_state_ptr->GetNavigationManager());
  EXPECT_FALSE(navigation_manager->LoadURLWithParamsWasCalled());

  [mediator disconnect];
}

// Tests that initializing the mediator when `CobrowseBrowserAgent` already has
// a context loads its URL and preserves the context and entrypoint on the
// agent.
TEST_F(AssistantAIMMediatorTest, LoadsExistingContextFromAgentOnInit) {
  CobrowseBrowserAgent* agent =
      CobrowseBrowserAgent::FromBrowser(browser_.get());
  CobrowseContext* initial_context = [CobrowseContext defaultContext];
  initial_context.entrypoint = AssistantAimEntrypoint::kAskAboutCurrentPage;
  agent->SetCobrowseContext(initial_context);

  std::unique_ptr<web::FakeWebState> fake_web_state =
      CreateConfiguredFakeWebState();
  web::FakeWebState* web_state_ptr = fake_web_state.get();

  AssistantAIMMediator* mediator = [[AssistantAIMMediator alloc]
             initWithWebState:std::move(fake_web_state)
      browserWebStateDelegate:&browser_web_state_delegate_
         cobrowseBrowserAgent:agent
             containerHandler:mock_container_handler_
       contextualTasksService:nullptr
                    URLLoader:url_loader_
        authenticationService:AuthenticationServiceFactory::GetForProfile(
                                  profile_)
       hostContentSettingsMap:ios::HostContentSettingsMapFactory::GetForProfile(
                                  profile_)
                                  .get()
              identityManager:IdentityManagerFactory::GetForProfile(profile_)];
  id consumer = OCMProtocolMock(@protocol(AssistantAIMConsumer));

  mediator.consumer = consumer;

  EXPECT_EQ(agent->GetCobrowseContext(), initial_context);
  EXPECT_EQ(agent->GetCobrowseContext().entrypoint,
            AssistantAimEntrypoint::kAskAboutCurrentPage);
  web::FakeNavigationManager* navigation_manager =
      static_cast<web::FakeNavigationManager*>(
          web_state_ptr->GetNavigationManager());
  ASSERT_TRUE(navigation_manager->LoadURLWithParamsWasCalled());
  EXPECT_EQ(navigation_manager->GetLastLoadURLWithParams()->url,
            GURL(kAimZeroStateURL));

  [mediator disconnect];
}

// Tests that intercepting a third-party link in `shouldAllowRequest:`
// terminates the cobrowse session instead of minimizing the container when
// `kEphemeralBottomSheet` is enabled.
TEST_F(AssistantAIMMediatorTest,
       ShouldAllowRequest_ClosesAssistantWhenEphemeralEnabled) {
  base::test::ScopedFeatureList ephemeral_feature_list(kEphemeralBottomSheet);

  [browser_->GetCommandDispatcher()
      startDispatchingToTarget:mock_scene_handler_
                   forProtocol:@protocol(SceneCommands)];
  CobrowseBrowserAgent* agent =
      CobrowseBrowserAgent::FromBrowser(browser_.get());
  agent->SetSessionActive(true);

  [[mock_container_handler_ reject]
      animateAssistantContainerToDetent:AssistantContainerDetent::kMinimized
                               duration:kSheetDetentAnimationDuration
                                  curve:UIViewAnimationCurveEaseInOut];
  ExpectCloseAssistantWithSynchronousDisconnect(
      AssistantAimDismissalReason::kSheetLinkClick);

  id<CRWWebStatePolicyDecider> policy_decider =
      static_cast<id<CRWWebStatePolicyDecider>>(mediator_);
  GURL third_party_url("https://example.com");
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision> future;
  [policy_decider
      shouldAllowRequest:[NSURLRequest
                             requestWithURL:net::NSURLWithGURL(third_party_url)]
             requestInfo:web::WebStatePolicyDecider::RequestInfo(
                             ui::PageTransition::PAGE_TRANSITION_LINK,
                             /*target_frame_is_main=*/true,
                             /*target_frame_is_cross_origin=*/true,
                             /*target_window_is_cross_origin=*/false,
                             /*is_user_initiated=*/true,
                             /*user_tapped_recently=*/true,
                             /*source_frame_origin=*/std::nullopt)
         decisionHandler:base::CallbackToBlock(future.GetCallback())];

  EXPECT_TRUE(future.Get().ShouldCancelNavigation());
  EXPECT_EQ(url_loader_->load_new_tab_call_count, 1);
  EXPECT_EQ(url_loader_->last_params.web_params.url, third_party_url);
  EXPECT_FALSE(agent->IsSessionActive());
  EXPECT_OCMOCK_VERIFY(mock_scene_handler_);
  EXPECT_OCMOCK_VERIFY(mock_container_handler_);
}

// Tests that `createNewWebStateForURL:` terminates the cobrowse session
// instead of minimizing the container when `kEphemeralBottomSheet` is enabled.
TEST_F(AssistantAIMMediatorTest,
       CreateNewWebStateForURL_ClosesAssistantWhenEphemeralEnabled) {
  base::test::ScopedFeatureList ephemeral_feature_list(kEphemeralBottomSheet);

  [browser_->GetCommandDispatcher()
      startDispatchingToTarget:mock_scene_handler_
                   forProtocol:@protocol(SceneCommands)];
  CobrowseBrowserAgent* agent =
      CobrowseBrowserAgent::FromBrowser(browser_.get());
  agent->SetSessionActive(true);

  GURL url("https://example.com");
  ExpectCloseAssistantWithSynchronousDisconnect(
      AssistantAimDismissalReason::kSheetLinkClick);
  [[mock_container_handler_ reject]
      animateAssistantContainerToDetent:AssistantContainerDetent::kMinimized
                               duration:kSheetDetentAnimationDuration
                                  curve:UIViewAnimationCurveEaseInOut];

  id<CRWWebStateDelegate> delegate =
      static_cast<id<CRWWebStateDelegate>>(mediator_);
  web::WebState* result = [delegate webState:fake_web_state_
                     createNewWebStateForURL:url
                                   openerURL:GURL()
                             initiatedByUser:YES];

  EXPECT_EQ(result, nullptr);
  EXPECT_EQ(url_loader_->load_new_tab_call_count, 1);
  EXPECT_EQ(url_loader_->last_params.web_params.url, url);
  EXPECT_TRUE(url_loader_->last_params.web_params.is_renderer_initiated);
  EXPECT_TRUE(ui::PageTransitionTypeIncludingQualifiersIs(
      url_loader_->last_params.web_params.transition_type,
      ui::PAGE_TRANSITION_LINK));
  EXPECT_TRUE(url_loader_->last_params.web_params.referrer.url.is_empty());
  EXPECT_TRUE(url_loader_->last_params.user_initiated);
  EXPECT_FALSE(url_loader_->last_params.in_incognito);
  EXPECT_FALSE(url_loader_->last_params.from_chrome);
  EXPECT_FALSE(agent->IsSessionActive());
  EXPECT_OCMOCK_VERIFY(mock_scene_handler_);
  EXPECT_OCMOCK_VERIFY(mock_container_handler_);
}

// Tests that `CloseWebState()` notifies the delegate to close and handles
// synchronous disconnect without crashing.
TEST_F(AssistantAIMMediatorTest, CloseWebState_RequestsDelegateToClose) {
  web::WebState* web_state = fake_web_state_.get();
  base::WeakPtr<web::WebState> weak_web_state = web_state->GetWeakPtr();
  web::WebStateDelegate* delegate = web_state->GetDelegate();
  ASSERT_TRUE(delegate);
  // Clear `fake_web_state_` before `CloseWebState()` so the `.andDo` block does
  // not capture `this` to release the `raw_ptr` ahead of `-disconnect`.
  fake_web_state_ = nullptr;
  __weak AssistantAIMMediator* weak_mediator = mediator_;

  OCMExpect([mock_delegate_ assistantAIMMediator:mediator_
                       didRequestCloseWithReason:AssistantAimDismissalReason::
                                                     kWebStateClosed])
      .andDo(^(NSInvocation* invocation) {
        [weak_mediator disconnect];
      });

  delegate->CloseWebState(web_state);

  EXPECT_FALSE(weak_web_state);
  EXPECT_EQ(mediator_.loadedURL, GURL());
  EXPECT_OCMOCK_VERIFY(mock_delegate_);
}
