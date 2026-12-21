// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>

#include "base/i18n/language_tag.h"
#include "base/i18n/tag_converters.h"
#include "components/translate/core/language_detection/language_detection_util.h"
#include "third_party/fuzztest/src/fuzztest/fuzztest.h"

namespace {

void DeterminePageLanguageDoesNotCrash(std::string code,
                                       std::string html_lang,
                                       std::u16string content) {
  // Output parameters.
  base::i18n::LanguageTag model_detected_language =
      base::i18n::GetKnownLanguageTag("und");
  bool is_model_reliable;
  float model_reliability_score;

  // Fuzzed function call:
  translate::DeterminePageLanguage(
      base::i18n::GetLanguageTagFromString(code).value_or(
          base::i18n::GetKnownLanguageTag("und")),
      base::i18n::GetLanguageTagFromString(html_lang).value_or(
          base::i18n::GetKnownLanguageTag("und")),
      content, &model_detected_language, &is_model_reliable,
      model_reliability_score);
}

// Note: Once chromium support adding fuzztests in unittests, this file could
// be merged with the corresponding unittest file.
FUZZ_TEST(LanguageDetectionUtilFuzzTest, DeterminePageLanguageDoesNotCrash);

}  // namespace
