// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/cr_elements/i18n_html.js';

import type {I18nHtmlTemplateViolationsElement} from './with_webui_plugin_i18n_html_import_template_violations.js';

export function getHtml(this: I18nHtmlTemplateViolationsElement) {
  if (!this.reactiveStr_) {
    return html``;
  }
  return html`
<div ?hidden="${this.reactiveStr_}">$i18n{greeting}</div>
<div title=$i18n{unquotedAttr}></div>
<div style="$i18n{styleAttr}"></div>
<div>${this.nonReactiveProp_}</div>`;
}
