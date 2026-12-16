// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_mediator.h"

#import <memory>
#import <string_view>

#import "base/memory/raw_ptr.h"
#import "base/strings/string_number_conversions.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/values.h"
#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/public/tracker.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "components/feed/core/v2/public/common_enums.h"
#import "components/image_fetcher/core/mock_image_fetcher.h"
#import "components/omnibox/browser/mock_aim_eligibility_service.h"
#import "components/policy/core/common/policy_pref_names.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/subscription_eligibility/subscription_eligibility_service.h"
#import "components/sync/protocol/theme_types.pb.h"
#import "components/sync/test/test_sync_service.h"
#import "components/sync_preferences/testing_pref_service_syncable.h"
#import "ios/chrome/browser/aim/model/ai_mode_button_service_ios.h"
#import "ios/chrome/browser/aim/model/ai_mode_button_service_ios_factory.h"
#import "ios/chrome/browser/aim/model/ios_chrome_aim_eligibility_service_factory.h"
#import "ios/chrome/browser/browser_view/model/browser_view_visibility_notifier_browser_agent.h"
#import "ios/chrome/browser/browser_view/public/browser_view_visibility_state.h"
#import "ios/chrome/browser/content_suggestions/coordinator/content_suggestions_mediator.h"
#import "ios/chrome/browser/content_suggestions/most_visited_tiles/ui/most_visited_item.h"
#import "ios/chrome/browser/content_suggestions/ui/user_account_image_update_delegate.h"
#import "ios/chrome/browser/discover_feed/model/discover_feed_service_factory.h"
#import "ios/chrome/browser/discover_feed/model/discover_feed_visibility_browser_agent.h"
#import "ios/chrome/browser/discover_feed/model/discover_feed_visibility_observer.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent.h"
#import "ios/chrome/browser/home_customization/model/home_background_customization_service.h"
#import "ios/chrome/browser/home_customization/model/home_background_customization_service_factory.h"
#import "ios/chrome/browser/home_customization/model/home_background_image_service_factory.h"
#import "ios/chrome/browser/home_customization/model/user_uploaded_image_manager_factory.h"
#import "ios/chrome/browser/image_fetcher/model/image_fetcher_service_factory.h"
#import "ios/chrome/browser/ntp/model/new_tab_page_tab_helper.h"
#import "ios/chrome/browser/ntp/search_engine_logo/ui/search_engine_logo_state.h"
#import "ios/chrome/browser/ntp/shared/metrics/feed_metrics_constants.h"
#import "ios/chrome/browser/ntp/shared/metrics/feed_metrics_recorder.h"
#import "ios/chrome/browser/ntp/ui_bundled/feed_control_delegate.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_consumer.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_content_delegate.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_feature.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_header_consumer.h"
#import "ios/chrome/browser/policy/model/policy_util.h"
#import "ios/chrome/browser/regional_capabilities/model/regional_capabilities_service_factory.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/browser/shared/model/utils/first_run_test_util.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/chrome_account_manager_service_factory.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/subscription_eligibility/model/subscription_eligibility_service_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/test/toolbar_test_navigation_manager.h"
#import "ios/chrome/browser/url_loading/model/fake_url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_notifier_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_params.h"
#import "ios/chrome/test/fakes/fake_discover_feed_eligibility_handler.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/providers/discover_feed/test_discover_feed_service.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

using feed::FeedUserActionType;

class MockImageFetcherService : public image_fetcher::ImageFetcherService {
 public:
  MockImageFetcherService() : image_fetcher::ImageFetcherService() {
    mock_image_fetcher_ = std::make_unique<image_fetcher::MockImageFetcher>();
  }
  MOCK_METHOD(image_fetcher::ImageFetcher*,
              GetImageFetcher,
              (image_fetcher::ImageFetcherConfig),
              (override));

  image_fetcher::MockImageFetcher* mock_image_fetcher() {
    return mock_image_fetcher_.get();
  }

 private:
  std::unique_ptr<image_fetcher::MockImageFetcher> mock_image_fetcher_;
};

@interface NewTabPageMediator (Testing)
- (void)fetchCustomBackground:(sync_pb::NtpCustomBackground)background;
@end

// Expects a URL to start with a prefix.
#define EXPECT_URL_PREFIX(url, prefix) \
  EXPECT_STREQ(url.spec().substr(0, strlen(prefix)).c_str(), prefix);

// Expects the URL loader to have loaded a URL that has the given `prefix`.
#define EXPECT_URL_LOAD(prefix) \
  EXPECT_URL_PREFIX(url_loader_->last_params.web_params.url, prefix);

