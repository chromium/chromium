// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {AutomaticFullScreenPageElement} from './automatic_full_screen_page.js';
import {ContentSettingsTypes} from './constants.js';

export function getHtml(this: AutomaticFullScreenPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsCategoryAutomaticFullscreen}"
    search-label="$i18n{siteSettingsAllSitesFilter}"
    search-icon="settings20:filter-list"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsAutomaticFullscreenDescription}
  </div>
  <category-setting-exceptions read-only-list
      .category="${ContentSettingsTypes.AUTOMATIC_FULLSCREEN}"
      allow-header="$i18n{siteSettingsAutomaticFullscreenAllowedExceptions}"
      block-header="$i18n{siteSettingsAutomaticFullscreenBlockedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
</settings-subpage>
<!--_html_template_end_-->`;
}
