// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/downloads_section.h"

#include <vector>

#include "base/scoped_observation.h"
#include "build/build_config.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_item.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_registry.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/browser/ui/webui/settings/search/settings_section_test_base.h"
#include "chrome/common/pref_names.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "components/prefs/pref_service.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/login/users/fake_chrome_user_manager.h"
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

using DownloadsSectionTest = SettingsSectionTestBase<DownloadsSection>;

TEST_F(DownloadsSectionTest, RegistersDownloadsItems) {
  RegisterItems();

  std::vector<SettingId> expected = {
      SettingId::kGeneral,
      SettingId::kDownloadLocation,
      SettingId::kPromptForDownload,
  };
#if !BUILDFLAG(IS_CHROMEOS)
  expected.push_back(SettingId::kShowDownloadsWhenFinished);
#endif
  EXPECT_THAT(GetIds(), UnorderedElementsAreArray(expected));
}

TEST_F(DownloadsSectionTest, ItemMetadata) {
  RegisterItems();

  const SettingsSearchItem& general = GetItem(SettingId::kGeneral);
  EXPECT_EQ("/general", general.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_GENERAL),
            general.GetTitle());
  EXPECT_THAT(general.breadcrumbs(), IsEmpty());
  EXPECT_THAT(general.GetSynonyms(),
              ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_GENERAL)));

  const SettingsSearchItem& location = GetItem(SettingId::kDownloadLocation);
  EXPECT_EQ("/general", location.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_DOWNLOAD_LOCATION),
            location.GetTitle());
  EXPECT_THAT(location.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_GENERAL)));
  EXPECT_THAT(
      location.GetSynonyms(),
      ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_DOWNLOAD_LOCATION)));

  const SettingsSearchItem& prompt = GetItem(SettingId::kPromptForDownload);
  EXPECT_EQ("/general", prompt.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_PROMPT_FOR_DOWNLOAD),
            prompt.GetTitle());
  EXPECT_THAT(prompt.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_GENERAL)));
  EXPECT_THAT(
      prompt.GetSynonyms(),
      ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_PROMPT_FOR_DOWNLOAD)));

#if !BUILDFLAG(IS_CHROMEOS)
  const SettingsSearchItem& show_when_finished =
      GetItem(SettingId::kShowDownloadsWhenFinished);
  EXPECT_EQ("/general", show_when_finished.route_path());
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_SETTINGS_DOWNLOADS_SHOW_WHEN_FINISHED),
      show_when_finished.GetTitle());
  EXPECT_THAT(show_when_finished.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_GENERAL)));
  EXPECT_THAT(show_when_finished.GetSynonyms(),
              ElementsAreArray(
                  GetSynonyms(IDS_SETTINGS_TAG_SHOW_DOWNLOADS_WHEN_FINISHED)));
#endif
}

TEST_F(DownloadsSectionTest, GuestRegistersNothing) {
#if BUILDFLAG(IS_CHROMEOS)
  user_manager()->LoginUser(user_manager()->AddGuestUser()->GetAccountId());
#else
  profile().SetGuestSession(true);
#endif
  RegisterItems();

  EXPECT_THAT(GetIds(), IsEmpty());
}

TEST_F(DownloadsSectionTest, AutoOpenFileTypesRegisteredOnCreation) {
  profile().GetPrefs()->SetString(prefs::kDownloadExtensionsToOpen, "txt");

  RegisterItems();

  EXPECT_THAT(GetIds(), Contains(SettingId::kAutoOpenFileTypes));
  const SettingsSearchItem& auto_open = GetItem(SettingId::kAutoOpenFileTypes);
  EXPECT_EQ("/general", auto_open.route_path());
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_SETTINGS_OPEN_FILE_TYPES_AUTOMATICALLY),
      auto_open.GetTitle());
  EXPECT_THAT(auto_open.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_GENERAL)));
  EXPECT_THAT(auto_open.GetSynonyms(), IsEmpty());
}

TEST_F(DownloadsSectionTest, AutoOpenFileTypesFollowsUserExtensions) {
  RegisterItems();
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kAutoOpenFileTypes)));

  class CountingObserver : public SettingsSearchRegistry::Observer {
   public:
    void OnRegistryUpdated() override { ++count_; }
    int count() const { return count_; }

   private:
    int count_ = 0;
  };
  CountingObserver observer;
  base::ScopedObservation<SettingsSearchRegistry,
                          SettingsSearchRegistry::Observer>
      observation(&observer);
  observation.Observe(&registry());

  PrefService* prefs = profile().GetPrefs();
  prefs->SetString(prefs::kDownloadExtensionsToOpen, "txt");
  EXPECT_THAT(GetIds(), Contains(SettingId::kAutoOpenFileTypes));
  EXPECT_EQ(1, observer.count());

  // Updating to another non-empty list keeps the item registered without
  // notifying registry observers again.
  prefs->SetString(prefs::kDownloadExtensionsToOpen, "txt:csv");
  EXPECT_THAT(GetIds(), Contains(SettingId::kAutoOpenFileTypes));
  EXPECT_EQ(1, observer.count());

  prefs->SetString(prefs::kDownloadExtensionsToOpen, "");
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kAutoOpenFileTypes)));
  EXPECT_EQ(2, observer.count());
}

TEST_F(DownloadsSectionTest, AutoOpenFileTypesIgnoresMalformedExtensions) {
  RegisterItems();
  PrefService* prefs = profile().GetPrefs();

  prefs->SetString(prefs::kDownloadExtensionsToOpen, ":");
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kAutoOpenFileTypes)));

  prefs->SetString(prefs::kDownloadExtensionsToOpen, " : .txt : .pdf ");
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kAutoOpenFileTypes)));

  prefs->SetString(prefs::kDownloadExtensionsToOpen, ".txt:csv");
  EXPECT_THAT(GetIds(), Contains(SettingId::kAutoOpenFileTypes));
}

TEST_F(DownloadsSectionTest, AutoOpenFileTypesFollowsPdfInSystemReader) {
  RegisterItems();
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kAutoOpenFileTypes)));

  PrefService* prefs = profile().GetPrefs();
  prefs->SetBoolean(prefs::kOpenPdfDownloadInSystemReader, true);
#if BUILDFLAG(IS_CHROMEOS)
  // ChromeOS has no PDF auto-open toggle in DownloadPrefs.
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kAutoOpenFileTypes)));
#else
  EXPECT_THAT(GetIds(), Contains(SettingId::kAutoOpenFileTypes));

  prefs->SetBoolean(prefs::kOpenPdfDownloadInSystemReader, false);
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kAutoOpenFileTypes)));

  // Clearing one source while the other is still set keeps the item registered.
  prefs->SetString(prefs::kDownloadExtensionsToOpen, "txt");
  prefs->SetBoolean(prefs::kOpenPdfDownloadInSystemReader, true);
  prefs->SetString(prefs::kDownloadExtensionsToOpen, "");
  EXPECT_THAT(GetIds(), Contains(SettingId::kAutoOpenFileTypes));

  prefs->SetBoolean(prefs::kOpenPdfDownloadInSystemReader, false);
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kAutoOpenFileTypes)));
#endif
}

}  // namespace

}  // namespace settings_search
