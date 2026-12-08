// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {EventTracker} from 'chrome://resources/js/event_tracker.js';
import {isRTL} from 'chrome://resources/js/util.js';

import {WindowProxy} from '../../window_proxy.js';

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
const AUTO_SCROLL_EDGE_PX = 72;
const DEFAULT_CARD_HEIGHT_PX = 280;

// Interactive elements inside slotted modules that keep normal pointer clicks
// instead of initiating a card drag.
const INTERACTIVE_SELECTOR =
    'a, button, input, textarea, select, cr-button, cr-icon-button, ' +
    'cr-chip, cr-action-menu, cr-dialog, [role="button"], [role="link"], ' +
    '[role="menuitem"], [role="tab"], [contenteditable="true"]';

export type DragPhase = 'idle'|'lifting'|'lifted'|'dropping';

export interface DragState {
  draggedKey: string|null;
  dragPhase: DragPhase;
  draggedCardHeight: number;
  // Transient visual order of the visible cards. Non-null only while a drag
  // is lifted or settling.
  previewOrder: string[]|null;
}

export interface WidgetDragHost {
  getGrid(): HTMLElement;
  getCards(): NodeListOf<HTMLElement>;
  getPlaceholder(): HTMLElement|null;
  getVisibleKeys(): string[];
  getActiveColumnCount(): number;
  getColumnWidth(): number;
  getGapWidth(): number;
  getUpdateComplete(): Promise<boolean>;
  onDragStateChanged(state: DragState): void;
  onOrderCommitted(order: string[]): void;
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
  startRect: DOMRect|null;
  offX: number;
  offY: number;
  // Geometry measured once when the card is lifted.
  isRtl: boolean;
  heights: Map<string, number>;
  gridLeft: number;
  // Top of the grid in document coordinates, so it survives auto-scrolling.
  gridTopDoc: number;
  // Inputs of the last slot simulation, used to skip redundant frames.
  lastPx: number;
  lastPy: number;
  lastScrollY: number;
  rafId: number;
  scrollRafId: number;
  liftRafId: number;
  dropTimer: number;
  disarmClick: (() => void)|null;
}

/**
 * Returns the distance from (`gx`, `gy`), in grid coordinates, to the center
 * of the CSS Grid slot that `dragKey` occupies under the candidate `order`.
 * Uses real measured module heights so variable-height modules compute exact
 * row offsets.
 */
export function simulateSlotDistance(
    order: string[], dragKey: string, cols: number, gx: number, gy: number,
    heights: Map<string, number>, columnWidth: number, isRtl: boolean,
    gapWidth: number): number {
  const dragIdx = order.indexOf(dragKey);
  if (dragIdx === -1 || cols <= 0) {
    return Number.POSITIVE_INFINITY;
  }
  const targetRow = Math.floor(dragIdx / cols);
  const colInRow = dragIdx % cols;
  const visualCol = isRtl ? cols - 1 - colInRow : colInRow;

  let rowTop = 0;
  for (let r = 0; r < targetRow; r++) {
    let maxH = 0;
    for (let c = 0; c < cols; c++) {
      const k = order[r * cols + c];
      if (k) {
        maxH = Math.max(maxH, heights.get(k) ?? DEFAULT_CARD_HEIGHT_PX);
      }
    }
    rowTop += maxH + gapWidth;
  }

  const dragH = heights.get(dragKey) ?? DEFAULT_CARD_HEIGHT_PX;
  const cx = visualCol * (columnWidth + gapWidth) + columnWidth / 2;
  const cy = rowTop + dragH / 2;
  return Math.hypot(gx - cx, gy - cy);
}

/**
 * Returns the order that moves `dragKey` into the slot closest to
 * (`gx`, `gy`), or null if it should stay where it is. Another slot only wins
 * once it is closer than the current one by at least DRAG_SWITCH_PX.
 */
