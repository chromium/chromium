// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/common/tab_collection_node.h"

#include "base/functional/bind.h"
#include "base/test/run_until.h"
#include "build/build_config.h"
#include "build/buildflag.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/tabs/features.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/views/frame/base_tab_strip_region_view.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/tabs/common/pinned_tab_container_view.h"
#include "chrome/browser/ui/views/tabs/common/root_tab_collection_node.h"
#include "chrome/browser/ui/views/tabs/common/split_tab_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_animating_layout_manager.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_collection_controller.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_view.h"
#include "chrome/browser/ui/views/tabs/common/unpinned_tab_container_view.h"
#include "chrome/browser/ui/views/tabs/shared/tab_strip_types.h"
#include "chrome/browser/ui/views/test/tab_strip_browser_test_mixin.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/split_tabs/split_tab_id.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/split_tab_data.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/controls/separator.h"
#include "ui/views/view.h"
#include "ui/views/view_tracker.h"
#include "ui/views/view_utils.h"

class TabCollectionNodeBrowserTest
    : public TabStripBrowserTestMixin<InProcessBrowserTest>,
      public testing::WithParamInterface<TabStripOrientation> {
 public:
  TabCollectionNodeBrowserTest() = default;
  ~TabCollectionNodeBrowserTest() override = default;

  TabStripOrientation GetInitialOrientation() const override {
    return GetParam();
  }
  TabStripOrientation orientation() const { return GetParam(); }
  bool is_horizontal() const {
    return orientation() == TabStripOrientation::kHorizontal;
  }

 protected:
  RootTabCollectionNode* root_node() {
    auto* base_region_view = views::AsViewClass<BaseTabStripRegionView>(
        BrowserView::GetBrowserViewForBrowser(browser())->tab_strip_view());
    return base_region_view ? base_region_view->root_node_for_testing()
                            : nullptr;
  }

  views::View* root_node_view() { return root_node()->view(); }

  views::View* parent_view() { return root_node()->view()->parent(); }

  TabStripModel* GetTabStripModel() { return browser()->GetTabStripModel(); }

  // Appends a new unpinned tab to the end of the tab strip.
  content::WebContents* AppendTab() {
    chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL), /*index=*/-1,
                     /*foreground=*/true);
    return GetTabStripModel()->GetWebContentsAt(GetTabStripModel()->count() -
                                                1);
  }

  // Inserts a new unpinned tab to the specified index in the tab strip.
  content::WebContents* InsertTab(int index) {
    chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL), /*index=*/index,
                     /*foreground=*/true);
    return GetTabStripModel()->GetWebContentsAt(index);
  }

  // Appends a new pinned tab to the end of the pinned tabs.
  content::WebContents* AppendPinnedTab() {
    chrome::AddTabAt(browser(), GURL(url::kAboutBlankURL),
                     /*index=*/-1,
                     /*foreground=*/true,
                     /*group=*/std::nullopt,
                     /*pinned=*/true);
    return GetTabStripModel()->GetWebContentsAt(
        GetTabStripModel()->IndexOfFirstNonPinnedTab() - 1);
  }

  // Appends a new tab and adds it to a new group.
  std::pair<content::WebContents*, tab_groups::TabGroupId>
  AppendTabToNewGroup() {
    content::WebContents* contents = AppendTab();
    const int index = GetTabStripModel()->GetIndexOfWebContents(contents);
    const tab_groups::TabGroupId group_id =
        GetTabStripModel()->AddToNewGroup({index});
    return {contents, group_id};
  }

  // Appends `num_tabs` new tabs and adds them to a new group.
  std::pair<std::vector<content::WebContents*>, tab_groups::TabGroupId>
  AppendTabsToNewGroup(int num_tabs) {
    std::vector<content::WebContents*> contents;
    std::vector<int> indices;
    for (int i = 0; i < num_tabs; ++i) {
      content::WebContents* wc = AppendTab();
      contents.push_back(wc);
      indices.push_back(GetTabStripModel()->GetIndexOfWebContents(wc));
    }

    const tab_groups::TabGroupId group_id =
        GetTabStripModel()->AddToNewGroup(indices);
    return {contents, group_id};
  }

  // Appends two new tabs and adds them to a new split group.
  std::pair<content::WebContents*, content::WebContents*> AppendSplitTab() {
    content::WebContents* contents1 = AppendTab();
    content::WebContents* contents2 = AppendTab();

    TabStripModel* tab_strip_model = GetTabStripModel();
    const int index1 = tab_strip_model->GetIndexOfWebContents(contents1);
    const int index2 = tab_strip_model->GetIndexOfWebContents(contents2);

    tab_strip_model->ActivateTabAt(
        index1, TabStripUserGestureDetails(
                    TabStripUserGestureDetails::GestureType::kOther));

    tab_strip_model->AddToNewSplit(
        {index2}, {}, split_tabs::SplitTabCreatedSource::kTabContextMenu);

    return {contents1, contents2};
  }

  // Appends two new pinned tabs and adds them to a new split group.
  std::pair<content::WebContents*, content::WebContents*>
  AppendPinnedSplitTab() {
    content::WebContents* contents1 = AppendPinnedTab();
    content::WebContents* contents2 = AppendPinnedTab();

    TabStripModel* tab_strip_model = GetTabStripModel();
    const int index1 = tab_strip_model->GetIndexOfWebContents(contents1);
    const int index2 = tab_strip_model->GetIndexOfWebContents(contents2);

    tab_strip_model->ActivateTabAt(
        index1, TabStripUserGestureDetails(
                    TabStripUserGestureDetails::GestureType::kOther));

    tab_strip_model->AddToNewSplit(
        {index2}, {}, split_tabs::SplitTabCreatedSource::kTabContextMenu);

    return {contents1, contents2};
  }
};

IN_PROC_BROWSER_TEST_P(TabCollectionNodeBrowserTest,
                       RootNodePopulatesWithTabs_UnpinnedTab) {
  AppendTab();

  // The root node should contain two nodes: one for pinned, one for unpinned.
  ASSERT_EQ(root_node()->children().size(), 2u);

  const auto* pinned_node = pinned_collection_node();
  ASSERT_NE(pinned_node, nullptr);

  const auto* unpinned_node = unpinned_collection_node();
  ASSERT_NE(unpinned_node, nullptr);

  // The pinned Node should be empty.
  ASSERT_EQ(pinned_node->children().size(), 0u);

  // The unpinned Node should contain two tabs (the initial one and the new
  // one).
  ASSERT_EQ(unpinned_node->children().size(), 2u);
  EXPECT_EQ(unpinned_node->children()[0]->type(), TabCollectionNode::Type::TAB);
  EXPECT_EQ(unpinned_node->children()[1]->type(), TabCollectionNode::Type::TAB);
}

