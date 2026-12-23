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
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "base/scoped_observation.h"
#include "base/sequence_checker.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_pane_host.h"
#include "chrome/browser/profiles/profile_observer.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"
#include "extensions/common/extension_id.h"
#include "ui/gfx/geometry/rect.h"
#include "url/gurl.h"

class BrowserWindowInterface;
class Profile;
class TabStripModel;

namespace content {
class WebContents;
}  // namespace content

namespace agents {

// Presentation state of an agent-owned pane (1 pane = 1 WebContents).
enum class AgentPaneMode {
  // Docked in a window's side panel and bound to one or more target tabs.
  // The `WebContents` is owned by `AgentPaneManager`. With
  // `features::kAgentsPwcPanes`, panes that `CreatePane()` creates in this mode
  // or in `kHidden` on an HTTPS URL (or HTTP on localhost, for unpacked
  // extensions) are hosted in a `pwc::PrivilegedWebContents`, and can't move to
  // `kTab` or `kPip`. Existing tabs that are docked keep their ordinary
  // `WebContents`.
  kCobrowse,
  // Promoted to a normal tab in a browser window's tab strip. The
  // `WebContents` is owned by that window's `TabStripModel`.
  kTab,
  // Popped out into a `BrowserWindowInterface::TYPE_FLOATING` window. The
  // `WebContents` is owned by that window's `TabStripModel`.
  kPip,
  // Live `WebContents` owned by `AgentPaneManager`, not attached to any side
  // panel or tab strip.
  kHidden,
  // Terminal state used in change notifications when a pane has closed.
  kClosed,
};

// Reason an agent pane's presentation state changed.
enum class AgentPaneChangeReason {
  // Triggered by an extension API call (`bindToTabs`, `showAsTab`,
  // `showAsPip`, `closePane`, or agent unload).
  kApi,
  // Triggered directly by the user (e.g. closing the side panel or tab, or
  // dragging a `kTab` pane into another window).
  kUserAction,
  // Another pane was bound to one or more of this pane's target tabs,
  // displacing this pane's binding.
  kBindingReplaced,
  // A bound target tab was closed.
  kTabClosed,
  // A bound target tab was dragged into a different browser window and
  // synchronously unbound from this pane.
  kTabDetachedToOtherWindow,
  // A pane's primary main frame navigated outside the agent's allowed origins.
  // Docked `kCobrowse` panes are moved into a regular unmanaged tab (or closed
  // if the window is no longer eligible, or if they are hosted in a
  // `pwc::PrivilegedWebContents`), `kTab` and `kPip` panes are
  // untracked without closing the tab/window, and `kHidden` panes are closed.
  // `pane.url` is left empty to avoid exposing off-origin URLs.
  kNavigatedAway,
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

  // Opaque, stable identifier across `kCobrowse` <-> `kTab` <-> `kPip` <->
  // `kHidden` transitions for the lifetime of the pane.
  std::string pane_id;
  extensions::ExtensionId agent_id;
  std::optional<std::string> conversation_id;
  GURL url;
  AgentPaneMode mode = AgentPaneMode::kHidden;
  // Set when `mode` is `kCobrowse`, `kTab`, or `kPip`; unset for
  // `kHidden`/`kClosed`.
  std::optional<SessionID> window_id;
  // Set only when `mode` is `kTab`.
  tabs::TabHandle tab;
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
  // Set when `reason == kTabDetachedToOtherWindow`.
  tabs::TabHandle detached_tab;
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
  // Required (normal window of the same profile) when `mode` is `kTab`.
  raw_ptr<BrowserWindowInterface> window = nullptr;
  // Used when `mode` is `kTab`.
  bool active = true;
  // Optional initial bounds used when `mode` is `kPip`: `size()` is the inner
  // content size (frame and title-bar chrome are added automatically) and a
  // non-`(0, 0)` `origin()` is the outer window origin in screen coordinates,
  // clamped to the target display's work area. When empty, defaults to
  // side-panel-proportioned content dimensions; a `(0, 0)` origin uses default
  // floating-window placement.
  gfx::Rect pip_bounds;
  std::optional<std::string> conversation_id;
  // True when created in direct response to a user gesture. Only an active
  // target tab with a committed non-opaque HTTP(S) page receives implicit
  // co-browse tab authorization.
  bool initiated_by_user_gesture = false;
};

// Options for `AgentPaneManager::CreatePaneFromTab()`.
struct CreatePaneFromTabOptions {
  CreatePaneFromTabOptions();
  CreatePaneFromTabOptions(const CreatePaneFromTabOptions&);
  CreatePaneFromTabOptions& operator=(const CreatePaneFromTabOptions&);
  CreatePaneFromTabOptions(CreatePaneFromTabOptions&&) noexcept;
  CreatePaneFromTabOptions& operator=(CreatePaneFromTabOptions&&) noexcept;
  ~CreatePaneFromTabOptions();

