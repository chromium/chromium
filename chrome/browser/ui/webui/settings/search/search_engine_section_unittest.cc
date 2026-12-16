// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/search_engine_section.h"

#include <vector>

#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_item.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/browser/ui/webui/settings/search/settings_section_test_base.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "components/search_engines/search_engines_switches.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/login/users/fake_chrome_user_manager.h"
#endif

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/grit/branded_strings.h"
#endif

namespace settings_search {

namespace {

using mojom::SettingId;
using ::testing::ElementsAre;
using ::testing::ElementsAreArray;
using ::testing::IsEmpty;
using ::testing::UnorderedElementsAre;
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
using ::testing::Contains;
using ::testing::Not;
#endif

class SearchEngineSectionTest
    : public SettingsSectionTestBase<SearchEngineSection> {
 protected:
  void InitFeatures(bool search_settings_update = false) {
    std::vector<base::test::FeatureRef> enabled;
    std::vector<base::test::FeatureRef> disabled;
    (search_settings_update ? enabled : disabled)
        .push_back(switches::kSearchSettingsUpdate);
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
    disabled.push_back(omnibox::kOmniboxEverywhere);
#endif
    feature_list_.InitWithFeatures(enabled, disabled);
  }

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
  void InitOmniboxEverywhereFeatures() {
    feature_list_.InitWithFeatures({omnibox::kOmniboxEverywhere},
                                   {switches::kSearchSettingsUpdate});
  }
#endif

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(SearchEngineSectionTest, RegistersDefaultSearchEngineItems) {
  InitFeatures();
  RegisterItems();

  EXPECT_THAT(GetIds(),
              UnorderedElementsAre(
                  SettingId::kSearchEngine, SettingId::kDefaultSearchEngine,
                  SettingId::kManageSearchEngines,
                  SettingId::kSearchEnginesKeyboardShortcut,
                  SettingId::kSearchEnginesList, SettingId::kSiteSearch,
                  SettingId::kInactiveSearchShortcuts));
}

TEST_F(SearchEngineSectionTest, DefaultItemMetadata) {
  InitFeatures();
  RegisterItems();

  const SettingsSearchItem& page = GetItem(SettingId::kSearchEngine);
  EXPECT_EQ("/search", page.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_SEARCH), page.GetTitle());
  EXPECT_THAT(page.breadcrumbs(), IsEmpty());
  EXPECT_THAT(page.GetSynonyms(),
              ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_SEARCH_ENGINE)));

  const SettingsSearchItem& default_engine =
      GetItem(SettingId::kDefaultSearchEngine);
  EXPECT_EQ("/search", default_engine.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_DEFAULT_SEARCH),
            default_engine.GetTitle());
  EXPECT_THAT(default_engine.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_SEARCH)));
  EXPECT_THAT(default_engine.GetSynonyms(), IsEmpty());

  const SettingsSearchItem& manage = GetItem(SettingId::kManageSearchEngines);
  EXPECT_EQ("/searchEngines", manage.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_SETTINGS_SEARCH_MANAGE_SEARCH_ENGINES_AND_SITE_SEARCH),
            manage.GetTitle());
  EXPECT_THAT(manage.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_SEARCH)));
  EXPECT_THAT(manage.GetSynonyms(), IsEmpty());

  const std::vector<std::u16string> expected_subpage_breadcrumbs = {
      l10n_util::GetStringUTF16(IDS_SETTINGS_SEARCH),
      l10n_util::GetStringUTF16(
          IDS_SETTINGS_SEARCH_MANAGE_SEARCH_ENGINES_AND_SITE_SEARCH)};

  const SettingsSearchItem& shortcut =
      GetItem(SettingId::kSearchEnginesKeyboardShortcut);
  EXPECT_EQ("/searchEngines", shortcut.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_SETTINGS_SEARCH_ENGINES_KEYBOARD_SHORTCUTS_TITLE),
            shortcut.GetTitle());
  EXPECT_THAT(shortcut.breadcrumbs(),
              ElementsAreArray(expected_subpage_breadcrumbs));

  const SettingsSearchItem& engines_list =
      GetItem(SettingId::kSearchEnginesList);
  EXPECT_EQ("/searchEngines", engines_list.route_path());
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_SETTINGS_SEARCH_ENGINES_SEARCH_ENGINES),
      engines_list.GetTitle());
  EXPECT_THAT(engines_list.breadcrumbs(),
              ElementsAreArray(expected_subpage_breadcrumbs));

  const SettingsSearchItem& site_search = GetItem(SettingId::kSiteSearch);
  EXPECT_EQ("/searchEngines", site_search.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_SEARCH_ENGINES_SITE_SEARCH),
            site_search.GetTitle());
  EXPECT_THAT(site_search.breadcrumbs(),
              ElementsAreArray(expected_subpage_breadcrumbs));

  const SettingsSearchItem& inactive =
      GetItem(SettingId::kInactiveSearchShortcuts);
  EXPECT_EQ("/searchEngines", inactive.route_path());
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_SETTINGS_SEARCH_ENGINES_INACTIVE_SHORTCUTS),
      inactive.GetTitle());
  EXPECT_THAT(inactive.breadcrumbs(),
              ElementsAreArray(expected_subpage_breadcrumbs));
}

