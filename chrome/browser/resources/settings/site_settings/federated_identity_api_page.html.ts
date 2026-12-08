// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {ContentSettingsTypes} from './constants.js';
import type {FederatedIdentityApiPageElement} from './federated_identity_api_page.js';

export function getHtml(this: FederatedIdentityApiPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsCategoryFederatedIdentityApi}"
    search-label="$i18n{siteSettingsAllSitesFilter}"
    search-icon="settings20:filter-list"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsFederatedIdentityApiDescription}
  </div>
  <settings-category-default-radio-group
      .category="${ContentSettingsTypes.FEDERATED_IDENTITY_API}"
      allow-option-label="$i18n{siteSettingsFederatedIdentityApiAllowed}"
      allow-option-icon="privacy:account-circle"
      block-option-label="$i18n{siteSettingsFederatedIdentityApiBlocked}"
      block-option-icon="privacy:account-circle-off">
  </settings-category-default-radio-group>
  <category-setting-exceptions
      .category="${ContentSettingsTypes.FEDERATED_IDENTITY_API}"
      allow-header="$i18n{siteSettingsFederatedIdentityApiAllowedExceptions}"
      block-header="$i18n{siteSettingsFederatedIdentityApiBlockedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
</settings-subpage>
<!--_html_template_end_-->`;
}
