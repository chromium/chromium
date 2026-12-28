// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/agent/agent_tasks_api.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/types/expected.h"
#include "base/types/expected_macros.h"
#include "build/build_config.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_navigation_review.h"
#include "chrome/browser/agents/agent_permissions_manager.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_task_permission_request.h"
#include "chrome/browser/extensions/api/agent/agent_api_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/extensions/api/agent_tasks.h"
#include "components/tabs/public/tab_interface.h"
#include "extensions/common/error_utils.h"
#include "extensions/common/extension.h"
#include "url/origin.h"

namespace extensions {

namespace {

using agent_api_utils::kAgentsNotAvailableError;

constexpr size_t kMaxTaskOrigins = 100;
constexpr size_t kMaxTaskTabs = 100;

constexpr char kNavigationReviewNotFoundError[] =
    "No pending navigation review with id: *.";
constexpr char kNoActiveTaskError[] = "No active task for task: *.";
constexpr char kNotImplementedError[] = "Not implemented.";
constexpr char kSessionAttachFailedError[] = "Failed to attach session: *.";
constexpr char kSetTabInputLockedFailedError[] =
    "Failed to update tab input lock for tab: *.";
constexpr char kTooManyActiveTasksError[] = "Too many active tasks.";
constexpr char kTooManyOriginsError[] =
    "allowedOrigins is limited to * entries.";
constexpr char kTooManyReadTabsError[] =
    "allowedReadTabs is limited to * entries.";
constexpr char kTooManyWriteTabsError[] =
    "allowedWriteTabs is limited to * entries.";

struct TaskCallContext {
  raw_ptr<agents::AgentService> service = nullptr;
  raw_ptr<const agents::Agent> agent = nullptr;
  std::string task_id;
};

base::expected<TaskCallContext, std::string> ResolveTaskCallContext(
    content::BrowserContext* browser_context,
    const ExtensionId& extension_id,
    std::string_view raw_task_id) {
  ASSIGN_OR_RETURN(
      agents::AgentService * service,
      agent_api_utils::ResolveAgentService(browser_context, extension_id));
  const agents::Agent* agent = service->GetAgent(extension_id);
  CHECK(agent);
  ASSIGN_OR_RETURN(std::string task_id, agent_api_utils::ParseId(raw_task_id));
  return TaskCallContext{
      .service = service,
      .agent = agent,
      .task_id = std::move(task_id),
  };
}

base::expected<base::flat_set<tabs::TabHandle>, std::string> ParseTabHandles(
    const std::vector<int>& tab_ids,
    std::string_view too_many_error,
    content::BrowserContext* browser_context,
    const Extension* extension,
    bool ignore_missing) {
  if (tab_ids.size() > kMaxTaskTabs) {
    return base::unexpected(ErrorUtils::FormatErrorMessage(
        too_many_error, base::NumberToString(kMaxTaskTabs)));
  }
  std::vector<tabs::TabHandle> handles;
  handles.reserve(tab_ids.size());
  for (int tab_id : tab_ids) {
    if (ignore_missing) {
      if (base::expected<tabs::TabHandle, std::string> handle =
              agent_api_utils::ResolveTabHandle(tab_id, browser_context,
                                                extension);
          handle.has_value()) {
        handles.push_back(*handle);
      }
      continue;
    }
    ASSIGN_OR_RETURN(
        tabs::TabHandle handle,
        agent_api_utils::ResolveTabHandle(tab_id, browser_context, extension));
    handles.push_back(handle);
  }
  return base::flat_set<tabs::TabHandle>(std::move(handles));
}

base::expected<agents::Agent::Conversation::Permissions, std::string>
ParseTaskPermissions(const api::agent_tasks::TaskPermissions& input,
                     content::BrowserContext* browser_context,
                     const Extension* extension,
                     bool ignore_missing_tabs) {
  agents::Agent::Conversation::Permissions permissions;
  if (input.allowed_read_tabs) {
    ASSIGN_OR_RETURN(
        permissions.allowed_read_tabs,
        ParseTabHandles(*input.allowed_read_tabs, kTooManyReadTabsError,
                        browser_context, extension, ignore_missing_tabs));
  }
  if (input.allowed_write_tabs) {
    ASSIGN_OR_RETURN(
        permissions.allowed_write_tabs,
        ParseTabHandles(*input.allowed_write_tabs, kTooManyWriteTabsError,
                        browser_context, extension, ignore_missing_tabs));
  }
  if (input.allowed_origins) {
    if (input.allowed_origins->size() > kMaxTaskOrigins) {
      return base::unexpected(ErrorUtils::FormatErrorMessage(
          kTooManyOriginsError, base::NumberToString(kMaxTaskOrigins)));
    }
    std::vector<url::Origin> origins;
    origins.reserve(input.allowed_origins->size());
    for (const std::string& origin_str : *input.allowed_origins) {
      ASSIGN_OR_RETURN(url::Origin origin,
                       agent_api_utils::ParseOrigin(origin_str));
      origins.push_back(std::move(origin));
    }
    permissions.allowed_origins =
        base::flat_set<url::Origin>(std::move(origins));
  }
  return permissions;
}

api::agent_tasks::GrantedTaskPermissions ToApiGrantedTaskPermissions(
    const agents::TaskPermissionsSnapshot& snapshot) {
  api::agent_tasks::GrantedTaskPermissions result;
  result.allowed_read_tabs =
      agent_api_utils::ToExtensionTabIds(snapshot.allowed_read_tabs);
  result.allowed_write_tabs =
      agent_api_utils::ToExtensionTabIds(snapshot.allowed_write_tabs);
  result.allowed_origins.reserve(snapshot.allowed_origins.size());
  for (const url::Origin& origin : snapshot.allowed_origins) {
    result.allowed_origins.push_back(origin.Serialize());
  }
  return result;
}

api::agent_tasks::TaskPermissions ToApiTaskPermissions(
    const base::flat_set<tabs::TabHandle>& read_tabs,
    const base::flat_set<tabs::TabHandle>& write_tabs,
    const std::vector<url::Origin>& origins) {
  api::agent_tasks::TaskPermissions result;
  result.allowed_read_tabs = agent_api_utils::ToExtensionTabIds(read_tabs);
  result.allowed_write_tabs = agent_api_utils::ToExtensionTabIds(write_tabs);
  result.allowed_origins.emplace();
  result.allowed_origins->reserve(origins.size());
  for (const url::Origin& origin : origins) {
    result.allowed_origins->push_back(origin.Serialize());
  }
  return result;
}

api::agent_tasks::TaskPermissions ToApiTaskPermissions(
    const agents::Agent::Conversation::Permissions& permissions) {
  std::vector<url::Origin> origins(permissions.allowed_origins.begin(),
                                   permissions.allowed_origins.end());
  return ToApiTaskPermissions(permissions.allowed_read_tabs,
                              permissions.allowed_write_tabs, origins);
}

agents::NavigationReviewDecision FromApiNavigationReviewDecision(
    api::agent_tasks::NavigationReviewDecision decision) {
  switch (decision) {
    case api::agent_tasks::NavigationReviewDecision::kAllow:
      return agents::NavigationReviewDecision::kAllow;
    case api::agent_tasks::NavigationReviewDecision::kDeny:
      return agents::NavigationReviewDecision::kDeny;
    case api::agent_tasks::NavigationReviewDecision::kNone:
      break;
  }
  NOTREACHED();
}

struct SplitTabPermissions {
  agents::Agent::Conversation::Permissions implicit;
  agents::Agent::Conversation::Permissions prompted;
};

// Splits requested normal tabs into implicitly authorized vs. prompted tabs.
// `allowed_origins` is handled separately because origins never trigger a
// Chrome permission prompt in `chrome.agent.tasks`.
SplitTabPermissions SplitRequestedTabs(
    const Profile* profile,
    agents::AgentService& service,
    const ExtensionId& extension_id,
    bool auto_approve,
    const agents::Agent::Conversation::Permissions& existing,
    const agents::Agent::Conversation::Permissions& requested) {
  SplitTabPermissions split;
  if (auto_approve) {
    split.implicit.allowed_write_tabs = requested.allowed_write_tabs;
    for (tabs::TabHandle handle : requested.allowed_read_tabs) {
      if (!requested.allowed_write_tabs.contains(handle)) {
        split.implicit.allowed_read_tabs.insert(handle);
      }
    }
    return split;
  }
  for (tabs::TabHandle handle : requested.allowed_write_tabs) {
    const bool skip_prompt = agent_api_utils::IsTabAuthorizedWithoutPrompt(
        profile, service, extension_id, existing, handle,
        /*require_write=*/true);
    auto& target = skip_prompt ? split.implicit.allowed_write_tabs
                               : split.prompted.allowed_write_tabs;
    target.insert(handle);
  }
  for (tabs::TabHandle handle : requested.allowed_read_tabs) {
    if (requested.allowed_write_tabs.contains(handle)) {
      continue;
    }
    const bool skip_prompt = agent_api_utils::IsTabAuthorizedWithoutPrompt(
        profile, service, extension_id, existing, handle,
        /*require_write=*/false);
    auto& target = skip_prompt ? split.implicit.allowed_read_tabs
                               : split.prompted.allowed_read_tabs;
    target.insert(handle);
  }
  return split;
}

// Adds non-disallowed `requested_origins` into `target` as agent fast-path
// origins (never prompts).
void AddRequestedOrigins(agents::AgentService& service,
                         const ExtensionId& extension_id,
                         const base::flat_set<url::Origin>& requested_origins,
                         agents::Agent::Conversation::Permissions& target) {
  const bool auto_approve = service.GetAutoApprovePermissions();
  for (const url::Origin& origin : requested_origins) {
    if (!auto_approve &&
        service.IsOriginDisallowedForAgent(extension_id, origin)) {
      continue;
    }
    const bool inserted = target.allowed_origins.insert(origin).second;
    // Preserve implicit `kUser` provenance for origins already in
    // `allowed_origins` with no explicit `allowed_origin_sources` entry.
    // Record `kAgent` unless the origin has a persisted grant: enterprise and
    // user always-allowed lists are re-checked dynamically on each navigation
    // (and merged with higher precedence in `ComputeTaskAllowedOrigins()`), so
    // removing an origin from those lists stops trusting it on an active task.
    if (inserted && !target.allowed_origin_sources.contains(origin)) {
      target.allowed_origin_sources[origin] =
          service.HasPersistedOriginPermission(extension_id, origin)
              ? agents::OriginPermissionSource::kUser
              : agents::OriginPermissionSource::kAgent;
    }
  }
}

void RefreshCommittedPersistedTabPermissions(
    agents::AgentService& service,
    const ExtensionId& extension_id,
    const agents::Agent::Conversation::Permissions& permissions) {
  for (tabs::TabHandle tab : permissions.allowed_write_tabs) {
    service.HasPersistedTabPermission(extension_id, tab, /*require_write=*/true,
                                      /*refresh_ttl=*/true);
  }
  for (tabs::TabHandle tab : permissions.allowed_read_tabs) {
    service.HasPersistedTabPermission(extension_id, tab,
                                      /*require_write=*/false,
                                      /*refresh_ttl=*/true);
  }
}

api::agent_tasks::TaskPermissionsResult BuildPermissionsResult(
    const agents::TaskPermissionsSnapshot& granted_snapshot,
    const agents::Agent::Conversation::Permissions& requested) {
  base::flat_set<tabs::TabHandle> withheld_write;
  for (tabs::TabHandle tab : requested.allowed_write_tabs) {
    if (!granted_snapshot.allowed_write_tabs.contains(tab)) {
      withheld_write.insert(tab);
    }
  }
  base::flat_set<tabs::TabHandle> withheld_read;
  for (tabs::TabHandle tab : requested.allowed_read_tabs) {
    if (!granted_snapshot.allowed_read_tabs.contains(tab) &&
        !granted_snapshot.allowed_write_tabs.contains(tab)) {
      withheld_read.insert(tab);
    }
  }
  std::vector<url::Origin> withheld_origins;
  for (const url::Origin& origin : requested.allowed_origins) {
    if (!std::ranges::contains(granted_snapshot.allowed_origins, origin)) {
      withheld_origins.push_back(origin);
    }
  }
  api::agent_tasks::TaskPermissionsResult result;
  result.granted = ToApiGrantedTaskPermissions(granted_snapshot);
  result.not_granted =
      ToApiTaskPermissions(withheld_read, withheld_write, withheld_origins);
  return result;
}

}  // namespace

AgentTasksStartTaskFunction::AgentTasksStartTaskFunction() = default;
AgentTasksStartTaskFunction::~AgentTasksStartTaskFunction() = default;

bool AgentTasksStartTaskFunction::ShouldKeepWorkerAliveIndefinitely() {
  return true;
}

ExtensionFunction::ResponseAction AgentTasksStartTaskFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent_tasks::StartTask::Params> params =
      api::agent_tasks::StartTask::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  ASSIGN_OR_RETURN(
      TaskCallContext context,
      ResolveTaskCallContext(browser_context(), extension_id(),
                             params->task_id),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  ASSIGN_OR_RETURN(
      std::u16string title, agent_api_utils::SanitizeTitle(params->task.title),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });
  std::u16string description;
  if (params->task.description) {
    ASSIGN_OR_RETURN(
        description,
        agent_api_utils::SanitizeText(*params->task.description, "Description"),
        [&](std::string error) { return RespondNow(Error(std::move(error))); });
  }

