// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {EventTracker} from 'chrome://resources/js/event_tracker.js';
import {isRTL} from 'chrome://resources/js/util.js';

import {WindowProxy} from '../../window_proxy.js';
import {findScrollContainer, WidgetAutoScroller} from '../widget_auto_scroller.js';
import type {WidgetSpan} from '../widget_resize_controller.js';
import {clampWidgetColSpan} from '../widget_resize_controller.js';

/**
 * @fileoverview Direct-manipulation pointer drag-and-drop for the NTP widget
 * platform grid. The live module card is lifted directly under the cursor
 * while neighbors glide out of the way via FLIP. The reordering is only a
 * transient preview reported to the host while the drag is active; once a
 * drop that changes the order settles, the host is asked to apply it.
 */

const DRAG_THRESHOLD_PX = 5;
// Hysteresis in px: the dragged card's center must beat its current slot's
// center by at least this margin before neighbors reflow, preventing jitter.
const DRAG_SWITCH_PX = 28;
const FLIP_DURATION_MS = 220;
const FLIP_EASING = 'cubic-bezier(0.2, 0, 0, 1)';
const DROP_SETTLE_MS = 170;
// Distance from the scroll container edge that triggers auto-scroll on drag.
const AUTO_SCROLL_EDGE_PX = 72;
// Minimum and maximum scroll steps per animation frame during edge auto-scroll.
const AUTO_SCROLL_MIN_PX_PER_FRAME = 1;
const AUTO_SCROLL_MAX_PX_PER_FRAME = 12;
// Minimum vertical pointer movement from pointerdown before edge auto-scroll
// starts, so initiating a drag near the top or bottom edge does not scroll.
const AUTO_SCROLL_MIN_DRAG_PX = 12;
// Drag frames are normally processed in requestAnimationFrame() callbacks. If
// one does not run within this delay (e.g. because rendering is throttled), a
// timer processes the frame instead.
const FRAME_FALLBACK_MS = 50;

export type DragPhase = 'idle'|'lifting'|'lifted'|'dropping';

export interface DragState {
  draggedKey: string|null;
  dragPhase: DragPhase;
  // Effective spans of the dragged card (1x1 when idle).
  draggedColSpan: number;
  draggedRowSpan: number;
  // Transient visual order of the visible cards. Non-null only while a drag
  // is lifted or settling.
  previewOrder: string[]|null;
}

export interface WidgetDragHost {
  getGrid(): HTMLElement;
  // Currently painted rects of all grid items that should FLIP-glide on
  // reorder, excluding `skip`.
  captureFlipRects(skip?: HTMLElement): Map<HTMLElement, DOMRect>;
  getPlaceholder(): HTMLElement|null;
  getVisibleKeys(): string[];
  getActiveColumnCount(): number;
  getColumnWidth(): number;
  getGapWidth(): number;
  // Effective (clamped) span of every visible card in a `cols`-column grid.
  getCardSpans(cols: number): Map<string, WidgetSpan>;
  // Height of a single grid row, in px.
  getRowHeight(): number;
  getUpdateComplete(): Promise<boolean>;
  // Called right before a drag lift measures and floats a card, so the host
  // can cancel any in-flight glide before the card's rect is read.
  onBeforeDragLift?(): void;
  onDragStateChanged(state: DragState): void;
  onOrderCommitted(order: string[], movedKey: string): void;
}

interface ActiveDragSession {
  key: string;
  card: HTMLElement;
  pointerId: number;
  // Visible order when the pointer went down, restored if the drag is
  // cancelled.
  startOrder: string[];
  // Order to report to the host once the drop settles, or null if the drop
  // did not change the order (or the drag was cancelled).
  pendingCommitOrder: string[]|null;
  // Pointer position, in client coordinates, at pointerdown (sx, sy) and at
  // the most recent pointermove (px, py).
  sx: number;
  sy: number;
  px: number;
  py: number;
  // True from the moment the card is lifted until the pointer interaction
  // ends; the session itself lives on until the card has settled.
  started: boolean;
  // True while the grid holds pointer capture for `pointerId`.
  hasPointerCapture: boolean;
  startRect: DOMRect|null;
  offX: number;
  offY: number;
  // Geometry measured once when the card is lifted.
  isRtl: boolean;
  spans: Map<string, WidgetSpan>;
  rowHeight: number;
  gridLeft: number;
  // Closest scrolling ancestor of the grid, or null to track the window.
  scrollContainer: HTMLElement|null;
  // Top of the grid in the scrolled content's coordinates, so it survives
  // auto-scrolling.
  gridTopDoc: number;
  // Inputs of the last slot simulation, used to skip redundant frames.
  lastPx: number;
  lastPy: number;
  lastScrollTop: number;
  rafId: number;
  // Timer that processes the frame scheduled as `rafId` if that is stalled.
  frameFallbackTimer: number;
  liftRafId: number;
  dropTimer: number;
  disarmClick: (() => void)|null;
}

