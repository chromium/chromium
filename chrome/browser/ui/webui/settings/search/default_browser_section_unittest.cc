// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/default_browser_section.h"

#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_item.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/browser/ui/webui/settings/search/settings_section_test_base.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"

namespace settings_search {

namespace {

using mojom::SettingId;
using ::testing::ElementsAre;
using ::testing::ElementsAreArray;
using ::testing::IsEmpty;
using ::testing::UnorderedElementsAre;

using DefaultBrowserSectionTest =
    SettingsSectionTestBase<DefaultBrowserSection>;

TEST_F(DefaultBrowserSectionTest, RegistersDefaultBrowserItem) {
  RegisterItems();

  EXPECT_THAT(GetIds(), UnorderedElementsAre(SettingId::kDefaultBrowser));

  const SettingsSearchItem& item = GetItem(SettingId::kDefaultBrowser);
  EXPECT_EQ("/", item.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_DEFAULT_BROWSER),
            item.GetTitle());
  EXPECT_THAT(item.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_HOME)));
  EXPECT_THAT(item.GetSynonyms(),
              ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_DEFAULT_BROWSER)));
}

TEST_F(DefaultBrowserSectionTest, GuestRegistersNothing) {
  profile().SetGuestSession(true);
  RegisterItems();

  EXPECT_THAT(GetIds(), IsEmpty());
}

}  // namespace

}  // namespace settings_search
