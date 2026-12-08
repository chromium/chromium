// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {StorageAccessStaticSiteListEntryElement} from './storage_access_static_site_list_entry.js';

export function getHtml(this: StorageAccessStaticSiteListEntryElement) {
  return html`<!--_html_template_start_-->
<div class="list-item">
  <div class="settings-row">
    <site-favicon .url="${this.model.faviconOrigin}"></site-favicon>
    <div class="middle" id="displayName">
      <div class="site-representation url-directionality text-elide">
        ${this.model.displayName}
      </div>
      <div class="second-line cr-secondary-text">
        ${this.model.description || ''}
      </div>
    </div>
  </div>
  <!-- Incognito icon. -->
  ${this.model.incognito ? html`
    <cr-tooltip-icon id="incognitoTooltip"
        icon-aria-label="$i18n{incognitoSiteExceptionDesc}"
        icon-class="settings20:incognito-circle-filled"
        tooltip-text="$i18n{incognitoSiteExceptionDesc}">
    </cr-tooltip-icon>
  ` : ''}
  <!-- Trash can icon. -->
  <div class="row-aligned">
    <div class="separator"></div>
    <cr-icon-button id="resetButton" aria-label="${this.model.resetAriaLabel}"
        class="icon-delete-gray" @click="${this.onResetButtonClick_}">
    </cr-icon-button>
  </div>
</div>
<!--_html_template_end_-->`;
}
