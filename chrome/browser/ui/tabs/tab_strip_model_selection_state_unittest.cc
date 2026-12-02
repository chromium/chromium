// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/tab_strip_model_selection_state.h"

#include <memory>
#include <unordered_set>

#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace tabs {

class TabStripModelSelectionStateTest : public testing::Test {
 public:
  void SetUp() override {
    tab1_ = std::make_unique<MockTabInterface>();
    tab2_ = std::make_unique<MockTabInterface>();
    tab3_ = std::make_unique<MockTabInterface>();
  }

 protected:
  std::unique_ptr<MockTabInterface> tab1_;
  std::unique_ptr<MockTabInterface> tab2_;
  std::unique_ptr<MockTabInterface> tab3_;
};

TEST_F(TabStripModelSelectionStateTest, InitialState) {
  TabStripModelSelectionState selection_state({}, nullptr, nullptr);
  EXPECT_TRUE(selection_state.selected_tabs().empty());
  EXPECT_EQ(nullptr, selection_state.active_tab());
  EXPECT_EQ(nullptr, selection_state.anchor_tab());
  EXPECT_TRUE(selection_state.Valid());
}

TEST_F(TabStripModelSelectionStateTest, Constructor) {
  std::unordered_set<raw_ptr<TabInterface>> selected_tabs = {tab1_.get(),
                                                             tab2_.get()};
  TabStripModelSelectionState selection_state(selected_tabs, tab1_.get(),
                                              tab2_.get());
  EXPECT_EQ(2u, selection_state.selected_tabs().size());
  EXPECT_TRUE(selection_state.IsSelected(tab1_.get()));
  EXPECT_TRUE(selection_state.IsSelected(tab2_.get()));
  EXPECT_EQ(tab1_.get(), selection_state.active_tab());
  EXPECT_EQ(tab2_.get(), selection_state.anchor_tab());
  EXPECT_TRUE(selection_state.Valid());
}

TEST_F(TabStripModelSelectionStateTest, IsSelected) {
  std::unordered_set<raw_ptr<TabInterface>> selected_tabs = {tab1_.get()};
  TabStripModelSelectionState selection_state(selected_tabs, tab1_.get(),
                                              tab1_.get());
  EXPECT_TRUE(selection_state.IsSelected(tab1_.get()));
  EXPECT_FALSE(selection_state.IsSelected(tab2_.get()));
}

TEST_F(TabStripModelSelectionStateTest, AddAndRemoveTabFromSelection) {
  TabStripModelSelectionState selection_state({tab1_.get()}, tab1_.get(),
                                              tab1_.get());
  EXPECT_TRUE(selection_state.IsSelected(tab1_.get()));
  EXPECT_FALSE(selection_state.IsSelected(tab2_.get()));

  selection_state.AddTabToSelection(tab2_.get());
  EXPECT_TRUE(selection_state.IsSelected(tab2_.get()));
  EXPECT_EQ(2u, selection_state.selected_tabs().size());

  // Adding again should do nothing.
  selection_state.AddTabToSelection(tab2_.get());
  EXPECT_EQ(2u, selection_state.selected_tabs().size());

  selection_state.RemoveTabFromSelection(tab1_.get());
  EXPECT_FALSE(selection_state.IsSelected(tab1_.get()));
  EXPECT_EQ(1u, selection_state.selected_tabs().size());
  // Active and anchor tabs are reset when active tab is removed.
  EXPECT_EQ(nullptr, selection_state.active_tab());
  EXPECT_EQ(nullptr, selection_state.anchor_tab());
}

TEST_F(TabStripModelSelectionStateTest, RemoveAnchorTabWhenActiveDiffers) {
  std::unordered_set<raw_ptr<TabInterface>> selected_tabs = {tab1_.get(),
                                                             tab2_.get()};
  // tab1_ is active, tab2_ is anchor.
  TabStripModelSelectionState selection_state(selected_tabs, tab1_.get(),
                                              tab2_.get());
  EXPECT_EQ(tab1_.get(), selection_state.active_tab());
  EXPECT_EQ(tab2_.get(), selection_state.anchor_tab());

  // Removing tab2_ (the anchor tab) should update anchor_tab to tab1_ (the
  // active tab).
  selection_state.RemoveTabFromSelection(tab2_.get());
  EXPECT_FALSE(selection_state.IsSelected(tab2_.get()));
  EXPECT_EQ(1u, selection_state.selected_tabs().size());
  EXPECT_EQ(tab1_.get(), selection_state.active_tab());
  EXPECT_EQ(tab1_.get(), selection_state.anchor_tab());
  EXPECT_TRUE(selection_state.Valid());
}

