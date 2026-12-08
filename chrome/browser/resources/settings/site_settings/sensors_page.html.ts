// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {ContentSettingsTypes} from './constants.js';
import type {SensorsPageElement} from './sensors_page.js';

export function getHtml(this: SensorsPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsSensors}"
    search-label="$i18n{siteSettingsAllSitesSearch}"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsSensorsDescription}
  </div>
  ${this.isSensorsAllowAskBlockPermissionModelEnabled_ ? html`
    <settings-category-default-radio-group
        .category="${ContentSettingsTypes.SENSORS}"
        allow-option-label="$i18n{siteSettingsSensorsAllowed}"
        allow-option-icon="privacy:sensors"
        ask-option-label="$i18n{siteSettingsSensorsAsk}"
        ask-option-icon="privacy:sensors-ask-custom"
        block-option-label="$i18n{siteSettingsSensorsBlocked}"
        block-option-sub-label="$i18n{siteSettingsSensorsBlockedSubLabel}"
        block-option-icon="privacy:sensors-off">
    </settings-category-default-radio-group>
  ` : html`
    <settings-category-default-radio-group
        .category="${ContentSettingsTypes.SENSORS}"
        allow-option-label="$i18n{siteSettingsSensorsAllowed}"
        allow-option-icon="privacy:sensors"
        block-option-label="$i18n{siteSettingsSensorsBlocked}"
        block-option-sub-label="$i18n{siteSettingsSensorsBlockedSubLabel}"
        block-option-icon="privacy:sensors-off">
    </settings-category-default-radio-group>
  `}
  <category-setting-exceptions .category="${ContentSettingsTypes.SENSORS}"
      read-only-list allow-header="$i18n{siteSettingsSensorsAllowedExceptions}"
      block-header="$i18n{siteSettingsSensorsBlockedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
</settings-subpage>
<!--_html_template_end_-->`;
}
