// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/icons.html.js';

import {I18nMixinLit} from '//resources/cr_elements/i18n_mixin_lit.js';
import {isMac} from '//resources/js/platform.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {getCss} from './fre_modal.css.js';
import {getHtml} from './fre_modal.html.js';

const OmniboxEverywhereFreModalElementBase = I18nMixinLit(CrLitElement);

export class OmniboxEverywhereFreModalElement extends
    OmniboxEverywhereFreModalElementBase {
  static get is() {
    return 'fre-modal';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      isGoogleDse: {
        type: Boolean,
        reflect: true,
        attribute: 'is-google-dse',
      },
      hotkeyTokens: {type: Array},
      dropdownOpen: {type: Boolean},
      smallLoomnibox: {
        type: Boolean,
        reflect: true,
        attribute: 'small-loomnibox',
      },
      isFuseboxEnabled: {type: Boolean},
    };
  }

  accessor isGoogleDse: boolean = true;
  accessor hotkeyTokens: string[] = [];
  accessor dropdownOpen: boolean = false;
  accessor smallLoomnibox: boolean = false;
  accessor isFuseboxEnabled: boolean = false;

  protected isMac_(): boolean {
    return isMac;
  }

  protected getMacMenubarImgSrc_(): string {
    if (!this.isGoogleDse) {
      return 'images/mac_menu_bar_loupe.png';
    }
    return this.smallLoomnibox ? 'images/mac_menu_bar_small.png' :
                                 'images/mac_menu_bar.png';
  }

  protected getWindowsTaskbarExpandedImgSrc_(): string {
    return this.isGoogleDse ? 'images/windows_taskbar_expanded.png' :
                              'images/windows_taskbar_expanded_loupe.png';
  }

  protected onCloseClick_() {
    this.fire('close');
  }
}

export type FreModalElement = OmniboxEverywhereFreModalElement;

declare global {
  interface HTMLElementTagNameMap {
    'fre-modal': OmniboxEverywhereFreModalElement;
  }
}

customElements.define(
    OmniboxEverywhereFreModalElement.is, OmniboxEverywhereFreModalElement);
