// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {ContentSettingsTypes} from './constants.js';
import type {FilesystemPageElement} from './filesystem_page.js';

export function getHtml(this: FilesystemPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsFileSystemWrite}"
    search-label="$i18n{siteSettingsAllSitesFilter}"
    search-icon="settings20:filter-list"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsFileSystemWriteDescription}
  </div>
  <settings-category-default-radio-group
      .category="${ContentSettingsTypes.FILE_SYSTEM_WRITE}"
      ask-option-label="$i18n{siteSettingsFileSystemWriteAsk}"
      ask-option-icon="privacy:file-save"
      block-option-label="$i18n{siteSettingsFileSystemWriteBlocked}"
      block-option-icon="privacy:file-save-off">
  </settings-category-default-radio-group>
  <category-setting-exceptions
      .category="${ContentSettingsTypes.FILE_SYSTEM_WRITE}" read-only-list
      block-header="$i18n{siteSettingsFileSystemWriteBlockedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
  ${this.enablePersistentPermissions_ ? html`
    <file-system-site-list></file-system-site-list>
  ` : ''}
</settings-subpage>
<!--_html_template_end_-->`;
}
