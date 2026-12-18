// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/settings_section.h"

#include <vector>

#include "base/memory/raw_ptr.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_item.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_registry.h"
#include "chrome/grit/generated_resources.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"

namespace settings_search {

namespace {

using ::testing::ElementsAre;
using ::testing::ElementsAreArray;
using ::testing::IsEmpty;

TEST(SettingsSectionTest, SplitSynonymsAsciiCommasAndWhitespace) {
  EXPECT_THAT(SplitSynonyms(u"house, icon,  toolbar , homepage "),
              ElementsAre(u"house", u"icon", u"toolbar", u"homepage"));
}

TEST(SettingsSectionTest, SplitSynonymsLocalizedCommasAndWhitespace) {
  // Covers Arabic ('،' U+060C), ideographic ('、' U+3001), and fullwidth
  // ('，' U+FF0C) commas, as well as ideographic whitespace (U+3000).
  EXPECT_THAT(SplitSynonyms(u"مظهر، أيقونة、\u3000テーマ\u3000，深色模式"),
              ElementsAre(u"مظهر", u"أيقونة", u"テーマ", u"深色模式"));
}

TEST(SettingsSectionTest, SplitSynonymsSkipsEmptySegments) {
  EXPECT_THAT(SplitSynonyms(u""), IsEmpty());
  EXPECT_THAT(SplitSynonyms(u" , ، 、 ， \u3000 "), IsEmpty());
  EXPECT_THAT(SplitSynonyms(u",a,,b،c、、d，，"),
              ElementsAre(u"a", u"b", u"c", u"d"));
}

TEST(SettingsSectionTest, GetSynonymsFromResource) {
  EXPECT_THAT(GetSynonyms(IDS_SETTINGS_TAG_SHOW_HOME_BUTTON),
              ElementsAre(u"house", u"icon", u"toolbar", u"homepage", u"start",
                          u"url", u"shortcut"));
}

TEST(SettingsSectionTest, PageResolvesBreadcrumbsInOrder) {
  constexpr int kBreadcrumbIds[] = {IDS_SETTINGS_PRIVACY, IDS_SETTINGS_SECURITY,
                                    IDS_SETTINGS_SECURITY_KEYS_TITLE};
  SettingsSearchRegistry registry;
  SettingsSection::Page page(&registry, "securityKeys", kBreadcrumbIds);
  page.Add(mojom::SettingId::kSecurityKeysPin,
           IDS_SETTINGS_SECURITY_KEYS_SET_PIN);

  std::vector<raw_ptr<SettingsSearchItem>> items = registry.GetItems();
  ASSERT_EQ(1u, items.size());
  EXPECT_EQ("/securityKeys", items[0]->route_path());
  EXPECT_THAT(
      items[0]->breadcrumbs(),
      ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_PRIVACY),
                  l10n_util::GetStringUTF16(IDS_SETTINGS_SECURITY),
                  l10n_util::GetStringUTF16(IDS_SETTINGS_SECURITY_KEYS_TITLE)));
}

TEST(SettingsSectionTest, PageWithoutBreadcrumbs) {
  SettingsSearchRegistry registry;
  SettingsSection::Page page(&registry, "appearance", /*breadcrumb_ids=*/{});
  page.Add(mojom::SettingId::kAppearance, IDS_SETTINGS_APPEARANCE,
           IDS_SETTINGS_TAG_APPEARANCE);

  std::vector<raw_ptr<SettingsSearchItem>> items = registry.GetItems();
  ASSERT_EQ(1u, items.size());
  EXPECT_EQ(mojom::SettingId::kAppearance, items[0]->id());
  EXPECT_EQ("/appearance", items[0]->route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_APPEARANCE),
            items[0]->GetTitle());
  EXPECT_THAT(items[0]->breadcrumbs(), IsEmpty());
  EXPECT_THAT(items[0]->GetSynonyms(),
              ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_APPEARANCE)));
}

