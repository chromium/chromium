// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/ntp/coordinator/new_tab_page_coordinator.h"

#import "base/memory/raw_ptr.h"
#import "base/strings/string_number_conversions.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/metrics/user_action_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "base/values.h"
#import "components/commerce/core/mock_shopping_service.h"
#import "components/policy/core/common/policy_pref_names.h"
#import "components/sync/test/test_sync_service.h"
#import "components/sync_preferences/testing_pref_service_syncable.h"
#import "components/variations/scoped_variations_ids_provider.h"
#import "ios/chrome/app/app_startup_parameters.h"
#import "ios/chrome/browser/aim/model/ios_chrome_aim_eligibility_service_factory.h"
#import "ios/chrome/browser/aim/model/mock_ios_chrome_aim_eligibility_service.h"
#import "ios/chrome/browser/bookmarks/model/bookmark_model_factory.h"
#import "ios/chrome/browser/browser_view/model/browser_view_visibility_notifier_browser_agent.h"
#import "ios/chrome/browser/browser_view/public/browser_view_visibility_state.h"
#import "ios/chrome/browser/commerce/model/shopping_service_factory.h"
#import "ios/chrome/browser/content_suggestions/coordinator/content_suggestions_coordinator.h"
#import "ios/chrome/browser/content_suggestions/coordinator/content_suggestions_mediator.h"
#import "ios/chrome/browser/content_suggestions/most_visited_tiles/ui/most_visited_item.h"
#import "ios/chrome/browser/content_suggestions/shortcuts/ui/shortcuts_action_item.h"
#import "ios/chrome/browser/content_suggestions/ui/content_suggestions_view_controller.h"
#import "ios/chrome/browser/discover_feed/model/discover_feed_service_factory.h"
#import "ios/chrome/browser/discover_feed/model/discover_feed_visibility_browser_agent.h"
#import "ios/chrome/browser/discover_feed/model/discover_feed_visibility_metrics.h"
#import "ios/chrome/browser/discover_feed/model/discover_feed_visibility_observer.h"
#import "ios/chrome/browser/discover_feed/model/feed_constants.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_large_icon_service_factory.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent.h"
#import "ios/chrome/browser/history/model/history_service_factory.h"
#import "ios/chrome/browser/metrics/model/activity_reporter.h"
#import "ios/chrome/browser/ntp/coordinator/new_tab_page_component_factory.h"
#import "ios/chrome/browser/ntp/coordinator/new_tab_page_coordinator+Testing.h"
#import "ios/chrome/browser/ntp/coordinator/new_tab_page_mediator.h"
#import "ios/chrome/browser/ntp/model/new_tab_page_tab_helper.h"
#import "ios/chrome/browser/ntp/public/new_tab_page_actions_delegate.h"
#import "ios/chrome/browser/ntp/public/new_tab_page_constants.h"
#import "ios/chrome/browser/ntp/public/new_tab_page_controller_delegate.h"
#import "ios/chrome/browser/ntp/public/new_tab_page_feature.h"
#import "ios/chrome/browser/ntp/shared/metrics/home_metrics.h"
#import "ios/chrome/browser/ntp/shared/metrics/new_tab_page_metrics_constants.h"
#import "ios/chrome/browser/ntp/shared/metrics/new_tab_page_metrics_recorder.h"
#import "ios/chrome/browser/ntp/ui/feed_wrapper_view_controller.h"
#import "ios/chrome/browser/ntp/ui/incognito/incognito_view_controller.h"
#import "ios/chrome/browser/ntp/ui/new_tab_page_header_view.h"
#import "ios/chrome/browser/ntp/ui/new_tab_page_shortcuts_handler.h"
#import "ios/chrome/browser/ntp/ui/new_tab_page_view_controller.h"
#import "ios/chrome/browser/omnibox/model/omnibox_focus/omnibox_focus_browser_agent.h"
#import "ios/chrome/browser/omnibox/model/omnibox_focus/omnibox_state_provider.h"
#import "ios/chrome/browser/policy/model/policy_util.h"
#import "ios/chrome/browser/safety_check/model/ios_chrome_safety_check_manager_factory.h"
#import "ios/chrome/browser/saved_tab_groups/model/tab_group_sync_service_factory.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/segmentation_platform/model/segmentation_platform_service_factory.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_scene_agent.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_controller.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_opener.h"
#import "ios/chrome/browser/shared/public/commands/browser_coordinator_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/contextual_default_browser_promo_commands.h"
#import "ios/chrome/browser/shared/public/commands/drive_file_picker_commands.h"
#import "ios/chrome/browser/shared/public/commands/help_commands.h"
#import "ios/chrome/browser/shared/public/commands/lens_commands.h"
#import "ios/chrome/browser/shared/public/commands/level_up_commands.h"
#import "ios/chrome/browser/shared/public/commands/open_new_tab_command.h"
#import "ios/chrome/browser/shared/public/commands/popup_menu_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/commands/tab_picker_commands.h"
#import "ios/chrome/browser/shared/public/commands/voice_search_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/start_surface/ui_bundled/start_surface_recent_tab_browser_agent.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/browser/tips_manager/model/tips_manager_ios_factory.h"
#import "ios/chrome/browser/url_loading/model/fake_url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_notifier_browser_agent.h"
#import "ios/chrome/browser/voice/model/voice_search_metrics_constants.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "ios/chrome/test/fakes/fake_discover_feed_eligibility_handler.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/providers/discover_feed/test_discover_feed_service.h"
#import "ios/testing/scoped_block_swizzler.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

@interface NewTabPageHeaderView (Testing)
@property(nonatomic, readonly) UIButton* customizationMenuButton;
@end

// Test fixture for testing NewTabPageCoordinator class.
class NewTabPageCoordinatorTest : public PlatformTest {
 protected:
  NewTabPageCoordinatorTest()
      : base_view_controller_([[UIViewController alloc] init]) {
    TestProfileIOS::Builder test_profile_builder;
    test_profile_builder.AddTestingFactory(
        ios::TemplateURLServiceFactory::GetInstance(),
        ios::TemplateURLServiceFactory::GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        IOSChromeLargeIconServiceFactory::GetInstance(),
        IOSChromeLargeIconServiceFactory::GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        commerce::ShoppingServiceFactory::GetInstance(),
        base::BindOnce(&std::make_unique<commerce::MockShoppingService>));
    test_profile_builder.AddTestingFactory(
        ios::HistoryServiceFactory::GetInstance(),
        ios::HistoryServiceFactory::GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        segmentation_platform::SegmentationPlatformServiceFactory::
            GetInstance(),
        segmentation_platform::SegmentationPlatformServiceFactory::
            GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        IOSChromeSafetyCheckManagerFactory::GetInstance(),
        IOSChromeSafetyCheckManagerFactory::GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        ios::BookmarkModelFactory::GetInstance(),
        ios::BookmarkModelFactory::GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        TipsManagerIOSFactory::GetInstance(),
        TipsManagerIOSFactory::GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        tab_groups::TabGroupSyncServiceFactory::GetInstance(),
        tab_groups::TabGroupSyncServiceFactory::GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        IOSChromeAimEligibilityServiceFactory::GetInstance(),
        base::BindOnce(
            &MockIOSChromeAimEligibilityService::CreateTestingProfileService));
    test_profile_builder.AddTestingFactory(
        SyncServiceFactory::GetInstance(),
        base::BindOnce(&CreateTestSyncService));

    profile_ =
        profile_manager_.AddProfileWithBuilder(std::move(test_profile_builder));

    toolbar_delegate_ =
        OCMProtocolMock(@protocol(NewTabPageControllerDelegate));
    histogram_tester_ = std::make_unique<base::HistogramTester>();
  }

  ProfileIOS* GetProfile() { return profile_.get(); }