IN_PROC_BROWSER_TEST_P(TabCollectionNodeBrowserTest,
                       RootNodePopulatesWithTabs_PinnedTab) {
  AppendPinnedTab();

  // The pinned Node should have one tab.
  const auto* pinned_node = pinned_collection_node();
  ASSERT_EQ(pinned_node->children().size(), 1u);
  EXPECT_EQ(pinned_node->children()[0]->type(), TabCollectionNode::Type::TAB);

  // The unpinned Node should have one tab (the initial one).
  const auto* unpinned_node = unpinned_collection_node();
  ASSERT_EQ(unpinned_node->children().size(), 1u);
  EXPECT_EQ(unpinned_node->children()[0]->type(), TabCollectionNode::Type::TAB);
}

IN_PROC_BROWSER_TEST_P(TabCollectionNodeBrowserTest,
                       RootNodePopulatesWithTabs_TabGroup) {
  AppendTabToNewGroup();

  // The pinned Node should be empty.
  const auto* pinned_node = pinned_collection_node();
  ASSERT_EQ(pinned_node->children().size(), 0u);

  // Unpinned Node -> Tab, Group
  const auto* unpinned_node = unpinned_collection_node();
  ASSERT_EQ(unpinned_node->children().size(), 2u);
  EXPECT_EQ(unpinned_node->children()[0]->type(), TabCollectionNode::Type::TAB);
  const auto& group_node = unpinned_node->children()[1];
  EXPECT_EQ(group_node->type(), TabCollectionNode::Type::GROUP);

  // Group -> Tab
  ASSERT_EQ(group_node->children().size(), 1u);
  EXPECT_EQ(group_node->children()[0]->type(), TabCollectionNode::Type::TAB);
}

IN_PROC_BROWSER_TEST_P(TabCollectionNodeBrowserTest,
                       RootNodePopulatesWithTabs_MultiTabGroup) {
  AppendTabsToNewGroup(2);

  // The pinned Node should be empty.
  const auto* pinned_node = pinned_collection_node();
  ASSERT_EQ(pinned_node->children().size(), 0u);

  // Unpinned Node -> Tab, Group
  const auto* unpinned_node = unpinned_collection_node();
  ASSERT_EQ(unpinned_node->children().size(), 2u);
  EXPECT_EQ(unpinned_node->children()[0]->type(), TabCollectionNode::Type::TAB);
  const auto& group_node = unpinned_node->children()[1];
  EXPECT_EQ(group_node->type(), TabCollectionNode::Type::GROUP);

  // Group -> Tab, Tab
  ASSERT_EQ(group_node->children().size(), 2u);
  EXPECT_EQ(group_node->children()[0]->type(), TabCollectionNode::Type::TAB);
  EXPECT_EQ(group_node->children()[1]->type(), TabCollectionNode::Type::TAB);
}

IN_PROC_BROWSER_TEST_P(TabCollectionNodeBrowserTest,
                       RootNodePopulatesWithTabs_SplitTab) {
  AppendSplitTab();

  // The pinned Node should be empty.
  const auto* pinned_node = pinned_collection_node();
  ASSERT_EQ(pinned_node->children().size(), 0u);

  // Unpinned Node -> Tab, Split
  const auto* unpinned_node = unpinned_collection_node();
  ASSERT_EQ(unpinned_node->children().size(), 2u);
  EXPECT_EQ(unpinned_node->children()[0]->type(), TabCollectionNode::Type::TAB);
  const auto& split_node = unpinned_node->children()[1];
  EXPECT_EQ(split_node->type(), TabCollectionNode::Type::SPLIT);

  // Split -> Tab, Tab
  ASSERT_EQ(split_node->children().size(), 2u);
  EXPECT_EQ(split_node->children()[0]->type(), TabCollectionNode::Type::TAB);
  EXPECT_EQ(split_node->children()[1]->type(), TabCollectionNode::Type::TAB);
}

IN_PROC_BROWSER_TEST_P(TabCollectionNodeBrowserTest,
                       RootNodePopulatesWithTabs_PinnedSplitTab) {
  AppendPinnedSplitTab();

  // Pinned Node -> Split
  const auto* pinned_node = pinned_collection_node();
  ASSERT_EQ(pinned_node->children().size(), 1u);
  const auto& split_node = pinned_node->children()[0];
  EXPECT_EQ(split_node->type(), TabCollectionNode::Type::SPLIT);

  // Split -> Tab, Tab
  const auto* unpinned_node = unpinned_collection_node();
  ASSERT_EQ(split_node->children().size(), 2u);
  EXPECT_EQ(split_node->children()[0]->type(), TabCollectionNode::Type::TAB);
  EXPECT_EQ(split_node->children()[1]->type(), TabCollectionNode::Type::TAB);

  // Unpinned Node -> Tab
  ASSERT_EQ(unpinned_node->children().size(), 1u);
  EXPECT_EQ(unpinned_node->children()[0]->type(), TabCollectionNode::Type::TAB);
}

IN_PROC_BROWSER_TEST_P(TabCollectionNodeBrowserTest,
                       RootNodePopulatesWithTabs_ViewClasses) {
  AppendPinnedTab();
  AppendTabToNewGroup();
  AppendSplitTab();

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !root_node()->children().empty(); }));

  // The root node should contain two nodes: one for pinned
  // (PinnedTabContainerView), one for unpinned
  // (UnpinnedTabContainerView).
  EXPECT_TRUE(views::IsViewClass<TabStripView>(root_node_view()));
  const auto* pinned_node = pinned_collection_node();
  EXPECT_TRUE(views::IsViewClass<PinnedTabContainerView>(pinned_node->view()));
  const auto* unpinned_node = unpinned_collection_node();
  EXPECT_TRUE(
      views::IsViewClass<UnpinnedTabContainerView>(unpinned_node->view()));

  // The pinned Node should be have one tab.
  ASSERT_EQ(pinned_node->children().size(), 1u);
  EXPECT_EQ(pinned_node->children()[0]->type(), TabCollectionNode::Type::TAB);
  EXPECT_TRUE(views::IsViewClass<TabView>(pinned_node->children()[0]->view()));

  // The unpinned Node should contain a tab, a tab group, and a split tab.
  ASSERT_EQ(unpinned_node->children().size(), 3u);
  EXPECT_EQ(unpinned_node->children()[0]->type(), TabCollectionNode::Type::TAB);
  EXPECT_TRUE(
      views::IsViewClass<TabView>(unpinned_node->children()[0]->view()));

  const auto& group_node = unpinned_node->children()[1];
  EXPECT_EQ(group_node->type(), TabCollectionNode::Type::GROUP);
  // TODO(crbug.com/442567916): Verify tab group view is created.
  ASSERT_EQ(group_node->children().size(), 1u);
  EXPECT_EQ(group_node->children()[0]->type(), TabCollectionNode::Type::TAB);
  EXPECT_TRUE(views::IsViewClass<TabView>(group_node->children()[0]->view()));

  const auto& split_node = unpinned_node->children()[2];
  EXPECT_EQ(split_node->type(), TabCollectionNode::Type::SPLIT);
  EXPECT_TRUE(views::IsViewClass<SplitTabView>(split_node->view()));
  ASSERT_EQ(split_node->children().size(), 2u);
  EXPECT_EQ(split_node->children()[0]->type(), TabCollectionNode::Type::TAB);
  EXPECT_TRUE(views::IsViewClass<TabView>(split_node->children()[0]->view()));
  EXPECT_EQ(split_node->children()[1]->type(), TabCollectionNode::Type::TAB);
  EXPECT_TRUE(views::IsViewClass<TabView>(split_node->children()[1]->view()));
}

