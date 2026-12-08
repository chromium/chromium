// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {ContentSettingsTypes} from './constants.js';
import type {WindowManagementPageElement} from './window_management_page.js';

export function getHtml(this: WindowManagementPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsWindowManagement}"
    search-label="$i18n{siteSettingsAllSitesSearch}"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsWindowManagementDescription}
  </div>
  <settings-category-default-radio-group
      .category="${ContentSettingsTypes.WINDOW_MANAGEMENT}"
      ask-option-label="$i18n{siteSettingsWindowManagementAsk}"
      ask-option-icon="privacy:select-window"
      block-option-label="$i18n{siteSettingsWindowManagementBlocked}"
      block-option-icon="privacy:select-window-off">
  </settings-category-default-radio-group>
  <category-setting-exceptions
      .category="${ContentSettingsTypes.WINDOW_MANAGEMENT}"
      allow-header="$i18n{siteSettingsWindowManagementAskExceptions}"
      block-header="$i18n{siteSettingsWindowManagementBlockedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
</settings-subpage>
<!--_html_template_end_-->`;
}
