// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/tab_freezing_vote_controller.h"

#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_freezing_vote_coordinator.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/tab_groups/tab_group_color.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace tabs {

namespace {

class TabFreezingVoteControllerTest : public ChromeRenderViewHostTestHarness,
                                      public TabStripModelObserver {
 public:
  TabFreezingVoteControllerTest() {
    feature_list_.InitAndEnableFeature(features::kTabGroupsFocusing);
  }
  ~TabFreezingVoteControllerTest() override = default;

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

    model_ = std::make_unique<TabStripModel>(&delegate_, profile());
    coordinator_ = std::make_unique<TabFreezingVoteCoordinator>(model_.get());
    // Added after `coordinator_` so test-owned controllers are destroyed after
    // `coordinator_` observes removal and before `TabModel` destruction.
    model_->AddObserver(this);
  }

  void TearDown() override {
    model_->RemoveObserver(this);
    coordinator_.reset();
    controllers_.clear();
    if (model_) {
      model_->CloseAllTabs();
      model_.reset();
    }
    ChromeRenderViewHostTestHarness::TearDown();
  }

  // TabStripModelObserver:
  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override {
    if (change.type() != TabStripModelChange::kRemoved) {
      return;
    }
    for (const auto& contents : change.GetRemove()->contents) {
      if (TabRemoveReasonUtils::WillDeleteWebContents(contents.remove_reason)) {
        controllers_.erase(contents.tab);
      }
    }
  }

  TabStripModel* model() { return model_.get(); }

  TabInterface* InsertTab(
      TabStripModel* target_model,
      int index,
      int add_types = AddTabTypes::ADD_NONE,
      std::optional<tab_groups::TabGroupId> group = std::nullopt) {
    std::unique_ptr<content::WebContents> contents =
        content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
    auto tab = std::make_unique<TabModel>(std::move(contents), target_model);
    TabInterface* raw_tab = tab.get();
    controllers_[raw_tab] = std::make_unique<TabFreezingVoteController>(
        *raw_tab,
        base::BindRepeating(&TabFreezingVoteControllerTest::CreateFakeVote,
                            base::Unretained(this)));
    target_model->InsertDetachedTabAt(index, std::move(tab), add_types, group);
    return raw_tab;
  }

  TabInterface* AppendTab(
      int add_types = AddTabTypes::ADD_NONE,
      std::optional<tab_groups::TabGroupId> group = std::nullopt) {
    return InsertTab(model_.get(), model_->count(), add_types, group);
  }

  void SetGroupCollapsed(TabStripModel* target_model,
                         const tab_groups::TabGroupId& group_id,
                         bool collapsed) {
    const TabGroup* group = target_model->group_model()->GetTabGroup(group_id);
    ASSERT_TRUE(group);
    target_model->ChangeTabGroupVisuals(
        group_id, tab_groups::TabGroupVisualData(group->visual_data()->title(),
                                                 group->visual_data()->color(),
                                                 collapsed));
  }

  const TabFreezingVoteController* GetControllerAt(
      const TabStripModel* target_model,
      int index) const {
    return TabFreezingVoteController::From(target_model->GetTabAtIndex(index));
  }

  const TabFreezingVoteController* GetControllerAt(int index) const {
    return GetControllerAt(model_.get(), index);
  }

  int ActiveVoteCount(content::WebContents* contents) const {
    auto it = active_votes_.find(contents);
    return it == active_votes_.end() ? 0 : it->second;
  }

  int total_votes_created() const { return total_votes_created_; }

  void ClearControllersForModel(TabStripModel* target_model) {
    for (TabInterface* tab : *target_model) {
      controllers_.erase(tab);
    }
  }

