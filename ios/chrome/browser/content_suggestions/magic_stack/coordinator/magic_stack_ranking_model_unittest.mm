// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/content_suggestions/magic_stack/coordinator/magic_stack_ranking_model.h"

#import <cstdint>
#import <memory>
#import <optional>
#import <string>
#import <string_view>
#import <utility>
#import <vector>

#import "base/functional/callback.h"
#import "base/ios/block_types.h"
#import "base/json/values_util.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/scoped_refptr.h"
#import "base/run_loop.h"
#import "base/test/ios/wait_util.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_command_line.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "base/test/test_timeouts.h"
#import "base/threading/thread_restrictions.h"
#import "base/time/time.h"
#import "base/values.h"
#import "components/bookmarks/browser/bookmark_model.h"
#import "components/bookmarks/test/test_bookmark_client.h"
#import "components/commerce/core/commerce_feature_list.h"
#import "components/commerce/core/mock_shopping_service.h"
#import "components/commerce/core/test_utils.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "components/history/core/browser/history_service.h"
#import "components/image_fetcher/core/image_data_fetcher.h"
#import "components/ntp_tiles/icon_cacher.h"
#import "components/ntp_tiles/most_visited_sites.h"
#import "components/ntp_tiles/pref_names.h"
#import "components/prefs/pref_service.h"
#import "components/prefs/scoped_user_pref_update.h"
#import "components/safe_browsing/core/common/safe_browsing_prefs.h"
#import "components/segmentation_platform/embedder/home_modules/constants.h"
#import "components/segmentation_platform/embedder/home_modules/tips_manager/constants.h"
#import "components/segmentation_platform/embedder/home_modules/tips_manager/signal_constants.h"
#import "components/segmentation_platform/public/constants.h"
#import "components/segmentation_platform/public/features.h"
#import "components/segmentation_platform/public/input_context.h"
#import "components/segmentation_platform/public/prediction_options.h"
#import "components/segmentation_platform/public/proto/output_config.pb.h"
#import "components/segmentation_platform/public/proto/prediction_result.pb.h"
#import "components/segmentation_platform/public/result.h"
#import "components/segmentation_platform/public/segmentation_platform_service.h"
#import "components/segmentation_platform/public/testing/mock_segmentation_platform_service.h"
#import "components/segmentation_platform/public/types/processed_value.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/signin/public/base/signin_pref_names.h"
#import "components/sync_preferences/testing_pref_service_syncable.h"
#import "components/ukm/test_ukm_recorder.h"
#import "ios/chrome/browser/commerce/model/shopping_service_factory.h"
#import "ios/chrome/browser/content_suggestions/magic_stack/coordinator/magic_stack_ranking_model+testing.h"
#import "ios/chrome/browser/content_suggestions/magic_stack/coordinator/magic_stack_ranking_model_delegate.h"
#import "ios/chrome/browser/content_suggestions/magic_stack/ui/magic_stack_module.h"
#import "ios/chrome/browser/content_suggestions/model/content_suggestions_metrics_constants.h"
#import "ios/chrome/browser/content_suggestions/model/content_suggestions_metrics_recorder.h"
#import "ios/chrome/browser/content_suggestions/most_visited_tiles/coordinator/most_visited_tiles_mediator.h"
#import "ios/chrome/browser/content_suggestions/most_visited_tiles/ui/most_visited_item.h"
#import "ios/chrome/browser/content_suggestions/most_visited_tiles/ui/most_visited_tiles_config.h"
#import "ios/chrome/browser/content_suggestions/price_tracking_promo/coordinator/price_tracking_promo_mediator+testing.h"
#import "ios/chrome/browser/content_suggestions/price_tracking_promo/coordinator/price_tracking_promo_mediator.h"
#import "ios/chrome/browser/content_suggestions/price_tracking_promo/ui/price_tracking_promo_config.h"
#import "ios/chrome/browser/content_suggestions/public/content_suggestions_constants.h"
#import "ios/chrome/browser/content_suggestions/safety_check/coordinator/safety_check_magic_stack_mediator.h"
#import "ios/chrome/browser/content_suggestions/safety_check/coordinator/safety_check_magic_stack_mediator_delegate.h"
#import "ios/chrome/browser/content_suggestions/set_up_list/coordinator/set_up_list_mediator.h"
#import "ios/chrome/browser/content_suggestions/set_up_list/public/set_up_list_utils.h"
#import "ios/chrome/browser/content_suggestions/set_up_list/ui/set_up_list_consumer.h"
#import "ios/chrome/browser/content_suggestions/shortcuts/coordinator/shortcuts_mediator.h"
#import "ios/chrome/browser/content_suggestions/shortcuts/ui/shortcuts_action_item.h"
#import "ios/chrome/browser/content_suggestions/shortcuts/ui/shortcuts_tile_view.h"
#import "ios/chrome/browser/content_suggestions/tab_resumption/coordinator/tab_resumption_mediator.h"
#import "ios/chrome/browser/content_suggestions/tab_resumption/coordinator/tab_resumption_mediator_delegate.h"
#import "ios/chrome/browser/content_suggestions/tab_resumption/ui/tab_resumption_config.h"
#import "ios/chrome/browser/content_suggestions/tips/coordinator/tips_magic_stack_mediator.h"
#import "ios/chrome/browser/content_suggestions/tips/coordinator/tips_magic_stack_mediator_delegate.h"
#import "ios/chrome/browser/content_suggestions/ui/content_suggestions_consumer.h"
#import "ios/chrome/browser/default_browser/model/utils_test_support.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_large_icon_cache_factory.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_large_icon_service_factory.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/first_run/model/first_run.h"
#import "ios/chrome/browser/history/model/history_service_factory.h"
#import "ios/chrome/browser/intelligence/bwg/model/fake_gemini_service.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/level_up/model/level_up_service.h"
#import "ios/chrome/browser/level_up/model/level_up_service_factory.h"
#import "ios/chrome/browser/ntp/model/set_up_list_prefs.h"
#import "ios/chrome/browser/ntp/public/home_start_data_source.h"
#import "ios/chrome/browser/ntp/shared/metrics/feed_metrics_constants.h"
#import "ios/chrome/browser/reading_list/model/reading_list_model_factory.h"
#import "ios/chrome/browser/reading_list/model/reading_list_test_utils.h"
#import "ios/chrome/browser/safety_check/model/ios_chrome_safety_check_manager_factory.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/segmentation_platform/model/segmentation_platform_service_factory.h"
#import "ios/chrome/browser/segmentation_platform/model/ukm_data_manager_test_utils.h"
#import "ios/chrome/browser/segmentation_platform/model/ukm_database_client.h"
#import "ios/chrome/browser/shared/coordinator/scene/test/fake_scene_state.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/model/utils/first_run_test_util.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/start_surface/ui_bundled/start_surface_recent_tab_browser_agent.h"
#import "ios/chrome/browser/sync/model/mock_sync_service_utils.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/tips_manager/model/tips_manager_ios.h"
#import "ios/chrome/browser/tips_manager/model/tips_manager_ios_factory.h"
#import "ios/chrome/browser/url_loading/model/fake_url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_notifier_browser_agent.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/providers/app_store_bundle/test_app_store_bundle_service.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "url/gurl.h"

using set_up_list_prefs::SetUpListItemState;

namespace {

std::unique_ptr<KeyedService> BuildFeatureEngagementMockTracker(
    ProfileIOS& profile) {
  // Allow `ShortcutsMediator` to query tracker initialization state and
  // `WouldTriggerHelpUI()` without causing log noise.
  auto tracker = std::make_unique<feature_engagement::test::MockTracker>();
  EXPECT_CALL(*tracker, IsInitialized()).Times(testing::AnyNumber());
  EXPECT_CALL(*tracker, AddOnInitializedCallback(testing::_))
      .Times(testing::AnyNumber());
  EXPECT_CALL(*tracker, WouldTriggerHelpUI(testing::Ref(
                            feature_engagement::kIPHWhatsNewUpdatedFeature)))
      .Times(testing::AnyNumber());
  return std::move(tracker);
}

// Triggers a Magic Stack ranking fetch and returns the `InputContext` passed
// to the segmentation service for ephemeral card classification.
scoped_refptr<segmentation_platform::InputContext>
FetchEphemeralCardInputContext(
    MagicStackRankingModel* ranking_model,
    segmentation_platform::MockSegmentationPlatformService&
        mock_segmentation_service) {
  scoped_refptr<segmentation_platform::InputContext> captured_context;
  EXPECT_CALL(
      mock_segmentation_service,
      GetClassificationResult(segmentation_platform::kIosModuleRankerKey,
                              testing::_, testing::_, testing::_))
      .Times(testing::AnyNumber());
  EXPECT_CALL(mock_segmentation_service,
              GetClassificationResult(
                  segmentation_platform::kEphemeralHomeModuleBackendKey,
                  testing::_, testing::_, testing::_))
      .WillOnce(testing::SaveArg<2>(&captured_context));
  [ranking_model fetchLatestMagicStackRanking];
  testing::Mock::VerifyAndClearExpectations(&mock_segmentation_service);
  return captured_context;
}

// Builds a `MultiClassClassifier` `AnnotatedNumericResult` with `kSucceeded`
// status and the given ordered `(label, score)` pairs.
segmentation_platform::AnnotatedNumericResult MakeAnnotatedNumericResult(
    const std::vector<std::pair<std::string, float>>& label_scores) {
  constexpr float kDefaultRankerThreshold = -99999.0f;
  segmentation_platform::AnnotatedNumericResult result(
      segmentation_platform::PredictionStatus::kSucceeded);
  segmentation_platform::proto::Predictor::MultiClassClassifier* classifier =
      result.result.mutable_output_config()
          ->mutable_predictor()
          ->mutable_multi_class_classifier();
  classifier->set_top_k_outputs(static_cast<int64_t>(label_scores.size()));
  classifier->set_threshold(kDefaultRankerThreshold);
  for (const auto& [label, score] : label_scores) {
    classifier->add_class_labels(label);
    result.result.add_result(score);
  }
  return result;
}

// Stubs a single `GetAnnotatedNumericResult` call for `kIosModuleRankerKey` to
// synchronously respond with `result`.
void ExpectAnnotatedNumericResult(
    segmentation_platform::MockSegmentationPlatformService& service,
    segmentation_platform::AnnotatedNumericResult result) {
  EXPECT_CALL(service, GetAnnotatedNumericResult(
                           segmentation_platform::kIosModuleRankerKey,
                           testing::_, testing::_, testing::_))
      .WillOnce([result = std::move(result)](
                    const std::string&,
                    const segmentation_platform::PredictionOptions&,
                    scoped_refptr<segmentation_platform::InputContext>,
                    segmentation_platform::AnnotatedNumericResultCallback cb) {
        std::move(cb).Run(result);
      });
}

// Returns the ordered `ContentSuggestionsModuleType` list extracted from
// `modules`.
std::vector<ContentSuggestionsModuleType> ModuleTypesFromRank(
    NSArray<MagicStackModule*>* modules) {
  std::vector<ContentSuggestionsModuleType> types;
  types.reserve(modules.count);
  for (MagicStackModule* config in modules) {
    types.push_back(config.type);
  }
  return types;
}

// `FakeGeminiService` subclass that records enterprise eligibility check calls.
class RecordingFakeGeminiService : public FakeGeminiService {
 public:
  void CheckGeminiEnterpriseEligibilityIfNeeded() override {
    ++enterprise_eligibility_check_count_;
    FakeGeminiService::CheckGeminiEnterpriseEligibilityIfNeeded();
  }

  int enterprise_eligibility_check_count() const {
    return enterprise_eligibility_check_count_;
  }

 private:
  int enterprise_eligibility_check_count_ = 0;
};

// Updates the stored `kLastObservedTime` for `signal` in `pref_service` so
// recency-window expiration can be verified deterministically.
void SetTipsManagerSignalTimestamp(PrefService* pref_service,
                                   std::string_view signal,
                                   base::Time timestamp) {
  ScopedDictPrefUpdate update(pref_service,
                              segmentation_platform::kTipsSignalHistory);
  base::DictValue* signal_history = update->FindDict(signal);
  ASSERT_TRUE(signal_history);
  signal_history->Set(segmentation_platform::kLastObservedTime,
                      base::TimeToValue(timestamp));
}

}  // namespace

// Fake HomeStartDataSource returning a configurable Start surface state.
@interface FakeHomeStartDataSource : NSObject <HomeStartDataSource>
@property(nonatomic, assign) BOOL startSurface;
@end

@implementation FakeHomeStartDataSource

- (BOOL)isStartSurface {
  return self.startSurface;
}

@end

// Expose -addConsumer: to validate consumer calls.
@interface SetUpListMediator (Testing)
- (void)addConsumer:(id<SetUpListConsumer>)consumer;
@end

// Fake subclass of SetUpListMediator to easily allow for Set Up List to be
// shown.
@interface FakeSetUpListMediator : SetUpListMediator

// Allows enabling or disabling the SetUpList.
@property(nonatomic, assign) BOOL shouldShowSetUpList;

@end

@implementation FakeSetUpListMediator
@end

// Fake subclass of TabResumptionMediator to override item config construction.
@interface FakeTabResumptionMediator : TabResumptionMediator
// Optional override for `itemConfig` used to test local vs. synced tabs.
@property(nonatomic, strong) TabResumptionConfig* overrideItemConfig;
// When YES, `itemConfig` returns nil to simulate an in-flight async fetch.
@property(nonatomic, assign) BOOL returnNilItemConfig;
@end

@implementation FakeTabResumptionMediator {
  TabResumptionConfig* _config;
}

- (TabResumptionConfig*)itemConfig {
  if (self.returnNilItemConfig) {
    return nil;
  }
  if (self.overrideItemConfig) {
    return self.overrideItemConfig;
  }
  if (!_config) {
    _config = [[TabResumptionConfig alloc] initWithItemType:kMostRecentTab];
    _config.tabURL = GURL("http://test.com");
  }
  return _config;
}

- (void)fetchLastTabResumptionItem {
}

@end

// Fake subclass of MostVisitedTilesMediator to override item config
// construction.
@interface FakeMostVisitedTilesMediator : MostVisitedTilesMediator
@end

@implementation FakeMostVisitedTilesMediator {
  MostVisitedTilesConfig* _config;
}

- (MostVisitedTilesConfig*)mostVisitedConfig {
  if (!_config) {
    _config = [[MostVisitedTilesConfig alloc]
        initWithLayoutGuideCenter:[[LayoutGuideCenter alloc] init]];
    _config.mostVisitedItems = @[ [[MostVisitedItem alloc] init] ];
  }
  return _config;
}

@end

// Fake MagicStackRankingModelDelegate receiver to validate results sent by
// MagicStackRankingModel.
@interface FakeMagicStackRankingModelDelegate
    : NSObject <MagicStackRankingModelDelegate>
