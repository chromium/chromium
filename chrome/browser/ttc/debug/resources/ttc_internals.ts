// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview chrome://ttc-internals: a live view of the current (or last)
 * TTC session. Shows the connection status, pipeline health, counters and the
 * session's events.
 */

import {BrowserProxy} from './browser_proxy.js';
import {hasSession, markAllDirty, scheduleRender, sessionNowMs, setFrameCallback, state} from './state.js';
import {Health} from './ttc_debug.mojom-webui.js';
import type {Issue, Snapshot, State, TimelineEvent} from './ttc_debug.mojom-webui.js';
import {$, download, el, formatClock, logError, num} from './util.js';

const HEALTH: Record<Health, string> = {
  [Health.kIdle]: 'idle',
  [Health.kOk]: 'ok',
  [Health.kWarning]: 'warning',
  [Health.kError]: 'error',
};
// Events too frequent or too detailed for the Events list: the record's
// frequent events, and actor journal entries.
const VERBOSE_KINDS =
    new Set(['mic_level', 'output_level', 'chunk_sent', 'playback', 'actor']);
// Events that mean something went wrong or data was lost. Error problems
// (`issue` events labelled "error: ...") are highlighted too.
const ERROR_KINDS = new Set([
  'error',
  'frame_dropped',
  'no_response_suspected',
  'items_truncated',
  'audio_cap_reached',
]);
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

function onState({snapshot, events, issues}: State) {
  state.awaitingState = false;
  state.events = events;
  state.issues = new Map(issues.map(issue => [issue.id, issue]));
  setSnapshot(snapshot);
  markAllDirty();
}

// Whether the Events list shows `event`.
function isListedEvent(event: TimelineEvent, showFrames: boolean): boolean {
  return !VERBOSE_KINDS.has(event.kind) &&
      (showFrames || event.kind !== 'server_frame');
}

function setSnapshot(snapshot: Snapshot) {
  state.snapshot = snapshot;
  state.snapshotReceivedAt = performance.now();
  renderHeader();
  renderPipeline();
  scheduleRender();
}

function onUpdate(
    snapshot: Snapshot, firstEventIndex: bigint, newEvents: TimelineEvent[],
    changedIssues: Issue[]) {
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
  const showFrames = $<HTMLInputElement>('show-frames').checked;
  const added = newEvents.slice(state.events.length - first);
  for (const event of added) {
    state.events.push(event);
    if (isListedEvent(event, showFrames)) {
      dirty.events = true;
    }
  }
  for (const issue of changedIssues) {
    state.issues.set(issue.id, issue);
  }
  setSnapshot(snapshot);
}

