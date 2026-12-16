// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENTS_AGENT_PANE_MANAGER_H_
#define CHROME_BROWSER_AGENTS_AGENT_PANE_MANAGER_H_

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "base/scoped_observation.h"
#include "base/sequence_checker.h"
#include "base/types/expected.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_observer.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"
#include "extensions/common/extension_id.h"
#include "url/gurl.h"

class BrowserWindowInterface;

namespace content {
class WebContents;
}  // namespace content

namespace agents {

// Presentation state of an agent-owned pane (1 pane = 1 WebContents).
enum class AgentPaneMode {
  // Docked in a window's side panel and bound to one or more target tabs.
  // The `WebContents` is owned by `AgentPaneManager`.
  kCobrowse,
  // Live `WebContents` owned by `AgentPaneManager`, not attached to any side
  // panel or tab strip.
  kHidden,
  // Terminal state used in change notifications when a pane has closed.
  kClosed,
};

// Reason an agent pane's presentation state changed.
enum class AgentPaneChangeReason {
  // Triggered by an extension API call (`bindToTabs`, `closePane`, or agent
  // unload).
  kApi,
  // Triggered directly by the user (e.g. closing the side panel).
  kUserAction,
  // Another pane was bound to one or more of this pane's target tabs,
  // displacing this pane's binding.
  kBindingReplaced,
};

// Snapshot of an agent pane's current metadata and presentation state.
struct AgentPaneInfo {
  AgentPaneInfo();
  AgentPaneInfo(const AgentPaneInfo&);
  AgentPaneInfo& operator=(const AgentPaneInfo&);
  AgentPaneInfo(AgentPaneInfo&&);
  AgentPaneInfo& operator=(AgentPaneInfo&&);
  ~AgentPaneInfo();

  friend bool operator==(const AgentPaneInfo&, const AgentPaneInfo&) = default;

  // Opaque, stable identifier across presentation transitions for the lifetime
  // of the pane.
  std::string pane_id;
  extensions::ExtensionId agent_id;
  std::optional<std::string> conversation_id;
  GURL url;
  AgentPaneMode mode = AgentPaneMode::kHidden;
  // Set when `mode` is `kCobrowse`; unset for `kHidden`/`kClosed`.
  std::optional<SessionID> window_id;
  // Bound tabs when `mode` is `kCobrowse`; empty otherwise.
  std::vector<tabs::TabHandle> target_tabs;
};

// Payload delivered to observers when a pane's presentation changes.
struct AgentPanePresentationChange {
  AgentPanePresentationChange();
  AgentPanePresentationChange(const AgentPanePresentationChange&);
  AgentPanePresentationChange& operator=(const AgentPanePresentationChange&);
  AgentPanePresentationChange(AgentPanePresentationChange&&);
  AgentPanePresentationChange& operator=(AgentPanePresentationChange&&);
  ~AgentPanePresentationChange();

  friend bool operator==(const AgentPanePresentationChange&,
                         const AgentPanePresentationChange&) = default;

  std::string pane_id;
  extensions::ExtensionId agent_id;
  AgentPaneMode previous_mode = AgentPaneMode::kHidden;
  AgentPaneMode new_mode = AgentPaneMode::kHidden;
  AgentPaneChangeReason reason = AgentPaneChangeReason::kApi;
  // Updated pane snapshot. When `new_mode` is `kClosed`, carries the last known
  // `pane_id`, `agent_id`, `conversation_id`, and `url` with `mode == kClosed`.
  AgentPaneInfo pane;
};

// Options for `AgentPaneManager::CreatePane()`.
struct CreatePaneOptions {
  CreatePaneOptions();
  CreatePaneOptions(const CreatePaneOptions&);
  CreatePaneOptions& operator=(const CreatePaneOptions&);
  CreatePaneOptions(CreatePaneOptions&&);
  CreatePaneOptions& operator=(CreatePaneOptions&&);
  ~CreatePaneOptions();

  GURL url;
  AgentPaneMode mode = AgentPaneMode::kHidden;
  // Required (non-empty, single normal window) when `mode` is `kCobrowse`.
  std::vector<tabs::TabHandle> target_tabs;
  std::optional<std::string> conversation_id;
};

// Filter for `AgentPaneManager::GetPanes()`. Unset fields match any value.
struct PaneFilter {
  PaneFilter();
  PaneFilter(const PaneFilter&);
  PaneFilter& operator=(const PaneFilter&);
  PaneFilter(PaneFilter&&);
  PaneFilter& operator=(PaneFilter&&);
  ~PaneFilter();

