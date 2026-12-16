// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/icons.html.js';
import '../icons.html.js';

import type {CrButtonElement} from 'chrome://resources/cr_elements/cr_button/cr_button.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {I18nMixinLit} from '../../i18n_setup.js';
import {WindowProxy} from '../../window_proxy.js';

import {getCss} from './widget_sign_in_prompt.css.js';
import {getHtml} from './widget_sign_in_prompt.html.js';

export const SIGN_IN_URL = 'https://accounts.google.com/';

export interface WidgetSignInPromptElement {
  $: {
    container: HTMLElement,
    description: HTMLElement,
    heading: HTMLElement,
    icon: HTMLElement,
    signInButton: CrButtonElement,
  };
}

const WidgetSignInPromptElementBase = I18nMixinLit(CrLitElement);

/**
 * Shared sign-in prompt shown inside NTP widget cards that require a signed-in
 * Google account.
 */
export class WidgetSignInPromptElement extends WidgetSignInPromptElementBase {
  static get is() {
    return 'ntp-widget-sign-in-prompt';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      description: {type: String},
      heading: {type: String},
      icon: {type: String},
    };
  }

  accessor description: string = '';
  accessor heading: string = '';
  accessor icon: string = '';

  protected onSignInClick_() {
    this.fire('usage');
    WindowProxy.getInstance().navigate(SIGN_IN_URL);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-widget-sign-in-prompt': WidgetSignInPromptElement;
  }
}

customElements.define(WidgetSignInPromptElement.is, WidgetSignInPromptElement);