export function findBestOrder(
    order: string[], dragKey: string, cols: number, gx: number, gy: number,
    heights: Map<string, number>, columnWidth: number, isRtl: boolean,
    gapWidth: number): string[]|null {
  const distanceFor = (candidate: string[]) => simulateSlotDistance(
      candidate, dragKey, cols, gx, gy, heights, columnWidth, isRtl, gapWidth);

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
  private flipRects_: Map<string, DOMRect>|null = null;
  private flipAnimations_: Set<Animation> = new Set();
  private savedBodyCursor_: string|null = null;
  private savedBodyUserSelect_: string|null = null;
  private dragSession_: ActiveDragSession|null = null;
  private draggedKey_: string|null = null;
  private dragPhase_: DragPhase = 'idle';
  private draggedCardHeight_: number = 0;
  private previewOrder_: string[]|null = null;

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

  // Prevent native HTML5 image/element dragging from interfering with
  // pointer-driven card lifting on non-interactive module surfaces.
  onCardDragstart(e: DragEvent) {
    const card = e.currentTarget as HTMLElement;
    for (const node of e.composedPath()) {
      if (node === card) {
        break;
      }
      if (node instanceof Element && node.matches('input, textarea')) {
        return;
      }
    }
    e.preventDefault();
  }

  onCardPointerdown(e: PointerEvent) {
    if (e.button !== 0 || !e.isPrimary || this.dragSession_) {
      return;
    }
    const card = e.currentTarget as HTMLElement;
    const key = card.dataset['moduleId'];
    const visibleKeys = this.host_.getVisibleKeys();
    if (!key || visibleKeys.length < 2) {
      return;
    }
    if (this.isInteractiveTarget_(e, card)) {
      return;
    }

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
      startRect: null,
      offX: 0,
      offY: 0,
      isRtl: false,
      heights: new Map(),
      gridLeft: 0,
      gridTopDoc: 0,
      lastPx: NaN,
      lastPy: NaN,
      lastScrollY: NaN,
      rafId: 0,
      scrollRafId: 0,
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
    this.flipRects_ = null;
    this.cancelFlipAnimations_();
    this.setBodyDragging_(false);
    this.clearDragState_();
  }

  destroy() {
    this.abort();
  }

  private notifyState_() {
    this.host_.onDragStateChanged({
      draggedKey: this.draggedKey_,
      dragPhase: this.dragPhase_,
      draggedCardHeight: this.draggedCardHeight_,
      previewOrder: this.previewOrder_ ? [...this.previewOrder_] : null,
    });
  }

  private isInteractiveTarget_(e: PointerEvent, card: HTMLElement): boolean {
    for (const node of e.composedPath()) {
      if (node === card) {
        break;
      }
      if (node instanceof Element && node.matches(INTERACTIVE_SELECTOR)) {
        return true;
      }
    }
    return false;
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

  private clearCardFloatingStyles_(card: HTMLElement) {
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
    }
    this.scheduleDragFrame_();
    if (!session.scrollRafId) {
      session.scrollRafId = requestAnimationFrame(() => this.autoScroll_());
    }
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

  private startLift_(session: ActiveDragSession) {
    const card = session.card;
    const rect = card.getBoundingClientRect();
    session.started = true;
    session.startRect = rect;
    session.offX = session.sx - rect.left;
    session.offY = session.sy - rect.top;

    // Measure everything the per-frame slot simulation needs once, before any
    // style is written. Card heights and the grid's document position do not
    // change while cards are merely reordered.
    session.isRtl = isRTL();
    const gridRect = this.host_.getGrid().getBoundingClientRect();
    session.gridLeft = gridRect.left;
    session.gridTopDoc = gridRect.top + window.scrollY;
    for (const other of this.host_.getCards()) {
      const otherKey = other.dataset['moduleId'];
      if (otherKey && other.offsetHeight > 0) {
        session.heights.set(otherKey, other.offsetHeight);
      }
    }
    const cardHeight = card.offsetHeight || rect.height;
    session.heights.set(session.key, cardHeight);
    this.draggedCardHeight_ = cardHeight;

    // Lift the actual live module card directly under the cursor so Shadow
    // DOM contents, images, and state remain intact without cloning.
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
      this.updateDragFrame_();
    });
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
    const scrollY = window.scrollY;
    if (session.px === session.lastPx && session.py === session.lastPy &&
        scrollY === session.lastScrollY) {
      return;
    }
    session.lastPx = session.px;
    session.lastPy = session.py;
    session.lastScrollY = scrollY;

    this.applyDragTransform_(session);

    // Center of the lifted card relative to the grid's top-left corner.
    const gx = session.px - session.offX + session.startRect.width / 2 -
        session.gridLeft;
    const gy = session.py - session.offY + session.startRect.height / 2 -
        (session.gridTopDoc - scrollY);
    const nextOrder = findBestOrder(
        this.previewOrder_, session.key,
        Math.max(1, this.host_.getActiveColumnCount()), gx, gy, session.heights,
        this.host_.getColumnWidth(), session.isRtl, this.host_.getGapWidth());
    if (nextOrder) {
      this.captureFlipRects_();
      this.previewOrder_ = nextOrder;
      this.notifyState_();
    }
  }

  private autoScroll_() {
    const session = this.dragSession_;
    if (!session) {
      return;
    }
    session.scrollRafId = 0;
    if (!session.started) {
      return;
    }
    const vh = window.innerHeight;
    const dy = session.py < AUTO_SCROLL_EDGE_PX ?
        -Math.ceil((AUTO_SCROLL_EDGE_PX - session.py) / 6) :
        session.py > vh - AUTO_SCROLL_EDGE_PX ?
        Math.ceil((session.py - (vh - AUTO_SCROLL_EDGE_PX)) / 6) :
        0;
    if (dy !== 0) {
      window.scrollBy(0, dy);
      this.scheduleDragFrame_();
      session.scrollRafId = requestAnimationFrame(() => this.autoScroll_());
    }
  }

  private cancelDragFrames_(session: ActiveDragSession) {
    if (session.rafId) {
      cancelAnimationFrame(session.rafId);
      session.rafId = 0;
    }
    if (session.scrollRafId) {
      cancelAnimationFrame(session.scrollRafId);
      session.scrollRafId = 0;
    }
    if (session.liftRafId) {
      cancelAnimationFrame(session.liftRafId);
      session.liftRafId = 0;
    }
  }

  /**
   * Ends the pointer interaction. When `commit` is true the card is dropped
   * into the slot under the pointer; otherwise the order from before the drag
   * is restored. Either way the card then settles into its slot.
   */
  private endDrag_(commit: boolean) {
    const session = this.dragSession_;
    if (!session) {
      return;
    }
    this.dragEventTracker_.removeAll();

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
    if (session.disarmClick) {
      session.disarmClick();
      session.disarmClick = null;
    }
    this.setBodyDragging_(false);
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
    this.clearDragState_();

    // The host owns the order: ask it to apply the dropped order.
    if (committedOrder) {
      this.host_.onOrderCommitted(committedOrder);
    }
  }

  /** Drops the drag preview so the host-provided order renders again. */
  private clearDragState_() {
    const wasActive = this.draggedKey_ !== null || this.dragPhase_ !== 'idle' ||
        this.previewOrder_ !== null;
    this.dragSession_ = null;
    this.draggedKey_ = null;
    this.dragPhase_ = 'idle';
    this.draggedCardHeight_ = 0;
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
    const rects = new Map<string, DOMRect>();
    for (const card of this.host_.getCards()) {
      const key = card.dataset['moduleId'];
      if (key && key !== this.draggedKey_) {
        rects.set(key, card.getBoundingClientRect());
      }
    }
    this.flipRects_ = rects;
  }

  private cancelFlipAnimations_() {
    for (const animation of this.flipAnimations_) {
      animation.cancel();
    }
    this.flipAnimations_.clear();
  }

  private playFlipAnimations_() {
    const rects = this.flipRects_;
    this.flipRects_ = null;
    if (!rects || this.prefersReducedMotion_()) {
      return;
    }

    // `rects` holds where each card was last painted, including any glide
    // still in flight, so cancel those before reading the new layout.
    this.cancelFlipAnimations_();

    // Read every new position before starting any animation so the loop
    // never forces a synchronous layout.
    const moves: Array<{card: HTMLElement, dx: number, dy: number}> = [];
    for (const card of this.host_.getCards()) {
      const key = card.dataset['moduleId'] ?? '';
      const oldRect = rects.get(key);
      if (!oldRect || key === this.draggedKey_) {
        continue;
      }
      const newRect = card.getBoundingClientRect();
      const dx = oldRect.left - newRect.left;
      const dy = oldRect.top - newRect.top;
      if (Math.abs(dx) >= 0.5 || Math.abs(dy) >= 0.5) {
        moves.push({card, dx, dy});
      }
    }

    for (const {card, dx, dy} of moves) {
      const animation = card.animate(
          [{transform: `translate(${dx}px, ${dy}px)`}, {transform: 'none'}],
          {duration: FLIP_DURATION_MS, easing: FLIP_EASING});
      this.flipAnimations_.add(animation);
      const untrack = () => this.flipAnimations_.delete(animation);
      animation.addEventListener('finish', untrack);
      animation.addEventListener('cancel', untrack);
    }
  }
}
