// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_notification_summary.h"

#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_notification_manager.h"

namespace agents {

bool AgentNotificationSummary::IsEmpty() const {
  return needs_human_input_count == 0 && failed_count == 0 &&
         finished_count == 0 && ongoing_count == 0;
}

AgentNotificationSummary SummarizeNotifications(
    base::span<const Agent> agents,
    const AgentNotificationManager* notification_manager) {
  AgentNotificationSummary summary;
  for (const Agent& agent : agents) {
    if (!notification_manager) {
      continue;
    }
    for (const AgentDeliveredNotification& notification :
         notification_manager->GetDelivered(agent.extension_id)) {
      if (!notification.content.type.has_value()) {
        ++summary.finished_count;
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
          ++summary.finished_count;
          break;
        case AgentNotificationIndicatorType::kError:
          ++summary.failed_count;
          break;
      }
    }
  }
  return summary;
}

}  // namespace agents
