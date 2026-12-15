// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/speech/soda_speech_installer.h"

#include <optional>
#include <string>
#include <string_view>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/check_is_test.h"
#include "base/feature_list.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ttc/core/features.h"
#include "chrome/browser/ttc/core/speech/deictic_word_detector.h"
#include "components/actor/core/actor_features.h"
#include "components/live_caption/pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/soda/constants.h"
#include "components/soda/soda_installer.h"
#include "components/soda/soda_util.h"

namespace ttc {

std::string GetTtcRecognitionLanguage(Profile& profile) {
  PrefService& profile_prefs = CHECK_DEREF(profile.GetPrefs());
  const PrefService::Preference* language_pref =
      profile_prefs.FindPreference(prefs::kLiveCaptionLanguageCode);
  if (language_pref && !language_pref->IsDefaultValue()) {
    return prefs::GetLiveCaptionLanguageCode(&profile_prefs);
  }

  CHECK(g_browser_process);
  return std::string(speech::GetDefaultLiveCaptionLanguage(
      g_browser_process->GetApplicationLocale(), profile_prefs));
}

bool IsTtcOnDeviceSpeechEnabled() {
  return base::FeatureList::IsEnabled(kTtcHotlClickConfirmation) ||
         (base::FeatureList::IsEnabled(actor::kActorGetPointerTool) &&
          actor::kActorGetPointerToolSpeechCapture.Get());
}

bool ShouldPrecacheSodaForLanguage(std::string_view language) {
  return base::FeatureList::IsEnabled(kTtcHotlClickConfirmation) ||
         (base::FeatureList::IsEnabled(actor::kActorGetPointerTool) &&
          actor::kActorGetPointerToolSpeechCapture.Get() &&
          DeicticWordDetector::IsLanguageSupported(language));
}

bool IsTtcSodaReadyForLanguage(std::string_view language) {
  if (!speech::IsOnDeviceSpeechRecognitionSupported()) {
    return false;
  }

  speech::SodaInstaller* soda_installer = speech::SodaInstaller::GetInstance();
  if (!soda_installer) {
    return false;
  }

  std::optional<speech::SodaLanguagePackComponentConfig> config =
      speech::GetLanguageComponentConfigMatchingLanguageSubtag(language);
  return config.has_value() &&
         soda_installer->IsLanguageEnabled(config->language_name) &&
         soda_installer->IsSodaInstalled(config->language_code);
}

bool IsRelevantSodaInstallErrorForTtc(std::string_view target_language,
                                      speech::LanguageCode error_language) {
  if (error_language == speech::LanguageCode::kNone) {
    return true;
  }
  std::optional<speech::SodaLanguagePackComponentConfig> config =
      speech::GetLanguageComponentConfigMatchingLanguageSubtag(target_language);
  return config.has_value() && config->language_code == error_language;
}

bool PrecacheSodaForTtc(Profile& profile) {
  if (!IsTtcOnDeviceSpeechEnabled()) {
    return false;
  }
  return PrecacheSodaForTtc(GetTtcRecognitionLanguage(profile));
}

bool PrecacheSodaForTtc(std::string_view target_language) {
  if (!ShouldPrecacheSodaForLanguage(target_language) ||
      !speech::IsOnDeviceSpeechRecognitionSupported()) {
    return false;
  }

  speech::SodaInstaller* soda_installer = speech::SodaInstaller::GetInstance();
  if (!soda_installer) {
    CHECK_IS_TEST();
    return false;
  }

  CHECK(g_browser_process);
  PrefService* global_prefs = g_browser_process->local_state();
  CHECK(global_prefs);

  std::optional<speech::SodaLanguagePackComponentConfig> config =
      speech::GetLanguageComponentConfigMatchingLanguageSubtag(target_language);
  if (!config.has_value() ||
      !soda_installer->IsLanguageEnabled(config->language_name)) {
    return false;
  }

  if (!soda_installer->IsSodaBinaryInstalled() &&
      !soda_installer->IsSodaDownloading(speech::LanguageCode::kNone)) {
    soda_installer->InstallSoda(global_prefs);
  }

  if (soda_installer->InstalledLanguages().contains(config->language_code)) {
    soda_installer->SetUninstallTimer(global_prefs, config->language_name);
  } else if (!soda_installer->IsSodaLanguageDownloading(
                 config->language_code)) {
    soda_installer->InstallLanguage(config->language_name, global_prefs);
  }
  return true;
}

}  // namespace ttc
