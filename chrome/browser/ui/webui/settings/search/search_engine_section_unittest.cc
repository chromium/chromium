// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/search_engine_section.h"

#include <memory>
#include <string>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_item.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/browser/ui/webui/settings/search/settings_section_test_base.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "components/search_engines/search_engines_switches.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/login/users/fake_chrome_user_manager.h"
#endif

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_prefs.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/test/base/testing_browser_process.h"
#include "components/prefs/testing_pref_service.h"
#endif

namespace settings_search {

namespace {

using mojom::SettingId;
using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::ElementsAreArray;
using ::testing::IsEmpty;
using ::testing::Not;
using ::testing::UnorderedElementsAre;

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

  TemplateURLService* CreateTemplateUrlService() {
    return CreateTemplateUrlService(&profile());
  }

  TemplateURLService* CreateTemplateUrlService(Profile* profile) {
    TemplateURLServiceFactory::GetInstance()->SetTestingFactoryAndUse(
        profile,
        base::BindRepeating(&TemplateURLServiceFactory::BuildInstanceFor));
    TemplateURLService* service =
        TemplateURLServiceFactory::GetForProfile(profile);
    CHECK(service);
    service->Load();
    return service;
  }

  TemplateURL* AddOmniboxExtension(TemplateURLService* service,
                                   const std::string& extension_id,
                                   const std::string& keyword) {
    service->RegisterExtensionControlledTURL(
        extension_id, "Ext", keyword,
        "chrome-extension://" + extension_id + "/?q={searchTerms}",
        base::Time::Now(), /*unscoped_mode_allowed=*/false,
        /*is_agent_extension=*/false);
    return service->FindTemplateURLForExtension(
        extension_id, TemplateURL::OMNIBOX_API_EXTENSION);
  }

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
  TestingPrefServiceSimple* local_state() {
    return TestingBrowserProcess::GetGlobal()->GetTestingLocalState();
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
  EXPECT_THAT(
      manage.GetSynonyms(),
      ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_MANAGE_SEARCH_ENGINES)));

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

TEST_F(SearchEngineSectionTest,
       OmniboxEverywhereExpandedItemsRegisteredOnCreation) {
  InitOmniboxEverywhereFeatures();
  local_state()->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereEnabled, true);
  RegisterItems();

  EXPECT_THAT(GetIds(), Contains(SettingId::kOmniboxEverywhere));
  EXPECT_THAT(GetIds(), Contains(SettingId::kOmniboxEverywhereShortcut));
  EXPECT_THAT(GetIds(), Contains(SettingId::kOmniboxEverywhereShowShortcuts));
}

TEST_F(SearchEngineSectionTest,
       OmniboxEverywhereExpandedItemsFollowLocalState) {
  InitOmniboxEverywhereFeatures();
  local_state()->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereEnabled, false);
  RegisterItems();

  EXPECT_THAT(GetIds(), Contains(SettingId::kOmniboxEverywhere));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kOmniboxEverywhereShortcut)));
  EXPECT_THAT(GetIds(),
              Not(Contains(SettingId::kOmniboxEverywhereShowShortcuts)));

  local_state()->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereEnabled, true);
  EXPECT_THAT(GetIds(), Contains(SettingId::kOmniboxEverywhereShortcut));
  EXPECT_THAT(GetIds(), Contains(SettingId::kOmniboxEverywhereShowShortcuts));

  const SettingsSearchItem& shortcut =
      GetItem(SettingId::kOmniboxEverywhereShortcut);
  EXPECT_EQ("/search", shortcut.route_path());
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_SETTINGS_OMNIBOX_EVERYWHERE_SHORTCUT_TITLE),
      shortcut.GetTitle());
  EXPECT_THAT(shortcut.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_SEARCH)));
  EXPECT_THAT(shortcut.GetSynonyms(), IsEmpty());

  const SettingsSearchItem& show_shortcuts =
      GetItem(SettingId::kOmniboxEverywhereShowShortcuts);
  EXPECT_EQ("/search", show_shortcuts.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_SETTINGS_OMNIBOX_EVERYWHERE_SHOW_SHORTCUTS_TITLE),
            show_shortcuts.GetTitle());
  EXPECT_THAT(show_shortcuts.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_SEARCH)));
  EXPECT_THAT(show_shortcuts.GetSynonyms(), IsEmpty());

  local_state()->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereEnabled, false);
  EXPECT_THAT(GetIds(), Contains(SettingId::kOmniboxEverywhere));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kOmniboxEverywhereShortcut)));
  EXPECT_THAT(GetIds(),
              Not(Contains(SettingId::kOmniboxEverywhereShowShortcuts)));
}
#endif

