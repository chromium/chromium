// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/browser_view/ui_bundled/browser_coordinator.h"

#import "base/apple/foundation_util.h"
#import "base/functional/callback_helpers.h"
#import "base/logging.h"
#import "base/test/run_until.h"
#import "base/test/scoped_feature_list.h"
#import "components/bookmarks/test/bookmark_test_helpers.h"
#import "components/commerce/core/mock_shopping_service.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/signin/public/identity_manager/account_info.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/sync/service/sync_service_utils.h"
#import "components/sync/test/mock_sync_service.h"
#import "components/test/ios/test_utils.h"
#import "ios/chrome/browser/authentication/signin/reauth/coordinator/signin_reauth_coordinator.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_context_style.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_coordinator.h"
#import "ios/chrome/browser/autocomplete/model/autocomplete_browser_agent.h"
#import "ios/chrome/browser/bookmarks/model/bookmark_model_factory.h"
#import "ios/chrome/browser/browser_content/ui_bundled/browser_content_view_controller.h"
#import "ios/chrome/browser/browser_view/model/browser_view_visibility_notifier_browser_agent.h"
#import "ios/chrome/browser/browser_view/public/browser_view_visibility_state.h"
#import "ios/chrome/browser/browser_view/ui_bundled/browser_coordinator+Testing.h"
#import "ios/chrome/browser/browser_view/ui_bundled/browser_view_controller.h"
#import "ios/chrome/browser/commerce/model/shopping_service_factory.h"
#import "ios/chrome/browser/composebox/coordinator/composebox_coordinator.h"
#import "ios/chrome/browser/composebox/public/composebox_entrypoint.h"
#import "ios/chrome/browser/composebox/public/composebox_focus_params.h"
#import "ios/chrome/browser/discover_feed/model/discover_feed_visibility_browser_agent.h"
#import "ios/chrome/browser/favicon/model/favicon_service_factory.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_favicon_loader_factory.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_large_icon_service_factory.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent.h"
#import "ios/chrome/browser/history/model/history_service_factory.h"
#import "ios/chrome/browser/incognito_reauth/ui_bundled/incognito_reauth_scene_agent.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_control_state.h"
#import "ios/chrome/browser/intents/model/intent_type.h"
#import "ios/chrome/browser/intents/model/intents_donation_helper.h"
#import "ios/chrome/browser/lens/model/lens_browser_agent.h"
#import "ios/chrome/browser/main/model/browser_web_state_list_delegate.h"
#import "ios/chrome/browser/ntp/coordinator/new_tab_page_coordinator.h"
#import "ios/chrome/browser/ntp/model/new_tab_page_tab_helper.h"
#import "ios/chrome/browser/omnibox/model/omnibox_focus/omnibox_focus_browser_agent.h"
#import "ios/chrome/browser/promos_manager/model/constants.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager_factory.h"
#import "ios/chrome/browser/saved_tab_groups/model/tab_group_sync_service_factory.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/segmentation_platform/model/segmentation_platform_service_factory.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_scene_agent.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list_observer.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_opener.h"
#import "ios/chrome/browser/shared/public/commands/browser_coordinator_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/find_in_page_commands.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/help_commands.h"
#import "ios/chrome/browser/shared/public/commands/new_tab_page_commands.h"
#import "ios/chrome/browser/shared/public/commands/primary_account_reauth_commands.h"
#import "ios/chrome/browser/shared/public/commands/reader_mode_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_sign_in_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/commands/voice_search_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/start_surface/ui_bundled/start_surface_recent_tab_browser_agent.h"
#import "ios/chrome/browser/sync/model/sync_error_browser_agent.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/tab_insertion/model/tab_insertion_browser_agent.h"
#import "ios/chrome/browser/tips_manager/model/tips_manager_ios_factory.h"
#import "ios/chrome/browser/url_loading/model/url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_notifier_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_params.h"
#import "ios/chrome/browser/voice/model/voice_search_metrics_constants.h"
#import "ios/chrome/browser/web/model/web_navigation_browser_agent.h"
#import "ios/chrome/browser/web/model/web_state_delegate_browser_agent.h"
#import "ios/chrome/browser/web_state_list/model/web_usage_enabler/web_usage_enabler_browser_agent.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/web_state_observer.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/device_form_factor.h"
#import "url/origin.h"