// ---------------------------------------------------------------------------
// Header, banners, pipeline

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
    chip.textContent =
        snapshot.speaking ? 'Connected · user speaking' : 'Connected';
  } else {
    chip.className = 'chip error';
    chip.textContent = 'Transport disconnected';
  }

  const sessionId = snapshot && session ? snapshot.serverSessionId : '';
  $('session-id').textContent = sessionId ? `server session ${sessionId}` : '';
  $('copy-session-id').hidden = !sessionId;
  // Without a session there is nothing to export.
  $<HTMLButtonElement>('export-json').disabled = !session;

  const banner = $('banner');
  banner.hidden = !(snapshot && session && snapshot.noResponseSuspected);
  banner.textContent = snapshot && !banner.hidden ?
      `⚠ No response suspected. ${snapshot.noResponseDetail}` :
      '';

  const errorBanner = $('error-banner');
  errorBanner.hidden = !(snapshot && session && snapshot.lastError);
  errorBanner.textContent = snapshot && !errorBanner.hidden ?
      `Last error: ${snapshot.lastError}` :
      '';

  const counters = $('counters');
  counters.replaceChildren();
  if (snapshot && session) {
    const items: Array<[string, string | number, string?]> = [
      ['Chunks sent', num(snapshot.chunksSent)],
      ['Sent', `${(num(snapshot.bytesSent) / 1024).toFixed(0)} KB`],
      ['Frames dropped', num(snapshot.framesDropped)],
      ['Server frames', num(snapshot.serverFrames)],
      ['Audio chunks received', num(snapshot.audioChunksReceived)],
      ['Played', num(snapshot.audioChunksPlayed)],
      [
        'Recorded audio',
        `${(num(snapshot.audioBytes) / 1048576).toFixed(1)} / ` +
            `${(num(snapshot.audioCapBytes) / 1048576).toFixed(0)} MB` +
            (snapshot.audioCapReached ? ' (cap reached)' : ''),
      ],
      ['Session time', formatClock(sessionNowMs())],
    ];
    const droppedItems = num(snapshot.droppedItems);
    if (droppedItems > 0) {
      items.push([
        'Items not fully recorded',
        droppedItems,
        'Tool calls, problems and turns that were dropped, or kept without ' +
            'all their text, because the session reached its limits',
      ]);
    }
    if (snapshot.eventsTruncated || snapshot.frequentEventsTruncated) {
      items.push([
        'Events not recorded',
        snapshot.frequentEventsTruncated ?
            (snapshot.eventsTruncated ? 'levels and others' : 'levels') :
            'some',
        'The session reached its event limit; later events of this kind ' +
            'were not recorded. Levels include mic and output levels, ' +
            'chunks sent and playback',
      ]);
    }
    for (const [label, value, title] of items) {
      counters.append(
          el('span', {title}, `${label}: `, el('b', {}, String(value))));
    }
  }
}

function renderPipeline() {
  const pipeline = $('pipeline');
  pipeline.replaceChildren();
  const snapshot = state.snapshot;
  if (!snapshot || !snapshot.hasSession) {
    return;
  }
  snapshot.stages.forEach((stage, i) => {
    if (i > 0) {
      pipeline.append(el('div', {className: 'arrow'}, '→'));
    }
    const health = HEALTH[stage.health];
    pipeline.append(
        el('div', {className: `stage ${health}`, title: stage.detail},
           el('div', {className: 'name'}, el('span', {className: 'light'}),
              stage.name),
           el('div', {className: 'detail'}, stage.detail)));
  });
}

// ---------------------------------------------------------------------------
// Events

// Whether `container` is scrolled to the end, so that it should stay there
// when content is added.
function isAtBottom(container: HTMLElement): boolean {
  return container.scrollTop + container.clientHeight >=
      container.scrollHeight - AT_BOTTOM_SLACK_PX;
}

function eventClass(event: TimelineEvent): string {
  const isError = ERROR_KINDS.has(event.kind) ||
      (event.kind === 'issue' && event.label.startsWith('error:'));
  return isError ? 'error' : '';
}

function renderEvents() {
  const container = $('events');
  // Follow new events only if the user hasn't scrolled up.
  const atBottom = isAtBottom(container);
  const showFrames = $<HTMLInputElement>('show-frames').checked;
  const lines = state.events.filter(event => isListedEvent(event, showFrames));
  $('events-empty').hidden = lines.length > 0;
  container.hidden = lines.length === 0;
  container.replaceChildren(
      ...lines.slice(-MAX_LISTED_EVENTS)
          .map(
              event =>
                  el('div', {className: eventClass(event)},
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

  $('show-frames').addEventListener('change', () => renderEvents());
  $('copy-session-id').addEventListener('click', () => {
    if (state.snapshot) {
      navigator.clipboard.writeText(state.snapshot.serverSessionId)
          .catch(logError);
    }
  });
  $('export-json').addEventListener('click', () => {
    proxy.handler.exportSession()
        .then(({json}) => {
          download(
              new Blob([json], {type: 'application/json'}),
              `ttc_session_${Date.now()}.json`);
        })
        .catch(logError);
  });

  setFrameCallback(frame);
  requestState();
}

main();
