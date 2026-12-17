// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {ContentSetting} from './constants.js';
import type {SiteDetailsPermissionElement} from './site_details_permission.js';

export function getHtml(this: SiteDetailsPermissionElement) {
  return html`<!--_html_template_start_-->
<div id="details" ?hidden="${this.shouldHideCategory_()}">
  <div id="permissionItem"
      class="list-item ${this.getPermissionInfoStringClass_()}">
    <div>
      <cr-icon .icon="${this.icon}" aria-hidden="true" role="presentation">
      </cr-icon>
    </div>
    <div class="middle" id="permissionHeader">
      ${this.label}
      <div class="secondary" id="permissionSecondary"
          ?hidden="${!this.shouldShowSystemPermissionWarning_()}"
          .innerHTML="${this.getSystemPermissionWarning_()}"
          @click="${this.onSystemPermissionWarningClick_}">
      </div>
      <div class="secondary" id="permissionInfo"
          ?hidden="${!this.hasPermissionInfoString_()}"
          .innerHTML="${this.getPermissionInfoString_()}">
      </div>
    </div>
    <select id="permission" class="md-select" aria-label="${this.label}"
        aria-describedby="${this.getPermissionAriaDescribedBy_()}"
        @change="${this.onPermissionSelectionChange_}"
        ?disabled="${!this.isPermissionUserControlled_()}">
      <option id="default" value="${ContentSetting.DEFAULT}">
        ${this.getDefaultSettingString_()}
      </option>
      <option id="allow" value="${ContentSetting.ALLOW}"
          ?hidden="${!this.shouldShowAllowedSetting_()}">
        $i18n{siteSettingsActionAllow}
      </option>
      <option id="block" value="${ContentSetting.BLOCK}">
        ${this.getBlockSettingString_()}
      </option>
      <option id="ask" value="${ContentSetting.ASK}"
          ?hidden="${!this.shouldShowAskSetting_()}">
        $i18n{siteSettingsActionAsk}
      </option>
    </select>
  </div>
  <div class="list-frame" role="table">
    ${this.chooserExceptions_.map(item => html`
      <site-details-permission-device-entry .exception="${item}">
      </site-details-permission-device-entry>
    `)}
  </div>
</div>
<!--_html_template_end_-->`;
}