 private:
  base::ScopedClosureRunner CreateFakeVote(content::WebContents* contents) {
    ++active_votes_[contents];
    ++total_votes_created_;
    return base::ScopedClosureRunner(base::BindOnce(
        [](std::map<raw_ptr<content::WebContents>, int>* active_votes,
           content::WebContents* web_contents) {
          auto it = active_votes->find(web_contents);
          ASSERT_NE(it, active_votes->end());
          ASSERT_GT(it->second, 0);
          if (--it->second == 0) {
            active_votes->erase(it);
          }
        },
        &active_votes_, contents));
  }

  base::test::ScopedFeatureList feature_list_;
  const TabModel::PreventFeatureInitializationForTesting prevent_;
  TestTabStripModelDelegate delegate_;
  std::unique_ptr<TabStripModel> model_;
  std::unique_ptr<TabFreezingVoteCoordinator> coordinator_;
  std::map<raw_ptr<TabInterface>, std::unique_ptr<TabFreezingVoteController>>
      controllers_;
  std::map<raw_ptr<content::WebContents>, int> active_votes_;
  int total_votes_created_ = 0;
};

TEST_F(TabFreezingVoteControllerTest, CollapseAndExpandGroupManagesVote) {
  TabInterface* tab0 = AppendTab(AddTabTypes::ADD_ACTIVE);
  TabInterface* tab1 = AppendTab();
  TabInterface* tab2 = AppendTab();

  const tab_groups::TabGroupId group = model()->AddToNewGroup({0, 1});
  EXPECT_FALSE(
      GetControllerAt(0)->HasFreezingVote(FreezingVoteReason::kCollapsedGroup));
  EXPECT_FALSE(
      GetControllerAt(1)->HasFreezingVote(FreezingVoteReason::kCollapsedGroup));
  EXPECT_FALSE(
      GetControllerAt(2)->HasFreezingVote(FreezingVoteReason::kCollapsedGroup));
  EXPECT_EQ(0, ActiveVoteCount(tab0->GetContents()));
  EXPECT_EQ(0, ActiveVoteCount(tab1->GetContents()));
  EXPECT_EQ(0, ActiveVoteCount(tab2->GetContents()));

  // Collapse the group -> tabs 0 and 1 receive a collapsed-group vote.
  SetGroupCollapsed(model(), group, /*collapsed=*/true);
  EXPECT_TRUE(
      GetControllerAt(0)->HasFreezingVote(FreezingVoteReason::kCollapsedGroup));
  EXPECT_TRUE(
      GetControllerAt(1)->HasFreezingVote(FreezingVoteReason::kCollapsedGroup));
  EXPECT_FALSE(
      GetControllerAt(2)->HasFreezingVote(FreezingVoteReason::kCollapsedGroup));
  EXPECT_EQ(1, ActiveVoteCount(tab0->GetContents()));
  EXPECT_EQ(1, ActiveVoteCount(tab1->GetContents()));
  EXPECT_EQ(0, ActiveVoteCount(tab2->GetContents()));
  const int created_after_collapse = total_votes_created();

  // Changing title/color without changing collapsed state does not re-create
  // votes or double-vote.
  model()->ChangeTabGroupVisuals(
      group, tab_groups::TabGroupVisualData(u"Updated",
                                            tab_groups::TabGroupColorId::kRed,
                                            /*is_collapsed=*/true));
  EXPECT_EQ(1, ActiveVoteCount(tab0->GetContents()));
  EXPECT_EQ(1, ActiveVoteCount(tab1->GetContents()));
  EXPECT_EQ(created_after_collapse, total_votes_created());

  // Expand the group -> votes are released.
  SetGroupCollapsed(model(), group, /*collapsed=*/false);
  EXPECT_FALSE(
      GetControllerAt(0)->HasFreezingVote(FreezingVoteReason::kCollapsedGroup));
  EXPECT_FALSE(
      GetControllerAt(1)->HasFreezingVote(FreezingVoteReason::kCollapsedGroup));
  EXPECT_EQ(0, ActiveVoteCount(tab0->GetContents()));
  EXPECT_EQ(0, ActiveVoteCount(tab1->GetContents()));
}

