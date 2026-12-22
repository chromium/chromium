// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/tab_strip_model_adapter_impl.h"

#include <memory>
#include <optional>

#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/converters/tab_converters.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/test/base/testing_profile.h"
#include "components/browser_apis/tab_strip/types/node_id.h"
#include "components/browser_apis/tab_strip/types/position.h"
#include "components/split_tabs/split_tab_id.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/split_tab_collection.h"
#include "components/tabs/public/split_tab_data.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_group_tab_collection.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace tabs_api {

namespace {

class WebAppConfigurableTabStripModelDelegate
    : public TestTabStripModelDelegate {
 public:
  void set_is_for_web_app(bool is_for_web_app) {
    is_for_web_app_ = is_for_web_app;
  }

  bool IsForWebApp() override { return is_for_web_app_; }

 private:
  bool is_for_web_app_ = false;
};

}  // namespace

class TabStripModelAdapterImplTest : public testing::Test {
 public:
  TabStripModelAdapterImplTest() = default;
  ~TabStripModelAdapterImplTest() override = default;

  void SetUp() override {
    model_ = std::make_unique<TabStripModel>(&delegate_, &profile_);
    adapter_ = std::make_unique<TabStripModelAdapterImpl>(model_.get(), "1");
  }

  void TearDown() override {
    adapter_.reset();
    model_.reset();
  }

  void AddTabs(int count) {
    for (int i = 0; i < count; ++i) {
      model_->AppendWebContents(
          content::WebContentsTester::CreateTestWebContents(&profile_, nullptr),
          true);
    }
  }

  Path PinnedPath() const {
    return adapter_->GetPathForCollection(model_->GetPinnedTabsCollectionHandle(
        TabStripModelAdapterImpl::PassKeyForTesting()));
  }

  Path UnpinnedPath() const {
    return adapter_->GetPathForCollection(
        model_->GetUnpinnedTabsCollectionHandle(
            TabStripModelAdapterImpl::PassKeyForTesting()));
  }

  Path GroupPath(tab_groups::TabGroupId group_id) const {
    return adapter_->GetPathForCollection(
        adapter_->GetCollectionHandleForTabGroupId(group_id));
  }

