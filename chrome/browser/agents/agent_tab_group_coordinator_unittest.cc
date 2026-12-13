// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_tab_group_coordinator.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/containers/flat_set.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "chrome/browser/ui/tabs/tab_strip_user_gesture_details.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/test/base/testing_profile.h"
#include "components/split_tabs/split_tab_id.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/tab_collection.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace agents {
namespace {

using ::testing::NiceMock;
using ::testing::Return;

class ConfigurableTabStripModelDelegate : public TestTabStripModelDelegate {
 public:
  void set_editable(bool editable) { editable_ = editable; }

  bool IsTabStripEditable() override { return editable_; }

 private:
  bool editable_ = true;
};

struct TestWindow {
  explicit TestWindow(
      Profile* profile,
      BrowserWindowInterface::Type type = BrowserWindowInterface::TYPE_NORMAL,
      bool supports_tab_groups = true)
      : tab_strip_model(&delegate,
                        profile,
                        supports_tab_groups
                            ? TabGroupModelFactory::GetInstance()
                            : nullptr) {
    ON_CALL(browser, GetProfile()).WillByDefault(Return(profile));
    ON_CALL(std::as_const(browser), GetProfile())
        .WillByDefault(Return(profile));
    ON_CALL(browser, GetType()).WillByDefault(Return(type));
    ON_CALL(browser, GetTabStripModel())
        .WillByDefault(Return(&tab_strip_model));
    ON_CALL(std::as_const(browser), GetTabStripModel())
        .WillByDefault(Return(&tab_strip_model));
    delegate.SetBrowserWindowInterface(&browser);
  }

  ~TestWindow() { tab_strip_model.CloseAllTabs(); }

  tabs::TabInterface* AppendTab(Profile* profile) {
    auto tab = std::make_unique<tabs::TabModel>(
        content::WebContents::Create(
            content::WebContents::CreateParams(profile)),
        &tab_strip_model);
    tabs::TabInterface* raw_tab = tab.get();
    tab_strip_model.AppendTab(std::move(tab), /*foreground=*/true);
    return raw_tab;
  }

  NiceMock<MockBrowserWindowInterface> browser;
  ConfigurableTabStripModelDelegate delegate;
  TabStripModel tab_strip_model;
};

class AgentTabGroupCoordinatorTest : public testing::Test {
 protected:
  AgentTabGroupCoordinatorTest()
      : profile_(std::make_unique<TestingProfile>()),
        coordinator_(profile_.get()) {}

  TestingProfile* profile() { return profile_.get(); }
  AgentTabGroupCoordinator* coordinator() { return &coordinator_; }

  const extensions::ExtensionId kAgentId = std::string(32, 'a');

