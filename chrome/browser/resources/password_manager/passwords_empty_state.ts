// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/icons.html.js';
import './icons.html.js';

import type {CrButtonElement} from 'chrome://resources/cr_elements/cr_button/cr_button.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {getCss} from './passwords_empty_state.css.js';
import {getHtml} from './passwords_empty_state.html.js';

export interface PasswordsEmptyStateElement {
  $: {
    addPasswordButton: CrButtonElement,
    importPasswordsButton: CrButtonElement,
  };
}

export class PasswordsEmptyStateElement extends CrLitElement {
  static get is() {
    return 'passwords-empty-state';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  protected getIllustrationHref_(): string {
    // <if expr="_google_chrome">
    return './images/passwords_empty_state.svg#EXPORT_passwordsEmptyState';
    // </if>
    // <if expr="not _google_chrome">
    return './images/passwords_empty_state_non_branded.svg' +
        '#EXPORT_passwordsEmptyState';
    // </if>
  }

  protected onAddPasswordClick_() {
    this.fire('add-password-click');
  }

  protected onImportPasswordsClick_() {
    this.fire('import-passwords-click');
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'passwords-empty-state': PasswordsEmptyStateElement;
  }
}

customElements.define(
    PasswordsEmptyStateElement.is, PasswordsEmptyStateElement);