TEST(SettingsSectionTest, PageAddUsesPageRouteAndBreadcrumbs) {
  constexpr int kBreadcrumbIds[] = {IDS_SETTINGS_APPEARANCE};
  SettingsSearchRegistry registry;
  SettingsSection::Page page(&registry, "appearance", kBreadcrumbIds);
  page.Add(mojom::SettingId::kShowHomeButton, IDS_SETTINGS_SHOW_HOME_BUTTON,
           IDS_SETTINGS_TAG_SHOW_HOME_BUTTON);
  page.Add(mojom::SettingId::kFontSize, IDS_SETTINGS_FONT_SIZE_LABEL);

  // The registry returns items ordered by id.
  std::vector<raw_ptr<SettingsSearchItem>> items = registry.GetItems();
  ASSERT_EQ(2u, items.size());
  EXPECT_EQ(mojom::SettingId::kShowHomeButton, items[0]->id());
  EXPECT_EQ("/appearance", items[0]->route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_SHOW_HOME_BUTTON),
            items[0]->GetTitle());
  EXPECT_THAT(items[0]->breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_APPEARANCE)));
  EXPECT_THAT(items[0]->GetSynonyms(),
              ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_SHOW_HOME_BUTTON)));

  EXPECT_EQ(mojom::SettingId::kFontSize, items[1]->id());
  EXPECT_EQ("/appearance", items[1]->route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_FONT_SIZE_LABEL),
            items[1]->GetTitle());
  EXPECT_EQ(items[0]->breadcrumbs(), items[1]->breadcrumbs());
  EXPECT_THAT(items[1]->GetSynonyms(), IsEmpty());
}

TEST(SettingsSectionTest, PageAddWithFormattedTitle) {
  constexpr int kBreadcrumbIds[] = {IDS_SETTINGS_APPEARANCE};
  SettingsSearchRegistry registry;
  SettingsSection::Page page(&registry, "appearance", kBreadcrumbIds);
  page.Add(mojom::SettingId::kShowHomeButton, u"Custom home title",
           IDS_SETTINGS_TAG_SHOW_HOME_BUTTON);
  page.Add(mojom::SettingId::kFontSize, u"Custom font title");

  std::vector<raw_ptr<SettingsSearchItem>> items = registry.GetItems();
  ASSERT_EQ(2u, items.size());
  EXPECT_EQ(mojom::SettingId::kShowHomeButton, items[0]->id());
  EXPECT_EQ("/appearance", items[0]->route_path());
  EXPECT_EQ(u"Custom home title", items[0]->GetTitle());
  EXPECT_THAT(items[0]->breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_APPEARANCE)));
  EXPECT_THAT(items[0]->GetSynonyms(),
              ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_SHOW_HOME_BUTTON)));

  EXPECT_EQ(mojom::SettingId::kFontSize, items[1]->id());
  EXPECT_EQ("/appearance", items[1]->route_path());
  EXPECT_EQ(u"Custom font title", items[1]->GetTitle());
  EXPECT_EQ(items[0]->breadcrumbs(), items[1]->breadcrumbs());
  EXPECT_THAT(items[1]->GetSynonyms(), IsEmpty());
}

TEST(SettingsSectionTest, PageAddLinkRoutesToSubpage) {
  SettingsSearchRegistry registry;
  SettingsSection::Page page(&registry, "appearance",
                             {IDS_SETTINGS_APPEARANCE});
  page.AddLink(mojom::SettingId::kCustomizeFonts, "fonts",
               IDS_SETTINGS_CUSTOMIZE_FONTS);
  page.AddLink(mojom::SettingId::kSafetyCheck, "safetyCheck",
               IDS_SETTINGS_SAFETY_HUB, IDS_SETTINGS_TAG_SAFETY_HUB);

  // The registry returns items ordered by id.
  std::vector<raw_ptr<SettingsSearchItem>> items = registry.GetItems();
  ASSERT_EQ(2u, items.size());
  EXPECT_EQ(mojom::SettingId::kCustomizeFonts, items[0]->id());
  EXPECT_EQ("/fonts", items[0]->route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_CUSTOMIZE_FONTS),
            items[0]->GetTitle());
  EXPECT_THAT(items[0]->breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_APPEARANCE)));
  EXPECT_THAT(items[0]->GetSynonyms(), IsEmpty());

  EXPECT_EQ(mojom::SettingId::kSafetyCheck, items[1]->id());
  EXPECT_EQ("/safetyCheck", items[1]->route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_SAFETY_HUB),
            items[1]->GetTitle());
  EXPECT_EQ(items[0]->breadcrumbs(), items[1]->breadcrumbs());
  EXPECT_THAT(items[1]->GetSynonyms(),
              ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_SAFETY_HUB)));
}

}  // namespace

}  // namespace settings_search