  void TearDown() override {
    PlatformTest::TearDown();
    EXPECT_OCMOCK_VERIFY(application_handler_mock_);
    EXPECT_OCMOCK_VERIFY(help_commands_handler_mock_);
    EXPECT_OCMOCK_VERIFY(snackbar_commands_handler_mock_);
    EXPECT_OCMOCK_VERIFY(lens_handler_mock_);
    EXPECT_OCMOCK_VERIFY(browser_coordinator_handler_mock_);
    EXPECT_OCMOCK_VERIFY(popup_menu_commands_handler_mock_);
    EXPECT_OCMOCK_VERIFY(voice_search_handler_mock_);
  }

  std::unique_ptr<web::FakeWebState> CreateWebState(const char* url) {
    auto test_web_state = std::make_unique<web::FakeWebState>();
    test_web_state->SetBrowserState(GetProfile());
    NewTabPageTabHelper::CreateForWebState(test_web_state.get());
    test_web_state->SetCurrentURL(GURL(url));
    test_web_state->SetNavigationManager(
        std::make_unique<web::FakeNavigationManager>());
    return test_web_state;
  }

  void CreateCoordinator(bool off_the_record) {
    scene_state_ = [[SceneState alloc] init];
    LayoutGuideSceneAgent* layout_guide_scene_agent =
        [[LayoutGuideSceneAgent alloc] init];
    [scene_state_ addAgent:layout_guide_scene_agent];

    if (off_the_record) {
      ProfileIOS* otr_state = GetProfile()->GetOffTheRecordProfile();
      browser_ = std::make_unique<TestBrowser>(otr_state, scene_state_);
    } else {
      browser_ = std::make_unique<TestBrowser>(GetProfile(), scene_state_);
      StartSurfaceRecentTabBrowserAgent::CreateForBrowser(browser_.get());
      BrowserViewVisibilityNotifierBrowserAgent::CreateForBrowser(
          browser_.get());
      // Set up Discover feed.
      DiscoverFeedVisibilityBrowserAgent::CreateForBrowser(browser_.get());
      DiscoverFeedVisibilityBrowserAgent::FromBrowser(browser_.get())
          ->SetEnabled(true);
      TestDiscoverFeedService* test_discover_feed_service =
          static_cast<TestDiscoverFeedService*>(
              DiscoverFeedServiceFactory::GetForProfile(profile_.get()));
      eligibility_handler_ =
          test_discover_feed_service->get_eligibility_handler();
      // Configures a fake Discover feed view controller so the NTP can test
      // feed-dependent views, such as the feed top section.
      fake_feed_view_controller_ = [[UIViewController alloc] init];
      UICollectionView* fake_feed_collection_view = [[UICollectionView alloc]
                 initWithFrame:CGRectZero
          collectionViewLayout:[[UICollectionViewFlowLayout alloc] init]];
      fake_feed_collection_view.translatesAutoresizingMaskIntoConstraints = NO;
      [fake_feed_view_controller_.view addSubview:fake_feed_collection_view];
      test_discover_feed_service->set_feed_view_controller(
          fake_feed_view_controller_);
      // Create non-NTP WebState
      browser_.get()->GetWebStateList()->InsertWebState(
          CreateWebState("http://chromium.org"),
          WebStateList::InsertionParams::Automatic().Activate());
      favicon::WebFaviconDriver::CreateForWebState(
          browser_.get()->GetWebStateList()->GetActiveWebState(),
          /*favicon_service=*/nullptr);
      StartSurfaceRecentTabBrowserAgent* browser_agent =
          StartSurfaceRecentTabBrowserAgent::FromBrowser(browser_.get());
      browser_agent->SaveMostRecentTab();
    }
    FullscreenBrowserAgent::CreateForBrowser(browser_.get());

    coordinator_ = [[NewTabPageCoordinator alloc]
         initWithBrowser:browser_.get()
        componentFactory:[[NewTabPageComponentFactory alloc] init]];
    coordinator_.baseViewController = base_view_controller_;
    coordinator_.toolbarDelegate = toolbar_delegate_;

    NTPMetricsRecorder_ = [[NewTabPageMetricsRecorder alloc] init];
    coordinator_.NTPMetricsRecorder = NTPMetricsRecorder_;

    InsertWebState(CreateWebStateWithURL(GURL("chrome://newtab")));
  }

  // Sets the visibility of the feed.
  void SetFeedHeaderVisible(bool visible) {
    eligibility_handler_.enabled = visible;
  }

  // Inserts a FakeWebState into the browser's WebStateList.
  void InsertWebState(std::unique_ptr<web::WebState> web_state) {
    browser_->GetWebStateList()->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate());
  }

  web::WebState* active_web_state() {
    return browser_->GetWebStateList()->GetActiveWebState();
  }

  // Creates a FakeWebState and simulates that it is loaded with a given `url`.
  std::unique_ptr<web::WebState> CreateWebStateWithURL(const GURL& url) {
    std::unique_ptr<web::FakeWebState> web_state =
        std::make_unique<web::FakeWebState>();
    web_state->SetBrowserState(GetProfile());
    NewTabPageTabHelper::CreateForWebState(web_state.get());
    web_state->SetVisibleURL(url);
    auto navigation_manager = std::make_unique<web::FakeNavigationManager>();
    navigation_manager->AddItem(url, ui::PAGE_TRANSITION_LINK);
    web_state->SetNavigationManager(std::move(navigation_manager));

    // Force the URL load callbacks.
    web::FakeNavigationContext navigation_context;
    web_state->OnNavigationStarted(&navigation_context);
    web_state->OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
    return std::move(web_state);
  }

  // Simulates loading the NTP in `active_web_state()`.
  void SetNTPAsCurrentURL() {
    web::FakeNavigationContext navigation_context;
    navigation_context.SetUrl(GURL("chrome://newtab"));
    web::FakeWebState* fake_web_state =
        static_cast<web::FakeWebState*>(active_web_state());
    fake_web_state->SetVisibleURL(GURL("chrome://newtab"));
    fake_web_state->OnNavigationStarted(&navigation_context);
    fake_web_state->OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
  }

  // Registers and returns a strict mock for
  // `ContextualDefaultBrowserPromoCommands` on the test browser's dispatcher.
  id RegisterStrictContextualPromoHandler() {
    id promo_handler_mock =
        OCMStrictProtocolMock(@protocol(ContextualDefaultBrowserPromoCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:promo_handler_mock
                     forProtocol:@protocol(
                                     ContextualDefaultBrowserPromoCommands)];
    return promo_handler_mock;
  }

  void SetupCommandHandlerMocks() {
    application_handler_mock_ = OCMProtocolMock(@protocol(SceneCommands));
    help_commands_handler_mock_ = OCMProtocolMock(@protocol(HelpCommands));
    snackbar_commands_handler_mock_ =
        OCMProtocolMock(@protocol(SnackbarCommands));
    lens_handler_mock_ = OCMProtocolMock(@protocol(LensCommands));
    browser_coordinator_handler_mock_ =
        OCMProtocolMock(@protocol(BrowserCoordinatorCommands));
    OCMStub([browser_coordinator_handler_mock_ dismissMultimodalActionsMenu]);

    popup_menu_commands_handler_mock_ =
        OCMProtocolMock(@protocol(PopupMenuCommands));
    voice_search_handler_mock_ =
        OCMProtocolMock(@protocol(VoiceSearchCommands));
    [browser_.get()->GetCommandDispatcher()
        startDispatchingToTarget:application_handler_mock_
                     forProtocol:@protocol(SceneCommands)];
    [browser_.get()->GetCommandDispatcher()
        startDispatchingToTarget:help_commands_handler_mock_
                     forProtocol:@protocol(HelpCommands)];
    [browser_.get()->GetCommandDispatcher()
        startDispatchingToTarget:snackbar_commands_handler_mock_
                     forProtocol:@protocol(SnackbarCommands)];
    [browser_.get()->GetCommandDispatcher()
        startDispatchingToTarget:lens_handler_mock_
                     forProtocol:@protocol(LensCommands)];
    [browser_.get()->GetCommandDispatcher()
        startDispatchingToTarget:browser_coordinator_handler_mock_
                     forProtocol:@protocol(BrowserCoordinatorCommands)];
    [browser_.get()->GetCommandDispatcher()
        startDispatchingToTarget:popup_menu_commands_handler_mock_
                     forProtocol:@protocol(PopupMenuCommands)];
    [browser_.get()->GetCommandDispatcher()
        startDispatchingToTarget:voice_search_handler_mock_
                     forProtocol:@protocol(VoiceSearchCommands)];
    [browser_.get()->GetCommandDispatcher()
        startDispatchingToTarget:OCMProtocolMock(@protocol(LevelUpCommands))
                     forProtocol:@protocol(LevelUpCommands)];
    [browser_.get()->GetCommandDispatcher()
        startDispatchingToTarget:OCMProtocolMock(@protocol(TabPickerCommands))
                     forProtocol:@protocol(TabPickerCommands)];
    [browser_.get()->GetCommandDispatcher()
        startDispatchingToTarget:OCMProtocolMock(
                                     @protocol(DriveFilePickerCommands))
                     forProtocol:@protocol(DriveFilePickerCommands)];
  }

  // Dynamically calls a selector on an object.
  void DynamicallyCallSelector(id object, SEL selector, Class klass) {
    NSMethodSignature* signature =
        [klass instanceMethodSignatureForSelector:selector];
    // Note: numberOfArguments is always at least 2 (self and _cmd).
    ASSERT_EQ(int(signature.numberOfArguments), 2);
    NSInvocation* invocation =
        [NSInvocation invocationWithMethodSignature:signature];
    invocation.selector = selector;
    [invocation invokeWithTarget:object];
  }

  // Expects a coordinator method call to call a view controller method.
  void ExpectMethodToProxyToVC(SEL coordinator_selector,
                               SEL view_controller_selector) {
    NewTabPageViewController* original_vc = coordinator_.NTPViewController;
    id view_controller_mock = OCMClassMock([NewTabPageViewController class]);
    coordinator_.NTPViewController =
        (NewTabPageViewController*)view_controller_mock;

    // Expect the call on the view controller.
    DynamicallyCallSelector([view_controller_mock expect],
                            view_controller_selector,
                            [NewTabPageViewController class]);

    // Call the method on the coordinator.
    DynamicallyCallSelector(coordinator_, coordinator_selector,
                            [coordinator_ class]);

    EXPECT_OCMOCK_VERIFY(view_controller_mock);
    coordinator_.NTPViewController = original_vc;
  }

  // Signs in a fake identity.
  void SignIn() {
    FakeSystemIdentity* fake_identity = [FakeSystemIdentity fakeIdentity1];
    FakeSystemIdentityManager* system_identity_manager =
        FakeSystemIdentityManager::FromSystemIdentityManager(
            GetApplicationContext()->GetSystemIdentityManager());
    system_identity_manager->AddIdentity(fake_identity);
    AuthenticationServiceFactory::GetForProfile(GetProfile())
        ->SignIn(fake_identity, signin_metrics::AccessPoint::kStartPage);
  }

  web::WebTaskEnvironment task_environment_;
  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_{
      variations::VariationsIdsProvider::Mode::kUseSignedInState};
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<ProfileIOS> profile_;
  id toolbar_delegate_;
  id delegate_;
  std::unique_ptr<Browser> browser_;
  SceneState* scene_state_;
  UIViewController* fake_feed_view_controller_;
  NewTabPageCoordinator* coordinator_;
  NewTabPageMetricsRecorder* NTPMetricsRecorder_;
  FakeDiscoverFeedEligibilityHandler* eligibility_handler_;
  UIViewController* base_view_controller_;
  id application_handler_mock_;
  id help_commands_handler_mock_;
  id snackbar_commands_handler_mock_;
  id lens_handler_mock_;
  id browser_coordinator_handler_mock_;
  id popup_menu_commands_handler_mock_;
  id voice_search_handler_mock_;
  std::unique_ptr<base::HistogramTester> histogram_tester_;
};

