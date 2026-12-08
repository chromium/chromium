// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {BackForwardButtonElement} from './back_forward_button.js';

export function getHtml(this: BackForwardButtonElement) {
  return html`<!--_html_template_start_-->
<!-- In maximized windows, the back button's leading margin expands the
  clickable hit target to the window edge (Fitts' law; see
  back_forward_button.css), and its pointer events reach the handlers below.
  The host also gets the tooltip as its title (see updated()), because
  toolbar-chip-button sets the title only on its inner button, and a disabled
  chip ignores pointer events, so the tooltip would never show while disabled.
  Disable the pressed highlight when Glow Up is enabled to avoid visual
  clashing with the interactive SMIL icon animation and glow styling. -->
<toolbar-chip-button id="button"
    class="icon-button ${this.hasHelpBubble ? 'help-anchor-highlight' : ''}"
    .buttonTabIndex="${0}" ?disabled="${!this.state.enabled}"
    ?disable-pressed-highlight="${this.glowUpEnabled}"
    .ariaLabel="${this.getAriaLabel_()}" .tooltip="${this.getTooltip_()}"
    .ariaDescription="${this.getAriaDescription_()}"
    ?is-menu-open="${this.state.isContextMenuVisible}"
    @pointerdown="${this.onPointerdown_}" @pointerup="${this.onPointerup_}"
    @pointercancel="${this.onPointercancel_}"
    @pointerenter="${this.onPointerenter_}"
    @contextmenu="${this.pressHandler_.onContextmenu}"
    @click="${this.onClick_}">
  <cr-icon id="icon" slot="prefix-icon" icon="${this.getIronIcon_()}"
      flip-in-rtl>
  </cr-icon>
</toolbar-chip-button>
<!--_html_template_end_-->`;
}
