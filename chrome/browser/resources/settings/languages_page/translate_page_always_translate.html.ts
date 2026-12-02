// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {SettingsTranslatePageElement} from './translate_page.js';

export function getHtml(this: SettingsTranslatePageElement) {
  return html`<!--_html_template_start_-->
<div class="cr-row continuation">
  <h2 class="flex">$i18n{automaticallyTranslateLanguages}</h2>
  <cr-button id="addAlwaysTranslate"
      class="${
          this.settingsRefresh2026Enabled_ ? '' : 'header-aligned-button'}"
      aria-label="$i18n{addAutomaticallyTranslateLanguagesAriaLabel}"
      @click="${this.onAddAlwaysTranslateLanguagesClick_}">
    $i18n{addLanguages}
  </cr-button>
</div>
<div id="alwaysTranslateListFrame" class="list-frame"
    ?hidden="${this.settingsRefresh2026Enabled_ &&
        !this.hasSome_(this.displayedAlwaysTranslateLanguages_)}">
  <div id="alwaysTranslateList" class="vertical-list" role="list">
    ${this.displayedAlwaysTranslateLanguages_.map(item => html`
      <div class="list-item" role="listitem">
        <div class="start cr-padded-text">${item.displayName}</div>
        <cr-icon-button class="icon-delete-gray"
            aria-label="${this.i18n(
                'removeAutomaticLanguageAriaLabel', item.displayName)}"
            data-code="${item.code}"
            @click="${this.onRemoveAlwaysTranslateLanguageClick_}"
            title="$i18n{delete}">
        </cr-icon-button>
      </div>
    `)}
  </div>
  <div id="noAlwaysTranslateLabel" class="list-item" role="listitem"
      ?hidden="${this.hasSome_(this.displayedAlwaysTranslateLanguages_) ||
          this.settingsRefresh2026Enabled_}">
    $i18n{noLanguagesAdded}
  </div>
</div>
<!--_html_template_end_-->`;
}
