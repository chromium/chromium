// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '../module_wrapper.js';

import {getInstance as getAnnouncerInstance} from 'chrome://resources/cr_elements/cr_a11y_announcer/cr_a11y_announcer.js';
import {EventTracker} from 'chrome://resources/js/event_tracker.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {loadTimeData} from '../../i18n_setup.js';
import {WindowProxy} from '../../window_proxy.js';
import type {ModuleInstance, ModuleWrapperElement, WidgetSpanChangedEvent} from '../module_wrapper.js';
import type {WidgetSpan} from '../widget_resize_controller.js';
import {clampWidgetColSpan, clampWidgetRowSpan} from '../widget_resize_controller.js';

import type {DragPhase, DragState} from './widget_drag_controller.js';
import {isSameOrder, pickOptimalColumns, placeGridItems, playFlipAnimations, reconcileOrder, WidgetDragController} from './widget_drag_controller.js';
import {getCss} from './widget_platform.css.js';
import {getHtml} from './widget_platform.html.js';

/**
 * @fileoverview NTP widget platform. `<ntp-widget-platform>` renders the
 * already-ordered modules provided by its parent in a flat CSS Grid whose
 * column count expands with the available viewport width, using
 * resizable `<ntp-module-wrapper>` cards spanning 1x1 up to 4x3 cells. Of the
 * columns that fit, the grid only uses as many as pack the cards best. It
 * holds no order state of its own.
 *
 * Cards can be reordered via direct-manipulation pointer drag-and-drop, driven
 * by `WidgetDragController`. The reordering is only a transient preview while
 * the drag is active; once a drop that changes the order settles, a
 * `widget-order-changed` event asks the parent to apply the new order.
 */

export const GRID_GAP_WIDTH = 8;
export const GRID_NARROW_COLUMN_WIDTH = 312;
export const GRID_ROW_HEIGHT = 360;

const MARGIN_WIDTH = 48;

export type WidgetOrderChangedEvent =
    CustomEvent<{moduleIds: string[], movedModuleId: string}>;

declare global {
  interface HTMLElementEventMap {
    'widget-order-changed': WidgetOrderChangedEvent;
  }
}

interface RenderEntry {
  key: string;
  instance: ModuleInstance;
}

export interface WidgetPlatformElement {
  $: {
    frame: HTMLElement,
    grid: HTMLElement,
  };
}