IN_PROC_BROWSER_TEST_P(TabCollectionNodeBrowserTest,
                       RootNodePopulatesWithTabs_ViewHierarchy) {
  AppendTab();

  // The root node should contain two nodes: one for pinned, one for unpinned.
  ASSERT_EQ(root_node()->children().size(), 2u);

  // The root_node_view should have three children, the pinned and unpinned
  // views and a separator. In horizontal, it should also have the tab
  // scroll button container.
  ASSERT_EQ(root_node_view()->children().size(),
            3u + (is_horizontal() ? 1u : 0u));
  const auto pinned_node_scroll_view = root_node_view()->children()[0];
  ASSERT_TRUE(
      views::IsViewClass<views::Separator>(root_node_view()->children()[1]));
  const auto unpinned_node_scroll_view = root_node_view()->children()[2];

  // The pinned_node_scroll_view's contents should have no children.
  ASSERT_TRUE(views::IsViewClass<views::ScrollView>(pinned_node_scroll_view));
  ASSERT_EQ(views::AsViewClass<views::ScrollView>(pinned_node_scroll_view)
                ->contents()
                ->children()
                .size(),
            0u);

  // The unpinned_node_scroll_view's contents should have two children, the two
  // tab views.
  ASSERT_TRUE(views::IsViewClass<views::ScrollView>(unpinned_node_scroll_view));
  ASSERT_EQ(views::AsViewClass<views::ScrollView>(unpinned_node_scroll_view)
                ->contents()
                ->children()
                .size(),
            2u);
}

IN_PROC_BROWSER_TEST_P(TabCollectionNodeBrowserTest, GetDirectChildren) {
  AppendTab();

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !root_node()->children().empty(); }));

  // The root node should contain two nodes: one for pinned, one for unpinned.
  ASSERT_EQ(root_node()->children().size(), 2u);

  // The root_node_view should have three children, the pinned and unpinned
  // views and a separator. In horizontal, it should also have the tab
  // scroll button container.
  ASSERT_EQ(root_node_view()->children().size(),
            3u + (is_horizontal() ? 1u : 0u));
  const auto pinned_node_scroll_view = root_node_view()->children()[0];
  ASSERT_TRUE(
      views::IsViewClass<views::Separator>(root_node_view()->children()[1]));
  const auto unpinned_node_scroll_view = root_node_view()->children()[2];

  const auto& child_views = root_node()->GetDirectChildren();
  ASSERT_EQ(child_views.size(), 2u);
  EXPECT_EQ(child_views[0],
            views::AsViewClass<views::ScrollView>(pinned_node_scroll_view)
                ->contents());
  EXPECT_EQ(child_views[1],
            views::AsViewClass<views::ScrollView>(unpinned_node_scroll_view)
                ->contents());
}

IN_PROC_BROWSER_TEST_P(TabCollectionNodeBrowserTest,
                       CollectionReturnsOnlyCollectionItems) {
  AppendTab();

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !root_node()->children().empty(); }));

  // The root node should contain two nodes: one for pinned, one for unpinned.
  ASSERT_EQ(root_node()->children().size(), 2u);

  // The parent_view has non-collection children (e.g. search button, new tab
  // button, bottom container).
  ASSERT_GE(parent_view()->children().size(), 2u);

  const auto& child_views = root_node()->GetDirectChildren();
  ASSERT_EQ(child_views.size(), 2u);
  // Verify that non-collection child views of the parent view are not included
  // in GetDirectChildren.
  for (views::View* child : parent_view()->children()) {
    if (child != root_node_view()) {
      EXPECT_FALSE(std::ranges::contains(child_views, child));
    }
  }
}

IN_PROC_BROWSER_TEST_P(TabCollectionNodeBrowserTest, TabViewIsCreatedForTabs) {
  // Add an unpinned tab.
  AppendTab();
  // Add a pinned tab.
  AppendPinnedTab();

  // Wait for the root node to populate its children.
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !root_node()->children().empty(); }));

  // Verify the pinned node contains a single child.
  const auto* pinned_node = pinned_collection_node();
  ASSERT_EQ(pinned_node->children().size(), 1u);
  // Verify that child is a TabView.
  EXPECT_TRUE(views::IsViewClass<TabView>(pinned_node->children()[0]->view()));

  // Verify the unpinned node contains two children: the initial empty tab and
  // the newly appended tab.
  const auto* unpinned_node = unpinned_collection_node();
  ASSERT_EQ(unpinned_node->children().size(), 2u);
  // Verify both children are TabView instances.
  EXPECT_TRUE(
      views::IsViewClass<TabView>(unpinned_node->children()[0]->view()));
  EXPECT_TRUE(
      views::IsViewClass<TabView>(unpinned_node->children()[1]->view()));
}

IN_PROC_BROWSER_TEST_P(TabCollectionNodeBrowserTest, TabsCreatedEvent) {
  // The pinned Node should be empty.
  const auto* pinned_node = pinned_collection_node();
  ASSERT_EQ(pinned_node->children().size(), 0u);

  // The unpinned Node should have one tab (the initial one).
  const auto* unpinned_node = unpinned_collection_node();
  ASSERT_EQ(unpinned_node->children().size(), 1u);
  EXPECT_EQ(unpinned_node->children()[0]->type(), TabCollectionNode::Type::TAB);

  AppendPinnedTab();

  // The pinned Node should have one tab.
  ASSERT_EQ(pinned_node->children().size(), 1u);
  EXPECT_EQ(pinned_node->children()[0]->type(), TabCollectionNode::Type::TAB);

  AppendTab();

  // The unpinned Node should contain two tabs (the initial one and the new
  // one).
  ASSERT_EQ(unpinned_node->children().size(), 2u);
  EXPECT_EQ(unpinned_node->children()[0]->type(), TabCollectionNode::Type::TAB);
  EXPECT_EQ(unpinned_node->children()[1]->type(), TabCollectionNode::Type::TAB);

  TabCollectionNode* initial_unpinned_tab_node =
      unpinned_node->children()[0].get();
  TabCollectionNode* appended_unpinned_tab_node =
      unpinned_node->children()[1].get();

  // Insert a tab between the two unpinned tabs.
  InsertTab(2);

  // The unpinned Node should contain three tabs (the initial one, then the new
  // one added by InsertTab, then the previous one that was added by AppendTab).
  ASSERT_EQ(unpinned_node->children().size(), 3u);
  EXPECT_EQ(unpinned_node->children()[0]->type(), TabCollectionNode::Type::TAB);
  EXPECT_EQ(unpinned_node->children()[0].get(), initial_unpinned_tab_node);
  EXPECT_EQ(unpinned_node->children()[1]->type(), TabCollectionNode::Type::TAB);
  EXPECT_EQ(unpinned_node->children()[2]->type(), TabCollectionNode::Type::TAB);
  EXPECT_EQ(unpinned_node->children()[2].get(), appended_unpinned_tab_node);
}

