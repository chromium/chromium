// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {EventTracker} from 'chrome://resources/js/event_tracker.js';

export const MAX_WIDGET_COL_SPAN = 4;
export const MAX_WIDGET_ROW_SPAN = 3;

const DEFAULT_GRID_GAP_PX = 12;
// Fraction of a grid cell the pointer must cross before snapping to the next
// span size (both when growing and when shrinking).
const RESIZE_SNAP_THRESHOLD = 0.3;
// Distance from the scroll container edge that triggers auto-scroll on resize.
const AUTO_SCROLL_EDGE_PX = 40;
// Minimum and maximum scroll steps per animation frame during edge auto-scroll.
const AUTO_SCROLL_MIN_PX_PER_FRAME = 4;
const AUTO_SCROLL_MAX_PX_PER_FRAME = 16;
// Minimum vertical pointer movement before starting directional auto-scroll.
const AUTO_SCROLL_MIN_DRAG_PX = 4;
// Distance from the bottom edge that always triggers downward auto-scroll even
// before vertical drag exceeds AUTO_SCROLL_MIN_DRAG_PX (for cards near bottom).
const AUTO_SCROLL_BOTTOM_BUFFER_PX = 8;

export interface WidgetSpan {
  colSpan: number;
  rowSpan: number;
}

export function clampWidgetColSpan(
    colSpan: number, maxColSpan: number): number {
  const maxCols = Math.min(MAX_WIDGET_COL_SPAN, Math.max(1, maxColSpan));
  return Math.max(1, Math.min(colSpan, maxCols));
}

export function clampWidgetRowSpan(rowSpan: number): number {
  return Math.max(1, Math.min(rowSpan, MAX_WIDGET_ROW_SPAN));
}

function snapSpanUnits(units: number, delta: number): number {
  return Math.floor(
      units + (delta >= 0 ? 1 - RESIZE_SNAP_THRESHOLD : RESIZE_SNAP_THRESHOLD));
}

export function calculateSnappedSpan(params: {
  startWidth: number,
  startHeight: number,
  deltaX: number,
  deltaY: number,
  stepX: number,
  stepY: number,
  gap: number,
  maxColSpan: number,
}): WidgetSpan {
  const targetWidth = params.startWidth + params.deltaX;
  const targetHeight = params.startHeight + params.deltaY;
  const colUnits = (targetWidth + params.gap) / params.stepX;
  const rowUnits = (targetHeight + params.gap) / params.stepY;
  return {
    colSpan: clampWidgetColSpan(
        snapSpanUnits(colUnits, params.deltaX), params.maxColSpan),
    rowSpan: clampWidgetRowSpan(snapSpanUnits(rowUnits, params.deltaY)),
  };
}

export interface WidgetResizeHost {
  readonly element: HTMLElement;
  getColSpan(): number;
  getRowSpan(): number;
  getMaxColSpan(): number;
  onResizingChanged(resizing: boolean): void;
  onSpanChanged(span: WidgetSpan): void;
}

interface ResizeDragState {
  handle: HTMLElement;
  pointerId: number;
  startX: number;
  startY: number;
  lastX: number;
  lastY: number;
  startWidth: number;
  startHeight: number;
  stepX: number;
  stepY: number;
  gap: number;
  scrollContainer: HTMLElement|null;
  startScrollTop: number;
}

/**
 * Manages pointer-capture dragging, grid-cell snapping, and edge auto-scrolling
 * for resizable NTP widgets.
 */
export class WidgetResizeController {
  private host_: WidgetResizeHost;
  private dragState_: ResizeDragState|null = null;
  private autoScrollRafId_: number|null = null;
  private eventTracker_: EventTracker = new EventTracker();

  constructor(host: WidgetResizeHost) {
    this.host_ = host;
  }

  onPointerDown(e: PointerEvent) {
    if (e.button !== 0) {
      return;
    }
    e.preventDefault();
    e.stopPropagation();

    this.endResize();

    const handle = e.currentTarget as HTMLElement;
    try {
      handle.setPointerCapture(e.pointerId);
    } catch {
      // Synthetic PointerEvents in tests do not register an active pointer id.
    }

    const hostEl = this.host_.element;
    const rect = hostEl.getBoundingClientRect();
    const gap = hostEl.parentElement ?
        (parseFloat(getComputedStyle(hostEl.parentElement).columnGap) ||
         DEFAULT_GRID_GAP_PX) :
        DEFAULT_GRID_GAP_PX;
    const cols = this.host_.getColSpan();
    const rows = this.host_.getRowSpan();
    const scrollContainer = this.findScrollContainer_();

    this.dragState_ = {
      handle,
      pointerId: e.pointerId,
      startX: e.clientX,
      startY: e.clientY,
      lastX: e.clientX,
      lastY: e.clientY,
      startWidth: rect.width,
      startHeight: rect.height,
      stepX: Math.max(1, (rect.width - gap * (cols - 1)) / cols) + gap,
      stepY: Math.max(1, (rect.height - gap * (rows - 1)) / rows) + gap,
      gap,
      scrollContainer,
      startScrollTop: scrollContainer ? scrollContainer.scrollTop : 0,
    };
    this.host_.onResizingChanged(true);
    this.eventTracker_.add(window, 'blur', () => this.endResize());
  }

