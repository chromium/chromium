// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/geo/autofill_country.h"

#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/to_vector.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/tag_converters.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "components/autofill/core/browser/country_type.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/geo/address_i18n.h"
#include "components/autofill/core/browser/geo/country_data.h"
#include "components/autofill/core/common/language_code.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/libaddressinput/src/cpp/include/libaddressinput/address_field.h"
#include "third_party/libaddressinput/src/cpp/include/libaddressinput/address_metadata.h"
#if defined(ANDROID)
#include "base/android/android_info.h"
#endif

namespace autofill {
namespace {

using ::base::ASCIIToUTF16;
using ::i18n::addressinput::AddressField;

// Test the constructor and accessors
TEST(AutofillCountryTest, AutofillCountry) {
  AutofillCountry united_states_en("US",
                                   base::i18n::GetKnownLanguageTag("en-US"));
  EXPECT_EQ(united_states_en.country_code(), "US");
  EXPECT_EQ(united_states_en.name(), u"United States");

  AutofillCountry united_states_es("US", base::i18n::GetKnownLanguageTag("es"));
  EXPECT_EQ(united_states_es.country_code(), "US");
  EXPECT_EQ(united_states_es.name(), u"Estados Unidos");

  AutofillCountry great_britain_uk_alias(
      "UK", base::i18n::GetKnownLanguageTag("en-GB"));
  EXPECT_EQ(great_britain_uk_alias.country_code(), "GB");
  EXPECT_EQ(great_britain_uk_alias.country_code(), "GB");
  EXPECT_EQ(great_britain_uk_alias.name(), u"United Kingdom");

  AutofillCountry canada_en("CA", base::i18n::GetKnownLanguageTag("en-US"));
  EXPECT_EQ(canada_en.country_code(), "CA");
  EXPECT_EQ(canada_en.name(), u"Canada");

  AutofillCountry canada_hu("CA", base::i18n::GetKnownLanguageTag("hu"));
  EXPECT_EQ(canada_hu.country_code(), "CA");
  EXPECT_EQ(canada_hu.name(), u"Kanada");

  // Unrecognizable country codes remain that way.
  AutofillCountry unknown("Unknown", base::i18n::GetKnownLanguageTag("en-US"));
  EXPECT_EQ(unknown.country_code(), "Unknown");

  // If no locale is provided, no `name()` is returned.
  AutofillCountry empty_locale("AT");
  EXPECT_EQ(empty_locale.country_code(), "AT");
  EXPECT_TRUE(empty_locale.name().empty());
}

// Test locale to country code mapping.
TEST(AutofillCountryTest, CountryCodeForLocale) {
  EXPECT_EQ(AutofillCountry::CountryCodeForLocale(
                base::i18n::GetKnownLanguageTag("en-US")),
            "US");
  EXPECT_EQ(AutofillCountry::CountryCodeForLocale(
                base::i18n::GetKnownLanguageTag("fr-CA")),
            "CA");
  EXPECT_EQ(AutofillCountry::CountryCodeForLocale(
                base::i18n::GetKnownLanguageTag("fr")),
            "FR");
  EXPECT_EQ(AutofillCountry::CountryCodeForLocale(
                base::i18n::GetKnownLanguageTag("und")),
            "US");
  // "es-419" isn't associated with a country. See base/l10n/l10n_util.cc
  // for details about this locale. Default to US.
  EXPECT_EQ(AutofillCountry::CountryCodeForLocale(
                base::i18n::GetKnownLanguageTag("es-419")),
            "US");
}

// Locales with extension subtags maximize to locale IDs that carry keywords
// (e.g. "en-US-u-ca-gregory" -> "en_Latn_US@calendar=gregorian"). These used to
// overflow a fixed-size buffer.
TEST(AutofillCountryTest, CountryCodeForLocale_LongLocales) {
  auto country_code_for = [](std::string_view tag) {
    return AutofillCountry::CountryCodeForLocale(
        base::i18n::GetLanguageTagFromString(tag).value());
  };
  EXPECT_EQ(country_code_for("en-US-u-ca-gregory"), "US");
  EXPECT_EQ(country_code_for("sr-Latn-RS-u-nu-latn"), "RS");
  EXPECT_EQ(country_code_for("de-DE-u-co-phonebk-ca-gregory"), "DE");
  // No region in the input; the likely region must still be derived.
  EXPECT_EQ(country_code_for("ja-u-ca-japanese-nu-jpanfin"), "JP");
}

// Test that the correct country code is retrieved from the app locale if no
// geo ip country code could be retrieved.
TEST(AutofillCountryTest, GetDefaultCountryCodeForNewAddressFromAppLocale) {
  EXPECT_EQ(AutofillCountry::GetDefaultCountryCodeForNewAddress(
                GeoIpCountryCode(""), base::i18n::GetKnownLanguageTag("en-US"))
                .value(),
            "US");
}

// Test that the country code is is set as the geo ip country code,
// and that it is not extracted from the app locale.
TEST(AutofillCountryTest, GetDefaultCountryCodeForNewAddressFromGeoIp) {
  EXPECT_EQ(
      AutofillCountry::GetDefaultCountryCodeForNewAddress(
          GeoIpCountryCode("DE"), base::i18n::GetKnownLanguageTag("en-US"))
          .value(),
      "DE");
}

// Test the address requirement methods for the US.
TEST(AutofillCountryTest, UsaAddressRequirements) {
  // The US requires a zip, state, city and line1 entry.
  AutofillCountry country("US", base::i18n::GetKnownLanguageTag("en-US"));

  EXPECT_FALSE(country.requires_zip_or_state());
  EXPECT_TRUE(country.requires_zip());
  EXPECT_TRUE(country.requires_state());
  EXPECT_TRUE(country.requires_city());
  EXPECT_TRUE(country.requires_line1());

  // The same expectations via FieldType.
  EXPECT_TRUE(country.IsAddressFieldRequired(FieldType::ADDRESS_HOME_ZIP));
  EXPECT_TRUE(country.IsAddressFieldRequired(FieldType::ADDRESS_HOME_STATE));
  EXPECT_TRUE(country.IsAddressFieldRequired(FieldType::ADDRESS_HOME_CITY));
  EXPECT_TRUE(
      country.IsAddressFieldRequired(FieldType::ADDRESS_HOME_STREET_ADDRESS));
}

// Test that unknown country codes have US requirements.
TEST(AutofillCountryTest, UnknownAddressRequirements) {
  AutofillCountry us_autofill_country("US",
                                      base::i18n::GetKnownLanguageTag("en-US"));
  AutofillCountry unknown_autofill_country(
      "Unknown", base::i18n::GetKnownLanguageTag("en-US"));

  EXPECT_EQ(us_autofill_country.requires_zip_or_state(),
            unknown_autofill_country.requires_zip_or_state());
  EXPECT_EQ(us_autofill_country.requires_zip(),
            unknown_autofill_country.requires_zip());
  EXPECT_EQ(us_autofill_country.requires_state(),
            unknown_autofill_country.requires_state());
  EXPECT_EQ(us_autofill_country.requires_city(),
            unknown_autofill_country.requires_city());
  EXPECT_EQ(us_autofill_country.requires_line1(),
            unknown_autofill_country.requires_line1());
}

// Test the address requirement method for Brazil.
TEST(AutofillCountryTest, BrAddressRequirements) {
  // Brazil only requires a zip entry.
  AutofillCountry country("BR", base::i18n::GetKnownLanguageTag("en-US"));

  EXPECT_FALSE(country.requires_zip_or_state());
  EXPECT_TRUE(country.requires_zip());
  EXPECT_TRUE(country.requires_state());
  EXPECT_TRUE(country.requires_city());
  EXPECT_TRUE(country.requires_line1());

  // The same expectations via FieldType.
  EXPECT_TRUE(country.IsAddressFieldRequired(FieldType::ADDRESS_HOME_ZIP));
  EXPECT_TRUE(country.IsAddressFieldRequired(FieldType::ADDRESS_HOME_STATE));
  EXPECT_TRUE(country.IsAddressFieldRequired(FieldType::ADDRESS_HOME_CITY));
  EXPECT_TRUE(
      country.IsAddressFieldRequired(FieldType::ADDRESS_HOME_STREET_ADDRESS));
}

// Test the address requirement method for Turkey.
TEST(AutofillCountryTest, TrAddressRequirements) {
  // Brazil only requires a zip entry.
  AutofillCountry country("TR", base::i18n::GetKnownLanguageTag("en-US"));

  // Although ZIP codes are existing in Turkey, they are commonly used.
  EXPECT_FALSE(country.requires_zip());
  // In Turkey, a district is the largest level of the address hierarchy and
  // mapped to the Autofill state.
  EXPECT_TRUE(country.requires_state());
  // And the province as the second largest level is mapped to city.
  EXPECT_TRUE(country.requires_city());
  EXPECT_TRUE(country.requires_line1());

  // The same expectations via FieldType.
  EXPECT_FALSE(country.IsAddressFieldRequired(FieldType::ADDRESS_HOME_ZIP));
  EXPECT_TRUE(country.IsAddressFieldRequired(FieldType::ADDRESS_HOME_STATE));
  EXPECT_TRUE(country.IsAddressFieldRequired(FieldType::ADDRESS_HOME_CITY));
  EXPECT_TRUE(
      country.IsAddressFieldRequired(FieldType::ADDRESS_HOME_STREET_ADDRESS));
}

// Test mapping all country codes to country names.
TEST(AutofillCountryTest, AllCountryCodesHaveCountryName) {
  std::set<std::string> expected_failures;
#if defined(ANDROID)
  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_KITKAT) {
    expected_failures.insert("BQ");
    expected_failures.insert("SS");
    expected_failures.insert("XK");
  }
#endif
  CountryDataMap* country_data_map = CountryDataMap::GetInstance();
  for (FixedCountryCode country_code : country_data_map->country_codes()) {
    std::string_view country_code_sv(country_code);
    if (expected_failures.contains(std::string(country_code))) {
      continue;
    }
    SCOPED_TRACE(base::StrCat(
        {"Country code '", country_code_sv, "' should have a name."}));
    EXPECT_NE(
        AutofillCountry(country_code_sv, base::i18n::GetKnownLanguageTag("en"))
            .name(),
        ASCIIToUTF16(country_code_sv));
  }
}

// Test alias mappings for falsely existing country codes.
TEST(AutofillCountryTest, AliasMappingsForCountryData) {
  CountryDataMap* country_data_map = CountryDataMap::GetInstance();

  // There should be country data for the "GB".
  EXPECT_TRUE(country_data_map->HasCountryCode("GB"));

  // Check the correctness of the alias definitions.
  EXPECT_TRUE(country_data_map->HasCountryCodeAlias("UK"));
  EXPECT_FALSE(country_data_map->HasCountryCodeAlias("does_not_exist"));

  // Query not existing mapping.
  auto expected_country_code = std::string();
  auto actual_country_code =
      country_data_map->GetCountryCodeForAlias("does_not_exist");
  EXPECT_EQ(expected_country_code, actual_country_code);

  // UK should map the GB.
  expected_country_code = "GB";
  actual_country_code = country_data_map->GetCountryCodeForAlias("UK");
  EXPECT_EQ(expected_country_code, actual_country_code);
}

// Verifies that all address format extensions correspond to types that are
// not part of libaddressinputs expected types, but that they are placed
// after a field that is present in libaddressinput.
TEST(AutofillCountryTest, VerifyAddressFormatExtensions) {
  CountryDataMap* country_data_map = CountryDataMap::GetInstance();
  for (FixedCountryCode country_code : country_data_map->country_codes()) {
    AutofillCountry country{std::string_view(country_code)};
    for (const AutofillCountry::AddressFormatExtension& rule :
         country.address_format_extensions()) {
      // The separator should not be empty.
      EXPECT_FALSE(rule.separator_before_label.empty());
      // `rule.type` is not part of `country_code`'s address format, but
      // `rule.placed_after` is.
      ::i18n::addressinput::AddressField libaddressinput_field;
      bool is_valid_field =
          i18n::FieldForType(rule.type, &libaddressinput_field);
      EXPECT_TRUE(!is_valid_field ||
                  !::i18n::addressinput::IsFieldUsed(libaddressinput_field,
                                                     country.country_code()));

      ::i18n::addressinput::AddressField libaddressinput_place_after;
      ASSERT_TRUE(
          i18n::FieldForType(rule.placed_after, &libaddressinput_place_after));
      EXPECT_TRUE(::i18n::addressinput::IsFieldUsed(libaddressinput_place_after,
                                                    country.country_code()));
      // `IsAddressFieldSettingAccessible` considers `rule.type`
      // setting-accessible.
      EXPECT_TRUE(country.IsAddressFieldSettingAccessible(rule.type));
    }
  }
}

// Test the address requirement method for Poland.
TEST(AutofillCountryTest, PLAddressRequirements) {
  AutofillCountry country("PL", base::i18n::GetKnownLanguageTag("pl-PL"));

  EXPECT_FALSE(country.requires_state());
  EXPECT_TRUE(
      country.IsAddressFieldSettingAccessible(FieldType::ADDRESS_HOME_STATE));
}

// Verifies that `PrimaryLanguageForCountryCode()` infers the likely primary
// language tag for valid country codes (including aliases and script/region
// distinctions) and returns `std::nullopt` for unknown or empty codes.
TEST(AutofillCountryTest, PrimaryLanguageForCountryCode) {
  EXPECT_EQ(PrimaryLanguageForCountryCode("DE"),
            base::i18n::GetKnownLanguageTag("de"));
  EXPECT_EQ(PrimaryLanguageForCountryCode("de"),
            base::i18n::GetKnownLanguageTag("de"));
  EXPECT_EQ(PrimaryLanguageForCountryCode("PL"),
            base::i18n::GetKnownLanguageTag("pl"));
  EXPECT_EQ(PrimaryLanguageForCountryCode("US"),
            base::i18n::GetKnownLanguageTag("en"));
  EXPECT_EQ(PrimaryLanguageForCountryCode("GB"),
            base::i18n::GetKnownLanguageTag("en-GB"));
  EXPECT_EQ(PrimaryLanguageForCountryCode("UK"),
            base::i18n::GetKnownLanguageTag("en-GB"));
  EXPECT_EQ(PrimaryLanguageForCountryCode("BR"),
            base::i18n::GetKnownLanguageTag("pt"));
  EXPECT_EQ(PrimaryLanguageForCountryCode("PT"),
            base::i18n::GetKnownLanguageTag("pt-PT"));
  EXPECT_EQ(PrimaryLanguageForCountryCode("CN"),
            base::i18n::GetKnownLanguageTag("zh"));
  EXPECT_EQ(PrimaryLanguageForCountryCode("TW"),
            base::i18n::GetKnownLanguageTag("zh-TW"));
  EXPECT_EQ(PrimaryLanguageForCountryCode("JP"),
            base::i18n::GetKnownLanguageTag("ja"));

  EXPECT_EQ(PrimaryLanguageForCountryCode(""), std::nullopt);
  EXPECT_EQ(PrimaryLanguageForCountryCode("ZZ"), std::nullopt);
  EXPECT_EQ(PrimaryLanguageForCountryCode("INVALID"), std::nullopt);
}

struct GetCountryLookupLocalesTestCase {
  std::string_view test_name;
  std::string page_language;
  std::string_view app_locale;
  std::string geo_ip_country_code;
  std::string profile_country_code;
  std::vector<std::string_view> expected_locales;
};

using GetCountryLookupLocalesTest =
    testing::TestWithParam<GetCountryLookupLocalesTestCase>;

// Verifies that `GetCountryLookupLocales()` collects candidate locales in
// priority order (website language, app locale, GeoIP primary language,
// profile country primary language, English) while deduplicating equivalent
// tags (keeping the first occurrence) and omitting empty, undetermined, or
// unparsable inputs.
TEST_P(GetCountryLookupLocalesTest, ReturnsExpectedLocales) {
  const GetCountryLookupLocalesTestCase& test_case = GetParam();
  const base::i18n::LanguageTag app_locale =
      base::i18n::GetLanguageTagFromString(test_case.app_locale).value();
  const std::vector<base::i18n::LanguageTag> locales =
      test_case.profile_country_code.empty()
          ? GetCountryLookupLocales(
                LanguageCode(test_case.page_language), app_locale,
                GeoIpCountryCode(test_case.geo_ip_country_code))
          : GetCountryLookupLocales(
                LanguageCode(test_case.page_language), app_locale,
                GeoIpCountryCode(test_case.geo_ip_country_code),
                AddressCountryCode(test_case.profile_country_code));
  EXPECT_THAT(base::ToVector(locales, &base::i18n::LanguageTag::tag_string),
              testing::ElementsAreArray(test_case.expected_locales));
}

INSTANTIATE_TEST_SUITE_P(
    AutofillCountryTest,
    GetCountryLookupLocalesTest,
    testing::Values(
        GetCountryLookupLocalesTestCase{
            .test_name = "PriorityOrder",
            .page_language = "fr",
            .app_locale = "en-GB",
            .geo_ip_country_code = "PL",
            .profile_country_code = "DE",
            .expected_locales = {"fr", "en-GB", "pl", "de", "en-US"},
        },
        GetCountryLookupLocalesTestCase{
            .test_name = "SkipsExactDuplicates",
            .page_language = "de",
            .app_locale = "en-US",
            .geo_ip_country_code = "DE",
            .profile_country_code = "DE",
            .expected_locales = {"de", "en-US"},
        },
        GetCountryLookupLocalesTestCase{
            .test_name = "DeduplicatesCanonicalizedEnUsAndUs",
            .page_language = "en_US",
            .app_locale = "en-US",
            .geo_ip_country_code = "US",
            .expected_locales = {"en-US"},
        },
        GetCountryLookupLocalesTestCase{
            .test_name = "DeduplicatesUppercaseDeAndDeDe",
            .page_language = "DE",
            .app_locale = "de-DE",
            .geo_ip_country_code = "DE",
            .expected_locales = {"de", "en-US"},
        },
        GetCountryLookupLocalesTestCase{
            .test_name = "DeduplicatesZhCnAndCn",
            .page_language = "zh-CN",
            .app_locale = "en-US",
            .geo_ip_country_code = "CN",
            .expected_locales = {"zh-CN", "en-US"},
        },
        GetCountryLookupLocalesTestCase{
            .test_name = "DeduplicatesPtBrAndBr",
            .page_language = "pt-BR",
            .app_locale = "pt-BR",
            .geo_ip_country_code = "BR",
            .expected_locales = {"pt-BR", "en-US"},
        },
        GetCountryLookupLocalesTestCase{
            .test_name = "DeduplicatesZhHantAndTw",
            .page_language = "zh-Hant",
            .app_locale = "en-US",
            .geo_ip_country_code = "TW",
            .expected_locales = {"zh-Hant", "en-US"},
        },
        GetCountryLookupLocalesTestCase{
            .test_name = "KeepsZhTwAndCnDistinct",
            .page_language = "zh-TW",
            .app_locale = "en-US",
            .geo_ip_country_code = "CN",
            .expected_locales = {"zh-TW", "en-US", "zh"},
        },
        GetCountryLookupLocalesTestCase{
            .test_name = "OmitsUndetermined",
            .page_language = "und",
            .app_locale = "und",
            .expected_locales = {"en-US"},
        },
        GetCountryLookupLocalesTestCase{
            .test_name = "OmitsUndeterminedWithRegion",
            .page_language = "und-BR",
            .app_locale = "und",
            .expected_locales = {"en-US"},
        },
        GetCountryLookupLocalesTestCase{
            .test_name = "OmitsUnparsablePageLanguage",
            .page_language = "???",
            .app_locale = "und",
            .expected_locales = {"en-US"},
        }),
    [](const testing::TestParamInfo<GetCountryLookupLocalesTestCase>& info) {
      return std::string(info.param.test_name);
    });

}  // namespace
}  // namespace autofill
