// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {routes} from '../route.js';

import type {SettingsVoiceFeaturesPageElement} from './voice_features_page.js';

export function getHtml(this: SettingsVoiceFeaturesPageElement) {
  return html`<!--_html_template_start_-->
<settings-subpage page-title="$i18n{voiceFeaturesSettingLabel}"
    route-path="${this.routePath}"
    class="${this.settingsRefresh2026Enabled_ ? 'multi-card' : ''}">
  ${this.showTtcControl_ ? html`
    <div id="ttcSection" class="section">
      <h2 class="cr-title-text">$i18n{ttcSectionHeader}</h2>
      <div class="cr-secondary-text section-description">
        $i18n{ttcSectionDescription}
        <!-- TODO(b/588446594): Link to TTC's own help article. -->
        <a id="ttcLearnMoreLabel" href="https://www.google.com"
            aria-description="$i18n{opensInNewTab}" target="_blank">
          $i18n{learnMore}
        </a>
      </div>
    </div>
  ` : ''}
  ${this.showDictationControl_ ? html`
    <div id="dictationSection" class="section">
      <h2 class="cr-title-text">$i18n{dictationSettingLabel}</h2>
      <div class="cr-secondary-text section-description">
        $i18n{dictationSettingSublabel}
        <a id="dictationLearnMoreLabel"
            href="https://support.google.com/chrome?p=voice_typing"
            aria-description="$i18n{opensInNewTab}" target="_blank">
          $i18n{learnMore}
        </a>
      </div>
      <settings-dictation-section .route="${routes.VOICE_FEATURES}">
      </settings-dictation-section>
    </div>
  ` : ''}
</settings-subpage>
<!--_html_template_end_-->`;
}