@property(strong, nonatomic) NSArray<MagicStackModule*>* rank;
@property(nonatomic, assign) NSUInteger rankingOrderCallbackCount;
@property(strong, nonatomic) MagicStackModule* lastInsertedItem;
@property(nonatomic, assign) NSUInteger lastInsertionIndex;
@property(strong, nonatomic) MagicStackModule* lastReplacedItem;
@property(strong, nonatomic) MagicStackModule* lastReplacingItem;
// Sets a one-shot callback invoked when `-didGetLatestRankingOrder:` fires.
- (void)setRankingOrderCallback:(base::OnceClosure)callback;
@end

@implementation FakeMagicStackRankingModelDelegate {
  base::OnceClosure _rankingOrderCallback;
}

- (void)setRankingOrderCallback:(base::OnceClosure)callback {
  _rankingOrderCallback = std::move(callback);
}

- (void)magicStackRankingModel:(MagicStackRankingModel*)model
      didGetLatestRankingOrder:(NSArray<MagicStackModule*>*)rank {
  _rank = rank;
  _rankingOrderCallbackCount++;
  if (_rankingOrderCallback) {
    std::move(_rankingOrderCallback).Run();
  }
}
- (void)magicStackRankingModel:(MagicStackRankingModel*)model
                 didInsertItem:(MagicStackModule*)item
                       atIndex:(NSUInteger)index {
  _lastInsertedItem = item;
  _lastInsertionIndex = index;
}
- (void)magicStackRankingModel:(MagicStackRankingModel*)model
                didReplaceItem:(MagicStackModule*)oldItem
                      withItem:(MagicStackModule*)item {
  _lastReplacedItem = oldItem;
  _lastReplacingItem = item;
}

- (void)magicStackRankingModel:(MagicStackRankingModel*)model
                 didRemoveItem:(MagicStackModule*)item
                       animate:(BOOL)animate
                withCompletion:(ProceduralBlock)completion {
}

- (void)magicStackRankingModel:(MagicStackRankingModel*)model
            didReconfigureItem:(MagicStackModule*)item {
}

@end

// Expose -hasReceivedMagicStackResponse for waiting for ranking to return.
@interface MagicStackRankingModel (Testing) <
    SafetyCheckMagicStackMediatorDelegate,
    TabResumptionMediatorDelegate,
    TipsMagicStackMediatorDelegate>
@property(nonatomic, assign, readonly) BOOL hasReceivedMagicStackResponse;
@property(nonatomic, assign, readonly) BOOL hasReceivedEphemericalCardResponse;
@end

// Testing Suite for MagicStackRankingModel
class MagicStackRankingModelTest : public PlatformTest {
 public:
  void SetUp() override {
    scoped_command_line_.GetProcessCommandLine()->AppendSwitchASCII(
        segmentation_platform::kEphemeralModuleBackendRankerTestOverride,
        "price_tracking_notification_promo");

    segmentation_test_utils_ =
        std::make_unique<segmentation_platform::UkmDataManagerTestUtils>(
            &ukm_recorder_);
    segmentation_test_utils_->PreProfileInit({});

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(ios::HistoryServiceFactory::GetInstance(),
                              ios::HistoryServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateMockSyncService));
    builder.AddTestingFactory(
        segmentation_platform::SegmentationPlatformServiceFactory::
            GetInstance(),
        base::BindOnce(&MagicStackRankingModelTest::SetUpEnvironment,
                       base::Unretained(this))
            .Then(segmentation_platform::SegmentationPlatformServiceFactory::
                      GetDefaultFactory()));
    builder.AddTestingFactory(
        ReadingListModelFactory::GetInstance(),
        ReadingListModelTestingFactoryWithFakeStorage({}));
    builder.AddTestingFactory(
        feature_engagement::TrackerFactory::GetInstance(),
        base::BindOnce(&BuildFeatureEngagementMockTracker));
    builder.AddTestingFactory(
        IOSChromeLargeIconServiceFactory::GetInstance(),
        IOSChromeLargeIconServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        commerce::ShoppingServiceFactory::GetInstance(),
        base::BindOnce(&commerce::MockShoppingService::Build));
    builder.AddTestingFactory(TipsManagerIOSFactory::GetInstance(),
                              TipsManagerIOSFactory::GetDefaultFactory());

    profile_ = profile_manager_.AddProfileWithBuilder(std::move(builder));

    browser_ = std::make_unique<TestBrowser>(GetProfile());

    // Necessary set up for kIOSSetUpList.
    GetProfile()->GetPrefs()->SetBoolean(
        ntp_tiles::prefs::kTipsHomeModuleEnabled, true);
    ClearDefaultBrowserPromoData();
    WriteFirstRunSentinel();

    AuthenticationService* authenticationService =
        AuthenticationServiceFactory::GetForProfile(GetProfile());
    signin::IdentityManager* identityManager =
        IdentityManagerFactory::GetForProfile(GetProfile());

    UrlLoadingNotifierBrowserAgent::CreateForBrowser(browser_.get());
    FakeUrlLoadingBrowserAgent::InjectForBrowser(browser_.get());
    url_loader_ = FakeUrlLoadingBrowserAgent::FromUrlLoadingBrowserAgent(
        UrlLoadingBrowserAgent::FromBrowser(browser_.get()));
    StartSurfaceRecentTabBrowserAgent::CreateForBrowser(browser_.get());

    ReadingListModel* readingListModel =
        ReadingListModelFactory::GetForProfile(GetProfile());
    feature_engagement::Tracker* tracker =
        feature_engagement::TrackerFactory::GetForProfile(GetProfile());
    _shortcutsMediator = [[ShortcutsMediator alloc]
        initWithReadingListModel:readingListModel
        featureEngagementTracker:(feature_engagement::Tracker*)tracker
                 identityManager:identityManager];
    _setUpListMediator = [[FakeSetUpListMediator alloc]
          initWithPrefService:GetProfile()->GetPrefs()
              identityManager:identityManager
                   sceneState:scene_state_
        isDefaultSearchEngine:NO
         priceTrackingEnabled:NO];
    _setUpListMediator.shouldShowSetUpList = YES;
    _tabResumptionMediator = [[FakeTabResumptionMediator alloc]
              initWithLocalState:GetLocalState()
                     prefService:GetProfile()->GetPrefs()
                 identityManager:identityManager
                         browser:browser_.get()
        optimizationGuideService:nil
                 shoppingService:nil];
    history::HistoryService* history_service =
        ios::HistoryServiceFactory::GetForProfile(GetProfile());
    favicon::LargeIconService* large_icon_service =
        IOSChromeLargeIconServiceFactory::GetForProfile(GetProfile());
    LargeIconCache* cache =
        IOSChromeLargeIconCacheFactory::GetForProfile(GetProfile());
    std::unique_ptr<ntp_tiles::MostVisitedSites> most_visited_sites =
        std::make_unique<ntp_tiles::MostVisitedSites>(
            &pref_service_, /*identity_manager=*/nullptr,
            /*supervised_user_service=*/nullptr,
            /*supervised_user_url_filtering_service=*/nullptr,
            /*top_sites=*/nullptr,
            /*popular_sites=*/nullptr,
            /*custom_links=*/nullptr,
            /*managed_custom_links=*/nullptr, /*icon_cacher=*/nullptr,
            /*is_default_chrome_app_migrated=*/true);
    _mostVisitedTilesMediator = [[FakeMostVisitedTilesMediator alloc]
        initWithMostVisitedSite:std::move(most_visited_sites)
                 historyService:history_service
                    prefService:GetProfile()->GetPrefs()
               largeIconService:large_icon_service
                 largeIconCache:cache
         URLLoadingBrowserAgent:url_loader_
          accountManagerService:nullptr
              engagementTracker:tracker
              layoutGuideCenter:nil
            aiModeButtonService:nil];

    _safetyCheckMediator = [[SafetyCheckMagicStackMediator alloc]
        initWithSafetyCheckManager:IOSChromeSafetyCheckManagerFactory::
                                       GetForProfile(GetProfile())
                        localState:GetLocalState()
                         userState:GetProfile()->GetPrefs()
                      profileState:nil];

    shopping_service_ = std::make_unique<commerce::MockShoppingService>();
    bookmark_model_ = bookmarks::TestBookmarkClient::CreateModel();
    app_store_bundle_service_ = std::make_unique<TestAppStoreBundleService>();

    _tipsMediator = [[TipsMagicStackMediator
        alloc] initWithIdentifier:segmentation_platform::TipIdentifier::kUnknown
                    profilePrefService:GetProfile()->GetPrefs()
                       shoppingService:shopping_service_.get()
                         bookmarkModel:bookmark_model_.get()
                          imageFetcher:
                              std::make_unique<image_fetcher::ImageDataFetcher>(
                                  GetProfile()->GetSharedURLLoaderFactory())
        backgroundCustomizationService:nullptr
                 localStatePrefService:GetLocalState()
                 authenticationService:AuthenticationServiceFactory::
                                           GetForProfile(GetProfile())];

    _priceTrackingPromoMediator = [[PriceTrackingPromoMediator alloc]
        initWithShoppingService:commerce::ShoppingServiceFactory::GetForProfile(
                                    GetProfile())
                  bookmarkModel:nil
                   imageFetcher:nil
                    prefService:GetProfile()->GetPrefs()
                     localState:GetLocalState()
        pushNotificationService:nil
          authenticationService:nil
                  faviconLoader:nil];

    PriceTrackingPromoConfig* config = [[PriceTrackingPromoConfig alloc] init];
    [_priceTrackingPromoMediator setPriceTrackingPromoConfigForTesting:config];

    _magicStackRankingModel = [[MagicStackRankingModel alloc]
           initWithSegmentationService:segmentation_platform::
                                           SegmentationPlatformServiceFactory::
                                               GetForProfile(GetProfile())
                       shoppingService:commerce::ShoppingServiceFactory::
                                           GetForProfile(GetProfile())
                           authService:authenticationService
                           prefService:GetProfile()->GetPrefs()
                       moduleMediators:@[
                         _shortcutsMediator,
                         _setUpListMediator,
                         _tabResumptionMediator,
                         _mostVisitedTilesMediator,
                         _safetyCheckMediator,
                         _tipsMediator,
                         _priceTrackingPromoMediator,
                       ]
                           tipsManager:TipsManagerIOSFactory::GetForProfile(
                                           browser_->GetProfile())
                    templateURLService:ios::TemplateURLServiceFactory::
                                           GetForProfile(browser_->GetProfile())
                 appStoreBundleService:app_store_bundle_service_.get()
                         bookmarkModel:bookmark_model_.get()
                        levelUpService:LevelUpServiceFactory::GetForProfile(
                                           GetProfile())
        backgroundCustomizationService:nullptr
                         geminiService:nullptr];

