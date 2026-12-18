// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {routes} from '../route.js';

import type {SettingsAiPageElement} from './ai_page.js';

export function getHtml(this: SettingsAiPageElement) {
  return html`<!--_html_template_start_-->
<!-- TODO(crbug.com/362225975): Remove V2 suffixes. -->
<settings-section page-title="${this.getFeaturesSectionTitle_()}"
    ?hidden="${!this.shouldShowFeaturesSection_()}">
  <cr-link-row id="passwordChangeRowV2" class="hr"
      ?hidden="${!this.showPasswordChangeControl_}"
      start-icon="cr20:password-manager"
      label="$i18n{passwordChangeSettingLabel}"
      sub-label="$i18n{passwordChangeSettingSubLabel}"
      @click="${this.onPasswordChangeRowClick_}" external>
  </cr-link-row>
  ${this.showComposeControl_ ? html`
    <cr-link-row id="composeRowV2" class="hr"
        start-icon="${routes.OFFER_WRITING_HELP.getIcon()}"
        label="$i18n{aiComposeLabel}" sub-label="$i18n{aiComposeSublabelV2}"
        role-description="$i18n{subpageArrowRoleDescription}"
        @click="${this.onComposeRowClick_}">
    </cr-link-row>
  ` : ''}
  ${this.settingsRefresh2026Enabled_ && this.showSkillsSettingPage_ ? html`
    <cr-link-row id="skillsRow" start-icon="${routes.SKILLS.getIcon()}"
        label="$i18n{skillsSettingLabel}"
        sub-label="$i18n{skillsSettingSublabel}"
        role-description="$i18n{subpageArrowRoleDescription}"
        @click="${this.onSkillsRowClick_}">
    </cr-link-row>
  ` : ''}
  ${this.showAiSuggestionsControl_ ? html`
    <cr-link-row id="aiSuggestionsRow" class="hr"
        start-icon="${routes.AI_SUGGESTIONS.getIcon()}"
        label="$i18n{aiSuggestionsLabel}"
        sub-label="$i18n{aiSuggestionsSublabel}"
        role-description="$i18n{subpageArrowRoleDescription}"
        @click="${this.onAiSuggestionsRowClick_}">
    </cr-link-row>
  ` : ''}
  ${this.showInlineCueMenuControl_ && this.shouldShowInlineCueMenuInAiPage_() ?
      html`
    <cr-link-row id="inlineCueMenuRow" class="hr"
        start-icon="${routes.INLINE_CUE_MENU.getIcon()}"
        label="$i18n{siteSettingsInlineCueMenu}"
        sub-label="$i18n{siteSettingsInlineCueMenuDescription}"
        role-description="$i18n{subpageArrowRoleDescription}"
        @click="${this.onInlineCueMenuRowClick_}">
    </cr-link-row>
  ` : ''}
  ${!this.settingsRefresh2026Enabled_ && this.showSkillsSettingPage_ ? html`
    <cr-link-row id="skillsRow" class="hr"
        start-icon="${routes.SKILLS.getIcon()}"
        label="$i18n{skillsSettingLabel}"
        sub-label="$i18n{skillsSettingSublabel}"
        role-description="$i18n{subpageArrowRoleDescription}"
        @click="${this.onSkillsRowClick_}">
    </cr-link-row>
  ` : ''}
  ${this.showDictationPage_ ? html`
    <cr-link-row id="dictationRow" class="hr"
        start-icon="${routes.DICTATION.getIcon()}"
        label="$i18n{dictationSettingLabel}"
        sub-label="$i18n{dictationSettingSublabel}"
        role-description="$i18n{subpageArrowRoleDescription}"
        @click="${this.onDictationRowClick_}">
    </cr-link-row>
  ` : ''}
  ${this.showAgentsSettings_ ? html`
    <cr-link-row id="agentsRow" class="hr"
        start-icon="${routes.AI_AGENTS.getIcon()}"
        label="$i18n{agentsSettingLabel}"
        sub-label="$i18n{agentsSettingSublabel}"
        role-description="$i18n{subpageArrowRoleDescription}"
        @click="${this.onAgentsRowClick_}">
    </cr-link-row>
  ` : ''}
  ${this.showVoiceFeaturesPage_ ? html`
    <cr-link-row id="voiceFeaturesRow" class="hr"
        start-icon="${routes.VOICE_FEATURES.getIcon()}"
        label="$i18n{voiceFeaturesSettingLabel}"
        sub-label="$i18n{voiceFeaturesSettingSublabel}"
        role-description="$i18n{subpageArrowRoleDescription}"
        @click="${this.onVoiceFeaturesRowClick_}">
    </cr-link-row>
  ` : ''}
  <cr-link-row id="indigoRow" class="hr" ?hidden="${!this.showIndigoControl_}"
      start-icon="${this.getIndigoStartIcon_()}" label="$i18n{indigoLabel}"
      sub-label="$i18n{indigoSublabel}" @click="${this.onIndigoRowClick_}"
      external>
  </cr-link-row>
  ${!this.settingsRefresh2026Enabled_ ? html`
    <cr-link-row id="googleSearchAiModeWorkspaceRow" class="hr"
        ?hidden="${!this.showGoogleSearchAiModeWorkspaceControl_}"
        start-icon="settings20:apps"
        label="$i18n{googleSearchAiModeWorkspaceLabel}"
        sub-label="$i18n{googleSearchAiModeWorkspaceSublabel}"
        @click="${this.onGoogleSearchAiModeWorkspaceRowClick_}" external>
    </cr-link-row>
  ` : ''}
</settings-section>
<if expr="_google_chrome">
<settings-section page-title="${this.getOnDeviceAiSectionTitle_()}"
    ?show-send-feedback-button="${!this.showOnDeviceAiAdvancedSettings_ &&
        !this.settingsRefresh2026Enabled_}"
    @send-feedback="${this.onOnDeviceAiSendFeedback_}">
  ${this.showOnDeviceAiAdvancedSettings_ ? html`
    <cr-link-row id="onDeviceAiRow" class="hr"
        start-icon="${routes.ON_DEVICE_AI.getIcon()}"
        label="$i18n{onDeviceAiEnabledLabel}"
        sub-label="$i18n{onDeviceAiRowSubLabel}"
        role-description="$i18n{subpageArrowRoleDescription}"
        @click="${this.onOnDeviceAiRowClick_}">
    </cr-link-row>
  ` : html`
    <settings-toggle-button id="onDeviceAiToggle" class="hr"
        pref-key="synthetic.settings.on_device_ai_enabled"
        label="${this.getOnDeviceAiToggleLabel_()}"
        sub-label-with-link="$i18n{onDeviceAiEnabledSubLabel}"
        @sub-label-link-clicked="${this.onOnDeviceAiSubLabelLinkClicked_}"
        @settings-boolean-control-change="${
            this.onOnDeviceAiSettingsBooleanControlChange_}">
    </settings-toggle-button>
  `}
</settings-section>
</if>
<!--_html_template_end_-->`;
}
