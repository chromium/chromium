// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';

import type {CrButtonElement} from 'chrome://resources/cr_elements/cr_button/cr_button.js';
import {assert} from 'chrome://resources/js/assert.js';
import {OpenWindowProxyImpl} from 'chrome://resources/js/open_window_proxy.js';
import {CrLitElement, nothing} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {loadTimeData} from '../i18n_setup.js';
import {Router} from '../router.js';

import {getCss} from './quick_action_chip.css.js';
import {getHtml} from './quick_action_chip.html.js';

export interface QuickActionChipElement {
  $: {
    button: CrButtonElement,
  };
}

export class QuickActionChipElement extends CrLitElement {
  static get is() {
    return 'quick-action-chip';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      icon: {type: String},
      label: {type: String},
      url: {type: String},
    };
  }

  accessor icon: string = '';
  accessor label: string = '';
  accessor url: string = '';

  private parseSettingsUrl_(): URL|null {
    if (!this.url) {
      return null;
    }

    try {
      const parsedUrl = new URL(this.url);
      if (parsedUrl.protocol === 'chrome:' &&
          parsedUrl.hostname === 'settings') {
        return parsedUrl;
      }
    } catch {
      // Fall through to OpenWindowProxy for non-absolute URLs.
    }

    return null;
  }

  protected getAriaDescription_(): string|typeof nothing {
    if (!this.url || this.parseSettingsUrl_()) {
      return nothing;
    }
    return loadTimeData.getString('opensInNewTab');
  }

  protected onClick_() {
    assert(this.url);
    const settingsUrl = this.parseSettingsUrl_();
    if (settingsUrl) {
      const route =
          Router.getInstance().getRouteForPath(settingsUrl.pathname || '/');
      assert(route, `Invalid settings route for URL '${this.url}'`);
      Router.getInstance().navigateTo(
          route, settingsUrl.search ? settingsUrl.searchParams : undefined,
          /* removeSearch */ true);
      return;
    }

    OpenWindowProxyImpl.getInstance().openUrl(this.url);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'quick-action-chip': QuickActionChipElement;
  }
}

customElements.define(QuickActionChipElement.is, QuickActionChipElement);
