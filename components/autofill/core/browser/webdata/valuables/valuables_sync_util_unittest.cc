// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/webdata/valuables/valuables_sync_util.h"

#include <ranges>

#include "base/strings/utf_string_conversions.h"
#include "components/autofill/core/browser/test_utils/entity_data_test_util.h"
#include "components/autofill/core/browser/webdata/valuables/valuables_sync_test_util.h"
#include "components/sync/protocol/autofill_valuable_specifics.pb.h"
#include "components/sync/protocol/entity_data.h"
#include "components/sync/test/unknown_field_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace autofill {
namespace {

using syncer::test::AddUnknownFieldToProto;
using syncer::test::HasUnknownField;

constexpr char kId1[] = "1";
}  // namespace

TEST(LoyaltyCardSyncUtilTest, CreateEntityDataFromLoyaltyCard) {
  LoyaltyCard card = TestLoyaltyCard();
  std::unique_ptr<syncer::EntityData> entity_data =
      CreateEntityDataFromLoyaltyCard(card, /*base_specifics=*/{});

  sync_pb::AutofillValuableSpecifics specifics =
      entity_data->specifics.autofill_valuable();

  EXPECT_TRUE(entity_data->specifics.has_autofill_valuable());
  EXPECT_EQ(card.id().value(), specifics.id());
  EXPECT_EQ(card.merchant_name(), specifics.loyalty_card().merchant_name());
  EXPECT_EQ(card.program_name(), specifics.loyalty_card().program_name());
  EXPECT_EQ(card.program_logo(), specifics.loyalty_card().program_logo());
  EXPECT_EQ(card.loyalty_card_number(),
            specifics.loyalty_card().loyalty_card_number());
  ASSERT_EQ(card.merchant_domains().size(),
            (size_t)specifics.loyalty_card().merchant_domains().size());
  for (auto [merchant_domain, loyalty_card_domain] :
       std::views::zip(card.merchant_domains(),
                       specifics.loyalty_card().merchant_domains())) {
    EXPECT_EQ(merchant_domain, loyalty_card_domain);
  }
}

TEST(LoyaltyCardSyncUtilTest, CreateSpecificsFromLoyaltyCard) {
  LoyaltyCard card = TestLoyaltyCard();
  sync_pb::AutofillValuableSpecifics specifics =
      CreateSpecificsFromLoyaltyCard(card, /*base_specifics=*/{});

  EXPECT_EQ(card.id().value(), specifics.id());
  EXPECT_EQ(card.merchant_name(), specifics.loyalty_card().merchant_name());
  EXPECT_EQ(card.program_name(), specifics.loyalty_card().program_name());
  EXPECT_EQ(card.program_logo(), specifics.loyalty_card().program_logo());
  EXPECT_EQ(card.loyalty_card_number(),
            specifics.loyalty_card().loyalty_card_number());
  ASSERT_EQ(card.merchant_domains().size(),
            (size_t)specifics.loyalty_card().merchant_domains().size());
  for (size_t i = 0; i < card.merchant_domains().size(); ++i) {
    EXPECT_EQ(card.merchant_domains()[i],
              specifics.loyalty_card().merchant_domains(i));
  }
}

TEST(LoyaltyCardSyncUtilTest,
     CreateSpecificsFromLoyaltyCard_MergesBaseSpecifics) {
  sync_pb::AutofillValuableSpecifics base_specifics;
  AddUnknownFieldToProto(base_specifics, "unknown_field");

  LoyaltyCard card = TestLoyaltyCard();
  sync_pb::AutofillValuableSpecifics specifics =
      CreateSpecificsFromLoyaltyCard(card, base_specifics);

  EXPECT_EQ(card.merchant_name(), specifics.loyalty_card().merchant_name());
  EXPECT_THAT(specifics, HasUnknownField("unknown_field"));
}

TEST(LoyaltyCardSyncUtilTest, CreateAutofillLoyaltyCardFromSpecifics) {
  EXPECT_EQ(TestLoyaltyCard(), CreateAutofillLoyaltyCardFromSpecifics(
                                   TestLoyaltyCardSpecifics(kId1)));
}

// Tests that a valid Wallet pass view URL is converted in both directions.
TEST(LoyaltyCardSyncUtilTest, PassViewUrl_RoundTrip) {
  const GURL kPassViewUrl("https://pay.google.com/gp/v/valuable/1");
  sync_pb::AutofillValuableSpecifics specifics = TestLoyaltyCardSpecifics(kId1);
  specifics.set_pass_view_url(kPassViewUrl.spec());

  LoyaltyCard card = CreateAutofillLoyaltyCardFromSpecifics(specifics);
  EXPECT_EQ(card.pass_view_url(), kPassViewUrl);
  EXPECT_EQ(CreateSpecificsFromLoyaltyCard(card, /*base_specifics=*/{})
                .pass_view_url(),
            kPassViewUrl.spec());
}

