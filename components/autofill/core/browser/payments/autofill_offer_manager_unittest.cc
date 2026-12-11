// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/payments/autofill_offer_manager.h"

#include <memory>
#include <string_view>
#include <tuple>

#include "base/functional/bind.h"
#include "base/i18n/language_tag.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "components/autofill/core/browser/data_manager/payments/test_payments_data_manager.h"
#include "components/autofill/core/browser/data_manager/test_personal_data_manager.h"
#include "components/autofill/core/browser/foundations/test_autofill_client.h"
#include "components/autofill/core/browser/suggestions/suggestion.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/browser/webdata/autofill_webdata_service.h"
#include "components/autofill/core/common/autofill_clock.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/strings/grit/components_strings.h"
#include "components/sync/test/test_sync_service.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/gurl.h"
#include "url/origin.h"

using testing::ElementsAre;
using testing::IsNull;
using testing::NotNull;
using testing::Pair;
using testing::Pointee;

namespace autofill {
namespace {

const char kTestUrl[] = "http://www.example.com/";

url::Origin MakeOrigin(std::string_view url) {
  return url::Origin::Create(GURL(url));
}

}  // namespace
// The anonymous namespace needs to end here because of `friend`ships between
// the tests and the production code.

class AutofillOfferManagerTest : public testing::Test {
 public:
  AutofillOfferManagerTest() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/
        {features::kAutofillEnableWalletDirectOffers},
        /*disabled_features=*/{});
  }
  ~AutofillOfferManagerTest() override = default;

  void SetUp() override {
    personal_data_manager().SetSyncServiceForTest(&sync_service_);
    autofill_offer_manager_ =
        std::make_unique<AutofillOfferManager>(&payments_data_manager());
  }

  TestPersonalDataManager& personal_data_manager() {
    return autofill_client_.GetPersonalDataManager();
  }

  TestPaymentsDataManager& payments_data_manager() {
    return autofill_client_.GetPersonalDataManager()
        .test_payments_data_manager();
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  syncer::TestSyncService sync_service_;
  TestAutofillClient autofill_client_;
  std::unique_ptr<AutofillOfferManager> autofill_offer_manager_;
};

// Verify no offer is returned given a mismatch origin.
TEST_F(AutofillOfferManagerTest,
       GetOfferForOrigin_ReturnNothingWhenFindNoMatch) {
  payments_data_manager().AddAutofillOfferData(
      test::GetPromoCodeOfferData(GURL("http://www.google.com"),
                                  /*is_expired=*/false, /*offer_id=*/"google"));

  EXPECT_THAT(autofill_offer_manager_->GetOfferForOrigin(
                  MakeOrigin("http://www.example.com")),
              IsNull());
}

// Verify the correct promo code offer is returned given an eligible origin.
TEST_F(AutofillOfferManagerTest,
       GetOfferForOrigin_ReturnCorrectOfferWhenFindMatch) {
  payments_data_manager().AddAutofillOfferData(
      test::GetPromoCodeOfferData(GURL("http://www.google.com"),
                                  /*is_expired=*/false, /*offer_id=*/"google"));
  payments_data_manager().AddAutofillOfferData(test::GetPromoCodeOfferData(
      GURL("http://www.example.com"), /*is_expired=*/false,
      /*offer_id=*/"example"));

  const AutofillOfferData* result = autofill_offer_manager_->GetOfferForOrigin(
      MakeOrigin("http://www.example.com"));
  ASSERT_THAT(result, NotNull());
  EXPECT_EQ(result->offer_id(), "example");
}

// Verify that offers which are expired or have no promo code are skipped, even
// if they come before an eligible offer.
TEST_F(AutofillOfferManagerTest, GetOfferForOrigin_SkipsExpiredOrNoPromoCode) {
  payments_data_manager().AddAutofillOfferData(test::GetPromoCodeOfferData(
      GURL(kTestUrl), /*is_expired=*/true, /*offer_id=*/"expired"));
  AutofillOfferData no_promo_code_offer = test::GetPromoCodeOfferData(
      GURL(kTestUrl), /*is_expired=*/false, /*offer_id=*/"no_promo_code");
  no_promo_code_offer.SetPromoCode("");
  payments_data_manager().AddAutofillOfferData(no_promo_code_offer);
  payments_data_manager().AddAutofillOfferData(test::GetPromoCodeOfferData(
      GURL(kTestUrl), /*is_expired=*/false, /*offer_id=*/"eligible"));

  const AutofillOfferData* result =
      autofill_offer_manager_->GetOfferForOrigin(MakeOrigin(kTestUrl));
  ASSERT_THAT(result, NotNull());
  EXPECT_EQ(result->offer_id(), "eligible");
}

// Verify that shown notifications are remembered per offer.
TEST_F(AutofillOfferManagerTest, MarkNotificationShown) {
  EXPECT_FALSE(autofill_offer_manager_->HasShownNotification("1"));

  autofill_offer_manager_->MarkNotificationShown("1");

  EXPECT_TRUE(autofill_offer_manager_->HasShownNotification("1"));
  EXPECT_FALSE(autofill_offer_manager_->HasShownNotification("2"));
}

