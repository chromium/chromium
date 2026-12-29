// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/ui/autofill_ai/localized_date_util.h"

#include <array>
#include <optional>
#include <string>
#include <string_view>

#include "base/containers/fixed_flat_map.h"
#include "base/containers/map_util.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/test/scoped_icu_locale.h"
#include "build/blink_buildflags.h"
#include "build/build_config.h"
#include "components/autofill/core/browser/autofill_format_string.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_instance.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_type.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_type_names.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/proto/server.pb.h"
#include "components/autofill/core/browser/test_utils/entity_data_test_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace autofill {
namespace {

using ::testing::Optional;

// Returns a flight departure date attribute with the given `value`, which is
// parsed according to the date format string `format`.
AttributeInstance CreateDepartureDate(std::u16string value,
                                      std::u16string format) {
  using enum AttributeTypeName;
  AttributeInstance attribute((AttributeType(kFlightReservationDepartureDate)));
  attribute.SetInfo(FLIGHT_RESERVATION_DEPARTURE_DATE, value,
                    /*app_locale=*/base::i18n::GetKnownLanguageTag("und"),
                    AutofillFormatString(format, FormatString_Type_DATE),
                    VerificationStatus::kObserved);
  return attribute;
}

struct LocalizedDateTestCase {
  base::i18n::LanguageTag locale;
  std::u16string expected_date;
};

class MaybeGetLocalizedDateTest
    : public testing::TestWithParam<LocalizedDateTestCase> {};

// Tests that MaybeGetLocalizedDate() formats a date attribute according to the
// default ICU locale.
TEST_P(MaybeGetLocalizedDateTest, FormatsDateForDefaultIcuLocale) {
  using enum AttributeTypeName;
  base::i18n::ScopedDefaultIcuLocale scoped_locale(GetParam().locale);
  EntityInstance entity =
      test::GetPassportEntityInstance({.expiry_date = u"2025-12-30"});
  const AttributeInstance& expiry_date =
      entity.attribute(AttributeType(kPassportExpirationDate)).value();

  EXPECT_THAT(MaybeGetLocalizedDate(expiry_date),
              Optional(GetParam().expected_date));
}

INSTANTIATE_TEST_SUITE_P(
    LocalizedDateUtilTest,
    MaybeGetLocalizedDateTest,
    testing::Values(
        LocalizedDateTestCase{base::i18n::GetKnownLanguageTag("en-US"),
                              u"Dec 30, 2025"},
        LocalizedDateTestCase{base::i18n::GetKnownLanguageTag("en-GB"),
                              u"30 Dec 2025"},
        LocalizedDateTestCase{base::i18n::GetKnownLanguageTag("de-DE"),
                              u"30.12.2025"},
        LocalizedDateTestCase{base::i18n::GetKnownLanguageTag("fr-FR"),
                              u"30 déc. 2025"}));

// Tests that MaybeGetLocalizedDate() returns std::nullopt for attributes that
// are not dates.
TEST(LocalizedDateUtilTest, MaybeGetLocalizedDate_NotADate) {
  using enum AttributeTypeName;
  EntityInstance entity = test::GetPassportEntityInstance();
  const AttributeInstance& name =
      entity.attribute(AttributeType(kPassportName)).value();

  EXPECT_EQ(MaybeGetLocalizedDate(name), std::nullopt);
}

// Tests that MaybeGetLocalizedMonthDay() returns the localized month and day
// across all Chrome UI platform locales (ui_l10n::GetPlatformLanguageTags()).
TEST(LocalizedDateUtilTest, MaybeGetLocalizedMonthDay_AllPlatformLocales) {
  constexpr auto kPlatformLocales = std::to_array<base::i18n::LanguageTag>({
#define PLATFORM_LOCALE(locale) base::i18n::GetKnownLanguageTag(#locale),
#include "ui/base/l10n/l10n_util_locales_list.inc"
#undef PLATFORM_LOCALE
  });

  constexpr std::u16string_view kDateInIso = u"2028-12-07";

  // The expected localized versions of `kDateInIso`.
  // This is a superset of all_chrome_locales from build/config/locales.gni.
  // There are two limitations:
  // (1) Each platform supports only a subset of these locales.
  //     Therefore, further down below, the test only compares the locales from
  //     `kPlatformLocales`.
  // (2) On some platforms, the expectations differ, mostly because Chrome
  //     strips the ICU calendar data for some locales. For these cases, the
  //     test modifies the expectations down below.
  auto expected_dates =
      base::MakeFixedFlatMap<std::string_view, std::u16string_view>({
          {"af", u"7 Des."},        // Afrikaans
          {"am", u"ዲሴም 7"},         // Amharic
          {"ar", u"7 ديسمبر"},      // Arabic
          {"ar-XB", u"7 ديسمبر"},   // RTL Pseudolocale
          {"as", u"৭ ডিচে"},        // Assamese
          {"az", u"7 dek"},         // Azerbaijani
          {"be", u"7 сне"},         // Belarusian
          {"bg", u"7.12"},          // Bulgarian
          {"bn", u"৭ ডিসে"},        // Bengali
          {"bs", u"7. dec"},        // Bosnian
          {"ca", u"7 de des."},     // Catalan
          {"cs", u"7. 12."},        // Czech
          {"cy", u"7 Rhag"},        // Welsh
          {"da", u"7. dec."},       // Danish
          {"de", u"7. Dez."},       // German
          {"el", u"7 Δεκ"},         // Greek
          {"en", u"Dec 7"},         // English
          {"en-GB", u"7 Dec"},      // English (UK)
          {"en-US", u"Dec 7"},      // English (US)
          {"en-XA", u"Dec 7"},      // Long strings Pseudolocale
          {"es", u"7 dic"},         // Spanish
          {"es-419", u"7 dic"},     // Spanish (Latin America)
          {"es-MX", u"7 dic"},      // Spanish (Mexico)
          {"et", u"7. dets"},       // Estonian
          {"eu", u"abe. 7(a)"},     // Basque
          {"fa", u"۱۷ آذر"},        // Persian
          {"fi", u"7.12."},         // Finnish
          {"fil", u"Dis 7"},        // Filipino
          {"fr", u"7 déc."},        // French
          {"fr-CA", u"7 déc."},     // French (Canada)
          {"gl", u"7 de dec."},     // Galician
          {"gu", u"7 ડિસે"},         // Gujarati
          {"he", u"7 בדצמ׳"},       // Hebrew
          {"hi", u"7 दिस॰"},        // Hindi
          {"hr", u"7. pro"},        // Croatian
          {"hu", u"dec. 7."},       // Hungarian
          {"hy", u"7 դեկ"},         // Armenian
          {"id", u"7 Des"},         // Indonesian
          {"is", u"7. des."},       // Icelandic
          {"it", u"7 dic"},         // Italian
          {"ja", u"12月7日"},       // Japanese
          {"ka", u"7 დეკ"},         // Georgian
          {"kk", u"7 жел."},        // Kazakh
          {"km", u"7 ធ្នូ"},          // Khmer
          {"kn", u"7 ಡಿಸೆಂ"},         // Kannada
          {"ko", u"12월 7일"},      // Korean
          {"ky", u"7-дек."},        // Kyrgyz
          {"lo", u"7 ທ.ວ."},        // Lao
          {"lt", u"12-07"},         // Lithuanian
          {"lv", u"7. dec."},       // Latvian
          {"mk", u"7 дек."},        // Macedonian
          {"ml", u"ഡിസം 7"},        // Malayalam
          {"mn", u"12-р сарын 7"},  // Mongolian
          {"mr", u"७ डिसें"},         // Marathi
          {"ms", u"7 Dis"},         // Malay
          {"my", u"ဒီ ၇"},           // Burmese
          {"nb", u"7. des."},       // Norwegian (Bokmal)
          {"ne", u"डिसेम्बर ७"},      // Nepali
          {"nl", u"7 dec"},         // Dutch
          {"or", u"ଡିସେମ୍ବର 7"},      // Odia
          {"pa", u"7 ਦਸੰ"},          // Punjabi
          {"pl", u"7 gru"},         // Polish
          {"pt", u"7 de dez."},     // Portuguese
          {"pt-BR", u"7 de dez."},  // Portuguese (Brazil)
          {"pt-PT", u"7/12"},       // Portuguese (Portugal)
          {"ro", u"7 dec."},        // Romanian
          {"ru", u"7 дек."},        // Russian
          {"si", u"උඳුවප් 7"},        // Sinhala
          {"sk", u"7. 12."},        // Slovak
          {"sl", u"7. dec."},       // Slovenian
          {"sq", u"7 dhj"},         // Albanian
          {"sr", u"7. дец"},        // Serbian
          {"sr-Latn", u"7. dec"},   // Serbian (Latin)
          {"sv", u"7 dec."},        // Swedish
          {"sw", u"7 Des"},         // Swahili
          {"ta", u"டிச. 7"},        // Tamil
          {"te", u"7 డిసెం"},         // Telugu
          {"th", u"7 ธ.ค."},        // Thai
          {"tr", u"7 Ara"},         // Turkish
          {"uk", u"7 груд."},       // Ukrainian
          {"ur", u"7 دسمبر"},       // Urdu
          {"uz", u"7-dek"},         // Uzbek
          {"vi", u"7 thg 12"},      // Vietnamese
          {"zh-CN", u"12月7日"},    // Chinese (China)
          {"zh-HK", u"12月7日"},    // Chinese (Hong Kong)
          {"zh-TW", u"12月7日"},    // Chinese (Taiwan)
          {"zu", u"Dis 7"},         // Zulu
      });

  // On some platforms, Chrome ships `.pak` UI strings for certain locales
  // (so they appear in `l10n_util_locales_list.inc`), but strips or alters
  // their ICU data in `third_party/icu/filters/{android,chromeos,ios}.json`
  // to save binary size.
  constexpr std::u16string_view kRootLocaleDate [[maybe_unused]] = u"M12 7";
#if BUILDFLAG(IS_ANDROID)
  expected_dates.at("as") = u"Dec 7";         // Assamese
  expected_dates.at("be") = kRootLocaleDate;  // Belarusian
  expected_dates.at("bs") = kRootLocaleDate;  // Bosnian
  expected_dates.at("or") = kRootLocaleDate;  // Odia
#elif BUILDFLAG(IS_CHROMEOS)
  expected_dates.at("mn") = kRootLocaleDate;  // Mongolian
#elif BUILDFLAG(IS_IOS) && BUILDFLAG(USE_BLINK)
  expected_dates.at("gl") = kRootLocaleDate;  // Galician
  expected_dates.at("or") = kRootLocaleDate;  // Odia
  expected_dates.at("pa") = kRootLocaleDate;  // Punjabi
#elif BUILDFLAG(IS_IOS) && !BUILDFLAG(USE_BLINK)
  expected_dates.at("bn") = kRootLocaleDate;    // Bengali
  expected_dates.at("fa") = u"۱۷ سپتامبر";      // Persian
  expected_dates.at("gl") = kRootLocaleDate;    // Galician
  expected_dates.at("gu") = kRootLocaleDate;    // Gujarati
  expected_dates.at("kn") = kRootLocaleDate;    // Kannada
  expected_dates.at("ml") = kRootLocaleDate;    // Malayalam
  expected_dates.at("mr") = kRootLocaleDate;    // Marathi
  expected_dates.at("ms") = kRootLocaleDate;    // Malay
  expected_dates.at("or") = kRootLocaleDate;    // Odia
  expected_dates.at("pa") = kRootLocaleDate;    // Punjabi
  expected_dates.at("ta") = kRootLocaleDate;    // Tamil
  expected_dates.at("te") = kRootLocaleDate;    // Telugu
  expected_dates.at("th") = u"7 ├เดือน: ธ.ค.┤";  // Thai
  expected_dates.at("ur") = kRootLocaleDate;    // Urdu
#endif

  const AttributeInstance departure_date =
      CreateDepartureDate(std::u16string(kDateInIso), u"YYYY-MM-DD");

  // We loop over `kPlatformLocales`, not `expected_dates`, so that we limit
  // ourselves to those locales supported by the platform.
  for (base::i18n::LanguageTag locale : kPlatformLocales) {
    SCOPED_TRACE(testing::Message() << "Locale: " << locale.tag_string());

    const std::u16string_view* expected_date =
        base::FindOrNull(expected_dates, locale.tag_string());
    ASSERT_NE(expected_date, nullptr);

    EXPECT_THAT(MaybeGetLocalizedMonthDay(departure_date, locale),
                Optional(std::u16string(*expected_date)));
  }
}

// Tests that MaybeGetLocalizedMonthDay() returns std::nullopt for incomplete
// dates.
TEST(LocalizedDateUtilTest, MaybeGetLocalizedMonthDay_IncompleteDate) {
  const AttributeInstance departure_date =
      CreateDepartureDate(u"12/2022", u"MM/YYYY");

  EXPECT_EQ(MaybeGetLocalizedMonthDay(departure_date,
                                      base::i18n::GetKnownLanguageTag("en-US")),
            std::nullopt);
}

// Tests that MaybeGetLocalizedMonthDay() returns std::nullopt for attributes
// that are not dates.
TEST(LocalizedDateUtilTest, MaybeGetLocalizedMonthDay_NotADate) {
  using enum AttributeTypeName;
  EntityInstance entity = test::GetPassportEntityInstance();
  const AttributeInstance& name =
      entity.attribute(AttributeType(kPassportName)).value();

  EXPECT_EQ(
      MaybeGetLocalizedMonthDay(name, base::i18n::GetKnownLanguageTag("en-US")),
      std::nullopt);
}

}  // namespace
}  // namespace autofill
