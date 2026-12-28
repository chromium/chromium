// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/agent/agent_notifications_api.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/memory/scoped_refptr.h"
#include "base/notreached.h"
#include "base/strings/utf_string_conversions.h"
#include "base/types/expected.h"
#include "base/types/expected_macros.h"
#include "chrome/browser/agents/agent_notification_manager.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/extensions/api/agent/agent_api_utils.h"
#include "chrome/common/extensions/api/agent_action.h"
#include "chrome/common/extensions/api/agent_notifications.h"
#include "extensions/browser/event_router.h"
#include "extensions/browser/extension_event_histogram_value.h"
#include "extensions/common/extension.h"

namespace extensions {

namespace {

using agent_api_utils::kAgentsNotAvailableError;
using agent_api_utils::ParseId;
using agent_api_utils::ResolveAgentService;
using agent_api_utils::SanitizeText;
using agent_api_utils::SanitizeTitle;

agents::AgentNotificationIndicatorType FromApiIndicatorType(
    api::agent_action::IndicatorType type) {
  switch (type) {
    case api::agent_action::IndicatorType::kWorking:
      return agents::AgentNotificationIndicatorType::kWorking;
    case api::agent_action::IndicatorType::kNeedsAttention:
      return agents::AgentNotificationIndicatorType::kNeedsAttention;
    case api::agent_action::IndicatorType::kDone:
      return agents::AgentNotificationIndicatorType::kDone;
    case api::agent_action::IndicatorType::kError:
      return agents::AgentNotificationIndicatorType::kError;
    case api::agent_action::IndicatorType::kNone:
      break;
  }
  NOTREACHED();
}

api::agent_action::IndicatorType ToApiIndicatorType(
    agents::AgentNotificationIndicatorType type) {
  switch (type) {
    case agents::AgentNotificationIndicatorType::kWorking:
      return api::agent_action::IndicatorType::kWorking;
    case agents::AgentNotificationIndicatorType::kNeedsAttention:
      return api::agent_action::IndicatorType::kNeedsAttention;
    case agents::AgentNotificationIndicatorType::kDone:
      return api::agent_action::IndicatorType::kDone;
    case agents::AgentNotificationIndicatorType::kError:
      return api::agent_action::IndicatorType::kError;
  }
  NOTREACHED();
}

api::agent_notifications::DeliveredNotification ToApiDeliveredNotification(
    const agents::AgentDeliveredNotification& notification) {
  api::agent_notifications::DeliveredNotification api_notification;
  api_notification.id = notification.id;
  api_notification.timestamp =
      notification.timestamp.InMillisecondsFSinceUnixEpochIgnoringNull();
  api_notification.content.id = notification.id;
  api_notification.content.title =
      base::UTF16ToUTF8(notification.content.title);
  if (!notification.content.body.empty()) {
    api_notification.content.body =
        base::UTF16ToUTF8(notification.content.body);
  }
  if (notification.content.type.has_value()) {
    api_notification.content.type =
        ToApiIndicatorType(*notification.content.type);
  }
  return api_notification;
}

base::expected<agents::AgentNotificationManager*, std::string>
ResolveNotificationManager(content::BrowserContext* browser_context,
                           const ExtensionId& extension_id) {
  ASSIGN_OR_RETURN(agents::AgentService* service,
                   ResolveAgentService(browser_context, extension_id));
  agents::AgentNotificationManager* manager = service->GetNotificationManager();
  if (!manager) {
    return base::unexpected(kAgentsNotAvailableError);
  }
  return manager;
}

}  // namespace

void DispatchAgentNotificationClicked(content::BrowserContext* browser_context,
                                      const ExtensionId& extension_id,
                                      const std::string& notification_id) {
  EventRouter* event_router = EventRouter::Get(browser_context);
  if (!event_router) {
    return;
  }
  auto event = std::make_unique<Event>(
      events::AGENT_NOTIFICATIONS_ON_CLICKED,
      api::agent_notifications::OnClicked::kEventName,
      base::MakeRefCounted<EventArgs>(
          api::agent_notifications::OnClicked::Create(notification_id)),
      browser_context);
  event->user_gesture = EventRouter::UserGestureState::kEnabled;
  event_router->DispatchEventToExtension(extension_id, std::move(event));
}

void DispatchAgentNotificationDismissed(
    content::BrowserContext* browser_context,
    const ExtensionId& extension_id,
    const std::string& notification_id) {
  EventRouter* event_router = EventRouter::Get(browser_context);
  if (!event_router) {
    return;
  }
  auto event = std::make_unique<Event>(
      events::AGENT_NOTIFICATIONS_ON_DISMISSED,
      api::agent_notifications::OnDismissed::kEventName,
      base::MakeRefCounted<EventArgs>(
          api::agent_notifications::OnDismissed::Create(notification_id)),
      browser_context);
  event_router->DispatchEventToExtension(extension_id, std::move(event));
}

AgentNotificationsDeliverFunction::AgentNotificationsDeliverFunction() =
    default;
AgentNotificationsDeliverFunction::~AgentNotificationsDeliverFunction() =
    default;

ExtensionFunction::ResponseAction AgentNotificationsDeliverFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent_notifications::Deliver::Params> params =
      api::agent_notifications::Deliver::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  ASSIGN_OR_RETURN(
      agents::AgentNotificationManager * manager,
      ResolveNotificationManager(browser_context(), extension_id()),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  agents::AgentNotificationContent content;
  if (params->content.id) {
    ASSIGN_OR_RETURN(
        content.id, ParseId(*params->content.id),
        [&](std::string error) { return RespondNow(Error(std::move(error))); });
  }
  ASSIGN_OR_RETURN(
      content.title, SanitizeTitle(params->content.title),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });
  if (params->content.body) {
    ASSIGN_OR_RETURN(
        content.body, SanitizeText(*params->content.body, "Body"),
        [&](std::string error) { return RespondNow(Error(std::move(error))); });
  }
  if (params->content.type != api::agent_action::IndicatorType::kNone) {
    content.type = FromApiIndicatorType(params->content.type);
  }

