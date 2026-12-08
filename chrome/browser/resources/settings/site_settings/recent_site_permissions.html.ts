// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {SettingsRecentSitePermissionsElement} from './recent_site_permissions.js';

export function getHtml(this: SettingsRecentSitePermissionsElement) {
  return html`<!--_html_template_start_-->
<div id="noPermissionsText" class="list-frame"
    ?hidden="${!this.noRecentPermissions}">
  <div class="list-item secondary">$i18n{noRecentPermissions}</div>
</div>
${this.recentSitePermissionsList_.map((item, index) => html`
  <div class="cr-row link-button ${this.getClassForIndex_(index)}"
      data-index="${index}" @click="${this.onRecentSitePermissionClick_}"
      actionable ?disabled="${item.incognito}">
    <site-favicon .url="${item.origin}"></site-favicon>
    <div id="displayName_${index}" class="display-name cr-padded-text">
      <div class="site-representation">
        <span class="url-directionality">${this.getDisplayName_(item)}</span>
        <span class="secondary" ?hidden="${!this.getSiteScheme_(item)}">
          &nbsp;$i18n{siteSettingsSiteRepresentationSeparator}&nbsp;
        </span>
        <span class="secondary" ?hidden="${!this.getSiteScheme_(item)}">
          ${this.getSiteScheme_(item)}
        </span>
      </div>
      <div class="second-line secondary">
        ${this.getPermissionsText_(item)}
      </div>
    </div>
    <cr-icon-button id="siteEntryButton_${index}" class="subpage-arrow"
        ?hidden="${item.incognito}" aria-label="${this.getDisplayName_(item)}"
        aria-describedby="displayName_${index}">
    </cr-icon-button>
    <cr-tooltip-icon id="incognitoInfoIcon_${index}" class="incognito-icon"
        ?hidden="${!item.incognito}" ?disabled="${item.incognito}"
        icon-aria-label="$i18n{incognitoSiteExceptionDesc}"
        icon-class="settings20:incognito-circle-filled"
        @click="${this.onIncognitoTooltipClick_}"
        @mouseenter="${this.onIncognitoTooltipMouseenter_}"
        @focus="${this.onIncognitoTooltipFocus_}">
    </cr-tooltip-icon>
  </div>
`)}
<cr-tooltip id="tooltip" fit-to-visible-bounds manual-mode position="top">
  $i18n{incognitoSiteExceptionDesc}
</cr-tooltip>
<!--_html_template_end_-->`;
}