// Verify that if several offers apply to an origin, the first matching one in
// the order returned by `PaymentsDataManager::GetAutofillOffers()` is returned.
TEST_F(AutofillOfferManagerTest, GetOfferForOrigin_ReturnsFirstMatchingOffer) {
  payments_data_manager().AddAutofillOfferData(test::GetPromoCodeOfferData(
      GURL("https://www.other.com/"), /*is_expired=*/false, "other_site"));
  payments_data_manager().AddAutofillOfferData(test::GetPromoCodeOfferData(
      GURL(kTestUrl), /*is_expired=*/false, "first_match"));
  payments_data_manager().AddAutofillOfferData(test::GetPromoCodeOfferData(
      GURL(kTestUrl), /*is_expired=*/false, "second_match"));

  const AutofillOfferData* result =
      autofill_offer_manager_->GetOfferForOrigin(MakeOrigin(kTestUrl));
  ASSERT_THAT(result, NotNull());
  EXPECT_EQ(result->offer_id(), "first_match");
}

// Verify that a Wallet direct offer applies to any origin with the same eTLD+1
// as its merchant origin, but not to look-alike hosts.
TEST_F(AutofillOfferManagerTest, WalletDirectOffer_MatchesSameDomain) {
  payments_data_manager().AddAutofillOfferData(test::GetPromoCodeOfferData(
      GURL("https://example.com/"), /*is_expired=*/false, "offer"));

  for (const char* url :
       {"https://example.com/", "https://example.com/shop?item=1#top",
        "https://www.example.com/", "https://store.example.com/shop",
        "https://a.b.example.com/"}) {
    SCOPED_TRACE(url);
    const AutofillOfferData* offer =
        autofill_offer_manager_->GetOfferForOrigin(MakeOrigin(url));
    ASSERT_THAT(offer, NotNull());
    EXPECT_EQ(offer->offer_id(), "offer");
  }

  for (const char* url :
       {"https://notexample.com/", "https://example.com.evil.com/",
        "https://example.org/"}) {
    SCOPED_TRACE(url);
    EXPECT_THAT(autofill_offer_manager_->GetOfferForOrigin(MakeOrigin(url)),
                IsNull());
  }
}

// Verify that a Wallet direct offer for a subdomain also applies to its parent
// domain and to sibling subdomains.
TEST_F(AutofillOfferManagerTest,
       WalletDirectOffer_SubdomainMatchesParentAndSiblings) {
  payments_data_manager().AddAutofillOfferData(test::GetPromoCodeOfferData(
      GURL("https://store.example.com/"), /*is_expired=*/false, "offer"));

  for (const char* url : {"https://store.example.com/shop",
                          "https://example.com/", "https://www.example.com/"}) {
    SCOPED_TRACE(url);
    EXPECT_THAT(autofill_offer_manager_->GetOfferForOrigin(MakeOrigin(url)),
                NotNull());
  }
  EXPECT_THAT(autofill_offer_manager_->GetOfferForOrigin(
                  MakeOrigin("https://notexample.com/")),
              IsNull());
}

// Verify that no origin is eligible when the user's locale is not eligible for
// Wallet direct offers. This matches the eligibility used for promo code
// suggestions.
TEST_F(AutofillOfferManagerTest, IneligibleLocale_OriginNotEligible) {
  TestPaymentsDataManager ineligible_payments_data_manager(
      /*app_locale=*/base::i18n::GetKnownLanguageTag("de-DE"));
  ineligible_payments_data_manager.SetAutofillOffersEnabled(true);
  ineligible_payments_data_manager.SetAutofillWalletImportEnabled(true);
  ineligible_payments_data_manager.AddAutofillOfferData(
      test::GetPromoCodeOfferData(GURL(kTestUrl)));
  const url::Origin test_origin = MakeOrigin(kTestUrl);
  ASSERT_TRUE(ineligible_payments_data_manager
                  .GetActiveAutofillPromoCodeOffersForOrigin(test_origin)
                  .empty());

  AutofillOfferManager offer_manager(&ineligible_payments_data_manager);
  EXPECT_THAT(offer_manager.GetOfferForOrigin(test_origin), IsNull());
}

// Verify that no origin is eligible when Wallet import is disabled, matching
// the eligibility used for promo code suggestions.
TEST_F(AutofillOfferManagerTest, WalletImportDisabled_OriginNotEligible) {
  payments_data_manager().AddAutofillOfferData(
      test::GetPromoCodeOfferData(GURL(kTestUrl)));
  payments_data_manager().SetAutofillWalletImportEnabled(false);

  EXPECT_THAT(autofill_offer_manager_->GetOfferForOrigin(MakeOrigin(kTestUrl)),
              IsNull());
}

}  // namespace autofill
