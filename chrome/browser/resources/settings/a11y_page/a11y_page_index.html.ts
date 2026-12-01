// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {SettingsA11yPageIndexElement} from './a11y_page_index.js';

export function getHtml(this: SettingsA11yPageIndexElement) {
  return html`<!--_html_template_start_-->
<cr-view-manager id="viewManager" class="cr-centered-card-container"
    ?show-all="${this.shouldShowAll}">
  <settings-a11y-page slot="view" id="parent"
      route-path="${this.routes_.ACCESSIBILITY.path}">
  </settings-a11y-page>

<if expr="is_linux">
  <settings-captions-page slot="view" id="captions" data-parent-view-id="parent"
      route-path="${this.routes_.CAPTIONS.path}">
  </settings-captions-page>
</if>

  ${this.settingsRefresh2026Enabled_ ? html`
    <!-- TODO(b/549886348): Remove no-search once the fonts trigger is added to
         a11y_page. -->
    <settings-appearance-fonts-page slot="view" id="fonts" no-search
        data-parent-view-id="parent" route-path="${this.routes_.FONTS.path}">
    </settings-appearance-fonts-page>
  ` : ''}
</cr-view-manager>
<!--_html_template_end_-->`;
}