  agents::Agent::Conversation::Permissions requested;
  if (params->task.permissions) {
    ASSIGN_OR_RETURN(
        requested,
        ParseTaskPermissions(*params->task.permissions, browser_context(),
                             extension(), /*ignore_missing_tabs=*/false),
        [&](std::string error) { return RespondNow(Error(std::move(error))); });
  }

  const agents::Agent::Conversation* existing =
      agent_api_utils::FindConversation(*context.agent, context.task_id);
  if (existing && existing->active_task.has_value()) {
    api::agent_tasks::StartTaskResult result;
    result.status = api::agent_tasks::StartTaskStatus::kAlreadyActive;
    return RespondNow(
        ArgumentList(api::agent_tasks::StartTask::Results::Create(result)));
  }
  if (!existing && static_cast<size_t>(std::ranges::count_if(
                       context.agent->conversations,
                       &agents::Agent::Conversation::is_standalone_task)) >=
                       agents::AgentService::kMaxStandaloneTasksPerAgent) {
    return RespondNow(Error(kTooManyActiveTasksError));
  }

  Profile* profile = Profile::FromBrowserContext(browser_context());
  SplitTabPermissions split = SplitRequestedTabs(
      profile, *context.service, extension_id(),
      context.service->GetAutoApprovePermissions(), /*existing=*/{}, requested);

