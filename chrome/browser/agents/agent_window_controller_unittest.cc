// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_window_controller.h"

#include <string>
#include <utility>
#include <vector>

#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

namespace agents {
namespace {

using ::testing::_;

constexpr char kExtensionId[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";

// Matches a browser-initiated navigation to `url` in a new foreground tab.
MATCHER_P(IsAgentWebsiteNavigation, url, "") {
  return arg.url == url &&
         arg.disposition ==
             ui::mojom::WindowOpenDisposition::kNewForegroundTab &&
         ui::PageTransitionCoreTypeIs(arg.transition,
                                      ui::PAGE_TRANSITION_AUTO_BOOKMARK) &&
         !arg.is_renderer_initiated;
}

class AgentWindowControllerTest : public testing::Test {
 protected:
  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
};

void SetUpAgent(AgentService& service, const GURL& website_url) {
  Agent agent(kExtensionId);
  agent.website_url = website_url;
  std::vector<Agent> agents;
  agents.push_back(std::move(agent));
  service.SetAgentsForTesting(std::move(agents));
}

TEST_F(AgentWindowControllerTest, RegistersAsUnownedUserData) {
  AgentService service(&profile_);
  testing::NiceMock<MockBrowserWindowInterface> browser;

  EXPECT_EQ(nullptr, AgentWindowController::From(nullptr));
  EXPECT_EQ(nullptr, AgentWindowController::From(&browser));
  {
    AgentWindowController controller(browser, service);
    EXPECT_EQ(&controller, AgentWindowController::From(&browser));
  }
  EXPECT_EQ(nullptr, AgentWindowController::From(&browser));
}

TEST_F(AgentWindowControllerTest, OpenAgentWebsiteOpensNewForegroundTab) {
  for (const char* url : {"https://example.com/", "http://example.com/"}) {
    SCOPED_TRACE(url);
    AgentService service(&profile_);
    SetUpAgent(service, GURL(url));

    testing::NiceMock<MockBrowserWindowInterface> browser;
    AgentWindowController controller(browser, service);

    EXPECT_CALL(browser, OpenURL(IsAgentWebsiteNavigation(GURL(url)), _));
    controller.OpenAgentWebsite(kExtensionId);
  }
}

TEST_F(AgentWindowControllerTest, OpenAgentWebsiteOpensOwnExtensionPage) {
  const GURL url(std::string("chrome-extension://") + kExtensionId +
                 "/options.html");
  AgentService service(&profile_);
  SetUpAgent(service, url);

  testing::NiceMock<MockBrowserWindowInterface> browser;
  AgentWindowController controller(browser, service);

  EXPECT_CALL(browser, OpenURL(IsAgentWebsiteNavigation(url), _));
  controller.OpenAgentWebsite(kExtensionId);
}

TEST_F(AgentWindowControllerTest, OpenAgentWebsiteIgnoresUnknownAgent) {
  AgentService service(&profile_);
  testing::NiceMock<MockBrowserWindowInterface> browser;
  AgentWindowController controller(browser, service);

  EXPECT_CALL(browser, OpenURL(_, _)).Times(0);
  controller.OpenAgentWebsite(kExtensionId);
}

TEST_F(AgentWindowControllerTest, OpenAgentWebsiteIgnoresDisallowedUrls) {
  for (const char* url :
       {"", "http://", "chrome://settings/", "file:///etc/passwd",
        "javascript:alert(1)", "mailto:user@example.com",
        "chrome-extension://bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb/page.html",
        "blob:https://example.com/0f6a1e2c-5b1d-4a38-9a5e-3f1c2b7d8e90"}) {
    SCOPED_TRACE(url);
    AgentService service(&profile_);
    SetUpAgent(service, GURL(url));

    testing::NiceMock<MockBrowserWindowInterface> browser;
    AgentWindowController controller(browser, service);

    EXPECT_CALL(browser, OpenURL(_, _)).Times(0);
    controller.OpenAgentWebsite(kExtensionId);
  }
}

TEST_F(AgentWindowControllerTest,
       OpenAgentWebsiteMarksConversationsSeenOnlyForAllowedUrls) {
  Agent::Conversation finished;
  finished.id = "done";
  finished.status = Agent::Conversation::Status::kFinished;

  // Disallowed URL does not navigate or clear unseen status.
  {
    AgentService service(&profile_);
    SetUpAgent(service, GURL("chrome://settings/"));
    ASSERT_TRUE(service.SetConversations(kExtensionId, {finished}));
    ASSERT_EQ(Agent::Status::kUnseenCompleted,
              service.GetAgent(kExtensionId)->GetStatus());

    testing::NiceMock<MockBrowserWindowInterface> browser;
    AgentWindowController controller(browser, service);
    EXPECT_CALL(browser, OpenURL(_, _)).Times(0);
    controller.OpenAgentWebsite(kExtensionId);
    EXPECT_EQ(Agent::Status::kUnseenCompleted,
              service.GetAgent(kExtensionId)->GetStatus());
  }

  // Allowed URL navigates and clears unseen status.
  {
    const GURL url("https://example.com/");
    AgentService service(&profile_);
    SetUpAgent(service, url);
    ASSERT_TRUE(service.SetConversations(kExtensionId, {finished}));
    ASSERT_EQ(Agent::Status::kUnseenCompleted,
              service.GetAgent(kExtensionId)->GetStatus());

    testing::NiceMock<MockBrowserWindowInterface> browser;
    AgentWindowController controller(browser, service);
    EXPECT_CALL(browser, OpenURL(IsAgentWebsiteNavigation(url), _));
    controller.OpenAgentWebsite(kExtensionId);
    EXPECT_EQ(Agent::Status::kIdle,
              service.GetAgent(kExtensionId)->GetStatus());
  }
}

}  // namespace
}  // namespace agents
