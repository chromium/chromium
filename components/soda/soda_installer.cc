// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/soda/soda_installer.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/check_deref.h"
#include "base/feature_list.h"
#include "base/i18n/icubridge/default_icu_locale.h"
#include "base/i18n/rtl.h"
#include "base/metrics/histogram_functions.h"
#include "base/observer_list.h"
#include "base/strings/string_split.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/live_caption/pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/soda/constants.h"
#include "components/soda/pref_names.h"
#include "media/base/media_switches.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_features.h"
#include "ash/constants/ash_pref_names.h"
#include "base/json/values_util.h"
#include "base/strings/string_util.h"
#include "components/soda/soda_features.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace {

constexpr int kSodaCleanUpDelayInDays = 30;
const constexpr char* const kDefaultEnabledLanguages[] = {
    "en-US", "fr-FR",       "it-IT",       "de-DE", "es-ES", "ja-JP",
    "hi-IN", "pt-BR",       "ko-KR",       "pl-PL", "th-TH", "tr-TR",
    "id-ID", "cmn-Hans-CN", "cmn-Hant-TW", "vi-VN", "ru-RU"};

}  // namespace

namespace speech {

SodaInstaller* g_instance = nullptr;

// static
SodaInstaller* SodaInstaller::GetInstance() {
#if BUILDFLAG(IS_CHROMEOS)
  DCHECK(
      base::FeatureList::IsEnabled(ash::features::kOnDeviceSpeechRecognition));
#endif  // BUILDFLAG(IS_CHROMEOS)
  return g_instance;
}

SodaInstaller::SodaInstaller() {
  DCHECK_EQ(nullptr, g_instance);
  g_instance = this;
}

SodaInstaller::~SodaInstaller() {
  DCHECK_EQ(this, g_instance);
  g_instance = nullptr;
}

// static
void SodaInstaller::RegisterLocalStatePrefs(PrefRegistrySimple* registry) {
  SodaInstaller::RegisterRegisteredLanguagePackPref(registry);

  registry->RegisterBooleanPref(prefs::kSodaPreemptiveDownloadInitiated, false);
  registry->RegisterListPref(prefs::kSodaLanguagePacksRemovedDueToExpiration);

  for (const SodaLanguagePackComponentConfig& config :
       kLanguageComponentConfigs) {
    registry->RegisterTimePref(config.scheduled_deletion_time_pref,
                               base::Time());
  }

#if BUILDFLAG(IS_CHROMEOS)
  registry->RegisterDictionaryPref(prefs::kSodaRegionalScheduledDeletionTimes);
#else
  // Handle non-Chrome-OS logic here. We need to keep the implementation of this
  // method in the parent class to avoid duplicate declaration build errors
  // (specifically on Windows).
  registry->RegisterFilePathPref(prefs::kSodaBinaryPath, base::FilePath());

  // Register language pack config path preferences.
  for (const SodaLanguagePackComponentConfig& config :
       kLanguageComponentConfigs) {
    registry->RegisterFilePathPref(config.config_path_pref, base::FilePath());
  }
#endif  // BUILDFLAG(IS_CHROMEOS)
}

void SodaInstaller::Init(PrefService* profile_prefs,
                         PrefService* global_prefs) {
#if BUILDFLAG(IS_CHROMEOS)
  if (!base::FeatureList::IsEnabled(
          ash::features::kOnDeviceSpeechRecognition) ||
      soda_installer_initialized_) {
#else  // !BUILDFLAG(IS_CHROMEOS)
  if (soda_installer_initialized_) {
#endif
    return;
  }

  bool preemptive_download_enabled =
      base::FeatureList::IsEnabled(media::kPreemptiveSodaDownload) &&
      !global_prefs->GetBoolean(prefs::kSodaPreemptiveDownloadInitiated);

  if (preemptive_download_enabled) {
    global_prefs->SetBoolean(prefs::kSodaPreemptiveDownloadInitiated, true);
    base::UmaHistogramBoolean(kSodaPreemptiveDownloadStarted, true);
    RegisterLanguage(GetDefaultLiveCaptionLanguage(
                         base::i18n::GetDefaultIcuLocale().tag_string(),
                         CHECK_DEREF(profile_prefs)),
                     global_prefs);
  }

  // Uninstall unused language packs, even if features using SODA are enabled.
  // `MaybeUninstallSoda` will not uninstall default languages for enabled
  // features.
  MaybeUninstallSoda(profile_prefs, global_prefs);

  // Register SODA if a feature is actively using SODA or used it recently.
  if (IsAnyFeatureUsingSodaEnabled(profile_prefs) ||
      WasSodaUsedRecently(global_prefs) || preemptive_download_enabled) {
    soda_installer_initialized_ = true;
    SodaInstaller::GetInstance()->InstallSoda(global_prefs);
    InitLanguages(profile_prefs, global_prefs);
  }
}

void SodaInstaller::InitLanguages(PrefService* profile_prefs,
                                  PrefService* global_prefs) {
  if (global_prefs->GetList(prefs::kSodaRegisteredLanguagePacks).empty()) {
    RegisterLanguage(prefs::GetLiveCaptionLanguageCode(profile_prefs),
                     global_prefs);
  }

  for (const auto& language :
       global_prefs->GetList(prefs::kSodaRegisteredLanguagePacks)) {
    SodaInstaller::GetInstance()->InstallLanguage(language.GetString(),
                                                  global_prefs);
  }
}

void SodaInstaller::SetUninstallTimer(PrefService* global_prefs,
                                      std::string_view language) {
  const base::Time deletion_time =
      base::Time::Now() + base::Days(kSodaCleanUpDelayInDays);
  if (const std::optional<SodaLanguagePackComponentConfig> config =
          GetLanguageComponentConfig(language)) {
    global_prefs->SetTime(config->scheduled_deletion_time_pref, deletion_time);
    return;
  }

#if BUILDFLAG(IS_CHROMEOS)
  if (const std::optional<std::string> regional_key =
          GetRegionalDeletionTimeKey(language)) {
    ScopedDictPrefUpdate update(global_prefs,
                                prefs::kSodaRegionalScheduledDeletionTimes);
    update->Set(*regional_key, base::TimeToValue(deletion_time));
  }
#endif  // BUILDFLAG(IS_CHROMEOS)
}

std::string SodaInstaller::GetLanguageDlcNameForLocale(
    std::string_view locale) const {
  return std::string();
}

bool SodaInstaller::IsSodaInstalled(LanguageCode language_code) const {
  return (soda_binary_installed_ && IsLanguageInstalled(language_code));
}

bool SodaInstaller::IsSodaBinaryInstalled() const {
  return soda_binary_installed_;
}

const std::set<LanguageCode> SodaInstaller::InstalledLanguages() const {
  return installed_languages_;
}

bool SodaInstaller::IsLanguageInstalled(LanguageCode language_code) const {
  return installed_languages_.contains(language_code);
}

void SodaInstaller::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void SodaInstaller::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

void SodaInstaller::NotifySodaInstalledForTesting(LanguageCode language_code) {
  // TODO: Call the actual functions in SodaInstallerImpl and
  // SodaInstallerImpleChromeOS that do this logic
  // (e.g. SodaInstallerImpl::OnSodaBinaryInstalled) rather than faking it.

  // If language code is none, this signifies that the SODA binary installed.
  if (language_code == LanguageCode::kNone) {
    soda_binary_installed_ = true;
    is_soda_downloading_ = false;
    for (LanguageCode installed_language : installed_languages_) {
      NotifyOnSodaInstalled(installed_language);
    }
    return;
  }

  // Otherwise, this means a language pack installed.
  installed_languages_.insert(language_code);
  language_pack_progress_.erase(language_code);
  if (soda_binary_installed_) {
    NotifyOnSodaInstalled(language_code);
  }
}

void SodaInstaller::NotifySodaErrorForTesting(LanguageCode language_code,
                                              ErrorCode error_code) {
  // TODO: Call the actual functions in SodaInstallerImpl and
  // SodaInstallerImpleChromeOS that do this logic rather than faking it.
  if (language_code == LanguageCode::kNone) {
    // Error with the SODA binary download.
    soda_binary_installed_ = false;
    is_soda_downloading_ = false;
    language_pack_progress_.clear();
  } else {
    // Error with the language pack download.
    language_pack_progress_.erase(language_code);
  }
  NotifyOnSodaInstallError(language_code, error_code);
}

void SodaInstaller::UninstallSodaForTesting() {
  soda_binary_installed_ = false;
  is_soda_downloading_ = false;
  soda_installer_initialized_ = false;
  installed_languages_.clear();
  language_pack_progress_.clear();
}

void SodaInstaller::NotifySodaProgressForTesting(int progress,
                                                 LanguageCode language_code) {
  // TODO: Call the actual functions in SodaInstallerImpl and
  // SodaInstallerImpleChromeOS that do this logic rather than faking it.
  if (language_code == LanguageCode::kNone) {
    // SODA binary download progress.
    soda_binary_installed_ = false;
    is_soda_downloading_ = true;
  } else {
    // Language pack download progress.
    language_pack_progress_.insert_or_assign(language_code, progress);
  }
  NotifyOnSodaProgress(language_code, progress);
}

bool SodaInstaller::IsAnyLanguagePackInstalledForTesting() const {
  return !installed_languages_.empty();
}

void SodaInstaller::RegisterRegisteredLanguagePackPref(
    PrefRegistrySimple* registry) {
  // TODO: Default to one of the user's languages.
  base::ListValue default_languages;
  default_languages.Append(base::Value(kUsEnglishLocale));
  registry->RegisterListPref(prefs::kSodaRegisteredLanguagePacks,
                             std::move(default_languages));
}

void SodaInstaller::NotifyOnSodaInstalled(LanguageCode language_code) {
  error_codes_.erase(language_code);
  for (Observer& observer : observers_) {
    observer.OnSodaInstalled(language_code);
  }
}

void SodaInstaller::NotifyOnSodaInstallError(LanguageCode language_code,
                                             ErrorCode error_code) {
  error_codes_[language_code] = error_code;
  for (Observer& observer : observers_) {
    observer.OnSodaInstallError(language_code, error_code);
  }
}

void SodaInstaller::NotifyOnSodaProgress(LanguageCode language_code,
                                         int progress) {
  for (Observer& observer : observers_) {
    observer.OnSodaProgress(language_code, progress);
  }
}

void SodaInstaller::RegisterLanguage(std::string_view language,
                                     PrefService* global_prefs) {
  ScopedListPrefUpdate update(global_prefs,
                              prefs::kSodaRegisteredLanguagePacks);
  if (!update->contains(language)) {
    update->Append(language);
  }

  ScopedListPrefUpdate removed_update(
      global_prefs, prefs::kSodaLanguagePacksRemovedDueToExpiration);
  if (removed_update->contains(language)) {
    base::UmaHistogramBoolean(
        GetRedownloadedAfterExpirationMetricForLanguage(language), true);
    removed_update->EraseValue(base::Value(language));
  }

  SetUninstallTimer(global_prefs, language);
}

void SodaInstaller::UnregisterLanguage(std::string_view language,
                                       PrefService* global_prefs) {
  ScopedListPrefUpdate update(global_prefs,
                              prefs::kSodaRegisteredLanguagePacks);
  if (update->contains(language)) {
    update->EraseValue(base::Value(language));
  }
  ClearRegionalDeletionTime(global_prefs, language);
}

void SodaInstaller::UnregisterLanguages(PrefService* global_prefs) {
  ScopedListPrefUpdate update(global_prefs,
                              prefs::kSodaRegisteredLanguagePacks);
  update->clear();
#if BUILDFLAG(IS_CHROMEOS)
  if (!global_prefs->GetDict(prefs::kSodaRegionalScheduledDeletionTimes)
           .empty()) {
    global_prefs->ClearPref(prefs::kSodaRegionalScheduledDeletionTimes);
  }
#endif  // BUILDFLAG(IS_CHROMEOS)
}

void SodaInstaller::ClearRegionalDeletionTime(PrefService* global_prefs,
                                              std::string_view language) {
#if BUILDFLAG(IS_CHROMEOS)
  const std::optional<std::string> regional_key =
      GetRegionalDeletionTimeKey(language);
  if (!regional_key.has_value() ||
      !global_prefs->GetDict(prefs::kSodaRegionalScheduledDeletionTimes)
           .contains(*regional_key)) {
    return;
  }
  ScopedDictPrefUpdate update(global_prefs,
                              prefs::kSodaRegionalScheduledDeletionTimes);
  update->Remove(*regional_key);
#endif  // BUILDFLAG(IS_CHROMEOS)
}

bool SodaInstaller::IsLanguageEnabled(std::string_view language) {
  return std::ranges::contains(GetLiveCaptionEnabledLanguages(), language);
}

bool SodaInstaller::IsLanguageAvailable(LanguageCode language_code) const {
  if (language_code == LanguageCode::kNone) {
    return false;
  }
  for (const std::string& language : GetAvailableLanguages()) {
    if (GetLanguageCode(language) == language_code) {
      return true;
    }
  }
  return false;
}

bool SodaInstaller::IsSodaLanguageDownloading(
    LanguageCode language_code) const {
  return (is_soda_downloading_ && IsLanguageInstalled(language_code)) ||
         language_pack_progress_.contains(language_code);
}

bool SodaInstaller::IsSodaDownloading(LanguageCode language_code) const {
  return is_soda_downloading_ ||
         language_pack_progress_.contains(language_code);
}

std::optional<SodaInstaller::ErrorCode> SodaInstaller::GetSodaInstallErrorCode(
    LanguageCode language_code) const {
  if (IsSodaDownloading(language_code)) {
    return std::nullopt;
  }

  const auto error_code = error_codes_.find(language_code);
  if (error_code != error_codes_.end()) {
    return error_code->second;
  }
  return std::nullopt;
}

std::vector<std::string> SodaInstaller::GetLiveCaptionEnabledLanguages() const {
  std::vector<std::string> enabled_languages = base::SplitString(
      base::GetFieldTrialParamValueByFeature(
          media::kLiveCaptionExperimentalLanguages, "available_languages"),
      ",", base::TRIM_WHITESPACE, base::SPLIT_WANT_ALL);

  for (const char* const enabled_language : kDefaultEnabledLanguages) {
    enabled_languages.push_back(enabled_language);
  }

  return enabled_languages;
}

void SodaInstaller::MaybeUninstallSoda(PrefService* profile_prefs,
                                       PrefService* global_prefs) {
#if BUILDFLAG(IS_CHROMEOS)
  if (IsAnyFeatureUsingSodaEnabled(profile_prefs)) {
    // Don't uninstall any language packs if any feature using SODA is enabled
    // on ChromeOS.
    // TODO(crbug.com/433572124): Implement IsLanguageActiveDefault on
    // ChromeOS.
    return;
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  // Iterate through language packs and uninstall if scheduled deletion time
  // has passed.
  std::vector<std::string> languages_to_uninstall;
  for (const auto& language :
       global_prefs->GetList(prefs::kSodaRegisteredLanguagePacks)) {
    const std::string& language_name = language.GetString();
    const std::optional<SodaLanguagePackComponentConfig> config =
        GetLanguageComponentConfig(language_name);
    const std::optional<std::string> regional_key =
        config.has_value() ? std::nullopt
                           : GetRegionalDeletionTimeKey(language_name);
    if (!config.has_value() && !regional_key.has_value()) {
      continue;
    }

#if !BUILDFLAG(IS_CHROMEOS)
    // Don't uninstall language pack if it's the default language for a feature
    // that's currently enabled.
    if (IsLanguageActiveDefault(language_name, profile_prefs)) {
      continue;
    }
#endif  // !BUILDFLAG(IS_CHROMEOS)

    const base::Time language_deletion_time =
        config.has_value()
            ? global_prefs->GetTime(config->scheduled_deletion_time_pref)
            : GetRegionalScheduledDeletionTime(global_prefs, *regional_key);

    if (regional_key.has_value() && language_deletion_time.is_null()) {
      // Seed a deletion timer for regional packs persisted before regional
      // deletion times were tracked so they expire after the cleanup delay.
      SetUninstallTimer(global_prefs, *regional_key);
      continue;
    }

    if (!language_deletion_time.is_null() &&
        language_deletion_time <= base::Time::Now()) {
      const std::string& uninstall_language =
          regional_key.has_value() ? *regional_key : language_name;
      languages_to_uninstall.push_back(uninstall_language);
      base::UmaHistogramBoolean(
          GetUninstalledDueToExpirationMetricForLanguage(uninstall_language),
          true);

      ScopedListPrefUpdate removed_update(
          global_prefs, prefs::kSodaLanguagePacksRemovedDueToExpiration);
      if (!removed_update->contains(uninstall_language)) {
        removed_update->Append(uninstall_language);
      }
    }
  }

  // Now iterate over the collected languages and uninstall them.
  for (const auto& language : languages_to_uninstall) {
    UninstallLanguage(language, global_prefs);
  }

  const bool cleared_untimed_leftovers = ClearUntimedLeftoverLanguagePacks(
      global_prefs, !languages_to_uninstall.empty());

  // If no registered language packs remain, uninstall the SODA library.
  if ((!languages_to_uninstall.empty() || cleared_untimed_leftovers) &&
      !IsAnyFeatureUsingSodaEnabled(profile_prefs) &&
      global_prefs->GetList(prefs::kSodaRegisteredLanguagePacks).empty()) {
    UninstallSoda(global_prefs);
  }
}

bool SodaInstaller::WasSodaUsedRecently(PrefService* global_prefs) {
  for (const auto& language :
       global_prefs->GetList(prefs::kSodaRegisteredLanguagePacks)) {
    const base::Time language_deletion_time =
        GetScheduledDeletionTime(global_prefs, language.GetString());

    // The deletion time will be set if a feature using SODA was disabled.
    if (!language_deletion_time.is_null() &&
        language_deletion_time > base::Time::Now()) {
      return true;
    }
  }

  return false;
}

bool SodaInstaller::IsAnyFeatureUsingSodaEnabled(PrefService* prefs) const {
  // Both standard UI and headless Live Caption use Small Expert Model instead
  // of SODA when kLiveCaptionSpeechRecognitionSmallExpertModel is enabled.
  const bool live_or_headless_caption_uses_soda =
      (prefs->GetBoolean(prefs::kLiveCaptionEnabled) ||
       prefs->GetBoolean(prefs::kHeadlessCaptionEnabled)) &&
      !base::FeatureList::IsEnabled(
          media::kLiveCaptionSpeechRecognitionSmallExpertModel);

#if BUILDFLAG(IS_CHROMEOS)
  return live_or_headless_caption_uses_soda ||
         prefs->GetBoolean(ash::prefs::kAccessibilityDictationEnabled) ||
         prefs->GetBoolean(ash::prefs::kProjectorCreationFlowEnabled) ||
         prefs->GetString(
             ash::prefs::kClassManagementToolsAvailabilitySetting) == "teacher";
#else  // !BUILDFLAG(IS_CHROMEOS)
  return live_or_headless_caption_uses_soda;
#endif
}

base::Time SodaInstaller::GetScheduledDeletionTime(
    const PrefService* global_prefs,
    std::string_view language) const {
  if (const std::optional<SodaLanguagePackComponentConfig> config =
          GetLanguageComponentConfig(language)) {
    return global_prefs->GetTime(config->scheduled_deletion_time_pref);
  }

  if (const std::optional<std::string> regional_key =
          GetRegionalDeletionTimeKey(language)) {
    return GetRegionalScheduledDeletionTime(global_prefs, *regional_key);
  }

  return base::Time();
}

base::Time SodaInstaller::GetRegionalScheduledDeletionTime(
    const PrefService* global_prefs,
    std::string_view regional_key) const {
#if BUILDFLAG(IS_CHROMEOS)
  const base::DictValue& regional_times =
      global_prefs->GetDict(prefs::kSodaRegionalScheduledDeletionTimes);
  if (const std::optional<base::Time> deletion_time =
          base::ValueToTime(regional_times.Find(regional_key))) {
    return *deletion_time;
  }
#endif  // BUILDFLAG(IS_CHROMEOS)
  return base::Time();
}

std::optional<std::string> SodaInstaller::GetRegionalDeletionTimeKey(
    std::string_view language) const {
#if BUILDFLAG(IS_CHROMEOS)
  if (!base::FeatureList::IsEnabled(kCrosSodaRegionalAutoUninstall) ||
      GetLanguageComponentConfig(language).has_value()) {
    return std::nullopt;
  }
  const std::string canonical = CanonicalizeLocale(language);
  for (const std::string& available : GetAvailableLanguages()) {
    if (base::EqualsCaseInsensitiveASCII(available, canonical)) {
      return available;
    }
  }
#endif  // BUILDFLAG(IS_CHROMEOS)
  return std::nullopt;
}

bool SodaInstaller::ClearUntimedLeftoverLanguagePacks(
    PrefService* global_prefs,
    bool had_expiration_this_pass) {
#if BUILDFLAG(IS_CHROMEOS)
  const bool had_expiration =
      had_expiration_this_pass ||
      !global_prefs->GetList(prefs::kSodaLanguagePacksRemovedDueToExpiration)
           .empty();
  if (!had_expiration ||
      !base::FeatureList::IsEnabled(kCrosSodaGraceWindowCleanup) ||
      WasSodaUsedRecently(global_prefs)) {
    return false;
  }

  // `kSodaRegisteredLanguagePacks` defaults to `["en-US"]` with a null
  // deletion timer. When only untimed `kLanguageComponentConfigs` entries
  // remain, clear them so `UninstallSoda()` can reclaim `libsoda`.
  std::vector<std::string> untimed_leftovers;
  for (const auto& language :
       global_prefs->GetList(prefs::kSodaRegisteredLanguagePacks)) {
    const std::string& language_name = language.GetString();
    if (!GetLanguageComponentConfig(language_name).has_value() ||
        !GetScheduledDeletionTime(global_prefs, language_name).is_null()) {
      return false;
    }
    untimed_leftovers.push_back(language_name);
  }
  if (untimed_leftovers.empty()) {
    return false;
  }

  const std::vector<std::string> available_languages = GetAvailableLanguages();
  for (const std::string& language : untimed_leftovers) {
    const std::string canonical = CanonicalizeLocale(language);
    const bool is_available = std::ranges::any_of(
        available_languages, [&canonical](const std::string& available) {
          return base::EqualsCaseInsensitiveASCII(available, canonical);
        });
    if (is_available) {
      UninstallLanguage(language, global_prefs);
    } else {
      UnregisterLanguage(language, global_prefs);
    }
  }
  return true;
#else
  return false;
#endif  // BUILDFLAG(IS_CHROMEOS)
}

#if !BUILDFLAG(IS_CHROMEOS)
bool SodaInstaller::IsLanguageActiveDefault(std::string_view language,
                                            PrefService* profile_prefs) const {
  return IsAnyFeatureUsingSodaEnabled(profile_prefs) &&
         profile_prefs->GetString(prefs::kLiveCaptionLanguageCode) == language;
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

}  // namespace speech
