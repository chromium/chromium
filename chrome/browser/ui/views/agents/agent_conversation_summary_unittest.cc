// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_conversation_summary.h"

#include <utility>
#include <vector>

#include "chrome/browser/agents/agent.h"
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
            SummarizeConversations(agents));
}

TEST(AgentConversationSummaryTest, SkipsSeenFinishedAndFailedConversations) {
  std::vector<Agent> agents;
  agents.push_back(CreateAgent("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
                               {CreateConversation(Status::kFinished),
                                CreateConversation(Status::kFailed)}));

  EXPECT_TRUE(SummarizeConversations(agents).IsEmpty());
}

TEST(AgentConversationSummaryTest, AgentWithNoConversationsIsEmpty) {
  std::vector<Agent> agents;
  agents.push_back(CreateAgent("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", {}));

  EXPECT_TRUE(SummarizeConversations(agents).IsEmpty());
}

TEST(AgentConversationSummaryTest, NoAgentsIsEmpty) {
  EXPECT_TRUE(SummarizeConversations({}).IsEmpty());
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

}  // namespace
}  // namespace agents