 private:
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  const tabs::TabModel::PreventFeatureInitializationForTesting prevent_;
  std::unique_ptr<TestingProfile> profile_;
  AgentTabGroupCoordinator coordinator_;
};

TEST_F(AgentTabGroupCoordinatorTest, CreatesNewGroupForFirstEligibleTab) {
  TestWindow window(profile());
  tabs::TabInterface* tab1 = window.AppendTab(profile());
  tabs::TabInterface* tab2 = window.AppendTab(profile());

  tabs::TabCollectionHandle group_handle;
  base::flat_set<tabs::TabHandle> standalone_tabs;

  EXPECT_TRUE(AgentTabGroupCoordinator::CanPullTabIntoGroup(profile(), tab1,
                                                            group_handle));
  EXPECT_TRUE(coordinator()->SyncConversation(
      kAgentId, "conv-1", u"Research flights", {tab1->GetHandle()},
      group_handle, standalone_tabs));

  EXPECT_NE(tabs::TabCollectionHandle::Null(), group_handle);
  EXPECT_TRUE(standalone_tabs.empty());
  ASSERT_TRUE(tab1->GetGroup().has_value());
  EXPECT_FALSE(tab2->GetGroup().has_value());

  std::optional<AgentTabGroupCoordinator::LiveTabGroup> live_group =
      AgentTabGroupCoordinator::ResolveLiveTabGroup(profile(), group_handle);
  ASSERT_TRUE(live_group.has_value());
  EXPECT_EQ(&window.tab_strip_model, live_group->tab_strip);
  EXPECT_EQ(tab1->GetGroup().value(), live_group->group->id());
  EXPECT_EQ(u"Research flights", live_group->group->visual_data()->title());
  EXPECT_FALSE(live_group->group->IsCustomized());
}

TEST_F(AgentTabGroupCoordinatorTest, PullsSubsequentTabsIntoExistingGroup) {
  TestWindow window(profile());
  tabs::TabInterface* tab1 = window.AppendTab(profile());
  tabs::TabInterface* tab2 = window.AppendTab(profile());

  tabs::TabCollectionHandle group_handle;
  base::flat_set<tabs::TabHandle> standalone_tabs;

  ASSERT_TRUE(coordinator()->SyncConversation(kAgentId, "conv-1", u"Trip",
                                              {tab1->GetHandle()}, group_handle,
                                              standalone_tabs));
  const tabs::TabCollectionHandle initial_handle = group_handle;
  ASSERT_TRUE(tab1->GetGroup().has_value());

  EXPECT_TRUE(AgentTabGroupCoordinator::CanPullTabIntoGroup(profile(), tab2,
                                                            group_handle));
  // Pulling `tab2` into the existing group does not change `group_handle` or
  // `standalone_tabs`.
  EXPECT_FALSE(coordinator()->SyncConversation(
      kAgentId, "conv-1", u"Trip", {tab1->GetHandle(), tab2->GetHandle()},
      group_handle, standalone_tabs));
  EXPECT_EQ(initial_handle, group_handle);
  EXPECT_EQ(tab1->GetGroup(), tab2->GetGroup());
  EXPECT_TRUE(standalone_tabs.empty());
}

TEST_F(AgentTabGroupCoordinatorTest, FollowsGroupMovedAcrossWindows) {
  TestWindow window1(profile());
  TestWindow window2(profile());
  tabs::TabInterface* win1_tab1 = window1.AppendTab(profile());
  tabs::TabInterface* win1_tab2 = window1.AppendTab(profile());
  tabs::TabInterface* win2_tab1 = window2.AppendTab(profile());
  tabs::TabInterface* win2_tab2 = window2.AppendTab(profile());

  tabs::TabCollectionHandle group_handle;
  base::flat_set<tabs::TabHandle> standalone_tabs;

  ASSERT_TRUE(coordinator()->SyncConversation(
      kAgentId, "conv-1", u"Cross window", {win1_tab1->GetHandle()},
      group_handle, standalone_tabs));
  const tabs::TabCollectionHandle initial_handle = group_handle;
  const tab_groups::TabGroupId group_id = win1_tab1->GetGroup().value();

  // Move the entire tab group from window1 to window2.
  std::unique_ptr<DetachedTabCollection> detached =
      window1.tab_strip_model.DetachTabGroupForInsertion(group_id);
  // While detached, the group handle is still alive (`Get() != nullptr`),
  // ResolveLiveTabGroup must return nullopt, and CanPullTabIntoGroup must
  // return false rather than creating a duplicate group.
  EXPECT_NE(nullptr, group_handle.Get());
  EXPECT_EQ(std::nullopt, AgentTabGroupCoordinator::ResolveLiveTabGroup(
                              profile(), group_handle));
  EXPECT_FALSE(AgentTabGroupCoordinator::CanPullTabIntoGroup(
      profile(), win2_tab1, group_handle));

  window2.tab_strip_model.InsertDetachedTabGroupAt(std::move(detached), 0);

  // The same TabCollectionHandle now resolves in window2.
  std::optional<AgentTabGroupCoordinator::LiveTabGroup> live_group =
      AgentTabGroupCoordinator::ResolveLiveTabGroup(profile(), initial_handle);
  ASSERT_TRUE(live_group.has_value());
  EXPECT_EQ(&window2.tab_strip_model, live_group->tab_strip);

  // A new tab in window2 joins the moved group, while a new tab in window1 is
  // tracked standalone rather than creating a second group or moving windows.
  EXPECT_TRUE(AgentTabGroupCoordinator::CanPullTabIntoGroup(
      profile(), win2_tab1, group_handle));
  EXPECT_FALSE(AgentTabGroupCoordinator::CanPullTabIntoGroup(
      profile(), win1_tab2, group_handle));

  EXPECT_TRUE(coordinator()->SyncConversation(
      kAgentId, "conv-1", u"Cross window",
      {win1_tab1->GetHandle(), win2_tab1->GetHandle(), win1_tab2->GetHandle()},
      group_handle, standalone_tabs));

  EXPECT_EQ(initial_handle, group_handle);
  EXPECT_EQ(group_id, win2_tab1->GetGroup());
  EXPECT_FALSE(win1_tab2->GetGroup().has_value());
  EXPECT_FALSE(win2_tab2->GetGroup().has_value());
  EXPECT_THAT(standalone_tabs,
              testing::UnorderedElementsAre(win1_tab2->GetHandle()));
}

TEST_F(AgentTabGroupCoordinatorTest, SkipsPinnedTabAndTracksStandalone) {
  TestWindow window(profile());
  tabs::TabInterface* pinned_tab = window.AppendTab(profile());
  window.tab_strip_model.SetTabPinned(0, true);
  ASSERT_TRUE(pinned_tab->IsPinned());

  tabs::TabCollectionHandle group_handle;
  base::flat_set<tabs::TabHandle> standalone_tabs;

  EXPECT_FALSE(AgentTabGroupCoordinator::CanPullTabIntoGroup(
      profile(), pinned_tab, group_handle));
  EXPECT_TRUE(coordinator()->SyncConversation(kAgentId, "conv-1", u"Title",
                                              {pinned_tab->GetHandle()},
                                              group_handle, standalone_tabs));

  EXPECT_TRUE(pinned_tab->IsPinned());
  EXPECT_FALSE(pinned_tab->GetGroup().has_value());
  EXPECT_EQ(tabs::TabCollectionHandle::Null(), group_handle);
  EXPECT_THAT(standalone_tabs,
              testing::UnorderedElementsAre(pinned_tab->GetHandle()));
}

TEST_F(AgentTabGroupCoordinatorTest, SkipsSplitTabAndTracksStandalone) {
  TestWindow window(profile());
  tabs::TabInterface* tab0 = window.AppendTab(profile());
  tabs::TabInterface* tab1 = window.AppendTab(profile());
  window.tab_strip_model.ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  const split_tabs::SplitTabId split_id = window.tab_strip_model.AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);
  ASSERT_TRUE(tab0->IsSplit());
  ASSERT_TRUE(tab1->IsSplit());

