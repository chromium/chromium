// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_window_controller.h"

#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace agents {
namespace {

TEST(AgentWindowControllerTest, RegistersAsUnownedUserData) {
  testing::NiceMock<MockBrowserWindowInterface> browser;

  EXPECT_EQ(nullptr, AgentWindowController::From(nullptr));
  EXPECT_EQ(nullptr, AgentWindowController::From(&browser));
  {
    AgentWindowController controller(browser);
    EXPECT_EQ(&controller, AgentWindowController::From(&browser));
  }
  EXPECT_EQ(nullptr, AgentWindowController::From(&browser));
}

}  // namespace
}  // namespace agents