  // Required (non-empty, single normal window, excluding the claimed source
  // tab). These are the user's browsing tabs to dock beside and may be on any
  // URL.
  std::vector<tabs::TabHandle> target_tabs;
  std::optional<std::string> conversation_id;
  // True when created in direct response to a user gesture.
  bool initiated_by_user_gesture = false;
};

// Options for `AgentPaneManager::ShowAsTab()`.
struct ShowAsTabOptions {
  ShowAsTabOptions();
  ShowAsTabOptions(const ShowAsTabOptions&);
  ShowAsTabOptions& operator=(const ShowAsTabOptions&);
  ~ShowAsTabOptions();

  // Target normal window. If null, defaults to the pane's current window (when
  // `kCobrowse` or `kTab`). Required when promoting a `kHidden` or `kPip` pane.
  raw_ptr<BrowserWindowInterface> window = nullptr;
  // Optional tab-strip insertion index; appends when unset.
  std::optional<int> index;
  // Whether to activate the tab within its `TabStripModel`. Does not activate
  // or focus the browser window itself.
  bool active = true;
};

// Options for `AgentPaneManager::ShowAsPip()`.
struct ShowAsPipOptions {
  // Optional bounds for the floating window, using the same convention as
  // `CreatePaneOptions::pip_bounds`: `size()` is the inner content size
  // (frame and title-bar chrome are added automatically) and a non-`(0, 0)`
  // `origin()` is the outer window origin in screen coordinates, clamped to
  // the target display's work area. When empty, creation uses default
  // side-panel-proportioned dimensions and updates preserve current bounds.
  // When already in `kPip` mode, a size-only rect (origin `(0, 0)`) preserves
  // the window's current origin before clamping to the work area.
  gfx::Rect bounds;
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
// This manager transfers `WebContents` between its own ownership (`kCobrowse`
// / `kHidden`), a normal browser window's `TabStripModel` (`kTab`), and a
// floating always-on-top browser window (`kPip`) without reloading, directly
// sequences side-panel detach and sync calls on window-scoped `AgentPaneHost`
// instances, and notifies pure `Observer`s only after state and host updates
// complete.
class AgentPaneManager : public ProfileObserver {
 public:
  // Pure observation interface for pane creation and presentation transitions.
  // Notifications are posted asynchronously on the UI sequence so observers
  // cannot re-enter `AgentPaneManager` or `TabStripModel`, and pending
  // notifications are cancelled if `AgentPaneManager` is destroyed.
  class Observer : public base::CheckedObserver {
   public:
    // Called after a new pane is created via `CreatePane()` or
    // `CreatePaneFromTab()`.
    virtual void OnPaneCreated(const AgentPaneInfo& pane) {}

    // Called whenever a pane's presentation state or target-tab bindings
    // change, including when a pane closes (`new_mode == kClosed`).
    virtual void OnPanePresentationChanged(
        const AgentPanePresentationChange& change) {}

    // Called when a pane's associated `conversation_id` changes (via
    // `SetPaneConversation()` or `PruneStaleConversations()`).
    virtual void OnPaneConversationChanged(const AgentPaneInfo& pane) {}
  };

  using AgentLookup =
      base::RepeatingCallback<const Agent*(const extensions::ExtensionId&)>;
  using FloatingWindowFactory =
      base::RepeatingCallback<BrowserWindowInterface*(Profile*,
                                                      const gfx::Rect&)>;

  AgentPaneManager(
      Profile* profile,
      AgentLookup agent_lookup,
      FloatingWindowFactory floating_window_factory = base::NullCallback());
  AgentPaneManager(const AgentPaneManager&) = delete;
  AgentPaneManager& operator=(const AgentPaneManager&) = delete;
  ~AgentPaneManager() override;

  // ProfileObserver:
  void OnProfileWillBeDestroyed(Profile* profile) override;