  Path SplitPath(split_tabs::SplitTabId split_id) const {
    return adapter_->GetPathForCollection(
        adapter_->GetCollectionHandleForSplitTabId(split_id));
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_enabler_;
  const tabs::TabModel::PreventFeatureInitializationForTesting prevent_;
  TestingProfile profile_;
  WebAppConfigurableTabStripModelDelegate delegate_;
  std::unique_ptr<TabStripModel> model_;
  std::unique_ptr<TabStripModelAdapterImpl> adapter_;
};

TEST_F(TabStripModelAdapterImplTest, GetPositionForAbsoluteIndex) {
  AddTabs(3);
  Position pos = adapter_->GetPositionForAbsoluteIndex(0);
  EXPECT_EQ(pos.index(), 0u);
  EXPECT_FALSE(pos.path().components().empty());

  // Test pinned collection.
  model_->SetTabPinned(0, true);
  pos = adapter_->GetPositionForAbsoluteIndex(0);
  EXPECT_EQ(pos.index(), 0u);
  EXPECT_EQ(
      pos.path().components().back(),
      NodeId::FromTabCollectionHandle(model_->GetPinnedTabsCollectionHandle(
          TabStripModelAdapterImpl::PassKeyForTesting())));

  // Test unpinned collection.
  pos = adapter_->GetPositionForAbsoluteIndex(1);
  EXPECT_EQ(pos.index(), 0u);  // First tab of unpinned collection.
  EXPECT_EQ(
      pos.path().components().back(),
      NodeId::FromTabCollectionHandle(model_->GetUnpinnedTabsCollectionHandle(
          TabStripModelAdapterImpl::PassKeyForTesting())));

  // Test tab group.
  tab_groups::TabGroupId group_id = model_->AddToNewGroup({1});
  pos = adapter_->GetPositionForAbsoluteIndex(1);
  EXPECT_EQ(pos.index(), 0u);  // First tab of group.
  EXPECT_EQ(
      pos.path().components().back(),
      NodeId::FromTabCollectionHandle(
          model_->group_model()->GetTabGroup(group_id)->GetCollectionHandle()));

  // Test last tab in unpinned.
  pos = adapter_->GetPositionForAbsoluteIndex(2);
  EXPECT_EQ(pos.index(), 1u);  // Second tab after the group in unpinned.
  EXPECT_EQ(
      pos.path().components().back(),
      NodeId::FromTabCollectionHandle(model_->GetUnpinnedTabsCollectionHandle(
          TabStripModelAdapterImpl::PassKeyForTesting())));
}

TEST_F(TabStripModelAdapterImplTest, GetPathForCollection) {
  AddTabs(1);
  tab_groups::TabGroupId group_id = model_->AddToNewGroup({0});

  tabs::TabCollectionHandle group_handle =
      model_->group_model()->GetTabGroup(group_id)->GetCollectionHandle();

  Path path = adapter_->GetPathForCollection(group_handle);
  // Path is: Window -> TabStrip -> Unpinned -> Group
  ASSERT_GE(path.components().size(), 4u);
  EXPECT_EQ(path.components()[0], NodeId::FromWindowId("1"));
  EXPECT_EQ(path.components()[1],
            NodeId::FromTabCollectionHandle(model_->Root()->GetHandle()));
  EXPECT_EQ(path.components().back(),
            NodeId::FromTabCollectionHandle(group_handle));
}

TEST_F(TabStripModelAdapterImplTest, CalculateInsertionParams) {
  AddTabs(2);
  model_->SetTabPinned(0, true);
  tab_groups::TabGroupId group_id = model_->AddToNewGroup({1});

  // Test Pinned insertion.
  Path pinned_path =
      adapter_->GetPathForCollection(model_->GetPinnedTabsCollectionHandle(
          TabStripModelAdapterImpl::PassKeyForTesting()));
  Position pinned_pos(1, pinned_path);
  InsertionParams params = adapter_->CalculateInsertionParams(pinned_pos);
  EXPECT_EQ(params.index, 1u);
  EXPECT_TRUE(params.pinned);
  EXPECT_FALSE(params.group_id.has_value());

  // Test Group insertion.
  Path group_path = adapter_->GetPathForCollection(
      model_->group_model()->GetTabGroup(group_id)->GetCollectionHandle());
  Position group_pos(0, group_path);
  params = adapter_->CalculateInsertionParams(group_pos);
  EXPECT_EQ(params.index, 0u);
  EXPECT_FALSE(params.pinned);
  ASSERT_TRUE(params.group_id.has_value());
  EXPECT_EQ(params.group_id.value(), group_id);
}

TEST_F(TabStripModelAdapterImplTest, MoveTab) {
  AddTabs(3);
  tabs::TabHandle handle0 = model_->GetTabAtIndex(0)->GetHandle();

  // Move t0 to Index 2 (unpinned)
  ASSERT_TRUE(adapter_->MoveTab(handle0, Position(2)).has_value());
  EXPECT_EQ(model_->GetIndexOfTab(handle0.Get()), 2);

  // Pin t0 by moving to pinned
  Path pinned_path =
      adapter_->GetPathForCollection(model_->GetPinnedTabsCollectionHandle(
          TabStripModelAdapterImpl::PassKeyForTesting()));
  ASSERT_TRUE(adapter_->MoveTab(handle0, Position(0, pinned_path)).has_value());
  EXPECT_TRUE(handle0.Get()->IsPinned());
  EXPECT_EQ(model_->GetIndexOfTab(handle0.Get()), 0);

  // Move t1 into a group1
  tab_groups::TabGroupId group_id = model_->AddToNewGroup({1});
  Path group_path = adapter_->GetPathForCollection(
      model_->group_model()->GetTabGroup(group_id)->GetCollectionHandle());

  // Move t2 into group1
  tabs::TabHandle handle2 = model_->GetTabAtIndex(2)->GetHandle();
  ASSERT_TRUE(adapter_->MoveTab(handle2, Position(1, group_path)).has_value());
  EXPECT_EQ(model_->GetTabGroupForTab(2), group_id);
}

TEST_F(TabStripModelAdapterImplTest, MoveCollection) {
  AddTabs(3);
  tab_groups::TabGroupId group_id = model_->AddToNewGroup({0, 1});

  tabs::TabCollectionHandle group_handle =
      model_->group_model()->GetTabGroup(group_id)->GetCollectionHandle();
  NodeId group_node = NodeId::FromTabCollectionHandle(group_handle);

  // Move group to index 1 (after t2)
  ASSERT_TRUE(adapter_->MoveCollection(group_node, Position(1)).has_value());
  // Tab order should be: [t2] [g:{t0, t1}]
  // So t2 is at index 0, and group starts at index 1.
  EXPECT_EQ(model_->GetTabGroupForTab(1), group_id);
  EXPECT_EQ(model_->GetTabGroupForTab(2), group_id);
  EXPECT_FALSE(model_->GetTabGroupForTab(0).has_value());
}

TEST_F(TabStripModelAdapterImplTest, GetCollectionHandleForSplitTabId) {
  AddTabs(2);
  split_tabs::SplitTabId split_id =
      model_->AddToNewSplit({0}, split_tabs::SplitTabVisualData(),
                            static_cast<split_tabs::SplitTabCreatedSource>(0));

  tabs::TabCollectionHandle split_handle =
      adapter_->GetCollectionHandleForSplitTabId(split_id);
  EXPECT_TRUE(split_handle.Get());
  EXPECT_EQ(split_handle.Get()->type(), tabs::TabCollection::Type::SPLIT);
  EXPECT_EQ(static_cast<const tabs::SplitTabCollection*>(split_handle.Get())
                ->GetSplitTabId(),
            split_id);
}

TEST_F(TabStripModelAdapterImplTest, GetCollectionHandleForTabGroupId) {
  AddTabs(2);
  tab_groups::TabGroupId group_id = model_->AddToNewGroup({0, 1});

  tabs::TabCollectionHandle group_handle =
      adapter_->GetCollectionHandleForTabGroupId(group_id);
  EXPECT_TRUE(group_handle.Get());
  EXPECT_EQ(group_handle.Get()->type(), tabs::TabCollection::Type::GROUP);
  EXPECT_EQ(static_cast<const tabs::TabGroupTabCollection*>(group_handle.Get())
                ->GetTabGroupId(),
            group_id);
}

TEST_F(TabStripModelAdapterImplTest, CloseTabGroup) {
  AddTabs(3);
  tab_groups::TabGroupId group_id = model_->AddToNewGroup({0, 1});
  EXPECT_EQ(model_->count(), 3);

  adapter_->CloseTabGroup(group_id);
  EXPECT_EQ(model_->count(), 1);
}

TEST_F(TabStripModelAdapterImplTest,
       MoveTabResolvesUnpinnedChildIndexWithGroups) {
  // Layout: PINNED=[p0], UNPINNED=[G1(t1, t2), G2(t3, t4), t5].
  AddTabs(6);
  model_->SetTabPinned(0, true);
  const tab_groups::TabGroupId g1 = model_->AddToNewGroup({1, 2});
  const tab_groups::TabGroupId g2 = model_->AddToNewGroup({3, 4});
  const tabs::TabHandle t5 = model_->GetTabAtIndex(5)->GetHandle();

  // Move t5 to UNPINNED child index 1 (between G1 and G2 -> model index 3).
  ASSERT_TRUE(adapter_->MoveTab(t5, Position(1, UnpinnedPath())).has_value());
  EXPECT_EQ(model_->GetIndexOfTab(t5.Get()), 3);
  EXPECT_FALSE(model_->GetTabGroupForTab(3).has_value());
  EXPECT_EQ(model_->GetTabGroupForTab(1), g1);
  EXPECT_EQ(model_->GetTabGroupForTab(2), g1);
  EXPECT_EQ(model_->GetTabGroupForTab(4), g2);
  EXPECT_EQ(model_->GetTabGroupForTab(5), g2);

  // Move t5 to UNPINNED child index 0 (before G1 -> model index 1).
  ASSERT_TRUE(adapter_->MoveTab(t5, Position(0, UnpinnedPath())).has_value());
  EXPECT_EQ(model_->GetIndexOfTab(t5.Get()), 1);
  EXPECT_FALSE(model_->GetTabGroupForTab(1).has_value());

  // Move t5 to UNPINNED child index 2 (after G2 -> model index 5).
  ASSERT_TRUE(adapter_->MoveTab(t5, Position(2, UnpinnedPath())).has_value());
  EXPECT_EQ(model_->GetIndexOfTab(t5.Get()), 5);
  EXPECT_FALSE(model_->GetTabGroupForTab(5).has_value());
}

TEST_F(TabStripModelAdapterImplTest,
       MoveTabResolvesChildIndexAroundSplitsAndRejectsSplitTarget) {
  // UNPINNED=[Split(s0, s1), t2, t3].
  AddTabs(4);
  model_->ActivateTabAt(0);
  const split_tabs::SplitTabId split_id =
      model_->AddToNewSplit({1}, split_tabs::SplitTabVisualData(),
                            static_cast<split_tabs::SplitTabCreatedSource>(0));
  const tabs::TabHandle t2 = model_->GetTabAtIndex(2)->GetHandle();
  const tabs::TabHandle t3 = model_->GetTabAtIndex(3)->GetHandle();

  // Reject moving t3 directly into the SplitTab collection.
  auto split_target_result =
      adapter_->MoveTab(t3, Position(1, SplitPath(split_id)));
  ASSERT_FALSE(split_target_result.has_value());
  EXPECT_EQ(split_target_result.error()->code,
            mojo_base::mojom::Code::kInvalidArgument);
  EXPECT_EQ(model_->GetSplitForTab(0), split_id);
  EXPECT_EQ(model_->GetSplitForTab(1), split_id);

  // Moving t3 to UNPINNED child index 1 must step past Split(s0, s1) and place
  // t3 at model index 2 (before t2) without breaking the split.
  ASSERT_TRUE(adapter_->MoveTab(t3, Position(1, UnpinnedPath())).has_value());
  EXPECT_EQ(model_->GetSplitForTab(0), split_id);
  EXPECT_EQ(model_->GetSplitForTab(1), split_id);
  EXPECT_EQ(model_->GetIndexOfTab(t3.Get()), 2);
  EXPECT_EQ(model_->GetIndexOfTab(t2.Get()), 3);

  // Group Split(s0, s1) and t3, then move t2 into GROUP child index 1 (between
  // Split and t3 -> model index 2) without breaking the split.
  const tab_groups::TabGroupId group_id = model_->AddToNewGroup({0, 1, 2});
  ASSERT_TRUE(
      adapter_->MoveTab(t2, Position(1, GroupPath(group_id))).has_value());
  EXPECT_EQ(model_->GetSplitForTab(0), split_id);
  EXPECT_EQ(model_->GetSplitForTab(1), split_id);
  EXPECT_EQ(model_->GetTabGroupForTab(2), group_id);
  EXPECT_EQ(model_->GetIndexOfTab(t2.Get()), 2);
  EXPECT_EQ(model_->GetIndexOfTab(t3.Get()), 3);

  // Out-of-range child index on PINNED must fail without mutating the tab.
  auto oob_result = adapter_->MoveTab(t3, Position(2, PinnedPath()));
  ASSERT_FALSE(oob_result.has_value());
  EXPECT_EQ(oob_result.error()->code, mojo_base::mojom::Code::kInvalidArgument);
  EXPECT_FALSE(t3.Get()->IsPinned());
  EXPECT_EQ(model_->GetTabGroupForTab(3), group_id);
}

TEST_F(TabStripModelAdapterImplTest,
       MoveGroupResolvesChildIndexAndRejectsPinnedOrNestedGroup) {
  // Layout: PINNED=[p0], UNPINNED=[G1(t1, t2), G2(t3, t4, t5), t6].
  AddTabs(7);
  model_->SetTabPinned(0, true);
  const tab_groups::TabGroupId g1 = model_->AddToNewGroup({1, 2});
  const tab_groups::TabGroupId g2 = model_->AddToNewGroup({3, 4, 5});
  const NodeId g1_node = NodeId::FromTabCollectionHandle(
      adapter_->GetCollectionHandleForTabGroupId(g1));

  // Reject moving G1 into PINNED.
  auto pinned_result =
      adapter_->MoveCollection(g1_node, Position(0, PinnedPath()));
  ASSERT_FALSE(pinned_result.has_value());
  EXPECT_EQ(pinned_result.error()->code,
            mojo_base::mojom::Code::kInvalidArgument);

  // Reject nesting G1 inside G2 or inside itself.
  auto nested_result =
      adapter_->MoveCollection(g1_node, Position(0, GroupPath(g2)));
  ASSERT_FALSE(nested_result.has_value());
  EXPECT_EQ(nested_result.error()->code,
            mojo_base::mojom::Code::kInvalidArgument);
  auto self_result =
      adapter_->MoveCollection(g1_node, Position(0, GroupPath(g1)));
  ASSERT_FALSE(self_result.has_value());
  EXPECT_EQ(self_result.error()->code,
            mojo_base::mojom::Code::kInvalidArgument);

  // Move G1 to UNPINNED child index 1 (after G2, before t6 -> indices 4, 5).
  ASSERT_TRUE(adapter_->MoveCollection(g1_node, Position(1, UnpinnedPath()))
                  .has_value());
  EXPECT_EQ(model_->GetTabGroupForTab(1), g2);
  EXPECT_EQ(model_->GetTabGroupForTab(2), g2);
  EXPECT_EQ(model_->GetTabGroupForTab(3), g2);
  EXPECT_EQ(model_->GetTabGroupForTab(4), g1);
  EXPECT_EQ(model_->GetTabGroupForTab(5), g1);
  EXPECT_FALSE(model_->GetTabGroupForTab(6).has_value());

  // Move G1 to UNPINNED child index 2 (after t6 -> indices 5, 6).
  ASSERT_TRUE(adapter_->MoveCollection(g1_node, Position(2, UnpinnedPath()))
                  .has_value());
  EXPECT_FALSE(model_->GetTabGroupForTab(4).has_value());
  EXPECT_EQ(model_->GetTabGroupForTab(5), g1);
  EXPECT_EQ(model_->GetTabGroupForTab(6), g1);
}

TEST_F(TabStripModelAdapterImplTest, MoveSplitUnderPinnedUnpinnedAndGroup) {
  // Layout: PINNED=[p0], UNPINNED=[G(t1, t2), Split(s3, s4), t5].
  AddTabs(6);
  model_->SetTabPinned(0, true);
  const tab_groups::TabGroupId group_id = model_->AddToNewGroup({1, 2});
  model_->ActivateTabAt(3);
  const split_tabs::SplitTabId split_id =
      model_->AddToNewSplit({4}, split_tabs::SplitTabVisualData(),
                            static_cast<split_tabs::SplitTabCreatedSource>(0));
  const NodeId split_node = NodeId::FromTabCollectionHandle(
      adapter_->GetCollectionHandleForSplitTabId(split_id));

  // Move Split to UNPINNED child index 0 (before G -> model indices 1, 2).
  ASSERT_TRUE(adapter_->MoveCollection(split_node, Position(0, UnpinnedPath()))
                  .has_value());
  EXPECT_EQ(model_->GetSplitForTab(1), split_id);
  EXPECT_EQ(model_->GetSplitForTab(2), split_id);
  EXPECT_FALSE(model_->GetTabGroupForTab(1).has_value());
  EXPECT_EQ(model_->GetTabGroupForTab(3), group_id);
  EXPECT_EQ(model_->GetTabGroupForTab(4), group_id);

  // Move Split into GROUP at child index 1 (between t1 and t2 -> indices 2, 3).
  ASSERT_TRUE(
      adapter_->MoveCollection(split_node, Position(1, GroupPath(group_id)))
          .has_value());
  EXPECT_EQ(model_->GetTabGroupForTab(1), group_id);
  EXPECT_EQ(model_->GetTabGroupForTab(2), group_id);
  EXPECT_EQ(model_->GetTabGroupForTab(3), group_id);
  EXPECT_EQ(model_->GetTabGroupForTab(4), group_id);
  EXPECT_EQ(model_->GetSplitForTab(2), split_id);
  EXPECT_EQ(model_->GetSplitForTab(3), split_id);

  // Move Split from GROUP into PINNED at child index 1 (after p0 -> indices 1,
  // 2).
  ASSERT_TRUE(adapter_->MoveCollection(split_node, Position(1, PinnedPath()))
                  .has_value());
  EXPECT_EQ(model_->IndexOfFirstNonPinnedTab(), 3);
  EXPECT_FALSE(model_->GetSplitForTab(0).has_value());
  EXPECT_EQ(model_->GetSplitForTab(1), split_id);
  EXPECT_EQ(model_->GetSplitForTab(2), split_id);
  EXPECT_TRUE(model_->IsTabPinned(1));
  EXPECT_TRUE(model_->IsTabPinned(2));
  EXPECT_FALSE(model_->GetTabGroupForTab(1).has_value());
  EXPECT_FALSE(model_->GetTabGroupForTab(2).has_value());

  // Move Split within PINNED to child index 0 (before p0 -> indices 0, 1).
  ASSERT_TRUE(adapter_->MoveCollection(split_node, Position(0, PinnedPath()))
                  .has_value());
  EXPECT_EQ(model_->GetSplitForTab(0), split_id);
  EXPECT_EQ(model_->GetSplitForTab(1), split_id);
  EXPECT_FALSE(model_->GetSplitForTab(2).has_value());

  // Move Split from PINNED back to UNPINNED at child index 1 (after G ->
  // indices 3, 4).
  ASSERT_TRUE(adapter_->MoveCollection(split_node, Position(1, UnpinnedPath()))
                  .has_value());
  EXPECT_EQ(model_->IndexOfFirstNonPinnedTab(), 1);
  EXPECT_EQ(model_->GetTabGroupForTab(1), group_id);
  EXPECT_EQ(model_->GetTabGroupForTab(2), group_id);
  EXPECT_EQ(model_->GetSplitForTab(3), split_id);
  EXPECT_EQ(model_->GetSplitForTab(4), split_id);
  EXPECT_FALSE(model_->IsTabPinned(3));
  EXPECT_FALSE(model_->IsTabPinned(4));
}

TEST_F(TabStripModelAdapterImplTest, MoveSplitIntoEmptyPinnedAndEmptyUnpinned) {
  AddTabs(2);
  model_->ActivateTabAt(0);
  const split_tabs::SplitTabId split_id =
      model_->AddToNewSplit({1}, split_tabs::SplitTabVisualData(),
                            static_cast<split_tabs::SplitTabCreatedSource>(0));
  const NodeId split_node = NodeId::FromTabCollectionHandle(
      adapter_->GetCollectionHandleForSplitTabId(split_id));

  // Move Split from UNPINNED into an empty PINNED collection.
  ASSERT_TRUE(adapter_->MoveCollection(split_node, Position(0, PinnedPath()))
                  .has_value());
  EXPECT_EQ(model_->IndexOfFirstNonPinnedTab(), 2);
  EXPECT_EQ(model_->GetSplitForTab(0), split_id);
  EXPECT_EQ(model_->GetSplitForTab(1), split_id);

  // Move Split from PINNED back into an empty UNPINNED collection.
  ASSERT_TRUE(adapter_->MoveCollection(split_node, Position(0, UnpinnedPath()))
                  .has_value());
  EXPECT_EQ(model_->IndexOfFirstNonPinnedTab(), 0);
  EXPECT_EQ(model_->GetSplitForTab(0), split_id);
  EXPECT_EQ(model_->GetSplitForTab(1), split_id);
}

TEST_F(TabStripModelAdapterImplTest, MoveRejectsWebAppPinnedHomeTab) {
  delegate_.set_is_for_web_app(true);
  // Layout: PINNED=[home(0), p1(1)], UNPINNED=[Split(u2, u3)].
  AddTabs(4);
  model_->SetTabPinned(0, true);
  model_->SetTabPinned(1, true);
  model_->ActivateTabAt(2);
  const split_tabs::SplitTabId split_id =
      model_->AddToNewSplit({3}, split_tabs::SplitTabVisualData(),
                            static_cast<split_tabs::SplitTabCreatedSource>(0));

  const tabs::TabHandle home = model_->GetTabAtIndex(0)->GetHandle();
  const tabs::TabHandle p1 = model_->GetTabAtIndex(1)->GetHandle();
  const NodeId split_node = NodeId::FromTabCollectionHandle(
      adapter_->GetCollectionHandleForSplitTabId(split_id));

  // Moving or unpinning the pinned home tab itself must be rejected.
  auto move_home_in_pinned = adapter_->MoveTab(home, Position(1, PinnedPath()));
  ASSERT_FALSE(move_home_in_pinned.has_value());
  EXPECT_EQ(move_home_in_pinned.error()->code,
            mojo_base::mojom::Code::kInvalidArgument);
  EXPECT_EQ(model_->GetIndexOfTab(home.Get()), 0);
  EXPECT_TRUE(model_->IsTabPinned(0));

  auto unpin_home = adapter_->MoveTab(home, Position(0, UnpinnedPath()));
  ASSERT_FALSE(unpin_home.has_value());
  EXPECT_EQ(unpin_home.error()->code, mojo_base::mojom::Code::kInvalidArgument);
  EXPECT_EQ(model_->GetIndexOfTab(home.Get()), 0);
  EXPECT_TRUE(model_->IsTabPinned(0));

  // Moving another tab or SplitTab before index 0 (across the pinned home tab)
  // must be rejected.
  auto move_before_home = adapter_->MoveTab(p1, Position(0, PinnedPath()));
  ASSERT_FALSE(move_before_home.has_value());
  EXPECT_EQ(move_before_home.error()->code,
            mojo_base::mojom::Code::kInvalidArgument);
  EXPECT_EQ(model_->GetIndexOfTab(home.Get()), 0);
  EXPECT_EQ(model_->GetIndexOfTab(p1.Get()), 1);

  auto move_split_before_home =
      adapter_->MoveCollection(split_node, Position(0, PinnedPath()));
  ASSERT_FALSE(move_split_before_home.has_value());
  EXPECT_EQ(move_split_before_home.error()->code,
            mojo_base::mojom::Code::kInvalidArgument);
  EXPECT_EQ(model_->GetIndexOfTab(home.Get()), 0);
  EXPECT_FALSE(model_->IsTabPinned(2));

  // Moving a SplitTab after the pinned home tab (PINNED child index 1) is
  // allowed and preserves the pinned home tab at index 0.
  ASSERT_TRUE(adapter_->MoveCollection(split_node, Position(1, PinnedPath()))
                  .has_value());
  EXPECT_EQ(model_->GetIndexOfTab(home.Get()), 0);
  EXPECT_EQ(model_->GetSplitForTab(1), split_id);
  EXPECT_EQ(model_->GetSplitForTab(2), split_id);
  EXPECT_EQ(model_->GetIndexOfTab(p1.Get()), 3);

  // Unpinning p1 (not the home tab) is allowed and preserves home at index 0.
  ASSERT_TRUE(adapter_->MoveTab(p1, Position(0, UnpinnedPath())).has_value());
  EXPECT_EQ(model_->GetIndexOfTab(home.Get()), 0);
  EXPECT_FALSE(p1.Get()->IsPinned());
}

TEST_F(TabStripModelAdapterImplTest,
       MoveCollectionRejectsCrossWindowAndDetachedSplitHandles) {
  AddTabs(3);
  model_->ActivateTabAt(1);
  const split_tabs::SplitTabId local_split_id =
      model_->AddToNewSplit({2}, split_tabs::SplitTabVisualData(),
                            static_cast<split_tabs::SplitTabCreatedSource>(0));
  const NodeId local_split_node = NodeId::FromTabCollectionHandle(
      adapter_->GetCollectionHandleForSplitTabId(local_split_id));

  // Create a second window's TabStripModel owning its own SplitTabCollection.
  TestTabStripModelDelegate other_delegate;
  TabStripModel other_model(&other_delegate, &profile_);
  for (int i = 0; i < 2; ++i) {
    other_model.AppendWebContents(
        content::WebContentsTester::CreateTestWebContents(&profile_, nullptr),
        true);
  }
  other_model.ActivateTabAt(0);
  const split_tabs::SplitTabId other_split_id = other_model.AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      static_cast<split_tabs::SplitTabCreatedSource>(0));
  const NodeId other_split_node = NodeId::FromTabCollectionHandle(
      other_model.GetSplitData(other_split_id)->GetCollectionHandle());

