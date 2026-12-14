// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';
import {ChromeSigninAccessPoint} from '/shared/settings/people_page/sync_browser_proxy.js';

import type {SettingsAccountPageElement} from './account_page.js';
import {getHtml as getDeviceTabVisibilityHtml} from './account_page_device_tab_visibility.html.js';
import {getHtml as getEncryptionHtml} from './account_page_encryption.html.js';
import {getHtml as getOtherItemsHtml} from './account_page_other_items.html.js';

export function getHtml(this: SettingsAccountPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{accountPageTitle}"
    class="${this.settingsRefresh2026Enabled_ ? 'multi-card' : ''}"
    route-path="${this.routePath}">

  ${this.shouldShowPageContents_() ? html`
    ${!this.settingsRefresh2026Enabled_ ? html`
      <!-- Account card -->
      <settings-sync-account-control embedded-in-subpage
          .syncStatus="${this.syncStatus_!}" hide-banner
          .accessPoint="${ChromeSigninAccessPoint.SETTINGS}">
      </settings-sync-account-control>
    ` : ''}

    <!-- In your Google Account -->
    <settings-sync-controls .syncStatus="${this.syncStatus_}">
    </settings-sync-controls>

    ${this.settingsRefresh2026Enabled_ ? html`
      <div id="other-sync-items" class="card">
        ${getOtherItemsHtml.bind(this)()}
        ${getDeviceTabVisibilityHtml.bind(this)()}
      </div>

      <!-- Advanced -->
      <div id="sync-section" ?hidden="${!!this.syncPrefs?.passphraseRequired}">
        <h2 class="section-header">$i18n{advancedPageTitle}</h2>
        <div id="encryption-card" class="card">
          ${getEncryptionHtml.bind(this)()}
        </div>
      </div>

<if expr="not is_chromeos">
      <div id="signout-button-container"
          ?hidden="${this.shouldHideSignoutButton_()}">
        <cr-button id="signout-button" @click="${this.onSignoutClick_}">
          <cr-icon icon="settings20:logout" slot="prefix-icon"></cr-icon>
          $i18n{signOutOfChrome}
        </cr-button>
      </div>
</if>
    ` : html`
      <!-- Advanced -->
      <div id="sync-section">
        <div class="cr-row first">
          <h2 class="cr-title-text">$i18n{advancedPageTitle}</h2>
        </div>

        <div id="other-sync-items" class="list-frame">
          ${getOtherItemsHtml.bind(this)()}
          ${getEncryptionHtml.bind(this)()}
          ${getDeviceTabVisibilityHtml.bind(this)()}
        </div>
      </div>
    `}
  ` : ''}

</settings-subpage>
<!--_html_template_end_-->`;
}
