// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {ChooserType, ContentSettingsTypes} from './constants.js';
import type {SerialPortsPageElement} from './serial_ports_page.js';

export function getHtml(this: SerialPortsPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsSerialPorts}"
    learn-more-url="$i18n{chooserSerialOverviewUrl}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsSerialPortsDescription}
  </div>
  <settings-category-default-radio-group
      .category="${ContentSettingsTypes.SERIAL_PORTS}"
      ask-option-label="$i18n{siteSettingsSerialPortsAsk}"
      ask-option-icon="privacy:developer-board"
      block-option-label="$i18n{siteSettingsSerialPortsBlocked}"
      block-option-icon="privacy:developer-board-off">
  </settings-category-default-radio-group>
  <chooser-exception-list .category="${ContentSettingsTypes.SERIAL_PORTS}"
      .chooserType="${ChooserType.SERIAL_PORTS}">
  </chooser-exception-list>
</settings-subpage>
<!--_html_template_end_-->`;
}
