// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '../module_wrapper.js';

import {EventTracker} from 'chrome://resources/js/event_tracker.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {ModuleInstance} from '../module_wrapper.js';

import {getCss} from './widget_platform.css.js';
import {getHtml} from './widget_platform.html.js';

/**
 * @fileoverview NTP widget platform. `<ntp-widget-platform>` renders the
 * already-ordered modules provided by its parent in a flat CSS Grid whose
 * column count expands with the available viewport width, using
 * module-agnostic card containers.
 */

export const GRID_GAP_WIDTH = 8;
export const GRID_NARROW_COLUMN_WIDTH = 312;
export const GRID_MEDIUM_COLUMN_WIDTH = 360;
export const GRID_MAX_SINGLE_COLUMN_WIDTH = 728;
export const GRID_WIDE_FORMAT_MIN_WIDTH = 560;

const MARGIN_WIDTH = 48;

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
    };
  }

  accessor moduleInstances: ModuleInstance[] = [];
  accessor disabledModules: {all: boolean, ids: string[]} = {
    all: true,
    ids: [],
  };
  accessor containerWidth: number|null = null;

  // Visible modules, in the order provided by `moduleInstances`.
  private visibleInstances_: ModuleInstance[] = [];

  private breakpointCols_: number = 1;
  private activeColumnCount_: number = 0;
  private columnWidth_: number = GRID_NARROW_COLUMN_WIDTH;
  private eventTracker_: EventTracker = new EventTracker();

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
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    if (changedProperties.has('moduleInstances') ||
        changedProperties.has('disabledModules')) {
      this.visibleInstances_ = this.moduleInstances.filter(
          instance => this.isInstanceVisible_(instance));
    }

    if (changedProperties.has('moduleInstances') ||
        changedProperties.has('disabledModules') ||
        changedProperties.has('containerWidth')) {
      this.recomputeLayout_();
    }
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);

    if (changedProperties.has('moduleInstances') ||
        changedProperties.has('disabledModules') ||
        changedProperties.has('containerWidth')) {
      this.applyModuleFormats_();
    }
  }

  /** Exposed for tests to inspect current responsive column capacity. */
  get breakpointCols(): number {
    return this.breakpointCols_;
  }

  /** Exposed for tests to inspect visible modules grouped by grid column. */
  get renderedColumns(): string[][] {
    const cols = this.activeColumnCount_;
    if (cols <= 0 || this.visibleInstances_.length === 0) {
      return [];
    }
    const grouped: string[][] = Array.from({length: cols}, () => []);
    this.visibleInstances_.forEach((instance, index) => {
      grouped[index % cols]!.push(instance.descriptor.id);
    });
    return grouped;
  }

  protected getVisibleInstances_(): ModuleInstance[] {
    return this.visibleInstances_;
  }

  private isInstanceVisible_(instance: ModuleInstance): boolean {
    if (this.disabledModules.all) {
      return false;
    }
    return !this.disabledModules.ids.includes(instance.descriptor.id);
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
    const cols = Math.min(breakpointCols, this.visibleInstances_.length);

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

    for (const instance of this.visibleInstances_) {
      instance.element.style.width = '100%';
      instance.element.setAttribute('format', colFormat);
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-widget-platform': WidgetPlatformElement;
  }
}

customElements.define(WidgetPlatformElement.is, WidgetPlatformElement);
