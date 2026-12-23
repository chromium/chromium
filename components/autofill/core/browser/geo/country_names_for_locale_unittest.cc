// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/geo/country_names_for_locale.h"

#include <optional>
#include <string>
#include <utility>

#include "base/i18n/language_tag.h"
#include "base/i18n/tag_converters.h"
#include "base/i18n/test/scoped_icu_locale.h"
#include "base/strings/utf_string_conversions.h"
#include "build/build_config.h"
#include "components/autofill/core/common/autofill_constants.h"
#include "testing/gtest/include/gtest/gtest.h"

#if !BUILDFLAG(IS_IOS)
#include "ui/base/l10n/l10n_util.h"
#endif

namespace autofill {

namespace {

using base::ASCIIToUTF16;

// Test that the correct country code is returned for various locales.
TEST(CountryNamesForLocaleTest, GetCountryCode) {
  CountryNamesForLocale en_us_names(base::i18n::GetKnownLanguageTag("en-US"));
  EXPECT_EQ("US", en_us_names.GetCountryCode(u"United States"));

  CountryNamesForLocale de_names(base::i18n::GetKnownLanguageTag("de"));
  EXPECT_EQ("DE", de_names.GetCountryCode(u"Deutschland"));
}

// The behavior depends on the platform. On Android the locale reverts back to
// the standard locale.
#if !BUILDFLAG(IS_ANDROID)
// Test that an empty string is returned for an undetermined locale.
TEST(CountryNamesForLocaleTest, EmptyCountryCodeForEmptyLocale) {
  CountryNamesForLocale empty_locale_names(
      base::i18n::GetKnownLanguageTag("und"));
  EXPECT_EQ("", empty_locale_names.GetCountryCode(u"United States"));
}
#endif

// Test that an empty string is returned for an empty country name.
TEST(CountryNamesForLocaleTest, EmptyCountryCodeForEmptyCountryName) {
  CountryNamesForLocale de_names(base::i18n::GetKnownLanguageTag("de"));
  EXPECT_EQ("", de_names.GetCountryCode(u""));
}

// Test that an empty string is returned for an invalid country name.
TEST(CountryNamesForLocaleTest, EmptyCountryCodeForInvalidCountryName) {
  CountryNamesForLocale de_names(base::i18n::GetKnownLanguageTag("de"));
  EXPECT_EQ("", de_names.GetCountryCode(u"ThisISNotACountry"));
}

// Test that an empty string is returned for an oversized country name.
TEST(CountryNamesForLocaleTest, EmptyCountryCodeForOversizedCountryName) {
  CountryNamesForLocale en_us_names(base::i18n::GetKnownLanguageTag("en-US"));
  EXPECT_EQ("", en_us_names.GetCountryCode(
                    std::u16string(kMaxStringLength + 1, u'\uFDFA')));
}

// Test that an instance is correctly constructed using the move semantics.
TEST(CountryNamesForLocaleTest, MoveConstructor) {
  // Construct a working `CountryNamesForLocale` instance.
  CountryNamesForLocale de_names(base::i18n::GetKnownLanguageTag("de"));
  EXPECT_EQ("DE", de_names.GetCountryCode(u"Deutschland"));

  // Construct another instance using the move semantics.
  CountryNamesForLocale moved_names(std::move(de_names));

  // Test that the new instance returns the correct values.
  EXPECT_EQ("DE", moved_names.GetCountryCode(u"Deutschland"));
}

// Verifies that `FindCountryCodeForLocale()` resolves localized country names
// on demand (ignoring case and punctuation) and returns empty for undetermined,
// empty, invalid, or oversized inputs.
TEST(CountryNamesForLocaleTest, FindCountryCodeForLocale) {
  const base::i18n::LanguageTag de_locale =
      base::i18n::GetKnownLanguageTag("de");
  const base::i18n::LanguageTag pl_locale =
      base::i18n::GetKnownLanguageTag("pl");

  EXPECT_EQ(FindCountryCodeForLocale(u"Vereinigte Staaten", de_locale), "US");
  EXPECT_EQ(FindCountryCodeForLocale(u"vereinigte staaten", de_locale), "US");
  EXPECT_EQ(FindCountryCodeForLocale(u"St Lucia", de_locale), "LC");
  EXPECT_EQ(FindCountryCodeForLocale(u"Polen", de_locale), "PL");
  EXPECT_EQ(FindCountryCodeForLocale(u"Niemcy", pl_locale), "DE");
  EXPECT_EQ(FindCountryCodeForLocale(u"Stany Zjednoczone", pl_locale), "US");

  EXPECT_EQ(FindCountryCodeForLocale(u"United States",
                                     base::i18n::GetKnownLanguageTag("und")),
            "");
  const std::optional<base::i18n::LanguageTag> und_br_locale =
      base::i18n::GetLanguageTagFromString("und-BR");
  ASSERT_TRUE(und_br_locale.has_value());
  EXPECT_EQ(FindCountryCodeForLocale(u"United States", *und_br_locale), "");
  EXPECT_EQ(FindCountryCodeForLocale(u"", de_locale), "");
  EXPECT_EQ(FindCountryCodeForLocale(u" ", de_locale), "");
  EXPECT_EQ(FindCountryCodeForLocale(u"NotACountry", de_locale), "");
  EXPECT_EQ(FindCountryCodeForLocale(
                std::u16string(kMaxStringLength + 1, u'\uFDFA'), de_locale),
            "");
}

// Verifies that `FindCountryCodeForLocale()` ignores raw 2-letter ISO code
// fallbacks from `l10n_util::GetDisplayNameForCountry()`, so inputs like "N/A"
// do not match "NA" when punctuation is ignored by the collator.
TEST(CountryNamesForLocaleTest, FindCountryCodeForLocale_SkipsRawCodeFallback) {
  const std::optional<base::i18n::LanguageTag> unbundled_locale =
      base::i18n::GetLanguageTagFromString("qaa");
  ASSERT_TRUE(unbundled_locale.has_value());
  base::i18n::ScopedDefaultIcuLocale scoped_locale(*unbundled_locale);
#if !BUILDFLAG(IS_IOS)
  ASSERT_EQ(l10n_util::GetDisplayNameForCountry("NA", *unbundled_locale),
            u"NA");
#endif

  EXPECT_EQ(FindCountryCodeForLocale(u"N/A", *unbundled_locale), "");
  EXPECT_EQ(FindCountryCodeForLocale(u"no.", *unbundled_locale), "");
  EXPECT_EQ(FindCountryCodeForLocale(u"i.e.", *unbundled_locale), "");
  EXPECT_EQ(FindCountryCodeForLocale(u"NA", *unbundled_locale), "");
  EXPECT_EQ(FindCountryCodeForLocale(u"---", *unbundled_locale), "");
}

}  // namespace

}  // namespace autofill