TEST_F(TabFreezingVoteControllerTest, MovingTabsAcrossCollapsedGroups) {
  AppendTab(AddTabTypes::ADD_ACTIVE);
  AppendTab();
  TabInterface* tab2 = AppendTab();
  AppendTab();

  const tab_groups::TabGroupId collapsed_a = model()->AddToNewGroup({0});
  const tab_groups::TabGroupId collapsed_b = model()->AddToNewGroup({1});
  const tab_groups::TabGroupId expanded = model()->AddToNewGroup({3});
  SetGroupCollapsed(model(), collapsed_a, /*collapsed=*/true);
  SetGroupCollapsed(model(), collapsed_b, /*collapsed=*/true);

  ASSERT_FALSE(TabFreezingVoteController::From(tab2)->HasFreezingVote(
      FreezingVoteReason::kCollapsedGroup));

  // Add ungrouped tab2 into collapsed_a -> acquires collapsed vote.
  model()->AddToExistingGroup({model()->GetIndexOfTab(tab2)}, collapsed_a);
  EXPECT_TRUE(TabFreezingVoteController::From(tab2)->HasFreezingVote(
      FreezingVoteReason::kCollapsedGroup));
  EXPECT_EQ(1, ActiveVoteCount(tab2->GetContents()));

  // Move tab2 directly from collapsed_a to collapsed_b -> stays frozen without
  // double-voting or churn.
  const int created_before_move = total_votes_created();
  model()->AddToExistingGroup({model()->GetIndexOfTab(tab2)}, collapsed_b);
  EXPECT_TRUE(TabFreezingVoteController::From(tab2)->HasFreezingVote(
      FreezingVoteReason::kCollapsedGroup));
  EXPECT_EQ(1, ActiveVoteCount(tab2->GetContents()));
  EXPECT_EQ(created_before_move, total_votes_created());

  // Move tab2 from collapsed_b to expanded -> releases collapsed vote.
  model()->AddToExistingGroup({model()->GetIndexOfTab(tab2)}, expanded);
  EXPECT_FALSE(TabFreezingVoteController::From(tab2)->HasFreezingVote(
      FreezingVoteReason::kCollapsedGroup));
  EXPECT_EQ(0, ActiveVoteCount(tab2->GetContents()));

  // Move tab2 back into collapsed_a, then ungroup it -> acquires then releases.
  model()->AddToExistingGroup({model()->GetIndexOfTab(tab2)}, collapsed_a);
  EXPECT_TRUE(TabFreezingVoteController::From(tab2)->HasFreezingVote(
      FreezingVoteReason::kCollapsedGroup));
  model()->RemoveFromGroup({model()->GetIndexOfTab(tab2)});
  EXPECT_FALSE(TabFreezingVoteController::From(tab2)->HasFreezingVote(
      FreezingVoteReason::kCollapsedGroup));
  EXPECT_EQ(0, ActiveVoteCount(tab2->GetContents()));

  // Inserting a new tab directly into a collapsed group freezes it immediately.
  TabInterface* inserted =
      InsertTab(model(), model()->count(), AddTabTypes::ADD_NONE, collapsed_a);
  EXPECT_TRUE(TabFreezingVoteController::From(inserted)->HasFreezingVote(
      FreezingVoteReason::kCollapsedGroup));
  EXPECT_EQ(1, ActiveVoteCount(inserted->GetContents()));
}