    histogram_tester_ = std::make_unique<base::HistogramTester>();
  }

  void TearDown() override {
    segmentation_test_utils_->WillDestroyProfile(profile_.get());
    PlatformTest::TearDown();
  }

  ProfileIOS& SetUpEnvironment(ProfileIOS& profile) {
    segmentation_test_utils_->SetupForProfile(&profile);
    return profile;
  }

  TestProfileIOS* GetProfile() { return profile_.get(); }

  PrefService* GetLocalState() {
    return GetApplicationContext()->GetLocalState();
  }

  bookmarks::BookmarkModel* bookmark_model() { return bookmark_model_.get(); }

  int getNumPriceDrops(
      std::vector<const bookmarks::BookmarkNode*> subscriptions) {
    return [_magicStackRankingModel getNumPriceDropsForTesting:subscriptions];
  }

  ~MagicStackRankingModelTest() override {
    [_setUpListMediator disconnect];
    [_tabResumptionMediator disconnect];
    [_shortcutsMediator disconnect];
    [_mostVisitedTilesMediator disconnect];
    [_safetyCheckMediator disconnect];
    [_tipsMediator disconnect];
    [_priceTrackingPromoMediator disconnect];
  }

 protected:
  // RAII wrapper that disconnects and releases a `MagicStackRankingModel` on
  // scope exit so it never outlives stack-local mock services or leaks into the
  // test autorelease pool on early `ASSERT_*` failure.
  class ScopedRankingModel {
   public:
    explicit ScopedRankingModel(MagicStackRankingModel* model)
        : model_(model) {}
    ScopedRankingModel(const ScopedRankingModel&) = delete;
    ScopedRankingModel& operator=(const ScopedRankingModel&) = delete;
    ~ScopedRankingModel() {
      [model_ disconnect];
      model_ = nil;
    }

    MagicStackRankingModel* const& get() const { return model_; }

   private:
    __strong MagicStackRankingModel* model_;
  };

  // Builds a `MagicStackRankingModel` using `segmentation_service` and
  // `level_up_service`, disconnected and released on scope exit.
  ScopedRankingModel CreateRankingModel(
      segmentation_platform::SegmentationPlatformService* segmentation_service,
      LevelUpService* level_up_service) {
    return ScopedRankingModel([[MagicStackRankingModel alloc]
           initWithSegmentationService:segmentation_service
                       shoppingService:commerce::ShoppingServiceFactory::
                                           GetForProfile(GetProfile())
                           authService:AuthenticationServiceFactory::
                                           GetForProfile(GetProfile())
                           prefService:GetProfile()->GetPrefs()
                       moduleMediators:@[
                         _shortcutsMediator,
                         _setUpListMediator,
                         _tabResumptionMediator,
                         _mostVisitedTilesMediator,
                         _safetyCheckMediator,
                         _tipsMediator,
                         _priceTrackingPromoMediator,
                       ]
                           tipsManager:TipsManagerIOSFactory::GetForProfile(
                                           browser_->GetProfile())
                    templateURLService:ios::TemplateURLServiceFactory::
                                           GetForProfile(browser_->GetProfile())
                 appStoreBundleService:app_store_bundle_service_.get()
                         bookmarkModel:bookmark_model_.get()
                        levelUpService:level_up_service
        backgroundCustomizationService:nullptr
                         geminiService:nullptr]);
  }

  // Clears and re-writes the FirstRun sentinel file, in order to allow Set Up
  // List to display.
  void WriteFirstRunSentinel() {
    first_run_recency_.emplace(1);
    EXPECT_FALSE(set_up_list_prefs::IsSetUpListDisabled(profile_->GetPrefs()));
    EXPECT_FALSE(FirstRun::IsChromeFirstRun());
    EXPECT_TRUE(set_up_list_utils::IsSetUpListActive(GetLocalState(),
                                                     profile_->GetPrefs()));
  }

  // Creates a `MagicStackRankingModel` wired to `mock_segmentation_service`
  // and `gemini_service` for verifying ephemeral card `InputContext` signals.
  MagicStackRankingModel* CreateRankingModelWithMockSegmentation(
      segmentation_platform::MockSegmentationPlatformService&
          mock_segmentation_service,
      GeminiService* gemini_service = nullptr) {
    return [[MagicStackRankingModel alloc]
           initWithSegmentationService:&mock_segmentation_service
                       shoppingService:commerce::ShoppingServiceFactory::
                                           GetForProfile(GetProfile())
                           authService:AuthenticationServiceFactory::
                                           GetForProfile(GetProfile())
                           prefService:GetProfile()->GetPrefs()
                       moduleMediators:@[
                         _shortcutsMediator,
                         _setUpListMediator,
                         _tabResumptionMediator,
                         _mostVisitedTilesMediator,
                         _safetyCheckMediator,
                         _tipsMediator,
                         _priceTrackingPromoMediator,
                       ]
                           tipsManager:TipsManagerIOSFactory::GetForProfile(
                                           browser_->GetProfile())
                    templateURLService:ios::TemplateURLServiceFactory::
                                           GetForProfile(browser_->GetProfile())
                 appStoreBundleService:app_store_bundle_service_.get()
                         bookmarkModel:bookmark_model_.get()
                        levelUpService:LevelUpServiceFactory::GetForProfile(
                                           GetProfile())
        backgroundCustomizationService:nullptr
                         geminiService:gemini_service];
  }

  // Resets feature flags, fetches the ephemeral card `InputContext` via a
  // temporary `MagicStackRankingModel`, and disconnects the model.
  scoped_refptr<segmentation_platform::InputContext> FetchGeminiInputContext(
      const std::vector<base::test::FeatureRef>& enabled_features =
          {segmentation_platform::features::kMagicStackGeminiTipIos,
           kPageActionMenu},
      const std::vector<base::test::FeatureRef>& disabled_features =
          {kGeminiKillSwitch},
      GeminiService* gemini_service = nullptr) {
    scoped_feature_list_.Reset();
    scoped_feature_list_.InitWithFeatures(enabled_features, disabled_features);

    testing::NiceMock<segmentation_platform::MockSegmentationPlatformService>
        mock_segmentation_service;
    MagicStackRankingModel* ranking_model =
        CreateRankingModelWithMockSegmentation(mock_segmentation_service,
                                               gemini_service);
    scoped_refptr<segmentation_platform::InputContext> context =
        FetchEphemeralCardInputContext(ranking_model,
                                       mock_segmentation_service);
    [ranking_model disconnect];
    return context;
  }

  // Convenience overload using the default Gemini tip feature flags with a
  // custom `gemini_service`.
  scoped_refptr<segmentation_platform::InputContext> FetchGeminiInputContext(
      GeminiService* gemini_service) {
    return FetchGeminiInputContext(
        {segmentation_platform::features::kMagicStackGeminiTipIos,
         kPageActionMenu},
        {kGeminiKillSwitch}, gemini_service);
  }

  // Adds a fake system identity and signs into the test profile.
  void SignInWithFakeIdentity() {
    id<SystemIdentity> identity = [FakeSystemIdentity fakeIdentity1];
    FakeSystemIdentityManager* system_identity_manager =
        FakeSystemIdentityManager::FromSystemIdentityManager(
            GetApplicationContext()->GetSystemIdentityManager());
    system_identity_manager->AddIdentity(identity);
    AuthenticationServiceFactory::GetForProfile(GetProfile())
        ->SignIn(identity, signin_metrics::AccessPoint::kStartPage);
  }

  std::optional<ScopedForceFirstRunRecency> first_run_recency_;
  web::WebTaskEnvironment task_environment_;
  base::test::ScopedCommandLine scoped_command_line_;
  base::test::ScopedFeatureList scoped_feature_list_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  ukm::TestUkmRecorder ukm_recorder_;
  std::unique_ptr<segmentation_platform::UkmDataManagerTestUtils>
      segmentation_test_utils_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_;
  sync_preferences::TestingPrefServiceSyncable pref_service_;
  FakeSceneState* scene_state_;
  std::unique_ptr<Browser> browser_;
  std::unique_ptr<commerce::MockShoppingService> shopping_service_;
  std::unique_ptr<TestAppStoreBundleService> app_store_bundle_service_;
  std::unique_ptr<bookmarks::BookmarkModel> bookmark_model_;
  raw_ptr<FakeUrlLoadingBrowserAgent> url_loader_;
  FakeSetUpListMediator* _setUpListMediator;
  FakeTabResumptionMediator* _tabResumptionMediator;
  ShortcutsMediator* _shortcutsMediator;
  SafetyCheckMagicStackMediator* _safetyCheckMediator;
  TipsMagicStackMediator* _tipsMediator;
  MostVisitedTilesMediator* _mostVisitedTilesMediator;
  PriceTrackingPromoMediator* _priceTrackingPromoMediator;
  MagicStackRankingModel* _magicStackRankingModel;
  id setUpListConsumer_;
  std::unique_ptr<base::HistogramTester> histogram_tester_;
};

TEST_F(MagicStackRankingModelTest, TestSetUpListConsumerCall) {
  setUpListConsumer_ = OCMStrictProtocolMock(@protocol(SetUpListConsumer));
  [_setUpListMediator addConsumer:setUpListConsumer_];
  [_magicStackRankingModel fetchLatestMagicStackRanking];

  OCMExpect([setUpListConsumer_ setUpListItemDidComplete:[OCMArg any]
                                       allItemsCompleted:NO
                                              completion:[OCMArg any]]);
  set_up_list_prefs::MarkItemComplete(GetLocalState(),
                                      SetUpListItemType::kDefaultBrowser);
  OCMExpect([setUpListConsumer_ setUpListItemDidComplete:[OCMArg any]
                                       allItemsCompleted:NO
                                              completion:[OCMArg any]]);
  set_up_list_prefs::MarkItemComplete(GetLocalState(),
                                      SetUpListItemType::kAutofill);
  OCMExpect([setUpListConsumer_ setUpListItemDidComplete:[OCMArg any]
                                       allItemsCompleted:YES
                                              completion:[OCMArg any]]);
  set_up_list_prefs::MarkItemComplete(GetLocalState(),
                                      SetUpListItemType::kNotifications);
  EXPECT_OCMOCK_VERIFY(setUpListConsumer_);
}

// Tests that SetUpList metrics are recorded when it is in the MagicStack.
TEST_F(MagicStackRankingModelTest, TestMetricsWithSetUpList) {
  [_magicStackRankingModel fetchLatestMagicStackRanking];
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      TestTimeouts::action_timeout(), true, ^bool() {
        base::RunLoop().RunUntilIdle();
        return _magicStackRankingModel.hasReceivedMagicStackResponse;
      }));
  histogram_tester_->ExpectUniqueSample("IOS.SetUpList.Displayed", true, 1);
  histogram_tester_->ExpectTotalCount("IOS.SetUpList.ItemDisplayed", 2);
  histogram_tester_->ExpectBucketCount("IOS.SetUpList.ItemDisplayed",
                                       SetUpListItemType::kDefaultBrowser, 1);
  histogram_tester_->ExpectBucketCount("IOS.SetUpList.ItemDisplayed",
                                       SetUpListItemType::kAutofill, 1);
}

// Tests that SetUpList metrics are not recorded when it is not in the
// MagicStack.
TEST_F(MagicStackRankingModelTest, TestMetricsWithoutSetUpList) {
  _setUpListMediator.shouldShowSetUpList = NO;
  [_magicStackRankingModel fetchLatestMagicStackRanking];
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      TestTimeouts::action_timeout(), true, ^bool() {
        base::RunLoop().RunUntilIdle();
        return _magicStackRankingModel.hasReceivedMagicStackResponse;
      }));
  histogram_tester_->ExpectTotalCount("IOS.SetUpList.Displayed", 0);
  histogram_tester_->ExpectTotalCount("IOS.SetUpList.ItemDisplayed", 0);
}

// Tests that logging for IOS.MagicStack.Module.Click.[ModuleName] works
// correctly.
TEST_F(MagicStackRankingModelTest, TestModuleClickIndexMetric) {
  [_magicStackRankingModel fetchLatestMagicStackRanking];

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      TestTimeouts::action_timeout(), true, ^bool() {
        base::RunLoop().RunUntilIdle();
        return _magicStackRankingModel.hasReceivedMagicStackResponse;
      }));

  [_magicStackRankingModel
      logMagicStackEngagementForType:ContentSuggestionsModuleType::
                                         kSetUpListDefaultBrowser];
  histogram_tester_->ExpectUniqueSample("IOS.MagicStack.Module.Click.SetUpList",
                                        0, 1);
}

// Test that the ranking model passed an expected list of module configs in
// -didGetLatestRankingOrder:
TEST_F(MagicStackRankingModelTest, TestModelDidGetLatestRankingOrder) {
  FakeMagicStackRankingModelDelegate* delegate_ =
      [[FakeMagicStackRankingModelDelegate alloc] init];
  _magicStackRankingModel.delegate = delegate_;
  [_magicStackRankingModel fetchLatestMagicStackRanking];

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      TestTimeouts::action_timeout(), true, ^bool() {
        base::RunLoop().RunUntilIdle();
        return [delegate_.rank count] > 0;
      }));
  NSArray* expectedModuleRank = @[ @(5), @(1), @(10) ];
  EXPECT_EQ([delegate_.rank count], [expectedModuleRank count]);
  for (NSUInteger i = 0; i < [expectedModuleRank count]; i++) {
    MagicStackModule* config = delegate_.rank[i];
    EXPECT_NSEQ(expectedModuleRank[i], @(int(config.type)))
        << "For Magic Stack order index " << i;
  }
}

// Tests that the ranking model sends insertion signals to its delgate in
// response to feature delegate signals.
TEST_F(MagicStackRankingModelTest, TestFeatureInsertCalls) {
  FakeMagicStackRankingModelDelegate* delegate_ =
      [[FakeMagicStackRankingModelDelegate alloc] init];
  _magicStackRankingModel.delegate = delegate_;
  [_magicStackRankingModel fetchLatestMagicStackRanking];
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      TestTimeouts::action_timeout(), true, ^bool() {
        base::RunLoop().RunUntilIdle();
        return [delegate_.rank count] > 0;
      }));

  [_magicStackRankingModel tabResumptionMediatorDidReceiveItem];
  EXPECT_EQ(delegate_.lastInsertionIndex, 2u);
  EXPECT_EQ(delegate_.lastInsertedItem, _tabResumptionMediator.itemConfig);
}

// Verifies that the ranking model correctly emits removal signals to its
// delegate in response to feature delegate signals.
TEST_F(MagicStackRankingModelTest,
       TestSafetyCheckMediatorDelegateCallsRemoval) {
  // Assert that delegate API isn't called if rank has not been received yet.
  id mockDelegate =
      OCMStrictProtocolMock(@protocol(MagicStackRankingModelDelegate));
  _magicStackRankingModel.delegate = mockDelegate;
  [_magicStackRankingModel removeSafetyCheckModule];
  EXPECT_OCMOCK_VERIFY(mockDelegate);

  FakeMagicStackRankingModelDelegate* fakeDelegate =
      [[FakeMagicStackRankingModelDelegate alloc] init];
  _magicStackRankingModel.delegate = fakeDelegate;
  [_magicStackRankingModel fetchLatestMagicStackRanking];
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      TestTimeouts::action_timeout(), true, ^bool() {
        base::RunLoop().RunUntilIdle();
        return [fakeDelegate.rank count] > 0;
      }));

  _magicStackRankingModel.delegate = mockDelegate;
  OCMExpect([mockDelegate magicStackRankingModel:[OCMArg any]
                                   didRemoveItem:[OCMArg any]
                                         animate:[OCMArg any]
                                  withCompletion:[OCMArg any]]);
  [_magicStackRankingModel removeSafetyCheckModule];
  EXPECT_OCMOCK_VERIFY(mockDelegate);
}

// Verifies that the ranking model correctly emits removal signals to its
// delegate in response to feature delegate signals.
TEST_F(MagicStackRankingModelTest, TestTipsMediatorDelegateCallsRemoval) {
  // Assert that delegate API isn't called if rank has not been received yet.
  id mockDelegate =
      OCMStrictProtocolMock(@protocol(MagicStackRankingModelDelegate));
  _magicStackRankingModel.delegate = mockDelegate;
  [_magicStackRankingModel removeTipsModuleWithCompletion:nil];
  EXPECT_OCMOCK_VERIFY(mockDelegate);

  FakeMagicStackRankingModelDelegate* fakeDelegate =
      [[FakeMagicStackRankingModelDelegate alloc] init];
  _magicStackRankingModel.delegate = fakeDelegate;
  [_magicStackRankingModel fetchLatestMagicStackRanking];
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      TestTimeouts::action_timeout(), true, ^bool() {
        base::RunLoop().RunUntilIdle();
        return [fakeDelegate.rank count] > 0;
      }));

  _magicStackRankingModel.delegate = mockDelegate;
  OCMExpect([mockDelegate magicStackRankingModel:[OCMArg any]
                                   didRemoveItem:[OCMArg any]
                                         animate:[OCMArg any]
                                  withCompletion:[OCMArg any]]);
  [_magicStackRankingModel removeTipsModuleWithCompletion:nil];
  EXPECT_OCMOCK_VERIFY(mockDelegate);
}

// Test that fetching the ephemeral card to show in the Magic Stack returns the
// correct card.
TEST_F(MagicStackRankingModelTest, TestEphemeralModelDidGetCardToShow) {
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitWithFeaturesAndParameters(
      {{segmentation_platform::features::
            kSegmentationPlatformEphemeralCardRanker,
        {{segmentation_platform::features::
              kEphemeralCardRankerForceShowCardParam,
          segmentation_platform::kPriceTrackingNotificationPromo}}}},
      {});
  commerce::MockShoppingService* shopping_service =
      static_cast<commerce::MockShoppingService*>(
          commerce::ShoppingServiceFactory::GetForProfile(GetProfile()));
  shopping_service->SetIsShoppingListEligible(true);
  shopping_service->SetGetAllSubscriptionsCallbackValue({});

  FakeMagicStackRankingModelDelegate* delegate_ =
      [[FakeMagicStackRankingModelDelegate alloc] init];
  _magicStackRankingModel.delegate = delegate_;
  [_magicStackRankingModel fetchLatestMagicStackRanking];

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      TestTimeouts::action_timeout(), true, ^bool() {
        base::RunLoop().RunUntilIdle();
        return [delegate_.rank count] > 0 &&
               _magicStackRankingModel.hasReceivedMagicStackResponse &&
               _magicStackRankingModel.hasReceivedEphemericalCardResponse;
      }));
  NSArray* expectedModuleRank = @[ @(5), @(15), @(1), @(10) ];
  EXPECT_EQ([delegate_.rank count], [expectedModuleRank count]);
  for (NSUInteger i = 0; i < [expectedModuleRank count]; i++) {
    MagicStackModule* config = delegate_.rank[i];
    EXPECT_NSEQ(expectedModuleRank[i], @(int(config.type)))
        << "For Magic Stack order index " << i;
  }
}

