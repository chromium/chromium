// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '../../../module_header.js';

import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {I18nMixinLit, loadTimeData} from '../../../../i18n_setup.js';
import type {OpenWindow, OpenWindowsDetails} from '../../../../open_windows.mojom-webui.js';
import {browserProxyFactory} from '../../../../open_windows.mojom-webui.js';
import {ModuleDescriptor} from '../../../module_descriptor.js';
import type {MenuItem, ModuleHeaderElement} from '../../../module_header.js';

import {getCss} from './open_windows_widget.css.js';
import {getHtml} from './open_windows_widget.html.js';

/** Layout of the windows grid for a window count and a card size. */
export interface OpenWindowsGridLayout {
  cols: number;
  rows: number;
  // Number of window tiles to show (the first N windows).
  windowTileCount: number;
  // Number of grid columns the "New window" tile spans; 0 if it is not shown.
  newWindowTileColSpan: number;
  // Number of windows that have no tile; 0 if the "+N more" tile is not shown.
  moreWindowCount: number;
}

// Each column span of the card holds up to this many tiles across, and each
// row span up to this many tiles down.
const TILES_PER_SPAN = 2;
const GRID_GAP_PX = 8;
// Size of the grid in a 1x1 card. Used until the grid is measured.
const DEFAULT_GRID_WIDTH_PX = 280;
const DEFAULT_GRID_HEIGHT_PX = 248;

interface GridShape {
  cols: number;
  rows: number;
}

// Returns the grid with the fewest slots that holds `tileCount` tiles, or null
// if there is none. With `exactFit`, only grids with no empty slot qualify.
// Among grids with the same number of slots, prefers the squarest tiles.
function findGridShape(
    tileCount: number, maxCols: number, maxRows: number, width: number,
    height: number, exactFit: boolean): GridShape|null {
  let best: GridShape|null = null;
  let bestSlots = Infinity;
  let bestScore = Infinity;
  for (let cols = 1; cols <= maxCols; cols++) {
    const rows = Math.ceil(tileCount / cols);
    if (rows > maxRows) {
      continue;
    }
    const slots = cols * rows;
    if (exactFit && slots !== tileCount) {
      continue;
    }
    const tileWidth = (width - GRID_GAP_PX * (cols - 1)) / cols;
    const tileHeight = (height - GRID_GAP_PX * (rows - 1)) / rows;
    const score = tileWidth > 0 && tileHeight > 0 ?
        Math.abs(Math.log(tileWidth / tileHeight)) :
        Infinity;
    if (slots < bestSlots || (slots === bestSlots && score < bestScore)) {
      best = {cols, rows};
      bestSlots = slots;
      bestScore = score;
    }
  }
  return best;
}

/**
 * Computes the windows grid for `windowCount` windows in a card that spans
 * `colSpan` x `rowSpan` cells, where the grid measures `width` x `height` px.
 * The grid uses the fewest, largest tiles that fit. A "New window" tile fills
 * the grid when it leaves no empty slot. When there are more windows than
 * slots, the last slot shows how many windows have no tile.
 */
export function computeOpenWindowsGridLayout(
    windowCount: number, colSpan: number, rowSpan: number, width: number,
    height: number): OpenWindowsGridLayout {
  const maxCols = TILES_PER_SPAN * Math.max(1, colSpan);
  const maxRows = TILES_PER_SPAN * Math.max(1, rowSpan);
  const maxSlots = maxCols * maxRows;
  if (width <= 0 || height <= 0) {
    width = DEFAULT_GRID_WIDTH_PX * Math.max(1, colSpan);
    height = DEFAULT_GRID_HEIGHT_PX * Math.max(1, rowSpan);
  }

  if (windowCount > maxSlots) {
    const windowTileCount = maxSlots - 1;
    return {
      cols: maxCols,
      rows: maxRows,
      windowTileCount,
      newWindowTileColSpan: 0,
      moreWindowCount: windowCount - windowTileCount,
    };
  }

  // Prefer the windows plus a "New window" tile when that fills a grid.
  if (windowCount + 1 <= maxSlots) {
    const shape = findGridShape(
        windowCount + 1, maxCols, maxRows, width, height, /*exactFit=*/ true);
    if (shape) {
      return {
        ...shape,
        windowTileCount: windowCount,
        newWindowTileColSpan: 1,
        moreWindowCount: 0,
      };
    }
  }

  // Otherwise the windows alone, when they fill a grid.
  if (windowCount > 0) {
    const shape = findGridShape(
        windowCount, maxCols, maxRows, width, height, /*exactFit=*/ true);
    if (shape) {
      return {
        ...shape,
        windowTileCount: windowCount,
        newWindowTileColSpan: 0,
        moreWindowCount: 0,
      };
    }
  }

  // Otherwise the "New window" tile takes the rest of the last row.
  const shape = findGridShape(
      windowCount + 1, maxCols, maxRows, width, height, /*exactFit=*/ false)!;
  return {
    ...shape,
    windowTileCount: windowCount,
    newWindowTileColSpan: shape.cols * shape.rows - windowCount,
    moreWindowCount: 0,
  };
}

export interface OpenWindowsWidgetElement {
  $: {
    moduleHeader: ModuleHeaderElement,
    openWindowButton: HTMLButtonElement,
    summary: HTMLElement,
    windowsGrid: HTMLElement,
  };
}

