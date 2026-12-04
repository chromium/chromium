// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_service.h"

#include <utility>
#include <vector>

#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace agents {
namespace {

class AgentServiceTest : public testing::Test {
 protected:
  content::BrowserTaskEnvironment task_environment_;
};

TEST_F(AgentServiceTest, FactoryReturnsNullWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kAgents);

  TestingProfile profile;
  EXPECT_EQ(nullptr, AgentServiceFactory::GetForProfile(&profile));
}

TEST_F(AgentServiceTest, FactoryReturnsServiceWhenFeatureEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kAgents);

  TestingProfile profile;
  AgentService* service = AgentServiceFactory::GetForProfile(&profile);
  ASSERT_NE(nullptr, service);
  // TODO(andreaorru): Update once filler agents are removed.
  EXPECT_FALSE(service->agents().empty());
}

TEST_F(AgentServiceTest, AgentDefaultsToPlaceholderIcon) {
  Agent agent("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
  EXPECT_EQ("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", agent.extension_id);
  EXPECT_EQ(Agent::GetPlaceholderIcon(), agent.icon);
  EXPECT_TRUE(agent.title.empty());
  EXPECT_FALSE(agent.website_url.is_valid());
  EXPECT_TRUE(agent.conversations.empty());
  EXPECT_TRUE(agent.shortcuts.empty());
}

TEST_F(AgentServiceTest, SetAgentsStoresAgents) {
  Agent agent("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
  agent.title = u"Agent";
  agent.website_url = GURL("https://example.com/");

  Agent::Conversation conversation;
  conversation.date = base::Time::UnixEpoch();
  conversation.title = u"Title";
  conversation.subtitle = u"Subtitle";
  conversation.status = Agent::Conversation::Status::kNeedsHumanInput;
  agent.conversations.push_back(conversation);

  Agent::Shortcut shortcut;
  shortcut.title = u"Shortcut";
  agent.shortcuts.push_back(shortcut);

  std::vector<Agent> agents;
  agents.push_back(std::move(agent));
  agents.emplace_back("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");

  AgentService service;
  EXPECT_TRUE(service.agents().empty());
  service.SetAgents(std::move(agents));

  ASSERT_EQ(2u, service.agents().size());
  const Agent& first = service.agents()[0];
  EXPECT_EQ("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", first.extension_id);
  EXPECT_EQ(u"Agent", first.title);
  EXPECT_EQ(GURL("https://example.com/"), first.website_url);
  ASSERT_EQ(1u, first.conversations.size());
  EXPECT_EQ(base::Time::UnixEpoch(), first.conversations[0].date);
  EXPECT_EQ(u"Title", first.conversations[0].title);
  EXPECT_EQ(u"Subtitle", first.conversations[0].subtitle);
  EXPECT_EQ(Agent::Conversation::Status::kNeedsHumanInput,
            first.conversations[0].status);
  ASSERT_EQ(1u, first.shortcuts.size());
  EXPECT_EQ(u"Shortcut", first.shortcuts[0].title);
  EXPECT_EQ("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",
            service.agents()[1].extension_id);

  EXPECT_EQ(&service.agents()[1],
            service.GetAgent("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"));
  EXPECT_EQ(nullptr, service.GetAgent("cccccccccccccccccccccccccccccccc"));
}

}  // namespace
}  // namespace agents
