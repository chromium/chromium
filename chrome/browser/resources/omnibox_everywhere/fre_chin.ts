// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_elements/cr_icon/cr_icon.js';
import '//resources/cr_elements/icons.html.js';

import {I18nMixinLit} from '//resources/cr_elements/i18n_mixin_lit.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';

import {getCss} from './fre_chin.css.js';
import {getHtml} from './fre_chin.html.js';

export enum FreChinMode {
  SHORTCUT_SETUP = 'shortcut-setup',
  SHORTCUT_REMINDER = 'shortcut-reminder',
}

const OmniboxEverywhereFreChinElementBase = I18nMixinLit(CrLitElement);

export class OmniboxEverywhereFreChinElement extends
    OmniboxEverywhereFreChinElementBase {
  static get is() {
    return 'fre-chin';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      mode: {
        type: String,
        reflect: true,
      },
      hotkeyTokens: {type: Array},
      dropdownOpen: {type: Boolean},
      isGoogleDse: {
        type: Boolean,
        reflect: true,
        attribute: 'is-google-dse',
      },
      smallLoomnibox: {
        type: Boolean,
        reflect: true,
        attribute: 'small-loomnibox',
      },
    };
  }

  accessor mode: FreChinMode = FreChinMode.SHORTCUT_SETUP;
  accessor hotkeyTokens: string[] = [];
  accessor dropdownOpen: boolean = false;
  accessor isGoogleDse: boolean = true;
  accessor smallLoomnibox: boolean = false;

  protected isSetupMode_(): boolean {
    return this.mode === FreChinMode.SHORTCUT_SETUP;
  }

  protected getChangeShortcutLabelHtml_(): TrustedHTML {
    return this.i18nAdvanced('loomniboxFreChangeShortcutIn', {
      attrs: ['class'],
    });
  }

  protected onCloseClick_() {
    this.fire('close');
  }
}

export type FreChinElement = OmniboxEverywhereFreChinElement;

declare global {
  interface HTMLElementTagNameMap {
    'fre-chin': OmniboxEverywhereFreChinElement;
  }
}

customElements.define(
    OmniboxEverywhereFreChinElement.is, OmniboxEverywhereFreChinElement);
