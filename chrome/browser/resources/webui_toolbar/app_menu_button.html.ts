// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {AppMenuButtonElement} from './app_menu_button.js';

export function getHtml(this: AppMenuButtonElement) {
  return html`<!--_html_template_start_-->
<toolbar-chip-button id="button" class="${this.getHighlightClass_()}"
    .buttonTabIndex="${0}" ?is-menu-open="${this.state.isContextMenuVisible}"
    ?has-label="${this.shouldShowLabel_()}"
    ?outset-focus-ring="${this.shouldShowLabel_()}"
    @pointerdown="${this.onPointerdown_}" @pointerup="${this.onPointerup_}"
    @click="${this.onClick_}" @keydown="${this.onKeydown_}"
    @focusin="${this.onFocusin_}" @focusout="${this.onFocusout_}"
    .ariaLabel="${this.state.accessibilityText}" .ariaHasPopup="${'menu'}"
    .ariaExpanded="${this.state.isContextMenuVisible ? 'true' : 'false'}"
    .tooltip="${this.getTooltip_()}">
  ${this.state.labelText ? html`
    <span id="text">${this.state.labelText}</span>
  ` : ''}
  <cr-icon id="icon"
      icon="${this.glowUpActive ? this.getAnimatedIcon_() :
                                  'webui-toolbar:more_vert'}"
      slot="suffix-icon">
  </cr-icon>
</toolbar-chip-button>
<!--_html_template_end_-->`;
}
