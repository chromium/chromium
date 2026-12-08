// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/agents_flyout/agents_flyout_page_handler.h"

#include <optional>
#include <utility>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/test/browser_task_environment.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace {

using MojoStatus = agents_flyout::mojom::ConversationStatus;

class AgentsFlyoutPageHandlerTest : public testing::Test {
 protected:
  content::BrowserTaskEnvironment task_environment_;
};

TEST_F(AgentsFlyoutPageHandlerTest, ReturnsNoAgentsWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kAgents);
  TestingProfile profile;

  mojo::Remote<agents_flyout::mojom::PageHandler> remote;
  AgentsFlyoutPageHandler handler(remote.BindNewPipeAndPassReceiver(), profile,
                                  base::DoNothing());

  base::test::TestFuture<std::vector<agents_flyout::mojom::AgentPtr>> future;
  remote->GetAgents(future.GetCallback());
  EXPECT_TRUE(future.Get().empty());
}

TEST_F(AgentsFlyoutPageHandlerTest, ConvertsAgents) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kAgents);
  TestingProfile profile;

  agents::Agent agent("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
  agent.title = u"Agent";
  agent.website_url = GURL("https://example.com/");
  agents::Agent::Conversation conversation;
  conversation.id = "conversation-id";
  conversation.last_activity_time =
      base::Time::UnixEpoch() + base::Milliseconds(1000);
  conversation.title = u"Title";
  conversation.subtitle = u"Subtitle";
  conversation.status = agents::Agent::Conversation::Status::kNeedsHumanInput;
  agent.conversations.push_back(conversation);
  agents::Agent::Shortcut shortcut;
  shortcut.id = "shortcut-id";
  shortcut.title = u"Shortcut";
  agent.shortcuts.push_back(shortcut);
  std::vector<agents::Agent> agents;
  agents.push_back(std::move(agent));
  agents::AgentServiceFactory::GetForProfile(&profile)->SetAgentsForTesting(
      std::move(agents));

  mojo::Remote<agents_flyout::mojom::PageHandler> remote;
  AgentsFlyoutPageHandler handler(remote.BindNewPipeAndPassReceiver(), profile,
                                  base::DoNothing());

  base::test::TestFuture<std::vector<agents_flyout::mojom::AgentPtr>> future;
  remote->GetAgents(future.GetCallback());
  const std::vector<agents_flyout::mojom::AgentPtr>& result = future.Get();
  ASSERT_EQ(1u, result.size());
  EXPECT_EQ("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", result[0]->extension_id);
  ASSERT_EQ(1u, result[0]->conversations.size());
  EXPECT_EQ(base::Time::UnixEpoch() + base::Milliseconds(1000),
            result[0]->conversations[0]->last_activity_time);
  EXPECT_EQ("conversation-id", result[0]->conversations[0]->id);
  EXPECT_EQ("Title", result[0]->conversations[0]->title);
  EXPECT_EQ("Subtitle", result[0]->conversations[0]->subtitle);
  EXPECT_EQ(MojoStatus::kNeedsHumanInput, result[0]->conversations[0]->status);
  ASSERT_EQ(1u, result[0]->shortcuts.size());
  EXPECT_EQ("shortcut-id", result[0]->shortcuts[0]->id);
  EXPECT_EQ("Shortcut", result[0]->shortcuts[0]->title);
}

TEST_F(AgentsFlyoutPageHandlerTest, OmitsInvalidLastActivityTimes) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kAgents);
  TestingProfile profile;

  agents::Agent agent("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
  agents::Agent::Conversation null_time;
  agent.conversations.push_back(null_time);
  agents::Agent::Conversation max_time;
  max_time.last_activity_time = base::Time::Max();
  agent.conversations.push_back(max_time);
  std::vector<agents::Agent> agents;
  agents.push_back(std::move(agent));
  agents::AgentServiceFactory::GetForProfile(&profile)->SetAgentsForTesting(
      std::move(agents));

  mojo::Remote<agents_flyout::mojom::PageHandler> remote;
  AgentsFlyoutPageHandler handler(remote.BindNewPipeAndPassReceiver(), profile,
                                  base::DoNothing());

  base::test::TestFuture<std::vector<agents_flyout::mojom::AgentPtr>> future;
  remote->GetAgents(future.GetCallback());
  const std::vector<agents_flyout::mojom::AgentPtr>& result = future.Get();
  ASSERT_EQ(1u, result.size());
  ASSERT_EQ(2u, result[0]->conversations.size());
  EXPECT_EQ(std::nullopt, result[0]->conversations[0]->last_activity_time);
  EXPECT_EQ(std::nullopt, result[0]->conversations[1]->last_activity_time);
}

TEST_F(AgentsFlyoutPageHandlerTest, ShowUIRunsCallback) {
  TestingProfile profile;
  base::MockCallback<base::RepeatingClosure> show_ui;

  mojo::Remote<agents_flyout::mojom::PageHandler> remote;
  AgentsFlyoutPageHandler handler(remote.BindNewPipeAndPassReceiver(), profile,
                                  show_ui.Get());

  EXPECT_CALL(show_ui, Run());
  remote->ShowUI();
  remote.FlushForTesting();
}

}  // namespace
