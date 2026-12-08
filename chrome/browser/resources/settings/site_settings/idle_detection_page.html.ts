// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {ContentSettingsTypes} from './constants.js';
import type {IdleDetectionPageElement} from './idle_detection_page.js';

export function getHtml(this: IdleDetectionPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsIdleDetection}"
    search-label="$i18n{siteSettingsAllSitesFilter}"
    search-icon="settings20:filter-list"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsDeviceUseDescription}
  </div>
  <settings-category-default-radio-group
      .category="${ContentSettingsTypes.IDLE_DETECTION}"
      ask-option-label="$i18n{siteSettingsDeviceUseAsk}"
      ask-option-icon="settings:devices"
      block-option-label="$i18n{siteSettingsDeviceUseBlocked}"
      block-option-icon="privacy:devices-off">
  </settings-category-default-radio-group>
  <category-setting-exceptions
      .category="${ContentSettingsTypes.IDLE_DETECTION}"
      allow-header="$i18n{siteSettingsDeviceUseAllowedExceptions}"
      block-header="$i18n{siteSettingsDeviceUseBlockedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
</settings-subpage>
<!--_html_template_end_-->`;
}
