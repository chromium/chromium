// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {ChooserType, ContentSettingsTypes} from './constants.js';
import type {HidDevicesPageElement} from './hid_devices_page.js';

export function getHtml(this: HidDevicesPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsHidDevices}"
    learn-more-url="$i18n{chooserHidOverviewUrl}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsHidDevicesDescription}
  </div>
  <settings-category-default-radio-group
      .category="${ContentSettingsTypes.HID_DEVICES}"
      ask-option-label="$i18n{siteSettingsHidDevicesAsk}"
      ask-option-icon="privacy:videogame-asset"
      block-option-label="$i18n{siteSettingsHidDevicesBlocked}"
      block-option-icon="privacy:videogame-asset-off">
  </settings-category-default-radio-group>
  <chooser-exception-list .category="${ContentSettingsTypes.HID_DEVICES}"
      .chooserType="${ChooserType.HID_DEVICES}">
  </chooser-exception-list>
</settings-subpage>
<!--_html_template_end_-->`;
}
