// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_button_click_handler.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/scoped_observation.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/side_panel/mock_side_panel_ui.h"
#include "chrome/test/base/testing_profile.h"
#include "components/prefs/pref_service.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "extensions/common/extension_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"

namespace agents {
namespace {

using ::testing::_;

constexpr char kExtensionId[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";

class RecordingActionObserver : public AgentService::Observer {
 public:
  void OnAgentsChanged() override {}
  void OnFlyoutAction(const extensions::ExtensionId& extension_id,
                      const AgentService::FlyoutAction& action) override {
    last_flyout_action_ = action;
  }
  void OnEntryPointAction(
      const extensions::ExtensionId& extension_id,
      const AgentService::EntryPointAction& action) override {
    last_entry_point_action_ = action;
  }

  const std::optional<AgentService::FlyoutAction>& last_flyout_action() const {
    return last_flyout_action_;
  }
  const std::optional<AgentService::EntryPointAction>& last_entry_point_action()
      const {
    return last_entry_point_action_;
  }

 private:
  std::optional<AgentService::FlyoutAction> last_flyout_action_;
  std::optional<AgentService::EntryPointAction> last_entry_point_action_;
};

class AgentButtonClickHandlerTest : public testing::Test {
 protected:
  void SetUp() override {
    profile_ = std::make_unique<TestingProfile>();
    service_ = std::make_unique<AgentService>(profile_.get());
    Agent agent(kExtensionId);
    agent.title = u"Agent A";
    service_->SetAgentsForTesting({std::move(agent)});
    observation_.Observe(service_.get());
    ON_CALL(browser_, GetProfile())
        .WillByDefault(testing::Return(profile_.get()));
    ON_CALL(browser_, GetSessionID())
        .WillByDefault(testing::ReturnRef(session_id_));
    ON_CALL(browser_, GetUnownedUserDataHost())
        .WillByDefault(testing::ReturnRef(user_data_host_));
  }

  void AddUnseenFinishedConversation(std::string id = "done") {
    Agent::Conversation conversation;
    conversation.id = std::move(id);
    conversation.status = Agent::Conversation::Status::kFinished;
    ASSERT_TRUE(service_->SetConversations(kExtensionId, {conversation}));
    ASSERT_EQ(Agent::Status::kUnseenCompleted,
              service_->GetAgent(kExtensionId)->GetStatus());
  }

  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<AgentService> service_;
  RecordingActionObserver observer_;
  base::ScopedObservation<AgentService, AgentService::Observer> observation_{
      &observer_};
  ui::UnownedUserDataHost user_data_host_;
  const SessionID session_id_ = SessionID::NewUnique();
  testing::NiceMock<MockBrowserWindowInterface> browser_;
};

TEST_F(AgentButtonClickHandlerTest,
       SuppressFlyoutToggleAppliesOnlyToOpenFlyout) {
  int close_count = 0;
  int toggle_count = 0;
  auto close = [&] { ++close_count; };
  auto toggle = [&] { ++toggle_count; };

  DispatchAgentButtonClick(&browser_, *service_, kExtensionId,
                           {.suppress_flyout_toggle = true}, close, toggle);
  EXPECT_EQ(1, close_count);
  EXPECT_EQ(0, toggle_count);

  DispatchAgentButtonClick(&browser_, *service_, kExtensionId, {}, close,
                           toggle);
  EXPECT_EQ(1, close_count);
  EXPECT_EQ(1, toggle_count);

  profile_->GetPrefs()->SetInteger(
      prefs::kAgentsLeftClickAction,
      static_cast<int>(prefs::LeftClickAction::kNewFullScreenChat));
  AddUnseenFinishedConversation();
  DispatchAgentButtonClick(&browser_, *service_, kExtensionId,
                           {.suppress_flyout_toggle = true}, close, toggle);
  EXPECT_EQ(2, close_count);
  EXPECT_EQ(1, toggle_count);
  EXPECT_EQ(Agent::Status::kIdle,
            service_->GetAgent(kExtensionId)->GetStatus());
  ASSERT_TRUE(observer_.last_flyout_action());
  EXPECT_EQ(AgentService::FlyoutAction::Type::kNewConversation,
            observer_.last_flyout_action()->type);
  ASSERT_TRUE(observer_.last_entry_point_action());
  EXPECT_EQ(AgentService::EntryPointAction::Type::kNewConversation,
            observer_.last_entry_point_action()->type);
  EXPECT_EQ(session_id_.id(), observer_.last_entry_point_action()->window_id);
}

TEST_F(AgentButtonClickHandlerTest, DisabledFlyoutClosesAndNotifiesClick) {
  int close_count = 0;
  int toggle_count = 0;
  DispatchAgentButtonClick(
      &browser_, *service_, kExtensionId, {.flyout_disabled = true},
      [&] { ++close_count; }, [&] { ++toggle_count; });

  EXPECT_EQ(1, close_count);
  EXPECT_EQ(0, toggle_count);
  EXPECT_FALSE(observer_.last_flyout_action().has_value());
  ASSERT_TRUE(observer_.last_entry_point_action());
  EXPECT_EQ(AgentService::EntryPointAction::Type::kClick,
            observer_.last_entry_point_action()->type);
  EXPECT_EQ(session_id_.id(), observer_.last_entry_point_action()->window_id);
}

TEST_F(AgentButtonClickHandlerTest,
       ActiveSidePanelClosesOrFallsThroughWhenMissing) {
  int close_count = 0;
  int toggle_count = 0;
  auto close = [&] { ++close_count; };
  auto toggle = [&] { ++toggle_count; };

  {
    MockSidePanelUI side_panel_ui(browser_.GetUnownedUserDataHost());
    AddUnseenFinishedConversation();
    EXPECT_CALL(side_panel_ui, Close(_, _));
    DispatchAgentButtonClick(&browser_, *service_, kExtensionId,
                             {.is_side_panel_active = true}, close, toggle);
    EXPECT_EQ(1, close_count);
    EXPECT_EQ(0, toggle_count);
    EXPECT_EQ(Agent::Status::kIdle,
              service_->GetAgent(kExtensionId)->GetStatus());
  }

  // With no SidePanelUI attached, fall through to the left-click action.
  AddUnseenFinishedConversation("done-2");
  DispatchAgentButtonClick(&browser_, *service_, kExtensionId,
                           {.is_side_panel_active = true}, close, toggle);
  EXPECT_EQ(2, close_count);
  EXPECT_EQ(1, toggle_count);
  EXPECT_EQ(Agent::Status::kIdle,
            service_->GetAgent(kExtensionId)->GetStatus());
}

TEST_F(AgentButtonClickHandlerTest, ChatAboutCurrentTabForwardsActiveTabId) {
  content::RenderViewHostTestEnabler rvh_test_enabler;
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  sessions::SessionTabHelper::CreateForWebContents(web_contents.get(),
                                                   base::NullCallback());
  const SessionID expected_tab_id =
      sessions::SessionTabHelper::IdForTab(web_contents.get());
  ASSERT_TRUE(expected_tab_id.is_valid());

  tabs::MockTabInterface mock_tab;
  ON_CALL(mock_tab, GetContents())
      .WillByDefault(testing::Return(web_contents.get()));
  ON_CALL(browser_, GetActiveTabInterface())
      .WillByDefault(testing::Return(&mock_tab));

  profile_->GetPrefs()->SetInteger(
      prefs::kAgentsLeftClickAction,
      static_cast<int>(prefs::LeftClickAction::kChatAboutCurrentTab));
  AddUnseenFinishedConversation();

  int close_count = 0;
  int toggle_count = 0;
  DispatchAgentButtonClick(
      &browser_, *service_, kExtensionId, {}, [&] { ++close_count; },
      [&] { ++toggle_count; });

  EXPECT_EQ(1, close_count);
  EXPECT_EQ(0, toggle_count);
  EXPECT_EQ(Agent::Status::kIdle,
            service_->GetAgent(kExtensionId)->GetStatus());
  ASSERT_TRUE(observer_.last_flyout_action());
  EXPECT_EQ(AgentService::FlyoutAction::Type::kChatAboutTab,
            observer_.last_flyout_action()->type);
  EXPECT_EQ(expected_tab_id.id(), observer_.last_flyout_action()->tab_id);
  ASSERT_TRUE(observer_.last_entry_point_action());
  EXPECT_EQ(AgentService::EntryPointAction::Type::kChatAboutTab,
            observer_.last_entry_point_action()->type);
  EXPECT_EQ(session_id_.id(), observer_.last_entry_point_action()->window_id);
  EXPECT_EQ(expected_tab_id.id(), observer_.last_entry_point_action()->tab_id);
}

}  // namespace
}  // namespace agents
