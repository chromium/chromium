// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {EventTracker} from 'chrome://resources/js/event_tracker.js';

import {findScrollContainer, WidgetAutoScroller} from './widget_auto_scroller.js';

export const MAX_WIDGET_COL_SPAN = 4;
export const MAX_WIDGET_ROW_SPAN = 3;

const DEFAULT_GRID_GAP_PX = 12;
// Fraction of a grid cell the pointer must cross into the next cell before
// snapping to a larger span size.
const RESIZE_GROW_THRESHOLD = 0.3;
// Fraction of the previous cell boundary at which a span shrinks back
// (`units <= cur - 1 + RESIZE_SHRINK_THRESHOLD`), leaving a hysteresis band
// between growing (`cur + 0.3`) and shrinking (`cur - 0.85`).
const RESIZE_SHRINK_THRESHOLD = 0.15;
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

function snapSpanUnits(
    units: number, currentSpan: number, maxSpan: number): number {
  let span = Math.max(1, Math.min(currentSpan, maxSpan));
  while (span < maxSpan && units >= span + RESIZE_GROW_THRESHOLD) {
    span++;
  }
  while (span > 1 && units <= span - 1 + RESIZE_SHRINK_THRESHOLD) {
    span--;
  }
  return span;
}

export interface SnappedSpanParams {
  startWidth: number;
  startHeight: number;
  deltaX: number;
  deltaY: number;
  stepX: number;
  stepY: number;
  gap: number;
  maxColSpan: number;
  currentColSpan: number;
  currentRowSpan: number;
}

function getSpanUnits(params: SnappedSpanParams):
    {colUnits: number, rowUnits: number} {
  return {
    colUnits: (params.startWidth + params.deltaX + params.gap) / params.stepX,
    rowUnits: (params.startHeight + params.deltaY + params.gap) / params.stepY,
  };
}

export function calculateSnappedSpan(params: SnappedSpanParams): WidgetSpan {
  const {colUnits, rowUnits} = getSpanUnits(params);
  const effectiveMaxCols =
      clampWidgetColSpan(params.maxColSpan, MAX_WIDGET_COL_SPAN);
  return {
    colSpan: clampWidgetColSpan(
        snapSpanUnits(colUnits, params.currentColSpan, effectiveMaxCols),
        params.maxColSpan),
    rowSpan: clampWidgetRowSpan(
        snapSpanUnits(rowUnits, params.currentRowSpan, MAX_WIDGET_ROW_SPAN)),
  };
}

// Whether the pointer is pulling `span` past its column or row ceiling by more
// than the grow threshold.
function isResizeAtMax(params: SnappedSpanParams, span: WidgetSpan): boolean {
  const {colUnits, rowUnits} = getSpanUnits(params);
  const effectiveMaxCols =
      clampWidgetColSpan(params.maxColSpan, MAX_WIDGET_COL_SPAN);
  return (span.colSpan >= effectiveMaxCols &&
          colUnits >= effectiveMaxCols + RESIZE_GROW_THRESHOLD) ||
      (span.rowSpan >= MAX_WIDGET_ROW_SPAN &&
       rowUnits >= MAX_WIDGET_ROW_SPAN + RESIZE_GROW_THRESHOLD);
}

export interface WidgetResizeHost {
  readonly element: HTMLElement;
  getColSpan(): number;
  getRowSpan(): number;
  getMaxColSpan(): number;
  onResizingChanged(resizing: boolean): void;
  onSpanChanged(span: WidgetSpan): void;
  onAtMaxChanged(atMax: boolean): void;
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
  // Span when the pointer went down, restored if the resize is cancelled.
  startColSpan: number;
  startRowSpan: number;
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
  private atMax_: boolean = false;
  private savedBodyCursor_: string|null = null;
  private savedBodyUserSelect_: string|null = null;
  private eventTracker_: EventTracker = new EventTracker();
  private autoScroller_: WidgetAutoScroller = new WidgetAutoScroller(
      {
        edgePx: AUTO_SCROLL_EDGE_PX,
        minStepPx: AUTO_SCROLL_MIN_PX_PER_FRAME,
        maxStepPx: AUTO_SCROLL_MAX_PX_PER_FRAME,
        minDragPx: AUTO_SCROLL_MIN_DRAG_PX,
        bottomBufferPx: AUTO_SCROLL_BOTTOM_BUFFER_PX,
      },
      () => {
        if (this.dragState_) {
          this.updateSpanFromPointer_(
              this.dragState_.lastX, this.dragState_.lastY);
        }
      });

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
    const scrollContainer = findScrollContainer(hostEl);

