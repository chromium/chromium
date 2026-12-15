// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/agent_provider/agent_provider_api.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/memory/scoped_refptr.h"
#include "base/no_destructor.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/types/expected.h"
#include "chrome/browser/agent_provider/agent_provider_service.h"
#include "chrome/browser/agent_provider/agent_provider_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/extensions/api/agent_provider.h"
#include "content/public/browser/browser_context.h"
#include "extensions/browser/event_router.h"
#include "extensions/browser/event_router_factory.h"
#include "extensions/browser/extension_event_histogram_value.h"
#include "extensions/common/error_utils.h"

namespace extensions {

namespace {

constexpr size_t kMaxTaskIdLength = 256;
constexpr size_t kMaxTextLength = 65536;
constexpr size_t kMaxErrorLength = 1024;

constexpr char kAgentProviderNotAvailableError[] =
    "Agent provider is not available.";
constexpr char kEmptyTaskIdError[] = "taskId must not be empty.";
constexpr char kEmptyErrorMessageError[] =
    "error must not be empty when provided.";
constexpr char kMissingTextOrError[] =
    "Task update must provide text or error.";
constexpr char kFieldTooLongError[] = "* is limited to * characters.";

base::expected<std::string, std::string> ValidateTaskId(
    std::string_view input) {
  if (input.empty()) {
    return base::unexpected(kEmptyTaskIdError);
  }
  if (base::UTF8ToUTF16(input).size() > kMaxTaskIdLength) {
    return base::unexpected(ErrorUtils::FormatErrorMessage(
        kFieldTooLongError, "taskId", base::NumberToString(kMaxTaskIdLength)));
  }
  return base::ok(std::string(input));
}

}  // namespace

AgentProviderAPI::AgentProviderAPI(
    content::BrowserContext* context,
    agent_provider::AgentProviderService& agent_provider_service)
    : browser_context_(context) {
  service_observation_.Observe(&agent_provider_service);
}

AgentProviderAPI::~AgentProviderAPI() = default;

void AgentProviderAPI::Shutdown() {
  service_observation_.Reset();
}

void AgentProviderAPI::OnMessageDispatched(
    const ExtensionId& extension_id,
    const agent_provider::DispatchedMessage& message) {
  api::agent_provider::SendMessageDetails details;
  details.task_id = message.task_id;
  details.prompt = message.prompt;

  auto event = std::make_unique<Event>(
      events::AGENT_PROVIDER_ON_SEND_MESSAGE,
      api::agent_provider::OnSendMessage::kEventName,
      base::MakeRefCounted<EventArgs>(
          api::agent_provider::OnSendMessage::Create(details)),
      browser_context_);
  EventRouter::Get(browser_context_)
      ->DispatchEventToExtension(extension_id, std::move(event));
}

// static
AgentProviderAPIFactory* AgentProviderAPIFactory::GetInstance() {
  static base::NoDestructor<AgentProviderAPIFactory> instance;
  return instance.get();
}

AgentProviderAPIFactory::AgentProviderAPIFactory()
    : ProfileKeyedServiceFactory("AgentProviderAPI",
                                 ProfileSelections::BuildForRegularProfile()) {
  DependsOn(EventRouterFactory::GetInstance());
  DependsOn(agent_provider::AgentProviderServiceFactory::GetInstance());
}

AgentProviderAPIFactory::~AgentProviderAPIFactory() = default;

std::unique_ptr<KeyedService>
AgentProviderAPIFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  agent_provider::AgentProviderService* service =
      agent_provider::AgentProviderServiceFactory::GetForProfile(
          Profile::FromBrowserContext(context));
  if (!service) {
    return nullptr;
  }
  return std::make_unique<AgentProviderAPI>(context, *service);
}

bool AgentProviderAPIFactory::ServiceIsCreatedWithBrowserContext() const {
  return true;
}

bool AgentProviderAPIFactory::ServiceIsNULLWhileTesting() const {
  return true;
}

AgentProviderUpdateTaskFunction::AgentProviderUpdateTaskFunction() = default;
AgentProviderUpdateTaskFunction::~AgentProviderUpdateTaskFunction() = default;

ExtensionFunction::ResponseAction AgentProviderUpdateTaskFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent_provider::UpdateTask::Params> params =
      api::agent_provider::UpdateTask::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  agent_provider::AgentProviderService* service =
      agent_provider::AgentProviderServiceFactory::GetForProfile(
          Profile::FromBrowserContext(browser_context()));
  if (!service) {
    return RespondNow(Error(kAgentProviderNotAvailableError));
  }

  const api::agent_provider::TaskUpdate& update = params->update;
  base::expected<std::string, std::string> task_id =
      ValidateTaskId(update.task_id);
  if (!task_id.has_value()) {
    return RespondNow(Error(std::move(task_id).error()));
  }

  if (!update.text.has_value() && !update.error.has_value()) {
    return RespondNow(Error(kMissingTextOrError));
  }

  if (update.text.has_value() &&
      base::UTF8ToUTF16(*update.text).size() > kMaxTextLength) {
    return RespondNow(Error(kFieldTooLongError, "text",
                            base::NumberToString(kMaxTextLength)));
  }

  if (update.error.has_value()) {
    if (update.error->empty()) {
      return RespondNow(Error(kEmptyErrorMessageError));
    }
    if (base::UTF8ToUTF16(*update.error).size() > kMaxErrorLength) {
      return RespondNow(Error(kFieldTooLongError, "error",
                              base::NumberToString(kMaxErrorLength)));
    }
  }

  agent_provider::TaskUpdateInput input;
  input.task_id = std::move(*task_id);
  input.text = update.text;
  input.error = update.error;

  base::expected<void, std::string> result =
      service->OnTaskUpdated(extension_id(), std::move(input));
  if (!result.has_value()) {
    return RespondNow(Error(std::move(result).error()));
  }
  return RespondNow(NoArguments());
}

}  // namespace extensions