// Tests that the coordinator doesn't vend an IncognitoViewController VC on the
// record.
TEST_F(NewTabPageCoordinatorTest, StartOnTheRecord) {
  CreateCoordinator(/*off_the_record=*/false);
  SetupCommandHandlerMocks();
  [coordinator_ start];
  UIViewController* viewController = [coordinator_ viewController];
  EXPECT_FALSE([viewController isKindOfClass:[IncognitoViewController class]]);
  [coordinator_ stop];
}

// Tests that the coordinator vends an incognito VC off the record.
TEST_F(NewTabPageCoordinatorTest, StartOffTheRecord) {
  CreateCoordinator(/*off_the_record=*/true);
  [coordinator_ start];
  UIViewController* viewController = [coordinator_ viewController];
  EXPECT_TRUE([viewController isKindOfClass:[IncognitoViewController class]]);
  [coordinator_ stop];
}

// Tests that if the NTPCoordinator properly configures
// NewTabPageHeaderView and NewTabPageTabHelper correctly for
// Start depending on public lifecycle API calls.
TEST_F(NewTabPageCoordinatorTest, StartIsStartShowing) {
  CreateCoordinator(/*off_the_record=*/false);
  SetupCommandHandlerMocks();
  void (^swizzle_block)() = ^void() {
    // no-op
  };
  // Swizzle out `-configureNTPViewController` since UI code does not need to be
  // spun up for this test.
  std::unique_ptr<ScopedBlockSwizzler> configureNTPVCSwizzler =
      std::make_unique<ScopedBlockSwizzler>(
          [NewTabPageCoordinator class], @selector(configureNTPViewController),
          swizzle_block);
  // Swizzle out `-restoreNTPScrollPosition` to prevent NTP VC's view from being
  // loaded.
  std::unique_ptr<ScopedBlockSwizzler> restoreNTPScrollPositionSwizzler =
      std::make_unique<ScopedBlockSwizzler>([NewTabPageCoordinator class],
                                            @selector(restoreNTPScrollPosition),
                                            swizzle_block);
  // Swizzle out the mediator's setUp method to prevent more VC loading.
  std::unique_ptr<ScopedBlockSwizzler> mediator_swizzler =
      std::make_unique<ScopedBlockSwizzler>([NewTabPageMediator class],
                                            @selector(setUp), swizzle_block);

  NewTabPageTabHelper::FromWebState(active_web_state())
      ->SetShowStartSurface(true);
  [coordinator_ start];
  [coordinator_ didNavigateToNTPInWebState:active_web_state()];
  // Test `-didNavigateAwayFromNTPWithinWebState` when currently showing Start
  // resets the configuration.
  [coordinator_ didNavigateAwayFromNTP];
  EXPECT_FALSE(NewTabPageTabHelper::FromWebState(active_web_state())
                   ->ShouldShowStartSurface());
  [coordinator_ stop];

  // Test the active WebState updates NTP Start state to false if it
  // began as true.
  NewTabPageTabHelper::FromWebState(active_web_state())
      ->SetShowStartSurface(true);
  [coordinator_ start];
  [coordinator_ didNavigateToNTPInWebState:active_web_state()];
  // Save reference before `active_web_state()` is set to new active WebState.
  web::WebState* start_web_state = active_web_state();
  // Simulate the active WebState change callback.
  InsertWebState(CreateWebStateWithURL(GURL("chrome://version")));
  [coordinator_ didNavigateAwayFromNTP];
  // Moved away from Start surface to a different WebState, Start config for
  // original WebState's TabHelper should be NO.
  EXPECT_FALSE(NewTabPageTabHelper::FromWebState(start_web_state)
                   ->ShouldShowStartSurface());
  [coordinator_ stop];
}

