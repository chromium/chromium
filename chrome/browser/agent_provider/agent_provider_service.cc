// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agent_provider/agent_provider_service.h"

#include <utility>

#include "base/check.h"
#include "base/strings/string_util.h"
#include "base/uuid.h"
#include "chrome/browser/profiles/profile.h"
#include "extensions/common/extension.h"
#include "extensions/common/manifest_handlers/description_info.h"
#include "extensions/common/mojom/api_permission_id.mojom-shared.h"
#include "extensions/common/permissions/permissions_data.h"

namespace agent_provider {

namespace {

bool IsEligibleAgentProvider(const extensions::Extension& ext) {
  return ext.permissions_data()->HasAPIPermission(
      extensions::mojom::APIPermissionID::kAgentProvider);
}

AgentDescriptor BuildDescriptor(const extensions::Extension& ext) {
  AgentDescriptor desc;
  desc.extension_id = ext.id();
  desc.name = !ext.short_name().empty() ? ext.short_name() : ext.name();
  desc.description = extensions::DescriptionInfo::GetDescription(ext);
  return desc;
}

}  // namespace

AgentDescriptor::AgentDescriptor() = default;
AgentDescriptor::AgentDescriptor(const AgentDescriptor&) = default;
AgentDescriptor& AgentDescriptor::operator=(const AgentDescriptor&) = default;
AgentDescriptor::AgentDescriptor(AgentDescriptor&&) noexcept = default;
AgentDescriptor& AgentDescriptor::operator=(AgentDescriptor&&) noexcept =
    default;
AgentDescriptor::~AgentDescriptor() = default;

TaskRecord::TaskRecord() = default;
TaskRecord::TaskRecord(const TaskRecord&) = default;
TaskRecord& TaskRecord::operator=(const TaskRecord&) = default;
TaskRecord::TaskRecord(TaskRecord&&) noexcept = default;
TaskRecord& TaskRecord::operator=(TaskRecord&&) noexcept = default;
TaskRecord::~TaskRecord() = default;

DispatchedMessage::DispatchedMessage() = default;
DispatchedMessage::DispatchedMessage(const DispatchedMessage&) = default;
DispatchedMessage& DispatchedMessage::operator=(const DispatchedMessage&) =
    default;
DispatchedMessage::DispatchedMessage(DispatchedMessage&&) noexcept = default;
DispatchedMessage& DispatchedMessage::operator=(DispatchedMessage&&) noexcept =
    default;
DispatchedMessage::~DispatchedMessage() = default;

SendMessageRequest::SendMessageRequest() = default;
SendMessageRequest::SendMessageRequest(SendMessageRequest&&) noexcept = default;
SendMessageRequest& SendMessageRequest::operator=(
    SendMessageRequest&&) noexcept = default;
SendMessageRequest::~SendMessageRequest() = default;

TaskUpdateInput::TaskUpdateInput() = default;
TaskUpdateInput::TaskUpdateInput(const TaskUpdateInput&) = default;
TaskUpdateInput& TaskUpdateInput::operator=(const TaskUpdateInput&) = default;
TaskUpdateInput::TaskUpdateInput(TaskUpdateInput&&) noexcept = default;
TaskUpdateInput& TaskUpdateInput::operator=(TaskUpdateInput&&) noexcept =
    default;
TaskUpdateInput::~TaskUpdateInput() = default;

AgentProviderService::ActiveTask::ActiveTask() = default;
AgentProviderService::ActiveTask::ActiveTask(TaskRecord record,
                                             SettleCallback settle_callback)
    : record(std::move(record)), settle_callback(std::move(settle_callback)) {}
AgentProviderService::ActiveTask::ActiveTask(ActiveTask&&) noexcept = default;
AgentProviderService::ActiveTask& AgentProviderService::ActiveTask::operator=(
    ActiveTask&&) noexcept = default;
AgentProviderService::ActiveTask::~ActiveTask() = default;

AgentProviderService::AgentProviderService(Profile* profile)
    : profile_(profile) {
  CHECK(profile_);
  registry_observation_.Observe(extensions::ExtensionRegistry::Get(profile_));
}

AgentProviderService::~AgentProviderService() = default;

void AgentProviderService::Shutdown() {
  registry_observation_.Reset();
  active_tasks_.clear();
}

void AgentProviderService::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void AgentProviderService::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

std::vector<AgentDescriptor> AgentProviderService::GetRegisteredAgents() const {
  std::vector<AgentDescriptor> result;
  auto* registry = extensions::ExtensionRegistry::Get(profile_);
  for (const scoped_refptr<const extensions::Extension>& ext :
       registry->enabled_extensions()) {
    if (ext && IsEligibleAgentProvider(*ext)) {
      result.push_back(BuildDescriptor(*ext));
    }
  }
  return result;
}

std::optional<AgentDescriptor> AgentProviderService::GetAgent(
    const extensions::ExtensionId& extension_id) const {
  const extensions::Extension* ext =
      extensions::ExtensionRegistry::Get(profile_)
          ->enabled_extensions()
          .GetByID(extension_id);
  if (!ext || !IsEligibleAgentProvider(*ext)) {
    return std::nullopt;
  }
  return BuildDescriptor(*ext);
}

base::expected<std::string, std::string> AgentProviderService::SendMessage(
    SendMessageRequest request,
    SettleCallback settle_callback) {
  if (base::TrimWhitespaceASCII(request.prompt, base::TRIM_ALL).empty()) {
    return base::unexpected("Prompt must not be empty.");
  }

  std::optional<AgentDescriptor> agent = GetAgent(request.extension_id);
  if (!agent) {
    return base::unexpected("Agent provider is not available.");
  }

  if (CountActiveTasksForExtension(agent->extension_id) >=
      kMaxActiveTasksPerExtension) {
    return base::unexpected(
        "Agent provider has reached the maximum number of active tasks.");
  }

  // TODO(b/594010661): Add page-context eligibility checks and an explicit
  // no-page signal when introducing `tabId` support.
  // TODO(b/594010661): Add browser-side task cancellation/expiration so
  // unanswered tasks do not remain in `active_tasks_` indefinitely.
  std::string task_id = base::Uuid::GenerateRandomV4().AsLowercaseString();

  TaskRecord record;
  record.task_id = task_id;
  record.extension_id = agent->extension_id;
  record.prompt = request.prompt;
  record.status = TaskStatus::kWorking;
  active_tasks_.emplace(
      task_id, ActiveTask(std::move(record), std::move(settle_callback)));

  DispatchedMessage dispatched;
  dispatched.task_id = task_id;
  dispatched.prompt = request.prompt;

  for (Observer& observer : observers_) {
    observer.OnMessageDispatched(agent->extension_id, dispatched);
  }

  return base::ok(std::move(task_id));
}

base::expected<void, std::string> AgentProviderService::OnTaskUpdated(
    const extensions::ExtensionId& sender_ext_id,
    TaskUpdateInput input) {
  auto it = active_tasks_.find(input.task_id);
  if (it == active_tasks_.end() ||
      it->second.record.extension_id != sender_ext_id) {
    return base::unexpected("Task not found.");
  }

  const bool has_error = input.error.has_value() && !input.error->empty();
  if (!input.text.has_value() && !has_error) {
    return base::unexpected("Task update must include text or error.");
  }

  ActiveTask settled = std::move(it->second);
  active_tasks_.erase(it);

  if (has_error) {
    settled.record.status = TaskStatus::kFailed;
    settled.record.error_message = *input.error;
    settled.record.response_text = input.text.value_or("");
  } else {
    settled.record.status = TaskStatus::kCompleted;
    settled.record.response_text = *input.text;
    settled.record.error_message.clear();
  }

  if (settled.settle_callback) {
    std::move(settled.settle_callback).Run(settled.record);
  }
  return base::ok();
}

void AgentProviderService::OnExtensionUnloaded(
    content::BrowserContext* browser_context,
    const extensions::Extension* extension,
    extensions::UnloadedExtensionReason reason) {
  if (!extension) {
    return;
  }

  std::vector<ActiveTask> failed_tasks;
  for (auto it = active_tasks_.begin(); it != active_tasks_.end();) {
    if (it->second.record.extension_id == extension->id()) {
      it->second.record.status = TaskStatus::kFailed;
      it->second.record.error_message =
          "Agent provider extension was unloaded.";
      failed_tasks.push_back(std::move(it->second));
      it = active_tasks_.erase(it);
    } else {
      ++it;
    }
  }

  for (ActiveTask& task : failed_tasks) {
    if (task.settle_callback) {
      std::move(task.settle_callback).Run(task.record);
    }
  }
}

size_t AgentProviderService::CountActiveTasksForExtension(
    const extensions::ExtensionId& extension_id) const {
  size_t count = 0;
  for (const auto& [id, task] : active_tasks_) {
    if (task.record.extension_id == extension_id) {
      ++count;
    }
  }
  return count;
}

}  // namespace agent_provider
