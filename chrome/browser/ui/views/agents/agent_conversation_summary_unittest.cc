// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_conversation_summary.h"

#include <optional>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/test/task_environment.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_notification_manager.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace agents {
namespace {

using Status = Agent::Conversation::Status;

Agent::Conversation CreateConversation(Status status, bool unseen = false) {
  Agent::Conversation conversation;
  conversation.status = status;
  conversation.unseen = unseen;
  return conversation;
}

Agent CreateAgent(const char* extension_id,
                  std::vector<Agent::Conversation> conversations) {
  Agent agent(extension_id);
  agent.conversations = std::move(conversations);
  return agent;
}

TEST(AgentConversationSummaryTest, CountsConversationsAcrossAgents) {
  std::vector<Agent> agents;
  agents.push_back(
      CreateAgent("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
                  {CreateConversation(Status::kNeedsHumanInput),
                   CreateConversation(Status::kFailed, /*unseen=*/true),
                   CreateConversation(Status::kFailed, /*unseen=*/true),
                   CreateConversation(Status::kFinished, /*unseen=*/true),
                   CreateConversation(Status::kOngoing)}));
  agents.push_back(CreateAgent("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb", {}));
  agents.push_back(
      CreateAgent("cccccccccccccccccccccccccccccccc",
                  {CreateConversation(Status::kFinished, /*unseen=*/true),
                   CreateConversation(Status::kFinished, /*unseen=*/true),
                   CreateConversation(Status::kOngoing),
                   CreateConversation(Status::kOngoing),
                   CreateConversation(Status::kOngoing)}));

  EXPECT_EQ((AgentConversationSummary{.needs_human_input_count = 1,
                                      .unseen_failed_count = 2,
                                      .unseen_finished_count = 3,
                                      .ongoing_count = 4}),
            SummarizeConversations(agents, nullptr));
}

TEST(AgentConversationSummaryTest, SkipsSeenFinishedAndFailedConversations) {
  std::vector<Agent> agents;
  agents.push_back(CreateAgent("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
                               {CreateConversation(Status::kFinished),
                                CreateConversation(Status::kFailed)}));

  EXPECT_TRUE(SummarizeConversations(agents, nullptr).IsEmpty());
}

TEST(AgentConversationSummaryTest, AgentWithNoConversationsIsEmpty) {
  std::vector<Agent> agents;
  agents.push_back(CreateAgent("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", {}));

  EXPECT_TRUE(SummarizeConversations(agents, nullptr).IsEmpty());
}

TEST(AgentConversationSummaryTest, NoAgentsIsEmpty) {
  EXPECT_TRUE(SummarizeConversations({}, nullptr).IsEmpty());
}

TEST(AgentConversationSummaryTest, NeedsHumanInputCountIsNotEmpty) {
  EXPECT_FALSE(
      AgentConversationSummary{.needs_human_input_count = 1}.IsEmpty());
}

TEST(AgentConversationSummaryTest, UnseenFailedCountIsNotEmpty) {
  EXPECT_FALSE(AgentConversationSummary{.unseen_failed_count = 1}.IsEmpty());
}

TEST(AgentConversationSummaryTest, UnseenFinishedCountIsNotEmpty) {
  EXPECT_FALSE(AgentConversationSummary{.unseen_finished_count = 1}.IsEmpty());
}

TEST(AgentConversationSummaryTest, OngoingCountIsNotEmpty) {
  EXPECT_FALSE(AgentConversationSummary{.ongoing_count = 1}.IsEmpty());
}

TEST(AgentConversationSummaryTest, CountsDeliveredNotificationsAcrossAgents) {
  base::test::SingleThreadTaskEnvironment task_environment;
  constexpr char kAgentA[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
  constexpr char kAgentB[] = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";

  AgentNotificationManager manager(
      base::BindRepeating([](const extensions::ExtensionId&) { return true; }));

  auto deliver = [&](const char* agent_id,
                     std::optional<AgentNotificationIndicatorType> type) {
    AgentNotificationContent content;
    content.title = u"Update";
    content.type = type;
    ASSERT_TRUE(manager.Deliver(agent_id, std::move(content)).has_value());
  };

  deliver(kAgentA, AgentNotificationIndicatorType::kNeedsAttention);
  deliver(kAgentA, AgentNotificationIndicatorType::kError);
  deliver(kAgentA, AgentNotificationIndicatorType::kWorking);
  deliver(kAgentB, AgentNotificationIndicatorType::kDone);
  deliver(kAgentB, std::nullopt);

  std::vector<Agent> agents;
  agents.push_back(CreateAgent(kAgentA, {}));
  agents.push_back(CreateAgent(kAgentB, {}));

  EXPECT_EQ((AgentConversationSummary{.needs_human_input_count = 1,
                                      .unseen_failed_count = 1,
                                      .unseen_finished_count = 2,
                                      .ongoing_count = 1}),
            SummarizeConversations(agents, &manager));
}

TEST(AgentConversationSummaryTest, SkipsStandaloneTasks) {
  Agent::Conversation standalone = CreateConversation(Status::kOngoing);
  standalone.is_standalone_task = true;
  std::vector<Agent> agents;
  agents.push_back(
      CreateAgent("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", {std::move(standalone)}));
  EXPECT_TRUE(SummarizeConversations(agents, nullptr).IsEmpty());
}

}  // namespace
}  // namespace agents