IN_PROC_BROWSER_TEST_P(TabCollectionNodeBrowserTest, CloseTabInteraction) {
  // 1. Setup: Have three tabs unpinned.
  AppendTab();
  AppendTab();

  // Wait for the initial structure to be populated.
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !root_node()->children().empty(); }));

  // Initial structure: three tabs
  const auto* unpinned_node = unpinned_collection_node();
  ASSERT_EQ(unpinned_node->children().size(), 3u);
  EXPECT_EQ(unpinned_node->children()[0]->type(), TabCollectionNode::Type::TAB);

  // Close a tab.
  GetTabStripModel()->DetachAndDeleteWebContentsAt(1);

  // After detaching, the unpinned node should only have 2 tabs.
  ASSERT_EQ(unpinned_node->children().size(), 2u);
}

IN_PROC_BROWSER_TEST_P(TabCollectionNodeBrowserTest,
                       GetNodeForHandleFollowsSplitPinAndUnpin) {
  // Tabs: [initial, split(tab_a, tab_b)].
  AppendSplitTab();
  TabStripModel* const tab_strip_model = GetTabStripModel();
  const tabs::TabHandle tab_a = tab_strip_model->GetTabAtIndex(1)->GetHandle();
  const tabs::TabHandle tab_b = tab_strip_model->GetTabAtIndex(2)->GetHandle();
  const tabs::TabCollection::Handle split_handle =
      tab_strip_model->GetSplitData(tab_strip_model->GetSplitForTab(1).value())
          ->GetCollectionHandle();

  TabCollectionNode* const pinned_node = pinned_collection_node();
  TabCollectionNode* const unpinned_node = unpinned_collection_node();
  ASSERT_EQ(unpinned_node->children().size(), 2u);
  TabCollectionNode* split_node = unpinned_node->children()[1].get();
  ASSERT_EQ(split_node->type(), TabCollectionNode::Type::SPLIT);
  EXPECT_EQ(root_node()->GetNodeForHandle(split_handle), split_node);
  ASSERT_EQ(split_node->children().size(), 2u);
  EXPECT_EQ(root_node()->GetNodeForHandle(tab_a),
            split_node->children()[0].get());
  EXPECT_EQ(root_node()->GetNodeForHandle(tab_b),
            split_node->children()[1].get());
  EXPECT_TRUE(unpinned_node->Contains(split_handle));
  EXPECT_FALSE(pinned_node->Contains(split_handle));

  // Pinning from the context menu moves the split as a whole. Its node and its
  // tabs' nodes are recreated under the pinned container, and the handles
  // resolve to the new nodes.
  tab_strip_model->ExecuteContextMenuCommand(
      tab_a, TabStripModel::CommandTogglePinned);
  ASSERT_EQ(pinned_node->children().size(), 1u);
  ASSERT_EQ(unpinned_node->children().size(), 1u);
  split_node = pinned_node->children()[0].get();
  ASSERT_EQ(split_node->type(), TabCollectionNode::Type::SPLIT);
  EXPECT_EQ(root_node()->GetNodeForHandle(split_handle), split_node);
  ASSERT_EQ(split_node->children().size(), 2u);
  EXPECT_EQ(root_node()->GetNodeForHandle(tab_a),
            split_node->children()[0].get());
  EXPECT_EQ(root_node()->GetNodeForHandle(tab_b),
            split_node->children()[1].get());
  EXPECT_TRUE(pinned_node->Contains(split_handle));
  EXPECT_TRUE(pinned_node->Contains(tab_a));
  EXPECT_TRUE(pinned_node->Contains(tab_b));
  EXPECT_FALSE(unpinned_node->Contains(split_handle));
  EXPECT_FALSE(unpinned_node->Contains(tab_a));
  EXPECT_FALSE(unpinned_node->Contains(tab_b));

  // Unpinning moves it back to the front of the unpinned container.
  tab_strip_model->ExecuteContextMenuCommand(
      tab_a, TabStripModel::CommandTogglePinned);
  EXPECT_TRUE(pinned_node->children().empty());
  ASSERT_EQ(unpinned_node->children().size(), 2u);
  split_node = unpinned_node->children()[0].get();
  ASSERT_EQ(split_node->type(), TabCollectionNode::Type::SPLIT);
  EXPECT_EQ(root_node()->GetNodeForHandle(split_handle), split_node);
  ASSERT_EQ(split_node->children().size(), 2u);
  EXPECT_EQ(root_node()->GetNodeForHandle(tab_a),
            split_node->children()[0].get());
  EXPECT_EQ(root_node()->GetNodeForHandle(tab_b),
            split_node->children()[1].get());
  EXPECT_TRUE(unpinned_node->Contains(split_handle));
  EXPECT_FALSE(pinned_node->Contains(split_handle));
  EXPECT_FALSE(pinned_node->Contains(tab_a));
}

