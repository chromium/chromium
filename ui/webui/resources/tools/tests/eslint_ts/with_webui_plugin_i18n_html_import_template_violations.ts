// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';

import {getHtml} from './with_webui_plugin_i18n_html_import_template_violations.html.js';

export class I18nHtmlTemplateViolationsElement extends CrLitElement {
  static get is() {
    return 'i18n-html-template-violations';
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      reactiveStr_: {type: String},
    };
  }

  protected accessor reactiveStr_: string = 'hello';
  protected nonReactiveProp_: string = 'not reactive';
}

declare global {
  interface HTMLElementTagNameMap {
    'i18n-html-template-violations': I18nHtmlTemplateViolationsElement;
  }
}

customElements.define(
    I18nHtmlTemplateViolationsElement.is, I18nHtmlTemplateViolationsElement);
