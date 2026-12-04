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
import type {Snapshot, State, TimelineEvent} from './ttc_debug.mojom-webui.js';

// ---------------------------------------------------------------------------
// State updates

// Asks the browser for the full state, unless a request is already pending.
// The reply arrives as onState(), ordered with onUpdate().
function requestState() {
  if (state.awaitingState) {
    return;
  }
  state.awaitingState = true;
  BrowserProxy.getInstance().handler.requestState();
}

function onState({snapshot, events}: State) {
  state.awaitingState = false;
  state.events = events;
  setSnapshot(snapshot);
}

function setSnapshot(snapshot: Snapshot) {
  state.snapshot = snapshot;
}

function onUpdate(
    snapshot: Snapshot, firstEventIndex: bigint, newEvents: TimelineEvent[]) {
  // The pending OnState() already includes this update.
  if (state.awaitingState) {
    return;
  }
  // Events may overlap with what OnState() had; skip those. A gap means
  // updates were missed, so start over.
  const first = Number(firstEventIndex);
  if (first > state.events.length) {
    requestState();
    return;
  }
  const added = newEvents.slice(state.events.length - first);
  for (const event of added) {
    state.events.push(event);
  }
  setSnapshot(snapshot);
}

// ---------------------------------------------------------------------------
// Main

function main() {
  const proxy = BrowserProxy.getInstance();
  proxy.callbackRouter.onState.addListener(onState);
  proxy.callbackRouter.onUpdate.addListener(onUpdate);
  proxy.callbackRouter.onSessionChanged.addListener(() => {
    // If a request is already pending, its reply comes after this message, so
    // it has the new session.
    requestState();
  });

  requestState();
}

main();
