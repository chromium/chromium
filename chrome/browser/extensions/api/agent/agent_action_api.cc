// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/agent/agent_action_api.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/i18n/rtl.h"
#include "base/memory/scoped_refptr.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/types/expected.h"
#include "base/types/expected_macros.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/extensions/api/agent_action.h"
#include "extensions/browser/event_router.h"
#include "extensions/browser/extension_event_histogram_value.h"
#include "extensions/common/constants.h"
#include "extensions/common/error_utils.h"
#include "extensions/common/extension.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace extensions {

namespace {

constexpr size_t kMaxTooltipLength = 256;

constexpr char kAgentsNotAvailableError[] = "Agents are not available.";
constexpr char kInvalidFlyoutPathError[] =
    "Flyout path must be an extension-relative resource path.";
constexpr char kInvalidBadgeCountError[] = "Badge count must be positive.";
constexpr char kTextTooLongError[] = "* is limited to * characters.";
constexpr char kControlCharacterError[] =
    "* must not contain control characters.";

base::expected<agents::AgentService*, std::string> ResolveAgentService(
    content::BrowserContext* browser_context,
    const ExtensionId& extension_id) {
  agents::AgentService* service = agents::AgentServiceFactory::GetForProfile(
      Profile::FromBrowserContext(browser_context));
  if (!service || !service->GetAgent(extension_id)) {
    return base::unexpected(kAgentsNotAvailableError);
  }
  return service;
}

// TODO(crbug.com/593046030): Deduplicate with `agent_api_utils::SanitizeText`.
base::expected<std::u16string, std::string> SanitizeTooltip(
    std::string_view input) {
  std::u16string text = base::UTF8ToUTF16(input);
  if (text.size() > kMaxTooltipLength) {
    return base::unexpected(ErrorUtils::FormatErrorMessage(
        kTextTooLongError, "Tooltip", base::NumberToString(kMaxTooltipLength)));
  }
  text = base::CollapseWhitespace(text,
                                  /*trim_sequences_with_line_breaks=*/false);
  if (std::ranges::any_of(
          text, [](char16_t c) { return base::IsUnicodeControl(c); })) {
    return base::unexpected(
        ErrorUtils::FormatErrorMessage(kControlCharacterError, "Tooltip"));
  }
  base::i18n::EnsureTerminatedDirectionalFormatting(&text);
  return text;
}

agents::Agent::Badge::Type FromApiIndicatorType(
    api::agent_action::IndicatorType type) {
  switch (type) {
    case api::agent_action::IndicatorType::kWorking:
      return agents::Agent::Badge::Type::kWorking;
    case api::agent_action::IndicatorType::kNeedsAttention:
      return agents::Agent::Badge::Type::kNeedsAttention;
    case api::agent_action::IndicatorType::kDone:
      return agents::Agent::Badge::Type::kDone;
    case api::agent_action::IndicatorType::kError:
      return agents::Agent::Badge::Type::kError;
    case api::agent_action::IndicatorType::kNone:
      break;
  }
  NOTREACHED();
}

api::agent_action::EntryPointActionType ToApiEntryPointActionType(
    agents::AgentService::EntryPointAction::Type type) {
  using Type = agents::AgentService::EntryPointAction::Type;
  switch (type) {
    case Type::kClick:
      return api::agent_action::EntryPointActionType::kClick;
    case Type::kNewConversation:
      return api::agent_action::EntryPointActionType::kNewConversation;
    case Type::kChatAboutTab:
      return api::agent_action::EntryPointActionType::kChatAboutTab;
  }
  NOTREACHED();
}

}  // namespace

void DispatchAgentActionEntryPointAction(
    content::BrowserContext* browser_context,
    const ExtensionId& extension_id,
    const agents::AgentService::EntryPointAction& action) {
  EventRouter* event_router = EventRouter::Get(browser_context);
  if (!event_router) {
    return;
  }
  api::agent_action::EntryPointAction api_action;
  api_action.type = ToApiEntryPointActionType(action.type);
  api_action.window_id = action.window_id;
  api_action.tab_id = action.tab_id;

  auto event = std::make_unique<Event>(
      events::AGENT_ACTION_ON_ENTRY_POINT_ACTION,
      api::agent_action::OnEntryPointAction::kEventName,
      base::MakeRefCounted<EventArgs>(
          api::agent_action::OnEntryPointAction::Create(api_action)),
      browser_context);
  event->user_gesture = EventRouter::UserGestureState::kEnabled;
  event_router->DispatchEventToExtension(extension_id, std::move(event));
}

AgentActionSetFlyoutFunction::AgentActionSetFlyoutFunction() = default;
AgentActionSetFlyoutFunction::~AgentActionSetFlyoutFunction() = default;

ExtensionFunction::ResponseAction AgentActionSetFlyoutFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent_action::SetFlyout::Params> params =
      api::agent_action::SetFlyout::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  ASSIGN_OR_RETURN(
      agents::AgentService * service,
      ResolveAgentService(browser_context(), extension_id()),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  GURL flyout_url;
  if (!params->path.empty()) {
    GURL resolved = extension()->GetResourceURL(params->path);
    if (!resolved.is_valid() || !resolved.SchemeIs(kExtensionScheme) ||
        url::Origin::Create(resolved) != extension()->origin()) {
      return RespondNow(Error(kInvalidFlyoutPathError));
    }
    flyout_url = std::move(resolved);
  }

  if (!service->SetFlyoutUrl(extension_id(), std::move(flyout_url))) {
    return RespondNow(Error(kInvalidFlyoutPathError));
  }
  return RespondNow(NoArguments());
}

AgentActionSetBadgeFunction::AgentActionSetBadgeFunction() = default;
AgentActionSetBadgeFunction::~AgentActionSetBadgeFunction() = default;

ExtensionFunction::ResponseAction AgentActionSetBadgeFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent_action::SetBadge::Params> params =
      api::agent_action::SetBadge::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  ASSIGN_OR_RETURN(
      agents::AgentService * service,
      ResolveAgentService(browser_context(), extension_id()),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  agents::Agent::Badge badge;
  badge.type = FromApiIndicatorType(params->badge.type);
  if (params->badge.count) {
    if (*params->badge.count <= 0) {
      return RespondNow(Error(kInvalidBadgeCountError));
    }
    if (badge.type != agents::Agent::Badge::Type::kWorking) {
      badge.count = *params->badge.count;
    }
  }
  if (params->badge.tooltip) {
    ASSIGN_OR_RETURN(
        badge.tooltip, SanitizeTooltip(*params->badge.tooltip),
        [&](std::string error) { return RespondNow(Error(std::move(error))); });
  }

  if (!service->SetBadge(extension_id(), std::move(badge))) {
    return RespondNow(Error(kAgentsNotAvailableError));
  }
  return RespondNow(NoArguments());
}

AgentActionClearBadgeFunction::AgentActionClearBadgeFunction() = default;
AgentActionClearBadgeFunction::~AgentActionClearBadgeFunction() = default;

ExtensionFunction::ResponseAction AgentActionClearBadgeFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  ASSIGN_OR_RETURN(
      agents::AgentService * service,
      ResolveAgentService(browser_context(), extension_id()),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  if (!service->ClearBadge(extension_id())) {
    return RespondNow(Error(kAgentsNotAvailableError));
  }
  return RespondNow(NoArguments());
}

}  // namespace extensions
