// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome/browser/resources/history/searched_label.js';
import 'chrome/browser/resources/history/shared_icons.html.js';
import 'ui/webui/resources/cr_elements/cr_collapse/cr_collapse.js';
import 'ui/webui/resources/cr_elements/cr_icon/cr_icon.js';
import 'ui/webui/resources/cr_elements/cr_icon_button/cr_icon_button.js';
import 'ui/webui/resources/cr_elements/icons.html.js';
import '/strings.m.js';

import {BrowserProxyImpl} from 'chrome/browser/resources/history/browser_proxy.js';
import {SYNCED_TABS_HISTOGRAM_NAME, SyncedTabsHistogram} from 'chrome/browser/resources/history/constants.js';
import {eventToClickModifiers} from 'chrome/browser/resources/history/mouse_event_util.js';
import {getCss} from 'chrome/browser/resources/history/synced_device_card.css.js';
import {getHtml} from 'chrome/browser/resources/history/synced_device_card.html.js';
import type {PropertyValues} from 'third_party/lit/v3_0/lit.rollup.js';
import {CrLitElement} from 'third_party/lit/v3_0/lit.rollup.js';
import type {ForeignSessionWindow} from 'ui/webui/resources/cr_components/history/foreign_sessions.mojom-webui.js';
import {browserProxyFactory} from 'ui/webui/resources/cr_components/history/foreign_sessions.mojom-webui.js';
import type {CrCollapseElement} from 'ui/webui/resources/cr_elements/cr_collapse/cr_collapse.js';
import {FocusRow} from 'ui/webui/resources/js/focus_row.js';
import {getFaviconForPageURL} from 'ui/webui/resources/js/icon.js';
import {loadTimeData} from 'ui/webui/resources/js/load_time_data.js';

export interface HistorySyncedDeviceCardElement {
  $: {
    cardHeading: HTMLElement,
    collapseButton: HTMLElement,
    collapse: CrCollapseElement,
    menuButton: HTMLElement,
  };
}

