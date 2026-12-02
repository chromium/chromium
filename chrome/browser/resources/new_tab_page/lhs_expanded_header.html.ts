// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {LhsExpandedHeaderElement} from './lhs_expanded_header.js';

export function getHtml(this: LhsExpandedHeaderElement) {
  // clang-format off
  return html`<!--_html_template_start_-->
<slot></slot>
<cr-icon-button id="closeButton" @click="${this.onCloseClick_}"
    aria-label="${this.closeLabel_}">
</cr-icon-button>
<cr-tooltip id="closeTooltip" for="closeButton"
    position="${this.closeTooltipPosition_}" offset="16" animation-delay="0"
    hide-delay="0">
  ${this.closeLabel_}
</cr-tooltip>
<!--_html_template_end_-->`;
  // clang-format on
}
