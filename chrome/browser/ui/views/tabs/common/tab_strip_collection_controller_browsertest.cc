// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/common/tab_strip_collection_controller.h"

#include <memory>
#include <numeric>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/auto_reset.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/run_until.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/ui/animation/browser_animation_controller.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/tabs/features.h"
#include "chrome/browser/ui/tabs/tab_freezing_vote_controller.h"
#include "chrome/browser/ui/tabs/tab_group_data.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_group_theme.h"
#include "chrome/browser/ui/tabs/tab_menu_model.h"
#include "chrome/browser/ui/tabs/tab_menu_model_delegate.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/animations/focus_mode_animations.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/tabs/common/root_tab_collection_node.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_animating_layout_manager.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_node.h"
#include "chrome/browser/ui/views/tabs/common/tab_drag_handler.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_header_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_view.h"
#include "chrome/browser/ui/views/tabs/groups/tab_group_editor_bubble_view.h"
#include "chrome/browser/ui/views/tabs/hovercard/fade_label_view.h"
#include "chrome/browser/ui/views/tabs/hovercard/tab_hover_card_bubble_view.h"
#include "chrome/browser/ui/views/tabs/hovercard/tab_hover_card_controller.h"
#include "chrome/browser/ui/views/tabs/shared/tab_strip_types.h"
#include "chrome/browser/ui/views/tabs/tab/tab_context_menu_controller.h"
#include "chrome/browser/ui/views/tabs/tab_style_views.h"
#include "chrome/browser/ui/views/test/tab_strip_browser_test_mixin.h"
#include "chrome/browser/ui/views/toolbar/app_menu.h"
#include "chrome/browser/ui/views/toolbar/toolbar_button.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/tab_groups/tab_group_color.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/list_selection_model.h"
#include "ui/color/color_provider.h"
#include "ui/display/screen.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/animation/animation_container.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ui/aura/window.h"
#endif

#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_MAC)
#include "base/feature_list.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/ui/views/toolbar/app_menu_control.h"
#include "chrome/browser/ui/views/toolbar/reload_button.h"
#include "content/public/common/content_features.h"
#include "ui/events/test/event_generator.h"
#endif

namespace {

class TabStripCollectionControllerBrowserTest
    : public TabStripBrowserTestMixin<InProcessBrowserTest>,
      public testing::WithParamInterface<TabStripOrientation> {
 public:
  TabStripOrientation GetInitialOrientation() const override {
    return GetParam();
  }
  TabStripOrientation orientation() const { return GetParam(); }
  bool is_horizontal() const {
    return orientation() == TabStripOrientation::kHorizontal;
  }
};

IN_PROC_BROWSER_TEST_P(TabStripCollectionControllerBrowserTest,
                       VerifyTabContextMenuText) {
  // Get the first tab's node.
  TabCollectionNode* first_tab_node =
      unpinned_collection_node()->children()[0].get();
  ASSERT_TRUE(first_tab_node);

  const tabs::TabInterface* tab = first_tab_node->GetTabInterface();
  std::optional<int> tab_index =
      browser()->GetTabStripModel()->GetIndexOfTab(tab);
  ASSERT_TRUE(tab_index.has_value());

  TabContextMenuController context_menu_controller(
      tab->GetHandle(), tab_strip_collection_controller());

  auto model = std::make_unique<TabMenuModel>(
      &context_menu_controller, TabMenuModelDelegate::From(browser()),
      browser()->GetTabStripModel(),
      browser()->GetTabStripModel()->GetTabAtIndex(*tab_index));

  auto check_menu_has_string = [&](int message_id) {
    std::u16string expected = l10n_util::GetStringUTF16(message_id);
    for (size_t i = 0; i < model->GetItemCount(); ++i) {
      if (model->GetLabelAt(i) == expected) {
        return true;
      }
    }
    return false;
  };

  if (is_horizontal()) {
    EXPECT_TRUE(check_menu_has_string(IDS_TAB_CXMENU_NEWTABTORIGHT));
    EXPECT_TRUE(check_menu_has_string(IDS_TAB_CXMENU_CLOSETABSTORIGHT));
  } else {
    EXPECT_TRUE(check_menu_has_string(IDS_TAB_CXMENU_NEWTABBELOW));
    EXPECT_TRUE(check_menu_has_string(IDS_TAB_CXMENU_CLOSETABSBELOW));
  }
}

IN_PROC_BROWSER_TEST_P(TabStripCollectionControllerBrowserTest,
                       ShowTabContextMenuRecordsActivationAction) {
  TabCollectionNode* first_tab_node =
      unpinned_collection_node()->children()[0].get();
  ASSERT_TRUE(first_tab_node);
  ASSERT_NE(first_tab_node->view(), nullptr);

  base::HistogramTester histogram_tester;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([this]() {
        if (TabContextMenuController* menu_controller =
                tab_strip_collection_controller()
                    ->GetTabContextMenuController()) {
          menu_controller->CloseMenu();
        }
      }));

  tab_strip_collection_controller()->ShowTabContextMenu(
      first_tab_node, first_tab_node->view()->GetBoundsInScreen().CenterPoint(),
      ui::mojom::MenuSourceType::kMouse);

  if (TabContextMenuController* menu_controller =
          tab_strip_collection_controller()->GetTabContextMenuController()) {
    menu_controller->CloseMenu();
  }
  base::RunLoop().RunUntilIdle();

  histogram_tester.ExpectBucketCount("TabStrip.Tab.Views.ActivationAction",
                                     TabActivationTypes::kContextMenu, 1);
}

IN_PROC_BROWSER_TEST_P(TabStripCollectionControllerBrowserTest,
                       TabGroupCollapseFreezing) {
  // Create two tabs and add them to a group.
  AppendTab();
  AppendTab();
  TabStripModel* model = browser()->GetTabStripModel();
  tab_groups::TabGroupId group_id = model->AddToNewGroup({0, 1});
  TabGroup* group = model->group_model()->GetTabGroup(group_id);

  const tabs::TabFreezingVoteController* tab0_freezing =
      tabs::TabFreezingVoteController::From(model->GetTabAtIndex(0));
  const tabs::TabFreezingVoteController* tab1_freezing =
      tabs::TabFreezingVoteController::From(model->GetTabAtIndex(1));

  // Collapse the group.
  tab_strip_collection_controller()->ToggleTabGroupCollapsedState(
      group, ToggleTabGroupCollapsedStateOrigin::kMouse);

  // Verify freezing votes.
  EXPECT_TRUE(
      tab0_freezing->HasFreezingVote(FreezingVoteReason::kCollapsedGroup));
  EXPECT_TRUE(
      tab1_freezing->HasFreezingVote(FreezingVoteReason::kCollapsedGroup));

  // Expand the group.
  tab_strip_collection_controller()->ToggleTabGroupCollapsedState(
      group, ToggleTabGroupCollapsedStateOrigin::kMouse);

  // Verify freezing votes are released.
  EXPECT_FALSE(
      tab0_freezing->HasFreezingVote(FreezingVoteReason::kCollapsedGroup));
  EXPECT_FALSE(
      tab1_freezing->HasFreezingVote(FreezingVoteReason::kCollapsedGroup));
}

IN_PROC_BROWSER_TEST_P(TabStripCollectionControllerBrowserTest,
                       ExtendSelectionToExpandsCollapsedGroup) {
  base::UserActionTester user_action_tester;
  AppendTab();
  AppendTab();
  AppendTab();

  TabStripModel* model = browser()->GetTabStripModel();
  // [Tab 0 (ungrouped), Group {Tab 1, Tab 2}, Tab 3 (ungrouped)]
  const tab_groups::TabGroupId group_id = model->AddToNewGroup({1, 2});
  const TabGroup* group = model->group_model()->GetTabGroup(group_id);
  ASSERT_NE(group, nullptr);

  model->ActivateTabAt(0);
  tab_strip_collection_controller()->ToggleTabGroupCollapsedState(
      group, ToggleTabGroupCollapsedStateOrigin::kMouse);
  ASSERT_TRUE(tab_strip_collection_controller()->IsGroupCollapsed(group_id));

  tab_strip_collection_controller()->ExtendSelectionTo(model->GetTabAtIndex(3));
  EXPECT_FALSE(tab_strip_collection_controller()->IsGroupCollapsed(group_id));
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "TabGroups_TabGroupHeader_Expanded"));
}

IN_PROC_BROWSER_TEST_P(TabStripCollectionControllerBrowserTest,
                       AddSelectionFromAnchorToExpandsCollapsedGroup) {
  base::UserActionTester user_action_tester;
  AppendTab();
  AppendTab();
  AppendTab();

  TabStripModel* model = browser()->GetTabStripModel();
  // [Tab 0 (ungrouped), Group {Tab 1, Tab 2}, Tab 3 (ungrouped)]
  const tab_groups::TabGroupId group_id = model->AddToNewGroup({1, 2});
  const TabGroup* group = model->group_model()->GetTabGroup(group_id);
  ASSERT_NE(group, nullptr);

  model->ActivateTabAt(0);
  tab_strip_collection_controller()->ToggleTabGroupCollapsedState(
      group, ToggleTabGroupCollapsedStateOrigin::kMouse);
  ASSERT_TRUE(tab_strip_collection_controller()->IsGroupCollapsed(group_id));

  tab_strip_collection_controller()->AddSelectionFromAnchorTo(
      model->GetTabAtIndex(3));
  EXPECT_FALSE(tab_strip_collection_controller()->IsGroupCollapsed(group_id));
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "TabGroups_TabGroupHeader_Expanded"));
}

IN_PROC_BROWSER_TEST_P(TabStripCollectionControllerBrowserTest, ShiftTabNext) {
  AppendTab();

  TabStripModel* model = browser()->GetTabStripModel();
  ASSERT_EQ(2, model->count());

  // Tab Starts at Index 0.
  tabs::TabInterface* tab_to_move = model->GetTabAtIndex(0);
  EXPECT_EQ(0, model->GetIndexOfTab(tab_to_move));

  // Shift the tab next (0 -> 1).
  tab_strip_collection_controller()->ShiftTabNext(tab_to_move);

  // Verify Tab is at Index 1.
  EXPECT_EQ(1, model->GetIndexOfTab(tab_to_move));
}