TEST_F(TabFreezingVoteControllerTest,
       FocusModeFreezesUnpinnedTabsOutsideFocusedGroup) {
  TabInterface* pinned = AppendTab(AddTabTypes::ADD_PINNED);
  TabInterface* g1_tab0 = AppendTab(AddTabTypes::ADD_ACTIVE);
  TabInterface* g1_tab1 = AppendTab();
  TabInterface* g2_tab0 = AppendTab();
  TabInterface* ungrouped = AppendTab();

  const tab_groups::TabGroupId group1 = model()->AddToNewGroup({1, 2});
  const tab_groups::TabGroupId group2 = model()->AddToNewGroup({3});

  // Enter focus mode on group1.
  model()->EnterFocusMode(group1);
  EXPECT_FALSE(TabFreezingVoteController::From(pinned)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_FALSE(TabFreezingVoteController::From(g1_tab0)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_FALSE(TabFreezingVoteController::From(g1_tab1)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_TRUE(TabFreezingVoteController::From(g2_tab0)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_TRUE(TabFreezingVoteController::From(ungrouped)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_EQ(1, ActiveVoteCount(g2_tab0->GetContents()));
  EXPECT_EQ(1, ActiveVoteCount(ungrouped->GetContents()));

  // Switch focus to group2. group1 tabs become frozen, group2 unfreezes, and
  // ungrouped retains its existing vote.
  model()->EnterFocusMode(group2);
  EXPECT_FALSE(TabFreezingVoteController::From(pinned)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_TRUE(TabFreezingVoteController::From(g1_tab0)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_TRUE(TabFreezingVoteController::From(g1_tab1)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_FALSE(TabFreezingVoteController::From(g2_tab0)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_TRUE(TabFreezingVoteController::From(ungrouped)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_EQ(0, ActiveVoteCount(g2_tab0->GetContents()));
  EXPECT_EQ(1, ActiveVoteCount(ungrouped->GetContents()));

  // Exit focus mode -> all tabs release focus votes.
  model()->ExitFocusMode();
  EXPECT_FALSE(TabFreezingVoteController::From(g1_tab0)->HasFreezingVote());
  EXPECT_FALSE(TabFreezingVoteController::From(g1_tab1)->HasFreezingVote());
  EXPECT_FALSE(TabFreezingVoteController::From(ungrouped)->HasFreezingVote());
  EXPECT_EQ(0, ActiveVoteCount(g1_tab0->GetContents()));
  EXPECT_EQ(0, ActiveVoteCount(g1_tab1->GetContents()));
  EXPECT_EQ(0, ActiveVoteCount(ungrouped->GetContents()));
}

TEST_F(TabFreezingVoteControllerTest,
       FocusModeUpdatesOnPinningGroupMembershipAndInsert) {
  AppendTab(AddTabTypes::ADD_ACTIVE);
  TabInterface* g1_tab1 = AppendTab();
  TabInterface* ungrouped = AppendTab();

  const tab_groups::TabGroupId group1 = model()->AddToNewGroup({0, 1});
  model()->EnterFocusMode(group1);

  ASSERT_TRUE(TabFreezingVoteController::From(ungrouped)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));

  // Pinning an unfocused tab releases its focus vote.
  model()->SetTabPinned(model()->GetIndexOfTab(ungrouped), true);
  EXPECT_FALSE(TabFreezingVoteController::From(ungrouped)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_EQ(0, ActiveVoteCount(ungrouped->GetContents()));

  // Unpinning it while focus mode is still active freezes it again.
  model()->SetTabPinned(model()->GetIndexOfTab(ungrouped), false);
  EXPECT_TRUE(TabFreezingVoteController::From(ungrouped)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_EQ(1, ActiveVoteCount(ungrouped->GetContents()));

  // Moving an unfocused tab into the focused group releases its focus vote.
  model()->AddToExistingGroup({model()->GetIndexOfTab(ungrouped)}, group1);
  EXPECT_FALSE(TabFreezingVoteController::From(ungrouped)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));

  // Removing a non-active tab from the focused group freezes it.
  model()->RemoveFromGroup({model()->GetIndexOfTab(g1_tab1)});
  EXPECT_TRUE(TabFreezingVoteController::From(g1_tab1)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));

  // Inserting a background unpinned tab outside the focused group freezes it.
  TabInterface* new_unpinned = AppendTab(AddTabTypes::ADD_NONE);
  EXPECT_TRUE(TabFreezingVoteController::From(new_unpinned)
                  ->HasFreezingVote(FreezingVoteReason::kFocusedGroup));

  // Inserting a pinned tab while focused does not freeze it.
  TabInterface* new_pinned = InsertTab(model(), 0, AddTabTypes::ADD_PINNED);
  EXPECT_FALSE(TabFreezingVoteController::From(new_pinned)
                   ->HasFreezingVote(FreezingVoteReason::kFocusedGroup));
}

TEST_F(TabFreezingVoteControllerTest, CollapseAndFocusVotesAreIndependent) {
  AppendTab(AddTabTypes::ADD_ACTIVE);
  AppendTab();
  TabInterface* tab2 = AppendTab();
  TabInterface* tab3 = AppendTab();

  const tab_groups::TabGroupId group1 = model()->AddToNewGroup({0, 1});
  const tab_groups::TabGroupId group2 = model()->AddToNewGroup({2, 3});

  // Collapse group2 -> only collapsed vote is held.
  SetGroupCollapsed(model(), group2, /*collapsed=*/true);
  EXPECT_TRUE(TabFreezingVoteController::From(tab2)->HasFreezingVote(
      FreezingVoteReason::kCollapsedGroup));
  EXPECT_FALSE(TabFreezingVoteController::From(tab2)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_EQ(1, ActiveVoteCount(tab2->GetContents()));
  EXPECT_EQ(1, ActiveVoteCount(tab3->GetContents()));

  // Focus group1 -> tabs in group2 hold both independent votes.
  model()->EnterFocusMode(group1);
  EXPECT_TRUE(TabFreezingVoteController::From(tab2)->HasFreezingVote(
      FreezingVoteReason::kCollapsedGroup));
  EXPECT_TRUE(TabFreezingVoteController::From(tab2)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_TRUE(TabFreezingVoteController::From(tab2)->HasFreezingVote());
  EXPECT_EQ(2, ActiveVoteCount(tab2->GetContents()));
  EXPECT_EQ(2, ActiveVoteCount(tab3->GetContents()));

  // Exit focus mode -> focus vote released, collapsed vote retained.
  model()->ExitFocusMode();
  EXPECT_TRUE(TabFreezingVoteController::From(tab2)->HasFreezingVote(
      FreezingVoteReason::kCollapsedGroup));
  EXPECT_FALSE(TabFreezingVoteController::From(tab2)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_TRUE(TabFreezingVoteController::From(tab2)->HasFreezingVote());
  EXPECT_EQ(1, ActiveVoteCount(tab2->GetContents()));

  // Expand group2 -> collapsed vote released.
  SetGroupCollapsed(model(), group2, /*collapsed=*/false);
  EXPECT_FALSE(TabFreezingVoteController::From(tab2)->HasFreezingVote());
  EXPECT_EQ(0, ActiveVoteCount(tab2->GetContents()));
  EXPECT_EQ(0, ActiveVoteCount(tab3->GetContents()));
}

TEST_F(TabFreezingVoteControllerTest,
       DetachAndReinsertAcrossWindowsUpdatesVotes) {
  AppendTab(AddTabTypes::ADD_ACTIVE);
  TabInterface* moving_tab = AppendTab();
  TabInterface* group_tab0 = AppendTab();
  TabInterface* group_tab1 = AppendTab();

  const tab_groups::TabGroupId group1 = model()->AddToNewGroup({0});
  const tab_groups::TabGroupId collapsed_group = model()->AddToNewGroup({2, 3});
  SetGroupCollapsed(model(), collapsed_group, /*collapsed=*/true);
  model()->EnterFocusMode(group1);

  ASSERT_TRUE(TabFreezingVoteController::From(moving_tab)
                  ->HasFreezingVote(FreezingVoteReason::kFocusedGroup));
  ASSERT_EQ(1, ActiveVoteCount(moving_tab->GetContents()));

  // Create a second window model with its own coordinator.
  TestTabStripModelDelegate delegate_b;
  auto model_b = std::make_unique<TabStripModel>(&delegate_b, profile());
  auto coordinator_b =
      std::make_unique<TabFreezingVoteCoordinator>(model_b.get());
  InsertTab(model_b.get(), 0, AddTabTypes::ADD_ACTIVE);

  // Detaching moving_tab from model A immediately clears its freezing votes.
  std::unique_ptr<TabModel> detached_tab =
      model()->DetachTabAtForInsertion(model()->GetIndexOfTab(moving_tab));
  EXPECT_FALSE(
      TabFreezingVoteController::From(detached_tab.get())->HasFreezingVote());
  EXPECT_EQ(0, ActiveVoteCount(detached_tab->GetContents()));

  // Inserting moving_tab into unfocused model B keeps it unfrozen.
  model_b->InsertDetachedTabAt(model_b->count(), std::move(detached_tab),
                               AddTabTypes::ADD_NONE);
  EXPECT_FALSE(TabFreezingVoteController::From(moving_tab)->HasFreezingVote());
  EXPECT_EQ(0, ActiveVoteCount(moving_tab->GetContents()));

  // Detaching an entire collapsed group clears its votes while detached, and
  // inserting it into model B re-applies its collapsed-group votes.
  std::unique_ptr<DetachedTabCollection> detached_group =
      model()->DetachTabGroupForInsertion(collapsed_group);
  EXPECT_FALSE(TabFreezingVoteController::From(group_tab0)->HasFreezingVote());
  EXPECT_FALSE(TabFreezingVoteController::From(group_tab1)->HasFreezingVote());
  EXPECT_EQ(0, ActiveVoteCount(group_tab0->GetContents()));
  EXPECT_EQ(0, ActiveVoteCount(group_tab1->GetContents()));

  model_b->InsertDetachedTabGroupAt(std::move(detached_group),
                                    model_b->count());
  EXPECT_TRUE(TabFreezingVoteController::From(group_tab0)
                  ->HasFreezingVote(FreezingVoteReason::kCollapsedGroup));
  EXPECT_TRUE(TabFreezingVoteController::From(group_tab1)
                  ->HasFreezingVote(FreezingVoteReason::kCollapsedGroup));
  EXPECT_FALSE(TabFreezingVoteController::From(group_tab0)
                   ->HasFreezingVote(FreezingVoteReason::kFocusedGroup));
  EXPECT_EQ(1, ActiveVoteCount(group_tab0->GetContents()));
  EXPECT_EQ(1, ActiveVoteCount(group_tab1->GetContents()));

  coordinator_b.reset();
  ClearControllersForModel(model_b.get());
  model_b->CloseAllTabs();
}

TEST_F(TabFreezingVoteControllerTest,
       DetachGroupedTabInFocusModeDoesNotCreateVote) {
  AppendTab(AddTabTypes::ADD_ACTIVE);
  TabInterface* focused_tab = AppendTab();
  TabInterface* unfocused_tab = AppendTab();

  const tab_groups::TabGroupId group1 = model()->AddToNewGroup({0, 1});
  model()->AddToNewGroup({2});
  model()->EnterFocusMode(group1);

  ASSERT_FALSE(TabFreezingVoteController::From(focused_tab)->HasFreezingVote());
  ASSERT_TRUE(TabFreezingVoteController::From(unfocused_tab)
                  ->HasFreezingVote(FreezingVoteReason::kFocusedGroup));

  const int votes_before_focused_detach = total_votes_created();
  std::unique_ptr<TabModel> detached_focused =
      model()->DetachTabAtForInsertion(model()->GetIndexOfTab(focused_tab));
  EXPECT_EQ(votes_before_focused_detach, total_votes_created());
  EXPECT_FALSE(TabFreezingVoteController::From(detached_focused.get())
                   ->HasFreezingVote());

  const int votes_before_unfocused_detach = total_votes_created();
  std::unique_ptr<TabModel> detached_unfocused =
      model()->DetachTabAtForInsertion(model()->GetIndexOfTab(unfocused_tab));
  EXPECT_EQ(votes_before_unfocused_detach, total_votes_created());
  EXPECT_FALSE(TabFreezingVoteController::From(detached_unfocused.get())
                   ->HasFreezingVote());

  // Re-inserting into a focused second model resumes freezing updates.
  TestTabStripModelDelegate delegate_b;
  auto model_b = std::make_unique<TabStripModel>(&delegate_b, profile());
  auto coordinator_b =
      std::make_unique<TabFreezingVoteCoordinator>(model_b.get());
  InsertTab(model_b.get(), 0, AddTabTypes::ADD_ACTIVE);
  const tab_groups::TabGroupId group_b = model_b->AddToNewGroup({0});
  model_b->EnterFocusMode(group_b);

  model_b->InsertDetachedTabAt(model_b->count(), std::move(detached_focused),
                               AddTabTypes::ADD_NONE);
  EXPECT_TRUE(TabFreezingVoteController::From(focused_tab)
                  ->HasFreezingVote(FreezingVoteReason::kFocusedGroup));

  model_b->InsertDetachedTabAt(model_b->count(), std::move(detached_unfocused),
                               AddTabTypes::ADD_NONE);
  EXPECT_TRUE(TabFreezingVoteController::From(unfocused_tab)
                  ->HasFreezingVote(FreezingVoteReason::kFocusedGroup));

  coordinator_b.reset();
  ClearControllersForModel(model_b.get());
  model_b->CloseAllTabs();
}

TEST_F(TabFreezingVoteControllerTest,
       CoordinatorInitializesVotesForExistingTabs) {
  TestTabStripModelDelegate delegate_b;
  auto model_b = std::make_unique<TabStripModel>(&delegate_b, profile());
  TabInterface* tab0 = InsertTab(model_b.get(), 0, AddTabTypes::ADD_ACTIVE);
  TabInterface* tab1 = InsertTab(model_b.get(), 1);
  const tab_groups::TabGroupId group1 = model_b->AddToNewGroup({0});
  const tab_groups::TabGroupId group2 = model_b->AddToNewGroup({1});
  SetGroupCollapsed(model_b.get(), group2, /*collapsed=*/true);
  model_b->EnterFocusMode(group1);

  ASSERT_FALSE(TabFreezingVoteController::From(tab0)->HasFreezingVote());
  ASSERT_FALSE(TabFreezingVoteController::From(tab1)->HasFreezingVote());

  auto coordinator_b =
      std::make_unique<TabFreezingVoteCoordinator>(model_b.get());
  EXPECT_FALSE(TabFreezingVoteController::From(tab0)->HasFreezingVote());
  EXPECT_TRUE(TabFreezingVoteController::From(tab1)->HasFreezingVote(
      FreezingVoteReason::kCollapsedGroup));
  EXPECT_TRUE(TabFreezingVoteController::From(tab1)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));

  coordinator_b.reset();
  ClearControllersForModel(model_b.get());
  model_b->CloseAllTabs();
}

TEST_F(TabFreezingVoteControllerTest,
       CoordinatorSurvivesTabStripModelDestroyed) {
  TestTabStripModelDelegate delegate_b;
  auto model_b = std::make_unique<TabStripModel>(&delegate_b, profile());
  auto coordinator_b =
      std::make_unique<TabFreezingVoteCoordinator>(model_b.get());
  model_b.reset();
  coordinator_b.reset();
}

TEST_F(TabFreezingVoteControllerTest, ClosingTabReleasesFreezingVotes) {
  AppendTab(AddTabTypes::ADD_ACTIVE);
  TabInterface* closing_tab = AppendTab();
  content::WebContents* contents = closing_tab->GetContents();

  const tab_groups::TabGroupId group1 = model()->AddToNewGroup({0});
  const tab_groups::TabGroupId group2 = model()->AddToNewGroup({1});
  SetGroupCollapsed(model(), group2, /*collapsed=*/true);
  model()->EnterFocusMode(group1);

  ASSERT_EQ(2, ActiveVoteCount(contents));

  model()->DetachAndDeleteWebContentsAt(model()->GetIndexOfTab(closing_tab));
  EXPECT_EQ(0, ActiveVoteCount(contents));
}

TEST_F(TabFreezingVoteControllerTest,
       DiscardingWebContentsTransfersVotesToNewContents) {
  AppendTab(AddTabTypes::ADD_ACTIVE);
  TabInterface* tab1 = AppendTab();
  content::WebContents* old_contents = tab1->GetContents();

  const tab_groups::TabGroupId group1 = model()->AddToNewGroup({0});
  const tab_groups::TabGroupId group2 = model()->AddToNewGroup({1});
  SetGroupCollapsed(model(), group2, /*collapsed=*/true);
  model()->EnterFocusMode(group1);

  ASSERT_EQ(2, ActiveVoteCount(old_contents));

  std::unique_ptr<content::WebContents> replacement =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  content::WebContents* new_contents = replacement.get();
  std::unique_ptr<content::WebContents> discarded =
      model()->DiscardWebContents(old_contents, std::move(replacement));

  EXPECT_EQ(0, ActiveVoteCount(old_contents));
  EXPECT_EQ(2, ActiveVoteCount(new_contents));
  EXPECT_TRUE(TabFreezingVoteController::From(tab1)->HasFreezingVote(
      FreezingVoteReason::kCollapsedGroup));
  EXPECT_TRUE(TabFreezingVoteController::From(tab1)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));

  model()->ExitFocusMode();
  EXPECT_EQ(1, ActiveVoteCount(new_contents));

  SetGroupCollapsed(model(), group2, /*collapsed=*/false);
  EXPECT_EQ(0, ActiveVoteCount(new_contents));
}

class TabFreezingVoteControllerFocusFreezingDisabledTest
    : public TabFreezingVoteControllerTest {
 public:
  TabFreezingVoteControllerFocusFreezingDisabledTest() {
    focus_freezing_disabled_.InitAndEnableFeatureWithParameters(
        features::kTabGroupsFocusing,
        {{features::kTabGroupsFocusFreezing.name, "false"}});
  }

 private:
  base::test::ScopedFeatureList focus_freezing_disabled_;
};

TEST_F(TabFreezingVoteControllerFocusFreezingDisabledTest,
       FocusModeDoesNotFreezeWhenFocusFreezingDisabled) {
  ASSERT_FALSE(features::IsTabGroupsFocusFreezingEnabled());
  AppendTab(AddTabTypes::ADD_ACTIVE);
  TabInterface* tab1 = AppendTab();

  const tab_groups::TabGroupId group1 = model()->AddToNewGroup({0});
  const tab_groups::TabGroupId group2 = model()->AddToNewGroup({1});

  model()->EnterFocusMode(group1);
  EXPECT_FALSE(TabFreezingVoteController::From(tab1)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_EQ(0, ActiveVoteCount(tab1->GetContents()));

  // Collapsed-group freezing still works independently.
  SetGroupCollapsed(model(), group2, /*collapsed=*/true);
  EXPECT_TRUE(TabFreezingVoteController::From(tab1)->HasFreezingVote(
      FreezingVoteReason::kCollapsedGroup));
  EXPECT_FALSE(TabFreezingVoteController::From(tab1)->HasFreezingVote(
      FreezingVoteReason::kFocusedGroup));
  EXPECT_EQ(1, ActiveVoteCount(tab1->GetContents()));
}

}  // namespace

}  // namespace tabs