TEST_F(SearchEngineSectionTest, SearchEngineExtensionsRegisteredOnCreation) {
  InitFeatures();
  TemplateURLService* service = CreateTemplateUrlService();
  ASSERT_NE(nullptr, service);
  ASSERT_NE(nullptr, AddOmniboxExtension(service, "ext-1", "ext"));

  RegisterItems();
  EXPECT_THAT(GetIds(), Contains(SettingId::kSearchEngineExtensions));
}

TEST_F(SearchEngineSectionTest,
       SearchEngineExtensionsFollowsTemplateUrlService) {
  InitFeatures();
  TemplateURLService* service = CreateTemplateUrlService();
  ASSERT_NE(nullptr, service);

  RegisterItems();
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kSearchEngineExtensions)));

  // A normal site search engine does not show the Extensions section.
  TemplateURLData normal_data;
  normal_data.SetShortName(u"Site");
  normal_data.SetKeyword(u"site");
  normal_data.SetURL("https://site.example/?q={searchTerms}");
  service->Add(std::make_unique<TemplateURL>(normal_data));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kSearchEngineExtensions)));

  ASSERT_NE(nullptr, AddOmniboxExtension(service, "ext-1", "ext"));
  EXPECT_THAT(GetIds(), Contains(SettingId::kSearchEngineExtensions));

  const SettingsSearchItem& item = GetItem(SettingId::kSearchEngineExtensions);
  EXPECT_EQ("/searchEngines", item.route_path());
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_SETTINGS_SEARCH_ENGINES_EXTENSION_ENGINES),
      item.GetTitle());
  EXPECT_THAT(
      item.breadcrumbs(),
      ElementsAre(
          l10n_util::GetStringUTF16(IDS_SETTINGS_SEARCH),
          l10n_util::GetStringUTF16(
              IDS_SETTINGS_SEARCH_MANAGE_SEARCH_ENGINES_AND_SITE_SEARCH)));
  EXPECT_THAT(item.GetSynonyms(), IsEmpty());

  service->RemoveExtensionControlledTURL("ext-1",
                                         TemplateURL::OMNIBOX_API_EXTENSION);
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kSearchEngineExtensions)));
}

TEST_F(SearchEngineSectionTest, HiddenSearchEngineExtensionIgnored) {
  InitFeatures();
  TemplateURLService* service = CreateTemplateUrlService();
  ASSERT_NE(nullptr, service);

  // A featured policy site search engine (leading '@') shadows an extension
  // using the same keyword, hiding the extension from the /searchEngines lists.
  TemplateURLData policy_data;
  policy_data.SetShortName(u"Policy");
  policy_data.SetKeyword(u"@shared");
  policy_data.SetURL("https://policy.example/?q={searchTerms}");
  policy_data.policy_origin = TemplateURLData::PolicyOrigin::kSiteSearch;
  policy_data.enforced_by_policy = true;
  service->Add(std::make_unique<TemplateURL>(policy_data));

  TemplateURL* ext = AddOmniboxExtension(service, "ext-hidden", "@shared");
  ASSERT_NE(nullptr, ext);
  ASSERT_TRUE(service->HiddenFromLists(ext));

  RegisterItems();
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kSearchEngineExtensions)));
}

TEST_F(SearchEngineSectionTest,
       SearchEngineExtensionsNotRegisteredUnderSearchSettingsUpdate) {
  InitFeatures(/*search_settings_update=*/true);
  TemplateURLService* service = CreateTemplateUrlService();
  ASSERT_NE(nullptr, service);
  ASSERT_NE(nullptr, AddOmniboxExtension(service, "ext-1", "ext"));

  RegisterItems();
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kSearchEngineExtensions)));
}

// Shutting down and destroying TemplateURLService while SearchEngineSection is
// still alive resets its observation cleanly instead of dangling.
TEST_F(SearchEngineSectionTest, TemplateUrlServiceShutdownBeforeSection) {
  InitFeatures();
  std::unique_ptr<TestingProfile> short_lived_profile =
      TestingProfile::Builder().Build();
  TemplateURLService* service =
      CreateTemplateUrlService(short_lived_profile.get());
  ASSERT_NE(nullptr, service);

  RegisterItems(short_lived_profile.get());
  service->Shutdown();

  // Subsequent TemplateURLService changes are ignored once detached.
  ASSERT_NE(nullptr, AddOmniboxExtension(service, "ext-1", "ext"));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kSearchEngineExtensions)));

  // Destroy the profile and its TemplateURLService while `section_` is still
  // alive.
  short_lived_profile.reset();
}

}  // namespace

}  // namespace settings_search
