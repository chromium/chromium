// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import './icons.html.js';

import {I18nMixinLit} from 'chrome://resources/cr_elements/i18n_mixin_lit.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {getCss} from './focus_mode_toggle.css.js';
import {getHtml} from './focus_mode_toggle.html.js';

const FocusModeToggleElementBase = I18nMixinLit(CrLitElement);

/**
 * Displays a vertical mode switcher rail on the New Tab Page to toggle between
 * Focus mode (widgets hidden) and Start mode (widgets visible).
 */
export class FocusModeToggleElement extends FocusModeToggleElementBase {
  static get is() {
    return 'ntp-focus-mode-toggle';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      focusMode: {type: Boolean, reflect: true},
      showBackgroundImage: {type: Boolean, reflect: true},
    };
  }

  accessor focusMode: boolean = false;
  accessor showBackgroundImage: boolean = false;

  protected onFocusClick_() {
    if (this.focusMode) {
      return;
    }
    this.fire('focus-mode-changed', {focusMode: true});
  }

  protected onStartClick_() {
    if (!this.focusMode) {
      return;
    }
    this.fire('focus-mode-changed', {focusMode: false});
  }

  protected onRailKeydown_(e: KeyboardEvent) {
    const focusButton =
        this.shadowRoot.querySelector<HTMLButtonElement>('#focusButton');
    const startButton =
        this.shadowRoot.querySelector<HTMLButtonElement>('#startButton');
    if (!focusButton || !startButton) {
      return;
    }

    if (e.key === 'ArrowDown' || e.key === 'ArrowUp') {
      e.preventDefault();
      const target = this.shadowRoot.activeElement === focusButton ||
              e.target === focusButton ?
          startButton :
          focusButton;
      target.focus();
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-focus-mode-toggle': FocusModeToggleElement;
  }
}

customElements.define(FocusModeToggleElement.is, FocusModeToggleElement);
