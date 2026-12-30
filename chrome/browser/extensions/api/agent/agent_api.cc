// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/agent/agent_api.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/no_destructor.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/types/expected_macros.h"
#include "build/build_config.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_navigation_review.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/extensions/api/agent/agent_action_api.h"
#include "chrome/browser/extensions/api/agent/agent_api_utils.h"
#include "chrome/browser/extensions/api/agent/agent_notifications_api.h"
#include "chrome/browser/extensions/api/agent/agent_tasks_api.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/extensions/api/agent.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "extensions/browser/event_router.h"
#include "extensions/browser/event_router_factory.h"
#include "extensions/browser/extension_event_histogram_value.h"
#include "extensions/common/error_utils.h"
#include "extensions/common/extension.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/agents/agent_headless_tab_manager.h"
#include "chrome/browser/agents/agent_pane_manager.h"
#include "chrome/browser/extensions/api/agent/agent_headless_tabs_api.h"
#include "chrome/browser/extensions/api/agent/agent_panes_api.h"
#endif

namespace extensions {

namespace {

using agent_api_utils::kAgentsNotAvailableError;
using agent_api_utils::ParseId;
using agent_api_utils::SanitizeText;
using agent_api_utils::SanitizeTitle;
using agent_api_utils::ToExtensionTabId;

constexpr size_t kMaxConversations = 100;
constexpr size_t kMaxShortcuts = 10;
// Largest timestamp representable by an ECMAScript Date (in milliseconds).
constexpr int64_t kMaxDateMs = 8'640'000'000'000'000;

constexpr char kTooManyConversationsError[] =
    "Too many conversations: maximum is *.";
constexpr char kTooManyShortcutsError[] = "Too many shortcuts: maximum is *.";
constexpr char kDuplicateIdError[] = "Duplicate ID: *.";
constexpr char kConversationNotFoundError[] = "Conversation not found: *.";
constexpr char kInvalidLastActivityTimeError[] =
    "lastActivityTime must be between 0 and * milliseconds.";

agents::Agent::Conversation::Status ToConversationStatus(
    api::agent::ConversationStatus status) {
  switch (status) {
    case api::agent::ConversationStatus::kOngoing:
      return agents::Agent::Conversation::Status::kOngoing;
    case api::agent::ConversationStatus::kNeedsHumanInput:
      return agents::Agent::Conversation::Status::kNeedsHumanInput;
    case api::agent::ConversationStatus::kFinished:
      return agents::Agent::Conversation::Status::kFinished;
    case api::agent::ConversationStatus::kFailed:
      return agents::Agent::Conversation::Status::kFailed;
    case api::agent::ConversationStatus::kNone:
      break;
  }
  NOTREACHED();
}

base::expected<base::Time, std::string> ParseLastActivityTime(
    double last_activity_time) {
  if (!std::isfinite(last_activity_time) || last_activity_time < 0 ||
      last_activity_time > kMaxDateMs) {
    return base::unexpected(ErrorUtils::FormatErrorMessage(
        kInvalidLastActivityTimeError, base::NumberToString(kMaxDateMs)));
  }
  return base::Time::FromMillisecondsSinceUnixEpoch(last_activity_time);
}

base::expected<agents::Agent::Conversation, std::string> ParseConversation(
    const api::agent::Conversation& input) {
  ASSIGN_OR_RETURN(std::string id, ParseId(input.id));
  ASSIGN_OR_RETURN(std::u16string title, SanitizeTitle(input.title));

  std::u16string subtitle;
  if (input.subtitle) {
    ASSIGN_OR_RETURN(subtitle, SanitizeText(*input.subtitle, "Subtitle"));
  }

  ASSIGN_OR_RETURN(base::Time last_activity_time,
                   ParseLastActivityTime(input.last_activity_time));

  agents::Agent::Conversation conversation;
  conversation.id = std::move(id);
  conversation.title = std::move(title);
  conversation.subtitle = std::move(subtitle);
  conversation.status = ToConversationStatus(input.status);
  conversation.last_activity_time = last_activity_time;
  return conversation;
}

base::expected<agents::AgentService::ConversationUpdate, std::string>
ParseConversationUpdate(const api::agent::ConversationUpdate& input) {
  agents::AgentService::ConversationUpdate update;
  if (input.title) {
    ASSIGN_OR_RETURN(update.title, SanitizeTitle(*input.title));
  }
  if (input.subtitle) {
    ASSIGN_OR_RETURN(update.subtitle,
                     SanitizeText(*input.subtitle, "Subtitle"));
  }
  if (input.status != api::agent::ConversationStatus::kNone) {
    update.status = ToConversationStatus(input.status);
  }
  if (input.last_activity_time) {
    ASSIGN_OR_RETURN(update.last_activity_time,
                     ParseLastActivityTime(*input.last_activity_time));
  }
  return update;
}

base::expected<agents::Agent::Shortcut, std::string> ParseShortcut(
    const api::agent::Shortcut& input) {
  ASSIGN_OR_RETURN(std::string id, ParseId(input.id));
  ASSIGN_OR_RETURN(std::u16string title, SanitizeTitle(input.title));
  agents::Agent::Shortcut shortcut;
  shortcut.id = std::move(id);
  shortcut.title = std::move(title);
  return shortcut;
}

api::agent::FlyoutActionType ToApiFlyoutActionType(
    agents::AgentService::FlyoutAction::Type type) {
  using Type = agents::AgentService::FlyoutAction::Type;
  switch (type) {
    case Type::kNewConversation:
      return api::agent::FlyoutActionType::kNewConversation;
    case Type::kChatAboutTab:
      return api::agent::FlyoutActionType::kChatAboutTab;
    case Type::kOpenConversation:
      return api::agent::FlyoutActionType::kOpenConversation;
    case Type::kOpenShortcut:
      return api::agent::FlyoutActionType::kOpenShortcut;
  }
  NOTREACHED();
}

#if !BUILDFLAG(IS_ANDROID)
void MaybeGrantPendingTabAuthorization(content::BrowserContext* browser_context,
                                       agents::AgentPaneManager* pane_manager,
                                       const ExtensionId& extension_id,
                                       std::optional<int> tab_id) {
  if (!pane_manager || !tab_id) {
    return;
  }
  content::WebContents* contents = nullptr;
  if (!ExtensionTabUtil::GetTabById(*tab_id, browser_context,
                                    /*include_incognito=*/false, &contents) ||
      !contents) {
    return;
  }
  if (tabs::TabInterface* tab =
          tabs::TabInterface::MaybeGetFromContents(contents)) {
    pane_manager->GrantPendingTabAuthorization(extension_id, tab->GetHandle());
  }
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace

AgentAPI::AgentAPI(content::BrowserContext* context,
                   agents::AgentService& agent_service)
    : browser_context_(context), agent_service_(&agent_service) {
  agent_service_observation_.Observe(&agent_service);
  if (agents::AgentNotificationManager* notification_manager =
          agent_service.GetNotificationManager()) {
    notification_manager_observation_.Observe(notification_manager);
  }
  agent_service.SetNavigationReviewDispatchCallback(base::BindRepeating(
      &AgentAPI::DispatchNavigationReviewRequest, base::Unretained(this)));
#if !BUILDFLAG(IS_ANDROID)
  if (agents::AgentPaneManager* pane_manager = agent_service.GetPaneManager()) {
    pane_manager_observation_.Observe(pane_manager);
  }
  if (agents::AgentHeadlessTabManager* headless_manager =
          agent_service.GetHeadlessTabManager()) {
    headless_tab_manager_observation_.Observe(headless_manager);
  }
#endif  // !BUILDFLAG(IS_ANDROID)
}

AgentAPI::~AgentAPI() = default;

void AgentAPI::Shutdown() {
  if (agent_service_) {
    agent_service_->SetNavigationReviewDispatchCallback(
        agents::NavigationReviewDispatchCallback());
    agent_service_ = nullptr;
  }
#if !BUILDFLAG(IS_ANDROID)
  headless_tab_manager_observation_.Reset();
  pane_manager_observation_.Reset();
#endif  // !BUILDFLAG(IS_ANDROID)
  notification_manager_observation_.Reset();
  agent_service_observation_.Reset();
}

agents::NavigationReviewDispatchResult
AgentAPI::DispatchNavigationReviewRequest(
    const agents::NavigationReviewRequest& request) {
  if (!HasAgentTasksNavigationReviewListener(browser_context_,
                                             request.extension_id)) {
    return agents::NavigationReviewDispatchResult::kNoListener;
  }
  std::optional<int> tab_id = request.headless_tab_id
                                  ? request.headless_tab_id
                                  : ToExtensionTabId(request.tab);
  if (!tab_id) {
    return agents::NavigationReviewDispatchResult::kFailed;
  }
  DispatchAgentTasksNavigationReviewRequested(browser_context_, request,
                                              *tab_id);
  return agents::NavigationReviewDispatchResult::kDispatched;
}

void AgentAPI::OnAgentsChanged() {}

void AgentAPI::OnTaskStopped(const ExtensionId& extension_id,
                             const std::string& task_id,
                             agents::TaskStopReason reason) {
  DispatchAgentTasksTaskStopped(browser_context_, extension_id, task_id,
                                reason);
}

void AgentAPI::OnTaskPermissionsChanged(
    const ExtensionId& extension_id,
    const agents::TaskPermissionsChangeEvent& change) {
  DispatchAgentTasksTaskPermissionsChanged(browser_context_, extension_id,
                                           change);
}

void AgentAPI::OnFlyoutAction(
    const ExtensionId& extension_id,
    const agents::AgentService::FlyoutAction& action) {
#if !BUILDFLAG(IS_ANDROID)
  if (action.type == agents::AgentService::FlyoutAction::Type::kChatAboutTab &&
      pane_manager_observation_.IsObserving()) {
    MaybeGrantPendingTabAuthorization(browser_context_,
                                      pane_manager_observation_.GetSource(),
                                      extension_id, action.tab_id);
  }
#endif  // !BUILDFLAG(IS_ANDROID)
  api::agent::FlyoutAction api_action;
  api_action.type = ToApiFlyoutActionType(action.type);
  if (!action.id.empty()) {
    api_action.id = action.id;
  }
  api_action.tab_id = action.tab_id;
  auto event = std::make_unique<Event>(
      events::AGENT_ON_FLYOUT_ACTION, api::agent::OnFlyoutAction::kEventName,
      base::MakeRefCounted<EventArgs>(
          api::agent::OnFlyoutAction::Create(api_action)),
      browser_context_);
  // The action comes from a click in browser UI, like action.onClicked, so let
  // the agent respond with APIs that require a user gesture, such as
  // sidePanel.open().
  event->user_gesture = EventRouter::UserGestureState::kEnabled;
  // Only the agent whose flyout it is may learn about the action, and the IDs
  // in it are that agent's own.
  EventRouter::Get(browser_context_)
      ->DispatchEventToExtension(extension_id, std::move(event));
}

void AgentAPI::OnEntryPointAction(
    const ExtensionId& extension_id,
    const agents::AgentService::EntryPointAction& action) {
#if !BUILDFLAG(IS_ANDROID)
  if (action.type ==
          agents::AgentService::EntryPointAction::Type::kChatAboutTab &&
      pane_manager_observation_.IsObserving()) {
    MaybeGrantPendingTabAuthorization(browser_context_,
                                      pane_manager_observation_.GetSource(),
                                      extension_id, action.tab_id);
  }
#endif  // !BUILDFLAG(IS_ANDROID)
  DispatchAgentActionEntryPointAction(browser_context_, extension_id, action);
}

void AgentAPI::OnNotificationClicked(const ExtensionId& extension_id,
                                     const std::string& notification_id) {
  DispatchAgentNotificationClicked(browser_context_, extension_id,
                                   notification_id);
}

void AgentAPI::OnNotificationDismissed(const ExtensionId& extension_id,
                                       const std::string& notification_id) {
  DispatchAgentNotificationDismissed(browser_context_, extension_id,
                                     notification_id);
}

#if !BUILDFLAG(IS_ANDROID)
void AgentAPI::OnPanePresentationChanged(
    const agents::AgentPanePresentationChange& change) {
  DispatchAgentPanesPresentationChanged(browser_context_, change);
}

void AgentAPI::OnHeadlessTabCreated(const agents::AgentHeadlessTabInfo& tab) {
  DispatchAgentHeadlessTabCreated(browser_context_, tab);
}

void AgentAPI::OnHeadlessTabUpdated(int headless_tab_id,
                                    const agents::AgentHeadlessTabInfo& tab) {
  DispatchAgentHeadlessTabUpdated(browser_context_, headless_tab_id, tab);
}

void AgentAPI::OnHeadlessTabRemoved(
    const ExtensionId& agent_id,
    int headless_tab_id,
    agents::AgentHeadlessTabRemoveReason reason) {
  DispatchAgentHeadlessTabRemoved(browser_context_, agent_id, headless_tab_id,
                                  reason);
}
#endif  // !BUILDFLAG(IS_ANDROID)

// static
AgentAPIFactory* AgentAPIFactory::GetInstance() {
  static base::NoDestructor<AgentAPIFactory> instance;
  return instance.get();
}

AgentAPIFactory::AgentAPIFactory()
    : ProfileKeyedServiceFactory("AgentAPI",
                                 ProfileSelections::BuildForRegularProfile()) {
  DependsOn(EventRouterFactory::GetInstance());
  DependsOn(agents::AgentServiceFactory::GetInstance());
}

AgentAPIFactory::~AgentAPIFactory() = default;

std::unique_ptr<KeyedService>
AgentAPIFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  // Only profiles with agents need to dispatch agent events.
  agents::AgentService* agent_service =
      agents::AgentServiceFactory::GetForProfile(
          Profile::FromBrowserContext(context));
  if (!agent_service) {
    return nullptr;
  }
  return std::make_unique<AgentAPI>(context, *agent_service);
}

bool AgentAPIFactory::ServiceIsCreatedWithBrowserContext() const {
  return true;
}

bool AgentAPIFactory::ServiceIsNULLWhileTesting() const {
  return true;
}

AgentSetConversationsFunction::AgentSetConversationsFunction() = default;
AgentSetConversationsFunction::~AgentSetConversationsFunction() = default;

ExtensionFunction::ResponseAction AgentSetConversationsFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent::SetConversations::Params> params =
      api::agent::SetConversations::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  agents::AgentService* service = agents::AgentServiceFactory::GetForProfile(
      Profile::FromBrowserContext(browser_context()));
  if (!service) {
    return RespondNow(Error(kAgentsNotAvailableError));
  }

