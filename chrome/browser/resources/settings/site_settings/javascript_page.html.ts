// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {ContentSettingsTypes} from './constants.js';
import type {JavascriptPageElement} from './javascript_page.js';

export function getHtml(this: JavascriptPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsCategoryJavascript}"
    search-label="$i18n{siteSettingsAllSitesFilter}"
    search-icon="settings20:filter-list"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsJavascriptDescription}
  </div>
  <settings-category-default-radio-group
      .category="${ContentSettingsTypes.JAVASCRIPT}"
      allow-option-label="$i18n{siteSettingsJavascriptAllowed}"
      allow-option-icon="privacy:code"
      block-option-label="$i18n{siteSettingsJavascriptBlocked}"
      block-option-icon="privacy:code-off">
  </settings-category-default-radio-group>
  <category-setting-exceptions .category="${ContentSettingsTypes.JAVASCRIPT}"
      allow-header="$i18n{siteSettingsJavascriptAllowedExceptions}"
      block-header="$i18n{siteSettingsJavascriptBlockedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
</settings-subpage>
<!--_html_template_end_-->`;
}
