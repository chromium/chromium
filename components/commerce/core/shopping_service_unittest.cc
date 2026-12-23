// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/commerce/core/shopping_service.h"

#include <algorithm>
#include <array>
#include <string>
#include <type_traits>

#include "base/functional/bind.h"
#include "base/i18n/language_tag.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/values.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/bookmarks/test/test_bookmark_client.h"
#include "components/commerce/core/commerce_constants.h"
#include "components/commerce/core/commerce_feature_list.h"
#include "components/commerce/core/commerce_utils.h"
#include "components/commerce/core/feature_utils.h"
#include "components/commerce/core/mock_account_checker.h"
#include "components/commerce/core/mock_discount_infos_storage.h"
#include "components/commerce/core/pref_names.h"
#include "components/commerce/core/prefs.h"
#include "components/commerce/core/proto/shopping_page_types.pb.h"
#include "components/commerce/core/shopping_service_test_base.h"
#include "components/commerce/core/test_utils.h"
#include "components/history/core/browser/history_types.h"
#include "components/history/core/browser/url_row.h"
#include "components/optimization_guide/core/hints/optimization_guide_decider.h"
#include "components/optimization_guide/core/hints/optimization_guide_decision.h"
#include "components/optimization_guide/core/hints/optimization_metadata.h"
#include "components/optimization_guide/core/optimization_guide_proto_util.h"
#include "components/optimization_guide/proto/hints.pb.h"
#include "components/power_bookmarks/core/power_bookmark_utils.h"
#include "components/power_bookmarks/core/proto/power_bookmark_meta.pb.h"
#include "components/power_bookmarks/core/proto/shopping_specifics.pb.h"
#include "components/prefs/testing_pref_service.h"
#include "components/search/ntp_features.h"
#include "components/sessions/core/mock_tab_restore_service.h"
#include "components/sessions/core/serialized_navigation_entry.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/test/test_sync_service.h"
#include "components/unified_consent/pref_names.h"
#include "net/base/url_util.h"
#include "testing/gtest/include/gtest/gtest.h"

using optimization_guide::AnyWrapProto;
using optimization_guide::OptimizationGuideDecision;
using optimization_guide::OptimizationGuideDecisionCallback;
using optimization_guide::OptimizationMetadata;
using optimization_guide::proto::Any;
using optimization_guide::proto::OptimizationType;

using testing::_;

namespace commerce {

namespace {

const char kProductUrl[] = "http://example.com/";
const char kTitle[] = "product title";
const char kGpcTitle[] = "product gpc title";
const char kImageUrl[] = "http://example.com/image.png";
const uint64_t kOfferId = 123;
const uint64_t kClusterId = 456;
const char kCountryCode[] = "US";
const char kCurrencyCode[] = "USD";
const int64_t kPrice = 1000;
const int64_t kNewPrice = 500;

const char kMerchantUrl[] = "http://example.com/merchant";
const float kStarRating = 4.5;
const uint32_t kCountRating = 1000;
const char kDetailsPageUrl[] = "http://example.com/merchant_details_page";
const bool kHasReturnPolicy = true;
const bool kContainsSensitiveContent = false;

const char kEligibleCountry[] = "US";
constexpr auto kEligibleLocale = base::i18n::GetKnownLanguageTag("en-US");
constexpr auto kIneligibleLocale = base::i18n::GetKnownLanguageTag("und");

const char kPriceInsightsUrl[] = "http://example.com/price_insight";
const int64_t kLowTypicalPrice = 2000;
const int64_t kHighTypicalPrice = 3000;
const char kAnotherCurrencyCode[] = "EUR";
const char kAttributes[] = "Unlocked, 128GB";
const char kJackpotUrl[] = "http://example.com/jackpot";

const char kDiscountsUrl1[] = "http://example.com/discounts_1";
const char kDiscountsUrl2[] = "http://example.com/discounts_2";
const char kDiscountLanguageCode[] = "en-US";
const char kDiscountDetail[] = "details";
const char kDiscountTerms[] = "terms";
const char kDiscountValueText[] = "10% off";
const double kDiscountExpiryTime = 1000000;
const char kDiscountCode[] = "discount code";
const uint64_t kDiscountId1 = 111;
const uint64_t kDiscountOfferId = 123456;

const std::vector<std::vector<std::string>> kProductCategories = {
    {"Dress", "Red Dress"}};

using NiceMockWebWrapper = testing::NiceMock<MockWebWrapper>;
using PriceSummary_ProductOfferCondition::
    PriceSummary_ProductOfferCondition_CONDITION_NEW;

}  // namespace

class ShoppingServiceTest : public ShoppingServiceTestBase {
 public:
  ShoppingServiceTest()
      : ShoppingServiceTest(syncer::SyncService::TransportState::ACTIVE) {}
  ShoppingServiceTest(const ShoppingServiceTest&) = delete;
  ShoppingServiceTest operator=(const ShoppingServiceTest&) = delete;
  ~ShoppingServiceTest() override = default;

  explicit ShoppingServiceTest(
      syncer::SyncService::TransportState initial_sync_transport_state) {
    // `syncer::kSyncEnableBookmarksInTransportMode` must be enabled too in
    // order to use account bookmarks.
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{switches::kSyncEnableBookmarksInTransportMode},
        /*disabled_features=*/{});
    bookmark_model_->CreateAccountPermanentFolders();
    identity_test_env_->MakePrimaryAccountAvailable(
        "test@example.com", signin::ConsentLevel::kSignin);

    sync_service_->SetSignedIn(signin::ConsentLevel::kSignin);
    sync_service_->SetMaxTransportState(initial_sync_transport_state);

    static_cast<bookmarks::TestBookmarkClient*>(bookmark_model_->client())
        ->SetIsSyncFeatureEnabledIncludingBookmarks(false);
  }

