// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Task capabilities for normal (tab-strip) browser tabs and top-level origins.
dictionary TaskPermissions {
  // Normal (tab-strip) non-incognito tab IDs the agent may read (max 100).
  // Rejects headless tab IDs.
  sequence<long> allowedReadTabs;

  // Normal (tab-strip) non-incognito tab IDs the agent may actuate (max 100).
  // Rejects headless tab IDs.
  sequence<long> allowedWriteTabs;

  // HTTP or HTTPS origins to fast-path for primary main-frame navigations and
  // redirects only on both normal writeable tabs and headless tabs owned by
  // this task (max 100; subframes are not gated). Purely a performance
  // optimization (never prompts).
  sequence<DOMString> allowedOrigins;
};

// Additive/subtractive delta for
// <code>chrome.agent.tasks.setTaskPermissions()</code>.
dictionary TaskPermissionsDelta {
  TaskPermissions add;
  TaskPermissions remove;
};

// Task metadata and initial capability sandbox passed to
// <code>chrome.agent.tasks.startTask()</code>.
dictionary Task {
  // Display title of the task (non-empty, max 256 chars).
  required DOMString title;

  // Optional description of the task (max 256 chars).
  DOMString description;

  // Initial permissions requested for the task. Defaults to empty when omitted.
  TaskPermissions permissions;
};

// ============================================================================
// PROTOTYPE ONLY -- SECURITY REVIEW REQUIRED BEFORE ANY FEATURE FLAG FLIP
//
// The navigation-review and task-origin APIs (`getTaskPermissions`, `getTasks`,
// `onTaskPermissionsChanged`, `onNavigationReviewRequested`, and
// `respondToNavigationReview`) exist
// strictly for prototyping and figuring out the trust boundary across the four
// origin-control layers (user, enterprise policy, Chrome, and agent), gated
// behind disabled-by-default feature flags (`features::kAgents`,
// `features::kAgentsOriginGating`, and `extensions_features::kApiAgent`). They
// MUST undergo a dedicated security review prior to any feature flag flip or
// rollout.
// ============================================================================

// Effective granted task capabilities. <code>allowedOrigins</code> lists only
// origins allowed by both this task and user/enterprise policy (and not
// disallowed).
dictionary GrantedTaskPermissions {
  required sequence<long> allowedReadTabs;
  required sequence<long> allowedWriteTabs;
  required sequence<DOMString> allowedOrigins;
};

// Partitions requested task capabilities into granted vs. withheld.
// TODO(crbug.com/593046030): Confirm before launch whether single-origin
// probing via `startTask({permissions: {allowedOrigins: [x]}})` (which reveals
// whether `x` is on the user or enterprise always-allowed list by placing `x`
// in `granted` vs. `notGranted`) is acceptable given `queryTaskPermissions()`.
dictionary TaskPermissionsResult {
  required GrantedTaskPermissions granted;
  required TaskPermissions notGranted;
};

// Coarse non-oracle preflight state returned by
// <code>chrome.agent.tasks.queryTaskPermissions()</code>.
enum PermissionQueryState {
  // Already granted for this task.
  "granted",
  // Not yet granted; requesting may succeed or prompt via Chrome.
  "needs_chrome_grant",
  // Unavailable or denied by policy, user blocklist, or tab eligibility
  // (also returned for nonexistent, incognito, privileged, and other agents'
  // headless tab IDs so extensions cannot probe tab existence).
  "blocked"
};

dictionary TabPermissionStatus {
  required long tabId;
  required PermissionQueryState state;
};

dictionary OriginPermissionStatus {
  required DOMString origin;
  required PermissionQueryState state;
};

dictionary QueryTaskPermissionsResult {
  required sequence<TabPermissionStatus> readTabs;
  required sequence<TabPermissionStatus> writeTabs;
  required sequence<OriginPermissionStatus> origins;
};

// Outcome of a <code>chrome.agent.tasks.startTask()</code> request.
enum StartTaskStatus {
  // Task started successfully.
  "started",
  // User declined the initial permission prompt.
  "denied_by_user",
  // Disallowed by enterprise policy or browser restrictions.
  "denied_by_policy",
  // Another active task already uses the requested <code>taskId</code>.
  "already_active"
};

dictionary StartTaskResult {
  required StartTaskStatus status;
  TaskPermissionsResult permissions;
};

dictionary TaskInfo {
  required DOMString taskId;
  required DOMString title;
  DOMString description;
  required GrantedTaskPermissions permissions;
};

// Reason an active task was stopped by user action or policy.
enum TaskStopReason {
  // User explicitly stopped the task from browser UI.
  "user_stopped",
  // Enterprise policy or settings revoked agent access.
  "policy_revoked"
};