export interface GridPlacement {
  // Logical (start-aligned) top-left cell.
  row: number;
  col: number;
  colSpan: number;
  rowSpan: number;
}

function isAreaFree(
    occupied: boolean[][], row: number, col: number, colSpan: number,
    rowSpan: number): boolean {
  for (let r = row; r < row + rowSpan; r++) {
    for (let c = col; c < col + colSpan; c++) {
      if (occupied[r]?.[c]) {
        return false;
      }
    }
  }
  return true;
}

/**
 * Places the keys of `order` into a `cols`-column grid the way CSS Grid's
 * sparse `grid-auto-flow: row` auto-placement does, using each key's span
 * from `spans` (1x1 if missing).
 */
export function placeGridItems(
    order: string[], cols: number,
    spans: Map<string, WidgetSpan>): Map<string, GridPlacement> {
  const placements = new Map<string, GridPlacement>();
  if (cols <= 0) {
    return placements;
  }
  const occupied: boolean[][] = [];

  let cursorRow = 0;
  let cursorCol = 0;
  for (const key of order) {
    const span = spans.get(key);
    const colSpan = Math.min(span?.colSpan ?? 1, cols);
    const rowSpan = span?.rowSpan ?? 1;
    let row = cursorRow;
    let col = cursorCol;
    while (col + colSpan > cols ||
           !isAreaFree(occupied, row, col, colSpan, rowSpan)) {
      if (col + colSpan >= cols) {
        row++;
        col = 0;
      } else {
        col++;
      }
    }
    for (let r = row; r < row + rowSpan; r++) {
      const cells = occupied[r] ??= [];
      for (let c = col; c < col + colSpan; c++) {
        cells[c] = true;
      }
    }
    placements.set(key, {row, col, colSpan, rowSpan});
    cursorRow = row;
    cursorCol = col + colSpan;
  }
  return placements;
}

/**
 * Returns the number of empty cells above the row in which the last row of
 * cards starts when the keys of `order` are placed into a `cols`-column grid.
 * Cells in or below that row are not counted: a partially filled last row is
 * not a hole.
 */
export function computePackWaste(
    order: string[], cols: number, spans: Map<string, WidgetSpan>): number {
  if (cols <= 0 || order.length === 0) {
    return 0;
  }
  const placements = [...placeGridItems(order, cols, spans).values()];
  const lastStartRow =
      placements.reduce((row, placement) => Math.max(row, placement.row), 0);
  if (lastStartRow === 0) {
    return 0;
  }
  let filledAboveLast = 0;
  for (const {row, colSpan, rowSpan} of placements) {
    const endRow = Math.min(row + rowSpan, lastStartRow);
    if (endRow > row) {
      filledAboveLast += (endRow - row) * colSpan;
    }
  }
  return lastStartRow * cols - filledAboveLast;
}

/**
 * Returns the number of columns, at most `maxCols`, in which the keys of
 * `order` are laid out best: cards that fit a single row get exactly the
 * columns they cover, so that the row has no empty trailing tracks. Otherwise
 * the column count that leaves the fewest holes wins, preferring the widest
 * one and never one narrower than the widest card.
 */
export function pickOptimalColumns(
    order: string[], maxCols: number, spans: Map<string, WidgetSpan>): number {
  if (maxCols <= 0 || order.length === 0) {
    return 0;
  }
  let totalColSpan = 0;
  let maxItemColSpan = 1;
  for (const key of order) {
    const colSpan = clampWidgetColSpan(spans.get(key)?.colSpan ?? 1, maxCols);
    totalColSpan += colSpan;
    maxItemColSpan = Math.max(maxItemColSpan, colSpan);
  }
  if (totalColSpan <= maxCols) {
    return Math.max(1, totalColSpan);
  }

  let bestCols = maxCols;
  let bestWaste = Number.POSITIVE_INFINITY;
  for (let cols = maxCols; cols >= maxItemColSpan; cols--) {
    const waste = computePackWaste(order, cols, spans);
    if (waste < bestWaste) {
      bestCols = cols;
      bestWaste = waste;
    }
  }
  return bestCols;
}

/**
 * Glides every card of `beforeRects` from the rect it was last painted at to
 * its current rect (FLIP), animating its width too if that changed, e.g. when
 * a span is clamped to fewer columns. The running animations are tracked in
 * `activeAnimations`; those already in there are cancelled first.
 */
