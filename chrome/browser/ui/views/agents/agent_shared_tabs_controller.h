// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_SHARED_TABS_CONTROLLER_H_
#define CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_SHARED_TABS_CONTROLLER_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/agents/agent_service.h"
#include "components/tabs/public/tab_interface.h"
#include "extensions/common/extension_id.h"
#include "ui/base/models/image_model.h"
#include "ui/views/controls/button/menu_button_controller.h"
#include "ui/views/view_observer.h"
#include "ui/views/widget/scoped_widget.h"
#include "ui/views/widget/widget.h"

namespace agents {

struct Agent;
class AgentSharedTabsBubbleView;
class AgentSharedTabsChip;

// Represents a single live tab shared with an agent's active task(s).
struct AgentSharedTabEntry {
  AgentSharedTabEntry();
  AgentSharedTabEntry(const AgentSharedTabEntry&);
  AgentSharedTabEntry& operator=(const AgentSharedTabEntry&);
  AgentSharedTabEntry(AgentSharedTabEntry&&);
  AgentSharedTabEntry& operator=(AgentSharedTabEntry&&);
  ~AgentSharedTabEntry();

  tabs::TabHandle tab;
  // Conversations whose active task currently grants access to `tab`.
  std::vector<std::string> conversation_ids;
  std::u16string title;
  std::u16string origin;
  ui::ImageModel favicon;
  // True if any contributing conversation grants write/control permission
  // (including while actuation is temporarily paused).
  bool can_write = false;

  bool operator==(const AgentSharedTabEntry&) const = default;
};

// Snapshot of the tabs shared with an agent's active conversation (or the union
// across all conversations with active tasks when no conversation is set).
struct AgentSharedTabsSnapshot {
  AgentSharedTabsSnapshot();
  AgentSharedTabsSnapshot(const AgentSharedTabsSnapshot&);
  AgentSharedTabsSnapshot& operator=(const AgentSharedTabsSnapshot&);
  AgentSharedTabsSnapshot(AgentSharedTabsSnapshot&&);
  AgentSharedTabsSnapshot& operator=(AgentSharedTabsSnapshot&&);
  ~AgentSharedTabsSnapshot();

  std::u16string agent_title;
  // Non-empty when scoped to a single conversation (either via an explicit
  // active conversation or when only one conversation contributes in union
  // fallback mode).
  std::u16string conversation_title;
  std::vector<AgentSharedTabEntry> tabs;

  bool operator==(const AgentSharedTabsSnapshot&) const = default;
};

// Collects live shared tabs for `agent`. When `active_conversation_id` is set,
// returns only tabs for that conversation's active task. Otherwise falls back
// to the union across all conversations with an active task. Any tab handle in
// `excluded_tabs` (e.g. a tab mid-teardown during `WillDetach`) is omitted.
AgentSharedTabsSnapshot CollectSharedTabs(
    const Agent& agent,
    std::optional<std::string_view> active_conversation_id,
    const base::flat_set<tabs::TabHandle>& excluded_tabs = {});

// Revokes read and write access to `entry.tab` from every conversation listed
// in `entry.conversation_ids`, and clears any implicit agent-created tab
// authorization for `extension_id`.
void RevokeSharedTab(AgentService& agent_service,
                     extensions::ExtensionId extension_id,
                     const AgentSharedTabEntry& entry);

// Owns shared-tabs observation, snapshot computation, tab actions, and bubble
// widget lifecycle for an `AgentSharedTabsChip` and its
// `AgentSharedTabsBubbleView`.
class AgentSharedTabsController : public AgentService::Observer,
                                  public views::ViewObserver {
 public:
  AgentSharedTabsController(
      AgentService& agent_service,
      AgentSharedTabsChip& chip,
      extensions::ExtensionId extension_id = {},
      std::optional<std::string> active_conversation_id = std::nullopt);
  AgentSharedTabsController(const AgentSharedTabsController&) = delete;
  AgentSharedTabsController& operator=(const AgentSharedTabsController&) =
      delete;
  ~AgentSharedTabsController() override;

  // Updates the agent and active conversation scope tracked by this controller
  // (e.g. when the side panel switches panes or `AgentPaneManager` updates the
  // pane's conversation). Closes any open bubble if the agent changed, or
  // updates the bubble in place if only the conversation changed.
  void SetPane(extensions::ExtensionId extension_id,
               std::optional<std::string> active_conversation_id);

  // Toggles the shared tabs bubble anchored to the chip.
  void ToggleBubble();

  // Closes any open shared tabs bubble, deferring widget destruction so callers
  // running inside event dispatch or deactivation callbacks remain safe.
  void CloseBubble(views::Widget::ClosedReason reason =
                       views::Widget::ClosedReason::kUnspecified);

  // AgentService::Observer:
  void OnAgentsChanged() override;

  // views::ViewObserver:
  void OnViewIsDeleting(views::View* observed_view) override;

  AgentSharedTabsBubbleView* bubble_for_testing() { return bubble_.get(); }
  views::Widget* bubble_widget_for_testing() { return bubble_widget_.get(); }

 private:
  struct TabSubscriptions {
    base::CallbackListSubscription will_detach;
    base::CallbackListSubscription ui_changed;
  };

  void ClearBubbleState();
  void OnBubbleClosed(views::Widget::ClosedReason reason);
  void Refresh();
  void SyncTabSubscriptions(const std::vector<AgentSharedTabEntry>& tabs);
  void OnSharedTabWillDetach(tabs::TabInterface* tab,
                             tabs::TabInterface::DetachReason reason);
  void OnSharedTabUIChanged();
  void ActivateTab(tabs::TabHandle handle);
  void StopSharingTab(AgentSharedTabEntry entry);

  const raw_ref<AgentService> agent_service_;
  raw_ptr<AgentSharedTabsChip> chip_;
  extensions::ExtensionId extension_id_;
  std::optional<std::string> active_conversation_id_;
  AgentSharedTabsSnapshot latest_snapshot_;
  bool has_refreshed_ = false;

  // Tabs currently detaching with `DetachReason::kDelete` whose handles may
  // still resolve until teardown completes.
  base::flat_set<tabs::TabHandle> closing_tabs_;
  base::flat_map<tabs::TabHandle, TabSubscriptions> tab_subscriptions_;

  // `bubble_widget_` owns both the `Widget` and `AgentSharedTabsBubbleView`.
  // Clear `bubble_` before closing or resetting `bubble_widget_`.
  views::ScopedWidget bubble_widget_;
  raw_ptr<AgentSharedTabsBubbleView> bubble_ = nullptr;
  std::unique_ptr<views::MenuButtonController::PressedLock> pressed_lock_;

  base::ScopedObservation<views::View, views::ViewObserver> chip_observation_{
      this};
  base::ScopedObservation<AgentService, AgentService::Observer>
      agent_service_observation_{this};

  base::WeakPtrFactory<AgentSharedTabsController> weak_ptr_factory_{this};
};

}  // namespace agents

#endif  // CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_SHARED_TABS_CONTROLLER_H_