IN_PROC_BROWSER_TEST_P(TabCollectionNodeBrowserTest,
                       GetNodeForHandleFollowsGroupDetachAndReinsert) {
  // Tabs: [initial, group(tab_a, tab_b)].
  const tab_groups::TabGroupId group_id = AppendTabsToNewGroup(2).second;
  TabStripModel* const tab_strip_model = GetTabStripModel();
  const tabs::TabHandle tab_a = tab_strip_model->GetTabAtIndex(1)->GetHandle();
  const tabs::TabHandle tab_b = tab_strip_model->GetTabAtIndex(2)->GetHandle();
  const tabs::TabCollection::Handle group_handle =
      tab_strip_model->group_model()
          ->GetTabGroup(group_id)
          ->GetCollectionHandle();

  TabCollectionNode* const unpinned_node = unpinned_collection_node();
  ASSERT_EQ(unpinned_node->children().size(), 2u);
  TabCollectionNode* group_node = unpinned_node->children()[1].get();
  ASSERT_EQ(group_node->type(), TabCollectionNode::Type::GROUP);
  EXPECT_EQ(root_node()->GetNodeForHandle(group_handle), group_node);
  ASSERT_EQ(group_node->children().size(), 2u);
  EXPECT_EQ(root_node()->GetNodeForHandle(tab_a),
            group_node->children()[0].get());
  EXPECT_EQ(root_node()->GetNodeForHandle(tab_b),
            group_node->children()[1].get());

  // Detaching the group removes its node and its tabs' nodes, so none of the
  // handles resolve while the group is detached.
  std::unique_ptr<DetachedTabCollection> detached_group =
      tab_strip_model->DetachTabGroupForInsertion(group_id);
  ASSERT_EQ(unpinned_node->children().size(), 1u);
  EXPECT_EQ(root_node()->GetNodeForHandle(group_handle), nullptr);
  EXPECT_EQ(root_node()->GetNodeForHandle(tab_a), nullptr);
  EXPECT_EQ(root_node()->GetNodeForHandle(tab_b), nullptr);
  EXPECT_FALSE(unpinned_node->Contains(group_handle));
  EXPECT_FALSE(unpinned_node->Contains(tab_a));

  // Reinserting it creates new nodes, which the same handles now resolve to.
  tab_strip_model->InsertDetachedTabGroupAt(std::move(detached_group), 0);
  ASSERT_EQ(unpinned_node->children().size(), 2u);
  group_node = unpinned_node->children()[0].get();
  ASSERT_EQ(group_node->type(), TabCollectionNode::Type::GROUP);
  EXPECT_EQ(root_node()->GetNodeForHandle(group_handle), group_node);
  ASSERT_EQ(group_node->children().size(), 2u);
  EXPECT_EQ(root_node()->GetNodeForHandle(tab_a),
            group_node->children()[0].get());
  EXPECT_EQ(root_node()->GetNodeForHandle(tab_b),
            group_node->children()[1].get());
  EXPECT_TRUE(unpinned_node->Contains(group_handle));
  EXPECT_TRUE(group_node->Contains(tab_a));
  EXPECT_TRUE(group_node->Contains(tab_b));
}

IN_PROC_BROWSER_TEST_P(TabCollectionNodeBrowserTest,
                       GetNodeForHandleFollowsAddMoveAndRemove) {
  // Tabs: [initial, grouped_tab, pinned_tab].
  AppendTab();
  AppendTab();
  TabStripModel* const tab_strip_model = GetTabStripModel();
  const tabs::TabHandle grouped_tab =
      tab_strip_model->GetTabAtIndex(1)->GetHandle();
  const tabs::TabHandle pinned_tab =
      tab_strip_model->GetTabAtIndex(2)->GetHandle();

  // Added nodes resolve to the children of their container, and that container
  // alone contains them.
  TabCollectionNode* const unpinned_node = unpinned_collection_node();
  ASSERT_EQ(unpinned_node->children().size(), 3u);
  EXPECT_EQ(root_node()->GetNodeForHandle(grouped_tab),
            unpinned_node->children()[1].get());
  EXPECT_EQ(root_node()->GetNodeForHandle(pinned_tab),
            unpinned_node->children()[2].get());
  EXPECT_TRUE(unpinned_node->Contains(grouped_tab));
  EXPECT_TRUE(unpinned_node->Contains(unpinned_node->GetHandle()));
  EXPECT_FALSE(pinned_collection_node()->Contains(grouped_tab));
  EXPECT_EQ(root_node()->GetNodeForHandle(unpinned_node->GetHandle()),
            unpinned_node);
  EXPECT_EQ(root_node()->GetNodeForHandle(root_node()->GetHandle()),
            root_node());

  // Grouping moves the tab's node from the unpinned container into the new
  // group node.
  const tab_groups::TabGroupId group_id = tab_strip_model->AddToNewGroup({1});
  const tabs::TabCollection::Handle group_handle =
      tab_strip_model->group_model()
          ->GetTabGroup(group_id)
          ->GetCollectionHandle();
  TabCollectionNode* const group_node =
      root_node()->GetNodeForHandle(group_handle);
  ASSERT_NE(group_node, nullptr);
  EXPECT_EQ(group_node->type(), TabCollectionNode::Type::GROUP);
  ASSERT_EQ(group_node->children().size(), 1u);
  EXPECT_EQ(root_node()->GetNodeForHandle(grouped_tab),
            group_node->children()[0].get());
  EXPECT_TRUE(group_node->Contains(grouped_tab));
  EXPECT_FALSE(group_node->Contains(pinned_tab));

  // Pinning recreates the tab's node under the pinned container.
  tab_strip_model->SetTabPinned(2, true);
  TabCollectionNode* const pinned_node = pinned_collection_node();
  ASSERT_EQ(pinned_node->children().size(), 1u);
  EXPECT_EQ(root_node()->GetNodeForHandle(pinned_tab),
            pinned_node->children()[0].get());
  EXPECT_TRUE(pinned_node->Contains(pinned_tab));
  EXPECT_FALSE(unpinned_node->Contains(pinned_tab));

  // Closing a tab drops its node from the index. The pinned tab is now first.
  tab_strip_model->DetachAndDeleteWebContentsAt(0);
  EXPECT_EQ(root_node()->GetNodeForHandle(pinned_tab), nullptr);
  EXPECT_EQ(root_node()->GetNodeForHandle(grouped_tab),
            group_node->children()[0].get());

  // Closing the group's only tab removes the group with it.
  tab_strip_model->DetachAndDeleteWebContentsAt(
      tab_strip_model->GetIndexOfTab(grouped_tab.Get()));
  EXPECT_EQ(root_node()->GetNodeForHandle(grouped_tab), nullptr);
  EXPECT_EQ(root_node()->GetNodeForHandle(group_handle), nullptr);
}

IN_PROC_BROWSER_TEST_P(TabCollectionNodeBrowserTest, DetachAndReattachGroup) {
  // 1. Setup: Create an initial tab and a tab group to be detached.
  auto [contents_vector, group_id] = AppendTabsToNewGroup(2);

  // Wait for the initial structure to be populated.
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !root_node()->children().empty(); }));

  // Initial structure: [Tab, GroupA] -> children size 2
  const auto* unpinned_node = unpinned_collection_node();
  ASSERT_EQ(unpinned_node->children().size(), 2u);
  EXPECT_EQ(unpinned_node->children()[0]->type(), TabCollectionNode::Type::TAB);
  EXPECT_EQ(unpinned_node->children()[1]->type(),
            TabCollectionNode::Type::GROUP);

  // Detached GroupA node to simulate moving to another window/position.
  std::unique_ptr<DetachedTabCollection> detached_group =
      GetTabStripModel()->DetachTabGroupForInsertion(group_id);

  // After detaching, the unpinned node should only have 1 child (the initial
  // tab).
  ASSERT_EQ(unpinned_node->children().size(), 1u);

  // 3. Re-insert the detached group at index 0.
  GetTabStripModel()->InsertDetachedTabGroupAt(std::move(detached_group), 0);

  // 4. Verification: The hierarchy should now be updated: [GroupA, Tab].
  // Since the detached group was inserted at index 0, it should be the first
  // child.
  ASSERT_EQ(unpinned_node->children().size(), 2u);

  // The first child should now be the Tab Group.
  const auto& reinserted_group_node = unpinned_node->children()[0];
  EXPECT_EQ(reinserted_group_node->type(), TabCollectionNode::Type::GROUP);

  // The second child should be the original Tab.
  EXPECT_EQ(unpinned_node->children()[1]->type(), TabCollectionNode::Type::TAB);

  // Verify the group itself contains the correct number of children (2 tabs).
  ASSERT_EQ(reinserted_group_node->children().size(), 2u);
  EXPECT_EQ(reinserted_group_node->children()[0]->type(),
            TabCollectionNode::Type::TAB);
  EXPECT_EQ(reinserted_group_node->children()[1]->type(),
            TabCollectionNode::Type::TAB);
}

