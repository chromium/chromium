// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/data_model/autofill_ai/entity_instance.h"

#include <string_view>

#include "base/i18n/language_tag.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/gtest_util.h"
#include "base/test/with_feature_override.h"
#include "base/time/time.h"
#include "base/types/optional_ref.h"
#include "base/uuid.h"
#include "components/autofill/core/browser/autofill_field.h"
#include "components/autofill/core/browser/autofill_format_string.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_structured_address_component.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_instance_test_api.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_type.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_type_names.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/proto/server.pb.h"
#include "components/autofill/core/browser/test_utils/entity_data_test_util.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/personal_context/proto/features/at_memory.pb.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace autofill {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::Property;
using ::testing::SizeIs;

using enum AttributeTypeName;

constexpr base::i18n::LanguageTag kAppLocaleUS =
    base::i18n::GetKnownLanguageTag("en-US");
constexpr base::i18n::LanguageTag kUndLocale =
    base::i18n::GetKnownLanguageTag("und");

struct GetInfoParams {
  base::i18n::LanguageTag app_locale = kUndLocale;
  std::optional<AutofillFormatString> format_string;
};

std::u16string GetInfo(const AttributeInstance& a,
                       FieldType field_type,
                       GetInfoParams params = {}) {
  return a.GetInfo(field_type, params.app_locale, params.format_string);
}

class AutofillEntityInstanceTest : public testing::Test {
 public:
  AutofillEntityInstanceTest() = default;
};

class AutofillEntityInstanceWalletPrivatePassesTest
    : public base::test::WithFeatureOverride,
      public testing::Test {
 public:
  AutofillEntityInstanceWalletPrivatePassesTest()
      : base::test::WithFeatureOverride(
            features::kAutofillAiWalletPrivatePasses) {}
};

class AutofillEntityInstanceAmbientAutofillTest
    : public base::test::WithFeatureOverride,
      public testing::Test {
 public:
  AutofillEntityInstanceAmbientAutofillTest()
      : base::test::WithFeatureOverride(features::kAutofillAmbientAutofill) {}
};

TEST_F(AutofillEntityInstanceTest, MaskedAttribute) {
  AttributeInstance attribute((AttributeType(kPassportNumber)));
  EXPECT_FALSE(attribute.masked());

  test_api(attribute).mark_as_masked();
  EXPECT_TRUE(attribute.masked());
}

TEST_F(AutofillEntityInstanceTest, MaskedEntityWithMaskedAttributes) {
  AttributeInstance attribute((AttributeType(kPassportNumber)));
  ASSERT_TRUE(attribute.type().is_obfuscated());
  test_api(attribute).mark_as_masked();

  EntityInstance entity = test::GetEntityInstance(
      {attribute}, {.record_type = EntityInstance::RecordType::kServerWallet});
  EXPECT_TRUE(entity.IsMaskedEntity());
  EXPECT_FALSE(entity.IsUnmaskedEntity());

  // Local entities must never have masked attributes.
  EntityInstance invalid_entity = test::GetEntityInstance(
      {attribute}, {.record_type = EntityInstance::RecordType::kLocal});
  EXPECT_CHECK_DEATH(invalid_entity.IsMaskedEntity());
}

TEST_F(AutofillEntityInstanceTest, MaskedPersonalContextEntity) {
  AttributeInstance attribute((AttributeType(kPassportNumber)));
  ASSERT_TRUE(attribute.type().is_obfuscated());
  test_api(attribute).mark_as_masked();

  EntityInstance entity = test::GetEntityInstance(
      {attribute},
      {.record_type = EntityInstance::RecordType::kPersonalContext});
  EXPECT_TRUE(entity.IsMaskedEntity());
  EXPECT_FALSE(entity.IsUnmaskedEntity());
}

TEST_F(AutofillEntityInstanceTest, PersonalContextSource) {
  using Source = EntityInstance::PersonalContextRecordTypePayload::Source;
  using GmailSourceMetadata =
      EntityInstance::PersonalContextRecordTypePayload::GmailSourceMetadata;
  using PhotosSourceMetadata =
      EntityInstance::PersonalContextRecordTypePayload::PhotosSourceMetadata;

  base::Time kTestTime = base::Time::FromSecondsSinceUnixEpoch(1700000000);
  Source gmail_source{
      .url = GURL("https://mail.google.com"),
      .metadata = GmailSourceMetadata{.title = "Flight confirmation"},
  };
  EXPECT_EQ(gmail_source.type(), Source::Type::kGmail);
  EXPECT_EQ(std::get<GmailSourceMetadata>(gmail_source.metadata).title,
            "Flight confirmation");

  Source photos_source{
      .url = GURL("https://photos.google.com"),
      .metadata = PhotosSourceMetadata{.timestamp = kTestTime},
  };
  EXPECT_EQ(photos_source.type(), Source::Type::kPhotos);
  EXPECT_EQ(std::get<PhotosSourceMetadata>(photos_source.metadata).timestamp,
            kTestTime);
}

TEST_F(AutofillEntityInstanceTest, NeitherMaskedNorUnmaskedEntity) {
  AttributeInstance attribute((AttributeType(kPassportNumber)));
  ASSERT_TRUE(attribute.type().is_obfuscated());

  EntityInstance entity = test::GetEntityInstance(
      {attribute}, {.record_type = EntityInstance::RecordType::kLocal});
  EXPECT_FALSE(entity.IsMaskedEntity());
  EXPECT_FALSE(entity.IsUnmaskedEntity());
}

TEST_F(AutofillEntityInstanceTest, ServerEntityWithoutObfuscatedAttributes) {
  AttributeInstance attribute((AttributeType(kPassportName)));
  ASSERT_FALSE(attribute.type().is_obfuscated());

  EntityInstance entity = test::GetEntityInstance(
      {attribute}, {.record_type = EntityInstance::RecordType::kServerWallet});
  EXPECT_FALSE(entity.IsMaskedEntity());
  EXPECT_FALSE(entity.IsUnmaskedEntity());
}

TEST_F(AutofillEntityInstanceTest, ServerEntityWithUnmaskedAttributes) {
  AttributeInstance attribute((AttributeType(kPassportNumber)));
  ASSERT_TRUE(attribute.type().is_obfuscated());

  EntityInstance entity = test::GetEntityInstance(
      {attribute}, {.record_type = EntityInstance::RecordType::kServerWallet});
  EXPECT_FALSE(entity.IsMaskedEntity());
  EXPECT_TRUE(entity.IsUnmaskedEntity());
}

TEST_F(AutofillEntityInstanceTest, CopyWithNewRecordTypeSetsWalletPayload) {
  EntityInstance local_entity = test::GetPassportEntityInstance(
      {.record_type = EntityInstance::RecordType::kLocal});

  // Converting kLocal to kServerWallet initializes an empty
  // WalletRecordTypePayload.
  EntityInstance converted_wallet_entity = local_entity.CopyWithNewRecordType(
      EntityInstance::RecordType::kServerWallet);
  const EntityInstance::WalletRecordTypePayload* converted_payload =
      std::get_if<EntityInstance::WalletRecordTypePayload>(
          &converted_wallet_entity.record_type_data());
  ASSERT_NE(converted_payload, nullptr);
  EXPECT_EQ(converted_payload->management_url, GURL());
}