    this.dragState_ = {
      handle,
      pointerId: e.pointerId,
      startX: e.clientX,
      startY: e.clientY,
      lastX: e.clientX,
      lastY: e.clientY,
      startWidth: rect.width,
      startHeight: rect.height,
      startColSpan: cols,
      startRowSpan: rows,
      stepX: Math.max(1, (rect.width - gap * (cols - 1)) / cols) + gap,
      stepY: Math.max(1, (rect.height - gap * (rows - 1)) / rows) + gap,
      gap,
      scrollContainer,
      startScrollTop: scrollContainer ? scrollContainer.scrollTop : 0,
    };
    this.autoScroller_.start(scrollContainer, e.clientY);
    this.setBodyResizing_(true);
    this.host_.onResizingChanged(true);
    this.eventTracker_.add(window, 'blur', () => this.endResize());
    // Listen in the capture phase so an Escape that cancels the resize can be
    // kept from every other listener.
    this.eventTracker_.add(
        window, 'keydown', (ev: KeyboardEvent) => this.onKeydown_(ev),
        /* capture= */ true);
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
    this.autoScroller_.update(e.clientY);
  }

  onPointerEnd(e: PointerEvent) {
    const drag = this.dragState_;
    if (!drag || e.pointerId !== drag.pointerId) {
      return;
    }
    this.endResize();
  }

  endResize() {
    this.autoScroller_.stop();
    this.eventTracker_.removeAll();
    const drag = this.dragState_;
    if (!drag) {
      return;
    }
    if (drag.handle.hasPointerCapture(drag.pointerId)) {
      drag.handle.releasePointerCapture(drag.pointerId);
    }
    this.dragState_ = null;
    this.setBodyResizing_(false);
    this.setAtMax_(false);
    this.host_.onResizingChanged(false);
  }

  destroy() {
    this.endResize();
  }

  private onKeydown_(e: KeyboardEvent) {
    if (e.key !== 'Escape' || e.altKey || e.ctrlKey || e.metaKey ||
        e.shiftKey || e.isComposing || !this.dragState_) {
      return;
    }
    e.preventDefault();
    e.stopImmediatePropagation();
    this.cancelResize_(this.dragState_);
  }

  /** Ends the resize, restoring the span from before it started. */
  private cancelResize_(drag: ResizeDragState) {
    // Restore the span before ending the resize, so that the host sees a
    // resize that ends at the span it started from, i.e. one without a change
    // to commit.
    if (this.host_.getColSpan() !== drag.startColSpan ||
        this.host_.getRowSpan() !== drag.startRowSpan) {
      this.host_.onSpanChanged(
          {colSpan: drag.startColSpan, rowSpan: drag.startRowSpan});
    }
    this.endResize();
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
    const params: SnappedSpanParams = {
      startWidth: drag.startWidth,
      startHeight: drag.startHeight,
      deltaX: (clientX - drag.startX) * rtlFactor,
      deltaY: (clientY - drag.startY) + scrollDeltaY,
      stepX: drag.stepX,
      stepY: drag.stepY,
      gap: drag.gap,
      maxColSpan: this.host_.getMaxColSpan(),
      currentColSpan: this.host_.getColSpan(),
      currentRowSpan: this.host_.getRowSpan(),
    };
    const span = calculateSnappedSpan(params);
    this.host_.onSpanChanged(span);
    this.setAtMax_(isResizeAtMax(params, span));
  }

  private setAtMax_(atMax: boolean) {
    if (atMax === this.atMax_) {
      return;
    }
    this.atMax_ = atMax;
    if (this.savedBodyCursor_ !== null) {
      this.updateBodyCursor_();
    }
    this.host_.onAtMaxChanged(atMax);
  }

  private updateBodyCursor_() {
    if (this.atMax_) {
      document.body.style.cursor = 'not-allowed';
      return;
    }
    const isRtl = getComputedStyle(this.host_.element).direction === 'rtl';
    document.body.style.cursor = isRtl ? 'nesw-resize' : 'nwse-resize';
  }

  private setBodyResizing_(resizing: boolean) {
    if (resizing) {
      if (this.savedBodyCursor_ === null) {
        this.savedBodyCursor_ = document.body.style.cursor;
        this.savedBodyUserSelect_ = document.body.style.userSelect;
      }
      this.updateBodyCursor_();
      document.body.style.userSelect = 'none';
    } else if (this.savedBodyCursor_ !== null) {
      document.body.style.cursor = this.savedBodyCursor_;
      document.body.style.userSelect = this.savedBodyUserSelect_ ?? '';
      this.savedBodyCursor_ = null;
      this.savedBodyUserSelect_ = null;
    }
  }
}
