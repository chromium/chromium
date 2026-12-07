// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/commerce/commerce_ui_tab_helper.h"

#include <memory>
#include <vector>

#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/default_clock.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/call_to_action/call_to_action_lock.h"
#include "chrome/browser/ui/commerce/discounts_page_action_controller.h"
#include "chrome/browser/ui/page_action/test_support/mock_page_action_controller.h"
#include "chrome/browser/ui/side_panel/mock_side_panel_ui.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/views/commerce/discounts_page_action_view_controller.h"
#include "chrome/browser/ui/views/commerce/price_insights_page_action_view_controller.h"
#include "chrome/test/base/testing_profile.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/test/test_bookmark_client.h"
#include "components/commerce/core/commerce_feature_list.h"
#include "components/commerce/core/mock_account_checker.h"
#include "components/commerce/core/mock_shopping_service.h"
#include "components/commerce/core/price_tracking_utils.h"
#include "components/commerce/core/shopping_service.h"
#include "components/commerce/core/subscriptions/commerce_subscription.h"
#include "components/commerce/core/test_utils.h"
#include "components/image_fetcher/core/mock_image_fetcher.h"
#include "components/image_fetcher/core/request_metadata.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/ukm/test_ukm_recorder.h"
#include "content/public/browser/navigation_details.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_web_contents_factory.h"
#include "content/public/test/web_contents_tester.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "ui/base/unowned_user_data/user_data_factory.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_skia.h"
#include "url/gurl.h"

namespace commerce {

namespace {

const char kProductUrl[] = "http://example.com";
const char kProductImageUrl[] = "http://example.com/image.png";
const uint64_t kClusterId = 12345L;
const char kProductClusterTitle[] = "Product Cluster Title";

// Build a ProductInfo with the specified cluster ID, image URL and cluster
// title.
//   * If the image URL is not specified, it is left empty in the info object.
//   * If the cluster_title is not specified, it is left empty in the info
//   object.
std::optional<ProductInfo> CreateProductInfo(
    uint64_t cluster_id,
    const GURL& url = GURL(),
    const std::string cluster_title = std::string()) {
  std::optional<ProductInfo> info;
  info.emplace();
  info->product_cluster_id = cluster_id;
  if (!url.is_empty()) {
    info->image_url = url;
  }
  if (!cluster_title.empty()) {
    info->product_cluster_title = cluster_title;
  }
  return info;
}

enum class TestSyncConfig {
  // Feature toggles off, SetIsSyncFeatureEnabledIncludingBookmarks true.
  kTransportModeFeatureOff_SignedInWithSyncFeartureOn,
  // Feature toggles on, SetIsSyncFeatureEnabledIncludingBookmarks false.
  kTransportModeFeatureOn_SignedInWithSyncFeartureOff,
  // Feature toggles on, SetIsSyncFeatureEnabledIncludingBookmarks true.
  kTransportModeFeatureOn_SignedInWithSyncFeartureOn,
};

}  // namespace

using ukm::builders::Shopping_ShoppingInformation;

class CommerceUiTabHelperTest : public testing::TestWithParam<TestSyncConfig> {
 public:
  CommerceUiTabHelperTest()
      : shopping_service_(std::make_unique<MockShoppingService>()),
        image_fetcher_(std::make_unique<image_fetcher::MockImageFetcher>()),
        account_checker_(std::make_unique<MockAccountChecker>()) {
    auto client = std::make_unique<bookmarks::TestBookmarkClient>();

    client->SetIsSyncFeatureEnabledIncludingBookmarks(
        IsSyncFeatureEnabledIncludingBookmarks());
    if (IsTransportModeFeatureEnabled()) {
      sync_features_.InitWithFeatures(
          /*enabled_features=*/{switches::kSyncEnableBookmarksInTransportMode},
          /*disabled_features=*/{});
    } else {
      sync_features_.InitWithFeatures(
          /*enabled_features=*/{},
          /*disabled_features=*/{
              switches::kSyncEnableBookmarksInTransportMode});
    }
    bookmark_model_ =
        bookmarks::TestBookmarkClient::CreateModelWithClient(std::move(client));
    if (IsTransportModeFeatureEnabled()) {
      bookmark_model_->CreateAccountPermanentFolders();
    }
    shopping_service_->SetAccountChecker(account_checker_.get());
  }

  bool IsTransportModeFeatureEnabled() {
    switch (GetParam()) {
      case TestSyncConfig::kTransportModeFeatureOff_SignedInWithSyncFeartureOn:
        return false;
      case TestSyncConfig::kTransportModeFeatureOn_SignedInWithSyncFeartureOff:
        return true;
      case TestSyncConfig::kTransportModeFeatureOn_SignedInWithSyncFeartureOn:
        return true;
    }
    NOTREACHED();
  }