  // Creates a new pane owned by `agent_id`. `options.url` must satisfy
  // `IsUrlAllowedForAgent()`. Returns an error string on validation failure.
  base::expected<AgentPaneInfo, std::string> CreatePane(
      const extensions::ExtensionId& agent_id,
      CreatePaneOptions options);

  // Claims an existing normal browser tab (`source_tab`) whose URL satisfies
  // `IsUrlAllowedForAgent()` (e.g., an already-open `claude.ai` tab) into a
  // managed `kCobrowse` pane docked beside `options.target_tabs` (which may be
  // on any URL) without reloading its `WebContents`.
  base::expected<AgentPaneInfo, std::string> CreatePaneFromTab(
      const extensions::ExtensionId& agent_id,
      tabs::TabHandle source_tab,
      CreatePaneFromTabOptions options);

  // Replaces `pane_id`'s bound target tabs atomically. Passing an empty vector
  // unbinds the pane and transitions it to `kHidden` while keeping its
  // `WebContents` alive. If `pane_id` is currently in `kTab` or `kPip` mode,
  // transfers its `WebContents` out of the tab strip without reloading and
  // prunes its navigation history. All `target_tabs` must belong to one normal
  // window. Any other pane previously bound to a tab in `target_tabs` is
  // displaced and notified with `AgentPaneChangeReason::kBindingReplaced`.
  base::expected<AgentPaneInfo, std::string> BindToTabs(
      const extensions::ExtensionId& agent_id,
      std::string_view pane_id,
      std::vector<tabs::TabHandle> target_tabs);

  // Promotes `pane_id` to a normal tab in `options.window` (or its current
  // window) without reloading its `WebContents`. If already in `kTab` mode,
  // activates/moves it within its window (when `options.active` is true) or
  // transfers the tab to `options.window`. Fails if the pane is hosted in a
  // `pwc::PrivilegedWebContents`.
  base::expected<AgentPaneInfo, std::string> ShowAsTab(
      const extensions::ExtensionId& agent_id,
      std::string_view pane_id,
      ShowAsTabOptions options);

  // Promotes `pane_id` to a normal browser tab in response to a user action
  // (for example clicking the side-panel open-in-tab button), notifying
  // observers with `AgentPaneChangeReason::kUserAction`.
  base::expected<AgentPaneInfo, std::string> ShowAsTabFromUserAction(
      const extensions::ExtensionId& agent_id,
      std::string_view pane_id,
      ShowAsTabOptions options);

  // Pops `pane_id` out into a `BrowserWindowInterface::TYPE_FLOATING` window
  // without reloading its `WebContents`, emitting
  // `AgentPaneChangeReason::kApi`. If already in `kPip` mode, focuses the
  // existing window and updates its bounds if `options.bounds` is non-empty.
  // Fails if the pane is hosted in a `pwc::PrivilegedWebContents`.
  base::expected<AgentPaneInfo, std::string> ShowAsPip(
      const extensions::ExtensionId& agent_id,
      std::string_view pane_id,
      ShowAsPipOptions options = {});

  // Pops `pane_id` out into a floating window in response to a direct user
  // action (e.g., clicking the side-panel pop-out button), emitting
  // `AgentPaneChangeReason::kUserAction`. If already in `kPip` mode, focuses
  // the existing window without emitting a presentation change.
  base::expected<AgentPaneInfo, std::string> ShowAsPipFromUserAction(
      const extensions::ExtensionId& agent_id,
      std::string_view pane_id);

  // Associates `pane_id` (owned by `agent_id`) with `conversation_id`, or
  // clears its conversation association when `conversation_id` is
  // `std::nullopt`. When set, `conversation_id` must match a registered
  // conversation of `agent_id`.
  base::expected<AgentPaneInfo, std::string> SetPaneConversation(
      const extensions::ExtensionId& agent_id,
      std::string_view pane_id,
      std::optional<std::string> conversation_id);

  // Clears `conversation_id` on any pane owned by `agent_id` whose
  // conversation is no longer registered on `agent_id`.
  void PruneStaleConversations(const extensions::ExtensionId& agent_id);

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

  // Records a pending user-initiated co-browse tab authorization (e.g. from the
  // `chat_about_tab` flyout CTA) for `agent_id` on `tab` at its current
  // committed non-opaque HTTP(S) origin. Consumed when `agent_id` creates or
  // binds a `kCobrowse` pane to `tab`.
  void GrantPendingTabAuthorization(const extensions::ExtensionId& agent_id,
                                    tabs::TabHandle tab);