IN_PROC_BROWSER_TEST_P(TabStripCollectionControllerBrowserTest,
                       ShiftTabPrevious) {
  AppendTab();

  TabStripModel* model = browser()->GetTabStripModel();
  ASSERT_EQ(2, model->count());

  // Tab Starts at Index 1.
  tabs::TabInterface* tab_to_move = model->GetTabAtIndex(1);
  EXPECT_EQ(1, model->GetIndexOfTab(tab_to_move));

  // Shift the tab previous (1 -> 0).
  tab_strip_collection_controller()->ShiftTabPrevious(tab_to_move);

  // Verify Tab is at Index 0.
  EXPECT_EQ(0, model->GetIndexOfTab(tab_to_move));
}

// TODO(crbug.com/539987012): Enable this test on MacOS once the flakiness is
// fixed.
// TODO(crbug.com/545007115): Flaky on ChromeOS.
#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_P(TabStripCollectionControllerBrowserTest,
                       DISABLED_ClickTabInImmersiveMode) {
  // Add another tab to switch to.
  AppendTab();

  // Enter immersive fullscreen.
  chrome::ToggleFullscreenMode(browser());
  RunScheduledLayouts();

  TabCollectionNode* last_tab_node =
      unpinned_collection_node()->children()[1].get();
  views::View* last_tab_view = last_tab_node->view();

#if BUILDFLAG(IS_CHROMEOS)
  ui::test::EventGenerator event_generator(
      browser()->GetWindow()->GetNativeWindow()->GetRootWindow());
#else
  ui::test::EventGenerator event_generator(
      browser()->GetWindow()->GetNativeWindow());
#endif

  browser()->GetTabStripModel()->ActivateTabAt(0);
  EXPECT_EQ(browser()->GetTabStripModel()->active_index(), 0);

  event_generator.MoveMouseTo(last_tab_view->GetBoundsInScreen().CenterPoint());
  event_generator.ClickLeftButton();

  EXPECT_EQ(browser()->GetTabStripModel()->active_index(), 1);

  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  ToolbarView* toolbar = browser_view->toolbar();
  ToolbarButtonProvider* button_provider =
      browser_view->toolbar_button_provider();
  EXPECT_TRUE(toolbar->IsDrawn());
  EXPECT_TRUE(button_provider->GetBackButton()->IsDrawn());
  EXPECT_TRUE(toolbar->forward_button()->IsDrawn());
  if (toolbar->reload_button()) {
    EXPECT_TRUE(toolbar->reload_button()->IsDrawn());
  } else {
    EXPECT_NE(button_provider->GetReloadButton(), nullptr);
  }
  EXPECT_TRUE(toolbar->location_bar()->IsDrawn());
  EXPECT_TRUE(button_provider->GetAppMenuControl()->IsDrawn());
}

#endif  // BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_MAC)

INSTANTIATE_TEST_SUITE_P(All,
                         TabStripCollectionControllerBrowserTest,
                         testing::Values(TabStripOrientation::kVertical,
                                         TabStripOrientation::kHorizontal),
                         &TabStripOrientationToString);

class TabGroupHoverCardTest
    : public TabStripBrowserTestMixin<InProcessBrowserTest>,
      public testing::WithParamInterface<TabStripOrientation> {
 public:
  TabGroupHoverCardTest() {
    TabHoverCardController::set_disable_animations_for_testing(true);
  }
  ~TabGroupHoverCardTest() override {
    TabHoverCardController::set_disable_animations_for_testing(false);
  }

  TabStripOrientation GetInitialOrientation() const override {
    return GetParam();
  }
  TabStripOrientation orientation() const { return GetParam(); }
  bool is_horizontal() const {
    return orientation() == TabStripOrientation::kHorizontal;
  }

 private:
  // Disable layout animations so setup tab/group mutations settle synchronously
  // instead of holding the layout-animation hover card hide lock.
  std::unique_ptr<base::AutoReset<gfx::Animation::RichAnimationRenderMode>>
      animation_mode_reset_ = gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
};

IN_PROC_BROWSER_TEST_P(TabGroupHoverCardTest, TabGroupHeaderHoverCardUnnamed) {
  AppendTab();
  AppendTab();
  TabStripModel* model = browser()->GetTabStripModel();

  model->AddToNewGroup({1, 2});
  RunScheduledLayouts();

  // Get the TabGroupHeaderView.
  TabCollectionNode* group_node =
      unpinned_collection_node()->GetChildNodeOfType(
          TabCollectionNode::Type::GROUP);
  ASSERT_TRUE(group_node);
  TabGroupView* group_view =
      views::AsViewClass<TabGroupView>(group_node->view());

  TabGroupHeaderView* header_view = group_view->group_header();

  // Trigger the hover card.
  hover_card_controller()->UpdateHoverCard(header_view,
                                           HoverCardUpdateType::kHover);
  TabHoverCardBubbleView* bubble =
      hover_card_controller()->hover_card_for_testing();
  ASSERT_TRUE(bubble);

  // Check header text.
  std::u16string expected_header = l10n_util::GetPluralStringFUTF16(
      IDS_TAB_GROUPS_UNNAMED_GROUP_HOVER_CARD_HEADER, 2);
  EXPECT_EQ(bubble->GetGroupTitleViewForTesting()->GetText(), expected_header);

  // Check tab titles start with bullets.
  const std::vector<raw_ptr<FadeLabelView>>& tab_title_views =
      bubble->GetGroupTabTitleViewsForTesting();

  std::u16string expected_tab_title = l10n_util::GetStringFUTF16(
      IDS_LIST_BULLET, model->GetTabAtIndex(1)->GetContents()->GetTitle());
  EXPECT_EQ(tab_title_views[0]->GetText(), expected_tab_title);
  EXPECT_TRUE(tab_title_views[0]->GetVisible());
  EXPECT_EQ(tab_title_views[1]->GetText(), expected_tab_title);
  EXPECT_TRUE(tab_title_views[1]->GetVisible());
}

IN_PROC_BROWSER_TEST_P(TabGroupHoverCardTest, TabGroupHeaderHoverCardNamed) {
  // Create a group with some tabs and a name.
  AppendTab();
  AppendTab();
  TabStripModel* model = browser()->GetTabStripModel();
  tab_groups::TabGroupId group_id = model->AddToNewGroup({1, 2});
  std::u16string group_title = u"My Group";
  model->ChangeTabGroupVisuals(
      group_id,
      tab_groups::TabGroupVisualData(group_title,
                                     tab_groups::TabGroupColorId::kBlue),
      false);

  // Get the TabGroupHeaderView.
  TabCollectionNode* group_node =
      unpinned_collection_node()->GetChildNodeOfType(
          TabCollectionNode::Type::GROUP);
  ASSERT_TRUE(group_node);
  TabGroupView* group_view =
      views::AsViewClass<TabGroupView>(group_node->view());
  TabGroupHeaderView* header_view = group_view->group_header();

  // Trigger the hover card.
  hover_card_controller()->UpdateHoverCard(header_view,
                                           HoverCardUpdateType::kHover);

  // Verify the hover card exists and has correct content.
  TabHoverCardBubbleView* bubble =
      hover_card_controller()->hover_card_for_testing();
  ASSERT_TRUE(bubble);

  // Check header text.
  std::u16string expected_header = l10n_util::FormatString(
      l10n_util::GetPluralStringFUTF16(IDS_TAB_GROUPS_HOVER_CARD_HEADER, 2),
      {group_title}, nullptr);
  EXPECT_EQ(bubble->GetGroupTitleViewForTesting()->GetText(), expected_header);
}

IN_PROC_BROWSER_TEST_P(TabGroupHoverCardTest,
                       TabGroupHeaderHoverCardWithExcessTabs) {
  // Create a group with more than kMaxTabs tabs.
  const size_t n_tabs = tabs::TabGroupData::kMaxTabs + 1;
  for (size_t i = 0; i < n_tabs; ++i) {
    AppendTab();
  }
  TabStripModel* model = browser()->GetTabStripModel();
  std::vector<int> indices(model->count());
  std::iota(indices.begin(), indices.end(), 0);
  model->AddToNewGroup(indices);

  // Get the TabGroupHeaderView.
  TabCollectionNode* group_node =
      unpinned_collection_node()->GetChildNodeOfType(
          TabCollectionNode::Type::GROUP);
  ASSERT_TRUE(group_node);
  TabGroupView* group_view =
      views::AsViewClass<TabGroupView>(group_node->view());
  TabGroupHeaderView* header_view = group_view->group_header();

  // Trigger the hover card.
  hover_card_controller()->UpdateHoverCard(header_view,
                                           HoverCardUpdateType::kHover);
  TabHoverCardBubbleView* bubble =
      hover_card_controller()->hover_card_for_testing();
  ASSERT_TRUE(bubble);

  // There should be 2 excess tabs. Note that the group has `n_tabs + 1` tabs
  // because of the initial tab made in the browser.
  std::u16string expected_footer = l10n_util::GetStringFUTF16(
      IDS_TAB_GROUPS_HOVER_CARD_FOOTER, base::NumberToString16(2));
  EXPECT_EQ(bubble->GetGroupFooterViewForTesting()->GetText(), expected_footer);
  EXPECT_TRUE(bubble->GetGroupFooterViewForTesting()->GetVisible());
}

