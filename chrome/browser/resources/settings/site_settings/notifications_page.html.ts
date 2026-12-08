// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {ContentSettingsTypes, SettingsState} from './constants.js';
import type {NotificationsPageElement} from './notifications_page.js';

export function getHtml(this: NotificationsPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteSettingsCategoryNotifications}"
    search-label="$i18n{siteSettingsAllSitesFilter}"
    search-icon="settings20:filter-list"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteSettingsNotificationsDescription}
  </div>
  <settings-category-default-radio-group id="notificationDefaultRadioGroup"
      .category="${ContentSettingsTypes.NOTIFICATIONS}"
      ask-option-label="$i18n{siteSettingsNotificationsAskState}"
      ask-option-icon="privacy:notifications"
      block-option-label="$i18n{siteSettingsNotificationsBlocked}"
      block-option-icon="privacy:notifications-off"
      @selected-value-changed="${this.onSelectedValueChanged_}">
  </settings-category-default-radio-group>
  <div class="radio-group" ?hidden="${!this.shouldShowCpssRadioGroup_()}">
    <h2 class="cpss-heading">$i18n{siteSettingsHowToShowRequests}</h2>
    <settings-radio-group id="notificationCpssRadioGroup"
        pref-key="generated.notification"
        selectable-elements="settings-collapse-radio-button">
      <settings-collapse-radio-button id="notificationAskQuiet"
          name="${SettingsState.QUIET}" pref-key="generated.notification"
          label="$i18n{siteSettingsNotificationsAskQuiet}" no-collapse>
      </settings-collapse-radio-button>
      <settings-collapse-radio-button id="notificationAskCpss"
          name="${SettingsState.CPSS}" pref-key="generated.notification"
          label="$i18n{siteSettingsNotificationsAskCPSS}" no-collapse>
      </settings-collapse-radio-button>
      <settings-collapse-radio-button id="notificationAskLoud"
          name="${SettingsState.LOUD}" pref-key="generated.notification"
          label="$i18n{siteSettingsNotificationsAskLoud}" no-collapse>
      </settings-collapse-radio-button>
    </settings-radio-group>
  </div>
  <category-setting-exceptions .category="${ContentSettingsTypes.NOTIFICATIONS}"
      allow-header="$i18n{siteSettingsNotificationsAllowedExceptions}"
      block-header="$i18n{siteSettingsNotificationsBlockedExceptions}"
      .searchFilter="${this.searchTerm_}">
  </category-setting-exceptions>
</settings-subpage>
<!--_html_template_end_-->`;
}
