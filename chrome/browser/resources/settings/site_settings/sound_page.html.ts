// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {ContentSettingsTypes} from './constants.js';
import type {SoundPageElement} from './sound_page.js';

export function getHtml(this: SoundPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsSound}"
    search-label="$i18n{siteSettingsAllSitesSearch}"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsSoundDescription}
  </div>
  <settings-category-default-radio-group
      .category="${ContentSettingsTypes.SOUND}"
      allow-option-label="$i18n{siteSettingsSoundAllowed}"
      allow-option-icon="privacy:volume-up"
      block-option-label="$i18n{siteSettingsSoundBlocked}"
      block-option-sub-label="$i18n{siteSettingsSoundBlockedSubLabel}"
      block-option-icon="privacy:volume-off">
  </settings-category-default-radio-group>
  <settings-toggle-button id="blockAutoplaySetting" class="hr"
      label="$i18n{siteSettingsBlockAutoplaySetting}"
      pref-key="synthetic.settings.site_settings.block_autoplay"
      ?disabled="${!this.blockAutoplayEnabled_}"
      ?hidden="${!this.enableBlockAutoplayContentSetting_}"
      @settings-boolean-control-change="${
          this.onSettingsBooleanControlChange_}"
      no-set-pref>
  </settings-toggle-button>
  <category-setting-exceptions .category="${ContentSettingsTypes.SOUND}"
      allow-header="$i18n{siteSettingsSoundAllowedExceptions}"
      block-header="$i18n{siteSettingsSoundBlockedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
</settings-subpage>
<!--_html_template_end_-->`;
}