TEST_F(AutofillEntityInstanceTest,
       CopyWithNewRecordTypeSameTypeCopiesThePayload) {
  const GURL kWalletUrl("https://wallet.google.com/synthetic_pass?id=fake123");
  EntityInstance wallet_entity = test::GetPassportEntityInstance(
      {.record_type = EntityInstance::WalletRecordTypePayload{.management_url =
                                                                  kWalletUrl}});

  EntityInstance converted_wallet_entity = wallet_entity.CopyWithNewRecordType(
      EntityInstance::RecordType::kServerWallet);
  const EntityInstance::WalletRecordTypePayload* converted_payload =
      std::get_if<EntityInstance::WalletRecordTypePayload>(
          &converted_wallet_entity.record_type_data());
  ASSERT_NE(converted_payload, nullptr);
  EXPECT_EQ(converted_payload->management_url, kWalletUrl);
}

TEST_F(AutofillEntityInstanceTest, Attributes) {
  const char16_t kName[] = u"Pippi";
  EntityInstance pp =
      test::GetPassportEntityInstance({.name = kName, .number = nullptr});
  EXPECT_THAT(pp.attributes(), SizeIs(4u));
  EXPECT_THAT(pp.type().attributes(), SizeIs(5u));
  EXPECT_FALSE(pp.attribute(AttributeType(kPassportNumber)));
  {
    base::optional_ref<const AttributeInstance> a =
        pp.attribute(AttributeType(kPassportName));
    ASSERT_TRUE(a);
    EXPECT_THAT(a->type(), AttributeType(kPassportName));
    EXPECT_EQ(GetInfo(*a, NAME_FULL), kName);
  }
}

// Tests that AttributeInstance::GetInfo() returns the value for the specified
// subtype (as per AttributeType::field_subtypes()) and defaults to the overall
// type (AttributeType::field_type()).
TEST_F(AutofillEntityInstanceTest, Attributes_NormalizedType) {
  AttributeInstance passport_name((AttributeType(kPassportName)));
  passport_name.SetInfo(NAME_FULL, u"John Doe",
                        /*app_locale=*/kUndLocale,
                        /*format_string=*/std::nullopt,
                        VerificationStatus::kObserved);
  passport_name.FinalizeInfo();

  AttributeInstance passport_number((AttributeType(kPassportNumber)));
  passport_number.SetInfo(PASSPORT_NUMBER, u"LR0123456",
                          /*app_locale=*/kUndLocale,
                          /*format_string=*/std::nullopt,
                          VerificationStatus::kObserved);

  EXPECT_EQ(GetInfo(passport_name, NAME_FULL), u"John Doe");
  EXPECT_EQ(GetInfo(passport_name, NAME_FIRST), u"John");
  EXPECT_EQ(GetInfo(passport_name, NAME_LAST), u"Doe");
  EXPECT_EQ(GetInfo(passport_name, ADDRESS_HOME_STREET_NAME), u"John Doe");
  EXPECT_EQ(GetInfo(passport_name, UNKNOWN_TYPE), u"John Doe");

  EXPECT_EQ(GetInfo(passport_number, PASSPORT_NUMBER), u"LR0123456");
  EXPECT_EQ(GetInfo(passport_number, ADDRESS_HOME_STREET_NAME), u"LR0123456");
  EXPECT_EQ(GetInfo(passport_number, UNKNOWN_TYPE), u"LR0123456");
}

// Tests that AttributeInstance localizes the country name.
TEST_F(AutofillEntityInstanceTest, Attributes_CountryLocalization) {
  AttributeInstance passport_country((AttributeType(kPassportCountry)));
  passport_country.SetInfo(PASSPORT_ISSUING_COUNTRY, u"SE",
                           /*app_locale=*/kUndLocale,
                           /*format_string=*/std::nullopt,
                           VerificationStatus::kObserved);

  EXPECT_EQ(GetInfo(passport_country, PASSPORT_ISSUING_COUNTRY,
                    {.app_locale = kAppLocaleUS}),
            u"Sweden");
  EXPECT_EQ(GetInfo(passport_country, ADDRESS_HOME_COUNTRY,
                    {.app_locale = kAppLocaleUS}),
            u"Sweden");
  EXPECT_EQ(
      GetInfo(passport_country, UNKNOWN_TYPE, {.app_locale = kAppLocaleUS}),
      u"Sweden");

  EXPECT_EQ(GetInfo(passport_country, PASSPORT_ISSUING_COUNTRY,
                    {.app_locale = base::i18n::GetKnownLanguageTag("de-DE")}),
            u"Schweden");
  EXPECT_EQ(GetInfo(passport_country, ADDRESS_HOME_COUNTRY,
                    {.app_locale = base::i18n::GetKnownLanguageTag("de-DE")}),
            u"Schweden");
  EXPECT_EQ(GetInfo(passport_country, UNKNOWN_TYPE,
                    {.app_locale = base::i18n::GetKnownLanguageTag("de-DE")}),
            u"Schweden");
}

// Tests that AttributeInstance appropriately manages structured names.
TEST_F(AutofillEntityInstanceTest, Attributes_StructuredName) {
  AttributeInstance passport_name((AttributeType(kPassportName)));
  passport_name.SetInfo(NAME_FULL, u"Some Name",
                        /*app_locale=*/kUndLocale,
                        /*format_string=*/std::nullopt,
                        VerificationStatus::kObserved);
  passport_name.FinalizeInfo();

  // The value propagated correctly.
  EXPECT_EQ(GetInfo(passport_name, NAME_FULL), u"Some Name");
  EXPECT_EQ(GetInfo(passport_name, NAME_FIRST), u"Some");
  EXPECT_EQ(GetInfo(passport_name, NAME_LAST), u"Name");
}

