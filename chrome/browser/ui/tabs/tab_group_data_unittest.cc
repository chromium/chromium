// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/tab_group_data.h"

#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "base/functional/bind.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/tab_ui_helper.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_profile.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_group_tab_collection.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/models/image_model.h"
#include "ui/gfx/image/image_unittest_util.h"

namespace tabs {
namespace {

using ::testing::NiceMock;
using ::testing::Return;

class TabGroupDataObserverTest : public testing::Test {
 protected:
  TabGroupDataObserverTest() {
    feature_list_.InitAndEnableFeature(features::kAgents);
    profile_ = std::make_unique<TestingProfile>();
    tab_strip_model_ =
        std::make_unique<TabStripModel>(&delegate_, profile_.get());
    ON_CALL(browser_, GetProfile()).WillByDefault(Return(profile_.get()));
    ON_CALL(std::as_const(browser_), GetProfile())
        .WillByDefault(Return(profile_.get()));
    ON_CALL(browser_, GetType())
        .WillByDefault(Return(BrowserWindowInterface::TYPE_NORMAL));
    ON_CALL(browser_, GetTabStripModel())
        .WillByDefault(Return(tab_strip_model_.get()));
    ON_CALL(std::as_const(browser_), GetTabStripModel())
        .WillByDefault(Return(tab_strip_model_.get()));
    delegate_.SetBrowserWindowInterface(&browser_);
  }

  ~TabGroupDataObserverTest() override {
    tab_ui_helpers_.clear();
    tab_strip_model_->CloseAllTabs();
  }

  TabInterface* AppendTab() {
    auto tab = std::make_unique<TabModel>(
        content::WebContents::Create(
            content::WebContents::CreateParams(profile_.get())),
        tab_strip_model_.get());
    TabInterface* raw_tab = tab.get();
    tab_strip_model_->AppendTab(std::move(tab), /*foreground=*/true);
    tab_ui_helpers_.push_back(std::make_unique<TabUIHelper>(*raw_tab));
    return raw_tab;
  }

  TestingProfile* profile() { return profile_.get(); }
  TabStripModel* tab_strip_model() { return tab_strip_model_.get(); }

 private:
  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  const TabModel::PreventFeatureInitializationForTesting prevent_;
  std::unique_ptr<TestingProfile> profile_;
  NiceMock<MockBrowserWindowInterface> browser_;
  TestTabStripModelDelegate delegate_;
  std::unique_ptr<TabStripModel> tab_strip_model_;
  std::vector<std::unique_ptr<TabUIHelper>> tab_ui_helpers_;
};

TEST_F(TabGroupDataObserverTest, TracksAgentIconOnLinkUpdateAndRemoval) {
  AppendTab();
  const tab_groups::TabGroupId group_id = tab_strip_model()->AddToNewGroup({0});
  TabGroup* group = tab_strip_model()->group_model()->GetTabGroup(group_id);
  ASSERT_NE(nullptr, group);

  agents::AgentService* service =
      agents::AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);

  TabGroupDataObserver observer(group);
  EXPECT_TRUE(observer.tab_group_data().agent_icon.IsEmpty());

  int notify_count = 0;
  base::CallbackListSubscription subscription =
      observer.RegisterTabGroupDataChangedCallback(
          base::BindRepeating([](int* count) { ++(*count); }, &notify_count));

  // Linking the group's collection handle to an agent populates `agent_icon`
  // and notifies subscribers.
  const ui::ImageModel first_icon =
      ui::ImageModel::FromImage(gfx::test::CreateImage(16, 16));
  agents::Agent agent(std::string(32, 'a'));
  agent.icon = first_icon;
  agents::Agent::Conversation conv;
  conv.id = "conv-1";
  conv.tab_group_handle = group->GetCollectionHandle();
  agent.conversations.push_back(std::move(conv));

  service->SetAgentsForTesting({agent});
  EXPECT_EQ(1, notify_count);
  EXPECT_EQ(first_icon, observer.tab_group_data().agent_icon);

  // Updating the agent's icon (for example, after async extension icon load)
  // propagates to `TabGroupData` and notifies subscribers.
  const ui::ImageModel updated_icon =
      ui::ImageModel::FromImage(gfx::test::CreateImage(24, 24));
  agent.icon = updated_icon;
  service->SetAgentsForTesting({agent});
  EXPECT_EQ(2, notify_count);
  EXPECT_EQ(updated_icon, observer.tab_group_data().agent_icon);

  // Unrelated updates that leave `agent_icon` unchanged do not notify.
  agent.title = u"Renamed";
  service->SetAgentsForTesting({agent});
  EXPECT_EQ(2, notify_count);

