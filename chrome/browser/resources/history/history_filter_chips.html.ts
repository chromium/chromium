/* Copyright 2026 The Chromium Authors
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file. */

import type {HistoryFilterChipsElement} from 'chrome/browser/resources/history/history_filter_chips.js';
import {html} from 'ui/webui/resources/cr_elements/i18n_html.js';

export function getHtml(this: HistoryFilterChipsElement) {
  return html`
<div id="wrapper" style="position: relative;">
  <div class="filter-chip-container" role="group"
      aria-label="$i18n{sourceFilterChipsAriaLabel}">
    ${this.showTimePeriodFilter ? html`
      <div class="filter-chips">
        <cr-icon icon="cr:check" aria-hidden="true"></cr-icon>
        <select id="timePeriodSelect" class="md-select"
            @mousedown="${this.onTimePeriodSelectMousedown_}"
            @change="${this.onTimePeriodSelectChange_}">
          ${this.timePeriodOptions.map(item => html`
            <option value="${item.id}"
                .selected="${this.isTimePeriodSelected_(item)}">
              ${item.label}
            </option>
          `)}
        </select>
      </div>
    ` : ''}
    ${this.showDeviceFilter ? html`
      <div class="filter-chips">
        <cr-icon icon="cr:check" aria-hidden="true"></cr-icon>
        <select id="deviceFilterChip" class="md-select"
            @mousedown="${this.onDeviceSelectMousedown_}"
            @change="${this.onDeviceSelectChange_}">
          <option value="-1" .selected="${this.clientIds.length === 0}">
            $i18n{deviceFilterAllDevices}
          </option>
          ${this.devices.map((item, index) => html`
            <option value="${index}"
                .selected="${this.isDeviceSelected_(item)}">
              ${item.name}
            </option>
          `)}
        </select>
      </div>
    ` : ''}
    ${this.showActorFilter ? html`
      ${this.showActorFilterDropDownVersion_() ? html`
        <div class="filter-chips">
          <cr-icon icon="cr:check" aria-hidden="true"></cr-icon>
          <select id="actorFilterChip" class="md-select"
              @mousedown="${this.onActorSelectMousedown_}"
              @change="${this.onActorSelectChange_}">
            <option value="all"
                .selected="${
                    !this.isUserSelected() && !this.isActorSelected()}">
              $i18n{sourceFilterAllActors}
            </option>
            <option value="user" .selected="${this.isUserSelected()}">
              $i18n{sourceFilterChipUser}
            </option>
            <option value="actor" .selected="${this.isActorSelected()}">
              $i18n{sourceFilterChipActor}
            </option>
          </select>
        </div>
      ` : html`
        <cr-chip id="userVisitsChip" ?selected="${this.isUserSelected()}"
            @click="${this.onUserVisitsClick_}">
          <cr-icon icon="${this.getUserVisitsIcon_()}"></cr-icon>
          $i18n{sourceFilterChipUser}
        </cr-chip>
        <cr-chip id="actorVisitsChip" ?selected="${this.isActorSelected()}"
            @click="${this.onActorVisitsClick_}">
          <cr-icon icon="${this.getActorVisitsIcon_()}"></cr-icon>
          $i18n{sourceFilterChipActor}
        </cr-chip>
      `}
    ` : ''}
    ${this.hasActiveDomainFilter_() ? html`
      <div id="domainFilterChip">
        <cr-icon icon="cr:check" aria-hidden="true"></cr-icon>
        ${this.domain}
      </div>
    ` : ''}
    ${this.hasActiveFilter_() ? html`
      <cr-button id="clearAllButton" @click="${this.onClearAllClick_}">
        $i18n{resetFilters}
      </cr-button>
    ` : ''}
  </div>
</div>`;
}