// Test fixture for BrowserCoordinator testing.
class BrowserCoordinatorTest : public PlatformTest {
 protected:
  explicit BrowserCoordinatorTest(bool off_the_record = false) {
    base_view_controller_ = [[UIViewController alloc] init];
    scene_state_ = [[SceneState alloc] init];

    TestProfileIOS::Builder test_profile_builder;
    test_profile_builder.AddTestingFactory(
        ios::TemplateURLServiceFactory::GetInstance(),
        ios::TemplateURLServiceFactory::GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        IOSChromeFaviconLoaderFactory::GetInstance(),
        IOSChromeFaviconLoaderFactory::GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        IOSChromeLargeIconServiceFactory::GetInstance(),
        IOSChromeLargeIconServiceFactory::GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        ios::FaviconServiceFactory::GetInstance(),
        ios::FaviconServiceFactory::GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        ios::HistoryServiceFactory::GetInstance(),
        ios::HistoryServiceFactory::GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        ios::BookmarkModelFactory::GetInstance(),
        ios::BookmarkModelFactory::GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        segmentation_platform::SegmentationPlatformServiceFactory::
            GetInstance(),
        segmentation_platform::SegmentationPlatformServiceFactory::
            GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        commerce::ShoppingServiceFactory::GetInstance(),
        base::BindOnce(&std::make_unique<commerce::MockShoppingService>));
    test_profile_builder.AddTestingFactory(
        TipsManagerIOSFactory::GetInstance(),
        TipsManagerIOSFactory::GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        SyncServiceFactory::GetInstance(),
        base::BindOnce(&std::make_unique<syncer::MockSyncService>));
    test_profile_builder.AddTestingFactory(
        tab_groups::TabGroupSyncServiceFactory::GetInstance(),
        tab_groups::TabGroupSyncServiceFactory::GetDefaultFactory());
    profile_ =
        profile_manager_.AddProfileWithBuilder(std::move(test_profile_builder));

    ProfileIOS* profile =
        off_the_record ? profile_->GetOffTheRecordProfile() : profile_.get();
    browser_ = std::make_unique<TestBrowser>(
        profile, scene_state_,
        std::make_unique<BrowserWebStateListDelegate>(
            profile,
            BrowserWebStateListDelegate::InsertionPolicy::kAttachTabHelpers,
            BrowserWebStateListDelegate::ActivationPolicy::kDoNothing),
        profile->IsOffTheRecord() ? Browser::Type::kIncognito
                                  : Browser::Type::kRegular);
    UrlLoadingNotifierBrowserAgent::CreateForBrowser(browser_.get());
    UrlLoadingBrowserAgent::CreateForBrowser(browser_.get());
    LensBrowserAgent::CreateForBrowser(browser_.get());
    WebNavigationBrowserAgent::CreateForBrowser(browser_.get());
    WebUsageEnablerBrowserAgent::CreateForBrowser(browser_.get());
    TabInsertionBrowserAgent::CreateForBrowser(browser_.get());
    StartSurfaceRecentTabBrowserAgent::CreateForBrowser(browser_.get());
    WebStateDelegateBrowserAgent::CreateForBrowser(browser_.get());
    SyncErrorBrowserAgent::CreateForBrowser(browser_.get());
    OmniboxFocusBrowserAgent::CreateForBrowser(browser_.get());
    BrowserViewVisibilityNotifierBrowserAgent::CreateForBrowser(browser_.get());
    DiscoverFeedVisibilityBrowserAgent::CreateForBrowser(browser_.get());
    FullscreenBrowserAgent::CreateForBrowser(browser_.get());
    AutocompleteBrowserAgent::CreateForBrowser(browser_.get());

    WebUsageEnablerBrowserAgent* enabler =
        WebUsageEnablerBrowserAgent::FromBrowser(browser_.get());
    enabler->SetWebUsageEnabled(true);

    CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();

    // Set up SceneCommands mock. Because SceneCommands conforms
    // to SettingsCommands, that needs to be mocked and dispatched
    // as well.
    mock_scene_handler_ = OCMProtocolMock(@protocol(SceneCommands));
    id mock_scene_signin_handler =
        OCMProtocolMock(@protocol(SceneSignInCommands));
    id mock_settings_handler = OCMProtocolMock(@protocol(SettingsCommands));
    [dispatcher startDispatchingToTarget:mock_scene_handler_
                             forProtocol:@protocol(SceneCommands)];
    [dispatcher startDispatchingToTarget:mock_scene_signin_handler
                             forProtocol:@protocol(SceneSignInCommands)];
    [dispatcher startDispatchingToTarget:mock_settings_handler
                             forProtocol:@protocol(SettingsCommands)];

    id mock_gemini_handler = OCMProtocolMock(@protocol(GeminiCommands));
    [dispatcher startDispatchingToTarget:mock_gemini_handler
                             forProtocol:@protocol(GeminiCommands)];

    LayoutGuideSceneAgent* layout_guide_scene_agent =
        [[LayoutGuideSceneAgent alloc] init];
    [scene_state_ addAgent:layout_guide_scene_agent];

    IncognitoReauthSceneAgent* reauth_agent =
        [[IncognitoReauthSceneAgent alloc] init];
    [scene_state_ addAgent:reauth_agent];
    [dispatcher startDispatchingToTarget:reauth_agent
                             forProtocol:@protocol(IncognitoReauthCommands)];
  }

  BrowserCoordinator* GetBrowserCoordinator() {
    return [[BrowserCoordinator alloc]
        initWithBaseViewController:base_view_controller_
                           browser:browser_.get()];
  }

  ProfileIOS* GetProfile() { return browser_->GetProfile(); }

  // Creates and inserts a new WebState.
  int InsertWebState() {
    web::WebState::CreateParams params(GetProfile());
    std::unique_ptr<web::WebState> web_state = web::WebState::Create(params);

    int insertion_index = browser_->GetWebStateList()->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate());
    browser_->GetWebStateList()->ActivateWebStateAt(insertion_index);

