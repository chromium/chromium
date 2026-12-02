// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {SettingsTranslatePageElement} from './translate_page.js';
import {getHtml as getAlwaysTranslateHtml} from './translate_page_always_translate.html.js';
import {getHtml as getNeverTranslateHtml} from './translate_page_never_translate.html.js';

export function getHtml(this: SettingsTranslatePageElement) {
  return html`<!--_html_template_start_-->
<settings-section page-title="$i18n{translatePageTitle}">
  <settings-toggle-button id="offerTranslateOtherLanguages"
      pref-key="translate.enabled" label="$i18n{offerToEnableTranslate}"
      sub-label="$i18n{offerToEnableTranslateSublabel}"
      @settings-boolean-control-change="${
          this.onOfferTranslateOtherLanguagesSettingsBooleanControlChange_}">
  </settings-toggle-button>
  <cr-collapse id="targetLanguageCollapse"
      ?opened="${!!this.translateEnabledPref_?.value}">
    <div class="cr-row continuation">
      <div id="targetLanguageLabel" class="flex cr-padded-text"
          aria-hidden="true">
        $i18n{targetLanguageLabel}
      </div>
      <select id="targetLanguage" class="md-select"
          aria-labelledby="targetLanguageLabel"
          @change="${this.onTargetLanguageChange_}">
        ${this.getSupportedLanguages_().map(item => html`
          <option value="${item.code}"
              ?selected="${this.translateLanguageEqual_(
                  item.code, this.translateTarget_)}">
            ${this.getTargetLanguageDisplayOption_(item)}
          </option>
        `)}
      </select>
    </div>
    ${!this.settingsRefresh2026Enabled_ ? html`
      ${getAlwaysTranslateHtml.bind(this)()}
      ${getNeverTranslateHtml.bind(this)()}
    ` : ''}
  </cr-collapse>
</settings-section>

${this.settingsRefresh2026Enabled_ ? html`
  <cr-collapse id="translateSectionsCollapse"
      ?opened="${!!this.translateEnabledPref_?.value}">
    <settings-section id="alwaysTranslateSection">
      ${getAlwaysTranslateHtml.bind(this)()}
    </settings-section>
    <settings-section id="neverTranslateSection">
      ${getNeverTranslateHtml.bind(this)()}
    </settings-section>
  </cr-collapse>
` : ''}

${this.showAddAlwaysTranslateDialog_ ? html`
  <settings-add-languages-dialog id="alwaysTranslateDialog"
      .languages="${this.addLanguagesDialogLanguages_}"
      @close="${this.onAlwaysTranslateDialogClose_}"
      @languages-added="${this.onAlwaysTranslateLanguagesAdded_}">
  </settings-add-languages-dialog>
` : ''}
${this.showAddNeverTranslateDialog_ ? html`
  <settings-add-languages-dialog id="neverTranslateDialog"
      .languages="${this.addLanguagesDialogLanguages_}"
      @close="${this.onNeverTranslateDialogClose_}"
      @languages-added="${this.onNeverTranslateLanguagesAdded_}">
  </settings-add-languages-dialog>
` : ''}
<!--_html_template_end_-->`;
}
