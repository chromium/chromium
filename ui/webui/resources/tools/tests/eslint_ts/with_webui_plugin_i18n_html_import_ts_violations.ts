// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/cr_elements/i18n_html.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';

export class TestI18nHtmlImportErrorElement extends CrLitElement {
  static get is() {
    return 'test-i18n-html-import-error';
  }

  override render() {
    return html`<div>$i18n{greeting}</div>`;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'test-i18n-html-import-error': TestI18nHtmlImportErrorElement;
  }
}

customElements.define(
    TestI18nHtmlImportErrorElement.is, TestI18nHtmlImportErrorElement);
