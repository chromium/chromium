// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {SettingsSearchEngineListDialogElement} from './search_engine_list_dialog.js';

export function getHtml(this: SettingsSearchEngineListDialogElement) {
  return html`<!--_html_template_start_-->
<cr-dialog id="dialog" @cancel="${this.onDialogCancel_}" show-on-attach
    class="${this.pickerWithMoreEnginesEnabled_ ? 'fixed-height' : ''}">
  <div slot="header">
    <h2 class="title">${this.getTitle_()}</h2>
    <div class="subtitle settings-supporting-text">${this.getSubtitle_()}</div>
    <cr-button id="moreEnginesButton"
        ?hidden="${!this.pickerWithMoreEnginesEnabled_}"
        @click="${this.onMoreEnginesClick_}">
      $i18n{searchEnginesMoreOptions}
    </cr-button>
  </div>
  <div slot="body" class="dialog-body">
    <cr-radio-group .selected="${this.selectedEngineId_}"
        @selected-changed="${this.onRadioGroupSelectedChanged_}">
      ${this.searchEngines.map(item => html`
        <cr-radio-button class="label-first" name="${item.id}">
          <div class="search-engine">
            <settings-search-engine-icon .engine="${item}">
            </settings-search-engine-icon>
            ${item.name}
            ${item.isRecommendedFromPolicy ? html`
              <cr-policy-indicator indicator-type="recommended"
                  tooltip-position="${
                      this.getPolicyIndicatorTooltipPosition_()}">
              </cr-policy-indicator>
            ` : ''}
          </div>
        </cr-radio-button>
      `)}
    </cr-radio-group>
  </div>
  <div slot="button-container">
    ${this.saveGuestChoice !== null ? html`
      <cr-checkbox id="saveGuestChoiceCheckbox"
          ?checked="${this.saveGuestChoice}"
          @checked-changed="${this.onSaveGuestChoiceCheckedChanged_}">
        $i18n{saveGuestChoiceText}
      </cr-checkbox>
    ` : ''}
    <cr-button id="cancelButton"
        class="${this.settingsRefresh2026Enabled_ ? 'tonal-button' : ''}"
        @click="${this.onCancelClick_}">
      $i18n{searchEnginesCancelButton}
    </cr-button>
    <cr-button id="setAsDefaultButton" class="action-button"
        @click="${this.onSetAsDefaultClick_}"
        ?disabled="${!this.searchEngines.length}">
      $i18n{searchEnginesSetAsDefaultButton}
    </cr-button>
  </div>
</cr-dialog>
<!--_html_template_end_-->`;
}
