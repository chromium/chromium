// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/new_tab_button_menu_model.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_command_controller.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/fullscreen/browser_window_fullscreen_controller.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/window_feature_controller/window_feature_controller.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/tab_groups/tab_group_color.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/actions/actions.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/menu_model.h"

namespace {

using ::testing::NiceMock;
using ::testing::Return;

class AddingTestTabStripModelDelegate : public TestTabStripModelDelegate {
 public:
  explicit AddingTestTabStripModelDelegate(Profile* profile)
      : profile_(CHECK_DEREF(profile)) {}

  void set_tab_strip_model(TabStripModel* tab_strip_model) {
    tab_strip_model_ = tab_strip_model;
  }

  // TestTabStripModelDelegate:
  void AddTabAt(const GURL& url,
                int index,
                bool foreground,
                std::optional<tab_groups::TabGroupId> group,
                bool pinned) override {
    int add_types = AddTabTypes::ADD_FORCE_INDEX;
    if (foreground) {
      add_types |= AddTabTypes::ADD_ACTIVE;
    }
    if (pinned) {
      add_types |= AddTabTypes::ADD_PINNED;
    }
    tab_strip_model_->InsertWebContentsAt(
        index,
        content::WebContentsTester::CreateTestWebContents(&profile_.get(),
                                                          nullptr),
        add_types, group);
  }

 private:
  const raw_ref<Profile> profile_;
  raw_ptr<TabStripModel> tab_strip_model_ = nullptr;
};

class SplitTabCreationObserver : public TabStripModelObserver {
 public:
  explicit SplitTabCreationObserver(TabStripModel* tab_strip_model) {
    tab_strip_model->AddObserver(this);
  }

  // TabStripModelObserver:
  void OnSplitTabChanged(const SplitTabChange& change) override {
    if (change.type == SplitTabChange::Type::kAdded) {
      last_layout_ = change.GetAddedChange()->visual_data().split_layout();
      last_source_ = change.GetAddedChange()->source();
    }
  }

  std::optional<split_tabs::SplitTabLayout> last_layout() const {
    return last_layout_;
  }
  std::optional<split_tabs::SplitTabCreatedSource> last_source() const {
    return last_source_;
  }

 private:
  std::optional<split_tabs::SplitTabLayout> last_layout_;
  std::optional<split_tabs::SplitTabCreatedSource> last_source_;
};

class NewTabButtonMenuModelTest : public testing::Test {
 public:
  NewTabButtonMenuModelTest()
      : delegate_(&profile_), tab_strip_model_(&delegate_, &profile_) {
    delegate_.SetBrowserWindowInterface(&browser_);
    delegate_.set_tab_strip_model(&tab_strip_model_);

    ON_CALL(browser_, GetProfile()).WillByDefault(Return(&profile_));
    ON_CALL(std::as_const(browser_), GetProfile())
        .WillByDefault(Return(&profile_));
    ON_CALL(browser_, GetType())
        .WillByDefault(Return(BrowserWindowInterface::Type::TYPE_NORMAL));
    ON_CALL(browser_, GetTabStripModel())
        .WillByDefault(Return(&tab_strip_model_));
    ON_CALL(std::as_const(browser_), GetTabStripModel())
        .WillByDefault(Return(&tab_strip_model_));
  }

  ~NewTabButtonMenuModelTest() override {
    tab_strip_model_.CloseAllTabs();
    delegate_.set_tab_strip_model(nullptr);
    command_controller_.reset();
    browser_actions_.reset();
    window_feature_controller_.reset();
    fullscreen_controller_.reset();
    actions::ActionManager::Get().ResetActions();
  }

  void AppendTab(bool foreground = true) {
    tab_strip_model_.AppendWebContents(
        content::WebContentsTester::CreateTestWebContents(&profile_, nullptr),
        foreground);
  }

  void SetUpCommandDispatch(std::vector<actions::ActionId>* invoked_actions) {
    fullscreen_controller_ =
        std::make_unique<BrowserWindowFullscreenController>(browser_);
    window_feature_controller_ = std::make_unique<WindowFeatureController>(
        fullscreen_controller_.get(), /*app_controller=*/nullptr,
        BrowserWindowInterface::Type::TYPE_NORMAL, /*is_trusted_source=*/true,
        browser_.GetUnownedUserDataHost());
    browser_actions_ = std::make_unique<BrowserActions>(&browser_);
    browser_actions_->InitializeBrowserActions();
    command_controller_ =
        std::make_unique<chrome::BrowserCommandController>(&browser_);

    for (actions::ActionId action_id :
         {kActionNewTab, kActionAddNewTabRecentGroup,
          kActionCreateNewTabGroup}) {
      actions::ActionItem* item = actions::ActionManager::Get().FindAction(
          action_id, browser_actions_->root_action_item());
      ASSERT_NE(nullptr, item);
      item->SetInvokeActionCallback(base::BindRepeating(
          [](std::vector<actions::ActionId>* invoked, actions::ActionId id,
             actions::ActionItem* action_item,
             actions::ActionInvocationContext context) {
            invoked->push_back(id);
          },
          invoked_actions, action_id));
    }
  }

