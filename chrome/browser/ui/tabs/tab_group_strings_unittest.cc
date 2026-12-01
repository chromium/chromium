// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/tab_group_strings.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "chrome/browser/ui/tab_ui_helper.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/browser/ui/tabs/tab_group_data.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "components/tab_groups/tab_group_color.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/tab_group.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/gfx/text_elider.h"

namespace tab_groups {
namespace {

class TabGroupStringsTest : public ::testing::Test {
 public:
  TabGroupStringsTest()
      : profile_(std::make_unique<TestingProfile>()),
        tab_strip_model_(
            std::make_unique<TabStripModel>(&delegate_, profile_.get())) {}
  TabGroupStringsTest(const TabGroupStringsTest&) = delete;
  TabGroupStringsTest& operator=(const TabGroupStringsTest&) = delete;
  ~TabGroupStringsTest() override = default;

  TabStripModel* tab_strip_model() { return tab_strip_model_.get(); }

  // Appends a tab whose title is `title`, with the TabUIHelper that
  // GetGroupContentString() reads the title from.
  void AppendTab(const std::u16string& title) {
    std::unique_ptr<content::WebContents> contents =
        content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                          nullptr);
    content::WebContentsTester::For(contents.get())->SetTitle(title);
    auto tab = std::make_unique<tabs::TabModel>(std::move(contents),
                                                tab_strip_model());
    tab->GetTabFeatures()->SetTabUIHelperForTesting(
        std::make_unique<TabUIHelper>(*tab));
    tab_strip_model()->AppendTab(std::move(tab), /*foreground=*/true);
  }

  // What GetGroupContentString() is expected to produce for a group whose
  // first tab is titled `first_title` and that holds `other_tabs` more tabs.
  std::u16string ExpectedContentString(const std::u16string& first_title,
                                       int other_tabs) {
    return base::ReplaceStringPlaceholders(
        l10n_util::GetPluralStringFUTF16(IDS_TAB_CXMENU_PLACEHOLDER_GROUP_TITLE,
                                         other_tabs),
        first_title, nullptr);
  }

