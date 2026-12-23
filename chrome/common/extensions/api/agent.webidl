// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// DEPRECATED (crbug.com/593046030): The legacy flat `chrome.agent.*` APIs in
// this file are being replaced by the v4 sub-namespaces (`chrome.agent.action`,
// `chrome.agent.headlessTabs`, `chrome.agent.notifications`,
// `chrome.agent.panes`, and `chrome.agent.tasks`) and will be removed once
// callers migrate.

// Represents the current status of a conversation between the user and an
// agent.
enum ConversationStatus {
  // The agent is actively working.
  "ongoing",
  // The agent is blocked until the user responds.
  "needs_human_input",
  // The agent completed the conversation.
  "finished",
  // The agent stopped because of an error.
  "failed"
};

// Represents a conversation between the user and an agent.
dictionary Conversation {
  // Identifies the conversation. Must be non-empty, at most 256 characters, and
  // unique among the agent's conversations.
  required DOMString id;

  // Display title of the conversation. Must be non-empty and at most 256
  // characters. Must not contain control characters other than whitespace,
  // which is collapsed.
  required DOMString title;

  // Optional secondary text for the conversation. Must be at most 256
  // characters. Must not contain control characters other than whitespace,
  // which is collapsed.
  DOMString subtitle;

  // Current status of the conversation.
  required ConversationStatus status;

  // Time of the most recent activity in the conversation, such as a new
  // message, in milliseconds since the epoch (e.g. <code>Date.now()</code>).
  // Must be between 0 and 8.64e15.
  required double lastActivityTime;
};

// Partial update to an existing conversation. Omitted fields are left
// unchanged.
dictionary ConversationUpdate {
  // New display title of the conversation. Must be non-empty and at most 256
  // characters. Must not contain control characters other than whitespace,
  // which is collapsed.
  DOMString title;

  // New secondary text for the conversation. An empty string clears the
  // subtitle. Must be at most 256 characters. Must not contain control
  // characters other than whitespace, which is collapsed.
  DOMString subtitle;

  // New status of the conversation.
  ConversationStatus status;

  // New time of the most recent activity in the conversation, in milliseconds
  // since the epoch (e.g. <code>Date.now()</code>). Must be between 0 and
  // 8.64e15.
  double lastActivityTime;
};

// Represents an additional item shown in the agent's menu in browser UI.
dictionary Shortcut {
  // Identifies the shortcut. Must be non-empty, at most 256 characters, and
  // unique among the agent's shortcuts.
  required DOMString id;

  // Display title of the shortcut. Must be non-empty and at most 256
  // characters. Must not contain control characters other than whitespace,
  // which is collapsed.
  required DOMString title;
};

// Permissions requested or committed for a conversation's active task.
// User-granted permissions are not task-scoped: they persist per agent in
// memory across tasks until they expire after 16 hours of inactivity, are
// revoked, the tab closes (for per-tab grants), or the browser shuts down.
// Omitted lists default to empty sets.
dictionary TaskPermissions {
  // Non-incognito regular-profile tab IDs the agent may capture screenshots
  // from (at most 100 entries).
  sequence<long> allowedReadTabs;

  // Non-incognito regular-profile tab IDs the agent may actuate (at most 100
  // entries).
  sequence<long> allowedWriteTabs;

  // HTTP or HTTPS origins (scheme, host, and optional port) to which the agent
  // may navigate (at most 100 entries).
  sequence<DOMString> allowedOrigins;
};

// Identifies who granted permission for an agent to navigate to an origin.
enum OriginPermissionSource {
  // Explicitly granted by the user (for example, via a permission prompt or
  // browser settings).
  "user",
  // Granted automatically by Chrome (for example, via auto-approve settings).
  "chrome",
  // Granted by the agent's own self-critic review.
  "agent",
  // Granted by an enterprise policy.
  "enterprise_policy"
};