TEST_F(MagicStackRankingModelTest, TestNumSubscriptions) {
  std::vector<const bookmarks::BookmarkNode*> products;
  // Price Drop item
  products.push_back(commerce::AddProductBookmark(
      bookmark_model(), u"product 1", GURL("http://example.com/product1"), 123L,
      true, 1230000, "usd", std::nullopt, 2000000));
  // Regular item with no price drop
  products.push_back(commerce::AddProductBookmark(
      bookmark_model(), u"product 2", GURL("http://example.com/product2"), 42L,
      true, 4230000, "usd"));
  // Price Drop Item
  products.push_back(commerce::AddProductBookmark(
      bookmark_model(), u"product 3", GURL("http://example.com/product3"), 789L,
      true, 2230000, "usd", std::nullopt, 3000000));
  EXPECT_EQ(2, getNumPriceDrops(products));
}

// Tests that Level Up module is included in the ranking order when opted in.
TEST_F(MagicStackRankingModelTest, TestLevelUpModuleRanking) {
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitWithFeatures({kIOSLevelUp}, {});
  GetProfile()->GetPrefs()->SetBoolean(prefs::kLevelUpOptIn, true);

  std::unique_ptr<LevelUpService> level_up_service =
      std::make_unique<LevelUpService>(GetProfile()->GetPrefs());
  MagicStackRankingModel* ranking_model = [[MagicStackRankingModel alloc]
         initWithSegmentationService:segmentation_platform::
                                         SegmentationPlatformServiceFactory::
                                             GetForProfile(GetProfile())
                     shoppingService:commerce::ShoppingServiceFactory::
                                         GetForProfile(GetProfile())
                         authService:AuthenticationServiceFactory::
                                         GetForProfile(GetProfile())
                         prefService:GetProfile()->GetPrefs()
                     moduleMediators:@[
                       _shortcutsMediator,
                       _setUpListMediator,
                       _tabResumptionMediator,
                       _mostVisitedTilesMediator,
                       _safetyCheckMediator,
                       _tipsMediator,
                       _priceTrackingPromoMediator,
                     ]
                         tipsManager:TipsManagerIOSFactory::GetForProfile(
                                         browser_->GetProfile())
                  templateURLService:ios::TemplateURLServiceFactory::
                                         GetForProfile(browser_->GetProfile())
               appStoreBundleService:app_store_bundle_service_.get()
                       bookmarkModel:bookmark_model_.get()
                      levelUpService:level_up_service.get()
      backgroundCustomizationService:nullptr
                       geminiService:nullptr];

  FakeMagicStackRankingModelDelegate* delegate_ =
      [[FakeMagicStackRankingModelDelegate alloc] init];
  ranking_model.delegate = delegate_;
  [ranking_model fetchLatestMagicStackRanking];

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      TestTimeouts::action_timeout(), true, ^bool() {
        return [delegate_.rank count] > 0;
      }));

  BOOL found_level_up = NO;
  for (MagicStackModule* config in delegate_.rank) {
    if (config.type == ContentSuggestionsModuleType::kLevelUp) {
      found_level_up = YES;
      break;
    }
  }
  EXPECT_TRUE(found_level_up);
}

// Tests that Level Up module is not included in the ranking order when the user
// is opted out.
TEST_F(MagicStackRankingModelTest, TestLevelUpModuleRankingOptedOut) {
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitWithFeatures({kIOSLevelUp}, {});
  GetProfile()->GetPrefs()->SetBoolean(prefs::kLevelUpOptIn, false);

  std::unique_ptr<LevelUpService> level_up_service =
      std::make_unique<LevelUpService>(GetProfile()->GetPrefs());
  MagicStackRankingModel* ranking_model = [[MagicStackRankingModel alloc]
         initWithSegmentationService:segmentation_platform::
                                         SegmentationPlatformServiceFactory::
                                             GetForProfile(GetProfile())
                     shoppingService:commerce::ShoppingServiceFactory::
                                         GetForProfile(GetProfile())
                         authService:AuthenticationServiceFactory::
                                         GetForProfile(GetProfile())
                         prefService:GetProfile()->GetPrefs()
                     moduleMediators:@[
                       _shortcutsMediator,
                       _setUpListMediator,
                       _tabResumptionMediator,
                       _mostVisitedTilesMediator,
                       _safetyCheckMediator,
                       _tipsMediator,
                       _priceTrackingPromoMediator,
                     ]
                         tipsManager:TipsManagerIOSFactory::GetForProfile(
                                         browser_->GetProfile())
                  templateURLService:ios::TemplateURLServiceFactory::
                                         GetForProfile(browser_->GetProfile())
               appStoreBundleService:app_store_bundle_service_.get()
                       bookmarkModel:bookmark_model_.get()
                      levelUpService:level_up_service.get()
      backgroundCustomizationService:nullptr
                       geminiService:nullptr];

  FakeMagicStackRankingModelDelegate* delegate_ =
      [[FakeMagicStackRankingModelDelegate alloc] init];
  ranking_model.delegate = delegate_;
  [ranking_model fetchLatestMagicStackRanking];

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      TestTimeouts::action_timeout(), true, ^bool() {
        return [delegate_.rank count] > 0;
      }));

  BOOL found_level_up = NO;
  for (MagicStackModule* config in delegate_.rank) {
    if (config.type == ContentSuggestionsModuleType::kLevelUp) {
      found_level_up = YES;
      break;
    }
  }
  EXPECT_FALSE(found_level_up);
}

// Tests that Level Up module is removed from the Magic Stack when the opt-in
// pref is toggled to false.
TEST_F(MagicStackRankingModelTest, TestLevelUpModuleRemovalOnOptOut) {
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitWithFeatures({kIOSLevelUp}, {});
  GetProfile()->GetPrefs()->SetBoolean(prefs::kLevelUpOptIn, true);

  std::unique_ptr<LevelUpService> level_up_service =
      std::make_unique<LevelUpService>(GetProfile()->GetPrefs());
  MagicStackRankingModel* ranking_model = [[MagicStackRankingModel alloc]
         initWithSegmentationService:segmentation_platform::
                                         SegmentationPlatformServiceFactory::
                                             GetForProfile(GetProfile())
                     shoppingService:commerce::ShoppingServiceFactory::
                                         GetForProfile(GetProfile())
                         authService:AuthenticationServiceFactory::
                                         GetForProfile(GetProfile())
                         prefService:GetProfile()->GetPrefs()
                     moduleMediators:@[
                       _shortcutsMediator,
                       _setUpListMediator,
                       _tabResumptionMediator,
                       _mostVisitedTilesMediator,
                       _safetyCheckMediator,
                       _tipsMediator,
                       _priceTrackingPromoMediator,
                     ]
                         tipsManager:TipsManagerIOSFactory::GetForProfile(
                                         browser_->GetProfile())
                  templateURLService:ios::TemplateURLServiceFactory::
                                         GetForProfile(browser_->GetProfile())
               appStoreBundleService:app_store_bundle_service_.get()
                       bookmarkModel:bookmark_model_.get()
                      levelUpService:level_up_service.get()
      backgroundCustomizationService:nullptr
                       geminiService:nullptr];

  FakeMagicStackRankingModelDelegate* fake_delegate =
      [[FakeMagicStackRankingModelDelegate alloc] init];
  ranking_model.delegate = fake_delegate;
  [ranking_model fetchLatestMagicStackRanking];

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      TestTimeouts::action_timeout(), true, ^bool() {
        return [fake_delegate.rank count] > 0;
      }));

  BOOL found_level_up = NO;
  for (MagicStackModule* config in fake_delegate.rank) {
    if (config.type == ContentSuggestionsModuleType::kLevelUp) {
      found_level_up = YES;
      break;
    }
  }
  EXPECT_TRUE(found_level_up);

  GetProfile()->GetPrefs()->SetBoolean(prefs::kLevelUpOptIn, false);

  found_level_up = NO;
  for (MagicStackModule* config in fake_delegate.rank) {
    if (config.type == ContentSuggestionsModuleType::kLevelUp) {
      found_level_up = YES;
      break;
    }
  }
  EXPECT_FALSE(found_level_up);
}

// Tests that opting into Level Up inserts the Level Up module into the Magic
// Stack.
TEST_F(MagicStackRankingModelTest, TestLevelUpModuleInsertionOnOptIn) {
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitWithFeatures({kIOSLevelUp}, {});

  GetProfile()->GetPrefs()->SetBoolean(prefs::kLevelUpOptIn, false);

  std::unique_ptr<LevelUpService> level_up_service =
      std::make_unique<LevelUpService>(GetProfile()->GetPrefs());

  MagicStackRankingModel* ranking_model = [[MagicStackRankingModel alloc]
         initWithSegmentationService:segmentation_platform::
                                         SegmentationPlatformServiceFactory::
                                             GetForProfile(GetProfile())
                     shoppingService:commerce::ShoppingServiceFactory::
                                         GetForProfile(GetProfile())
                         authService:AuthenticationServiceFactory::
                                         GetForProfile(GetProfile())
                         prefService:GetProfile()->GetPrefs()
                     moduleMediators:@[
                       _shortcutsMediator,
                       _setUpListMediator,
                       _tabResumptionMediator,
                       _mostVisitedTilesMediator,
                       _safetyCheckMediator,
                       _tipsMediator,
                       _priceTrackingPromoMediator,
                     ]
                         tipsManager:TipsManagerIOSFactory::GetForProfile(
                                         browser_->GetProfile())
                  templateURLService:ios::TemplateURLServiceFactory::
                                         GetForProfile(browser_->GetProfile())
               appStoreBundleService:app_store_bundle_service_.get()
                       bookmarkModel:bookmark_model_.get()
                      levelUpService:level_up_service.get()
      backgroundCustomizationService:nullptr
                       geminiService:nullptr];

  FakeMagicStackRankingModelDelegate* fake_delegate =
      [[FakeMagicStackRankingModelDelegate alloc] init];
  ranking_model.delegate = fake_delegate;
  [ranking_model fetchLatestMagicStackRanking];

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      TestTimeouts::action_timeout(), true, ^bool() {
        return [fake_delegate.rank count] > 0;
      }));

  BOOL found_level_up = NO;
  for (MagicStackModule* config in fake_delegate.rank) {
    if (config.type == ContentSuggestionsModuleType::kLevelUp) {
      found_level_up = YES;
      break;
    }
  }
  EXPECT_FALSE(found_level_up);

  GetProfile()->GetPrefs()->SetBoolean(prefs::kLevelUpOptIn, true);

  found_level_up = NO;
  for (MagicStackModule* config in fake_delegate.rank) {
    if (config.type == ContentSuggestionsModuleType::kLevelUp) {
      found_level_up = YES;
      break;
    }
  }
  EXPECT_TRUE(found_level_up);
}

// Tests that `kEnhancedSafeBrowsingAllowedByEnterprisePolicy` is populated in
// the segmentation `InputContext` based on whether Safe Browsing preferences
// are managed by policy.
TEST_F(MagicStackRankingModelTest,
       TestEnhancedSafeBrowsingAllowedByEnterprisePolicySignal) {
  testing::NiceMock<segmentation_platform::MockSegmentationPlatformService>
      mock_segmentation_service;
  MagicStackRankingModel* ranking_model = [[MagicStackRankingModel alloc]
         initWithSegmentationService:&mock_segmentation_service
                     shoppingService:commerce::ShoppingServiceFactory::
                                         GetForProfile(GetProfile())
                         authService:AuthenticationServiceFactory::
                                         GetForProfile(GetProfile())
                         prefService:GetProfile()->GetPrefs()
                     moduleMediators:@[
                       _shortcutsMediator,
                       _setUpListMediator,
                       _tabResumptionMediator,
                       _mostVisitedTilesMediator,
                       _safetyCheckMediator,
                       _tipsMediator,
                       _priceTrackingPromoMediator,
                     ]
                         tipsManager:TipsManagerIOSFactory::GetForProfile(
                                         browser_->GetProfile())
                  templateURLService:ios::TemplateURLServiceFactory::
                                         GetForProfile(browser_->GetProfile())
               appStoreBundleService:app_store_bundle_service_.get()
                       bookmarkModel:bookmark_model_.get()
                      levelUpService:LevelUpServiceFactory::GetForProfile(
                                         GetProfile())
      backgroundCustomizationService:nullptr
                       geminiService:nullptr];

  // Unmanaged preferences should produce `1.0f`.
  scoped_refptr<segmentation_platform::InputContext> unmanaged_context =
      FetchEphemeralCardInputContext(ranking_model, mock_segmentation_service);
  ASSERT_TRUE(unmanaged_context);
  EXPECT_EQ(unmanaged_context->GetMetadataArgument(
                segmentation_platform::
                    kEnhancedSafeBrowsingAllowedByEnterprisePolicy),
            segmentation_platform::processing::ProcessedValue::FromFloat(1.0f));

  // Recommended preferences should still produce `1.0f`.
  GetProfile()->GetTestingPrefService()->SetRecommendedPref(
      prefs::kSafeBrowsingEnabled, base::Value(true));
  GetProfile()->GetTestingPrefService()->SetRecommendedPref(
      prefs::kSafeBrowsingEnhanced, base::Value(false));
  scoped_refptr<segmentation_platform::InputContext> recommended_context =
      FetchEphemeralCardInputContext(ranking_model, mock_segmentation_service);
  ASSERT_TRUE(recommended_context);
  EXPECT_EQ(recommended_context->GetMetadataArgument(
                segmentation_platform::
                    kEnhancedSafeBrowsingAllowedByEnterprisePolicy),
            segmentation_platform::processing::ProcessedValue::FromFloat(1.0f));

  // Managed preferences should produce `0.0f`.
  GetProfile()->GetTestingPrefService()->SetManagedPref(
      prefs::kSafeBrowsingEnabled, base::Value(false));
  scoped_refptr<segmentation_platform::InputContext> managed_context =
      FetchEphemeralCardInputContext(ranking_model, mock_segmentation_service);
  ASSERT_TRUE(managed_context);
  EXPECT_EQ(managed_context->GetMetadataArgument(
                segmentation_platform::
                    kEnhancedSafeBrowsingAllowedByEnterprisePolicy),
            segmentation_platform::processing::ProcessedValue::FromFloat(0.0f));

  [ranking_model disconnect];
}