// Tests that AttributeInstance honors the affix formats (only) for
// identification numbers.
TEST_F(AutofillEntityInstanceTest, Attributes_IdentificationNumbers) {
  auto from_affix = [](std::u16string fs) {
    return AutofillFormatString(std::move(fs), FormatString_Type_AFFIX);
  };
  auto from_date = [](std::u16string fs) {
    return AutofillFormatString(std::move(fs), FormatString_Type_DATE);
  };
  auto from_flight_number = [](std::u16string fs) {
    return AutofillFormatString(std::move(fs), FormatString_Type_FLIGHT_NUMBER);
  };

  {
    AttributeInstance passport_number((AttributeType(kPassportNumber)));
    passport_number.SetInfo(PASSPORT_NUMBER, u"LR0123456",
                            /*app_locale=*/kUndLocale,
                            /*format_string=*/std::nullopt,
                            VerificationStatus::kObserved);
    EXPECT_EQ(GetInfo(passport_number, PASSPORT_NUMBER), u"LR0123456");
    EXPECT_EQ(GetInfo(passport_number, PASSPORT_NUMBER,
                      {.format_string = from_affix(u"0")}),
              u"LR0123456");
    EXPECT_EQ(GetInfo(passport_number, PASSPORT_NUMBER,
                      {.format_string = from_affix(u"4")}),
              u"LR01");
    EXPECT_EQ(GetInfo(passport_number, PASSPORT_NUMBER,
                      {.format_string = from_affix(u"-4")}),
              u"3456");
    // Incompatible format strings must be ignored.
    EXPECT_EQ(GetInfo(passport_number, PASSPORT_NUMBER,
                      {.format_string = from_date(u"DD/MM/YYYY")}),
              u"LR0123456");
    EXPECT_EQ(GetInfo(passport_number, PASSPORT_NUMBER,
                      {.format_string = from_flight_number(u"N")}),
              u"LR0123456");
  }

  {
    // A non-identification-number attribute must ignore the affix format
    // string.
    AttributeInstance vehicle_make((AttributeType(kVehicleMake)));
    vehicle_make.SetInfo(VEHICLE_MAKE, u"Mercedes", /*app_locale=*/kUndLocale,
                         /*format_string=*/std::nullopt,
                         VerificationStatus::kObserved);
    EXPECT_EQ(GetInfo(vehicle_make, VEHICLE_MAKE,
                      {.format_string = from_affix(u"-4")}),
              u"Mercedes");
    EXPECT_EQ(GetInfo(vehicle_make, PASSPORT_NUMBER,
                      {.format_string = from_affix(u"-4")}),
              u"Mercedes");
  }
}

// Tests that AttributeInstance appropriately manages dates.
TEST_F(AutofillEntityInstanceTest, Attributes_Date) {
  auto from_date = [](std::u16string fs) {
    return AutofillFormatString(std::move(fs), FormatString_Type_DATE);
  };
  auto from_affix = [](std::u16string fs) {
    return AutofillFormatString(std::move(fs), FormatString_Type_AFFIX);
  };
  auto from_flight_number = [](std::u16string fs) {
    return AutofillFormatString(std::move(fs), FormatString_Type_FLIGHT_NUMBER);
  };
  auto from_icu_date = [](std::u16string fs) {
    return AutofillFormatString(std::move(fs), FormatString_Type_ICU_DATE);
  };

  AttributeInstance passport_name((AttributeType(kPassportIssueDate)));
  passport_name.SetInfo(PASSPORT_ISSUE_DATE, u"2001-02-03",
                        /*app_locale=*/kUndLocale, from_date(u"YYYY-MM-DD"),
                        VerificationStatus::kNoStatus);

  EXPECT_EQ(GetInfo(passport_name, PASSPORT_ISSUE_DATE), u"2001-02-03");
  EXPECT_EQ(GetInfo(passport_name, PASSPORT_ISSUE_DATE,
                    {.format_string = from_date(u"DD/MM/YYYY")}),
            u"03/02/2001");
  EXPECT_EQ(GetInfo(passport_name, PASSPORT_ISSUE_DATE,
                    {.app_locale = kAppLocaleUS,
                     .format_string = from_icu_date(u"MMM d")}),
            u"Feb 3");
  // Incompatible format strings must be ignored and fall back to YYYY-MM-DD.
  EXPECT_EQ(GetInfo(passport_name, PASSPORT_ISSUE_DATE,
                    {.format_string = from_affix(u"-4")}),
            u"2001-02-03");
  EXPECT_EQ(GetInfo(passport_name, PASSPORT_ISSUE_DATE,
                    {.format_string = from_flight_number(u"N")}),
            u"2001-02-03");
}

// Tests that formatting flight numbers works correctly.
TEST_F(AutofillEntityInstanceTest, AttributesFlightFormat) {
  auto from_flight_number = [](std::u16string fs) {
    return AutofillFormatString(std::move(fs), FormatString_Type_FLIGHT_NUMBER);
  };
  auto from_affix = [](std::u16string fs) {
    return AutofillFormatString(std::move(fs), FormatString_Type_AFFIX);
  };
  auto from_date = [](std::u16string fs) {
    return AutofillFormatString(std::move(fs), FormatString_Type_DATE);
  };

  {
    AttributeInstance flight_number(
        (AttributeType(kFlightReservationFlightNumber)));
    flight_number.SetInfo(
        FLIGHT_RESERVATION_FLIGHT_NUMBER, u"LH89", /*app_locale=*/kUndLocale,
        /*format_string=*/std::nullopt, VerificationStatus::kNoStatus);
    EXPECT_EQ(GetInfo(flight_number, FLIGHT_RESERVATION_FLIGHT_NUMBER),
              u"LH89");
    EXPECT_EQ(GetInfo(flight_number, FLIGHT_RESERVATION_FLIGHT_NUMBER,
                      {.format_string = from_flight_number(u"A")}),
              u"LH");
    EXPECT_EQ(GetInfo(flight_number, FLIGHT_RESERVATION_FLIGHT_NUMBER,
                      {.format_string = from_flight_number(u"N")}),
              u"89");
    EXPECT_EQ(GetInfo(flight_number, FLIGHT_RESERVATION_FLIGHT_NUMBER,
                      {.format_string = from_flight_number(u"F")}),
              u"LH89");
    // Incompatible format strings must be ignored.
    EXPECT_EQ(GetInfo(flight_number, FLIGHT_RESERVATION_FLIGHT_NUMBER,
                      {.format_string = from_affix(u"-4")}),
              u"LH89");
    EXPECT_EQ(GetInfo(flight_number, FLIGHT_RESERVATION_FLIGHT_NUMBER,
                      {.format_string = from_date(u"DD/MM/YYYY")}),
              u"LH89");
  }

  {
    // A non-flight attribute must ignore the format string.
    AttributeInstance vehicle_make((AttributeType(kVehicleMake)));
    vehicle_make.SetInfo(VEHICLE_MAKE, u"Mercedes", /*app_locale=*/kUndLocale,
                         /*format_string=*/std::nullopt,
                         VerificationStatus::kObserved);
    EXPECT_EQ(GetInfo(vehicle_make, FLIGHT_RESERVATION_FLIGHT_NUMBER,
                      {.format_string = from_flight_number(u"A")}),
              u"Mercedes");
  }
}

// Tests that calling `SetInfo` with an ICU date format string causes a CHECK
// failure.
TEST_F(AutofillEntityInstanceTest, Attributes_SetInfoWithIcuDate_CheckFails) {
  AttributeType type(kFlightReservationDepartureDate);
  AttributeInstance attribute(type);
  EXPECT_DEATH_IF_SUPPORTED(
      attribute.SetInfo(
          FLIGHT_RESERVATION_DEPARTURE_DATE, u"2025-01-01",
          /*app_locale=*/kUndLocale, /*format_string=*/
          AutofillFormatString(u"YYYY-MM-DD", FormatString_Type_ICU_DATE),
          VerificationStatus::kObserved),
      "");
}

