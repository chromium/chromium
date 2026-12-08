// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {ContentSettingsTypes} from './constants.js';
import type {LocalFontsPageElement} from './local_fonts_page.js';

export function getHtml(this: LocalFontsPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{fonts}"
    search-label="$i18n{siteSettingsAllSitesFilter}"
    search-icon="settings20:filter-list"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsFontsDescription}
  </div>
  <settings-category-default-radio-group
      .category="${ContentSettingsTypes.LOCAL_FONTS}"
      ask-option-label="$i18n{siteSettingsFontsAsk}"
      ask-option-icon="privacy:font-download"
      block-option-label="$i18n{siteSettingsFontsBlocked}"
      block-option-icon="privacy:font-download-off">
  </settings-category-default-radio-group>
  <category-setting-exceptions .category="${ContentSettingsTypes.LOCAL_FONTS}"
      block-header="$i18n{siteSettingsFontsBlockedExceptions}"
      allow-header="$i18n{siteSettingsFontsAllowedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
</settings-subpage>
<!--_html_template_end_-->`;
}