// Tests that with `kMagicStackSurfaceAwareRanking` disabled, the ranking model
// continues to query `GetClassificationResult` (never
// `GetAnnotatedNumericResult`) and preserves the baseline label order.
TEST_F(MagicStackRankingModelTest,
       TestSurfaceAwareRankingDisabledUsesClassificationResult) {
  scoped_feature_list_.InitAndDisableFeature(kMagicStackSurfaceAwareRanking);
  _setUpListMediator.shouldShowSetUpList = NO;

  FakeHomeStartDataSource* start_data_source =
      [[FakeHomeStartDataSource alloc] init];
  start_data_source.startSurface = YES;

  testing::NiceMock<segmentation_platform::MockSegmentationPlatformService>
      mock_segmentation_service;
  EXPECT_CALL(mock_segmentation_service,
              GetClassificationResult(
                  segmentation_platform::kEphemeralHomeModuleBackendKey,
                  testing::_, testing::_, testing::_))
      .Times(testing::AnyNumber());
  EXPECT_CALL(
      mock_segmentation_service,
      GetAnnotatedNumericResult(testing::_, testing::_, testing::_, testing::_))
      .Times(0);
  EXPECT_CALL(
      mock_segmentation_service,
      GetClassificationResult(segmentation_platform::kIosModuleRankerKey,
                              testing::_, testing::_, testing::_))
      .WillOnce([](const std::string&,
                   const segmentation_platform::PredictionOptions&,
                   scoped_refptr<segmentation_platform::InputContext>,
                   segmentation_platform::ClassificationResultCallback cb) {
        segmentation_platform::ClassificationResult result(
            segmentation_platform::PredictionStatus::kSucceeded);
        result.ordered_labels = {
            segmentation_platform::kShortcuts,
            segmentation_platform::kTabResumption,
        };
        std::move(cb).Run(result);
      });

  ScopedRankingModel ranking_model =
      CreateRankingModel(&mock_segmentation_service,
                         LevelUpServiceFactory::GetForProfile(GetProfile()));
  FakeMagicStackRankingModelDelegate* delegate =
      [[FakeMagicStackRankingModelDelegate alloc] init];
  ranking_model.get().delegate = delegate;
  ranking_model.get().homeStartDataSource = start_data_source;

  [ranking_model.get() fetchLatestMagicStackRanking];

  EXPECT_TRUE(ranking_model.get().hasReceivedMagicStackResponse);
  EXPECT_EQ(delegate.rankingOrderCallbackCount, 1u);
  EXPECT_THAT(
      ModuleTypesFromRank(delegate.rank),
      testing::ElementsAre(ContentSuggestionsModuleType::kShortcuts,
                           ContentSuggestionsModuleType::kTabResumption));
}

// Tests that `GetAnnotatedNumericResult` receives cached options on Start when
// no freshness signal is present, on-demand options on Start when a freshness
// signal is present, on-demand options on NTP, and preserves
// `can_update_cache_for_future_requests`.
TEST_F(MagicStackRankingModelTest,
       TestSurfaceAwareRankingPredictionOptionsPreserved) {
  scoped_feature_list_.InitAndEnableFeature(kMagicStackSurfaceAwareRanking);

  FakeHomeStartDataSource* start_data_source =
      [[FakeHomeStartDataSource alloc] init];

  testing::NiceMock<segmentation_platform::MockSegmentationPlatformService>
      mock_segmentation_service;
  ScopedRankingModel ranking_model =
      CreateRankingModel(&mock_segmentation_service,
                         LevelUpServiceFactory::GetForProfile(GetProfile()));
  ranking_model.get().homeStartDataSource = start_data_source;

  // Allow unrelated ephemeral backend calls because setting an `EXPECT_CALL` on
  // `GetClassificationResult` disables `NiceMock`'s default silence for other
  // calls to the same mocked method.
  EXPECT_CALL(mock_segmentation_service,
              GetClassificationResult(
                  segmentation_platform::kEphemeralHomeModuleBackendKey,
                  testing::_, testing::_, testing::_))
      .Times(testing::AnyNumber());
  EXPECT_CALL(
      mock_segmentation_service,
      GetClassificationResult(segmentation_platform::kIosModuleRankerKey,
                              testing::_, testing::_, testing::_))
      .Times(0);

  // Start surface with no freshness signal uses `ForCached(true)`.
  start_data_source.startSurface = YES;
  segmentation_platform::PredictionOptions start_options;
  EXPECT_CALL(
      mock_segmentation_service,
      GetAnnotatedNumericResult(segmentation_platform::kIosModuleRankerKey,
                                testing::_, testing::_, testing::_))
      .WillOnce(testing::SaveArg<1>(&start_options));
  [ranking_model.get() fetchLatestMagicStackRanking];
  EXPECT_FALSE(start_options.on_demand_execution);
  EXPECT_TRUE(start_options.fallback_allowed);
  EXPECT_TRUE(start_options.can_update_cache_for_future_requests);

  // Start surface with a freshness signal (`0` impressions) uses
  // `ForOnDemand(true)`.
  GetProfile()->GetPrefs()->SetInteger(
      prefs::kIosMagicStackSegmentationShortcutsImpressionsSinceFreshness, 0);
  segmentation_platform::PredictionOptions fresh_start_options;
  EXPECT_CALL(
      mock_segmentation_service,
      GetAnnotatedNumericResult(segmentation_platform::kIosModuleRankerKey,
                                testing::_, testing::_, testing::_))
      .WillOnce(testing::SaveArg<1>(&fresh_start_options));
  [ranking_model.get() fetchLatestMagicStackRanking];
  EXPECT_TRUE(fresh_start_options.on_demand_execution);
  EXPECT_TRUE(fresh_start_options.fallback_allowed);
  EXPECT_TRUE(fresh_start_options.can_update_cache_for_future_requests);

  // NTP surface uses `ForOnDemand(true)`.
  start_data_source.startSurface = NO;
  segmentation_platform::PredictionOptions ntp_options;
  EXPECT_CALL(
      mock_segmentation_service,
      GetAnnotatedNumericResult(segmentation_platform::kIosModuleRankerKey,
                                testing::_, testing::_, testing::_))
      .WillOnce(testing::SaveArg<1>(&ntp_options));
  [ranking_model.get() fetchLatestMagicStackRanking];
  EXPECT_TRUE(ntp_options.on_demand_execution);
  EXPECT_TRUE(ntp_options.fallback_allowed);
  EXPECT_TRUE(ntp_options.can_update_cache_for_future_requests);
}

// Tests that on the Start surface, `TabResumption` receives the resume boost
// and moves ahead of `Shortcuts` when the boost bridges their score gap.
TEST_F(MagicStackRankingModelTest, TestStartSurfaceBoostsTabResumption) {
  scoped_feature_list_.InitAndEnableFeatureWithParameters(
      kMagicStackSurfaceAwareRanking,
      {{kMagicStackStartSurfaceResumeBoost.name, "5.0"},
       {kMagicStackNTPAccelerateBoost.name, "5.0"}});
  _setUpListMediator.shouldShowSetUpList = NO;

  FakeHomeStartDataSource* start_data_source =
      [[FakeHomeStartDataSource alloc] init];
  start_data_source.startSurface = YES;

  testing::NiceMock<segmentation_platform::MockSegmentationPlatformService>
      mock_segmentation_service;
  // Gap is 3.0; +5.0 Start boost puts TabResumption at 5.0 vs 3.0.
  ExpectAnnotatedNumericResult(
      mock_segmentation_service,
      MakeAnnotatedNumericResult({
          {segmentation_platform::kShortcuts, 3.0f},
          {segmentation_platform::kTabResumption, 0.0f},
      }));

  ScopedRankingModel ranking_model =
      CreateRankingModel(&mock_segmentation_service,
                         LevelUpServiceFactory::GetForProfile(GetProfile()));
  FakeMagicStackRankingModelDelegate* delegate =
      [[FakeMagicStackRankingModelDelegate alloc] init];
  ranking_model.get().delegate = delegate;
  ranking_model.get().homeStartDataSource = start_data_source;

  [ranking_model.get() fetchLatestMagicStackRanking];

  EXPECT_THAT(ModuleTypesFromRank(delegate.rank),
              testing::ElementsAre(ContentSuggestionsModuleType::kTabResumption,
                                   ContentSuggestionsModuleType::kShortcuts));
}

// Tests that on the NTP surface (`isStartSurface = NO`), `Shortcuts` receives
// the accelerate boost and moves ahead of `TabResumption` when the boost
// bridges their score gap.
TEST_F(MagicStackRankingModelTest, TestNTPSurfaceBoostsShortcuts) {
  scoped_feature_list_.InitAndEnableFeatureWithParameters(
      kMagicStackSurfaceAwareRanking,
      {{kMagicStackStartSurfaceResumeBoost.name, "5.0"},
       {kMagicStackNTPAccelerateBoost.name, "5.0"}});
  _setUpListMediator.shouldShowSetUpList = NO;

  FakeHomeStartDataSource* start_data_source =
      [[FakeHomeStartDataSource alloc] init];
  start_data_source.startSurface = NO;

  testing::NiceMock<segmentation_platform::MockSegmentationPlatformService>
      mock_segmentation_service;
  // Gap is 3.0; +5.0 NTP boost puts Shortcuts at 5.0 vs 3.0.
  ExpectAnnotatedNumericResult(
      mock_segmentation_service,
      MakeAnnotatedNumericResult({
          {segmentation_platform::kTabResumption, 3.0f},
          {segmentation_platform::kShortcuts, 0.0f},
      }));

  ScopedRankingModel ranking_model =
      CreateRankingModel(&mock_segmentation_service,
                         LevelUpServiceFactory::GetForProfile(GetProfile()));
  FakeMagicStackRankingModelDelegate* delegate =
      [[FakeMagicStackRankingModelDelegate alloc] init];
  ranking_model.get().delegate = delegate;
  ranking_model.get().homeStartDataSource = start_data_source;

  [ranking_model.get() fetchLatestMagicStackRanking];

  EXPECT_THAT(
      ModuleTypesFromRank(delegate.rank),
      testing::ElementsAre(ContentSuggestionsModuleType::kShortcuts,
                           ContentSuggestionsModuleType::kTabResumption));
}

// Tests that a strong baseline score preference wins even when the opposing
// module receives the surface boost on both Start and NTP surfaces.
TEST_F(MagicStackRankingModelTest, TestStrongBaselinePreferenceStillWins) {
  scoped_feature_list_.InitAndEnableFeatureWithParameters(
      kMagicStackSurfaceAwareRanking,
      {{kMagicStackStartSurfaceResumeBoost.name, "5.0"},
       {kMagicStackNTPAccelerateBoost.name, "5.0"}});
  _setUpListMediator.shouldShowSetUpList = NO;

  FakeHomeStartDataSource* start_data_source =
      [[FakeHomeStartDataSource alloc] init];
  testing::NiceMock<segmentation_platform::MockSegmentationPlatformService>
      mock_segmentation_service;
  ScopedRankingModel ranking_model =
      CreateRankingModel(&mock_segmentation_service,
                         LevelUpServiceFactory::GetForProfile(GetProfile()));
  FakeMagicStackRankingModelDelegate* delegate =
      [[FakeMagicStackRankingModelDelegate alloc] init];
  ranking_model.get().delegate = delegate;
  ranking_model.get().homeStartDataSource = start_data_source;

  // Start surface: Shortcuts 20.0 still beats TabResumption 10.0 + 5.0 = 15.0.
  start_data_source.startSurface = YES;
  ExpectAnnotatedNumericResult(
      mock_segmentation_service,
      MakeAnnotatedNumericResult({
          {segmentation_platform::kShortcuts, 20.0f},
          {segmentation_platform::kTabResumption, 10.0f},
      }));
  [ranking_model.get() fetchLatestMagicStackRanking];
  EXPECT_THAT(
      ModuleTypesFromRank(delegate.rank),
      testing::ElementsAre(ContentSuggestionsModuleType::kShortcuts,
                           ContentSuggestionsModuleType::kTabResumption));

  // NTP surface: TabResumption 20.0 still beats Shortcuts 10.0 + 5.0 = 15.0.
  start_data_source.startSurface = NO;
  ExpectAnnotatedNumericResult(
      mock_segmentation_service,
      MakeAnnotatedNumericResult({
          {segmentation_platform::kTabResumption, 20.0f},
          {segmentation_platform::kShortcuts, 10.0f},
      }));
  [ranking_model.get() fetchLatestMagicStackRanking];
  EXPECT_THAT(ModuleTypesFromRank(delegate.rank),
              testing::ElementsAre(ContentSuggestionsModuleType::kTabResumption,
                                   ContentSuggestionsModuleType::kShortcuts));
}

// Tests that additive offsets push negative base scores upward on both Start
// and NTP surfaces (where multiplicative weights would invert the effect).
TEST_F(MagicStackRankingModelTest, TestNegativeBaseScoresUseAdditiveOffset) {
  scoped_feature_list_.InitAndEnableFeatureWithParameters(
      kMagicStackSurfaceAwareRanking,
      {{kMagicStackStartSurfaceResumeBoost.name, "5.0"},
       {kMagicStackNTPAccelerateBoost.name, "5.0"}});
  _setUpListMediator.shouldShowSetUpList = NO;

  FakeHomeStartDataSource* start_data_source =
      [[FakeHomeStartDataSource alloc] init];
  testing::NiceMock<segmentation_platform::MockSegmentationPlatformService>
      mock_segmentation_service;
  ScopedRankingModel ranking_model =
      CreateRankingModel(&mock_segmentation_service,
                         LevelUpServiceFactory::GetForProfile(GetProfile()));
  FakeMagicStackRankingModelDelegate* delegate =
      [[FakeMagicStackRankingModelDelegate alloc] init];
  ranking_model.get().delegate = delegate;
  ranking_model.get().homeStartDataSource = start_data_source;

  // Start surface: -52.0 + 5.0 = -47.0 beats -50.0.
  start_data_source.startSurface = YES;
  ExpectAnnotatedNumericResult(
      mock_segmentation_service,
      MakeAnnotatedNumericResult({
          {segmentation_platform::kShortcuts, -50.0f},
          {segmentation_platform::kTabResumption, -52.0f},
      }));
  [ranking_model.get() fetchLatestMagicStackRanking];
  EXPECT_THAT(ModuleTypesFromRank(delegate.rank),
              testing::ElementsAre(ContentSuggestionsModuleType::kTabResumption,
                                   ContentSuggestionsModuleType::kShortcuts));

  // NTP surface: -52.0 + 5.0 = -47.0 beats -50.0.
  start_data_source.startSurface = NO;
  ExpectAnnotatedNumericResult(
      mock_segmentation_service,
      MakeAnnotatedNumericResult({
          {segmentation_platform::kTabResumption, -50.0f},
          {segmentation_platform::kShortcuts, -52.0f},
      }));
  [ranking_model.get() fetchLatestMagicStackRanking];
  EXPECT_THAT(
      ModuleTypesFromRank(delegate.rank),
      testing::ElementsAre(ContentSuggestionsModuleType::kShortcuts,
                           ContentSuggestionsModuleType::kTabResumption));
}

