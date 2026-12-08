// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {AdsPageElement} from './ads_page.js';
import {ContentSettingsTypes} from './constants.js';

export function getHtml(this: AdsPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsAds}"
    search-label="$i18n{siteSettingsAllSitesFilter}"
    search-icon="settings20:filter-list"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsAdsDescription}
  </div>
  <settings-category-default-radio-group .category="${ContentSettingsTypes.ADS}"
      allow-option-label="$i18n{siteSettingsAdsAllowed}"
      allow-option-icon="privacy:web-asset"
      block-option-label="$i18n{siteSettingsAdsBlocked}"
      block-option-icon="privacy:web-asset-off">
  </settings-category-default-radio-group>
  <category-setting-exceptions .category="${ContentSettingsTypes.ADS}"
      read-only-list allow-header="$i18n{siteSettingsAdsAllowedExceptions}"
      block-header="$i18n{siteSettingsAdsBlockedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
</settings-subpage>
<!--_html_template_end_-->`;
}