IN_PROC_BROWSER_TEST_P(TabCollectionNodeBrowserTest, GroupContiguousTabs) {
  // 1. Setup: Start with three unpinned tabs.
  AppendTab();  // Tab 1 (index 1)
  AppendTab();  // Tab 2 (index 2)

  // Wait for the initial structure to be populated.
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !root_node()->children().empty(); }));

  // Initial structure verification: All 3 tabs are direct children of the
  // Unpinned Container. [Tab, Tab, Tab] -> children size 3
  const auto* unpinned_node = unpinned_collection_node();
  ASSERT_EQ(unpinned_node->children().size(), 3u);
  EXPECT_EQ(unpinned_node->children()[0]->type(), TabCollectionNode::Type::TAB);
  EXPECT_EQ(unpinned_node->children()[1]->type(), TabCollectionNode::Type::TAB);
  EXPECT_EQ(unpinned_node->children()[2]->type(), TabCollectionNode::Type::TAB);

  GetTabStripModel()->AddToNewGroup({0, 1});

  // 2. Verification: The hierarchy should now be updated to [Tab, Group].
  // The two tabs are replaced by a single group node.
  ASSERT_EQ(unpinned_node->children().size(), 2u);

  // The first child is the group.
  EXPECT_EQ(unpinned_node->children()[0]->type(),
            TabCollectionNode::Type::GROUP);
  const auto& new_group_node = unpinned_node->children()[0];

  // Verify the group itself contains the correct number of children (2 tabs).
  ASSERT_EQ(new_group_node->children().size(), 2u);
  EXPECT_EQ(new_group_node->children()[0]->type(),
            TabCollectionNode::Type::TAB);
  EXPECT_EQ(new_group_node->children()[1]->type(),
            TabCollectionNode::Type::TAB);
}

IN_PROC_BROWSER_TEST_P(TabCollectionNodeBrowserTest,
                       SingleMoveWithinCollection) {
  // 1. Setup: Start with three unpinned tabs.
  AppendTab();  // Tab 1 (index 1)
  AppendTab();  // Tab 2 (index 2)

  // Wait for the initial structure to be populated.
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !root_node()->children().empty(); }));

  // Initial structure verification and saving pointers to nodes.
  const auto* unpinned_node = unpinned_collection_node();
  ASSERT_EQ(unpinned_node->children().size(), 3u);

  // A = Initial Tab (index 0)
  TabCollectionNode* tab_a_node = unpinned_node->children()[0].get();
  // B = Tab 1 (index 1)
  TabCollectionNode* tab_b_node = unpinned_node->children()[1].get();
  // C = Tab 2 (index 2)
  TabCollectionNode* tab_c_node = unpinned_node->children()[2].get();

  // Initial Order: [A, B, C]
  EXPECT_EQ(unpinned_node->children()[0].get(), tab_a_node);
  EXPECT_EQ(unpinned_node->children()[1].get(), tab_b_node);
  EXPECT_EQ(unpinned_node->children()[2].get(), tab_c_node);

  ui::ListSelectionModel selection_model;
  selection_model.AddIndexToSelection(0);
  selection_model.set_anchor(std::nullopt);
  selection_model.set_active(0);
  GetTabStripModel()->SetSelectionFromModel(selection_model);
  GetTabStripModel()->MoveSelectedTabsTo(2, std::nullopt);

  // 2. Validation: Check the final node order.
  ASSERT_EQ(unpinned_node->children().size(), 3u);

  // Expected Final Order: [B, C, A]
  // Node at index 0 is Tab B (originally index 1).
  EXPECT_EQ(unpinned_node->children()[0].get(), tab_b_node);
  EXPECT_EQ(unpinned_node->children()[0]->type(), TabCollectionNode::Type::TAB);

  // Node at index 1 is Tab C (originally index 2).
  EXPECT_EQ(unpinned_node->children()[1].get(), tab_c_node);
  EXPECT_EQ(unpinned_node->children()[1]->type(), TabCollectionNode::Type::TAB);

  // Node at index 2 is Tab A (originally index 0).
  EXPECT_EQ(unpinned_node->children()[2].get(), tab_a_node);
  EXPECT_EQ(unpinned_node->children()[2]->type(), TabCollectionNode::Type::TAB);
}

IN_PROC_BROWSER_TEST_P(TabCollectionNodeBrowserTest,
                       SingleMoveAcrossCollection) {
  // 1. Setup: Start with three unpinned tabs.
  // Tab 0: Initial tab
  // Tab 1: AppendTab() -> This is the tab we will pin.
  // Tab 2: AppendTab()
  AppendTab();
  AppendTab();

  // Wait for the initial structure to be populated.
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !root_node()->children().empty(); }));

  // Initial State Validation:
  // Pinned: 0 children.
  const auto* pinned_node = pinned_collection_node();
  ASSERT_EQ(pinned_node->children().size(), 0u);
  // Unpinned: 3 children.
  const auto* unpinned_node = unpinned_collection_node();
  ASSERT_EQ(unpinned_node->children().size(), 3u);

  // Save a pointer to the tab we intend to pin (the second one, at index 1).
  TabCollectionNode* tab_to_pin_node = unpinned_node->children()[1].get();

  // 3. Perform the Move (Pin the tab).
  // Pinning the tab at index 1 moves it from the Unpinned collection
  // (where it was at index 1) to the Pinned collection (at index 0).
  GetTabStripModel()->SetTabPinned(1, true);

  // 4. Verification: The RootTabCollectionNode should process the OnNodeMoved
  // event. We check that the Pinned container now has the expected child.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return pinned_node->children().size() == 1u; }));

  // Final State Validation:

  // Pinned Node verification:
  // Pinned: 1 child (the moved tab).
  ASSERT_EQ(pinned_node->children().size(), 1u);
  // The first child of the Pinned node must be the tab we moved.
  EXPECT_EQ(pinned_node->children()[0]->type(), TabCollectionNode::Type::TAB);

  // Unpinned Node verification:
  // Unpinned: 2 children remaining.
  ASSERT_EQ(unpinned_node->children().size(), 2u);
  // Ensure the tab is no longer a child of the Unpinned node.
  EXPECT_NE(unpinned_node->children()[0].get(), tab_to_pin_node);
  EXPECT_NE(unpinned_node->children()[1].get(), tab_to_pin_node);
}