// Tests that equal raw scores produce a deterministic alphabetical label order
// via `GetAllResults()` and `std::stable_sort`.
TEST_F(MagicStackRankingModelTest, TestRawScoreTieBreakingIsDeterministic) {
  scoped_feature_list_.InitAndEnableFeatureWithParameters(
      kMagicStackSurfaceAwareRanking,
      {{kMagicStackStartSurfaceResumeBoost.name, "0.0"},
       {kMagicStackStartSurfaceCrossDeviceBoost.name, "0.0"},
       {kMagicStackNTPAccelerateBoost.name, "0.0"}});
  _setUpListMediator.shouldShowSetUpList = NO;
  // Make Safety Check visible so three permanent cards participate in ties.
  GetProfile()->GetPrefs()->SetInteger(
      prefs::kHomeCustomizationMagicStackSafetyCheckIssuesCount, 1);

  FakeHomeStartDataSource* start_data_source =
      [[FakeHomeStartDataSource alloc] init];
  start_data_source.startSurface = NO;

  testing::NiceMock<segmentation_platform::MockSegmentationPlatformService>
      mock_segmentation_service;
  ScopedRankingModel ranking_model =
      CreateRankingModel(&mock_segmentation_service,
                         LevelUpServiceFactory::GetForProfile(GetProfile()));
  FakeMagicStackRankingModelDelegate* delegate =
      [[FakeMagicStackRankingModelDelegate alloc] init];
  ranking_model.get().delegate = delegate;
  ranking_model.get().homeStartDataSource = start_data_source;

  // Equal raw scores sort deterministically regardless of `class_labels` order
  // (`SafetyCheck` < `Shortcuts` < `TabResumption`).
  ExpectAnnotatedNumericResult(
      mock_segmentation_service,
      MakeAnnotatedNumericResult({
          {segmentation_platform::kTabResumption, 0.0f},
          {segmentation_platform::kShortcuts, 0.0f},
          {segmentation_platform::kSafetyCheck, 0.0f},
      }));
  [ranking_model.get() fetchLatestMagicStackRanking];
  EXPECT_THAT(
      ModuleTypesFromRank(delegate.rank),
      testing::ElementsAre(ContentSuggestionsModuleType::kSafetyCheck,
                           ContentSuggestionsModuleType::kShortcuts,
                           ContentSuggestionsModuleType::kTabResumption));
}

// Tests that equal post-boost adjusted scores break ties deterministically in
// alphabetical label order via `GetAllResults()` and `std::stable_sort`.
TEST_F(MagicStackRankingModelTest, TestPostBoostTieBreakingIsDeterministic) {
  scoped_feature_list_.InitAndEnableFeatureWithParameters(
      kMagicStackSurfaceAwareRanking,
      {{kMagicStackStartSurfaceResumeBoost.name, "5.0"},
       {kMagicStackStartSurfaceCrossDeviceBoost.name, "0.0"},
       {kMagicStackNTPAccelerateBoost.name, "0.0"}});
  _setUpListMediator.shouldShowSetUpList = NO;

  FakeHomeStartDataSource* start_data_source =
      [[FakeHomeStartDataSource alloc] init];
  start_data_source.startSurface = YES;

  testing::NiceMock<segmentation_platform::MockSegmentationPlatformService>
      mock_segmentation_service;
  ScopedRankingModel ranking_model =
      CreateRankingModel(&mock_segmentation_service,
                         LevelUpServiceFactory::GetForProfile(GetProfile()));
  FakeMagicStackRankingModelDelegate* delegate =
      [[FakeMagicStackRankingModelDelegate alloc] init];
  ranking_model.get().delegate = delegate;
  ranking_model.get().homeStartDataSource = start_data_source;

  // Shortcuts (5.0) vs TabResumption (0.0 + 5.0 = 5.0) on Start breaks
  // deterministically (`Shortcuts` before `TabResumption`).
  ExpectAnnotatedNumericResult(
      mock_segmentation_service,
      MakeAnnotatedNumericResult({
          {segmentation_platform::kTabResumption, 0.0f},
          {segmentation_platform::kShortcuts, 5.0f},
      }));
  [ranking_model.get() fetchLatestMagicStackRanking];
  EXPECT_THAT(
      ModuleTypesFromRank(delegate.rank),
      testing::ElementsAre(ContentSuggestionsModuleType::kShortcuts,
                           ContentSuggestionsModuleType::kTabResumption));
}

// Tests that the optional `kMagicStackStartSurfaceCrossDeviceBoost` adds on top
// of `kMagicStackStartSurfaceResumeBoost` only for synced tabs
// (`kLastSyncedTab`) on the Start surface, and that a nil `itemConfig` does not
// falsely match `kLastSyncedTab == 0`.
TEST_F(MagicStackRankingModelTest, TestCrossDeviceTabResumptionBoost) {
  scoped_feature_list_.InitAndEnableFeatureWithParameters(
      kMagicStackSurfaceAwareRanking,
      {{kMagicStackStartSurfaceResumeBoost.name, "5.0"},
       {kMagicStackStartSurfaceCrossDeviceBoost.name, "3.0"},
       {kMagicStackNTPAccelerateBoost.name, "0.0"}});
  _setUpListMediator.shouldShowSetUpList = NO;

  FakeHomeStartDataSource* start_data_source =
      [[FakeHomeStartDataSource alloc] init];
  start_data_source.startSurface = YES;

  testing::NiceMock<segmentation_platform::MockSegmentationPlatformService>
      mock_segmentation_service;
  // Base gap is 6.0: local (+5.0 -> -1.0) loses to Shortcuts (0.0);
  // cross-device (+5.0 + 3.0 -> +2.0) beats Shortcuts (0.0).
  const auto make_scores = []() {
    return MakeAnnotatedNumericResult({
        {segmentation_platform::kShortcuts, 0.0f},
        {segmentation_platform::kTabResumption, -6.0f},
    });
  };

  ScopedRankingModel ranking_model =
      CreateRankingModel(&mock_segmentation_service,
                         LevelUpServiceFactory::GetForProfile(GetProfile()));
  FakeMagicStackRankingModelDelegate* delegate =
      [[FakeMagicStackRankingModelDelegate alloc] init];
  ranking_model.get().delegate = delegate;
  ranking_model.get().homeStartDataSource = start_data_source;

  // Local tab (`kMostRecentTab`): only +5.0 boost applies, so Shortcuts stays
  // first.
  TabResumptionConfig* local_config = [[TabResumptionConfig alloc]
      initWithItemType:TabResumptionItemType::kMostRecentTab];
  local_config.tabURL = GURL("http://local.example.com");
  _tabResumptionMediator.overrideItemConfig = local_config;
  ExpectAnnotatedNumericResult(mock_segmentation_service, make_scores());
  [ranking_model.get() fetchLatestMagicStackRanking];
  EXPECT_THAT(
      ModuleTypesFromRank(delegate.rank),
      testing::ElementsAre(ContentSuggestionsModuleType::kShortcuts,
                           ContentSuggestionsModuleType::kTabResumption));

  // Cross-device synced tab (`kLastSyncedTab`): +5.0 + 3.0 = +8.0 boost moves
  // TabResumption ahead of Shortcuts on Start.
  TabResumptionConfig* synced_config = [[TabResumptionConfig alloc]
      initWithItemType:TabResumptionItemType::kLastSyncedTab];
  synced_config.tabURL = GURL("http://synced.example.com");
  _tabResumptionMediator.overrideItemConfig = synced_config;
  ExpectAnnotatedNumericResult(mock_segmentation_service, make_scores());
  [ranking_model.get() fetchLatestMagicStackRanking];
  EXPECT_THAT(ModuleTypesFromRank(delegate.rank),
              testing::ElementsAre(ContentSuggestionsModuleType::kTabResumption,
                                   ContentSuggestionsModuleType::kShortcuts));

  // NTP surface (`isStartSurface = NO`): synced tab gets NO boost.
  start_data_source.startSurface = NO;
  ExpectAnnotatedNumericResult(mock_segmentation_service, make_scores());
  [ranking_model.get() fetchLatestMagicStackRanking];
  EXPECT_THAT(
      ModuleTypesFromRank(delegate.rank),
      testing::ElementsAre(ContentSuggestionsModuleType::kShortcuts,
                           ContentSuggestionsModuleType::kTabResumption));

  // When `itemConfig` is nil at ranking time, messaging `itemType` on nil must
  // NOT falsely match `kLastSyncedTab == 0`, so only the base `+5.0` Start
  // boost applies (`-1.0 < 0.0`) and late arrival inserts at index 1 behind
  // `Shortcuts`.
  start_data_source.startSurface = YES;
  _tabResumptionMediator.returnNilItemConfig = YES;
  ExpectAnnotatedNumericResult(mock_segmentation_service, make_scores());
  [ranking_model.get() fetchLatestMagicStackRanking];
  EXPECT_THAT(ModuleTypesFromRank(delegate.rank),
              testing::ElementsAre(ContentSuggestionsModuleType::kShortcuts));

  _tabResumptionMediator.returnNilItemConfig = NO;
  _tabResumptionMediator.overrideItemConfig = local_config;
  [ranking_model.get() tabResumptionMediatorDidReceiveItem];
  EXPECT_EQ(delegate.lastInsertedItem, local_config);
  EXPECT_EQ(delegate.lastInsertionIndex, 1u);
}

// Tests that a late-arriving synced cross-device `TabResumption` item after
// segmentation completes recomputes the surface-aware order so
// `kMagicStackStartSurfaceCrossDeviceBoost` applies on Start, but not on NTP.
TEST_F(MagicStackRankingModelTest,
       TestLateCrossDeviceTabResumptionArrivalAppliesBoost) {
  scoped_feature_list_.InitAndEnableFeatureWithParameters(
      kMagicStackSurfaceAwareRanking,
      {{kMagicStackStartSurfaceResumeBoost.name, "5.0"},
       {kMagicStackStartSurfaceCrossDeviceBoost.name, "3.0"},
       {kMagicStackNTPAccelerateBoost.name, "0.0"}});
  _setUpListMediator.shouldShowSetUpList = NO;

  FakeHomeStartDataSource* start_data_source =
      [[FakeHomeStartDataSource alloc] init];
  start_data_source.startSurface = YES;

  testing::NiceMock<segmentation_platform::MockSegmentationPlatformService>
      mock_segmentation_service;
  // Base gap is 6.0: without cross-device boost (+5.0 -> -1.0) Shortcuts (0.0)
  // wins; with cross-device boost (+5.0 + 3.0 -> +2.0) TabResumption wins.
  const auto make_scores = []() {
    return MakeAnnotatedNumericResult({
        {segmentation_platform::kShortcuts, 0.0f},
        {segmentation_platform::kTabResumption, -6.0f},
    });
  };

  ScopedRankingModel ranking_model =
      CreateRankingModel(&mock_segmentation_service,
                         LevelUpServiceFactory::GetForProfile(GetProfile()));
  FakeMagicStackRankingModelDelegate* delegate =
      [[FakeMagicStackRankingModelDelegate alloc] init];
  ranking_model.get().delegate = delegate;
  ranking_model.get().homeStartDataSource = start_data_source;

  TabResumptionConfig* synced_config = [[TabResumptionConfig alloc]
      initWithItemType:TabResumptionItemType::kLastSyncedTab];
  synced_config.tabURL = GURL("http://synced.example.com");

  // Start surface: segmentation resolves before `itemConfig` is available,
  // then late cross-device arrival recomputes order and inserts at index 0.
  _tabResumptionMediator.returnNilItemConfig = YES;
  ExpectAnnotatedNumericResult(mock_segmentation_service, make_scores());
  [ranking_model.get() fetchLatestMagicStackRanking];
  EXPECT_THAT(ModuleTypesFromRank(delegate.rank),
              testing::ElementsAre(ContentSuggestionsModuleType::kShortcuts));

  _tabResumptionMediator.returnNilItemConfig = NO;
  _tabResumptionMediator.overrideItemConfig = synced_config;
  [ranking_model.get() tabResumptionMediatorDidReceiveItem];
  EXPECT_EQ(delegate.lastInsertedItem, synced_config);
  EXPECT_EQ(delegate.lastInsertionIndex, 0u);

  // NTP surface: late cross-device arrival receives no boost and inserts at
  // index 1 behind `Shortcuts`.
  start_data_source.startSurface = NO;
  _tabResumptionMediator.returnNilItemConfig = YES;
  ExpectAnnotatedNumericResult(mock_segmentation_service, make_scores());
  [ranking_model.get() fetchLatestMagicStackRanking];
  EXPECT_THAT(ModuleTypesFromRank(delegate.rank),
              testing::ElementsAre(ContentSuggestionsModuleType::kShortcuts));

  _tabResumptionMediator.returnNilItemConfig = NO;
  _tabResumptionMediator.overrideItemConfig = synced_config;
  [ranking_model.get() tabResumptionMediatorDidReceiveItem];
  EXPECT_EQ(delegate.lastInsertedItem, synced_config);
  EXPECT_EQ(delegate.lastInsertionIndex, 1u);
}

// Tests that `MagicStackRankingModel` preserves Set Up List pinning, ephemeral
// card pinning, Safety Check hiding with zero issues, Level Up fallback append,
// neutral-card scoring, and safe skipping of deprecated/unknown labels.
TEST_F(MagicStackRankingModelTest, TestSurfaceAwareRankingPreservesInvariants) {
  scoped_feature_list_.InitWithFeaturesAndParameters(
      {{kMagicStackSurfaceAwareRanking,
        {{kMagicStackStartSurfaceResumeBoost.name, "5.0"},
         {kMagicStackNTPAccelerateBoost.name, "5.0"}}},
       {kIOSLevelUp, {}}},
      {});
  GetProfile()->GetPrefs()->SetBoolean(prefs::kLevelUpOptIn, true);
  GetProfile()->GetPrefs()->SetInteger(
      prefs::kHomeCustomizationMagicStackSafetyCheckIssuesCount, 0);

  commerce::MockShoppingService* shopping_service =
      static_cast<commerce::MockShoppingService*>(
          commerce::ShoppingServiceFactory::GetForProfile(GetProfile()));
  shopping_service->SetIsShoppingListEligible(true);
  shopping_service->SetGetAllSubscriptionsCallbackValue({});

  std::unique_ptr<LevelUpService> level_up_service =
      std::make_unique<LevelUpService>(GetProfile()->GetPrefs());

  FakeHomeStartDataSource* start_data_source =
      [[FakeHomeStartDataSource alloc] init];
  start_data_source.startSurface = YES;

  testing::NiceMock<segmentation_platform::MockSegmentationPlatformService>
      mock_segmentation_service;
  EXPECT_CALL(mock_segmentation_service,
              GetClassificationResult(
                  segmentation_platform::kEphemeralHomeModuleBackendKey,
                  testing::_, testing::_, testing::_))
      .WillOnce([](const std::string&,
                   const segmentation_platform::PredictionOptions&,
                   scoped_refptr<segmentation_platform::InputContext>,
                   segmentation_platform::ClassificationResultCallback cb) {
        segmentation_platform::ClassificationResult result(
            segmentation_platform::PredictionStatus::kSucceeded);
        result.ordered_labels = {
            segmentation_platform::kPriceTrackingNotificationPromo};
        std::move(cb).Run(result);
      });
  // `LevelUp` intentionally omitted to verify append-if-missing fallback.
  // Deprecated `ParcelTracking`, `MostVisitedTiles`, and an unknown label must
  // be ignored without crashing.
  ExpectAnnotatedNumericResult(
      mock_segmentation_service,
      MakeAnnotatedNumericResult({
          {segmentation_platform::kMostVisitedTiles, 100.0f},
          {segmentation_platform::kParcelTracking, 90.0f},
          {"UnknownFutureCard", 80.0f},
          {segmentation_platform::kSafetyCheck, 50.0f},
          {segmentation_platform::kShortcuts, 2.0f},
          {segmentation_platform::kTabResumption, 0.0f},
      }));

  ScopedRankingModel ranking_model =
      CreateRankingModel(&mock_segmentation_service, level_up_service.get());
  FakeMagicStackRankingModelDelegate* delegate =
      [[FakeMagicStackRankingModelDelegate alloc] init];
  base::test::TestFuture<void> ranking_ready;
  [delegate setRankingOrderCallback:ranking_ready.GetCallback()];
  ranking_model.get().delegate = delegate;
  ranking_model.get().homeStartDataSource = start_data_source;

  [ranking_model.get() fetchLatestMagicStackRanking];
  ASSERT_TRUE(ranking_ready.Wait());

  // Expected order: pinned Set Up List, pinned Price Tracking promo ephemeral
  // card, boosted TabResumption (5.0), Shortcuts (2.0), appended LevelUp.
  // Safety Check is hidden because previous & current issues counts are 0.
  EXPECT_THAT(
      ModuleTypesFromRank(delegate.rank),
      testing::ElementsAre(ContentSuggestionsModuleType::kCompactedSetUpList,
                           ContentSuggestionsModuleType::kPriceTrackingPromo,
                           ContentSuggestionsModuleType::kTabResumption,
                           ContentSuggestionsModuleType::kShortcuts,
                           ContentSuggestionsModuleType::kLevelUp));
}

