// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {ClipboardPageElement} from './clipboard_page.js';
import {ContentSettingsTypes} from './constants.js';

export function getHtml(this: ClipboardPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsClipboard}"
    search-label="$i18n{siteSettingsAllSitesFilter}"
    search-icon="settings20:filter-list"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsClipboardDescription}
  </div>
  <settings-category-default-radio-group
      .category="${ContentSettingsTypes.CLIPBOARD}"
      ask-option-label="$i18n{siteSettingsClipboardAsk}"
      ask-option-icon="privacy:content-paste"
      block-option-label="$i18n{siteSettingsClipboardBlocked}"
      block-option-icon="privacy:content-paste-off">
  </settings-category-default-radio-group>
  <category-setting-exceptions .category="${ContentSettingsTypes.CLIPBOARD}"
      allow-header="$i18n{siteSettingsClipboardAllowedExceptions}"
      block-header="$i18n{siteSettingsClipboardBlockedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
</settings-subpage>
<!--_html_template_end_-->`;
}
