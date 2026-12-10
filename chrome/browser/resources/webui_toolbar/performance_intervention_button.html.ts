// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {PerformanceInterventionButtonElement} from './performance_intervention_button.js';

export function getHtml(this: PerformanceInterventionButtonElement) {
  return html`<!--_html_template_start_-->
<toolbar-chip-button id="button"
    class="icon-button ${this.hasHelpBubble ? 'help-anchor-highlight' : ''}"
    .buttonTabIndex="${0}" @click="${this.onClick_}"
    @pointerdown="${this.highlightTracker.onPointerdown}"
    .tooltip="${this.getTooltip_()}" .ariaLabel="${this.getLabel_()}">
  <cr-icon slot="prefix-icon" icon="webui-toolbar:speed"></cr-icon>
</toolbar-chip-button>
<!--_html_template_end_-->`;
}
