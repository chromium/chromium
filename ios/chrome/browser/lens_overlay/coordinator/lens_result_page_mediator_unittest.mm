// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/lens_overlay/coordinator/lens_result_page_mediator.h"

#import <optional>

#import "base/functional/callback_helpers.h"
#import "base/memory/raw_ptr.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "components/sync/test/test_sync_service.h"
#import "components/variations/scoped_variations_ids_provider.h"
#import "components/variations/variations_ids_provider.h"
#import "ios/chrome/browser/lens_overlay/coordinator/lens_result_page_mediator_delegate.h"
#import "ios/chrome/browser/lens_overlay/ui/lens_overlay_bottom_sheet_presentation_commands.h"
#import "ios/chrome/browser/lens_overlay/ui/lens_result_page_consumer.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/navigation/web_state_policy_decider.h"
#import "ios/web/public/navigation/web_state_policy_decider_bridge.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/fakes/fake_web_state_delegate.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/web_state_delegate_bridge.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/mojom/window_open_disposition.mojom-shared.h"
#import "url/gurl.h"

@interface FakeLensResultPageMediatorDelegate
    : NSObject <LensResultPageMediatorDelegate>
// Whether an open URL in new tab was issued.
@property(nonatomic, assign) BOOL openInNewTabRequested;
@end

@implementation FakeLensResultPageMediatorDelegate

- (void)lensResultPageWebStateDestroyed {
  // NO-OP
}

- (void)lensResultPageDidChangeActiveWebState:(web::WebState*)webState {
  // NO-OP
}

- (void)lensResultPageMediator:(LensResultPageMediator*)mediator
       didOpenNewTabFromSource:(lens::LensOverlayNewTabSource)newTabSource {
  // NO-OP
}

- (void)lensResultPageOpenURLInNewTabRequested:(GURL)URL {
  _openInNewTabRequested = YES;
}

- (void)lensResultPageWebStateShown {
  // NO-OP
}

- (void)lensResultPageWebViewDidSwipeWithDirection:
    (UISwipeGestureRecognizerDirection)direction {
  // NO-OP
}

@end

@interface LensResultPageMediator (Testing)
- (std::unique_ptr<web::WebState>)detachWebState;
- (void)attachWebState:(std::unique_ptr<web::WebState>)webState;
@end

namespace {

// Name and value of a HTTP header provided by Lens.
NSString* const kLensHeaderName = @"X-Lens-Capabilities";
NSString* const kLensHeaderValue = @"<lens capabilities>";

class LensResultPageMediatorTest : public PlatformTest {
 public:
  LensResultPageMediatorTest() {
    // AuthenticationService in required in AttachTabHelpers.
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    profile_ = std::move(builder).Build();

    web::WebState::CreateParams params(profile_.get());
    mediator_ = [[LensResultPageMediator alloc]
         initWithWebStateParams:params
        browserWebStateDelegate:&browser_web_state_delegate_
                   webStateList:nil
                    isIncognito:NO];

    mock_consumer_ =
        [OCMockObject niceMockForProtocol:@protocol(LensResultPageConsumer)];
    mock_application_handler_ =
        [OCMockObject mockForProtocol:@protocol(SceneCommands)];
    fake_delegate_ = [[FakeLensResultPageMediatorDelegate alloc] init];
    mediator_.delegate = fake_delegate_;
    mediator_.consumer = mock_consumer_;
    mediator_.sceneHandler = mock_application_handler_;
  }

  ~LensResultPageMediatorTest() override {
    browser_web_state_delegate_.ClearLastProxyAuthenticationRequest();
    fake_web_state_ = nullptr;
    [mediator_ disconnect];
    PlatformTest::TearDown();
  }