  // Cross-window split handle must return kNotFound without crashing.
  auto cross_window_result =
      adapter_->MoveCollection(other_split_node, Position(0, UnpinnedPath()));
  ASSERT_FALSE(cross_window_result.has_value());
  EXPECT_EQ(cross_window_result.error()->code,
            mojo_base::mojom::Code::kNotFound);

  // Detached split handle (still live in the process-wide handle table) must
  // also return kNotFound without crashing.
  std::unique_ptr<DetachedTabCollection> detached_split =
      model_->DetachSplitTabForInsertion(local_split_id);
  auto detached_result =
      adapter_->MoveCollection(local_split_node, Position(0, UnpinnedPath()));
  ASSERT_FALSE(detached_result.has_value());
  EXPECT_EQ(detached_result.error()->code, mojo_base::mojom::Code::kNotFound);

  other_model.CloseAllTabs();
}

TEST_F(TabStripModelAdapterImplTest, MoveTabRejectsSplitPaneTab) {
  // UNPINNED=[Split(s0, s1), u2].
  AddTabs(3);
  model_->ActivateTabAt(0);
  const split_tabs::SplitTabId split_id =
      model_->AddToNewSplit({1}, split_tabs::SplitTabVisualData(),
                            static_cast<split_tabs::SplitTabCreatedSource>(0));
  const tabs::TabHandle s0 = model_->GetTabAtIndex(0)->GetHandle();
  const tabs::TabHandle s1 = model_->GetTabAtIndex(1)->GetHandle();

  // Moving either pane of a SplitTab via MoveTab must be rejected regardless
  // of target index (no-op, adjacent reverse-split, or out-of-split).
  for (size_t target_index : {0u, 1u, 2u}) {
    auto res_s0 = adapter_->MoveTab(s0, Position(target_index, UnpinnedPath()));
    ASSERT_FALSE(res_s0.has_value());
    EXPECT_EQ(res_s0.error()->code, mojo_base::mojom::Code::kInvalidArgument);
  }
  auto res_s1 = adapter_->MoveTab(s1, Position(0, UnpinnedPath()));
  ASSERT_FALSE(res_s1.has_value());
  EXPECT_EQ(res_s1.error()->code, mojo_base::mojom::Code::kInvalidArgument);

  // Split order and membership must remain completely unchanged.
  EXPECT_EQ(model_->GetTabAtIndex(0), s0.Get());
  EXPECT_EQ(model_->GetTabAtIndex(1), s1.Get());
  EXPECT_EQ(model_->GetSplitForTab(0), split_id);
  EXPECT_EQ(model_->GetSplitForTab(1), split_id);
}

