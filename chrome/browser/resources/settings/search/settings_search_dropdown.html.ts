// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {SettingsSearchDropdownElement} from './settings_search_dropdown.js';

export function getHtml(this: SettingsSearchDropdownElement) {
  return html`<!--_html_template_start_-->
<div id="dropdown" role="listbox" aria-label="${this.getListboxAriaLabel_()}"
    ?hidden="${!this.open}" @pointerdown="${this.onDropdownPointerdown_}"
    @pointerleave="${this.onDropdownPointerleave_}">
  ${this.results_.map((item, index) => html`
    <div class="result" role="option"
        aria-selected="${index === this.selectedIndex_}" data-index="${index}"
        @click="${this.onResultClick_}"
        @pointerenter="${this.onResultPointerenter_}">
      <cr-icon class="result-icon" icon="${this.getResultIcon_(item)}"
          aria-hidden="true">
      </cr-icon>
      <div class="result-text">
        <div class="result-title"><!--
          -->${this.getTitleSegments_(item).map(segment => html`<!--
            -->${segment.isMatch ? html`<!--
              --><span class="match">${segment.text}</span><!--
            -->` : html`<!--
              -->${segment.text}<!--
            -->`}<!--
          -->`)}<!--
        --></div>
        ${item.breadcrumbs.length ? html`
          <div class="result-breadcrumbs cr-secondary-text">
            ${item.breadcrumbs.join(' > ')}
          </div>
        ` : ''}
      </div>
    </div>
  `)}
</div>
<!--_html_template_end_-->`;
}