// Tests that invalid or non-Google pass view URLs are dropped without
// rejecting the loyalty card.
TEST(LoyaltyCardSyncUtilTest, PassViewUrl_InvalidUrlsAreDropped) {
  for (const char* url : {"not a url", "http://pay.google.com/gp/v/valuable/1",
                          "https://example.com/pass"}) {
    SCOPED_TRACE(url);
    sync_pb::AutofillValuableSpecifics specifics =
        TestLoyaltyCardSpecifics(kId1);
    specifics.set_pass_view_url(url);
    LoyaltyCard card = CreateAutofillLoyaltyCardFromSpecifics(specifics);
    EXPECT_TRUE(card.pass_view_url().is_empty());
    EXPECT_EQ(card, TestLoyaltyCard());
  }
}

// Tests that a pass view URL from `base_specifics` is cleared if the loyalty
// card has none, so that invalid URLs do not stay around.
TEST(LoyaltyCardSyncUtilTest, PassViewUrl_OverwritesBaseSpecifics) {
  sync_pb::AutofillValuableSpecifics base_specifics;
  base_specifics.set_pass_view_url("https://example.com/pass");
  EXPECT_EQ(CreateSpecificsFromLoyaltyCard(TestLoyaltyCard(), base_specifics)
                .pass_view_url(),
            "");
}

TEST(LoyaltyCardSyncUtilTest, TrimAutofillValuableSpecificsDataForCaching) {
  EXPECT_EQ(TrimAutofillValuableSpecificsDataForCaching(
                TestLoyaltyCardSpecifics(kId1))
                .ByteSizeLong(),
            0u);
}

TEST(VehicleRegistrationSyncUtilTest,
     TrimAutofillValuableSpecificsDataForCaching) {
  sync_pb::AutofillValuableSpecifics specifics;
  specifics.set_id("some_id");
  specifics.set_is_editable(true);
  specifics.mutable_vehicle_registration()->set_vehicle_make("Ford");
  specifics.mutable_vehicle_registration()->set_vehicle_model("Fiesta");
  specifics.mutable_vehicle_registration()->set_vehicle_year("2018");
  specifics.mutable_vehicle_registration()->set_vehicle_identification_number(
      "VIN123");
  specifics.mutable_vehicle_registration()->set_vehicle_license_plate("ABC123");
  specifics.mutable_vehicle_registration()->set_license_plate_region("CA");
  specifics.mutable_vehicle_registration()->set_license_plate_country("US");
  specifics.mutable_vehicle_registration()->set_owner_name("John Doe");

  EXPECT_EQ(
      TrimAutofillValuableSpecificsDataForCaching(specifics).ByteSizeLong(),
      0u);
}

TEST(FlightReservationSyncUtilTest,
     TrimAutofillValuableSpecificsDataForCaching) {
  sync_pb::AutofillValuableSpecifics specifics;
  specifics.set_id("some_id");
  specifics.set_is_editable(true);
  specifics.mutable_flight_reservation()->set_flight_number("BA249");
  specifics.mutable_flight_reservation()->set_flight_ticket_number("12345");
  specifics.mutable_flight_reservation()->set_flight_confirmation_code(
      "ABCDEF");
  specifics.mutable_flight_reservation()->set_passenger_name("Jane Doe");
  specifics.mutable_flight_reservation()->set_departure_airport("LHR");
  specifics.mutable_flight_reservation()->set_arrival_airport("AMS");
  specifics.mutable_flight_reservation()->set_departure_date_unix_epoch_micros(
      123456789);
  specifics.mutable_flight_reservation()->set_arrival_date_unix_epoch_micros(
      987654321);
  specifics.mutable_flight_reservation()->set_airline_logo("logo_url");
  specifics.mutable_flight_reservation()->set_carrier_code("BA");
  specifics.mutable_flight_reservation()
      ->set_departure_airport_utc_offset_seconds(123456789);
  specifics.mutable_flight_reservation()
      ->set_arrival_airport_utc_offset_seconds(987654321);

  EXPECT_EQ(
      TrimAutofillValuableSpecificsDataForCaching(specifics).ByteSizeLong(),
      0u);
}