class NewTabPageMediatorTest : public PlatformTest {
 public:
  NewTabPageMediatorTest() {
    TestProfileIOS::Builder test_profile_builder;
    test_profile_builder.AddTestingFactory(
        ios::TemplateURLServiceFactory::GetInstance(),
        ios::TemplateURLServiceFactory::GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        SyncServiceFactory::GetInstance(),
        base::BindOnce(&CreateTestSyncService));
    test_profile_builder.AddTestingFactory(
        HomeBackgroundCustomizationServiceFactory::GetInstance(),
        base::BindOnce([](ProfileIOS& profile) {
          return std::make_unique<HomeBackgroundCustomizationService>(
              profile.GetPrefs(),
              UserUploadedImageManagerFactory::GetForProfile(profile),
              HomeBackgroundImageServiceFactory::GetForProfile(profile),
              /*url_loader_factory=*/nullptr, profile.GetStatePath());
        }));
    test_profile_builder.AddTestingFactory(
        ImageFetcherServiceFactory::GetInstance(),
        base::BindOnce(&std::make_unique<MockImageFetcherService>));
    test_profile_builder.AddTestingFactory(
        IOSChromeAimEligibilityServiceFactory::GetInstance(),
        base::BindOnce([](ProfileIOS& profile) {
          return std::make_unique<
              testing::StrictMock<MockAimEligibilityService>>(
              *profile.GetPrefs(),
              ios::TemplateURLServiceFactory::GetForProfile(profile), nullptr,
              IdentityManagerFactory::GetForProfile(profile));
        }));
    profile_ = std::move(test_profile_builder).Build();
    aim_eligibility_service_ =
        static_cast<testing::StrictMock<MockAimEligibilityService>*>(
            IOSChromeAimEligibilityServiceFactory::GetForProfile(
                profile_.get()));
    browser_ = std::make_unique<TestBrowser>(profile_.get());

    initial_web_state_ = CreateWebStateWithURL(GURL("chrome://newtab"), 0.0);

    UrlLoadingNotifierBrowserAgent::CreateForBrowser(browser_.get());
    FakeUrlLoadingBrowserAgent::InjectForBrowser(browser_.get());
    url_loader_ = FakeUrlLoadingBrowserAgent::FromUrlLoadingBrowserAgent(
        UrlLoadingBrowserAgent::FromBrowser(browser_.get()));
    BrowserViewVisibilityNotifierBrowserAgent::CreateForBrowser(browser_.get());
    browser_view_visibility_notifier_ =
        BrowserViewVisibilityNotifierBrowserAgent::FromBrowser(browser_.get());
    // Set up discover feed.
    DiscoverFeedVisibilityBrowserAgent::CreateForBrowser(browser_.get());
    discover_feed_visibility_browser_agent_ =
        DiscoverFeedVisibilityBrowserAgent::FromBrowser(browser_.get());
    discover_feed_visibility_browser_agent_->SetEnabled(true);
    TestDiscoverFeedService* test_discover_feed_service =
        static_cast<TestDiscoverFeedService*>(
            DiscoverFeedServiceFactory::GetForProfile(profile_.get()));
    eligibility_handler_ =
        test_discover_feed_service->get_eligibility_handler();

    auth_service_ = AuthenticationServiceFactory::GetForProfile(profile_.get());
    identity_manager_ = IdentityManagerFactory::GetForProfile(profile_.get());
    image_updater_ = OCMProtocolMock(@protocol(UserAccountImageUpdateDelegate));
    test_discover_feed_service_ = static_cast<TestDiscoverFeedService*>(
        DiscoverFeedServiceFactory::GetForProfile(profile_.get()));
    prefs_ = profile_->GetPrefs();
    histogram_tester_ = std::make_unique<base::HistogramTester>();
  }

