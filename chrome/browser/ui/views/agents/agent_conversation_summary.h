// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_CONVERSATION_SUMMARY_H_
#define CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_CONVERSATION_SUMMARY_H_

#include <cstddef>

#include "base/containers/span.h"

namespace agents {

struct Agent;
class AgentNotificationManager;

// Counts of conversations and delivered notifications across all agents, by
// status.
struct AgentConversationSummary {
  friend bool operator==(const AgentConversationSummary&,
                         const AgentConversationSummary&) = default;

  // Returns true if all counts are zero.
  bool IsEmpty() const;

  // Conversations or notifications blocked until the user responds.
  size_t needs_human_input_count = 0;
  // Unseen failed conversations or error notifications.
  size_t unseen_failed_count = 0;
  // Unseen completed conversations or done/default notifications.
  size_t unseen_finished_count = 0;
  // Conversations or notifications actively working.
  size_t ongoing_count = 0;
};

// Returns the counts of conversations and delivered notifications (from
// `notification_manager`, when non-null) across `agents`.
AgentConversationSummary SummarizeConversations(
    base::span<const Agent> agents,
    const AgentNotificationManager* notification_manager);

}  // namespace agents

#endif  // CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_CONVERSATION_SUMMARY_H_