IN_PROC_BROWSER_TEST_P(TabGroupHoverCardTest,
                       HoverCardNotShownWhenEditorBubbleOpen) {
  AppendTab();
  TabStripModel* model = browser()->GetTabStripModel();
  tab_groups::TabGroupId group_id = model->AddToNewGroup({1});
  RunScheduledLayouts();

  TabCollectionNode* group_node =
      unpinned_collection_node()->GetChildNodeOfType(
          TabCollectionNode::Type::GROUP);
  ASSERT_TRUE(group_node);
  TabGroupView* group_view =
      views::AsViewClass<TabGroupView>(group_node->view());
  TabGroupHeaderView* header_view = group_view->group_header();
  TabView* tab_view =
      views::AsViewClass<TabView>(group_node->children()[0]->view());
  ASSERT_TRUE(tab_view);

  // Trigger the hover card before opening the editor bubble.
  hover_card_controller()->UpdateHoverCard(header_view,
                                           HoverCardUpdateType::kHover);
  EXPECT_TRUE(hover_card_controller()->IsHoverCardVisible());

  // Opening the editor bubble should hide the hover card and prevent new hover
  // cards from showing for both group headers and tabs.
  model->OpenTabGroupEditor(group_id);
  EXPECT_FALSE(hover_card_controller()->IsHoverCardVisible());

  hover_card_controller()->UpdateHoverCard(header_view,
                                           HoverCardUpdateType::kHover);
  EXPECT_FALSE(hover_card_controller()->IsHoverCardVisible());

  hover_card_controller()->UpdateHoverCard(tab_view,
                                           HoverCardUpdateType::kHover);
  EXPECT_FALSE(hover_card_controller()->IsHoverCardVisible());

  // Closing the editor bubble should allow hover cards to be shown again.
  auto bubble_views =
      views::ElementTrackerViews::GetInstance()
          ->GetAllMatchingViewsInAnyContext(
              TabGroupEditorBubbleView::kTabGroupEditorBubbleViewId);
  ASSERT_FALSE(bubble_views.empty());
  bubble_views[0]->GetWidget()->Close();

  hover_card_controller()->UpdateHoverCard(header_view,
                                           HoverCardUpdateType::kHover);
  EXPECT_TRUE(hover_card_controller()->IsHoverCardVisible());
}

INSTANTIATE_TEST_SUITE_P(All,
                         TabGroupHoverCardTest,
                         testing::Values(TabStripOrientation::kVertical,
                                         TabStripOrientation::kHorizontal),
                         &TabStripOrientationToString);

IN_PROC_BROWSER_TEST_P(TabStripCollectionControllerBrowserTest,
                       MoveTabFirstAndLastUnpinned) {
  AppendTab();
  AppendTab();

  auto* tab_model = browser()->GetTabStripModel();
  ASSERT_EQ(3, tab_model->count());

  auto* tab0 = tab_model->GetTabAtIndex(0);
  auto* tab1 = tab_model->GetTabAtIndex(1);
  auto* tab2 = tab_model->GetTabAtIndex(2);

  tab_strip_collection_controller()->MoveTabLast(tab0);

  // Verify the order of the tabs after tab0 is moved to the end.
  EXPECT_EQ(tab_model->GetTabAtIndex(2), tab0);
  EXPECT_EQ(tab_model->GetTabAtIndex(0), tab1);
  EXPECT_EQ(tab_model->GetTabAtIndex(1), tab2);

  tab_strip_collection_controller()->MoveTabFirst(tab0);

  // Verify the order of the tabs after tab0 is moved to the front.
  EXPECT_EQ(tab_model->GetTabAtIndex(0), tab0);
  EXPECT_EQ(tab_model->GetTabAtIndex(1), tab1);
  EXPECT_EQ(tab_model->GetTabAtIndex(2), tab2);
}

IN_PROC_BROWSER_TEST_P(TabStripCollectionControllerBrowserTest,
                       MoveTabFirstAndLastPinned) {
  AppendTab();
  AppendTab();

  auto* tab_model = browser()->GetTabStripModel();
  ASSERT_EQ(3, tab_model->count());

  tab_model->SetTabPinned(0, true);
  tab_model->SetTabPinned(1, true);

  EXPECT_TRUE(tab_model->IsTabPinned(0));
  EXPECT_TRUE(tab_model->IsTabPinned(1));
  EXPECT_FALSE(tab_model->IsTabPinned(2));

  auto* tab0 = tab_model->GetTabAtIndex(0);
  auto* tab1 = tab_model->GetTabAtIndex(1);
  auto* tab2 = tab_model->GetTabAtIndex(2);

  tab_strip_collection_controller()->MoveTabLast(tab0);

  // Verify the order of the tabs after tab0 is moved to the end of the
  // pinned tabs.
  EXPECT_EQ(tab_model->GetTabAtIndex(1), tab0);
  EXPECT_EQ(tab_model->GetTabAtIndex(0), tab1);
  EXPECT_EQ(tab_model->GetTabAtIndex(2), tab2);

  tab_strip_collection_controller()->MoveTabFirst(tab0);

  // Verify the order of the tabs after tab0 is moved to the front of the
  // pinned tabs.
  EXPECT_EQ(tab_model->GetTabAtIndex(0), tab0);
  EXPECT_EQ(tab_model->GetTabAtIndex(1), tab1);
  EXPECT_EQ(tab_model->GetTabAtIndex(2), tab2);
}

IN_PROC_BROWSER_TEST_P(TabStripCollectionControllerBrowserTest,
                       ShiftTabIntoGroup) {
  AppendTab();
  AppendTab();

  auto* tab_model = browser()->GetTabStripModel();
  ASSERT_EQ(3, tab_model->count());

  // Create a group containing the last tab.
  tab_groups::TabGroupId group_id = tab_model->AddToNewGroup({2});

  // Tab 1 is ungrouped and adjacent to Tab 2 (which is in the group).
  auto* tab1 = tab_model->GetTabAtIndex(1);
  EXPECT_FALSE(tab1->GetGroup().has_value());

  // Shift tab 1 next.
  tab_strip_collection_controller()->ShiftTabNext(tab1);

  // Verify that tab 1 is now in the group.
  EXPECT_EQ(group_id, tab1->GetGroup());
}

IN_PROC_BROWSER_TEST_P(TabStripCollectionControllerBrowserTest,
                       ShiftTabOutOfGroup) {
  AppendTab();

  auto* tab_model = browser()->GetTabStripModel();
  ASSERT_EQ(2, tab_model->count());

  // Create a group containing the first tab.
  tab_groups::TabGroupId group_id = tab_model->AddToNewGroup({0});

  // Tab 0 is in the group. Tab 1 is ungrouped.
  auto* tab0 = tab_model->GetTabAtIndex(0);
  EXPECT_EQ(group_id, tab0->GetGroup());

  // Shift tab 0 next.
  tab_strip_collection_controller()->ShiftTabNext(tab0);

  // Verify that tab 0 is no longer in the group.
  EXPECT_FALSE(tab0->GetGroup().has_value());
}

IN_PROC_BROWSER_TEST_P(TabStripCollectionControllerBrowserTest,
                       ShiftTabPastCollapsedGroup) {
  AppendTab();
  AppendTab();
  AppendTab();

  auto* tab_model = browser()->GetTabStripModel();
  ASSERT_EQ(4, tab_model->count());

  // Ungrouped (Tab 0), Grouped (Tab 1, Tab 2), Ungrouped (Tab 3)
  tab_groups::TabGroupId group_id = tab_model->AddToNewGroup({1, 2});
  TabGroup* group = tab_model->group_model()->GetTabGroup(group_id);

  // Collapse the group.
  tab_strip_collection_controller()->ToggleTabGroupCollapsedState(
      group, ToggleTabGroupCollapsedStateOrigin::kMouse);

  auto* tab0 = tab_model->GetTabAtIndex(0);
  auto* tab1 = tab_model->GetTabAtIndex(1);
  auto* tab2 = tab_model->GetTabAtIndex(2);
  auto* tab3 = tab_model->GetTabAtIndex(3);

  // Shift Tab 0 next.
  tab_strip_collection_controller()->ShiftTabNext(tab0);

  // Verify the order.
  EXPECT_EQ(tab_model->GetTabAtIndex(0), tab1);
  EXPECT_EQ(tab_model->GetTabAtIndex(1), tab2);
  EXPECT_EQ(tab_model->GetTabAtIndex(2), tab0);
  EXPECT_EQ(tab_model->GetTabAtIndex(3), tab3);

  // Verify that tab 0 is not in any group and the group remains collapsed.
  EXPECT_FALSE(tab0->GetGroup().has_value());
  EXPECT_TRUE(tab_strip_collection_controller()->IsGroupCollapsed(group_id));
}

// On macOS, accessibility announcements are dispatched directly through native
// Cocoa VoiceOver APIs (NSAccessibilityAnnouncementRequestedNotification)
// rather than Views' AnnounceTextView.
#if !BUILDFLAG(IS_MAC)
IN_PROC_BROWSER_TEST_P(TabStripCollectionControllerBrowserTest,
                       ShiftTabRelativeAnnouncesDirection) {
  AppendTab();
  TabStripModel* model = browser()->GetTabStripModel();
  ASSERT_EQ(2, model->count());

  tabs::TabInterface* tab0 = model->GetTabAtIndex(0);
  tabs::TabInterface* tab1 = model->GetTabAtIndex(1);

  auto* base_region = views::AsViewClass<BaseTabStripRegionView>(
      BrowserView::GetBrowserViewForBrowser(browser())->tab_strip_view());
  ASSERT_TRUE(base_region);
  TabStripCollectionController* controller =
      base_region->GetTabStripCollectionController();
  ASSERT_TRUE(controller);

  auto* root_view = static_cast<views::internal::RootView*>(
      BrowserView::GetBrowserViewForBrowser(browser())
          ->GetWidget()
          ->GetRootView());

  controller->ShiftTabNext(tab0);
  EXPECT_EQ(model->GetTabAtIndex(0), tab1);
  EXPECT_EQ(model->GetTabAtIndex(1), tab0);
  {
    ui::AXNodeData node_data;
    root_view->GetAnnounceViewForTesting()
        ->GetViewAccessibility()
        .GetAccessibleNodeData(&node_data);
    EXPECT_EQ(
        l10n_util::GetStringUTF16(orientation() ==
                                          TabStripOrientation::kHorizontal
                                      ? IDS_TAB_AX_ANNOUNCE_MOVED_RIGHT
                                      : IDS_TAB_AX_ANNOUNCE_MOVED_DOWN),
        node_data.GetString16Attribute(ax::mojom::StringAttribute::kName));
  }

  controller->ShiftTabPrevious(tab0);
  EXPECT_EQ(model->GetTabAtIndex(0), tab0);
  EXPECT_EQ(model->GetTabAtIndex(1), tab1);
  {
    ui::AXNodeData node_data;
    root_view->GetAnnounceViewForTesting()
        ->GetViewAccessibility()
        .GetAccessibleNodeData(&node_data);
    EXPECT_EQ(
        l10n_util::GetStringUTF16(orientation() ==
                                          TabStripOrientation::kHorizontal
                                      ? IDS_TAB_AX_ANNOUNCE_MOVED_LEFT
                                      : IDS_TAB_AX_ANNOUNCE_MOVED_UP),
        node_data.GetString16Attribute(ax::mojom::StringAttribute::kName));
  }
}
#endif  // !BUILDFLAG(IS_MAC)