export function playFlipAnimations(
    beforeRects: Map<HTMLElement, DOMRect>, activeAnimations: Set<Animation>) {
  // `beforeRects` holds where each card was last painted, including any glide
  // still in flight, so cancel those before reading the new layout.
  for (const animation of activeAnimations) {
    animation.cancel();
  }
  activeAnimations.clear();

  // Read every new rect before starting any animation so the loop never
  // forces a synchronous layout.
  const rtl = isRTL();
  const moves: Array<{card: HTMLElement, from: Keyframe, to: Keyframe}> = [];
  for (const [card, oldRect] of beforeRects) {
    if (!card.isConnected) {
      continue;
    }
    const newRect = card.getBoundingClientRect();
    // Skip elements that were hidden (e.g. `display: none`) before or after
    // the update so they do not glide from or to `(0, 0)` and `width: 0px`.
    if ((oldRect.width === 0 && oldRect.height === 0) ||
        (newRect.width === 0 && newRect.height === 0)) {
      continue;
    }
    // Grid items sized wider or narrower than their grid area align to the
    // inline-start edge; both edges move alike when the width holds.
    const dx =
        rtl ? oldRect.right - newRect.right : oldRect.left - newRect.left;
    const dy = oldRect.top - newRect.top;
    const moved = Math.abs(dx) >= 0.5 || Math.abs(dy) >= 0.5;
    const resizesWidth = Math.abs(oldRect.width - newRect.width) >= 0.5;
    if (!moved && !resizesWidth) {
      continue;
    }
    const from: Keyframe = {};
    const to: Keyframe = {};
    if (moved) {
      from['transform'] = `translate(${dx}px, ${dy}px)`;
      to['transform'] = 'none';
    }
    // Animate the width itself rather than `scale` so the card's content,
    // borders and corners are not distorted. Grid tracks have fixed sizes, so
    // this does not move any other card.
    if (resizesWidth) {
      from['width'] = `${oldRect.width}px`;
      to['width'] = `${newRect.width}px`;
    }
    moves.push({card, from, to});
  }

  for (const {card, from, to} of moves) {
    const animation = card.animate(
        [from, to], {duration: FLIP_DURATION_MS, easing: FLIP_EASING});
    activeAnimations.add(animation);
    const untrack = () => activeAnimations.delete(animation);
    animation.addEventListener('finish', untrack);
    animation.addEventListener('cancel', untrack);
  }
}

/**
 * Returns the distance from (`gx`, `gy`), in grid coordinates, to the center
 * of the CSS Grid area that `dragKey` occupies under the candidate `order`.
 */
export function simulateSlotDistance(
    order: string[], dragKey: string, cols: number, gx: number, gy: number,
    spans: Map<string, WidgetSpan>, rowHeight: number, columnWidth: number,
    isRtl: boolean, gapWidth: number): number {
  const placement =
      cols > 0 ? placeGridItems(order, cols, spans).get(dragKey) : undefined;
  if (!placement) {
    return Number.POSITIVE_INFINITY;
  }
  const {row, col, colSpan, rowSpan} = placement;
  const visualCol = isRtl ? cols - col - colSpan : col;
  const cx = visualCol * (columnWidth + gapWidth) +
      (colSpan * columnWidth + (colSpan - 1) * gapWidth) / 2;
  const cy = row * (rowHeight + gapWidth) +
      (rowSpan * rowHeight + (rowSpan - 1) * gapWidth) / 2;
  return Math.hypot(gx - cx, gy - cy);
}

/**
 * Returns the order that moves `dragKey` into the slot closest to
 * (`gx`, `gy`), or null if it should stay where it is. Another slot only wins
 * once it is closer than the current one by at least DRAG_SWITCH_PX.
 */
export function findBestOrder(
    order: string[], dragKey: string, cols: number, gx: number, gy: number,
    spans: Map<string, WidgetSpan>, rowHeight: number, columnWidth: number,
    isRtl: boolean, gapWidth: number): string[]|null {
  const distanceFor = (candidate: string[]) => {
    return simulateSlotDistance(
        candidate, dragKey, cols, gx, gy, spans, rowHeight, columnWidth, isRtl,
        gapWidth);
  };

  const others = order.filter(key => key !== dragKey);
  let best: string[]|null = null;
  let bestDistance = Number.POSITIVE_INFINITY;
  for (let i = 0; i <= others.length; i++) {
    const candidate = others.toSpliced(i, 0, dragKey);
    const distance = distanceFor(candidate);
    if (distance < bestDistance) {
      best = candidate;
      bestDistance = distance;
    }
  }

  const switchDistance = distanceFor(order) - DRAG_SWITCH_PX;
  return best && bestDistance <= switchDistance ? best : null;
}

export function isSameOrder(a: string[], b: string[]): boolean {
  return a.length === b.length && a.every((key, index) => key === b[index]);
}

/**
 * Returns `order` without keys missing from `keys`, followed by any keys of
 * `keys` that `order` did not contain yet.
 */
export function reconcileOrder(order: string[], keys: string[]): string[] {
  const keySet = new Set(keys);
  const reconciled = order.filter(key => keySet.has(key));
  const known = new Set(reconciled);
  return [...reconciled, ...keys.filter(key => !known.has(key))];
}

/**
 * Manages pointer-driven card lifting, slot simulation, FLIP neighbor glides,
 * edge auto-scrolling, and drop settling for the widget platform grid. The
 * host renders the reported `DragState` and applies committed orders.
 */
