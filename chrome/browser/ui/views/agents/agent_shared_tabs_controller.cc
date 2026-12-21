// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_shared_tabs_controller.h"

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/strings/string_util.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tab_ui_helper.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_user_gesture_details.h"
#include "chrome/browser/ui/views/agents/agent_shared_tabs_bubble_view.h"
#include "chrome/browser/ui/views/agents/agent_shared_tabs_chip.h"
#include "components/strings/grit/components_strings.h"
#include "components/url_formatter/elide_url.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/base_window.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/widget/widget.h"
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

void RevokeSharedTab(AgentService& agent_service,
                     extensions::ExtensionId extension_id,
                     const AgentSharedTabEntry& entry) {
  agent_service.ClearAgentCreatedTabForAgent(extension_id, entry.tab);
  agent_service.RevokePersistedTabPermission(extension_id, entry.tab);
  for (const std::string& conversation_id : entry.conversation_ids) {
    const Agent* agent = agent_service.GetAgent(extension_id);
    if (!agent) {
      return;
    }
    auto it = std::ranges::find(agent->conversations, conversation_id,
                                &Agent::Conversation::id);
    if (it == agent->conversations.end() || !it->active_task) {
      continue;
    }
    Agent::Conversation::Permissions updated = it->active_task->permissions;
    updated.allowed_read_tabs.erase(entry.tab);
    updated.allowed_write_tabs.erase(entry.tab);
    agent_service.UpdateTaskPermissions(extension_id, conversation_id,
                                        std::move(updated));
  }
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
  chip_->SetPressedCallback(base::BindRepeating(
      &AgentSharedTabsController::ToggleBubble, base::Unretained(this)));
  agent_service_observation_.Observe(&agent_service_.get());
  Refresh();
}

AgentSharedTabsController::~AgentSharedTabsController() {
  tab_subscriptions_.clear();
  ClearBubbleState();
  bubble_widget_ = views::ScopedWidget();
  if (chip_) {
    chip_->SetPressedCallback(base::RepeatingClosure());
  }
}

void AgentSharedTabsController::SetPane(
    extensions::ExtensionId extension_id,
    std::optional<std::string> active_conversation_id) {
  if (extension_id_ == extension_id &&
      active_conversation_id_ == active_conversation_id) {
    return;
  }
  const bool agent_changed = extension_id_ != extension_id;
  extension_id_ = std::move(extension_id);
  active_conversation_id_ = std::move(active_conversation_id);
  if (agent_changed) {
    CloseBubble();
  }
  Refresh();
}

void AgentSharedTabsController::ToggleBubble() {
  if (bubble_widget_) {
    const bool was_open = !bubble_widget_->IsClosed();
    CloseBubble();
    if (was_open) {
      return;
    }
  }
  if (!chip_ || !chip_->GetWidget() || chip_->GetWidget()->IsClosed() ||
      extension_id_.empty() || !agent_service_->GetAgent(extension_id_)) {
    return;
  }
  // Refresh before building the bubble so any title, origin, or favicon
  // changes that occurred while `ui_changed` subscriptions were dropped are
  // reflected immediately.
  Refresh();
  if (!chip_ || extension_id_.empty() ||
      !agent_service_->GetAgent(extension_id_)) {
    return;
  }
  auto bubble = std::make_unique<AgentSharedTabsBubbleView>(
      chip_, latest_snapshot_,
      base::BindRepeating(&AgentSharedTabsController::ActivateTab,
                          weak_ptr_factory_.GetWeakPtr()),
      base::BindRepeating(&AgentSharedTabsController::StopSharingTab,
                          weak_ptr_factory_.GetWeakPtr()));
  bubble_ = bubble.get();
  bubble_widget_ = views::BubbleDialogDelegate::CreateScopedBubble(
      std::move(bubble),
      base::BindOnce(&AgentSharedTabsController::OnBubbleClosed,
                     base::Unretained(this)));
  pressed_lock_ = chip_->TakePressedLock();
  chip_->SetBubbleOpen(true);
  SyncTabSubscriptions(latest_snapshot_.tabs);
  bubble_widget_->Show();
}

void AgentSharedTabsController::CloseBubble(
    views::Widget::ClosedReason reason) {
  ClearBubbleState();
  if (bubble_widget_) {
    bubble_widget_.Close(reason, /*call_callback=*/false);
  }
}

void AgentSharedTabsController::OnAgentsChanged() {
  Refresh();
}