// ============================================================================
// PROTOTYPE ONLY -- SECURITY REVIEW REQUIRED BEFORE ANY FEATURE FLAG FLIP
//
// The per-agent origin-settings and writeable-tab navigation review APIs
// (`AgentOriginSettings`, `getOriginSettings`, `setOriginSettings`,
// `getTaskAllowedOrigins`, `onNavigationReviewRequested`, and
// `respondToNavigationReview`) exist strictly for prototyping and figuring out
// the trust boundary across the four origin-control layers (user, enterprise
// policy, Chrome, and agent), gated behind disabled-by-default feature flags
// (`features::kAgents`, `features::kAgentsOriginGating`, and
// `extensions_features::kApiAgent`). They MUST undergo a dedicated security
// review prior to any feature flag flip or rollout.
//
// Trust boundary note: `getOriginSettings()` and `setOriginSettings()` are
// scoped strictly to the calling agent's own per-agent origin settings and can
// never read or modify global user settings (`chrome://settings/ai/agents`),
// enterprise policy, or Chrome-level navigation policy checks.
// ============================================================================

// Per-agent always-allowed and always-disallowed HTTP(S) origin lists owned by
// the calling agent.
dictionary AgentOriginSettings {
  // Canonical HTTP(S) origins this agent prefers to allow without invoking its
  // per-navigation self-critic (still subject to enterprise policy, global
  // user disallow settings, and Chrome's navigation policy checks).
  sequence<DOMString> alwaysAllowedOrigins;

  // Canonical HTTP(S) origins this agent disallows navigating to. Takes
  // precedence over <code>alwaysAllowedOrigins</code>.
  sequence<DOMString> alwaysDisallowedOrigins;
};

// An origin an agent task is allowed to navigate to, together with who granted
// permission.
dictionary AllowedOrigin {
  // Canonical serialized HTTP(S) origin (for example,
  // <code>"https://example.com"</code>).
  required DOMString origin;

  // Entity that granted permission for this origin.
  required OriginPermissionSource grantedBy;
};

// Decision returned by an agent's self-critic for a writeable-tab navigation
// review request.
enum NavigationReviewDecision {
  // Allow the navigation and grant its origin to the active task for the rest
  // of the task.
  // TODO(crbug.com/593046030): Evaluate whether to add a per-navigation allow
  // decision in addition to origin-scoped task grants.
  "allow",
  // Block and cancel the navigation.
  "deny",
  // Ask the user via Chrome's permission banner/prompt before allowing.
  "prompt"
};

// Details of a pending navigation in a writeable tab forwarded to the owning
// agent for self-critic review.
dictionary NavigationReviewRequest {
  // Opaque identifier to pass back to
  // <code>chrome.agent.respondToNavigationReview()</code>.
  required DOMString requestId;

  // Conversation owning the active task that has write access to the tab.
  required DOMString conversationId;

  // Browser tab ID of the navigating writeable tab.
  required long tabId;

  // Destination URL of the navigation or redirect.
  required DOMString url;

  // Last committed URL of the tab before this navigation, if any.
  DOMString sourceUrl;

  // Whether this review is for a server redirect rather than the initial
  // request.
  required boolean isRedirect;

  // Whether the navigation was initiated via a browser automation / extension
  // API such as BiDi or <code>chrome.tabs.update()</code>
  // (<code>true</code>) or by the page renderer (<code>false</code>).
  required boolean isApiInitiated;
};

// Result of <code>chrome.agent.queryTaskPermissions()</code>, partitioning the
// queried permissions into those that are already granted or can be granted
// without prompting and those that are not. All three lists in each
// <code>TaskPermissions</code> are always populated (possibly empty),
// deduplicated, in unspecified order, with origins canonicalized.
dictionary QueryTaskPermissionsResult {
  // Queried permissions that are already granted or can be granted without
  // prompting (including active task grants, persisted agent grants, implicit
  // tab authorizations, and auto-approved permissions). Callers must still
  // commit them via <code>startTask()</code> or
  // <code>setTaskPermissions()</code> before use.
  required TaskPermissions granted;

  // Queried permissions that are not currently granted and would require
  // prompting.
  required TaskPermissions notGranted;
};