export class WidgetDragController {
  private host_: WidgetDragHost;
  // Window listeners that only exist while a pointer is down on a card.
  private dragEventTracker_: EventTracker = new EventTracker();
  // Window listeners that only exist from the moment a drag is cancelled with
  // its pointer still down until that pointer is released.
  private releaseEventTracker_: EventTracker = new EventTracker();
  // Ends the suppression of text selection and of the next click that
  // outlives such a drag, or null if there is none.
  private endPointerHold_: (() => void)|null = null;
  private flipRects_: Map<HTMLElement, DOMRect>|null = null;
  private flipAnimations_: Set<Animation> = new Set();
  private savedBodyCursor_: string|null = null;
  private savedBodyUserSelect_: string|null = null;
  private savedGridMinHeight_: string|null = null;
  private dragSession_: ActiveDragSession|null = null;
  private draggedKey_: string|null = null;
  private dragPhase_: DragPhase = 'idle';
  // Effective spans of the dragged card, mirrored by the host's placeholder.
  private draggedColSpan_: number = 1;
  private draggedRowSpan_: number = 1;
  private previewOrder_: string[]|null = null;
  private autoScroller_: WidgetAutoScroller = new WidgetAutoScroller(
      {
        edgePx: AUTO_SCROLL_EDGE_PX,
        minStepPx: AUTO_SCROLL_MIN_PX_PER_FRAME,
        maxStepPx: AUTO_SCROLL_MAX_PX_PER_FRAME,
        minDragPx: AUTO_SCROLL_MIN_DRAG_PX,
      },
      () => this.scheduleDragFrame_());

  constructor(host: WidgetDragHost) {
    this.host_ = host;
  }

  /** Key of the lifted (or settling) card, or null when idle. */
  get activeKey(): string|null {
    return this.draggedKey_;
  }

  get previewOrder(): string[]|null {
    return this.previewOrder_;
  }

  // Prevent native HTML5 dragging from interfering with pointer-driven card
  // lifting, while keeping native link, input, and text-selection drags on
  // non-draggable module content intact.
  onCardDragstart(e: DragEvent) {
    const card = e.currentTarget as HTMLElement;
    if ((this.dragSession_ && this.dragPhase_ !== 'dropping') ||
        this.canStartDrag_(e, card)) {
      e.preventDefault();
    }
  }

  onCardPointerdown(e: PointerEvent) {
    if (e.button !== 0 || !e.isPrimary || this.dragSession_) {
      return;
    }
    const card = e.currentTarget as HTMLElement;
    if (!this.canStartDrag_(e, card)) {
      return;
    }
    const key = card.dataset['moduleId']!;
    const visibleKeys = this.host_.getVisibleKeys();
    this.endPointerHold_?.();

    this.dragSession_ = {
      key,
      card,
      pointerId: e.pointerId,
      startOrder: [...visibleKeys],
      pendingCommitOrder: null,
      sx: e.clientX,
      sy: e.clientY,
      px: e.clientX,
      py: e.clientY,
      started: false,
      hasPointerCapture: false,
      startRect: null,
      offX: 0,
      offY: 0,
      isRtl: false,
      spans: new Map(),
      rowHeight: 0,
      gridLeft: 0,
      scrollContainer: null,
      gridTopDoc: 0,
      lastPx: NaN,
      lastPy: NaN,
      lastScrollTop: NaN,
      rafId: 0,
      frameFallbackTimer: 0,
      liftRafId: 0,
      dropTimer: 0,
      disarmClick: null,
    };

    const tracker = this.dragEventTracker_;
    tracker.add(
        window, 'pointermove',
        (ev: PointerEvent) => this.onDragPointerMove_(ev));
    tracker.add(
        window, 'pointerup', (ev: PointerEvent) => this.onDragPointerUp_(ev));
    tracker.add(
        window, 'pointercancel', (ev: PointerEvent) => this.onDragCancel_(ev));
    // Cached drag geometry is stale after a resize, and a pointer release
    // outside of a blurred window may never be delivered.
    tracker.add(window, 'blur', () => this.endDrag_(/* commit= */ false));
    tracker.add(window, 'resize', () => this.endDrag_(/* commit= */ false));
    // Listen in the capture phase so an Escape that cancels the drag can be
    // kept from every other listener.
    tracker.add(
        window, 'keydown', (ev: KeyboardEvent) => this.onDragKeydown_(ev),
        /* capture= */ true);
  }

  /**
   * Syncs an in-progress drag session with the latest visible keys: the drag
   * is aborted if the dragged card is gone, otherwise additions and removals
   * are applied to the start, pending and preview orders.
   */
  syncVisibleKeys(keys: string[]) {
    const session = this.dragSession_;
    if (!session) {
      return;
    }
    if (!keys.includes(session.key)) {
      this.abort();
      return;
    }

    session.startOrder = reconcileOrder(session.startOrder, keys);
    if (session.pendingCommitOrder) {
      session.pendingCommitOrder =
          reconcileOrder(session.pendingCommitOrder, keys);
    }
    if (this.previewOrder_) {
      const previewOrder = reconcileOrder(this.previewOrder_, keys);
      if (!isSameOrder(previewOrder, this.previewOrder_)) {
        this.previewOrder_ = previewOrder;
        this.notifyState_();
      }
    }
  }