  // Tests whether the navigation is allowed by the policy provider.
  [[nodiscard]] bool TestShouldAllowRequest(NSString* url_string,
                                            bool target_frame_is_main,
                                            bool is_user_initiated = true) {
    NSURL* url = [NSURL URLWithString:url_string];
    const web::WebStatePolicyDecider::RequestInfo request_info(
        ui::PageTransition::PAGE_TRANSITION_LINK, target_frame_is_main,
        /*target_frame_is_cross_origin=*/false,
        /*target_window_is_cross_origin=*/false, is_user_initiated,
        /*user_tapped_recently=*/false,
        /*source_frame_origin=*/std::nullopt);
    __block bool callback_called = false;
    __block web::WebStatePolicyDecider::PolicyDecision policy_decision =
        web::WebStatePolicyDecider::PolicyDecision::Allow();
    auto callback = ^(web::WebStatePolicyDecider::PolicyDecision decision) {
      policy_decision = decision;
      callback_called = true;
    };

    if ([mediator_ conformsToProtocol:@protocol(CRWWebStatePolicyDecider)]) {
      id<CRWWebStatePolicyDecider> policy_decider =
          static_cast<id<CRWWebStatePolicyDecider>>(mediator_);
      [policy_decider shouldAllowRequest:[NSURLRequest requestWithURL:url]
                             requestInfo:request_info
                         decisionHandler:std::move(callback)];
    }
    base::RunLoop().RunUntilIdle();
    EXPECT_TRUE(callback_called);
    return policy_decision.ShouldAllowNavigation();
  }

  // Replaces the web state from LensResultPageMediator with a fake one.
  void AttachFakeWebState() {
    auto web_state = std::make_unique<web::FakeWebState>();
    web_state->SetBrowserState(profile_.get());
    web_state->SetIsRealized(true);
    web_state->SetWebFramesManager(
        web::ContentWorld::kAllContentWorlds,
        std::make_unique<web::FakeWebFramesManager>());
    web_state->SetWebFramesManager(
        web::ContentWorld::kPageContentWorld,
        std::make_unique<web::FakeWebFramesManager>());
    web_state->SetWebFramesManager(
        web::ContentWorld::kIsolatedWorld,
        std::make_unique<web::FakeWebFramesManager>());
    web_state->SetNavigationManager(
        std::make_unique<web::FakeNavigationManager>());
    fake_web_state_ = web_state.get();
    [mediator_ detachWebState];
    [mediator_ attachWebState:std::move(web_state)];
  }

  // Returns the fake navigation manager from the fake web state.
  web::FakeNavigationManager* GetFakeNavigationManager() {
    return static_cast<web::FakeNavigationManager*>(
        fake_web_state_->GetNavigationManager());
  }

 protected:
  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_{
      variations::VariationsIdsProvider::Mode::kUseSignedInState};

  LensResultPageMediator* mediator_;
  std::unique_ptr<TestProfileIOS> profile_;
  web::FakeWebStateDelegate browser_web_state_delegate_;
  OCMockObject<LensResultPageConsumer>* mock_consumer_;
  OCMockObject<SceneCommands>* mock_application_handler_;
  FakeLensResultPageMediatorDelegate* fake_delegate_;

