// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {BatterySaverButtonElement} from './battery_saver_button.js';

export function getHtml(this: BatterySaverButtonElement) {
  return html`
<toolbar-chip-button id="button"
    class="icon-button ${this.hasHelpBubble ? 'help-anchor-highlight' : ''}"
    .buttonTabIndex="${0}" .ariaLabel="${this.getLabel_()}"
    .ariaHasPopup="${'dialog'}" .tooltip="${this.getTooltip_()}"
    @click="${this.onClick_}">
  <cr-icon slot="prefix-icon" icon="webui-toolbar:battery_saver_refresh_custom">
  </cr-icon>
</toolbar-chip-button>`;
}