IN_PROC_BROWSER_TEST_P(TabCollectionNodeBrowserTest,
                       PinnedContainerDragAxesUpdatesOnCollapseStateChanged) {
  if (is_horizontal()) {
    GTEST_SKIP()
        << "Vertical tab strip collapse state is not applicable in horizontal "
           "mode.";
  }
  AppendPinnedTab();

  auto* pinned_view = views::AsViewClass<PinnedTabContainerView>(
      pinned_collection_node()->view());
  ASSERT_NE(pinned_view, nullptr);

  EXPECT_EQ(pinned_view->drag_axes(), DraggedTabsContainer::DragAxes::kBoth);

  tabs::VerticalTabStripStateController::From(browser())->RequestCollapse(true);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return pinned_view->drag_axes() ==
           DraggedTabsContainer::DragAxes::kVerticalOnly;
  }));

  tabs::VerticalTabStripStateController::From(browser())->RequestCollapse(
      false);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return pinned_view->drag_axes() == DraggedTabsContainer::DragAxes::kBoth;
  }));
}

IN_PROC_BROWSER_TEST_P(TabCollectionNodeBrowserTest,
                       MoveSelectedTabsPastCollapsedGroupKeepsGroupCollapsed) {
  AppendTab();
  AppendTab();
  AppendTab();
  // Tabs 0 and 1 are ungrouped; Tabs 2 and 3 are in a collapsed group.
  const tab_groups::TabGroupId group_id =
      GetTabStripModel()->AddToNewGroup({2, 3});
  const TabGroup* group =
      GetTabStripModel()->group_model()->GetTabGroup(group_id);
  ASSERT_NE(group, nullptr);
  root_node()->GetController()->ToggleTabGroupCollapsedState(
      group, ToggleTabGroupCollapsedStateOrigin::kMouse);
  ASSERT_TRUE(root_node()->GetController()->IsGroupCollapsed(group_id));

  // Select both ungrouped tabs [0, 1] and move them past the collapsed group.
  GetTabStripModel()->ActivateTabAt(0);
  GetTabStripModel()->ExtendSelectionTo(1);
  ASSERT_TRUE(GetTabStripModel()->IsTabSelected(0));
  ASSERT_TRUE(GetTabStripModel()->IsTabSelected(1));

  GetTabStripModel()->MoveSelectedTabsTo(2, /*group=*/std::nullopt);
  EXPECT_TRUE(root_node()->GetController()->IsGroupCollapsed(group_id));
}

IN_PROC_BROWSER_TEST_P(TabCollectionNodeBrowserTest,
                       DetachedViewsAreRemovedImmediatelyWithoutAnimatingOut) {
  const gfx::AnimationTestApi::RenderModeResetter enable_rich_animations =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  const gfx::ScopedAnimationDurationScaleMode duration_scale_mode(
      gfx::ScopedAnimationDurationScaleMode::NON_ZERO_DURATION);

  AppendPinnedTab();
  content::WebContents* pinned_tab_to_detach = AppendPinnedTab();
  content::WebContents* unpinned_tab_to_detach = AppendTab();
  content::WebContents* unpinned_tab_to_close = AppendTab();
  auto [split_contents_1, split_contents_2] = AppendSplitTab();
  auto [group_to_detach_contents, group_to_detach_id] = AppendTabsToNewGroup(2);
  auto [group_tabs_contents, group_tabs_id] = AppendTabsToNewGroup(2);

  auto settle_animations = [&]() {
    BrowserView::GetBrowserViewForBrowser(browser())
        ->GetWidget()
        ->LayoutRootViewIfNecessary();
    root_node()
        ->GetController()
        ->animation_coordinator()
        .StopAllAnimationsForTesting();
    BrowserView::GetBrowserViewForBrowser(browser())
        ->GetWidget()
        ->LayoutRootViewIfNecessary();
  };
  settle_animations();
  ASSERT_FALSE(TabCollectionAnimatingLayoutManager::IsViewAnimating(
      unpinned_collection_node()->view()));
  ASSERT_FALSE(TabCollectionAnimatingLayoutManager::IsViewAnimating(
      pinned_collection_node()->view()));

  // Detaching an unpinned tab removes its TabView immediately while animating
  // sibling bounds in the unpinned container.
  {
    const int index =
        GetTabStripModel()->GetIndexOfWebContents(unpinned_tab_to_detach);
    ASSERT_NE(index, TabStripModel::kNoTab);
    views::View* tab_view =
        root_node()
            ->GetNodeForHandle(
                GetTabStripModel()->GetTabAtIndex(index)->GetHandle())
            ->view();
    ASSERT_TRUE(views::IsViewClass<TabView>(tab_view));
    views::ViewTracker tracker(tab_view);

    std::unique_ptr<tabs::TabModel> detached_tab =
        GetTabStripModel()->DetachTabAtForInsertion(index);
    EXPECT_EQ(tracker.view(), nullptr);
    EXPECT_TRUE(TabCollectionAnimatingLayoutManager::IsViewAnimating(
        unpinned_collection_node()->view()));
  }
  settle_animations();

  // Detaching a pinned tab removes its TabView immediately while animating
  // sibling bounds in the pinned container.
  {
    const int index =
        GetTabStripModel()->GetIndexOfWebContents(pinned_tab_to_detach);
    ASSERT_NE(index, TabStripModel::kNoTab);
    views::View* tab_view =
        root_node()
            ->GetNodeForHandle(
                GetTabStripModel()->GetTabAtIndex(index)->GetHandle())
            ->view();
    ASSERT_TRUE(views::IsViewClass<TabView>(tab_view));
    views::ViewTracker tracker(tab_view);

    std::unique_ptr<tabs::TabModel> detached_tab =
        GetTabStripModel()->DetachTabAtForInsertion(index);
    EXPECT_EQ(tracker.view(), nullptr);
    EXPECT_TRUE(TabCollectionAnimatingLayoutManager::IsViewAnimating(
        pinned_collection_node()->view()));
  }
  settle_animations();

  // Detaching a split tab removes its SplitTabView immediately while animating
  // sibling bounds in the unpinned container.
  {
    const int index =
        GetTabStripModel()->GetIndexOfWebContents(split_contents_1);
    ASSERT_NE(index, TabStripModel::kNoTab);
    tabs::TabInterface* split_tab = GetTabStripModel()->GetTabAtIndex(index);
    ASSERT_TRUE(split_tab->GetSplit().has_value());
    const split_tabs::SplitTabId split_id = split_tab->GetSplit().value();
    TabCollectionNode* split_node =
        root_node()->GetParentNodeForHandle(split_tab->GetHandle());
    ASSERT_NE(split_node, nullptr);
    ASSERT_EQ(split_node->type(), TabCollectionNode::Type::SPLIT);
    views::View* split_view = split_node->view();
    ASSERT_TRUE(views::IsViewClass<SplitTabView>(split_view));
    views::ViewTracker tracker(split_view);

    std::unique_ptr<DetachedTabCollection> detached_split =
        GetTabStripModel()->DetachSplitTabForInsertion(split_id);
    EXPECT_EQ(tracker.view(), nullptr);
    EXPECT_TRUE(TabCollectionAnimatingLayoutManager::IsViewAnimating(
        unpinned_collection_node()->view()));
  }
  settle_animations();

  // Detaching a tab group removes its TabGroupView immediately while animating
  // sibling bounds in the unpinned container.
  {
    const TabGroup* group =
        GetTabStripModel()->group_model()->GetTabGroup(group_to_detach_id);
    ASSERT_NE(group, nullptr);
    views::View* group_view =
        root_node()->GetNodeForHandle(group->GetCollectionHandle())->view();
    ASSERT_TRUE(views::IsViewClass<TabGroupView>(group_view));
    views::ViewTracker tracker(group_view);

    std::unique_ptr<DetachedTabCollection> detached_group =
        GetTabStripModel()->DetachTabGroupForInsertion(group_to_detach_id);
    EXPECT_EQ(tracker.view(), nullptr);
    EXPECT_TRUE(TabCollectionAnimatingLayoutManager::IsViewAnimating(
        unpinned_collection_node()->view()));
  }
  settle_animations();

  // Detaching a tab from a multi-tab group removes its TabView immediately
  // while keeping the TabGroupView and animating its bounds.
  {
    const TabGroup* group =
        GetTabStripModel()->group_model()->GetTabGroup(group_tabs_id);
    ASSERT_NE(group, nullptr);
    views::View* group_view =
        root_node()->GetNodeForHandle(group->GetCollectionHandle())->view();
    ASSERT_TRUE(views::IsViewClass<TabGroupView>(group_view));
    views::ViewTracker group_tracker(group_view);

    const int first_index =
        GetTabStripModel()->GetIndexOfWebContents(group_tabs_contents[0]);
    ASSERT_NE(first_index, TabStripModel::kNoTab);
    views::View* first_tab_view =
        root_node()
            ->GetNodeForHandle(
                GetTabStripModel()->GetTabAtIndex(first_index)->GetHandle())
            ->view();
    ASSERT_TRUE(views::IsViewClass<TabView>(first_tab_view));
    views::ViewTracker first_tab_tracker(first_tab_view);

    std::unique_ptr<tabs::TabModel> detached_first_tab =
        GetTabStripModel()->DetachTabAtForInsertion(first_index);
    EXPECT_EQ(first_tab_tracker.view(), nullptr);
    EXPECT_NE(group_tracker.view(), nullptr);
    EXPECT_TRUE(
        TabCollectionAnimatingLayoutManager::IsViewAnimating(group_view));
    EXPECT_TRUE(TabCollectionAnimatingLayoutManager::IsViewAnimating(
        unpinned_collection_node()->view()));
  }
  settle_animations();

  // Control case: closing an unpinned tab still animates its TabView out
  // asynchronously instead of destroying it immediately.
  {
    const int index =
        GetTabStripModel()->GetIndexOfWebContents(unpinned_tab_to_close);
    ASSERT_NE(index, TabStripModel::kNoTab);
    views::View* tab_view =
        root_node()
            ->GetNodeForHandle(
                GetTabStripModel()->GetTabAtIndex(index)->GetHandle())
            ->view();
    ASSERT_TRUE(views::IsViewClass<TabView>(tab_view));
    views::ViewTracker tracker(tab_view);

    GetTabStripModel()->CloseWebContentsAt(index, TabCloseTypes::CLOSE_NONE);
    EXPECT_NE(tracker.view(), nullptr);
    EXPECT_TRUE(TabCollectionAnimatingLayoutManager::IsViewAnimating(
        unpinned_collection_node()->view()));

    settle_animations();
    EXPECT_EQ(tracker.view(), nullptr);
  }
}

