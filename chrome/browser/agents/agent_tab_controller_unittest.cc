// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_tab_controller.h"

#include "components/tabs/public/mock_tab_interface.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace agents {
namespace {

TEST(AgentTabControllerTest, RegistersAsUnownedUserData) {
  tabs::MockTabInterface tab;

  EXPECT_EQ(nullptr, AgentTabController::From(nullptr));
  EXPECT_EQ(nullptr, AgentTabController::From(&tab));
  {
    AgentTabController controller(tab);
    EXPECT_EQ(&controller, AgentTabController::From(&tab));
  }
  EXPECT_EQ(nullptr, AgentTabController::From(&tab));
}

}  // namespace
}  // namespace agents