  // Returns true if `tab` is currently bound to a `kCobrowse` pane owned by
  // `agent_id`, was implicitly authorized by a user action (CTA or user gesture
  // on the active tab), and is still on the same committed non-opaque HTTP(S)
  // origin it had when authorized.
  bool IsTabImplicitlyAuthorized(const extensions::ExtensionId& agent_id,
                                 tabs::TabHandle tab) const;

  // Returns the pane ID of the `kCobrowse` pane owned by `agent_id` bound to
  // `tab` if `tab` was authorized for co-browse by an explicit user action
  // (regardless of subsequent navigations on `tab`), or `std::nullopt`.
  std::optional<std::string> GetUserAuthorizedCobrowsePaneId(
      const extensions::ExtensionId& agent_id,
      tabs::TabHandle tab) const;

  // Returns the live `WebContents` for `pane_id`, or nullptr if not found.
  content::WebContents* GetWebContents(std::string_view pane_id) const;

  // Removes all panes owned by `agent_id` (e.g., when the agent extension is
  // unloaded). Closes owned (`kCobrowse`/`kHidden`), floating (`kPip`), and
  // extension-URL `kTab` panes, while untracking non-extension `kTab` tabs
  // without closing the user's open web tab.
  void RemovePanesForAgent(const extensions::ExtensionId& agent_id);

  // Synchronizes background timer-throttling protection for all panes against
  // current active-task state.
  void SyncActiveTaskProtection();

  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

  // Returns true if `url` is allowed to load in a pane belonging to `agent`:
  // either an extension URL for `agent.extension_id` or a same-origin HTTP(S)
  // URL matching `agent.website_url`.
  static bool IsUrlAllowedForAgent(const Agent& agent, const GURL& url);

 private:
  using PendingTabAuthorizationKey =
      std::pair<extensions::ExtensionId, tabs::TabHandle>;

  class PaneWebContentsObserver;
  struct PaneEntry;
  struct PendingTabAuthorization;

  // Clears all panes and destroys owned `WebContents` during profile teardown
  // (before `KeyedService`s such as `HistoryService` shut down) or destruction.
  void ClearAllPanes();

  // Validates that every tab in `target_tabs` exists in the same eligible
  // normal browser window of `profile_` and is not `excluded_tab`. Returns that
  // window and deduplicated handles.
  base::expected<
      std::pair<BrowserWindowInterface*, std::vector<tabs::TabHandle>>,
      std::string>
  ValidateTargetTabs(const std::vector<tabs::TabHandle>& target_tabs,
                     tabs::TabHandle excluded_tab) const;

  // Validates that `window` is a live normal window of `profile_` with an
  // editable, non-closing tab strip.
  bool IsEligibleWindow(const BrowserWindowInterface* window) const;

  // Validates that `entry`'s hosted tab is live and in an eligible browser
  // window matching `entry.mode` (`kTab` -> `TYPE_NORMAL`,
  // `kPip` -> `TYPE_FLOATING`).
  base::expected<BrowserWindowInterface*, std::string> ValidateHostedTabWindow(
      const PaneEntry& entry) const;

  // Creates a floating window via `floating_window_factory_` and validates it.
  base::expected<BrowserWindowInterface*, std::string> CreateFloatingWindow(
      const gfx::Rect& bounds);

  // Inserts `web_contents` into `window` and records `kPip` state. Shows
  // `window` immediately when `show_window` is true.
  void AttachToFloatingWindow(
      PaneEntry& entry,
      BrowserWindowInterface* window,
      std::unique_ptr<content::WebContents> web_contents,
      bool show_window = true);

  // Extracts `entry`'s live `WebContents` for a cross-mode transfer (detaching
  // from its hosted tab strip or leaving `kCobrowse` / `kHidden`).
  std::unique_ptr<content::WebContents> TakeWebContentsForTransfer(
      PaneEntry& entry);

  // Records `window` as the host window for `entry` in `kCobrowse` mode and
  // subscribes to its close notification so `cobrowse_window` never dangles.
  void SetCobrowseWindow(PaneEntry& entry, BrowserWindowInterface* window);