  if (split.prompted.allowed_read_tabs.empty() &&
      split.prompted.allowed_write_tabs.empty()) {
    agents::Agent::Conversation::Task task;
    task.title = std::move(title);
    task.description = std::move(description);
    AddRequestedOrigins(*context.service, extension_id(),
                        requested.allowed_origins, task.permissions);
    task.permissions.allowed_read_tabs = split.implicit.allowed_read_tabs;
    task.permissions.allowed_write_tabs = split.implicit.allowed_write_tabs;
    if (!context.service->StartStandaloneTask(extension_id(), context.task_id,
                                              std::move(task))) {
      const agents::Agent::Conversation* current =
          agent_api_utils::FindConversation(*context.agent, context.task_id);
      if (current && current->active_task.has_value()) {
        api::agent_tasks::StartTaskResult result;
        result.status = api::agent_tasks::StartTaskStatus::kAlreadyActive;
        return RespondNow(
            ArgumentList(api::agent_tasks::StartTask::Results::Create(result)));
      }
      return RespondNow(Error(kTooManyActiveTasksError));
    }
    RefreshCommittedPersistedTabPermissions(*context.service, extension_id(),
                                            split.implicit);
    std::optional<agents::TaskPermissionsSnapshot> snapshot =
        context.service->GetTaskPermissionsSnapshot(extension_id(),
                                                    context.task_id);
    api::agent_tasks::StartTaskResult result;
    result.status = api::agent_tasks::StartTaskStatus::kStarted;
    result.permissions = BuildPermissionsResult(
        snapshot.value_or(agents::TaskPermissionsSnapshot()), requested);
    return RespondNow(
        ArgumentList(api::agent_tasks::StartTask::Results::Create(result)));
  }

