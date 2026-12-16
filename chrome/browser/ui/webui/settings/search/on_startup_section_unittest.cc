// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/on_startup_section.h"

#include <utility>
#include <vector>

#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/prefs/session_startup_pref.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_item.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/browser/ui/webui/settings/search/settings_section_test_base.h"
#include "chrome/common/pref_names.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "components/prefs/pref_service.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/login/users/fake_chrome_user_manager.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/startup/startup_features.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/grit/branded_strings.h"
#endif

namespace settings_search {

namespace {

using mojom::SettingId;
using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::ElementsAreArray;
using ::testing::IsEmpty;
using ::testing::Not;
using ::testing::UnorderedElementsAreArray;

using OnStartupSectionTest = SettingsSectionTestBase<OnStartupSection>;

TEST_F(OnStartupSectionTest, RegistersOnStartupItems) {
#if BUILDFLAG(IS_WIN)
  base::test::ScopedFeatureList feature_list{features::kLaunchOnStartup};
#endif
  RegisterItems();

  std::vector<SettingId> expected = {
      SettingId::kOnStartup,
#if BUILDFLAG(IS_WIN)
      SettingId::kLaunchChromeOnWindowsStartup,
#endif
  };
  EXPECT_THAT(GetIds(), UnorderedElementsAreArray(expected));
}

TEST_F(OnStartupSectionTest, ItemMetadata) {
  RegisterItems();

  const SettingsSearchItem& on_startup = GetItem(SettingId::kOnStartup);
  EXPECT_EQ("/general", on_startup.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_ON_STARTUP),
            on_startup.GetTitle());
  EXPECT_THAT(on_startup.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_GENERAL)));
  EXPECT_THAT(on_startup.GetSynonyms(),
              ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_ON_STARTUP)));
}

TEST_F(OnStartupSectionTest, GuestRegistersNothing) {
#if BUILDFLAG(IS_CHROMEOS)
  user_manager()->LoginUser(user_manager()->AddGuestUser()->GetAccountId());
#else
  profile().SetGuestSession(true);
#endif
  RegisterItems();

  EXPECT_THAT(GetIds(), IsEmpty());
}

TEST_F(OnStartupSectionTest, StartupUrlActionsRegisteredOnCreation) {
  profile().GetPrefs()->SetInteger(prefs::kRestoreOnStartup,
                                   SessionStartupPref::kPrefValueURLs);
  RegisterItems();

  EXPECT_THAT(GetIds(), Contains(SettingId::kOnStartupAddNewPage));
  EXPECT_THAT(GetIds(), Contains(SettingId::kOnStartupUseCurrentPages));
}

TEST_F(OnStartupSectionTest, StartupUrlActionsFollowRestoreOnStartupPref) {
  profile().GetPrefs()->SetInteger(prefs::kRestoreOnStartup,
                                   SessionStartupPref::kPrefValueNewTab);
  RegisterItems();
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kOnStartupAddNewPage)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kOnStartupUseCurrentPages)));

  profile().GetPrefs()->SetInteger(prefs::kRestoreOnStartup,
                                   SessionStartupPref::kPrefValueURLs);
  EXPECT_THAT(GetIds(), Contains(SettingId::kOnStartupAddNewPage));
  EXPECT_THAT(GetIds(), Contains(SettingId::kOnStartupUseCurrentPages));

  const SettingsSearchItem& add_page = GetItem(SettingId::kOnStartupAddNewPage);
  EXPECT_EQ("/general", add_page.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_ON_STARTUP_ADD_NEW_PAGE),
            add_page.GetTitle());
  EXPECT_THAT(add_page.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_GENERAL)));
  EXPECT_THAT(add_page.GetSynonyms(), IsEmpty());

  const SettingsSearchItem& use_current =
      GetItem(SettingId::kOnStartupUseCurrentPages);
  EXPECT_EQ("/general", use_current.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_ON_STARTUP_USE_CURRENT),
            use_current.GetTitle());
  EXPECT_THAT(use_current.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_GENERAL)));
  EXPECT_THAT(use_current.GetSynonyms(), IsEmpty());

  profile().GetPrefs()->SetInteger(prefs::kRestoreOnStartup,
                                   SessionStartupPref::kPrefValueLast);
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kOnStartupAddNewPage)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kOnStartupUseCurrentPages)));

  profile().GetPrefs()->SetInteger(prefs::kRestoreOnStartup,
                                   SessionStartupPref::kPrefValueLastAndURLs);
  EXPECT_THAT(GetIds(), Contains(SettingId::kOnStartupAddNewPage));
  EXPECT_THAT(GetIds(), Contains(SettingId::kOnStartupUseCurrentPages));

  profile().GetPrefs()->SetInteger(prefs::kRestoreOnStartup,
                                   SessionStartupPref::kPrefValueNewTab);
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kOnStartupAddNewPage)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kOnStartupUseCurrentPages)));
}

