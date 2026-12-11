// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {CursorTooltipElement} from './cursor_tooltip.js';

export function getHtml(this: CursorTooltipElement) {
  return html`<!--_html_template_start_-->
<div id="cursorTooltipContainer" class="${this.getHiddenCursorClass()}">
  <div id="cursorTooltip">
    <span class="tooltip-text">${this.tooltipMessage}</span>
  </div>
</div>
<!--_html_template_end_-->`;
}
