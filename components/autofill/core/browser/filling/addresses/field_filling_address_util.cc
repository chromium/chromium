// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/filling/addresses/field_filling_address_util.h"

#include <stdint.h>

#include <algorithm>
#include <optional>
#include <string>
#include <utility>

#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/i18n/language_tag.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/string_split.h"
#include "base/strings/utf_string_conversions.h"
#include "components/autofill/core/browser/autofill_field.h"
#include "components/autofill/core/browser/country_type.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_profile.h"
#include "components/autofill/core/browser/data_model/data_model_util.h"
#include "components/autofill/core/browser/data_model/transliterator.h"
#include "components/autofill/core/browser/data_quality/addresses/address_normalizer.h"
#include "components/autofill/core/browser/data_quality/autofill_data_util.h"
#include "components/autofill/core/browser/field_type_util.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/filling/field_filling_util.h"
#include "components/autofill/core/browser/geo/autofill_country.h"
#include "components/autofill/core/browser/geo/phone_number_i18n.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/form_field_data.h"
#include "third_party/libaddressinput/src/cpp/include/libaddressinput/address_data.h"
#include "third_party/libaddressinput/src/cpp/include/libaddressinput/address_formatter.h"

namespace autofill {

namespace {

// Returns appropriate street address for `field`. Translates newlines into
// equivalent separators when necessary, i.e. when filling a single-line field.
// The separators depend on `address_language_code`.
std::u16string GetStreetAddressForInput(
    const std::u16string& address_value,
    const std::string& address_language_code,
    FormControlType form_control_type) {
  if (form_control_type == FormControlType::kTextArea) {
    return address_value;
  }
  ::i18n::addressinput::AddressData address_data;
  address_data.language_code = address_language_code;
  address_data.address_line =
      base::SplitString(base::UTF16ToUTF8(address_value), "\n",
                        base::TRIM_WHITESPACE, base::SPLIT_WANT_ALL);
  std::string line;
  ::i18n::addressinput::GetStreetAddressLinesAsSingleLine(address_data, &line);
  return base::UTF8ToUTF16(line);
}

// If `country_code` is set to "JP" and Katakana characters are present in the
// field label, the `value` will be transliterated from Hiragana to
// Katakana. For other countries/characters nothing will change.
std::u16string GetAlternativeNameForInput(
    const std::u16string& value,
    const AddressCountryCode& country_code,
    const FormFieldData& field_data) {
  if (country_code != AddressCountryCode("JP")) {
    return value;
  }
  bool requires_conversion = data_util::HasKatakanaCharacter(field_data.label());
  // TODO(crbug.com/359768803): Remove this metric once the feature is launched.
  base::UmaHistogramBoolean(
      "Autofill.Filling.DidAlternativeNameFieldRequireConversion",
      requires_conversion);
  return requires_conversion ? TransliterateAlternativeName(
                                   value, /*inverse_transliteration=*/true)
                             : value;
}

// Finds the best suitable option in the `field` that corresponds to the
// `phone_country_code`. The strategy is:
// - Pick an option whose value or content CONTAINS with prefix (e.g. "+1" or
//   "001" for US) the phone country code if it's unambiguous, else
// - Pick an option whose value or content MATCHES the address country code or
//   country name (after removing a phone country code like "+1") if that's
//   possible.
//   - If the options contain phone country codes ("+1", "001"), then this path
//     is only chosen if the chosen option from the parent bullet CONTAINS the
//     desired phone country code.
//   else
// - Pick the FIRST option whose value or content CONTAINS the phone country
//   code with prefix (old behavior).
// - Pick the FIRST option whose value or content exactly matches the phone
//   country code (e.g. "1" for US), this is picked
//   (e.g. <option value="1">+1</option>) (old behavior).
std::optional<SelectOption> GetPhoneCountryCodeSelectControlValue(
    const std::u16string& phone_country_code,
    base::span<const SelectOption> field_options,
    const std::string& country_code,
    std::string* failure_to_fill) {
  if (phone_country_code.empty()) {
    return {};
  }

  auto value_or_content_matches = [&](const SelectOption& option) {
    return data_util::FindPossiblePhoneCountryCode(option.value) ==
               phone_country_code ||
           data_util::FindPossiblePhoneCountryCode(option.text) ==
               phone_country_code;
  };
  auto first_match =
      std::ranges::find_if(field_options, value_or_content_matches);

  // If a single option contained the phone country code, return that.
  if (first_match != field_options.end() &&
      std::ranges::none_of(first_match + 1, field_options.end(),
                           value_or_content_matches)) {
    return *first_match;
  }

  // Either more than one option matched the country code (this is common for
  // +1, which is associated with Canada the USA and several other countries)
  // or none matched the country code. Try to match by address country code or
  // name.
  if (std::optional<SelectOption> country_option =
          GetCountrySelectControlOption(base::UTF8ToUTF16(country_code),
                                        field_options)) {
    // If the <option>s don't contain phone country codes, the country name is
    // the best insight we have, so we go with it.
    if (first_match == field_options.end()) {
      return country_option;
    }
    // If two or more <option>s do contain the phone country code, we pick the
    // option matching the address country code only if it also matches the
    // phone country code.
    if (value_or_content_matches(*country_option)) {
      return country_option;
    }
  }
  // Matching by country name failed, so return the first entry containing the
  // phone country code if that exists.
  if (first_match != field_options.end()) {
    return *first_match;
  }

  // If all previous matching failed, it could be the case that the options are
  // not presented in a common format (e.g. <option value="1">USA (1)</option>)
  // In that case and as a last resort, try matching with the exact numerical
  // country code.
  if (std::optional<SelectOption> select_control_option =
          GetSelectControlOption(phone_country_code, field_options,
                                 failure_to_fill)) {
    return select_control_option;
  }

  if (failure_to_fill) {
    *failure_to_fill += "Could not match to formatted country code options. ";
  }
  return {};
}

// Returns the phone number value to fill into an input with `field_max_length`.
// Omits an optional trunk prefix when applicable, or falls back to
// `PHONE_HOME_CITY_AND_NUMBER` or a trailing substring if the value exceeds
// `field_max_length`.
std::u16string GetPhoneNumberValueForInput(
    const std::u16string& value,
    const AutofillProfile& profile,
    FieldType field_type,
    uint64_t field_max_length,
    const base::i18n::LanguageTag& app_locale) {
  const std::u16string number =
      field_type == PHONE_HOME_CITY_AND_NUMBER &&
              i18n::ShouldOmitOptionalTrunkPrefix(
                  profile.GetInfo(PHONE_HOME_COUNTRY_CODE, app_locale))
          ? profile.GetInfo(PHONE_HOME_CITY_AND_NUMBER_WITHOUT_TRUNK_PREFIX,
                            app_locale)
          : value;

  // If the complete `number` fits into the field return it as is.
  // `field_max_length == 0` means that there's no size limit.
  if (field_max_length == 0 || field_max_length >= number.length()) {
    return number;
  }

  // Try after removing the country code, if `number` exceeds the maximum size
  // of the field.
  const std::u16string city_and_number =
      profile.GetInfo(PHONE_HOME_CITY_AND_NUMBER, app_locale);
  if (city_and_number.length() <= field_max_length) {
    return city_and_number;
  }

  // If `number` exceeds the maximum size of the field, cut the first part to
  // provide a valid number for the field. For example, the number 15142365264
  // with a field with a max length of 10 would return 5142365264, thus
  // filling in the last `field_data.max_length` characters from the `number`.
  return number.substr(number.length() - field_max_length, field_max_length);
}

// Returns the appropriate `profile` value based on `field_type` to fill
// into the input `field`.
std::u16string GetValueForProfileForInput(
    const AutofillProfile& profile,
    const base::i18n::LanguageTag& app_locale,
    FieldType field_type,
    const AutofillField& field,
    std::string* failure_to_fill) {
  if (field_type == ADDRESS_HOME_COUNTRY) {
    const std::u16string country_code =
        profile.GetRawInfo(ADDRESS_HOME_COUNTRY);
    if (field.html_type() == HtmlFieldType::kCountryCode &&
        !base::FeatureList::IsEnabled(
            features::kAutofillDisallowCountryCodeFilling)) {
      return country_code;
    }
    return AutofillCountry(country_code, app_locale).name();
  }
  const std::u16string value = profile.GetInfo(field_type, app_locale);
  if (value.empty()) {
    return {};
  }
  if (GroupTypeOfFieldType(field_type) == FieldTypeGroup::kPhone) {
    return GetPhoneNumberValueForInput(value, profile, field_type,
                                       field.max_length(), app_locale);
  }
  if (field_type == ADDRESS_HOME_STREET_ADDRESS) {
    return GetStreetAddressForInput(value, profile.language_code(),
                                    field.form_control_type());
  }
  if (field_type == ADDRESS_HOME_STATE) {
    return GetStateTextForInput(
        value, data_util::GetCountryCodeWithFallback(profile, app_locale),
        field.max_length(), failure_to_fill);
  }
  if (IsAlternativeNameType(field_type)) {
    return GetAlternativeNameForInput(value, profile.GetAddressCountryCode(),
                                      field);
  }
  return value;
}

std::optional<SelectOption> GetOptionForProfileSelectControl(
    const AutofillProfile& profile,
    const std::u16string& value,
    const base::i18n::LanguageTag& app_locale,
    base::span<const SelectOption> field_options,
    FieldType field_type,
    AddressNormalizer* address_normalizer,
    std::string* failure_to_fill) {
  switch (field_type) {
    case ADDRESS_HOME_COUNTRY:
      return GetCountrySelectControlOption(value, field_options,
                                           failure_to_fill);
    case ADDRESS_HOME_STATE:
      return GetStateSelectControlOption(
          value, field_options,
          data_util::GetCountryCodeWithFallback(profile, app_locale),
          address_normalizer, failure_to_fill);
    case PHONE_HOME_COUNTRY_CODE:
      return GetPhoneCountryCodeSelectControlValue(
          value, field_options,
          data_util::GetCountryCodeWithFallback(profile, app_locale),
          failure_to_fill);
    default:
      return GetSelectControlOption(value, field_options, failure_to_fill);
  }
}

}  // namespace

FillingValueAndType GetFillingValueAndTypeForProfile(
    const AutofillProfile& profile,
    const base::i18n::LanguageTag& app_locale,
    FieldType field_type,
    const AutofillField& field,
    AddressNormalizer* address_normalizer,
    std::string* failure_to_fill) {
  if (field_type == UNKNOWN_TYPE) {
    return {};
  }

  FillingValueAndType filling_value_and_type(
      GetValueForProfileForInput(profile, app_locale, field_type, field,
                                 failure_to_fill),
      field_type);

  if (field.IsSelectElement() && !filling_value_and_type.value.empty()) {
    std::optional<SelectOption> select_control_option =
        GetOptionForProfileSelectControl(
            profile, filling_value_and_type.value, app_locale, field.options(),
            field_type, address_normalizer, failure_to_fill);
    filling_value_and_type.value =
        select_control_option ? std::move(select_control_option->value) : u"";
    filling_value_and_type.select_text =
        select_control_option
            ? std::optional(std::move(select_control_option->text))
            : std::nullopt;
  }

  return filling_value_and_type;
}

}  // namespace autofill
