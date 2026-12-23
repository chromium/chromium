// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/agent_provider_controller.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "chrome/browser/actor/tools/gemini_panel_tool_request.h"
#include "chrome/browser/agent_provider/agent_provider_service.h"
#include "chrome/browser/agent_provider/agent_provider_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "components/actor/core/tool_declaration.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "extensions/common/extension_features.h"

namespace ttc {

namespace {

constexpr base::TimeDelta kDelegateTaskTimeout = base::Seconds(60);
constexpr size_t kMaxAgentNameBytes = 64;
constexpr size_t kMaxAgentDescriptionBytes = 160;
constexpr size_t kMaxDescribedAgents = 16;

std::string SanitizeAgentMetadata(std::string_view input, size_t max_bytes) {
  std::string replaced;
  replaced.reserve(input.size());
  for (char c : input) {
    const unsigned char uc = static_cast<unsigned char>(c);
    replaced.push_back((uc < 0x20 || uc == 0x7F) ? ' ' : c);
  }
  std::string collapsed = base::CollapseWhitespaceASCII(
      replaced, /*trim_sequences_with_line_breaks=*/true);
  std::string clipped;
  base::TruncateUTF8ToByteSize(collapsed, max_bytes, &clipped);
  if (clipped.size() < collapsed.size()) {
    clipped += "...";
  }
  return clipped;
}

void SyncDelegateTaskAgentIds(
    std::vector<agent_provider::AgentDescriptor>& agents,
    std::vector<std::string>& session_agent_ids) {
  std::ranges::sort(agents, {}, &agent_provider::AgentDescriptor::extension_id);
  for (const agent_provider::AgentDescriptor& agent : agents) {
    if (!std::ranges::contains(session_agent_ids, agent.extension_id)) {
      session_agent_ids.push_back(agent.extension_id);
    }
  }
}

std::optional<int> FindDelegateTaskHandle(
    const std::vector<std::string>& session_agent_ids,
    std::string_view extension_id) {
  for (size_t i = 0; i < session_agent_ids.size(); ++i) {
    if (session_agent_ids[i] == extension_id) {
      return static_cast<int>(i + 1);
    }
  }
  return std::nullopt;
}

std::optional<int> ParseDelegateTaskHandle(const base::Value& value) {
  if (std::optional<int> id = value.GetIfInt()) {
    return *id >= 1 ? id : std::nullopt;
  }
  if (std::optional<double> d = value.GetIfDouble()) {
    if (!std::isfinite(*d) || std::trunc(*d) != *d || *d < 1.0 ||
        *d > static_cast<double>(std::numeric_limits<int>::max())) {
      return std::nullopt;
    }
    return static_cast<int>(*d);
  }
  return std::nullopt;
}

ToolDefinition BuildDelegateTaskToolDefinition(
    const std::vector<agent_provider::AgentDescriptor>& agents,
    const std::vector<std::string>& session_agent_ids) {
  CHECK(base::FeatureList::IsEnabled(extensions_features::kApiAgentProvider));
  base::ListValue agent_enum;
  std::string agent_summary;
  const size_t described_count = std::min(agents.size(), kMaxDescribedAgents);
  for (size_t i = 0; i < agents.size(); ++i) {
    const agent_provider::AgentDescriptor& agent = agents[i];
    std::optional<int> handle =
        FindDelegateTaskHandle(session_agent_ids, agent.extension_id);
    if (!handle.has_value()) {
      continue;
    }
    agent_enum.Append(*handle);
    if (i >= described_count) {
      continue;
    }
    if (!agent_summary.empty()) {
      agent_summary += "; ";
    }
    const std::string sanitized_name =
        SanitizeAgentMetadata(agent.name, kMaxAgentNameBytes);
    base::StrAppend(
        &agent_summary,
        {base::NumberToString(*handle), " (",
         sanitized_name.empty() ? std::string("unnamed") : sanitized_name});
    const std::string sanitized_description =
        SanitizeAgentMetadata(agent.description, kMaxAgentDescriptionBytes);
    if (!sanitized_description.empty()) {
      base::StrAppend(&agent_summary, {": ", sanitized_description});
    }
    agent_summary += ")";
  }
  if (agents.size() > described_count) {
    base::StrAppend(
        &agent_summary,
        {"; (+", base::NumberToString(agents.size() - described_count),
         " more)"});
  }

  base::ListValue required;
  required.Append("prompt");
  if (agents.size() > 1) {
    required.Append("agent_id");
  }

  actor::ToolDeclaration delegate_task(
      std::string(AgentProviderController::kDelegateTaskToolName),
      base::StrCat(
          {"Delegate a task or prompt to an installed browser agent extension "
           "and wait for its text response. Use this whenever the user asks to "
           "ask, talk to, or delegate a task to one of the installed agents "
           "below by name (even with minor speech transcription differences) "
           "or requests a capability listed for one of them. Available agents "
           "(extension-supplied names/descriptions): ",
           agent_summary,
           ". Do not use for general Chrome side-panel requests when no "
           "installed agent applies (use ",
           actor::PromptGeminiPanelToolRequest::kModelFacingName,
           " instead)."}),
      base::DictValue()
          .Set("type", "object")
          .Set("properties",
               base::DictValue()
                   .Set("prompt", base::DictValue()
                                      .Set("type", "string")
                                      .Set("description",
                                           "Self-contained prompt or task "
                                           "instruction to send to the agent "
                                           "extension."))
                   .Set("agent_id",
                        base::DictValue()
                            .Set("type", "integer")
                            .Set("description",
                                 base::StrCat(
                                     {"Target installed agent ID. Optional if "
                                      "only one agent is installed. "
                                      "Available: ",
                                      agent_summary}))
                            .Set("enum", std::move(agent_enum))))
          .Set("required", std::move(required)),
      {});
  return ToolDefinition(std::move(delegate_task),
                        ToolDefinition::Behavior::kBlocking,
                        ToolDefinition::Verbalization::kStandard);
}

}  // namespace

AgentProviderController::AgentProviderController(Profile& profile)
    : profile_(profile) {
  CHECK(base::FeatureList::IsEnabled(extensions_features::kApiAgentProvider));
}

AgentProviderController::~AgentProviderController() = default;

std::optional<ToolDefinition>
AgentProviderController::MaybeBuildToolDefinition() {
  agent_provider::AgentProviderService* service =
      agent_provider::AgentProviderServiceFactory::GetForProfile(
          &profile_.get());
  if (!service) {
    return std::nullopt;
  }
  std::vector<agent_provider::AgentDescriptor> agents =
      service->GetRegisteredAgents();
  if (agents.empty()) {
    return std::nullopt;
  }
  SyncDelegateTaskAgentIds(agents, session_agent_ids_);
  return BuildDelegateTaskToolDefinition(agents, session_agent_ids_);
}

void AgentProviderController::DelegateTask(const base::DictValue& arguments,
                                           ToolResponseCallback callback) {
  agent_provider::AgentProviderService* service =
      agent_provider::AgentProviderServiceFactory::GetForProfile(
          &profile_.get());
  if (!service) {
    std::move(callback).Run(
        ToolResponse::Error("Agent provider is not available."));
    return;
  }

  std::optional<std::string_view> prompt = arguments.FindStr("prompt");
  std::string trimmed_prompt =
      prompt ? std::string(base::TrimWhitespaceASCII(*prompt, base::TRIM_ALL))
             : std::string();
  if (trimmed_prompt.empty()) {
    std::move(callback).Run(
        ToolResponse::Error(actor::mojom::ActionResultCode::kArgumentsInvalid,
                            "Missing or empty prompt argument"));
    return;
  }

  std::vector<agent_provider::AgentDescriptor> agents =
      service->GetRegisteredAgents();
  SyncDelegateTaskAgentIds(agents, session_agent_ids_);

  std::string extension_id;
  if (const base::Value* agent_id_val = arguments.Find("agent_id");
      agent_id_val && !agent_id_val->is_none()) {
    std::optional<int> handle = ParseDelegateTaskHandle(*agent_id_val);
    if (!handle.has_value()) {
      std::move(callback).Run(
          ToolResponse::Error(actor::mojom::ActionResultCode::kArgumentsInvalid,
                              "Invalid agent_id argument"));
      return;
    }
    const size_t index = static_cast<size_t>(*handle - 1);
    if (index >= session_agent_ids_.size()) {
      std::move(callback).Run(ToolResponse::Error("Unknown agent_id"));
      return;
    }
    extension_id = session_agent_ids_[index];
  } else {
    if (agents.empty()) {
      std::move(callback).Run(ToolResponse::Error(
          "No enabled agent provider extension is available."));
      return;
    }
    if (agents.size() > 1) {
      std::move(callback).Run(
          ToolResponse::Error(actor::mojom::ActionResultCode::kArgumentsInvalid,
                              "Missing agent_id argument when multiple agent "
                              "providers are installed."));
      return;
    }
    extension_id = agents.front().extension_id;
  }

  agent_provider::SendMessageRequest req;
  req.extension_id = std::move(extension_id);
  req.prompt = std::move(trimmed_prompt);

  CHECK(!task_callback_);
  const uint64_t seq = ++task_seq_;
  task_callback_ = std::move(callback);
  task_timeout_.Start(FROM_HERE, kDelegateTaskTimeout,
                      base::BindOnce(&AgentProviderController::OnTaskTimeout,
                                     weak_factory_.GetWeakPtr(), seq));

  auto send_result = service->SendMessage(
      std::move(req), base::BindOnce(&AgentProviderController::OnTaskSettled,
                                     weak_factory_.GetWeakPtr(), seq));
  if (!send_result.has_value()) {
    task_timeout_.Stop();
    if (task_callback_) {
      ToolResponseCallback cb = std::move(task_callback_);
      std::move(cb).Run(ToolResponse::Error(send_result.error()));
    }
  }
}

void AgentProviderController::OnTaskSettled(
    uint64_t seq,
    const agent_provider::TaskRecord& record) {
  if (seq != task_seq_ || !task_callback_) {
    return;
  }
  task_timeout_.Stop();
  ToolResponseCallback cb = std::move(task_callback_);
  if (record.status == agent_provider::TaskStatus::kCompleted) {
    base::DictValue result;
    result.Set("response", record.response_text);
    if (std::optional<int> handle =
            FindDelegateTaskHandle(session_agent_ids_, record.extension_id)) {
      result.Set("agent_id", *handle);
    }
    std::move(cb).Run(ToolResponse::Success(std::move(result)));
    return;
  }
  std::move(cb).Run(ToolResponse::Error(record.error_message.empty()
                                            ? std::string("Agent task failed.")
                                            : record.error_message));
}

void AgentProviderController::OnTaskTimeout(uint64_t seq) {
  if (seq != task_seq_ || !task_callback_) {
    return;
  }
  ToolResponseCallback cb = std::move(task_callback_);
  std::move(cb).Run(
      ToolResponse::Error("Timed out waiting for agent provider response."));
}

}  // namespace ttc
