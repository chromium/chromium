// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {ContentSetting, ContentSettingsTypes} from './constants.js';
import type {SettingsSiteDataElement} from './site_data.js';

export function getHtml(this: SettingsSiteDataElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{siteDataPageTitle}"
    search-label="$i18n{siteSettingsAllSitesSearch}"
    @search-term-changed="${this.onSearchTermChanged_}"
    route-path="${this.routePath}">
  <div class="content-settings-header secondary">
    $i18n{siteDataPageDescription}
  </div>
  <div class="radio-group">
    <h2>$i18n{siteDataPageDefaultBehavior}</h2>
    <div class="secondary radio-group-sub-heading">
      $i18n{siteDataPagedefaultBehaviorDescription}
    </div>
    <settings-radio-group id="defaultGroup" no-set-pref
        pref-key="generated.cookie_default_content_setting"
        selectable-elements="cr-radio-button, settings-collapse-radio-button"
        @change="${this.onDefaultRadioChange_}">
      <settings-collapse-radio-button id="defaultAllow" no-collapse
          name="${ContentSetting.ALLOW}"
          pref-key="generated.cookie_default_content_setting"
          label="$i18n{siteDataPageAllowRadioLabel}"
          sub-label="$i18n{siteDataPageAllowRadioSubLabel}"
          icon="privacy:database">
      </settings-collapse-radio-button>
      <settings-collapse-radio-button id="defaultSessionOnly" no-collapse
          class="two-line" name="${ContentSetting.SESSION_ONLY}"
          pref-key="generated.cookie_default_content_setting"
          label="$i18n{siteDataPageClearOnExitRadioLabel}"
          sub-label="$i18n{siteDataPageClearOnExitRadioSubLabel}"
          icon="privacy:database">
      </settings-collapse-radio-button>
      <settings-collapse-radio-button id="defaultBlock" no-collapse
          class="two-line" name="${ContentSetting.BLOCK}"
          pref-key="generated.cookie_default_content_setting"
          label="$i18n{siteDataPageBlockRadioLabel}"
          sub-label="$i18n{siteDataPageBlockRadioSublabel}"
          icon="privacy:database-off">
      </settings-collapse-radio-button>
    </settings-radio-group>
  </div>
  <div id="exceptionHeader">
    <h2>$i18n{siteDataPageCustomizedBehaviorHeading}</h2>
    <div id="exceptionHeaderSubLabel" class="secondary">
      $i18n{siteDataPageCustomizedBehaviorDescription}
    </div>
  </div>
  <site-list id="allowExceptionsList"
      .category="${ContentSettingsTypes.COOKIES}"
      .categorySubtype="${ContentSetting.ALLOW}"
      category-header="$i18n{siteDataPageAllowExceptionsSubHeading}"
      .readOnlyList="${this.exceptionListsReadOnly_}"
      .searchFilter="${this.searchTerm_}" cookies-exception-type="site-data">
  </site-list>
  <site-list id="sessionOnlyExceptionsList"
      .category="${ContentSettingsTypes.COOKIES}"
      .categorySubtype="${ContentSetting.SESSION_ONLY}"
      category-header="$i18n{siteDataPageDeleteOnExitExceptionsSubHeading}"
      .readOnlyList="${this.exceptionListsReadOnly_}"
      .searchFilter="${this.searchTerm_}" cookies-exception-type="site-data">
  </site-list>
  <!-- Shows all block-exceptions (in contrast to allow and session above). -->
  <site-list id="blockExceptionsList"
      .category="${ContentSettingsTypes.COOKIES}"
      .categorySubtype="${ContentSetting.BLOCK}"
      category-header="$i18n{siteDataPageBlockExceptionsSubHeading}"
      .readOnlyList="${this.exceptionListsReadOnly_}"
      .searchFilter="${this.searchTerm_}" cookies-exception-type="combined">
  </site-list>
  ${this.showDefaultBlockDialog_ ? html`
    <cr-dialog id="defaultBlockDialog" show-on-attach
        @cancel="${this.onDefaultBlockDialogCancel_}">
      <div slot="title">$i18n{siteDataPageBlockConfirmDialogTitle}</div>
      <div slot="body">$i18n{siteDataPageBlockConfirmDialogDescription}</div>
      <div slot="button-container">
        <cr-button id="defaultBlockDialogCancel" class="cancel-button"
            @click="${this.onDefaultBlockDialogCancelClick_}">
          $i18n{siteDataPageBlockConfirmDialogCancelButton}
        </cr-button>
        <cr-button id="defaultBlockDialogConfirm" class="action-button"
            @click="${this.onDefaultBlockDialogConfirmClick_}">
          $i18n{siteDataPageBlockConfirmDialogConfirmButton}
        </cr-button>
      </div>
    </cr-dialog>
  ` : ''}
</settings-subpage>
<!--_html_template_end_-->`;
}
