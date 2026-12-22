// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/geo/phone_number_i18n.h"

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/i18n/language_tag.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_profile.h"
#include "components/autofill/core/browser/data_quality/autofill_data_util.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/geo/autofill_country.h"
#include "components/autofill/core/common/autofill_features.h"
#include "third_party/libphonenumber/phonenumber_api.h"

namespace autofill {

namespace {

using ::i18n::phonenumbers::PhoneNumberUtil;

enum class PhoneFormat {
  kE164,
  kInternational,
  kNational,
  kNationalWithoutTrunkPrefix,
};

// Formats the `phone_number` to the specified `format`. Returns the original
// number if the operation is not possible.
std::string FormatPhoneNumber(std::string_view phone_number,
                              const std::string& country_code,
                              PhoneFormat format) {
  ::i18n::phonenumbers::PhoneNumber parsed_number;
  PhoneNumberUtil* phone_number_util = PhoneNumberUtil::GetInstance();
  if (phone_number_util->Parse(std::string(phone_number), country_code,
                               &parsed_number) !=
      PhoneNumberUtil::NO_PARSING_ERROR) {
    return std::string(phone_number);
  }

  std::string formatted_number;
  switch (format) {
    case PhoneFormat::kE164:
      phone_number_util->Format(parsed_number, PhoneNumberUtil::E164,
                                &formatted_number);
      break;
    case PhoneFormat::kInternational:
      phone_number_util->Format(parsed_number, PhoneNumberUtil::INTERNATIONAL,
                                &formatted_number);
      break;
    case PhoneFormat::kNational:
      phone_number_util->Format(parsed_number, PhoneNumberUtil::NATIONAL,
                                &formatted_number);
      break;
    case PhoneFormat::kNationalWithoutTrunkPrefix:
      // `Parse()` strips the trunk prefix. Setting `FROM_DEFAULT_COUNTRY` tells
      // `FormatInOriginalFormat()` to use the national format without re-adding
      // the trunk prefix.
      parsed_number.set_country_code_source(
          ::i18n::phonenumbers::PhoneNumber::FROM_DEFAULT_COUNTRY);
      phone_number_util->FormatInOriginalFormat(parsed_number, country_code,
                                                &formatted_number);
      break;
  }
  return formatted_number;
}

std::string SanitizeRegion(std::string_view region,
                           const base::i18n::LanguageTag& app_locale) {
  if (region.length() == 2)
    return std::string(region);

  return AutofillCountry::CountryCodeForLocale(app_locale);
}

// Formats the given `number` as a human-readable string, and writes the result
// into `formatted_number`.  Also, normalizes the formatted number, and writes
// that result into `normalized_number`.  This function should only be called
// with numbers already known to be valid, i.e. validation should be done prior
// to calling this function.  Note that the `country_code`, which determines
// whether to format in the national or in the international format, is passed
// in explicitly, as `number` might have an implicit country code set, even
// though the original input lacked a country code.
void FormatValidatedNumber(const ::i18n::phonenumbers::PhoneNumber& number,
                           std::u16string_view country_code,
                           std::u16string* formatted_number,
                           std::u16string* normalized_number) {
  PhoneNumberUtil::PhoneNumberFormat format =
      country_code.empty() ? PhoneNumberUtil::NATIONAL
                           : PhoneNumberUtil::INTERNATIONAL;

  PhoneNumberUtil* phone_util = PhoneNumberUtil::GetInstance();
  std::string processed_number;
  phone_util->Format(number, format, &processed_number);

  std::string prefix;
  if (processed_number[0] == '+') {
    processed_number = processed_number.substr(1);
    prefix = "+";
  }

  if (formatted_number)
    *formatted_number = base::UTF8ToUTF16(prefix + processed_number);

  if (normalized_number) {
    phone_util->NormalizeDigitsOnly(&processed_number);
    *normalized_number = base::UTF8ToUTF16(prefix + processed_number);
  }
}

// Returns false iff `str` contains any characters from the range 0-31
// (inclusive) or the "delete" character (127). This allows the characters in
// 128-255 because `str` is assumed to be in UTF-8. Note that for all
// multi-byte UTF-8 characters, every byte has its most significant bit set
// (i.e., is in the range 128-255, inclusive), so all bytes <=127 are
// single-byte characters.
bool IsPrintable(std::string_view str) {
  return std::ranges::none_of(
      str, [](unsigned char c) { return c < 32 || c == 127; });
}

bool IsValidPhoneNumber(std::string_view phone_number,
                        const std::string& country_code) {
  ::i18n::phonenumbers::PhoneNumber parsed_number;
  PhoneNumberUtil* phone_util = PhoneNumberUtil::GetInstance();
  auto result = phone_util->ParseAndKeepRawInput(std::string(phone_number),
                                                 country_code, &parsed_number);

  return result == ::i18n::phonenumbers::PhoneNumberUtil::NO_PARSING_ERROR &&
         phone_util->IsValidNumber(parsed_number);
}

}  // namespace

namespace i18n {

// Returns true if `phone_number` is a possible number.
bool IsPossiblePhoneNumber(
    const ::i18n::phonenumbers::PhoneNumber& phone_number) {
  PhoneNumberUtil* phone_util = PhoneNumberUtil::GetInstance();
  return phone_util->IsPossibleNumber(phone_number);
}

bool IsPossiblePhoneNumber(std::string_view phone_number,
                           const std::string& country_code) {
  ::i18n::phonenumbers::PhoneNumber parsed_number;
  PhoneNumberUtil* phone_util = PhoneNumberUtil::GetInstance();
  auto result = phone_util->ParseAndKeepRawInput(std::string(phone_number),
                                                 country_code, &parsed_number);

  return result == ::i18n::phonenumbers::PhoneNumberUtil::NO_PARSING_ERROR &&
         phone_util->IsPossibleNumber(parsed_number);
}

// Parses the number stored in `value` as it should be interpreted in the given
// `default_region`, and stores the results into the remaining arguments.
// The `default_region` should be sanitized prior to calling this function.
bool ParsePhoneNumber(std::u16string_view value,
                      const std::string& default_region,
                      std::u16string* country_code,
                      std::u16string* city_code,
                      std::u16string* number,
                      std::string* inferred_region,
                      ::i18n::phonenumbers::PhoneNumber* i18n_number) {
  country_code->clear();
  city_code->clear();
  number->clear();
  *i18n_number = ::i18n::phonenumbers::PhoneNumber();

  if (value.size() > kMaxPhoneNumberSize)
    return false;

  std::string number_text;
  if (!base::UTF16ToUTF8(value, &number_text) ||
      !base::IsStringUTF8(number_text) || !IsPrintable(number_text)) {
    return false;
  }

  // Parse phone number based on the region.
  PhoneNumberUtil* phone_util = PhoneNumberUtil::GetInstance();

  // The `default_region` should already be sanitized.
  DCHECK_EQ(2U, default_region.size());
  if (phone_util->ParseAndKeepRawInput(number_text, default_region,
                                       i18n_number) !=
      PhoneNumberUtil::NO_PARSING_ERROR) {
    return false;
  }

  if (!IsPossiblePhoneNumber(*i18n_number))
    return false;

  std::string national_significant_number;
  phone_util->GetNationalSignificantNumber(*i18n_number,
                                           &national_significant_number);

  int area_length = phone_util->GetLengthOfGeographicalAreaCode(*i18n_number);
  int destination_length =
      phone_util->GetLengthOfNationalDestinationCode(*i18n_number);
  // Some phones have a destination code in lieu of area code: mobile operators
  // in Europe, toll and toll-free numbers in USA, etc. From our point of view
  // these two types of codes are the same.
  if (destination_length > area_length)
    area_length = destination_length;

  if (area_length >= static_cast<int>(national_significant_number.size())) {
    // For some non-ASCII strings `destination_length` is bigger than phone
    // string size. It might be because of incorrect treating of non-ASCII
    // characters.
    return false;
  }

  std::string area_code;
  std::string subscriber_number;
  if (area_length > 0) {
    area_code = national_significant_number.substr(0, area_length);
    subscriber_number = national_significant_number.substr(area_length);
  } else {
    subscriber_number = national_significant_number;
  }
  *number = base::UTF8ToUTF16(subscriber_number);
  *city_code = base::UTF8ToUTF16(area_code);

  // Check if parsed number has a country code that was not inferred from the
  // region.
  if (i18n_number->has_country_code() &&
      i18n_number->country_code_source() !=
          ::i18n::phonenumbers::PhoneNumber::FROM_DEFAULT_COUNTRY) {
    *country_code =
        base::UTF8ToUTF16(base::NumberToString(i18n_number->country_code()));
  }

  // The region might be different from what we started with.
  phone_util->GetRegionCodeForNumber(*i18n_number, inferred_region);

  return true;
}

std::u16string NormalizePhoneNumber(std::u16string_view value,
                                    const std::string& region) {
  DCHECK_EQ(2u, region.size());
  std::u16string country_code, unused_city_code, unused_number;
  std::string unused_region;
  ::i18n::phonenumbers::PhoneNumber phone_number;
  if (!ParsePhoneNumber(value, region, &country_code, &unused_city_code,
                        &unused_number, &unused_region, &phone_number)) {
    return std::u16string();  // Parsing failed - do not store phone.
  }

  std::u16string normalized_number;
  FormatValidatedNumber(phone_number, country_code, nullptr,
                        &normalized_number);
  return normalized_number;
}

bool ConstructPhoneNumber(std::u16string_view input_whole_number,
                          const std::string& region,
                          std::u16string* output_whole_number) {
  DCHECK_EQ(2u, region.size());
  output_whole_number->clear();

  std::u16string parsed_country_code, unused_city_code, unused_number;
  std::string unused_region;
  ::i18n::phonenumbers::PhoneNumber phone_number;
  if (!ParsePhoneNumber(input_whole_number, region, &parsed_country_code,
                        &unused_city_code, &unused_number, &unused_region,
                        &phone_number)) {
    return false;
  }

  // We pass the parsed_country_code so that if the phone number contained a
  // country code, the formatted phone number is returned in international
  // format with a country code as well.
  FormatValidatedNumber(phone_number, parsed_country_code, output_whole_number,
                        nullptr);
  return true;
}

bool PhoneNumbersMatch(const ::i18n::phonenumbers::PhoneNumber& number_a,
                       const ::i18n::phonenumbers::PhoneNumber& number_b,
                       bool support_short_nsn_match) {
  switch (PhoneNumberUtil::GetInstance()->IsNumberMatch(number_a, number_b)) {
    case PhoneNumberUtil::INVALID_NUMBER:
    case PhoneNumberUtil::NO_MATCH:
      return false;
    case PhoneNumberUtil::SHORT_NSN_MATCH:
      return support_short_nsn_match;
    case PhoneNumberUtil::NSN_MATCH:
    case PhoneNumberUtil::EXACT_MATCH:
      return true;
  }

  NOTREACHED();
}

bool PhoneNumbersMatch(std::u16string_view number_a,
                       std::u16string_view number_b,
                       std::string_view raw_region,
                       const base::i18n::LanguageTag& app_locale,
                       bool support_short_nsn_match) {
  if (number_a.empty() && number_b.empty()) {
    return true;
  }

  if (number_a.empty() || number_b.empty()) {
    return false;
  }

  // Sanitize the provided `raw_region` before trying to use it for parsing.
  const std::string region = SanitizeRegion(raw_region, app_locale);

  PhoneNumberUtil* phone_util = PhoneNumberUtil::GetInstance();

  // Parse phone numbers based on the region
  ::i18n::phonenumbers::PhoneNumber i18n_number1;
  if (phone_util->Parse(base::UTF16ToUTF8(number_a), region, &i18n_number1) !=
      PhoneNumberUtil::NO_PARSING_ERROR) {
    return false;
  }

  ::i18n::phonenumbers::PhoneNumber i18n_number2;
  if (phone_util->Parse(base::UTF16ToUTF8(number_b), region, &i18n_number2) !=
      PhoneNumberUtil::NO_PARSING_ERROR) {
    return false;
  }

  return PhoneNumbersMatch(i18n_number1, i18n_number2, support_short_nsn_match);
}

std::u16string GetFormattedPhoneNumberForDisplay(
    const AutofillProfile& profile,
    const base::i18n::LanguageTag& locale) {
  // Since the "+" is removed for some country's phone numbers, try to add a "+"
  // and see if it is a valid phone number for a country.
  // Having two "+" in front of a number has no effect on the formatted number.
  // The reason for this is international phone numbers for another country. For
  // example, without adding a "+", the US number 1-415-123-1234 for an AU
  // address would be wrongly formatted as +61 1-415-123-1234 which is invalid.
  std::string phone =
      base::UTF16ToUTF8(profile.GetInfo(PHONE_HOME_WHOLE_NUMBER, locale));
  std::string tentative_intl_phone = "+" + phone;

  // Always favor the tentative international phone number if it's determined as
  // being a valid number.
  const std::string country_code =
      data_util::GetCountryCodeWithFallback(profile, locale);
  if (IsValidPhoneNumber(tentative_intl_phone, country_code)) {
    return base::UTF8ToUTF16(FormatPhoneNumber(
        tentative_intl_phone, country_code, PhoneFormat::kInternational));
  }

  if (IsValidPhoneNumber(phone, country_code)) {
    return base::UTF8ToUTF16(
        FormatPhoneNumber(phone, country_code, PhoneFormat::kInternational));
  }

  return base::UTF8ToUTF16(phone);
}

bool ShouldOmitOptionalTrunkPrefix(std::u16string_view phone_country_code) {
  static constexpr char16_t kIndiaPhoneCountryCode[] = u"91";
  // Checked before `IsEnabled()` so only Indian (+91) numbers activate the
  // Finch trial.
  return phone_country_code == kIndiaPhoneCountryCode &&
         base::FeatureList::IsEnabled(
             features::kAutofillOmitOptionalTrunkPrefix);
}

std::string FormatPhoneNationallyForDisplay(std::string_view phone_number,
                                            const std::string& country_code,
                                            FieldType field_type) {
  ::i18n::phonenumbers::PhoneNumber parsed_number;
  PhoneNumberUtil* phone_util = PhoneNumberUtil::GetInstance();
  if (phone_util->ParseAndKeepRawInput(std::string(phone_number), country_code,
                                       &parsed_number) !=
          PhoneNumberUtil::NO_PARSING_ERROR ||
      !phone_util->IsValidNumber(parsed_number)) {
    return std::string(phone_number);
  }
  const bool omit_trunk_prefix =
      field_type == PHONE_HOME_CITY_AND_NUMBER_WITHOUT_TRUNK_PREFIX ||
      (field_type == PHONE_HOME_CITY_AND_NUMBER &&
       ShouldOmitOptionalTrunkPrefix(
           base::NumberToString16(parsed_number.country_code())));
  return FormatPhoneNumber(phone_number, country_code,
                           omit_trunk_prefix
                               ? PhoneFormat::kNationalWithoutTrunkPrefix
                               : PhoneFormat::kNational);
}

std::string FormatPhoneForDisplay(std::string_view phone_number,
                                  const std::string& country_code) {
  if (IsValidPhoneNumber(phone_number, country_code)) {
    return FormatPhoneNumber(phone_number, country_code,
                             PhoneFormat::kInternational);
  }
  return std::string(phone_number);
}

std::string FormatPhoneForResponse(std::string_view phone_number,
                                   const std::string& country_code) {
  if (IsValidPhoneNumber(phone_number, country_code)) {
    return FormatPhoneNumber(phone_number, country_code, PhoneFormat::kE164);
  }
  return std::string(phone_number);
}

PhoneObject::PhoneObject() = default;

PhoneObject::PhoneObject(std::u16string_view number,
                         const std::string& region,
                         bool infer_country_code)
    : creation_region_hint_(region),
      infer_country_code_from_region_hint_(infer_country_code) {
  DCHECK_EQ(2u, region.size());

  auto i18n_number = std::make_unique<::i18n::phonenumbers::PhoneNumber>();
  if (ParsePhoneNumber(number, region, &country_code_, &city_code_, &number_,
                       &region_, i18n_number.get())) {
    // The phone number was successfully parsed, so store the parsed version.
    // The formatted and normalized versions will be set on the first call to
    // the corresponding methods.
    i18n_number_ = std::move(i18n_number);
    // `ParsePhoneNumber()` only sets `country_code_` for internationally
    // formatted numbers. `i18n_number_`'s country_code defaults to `region` in,
    // this case. If `infer_country_code` is true, fall back to that.
    if (infer_country_code && country_code_.empty() &&
        i18n_number_->has_country_code()) {
      country_code_ = base::NumberToString16(i18n_number_->country_code());
    }
    // Autofill doesn't support filling extensions, so we should not store them.
    i18n_number_->clear_extension();
  } else {
    // Parsing failed. Store passed phone "as is" into `whole_number_`.
    whole_number_ = number;
    // We have no way of removing any extensions.
  }
}

PhoneObject::PhoneObject(const PhoneObject& other) {
  *this = other;
}

PhoneObject& PhoneObject::operator=(const PhoneObject& other) {
  if (this == &other) {
    return *this;
  }

  region_ = other.region_;
  creation_region_hint_ = other.creation_region_hint_;
  infer_country_code_from_region_hint_ =
      other.infer_country_code_from_region_hint_;

  if (other.i18n_number_) {
    i18n_number_ = std::make_unique<::i18n::phonenumbers::PhoneNumber>(
        *other.i18n_number_);
  } else {
    i18n_number_.reset();
  }

  country_code_ = other.country_code_;
  city_code_ = other.city_code_;
  number_ = other.number_;

  formatted_number_ = other.formatted_number_;
  whole_number_ = other.whole_number_;

  return *this;
}

PhoneObject::PhoneObject(PhoneObject&&) = default;

PhoneObject& PhoneObject::operator=(PhoneObject&&) = default;

PhoneObject::~PhoneObject() = default;

const std::u16string& PhoneObject::GetFormattedNumber() const {
  if (i18n_number_ && formatted_number_.empty()) {
    FormatValidatedNumber(*i18n_number_, country_code_, &formatted_number_,
                          &whole_number_);
  }

  return formatted_number_;
}

std::u16string PhoneObject::GetNationallyFormattedNumber() const {
  std::u16string formatted = whole_number_;
  if (i18n_number_)
    FormatValidatedNumber(*i18n_number_, std::u16string(), &formatted, nullptr);

  return formatted;
}

const std::u16string& PhoneObject::GetWholeNumber() const {
  if (i18n_number_ && whole_number_.empty()) {
    FormatValidatedNumber(*i18n_number_, country_code_, &formatted_number_,
                          &whole_number_);
  }

  return whole_number_;
}

}  // namespace i18n
}  // namespace autofill