TEST_F(
    AutofillEntityInstanceTest,
    GetEntityMergeability_IdentiticalEntities_NoMergeableAttribute_IsASubset) {
  EntityInstance::EntityMergeability result =
      test::GetPassportEntityInstance().GetEntityMergeability(
          test::GetPassportEntityInstance());
  EXPECT_THAT(result.mergeable_attributes, IsEmpty());
  EXPECT_TRUE(result.is_subset);
}

TEST_F(
    AutofillEntityInstanceTest,
    GetEntityMergeability_NewEntityMissingAttribute_NoMergeableAttributes_IsASubset) {
  EntityInstance::EntityMergeability result =
      test::GetPassportEntityInstance().GetEntityMergeability(
          test::GetPassportEntityInstance({.expiry_date = nullptr}));

  EXPECT_THAT(result.mergeable_attributes, IsEmpty());
  EXPECT_TRUE(result.is_subset);
}
TEST_F(
    AutofillEntityInstanceTest,
    GetEntityMergeability_NewEntityEmptyStringAttribute_NoMergeablesAttribute_IsASubset) {
  EntityInstance::EntityMergeability result =
      test::GetPassportEntityInstance().GetEntityMergeability(
          test::GetPassportEntityInstance({.expiry_date = u""}));

  EXPECT_THAT(result.mergeable_attributes, IsEmpty());
  EXPECT_TRUE(result.is_subset);
}

TEST_F(
    AutofillEntityInstanceTest,
    GetEntityMergeability_NewEntityHasNewAttribute_MergeableAttributesExists_IsNotASubset) {
  EntityInstance old_entity =
      test::GetPassportEntityInstance({.expiry_date = nullptr});
  EntityInstance new_entity = test::GetPassportEntityInstance();
  EntityInstance::EntityMergeability result =
      old_entity.GetEntityMergeability(new_entity);

  ASSERT_THAT(result.mergeable_attributes,
              ElementsAre(Property(&AttributeInstance::type,
                                   AttributeType(kPassportExpirationDate))));

  const AttributeInstance& old_attribute = result.mergeable_attributes[0];
  base::optional_ref<const AttributeInstance> new_attribute =
      new_entity.attribute(AttributeType(kPassportExpirationDate));
  EXPECT_EQ(old_attribute.GetCompleteInfo(/*app_locale=*/kUndLocale),
            new_attribute->GetCompleteInfo(/*app_locale=*/kUndLocale));
  EXPECT_FALSE(result.is_subset);
}

// This test has two entities that have the same merge constraints (Passport
// number and expiry date). However, newer contains an update data for country,
// this should not lead to a fresh entity, rather an updated one.
TEST_F(
    AutofillEntityInstanceTest,
    GetEntityMergeability_MergeConstraintsMatch_AttributeWithDifferentValue_MergeableAttributesExists_IsNotASubset) {
  EntityInstance new_entity =
      test::GetPassportEntityInstance({.country = u"Argentina"});
  EntityInstance::EntityMergeability result =
      test::GetPassportEntityInstance().GetEntityMergeability(new_entity);

  ASSERT_THAT(result.mergeable_attributes,
              ElementsAre(Property(&AttributeInstance::type,
                                   AttributeType(kPassportCountry))));

  const AttributeInstance& old_attribute = result.mergeable_attributes[0];
  base::optional_ref<const AttributeInstance> new_attribute =
      new_entity.attribute(AttributeType(kPassportCountry));
  EXPECT_EQ(old_attribute.GetCompleteInfo(kAppLocaleUS),
            new_attribute->GetCompleteInfo(kAppLocaleUS));
  EXPECT_FALSE(result.is_subset);
}

TEST_F(
    AutofillEntityInstanceTest,
    GetEntityMergeability_NewEntityHasSameAttributeWithDifferentValue_MergeableAttributesDoNotExists_IsNotASubset) {
  EntityInstance old_entity =
      test::GetPassportEntityInstance({.number = u"123"});
  EntityInstance new_entity =
      test::GetPassportEntityInstance({.number = u"456"});
  EntityInstance::EntityMergeability result =
      old_entity.GetEntityMergeability(new_entity);
  EXPECT_THAT(result.mergeable_attributes, IsEmpty());
  EXPECT_FALSE(result.is_subset);
}

TEST_F(
    AutofillEntityInstanceTest,
    GetEntityMergeability_NewEntityHasEquivalentAttribute_MergeableAttributesDoNotExists_IsASubset) {
  EntityInstance::EntityMergeability result =
      test::GetPassportEntityInstance({.number = u"1234 5"})
          .GetEntityMergeability(
              test::GetPassportEntityInstance({.number = u"1234    5"}));

  EXPECT_THAT(result.mergeable_attributes, IsEmpty());
  EXPECT_TRUE(result.is_subset);
}

TEST_F(AutofillEntityInstanceTest, IsSubsetOf_IdenticalEntities) {
  EntityInstance entity1 = test::GetPassportEntityInstance();
  EntityInstance entity2 = test::GetPassportEntityInstance();
  EXPECT_TRUE(entity1.IsSubsetOf(entity2));
}

TEST_F(AutofillEntityInstanceTest, IsSubsetOf_ProperSubset) {
  EntityInstance entity1 =
      test::GetPassportEntityInstance({.expiry_date = nullptr});
  EntityInstance entity2 = test::GetPassportEntityInstance();
  EXPECT_TRUE(entity1.IsSubsetOf(entity2));
}

TEST_F(AutofillEntityInstanceTest, IsSubsetOf_NotASubset) {
  EntityInstance entity1 = test::GetPassportEntityInstance();
  EntityInstance entity2 =
      test::GetPassportEntityInstance({.expiry_date = nullptr});
  EXPECT_FALSE(entity1.IsSubsetOf(entity2));
}

TEST_F(AutofillEntityInstanceTest, IsSubsetOf_DifferentEntityTypes) {
  EntityInstance entity1 = test::GetPassportEntityInstance();
  EntityInstance entity2 = test::GetVehicleEntityInstance();
  EXPECT_FALSE(entity1.IsSubsetOf(entity2));
}

// Tests that valid entities that don't share any attribute in common are not
// merged, as we cannot verify that they represent the same real-world object.
TEST_F(AutofillEntityInstanceTest, GetEntityMergeability_EntitiesAreDisjoint) {
  EntityInstance::EntityMergeability result =
      test::GetVehicleEntityInstance({.number = u"12345"})
          .GetEntityMergeability(
              test::GetVehicleEntityInstance({.plate = u"6789"}));

  EXPECT_THAT(result.mergeable_attributes, IsEmpty());
  EXPECT_FALSE(result.is_subset);
}

TEST_F(AutofillEntityInstanceTest, FrecencyOrder_SortEntitiesByFrecency) {
  auto pp_with_random_guid = []() {
    return test::GetPassportEntityInstance(
        {.guid = base::Uuid::GenerateRandomV4().AsLowercaseString()});
  };
  std::vector<EntityInstance> entities = {pp_with_random_guid(),
                                          pp_with_random_guid()};
  auto sort_entities = [&]() {
    EntityInstance::FrecencyOrder comp(base::Time::Now());
    std::ranges::sort(entities, comp);
  };

  // Set first passport as have been used once.
  EntityInstance& top_entity = entities[0];
  top_entity.RecordEntityUsed(test::kJune2017);
  sort_entities();
  EXPECT_EQ(entities[0].guid(), top_entity.guid());

  // Now set second passport as have been used twice. Note that the second use
  // date is the same as the one for the first passport.
  top_entity = entities[1];
  top_entity.RecordEntityUsed(test::kJanuary2017);
  top_entity.RecordEntityUsed(test::kJune2017);
  sort_entities();
  EXPECT_EQ(entities[0].guid(), top_entity.guid());
}

