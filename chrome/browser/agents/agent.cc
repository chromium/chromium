// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent.h"

#include <algorithm>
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

Agent::Status ToAgentStatus(const Agent::Badge& badge) {
  switch (badge.type) {
    case Agent::Badge::Type::kWorking:
      return Agent::Status::kOngoing;
    case Agent::Badge::Type::kNeedsAttention:
      return Agent::Status::kNeedsHumanInput;
    case Agent::Badge::Type::kDone:
      return Agent::Status::kUnseenCompleted;
    case Agent::Badge::Type::kError:
      return Agent::Status::kFailed;
  }
}

Agent::Status GetChromeStatus(
    const std::vector<Agent::Conversation>& conversations) {
  Agent::Status chrome_status = std::transform_reduce(
      conversations.begin(), conversations.end(), Agent::Status::kIdle,
      [](Agent::Status a, Agent::Status b) {
        return StatusPriority(a) >= StatusPriority(b) ? a : b;
      },
      [](const Agent::Conversation& conversation) {
        return ToAgentStatus(conversation);
      });
  // Note: while the legacy conversations API exists, `kNeedsHumanInput` and
  // `kFailed` still outrank `kOngoing`, and `has_active_actuation` counts any
  // task holding `allowed_write_tabs` (including tabs paused via
  // `AgentService::paused_actuation_tabs_`, which `Agent` does not track).
  // TODO(crbug.com/593046030): Revisit precedence once the legacy conversations
  // API is removed.
  const bool has_active_actuation = std::ranges::any_of(
      conversations, [](const Agent::Conversation& conversation) {
        return conversation.active_task.has_value() &&
               !conversation.active_task->permissions.allowed_write_tabs
                    .empty();
      });
  if (has_active_actuation &&
      StatusPriority(Agent::Status::kOngoing) > StatusPriority(chrome_status)) {
    chrome_status = Agent::Status::kOngoing;
  }
  return chrome_status;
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

Agent::Badge::Badge() = default;
Agent::Badge::Badge(const Badge&) = default;
Agent::Badge& Agent::Badge::operator=(const Badge&) = default;
Agent::Badge::Badge(Badge&&) noexcept = default;
Agent::Badge& Agent::Badge::operator=(Badge&&) noexcept = default;
Agent::Badge::~Badge() = default;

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
  const Status chrome_status = GetChromeStatus(conversations);
  if (chrome_status != Status::kIdle) {
    return chrome_status;
  }
  return badge.has_value() ? ToAgentStatus(*badge) : Status::kIdle;
}

std::u16string Agent::GetEffectiveBadgeTooltip() const {
  if (GetChromeStatus(conversations) != Status::kIdle || !badge.has_value()) {
    return std::u16string();
  }
  return badge->tooltip;
}

}  // namespace agents
