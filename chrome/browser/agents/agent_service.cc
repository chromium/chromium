// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_service.h"

#include <algorithm>
#include <utility>
#include <vector>

#include "base/memory/scoped_refptr.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/common/extensions/api/agent/agent_info.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_set.h"
#include "extensions/common/manifest_handlers/manifest_url_handlers.h"

namespace agents {

namespace {

Agent CreateAgent(const extensions::Extension& extension) {
  Agent agent(extension.id());
  agent.title = base::UTF8ToUTF16(extension.short_name());
  agent.website_url =
      extensions::ManifestURL::GetManifestHomePageURL(&extension);
  return agent;
}

}  // namespace

AgentService::AgentService(content::BrowserContext* context) {
  extensions::ExtensionRegistry* registry =
      extensions::ExtensionRegistry::Get(context);
  registry_observation_.Observe(registry);
  for (const scoped_refptr<const extensions::Extension>& extension :
       registry->enabled_extensions()) {
    if (extensions::AgentInfo::IsAgent(*extension)) {
      AddAgent(*extension);
    }
  }
}

AgentService::~AgentService() = default;

const Agent* AgentService::GetAgent(
    const extensions::ExtensionId& extension_id) const {
  auto it = std::ranges::find(agents_, extension_id, &Agent::extension_id);
  return it == agents_.end() ? nullptr : &*it;
}

bool AgentService::SetConversations(
    const extensions::ExtensionId& extension_id,
    std::vector<Agent::Conversation> conversations) {
  Agent* agent = GetMutableAgent(extension_id);
  if (!agent) {
    return false;
  }
  if (agent->conversations != conversations) {
    agent->conversations = std::move(conversations);
    observers_.Notify(&Observer::OnAgentsChanged);
  }
  return true;
}

bool AgentService::SetShortcuts(const extensions::ExtensionId& extension_id,
                                std::vector<Agent::Shortcut> shortcuts) {
  Agent* agent = GetMutableAgent(extension_id);
  if (!agent) {
    return false;
  }
  if (agent->shortcuts != shortcuts) {
    agent->shortcuts = std::move(shortcuts);
    observers_.Notify(&Observer::OnAgentsChanged);
  }
  return true;
}

void AgentService::SetAgentsForTesting(std::vector<Agent> agents) {
  std::ranges::sort(agents, {}, &Agent::extension_id);
  agents_ = std::move(agents);
  observers_.Notify(&Observer::OnAgentsChanged);
}

void AgentService::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void AgentService::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

void AgentService::AddAgent(const extensions::Extension& extension) {
  agents_.insert(std::ranges::lower_bound(agents_, extension.id(), {},
                                          &Agent::extension_id),
                 CreateAgent(extension));
}

Agent* AgentService::GetMutableAgent(
    const extensions::ExtensionId& extension_id) {
  return const_cast<Agent*>(GetAgent(extension_id));
}

void AgentService::Shutdown() {
  registry_observation_.Reset();
}

void AgentService::OnExtensionLoaded(content::BrowserContext* browser_context,
                                     const extensions::Extension* extension) {
  if (!extensions::AgentInfo::IsAgent(*extension)) {
    return;
  }
  // If the service is created lazily while ExtensionRegistry is notifying
  // observers of this load, the constructor already added `extension` from
  // `enabled_extensions()`.
  if (GetAgent(extension->id())) {
    return;
  }
  AddAgent(*extension);
  observers_.Notify(&Observer::OnAgentsChanged);
}

void AgentService::OnExtensionUnloaded(
    content::BrowserContext* browser_context,
    const extensions::Extension* extension,
    extensions::UnloadedExtensionReason reason) {
  if (std::erase_if(agents_, [extension](const Agent& agent) {
        return agent.extension_id == extension->id();
      }) > 0) {
    observers_.Notify(&Observer::OnAgentsChanged);
  }
}

}  // namespace agents