// Tests that frecency override takes precedence over frecency.
TEST_F(AutofillEntityInstanceTest, FrecencyOrder_EntitiesWithFrecencyOverride) {
  EntityInstance first_flight = test::GetFlightReservationEntityInstance(
      {.departure_time = test::kJune2017});
  EntityInstance second_flight = test::GetFlightReservationEntityInstance(
      {.departure_time = test::kJune2017 + base::Days(1)});
  second_flight.RecordEntityUsed(test::kJune2017);
  std::vector<EntityInstance> entities = {first_flight, second_flight};

  EntityInstance::FrecencyOrder comp(test::kJune2017 + base::Days(2));
  std::ranges::sort(entities, comp);

  EXPECT_EQ(entities[0].guid(), first_flight.guid());
}

// Tests that if one entity has a non-empty frecency override, while other has
// empty override, the non-empty takes precedence.
TEST_F(AutofillEntityInstanceTest,
       FrecencyOrder_EntityWithFrecencyOverrideTakesPrecedence) {
  EntityInstance flight = test::GetFlightReservationEntityInstance(
      {.departure_time = test::kJune2017});
  EntityInstance passport = test::GetPassportEntityInstance();
  passport.RecordEntityUsed(test::kJune2017);
  std::vector<EntityInstance> entities = {flight, passport};

  EntityInstance::FrecencyOrder comp(test::kJune2017 + base::Days(2));
  std::ranges::sort(entities, comp);

  EXPECT_EQ(entities[0].guid(), flight.guid());
}

TEST_F(AutofillEntityInstanceTest, AreAttributesReadOnly_ForReadOnlyEntity) {
  EntityInstance entity = test::GetPassportEntityInstance(
      {.are_attributes_read_only =
           EntityInstance::AreAttributesReadOnly{true}});

  EXPECT_TRUE(entity.are_attributes_read_only());
}

TEST_F(AutofillEntityInstanceTest, AreAttributesReadOnly_ForMutableEntity) {
  EntityInstance entity = test::GetPassportEntityInstance(
      {.are_attributes_read_only =
           EntityInstance::AreAttributesReadOnly{false}});

  EXPECT_FALSE(entity.are_attributes_read_only());
}

TEST_F(AutofillEntityInstanceTest, FormatFlightDepartureDate) {
  AttributeType type(kFlightReservationDepartureDate);
  AttributeInstance attribute(type);
  attribute.SetInfo(FLIGHT_RESERVATION_DEPARTURE_DATE, u"2025-01-01",
                    /*app_locale=*/kUndLocale, /*format_string=*/
                    AutofillFormatString(u"YYYY-MM-DD", FormatString_Type_DATE),
                    VerificationStatus::kObserved);
  EXPECT_EQ(GetInfo(attribute, FLIGHT_RESERVATION_DEPARTURE_DATE,
                    {.app_locale = kAppLocaleUS,
                     .format_string = AutofillFormatString(
                         u"MMM d", FormatString_Type_ICU_DATE)}),
            u"Jan 1");
}

// Tests that the metadata of an entity instance can be updated correctly.
TEST_F(AutofillEntityInstanceTest, SetMetadata) {
  EntityInstance entity = test::GetPassportEntityInstance();
  EntityInstance::EntityId original_guid = entity.guid();
  // Create new metadata with different values but the same GUID.
  const EntityInstance::EntityMetadata new_metadata{
      .guid = entity.guid(),
      .date_modified = base::Time::Now() + base::Days(1),
      .use_count = entity.use_count() + 1,
      .use_date = base::Time::Now() + base::Days(2)};
  entity.set_metadata(new_metadata);
  EXPECT_EQ(entity.metadata(), new_metadata);
}

// Tests that GetTypedValue() returns the country code for a country attribute.
TEST_F(AutofillEntityInstanceTest, GetTypedValue_Country) {
  AttributeType type(kPassportCountry);
  AttributeInstance attribute(type);
  attribute.SetInfo(PASSPORT_ISSUING_COUNTRY, u"United States",
                    /*app_locale=*/kAppLocaleUS,
                    /*format_string=*/std::nullopt,
                    VerificationStatus::kObserved);
  personal_context::proto::TypedValue val = attribute.GetTypedValue();
  EXPECT_TRUE(val.has_country_code());
  EXPECT_EQ(val.country_code(), "US");
}

// Tests that GetTypedValue() returns the date proto for a date attribute.
TEST_F(AutofillEntityInstanceTest, GetTypedValue_Date) {
  AttributeType type(kFlightReservationDepartureDate);
  AttributeInstance attribute(type);
  attribute.SetInfo(FLIGHT_RESERVATION_DEPARTURE_DATE, u"2025-01-01",
                    /*app_locale=*/kAppLocaleUS,
                    AutofillFormatString(u"YYYY-MM-DD", FormatString_Type_DATE),
                    VerificationStatus::kObserved);
  personal_context::proto::TypedValue val = attribute.GetTypedValue();
  EXPECT_TRUE(val.has_date());
  EXPECT_EQ(val.date().year(), 2025);
  EXPECT_EQ(val.date().month(), 1);
  EXPECT_EQ(val.date().day(), 1);
}

// Tests that GetTypedValue() returns an unset TypedValue for a string
// attribute.
TEST_F(AutofillEntityInstanceTest, GetTypedValue_Unset) {
  AttributeType type(kPassportNumber);
  AttributeInstance attribute(type);
  attribute.SetInfo(PASSPORT_NUMBER, u"12345", /*app_locale=*/kAppLocaleUS,
                    /*format_string=*/std::nullopt,
                    VerificationStatus::kObserved);
  personal_context::proto::TypedValue val = attribute.GetTypedValue();
  EXPECT_EQ(val.value_case(),
            personal_context::proto::TypedValue::VALUE_NOT_SET);
}

// Tests that calling `set_metadata` with a different GUID causes a CHECK
// failure.
TEST_F(AutofillEntityInstanceTest, SetMetadata_DifferentGuid_CheckFails) {
  EntityInstance entity = test::GetPassportEntityInstance();
  EntityInstance::EntityMetadata new_metadata = entity.metadata();
  new_metadata.guid = EntityInstance::EntityId(base::Uuid::GenerateRandomV4());

  EXPECT_DEATH_IF_SUPPORTED(entity.set_metadata(new_metadata), "");
}

