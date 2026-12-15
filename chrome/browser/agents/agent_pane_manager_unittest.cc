// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_pane_manager.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/functional/bind.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "extensions/browser/view_type_utils.h"
#include "extensions/common/mojom/view_type.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace agents {
namespace {

using ::testing::ElementsAre;

class RecordingObserver : public AgentPaneManager::Observer {
 public:
  void OnPaneCreated(const AgentPaneInfo& pane) override {
    created_panes.push_back(pane);
  }

  void OnPanePresentationChanged(
      const AgentPanePresentationChange& change) override {
    changes.push_back(change);
  }

  void Clear() {
    created_panes.clear();
    changes.clear();
  }

  std::vector<AgentPaneInfo> created_panes;
  std::vector<AgentPanePresentationChange> changes;
};

class AgentPaneManagerTest : public testing::Test {
 protected:
  AgentPaneManagerTest() : profile_(std::make_unique<TestingProfile>()) {
    AddAgent(kAgentA, GURL("https://agent-a.example/home"));
    AddAgent(kAgentB, GURL("https://agent-b.example/"));
    manager_ = std::make_unique<AgentPaneManager>(
        profile_.get(), base::BindRepeating(&AgentPaneManagerTest::LookupAgent,
                                            base::Unretained(this)));
    manager_->AddObserver(&observer_);
  }

  ~AgentPaneManagerTest() override {
    if (manager_) {
      manager_->RemoveObserver(&observer_);
      manager_->Shutdown();
    }
  }

  void AddAgent(const extensions::ExtensionId& id, const GURL& website_url) {
    Agent agent(id);
    agent.website_url = website_url;
    agents_.insert_or_assign(id, std::move(agent));
  }

  const Agent* LookupAgent(const extensions::ExtensionId& id) const {
    auto it = agents_.find(id);
    return it == agents_.end() ? nullptr : &it->second;
  }

  TestingProfile* profile() { return profile_.get(); }
  AgentPaneManager* manager() { return manager_.get(); }
  RecordingObserver& observer() { return observer_; }

  const extensions::ExtensionId kAgentA = std::string(32, 'a');
  const extensions::ExtensionId kAgentB = std::string(32, 'b');

