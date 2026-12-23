// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/global_media_controls/live_translate_combobox_model.h"

#include <optional>
#include <string>
#include <vector>

#include "base/i18n/language_tag.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/profiles/profile.h"
#include "components/application_locale_storage/application_locale_storage.h"
#include "components/live_caption/pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/translate/core/browser/translate_prefs.h"

namespace {
bool LanguageSupportsTranslate(
    const translate::TranslateLanguageInfo& language) {
  // The language must be marked as translatable.
  if (!language.supports_translate) {
    return false;
  }

  if (language.code == base::i18n::GetKnownLanguageTag("zh-CN") ||
      language.code == base::i18n::GetKnownLanguageTag("zh-TW")) {
    // In Translate, general Chinese is not used, and the sub code is
    // necessary as a language code for the Translate server.
    return true;
  }

  if (language.code == base::i18n::GetKnownLanguageTag("mni-Mtei")) {
    // Translate uses the Meitei Mayek script for Manipuri.
    return true;
  }

  if (language.code.language_subtag() == "nb") {
    // Norwegian Bokmål (nb) is listed as supporting translate but the
    // Translate server only supports Norwegian (no).
    return false;
  }

  // For all other languages only base languages are supported.
  return language.code == language.code.WithLanguageSubtagOnly();
}
}  // namespace

struct LiveTranslateComboboxModel::LanguageInfo {
  base::i18n::LanguageTag code;
  std::u16string display_name;
};

LiveTranslateComboboxModel::LiveTranslateComboboxModel(Profile* profile)
    : profile_(profile) {
  std::vector<translate::TranslateLanguageInfo> language_list =
      translate::TranslatePrefs::GetLanguageInfoList(
          g_browser_process->GetFeatures()
              ->application_locale_storage()
              ->GetTag(),
          true);

  for (const auto& language : language_list) {
    if (LanguageSupportsTranslate(language)) {
      languages_.push_back(
          {.code = language.code,
           .display_name = base::UTF8ToUTF16(language.display_name)});
    }
  }
}

LiveTranslateComboboxModel::~LiveTranslateComboboxModel() = default;

size_t LiveTranslateComboboxModel::GetItemCount() const {
  return languages_.size();
}

std::u16string LiveTranslateComboboxModel::GetItemAt(size_t index) const {
  return languages_[index].display_name;
}

std::optional<size_t> LiveTranslateComboboxModel::GetDefaultIndex() const {
  const base::i18n::LanguageTag target_language =
      profile_->GetPrefs()->GetLanguageTag(
          prefs::kLiveTranslateTargetLanguageCode);
  for (size_t i = 0; i < languages_.size(); i++) {
    if (target_language == languages_[i].code) {
      return i;
    }
  }

  return 0;
}

void LiveTranslateComboboxModel::UpdateTargetLanguageIndex(int index) {
  profile_->GetPrefs()->SetLanguageTag(prefs::kLiveTranslateTargetLanguageCode,
                                       languages_[index].code);
}