// Tests that `SafetyCheck` and `LevelUp` are treated as neutral intent (no
// surface boost) on both the Start and NTP surfaces when explicitly ranked by
// the model.
TEST_F(MagicStackRankingModelTest, TestNeutralCardsReceiveNoBoost) {
  scoped_feature_list_.InitWithFeaturesAndParameters(
      {{kMagicStackSurfaceAwareRanking,
        {{kMagicStackStartSurfaceResumeBoost.name, "5.0"},
         {kMagicStackNTPAccelerateBoost.name, "5.0"}}},
       {kIOSLevelUp, {}}},
      {});
  _setUpListMediator.shouldShowSetUpList = NO;
  GetProfile()->GetPrefs()->SetBoolean(prefs::kLevelUpOptIn, true);
  GetProfile()->GetPrefs()->SetInteger(
      prefs::kHomeCustomizationMagicStackSafetyCheckIssuesCount, 1);

  std::unique_ptr<LevelUpService> level_up_service =
      std::make_unique<LevelUpService>(GetProfile()->GetPrefs());
  FakeHomeStartDataSource* start_data_source =
      [[FakeHomeStartDataSource alloc] init];

  testing::NiceMock<segmentation_platform::MockSegmentationPlatformService>
      mock_segmentation_service;
  ScopedRankingModel ranking_model =
      CreateRankingModel(&mock_segmentation_service, level_up_service.get());
  FakeMagicStackRankingModelDelegate* delegate =
      [[FakeMagicStackRankingModelDelegate alloc] init];
  ranking_model.get().delegate = delegate;
  ranking_model.get().homeStartDataSource = start_data_source;

  // Start surface: TabResumption (0 + 5 = 5) overtakes SafetyCheck (4) and
  // LevelUp (3); SafetyCheck and LevelUp preserve their base order over
  // Shortcuts (1).
  start_data_source.startSurface = YES;
  ExpectAnnotatedNumericResult(
      mock_segmentation_service,
      MakeAnnotatedNumericResult({
          {segmentation_platform::kSafetyCheck, 4.0f},
          {segmentation_platform::kLevelUp, 3.0f},
          {segmentation_platform::kShortcuts, 1.0f},
          {segmentation_platform::kTabResumption, 0.0f},
      }));
  [ranking_model.get() fetchLatestMagicStackRanking];
  EXPECT_THAT(ModuleTypesFromRank(delegate.rank),
              testing::ElementsAre(ContentSuggestionsModuleType::kTabResumption,
                                   ContentSuggestionsModuleType::kSafetyCheck,
                                   ContentSuggestionsModuleType::kLevelUp,
                                   ContentSuggestionsModuleType::kShortcuts));

  // NTP surface: Shortcuts (0 + 5 = 5) overtakes SafetyCheck (4) and
  // LevelUp (3); SafetyCheck and LevelUp preserve their base order over
  // TabResumption (1).
  start_data_source.startSurface = NO;
  ExpectAnnotatedNumericResult(
      mock_segmentation_service,
      MakeAnnotatedNumericResult({
          {segmentation_platform::kSafetyCheck, 4.0f},
          {segmentation_platform::kLevelUp, 3.0f},
          {segmentation_platform::kTabResumption, 1.0f},
          {segmentation_platform::kShortcuts, 0.0f},
      }));
  [ranking_model.get() fetchLatestMagicStackRanking];
  EXPECT_THAT(
      ModuleTypesFromRank(delegate.rank),
      testing::ElementsAre(ContentSuggestionsModuleType::kShortcuts,
                           ContentSuggestionsModuleType::kSafetyCheck,
                           ContentSuggestionsModuleType::kLevelUp,
                           ContentSuggestionsModuleType::kTabResumption));
}

// Tests that a failed `AnnotatedNumericResult` (`kFailed` or `kNotReady`) does
// not crash or notify the delegate, and that a failed re-fetch keeps the
// ranking unready so late async insertions are ignored.
TEST_F(MagicStackRankingModelTest, TestFailedAnnotatedNumericResult) {
  scoped_feature_list_.InitAndEnableFeature(kMagicStackSurfaceAwareRanking);
  _setUpListMediator.shouldShowSetUpList = NO;

  testing::NiceMock<segmentation_platform::MockSegmentationPlatformService>
      mock_segmentation_service;
  ScopedRankingModel ranking_model =
      CreateRankingModel(&mock_segmentation_service,
                         LevelUpServiceFactory::GetForProfile(GetProfile()));
  FakeMagicStackRankingModelDelegate* delegate =
      [[FakeMagicStackRankingModelDelegate alloc] init];
  ranking_model.get().delegate = delegate;

  for (segmentation_platform::PredictionStatus status :
       {segmentation_platform::PredictionStatus::kFailed,
        segmentation_platform::PredictionStatus::kNotReady}) {
    SCOPED_TRACE(static_cast<int>(status));
    ExpectAnnotatedNumericResult(
        mock_segmentation_service,
        segmentation_platform::AnnotatedNumericResult(status));

    [ranking_model.get() fetchLatestMagicStackRanking];
    EXPECT_TRUE(ranking_model.get().hasReceivedMagicStackResponse);
    EXPECT_EQ(delegate.rankingOrderCallbackCount, 0u);
    EXPECT_EQ(delegate.rank, nil);
  }

  // First fetch succeeds; a subsequent failed fetch must leave the ranking
  // unready so late `TabResumption` arrival does not insert against stale
  // state.
  ExpectAnnotatedNumericResult(
      mock_segmentation_service,
      MakeAnnotatedNumericResult({
          {segmentation_platform::kShortcuts, 1.0f},
          {segmentation_platform::kTabResumption, 0.0f},
      }));
  [ranking_model.get() fetchLatestMagicStackRanking];
  EXPECT_EQ(delegate.rankingOrderCallbackCount, 1u);

  ExpectAnnotatedNumericResult(
      mock_segmentation_service,
      segmentation_platform::AnnotatedNumericResult(
          segmentation_platform::PredictionStatus::kFailed));
  [ranking_model.get() fetchLatestMagicStackRanking];
  EXPECT_EQ(delegate.rankingOrderCallbackCount, 1u);

  [ranking_model.get() tabResumptionMediatorDidReceiveItem];
  EXPECT_EQ(delegate.lastInsertedItem, nil);
}

// Tests that empty `AnnotatedNumericResult` outputs (missing `output_config` or
// empty `class_labels`) are ignored gracefully without notifying the delegate.
TEST_F(MagicStackRankingModelTest, TestEmptyAnnotatedNumericOutputConfig) {
  scoped_feature_list_.InitAndEnableFeature(kMagicStackSurfaceAwareRanking);

  std::vector<
      std::pair<std::string, segmentation_platform::AnnotatedNumericResult>>
      cases;

  // Missing `output_config`.
  cases.emplace_back("missing_output_config",
                     segmentation_platform::AnnotatedNumericResult(
                         segmentation_platform::PredictionStatus::kSucceeded));

  // Empty `class_labels`.
  {
    segmentation_platform::AnnotatedNumericResult empty_labels(
        segmentation_platform::PredictionStatus::kSucceeded);
    empty_labels.result.mutable_output_config()
        ->mutable_predictor()
        ->mutable_multi_class_classifier();
    cases.emplace_back("empty_class_labels", std::move(empty_labels));
  }

  testing::NiceMock<segmentation_platform::MockSegmentationPlatformService>
      mock_segmentation_service;
  ScopedRankingModel ranking_model =
      CreateRankingModel(&mock_segmentation_service,
                         LevelUpServiceFactory::GetForProfile(GetProfile()));
  FakeMagicStackRankingModelDelegate* delegate =
      [[FakeMagicStackRankingModelDelegate alloc] init];
  ranking_model.get().delegate = delegate;

  for (const auto& [name, malformed_result] : cases) {
    SCOPED_TRACE(name);
    ExpectAnnotatedNumericResult(mock_segmentation_service, malformed_result);

    [ranking_model.get() fetchLatestMagicStackRanking];
    EXPECT_TRUE(ranking_model.get().hasReceivedMagicStackResponse);
    EXPECT_EQ(delegate.rankingOrderCallbackCount, 0u);
    EXPECT_EQ(delegate.rank, nil);
  }
}

// Tests that the real default `IosModuleRanker` places `TabResumption` ahead of
// `Shortcuts` on the Start surface (both on cold cache and on a subsequent
// cached Start fetch after NTP) and `Shortcuts` ahead of `TabResumption` on the
// NTP surface when `kMagicStackSurfaceAwareRanking` is enabled, while keeping
// Set Up List pinned first.
TEST_F(MagicStackRankingModelTest,
       TestEndToEndSurfaceAwareRankingWithDefaultModel) {
  scoped_feature_list_.InitAndEnableFeature(kMagicStackSurfaceAwareRanking);

  FakeHomeStartDataSource* start_data_source =
      [[FakeHomeStartDataSource alloc] init];
  FakeMagicStackRankingModelDelegate* delegate =
      [[FakeMagicStackRankingModelDelegate alloc] init];
  _magicStackRankingModel.delegate = delegate;
  _magicStackRankingModel.homeStartDataSource = start_data_source;

  // Cold-cache Start surface boosts `TabResumption` above `Shortcuts`.
  start_data_source.startSurface = YES;
  base::test::TestFuture<void> start_ranking_ready;
  [delegate setRankingOrderCallback:start_ranking_ready.GetCallback()];
  [_magicStackRankingModel fetchLatestMagicStackRanking];
  ASSERT_TRUE(start_ranking_ready.Wait());
  EXPECT_TRUE(_magicStackRankingModel.hasReceivedMagicStackResponse);
  EXPECT_THAT(
      ModuleTypesFromRank(delegate.rank),
      testing::ElementsAre(ContentSuggestionsModuleType::kCompactedSetUpList,
                           ContentSuggestionsModuleType::kTabResumption,
                           ContentSuggestionsModuleType::kShortcuts));

  // NTP surface runs on-demand (updating the cache with surface-neutral raw
  // scores) and boosts `Shortcuts` above `TabResumption`.
  start_data_source.startSurface = NO;
  base::test::TestFuture<void> ntp_ranking_ready;
  [delegate setRankingOrderCallback:ntp_ranking_ready.GetCallback()];
  [_magicStackRankingModel fetchLatestMagicStackRanking];
  ASSERT_TRUE(ntp_ranking_ready.Wait());
  EXPECT_THAT(
      ModuleTypesFromRank(delegate.rank),
      testing::ElementsAre(ContentSuggestionsModuleType::kCompactedSetUpList,
                           ContentSuggestionsModuleType::kShortcuts,
                           ContentSuggestionsModuleType::kTabResumption));

  // Returning to Start hits the cached `ForCached(true)` path and still boosts
  // `TabResumption` above `Shortcuts` from the surface-neutral cached scores.
  start_data_source.startSurface = YES;
  base::test::TestFuture<void> cached_start_ranking_ready;
  [delegate setRankingOrderCallback:cached_start_ranking_ready.GetCallback()];
  [_magicStackRankingModel fetchLatestMagicStackRanking];
  ASSERT_TRUE(cached_start_ranking_ready.Wait());
  EXPECT_THAT(
      ModuleTypesFromRank(delegate.rank),
      testing::ElementsAre(ContentSuggestionsModuleType::kCompactedSetUpList,
                           ContentSuggestionsModuleType::kTabResumption,
                           ContentSuggestionsModuleType::kShortcuts));
}

// Tests that Gemini tip signals are not added to the segmentation
// `InputContext` when `kMagicStackGeminiTipIos` is disabled.
TEST_F(MagicStackRankingModelTest, TestGeminiSignalsOmittedWhenFlagDisabled) {
  RecordingFakeGeminiService fake_gemini_service;
  scoped_refptr<segmentation_platform::InputContext> context =
      FetchGeminiInputContext(
          /*enabled_features=*/{kPageActionMenu},
          /*disabled_features=*/
          {segmentation_platform::features::kMagicStackGeminiTipIos},
          &fake_gemini_service);
  ASSERT_TRUE(context);
  EXPECT_EQ(context->GetMetadataArgument(
                segmentation_platform::kGeminiLocationEligible),
            std::nullopt);
  EXPECT_EQ(context->GetMetadataArgument(
                segmentation_platform::kGeminiAccountAndPolicyEligible),
            std::nullopt);
  EXPECT_EQ(context->GetMetadataArgument(
                segmentation_platform::kGeminiNotUsedRecently),
            std::nullopt);
  EXPECT_EQ(context->GetMetadataArgument(
                segmentation_platform::kAIModeNotUsedRecently),
            std::nullopt);
}

// Tests that `kGeminiLocationEligible` reflects `IsPageActionMenuEnabled()`,
// including when disabled or overridden by `kGeminiKillSwitch`.
TEST_F(MagicStackRankingModelTest, TestGeminiLocationEligibleSignal) {
  // Page action menu disabled -> `0.0f`.
  scoped_refptr<segmentation_platform::InputContext> disabled_context =
      FetchGeminiInputContext(
          /*enabled_features=*/{segmentation_platform::features::
                                    kMagicStackGeminiTipIos},
          /*disabled_features=*/{kPageActionMenu, kGeminiKillSwitch});
  ASSERT_TRUE(disabled_context);
  EXPECT_EQ(disabled_context->GetMetadataArgument(
                segmentation_platform::kGeminiLocationEligible),
            segmentation_platform::processing::ProcessedValue::FromFloat(0.0f));

  // Page action menu enabled -> `1.0f`.
  scoped_refptr<segmentation_platform::InputContext> enabled_context =
      FetchGeminiInputContext();
  ASSERT_TRUE(enabled_context);
  EXPECT_EQ(enabled_context->GetMetadataArgument(
                segmentation_platform::kGeminiLocationEligible),
            segmentation_platform::processing::ProcessedValue::FromFloat(1.0f));

  // Kill switch enabled -> `0.0f` even when `kPageActionMenu` is enabled.
  scoped_refptr<segmentation_platform::InputContext> kill_switch_context =
      FetchGeminiInputContext(
          /*enabled_features=*/{segmentation_platform::features::
                                    kMagicStackGeminiTipIos,
                                kPageActionMenu, kGeminiKillSwitch},
          /*disabled_features=*/{});
  ASSERT_TRUE(kill_switch_context);
  EXPECT_EQ(kill_switch_context->GetMetadataArgument(
                segmentation_platform::kGeminiLocationEligible),
            segmentation_platform::processing::ProcessedValue::FromFloat(0.0f));
}

