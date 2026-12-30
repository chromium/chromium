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

  // Fired when the user takes an action in the calling agent's menu in
  // browser UI. Only the agent whose menu it is receives the event.
  static attribute OnFlyoutActionEvent onFlyoutAction;

};

partial interface Browser {
  static attribute Agent agent;
};