  tabs::TabCollectionHandle group_handle;
  base::flat_set<tabs::TabHandle> standalone_tabs;

  EXPECT_FALSE(AgentTabGroupCoordinator::CanPullTabIntoGroup(profile(), tab0,
                                                             group_handle));
  EXPECT_TRUE(coordinator()->SyncConversation(kAgentId, "conv-1", u"Title",
                                              {tab0->GetHandle()}, group_handle,
                                              standalone_tabs));

  EXPECT_TRUE(tab0->IsSplit());
  EXPECT_EQ(split_id, tab0->GetSplit());
  EXPECT_EQ(split_id, tab1->GetSplit());
  EXPECT_FALSE(tab0->GetGroup().has_value());
  EXPECT_EQ(tabs::TabCollectionHandle::Null(), group_handle);
  EXPECT_THAT(standalone_tabs,
              testing::UnorderedElementsAre(tab0->GetHandle()));
}

TEST_F(AgentTabGroupCoordinatorTest,
       SkipsAlreadyGroupedTabAndTracksStandalone) {
  TestWindow window(profile());
  tabs::TabInterface* grouped_tab = window.AppendTab(profile());
  const tab_groups::TabGroupId existing_group =
      window.tab_strip_model.AddToNewGroup({0});

  tabs::TabCollectionHandle group_handle;
  base::flat_set<tabs::TabHandle> standalone_tabs;

  EXPECT_FALSE(AgentTabGroupCoordinator::CanPullTabIntoGroup(
      profile(), grouped_tab, group_handle));
  EXPECT_TRUE(coordinator()->SyncConversation(kAgentId, "conv-1", u"Title",
                                              {grouped_tab->GetHandle()},
                                              group_handle, standalone_tabs));

  EXPECT_EQ(existing_group, grouped_tab->GetGroup());
  EXPECT_EQ(tabs::TabCollectionHandle::Null(), group_handle);
  EXPECT_THAT(standalone_tabs,
              testing::UnorderedElementsAre(grouped_tab->GetHandle()));
}

