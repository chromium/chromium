// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {routes} from '../route.js';

import type {SettingsDictationPageElement} from './dictation_page.js';

export function getHtml(this: SettingsDictationPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{dictationSettingLabel}"
    route-path="${this.routePath}"
    class="${this.settingsRefresh2026Enabled_ ? 'multi-card' : ''}">
  <div class="section">
    <h2 class="cr-title-text">$i18n{dictationPreferencesHeader}</h2>
    <settings-dictation-section class="hr" .route="${routes.DICTATION}">
      <a slot="shortcut-sublabel" id="dictationLearnMoreLabel"
          class="learn-more-label"
          href="https://support.google.com/chrome?p=voice_typing"
          aria-description="$i18n{opensInNewTab}" target="_blank">
        $i18n{learnMore}
      </a>
    </settings-dictation-section>
  </div>
</settings-subpage>
<!--_html_template_end_-->`;
}
