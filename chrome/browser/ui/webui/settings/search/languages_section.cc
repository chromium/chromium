// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/languages_section.h"

#include "base/check.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ui/webui/settings/settings_utils.h"
#endif

namespace settings_search {

namespace {

using mojom::SettingId;

constexpr int kLanguagesBreadcrumbs[] = {IDS_SETTINGS_LANGUAGES_PAGE_TITLE};

}  // namespace

LanguagesSection::LanguagesSection(SettingsSearchRegistry* registry,
                                   Profile* profile)
    : SettingsSection(registry) {
  CHECK(profile);
  RegisterSearchItems(profile);
}

LanguagesSection::~LanguagesSection() = default;

void LanguagesSection::RegisterSearchItems(Profile* profile) {
  // Mirrors page_visibility.ts: guests don't get the Languages page outside
  // ChromeOS.
#if !BUILDFLAG(IS_CHROMEOS)
  if (settings_utils::IsGuest(profile)) {
    return;
  }
#endif

  Page(registry(), chrome::kLanguageOptionsSubPage, /*breadcrumb_ids=*/{})
      .Add(SettingId::kLanguages, IDS_SETTINGS_LANGUAGES_PAGE_TITLE,
           IDS_SETTINGS_TAG_LANGUAGES);

  Page languages(registry(), chrome::kLanguageOptionsSubPage,
                 kLanguagesBreadcrumbs);
#if BUILDFLAG(IS_CHROMEOS)
  languages.Add(SettingId::kOpenChromeOsLanguagesSettings,
                IDS_SETTINGS_LANGUAGES_OPEN_CHROME_OS_SETTINGS_LABEL);
#else
  languages.Add(SettingId::kPreferredLanguages,
                IDS_SETTINGS_LANGUAGES_CARD_TITLE,
                IDS_SETTINGS_TAG_PREFERRED_LANGUAGES);
  languages.Add(SettingId::kSpellCheck,
                IDS_SETTINGS_LANGUAGES_OFFER_TO_ENABLE_SPELL_CHECK,
                IDS_SETTINGS_TAG_SPELL_CHECK);
  languages.Add(SettingId::kGoogleTranslate,
                IDS_SETTINGS_LANGUAGES_OFFER_TO_ENABLE_TRANSLATE);
#endif
}

}  // namespace settings_search
