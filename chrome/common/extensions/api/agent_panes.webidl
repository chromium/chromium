// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Presentation mode of an agent-owned pane (1 pane = 1 WebContents).
enum PaneMode {
  // Docked in a window's side panel and bound to one or more target tabs.
  "cobrowse",
  // Promoted to a normal browser tab in a tab strip.
  "tab",
  // Popped out into a floating always-on-top browser window.
  "pip",
  // Live WebContents kept off-screen, not attached to a side panel or tab.
  "hidden",
  // Terminal state emitted when a pane has closed or detached.
  "closed"
};

// Reason a pane's presentation state changed.
enum PaneChangeReason {
  // Triggered by a <code>chrome.agent.panes</code> API call or agent unload.
  "api",
  // Triggered directly by the user (for example, closing the pane or tab).
  "user_action",
  // Another pane was bound to one or more of this pane's target tabs.
  "binding_replaced",
  // A bound target tab was closed.
  "tab_closed",
  // A bound target tab was dragged to another window and unbound.
  "tab_detached_to_other_window",
  // The pane navigated outside the agent's allowed origins.
  "navigated_away"
};

// Snapshot of an agent pane's current metadata and presentation state.
dictionary PaneInfo {
  // Opaque, stable identifier across <code>cobrowse</code>, <code>tab</code>,
  // <code>pip</code>, and <code>hidden</code> transitions.
  required DOMString paneId;

  // Current URL loaded in the pane.
  required DOMString url;

  // Current presentation mode of the pane.
  required PaneMode mode;

  // Window hosting the pane when <code>mode</code> is <code>cobrowse</code>,
  // <code>tab</code>, or <code>pip</code>. Unset when <code>hidden</code> or
  // <code>closed</code>.
  long windowId;

  // Browser tab ID when <code>mode</code> is <code>tab</code>. Unset
  // otherwise.
  long tabId;

  // Target tab IDs bound to this pane when <code>mode</code> is
  // <code>cobrowse</code>; empty otherwise.
  required sequence<long> targetTabs;

  // Optional active task ID associated with this pane.
  DOMString taskId;
};

// Optional bounds for a floating <code>pip</code> pane window.
// <code>width</code> and <code>height</code> specify the inner content size in
// DIPs (frame and title-bar chrome are added automatically). When both
// <code>left</code> and <code>top</code> are specified and not
// <code>(0, 0)</code>, they set the outer window origin in screen coordinates;
// omitting them (or specifying <code>(0, 0)</code>) uses default
// floating-window placement on creation or preserves the window's current
// origin on update. On creation, bounds are clamped to the target display's
// work area (capped at 80% of each display dimension while preserving the
// requested origin). Resizing an existing <code>pip</code> pane when growing
// currently applies the 25% display-area PiP cap, which may clamp to a smaller
// size and ignore requested <code>left</code>/<code>top</code>.
// TODO(crbug.com/593046030): Align UpdateFloatingWindow() resize clamping with
// creation clamping.
dictionary PaneBounds {
  // Optional outer window X coordinate in screen coordinates. Must be provided
  // together with <code>top</code>.
  long left;

  // Optional outer window Y coordinate in screen coordinates. Must be provided
  // together with <code>left</code>.
  long top;

  // Inner content width in DIPs (must be positive).
  required long width;

  // Inner content height in DIPs (must be positive).
  required long height;
};

// Options for <code>chrome.agent.panes.createPane()</code>.
dictionary CreatePaneOptions {
  // URL to load. Must be on the agent's own extension origin (or a relative
  // extension path) or same-origin with <code>agent.homepage_url</code>.
  required DOMString url;

  // Initial presentation mode. Defaults to <code>cobrowse</code>.
  PaneMode mode;

  // Target normal (tab-strip) tab IDs to bind when <code>mode</code> is
  // <code>cobrowse</code> (at most 100 entries, all in the same normal browser
  // window; rejects headless tab IDs).
  sequence<long> targetTabs;

  // Target window ID when <code>mode</code> is <code>tab</code>. Defaults to
  // the last-focused normal browser window.
  long windowId;

  // Whether to focus the newly created tab when <code>mode</code> is
  // <code>tab</code>. Defaults to <code>true</code>.
  boolean active;

  // Optional initial bounds when <code>mode</code> is <code>pip</code>;
  // ignored for other modes.
  PaneBounds pipBounds;

  // Optional active task ID to associate with the pane. Must match an active
  // task of the calling agent.
  DOMString taskId;
};

// Options for <code>chrome.agent.panes.createPaneFromTab()</code>.
dictionary CreatePaneFromTabOptions {
  // Target normal (tab-strip) tab IDs to bind the pane to in
  // <code>cobrowse</code> mode (non-empty, at most 100 entries, all in the
  // same normal window, excluding the source tab; rejects headless tab IDs).
  required sequence<long> targetTabs;

  // Optional active task ID to associate with the pane. Must match an active
  // task of the calling agent.
  DOMString taskId;
};

// Options for <code>chrome.agent.panes.showAsTab()</code>.
dictionary ShowAsTabOptions {
  // Target normal browser window ID. Defaults to the pane's current window
  // (or the last-focused normal window when promoting a <code>hidden</code>
  // or <code>pip</code> pane).
  long windowId;

  // Whether to focus the tab within its window. Defaults to <code>true</code>.
  boolean active;

  // Optional insertion index in the target window's tab strip.
  long index;
};

// Options for <code>chrome.agent.panes.showAsPip()</code>.
dictionary ShowAsPipOptions {
  // Optional bounds for the floating window. When omitted, creation uses
  // default side-panel-proportioned dimensions and updates preserve current
  // bounds.
  PaneBounds bounds;
};

