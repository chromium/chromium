// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {RelatedSettingsButtonElement} from './related_settings_button.js';

export function getHtml(this: RelatedSettingsButtonElement) {
  return html`<!--_html_template_start_-->
<button id="button" @click="${this.onClick_}"
    @mouseenter="${this.onMouseenter_}">
  <cr-ripple></cr-ripple>
  <cr-icon icon="${this.icon}" aria-hidden="true"></cr-icon>
  <span id="label">${this.label}</span>
</button>
<!--_html_template_end_-->`;
}
