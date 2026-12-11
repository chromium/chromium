// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {QuickActionChipElement} from './quick_action_chip.js';

export function getHtml(this: QuickActionChipElement) {
  return html`<!--_html_template_start_-->
<cr-button id="button" class="tonal-button" role="link"
    aria-description="${this.getAriaDescription_()}" @click="${this.onClick_}">
  <cr-icon icon="${this.icon}" slot="prefix-icon" aria-hidden="true"></cr-icon>
  ${this.label}
</cr-button>
<!--_html_template_end_-->`;
}
