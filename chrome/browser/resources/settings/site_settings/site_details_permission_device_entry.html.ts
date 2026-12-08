// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {SiteDetailsPermissionDeviceEntryElement} from './site_details_permission_device_entry.js';

export function getHtml(this: SiteDetailsPermissionDeviceEntryElement) {
  return html`<!--_html_template_start_-->
<div class="list-item focus-row-active">
  <div class="settings-row middle no-min-width text-elide">
    <span class="url-directionality">${this.exception.displayName}</span>
  </div>
  ${this.shouldShowPolicyPrefIndicator_() ? html`
    <cr-policy-pref-indicator class="policy-icon"
        .pref="${this.getPolicyPref_()}">
    </cr-policy-pref-indicator>
  ` : ''}
  <cr-icon-button id="resetSite" class="icon-delete-gray"
      ?hidden="${this.shouldShowPolicyPrefIndicator_()}"
      @click="${this.onResetButtonClick_}"
      aria-label="$i18n{siteSettingsActionReset}">
  </cr-icon-button>
</div>
<!--_html_template_end_-->`;
}