  agents::AgentTaskPermissionRequest request =
      agent_api_utils::BuildPermissionRequest(*context.agent, title,
                                              description, split.prompted);
  if (!agent_api_utils::RequestTaskPermission(
          profile, std::move(request),
          base::BindOnce(&AgentTasksStartTaskFunction::OnPermissionDecision,
                         this, std::move(context.task_id), std::move(title),
                         std::move(description), requested,
                         std::move(split.implicit)))) {
    api::agent_tasks::StartTaskResult result;
    result.status = api::agent_tasks::StartTaskStatus::kDeniedByUser;
    result.permissions.emplace();
    result.permissions->not_granted = ToApiTaskPermissions(requested);
    return RespondNow(
        ArgumentList(api::agent_tasks::StartTask::Results::Create(result)));
  }
  return RespondLater();
}

void AgentTasksStartTaskFunction::OnPermissionDecision(
    std::string task_id,
    std::u16string title,
    std::u16string description,
    agents::Agent::Conversation::Permissions requested,
    agents::Agent::Conversation::Permissions implicit_permissions,
    agents::AgentTaskPermissionResult decision_result) {
  base::expected<TaskCallContext, std::string> context =
      ResolveTaskCallContext(browser_context(), extension_id(), task_id);
  if (!context.has_value()) {
    Respond(Error(std::move(context.error())));
    return;
  }
  if (decision_result.decision !=
      agents::AgentTaskPermissionDecision::kAllowed) {
    api::agent_tasks::StartTaskResult result;
    result.status = api::agent_tasks::StartTaskStatus::kDeniedByUser;
    result.permissions.emplace();
    result.permissions->not_granted = ToApiTaskPermissions(requested);
    Respond(ArgumentList(api::agent_tasks::StartTask::Results::Create(result)));
    return;
  }

  Profile* profile = Profile::FromBrowserContext(browser_context());
  agents::Agent::Conversation::Task task;
  task.title = std::move(title);
  task.description = std::move(description);
  AddRequestedOrigins(*context->service, extension_id(),
                      requested.allowed_origins, task.permissions);

  agents::Agent::Conversation::Permissions user_granted;
  user_granted.allowed_write_tabs = decision_result.allowed_write_tabs;
  user_granted.allowed_read_tabs = decision_result.allowed_read_tabs;

  for (tabs::TabHandle tab : decision_result.allowed_write_tabs) {
    if (tab.Get()) {
      task.permissions.allowed_write_tabs.insert(tab);
    }
  }
  const bool auto_approve = context->service->GetAutoApprovePermissions();
  agents::Agent::Conversation::Permissions applied_implicit;
  for (tabs::TabHandle tab : implicit_permissions.allowed_write_tabs) {
    if (tab.Get() &&
        (auto_approve || agent_api_utils::IsTabAuthorizedWithoutPrompt(
                             profile, *context->service, extension_id(),
                             agents::Agent::Conversation::Permissions(), tab,
                             /*require_write=*/true))) {
      task.permissions.allowed_write_tabs.insert(tab);
      applied_implicit.allowed_write_tabs.insert(tab);
    }
  }
  for (tabs::TabHandle tab : decision_result.allowed_read_tabs) {
    if (tab.Get() && !task.permissions.allowed_write_tabs.contains(tab)) {
      task.permissions.allowed_read_tabs.insert(tab);
    }
  }
  for (tabs::TabHandle tab : implicit_permissions.allowed_read_tabs) {
    if (tab.Get() && !task.permissions.allowed_write_tabs.contains(tab) &&
        (auto_approve || agent_api_utils::IsTabAuthorizedWithoutPrompt(
                             profile, *context->service, extension_id(),
                             agents::Agent::Conversation::Permissions(), tab,
                             /*require_write=*/false))) {
      task.permissions.allowed_read_tabs.insert(tab);
      applied_implicit.allowed_read_tabs.insert(tab);
    }
  }

  if (!context->service->StartStandaloneTask(extension_id(), context->task_id,
                                             std::move(task))) {
    const agents::Agent::Conversation* current =
        agent_api_utils::FindConversation(*context->agent, context->task_id);
    if (current && current->active_task.has_value()) {
      api::agent_tasks::StartTaskResult result;
      result.status = api::agent_tasks::StartTaskStatus::kAlreadyActive;
      Respond(
          ArgumentList(api::agent_tasks::StartTask::Results::Create(result)));
      return;
    }
    Respond(Error(kTooManyActiveTasksError));
    return;
  }
  context->service->RecordGrantedPermissions(extension_id(), user_granted);
  RefreshCommittedPersistedTabPermissions(*context->service, extension_id(),
                                          applied_implicit);

  std::optional<agents::TaskPermissionsSnapshot> snapshot =
      context->service->GetTaskPermissionsSnapshot(extension_id(),
                                                   context->task_id);
  api::agent_tasks::StartTaskResult result;
  result.status = api::agent_tasks::StartTaskStatus::kStarted;
  result.permissions = BuildPermissionsResult(
      snapshot.value_or(agents::TaskPermissionsSnapshot()), requested);
  Respond(ArgumentList(api::agent_tasks::StartTask::Results::Create(result)));
}