  std::optional<extensions::ExtensionId> agent_id;
  std::optional<std::string> conversation_id;
  std::optional<SessionID> window_id;
  std::optional<AgentPaneMode> mode;
  tabs::TabHandle target_tab;
};

// Desktop profile-scoped controller and manager for agent-owned `WebContents`
// panes.
//
// Each pane represents one live `WebContents` keyed by an opaque `pane_id`.
// This manager sequences side-panel detach and sync operations directly on
// window-scoped `AgentPaneHost` instances, and notifies pure `Observer`s only
// after state updates and host updates are complete.
class AgentPaneManager : public ProfileObserver {
 public:
  // Pure observation interface for pane creation and presentation transitions.
  // Observers must not trigger side effects back into `AgentPaneManager`.
  class Observer : public base::CheckedObserver {
   public:
    // Called after a new pane is created via `CreatePane()`.
    virtual void OnPaneCreated(const AgentPaneInfo& pane) {}

    // Called whenever a pane's presentation state or target-tab bindings
    // change, including when a pane closes (`new_mode == kClosed`).
    virtual void OnPanePresentationChanged(
        const AgentPanePresentationChange& change) {}
  };

  using AgentLookup =
      base::RepeatingCallback<const Agent*(const extensions::ExtensionId&)>;
  using WebContentsHook = base::RepeatingCallback<void(content::WebContents*)>;

  AgentPaneManager(Profile* profile, AgentLookup agent_lookup);
  AgentPaneManager(const AgentPaneManager&) = delete;
  AgentPaneManager& operator=(const AgentPaneManager&) = delete;
  ~AgentPaneManager() override;

  // Sets an optional hook invoked immediately after `CreatePane()` creates a
  // new `WebContents` (e.g., to attach tab/extension helpers).
  void SetWebContentsCreatedHook(WebContentsHook hook);

  // Creates a new pane owned by `agent_id`. `options.url` must satisfy
  // `IsUrlAllowedForAgent()`. Returns an error string on validation failure.
  base::expected<AgentPaneInfo, std::string> CreatePane(
      const extensions::ExtensionId& agent_id,
      CreatePaneOptions options);

  // Replaces `pane_id`'s bound target tabs atomically. Passing an empty vector
  // unbinds the pane and transitions it to `kHidden` while keeping its
  // `WebContents` alive. All `target_tabs` must belong to one normal window.
  // Any other pane previously bound to a tab in `target_tabs` is displaced and
  // notified with `AgentPaneChangeReason::kBindingReplaced`.
  base::expected<AgentPaneInfo, std::string> BindToTabs(
      const extensions::ExtensionId& agent_id,
      std::string_view pane_id,
      std::vector<tabs::TabHandle> target_tabs);

  // Closes and destroys `pane_id` owned by `agent_id`, emitting
  // `AgentPaneMode::kClosed` with `AgentPaneChangeReason::kApi`.
  base::expected<void, std::string> ClosePane(
      const extensions::ExtensionId& agent_id,
      std::string_view pane_id);

  // Closes `pane_id` in response to a direct user action (e.g., clicking the
  // side-panel close button), emitting `AgentPaneMode::kClosed` with
  // `AgentPaneChangeReason::kUserAction`. Returns false if `pane_id` is not
  // found.
  bool ClosePaneFromUserAction(std::string_view pane_id);

  // Returns snapshots of all live panes matching `filter`, ordered by creation.
  std::vector<AgentPaneInfo> GetPanes(const PaneFilter& filter) const;

  // Returns the snapshot for `pane_id`, or `std::nullopt` if not found.
  std::optional<AgentPaneInfo> GetPane(std::string_view pane_id) const;

  // Returns the pane associated with `web_contents`, or `std::nullopt`.
  std::optional<AgentPaneInfo> GetPaneForWebContents(
      const content::WebContents* web_contents) const;

  // Returns the `kCobrowse` pane currently bound to `tab`, or `std::nullopt`.
  std::optional<AgentPaneInfo> GetBoundPaneForTab(tabs::TabHandle tab) const;

  // Returns the live `WebContents` for `pane_id`, or nullptr if not found.
  content::WebContents* GetWebContents(std::string_view pane_id) const;

  // Closes all panes owned by `agent_id` (e.g., when the agent extension is
  // unloaded).
  void RemovePanesForAgent(const extensions::ExtensionId& agent_id);