// Tests that `kGeminiNotUsedRecently` tracks `signals::kGeminiUsed` in
// `TipsManager` across the 30-day recency window.
TEST_F(MagicStackRankingModelTest, TestGeminiNotUsedRecentlyViaTipsManager) {
  // Never fired -> `1.0f`.
  scoped_refptr<segmentation_platform::InputContext> initial_context =
      FetchGeminiInputContext();
  ASSERT_TRUE(initial_context);
  EXPECT_EQ(initial_context->GetMetadataArgument(
                segmentation_platform::kGeminiNotUsedRecently),
            segmentation_platform::processing::ProcessedValue::FromFloat(1.0f));

  TipsManagerIOS* tips_manager =
      TipsManagerIOSFactory::GetForProfile(GetProfile());
  ASSERT_TRUE(tips_manager);
  EXPECT_TRUE(tips_manager->NotifySignal(
      segmentation_platform::tips_manager::signals::kGeminiUsed));

  // Signal fired within 30 days -> `0.0f`.
  scoped_refptr<segmentation_platform::InputContext> recent_context =
      FetchGeminiInputContext();
  ASSERT_TRUE(recent_context);
  EXPECT_EQ(recent_context->GetMetadataArgument(
                segmentation_platform::kGeminiNotUsedRecently),
            segmentation_platform::processing::ProcessedValue::FromFloat(0.0f));

  // Move signal past the 30-day recency window -> `1.0f`.
  ASSERT_NO_FATAL_FAILURE(SetTipsManagerSignalTimestamp(
      GetProfile()->GetPrefs(),
      segmentation_platform::tips_manager::signals::kGeminiUsed,
      base::Time::Now() - base::Days(31)));
  scoped_refptr<segmentation_platform::InputContext> expired_context =
      FetchGeminiInputContext();
  ASSERT_TRUE(expired_context);
  EXPECT_EQ(expired_context->GetMetadataArgument(
                segmentation_platform::kGeminiNotUsedRecently),
            segmentation_platform::processing::ProcessedValue::FromFloat(1.0f));
}

// Tests that `kGeminiNotUsedRecently` respects
// `prefs::kLastGeminiInteractionTimestamp` to bootstrap returning Gemini users
// even when `TipsManager` has no recent signal.
TEST_F(MagicStackRankingModelTest,
       TestGeminiNotUsedRecentlyViaLastInteractionTimestampPref) {
  // Recent timestamp (< 30 days ago) without TipsManager signal -> `0.0f`.
  GetProfile()->GetPrefs()->SetTime(prefs::kLastGeminiInteractionTimestamp,
                                    base::Time::Now() - base::Days(10));
  scoped_refptr<segmentation_platform::InputContext> recent_pref_context =
      FetchGeminiInputContext();
  ASSERT_TRUE(recent_pref_context);
  EXPECT_EQ(recent_pref_context->GetMetadataArgument(
                segmentation_platform::kGeminiNotUsedRecently),
            segmentation_platform::processing::ProcessedValue::FromFloat(0.0f));

  // Timestamp at or beyond 30 days ago -> `1.0f`.
  GetProfile()->GetPrefs()->SetTime(prefs::kLastGeminiInteractionTimestamp,
                                    base::Time::Now() - base::Days(30));
  scoped_refptr<segmentation_platform::InputContext> expired_pref_context =
      FetchGeminiInputContext();
  ASSERT_TRUE(expired_pref_context);
  EXPECT_EQ(expired_pref_context->GetMetadataArgument(
                segmentation_platform::kGeminiNotUsedRecently),
            segmentation_platform::processing::ProcessedValue::FromFloat(1.0f));
}

// Tests that `kAIModeNotUsedRecently` tracks `signals::kAIModeUsed` in
// `TipsManager` across the 30-day recency window.
TEST_F(MagicStackRankingModelTest, TestAIModeNotUsedRecentlyViaTipsManager) {
  // Never fired -> `1.0f`.
  scoped_refptr<segmentation_platform::InputContext> initial_context =
      FetchGeminiInputContext();
  ASSERT_TRUE(initial_context);
  EXPECT_EQ(initial_context->GetMetadataArgument(
                segmentation_platform::kAIModeNotUsedRecently),
            segmentation_platform::processing::ProcessedValue::FromFloat(1.0f));

  TipsManagerIOS* tips_manager =
      TipsManagerIOSFactory::GetForProfile(GetProfile());
  ASSERT_TRUE(tips_manager);
  EXPECT_TRUE(tips_manager->NotifySignal(
      segmentation_platform::tips_manager::signals::kAIModeUsed));

  // Signal fired within 30 days -> `0.0f`.
  scoped_refptr<segmentation_platform::InputContext> recent_context =
      FetchGeminiInputContext();
  ASSERT_TRUE(recent_context);
  EXPECT_EQ(recent_context->GetMetadataArgument(
                segmentation_platform::kAIModeNotUsedRecently),
            segmentation_platform::processing::ProcessedValue::FromFloat(0.0f));

  // Move signal past the 30-day recency window -> `1.0f`.
  ASSERT_NO_FATAL_FAILURE(SetTipsManagerSignalTimestamp(
      GetProfile()->GetPrefs(),
      segmentation_platform::tips_manager::signals::kAIModeUsed,
      base::Time::Now() - base::Days(31)));
  scoped_refptr<segmentation_platform::InputContext> expired_context =
      FetchGeminiInputContext();
  ASSERT_TRUE(expired_context);
  EXPECT_EQ(expired_context->GetMetadataArgument(
                segmentation_platform::kAIModeNotUsedRecently),
            segmentation_platform::processing::ProcessedValue::FromFloat(1.0f));
}

// Tests that `kGeminiAccountAndPolicyEligible` is `0.0f` when
// `prefs::kGeminiEnabledByPolicy` disallows Gemini, and remains `1.0f` when
// `prefs::kGeminiEnabledByPolicy` is allowed even if
// `prefs::kGenAiEnabledByPolicy` is disallowed.
TEST_F(MagicStackRankingModelTest,
       TestGeminiAccountAndPolicyEligibleDisallowedByPolicy) {
  SignInWithFakeIdentity();

  RecordingFakeGeminiService fake_gemini_service;
  fake_gemini_service.SetIsEligible(true);

  // Baseline with both policies allowed -> `1.0f`.
  scoped_refptr<segmentation_platform::InputContext> allowed_context =
      FetchGeminiInputContext(&fake_gemini_service);
  ASSERT_TRUE(allowed_context);
  EXPECT_EQ(allowed_context->GetMetadataArgument(
                segmentation_platform::kGeminiAccountAndPolicyEligible),
            segmentation_platform::processing::ProcessedValue::FromFloat(1.0f));

  // Disallowed by `prefs::kGeminiEnabledByPolicy` -> `0.0f`.
  GetProfile()->GetPrefs()->SetInteger(
      prefs::kGeminiEnabledByPolicy,
      static_cast<int>(gemini::SettingsPolicy::kNotAllowed));
  scoped_refptr<segmentation_platform::InputContext> gemini_disallowed_context =
      FetchGeminiInputContext(&fake_gemini_service);
  ASSERT_TRUE(gemini_disallowed_context);
  EXPECT_EQ(gemini_disallowed_context->GetMetadataArgument(
                segmentation_platform::kGeminiAccountAndPolicyEligible),
            segmentation_platform::processing::ProcessedValue::FromFloat(0.0f));

  // `GeminiAllowedByPolicy` checks only `prefs::kGeminiEnabledByPolicy`
  // (`GenAiDefaultSettings` is mapped into it by the policy handler only when
  // `GeminiSettings` is unset), so `kAllowed` stays `1.0f` even when
  // `prefs::kGenAiEnabledByPolicy` is `kNotAllowed`.
  GetProfile()->GetPrefs()->SetInteger(
      prefs::kGeminiEnabledByPolicy,
      static_cast<int>(gemini::SettingsPolicy::kAllowed));
  GetProfile()->GetPrefs()->SetInteger(
      prefs::kGenAiEnabledByPolicy,
      static_cast<int>(gemini::GenAiDefaultSettingsPolicy::kNotAllowed));
  scoped_refptr<segmentation_platform::InputContext> genai_disallowed_context =
      FetchGeminiInputContext(&fake_gemini_service);
  ASSERT_TRUE(genai_disallowed_context);
  EXPECT_EQ(genai_disallowed_context->GetMetadataArgument(
                segmentation_platform::kGeminiAccountAndPolicyEligible),
            segmentation_platform::processing::ProcessedValue::FromFloat(1.0f));
}

// Tests that signed-in eligible non-opted-in users have eligible Gemini signals
// and trigger an enterprise eligibility check.
TEST_F(MagicStackRankingModelTest,
       TestGeminiSignalsSignedInEligibleNonOptedIn) {
  SignInWithFakeIdentity();
  GetProfile()->GetPrefs()->SetBoolean(prefs::kIOSBwgConsent, false);

  RecordingFakeGeminiService fake_gemini_service;
  fake_gemini_service.SetIsEligible(true);

  scoped_refptr<segmentation_platform::InputContext> context =
      FetchGeminiInputContext(&fake_gemini_service);
  ASSERT_TRUE(context);
  EXPECT_EQ(fake_gemini_service.enterprise_eligibility_check_count(), 1);
  EXPECT_EQ(context->GetMetadataArgument(
                segmentation_platform::kGeminiLocationEligible),
            segmentation_platform::processing::ProcessedValue::FromFloat(1.0f));
  EXPECT_EQ(context->GetMetadataArgument(
                segmentation_platform::kGeminiAccountAndPolicyEligible),
            segmentation_platform::processing::ProcessedValue::FromFloat(1.0f));
  EXPECT_EQ(context->GetMetadataArgument(
                segmentation_platform::kGeminiNotUsedRecently),
            segmentation_platform::processing::ProcessedValue::FromFloat(1.0f));
  EXPECT_EQ(context->GetMetadataArgument(
                segmentation_platform::kAIModeNotUsedRecently),
            segmentation_platform::processing::ProcessedValue::FromFloat(1.0f));
}

// Tests that signed-in eligible opted-in users without recent Gemini usage
// remain eligible for the Gemini tip.
TEST_F(MagicStackRankingModelTest,
       TestGeminiSignalsSignedInEligibleOptedInWithoutRecentUsage) {
  SignInWithFakeIdentity();
  GetProfile()->GetPrefs()->SetBoolean(prefs::kIOSBwgConsent, true);

  RecordingFakeGeminiService fake_gemini_service;
  fake_gemini_service.SetIsEligible(true);

  scoped_refptr<segmentation_platform::InputContext> context =
      FetchGeminiInputContext(&fake_gemini_service);
  ASSERT_TRUE(context);
  EXPECT_EQ(context->GetMetadataArgument(
                segmentation_platform::kGeminiAccountAndPolicyEligible),
            segmentation_platform::processing::ProcessedValue::FromFloat(1.0f));
  EXPECT_EQ(context->GetMetadataArgument(
                segmentation_platform::kGeminiNotUsedRecently),
            segmentation_platform::processing::ProcessedValue::FromFloat(1.0f));
}

// Tests that signed-in users marked ineligible by `GeminiService` (or when
// `GeminiService` is null) produce `0.0f` for
// `kGeminiAccountAndPolicyEligible`.
TEST_F(MagicStackRankingModelTest,
       TestGeminiAccountAndPolicyEligibleSignedInIneligible) {
  SignInWithFakeIdentity();

  RecordingFakeGeminiService fake_gemini_service;
  fake_gemini_service.SetIsEligible(false);

  scoped_refptr<segmentation_platform::InputContext> ineligible_context =
      FetchGeminiInputContext(&fake_gemini_service);
  ASSERT_TRUE(ineligible_context);
  EXPECT_EQ(fake_gemini_service.enterprise_eligibility_check_count(), 1);
  EXPECT_EQ(ineligible_context->GetMetadataArgument(
                segmentation_platform::kGeminiAccountAndPolicyEligible),
            segmentation_platform::processing::ProcessedValue::FromFloat(0.0f));

  // Null `GeminiService` for a signed-in user should also yield `0.0f`.
  scoped_refptr<segmentation_platform::InputContext> null_service_context =
      FetchGeminiInputContext(/*gemini_service=*/nullptr);
  ASSERT_TRUE(null_service_context);
  EXPECT_EQ(null_service_context->GetMetadataArgument(
                segmentation_platform::kGeminiAccountAndPolicyEligible),
            segmentation_platform::processing::ProcessedValue::FromFloat(0.0f));
}

// Tests that signed-out users derive `kGeminiAccountAndPolicyEligible` from
// `AuthenticationService::SigninEnabled()`.
TEST_F(MagicStackRankingModelTest,
       TestGeminiAccountAndPolicyEligibleSignedOut) {
  AuthenticationService* auth_service =
      AuthenticationServiceFactory::GetForProfile(GetProfile());
  ASSERT_FALSE(auth_service->HasPrimaryIdentity());
  ASSERT_TRUE(auth_service->SigninEnabled());

  RecordingFakeGeminiService fake_gemini_service;

  // Signed-out with sign-in enabled -> `1.0f`.
  scoped_refptr<segmentation_platform::InputContext> signin_enabled_context =
      FetchGeminiInputContext(&fake_gemini_service);
  ASSERT_TRUE(signin_enabled_context);
  EXPECT_EQ(fake_gemini_service.enterprise_eligibility_check_count(), 0);
  EXPECT_EQ(signin_enabled_context->GetMetadataArgument(
                segmentation_platform::kGeminiAccountAndPolicyEligible),
            segmentation_platform::processing::ProcessedValue::FromFloat(1.0f));

  // Signed-out with sign-in disabled -> `0.0f`.
  GetLocalState()->SetBoolean(prefs::kSigninAllowedOnDevice, false);
  ASSERT_FALSE(auth_service->SigninEnabled());
  scoped_refptr<segmentation_platform::InputContext> signin_disabled_context =
      FetchGeminiInputContext(&fake_gemini_service);
  ASSERT_TRUE(signin_disabled_context);
  EXPECT_EQ(signin_disabled_context->GetMetadataArgument(
                segmentation_platform::kGeminiAccountAndPolicyEligible),
            segmentation_platform::processing::ProcessedValue::FromFloat(0.0f));
}
