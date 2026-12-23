// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/geo/autofill_country.h"

#include <stddef.h>

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/fixed_flat_map.h"
#include "base/containers/map_util.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/i18n/icu4c_tag_converter.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/tag_converters.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/types/optional_ref.h"
#include "components/autofill/core/browser/country_type.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/geo/address_i18n.h"
#include "components/autofill/core/browser/geo/country_data.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_internals/log_message.h"
#include "components/autofill/core/common/language_code.h"
#include "components/autofill/core/common/logging/log_buffer.h"
#include "components/strings/grit/components_strings.h"
#include "third_party/icu/source/common/unicode/locid.h"
#include "third_party/icu/source/common/unicode/utypes.h"
#include "third_party/libaddressinput/messages.h"
#include "third_party/libaddressinput/src/cpp/include/libaddressinput/address_field.h"
#include "third_party/libaddressinput/src/cpp/include/libaddressinput/address_metadata.h"
#include "ui/base/l10n/l10n_util.h"

namespace autofill {
namespace {

// Mapping of fields needed for identifying libaddressinput fields that
// considered required in Autofill.
constexpr auto kRequiredFieldMapping =
    base::MakeFixedFlatMap<FieldType, RequiredFieldsForAddressImport>(
        {{FieldType::ADDRESS_HOME_STATE,
          RequiredFieldsForAddressImport::ADDRESS_REQUIRES_STATE},
         {FieldType::ADDRESS_HOME_CITY,
          RequiredFieldsForAddressImport::ADDRESS_REQUIRES_CITY},
         {FieldType::ADDRESS_HOME_STREET_ADDRESS,
          RequiredFieldsForAddressImport::ADDRESS_REQUIRES_LINE1},
         {FieldType::ADDRESS_HOME_ZIP,
          RequiredFieldsForAddressImport::ADDRESS_REQUIRES_ZIP}});

// Returns a minimized ICU locale key for deduplicating equivalent tags (e.g.,
// "en-US" and "en", "zh-CN" and "zh", "pt-BR" and "pt", "zh-Hant" and "zh-TW")
// while letting callers preserve the original first-seen `LanguageTag`.
std::string MinimizedLocaleKey(const base::i18n::LanguageTag& locale) {
  icu::Locale icu_locale =
      base::i18n::IcuLocaleConverter::GetInstance().FromLanguageTag(locale);
  if (icu_locale.isBogus()) {
    return std::string(locale.tag_string());
  }
  UErrorCode status = U_ZERO_ERROR;
  icu_locale.minimizeSubtags(status);
  if (U_FAILURE(status) || icu_locale.isBogus()) {
    return std::string(locale.tag_string());
  }
  return icu_locale.getBaseName();
}

}  // namespace

AutofillCountry::AutofillCountry(
    std::u16string_view country_code,
    base::optional_ref<const base::i18n::LanguageTag> locale)
    : AutofillCountry(base::UTF16ToUTF8(country_code), locale) {}

AutofillCountry::AutofillCountry(
    std::string_view country_code,
    base::optional_ref<const base::i18n::LanguageTag> locale) {
  CountryDataMap* country_data_map = CountryDataMap::GetInstance();

  // If the country code is an alias (e.g. "GB" for "UK") expand the country
  // code.
  country_code_ = country_data_map->HasCountryCodeAlias(country_code)
                      ? country_data_map->GetCountryCodeForAlias(country_code)
                      : country_code;

  required_fields_for_address_import_ =
      country_data_map->GetRequiredFieldsForAddressImport(country_code_);

  // Translate the country name by the supplied local.
  if (locale) {
    name_ = l10n_util::GetDisplayNameForCountry(country_code_, *locale);
  }
}

AutofillCountry::~AutofillCountry() = default;

// static
std::string AutofillCountry::CountryCodeForLocale(
    const base::i18n::LanguageTag& locale) {
  // Add likely subtags to the locale. In particular, add any likely country
  // subtags -- e.g. for locales like "ru" that only include the language.
  // `icu::Locale` owns its storage, so the maximized locale ID, which may
  // include variants and keywords (e.g. "en_Latn_US@calendar=gregorian"), can
  // never overflow a fixed-size buffer. On failure, `icu_locale` is left
  // unchanged and `getCountry()` returns the input's region, if any.
  icu::Locale icu_locale =
      base::i18n::IcuLocaleConverter::GetInstance().FromLanguageTag(locale);
  UErrorCode status = U_ZERO_ERROR;
  icu_locale.addLikelySubtags(status);

  // Extract the country code.
  std::string country_code = icu_locale.getCountry();

  // Default to the United States if we have no better guess.
  if (!CountryDataMap::GetInstance()->HasCountryCode(country_code)) {
    return "US";
  }

  return country_code;
}

// static
AddressCountryCode AutofillCountry::GetDefaultCountryCodeForNewAddress(
    const GeoIpCountryCode& geo_ip_country_code,
    const base::i18n::LanguageTag& locale) {
  // Capitalize the country code, because some APIs might not allow the usage of
  // lowercase country codes.
  return AddressCountryCode(
      base::ToUpperASCII(geo_ip_country_code.value().empty()
                             ? AutofillCountry::CountryCodeForLocale(locale)
                             : geo_ip_country_code.value()));
}

// Prints a formatted log of a |AutofillCountry| to a |LogBuffer|.
LogBuffer& operator<<(LogBuffer& buffer, const AutofillCountry& country) {
  buffer << LogMessage::kImportAddressProfileFromFormAddressRequirements;
  buffer << Tag{"div"} << Attrib{"class", "country_data"};
  buffer << Tag{"table"};
  buffer << Tr{} << "Country code:" << country.country_code();
  buffer << Tr{} << "Country name:" << country.name();
  buffer << Tr{} << "State required:" << country.requires_state();
  buffer << Tr{} << "Zip required:" << country.requires_zip();
  buffer << Tr{} << "City required:" << country.requires_city();
  buffer << CTag{"table"};
  buffer << CTag{"div"};
  buffer << CTag{};
  return buffer;
}

base::span<const AutofillCountry::AddressFormatExtension>
AutofillCountry::address_format_extensions() const {
  // TODO(crbug.com/40216312): Extend more countries. FR and GB already have
  // overwrites, because libaddressinput already provides string literals.
  static constexpr std::array<AddressFormatExtension, 2> kFrExtensions{
      {{.type = FieldType::ADDRESS_HOME_STATE,
        .label_id = IDS_LIBADDRESSINPUT_PROVINCE,
        .placed_after = FieldType::ADDRESS_HOME_CITY,
        .separator_before_label = "\n",
        .large_sized = true},
       {.type = FieldType::ADDRESS_HOME_DEPENDENT_LOCALITY,
        .label_id = IDS_AUTOFILL_ADDRESS_EDIT_DIALOG_FRENCH_LOCALITY_2,
        .placed_after = FieldType::ADDRESS_HOME_STREET_ADDRESS,
        .separator_before_label = "\n",
        .large_sized = true}}};
  static constexpr std::array<AddressFormatExtension, 1> kGbExtensions{
      {{.type = FieldType::ADDRESS_HOME_STATE,
        .label_id = IDS_LIBADDRESSINPUT_COUNTY,
        .placed_after = FieldType::ADDRESS_HOME_ZIP,
        .separator_before_label = "\n",
        .large_sized = true}}};
  static constexpr std::array<AddressFormatExtension, 1> kMxExtensions{
      {{.type = FieldType::ADDRESS_HOME_ADMIN_LEVEL2,
        .label_id = IDS_AUTOFILL_ADDRESS_EDIT_DIALOG_HISPANIC_MUNICIPIO,
        .placed_after = FieldType::ADDRESS_HOME_DEPENDENT_LOCALITY,
        .separator_before_label = "\n",
        .large_sized = true}}};
  static constexpr std::array<AddressFormatExtension, 1> kDeExtensions{
      {{.type = FieldType::ADDRESS_HOME_STATE,
        .label_id = IDS_LIBADDRESSINPUT_STATE,
        .placed_after = FieldType::ADDRESS_HOME_CITY,
        .separator_before_label = " "}}};
  static constexpr std::array<AddressFormatExtension, 1> kPlExtensions{
      {{.type = FieldType::ADDRESS_HOME_STATE,
        .label_id = IDS_LIBADDRESSINPUT_STATE,
        .placed_after = FieldType::ADDRESS_HOME_CITY,
        .separator_before_label = "\n",
        .large_sized = true}}};
  static constexpr std::array<AddressFormatExtension, 1> kJpExtensions{
      {{.type = FieldType::ALTERNATIVE_FULL_NAME,
        .label_id = IDS_AUTOFILL_ADDRESS_EDIT_DIALOG_JAPANESE_ALTERNATIVE_NAME,
        .placed_after = FieldType::NAME_FULL,
        .separator_before_label = "\n",
        .large_sized = true}}};

  static constexpr auto kExtensions =
      base::MakeFixedFlatMap<std::string_view,
                             base::span<const AddressFormatExtension>>(
          {{"DE", kDeExtensions},
           {"FR", kFrExtensions},
           {"GB", kGbExtensions},
           {"JP", kJpExtensions},
           {"MX", kMxExtensions},
           {"PL", kPlExtensions}});

  if (const base::span<const AddressFormatExtension>* country_extensions =
          base::FindOrNull(kExtensions, country_code_)) {
    return *country_extensions;
  }
  return {};
}

bool AutofillCountry::IsAddressFieldSettingAccessible(
    FieldType field_type) const {
  ::i18n::addressinput::AddressField libaddressinput_field;
  bool is_valid_field = i18n::FieldForType(field_type, &libaddressinput_field);
  // Check if `field_type` is part of libaddressinput's native address format
  // or part of the Autofill's address extensions.
  return (is_valid_field && ::i18n::addressinput::IsFieldUsed(
                                libaddressinput_field, country_code_)) ||
         std::ranges::contains(
             address_format_extensions(), field_type,
             [](const AddressFormatExtension& rule) { return rule.type; });
}

bool AutofillCountry::IsAddressFieldRequired(FieldType field_type) const {
  const auto* mapping = base::FindOrNull(kRequiredFieldMapping, field_type);
  return mapping && (required_fields_for_address_import_ & *mapping);
}

std::optional<base::i18n::LanguageTag> PrimaryLanguageForCountryCode(
    std::string_view country_code) {
  if (country_code.empty()) {
    return std::nullopt;
  }

  std::string normalized_code = base::ToUpperASCII(country_code);
  const CountryDataMap* country_data_map = CountryDataMap::GetInstance();
  if (country_data_map->HasCountryCodeAlias(normalized_code)) {
    normalized_code =
        std::string(country_data_map->GetCountryCodeForAlias(normalized_code));
  }
  if (!country_data_map->HasCountryCode(normalized_code)) {
    return std::nullopt;
  }

  // `minimizeSubtags()` maximizes "und-<CC>" first to infer the most likely
  // language and script, then drops redundant subtags while retaining
  // meaningful distinctions (e.g., "TW" -> "zh-TW", "PT" -> "pt-PT").
  icu::Locale icu_locale("und", normalized_code.c_str());
  UErrorCode status = U_ZERO_ERROR;
  icu_locale.minimizeSubtags(status);
  if (U_FAILURE(status)) {
    return std::nullopt;
  }

  base::i18n::LanguageTag tag =
      base::i18n::IcuLocaleConverter::GetInstance().ToLanguageTag(icu_locale);
  if (tag.language_subtag() == "und") {
    return std::nullopt;
  }
  return tag;
}

std::vector<base::i18n::LanguageTag> GetCountryLookupLocales(
    const LanguageCode& page_language,
    const base::i18n::LanguageTag& app_locale,
    const GeoIpCountryCode& geo_ip_country_code,
    const AddressCountryCode& profile_country_code) {
  std::vector<base::i18n::LanguageTag> locales;
  locales.reserve(5);

  const auto add_locale = [&](std::optional<base::i18n::LanguageTag> locale) {
    if (!locale || locale->language_subtag() == "und") {
      return;
    }
    if (!std::ranges::contains(locales, MinimizedLocaleKey(*locale),
                               &MinimizedLocaleKey)) {
      locales.push_back(std::move(*locale));
    }
  };

  if (!page_language.value().empty()) {
    add_locale(base::i18n::GetLanguageTagFromString(page_language.value()));
  }
  add_locale(app_locale);
  add_locale(PrimaryLanguageForCountryCode(geo_ip_country_code.value()));
  add_locale(PrimaryLanguageForCountryCode(profile_country_code.value()));
  add_locale(base::i18n::GetKnownLanguageTag("en-US"));

  return locales;
}

}  // namespace autofill
