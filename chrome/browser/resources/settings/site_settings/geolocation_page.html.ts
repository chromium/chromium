// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {ContentSettingsTypes, SettingsState} from './constants.js';
import type {GeolocationPageElement} from './geolocation_page.js';

export function getHtml(this: GeolocationPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsCategoryLocation}"
    search-label="$i18n{siteSettingsAllSitesFilter}"
    search-icon="settings20:filter-list"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsLocationDescription}
  </div>
  <settings-category-default-radio-group id="locationDefaultRadioGroup"
      .category="${ContentSettingsTypes.GEOLOCATION}"
      ask-option-label="$i18n{siteSettingsLocationAsk}"
      ask-option-icon="settings:location-on"
      block-option-label="$i18n{siteSettingsLocationBlocked}"
      block-option-icon="privacy:location-off"
      @selected-value-changed="${this.onSelectedValueChanged_}">
  </settings-category-default-radio-group>
  <div class="radio-group" id="locationCpssRadioGroup"
      ?hidden="${!this.shouldShowCpssRadioGroup_()}">
    <h2 class="cpss-heading">
      $i18n{siteSettingsHowToShowRequests}
    </h2>
    <settings-radio-group pref-key="generated.geolocation"
        selectable-elements="settings-collapse-radio-button">
      <settings-collapse-radio-button name="${SettingsState.QUIET}"
          pref-key="generated.geolocation"
          label="$i18n{siteSettingsLocationAskQuiet}" no-collapse>
      </settings-collapse-radio-button>
      <settings-collapse-radio-button name="${SettingsState.CPSS}"
          pref-key="generated.geolocation"
          label="$i18n{siteSettingsLocationAskCPSS}" no-collapse>
      </settings-collapse-radio-button>
      <settings-collapse-radio-button name="${SettingsState.LOUD}"
          pref-key="generated.geolocation"
          label="$i18n{siteSettingsLocationAskLoud}" no-collapse>
      </settings-collapse-radio-button>
    </settings-radio-group>
  </div>
  <category-setting-exceptions .category="${ContentSettingsTypes.GEOLOCATION}"
      read-only-list allow-header="$i18n{siteSettingsLocationAllowedExceptions}"
      block-header="$i18n{siteSettingsLocationBlockedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
</settings-subpage>
<!--_html_template_end_-->`;
}
