// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Page state of chrome://ttc-internals: what the browser has sent so far.

import type {Snapshot, TimelineEvent} from './ttc_debug.mojom-webui.js';

interface PageState {
  connected: boolean;
  // Whether a RequestState() reply is pending. Updates are ignored meanwhile,
  // because the reply includes them.
  awaitingState: boolean;
  snapshot: Snapshot|null;
  events: TimelineEvent[];
}

export const state: PageState = {
  connected: false,
  awaitingState: false,
  snapshot: null,
  events: [],
};

export function hasSession(): boolean {
  return !!state.snapshot && state.snapshot.hasSession;
}