void AgentSharedTabsController::OnViewIsDeleting(views::View* observed_view) {
  if (observed_view == chip_) {
    chip_observation_.Reset();
    agent_service_observation_.Reset();
    tab_subscriptions_.clear();
    closing_tabs_.clear();
    ClearBubbleState();
    // Destroy synchronously before the anchor widget finishes tearing down.
    bubble_widget_ = views::ScopedWidget();
    chip_ = nullptr;
  }
}

void AgentSharedTabsController::ClearBubbleState() {
  bubble_ = nullptr;
  pressed_lock_.reset();
  if (chip_) {
    chip_->SetBubbleOpen(false);
  }
  // Drop live UI-change subscriptions while no bubble is showing.
  for (auto& [handle, subs] : tab_subscriptions_) {
    subs.ui_changed = {};
  }
}

void AgentSharedTabsController::OnBubbleClosed(
    views::Widget::ClosedReason reason) {
  // Release `pressed_lock_` immediately so `MenuButtonController` records
  // `menu_closed_time_` before any matching mouse press arrives on the chip,
  // and defer widget destruction so `Widget::OnNativeWidgetActivationChanged()`
  // can unwind safely on all platforms.
  CloseBubble(reason);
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
  } else if (bubble_widget_) {
    CloseBubble();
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
  if (bubble_ && bubble_widget_ && !bubble_widget_->IsClosed()) {
    bubble_->Update(latest_snapshot_);
  }
}

void AgentSharedTabsController::SyncTabSubscriptions(
    const std::vector<AgentSharedTabEntry>& tabs) {
  base::flat_set<tabs::TabHandle> current_handles;
  current_handles.reserve(tabs.size());
  for (const AgentSharedTabEntry& entry : tabs) {
    current_handles.insert(entry.tab);
  }

  base::EraseIf(tab_subscriptions_, [&](const auto& pair) {
    return !current_handles.contains(pair.first);
  });

  const bool observe_ui =
      bubble_ && bubble_widget_ && !bubble_widget_->IsClosed();
  for (tabs::TabHandle handle : current_handles) {
    tabs::TabInterface* tab = handle.Get();
    if (!tab) {
      continue;
    }
    auto [it, inserted] = tab_subscriptions_.try_emplace(handle);
    if (inserted) {
      it->second.will_detach = tab->RegisterWillDetach(
          base::BindRepeating(&AgentSharedTabsController::OnSharedTabWillDetach,
                              base::Unretained(this)));
    }
    if (observe_ui && !it->second.ui_changed) {
      if (TabUIHelper* helper = TabUIHelper::From(tab)) {
        it->second.ui_changed =
            helper->AddTabUIChangeCallback(base::BindRepeating(
                &AgentSharedTabsController::OnSharedTabUIChanged,
                base::Unretained(this)));
      }
    } else if (!observe_ui) {
      it->second.ui_changed = {};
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

void AgentSharedTabsController::OnSharedTabUIChanged() {
  Refresh();
}

void AgentSharedTabsController::ActivateTab(tabs::TabHandle handle) {
  tabs::TabInterface* tab = handle.Get();
  if (!tab) {
    return;
  }
  BrowserWindowInterface* target_browser = tab->GetBrowserWindowInterface();
  if (!target_browser) {
    return;
  }
  TabStripModel* tab_strip = target_browser->GetTabStripModel();
  if (!tab_strip) {
    return;
  }
  const int index = tab_strip->GetIndexOfTab(tab);
  if (index != TabStripModel::kNoTab) {
    base::WeakPtr<AgentSharedTabsController> weak_this =
        weak_ptr_factory_.GetWeakPtr();
    // Note: `ActivateTabAt()` may synchronously hide the side panel and
    // destroy `this` if switching to an unbound tab in the same window.
    tab_strip->ActivateTabAt(
        index, TabStripUserGestureDetails(
                   TabStripUserGestureDetails::GestureType::kOther));
    if (ui::BaseWindow* window = target_browser->GetWindow()) {
      window->Activate();
    }
    // Explicitly close so clicking a tab in the same window dismisses the
    // bubble consistently even when `window->Activate()` does not synthesize a
    // focus-loss deactivation (e.g. on Wayland).
    if (weak_this && bubble_widget_) {
      CloseBubble();
    }
  }
}

void AgentSharedTabsController::StopSharingTab(AgentSharedTabEntry entry) {
  RevokeSharedTab(*agent_service_, extension_id_, entry);
}

}  // namespace agents