  TestingProfile& profile() { return profile_; }
  NiceMock<MockBrowserWindowInterface>& browser() { return browser_; }
  TabStripModel& tab_strip_model() { return tab_strip_model_; }

 private:
  const tabs::TabModel::PreventFeatureInitializationForTesting
      prevent_tab_features_;
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler render_view_host_test_enabler_;
  TestingProfile profile_;
  NiceMock<MockBrowserWindowInterface> browser_;
  AddingTestTabStripModelDelegate delegate_;
  TabStripModel tab_strip_model_;
  std::unique_ptr<BrowserWindowFullscreenController> fullscreen_controller_;
  std::unique_ptr<WindowFeatureController> window_feature_controller_;
  std::unique_ptr<BrowserActions> browser_actions_;
  std::unique_ptr<chrome::BrowserCommandController> command_controller_;
};

TEST_F(NewTabButtonMenuModelTest, StructureLabelsAndEnablementWithoutGroups) {
  ASSERT_EQ(nullptr, BrowserView::GetBrowserViewForBrowser(&browser()));
  AppendTab();

  NewTabButtonMenuModel model(&browser());

  ASSERT_EQ(6u, model.GetItemCount());

  EXPECT_EQ(IDC_NEW_TAB, model.GetCommandIdAt(0));
  EXPECT_EQ(NewTabButtonMenuModel::kNewTab, model.GetElementIdentifierAt(0));
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_NEW_TAB_BUTTON_CXMENU_NEW_TAB),
            model.GetLabelAt(0));
  EXPECT_TRUE(model.IsEnabledAt(0));

  EXPECT_EQ(IDC_ADD_NEW_TAB_RECENT_GROUP, model.GetCommandIdAt(1));
  EXPECT_EQ(NewTabButtonMenuModel::kNewTabInGroup,
            model.GetElementIdentifierAt(1));
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_NEW_TAB_IN_GROUP_NO_GROUPS),
            model.GetLabelAt(1));
  EXPECT_FALSE(model.IsEnabledAt(1));

  EXPECT_EQ(ui::MenuModel::TYPE_SEPARATOR, model.GetTypeAt(2));

  EXPECT_EQ(IDC_CREATE_NEW_TAB_GROUP, model.GetCommandIdAt(3));
  EXPECT_EQ(NewTabButtonMenuModel::kCreateNewTabGroup,
            model.GetElementIdentifierAt(3));
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_NEW_TAB_GROUP), model.GetLabelAt(3));
  EXPECT_TRUE(model.IsEnabledAt(3));

  EXPECT_EQ(ui::MenuModel::TYPE_SEPARATOR, model.GetTypeAt(4));

  EXPECT_EQ(IDC_NEW_SPLIT_TAB, model.GetCommandIdAt(5));
  EXPECT_EQ(NewTabButtonMenuModel::kNewSplitView,
            model.GetElementIdentifierAt(5));
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_TAB_CXMENU_NEW_SPLIT_WITH_CURRENT),
            model.GetLabelAt(5));
  EXPECT_TRUE(model.IsEnabledAt(5));
}

TEST_F(NewTabButtonMenuModelTest, OmitsTabGroupItemsWhenGroupsUnsupported) {
  TestTabStripModelDelegate delegate;
  TabStripModel no_groups_model(&delegate, &profile(),
                                /*group_model_factory=*/nullptr);
  ASSERT_FALSE(no_groups_model.SupportsTabGroups());
  no_groups_model.AppendWebContents(
      content::WebContentsTester::CreateTestWebContents(&profile(), nullptr),
      /*foreground=*/true);

  NiceMock<MockBrowserWindowInterface> no_groups_browser;
  ON_CALL(no_groups_browser, GetTabStripModel())
      .WillByDefault(Return(&no_groups_model));
  ON_CALL(std::as_const(no_groups_browser), GetTabStripModel())
      .WillByDefault(Return(&no_groups_model));

  NewTabButtonMenuModel model(&no_groups_browser);

  ASSERT_EQ(3u, model.GetItemCount());
  EXPECT_EQ(IDC_NEW_TAB, model.GetCommandIdAt(0));
  EXPECT_EQ(ui::MenuModel::TYPE_SEPARATOR, model.GetTypeAt(1));
  EXPECT_EQ(IDC_NEW_SPLIT_TAB, model.GetCommandIdAt(2));
  EXPECT_FALSE(model.GetIndexOfCommandId(IDC_ADD_NEW_TAB_RECENT_GROUP));
  EXPECT_FALSE(model.GetIndexOfCommandId(IDC_CREATE_NEW_TAB_GROUP));

  no_groups_model.CloseAllTabs();
}

