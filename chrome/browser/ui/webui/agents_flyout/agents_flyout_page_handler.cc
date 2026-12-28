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

agents_flyout::mojom::ConversationStatus ToMojo(
    agents::Agent::Conversation::Status status) {
  using Status = agents::Agent::Conversation::Status;
  using MojoStatus = agents_flyout::mojom::ConversationStatus;
  switch (status) {
    case Status::kOngoing:
      return MojoStatus::kOngoing;
    case Status::kNeedsHumanInput:
      return MojoStatus::kNeedsHumanInput;
    case Status::kFinished:
      return MojoStatus::kFinished;
    case Status::kFailed:
      return MojoStatus::kFailed;
  }
  NOTREACHED();
}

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
  for (const agents::Agent::Conversation& conversation : agent.conversations) {
    if (conversation.is_standalone_task) {
      continue;
    }
    mojo_agent->conversations.push_back(agents_flyout::mojom::Conversation::New(
        conversation.id,
        conversation.last_activity_time.is_null() ||
                conversation.last_activity_time.is_inf()
            ? std::nullopt
            : std::make_optional(conversation.last_activity_time),
        base::UTF16ToUTF8(conversation.title),
        base::UTF16ToUTF8(conversation.subtitle), ToMojo(conversation.status),
        conversation.unseen));
  }
  for (const agents::Agent::Shortcut& shortcut : agent.shortcuts) {
    mojo_agent->shortcuts.push_back(agents_flyout::mojom::Shortcut::New(
        shortcut.id, base::UTF16ToUTF8(shortcut.title)));
  }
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
    base::RepeatingClosure close_ui_callback,
    base::RepeatingCallback<std::optional<int>()> get_active_tab_id_callback)
    : page_(std::move(page)),
      receiver_(this, std::move(receiver)),
      profile_(profile),
      show_ui_callback_(std::move(show_ui_callback)),
      close_ui_callback_(std::move(close_ui_callback)),
      get_active_tab_id_callback_(std::move(get_active_tab_id_callback)) {
  if (agents::AgentService* agent_service =
          agents::AgentServiceFactory::GetForProfile(&profile_.get())) {
    agent_service_observation_.Observe(agent_service);
  }
}

AgentsFlyoutPageHandler::~AgentsFlyoutPageHandler() = default;

void AgentsFlyoutPageHandler::GetAgents(GetAgentsCallback callback) {
  std::move(callback).Run(GetMojoAgents(profile_.get()));
}

void AgentsFlyoutPageHandler::ShowUI() {
  show_ui_callback_.Run();
}

void AgentsFlyoutPageHandler::NewConversation(const std::string& extension_id) {
  NotifyFlyoutActionAndClose(
      extension_id,
      {.type = agents::AgentService::FlyoutAction::Type::kNewConversation});
}

void AgentsFlyoutPageHandler::ChatAboutTab(const std::string& extension_id) {
  NotifyFlyoutActionAndClose(
      extension_id,
      {.type = agents::AgentService::FlyoutAction::Type::kChatAboutTab,
       .tab_id = get_active_tab_id_callback_.Run()});
}

void AgentsFlyoutPageHandler::OpenConversation(
    const std::string& extension_id,
    const std::string& conversation_id) {
  NotifyFlyoutActionAndClose(
      extension_id,
      {.type = agents::AgentService::FlyoutAction::Type::kOpenConversation,
       .id = conversation_id});
}

void AgentsFlyoutPageHandler::OpenShortcut(const std::string& extension_id,
                                           const std::string& shortcut_id) {
  NotifyFlyoutActionAndClose(
      extension_id,
      {.type = agents::AgentService::FlyoutAction::Type::kOpenShortcut,
       .id = shortcut_id});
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

void AgentsFlyoutPageHandler::NotifyFlyoutActionAndClose(
    const std::string& extension_id,
    agents::AgentService::FlyoutAction action) {
  // AgentService ignores unknown agents and IDs.
  if (agents::AgentService* agent_service =
          agents::AgentServiceFactory::GetForProfile(&profile_.get())) {
    agent_service->NotifyFlyoutAction(extension_id, action);
  }
  close_ui_callback_.Run();
}
