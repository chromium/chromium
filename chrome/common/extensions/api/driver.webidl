// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

[ExternalExtensionType="runtime.Port"]
typedef object RuntimePort;

// Use the <code>chrome.driver</code> API to automate the browser with the
// <a href="https://w3c.github.io/webdriver-bidi/">WebDriver BiDi</a> protocol.
interface Driver {
  // Creates a new WebDriver BiDi connection and returns a $(ref:runtime.Port)
  // for sending and receiving JSON-serialized WebDriver BiDi messages. Each
  // extension may hold up to 16 concurrent connections (including starting
  // ones). Messages posted while starting are queued up to 1,024 messages or
  // 16 MiB total; individual messages are capped at 16 MiB outgoing and 64 MiB
  // incoming. Exceeding any limit disconnects the port with an error.
  // |Returns|: A port connected to a new WebDriver BiDi remote end. The port's
  // $(ref:runtime.Port.onDisconnect onDisconnect) event is fired when the
  // browser closes the connection, for example after <code>session.end</code>,
  // on setup failure, or on error.
  [nocompile] static RuntimePort connect();

  // Resolves a tab ID to the WebDriver BiDi ID of the top-level navigable in
  // that tab.
  // |tabId|: The ID of the tab.
  // |Returns|: Resolves with the ID of the top-level navigable in the tab.
  // |PromiseValue|: navigableId: The WebDriver BiDi navigable ID.
  static Promise<DOMString> getNavigableId(long tabId);

  // Resolves a WebDriver BiDi navigable ID to the ID of the tab that contains
  // the navigable.
  // |navigableId|: The WebDriver BiDi navigable ID.
  // |Returns|: Resolves with the ID of the tab that contains the navigable.
  // |PromiseValue|: tabId: The ID of the containing tab.
  static Promise<long> getTabId(DOMString navigableId);
};

partial interface Browser {
  static attribute Driver driver;
};
