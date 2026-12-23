// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '../../../module_header.js';

import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {I18nMixinLit, loadTimeData} from '../../../../i18n_setup.js';
import type {OpenWindow} from '../../../../open_windows.mojom-webui.js';
import {browserProxyFactory} from '../../../../open_windows.mojom-webui.js';
import {ModuleDescriptor} from '../../../module_descriptor.js';
import type {MenuItem, ModuleHeaderElement} from '../../../module_header.js';

import {getCss} from './open_windows_widget.css.js';
import {getHtml} from './open_windows_widget.html.js';

export interface OpenWindowsWidgetElement {
  $: {
    moduleHeader: ModuleHeaderElement,
    openWindowButton: HTMLButtonElement,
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
    };
  }

  accessor windows: OpenWindow[] = [];

  private setOpenWindowsListenerId_: number|null = null;

  override connectedCallback() {
    super.connectedCallback();
    const {callbackRouter, handler} = browserProxyFactory.getInstance();
    this.setOpenWindowsListenerId_ =
        callbackRouter.setOpenWindows.addListener((windows: OpenWindow[]) => {
          this.windows = windows;
        });
    handler.updateOpenWindows();
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    if (this.setOpenWindowsListenerId_ !== null) {
      browserProxyFactory.getInstance().callbackRouter.removeListener(
          this.setOpenWindowsListenerId_);
      this.setOpenWindowsListenerId_ = null;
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
