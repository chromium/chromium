// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {SettingsHomePageElement} from './home_page.js';

export function getHtml(this: SettingsHomePageElement) {
  return html`<!--_html_template_start_-->
<settings-section>
<if expr="not is_chromeos">
  <div id="importDataRow" class="cr-row">
    <div id="importDataLabel" class="flex cr-padded-text">
      $i18n{importTitle}
    </div>
    <cr-button id="importDataDialogTrigger" class="cr-button-gap"
        @click="${this.onImportDataClick_}" aria-describedby="importDataLabel">
      $i18n{importCommit}
    </cr-button>
  </div>
</if>
</settings-section>

<if expr="not is_chromeos">
${this.showImportDataDialog_ ? html`
  <settings-import-data-dialog @close="${this.onImportDataDialogClose_}">
  </settings-import-data-dialog>
` : ''}
</if>
<!--_html_template_end_-->`;
}
