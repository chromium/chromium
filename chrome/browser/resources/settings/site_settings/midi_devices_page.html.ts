// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {ContentSettingsTypes} from './constants.js';
import type {MidiDevicesPageElement} from './midi_devices_page.js';

export function getHtml(this: MidiDevicesPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsMidiDevices}"
    search-label="$i18n{siteSettingsAllSitesFilter}"
    search-icon="settings20:filter-list"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsMidiDescription}
  </div>
  <settings-category-default-radio-group
      .category="${ContentSettingsTypes.MIDI_DEVICES}"
      ask-option-label="$i18n{siteSettingsMidiAsk}"
      ask-option-icon="privacy:piano"
      block-option-label="$i18n{siteSettingsMidiBlocked}"
      block-option-icon="privacy:piano-off">
  </settings-category-default-radio-group>
  <category-setting-exceptions .category="${ContentSettingsTypes.MIDI_DEVICES}"
      read-only-list allow-header="$i18n{siteSettingsMidiAllowedExceptions}"
      block-header="$i18n{siteSettingsMidiBlockedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
</settings-subpage>
<!--_html_template_end_-->`;
}
