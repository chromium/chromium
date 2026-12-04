// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview chrome://ttc-internals: a live view of the current (or last)
 * TTC session. Shows the connection status and the server session id.
 */

import {BrowserProxy} from './browser_proxy.js';
import {hasSession, state} from './state.js';
import type {Snapshot, State, TimelineEvent} from './ttc_debug.mojom-webui.js';
import {$, logError} from './util.js';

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
  renderHeader();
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
// Header

function renderHeader() {
  const snapshot = state.snapshot;
  const session = hasSession();
  $('empty-state').hidden = session;

  const chip = $('transport-chip');
  if (!state.connected) {
    chip.className = 'chip error';
    chip.textContent = 'Disconnected from browser';
  } else if (!snapshot || !session) {
    chip.className = 'chip idle';
    chip.textContent = 'No session';
  } else if (snapshot.ended) {
    chip.className = 'chip idle';
    chip.textContent = 'Session ended';
  } else if (snapshot.transportConnected) {
    chip.className = 'chip ok';
    chip.textContent = 'Connected';
  } else {
    chip.className = 'chip error';
    chip.textContent = 'Transport disconnected';
  }

  const sessionId = snapshot && session ? snapshot.serverSessionId : '';
  $('session-id').textContent = sessionId ? `server session ${sessionId}` : '';
  $('copy-session-id').hidden = !sessionId;
}

// ---------------------------------------------------------------------------
// Main

function main() {
  const proxy = BrowserProxy.getInstance();
  state.connected = true;
  proxy.handler.onConnectionError.addListener(() => {
    state.connected = false;
    renderHeader();
  });
  proxy.callbackRouter.onState.addListener(onState);
  proxy.callbackRouter.onUpdate.addListener(onUpdate);
  proxy.callbackRouter.onSessionChanged.addListener(() => {
    // If a request is already pending, its reply comes after this message, so
    // it has the new session.
    requestState();
  });

  $('copy-session-id').addEventListener('click', () => {
    if (state.snapshot) {
      navigator.clipboard.writeText(state.snapshot.serverSessionId)
          .catch(logError);
    }
  });

  requestState();
}

main();
