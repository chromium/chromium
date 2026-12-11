// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '../module_header.js';

import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {I18nMixinLit, loadTimeData} from '../../i18n_setup.js';
import {ModuleDescriptor} from '../module_descriptor.js';
import type {MenuItem, ModuleHeaderElement} from '../module_header.js';

import {getCss} from './chrome_shortcuts_widget.css.js';
import {getHtml} from './chrome_shortcuts_widget.html.js';

export interface ChromeShortcutsWidgetElement {
  $: {
    moduleHeader: ModuleHeaderElement,
  };
}

const ChromeShortcutsWidgetElementBase = I18nMixinLit(CrLitElement);

/**
 * The Chrome Shortcuts widget, which provides one-tap access to key Chrome
 * pages on the New Tab Page.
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

  protected onDisableButtonClick_() {
    this.fire('disable-module', {
      message: this.i18n(
          'disableModuleToastMessage',
          this.i18n('modulesChromeShortcutsTitle')),
    });
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-chrome-shortcuts-widget': ChromeShortcutsWidgetElement;
  }
}

customElements.define(
    ChromeShortcutsWidgetElement.is, ChromeShortcutsWidgetElement);

function createChromeShortcutsElement():
    Promise<ChromeShortcutsWidgetElement|null> {
  return Promise.resolve(
      document.createElement('ntp-chrome-shortcuts-widget'));
}

export const chromeShortcutsDescriptor: ModuleDescriptor = new ModuleDescriptor(
    /*id=*/ 'chrome_shortcuts', createChromeShortcutsElement);