  // Call `AttachFakeWebState()` to use `fake_web_state_`.
  raw_ptr<web::FakeWebState> fake_web_state_ = nullptr;
};

// Tests that the mediator starts a navigation when loadResultsURL is called.
TEST_F(LensResultPageMediatorTest, ShouldStartNavigationWhenLoadingResultsURL) {
  ASSERT_EQ(
      variations::VariationsIdsProvider::ForceIdsResult::SUCCESS,
      variations::VariationsIdsProvider::GetInstance()
          ->ForceVariationIdsForTesting(
              /*variation_ids=*/{"100"}, /*command_line_variation_ids=*/""));
  AttachFakeWebState();
  GURL result_url = GURL("https://www.google.com");
  NSDictionary<NSString*, NSString*>* http_headers =
      @{@"X-Lens-Capabilities" : @"<lens capabilities>"};

  // Expect that the light mode query param is added to the URL.
  [mediator_ setIsDarkMode:NO];
  [mediator_ loadResultsURL:result_url httpHeaders:http_headers];
  GURL light_mode_url = GURL("https://www.google.com?cs=0");
  EXPECT_TRUE(GetFakeNavigationManager()->LoadURLWithParamsWasCalled());
  std::optional<web::NavigationManager::WebLoadParams> load_params =
      GetFakeNavigationManager()->GetLastLoadURLWithParams();
  ASSERT_TRUE(load_params.has_value());
  EXPECT_EQ(load_params->url, light_mode_url);
  // Expect that the client data header is added to the request.
  ASSERT_TRUE([load_params->extra_headers objectForKey:@"X-Client-Data"]);
  ASSERT_EQ([load_params->extra_headers objectForKey:@"X-Lens-Capabilities"],
            @"<lens capabilities>");

  // Expect that the dark mode query param is added to the URL.
  [mediator_ setIsDarkMode:YES];
  [mediator_ loadResultsURL:result_url httpHeaders:http_headers];
  GURL dark_mode_url = GURL("https://www.google.com?cs=1");
  EXPECT_TRUE(GetFakeNavigationManager()->LoadURLWithParamsWasCalled());
  load_params = GetFakeNavigationManager()->GetLastLoadURLWithParams();
  ASSERT_TRUE(load_params.has_value());
  EXPECT_EQ(load_params->url, dark_mode_url);
  // Expect that the client data header is added to the request.
  ASSERT_TRUE([load_params->extra_headers objectForKey:@"X-Client-Data"]);
  ASSERT_EQ([load_params->extra_headers objectForKey:@"X-Lens-Capabilities"],
            @"<lens capabilities>");
}

// Tests that web navigation to google properties without lns_surface=4 is not
// allowed.
TEST_F(LensResultPageMediatorTest, ShouldNotAllowGeneralGoogleNavigation) {
  EXPECT_FALSE(fake_delegate_.openInNewTabRequested);
  EXPECT_FALSE(TestShouldAllowRequest(@"https://www.google.com",
                                      /*target_frame_is_main=*/true));
  EXPECT_TRUE(fake_delegate_.openInNewTabRequested);
}

// Tests that web navigation to some google properties with lns_surface=4 is not
// allowed.
TEST_F(LensResultPageMediatorTest, ShouldNotAllowGoogleExceptions) {
  EXPECT_FALSE(fake_delegate_.openInNewTabRequested);
  EXPECT_FALSE(TestShouldAllowRequest(
      @"https://www.google.com/travel/flights?lns_surface=4",
      /*target_frame_is_main=*/true));
  EXPECT_TRUE(fake_delegate_.openInNewTabRequested);
  fake_delegate_.openInNewTabRequested = NO;

  EXPECT_FALSE(
      TestShouldAllowRequest(@"https://www.google.com/finance?lns_surface=4",
                             /*target_frame_is_main=*/true));
  EXPECT_TRUE(fake_delegate_.openInNewTabRequested);
  fake_delegate_.openInNewTabRequested = NO;

  EXPECT_FALSE(
      TestShouldAllowRequest(@"https://www.google.com?lns_surface=4&udm=28",
                             /*target_frame_is_main=*/true));
  EXPECT_TRUE(fake_delegate_.openInNewTabRequested);
  fake_delegate_.openInNewTabRequested = NO;
}

// Tests that web navigation to google properties with lns_surface=4 is allowed.
TEST_F(LensResultPageMediatorTest, ShouldAllowLensGoogleNavigation) {
  EXPECT_TRUE(TestShouldAllowRequest(@"https://www.google.com?lns_surface=4",
                                     /*target_frame_is_main=*/true));
}

// Tests that the Lens surface query parameter must match exactly for the
// navigation to be allowed.
TEST_F(LensResultPageMediatorTest, ShouldRequireExactLensSurfaceQueryParam) {
  EXPECT_TRUE(
      TestShouldAllowRequest(@"https://www.google.com?q=a&lns_surface=4",
                             /*target_frame_is_main=*/true));
  EXPECT_FALSE(fake_delegate_.openInNewTabRequested);

  NSArray<NSString*>* urls = @[
    // Other value starting with the expected one.
    @"https://www.google.com?lns_surface=45",
    // Expected string inside of another query parameter.
    @"https://www.google.com?q=lns_surface=4",
    @"https://www.google.com?other_lns_surface=4",
    // Expected string in the path or in the fragment.
    @"https://www.google.com/lns_surface=4",
    @"https://www.google.com#lns_surface=4",
  ];
  for (NSString* url in urls) {
    SCOPED_TRACE(base::SysNSStringToUTF8(url));
    fake_delegate_.openInNewTabRequested = NO;
    EXPECT_FALSE(TestShouldAllowRequest(url, /*target_frame_is_main=*/true));
    EXPECT_TRUE(fake_delegate_.openInNewTabRequested);
  }
}

// Tests that the Lens HTTP headers are only added to secure requests to Google.
TEST_F(LensResultPageMediatorTest, ShouldOnlyAddLensHeadersToSecureGoogleURL) {
  AttachFakeWebState();
  NSDictionary<NSString*, NSString*>* http_headers =
      @{kLensHeaderName : kLensHeaderValue};

  [mediator_ loadResultsURL:GURL("https://www.google.com/search?q=test")
                httpHeaders:http_headers];
  std::optional<web::NavigationManager::WebLoadParams> load_params =
      GetFakeNavigationManager()->GetLastLoadURLWithParams();
  ASSERT_TRUE(load_params.has_value());
  EXPECT_NSEQ(load_params->extra_headers[kLensHeaderName], kLensHeaderValue);

  // Not a secure connection.
  [mediator_ loadResultsURL:GURL("http://www.google.com/search?q=test")
                httpHeaders:http_headers];
  load_params = GetFakeNavigationManager()->GetLastLoadURLWithParams();
  ASSERT_TRUE(load_params.has_value());
  EXPECT_EQ(load_params->url.scheme(), "http");
  EXPECT_FALSE(load_params->extra_headers[kLensHeaderName]);

  // Not a Google URL.
  [mediator_ loadResultsURL:GURL("https://www.chromium.org/search?q=test")
                httpHeaders:http_headers];
  load_params = GetFakeNavigationManager()->GetLastLoadURLWithParams();
  ASSERT_TRUE(load_params.has_value());
  EXPECT_EQ(load_params->url.host(), "www.chromium.org");
  EXPECT_FALSE(load_params->extra_headers[kLensHeaderName]);
}

// Tests that a navigation is reloaded with the Lens HTTP headers only when it
// is a secure request to Google.
TEST_F(LensResultPageMediatorTest,
       ShouldOnlyReloadSecureNavigationWithHeaders) {
  AttachFakeWebState();
  [mediator_ loadResultsURL:GURL("https://www.google.com/search?q=test")
                httpHeaders:@{kLensHeaderName : kLensHeaderValue}];

  // The secure navigation is cancelled and loaded again with the headers.
  EXPECT_FALSE(
      TestShouldAllowRequest(@"https://www.google.com/search?lns_surface=4",
                             /*target_frame_is_main=*/true));
  std::optional<web::NavigationManager::WebLoadParams> load_params =
      GetFakeNavigationManager()->GetLastLoadURLWithParams();
  ASSERT_TRUE(load_params.has_value());
  EXPECT_EQ(load_params->url,
            GURL("https://www.google.com/search?lns_surface=4&cs=0"));
  EXPECT_NSEQ(load_params->extra_headers[kLensHeaderName], kLensHeaderValue);

  // The navigation that is not secure continues without the headers.
  EXPECT_TRUE(
      TestShouldAllowRequest(@"http://www.google.com/search?lns_surface=4",
                             /*target_frame_is_main=*/true));
  load_params = GetFakeNavigationManager()->GetLastLoadURLWithParams();
  ASSERT_TRUE(load_params.has_value());
  EXPECT_EQ(load_params->url,
            GURL("https://www.google.com/search?lns_surface=4&cs=0"));
  EXPECT_FALSE(fake_delegate_.openInNewTabRequested);
}

// Tests that other navigation is not allowed but opens a new tab.
TEST_F(LensResultPageMediatorTest, ShouldOpenOtherNavigationInNewTab) {
  EXPECT_FALSE(fake_delegate_.openInNewTabRequested);
  EXPECT_FALSE(TestShouldAllowRequest(@"https://www.chromium.com",
                                      /*target_frame_is_main=*/true));
  EXPECT_TRUE(fake_delegate_.openInNewTabRequested);
}

// Tests that navigation to non-HTTP/HTTPS URLs (such as chrome://) is not
// allowed and does not open in a new tab.
TEST_F(LensResultPageMediatorTest,
       ShouldNotOpenNonHTTPOrHTTPSNavigationInNewTab) {
  EXPECT_FALSE(fake_delegate_.openInNewTabRequested);
  EXPECT_FALSE(TestShouldAllowRequest(@"chrome://policy",
                                      /*target_frame_is_main=*/true));
  EXPECT_FALSE(fake_delegate_.openInNewTabRequested);

  EXPECT_FALSE(TestShouldAllowRequest(@"chrome://flags",
                                      /*target_frame_is_main=*/true));
  EXPECT_FALSE(fake_delegate_.openInNewTabRequested);
}

// Tests that opening a new web state for non-HTTP/HTTPS URLs does not request
// opening in a new tab.
TEST_F(LensResultPageMediatorTest,
       ShouldNotOpenNonHTTPOrHTTPSInNewTabFromPopup) {
  AttachFakeWebState();
  id<CRWWebStateDelegate> web_state_delegate =
      static_cast<id<CRWWebStateDelegate>>(mediator_);

  EXPECT_FALSE(fake_delegate_.openInNewTabRequested);
  web::WebState* new_web_state =
      [web_state_delegate webState:fake_web_state_
           createNewWebStateForURL:GURL("chrome://policy")
                         openerURL:GURL("https://www.google.com")
                   initiatedByUser:YES];
  EXPECT_EQ(new_web_state, nullptr);
  EXPECT_FALSE(fake_delegate_.openInNewTabRequested);

  new_web_state = [web_state_delegate webState:fake_web_state_
                       createNewWebStateForURL:GURL("https://www.chromium.org")
                                     openerURL:GURL("https://www.google.com")
                               initiatedByUser:YES];
  EXPECT_EQ(new_web_state, nullptr);
  EXPECT_TRUE(fake_delegate_.openInNewTabRequested);
}

// Tests that openURLWithParams: with kNewForegroundTab invokes
// lensResultPageOpenURLInNewTabRequested: on the delegate and does not crash.
TEST_F(LensResultPageMediatorTest, ShouldOpenURLInNewTabForNewForegroundTab) {
  AttachFakeWebState();
  id<CRWWebStateDelegate> web_state_delegate =
      static_cast<id<CRWWebStateDelegate>>(mediator_);

  EXPECT_FALSE(fake_delegate_.openInNewTabRequested);
  web::WebState::OpenURLParams params(
      GURL("https://www.chromium.org"), web::Referrer(),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui::PAGE_TRANSITION_LINK, false);
  web::WebState* new_web_state = [web_state_delegate webState:fake_web_state_
                                            openURLWithParams:params];
  EXPECT_EQ(new_web_state, nullptr);
  EXPECT_TRUE(fake_delegate_.openInNewTabRequested);

  // Non-HTTP/HTTPS URLs should not open in a new tab.
  fake_delegate_.openInNewTabRequested = NO;
  web::WebState::OpenURLParams non_http_params(
      GURL("chrome://policy"), web::Referrer(),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui::PAGE_TRANSITION_LINK, false);
  new_web_state = [web_state_delegate webState:fake_web_state_
                             openURLWithParams:non_http_params];
  EXPECT_EQ(new_web_state, nullptr);
  EXPECT_FALSE(fake_delegate_.openInNewTabRequested);
}

// Tests that any navigation that's not on main frame is allowed.
TEST_F(LensResultPageMediatorTest, ShouldAllowAnyNavigationNotInMainFrame) {
  EXPECT_TRUE(TestShouldAllowRequest(@"https://www.chromium.com",
                                     /*target_frame_is_main=*/false));
  EXPECT_TRUE(TestShouldAllowRequest(@"https://www.google.com",
                                     /*target_frame_is_main=*/false));
}

// Tests that subframe navigations to AI-Mode SRP URLs are allowed in-frame
// without opening a new tab.
TEST_F(LensResultPageMediatorTest, ShouldAllowAIMSRPNavigationInSubframe) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kLensLoadAIMInLensResultPage);
  NSArray<NSString*>* urls = @[
    @"https://www.google.com/search?udm=50",
    @"https://www.google.com/search?udm=50&vsrid=123",
  ];

  for (NSString* url in urls) {
    SCOPED_TRACE(base::SysNSStringToUTF8(url));
    fake_delegate_.openInNewTabRequested = NO;

    bool allowed = TestShouldAllowRequest(url, /*target_frame_is_main=*/false,
                                          /*is_user_initiated=*/false);

    EXPECT_TRUE(allowed);
    EXPECT_FALSE(fake_delegate_.openInNewTabRequested);
  }
}