// Test that in response to tapping on Shortcuts while on the Start Surface, the
// NTPTabHelper, NTPCoordinator, and ContentSuggestionsMediator perform as
// expected, leading to logging the correct NTP metric and resets NTPTabHelper's
// ShouldShowStartSurface() property.
TEST_F(NewTabPageCoordinatorTest, ShortcutsStartMetricLogging) {
  CreateCoordinator(/*off_the_record=*/false);
  UrlLoadingNotifierBrowserAgent::CreateForBrowser(browser_.get());
  FakeUrlLoadingBrowserAgent::CreateForBrowser(browser_.get());
  SetupCommandHandlerMocks();
  NewTabPageTabHelper::FromWebState(active_web_state())
      ->SetShowStartSurface(true);
  [coordinator_ start];
  [coordinator_ didNavigateToNTPInWebState:active_web_state()];

  histogram_tester_->ExpectUniqueSample("IOS.Start.Click",
                                        IOSHomeActionType::kShortcuts, 0);
  histogram_tester_->ExpectUniqueSample(
      "IOS.MagicStack.Module.Click.OnStart",
      ContentSuggestionsModuleType::kShortcuts, 0);
  histogram_tester_->ExpectTotalCount(kStartTimeSpentHistogram, 0);
  histogram_tester_->ExpectTotalCount(kStartImpressionHistogram, 1);
  histogram_tester_->ExpectTotalCount(kHomeImpressionHistogram, 1);

  ShortcutsActionItem* item = [[ShortcutsActionItem alloc] init];
  item.title = @"Bookmarks 0";
  [coordinator_ shortcutTileOpened];
  // Force the URL load callback to simulate the NavigationManager receiving the
  // URL load signal from the URLLoadingBrowserAgent.
  web::FakeNavigationContext navigation_context;
  navigation_context.SetUrl(GURL("chrome://version"));
  static_cast<web::FakeWebState*>(active_web_state())
      ->OnNavigationStarted(&navigation_context);
  // Simulate BrowserCoordinator receiving NTPTabHelper's
  // newTabPageHelperDidChangeVisibility: callback.
  [coordinator_ didNavigateAwayFromNTP];

  // Verify that ActionOnStartSurface metric was logged, meaning that
  // NewTabPageMetricsRecorder logged the metric before NewTabPageTabHelper
  // received the DidStartNavigation() WebStateObserver callback to reset
  // ShouldShowStartSurface() to false.
  histogram_tester_->ExpectUniqueSample("IOS.Start.Click",
                                        IOSHomeActionType::kShortcuts, 1);
  histogram_tester_->ExpectUniqueSample(
      "IOS.MagicStack.Module.Click.OnStart",
      ContentSuggestionsModuleType::kShortcuts, 1);
  histogram_tester_->ExpectTotalCount(kStartTimeSpentHistogram, 1);
  histogram_tester_->ExpectTotalCount(kStartImpressionHistogram, 1);
  histogram_tester_->ExpectTotalCount(kHomeImpressionHistogram, 1);
  EXPECT_FALSE(NewTabPageTabHelper::FromWebState(active_web_state())
                   ->ShouldShowStartSurface());
  [coordinator_ stop];
}

TEST_F(NewTabPageCoordinatorTest, DidNavigateWithinWebState) {
  // Test normal and incognito modes.
  for (bool off_the_record : {false, true}) {
    CreateCoordinator(off_the_record);
    SetupCommandHandlerMocks();

    // Starting the NTP coordinator should not make it visible.
    [coordinator_ start];
    EXPECT_TRUE(coordinator_.started);
    EXPECT_FALSE(coordinator_.visible);

    // Navigate to NTP within the web state and check that NTP is visible.
    [coordinator_ didNavigateToNTPInWebState:active_web_state()];
    EXPECT_TRUE(coordinator_.started);
    EXPECT_TRUE(coordinator_.visible);

    // Simulate navigating away from the NTP.
    web::FakeNavigationContext navigation_context;
    navigation_context.SetUrl(GURL("chrome://version"));
    static_cast<web::FakeWebState*>(active_web_state())
        ->OnNavigationStarted(&navigation_context);
    [coordinator_ didNavigateAwayFromNTP];

    // Remove one of the tabs so that NTPCoordinator will actually stop.
    browser_->GetWebStateList()->CloseWebStateAt(
        /*index=*/0, WebStateList::ClosingReason::kDefault);
    [coordinator_ stopIfNeeded];
    EXPECT_FALSE(coordinator_.started);
    EXPECT_FALSE(coordinator_.visible);
  }
}

TEST_F(NewTabPageCoordinatorTest, DidNavigateBetweenWebStates) {
  // Test normal and incognito modes.
  for (bool off_the_record : {false, true}) {
    CreateCoordinator(off_the_record);
    SetupCommandHandlerMocks();

    // Starting the NTP coordinator should not make it visible.
    [coordinator_ start];
    EXPECT_TRUE(coordinator_.started);
    EXPECT_FALSE(coordinator_.visible);
    if (!off_the_record) {
      histogram_tester_->ExpectTotalCount(kNTPImpressionHistogram, 0);
      histogram_tester_->ExpectTotalCount(kHomeImpressionHistogram, 0);
    }

    // Open an NTP in a new web state.
    InsertWebState(CreateWebStateWithURL(GURL("chrome://newtab")));
    [coordinator_ didNavigateToNTPInWebState:active_web_state()];
    if (!off_the_record) {
      histogram_tester_->ExpectTotalCount(kNTPTimeSpentHistogram, 0);
      histogram_tester_->ExpectTotalCount(kNTPImpressionHistogram, 1);
      histogram_tester_->ExpectTotalCount(kHomeImpressionHistogram, 1);
    }
    EXPECT_TRUE(coordinator_.started);
    EXPECT_TRUE(coordinator_.visible);

    // Insert a non-NTP WebState.
    InsertWebState(CreateWebStateWithURL(GURL("chrome://version")));
    [coordinator_ didNavigateAwayFromNTP];
    if (!off_the_record) {
      histogram_tester_->ExpectTotalCount(kNTPTimeSpentHistogram, 1);
      histogram_tester_->ExpectTotalCount(kNTPImpressionHistogram, 1);
      histogram_tester_->ExpectTotalCount(kHomeImpressionHistogram, 1);
    }
    EXPECT_TRUE(coordinator_.started);
    EXPECT_FALSE(coordinator_.visible);

    // Close non-NTP web state to get back to NTP web state.
    browser_->GetWebStateList()->CloseWebStateAt(
        /*index=*/1, WebStateList::ClosingReason::kDefault);
    [coordinator_ didNavigateToNTPInWebState:active_web_state()];
    if (!off_the_record) {
      histogram_tester_->ExpectTotalCount(kNTPTimeSpentHistogram, 1);
      histogram_tester_->ExpectTotalCount(kNTPImpressionHistogram, 2);
      histogram_tester_->ExpectTotalCount(kHomeImpressionHistogram, 2);
    }
    EXPECT_TRUE(coordinator_.started);
    EXPECT_TRUE(coordinator_.visible);

    // Close all web states.
    [coordinator_ didNavigateAwayFromNTP];
    CloseAllWebStates(*browser_->GetWebStateList(),
                      WebStateList::ClosingReason::kDefault);
    [coordinator_ stopIfNeeded];
    if (!off_the_record) {
      histogram_tester_->ExpectTotalCount(kNTPTimeSpentHistogram, 2);
      histogram_tester_->ExpectTotalCount(kNTPImpressionHistogram, 2);
      histogram_tester_->ExpectTotalCount(kHomeImpressionHistogram, 2);
    }
    EXPECT_FALSE(coordinator_.visible);
    EXPECT_FALSE(coordinator_.started);
  }
}

// Tests that various NTPCoordinator methods correctly proxy method calls to
// the NTPViewController.
TEST_F(NewTabPageCoordinatorTest, ProxiesNTPViewControllerMethods) {
  CreateCoordinator(/*off_the_record=*/false);
  SetupCommandHandlerMocks();
  [coordinator_ start];
  [coordinator_ didNavigateToNTPInWebState:active_web_state()];

  ExpectMethodToProxyToVC(@selector(willUpdateSnapshot),
                          @selector(willUpdateSnapshot));

  [coordinator_ stop];
}