dictionary TaskStoppedEvent {
  required DOMString taskId;
  required TaskStopReason reason;
};

// Reason a task's effective permissions or pause state changed.
enum TaskPermissionsChangeReason {
  // User paused actuation on one or more writeable tabs.
  "user_paused",
  // User resumed actuation on previously paused tabs.
  "user_resumed",
  // User revoked read or write access to one or more tabs.
  "user_revoked",
  // Enterprise policy or user origin settings changed.
  "policy_changed",
  // A permitted tab was closed.
  "tab_closed"
};

dictionary TaskPermissionsChange {
  required DOMString taskId;
  required TaskPermissionsChangeReason reason;
  required GrantedTaskPermissions permissions;
  // Subset of <code>permissions.allowedWriteTabs</code> currently paused by
  // the user.
  required sequence<long> pausedWriteTabs;
};

// Per-tab strip activity indicator state.
enum TabActivityState {
  // Clears the tab activity indicator.
  "idle",
  // Agent is reading content from the tab.
  "reading",
  // Agent is actively actuating the tab.
  "working",
  // Actuation on the tab is paused.
  "paused",
  // Tab requires user attention or intervention.
  "needs_attention",
  // Agent finished work on the tab.
  "done"
};

dictionary TabState {
  // Normal (tab-strip) tab ID; rejects headless tab IDs (unpermitted tab IDs
  // are accepted only for "done" and "idle").
  required long tabId;
  required TabActivityState state;
};

// Self-critic decision returned to
// <code>chrome.agent.tasks.respondToNavigationReview()</code>. Chrome decides
// whether to block or prompt for its own boundaries; agents that want
// additional user confirmation handle it in their own UI.
enum NavigationReviewDecision {
  // Allow the navigation and grant its origin to the active task for the rest
  // of the task.
  // TODO(crbug.com/593046030): Evaluate whether to add a per-navigation allow
  // decision in addition to origin-scoped task grants.
  "allow",
  // Block and cancel the navigation.
  "deny"
};

// Source that initiated a reviewed primary main-frame navigation.
enum NavigationInitiator {
  // Initiated programmatically by the agent via WebDriver BiDi.
  "agent",
  // Initiated by page script, meta refresh, or automated redirect.
  "page",
  // Initiated directly by the user (for example, omnibox navigation, reload,
  // or clicking a link while the tab is unlocked). Not emitted yet; unlocked
  // user link clicks are currently reported as <code>"page"</code>
  // (TODO(crbug.com/593046030)).
  "user"
};

// Primary main-frame navigation review request (subframe navigations are not
// gated or dispatched).
dictionary NavigationReviewRequest {
  required DOMString requestId;
  required DOMString taskId;
  // Normal or headless tab ID of the navigating writeable tab.
  required long tabId;
  required DOMString url;
  DOMString sourceUrl;
  required boolean isRedirect;
  required NavigationInitiator initiator;
};

callback OnTaskStoppedListener = undefined (TaskStoppedEvent event);

interface OnTaskStoppedEvent : ExtensionEvent {
  static undefined addListener(OnTaskStoppedListener listener);
  static undefined removeListener(OnTaskStoppedListener listener);
  static boolean hasListener(OnTaskStoppedListener listener);
};

callback OnTaskPermissionsChangedListener = undefined (
    TaskPermissionsChange change);

interface OnTaskPermissionsChangedEvent : ExtensionEvent {
  static undefined addListener(OnTaskPermissionsChangedListener listener);
  static undefined removeListener(OnTaskPermissionsChangedListener listener);
  static boolean hasListener(OnTaskPermissionsChangedListener listener);
};

callback OnNavigationReviewRequestedListener = undefined (
    NavigationReviewRequest request);

interface OnNavigationReviewRequestedEvent : ExtensionEvent {
  static undefined addListener(OnNavigationReviewRequestedListener listener);
  static undefined removeListener(OnNavigationReviewRequestedListener listener);
  static boolean hasListener(OnNavigationReviewRequestedListener listener);
};

// Use the <code>chrome.agent.tasks</code> API to manage task lifecycle,
// capability sandboxing, BiDi session attachment, per-tab indicators,
// write-tab input locking, and main-frame navigation review.
[implemented_in="chrome/browser/extensions/api/agent/agent_tasks_api.h"]
interface Tasks {
  // Starts a task identified by <code>taskId</code> with an initial capability
  // sandbox.
  // |taskId|: Agent-chosen task identifier.
  // |task|: Task metadata and initial permissions.
  // |Returns|: Resolves with start status and effective permissions.
  // |PromiseValue|: result
  static Promise<StartTaskResult> startTask(DOMString taskId, Task task);