    return insertion_index;
  }

  // Returns the active WebState.
  web::WebState* GetActiveWebState() {
    return browser_->GetWebStateList()->GetActiveWebState();
  }

  void OpenURL(const GURL& url) {
    web::WebState* web_state = GetActiveWebState();

    UrlLoadingBrowserAgent* urlLoadingBrowserAgent =
        UrlLoadingBrowserAgent::FromBrowser(browser_.get());
    UrlLoadParams urlLoadParams = UrlLoadParams::InCurrentTab(url);
    urlLoadingBrowserAgent->Load(urlLoadParams);

    // Force the WebStateObserver callbacks that simulate a page load.
    NewTabPageTabHelper* ntp_helper =
        NewTabPageTabHelper::FromWebState(web_state);
    web::FakeNavigationContext context;
    context.SetUrl(url);
    context.SetIsSameDocument(false);
    ntp_helper->DidStartNavigation(web_state, &context);
    ntp_helper->PageLoaded(web_state, web::PageLoadCompletionStatus::SUCCESS);
  }

  // Installs a strict `ComposeboxCoordinator` class mock, sets up its
  // `alloc`/`init`/`start`/`stop` expectations, and presents it via
  // `BrowserCoordinatorCommands`. Callers must stop mocking the returned mock.
  ComposeboxCoordinator* PresentMockComposeboxCoordinator(
      BrowserCoordinator* browser_coordinator) {
    ComposeboxCoordinator* composebox_mock =
        OCMStrictClassMock([ComposeboxCoordinator class]);
    OCMExpect([((id)composebox_mock) alloc]).andReturn(composebox_mock);
    OCMExpect([composebox_mock
                  initWithBaseViewController:browser_coordinator.viewController
                                     browser:browser_.get()
                                 focusParams:[OCMArg any]
                     composeboxAnimationBase:[OCMArg any]])
        .andReturn(composebox_mock);
    OCMExpect([composebox_mock start]);
    OCMStub([composebox_mock isPresented]).andReturn(YES);
    OCMExpect([composebox_mock stop]);
    id<BrowserCoordinatorCommands> browser_coordinator_handler =
        HandlerForProtocol(browser_->GetCommandDispatcher(),
                           BrowserCoordinatorCommands);
    [browser_coordinator_handler showComposebox];
    return composebox_mock;
  }

  // Signs in a fake primary account, installs a strict
  // `SigninReauthCoordinator` class mock, and presents it via
  // `PrimaryAccountReauthCommands`. If `out_delegate` is non-null, captures the
  // delegate assigned to the mock. Callers must stop mocking the returned mock.
  SigninReauthCoordinator* PresentMockSigninReauthCoordinator(
      BrowserCoordinator* browser_coordinator,
      ProceduralBlock dismissal_completion,
      __strong id<SigninReauthCoordinatorDelegate>* out_delegate = nullptr) {
    FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
    FakeSystemIdentityManager* system_identity_manager =
        FakeSystemIdentityManager::FromSystemIdentityManager(
            GetApplicationContext()->GetSystemIdentityManager());
    system_identity_manager->AddIdentity(identity);
    AuthenticationServiceFactory::GetForProfile(GetProfile())
        ->SignIn(identity, signin_metrics::AccessPoint::kStartPage);
    CoreAccountInfo account =
        IdentityManagerFactory::GetForProfile(GetProfile())
            ->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);

    SigninReauthCoordinator* reauth_mock =
        OCMStrictClassMock([SigninReauthCoordinator class]);
    OCMExpect([((id)reauth_mock) alloc]).andReturn(reauth_mock);
    OCMExpect([reauth_mock
                  initWithBaseViewController:browser_coordinator.viewController
                                     browser:browser_.get()
                                     account:account
                           reauthAccessPoint:signin_metrics::ReauthAccessPoint::
                                                 kReauthInfoBar])
        .ignoringNonObjectArgs()
        .andReturn(reauth_mock);

    __block id<SigninReauthCoordinatorDelegate> captured_delegate = nil;
    OCMExpect(
        [reauth_mock setDelegate:AssignValueToVariable(captured_delegate)]);
    OCMExpect([reauth_mock start]);

    id<PrimaryAccountReauthCommands> reauth_handler = HandlerForProtocol(
        browser_->GetCommandDispatcher(), PrimaryAccountReauthCommands);
    [reauth_handler
        showPrimaryAccountReauthWithAccessPoint:
            signin_metrics::ReauthAccessPoint::kReauthInfoBar
                            dismissalCompletion:dismissal_completion];
    EXPECT_OCMOCK_VERIFY((id)reauth_mock);
    if (out_delegate) {
      *out_delegate = captured_delegate;
    }
    return reauth_mock;
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<ProfileIOS> profile_;
  UIViewController* base_view_controller_;
  std::unique_ptr<TestBrowser> browser_;
  SceneState* scene_state_;
  id<SceneCommands> mock_scene_handler_;
};

// Tests that BrowserCoordinator properly implements
// the NewTabPageTabHelperDelegate protocol.
TEST_F(BrowserCoordinatorTest, NewTabPageTabHelperDelegate) {
  // This test is wrapped in an @autoreleasepool because some arguments passed
  // to methods on some of the mock objects need to be freed before
  // TestProfileIOS is destroyed. Without the @autoreleasepool the
  // NSInvocation objects which keep these arguments alive aren't destroyed
  // until the parent PlatformTest class itself is destroyed.
  @autoreleasepool {
    BrowserCoordinator* browser_coordinator = GetBrowserCoordinator();
    [browser_coordinator start];

    id mockNTPCoordinator = OCMPartialMock(browser_coordinator.NTPCoordinator);

    // Insert the web_state into the Browser.
    InsertWebState();

    // Open an NTP to start the coordinator.
    OpenURL(GURL("chrome://newtab/"));
    EXPECT_OCMOCK_VERIFY(mockNTPCoordinator);

    // Open a non-NTP page and expect a call to the NTP coordinator.
    [[mockNTPCoordinator expect] didNavigateAwayFromNTP];
    OpenURL(GURL("chrome://version/"));
    EXPECT_OCMOCK_VERIFY(mockNTPCoordinator);

    // Open another NTP and expect a navigation call.
    [[mockNTPCoordinator expect]
        didNavigateToNTPInWebState:GetActiveWebState()];
    OpenURL(GURL("chrome://newtab/"));
    EXPECT_OCMOCK_VERIFY(mockNTPCoordinator);

    [browser_coordinator stop];
  }
}

// Tests that the `-showHomeBackgroundCustomizationPromo` command reports the
// dismissal of the promo to the Promos Manager when the NTP is not active, as
// the promo cannot be displayed.
TEST_F(BrowserCoordinatorTest,
       HomeBackgroundCustomizationPromoIsDismissedWhenNTPIsNotActive) {
  BrowserCoordinator* browser_coordinator = GetBrowserCoordinator();
  [browser_coordinator start];

  PromosManager* profile_promos_manager =
      PromosManagerFactory::GetForProfile(GetProfile());
  profile_promos_manager->ForcedPromoWillBeDisplayed(
      promos_manager::Promo::HomeBackgroundCustomization);

  id<NewTabPageCommands> handler =
      HandlerForProtocol(browser_->GetCommandDispatcher(), NewTabPageCommands);
  [handler showHomeBackgroundCustomizationPromo];

  EXPECT_FALSE(profile_promos_manager->CurrentPromo().has_value());

  [browser_coordinator stop];
}