  /// Creates mediator with optional `aim_eligibility_service` and
  /// `fullscreen_browser_agent` (defaults to the test browser's agent).
  void CreateMediator(
      bool with_aim_eligibility_service = false,
      FullscreenBrowserAgent* fullscreen_browser_agent = nullptr) {
    if (!fullscreen_browser_agent) {
      FullscreenBrowserAgent::CreateForBrowser(browser_.get());
      fullscreen_browser_agent =
          FullscreenBrowserAgent::FromBrowser(browser_.get());
    }
    ChromeAccountManagerService* account_manager_service =
        ChromeAccountManagerServiceFactory::GetForProfile(profile_.get());
    HomeBackgroundCustomizationService* background_customization_service =
        HomeBackgroundCustomizationServiceFactory::GetForProfile(
            profile_.get());
    image_fetcher::ImageFetcherService* image_fetcher_service =
        ImageFetcherServiceFactory::GetForProfile(profile_.get());
    UserUploadedImageManager* user_uploaded_image_manager =
        UserUploadedImageManagerFactory::GetForProfile(profile_.get());
    TemplateURLService* template_url_service =
        ios::TemplateURLServiceFactory::GetForProfile(profile_.get());
    AIModeButtonServiceIOS* ai_mode_button_service =
        with_aim_eligibility_service
            ? AIModeButtonServiceIOSFactory::GetForProfile(profile_.get())
            : nullptr;

    mediator_ = [[NewTabPageMediator alloc]
                initWithTemplateURLService:template_url_service
                                 URLLoader:url_loader_
                               authService:auth_service_
                           identityManager:identity_manager_
                     accountManagerService:account_manager_service
                  identityDiscImageUpdater:image_updater_
                       discoverFeedService:test_discover_feed_service_
                               prefService:prefs_
            subscriptionEligibilityService:
                SubscriptionEligibilityServiceFactory::GetForProfile(
                    profile_.get())
                               syncService:&test_sync_service_
               regionalCapabilitiesService:
                   ios::RegionalCapabilitiesServiceFactory::GetForProfile(
                       profile_.get())
            backgroundCustomizationService:background_customization_service
                       imageFetcherService:image_fetcher_service
                  userUploadedImageManager:user_uploaded_image_manager
             browserViewVisibilityNotifier:browser_view_visibility_notifier_
        discoverFeedVisibilityBrowserAgent:
            discover_feed_visibility_browser_agent_
                  featureEngagementTracker:&mock_tracker_
                     aimEligibilityService:with_aim_eligibility_service
                                               ? aim_eligibility_service_.get()
                                               : nullptr
                    aiModeButtonServiceIOS:ai_mode_button_service
                    fullscreenBrowserAgent:fullscreen_browser_agent];
    header_consumer_ = OCMProtocolMock(@protocol(NewTabPageHeaderConsumer));
    mediator_.headerConsumer = header_consumer_;
    visibility_observer_ =
        OCMProtocolMock(@protocol(DiscoverFeedVisibilityObserver));
    mediator_.feedVisibilityObserver = visibility_observer_;
    feature_engagement::Tracker* tracker =
        feature_engagement::TrackerFactory::GetForProfile(profile_.get());
    feed_metrics_recorder_ =
        [[FeedMetricsRecorder alloc] initWithPrefService:prefs_
                                featureEngagementTracker:tracker];
    mediator_.feedMetricsRecorder = feed_metrics_recorder_;
    histogram_tester_ = std::make_unique<base::HistogramTester>();
  }

  // Explicitly disconnect the mediator.
  ~NewTabPageMediatorTest() override {
    [mediator_ shutdown];
    aim_eligibility_service_ = nullptr;
  }

  // Creates a FakeWebState and simulates that it is loaded with a given `url`.
  std::unique_ptr<web::WebState> CreateWebStateWithURL(
      const GURL& url,
      CGFloat scroll_position = 0.0) {
    auto web_state = std::make_unique<web::FakeWebState>();
    web_state->SetBrowserState(profile_.get());
    NewTabPageTabHelper::CreateForWebState(web_state.get());
    web_state->SetVisibleURL(url);
    // Force the DidStopLoading callback.
    web_state->SetLoading(true);
    web_state->SetLoading(false);
    return std::move(web_state);
  }

  id SetupNTPConsumerMock() {
    id ntp_consumer = OCMProtocolMock(@protocol(NewTabPageScrollConsumer));
    [[[ntp_consumer expect] andReturnValue:[NSNumber numberWithDouble:0.0]]
        heightAboveFeed];
    mediator_.scrollConsumer = ntp_consumer;
    return ntp_consumer;
  }

  void SetFuseboxEligible(bool eligible) {
    EXPECT_CALL(*aim_eligibility_service_, IsFuseboxEligible())
        .WillRepeatedly([eligible]() { return eligible; });
  }

