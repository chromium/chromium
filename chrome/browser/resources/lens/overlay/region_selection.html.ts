// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {RegionSelectionElement} from './region_selection.js';

export function getHtml(this: RegionSelectionElement) {
  return html`<!--_html_template_start_-->
<canvas id="regionSelectionCanvas" height="${this.canvasPhysicalHeight}"
    width="${this.canvasPhysicalWidth}"
    style="height: ${this.canvasHeight}px; width: ${this.canvasWidth}px;">
</canvas>
<!-- Provides image source for canvas; element is not displayed. -->
<div id="highlightImgContainer">
  <canvas id="highlightImgCanvas"></canvas>
</div>
<div id="keyboardSelection" @keyup="${this.onKeyboardSelectionKeyup_}"
    tabindex="0" role="button" aria-label="$i18n{searchScreenshot}">
</div>
<!--_html_template_end_-->`;
}