  bool IsSyncFeatureEnabledIncludingBookmarks() {
    switch (GetParam()) {
      case TestSyncConfig::kTransportModeFeatureOff_SignedInWithSyncFeartureOn:
        return true;
      case TestSyncConfig::kTransportModeFeatureOn_SignedInWithSyncFeartureOff:
        return false;
      case TestSyncConfig::kTransportModeFeatureOn_SignedInWithSyncFeartureOn:
        return true;
    }
    NOTREACHED();
  }

  CommerceUiTabHelperTest(const CommerceUiTabHelperTest&) = delete;
  CommerceUiTabHelperTest operator=(const CommerceUiTabHelperTest&) = delete;
  ~CommerceUiTabHelperTest() override = default;

  void SetUp() override {
    web_contents_ = test_web_contents_factory_.CreateWebContents(&profile_);
    ON_CALL(tab_interface_, GetContents())
        .WillByDefault(testing::Return(web_contents_));
    ON_CALL(tab_interface_, GetUnownedUserDataHost())
        .WillByDefault(testing::ReturnRef(data_host_));
    ON_CALL(tab_interface_, GetBrowserWindowInterface())
        .WillByDefault(testing::Return(&browser_window_interface_));
    ON_CALL(browser_window_interface_, GetUnownedUserDataHost())
        .WillByDefault(testing::ReturnRef(window_data_host_));
    // Register the call to action controller.
    call_to_action_ =
        std::make_unique<CallToActionLock>(&browser_window_interface_);
    call_to_action_scoped_lock_ = call_to_action_->AcquireLock();

    side_panel_registry_ = std::make_unique<SidePanelRegistry>(&tab_interface_);
    tab_helper_ = std::make_unique<commerce::CommerceUiTabHelper>(
        tab_interface_, shopping_service_.get(), bookmark_model_.get(),
        image_fetcher_.get(), side_panel_registry_.get());

    discounts_page_action_controller_ =
        std::make_unique<DiscountsPageActionViewController>(
            tab_interface_, page_action_controller_, *tab_helper_.get());

    price_insights_page_action_controller_ =
        std::make_unique<PriceInsightsPageActionViewController>(
            tab_interface_, page_action_controller_);
  }

  void TestBody() override {}

  void TearDown() override {
    price_insights_page_action_controller_.reset();
    discounts_page_action_controller_.reset();
    // Make sure the tab helper id destroyed before any of its dependencies are.
    tab_helper_.reset();
  }

  // Simulates TabFeatures::~TabFeatures() member destruction order when a tab
  // is detached or closed re-entrantly while WebContents remains alive.
  void DestroyTabFeaturesInOrder() {
    price_insights_page_action_controller_.reset();
    discounts_page_action_controller_.reset();
    tab_helper_.reset();
    side_panel_registry_.reset();
  }

  void NavigateToPriceInsightsProductPage() {
    commerce::SetUpPriceInsightsEligibility(&features_, account_checker_.get(),
                                            true);
    std::optional<ProductInfo> product_info = CreateProductInfo(
        kClusterId, GURL(kProductImageUrl), kProductClusterTitle);
    shopping_service_->SetResponseForGetProductInfoForUrl(product_info);
    std::optional<PriceInsightsInfo> price_insights_info =
        CreateValidPriceInsightsInfo(true, true, PriceBucket::kLowPrice);
    shopping_service_->SetResponseForGetPriceInsightsInfoForUrl(
        price_insights_info);

    SimulateNavigationCommitted(GURL(kProductUrl));
    ASSERT_TRUE(side_panel_registry_->GetEntryForKey(
        SidePanelEntry::Key(SidePanelEntry::Id::kShoppingInsights)));
  }

  void SetupImageFetcherForSimpleImage() {
    ON_CALL(*image_fetcher_, FetchImageAndData_)
        .WillByDefault(
            [](const GURL& image_url,
               image_fetcher::ImageDataFetcherCallback* image_data_callback,
               image_fetcher::ImageFetcherCallback* image_callback,
               image_fetcher::ImageFetcherParams params) {
              SkBitmap bitmap;
              bitmap.allocN32Pixels(1, 1);
              gfx::Image image =
                  gfx::Image(gfx::ImageSkia::CreateFrom1xBitmap(bitmap));

              std::move(*image_callback)
                  .Run(std::move(image), image_fetcher::RequestMetadata());
            });
  }