TEST_F(AgentTabGroupCoordinatorTest,
       SkipsEphemeralGroupTabAndRejectsEphemeralHandle) {
  base::test::ScopedFeatureList feature_list(features::kTabGroupsFocusing);
  TestWindow window(profile());
  tabs::TabInterface* tab0 = window.AppendTab(profile());
  tabs::TabInterface* tab1 = window.AppendTab(profile());
  const tab_groups::TabGroupId ephemeral_id =
      window.tab_strip_model.EnterFocusMode({0});
  TabGroup* ephemeral_group =
      window.tab_strip_model.group_model()->GetTabGroup(ephemeral_id);
  ASSERT_TRUE(ephemeral_group);
  ASSERT_TRUE(ephemeral_group->is_ephemeral());

  const tabs::TabCollectionHandle ephemeral_handle =
      ephemeral_group->GetCollectionHandle();
  EXPECT_EQ(std::nullopt, AgentTabGroupCoordinator::ResolveLiveTabGroup(
                              profile(), ephemeral_handle));
  EXPECT_FALSE(AgentTabGroupCoordinator::CanPullTabIntoGroup(profile(), tab1,
                                                             ephemeral_handle));

  // Creating a new group in a focused window would forcibly exit Focus Mode,
  // so ungrouped background tabs must also be left standalone.
  EXPECT_FALSE(AgentTabGroupCoordinator::CanPullTabIntoGroup(
      profile(), tab1, tabs::TabCollectionHandle::Null()));

  tabs::TabCollectionHandle group_handle;
  base::flat_set<tabs::TabHandle> standalone_tabs;
  EXPECT_FALSE(AgentTabGroupCoordinator::CanPullTabIntoGroup(profile(), tab0,
                                                             group_handle));
  EXPECT_TRUE(coordinator()->SyncConversation(
      kAgentId, "conv-1", u"Title", {tab0->GetHandle(), tab1->GetHandle()},
      group_handle, standalone_tabs));
  EXPECT_EQ(ephemeral_id, tab0->GetGroup());
  EXPECT_FALSE(tab1->GetGroup().has_value());
  EXPECT_EQ(ephemeral_id, window.tab_strip_model.GetFocusedGroup());
  EXPECT_EQ(tabs::TabCollectionHandle::Null(), group_handle);
  EXPECT_THAT(standalone_tabs, testing::UnorderedElementsAre(
                                   tab0->GetHandle(), tab1->GetHandle()));
}