// Tests that the BrowserCoordinator early returns from
// `overscrollActionRefresh:` if it doesn't have an active web state.
TEST_F(BrowserCoordinatorTest,
       NoCrashOnOverscrollActionsRefreshWithNoActiveWebState) {
  OverscrollActionsController* overscroll_actions_controller;
  BrowserCoordinator* browser_coordinator = GetBrowserCoordinator();
  [browser_coordinator start];

  [browser_coordinator overscrollActionRefresh:overscroll_actions_controller];

  [browser_coordinator stop];
}

// Tests that `closeCurrentTab` asks the user to confirm before closing a tab
// that an actor task is actuating, and closes other tabs right away.
TEST_F(BrowserCoordinatorTest, CloseCurrentTabConfirmsClosingActuatedTab) {
  BrowserCoordinator* browser_coordinator = GetBrowserCoordinator();
  [browser_coordinator start];
  InsertWebState();
  WebStateList* web_state_list = browser_->GetWebStateList();
  ActorTabHelper::CreateForWebState(GetActiveWebState());
  ActorTabHelper* tab_helper =
      ActorTabHelper::FromWebState(GetActiveWebState());
  tab_helper->SetControlState(actor::ActorControlState::kActorControlled);
  id<BrowserCoordinatorCommands> handler = HandlerForProtocol(
      browser_->GetCommandDispatcher(), BrowserCoordinatorCommands);

  // The presentation is stubbed, as the view controller is not in a window.
  id view_controller_mock = OCMPartialMock(browser_coordinator.viewController);
  OCMExpect([view_controller_mock
      presentViewController:[OCMArg isKindOfClass:[UIAlertController class]]
                   animated:YES
                 completion:nil]);
  [handler closeCurrentTab];

  EXPECT_OCMOCK_VERIFY(view_controller_mock);
  EXPECT_EQ(1, web_state_list->count());

  tab_helper->SetControlState(actor::ActorControlState::kInactive);
  [handler closeCurrentTab];

  EXPECT_EQ(0, web_state_list->count());

  [view_controller_mock stopMocking];
  [browser_coordinator stop];
}

// Tests that the BrowserCoordinator early returns from `hideFindUI` if it
// doesn't have an active web state.
TEST_F(BrowserCoordinatorTest, NoCrashOnHideFindUIWithNoActiveWebState) {
  BrowserCoordinator* browser_coordinator = GetBrowserCoordinator();
  [browser_coordinator start];

  id<FindInPageCommands> handler =
      HandlerForProtocol(browser_->GetCommandDispatcher(), FindInPageCommands);
  [handler hideFindUI];

  [browser_coordinator stop];
}

// Tests that the completion callback for
// `showPrimaryAccountReauthWithAccessPoint:dismissalCompletion:` is called
// correctly.
TEST_F(BrowserCoordinatorTest, TestPrimaryAccountReauthCompletion) {
  BrowserCoordinator* browser_coordinator = GetBrowserCoordinator();
  [browser_coordinator start];

  __block bool completion_was_called = false;
  id<SigninReauthCoordinatorDelegate> delegate = nil;
  SigninReauthCoordinator* reauth_mock = PresentMockSigninReauthCoordinator(
      browser_coordinator,
      ^{
        completion_was_called = true;
      },
      &delegate);

  OCMExpect([reauth_mock setDelegate:nil]);
  OCMExpect([reauth_mock stop]);
  [delegate reauthFinishedWithResult:ReauthResult::kInterrupted gaiaID:nullptr];
  EXPECT_TRUE(completion_was_called);

  [browser_coordinator stop];

  EXPECT_OCMOCK_VERIFY((id)reauth_mock);
  [(id)reauth_mock stopMocking];
}

// Tests that the completion callback for
// `showPrimaryAccountReauthWithAccessPoint:dismissalCompletion:` is called
// immediately without starting `SigninReauthCoordinator` when there is no
// primary account.
TEST_F(BrowserCoordinatorTest, TestPrimaryAccountReauthCompletionSignedOut) {
  BrowserCoordinator* browser_coordinator = GetBrowserCoordinator();
  [browser_coordinator start];
  id<PrimaryAccountReauthCommands> handler = HandlerForProtocol(
      browser_->GetCommandDispatcher(), PrimaryAccountReauthCommands);
  SigninReauthCoordinator* reauth_mock =
      OCMStrictClassMock([SigninReauthCoordinator class]);
  OCMReject([((id)reauth_mock) alloc]);

  __block bool completion_was_called = false;
  [handler showPrimaryAccountReauthWithAccessPoint:
               signin_metrics::ReauthAccessPoint::kReauthInfoBar
                               dismissalCompletion:^() {
                                 completion_was_called = true;
                               }];
  EXPECT_TRUE(completion_was_called);

  [browser_coordinator stop];

  EXPECT_OCMOCK_VERIFY((id)reauth_mock);
}

