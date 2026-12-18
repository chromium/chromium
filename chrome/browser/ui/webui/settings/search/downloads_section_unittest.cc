// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/downloads_section.h"

#include <vector>

#include "build/build_config.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_item.h"
#include "chrome/browser/ui/webui/settings/search/settings_section_test_base.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/login/users/fake_chrome_user_manager.h"
#endif

namespace settings_search {

namespace {

using mojom::SettingId;
using ::testing::ElementsAre;
using ::testing::IsEmpty;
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
  EXPECT_THAT(general.GetSynonyms(), IsEmpty());

  const SettingsSearchItem& location = GetItem(SettingId::kDownloadLocation);
  EXPECT_EQ("/general", location.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_DOWNLOAD_LOCATION),
            location.GetTitle());
  EXPECT_THAT(location.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_GENERAL)));
  EXPECT_THAT(location.GetSynonyms(), IsEmpty());

  const SettingsSearchItem& prompt = GetItem(SettingId::kPromptForDownload);
  EXPECT_EQ("/general", prompt.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_PROMPT_FOR_DOWNLOAD),
            prompt.GetTitle());
  EXPECT_THAT(prompt.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_GENERAL)));

#if !BUILDFLAG(IS_CHROMEOS)
  const SettingsSearchItem& show_when_finished =
      GetItem(SettingId::kShowDownloadsWhenFinished);
  EXPECT_EQ("/general", show_when_finished.route_path());
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_SETTINGS_DOWNLOADS_SHOW_WHEN_FINISHED),
      show_when_finished.GetTitle());
  EXPECT_THAT(show_when_finished.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_GENERAL)));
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

}  // namespace

}  // namespace settings_search
