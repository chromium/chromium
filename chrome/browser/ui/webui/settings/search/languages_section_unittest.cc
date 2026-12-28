// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/languages_section.h"

#include <string>

#include "build/build_config.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_item.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/browser/ui/webui/settings/search/settings_section_test_base.h"
#include "chrome/grit/generated_resources.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/login/users/fake_chrome_user_manager.h"
#else
#include "chrome/test/base/testing_profile.h"
#endif

namespace settings_search {

namespace {

using mojom::SettingId;
using ::testing::ElementsAre;
using ::testing::ElementsAreArray;
using ::testing::IsEmpty;
using ::testing::UnorderedElementsAre;

using LanguagesSectionTest = SettingsSectionTestBase<LanguagesSection>;

TEST_F(LanguagesSectionTest, RegistersLanguagesItems) {
  RegisterItems();

#if BUILDFLAG(IS_CHROMEOS)
  EXPECT_THAT(GetIds(),
              UnorderedElementsAre(SettingId::kLanguages,
                                   SettingId::kOpenChromeOsLanguagesSettings));
#else
  EXPECT_THAT(GetIds(), UnorderedElementsAre(SettingId::kLanguages,
                                             SettingId::kPreferredLanguages,
                                             SettingId::kSpellCheck,
                                             SettingId::kGoogleTranslate));
#endif
}

TEST_F(LanguagesSectionTest, ItemMetadata) {
  RegisterItems();

  const std::u16string languages_title =
      l10n_util::GetStringUTF16(IDS_SETTINGS_LANGUAGES_PAGE_TITLE);

  const SettingsSearchItem& languages = GetItem(SettingId::kLanguages);
  EXPECT_EQ("/languages", languages.route_path());
  EXPECT_EQ(languages_title, languages.GetTitle());
  EXPECT_THAT(languages.breadcrumbs(), IsEmpty());
  EXPECT_THAT(languages.GetSynonyms(),
              ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_LANGUAGES)));

#if BUILDFLAG(IS_CHROMEOS)
  const SettingsSearchItem& os_languages =
      GetItem(SettingId::kOpenChromeOsLanguagesSettings);
  EXPECT_EQ("/languages", os_languages.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_SETTINGS_LANGUAGES_OPEN_CHROME_OS_SETTINGS_LABEL),
            os_languages.GetTitle());
  EXPECT_THAT(os_languages.breadcrumbs(), ElementsAre(languages_title));
  EXPECT_THAT(os_languages.GetSynonyms(), IsEmpty());
#else
  const SettingsSearchItem& preferred = GetItem(SettingId::kPreferredLanguages);
  EXPECT_EQ("/languages", preferred.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_LANGUAGES_CARD_TITLE),
            preferred.GetTitle());
  EXPECT_THAT(preferred.breadcrumbs(), ElementsAre(languages_title));
  EXPECT_THAT(
      preferred.GetSynonyms(),
      ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_PREFERRED_LANGUAGES)));

  const SettingsSearchItem& spell_check = GetItem(SettingId::kSpellCheck);
  EXPECT_EQ("/languages", spell_check.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_SETTINGS_LANGUAGES_OFFER_TO_ENABLE_SPELL_CHECK),
            spell_check.GetTitle());
  EXPECT_THAT(spell_check.breadcrumbs(), ElementsAre(languages_title));
  EXPECT_THAT(spell_check.GetSynonyms(),
              ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_SPELL_CHECK)));

  const SettingsSearchItem& translate = GetItem(SettingId::kGoogleTranslate);
  EXPECT_EQ("/languages", translate.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_SETTINGS_LANGUAGES_OFFER_TO_ENABLE_TRANSLATE),
            translate.GetTitle());
  EXPECT_THAT(translate.breadcrumbs(), ElementsAre(languages_title));
  EXPECT_THAT(translate.GetSynonyms(), IsEmpty());
#endif
}

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(LanguagesSectionTest, GuestRegistersItems) {
  user_manager()->LoginUser(user_manager()->AddGuestUser()->GetAccountId());
  RegisterItems();

  EXPECT_THAT(GetIds(),
              UnorderedElementsAre(SettingId::kLanguages,
                                   SettingId::kOpenChromeOsLanguagesSettings));
}
#else
TEST_F(LanguagesSectionTest, GuestRegistersNothing) {
  profile().SetGuestSession(true);
  RegisterItems();

  EXPECT_THAT(GetIds(), IsEmpty());
}
#endif

}  // namespace

}  // namespace settings_search
