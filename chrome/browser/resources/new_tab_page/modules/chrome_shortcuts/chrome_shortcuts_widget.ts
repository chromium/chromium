// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import 'chrome://resources/cr_elements/cr_checkbox/cr_checkbox.js';
import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/icons.html.js';
import '../module_header.js';
import './icons.html.js';

import type {CrButtonElement} from 'chrome://resources/cr_elements/cr_button/cr_button.js';
import type {CrCheckboxElement} from 'chrome://resources/cr_elements/cr_checkbox/cr_checkbox.js';
import {isRTL} from 'chrome://resources/js/util.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {ChromeShortcut, PageHandlerRemote} from '../../chrome_shortcuts.mojom-webui.js';
import {ChromeShortcutType} from '../../chrome_shortcuts.mojom-webui.js';
import {I18nMixinLit, loadTimeData} from '../../i18n_setup.js';
import {ModuleDescriptor} from '../module_descriptor.js';
import type {MenuItem, ModuleHeaderElement} from '../module_header.js';

import {ChromeShortcutsProxyImpl} from './chrome_shortcuts_proxy.js';
import {getCss} from './chrome_shortcuts_widget.css.js';
import {getHtml} from './chrome_shortcuts_widget.html.js';

const DIALOG_VIEWPORT_MARGIN_PX = 8;
const GRID_GAP_PX = 8;
// Minimum tile width used to cap columns so labels avoid excessive truncation.
const MIN_TILE_WIDTH_PX = 120;
// A default tile needs 12px top + 32px badge + 20px label + 12px bottom = 76px.
const MIN_NORMAL_TILE_HEIGHT_PX = 76;

const SHORTCUT_ICONS: Record<ChromeShortcutType, string> = {
  [ChromeShortcutType.kBookmarks]: 'chrome_shortcuts:star',
  [ChromeShortcutType.kReadingList]: 'chrome_shortcuts:reading-list',
  [ChromeShortcutType.kRecentTabs]: 'chrome_shortcuts:tab-recent',
  [ChromeShortcutType.kHistory]: 'cr:history',
  [ChromeShortcutType.kDownloads]: 'cr:download',
  [ChromeShortcutType.kPasswords]: 'cr20:password-manager',
};

export interface ChromeShortcutsWidgetElement {
  $: {
    doneButton: CrButtonElement,
    editDialog: HTMLDialogElement,
    editShortcutsButton: HTMLButtonElement,
    moduleHeader: ModuleHeaderElement,
    resetButton: CrButtonElement,
    shortcutsGrid: HTMLElement,
  };
}

const ChromeShortcutsWidgetElementBase = I18nMixinLit(CrLitElement);

/**
 * The Chrome Shortcuts widget, which displays browser-provided shortcuts to
 * key Chrome pages on the New Tab Page.
 */
