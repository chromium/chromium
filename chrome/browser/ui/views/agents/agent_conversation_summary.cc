// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_conversation_summary.h"

#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_notification_manager.h"

namespace agents {

bool AgentConversationSummary::IsEmpty() const {
  return needs_human_input_count == 0 && unseen_failed_count == 0 &&
         unseen_finished_count == 0 && ongoing_count == 0;
}

AgentConversationSummary SummarizeConversations(
    base::span<const Agent> agents,
    const AgentNotificationManager* notification_manager) {
  AgentConversationSummary summary;
  for (const Agent& agent : agents) {
    for (const Agent::Conversation& conversation : agent.conversations) {
      if (conversation.is_standalone_task) {
        continue;
      }
      switch (conversation.status) {
        case Agent::Conversation::Status::kOngoing:
          ++summary.ongoing_count;
          break;
        case Agent::Conversation::Status::kNeedsHumanInput:
          ++summary.needs_human_input_count;
          break;
        case Agent::Conversation::Status::kFinished:
          if (conversation.unseen) {
            ++summary.unseen_finished_count;
          }
          break;
        case Agent::Conversation::Status::kFailed:
          if (conversation.unseen) {
            ++summary.unseen_failed_count;
          }
          break;
      }
    }
    if (!notification_manager) {
      continue;
    }
    for (const AgentDeliveredNotification& notification :
         notification_manager->GetDelivered(agent.extension_id)) {
      if (!notification.content.type.has_value()) {
        ++summary.unseen_finished_count;
        continue;
      }
      switch (*notification.content.type) {
        case AgentNotificationIndicatorType::kWorking:
          ++summary.ongoing_count;
          break;
        case AgentNotificationIndicatorType::kNeedsAttention:
          ++summary.needs_human_input_count;
          break;
        case AgentNotificationIndicatorType::kDone:
          ++summary.unseen_finished_count;
          break;
        case AgentNotificationIndicatorType::kError:
          ++summary.unseen_failed_count;
          break;
      }
    }
  }
  return summary;
}

}  // namespace agents