  // Applies an additive/subtractive delta to an active task's capabilities.
  // |taskId|: Active task identifier.
  // |delta|: Permissions to add or remove.
  // |Returns|: Resolves with effective granted vs. withheld capabilities.
  // |PromiseValue|: result
  static Promise<TaskPermissionsResult> setTaskPermissions(
      DOMString taskId,
      TaskPermissionsDelta delta);

  // Prompt-free preflight check returning coarse states without leaking policy
  // or existence details.
  // |taskId|: Task identifier.
  // |permissions|: Capabilities to query.
  // |Returns|: Resolves with coarse per-tab and per-origin query states.
  // |PromiseValue|: result
  static Promise<QueryTaskPermissionsResult> queryTaskPermissions(
      DOMString taskId,
      TaskPermissions permissions);

  // Returns the active task's effective granted capabilities (only origins
  // allowed by both the task and user/enterprise policy, and not disallowed).
  // Rejects if no active task with <code>taskId</code> exists.
  // |taskId|: Active task identifier.
  // |Returns|: Resolves with granted capabilities.
  // |PromiseValue|: permissions
  static Promise<GrantedTaskPermissions> getTaskPermissions(DOMString taskId);

  // Returns all currently active tasks owned by the calling agent.
  // |Returns|: Resolves with active tasks.
  // |PromiseValue|: tasks
  static Promise<sequence<TaskInfo>> getTasks();

  // Stops the active task, detaches its BiDi sessions, closes its headless
  // tabs, and clears pane task links.
  // |taskId|: Active task identifier.
  // |Returns|: Resolves once the task has stopped.
  static Promise<undefined> stopTask(DOMString taskId);

  // Attaches a WebDriver BiDi session to an active task. Multiple sessions may
  // attach to the same task (N:1); each session attaches to at most one task.
  // |sessionId|: BiDi session ID.
  // |taskId|: Active task identifier.
  // |Returns|: Resolves once attached.
  static Promise<undefined> attachSession(DOMString sessionId,
                                          DOMString taskId);

  // Atomically applies a partial update to per-tab strip indicators for normal
  // browser tabs. Omitted tabs are unchanged. <code>"working"</code> and
  // <code>"paused"</code> require active write access; <code>"reading"</code>
  // and <code>"needs_attention"</code> require active read access;
  // <code>"done"</code> and <code>"idle"</code> apply to any normal tab.
  // <code>"idle"</code> clears explicit overrides (active write tabs revert to
  // <code>"working"</code>) and any <code>"done"</code> indicator.
  // <code>"done"</code> is not suppressed or auto-cleared on tab or window
  // focus — extensions clear it via <code>"idle"</code> (e.g. from
  // <code>chrome.tabs.onActivated</code> /
  // <code>chrome.windows.onFocusChanged</code>), and active states keep higher
  // visual priority.
  // |tabStates|: Per-tab states (max 100 entries; no duplicate tab IDs).
  // |Returns|: Resolves once updated.
  static Promise<undefined> setTabStates(sequence<TabState> tabStates);

  // Toggles Chrome's user-input-blocking actuation scrim on a normal writeable
  // tab while retaining write permission.
  // |taskId|: Active task identifier.
  // |tabId|: Normal tab ID in the task's <code>allowedWriteTabs</code>.
  // |locked|: Whether user input should be locked by Chrome's actuation scrim.
  // |Returns|: Resolves once updated.
  static Promise<undefined> setTabInputLocked(DOMString taskId,
                                              long tabId,
                                              boolean locked);

  // Responds to a pending primary main-frame navigation review.
  // |requestId|: Opaque identifier from
  // <code>onNavigationReviewRequested</code>.
  // |decision|: Review decision.
  // |Returns|: Resolves once accepted.
  static Promise<undefined> respondToNavigationReview(
      DOMString requestId,
      NavigationReviewDecision decision);

  // Fired when an active task is stopped by user action or policy (not via
  // stopTask()).
  static attribute OnTaskStoppedEvent onTaskStopped;

  // Fired when a task's effective permissions or user-paused write tabs change.
  static attribute OnTaskPermissionsChangedEvent onTaskPermissionsChanged;

  // Fired for reviewable primary main-frame navigations and redirects to
  // unlisted origins (subframe navigations are not dispatched).
  static attribute OnNavigationReviewRequestedEvent onNavigationReviewRequested;
};

partial interface Agent {
  static attribute Tasks tasks;
};

partial interface Browser {
  static attribute Agent agent;
};
