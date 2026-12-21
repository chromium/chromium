// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/agent_permission_prompt/agent_permission_prompt_page_handler.h"

#include <stdint.h>

#include <algorithm>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/devtools/devtools_window.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/extensions/window_controller.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/agents/permissions/mojom/chrome_permission.mojom.h"
#include "chrome/grit/generated_resources.h"
#include "components/tabs/public/tab_interface.h"
#include "components/url_formatter/elide_url.h"
#include "content/public/browser/web_contents.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_id.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace {

constexpr int32_t kMaxOverlayDimension = 2000;

agent_permission_prompt::mojom::Decision ToMojomDecision(
    agents::ChromePermissionPromptState::Decision decision) {
  switch (decision) {
    case agents::ChromePermissionPromptState::Decision::kNone:
      return agent_permission_prompt::mojom::Decision::kNone;
    case agents::ChromePermissionPromptState::Decision::kAllowed:
      return agent_permission_prompt::mojom::Decision::kAllowed;
    case agents::ChromePermissionPromptState::Decision::kDenied:
      return agent_permission_prompt::mojom::Decision::kDenied;
  }
}

// TODO(crbug.com/595634851): Share tab-handle resolution with
// chrome/browser/extensions/api/agent/agent_api.cc.
std::optional<tabs::TabHandle> ResolveTabHandle(
    Profile* profile,
    const extensions::Extension& extension,
    int32_t tab_id) {
  extensions::WindowController* window = nullptr;
  content::WebContents* web_contents = nullptr;
  if (!extensions::ExtensionTabUtil::GetTabById(
          tab_id, profile, /*include_incognito=*/false, &window, &web_contents,
          /*tab_index=*/nullptr) ||
      !window || !web_contents || web_contents->IsPrivileged() ||
      DevToolsWindow::IsDevToolsWindow(web_contents) ||
      !window->IsVisibleToTabsAPIForExtension(
          &extension, /*include_dev_tools_windows=*/false)) {
    return std::nullopt;
  }
  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(web_contents);
  return tab ? std::optional<tabs::TabHandle>(tab->GetHandle()) : std::nullopt;
}

std::vector<agent_permission_prompt::mojom::TabEntryPtr> BuildTabEntries(
    Profile* profile,
    const std::vector<int32_t>& tab_ids) {
  std::vector<agent_permission_prompt::mojom::TabEntryPtr> entries;
  if (!profile) {
    return entries;
  }
  entries.reserve(tab_ids.size());
  for (int32_t tab_id : tab_ids) {
    extensions::WindowController* window = nullptr;
    content::WebContents* contents = nullptr;
    if (!extensions::ExtensionTabUtil::GetTabById(
            tab_id, profile, /*include_incognito=*/false, &window, &contents,
            nullptr) ||
        !window || !contents || contents->IsPrivileged() ||
        DevToolsWindow::IsDevToolsWindow(contents)) {
      continue;
    }
    auto entry = agent_permission_prompt::mojom::TabEntry::New();
    entry->tab_id = tab_id;
    std::string tab_title = base::UTF16ToUTF8(contents->GetTitle());
    const GURL& gurl = contents->GetLastCommittedURL();
    if (gurl.is_valid()) {
      entry->url = gurl.spec();
      std::string display_url =
          base::UTF16ToUTF8(url_formatter::FormatUrlForSecurityDisplay(
              gurl, url_formatter::SchemeDisplay::OMIT_CRYPTOGRAPHIC));
      if (!tab_title.empty()) {
        entry->title = std::move(tab_title);
        entry->subtitle = !display_url.empty() ? display_url : entry->url;
      } else if (!display_url.empty()) {
        entry->title = std::move(display_url);
      } else {
        entry->title = entry->url;
      }
    } else if (!tab_title.empty()) {
      entry->title = std::move(tab_title);
    } else {
      entry->title =
          l10n_util::GetStringUTF8(IDS_AGENT_PERMISSION_PROMPT_UNKNOWN_TAB);
    }
    entries.push_back(std::move(entry));
  }
  return entries;
}

