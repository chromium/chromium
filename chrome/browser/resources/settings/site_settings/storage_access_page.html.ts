// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {ContentSetting, ContentSettingsTypes} from './constants.js';
import type {StorageAccessPageElement} from './storage_access_page.js';

export function getHtml(this: StorageAccessPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsStorageAccess}"
    search-label="$i18n{siteSettingsAllSitesFilter}"
    search-icon="settings20:filter-list"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{storageAccessDescription}
  </div>
  <settings-category-default-radio-group
      .category="${ContentSettingsTypes.STORAGE_ACCESS}"
      ask-option-label="$i18n{storageAccessAsk}"
      ask-option-icon="privacy:vr180-create2d"
      block-option-label="$i18n{storageAccessBlocked}"
      block-option-icon="privacy:vr180-create2d-off">
  </settings-category-default-radio-group>
  <!-- Exceptions section. -->
  <div class="content-settings-header">
    <h2>$i18n{siteSettingsCustomizedBehaviors}</h2>
    <div class="cr-secondary-text">
      $i18n{siteSettingsCustomizedBehaviorsDescription}
    </div>
  </div>
  <storage-access-site-list .categorySubtype="${ContentSetting.BLOCK}"
      category-header="$i18n{storageAccessBlockedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </storage-access-site-list>
  <storage-access-site-list .categorySubtype="${ContentSetting.ALLOW}"
      category-header="$i18n{storageAccessAllowedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </storage-access-site-list>
</settings-subpage>
<!--_html_template_end_-->`;
}
