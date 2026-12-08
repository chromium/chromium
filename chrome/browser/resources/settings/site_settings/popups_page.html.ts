// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {ContentSettingsTypes} from './constants.js';
import type {PopupsPageElement} from './popups_page.js';

export function getHtml(this: PopupsPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsCategoryPopups}"
    search-label="$i18n{siteSettingsAllSitesFilter}"
    search-icon="settings20:filter-list"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsPopupsDescription}
  </div>
  <settings-category-default-radio-group
      .category="${ContentSettingsTypes.POPUPS}"
      allow-option-label="$i18n{siteSettingsPopupsAllowed}"
      allow-option-icon="cr:open-in-new"
      block-option-label="$i18n{siteSettingsPopupsBlocked}"
      block-option-icon="privacy:open-in-new-off">
  </settings-category-default-radio-group>
  <category-setting-exceptions .category="${ContentSettingsTypes.POPUPS}"
      allow-header="$i18n{siteSettingsPopupsAllowedExceptions}"
      block-header="$i18n{siteSettingsPopupsBlockedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
</settings-subpage>
<!--_html_template_end_-->`;
}
