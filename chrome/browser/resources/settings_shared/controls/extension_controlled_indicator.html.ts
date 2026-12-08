// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {ExtensionControlledIndicatorElement} from './extension_controlled_indicator.js';

export function getHtml(this: ExtensionControlledIndicatorElement) {
  return html`<!--_html_template_start_-->
<img role="presentation" src="chrome://extension-icon/${this.extensionId}/20/1">
<span id="label">${this.getLabel_()}</span>
<cr-button id="manage" @click="${this.onManageClick_}">
  $i18n{manage}
  <cr-icon icon="cr:open-in-new" slot="suffix-icon"></cr-icon>
</cr-button>
${this.extensionCanBeDisabled ? html`
  <cr-button id="disable" @click="${this.onDisableClick_}">
    $i18n{disable}
  </cr-button>
` : ''}
<!--_html_template_end_-->`;
}
