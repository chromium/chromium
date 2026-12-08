// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {ContentSettingsTypes} from './constants.js';
import type {HandTrackingPageElement} from './hand_tracking_page.js';

export function getHtml(this: HandTrackingPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsHandTracking}"
    search-label="$i18n{siteSettingsAllSitesFilter}"
    search-icon="settings20:filter-list"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsHandTrackingDescription}
  </div>
  <settings-category-default-radio-group
      .category="${ContentSettingsTypes.HAND_TRACKING}"
      ask-option-label="$i18n{siteSettingsHandTrackingAsk}"
      ask-option-icon="privacy:hand-gesture"
      block-option-label="$i18n{siteSettingsHandTrackingBlock}"
      block-option-icon="privacy:hand-gesture-off">
  </settings-category-default-radio-group>
  <category-setting-exceptions .category="${ContentSettingsTypes.HAND_TRACKING}"
      read-only-list
      allow-header="$i18n{siteSettingsHandTrackingAllowedExceptions}"
      block-header="$i18n{siteSettingsHandTrackingBlockedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
</settings-subpage>
<!--_html_template_end_-->`;
}
