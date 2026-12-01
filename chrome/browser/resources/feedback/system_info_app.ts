// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '/shared/key_value_pair_viewer/key_value_pair_viewer.js';

import type {KeyValuePairEntry} from '/shared/key_value_pair_viewer/key_value_pair_entry.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {getCss} from './css/about_sys.css.js';
import {FeedbackBrowserProxyImpl} from './js/feedback_browser_proxy.js';
import {getHtml} from './system_info_app.html.js';

/**
 * Returns the keys of the log entries that won't be sent with the report,
 * from the optional JSON dialog argument `{"excludedKeys": [...]}`. They are
 * hidden so the preview matches what is sent.
 */
function getExcludedKeys(dialogArgs: string): Set<string> {
  if (!dialogArgs) {
    return new Set();
  }
  try {
    const parsed = JSON.parse(dialogArgs);
    if (Array.isArray(parsed?.excludedKeys)) {
      return new Set(parsed.excludedKeys.filter(
          (key: unknown): key is string => typeof key === 'string'));
    }
  } catch (e) {
    console.warn('Invalid system info dialog arguments', e);
  }
  return new Set();
}

export interface SystemInfoAppElement {
  $: {
    title: HTMLElement,
  };
}

export class SystemInfoAppElement extends CrLitElement {
  static get is() {
    return 'system-info-app';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      entries_: {type: Array},
      loading_: {
        type: Boolean,
        reflect: true,
      },
    };
  }

  protected accessor entries_: KeyValuePairEntry[] = [];
  protected accessor loading_: boolean = true;

  override async connectedCallback() {
    super.connectedCallback();
    const proxy = FeedbackBrowserProxyImpl.getInstance();
    const excludedKeys = getExcludedKeys(proxy.getDialogArguments());
    const entries = await proxy.getSystemInformation();
    this.entries_ = entries.filter(entry => !excludedKeys.has(entry.key));
    this.loading_ = false;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'system-info-app': SystemInfoAppElement;
  }
}

customElements.define(SystemInfoAppElement.is, SystemInfoAppElement);