TEST_F(SearchEngineSectionTest, SearchSettingsUpdateLayout) {
  InitFeatures(/*search_settings_update=*/true);
  RegisterItems();

  EXPECT_THAT(GetIds(),
              UnorderedElementsAre(
                  SettingId::kSearchEngine, SettingId::kDefaultSearchEngine,
                  SettingId::kSiteSearch, SettingId::kInactiveSearchShortcuts,
                  SettingId::kActiveFeatureShortcuts,
                  SettingId::kInactiveFeatureShortcuts,
                  SettingId::kSearchEnginesKeyboardShortcut));

  const std::vector<std::u16string> expected_breadcrumbs = {
      l10n_util::GetStringUTF16(IDS_SETTINGS_SEARCH)};

  const SettingsSearchItem& site_search = GetItem(SettingId::kSiteSearch);
  EXPECT_EQ("/search", site_search.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_SEARCH_ACTIVE_SHORTCUTS),
            site_search.GetTitle());
  EXPECT_THAT(site_search.breadcrumbs(),
              ElementsAreArray(expected_breadcrumbs));

  const SettingsSearchItem& inactive_site =
      GetItem(SettingId::kInactiveSearchShortcuts);
  EXPECT_EQ("/search", inactive_site.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_SEARCH_INACTIVE_SHORTCUTS),
            inactive_site.GetTitle());
  EXPECT_THAT(inactive_site.breadcrumbs(),
              ElementsAreArray(expected_breadcrumbs));

  const SettingsSearchItem& active_feature =
      GetItem(SettingId::kActiveFeatureShortcuts);
  EXPECT_EQ("/search", active_feature.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_SETTINGS_SEARCH_EXTENSION_ENGINES_ACTIVE_SHORTCUTS),
            active_feature.GetTitle());
  EXPECT_THAT(active_feature.breadcrumbs(),
              ElementsAreArray(expected_breadcrumbs));

  const SettingsSearchItem& inactive_feature =
      GetItem(SettingId::kInactiveFeatureShortcuts);
  EXPECT_EQ("/search", inactive_feature.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_SETTINGS_SEARCH_EXTENSION_ENGINES_INACTIVE_SHORTCUTS),
            inactive_feature.GetTitle());
  EXPECT_THAT(inactive_feature.breadcrumbs(),
              ElementsAreArray(expected_breadcrumbs));

  const SettingsSearchItem& shortcut =
      GetItem(SettingId::kSearchEnginesKeyboardShortcut);
  EXPECT_EQ("/search", shortcut.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_SEARCH_KEYBOARD_KEY_TITLE),
            shortcut.GetTitle());
  EXPECT_THAT(shortcut.breadcrumbs(), ElementsAreArray(expected_breadcrumbs));
}

TEST_F(SearchEngineSectionTest, GuestStillRegistersSearchItems) {
  InitFeatures();
#if BUILDFLAG(IS_CHROMEOS)
  user_manager()->LoginUser(user_manager()->AddGuestUser()->GetAccountId());
#else
  profile().SetGuestSession(true);
#endif
  RegisterItems();

  EXPECT_THAT(GetIds(),
              UnorderedElementsAre(
                  SettingId::kSearchEngine, SettingId::kDefaultSearchEngine,
                  SettingId::kManageSearchEngines,
                  SettingId::kSearchEnginesKeyboardShortcut,
                  SettingId::kSearchEnginesList, SettingId::kSiteSearch,
                  SettingId::kInactiveSearchShortcuts));
}

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
TEST_F(SearchEngineSectionTest, OmniboxEverywhereEligibility) {
  InitOmniboxEverywhereFeatures();
  RegisterItems();

  EXPECT_THAT(GetIds(), Contains(SettingId::kOmniboxEverywhere));
  const SettingsSearchItem& item = GetItem(SettingId::kOmniboxEverywhere);
  EXPECT_EQ("/search", item.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_OMNIBOX_EVERYWHERE_TOGGLE),
            item.GetTitle());
  EXPECT_THAT(item.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_SEARCH)));
  EXPECT_THAT(item.GetSynonyms(), IsEmpty());

  RegisterItems(profile().GetPrimaryOTRProfile(/*create_if_needed=*/true));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kOmniboxEverywhere)));
}
#endif

}  // namespace

}  // namespace settings_search
