// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {ContentSettingsTypes} from './constants.js';
import type {PaymentHandlerPageElement} from './payment_handler_page.js';

export function getHtml(this: PaymentHandlerPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsPaymentHandler}"
    search-label="$i18n{siteSettingsAllSitesFilter}"
    search-icon="settings20:filter-list"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsPaymentHandlersDescription}
  </div>
  <settings-category-default-radio-group
      .category="${ContentSettingsTypes.PAYMENT_HANDLER}"
      allow-option-label="$i18n{siteSettingsPaymentHandlersAllowed}"
      allow-option-icon="privacy:credit-card"
      block-option-label="$i18n{siteSettingsPaymentHandlersBlocked}"
      block-option-icon="privacy:credit-card-off">
  </settings-category-default-radio-group>
  <category-setting-exceptions
      .category="${ContentSettingsTypes.PAYMENT_HANDLER}"
      allow-header="$i18n{siteSettingsPaymentHandlersAllowedExceptions}"
      block-header="$i18n{siteSettingsPaymentHandlersBlockedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
</settings-subpage>
<!--_html_template_end_-->`;
}
