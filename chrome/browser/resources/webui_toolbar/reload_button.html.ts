// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {ReloadButtonElement} from './reload_button.js';

export function getHtml(this: ReloadButtonElement) {
  return html`<!--_html_template_start_-->
<toolbar-chip-button id="button"
    class="icon-button ${this.hasHelpBubble ? 'help-anchor-highlight' : ''}"
    .buttonTabIndex="${0}" .tooltip="${this.tooltip}"
    .ariaLabel="${this.accName_}"
    .ariaHasPopup="${String(this.state.canShowMenu)}"
    ?disabled="${this.disabled || this.fakeDisabledForTesting}"
    ?is-menu-open="${this.state.isContextMenuVisible}"
    ?disable-pressed-highlight="${this.glowUpEnabled}"
    @pointerdown="${this.onPointerdown_}" @pointerup="${this.onPointerup_}"
    @pointercancel="${this.pressHandler_.onPointercancel}"
    @contextmenu="${this.pressHandler_.onContextmenu}"
    @click="${this.onClick_}">
  <cr-icon id="icon" slot="prefix-icon" icon="${this.getIronIcon_()}"
      flip-in-rtl>
  </cr-icon>
</toolbar-chip-button>
<!--_html_template_end_-->`;
}