 protected:
  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<Browser> browser_;
  std::unique_ptr<web::WebState> initial_web_state_;
  feature_engagement::test::MockTracker mock_tracker_;
  raw_ptr<PrefService> prefs_;
  id header_consumer_;
  id visibility_observer_;
  id image_updater_;
  FeedMetricsRecorder* feed_metrics_recorder_;
  raw_ptr<DiscoverFeedVisibilityBrowserAgent>
      discover_feed_visibility_browser_agent_;
  FakeDiscoverFeedEligibilityHandler* eligibility_handler_;
  NewTabPageMediator* mediator_;
  raw_ptr<FakeUrlLoadingBrowserAgent> url_loader_;
  raw_ptr<BrowserViewVisibilityNotifierBrowserAgent>
      browser_view_visibility_notifier_;
  raw_ptr<AuthenticationService> auth_service_;
  raw_ptr<signin::IdentityManager> identity_manager_;
  syncer::TestSyncService test_sync_service_;
  raw_ptr<TestDiscoverFeedService> test_discover_feed_service_;
  std::unique_ptr<base::HistogramTester> histogram_tester_;
  base::test::ScopedFeatureList scoped_feature_list_;
  raw_ptr<testing::StrictMock<MockAimEligibilityService>>
      aim_eligibility_service_ = nullptr;
};

// Tests that the consumer has the right value set up.
TEST_F(NewTabPageMediatorTest, TestConsumerSetup) {
  // Setup.
  CreateMediator();
  OCMExpect([header_consumer_ setDefaultSearchEngineName:[OCMArg any]]);

  // Action.
  [mediator_ setUp];

  // Tests.
  EXPECT_OCMOCK_VERIFY(header_consumer_);
  EXPECT_EQ([eligibility_handler_ observerCount], 1);
}

// Tests that the feed visibility depends on the visibility of the discover
// visibility browser agent.
TEST_F(NewTabPageMediatorTest, TestShowAndHideFeed) {
  CreateMediator();
  [mediator_ setUp];
  EXPECT_TRUE([mediator_ isFeedHeaderVisible]);
  [eligibility_handler_
      setEligibility:DiscoverFeedEligibility::kIneligibleReasonUnknown];
  EXPECT_FALSE([mediator_ isFeedHeaderVisible]);
  [eligibility_handler_ setEligibility:DiscoverFeedEligibility::kEligible];
  eligibility_handler_.enabled = false;
  EXPECT_FALSE([mediator_ isFeedHeaderVisible]);
}

// Tests that the mediator updates the Discover feed with the visibility state
// of the feed.
TEST_F(NewTabPageMediatorTest, TestUpdateVisibilityStateOfFeed) {
  CreateMediator();
  [mediator_ setUp];

  UICollectionView* collection_view = [[UICollectionView alloc]
             initWithFrame:CGRectZero
      collectionViewLayout:[[UICollectionViewLayout alloc] init]];
  mediator_.contentCollectionView = collection_view;

  BrowserViewVisibilityStateChangedCallback callback =
      browser_view_visibility_notifier_->GetNotificationCallback();

  // User is on new tab page.
  mediator_.NTPVisible = YES;
  callback.Run(BrowserViewVisibilityState::kAppearing,
               BrowserViewVisibilityState::kNotInViewHierarchy);
  EXPECT_EQ(test_discover_feed_service_->collection_view(), collection_view);
  EXPECT_EQ(test_discover_feed_service_->visibility_state(),
            BrowserViewVisibilityState::kAppearing);

  // User turns off the feed.
  eligibility_handler_.enabled = false;
  callback.Run(BrowserViewVisibilityState::kVisible,
               BrowserViewVisibilityState::kAppearing);
  EXPECT_EQ(test_discover_feed_service_->visibility_state(),
            BrowserViewVisibilityState::kAppearing);

  // User turns the feed back on.
  eligibility_handler_.enabled = true;
  callback.Run(BrowserViewVisibilityState::kCoveredByOmniboxPopup,
               BrowserViewVisibilityState::kVisible);
  EXPECT_EQ(test_discover_feed_service_->visibility_state(),
            BrowserViewVisibilityState::kCoveredByOmniboxPopup);

  // User has navigated away.
  mediator_.NTPVisible = NO;
  callback.Run(BrowserViewVisibilityState::kVisible,
               BrowserViewVisibilityState::kCoveredByOmniboxPopup);
  EXPECT_EQ(test_discover_feed_service_->visibility_state(),
            BrowserViewVisibilityState::kCoveredByOmniboxPopup);
}

// Tests that -notifyLensBadgeDisplayed correctly notifies the tracker.
TEST_F(NewTabPageMediatorTest, TestNotifyLensBadgeDisplayed) {
  CreateMediator();
  EXPECT_CALL(
      mock_tracker_,
      Dismissed(testing::Ref(feature_engagement::kIPHiOSHomepageLensNewBadge)));
  [mediator_ notifyLensBadgeDisplayed];
}

