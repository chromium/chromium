// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {ContentSettingsTypes} from './constants.js';
import type {InsecureContentPageElement} from './insecure_content_page.js';

export function getHtml(this: InsecureContentPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsCategoryInsecureContent}"
    search-label="$i18n{siteSettingsAllSitesFilter}"
    search-icon="settings20:filter-list"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsInsecureContentDescription}
  </div>
  <div class="cr-row first secondary">
    $i18n{siteSettingsInsecureContentBlock}
  </div>
  <category-setting-exceptions .category="${ContentSettingsTypes.MIXEDSCRIPT}"
      allow-header="$i18n{siteSettingsInsecureContentAllowedExceptions}"
      block-header="$i18n{siteSettingsInsecureContentBlockedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
</settings-subpage>
<!--_html_template_end_-->`;
}
