// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {ContentSettingsTypes} from './constants.js';
import type {MicrophonePageElement} from './microphone_page.js';

export function getHtml(this: MicrophonePageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsCategoryMicrophone}"
    search-label="$i18n{siteSettingsAllSitesFilter}"
    search-icon="settings20:filter-list"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <media-picker label="$i18n{siteSettingsMicrophoneLabel}" type="mic">
  </media-picker>
  <div class="content-settings-header secondary">
    $i18n{siteSettingsMicDescription}
  </div>
  <settings-category-default-radio-group .category="${ContentSettingsTypes.MIC}"
      ask-option-label="$i18n{siteSettingsMicAsk}" ask-option-icon="privacy:mic"
      block-option-label="$i18n{siteSettingsMicBlocked}"
      block-option-sub-label="$i18n{siteSettingsMicBlockedSubLabel}"
      block-option-icon="privacy:mic-off">
  </settings-category-default-radio-group>
  <category-setting-exceptions .category="${ContentSettingsTypes.MIC}"
      read-only-list allow-header="$i18n{siteSettingsMicAllowedExceptions}"
      block-header="$i18n{siteSettingsMicBlockedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
</settings-subpage>
<!--_html_template_end_-->`;
}
