// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRANSLATE_CORE_LANGUAGE_DETECTION_LANGUAGE_DETECTION_UTIL_H_
#define COMPONENTS_TRANSLATE_CORE_LANGUAGE_DETECTION_LANGUAGE_DETECTION_UTIL_H_

#include <optional>
#include <string>
#include <string_view>

#include "base/i18n/language_tag.h"

namespace translate {
enum class LanguageVerificationType;

// Given a detected language and whether that detection is reliable, returns the
// ISO 639 language code of |utf8_text|. Returns
// |language_detection::kUnknownLanguageCode|
//  for unreliable, "unknown", and xx-Latn predictions that are currently not
// supported.
std::optional<base::i18n::LanguageTag> FilterDetectedLanguage(
    const std::string& utf8_text,
    const base::i18n::LanguageTag& detected_language,
    bool is_detection_reliable);

// Returns the ISO 639 language code of the specified |utf8_text|, or
// |language_detection::kUnknownLanguageCode| if it failed. |is_model_reliable|
// will be set as true if CLD says the detection is reliable and
// |model_reliability_score| will contain the model's confidence in that
// detection.
std::optional<base::i18n::LanguageTag> DetermineTextLanguage(
    const std::string& utf8_text,
    bool* is_model_reliable,
    float& model_reliability_score);

// Determines page language from content header and html lang when no model is
// available.
base::i18n::LanguageTag DeterminePageLanguageNoModel(
    const std::optional<base::i18n::LanguageTag>& content_lang,
    const std::optional<base::i18n::LanguageTag>& html_lang,
    translate::LanguageVerificationType language_verification_type);

// Determines page language from content header, html lang and contents.
// Returns the contents language results in |model_detected_language| and
// |is_model_reliable| and the model's confidence it its detection language
// in |model_reliability_score|.
base::i18n::LanguageTag DeterminePageLanguage(
    const std::optional<base::i18n::LanguageTag>& code,
    const std::optional<base::i18n::LanguageTag>& html_lang,
    const std::u16string& contents,
    base::i18n::LanguageTag* model_detected_language,
    bool* is_model_reliable,
    float& model_reliability_score);

// Determines content page language from Content-Language tag and contents
// language.
base::i18n::LanguageTag DeterminePageLanguage(
    const std::optional<base::i18n::LanguageTag>& code,
    const std::optional<base::i18n::LanguageTag>& html_lang,
    const base::i18n::LanguageTag& model_detected_language,
    bool is_model_reliable);

// Checks if languages pair is one of well-known pairs of wrong server
// configuration.
// Called only by tests.
bool MaybeServerWrongConfiguration(
    const base::i18n::LanguageTag& page_language,
    const base::i18n::LanguageTag& model_detected_language);

// Returns true if the specified language often has the wrong server
// configuration language, false otherwise.
bool IsServerWrongConfigurationLanguage(
    const base::i18n::LanguageTag& language);

}  // namespace translate

#endif  // COMPONENTS_TRANSLATE_CORE_LANGUAGE_DETECTION_LANGUAGE_DETECTION_UTIL_H_
