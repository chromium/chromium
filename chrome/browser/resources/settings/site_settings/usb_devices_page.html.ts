// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {ChooserType, ContentSettingsTypes} from './constants.js';
import type {UsbDevicesPageElement} from './usb_devices_page.js';

export function getHtml(this: UsbDevicesPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsUsbDevices}"
    learn-more-url="$i18n{chooserUsbOverviewURL}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsUsbDescription}
  </div>
  <settings-category-default-radio-group
      .category="${ContentSettingsTypes.USB_DEVICES}"
      ask-option-label="$i18n{siteSettingsUsbAsk}" ask-option-icon="privacy:usb"
      block-option-label="$i18n{siteSettingsUsbBlocked}"
      block-option-icon="privacy:usb-off">
  </settings-category-default-radio-group>
  <chooser-exception-list .category="${ContentSettingsTypes.USB_DEVICES}"
      .chooserType="${ChooserType.USB_DEVICES}">
  </chooser-exception-list>
</settings-subpage>
<!--_html_template_end_-->`;
}
