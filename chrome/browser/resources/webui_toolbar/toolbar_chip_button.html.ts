// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html, nothing} from '//resources/lit/v3_0/lit.rollup.js';

import type {ToolbarChipButtonElement} from './toolbar_chip_button.js';

export function getHtml(this: ToolbarChipButtonElement) {
  return html`<!--_html_template_start_-->
<button id="button" tabindex="${this.buttonTabIndex}"
    ?disabled="${this.disabled}" aria-label="${this.ariaLabel}"
    aria-description="${this.getAriaDescription_() ?? nothing}"
    aria-haspopup="${this.ariaHasPopup || nothing}"
    aria-expanded="${this.ariaExpanded || nothing}"
    aria-pressed="${this.ariaPressed || nothing}"
    role="${this.buttonRole || nothing}" title="${this.tooltip || ''}">
  <span id="background" class="iph-visual-target"></span>
  <slot name="prefix-icon" @slotchange="${this.onPrefixIconSlotchange_}"></slot>
  <slot></slot>
  <slot name="suffix-icon" @slotchange="${this.onSuffixIconSlotchange_}"></slot>
</button>
<!--_html_template_end_-->`;
}
