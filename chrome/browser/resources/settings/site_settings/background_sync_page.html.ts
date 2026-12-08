// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {BackgroundSyncPageElement} from './background_sync_page.js';
import {ContentSettingsTypes} from './constants.js';

export function getHtml(this: BackgroundSyncPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsBackgroundSync}"
    search-label="$i18n{siteSettingsAllSitesFilter}"
    search-icon="settings20:filter-list"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsBackgroundSyncDescription}
  </div>
  <settings-category-default-radio-group
      .category="${ContentSettingsTypes.BACKGROUND_SYNC}"
      allow-option-label="$i18n{siteSettingsBackgroundSyncAllowed}"
      allow-option-icon="cr:sync"
      block-option-label="$i18n{siteSettingsBackgroundSyncBlocked}"
      block-option-sub-label="$i18n{siteSettingsBackgroundSyncBlockedSubLabel}"
      block-option-icon="privacy:sync-disabled">
  </settings-category-default-radio-group>
  <category-setting-exceptions
      .category="${ContentSettingsTypes.BACKGROUND_SYNC}"
      allow-header="$i18n{siteSettingsBackgroundSyncAllowedExceptions}"
      block-header="$i18n{siteSettingsBackgroundSyncBlockedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
</settings-subpage>
<!--_html_template_end_-->`;
}