  // Removing the agent clears `agent_icon` and notifies subscribers.
  service->SetAgentsForTesting({});
  EXPECT_EQ(3, notify_count);
  EXPECT_TRUE(observer.tab_group_data().agent_icon.IsEmpty());
}

TEST_F(TabGroupDataObserverTest, InitializesAgentIconForAlreadyLinkedGroup) {
  AppendTab();
  const tab_groups::TabGroupId group_id = tab_strip_model()->AddToNewGroup({0});
  TabGroup* group = tab_strip_model()->group_model()->GetTabGroup(group_id);
  ASSERT_NE(nullptr, group);

  agents::AgentService* service =
      agents::AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);

  const ui::ImageModel icon =
      ui::ImageModel::FromImage(gfx::test::CreateImage(16, 16));
  agents::Agent agent(std::string(32, 'b'));
  agent.icon = icon;
  agents::Agent::Conversation conv;
  conv.id = "conv-1";
  conv.tab_group_handle = group->GetCollectionHandle();
  agent.conversations.push_back(std::move(conv));
  service->SetAgentsForTesting({agent});

  TabGroupDataObserver observer(group);
  EXPECT_EQ(icon, observer.tab_group_data().agent_icon);
}

TEST_F(TabGroupDataObserverTest, LazilyObservesAgentServiceOnGroupChanged) {
  AppendTab();
  AppendTab();

  const tab_groups::TabGroupId group_id = tab_strip_model()->AddToNewGroup({0});
  // Detach the group so `GetFirstTab()` returns nullptr at construction time,
  // deferring `AgentService` observation until `OnGroupChanged()` fires after
  // the group is back in a live `TabStripModel`.
  std::unique_ptr<DetachedTabCollection> detached =
      tab_strip_model()->DetachTabGroupForInsertion(group_id);
  TabGroup* group =
      std::get<std::unique_ptr<TabGroupTabCollection>>(detached->collection_)
          ->GetTabGroup();
  ASSERT_NE(nullptr, group);
  ASSERT_EQ(nullptr, group->GetFirstTab());

  agents::AgentService* service =
      agents::AgentServiceFactory::GetForProfile(profile());
  ASSERT_NE(nullptr, service);

  const ui::ImageModel first_icon =
      ui::ImageModel::FromImage(gfx::test::CreateImage(16, 16));
  agents::Agent agent(std::string(32, 'c'));
  agent.icon = first_icon;
  agents::Agent::Conversation conv;
  conv.id = "conv-1";
  conv.tab_group_handle = group->GetCollectionHandle();
  agent.conversations.push_back(std::move(conv));
  service->SetAgentsForTesting({agent});

  TabGroupDataObserver observer(group);
  EXPECT_TRUE(observer.tab_group_data().agent_icon.IsEmpty());

  tab_strip_model()->InsertDetachedTabGroupAt(std::move(detached), 0);
  tab_strip_model()->AddToExistingGroup({1}, group_id);
  EXPECT_EQ(first_icon, observer.tab_group_data().agent_icon);

  const ui::ImageModel updated_icon =
      ui::ImageModel::FromImage(gfx::test::CreateImage(24, 24));
  agent.icon = updated_icon;
  service->SetAgentsForTesting({agent});
  EXPECT_EQ(updated_icon, observer.tab_group_data().agent_icon);
}

TEST_F(TabGroupDataObserverTest, LeavesAgentIconEmptyWhenAgentServiceIsNull) {
  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_EQ(nullptr, agents::AgentServiceFactory::GetForProfile(otr_profile));

  NiceMock<MockBrowserWindowInterface> otr_browser;
  TestTabStripModelDelegate otr_delegate;
  TabStripModel otr_strip(&otr_delegate, otr_profile);
  ON_CALL(otr_browser, GetProfile()).WillByDefault(Return(otr_profile));
  ON_CALL(std::as_const(otr_browser), GetProfile())
      .WillByDefault(Return(otr_profile));
  ON_CALL(otr_browser, GetType())
      .WillByDefault(Return(BrowserWindowInterface::TYPE_NORMAL));
  ON_CALL(otr_browser, GetTabStripModel()).WillByDefault(Return(&otr_strip));
  ON_CALL(std::as_const(otr_browser), GetTabStripModel())
      .WillByDefault(Return(&otr_strip));
  otr_delegate.SetBrowserWindowInterface(&otr_browser);

  auto tab = std::make_unique<TabModel>(
      content::WebContents::Create(
          content::WebContents::CreateParams(otr_profile)),
      &otr_strip);
  TabInterface* raw_tab = tab.get();
  otr_strip.AppendTab(std::move(tab), /*foreground=*/true);
  auto ui_helper = std::make_unique<TabUIHelper>(*raw_tab);

  const tab_groups::TabGroupId group_id = otr_strip.AddToNewGroup({0});
  TabGroup* group = otr_strip.group_model()->GetTabGroup(group_id);
  ASSERT_NE(nullptr, group);

  {
    TabGroupDataObserver observer(group);
    EXPECT_TRUE(observer.tab_group_data().agent_icon.IsEmpty());
  }

  ui_helper.reset();
  otr_strip.CloseAllTabs();
}

}  // namespace
}  // namespace tabs