// Tests that -notifyCustomizationBadgeDisplayed correctly notifies the tracker.
TEST_F(NewTabPageMediatorTest, TestNotifyCustomizationBadgeDisplayed) {
  CreateMediator();
  EXPECT_CALL(mock_tracker_,
              Dismissed(testing::Ref(
                  feature_engagement::kIPHiOSHomepageCustomizationNewBadge)));
  [mediator_ notifyCustomizationBadgeDisplayed];
}

// Tests that -checkNewBadgeEligibility notifies the feature engagement tracker
// only when the first run was not recent.
TEST_F(NewTabPageMediatorTest, TestCheckNewBadgeEligibilityNotifiesTracker) {
  CreateMediator();
  // First Run is 1 day old, so the tracker should be notified.
  ForceFirstRunRecency(1);
  EXPECT_CALL(
      mock_tracker_,
      NotifyEvent(
          feature_engagement::events::kIOSFREBadgeHoldbackPeriodElapsed));
  [mediator_ checkNewBadgeEligibility];

  ResetFirstRunSentinel();
}

// Tests that -checkNewBadgeEligibility does not notify the feature engagement
// tracker if it is the First Run.
TEST_F(NewTabPageMediatorTest,
       TestCheckNewBadgeEligibilityDoesNotNotifyTrackerOnFirstRun) {
  CreateMediator();
  // It is the First Run, so the tracker should not be notified.
  ResetFirstRunSentinel();
  EXPECT_CALL(
      mock_tracker_,
      NotifyEvent(
          feature_engagement::events::kIOSFREBadgeHoldbackPeriodElapsed))
      .Times(0);
  [mediator_ checkNewBadgeEligibility];
}

// Tests that the AIM is disabled if the user is not eligible.
TEST_F(NewTabPageMediatorTest, TestAIMNotEligible) {
  SetFuseboxEligible(true);
  // Setup with non eligible.
  EXPECT_CALL(*aim_eligibility_service_,
              RegisterEligibilityChangedCallback(testing::_))
      .WillOnce(testing::Return(base::CallbackListSubscription()));
  CreateMediator(/*with_aim_eligibility_service=*/true);
  EXPECT_CALL(*aim_eligibility_service_, IsAimEligible())
      .WillRepeatedly(testing::Return(false));

  // Consumer should be notified.
  id ntp_consumer = OCMProtocolMock(@protocol(NewTabPageConsumer));
  mediator_.consumer = ntp_consumer;
  OCMExpect([ntp_consumer setAIMAllowed:NO]);
  OCMExpect([header_consumer_ setAIMAllowed:NO]);
  [mediator_ setUp];

  EXPECT_OCMOCK_VERIFY(header_consumer_);
  EXPECT_OCMOCK_VERIFY(ntp_consumer);
  histogram_tester_->ExpectUniqueSample("Omnibox.AimEntrypoint.Shown", false,
                                        1);
}

// Tests that the AIM is enabled if the user is eligible.
TEST_F(NewTabPageMediatorTest, TestAIMEligible) {
  SetFuseboxEligible(true);

  // Setup with eligible.
  EXPECT_CALL(*aim_eligibility_service_,
              RegisterEligibilityChangedCallback(testing::_))
      .WillOnce(testing::Return(base::CallbackListSubscription()));
  CreateMediator(/*with_aim_eligibility_service=*/true);
  EXPECT_CALL(*aim_eligibility_service_, IsAimEligible())
      .WillRepeatedly(testing::Return(true));

  // Consumer should be notified.
  id ntp_consumer = OCMProtocolMock(@protocol(NewTabPageConsumer));
  mediator_.consumer = ntp_consumer;
  OCMExpect([ntp_consumer setAIMAllowed:YES]);
  OCMExpect([ntp_consumer setAIMTitle:[OCMArg isNotNil]
                                 icon:[OCMArg isNotNil]
                   accessibilityLabel:[OCMArg isNotNil]]);
  OCMExpect([header_consumer_ setAIMAllowed:YES]);
  [mediator_ setUp];

  EXPECT_OCMOCK_VERIFY(header_consumer_);
  EXPECT_OCMOCK_VERIFY(ntp_consumer);
  histogram_tester_->ExpectUniqueSample("Omnibox.AimEntrypoint.Shown", true, 1);
}

