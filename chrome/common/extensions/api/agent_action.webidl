// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Kind of action the user took on the agent's toolbar or tabstrip icon.
enum EntryPointActionType {
  // User clicked the agent icon when no flyout path is set.
  "click",
  // User triggered "New full-screen chat" (per user's left-click setting).
  "new_conversation",
  // User triggered "Chat about current tab" (per user's left-click setting).
  "chat_about_tab"
};

// Payload delivered to <code>onEntryPointAction</code>.
dictionary EntryPointAction {
  required EntryPointActionType type;

  // Browser window whose agent button was clicked.
  required long windowId;

  // Active tab ID for <code>chat_about_tab</code> (unset if none; implies
  // implicit user consent for the tab).
  long tabId;
};

// Semantic indicator type shared by toolbar icon badges and agent
// notifications.
enum IndicatorType {
  // The agent is actively working.
  "working",
  // The agent requires user attention or input.
  "needs_attention",
  // The agent finished a task or operation.
  "done",
  // The agent encountered an error.
  "error"
};

// Badge displayed on the calling agent's own toolbar/tabstrip icon.
dictionary BadgeState {
  required IndicatorType type;

  // Optional positive count (>= 1; rejects <= 0; ignored for "working").
  long count;

  // Optional tooltip suffix (max 256 chars).
  DOMString tooltip;
};

callback OnEntryPointActionListener = undefined (EntryPointAction action);

interface OnEntryPointActionEvent : ExtensionEvent {
  static undefined addListener(OnEntryPointActionListener listener);
  static undefined removeListener(OnEntryPointActionListener listener);
  static boolean hasListener(OnEntryPointActionListener listener);
};

// Use the <code>chrome.agent.action</code> API to control the calling agent's
// toolbar/tabstrip icon, flyout page, badge, and entry-point events.
[implemented_in="chrome/browser/extensions/api/agent/agent_action_api.h"]
interface Action {
  // Sets the extension-relative HTML path shown in the agent's flyout
  // (overrides <code>agent.default_flyout</code>). Passing <code>""</code>
  // disables the flyout so toolbar clicks fire
  // <code>onEntryPointAction</code>.
  // |path|: Extension-relative HTML resource path, or <code>""</code> to
  // disable the flyout.
  // |Returns|: Resolves once the flyout path has been updated.
  static Promise<undefined> setFlyout(DOMString path);

  // Sets the badge on the calling agent's toolbar/tabstrip icon.
  // |badge|: The badge state to display.
  // |Returns|: Resolves once the badge has been updated.
  static Promise<undefined> setBadge(BadgeState badge);

  // Clears the badge on the calling agent's toolbar/tabstrip icon.
  // |Returns|: Resolves once the badge has been cleared.
  static Promise<undefined> clearBadge();

  // Fired with a user gesture when the user triggers an entry-point action on
  // the calling agent's toolbar/tabstrip icon.
  static attribute OnEntryPointActionEvent onEntryPointAction;
};

partial interface Agent {
  static attribute Action action;
};

partial interface Browser {
  static attribute Agent agent;
};