TEST_F(OnStartupSectionTest,
       StartupUrlActionsHiddenWhenUrlsPrefNotUserModifiable) {
  profile().GetPrefs()->SetInteger(prefs::kRestoreOnStartup,
                                   SessionStartupPref::kPrefValueURLs);
  RegisterItems();
  ASSERT_THAT(GetIds(), Contains(SettingId::kOnStartupAddNewPage));
  ASSERT_THAT(GetIds(), Contains(SettingId::kOnStartupUseCurrentPages));

  base::ListValue managed_urls;
  managed_urls.Append("https://example.com");
  profile().GetTestingPrefService()->SetManagedPref(
      prefs::kURLsToRestoreOnStartup, base::Value(std::move(managed_urls)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kOnStartupAddNewPage)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kOnStartupUseCurrentPages)));

  profile().GetTestingPrefService()->RemoveManagedPref(
      prefs::kURLsToRestoreOnStartup);
  EXPECT_THAT(GetIds(), Contains(SettingId::kOnStartupAddNewPage));
  EXPECT_THAT(GetIds(), Contains(SettingId::kOnStartupUseCurrentPages));

  base::ListValue extension_urls;
  extension_urls.Append("https://extension.example");
  profile().GetTestingPrefService()->SetExtensionPref(
      prefs::kURLsToRestoreOnStartup, std::move(extension_urls));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kOnStartupAddNewPage)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kOnStartupUseCurrentPages)));

  profile().GetTestingPrefService()->RemoveExtensionPref(
      prefs::kURLsToRestoreOnStartup);
  EXPECT_THAT(GetIds(), Contains(SettingId::kOnStartupAddNewPage));
  EXPECT_THAT(GetIds(), Contains(SettingId::kOnStartupUseCurrentPages));
}

#if BUILDFLAG(IS_WIN)
TEST_F(OnStartupSectionTest, LaunchOnStartupItemMetadata) {
  base::test::ScopedFeatureList feature_list{features::kLaunchOnStartup};
  RegisterItems();

  const SettingsSearchItem& item =
      GetItem(SettingId::kLaunchChromeOnWindowsStartup);
  EXPECT_EQ("/general", item.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_SETTINGS_FOREGROUND_LAUNCH_ON_STARTUP_LABEL),
            item.GetTitle());
  EXPECT_THAT(item.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_GENERAL)));
  EXPECT_THAT(item.GetSynonyms(), IsEmpty());
}

TEST_F(OnStartupSectionTest, LaunchOnStartupHiddenWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kLaunchOnStartup);
  RegisterItems();

  EXPECT_THAT(GetIds(),
              Not(Contains(SettingId::kLaunchChromeOnWindowsStartup)));
}

TEST_F(OnStartupSectionTest, LaunchOnStartupHiddenWithUserDataDirSwitch) {
  base::test::ScopedFeatureList feature_list{features::kLaunchOnStartup};
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitchASCII(
      switches::kUserDataDir, "custom_dir");
  RegisterItems();

  EXPECT_THAT(GetIds(),
              Not(Contains(SettingId::kLaunchChromeOnWindowsStartup)));
}
#endif

}  // namespace

}  // namespace settings_search
