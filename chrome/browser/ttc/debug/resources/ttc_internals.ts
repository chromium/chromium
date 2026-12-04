// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview chrome://ttc-internals: a live view of the current (or last)
 * TTC session. The page gets the session's data from the browser, but doesn't
 * show it yet.
 */

import {BrowserProxy} from './browser_proxy.js';
import {state} from './state.js';
import type {Snapshot, State} from './ttc_debug.mojom-webui.js';

// ---------------------------------------------------------------------------
// State updates

// Asks the browser for the full state. The reply arrives as onState().
function requestState() {
  BrowserProxy.getInstance().handler.requestState();
}

function onState({snapshot, events}: State) {
  state.events = events;
  setSnapshot(snapshot);
}

function setSnapshot(snapshot: Snapshot) {
  state.snapshot = snapshot;
}

// ---------------------------------------------------------------------------
// Main

function main() {
  const proxy = BrowserProxy.getInstance();
  proxy.callbackRouter.onState.addListener(onState);

  requestState();
}

main();