  onPointerMove(e: PointerEvent) {
    const drag = this.dragState_;
    if (!drag || e.pointerId !== drag.pointerId) {
      return;
    }
    if ((e.buttons & 1) === 0) {
      this.endResize();
      return;
    }

    drag.lastX = e.clientX;
    drag.lastY = e.clientY;
    this.updateSpanFromPointer_(e.clientX, e.clientY);
    this.maybeStartAutoScroll_();
  }

  onPointerEnd(e: PointerEvent) {
    const drag = this.dragState_;
    if (!drag || e.pointerId !== drag.pointerId) {
      return;
    }
    this.endResize();
  }

  endResize() {
    this.stopAutoScroll_();
    this.eventTracker_.removeAll();
    const drag = this.dragState_;
    if (!drag) {
      return;
    }
    if (drag.handle.hasPointerCapture(drag.pointerId)) {
      drag.handle.releasePointerCapture(drag.pointerId);
    }
    this.dragState_ = null;
    this.host_.onResizingChanged(false);
  }

  destroy() {
    this.endResize();
  }

  private findScrollContainer_(): HTMLElement|null {
    let current: Node|null = this.host_.element;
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

  private updateSpanFromPointer_(clientX: number, clientY: number) {
    const drag = this.dragState_;
    if (!drag) {
      return;
    }
    const rtlFactor =
        getComputedStyle(this.host_.element).direction === 'rtl' ? -1 : 1;
    const scrollDeltaY = drag.scrollContainer ?
        drag.scrollContainer.scrollTop - drag.startScrollTop :
        0;
    const span = calculateSnappedSpan({
      startWidth: drag.startWidth,
      startHeight: drag.startHeight,
      deltaX: (clientX - drag.startX) * rtlFactor,
      deltaY: (clientY - drag.startY) + scrollDeltaY,
      stepX: drag.stepX,
      stepY: drag.stepY,
      gap: drag.gap,
      maxColSpan: this.host_.getMaxColSpan(),
    });
    this.host_.onSpanChanged(span);
  }

  private getAutoScrollDelta_(): number {
    const drag = this.dragState_;
    const container = drag?.scrollContainer;
    if (!drag || !container) {
      return 0;
    }
    const rect = container.getBoundingClientRect();
    const bottomEdge = Math.min(rect.bottom, window.innerHeight);
    const topEdge = Math.max(rect.top, 0);
    if (drag.lastY > bottomEdge - AUTO_SCROLL_EDGE_PX &&
        (drag.lastY - drag.startY > AUTO_SCROLL_MIN_DRAG_PX ||
         drag.lastY >= bottomEdge - AUTO_SCROLL_BOTTOM_BUFFER_PX)) {
      const ratio = Math.min(
          1,
          (drag.lastY - (bottomEdge - AUTO_SCROLL_EDGE_PX)) /
              AUTO_SCROLL_EDGE_PX);
      return Math.max(
          AUTO_SCROLL_MIN_PX_PER_FRAME,
          Math.ceil(AUTO_SCROLL_MAX_PX_PER_FRAME * ratio));
    }
    if (drag.lastY < topEdge + AUTO_SCROLL_EDGE_PX && container.scrollTop > 0 &&
        drag.startY - drag.lastY > AUTO_SCROLL_MIN_DRAG_PX) {
      const ratio = Math.min(
          1,
          (topEdge + AUTO_SCROLL_EDGE_PX - drag.lastY) / AUTO_SCROLL_EDGE_PX);
      return -Math.max(
          AUTO_SCROLL_MIN_PX_PER_FRAME,
          Math.ceil(AUTO_SCROLL_MAX_PX_PER_FRAME * ratio));
    }
    return 0;
  }

  private maybeStartAutoScroll_() {
    if (this.autoScrollRafId_ !== null) {
      return;
    }
    if (this.getAutoScrollDelta_() !== 0) {
      this.autoScrollRafId_ =
          requestAnimationFrame(() => this.onAutoScrollFrame_());
    }
  }

  private onAutoScrollFrame_() {
    this.autoScrollRafId_ = null;
    const drag = this.dragState_;
    const container = drag?.scrollContainer;
    if (!drag || !container) {
      return;
    }
    const delta = this.getAutoScrollDelta_();
    if (delta === 0) {
      return;
    }
    const prevScrollTop = container.scrollTop;
    container.scrollTop += delta;
    if (container.scrollTop !== prevScrollTop) {
      this.updateSpanFromPointer_(drag.lastX, drag.lastY);
      this.autoScrollRafId_ =
          requestAnimationFrame(() => this.onAutoScrollFrame_());
    }
  }

  private stopAutoScroll_() {
    if (this.autoScrollRafId_ !== null) {
      cancelAnimationFrame(this.autoScrollRafId_);
      this.autoScrollRafId_ = null;
    }
  }
}
