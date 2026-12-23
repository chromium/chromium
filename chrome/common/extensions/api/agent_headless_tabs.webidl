// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Reason a headless tab left headless management.
enum HeadlessTabRemoveReason {
  // The headless tab was closed and destroyed (for example, via
  // <code>close()</code>, <code>stopTask()</code>, or permission revocation).
  "closed",
  // The headless tab was promoted to a normal tab via
  // <code>chrome.agent.headlessTabs.toTab()</code> while retaining write
  // permission in the active task.
  "promoted"
};

// Metadata for a task-scoped, always-muted background headless tab owned by
// the calling agent.
dictionary HeadlessTab {
  // Unique integer ID (collision-free with chrome.tabs; preserved across
  // adoptFromTab() and toTab(), invisible to chrome.tabs.* while headless).
  required long id;

  // WebDriver BiDi top-level browsing context ID. Stable across navigations,
  // adoptFromTab(), and toTab().
  required DOMString navigableId;

  // Active task owning this headless tab.
  required DOMString taskId;

  required DOMString url;
  required DOMString title;
  DOMString favIconUrl;
};

// Options for <code>chrome.agent.headlessTabs.toTab()</code>.
dictionary PromoteToTabOptions {
  // Target normal regular-profile window (rejects incognito, app, popup).
  long windowId;
  long index;
  // Default false. Setting true requires a user gesture.
  boolean active;
  // Default false. Setting true requires a user gesture.
  boolean unmute;
};

// Result of <code>chrome.agent.headlessTabs.toTab()</code>.
dictionary PromotedTabInfo {
  // Real chrome.tabs tab ID (same numeric value as the headless tab ID).
  required long tabId;
  // Browser window hosting the promoted tab.
  required long windowId;
};

callback OnHeadlessTabCreatedListener = undefined (HeadlessTab tab);

interface OnHeadlessTabCreatedEvent : ExtensionEvent {
  static undefined addListener(OnHeadlessTabCreatedListener listener);
  static undefined removeListener(OnHeadlessTabCreatedListener listener);
  static boolean hasListener(OnHeadlessTabCreatedListener listener);
};

callback OnHeadlessTabUpdatedListener = undefined (long headlessTabId,
                                                   HeadlessTab tab);

interface OnHeadlessTabUpdatedEvent : ExtensionEvent {
  static undefined addListener(OnHeadlessTabUpdatedListener listener);
  static undefined removeListener(OnHeadlessTabUpdatedListener listener);
  static boolean hasListener(OnHeadlessTabUpdatedListener listener);
};

callback OnHeadlessTabRemovedListener = undefined (
    long headlessTabId,
    HeadlessTabRemoveReason reason);

interface OnHeadlessTabRemovedEvent : ExtensionEvent {
  static undefined addListener(OnHeadlessTabRemovedListener listener);
  static undefined removeListener(OnHeadlessTabRemovedListener listener);
  static boolean hasListener(OnHeadlessTabRemovedListener listener);
};

// Use the <code>chrome.agent.headlessTabs</code> API to create and manage
// task-scoped, always-muted background headless tabs isolated from
// <code>chrome.tabs</code>.
[implemented_in="chrome/browser/extensions/api/agent/agent_headless_tabs_api.h"]
interface HeadlessTabs {
  // Creates an always-muted headless tab owned by the active task
  // <code>taskId</code>, opened to <code>"about:blank"</code> so the agent can
  // subscribe and navigate via WebDriver BiDi without racing initial events.
  // |taskId|: Active task that will own the headless tab.
  // |Returns|: Resolves with the created headless tab metadata.
  // |PromiseValue|: tab
  static Promise<HeadlessTab> create(DOMString taskId);

  // Closes and destroys a headless tab. Use <code>toTab()</code> to return a
  // headless tab to the tab strip instead.
  // |headlessTabId|: ID of the headless tab to close.
  // |Returns|: Resolves once closed.
  static Promise<undefined> close(long headlessTabId);

  // Moves an existing normal tab (with active write permission in
  // <code>taskId</code>) into always-muted headless ownership without
  // reloading.
  // |taskId|: Active task holding write permission on <code>tabId</code>.
  // |tabId|: Normal browser tab ID to adopt.
  // |Returns|: Resolves with the adopted headless tab metadata.
  // |PromiseValue|: tab
  static Promise<HeadlessTab> adoptFromTab(DOMString taskId, long tabId);

  // Promotes a headless tab into a normal browser tab without reloading.
  // |headlessTabId|: ID of the headless tab to promote.
  // |options|: Optional target window, index, activation, and unmute flags.
  // |Returns|: Resolves with the promoted tab and hosting window IDs.
  // |PromiseValue|: info
  static Promise<PromotedTabInfo> toTab(long headlessTabId,
                                        optional PromoteToTabOptions options);

  // Returns metadata for a headless tab owned by the calling agent.
  // |headlessTabId|: ID of the headless tab to inspect.
  // |Returns|: Resolves with the headless tab metadata.
  // |PromiseValue|: tab
  static Promise<HeadlessTab> get(long headlessTabId);

  // Lists headless tabs owned by the calling agent, optionally filtered by
  // <code>taskId</code>.
  // |taskId|: Optional task ID filter.
  // |Returns|: Resolves with matching headless tabs.
  // |PromiseValue|: tabs
  static Promise<sequence<HeadlessTab>> query(optional DOMString taskId);

  // Fired when a new headless tab is created for the calling agent (including
  // sibling headless tabs spawned via <code>window.open()</code> or
  // <code>target="_blank"</code>).
  static attribute OnHeadlessTabCreatedEvent onCreated;

  // Fired when a headless tab owned by the calling agent updates its URL,
  // title, or favicon.
  static attribute OnHeadlessTabUpdatedEvent onUpdated;

  // Fired when a headless tab owned by the calling agent is closed or promoted
  // to a normal browser tab.
  static attribute OnHeadlessTabRemovedEvent onRemoved;
};

partial interface Agent {
  static attribute HeadlessTabs headlessTabs;
};

partial interface Browser {
  static attribute Agent agent;
};
