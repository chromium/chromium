// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {SettingsAgentsPageElement} from './agents_page.js';

export function getHtml(this: SettingsAgentsPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{agentsSettingLabel}"
    route-path="${this.routePath}">
  <settings-toggle-button id="autoApprovePermissionsToggle"
      .checked="${this.autoApprovePermissions_}"
      label="$i18n{agentsAutoApprovePermissionsLabel}"
      sub-label="$i18n{agentsAutoApprovePermissionsSublabel}"
      @change="${this.onAutoApprovePermissionsChange_}">
  </settings-toggle-button>
</settings-subpage>
<!--_html_template_end_-->`;
}