  /** Called by the host after it re-renders to play pending FLIP glides. */
  onHostUpdated() {
    if (this.flipRects_ && this.flipRects_.size > 0) {
      this.playFlipAnimations_();
    }
  }

  /**
   * Immediately tears down any drag without settling or committing an order.
   */
  abort() {
    const session = this.dragSession_;
    if (session) {
      this.dragEventTracker_.removeAll();
      this.releasePointerCapture_(session);
      this.cancelDragFrames_(session);
      if (session.dropTimer) {
        WindowProxy.getInstance().clearTimeout(session.dropTimer);
        session.dropTimer = 0;
      }
      if (session.disarmClick) {
        session.disarmClick();
        session.disarmClick = null;
      }
      this.clearCardFloatingStyles_(session.card);
    }
    this.endPointerHold_?.();
    this.setGridMinHeight_(null);
    this.cancelFlipAnimations();
    this.setBodyDragging_(false);
    this.clearDragState_();
  }

  destroy() {
    this.abort();
    this.autoScroller_.stop();
  }

  /**
   * Cancels any FLIP glides still running from a drag reorder and drops any
   * that are pending.
   */
  cancelFlipAnimations() {
    this.flipRects_ = null;
    for (const animation of this.flipAnimations_) {
      animation.cancel();
    }
    this.flipAnimations_.clear();
  }

  private notifyState_() {
    this.host_.onDragStateChanged({
      draggedKey: this.draggedKey_,
      dragPhase: this.dragPhase_,
      draggedColSpan: this.draggedColSpan_,
      draggedRowSpan: this.draggedRowSpan_,
      previewOrder: this.previewOrder_ ? [...this.previewOrder_] : null,
    });
  }

  private canStartDrag_(e: Event, card: HTMLElement): boolean {
    const key = card.dataset['moduleId'];
    if (!key || this.host_.getVisibleKeys().length < 2 ||
        card.hasAttribute('resizing')) {
      return false;
    }
    return this.isDraggableTarget_(e, card);
  }

  private isDraggableTarget_(e: Event, card: HTMLElement): boolean {
    const target = e.composedPath()[0];
    if (!(target instanceof Element)) {
      return false;
    }
    if (target === card) {
      return true;
    }
    const root = target.getRootNode();
    // Outer frame owned by `<ntp-module-wrapper>` (e.g. `#moduleElement`
    // padding around the slotted module and `#dragGrip`). Resizing from the
    // corner handle is owned by `<ntp-module-wrapper>`.
    if (card.shadowRoot && root === card.shadowRoot) {
      return !target.closest('#resizeHandle');
    }
    // Empty space in a module's shared `<ntp-module-header>` bar. Checking
    // only `#titleContainer` and `#headerSpacer` keeps `#title` selectable and
    // excludes `#menuButton`, `#actionMenu`, and slotted icons or actions.
    return root instanceof ShadowRoot &&
        root.host.localName === 'ntp-module-header' &&
        (target.id === 'titleContainer' || target.id === 'headerSpacer');
  }

  private suppressNextClick_(): () => void {
    const kill = (ev: MouseEvent) => {
      ev.stopPropagation();
      ev.preventDefault();
    };
    window.addEventListener('click', kill, {capture: true, once: true});
    return () => {
      WindowProxy.getInstance().setTimeout(() => {
        window.removeEventListener('click', kill, {capture: true});
      }, 0);
    };
  }

  /**
   * Keeps text selection and the next click suppressed after `session` was
   * cancelled while its pointer is still down, until that pointer is released
   * or the window is blurred. Otherwise moving the pointer would select text,
   * and releasing it would click whatever is under it.
   */
  private holdUntilPointerRelease_(session: ActiveDragSession) {
    const disarmClick = session.disarmClick;
    session.disarmClick = null;
    const savedUserSelect = document.body.style.userSelect;
    document.body.style.userSelect = 'none';

    const tracker = this.releaseEventTracker_;
    const endHold = () => {
      this.endPointerHold_ = null;
      tracker.removeAll();
      document.body.style.userSelect = savedUserSelect;
      disarmClick?.();
    };
    const onPointerEnd = (e: PointerEvent) => {
      if (e.pointerId === session.pointerId) {
        endHold();
      }
    };
    this.endPointerHold_ = endHold;
    tracker.add(window, 'pointerup', onPointerEnd);
    tracker.add(window, 'pointercancel', onPointerEnd);
    // Also end the hold on any subsequent pointerdown in case a release outside
    // the window was missed.
    tracker.add(window, 'pointerdown', endHold, /* capture= */ true);
    tracker.add(window, 'blur', endHold);
  }

