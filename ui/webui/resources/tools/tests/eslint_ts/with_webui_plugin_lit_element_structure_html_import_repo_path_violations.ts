// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {CrLitElement, html} from 'third_party/lit/v3_0/lit.rollup.js';

export class TestHtmlImportRepoPathErrorElement extends CrLitElement {
  static get is() {
    return 'test-html-import-repo-path-error';
  }

  override render() {
    return html`<div></div>`;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'test-html-import-repo-path-error': TestHtmlImportRepoPathErrorElement;
  }
}

customElements.define(
    TestHtmlImportRepoPathErrorElement.is, TestHtmlImportRepoPathErrorElement);
