// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {InitialGradientElement} from './initial_gradient.js';

export function getHtml(this: InitialGradientElement) {
  return html`<!--_html_template_start_-->
<div id="scrimContainer">
  <div id="initialGradientScrim"></div>
</div>
<!--_html_template_end_-->`;
}
