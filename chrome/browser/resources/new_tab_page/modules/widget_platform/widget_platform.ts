// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '../module_wrapper.js';

import {EventTracker} from 'chrome://resources/js/event_tracker.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {ModuleInstance} from '../module_wrapper.js';

import type {DragPhase, DragState} from './widget_drag_controller.js';
import {isSameOrder, reconcileOrder, WidgetDragController} from './widget_drag_controller.js';
import {getCss} from './widget_platform.css.js';
import {getHtml} from './widget_platform.html.js';

/**
 * @fileoverview NTP widget platform. `<ntp-widget-platform>` renders the
 * already-ordered modules provided by its parent in a flat CSS Grid whose
 * column count expands with the available viewport width, using
 * module-agnostic card containers. It holds no order state of its own.
 *
 * Cards can be reordered via direct-manipulation pointer drag-and-drop, driven
 * by `WidgetDragController`. The reordering is only a transient preview while
 * the drag is active; once a drop that changes the order settles, a
 * `widget-order-changed` event asks the parent to apply the new order.
 */

export const GRID_GAP_WIDTH = 8;
export const GRID_NARROW_COLUMN_WIDTH = 312;
export const GRID_MEDIUM_COLUMN_WIDTH = 360;
export const GRID_MAX_SINGLE_COLUMN_WIDTH = 728;
export const GRID_WIDE_FORMAT_MIN_WIDTH = 560;

const MARGIN_WIDTH = 48;