// Tests the state of the NTP coordinator after starting and stopping it. This
// mainly ensures that all strongly references properties are created and
// released, but also checks that the NTP state is correct for each scnenario.
TEST_F(NewTabPageCoordinatorTest, IsNTPCleanOnStop) {
  CreateCoordinator(/*off_the_record=*/false);
  SetupCommandHandlerMocks();

  [coordinator_ start];
  EXPECT_NE(nil, coordinator_.NTPViewController);
  EXPECT_NE(nil, coordinator_.contentSuggestionsCoordinator.viewController);
  EXPECT_NE(nil, coordinator_.contentSuggestionsCoordinator);
  EXPECT_NE(nil, coordinator_.headerView);
  EXPECT_NE(nil, coordinator_.NTPMediator);
  EXPECT_NE(nil, coordinator_.feedWrapperViewController);
  EXPECT_NE(nil, coordinator_.feedTopSectionCoordinator);
  EXPECT_NE(nil, coordinator_.feedHeaderViewController);
  EXPECT_TRUE(coordinator_.started);

  [coordinator_ stop];
  EXPECT_EQ(nil, coordinator_.NTPViewController);
  EXPECT_EQ(nil, coordinator_.contentSuggestionsCoordinator.viewController);
  EXPECT_EQ(nil, coordinator_.contentSuggestionsCoordinator);
  EXPECT_EQ(nil, coordinator_.headerView);
  EXPECT_EQ(nil, coordinator_.NTPMediator);
  EXPECT_EQ(nil, coordinator_.feedWrapperViewController);
  EXPECT_EQ(nil, coordinator_.feedTopSectionCoordinator);
  EXPECT_EQ(nil, coordinator_.feedHeaderViewController);
  EXPECT_FALSE(coordinator_.started);
}

// Tests that the state of an NTP is saved and restored when leaving an NTP and
// navigating back to it in the same web state.
TEST_F(NewTabPageCoordinatorTest, TestSaveNTPState) {
  CreateCoordinator(/*off_the_record=*/false);
  SetupCommandHandlerMocks();
  [coordinator_ start];
  [coordinator_ didNavigateToNTPInWebState:active_web_state()];

  // Check that initial NTP is scrolled to top.
  CGFloat scrollPosition = coordinator_.NTPViewController.scrollPosition;
  EXPECT_NEAR(scrollPosition, -[coordinator_.NTPViewController heightAboveFeed],
              1);

  // Set some scroll position.
  [coordinator_.NTPViewController restoreScrollPosition:scrollPosition + 100];

  scrollPosition = coordinator_.NTPViewController.scrollPosition;

  // Navigate away from the NTP and stop the coordinator.
  [coordinator_ didNavigateAwayFromNTP];
  [coordinator_ stop];

  // Navigate to another NTP in the same web state.
  [coordinator_ start];
  [coordinator_ didNavigateToNTPInWebState:active_web_state()];

  // Check that newly opened NTP restores saved state.
  EXPECT_NEAR(coordinator_.NTPViewController.scrollPosition, scrollPosition, 1);

  [coordinator_ stop];
}

// Tests that the coordinator shows and hides the feed as expected.
TEST_F(NewTabPageCoordinatorTest, TestShowsAndHidesFeed) {
  CreateCoordinator(/*off_the_record=*/false);
  SetupCommandHandlerMocks();
  [coordinator_ start];
  [coordinator_ didNavigateToNTPInWebState:active_web_state()];

  ASSERT_TRUE([coordinator_
      conformsToProtocol:@protocol(DiscoverFeedVisibilityObserver)]);
  ASSERT_TRUE([coordinator_
      respondsToSelector:@selector(didChangeDiscoverFeedVisibility)]);
  id<DiscoverFeedVisibilityObserver> observer =
      static_cast<id<DiscoverFeedVisibilityObserver>>(coordinator_);

  EXPECT_EQ(fake_feed_view_controller_.parentViewController,
            coordinator_.feedWrapperViewController);
  SetFeedHeaderVisible(false);
  [observer didChangeDiscoverFeedVisibility];
  EXPECT_NE(fake_feed_view_controller_.parentViewController,
            coordinator_.feedWrapperViewController);
  SetFeedHeaderVisible(true);
  [observer didChangeDiscoverFeedVisibility];
  EXPECT_EQ(fake_feed_view_controller_.parentViewController,
            coordinator_.feedWrapperViewController);
  [coordinator_ stop];
}

// Tests that stopping the coordinator while the customization menu is open
// does NOT call `dismissAllSnackbars` if the SnackbarCommands dispatcher
// is already stopped.
TEST_F(NewTabPageCoordinatorTest,
       StopCoordinatorDoesNotDismissSnackbarsIfDispatcherStopped) {
  CreateCoordinator(/*off_the_record=*/false);
  SetupCommandHandlerMocks();
  [coordinator_ start];

  // Open the customization menu by tapping on the customization button.
  UIButton* customizationMenuButton =
      coordinator_.headerView.customizationMenuButton;
  [customizationMenuButton
      sendActionsForControlEvents:UIControlEventTouchUpInside];

  // Stop SnackbarCommands dispatching, simulating it was already stopped (e.g.,
  // by browser shutdown).
  [browser_.get()->GetCommandDispatcher()
      stopDispatchingForProtocol:@protocol(SnackbarCommands)];

  // Assert `dismissAllSnackbars` was never called.
  OCMReject([snackbar_commands_handler_mock_ dismissAllSnackbars]);

  // Stop the coordinator while the customization button is still opened.
  [coordinator_ stop];
}

// Tests that stopping the coordinator while the customization menu is open
// does call `dismissAllSnackbars` if the SnackbarCommands dispatcher
// is started.
TEST_F(NewTabPageCoordinatorTest,
       StopCoordinatorDismissesSnackbarsIfDispatcherActive) {
  CreateCoordinator(/*off_the_record=*/false);
  SetupCommandHandlerMocks();
  [coordinator_ start];

  // Open the customization menu by tapping on the customization button.
  UIButton* customizationMenuButton =
      coordinator_.headerView.customizationMenuButton;
  [customizationMenuButton
      sendActionsForControlEvents:UIControlEventTouchUpInside];

  // Expect dismissAllSnackbars to be called when coordinator stops.
  OCMExpect([snackbar_commands_handler_mock_ dismissAllSnackbars]);

  // Stop the coordinator while the customization button is still opened.
  [coordinator_ stop];

  // Assert `dismissAllSnackbars` was called.
  EXPECT_OCMOCK_VERIFY(snackbar_commands_handler_mock_);
}

TEST_F(NewTabPageCoordinatorTest, NTPShortcutsMetricLogging) {
  CreateCoordinator(/*off_the_record=*/false);
  SetupCommandHandlerMocks();
  [coordinator_ start];
  [coordinator_ didNavigateToNTPInWebState:active_web_state()];

  // Stub mock handlers to avoid unexpected call failures.
  OCMStub([lens_handler_mock_ openLensInputSelection:[OCMArg any]]);
  OCMExpect([voice_search_handler_mock_
      startVoiceSearchFromEntryPoint:VoiceSearchEntryPoint::kNewTabPage]);
  OCMStub([application_handler_mock_ openURLInNewTab:[OCMArg any]]);

  id<NewTabPageShortcutsHandler> shortcutsHandler =
      static_cast<id<NewTabPageShortcutsHandler>>(coordinator_);

  // Test Lens Tap
  [shortcutsHandler openLensViewFinder];
  histogram_tester_->ExpectBucketCount("IOS.NTP.Click",
                                       IOSHomeActionType::kLens, 1);
  histogram_tester_->ExpectBucketCount("IOS.Home.Click",
                                       IOSHomeActionType::kLens, 1);

  // Test Mic Tap
  [shortcutsHandler loadVoiceSearchFromView:[[UIView alloc] init]];
  EXPECT_OCMOCK_VERIFY(voice_search_handler_mock_);
  histogram_tester_->ExpectBucketCount("IOS.NTP.Click",
                                       IOSHomeActionType::kVoiceSearch, 1);
  histogram_tester_->ExpectBucketCount("IOS.Home.Click",
                                       IOSHomeActionType::kVoiceSearch, 1);

  // Test Incognito Tap
  [shortcutsHandler openIncognitoSearch];
  histogram_tester_->ExpectBucketCount(
      "IOS.NTP.Click", IOSHomeActionType::kQuickActionIncognito, 1);
  histogram_tester_->ExpectBucketCount(
      "IOS.Home.Click", IOSHomeActionType::kQuickActionIncognito, 1);

  // Test AIM Tap
  [shortcutsHandler openAIM];
  histogram_tester_->ExpectBucketCount("IOS.NTP.Click",
                                       IOSHomeActionType::kQuickActionAIM, 1);
  histogram_tester_->ExpectBucketCount("IOS.Home.Click",
                                       IOSHomeActionType::kQuickActionAIM, 1);

  // Test Plus Button Tap
  base::UserActionTester user_action_tester;
  [shortcutsHandler openMultimodalActionsMenu];
  histogram_tester_->ExpectBucketCount("IOS.NTP.Click",
                                       IOSHomeActionType::kPlusButton, 1);
  histogram_tester_->ExpectBucketCount("IOS.Home.Click",
                                       IOSHomeActionType::kPlusButton, 1);
  EXPECT_EQ(1,
            user_action_tester.GetActionCount(kNTPAIMPlusButtonTappedAction));

  // Test Plus Button Contextual Menu Open
  [shortcutsHandler didOpenContextualMultimodalActionsMenu];
  histogram_tester_->ExpectBucketCount("IOS.NTP.Click",
                                       IOSHomeActionType::kPlusButton, 2);
  histogram_tester_->ExpectBucketCount("IOS.Home.Click",
                                       IOSHomeActionType::kPlusButton, 2);
  EXPECT_EQ(2,
            user_action_tester.GetActionCount(kNTPAIMPlusButtonTappedAction));

  [coordinator_ stop];
}