// Tests that `-clearPresentedStateWithCompletion:dismissOmnibox:` stops an
// active `_signinCoordinator`.
TEST_F(BrowserCoordinatorTest, TestClearPresentedStateStopsSigninCoordinator) {
  BrowserCoordinator* browser_coordinator = GetBrowserCoordinator();
  [browser_coordinator start];

  id<PrimaryAccountReauthCommands> reauth_handler = HandlerForProtocol(
      browser_->GetCommandDispatcher(), PrimaryAccountReauthCommands);
  SigninCoordinator* signin_mock =
      OCMStrictClassMock([SigninCoordinator class]);
  OCMExpect(
      [((id)signin_mock)
          addAccountCoordinatorWithBaseViewController:[OCMArg any]
                                              browser:ios::OCM::AnyPointer<
                                                          Browser>()
                                         contextStyle:SigninContextStyle::
                                                          kDefault
                                          accessPoint:
                                              signin_metrics::AccessPoint::
                                                  kAccountConsistencyService
                                       prefilledEmail:@"foo@example.com"
                                 continuationProvider:
                                     ChangeProfileContinuationProvider()])
      .ignoringNonObjectArgs()
      .andReturn(signin_mock);
  OCMExpect([signin_mock setSigninCompletion:[OCMArg any]]);
  OCMExpect([signin_mock start]);

  [reauth_handler showAddAccountWithAccessPoint:signin_metrics::AccessPoint::
                                                    kAccountConsistencyService
                                 prefilledEmail:@"foo@example.com"];
  EXPECT_OCMOCK_VERIFY((id)signin_mock);

  id<BrowserCoordinatorCommands> browser_coordinator_handler =
      HandlerForProtocol(browser_->GetCommandDispatcher(),
                         BrowserCoordinatorCommands);
  OCMExpect([signin_mock stop]).andDo(^(NSInvocation* invocation) {
    // Re-enter `clearPresentedStateWithCompletion:dismissOmnibox:` while
    // `-stop` is running to verify the coordinator is only stopped once.
    [browser_coordinator_handler clearPresentedStateWithCompletion:nil
                                                    dismissOmnibox:YES];
  });
  [browser_coordinator_handler clearPresentedStateWithCompletion:nil
                                                  dismissOmnibox:YES];
  EXPECT_OCMOCK_VERIFY((id)signin_mock);

  [browser_coordinator stop];
  EXPECT_OCMOCK_VERIFY((id)signin_mock);
  [(id)signin_mock stopMocking];
}

// Tests that `-clearPresentedStateWithCompletion:dismissOmnibox:` stops an
// active `_reauthCoordinator` and invokes its dismissal completion.
TEST_F(BrowserCoordinatorTest, TestClearPresentedStateStopsReauthCoordinator) {
  BrowserCoordinator* browser_coordinator = GetBrowserCoordinator();
  [browser_coordinator start];

  __block int completion_count = 0;
  SigninReauthCoordinator* reauth_mock =
      PresentMockSigninReauthCoordinator(browser_coordinator, ^{
        ++completion_count;
      });
  EXPECT_EQ(completion_count, 0);

  id<BrowserCoordinatorCommands> browser_coordinator_handler =
      HandlerForProtocol(browser_->GetCommandDispatcher(),
                         BrowserCoordinatorCommands);
  OCMExpect([reauth_mock setDelegate:nil]);
  OCMExpect([reauth_mock stop]).andDo(^(NSInvocation* invocation) {
    // Re-enter `clearPresentedStateWithCompletion:dismissOmnibox:` while
    // `-stop` is running to verify the coordinator is only stopped once and
    // the dismissal completion is not invoked prematurely.
    [browser_coordinator_handler clearPresentedStateWithCompletion:nil
                                                    dismissOmnibox:YES];
    EXPECT_EQ(completion_count, 0);
  });
  [browser_coordinator_handler clearPresentedStateWithCompletion:nil
                                                  dismissOmnibox:YES];
  EXPECT_EQ(completion_count, 1);
  EXPECT_OCMOCK_VERIFY((id)reauth_mock);

  [browser_coordinator stop];
  EXPECT_EQ(completion_count, 1);
  EXPECT_OCMOCK_VERIFY((id)reauth_mock);
  [(id)reauth_mock stopMocking];
}

// Tests that `ReaderModeCommands` blur overlay methods forward to
// `BrowserContentCoordinator` and update `BrowserContentViewController`.
TEST_F(BrowserCoordinatorTest, ReaderModeBlurOverlayCommandsForwarded) {
  BrowserCoordinator* browser_coordinator = GetBrowserCoordinator();
  [browser_coordinator start];

  BrowserContentViewController* browser_content_view_controller =
      base::apple::ObjCCastStrict<BrowserContentViewController>(
          [browser_coordinator.viewController containerView].nextResponder);
  id<ReaderModeCommands> reader_mode_handler =
      HandlerForProtocol(browser_->GetCommandDispatcher(), ReaderModeCommands);

  [reader_mode_handler showReaderModeBlurOverlay:nil];
  EXPECT_TRUE(
      browser_content_view_controller.readerModeBlurOverlayViewController);

  [reader_mode_handler hideReaderModeBlurOverlay];
  EXPECT_FALSE(
      browser_content_view_controller.readerModeBlurOverlayViewController);

  [browser_coordinator stop];
}