// Filter for <code>chrome.agent.panes.getPanes()</code>. Omitted fields match
// any value.
dictionary PaneFilter {
  PaneMode mode;
  DOMString taskId;
  long windowId;
  long targetTab;
};

// Payload delivered to <code>onPanePresentationChanged</code>.
dictionary PanePresentationChange {
  required DOMString paneId;
  required PaneMode previousMode;
  required PaneMode newMode;
  required PaneChangeReason reason;
  required PaneInfo pane;

  // Set when <code>reason</code> is <code>tab_detached_to_other_window</code>.
  long detachedTabId;
};

callback OnPanePresentationChangedListener = undefined (
    PanePresentationChange change);

interface OnPanePresentationChangedEvent : ExtensionEvent {
  static undefined addListener(OnPanePresentationChangedListener listener);
  static undefined removeListener(OnPanePresentationChangedListener listener);
  static boolean hasListener(OnPanePresentationChangedListener listener);
};

// Use the <code>chrome.agent.panes</code> API to create and manage agent-owned
// co-browse, tab, floating PiP, and hidden panes.
[implemented_in="chrome/browser/extensions/api/agent/agent_panes_api.h"]
interface Panes {
  // Creates a new agent-owned pane (<code>WebContents</code>) in the requested
  // presentation mode. When <code>mode</code> is <code>cobrowse</code> and
  // <code>targetTabs</code> includes the active tab, Chrome moves keyboard
  // focus into the pane's document (storing focus without activating an
  // inactive window); pages should manage inner focus via standard
  // <code>autofocus</code> / <code>document.hasFocus()</code> and
  // <code>window</code> <code>focus</code> listeners.
  // |options|: Creation parameters.
  // |Returns|: Resolves with the created pane's state.
  // |PromiseValue|: pane
  static Promise<PaneInfo> createPane(CreatePaneOptions options);

  // Claims an existing normal browser tab as a managed co-browse pane docked
  // beside <code>options.targetTabs</code> without reloading. The tab's
  // committed origin must match the extension's origin or
  // <code>agent.homepage_url</code>'s origin; incognito tabs and headless tab
  // IDs are rejected. Moves keyboard focus into the pane when
  // <code>options.targetTabs</code> includes the target window's active tab
  // after <code>tabId</code> is detached (storing focus without activating an
  // inactive window).
  // |tabId|: Normal browser tab ID to claim.
  // |options|: Target tabs and optional task association.
  // |Returns|: Resolves with the created pane's state.
  // |PromiseValue|: pane
  static Promise<PaneInfo> createPaneFromTab(long tabId,
                                             CreatePaneFromTabOptions options);

  // Replaces a pane's bound target tabs atomically for UI auto-switching
  // (grants zero read or write permissions). Passing an empty array unbinds
  // the pane into <code>hidden</code> mode while keeping its document alive.
  // When the target tabs include the target window's active tab after any
  // source-tab detach, Chrome shows and focuses the pane's document (storing
  // focus without activating an inactive window). Re-binding to the same
  // ordered, deduplicated tabs including the active tab also re-surfaces and
  // focuses without emitting <code>onPanePresentationChanged</code> unless an
  // animated user close is in progress (in which case the close completes),
  // while adding or removing only background tabs for a pane already displayed
  // on the active tab preserves focus.
  // |paneId|: Identifier of the pane to update.
  // |targetTabs|: Normal tab IDs to bind (empty to hide).
  // |Returns|: Resolves with the updated pane state.
  // |PromiseValue|: pane
  static Promise<PaneInfo> bindToTabs(DOMString paneId,
                                      sequence<long> targetTabs);

  // Promotes a pane to a normal browser tab without reloading, or moves/focuses
  // an existing <code>tab</code> pane.
  // |paneId|: Identifier of the pane to show as a tab.
  // |options|: Optional target window, activation, and index.
  // |Returns|: Resolves with the updated pane state.
  // |PromiseValue|: pane
  static Promise<PaneInfo> showAsTab(DOMString paneId,
                                     optional ShowAsTabOptions options);

  // Pops a pane out into a floating always-on-top PiP window without reloading.
  // |paneId|: Identifier of the pane to show in PiP mode.
  // |options|: Optional window bounds.
  // |Returns|: Resolves with the updated pane state.
  // |PromiseValue|: pane
  static Promise<PaneInfo> showAsPip(DOMString paneId,
                                     optional ShowAsPipOptions options);

  // Associates a pane with an active task (optional; clears the link when
  // omitted).
  // |paneId|: Identifier of the pane to update.
  // |taskId|: Optional active task ID.
  // |Returns|: Resolves with the updated pane state.
  // |PromiseValue|: pane
  static Promise<PaneInfo> setPaneTask(DOMString paneId,
                                       optional DOMString taskId);

  // Lists live panes owned by the calling agent matching <code>filter</code>.
  // |filter|: Optional filter criteria.
  // |Returns|: Resolves with matching panes in creation order.
  // |PromiseValue|: panes
  static Promise<sequence<PaneInfo>> getPanes(optional PaneFilter filter);

  // Returns the calling document's own pane info, or <code>null</code> when
  // called from a non-pane context.
  // |Returns|: Resolves with the calling pane's state, or <code>null</code>.
  // |PromiseValue|: pane
  static Promise<PaneInfo?> getCurrentPane();

  // Closes a pane owned by the calling agent.
  // |paneId|: Identifier of the pane to close.
  // |Returns|: Resolves once the pane has been closed.
  static Promise<undefined> closePane(DOMString paneId);

  // Fired whenever a pane owned by the calling agent changes mode, tab
  // bindings, window, or closes.
  static attribute OnPanePresentationChangedEvent onPanePresentationChanged;
};

partial interface Agent {
  static attribute Panes panes;
};

partial interface Browser {
  static attribute Agent agent;
};