TEST_F(TabStripModelAdapterImplTest,
       MoveTabEvacuatingSoleChildGroupSkipsEmptiedGroup) {
  // UNPINNED=[G(u0), u1, u2]. Moving u0 out empties G, leaving [u1, u2];
  // child index 2 must skip G and land at the end (model index 2).
  AddTabs(3);
  const tabs::TabHandle u0 = model_->GetTabAtIndex(0)->GetHandle();
  const tabs::TabHandle u1 = model_->GetTabAtIndex(1)->GetHandle();
  const tabs::TabHandle u2 = model_->GetTabAtIndex(2)->GetHandle();
  const tab_groups::TabGroupId g = model_->AddToNewGroup({0});

  ASSERT_TRUE(adapter_->MoveTab(u0, Position(2, UnpinnedPath())).has_value());
  EXPECT_EQ(model_->GetTabAtIndex(0), u1.Get());
  EXPECT_EQ(model_->GetTabAtIndex(1), u2.Get());
  EXPECT_EQ(model_->GetTabAtIndex(2), u0.Get());
  EXPECT_FALSE(model_->group_model()->ContainsTabGroup(g));
}

TEST_F(TabStripModelAdapterImplTest,
       MovePinnedActiveTabIntoFocusedEphemeralGroupStaysFocused) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      {features::kTabGroupsFocusing, features::kNonGroupFocus}, {});

  // PINNED=[p0], UNPINNED=[u1, u2, u3].
  AddTabs(4);
  model_->SetTabPinned(0, true);
  const tabs::TabHandle p0 = model_->GetTabAtIndex(0)->GetHandle();
  const tabs::TabHandle u1 = model_->GetTabAtIndex(1)->GetHandle();
  const tabs::TabHandle u2 = model_->GetTabAtIndex(2)->GetHandle();

  const tab_groups::TabGroupId ephemeral = model_->EnterFocusMode({1, 2});
  ASSERT_TRUE(model_->IsEphemeralTabGroup(ephemeral));
  model_->ActivateTabAt(0);  // Active pinned tab stays valid in focus mode.

  const auto result = adapter_->MoveTab(p0, Position(0, GroupPath(ephemeral)));
  EXPECT_TRUE(result.has_value());
  EXPECT_EQ(model_->GetFocusedGroup(), ephemeral);
  EXPECT_TRUE(model_->group_model()->ContainsTabGroup(ephemeral));
  EXPECT_FALSE(p0.Get()->IsPinned());
  EXPECT_EQ(p0.Get()->GetGroup(), ephemeral);
  EXPECT_EQ(model_->GetTabAtIndex(0), p0.Get());
  EXPECT_EQ(model_->GetTabAtIndex(1), u1.Get());
  EXPECT_EQ(model_->GetTabAtIndex(2), u2.Get());
}