// Tests that masked attributes only require a suffix match if the feature is
// enabled.
TEST_P(AutofillEntityInstanceWalletPrivatePassesTest,
       IsSubsetOf_MaskedAttributes) {
  AttributeInstance a1((AttributeType(kPassportNumber)));
  a1.SetRawInfo(PASSPORT_NUMBER, u"LR0123456", VerificationStatus::kNoStatus);

  AttributeInstance a2((AttributeType(kPassportNumber)));
  a2.SetRawInfo(PASSPORT_NUMBER, u"3456", VerificationStatus::kNoStatus);
  test_api(a2).mark_as_masked();

  EntityInstance entity1 = test::GetEntityInstance(
      {a1}, {.record_type = EntityInstance::RecordType::kServerWallet});
  EntityInstance entity2 = test::GetEntityInstance(
      {a2}, {.record_type = EntityInstance::RecordType::kServerWallet});

  EXPECT_EQ(entity2.IsSubsetOf(entity1), IsParamFeatureEnabled());
}

// Tests that GetEntityMergeability also honors the suffix match for masked
// attributes if the feature is enabled.
TEST_P(AutofillEntityInstanceWalletPrivatePassesTest,
       GetEntityMergeability_MaskedAttributes) {
  // Passport merge constraints include the passport number.
  AttributeInstance a1_num((AttributeType(kPassportNumber)));
  a1_num.SetRawInfo(PASSPORT_NUMBER, u"LR0123456",
                    VerificationStatus::kNoStatus);
  AttributeInstance a1_exp((AttributeType(kPassportExpirationDate)));
  a1_exp.SetRawInfo(PASSPORT_EXPIRATION_DATE, u"2030-01-01",
                    VerificationStatus::kNoStatus);

  AttributeInstance a2_num((AttributeType(kPassportNumber)));
  a2_num.SetRawInfo(PASSPORT_NUMBER, u"3456", VerificationStatus::kNoStatus);
  test_api(a2_num).mark_as_masked();
  AttributeInstance a2_exp((AttributeType(kPassportExpirationDate)));
  a2_exp.SetRawInfo(PASSPORT_EXPIRATION_DATE, u"2030-01-01",
                    VerificationStatus::kNoStatus);

  EntityInstance entity1 = test::GetEntityInstance(
      {a1_num, a1_exp},
      {.record_type = EntityInstance::RecordType::kServerWallet});
  EntityInstance entity2 = test::GetEntityInstance(
      {a2_num, a2_exp},
      {.record_type = EntityInstance::RecordType::kServerWallet});

  // They should be considered the same entity because their merge constraints
  // (number and expiry) match (via suffix) if the feature is enabled.
  EntityInstance::EntityMergeability result =
      entity1.GetEntityMergeability(entity2);
  EXPECT_EQ(result.is_subset, IsParamFeatureEnabled());
}

// Tests that if both attributes are masked, they compare as unequal if they
// are not the same.
TEST_P(AutofillEntityInstanceWalletPrivatePassesTest,
       IsSubsetOf_BothMasked_OneIsSuffixOfOther) {
  AttributeInstance a1((AttributeType(kPassportNumber)));
  a1.SetRawInfo(PASSPORT_NUMBER, u"LR0123456", VerificationStatus::kNoStatus);
  test_api(a1).mark_as_masked();

  AttributeInstance a2((AttributeType(kPassportNumber)));
  a2.SetRawInfo(PASSPORT_NUMBER, u"3456", VerificationStatus::kNoStatus);
  test_api(a2).mark_as_masked();

  EntityInstance entity1 = test::GetEntityInstance(
      {a1}, {.record_type = EntityInstance::RecordType::kServerWallet});
  EntityInstance entity2 = test::GetEntityInstance(
      {a2}, {.record_type = EntityInstance::RecordType::kServerWallet});

  EXPECT_FALSE(entity1.IsSubsetOf(entity2));
  EXPECT_FALSE(entity2.IsSubsetOf(entity1));
}

// Tests that Google Wallet private passes have at least one
// obfuscated attribute. Private passes should only be used for entities
// with obfuscated attributes, since entities without them can be safely stored
// locally.
TEST_F(AutofillEntityInstanceTest, GetWalletPassType) {
  for (EntityType t : DenseSet<EntityType>::all()) {
    EXPECT_TRUE(
        GetWalletPassType(t, EntityInstance::RecordType::kServerWallet) !=
            EntityInstance::WalletPassType::kPrivate ||
        std::ranges::any_of(t.attributes(),
                            [](AttributeType a) { return a.is_obfuscated(); }))
        << t;
    EXPECT_EQ(GetWalletPassType(t, EntityInstance::RecordType::kLocal),
              EntityInstance::WalletPassType::kUnsupported)
        << t;
  }
}

// Tests explicitly for the expected WalletPassType of some entity types.
TEST_F(AutofillEntityInstanceTest, GetWalletPassTypeExpectedTypes) {
  using enum EntityTypeName;
  EXPECT_EQ(GetWalletPassType(EntityType(kDriversLicense),
                              EntityInstance::RecordType::kServerWallet),
            EntityInstance::WalletPassType::kPrivate);
  EXPECT_EQ(GetWalletPassType(EntityType(kKnownTravelerNumber),
                              EntityInstance::RecordType::kServerWallet),
            EntityInstance::WalletPassType::kPrivate);
  EXPECT_EQ(GetWalletPassType(EntityType(kNationalIdCard),
                              EntityInstance::RecordType::kServerWallet),
            EntityInstance::WalletPassType::kPrivate);
  EXPECT_EQ(GetWalletPassType(EntityType(kPassport),
                              EntityInstance::RecordType::kServerWallet),
            EntityInstance::WalletPassType::kPrivate);
  EXPECT_EQ(GetWalletPassType(EntityType(kRedressNumber),
                              EntityInstance::RecordType::kServerWallet),
            EntityInstance::WalletPassType::kPrivate);

  EXPECT_EQ(GetWalletPassType(EntityType(kFlightReservation),
                              EntityInstance::RecordType::kServerWallet),
            EntityInstance::WalletPassType::kPublic);
  EXPECT_EQ(GetWalletPassType(EntityType(kVehicle),
                              EntityInstance::RecordType::kServerWallet),
            EntityInstance::WalletPassType::kPublic);
  EXPECT_EQ(GetWalletPassType(EntityType(kOrder),
                              EntityInstance::RecordType::kServerWallet),
            EntityInstance::WalletPassType::kPublic);
  EXPECT_EQ(GetWalletPassType(EntityType(kShipment),
                              EntityInstance::RecordType::kServerWallet),
            EntityInstance::WalletPassType::kPublic);
}

// Tests that personal context SPII types have at least one obfuscated
// attribute for sensitive categories (Spii), since entities without them can
// be safely stored locally.
TEST_F(AutofillEntityInstanceTest, GetPersonalContextSpiiType) {
  for (EntityType t : DenseSet<EntityType>::all()) {
    EXPECT_TRUE(
        GetPersonalContextSpiiType(
            t, EntityInstance::RecordType::kPersonalContext) !=
            EntityInstance::PersonalContextSpiiType::kSpii ||
        std::ranges::any_of(t.attributes(),
                            [](AttributeType a) { return a.is_obfuscated(); }))
        << t;
    EXPECT_EQ(GetPersonalContextSpiiType(t, EntityInstance::RecordType::kLocal),
              EntityInstance::PersonalContextSpiiType::kUnsupported)
        << t;
    EXPECT_EQ(GetPersonalContextSpiiType(
                  t, EntityInstance::RecordType::kServerWallet),
              EntityInstance::PersonalContextSpiiType::kUnsupported)
        << t;
  }
}