AgentTasksSetTaskPermissionsFunction::AgentTasksSetTaskPermissionsFunction() =
    default;
AgentTasksSetTaskPermissionsFunction::~AgentTasksSetTaskPermissionsFunction() =
    default;

ExtensionFunction::ResponseAction AgentTasksSetTaskPermissionsFunction::Run() {
  std::optional<api::agent_tasks::SetTaskPermissions::Params> params =
      api::agent_tasks::SetTaskPermissions::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
  return RespondNow(Error(kNotImplementedError));
}

AgentTasksQueryTaskPermissionsFunction::
    AgentTasksQueryTaskPermissionsFunction() = default;
AgentTasksQueryTaskPermissionsFunction::
    ~AgentTasksQueryTaskPermissionsFunction() = default;

ExtensionFunction::ResponseAction
AgentTasksQueryTaskPermissionsFunction::Run() {
  std::optional<api::agent_tasks::QueryTaskPermissions::Params> params =
      api::agent_tasks::QueryTaskPermissions::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
  return RespondNow(Error(kNotImplementedError));
}

AgentTasksGetTaskPermissionsFunction::AgentTasksGetTaskPermissionsFunction() =
    default;
AgentTasksGetTaskPermissionsFunction::~AgentTasksGetTaskPermissionsFunction() =
    default;