  // Clears `entry`'s `cobrowse_window` pointer and close subscription.
  void ClearCobrowseWindow(PaneEntry& entry);

  // Handles the host window closing while `pane_id` is still in `kCobrowse`.
  void OnCobrowseWindowDidClose(const std::string& pane_id,
                                BrowserWindowInterface* browser);

  // Detaches `web_contents` from `window`'s `AgentPaneHost`, if any.
  void DetachFromHost(BrowserWindowInterface* window,
                      content::WebContents* web_contents);

  // Synchronizes `window`'s `AgentPaneHost` UI with its active tab's bound
  // pane.
  void SyncHost(BrowserWindowInterface* window,
                AgentPaneFocusBehavior focus_behavior =
                    AgentPaneFocusBehavior::kPreserve);

  // Posts observer notifications asynchronously via `weak_ptr_factory_` so
  // observers cannot re-enter `AgentPaneManager` or `TabStripModel`.
  void PostPaneCreated(AgentPaneInfo info);
  void PostPanePresentationChanged(AgentPanePresentationChange change);
  void PostPaneConversationChanged(AgentPaneInfo info);
  void NotifyPaneCreated(AgentPaneInfo info);
  void NotifyPanePresentationChanged(AgentPanePresentationChange change);
  void NotifyPaneConversationChanged(AgentPaneInfo info);

  // Detaches `tab` from `source_strip` for docking into the side panel, closes
  // any attached DevTools window, prunes navigation history, and sets the tab
  // view type.
  std::unique_ptr<content::WebContents> DetachTabForDocking(
      TabStripModel& source_strip,
      tabs::TabHandle tab);

  // Transitions `entry` out of `kCobrowse` into `kHidden` by clearing bound
  // tabs and cobrowse window state and detaching from its `AgentPaneHost`.
  void LeaveCobrowse(PaneEntry& entry);

  base::expected<AgentPaneInfo, std::string> ShowAsTabInternal(
      const extensions::ExtensionId& agent_id,
      std::string_view pane_id,
      ShowAsTabOptions options,
      AgentPaneChangeReason reason);

  // Handles `ShowAsTab()` when `entry` is already in `kTab` mode, activating,
  // reordering, or moving the tab to `target_window`.
  base::expected<AgentPaneInfo, std::string> UpdateOrMoveHostedTab(
      PaneEntry& entry,
      BrowserWindowInterface* target_window,
      const ShowAsTabOptions& options,
      AgentPaneChangeReason reason);

  // Shared implementation for `ShowAsPip()` and `ShowAsPipFromUserAction()`.
  base::expected<AgentPaneInfo, std::string> ShowAsPipInternal(
      const extensions::ExtensionId& agent_id,
      std::string_view pane_id,
      ShowAsPipOptions options,
      AgentPaneChangeReason reason);

  // Handles `ShowAsPip()` when `entry` is already in `kPip` mode, focusing its
  // floating window and updating bounds when `options.bounds` is non-empty.
  base::expected<AgentPaneInfo, std::string> UpdateFloatingWindow(
      const PaneEntry& entry,
      const ShowAsPipOptions& options) const;

  // Builds a snapshot `AgentPaneInfo` for `entry`.
  AgentPaneInfo BuildPaneInfo(const PaneEntry& entry) const;

  // Builds a terminal `kClosed` snapshot `AgentPaneInfo` for `entry`.
  AgentPaneInfo BuildClosedPaneInfo(const PaneEntry& entry,
                                    const GURL& url) const;

  // Unbinds any existing panes (other than `skip_pane_id`) from `target_tabs`,
  // detaching their `WebContents` from their `AgentPaneHost` if they leave
  // `kCobrowse`, recording affected windows in `out_affected_windows`, and
  // appending displaced change notifications to `out_changes`.
  void DisplaceExistingBindings(
      const std::vector<tabs::TabHandle>& target_tabs,
      std::string_view skip_pane_id,
      std::vector<AgentPanePresentationChange>& out_changes,
      base::flat_set<BrowserWindowInterface*>& out_affected_windows);

  // Removes a single bound `tab` from `entry` and `tab_to_pane_id_`.
  void RemoveBoundTab(PaneEntry& entry, tabs::TabHandle tab);

  // Clears `entry`'s `target_tabs`, reverse index entries, and bound-tab
  // subscriptions.
  void ClearBoundTabs(PaneEntry& entry);