  private setBodyDragging_(dragging: boolean) {
    if (dragging) {
      if (this.savedBodyCursor_ === null) {
        this.savedBodyCursor_ = document.body.style.cursor;
        this.savedBodyUserSelect_ = document.body.style.userSelect;
      }
      document.body.style.cursor = 'grabbing';
      document.body.style.userSelect = 'none';
    } else if (this.savedBodyCursor_ !== null) {
      document.body.style.cursor = this.savedBodyCursor_;
      document.body.style.userSelect = this.savedBodyUserSelect_ ?? '';
      this.savedBodyCursor_ = null;
      this.savedBodyUserSelect_ = null;
    }
  }

  private setGridMinHeight_(heightPx: number|null) {
    const grid = this.host_.getGrid();
    if (heightPx !== null) {
      if (this.savedGridMinHeight_ === null) {
        this.savedGridMinHeight_ = grid.style.minHeight;
      }
      grid.style.minHeight = `${heightPx}px`;
    } else if (this.savedGridMinHeight_ !== null) {
      grid.style.minHeight = this.savedGridMinHeight_;
      this.savedGridMinHeight_ = null;
    }
  }

  private clearCardFloatingStyles_(card: HTMLElement) {
    // Remove floating/dropping attributes before clearing inline positioning so
    // the card never exists as `position: fixed` with `left: auto` or starts a
    // reverse transform transition before Lit flushes its async update.
    card.removeAttribute('dropping');
    card.removeAttribute('lifted');
    card.removeAttribute('drag-floating');
    card.style.left = '';
    card.style.top = '';
    card.style.width = '';
    card.style.height = '';
    card.style.transform = '';
  }

  private onDragPointerMove_(e: PointerEvent) {
    const session = this.dragSession_;
    if (!session || e.pointerId !== session.pointerId) {
      return;
    }
    session.px = e.clientX;
    session.py = e.clientY;
    if (!session.started) {
      if (Math.hypot(session.px - session.sx, session.py - session.sy) <
          DRAG_THRESHOLD_PX) {
        return;
      }
      this.startLift_(session);
      this.scheduleDragFrame_();
      return;
    }
    // Track the cursor immediately on the compositor layer so the card never
    // lags a frame behind pointer movement while slot simulation waits for
    // the next animation frame.
    this.applyDragTransform_(session);
    this.scheduleDragFrame_();
    this.autoScroller_.update(session.py);
  }

  private onDragPointerUp_(e: PointerEvent) {
    if (e.pointerId === this.dragSession_?.pointerId) {
      this.endDrag_(/* commit= */ true);
    }
  }

  private onDragCancel_(e: PointerEvent) {
    if (e.pointerId === this.dragSession_?.pointerId) {
      this.endDrag_(/* commit= */ false);
    }
  }

  private onDragKeydown_(e: KeyboardEvent) {
    // `started` is only true while the card is lifted and follows the pointer.
    if (e.key !== 'Escape' || e.altKey || e.ctrlKey || e.metaKey ||
        e.shiftKey || e.isComposing || !this.dragSession_?.started) {
      return;
    }
    e.preventDefault();
    e.stopImmediatePropagation();
    this.endDrag_(/* commit= */ false, /* pointerDown= */ true);
  }

  private onLostPointerCapture_(e: PointerEvent) {
    const session = this.dragSession_;
    if (!session?.started || !session.hasPointerCapture ||
        e.target !== e.currentTarget || e.pointerId !== session.pointerId) {
      return;
    }
    session.hasPointerCapture = false;
    this.endDrag_(/* commit= */ false);
  }

  private releasePointerCapture_(session: ActiveDragSession) {
    if (!session.hasPointerCapture) {
      return;
    }
    session.hasPointerCapture = false;
    const grid = this.host_.getGrid();
    if (grid.hasPointerCapture(session.pointerId)) {
      grid.releasePointerCapture(session.pointerId);
    }
  }