TEST_F(AgentTabGroupCoordinatorTest,
       SkipsUnsupportedNonNormalNonEditableDifferentProfileAndClosingStrip) {
  // Non-normal (popup) window.
  TestWindow popup(profile(), BrowserWindowInterface::TYPE_POPUP);
  tabs::TabInterface* popup_tab = popup.AppendTab(profile());
  EXPECT_FALSE(AgentTabGroupCoordinator::CanPullTabIntoGroup(
      profile(), popup_tab, tabs::TabCollectionHandle::Null()));

  // Tab strip that does not support tab groups.
  TestWindow no_groups(profile(), BrowserWindowInterface::TYPE_NORMAL,
                       /*supports_tab_groups=*/false);
  tabs::TabInterface* no_groups_tab = no_groups.AppendTab(profile());
  EXPECT_FALSE(AgentTabGroupCoordinator::CanPullTabIntoGroup(
      profile(), no_groups_tab, tabs::TabCollectionHandle::Null()));

  // Non-editable tab strip (e.g. during active drag).
  TestWindow non_editable(profile());
  tabs::TabInterface* drag_tab = non_editable.AppendTab(profile());
  non_editable.delegate.set_editable(false);
  EXPECT_FALSE(AgentTabGroupCoordinator::CanPullTabIntoGroup(
      profile(), drag_tab, tabs::TabCollectionHandle::Null()));

  // Tab belonging to another profile.
  TestingProfile other_profile;
  TestWindow other_window(&other_profile);
  tabs::TabInterface* other_profile_tab =
      other_window.AppendTab(&other_profile);
  EXPECT_FALSE(AgentTabGroupCoordinator::CanPullTabIntoGroup(
      profile(), other_profile_tab, tabs::TabCollectionHandle::Null()));

  // Window scheduled for deletion.
  TestWindow deleting_window(profile());
  deleting_window.AppendTab(profile());
  const tab_groups::TabGroupId deleting_group_id =
      deleting_window.tab_strip_model.AddToNewGroup({0});
  tabs::TabInterface* deleting_ungrouped = deleting_window.AppendTab(profile());
  const tabs::TabCollectionHandle deleting_group_handle =
      deleting_window.tab_strip_model.group_model()
          ->GetTabGroup(deleting_group_id)
          ->GetCollectionHandle();
  ON_CALL(deleting_window.browser, IsDeleteScheduled())
      .WillByDefault(Return(true));
  EXPECT_EQ(std::nullopt, AgentTabGroupCoordinator::ResolveLiveTabGroup(
                              profile(), deleting_group_handle));
  EXPECT_FALSE(AgentTabGroupCoordinator::CanPullTabIntoGroup(
      profile(), deleting_ungrouped, tabs::TabCollectionHandle::Null()));

  // Tab strip currently closing all tabs.
  class ClosingAllObserver : public TabStripModelObserver {
   public:
    ClosingAllObserver(Profile* profile, tabs::TabHandle tab_handle)
        : profile_(profile), tab_handle_(tab_handle) {}

    void WillCloseAllTabs(TabStripModel* tab_strip_model) override {
      observed_closing_all_ = tab_strip_model->closing_all();
      can_pull_during_close_ = AgentTabGroupCoordinator::CanPullTabIntoGroup(
          profile_, tab_handle_.Get(), tabs::TabCollectionHandle::Null());
    }

    bool observed_closing_all() const { return observed_closing_all_; }
    bool can_pull_during_close() const { return can_pull_during_close_; }

   private:
    raw_ptr<Profile> profile_;
    tabs::TabHandle tab_handle_;
    bool observed_closing_all_ = false;
    bool can_pull_during_close_ = true;
  };

  TestWindow closing_window(profile());
  tabs::TabInterface* closing_tab = closing_window.AppendTab(profile());
  ClosingAllObserver observer(profile(), closing_tab->GetHandle());
  closing_window.tab_strip_model.AddObserver(&observer);
  closing_window.tab_strip_model.CloseAllTabs();
  closing_window.tab_strip_model.RemoveObserver(&observer);
  EXPECT_TRUE(observer.observed_closing_all());
  EXPECT_FALSE(observer.can_pull_during_close());
}

TEST_F(AgentTabGroupCoordinatorTest, DoesNotRegroupManuallyUngroupedTab) {
  TestWindow window(profile());
  tabs::TabInterface* tab1 = window.AppendTab(profile());
  tabs::TabInterface* tab2 = window.AppendTab(profile());
  tabs::TabInterface* tab3 = window.AppendTab(profile());

  tabs::TabCollectionHandle group_handle;
  base::flat_set<tabs::TabHandle> standalone_tabs;

  ASSERT_TRUE(coordinator()->SyncConversation(
      kAgentId, "conv-1", u"Task", {tab1->GetHandle(), tab2->GetHandle()},
      group_handle, standalone_tabs));
  const tab_groups::TabGroupId group_id = tab1->GetGroup().value();
  ASSERT_EQ(group_id, tab2->GetGroup());

  // User manually drags `tab1` out of the group.
  window.tab_strip_model.RemoveFromGroup(
      {window.tab_strip_model.GetIndexOfTab(tab1)});
  ASSERT_FALSE(tab1->GetGroup().has_value());

  // Adding a third tab joins the group, while `tab1` stays ungrouped.
  coordinator()->SyncConversation(
      kAgentId, "conv-1", u"Task",
      {tab1->GetHandle(), tab2->GetHandle(), tab3->GetHandle()}, group_handle,
      standalone_tabs);
  EXPECT_FALSE(tab1->GetGroup().has_value());
  EXPECT_EQ(group_id, tab2->GetGroup());
  EXPECT_EQ(group_id, tab3->GetGroup());
  EXPECT_TRUE(standalone_tabs.empty());
}

