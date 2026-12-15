// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';

import {html} from '../i18n_html.js';

export class TestI18nHtmlRelativeImportErrorElement extends CrLitElement {
  static get is() {
    return 'test-i18n-html-relative-import-error';
  }

  override render() {
    return html`<div>$i18n{greeting}</div>`;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'test-i18n-html-relative-import-error':
        TestI18nHtmlRelativeImportErrorElement;
  }
}

customElements.define(
    TestI18nHtmlRelativeImportErrorElement.is,
    TestI18nHtmlRelativeImportErrorElement);
