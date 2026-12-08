// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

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

// Use the <code>chrome.agent</code> API to surface agent state in the browser
// UI.
interface Agent {
  // Replaces the calling agent's list of conversations.
  // |conversations|: The new list of conversations (at most 100 entries).
  // |Returns|: Resolves once the conversations have been updated.
  static Promise<undefined> setConversations(
      sequence<Conversation> conversations);

  // Replaces the calling agent's list of shortcuts.
  // |shortcuts|: The new list of shortcuts (at most 10 entries).
  // |Returns|: Resolves once the shortcuts have been updated.
  static Promise<undefined> setShortcuts(sequence<Shortcut> shortcuts);
};

partial interface Browser {
  static attribute Agent agent;
};
