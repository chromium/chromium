// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html, nothing} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {PresetChipElement, PresetItem} from './preset_chip.js';

export function getHtml(this: PresetChipElement) {
  return html`
<!--_html_template_start_-->
<button id="presetButton" class="preset-chip" type="button"
    ?hidden="${this.presets.length === 0}" aria-expanded="${this.menuOpen_}"
    aria-haspopup="menu" aria-controls="presetsMenu"
    aria-label="${this.getChipAriaLabel_()}" @click="${this.onChipClick_}">
  <cr-icon class="leading-icon" icon="ntp-preset-chip:grid-view"
      aria-hidden="true">
  </cr-icon>
  <span class="preset-label">${this.getActivePresetLabel_()}</span>
  <cr-icon class="dropdown-icon" icon="cr:arrow-drop-down" aria-hidden="true">
  </cr-icon>
</button>
${this.presets.length > 0 ? html`
  <cr-action-menu id="presetsMenu" @close="${this.onMenuClose_}">
    ${this.presets.map((item: PresetItem) => html`
      <button class="dropdown-item preset-row" type="button"
          role="menuitemradio" aria-checked="${this.isPresetActive_(item.id)}"
          data-preset-id="${item.id}" @click="${this.onPresetRowClick_}">
        <span class="preset-name">${item.label}</span>
        ${item.edited ? html`
          <span class="preset-edited">
            ${this.i18n('presetMenuEditedLabel')}
          </span>
        ` : nothing}
      </button>
    `)}
    <hr class="menu-divider">
    <button id="managePresetsButton" class="dropdown-item action-row"
        type="button" @click="${this.onManagePresetsClick_}">
      ${this.i18n('presetMenuManageAction')}
    </button>
  </cr-action-menu>
` : nothing}
<!--_html_template_end_-->`;
}
