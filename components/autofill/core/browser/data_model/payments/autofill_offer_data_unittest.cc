// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/data_model/payments/autofill_offer_data.h"

#include <string_view>

#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace autofill {
namespace {

url::Origin MakeOrigin(std::string_view url) {
  return url::Origin::Create(GURL(url));
}

TEST(AutofillOfferDataTest, IsEligibleForOrigin_MatchesSameDomain) {
  AutofillOfferData offer = test::GetPromoCodeOfferData(
      GURL("https://example.com/"), /*is_expired=*/false, "offer");

  EXPECT_TRUE(offer.IsEligibleForOrigin(MakeOrigin("https://example.com/")));
  EXPECT_TRUE(offer.IsEligibleForOrigin(
      MakeOrigin("https://example.com/shop?item=1#top")));
  EXPECT_TRUE(offer.IsEligibleForOrigin(MakeOrigin("http://example.com/")));
  EXPECT_TRUE(
      offer.IsEligibleForOrigin(MakeOrigin("https://www.example.com/")));
  EXPECT_TRUE(
      offer.IsEligibleForOrigin(MakeOrigin("https://store.example.com/shop")));
  EXPECT_TRUE(
      offer.IsEligibleForOrigin(MakeOrigin("https://a.b.example.com/")));
  EXPECT_TRUE(offer.IsEligibleForOrigin(MakeOrigin(
      "blob:https://example.com/550e8400-e29b-41d4-a716-446655440000")));

  EXPECT_FALSE(
      offer.IsEligibleForOrigin(MakeOrigin("https://notexample.com/")));
  EXPECT_FALSE(
      offer.IsEligibleForOrigin(MakeOrigin("https://example.com.evil.com/")));
  EXPECT_FALSE(offer.IsEligibleForOrigin(MakeOrigin("https://example.org/")));
}

TEST(AutofillOfferDataTest,
     IsEligibleForOrigin_SubdomainMatchesParentAndSiblings) {
  AutofillOfferData offer = test::GetPromoCodeOfferData(
      GURL("https://store.example.com/"), /*is_expired=*/false, "offer");

  EXPECT_TRUE(
      offer.IsEligibleForOrigin(MakeOrigin("https://store.example.com/shop")));
  EXPECT_TRUE(offer.IsEligibleForOrigin(MakeOrigin("https://example.com/")));
  EXPECT_TRUE(
      offer.IsEligibleForOrigin(MakeOrigin("https://www.example.com/")));
  EXPECT_FALSE(
      offer.IsEligibleForOrigin(MakeOrigin("https://notexample.com/")));
}

TEST(AutofillOfferDataTest, IsEligibleForOrigin_RejectsOpaqueAndFileOrigins) {
  AutofillOfferData offer = test::GetPromoCodeOfferData(
      GURL("https://www.example.com/"), /*is_expired=*/false, "offer");

  const url::Origin example_origin = MakeOrigin("https://www.example.com/shop");
  EXPECT_FALSE(
      offer.IsEligibleForOrigin(example_origin.DeriveNewOpaqueOrigin()));
  EXPECT_FALSE(offer.IsEligibleForOrigin(url::Origin()));
  EXPECT_FALSE(offer.IsEligibleForOrigin(
      MakeOrigin("file://www.example.com/shop.html")));
  EXPECT_FALSE(offer.IsEligibleForOrigin(
      MakeOrigin("blob:null/550e8400-e29b-41d4-a716-446655440000")));
}

TEST(AutofillOfferDataTest, IsEligibleForOrigin_EmptyMerchantOrigins) {
  AutofillOfferData offer = test::GetPromoCodeOfferData(
      GURL("https://www.example.com/"), /*is_expired=*/false, "offer");
  offer.SetMerchantOriginForTesting({});

  EXPECT_FALSE(
      offer.IsEligibleForOrigin(MakeOrigin("https://www.example.com/")));
}

}  // namespace
}  // namespace autofill