TEST_F(NewTabButtonMenuModelTest, NewTabInGroupLabelsReflectMostRecentGroup) {
  AppendTab();
  AppendTab();
  AppendTab();

  // Single-tab unnamed group uses singular pluralized label.
  tab_groups::TabGroupId first_group = tab_strip_model().AddToNewGroup({0});
  tab_strip_model().ActivateTabAt(0);
  {
    NewTabButtonMenuModel model(&browser());
    std::optional<size_t> index =
        model.GetIndexOfCommandId(IDC_ADD_NEW_TAB_RECENT_GROUP);
    ASSERT_TRUE(index.has_value());
    EXPECT_TRUE(model.IsEnabledAt(*index));
    EXPECT_EQ(l10n_util::GetPluralStringFUTF16(IDS_NEW_TAB_IN_GROUP_NO_NAME, 1),
              model.GetLabelAt(*index));
  }

  // Two-tab unnamed group updates count in pluralized label.
  tab_strip_model().AddToExistingGroup({1}, first_group);
  {
    NewTabButtonMenuModel model(&browser());
    std::optional<size_t> index =
        model.GetIndexOfCommandId(IDC_ADD_NEW_TAB_RECENT_GROUP);
    ASSERT_TRUE(index.has_value());
    EXPECT_TRUE(model.IsEnabledAt(*index));
    EXPECT_EQ(l10n_util::GetPluralStringFUTF16(IDS_NEW_TAB_IN_GROUP_NO_NAME, 2),
              model.GetLabelAt(*index));
  }

  // Named group formats title into IDS_NEW_TAB_IN_GROUP.
  tab_strip_model()
      .group_model()
      ->GetTabGroup(first_group)
      ->SetVisualData(tab_groups::TabGroupVisualData(
          u"Research", tab_groups::TabGroupColorId::kBlue));
  {
    NewTabButtonMenuModel model(&browser());
    std::optional<size_t> index =
        model.GetIndexOfCommandId(IDC_ADD_NEW_TAB_RECENT_GROUP);
    ASSERT_TRUE(index.has_value());
    EXPECT_TRUE(model.IsEnabledAt(*index));
    EXPECT_EQ(l10n_util::GetStringFUTF16(IDS_NEW_TAB_IN_GROUP, u"Research"),
              model.GetLabelAt(*index));
  }

  // Activating a tab in a second group switches the most recent group label.
  tab_groups::TabGroupId second_group = tab_strip_model().AddToNewGroup({2});
  tab_strip_model()
      .group_model()
      ->GetTabGroup(second_group)
      ->SetVisualData(tab_groups::TabGroupVisualData(
          u"Launch", tab_groups::TabGroupColorId::kGreen));
  tab_strip_model().ActivateTabAt(2);
  {
    NewTabButtonMenuModel model(&browser());
    std::optional<size_t> index =
        model.GetIndexOfCommandId(IDC_ADD_NEW_TAB_RECENT_GROUP);
    ASSERT_TRUE(index.has_value());
    EXPECT_EQ(l10n_util::GetStringFUTF16(IDS_NEW_TAB_IN_GROUP, u"Launch"),
              model.GetLabelAt(*index));
  }

  // Switching back to the first group makes it the most recent again.
  tab_strip_model().ActivateTabAt(0);
  {
    NewTabButtonMenuModel model(&browser());
    std::optional<size_t> index =
        model.GetIndexOfCommandId(IDC_ADD_NEW_TAB_RECENT_GROUP);
    ASSERT_TRUE(index.has_value());
    EXPECT_EQ(l10n_util::GetStringFUTF16(IDS_NEW_TAB_IN_GROUP, u"Research"),
              model.GetLabelAt(*index));
  }
}