  private startLift_(session: ActiveDragSession) {
    // Cancel any in-flight resize or drag glide before measuring `card` so its
    // locked floating rect reflects its settled layout, not an intermediate
    // glide.
    this.host_.onBeforeDragLift?.();
    this.cancelFlipAnimations();
    const card = session.card;
    const rect = card.getBoundingClientRect();
    session.started = true;
    session.startRect = rect;
    session.offX = session.sx - rect.left;
    session.offY = session.sy - rect.top;

    // Measure everything the per-frame slot simulation needs once, before any
    // style is written. Card spans, the row height and the grid's position
    // in the scrolled content do not change while cards are merely reordered.
    session.isRtl = isRTL();
    const grid = this.host_.getGrid();
    const gridRect = grid.getBoundingClientRect();
    session.gridLeft = gridRect.left;
    session.scrollContainer = findScrollContainer(grid);
    session.gridTopDoc = gridRect.top + this.getScrollTop_(session);
    this.autoScroller_.start(session.scrollContainer, session.sy);
    session.spans =
        this.host_.getCardSpans(Math.max(1, this.host_.getActiveColumnCount()));
    session.rowHeight = this.host_.getRowHeight();
    const dragSpan = session.spans.get(session.key);
    this.draggedColSpan_ = dragSpan?.colSpan ?? 1;
    this.draggedRowSpan_ = dragSpan?.rowSpan ?? 1;

    // Lock the grid's minimum height before taking the card out of flow so
    // removing the card (before Lit inserts `.drag-placeholder`) or a tighter
    // drag preview never collapses the grid and clamps the scroll container.
    this.setGridMinHeight_(gridRect.height);

    // Capture the pointer on the grid so that, until the drop, hover and
    // active states and the cursor come from the grid alone instead of
    // whatever is under the pointer, while wheel scrolling keeps working.
    try {
      grid.setPointerCapture(session.pointerId);
      session.hasPointerCapture = true;
      this.dragEventTracker_.add(
          grid, 'lostpointercapture',
          (ev: PointerEvent) => this.onLostPointerCapture_(ev));
    } catch {
      // The pointer may not be active (e.g. synthetic events or already
      // released).
    }

    // Lift the actual live module card directly under the cursor so Shadow
    // DOM contents, images, and state remain intact without cloning. Apply
    // `drag-floating` synchronously before `left`/`top` so the card is already
    // `position: fixed` (never `position: relative` shifted by viewport coords)
    // before Lit flushes, and lock its size since `<ntp-module-wrapper>` fills
    // its container (`100%`).
    card.toggleAttribute('drag-floating', true);
    card.style.left = `${rect.left}px`;
    card.style.top = `${rect.top}px`;
    card.style.width = `${rect.width}px`;
    card.style.height = `${rect.height}px`;
    this.applyDragTransform_(session);

    // Start a transient preview of the visible order; the host's canonical
    // order is untouched until the drop settles.
    this.previewOrder_ = [...session.startOrder];
    this.draggedKey_ = session.key;
    this.dragPhase_ = 'lifting';
    this.setBodyDragging_(true);
    // Clear any text selection started before the pointer crossed
    // DRAG_THRESHOLD_PX.
    window.getSelection()?.removeAllRanges();
    session.disarmClick = this.suppressNextClick_();
    this.notifyState_();

    session.liftRafId = requestAnimationFrame(() => {
      session.liftRafId = 0;
      if (this.dragSession_ === session && session.started) {
        this.dragPhase_ = 'lifted';
        this.notifyState_();
      }
    });
  }

  private applyDragTransform_(session: ActiveDragSession) {
    session.card.style.transform =
        `translate3d(${session.px - session.sx}px, ` +
        `${session.py - session.sy}px, 0)`;
  }

  private scheduleDragFrame_() {
    const session = this.dragSession_;
    if (!session || session.rafId) {
      return;
    }
    session.rafId = requestAnimationFrame(() => {
      session.rafId = 0;
      this.clearFrameFallbackTimer_(session);
      this.updateDragFrame_();
    });
    session.frameFallbackTimer = WindowProxy.getInstance().setTimeout(() => {
      session.frameFallbackTimer = 0;
      if (!session.rafId) {
        return;
      }
      cancelAnimationFrame(session.rafId);
      session.rafId = 0;
      this.updateDragFrame_();
    }, FRAME_FALLBACK_MS);
  }

  private clearFrameFallbackTimer_(session: ActiveDragSession) {
    if (session.frameFallbackTimer) {
      WindowProxy.getInstance().clearTimeout(session.frameFallbackTimer);
      session.frameFallbackTimer = 0;
    }
  }

  private getScrollTop_(session: ActiveDragSession): number {
    return session.scrollContainer ? session.scrollContainer.scrollTop :
                                     window.scrollY;
  }

  /**
   * Moves the lifted card under the pointer and reorders its neighbors in the
   * drag preview once the card is closer to another slot than to its current
   * one.
   */
  private updateDragFrame_() {
    const session = this.dragSession_;
    if (!session || !session.started || !session.startRect ||
        !this.previewOrder_) {
      return;
    }

    // Nothing to do unless the pointer or the page moved since the last frame.
    const scrollTop = this.getScrollTop_(session);
    if (session.px === session.lastPx && session.py === session.lastPy &&
        scrollTop === session.lastScrollTop) {
      return;
    }
    session.lastPx = session.px;
    session.lastPy = session.py;
    session.lastScrollTop = scrollTop;

    this.applyDragTransform_(session);

    // Center of the lifted card relative to the grid's top-left corner.
    const gx = session.px - session.offX + session.startRect.width / 2 -
        session.gridLeft;
    const gy = session.py - session.offY + session.startRect.height / 2 -
        (session.gridTopDoc - scrollTop);
    const nextOrder = findBestOrder(
        this.previewOrder_, session.key,
        Math.max(1, this.host_.getActiveColumnCount()), gx, gy, session.spans,
        session.rowHeight, this.host_.getColumnWidth(), session.isRtl,
        this.host_.getGapWidth());
    if (nextOrder) {
      this.captureFlipRects_();
      this.previewOrder_ = nextOrder;
      this.notifyState_();
    }
  }

