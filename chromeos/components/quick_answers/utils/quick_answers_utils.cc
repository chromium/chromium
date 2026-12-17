// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/components/quick_answers/utils/quick_answers_utils.h"

#include <optional>
#include <string>

#include "base/i18n/language_tag.h"
#include "base/strings/escape.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/types/optional_util.h"
#include "chromeos/components/quick_answers/utils/unit_conversion_constants.h"
#include "chromeos/resources/grit/chromeos_strings.h"
#include "ui/base/l10n/l10n_util.h"

namespace quick_answers {

namespace {

constexpr char kUnitConversionQueryRewriteTemplate[] = "Convert:%s";
constexpr char kDictionaryQueryRewriteTemplate[] = "%s %s";
constexpr char kTranslationQueryRewriteTemplate[] = "Translate:%s";

constexpr char kDictionaryQueryKeyword[] = "Define";
constexpr char kDictionaryQueryKeywordES[] = "Definir";
constexpr char kDictionaryQueryKeywordIT[] = "Definire";
constexpr char kDictionaryQueryKeywordFR[] = "Définir";
constexpr char kDictionaryQueryKeywordPT[] = "Definir";
constexpr char kDictionaryQueryKeywordDE[] = "Definieren";

}  // namespace

// Get the best dictionary query keyword based on the language.
const char* GetDictionaryQueryKeyword(const base::i18n::LanguageTag* language) {
  if (!language) {
    return kDictionaryQueryKeyword;
  }
  if (*language == base::i18n::GetKnownLanguageTag("es")) {
    return kDictionaryQueryKeywordES;
  }
  if (*language == base::i18n::GetKnownLanguageTag("it")) {
    return kDictionaryQueryKeywordIT;
  }
  if (*language == base::i18n::GetKnownLanguageTag("fr")) {
    return kDictionaryQueryKeywordFR;
  }
  if (*language == base::i18n::GetKnownLanguageTag("pt")) {
    return kDictionaryQueryKeywordPT;
  }
  if (*language == base::i18n::GetKnownLanguageTag("de")) {
    return kDictionaryQueryKeywordDE;
  }

  return kDictionaryQueryKeyword;
}

const PreprocessedOutput PreprocessRequest(const IntentInfo& intent_info) {
  PreprocessedOutput processed_output;
  processed_output.intent_info = intent_info;
  processed_output.query = intent_info.intent_text;

  switch (intent_info.intent_type) {
    case IntentType::kUnit:
      processed_output.query = base::StringPrintf(
          kUnitConversionQueryRewriteTemplate, intent_info.intent_text.c_str());
      break;
    case IntentType::kDictionary:
      processed_output.query = base::StringPrintf(
          kDictionaryQueryRewriteTemplate,
          GetDictionaryQueryKeyword(
              base::OptionalToPtr(intent_info.source_language)),
          intent_info.intent_text.c_str());
      break;
    case IntentType::kTranslation:
      processed_output.query = base::StringPrintf(
          kTranslationQueryRewriteTemplate, intent_info.intent_text.c_str());
      break;
    case IntentType::kUnknown:
      // TODO(llin): Update to NOTREACHED after integrating with TCLib.
      break;
  }
  return processed_output;
}

std::string BuildDefinitionTitleText(const std::string& query_term,
                                     const std::string& phonetics) {
  return l10n_util::GetStringFUTF8(IDS_QUICK_ANSWERS_DEFINITION_TITLE_TEXT,
                                   base::UTF8ToUTF16(query_term),
                                   base::UTF8ToUTF16(phonetics));
}

std::string BuildKpEntityTitleText(const std::string& average_score,
                                   const std::string& aggregated_count) {
  return l10n_util::GetStringFUTF8(IDS_QUICK_ANSWERS_RATING_REVIEW_TITLE_TEXT,
                                   base::UTF8ToUTF16(average_score),
                                   base::UTF8ToUTF16(aggregated_count));
}

std::string BuildTranslationTitleText(const IntentInfo& intent_info) {
  std::u16string locale_name =
      (intent_info.source_language && intent_info.device_language)
          ? l10n_util::GetDisplayNameForLocale(*intent_info.source_language,
                                               *intent_info.device_language,
                                               /*is_for_ui=*/true)
          : std::u16string();
  return l10n_util::GetStringFUTF8(IDS_QUICK_ANSWERS_TRANSLATION_TITLE_TEXT,
                                   base::UTF8ToUTF16(intent_info.intent_text),
                                   locale_name);
}

std::string BuildUnitConversionResultText(const std::string& result_value,
                                          const std::string& name) {
  return l10n_util::GetStringFUTF8(
      IDS_QUICK_ANSWERS_UNIT_CONVERSION_RESULT_TEXT,
      base::UTF8ToUTF16(result_value), base::UTF8ToUTF16(name));
}

std::string UnescapeStringForHTML(const std::string& string) {
  return base::UTF16ToUTF8(base::UnescapeForHTML(base::UTF8ToUTF16(string)));
}

std::optional<double> GetRatio(const std::optional<double>& value1,
                               const std::optional<double>& value2) {
  if (!value1.has_value() || !value2.has_value()) {
    return std::nullopt;
  }

  if (value1.value() == 0 || value2.value() == 0) {
    return std::nullopt;
  }

  return std::max(value1.value(), value2.value()) /
         std::min(value1.value(), value2.value());
}

std::string BuildRoundedUnitAmountDisplayText(double unit_amount) {
  // We use |kResultValueTemplate| (i.e. '%.6g') in the `base::StringPrintf`
  // call below. Precision with `g` is the number of significant digits, not the
  // number of decimal places.
  //
  // We would like to show a conversion term rounded to a maximum of three
  // decimal places. This rounding calculation here will drop the values of the
  // fourth decimal place and later, turning them into trailing zeros that
  // `base::StringPrintf` will remove when formatting.
  double rounded_unit_amount = std::round(unit_amount * 1000) / 1000.0;

  return base::StringPrintf(kResultValueTemplate, rounded_unit_amount);
}

}  // namespace quick_answers
