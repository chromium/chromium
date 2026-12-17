// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {loadTimeData} from 'chrome://resources/js/load_time_data.js';

const DEBUG_UI_BORDERS_ATTR = 'debug-ui-borders';

const BORDER_STYLE_PROPS = [
  '--debug-ui-border-top',
  '--debug-ui-border-right',
  '--debug-ui-border-bottom',
  '--debug-ui-border-left',
  '--debug-ui-border-radius',
] as const;

export interface DebugUiBorderOptions {
  // Border radius matching the host container's rounded clip (e.g. '50%',
  // '9999px', or '12px'). Defaults to '0'.
  borderRadius?: string;
  // Border radius applied when the visible frame is at least 72x72.
  largeBorderRadius?: string;
}

const SETTLE_REMEASURE_DELAY_MS = 400;

let intersectionThresholds: number[]|null = null;
let activeObservers = 0;

function isDebugUiBordersEnabled(): boolean {
  return loadTimeData.isInitialized() &&
      loadTimeData.valueExists('debugUiBordersEnabled') &&
      loadTimeData.getBoolean('debugUiBordersEnabled');
}

function getIntersectionThresholds(): number[] {
  if (!intersectionThresholds) {
    intersectionThresholds = Array.from({length: 101}, (_, i) => i / 100);
  }
  return intersectionThresholds;
}

function resolveBorderRadius(
    width: number, height: number, options: DebugUiBorderOptions): string {
  if (options.largeBorderRadius && width >= 72 && height >= 72) {
    return options.largeBorderRadius;
  }
  return options.borderRadius ?? '0';
}

function applyBorderGeometry(
    rect: DOMRectReadOnly, options: DebugUiBorderOptions) {
  const vw = window.innerWidth;
  const vh = window.innerHeight;
  if (rect.width <= 0 || rect.height <= 0 || vw <= 0 || vh <= 0) {
    return;
  }

  const rawLeft = Math.max(0, rect.left);
  const rawTop = Math.max(0, rect.top);
  const rawRight = Math.max(0, vw - rect.right);
  const rawBottom = Math.max(0, vh - rect.bottom);

  let left = rawLeft;
  let top = rawTop;
  let right = rawRight;
  let bottom = rawBottom;

  // Circular frames apply a symmetric inset on all four sides so the border
  // stays centered on the icon inside any offset circular parent clip, unless
  // the inset would collapse the box (e.g. partially scrolled offscreen).
  // Non-circular clipped edges and heavily clipped circular frames add 1px so
  // integer rounding of intersectionRect stays inside the ancestor clip.
  const maxClip = Math.max(rawLeft, rawTop, rawRight, rawBottom);
  const symmetricInset = maxClip > 0 ? maxClip + 0.5 : 0;
  if (options.borderRadius === '50%' && symmetricInset * 2 < Math.min(vw, vh)) {
    left = symmetricInset;
    top = symmetricInset;
    right = symmetricInset;
    bottom = symmetricInset;
  } else {
    if (rawLeft > 0) {
      left += 1;
    }
    if (rawTop > 0) {
      top += 1;
    }
    if (rawRight > 0) {
      right += 1;
    }
    if (rawBottom > 0) {
      bottom += 1;
    }
  }

  const style = document.documentElement.style;
  style.setProperty('--debug-ui-border-top', `${top}px`);
  style.setProperty('--debug-ui-border-right', `${right}px`);
  style.setProperty('--debug-ui-border-bottom', `${bottom}px`);
  style.setProperty('--debug-ui-border-left', `${left}px`);
  style.setProperty(
      '--debug-ui-border-radius',
      resolveBorderRadius(rect.width, rect.height, options));
}

function clearBorderStyleProps() {
  const style = document.documentElement.style;
  for (const prop of BORDER_STYLE_PROPS) {
    style.removeProperty(prop);
  }
}

/**
 * Checks `loadTimeData` on mount to determine whether Chrome-rendered UI debug
 * borders are enabled for the current profile, outlining the visible bounds of
 * the iframe via the `debug-ui-borders` attribute on
 * `document.documentElement`.
 *
 * Uses `IntersectionObserver` to stay inside ancestor `overflow: hidden` clips
 * and matches the container's `borderRadius` so dashed borders stay unclipped.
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
      '--debug-ui-border-radius',
      resolveBorderRadius(window.innerWidth, window.innerHeight, options));

  let intersectionObserver: IntersectionObserver|null =
      new IntersectionObserver(entries => {
        if (!isActive) {
          return;
        }
        const entry = entries[entries.length - 1];
        if (entry) {
          applyBorderGeometry(entry.intersectionRect, options);
        }
      }, {threshold: getIntersectionThresholds()});
  intersectionObserver.observe(root);

  const remeasure = () => {
    if (!isActive || !intersectionObserver) {
      return;
    }
    intersectionObserver.unobserve(root);
    intersectionObserver.observe(root);
  };

  let resizeObserver: ResizeObserver|null = new ResizeObserver(remeasure);
  resizeObserver.observe(root);
  window.addEventListener('resize', remeasure);

  // Re-measure once after initial mount so host container expand transitions
  // settle to their final visible bounds.
  let settleTimerId: number|null = window.setTimeout(() => {
    settleTimerId = null;
    remeasure();
  }, SETTLE_REMEASURE_DELAY_MS);

  return () => {
    if (!isActive) {
      return;
    }
    isActive = false;
    if (settleTimerId !== null) {
      window.clearTimeout(settleTimerId);
      settleTimerId = null;
    }
    intersectionObserver?.disconnect();
    intersectionObserver = null;
    resizeObserver?.disconnect();
    resizeObserver = null;
    window.removeEventListener('resize', remeasure);
    activeObservers = Math.max(0, activeObservers - 1);
    if (activeObservers === 0) {
      document.documentElement.removeAttribute(DEBUG_UI_BORDERS_ATTR);
      clearBorderStyleProps();
    }
  };
}