  private cancelDragFrames_(session: ActiveDragSession) {
    if (session.rafId) {
      cancelAnimationFrame(session.rafId);
      session.rafId = 0;
    }
    this.clearFrameFallbackTimer_(session);
    this.autoScroller_.stop();
    if (session.liftRafId) {
      cancelAnimationFrame(session.liftRafId);
      session.liftRafId = 0;
    }
  }

  /**
   * Ends the pointer interaction. When `commit` is true the card is dropped
   * into the slot under the pointer; otherwise the order from before the drag
   * is restored. Either way the card then settles into its slot. `pointerDown`
   * is whether the pointer that dragged the card is still down.
   */
  private endDrag_(commit: boolean, pointerDown: boolean = false) {
    const session = this.dragSession_;
    if (!session) {
      return;
    }
    this.dragEventTracker_.removeAll();
    this.releasePointerCapture_(session);

    if (!session.started) {
      // The pointer never crossed the drag threshold.
      this.dragSession_ = null;
      return;
    }

    this.cancelDragFrames_(session);
    if (commit) {
      this.updateDragFrame_();
      // Keep the preview while the card settles; the host is only asked to
      // apply the new order once the drop has finished.
      const order = this.previewOrder_;
      session.pendingCommitOrder =
          order && !isSameOrder(order, session.startOrder) ? [...order] : null;
    } else {
      session.pendingCommitOrder = null;
      this.restoreStartOrder_(session);
    }

    session.started = false;
    this.setBodyDragging_(false);
    if (pointerDown) {
      this.holdUntilPointerRelease_(session);
    } else if (session.disarmClick) {
      session.disarmClick();
      session.disarmClick = null;
    }
    void this.settleDrop_(session);
  }

  private restoreStartOrder_(session: ActiveDragSession) {
    const current = this.previewOrder_;
    if (!current || isSameOrder(current, session.startOrder)) {
      return;
    }
    this.captureFlipRects_();
    this.previewOrder_ = [...session.startOrder];
    this.notifyState_();
  }

  private async settleDrop_(session: ActiveDragSession) {
    await this.host_.getUpdateComplete();
    if (this.dragSession_ !== session) {
      return;
    }
    const placeholder = this.host_.getPlaceholder();
    if (!placeholder || !session.startRect || this.prefersReducedMotion_()) {
      this.finishDrop_(session);
      return;
    }
    const dest = placeholder.getBoundingClientRect();
    this.dragPhase_ = 'dropping';
    // Apply `dropping` synchronously and flush style before setting the settle
    // transform so the CSS `transition: transform` is active on this frame.
    session.card.toggleAttribute('dropping', true);
    session.card.getBoundingClientRect();
    this.notifyState_();
    session.card.style.transform =
        `translate3d(${dest.left - session.startRect.left}px, ` +
        `${dest.top - session.startRect.top}px, 0)`;
    session.dropTimer = WindowProxy.getInstance().setTimeout(() => {
      session.dropTimer = 0;
      this.finishDrop_(session);
    }, DROP_SETTLE_MS);
  }

  private finishDrop_(session: ActiveDragSession) {
    if (this.dragSession_ !== session) {
      return;
    }

    // Skip committing if the dropped order already matches the host's visible
    // order (e.g. the host reordered or removed cards while settling).
    const pending = session.pendingCommitOrder;
    const committedOrder =
        pending && !isSameOrder(pending, this.host_.getVisibleKeys()) ?
        pending :
        null;

    this.clearCardFloatingStyles_(session.card);
    this.setGridMinHeight_(null);
    this.clearDragState_();

    // The host owns the order: ask it to apply the dropped order.
    if (committedOrder) {
      this.host_.onOrderCommitted(committedOrder, session.key);
    }
  }

  /** Drops the drag preview so the host-provided order renders again. */
  private clearDragState_() {
    const wasActive = this.draggedKey_ !== null || this.dragPhase_ !== 'idle' ||
        this.previewOrder_ !== null;
    this.dragSession_ = null;
    this.draggedKey_ = null;
    this.dragPhase_ = 'idle';
    this.draggedColSpan_ = 1;
    this.draggedRowSpan_ = 1;
    this.previewOrder_ = null;
    if (wasActive) {
      this.notifyState_();
    }
  }

  // ---- FLIP neighbor glide animations ----

  private prefersReducedMotion_(): boolean {
    return WindowProxy.getInstance()
        .matchMedia('(prefers-reduced-motion: reduce)')
        .matches;
  }

  private captureFlipRects_() {
    if (this.prefersReducedMotion_()) {
      this.flipRects_ = null;
      return;
    }
    this.flipRects_ = this.host_.captureFlipRects(this.dragSession_?.card);
  }

  private playFlipAnimations_() {
    const rects = this.flipRects_;
    this.flipRects_ = null;
    if (!rects || this.prefersReducedMotion_()) {
      return;
    }
    playFlipAnimations(rects, this.flipAnimations_);
  }
}