TEST_F(NewTabButtonMenuModelTest, NewSplitTabEnablementDependsOnActiveTab) {
  // With no active tab, IDC_NEW_SPLIT_TAB is enabled without crashing.
  {
    NewTabButtonMenuModel model(&browser());
    std::optional<size_t> index = model.GetIndexOfCommandId(IDC_NEW_SPLIT_TAB);
    ASSERT_TRUE(index.has_value());
    EXPECT_TRUE(model.IsEnabledAt(*index));
  }

  AppendTab();
  AppendTab();
  AppendTab();

  // Put tabs 0 and 1 in a split and activate tab 0.
  tab_strip_model().ActivateTabAt(0);
  tab_strip_model().AddToNewSplit(
      {1},
      split_tabs::SplitTabVisualData(split_tabs::SplitTabLayout::kSideBySide),
      split_tabs::SplitTabCreatedSource::kToolbarButton);
  ASSERT_TRUE(tab_strip_model().GetActiveTab()->IsSplit());

  {
    NewTabButtonMenuModel model(&browser());
    std::optional<size_t> index = model.GetIndexOfCommandId(IDC_NEW_SPLIT_TAB);
    ASSERT_TRUE(index.has_value());
    EXPECT_FALSE(model.IsEnabledAt(*index));
  }

  // Activating the non-split tab re-enables IDC_NEW_SPLIT_TAB.
  tab_strip_model().ActivateTabAt(2);
  ASSERT_FALSE(tab_strip_model().GetActiveTab()->IsSplit());

  {
    NewTabButtonMenuModel model(&browser());
    std::optional<size_t> index = model.GetIndexOfCommandId(IDC_NEW_SPLIT_TAB);
    ASSERT_TRUE(index.has_value());
    EXPECT_TRUE(model.IsEnabledAt(*index));
  }
}

TEST_F(NewTabButtonMenuModelTest, ExecuteCommandDispatchesAndRecordsActions) {
  AppendTab();
  std::vector<actions::ActionId> invoked_actions;
  SetUpCommandDispatch(&invoked_actions);

  base::UserActionTester user_action_tester;
  NewTabButtonMenuModel model(&browser());

  model.ExecuteCommand(IDC_NEW_TAB, /*event_flags=*/0);
  EXPECT_EQ(
      1, user_action_tester.GetActionCount("NewTabButton_ContextMenu_NewTab"));

  model.ExecuteCommand(IDC_ADD_NEW_TAB_RECENT_GROUP, /*event_flags=*/0);
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "NewTabButton_ContextMenu_NewTabInGroup"));

  model.ExecuteCommand(IDC_CREATE_NEW_TAB_GROUP, /*event_flags=*/0);
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "NewTabButton_ContextMenu_NewGroup"));

  EXPECT_THAT(invoked_actions,
              testing::ElementsAre(kActionNewTab, kActionAddNewTabRecentGroup,
                                   kActionCreateNewTabGroup));
}

TEST_F(NewTabButtonMenuModelTest, ExecuteNewSplitTabUsesNewTabButtonSource) {
  AppendTab();
  ASSERT_EQ(1, tab_strip_model().count());
  ASSERT_FALSE(tab_strip_model().GetActiveTab()->IsSplit());

  SplitTabCreationObserver observer(&tab_strip_model());
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  NewTabButtonMenuModel model(&browser());
  model.ExecuteCommand(IDC_NEW_SPLIT_TAB, /*event_flags=*/0);

  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "NewTabButton_ContextMenu_NewSplitTab"));
  EXPECT_EQ(2, tab_strip_model().count());
  EXPECT_EQ(1, tab_strip_model().active_index());
  ASSERT_TRUE(tab_strip_model().GetActiveTab()->IsSplit());
  EXPECT_EQ(split_tabs::SplitTabLayout::kSideBySide, observer.last_layout());
  EXPECT_EQ(split_tabs::SplitTabCreatedSource::kNewTabButton,
            observer.last_source());
  histogram_tester.ExpectUniqueSample(
      "TabStrip.SplitView.Created",
      split_tabs::SplitTabCreatedSource::kNewTabButton, 1);

  // Subsequent menus disable IDC_NEW_SPLIT_TAB while the split tab is active.
  NewTabButtonMenuModel updated_model(&browser());
  std::optional<size_t> split_index =
      updated_model.GetIndexOfCommandId(IDC_NEW_SPLIT_TAB);
  ASSERT_TRUE(split_index.has_value());
  EXPECT_FALSE(updated_model.IsEnabledAt(*split_index));
}

}  // namespace
