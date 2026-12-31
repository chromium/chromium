// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/agents_flyout/agents_flyout_page_handler.h"

#include <optional>
#include <utility>
#include <vector>

#include "base/notreached.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_notification_manager.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/profiles/profile.h"

namespace {

std::optional<agents_flyout::mojom::ConversationStatus>
ToMojoNotificationStatus(
    std::optional<agents::AgentNotificationIndicatorType> type) {
  using IndicatorType = agents::AgentNotificationIndicatorType;
  using MojoStatus = agents_flyout::mojom::ConversationStatus;
  if (!type) {
    return std::nullopt;
  }
  switch (*type) {
    case IndicatorType::kWorking:
      return MojoStatus::kOngoing;
    case IndicatorType::kNeedsAttention:
      return MojoStatus::kNeedsHumanInput;
    case IndicatorType::kDone:
      return MojoStatus::kFinished;
    case IndicatorType::kError:
      return MojoStatus::kFailed;
  }
  NOTREACHED();
}

agents_flyout::mojom::AgentPtr ToMojo(
    const agents::Agent& agent,
    const agents::AgentNotificationManager* notification_manager) {
  auto mojo_agent = agents_flyout::mojom::Agent::New();
  mojo_agent->extension_id = agent.extension_id;
  if (notification_manager) {
    for (const agents::AgentDeliveredNotification& notification :
         notification_manager->GetDelivered(agent.extension_id)) {
      mojo_agent->notifications.push_back(
          agents_flyout::mojom::Notification::New(
              notification.id, notification.timestamp,
              base::UTF16ToUTF8(notification.content.title),
              base::UTF16ToUTF8(notification.content.body),
              ToMojoNotificationStatus(notification.content.type)));
    }
  }
  return mojo_agent;
}

// Returns all agents of `profile`'s AgentService, if any.
std::vector<agents_flyout::mojom::AgentPtr> GetMojoAgents(Profile& profile) {
  std::vector<agents_flyout::mojom::AgentPtr> agents;
  if (agents::AgentService* agent_service =
          agents::AgentServiceFactory::GetForProfile(&profile)) {
    const agents::AgentNotificationManager* notification_manager =
        agent_service->GetNotificationManager();
    for (const agents::Agent& agent : agent_service->agents()) {
      agents.push_back(ToMojo(agent, notification_manager));
    }
  }
  return agents;
}

}  // namespace

AgentsFlyoutPageHandler::AgentsFlyoutPageHandler(
    mojo::PendingRemote<agents_flyout::mojom::Page> page,
    mojo::PendingReceiver<agents_flyout::mojom::PageHandler> receiver,
    Profile& profile,
    base::RepeatingClosure show_ui_callback,
    base::RepeatingClosure close_ui_callback)
    : page_(std::move(page)),
      receiver_(this, std::move(receiver)),
      profile_(profile),
      show_ui_callback_(std::move(show_ui_callback)),
      close_ui_callback_(std::move(close_ui_callback)) {
  if (agents::AgentService* agent_service =
          agents::AgentServiceFactory::GetForProfile(&profile_.get())) {
    agent_service_observation_.Observe(agent_service);
    if (agents::AgentNotificationManager* notification_manager =
            agent_service->GetNotificationManager()) {
      notification_manager_observation_.Observe(notification_manager);
    }
  }
}

AgentsFlyoutPageHandler::~AgentsFlyoutPageHandler() = default;

void AgentsFlyoutPageHandler::GetAgents(GetAgentsCallback callback) {
  std::move(callback).Run(GetMojoAgents(profile_.get()));
}

void AgentsFlyoutPageHandler::ShowUI() {
  show_ui_callback_.Run();
}

void AgentsFlyoutPageHandler::ClickNotification(
    const std::string& extension_id,
    const std::string& notification_id) {
  if (agents::AgentService* service =
          agents::AgentServiceFactory::GetForProfile(&profile_.get())) {
    if (agents::AgentNotificationManager* manager =
            service->GetNotificationManager()) {
      manager->ClickNotification(extension_id, notification_id);
    }
  }
  close_ui_callback_.Run();
}

void AgentsFlyoutPageHandler::OnAgentsChanged() {
  page_->OnAgentsChanged(GetMojoAgents(profile_.get()));
}

void AgentsFlyoutPageHandler::OnNotificationsChanged(
    const extensions::ExtensionId& extension_id) {
  page_->OnAgentsChanged(GetMojoAgents(profile_.get()));
}
