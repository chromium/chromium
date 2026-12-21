// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/translate/core/language_detection/language_detection_util.h"

#include <stddef.h>

#include <array>
#include <string_view>

#include "base/containers/fixed_flat_set.h"
#include "base/i18n/chinese_helpers.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/tag_converters.h"
#include "base/logging.h"
#include "base/metrics/histogram_base.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/metrics/metrics_hashes.h"
#include "base/strings/utf_string_conversions.h"
#include "components/language_detection/core/chinese_script_classifier.h"
#include "components/language_detection/core/constants.h"
#include "components/translate/core/common/translate_language_matcher.h"
#include "components/translate/core/common/translate_metrics.h"
#include "third_party/cld_3/src/src/nnet_language_identifier.h"

namespace translate {
namespace {

using ::base::i18n::GetKnownLanguageTag;
using ::base::i18n::GetLanguageTagFromString;
using ::base::i18n::IsChinese;
using ::base::i18n::LanguageTag;

constexpr auto kBosnianCroatian = base::MakeFixedFlatSet<LanguageTag>(
    {GetKnownLanguageTag("bs"), GetKnownLanguageTag("hr")});
constexpr auto kHindiNepali = base::MakeFixedFlatSet<LanguageTag>(
    {GetKnownLanguageTag("hi"), GetKnownLanguageTag("ne")});

// Chinese without a script or region subtag, which does not tell whether the
// text is in Chinese (Simplified) or Chinese (Traditional).
constexpr LanguageTag kGenericChinese = GetKnownLanguageTag("zh");

bool IsSameOrSimilarLanguages(const LanguageTag& first_lang,
                              const LanguageTag& second_lang) {
  LanguageTag first_language_subtag_only = first_lang.WithLanguageSubtagOnly();
  LanguageTag second_language_subtag_only =
      second_lang.WithLanguageSubtagOnly();

  return first_language_subtag_only == second_language_subtag_only ||
         (kBosnianCroatian.contains(first_language_subtag_only) &&
          kBosnianCroatian.contains(second_language_subtag_only)) ||
         (kHindiNepali.contains(first_language_subtag_only) &&
          kHindiNepali.contains(second_language_subtag_only));
}

// Matches a language declared by the page, either in the html lang attribute or
// in the Content-Language, to a language supported by Translate, with the
// exception of generic Chinese (see below). Returns nullopt if there is no
// match.
std::optional<LanguageTag> GetTranslateLanguage(const LanguageTag& tag) {
  if (tag.IsUndefined()) {
    return std::nullopt;
  }
  // Translate has no generic Chinese, only Chinese (Simplified) and Chinese
  // (Traditional). Keep "zh" as is instead of matching it to "zh-CN", so that
  // the model can complement the script from the page contents (see
  // CanModelComplementSubCode()) and no translation is offered from a guessed
  // script when the model cannot tell. See crbug.com/575677364.
  if (tag == kGenericChinese) {
    return tag;
  }
  return GetTranslateLanguageMatcher().Match(tag);
}

// Get page language from html language code if it is not empty, otherwise get
// page language from Content-Language code. It returns nullopt when none are
// valid.
std::optional<LanguageTag> GetHTMLOrHTTPContentLanguage(
    const LanguageTag& content_lang,
    const LanguageTag& html_lang) {
  // Check if html lang attribute is valid.
  std::optional<LanguageTag> html_lang_tag = GetTranslateLanguage(html_lang);
  if (html_lang_tag) {
    return *html_lang_tag;
  }

  return GetTranslateLanguage(content_lang);
}

// Checks if the model can complement a sub code when the page language doesn't
// know the sub code.
bool CanModelComplementSubCode(const LanguageTag& page_language,
                               const LanguageTag& model_detected_language) {
  // Translate server cannot treat general Chinese. If Content-Language and
  // the detection model agree that the language is Chinese and Content-Language
  // doesn't know which dialect is used, the model language has priority.
  // TODO(hajimehoshi): How about the other dialects like zh-MO?
  return page_language == kGenericChinese &&
         model_detected_language != kGenericChinese &&
         IsChinese(model_detected_language);
}

}  // namespace

std::optional<LanguageTag> FilterDetectedLanguage(
    const std::string& utf8_text,
    const LanguageTag& detected_language,
    bool is_detection_reliable) {
  // Ignore unreliable, "unknown", and xx-Latn predictions that are currently
  // not supported.
  if (!is_detection_reliable) {
    return std::nullopt;
  }
  // TODO(crbug.com/40169055): Determine if ar-Latn and hi-Latn need to be added
  // for the TFLite-based detection model.
  static constexpr auto kUnsupportedLatnTags =
      base::MakeFixedFlatSet<LanguageTag>({
          GetKnownLanguageTag("bg-Latn"),
          GetKnownLanguageTag("el-Latn"),
          GetKnownLanguageTag("ja-Latn"),
          GetKnownLanguageTag("ru-Latn"),
          GetKnownLanguageTag("zh-Latn"),
      });
  if (kUnsupportedLatnTags.contains(detected_language) ||
      detected_language.IsUndefined()) {
    return std::nullopt;
  }

  if (detected_language == kGenericChinese) {
    // If prediction is "zh" (Chinese), then we need to determine whether the
    // text is zh-Hant (Chinese Traditional) or zh-Hans (Chinese Simplified).
    language_detection::ChineseScriptClassifier zh_classifier;

    // The Classify function returns either "zh-Hant" or "zh-Hans".
    // Convert to the old-style language codes used by the Translate API.
    const LanguageTag zh_classification = zh_classifier.Classify(utf8_text);
    if (base::i18n::IsTraditionalChinese(zh_classification)) {
      return GetKnownLanguageTag("zh-TW");
    }
    if (base::i18n::IsSimplifiedChinese(zh_classification)) {
      return GetKnownLanguageTag("zh-CN");
    }
    return std::nullopt;
  }
  // The detection is reliable and none of the cases that are not handled by the
  // language detection model.
  return detected_language;
}

// Returns the ISO 639 language code of the specified |utf8_text|, or 'unknown'
// if it failed. |is_model_reliable| will be set as true if CLD says the
// detection is reliable and |model_reliability_score| will provide the model's
// confidence in that prediction.
std::optional<LanguageTag> DetermineTextLanguage(
    const std::string& utf8_text,
    bool* is_model_reliable,
    float& model_reliability_score) {
  // Make a prediction.
  chrome_lang_id::NNetLanguageIdentifier lang_id;
  const chrome_lang_id::NNetLanguageIdentifier::Result lang_id_result =
      lang_id.FindTopNMostFreqLangs(utf8_text, /*num_langs=*/1).at(0);
  const bool is_detection_reliable = lang_id_result.is_reliable;
  const float model_probability = lang_id_result.probability;
  const std::string& detected_language = lang_id_result.language;

  // Update histograms.
  const base::HistogramBase::Sample32 pred_lang_hash =
      static_cast<base::HistogramBase::Sample32>(
          base::HashMetricName(detected_language));
  base::UmaHistogramSparse("Translate.CLD3.LanguageDetected", pred_lang_hash);
  if (detected_language != chrome_lang_id::NNetLanguageIdentifier::kUnknown) {
    UMA_HISTOGRAM_PERCENTAGE("Translate.CLD3.LanguagePercentage",
                             static_cast<int>(100 * lang_id_result.proportion));
  }

  if (is_model_reliable != nullptr) {
    *is_model_reliable = is_detection_reliable;
  }
  model_reliability_score = model_probability;
  std::optional<LanguageTag> detected_tag =
      GetLanguageTagFromString(detected_language);
  if (!detected_tag) {
    return std::nullopt;
  }
  return FilterDetectedLanguage(utf8_text, *detected_tag,
                                is_detection_reliable);
}

std::string DeterminePageLanguage(const LanguageTag& code,
                                  const LanguageTag& html_lang,
                                  const std::u16string& contents,
                                  LanguageTag* model_detected_language,
                                  bool* is_model_reliable,
                                  float& model_reliability_score) {
  // First determine the language for the text contents.
  bool is_reliable;
  float model_score = 0.0;
  const std::string utf8_text(base::UTF16ToUTF8(contents));
  LanguageTag detected_language_tag =
      DetermineTextLanguage(utf8_text, &is_reliable, model_score)
          .value_or(GetKnownLanguageTag("und"));
  if (model_detected_language != nullptr) {
    *model_detected_language = detected_language_tag;
  }
  if (is_model_reliable != nullptr) {
    *is_model_reliable = is_reliable;
  }
  model_reliability_score = model_score;
  LanguageTag translate_detected_tag =
      GetTranslateLanguageMatcher()
          .Match(detected_language_tag)
          .value_or(GetKnownLanguageTag("und"));

  return std::string(DeterminePageLanguage(code, html_lang.tag_string(),
                                           translate_detected_tag, is_reliable)
                         .tag_string());
}

std::string DeterminePageLanguageNoModel(
    std::string_view code,
    std::string_view html_lang,
    LanguageVerificationType language_verification_type) {
  translate::ReportLanguageVerification(language_verification_type);
  std::optional<LanguageTag> language = GetHTMLOrHTTPContentLanguage(
      GetLanguageTagFromString(code).value_or(GetKnownLanguageTag("und")),
      GetLanguageTagFromString(html_lang).value_or(GetKnownLanguageTag("und")));
  return !language.has_value() ? language_detection::kUnknownLanguageCode
                               : std::string(language->tag_string());
}

// Now consider the web page language details along with the contents language.
LanguageTag DeterminePageLanguage(const LanguageTag& code,
                                  std::string_view html_lang,
                                  const LanguageTag& model_detected_language,
                                  bool is_model_reliable) {
  std::optional<LanguageTag> language = GetHTMLOrHTTPContentLanguage(
      code,
      GetLanguageTagFromString(html_lang).value_or(GetKnownLanguageTag("und")));
  // If |language| is nullopt, just use model result even though it might be
  // "und".
  if (!language.has_value()) {
    translate::ReportLanguageVerification(
        translate::LanguageVerificationType::kModelOnly);
    return model_detected_language;
  }

  // If |model_detected_language| is "und", just use |language|.
  if (model_detected_language.IsUndefined()) {
    translate::ReportLanguageVerification(
        translate::LanguageVerificationType::kModelUnknown);
    return *language;
  }

  if (CanModelComplementSubCode(*language, model_detected_language)) {
    translate::ReportLanguageVerification(
        translate::LanguageVerificationType::kModelComplementsCountry);
    return model_detected_language;
  }

  if (IsSameOrSimilarLanguages(*language, model_detected_language)) {
    translate::ReportLanguageVerification(
        translate::LanguageVerificationType::kModelAgrees);
    return *language;
  }

  if (MaybeServerWrongConfiguration(*language, model_detected_language)) {
    translate::ReportLanguageVerification(
        translate::LanguageVerificationType::kModelOverrides);
    return model_detected_language;
  }

  // Content-Language value might be wrong because model says that this page is
  // written in another language with confidence. In this case, Chrome doesn't
  // rely on any of the language codes, and gives up suggesting a translation.
  translate::ReportLanguageVerification(
      translate::LanguageVerificationType::kModelDisagrees);
  return GetKnownLanguageTag("und");
}

bool IsServerWrongConfigurationLanguage(const LanguageTag& language) {
  // Well-known languages which often have wrong server configuration of
  // Content-Language: en.
  constexpr auto kSet = base::MakeFixedFlatSet<LanguageTag>({
      GetKnownLanguageTag("ar"),
      GetKnownLanguageTag("de"),
      GetKnownLanguageTag("es"),
      GetKnownLanguageTag("fr"),
      GetKnownLanguageTag("id"),
      GetKnownLanguageTag("it"),
      GetKnownLanguageTag("ja"),
      GetKnownLanguageTag("pt"),
      GetKnownLanguageTag("ru"),
      GetKnownLanguageTag("th"),
      GetKnownLanguageTag("zh-CN"),
      GetKnownLanguageTag("zh-TW"),
  });

  return kSet.contains(language);
}

bool MaybeServerWrongConfiguration(const LanguageTag& page_language,
                                   const LanguageTag& model_detected_language) {
  // If |page_language| is not "en-*", respect it and just return false here.
  if (page_language.language_subtag() != "en") {
    return false;
  }

  // A server provides a language meta information representing "en-*". But it
  // might be just a default value due to missing user configuration.
  // Let's trust |model_detected_language| if the determined language is not
  // difficult to distinguish from English, and the language is one of
  // well-known languages which often provide "en-*" meta information
  // mistakenly.
  return IsServerWrongConfigurationLanguage(model_detected_language);
}

}  // namespace translate