// Applies the user-selected permissions to the target conversation's active
// task. Returns false if a non-empty conversation_id was specified but could
// not be updated. `extension_id` is taken by value so it remains valid even if
// observers re-entrantly mutate `ChromePermissionPromptState`.
bool ApplyApprovedPermissionsToAgentService(
    Profile* profile,
    extensions::ExtensionId extension_id,
    const agents::mojom::ChromePermissionRequest& request,
    const agent_permission_prompt::mojom::ApprovedPermissions& approved) {
  // TODO(crbug.com/593046030): Require a non-empty `conversation_id` and fail
  // closed / surface an error state when the target conversation or active task
  // is missing before enabling the feature by default.
  if (request.conversation_id.empty()) {
    return true;
  }
  if (!profile || extension_id.empty()) {
    return false;
  }

  auto* agent_service = agents::AgentServiceFactory::GetForProfile(profile);
  if (!agent_service) {
    return false;
  }
  const agents::Agent* agent = agent_service->GetAgent(extension_id);
  if (!agent) {
    return false;
  }
  auto conv_it =
      std::ranges::find(agent->conversations, request.conversation_id,
                        &agents::Agent::Conversation::id);
  if (conv_it == agent->conversations.end() || !conv_it->active_task) {
    return false;
  }

  auto* registry = extensions::ExtensionRegistry::Get(profile);
  const extensions::Extension* extension =
      registry ? registry->enabled_extensions().GetByID(extension_id) : nullptr;
  if (!extension) {
    return false;
  }

  // Only allow granting tabs and origins that were actually requested, and
  // never upgrade a tab requested only as read-only to actuate.
  base::flat_set<int32_t> approved_actuate_ids(approved.actuate_tab_ids.begin(),
                                               approved.actuate_tab_ids.end());
  base::flat_set<int32_t> approved_read_ids(approved.read_tab_ids.begin(),
                                            approved.read_tab_ids.end());

  agents::Agent::Conversation::Permissions merged =
      conv_it->active_task->permissions;
  agents::Agent::Conversation::Permissions newly_approved;

  for (int32_t tab_id : request.actuate_tab_ids) {
    if (approved_actuate_ids.contains(tab_id)) {
      if (std::optional<tabs::TabHandle> handle =
              ResolveTabHandle(profile, *extension, tab_id)) {
        merged.allowed_write_tabs.insert(*handle);
        merged.allowed_read_tabs.erase(*handle);
        newly_approved.allowed_write_tabs.insert(*handle);
      }
    } else if (approved_read_ids.contains(tab_id)) {
      if (std::optional<tabs::TabHandle> handle =
              ResolveTabHandle(profile, *extension, tab_id)) {
        if (!merged.allowed_write_tabs.contains(*handle)) {
          merged.allowed_read_tabs.insert(*handle);
        }
        newly_approved.allowed_read_tabs.insert(*handle);
      }
    }
  }

  for (int32_t tab_id : request.read_tab_ids) {
    if (!approved_read_ids.contains(tab_id)) {
      continue;
    }
    if (std::optional<tabs::TabHandle> handle =
            ResolveTabHandle(profile, *extension, tab_id)) {
      if (!merged.allowed_write_tabs.contains(*handle)) {
        merged.allowed_read_tabs.insert(*handle);
      }
      newly_approved.allowed_read_tabs.insert(*handle);
    }
  }

  base::flat_set<std::string_view> approved_origins(approved.origins.begin(),
                                                    approved.origins.end());
  for (const url::Origin& origin : request.origins) {
    if (approved_origins.contains(origin.Serialize())) {
      merged.allowed_origins.insert(origin);
      newly_approved.allowed_origins.insert(origin);
    }
  }

  // Copy `conversation_id` by value in case observers re-entrantly mutate
  // `ChromePermissionPromptState`.
  std::string conversation_id = request.conversation_id;
  if (!agent_service->UpdateTaskPermissions(extension_id, conversation_id,
                                            std::move(merged))) {
    return false;
  }
  agent_service->RecordGrantedPermissions(extension_id, newly_approved);
  return true;
}

}  // namespace

AgentPermissionPromptPageHandler::AgentPermissionPromptPageHandler(
    content::WebContents* web_contents,
    mojo::PendingRemote<agent_permission_prompt::mojom::Page> page,
    mojo::PendingReceiver<agent_permission_prompt::mojom::PageHandler> receiver)
    : web_contents_(web_contents),
      page_(std::move(page)),
      receiver_(this, std::move(receiver)) {
  if (auto* state = GetPromptState()) {
    observation_.Observe(state);
  }
}

