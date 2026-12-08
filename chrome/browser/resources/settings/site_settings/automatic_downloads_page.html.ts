// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {AutomaticDownloadsPageElement} from './automatic_downloads_page.js';
import {ContentSettingsTypes} from './constants.js';

export function getHtml(this: AutomaticDownloadsPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsAutomaticDownloads}"
    search-label="$i18n{siteSettingsAllSitesFilter}"
    search-icon="settings20:filter-list"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsAutomaticDownloadsDescription}
  </div>
  <settings-category-default-radio-group
      .category="${ContentSettingsTypes.AUTOMATIC_DOWNLOADS}"
      ask-option-label="$i18n{siteSettingsAutomaticDownloadsAsk}"
      ask-option-icon="cr:download"
      block-option-label="$i18n{siteSettingsAutomaticDownloadsBlocked}"
      block-option-icon="privacy:file-download-off">
  </settings-category-default-radio-group>
  <category-setting-exceptions
      .category="${ContentSettingsTypes.AUTOMATIC_DOWNLOADS}"
      allow-header="$i18n{siteSettingsAutomaticDownloadsAllowedExceptions}"
      block-header="$i18n{siteSettingsAutomaticDownloadsBlockedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
</settings-subpage>
<!--_html_template_end_-->`;
}