export type WidgetOrderChangedEvent = CustomEvent<{moduleIds: string[]}>;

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
      draggedKey_: {type: String},
      dragPhase_: {type: String},
      draggedCardHeight_: {type: Number},
      dragPreviewOrder_: {type: Array},
    };
  }

  accessor moduleInstances: ModuleInstance[] = [];
  accessor disabledModules: {all: boolean, ids: string[]} = {
    all: true,
    ids: [],
  };
  accessor containerWidth: number|null = null;

  protected accessor draggedKey_: string|null = null;
  private accessor dragPhase_: DragPhase = 'idle';
  private accessor draggedCardHeight_: number = 0;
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

  private breakpointCols_: number = 1;
  private activeColumnCount_: number = 0;
  private columnWidth_: number = GRID_NARROW_COLUMN_WIDTH;
  private eventTracker_: EventTracker = new EventTracker();
  private dragController_: WidgetDragController = new WidgetDragController({
    getGrid: () => this.$.grid,
    getCards: () => this.shadowRoot.querySelectorAll<HTMLElement>('.grid-item'),
    getPlaceholder: () =>
        this.shadowRoot.querySelector<HTMLElement>('.drag-placeholder'),
    getVisibleKeys: () => this.visibleEntries_.map(entry => entry.key),
    getActiveColumnCount: () => this.activeColumnCount_,
    getColumnWidth: () => this.columnWidth_,
    getGapWidth: () => GRID_GAP_WIDTH,
    getUpdateComplete: () => this.updateComplete,
    onDragStateChanged: (state: DragState) => this.onDragStateChanged_(state),
    onOrderCommitted: (order: string[]) => this.onOrderCommitted_(order),
  });

  override connectedCallback() {
    super.connectedCallback();
    this.eventTracker_.add(window, 'resize', () => {
      if (this.containerWidth === null) {
        this.recomputeLayout_();
      }
    });
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.eventTracker_.removeAll();
    this.dragController_.destroy();
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    if (changedProperties.has('moduleInstances') ||
        changedProperties.has('disabledModules')) {
      this.rebuildVisibleEntries_();
      this.dragController_.syncVisibleKeys(
          this.visibleEntries_.map(entry => entry.key));
      this.syncStableEntries_();
    }

    if (changedProperties.has('moduleInstances') ||
        changedProperties.has('disabledModules') ||
        changedProperties.has('containerWidth')) {
      this.recomputeLayout_();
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
    if (changedProperties.has('moduleInstances') ||
        changedProperties.has('disabledModules') ||
        changedProperties.has('containerWidth')) {
      this.applyModuleFormats_();
    }

    this.dragController_.onHostUpdated();
  }

  /** Exposed for tests to inspect current responsive column capacity. */
  get breakpointCols(): number {
    return this.breakpointCols_;
  }

  /**
   * Exposed for tests to inspect visible modules grouped by grid column,
   * including the transient order of an active drag.
   */
  get renderedColumns(): string[][] {
    const cols = this.activeColumnCount_;
    if (cols <= 0 || this.visibleEntries_.length === 0) {
      return [];
    }
    const idByKey = new Map(this.visibleEntries_.map(
        entry => [entry.key, entry.instance.descriptor.id]));
    const grouped: string[][] = Array.from({length: cols}, () => []);
    this.getActiveOrder_().forEach((key, index) => {
      const id = idByKey.get(key);
      if (id !== undefined) {
        grouped[index % cols]!.push(id);
      }
    });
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
    return `${orderPart}height: ${Math.max(40, this.draggedCardHeight_)}px;`;
  }

  private getActiveOrder_(): string[] {
    return this.dragPreviewOrder_ ??
        this.visibleEntries_.map(entry => entry.key);
  }

  private syncCardOrderStyles_() {
    const order = this.dragPreviewOrder_;
    const cards = this.shadowRoot.querySelectorAll<HTMLElement>('.grid-item');
    for (const card of cards) {
      const idx = order ? order.indexOf(card.dataset['moduleId'] ?? '') : -1;
      card.style.order = idx >= 0 ? String(idx) : '';
    }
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
      // Freeze the DOM order at lift time so Lit never moves the lifted card.
      this.stableEntries_ = [...this.visibleEntries_];
    }
    this.draggedKey_ = state.draggedKey;
    this.dragPhase_ = state.dragPhase;
    this.draggedCardHeight_ = state.draggedCardHeight;
    this.dragPreviewOrder_ = state.previewOrder;
    if (state.draggedKey === null) {
      this.stableEntries_ = [];
      this.syncCardOrderStyles_();
    }
  }

  /**
   * Resolves the dropped key order to deduped module IDs and, if it differs
   * from the current visible order, asks the parent to apply it. The parent
   * owns the order, which flows back down through `moduleInstances`.
   */
  private onOrderCommitted_(order: string[]) {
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
    if (!isSameOrder(nextIds, currentIds)) {
      this.fire('widget-order-changed', {moduleIds: nextIds});
    }
  }

  private computeRawAvailableWidth_(): number {
    const rawWidth = this.containerWidth !== null ? this.containerWidth :
                                                    document.body.clientWidth;
    return Math.max(GRID_NARROW_COLUMN_WIDTH, rawWidth - 2 * MARGIN_WIDTH);
  }

  private recomputeLayout_() {
    const avail = this.computeRawAvailableWidth_();
    const breakpointCols = Math.max(
        1,
        Math.floor(
            (avail + GRID_GAP_WIDTH) /
            (GRID_NARROW_COLUMN_WIDTH + GRID_GAP_WIDTH)));
    const cols = Math.min(breakpointCols, this.visibleEntries_.length);

    // The column width is only meaningful (and only applied) while at least
    // one module is visible.
    let columnWidth = this.columnWidth_;
    if (cols === 1) {
      columnWidth = Math.min(
          GRID_MAX_SINGLE_COLUMN_WIDTH,
          Math.max(GRID_NARROW_COLUMN_WIDTH, avail));
    } else if (cols === 2) {
      // With room for 3+ columns, widen 2 columns to fill the 3-column
      // footprint. Otherwise, use medium columns only when they fit without
      // overflowing.
      const threeColTotal = 3 * GRID_NARROW_COLUMN_WIDTH + 2 * GRID_GAP_WIDTH;
      const twoColMediumTotal = 2 * GRID_MEDIUM_COLUMN_WIDTH + GRID_GAP_WIDTH;
      if (breakpointCols >= 3) {
        columnWidth = Math.floor((threeColTotal - GRID_GAP_WIDTH) / 2);
      } else if (avail >= twoColMediumTotal) {
        columnWidth = GRID_MEDIUM_COLUMN_WIDTH;
      } else {
        columnWidth = GRID_NARROW_COLUMN_WIDTH;
      }
    } else if (cols >= 3) {
      columnWidth = GRID_NARROW_COLUMN_WIDTH;
    }

    // Skip no-op recomputations, e.g. `resize` events that do not cross a
    // layout threshold.
    if (breakpointCols === this.breakpointCols_ &&
        cols === this.activeColumnCount_ && columnWidth === this.columnWidth_) {
      return;
    }

    const prevFormat = this.getColumnFormat_(this.columnWidth_);
    this.breakpointCols_ = breakpointCols;
    this.activeColumnCount_ = cols;
    this.columnWidth_ = columnWidth;
    if (cols === 0) {
      return;
    }

    this.style.setProperty('--ntp-grid-cols', `${cols}`);
    this.style.setProperty('--ntp-grid-column-width', `${columnWidth}px`);
    if (this.hasUpdated && this.getColumnFormat_(columnWidth) !== prevFormat) {
      this.applyModuleFormats_();
    }
  }

  private getColumnFormat_(width: number): string {
    return width >= GRID_WIDE_FORMAT_MIN_WIDTH ? 'wide' :
        width >= GRID_MEDIUM_COLUMN_WIDTH      ? 'medium' :
                                                 'narrow';
  }

  /**
   * Synchronizes `width: 100%` and the `format` attribute on each underlying
   * module element so existing modules fill their wrapper card cleanly and
   * modules that support wide layouts can adapt automatically.
   */
  private applyModuleFormats_() {
    const colFormat = this.getColumnFormat_(this.columnWidth_);

    for (const {instance} of this.visibleEntries_) {
      instance.element.style.width = '100%';
      instance.element.setAttribute('format', colFormat);
    }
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
