// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/agent/agent_api.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/i18n/rtl.h"
#include "base/memory/scoped_refptr.h"
#include "base/no_destructor.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/types/expected_macros.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/extensions/api/agent.h"
#include "extensions/browser/event_router.h"
#include "extensions/browser/event_router_factory.h"
#include "extensions/browser/extension_event_histogram_value.h"
#include "extensions/common/error_utils.h"

namespace extensions {

namespace {

constexpr size_t kMaxConversations = 100;
constexpr size_t kMaxIdLength = 256;
constexpr size_t kMaxShortcuts = 10;
constexpr size_t kMaxTextLength = 256;
// Largest timestamp representable by an ECMAScript Date (in milliseconds).
constexpr int64_t kMaxDateMs = 8'640'000'000'000'000;

constexpr char kAgentsNotAvailableError[] = "Agents are not available.";
constexpr char kTooManyConversationsError[] =
    "Too many conversations: maximum is *.";
constexpr char kTooManyShortcutsError[] = "Too many shortcuts: maximum is *.";
constexpr char kEmptyIdError[] = "ID must not be empty.";
constexpr char kDuplicateIdError[] = "Duplicate ID: *.";
constexpr char kConversationNotFoundError[] = "Conversation not found: *.";
constexpr char kTextTooLongError[] = "* is limited to * characters.";
constexpr char kEmptyTitleError[] = "Title must not be empty.";
constexpr char kControlCharacterError[] =
    "* must not contain control characters.";
constexpr char kInvalidLastActivityTimeError[] =
    "lastActivityTime must be between 0 and * milliseconds.";

// Validates an ID chosen by the agent. IDs are opaque and never rendered, so
// unlike display text they are not sanitized.
base::expected<std::string, std::string> ParseId(std::string_view input) {
  if (input.empty()) {
    return base::unexpected(kEmptyIdError);
  }
  // Count UTF-16 code units, like `SanitizeText()` and JavaScript's
  // `String.length`.
  if (base::UTF8ToUTF16(input).size() > kMaxIdLength) {
    return base::unexpected(ErrorUtils::FormatErrorMessage(
        kTextTooLongError, "ID", base::NumberToString(kMaxIdLength)));
  }
  return base::ok(std::string(input));
}

base::expected<std::u16string, std::string> SanitizeText(
    std::string_view input,
    std::string_view field_name) {
  std::u16string text = base::UTF8ToUTF16(input);
  if (text.size() > kMaxTextLength) {
    return base::unexpected(ErrorUtils::FormatErrorMessage(
        kTextTooLongError, field_name, base::NumberToString(kMaxTextLength)));
  }
  // Collapse whitespace before rejecting control characters so whitespace
  // controls such as \t, \n, \r, \v, \f, and U+0085 are normalized to spaces
  // rather than rejected.
  text = base::CollapseWhitespace(text,
                                  /*trim_sequences_with_line_breaks=*/false);
  if (std::ranges::any_of(
          text, [](char16_t c) { return base::IsUnicodeControl(c); })) {
    return base::unexpected(
        ErrorUtils::FormatErrorMessage(kControlCharacterError, field_name));
  }
  base::i18n::EnsureTerminatedDirectionalFormatting(&text);
  return text;
}

base::expected<std::u16string, std::string> SanitizeTitle(
    std::string_view input) {
  ASSIGN_OR_RETURN(std::u16string title, SanitizeText(input, "Title"));
  if (title.empty()) {
    return base::unexpected(kEmptyTitleError);
  }
  return title;
}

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

}  // namespace

AgentAPI::AgentAPI(content::BrowserContext* context,
                   agents::AgentService& agent_service)
    : browser_context_(context) {
  agent_service_observation_.Observe(&agent_service);
}

AgentAPI::~AgentAPI() = default;

void AgentAPI::Shutdown() {
  agent_service_observation_.Reset();
}

void AgentAPI::OnAgentsChanged() {}

void AgentAPI::OnFlyoutAction(
    const ExtensionId& extension_id,
    const agents::AgentService::FlyoutAction& action) {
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