const OpenWindowsWidgetElementBase = I18nMixinLit(CrLitElement);

/**
 * The Open Windows widget, which surfaces open browser windows on the New Tab
 * Page.
 */
export class OpenWindowsWidgetElement extends OpenWindowsWidgetElementBase {
  static get is() {
    return 'ntp-open-windows-widget';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      windows: {type: Array},
      gridLayout_: {type: Object, state: true},
      summary_: {type: String, state: true},
    };
  }

  accessor windows: OpenWindow[] = [];
  protected accessor gridLayout_: OpenWindowsGridLayout = {
    cols: 1,
    rows: 1,
    windowTileCount: 0,
    newWindowTileColSpan: 0,
    moreWindowCount: 0,
  };
  protected accessor summary_: string = '';

  private colSpan_: number = 1;
  private rowSpan_: number = 1;
  private gridWidth_: number = 0;
  private gridHeight_: number = 0;
  private hasLoaded_: boolean = false;
  private setOpenWindowsListenerId_: number|null = null;
  private gridResizeObserver_: ResizeObserver|null = null;

  override connectedCallback() {
    super.connectedCallback();
    const {callbackRouter, handler} = browserProxyFactory.getInstance();
    this.setOpenWindowsListenerId_ = callbackRouter.setOpenWindows.addListener(
        (details: OpenWindowsDetails) => {
          this.hasLoaded_ = true;
          this.windows = details.windows;
          this.summary_ = details.summary;
          this.updateGridLayout_();
        });
    handler.updateOpenWindows();
    if (this.hasUpdated) {
      this.observeGridResize_();
      this.updateGridMetrics_();
    }
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    if (this.setOpenWindowsListenerId_ !== null) {
      browserProxyFactory.getInstance().callbackRouter.removeListener(
          this.setOpenWindowsListenerId_);
      this.setOpenWindowsListenerId_ = null;
    }
    if (this.gridResizeObserver_) {
      this.gridResizeObserver_.disconnect();
      this.gridResizeObserver_ = null;
    }
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    if (changedProperties.has('windows')) {
      this.updateGridLayout_();
    }
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    this.observeGridResize_();
    this.updateGridMetrics_();
  }

  protected getMenuItems_(): MenuItem[] {
    return [
      {
        action: 'disable',
        icon: loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
            'modules:block' :
            'modules:block-old',
        text: this.i18nRecursive(
            '', 'modulesDisableButtonTextV2', 'widgetsOpenWindowsTitle'),
      },
    ];
  }

  protected onDisableButtonClick_() {
    this.fire('disable-module', {
      message: this.i18n(
          'disableModuleToastMessage', this.i18n('widgetsOpenWindowsTitle')),
    });
  }

  protected onWindowCardClick_(e: Event) {
    const target = e.currentTarget as HTMLElement;
    if (target.hasAttribute('current')) {
      return;
    }
    const sessionId = Number(target.dataset['sessionId']);
    if (Number.isNaN(sessionId)) {
      return;
    }
    this.fire('usage');
    browserProxyFactory.getInstance().handler.activateWindow(sessionId);
  }

  protected onOpenWindowClick_() {
    this.fire('usage');
    browserProxyFactory.getInstance().handler.openNewWindow();
  }

  private observeGridResize_() {
    if (this.gridResizeObserver_) {
      return;
    }
    this.gridResizeObserver_ = new ResizeObserver(() => {
      this.updateGridMetrics_();
    });
    this.gridResizeObserver_.observe(this.$.windowsGrid);
  }

  private readSpan_(property: string): number {
    const raw = getComputedStyle(this).getPropertyValue(property);
    const span = Number.parseInt(raw, 10);
    return Number.isInteger(span) && span >= 1 ? span : 1;
  }

  private updateGridLayout_() {
    if (!this.hasLoaded_) {
      return;
    }
    const next = computeOpenWindowsGridLayout(
        this.windows.length, this.colSpan_, this.rowSpan_, this.gridWidth_,
        this.gridHeight_);
    if (next.cols !== this.gridLayout_.cols ||
        next.rows !== this.gridLayout_.rows ||
        next.windowTileCount !== this.gridLayout_.windowTileCount ||
        next.newWindowTileColSpan !== this.gridLayout_.newWindowTileColSpan ||
        next.moreWindowCount !== this.gridLayout_.moreWindowCount) {
      this.gridLayout_ = next;
    }
  }

  private updateGridMetrics_() {
    const grid = this.$.windowsGrid;
    this.colSpan_ = this.readSpan_('--widget-col-span');
    this.rowSpan_ = this.readSpan_('--widget-row-span');
    this.gridWidth_ = grid.clientWidth;
    this.gridHeight_ = grid.clientHeight;
    this.updateGridLayout_();
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-open-windows-widget': OpenWindowsWidgetElement;
  }
}

customElements.define(OpenWindowsWidgetElement.is, OpenWindowsWidgetElement);

function createOpenWindowsElement(): Promise<OpenWindowsWidgetElement|null> {
  return Promise.resolve(document.createElement('ntp-open-windows-widget'));
}

export const openWindowsDescriptor: ModuleDescriptor = new ModuleDescriptor(
    /*id=*/ 'open_windows', createOpenWindowsElement);
