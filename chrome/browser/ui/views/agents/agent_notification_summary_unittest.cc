// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_notification_summary.h"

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

Agent CreateAgent(const char* extension_id, std::vector<Agent::Task> tasks) {
  Agent agent(extension_id);
  agent.tasks = std::move(tasks);
  return agent;
}

TEST(AgentNotificationSummaryTest, AgentWithNoNotificationsIsEmpty) {
  std::vector<Agent> agents;
  agents.push_back(CreateAgent("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", {}));

  EXPECT_TRUE(SummarizeNotifications(agents, nullptr).IsEmpty());
}

TEST(AgentNotificationSummaryTest, NoAgentsIsEmpty) {
  EXPECT_TRUE(SummarizeNotifications({}, nullptr).IsEmpty());
}

TEST(AgentNotificationSummaryTest, NeedsHumanInputCountIsNotEmpty) {
  EXPECT_FALSE(
      AgentNotificationSummary{.needs_human_input_count = 1}.IsEmpty());
}

TEST(AgentNotificationSummaryTest, FailedCountIsNotEmpty) {
  EXPECT_FALSE(AgentNotificationSummary{.failed_count = 1}.IsEmpty());
}

TEST(AgentNotificationSummaryTest, FinishedCountIsNotEmpty) {
  EXPECT_FALSE(AgentNotificationSummary{.finished_count = 1}.IsEmpty());
}

TEST(AgentNotificationSummaryTest, OngoingCountIsNotEmpty) {
  EXPECT_FALSE(AgentNotificationSummary{.ongoing_count = 1}.IsEmpty());
}

TEST(AgentNotificationSummaryTest, CountsDeliveredNotificationsAcrossAgents) {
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

  EXPECT_EQ((AgentNotificationSummary{.needs_human_input_count = 1,
                                      .failed_count = 1,
                                      .finished_count = 2,
                                      .ongoing_count = 1}),
            SummarizeNotifications(agents, &manager));
}

TEST(AgentNotificationSummaryTest, IgnoresActiveTasksWithoutNotifications) {
  Agent::Task task;
  task.id = "task-1";
  std::vector<Agent> agents;
  agents.push_back(
      CreateAgent("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", {std::move(task)}));
  EXPECT_TRUE(SummarizeNotifications(agents, nullptr).IsEmpty());
}

}  // namespace
}  // namespace agents
