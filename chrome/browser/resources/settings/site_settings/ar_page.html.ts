// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {ArPageElement} from './ar_page.js';
import {ContentSettingsTypes} from './constants.js';

export function getHtml(this: ArPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsAr}"
    search-label="$i18n{siteSettingsAllSitesFilter}"
    search-icon="settings20:filter-list"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsArDescription}
  </div>
  <settings-category-default-radio-group .category="${ContentSettingsTypes.AR}"
      ask-option-label="$i18n{siteSettingsArAsk}"
      ask-option-icon="privacy:cardboard"
      block-option-label="$i18n{siteSettingsArBlock}"
      block-option-icon="privacy:cardboard-off">
  </settings-category-default-radio-group>
  <category-setting-exceptions .category="${ContentSettingsTypes.AR}"
      read-only-list allow-header="$i18n{siteSettingsArAllowedExceptions}"
      block-header="$i18n{siteSettingsArBlockedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
</settings-subpage>
<!--_html_template_end_-->`;
}
