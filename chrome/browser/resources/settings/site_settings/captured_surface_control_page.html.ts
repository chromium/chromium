// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {CapturedSurfaceControlPageElement} from './captured_surface_control_page.js';
import {ContentSettingsTypes} from './constants.js';

export function getHtml(this: CapturedSurfaceControlPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsCapturedSurfaceControl}"
    search-label="$i18n{siteSettingsAllSitesFilter}"
    search-icon="settings20:filter-list"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsCapturedSurfaceControlDescription}
  </div>
  <settings-category-default-radio-group
      .category="${ContentSettingsTypes.CAPTURED_SURFACE_CONTROL}"
      ask-option-label="$i18n{siteSettingsCapturedSurfaceControlAsk}"
      ask-option-icon="settings:touchpad-mouse"
      block-option-label="$i18n{siteSettingsCapturedSurfaceControlBlocked}"
      block-option-icon="settings:touchpad-mouse-off">
  </settings-category-default-radio-group>
  <category-setting-exceptions
      .category="${ContentSettingsTypes.CAPTURED_SURFACE_CONTROL}"
      allow-header="$i18n{siteSettingsCapturedSurfaceControlAllowedExceptions}"
      block-header="$i18n{siteSettingsCapturedSurfaceControlBlockedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
</settings-subpage>
<!--_html_template_end_-->`;
}