// Tests explicitly for the expected PersonalContextSpiiType of some entity
// types.
TEST_F(AutofillEntityInstanceTest, GetPersonalContextSpiiTypeExpectedTypes) {
  using enum EntityTypeName;
  EXPECT_EQ(
      GetPersonalContextSpiiType(EntityType(kDriversLicense),
                                 EntityInstance::RecordType::kPersonalContext),
      EntityInstance::PersonalContextSpiiType::kSpii);
  EXPECT_EQ(
      GetPersonalContextSpiiType(EntityType(kNationalIdCard),
                                 EntityInstance::RecordType::kPersonalContext),
      EntityInstance::PersonalContextSpiiType::kSpii);
  EXPECT_EQ(
      GetPersonalContextSpiiType(EntityType(kPassport),
                                 EntityInstance::RecordType::kPersonalContext),
      EntityInstance::PersonalContextSpiiType::kSpii);

  EXPECT_EQ(
      GetPersonalContextSpiiType(EntityType(kFlightReservation),
                                 EntityInstance::RecordType::kPersonalContext),
      EntityInstance::PersonalContextSpiiType::kNoSpii);
  EXPECT_EQ(
      GetPersonalContextSpiiType(EntityType(kVehicle),
                                 EntityInstance::RecordType::kPersonalContext),
      EntityInstance::PersonalContextSpiiType::kNoSpii);
  EXPECT_EQ(
      GetPersonalContextSpiiType(EntityType(kOrder),
                                 EntityInstance::RecordType::kPersonalContext),
      EntityInstance::PersonalContextSpiiType::kNoSpii);
  EXPECT_EQ(
      GetPersonalContextSpiiType(EntityType(kShipment),
                                 EntityInstance::RecordType::kPersonalContext),
      EntityInstance::PersonalContextSpiiType::kNoSpii);

  EXPECT_EQ(
      GetPersonalContextSpiiType(EntityType(kKnownTravelerNumber),
                                 EntityInstance::RecordType::kPersonalContext),
      EntityInstance::PersonalContextSpiiType::kUnsupported);
  EXPECT_EQ(
      GetPersonalContextSpiiType(EntityType(kRedressNumber),
                                 EntityInstance::RecordType::kPersonalContext),
      EntityInstance::PersonalContextSpiiType::kUnsupported);
}

// Tests that all obfuscated attributes of entity types that can be stored in
// Wallet are part of every import constraint.
//
// The reason for this test is as follows:
// - When importing data from a form submission, we assemble the entity that we
//   send to Wallet by augmenting the observed submission data with data stored
//   locally for that entity.
// - However, we never want to send a masked attribute to Wallet: If we did,
//   then Wallet would overwrite the attribute's value with the masked value.
// - We can guarantee that this never happens if we only offer to update if all
//   of the obfuscated attributes were present in the submitted form.
//
// Should this test start to fail, then the form import logic must be updated.
// For example, you might need to fetch the unmasked entity from the Wallet
// server before sending the update request.
TEST_F(AutofillEntityInstanceTest, ObfuscatedAttributesAreImportConstraints) {
  for (const EntityType entity_type : DenseSet<EntityType>::all()) {
    if (GetWalletPassType(entity_type,
                          EntityInstance::RecordType::kServerWallet) !=
        EntityInstance::WalletPassType::kPrivate) {
      continue;
    }
    for (const AttributeType attribute_type : entity_type.attributes()) {
      if (!attribute_type.is_obfuscated()) {
        continue;
      }
      EXPECT_TRUE(std::ranges::all_of(entity_type.import_constraints(),
                                      [&](DenseSet<AttributeType> constraint) {
                                        return constraint.contains(
                                            attribute_type);
                                      }))
          << attribute_type << " must appear in all import constraints of "
          << entity_type;
    }
  }
}

// Tests that MatchesMergeConstraintsOf correctly identifies matches based on
// the entity type's merge constraints (e.g., ticket number or confirmation
// code for flight reservations), including cases where some fields are missing.
TEST_F(AutofillEntityInstanceTest, MatchesMergeConstraintsOf) {
  EntityInstance flight1 = test::GetFlightReservationEntityInstance(
      {.ticket_number = u"123-ABC", .confirmation_code = u"Conf-Code"});

  // flight2 matches via ticket number.
  EntityInstance flight2 = test::GetFlightReservationEntityInstance(
      {.ticket_number = u"123-ABC", .confirmation_code = nullptr});
  EXPECT_TRUE(flight1.MatchesMergeConstraintsOf(flight2));
  EXPECT_TRUE(flight2.MatchesMergeConstraintsOf(flight1));

  // flight3 matches via confirmation code.
  EntityInstance flight3 = test::GetFlightReservationEntityInstance(
      {.ticket_number = nullptr, .confirmation_code = u"Conf-Code"});
  EXPECT_TRUE(flight1.MatchesMergeConstraintsOf(flight3));
  EXPECT_TRUE(flight3.MatchesMergeConstraintsOf(flight1));

  // flight4 does not match because it has a different ticket number and
  // confirmation code.
  EntityInstance flight4 = test::GetFlightReservationEntityInstance(
      {.ticket_number = u"999-XYZ", .confirmation_code = u"Other-Conf-Code"});
  EXPECT_FALSE(flight1.MatchesMergeConstraintsOf(flight4));
  EXPECT_FALSE(flight4.MatchesMergeConstraintsOf(flight1));

  // flight5 does not match flight3 because flight5 has no confirmation code,
  // and flight3 has no ticket number, so no overlapping constraint is present
  // on both.
  EntityInstance flight5 = test::GetFlightReservationEntityInstance(
      {.ticket_number = u"123-ABC", .confirmation_code = nullptr});
  EXPECT_FALSE(flight3.MatchesMergeConstraintsOf(flight5));
  EXPECT_FALSE(flight5.MatchesMergeConstraintsOf(flight3));
}

// Tests MatchesMergeConstraintsOf when one entity is masked and the other is
// not.
TEST_P(AutofillEntityInstanceAmbientAutofillTest,
       MatchesMergeConstraintsOf_MixedMasking) {
  // This test is run with AmbientAutofill enabled and disabled. Comparing
  // suffixes for masked attributes is also controlled by the Wallet feature.
  // Disable it to avoid it interfering with the expectations.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kAutofillAiWalletPrivatePasses);
  EntityInstance passport_masked =
      test::MaskEntityInstance(test::GetPassportEntityInstanceWithRandomGuid(
          {.number = u"1234567890",
           .record_type = EntityInstance::RecordType::kPersonalContext}));
  EntityInstance passport_unmasked =
      test::GetPassportEntityInstanceWithRandomGuid(
          {.number = u"1234567890",
           .record_type = EntityInstance::RecordType::kLocal});
  const bool expected_match = GetParam();

  EXPECT_EQ(passport_masked.MatchesMergeConstraintsOf(passport_unmasked),
            expected_match);
  EXPECT_EQ(passport_unmasked.MatchesMergeConstraintsOf(passport_masked),
            expected_match);
}

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(
    AutofillEntityInstanceWalletPrivatePassesTest);
INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(
    AutofillEntityInstanceAmbientAutofillTest);

struct GetManagementUrlWithFallbackTestCase {
  std::string_view description;
  EntityTypeName entity_type;
  std::string_view stored_url;
  std::string_view expected_url;
};

class GetManagementUrlWithFallbackTest
    : public ::testing::TestWithParam<GetManagementUrlWithFallbackTestCase> {
 public:
  GetManagementUrlWithFallbackTest() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{features::kAutofillAiWalletPrivatePassesDeepLink,
                              features::
                                  kAutofillAiWalletServerProvidedDeepLink},
        /*disabled_features=*/{});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_P(GetManagementUrlWithFallbackTest, ResolvesExpectedUrl) {
  const GetManagementUrlWithFallbackTestCase& test_case = GetParam();
  const EntityInstance::WalletRecordTypePayload payload{
      .management_url = GURL(test_case.stored_url)};
  EXPECT_EQ(payload.GetManagementUrlWithFallback(
                EntityType(test_case.entity_type),
                EntityInstance::EntityId("123-456:789")),
            GURL(test_case.expected_url))
      << test_case.description;
}

INSTANTIATE_TEST_SUITE_P(
    AutofillEntityInstanceTest,
    GetManagementUrlWithFallbackTest,
    ::testing::Values(
        GetManagementUrlWithFallbackTestCase{
            .description = "Public pass with valid server management URL",
            .entity_type = EntityTypeName::kVehicle,
            .stored_url = "https://wallet.google.com/wallet/passes/vehicle_123",
            .expected_url =
                "https://wallet.google.com/wallet/passes/vehicle_123"},
        GetManagementUrlWithFallbackTestCase{
            .description = "Public pass with empty management URL falls back "
                           "to passes page",
            .entity_type = EntityTypeName::kVehicle,
            .stored_url = "",
            .expected_url = "https://wallet.google.com/wallet/passes"},
        GetManagementUrlWithFallbackTestCase{
            .description = "Shopping entity with valid server management URL",
            .entity_type = EntityTypeName::kOrder,
            .stored_url =
                "https://wallet.google.com/wallet/transactions/order_123",
            .expected_url =
                "https://wallet.google.com/wallet/transactions/order_123"},
        GetManagementUrlWithFallbackTestCase{
            .description = "Shopping entity with empty management URL falls "
                           "back to transactions page",
            .entity_type = EntityTypeName::kOrder,
            .stored_url = "",
            .expected_url = "https://wallet.google.com/wallet/transactions"},
        GetManagementUrlWithFallbackTestCase{
            .description = "Private pass with valid server management URL",
            .entity_type = EntityTypeName::kPassport,
            .stored_url = "https://wallet.google.com/server_private_pass",
            .expected_url = "https://wallet.google.com/server_private_pass"},
        GetManagementUrlWithFallbackTestCase{
            .description = "Private pass with empty management URL falls back "
                           "to client-constructed deep link",
            .entity_type = EntityTypeName::kPassport,
            .stored_url = "",
            .expected_url =
                "https://wallet.google.com/wallet?p=walletpass&"
                "ppid=123-456%3A789&utm_source=chrome&utm_medium=settings&"
                "utm_campaign=enhanced_autofill"}));

TEST_F(AutofillEntityInstanceTest, DoesEntityTypeSupportAffiliations) {
  using enum EntityTypeName;
  EXPECT_TRUE(DoesEntityTypeSupportAffiliations(EntityType(kOrder)));
  EXPECT_TRUE(DoesEntityTypeSupportAffiliations(EntityType(kShipment)));
  for (EntityTypeName name :
       {kPassport, kDriversLicense, kVehicle, kNationalIdCard,
        kKnownTravelerNumber, kRedressNumber, kFlightReservation}) {
    EXPECT_FALSE(DoesEntityTypeSupportAffiliations(EntityType(name)));
  }
}

TEST_F(AutofillEntityInstanceTest, IsAffiliatedWithOrigin) {
  auto make_origin = [](std::string_view url) {
    return url::Origin::Create(GURL(url));
  };

  const EntityInstance order =
      test::GetOrderEntityInstance({.merchant_domain = u"amazon.com"});
  const url::Origin amazon_origin = make_origin("https://amazon.com/orders");
  EXPECT_TRUE(order.IsAffiliatedWithOrigin(amazon_origin));
  EXPECT_TRUE(order.IsAffiliatedWithOrigin(
      make_origin("https://shop.amazon.com/checkout")));
  EXPECT_TRUE(
      order.IsAffiliatedWithOrigin(make_origin("http://amazon.com/orders")));
  EXPECT_TRUE(order.IsAffiliatedWithOrigin(make_origin(
      "blob:https://amazon.com/550e8400-e29b-41d4-a716-446655440000")));
  EXPECT_FALSE(
      order.IsAffiliatedWithOrigin(make_origin("https://bestbuy.com")));
  EXPECT_FALSE(order.IsAffiliatedWithOrigin(url::Origin()));
  EXPECT_FALSE(
      order.IsAffiliatedWithOrigin(amazon_origin.DeriveNewOpaqueOrigin()));
  EXPECT_FALSE(order.IsAffiliatedWithOrigin(
      make_origin("file://amazon.com/orders.html")));
  EXPECT_FALSE(order.IsAffiliatedWithOrigin(
      make_origin("blob:null/550e8400-e29b-41d4-a716-446655440000")));

  const EntityInstance order_with_scheme =
      test::GetOrderEntityInstance({.merchant_domain = u"https://amazon.com"});
  EXPECT_TRUE(order_with_scheme.IsAffiliatedWithOrigin(amazon_origin));

  const EntityInstance order_empty_domain =
      test::GetOrderEntityInstance({.merchant_domain = u""});
  EXPECT_FALSE(order_empty_domain.IsAffiliatedWithOrigin(amazon_origin));

  const EntityInstance shipment =
      test::GetShipmentEntityInstance({.carrier_domain = u"ups.com"});
  const url::Origin ups_origin = make_origin("https://www.ups.com/track");
  EXPECT_TRUE(shipment.IsAffiliatedWithOrigin(ups_origin));
  EXPECT_FALSE(
      shipment.IsAffiliatedWithOrigin(make_origin("https://fedex.com/track")));
  EXPECT_FALSE(
      shipment.IsAffiliatedWithOrigin(ups_origin.DeriveNewOpaqueOrigin()));

  const EntityInstance passport = test::GetPassportEntityInstance();
  EXPECT_FALSE(
      passport.IsAffiliatedWithOrigin(make_origin("https://example.com")));
}

}  // namespace
}  // namespace autofill
