// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {ContentSettingsTypes} from './constants.js';
import type {ImagesPageElement} from './images_page.js';

export function getHtml(this: ImagesPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsCategoryImages}"
    search-label="$i18n{siteSettingsAllSitesFilter}"
    search-icon="settings20:filter-list"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsImagesDescription}
  </div>
  <settings-category-default-radio-group
      .category="${ContentSettingsTypes.IMAGES}"
      allow-option-label="$i18n{siteSettingsImagesAllowed}"
      allow-option-icon="privacy:imagesmode"
      block-option-label="$i18n{siteSettingsImagesBlocked}"
      block-option-sub-label="$i18n{siteSettingsImagesBlockedSubLabel}"
      block-option-icon="privacy:hide-image">
  </settings-category-default-radio-group>
  <category-setting-exceptions .category="${ContentSettingsTypes.IMAGES}"
      allow-header="$i18n{siteSettingsImagesAllowedExceptions}"
      block-header="$i18n{siteSettingsImagedBlockedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
</settings-subpage>
<!--_html_template_end_-->`;
}