  ASSIGN_OR_RETURN(
      std::string assigned_id,
      manager->Deliver(extension_id(), std::move(content)),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  return RespondNow(ArgumentList(
      api::agent_notifications::Deliver::Results::Create(assigned_id)));
}

AgentNotificationsGetDeliveredFunction::
    AgentNotificationsGetDeliveredFunction() = default;
AgentNotificationsGetDeliveredFunction::
    ~AgentNotificationsGetDeliveredFunction() = default;

ExtensionFunction::ResponseAction
AgentNotificationsGetDeliveredFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  ASSIGN_OR_RETURN(
      agents::AgentNotificationManager * manager,
      ResolveNotificationManager(browser_context(), extension_id()),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  std::vector<agents::AgentDeliveredNotification> delivered =
      manager->GetDelivered(extension_id());
  std::vector<api::agent_notifications::DeliveredNotification> result;
  result.reserve(delivered.size());
  for (const agents::AgentDeliveredNotification& notification : delivered) {
    result.push_back(ToApiDeliveredNotification(notification));
  }
  return RespondNow(ArgumentList(
      api::agent_notifications::GetDelivered::Results::Create(result)));
}

AgentNotificationsRemoveDeliveredFunction::
    AgentNotificationsRemoveDeliveredFunction() = default;
AgentNotificationsRemoveDeliveredFunction::
    ~AgentNotificationsRemoveDeliveredFunction() = default;

ExtensionFunction::ResponseAction
AgentNotificationsRemoveDeliveredFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent_notifications::RemoveDelivered::Params> params =
      api::agent_notifications::RemoveDelivered::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  ASSIGN_OR_RETURN(
      agents::AgentNotificationManager * manager,
      ResolveNotificationManager(browser_context(), extension_id()),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  if (params->ids) {
    manager->RemoveDelivered(extension_id(), *params->ids);
  } else {
    manager->RemoveAllDelivered(extension_id());
  }
  return RespondNow(NoArguments());
}

}  // namespace extensions