AgentPermissionPromptPageHandler::~AgentPermissionPromptPageHandler() = default;

void AgentPermissionPromptPageHandler::GetState(GetStateCallback callback) {
  std::move(callback).Run(BuildPromptState());
}

// TODO(crbug.com/593046030): Enforce clickjacking/occlusion protection, an
// input-protection cooldown after UpdateRequest(), and tab-navigation TOCTOU
// validation before enabling kAgentsPermissionElement by default.
void AgentPermissionPromptPageHandler::Approve(
    uint64_t request_id,
    agent_permission_prompt::mojom::ApprovedPermissionsPtr approved) {
  auto* state = GetPromptState();
  if (!state || !state->current_request() || !web_contents_ ||
      state->request_id() != request_id ||
      state->last_decision() !=
          agents::ChromePermissionPromptState::Decision::kNone) {
    return;
  }
  base::WeakPtr<content::WebContents> weak_contents =
      web_contents_->GetWeakPtr();
  const bool applied = ApplyApprovedPermissionsToAgentService(
      Profile::FromBrowserContext(web_contents_->GetBrowserContext()),
      state->requester_extension_id(), *state->current_request(), *approved);
  if (!applied || !weak_contents) {
    return;
  }
  if (auto* live_state = agents::ChromePermissionPromptState::FromWebContents(
          weak_contents.get());
      live_state && live_state->request_id() == request_id) {
    live_state->RecordDecision(/*allowed=*/true);
  }
}

void AgentPermissionPromptPageHandler::Deny(uint64_t request_id) {
  auto* state = GetPromptState();
  if (!state || !state->current_request() ||
      state->request_id() != request_id ||
      state->last_decision() !=
          agents::ChromePermissionPromptState::Decision::kNone) {
    return;
  }
  state->RecordDecision(/*allowed=*/false);
}

void AgentPermissionPromptPageHandler::SetPreferredSize(const gfx::Size& size) {
  if (size.width() <= 0 || size.height() <= 0) {
    return;
  }
  if (auto* state = GetPromptState()) {
    state->SetPreferredOverlaySize(
        gfx::Size(std::min(size.width(), kMaxOverlayDimension),
                  std::min(size.height(), kMaxOverlayDimension)));
  }
}

void AgentPermissionPromptPageHandler::OnPromptStateChanged() {
  if (page_.is_bound() && page_.is_connected()) {
    page_->OnPromptStateChanged(BuildPromptState());
  }
}

agents::ChromePermissionPromptState*
AgentPermissionPromptPageHandler::GetPromptState() {
  if (!web_contents_) {
    return nullptr;
  }
  return agents::ChromePermissionPromptState::FromWebContents(web_contents_);
}

agent_permission_prompt::mojom::PromptStatePtr
AgentPermissionPromptPageHandler::BuildPromptState() {
  auto payload = agent_permission_prompt::mojom::PromptState::New();
  auto* state = GetPromptState();
  const auto* request = state ? state->current_request() : nullptr;
  Profile* profile =
      web_contents_
          ? Profile::FromBrowserContext(web_contents_->GetBrowserContext())
          : nullptr;

  payload->request_id = state ? state->request_id() : 0;
  payload->requester = state ? state->requester_label() : "";
  payload->last_decision =
      state ? ToMojomDecision(state->last_decision())
            : agent_permission_prompt::mojom::Decision::kNone;

  if (request) {
    payload->read_tabs = BuildTabEntries(profile, request->read_tab_ids);
    payload->actuate_tabs = BuildTabEntries(profile, request->actuate_tab_ids);
    for (const url::Origin& origin : request->origins) {
      auto origin_entry = agent_permission_prompt::mojom::OriginEntry::New();
      origin_entry->origin = origin.Serialize();
      std::string display_label =
          base::UTF16ToUTF8(url_formatter::FormatOriginForSecurityDisplay(
              origin, url_formatter::SchemeDisplay::OMIT_CRYPTOGRAPHIC));
      origin_entry->display_label = !display_label.empty()
                                        ? std::move(display_label)
                                        : origin_entry->origin;
      payload->origins.push_back(std::move(origin_entry));
    }
  }
  return payload;
}