// Tests that showing and hiding the composebox transitions the browser view
// visibility state to `kCoveredByOmniboxPopup` and back to `kVisible`, and that
// `OmniboxFocusBrowserAgent` already reports the omnibox as unfocused when the
// `kVisible` transition notification fires.
TEST_F(BrowserCoordinatorTest, TestComposeboxVisibilityTransitions) {
  BrowserCoordinator* browser_coordinator = GetBrowserCoordinator();
  [browser_coordinator start];

  ComposeboxCoordinator* composebox_mock =
      OCMStrictClassMock([ComposeboxCoordinator class]);
  OCMExpect([((id)composebox_mock) alloc]).andReturn(composebox_mock);
  OCMExpect([composebox_mock
                initWithBaseViewController:browser_coordinator.viewController
                                   browser:browser_.get()
                               focusParams:[OCMArg any]
                   composeboxAnimationBase:[OCMArg any]])
      .andReturn(composebox_mock);
  OCMExpect([composebox_mock start]);
  OCMStub([composebox_mock isPresented]).andReturn(YES);
  OCMStub([composebox_mock isOmniboxFocused]).andReturn(YES);

  __block BrowserViewVisibilityState observed_state =
      BrowserViewVisibilityState::kNotInViewHierarchy;
  __block BOOL omnibox_focused_when_visible = NO;
  OmniboxFocusBrowserAgent* omnibox_focus_agent =
      OmniboxFocusBrowserAgent::FromBrowser(browser_.get());
  base::CallbackListSubscription subscription =
      BrowserViewVisibilityNotifierBrowserAgent::FromBrowser(browser_.get())
          ->RegisterBrowserVisibilityStateChangedCallback(
              base::BindRepeating(^(BrowserViewVisibilityState current_state,
                                    BrowserViewVisibilityState previous_state) {
                observed_state = current_state;
                if (current_state == BrowserViewVisibilityState::kVisible) {
                  omnibox_focused_when_visible =
                      omnibox_focus_agent->IsOmniboxFocused();
                }
              }));

  id<BrowserCoordinatorCommands> handler = HandlerForProtocol(
      browser_->GetCommandDispatcher(), BrowserCoordinatorCommands);
  [handler showComposebox];

  EXPECT_OCMOCK_VERIFY((id)composebox_mock);
  EXPECT_EQ(observed_state, BrowserViewVisibilityState::kCoveredByOmniboxPopup);
  EXPECT_TRUE(omnibox_focus_agent->IsOmniboxFocused());

  __block ProceduralBlock stop_completion = nil;
  OCMExpect([composebox_mock
      stopAnimatedWithCompletion:AssignValueToVariable(stop_completion)]);
  OCMExpect([composebox_mock stop]);

  __block bool hide_completion_called = false;
  [handler hideComposeboxWithCompletion:^{
    hide_completion_called = true;
  }];
  ASSERT_TRUE(base::test::RunUntil(^{
    return stop_completion != nil;
  }));
  stop_completion();

  EXPECT_TRUE(hide_completion_called);
  EXPECT_EQ(observed_state, BrowserViewVisibilityState::kVisible);
  EXPECT_FALSE(omnibox_focused_when_visible);
  EXPECT_FALSE(omnibox_focus_agent->IsOmniboxFocused());

  [browser_coordinator stop];
  EXPECT_OCMOCK_VERIFY((id)composebox_mock);
}

// Tests that `-voiceSearchCoordinator:didRequestEditingQuery:` opens
// `ComposeboxCoordinator` with `ComposeboxEntrypoint::kVoiceSearch`.
TEST_F(BrowserCoordinatorTest,
       TestVoiceSearchDidRequestEditingQueryOpensComposebox) {
  BrowserCoordinator* browser_coordinator = GetBrowserCoordinator();
  [browser_coordinator start];

  ComposeboxCoordinator* composebox_mock =
      OCMStrictClassMock([ComposeboxCoordinator class]);
  OCMExpect([((id)composebox_mock) alloc]).andReturn(composebox_mock);
  OCMExpect(
      [composebox_mock
          initWithBaseViewController:browser_coordinator.viewController
                             browser:browser_.get()
                         focusParams:[OCMArg checkWithBlock:^BOOL(
                                                 ComposeboxFocusParams*
                                                     params) {
                           return params.entrypoint ==
                                      ComposeboxEntrypoint::kVoiceSearch &&
                                  [params.query isEqualToString:@"weather"];
                         }]
             composeboxAnimationBase:[OCMArg any]])
      .andReturn(composebox_mock);
  OCMExpect([composebox_mock start]);
  OCMStub([composebox_mock isPresented]).andReturn(YES);
  OCMExpect([composebox_mock stop]);

  [browser_coordinator voiceSearchCoordinator:nil
                       didRequestEditingQuery:@"weather"];
  [browser_coordinator stop];
  EXPECT_OCMOCK_VERIFY((id)composebox_mock);
  [(id)composebox_mock stopMocking];
}