// Tests that starting the coordinator with NTP redesign and the fakebox plus
// menu enabled assigns a populated contextual menu to the redesign plus button.
TEST_F(NewTabPageCoordinatorTest,
       StartWithNTPRedesignConfiguresPlusButtonContextualMenu) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {kNewTabPageRedesign, kPlusButtonInFakebox, kPlusButtonMenuInFakebox},
      {kComposeboxPlusButtonBottomSheet});

  MockIOSChromeAimEligibilityService* aim_service =
      static_cast<MockIOSChromeAimEligibilityService*>(
          IOSChromeAimEligibilityServiceFactory::GetForProfile(GetProfile()));
  ON_CALL(*aim_service, IsFuseboxEligible())
      .WillByDefault(testing::Return(true));

  CreateCoordinator(/*off_the_record=*/false);
  SetupCommandHandlerMocks();

  [coordinator_ start];

  UIButton* plus_button = chrome_test_util::FindViewById<UIButton>(
      coordinator_.viewController.view, kNTPPlusButtonAccessibilityIdentifier);
  ASSERT_NE(nil, plus_button);
  EXPECT_GT(plus_button.menu.children.count, 0u);
  EXPECT_TRUE(plus_button.showsMenuAsPrimaryAction);
  [coordinator_ stop];
}

// Tests that tapping the standalone AIM module logs only the standalone module
// home action and a single AIM entrypoint user action, without double-logging
// the quick action AIM click.
TEST_F(NewTabPageCoordinatorTest, StandaloneAIMModuleMetricLogging) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kAimButtonRefactor,
      {{kAimButtonRefactorArmParam, base::NumberToString(static_cast<int>(
                                        AimButtonRefactorArm::kAimAsModule))}});

  CreateCoordinator(/*off_the_record=*/false);
  SetupCommandHandlerMocks();
  [coordinator_ start];
  [coordinator_ didNavigateToNTPInWebState:active_web_state()];

  OCMStub([application_handler_mock_ openURLInNewTab:[OCMArg any]]);

  base::UserActionTester user_action_tester;
  id<NewTabPageActionsDelegate> actions_delegate =
      static_cast<id<NewTabPageActionsDelegate>>(coordinator_);
  [actions_delegate standaloneAIMModuleOpened];

  histogram_tester_->ExpectBucketCount(
      "IOS.NTP.Click", IOSHomeActionType::kStandaloneAIMModule, 1);
  histogram_tester_->ExpectBucketCount(
      "IOS.Home.Click", IOSHomeActionType::kStandaloneAIMModule, 1);
  histogram_tester_->ExpectBucketCount("IOS.NTP.Click",
                                       IOSHomeActionType::kQuickActionAIM, 0);
  histogram_tester_->ExpectBucketCount("IOS.Home.Click",
                                       IOSHomeActionType::kQuickActionAIM, 0);
  EXPECT_EQ(1,
            user_action_tester.GetActionCount(kNTPMIAEntryPointTappedAction));

  [coordinator_ stop];
}

TEST_F(NewTabPageCoordinatorTest, ActivityReporting) {
  CreateCoordinator(/*off_the_record=*/false);
  SetupCommandHandlerMocks();

  id mockInstance = OCMClassMock([ActivityReporterWithIncognito class]);
  [coordinator_ setValue:mockInstance forKey:@"activityReporter"];

  // Starting coordinator.
  [coordinator_ start];

  // Navigate to NTP -> reports active.
  OCMExpect([mockInstance reportActiveWithIncognito:NO]);
  [coordinator_ didNavigateToNTPInWebState:active_web_state()];
  EXPECT_OCMOCK_VERIFY(mockInstance);

  // Navigate away -> reports inactive.
  OCMExpect([mockInstance reportInactive]);
  [coordinator_ didNavigateAwayFromNTP];
  EXPECT_OCMOCK_VERIFY(mockInstance);

  [coordinator_ stop];
  [coordinator_ setValue:nil forKey:@"activityReporter"];
  [mockInstance stopMocking];
}

// Tests that handleChangeInModules properly handles feedTopSectionCoordinator
// and does not leak or duplicate it when kNewTabPageRedesign is enabled.
TEST_F(NewTabPageCoordinatorTest, TestHandleChangeInModulesWithRedesign) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kNewTabPageRedesign);

  CreateCoordinator(/*off_the_record=*/false);
  SetupCommandHandlerMocks();

  [coordinator_ start];
  EXPECT_NE(nil, coordinator_.feedTopSectionCoordinator);

  // Calling handleChangeInModules should recreate feed and keep a single valid
  // feedTopSectionCoordinator.
  [coordinator_ handleChangeInModules];
  EXPECT_NE(nil, coordinator_.feedTopSectionCoordinator);

  [coordinator_ stop];
  EXPECT_EQ(nil, coordinator_.feedTopSectionCoordinator);
}