  if (params->conversations.size() > kMaxConversations) {
    return RespondNow(Error(kTooManyConversationsError,
                            base::NumberToString(kMaxConversations)));
  }

  std::vector<agents::Agent::Conversation> conversations;
  conversations.reserve(params->conversations.size());
  base::flat_set<std::string_view> ids;
  for (const api::agent::Conversation& input : params->conversations) {
    base::expected<agents::Agent::Conversation, std::string> conversation =
        ParseConversation(input);
    if (!conversation.has_value()) {
      return RespondNow(Error(std::move(conversation.error())));
    }
    if (!ids.insert(input.id).second) {
      return RespondNow(Error(kDuplicateIdError, input.id));
    }
    conversations.push_back(std::move(*conversation));
  }

  // AgentService decides which extensions are agents. Don't assume every
  // enabled extension with the `agent` key is one.
  if (!service->SetConversations(extension_id(), std::move(conversations))) {
    return RespondNow(Error(kAgentsNotAvailableError));
  }
  return RespondNow(NoArguments());
}

AgentUpdateConversationFunction::AgentUpdateConversationFunction() = default;
AgentUpdateConversationFunction::~AgentUpdateConversationFunction() = default;

ExtensionFunction::ResponseAction AgentUpdateConversationFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent::UpdateConversation::Params> params =
      api::agent::UpdateConversation::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  agents::AgentService* service = agents::AgentServiceFactory::GetForProfile(
      Profile::FromBrowserContext(browser_context()));
  if (!service) {
    return RespondNow(Error(kAgentsNotAvailableError));
  }

