// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '../controls/settings_toggle_button.js';
import '../settings_page/settings_subpage.js';

import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {SettingsViewMixinLit} from '../settings_page/settings_view_mixin_lit.js';
import {getCss as getSettingsSharedCss} from '../settings_shared_lit.css.js';

import {getHtml} from './agents_page.html.js';

const SettingsAgentsPageElementBase = SettingsViewMixinLit(CrLitElement);

export class SettingsAgentsPageElement extends SettingsAgentsPageElementBase {
  static get is() {
    return 'settings-agents-page';
  }

  static override get styles() {
    return getSettingsSharedCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  // SettingsViewMixinLit implementation.
  override focusBackButton() {
    this.shadowRoot.querySelector('settings-subpage')!.focusBackButton();
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'settings-agents-page': SettingsAgentsPageElement;
  }
}

customElements.define(SettingsAgentsPageElement.is, SettingsAgentsPageElement);
