// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_notification_manager.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/task/sequenced_task_runner.h"
#include "base/uuid.h"

namespace agents {

namespace {

constexpr size_t kMaxNotificationsPerAgent = 50;

}  // namespace

AgentNotificationContent::AgentNotificationContent() = default;
AgentNotificationContent::AgentNotificationContent(
    const AgentNotificationContent&) = default;
AgentNotificationContent& AgentNotificationContent::operator=(
    const AgentNotificationContent&) = default;
AgentNotificationContent::AgentNotificationContent(
    AgentNotificationContent&&) noexcept = default;
AgentNotificationContent& AgentNotificationContent::operator=(
    AgentNotificationContent&&) noexcept = default;
AgentNotificationContent::~AgentNotificationContent() = default;

AgentDeliveredNotification::AgentDeliveredNotification() = default;
AgentDeliveredNotification::AgentDeliveredNotification(
    const AgentDeliveredNotification&) = default;
AgentDeliveredNotification& AgentDeliveredNotification::operator=(
    const AgentDeliveredNotification&) = default;
AgentDeliveredNotification::AgentDeliveredNotification(
    AgentDeliveredNotification&&) noexcept = default;
AgentDeliveredNotification& AgentDeliveredNotification::operator=(
    AgentDeliveredNotification&&) noexcept = default;
AgentDeliveredNotification::~AgentDeliveredNotification() = default;

AgentNotificationManager::AgentNotificationManager(AgentLookup agent_lookup)
    : agent_lookup_(std::move(agent_lookup)) {
  CHECK(agent_lookup_);
}

AgentNotificationManager::~AgentNotificationManager() = default;

void AgentNotificationManager::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void AgentNotificationManager::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

base::expected<std::string, std::string> AgentNotificationManager::Deliver(
    const extensions::ExtensionId& extension_id,
    AgentNotificationContent content) {
  if (extension_id.empty()) {
    return base::unexpected("Extension ID must not be empty.");
  }
  if (!agent_lookup_.Run(extension_id)) {
    return base::unexpected("Agent is not registered.");
  }
  if (content.title.empty()) {
    return base::unexpected("Notification title must not be empty.");
  }
  if (content.id.has_value() && content.id->empty()) {
    return base::unexpected("Notification ID must not be empty.");
  }

  auto map_it = notifications_.find(extension_id);
  if (content.id.has_value() && map_it != notifications_.end()) {
    auto entry_it = std::ranges::find(map_it->second, *content.id,
                                      &AgentDeliveredNotification::id);
    if (entry_it != map_it->second.end()) {
      const std::string assigned_id = *content.id;
      entry_it->timestamp = base::Time::Now();
      entry_it->content = std::move(content);
      PostNotificationsChanged(extension_id);
      return base::ok(assigned_id);
    }
  }

  if (map_it != notifications_.end() &&
      map_it->second.size() >= kMaxNotificationsPerAgent) {
    return base::unexpected(
        "Cannot deliver more than 50 active notifications.");
  }

  if (!content.id.has_value()) {
    content.id = base::Uuid::GenerateRandomV4().AsLowercaseString();
  }
  const std::string assigned_id = *content.id;

  AgentDeliveredNotification entry;
  entry.id = assigned_id;
  entry.timestamp = base::Time::Now();
  entry.content = std::move(content);
  notifications_[extension_id].push_back(std::move(entry));

  PostNotificationsChanged(extension_id);
  return base::ok(assigned_id);
}

std::vector<AgentDeliveredNotification> AgentNotificationManager::GetDelivered(
    const extensions::ExtensionId& extension_id) const {
  auto it = notifications_.find(extension_id);
  if (it == notifications_.end()) {
    return {};
  }
  return it->second;
}

bool AgentNotificationManager::RemoveDelivered(
    const extensions::ExtensionId& extension_id,
    const std::vector<std::string>& ids) {
  auto it = notifications_.find(extension_id);
  if (it == notifications_.end() || ids.empty()) {
    return false;
  }

  const base::flat_set<std::string> id_set(ids.begin(), ids.end());
  auto& list = it->second;
  const size_t removed =
      std::erase_if(list, [&id_set](const AgentDeliveredNotification& entry) {
        return id_set.contains(entry.id);
      });
  if (removed == 0) {
    return false;
  }
  if (list.empty()) {
    notifications_.erase(it);
  }

  PostNotificationsChanged(extension_id);
  return true;
}

bool AgentNotificationManager::RemoveAllDelivered(
    const extensions::ExtensionId& extension_id) {
  auto it = notifications_.find(extension_id);
  if (it == notifications_.end() || it->second.empty()) {
    return false;
  }
  notifications_.erase(it);
  PostNotificationsChanged(extension_id);
  return true;
}

bool AgentNotificationManager::ClickNotification(
    const extensions::ExtensionId& extension_id,
    const std::string& notification_id) {
  auto it = notifications_.find(extension_id);
  if (it == notifications_.end() ||
      !std::ranges::contains(it->second, notification_id,
                             &AgentDeliveredNotification::id)) {
    return false;
  }
  PostNotificationClicked(extension_id, notification_id);
  return true;
}

bool AgentNotificationManager::DismissNotification(
    const extensions::ExtensionId& extension_id,
    const std::string& notification_id) {
  auto it = notifications_.find(extension_id);
  if (it == notifications_.end()) {
    return false;
  }

  auto& list = it->second;
  auto entry_it =
      std::ranges::find(list, notification_id, &AgentDeliveredNotification::id);
  if (entry_it == list.end()) {
    return false;
  }
  list.erase(entry_it);
  if (list.empty()) {
    notifications_.erase(it);
  }

  PostNotificationDismissed(extension_id, notification_id);
  PostNotificationsChanged(extension_id);
  return true;
}

void AgentNotificationManager::ClearAll() {
  weak_ptr_factory_.InvalidateWeakPtrs();
  notifications_.clear();
}

void AgentNotificationManager::PostNotificationsChanged(
    extensions::ExtensionId extension_id) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&AgentNotificationManager::NotifyNotificationsChanged,
                     weak_ptr_factory_.GetWeakPtr(), std::move(extension_id)));
}

void AgentNotificationManager::PostNotificationClicked(
    extensions::ExtensionId extension_id,
    std::string notification_id) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&AgentNotificationManager::NotifyNotificationClicked,
                     weak_ptr_factory_.GetWeakPtr(), std::move(extension_id),
                     std::move(notification_id)));
}

void AgentNotificationManager::PostNotificationDismissed(
    extensions::ExtensionId extension_id,
    std::string notification_id) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&AgentNotificationManager::NotifyNotificationDismissed,
                     weak_ptr_factory_.GetWeakPtr(), std::move(extension_id),
                     std::move(notification_id)));
}

void AgentNotificationManager::NotifyNotificationsChanged(
    const extensions::ExtensionId& extension_id) {
  observers_.Notify(&Observer::OnNotificationsChanged, extension_id);
}

void AgentNotificationManager::NotifyNotificationClicked(
    const extensions::ExtensionId& extension_id,
    const std::string& notification_id) {
  if (!agent_lookup_.Run(extension_id)) {
    return;
  }
  observers_.Notify(&Observer::OnNotificationClicked, extension_id,
                    notification_id);
}

void AgentNotificationManager::NotifyNotificationDismissed(
    const extensions::ExtensionId& extension_id,
    const std::string& notification_id) {
  if (!agent_lookup_.Run(extension_id)) {
    return;
  }
  observers_.Notify(&Observer::OnNotificationDismissed, extension_id,
                    notification_id);
}

}  // namespace agents
