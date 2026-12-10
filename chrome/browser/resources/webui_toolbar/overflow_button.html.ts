// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {OverflowButtonElement} from './overflow_button.js';

export function getHtml(this: OverflowButtonElement) {
  return html`<!--_html_template_start_-->
<toolbar-chip-button id="button"
    class="icon-button ${this.hasHelpBubble ? 'help-anchor-highlight' : ''}"
    .buttonTabIndex="${0}" disable-pressed-highlight
    @pointerdown="${this.onPointerdown_}" @click="${this.onClick_}"
    .tooltip="${this.getTooltip_()}" .ariaLabel="${this.getLabel_()}"
    .ariaHasPopup="${'menu'}"
    .ariaExpanded="${String(this.state.isContextMenuVisible)}"
    ?is-menu-open="${
        this.state.isContextMenuVisible || this.hasHighlightedOverflowAnchor_}">
  <cr-icon slot="prefix-icon" icon="webui-toolbar:keyboard_double_arrow_right"
      flip-in-rtl>
  </cr-icon>
</toolbar-chip-button>
<div id="overflowAnchors"></div>
<!--_html_template_end_-->`;
}
