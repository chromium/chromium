// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {OmniboxEverywhereAppElement} from './app.js';
import {FreChinMode} from './fre_chin.js';

export function getHtml(this: OmniboxEverywhereAppElement) {
  return html`<!--_html_template_start_-->
<div id="content">
  ${this.isComposeboxMode_ ? html`
    <omnibox-everywhere-composebox id="composebox" searchbox-next-enabled
        ?is-active="${this.isActive_}"
        .isPendingContextUpload="${this.isPendingContextUpload_}"
        searchbox-layout-mode="${this.searchboxLayoutMode_}"
        .clearAllInputsWhenSubmittingQuery="${true}"
        @close-composebox="${this.onCloseComposebox_}"
        @composebox-submit="${this.onComposeboxSubmit_}"
        @open-voice-search="${this.onOpenVoiceSearch_}"
        .inVoiceSearchMode="${this.showVoiceSearchOverlay_}"
        .showVoiceSearch="${true}" .isOblongShape="${this.isOblongShape_}"
        .contextManagementInComposeboxEnabled="${
            this.contextManagementInComposeboxEnabled_}">
    </omnibox-everywhere-composebox>
  ` : html`
    <omnibox-everywhere-omnibox id="searchbox" ?is-active="${this.isActive_}"
        @open-composebox="${this.onOpenComposebox_}"
        @open-voice-search="${this.onOpenVoiceSearch_}"
        .inVoiceSearchMode="${this.showVoiceSearchOverlay_}"
        .contextManagementInComposeboxEnabled="${
            this.contextManagementInComposeboxEnabled_}"
        .isDarkMode="${this.isDarkMode_}"
        .searchEngineInfo="${this.searchEngineInfo_}">
    </omnibox-everywhere-omnibox>
  `}
  ${this.mostVisitedEnabled_ ? html`
    <div id="mostVisitedContainer" ?hidden="${this.isMostVisitedHidden_()}">
      <cr-most-visited id="mostVisited" single-row non-editable
          ?hide-title="${this.hideTitle_}"
          .maxTiles="${this.getMaxMostVisitedTiles_()}">
      </cr-most-visited>
      <button id="mostVisitedCloseButton" aria-label="${this.i18n('close')}"
          @click="${this.onMostVisitedCloseClick_}">
        <cr-icon icon="cr:close" aria-hidden="true"></cr-icon>
      </button>
    </div>
  ` : ''}
  ${this.isFreIntroModal_() ? html`
    <fre-modal ?small-loomnibox="${this.smallLoomnibox_}"
        .isFuseboxEnabled="${this.isFuseboxEnabled_}"
        .isGoogleDse="${this.isGoogleDse_}"
        .hotkeyTokens="${this.hotkeyTokens_}"
        .dropdownOpen="${this.isHotkeyDropdownOpen_}"
        @show-hotkey-dropdown="${this.onFreShowHotkeyDropdown_}"
        @open-settings="${this.onFreOpenSettings_}"
        @close="${this.onFreClose_}">
    </fre-modal>
  ` : ''}
  ${this.isFreShortcutSetupChin_() ? html`
    <fre-chin id="freShortcutSetupChin"
        ?small-loomnibox="${this.smallLoomnibox_}"
        .isGoogleDse="${this.isGoogleDse_}"
        .mode="${FreChinMode.SHORTCUT_SETUP}"
        .hotkeyTokens="${this.hotkeyTokens_}"
        .dropdownOpen="${this.isHotkeyDropdownOpen_}"
        @show-hotkey-dropdown="${this.onFreShowHotkeyDropdown_}"
        @open-settings="${this.onFreOpenSettings_}"
        @close="${this.onFreClose_}">
    </fre-chin>
  ` : ''}
  ${this.isFreShortcutReminderChin_() ? html`
    <fre-chin id="freShortcutReminderChin"
        ?small-loomnibox="${this.smallLoomnibox_}"
        .isGoogleDse="${this.isGoogleDse_}"
        .mode="${FreChinMode.SHORTCUT_REMINDER}"
        .hotkeyTokens="${this.hotkeyTokens_}"
        .dropdownOpen="${this.isHotkeyDropdownOpen_}"
        @show-hotkey-dropdown="${this.onFreShowHotkeyDropdown_}"
        @open-settings="${this.onFreOpenSettings_}"
        @close="${this.onFreClose_}">
    </fre-chin>
  ` : ''}
</div>
<div id="dialogAnchor"></div>
${this.showVoiceSearchOverlay_ ? html`
  <dialog id="voiceSearchDialog" tabindex="-1" autofocus
      @close="${this.onVoiceSearchDialogClose_}"
      @click="${this.onVoiceSearchDialogClick_}">
    <div id="voiceSearchCardContainer">
      ${!this.hasVoiceSearchError_ ? html`
        <cr-searchbox-icon id="voiceSearchIcon" in-searchbox
            default-icon="${this.voiceSearchIcon_()}" aria-hidden="true">
        </cr-searchbox-icon>
        <search-animated-glow id="voiceSearchGlow"
            .coloredTicTacVoiceAnimationEnabled="${true}"
            .isListening="${this.voiceSearchListening_}"
            .requiresVoice="${true}"
            .transcript="${this.voiceSearchTranscript_}"
            .receivedSpeech="${this.voiceSearchReceivedSpeech_}">
        </search-animated-glow>
      ` : ''}
      <cr-composebox-voice-search id="voiceSearch" in-voice-search-mode
          .audioWaveEnabled="${true}" .helperTextEnabled="${true}"
          @voice-permission-changed="${this.onVoicePermissionChanged_}"
          @voice-search-cancel="${this.onVoiceSearchCancel_}"
          @voice-search-final-result="${this.onVoiceSearchFinalResult_}"
          @voice-search-error="${this.onVoiceSearchError_}"
          @voice-search-restart="${this.onVoiceSearchRestart_}"
          @transcript-lines-changed="${
              this.onVoiceSearchTranscriptLinesChanged_}"
          @transcript-update="${this.onVoiceSearchTranscriptUpdate_}"
          @speech-received="${this.onVoiceSearchSpeechReceived_}"
          @recording-stopped="${this.onVoiceSearchRecordingStopped_}"
          .hasErrorTimer="${true}" .idleTimeout="${this.voiceIdleTimeoutMs_}"
          .dynamicTimeoutEnabled="${true}"
          .queryLengthLimit="${this.voiceQueryLengthLimit_}"
          .liveTranscriptEnabled="${true}"
          .pageCallbackRouter="${this.callbackRouter_}"
          .autosubmitEnabled="${true}" .submitStopButtonsEnabled="${true}">
      </cr-composebox-voice-search>
    </div>
  </dialog>
` : ''}
<!--_html_template_end_-->`;
}
