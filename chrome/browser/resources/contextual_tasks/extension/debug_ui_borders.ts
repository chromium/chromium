// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {loadTimeData} from 'chrome://resources/js/load_time_data.js';

const DEBUG_UI_BORDERS_ATTR = 'debug-ui-borders';

export interface DebugUiBorderOptions {
  // Border radius matching the host container's rounded clip (e.g. '50%',
  // '9999px', or '12px'). Defaults to '0'.
  borderRadius?: string;
}

let activeObservers = 0;

function isDebugUiBordersEnabled(): boolean {
  return loadTimeData.isInitialized() &&
      loadTimeData.valueExists('debugUiBordersEnabled') &&
      loadTimeData.getBoolean('debugUiBordersEnabled');
}

/**
 * Checks `loadTimeData` on mount to determine whether Chrome-rendered UI debug
 * borders are enabled for the current profile, outlining the frame via the
 * `debug-ui-borders` attribute on `document.documentElement`.
 *
 * Returns a cleanup callback to invoke from `disconnectedCallback()`.
 */
export function applyDebugUiBorders(options: DebugUiBorderOptions = {}): () =>
    void {
  if (!isDebugUiBordersEnabled()) {
    return () => {};
  }

  let isActive = true;
  activeObservers++;

  const root = document.documentElement;
  root.setAttribute(DEBUG_UI_BORDERS_ATTR, '');
  root.style.setProperty(
      '--debug-ui-border-radius', options.borderRadius ?? '0');

  return () => {
    if (!isActive) {
      return;
    }
    isActive = false;
    activeObservers = Math.max(0, activeObservers - 1);
    if (activeObservers === 0) {
      document.documentElement.removeAttribute(DEBUG_UI_BORDERS_ATTR);
      document.documentElement.style.removeProperty('--debug-ui-border-radius');
    }
  };
}