TEST(OfferSyncUtilTest, TrimAutofillValuableSpecificsDataForCaching) {
  sync_pb::AutofillValuableSpecifics specifics;
  specifics.set_id("some_id");
  specifics.set_is_editable(true);
  specifics.mutable_offer()->set_issuer_name("Safeway");
  specifics.mutable_offer()->set_provider_name("coupon.com");
  specifics.mutable_offer()->set_offer_short_title("50% off");
  specifics.mutable_offer()->set_expiration_time_unix_epoch_micros(123456789);
  specifics.mutable_offer()->set_offer_code("12345");
  specifics.mutable_offer()->set_offer_title_image_url(
      "https://image.com/logo.png");
  specifics.mutable_offer()->add_issuer_domains("safeway.com");
  specifics.mutable_offer()->set_description("50% off your next purchase");
  specifics.mutable_offer()->set_issue_time_unix_epoch_micros(12345678);
  specifics.set_pass_view_url("https://safeway.com/offer-details");

  EXPECT_EQ(
      TrimAutofillValuableSpecificsDataForCaching(specifics).ByteSizeLong(),
      0u);
}

TEST(OfferSyncUtilTest, CreateOfferDataFromValuableSpecifics) {
  sync_pb::AutofillValuableSpecifics specifics;
  specifics.set_id("999");
  specifics.set_is_editable(true);
  specifics.mutable_offer()->set_issuer_name("Safeway");
  specifics.mutable_offer()->set_provider_name("coupon.com");
  specifics.mutable_offer()->set_offer_short_title("50% off");
  specifics.mutable_offer()->set_expiration_time_unix_epoch_micros(123456789);
  specifics.mutable_offer()->set_offer_code("SAFEWAY50");
  specifics.mutable_offer()->set_offer_title_image_url(
      "https://image.com/logo.png");
  specifics.mutable_offer()->add_issuer_domains("https://safeway.com");
  specifics.mutable_offer()->set_description("50% off your next purchase");
  specifics.mutable_offer()->set_issue_time_unix_epoch_micros(12345678);
  specifics.set_pass_view_url("https://safeway.com/offer-details");

  AutofillOfferData offer = CreateOfferDataFromValuableSpecifics(specifics);
  EXPECT_EQ("999", offer.offer_id());
  EXPECT_EQ(base::Time::UnixEpoch() + base::Microseconds(123456789),
            offer.expiry());
  EXPECT_EQ(base::Time::UnixEpoch() + base::Microseconds(12345678),
            offer.issue_time());
  EXPECT_EQ("SAFEWAY50", offer.promo_code());
  EXPECT_EQ("50% off your next purchase",
            offer.display_strings().value_prop_text);
  EXPECT_EQ("50% off", offer.offer_short_title());
  EXPECT_EQ("Safeway", offer.issuer_name());
  EXPECT_EQ(GURL("https://safeway.com/offer-details"),
            offer.offer_details_url());
  EXPECT_THAT(offer.merchant_origins(),
              testing::ElementsAre(GURL("https://safeway.com")));
}

// The issue time is optional. If it is missing or not positive, the offer's
// issue time is left null, i.e. unknown.
TEST(OfferSyncUtilTest, CreateOfferDataFromValuableSpecifics_NoIssueTime) {
  sync_pb::AutofillValuableSpecifics specifics = TestOfferSpecifics("999");
  specifics.mutable_offer()->clear_issue_time_unix_epoch_micros();
  EXPECT_TRUE(
      CreateOfferDataFromValuableSpecifics(specifics).issue_time().is_null());

  specifics.mutable_offer()->set_issue_time_unix_epoch_micros(-1);
  EXPECT_TRUE(
      CreateOfferDataFromValuableSpecifics(specifics).issue_time().is_null());
}

TEST(OfferSyncUtilTest, CreateEntityDataFromOfferData) {
  const AutofillOfferData offer =
      CreateOfferDataFromValuableSpecifics(TestOfferSpecifics(kId1));
  std::unique_ptr<syncer::EntityData> entity_data =
      CreateEntityDataFromOfferData(offer, /*base_specifics=*/{});

  ASSERT_TRUE(entity_data->specifics.has_autofill_valuable());
  EXPECT_EQ(kId1, entity_data->name);
  EXPECT_EQ(offer, CreateOfferDataFromValuableSpecifics(
                       entity_data->specifics.autofill_valuable()));
}

