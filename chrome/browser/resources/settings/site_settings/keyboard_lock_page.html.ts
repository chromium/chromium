// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {ContentSettingsTypes} from './constants.js';
import type {KeyboardLockPageElement} from './keyboard_lock_page.js';

export function getHtml(this: KeyboardLockPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsKeyboardLock}"
    search-label="$i18n{siteSettingsAllSitesFilter}"
    search-icon="settings20:filter-list"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsKeyboardLockDescription}
  </div>
  <settings-category-default-radio-group
      .category="${ContentSettingsTypes.KEYBOARD_LOCK}"
      ask-option-label="$i18n{siteSettingsKeyboardLockAsk}"
      ask-option-icon="settings20:keyboard-lock"
      block-option-label="$i18n{siteSettingsKeyboardLockBlocked}"
      block-option-icon="settings20:keyboard-lock-off">
  </settings-category-default-radio-group>
  <category-setting-exceptions .category="${ContentSettingsTypes.KEYBOARD_LOCK}"
      allow-header="$i18n{siteSettingsKeyboardLockAllowedExceptions}"
      block-header="$i18n{siteSettingsKeyboardLockBlockedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
</settings-subpage>
<!--_html_template_end_-->`;
}