// Represents a task to start within a conversation.
dictionary Task {
  // Display title of the task. Must be non-empty and at most 256 characters.
  // Must not contain control characters other than whitespace, which is
  // collapsed.
  required DOMString title;

  // Optional description of the task. Must be at most 256 characters. Must not
  // contain control characters other than whitespace, which is collapsed.
  DOMString description;

  // Initial permissions requested for the task. Defaults to empty permissions
  // when omitted.
  TaskPermissions permissions;
};

// Activity state override for a tab in an agent conversation's active task.
enum TabActivityState {
  // The agent is reading or viewing the tab. Requires read or write permission
  // on the tab.
  "reading",
  // The agent is actively working on (actuating) the tab. Requires write
  // permission on the tab.
  "working",
  // The agent's work on the tab is paused. Requires write permission on the
  // tab.
  "paused",
  // The agent needs human input or attention on the tab. Requires read or
  // write permission on the tab.
  "needs_human_input"
};

// Options when stopping an active task.
dictionary StopTaskOptions {
  // Tabs from the stopping task to mark as done until the user activates or
  // closes them (at most 100 entries). Each tab must belong to the stopping
  // task's <code>allowedReadTabs</code> or <code>allowedWriteTabs</code>.
  // Tabs that are already active are skipped.
  sequence<long> doneTabs;
};

// Associates a tab with its current activity state override for an active task.
dictionary TabState {
  // The ID of the tab. Must refer to a non-incognito tab in the regular profile
  // and be unique within the list.
  required long tabId;

  // Current activity state for the tab.
  required TabActivityState state;
};

// The kind of action the user took in the agent's menu in browser UI.
enum FlyoutActionType {
  // The user asked to start a new conversation.
  "new_conversation",
  // The user asked to start a conversation about the active tab.
  "chat_about_tab",
  // The user clicked a conversation.
  "open_conversation",
  // The user clicked a shortcut.
  "open_shortcut"
};

// An action the user took in the agent's menu in browser UI.
dictionary FlyoutAction {
  required FlyoutActionType type;

  // The ID of the clicked conversation or shortcut, for
  // <code>open_conversation</code> and <code>open_shortcut</code>.
  DOMString id;

  // The ID of the active tab of the window the menu was shown in, for
  // <code>chat_about_tab</code>. Unset if there is no such tab.
  long tabId;
};

// Presentation mode of an agent-owned pane (1 pane = 1 WebContents).
enum PaneMode {
  // Docked in a window's side panel and bound to one or more target tabs.
  "cobrowse",
  // Promoted to a normal browser tab in a tab strip.
  "tab",
  // Popped out into a floating always-on-top browser window.
  "pip",
  // Live WebContents kept off-screen, not attached to a side panel or tab strip.
  "hidden",
  // Terminal state emitted when a pane has closed or detached from management.
  "closed"
};

// Reason a pane's presentation state changed.
enum PaneChangeReason {
  // Triggered by a <code>chrome.agent</code> API call or agent unload.
  "api",
  // Triggered directly by the user (e.g. closing the side panel or tab).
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

  // Browser tab ID when <code>mode</code> is <code>tab</code>. Unset otherwise.
  long tabId;

  // Target tab IDs bound to this pane when <code>mode</code> is
  // <code>cobrowse</code>; empty otherwise.
  required sequence<long> targetTabs;

