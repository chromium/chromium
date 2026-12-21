// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/system_section.h"

#include <vector>

#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_item.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/browser/ui/webui/settings/search/settings_section_test_base.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"

#if !BUILDFLAG(IS_MAC)
#include "chrome/grit/branded_strings.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/install_static/test/scoped_install_details.h"
#include "chrome/test/base/testing_browser_process.h"
#include "components/prefs/pref_service.h"
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
#include "chrome/browser/browser_features.h"
#endif
#endif

namespace settings_search {

namespace {

using mojom::SettingId;
using ::testing::ElementsAre;
using ::testing::ElementsAreArray;
using ::testing::IsEmpty;
using ::testing::UnorderedElementsAreArray;
#if BUILDFLAG(IS_WIN)
using ::testing::Contains;
using ::testing::Not;
#endif

using SystemSectionTest = SettingsSectionTestBase<SystemSection>;

TEST_F(SystemSectionTest, RegistersSystemItems) {
#if BUILDFLAG(IS_WIN)
  install_static::ScopedInstallDetails install_details(/*system_level=*/true);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {
          features::kProcessIsolationSettings,
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
          features::kRegisterOsUpdateHandlerWin,
#endif
      },
      {});
#endif
  RegisterItems();

  std::vector<SettingId> expected = {
      SettingId::kHardwareAcceleration,
      SettingId::kProxySettings,
  };
#if !BUILDFLAG(IS_MAC)
  expected.push_back(SettingId::kBackgroundApps);
#endif
#if BUILDFLAG(IS_WIN)
  expected.push_back(SettingId::kProcessIsolation);
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  expected.push_back(SettingId::kFeatureNotifications);
#endif
#endif
#if BUILDFLAG(IS_MAC)
  expected.push_back(SettingId::kWarnBeforeQuitting);
#endif
  EXPECT_THAT(GetIds(), UnorderedElementsAreArray(expected));
}

TEST_F(SystemSectionTest, ItemMetadata) {
  RegisterItems();

#if !BUILDFLAG(IS_MAC)
  const SettingsSearchItem& background_apps =
      GetItem(SettingId::kBackgroundApps);
  EXPECT_EQ("/general", background_apps.route_path());
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_SETTINGS_SYSTEM_BACKGROUND_APPS_LABEL),
      background_apps.GetTitle());
  EXPECT_THAT(background_apps.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_GENERAL)));
  EXPECT_THAT(background_apps.GetSynonyms(),
              ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_BACKGROUND_APPS)));
#endif

  const SettingsSearchItem& hardware_acceleration =
      GetItem(SettingId::kHardwareAcceleration);
  EXPECT_EQ("/general", hardware_acceleration.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_SETTINGS_SYSTEM_HARDWARE_ACCELERATION_LABEL),
            hardware_acceleration.GetTitle());
  EXPECT_THAT(hardware_acceleration.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_GENERAL)));
  EXPECT_THAT(
      hardware_acceleration.GetSynonyms(),
      ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_HARDWARE_ACCELERATION)));

#if BUILDFLAG(IS_MAC)
  const SettingsSearchItem& warn_before_quitting =
      GetItem(SettingId::kWarnBeforeQuitting);
  EXPECT_EQ("/appearance", warn_before_quitting.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_WARN_BEFORE_QUITTING_PREF),
            warn_before_quitting.GetTitle());
  EXPECT_THAT(warn_before_quitting.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_APPEARANCE)));
  EXPECT_THAT(
      warn_before_quitting.GetSynonyms(),
      ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_WARN_BEFORE_QUITTING)));
#endif

  const SettingsSearchItem& proxy = GetItem(SettingId::kProxySettings);
  EXPECT_EQ("/general", proxy.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_SYSTEM_PROXY_SETTINGS_LABEL),
            proxy.GetTitle());
  EXPECT_THAT(proxy.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_GENERAL)));
  EXPECT_THAT(proxy.GetSynonyms(),
              ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_PROXY_SETTINGS)));
}

TEST_F(SystemSectionTest, GuestRegistersNothing) {
  profile().SetGuestSession(true);
  RegisterItems();

  EXPECT_THAT(GetIds(), IsEmpty());
}

#if BUILDFLAG(IS_WIN)
TEST_F(SystemSectionTest, ProcessIsolationHiddenForUserInstall) {
  install_static::ScopedInstallDetails install_details(/*system_level=*/false);
  base::test::ScopedFeatureList feature_list(
      features::kProcessIsolationSettings);
  RegisterItems();

  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kProcessIsolation)));
}

TEST_F(SystemSectionTest, ProcessIsolationVisibility) {
  install_static::ScopedInstallDetails install_details(/*system_level=*/true);
  PrefService* local_state = TestingBrowserProcess::GetGlobal()->local_state();
  local_state->SetBoolean(prefs::kProcessIsolationEnabled, false);

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kProcessIsolationSettings);
  RegisterItems();
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kProcessIsolation)));

  local_state->SetBoolean(prefs::kProcessIsolationEnabled, true);
  RegisterItems();
  EXPECT_THAT(GetIds(), Contains(SettingId::kProcessIsolation));
  const SettingsSearchItem& item = GetItem(SettingId::kProcessIsolation);
  EXPECT_EQ("/general", item.route_path());
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_SETTINGS_SYSTEM_ISOLATION_STATE_LABEL),
      item.GetTitle());
  EXPECT_THAT(item.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_GENERAL)));
  EXPECT_THAT(
      item.GetSynonyms(),
      ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_PROCESS_ISOLATION)));
}

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
TEST_F(SystemSectionTest, FeatureNotificationsVisibility) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(features::kRegisterOsUpdateHandlerWin);
    RegisterItems();
    EXPECT_THAT(GetIds(), Not(Contains(SettingId::kFeatureNotifications)));
  }
  {
    base::test::ScopedFeatureList feature_list(
        features::kRegisterOsUpdateHandlerWin);
    RegisterItems();
    EXPECT_THAT(GetIds(), Contains(SettingId::kFeatureNotifications));
    const SettingsSearchItem& item = GetItem(SettingId::kFeatureNotifications);
    EXPECT_EQ("/general", item.route_path());
    EXPECT_EQ(l10n_util::GetStringUTF16(
                  IDS_SETTINGS_SYSTEM_FEATURE_NOTIFICATIONS_LABEL),
              item.GetTitle());
    EXPECT_THAT(item.breadcrumbs(),
                ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_GENERAL)));
    EXPECT_THAT(item.GetSynonyms(), IsEmpty());
  }
}
#endif
#endif

}  // namespace

}  // namespace settings_search
