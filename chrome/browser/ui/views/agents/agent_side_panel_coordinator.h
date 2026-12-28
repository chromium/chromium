// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_SIDE_PANEL_COORDINATOR_H_
#define CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_SIDE_PANEL_COORDINATOR_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/containers/flat_set.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/agents/agent_pane_host.h"
#include "chrome/browser/agents/agent_pane_manager.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_observer.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "extensions/common/extension_id.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/views/widget/widget_observer.h"

class BrowserWindowInterface;
class SidePanelEntry;
class SidePanelEntryScope;

namespace content {
class WebContents;
}  // namespace content

namespace views {
class View;
class Widget;
}  // namespace views

namespace agents {

class AgentSharedTabsChip;
class AgentSharedTabsController;
class AgentSidePanelView;

// Window-scoped coordinator that owns an `AgentPaneHost` registration and
// hosts `AgentPaneManager` co-browse panes in the browser window's side panel
// (`SidePanelEntryId::kAgentPane`).
//
// Ownership: `AgentPaneManager` retains ownership of every `kCobrowse` pane's
// `WebContents`. This coordinator's `views::WebView` only borrows a raw
// pointer, which `DetachPaneWebContents()` clears before `AgentPaneManager`
// transfers the `WebContents` to a tab or floating window or destroys it.
//
// `AgentPaneManager` calls `DetachPaneWebContents()` and
// `SyncSidePanelToActiveTab()` directly in sequence through the window's
// `AgentPaneHost`, and this coordinator also observes `TabStripModel` and
// `AgentService` so that:
//   * Switching to a tab bound to a `kCobrowse` pane opens the side panel (or
//     swaps its `views::WebView` in-place without closing/reopening).
//   * Switching to an unbound tab hides the side panel without destroying the
//     bound pane's `WebContents`.
//   * Before `AgentPaneManager` transfers or destroys a pane's `WebContents`,
//     the hosted `views::WebView` detaches it synchronously.
class AgentSidePanelCoordinator : public AgentService::Observer,
                                  public TabStripModelObserver,
                                  public SidePanelEntryObserver,
                                  public views::WidgetObserver {
 public:
  DECLARE_USER_DATA(AgentSidePanelCoordinator);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kOpenInPipButtonElementId);

  static AgentSidePanelCoordinator* From(BrowserWindowInterface* browser);

  AgentSidePanelCoordinator(BrowserWindowInterface& browser,
                            AgentService& agent_service);
  AgentSidePanelCoordinator(const AgentSidePanelCoordinator&) = delete;
  AgentSidePanelCoordinator& operator=(const AgentSidePanelCoordinator&) =
      delete;
  ~AgentSidePanelCoordinator() override;

  // Returns the snapshot of the pane currently displayed in this window's
  // agent side panel, or `std::nullopt` if none is showing. Consumers such as
  // header controls can read `agent_id` and `conversation_id` from this
  // snapshot.
  const std::optional<AgentPaneInfo>& displayed_pane() const {
    return displayed_pane_;
  }

  // Test helpers.
  content::WebContents* GetDisplayedWebContentsForTesting() const;
  AgentSharedTabsChip* GetSharedTabsChipForTesting() const;
  AgentSharedTabsController* GetSharedTabsControllerForTesting() const;
  void TriggerOpenInTabForTesting();
  void TriggerCloseForTesting();

  // AgentService::Observer:
  void OnAgentsChanged() override;

  // TabStripModelObserver:
  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override;

  // SidePanelEntryObserver:
  void OnEntryWillHide(SidePanelEntry* entry,
                       SidePanelEntryHideReason reason) override;
  void OnEntryHideCancelled(SidePanelEntry* entry) override;
  void OnEntryHidden(SidePanelEntry* entry,
                     SidePanelEntryHideReason reason) override;

  // views::WidgetObserver:
  void OnWidgetTreeActivated(views::Widget* root_widget,
                             views::Widget* active_widget) override;
  void OnWidgetDestroying(views::Widget* widget) override;

 private:
  class PaneHost;

  void DetachPaneWebContents(content::WebContents* web_contents);
  void ClearDisplayedPaneView();
  void StoreFocusForActiveTab();
  void ClearPendingTabStoredFocus();
  void SyncSidePanelToActiveTab(AgentPaneFocusBehavior focus_behavior);
  bool IsDisplayingPane(std::string_view pane_id) const;
  bool IsPaneShadowed(std::string_view pane_id) const;
  std::unique_ptr<views::View> CreateSidePanelView(SidePanelEntryScope& scope);
  void UpdateHeaderForPane(const AgentPaneInfo& pane);
  void UpdateToolbarActiveAgent(const extensions::ExtensionId& agent_id);
  void ClearToolbarActiveAgent();
  void OnViewDestroyed();
  void OnOpenInPipClicked();
  void OnOpenInTabClicked();
  void OnCloseClicked();

  const raw_ref<BrowserWindowInterface> browser_;
  // Safe because the profile-scoped `AgentService` outlives browser windows.
  const raw_ref<AgentService> agent_service_;
  const raw_ptr<AgentPaneManager> pane_manager_;

  raw_ptr<AgentSidePanelView> view_ = nullptr;
  std::unique_ptr<AgentSharedTabsController> shared_tabs_controller_;
  std::optional<AgentPaneInfo> displayed_pane_;
  raw_ptr<content::WebContents> displayed_web_contents_ = nullptr;
  extensions::ExtensionId highlighted_toolbar_agent_id_;
  bool is_closing_programmatically_ = false;
  bool is_hiding_ = false;
  std::optional<std::string> pending_user_close_pane_id_;
  // Pane IDs whose `kAgentPane` entry was replaced by another side-panel entry
  // (`SidePanelEntryHideReason::kReplaced`) and has not been shown again since.
  base::flat_set<std::string> shadowed_pane_ids_;

  base::ScopedObservation<AgentService, AgentService::Observer>
      agent_service_observation_{this};
  base::ScopedObservation<SidePanelEntry, SidePanelEntryObserver>
      side_panel_entry_observation_{this};
  // Tracks the tab whose `ChromeWebContentsViewFocusHelper` was updated by
  // `StoreFocusForActiveTab()` so the deferred pane focus is cleared on
  // activation, hide, detach, or tab switch without leaking across cached view
  // reuse.
  base::WeakPtr<content::WebContents> pending_tab_focus_contents_;
  base::ScopedObservation<views::Widget, views::WidgetObserver>
      pending_tab_focus_widget_observation_{this};

  ui::ScopedUnownedUserData<AgentSidePanelCoordinator>
      scoped_unowned_user_data_;
  std::unique_ptr<PaneHost> pane_host_;
};

}  // namespace agents

#endif  // CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_SIDE_PANEL_COORDINATOR_H_