  // Tears down all owned `WebContents` and clears tracking state without
  // emitting close notifications. Safe to call multiple times.
  void Shutdown();

  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

  // ProfileObserver:
  void OnProfileWillBeDestroyed(Profile* profile) override;

  // Returns true if `url` is allowed to load in a pane belonging to `agent`:
  // either an extension URL for `agent.extension_id` or a same-origin HTTP(S)
  // URL matching `agent.website_url`.
  static bool IsUrlAllowedForAgent(const Agent& agent, const GURL& url);

 private:
  struct PaneEntry;

  // Validates that every tab in `target_tabs` exists in the same eligible
  // normal browser window of `profile_`. Returns that window and deduplicated
  // handles.
  base::expected<
      std::pair<BrowserWindowInterface*, std::vector<tabs::TabHandle>>,
      std::string>
  ValidateTargetTabs(const std::vector<tabs::TabHandle>& target_tabs) const;

  // Validates that `window` is a live normal window of `profile_` with an
  // editable, non-closing tab strip.
  bool IsEligibleWindow(const BrowserWindowInterface* window) const;

  // Records `window` as the host window for `entry` in `kCobrowse` mode and
  // subscribes to its close notification so `cobrowse_window` never dangles.
  void SetCobrowseWindow(PaneEntry& entry, BrowserWindowInterface* window);

  // Clears `entry`'s `cobrowse_window` pointer and close subscription.
  void ClearCobrowseWindow(PaneEntry& entry);

  // Handles the host window closing while `pane_id` is still in `kCobrowse`.
  void OnCobrowseWindowDidClose(const std::string& pane_id,
                                BrowserWindowInterface* browser);

  // Detaches `web_contents` from `window`'s `AgentPaneHost`, if any, while
  // guarding against reentrant calls back into `AgentPaneManager`.
  void DetachFromHost(BrowserWindowInterface* window,
                      content::WebContents* web_contents);

  // Synchronizes `window`'s `AgentPaneHost` UI with its active tab's bound
  // pane while guarding against reentrant calls back into `AgentPaneManager`.
  void SyncHost(BrowserWindowInterface* window);

  // Builds a snapshot `AgentPaneInfo` for `entry`.
  AgentPaneInfo BuildPaneInfo(const PaneEntry& entry) const;

  // Unbinds any existing panes (other than `skip_pane_id`) from `target_tabs`,
  // detaching their `WebContents` from their `AgentPaneHost` if they leave
  // `kCobrowse`, recording affected windows in `out_affected_windows`, and
  // appending displaced change notifications to `out_changes`.
  void DisplaceExistingBindings(
      const std::vector<tabs::TabHandle>& target_tabs,
      std::string_view skip_pane_id,
      std::vector<AgentPanePresentationChange>& out_changes,
      base::flat_set<BrowserWindowInterface*>& out_affected_windows);

  // Clears `entry`'s `target_tabs` and reverse index entries.
  void ClearBoundTabs(PaneEntry& entry);

  // Installs `target_tabs` on `entry` and updates `tab_to_pane_id_`.
  void InstallBoundTabs(PaneEntry& entry,
                        const std::vector<tabs::TabHandle>& target_tabs);

  // Shared close helper used by `ClosePane()`, `ClosePaneFromUserAction()`, and
  // `RemovePanesForAgent()`.
  bool ClosePaneInternal(std::string_view pane_id,
                         AgentPaneChangeReason reason);

  const raw_ptr<Profile> profile_;
  AgentLookup agent_lookup_;
  WebContentsHook web_contents_created_hook_;
  base::ScopedObservation<Profile, ProfileObserver> profile_observation_{this};

  uint64_t next_creation_seq_ = 1;
  bool is_shutdown_ = false;
  bool in_host_call_ = false;

  // All active panes keyed by `pane_id`.
  base::flat_map<std::string, std::unique_ptr<PaneEntry>, std::less<>> panes_;
  // Reverse index from live `WebContents*` to `pane_id`.
  base::flat_map<const content::WebContents*, std::string>
      web_contents_to_pane_id_;
  // Reverse index from bound target `TabHandle` to `pane_id` (at most one
  // `kCobrowse` pane per tab across all agents).
  base::flat_map<tabs::TabHandle, std::string> tab_to_pane_id_;

  base::ObserverList<Observer> observers_;
  SEQUENCE_CHECKER(sequence_checker_);
};

}  // namespace agents

#endif  // CHROME_BROWSER_AGENTS_AGENT_PANE_MANAGER_H_
