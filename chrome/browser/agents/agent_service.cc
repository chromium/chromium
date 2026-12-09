// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_service.h"

#include <algorithm>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/common/extensions/api/agent/agent_info.h"
#include "extensions/browser/image_loader.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_set.h"
#include "extensions/common/manifest_handlers/manifest_url_handlers.h"
#include "extensions/common/manifest_handlers/options_page_info.h"
#include "ui/base/models/image_model.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image.h"

namespace agents {

namespace {

// Matches the 16 dip size used by extension action icons in the toolbar.
constexpr int kAgentIconSizeDip = extension_misc::EXTENSION_ICON_BITTY;

Agent CreateAgent(const extensions::Extension& extension) {
  Agent agent(extension.id());
  agent.title = base::UTF8ToUTF16(extension.short_name());
  // Resolve the website URL in order: agent.homepage_url, then top-level
  // homepage_url, then options_page.
  agent.website_url = extensions::AgentInfo::GetHomepageURL(extension);
  if (!agent.website_url.is_valid()) {
    agent.website_url =
        extensions::ManifestURL::GetManifestHomePageURL(&extension);
  }
  if (!agent.website_url.is_valid()) {
    agent.website_url = extensions::OptionsPageInfo::GetOptionsPage(&extension);
  }
  return agent;
}

}  // namespace

AgentService::ConversationUpdate::ConversationUpdate() = default;
AgentService::ConversationUpdate::ConversationUpdate(
    const ConversationUpdate&) = default;
AgentService::ConversationUpdate& AgentService::ConversationUpdate::operator=(
    const ConversationUpdate&) = default;
AgentService::ConversationUpdate::ConversationUpdate(ConversationUpdate&&) =
    default;
AgentService::ConversationUpdate& AgentService::ConversationUpdate::operator=(
    ConversationUpdate&&) = default;
AgentService::ConversationUpdate::~ConversationUpdate() = default;

AgentService::AgentService(content::BrowserContext* context)
    : context_(context) {
  extensions::ExtensionRegistry* registry =
      extensions::ExtensionRegistry::Get(context_);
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
  for (Agent::Conversation& conversation : conversations) {
    if (conversation.active_task) {
      continue;
    }
    auto it = std::ranges::find(agent->conversations, conversation.id,
                                &Agent::Conversation::id);
    if (it != agent->conversations.end() && it->active_task) {
      conversation.active_task = it->active_task;
    }
  }
  if (agent->conversations != conversations) {
    agent->conversations = std::move(conversations);
    observers_.Notify(&Observer::OnAgentsChanged);
  }
  return true;
}

bool AgentService::UpdateConversation(
    const extensions::ExtensionId& extension_id,
    std::string_view conversation_id,
    ConversationUpdate update) {
  Agent::Conversation* conversation =
      GetMutableConversation(extension_id, conversation_id);
  if (!conversation) {
    return false;
  }
  bool changed = false;
  if (update.title && conversation->title != *update.title) {
    conversation->title = std::move(*update.title);
    changed = true;
  }
  if (update.subtitle && conversation->subtitle != *update.subtitle) {
    conversation->subtitle = std::move(*update.subtitle);
    changed = true;
  }
  if (update.status && conversation->status != *update.status) {
    conversation->status = *update.status;
    changed = true;
  }
  if (update.last_activity_time &&
      conversation->last_activity_time != *update.last_activity_time) {
    conversation->last_activity_time = *update.last_activity_time;
    changed = true;
  }
  if (changed) {
    observers_.Notify(&Observer::OnAgentsChanged);
  }
  return true;
}

bool AgentService::StartTask(const extensions::ExtensionId& extension_id,
                             std::string_view conversation_id,
                             Agent::Conversation::Task task) {
  Agent::Conversation* conversation =
      GetMutableConversation(extension_id, conversation_id);
  if (!conversation || conversation->active_task) {
    return false;
  }
  conversation->active_task = std::move(task);
  observers_.Notify(&Observer::OnAgentsChanged);
  return true;
}

bool AgentService::UpdateTaskPermissions(
    const extensions::ExtensionId& extension_id,
    std::string_view conversation_id,
    Agent::Conversation::Permissions permissions) {
  Agent::Conversation* conversation =
      GetMutableConversation(extension_id, conversation_id);
  if (!conversation || !conversation->active_task) {
    return false;
  }
  if (conversation->active_task->permissions != permissions) {
    conversation->active_task->permissions = std::move(permissions);
    observers_.Notify(&Observer::OnAgentsChanged);
  }
  return true;
}

bool AgentService::StopTask(const extensions::ExtensionId& extension_id,
                            std::string_view conversation_id) {
  Agent::Conversation* conversation =
      GetMutableConversation(extension_id, conversation_id);
  if (!conversation || !conversation->active_task) {
    return false;
  }
  conversation->active_task.reset();
  observers_.Notify(&Observer::OnAgentsChanged);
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

bool AgentService::NotifyFlyoutAction(
    const extensions::ExtensionId& extension_id,
    const FlyoutAction& action) {
  const Agent* agent = GetAgent(extension_id);
  if (!agent) {
    return false;
  }
  // Only kChatAboutTab carries a tab.
  if (action.tab_id && action.type != FlyoutAction::Type::kChatAboutTab) {
    return false;
  }
  switch (action.type) {
    case FlyoutAction::Type::kNewConversation:
    case FlyoutAction::Type::kChatAboutTab:
      // These don't name a conversation or shortcut. Observers forward a
      // non-empty `id` to the agent, so don't let one through unvalidated.
      if (!action.id.empty()) {
        return false;
      }
      break;
    case FlyoutAction::Type::kOpenConversation:
      if (!std::ranges::contains(agent->conversations, action.id,
                                 &Agent::Conversation::id)) {
        return false;
      }
      break;
    case FlyoutAction::Type::kOpenShortcut:
      if (!std::ranges::contains(agent->shortcuts, action.id,
                                 &Agent::Shortcut::id)) {
        return false;
      }
      break;
  }
  observers_.Notify(&Observer::OnFlyoutAction, extension_id, action);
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

  extensions::ImageLoader::Get(context_)->LoadImageAtEveryScaleFactorAsync(
      &extension, gfx::Size(kAgentIconSizeDip, kAgentIconSizeDip),
      base::BindOnce(&AgentService::OnIconLoaded,
                     weak_ptr_factory_.GetWeakPtr(),
                     base::WrapRefCounted(&extension)));
}

void AgentService::OnIconLoaded(
    scoped_refptr<const extensions::Extension> extension,
    const gfx::Image& image) {
  if (image.IsEmpty()) {
    return;
  }
  if (extensions::ExtensionRegistry::Get(context_)
          ->enabled_extensions()
          .GetByID(extension->id()) != extension.get()) {
    return;
  }
  Agent* agent = GetMutableAgent(extension->id());
  if (!agent) {
    return;
  }
  agent->icon = ui::ImageModel::FromImage(image);
  observers_.Notify(&Observer::OnAgentsChanged);
}

Agent* AgentService::GetMutableAgent(
    const extensions::ExtensionId& extension_id) {
  return const_cast<Agent*>(GetAgent(extension_id));
}

Agent::Conversation* AgentService::GetMutableConversation(
    const extensions::ExtensionId& extension_id,
    std::string_view conversation_id) {
  Agent* agent = GetMutableAgent(extension_id);
  if (!agent) {
    return nullptr;
  }
  auto it = std::ranges::find(agent->conversations, conversation_id,
                              &Agent::Conversation::id);
  return it == agent->conversations.end() ? nullptr : &*it;
}

void AgentService::Shutdown() {
  registry_observation_.Reset();
  weak_ptr_factory_.InvalidateWeakPtrs();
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
