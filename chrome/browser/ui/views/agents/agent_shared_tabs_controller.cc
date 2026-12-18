// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_shared_tabs_controller.h"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/strings/string_util.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/ui/tab_ui_helper.h"
#include "chrome/browser/ui/views/agents/agent_shared_tabs_chip.h"
#include "components/strings/grit/components_strings.h"
#include "components/url_formatter/elide_url.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/origin.h"

namespace agents {

namespace {

AgentSharedTabEntry BuildTabEntry(tabs::TabHandle handle,
                                  tabs::TabInterface& tab,
                                  std::vector<std::string> conversation_ids,
                                  bool can_write) {
  AgentSharedTabEntry entry;
  entry.tab = handle;
  entry.conversation_ids = std::move(conversation_ids);
  entry.can_write = can_write;

  TabUIHelper* helper = TabUIHelper::From(&tab);
  if (helper) {
    entry.favicon = helper->GetFavicon();
  }
  if (content::WebContents* contents = tab.GetContents()) {
    entry.title = base::CollapseWhitespace(
        contents->GetTitle(), /*trim_sequences_with_line_breaks=*/false);
    if (!helper || helper->ShouldDisplayURL()) {
      if (content::RenderFrameHost* main_frame =
              contents->GetPrimaryMainFrame()) {
        const url::Origin& origin = main_frame->GetLastCommittedOrigin();
        if (!origin.opaque()) {
          entry.origin = url_formatter::FormatOriginForSecurityDisplay(
              origin, url_formatter::SchemeDisplay::OMIT_CRYPTOGRAPHIC);
        }
      }
    }
  }
  if (entry.title.empty()) {
    entry.title = entry.origin.empty()
                      ? l10n_util::GetStringUTF16(IDS_DEFAULT_TAB_TITLE)
                      : entry.origin;
  }
  return entry;
}

bool CollectFromConversation(
    const Agent::Conversation& conversation,
    const base::flat_set<tabs::TabHandle>& excluded_tabs,
    base::flat_map<tabs::TabHandle, std::pair<std::vector<std::string>, bool>>&
        merged) {
  if (!conversation.active_task) {
    return false;
  }
  const Agent::Conversation::Permissions& permissions =
      conversation.active_task->permissions;
  bool contributed = false;
  auto record = [&](tabs::TabHandle handle, bool is_write) {
    if (excluded_tabs.contains(handle) || !handle.Get()) {
      return;
    }
    contributed = true;
    auto& [conv_ids, can_write] = merged[handle];
    if (!std::ranges::contains(conv_ids, conversation.id)) {
      conv_ids.push_back(conversation.id);
    }
    can_write |= is_write;
  };
  for (tabs::TabHandle handle : permissions.allowed_write_tabs) {
    record(handle, /*is_write=*/true);
  }
  for (tabs::TabHandle handle : permissions.allowed_read_tabs) {
    record(handle, /*is_write=*/false);
  }
  return contributed;
}

}  // namespace

AgentSharedTabEntry::AgentSharedTabEntry() = default;
AgentSharedTabEntry::AgentSharedTabEntry(const AgentSharedTabEntry&) = default;
AgentSharedTabEntry& AgentSharedTabEntry::operator=(
    const AgentSharedTabEntry&) = default;
AgentSharedTabEntry::AgentSharedTabEntry(AgentSharedTabEntry&&) = default;
AgentSharedTabEntry& AgentSharedTabEntry::operator=(AgentSharedTabEntry&&) =
    default;
AgentSharedTabEntry::~AgentSharedTabEntry() = default;

AgentSharedTabsSnapshot::AgentSharedTabsSnapshot() = default;
AgentSharedTabsSnapshot::AgentSharedTabsSnapshot(
    const AgentSharedTabsSnapshot&) = default;
AgentSharedTabsSnapshot& AgentSharedTabsSnapshot::operator=(
    const AgentSharedTabsSnapshot&) = default;
AgentSharedTabsSnapshot::AgentSharedTabsSnapshot(AgentSharedTabsSnapshot&&) =
    default;
AgentSharedTabsSnapshot& AgentSharedTabsSnapshot::operator=(
    AgentSharedTabsSnapshot&&) = default;
AgentSharedTabsSnapshot::~AgentSharedTabsSnapshot() = default;

AgentSharedTabsSnapshot CollectSharedTabs(
    const Agent& agent,
    std::optional<std::string_view> active_conversation_id,
    const base::flat_set<tabs::TabHandle>& excluded_tabs) {
  AgentSharedTabsSnapshot snapshot;
  snapshot.agent_title = base::CollapseWhitespace(
      agent.title, /*trim_sequences_with_line_breaks=*/false);

  base::flat_map<tabs::TabHandle, std::pair<std::vector<std::string>, bool>>
      merged;

  if (active_conversation_id) {
    auto it = std::ranges::find(agent.conversations, *active_conversation_id,
                                &Agent::Conversation::id);
    if (it != agent.conversations.end()) {
      snapshot.conversation_title = base::CollapseWhitespace(
          it->title, /*trim_sequences_with_line_breaks=*/false);
      CollectFromConversation(*it, excluded_tabs, merged);
    }
  } else {
    // Fallback to the union across all conversations with an active task.
    const Agent::Conversation* sole_contributing = nullptr;
    size_t contributing_count = 0;
    for (const Agent::Conversation& conversation : agent.conversations) {
      if (CollectFromConversation(conversation, excluded_tabs, merged)) {
        sole_contributing = &conversation;
        ++contributing_count;
      }
    }
    if (contributing_count == 1 && sole_contributing) {
      snapshot.conversation_title = base::CollapseWhitespace(
          sole_contributing->title, /*trim_sequences_with_line_breaks=*/false);
    }
  }

  snapshot.tabs.reserve(merged.size());
  for (auto& [handle, info] : merged) {
    tabs::TabInterface* tab = handle.Get();
    if (!tab) {
      continue;
    }
    snapshot.tabs.push_back(BuildTabEntry(handle, *tab, std::move(info.first),
                                          /*can_write=*/info.second));
  }
  return snapshot;
}

AgentSharedTabsController::AgentSharedTabsController(
    AgentService& agent_service,
    AgentSharedTabsChip& chip,
    extensions::ExtensionId extension_id,
    std::optional<std::string> active_conversation_id)
    : agent_service_(agent_service),
      chip_(&chip),
      extension_id_(std::move(extension_id)),
      active_conversation_id_(std::move(active_conversation_id)) {
  chip_observation_.Observe(chip_);
  agent_service_observation_.Observe(&agent_service_.get());
  Refresh();
}

AgentSharedTabsController::~AgentSharedTabsController() = default;

void AgentSharedTabsController::SetPane(
    extensions::ExtensionId extension_id,
    std::optional<std::string> active_conversation_id) {
  if (extension_id_ == extension_id &&
      active_conversation_id_ == active_conversation_id) {
    return;
  }
  extension_id_ = std::move(extension_id);
  active_conversation_id_ = std::move(active_conversation_id);
  Refresh();
}

void AgentSharedTabsController::OnAgentsChanged() {
  Refresh();
}

void AgentSharedTabsController::OnViewIsDeleting(views::View* observed_view) {
  if (observed_view == chip_) {
    chip_observation_.Reset();
    agent_service_observation_.Reset();
    tab_detach_subscriptions_.clear();
    closing_tabs_.clear();
    chip_ = nullptr;
  }
}

void AgentSharedTabsController::Refresh() {
  base::EraseIf(closing_tabs_,
                [](tabs::TabHandle handle) { return handle.Get() == nullptr; });

  const Agent* agent =
      extension_id_.empty() ? nullptr : agent_service_->GetAgent(extension_id_);
  AgentSharedTabsSnapshot next_snapshot;
  if (agent) {
    next_snapshot =
        CollectSharedTabs(*agent, active_conversation_id_, closing_tabs_);
  }

  if (has_refreshed_ && next_snapshot == latest_snapshot_) {
    return;
  }

  has_refreshed_ = true;
  latest_snapshot_ = std::move(next_snapshot);
  SyncTabSubscriptions(latest_snapshot_.tabs);
  if (chip_) {
    chip_->Update(latest_snapshot_.tabs.size(), latest_snapshot_.agent_title);
  }
}

void AgentSharedTabsController::SyncTabSubscriptions(
    const std::vector<AgentSharedTabEntry>& tabs) {
  base::flat_set<tabs::TabHandle> current_handles;
  current_handles.reserve(tabs.size());
  for (const AgentSharedTabEntry& entry : tabs) {
    current_handles.insert(entry.tab);
  }

  base::EraseIf(tab_detach_subscriptions_, [&](const auto& pair) {
    return !current_handles.contains(pair.first);
  });

  for (tabs::TabHandle handle : current_handles) {
    if (tab_detach_subscriptions_.contains(handle)) {
      continue;
    }
    if (tabs::TabInterface* tab = handle.Get()) {
      tab_detach_subscriptions_.emplace(
          handle, tab->RegisterWillDetach(base::BindRepeating(
                      &AgentSharedTabsController::OnSharedTabWillDetach,
                      base::Unretained(this))));
    }
  }
}

void AgentSharedTabsController::OnSharedTabWillDetach(
    tabs::TabInterface* tab,
    tabs::TabInterface::DetachReason reason) {
  if (reason != tabs::TabInterface::DetachReason::kDelete) {
    return;
  }
  closing_tabs_.insert(tab->GetHandle());
  Refresh();
}

}  // namespace agents
