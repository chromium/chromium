// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {OverlayShimmerCanvasElement} from './overlay_shimmer_canvas.js';

export function getHtml(this: OverlayShimmerCanvasElement) {
  return html`<!--_html_template_start_-->
<canvas id="shaderCanvas"
    style="height: ${this.canvasHeight}px; width: ${this.canvasWidth}px;">
</canvas>
<!-- Provides image source for canvas; element is not displayed. -->
<div id="sparklesImgContainer">
  <img id="sparklesSvg" src="sparkles.svg" @load="${this.onSparklesLoad}">
</div>
<!--_html_template_end_-->`;
}
