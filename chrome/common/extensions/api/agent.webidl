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

callback OnFlyoutActionListener = undefined (FlyoutAction action);

interface OnFlyoutActionEvent : ExtensionEvent {
  static undefined addListener(OnFlyoutActionListener listener);
  static undefined removeListener(OnFlyoutActionListener listener);
  static boolean hasListener(OnFlyoutActionListener listener);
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

  // Fired when the user takes an action in the calling agent's menu in
  // browser UI. Only the agent whose menu it is receives the event.
  static attribute OnFlyoutActionEvent onFlyoutAction;

};

partial interface Browser {
  static attribute Agent agent;
};