 private:
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<TestingProfile> profile_;
  base::flat_map<extensions::ExtensionId, Agent> agents_;
  RecordingObserver observer_;
  std::unique_ptr<AgentPaneManager> manager_;
};

TEST_F(AgentPaneManagerTest, CreatePaneExtensionAndDeclaredOrigin) {
  std::vector<content::WebContents*> created_hook_calls;
  manager()->SetWebContentsCreatedHook(base::BindRepeating(
      [](std::vector<content::WebContents*>* calls, content::WebContents* wc) {
        calls->push_back(wc);
      },
      &created_hook_calls));

  CreatePaneOptions ext_options;
  ext_options.url = GURL("chrome-extension://" + kAgentA + "/panel.html");
  ext_options.mode = AgentPaneMode::kHidden;
  ext_options.conversation_id = "conv-1";

  auto result = manager()->CreatePane(kAgentA, std::move(ext_options));
  ASSERT_TRUE(result.has_value()) << result.error();
  const AgentPaneInfo& pane = *result;

  EXPECT_FALSE(pane.pane_id.empty());
  EXPECT_EQ(kAgentA, pane.agent_id);
  EXPECT_EQ("conv-1", pane.conversation_id);
  EXPECT_EQ(GURL("chrome-extension://" + kAgentA + "/panel.html"), pane.url);
  EXPECT_EQ(AgentPaneMode::kHidden, pane.mode);

  content::WebContents* wc = manager()->GetWebContents(pane.pane_id);
  ASSERT_NE(nullptr, wc);
  EXPECT_EQ(extensions::mojom::ViewType::kTabContents,
            extensions::GetViewType(wc));
  EXPECT_THAT(created_hook_calls, ElementsAre(wc));
  EXPECT_EQ(pane, manager()->GetPane(pane.pane_id));
  EXPECT_EQ(pane, manager()->GetPaneForWebContents(wc));
  ASSERT_EQ(1u, observer().created_panes.size());
  EXPECT_EQ(pane, observer().created_panes[0]);

  // Same-origin HTTPS URL matching `website_url` is also allowed.
  CreatePaneOptions web_options;
  web_options.url = GURL("https://agent-a.example/chat/42");
  web_options.mode = AgentPaneMode::kHidden;
  auto web_result = manager()->CreatePane(kAgentA, std::move(web_options));
  ASSERT_TRUE(web_result.has_value()) << web_result.error();
  EXPECT_EQ(AgentPaneMode::kHidden, web_result->mode);
  EXPECT_EQ(GURL("https://agent-a.example/chat/42"), web_result->url);
}

TEST_F(AgentPaneManagerTest, CreatePaneRejectsInvalidInputs) {
  // Unknown agent.
  {
    CreatePaneOptions opts;
    opts.url = GURL("chrome-extension://" + kAgentA + "/panel.html");
    opts.mode = AgentPaneMode::kHidden;
    EXPECT_FALSE(
        manager()->CreatePane("unknown-agent", std::move(opts)).has_value());
  }

  // Disallowed URLs (other extension, other HTTPS origin, javascript:).
  for (const GURL& bad_url :
       {GURL("chrome-extension://" + kAgentB + "/panel.html"),
        GURL("https://evil.example/"), GURL("javascript:alert(1)")}) {
    CreatePaneOptions opts;
    opts.url = bad_url;
    opts.mode = AgentPaneMode::kHidden;
    EXPECT_FALSE(manager()->CreatePane(kAgentA, std::move(opts)).has_value())
        << bad_url;
  }

  // Closed mode cannot be created.
  {
    CreatePaneOptions opts;
    opts.url = GURL("chrome-extension://" + kAgentA + "/panel.html");
    opts.mode = AgentPaneMode::kClosed;
    EXPECT_FALSE(manager()->CreatePane(kAgentA, std::move(opts)).has_value());
  }
}

TEST_F(AgentPaneManagerTest, ClosePaneGetPanesFilteringAndRemovePanesForAgent) {
  CreatePaneOptions opts_a1;
  opts_a1.url = GURL("chrome-extension://" + kAgentA + "/1.html");
  opts_a1.mode = AgentPaneMode::kHidden;
  opts_a1.conversation_id = "conv-a";
  auto pane_a1 = manager()->CreatePane(kAgentA, std::move(opts_a1));
  ASSERT_TRUE(pane_a1.has_value());
  content::WebContents* wc_a1 = manager()->GetWebContents(pane_a1->pane_id);
  ASSERT_NE(nullptr, wc_a1);

  CreatePaneOptions opts_a2;
  opts_a2.url = GURL("chrome-extension://" + kAgentA + "/2.html");
  opts_a2.mode = AgentPaneMode::kHidden;
  opts_a2.conversation_id = "conv-b";
  auto pane_a2 = manager()->CreatePane(kAgentA, std::move(opts_a2));
  ASSERT_TRUE(pane_a2.has_value());

  CreatePaneOptions opts_b1;
  opts_b1.url = GURL("chrome-extension://" + kAgentB + "/1.html");
  opts_b1.mode = AgentPaneMode::kHidden;
  auto pane_b1 = manager()->CreatePane(kAgentB, std::move(opts_b1));
  ASSERT_TRUE(pane_b1.has_value());

  PaneFilter by_agent;
  by_agent.agent_id = kAgentA;
  auto agent_a_panes = manager()->GetPanes(by_agent);
  ASSERT_EQ(2u, agent_a_panes.size());
  EXPECT_EQ(pane_a1->pane_id, agent_a_panes[0].pane_id);
  EXPECT_EQ(pane_a2->pane_id, agent_a_panes[1].pane_id);

  PaneFilter by_conv;
  by_conv.conversation_id = "conv-b";
  auto conv_panes = manager()->GetPanes(by_conv);
  ASSERT_EQ(1u, conv_panes.size());
  EXPECT_EQ(pane_a2->pane_id, conv_panes[0].pane_id);

  // Cross-agent ClosePane is rejected; user action close succeeds and notifies
  // pure observers after removing the pane.
  EXPECT_FALSE(manager()->ClosePane(kAgentB, pane_a1->pane_id).has_value());
  observer().Clear();
  EXPECT_TRUE(manager()->ClosePaneFromUserAction(pane_a1->pane_id));
  EXPECT_FALSE(manager()->ClosePaneFromUserAction(pane_a1->pane_id));
  EXPECT_EQ(std::nullopt, manager()->GetPane(pane_a1->pane_id));
  EXPECT_EQ(std::nullopt, manager()->GetPaneForWebContents(wc_a1));
  ASSERT_EQ(1u, observer().changes.size());
  EXPECT_EQ(AgentPaneMode::kClosed, observer().changes[0].new_mode);
  EXPECT_EQ(AgentPaneChangeReason::kUserAction, observer().changes[0].reason);

  // Removing agent A closes its remaining pane while preserving agent B.
  observer().Clear();
  manager()->RemovePanesForAgent(kAgentA);
  EXPECT_TRUE(manager()->GetPanes(by_agent).empty());
  EXPECT_EQ(1u, manager()->GetPanes(PaneFilter()).size());
  EXPECT_TRUE(manager()->GetPane(pane_b1->pane_id).has_value());
  ASSERT_EQ(1u, observer().changes.size());
  EXPECT_EQ(pane_a2->pane_id, observer().changes[0].pane_id);
  EXPECT_EQ(AgentPaneMode::kClosed, observer().changes[0].new_mode);
  EXPECT_EQ(AgentPaneChangeReason::kApi, observer().changes[0].reason);

  // Closing agent B via API emits `kApi`.
  observer().Clear();
  EXPECT_TRUE(manager()->ClosePane(kAgentB, pane_b1->pane_id).has_value());
  EXPECT_TRUE(manager()->GetPanes(PaneFilter()).empty());
  ASSERT_EQ(1u, observer().changes.size());
  EXPECT_EQ(AgentPaneChangeReason::kApi, observer().changes[0].reason);
}

TEST_F(AgentPaneManagerTest, ProfileDestructionAndReentrantShutdown) {
  CreatePaneOptions opts;
  opts.url = GURL("chrome-extension://" + kAgentA + "/panel.html");
  opts.mode = AgentPaneMode::kHidden;
  auto pane = manager()->CreatePane(kAgentA, std::move(opts));
  ASSERT_TRUE(pane.has_value());

  // Reentrant shutdown inside `web_contents_created_hook_` fails cleanly
  // without inserting a pane after shutdown.
  manager()->SetWebContentsCreatedHook(base::BindRepeating(
      [](AgentPaneManager* mgr, content::WebContents* wc) { mgr->Shutdown(); },
      manager()));
  CreatePaneOptions during_shutdown;
  during_shutdown.url = GURL("chrome-extension://" + kAgentA + "/second.html");
  during_shutdown.mode = AgentPaneMode::kHidden;
  EXPECT_FALSE(
      manager()->CreatePane(kAgentA, std::move(during_shutdown)).has_value());
  EXPECT_TRUE(manager()->GetPanes(PaneFilter()).empty());

  // Subsequent operations after shutdown fail cleanly.
  CreatePaneOptions after_shutdown;
  after_shutdown.url = GURL("chrome-extension://" + kAgentA + "/after.html");
  after_shutdown.mode = AgentPaneMode::kHidden;
  EXPECT_FALSE(
      manager()->CreatePane(kAgentA, std::move(after_shutdown)).has_value());
}

TEST_F(AgentPaneManagerTest, ProfileDestructionNotificationShutsDownPanes) {
  CreatePaneOptions opts;
  opts.url = GURL("chrome-extension://" + kAgentA + "/panel.html");
  opts.mode = AgentPaneMode::kHidden;
  auto pane = manager()->CreatePane(kAgentA, std::move(opts));
  ASSERT_TRUE(pane.has_value());

  observer().Clear();
  manager()->OnProfileWillBeDestroyed(profile());
  EXPECT_TRUE(observer().changes.empty());
  EXPECT_TRUE(manager()->GetPanes(PaneFilter()).empty());
}

}  // namespace
}  // namespace agents
