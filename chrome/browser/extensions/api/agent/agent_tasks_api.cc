// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/agent/agent_tasks_api.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/containers/map_util.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/types/expected.h"
#include "base/types/expected_macros.h"
#include "build/build_config.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_navigation_review.h"
#include "chrome/browser/agents/agent_permissions_manager.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_task_permission_request.h"
#include "chrome/browser/extensions/api/agent/agent_api_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/extensions/api/agent_tasks.h"
#include "components/tabs/public/tab_interface.h"
#include "extensions/browser/event_router.h"
#include "extensions/browser/extension_event_histogram_value.h"
#include "extensions/common/error_utils.h"
#include "extensions/common/extension.h"
#include "url/origin.h"

namespace extensions {

namespace {

using agent_api_utils::kAgentsNotAvailableError;

constexpr size_t kMaxTabStates = 100;
constexpr size_t kMaxTaskOrigins = 100;
constexpr size_t kMaxTaskTabs = 100;

constexpr char kDuplicateTabIdError[] = "Duplicate tab ID: *.";
constexpr char kNavigationReviewNotFoundError[] =
    "No pending navigation review with id: *.";
constexpr char kNoActiveTaskError[] = "No active task for task: *.";
constexpr char kSessionAttachFailedError[] = "Failed to attach session: *.";
constexpr char kSetTabInputLockedFailedError[] =
    "Failed to update tab input lock for tab: *.";
constexpr char kTabStatePermissionDeniedError[] =
    "Tab does not have permission for the requested state.";
constexpr char kTooManyActiveTasksError[] = "Too many active tasks.";
constexpr char kTooManyOriginsError[] =
    "allowedOrigins is limited to * entries.";
constexpr char kTooManyReadTabsError[] =
    "allowedReadTabs is limited to * entries.";
constexpr char kTooManyTabStatesError[] = "tabStates is limited to * entries.";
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

agents::AgentTabStateRequest FromApiTabActivityState(
    api::agent_tasks::TabActivityState state) {
  switch (state) {
    case api::agent_tasks::TabActivityState::kIdle:
      return agents::AgentTabStateRequest::kIdle;
    case api::agent_tasks::TabActivityState::kReading:
      return agents::AgentTabStateRequest::kReading;
    case api::agent_tasks::TabActivityState::kWorking:
      return agents::AgentTabStateRequest::kWorking;
    case api::agent_tasks::TabActivityState::kPaused:
      return agents::AgentTabStateRequest::kPaused;
    case api::agent_tasks::TabActivityState::kNeedsAttention:
      return agents::AgentTabStateRequest::kNeedsAttention;
    case api::agent_tasks::TabActivityState::kDone:
      return agents::AgentTabStateRequest::kDone;
    case api::agent_tasks::TabActivityState::kNone:
      break;
  }
  NOTREACHED();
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

// Returns whether `tab` may be granted at `require_write` without prompting.
bool IsTabImplicitlyAllowed(
    const Profile* profile,
    agents::AgentService& service,
    const ExtensionId& extension_id,
    bool auto_approve,
    const agents::Agent::Conversation::Permissions& existing,
    tabs::TabHandle tab,
    bool require_write) {
  return auto_approve ||
         agent_api_utils::IsTabAuthorizedWithoutPrompt(
             profile, service, extension_id, existing, tab, require_write);
}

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
  for (tabs::TabHandle handle : requested.allowed_write_tabs) {
    auto& target = IsTabImplicitlyAllowed(profile, service, extension_id,
                                          auto_approve, existing, handle,
                                          /*require_write=*/true)
                       ? split.implicit.allowed_write_tabs
                       : split.prompted.allowed_write_tabs;
    target.insert(handle);
  }
  for (tabs::TabHandle handle : requested.allowed_read_tabs) {
    if (requested.allowed_write_tabs.contains(handle)) {
      continue;
    }
    auto& target = IsTabImplicitlyAllowed(profile, service, extension_id,
                                          auto_approve, existing, handle,
                                          /*require_write=*/false)
                       ? split.implicit.allowed_read_tabs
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

// Eliminates redundant same-level removals when an entry appears in both
// `remove_perms` and `add_perms` so already-held tabs are not unnecessarily
// re-prompted and `kUser` origins are not downgraded to `kAgent`.
// Cross-level write->read downgrades (`remove.write` + `add.read`) are
// preserved so `remove` drops write while `add` grants read without prompting.
void NormalizeDeltaOverlap(
    agents::Agent::Conversation::Permissions& remove_perms,
    const agents::Agent::Conversation::Permissions& add_perms) {
  for (tabs::TabHandle tab : add_perms.allowed_write_tabs) {
    remove_perms.allowed_write_tabs.erase(tab);
  }
  for (tabs::TabHandle tab : add_perms.allowed_read_tabs) {
    remove_perms.allowed_read_tabs.erase(tab);
  }
  for (const url::Origin& origin : add_perms.allowed_origins) {
    remove_perms.allowed_origins.erase(origin);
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

// Returns whether `origin` is already held on `existing` by a non-agent source
// (user, Chrome, or enterprise policy).
bool IsOriginTrustedInTask(
    const agents::Agent::Conversation::Permissions& existing,
    const url::Origin& origin) {
  if (!existing.allowed_origins.contains(origin)) {
    return false;
  }
  const agents::OriginPermissionSource* tracked =
      base::FindOrNull(existing.allowed_origin_sources, origin);
  return !tracked || *tracked != agents::OriginPermissionSource::kAgent;
}

// Applies removals, live-validated origins, live-validated implicit tabs, and
// optional user-approved tabs onto `live_permissions`, recording the
// actually-applied implicit tabs in `applied_implicit` for persisted-TTL
// refresh.
void ApplyPermissionsDelta(
    const Profile* profile,
    agents::AgentService& service,
    const ExtensionId& extension_id,
    const agents::Agent::Conversation::Permissions& remove_perms,
    const base::flat_set<url::Origin>& requested_origins,
    const agents::Agent::Conversation::Permissions& implicit_add,
    const agents::Agent::Conversation::Permissions* user_approved,
    agents::Agent::Conversation::Permissions& live_permissions,
    agents::Agent::Conversation::Permissions& applied_implicit) {
  const bool auto_approve = service.GetAutoApprovePermissions();
  // Re-validate implicit tabs against `live_permissions` BEFORE applying
  // `remove_perms` so a live write->read downgrade remains authorized without
  // re-prompting, while tabs revoked concurrently while a dialog was open are
  // not resurrected.
  for (tabs::TabHandle tab : implicit_add.allowed_write_tabs) {
    if (tab.Get() && IsTabImplicitlyAllowed(profile, service, extension_id,
                                            auto_approve, live_permissions, tab,
                                            /*require_write=*/true)) {
      applied_implicit.allowed_write_tabs.insert(tab);
    }
  }
  for (tabs::TabHandle tab : implicit_add.allowed_read_tabs) {
    if (tab.Get() && IsTabImplicitlyAllowed(profile, service, extension_id,
                                            auto_approve, live_permissions, tab,
                                            /*require_write=*/false)) {
      applied_implicit.allowed_read_tabs.insert(tab);
    }
  }

  for (tabs::TabHandle tab : remove_perms.allowed_read_tabs) {
    live_permissions.allowed_read_tabs.erase(tab);
  }
  // TODO(crbug.com/593046030): Removing a user-paused write tab drops the pause
  // in `AgentService::PrunePausedActuationTabs()`, while the persisted tab
  // grant still allows a subsequent `add` to re-add it without prompting. Keep
  // the pause or revoke the persisted grant so an agent cannot clear a pause.
  for (tabs::TabHandle tab : remove_perms.allowed_write_tabs) {
    live_permissions.allowed_write_tabs.erase(tab);
  }
  for (const url::Origin& origin : remove_perms.allowed_origins) {
    live_permissions.allowed_origins.erase(origin);
    live_permissions.allowed_origin_sources.erase(origin);
  }

  AddRequestedOrigins(service, extension_id, requested_origins,
                      live_permissions);

  for (tabs::TabHandle tab : applied_implicit.allowed_write_tabs) {
    live_permissions.allowed_write_tabs.insert(tab);
    live_permissions.allowed_read_tabs.erase(tab);
  }
  for (tabs::TabHandle tab : applied_implicit.allowed_read_tabs) {
    if (!live_permissions.allowed_write_tabs.contains(tab)) {
      live_permissions.allowed_read_tabs.insert(tab);
    }
  }

  if (user_approved) {
    for (tabs::TabHandle tab : user_approved->allowed_write_tabs) {
      if (tab.Get()) {
        live_permissions.allowed_write_tabs.insert(tab);
        live_permissions.allowed_read_tabs.erase(tab);
      }
    }
    for (tabs::TabHandle tab : user_approved->allowed_read_tabs) {
      if (tab.Get() && !live_permissions.allowed_write_tabs.contains(tab)) {
        live_permissions.allowed_read_tabs.insert(tab);
      }
    }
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

base::expected<api::agent_tasks::TaskPermissionsResult, std::string>
CommitPermissionsDelta(
    const Profile* profile,
    agents::AgentService& service,
    const ExtensionId& extension_id,
    const std::string& task_id,
    const agents::Agent::Conversation::Permissions& remove_perms,
    const agents::Agent::Conversation::Permissions& requested_add,
    const agents::Agent::Conversation::Permissions& implicit_add,
    const agents::Agent::Conversation::Permissions* user_approved,
    agents::Agent::Conversation::Permissions live_permissions) {
  agents::Agent::Conversation::Permissions applied_implicit;
  ApplyPermissionsDelta(profile, service, extension_id, remove_perms,
                        requested_add.allowed_origins, implicit_add,
                        user_approved, live_permissions, applied_implicit);
  if (!service.UpdateTaskPermissions(extension_id, task_id,
                                     std::move(live_permissions))) {
    return base::unexpected(
        ErrorUtils::FormatErrorMessage(kNoActiveTaskError, task_id));
  }
  if (user_approved) {
    service.RecordGrantedPermissions(extension_id, *user_approved);
  }
  RefreshCommittedPersistedTabPermissions(service, extension_id,
                                          applied_implicit);
  std::optional<agents::TaskPermissionsSnapshot> snapshot =
      service.GetTaskPermissionsSnapshot(extension_id, task_id);
  return BuildPermissionsResult(
      snapshot.value_or(agents::TaskPermissionsSnapshot()), requested_add);
}

api::agent_tasks::TaskStopReason ToApiTaskStopReason(
    agents::TaskStopReason reason) {
  switch (reason) {
    case agents::TaskStopReason::kUserStopped:
      return api::agent_tasks::TaskStopReason::kUserStopped;
    case agents::TaskStopReason::kPolicyRevoked:
      return api::agent_tasks::TaskStopReason::kPolicyRevoked;
  }
  NOTREACHED();
}

api::agent_tasks::TaskPermissionsChangeReason ToApiTaskPermissionsChangeReason(
    agents::TaskPermissionsChangeReason reason) {
  switch (reason) {
    case agents::TaskPermissionsChangeReason::kUserPaused:
      return api::agent_tasks::TaskPermissionsChangeReason::kUserPaused;
    case agents::TaskPermissionsChangeReason::kUserResumed:
      return api::agent_tasks::TaskPermissionsChangeReason::kUserResumed;
    case agents::TaskPermissionsChangeReason::kUserRevoked:
      return api::agent_tasks::TaskPermissionsChangeReason::kUserRevoked;
    case agents::TaskPermissionsChangeReason::kPolicyChanged:
      return api::agent_tasks::TaskPermissionsChangeReason::kPolicyChanged;
    case agents::TaskPermissionsChangeReason::kTabClosed:
      return api::agent_tasks::TaskPermissionsChangeReason::kTabClosed;
  }
  NOTREACHED();
}

}  // namespace

bool HasAgentTasksNavigationReviewListener(
    content::BrowserContext* browser_context,
    const ExtensionId& extension_id) {
  EventRouter* event_router = EventRouter::Get(browser_context);
  CHECK(event_router);
  return event_router->ExtensionHasEventListener(
      extension_id, api::agent_tasks::OnNavigationReviewRequested::kEventName);
}

void DispatchAgentTasksNavigationReviewRequested(
    content::BrowserContext* browser_context,
    const agents::NavigationReviewRequest& request,
    int tab_id) {
  EventRouter* event_router = EventRouter::Get(browser_context);
  CHECK(event_router);
  api::agent_tasks::NavigationReviewRequest v4_request;
  v4_request.request_id = request.request_id;
  v4_request.task_id = request.conversation_id;
  v4_request.tab_id = tab_id;
  v4_request.url = request.destination_url.spec();
  if (!request.source_url.is_empty()) {
    v4_request.source_url = request.source_url.spec();
  }
  v4_request.is_redirect = request.is_redirect;
  // TODO(crbug.com/593046030): `NavigationInitiator::kUser` is not emitted yet;
  // unlocked user link clicks have `is_api_initiated == false` and are reported
  // as `kPage` until user-vs-page initiator tracking lands.
  v4_request.initiator = request.is_api_initiated
                             ? api::agent_tasks::NavigationInitiator::kAgent
                             : api::agent_tasks::NavigationInitiator::kPage;

  auto event = std::make_unique<Event>(
      events::AGENT_TASKS_ON_NAVIGATION_REVIEW_REQUESTED,
      api::agent_tasks::OnNavigationReviewRequested::kEventName,
      base::MakeRefCounted<EventArgs>(
          api::agent_tasks::OnNavigationReviewRequested::Create(v4_request)),
      browser_context);
  event_router->DispatchEventToExtension(request.extension_id,
                                         std::move(event));
}

void DispatchAgentTasksTaskStopped(content::BrowserContext* browser_context,
                                   const ExtensionId& extension_id,
                                   const std::string& task_id,
                                   agents::TaskStopReason reason) {
  EventRouter* event_router = EventRouter::Get(browser_context);
  CHECK(event_router);
  api::agent_tasks::TaskStoppedEvent api_event;
  api_event.task_id = task_id;
  api_event.reason = ToApiTaskStopReason(reason);
  auto event = std::make_unique<Event>(
      events::AGENT_TASKS_ON_TASK_STOPPED,
      api::agent_tasks::OnTaskStopped::kEventName,
      base::MakeRefCounted<EventArgs>(
          api::agent_tasks::OnTaskStopped::Create(api_event)),
      browser_context);
  event_router->DispatchEventToExtension(extension_id, std::move(event));
}

void DispatchAgentTasksTaskPermissionsChanged(
    content::BrowserContext* browser_context,
    const ExtensionId& extension_id,
    const agents::TaskPermissionsChangeEvent& change) {
  EventRouter* event_router = EventRouter::Get(browser_context);
  CHECK(event_router);
  api::agent_tasks::TaskPermissionsChange api_change;
  api_change.task_id = change.task_id;
  api_change.reason = ToApiTaskPermissionsChangeReason(change.reason);
  api_change.permissions = ToApiGrantedTaskPermissions(change.permissions);
  api_change.paused_write_tabs =
      agent_api_utils::ToExtensionTabIds(change.paused_write_tabs);
  auto event = std::make_unique<Event>(
      events::AGENT_TASKS_ON_TASK_PERMISSIONS_CHANGED,
      api::agent_tasks::OnTaskPermissionsChanged::kEventName,
      base::MakeRefCounted<EventArgs>(
          api::agent_tasks::OnTaskPermissionsChanged::Create(api_change)),
      browser_context);
  event_router->DispatchEventToExtension(extension_id, std::move(event));
}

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
  agents::Agent::Conversation::Permissions user_granted;
  user_granted.allowed_write_tabs = decision_result.allowed_write_tabs;
  user_granted.allowed_read_tabs = decision_result.allowed_read_tabs;
  agents::Agent::Conversation::Permissions applied_implicit;
  ApplyPermissionsDelta(profile, *context->service, extension_id(),
                        /*remove_perms=*/{}, requested.allowed_origins,
                        implicit_permissions, &user_granted, task.permissions,
                        applied_implicit);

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

bool AgentTasksSetTaskPermissionsFunction::ShouldKeepWorkerAliveIndefinitely() {
  return true;
}

ExtensionFunction::ResponseAction AgentTasksSetTaskPermissionsFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent_tasks::SetTaskPermissions::Params> params =
      api::agent_tasks::SetTaskPermissions::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  ASSIGN_OR_RETURN(
      TaskCallContext context,
      ResolveTaskCallContext(browser_context(), extension_id(),
                             params->task_id),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  const agents::Agent::Conversation* conversation =
      agent_api_utils::FindConversation(*context.agent, context.task_id);
  if (!conversation || !conversation->active_task.has_value()) {
    return RespondNow(Error(kNoActiveTaskError, context.task_id));
  }

  agents::Agent::Conversation::Permissions remove_perms;
  if (params->delta.remove) {
    ASSIGN_OR_RETURN(
        remove_perms,
        ParseTaskPermissions(*params->delta.remove, browser_context(),
                             extension(), /*ignore_missing_tabs=*/true),
        [&](std::string error) { return RespondNow(Error(std::move(error))); });
  }
  agents::Agent::Conversation::Permissions add_perms;
  if (params->delta.add) {
    ASSIGN_OR_RETURN(
        add_perms,
        ParseTaskPermissions(*params->delta.add, browser_context(), extension(),
                             /*ignore_missing_tabs=*/false),
        [&](std::string error) { return RespondNow(Error(std::move(error))); });
  }
  NormalizeDeltaOverlap(remove_perms, add_perms);

  Profile* profile = Profile::FromBrowserContext(browser_context());
  const agents::Agent::Conversation::Permissions& existing =
      conversation->active_task->permissions;
  SplitTabPermissions split = SplitRequestedTabs(
      profile, *context.service, extension_id(),
      context.service->GetAutoApprovePermissions(), existing, add_perms);

  if (split.prompted.allowed_read_tabs.empty() &&
      split.prompted.allowed_write_tabs.empty()) {
    ASSIGN_OR_RETURN(
        api::agent_tasks::TaskPermissionsResult result,
        CommitPermissionsDelta(profile, *context.service, extension_id(),
                               context.task_id, remove_perms, add_perms,
                               split.implicit, /*user_approved=*/nullptr,
                               existing),
        [&](std::string error) { return RespondNow(Error(std::move(error))); });
    return RespondNow(ArgumentList(
        api::agent_tasks::SetTaskPermissions::Results::Create(result)));
  }

  agents::AgentTaskPermissionRequest request =
      agent_api_utils::BuildPermissionRequest(
          *context.agent, conversation->active_task->title,
          conversation->active_task->description, split.prompted);
  if (!agent_api_utils::RequestTaskPermission(
          profile, std::move(request),
          base::BindOnce(
              &AgentTasksSetTaskPermissionsFunction::OnPermissionDecision, this,
              context.task_id, remove_perms, add_perms, split.implicit))) {
    // When the prompt cannot be shown, apply the rest of the delta (removals,
    // non-disallowed origins, and implicit tabs) and withhold the prompted
    // tabs in `notGranted`, matching `OnPermissionDecision()` on denial.
    ASSIGN_OR_RETURN(
        api::agent_tasks::TaskPermissionsResult result,
        CommitPermissionsDelta(profile, *context.service, extension_id(),
                               context.task_id, remove_perms, add_perms,
                               split.implicit, /*user_approved=*/nullptr,
                               existing),
        [&](std::string error) { return RespondNow(Error(std::move(error))); });
    return RespondNow(ArgumentList(
        api::agent_tasks::SetTaskPermissions::Results::Create(result)));
  }
  return RespondLater();
}

void AgentTasksSetTaskPermissionsFunction::OnPermissionDecision(
    std::string task_id,
    agents::Agent::Conversation::Permissions remove_perms,
    agents::Agent::Conversation::Permissions requested_add,
    agents::Agent::Conversation::Permissions implicit_add,
    agents::AgentTaskPermissionResult decision_result) {
  base::expected<TaskCallContext, std::string> context =
      ResolveTaskCallContext(browser_context(), extension_id(), task_id);
  if (!context.has_value()) {
    Respond(Error(std::move(context.error())));
    return;
  }
  const agents::Agent::Conversation* conversation =
      agent_api_utils::FindConversation(*context->agent, context->task_id);
  if (!conversation || !conversation->active_task.has_value()) {
    Respond(Error(kNoActiveTaskError, context->task_id));
    return;
  }

  Profile* profile = Profile::FromBrowserContext(browser_context());
  agents::Agent::Conversation::Permissions user_granted;
  const agents::Agent::Conversation::Permissions* user_approved = nullptr;
  // On user denial/cancel, withhold the prompted tabs while still applying
  // removals, non-disallowed origins, and live implicit tabs.
  if (decision_result.decision ==
      agents::AgentTaskPermissionDecision::kAllowed) {
    user_granted.allowed_write_tabs = decision_result.allowed_write_tabs;
    user_granted.allowed_read_tabs = decision_result.allowed_read_tabs;
    user_approved = &user_granted;
  }

  // Re-read live permissions so concurrent changes while the dialog was open
  // (e.g. user revocations, closed tabs, self-critic origin grants, or another
  // setTaskPermissions call) are never clobbered.
  base::expected<api::agent_tasks::TaskPermissionsResult, std::string> result =
      CommitPermissionsDelta(profile, *context->service, extension_id(),
                             context->task_id, remove_perms, requested_add,
                             implicit_add, user_approved,
                             conversation->active_task->permissions);
  if (!result.has_value()) {
    Respond(Error(std::move(result.error())));
    return;
  }
  Respond(ArgumentList(
      api::agent_tasks::SetTaskPermissions::Results::Create(*result)));
}

AgentTasksQueryTaskPermissionsFunction::
    AgentTasksQueryTaskPermissionsFunction() = default;
AgentTasksQueryTaskPermissionsFunction::
    ~AgentTasksQueryTaskPermissionsFunction() = default;

ExtensionFunction::ResponseAction
AgentTasksQueryTaskPermissionsFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent_tasks::QueryTaskPermissions::Params> params =
      api::agent_tasks::QueryTaskPermissions::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  ASSIGN_OR_RETURN(
      TaskCallContext context,
      ResolveTaskCallContext(browser_context(), extension_id(),
                             params->task_id),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  if (params->permissions.allowed_read_tabs &&
      params->permissions.allowed_read_tabs->size() > kMaxTaskTabs) {
    return RespondNow(
        Error(kTooManyReadTabsError, base::NumberToString(kMaxTaskTabs)));
  }
  if (params->permissions.allowed_write_tabs &&
      params->permissions.allowed_write_tabs->size() > kMaxTaskTabs) {
    return RespondNow(
        Error(kTooManyWriteTabsError, base::NumberToString(kMaxTaskTabs)));
  }
  if (params->permissions.allowed_origins &&
      params->permissions.allowed_origins->size() > kMaxTaskOrigins) {
    return RespondNow(
        Error(kTooManyOriginsError, base::NumberToString(kMaxTaskOrigins)));
  }

  // TODO(crbug.com/595634851): Revisit whether exposing auto-approve and
  // implicit tab authorization via silent probing should be restricted before
  // launching outside `features::kAgents` / `extensions_features::kApiAgent`.
  Profile* profile = Profile::FromBrowserContext(browser_context());
  const bool auto_approve = context.service->GetAutoApprovePermissions();
  const agents::Agent::Conversation::Permissions empty_existing;
  const agents::Agent::Conversation* conversation =
      agent_api_utils::FindConversation(*context.agent, context.task_id);
  const agents::Agent::Conversation::Permissions& existing =
      (conversation && conversation->active_task.has_value())
          ? conversation->active_task->permissions
          : empty_existing;

  api::agent_tasks::QueryTaskPermissionsResult result;
  auto query_tab = [&](int tab_id, bool require_write) {
    api::agent_tasks::TabPermissionStatus status;
    status.tab_id = tab_id;
    base::expected<tabs::TabHandle, std::string> handle =
        agent_api_utils::ResolveTabHandle(tab_id, browser_context(),
                                          extension());
    if (!handle.has_value()) {
      status.state = api::agent_tasks::PermissionQueryState::kBlocked;
      return status;
    }
    const bool granted =
        IsTabImplicitlyAllowed(profile, *context.service, extension_id(),
                               auto_approve, existing, *handle, require_write);
    status.state =
        granted ? api::agent_tasks::PermissionQueryState::kGranted
                : api::agent_tasks::PermissionQueryState::kNeedsChromeGrant;
    return status;
  };

  if (params->permissions.allowed_read_tabs) {
    result.read_tabs.reserve(params->permissions.allowed_read_tabs->size());
    for (int tab_id : *params->permissions.allowed_read_tabs) {
      result.read_tabs.push_back(query_tab(tab_id, /*require_write=*/false));
    }
  }
  if (params->permissions.allowed_write_tabs) {
    result.write_tabs.reserve(params->permissions.allowed_write_tabs->size());
    for (int tab_id : *params->permissions.allowed_write_tabs) {
      result.write_tabs.push_back(query_tab(tab_id, /*require_write=*/true));
    }
  }
  if (params->permissions.allowed_origins) {
    result.origins.reserve(params->permissions.allowed_origins->size());
    for (const std::string& raw_origin : *params->permissions.allowed_origins) {
      api::agent_tasks::OriginPermissionStatus status;
      status.origin = raw_origin;
      base::expected<url::Origin, std::string> origin =
          agent_api_utils::ParseOrigin(raw_origin);
      if (!origin.has_value()) {
        status.state = api::agent_tasks::PermissionQueryState::kBlocked;
      } else if (!auto_approve && context.service->IsOriginDisallowedForAgent(
                                      extension_id(), *origin)) {
        status.state = api::agent_tasks::PermissionQueryState::kBlocked;
      } else if (auto_approve ||
                 context.service->IsOriginAllowedByEnterprisePolicy(*origin) ||
                 (profile && profile->GetPrefs() &&
                  agents::prefs::IsOriginAlwaysAllowed(profile->GetPrefs(),
                                                       *origin)) ||
                 context.service->HasPersistedOriginPermission(extension_id(),
                                                               *origin) ||
                 IsOriginTrustedInTask(existing, *origin)) {
        status.state = api::agent_tasks::PermissionQueryState::kGranted;
      } else {
        // Valid, non-disallowed origin without user/enterprise approval yet;
        // requesting it records an agent fast-path entry while reporting it in
        // `notGranted.allowedOrigins` until trusted by user/enterprise policy.
        status.state =
            api::agent_tasks::PermissionQueryState::kNeedsChromeGrant;
      }
      result.origins.push_back(std::move(status));
    }
  }
  return RespondNow(ArgumentList(
      api::agent_tasks::QueryTaskPermissions::Results::Create(result)));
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
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent_tasks::SetTabStates::Params> params =
      api::agent_tasks::SetTabStates::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  ASSIGN_OR_RETURN(
      agents::AgentService * service,
      agent_api_utils::ResolveAgentService(browser_context(), extension_id()),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  if (params->tab_states.size() > kMaxTabStates) {
    return RespondNow(
        Error(kTooManyTabStatesError, base::NumberToString(kMaxTabStates)));
  }

  base::flat_map<tabs::TabHandle, agents::AgentTabStateRequest> states;
  states.reserve(params->tab_states.size());
  for (const api::agent_tasks::TabState& entry : params->tab_states) {
    ASSIGN_OR_RETURN(
        tabs::TabHandle handle,
        agent_api_utils::ResolveTabHandle(entry.tab_id, browser_context(),
                                          extension()),
        [&](std::string error) { return RespondNow(Error(std::move(error))); });
    if (!states.try_emplace(handle, FromApiTabActivityState(entry.state))
             .second) {
      return RespondNow(
          Error(kDuplicateTabIdError, base::NumberToString(entry.tab_id)));
    }
  }

  // TODO(crbug.com/595634851): Setting `paused`, `reading`, or
  // `needs_attention` on a write tab currently suppresses the actuation
  // overlay / Take-over button and makes `PauseTabActuation()` return false
  // while BiDi writes remain allowed. Drive the overlay and
  // `PauseTabActuation()` from write access and user pause instead (leaving
  // these states to the tab strip), and gate BiDi writes accordingly.
  if (!service->SetAgentTabStates(extension_id(), states)) {
    return RespondNow(Error(kTabStatePermissionDeniedError));
  }
  return RespondNow(NoArguments());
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
