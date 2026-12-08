// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {BluetoothDevicesPageElement} from './bluetooth_devices_page.js';
import {ChooserType, ContentSettingsTypes} from './constants.js';

export function getHtml(this: BluetoothDevicesPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsBluetoothDevices}"
    learn-more-url="$i18n{bluetoothAdapterOffHelpURL}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsBluetoothDevicesDescription}
  </div>
  <settings-category-default-radio-group
      .category="${ContentSettingsTypes.BLUETOOTH_DEVICES}"
      ask-option-label="$i18n{siteSettingsBluetoothDevicesAsk}"
      ask-option-icon="settings:bluetooth"
      block-option-label="$i18n{siteSettingsBluetoothDevicesBlocked}"
      block-option-icon="settings:bluetooth-disabled">
  </settings-category-default-radio-group>
  <chooser-exception-list .category="${ContentSettingsTypes.BLUETOOTH_DEVICES}"
      .chooserType="${ChooserType.BLUETOOTH_DEVICES}">
  </chooser-exception-list>
</settings-subpage>
<!--_html_template_end_-->`;
}
