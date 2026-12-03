// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {HomeButtonElement} from './home_button.js';

export function getHtml(this: HomeButtonElement) {
  return html`<!--_html_template_start_-->
<toolbar-chip-button id="button"
    class="icon-button ${this.hasHelpBubble ? 'help-anchor-highlight' : ''}"
    .buttonTabIndex="${0}" @pointerdown="${this.pressHandler_.onPointerdown}"
    @pointerup="${this.pressHandler_.onPointerup}"
    @pointercancel="${this.pressHandler_.onPointercancel}"
    @click="${this.onClick_}" @contextmenu="${this.pressHandler_.onContextmenu}"
    @dragenter="${this.onDragEnter_}" @dragover="${this.onDragOver_}"
    @drop="${this.onDrop_}" .tooltip="${this.getTooltip_()}"
    .ariaLabel="${this.getLabel_()}"
    ?is-menu-open="${this.state.isContextMenuVisible}">
  <cr-icon slot="prefix-icon" icon="${this.getIronIcon_()}" flip-in-rtl>
  </cr-icon>
</toolbar-chip-button>
<!--_html_template_end_-->`;
}
