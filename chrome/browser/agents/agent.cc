// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent.h"

#include <algorithm>
#include <utility>

#include "components/vector_icons/vector_icons.h"
#include "ui/color/color_id.h"

namespace agents {

namespace {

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

Agent::Status GetChromeStatus(const std::vector<Agent::Task>& tasks) {
  // Note: `has_active_actuation` counts any task holding `allowed_write_tabs`
  // (including tabs paused via `AgentService::paused_actuation_tabs_`, which
  // `Agent` does not track).
  const bool has_active_actuation =
      std::ranges::any_of(tasks, [](const Agent::Task& task) {
        return !task.permissions.allowed_write_tabs.empty();
      });
  return has_active_actuation ? Agent::Status::kOngoing : Agent::Status::kIdle;
}

}  // namespace

TabIndicatorInfo::TabIndicatorInfo() = default;
TabIndicatorInfo::TabIndicatorInfo(const TabIndicatorInfo&) = default;
TabIndicatorInfo& TabIndicatorInfo::operator=(const TabIndicatorInfo&) =
    default;
TabIndicatorInfo::TabIndicatorInfo(TabIndicatorInfo&&) = default;
TabIndicatorInfo& TabIndicatorInfo::operator=(TabIndicatorInfo&&) = default;
TabIndicatorInfo::~TabIndicatorInfo() = default;

Agent::Permissions::Permissions() = default;
Agent::Permissions::Permissions(const Permissions&) = default;
Agent::Permissions& Agent::Permissions::operator=(const Permissions&) = default;
Agent::Permissions::Permissions(Permissions&&) = default;
Agent::Permissions& Agent::Permissions::operator=(Permissions&&) = default;
Agent::Permissions::~Permissions() = default;

bool Agent::Permissions::IsEmpty() const {
  return allowed_read_tabs.empty() && allowed_write_tabs.empty() &&
         allowed_origins.empty();
}

Agent::Task::Task() = default;
Agent::Task::Task(const Task&) = default;
Agent::Task& Agent::Task::operator=(const Task&) = default;
Agent::Task::Task(Task&&) = default;
Agent::Task& Agent::Task::operator=(Task&&) = default;
Agent::Task::~Task() = default;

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
  const Status chrome_status = GetChromeStatus(tasks);
  if (chrome_status != Status::kIdle) {
    return chrome_status;
  }
  return badge.has_value() ? ToAgentStatus(*badge) : Status::kIdle;
}

std::u16string Agent::GetEffectiveBadgeTooltip() const {
  if (GetChromeStatus(tasks) != Status::kIdle || !badge.has_value()) {
    return std::u16string();
  }
  return badge->tooltip;
}

}  // namespace agents
