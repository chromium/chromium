// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {SettingsGlicSubpageElement} from './glic_subpage.js';

export function getHtml(this: SettingsGlicSubpageElement) {
  return html`<!--_html_template_start_-->
<cr-link-row id="activityButton" class="hr" @click="${this.onActivityRowClick_}"
    label="$i18n{glicActivityButton}"
    sub-label="$i18n{glicActivityButtonSublabel}" external>
</cr-link-row>
<cr-link-row id="extensionsButton" class="hr"
    ?hidden="${!this.glicExtensionsFeatureEnabled_}"
    @click="${this.onExtensionsRowClick_}" label="$i18n{glicExtensionsButton}"
    sub-label="$i18n{glicExtensionsButtonSublabel}" external>
</cr-link-row>
<cr-link-row id="geminiPersonalContextLink" class="hr"
    ?hidden="${!this.showGlicPersonalContextLink_}"
    @click="${this.onGeminiPersonalContextClick_}"
    label="$i18n{glicPersonalContextSettingButton}"
    sub-label="$i18n{glicPersonalContextSettingSublabel}" external>
</cr-link-row>
<cr-link-row id="InstructionLink" class="hr"
    ?hidden="${!this.showGlicInstructionLink_}"
    @click="${this.onGeminiPersonalContextClick_}"
    label="$i18n{glicInstructionsSettingButton}"
    sub-label="$i18n{glicInstructionsSettingSublabel}" external>
</cr-link-row>
<!--_html_template_end_-->`;
}