TEST_F(AgentTabGroupCoordinatorTest,
       TabAlreadyInConversationGroupIsNotTrackedStandalone) {
  TestWindow window(profile());
  tabs::TabInterface* tab1 = window.AppendTab(profile());

  tabs::TabCollectionHandle group_handle;
  base::flat_set<tabs::TabHandle> standalone_tabs;

  ASSERT_TRUE(coordinator()->SyncConversation(kAgentId, "conv-1", u"Task",
                                              {tab1->GetHandle()}, group_handle,
                                              standalone_tabs));
  const tabs::TabCollectionHandle initial_handle = group_handle;

  // Simulate stopping the task and starting a new task on the same tab while it
  // is still inside the conversation's tab group.
  coordinator()->ClearConversationState(kAgentId, "conv-1");
  EXPECT_FALSE(coordinator()->SyncConversation(kAgentId, "conv-1", u"Task 2",
                                               {tab1->GetHandle()},
                                               group_handle, standalone_tabs));
  EXPECT_EQ(initial_handle, group_handle);
  EXPECT_TRUE(standalone_tabs.empty());
}

TEST_F(AgentTabGroupCoordinatorTest,
       DissolvedGroupResetsHandleAndAllowsFreshGroup) {
  TestWindow window(profile());
  tabs::TabInterface* tab1 = window.AppendTab(profile());
  tabs::TabInterface* tab2 = window.AppendTab(profile());

  tabs::TabCollectionHandle group_handle;
  base::flat_set<tabs::TabHandle> standalone_tabs;

  ASSERT_TRUE(coordinator()->SyncConversation(kAgentId, "conv-1", u"First",
                                              {tab1->GetHandle()}, group_handle,
                                              standalone_tabs));
  const tabs::TabCollectionHandle old_handle = group_handle;

  // Dissolving the entire group destroys its TabGroupTabCollection.
  window.tab_strip_model.RemoveFromGroup(
      {window.tab_strip_model.GetIndexOfTab(tab1)});
  ASSERT_EQ(nullptr, old_handle.Get());

  // Syncing with a newly added write tab resets the destroyed handle and
  // creates a fresh group for `tab2` without re-grouping `tab1`.
  EXPECT_TRUE(coordinator()->SyncConversation(
      kAgentId, "conv-1", u"Second", {tab1->GetHandle(), tab2->GetHandle()},
      group_handle, standalone_tabs));
  EXPECT_NE(tabs::TabCollectionHandle::Null(), group_handle);
  EXPECT_NE(old_handle, group_handle);
  EXPECT_FALSE(tab1->GetGroup().has_value());
  ASSERT_TRUE(tab2->GetGroup().has_value());
  EXPECT_TRUE(standalone_tabs.empty());
}

TEST_F(AgentTabGroupCoordinatorTest, ClosingGroupBlocksMutations) {
  TestWindow window(profile());
  tabs::TabInterface* tab1 = window.AppendTab(profile());
  tabs::TabInterface* tab2 = window.AppendTab(profile());

  tabs::TabCollectionHandle group_handle;
  base::flat_set<tabs::TabHandle> standalone_tabs;

  ASSERT_TRUE(coordinator()->SyncConversation(kAgentId, "conv-1", u"Task",
                                              {tab1->GetHandle()}, group_handle,
                                              standalone_tabs));
  TabGroup* group = window.tab_strip_model.group_model()->GetTabGroup(
      tab1->GetGroup().value());
  ASSERT_TRUE(group);
  group->SetGroupIsClosing(true);

  EXPECT_EQ(std::nullopt, AgentTabGroupCoordinator::ResolveLiveTabGroup(
                              profile(), group_handle));
  EXPECT_FALSE(AgentTabGroupCoordinator::CanPullTabIntoGroup(profile(), tab2,
                                                             group_handle));
  EXPECT_TRUE(coordinator()->SyncConversation(
      kAgentId, "conv-1", u"Task", {tab1->GetHandle(), tab2->GetHandle()},
      group_handle, standalone_tabs));
  EXPECT_FALSE(tab2->GetGroup().has_value());
  EXPECT_THAT(standalone_tabs,
              testing::UnorderedElementsAre(tab2->GetHandle()));
}