// Tests that NTP modules are not updated if AIM eligibility changes before
// setup.
TEST_F(NewTabPageMediatorTest, TestAIMBecomeEligibleBeforeSetUp) {
  SetFuseboxEligible(true);

  // Setup with non eligible.
  base::RepeatingClosure callback;
  EXPECT_CALL(*aim_eligibility_service_,
              RegisterEligibilityChangedCallback(testing::_))
      .WillOnce([&](base::RepeatingClosure c) {
        callback = c;
        return base::CallbackListSubscription();
      });

  bool is_eligible = false;
  EXPECT_CALL(*aim_eligibility_service_, IsAimEligible()).WillRepeatedly([&]() {
    return is_eligible;
  });

  CreateMediator(/*with_aim_eligibility_service=*/true);

  id ntp_consumer = OCMProtocolMock(@protocol(NewTabPageConsumer));
  mediator_.consumer = ntp_consumer;
  id ntp_content_delegate =
      OCMProtocolMock(@protocol(NewTabPageContentDelegate));
  mediator_.NTPContentDelegate = ntp_content_delegate;

  // Eligibility changes to true before setup.
  is_eligible = true;
  OCMReject([ntp_content_delegate updateModuleVisibility]);
  OCMExpect([ntp_consumer setAIMAllowed:YES]);
  OCMExpect([header_consumer_ setAIMAllowed:YES]);
  callback.Run();
  // Consumer are updated but modules are not.
  EXPECT_OCMOCK_VERIFY(ntp_content_delegate);
  histogram_tester_->ExpectTotalCount("Omnibox.AimEntrypoint.Shown", 0);

  // Consumer are updated during setup.
  OCMExpect([ntp_consumer setAIMAllowed:YES]);
  OCMExpect([header_consumer_ setAIMAllowed:YES]);
  [mediator_ setUp];

  EXPECT_OCMOCK_VERIFY(header_consumer_);
  EXPECT_OCMOCK_VERIFY(ntp_consumer);
  histogram_tester_->ExpectUniqueSample("Omnibox.AimEntrypoint.Shown", true, 1);
}

// Tests that NTP modules are updated if AIM eligibility changes after setup.
TEST_F(NewTabPageMediatorTest, TestAIMBecomeEligibleAfterSetUp) {
  SetFuseboxEligible(true);

  // Setup with non eligible.
  base::RepeatingClosure callback;
  EXPECT_CALL(*aim_eligibility_service_,
              RegisterEligibilityChangedCallback(testing::_))
      .WillOnce([&](base::RepeatingClosure c) {
        callback = c;
        return base::CallbackListSubscription();
      });

  bool is_eligible = false;
  EXPECT_CALL(*aim_eligibility_service_, IsAimEligible()).WillRepeatedly([&]() {
    return is_eligible;
  });

  CreateMediator(/*with_aim_eligibility_service=*/true);

  // Setup with non eligible.
  id ntp_consumer = OCMProtocolMock(@protocol(NewTabPageConsumer));
  mediator_.consumer = ntp_consumer;
  id ntp_content_delegate =
      OCMProtocolMock(@protocol(NewTabPageContentDelegate));
  mediator_.NTPContentDelegate = ntp_content_delegate;
  [mediator_ setUp];
  histogram_tester_->ExpectUniqueSample("Omnibox.AimEntrypoint.Shown", false,
                                        1);

  // Becomes eligible after setup, modules should be updated.
  is_eligible = true;
  OCMExpect([ntp_consumer setAIMAllowed:YES]);
  OCMExpect([header_consumer_ setAIMAllowed:YES]);
  OCMExpect([ntp_content_delegate updateModuleVisibility]);
  callback.Run();

  EXPECT_OCMOCK_VERIFY(header_consumer_);
  EXPECT_OCMOCK_VERIFY(ntp_consumer);
  EXPECT_OCMOCK_VERIFY(ntp_content_delegate);
  histogram_tester_->ExpectBucketCount("Omnibox.AimEntrypoint.Shown", false, 1);
  histogram_tester_->ExpectBucketCount("Omnibox.AimEntrypoint.Shown", true, 1);
  histogram_tester_->ExpectTotalCount("Omnibox.AimEntrypoint.Shown", 2);
}