 private:
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  const tabs::TabModel::PreventFeatureInitializationForTesting prevent_;
  std::unique_ptr<TestingProfile> profile_;
  TestTabStripModelDelegate delegate_;
  std::unique_ptr<TabStripModel> tab_strip_model_;
};

TEST_F(TabGroupStringsTest, ContentStringNamesTheFirstTabAndCountsTheRest) {
  AppendTab(u"First");
  AppendTab(u"Second");
  AppendTab(u"Third");
  const TabGroupId id = tab_strip_model()->AddToNewGroup({0, 1, 2});
  const TabGroup* group = tab_strip_model()->group_model()->GetTabGroup(id);

  EXPECT_EQ(ExpectedContentString(u"First", 2), GetGroupContentString(group));

  tab_strip_model()->RemoveFromGroup({0});
  EXPECT_EQ(ExpectedContentString(u"Second", 1), GetGroupContentString(group));

  tab_strip_model()->RemoveFromGroup({1});
  EXPECT_EQ(ExpectedContentString(u"Third", 0), GetGroupContentString(group));
}

TEST_F(TabGroupStringsTest, ContentStringElidesALongTitle) {
  const std::u16string long_title(60, u'x');
  AppendTab(long_title);
  const TabGroupId id = tab_strip_model()->AddToNewGroup({0});
  const TabGroup* group = tab_strip_model()->group_model()->GetTabGroup(id);

  // The title is elided the way gfx::ElideString() elides it, to 30
  // characters.
  std::u16string elided_title;
  gfx::ElideString(long_title, 30, &elided_title);
  ASSERT_EQ(30u, elided_title.size());
  ASSERT_NE(long_title, elided_title);
  EXPECT_EQ(ExpectedContentString(elided_title, 0),
            GetGroupContentString(group));
}

TEST_F(TabGroupStringsTest, DisplayedTitleIsTheGroupTitleWhenSet) {
  AppendTab(u"First");
  AppendTab(u"Second");
  const TabGroupId id = tab_strip_model()->AddToNewGroup({0, 1});
  TabGroup* group = tab_strip_model()->group_model()->GetTabGroup(id);

  group->SetVisualData(TabGroupVisualData(u"Work", TabGroupColorId::kBlue));
  EXPECT_EQ(u"Work", GetGroupDisplayedTitle(group));
}

TEST_F(TabGroupStringsTest, DisplayedTitleFallsBackToContentStringWhenUnnamed) {
  AppendTab(u"First");
  AppendTab(u"Second");
  const TabGroupId id = tab_strip_model()->AddToNewGroup({0, 1});
  TabGroup* group = tab_strip_model()->group_model()->GetTabGroup(id);

  group->SetVisualData(TabGroupVisualData(u"", TabGroupColorId::kBlue));
  EXPECT_EQ(ExpectedContentString(u"First", 1), GetGroupDisplayedTitle(group));
  EXPECT_EQ(GetGroupContentString(group), GetGroupDisplayedTitle(group));
}

// GetHoverCardAccessibilityText() only reads a TabGroupData, so these tests
// build one by hand instead of going through a tab strip.
tabs::TabGroupData MakeHoverCardData(std::vector<std::u16string> tab_titles,
                                     int num_tabs_in_group,
                                     std::u16string group_title,
                                     bool is_collapsed) {
  tabs::TabGroupData data;
  for (std::u16string& title : tab_titles) {
    tabs::TabGroupTabData tab;
    tab.title = std::move(title);
    data.tab_data.push_back(std::move(tab));
  }
  data.num_tabs_in_group = num_tabs_in_group;
  data.visual_data = TabGroupVisualData(std::move(group_title),
                                        TabGroupColorId::kBlue, is_collapsed);
  return data;
}

std::u16string Bulleted(const std::u16string& title) {
  return l10n_util::GetStringFUTF16(IDS_LIST_BULLET, title);
}

bool Contains(const std::u16string& text, const std::u16string& part) {
  return text.find(part) != std::u16string::npos;
}

TEST(TabGroupHoverCardAccessibilityTextTest, UnnamedGroupListsItsTabs) {
  const std::u16string text = GetHoverCardAccessibilityText(
      MakeHoverCardData({u"First", u"Second"}, 2, u"", /*is_collapsed=*/false));

  EXPECT_TRUE(
      Contains(text, l10n_util::GetPluralStringFUTF16(
                         IDS_TAB_GROUPS_UNNAMED_GROUP_HOVER_CARD_HEADER, 2)));
  EXPECT_TRUE(Contains(text, Bulleted(u"First")));
  EXPECT_TRUE(Contains(text, Bulleted(u"Second")));
  EXPECT_TRUE(
      Contains(text, l10n_util::GetStringUTF16(IDS_GROUP_AX_LABEL_EXPANDED)));
  EXPECT_FALSE(
      Contains(text, l10n_util::GetStringUTF16(IDS_GROUP_AX_LABEL_COLLAPSED)));
  EXPECT_FALSE(Contains(
      text, l10n_util::GetStringUTF16(IDS_SAVED_GROUP_AX_LABEL_SHARED)));
}

TEST(TabGroupHoverCardAccessibilityTextTest,
     NamedSharedCollapsedGroupStatesTitleAndState) {
  tabs::TabGroupData data =
      MakeHoverCardData({u"First"}, 1, u"Work", /*is_collapsed=*/true);
  data.is_sharing_group = true;
  const std::u16string text = GetHoverCardAccessibilityText(data);

  EXPECT_TRUE(Contains(text, u"Work"));
  EXPECT_TRUE(Contains(text, Bulleted(u"First")));
  EXPECT_TRUE(Contains(
      text, l10n_util::GetStringUTF16(IDS_SAVED_GROUP_AX_LABEL_SHARED)));
  EXPECT_TRUE(
      Contains(text, l10n_util::GetStringUTF16(IDS_GROUP_AX_LABEL_COLLAPSED)));
  EXPECT_FALSE(
      Contains(text, l10n_util::GetStringUTF16(IDS_GROUP_AX_LABEL_EXPANDED)));
}

TEST(TabGroupHoverCardAccessibilityTextTest,
     TruncatesLongTitlesAndCountsTheTabsNotListed) {
  // The observer records at most TabGroupData::kMaxTabs tabs; the group here
  // holds two more than that.
  const std::u16string long_title(60, u'x');
  const std::u16string text = GetHoverCardAccessibilityText(MakeHoverCardData(
      {long_title, u"Second", u"Third", u"Fourth", u"Fifth"},
      tabs::TabGroupData::kMaxTabs + 2, u"", /*is_collapsed=*/false));

  // Titles are truncated to 50 characters the way gfx::TruncateString() does
  // it.
  const std::u16string truncated_title =
      gfx::TruncateString(Bulleted(long_title), 50, gfx::CHARACTER_BREAK);
  ASSERT_NE(Bulleted(long_title), truncated_title);
  EXPECT_TRUE(Contains(text, truncated_title));
  EXPECT_FALSE(Contains(text, Bulleted(long_title)));
  EXPECT_TRUE(Contains(text, Bulleted(u"Fifth")));
  EXPECT_TRUE(Contains(
      text, l10n_util::GetStringFUTF16(IDS_TAB_GROUPS_HOVER_CARD_FOOTER,
                                       base::NumberToString16(2))));
}

}  // namespace
}  // namespace tab_groups