ExtensionFunction::ResponseAction AgentTasksGetTaskPermissionsFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent_tasks::GetTaskPermissions::Params> params =
      api::agent_tasks::GetTaskPermissions::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  ASSIGN_OR_RETURN(
      TaskCallContext context,
      ResolveTaskCallContext(browser_context(), extension_id(),
                             params->task_id),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  std::optional<agents::TaskPermissionsSnapshot> snapshot =
      context.service->GetTaskPermissionsSnapshot(extension_id(),
                                                  context.task_id);
  if (!snapshot) {
    return RespondNow(Error(kNoActiveTaskError, context.task_id));
  }
  return RespondNow(
      ArgumentList(api::agent_tasks::GetTaskPermissions::Results::Create(
          ToApiGrantedTaskPermissions(*snapshot))));
}

AgentTasksGetTasksFunction::AgentTasksGetTasksFunction() = default;
AgentTasksGetTasksFunction::~AgentTasksGetTasksFunction() = default;

ExtensionFunction::ResponseAction AgentTasksGetTasksFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  ASSIGN_OR_RETURN(
      agents::AgentService * service,
      agent_api_utils::ResolveAgentService(browser_context(), extension_id()),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  std::vector<agents::ActiveTaskInfo> active_tasks =
      service->GetActiveTasks(extension_id());
  std::vector<api::agent_tasks::TaskInfo> result;
  result.reserve(active_tasks.size());
  for (const agents::ActiveTaskInfo& task : active_tasks) {
    api::agent_tasks::TaskInfo api_task;
    api_task.task_id = task.task_id;
    api_task.title = base::UTF16ToUTF8(task.title);
    if (!task.description.empty()) {
      api_task.description = base::UTF16ToUTF8(task.description);
    }
    api_task.permissions = ToApiGrantedTaskPermissions(task.permissions);
    result.push_back(std::move(api_task));
  }
  return RespondNow(
      ArgumentList(api::agent_tasks::GetTasks::Results::Create(result)));
}

AgentTasksStopTaskFunction::AgentTasksStopTaskFunction() = default;
AgentTasksStopTaskFunction::~AgentTasksStopTaskFunction() = default;