TEST_F(AgentTabGroupCoordinatorTest,
       RevokingAndRegrantingWriteAccessReevaluatesTab) {
  TestWindow window(profile());
  tabs::TabInterface* tab1 = window.AppendTab(profile());
  tabs::TabInterface* pinned_tab = window.AppendTab(profile());
  window.tab_strip_model.SetTabPinned(1, true);

  tabs::TabCollectionHandle group_handle;
  base::flat_set<tabs::TabHandle> standalone_tabs;

  ASSERT_TRUE(coordinator()->SyncConversation(
      kAgentId, "conv-1", u"Task", {tab1->GetHandle(), pinned_tab->GetHandle()},
      group_handle, standalone_tabs));
  EXPECT_THAT(standalone_tabs,
              testing::UnorderedElementsAre(pinned_tab->GetHandle()));

  // Revoking write access prunes both `standalone_tabs` and processed tracking.
  EXPECT_TRUE(coordinator()->SyncConversation(kAgentId, "conv-1", u"Task",
                                              {tab1->GetHandle()}, group_handle,
                                              standalone_tabs));
  EXPECT_TRUE(standalone_tabs.empty());

  // Re-granting while still pinned restores the tab to `standalone_tabs`.
  EXPECT_TRUE(coordinator()->SyncConversation(
      kAgentId, "conv-1", u"Task", {tab1->GetHandle(), pinned_tab->GetHandle()},
      group_handle, standalone_tabs));
  EXPECT_THAT(standalone_tabs,
              testing::UnorderedElementsAre(pinned_tab->GetHandle()));

  // Revoking, unpinning, and re-granting pulls the tab into the group.
  ASSERT_TRUE(coordinator()->SyncConversation(kAgentId, "conv-1", u"Task",
                                              {tab1->GetHandle()}, group_handle,
                                              standalone_tabs));
  window.tab_strip_model.SetTabPinned(
      window.tab_strip_model.GetIndexOfTab(pinned_tab), false);
  coordinator()->SyncConversation(kAgentId, "conv-1", u"Task",
                                  {tab1->GetHandle(), pinned_tab->GetHandle()},
                                  group_handle, standalone_tabs);
  EXPECT_EQ(tab1->GetGroup(), pinned_tab->GetGroup());
  EXPECT_TRUE(standalone_tabs.empty());
}

TEST_F(AgentTabGroupCoordinatorTest, ClearAgentStateAndClearAllState) {
  TestWindow window(profile());
  tabs::TabInterface* tab1 = window.AppendTab(profile());
  tabs::TabInterface* tab2 = window.AppendTab(profile());
  const extensions::ExtensionId kOtherAgentId = std::string(32, 'b');

  tabs::TabCollectionHandle group_a;
  base::flat_set<tabs::TabHandle> standalone_a;
  ASSERT_TRUE(coordinator()->SyncConversation(
      kAgentId, "conv-a", u"A", {tab1->GetHandle()}, group_a, standalone_a));
  tabs::TabCollectionHandle group_b;
  base::flat_set<tabs::TabHandle> standalone_b;
  ASSERT_TRUE(coordinator()->SyncConversation(kOtherAgentId, "conv-b", u"B",
                                              {tab2->GetHandle()}, group_b,
                                              standalone_b));

  // Manually ungroup both tabs.
  window.tab_strip_model.RemoveFromGroup(
      {window.tab_strip_model.GetIndexOfTab(tab1),
       window.tab_strip_model.GetIndexOfTab(tab2)});

  // Clearing only `kAgentId` resets `conv-a` without affecting `kOtherAgentId`.
  coordinator()->ClearAgentState(kAgentId);
  coordinator()->SyncConversation(kAgentId, "conv-a", u"A2",
                                  {tab1->GetHandle()}, group_a, standalone_a);
  coordinator()->SyncConversation(kOtherAgentId, "conv-b", u"B2",
                                  {tab2->GetHandle()}, group_b, standalone_b);
  EXPECT_TRUE(tab1->GetGroup().has_value());
  EXPECT_FALSE(tab2->GetGroup().has_value());

  // `ClearAllState()` resets `kOtherAgentId` too.
  coordinator()->ClearAllState();
  coordinator()->SyncConversation(kOtherAgentId, "conv-b", u"B3",
                                  {tab2->GetHandle()}, group_b, standalone_b);
  EXPECT_TRUE(tab2->GetGroup().has_value());
}

