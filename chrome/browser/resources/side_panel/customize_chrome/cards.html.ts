// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html, nothing} from '//resources/lit/v3_0/lit.rollup.js';

import type {CardsElement} from './cards.js';

export function getHtml(this: CardsElement) {
  return html`<!--_html_template_start_-->
<div id="showToggleContainer"
    ?has-description="${Boolean(this.computeShowCardsToggleDescription_())}"
    @click="${this.onShowToggleClick_}">
  <customize-chrome-button-label id="showToggleTitle"
      label="$i18n{showCardsToggleTitle}"
      .labelDescription="${this.computeShowCardsToggleDescription_()}">
  </customize-chrome-button-label>
  <cr-policy-indicator indicator-type="devicePolicy"
      ?hidden="${!this.managedByPolicy_}">
  </cr-policy-indicator>
  <cr-toggle title="$i18n{showCardsToggleTitle}"
      aria-description="${
          this.computeShowCardsToggleDescription_() || nothing}"
      ?checked="${this.show_}" ?disabled="${this.managedByPolicy_}"
      @change="${this.onShowChange_}">
  </cr-toggle>
</div>
<div id="cards">
  <cr-collapse ?opened="${this.show_}" ?no-animation="${!this.initialized_}">
    <hr class="sp-hr">
    ${this.modules_.map((item, index) => html`
      <div class="card" data-index="${index}"
          ?has-description="${Boolean(item.description)}"
          @click="${this.onCardClick_}" ?hidden="${!item.visible}">
        <cr-checkbox class="card-checkbox label-first" data-index="${index}"
            ?checked="${item.enabled}" ?disabled="${this.managedByPolicy_}"
            title="${item.name}" @change="${this.onCardCheckboxChange_}">
          <customize-chrome-button-label class="card-label" label="${item.name}"
              label-description="${item.description}">
          </customize-chrome-button-label>
        </cr-checkbox>
      </div>
    `)}
  </cr-collapse>
</div>
<!--_html_template_end_-->`;
}
