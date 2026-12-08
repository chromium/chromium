// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {AutoPictureInPicturePageElement} from './auto_picture_in_picture_page.js';
import {ContentSettingsTypes} from './constants.js';

export function getHtml(this: AutoPictureInPicturePageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsAutoPictureInPicture}"
    search-label="$i18n{siteSettingsAllSitesFilter}"
    search-icon="settings20:filter-list"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsAutoPictureInPictureDescription}
  </div>
  <!-- This options uses "allowed" language but is implemented as "ask". -->
  <settings-category-default-radio-group
      .category="${ContentSettingsTypes.AUTO_PICTURE_IN_PICTURE}"
      ask-option-label="$i18n{siteSettingsAutoPictureInPictureAllowed}"
      ask-option-icon="settings:picture-in-picture"
      block-option-label="$i18n{siteSettingsAutoPictureInPictureBlocked}"
      block-option-icon="settings:picture-in-picture-off">
  </settings-category-default-radio-group>
  <category-setting-exceptions
      .category="${ContentSettingsTypes.AUTO_PICTURE_IN_PICTURE}"
      allow-header="$i18n{siteSettingsAutoPictureInPictureAllowedExceptions}"
      block-header="$i18n{siteSettingsAutoPictureInPictureBlockedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
</settings-subpage>
<!--_html_template_end_-->`;
}
