// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {SettingsAccountPageElement} from './account_page.js';

export function getHtml(this: SettingsAccountPageElement) {
  return html`<!--_html_template_start_-->
${this.enableDeviceTabVisibilitySettings_ ? html`
  <cr-link-row id="deviceTabVisibilityLinkRow" class="hr"
      label="$i18n{deviceTabVisibilityTitle}"
      sub-label="${this.settingsRefresh2026Enabled_ ?
          '' :
          this.i18n('deviceTabVisibilitySublabel')}"
      @click="${this.onDeviceTabVisibilityClick_}"
      role-description="$i18n{subpageArrowRoleDescription}">
    ${this.settingsRefresh2026Enabled_ ? html`
      <div class="settings-supporting-text" slot="sub-label">
        $i18n{deviceTabVisibilitySublabel}
      </div>
    ` : ''}
  </cr-link-row>
` : ''}
<!--_html_template_end_-->`;
}