TEST(OfferSyncUtilTest, CreateSpecificsFromOfferData) {
  const AutofillOfferData offer =
      CreateOfferDataFromValuableSpecifics(TestOfferSpecifics(kId1));
  const sync_pb::AutofillValuableSpecifics specifics =
      CreateSpecificsFromOfferData(offer, /*base_specifics=*/{});

  EXPECT_EQ(kId1, specifics.id());
  EXPECT_EQ("https://pay.google.com/gp/v/valuable/1",
            specifics.pass_view_url());
  EXPECT_EQ("SAFEWAY50", specifics.offer().offer_code());
  EXPECT_EQ("50% off", specifics.offer().offer_short_title());
  EXPECT_EQ("Safeway", specifics.offer().issuer_name());
  EXPECT_EQ("50% off your next purchase", specifics.offer().description());
  EXPECT_EQ(kTestOfferExpirationTimeUnixEpochMicros,
            specifics.offer().expiration_time_unix_epoch_micros());
  EXPECT_EQ(12345678, specifics.offer().issue_time_unix_epoch_micros());
  EXPECT_THAT(specifics.offer().issuer_domains(),
              testing::ElementsAre("https://safeway.com/"));
}

TEST(OfferSyncUtilTest, CreateSpecificsFromOfferData_MergesBaseSpecifics) {
  sync_pb::AutofillValuableSpecifics base_specifics;
  AddUnknownFieldToProto(base_specifics, "unknown_field");

  const AutofillOfferData offer =
      CreateOfferDataFromValuableSpecifics(TestOfferSpecifics(kId1));
  const sync_pb::AutofillValuableSpecifics specifics =
      CreateSpecificsFromOfferData(offer, base_specifics);

  EXPECT_EQ("SAFEWAY50", specifics.offer().offer_code());
  EXPECT_THAT(specifics, HasUnknownField("unknown_field"));
}

TEST(ValuableMetadataSyncUtilTest, CreateEntityDataFromValuableMetadata) {
  ValuableMetadata metadata = TestValuableMetadata();
  std::unique_ptr<syncer::EntityData> entity_data =
      CreateEntityDataFromValuableMetadata(
          metadata, sync_pb::AutofillValuableMetadataSpecifics::LOYALTY_CARD,
          /*base_specifics=*/{});

  sync_pb::AutofillValuableMetadataSpecifics specifics =
      entity_data->specifics.autofill_valuable_metadata();

  ASSERT_TRUE(entity_data->specifics.has_autofill_valuable_metadata());
  EXPECT_EQ(metadata.valuable_id.value(), specifics.valuable_id());
  EXPECT_EQ(metadata.use_date.ToDeltaSinceWindowsEpoch().InMicroseconds(),
            specifics.last_used_date_unix_epoch_micros());
  EXPECT_EQ(metadata.use_count, specifics.use_count());
  EXPECT_EQ(specifics.pass_type(),
            sync_pb::AutofillValuableMetadataSpecifics::LOYALTY_CARD);
}

TEST(ValuableMetadataSyncUtilTest, CreateSpecificsFromValuableMetadata) {
  ValuableMetadata metadata = TestValuableMetadata();
  sync_pb::AutofillValuableMetadataSpecifics specifics =
      CreateSpecificsFromValuableMetadata(
          metadata, sync_pb::AutofillValuableMetadataSpecifics::LOYALTY_CARD,
          /*base_specifics=*/{});

  EXPECT_EQ(metadata.valuable_id.value(), specifics.valuable_id());
  EXPECT_EQ(metadata.use_date.ToDeltaSinceWindowsEpoch().InMicroseconds(),
            specifics.last_used_date_unix_epoch_micros());
  EXPECT_EQ(metadata.use_count, specifics.use_count());
  EXPECT_EQ(specifics.pass_type(),
            sync_pb::AutofillValuableMetadataSpecifics::LOYALTY_CARD);
}

TEST(ValuableMetadataSyncUtilTest,
     CreateSpecificsFromValuableMetadata_MergesBaseSpecifics) {
  sync_pb::AutofillValuableMetadataSpecifics base_specifics;
  AddUnknownFieldToProto(base_specifics, "unknown_field");

  ValuableMetadata metadata = TestValuableMetadata();
  sync_pb::AutofillValuableMetadataSpecifics specifics =
      CreateSpecificsFromValuableMetadata(
          metadata, sync_pb::AutofillValuableMetadataSpecifics::LOYALTY_CARD,
          base_specifics);

  EXPECT_EQ(metadata.valuable_id.value(), specifics.valuable_id());
  EXPECT_THAT(specifics, HasUnknownField("unknown_field"));
}

TEST(ValuableMetadataSyncUtilTest,
     TrimAutofillValuableMetadataSpecificsDataForCaching) {
  EXPECT_EQ(TrimAutofillValuableMetadataSpecificsDataForCaching(
                TestValuableMetadataSpecifics(kId1))
                .ByteSizeLong(),
            0u);
}

}  // namespace autofill