// Tests that when `AimButtonRefactorArm::kAimAsMvt` is enabled,
// `NewTabPageMediator` still updates AIM availability on consumers and modules
// but skips pushing unused AIM title/icon updates and recording entrypoint
// visibility or icon source metrics (owned by `MostVisitedTilesMediator`).
TEST_F(NewTabPageMediatorTest, TestAIMAsMvtSkipsEntrypointMetricsAndTitleIcon) {
  SetFuseboxEligible(true);

  scoped_feature_list_.InitAndEnableFeatureWithParameters(
      kAimButtonRefactor,
      {{kAimButtonRefactorArmParam, base::NumberToString(static_cast<int>(
                                        AimButtonRefactorArm::kAimAsMvt))}});

  base::RepeatingClosure callback;
  EXPECT_CALL(*aim_eligibility_service_,
              RegisterEligibilityChangedCallback(testing::_))
      .WillOnce([&callback](base::RepeatingClosure c) {
        callback = c;
        return base::CallbackListSubscription();
      });

  bool is_eligible = false;
  EXPECT_CALL(*aim_eligibility_service_, IsAimEligible())
      .WillRepeatedly([&is_eligible]() { return is_eligible; });

  CreateMediator(/*with_aim_eligibility_service=*/true);

  id ntp_consumer = OCMProtocolMock(@protocol(NewTabPageConsumer));
  mediator_.consumer = ntp_consumer;
  id ntp_content_delegate =
      OCMProtocolMock(@protocol(NewTabPageContentDelegate));
  mediator_.NTPContentDelegate = ntp_content_delegate;

  OCMReject([ntp_consumer setAIMTitle:[OCMArg any]
                                 icon:[OCMArg any]
                   accessibilityLabel:[OCMArg any]]);
  OCMExpect([ntp_consumer setAIMAllowed:NO]);
  OCMExpect([header_consumer_ setAIMAllowed:NO]);
  [mediator_ setUp];

  EXPECT_OCMOCK_VERIFY(header_consumer_);
  EXPECT_OCMOCK_VERIFY(ntp_consumer);
  histogram_tester_->ExpectTotalCount("Omnibox.AimEntrypoint.Shown", 0);
  histogram_tester_->ExpectTotalCount("Omnibox.AiModePageAction.IconSource", 0);

  // Becoming eligible after setup updates availability and modules without
  // pushing AIM title/icon or logging duplicate entrypoint metrics.
  ASSERT_TRUE(callback);
  is_eligible = true;
  OCMExpect([ntp_consumer setAIMAllowed:YES]);
  OCMExpect([header_consumer_ setAIMAllowed:YES]);
  OCMExpect([ntp_content_delegate updateModuleVisibility]);
  callback.Run();

  EXPECT_OCMOCK_VERIFY(header_consumer_);
  EXPECT_OCMOCK_VERIFY(ntp_consumer);
  EXPECT_OCMOCK_VERIFY(ntp_content_delegate);
  histogram_tester_->ExpectTotalCount("Omnibox.AimEntrypoint.Shown", 0);
  histogram_tester_->ExpectTotalCount("Omnibox.AiModePageAction.IconSource", 0);
}

// Tests that fetchCustomBackground ignores duplicate requests for the same URL.
TEST_F(NewTabPageMediatorTest, TestFetchCustomBackground_DuplicateRequest) {
  CreateMediator();
  [mediator_ setUp];

  sync_pb::NtpCustomBackground background;
  background.set_url("https://example.com/image.jpg");

  MockImageFetcherService* mock_image_fetcher_service =
      static_cast<MockImageFetcherService*>(
          ImageFetcherServiceFactory::GetForProfile(profile_.get()));

  image_fetcher::MockImageFetcher* mock_image_fetcher =
      mock_image_fetcher_service->mock_image_fetcher();

  EXPECT_CALL(*mock_image_fetcher_service, GetImageFetcher(testing::_))
      .WillRepeatedly(testing::Return(mock_image_fetcher));

  EXPECT_CALL(*mock_image_fetcher, FetchImageAndData_(testing::_, testing::_,
                                                      testing::_, testing::_))
      .Times(2);  // Once for full image, once for thumbnail.

  [mediator_ fetchCustomBackground:background];
  [mediator_ fetchCustomBackground:background];
}

// Tests that fetchCustomBackground reinitiates fetches when a new URL is
// requested.
TEST_F(NewTabPageMediatorTest, TestFetchCustomBackground_NewURL) {
  CreateMediator();
  [mediator_ setUp];

  sync_pb::NtpCustomBackground background1;
  background1.set_url("https://example.com/image1.jpg");
  sync_pb::NtpCustomBackground background2;
  background2.set_url("https://example.com/image2.jpg");

  MockImageFetcherService* mock_image_fetcher_service =
      static_cast<MockImageFetcherService*>(
          ImageFetcherServiceFactory::GetForProfile(profile_.get()));

  image_fetcher::MockImageFetcher* mock_image_fetcher =
      mock_image_fetcher_service->mock_image_fetcher();

  EXPECT_CALL(*mock_image_fetcher_service, GetImageFetcher(testing::_))
      .WillRepeatedly(testing::Return(mock_image_fetcher));

  EXPECT_CALL(*mock_image_fetcher, FetchImageAndData_(testing::_, testing::_,
                                                      testing::_, testing::_))
      .Times(4);  // Once for full image, once for thumbnail for each URL.

  [mediator_ fetchCustomBackground:background1];
  [mediator_ fetchCustomBackground:background2];
}