  // Optional conversation ID associated with this pane.
  DOMString conversationId;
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

// Options for <code>chrome.agent.createPane()</code>.
dictionary CreatePaneOptions {
  // URL to load. Must be on the agent's own extension origin (or a relative
  // extension path) or same-origin with the agent's declared website URL.
  required DOMString url;

  // Initial presentation mode. Defaults to <code>cobrowse</code>.
  PaneMode mode;

  // Target tab IDs to bind when <code>mode</code> is <code>cobrowse</code>
  // (at most 100 entries, all in the same normal browser window).
  sequence<long> targetTabs;

  // Target window ID when <code>mode</code> is <code>tab</code>. Defaults to
  // the last-focused normal browser window.
  long windowId;

  // Whether to focus the newly created tab when <code>mode</code> is
  // <code>tab</code>. Defaults to <code>true</code>.
  boolean active;

  // Optional initial bounds when <code>mode</code> is <code>pip</code>; ignored
  // for other modes.
  PaneBounds pipBounds;

  // Optional conversation ID to associate with the pane. Must match an
  // existing conversation of the calling agent.
  DOMString conversationId;
};

// Options for <code>chrome.agent.createPaneFromTab()</code>.
dictionary CreatePaneFromTabOptions {
  // Target tab IDs to bind the pane to in <code>cobrowse</code> mode
  // (non-empty, at most 100 entries, all in the same normal window, excluding
  // the source tab).
  required sequence<long> targetTabs;

  // Optional conversation ID to associate with the pane. Must match an
  // existing conversation of the calling agent.
  DOMString conversationId;
};

// Options for <code>chrome.agent.showAsTab()</code>.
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

// Options for <code>chrome.agent.showAsPip()</code>.
dictionary ShowAsPipOptions {
  // Optional bounds for the floating window. When omitted, creation uses
  // default side-panel-proportioned dimensions and updates preserve current
  // bounds.
  PaneBounds bounds;
};

// Filter for <code>chrome.agent.getPanes()</code>. Omitted fields match any
// value.
dictionary PaneFilter {
  PaneMode mode;
  DOMString conversationId;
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

callback OnFlyoutActionListener = undefined (FlyoutAction action);

interface OnFlyoutActionEvent : ExtensionEvent {
  static undefined addListener(OnFlyoutActionListener listener);
  static undefined removeListener(OnFlyoutActionListener listener);
  static boolean hasListener(OnFlyoutActionListener listener);
};

callback OnPanePresentationChangedListener = undefined (
    PanePresentationChange change);

interface OnPanePresentationChangedEvent : ExtensionEvent {
  static undefined addListener(OnPanePresentationChangedListener listener);
  static undefined removeListener(OnPanePresentationChangedListener listener);
  static boolean hasListener(OnPanePresentationChangedListener listener);
};

callback OnNavigationReviewRequestedListener = undefined (
    NavigationReviewRequest request);

interface OnNavigationReviewRequestedEvent : ExtensionEvent {
  static undefined addListener(OnNavigationReviewRequestedListener listener);
  static undefined removeListener(OnNavigationReviewRequestedListener listener);
  static boolean hasListener(OnNavigationReviewRequestedListener listener);
};

// Use the <code>chrome.agent</code> API to surface agent state in the browser
// UI.
interface Agent {
  // Replaces the calling agent's list of conversations.
  // |conversations|: The new list of conversations (at most 100 entries).
  // |Returns|: Resolves once the conversations have been updated.
  static Promise<undefined> setConversations(
      sequence<Conversation> conversations);

  // Updates fields of an existing conversation of the calling agent.
  // |id|: Identifies the conversation to update. Must be non-empty, at most
  // 256 characters, and match an existing conversation of the agent.
  // |update|: Fields to update on the conversation. Omitted fields are left
  // unchanged.
  // |Returns|: Resolves once the conversation has been updated.
  static Promise<undefined> updateConversation(DOMString id,
                                               ConversationUpdate update);

  // Replaces the calling agent's list of shortcuts.
  // |shortcuts|: The new list of shortcuts (at most 10 entries).
  // |Returns|: Resolves once the shortcuts have been updated.
  static Promise<undefined> setShortcuts(sequence<Shortcut> shortcuts);

  // Starts a task in an existing conversation of the calling agent. A
  // conversation can have at most one active task at a time.
  // |conversationId|: Identifies the conversation. Must be non-empty, at most
  // 256 characters, and match an existing conversation of the agent.
  // |task|: The task to start and its requested permissions.
  // |Returns|: Resolves once the task has been started.
  static Promise<undefined> startTask(DOMString conversationId, Task task);

  // Replaces the permissions of the active task in an existing conversation of
  // the calling agent.
  // |conversationId|: Identifies the conversation. Must be non-empty, at most
  // 256 characters, and match an existing conversation with an active task.
  // |permissions|: The new permissions for the active task. Omitted lists
  // default to empty sets.
  // |Returns|: Resolves once the task permissions have been updated.
  static Promise<undefined> setTaskPermissions(DOMString conversationId,
                                               TaskPermissions permissions);

  // Returns the calling agent's own per-agent origin settings (never global
  // user settings).
  // |Returns|: Resolves with the calling agent's canonicalized origin lists.
  // |PromiseValue|: settings
  static Promise<AgentOriginSettings> getOriginSettings();

  // Updates the calling agent's own per-agent origin settings. Omitted fields
  // are left unchanged; provided lists replace the corresponding stored list
  // for this agent only (never global user settings). Disallowed origins take
  // precedence over allowed origins. Rejects if any entry is not a valid
  // HTTP(S) origin or exceeds the list limit.
  // |settings|: The per-agent origin lists to update.
  // |Returns|: Resolves with the resulting canonicalized origin settings.
  // |PromiseValue|: settings
  static Promise<AgentOriginSettings> setOriginSettings(
      AgentOriginSettings settings);

  // Returns the list of origins the task in <code>conversationId</code> is
  // allowed to navigate to (combining enterprise policy, profile-wide user
  // always-allowed settings, task-scoped grants, and per-agent always-allowed
  // settings, minus any disallowed origins), along with who granted each
  // permission. While a task is active, returns live origins; after
  // <code>stopTask()</code>, returns the in-memory snapshot captured when the
  // most recent task stopped (retained for the browser session alongside
  // conversation state until a new task starts in the conversation).
  // TODO(crbug.com/593046030): Decide before launch whether this getter should
  // only return origins this task requested or was granted instead of exposing
  // the shared profile-wide always-allowed list across agents or revealing
  // global user/policy always-disallowed origins by filtering out per-agent
  // entries (and align prompt skipping in startTask/setTaskPermissions with
  // that decision).
  // |conversationId|: Identifies the conversation. Must be non-empty, at most
  // 256 characters, and match an existing conversation with an active or
  // previously stopped task.
  // |Returns|: Resolves with the allowed origins and their grant sources.
  // |PromiseValue|: origins
  static Promise<sequence<AllowedOrigin>> getTaskAllowedOrigins(
      DOMString conversationId);

  // Responds to a pending <code>onNavigationReviewRequested</code> event from
  // the agent's self-critic.
  // |requestId|: Opaque <code>requestId</code> from the review event.
  // |decision|: Whether to allow the navigation, deny it, or show Chrome's
  // permission prompt/banner.
  // |Returns|: Resolves once the decision has been accepted.
  static Promise<undefined> respondToNavigationReview(
      DOMString requestId,
      NavigationReviewDecision decision);

  // Queries which of <code>permissions</code> are already granted or can be
  // granted without prompting for <code>conversationId</code> (including active
  // task grants, persisted agent grants, implicit tab authorizations, and
  // auto-approved permissions) and which are not. Does not show a prompt, does
  // not mutate task or permission state, and does not require an active task.
  // Returns a point-in-time snapshot; user-paused write tabs are not reflected.
  // Write permission implies read permission, and tabs appearing in both
  // <code>allowedReadTabs</code> and <code>allowedWriteTabs</code> are
  // evaluated independently.
  // |conversationId|: Identifies the conversation. Must be non-empty, at most
  // 256 characters, and match an existing conversation of the agent.
  // |permissions|: The permissions to query. Omitted lists default to empty
  // sets.
  // |Returns|: Resolves with the queried permissions partitioned into
  // <code>granted</code> and <code>notGranted</code>.
  // |PromiseValue|: result
  static Promise<QueryTaskPermissionsResult> queryTaskPermissions(
      DOMString conversationId,
      TaskPermissions permissions);

  // Stops the active task in an existing conversation of the calling agent and
  // clears the active task's permissions (user-granted permissions remain
  // persisted in memory for future tasks).
  // |conversationId|: Identifies the conversation. Must be non-empty, at most
  // 256 characters, and match an existing conversation with an active task.
  // |options|: Optional stop-task options, such as tabs to mark as done.
  // |Returns|: Resolves once the task has been stopped.
  static Promise<undefined> stopTask(DOMString conversationId,
                                     optional StopTaskOptions options);

  // Replaces the per-tab activity overrides for the active task in an existing
  // conversation of the calling agent. <code>"working"</code> and
  // <code>"paused"</code> require write permission
  // (<code>allowedWriteTabs</code>); <code>"reading"</code> and
  // <code>"needs_human_input"</code> require read or write permission
  // (<code>allowedReadTabs</code> or <code>allowedWriteTabs</code>). Omitted
  // <code>allowedWriteTabs</code> default to <code>"working"</code>; omitted
  // <code>allowedReadTabs</code> stay idle.
  // |conversationId|: Identifies the conversation. Must be non-empty, at most
  // 256 characters, and match an existing conversation with an active task.
  // |tabStates|: The per-tab activity overrides (at most 100 entries).
  // |Returns|: Resolves once the tab states have been updated.
  static Promise<undefined> setTabStates(DOMString conversationId,
                                         sequence<TabState> tabStates);

  // Attaches a WebDriver BiDi session to an existing conversation of the
  // calling agent so the session's ACL requests are evaluated against that
  // conversation's active task. Each session can be attached at most once.
  // |sessionId|: Identifies the registered WebDriver BiDi session. Must be
  // non-empty and at most 256 characters.
  // |conversationId|: Identifies the conversation. Must be non-empty, at most
  // 256 characters, and match an existing conversation of the agent.
  // |Returns|: Resolves once the session has been attached.
  static Promise<undefined> attachSession(DOMString sessionId,
                                          DOMString conversationId);

  // Creates a new agent-owned pane (<code>WebContents</code>) in the requested
  // presentation mode. When <code>mode</code> is <code>cobrowse</code> and
  // <code>targetTabs</code> includes the active tab, Chrome moves keyboard
  // focus into the pane's document (storing focus without activating an
  // inactive window); pages should manage inner focus via standard
  // <code>autofocus</code> / <code>document.hasFocus()</code> and
  // <code>window</code> <code>focus</code> listeners.
  // |options|: Creation parameters, including URL and initial mode.
  // |Returns|: Resolves with the created pane's state.
  // |PromiseValue|: pane
  static Promise<PaneInfo> createPane(CreatePaneOptions options);

  // Claims an existing normal browser tab on the agent's extension or declared
  // origin as a managed co-browse pane docked beside
  // <code>options.targetTabs</code> without reloading its document. Moves
  // keyboard focus into the pane when <code>options.targetTabs</code> includes
  // the target window's active tab after <code>tabId</code> is detached
  // (storing focus without activating an inactive window).
  // |tabId|: Browser tab ID of the tab to claim.
  // |options|: Target tabs and optional conversation ID.
  // |Returns|: Resolves with the created pane's state.
  // |PromiseValue|: pane
  static Promise<PaneInfo> createPaneFromTab(long tabId,
                                             CreatePaneFromTabOptions options);

  // Replaces a pane's bound target tabs atomically. Passing an empty array
  // unbinds the pane into <code>hidden</code> mode while keeping its document
  // alive. When the target tabs include the target window's active tab after
  // any source-tab detach, Chrome shows and focuses the pane's document
  // (storing focus without activating an inactive window). Re-binding to the
  // same ordered, deduplicated tabs including the active tab also re-surfaces
  // and focuses without emitting <code>onPanePresentationChanged</code> unless
  // an animated user close is in progress (in which case the close completes),
  // while adding or removing only background tabs for a pane already displayed
  // on the active tab preserves focus.
  // |paneId|: Identifier of the pane to update.
  // |targetTabs|: Target tab IDs to bind (empty to hide; at most 100 entries,
  // all in the same normal browser window).
  // |Returns|: Resolves with the updated pane state.
  // |PromiseValue|: pane
  static Promise<PaneInfo> bindToTabs(DOMString paneId,
                                      sequence<long> targetTabs);

  // Promotes a <code>cobrowse</code>, <code>pip</code>, or <code>hidden</code>
  // pane to a normal browser tab without reloading its document, or
  // moves/focuses an existing <code>tab</code> pane.
  // |paneId|: Identifier of the pane to show as a tab.
  // |options|: Optional target window, activation, and tab strip index.
  // |Returns|: Resolves with the updated pane state.
  // |PromiseValue|: pane
  static Promise<PaneInfo> showAsTab(DOMString paneId,
                                     optional ShowAsTabOptions options);

  // Pops a <code>cobrowse</code>, <code>tab</code>, or <code>hidden</code>
  // pane out into a floating always-on-top browser window without reloading its
  // document, or focuses/resizes an existing <code>pip</code> pane.
  // |paneId|: Identifier of the pane to show in floating PiP mode.
  // |options|: Optional bounds for the floating window.
  // |Returns|: Resolves with the updated pane state.
  // |PromiseValue|: pane
  static Promise<PaneInfo> showAsPip(DOMString paneId,
                                     optional ShowAsPipOptions options);

  // Associates a pane owned by the calling agent with an existing
  // conversation, or clears its conversation association when
  // <code>conversationId</code> is omitted.
  // |paneId|: Identifier of the pane to update.
  // |conversationId|: Conversation ID matching an existing conversation of the
  // calling agent, or omitted to disassociate the pane.
  // |Returns|: Resolves with the updated pane state.
  // |PromiseValue|: pane
  static Promise<PaneInfo> setPaneConversation(
      DOMString paneId,
      optional DOMString conversationId);

  // Lists live panes owned by the calling agent matching <code>filter</code>.
  // |filter|: Optional filter criteria.
  // |Returns|: Resolves with matching panes in creation order.
  // |PromiseValue|: panes
  static Promise<sequence<PaneInfo>> getPanes(optional PaneFilter filter);

  // Returns the calling document's own pane info, or <code>null</code> when
  // called from a non-pane context (such as a service worker).
  // |Returns|: Resolves with the calling pane's state, or <code>null</code>.
  // |PromiseValue|: pane
  static Promise<PaneInfo?> getCurrentPane();

  // Closes a pane owned by the calling agent and destroys its WebContents (or
  // closes its hosted browser tab).
  // |paneId|: Identifier of the pane to close.
  // |Returns|: Resolves once the pane has been closed.
  static Promise<undefined> closePane(DOMString paneId);

  // Fired when the user takes an action in the calling agent's menu in
  // browser UI. Only the agent whose menu it is receives the event.
  static attribute OnFlyoutActionEvent onFlyoutAction;

  // Fired whenever a pane owned by the calling agent changes mode, tab
  // bindings, or window, or closes.
  static attribute OnPanePresentationChangedEvent onPanePresentationChanged;

  // Fired when a writeable tab in an active task attempts a navigation to an
  // unlisted origin after passing Chrome's navigation policy check, allowing
  // the agent's self-critic to allow, deny, or request a user prompt via
  // <code>chrome.agent.respondToNavigationReview()</code>.
  static attribute OnNavigationReviewRequestedEvent
      onNavigationReviewRequested;
};

partial interface Browser {
  static attribute Agent agent;
};
