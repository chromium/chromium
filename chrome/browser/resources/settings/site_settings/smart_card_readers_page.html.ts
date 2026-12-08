// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {ChooserType, ContentSettingsTypes} from './constants.js';
import type {SmartCardReadersPageElement} from './smart_card_readers_page.js';

export function getHtml(this: SmartCardReadersPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsSmartCardReaders}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsSmartCardReadersDescription}
  </div>
  <settings-category-default-radio-group
      .category="${ContentSettingsTypes.SMART_CARD_READERS}"
      description="$i18n{siteSettingsSmartCardReadersDefaultDescription}"
      ask-option-label="$i18n{siteSettingsSmartCardReadersAsk}"
      ask-option-icon="privacy:smart-card-reader"
      block-option-label="$i18n{siteSettingsSmartCardReadersBlocked}"
      block-option-icon="privacy:smart-card-reader-off">
  </settings-category-default-radio-group>
  <chooser-exception-list .category="${ContentSettingsTypes.SMART_CARD_READERS}"
      .chooserType="${ChooserType.SMART_CARD_READERS_DEVICES}">
  </chooser-exception-list>
</settings-subpage>
<!--_html_template_end_-->`;
}
