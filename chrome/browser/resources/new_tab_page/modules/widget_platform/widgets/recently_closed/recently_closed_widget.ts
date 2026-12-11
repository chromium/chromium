// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/icons.html.js';
import '../../../icons.html.js';
import '../../../module_header.js';

import {getFaviconForPageURL} from 'chrome://resources/js/icon.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {I18nMixinLit, loadTimeData} from '../../../../i18n_setup.js';
import type {RecentlyClosedEntry} from '../../../../recently_closed.mojom-webui.js';
import {browserProxyFactory, EntryType} from '../../../../recently_closed.mojom-webui.js';
import {ModuleDescriptor} from '../../../module_descriptor.js';
import type {MenuItem, ModuleHeaderElement} from '../../../module_header.js';

import {getCss} from './recently_closed_widget.css.js';
import {getHtml} from './recently_closed_widget.html.js';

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

  override connectedCallback() {
    super.connectedCallback();
    const {callbackRouter, handler} = browserProxyFactory.getInstance();
    this.setEntriesListenerId_ =
        callbackRouter.setRecentlyClosedEntries.addListener(
            (entries: RecentlyClosedEntry[]) => {
              this.entries = entries;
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
  }

  protected isTabEntry_(entry: RecentlyClosedEntry): boolean {
    return entry.type === EntryType.kTab;
  }

  protected getFaviconStyle_(entry: RecentlyClosedEntry): string {
    return entry.url ?
        `background-image: ${getFaviconForPageURL(entry.url, false)};` :
        '';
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
