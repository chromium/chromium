// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/data_model/valuables/loyalty_card.h"

#include <stdint.h>

#include <string_view>

#include "base/time/time.h"
#include "components/autofill/core/browser/data_model/valuables/valuable_types.h"
#include "components/autofill/core/browser/test_utils/valuables_data_test_util.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace autofill {

namespace {

url::Origin MakeOrigin(std::string_view url) {
  return url::Origin::Create(GURL(url));
}

TEST(LoyaltyCardTest, IsValid) {
  LoyaltyCard card = test::CreateLoyaltyCard();
  EXPECT_TRUE(card.IsValid());

  card.set_id(ValuableId(""));
  EXPECT_FALSE(card.IsValid());
  card.set_id(ValuableId("123"));
  EXPECT_TRUE(card.IsValid());

  card.set_loyalty_card_number("");
  EXPECT_FALSE(card.IsValid());
  card.set_loyalty_card_number("123456");
  EXPECT_TRUE(card.IsValid());

  card.set_merchant_name("");
  EXPECT_FALSE(card.IsValid());
  card.set_merchant_name("Merchant");
  EXPECT_TRUE(card.IsValid());

  card.set_program_logo(GURL("http:://google.com"));
  EXPECT_FALSE(card.IsValid());
}

TEST(LoyaltyCardTest, GetAffiliationCategory) {
  LoyaltyCard card = test::CreateLoyaltyCard();
  card.set_merchant_domains({GURL("https://merchant.com")});

  const url::Origin merchant_origin = MakeOrigin("https://merchant.com");
  EXPECT_EQ(card.GetAffiliationCategory(merchant_origin),
            LoyaltyCard::AffiliationCategory::kAffiliated);
  EXPECT_EQ(card.GetAffiliationCategory(MakeOrigin("https://sub.merchant.com")),
            LoyaltyCard::AffiliationCategory::kAffiliated);
  EXPECT_EQ(card.GetAffiliationCategory(MakeOrigin("http://merchant.com")),
            LoyaltyCard::AffiliationCategory::kAffiliated);
  EXPECT_EQ(
      card.GetAffiliationCategory(MakeOrigin(
          "blob:https://merchant.com/550e8400-e29b-41d4-a716-446655440000")),
      LoyaltyCard::AffiliationCategory::kAffiliated);
  EXPECT_EQ(card.GetAffiliationCategory(MakeOrigin("https://other.com")),
            LoyaltyCard::AffiliationCategory::kNonAffiliated);
  EXPECT_EQ(card.GetAffiliationCategory(url::Origin()),
            LoyaltyCard::AffiliationCategory::kNonAffiliated);
  EXPECT_EQ(
      card.GetAffiliationCategory(merchant_origin.DeriveNewOpaqueOrigin()),
      LoyaltyCard::AffiliationCategory::kNonAffiliated);
  EXPECT_EQ(
      card.GetAffiliationCategory(MakeOrigin("file://merchant.com/page.html")),
      LoyaltyCard::AffiliationCategory::kNonAffiliated);
  EXPECT_EQ(card.GetAffiliationCategory(
                MakeOrigin("blob:null/550e8400-e29b-41d4-a716-446655440000")),
            LoyaltyCard::AffiliationCategory::kNonAffiliated);
}

TEST(LoyaltyCardTest, Equality) {
  LoyaltyCard card1 = test::CreateLoyaltyCard();

  EXPECT_EQ(card1, test::CreateLoyaltyCard());
  EXPECT_NE(card1, test::CreateLoyaltyCard2());
}

TEST(LoyaltyCardTest, RecordLoyaltyCardUsed) {
  LoyaltyCard card = test::CreateLoyaltyCard();
  int64_t initial_count = card.use_count();

  base::Time time = base::Time::Now();
  card.RecordLoyaltyCardUsed(time);

  EXPECT_EQ(card.use_count(), initial_count + 1);
  EXPECT_EQ(card.use_date(), time);
}

}  // namespace

}  // namespace autofill
