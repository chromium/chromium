// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {SettingsTranslatePageElement} from './translate_page.js';

export function getHtml(this: SettingsTranslatePageElement) {
  return html`<!--_html_template_start_-->
<div class="cr-row continuation">
  <h2 class="flex">$i18n{neverTranslateLanguages}</h2>
  <cr-button id="addNeverTranslate"
      class="${
          this.settingsRefresh2026Enabled_ ? '' : 'header-aligned-button'}"
      aria-label="$i18n{addNeverTranslateLanguagesAriaLabel}"
      @click="${this.onAddNeverTranslateLanguagesClick_}">
    $i18n{addLanguages}
  </cr-button>
</div>
<div id="neverTranslateListFrame" class="list-frame"
    ?hidden="${this.settingsRefresh2026Enabled_ &&
        !this.hasSome_(this.displayedNeverTranslateLanguages_)}">
  <div id="neverTranslateList" class="vertical-list" role="list">
    ${this.displayedNeverTranslateLanguages_.map(item => html`
      <div class="list-item" role="listitem">
        <div class="start cr-padded-text">${item.displayName}</div>
        <cr-icon-button class="icon-delete-gray" value="${item.code}"
            ?disabled="${this.shouldDisableDeleteNeverTranslateLanguage_()}"
            aria-label="${
                this.i18n('removeNeverLanguageAriaLabel', item.displayName)}"
            data-code="${item.code}"
            @click="${this.onRemoveNeverTranslateLanguageClick_}"
            title="$i18n{delete}">
        </cr-icon-button>
      </div>
    `)}
  </div>
  <div id="noNeverTranslateLabel" class="list-item" role="listitem"
      ?hidden="${this.hasSome_(this.displayedNeverTranslateLanguages_) ||
          this.settingsRefresh2026Enabled_}">
    $i18n{noLanguagesAdded}
  </div>
</div>
<!--_html_template_end_-->`;
}
