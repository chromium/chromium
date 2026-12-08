// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview Vertical edge auto-scrolling shared by the NTP widget drag and
 * resize controllers: while the pointer rests near the top or bottom edge of
 * the scroll container, the container is scrolled a little every animation
 * frame.
 */

export interface WidgetAutoScrollConfig {
  // Distance from the scroll container edge that triggers auto-scroll.
  edgePx: number;
  // Minimum and maximum scroll steps per animation frame.
  minStepPx: number;
  maxStepPx: number;
  // Minimum vertical pointer movement, from where the interaction started,
  // before directional auto-scroll starts. Defaults to 0 (no minimum).
  minDragPx?: number;
  // Distance from the bottom edge that always triggers downward auto-scroll,
  // even before the pointer moved by `minDragPx`. Defaults to 0.
  bottomBufferPx?: number;
}

/**
 * Returns the closest ancestor of `element` that scrolls vertically, crossing
 * shadow boundaries, or the document's scrolling element if there is none.
 */
export function findScrollContainer(element: HTMLElement): HTMLElement|null {
  let current: Node|null = element;
  while (current) {
    let next: Node|null = current.parentElement;
    if (!next) {
      const root = current.getRootNode();
      next = root instanceof ShadowRoot ? root.host : null;
    }
    if (next instanceof HTMLElement) {
      const overflowY = getComputedStyle(next).overflowY;
      if (overflowY === 'auto' || overflowY === 'scroll') {
        return next;
      }
    }
    current = next;
  }
  return document.scrollingElement instanceof HTMLElement ?
      document.scrollingElement :
      null;
}

/**
 * Returns how far to scroll this frame, in px, for a pointer at `clientY`:
 * positive to scroll down, negative to scroll up, and 0 to not scroll.
 * `topEdge` and `bottomEdge` are the visible edges of the scroll container in
 * client coordinates, and `startY` is where the pointer interaction started.
 */
export function computeAutoScrollDelta(params: {
  clientY: number,
  startY: number,
  topEdge: number,
  bottomEdge: number,
  scrollTop: number,
  config: WidgetAutoScrollConfig,
}): number {
  const {clientY, startY, topEdge, bottomEdge, scrollTop, config} = params;
  const {edgePx, minStepPx, maxStepPx} = config;
  if (edgePx <= 0) {
    return 0;
  }
  const minDragPx = config.minDragPx ?? 0;
  const bottomBufferPx = config.bottomBufferPx ?? 0;
  if (clientY > bottomEdge - edgePx &&
      (minDragPx === 0 || clientY - startY > minDragPx ||
       clientY >= bottomEdge - bottomBufferPx)) {
    const ratio = Math.min(1, (clientY - (bottomEdge - edgePx)) / edgePx);
    return Math.max(minStepPx, Math.ceil(maxStepPx * ratio));
  }
  if (clientY < topEdge + edgePx && scrollTop > 0 &&
      (minDragPx === 0 || startY - clientY > minDragPx)) {
    const ratio = Math.min(1, (topEdge + edgePx - clientY) / edgePx);
    return -Math.max(minStepPx, Math.ceil(maxStepPx * ratio));
  }
  return 0;
}

/**
 * Scrolls a container every animation frame while the pointer of an ongoing
 * interaction rests near its top or bottom edge. `onScroll` is called after
 * every frame that scrolled the container.
 */
export class WidgetAutoScroller {
  private config_: WidgetAutoScrollConfig;
  private onScroll_: () => void;
  // Non-null only while an interaction is active.
  private container_: HTMLElement|null = null;
  private startY_: number = 0;
  private lastY_: number = 0;
  private rafId_: number|null = null;

  constructor(config: WidgetAutoScrollConfig, onScroll: () => void) {
    this.config_ = config;
    this.onScroll_ = onScroll;
  }

  /**
   * Starts tracking an interaction whose pointer went down at `startY`, in
   * client coordinates. Nothing scrolls without a `container`.
   */
  start(container: HTMLElement|null, startY: number) {
    this.stop();
    this.container_ = container;
    this.startY_ = startY;
    this.lastY_ = startY;
  }

  /** Reports the latest pointer position, in client coordinates. */
  update(clientY: number) {
    this.lastY_ = clientY;
    if (!this.container_ || this.rafId_ !== null) {
      return;
    }
    if (this.computeDelta_() !== 0) {
      this.rafId_ = requestAnimationFrame(() => this.onFrame_());
    }
  }

  stop() {
    if (this.rafId_ !== null) {
      cancelAnimationFrame(this.rafId_);
      this.rafId_ = null;
    }
    this.container_ = null;
  }

  private computeDelta_(): number {
    const container = this.container_;
    if (!container) {
      return 0;
    }
    // For the document root scroller, `getBoundingClientRect()` measures the
    // document box rather than the viewport (e.g. 0px tall when children are
    // absolutely positioned), so use the viewport bounds directly.
    const isRootScroller = container === document.scrollingElement;
    const rect = isRootScroller ? null : container.getBoundingClientRect();
    return computeAutoScrollDelta({
      clientY: this.lastY_,
      startY: this.startY_,
      topEdge: rect ? Math.max(rect.top, 0) : 0,
      bottomEdge: rect ? Math.min(rect.bottom, window.innerHeight) :
                         window.innerHeight,
      scrollTop: container.scrollTop,
      config: this.config_,
    });
  }

  private onFrame_() {
    this.rafId_ = null;
    const container = this.container_;
    if (!container) {
      return;
    }
    const delta = this.computeDelta_();
    if (delta === 0) {
      return;
    }
    const prevScrollTop = container.scrollTop;
    container.scrollTop += delta;
    if (container.scrollTop === prevScrollTop) {
      return;
    }
    this.onScroll_();
    // `onScroll_` may have stopped or restarted the interaction.
    if (this.container_ === container && this.rafId_ === null) {
      this.rafId_ = requestAnimationFrame(() => this.onFrame_());
    }
  }
}
