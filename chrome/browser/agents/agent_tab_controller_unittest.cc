// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_tab_controller.h"

#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/test/mock_callback.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/test/base/testing_profile.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/models/image_model.h"
#include "ui/gfx/image/image_skia.h"

namespace agents {
namespace {

constexpr char kExtensionId[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";

class AgentTabControllerTest : public testing::Test {
 protected:
  void SetUpAgentWithConversation(AgentService& service) {
    Agent agent(kExtensionId);
    Agent::Conversation conversation;
    conversation.id = "c1";
    agent.conversations.push_back(std::move(conversation));
    std::vector<Agent> agents;
    agents.push_back(std::move(agent));
    service.SetAgentsForTesting(std::move(agents));
  }

  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
};

TEST_F(AgentTabControllerTest, RegistersAsUnownedUserData) {
  AgentService service(&profile_);
  tabs::MockTabInterface tab;

  EXPECT_EQ(nullptr, AgentTabController::From(nullptr));
  EXPECT_EQ(nullptr, AgentTabController::From(&tab));
  {
    AgentTabController controller(tab, service);
    EXPECT_EQ(&controller, AgentTabController::From(&tab));
  }
  EXPECT_EQ(nullptr, AgentTabController::From(&tab));
}

TEST_F(AgentTabControllerTest, TracksActivityStateTransitions) {
  AgentService service(&profile_);
  SetUpAgentWithConversation(service);

  tabs::MockTabInterface tab;
  const tabs::TabHandle handle = tab.GetHandle();

  AgentTabController controller(tab, service);
  EXPECT_EQ(TabActivityState::kIdle, controller.activity_state());

  base::MockRepeatingCallback<void(TabActivityState)> callback;
  base::CallbackListSubscription subscription =
      controller.RegisterActivityStateChangedCallback(callback.Get());

  // Unrelated tab activity does not notify.
  EXPECT_CALL(callback, Run(testing::_)).Times(0);
  Agent::Conversation::Task other_task;
  other_task.permissions.allowed_write_tabs = {tabs::TabHandle(99)};
  ASSERT_TRUE(service.StartTask(kExtensionId, "c1", other_task));
  EXPECT_EQ(TabActivityState::kIdle, controller.activity_state());
  testing::Mock::VerifyAndClearExpectations(&callback);

  // Adding this tab to allowed_write_tabs transitions to kWorking.
  EXPECT_CALL(callback, Run(TabActivityState::kWorking));
  Agent::Conversation::Permissions permissions;
  permissions.allowed_write_tabs = {handle};
  ASSERT_TRUE(service.UpdateTaskPermissions(kExtensionId, "c1", permissions));
  EXPECT_EQ(TabActivityState::kWorking, controller.activity_state());
  testing::Mock::VerifyAndClearExpectations(&callback);

  // Explicit agent-reported reading and paused overrides notify cleanly.
  EXPECT_CALL(callback, Run(TabActivityState::kReading));
  ASSERT_TRUE(service.SetAgentTabStates(
      kExtensionId, {{handle, AgentTabStateRequest::kReading}}));
  EXPECT_EQ(TabActivityState::kReading, controller.activity_state());
  testing::Mock::VerifyAndClearExpectations(&callback);

  EXPECT_CALL(callback, Run(TabActivityState::kPausedByAgent));
  ASSERT_TRUE(service.SetAgentTabStates(
      kExtensionId, {{handle, AgentTabStateRequest::kPaused}}));
  EXPECT_EQ(TabActivityState::kPausedByAgent, controller.activity_state());
  testing::Mock::VerifyAndClearExpectations(&callback);

  // Clearing overrides returns to kWorking, and user pause/resume transitions
  // through kPausedByUser and back to kWorking.
  EXPECT_CALL(callback, Run(TabActivityState::kWorking));
  ASSERT_TRUE(service.SetAgentTabStates(
      kExtensionId, {{handle, AgentTabStateRequest::kIdle}}));
  EXPECT_EQ(TabActivityState::kWorking, controller.activity_state());
  testing::Mock::VerifyAndClearExpectations(&callback);

  EXPECT_CALL(callback, Run(TabActivityState::kPausedByUser));
  ASSERT_TRUE(service.PauseTabActuation(handle));
  EXPECT_EQ(TabActivityState::kPausedByUser, controller.activity_state());
  testing::Mock::VerifyAndClearExpectations(&callback);

  EXPECT_CALL(callback, Run(TabActivityState::kWorking));
  ASSERT_TRUE(service.ResumeTabActuation(handle));
  EXPECT_EQ(TabActivityState::kWorking, controller.activity_state());
  testing::Mock::VerifyAndClearExpectations(&callback);

  // Stopping the task transitions back to kIdle.
  EXPECT_CALL(callback, Run(TabActivityState::kIdle));
  ASSERT_TRUE(service.StopTask(kExtensionId, "c1"));
  EXPECT_EQ(TabActivityState::kIdle, controller.activity_state());
}

TEST_F(AgentTabControllerTest, InitializesFromExistingActiveTask) {
  AgentService service(&profile_);
  SetUpAgentWithConversation(service);

  tabs::MockTabInterface tab;
  const tabs::TabHandle handle = tab.GetHandle();
  Agent::Conversation::Task task;
  task.permissions.allowed_write_tabs = {handle};
  ASSERT_TRUE(service.StartTask(kExtensionId, "c1", task));

  AgentTabController controller(tab, service);
  EXPECT_EQ(TabActivityState::kWorking, controller.activity_state());
}

TEST_F(AgentTabControllerTest, NotifiesOnIconChangeAndDoneStateTransitions) {
  AgentService service(&profile_);
  SetUpAgentWithConversation(service);

  tabs::MockTabInterface tab;
  const tabs::TabHandle handle = tab.GetHandle();
  AgentTabController controller(tab, service);

  base::MockRepeatingCallback<void(TabActivityState)> state_cb;
  base::MockRepeatingCallback<void(const TabIndicatorInfo&)> info_cb;
  auto state_sub =
      controller.RegisterActivityStateChangedCallback(state_cb.Get());
  auto info_sub =
      controller.RegisterIndicatorInfoChangedCallback(info_cb.Get());

  Agent::Conversation::Task task;
  task.permissions.allowed_write_tabs = {handle};
  EXPECT_CALL(state_cb, Run(TabActivityState::kWorking));
  EXPECT_CALL(info_cb, Run(testing::Field(&TabIndicatorInfo::state,
                                          TabActivityState::kWorking)));
  ASSERT_TRUE(service.StartTask(kExtensionId, "c1", task));
  testing::Mock::VerifyAndClearExpectations(&state_cb);
  testing::Mock::VerifyAndClearExpectations(&info_cb);

  // Updating the agent's icon notifies indicator_info observers without
  // re-firing activity_state observers.
  SkBitmap bitmap;
  bitmap.allocN32Pixels(16, 16);
  bitmap.eraseColor(SK_ColorBLUE);
  Agent updated_agent = *service.GetAgent(kExtensionId);
  updated_agent.icon =
      ui::ImageModel::FromImageSkia(gfx::ImageSkia::CreateFrom1xBitmap(bitmap));
  EXPECT_CALL(state_cb, Run(testing::_)).Times(0);
  EXPECT_CALL(info_cb, Run(testing::Field(&TabIndicatorInfo::agent_icon,
                                          updated_agent.icon)));
  service.SetAgentsForTesting({updated_agent});
  EXPECT_EQ(updated_agent.icon, controller.indicator_info().agent_icon);
  testing::Mock::VerifyAndClearExpectations(&state_cb);
  testing::Mock::VerifyAndClearExpectations(&info_cb);

  // Stopping returns to kIdle; setting kDone via SetAgentTabStates notifies
  // kDone, and setting kIdle transitions back to kIdle.
  EXPECT_CALL(state_cb, Run(TabActivityState::kIdle));
  EXPECT_CALL(info_cb, Run(testing::Field(&TabIndicatorInfo::state,
                                          TabActivityState::kIdle)));
  ASSERT_TRUE(service.StopTask(kExtensionId, "c1"));
  EXPECT_EQ(TabActivityState::kIdle, controller.activity_state());
  testing::Mock::VerifyAndClearExpectations(&state_cb);
  testing::Mock::VerifyAndClearExpectations(&info_cb);

  EXPECT_CALL(state_cb, Run(TabActivityState::kDone));
  EXPECT_CALL(info_cb, Run(testing::Field(&TabIndicatorInfo::state,
                                          TabActivityState::kDone)));
  ASSERT_TRUE(service.SetAgentTabStates(
      kExtensionId, {{handle, AgentTabStateRequest::kDone}}));
  EXPECT_EQ(TabActivityState::kDone, controller.activity_state());
  testing::Mock::VerifyAndClearExpectations(&state_cb);
  testing::Mock::VerifyAndClearExpectations(&info_cb);

  EXPECT_CALL(state_cb, Run(TabActivityState::kIdle));
  EXPECT_CALL(info_cb, Run(testing::Field(&TabIndicatorInfo::state,
                                          TabActivityState::kIdle)));
  ASSERT_TRUE(service.SetAgentTabStates(
      kExtensionId, {{handle, AgentTabStateRequest::kIdle}}));
  EXPECT_EQ(TabActivityState::kIdle, controller.activity_state());
}

}  // namespace
}  // namespace agents
