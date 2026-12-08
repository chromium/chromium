// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {ContentSettingsTypes} from './constants.js';
import type {LoopbackNetworkPageElement} from './loopback_network_page.js';

export function getHtml(this: LoopbackNetworkPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsLoopbackNetwork}"
    search-label="$i18n{siteSettingsAllSitesFilter}"
    search-icon="settings20:filter-list"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsLoopbackNetworkDescription}
  </div>
  <settings-category-default-radio-group
      .category="${ContentSettingsTypes.LOOPBACK_NETWORK}"
      ask-option-label="$i18n{siteSettingsLoopbackNetworkAsk}"
      ask-option-icon="settings20:desktop-windows"
      block-option-label="$i18n{siteSettingsLoopbackNetworkBlock}"
      block-option-icon="settings20:desktop-access-disabled">
  </settings-category-default-radio-group>
  <category-setting-exceptions
      .category="${ContentSettingsTypes.LOOPBACK_NETWORK}"
      block-header="$i18n{siteSettingsLoopbackNetworkBlockedExceptions}"
      allow-header="$i18n{siteSettingsLoopbackNetworkAllowedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
</settings-subpage>
<!--_html_template_end_-->`;
}