export class WidgetPlatformElement extends CrLitElement {
  static get is() {
    return 'ntp-widget-platform';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      moduleInstances: {type: Array},
      disabledModules: {type: Object},
      containerWidth: {type: Number},
      breakpointCols_: {type: Number},
      draggedKey_: {type: String},
      dragPhase_: {type: String},
      draggedColSpan_: {type: Number},
      draggedRowSpan_: {type: Number},
      dragPreviewOrder_: {type: Array},
    };
  }

  accessor moduleInstances: ModuleInstance[] = [];
  accessor disabledModules: {all: boolean, ids: string[]} = {
    all: true,
    ids: [],
  };
  accessor containerWidth: number|null = null;

  // Number of columns that fit the available width. Also the widest span a
  // card can be resized to.
  private accessor breakpointCols_: number = 1;
  protected accessor draggedKey_: string|null = null;
  private accessor dragPhase_: DragPhase = 'idle';
  // Effective spans of the dragged card, mirrored by the drag placeholder.
  private accessor draggedColSpan_: number = 1;
  private accessor draggedRowSpan_: number = 1;
  // Transient visual order of the visible modules (applied through CSS grid
  // `order`). Non-null only while a drag session is lifted or settling.
  private accessor dragPreviewOrder_: string[]|null = null;

  // Stable key per ModuleInstance, used as the Lit `repeat` identity so even
  // multi-instance modules keep their DOM across re-renders.
  private instanceKeys_: WeakMap<ModuleInstance, string> = new WeakMap();
  // Visible modules, in the order provided by `moduleInstances`.
  private visibleEntries_: RenderEntry[] = [];
  // Entries rendered in DOM order while dragging. Frozen at lift time (only
  // syncing additions and removals) so Lit never moves the lifted live card.
  private stableEntries_: RenderEntry[] = [];
  // Order held in CSS `order` between drop completion and the parent's async
  // Lit re-render of `moduleInstances`, preventing a 1-frame snap back to the
  // pre-drag DOM order.
  private pendingCommitOrder_: string[]|null = null;

  private activeColumnCount_: number = 0;
  private readonly defaultRowHeight_: number =
      loadTimeData.valueExists('widgetPlatformRowHeight') ?
      loadTimeData.getInteger('widgetPlatformRowHeight') :
      GRID_ROW_HEIGHT;
  // Where cards were painted before a layout-changing resize or post-drop
  // repack. Non-null only until they start gliding to their new positions.
  private resizeFlipRects_: Map<HTMLElement, DOMRect>|null = null;
  private pendingDropFlipRects_: Map<HTMLElement, DOMRect>|null = null;
  private resizeFlipAnimations_: Set<Animation> = new Set();
  private eventTracker_: EventTracker = new EventTracker();
  private dragController_: WidgetDragController = new WidgetDragController({
    getGrid: () => this.$.grid,
    captureFlipRects: (skip?: HTMLElement) => this.captureCardRects_(skip),
    getPlaceholder: () =>
        this.shadowRoot.querySelector<HTMLElement>('.drag-placeholder'),
    getVisibleKeys: () => this.visibleEntries_.map(entry => entry.key),
    getActiveColumnCount: () => this.activeColumnCount_,
    getColumnWidth: () => GRID_NARROW_COLUMN_WIDTH,
    getGapWidth: () => GRID_GAP_WIDTH,
    getCardSpans: (cols: number) => this.getCardSpans_(cols),
    getRowHeight:
        () => {
          return parseFloat(getComputedStyle(this.$.grid).gridAutoRows) ||
              this.defaultRowHeight_;
        },
    getUpdateComplete: () => this.updateComplete,
    onBeforeDragLift: () => this.cancelResizeFlip_(),
    onDragStateChanged: (state: DragState) => this.onDragStateChanged_(state),
    onOrderCommitted: (order: string[], movedKey: string) =>
        this.onOrderCommitted_(order, movedKey),
  });

  override connectedCallback() {
    super.connectedCallback();
    if (!this.style.getPropertyValue('--ntp-grid-row-height')) {
      this.style.setProperty(
          '--ntp-grid-row-height', `${this.defaultRowHeight_}px`);
    }
    this.eventTracker_.add(window, 'resize', () => {
      if (this.containerWidth === null) {
        const rects = this.captureResizeFlipRects_();
        if (this.recomputeLayout_() && rects) {
          void this.playPendingFlip_(rects);
        }
      }
    });
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.eventTracker_.removeAll();
    this.dragController_.destroy();
    this.pendingCommitOrder_ = null;
    this.pendingDropFlipRects_ = null;
    this.cancelResizeFlip_();
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    if (changedProperties.has('moduleInstances') ||
        changedProperties.has('disabledModules')) {
      this.pendingCommitOrder_ = null;
      this.rebuildVisibleEntries_();
      this.dragController_.syncVisibleKeys(
          this.visibleEntries_.map(entry => entry.key));
      this.syncStableEntries_();
    }

    if (changedProperties.has('moduleInstances') ||
        changedProperties.has('disabledModules') ||
        changedProperties.has('containerWidth')) {
      const dropRects = this.pendingDropFlipRects_;
      this.pendingDropFlipRects_ = null;
      const rects = dropRects ??
          (changedProperties.has('containerWidth') ?
               this.captureResizeFlipRects_() :
               null);
      const colsChanged = this.recomputeLayout_();
      // `dropRects` are captured without pre-checking `resizeFlipRects_` or
      // reduced motion (unlike `captureResizeFlipRects_`), so guard both here.
      if (colsChanged && rects && this.resizeFlipRects_ === null &&
          !this.prefersReducedMotion_()) {
        void this.playPendingFlip_(rects);
      }
    }
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    if (this.getSlottedElements_().length > 0) {
      this.recomputeLayout_();
      this.applySlottedStyles_();
    }
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);

    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;
    if (changedPrivateProperties.has('dragPreviewOrder_') ||
        changedProperties.has('moduleInstances') ||
        changedProperties.has('disabledModules')) {
      this.syncCardOrderStyles_();
    }
    if (changedPrivateProperties.has('dragPreviewOrder_') ||
        changedProperties.has('moduleInstances') ||
        changedProperties.has('disabledModules') ||
        changedProperties.has('containerWidth')) {
      this.applySlottedStyles_();
    }

    this.dragController_.onHostUpdated();
  }

  /** Exposed for tests to inspect current responsive column capacity. */
  get breakpointCols(): number {
    return this.breakpointCols_;
  }

  /**
   * Exposed for tests to inspect visible modules grouped by the grid column
   * they start in, including the transient order of an active drag.
   */
  get renderedColumns(): string[][] {
    const cols = this.activeColumnCount_;
    if (cols <= 0 || this.visibleEntries_.length === 0) {
      return [];
    }
    const idByKey = new Map(this.visibleEntries_.map(
        entry => [entry.key, entry.instance.descriptor.id]));
    const order = this.getActiveOrder_();
    const placements = placeGridItems(order, cols, this.getCardSpans_(cols));
    const grouped: string[][] = Array.from({length: cols}, () => []);
    for (const key of order) {
      const id = idByKey.get(key);
      const placement = placements.get(key);
      if (id !== undefined && placement) {
        grouped[placement.col]!.push(id);
      }
    }
    return grouped;
  }

  protected getRenderEntries_(): RenderEntry[] {
    return this.draggedKey_ !== null ? this.stableEntries_ :
                                       this.visibleEntries_;
  }

  protected isCardLifted_(key: string): boolean {
    return this.draggedKey_ === key && this.dragPhase_ === 'lifted';
  }

  protected isCardDropping_(key: string): boolean {
    return this.draggedKey_ === key && this.dragPhase_ === 'dropping';
  }

  protected getPlaceholderStyle_(): string {
    if (!this.draggedKey_) {
      return '';
    }
    const idx = this.getActiveOrder_().indexOf(this.draggedKey_);
    const orderPart = idx >= 0 ? `order: ${idx}; ` : '';
    return `${orderPart}grid-column: span ${this.draggedColSpan_}; ` +
        `grid-row: span ${this.draggedRowSpan_};`;
  }

  protected getMaxColSpan_(): number {
    return this.breakpointCols_;
  }

  /** Returns the effective, clamped span of every visible card. */
  private getCardSpans_(cols: number): Map<string, WidgetSpan> {
    return new Map(this.visibleEntries_.map(({key, instance}) => {
      return [
        key,
        {
          colSpan: clampWidgetColSpan(instance.colSpan ?? 1, cols),
          rowSpan: clampWidgetRowSpan(instance.rowSpan ?? 1),
        },
      ];
    }));
  }

  private getActiveOrder_(): string[] {
    return this.dragPreviewOrder_ ??
        this.visibleEntries_.map(entry => entry.key);
  }

  private syncCardOrderStyles_() {
    const order = this.dragPreviewOrder_ ?? this.pendingCommitOrder_;
    const cards = this.shadowRoot.querySelectorAll<HTMLElement>('.grid-item');
    for (const card of cards) {
      const idx = order ? order.indexOf(card.dataset['moduleId'] ?? '') : -1;
      card.style.order = idx >= 0 ? String(idx) : '';
    }
    const slotted = this.getSlottedElements_();
    slotted.forEach((element, index) => {
      element.style.order = order ? String(order.length + index) : '';
    });
  }

  private getSlottedElements_(): HTMLElement[] {
    const slot =
        this.shadowRoot.querySelector<HTMLSlotElement>('#trailingSlot');
    if (!slot) {
      return [];
    }
    return slot.assignedElements({flatten: true})
        .filter(
            (el): el is HTMLElement => el instanceof HTMLElement && !el.hidden);
  }

  protected onTrailingSlotchange_() {
    this.recomputeLayout_();
    this.syncCardOrderStyles_();
    this.applySlottedStyles_();
  }

  private isInstanceVisible_(instance: ModuleInstance): boolean {
    if (this.disabledModules.all) {
      return false;
    }
    return !this.disabledModules.ids.includes(instance.descriptor.id);
  }

  /**
   * Rebuilds `visibleEntries_` in the order of `moduleInstances`. Instances
   * keep the key they were first assigned; new instances get their module ID,
   * suffixed with `#<n>` when another instance of that module already uses it.
   */
  private rebuildVisibleEntries_() {
    const keyByInstance = new Map<ModuleInstance, string>();
    const usedKeys = new Set<string>();
    for (const instance of this.moduleInstances) {
      const key = this.instanceKeys_.get(instance);
      if (key !== undefined && !usedKeys.has(key)) {
        keyByInstance.set(instance, key);
        usedKeys.add(key);
      }
    }

    const entries: RenderEntry[] = [];
    for (const instance of this.moduleInstances) {
      let key = keyByInstance.get(instance);
      if (key === undefined) {
        const baseId = instance.descriptor.id;
        key = baseId;
        for (let count = 1; usedKeys.has(key); count++) {
          key = `${baseId}#${count}`;
        }
        this.instanceKeys_.set(instance, key);
        keyByInstance.set(instance, key);
        usedKeys.add(key);
      }
      if (this.isInstanceVisible_(instance)) {
        entries.push({key, instance});
      }
    }
    this.visibleEntries_ = entries;
  }

  /**
   * Applies visible-module additions and removals to the entries frozen at
   * lift time, without moving the lifted card's DOM.
   */
  private syncStableEntries_() {
    if (this.draggedKey_ === null) {
      return;
    }
    const entryByKey =
        new Map(this.visibleEntries_.map(entry => [entry.key, entry]));
    const stableKeys = reconcileOrder(
        this.stableEntries_.map(entry => entry.key), [...entryByKey.keys()]);
    this.stableEntries_ = stableKeys.map(key => entryByKey.get(key)!);
  }

  private onDragStateChanged_(state: DragState) {
    if (this.draggedKey_ === null && state.draggedKey !== null) {
      this.pendingCommitOrder_ = null;
      this.pendingDropFlipRects_ = null;
      // Freeze the DOM order at lift time so Lit never moves the lifted card.
      this.stableEntries_ = [...this.visibleEntries_];
    }
    this.draggedKey_ = state.draggedKey;
    this.dragPhase_ = state.dragPhase;
    this.draggedColSpan_ = state.draggedColSpan;
    this.draggedRowSpan_ = state.draggedRowSpan;
    this.dragPreviewOrder_ = state.previewOrder;
    if (state.draggedKey === null) {
      this.stableEntries_ = [];
      // Take `.drag-placeholder` out of grid flow synchronously: the drag
      // controller has already returned the dropped card to normal flow, while
      // Lit removes `.drag-placeholder` asynchronously on `updateComplete`.
      const placeholder =
          this.shadowRoot.querySelector<HTMLElement>('.drag-placeholder');
      if (placeholder) {
        placeholder.style.display = 'none';
      }
      // The column count is frozen while dragging.
      this.recomputeLayoutWithFlip_();
    }
  }

  /**
   * Resolves the dropped key order to deduped module IDs and, if it differs
   * from the current visible order, asks the parent to apply it. The parent
   * owns the order, which flows back down through `moduleInstances`.
   */
  private onOrderCommitted_(order: string[], movedKey: string) {
    // The drag state (and `stableEntries_`) is already cleared at this point,
    // so resolve keys against the always-current `visibleEntries_`.
    const idByKey = new Map(this.visibleEntries_.map(
        entry => [entry.key, entry.instance.descriptor.id]));
    const ids = new Set<string>();
    for (const key of order) {
      const id = idByKey.get(key);
      if (id !== undefined) {
        ids.add(id);
      }
    }
    const nextIds = [...ids];
    const currentIds = [...new Set(idByKey.values())];
    const movedModuleId = idByKey.get(movedKey);
    if (movedModuleId && !isSameOrder(nextIds, currentIds)) {
      this.pendingCommitOrder_ = order;
      void this.clearPendingCommitOrder_(order);
      // Capture settled card rects while `order` is still applied so if the
      // incoming `moduleInstances` order changes the column count, cards glide
      // from their settled positions into the new centered layout.
      if (!this.prefersReducedMotion_()) {
        this.pendingDropFlipRects_ = this.captureCardRects_();
      }
      this.fire('widget-order-changed', {moduleIds: nextIds, movedModuleId});
      // TODO(crbug.com/584876177): Localize before launch.
      getAnnouncerInstance().announce('Widget moved');
    }
  }

  private async clearPendingCommitOrder_(order: string[]) {
    // Allow `<ntp-modules>`'s Lit update microtask to pass the reordered
    // `moduleInstances` back down. If the parent did not apply the reorder,
    // clear the held CSS `order` so the rendered DOM order shows again.
    await this.updateComplete;
    await Promise.resolve();
    if (this.pendingCommitOrder_ === order) {
      this.pendingCommitOrder_ = null;
      this.pendingDropFlipRects_ = null;
      this.syncCardOrderStyles_();
    }
  }

  private computeRawAvailableWidth_(): number {
    const rawWidth = this.containerWidth !== null ? this.containerWidth :
                                                    document.body.clientWidth;
    return Math.max(GRID_NARROW_COLUMN_WIDTH, rawWidth - 2 * MARGIN_WIDTH);
  }

  private computeBreakpointCols_(): number {
    const avail = this.computeRawAvailableWidth_();
    return Math.max(
        1,
        Math.floor(
            (avail + GRID_GAP_WIDTH) /
            (GRID_NARROW_COLUMN_WIDTH + GRID_GAP_WIDTH)));
  }

  private recomputeLayout_(): boolean {
    const breakpointCols = this.computeBreakpointCols_();
    // Of the columns that fit, use as many as pack the cards best: a single
    // row of cards is centered without empty trailing tracks, and several
    // rows leave as few holes as possible. Below several rows of cards,
    // trailing slotted elements never add columns of their own: they flow into
    // the columns the cards use, so that they never sit in a column that holds
    // no card. After a single row of cards, each one adds a single column to
    // that row, as long as it fits, and with no cards at all, they get every
    // column that fits, sized to fill the host width via CSS. Cards can still
    // be resized across all columns that
    // fit, since the column count follows their spans. All tracks share the
    // same width so spans are exact multiples of a cell;
    // `<ntp-module-wrapper>` sizes each module and sets its `format` from its
    // span.
    let cols: number;
    if (this.draggedKey_ !== null && this.activeColumnCount_ > 0) {
      // Keep the column count stable while dragging, so that the cached drag
      // geometry stays valid, unless fewer columns fit now.
      cols = Math.min(this.activeColumnCount_, breakpointCols);
    } else if (this.visibleEntries_.length === 0) {
      cols = this.getSlottedElements_().length > 0 ? breakpointCols : 0;
    } else {
      const order = this.visibleEntries_.map(entry => entry.key);
      const spans = this.getCardSpans_(breakpointCols);
      cols = pickOptimalColumns(order, breakpointCols, spans);
      const totalColSpan =
          [...spans.values()].reduce((sum, span) => sum + span.colSpan, 0);
      // The cards fit a single row.
      if (totalColSpan <= breakpointCols) {
        cols =
            Math.min(breakpointCols, cols + this.getSlottedElements_().length);
      }
    }

    // Skip no-op recomputations, e.g. `resize` events that do not cross a
    // layout threshold.
    const colsChanged = cols !== this.activeColumnCount_;
    if (breakpointCols === this.breakpointCols_ && !colsChanged) {
      return false;
    }

    this.breakpointCols_ = breakpointCols;
    this.activeColumnCount_ = cols;
    if (cols > 0) {
      this.style.setProperty('--ntp-grid-cols', `${cols}`);
      if (this.hasUpdated && colsChanged) {
        this.applySlottedStyles_();
      }
    }
    return colsChanged;
  }

  private prefersReducedMotion_(): boolean {
    return WindowProxy.getInstance()
        .matchMedia('(prefers-reduced-motion: reduce)')
        .matches;
  }

  private cancelResizeFlip_() {
    this.resizeFlipRects_ = null;
    for (const animation of this.resizeFlipAnimations_) {
      animation.cancel();
    }
    this.resizeFlipAnimations_.clear();
  }

  private captureCardRects_(skip?: HTMLElement): Map<HTMLElement, DOMRect> {
    const rects = new Map<HTMLElement, DOMRect>();
    const cards = this.shadowRoot.querySelectorAll<HTMLElement>('.grid-item');
    for (const card of [...cards, ...this.getSlottedElements_()]) {
      if (card !== skip) {
        rects.set(card, card.getBoundingClientRect());
      }
    }
    return rects;
  }

  /**
   * Returns where cards are painted if a viewport resize is about to cross a
   * column breakpoint and they should glide to their new positions, or null.
   */
  private captureResizeFlipRects_(): Map<HTMLElement, DOMRect>|null {
    // Skip the initial layout, active drags (the drag controller owns card
    // transforms and lifting cancels resize glides), pending glides (which
    // already glide from the layout they started at), and resizes within a
    // breakpoint, so no layout is forced while the column count holds.
    if (!this.hasUpdated || this.draggedKey_ !== null ||
        this.resizeFlipRects_ !== null ||
        this.computeBreakpointCols_() === this.breakpointCols_ ||
        this.prefersReducedMotion_()) {
      return null;
    }
    return this.captureCardRects_();
  }

  private recomputeLayoutWithFlip_() {
    if (this.prefersReducedMotion_()) {
      this.recomputeLayout_();
      return;
    }
    const rects = this.captureCardRects_();
    if (this.recomputeLayout_()) {
      // Defer until `updateComplete` so `.drag-placeholder` is removed and
      // `syncCardOrderStyles_()` has run before measuring destination rects.
      void this.playPendingFlip_(rects);
    }
  }

  /**
   * Called before a card being resized renders its new span: adapts the column
   * count to the new span and glides the neighbors of the card to wherever
   * that moves them (FLIP).
   */
  protected onWidgetSpanChanged_(e: WidgetSpanChangedEvent) {
    const card = e.currentTarget as ModuleWrapperElement;
    // If a glide is already pending, the layout it started from is the one to
    // glide from.
    if (this.resizeFlipRects_ === null && !this.prefersReducedMotion_()) {
      void this.playPendingFlip_(this.captureCardRects_(card));
    }
    this.recomputeLayout_();
    this.applySlottedStyles_();
  }

  private getPendingCards_(): ModuleWrapperElement[] {
    return Array
        .from(this.shadowRoot.querySelectorAll<ModuleWrapperElement>(
            '.grid-item'))
        .filter(item => item.isUpdatePending);
  }

  /**
   * Glides the cards of `rects` to their new positions once this host and any
   * updating child cards have finished rendering.
   */
  private async playPendingFlip_(rects: Map<HTMLElement, DOMRect>) {
    this.resizeFlipRects_ = rects;
    do {
      await this.updateComplete;
      // Cards render span or clamped `maxColSpan` changes in their own update,
      // so wait for any pending child updates to settle before measuring.
      const pendingCards = this.getPendingCards_();
      if (pendingCards.length > 0) {
        await Promise.all(pendingCards.map(item => item.updateComplete));
      }
    } while (this.resizeFlipRects_ === rects &&
             (this.isUpdatePending || this.getPendingCards_().length > 0));
    // Skip if the glide was dropped, e.g. because this element was removed or
    // a drag lift started.
    if (this.resizeFlipRects_ !== rects) {
      return;
    }
    this.resizeFlipRects_ = null;
    if (!this.prefersReducedMotion_()) {
      // Cancel any drag glide still running so the new rects are read at rest
      // and no element ends up with two stacked glides.
      this.dragController_.cancelFlipAnimations();
      playFlipAnimations(rects, this.resizeFlipAnimations_);
    }
  }

  /**
   * Sizes trailing slotted elements to fill their grid track(s), spanning
   * the final visible slotted element across any remaining free columns in
   * its row and setting `format` (`'wide'` when spanning multiple columns,
   * matching `<ntp-module-wrapper>`).
   */
  private applySlottedStyles_() {
    const slotted = this.getSlottedElements_();
    if (slotted.length === 0 || this.activeColumnCount_ <= 0) {
      return;
    }
    const cols = this.activeColumnCount_;
    const lastIndex = slotted.length - 1;
    const spans = this.getCardSpans_(cols);
    const order = this.getActiveOrder_();
    const slotKeys = slotted.map((_, i) => `\0slot-${i}`);
    const finalKey = slotKeys[lastIndex]!;
    const placements = placeGridItems([...order, ...slotKeys], cols, spans);
    const last = placements.get(finalKey);

    let remainingCols = 1;
    if (last) {
      const rowOccupied = new Set<number>();
      for (const [key, p] of placements) {
        if (key !== finalKey && p.row <= last.row &&
            last.row < p.row + p.rowSpan) {
          for (let c = p.col; c < p.col + p.colSpan; c++) {
            rowOccupied.add(c);
          }
        }
      }
      remainingCols = 0;
      while (last.col + remainingCols < cols &&
             !rowOccupied.has(last.col + remainingCols)) {
        remainingCols++;
      }
      remainingCols = Math.max(1, remainingCols);
    }

    slotted.forEach((element, index) => {
      const span = index === lastIndex ? remainingCols : 1;
      element.style.width = '100%';
      element.style.gridColumn = span > 1 ? `span ${span}` : '';
      element.setAttribute('format', span > 1 ? 'wide' : 'narrow');
    });
  }

  protected onCardPointerdown_(e: PointerEvent) {
    this.dragController_.onCardPointerdown(e);
  }

  protected onCardDragstart_(e: DragEvent) {
    this.dragController_.onCardDragstart(e);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-widget-platform': WidgetPlatformElement;
  }
}

customElements.define(WidgetPlatformElement.is, WidgetPlatformElement);
