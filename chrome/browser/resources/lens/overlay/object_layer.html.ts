// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {ObjectLayerElement} from './object_layer.js';

export function getHtml(this: ObjectLayerElement) {
  return html`<!--_html_template_start_-->
<canvas id="objectSelectionCanvas" height="${this.canvasPhysicalHeight}"
    width="${this.canvasPhysicalWidth}"
    style="height: ${this.canvasHeight}px; width: ${this.canvasWidth}px;">
</canvas>
${this.renderedObjects.map((item, index) => html`
  <div style="${this.getObjectStyle(item)}" class="object" data-index="${index}"
      @pointerenter="${this.onObjectPointerenter_}"
      @pointerleave="${this.onObjectPointerleave_}">
  </div>
`)}
<!-- Provides image source for canvas; element is not displayed. -->
<div id="highlightImgContainer">
  <canvas id="highlightImgCanvas"></canvas>
</div>
<!--_html_template_end_-->`;
}