  base::expected<std::string, std::string> id = ParseId(params->id);
  if (!id.has_value()) {
    return RespondNow(Error(std::move(id.error())));
  }

  base::expected<agents::AgentService::ConversationUpdate, std::string> update =
      ParseConversationUpdate(params->update);
  if (!update.has_value()) {
    return RespondNow(Error(std::move(update.error())));
  }

  // AgentService decides which extensions are agents. Don't assume every
  // enabled extension with the `agent` key is one.
  if (!service->GetAgent(extension_id())) {
    return RespondNow(Error(kAgentsNotAvailableError));
  }
  if (!service->UpdateConversation(extension_id(), *id, std::move(*update))) {
    return RespondNow(Error(kConversationNotFoundError, *id));
  }
  return RespondNow(NoArguments());
}

AgentSetShortcutsFunction::AgentSetShortcutsFunction() = default;
AgentSetShortcutsFunction::~AgentSetShortcutsFunction() = default;

ExtensionFunction::ResponseAction AgentSetShortcutsFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent::SetShortcuts::Params> params =
      api::agent::SetShortcuts::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  agents::AgentService* service = agents::AgentServiceFactory::GetForProfile(
      Profile::FromBrowserContext(browser_context()));
  if (!service) {
    return RespondNow(Error(kAgentsNotAvailableError));
  }

  if (params->shortcuts.size() > kMaxShortcuts) {
    return RespondNow(
        Error(kTooManyShortcutsError, base::NumberToString(kMaxShortcuts)));
  }

  std::vector<agents::Agent::Shortcut> shortcuts;
  shortcuts.reserve(params->shortcuts.size());
  base::flat_set<std::string_view> ids;
  for (const api::agent::Shortcut& input : params->shortcuts) {
    base::expected<agents::Agent::Shortcut, std::string> shortcut =
        ParseShortcut(input);
    if (!shortcut.has_value()) {
      return RespondNow(Error(std::move(shortcut.error())));
    }
    if (!ids.insert(input.id).second) {
      return RespondNow(Error(kDuplicateIdError, input.id));
    }
    shortcuts.push_back(std::move(*shortcut));
  }

  // AgentService decides which extensions are agents. Don't assume every
  // enabled extension with the `agent` key is one.
  if (!service->SetShortcuts(extension_id(), std::move(shortcuts))) {
    return RespondNow(Error(kAgentsNotAvailableError));
  }
  return RespondNow(NoArguments());
}

}  // namespace extensions