ExtensionFunction::ResponseAction AgentTasksStopTaskFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent_tasks::StopTask::Params> params =
      api::agent_tasks::StopTask::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  ASSIGN_OR_RETURN(
      TaskCallContext context,
      ResolveTaskCallContext(browser_context(), extension_id(),
                             params->task_id),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  if (!context.service->StopTask(extension_id(), context.task_id)) {
    return RespondNow(Error(kNoActiveTaskError, context.task_id));
  }
  return RespondNow(NoArguments());
}

AgentTasksAttachSessionFunction::AgentTasksAttachSessionFunction() = default;
AgentTasksAttachSessionFunction::~AgentTasksAttachSessionFunction() = default;

ExtensionFunction::ResponseAction AgentTasksAttachSessionFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent_tasks::AttachSession::Params> params =
      api::agent_tasks::AttachSession::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  ASSIGN_OR_RETURN(
      TaskCallContext context,
      ResolveTaskCallContext(browser_context(), extension_id(),
                             params->task_id),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  ASSIGN_OR_RETURN(
      std::string session_id, agent_api_utils::ParseId(params->session_id),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  const agents::Agent::Conversation* conversation =
      agent_api_utils::FindConversation(*context.agent, context.task_id);
  if (!conversation || !conversation->active_task.has_value()) {
    return RespondNow(Error(kNoActiveTaskError, context.task_id));
  }

  agents::AgentPermissionsManager* permissions_manager =
      context.service->GetPermissionsManager(extension_id());
  if (!permissions_manager) {
    return RespondNow(Error(kAgentsNotAvailableError));
  }
  if (!permissions_manager->AttachSession(session_id, context.task_id)) {
    return RespondNow(Error(kSessionAttachFailedError, session_id));
  }
  return RespondNow(NoArguments());
}

AgentTasksSetTabStatesFunction::AgentTasksSetTabStatesFunction() = default;
AgentTasksSetTabStatesFunction::~AgentTasksSetTabStatesFunction() = default;

ExtensionFunction::ResponseAction AgentTasksSetTabStatesFunction::Run() {
  std::optional<api::agent_tasks::SetTabStates::Params> params =
      api::agent_tasks::SetTabStates::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
  return RespondNow(Error(kNotImplementedError));
}

AgentTasksSetTabInputLockedFunction::AgentTasksSetTabInputLockedFunction() =
    default;
AgentTasksSetTabInputLockedFunction::~AgentTasksSetTabInputLockedFunction() =
    default;

ExtensionFunction::ResponseAction AgentTasksSetTabInputLockedFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent_tasks::SetTabInputLocked::Params> params =
      api::agent_tasks::SetTabInputLocked::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  ASSIGN_OR_RETURN(
      TaskCallContext context,
      ResolveTaskCallContext(browser_context(), extension_id(),
                             params->task_id),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  ASSIGN_OR_RETURN(
      tabs::TabHandle handle,
      agent_api_utils::ResolveTabHandle(params->tab_id, browser_context(),
                                        extension()),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });
  if (!context.service->SetTabInputLocked(extension_id(), context.task_id,
                                          handle, params->locked)) {
    return RespondNow(Error(kSetTabInputLockedFailedError,
                            base::NumberToString(params->tab_id)));
  }
  return RespondNow(NoArguments());
}

AgentTasksRespondToNavigationReviewFunction::
    AgentTasksRespondToNavigationReviewFunction() = default;
AgentTasksRespondToNavigationReviewFunction::
    ~AgentTasksRespondToNavigationReviewFunction() = default;

ExtensionFunction::ResponseAction
AgentTasksRespondToNavigationReviewFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent_tasks::RespondToNavigationReview::Params> params =
      api::agent_tasks::RespondToNavigationReview::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  ASSIGN_OR_RETURN(
      agents::AgentService * service,
      agent_api_utils::ResolveAgentService(browser_context(), extension_id()),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  ASSIGN_OR_RETURN(
      std::string request_id, agent_api_utils::ParseId(params->request_id),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  if (!service->RespondToNavigationReview(
          extension_id(), request_id,
          FromApiNavigationReviewDecision(params->decision))) {
    return RespondNow(Error(kNavigationReviewNotFoundError, request_id));
  }
  return RespondNow(NoArguments());
}

}  // namespace extensions