class TabStripControllerFocusingVisibilityBrowserTest
    : public TabStripBrowserTestMixin<InProcessBrowserTest>,
      public testing::WithParamInterface<TabStripOrientation> {
 public:
  TabStripOrientation GetInitialOrientation() const override {
    return GetParam();
  }
  TabStripOrientation orientation() const { return GetParam(); }
  bool is_horizontal() const {
    return orientation() == TabStripOrientation::kHorizontal;
  }

  const std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures()
      override {
    auto enabled =
        TabStripBrowserTestMixin<InProcessBrowserTest>::GetEnabledFeatures();
    enabled.push_back({features::kTabGroupsFocusing, {}});
    return enabled;
  }

 private:
  std::unique_ptr<base::AutoReset<gfx::Animation::RichAnimationRenderMode>>
      animation_mode_reset_ = gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
};

// Verifies that when a tab group is focused, pinned tabs remain visible while
// unfocused groups/tabs are correctly hidden from the layout. It also ensures
// that exiting focus mode restores the visibility of all tabs.
IN_PROC_BROWSER_TEST_P(TabStripControllerFocusingVisibilityBrowserTest,
                       FocusModeHidesUnfocusedTabsPreservesPinnedTabs) {
  AppendTab();
  AppendTab();

  TabStripModel* model = browser()->GetTabStripModel();
  ASSERT_EQ(3, model->count());

  // Pin the first tab.
  model->SetTabPinned(0, true);

  // Group the second tab.
  tab_groups::TabGroupId group_id = model->AddToNewGroup({1});

  RunScheduledLayouts();

  views::View* pinned_tab_view =
      pinned_collection_node()->children()[0]->view();
  views::View* group_view = unpinned_collection_node()->children()[0]->view();
  views::View* unpinned_tab_view =
      unpinned_collection_node()->children()[1]->view();

  // Verify all are initially visible.
  EXPECT_TRUE(pinned_tab_view->GetVisible());
  EXPECT_TRUE(group_view->GetVisible());
  EXPECT_TRUE(unpinned_tab_view->GetVisible());

  // Focus the group.
  model->EnterFocusMode(group_id);
  RunScheduledLayouts();

  // Verify pinned tab remains visible and unfocused tab is hidden.
  EXPECT_TRUE(pinned_tab_view->GetVisible());
  EXPECT_TRUE(group_view->GetVisible());
  EXPECT_FALSE(unpinned_tab_view->GetVisible());

  // Unfocus the group.
  model->ExitFocusMode();
  RunScheduledLayouts();

  // Verify all are restored.
  EXPECT_TRUE(pinned_tab_view->GetVisible());
  EXPECT_TRUE(group_view->GetVisible());
  EXPECT_TRUE(unpinned_tab_view->GetVisible());
}

IN_PROC_BROWSER_TEST_P(TabStripControllerFocusingVisibilityBrowserTest,
                       FocusGroupWithSplitViewTabs) {
  // Tab 0 is the initial tab outside the group.
  AppendTab();
  AppendTab();

  TabStripModel* model = browser()->GetTabStripModel();
  ASSERT_EQ(3, model->count());

  // Add tabs 1 and 2 to a new group.
  tab_groups::TabGroupId group_id = model->AddToNewGroup({1, 2});

  // Create a split view with tabs 1 and 2.
  model->ActivateTabAt(1);
  model->AddToNewSplit({2}, split_tabs::SplitTabVisualData(),
                       split_tabs::SplitTabCreatedSource::kTabContextMenu);

  // Activate tab 0 (which is outside the group).
  model->ActivateTabAt(0);
  ASSERT_EQ(0, model->active_index());
  ASSERT_TRUE(model->IsTabSelected(0));

  // Focus the group.
  model->EnterFocusMode(group_id);
}

IN_PROC_BROWSER_TEST_P(TabStripControllerFocusingVisibilityBrowserTest,
                       GetGroupColorReturnsNulloptForFocusedGroup) {
  AppendTab();
  AppendTab();

  TabStripModel* const model = browser()->GetTabStripModel();
  ASSERT_EQ(3, model->count());
  const tab_groups::TabGroupId group_a = model->AddToNewGroup({1});
  const tab_groups::TabGroupId group_b = model->AddToNewGroup({2});
  model->ChangeTabGroupVisuals(
      group_a, tab_groups::TabGroupVisualData(
                   u"Group A", tab_groups::TabGroupColorId::kPurple));
  model->ChangeTabGroupVisuals(
      group_b, tab_groups::TabGroupVisualData(
                   u"Group B", tab_groups::TabGroupColorId::kBlue));
  RunScheduledLayouts();

  TabStripCollectionController* const controller =
      tab_strip_collection_controller();
  BrowserView* const browser_view =
      BrowserView::GetBrowserViewForBrowser(browser());
  const auto expected_group_color =
      [browser_view](tab_groups::TabGroupColorId color_id) -> SkColor {
    const ui::ColorProvider* const color_provider =
        browser_view->GetColorProvider();
    const bool frame_active =
        browser_view->GetWidget()
            ? browser_view->GetWidget()->ShouldPaintAsActive()
            : true;
    return color_provider->GetColor(
        GetTabGroupTabStripColorId(color_id, frame_active));
  };
  const tabs::TabInterface* const ungrouped_tab = model->GetTabAtIndex(0);
  const tabs::TabInterface* const tab_a = model->GetTabAtIndex(1);
  const tabs::TabInterface* const tab_b = model->GetTabAtIndex(2);
  TabCollectionNode* const node_a =
      root_node()->GetNodeForHandle(tab_a->GetHandle());
  TabCollectionNode* const node_b =
      root_node()->GetNodeForHandle(tab_b->GetHandle());
  ASSERT_NE(node_a, nullptr);
  ASSERT_NE(node_b, nullptr);
  auto* const tab_view_a = views::AsViewClass<TabView>(node_a->view());
  auto* const tab_view_b = views::AsViewClass<TabView>(node_b->view());
  ASSERT_NE(tab_view_a, nullptr);
  ASSERT_NE(tab_view_b, nullptr);

  EXPECT_EQ(controller->GetGroupColor(ungrouped_tab), std::nullopt);
  EXPECT_EQ(controller->GetGroupColor(tab_a),
            expected_group_color(tab_groups::TabGroupColorId::kPurple));
  EXPECT_EQ(controller->GetGroupColor(tab_b),
            expected_group_color(tab_groups::TabGroupColorId::kBlue));
  EXPECT_EQ(tab_view_a->tab_styling()->delegate()->GetGroupColor(),
            expected_group_color(tab_groups::TabGroupColorId::kPurple));
  EXPECT_EQ(tab_view_b->tab_styling()->delegate()->GetGroupColor(),
            expected_group_color(tab_groups::TabGroupColorId::kBlue));

  model->EnterFocusMode(group_a);
  RunScheduledLayouts();

  EXPECT_EQ(controller->GetGroupColor(tab_a), std::nullopt);
  EXPECT_EQ(tab_view_a->tab_styling()->delegate()->GetGroupColor(),
            std::nullopt);
  EXPECT_EQ(controller->GetGroupColor(tab_b),
            expected_group_color(tab_groups::TabGroupColorId::kBlue));
  EXPECT_EQ(tab_view_b->tab_styling()->delegate()->GetGroupColor(),
            expected_group_color(tab_groups::TabGroupColorId::kBlue));

  model->EnterFocusMode(group_b);
  RunScheduledLayouts();

  EXPECT_EQ(controller->GetGroupColor(tab_a),
            expected_group_color(tab_groups::TabGroupColorId::kPurple));
  EXPECT_EQ(tab_view_a->tab_styling()->delegate()->GetGroupColor(),
            expected_group_color(tab_groups::TabGroupColorId::kPurple));
  EXPECT_EQ(controller->GetGroupColor(tab_b), std::nullopt);
  EXPECT_EQ(tab_view_b->tab_styling()->delegate()->GetGroupColor(),
            std::nullopt);

  model->ExitFocusMode();
  RunScheduledLayouts();

  EXPECT_EQ(controller->GetGroupColor(tab_a),
            expected_group_color(tab_groups::TabGroupColorId::kPurple));
  EXPECT_EQ(tab_view_a->tab_styling()->delegate()->GetGroupColor(),
            expected_group_color(tab_groups::TabGroupColorId::kPurple));
  EXPECT_EQ(controller->GetGroupColor(tab_b),
            expected_group_color(tab_groups::TabGroupColorId::kBlue));
  EXPECT_EQ(tab_view_b->tab_styling()->delegate()->GetGroupColor(),
            expected_group_color(tab_groups::TabGroupColorId::kBlue));
}

INSTANTIATE_TEST_SUITE_P(All,
                         TabStripControllerFocusingVisibilityBrowserTest,
                         testing::Values(TabStripOrientation::kVertical,
                                         TabStripOrientation::kHorizontal),
                         &TabStripOrientationToString);

