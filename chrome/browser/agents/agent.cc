// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent.h"

#include <numeric>
#include <utility>

#include "components/vector_icons/vector_icons.h"
#include "ui/color/color_id.h"

namespace agents {

namespace {

// Higher values take precedence when aggregating status across conversations.
int StatusPriority(Agent::Status status) {
  switch (status) {
    case Agent::Status::kIdle:
      return 0;
    case Agent::Status::kUnseenCompleted:
      return 1;
    case Agent::Status::kOngoing:
      return 2;
    case Agent::Status::kNeedsHumanInput:
      return 3;
    case Agent::Status::kFailed:
      return 4;
  }
}

Agent::Status ToAgentStatus(const Agent::Conversation& conversation) {
  switch (conversation.status) {
    case Agent::Conversation::Status::kFailed:
      return conversation.unseen ? Agent::Status::kFailed
                                 : Agent::Status::kIdle;
    case Agent::Conversation::Status::kNeedsHumanInput:
      return Agent::Status::kNeedsHumanInput;
    case Agent::Conversation::Status::kOngoing:
      return Agent::Status::kOngoing;
    case Agent::Conversation::Status::kFinished:
      return conversation.unseen ? Agent::Status::kUnseenCompleted
                                 : Agent::Status::kIdle;
  }
}

}  // namespace

TabIndicatorInfo::TabIndicatorInfo() = default;
TabIndicatorInfo::TabIndicatorInfo(const TabIndicatorInfo&) = default;
TabIndicatorInfo& TabIndicatorInfo::operator=(const TabIndicatorInfo&) =
    default;
TabIndicatorInfo::TabIndicatorInfo(TabIndicatorInfo&&) = default;
TabIndicatorInfo& TabIndicatorInfo::operator=(TabIndicatorInfo&&) = default;
TabIndicatorInfo::~TabIndicatorInfo() = default;

Agent::Conversation::Permissions::Permissions() = default;
Agent::Conversation::Permissions::Permissions(const Permissions&) = default;
Agent::Conversation::Permissions& Agent::Conversation::Permissions::operator=(
    const Permissions&) = default;
Agent::Conversation::Permissions::Permissions(Permissions&&) = default;
Agent::Conversation::Permissions& Agent::Conversation::Permissions::operator=(
    Permissions&&) = default;
Agent::Conversation::Permissions::~Permissions() = default;

bool Agent::Conversation::Permissions::IsEmpty() const {
  return allowed_read_tabs.empty() && allowed_write_tabs.empty() &&
         allowed_origins.empty();
}

Agent::Conversation::Task::Task() = default;
Agent::Conversation::Task::Task(const Task&) = default;
Agent::Conversation::Task& Agent::Conversation::Task::operator=(const Task&) =
    default;
Agent::Conversation::Task::Task(Task&&) = default;
Agent::Conversation::Task& Agent::Conversation::Task::operator=(Task&&) =
    default;
Agent::Conversation::Task::~Task() = default;

Agent::Conversation::Conversation() = default;
Agent::Conversation::Conversation(const Conversation&) = default;
Agent::Conversation& Agent::Conversation::operator=(const Conversation&) =
    default;
Agent::Conversation::Conversation(Conversation&&) = default;
Agent::Conversation& Agent::Conversation::operator=(Conversation&&) = default;
Agent::Conversation::~Conversation() = default;

Agent::Shortcut::Shortcut() = default;
Agent::Shortcut::Shortcut(const Shortcut&) = default;
Agent::Shortcut& Agent::Shortcut::operator=(const Shortcut&) = default;
Agent::Shortcut::Shortcut(Shortcut&&) = default;
Agent::Shortcut& Agent::Shortcut::operator=(Shortcut&&) = default;
Agent::Shortcut::~Shortcut() = default;

// static
ui::ImageModel Agent::GetPlaceholderIcon() {
  return ui::ImageModel::FromVectorIcon(vector_icons::kExtensionFilledIcon,
                                        ui::kColorIcon);
}

Agent::Agent(extensions::ExtensionId extension_id)
    : extension_id(std::move(extension_id)) {}
Agent::Agent(const Agent&) = default;
Agent& Agent::operator=(const Agent&) = default;
Agent::Agent(Agent&&) = default;
Agent& Agent::operator=(Agent&&) = default;
Agent::~Agent() = default;

Agent::Status Agent::GetStatus() const {
  return std::transform_reduce(
      conversations.begin(), conversations.end(), Status::kIdle,
      [](Status a, Status b) {
        return StatusPriority(a) >= StatusPriority(b) ? a : b;
      },
      &ToAgentStatus);
}

}  // namespace agents