TEST_F(TabStripModelAdapterImplTest,
       MoveUnfocusedLockedEphemeralGroupReturnsInvalidArgument) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      {features::kTabGroupsFocusing, features::kNonGroupFocus}, {});

  class LockingObserver : public TabStripModelObserver {
   public:
    LockingObserver(TabStripModel* model, tab_groups::TabGroupId target)
        : model_(model), target_(target) {}

    void OnTabGroupFocusChanged(
        std::optional<tab_groups::TabGroupId> new_focused_group_id,
        std::optional<tab_groups::TabGroupId> old_focused_group_id) override {
      if (old_focused_group_id == target_) {
        lock_ = model_->TakeEphemeralGroupRemovalLock(target_);
      }
    }

    base::ScopedClosureRunner lock_;

   private:
    raw_ptr<TabStripModel> model_;
    tab_groups::TabGroupId target_;
  };

  AddTabs(3);
  const tab_groups::TabGroupId ephemeral = model_->EnterFocusMode({0, 1});
  ASSERT_TRUE(model_->IsEphemeralTabGroup(ephemeral));
  const tabs::TabCollectionHandle group_handle =
      model_->group_model()->GetTabGroup(ephemeral)->GetCollectionHandle();

  LockingObserver observer(model_.get(), ephemeral);
  model_->AddObserver(&observer);
  model_->ExitFocusMode();
  model_->RemoveObserver(&observer);
  ASSERT_TRUE(observer.lock_);
  ASSERT_EQ(model_->GetFocusedGroup(), std::nullopt);
  ASSERT_TRUE(model_->group_model()->ContainsTabGroup(ephemeral));

  const auto result = adapter_->MoveCollection(
      NodeId::FromTabCollectionHandle(group_handle), Position(1, UnpinnedPath()));
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error()->code, mojo_base::mojom::Code::kInvalidArgument);
}

}  // namespace tabs_api