// Tests that main-frame navigations to AI-Mode SRP URLs are cancelled and
// opened in a new tab when `kLensLoadAIMInLensResultPage` is disabled.
TEST_F(LensResultPageMediatorTest,
       ShouldOpenAIMSRPNavigationInNewTabForMainFrame) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kLensLoadAIMInLensResultPage);

  bool allowed = TestShouldAllowRequest(
      @"https://www.google.com/search?udm=50&vsrid=123",
      /*target_frame_is_main=*/true, /*is_user_initiated=*/true);

  EXPECT_FALSE(allowed);
  EXPECT_TRUE(fake_delegate_.openInNewTabRequested);
}

// Tests that search bar is reshown when navigating away from AIM overlay
// via a new document (non-same-document) navigation such as a region search.
TEST_F(LensResultPageMediatorTest,
       ShouldReshowSearchBarOnNewNavigationFromAIMOverlay) {
  AttachFakeWebState();
  id mock_bottom_sheet_commands = [OCMockObject
      mockForProtocol:@protocol(LensOverlayBottomSheetPresentationCommands)];
  mediator_.bottomSheetCommands = mock_bottom_sheet_commands;

  // Simulate navigation to AIM overlay (same-document with aimos=1).
  web::FakeNavigationContext aim_context;
  aim_context.SetUrl(GURL(
      "https://www.google.com/search?q=test&lns_surface=4&vsrid=1#aimos=1"));
  aim_context.SetIsSameDocument(YES);

  [[mock_bottom_sheet_commands expect] requestMaximizeBottomSheet];
  [[mock_bottom_sheet_commands expect] hideSearchBar];

  fake_web_state_->OnNavigationStarted(&aim_context);
  EXPECT_OCMOCK_VERIFY(mock_bottom_sheet_commands);

  // Simulate followup region search navigation (new document to region SRP
  // URL).
  web::FakeNavigationContext region_search_context;
  region_search_context.SetUrl(
      GURL("https://www.google.com/search?q=region&lns_surface=4"));
  region_search_context.SetIsSameDocument(NO);

  [[mock_bottom_sheet_commands expect] showSearchBar];

  fake_web_state_->OnNavigationStarted(&region_search_context);
  EXPECT_OCMOCK_VERIFY(mock_bottom_sheet_commands);
}

// Test that proxy auth challenges are forwarded to the browser
// `WebStateDelegate`.
TEST_F(LensResultPageMediatorTest, ForwardsProxyAuthToBrowserWebStateDelegate) {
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

    AttachFakeWebState();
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

// Tests that `-disconnect` clears `_browserWebStateDelegate` so destroying the
// delegate before the mediator does not leave a dangling pointer.
TEST_F(LensResultPageMediatorTest, DisconnectClearsBrowserWebStateDelegate) {
  auto browser_delegate = std::make_unique<web::FakeWebStateDelegate>();
  web::WebState::CreateParams params(profile_.get());
  LensResultPageMediator* local_mediator = [[LensResultPageMediator alloc]
       initWithWebStateParams:params
      browserWebStateDelegate:browser_delegate.get()
                 webStateList:nil
                  isIncognito:NO];

  [local_mediator disconnect];
  browser_delegate.reset();

  EXPECT_EQ(local_mediator.webState, nullptr);
  local_mediator = nil;
}

}  // namespace
