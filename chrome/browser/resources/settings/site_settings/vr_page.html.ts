// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {ContentSettingsTypes} from './constants.js';
import type {VrPageElement} from './vr_page.js';

export function getHtml(this: VrPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsVr}"
    search-label="$i18n{siteSettingsAllSitesSearch}"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsVrDescription}
  </div>
  <settings-category-default-radio-group .category="${ContentSettingsTypes.VR}"
      ask-option-label="$i18n{siteSettingsVrAsk}"
      ask-option-icon="privacy:cardboard"
      block-option-label="$i18n{siteSettingsVrBlocked}"
      block-option-icon="privacy:cardboard-off">
  </settings-category-default-radio-group>
  <category-setting-exceptions .category="${ContentSettingsTypes.VR}"
      read-only-list allow-header="$i18n{siteSettingsVrAllowedExceptions}"
      block-header="$i18n{siteSettingsVrBlockedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
</settings-subpage>
<!--_html_template_end_-->`;
}
