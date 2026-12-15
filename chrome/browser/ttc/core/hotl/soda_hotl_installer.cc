// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/hotl/soda_hotl_installer.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/feature_list.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ttc/core/features.h"
#include "chrome/browser/ttc/core/hotl/hotl_validator.h"
#include "chrome/browser/ttc/core/hotl/soda_hotl_speech_recognizer.h"
#include "chrome/browser/ttc/core/speech/soda_speech_installer.h"
#include "components/soda/constants.h"
#include "components/soda/soda_util.h"

namespace ttc::hotl {

namespace {

bool MatchesUiLanguage(std::string_view recognition_locale,
                       std::string_view ui_locale) {
  std::optional<speech::SodaLanguagePackComponentConfig> recognition =
      speech::GetLanguageComponentConfigMatchingLanguageSubtag(
          recognition_locale);
  std::optional<speech::SodaLanguagePackComponentConfig> ui =
      speech::GetLanguageComponentConfigMatchingLanguageSubtag(ui_locale);
  return recognition && ui && recognition->language_code == ui->language_code;
}

}  // namespace

std::string GetHotlRecognitionLanguage(Profile& profile) {
  return GetTtcRecognitionLanguage(profile);
}

void PrecacheSodaForHotl(Profile& profile) {
  if (!base::FeatureList::IsEnabled(kTtcHotlClickConfirmation)) {
    return;
  }
  PrecacheSodaForTtc(profile);
}

std::optional<HotlValidator::RecognizerOptions>
MaybeCreateSodaRecognizerOptions(Profile& profile, Conversation& conversation) {
  if (!speech::IsOnDeviceSpeechRecognitionSupported() ||
      !SodaHotlSpeechRecognizer::IsAvailableForProfile(profile)) {
    return std::nullopt;
  }
  const std::string locale = GetHotlRecognitionLanguage(profile);
  if (!MatchesUiLanguage(locale, g_browser_process->GetApplicationLocale())) {
    return std::nullopt;
  }
  return HotlValidator::RecognizerOptions(
      conversation, std::make_unique<SodaHotlSpeechRecognizer>(profile),
      locale);
}

}  // namespace ttc::hotl