// Exercises the controller's focus transition state with rich animations
// enabled: it starts `FocusModeAnimations::kFocusMode` on focus changes,
// reports which group is transitioning and its live progress, disables layout
// animations for the duration, and keeps an ephemeral group in the model
// while its exit animates.
class TabStripControllerFocusTransitionBrowserTest
    : public TabStripBrowserTestMixin<InProcessBrowserTest> {
 public:
  TabStripOrientation GetInitialOrientation() const override {
    return TabStripOrientation::kVertical;
  }

  const std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures()
      override {
    auto enabled =
        TabStripBrowserTestMixin<InProcessBrowserTest>::GetEnabledFeatures();
    enabled.push_back({features::kTabGroupsFocusing, {}});
    enabled.push_back({features::kNonGroupFocus, {}});
    return enabled;
  }

 protected:
  // Setup runs without rich animations so that it settles synchronously. The
  // test under measurement enables them and drives `kFocusMode` from a
  // container whose clock only advances through `AdvanceFocusMotion()`.
  void EnableRichAnimations() {
    rich_animations_disabled_.reset();
    rich_animations_enabled_ =
        gfx::AnimationTestApi::SetRichAnimationRenderMode(
            gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
    normal_duration_mode_ =
        std::make_unique<gfx::ScopedAnimationDurationScaleMode>(
            gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
    animation_container_ = base::MakeRefCounted<gfx::AnimationContainer>();
    BrowserAnimationController::From(browser())
        ->SetAnimationContainerForTesting(FocusModeAnimations::kFocusMode,
                                          animation_container_.get());
    animation_container_test_api_ =
        std::make_unique<gfx::AnimationContainerTestApi>(
            animation_container_.get());
  }

  const BrowserAnimationController* animation_controller() {
    return BrowserAnimationController::From(browser());
  }

  bool IsFocusMotionAnimating() {
    return animation_controller()->IsAnimating(FocusModeAnimations::kFocusMode);
  }

  std::optional<double> GetFocusProgress() {
    return animation_controller()->GetCurrentValue(
        FocusModeAnimations::kFocusMode, FocusModeAnimations::kProgress);
  }

  bool IsAnyTabLayoutAnimating() {
    views::View* const unpinned_view = unpinned_collection_node()->view();
    if (static_cast<TabCollectionAnimatingLayoutManager*>(
            unpinned_view->GetLayoutManager())
            ->is_animating()) {
      return true;
    }
    for (views::View* child : unpinned_view->children()) {
      if (auto* group_view = views::AsViewClass<TabGroupView>(child);
          group_view && static_cast<TabCollectionAnimatingLayoutManager*>(
                            group_view->GetLayoutManager())
                            ->is_animating()) {
        return true;
      }
    }
    return false;
  }

  void AdvanceFocusMotion(base::TimeDelta delta) {
    animation_container_test_api_->IncrementTime(delta);
    RunScheduledLayouts();
  }

  void FinishFocusMotion() {
    AdvanceFocusMotion(animation_controller()->GetMotionDuration(
        FocusModeAnimations::kFocusMode));
    EXPECT_FALSE(IsFocusMotionAnimating());
  }

 private:
  std::unique_ptr<base::AutoReset<gfx::Animation::RichAnimationRenderMode>>
      rich_animations_disabled_ =
          gfx::AnimationTestApi::SetRichAnimationRenderMode(
              gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
  std::unique_ptr<base::AutoReset<gfx::Animation::RichAnimationRenderMode>>
      rich_animations_enabled_;
  std::unique_ptr<gfx::ScopedAnimationDurationScaleMode> normal_duration_mode_;
  scoped_refptr<gfx::AnimationContainer> animation_container_;
  std::unique_ptr<gfx::AnimationContainerTestApi> animation_container_test_api_;
};

// Entering and exiting focus mode starts the enter/exit motion, exposes the
// transitioning group while it runs, and suppresses layout animations so the
// motion is the only thing driving the strip.
IN_PROC_BROWSER_TEST_F(TabStripControllerFocusTransitionBrowserTest,
                       FocusChangeDrivesFocusMotion) {
  AppendTab();
  TabStripModel* const model = browser()->GetTabStripModel();
  const tab_groups::TabGroupId group_id = model->AddToNewGroup({1});
  model->ActivateTabAt(0);
  RunScheduledLayouts();
  TabStripCollectionController* const controller =
      tab_strip_collection_controller();
  ASSERT_FALSE(controller->GetFocusTransition().has_value());

  EnableRichAnimations();
  model->EnterFocusMode(group_id);
  RunScheduledLayouts();
  EXPECT_TRUE(IsFocusMotionAnimating());
  ASSERT_TRUE(controller->GetFocusTransition().has_value());
  EXPECT_EQ(controller->GetFocusTransition()->target_group, group_id);
  EXPECT_FALSE(controller->GetFocusTransition()->previous_group.has_value());
  EXPECT_FALSE(controller->ShouldAnimateLayout());
  EXPECT_FALSE(IsAnyTabLayoutAnimating());

  AdvanceFocusMotion(base::Milliseconds(150));
  EXPECT_TRUE(IsFocusMotionAnimating());
  EXPECT_TRUE(controller->GetFocusTransition().has_value());
  const std::optional<double> enter_progress = GetFocusProgress();
  ASSERT_TRUE(enter_progress.has_value());
  EXPECT_GT(*enter_progress, 0.0);
  EXPECT_LT(*enter_progress, 1.0);

  FinishFocusMotion();
  EXPECT_FALSE(controller->GetFocusTransition().has_value());
  EXPECT_EQ(model->GetFocusedGroup(), group_id);
  EXPECT_EQ(GetFocusProgress(), 1.0);

  model->ExitFocusMode();
  RunScheduledLayouts();
  EXPECT_TRUE(IsFocusMotionAnimating());
  // On exit the model no longer reports a focused group, so the controller is
  // the only record of which group is transitioning.
  EXPECT_FALSE(model->GetFocusedGroup().has_value());
  ASSERT_TRUE(controller->GetFocusTransition().has_value());
  EXPECT_EQ(controller->GetFocusTransition()->target_group, group_id);
  EXPECT_FALSE(controller->ShouldAnimateLayout());
  EXPECT_FALSE(IsAnyTabLayoutAnimating());

  AdvanceFocusMotion(base::Milliseconds(125));
  EXPECT_TRUE(IsFocusMotionAnimating());
  const std::optional<double> exit_progress = GetFocusProgress();
  ASSERT_TRUE(exit_progress.has_value());
  EXPECT_GT(*exit_progress, 0.0);
  EXPECT_LT(*exit_progress, 1.0);

  FinishFocusMotion();
  EXPECT_FALSE(controller->GetFocusTransition().has_value());
  EXPECT_EQ(GetFocusProgress(), 0.0);
}

// Switching focus directly from one group to another reports the group losing
// focus as the previous group for the duration of the new group's enter
// motion.
IN_PROC_BROWSER_TEST_F(TabStripControllerFocusTransitionBrowserTest,
                       DirectSwitchReportsPreviousGroup) {
  AppendTab();
  AppendTab();
  TabStripModel* const model = browser()->GetTabStripModel();
  const tab_groups::TabGroupId group_a = model->AddToNewGroup({1});
  const tab_groups::TabGroupId group_b = model->AddToNewGroup({2});
  model->EnterFocusMode(group_a);
  RunScheduledLayouts();
  TabStripCollectionController* const controller =
      tab_strip_collection_controller();

  EnableRichAnimations();
  model->EnterFocusMode(group_b);
  RunScheduledLayouts();
  EXPECT_TRUE(IsFocusMotionAnimating());
  ASSERT_TRUE(controller->GetFocusTransition().has_value());
  EXPECT_EQ(controller->GetFocusTransition()->target_group, group_b);
  EXPECT_EQ(controller->GetFocusTransition()->previous_group, group_a);

  FinishFocusMotion();
  EXPECT_FALSE(controller->GetFocusTransition().has_value());
  EXPECT_EQ(model->GetFocusedGroup(), group_b);
}

// Exiting while the enter motion is still running restarts the motion. The
// cancel that `Start()` emits for the interrupted enter must not clear the
// exit transition recorded for the same group.
IN_PROC_BROWSER_TEST_F(TabStripControllerFocusTransitionBrowserTest,
                       InterruptingMotionKeepsNewTransition) {
  AppendTab();
  TabStripModel* const model = browser()->GetTabStripModel();
  const tab_groups::TabGroupId group_id = model->AddToNewGroup({1});
  model->ActivateTabAt(0);
  RunScheduledLayouts();
  TabStripCollectionController* const controller =
      tab_strip_collection_controller();

  EnableRichAnimations();
  model->EnterFocusMode(group_id);
  AdvanceFocusMotion(base::Milliseconds(150));
  ASSERT_TRUE(IsFocusMotionAnimating());

  model->ExitFocusMode();
  RunScheduledLayouts();
  EXPECT_TRUE(IsFocusMotionAnimating());
  ASSERT_TRUE(controller->GetFocusTransition().has_value());
  EXPECT_EQ(controller->GetFocusTransition()->target_group, group_id);
  EXPECT_FALSE(controller->GetFocusTransition()->previous_group.has_value());

  FinishFocusMotion();
  EXPECT_FALSE(controller->GetFocusTransition().has_value());
  EXPECT_FALSE(model->GetFocusedGroup().has_value());
}

// A cancel that does not come from the controller restarting the motion (e.g.
// the animation controller being reset) ends the transition.
IN_PROC_BROWSER_TEST_F(TabStripControllerFocusTransitionBrowserTest,
                       ExternalCancelClearsTransition) {
  AppendTab();
  TabStripModel* const model = browser()->GetTabStripModel();
  const tab_groups::TabGroupId group_id = model->AddToNewGroup({1});
  model->ActivateTabAt(0);
  RunScheduledLayouts();
  TabStripCollectionController* const controller =
      tab_strip_collection_controller();

  EnableRichAnimations();
  model->EnterFocusMode(group_id);
  RunScheduledLayouts();
  ASSERT_TRUE(controller->GetFocusTransition().has_value());

  BrowserAnimationController::From(browser())->Clear(
      FocusModeAnimations::kFocusMode);
  EXPECT_FALSE(IsFocusMotionAnimating());
  EXPECT_FALSE(controller->GetFocusTransition().has_value());
}

// Non-group focus creates its ephemeral group in the same turn as the focus
// change and reports that group as the transition's target.
IN_PROC_BROWSER_TEST_F(TabStripControllerFocusTransitionBrowserTest,
                       EnteringNonGroupFocusReportsEphemeralGroup) {
  AppendTab();
  AppendTab();
  TabStripModel* const model = browser()->GetTabStripModel();
  model->ActivateTabAt(0);
  RunScheduledLayouts();

  EnableRichAnimations();
  const tab_groups::TabGroupId group_id = model->EnterFocusMode({1, 2});
  RunScheduledLayouts();
  EXPECT_TRUE(IsFocusMotionAnimating());
  ASSERT_TRUE(
      tab_strip_collection_controller()->GetFocusTransition().has_value());
  EXPECT_EQ(
      tab_strip_collection_controller()->GetFocusTransition()->target_group,
      group_id);

  FinishFocusMotion();
  EXPECT_FALSE(
      tab_strip_collection_controller()->GetFocusTransition().has_value());
  EXPECT_EQ(model->GetFocusedGroup(), group_id);
}

// Exiting an ephemeral group holds the model's removal lock while the exit
// motion runs, so the group stays in the model (unfocused) until the motion
// ends, and its dissolution does not start a layout animation of its own.
IN_PROC_BROWSER_TEST_F(TabStripControllerFocusTransitionBrowserTest,
                       EphemeralGroupStaysInModelWhileExitAnimates) {
  AppendTab();
  AppendTab();
  TabStripModel* const model = browser()->GetTabStripModel();
  const tab_groups::TabGroupId group_id = model->EnterFocusMode({1, 2});
  RunScheduledLayouts();
  ASSERT_TRUE(model->group_model()->ContainsTabGroup(group_id));

  EnableRichAnimations();
  model->ExitFocusMode();
  RunScheduledLayouts();
  EXPECT_TRUE(IsFocusMotionAnimating());
  EXPECT_TRUE(model->group_model()->ContainsTabGroup(group_id));
  EXPECT_FALSE(model->GetFocusedGroup().has_value());
  ASSERT_TRUE(
      tab_strip_collection_controller()->GetFocusTransition().has_value());
  EXPECT_EQ(
      tab_strip_collection_controller()->GetFocusTransition()->target_group,
      group_id);

  AdvanceFocusMotion(base::Milliseconds(125));
  EXPECT_TRUE(IsFocusMotionAnimating());
  EXPECT_TRUE(model->group_model()->ContainsTabGroup(group_id));

  FinishFocusMotion();
  EXPECT_FALSE(model->group_model()->ContainsTabGroup(group_id));
  EXPECT_FALSE(IsAnyTabLayoutAnimating());
  EXPECT_FALSE(
      tab_strip_collection_controller()->GetFocusTransition().has_value());
}

// Drag initialization is ignored while a focus-mode exit transition keeps an
// ephemeral group locked, and resumes once the transition finishes.
IN_PROC_BROWSER_TEST_F(TabStripControllerFocusTransitionBrowserTest,
                       IgnoresDragDuringEphemeralExitTransition) {
  AppendTab();
  AppendTab();
  TabStripModel* const model = browser()->GetTabStripModel();
  const tab_groups::TabGroupId group_id = model->EnterFocusMode({1});
  RunScheduledLayouts();
  ASSERT_TRUE(model->group_model()->ContainsTabGroup(group_id));

  EnableRichAnimations();
  model->ExitFocusMode();
  RunScheduledLayouts();
  ASSERT_TRUE(IsFocusMotionAnimating());
  ASSERT_TRUE(model->IsEphemeralGroupRemovalLocked(group_id));

  TabCollectionNode* const tab_node =
      root_node()->GetNodeForHandle(model->GetTabAtIndex(1)->GetHandle());
  TabCollectionNode* const group_node =
      unpinned_collection_node()->GetChildNodeOfType(
          TabCollectionNode::Type::GROUP);
  ASSERT_TRUE(tab_node);
  ASSERT_TRUE(group_node);

  TabDragHandler& drag_handler =
      tab_strip_collection_controller()->GetDragHandler();
  const ui::ListSelectionModel selection =
      model->selection_model().GetListSelectionModel();
  ui::MouseEvent press_event(ui::EventType::kMousePressed, gfx::Point(),
                             gfx::Point(), base::TimeTicks::Now(),
                             ui::EF_LEFT_MOUSE_BUTTON,
                             ui::EF_LEFT_MOUSE_BUTTON);
  ui::MouseEvent drag_event(ui::EventType::kMouseDragged, gfx::Point(),
                            gfx::Point(), base::TimeTicks::Now(),
                            ui::EF_LEFT_MOUSE_BUTTON, 0);

  drag_handler.InitializeDrag(*tab_node, selection, press_event);
  EXPECT_FALSE(drag_handler.ContinueDrag(*tab_node->view(), drag_event));
  drag_handler.InitializeDrag(*group_node, selection, press_event);
  EXPECT_FALSE(drag_handler.ContinueDrag(*group_node->view(), drag_event));

  FinishFocusMotion();
  ASSERT_FALSE(model->group_model()->ContainsTabGroup(group_id));

  TabCollectionNode* const ungrouped_tab_node =
      root_node()->GetNodeForHandle(model->GetTabAtIndex(1)->GetHandle());
  ASSERT_TRUE(ungrouped_tab_node);
  drag_handler.InitializeDrag(*ungrouped_tab_node, selection, press_event);
  EXPECT_TRUE(
      drag_handler.ContinueDrag(*ungrouped_tab_node->view(), drag_event));
  drag_handler.EndDrag(EndDragReason::kCancel);
  EXPECT_FALSE(
      drag_handler.ContinueDrag(*ungrouped_tab_node->view(), drag_event));
}

// Without rich animations the controller snaps the motion to its resting
// state: no transition is reported and an ephemeral group is removed
// synchronously on exit.
IN_PROC_BROWSER_TEST_F(TabStripControllerFocusTransitionBrowserTest,
                       ReducedMotionSnapsWithoutHoldingEphemeralGroup) {
  AppendTab();
  AppendTab();
  TabStripModel* const model = browser()->GetTabStripModel();
  TabStripCollectionController* const controller =
      tab_strip_collection_controller();

  const tab_groups::TabGroupId group_id = model->EnterFocusMode({1, 2});
  EXPECT_FALSE(IsFocusMotionAnimating());
  EXPECT_FALSE(controller->GetFocusTransition().has_value());
  EXPECT_EQ(model->GetFocusedGroup(), group_id);

  model->ExitFocusMode();
  EXPECT_FALSE(IsFocusMotionAnimating());
  EXPECT_FALSE(controller->GetFocusTransition().has_value());
  EXPECT_FALSE(model->group_model()->ContainsTabGroup(group_id));
}

IN_PROC_BROWSER_TEST_F(TabStripControllerFocusTransitionBrowserTest,
                       GetGroupColorReturnsNulloptForEphemeralFocusedGroup) {
  AppendTab();
  TabStripModel* const model = browser()->GetTabStripModel();
  TabStripCollectionController* const controller =
      tab_strip_collection_controller();
  const tabs::TabInterface* const tab = model->GetTabAtIndex(1);

  const tab_groups::TabGroupId group_id = model->EnterFocusMode({1});
  RunScheduledLayouts();
  TabCollectionNode* const tab_node =
      root_node()->GetNodeForHandle(tab->GetHandle());
  ASSERT_NE(tab_node, nullptr);
  auto* const tab_view = views::AsViewClass<TabView>(tab_node->view());
  ASSERT_NE(tab_view, nullptr);

  ASSERT_EQ(tab->GetGroup(), group_id);
  EXPECT_EQ(controller->GetGroupColor(tab), std::nullopt);
  EXPECT_EQ(tab_view->tab_styling()->delegate()->GetGroupColor(), std::nullopt);

  EnableRichAnimations();
  model->ExitFocusMode();
  AdvanceFocusMotion(base::Milliseconds(125));

  EXPECT_TRUE(IsFocusMotionAnimating());
  EXPECT_EQ(model->GetFocusedGroup(), std::nullopt);
  EXPECT_EQ(tab->GetGroup(), group_id);
  EXPECT_EQ(controller->GetGroupColor(tab), std::nullopt);
  EXPECT_EQ(tab_view->tab_styling()->delegate()->GetGroupColor(), std::nullopt);

  FinishFocusMotion();

  EXPECT_EQ(tab->GetGroup(), std::nullopt);
  EXPECT_EQ(controller->GetGroupColor(tab), std::nullopt);
  EXPECT_EQ(tab_view->tab_styling()->delegate()->GetGroupColor(), std::nullopt);
}

// Verifies the performance histograms emitted for the focus motion
// (`TabGroups.Focus.{TabStripMode}.{Enter,Exit,Switch}.*`). The motion is
// driven by a test-controlled animation container while the logger observes
// the browser widget's real compositor, so histograms are emitted exactly when
// a motion runs to completion.
class TabStripControllerFocusAnimationMetricsBrowserTest
    : public TabStripBrowserTestMixin<InProcessBrowserTest>,
      public testing::WithParamInterface<TabStripOrientation> {
 public:
  TabStripOrientation GetInitialOrientation() const override {
    return GetParam();
  }
  TabStripOrientation orientation() const { return GetParam(); }
  bool is_horizontal() const {
    return orientation() == TabStripOrientation::kHorizontal;
  }

  const std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures()
      override {
    auto enabled =
        TabStripBrowserTestMixin<InProcessBrowserTest>::GetEnabledFeatures();
    enabled.push_back({features::kTabGroupsFocusing, {}});
    return enabled;
  }

 protected:
  // Setup runs without rich animations so that it settles synchronously. The
  // test under measurement enables them and drives `kFocusMode` from a
  // container whose clock only advances through `AdvanceFocusMotion()`.
  void EnableRichAnimations() {
    rich_animations_disabled_.reset();
    rich_animations_enabled_ =
        gfx::AnimationTestApi::SetRichAnimationRenderMode(
            gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
    normal_duration_mode_ =
        std::make_unique<gfx::ScopedAnimationDurationScaleMode>(
            gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
    animation_container_ = base::MakeRefCounted<gfx::AnimationContainer>();
    BrowserAnimationController::From(browser())
        ->SetAnimationContainerForTesting(FocusModeAnimations::kFocusMode,
                                          animation_container_.get());
    animation_container_test_api_ =
        std::make_unique<gfx::AnimationContainerTestApi>(
            animation_container_.get());
  }

  const BrowserAnimationController* animation_controller() {
    return BrowserAnimationController::From(browser());
  }

  bool IsFocusMotionAnimating() {
    return animation_controller()->IsAnimating(FocusModeAnimations::kFocusMode);
  }

  void AdvanceFocusMotion(base::TimeDelta delta) {
    animation_container_test_api_->IncrementTime(delta);
    RunScheduledLayouts();
  }

  void FinishFocusMotion() {
    AdvanceFocusMotion(animation_controller()->GetMotionDuration(
        FocusModeAnimations::kFocusMode));
    EXPECT_FALSE(IsFocusMotionAnimating());
  }

  // The histogram group prefix for the orientation under test, and for the
  // other orientation (which must never receive samples).
  std::string_view group_prefix() const {
    return is_horizontal()
               ? FocusModeAnimations::kHistogramGroupPrefixHorizontal
               : FocusModeAnimations::kHistogramGroupPrefixVertical;
  }
  std::string_view other_group_prefix() const {
    return is_horizontal()
               ? FocusModeAnimations::kHistogramGroupPrefixVertical
               : FocusModeAnimations::kHistogramGroupPrefixHorizontal;
  }

  std::string FpsHistogram(std::string_view motion) const {
    return base::StrCat(
        {group_prefix(), ".", motion,
         BrowserAnimationController::kFramesPerSecondHistogramSuffix});
  }
  std::string LongestStepHistogram(std::string_view motion) const {
    return base::StrCat(
        {group_prefix(), ".", motion,
         BrowserAnimationController::kLongestFrameHistogramSuffix});
  }

  // Expects both performance histograms for `motion` to have been recorded
  // exactly `count` times under this orientation's prefix.
  void ExpectMotionRecorded(std::string_view motion, int count) {
    SCOPED_TRACE(motion);
    histogram_tester_.ExpectTotalCount(FpsHistogram(motion), count);
    histogram_tester_.ExpectTotalCount(LongestStepHistogram(motion), count);
    if (count > 0) {
      // Even when the compositor presents no frames during the test, the
      // logger counts at least one, so FPS is always strictly positive.
      EXPECT_GT(histogram_tester_.GetTotalSum(FpsHistogram(motion)), 0);
    }
  }

  // Expects that no focus animation histogram has been recorded under the
  // other orientation's prefix.
  void ExpectNothingRecordedForOtherOrientation() {
    EXPECT_TRUE(
        histogram_tester_.GetTotalCountsForPrefix(other_group_prefix()).empty())
        << "Unexpected samples under " << other_group_prefix();
  }

  base::HistogramTester histogram_tester_;

 private:
  std::unique_ptr<base::AutoReset<gfx::Animation::RichAnimationRenderMode>>
      rich_animations_disabled_ =
          gfx::AnimationTestApi::SetRichAnimationRenderMode(
              gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
  std::unique_ptr<base::AutoReset<gfx::Animation::RichAnimationRenderMode>>
      rich_animations_enabled_;
  std::unique_ptr<gfx::ScopedAnimationDurationScaleMode> normal_duration_mode_;
  scoped_refptr<gfx::AnimationContainer> animation_container_;
  std::unique_ptr<gfx::AnimationContainerTestApi> animation_container_test_api_;
};

// Entering focus mode records the `Enter` histograms once the motion
// completes, and exiting records the `Exit` histograms. Neither is attributed
// to `Switch` or to the other tab strip orientation.
IN_PROC_BROWSER_TEST_P(TabStripControllerFocusAnimationMetricsBrowserTest,
                       EnterAndExitRecordPerformanceHistograms) {
  AppendTab();
  TabStripModel* const model = browser()->GetTabStripModel();
  const tab_groups::TabGroupId group_id = model->AddToNewGroup({1});
  model->ActivateTabAt(0);
  RunScheduledLayouts();

  EnableRichAnimations();
  model->EnterFocusMode(group_id);
  RunScheduledLayouts();
  ASSERT_TRUE(IsFocusMotionAnimating());
  // Nothing is recorded until the motion completes.
  ExpectMotionRecorded("Enter", 0);

  FinishFocusMotion();
  ExpectMotionRecorded("Enter", 1);
  ExpectMotionRecorded("Exit", 0);
  ExpectMotionRecorded(FocusModeAnimations::kSwitchMotionHistogramName, 0);

  model->ExitFocusMode();
  RunScheduledLayouts();
  ASSERT_TRUE(IsFocusMotionAnimating());
  ExpectMotionRecorded("Exit", 0);

  FinishFocusMotion();
  ExpectMotionRecorded("Enter", 1);
  ExpectMotionRecorded("Exit", 1);
  ExpectMotionRecorded(FocusModeAnimations::kSwitchMotionHistogramName, 0);
  ExpectNothingRecordedForOtherOrientation();
}

// Switching focus directly from one group to another plays the enter motion
// but is recorded under `Switch`, not `Enter`. The synchronous exit reset that
// precedes the switch must not record an `Exit` sample.
IN_PROC_BROWSER_TEST_P(TabStripControllerFocusAnimationMetricsBrowserTest,
                       DirectSwitchRecordsSwitchHistograms) {
  AppendTab();
  AppendTab();
  TabStripModel* const model = browser()->GetTabStripModel();
  const tab_groups::TabGroupId group_a = model->AddToNewGroup({1});
  const tab_groups::TabGroupId group_b = model->AddToNewGroup({2});
  model->EnterFocusMode(group_a);
  RunScheduledLayouts();

  EnableRichAnimations();
  model->EnterFocusMode(group_b);
  RunScheduledLayouts();
  ASSERT_TRUE(IsFocusMotionAnimating());

  FinishFocusMotion();
  ExpectMotionRecorded(FocusModeAnimations::kSwitchMotionHistogramName, 1);
  ExpectMotionRecorded("Enter", 0);
  ExpectMotionRecorded("Exit", 0);
  ExpectNothingRecordedForOtherOrientation();
}

// A motion that is interrupted by another focus change before it completes
// is not recorded; only the motion that runs to completion is.
IN_PROC_BROWSER_TEST_P(TabStripControllerFocusAnimationMetricsBrowserTest,
                       InterruptedMotionIsNotRecorded) {
  AppendTab();
  TabStripModel* const model = browser()->GetTabStripModel();
  const tab_groups::TabGroupId group_id = model->AddToNewGroup({1});
  model->ActivateTabAt(0);
  RunScheduledLayouts();

  EnableRichAnimations();
  model->EnterFocusMode(group_id);
  AdvanceFocusMotion(base::Milliseconds(150));
  ASSERT_TRUE(IsFocusMotionAnimating());

  // Exiting mid-motion cancels the enter motion and starts the exit motion.
  model->ExitFocusMode();
  RunScheduledLayouts();
  ASSERT_TRUE(IsFocusMotionAnimating());
  ExpectMotionRecorded("Enter", 0);

  FinishFocusMotion();
  ExpectMotionRecorded("Enter", 0);
  ExpectMotionRecorded("Exit", 1);
  ExpectMotionRecorded(FocusModeAnimations::kSwitchMotionHistogramName, 0);
  ExpectNothingRecordedForOtherOrientation();
}

// Without rich animations the focus change snaps to its resting state and no
// motion is played, so no performance histograms are recorded.
IN_PROC_BROWSER_TEST_P(TabStripControllerFocusAnimationMetricsBrowserTest,
                       ReducedMotionRecordsNothing) {
  AppendTab();
  AppendTab();
  TabStripModel* const model = browser()->GetTabStripModel();
  const tab_groups::TabGroupId group_a = model->AddToNewGroup({1});
  const tab_groups::TabGroupId group_b = model->AddToNewGroup({2});
  model->ActivateTabAt(0);
  RunScheduledLayouts();

  model->EnterFocusMode(group_a);
  RunScheduledLayouts();
  model->EnterFocusMode(group_b);
  RunScheduledLayouts();
  model->ExitFocusMode();
  RunScheduledLayouts();
  EXPECT_FALSE(IsFocusMotionAnimating());

  ExpectMotionRecorded("Enter", 0);
  ExpectMotionRecorded("Exit", 0);
  ExpectMotionRecorded(FocusModeAnimations::kSwitchMotionHistogramName, 0);
  ExpectNothingRecordedForOtherOrientation();
}

INSTANTIATE_TEST_SUITE_P(All,
                         TabStripControllerFocusAnimationMetricsBrowserTest,
                         testing::Values(TabStripOrientation::kVertical,
                                         TabStripOrientation::kHorizontal),
                         &TabStripOrientationToString);

class TabStripControllerFocusFreezingBrowserTest
    : public TabStripBrowserTestMixin<InProcessBrowserTest>,
      public testing::WithParamInterface<TabStripOrientation> {
 public:
  TabStripOrientation GetInitialOrientation() const override {
    return GetParam();
  }
  TabStripOrientation orientation() const { return GetParam(); }
  bool is_horizontal() const {
    return orientation() == TabStripOrientation::kHorizontal;
  }

  const std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures()
      override {
    auto enabled =
        TabStripBrowserTestMixin<InProcessBrowserTest>::GetEnabledFeatures();
    enabled.push_back({features::kTabGroupsFocusing, {}});
    return enabled;
  }

  const tabs::TabFreezingVoteController* GetFreezingControllerAt(
      int model_index) {
    tabs::TabInterface* tab =
        browser()->GetTabStripModel()->GetTabAtIndex(model_index);
    return tabs::TabFreezingVoteController::From(tab);
  }

 private:
  std::unique_ptr<base::AutoReset<gfx::Animation::RichAnimationRenderMode>>
      animation_mode_reset_ = gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
};

IN_PROC_BROWSER_TEST_P(TabStripControllerFocusFreezingBrowserTest,
                       FocusingGroupFreezesUnfocusedTabs) {
  AppendTab();
  AppendTab();
  AppendTab();
  TabStripModel* model = browser()->GetTabStripModel();
  ASSERT_EQ(4, model->count());

  const tab_groups::TabGroupId group1 = model->AddToNewGroup({0, 1});
  model->AddToNewGroup({2});

  EXPECT_FALSE(GetFreezingControllerAt(0)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_FALSE(GetFreezingControllerAt(1)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_FALSE(GetFreezingControllerAt(2)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_FALSE(GetFreezingControllerAt(3)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));

  // Focus on group1. Unpinned tabs outside group1 should be frozen.
  model->EnterFocusMode(group1);
  EXPECT_FALSE(GetFreezingControllerAt(0)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_FALSE(GetFreezingControllerAt(1)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_TRUE(GetFreezingControllerAt(2)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_TRUE(GetFreezingControllerAt(3)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));

  // Unfocus group1. All tabs should be unfrozen.
  model->ExitFocusMode();
  EXPECT_FALSE(GetFreezingControllerAt(0)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_FALSE(GetFreezingControllerAt(1)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_FALSE(GetFreezingControllerAt(2)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_FALSE(GetFreezingControllerAt(3)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
}

IN_PROC_BROWSER_TEST_P(TabStripControllerFocusFreezingBrowserTest,
                       PinnedTabsAreNotFrozenWhenUnfocused) {
  AppendTab();
  AppendTab();
  AppendTab();
  TabStripModel* model = browser()->GetTabStripModel();
  ASSERT_EQ(4, model->count());

  model->SetTabPinned(0, true);
  const tab_groups::TabGroupId group1 = model->AddToNewGroup({1, 2});

  // Focus on group1.
  model->EnterFocusMode(group1);
  // Pinned tab (0) and focused group tabs (1, 2) should NOT be frozen.
  EXPECT_FALSE(GetFreezingControllerAt(0)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_FALSE(GetFreezingControllerAt(1)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_FALSE(GetFreezingControllerAt(2)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  // Unpinned ungrouped tab (3) should be frozen.
  EXPECT_TRUE(GetFreezingControllerAt(3)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));

  // Pin tab 3. Once pinned, it moves to index 1 and should not be frozen.
  model->SetTabPinned(3, true);
  EXPECT_FALSE(GetFreezingControllerAt(1)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));

  // Unpin the tab (now at index 1). It moves after the pinned tab at 0 (to
  // index 1) and becomes unpinned outside the focused group, so it should be
  // frozen.
  model->SetTabPinned(1, false);
  EXPECT_TRUE(GetFreezingControllerAt(1)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
}

IN_PROC_BROWSER_TEST_P(TabStripControllerFocusFreezingBrowserTest,
                       SwitchingFocusedGroupsUpdatesFreezing) {
  AppendTab();
  AppendTab();
  AppendTab();
  TabStripModel* model = browser()->GetTabStripModel();
  ASSERT_EQ(4, model->count());

  const tab_groups::TabGroupId group1 = model->AddToNewGroup({0, 1});
  const tab_groups::TabGroupId group2 = model->AddToNewGroup({2, 3});

  // Focus group1.
  model->EnterFocusMode(group1);
  EXPECT_FALSE(GetFreezingControllerAt(0)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_FALSE(GetFreezingControllerAt(1)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_TRUE(GetFreezingControllerAt(2)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_TRUE(GetFreezingControllerAt(3)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));

  // Switch focus to group2.
  model->EnterFocusMode(group2);
  EXPECT_TRUE(GetFreezingControllerAt(0)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_TRUE(GetFreezingControllerAt(1)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_FALSE(GetFreezingControllerAt(2)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_FALSE(GetFreezingControllerAt(3)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
}

IN_PROC_BROWSER_TEST_P(TabStripControllerFocusFreezingBrowserTest,
                       CollapseAndFocusFreezingVotesAreIndependent) {
  AppendTab();
  AppendTab();
  AppendTab();
  TabStripModel* model = browser()->GetTabStripModel();
  ASSERT_EQ(4, model->count());

  const tab_groups::TabGroupId group1 = model->AddToNewGroup({0, 1});
  const tab_groups::TabGroupId group2 = model->AddToNewGroup({2, 3});
  TabGroup* tab_group2 = model->group_model()->GetTabGroup(group2);

  // Collapse group2.
  tab_strip_collection_controller()->ToggleTabGroupCollapsedState(
      tab_group2, ToggleTabGroupCollapsedStateOrigin::kMouse);
  EXPECT_FALSE(GetFreezingControllerAt(0)->HasFreezingVote(
      FreezingVoteReason::kCollapsedGroup));
  EXPECT_FALSE(GetFreezingControllerAt(1)->HasFreezingVote(
      FreezingVoteReason::kCollapsedGroup));
  EXPECT_TRUE(GetFreezingControllerAt(2)->HasFreezingVote(
      FreezingVoteReason::kCollapsedGroup));
  EXPECT_TRUE(GetFreezingControllerAt(3)->HasFreezingVote(
      FreezingVoteReason::kCollapsedGroup));
  EXPECT_FALSE(GetFreezingControllerAt(2)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_FALSE(GetFreezingControllerAt(3)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));

  // Focus group1 while group2 is collapsed.
  model->EnterFocusMode(group1);
  EXPECT_FALSE(GetFreezingControllerAt(0)->HasFreezingVote());
  EXPECT_FALSE(GetFreezingControllerAt(1)->HasFreezingVote());
  // Tabs in group2 now have BOTH collapsed and unfocused freezing votes.
  EXPECT_TRUE(GetFreezingControllerAt(2)->HasFreezingVote(
      FreezingVoteReason::kCollapsedGroup));
  EXPECT_TRUE(GetFreezingControllerAt(2)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_TRUE(GetFreezingControllerAt(2)->HasFreezingVote());
  EXPECT_TRUE(GetFreezingControllerAt(3)->HasFreezingVote(
      FreezingVoteReason::kCollapsedGroup));
  EXPECT_TRUE(GetFreezingControllerAt(3)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_TRUE(GetFreezingControllerAt(3)->HasFreezingVote());

  // Unfocus group1. Unfocused votes should be released, but collapsed votes
  // remain.
  model->ExitFocusMode();
  EXPECT_TRUE(GetFreezingControllerAt(2)->HasFreezingVote(
      FreezingVoteReason::kCollapsedGroup));
  EXPECT_FALSE(GetFreezingControllerAt(2)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_TRUE(GetFreezingControllerAt(2)->HasFreezingVote());

  // Expand group2. Collapsed votes are released.
  tab_strip_collection_controller()->ToggleTabGroupCollapsedState(
      tab_group2, ToggleTabGroupCollapsedStateOrigin::kMouse);
  EXPECT_FALSE(GetFreezingControllerAt(2)->HasFreezingVote(
      FreezingVoteReason::kCollapsedGroup));
  EXPECT_FALSE(GetFreezingControllerAt(2)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_FALSE(GetFreezingControllerAt(2)->HasFreezingVote());
}

INSTANTIATE_TEST_SUITE_P(All,
                         TabStripControllerFocusFreezingBrowserTest,
                         testing::Values(TabStripOrientation::kVertical,
                                         TabStripOrientation::kHorizontal),
                         &TabStripOrientationToString);

class TabStripCollectionControllerPixelBrowserTest
    : public TabStripCollectionControllerBrowserTest {
 public:
  void SetUp() override {
    EnablePixelOutput();
    TabStripCollectionControllerBrowserTest::SetUp();
  }
};

IN_PROC_BROWSER_TEST_P(TabStripCollectionControllerPixelBrowserTest,
                       SelectTabRecordsPeakGpuMemoryUsage) {
  AppendTab();
  TabStripModel* model = browser()->GetTabStripModel();
  ASSERT_EQ(2, model->count());
  model->ActivateTabAt(0);
  ASSERT_EQ(0, model->active_index());

  base::HistogramTester histogram_tester;
  // Selecting the already-active tab should not record peak GPU memory.
  tab_strip_collection_controller()->SelectTab(
      model->GetTabAtIndex(0),
      TabStripUserGestureDetails(
          TabStripUserGestureDetails::GestureType::kMouse));
  EXPECT_EQ(0, model->active_index());

  tab_strip_collection_controller()->SelectTab(
      model->GetTabAtIndex(1),
      TabStripUserGestureDetails(
          TabStripUserGestureDetails::GestureType::kMouse));
  EXPECT_EQ(1, model->active_index());

  BrowserView::GetBrowserViewForBrowser(browser())->SchedulePaint();
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !histogram_tester
                .GetAllSamples("Memory.GPU.PeakMemoryUsage2.ChangeTab2")
                .empty();
  }));
  histogram_tester.ExpectTotalCount("Memory.GPU.PeakMemoryUsage2.ChangeTab2",
                                    1);
}

INSTANTIATE_TEST_SUITE_P(All,
                         TabStripCollectionControllerPixelBrowserTest,
                         testing::Values(TabStripOrientation::kVertical,
                                         TabStripOrientation::kHorizontal),
                         &TabStripOrientationToString);

}  // namespace
