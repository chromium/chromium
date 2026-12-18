// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/reset_section.h"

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

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/login/users/fake_chrome_user_manager.h"
#endif

namespace settings_search {

namespace {

using mojom::SettingId;
using ::testing::ElementsAre;
using ::testing::ElementsAreArray;
using ::testing::IsEmpty;

using ResetSectionTest = SettingsSectionTestBase<ResetSection>;

TEST_F(ResetSectionTest, RegistersResetItem) {
  RegisterItems();

  EXPECT_THAT(GetIds(), ElementsAre(SettingId::kResetSettings));
}

TEST_F(ResetSectionTest, ItemMetadata) {
  RegisterItems();

  const SettingsSearchItem& reset = GetItem(SettingId::kResetSettings);
  EXPECT_EQ("/resetProfileSettings", reset.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_RESET_ALL_SETTINGS),
            reset.GetTitle());
  EXPECT_THAT(reset.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_GENERAL)));
  EXPECT_THAT(reset.GetSynonyms(),
              ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_RESET_SETTINGS)));
}

TEST_F(ResetSectionTest, GuestRegistersNothing) {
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
