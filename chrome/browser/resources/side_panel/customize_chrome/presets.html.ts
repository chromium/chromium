// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {PresetsElement} from './presets.js';

export function getHtml(this: PresetsElement) {
  return html`<!--_html_template_start_-->
<cr-radio-group aria-label="$i18n{presetsHeader}"
    .selected="${this.activePresetId_}"
    @selected-changed="${this.onRadioSelectionSelectedChanged_}"
    nested-selectable>
  ${this.presets_.map(item => html`
    <div class="option" data-preset-id="${item.id}"
        @click="${this.onOptionClick_}">
      <customize-chrome-button-label label="${item.label}"
          label-description="${item.sidePanelDescription}">
      </customize-chrome-button-label>
      <cr-radio-button name="${item.id}" label="${item.label}" hide-label-text>
        <!-- cr-radio-button's aria description references slotted content -->
        <span class="button-aria-describedby">
          ${item.sidePanelDescription}
        </span>
      </cr-radio-button>
    </div>
  `)}
</cr-radio-group>
<!--_html_template_end_-->`;
}
