// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/geo/country_names.h"

#include <array>
#include <string>
#include <string_view>
#include <utility>

#include "base/i18n/language_tag.h"
#include "base/strings/utf_string_conversions.h"
#include "components/autofill/core/browser/geo/country_data.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/icu/source/common/unicode/locid.h"

using base::ASCIIToUTF16;

namespace autofill {
namespace {

class TestCountryNames : public CountryNames {
 public:
  explicit TestCountryNames(const base::i18n::LanguageTag& locale)
      : CountryNames(locale) {}

  ~TestCountryNames() = default;
};

// Test mapping of localized country names to country codes.
TEST(CountryNamesTest, GetCountryCode_BasicMapping) {
  TestCountryNames en_us_names(base::i18n::GetKnownLanguageTag("en-US"));
  EXPECT_EQ(en_us_names.GetCountryCode(u"United States"), "US");
  EXPECT_EQ(en_us_names.GetCountryCode(u"Canada"), "CA");
  EXPECT_EQ(en_us_names.GetCountryCode(u"Czech Republic"), "CZ");
}

TEST(CountryNamesTest, GetCountryCode_CaseInsensitiveMapping) {
  EXPECT_EQ(TestCountryNames(base::i18n::GetKnownLanguageTag("en-US"))
                .GetCountryCode(u"united states"),
            "US");
}

TEST(CountryNamesTest, GetCountryCode_CodesMapToThemselves) {
  TestCountryNames en_us_names(base::i18n::GetKnownLanguageTag("en-US"));
  TestCountryNames fr_ca_names(base::i18n::GetKnownLanguageTag("fr-CA"));
  EXPECT_EQ(en_us_names.GetCountryCode(u"US"), "US");
  EXPECT_EQ(en_us_names.GetCountryCode(u"hu"), "HU");
  EXPECT_EQ(fr_ca_names.GetCountryCode(u"CA"), "CA");
  EXPECT_EQ(fr_ca_names.GetCountryCode(u"mx"), "MX");
}

TEST(CountryNamesTest, GetCountryCode_BasicSynonyms) {
  TestCountryNames en_us_names(base::i18n::GetKnownLanguageTag("en-US"));
  EXPECT_EQ(en_us_names.GetCountryCode(u"United States of America"), "US");
  EXPECT_EQ(en_us_names.GetCountryCode(u"USA"), "US");
}

TEST(CountryNamesTest, GetCountryCode_OtherLocales) {
  EXPECT_EQ(TestCountryNames(base::i18n::GetKnownLanguageTag("es"))
                .GetCountryCode(u"Estados Unidos"),
            "US");
  EXPECT_EQ(TestCountryNames(base::i18n::GetKnownLanguageTag("it"))
                .GetCountryCode(u"Italia"),
            "IT");
  EXPECT_EQ(TestCountryNames(base::i18n::GetKnownLanguageTag("nl"))
                .GetCountryCode(u"duitsland"),
            "DE");
}

TEST(CountryNamesTest, GetCountryCode_EnUsFallback) {
  TestCountryNames es_names(base::i18n::GetKnownLanguageTag("es"));
  EXPECT_EQ(es_names.GetCountryCode(u"United States"), "US");
  EXPECT_EQ(es_names.GetCountryCode(u"united states"), "US");
  EXPECT_EQ(es_names.GetCountryCode(u"USA"), "US");
}

TEST(CountryNamesTest, GetCountryCode_EmptyString) {
  TestCountryNames en_us_names(base::i18n::GetKnownLanguageTag("en-US"));
  EXPECT_EQ(en_us_names.GetCountryCode(u""), "");
}

// Tests that native names of countries are mapped to their country codes
// even if the locale does not match (e.g. "Deutschland" is not the en_US
// representation of "Germany").
TEST(CountryNamesTest, GetCountryCode_NativeNames_Uppercase) {
  TestCountryNames en_us_names(base::i18n::GetKnownLanguageTag("en-US"));
  // German, uppercase
  EXPECT_EQ(en_us_names.GetCountryCode(u"DEUTSCHLAND"), "DE");
  // Greek, uppercase
  EXPECT_EQ(en_us_names.GetCountryCode(u"ΕΛΛΆΔΑ"), "GR");
  // Russian, uppercase
  EXPECT_EQ(en_us_names.GetCountryCode(u"РОССИЯ"), "RU");
  // Japanese, no case, should still work.
  EXPECT_EQ(en_us_names.GetCountryCode(u"日本"), "JP");
}

// Tests that country native names are correctly mapped even in lowercase.
// The native names are stored in uppercase so this test ensures that the
// international uppercasing works as expected.
TEST(CountryNamesTest, GetCountryCode_NativeNames_Lowercase) {
  TestCountryNames en_us_names(base::i18n::GetKnownLanguageTag("en-US"));
  EXPECT_EQ(en_us_names.GetCountryCode(u"Deutschland"), "DE");
  EXPECT_EQ(en_us_names.GetCountryCode(u"España"), "ES");
  EXPECT_EQ(en_us_names.GetCountryCode(u"France"), "FR");
  EXPECT_EQ(en_us_names.GetCountryCode(u"ελλάδα"), "GR");
  EXPECT_EQ(en_us_names.GetCountryCode(u"россия"), "RU");
  // Japanese, no case, should still work.
  EXPECT_EQ(en_us_names.GetCountryCode(u"日本"), "JP");
}

// Test mapping of an empty country name to an country code.
TEST(CountryNamesTest, EmptyCountryNameHasEmptyCountryCode) {
  std::string country_code =
      TestCountryNames(base::i18n::GetKnownLanguageTag("en"))
          .GetCountryCode(std::u16string());
  EXPECT_TRUE(country_code.empty()) << country_code;
}

// Verifies that ISO 3166-1 alpha-3 codes map to their alpha-2 country codes
// case-insensitively across all supported countries with an ICU alpha-3 code.
TEST(CountryNamesTest, GetCountryCode_Iso3CountryCodes) {
  TestCountryNames en_us_names(base::i18n::GetKnownLanguageTag("en-US"));
  EXPECT_EQ(en_us_names.GetCountryCode(u"DEU"), "DE");
  EXPECT_EQ(en_us_names.GetCountryCode(u"deu"), "DE");
  EXPECT_EQ(en_us_names.GetCountryCode(u"POL"), "PL");
  EXPECT_EQ(en_us_names.GetCountryCode(u"FRA"), "FR");
  EXPECT_EQ(en_us_names.GetCountryCode(u"GBR"), "GB");
  EXPECT_EQ(en_us_names.GetCountryCode(u"JPN"), "JP");

  for (const FixedCountryCode& country_code :
       CountryDataMap::GetInstance()->country_codes()) {
    const std::string iso3_code =
        icu::Locale(nullptr, std::string(country_code).c_str())
            .getISO3Country();
    if (!iso3_code.empty()) {
      EXPECT_EQ(en_us_names.GetCountryCode(ASCIIToUTF16(iso3_code)),
                std::string_view(country_code));
    }
  }
}

// Verifies that `GetCountryCodeWithFallbackLocales()` falls back to scanning
// `fallback_locales` in order when the country name is not recognized by
// `GetCountryCode()`.
TEST(CountryNamesTest, GetCountryCodeWithFallbackLocales) {
  TestCountryNames en_us_names(base::i18n::GetKnownLanguageTag("en-US"));

  // Not recognized in en-US or native names alone.
  EXPECT_EQ(en_us_names.GetCountryCode(u"Vereinigte Staaten"), "");
  EXPECT_EQ(en_us_names.GetCountryCode(u"Polen"), "");
  EXPECT_EQ(en_us_names.GetCountryCode(u"Niemcy"), "");

  const std::array<base::i18n::LanguageTag, 3> locales = {
      base::i18n::GetKnownLanguageTag("und"),
      base::i18n::GetKnownLanguageTag("de"),
      base::i18n::GetKnownLanguageTag("pl"),
  };

  // Resolved via German and Polish fallback locales.
  EXPECT_EQ(en_us_names.GetCountryCodeWithFallbackLocales(u"Vereinigte Staaten",
                                                          locales),
            "US");
  EXPECT_EQ(en_us_names.GetCountryCodeWithFallbackLocales(u"Polen", locales),
            "PL");
  EXPECT_EQ(en_us_names.GetCountryCodeWithFallbackLocales(u"Niemcy", locales),
            "DE");
  // Common codes, native names, and English continue to work.
  EXPECT_EQ(en_us_names.GetCountryCodeWithFallbackLocales(u"DEU", locales),
            "DE");
  EXPECT_EQ(
      en_us_names.GetCountryCodeWithFallbackLocales(u"United States", locales),
      "US");
  // Unrecognized names return empty.
  EXPECT_EQ(en_us_names.GetCountryCodeWithFallbackLocales(u"Atlantis", locales),
            "");
}

}  // namespace
}  // namespace autofill
