// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {PdfDocumentsPageElement} from './pdf_documents_page.js';

export function getHtml(this: PdfDocumentsPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsPdfDocuments}"
    route-path="${this.routePath}">
  <div class="radio-group">
    <div class="secondary">$i18n{siteSettingsPdfsDescription}</div>
    <h2>$i18n{siteSettingsDefaultBehavior}</h2>
    <div class="secondary radio-sub-heading">
      $i18n{siteSettingsDefaultBehaviorDescription}
    </div>
    <settings-radio-group pref-key="plugins.always_open_pdf_externally"
        selectable-elements="settings-collapse-radio-button">
      <settings-collapse-radio-button no-collapse
          pref-key="plugins.always_open_pdf_externally"
          label="$i18n{siteSettingsPdfsAllowed}" name="true"
          ?disabled="${this.isGuest_}" icon="cr:download">
      </settings-collapse-radio-button>
      <settings-collapse-radio-button no-collapse
          pref-key="plugins.always_open_pdf_externally"
          label="$i18n{siteSettingsPdfsBlocked}" name="false"
          ?disabled="${this.isGuest_}" icon="privacy:open-in-browser">
      </settings-collapse-radio-button>
    </settings-radio-group>
  </div>
</settings-subpage>
<!--_html_template_end_-->`;
}