// Tests that `-isNTPBypassed` returns `YES` when the omnibox is focused or
// scheduled to be shown, or when a post-opening startup action is pending.
TEST_F(NewTabPageCoordinatorTest, TestIsNTPBypassed) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kNewTabPageRedesign);

  CreateCoordinator(/*off_the_record=*/false);
  SetupCommandHandlerMocks();
  [coordinator_ start];
  [coordinator_ didNavigateToNTPInWebState:active_web_state()];

  EXPECT_FALSE([coordinator_ isNTPBypassed]);

  // Scheduled omnibox focus or other post-opening action via startup parameters
  // (e.g. app icon long-press "Search" or "Voice Search" shortcut) should be
  // treated as an NTP bypass.
  AppStartupParameters* startup_params = [[AppStartupParameters alloc]
      initWithExternalURL:GURL(kChromeUINewTabURL)
              completeURL:GURL(kChromeUINewTabURL)
          applicationMode:ApplicationModeForTabOpening::NORMAL];
  startup_params.postOpeningAction = FOCUS_OMNIBOX;
  id scene_controller_mock = OCMClassMock([SceneController class]);
  OCMStub([scene_controller_mock startupParameters]).andReturn(startup_params);
  scene_state_.controller = scene_controller_mock;
  EXPECT_TRUE([coordinator_ isNTPBypassed]);

  startup_params.postOpeningAction = START_VOICE_SEARCH_FROM_EXTERNAL;
  EXPECT_TRUE([coordinator_ isNTPBypassed]);

  startup_params.postOpeningAction = NO_ACTION;
  EXPECT_FALSE([coordinator_ isNTPBypassed]);

  scene_state_.controller = nil;
  EXPECT_FALSE([coordinator_ isNTPBypassed]);

  // Scheduled omnibox focus after a new tab animation (e.g. "New Search" or
  // Cmd+T) should be treated as an NTP bypass, and navigating away from an old
  // NTP during tab insertion should not prematurely reset the flag.
  coordinator_.willFocusOmniboxAfterNewTabAnimation = YES;
  EXPECT_TRUE([coordinator_ isNTPBypassed]);
  [coordinator_ didNavigateAwayFromNTP];
  [coordinator_ didNavigateToNTPInWebState:active_web_state()];
  EXPECT_TRUE([coordinator_ isNTPBypassed]);
  coordinator_.willFocusOmniboxAfterNewTabAnimation = NO;
  EXPECT_FALSE([coordinator_ isNTPBypassed]);

  // Focused omnibox reported by `OmniboxFocusBrowserAgent` should be treated
  // as an NTP bypass.
  OmniboxFocusBrowserAgent::CreateForBrowser(browser_.get());
  __block BOOL is_omnibox_focused = YES;
  id omnibox_state_provider_mock =
      OCMProtocolMock(@protocol(OmniboxStateProvider));
  OCMStub([omnibox_state_provider_mock isOmniboxFocused])
      .andDo(^(NSInvocation* invocation) {
        [invocation setReturnValue:&is_omnibox_focused];
      });
  OmniboxFocusBrowserAgent::FromBrowser(browser_.get())
      ->SetOmniboxStateProvider(omnibox_state_provider_mock);
  EXPECT_TRUE([coordinator_ isNTPBypassed]);

  is_omnibox_focused = NO;
  EXPECT_FALSE([coordinator_ isNTPBypassed]);

  // Obscuring the browser view (e.g. Voice Search or omnibox popup) should
  // also be treated as an NTP bypass, and transitioning back to `kVisible`
  // should trigger deferred ephemeral card logging.
  BrowserViewVisibilityStateChangedCallback visibility_callback =
      BrowserViewVisibilityNotifierBrowserAgent::FromBrowser(browser_.get())
          ->GetNotificationCallback();
  visibility_callback.Run(BrowserViewVisibilityState::kCoveredByVoiceSearch,
                          BrowserViewVisibilityState::kVisible);
  EXPECT_TRUE([coordinator_ isNTPBypassed]);

  visibility_callback.Run(BrowserViewVisibilityState::kVisible,
                          BrowserViewVisibilityState::kCoveredByVoiceSearch);
  EXPECT_FALSE([coordinator_ isNTPBypassed]);

  [coordinator_ stop];
}

// Tests that the browser view appearing on an active NTP offers the contextual
// default browser promo again, since the NTP may have been activated while the
// browser view was not in the view hierarchy (e.g. from the Tab Grid), and that
// other transitions to visible do not.
TEST_F(NewTabPageCoordinatorTest,
       BrowserViewAppearingOffersContextualDefaultBrowserPromo) {
  CreateCoordinator(/*off_the_record=*/false);
  SetupCommandHandlerMocks();
  [coordinator_ start];
  [coordinator_ didNavigateToNTPInWebState:active_web_state()];

  id promo_handler_mock =
      OCMStrictProtocolMock(@protocol(ContextualDefaultBrowserPromoCommands));
  [browser_->GetCommandDispatcher()
      startDispatchingToTarget:promo_handler_mock
                   forProtocol:@protocol(
                                   ContextualDefaultBrowserPromoCommands)];
  BrowserViewVisibilityStateChangedCallback visibility_callback =
      BrowserViewVisibilityNotifierBrowserAgent::FromBrowser(browser_.get())
          ->GetNotificationCallback();

  // Dismissing the omnibox popup or a modal does not offer the promo; the
  // strict mock fails on any call.
  visibility_callback.Run(BrowserViewVisibilityState::kVisible,
                          BrowserViewVisibilityState::kCoveredByOmniboxPopup);
  visibility_callback.Run(BrowserViewVisibilityState::kVisible,
                          BrowserViewVisibilityState::kCoveredByModal);

  OCMExpect([promo_handler_mock maybeShowContextualDefaultBrowserPromo]);
  visibility_callback.Run(BrowserViewVisibilityState::kVisible,
                          BrowserViewVisibilityState::kAppearing);
  EXPECT_OCMOCK_VERIFY(promo_handler_mock);

  [browser_->GetCommandDispatcher() stopDispatchingToTarget:promo_handler_mock];
  [coordinator_ stop];
}

// Tests that opening the main customization menu from a Tip logs
// `HomeCustomizationEntrypoint::kPromo` to `IOS.HomeCustomization.Opened`.
TEST_F(NewTabPageCoordinatorTest,
       TestOpenMainCustomizationMenuFromTipLogsOpenedMetric) {
  CreateCoordinator(/*off_the_record=*/false);
  SetupCommandHandlerMocks();
  [coordinator_ start];

  [coordinator_ openMainCustomizationMenuWithIconBubbleOnDismiss:YES
                                                  scrollToBottom:NO];
  histogram_tester_->ExpectUniqueSample(kHomeCustomizationOpenedHistogram,
                                        HomeCustomizationEntrypoint::kPromo, 1);

  OCMStub([snackbar_commands_handler_mock_ dismissAllSnackbars]);
  [coordinator_ stop];
}

// Tests that `openIncognitoSearch` is ignored and the NTP quick action
// incognito button is hidden when incognito mode is disabled, and both recover
// once re-enabled.
TEST_F(NewTabPageCoordinatorTest, OpenIncognitoSearchIgnoredWhenDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{},
      /*disabled_features=*/{kNewTabPageRedesign, kAimButtonRefactor});

  static_cast<TestProfileIOS*>(GetProfile())
      ->GetTestingPrefService()
      ->SetSupervisedUserPref(
          policy::policy_prefs::kIncognitoModeAvailability,
          base::Value(static_cast<int>(IncognitoModePrefs::kDisabled)));
  CreateCoordinator(/*off_the_record=*/false);
  SetupCommandHandlerMocks();
  [coordinator_ start];
  [coordinator_ didNavigateToNTPInWebState:active_web_state()];

  UIButton* aim_button = chrome_test_util::FindViewById<UIButton>(
      coordinator_.NTPViewController.view, kNTPAIMQuickActionIdentifier);
  UIButton* incognito_button = chrome_test_util::FindViewById<UIButton>(
      coordinator_.NTPViewController.view, kNTPIncognitoQuickActionIdentifier);
  ASSERT_NE(nil, aim_button);
  ASSERT_NE(nil, incognito_button);
  EXPECT_FALSE(aim_button.hidden);
  EXPECT_TRUE(incognito_button.hidden);

  __block int open_new_tab_calls = 0;
  __block OpenNewTabCommand* last_command = nil;
  OCMStub([application_handler_mock_
      openURLInNewTab:[OCMArg checkWithBlock:^BOOL(OpenNewTabCommand* command) {
        open_new_tab_calls++;
        last_command = command;
        return YES;
      }]]);

  base::UserActionTester user_action_tester;
  id<NewTabPageShortcutsHandler> shortcuts_handler =
      static_cast<id<NewTabPageShortcutsHandler>>(coordinator_);
  [shortcuts_handler openIncognitoSearch];

  EXPECT_EQ(0, open_new_tab_calls);
  histogram_tester_->ExpectTotalCount("IOS.NTP.Click", 0);
  histogram_tester_->ExpectTotalCount("IOS.Home.Click", 0);
  EXPECT_EQ(0,
            user_action_tester.GetActionCount(kNTPIncognitoButtonTappedAction));

  static_cast<TestProfileIOS*>(GetProfile())
      ->GetTestingPrefService()
      ->RemoveSupervisedUserPref(
          policy::policy_prefs::kIncognitoModeAvailability);
  EXPECT_FALSE(aim_button.hidden);
  EXPECT_FALSE(incognito_button.hidden);

  [shortcuts_handler openIncognitoSearch];

  EXPECT_EQ(1, open_new_tab_calls);
  EXPECT_TRUE(last_command.inIncognito);
  EXPECT_TRUE(last_command.shouldFocusOmnibox);
  histogram_tester_->ExpectBucketCount(
      "IOS.NTP.Click", IOSHomeActionType::kQuickActionIncognito, 1);
  histogram_tester_->ExpectBucketCount(
      "IOS.Home.Click", IOSHomeActionType::kQuickActionIncognito, 1);
  EXPECT_EQ(1,
            user_action_tester.GetActionCount(kNTPIncognitoButtonTappedAction));

  [coordinator_ stop];
}