TEST_F(AgentTabGroupCoordinatorTest,
       ObserverReentrancyAndClearDuringSyncAreSafe) {
  class ReentrantObserver : public TabStripModelObserver {
   public:
    ReentrantObserver(AgentTabGroupCoordinator* coordinator,
                      extensions::ExtensionId agent_id,
                      tabs::TabCollectionHandle* group_handle,
                      base::flat_set<tabs::TabHandle>* standalone_tabs)
        : coordinator_(coordinator),
          agent_id_(std::move(agent_id)),
          group_handle_(group_handle),
          standalone_tabs_(standalone_tabs) {}

    void OnTabGroupAdded(const tab_groups::TabGroupId& group) override {
      reentrant_sync_result_ =
          coordinator_->SyncConversation(agent_id_, "conv-1", u"Reentrant", {},
                                         *group_handle_, *standalone_tabs_);
      if (clear_all_on_add_) {
        coordinator_->ClearAllState();
      }
    }

    void set_clear_all_on_add(bool clear) { clear_all_on_add_ = clear; }
    std::optional<bool> reentrant_sync_result() const {
      return reentrant_sync_result_;
    }

   private:
    raw_ptr<AgentTabGroupCoordinator> coordinator_;
    extensions::ExtensionId agent_id_;
    raw_ptr<tabs::TabCollectionHandle> group_handle_;
    raw_ptr<base::flat_set<tabs::TabHandle>> standalone_tabs_;
    bool clear_all_on_add_ = false;
    std::optional<bool> reentrant_sync_result_;
  };

  TestWindow window(profile());
  tabs::TabInterface* tab1 = window.AppendTab(profile());
  tabs::TabInterface* tab2 = window.AppendTab(profile());

  tabs::TabCollectionHandle group_handle;
  base::flat_set<tabs::TabHandle> standalone_tabs;
  ReentrantObserver observer(coordinator(), kAgentId, &group_handle,
                             &standalone_tabs);
  observer.set_clear_all_on_add(true);
  window.tab_strip_model.AddObserver(&observer);

  coordinator()->SyncConversation(kAgentId, "conv-1", u"",
                                  {tab1->GetHandle(), tab2->GetHandle()},
                                  group_handle, standalone_tabs);
  window.tab_strip_model.RemoveObserver(&observer);

  EXPECT_EQ(std::optional<bool>(false), observer.reentrant_sync_result());
  // Because the observer cleared coordinator state during the first tab's
  // AddToNewGroup(), the loop stops cleanly instead of grouping the second tab
  // or dereferencing an invalidated flat_map entry.
  EXPECT_TRUE(tab1->GetGroup().has_value());
  EXPECT_FALSE(tab2->GetGroup().has_value());
}

TEST_F(AgentTabGroupCoordinatorTest, ResolveLiveTabGroupRejectionPaths) {
  EXPECT_EQ(std::nullopt, AgentTabGroupCoordinator::ResolveLiveTabGroup(
                              nullptr, tabs::TabCollectionHandle::Null()));
  EXPECT_EQ(std::nullopt, AgentTabGroupCoordinator::ResolveLiveTabGroup(
                              profile(), tabs::TabCollectionHandle::Null()));

  // Non-GROUP collection handle (split tab collection).
  TestWindow window(profile());
  tabs::TabInterface* tab0 = window.AppendTab(profile());
  window.AppendTab(profile());
  window.tab_strip_model.ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  window.tab_strip_model.AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kToolbarButton);
  ASSERT_TRUE(tab0->IsSplit());
  const tabs::TabCollectionHandle split_handle =
      tab0->GetParentCollection()->GetHandle();
  EXPECT_EQ(std::nullopt, AgentTabGroupCoordinator::ResolveLiveTabGroup(
                              profile(), split_handle));

  // Different profile's group.
  TestingProfile other_profile;
  TestWindow other_window(&other_profile);
  other_window.AppendTab(&other_profile);
  const tab_groups::TabGroupId other_group_id =
      other_window.tab_strip_model.AddToNewGroup({0});
  const tabs::TabCollectionHandle other_group_handle =
      other_window.tab_strip_model.group_model()
          ->GetTabGroup(other_group_id)
          ->GetCollectionHandle();
  EXPECT_EQ(std::nullopt, AgentTabGroupCoordinator::ResolveLiveTabGroup(
                              profile(), other_group_handle));
}

}  // namespace
}  // namespace agents
