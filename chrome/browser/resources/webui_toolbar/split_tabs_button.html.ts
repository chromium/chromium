// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {SplitTabsButtonElement} from './split_tabs_button.js';

export function getHtml(this: SplitTabsButtonElement) {
  return html`<!--_html_template_start_-->
<toolbar-chip-button id="button"
    class="icon-button ${this.hasHelpBubble ? 'help-anchor-highlight' : ''}"
    .buttonTabIndex="${0}" @click="${this.onClick}"
    @contextmenu="${this.onContextmenu}" @pointerdown="${this.onPointerdown}"
    .tooltip="${this.getTooltip_()}" .ariaLabel="${this.getLabel()}"
    .ariaHasPopup="${String(this.state.isCurrentTabSplit)}" ?is-menu-open="${
        this.state.isContextMenuVisible || this.state.isActionMenuVisible}"
    ?is-activated="${this.state.isCurrentTabSplit}">
  <cr-icon slot="prefix-icon" icon="${this.getIcon()}" flip-in-rtl></cr-icon>
</toolbar-chip-button>
<div class="status-indicator" ?hidden="${!this.state.isCurrentTabSplit}"></div>
<!--_html_template_end_-->`;
}
