// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/icons.html.js';
import '../module_header.js';
import './icons.html.js';

import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {ChromeShortcut, PageHandlerRemote} from '../../chrome_shortcuts.mojom-webui.js';
import {ChromeShortcutType} from '../../chrome_shortcuts.mojom-webui.js';
import {I18nMixinLit, loadTimeData} from '../../i18n_setup.js';
import {ModuleDescriptor} from '../module_descriptor.js';
import type {MenuItem, ModuleHeaderElement} from '../module_header.js';

import {ChromeShortcutsProxyImpl} from './chrome_shortcuts_proxy.js';
import {getCss} from './chrome_shortcuts_widget.css.js';
import {getHtml} from './chrome_shortcuts_widget.html.js';

const SHORTCUT_ICONS: Record<ChromeShortcutType, string> = {
  [ChromeShortcutType.kBookmarks]: 'chrome_shortcuts:star',
  [ChromeShortcutType.kReadingList]: 'chrome_shortcuts:reading-list',
  [ChromeShortcutType.kRecentTabs]: 'chrome_shortcuts:tab-recent',
  [ChromeShortcutType.kHistory]: 'cr:history',
};

export interface ChromeShortcutsWidgetElement {
  $: {
    moduleHeader: ModuleHeaderElement,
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
    };
  }

  accessor shortcuts: ChromeShortcut[] = [];
  private handler_: PageHandlerRemote =
      ChromeShortcutsProxyImpl.getInstance().handler;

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
    const index = Number((e.currentTarget as HTMLElement).dataset['index']);
    const shortcut = this.shortcuts[index];
    if (!shortcut) {
      return;
    }
    this.fire('usage');
    this.handler_.openShortcut(shortcut.type);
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
  if (shortcuts.length === 0) {
    return null;
  }
  const element = document.createElement('ntp-chrome-shortcuts-widget');
  element.shortcuts = shortcuts;
  return element;
}

export const chromeShortcutsDescriptor: ModuleDescriptor = new ModuleDescriptor(
    /*id=*/ 'chrome_shortcuts', createChromeShortcutsElement);