TEST_F(TabStripModelSelectionStateTest, SetActiveTab) {
  TabStripModelSelectionState selection_state({tab1_.get()}, tab1_.get(),
                                              tab1_.get());
  selection_state.SetActiveTab(tab2_.get());
  EXPECT_EQ(tab2_.get(), selection_state.active_tab());
  EXPECT_TRUE(selection_state.IsSelected(tab2_.get()));
  EXPECT_EQ(2u, selection_state.selected_tabs().size());
  EXPECT_TRUE(selection_state.Valid());
}

TEST_F(TabStripModelSelectionStateTest, SetAnchorTab) {
  TabStripModelSelectionState selection_state({tab1_.get()}, tab1_.get(),
                                              tab1_.get());
  selection_state.SetAnchorTab(tab2_.get());
  EXPECT_EQ(tab2_.get(), selection_state.anchor_tab());
  EXPECT_TRUE(selection_state.IsSelected(tab2_.get()));
  EXPECT_EQ(2u, selection_state.selected_tabs().size());
  EXPECT_TRUE(selection_state.Valid());
}

TEST_F(TabStripModelSelectionStateTest, AppendTabsToSelection) {
  TabStripModelSelectionState selection_state({tab1_.get()}, tab1_.get(),
                                              tab1_.get());
  std::unordered_set<TabInterface*> new_tabs = {tab2_.get(), tab3_.get()};
  EXPECT_TRUE(selection_state.AppendTabsToSelection(new_tabs));
  EXPECT_EQ(3u, selection_state.selected_tabs().size());
  EXPECT_TRUE(selection_state.IsSelected(tab1_.get()));
  EXPECT_TRUE(selection_state.IsSelected(tab2_.get()));
  EXPECT_TRUE(selection_state.IsSelected(tab3_.get()));

  // Appending same tabs again should return false.
  EXPECT_FALSE(selection_state.AppendTabsToSelection(new_tabs));
}

TEST_F(TabStripModelSelectionStateTest, SetSelectedTabs) {
  TabStripModelSelectionState selection_state({tab1_.get()}, tab1_.get(),
                                              tab1_.get());
  std::unordered_set<TabInterface*> new_tabs = {tab2_.get(), tab3_.get()};
  selection_state.SetSelectedTabs(new_tabs, tab2_.get(), tab3_.get());

  EXPECT_EQ(2u, selection_state.selected_tabs().size());
  EXPECT_FALSE(selection_state.IsSelected(tab1_.get()));
  EXPECT_TRUE(selection_state.IsSelected(tab2_.get()));
  EXPECT_TRUE(selection_state.IsSelected(tab3_.get()));
  EXPECT_EQ(tab2_.get(), selection_state.active_tab());
  EXPECT_EQ(tab3_.get(), selection_state.anchor_tab());
  EXPECT_TRUE(selection_state.Valid());
}

TEST_F(TabStripModelSelectionStateTest, SetSelectedTabsDefaultActiveAnchor) {
  TabStripModelSelectionState selection_state({tab1_.get()}, tab1_.get(),
                                              tab1_.get());
  std::unordered_set<TabInterface*> new_tabs = {tab2_.get(), tab3_.get()};
  selection_state.SetSelectedTabs(new_tabs);

  EXPECT_EQ(2u, selection_state.selected_tabs().size());
  EXPECT_FALSE(selection_state.IsSelected(tab1_.get()));
  EXPECT_TRUE(selection_state.IsSelected(tab2_.get()));
  EXPECT_TRUE(selection_state.IsSelected(tab3_.get()));
  // Active and anchor should be one of the new tabs.
  EXPECT_TRUE(selection_state.IsSelected(selection_state.active_tab()));
  EXPECT_TRUE(selection_state.IsSelected(selection_state.anchor_tab()));
  EXPECT_TRUE(selection_state.Valid());
}