// Tests that the scroll consumer receives feed bottom inset updates from
// `FullscreenBrowserAgent` when ChromeNextIa is enabled.
TEST_F(NewTabPageMediatorTest, TestFeedBottomInsetWithChromeNextIa) {
  scoped_feature_list_.InitAndEnableFeature(kChromeNextIa);
  FullscreenBrowserAgent::CreateForBrowser(browser_.get());
  FullscreenBrowserAgent* fullscreen_browser_agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());
  CreateMediator(/*with_aim_eligibility_service=*/false,
                 fullscreen_browser_agent);

  id scroll_consumer = OCMProtocolMock(@protocol(NewTabPageScrollConsumer));
  OCMExpect([scroll_consumer
      setFeedBottomInset:fullscreen_browser_agent->max_insets().bottom]);

  mediator_.scrollConsumer = scroll_consumer;

  EXPECT_OCMOCK_VERIFY(scroll_consumer);
}

// Tests that the scroll consumer receives restoreScrollPosition updates when
// restoreNTPScrollPositionForWebState is called.
TEST_F(NewTabPageMediatorTest, TestRestoreNTPScrollPosition) {
  CreateMediator(/*with_aim_eligibility_service=*/false);
  std::unique_ptr<web::FakeWebState> web_state =
      std::make_unique<web::FakeWebState>();
  NewTabPageTabHelper::CreateForWebState(web_state.get());
  constexpr CGFloat kTestScrollPosition = 123.0;
  NewTabPageTabHelper::FromWebState(web_state.get())
      ->SetNTPScrollPosition(kTestScrollPosition);

  id scroll_consumer = OCMProtocolMock(@protocol(NewTabPageScrollConsumer));
  OCMExpect([scroll_consumer restoreScrollPosition:kTestScrollPosition]);

  mediator_.scrollConsumer = scroll_consumer;
  [mediator_ restoreNTPScrollPositionForWebState:web_state.get()];

  EXPECT_OCMOCK_VERIFY(scroll_consumer);
}

// Tests that the consumer receives incognito availability updates when set and
// when `kIncognitoModeAvailability` changes.
TEST_F(NewTabPageMediatorTest, TestIncognitoAvailabilityPrefUpdates) {
  CreateMediator(/*with_aim_eligibility_service=*/false);

  id ntp_consumer = OCMProtocolMock(@protocol(NewTabPageConsumer));
  OCMExpect([ntp_consumer setIncognitoAllowed:YES]);
  mediator_.consumer = ntp_consumer;
  EXPECT_OCMOCK_VERIFY(ntp_consumer);

  [mediator_ setUp];

  OCMExpect([ntp_consumer setIncognitoAllowed:NO]);
  profile_->GetTestingPrefService()->SetSupervisedUserPref(
      policy::policy_prefs::kIncognitoModeAvailability,
      base::Value(static_cast<int>(IncognitoModePrefs::kDisabled)));
  EXPECT_OCMOCK_VERIFY(ntp_consumer);

  OCMExpect([ntp_consumer setIncognitoAllowed:YES]);
  profile_->GetTestingPrefService()->RemoveSupervisedUserPref(
      policy::policy_prefs::kIncognitoModeAvailability);
  EXPECT_OCMOCK_VERIFY(ntp_consumer);

  OCMExpect([ntp_consumer setIncognitoAllowed:YES]);
  profile_->GetTestingPrefService()->SetManagedPref(
      policy::policy_prefs::kIncognitoModeAvailability,
      base::Value(static_cast<int>(IncognitoModePrefs::kForced)));
  EXPECT_OCMOCK_VERIFY(ntp_consumer);

  OCMExpect([ntp_consumer setIncognitoAllowed:NO]);
  profile_->GetTestingPrefService()->SetManagedPref(
      policy::policy_prefs::kIncognitoModeAvailability,
      base::Value(static_cast<int>(IncognitoModePrefs::kDisabled)));
  EXPECT_OCMOCK_VERIFY(ntp_consumer);
}
