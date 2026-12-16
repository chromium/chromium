// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent.h"

#include <utility>

#include "components/vector_icons/vector_icons.h"
#include "ui/color/color_id.h"

namespace agents {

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
  bool has_ongoing = false;
  bool has_unseen_completed = false;
  for (const Conversation& conversation : conversations) {
    switch (conversation.status) {
      case Conversation::Status::kNeedsHumanInput:
        return Status::kNeedsHumanInput;
      case Conversation::Status::kOngoing:
        has_ongoing = true;
        break;
      case Conversation::Status::kFinished:
        if (conversation.unseen) {
          has_unseen_completed = true;
        }
        break;
      case Conversation::Status::kFailed:
        break;
    }
  }
  if (has_ongoing) {
    return Status::kOngoing;
  }
  if (has_unseen_completed) {
    return Status::kUnseenCompleted;
  }
  return Status::kIdle;
}

}  // namespace agents