  // Installs `target_tabs` on `entry`, updating `tab_to_pane_id_` and
  // subscribing to `WillDetach` on each tab.
  void InstallBoundTabs(PaneEntry& entry,
                        const std::vector<tabs::TabHandle>& target_tabs);

  // Grants implicit co-browse tab authorization on `entry` for any tab in
  // `target_tabs` with a matching, non-expired pending CTA grant or present in
  // `gesture_active_tabs` (tabs snapshotted as active before any tab-strip
  // mutation on a user-gestured create call).
  void MaybeAuthorizeTargetTabs(
      PaneEntry& entry,
      const std::vector<tabs::TabHandle>& target_tabs,
      const base::flat_set<tabs::TabHandle>& gesture_active_tabs);

  // Removes pending CTA grants whose target tab handle is dead or whose TTL
  // has elapsed as of `now`.
  void PruneExpiredPendingTabAuthorizations(base::TimeTicks now);

  // Subscribes to lifecycle callbacks on `hosted_tab` for a `kTab` pane.
  void ObserveHostedTab(PaneEntry& entry, tabs::TabInterface* hosted_tab);

  // Clears `entry`'s `hosted_tab` handle and hosted-tab subscriptions.
  void ClearHostedTab(PaneEntry& entry);

  // Returns true if `entry` is linked to a `conversation_id` with an active
  // task on its owning agent.
  bool HasActiveTask(const PaneEntry& entry) const;

  // Acquires or releases `entry.active_task_keep_alive` to match
  // `HasActiveTask(entry)`.
  void UpdateActiveTaskKeepAlive(PaneEntry& entry);

  // Shared close/untrack helper used by `ClosePane()`,
  // `ClosePaneFromUserAction()`, and `RemovePanesForAgent()`.
  bool ClosePaneInternal(std::string_view pane_id,
                         AgentPaneChangeReason reason,
                         bool close_hosted_tab);

  // Callbacks from tab and `WebContents` observations:
  void OnPendingAuthorizedTabWillDetach(
      PendingTabAuthorizationKey key,
      tabs::TabInterface* tab,
      tabs::TabInterface::DetachReason reason);
  void OnBoundTabWillDetach(const std::string& pane_id,
                            tabs::TabInterface* tab,
                            tabs::TabInterface::DetachReason reason);
  void OnHostedTabWillDetach(const std::string& pane_id,
                             tabs::TabInterface* tab,
                             tabs::TabInterface::DetachReason reason);
  void OnHostedTabDidInsert(const std::string& pane_id,
                            tabs::TabInterface* tab);
  void OnHostedTabWillDiscardContents(const std::string& pane_id,
                                      tabs::TabInterface* tab,
                                      content::WebContents* old_contents,
                                      content::WebContents* new_contents);
  void OnHostedTabClosed(const std::string& pane_id);
  void OnPaneNavigationCommitted(const std::string& pane_id);
  void HandlePaneNavigatedAway(const std::string& pane_id);

  const raw_ptr<Profile> profile_;
  AgentLookup agent_lookup_;
  FloatingWindowFactory floating_window_factory_;

  uint64_t next_creation_seq_ = 1;

  // All active panes keyed by `pane_id`.
  base::flat_map<std::string, std::unique_ptr<PaneEntry>, std::less<>> panes_;
  // Reverse index from live `WebContents*` to `pane_id`.
  base::flat_map<const content::WebContents*, std::string>
      web_contents_to_pane_id_;
  // Reverse index from bound target `TabHandle` to `pane_id` (at most one
  // `kCobrowse` pane per tab across all agents).
  base::flat_map<tabs::TabHandle, std::string> tab_to_pane_id_;
  // Pending user-CTA grants (`chat_about_tab`) keyed by `(agent_id, tab)` with
  // the tab's committed HTTP(S) origin and expiry metadata.
  base::flat_map<PendingTabAuthorizationKey,
                 std::unique_ptr<PendingTabAuthorization>>
      pending_tab_authorizations_;

  base::ObserverList<Observer> observers_;
  base::ScopedObservation<Profile, ProfileObserver> profile_observation_{this};
  SEQUENCE_CHECKER(sequence_checker_);
  base::WeakPtrFactory<AgentPaneManager> weak_ptr_factory_{this};
};

}  // namespace agents

#endif  // CHROME_BROWSER_AGENTS_AGENT_PANE_MANAGER_H_
