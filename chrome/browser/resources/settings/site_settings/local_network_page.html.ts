// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {ContentSettingsTypes} from './constants.js';
import type {LocalNetworkPageElement} from './local_network_page.js';

export function getHtml(this: LocalNetworkPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsLocalNetwork}"
    search-label="$i18n{siteSettingsAllSitesFilter}"
    search-icon="settings20:filter-list"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsLocalNetworkDescription}
  </div>
  <settings-category-default-radio-group
      .category="${ContentSettingsTypes.LOCAL_NETWORK}"
      ask-option-label="$i18n{siteSettingsLocalNetworkAsk}"
      ask-option-icon="settings20:router"
      block-option-label="$i18n{siteSettingsLocalNetworkBlock}"
      block-option-icon="settings20:router-off">
  </settings-category-default-radio-group>
  <category-setting-exceptions .category="${ContentSettingsTypes.LOCAL_NETWORK}"
      block-header="$i18n{siteSettingsLocalNetworkBlockedExceptions}"
      allow-header="$i18n{siteSettingsLocalNetworkAllowedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
</settings-subpage>
<!--_html_template_end_-->`;
}