export class HistorySyncedDeviceCardElement extends CrLitElement {
  static get is() {
    return 'history-synced-device-card';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      /**
       * The list of windows open for this device.
       */
      windows: {type: Array},

      // Name of the synced device.
      device: {type: String},

      // When the device information was last updated.
      lastUpdateTime: {type: String},

      // Whether the card is open.
      opened: {
        type: Boolean,
        notify: true,
      },

      searchTerm: {type: String},

      // Internal identifier for the device.
      sessionTag: {type: String},
    };
  }

  accessor device: string = '';
  accessor lastUpdateTime: string = '';
  accessor windows: ForeignSessionWindow[] = [];
  accessor opened: boolean = true;
  accessor searchTerm: string = '';
  accessor sessionTag: string = '';

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);
    if (changedProperties.has('windows') ||
        changedProperties.has('searchTerm')) {
      this.notifyFocusUpdate_();
    }
    if (changedProperties.has('windows')) {
      this.updateIcons_();
    }
  }

  /**
   * Create FocusRows for this card. One is always made for the card heading and
   * one for each window header and result if the card is open.
   */
  createFocusRows(): FocusRow[] {
    const titleRow = new FocusRow(this.$.cardHeading, null);
    titleRow.addItem('menu', '#menuButton');
    titleRow.addItem('collapse', '#collapseButton');
    const rows = [titleRow];
    if (this.opened) {
      this.shadowRoot
          .querySelectorAll<HTMLElement>('.window-header, .item-container')
          .forEach(function(el) {
            const row = new FocusRow(el, null);
            if (el.classList.contains('window-header')) {
              row.addItem('open-window', '.open-window-button');
            } else {
              row.addItem('link', '.website-link');
            }
            rows.push(row);
          });
    }
    return rows;
  }

  /** Open a single synced tab. */
  protected onLinkClick_(e: MouseEvent) {
    BrowserProxyImpl.getInstance().recordHistogram(
        SYNCED_TABS_HISTOGRAM_NAME, SyncedTabsHistogram.LINK_CLICKED,
        SyncedTabsHistogram.LIMIT);
    browserProxyFactory.getInstance().handler.openForeignSessionTab(
        this.sessionTag,
        Number((e.currentTarget as HTMLElement).dataset['sessionId']),
        eventToClickModifiers(e));
    e.preventDefault();
  }

  protected onOpenWindowClick_(e: Event) {
    BrowserProxyImpl.getInstance().recordHistogram(
        SYNCED_TABS_HISTOGRAM_NAME, SyncedTabsHistogram.OPEN_WINDOW,
        SyncedTabsHistogram.LIMIT);
    browserProxyFactory.getInstance().handler.openForeignSessionWindow(
        this.sessionTag,
        Number((e.currentTarget as HTMLElement).dataset['windowId']));
  }

  protected onLinkAuxclick_(e: MouseEvent) {
    if (e.button === 1) {
      this.onLinkClick_(e);
    }
  }

  protected onCardHeadingClick_() {
    this.toggleTabCard();
  }

  /**
   * Toggles the dropdown display of synced tabs for each device card.
   */
  async toggleTabCard() {
    const histogramValue = this.opened ? SyncedTabsHistogram.COLLAPSE_SESSION :
                                         SyncedTabsHistogram.EXPAND_SESSION;

    BrowserProxyImpl.getInstance().recordHistogram(
        SYNCED_TABS_HISTOGRAM_NAME, histogramValue, SyncedTabsHistogram.LIMIT);

    this.opened = !this.opened;

    await this.updateComplete;  // Wait until focusable elements are updated.
    this.fire('update-focus-grid');
  }

  private notifyFocusUpdate_() {
    // Refresh focus after all rows are rendered.
    this.fire('update-focus-grid');
  }

  /**
   * When the synced tab information is set, the icon associated with the tab
   * website is also set.
   */
  private updateIcons_() {
    setTimeout(() => {
      const icons =
          this.shadowRoot.querySelectorAll<HTMLElement>('.website-icon');

      let i = 0;
      for (const win of this.windows) {
        for (const tab of win.tabs) {
          // Entries on this UI are coming strictly from sync, so we can set
          // |isSyncedUrlForHistoryUi| to true on the getFavicon call below.
          icons[i]!.style.backgroundImage =
              getFaviconForPageURL(tab.url, true, tab.remoteIconUrlForUma);
          i++;
        }
      }
    }, 0);
  }

  protected getWindowTitle_(windowIndex: number): string {
    const numTabs = this.windows[windowIndex]!.tabs.length;
    return numTabs === 1 ?
        loadTimeData.getStringF(
            'syncedTabsWindowHeaderSingular', windowIndex + 1) :
        loadTimeData.getStringF(
            'syncedTabsWindowHeaderPlural', windowIndex + 1, numTabs);
  }

  protected getOpenWindowTitle_(windowIndex: number): string {
    const numTabs = this.windows[windowIndex]!.tabs.length;
    return numTabs === 1 ?
        loadTimeData.getStringF('openWindowSingular', windowIndex + 1) :
        loadTimeData.getStringF('openWindowPlural', windowIndex + 1, numTabs);
  }

  protected getCollapseIcon_(): string {
    return this.opened ? 'cr:keyboard-arrow-up' : 'cr:keyboard-arrow-down';
  }

  protected getCollapseTitle_(): string {
    return this.opened ? loadTimeData.getString('collapseSessionButton') :
                         loadTimeData.getString('expandSessionButton');
  }

  protected onMenuButtonClick_(e: Event) {
    this.fire('synced-device-card-open-menu', {
      target: e.target,
      tag: this.sessionTag,
    });
    e.stopPropagation();  // Prevent cr-collapse.
  }

  protected onLinkContextmenu_() {
    BrowserProxyImpl.getInstance().recordHistogram(
        SYNCED_TABS_HISTOGRAM_NAME, SyncedTabsHistogram.LINK_RIGHT_CLICKED,
        SyncedTabsHistogram.LIMIT);
  }

  protected onOpenedChanged_(e: CustomEvent<{value: boolean}>) {
    this.opened = e.detail.value;
  }
}

// Exported to be used in the autogenerated Lit template file
export type SyncedDeviceCardElement = HistorySyncedDeviceCardElement;

declare global {
  interface HTMLElementTagNameMap {
    'history-synced-device-card': HistorySyncedDeviceCardElement;
  }
}

customElements.define(
    HistorySyncedDeviceCardElement.is, HistorySyncedDeviceCardElement);