// Tests that a stale animated dismissal completion from a previously stopped
// `ComposeboxCoordinator` does not stop or clear a newly created replacement
// `ComposeboxCoordinator`.
TEST_F(BrowserCoordinatorTest,
       StaleComposeboxDismissalCompletionDoesNotStopReplacementComposebox) {
  BrowserCoordinator* browser_coordinator = GetBrowserCoordinator();
  [browser_coordinator start];
  base::ScopedClosureRunner stop_browser_coordinator(base::BindOnce(^{
    [browser_coordinator stop];
  }));

  OmniboxFocusBrowserAgent* omnibox_focus_agent =
      OmniboxFocusBrowserAgent::FromBrowser(browser_.get());
  id<BrowserCoordinatorCommands> handler = HandlerForProtocol(
      browser_->GetCommandDispatcher(), BrowserCoordinatorCommands);

  __block ProceduralBlock first_stop_completion = nil;
  __block ProceduralBlock second_stop_completion = nil;
  id first_composebox_class_mock =
      OCMStrictClassMock([ComposeboxCoordinator class]);
  base::ScopedClosureRunner stop_first_mock(base::BindOnce(^{
    [first_composebox_class_mock stopMocking];
  }));
  ComposeboxCoordinator* first_composebox_mock = first_composebox_class_mock;
  OCMExpect([first_composebox_class_mock alloc])
      .andReturn(first_composebox_mock);
  OCMExpect([first_composebox_mock
                initWithBaseViewController:browser_coordinator.viewController
                                   browser:browser_.get()
                               focusParams:[OCMArg any]
                   composeboxAnimationBase:[OCMArg any]])
      .andReturn(first_composebox_mock);
  OCMExpect([first_composebox_mock start]);
  OCMStub([first_composebox_mock isPresented]).andReturn(YES);
  OCMStub([first_composebox_mock isOmniboxFocused]).andReturn(YES);

  [handler showComposebox];
  ASSERT_TRUE(omnibox_focus_agent->IsOmniboxFocused());

  OCMExpect([first_composebox_mock
      stopAnimatedWithCompletion:AssignValueToVariable(first_stop_completion)]);
  OCMExpect([first_composebox_mock
      stopAnimatedWithCompletion:AssignValueToVariable(
                                     second_stop_completion)]);
  OCMExpect([first_composebox_mock stop]);

  [handler hideComposebox];
  [handler hideComposebox];
  ASSERT_TRUE(base::test::RunUntil(^{
    return first_stop_completion != nil && second_stop_completion != nil;
  }));

  // Complete the second dismissal early so `first_composebox_mock` is stopped
  // while `first_stop_completion` is still pending.
  second_stop_completion();
  ASSERT_FALSE(omnibox_focus_agent->IsOmniboxFocused());
  stop_first_mock.RunAndReset();

  id second_composebox_class_mock =
      OCMStrictClassMock([ComposeboxCoordinator class]);
  base::ScopedClosureRunner stop_second_mock(base::BindOnce(^{
    [second_composebox_class_mock stopMocking];
  }));
  ComposeboxCoordinator* second_composebox_mock = second_composebox_class_mock;
  OCMExpect([second_composebox_class_mock alloc])
      .andReturn(second_composebox_mock);
  OCMExpect([second_composebox_mock
                initWithBaseViewController:browser_coordinator.viewController
                                   browser:browser_.get()
                               focusParams:[OCMArg any]
                   composeboxAnimationBase:[OCMArg any]])
      .andReturn(second_composebox_mock);
  OCMExpect([second_composebox_mock start]);
  OCMStub([second_composebox_mock isPresented]).andReturn(YES);
  OCMStub([second_composebox_mock isOmniboxFocused]).andReturn(YES);

  [handler showComposebox];
  ASSERT_TRUE(omnibox_focus_agent->IsOmniboxFocused());

  // Invoking the stale completion from the first coordinator must not reset or
  // stop `second_composebox_mock`.
  first_stop_completion();

  EXPECT_TRUE(omnibox_focus_agent->IsOmniboxFocused());

  OCMExpect([second_composebox_mock stop]);
  stop_browser_coordinator.RunAndReset();
  EXPECT_OCMOCK_VERIFY(first_composebox_class_mock);
  EXPECT_OCMOCK_VERIFY(second_composebox_class_mock);
}

// Tests that `-showComposebox` does not allocate a `ComposeboxCoordinator`
// while `viewController` is already presenting another modal.
TEST_F(BrowserCoordinatorTest, ShowComposeboxIgnoredWhileModalPresented) {
  ScopedKeyWindow scoped_key_window;
  BrowserCoordinator* browser_coordinator = GetBrowserCoordinator();
  [browser_coordinator start];
  base::ScopedClosureRunner stop_browser_coordinator(base::BindOnce(^{
    [browser_coordinator stop];
  }));
  UIViewController* root_view_controller =
      browser_coordinator.viewController.parentViewController;
  ASSERT_NE(root_view_controller, nil);
  UIWindow* key_window = scoped_key_window.Get();
  key_window.rootViewController = root_view_controller;
  base::ScopedClosureRunner clear_root_view_controller(base::BindOnce(^{
    key_window.rootViewController = nil;
  }));

  UIViewController* modal_view_controller = [[UIViewController alloc] init];
  [browser_coordinator.viewController
      presentViewController:modal_view_controller
                   animated:NO
                 completion:nil];
  ASSERT_EQ(browser_coordinator.viewController.presentedViewController,
            modal_view_controller);
  base::ScopedClosureRunner dismiss_modal(base::BindOnce(^{
    [browser_coordinator.viewController dismissViewControllerAnimated:NO
                                                           completion:nil];
  }));

  OmniboxFocusBrowserAgent* omnibox_focus_agent =
      OmniboxFocusBrowserAgent::FromBrowser(browser_.get());
  id composebox_class_mock = OCMStrictClassMock([ComposeboxCoordinator class]);
  OCMReject([composebox_class_mock alloc]);
  base::ScopedClosureRunner stop_mock(base::BindOnce(^{
    [composebox_class_mock stopMocking];
  }));
  id<BrowserCoordinatorCommands> handler = HandlerForProtocol(
      browser_->GetCommandDispatcher(), BrowserCoordinatorCommands);

  [handler showComposebox];

  EXPECT_FALSE(omnibox_focus_agent->IsOmniboxFocused());
  EXPECT_OCMOCK_VERIFY(composebox_class_mock);
}

// Tests that `-startVoiceSearchFromEntryPoint:` donates `kOpenVoiceSearch` for
// regular browsers when `kVoiceSearchEvolutionPhase1` is enabled.
TEST_F(BrowserCoordinatorTest, TestVoiceSearchStartDonatesIntentWhenRegular) {
  base::test::ScopedFeatureList scoped_feature_list(
      kVoiceSearchEvolutionPhase1);
  BrowserCoordinator* browser_coordinator = GetBrowserCoordinator();
  [browser_coordinator start];

  id intent_donation_mock = OCMStrictClassMock([IntentDonationHelper class]);
  OCMExpect([intent_donation_mock donateIntent:IntentType::kOpenVoiceSearch]);

  id<VoiceSearchCommands> voice_search_handler =
      HandlerForProtocol(browser_->GetCommandDispatcher(), VoiceSearchCommands);
  [voice_search_handler
      startVoiceSearchFromEntryPoint:VoiceSearchEntryPoint::kOther];

  [browser_coordinator stop];
  EXPECT_OCMOCK_VERIFY(intent_donation_mock);
  [intent_donation_mock stopMocking];
}

class OffTheRecordBrowserCoordinatorTest : public BrowserCoordinatorTest {
 protected:
  OffTheRecordBrowserCoordinatorTest()
      : BrowserCoordinatorTest(/*off_the_record=*/true) {}
};