TEST_F(TabStripModelSelectionStateTest, Valid) {
  // Empty is valid.
  TabStripModelSelectionState selection_state_empty({}, nullptr, nullptr);
  EXPECT_TRUE(selection_state_empty.Valid());

  // Non-empty with active and anchor is valid.
  TabStripModelSelectionState selection_state_valid({tab1_.get()}, tab1_.get(),
                                                    tab1_.get());
  EXPECT_TRUE(selection_state_valid.Valid());
}

TEST_F(TabStripModelSelectionStateTest, InvalidStates) {
  // Non-empty selection with null active tab is invalid.
  EXPECT_FALSE(
      TabStripModelSelectionState({tab1_.get()}, nullptr, tab1_.get()).Valid());

  // Non-empty selection with null anchor tab is invalid.
  EXPECT_FALSE(
      TabStripModelSelectionState({tab1_.get()}, tab1_.get(), nullptr).Valid());

  // Focused group with empty selection is invalid.
  TabStripModelSelectionState empty_focused;
  empty_focused.set_focused_group(tab_groups::TabGroupId::GenerateNew());
  EXPECT_FALSE(empty_focused.Valid());
}

TEST_F(TabStripModelSelectionStateTest, FocusedGroupAccessorsAndEquality) {
  const tab_groups::TabGroupId group = tab_groups::TabGroupId::GenerateNew();
  TabStripModelSelectionState state1({tab1_.get()}, tab1_.get(), tab1_.get(),
                                     group);
  EXPECT_EQ(group, state1.focused_group());

  TabStripModelSelectionState state2({tab1_.get()}, tab1_.get(), tab1_.get(),
                                     group);
  EXPECT_EQ(state1, state2);

  state2.set_focused_group(std::nullopt);
  EXPECT_EQ(std::nullopt, state2.focused_group());
  EXPECT_NE(state1, state2);
}

TEST_F(TabStripModelSelectionStateTest, FocusedGroupValidity) {
  const tab_groups::TabGroupId group1 = tab_groups::TabGroupId::GenerateNew();
  const tab_groups::TabGroupId group2 = tab_groups::TabGroupId::GenerateNew();

  EXPECT_CALL(*tab1_, GetGroup()).WillRepeatedly(testing::Return(group1));
  EXPECT_CALL(*tab2_, GetGroup()).WillRepeatedly(testing::Return(group2));

  // State with all tabs in group1 should be valid when focused on group1.
  TabStripModelSelectionState state1({tab1_.get()}, tab1_.get(), tab1_.get(),
                                     group1);
  EXPECT_TRUE(state1.Valid());

  // State with non-active tab2 (in group2) and active tab1 (in group1) should
  // still be valid when focused_group is group1.
  TabStripModelSelectionState state2({tab1_.get(), tab2_.get()}, tab1_.get(),
                                     tab1_.get(), group1);
  EXPECT_TRUE(state2.Valid());

  // State with active tab2 (in group2) when focused_group is group1 should be
  // invalid.
  TabStripModelSelectionState state3({tab1_.get(), tab2_.get()}, tab2_.get(),
                                     tab1_.get(), group1);
  EXPECT_FALSE(state3.Valid());
}

TEST_F(TabStripModelSelectionStateTest, HandleResolutionAfterTabDestroyed) {
  const TabHandle tab1_handle = tab1_->GetHandle();
  const TabHandle tab2_handle = tab2_->GetHandle();
  TabStripModelSelectionState state({tab1_handle, tab2_handle}, tab1_handle,
                                    tab2_handle);
  EXPECT_EQ(tab1_.get(), state.active_tab());
  EXPECT_EQ(tab2_.get(), state.anchor_tab());
  EXPECT_EQ(tab1_handle, state.active_tab_handle());
  EXPECT_EQ(tab2_handle, state.anchor_tab_handle());
  EXPECT_TRUE(state.IsSelected(tab1_handle));

  // Destroying tab1_ invalidates its handle lookup without dangling pointers.
  tab1_.reset();
  EXPECT_EQ(nullptr, state.active_tab());
  EXPECT_EQ(tab1_handle, state.active_tab_handle());
  EXPECT_EQ(tab2_.get(), state.anchor_tab());
  EXPECT_TRUE(state.IsSelected(tab1_handle));
}

}  // namespace tabs