  void SimulateNavigationCommitted(const GURL& url) {
    auto* web_content_tester =
        content::WebContentsTester::For(web_contents_.get());
    web_content_tester->SetLastCommittedURL(url);
    web_content_tester->NavigateAndCommit(url);
    web_content_tester->TestDidFinishLoad(url);

    base::RunLoop().RunUntilIdle();
  }

  // Passthrough to private methods in ShoppindListUiTabHelper:
  void HandleProductInfoResponse(const GURL& url,
                                 const std::optional<ProductInfo>& info) {
    tab_helper_->HandleProductInfoResponse(url, info);
  }

  // Passthrough methods for access to protected members.
  const std::optional<bool>& GetPendingTrackingStateForTesting() {
    return tab_helper_->GetPendingTrackingStateForTesting();
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
  // Must outlive `web_contents_`.
  content::TestWebContentsFactory test_web_contents_factory_;
  raw_ptr<content::WebContents> web_contents_;
  ui::UnownedUserDataHost data_host_;
  ui::UnownedUserDataHost window_data_host_;
  std::unique_ptr<CallToActionLock> call_to_action_;
  MockBrowserWindowInterface browser_window_interface_;
  tabs::MockTabInterface tab_interface_;
  std::unique_ptr<CommerceUiTabHelper> tab_helper_;
  std::unique_ptr<MockShoppingService> shopping_service_;
  std::unique_ptr<bookmarks::BookmarkModel> bookmark_model_;
  std::unique_ptr<image_fetcher::MockImageFetcher> image_fetcher_;
  std::unique_ptr<SidePanelRegistry> side_panel_registry_;
  std::unique_ptr<MockAccountChecker> account_checker_;
  page_actions::MockPageActionController page_action_controller_;
  std::unique_ptr<DiscountsPageActionViewController>
      discounts_page_action_controller_;
  std::unique_ptr<PriceInsightsPageActionViewController>
      price_insights_page_action_controller_;
  std::unique_ptr<ScopedCallToActionLock> call_to_action_scoped_lock_;
  base::test::ScopedFeatureList sync_features_;
  base::test::ScopedFeatureList features_;
};

TEST_P(CommerceUiTabHelperTest, FromTabInterface) {
  EXPECT_EQ(CommerceUiTabHelper::From(nullptr), nullptr);
  EXPECT_EQ(CommerceUiTabHelper::From(&tab_interface_), tab_helper_.get());

  ui::UnownedUserDataHost other_tab_data_host;
  tabs::MockTabInterface other_tab;
  ON_CALL(other_tab, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(other_tab_data_host));
  EXPECT_EQ(CommerceUiTabHelper::From(&other_tab), nullptr);

  // Holds a raw_ref to `tab_helper_`, so reset it before `tab_helper_`.
  discounts_page_action_controller_.reset();
  tab_helper_.reset();
  EXPECT_EQ(CommerceUiTabHelper::From(&tab_interface_), nullptr);
}

// Make sure unsubscribe without a bookmark for the current page is functional.
TEST_P(CommerceUiTabHelperTest, TestSubscriptionChangeNoBookmark) {
  // Intentionally create a bookmark with a URL different from the known
  // product URL but use the same cluster ID.
  AddProductBookmark(bookmark_model_.get(), u"title",
                     GURL("https://example.com/different_url.html"), kClusterId,
                     true);

  std::optional<ProductInfo> info =
      CreateProductInfo(kClusterId, GURL(kProductImageUrl));

  shopping_service_->SetResponseForGetProductInfoForUrl(info);
  shopping_service_->SetIsSubscribedCallbackValue(true);
  shopping_service_->SetSubscribeCallbackValue(true);

  SimulateNavigationCommitted(GURL(kProductUrl));

  EXPECT_CALL(
      *shopping_service_,
      Unsubscribe(VectorHasSubscriptionWithId(base::NumberToString(kClusterId)),
                  testing::_))
      .Times(1);

  tab_helper_->SetPriceTrackingState(false, true, base::DoNothing());
  base::RunLoop().RunUntilIdle();
}

TEST_P(CommerceUiTabHelperTest, TestShoppingInsightsSidePanelAvailable) {
  ASSERT_FALSE(side_panel_registry_->GetEntryForKey(
      SidePanelEntry::Key(SidePanelEntry::Id::kShoppingInsights)));

  commerce::SetUpPriceInsightsEligibility(&features_, account_checker_.get(),
                                          true);

  std::optional<ProductInfo> product_info = CreateProductInfo(
      kClusterId, GURL(kProductImageUrl), kProductClusterTitle);
  shopping_service_->SetResponseForGetProductInfoForUrl(product_info);

  std::optional<PriceInsightsInfo> price_insights_info =
      CreateValidPriceInsightsInfo(true, true, PriceBucket::kLowPrice);
  shopping_service_->SetResponseForGetPriceInsightsInfoForUrl(
      price_insights_info);

  SimulateNavigationCommitted(GURL(kProductUrl));

  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(side_panel_registry_->GetEntryForKey(
      SidePanelEntry::Key(SidePanelEntry::Id::kShoppingInsights)));
}

TEST_P(CommerceUiTabHelperTest, TestShoppingInsightsSidePanelUnavailable) {
  ASSERT_FALSE(side_panel_registry_->GetEntryForKey(
      SidePanelEntry::Key(SidePanelEntry::Id::kShoppingInsights)));

  shopping_service_->SetResponseForGetProductInfoForUrl(std::nullopt);
  commerce::SetUpPriceInsightsEligibility(&features_, account_checker_.get(),
                                          true);

  SimulateNavigationCommitted(GURL(kProductUrl));

  base::RunLoop().RunUntilIdle();

  EXPECT_FALSE(side_panel_registry_->GetEntryForKey(
      SidePanelEntry::Key(SidePanelEntry::Id::kShoppingInsights)));
}

TEST_P(CommerceUiTabHelperTest,
       NavigationDeregisterDuringCloseDoesNotUseAfterFree) {
  commerce::SetUpPriceInsightsEligibility(&features_, account_checker_.get(),
                                          true);
  shopping_service_->SetResponseForGetProductInfoForUrl(CreateProductInfo(
      kClusterId, GURL(kProductImageUrl), kProductClusterTitle));
  shopping_service_->SetResponseForGetPriceInsightsInfoForUrl(
      CreateValidPriceInsightsInfo(true, true, PriceBucket::kLowPrice));

  SimulateNavigationCommitted(GURL(kProductUrl));
  const SidePanelEntry::Key key(SidePanelEntry::Id::kShoppingInsights);
  SidePanelEntry* entry = side_panel_registry_->GetEntryForKey(key);
  ASSERT_NE(entry, nullptr);
  base::WeakPtr<SidePanelEntry> weak_entry = entry->GetWeakPtr();

  MockSidePanelUI side_panel_ui(window_data_host_);
  ON_CALL(side_panel_ui, IsSidePanelEntryShowing(key))
      .WillByDefault(testing::Return(true));
  const SidePanelEntry::Key other_key(SidePanelEntry::Id::kLens);
  bool deregistered_during_close = false;
  EXPECT_CALL(side_panel_ui, Close(testing::_, testing::_))
      .WillOnce([&](SidePanelEntryHideReason, bool) {
        deregistered_during_close = side_panel_registry_->Deregister(key);
        // Allocate a different entry immediately after freeing `entry` so a
        // stale `entry->key()` read after Close() either UAFs or deregisters
        // `other_key`.
        side_panel_registry_->Register(std::make_unique<SidePanelEntry>(
            other_key, base::BindRepeating([](SidePanelEntryScope&) {
              return SidePanelNativeView(std::make_unique<views::View>());
            }),
            /*default_content_width_callback=*/base::NullCallback()));
      });

  shopping_service_->SetResponseForGetProductInfoForUrl(std::nullopt);
  SimulateNavigationCommitted(GURL("http://other.example.com"));

  EXPECT_TRUE(deregistered_during_close);
  EXPECT_FALSE(weak_entry);
  EXPECT_EQ(side_panel_registry_->GetEntryForKey(key), nullptr);
  EXPECT_NE(side_panel_registry_->GetEntryForKey(other_key), nullptr);
}

TEST_P(CommerceUiTabHelperTest,
       TestPriceInsightsIconNotAvailableIfEmptyProductInfo) {
  commerce::SetUpPriceInsightsEligibility(&features_, account_checker_.get(),
                                          true);
  shopping_service_->SetResponseForGetProductInfoForUrl(std::nullopt);

  SimulateNavigationCommitted(GURL(kProductUrl));
  base::RunLoop().RunUntilIdle();

  EXPECT_FALSE(tab_helper_->ShouldShowPriceInsightsIconView());
}

TEST_P(CommerceUiTabHelperTest,
       TestPriceInsightsIconNotAvailableIfNoProductClusterTitle) {
  commerce::SetUpPriceInsightsEligibility(&features_, account_checker_.get(),
                                          true);

  std::optional<ProductInfo> info =
      CreateProductInfo(kClusterId, GURL(kProductImageUrl));
  shopping_service_->SetResponseForGetProductInfoForUrl(info);

  SimulateNavigationCommitted(GURL(kProductUrl));
  base::RunLoop().RunUntilIdle();

  EXPECT_FALSE(tab_helper_->ShouldShowPriceInsightsIconView());
}

TEST_P(CommerceUiTabHelperTest, TestRecordShoppingInformationUKM) {
  ukm::TestAutoSetUkmRecorder ukm_recorder;

  features_.InitWithFeatures(
      /*enabled_features=*/{commerce::kPriceInsights,
                            commerce::kEnableDiscountInfoApi},
      /*disabled_features=*/{});
  commerce::SetUpDiscountEligibilityForAccount(account_checker_.get(), true);

  std::optional<ProductInfo> product_info = CreateProductInfo(
      kClusterId, GURL(kProductImageUrl), kProductClusterTitle);
  shopping_service_->SetResponseForGetProductInfoForUrl(product_info);

  std::optional<PriceInsightsInfo> price_insights_info =
      CreateValidPriceInsightsInfo(true, true, PriceBucket::kLowPrice);
  shopping_service_->SetResponseForGetPriceInsightsInfoForUrl(
      price_insights_info);
  shopping_service_->SetResponseForGetDiscountInfoForUrl(
      {commerce::CreateValidDiscountInfo(
          /*detail=*/"Get 10% off",
          /*terms_and_conditions=*/"",
          /*value_in_text=*/"$10 off", /*discount_code=*/"discount_code",
          /*id=*/123,
          /*is_merchant_wide=*/true,
          (base::DefaultClock::GetInstance()->Now() + base::Days(2))
              .InSecondsFSinceUnixEpoch())});

  SimulateNavigationCommitted(GURL(kProductUrl));

  base::RunLoop().RunUntilIdle();

  auto entries =
      ukm_recorder.GetEntriesByName(Shopping_ShoppingInformation::kEntryName);
  ASSERT_EQ(1u, entries.size());
  ukm_recorder.ExpectEntryMetric(
      entries[0], Shopping_ShoppingInformation::kHasPriceInsightsName, 1);
  ukm_recorder.ExpectEntryMetric(
      entries[0], Shopping_ShoppingInformation::kIsPriceTrackableName, 1);
  ukm_recorder.ExpectEntryMetric(
      entries[0], Shopping_ShoppingInformation::kIsShoppingContentName, 1);
  ukm_recorder.ExpectEntryMetric(
      entries[0], Shopping_ShoppingInformation::kHasDiscountName, 1);
}

TEST_P(CommerceUiTabHelperTest,
       DestroyTabHelperDuringSidePanelCloseOnNavigation) {
  MockSidePanelUI mock_side_panel_ui(window_data_host_);
  NavigateToPriceInsightsProductPage();

  ON_CALL(mock_side_panel_ui, IsSidePanelEntryShowing(SidePanelEntryKey(
                                  SidePanelEntry::Id::kShoppingInsights)))
      .WillByDefault(testing::Return(true));
  EXPECT_CALL(mock_side_panel_ui, Close(testing::_, testing::_))
      .WillOnce([this](SidePanelEntryHideReason, bool) {
        DestroyTabFeaturesInOrder();
      });

  SimulateNavigationCommitted(GURL("http://example.com/other"));
  EXPECT_EQ(tab_helper_, nullptr);
}

INSTANTIATE_TEST_SUITE_P(
    ,
    CommerceUiTabHelperTest,
    testing::Values(
        TestSyncConfig::kTransportModeFeatureOff_SignedInWithSyncFeartureOn,
        TestSyncConfig::kTransportModeFeatureOn_SignedInWithSyncFeartureOff,
        TestSyncConfig::kTransportModeFeatureOn_SignedInWithSyncFeartureOn),
    [](const testing::TestParamInfo<TestSyncConfig>& info) {
      switch (info.param) {
        case TestSyncConfig::
            kTransportModeFeatureOff_SignedInWithSyncFeartureOn:
          return "TransportModeFeatureOff_SignedInWithSyncFeartureOn";
        case TestSyncConfig::
            kTransportModeFeatureOn_SignedInWithSyncFeartureOff:
          return "TransportModeFeatureOn_SignedInWithSyncFeartureOff";
        case TestSyncConfig::kTransportModeFeatureOn_SignedInWithSyncFeartureOn:
          return "TransportModeFeatureOn_SignedInWithSyncFeartureOn";
      }
    });

}  // namespace commerce
