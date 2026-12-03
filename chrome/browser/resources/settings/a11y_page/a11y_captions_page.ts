// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview
 * 'a11y-captions-page' is the Captions section of the
 * accessibility settings page when SettingsRefresh2026 is enabled.
 */
// <if expr="is_win or is_macosx">
import './live_caption.js';
// </if>
import 'chrome://resources/cr_elements/cr_link_row/cr_link_row.js';
import '../settings_page/settings_section.js';

// <if expr="is_win or is_macosx">
import {CaptionsBrowserProxyImpl} from '/shared/settings/a11y_page/captions_browser_proxy.js';
// </if>
import {focusWithoutInk} from 'chrome://resources/js/focus_without_ink.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

// <if expr="is_win or is_macosx">
import {loadTimeData} from '../i18n_setup.js';
// </if>
// <if expr="is_linux">
import {routes} from '../route.js';
import {Router} from '../router.js';

// </if>

import {getCss} from './a11y_captions_page.css.js';
import {getHtml} from './a11y_captions_page.html.js';

export interface A11yCaptionsPageElement {
  $: {
    captions: HTMLElement,
  };
}

export class A11yCaptionsPageElement extends CrLitElement {
  static get is() {
    return 'a11y-captions-page';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  // <if expr="is_macosx or is_win">
  protected readonly enableLiveCaption_: boolean =
      loadTimeData.getBoolean('enableLiveCaption');
  // </if>

  focusCaptions() {
    focusWithoutInk(this.$.captions);
  }

  getCaptionsControl(): HTMLElement {
    return this.$.captions;
  }

  protected onCaptionsClick_() {
    // <if expr="is_win or is_macosx">
    CaptionsBrowserProxyImpl.getInstance().openSystemCaptionsDialog();
    // </if>
    // <if expr="is_linux">
    Router.getInstance().navigateTo(routes.CAPTIONS);
    // </if>
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'a11y-captions-page': A11yCaptionsPageElement;
  }
}

customElements.define(A11yCaptionsPageElement.is, A11yCaptionsPageElement);
