// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview chrome://ttc-internals: a live view of the current (or last)
 * TTC session. Shows the connection status, the server session id and the
 * session's events.
 */

import {BrowserProxy} from './browser_proxy.js';
import {hasSession, markAllDirty, scheduleRender, setFrameCallback, state} from './state.js';
import type {Snapshot, State, TimelineEvent} from './ttc_debug.mojom-webui.js';
import {$, el, formatClock, logError} from './util.js';

// How many of the most recent events the Events list shows.
const MAX_LISTED_EVENTS = 400;
// How close to the bottom (in pixels) a list counts as scrolled to the end.
const AT_BOTTOM_SLACK_PX = 4;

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
  markAllDirty();
}

function setSnapshot(snapshot: Snapshot) {
  state.snapshot = snapshot;
  renderHeader();
  scheduleRender();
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
  // Only rebuild the lists whose content changed.
  const dirty = state.dirty;
  const added = newEvents.slice(state.events.length - first);
  for (const event of added) {
    state.events.push(event);
    dirty.events = true;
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
// Events

// Whether `container` is scrolled to the end, so that it should stay there
// when content is added.
function isAtBottom(container: HTMLElement): boolean {
  return container.scrollTop + container.clientHeight >=
      container.scrollHeight - AT_BOTTOM_SLACK_PX;
}

function renderEvents() {
  const container = $('events');
  // Follow new events only if the user hasn't scrolled up.
  const atBottom = isAtBottom(container);
  const lines = state.events;
  $('events-empty').hidden = lines.length > 0;
  container.hidden = lines.length === 0;
  container.replaceChildren(
      ...lines.slice(-MAX_LISTED_EVENTS)
          .map(
              event =>
                  el('div', {},
                     `${formatClock(event.tMs).padStart(8)}  ${
                         event.kind.padEnd(22)} ` +
                         `${event.label}`)));
  if (atBottom) {
    container.scrollTop = container.scrollHeight;
  }
}

// Rebuilds the lists whose content changed.
function renderDirtyLists() {
  const dirty = state.dirty;
  if (dirty.events) {
    dirty.events = false;
    renderEvents();
  }
}

// ---------------------------------------------------------------------------
// Main

function frame() {
  renderDirtyLists();
}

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

  setFrameCallback(frame);
  requestState();
}

main();
