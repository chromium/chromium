// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/icons.html.js';
import '../../../icons.html.js';
import '../../../module_header.js';

import {getFaviconForPageURL} from 'chrome://resources/js/icon.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {I18nMixinLit, loadTimeData} from '../../../../i18n_setup.js';
import type {RecentlyClosedEntry} from '../../../../recently_closed.mojom-webui.js';
import {browserProxyFactory, EntryType} from '../../../../recently_closed.mojom-webui.js';
import {WindowProxy} from '../../../../window_proxy.js';
import {ModuleDescriptor} from '../../../module_descriptor.js';
import type {MenuItem, ModuleHeaderElement} from '../../../module_header.js';
import {hideOverflowingRows, WidgetOverflowObserver} from '../../widget_overflow_helper.js';

import {getCss} from './recently_closed_widget.css.js';
import {getHtml} from './recently_closed_widget.html.js';

export const REOPENED_DISPLAY_DURATION_MS = 10000;

export interface RecentlyClosedWidgetElement {
  $: {
    moduleHeader: ModuleHeaderElement,
    openHistoryLink: HTMLAnchorElement,
  };
}

const RecentlyClosedWidgetElementBase = I18nMixinLit(CrLitElement);

/**
 * The Recently Closed widget, which surfaces recently closed tabs and windows
 * on the New Tab Page.
 */
export class RecentlyClosedWidgetElement extends
    RecentlyClosedWidgetElementBase {
  static get is() {
    return 'ntp-recently-closed-widget';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      entries: {type: Array},
      removalTimers_: {type: Object},
    };
  }

  protected getMenuItems_(): MenuItem[] {
    return [
      {
        action: 'disable',
        icon: loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
            'modules:block' :
            'modules:block-old',
        text: this.i18nRecursive(
            '', 'modulesDisableButtonTextV2', 'widgetsRecentlyClosedTitle'),
      },
    ];
  }

  protected onDisableButtonClick_() {
    this.fire('disable-module', {
      message: this.i18n(
          'disableModuleToastMessage', this.i18n('widgetsRecentlyClosedTitle')),
    });
  }

  protected onOpenHistoryLinkClick_() {
    this.fire('usage');
  }


  accessor entries: RecentlyClosedEntry[] = [];

  private setEntriesListenerId_: number|null = null;
  // Updated entries while a restore request is in flight or a reopened removal
  // timer is active.
  private deferredEntries_: RecentlyClosedEntry[]|null = null;
  private restoringIds_: Set<number> = new Set();
  private accessor removalTimers_: Map<number, number> = new Map();
  private readonly overflowObserver_: WidgetOverflowObserver =
      new WidgetOverflowObserver(() => this.updateVisibleRows_());

  override connectedCallback() {
    super.connectedCallback();
    // Re-observe after the element is moved in the DOM (e.g. widget drag and
    // drop), since disconnecting tears the observer down.
    this.observeEntries_();
    const {callbackRouter, handler} = browserProxyFactory.getInstance();
    this.setEntriesListenerId_ =
        callbackRouter.setRecentlyClosedEntries.addListener(
            (entries: RecentlyClosedEntry[]) => {
              this.onEntriesUpdated_(entries);
            });
    handler.updateRecentlyClosedEntries();
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    if (this.setEntriesListenerId_ !== null) {
      browserProxyFactory.getInstance().callbackRouter.removeListener(
          this.setEntriesListenerId_);
      this.setEntriesListenerId_ = null;
    }
    for (const timerId of this.removalTimers_.values()) {
      WindowProxy.getInstance().clearTimeout(timerId);
    }
    this.removalTimers_ = new Map();
    this.restoringIds_.clear();
    this.deferredEntries_ = null;
    this.overflowObserver_.disconnect();
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);
    if (changedProperties.has('entries')) {
      // The entries list is replaced by the zero state when there are no
      // entries, so the observed element can change between renders.
      this.observeEntries_();
      this.updateVisibleRows_();
    }
  }

  private observeEntries_() {
    if (!this.isConnected) {
      return;
    }
    this.overflowObserver_.observe(
        this.shadowRoot.querySelector<HTMLElement>('#entries'));
  }

  /**
   * Hides whole trailing rows that do not fit the entries list so that rows
   * are never clipped, while always keeping the first row visible.
   */
  private updateVisibleRows_() {
    const list = this.shadowRoot.querySelector<HTMLElement>('#entries');
    if (!list) {
      return;
    }
    const rows = Array.from(list.querySelectorAll<HTMLElement>('.entry'));
    hideOverflowingRows(list, rows, {keepFirst: true});
  }

  private hasActiveReopen_(): boolean {
    return this.restoringIds_.size > 0 || this.removalTimers_.size > 0;
  }

  private applyDeferredEntries_(): boolean {
    if (this.hasActiveReopen_() || this.deferredEntries_ === null) {
      return false;
    }
    this.entries = this.deferredEntries_;
    this.deferredEntries_ = null;
    return true;
  }

  private onEntriesUpdated_(entries: RecentlyClosedEntry[]) {
    if (this.hasActiveReopen_()) {
      this.deferredEntries_ = entries;
      return;
    }
    this.entries = entries;
  }

  protected isTabEntry_(entry: RecentlyClosedEntry): boolean {
    return entry.type === EntryType.kTab;
  }

  protected isReopened_(entry: RecentlyClosedEntry): boolean {
    return this.removalTimers_.has(entry.sessionId);
  }

  protected getFaviconStyle_(entry: RecentlyClosedEntry): string {
    return entry.url ?
        `background-image: ${getFaviconForPageURL(entry.url, false)};` :
        '';
  }

  protected async onEntryClick_(e: Event) {
    const sessionId =
        Number((e.currentTarget as HTMLElement).dataset['sessionId']);
    if (Number.isNaN(sessionId) || this.restoringIds_.has(sessionId) ||
        this.removalTimers_.has(sessionId)) {
      return;
    }

    this.restoringIds_.add(sessionId);
    this.fire('usage');
    const {restored} =
        await browserProxyFactory.getInstance().handler.restoreEntry(sessionId);
    if (!this.restoringIds_.delete(sessionId)) {
      return;
    }
    if (!restored) {
      this.applyDeferredEntries_();
      this.entries =
          this.entries.filter(entry => entry.sessionId !== sessionId);
      return;
    }

    const timerId = WindowProxy.getInstance().setTimeout(() => {
      const nextTimers = new Map(this.removalTimers_);
      nextTimers.delete(sessionId);
      this.removalTimers_ = nextTimers;
      if (!this.applyDeferredEntries_()) {
        this.entries =
            this.entries.filter(entry => entry.sessionId !== sessionId);
      }
    }, REOPENED_DISPLAY_DURATION_MS);
    this.removalTimers_ = new Map(this.removalTimers_).set(sessionId, timerId);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-recently-closed-widget': RecentlyClosedWidgetElement;
  }
}

customElements.define(
    RecentlyClosedWidgetElement.is, RecentlyClosedWidgetElement);

function createRecentlyClosedElement():
    Promise<RecentlyClosedWidgetElement|null> {
  return Promise.resolve(document.createElement('ntp-recently-closed-widget'));
}

export const recentlyClosedDescriptor: ModuleDescriptor = new ModuleDescriptor(
    /*id=*/ 'recently_closed', createRecentlyClosedElement);