  void HandleOptGuideProductInfoResponse(const GURL& url,
                                         WebWrapper* web,
                                         ProductInfoCallback callback,
                                         bool attempt_on_demand,
                                         OptimizationGuideDecision decision,
                                         const OptimizationMetadata& metadata) {
    shopping_service_->HandleOptGuideProductInfoResponse(
        url, web, std::move(callback), attempt_on_demand, decision, metadata);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Test that product info is processed correctly.
TEST_F(ShoppingServiceTest, TestProductInfoResponse) {
  // Ensure a feature that uses product info is enabled. This doesn't
  // necessarily need to be the shopping list.
  test_features_.InitWithFeatures({commerce::kShoppingList}, {});

  OptimizationMetadata meta = opt_guide_->BuildPriceTrackingResponse(
      kTitle, kImageUrl, kOfferId, kClusterId, kCountryCode, kPrice,
      kCurrencyCode, kGpcTitle, kProductCategories);
  opt_guide_->AddPriceSummaryToPriceTrackingResponse(
      &meta, PriceSummary_ProductOfferCondition_CONDITION_NEW, 100u, 200u,
      "usd");
  opt_guide_->AddPriceUpdateToPriceTrackingResponse(&meta, kCurrencyCode,
                                                    kNewPrice, kPrice);

  opt_guide_->SetResponse(GURL(kProductUrl), OptimizationType::PRICE_TRACKING,
                          OptimizationGuideDecision::kTrue, meta);

  base::RunLoop run_loop;
  shopping_service_->GetProductInfoForUrl(
      GURL(kProductUrl),
      base::BindOnce(
          [](base::RunLoop* run_loop, const GURL& url,
             const std::optional<const ProductInfo>& info) {
            ASSERT_EQ(kProductUrl, url.spec());
            ASSERT_TRUE(info.has_value());

            ASSERT_EQ(kTitle, info->title);
            ASSERT_EQ(kGpcTitle, info->product_cluster_title);
            ASSERT_EQ(kImageUrl, info->image_url);
            ASSERT_EQ(kOfferId, info->offer_id);
            ASSERT_EQ(kClusterId, info->product_cluster_id);
            ASSERT_EQ(kCountryCode, info->country_code);

            ASSERT_EQ(kCurrencyCode, info->currency_code);
            ASSERT_EQ(kNewPrice, info->amount_micros);
            ASSERT_TRUE(info->previous_amount_micros.has_value());
            ASSERT_EQ(kPrice, info->previous_amount_micros.value());

            ASSERT_EQ(static_cast<int>(kProductCategories.size()),
                      info->category_data.product_categories().size());

            for (size_t i = 0; i < kProductCategories.size(); i++) {
              auto labels =
                  info->category_data.product_categories()[i].category_labels();
              ASSERT_EQ(static_cast<int>(kProductCategories[i].size()),
                        labels.size());
              for (int j = 0; j < labels.size(); j++) {
                ASSERT_EQ(kProductCategories[i][j],
                          labels[j].category_default_label());
              }
            }

            ASSERT_EQ(1u, info->price_summary.size());
            ASSERT_EQ(PriceSummary_ProductOfferCondition_CONDITION_NEW,
                      info->price_summary[0].condition());
            ASSERT_EQ(100u,
                      info->price_summary[0].lowest_price().amount_micros());
            ASSERT_EQ("usd",
                      info->price_summary[0].lowest_price().currency_code());
            ASSERT_EQ(200u,
                      info->price_summary[0].highest_price().amount_micros());
            ASSERT_EQ("usd",
                      info->price_summary[0].highest_price().currency_code());

            run_loop->Quit();
          },
          &run_loop));
  run_loop.Run();
}

// Test that product info is fetched on demand if there is no web page open but
// the cache has an entry for the queried URL.
TEST_F(ShoppingServiceTest, TestProductInfoResponse_FallbackToOnDemand) {
  // Ensure a feature that uses product info is enabled. This doesn't
  // necessarily need to be the shopping list.
  test_features_.InitWithFeatures({commerce::kShoppingList}, {});

  OptimizationMetadata meta = opt_guide_->BuildPriceTrackingResponse(
      kTitle, kImageUrl, kOfferId, kClusterId, kCountryCode, kPrice,
      kCurrencyCode, kGpcTitle);
  opt_guide_->AddOnDemandShoppingResponse(
      GURL(kProductUrl), OptimizationGuideDecision::kTrue, meta);

  // If the URL is not in the cache, we should not expect a response.
  base::RunLoop run_loop;
  shopping_service_->GetProductInfoForUrl(
      GURL(kProductUrl), base::BindOnce(
                             [](base::RunLoop* run_loop, const GURL& url,
                                const std::optional<const ProductInfo>& info) {
                               ASSERT_EQ(kProductUrl, url.spec());
                               ASSERT_FALSE(info.has_value());
                               run_loop->Quit();
                             },
                             &run_loop));
  run_loop.Run();

  // When the URL is referenced by the cache, we should successfully use the
  // on-demand api.
  GetCache().AddRef(GURL(kProductUrl));

  base::RunLoop run_loop_after_cache;
  shopping_service_->GetProductInfoForUrl(
      GURL(kProductUrl), base::BindOnce(
                             [](base::RunLoop* run_loop, const GURL& url,
                                const std::optional<const ProductInfo>& info) {
                               ASSERT_EQ(kProductUrl, url.spec());
                               ASSERT_TRUE(info.has_value());

                               ASSERT_EQ(kTitle, info->title);
                               ASSERT_EQ(kGpcTitle,
                                         info->product_cluster_title);
                               ASSERT_EQ(kImageUrl, info->image_url);
                               ASSERT_EQ(kOfferId, info->offer_id);
                               ASSERT_EQ(kClusterId, info->product_cluster_id);
                               ASSERT_EQ(kCountryCode, info->country_code);

                               ASSERT_EQ(kCurrencyCode, info->currency_code);
                               ASSERT_EQ(kPrice, info->amount_micros);
                               run_loop->Quit();
                             },
                             &run_loop_after_cache));
  run_loop_after_cache.Run();

  GetCache().RemoveRef(GURL(kProductUrl));
}

TEST_F(ShoppingServiceTest, TestBatchProductInfoResponse) {
  // Ensure a feature that uses product info is enabled. This doesn't
  // necessarily need to be the shopping list.
  test_features_.InitWithFeatures({commerce::kShoppingList}, {});

  const std::string url1 = "http://example.com/1";
  const uint64_t cluster_id1 = 12345L;

  const std::string url2 = "http://example.com/2";
  const uint64_t cluster_id2 = 34567L;

  const std::string url3 = "http://example.com/3";
  const uint64_t cluster_id3 = 56789L;

  const std::string url4 = "http://example.com/not_allowed";
  const uint64_t cluster_id4 = 10000L;

  // Assume 3 of the 4 URLs above are already referenced in the cache.
  GetCache().AddRef(GURL(url1));
  GetCache().AddRef(GURL(url2));
  GetCache().AddRef(GURL(url3));

  // Set up one URL through the "normal" not on-demand path.
  OptimizationMetadata meta1 = opt_guide_->BuildPriceTrackingResponse(
      "", "", 0L, cluster_id1, kCountryCode, 0, kCurrencyCode, "");
  opt_guide_->SetResponse(GURL(url1), OptimizationType::PRICE_TRACKING,
                          OptimizationGuideDecision::kTrue, meta1);

  // Set up two that use on-demand.
  OptimizationMetadata meta2 = opt_guide_->BuildPriceTrackingResponse(
      "", "", 0L, cluster_id2, kCountryCode, 0, kCurrencyCode, "");
  opt_guide_->AddOnDemandShoppingResponse(
      GURL(url2), OptimizationGuideDecision::kTrue, meta2);

  OptimizationMetadata meta3 = opt_guide_->BuildPriceTrackingResponse(
      "", "", 0L, cluster_id3, kCountryCode, 0, kCurrencyCode, "");
  opt_guide_->AddOnDemandShoppingResponse(
      GURL(url3), OptimizationGuideDecision::kTrue, meta3);

  // Set up a final URL that isn't referenced in the cache. This is not
  // expected to be in the result map.
  OptimizationMetadata meta4 = opt_guide_->BuildPriceTrackingResponse(
      "", "", 0L, cluster_id4, kCountryCode, 0, kCurrencyCode, "");
  opt_guide_->AddOnDemandShoppingResponse(
      GURL(url4), OptimizationGuideDecision::kTrue, meta4);

  base::RunLoop run_loop;
  shopping_service_->GetProductInfoForUrls(
      {GURL(url1), GURL(url2), GURL(url3), GURL(url4)},
      base::BindOnce([](const std::map<GURL, std::optional<ProductInfo>>
                            results) {
        ASSERT_EQ(4u, results.size());

        auto r1 = results.find(GURL("http://example.com/1"));
        auto r2 = results.find(GURL("http://example.com/2"));
        auto r3 = results.find(GURL("http://example.com/3"));
        auto r4 = results.find(GURL("http://example.com/not_allowed"));

        // We should have found an entry for all URLs.
        ASSERT_NE(results.end(), r1);
        ASSERT_NE(results.end(), r2);
        ASSERT_NE(results.end(), r3);
        ASSERT_NE(results.end(), r4);

        // All but "not_allowed" should have data.
        ASSERT_TRUE(r1->second.has_value());
        ASSERT_TRUE(r2->second.has_value());
        ASSERT_TRUE(r3->second.has_value());
        ASSERT_FALSE(r4->second.has_value());

        // Ensure we got the correct cluster IDs for the valid URLs.
        ASSERT_EQ(12345L, r1->second->product_cluster_id);
        ASSERT_EQ(34567L, r2->second->product_cluster_id);
        ASSERT_EQ(56789L, r3->second->product_cluster_id);
      }).Then(run_loop.QuitClosure()));

  run_loop.Run();

  GetCache().RemoveRef(GURL(url1));
  GetCache().RemoveRef(GURL(url2));
  GetCache().RemoveRef(GURL(url3));
}

// Test multiple on demand calls to get product info.
TEST_F(ShoppingServiceTest, TestProductInfoResponse_MultipleOnDemandRequests) {
  test_features_.InitWithFeatures({commerce::kShoppingList}, {});
  OptimizationMetadata meta = opt_guide_->BuildPriceTrackingResponse(
      kTitle, kImageUrl, kOfferId, kClusterId, kCountryCode, kPrice,
      kCurrencyCode, kGpcTitle);
  opt_guide_->AddOnDemandShoppingResponse(
      GURL(kProductUrl), OptimizationGuideDecision::kTrue, meta);
  GetCache().AddRef(GURL(kProductUrl));

  base::RunLoop run_loop_after_cache;
  std::array<ProductInfo, 2> info;
  shopping_service_->GetProductInfoForUrl(
      GURL(kProductUrl), base::BindOnce(
                             [](ProductInfo* result, const GURL& url,
                                const std::optional<const ProductInfo>& info) {
                               ASSERT_EQ(kProductUrl, url.spec());
                               *result = info.value();
                             },
                             &info[0]));

  shopping_service_->GetProductInfoForUrl(
      GURL(kProductUrl), base::BindOnce(
                             [](ProductInfo* result, const GURL& url,
                                const std::optional<const ProductInfo>& info) {
                               ASSERT_EQ(kProductUrl, url.spec());
                               *result = info.value();
                             },
                             &info[1])
                             .Then(run_loop_after_cache.QuitClosure()));
  run_loop_after_cache.Run();

  for (int i = 0; i < 2; ++i) {
    ASSERT_EQ(kTitle, info[i].title);
    ASSERT_EQ(kGpcTitle, info[i].product_cluster_title);
    ASSERT_EQ(kImageUrl, info[i].image_url);
    ASSERT_EQ(kOfferId, info[i].offer_id);
    ASSERT_EQ(kClusterId, info[i].product_cluster_id);
    ASSERT_EQ(kCountryCode, info[i].country_code);

    ASSERT_EQ(kCurrencyCode, info[i].currency_code);
    ASSERT_EQ(kPrice, info[i].amount_micros);
  }

  GetCache().RemoveRef(GURL(kProductUrl));
}

// Test that re-entrant HandleOptGuideProductInfoResponse() calls during an
// on-demand callback do not mutate the callback vector while it is being
// iterated and do not have newly-queued on-demand requests clobbered when the
// outer callback loop finishes.
TEST_F(ShoppingServiceTest, TestProductInfoResponse_OnDemandReentrantRequest) {
  test_features_.InitWithFeatures({commerce::kShoppingList}, {});
  opt_guide_->AddOnDemandShoppingResponse(GURL(kProductUrl),
                                          OptimizationGuideDecision::kFalse,
                                          OptimizationMetadata());
  GetCache().AddRef(GURL(kProductUrl));

  OptimizationMetadata meta = opt_guide_->BuildPriceTrackingResponse(
      kTitle, kImageUrl, kOfferId, kClusterId, kCountryCode, kPrice,
      kCurrencyCode, kGpcTitle);

  EXPECT_CALL(*GetMockOptGuideDecider(), CanApplyOptimizationOnDemand).Times(2);

  int first_cb_count = 0;
  int second_cb_count = 0;
  int reentrant_immediate_cb_count = 0;
  int reentrant_queued_cb_count = 0;

  base::RunLoop run_loop;
  shopping_service_->GetProductInfoForUrl(
      GURL(kProductUrl),
      base::BindLambdaForTesting([&](const GURL& url,
                                     const std::optional<const ProductInfo>&
                                         info) {
        EXPECT_EQ(kProductUrl, url.spec());
        EXPECT_FALSE(info.has_value());
        ++first_cb_count;

        // First, re-enter with run_product_info_on_demand == false: without
        // erasing the map entry upfront, this would append to the vector
        // being iterated and invalidate iterators.
        HandleOptGuideProductInfoResponse(
            GURL(kProductUrl), /*web=*/nullptr,
            base::BindLambdaForTesting(
                [&](const GURL& reentrant_url,
                    const std::optional<const ProductInfo>& reentrant_info) {
                  EXPECT_EQ(kProductUrl, reentrant_url.spec());
                  EXPECT_FALSE(reentrant_info.has_value());
                  ++reentrant_immediate_cb_count;
                }),
            /*attempt_on_demand=*/true, OptimizationGuideDecision::kUnknown,
            OptimizationMetadata());

        // Next, drop and re-add the cache entry so a second re-entrant call
        // initiates a brand-new on-demand fetch, verifying the outer loop
        // does not clobber the newly-queued callback.
        GetCache().RemoveRef(GURL(kProductUrl));
        GetCache().AddRef(GURL(kProductUrl));
        opt_guide_->AddOnDemandShoppingResponse(
            GURL(kProductUrl), OptimizationGuideDecision::kTrue, meta);

        HandleOptGuideProductInfoResponse(
            GURL(kProductUrl), /*web=*/nullptr,
            base::BindLambdaForTesting(
                [&](const GURL& reentrant_url,
                    const std::optional<const ProductInfo>& reentrant_info) {
                  ASSERT_EQ(kProductUrl, reentrant_url.spec());
                  ASSERT_TRUE(reentrant_info.has_value());
                  EXPECT_EQ(kTitle, reentrant_info->title);
                  ++reentrant_queued_cb_count;
                })
                .Then(run_loop.QuitClosure()),
            /*attempt_on_demand=*/true, OptimizationGuideDecision::kUnknown,
            OptimizationMetadata());
      }));

  shopping_service_->GetProductInfoForUrl(
      GURL(kProductUrl),
      base::BindLambdaForTesting(
          [&](const GURL& url, const std::optional<const ProductInfo>& info) {
            EXPECT_EQ(kProductUrl, url.spec());
            EXPECT_FALSE(info.has_value());
            ++second_cb_count;
          }));
  run_loop.Run();

  EXPECT_EQ(1, first_cb_count);
  EXPECT_EQ(1, second_cb_count);
  EXPECT_EQ(1, reentrant_immediate_cb_count);
  EXPECT_EQ(1, reentrant_queued_cb_count);

  GetCache().RemoveRef(GURL(kProductUrl));
}

// Test that destroying ShoppingService inside an on-demand callback stops
// remaining queued callbacks from running.
TEST_F(ShoppingServiceTest,
       TestProductInfoResponse_OnDemandReentrantDestruction) {
  test_features_.InitWithFeatures({commerce::kShoppingList}, {});
  OptimizationMetadata meta = opt_guide_->BuildPriceTrackingResponse(
      kTitle, kImageUrl, kOfferId, kClusterId, kCountryCode, kPrice,
      kCurrencyCode, kGpcTitle);
  opt_guide_->AddOnDemandShoppingResponse(
      GURL(kProductUrl), OptimizationGuideDecision::kTrue, meta);
  GetCache().AddRef(GURL(kProductUrl));

  int first_cb_count = 0;
  int second_cb_count = 0;

  base::RunLoop run_loop;
  shopping_service_->GetProductInfoForUrl(
      GURL(kProductUrl),
      base::BindLambdaForTesting(
          [&](const GURL& url, const std::optional<const ProductInfo>& info) {
            EXPECT_EQ(kProductUrl, url.spec());
            EXPECT_TRUE(info.has_value());
            ++first_cb_count;

            discount_infos_storage_ = nullptr;
            shopping_service_->Shutdown();
            shopping_service_.reset();
            run_loop.Quit();
          }));

  shopping_service_->GetProductInfoForUrl(
      GURL(kProductUrl),
      base::BindLambdaForTesting(
          [&](const GURL& url, const std::optional<const ProductInfo>& info) {
            ++second_cb_count;
          }));
  run_loop.Run();

  EXPECT_EQ(1, first_cb_count);
  EXPECT_EQ(0, second_cb_count);
}

// Test that the product info api fails gracefully (callback run with nullopt)
// if it is disabled.
TEST_F(ShoppingServiceTest, TestProductInfoResponse_ApiDisabled) {
  // Ensure a feature that uses product info is disabled.
  test_features_.InitWithFeatures(
      {}, {kShoppingList, ntp_features::kNtpChromeCartModule});

  base::RunLoop run_loop;
  shopping_service_->GetProductInfoForUrl(
      GURL(kProductUrl), base::BindOnce(
                             [](base::RunLoop* run_loop, const GURL& url,
                                const std::optional<const ProductInfo>& info) {
                               ASSERT_EQ(kProductUrl, url.spec());
                               ASSERT_FALSE(info.has_value());
                               run_loop->Quit();
                             },
                             &run_loop));
  run_loop.Run();
}

TEST_F(ShoppingServiceTest, TestProductInfoResponse_CurrencyMismatch) {
  // Ensure a feature that uses product info is enabled. This doesn't
  // necessarily need to be the shopping list.
  test_features_.InitWithFeatures({commerce::kShoppingList}, {});

  OptimizationMetadata meta = opt_guide_->BuildPriceTrackingResponse(
      kTitle, kImageUrl, kOfferId, kClusterId, kCountryCode, kPrice,
      kCurrencyCode);

  // Add a fake currency code to that doesn't match the original to ensure that
  // data is not used.
  opt_guide_->AddPriceUpdateToPriceTrackingResponse(&meta, "ZZ", kNewPrice,
                                                    kPrice);

  opt_guide_->SetResponse(GURL(kProductUrl), OptimizationType::PRICE_TRACKING,
                          OptimizationGuideDecision::kTrue, meta);

  base::RunLoop run_loop;
  shopping_service_->GetProductInfoForUrl(
      GURL(kProductUrl),
      base::BindOnce(
          [](base::RunLoop* run_loop, const GURL& url,
             const std::optional<const ProductInfo>& info) {
            ASSERT_EQ(kProductUrl, url.spec());
            ASSERT_TRUE(info.has_value());

            ASSERT_EQ(kTitle, info->title);
            ASSERT_EQ(kImageUrl, info->image_url);
            ASSERT_EQ(kOfferId, info->offer_id);
            ASSERT_EQ(kClusterId, info->product_cluster_id);
            ASSERT_EQ(kCountryCode, info->country_code);

            ASSERT_EQ(kCurrencyCode, info->currency_code);
            ASSERT_EQ(kPrice, info->amount_micros);
            ASSERT_FALSE(info->previous_amount_micros.has_value());

            run_loop->Quit();
          },
          &run_loop));
  run_loop.Run();
}

// Test that no object is provided for a negative optimization guide response.
TEST_F(ShoppingServiceTest, TestProductInfoResponse_OptGuideFalse) {
  test_features_.InitWithFeatures({kShoppingList, kCommerceAllowLocalImages},
                                  {});

  opt_guide_->SetResponse(GURL(kProductUrl), OptimizationType::PRICE_TRACKING,
                          OptimizationGuideDecision::kFalse,
                          OptimizationMetadata());

  base::RunLoop run_loop;
  shopping_service_->GetProductInfoForUrl(
      GURL(kProductUrl), base::BindOnce(
                             [](base::RunLoop* run_loop, const GURL& url,
                                const std::optional<const ProductInfo>& info) {
                               ASSERT_EQ(kProductUrl, url.spec());
                               ASSERT_FALSE(info.has_value());
                               run_loop->Quit();
                             },
                             &run_loop));
  run_loop.Run();
}

// Test that the product info cache only keeps track of live tabs.
TEST_F(ShoppingServiceTest, TestProductInfoCacheURLCount) {
  test_features_.InitWithFeatures({kShoppingList, kCommerceAllowLocalImages},
                                  {});

  std::string url = "http://example.com/foo";
  NiceMockWebWrapper web1(GURL(url), false);
  NiceMockWebWrapper web2(GURL(url), false);

  std::string url2 = "http://example.com/bar";
  NiceMockWebWrapper web3(GURL(url2), false);

  // Ensure navigating to then navigating away clears the cache item.
  ASSERT_EQ(0, GetProductInfoCacheOpenURLCount(GURL(url)));
  DidNavigatePrimaryMainFrame(&web1);
  ASSERT_EQ(1, GetProductInfoCacheOpenURLCount(GURL(url)));
  DidNavigateAway(&web1, GURL(url));
  ASSERT_EQ(0, GetProductInfoCacheOpenURLCount(GURL(url)));

  // Ensure navigating to a URL in multiple "tabs" retains the cached item until
  // both are navigated away.
  ASSERT_EQ(0, GetProductInfoCacheOpenURLCount(GURL(url)));
  DidNavigatePrimaryMainFrame(&web1);
  DidNavigatePrimaryMainFrame(&web2);
  ASSERT_EQ(2, GetProductInfoCacheOpenURLCount(GURL(url)));
  DidNavigateAway(&web1, GURL(url));
  ASSERT_EQ(1, GetProductInfoCacheOpenURLCount(GURL(url)));
  DidNavigateAway(&web2, GURL(url));
  ASSERT_EQ(0, GetProductInfoCacheOpenURLCount(GURL(url)));

  // Make sure more than one entry can be in the cache.
  ASSERT_EQ(0, GetProductInfoCacheOpenURLCount(GURL(url)));
  ASSERT_EQ(0, GetProductInfoCacheOpenURLCount(GURL(url2)));
  DidNavigatePrimaryMainFrame(&web1);
  DidNavigatePrimaryMainFrame(&web3);
  ASSERT_EQ(1, GetProductInfoCacheOpenURLCount(GURL(url)));
  ASSERT_EQ(1, GetProductInfoCacheOpenURLCount(GURL(url2)));

  // Simulate closing the browser to ensure the cache is emptied.
  WebWrapperDestroyed(&web1);
  WebWrapperDestroyed(&web2);
  WebWrapperDestroyed(&web3);

  ASSERT_EQ(0, GetProductInfoCacheOpenURLCount(GURL(url)));
  ASSERT_EQ(0, GetProductInfoCacheOpenURLCount(GURL(url2)));
}

// Ensure we keep track of live web wrappers.
TEST_F(ShoppingServiceTest, TestWebWrapperSet) {
  test_features_.InitWithFeatures({kShoppingList}, {});

  std::string url1 = "http://example.com/foo";
  std::u16string title1 = u"example1";
  NiceMockWebWrapper web1(GURL(url1), false, nullptr, title1);

  UrlInfo url_info1;
  url_info1.url = GURL(url1);
  url_info1.title = title1;

  std::string url2 = "http://example.com/bar";
  std::u16string title2 = u"example2";
  NiceMockWebWrapper web2(GURL(url2), false, nullptr, title2);

  UrlInfo url_info2;
  url_info2.url = GURL(url2);
  url_info2.title = title2;

  std::string url3 = "http://example.com/baz";
  std::u16string title3 = u"example3";
  NiceMockWebWrapper web3(GURL(url3), false, nullptr, title3);

  UrlInfo url_info3;
  url_info3.url = GURL(url3);
  url_info3.title = title3;

  ASSERT_TRUE(shopping_service_->GetUrlInfosForActiveWebWrappers().empty());

  WebWrapperCreated(&web1);
  WebWrapperCreated(&web2);
  WebWrapperCreated(&web3);

  std::vector<UrlInfo> open_urls =
      shopping_service_->GetUrlInfosForActiveWebWrappers();

  ASSERT_EQ(3u, open_urls.size());
  ASSERT_TRUE(std::ranges::contains(open_urls, url_info1));
  ASSERT_TRUE(std::ranges::contains(open_urls, url_info2));
  ASSERT_TRUE(std::ranges::contains(open_urls, url_info3));

  // Close one of the tabs
  WebWrapperDestroyed(&web1);

  open_urls = shopping_service_->GetUrlInfosForActiveWebWrappers();
  ASSERT_EQ(2u, open_urls.size());
  ASSERT_FALSE(std::ranges::contains(open_urls, url_info1));
  ASSERT_TRUE(std::ranges::contains(open_urls, url_info2));
  ASSERT_TRUE(std::ranges::contains(open_urls, url_info3));

  WebWrapperDestroyed(&web2);
  WebWrapperDestroyed(&web3);

  ASSERT_TRUE(shopping_service_->GetUrlInfosForActiveWebWrappers().empty());
}

// Ensure we correctly identify open tabs with products.
TEST_F(ShoppingServiceTest, TestWebWrapperSetWithProducts) {
  test_features_.InitWithFeatures({kShoppingList}, {});

  std::string url1 = "http://example.com/product";
  std::u16string title1 = u"Product";
  NiceMockWebWrapper web1(GURL(url1), false, nullptr, title1);

  UrlInfo url_info1;
  url_info1.url = GURL(url1);
  url_info1.title = title1;

  OptimizationMetadata meta = opt_guide_->BuildPriceTrackingResponse(
      kTitle, kImageUrl, kOfferId, kClusterId, kCountryCode, kPrice,
      kCurrencyCode);
  opt_guide_->SetResponse(GURL(url1), OptimizationType::PRICE_TRACKING,
                          OptimizationGuideDecision::kTrue, meta);
  opt_guide_->AddOnDemandShoppingResponse(
      GURL(url1), OptimizationGuideDecision::kTrue, meta);

  std::string url2 = "http://example.com/non_product";
  std::u16string title2 = u"Non-product";
  NiceMockWebWrapper web2(GURL(url2), false, nullptr, title2);

  UrlInfo url_info2;
  url_info2.url = GURL(url2);
  url_info2.title = title2;

  WebWrapperCreated(&web1);
  WebWrapperCreated(&web2);

  base::RunLoop run_loop;
  shopping_service_->GetUrlInfosForWebWrappersWithProducts(
      base::BindOnce([](const std::vector<UrlInfo> product_tabs) {
        ASSERT_EQ(1u, product_tabs.size());
        ASSERT_EQ("http://example.com/product", product_tabs[0].url.spec());
      }).Then(run_loop.QuitClosure()));
  run_loop.Run();

  WebWrapperDestroyed(&web1);
  WebWrapperDestroyed(&web2);

  base::RunLoop final_run_loop;
  shopping_service_->GetUrlInfosForWebWrappersWithProducts(
      base::BindOnce([](const std::vector<UrlInfo> product_tabs) {
        ASSERT_TRUE(product_tabs.empty());
      }).Then(final_run_loop.QuitClosure()));
  final_run_loop.Run();
}

// Make sure recent URLs doesn't contain duplicates.
TEST_F(ShoppingServiceTest, TestRecentUrls_NoDuplicates) {
  std::string url1 = "http://example.com/foo";
  NiceMockWebWrapper web1(GURL(url1), false);
  std::string url2 = "http://example.com/bar";
  NiceMockWebWrapper web2(GURL(url2), false);

  ASSERT_EQ(
      0u, shopping_service_->GetUrlInfosForRecentlyViewedWebWrappers().size());

  OnWebWrapperSwitched(&web1);

  std::vector<UrlInfo> urls =
      shopping_service_->GetUrlInfosForRecentlyViewedWebWrappers();
  ASSERT_EQ(1u, urls.size());
  ASSERT_EQ(urls[0].url, GURL(url1));

  OnWebWrapperSwitched(&web2);

  urls = shopping_service_->GetUrlInfosForRecentlyViewedWebWrappers();
  ASSERT_EQ(2u, urls.size());
  ASSERT_EQ(urls[0].url, GURL(url2));
  ASSERT_EQ(urls[1].url, GURL(url1));

  // Adding the first URL again should move that url to the head of the list.
  // There should still only be one instance.
  OnWebWrapperSwitched(&web1);

  urls = shopping_service_->GetUrlInfosForRecentlyViewedWebWrappers();
  ASSERT_EQ(2u, urls.size());
  ASSERT_EQ(urls[0].url, GURL(url1));
  ASSERT_EQ(urls[1].url, GURL(url2));
}

// Viewing the URL at the head of the list again refreshes its title in place
// and leaves the rest of the list untouched.
TEST_F(ShoppingServiceTest, TestRecentUrls_ViewingHeadAgainUpdatesTitle) {
  // UrlInfo needs real, non-throwing move operations. Without them, the
  // recently viewed list deep copies its entries every time it is reordered.
  static_assert(std::is_nothrow_move_constructible_v<UrlInfo>);
  static_assert(std::is_nothrow_move_assignable_v<UrlInfo>);

  const std::string url1 = "http://example.com/foo";
  NiceMockWebWrapper web1(GURL(url1), false, nullptr, u"Old title");
  NiceMockWebWrapper web1_renamed(GURL(url1), false, nullptr, u"New title");
  const std::string url2 = "http://example.com/bar";
  NiceMockWebWrapper web2(GURL(url2), false, nullptr, u"Bar");

  OnWebWrapperSwitched(&web2);
  OnWebWrapperSwitched(&web1);
  OnWebWrapperSwitched(&web1_renamed);

  std::vector<UrlInfo> urls =
      shopping_service_->GetUrlInfosForRecentlyViewedWebWrappers();
  ASSERT_EQ(2u, urls.size());
  EXPECT_EQ(GURL(url1), urls[0].url);
  EXPECT_EQ(u"New title", urls[0].title);
  EXPECT_EQ(GURL(url2), urls[1].url);
  EXPECT_EQ(u"Bar", urls[1].title);

  // Moving an entry that is not at the head to the front still works.
  OnWebWrapperSwitched(&web2);
  urls = shopping_service_->GetUrlInfosForRecentlyViewedWebWrappers();
  ASSERT_EQ(2u, urls.size());
  EXPECT_EQ(GURL(url2), urls[0].url);
  EXPECT_EQ(GURL(url1), urls[1].url);
  EXPECT_EQ(u"New title", urls[1].title);
}

// Make sure recent URLs doesn't go over the max size.
TEST_F(ShoppingServiceTest, TestRecentUrls_MaxCount) {
  for (int i = 0; i < 20; i++) {
    NiceMockWebWrapper wrapper = NiceMockWebWrapper(
        GURL("http://example.com/" + base::NumberToString(i)), false);
    OnWebWrapperSwitched(&wrapper);
  }

  std::string url1 = "http://example.com/foo";
  NiceMockWebWrapper web1(GURL(url1), false);
  std::string url2 = "http://example.com/bar";
  NiceMockWebWrapper web2(GURL(url2), false);

  ASSERT_EQ(
      10u, shopping_service_->GetUrlInfosForRecentlyViewedWebWrappers().size());
}

TEST_F(ShoppingServiceTest, TestRecentUrls_ClearedOnHistoryDeletion) {
  std::string url1 = "http://example.com/foo";
  MockWebWrapper web1(GURL(url1), false);
  std::string url2 = "http://example.com/bar";
  MockWebWrapper web2(GURL(url2), false);

  ASSERT_EQ(
      0u, shopping_service_->GetUrlInfosForRecentlyViewedWebWrappers().size());

  OnWebWrapperSwitched(&web1);
  OnWebWrapperSwitched(&web2);

  std::vector<UrlInfo> urls =
      shopping_service_->GetUrlInfosForRecentlyViewedWebWrappers();
  ASSERT_EQ(2u, urls.size());
  ASSERT_EQ(urls[0].url, GURL(url2));
  ASSERT_EQ(urls[1].url, GURL(url1));

  // Fake an event from the history service for deleting all history entries.
  history::DeletionInfo deletion_info(history::DeletionTimeRange::AllTime(),
                                      false, {}, {}, {});
  shopping_service_->OnHistoryDeletions(nullptr, deletion_info);

  // After history deletion the recently viewed tab list should be empty.
  ASSERT_EQ(
      0u, shopping_service_->GetUrlInfosForRecentlyViewedWebWrappers().size());
}

TEST_F(ShoppingServiceTest, TestRecentUrls_SingleHistoryItemDeletion) {
  std::string url1 = "http://example.com/foo";
  MockWebWrapper web1(GURL(url1), false);
  std::string url2 = "http://example.com/bar";
  MockWebWrapper web2(GURL(url2), false);

  ASSERT_EQ(
      0u, shopping_service_->GetUrlInfosForRecentlyViewedWebWrappers().size());

  OnWebWrapperSwitched(&web1);
  OnWebWrapperSwitched(&web2);

  std::vector<UrlInfo> urls =
      shopping_service_->GetUrlInfosForRecentlyViewedWebWrappers();
  ASSERT_EQ(2u, urls.size());
  ASSERT_EQ(urls[0].url, GURL(url2));
  ASSERT_EQ(urls[1].url, GURL(url1));

  // Fake an event from the history service for deleting a single entry.
  history::DeletionInfo deletion_info(history::DeletionTimeRange::Invalid(),
                                      false, {history::URLRow(GURL(url1))}, {},
                                      {});
  shopping_service_->OnHistoryDeletions(nullptr, deletion_info);

  // After history deletion the recently viewed tab list should be empty.
  // Deletion of any item should result in clearing all.
  ASSERT_EQ(
      0u, shopping_service_->GetUrlInfosForRecentlyViewedWebWrappers().size());
}

TEST_F(ShoppingServiceTest, TestRecentUrls_CacheEntriesRetained) {
  const size_t max_recents = 10;
  std::vector<std::unique_ptr<NiceMockWebWrapper>> web_wrappers;
  for (size_t i = 0; i < max_recents; i++) {
    web_wrappers.push_back(std::make_unique<NiceMockWebWrapper>(
        GURL("http://example.com/" + base::NumberToString(i)), false));
    OnWebWrapperSwitched(web_wrappers[i].get());
  }

  for (const auto& web_wrapper : web_wrappers) {
    ASSERT_TRUE(GetCache().IsUrlReferenced(web_wrapper->GetLastCommittedURL()));
  }

  // Add more URLs to push the originals out.
  for (size_t i = max_recents; i < max_recents * 2; i++) {
    web_wrappers.push_back(std::make_unique<NiceMockWebWrapper>(
        GURL("http://example.com/" + base::NumberToString(i)), false));
    OnWebWrapperSwitched(web_wrappers[i].get());
  }

  // The first set of web wrapper URLs should no longer be in the cache, but
  // the second set should.
  for (size_t i = 0; i < web_wrappers.size(); i++) {
    if (i < max_recents) {
      ASSERT_FALSE(
          GetCache().IsUrlReferenced(web_wrappers[i]->GetLastCommittedURL()));
    } else {
      ASSERT_TRUE(
          GetCache().IsUrlReferenced(web_wrappers[i]->GetLastCommittedURL()));
    }
  }
}

// Test that product info is inserted into the cache without a client
// necessarily querying for it.
TEST_F(ShoppingServiceTest, TestProductInfoCacheFullLifecycle) {
  test_features_.InitWithFeatures({kShoppingList, kCommerceAllowLocalImages},
                                  {});

  NiceMockWebWrapper web(GURL(kProductUrl), false);

  OptimizationMetadata meta = opt_guide_->BuildPriceTrackingResponse(
      kTitle, kImageUrl, kOfferId, kClusterId, kCountryCode);

  opt_guide_->SetResponse(GURL(kProductUrl), OptimizationType::PRICE_TRACKING,
                          OptimizationGuideDecision::kTrue, meta);

  DidNavigatePrimaryMainFrame(&web);

  // By this point there should be something in the cache.
  ASSERT_EQ(1, GetProductInfoCacheOpenURLCount(GURL(kProductUrl)));

  // We should be able to access the cached data.
  std::optional<ProductInfo> cached_info =
      shopping_service_->GetAvailableProductInfoForUrl(GURL(kProductUrl));
  ASSERT_EQ(kTitle, cached_info->title);
  ASSERT_EQ(kImageUrl, cached_info->image_url);
  ASSERT_EQ(kOfferId, cached_info->offer_id);
  ASSERT_EQ(kClusterId, cached_info->product_cluster_id);
  ASSERT_EQ(kCountryCode, cached_info->country_code);

  // The main API should still work.
  base::RunLoop run_loop;
  shopping_service_->GetProductInfoForUrl(
      GURL(kProductUrl), base::BindOnce(
                             [](base::RunLoop* run_loop, const GURL& url,
                                const std::optional<const ProductInfo>& info) {
                               ASSERT_EQ(kProductUrl, url.spec());
                               ASSERT_TRUE(info.has_value());

                               ASSERT_EQ(kTitle, info->title);
                               ASSERT_EQ(kImageUrl, info->image_url);
                               ASSERT_EQ(kOfferId, info->offer_id);
                               ASSERT_EQ(kClusterId, info->product_cluster_id);
                               ASSERT_EQ(kCountryCode, info->country_code);
                               run_loop->Quit();
                             },
                             &run_loop));
  run_loop.Run();

  // Close the "tab" and make sure the cache is empty.
  WebWrapperDestroyed(&web);
  ASSERT_EQ(0, GetProductInfoCacheOpenURLCount(GURL(kProductUrl)));
}

// Test the full lifecycle of product info assuming the page loads after
// optimization guide has provided a response.
TEST_F(ShoppingServiceTest,
       TestProductInfoCacheFullLifecycleWithFallback_PageNotLoaded) {
  test_features_.InitWithFeatures({kShoppingList, kCommerceAllowLocalImages},
                                  {});

  auto result = base::DictValue();
  result.Set("image", std::string(kImageUrl));
  base::Value js_result(std::move(result));
  NiceMockWebWrapper web(GURL(kProductUrl), false, &js_result);

  // Assume the page hasn't finished loading.
  web.SetIsFirstLoadForNavigationFinished(false);

  // Intentionally exclude the image URL to ensure the javascript fallback
  // works.
  OptimizationMetadata meta = opt_guide_->BuildPriceTrackingResponse(
      kTitle, "", kOfferId, kClusterId, kCountryCode);

  opt_guide_->SetResponse(GURL(kProductUrl), OptimizationType::PRICE_TRACKING,
                          OptimizationGuideDecision::kTrue, meta);

  DidNavigatePrimaryMainFrame(&web);

  // By this point there should be something in the cache.
  ASSERT_EQ(1, GetProductInfoCacheOpenURLCount(GURL(kProductUrl)));

  // We should be able to access the cached data.
  std::optional<ProductInfo> cached_info =
      shopping_service_->GetAvailableProductInfoForUrl(GURL(kProductUrl));
  ASSERT_EQ(kTitle, cached_info->title);
  ASSERT_EQ("", cached_info->image_url);
  ASSERT_EQ(kOfferId, cached_info->offer_id);
  ASSERT_EQ(kClusterId, cached_info->product_cluster_id);
  ASSERT_EQ(kCountryCode, cached_info->country_code);

  // The main API should still work.
  base::RunLoop run_loop;
  shopping_service_->GetProductInfoForUrl(
      GURL(kProductUrl), base::BindOnce(
                             [](base::RunLoop* run_loop, const GURL& url,
                                const std::optional<const ProductInfo>& info) {
                               ASSERT_EQ(kProductUrl, url.spec());
                               ASSERT_TRUE(info.has_value());

                               ASSERT_EQ(kTitle, info->title);
                               ASSERT_EQ("", info->image_url);
                               ASSERT_EQ(kOfferId, info->offer_id);
                               ASSERT_EQ(kClusterId, info->product_cluster_id);
                               ASSERT_EQ(kCountryCode, info->country_code);
                               run_loop->Quit();
                             },
                             &run_loop));
  run_loop.Run();

  // The page will have finished its initial load prior to DidFinishLoad.
  web.SetIsFirstLoadForNavigationFinished(true);
  DidFinishLoad(&web);
  // The local extraction should only be able to run now after all loading has
  // completed (for at least the timeout duration).
  SimulateProductInfoLocalExtractionTaskFinished();

  // At this point we should have the image in the cache.
  cached_info =
      shopping_service_->GetAvailableProductInfoForUrl(GURL(kProductUrl));
  ASSERT_EQ(kImageUrl, cached_info->image_url.spec());

  // Close the "tab" and make sure the cache is empty.
  WebWrapperDestroyed(&web);
  ASSERT_EQ(0, GetProductInfoCacheOpenURLCount(GURL(kProductUrl)));
}

// Test the full lifecycle of product info assuming the page has loaded prior
// to optimization guide providing a response. This will happen for single-page
// webapps.
TEST_F(ShoppingServiceTest,
       TestProductInfoCacheFullLifecycleWithFallback_PageLoaded) {
  test_features_.InitWithFeatures({kCommerceAllowLocalImages}, {});

  auto result = base::DictValue();
  result.Set("image", std::string(kImageUrl));
  base::Value js_result(std::move(result));
  NiceMockWebWrapper web(GURL(kProductUrl), false, &js_result);

  // Assume the page has already loaded for the navigation. This is usually the
  // case for single-page webapps.
  web.SetIsFirstLoadForNavigationFinished(true);

  // Intentionally exclude the image URL to ensure the javascript fallback
  // works.
  OptimizationMetadata meta = opt_guide_->BuildPriceTrackingResponse(
      kTitle, "", kOfferId, kClusterId, kCountryCode);

  opt_guide_->SetResponse(GURL(kProductUrl), OptimizationType::PRICE_TRACKING,
                          OptimizationGuideDecision::kTrue, meta);

  DidNavigatePrimaryMainFrame(&web);
  // If the page was already loaded, assume the js has time to run now.
  SimulateProductInfoLocalExtractionTaskFinished();

  // By this point there should be something in the cache.
  ASSERT_EQ(1, GetProductInfoCacheOpenURLCount(GURL(kProductUrl)));

  // We should be able to access the cached data.
  std::optional<ProductInfo> cached_info =
      shopping_service_->GetAvailableProductInfoForUrl(GURL(kProductUrl));
  ASSERT_EQ(kTitle, cached_info->title);
  // Since the fallback will run immediately, we should have a populated image
  // URL.
  ASSERT_EQ(kImageUrl, cached_info->image_url);
  ASSERT_EQ(kOfferId, cached_info->offer_id);
  ASSERT_EQ(kClusterId, cached_info->product_cluster_id);
  ASSERT_EQ(kCountryCode, cached_info->country_code);

  // The main API should still work.
  base::RunLoop run_loop;
  shopping_service_->GetProductInfoForUrl(
      GURL(kProductUrl), base::BindOnce(
                             [](base::RunLoop* run_loop, const GURL& url,
                                const std::optional<const ProductInfo>& info) {
                               ASSERT_EQ(kProductUrl, url.spec());
                               ASSERT_TRUE(info.has_value());

                               ASSERT_EQ(kTitle, info->title);
                               ASSERT_EQ(kImageUrl, info->image_url);
                               ASSERT_EQ(kOfferId, info->offer_id);
                               ASSERT_EQ(kClusterId, info->product_cluster_id);
                               ASSERT_EQ(kCountryCode, info->country_code);
                               run_loop->Quit();
                             },
                             &run_loop));
  run_loop.Run();

  // Close the "tab" and make sure the cache is empty.
  WebWrapperDestroyed(&web);
  ASSERT_EQ(0, GetProductInfoCacheOpenURLCount(GURL(kProductUrl)));
}

// The on-demand api should not be triggered in the case where we have an
// explicit negative signal from the page.
TEST_F(ShoppingServiceTest, TestProductInfoWithFallback_NoOnDemandCalls) {
  NiceMockWebWrapper web(GURL(kProductUrl), false);

  // Assume the page has already loaded for the navigation. This is usually the
  // case for single-page webapps.
  web.SetIsFirstLoadForNavigationFinished(true);

  opt_guide_->SetResponse(GURL(kProductUrl), OptimizationType::PRICE_TRACKING,
                          OptimizationGuideDecision::kFalse,
                          OptimizationMetadata());

  // The on-demand api should only ever be called once in this test.
  EXPECT_CALL(*GetMockOptGuideDecider(), CanApplyOptimizationOnDemand).Times(0);

  DidNavigatePrimaryMainFrame(&web);
  // If the page was already loaded, assume the js has time to run now.
  SimulateProductInfoLocalExtractionTaskFinished();

  // By this point there should be something in the cache.
  ASSERT_EQ(1, GetProductInfoCacheOpenURLCount(GURL(kProductUrl)));

  // We should be able to access the cached data.
  CommerceInfoCache::CacheEntry* entry =
      GetCache().GetEntryForUrl(GURL(kProductUrl));
  ASSERT_FALSE(entry == nullptr);
  ASSERT_FALSE(entry->run_product_info_on_demand);

  // Querying for the info multiple times should not trigger the on-demand api.
  base::RunLoop run_loop;
  shopping_service_->GetProductInfoForUrl(
      GURL(kProductUrl), base::BindOnce(
                             [](base::RunLoop* run_loop, const GURL& url,
                                const std::optional<const ProductInfo>& info) {
                               ASSERT_EQ(kProductUrl, url.spec());
                               ASSERT_FALSE(info.has_value());
                               run_loop->Quit();
                             },
                             &run_loop));
  run_loop.Run();

  // Close the "tab" and make sure the cache is empty.
  WebWrapperDestroyed(&web);
  ASSERT_EQ(0, GetProductInfoCacheOpenURLCount(GURL(kProductUrl)));
}

// If there's a reference to the url in the cache and opt guide doesn't know
// about the url, we should be allowed to call the on-demand api.
TEST_F(ShoppingServiceTest,
       TestProductInfoWithFallback_CallsOnDemandOnce_RefInCache) {
  // The on-demand api should not be called if there isn't a page open and
  // there isn't a reference in the cache.
  EXPECT_CALL(*GetMockOptGuideDecider(), CanApplyOptimizationOnDemand).Times(0);

  opt_guide_->SetResponse(GURL(kProductUrl), OptimizationType::PRICE_TRACKING,
                          OptimizationGuideDecision::kUnknown,
                          OptimizationMetadata());

  base::RunLoop run_loop;
  shopping_service_->GetProductInfoForUrl(
      GURL(kProductUrl), base::BindOnce(
                             [](base::RunLoop* run_loop, const GURL& url,
                                const std::optional<const ProductInfo>& info) {
                               ASSERT_EQ(kProductUrl, url.spec());
                               ASSERT_FALSE(info.has_value());
                               run_loop->Quit();
                             },
                             &run_loop));
  run_loop.Run();

  // We shouldn't have a cache entry.
  ASSERT_TRUE(GetCache().GetEntryForUrl(GURL(kProductUrl)) == nullptr);

  // Add a ref to the url - this could be a page loading or another feature.
  GetCache().AddRef(GURL(kProductUrl));

  CommerceInfoCache::CacheEntry* entry =
      GetCache().GetEntryForUrl(GURL(kProductUrl));
  ASSERT_FALSE(entry == nullptr);
  ASSERT_TRUE(entry->run_product_info_on_demand);

  // We should now be allowed to call the on-demand api when product info is
  // requested.
  EXPECT_CALL(*GetMockOptGuideDecider(), CanApplyOptimizationOnDemand).Times(1);

  OptimizationMetadata meta = opt_guide_->BuildPriceTrackingResponse(
      kTitle, "", kOfferId, kClusterId, kCountryCode);
  opt_guide_->AddOnDemandShoppingResponse(
      GURL(kProductUrl), OptimizationGuideDecision::kTrue, meta);

  // By this point there should be something in the cache.
  ASSERT_EQ(1, GetProductInfoCacheOpenURLCount(GURL(kProductUrl)));

  // Querying for the info multiple times should not trigger the on-demand api.
  base::RunLoop run_loop2;
  shopping_service_->GetProductInfoForUrl(
      GURL(kProductUrl), base::BindOnce(
                             [](base::RunLoop* run_loop, const GURL& url,
                                const std::optional<const ProductInfo>& info) {
                               ASSERT_EQ(kProductUrl, url.spec());
                               ASSERT_TRUE(info.has_value());
                               run_loop->Quit();
                             },
                             &run_loop2));
  run_loop2.Run();
}

// Test that merchant info is processed correctly.
TEST_F(ShoppingServiceTest, TestMerchantInfoResponse) {
  // Ensure a feature that uses merchant info is enabled.
  test_features_.InitAndEnableFeature(kCommerceMerchantViewer);

  OptimizationMetadata meta = opt_guide_->BuildMerchantTrustResponse(
      kStarRating, kCountRating, kDetailsPageUrl, kHasReturnPolicy,
      kContainsSensitiveContent);

  opt_guide_->SetResponse(GURL(kMerchantUrl),
                          OptimizationType::MERCHANT_TRUST_SIGNALS_V2,
                          OptimizationGuideDecision::kTrue, meta);

  base::RunLoop run_loop;
  shopping_service_->GetMerchantInfoForUrl(
      GURL(kMerchantUrl),
      base::BindOnce(
          [](base::RunLoop* run_loop, const GURL& url,
             std::optional<MerchantInfo> info) {
            ASSERT_EQ(kMerchantUrl, url.spec());
            ASSERT_TRUE(info.has_value());

            ASSERT_EQ(kStarRating, info->star_rating);
            ASSERT_EQ(kCountRating, info->count_rating);
            ASSERT_EQ(kDetailsPageUrl, info->details_page_url.spec());
            ASSERT_EQ(kHasReturnPolicy, info->has_return_policy);
            ASSERT_EQ(kContainsSensitiveContent,
                      info->contains_sensitive_content);
            run_loop->Quit();
          },
          &run_loop));
  run_loop.Run();
}

// Test that the merchant info fails gracefully when the api is disabled.
TEST_F(ShoppingServiceTest, TestMerchantInfoResponse_ApiDisabled) {
  // Ensure a feature that uses merchant info is disabled.
  test_features_.InitAndDisableFeature(kCommerceMerchantViewer);

  base::RunLoop run_loop;
  shopping_service_->GetMerchantInfoForUrl(
      GURL(kMerchantUrl), base::BindOnce(
                              [](base::RunLoop* run_loop, const GURL& url,
                                 std::optional<MerchantInfo> info) {
                                ASSERT_EQ(kMerchantUrl, url.spec());
                                ASSERT_FALSE(info.has_value());
                                run_loop->Quit();
                              },
                              &run_loop));
  run_loop.Run();
}

TEST_F(ShoppingServiceTest, TestGetUpdatedProductInfoForBookmarks) {
  const bookmarks::BookmarkNode* product1 = AddProductBookmark(
      bookmark_model_.get(), u"title", GURL(kProductUrl), kClusterId, false);

  OptimizationMetadata updated_meta = opt_guide_->BuildPriceTrackingResponse(
      kTitle, "", kOfferId, kClusterId, kCountryCode);
  opt_guide_->AddOnDemandShoppingResponse(
      GURL(kProductUrl), OptimizationGuideDecision::kTrue, updated_meta);

  std::vector<int64_t> bookmark_ids;
  bookmark_ids.push_back(product1->id());
  int expected_calls = bookmark_ids.size();

  base::RunLoop run_loop;

  auto callback = base::BindRepeating(
      [](bookmarks::BookmarkModel* model, int* call_count,
         base::RunLoop* run_loop, const int64_t id, const GURL& url,
         std::optional<ProductInfo> info) {
        const bookmarks::BookmarkNode* node = model->GetNodeById(id);
        EXPECT_EQ(url.spec(), node->url().spec());

        (*call_count)--;
        if (*call_count <= 0) {
          run_loop->Quit();
        }
      },
      bookmark_model_.get(), &expected_calls, &run_loop);

  shopping_service_->GetUpdatedProductInfoForBookmarks(bookmark_ids, callback);
  run_loop.Run();

  EXPECT_EQ(0, expected_calls);
}

TEST_F(ShoppingServiceTest, TestDataMergeWithLeadImage) {
  ProductInfo info;
  info.image_url = GURL(kImageUrl);

  base::DictValue data_map;
  data_map.Set("image", "https://example.com/fallback_image.png");

  MergeProductInfoData(&info, data_map);

  EXPECT_EQ(kImageUrl, info.image_url);
}

TEST_F(ShoppingServiceTest, TestDataMergeWithNoLeadImage) {
  test_features_.InitWithFeatures({kCommerceAllowLocalImages}, {});
  ProductInfo info;

  base::DictValue data_map;
  data_map.Set("image", kImageUrl);

  MergeProductInfoData(&info, data_map);

  EXPECT_EQ(kImageUrl, info.image_url.spec());
}

TEST_F(ShoppingServiceTest, TestDataMergeWithTitle) {
  ProductInfo info;
  info.title = kTitle;

  base::DictValue data_map;
  data_map.Set("title", "Some other fallback title");

  MergeProductInfoData(&info, data_map);

  EXPECT_EQ(kTitle, info.title);
}

TEST_F(ShoppingServiceTest, TestDataMergeWithNoTitle) {
  ProductInfo info;

  base::DictValue data_map;
  data_map.Set("title", kTitle);

  MergeProductInfoData(&info, data_map);

  EXPECT_EQ(kTitle, info.title);
}

// Tests that non-string `title`, `image`, and `price:currency` values are
// ignored without crashing or recording fallback metrics.
TEST_F(ShoppingServiceTest, TestDataMergeIgnoresNonStringValues) {
  test_features_.InitWithFeatures({kCommerceAllowLocalImages}, {});
  base::HistogramTester histogram_tester;
  ProductInfo info;
  base::DictValue data_map;
  data_map.Set(kOgTitle, 123);
  data_map.Set(kOgImage, true);
  data_map.Set(kOgPriceCurrency, 123);
  data_map.Set(kOgPriceAmount, "19.99");

  MergeProductInfoData(&info, data_map);

  EXPECT_TRUE(info.title.empty());
  EXPECT_TRUE(info.image_url.is_empty());
  EXPECT_EQ(0, info.amount_micros);
  EXPECT_TRUE(info.currency_code.empty());
  histogram_tester.ExpectUniqueSample(
      kImageAvailabilityHistogramName,
      ProductImageAvailability::kNeitherAvailable, 1);
  histogram_tester.ExpectTotalCount(
      "Commerce.ShoppingService.ProductInfo.FallbackDataContent", 0);
  histogram_tester.ExpectUniqueSample(
      "Commerce.ShoppingService.ProductInfo.FallbackDataUsed", false, 1);
}

// Tests that empty `title`, `image`, and `price:currency` string values are
// ignored without recording fallback histograms or image availability.
TEST_F(ShoppingServiceTest, TestDataMergeIgnoresEmptyStringValues) {
  test_features_.InitWithFeatures({kCommerceAllowLocalImages}, {});
  base::HistogramTester histogram_tester;
  ProductInfo info;
  base::DictValue data_map;
  data_map.Set(kOgTitle, "");
  data_map.Set(kOgImage, "");
  data_map.Set(kOgPriceCurrency, "");
  data_map.Set(kOgPriceAmount, "19.99");

  MergeProductInfoData(&info, data_map);

  EXPECT_TRUE(info.title.empty());
  EXPECT_TRUE(info.image_url.is_empty());
  EXPECT_EQ(0, info.amount_micros);
  EXPECT_TRUE(info.currency_code.empty());
  histogram_tester.ExpectUniqueSample(
      kImageAvailabilityHistogramName,
      ProductImageAvailability::kNeitherAvailable, 1);
  histogram_tester.ExpectTotalCount(
      "Commerce.ShoppingService.ProductInfo.FallbackDataContent", 0);
  histogram_tester.ExpectUniqueSample(
      "Commerce.ShoppingService.ProductInfo.FallbackDataUsed", false, 1);
}

// Tests that a valid positive `price:amount` and `price:currency` are converted
// to micro-units and merged when `info` has no price.
TEST_F(ShoppingServiceTest, TestDataMergeConvertsValidPriceToMicros) {
  base::HistogramTester histogram_tester;
  ProductInfo info;
  base::DictValue data_map;
  data_map.Set(kOgPriceCurrency, "USD");
  data_map.Set(kOgPriceAmount, "19.99");

  MergeProductInfoData(&info, data_map);

  EXPECT_EQ(19990000, info.amount_micros);
  EXPECT_EQ("USD", info.currency_code);
  histogram_tester.ExpectUniqueSample(
      "Commerce.ShoppingService.ProductInfo.FallbackDataContent",
      ProductInfoFallback::kPrice, 1);
  histogram_tester.ExpectUniqueSample(
      "Commerce.ShoppingService.ProductInfo.FallbackDataUsed", true, 1);
}

// Tests that `price:currency` without `price:amount` is ignored without
// crashing.
TEST_F(ShoppingServiceTest, TestDataMergeIgnoresCurrencyWithoutAmount) {
  ProductInfo info;
  base::DictValue data_map;
  data_map.Set(kOgPriceCurrency, "USD");

  MergeProductInfoData(&info, data_map);

  EXPECT_EQ(0, info.amount_micros);
  EXPECT_TRUE(info.currency_code.empty());
}

// Tests that malformed, non-positive, sub-micro, and out-of-range
// `price:amount` strings are ignored.
TEST_F(ShoppingServiceTest, TestDataMergeIgnoresInvalidPriceAmounts) {
  constexpr std::array<const char*, 10> kInvalidAmounts = {
      "",      "abc",   "0",        "-5.00",
      "1e-10", "NaN",   "Infinity", "9223372036854.776",
      "1e20",  "1e308",
  };

  for (const char* amount_str : kInvalidAmounts) {
    SCOPED_TRACE(amount_str);
    base::HistogramTester histogram_tester;
    ProductInfo info;
    base::DictValue data_map;
    data_map.Set(kOgPriceCurrency, "USD");
    data_map.Set(kOgPriceAmount, amount_str);

    MergeProductInfoData(&info, data_map);

    EXPECT_EQ(0, info.amount_micros);
    EXPECT_TRUE(info.currency_code.empty());
    histogram_tester.ExpectTotalCount(
        "Commerce.ShoppingService.ProductInfo.FallbackDataContent", 0);
    histogram_tester.ExpectUniqueSample(
        "Commerce.ShoppingService.ProductInfo.FallbackDataUsed", false, 1);
  }
}

TEST_F(ShoppingServiceTest, TestShoppingListEligible_Policy) {
  test_features_.InitWithFeatures({kShoppingList}, {});

  TestingPrefServiceSimple prefs;
  RegisterProfilePrefs(prefs.registry());
  SetShoppingListEnterprisePolicyPref(&prefs, true);

  MockAccountChecker checker;
  checker.SetCountry(kEligibleCountry);
  checker.SetLocale(kEligibleLocale);
  checker.SetPrefs(&prefs);

  ASSERT_TRUE(IsShoppingListEligible(&checker));

  SetShoppingListEnterprisePolicyPref(&prefs, false);
  ASSERT_FALSE(IsShoppingListEligible(&checker));
}

TEST_F(ShoppingServiceTest, TestShoppingListEligible_FeatureFlagOff) {
  test_features_.InitWithFeatures({}, {kShoppingList});

  TestingPrefServiceSimple prefs;
  RegisterProfilePrefs(prefs.registry());
  SetShoppingListEnterprisePolicyPref(&prefs, true);

  MockAccountChecker checker;
  checker.SetCountry(kEligibleCountry);
  checker.SetLocale(kEligibleLocale);
  checker.SetPrefs(&prefs);

  ASSERT_FALSE(IsShoppingListEligible(&checker));
}

TEST_F(ShoppingServiceTest, TestShoppingListEligible_MSBB) {
  test_features_.InitWithFeatures({kShoppingList}, {});

  TestingPrefServiceSimple prefs;
  RegisterProfilePrefs(prefs.registry());
  SetShoppingListEnterprisePolicyPref(&prefs, true);

  MockAccountChecker checker;
  checker.SetCountry(kEligibleCountry);
  checker.SetLocale(kEligibleLocale);
  checker.SetPrefs(&prefs);

  ASSERT_TRUE(IsShoppingListEligible(&checker));

  checker.SetAnonymizedUrlDataCollectionEnabled(false);

  ASSERT_FALSE(IsShoppingListEligible(&checker));
}

TEST_F(ShoppingServiceTest, TestShoppingListEligible_SignIn) {
  test_features_.InitWithFeatures({kShoppingList}, {});

  TestingPrefServiceSimple prefs;
  RegisterProfilePrefs(prefs.registry());
  SetShoppingListEnterprisePolicyPref(&prefs, true);

  MockAccountChecker checker;
  checker.SetCountry(kEligibleCountry);
  checker.SetLocale(kEligibleLocale);
  checker.SetPrefs(&prefs);

  ASSERT_TRUE(IsShoppingListEligible(&checker));

  checker.SetSignedIn(false);

  ASSERT_FALSE(IsShoppingListEligible(&checker));
}

TEST_F(ShoppingServiceTest, TestShoppingListEligible_ChildAccount) {
  test_features_.InitWithFeatures({kShoppingList}, {});

  TestingPrefServiceSimple prefs;
  RegisterProfilePrefs(prefs.registry());
  SetShoppingListEnterprisePolicyPref(&prefs, true);

  MockAccountChecker checker;
  checker.SetCountry(kEligibleCountry);
  checker.SetLocale(kEligibleLocale);
  checker.SetPrefs(&prefs);

  ASSERT_TRUE(IsShoppingListEligible(&checker));

  checker.SetIsSubjectToParentalControls(true);

  ASSERT_FALSE(IsShoppingListEligible(&checker));
}

TEST_F(ShoppingServiceTest, TestShoppingListEligible_SyncState) {
  test_features_.InitWithFeatures({kShoppingList}, {});

  TestingPrefServiceSimple prefs;
  RegisterProfilePrefs(prefs.registry());
  SetShoppingListEnterprisePolicyPref(&prefs, true);

  MockAccountChecker checker;
  checker.SetCountry(kEligibleCountry);
  checker.SetLocale(kEligibleLocale);
  checker.SetPrefs(&prefs);

  ASSERT_TRUE(IsShoppingListEligible(&checker));

  checker.SetAllSyncTypesEnabled(false);

  ASSERT_FALSE(IsShoppingListEligible(&checker));
}

TEST_F(ShoppingServiceTest, TestShoppingListEligible_CountryAndLocale) {
  test_features_.InitWithFeatures({kShoppingList}, {});

  TestingPrefServiceSimple prefs;
  RegisterProfilePrefs(prefs.registry());
  SetShoppingListEnterprisePolicyPref(&prefs, true);

  MockAccountChecker checker;
  checker.SetCountry(kEligibleCountry);
  checker.SetLocale(kEligibleLocale);
  checker.SetPrefs(&prefs);

  ASSERT_TRUE(IsShoppingListEligible(&checker));

  checker.SetCountry("ZZ");
  checker.SetLocale(kIneligibleLocale);

  // This should continue to work since we can assume, for the sake of the test,
  // that the experiment config includes the ZZ country and zz-zz locale.
  ASSERT_TRUE(IsShoppingListEligible(&checker));
}

TEST_F(ShoppingServiceTest,
       TestShoppingListEligible_CountryAndLocale_BothFlags) {
  test_features_.InitWithFeatures({kShoppingList}, {});

  TestingPrefServiceSimple prefs;
  RegisterProfilePrefs(prefs.registry());
  SetShoppingListEnterprisePolicyPref(&prefs, true);

  MockAccountChecker checker;
  checker.SetCountry(kEligibleCountry);
  checker.SetLocale(kEligibleLocale);
  checker.SetPrefs(&prefs);

  ASSERT_TRUE(IsShoppingListEligible(&checker));

  checker.SetCountry("ZZ");
  checker.SetLocale(kIneligibleLocale);

  // Same as the previous test, this should still work since, presumably, the
  // experiment config for "ShoppingList" includes these.
  ASSERT_TRUE(IsShoppingListEligible(&checker));
}

TEST_F(ShoppingServiceTest, TestShoppingListEligible_CountryAndLocale_NoFlags) {
  test_features_.InitWithFeatures({}, {kShoppingList});

  TestingPrefServiceSimple prefs;
  RegisterProfilePrefs(prefs.registry());
  SetShoppingListEnterprisePolicyPref(&prefs, true);

  MockAccountChecker checker;

  ASSERT_FALSE(IsShoppingListEligible(&checker));

  checker.SetCountry("ZZ");
  checker.SetLocale(kIneligibleLocale);

  ASSERT_FALSE(IsShoppingListEligible(&checker));
}

TEST_F(ShoppingServiceTest,
       TestShoppingListEligible_CountryAndLocale_RegionLaunched) {
  // Specifically set up the flags so that the feature is not in an "overridden"
  // state.
  test_features_.InitWithEmptyFeatureAndFieldTrialLists();

  TestingPrefServiceSimple prefs;
  RegisterProfilePrefs(prefs.registry());
  SetShoppingListEnterprisePolicyPref(&prefs, true);

  MockAccountChecker checker;
  checker.SetCountry(kEligibleCountry);
  checker.SetLocale(kEligibleLocale);
  checker.SetPrefs(&prefs);

  // This is well-established as a launched region.
  checker.SetCountry("US");
  checker.SetLocale(base::i18n::GetKnownLanguageTag("en-US"));

  ASSERT_TRUE(IsShoppingListEligible(&checker));

  checker.SetCountry("ZZ");
  checker.SetLocale(kIneligibleLocale);

  // If we only have the region flag enabled, we should be restricted to
  // specific countries and locales. The fake country and locale below should
  // be blocked.
  ASSERT_FALSE(IsShoppingListEligible(&checker));
}

TEST_F(ShoppingServiceTest,
       TestShoppingListEligible_CountryAndLocale_RegionLaunched_Override) {
  // Specifically set up the flags so that the feature is in an "overridden"
  // state. Even with the region launched map set up to ordinarily allow the
  // feature, it should still be disabled.
  test_features_.InitWithFeatures({}, {kShoppingList});

  TestingPrefServiceSimple prefs;
  RegisterProfilePrefs(prefs.registry());
  SetShoppingListEnterprisePolicyPref(&prefs, true);

  MockAccountChecker checker;
  checker.SetCountry(kEligibleCountry);
  checker.SetLocale(kEligibleLocale);
  checker.SetPrefs(&prefs);

  // This is well-established as a launched region.
  checker.SetCountry("US");
  checker.SetLocale(base::i18n::GetKnownLanguageTag("en-US"));

  ASSERT_FALSE(IsShoppingListEligible(&checker));

  checker.SetCountry("ZZ");
  checker.SetLocale(kIneligibleLocale);

  // If we only have the region flag enabled, we should be restricted to
  // specific countries and locales. The fake country and locale below should
  // be blocked.
  ASSERT_FALSE(IsShoppingListEligible(&checker));
}

class ShoppingServiceReadyTest : public ShoppingServiceTest {
 public:
  ShoppingServiceReadyTest()
      : ShoppingServiceTest(syncer::SyncService::TransportState::INITIALIZING) {
  }
  ShoppingServiceReadyTest(const ShoppingServiceReadyTest&) = delete;
  ShoppingServiceReadyTest operator=(const ShoppingServiceReadyTest&) = delete;
  ~ShoppingServiceReadyTest() override = default;
};

TEST_F(ShoppingServiceReadyTest,
       TestServiceReadyDelaysForSync_TransportStartsInactive) {
  test_features_.InitWithFeatures({kShoppingList}, {});

  bool service_ready = false;
  shopping_service_->WaitForReady(
      base::BindOnce([](bool* service_ready,
                        ShoppingService* service) { *service_ready = true; },
                     &service_ready));

  base::RunLoop().RunUntilIdle();

  // The ready check shouldn't have run since transport state is INITIALIZING.
  ASSERT_FALSE(service_ready);

  sync_service_->SetMaxTransportState(
      syncer::SyncService::TransportState::ACTIVE);
  sync_service_->FireStateChanged();

  base::RunLoop().RunUntilIdle();

  // The run loop should be finished now.
  ASSERT_TRUE(service_ready);
}

TEST_F(ShoppingServiceReadyTest,
       TestServiceReadyDelaysForSync_TransportStartsActive) {
  test_features_.InitWithFeatures({kShoppingList}, {});

  sync_service_->SetMaxTransportState(
      syncer::SyncService::TransportState::ACTIVE);
  sync_service_->FireStateChanged();

  bool service_ready = false;
  shopping_service_->WaitForReady(
      base::BindOnce([](bool* service_ready,
                        ShoppingService* service) { *service_ready = true; },
                     &service_ready));

  base::RunLoop().RunUntilIdle();

  // The ready check should complete since sync was already active.
  ASSERT_TRUE(service_ready);
}

TEST_F(ShoppingServiceTest, TestPriceInsightsInfoResponse) {
  test_features_.InitAndEnableFeature(kPriceInsights);

  std::vector<std::tuple<std::string, int64_t>> history_prices;
  history_prices.emplace_back("2021-01-01", 100);
  history_prices.emplace_back("2021-01-02", 200);

  OptimizationMetadata meta = opt_guide_->BuildPriceInsightsResponse(
      kClusterId, kCurrencyCode, kLowTypicalPrice, kHighTypicalPrice,
      kCurrencyCode, kAttributes, history_prices, kJackpotUrl,
      PriceBucket::kHighPrice, true);

  opt_guide_->SetResponse(GURL(kPriceInsightsUrl),
                          OptimizationType::PRICE_INSIGHTS,
                          OptimizationGuideDecision::kTrue, meta);

  base::RunLoop run_loop;
  shopping_service_->GetPriceInsightsInfoForUrl(
      GURL(kPriceInsightsUrl),
      base::BindOnce(
          [](base::RunLoop* run_loop, const GURL& url,
             const std::optional<PriceInsightsInfo>& info) {
            ASSERT_EQ(kPriceInsightsUrl, url.spec());
            ASSERT_TRUE(info.has_value());

            ASSERT_EQ(kClusterId, info->product_cluster_id);
            ASSERT_EQ(kCurrencyCode, info->currency_code);
            ASSERT_EQ(kLowTypicalPrice, info->typical_low_price_micros);
            ASSERT_EQ(kHighTypicalPrice, info->typical_high_price_micros);
            ASSERT_EQ(kAttributes, info->catalog_attributes);
            ASSERT_EQ(2u, info->catalog_history_prices.size());
            ASSERT_EQ("2021-01-01",
                      std::get<0>(info->catalog_history_prices[0]));
            ASSERT_EQ("2021-01-02",
                      std::get<0>(info->catalog_history_prices[1]));
            ASSERT_EQ(100, std::get<1>(info->catalog_history_prices[0]));
            ASSERT_EQ(200, std::get<1>(info->catalog_history_prices[1]));
            ASSERT_EQ(kJackpotUrl, info->jackpot_url);
            ASSERT_EQ(PriceBucket::kHighPrice, info->price_bucket);
            ASSERT_EQ(true, info->has_multiple_catalogs);

            run_loop->Quit();
          },
          &run_loop));
  run_loop.Run();
}

TEST_F(ShoppingServiceTest,
       TestPriceInsightsInfoResponse_DifferentCurrencyCode) {
  test_features_.InitAndEnableFeature(kPriceInsights);

  std::vector<std::tuple<std::string, int64_t>> history_prices;
  history_prices.emplace_back("2021-01-01", 100);
  history_prices.emplace_back("2021-01-02", 200);

  OptimizationMetadata meta = opt_guide_->BuildPriceInsightsResponse(
      kClusterId, kCurrencyCode, kLowTypicalPrice, kHighTypicalPrice,
      kAnotherCurrencyCode, kAttributes, history_prices, kJackpotUrl,
      PriceBucket::kHighPrice, true);

  opt_guide_->SetResponse(GURL(kPriceInsightsUrl),
                          OptimizationType::PRICE_INSIGHTS,
                          OptimizationGuideDecision::kTrue, meta);

  base::RunLoop run_loop;
  shopping_service_->GetPriceInsightsInfoForUrl(
      GURL(kPriceInsightsUrl),
      base::BindOnce(
          [](base::RunLoop* run_loop, const GURL& url,
             const std::optional<PriceInsightsInfo>& info) {
            ASSERT_EQ(kPriceInsightsUrl, url.spec());
            ASSERT_TRUE(info.has_value());

            ASSERT_EQ(kClusterId, info->product_cluster_id);
            ASSERT_EQ(kCurrencyCode, info->currency_code);
            ASSERT_EQ(kLowTypicalPrice, info->typical_low_price_micros);
            ASSERT_EQ(kHighTypicalPrice, info->typical_high_price_micros);
            ASSERT_EQ(std::nullopt, info->catalog_attributes);
            ASSERT_EQ(0u, info->catalog_history_prices.size());
            ASSERT_EQ(std::nullopt, info->jackpot_url);
            ASSERT_EQ(PriceBucket::kHighPrice, info->price_bucket);
            ASSERT_EQ(true, info->has_multiple_catalogs);

            run_loop->Quit();
          },
          &run_loop));
  run_loop.Run();
}

TEST_F(ShoppingServiceTest, TestPriceInsightsInfoResponse_EmptyClusterId) {
  test_features_.InitAndEnableFeature(kPriceInsights);

  std::vector<std::tuple<std::string, int64_t>> history_prices;
  history_prices.emplace_back("2021-01-01", 100);
  history_prices.emplace_back("2021-01-02", 200);

  OptimizationMetadata meta = opt_guide_->BuildPriceInsightsResponse(
      0, kCurrencyCode, kLowTypicalPrice, kHighTypicalPrice,
      kAnotherCurrencyCode, kAttributes, history_prices, kJackpotUrl,
      PriceBucket::kHighPrice, true);

  opt_guide_->SetResponse(GURL(kPriceInsightsUrl),
                          OptimizationType::PRICE_INSIGHTS,
                          OptimizationGuideDecision::kTrue, meta);

  base::RunLoop run_loop;
  shopping_service_->GetPriceInsightsInfoForUrl(
      GURL(kPriceInsightsUrl),
      base::BindOnce(
          [](base::RunLoop* run_loop, const GURL& url,
             const std::optional<PriceInsightsInfo>& info) {
            ASSERT_EQ(kPriceInsightsUrl, url.spec());
            ASSERT_FALSE(info.has_value());

            run_loop->Quit();
          },
          &run_loop));
  run_loop.Run();
}

TEST_F(ShoppingServiceTest, TestPriceInsightsInfoResponse_EmptyRange) {
  test_features_.InitAndEnableFeature(kPriceInsights);

  std::vector<std::tuple<std::string, int64_t>> history_prices;
  history_prices.emplace_back("2021-01-01", 100);
  history_prices.emplace_back("2021-01-02", 200);

  OptimizationMetadata meta = opt_guide_->BuildPriceInsightsResponse(
      kClusterId, "", 0, 0, kCurrencyCode, kAttributes, history_prices, "",
      PriceBucket::kHighPrice, true);

  opt_guide_->SetResponse(GURL(kPriceInsightsUrl),
                          OptimizationType::PRICE_INSIGHTS,
                          OptimizationGuideDecision::kTrue, meta);

  base::RunLoop run_loop;
  shopping_service_->GetPriceInsightsInfoForUrl(
      GURL(kPriceInsightsUrl),
      base::BindOnce(
          [](base::RunLoop* run_loop, const GURL& url,
             const std::optional<PriceInsightsInfo>& info) {
            ASSERT_EQ(kPriceInsightsUrl, url.spec());
            ASSERT_TRUE(info.has_value());

            ASSERT_EQ(kClusterId, info->product_cluster_id);
            ASSERT_EQ(kCurrencyCode, info->currency_code);
            ASSERT_EQ(std::nullopt, info->typical_low_price_micros);
            ASSERT_EQ(std::nullopt, info->typical_high_price_micros);
            ASSERT_EQ(kAttributes, info->catalog_attributes);
            ASSERT_EQ(2u, info->catalog_history_prices.size());
            ASSERT_EQ("2021-01-01",
                      std::get<0>(info->catalog_history_prices[0]));
            ASSERT_EQ("2021-01-02",
                      std::get<0>(info->catalog_history_prices[1]));
            ASSERT_EQ(100, std::get<1>(info->catalog_history_prices[0]));
            ASSERT_EQ(200, std::get<1>(info->catalog_history_prices[1]));
            ASSERT_EQ(std::nullopt, info->jackpot_url);
            ASSERT_EQ(PriceBucket::kHighPrice, info->price_bucket);
            ASSERT_EQ(true, info->has_multiple_catalogs);

            run_loop->Quit();
          },
          &run_loop));
  run_loop.Run();
}

TEST_F(ShoppingServiceTest,
       TestPriceInsightsInfoResponse_InvalidJackpotUrlScheme) {
  test_features_.InitAndEnableFeature(kPriceInsights);

  OptimizationMetadata meta = opt_guide_->BuildPriceInsightsResponse(
      kClusterId, kCurrencyCode, kLowTypicalPrice, kHighTypicalPrice,
      kCurrencyCode, kAttributes, {}, "chrome://version",
      PriceBucket::kHighPrice, true);

  opt_guide_->SetResponse(GURL(kPriceInsightsUrl),
                          OptimizationType::PRICE_INSIGHTS,
                          OptimizationGuideDecision::kTrue, meta);

  base::RunLoop run_loop;
  shopping_service_->GetPriceInsightsInfoForUrl(
      GURL(kPriceInsightsUrl),
      base::BindOnce([](const GURL& url,
                        const std::optional<PriceInsightsInfo>& info) {
        ASSERT_TRUE(info.has_value());
        ASSERT_EQ(kClusterId, info->product_cluster_id);
        ASSERT_FALSE(info->jackpot_url.has_value());
      }).Then(run_loop.QuitClosure()));
  run_loop.Run();
}

TEST_F(ShoppingServiceTest, TestPriceInsightsInfoResponse_WithoutCache) {
  test_features_.InitAndEnableFeature(kPriceInsights);

  std::vector<std::tuple<std::string, int64_t>> history_prices;
  history_prices.emplace_back("2021-01-01", 100);
  history_prices.emplace_back("2021-01-02", 200);

  OptimizationMetadata meta = opt_guide_->BuildPriceInsightsResponse(
      kClusterId, kCurrencyCode, kLowTypicalPrice, kHighTypicalPrice,
      kCurrencyCode, kAttributes, history_prices, kJackpotUrl,
      PriceBucket::kHighPrice, true);

  opt_guide_->SetResponse(GURL(kPriceInsightsUrl),
                          OptimizationType::PRICE_INSIGHTS,
                          OptimizationGuideDecision::kTrue, meta);

  base::RunLoop run_loop1;
  shopping_service_->GetPriceInsightsInfoForUrl(
      GURL(kPriceInsightsUrl),
      base::BindOnce(
          [](base::RunLoop* run_loop, const GURL& url,
             const std::optional<PriceInsightsInfo>& info) {
            ASSERT_EQ(kPriceInsightsUrl, url.spec());
            ASSERT_TRUE(info.has_value());
            ASSERT_EQ(kClusterId, info->product_cluster_id);
            run_loop->Quit();
          },
          &run_loop1));
  run_loop1.Run();

  // Simulate that the OptGuide result is not saved in cache and is cleared
  // after some time.
  opt_guide_->SetResponse(
      GURL(kPriceInsightsUrl), OptimizationType::PRICE_INSIGHTS,
      OptimizationGuideDecision::kTrue, OptimizationMetadata());
  base::RunLoop run_loop2;
  shopping_service_->GetPriceInsightsInfoForUrl(
      GURL(kPriceInsightsUrl),
      base::BindOnce(
          [](base::RunLoop* run_loop, const GURL& url,
             const std::optional<PriceInsightsInfo>& info) {
            ASSERT_EQ(kPriceInsightsUrl, url.spec());
            ASSERT_FALSE(info.has_value());
            run_loop->Quit();
          },
          &run_loop2));
  run_loop2.Run();
}

TEST_F(ShoppingServiceTest, TestPriceInsightsInfoResponse_WithCache) {
  test_features_.InitAndEnableFeature(kPriceInsights);

  std::vector<std::tuple<std::string, int64_t>> history_prices;
  history_prices.emplace_back("2021-01-01", 100);
  history_prices.emplace_back("2021-01-02", 200);

  OptimizationMetadata meta = opt_guide_->BuildPriceInsightsResponse(
      kClusterId, kCurrencyCode, kLowTypicalPrice, kHighTypicalPrice,
      kCurrencyCode, kAttributes, history_prices, kJackpotUrl,
      PriceBucket::kHighPrice, true);

  opt_guide_->SetResponse(GURL(kPriceInsightsUrl),
                          OptimizationType::PRICE_INSIGHTS,
                          OptimizationGuideDecision::kTrue, meta);

  base::RunLoop run_loop1;
  shopping_service_->GetPriceInsightsInfoForUrl(
      GURL(kPriceInsightsUrl),
      base::BindOnce(
          [](base::RunLoop* run_loop, const GURL& url,
             const std::optional<PriceInsightsInfo>& info) {
            ASSERT_EQ(kPriceInsightsUrl, url.spec());
            ASSERT_TRUE(info.has_value());
            ASSERT_EQ(kClusterId, info->product_cluster_id);
            run_loop->Quit();
          },
          &run_loop1));
  run_loop1.Run();

  // Simulate that the OptGuide result is cleared after some time but saved in
  // cache already.
  NiceMockWebWrapper web(GURL(kPriceInsightsUrl), false);
  DidNavigatePrimaryMainFrame(&web);

  opt_guide_->SetResponse(
      GURL(kPriceInsightsUrl), OptimizationType::PRICE_INSIGHTS,
      OptimizationGuideDecision::kTrue, OptimizationMetadata());
  base::RunLoop run_loop2;
  shopping_service_->GetPriceInsightsInfoForUrl(
      GURL(kPriceInsightsUrl),
      base::BindOnce(
          [](base::RunLoop* run_loop, const GURL& url,
             const std::optional<PriceInsightsInfo>& info) {
            ASSERT_EQ(kPriceInsightsUrl, url.spec());
            ASSERT_TRUE(info.has_value());
            ASSERT_EQ(kClusterId, info->product_cluster_id);
            run_loop->Quit();
          },
          &run_loop2));
  run_loop2.Run();

  // On navigating away, we should clear the cache.
  DidNavigateAway(&web, GURL(kPriceInsightsUrl));
  base::RunLoop run_loop3;
  shopping_service_->GetPriceInsightsInfoForUrl(
      GURL(kPriceInsightsUrl),
      base::BindOnce(
          [](base::RunLoop* run_loop, const GURL& url,
             const std::optional<PriceInsightsInfo>& info) {
            ASSERT_EQ(kPriceInsightsUrl, url.spec());
            ASSERT_FALSE(info.has_value());
            run_loop->Quit();
          },
          &run_loop3));
  run_loop3.Run();
}

TEST_F(ShoppingServiceTest,
       TestPriceInsightsInfoResponse_WithCacheMultipleTabs) {
  test_features_.InitAndEnableFeature(kPriceInsights);

  std::vector<std::tuple<std::string, int64_t>> history_prices;
  history_prices.emplace_back("2021-01-01", 100);
  history_prices.emplace_back("2021-01-02", 200);

  OptimizationMetadata meta = opt_guide_->BuildPriceInsightsResponse(
      kClusterId, kCurrencyCode, kLowTypicalPrice, kHighTypicalPrice,
      kCurrencyCode, kAttributes, history_prices, kJackpotUrl,
      PriceBucket::kHighPrice, true);

  opt_guide_->SetResponse(GURL(kPriceInsightsUrl),
                          OptimizationType::PRICE_INSIGHTS,
                          OptimizationGuideDecision::kTrue, meta);

  NiceMockWebWrapper web1(GURL(kPriceInsightsUrl), false);
  DidNavigatePrimaryMainFrame(&web1);

  base::RunLoop run_loop1;
  shopping_service_->GetPriceInsightsInfoForUrl(
      GURL(kPriceInsightsUrl),
      base::BindOnce(
          [](base::RunLoop* run_loop, const GURL& url,
             const std::optional<PriceInsightsInfo>& info) {
            ASSERT_EQ(kPriceInsightsUrl, url.spec());
            ASSERT_TRUE(info.has_value());
            ASSERT_EQ(kClusterId, info->product_cluster_id);
            run_loop->Quit();
          },
          &run_loop1));
  run_loop1.Run();

  opt_guide_->SetResponse(
      GURL(kPriceInsightsUrl), OptimizationType::PRICE_INSIGHTS,
      OptimizationGuideDecision::kTrue, OptimizationMetadata());

  // Simulate navigating to another tab with the same url.
  NiceMockWebWrapper web2(GURL(kPriceInsightsUrl), false);
  DidNavigatePrimaryMainFrame(&web2);

  // Navigating away from one tab should not clear the cache.
  DidNavigateAway(&web1, GURL(kPriceInsightsUrl));

  base::RunLoop run_loop2;
  shopping_service_->GetPriceInsightsInfoForUrl(
      GURL(kPriceInsightsUrl),
      base::BindOnce(
          [](base::RunLoop* run_loop, const GURL& url,
             const std::optional<PriceInsightsInfo>& info) {
            ASSERT_EQ(kPriceInsightsUrl, url.spec());
            ASSERT_TRUE(info.has_value());
            ASSERT_EQ(kClusterId, info->product_cluster_id);
            run_loop->Quit();
          },
          &run_loop2));
  run_loop2.Run();

  // Navigating away from or destroying all tabs should clear the cache.
  WebWrapperDestroyed(&web2);
  base::RunLoop run_loop3;
  shopping_service_->GetPriceInsightsInfoForUrl(
      GURL(kPriceInsightsUrl),
      base::BindOnce(
          [](base::RunLoop* run_loop, const GURL& url,
             const std::optional<PriceInsightsInfo>& info) {
            ASSERT_EQ(kPriceInsightsUrl, url.spec());
            ASSERT_FALSE(info.has_value());
            run_loop->Quit();
          },
          &run_loop3));
  run_loop3.Run();
}

TEST_F(ShoppingServiceTest, TestIsShoppingPage) {
  opt_guide_->SetDefaultShoppingPage(false);
  std::array<base::RunLoop, 3> run_loop;
  OptimizationMetadata meta;
  ShoppingPageTypes data;

  data.add_shopping_page_types(commerce::ShoppingPageTypes::SHOPPING_PAGE);
  data.add_shopping_page_types(
      commerce::ShoppingPageTypes::MERCHANT_DOMAIN_PAGE);
  meta.set_any_metadata(AnyWrapProto(data));
  opt_guide_->SetResponse(GURL(kProductUrl),
                          OptimizationType::SHOPPING_PAGE_TYPES,
                          OptimizationGuideDecision::kTrue, meta);

  shopping_service_->IsShoppingPage(
      GURL(kProductUrl), base::BindOnce(
                             [](base::RunLoop* run_loop, const GURL& url,
                                std::optional<bool> info) {
                               ASSERT_TRUE(info.has_value());
                               ASSERT_TRUE(info.value());
                               run_loop->Quit();
                             },
                             &run_loop[0]));
  run_loop[0].Run();

  opt_guide_->SetResponse(GURL(kProductUrl),
                          OptimizationType::SHOPPING_PAGE_TYPES,
                          OptimizationGuideDecision::kFalse, meta);

  shopping_service_->IsShoppingPage(
      GURL(kProductUrl), base::BindOnce(
                             [](base::RunLoop* run_loop, const GURL& url,
                                std::optional<bool> info) {
                               ASSERT_FALSE(info.has_value());
                               run_loop->Quit();
                             },
                             &run_loop[1]));
  run_loop[1].Run();

  data.clear_shopping_page_types();
  data.add_shopping_page_types(
      commerce::ShoppingPageTypes::MERCHANT_DOMAIN_PAGE);
  meta.set_any_metadata(AnyWrapProto(data));
  opt_guide_->SetResponse(GURL(kProductUrl),
                          OptimizationType::SHOPPING_PAGE_TYPES,
                          OptimizationGuideDecision::kTrue, meta);

  shopping_service_->IsShoppingPage(
      GURL(kProductUrl), base::BindOnce(
                             [](base::RunLoop* run_loop, const GURL& url,
                                std::optional<bool> info) {
                               ASSERT_TRUE(info.has_value());
                               ASSERT_FALSE(info.value());
                               run_loop->Quit();
                             },
                             &run_loop[2]));
  run_loop[2].Run();
}

TEST_F(ShoppingServiceTest, TestDiscountInfoResponse_ForMerchant) {
  test_features_.InitWithFeatures({kDiscountAutofill}, {});

  EXPECT_CALL(*discount_infos_storage_, LoadDiscountsWithPrefix).Times(1);

  ON_CALL(*discount_infos_storage_, LoadDiscountsWithPrefix)
      .WillByDefault([](const GURL& url, DiscountInfoCallback callback) {
        commerce::DiscountInfo info;
        info.id = 111;
        info.value_in_text = "10% off";
        info.type = commerce::DiscountType::kFreeListingWithCode;
        info.expiry_time_sec = 1000000;
        info.is_merchant_wide = false;
        std::move(callback).Run(url, {info});
      });
  base::RunLoop run_loop;
  shopping_service_->GetAvailableDiscountInfoForUrl(
      GURL(kDiscountsUrl1),
      base::BindOnce([](const GURL& url,
                        const std::vector<DiscountInfo> discounts) {
        ASSERT_EQ(1u, discounts.size());
        ASSERT_TRUE(discounts[0].expiry_time_sec.has_value());
      }).Then(run_loop.QuitClosure()));
  run_loop.Run();
}

TEST_F(ShoppingServiceTest, TestDiscountInfoResponse) {
  test_features_.InitWithFeatures({kEnableDiscountInfoApi}, {});

  std::vector<DiscountInfo> infos;

  // Valid info.
  DiscountInfo valid_info;
  valid_info.cluster_type = DiscountClusterType::kOfferLevel;
  valid_info.type = DiscountType::kFreeListingWithCode;
  valid_info.language_code = kDiscountLanguageCode;
  valid_info.description_detail = kDiscountDetail;
  valid_info.terms_and_conditions = kDiscountTerms;
  valid_info.value_in_text = kDiscountValueText;
  valid_info.discount_code = kDiscountCode;
  valid_info.id = kDiscountId1;
  valid_info.is_merchant_wide = true;
  valid_info.expiry_time_sec = kDiscountExpiryTime;
  valid_info.offer_id = kDiscountOfferId;
  infos.push_back(valid_info);

  opt_guide_->SetResponse(GURL(kDiscountsUrl1),
                          OptimizationType::SHOPPING_DISCOUNTS,
                          OptimizationGuideDecision::kTrue,
                          opt_guide_->BuildDiscountsResponse(infos));

  EXPECT_CALL(*discount_infos_storage_, SaveDiscounts).Times(1);

  base::RunLoop run_loop;
  shopping_service_->GetDiscountInfoForUrl(
      GURL(kDiscountsUrl1),
      base::BindOnce(
          [](base::RunLoop* run_loop, const GURL& url,
             const std::vector<DiscountInfo> discounts) {
            ASSERT_EQ(1u, discounts.size());

            ASSERT_EQ(DiscountClusterType::kOfferLevel,
                      discounts[0].cluster_type);
            ASSERT_EQ(DiscountType::kFreeListingWithCode, discounts[0].type);
            ASSERT_EQ(kDiscountLanguageCode, discounts[0].language_code);
            ASSERT_EQ(kDiscountDetail, discounts[0].description_detail);
            ASSERT_EQ(kDiscountTerms, discounts[0].terms_and_conditions);
            ASSERT_EQ(kDiscountValueText, discounts[0].value_in_text);
            ASSERT_EQ(kDiscountCode, discounts[0].discount_code);
            ASSERT_EQ(kDiscountId1, discounts[0].id);
            ASSERT_EQ(true, discounts[0].is_merchant_wide);
            ASSERT_EQ(kDiscountExpiryTime, discounts[0].expiry_time_sec);
            ASSERT_EQ(kDiscountOfferId, discounts[0].offer_id);

            run_loop->Quit();
          },
          &run_loop));
  run_loop.Run();
}

TEST_F(ShoppingServiceTest,
       TestDiscountInfoResponse_InfoWithCrawledPromotionType) {
  test_features_.InitWithFeatures({kEnableDiscountInfoApi}, {});

  std::vector<DiscountInfo> infos;

  // Valid info.
  DiscountInfo valid_info;
  valid_info.cluster_type = DiscountClusterType::kOfferLevel;
  valid_info.type = DiscountType::kCrawledPromotion;
  valid_info.language_code = kDiscountLanguageCode;
  valid_info.description_detail = kDiscountDetail;
  valid_info.terms_and_conditions = kDiscountTerms;
  valid_info.value_in_text = kDiscountValueText;
  valid_info.discount_code = kDiscountCode;
  valid_info.id = kDiscountId1;
  valid_info.is_merchant_wide = true;
  valid_info.offer_id = kDiscountOfferId;
  valid_info.expiry_time_sec = std::nullopt;
  infos.push_back(valid_info);

  opt_guide_->SetResponse(GURL(kDiscountsUrl1),
                          OptimizationType::SHOPPING_DISCOUNTS,
                          OptimizationGuideDecision::kTrue,
                          opt_guide_->BuildDiscountsResponse(infos));

  EXPECT_CALL(*discount_infos_storage_, SaveDiscounts).Times(1);

  base::RunLoop run_loop;
  shopping_service_->GetDiscountInfoForUrl(
      GURL(kDiscountsUrl1),
      base::BindOnce([](const GURL& url,
                        const std::vector<DiscountInfo> discounts) {
        ASSERT_EQ(1u, discounts.size());
        ASSERT_EQ(DiscountClusterType::kOfferLevel, discounts[0].cluster_type);
        ASSERT_EQ(DiscountType::kCrawledPromotion, discounts[0].type);
        ASSERT_FALSE(discounts[0].expiry_time_sec.has_value());
      }).Then(run_loop.QuitClosure()));
  run_loop.Run();
}

TEST_F(ShoppingServiceTest, TestDiscountInfoResponse_InfoWithoutId) {
  test_features_.InitWithFeatures({kEnableDiscountInfoApi}, {});

  std::vector<DiscountInfo> infos;

  // Valid info.
  DiscountInfo valid_info;
  valid_info.cluster_type = DiscountClusterType::kOfferLevel;
  valid_info.type = DiscountType::kFreeListingWithCode;
  valid_info.language_code = kDiscountLanguageCode;
  valid_info.description_detail = kDiscountDetail;
  valid_info.terms_and_conditions = kDiscountTerms;
  valid_info.value_in_text = kDiscountValueText;
  valid_info.discount_code = kDiscountCode;
  valid_info.id = kDiscountId1;
  valid_info.is_merchant_wide = true;
  valid_info.expiry_time_sec = kDiscountExpiryTime;
  valid_info.offer_id = kDiscountOfferId;
  infos.push_back(valid_info);
  // Invalid info without id.
  DiscountInfo invalid_info = valid_info;
  invalid_info.id = kInvalidDiscountId;
  infos.push_back(invalid_info);

  opt_guide_->SetResponse(GURL(kDiscountsUrl1),
                          OptimizationType::SHOPPING_DISCOUNTS,
                          OptimizationGuideDecision::kTrue,
                          opt_guide_->BuildDiscountsResponse(infos));

  EXPECT_CALL(*discount_infos_storage_, SaveDiscounts).Times(1);

  base::RunLoop run_loop;
  shopping_service_->GetDiscountInfoForUrl(
      GURL(kDiscountsUrl1), base::BindOnce(
                                [](base::RunLoop* run_loop, const GURL& url,
                                   const std::vector<DiscountInfo> discounts) {
                                  ASSERT_EQ(1u, discounts.size());
                                  ASSERT_EQ(kDiscountId1, discounts[0].id);
                                  run_loop->Quit();
                                },
                                &run_loop));
  run_loop.Run();
}

TEST_F(ShoppingServiceTest, TestDiscountInfoResponse_InfoWithoutTerms) {
  test_features_.InitWithFeatures({kEnableDiscountInfoApi}, {});

  std::vector<DiscountInfo> infos;

  // Valid info.
  DiscountInfo valid_info;
  valid_info.cluster_type = DiscountClusterType::kOfferLevel;
  valid_info.type = DiscountType::kFreeListingWithCode;
  valid_info.language_code = kDiscountLanguageCode;
  valid_info.description_detail = kDiscountDetail;
  valid_info.terms_and_conditions = std::nullopt;
  valid_info.value_in_text = kDiscountValueText;
  valid_info.discount_code = kDiscountCode;
  valid_info.id = kDiscountId1;
  valid_info.is_merchant_wide = true;
  valid_info.expiry_time_sec = kDiscountExpiryTime;
  valid_info.offer_id = kDiscountOfferId;
  infos.push_back(valid_info);

  opt_guide_->SetResponse(GURL(kDiscountsUrl1),
                          OptimizationType::SHOPPING_DISCOUNTS,
                          OptimizationGuideDecision::kTrue,
                          opt_guide_->BuildDiscountsResponse(infos));

  EXPECT_CALL(*discount_infos_storage_, SaveDiscounts).Times(1);

  base::RunLoop run_loop;
  shopping_service_->GetDiscountInfoForUrl(
      GURL(kDiscountsUrl1),
      base::BindOnce(
          [](base::RunLoop* run_loop, const GURL& key,
             const std::vector<DiscountInfo> discounts) {
            ASSERT_EQ(1u, discounts.size());
            ASSERT_EQ(kDiscountId1, discounts[0].id);
            ASSERT_FALSE(discounts[0].terms_and_conditions.has_value());
            run_loop->Quit();
          },
          &run_loop));
  run_loop.Run();
}

TEST_F(ShoppingServiceTest, TestDiscountInfoResponse_InfoWithoutDiscountCode) {
  test_features_.InitWithFeatures({kEnableDiscountInfoApi}, {});

  std::vector<DiscountInfo> infos;

  // Invalid info without discount code.
  DiscountInfo invalid_info;
  invalid_info.cluster_type = DiscountClusterType::kOfferLevel;
  invalid_info.type = DiscountType::kFreeListingWithCode;
  invalid_info.language_code = kDiscountLanguageCode;
  invalid_info.description_detail = kDiscountDetail;
  invalid_info.terms_and_conditions = kDiscountTerms;
  invalid_info.value_in_text = kDiscountValueText;
  invalid_info.discount_code = std::nullopt;
  invalid_info.id = kDiscountId1;
  invalid_info.is_merchant_wide = true;
  invalid_info.expiry_time_sec = kDiscountExpiryTime;
  invalid_info.offer_id = kDiscountOfferId;
  infos.push_back(invalid_info);

  opt_guide_->SetResponse(GURL(kDiscountsUrl2),
                          OptimizationType::SHOPPING_DISCOUNTS,
                          OptimizationGuideDecision::kTrue,
                          opt_guide_->BuildDiscountsResponse(infos));

  base::RunLoop run_loop;
  shopping_service_->GetDiscountInfoForUrl(
      GURL(kDiscountsUrl1), base::BindOnce(
                                [](base::RunLoop* run_loop, const GURL& key,
                                   const std::vector<DiscountInfo> discounts) {
                                  ASSERT_EQ(0u, discounts.size());
                                  run_loop->Quit();
                                },
                                &run_loop));
  run_loop.Run();
}

TEST_F(ShoppingServiceTest, TestDiscountInfoResponse_InfoWithUnspecifiedType) {
  test_features_.InitWithFeatures({kEnableDiscountInfoApi}, {});

  std::vector<DiscountInfo> infos;

  // Invalid info without discount code.
  DiscountInfo invalid_info;
  invalid_info.cluster_type = DiscountClusterType::kOfferLevel;
  invalid_info.type = DiscountType::kUnspecified;
  invalid_info.language_code = kDiscountLanguageCode;
  invalid_info.description_detail = kDiscountDetail;
  invalid_info.terms_and_conditions = kDiscountTerms;
  invalid_info.value_in_text = kDiscountValueText;
  invalid_info.discount_code = std::nullopt;
  invalid_info.id = kDiscountId1;
  invalid_info.is_merchant_wide = true;
  invalid_info.expiry_time_sec = kDiscountExpiryTime;
  invalid_info.offer_id = kDiscountOfferId;
  infos.push_back(invalid_info);

  opt_guide_->SetResponse(GURL(kDiscountsUrl2),
                          OptimizationType::SHOPPING_DISCOUNTS,
                          OptimizationGuideDecision::kTrue,
                          opt_guide_->BuildDiscountsResponse(infos));

  base::RunLoop run_loop;
  shopping_service_->GetDiscountInfoForUrl(
      GURL(kDiscountsUrl1), base::BindOnce(
                                [](base::RunLoop* run_loop, const GURL& key,
                                   const std::vector<DiscountInfo> discounts) {
                                  ASSERT_EQ(0u, discounts.size());
                                  run_loop->Quit();
                                },
                                &run_loop));
  run_loop.Run();
}

}  // namespace commerce
