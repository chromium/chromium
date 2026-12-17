// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Page state of chrome://ttc-internals: what the browser has sent so far.

import type {Issue, Snapshot, TimelineEvent, ToolCall, Turn} from './ttc_debug.mojom-webui.js';

// Lists that need to be rebuilt on the next animation frame.
interface DirtyLists {
  problems: boolean;
  toolCalls: boolean;
  turns: boolean;
  transcript: boolean;
  events: boolean;
}

interface PageState {
  connected: boolean;
  // Whether a RequestState() reply is pending. Updates are ignored meanwhile,
  // because the reply includes them.
  awaitingState: boolean;
  snapshot: Snapshot|null;
  // performance.now() when `snapshot` arrived.
  snapshotReceivedAt: number;
  events: TimelineEvent[];
  turns: Map<number, Turn>;
  toolCalls: Map<number, ToolCall>;
  issues: Map<number, Issue>;
  expandedToolCalls: Set<number>;
  openEvidence: Set<number>;
  // Whether the timeline follows the present.
  live: boolean;
  viewEndMs: number;
  viewSpanMs: number;
  timelineDirty: boolean;
  dirty: DirtyLists;
}

export const state: PageState = {
  connected: false,
  awaitingState: false,
  snapshot: null,
  snapshotReceivedAt: 0,
  events: [],
  turns: new Map(),
  toolCalls: new Map(),
  issues: new Map(),
  expandedToolCalls: new Set(),
  openEvidence: new Set(),
  live: true,
  viewEndMs: 30000,
  viewSpanMs: 30000,
  timelineDirty: true,
  dirty: {
    problems: true,
    toolCalls: true,
    turns: true,
    transcript: true,
    events: true,
  },
};

export function markAllDirty() {
  state.dirty = {
    problems: true,
    toolCalls: true,
    turns: true,
    transcript: true,
    events: true,
  };
  state.timelineDirty = true;
}

let frameCallback = () => {};
let frameRequested = false;

// Sets what runs in each requested animation frame.
export function setFrameCallback(callback: () => void) {
  frameCallback = callback;
}

// Requests an animation frame to render what changed, so that a burst of
// changes renders once. Frames are only requested when something changed.
export function scheduleRender() {
  if (frameRequested) {
    return;
  }
  frameRequested = true;
  requestAnimationFrame(() => {
    frameRequested = false;
    frameCallback();
  });
}

// Redraws the timeline in the next animation frame.
export function markTimelineDirty() {
  state.timelineDirty = true;
  scheduleRender();
}

export function hasSession(): boolean {
  return !!state.snapshot && state.snapshot.hasSession;
}

export function isLive(): boolean {
  return !!state.snapshot && state.snapshot.hasSession && !state.snapshot.ended;
}

// The current time in session milliseconds, extrapolated between snapshots
// while the session is live.
export function sessionNowMs(): number {
  if (!state.snapshot || !state.snapshot.hasSession) {
    return 0;
  }
  const drift = isLive() ? performance.now() - state.snapshotReceivedAt : 0;
  return state.snapshot.nowMs + drift;
}