IN_PROC_BROWSER_TEST_P(TabCollectionNodeBrowserTest,
                       CloseAllTabsCanceledRestoresStateAndAnimations) {
  const gfx::AnimationTestApi::RenderModeResetter enable_rich_animations =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
  const gfx::ScopedAnimationDurationScaleMode duration_scale_mode(
      gfx::ScopedAnimationDurationScaleMode::NON_ZERO_DURATION);

  content::WebContents* tab_to_close = AppendTab();
  AppendTab();
  BrowserView::GetBrowserViewForBrowser(browser())
      ->GetWidget()
      ->LayoutRootViewIfNecessary();
  TabStripCollectionController* controller = root_node()->GetController();
  controller->animation_coordinator().StopAllAnimationsForTesting();
  BrowserView::GetBrowserViewForBrowser(browser())
      ->GetWidget()
      ->LayoutRootViewIfNecessary();

  auto* observer = static_cast<TabStripModelObserver*>(root_node());
  observer->WillCloseAllTabs(GetTabStripModel());
  EXPECT_TRUE(controller->IsClosingAllTabs());
  EXPECT_TRUE(controller->ShouldSuppressLayout());
  EXPECT_TRUE(controller->ShouldSuppressZOrderUpdates());
  EXPECT_FALSE(controller->ShouldAnimateLayout());

  const int close_index =
      GetTabStripModel()->GetIndexOfWebContents(tab_to_close);
  ASSERT_NE(close_index, TabStripModel::kNoTab);
  views::View* tab_view =
      root_node()
          ->GetNodeForHandle(
              GetTabStripModel()->GetTabAtIndex(close_index)->GetHandle())
          ->view();
  views::ViewTracker tracker(tab_view);
  GetTabStripModel()->CloseWebContentsAt(close_index,
                                         TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(tracker.view(), nullptr);
  EXPECT_FALSE(TabCollectionAnimatingLayoutManager::IsViewAnimating(
      unpinned_collection_node()->view()));

  observer->CloseAllTabsStopped(GetTabStripModel(),
                                TabStripModelObserver::kCloseAllCanceled);
  EXPECT_FALSE(controller->IsClosingAllTabs());
  EXPECT_FALSE(controller->ShouldSuppressLayout());
  EXPECT_FALSE(controller->ShouldSuppressZOrderUpdates());

  // Adding a tab after close-all is canceled still animates normally.
  AppendTab();
  EXPECT_TRUE(TabCollectionAnimatingLayoutManager::IsViewAnimating(
      unpinned_collection_node()->view()));
}

INSTANTIATE_TEST_SUITE_P(All,
                         TabCollectionNodeBrowserTest,
                         testing::Values(TabStripOrientation::kVertical,
                                         TabStripOrientation::kHorizontal),
                         &TabStripOrientationToString);
