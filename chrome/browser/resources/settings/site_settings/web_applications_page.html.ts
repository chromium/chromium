// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {ContentSettingsTypes} from './constants.js';
import type {WebApplicationsPageElement} from './web_applications_page.js';

export function getHtml(this: WebApplicationsPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsWebAppInstallation}"
    search-label="$i18n{siteSettingsAllSitesSearch}"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsWebAppInstallationDescription}
  </div>
  <settings-category-default-radio-group
      .category="${ContentSettingsTypes.WEB_APP_INSTALLATION}"
      ask-option-label="$i18n{siteSettingsWebAppInstallationAsk}"
      ask-option-icon="settings:install-desktop"
      block-option-label="$i18n{siteSettingsWebAppInstallationBlock}"
      block-option-icon="settings:install-desktop-off-custom">
  </settings-category-default-radio-group>
  <category-setting-exceptions
      .category="${ContentSettingsTypes.WEB_APP_INSTALLATION}"
      block-header="$i18n{siteSettingsWebAppInstallationBlockedExceptions}"
      allow-header="$i18n{siteSettingsWebAppInstallationAllowedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
</settings-subpage>
<!--_html_template_end_-->`;
}