export class ChromeShortcutsWidgetElement extends
    ChromeShortcutsWidgetElementBase {
  static get is() {
    return 'ntp-chrome-shortcuts-widget';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      shortcuts: {type: Array},
      isEditDialogOpen_: {type: Boolean, state: true},
    };
  }

  accessor shortcuts: ChromeShortcut[] = [];
  protected accessor isEditDialogOpen_: boolean = false;
  private handler_: PageHandlerRemote =
      ChromeShortcutsProxyImpl.getInstance().handler;
  private updateRequestId_: number = 0;
  private onWindowResize_: (() => void)|null = null;
  private gridResizeObserver_: ResizeObserver|null = null;

  override connectedCallback() {
    super.connectedCallback();
    if (this.hasUpdated) {
      this.observeGridResize_();
      this.updateGridLayout_();
    }
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.removeWindowResizeListener_();
    if (this.gridResizeObserver_) {
      this.gridResizeObserver_.disconnect();
      this.gridResizeObserver_ = null;
    }
  }

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    this.observeGridResize_();
    this.updateGridLayout_();
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);
    if (changedProperties.has('shortcuts')) {
      this.updateGridLayout_();
    }
  }

  protected getMenuItems_(): MenuItem[] {
    return [
      {
        action: 'disable',
        icon: loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
            'modules:block' :
            'modules:block-old',
        text: this.i18nRecursive(
            '', 'modulesDisableButtonTextV2', 'modulesChromeShortcutsTitle'),
      },
    ];
  }

  protected getEnabledShortcuts_(): ChromeShortcut[] {
    return this.shortcuts.filter(shortcut => shortcut.enabled);
  }

  protected isShortcutToggleDisabled_(shortcut: ChromeShortcut): boolean {
    return shortcut.enabled && this.getEnabledShortcuts_().length <= 1;
  }

  protected getShortcutIcon_(type: ChromeShortcutType): string {
    return SHORTCUT_ICONS[type];
  }

  protected hasItemCount_(shortcut: ChromeShortcut): boolean {
    return shortcut.itemCount !== null && shortcut.itemCount !== undefined;
  }

  protected getTileAriaLabel_(shortcut: ChromeShortcut): string {
    return this.hasItemCount_(shortcut) ?
        `${shortcut.title}, ${shortcut.itemCount}` :
        shortcut.title;
  }

  protected onDisableButtonClick_() {
    this.fire('disable-module', {
      message: this.i18n(
          'disableModuleToastMessage',
          this.i18n('modulesChromeShortcutsTitle')),
    });
  }

  protected onShortcutClick_(e: Event) {
    const type = Number((e.currentTarget as HTMLElement).dataset['type']) as
        ChromeShortcutType;
    const shortcut = this.shortcuts.find(item => item.type === type);
    if (!shortcut) {
      return;
    }
    this.fire('usage');
    this.handler_.openShortcut(shortcut.type);
  }

  protected onEditShortcutsClick_() {
    if (this.$.editDialog.open) {
      this.closeEditDialog_();
      return;
    }
    this.openEditDialog_();
  }

  protected onEditDialogClick_(e: MouseEvent) {
    if (e.target === this.$.editDialog) {
      this.closeEditDialog_();
    }
  }

  protected onEditDialogPointerdown_(e: PointerEvent) {
    // Prevent pointer events inside the top-layer dialog from bubbling to the
    // widget-platform drag controller on the card underneath.
    e.stopPropagation();
  }

  protected onEditDialogClose_() {
    this.isEditDialogOpen_ = false;
    this.removeWindowResizeListener_();
    if (this.isConnected) {
      this.$.editShortcutsButton.focus();
    }
  }

  protected onDoneClick_() {
    this.closeEditDialog_();
  }

  protected onEditRowClick_(e: Event) {
    const type = Number((e.currentTarget as HTMLElement).dataset['type']) as
        ChromeShortcutType;
    const shortcut = this.shortcuts.find(item => item.type === type);
    if (!shortcut || this.isShortcutToggleDisabled_(shortcut)) {
      return;
    }
    void this.setShortcutEnabled_(type, !shortcut.enabled);
  }

  protected onShortcutCheckboxChange_(e: CustomEvent<boolean>) {
    const checkbox = e.currentTarget as CrCheckboxElement;
    const type = Number(checkbox.dataset['type']) as ChromeShortcutType;
    const enabled = e.detail;
    const shortcut = this.shortcuts.find(item => item.type === type);
    if (!shortcut) {
      return;
    }
    if (!enabled && this.isShortcutToggleDisabled_(shortcut)) {
      checkbox.checked = true;
      return;
    }
    void this.setShortcutEnabled_(type, enabled);
  }

  protected async onResetClick_() {
    const requestId = ++this.updateRequestId_;
    const result = await this.handler_.resetShortcuts();
    if (requestId === this.updateRequestId_ && result?.shortcuts) {
      this.shortcuts = result.shortcuts;
    }
  }

  private openEditDialog_() {
    const dialog = this.$.editDialog;
    dialog.showModal();
    this.isEditDialogOpen_ = true;
    this.positionEditDialog_();
    this.onWindowResize_ = () => this.positionEditDialog_();
    window.addEventListener('resize', this.onWindowResize_);
  }

  private closeEditDialog_() {
    this.isEditDialogOpen_ = false;
    this.$.editDialog.close();
  }

  private removeWindowResizeListener_() {
    if (this.onWindowResize_) {
      window.removeEventListener('resize', this.onWindowResize_);
      this.onWindowResize_ = null;
    }
  }

  private positionEditDialog_() {
    const dialog = this.$.editDialog;
    if (!dialog.open) {
      return;
    }
    const hostRect = this.getBoundingClientRect();
    const dialogRect = dialog.getBoundingClientRect();
    const maxLeft = Math.max(
        DIALOG_VIEWPORT_MARGIN_PX,
        window.innerWidth - dialogRect.width - DIALOG_VIEWPORT_MARGIN_PX);
    const maxTop = Math.max(
        DIALOG_VIEWPORT_MARGIN_PX,
        window.innerHeight - dialogRect.height - DIALOG_VIEWPORT_MARGIN_PX);
    const preferredLeft =
        isRTL() ? hostRect.right - dialogRect.width : hostRect.left;
    const preferredTop = hostRect.bottom - dialogRect.height;
    const left =
        Math.min(Math.max(DIALOG_VIEWPORT_MARGIN_PX, preferredLeft), maxLeft);
    const top =
        Math.min(Math.max(DIALOG_VIEWPORT_MARGIN_PX, preferredTop), maxTop);
    dialog.style.left = `${left}px`;
    dialog.style.top = `${top}px`;
  }

  private observeGridResize_() {
    if (this.gridResizeObserver_) {
      return;
    }
    this.gridResizeObserver_ = new ResizeObserver(() => {
      this.updateGridLayout_();
    });
    this.gridResizeObserver_.observe(this.$.shortcutsGrid);
  }

  private getMaxColumns_(width: number, count: number): number {
    const raw = getComputedStyle(this).getPropertyValue('--widget-col-span');
    const colSpan = Number.parseInt(raw, 10);
    const spanCap =
        Number.isInteger(colSpan) && colSpan >= 1 ? colSpan * 2 : count;
    const widthCap = Math.max(
        1,
        Math.floor((width + GRID_GAP_PX) / (MIN_TILE_WIDTH_PX + GRID_GAP_PX)));
    return Math.max(1, Math.min(count, spanCap, widthCap));
  }

  private updateGridLayout_() {
    const grid = this.$.shortcutsGrid;
    const count = this.getEnabledShortcuts_().length;
    if (count <= 0) {
      return;
    }
    const {width, height} = grid.getBoundingClientRect();
    if (width <= 0 || height <= 0) {
      grid.style.setProperty('--grid-cols', `${Math.min(count, 2)}`);
      grid.removeAttribute('compact');
      return;
    }

    // Pick the column count whose tiles are closest to square, allowing at most
    // one empty slot for odd counts > 2 (matching the prototype's grid helper).
    const maxCols = this.getMaxColumns_(width, count);
    const maxWaste = (count === 3 || count === 5) ? 1 : 0;
    let bestCols = 1;
    let bestTileHeight = height;
    let bestScore = Number.POSITIVE_INFINITY;
    for (let cols = 1; cols <= maxCols; cols++) {
      const rows = Math.ceil(count / cols);
      if (cols * rows - count > maxWaste) {
        continue;
      }
      const tileWidth = (width - (cols - 1) * GRID_GAP_PX) / cols;
      const tileHeight = (height - (rows - 1) * GRID_GAP_PX) / rows;
      if (tileWidth <= 0 || tileHeight <= 0) {
        continue;
      }
      const score = Math.abs(Math.log(tileWidth / tileHeight));
      if (score < bestScore) {
        bestScore = score;
        bestCols = cols;
        bestTileHeight = tileHeight;
      }
    }

    grid.style.setProperty('--grid-cols', `${bestCols}`);
    grid.toggleAttribute('compact', bestTileHeight < MIN_NORMAL_TILE_HEIGHT_PX);
  }

  private async setShortcutEnabled_(
      type: ChromeShortcutType, enabled: boolean) {
    const nextEnabledTypes =
        this.shortcuts
            .filter(item => (item.type === type ? enabled : item.enabled))
            .map(item => item.type);
    if (nextEnabledTypes.length === 0) {
      return;
    }
    this.shortcuts = this.shortcuts.map(
        item => (item.type === type ? {...item, enabled} : item));
    const requestId = ++this.updateRequestId_;
    const result = await this.handler_.setEnabledShortcuts(nextEnabledTypes);
    if (requestId === this.updateRequestId_ && result?.shortcuts) {
      this.shortcuts = result.shortcuts;
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-chrome-shortcuts-widget': ChromeShortcutsWidgetElement;
  }
}

customElements.define(
    ChromeShortcutsWidgetElement.is, ChromeShortcutsWidgetElement);

async function createChromeShortcutsElement():
    Promise<ChromeShortcutsWidgetElement|null> {
  const {shortcuts} =
      await ChromeShortcutsProxyImpl.getInstance().handler.getShortcuts();
  if (!shortcuts.some(shortcut => shortcut.enabled)) {
    return null;
  }
  const element = document.createElement('ntp-chrome-shortcuts-widget');
  element.shortcuts = shortcuts;
  return element;
}

export const chromeShortcutsDescriptor: ModuleDescriptor = new ModuleDescriptor(
    /*id=*/ 'chrome_shortcuts', createChromeShortcutsElement);