// Tests that starting the NTP with the `kAimAsMvt` arm and incognito mode
// disabled does not create the Quick Actions view controller or crash.
TEST_F(NewTabPageCoordinatorTest,
       AimAsMvtWithIncognitoDisabledDoesNotCreateQuickActions) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kAimButtonRefactor,
        {{kAimButtonRefactorArmParam, base::NumberToString(static_cast<int>(
                                          AimButtonRefactorArm::kAimAsMvt))}}}},
      /*disabled_features=*/{kNewTabPageRedesign});

  static_cast<TestProfileIOS*>(GetProfile())
      ->GetTestingPrefService()
      ->SetSupervisedUserPref(
          policy::policy_prefs::kIncognitoModeAvailability,
          base::Value(static_cast<int>(IncognitoModePrefs::kDisabled)));
  CreateCoordinator(/*off_the_record=*/false);
  SetupCommandHandlerMocks();
  [coordinator_ start];
  [coordinator_ didNavigateToNTPInWebState:active_web_state()];

  EXPECT_EQ(nil, chrome_test_util::FindViewById<UIButton>(
                     coordinator_.NTPViewController.view,
                     kNTPAIMQuickActionIdentifier));
  EXPECT_EQ(nil, chrome_test_util::FindViewById<UIButton>(
                     coordinator_.NTPViewController.view,
                     kNTPIncognitoQuickActionIdentifier));

  // Verify dynamic incognito availability changes do not crash either.
  static_cast<TestProfileIOS*>(GetProfile())
      ->GetTestingPrefService()
      ->RemoveSupervisedUserPref(
          policy::policy_prefs::kIncognitoModeAvailability);
  static_cast<TestProfileIOS*>(GetProfile())
      ->GetTestingPrefService()
      ->SetSupervisedUserPref(
          policy::policy_prefs::kIncognitoModeAvailability,
          base::Value(static_cast<int>(IncognitoModePrefs::kDisabled)));

  [coordinator_ stop];
}

// Tests that navigating to a regular NTP offers the contextual default browser
// promo.
TEST_F(NewTabPageCoordinatorTest,
       DidNavigateToNTPInRegularOffersContextualDefaultBrowserPromo) {
  CreateCoordinator(/*off_the_record=*/false);
  SetupCommandHandlerMocks();
  [coordinator_ start];

  id promo_handler_mock = RegisterStrictContextualPromoHandler();
  OCMExpect([promo_handler_mock maybeShowContextualDefaultBrowserPromo]);

  [coordinator_ didNavigateToNTPInWebState:active_web_state()];

  EXPECT_OCMOCK_VERIFY(promo_handler_mock);
  [browser_->GetCommandDispatcher() stopDispatchingToTarget:promo_handler_mock];
  [coordinator_ stop];
}

// Tests that navigating to an Incognito NTP does not offer the contextual
// default browser promo.
TEST_F(NewTabPageCoordinatorTest,
       DidNavigateToNTPInIncognitoSkipsContextualDefaultBrowserPromo) {
  CreateCoordinator(/*off_the_record=*/true);
  [coordinator_ start];

  id promo_handler_mock = RegisterStrictContextualPromoHandler();

  // The strict mock fails if `maybeShowContextualDefaultBrowserPromo` is
  // called.
  [coordinator_ didNavigateToNTPInWebState:active_web_state()];

  EXPECT_OCMOCK_VERIFY(promo_handler_mock);
  [browser_->GetCommandDispatcher() stopDispatchingToTarget:promo_handler_mock];
  [coordinator_ stop];
}

// Tests that opening a regular NTP records the Discover feed visibility state
// for all eligibility and enabled combinations, checking eligibility before
// the user-enabled flag.
TEST_F(NewTabPageCoordinatorTest, DiscoverVisibilityOnNTPOpenAllStates) {
  CreateCoordinator(/*off_the_record=*/false);
  SetupCommandHandlerMocks();
  [coordinator_ start];

  // Eligible and enabled.
  [eligibility_handler_ setEligibility:DiscoverFeedEligibility::kEligible];
  eligibility_handler_.enabled = YES;
  [coordinator_ didNavigateToNTPInWebState:active_web_state()];
  histogram_tester_->ExpectBucketCount(
      kDiscoverVisibilityOnNTPOpenHistogram,
      IOSDiscoverVisibilityOnNTPOpen::kEligibleAndEnabled, 1);

  // Eligible and turned off by user.
  [coordinator_ didNavigateAwayFromNTP];
  eligibility_handler_.enabled = NO;
  [coordinator_ didNavigateToNTPInWebState:active_web_state()];
  histogram_tester_->ExpectBucketCount(
      kDiscoverVisibilityOnNTPOpenHistogram,
      IOSDiscoverVisibilityOnNTPOpen::kEligibleAndDisabledByUser, 1);

  // Blocked by enterprise policy (takes precedence over disabled flag).
  [coordinator_ didNavigateAwayFromNTP];
  [eligibility_handler_
      setEligibility:DiscoverFeedEligibility::kDisabledByEnterprisePolicy];
  eligibility_handler_.enabled = NO;
  [coordinator_ didNavigateToNTPInWebState:active_web_state()];
  histogram_tester_->ExpectBucketCount(
      kDiscoverVisibilityOnNTPOpenHistogram,
      IOSDiscoverVisibilityOnNTPOpen::kDisabledByEnterprisePolicy, 1);

  // Other ineligible (e.g. ablation) with feed disabled must land in
  // `kOtherIneligible`, not `kEligibleAndDisabledByUser`.
  [coordinator_ didNavigateAwayFromNTP];
  [eligibility_handler_
      setEligibility:DiscoverFeedEligibility::kIneligibleReasonUnknown];
  eligibility_handler_.enabled = NO;
  [coordinator_ didNavigateToNTPInWebState:active_web_state()];
  histogram_tester_->ExpectBucketCount(
      kDiscoverVisibilityOnNTPOpenHistogram,
      IOSDiscoverVisibilityOnNTPOpen::kOtherIneligible, 1);
  histogram_tester_->ExpectBucketCount(
      kDiscoverVisibilityOnNTPOpenHistogram,
      IOSDiscoverVisibilityOnNTPOpen::kEligibleAndDisabledByUser, 1);
  histogram_tester_->ExpectTotalCount(kDiscoverVisibilityOnNTPOpenHistogram, 4);

  [coordinator_ stop];
}

// Tests that opening the Start surface records the Discover feed visibility
// state.
TEST_F(NewTabPageCoordinatorTest, DiscoverVisibilityOnNTPOpenStartSurface) {
  CreateCoordinator(/*off_the_record=*/false);
  SetupCommandHandlerMocks();
  NewTabPageTabHelper::FromWebState(active_web_state())
      ->SetShowStartSurface(true);
  [coordinator_ start];

  [coordinator_ didNavigateToNTPInWebState:active_web_state()];

  histogram_tester_->ExpectTotalCount(kStartImpressionHistogram, 1);
  histogram_tester_->ExpectUniqueSample(
      kDiscoverVisibilityOnNTPOpenHistogram,
      IOSDiscoverVisibilityOnNTPOpen::kEligibleAndEnabled, 1);

  [coordinator_ stop];
}

// Tests that opening an Incognito NTP does not record the Discover feed
// visibility state histogram.
TEST_F(NewTabPageCoordinatorTest, DiscoverVisibilityOnNTPOpenSkipsIncognito) {
  CreateCoordinator(/*off_the_record=*/true);
  [coordinator_ start];

  [coordinator_ didNavigateToNTPInWebState:active_web_state()];

  histogram_tester_->ExpectTotalCount(kDiscoverVisibilityOnNTPOpenHistogram, 0);

  [coordinator_ stop];
}
