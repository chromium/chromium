// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {CameraPageElement} from './camera_page.js';
import {ContentSettingsTypes} from './constants.js';

export function getHtml(this: CameraPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsCategoryCamera}"
    search-label="$i18n{siteSettingsAllSitesFilter}"
    search-icon="settings20:filter-list"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <media-picker label="$i18n{siteSettingsCameraLabel}" type="camera">
  </media-picker>
  <div class="content-settings-header secondary">
    $i18n{siteSettingsCameraDescription}
  </div>
  <settings-category-default-radio-group
      .category="${ContentSettingsTypes.CAMERA}"
      ask-option-label="$i18n{siteSettingsCameraAsk}"
      ask-option-icon="cr:videocam"
      block-option-label="$i18n{siteSettingsCameraBlocked}"
      block-option-sub-label="$i18n{siteSettingsCameraBlockedSubLabel}"
      block-option-icon="privacy:videocam-off">
  </settings-category-default-radio-group>
  <category-setting-exceptions .category="${ContentSettingsTypes.CAMERA}"
      read-only-list allow-header="$i18n{siteSettingsCameraAllowedExceptions}"
      block-header="$i18n{siteSettingsCameraBlockedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
</settings-subpage>
<!--_html_template_end_-->`;
}
