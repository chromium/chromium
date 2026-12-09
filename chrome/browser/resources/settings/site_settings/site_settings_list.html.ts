// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import type {SettingsSiteSettingsListElement} from './site_settings_list.js';

export function getHtml(this: SettingsSiteSettingsListElement) {
  return html`<!--_html_template_start_-->
${this.categoryList.map((item, index) => html`
  <cr-link-row class="hr two-line" id="${item.id}"
      .label="${this.i18n(item.label)}" data-index="${index}"
      @click="${this.onLinkRowClick_}" .startIcon="${this.getIcon_(item)}"
      .subLabel="${item.subLabel || ''}"
      role-description="$i18n{subpageArrowRoleDescription}">
  </cr-link-row>
`)}
<!--_html_template_end_-->`;
}
