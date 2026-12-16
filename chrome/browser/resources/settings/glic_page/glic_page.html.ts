// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import {routes} from '../route.js';

import type {SettingsGlicPageElement} from './glic_page.js';

export function getHtml(this: SettingsGlicPageElement) {
  return html`<!--_html_template_start_-->
<settings-section page-title="$i18n{glicSectionTitle}">
  <cr-link-row id="glicLinkRow" start-icon="${routes.GEMINI.getIcon()}"
      label="$i18n{glicRowLabel}" @click="${this.onGlicPageClick_}">

    <div slot="sub-label">
      $i18n{glicRowSublabel}
      <a id="learnMoreLabel" class="learn-more-label"
          href="$i18n{glicSettingsPageLearnMoreUrl}"
          aria-description="$i18n{opensInNewTab}"
          @click="${this.onSettingsPageLearnMoreClick_}" target="_blank">
        $i18n{learnMore}
      </a>
    </div>
  </cr-link-row>
  ${this.settingsRefresh2026Enabled_ && this.showInlineCueMenuControl_ ?
      html`
    <cr-link-row id="inlineCueMenuRow"
        start-icon="${routes.INLINE_CUE_MENU.getIcon()}"
        label="$i18n{siteSettingsInlineCueMenu}"
        sub-label="$i18n{siteSettingsInlineCueMenuDescription}"
        role-description="$i18n{subpageArrowRoleDescription}"
        @click="${this.onInlineCueMenuRowClick_}">
    </cr-link-row>
  ` : ''}
</settings-section>
<!--_html_template_end_-->`;
}
