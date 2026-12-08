// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {BluetoothScanningPageElement} from './bluetooth_scanning_page.js';
import {ContentSettingsTypes} from './constants.js';

export function getHtml(this: BluetoothScanningPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsBluetoothScanning}"
    search-label="$i18n{siteSettingsAllSitesFilter}"
    search-icon="settings20:filter-list"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsBluetoothScanningDescription}
  </div>
  <settings-category-default-radio-group
      .category="${ContentSettingsTypes.BLUETOOTH_SCANNING}"
      ask-option-label="$i18n{siteSettingsBluetoothScanningAsk}"
      ask-option-icon="settings:bluetooth-searching"
      block-option-label="$i18n{siteSettingsBluetoothScanningBlock}"
      block-option-icon="settings:bluetooth-disabled">
  </settings-category-default-radio-group>
  <category-setting-exceptions
      .category="${ContentSettingsTypes.BLUETOOTH_SCANNING}" read-only-list
      block-header="$i18n{siteSettingsBluetoothScanningBlockedExceptions}"
      allow-header="$i18n{siteSettingsBluetoothScanningAllowedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
</settings-subpage>
<!--_html_template_end_-->`;
}
