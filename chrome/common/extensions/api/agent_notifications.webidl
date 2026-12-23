// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

[ExternalExtensionType="agent.action.IndicatorType"]
typedef object AgentActionIndicatorType;

// Content payload for <code>chrome.agent.notifications.deliver()</code>.
dictionary NotificationContent {
  // Optional agent-chosen ID to upsert/replace an existing notification in
  // place (mints a unique ID when omitted).
  DOMString id;

  // Display title (non-empty, max 256 chars).
  required DOMString title;

  // Optional secondary body text (max 256 chars).
  DOMString body;

  // Optional semantic indicator icon.
  AgentActionIndicatorType type;

  // At most one of <code>targetTabId</code> or <code>targetPaneId</code> may
  // be set (setting both rejects). <code>targetTabId</code> must refer to a
  // tab the calling agent is permitted to access (an active task's permitted
  // tab, a recently stopped task's done tab, or the agent's own headless or
  // pane tab); missing, unpermitted, incognito, privileged, and other agents'
  // headless tabs all fail with a uniform "not found" error so delivery and
  // focus-based dismissal cannot probe arbitrary tabs. When <code>type</code>
  // is <code>"done"</code>, delivery is suppressed if the target is currently
  // visible in the focused window and auto-dismissed upon focus.
  long targetTabId;
  DOMString targetPaneId;
};

// Active delivered notification returned by
// <code>chrome.agent.notifications.getDelivered()</code>.
dictionary DeliveredNotification {
  required DOMString id;
  required double timestamp;
  required NotificationContent content;
};

callback OnNotificationClickedListener = undefined (DOMString id);

interface OnNotificationClickedEvent : ExtensionEvent {
  static undefined addListener(OnNotificationClickedListener listener);
  static undefined removeListener(OnNotificationClickedListener listener);
  static boolean hasListener(OnNotificationClickedListener listener);
};

callback OnNotificationDismissedListener = undefined (DOMString id,
                                                      boolean byUser);

interface OnNotificationDismissedEvent : ExtensionEvent {
  static undefined addListener(OnNotificationDismissedListener listener);
  static undefined removeListener(OnNotificationDismissedListener listener);
  static boolean hasListener(OnNotificationDismissedListener listener);
};

// Use the <code>chrome.agent.notifications</code> API to deliver and manage
// user-facing notifications for the calling agent.
[implemented_in="chrome/browser/extensions/api/agent/agent_notifications_api.h"]
interface Notifications {
  // Delivers or replaces a notification (max 50 active per agent).
  // |content|: Notification content to deliver.
  // |Returns|: Resolves with the assigned notification ID.
  // |PromiseValue|: id
  static Promise<DOMString> deliver(NotificationContent content);

  // Returns all currently active delivered notifications for the calling agent.
  // |Returns|: Resolves with the active delivered notifications.
  // |PromiseValue|: notifications
  static Promise<sequence<DeliveredNotification>> getDelivered();

  // Removes the specified notification IDs, or all active delivered
  // notifications for the calling agent when omitted.
  // |ids|: Optional list of notification IDs to remove.
  // |Returns|: Resolves once the notifications have been removed.
  static Promise<undefined> removeDelivered(optional sequence<DOMString> ids);

  // Fired with a user gesture when the user clicks a delivered notification.
  static attribute OnNotificationClickedEvent onClicked;

  // Fired when a notification is dismissed by the user or auto-cleared on
  // tab/pane focus.
  static attribute OnNotificationDismissedEvent onDismissed;
};

partial interface Agent {
  static attribute Notifications notifications;
};

partial interface Browser {
  static attribute Agent agent;
};