// Tests that `-startVoiceSearchFromEntryPoint:` does not donate
// `kOpenVoiceSearch` when the browser is off-the-record.
TEST_F(OffTheRecordBrowserCoordinatorTest,
       TestVoiceSearchStartSkipsIntentDonationWhenOffTheRecord) {
  base::test::ScopedFeatureList scoped_feature_list(
      kVoiceSearchEvolutionPhase1);
  BrowserCoordinator* browser_coordinator = GetBrowserCoordinator();
  [browser_coordinator start];

  id intent_donation_mock = OCMStrictClassMock([IntentDonationHelper class]);
  OCMReject([intent_donation_mock donateIntent:IntentType::kOpenVoiceSearch]);

  id<VoiceSearchCommands> voice_search_handler =
      HandlerForProtocol(browser_->GetCommandDispatcher(), VoiceSearchCommands);
  [voice_search_handler
      startVoiceSearchFromEntryPoint:VoiceSearchEntryPoint::kOther];

  [browser_coordinator stop];
  EXPECT_OCMOCK_VERIFY(intent_donation_mock);
  [intent_donation_mock stopMocking];
}

// Tests that `-stopVoiceSearch` forwards to `_composeboxCoordinator` when
// `kVoiceSearchEvolutionPhase1` is enabled.
TEST_F(BrowserCoordinatorTest,
       TestVoiceSearchStopForwardsToComposeboxWhenPhase1Enabled) {
  base::test::ScopedFeatureList scoped_feature_list(
      kVoiceSearchEvolutionPhase1);
  BrowserCoordinator* browser_coordinator = GetBrowserCoordinator();
  [browser_coordinator start];

  ComposeboxCoordinator* composebox_mock =
      PresentMockComposeboxCoordinator(browser_coordinator);
  OCMExpect([composebox_mock stopVoiceSearch]);

  id<VoiceSearchCommands> voice_search_handler =
      HandlerForProtocol(browser_->GetCommandDispatcher(), VoiceSearchCommands);
  [voice_search_handler stopVoiceSearch];
  [browser_coordinator stop];
  EXPECT_OCMOCK_VERIFY((id)composebox_mock);
  [(id)composebox_mock stopMocking];
}

// Tests that `-stopVoiceSearch` does not forward to `_composeboxCoordinator`
// when `kVoiceSearchEvolutionPhase1` is disabled.
TEST_F(BrowserCoordinatorTest,
       TestVoiceSearchStopDoesNotForwardToComposeboxWhenPhase1Disabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kVoiceSearchEvolutionPhase1);
  BrowserCoordinator* browser_coordinator = GetBrowserCoordinator();
  [browser_coordinator start];

  ComposeboxCoordinator* composebox_mock =
      PresentMockComposeboxCoordinator(browser_coordinator);

  id<VoiceSearchCommands> voice_search_handler =
      HandlerForProtocol(browser_->GetCommandDispatcher(), VoiceSearchCommands);
  [voice_search_handler stopVoiceSearch];
  [browser_coordinator stop];
  EXPECT_OCMOCK_VERIFY((id)composebox_mock);
  [(id)composebox_mock stopMocking];
}

// Tests that `-clearPresentedStateWithCompletion:dismissOmnibox:NO` forwards
// `-stopVoiceSearch` to the composebox when `kVoiceSearchEvolutionPhase1` is
// enabled.
TEST_F(BrowserCoordinatorTest,
       TestClearPresentedStateWithoutDismissingOmniboxStopsComposeboxVoice) {
  base::test::ScopedFeatureList scoped_feature_list(
      kVoiceSearchEvolutionPhase1);
  BrowserCoordinator* browser_coordinator = GetBrowserCoordinator();
  [browser_coordinator start];

  ComposeboxCoordinator* composebox_mock =
      PresentMockComposeboxCoordinator(browser_coordinator);
  OCMStub([composebox_mock hideComposeboxMenu]);
  OCMExpect([composebox_mock stopVoiceSearch]);
  OCMStub([composebox_mock isPresented]).andReturn(YES);

  id<BrowserCoordinatorCommands> browser_coordinator_handler =
      HandlerForProtocol(browser_->GetCommandDispatcher(),
                         BrowserCoordinatorCommands);
  [browser_coordinator_handler clearPresentedStateWithCompletion:nil
                                                  dismissOmnibox:NO];
  [browser_coordinator stop];
  EXPECT_OCMOCK_VERIFY((id)composebox_mock);
  [(id)composebox_mock stopMocking];
}

// Tests that `-clearPresentedStateWithCompletion:dismissOmnibox:NO` does not
// forward `-stopVoiceSearch` to the composebox when
// `kVoiceSearchEvolutionPhase1` is disabled.
TEST_F(BrowserCoordinatorTest,
       TestClearPresentedStateWithoutDismissingOmniboxSkipsVoiceWhenDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kVoiceSearchEvolutionPhase1);
  BrowserCoordinator* browser_coordinator = GetBrowserCoordinator();
  [browser_coordinator start];

  ComposeboxCoordinator* composebox_mock =
      PresentMockComposeboxCoordinator(browser_coordinator);
  OCMStub([composebox_mock hideComposeboxMenu]);
  OCMStub([composebox_mock isPresented]).andReturn(YES);

  id<BrowserCoordinatorCommands> browser_coordinator_handler =
      HandlerForProtocol(browser_->GetCommandDispatcher(),
                         BrowserCoordinatorCommands);
  [browser_coordinator_handler clearPresentedStateWithCompletion:nil
                                                  dismissOmnibox:NO];
  [browser_coordinator stop];
  EXPECT_OCMOCK_VERIFY((id)composebox_mock);
  [(id)composebox_mock stopMocking];
}
